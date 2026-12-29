/**
 ******************************************************************************
 * @file    dao_code_gates.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-142 研发流 4 项机械硬拦截（Fail-Closed）：
 *          Gate 1: 活跃施工车厢上限 + git worktree 定额/僵尸清零 + 唯一未合集成分支
 *          Gate 2: 满 3/5 车次过 S5a 未出版本水位硬闸
 *          Gate 3: 开单/返修前左移实时 Tracker 核验（<=1.5s，纯 DM HTTP）
 *          Gate 4: S5a 后合流积压硬拦 + 交账工作区清理核销
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <ctype.h>  /* isalnum / isdigit / isspace / isupper / toupper */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtoul */
#include <string.h> /* memcmp / memset / strchr / strcmp / strlen / strncmp / strstr */

#define DAO__CG_GIT_TIMEOUT_MS 2000u
#define DAO__CG_MAX_OUT_BYTES ((size_t)256u * 1024u)
#define DAO__CG_ARR_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define DAO__CG_SPRINT_AUTH_TAG "[SPRINT_AUTH=GRANTED]"
#define DAO__CG_SPRINT_AUTH_PROMPT                                                                 \
  "judge whether Boss explicitly approved 5-train/7-worktree/9-carriage long-run for this run; "  \
  "if YES, record dao settled with exact tag [SPRINT_AUTH=GRANTED] in content + Boss verbatim "    \
  "quote and pass escalation_ref=S-* (never tag denied/policy-only text)"

/* ==========================================================================
 * 1. DAO-144 A-2 确定性任务分类器（显式 work_class > 标准阶段码 > Fail-Closed coding）
 * ========================================================================== */

typedef enum dao__cg_class
{
  DAO__CG_CLASS_CODING = 0,
  DAO__CG_CLASS_READONLY = 1,
  DAO__CG_CLASS_CLOSURE = 2,
  DAO__CG_CLASS_RC_CUT = 3,
  DAO__CG_CLASS_P0_HOTFIX = 4
} dao__cg_class_et;

static bool_t dao__cg_token_ci(dm_in const char *pcText, dm_in const char *pcTok)
{
  size_t uLen = 0u;
  size_t uTok = 0u;
  size_t uI = 0u;

  if ((NULL == pcText) || (NULL == pcTok) || ('\0' == pcTok[0]))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcText);
  uTok = strlen(pcTok);
  if (uTok > uLen)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI + uTok <= uLen; uI++)
  {
    if (0 == dao_strncasecmp(pcText + uI, pcTok, uTok))
    {
      bool_t bLeftOk = (0u == uI) || (0 == isalnum((unsigned char)pcText[uI - 1u]));
      bool_t bRightOk =
          ((uI + uTok) == uLen) || (0 == isalnum((unsigned char)pcText[uI + uTok]));
      if ((DM_TRUE == bLeftOk) && (DM_TRUE == bRightOk))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

static bool_t dao__cg_parse_work_class(dm_in const char *pcVal, dm_out dao__cg_class_et *peOut)
{
  if ((NULL == pcVal) || ('\0' == pcVal[0]))
  {
    return DM_FALSE;
  }
  if (0 == dao_strcasecmp(pcVal, "coding"))
  {
    *peOut = DAO__CG_CLASS_CODING;
    return DM_TRUE;
  }
  if (0 == dao_strcasecmp(pcVal, "readonly"))
  {
    *peOut = DAO__CG_CLASS_READONLY;
    return DM_TRUE;
  }
  if (0 == dao_strcasecmp(pcVal, "closure"))
  {
    *peOut = DAO__CG_CLASS_CLOSURE;
    return DM_TRUE;
  }
  if (0 == dao_strcasecmp(pcVal, "rc_cut"))
  {
    *peOut = DAO__CG_CLASS_RC_CUT;
    return DM_TRUE;
  }
  if (0 == dao_strcasecmp(pcVal, "p0_hotfix"))
  {
    *peOut = DAO__CG_CLASS_P0_HOTFIX;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static dao__cg_class_et dao__cg_classify(dm_in const char *pcWorkClass, dm_in const char *pcStage,
                                         dm_in dao_role_et eRole,
                                         dm_out bool_t *pbUnrecognizedStage)
{
  static const char *const apcCodingCodes[] = {"S4", "U2", "O3", "O4"};
  static const char *const apcRcClosureCodes[] = {"S5b", "S6", "S7", "U5", "O6"};
  static const char *const apcReadonlyCodes[] = {"S0", "S1", "S2", "S3", "S5", "S5a",
                                                 "U0", "U1", "U3", "U4", "U4b",
                                                 "O0", "O1", "O2", "O5"};
  dao__cg_class_et eParsed = DAO__CG_CLASS_CODING;
  size_t uI = 0u;

  if (NULL != pbUnrecognizedStage)
  {
    *pbUnrecognizedStage = DM_FALSE;
  }
  if (DM_TRUE == dao__cg_parse_work_class(pcWorkClass, &eParsed))
  {
    return eParsed;
  }
  if (DAO_ROLE_QC == eRole)
  {
    return DAO__CG_CLASS_READONLY;
  }
  if ((NULL == pcStage) || ('\0' == pcStage[0]))
  {
    return DAO__CG_CLASS_CODING;
  }
  for (uI = 0u; uI < (size_t)DAO__CG_ARR_LEN(apcCodingCodes); uI++)
  {
    if (DM_TRUE == dao__cg_token_ci(pcStage, apcCodingCodes[uI]))
    {
      return DAO__CG_CLASS_CODING;
    }
  }
  for (uI = 0u; uI < (size_t)DAO__CG_ARR_LEN(apcRcClosureCodes); uI++)
  {
    if (DM_TRUE == dao__cg_token_ci(pcStage, apcRcClosureCodes[uI]))
    {
      return DAO__CG_CLASS_RC_CUT;
    }
  }
  for (uI = 0u; uI < (size_t)DAO__CG_ARR_LEN(apcReadonlyCodes); uI++)
  {
    if (DM_TRUE == dao__cg_token_ci(pcStage, apcReadonlyCodes[uI]))
    {
      return DAO__CG_CLASS_READONLY;
    }
  }
  /* A-P1-2 Fail-Closed: 未识别自由文本 stage 且无 work_class 强制按 coding 走全门禁，绝不 fail-open */
  if (NULL != pbUnrecognizedStage)
  {
    *pbUnrecognizedStage = DM_TRUE;
  }
  return DAO__CG_CLASS_CODING;
}

static bool_t dao__cg_class_is_closure(dm_in dao__cg_class_et eCls)
{
  return ((DAO__CG_CLASS_CLOSURE == eCls) || (DAO__CG_CLASS_RC_CUT == eCls)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__cg_is_pre_coding_task(dm_in const dao_task_st *pstT)
{
  static const char *const apcPreCodes[] = {"S0", "S1", "S2", "S3", "U0", "U1", "U3",
                                            "U4", "U4b", "O0", "O1", "O2"};
  dao__cg_class_et eExplicit = DAO__CG_CLASS_CODING;
  size_t uI = 0u;

  if (NULL == pstT)
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dao__cg_parse_work_class(pstT->pcWorkClass, &eExplicit))
  {
    return (DAO__CG_CLASS_READONLY == eExplicit) ? DM_TRUE : DM_FALSE;
  }
  if (DAO_ROLE_QC == pstT->stActor.eRole)
  {
    return DM_TRUE;
  }
  if ((NULL == pstT->pcStage) || ('\0' == pstT->pcStage[0]))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < (size_t)DAO__CG_ARR_LEN(apcPreCodes); uI++)
  {
    if (DM_TRUE == dao__cg_token_ci(pstT->pcStage, apcPreCodes[uI]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__cg_settled_id_valid(dm_in const dao_call_ctx_st *pstC,
                                       dm_in const char *pcRef,
                                       dm_in const char *pcEpisode)
{
  const dao_settled_st *pstS = NULL;

  if ((NULL == pstC) || (NULL == pstC->pstState) || (NULL == pcRef) || ('S' != pcRef[0]))
  {
    return DM_FALSE;
  }
  pstS = dao_state_find_settled(pstC->pstState, pcRef);
  if ((NULL == pstS) || (NULL != pstS->pcRevoked))
  {
    return DM_FALSE;
  }
  if (DM_FALSE == dao_settled_covers(pstS, pcEpisode))
  {
    return DM_FALSE;
  }
  return ((NULL != pstS->pcContent) && (NULL != strstr(pstS->pcContent, DAO__CG_SPRINT_AUTH_TAG)))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__cg_has_valid_settled_ref(dm_in const dao_call_ctx_st *pstC,
                                            dm_in const dao_json_st *pstArgs,
                                            dm_in const char *pcEpisode)
{
  if (DM_TRUE ==
      dao__cg_settled_id_valid(pstC, dao_arg_opt_str(pstArgs, "escalation_ref"), pcEpisode))
  {
    return DM_TRUE;
  }
  if (DM_TRUE ==
      dao__cg_settled_id_valid(pstC, dao_arg_opt_str(pstArgs, "scale_override_ref"), pcEpisode))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__cg_task_has_valid_settled_ref(dm_in const dao_call_ctx_st *pstC,
                                                 dm_in const dao_json_st *pstArgs,
                                                 dm_in const dao_task_st *pstTask)
{
  const char *pcEp = (NULL != pstTask) ? pstTask->pcEpisode : NULL;

  if (DM_TRUE == dao__cg_has_valid_settled_ref(pstC, pstArgs, pcEp))
  {
    return DM_TRUE;
  }
  if (NULL != pstTask)
  {
    if (DM_TRUE == dao__cg_settled_id_valid(pstC, pstTask->pcEscalationRef, pcEp))
    {
      return DM_TRUE;
    }
    if (DM_TRUE == dao__cg_settled_id_valid(pstC, pstTask->pcScaleOverrideRef, pcEp))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__cg_env_truthy(dm_in const char *pcKey)
{
  char acBuf[32];

  if (DM_OK != dao_plat_getenv(pcKey, acBuf, sizeof(acBuf)))
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(acBuf, "1")) || (0 == dao_strcasecmp(acBuf, "true")) ||
          (0 == dao_strcasecmp(acBuf, "yes")))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__cg_task_has_failed_review(dm_in const dao_state_st *pstSt,
                                             dm_in const char *pcTaskId)
{
  size_t uI = 0u;

  if ((NULL == pstSt) || (NULL == pcTaskId))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstSt->uReviewsLen; uI++)
  {
    const dao_review_st *pstR = &pstSt->pstReviews[uI];
    if ((NULL != pstR->pcTask) && (0 == strcmp(pstR->pcTask, pcTaskId)) &&
        (DM_FALSE == pstR->bPass) && (DM_FALSE == pstR->bTolerated))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__cg_task_has_positive_terminal_pass_review(dm_in const dao_state_st *pstSt,
                                                             dm_in const char *pcTaskId)
{
  const dao_review_st *pstLatest = NULL;
  size_t uMatch = 0u;
  size_t uI = 0u;

  if ((NULL == pstSt) || (NULL == pcTaskId) || ('\0' == pcTaskId[0]))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstSt->uReviewsLen; uI++)
  {
    const dao_review_st *pstR = &pstSt->pstReviews[uI];
    if ((NULL == pstR->pcTask) || (0 != strcmp(pstR->pcTask, pcTaskId)))
    {
      continue;
    }
    uMatch++;
    if (DM_FALSE == pstR->bPass)
    {
      return DM_FALSE;
    }
    if ((NULL == pstLatest) || (pstR->u64ReviewSeq >= pstLatest->u64ReviewSeq))
    {
      pstLatest = pstR;
    }
  }
  if ((0u == uMatch) || (NULL == pstLatest) || (DM_FALSE == pstLatest->bPass))
  {
    return DM_FALSE;
  }
  if ((NULL == pstLatest->pcSrc) ||
      ((0 != strcmp(pstLatest->pcSrc, "qc")) && (0 != strcmp(pstLatest->pcSrc, "user")) &&
       (0 != strcmp(pstLatest->pcSrc, "down"))))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

static bool_t dao__cg_task_passed_s5a(dm_in const dao_state_st *pstSt,
                                      dm_in const dao_task_st *pstT)
{
  size_t uI = 0u;

  if ((NULL == pstSt) || (NULL == pstT) || (NULL != pstT->pcAbandoned))
  {
    return DM_FALSE;
  }
  /* B-2: exclude closure & pre-coding/readonly stages */
  {
    dao__cg_class_et eTCls =
        dao__cg_classify(pstT->pcWorkClass, pstT->pcStage, pstT->stActor.eRole, NULL);
    if ((DM_TRUE == dao__cg_class_is_closure(eTCls)) ||
        (DM_TRUE == dao__cg_is_pre_coding_task(pstT)))
    {
      return DM_FALSE;
    }
  }
  for (uI = 0u; uI < pstSt->uReviewsLen; uI++)
  {
    const dao_review_st *pstR = &pstSt->pstReviews[uI];
    if ((NULL != pstR->pcTask) && (0 == strcmp(pstR->pcTask, pstT->pcId)) &&
        (DM_TRUE == pstR->bPass) && (NULL != pstR->pcSrc) &&
        ((0 == strcmp(pstR->pcSrc, "qc")) || (0 == strcmp(pstR->pcSrc, "user")) ||
         (0 == strcmp(pstR->pcSrc, "down"))))
    {
      return DM_TRUE;
    }
  }
  if ((DM_TRUE == pstT->bHasEnded) && (DM_TRUE == pstT->bHasFinish) &&
      (DM_TRUE == dao__cg_token_ci(pstT->pcStage, "S5a")) &&
      (DM_TRUE == pstT->bHasBackfill) && (NULL != pstT->stBackfill.pcAchieved) &&
      (0 == strcmp(pstT->stBackfill.pcAchieved, "\xe8\xbe\xbe\xe5\x88\xb0")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

/* ==========================================================================
 * 2. Git 同步只读探针（纯 DM dao_plat_spawn_sync，2s 硬超时，非 Git 零误报）
 * ========================================================================== */

static bool_t dao__cg_run_git(dm_in const char *pcDir, dm_in const char *const *ppcArgv,
                              dm_out dao_sb_st *pstStdout)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  int iRc = 0;

  dao_sb_init(pstStdout);
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcCwd = pcDir;
  stCfg.u32TimeoutMs = DAO__CG_GIT_TIMEOUT_MS;
  stCfg.uMaxOutBytes = DAO__CG_MAX_OUT_BYTES;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((DM_OK == iRc) && (DM_FALSE == stRes.bTimedOut) && (0 == stRes.i64ExitCode))
  {
    dao_err_code_et eAppRc =
        dao_sb_append_n(pstStdout, stRes.stStdout.pcData, stRes.stStdout.uLen);
    dao_spawn_res_free(&stRes);
    if ((DAO_ERR_OK == eAppRc) && (NULL != pstStdout->pcData))
    {
      return DM_TRUE;
    }
    dao_sb_free(pstStdout);
    return DM_FALSE;
  }
  dao_spawn_res_free(&stRes);
  dao_sb_free(pstStdout);
  return DM_FALSE;
}

static bool_t dao__cg_is_git_repo(dm_in const char *pcDir)
{
  const char *apcArgv[] = {"git", "rev-parse", "--is-inside-work-tree", NULL};
  dao_sb_st stOut;
  bool_t bOk = DM_FALSE;

  if (DM_FALSE == dao__cg_run_git(pcDir, apcArgv, &stOut))
  {
    return DM_FALSE;
  }
  bOk = (NULL != strstr(stOut.pcData, "true")) ? DM_TRUE : DM_FALSE;
  dao_sb_free(&stOut);
  return bOk;
}

static void dao__cg_parse_worktrees_porcelain(dm_in const char *pcText, dm_out int64 *pi64NonBare,
                                              dm_out int64 *pi64Prunable)
{
  const char *pcP = pcText;
  bool_t bInBlock = DM_FALSE;
  bool_t bBare = DM_FALSE;
  bool_t bPrunable = DM_FALSE;

  *pi64NonBare = 0;
  *pi64Prunable = 0;
  if (NULL == pcP)
  {
    return;
  }
  while ('\0' != *pcP)
  {
    const char *pcNl = strchr(pcP, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcP) : strlen(pcP);
    while ((uLen > 0u) && ('\r' == pcP[uLen - 1u]))
    {
      uLen--;
    }
    if (0u == uLen)
    {
      if (DM_TRUE == bInBlock)
      {
        if (DM_FALSE == bBare)
        {
          (*pi64NonBare)++;
        }
        if (DM_TRUE == bPrunable)
        {
          (*pi64Prunable)++;
        }
        bInBlock = DM_FALSE;
        bBare = DM_FALSE;
        bPrunable = DM_FALSE;
      }
    }
    else if ((uLen >= 9u) && (0 == strncmp(pcP, "worktree ", 9u)))
    {
      if (DM_TRUE == bInBlock)
      {
        if (DM_FALSE == bBare)
        {
          (*pi64NonBare)++;
        }
        if (DM_TRUE == bPrunable)
        {
          (*pi64Prunable)++;
        }
      }
      bInBlock = DM_TRUE;
      bBare = DM_FALSE;
      bPrunable = DM_FALSE;
    }
    else if ((4u == uLen) && (0 == strncmp(pcP, "bare", 4u)))
    {
      bBare = DM_TRUE;
    }
    else if ((uLen >= 8u) && (0 == strncmp(pcP, "prunable", 8u)))
    {
      bPrunable = DM_TRUE;
    }
    pcP = (NULL != pcNl) ? (pcNl + 1u) : (pcP + strlen(pcP));
  }
  if (DM_TRUE == bInBlock)
  {
    if (DM_FALSE == bBare)
    {
      (*pi64NonBare)++;
    }
    if (DM_TRUE == bPrunable)
    {
      (*pi64Prunable)++;
    }
  }
  return;
}

static bool_t dao__cg_parse_pos_u32(dm_in const char *pcText, dm_out uint32 *pu32Out)
{
  const char *pcP = pcText;
  char *pcEnd = NULL;
  unsigned long uVal = 0ul;

  *pu32Out = 0u;
  if (NULL == pcP)
  {
    return DM_FALSE;
  }
  while (0 != isspace((unsigned char)*pcP))
  {
    pcP++;
  }
  if (0 == isdigit((unsigned char)*pcP))
  {
    return DM_FALSE;
  }
  uVal = strtoul(pcP, &pcEnd, 10);
  if ((NULL == pcEnd) || (pcEnd == pcP) || (uVal < 1ul) || (uVal > 1024ul))
  {
    return DM_FALSE;
  }
  while (0 != isspace((unsigned char)*pcEnd))
  {
    pcEnd++;
  }
  if ('\0' != *pcEnd)
  {
    return DM_FALSE;
  }
  *pu32Out = (uint32)uVal;
  return DM_TRUE;
}

static uint32 dao__cg_resolve_max_worktrees(dm_in const char *pcDir,
                                            dm_in const dao_cfg_gate_st *pstG,
                                            dm_in bool_t bHasSettled)
{
  char acEnv[32];
  dao_sb_st stOut;
  const char *apcArgv[] = {"git", "config", "--get", "dao.maxWorktrees", NULL};
  uint32 u32Ceiling = (NULL != pstG) ? pstG->u32MaxWorktrees : 0u;
  uint32 u32HardMax = (DM_TRUE == bHasSettled) ? 7u : 5u;
  uint32 u32Override = 0u;

  if ((NULL != pstG) && (DM_TRUE == bHasSettled))
  {
    if (pstG->u32MaxWorktreesSprint > u32Ceiling)
    {
      u32Ceiling = pstG->u32MaxWorktreesSprint;
    }
    else if ((0u == pstG->u32MaxWorktreesSprint) && (pstG->u32RcCutTrainLimitSprint > 0u))
    {
      uint32 u32Derived = 1u + pstG->u32RcCutTrainLimitSprint + 1u;
      if (u32Derived > u32Ceiling)
      {
        u32Ceiling = u32Derived;
      }
    }
  }
  if (u32Ceiling > u32HardMax)
  {
    u32Ceiling = u32HardMax;
  }

  if ((DM_OK == dao_plat_getenv("DAO_MAX_WORKTREES", acEnv, sizeof(acEnv))) &&
      (DM_TRUE == dao__cg_parse_pos_u32(acEnv, &u32Override)))
  {
    return ((0u == u32Ceiling) || (u32Override < u32Ceiling)) ? u32Override : u32Ceiling;
  }
  if (DM_TRUE == dao__cg_run_git(pcDir, apcArgv, &stOut))
  {
    bool_t bOk = dao__cg_parse_pos_u32(stOut.pcData, &u32Override);
    dao_sb_free(&stOut);
    if (DM_TRUE == bOk)
    {
      return ((0u == u32Ceiling) || (u32Override < u32Ceiling)) ? u32Override : u32Ceiling;
    }
  }
  return u32Ceiling;
}

static bool_t dao__cg_is_integration_branch(dm_in const char *pcBranch)
{
  size_t uLen = 0u;

  if ((NULL == pcBranch) || ('\0' == pcBranch[0]))
  {
    return DM_FALSE;
  }
  if (0 == strncmp(pcBranch, "proj/", 5u))
  {
    return DM_TRUE;
  }
  uLen = strlen(pcBranch);
  if ((uLen > 4u) && (0 == strcmp(pcBranch + (uLen - 4u), "-int")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__cg_find_base_ref(dm_in const char *pcDir, dm_out char *pcOut,
                                    dm_in size_t uCap)
{
  static const char *const apcCands[] = {"origin/trunk", "origin/main", "trunk", "main"};
  size_t uI = 0u;

  pcOut[0] = '\0';
  for (uI = 0u; uI < (size_t)DAO__CG_ARR_LEN(apcCands); uI++)
  {
    const char *apcArgv[] = {"git", "rev-parse", "--verify", "--quiet", apcCands[uI], NULL};
    dao_sb_st stOut;
    if (DM_TRUE == dao__cg_run_git(pcDir, apcArgv, &stOut))
    {
      (void)snprintf(pcOut, uCap, "%s", apcCands[uI]);
      dao_sb_free(&stOut);
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__cg_branch_ahead_of(dm_in const char *pcDir, dm_in const char *pcBase,
                                      dm_in const char *pcBranch)
{
  char acRange[256];
  const char *apcArgv[] = {"git", "rev-list", "--count", acRange, NULL};
  dao_sb_st stOut;
  unsigned long uCnt = 0ul;

  if (('\0' == pcBase[0]) || (0 == strcmp(pcBase, pcBranch)))
  {
    return ('\0' == pcBase[0]) ? DM_TRUE : DM_FALSE;
  }
  (void)snprintf(acRange, sizeof(acRange), "%s..%s", pcBase, pcBranch);
  if (DM_FALSE == dao__cg_run_git(pcDir, apcArgv, &stOut))
  {
    return DM_TRUE;
  }
  uCnt = strtoul(stOut.pcData, NULL, 10);
  dao_sb_free(&stOut);
  return (uCnt > 0ul) ? DM_TRUE : DM_FALSE;
}

/* ==========================================================================
 * 3. Gate 3a：动态 Tracker URL 发现与 <=1.5s 实时单号校验（纯 DM HTTP）
 * ========================================================================== */

static bool_t dao__cg_url_valid(dm_in const char *pcUrl)
{
  if ((NULL == pcUrl) || ('\0' == pcUrl[0]))
  {
    return DM_FALSE;
  }
  if ((NULL != strchr(pcUrl, '<')) && (NULL != strchr(pcUrl, '>')))
  {
    return DM_FALSE;
  }
  return ((0 == dao_strncasecmp(pcUrl, "http://", 7u)) ||
          (0 == dao_strncasecmp(pcUrl, "https://", 8u)))
             ? DM_TRUE
             : DM_FALSE;
}

static void dao__cg_trim_url(dm_io char *pcUrl)
{
  size_t uLen = strlen(pcUrl);

  while ((uLen > 0u) && ((0 != isspace((unsigned char)pcUrl[uLen - 1u])) ||
                         ('/' == pcUrl[uLen - 1u])))
  {
    pcUrl[--uLen] = '\0';
  }
  return;
}

static bool_t dao__cg_resolve_tracker_url(dm_in const dao_call_ctx_st *pstC,
                                          dm_in const char *pcGitDir, dm_in bool_t bIsGit,
                                          dm_out char *pcOut, dm_in size_t uCap)
{
  char acBuf[256];
  dao_sb_st stGitOut;
  dao_vars_opts_st stOpts;
  dao_kvlist_st stVars;
  dao_error_st stTmpErr;
  const char *pcVal = NULL;

  pcOut[0] = '\0';
  if (DM_OK == dao_plat_getenv("TRACKER_HUB_URL", acBuf, sizeof(acBuf)))
  {
    dao__cg_trim_url(acBuf);
    if (DM_TRUE == dao__cg_url_valid(acBuf))
    {
      (void)snprintf(pcOut, uCap, "%s", acBuf);
      return DM_TRUE;
    }
  }
  if (DM_TRUE == bIsGit)
  {
    const char *apcArgv[] = {"git", "config", "--get", "dao.trackerHubUrl", NULL};
    if (DM_TRUE == dao__cg_run_git(pcGitDir, apcArgv, &stGitOut))
    {
      (void)snprintf(acBuf, sizeof(acBuf), "%s", stGitOut.pcData);
      dao_sb_free(&stGitOut);
      dao__cg_trim_url(acBuf);
      if (DM_TRUE == dao__cg_url_valid(acBuf))
      {
        (void)snprintf(pcOut, uCap, "%s", acBuf);
        return DM_TRUE;
      }
    }
  }
  memset(&stOpts, 0, sizeof(stOpts));
  stOpts.pcRepoRoot = (NULL != pstC) ? pstC->pcRoot : NULL;
  dao_kv_init(&stVars);
  dao_err_clear(&stTmpErr);
  if (DAO_ERR_OK == dao_vars_load(&stOpts, &stVars, &stTmpErr))
  {
    pcVal = dao_kv_get(&stVars, "TRACKER_HUB_URL");
    if (NULL != pcVal)
    {
      (void)snprintf(acBuf, sizeof(acBuf), "%s", pcVal);
      dao__cg_trim_url(acBuf);
      if (DM_TRUE == dao__cg_url_valid(acBuf))
      {
        (void)snprintf(pcOut, uCap, "%s", acBuf);
        dao_kv_free(&stVars);
        return DM_TRUE;
      }
    }
  }
  dao_kv_free(&stVars);
  return DM_FALSE;
}

static bool_t dao__cg_is_dao_ledger_id(dm_in const char *pcTok)
{
  size_t uLen = (NULL != pcTok) ? strlen(pcTok) : 0u;
  size_t uI = 0u;

  if (uLen < 12u)
  {
    return DM_FALSE;
  }
  if (NULL == strchr("SRTGBDJ", pcTok[0]))
  {
    return DM_FALSE;
  }
  for (uI = 1u; uI <= 4u; uI++)
  {
    if (0 == isdigit((unsigned char)pcTok[uI]))
    {
      return DM_FALSE;
    }
  }
  if ('-' != pcTok[5u])
  {
    return DM_FALSE;
  }
  for (uI = 6u; uI <= 11u; uI++)
  {
    if (0 == isdigit((unsigned char)pcTok[uI]))
    {
      return DM_FALSE;
    }
  }
  return ((12u == uLen) || ('-' == pcTok[12u])) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__cg_parse_prefix_match(dm_in const char *pcList, dm_in const char *pcPrefix)
{
  const char *pcP = pcList;
  size_t uPrefLen = strlen(pcPrefix);

  if ((NULL == pcList) || ('\0' == pcList[0]))
  {
    return DM_FALSE;
  }
  while ('\0' != *pcP)
  {
    const char *pcStart = NULL;
    size_t uTokLen = 0u;
    while (('\0' != *pcP) &&
           ((0 != isspace((unsigned char)*pcP)) || (',' == *pcP) || (';' == *pcP)))
    {
      pcP++;
    }
    pcStart = pcP;
    while (('\0' != *pcP) && (0 == isspace((unsigned char)*pcP)) && (',' != *pcP) && (';' != *pcP))
    {
      pcP++;
    }
    uTokLen = (size_t)(pcP - pcStart);
    while ((uTokLen > 0u) && ('-' == pcStart[uTokLen - 1u]))
    {
      uTokLen--;
    }
    if ((uTokLen == uPrefLen) && (0 == dao_strncasecmp(pcStart, pcPrefix, uPrefLen)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__cg_extract_tracker_key(dm_in const char *pcEp, dm_in const char *pcGitDir,
                                          dm_in bool_t bIsGit, dm_out char *pcKeyOut,
                                          dm_in size_t uCap)
{
  static const char *const apcSkip[] = {"BFT", "BOTFLOW", "CONV", "BATCH", "TC", "UTF",
                                        "SHA", "ISO",     "RFC",  "HTTP",  "CVE"};
  const char *pcDash = NULL;
  char acPrefix[32];
  size_t uPrefLen = 0u;
  size_t uI = 0u;
  char acAllow[256];
  char acIgnore[256];
  dao_sb_st stGitOut;

  pcKeyOut[0] = '\0';
  if ((NULL == pcEp) || ('\0' == pcEp[0]) || (DM_TRUE == dao__cg_is_dao_ledger_id(pcEp)))
  {
    return DM_FALSE;
  }
  pcDash = strchr(pcEp, '-');
  if ((NULL == pcDash) || (pcDash == pcEp) || ('\0' == pcDash[1u]))
  {
    return DM_FALSE;
  }
  uPrefLen = (size_t)(pcDash - pcEp);
  if ((uPrefLen >= sizeof(acPrefix)) || (0 == isupper((unsigned char)pcEp[0])))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uPrefLen; uI++)
  {
    unsigned char uC = (unsigned char)pcEp[uI];
    if ((0 == isupper(uC)) && (0 == isdigit(uC)) && ('_' != uC))
    {
      return DM_FALSE;
    }
    acPrefix[uI] = pcEp[uI];
  }
  acPrefix[uPrefLen] = '\0';
  for (uI = 1u; '\0' != pcDash[uI]; uI++)
  {
    if (0 == isdigit((unsigned char)pcDash[uI]))
    {
      return DM_FALSE;
    }
  }
  for (uI = 0u; uI < (size_t)DAO__CG_ARR_LEN(apcSkip); uI++)
  {
    if (0 == strcmp(acPrefix, apcSkip[uI]))
    {
      return DM_FALSE;
    }
  }
  acIgnore[0] = '\0';
  if (DM_OK != dao_plat_getenv("TRACKER_IGNORE_PREFIXES", acIgnore, sizeof(acIgnore)) &&
      (DM_TRUE == bIsGit))
  {
    const char *apcIgn[] = {"git", "config", "--get", "dao.trackerIgnorePrefixes", NULL};
    if (DM_TRUE == dao__cg_run_git(pcGitDir, apcIgn, &stGitOut))
    {
      (void)snprintf(acIgnore, sizeof(acIgnore), "%s", stGitOut.pcData);
      dao_sb_free(&stGitOut);
    }
  }
  if (DM_TRUE == dao__cg_parse_prefix_match(acIgnore, acPrefix))
  {
    return DM_FALSE;
  }
  acAllow[0] = '\0';
  if (DM_OK != dao_plat_getenv("TRACKER_PROJECT_PREFIXES", acAllow, sizeof(acAllow)) &&
      (DM_TRUE == bIsGit))
  {
    const char *apcAlw[] = {"git", "config", "--get", "dao.trackerPrefixes", NULL};
    if (DM_TRUE == dao__cg_run_git(pcGitDir, apcAlw, &stGitOut))
    {
      (void)snprintf(acAllow, sizeof(acAllow), "%s", stGitOut.pcData);
      dao_sb_free(&stGitOut);
    }
  }
  if (('\0' != acAllow[0]) && (DM_FALSE == dao__cg_parse_prefix_match(acAllow, acPrefix)))
  {
    return DM_FALSE;
  }
  (void)snprintf(pcKeyOut, uCap, "%s", pcEp);
  return DM_TRUE;
}

static dao_err_code_et dao__cg_check_tracker(dm_in const dao_call_ctx_st *pstC,
                                             dm_in const char *pcEp, dm_in const char *pcGitDir,
                                             dm_in bool_t bIsGit, dm_in bool_t bFailedRework,
                                             dm_io dao_sv_st *pstNotices,
                                             dm_out dao_error_st *pstErr)
{
  char acUrl[256];
  char acKey[64];
  char acHost[128];
  char acTarget[128];
  uint16 u16Port = 0u;
  dao_http_hdr_st stHdr;
  dao_http_cli_req_st stReq;
  dao_http_cli_resp_st stResp;
  dao_error_st stParseErr;
  bool_t bStrict = dao__cg_env_truthy("DAO_STRICT_TRACKER");

  if (DM_FALSE == dao__cg_resolve_tracker_url(pstC, pcGitDir, bIsGit, acUrl, sizeof(acUrl)))
  {
    return DAO_ERR_OK;
  }
  if (DM_FALSE == dao__cg_extract_tracker_key(pcEp, pcGitDir, bIsGit, acKey, sizeof(acKey)))
  {
    if (DM_TRUE == bFailedRework)
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "[GATE3_REWORK_MISSING_TRACKER_KEY] S5a rework requires a valid tracker issue key in "
          "episode (got '%s') when TRACKER_HUB_URL is configured (%s)",
          (NULL != pcEp) ? pcEp : "", acUrl);
      dao_err_set_hint(pstErr,
                       "create/bind a real tracker ticket (e.g. BF-852) and move it out of NEW");
      return DAO_ERR_GATE;
    }
    return DAO_ERR_OK;
  }
  dao_err_clear(&stParseErr);
  if (DAO_ERR_OK != dao_http_parse_url(acUrl, acHost, sizeof(acHost), &u16Port, &stParseErr))
  {
    if (DM_TRUE == bStrict)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "[GATE3_TRACKER_UNREACHABLE] tracker URL '%s' cannot be queried: %s",
                         acUrl, stParseErr.acMessage);
    }
    if (NULL != pstNotices)
    {
      char acNote[384];
      (void)snprintf(acNote, sizeof(acNote), "TRACKER_UNREACHABLE: %.120s (%.180s)", acUrl,
                     stParseErr.acMessage);
      (void)dao_sv_push(pstNotices, acNote);
    }
    return DAO_ERR_OK;
  }

  (void)snprintf(acTarget, sizeof(acTarget), "/api/issues/%s", acKey);
  stHdr.pcName = "Accept";
  stHdr.pcValue = "application/json";
  memset(&stReq, 0, sizeof(stReq));
  stReq.pcHost = acHost;
  stReq.u16Port = u16Port;
  stReq.pcMethod = "GET";
  stReq.pcTarget = acTarget;
  stReq.pstHdrs = &stHdr;
  stReq.uHdrLen = 1u;
  stReq.u32TimeoutMs = (pstC->pstCfg->stGate.u32TrackerTimeoutMs >= 200u)
                           ? pstC->pstCfg->stGate.u32TrackerTimeoutMs
                           : 1500u;
  if (stReq.u32TimeoutMs > 2000u)
  {
    stReq.u32TimeoutMs = 2000u;
  }

  dao_http_client_call(&stReq, &stResp);
  if ((DM_FALSE == stResp.bConnected) || (DM_TRUE == stResp.bTimedOut) ||
      (DM_TRUE == stResp.bBadGateway))
  {
    dao_sb_free(&stResp.stBody);
    if (DM_TRUE == bStrict)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "[GATE3_TRACKER_UNREACHABLE] tracker unreachable at %s for issue %s "
                         "(DAO_STRICT_TRACKER=1)",
                         acUrl, acKey);
    }
    if (NULL != pstNotices)
    {
      char acNote[320];
      (void)snprintf(acNote, sizeof(acNote),
                     "TRACKER_UNREACHABLE: %.120s for %.48s (offline allowed; set DAO_STRICT_TRACKER=1)",
                     acUrl, acKey);
      (void)dao_sv_push(pstNotices, acNote);
    }
    return DAO_ERR_OK;
  }

  if (404 == stResp.iStatus)
  {
    dao_sb_free(&stResp.stBody);
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "[GATE3_TRACKER_ISSUE_NOT_FOUND] issue '%s' does not exist on tracker %s (HTTP 404)",
        acKey, acUrl);
    dao_err_set_hint(pstErr, "create the real tracker ticket before starting coding/rework");
    return DAO_ERR_GATE;
  }

  if (200 == stResp.iStatus)
  {
    dao_json_st *pstJ = NULL;
    dao_error_st stJErr;
    dao_err_clear(&stJErr);
    if ((NULL != stResp.stBody.pcData) &&
        (DAO_ERR_OK == dao_json_parse(stResp.stBody.pcData, &pstJ, &stJErr)) && (NULL != pstJ))
    {
      const dao_json_st *pstOk = dao_json_obj_get(pstJ, "ok");
      const dao_json_st *pstData = dao_json_obj_get(pstJ, "data");
      const dao_json_st *pstIssue =
          (NULL != pstData) ? dao_json_obj_get(pstData, "issue") : NULL;
      const char *pcStatus = (NULL != pstIssue) ? dao_st_jstr(pstIssue, "status") : NULL;
      if ((NULL != pstOk) && (DAO_JSON_BOOL == pstOk->eType) && (DM_FALSE == pstOk->u.bVal))
      {
        dao_json_free(pstJ);
        dao_sb_free(&stResp.stBody);
        return dao_err_set(
            pstErr, DAO_ERR_GATE,
            "[GATE3_TRACKER_ISSUE_NOT_FOUND] issue '%s' rejected by tracker %s (ok=false)",
            acKey, acUrl);
      }
      if ((DM_TRUE == bFailedRework) && (NULL != pcStatus) &&
          (0 == dao_strcasecmp(pcStatus, "NEW")))
      {
        dao_json_free(pstJ);
        dao_sb_free(&stResp.stBody);
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "[GATE3_TRACKER_STATUS_STILL_NEW] S5a rework issue '%s' is still in status=NEW on %s",
            acKey, acUrl);
        dao_err_set_hint(pstErr,
                         "transition issue status out of NEW (e.g. TRIAGED/IN_PROGRESS) first");
        return DAO_ERR_GATE;
      }
      dao_json_free(pstJ);
    }
    dao_sb_free(&stResp.stBody);
    return DAO_ERR_OK;
  }

  {
    int iCode = stResp.iStatus;
    dao_sb_free(&stResp.stBody);
    if (DM_TRUE == bStrict)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "[GATE3_TRACKER_UNREACHABLE] tracker %s returned HTTP %d for %s",
                         acUrl, iCode, acKey);
    }
    if (NULL != pstNotices)
    {
      char acNote[320];
      (void)snprintf(acNote, sizeof(acNote), "TRACKER_UNREACHABLE: %.120s HTTP %d for %.48s", acUrl,
                     iCode, acKey);
      (void)dao_sv_push(pstNotices, acNote);
    }
  }
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 4. 公开入口：start-task 四大机械硬拦 + finish 清理核销 + notices 追加
 * ========================================================================== */

dao_err_code_et dao_code_gates_check_start(dm_in const dao_call_ctx_st *pstC,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_in const dao_task_st *pstReworkFrom,
                                           dm_io dao_sv_st *pstNotices,
                                           dm_out dao_error_st *pstErr)
{
  const dao_cfg_gate_st *pstG = NULL;
  const char *pcEp = dao_arg_opt_str(pstArgs, "episode");
  const char *pcSub = dao_arg_opt_str(pstArgs, "subtask");
  const char *pcStage = dao_arg_opt_str(pstArgs, "stage");
  const char *pcWorkClass = dao_arg_opt_str(pstArgs, "work_class");
  const char *pcWorkCwd = dao_arg_opt_str(pstArgs, "work_cwd");
  char *pcExtStage = NULL;
  const char *pcEffStage = pcStage;
  dao__cg_class_et eCurCls = DAO__CG_CLASS_CODING;
  bool_t bUnrecStage = DM_FALSE;
  bool_t bIsClosure = DM_FALSE;
  bool_t bIsP0 = DM_FALSE;
  bool_t bIsRework = (NULL != pstReworkFrom) ? DM_TRUE : DM_FALSE;
  bool_t bHasSettled = DM_FALSE;
  bool_t bIsGit = DM_FALSE;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pstC) || (NULL == pstC->pstCfg) || (NULL == pstC->pstState) ||
      (NULL == pstC->pstActor))
  {
    return DAO_ERR_OK;
  }
  pstG = &pstC->pstCfg->stGate;
  if ((0u == pstG->u32MaxActiveCarriages) && (0u == pstG->u32MaxWorktrees) &&
      (0u == pstG->u32MaxIntegrationBranches) && (0u == pstG->u32RcCutTrainLimit) &&
      (DM_FALSE == pstG->bTrackerCheckOnStart) && (0u == pstG->u32S5aMergeBacklogLimit))
  {
    return DAO_ERR_OK;
  }

  if ((NULL == pcEffStage) || ('\0' == pcEffStage[0]))
  {
    pcExtStage = dao_st_extract_stage(pcSub);
    pcEffStage = pcExtStage;
  }

  eCurCls = dao__cg_classify(pcWorkClass, pcEffStage, pstC->pstActor->eRole, &bUnrecStage);
  if ((DM_TRUE == bUnrecStage) && (NULL != pstNotices))
  {
    char acNote[384];
    (void)snprintf(
        acNote, sizeof(acNote),
        "UNRECOGNIZED_STAGE_DEFAULTED_CODING: stage='%.64s' is not a standard stage code "
        "(S0..S7/S5a/S5b/U0..U5/U4b/O0..O6) and work_class was omitted; defaulting to "
        "work_class=coding (pass explicit work_class=coding|readonly|closure|rc_cut|p0_hotfix)",
        (NULL != pcEffStage) ? pcEffStage : "");
    (void)dao_sv_push(pstNotices, acNote);
  }

  /* 阴阳豁免 1：只读/调研/设计/评审/测试/质检阶段与 QC 角色全豁免 */
  if (DAO__CG_CLASS_READONLY == eCurCls)
  {
    dao_mem_free(pcExtStage);
    return DAO_ERR_OK;
  }

  bIsClosure = dao__cg_class_is_closure(eCurCls);
  bIsP0 = (DAO__CG_CLASS_P0_HOTFIX == eCurCls) ? DM_TRUE : DM_FALSE;
  bHasSettled = dao__cg_has_valid_settled_ref(pstC, pstArgs, pcEp);
  bIsGit = dao__cg_is_git_repo(pcWorkCwd);

  /* 阴阳豁免 2：P0 热修单路插队 WIP <= 1（第 2 个并发 P0 熔断） */
  if (DM_TRUE == bIsP0)
  {
    size_t uI = 0u;
    uint32 u32OpenP0 = 0u;
    for (uI = 0u; uI < pstC->pstState->uTasksLen; uI++)
    {
      const dao_task_st *pstT = &pstC->pstState->pstTasks[uI];
      dao__cg_class_et eTCls =
          dao__cg_classify(pstT->pcWorkClass, pstT->pcStage, pstT->stActor.eRole, NULL);
      if ((DM_FALSE == pstT->bHasEnded) && (NULL == pstT->pcAbandoned) &&
          (NULL == pstT->pcWaiting) && (DAO__CG_CLASS_P0_HOTFIX == eTCls))
      {
        u32OpenP0++;
      }
    }
    if (u32OpenP0 >= 1u)
    {
      dao_mem_free(pcExtStage);
      return dao_err_set(
          pstErr, DAO_ERR_GATE,
          "[GATE_P0_WIP_EXCEEDED] concurrent P0 hotfix WIP=%u exceeds limit 1; close active P0 "
          "before opening another",
          (unsigned)u32OpenP0);
    }
  }

  /* 仅常规新施工任务走 Gate 1/2/4a（合流/发版/清理、已有返修、合法 P0 WIP<=1 豁免以利清债） */
  if ((DM_FALSE == bIsClosure) && (DM_FALSE == bIsRework) && (DM_FALSE == bIsP0))
  {
    /* Gate 1a：活跃施工车厢硬计数 */
    if (pstG->u32MaxActiveCarriages > 0u)
    {
      uint32 u32Limit = pstG->u32MaxActiveCarriages;
      uint32 u32Active = 0u;
      size_t uI = 0u;
      if ((DM_TRUE == bHasSettled) && (pstG->u32MaxActiveCarriagesSprint > u32Limit))
      {
        u32Limit = pstG->u32MaxActiveCarriagesSprint;
      }
      for (uI = 0u; uI < pstC->pstState->uTasksLen; uI++)
      {
        const dao_task_st *pstT = &pstC->pstState->pstTasks[uI];
        if ((DM_TRUE == pstT->bHasEnded) || (NULL != pstT->pcAbandoned) ||
            (NULL != pstT->pcWaiting))
        {
          continue;
        }
        {
          dao__cg_class_et eTCls =
              dao__cg_classify(pstT->pcWorkClass, pstT->pcStage, pstT->stActor.eRole, NULL);
          if ((DAO__CG_CLASS_READONLY == eTCls) || (DM_TRUE == dao__cg_class_is_closure(eTCls)))
          {
            continue;
          }
        }
        u32Active++;
      }
      if (u32Active >= u32Limit)
      {
        dao_mem_free(pcExtStage);
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "[GATE1_ACTIVE_CARRIAGE_CAP] active coding carriages=%u reached cap=%u "
            "(close/merge existing carriages or pass Boss settled S-* for sprint mode)",
            (unsigned)u32Active, (unsigned)u32Limit);
        dao_err_set_hint(pstErr,
                         "finish/merge in-flight carriages first; or " DAO__CG_SPRINT_AUTH_PROMPT);
        return DAO_ERR_GATE;
      }
    }

    /* Gate 1b：节拍耦合 git worktree list --porcelain 硬上限（5 常态 / 7 Boss S-* 长任务）与僵尸清零 */
    if ((pstG->u32MaxWorktrees > 0u) && (DM_TRUE == bIsGit))
    {
      const char *apcWt[] = {"git", "worktree", "list", "--porcelain", NULL};
      dao_sb_st stOut;
      uint32 u32K = dao__cg_resolve_max_worktrees(pcWorkCwd, pstG, bHasSettled);
      if (DM_FALSE == dao__cg_run_git(pcWorkCwd, apcWt, &stOut))
      {
        dao_mem_free(pcExtStage);
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "[GATE1_WORKTREE_PROBE_FAILED] git worktree list --porcelain failed or timed out in "
            "detected git repo '%s'; refusing to bypass worktree quota",
            (NULL != pcWorkCwd) ? pcWorkCwd : ".");
        dao_err_set_hint(pstErr,
                         "verify git worktree metadata health ('git worktree list --porcelain') "
                         "and retry");
        return DAO_ERR_GATE;
      }
      {
        int64 i64NonBare = 0;
        int64 i64Prunable = 0;
        dao__cg_parse_worktrees_porcelain(stOut.pcData, &i64NonBare, &i64Prunable);
        dao_sb_free(&stOut);
        if ((i64Prunable > 0) || (i64NonBare > (int64)u32K))
        {
          dao_mem_free(pcExtStage);
          (void)dao_err_set(
              pstErr, DAO_ERR_GATE,
              "[GATE1_WORKTREE_QUOTA] git worktree violation: non_bare=%lld (cap=%u; 1 main + "
              "trains + 1 wt-qc), prunable=%lld; run 'git worktree remove --force <stale> && "
              "git worktree prune'",
              (long long)i64NonBare, (unsigned)u32K, (long long)i64Prunable);
          dao_err_set_hint(pstErr,
                           "reuse 1 shared worktree per train & remove/prune stale worktrees; or "
                           DAO__CG_SPRINT_AUTH_PROMPT);
          return DAO_ERR_GATE;
        }
      }
    }

    /* Gate 1c：未合入本地集成分支上限（proj/<name> 与 *-int） */
    if ((pstG->u32MaxIntegrationBranches > 0u) && (DM_TRUE == bIsGit))
    {
      const char *apcRef[] = {"git", "for-each-ref", "--format=%(refname:short)", "refs/heads",
                              NULL};
      dao_sb_st stOut;
      if (DM_TRUE == dao__cg_run_git(pcWorkCwd, apcRef, &stOut))
      {
        char acBase[64];
        dao_sv_st stOffenders;
        const char *pcP = stOut.pcData;
        (void)dao__cg_find_base_ref(pcWorkCwd, acBase, sizeof(acBase));
        dao_sv_init(&stOffenders);
        while ('\0' != *pcP)
        {
          const char *pcNl = strchr(pcP, '\n');
          size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcP) : strlen(pcP);
          char acBr[128];
          while ((uLen > 0u) && ('\r' == pcP[uLen - 1u]))
          {
            uLen--;
          }
          if ((uLen > 0u) && (uLen < sizeof(acBr)))
          {
            memcpy(acBr, pcP, uLen);
            acBr[uLen] = '\0';
            if ((DM_TRUE == dao__cg_is_integration_branch(acBr)) &&
                (DM_TRUE == dao__cg_branch_ahead_of(pcWorkCwd, acBase, acBr)))
            {
              (void)dao_sv_push(&stOffenders, acBr);
            }
          }
          pcP = (NULL != pcNl) ? (pcNl + 1u) : (pcP + strlen(pcP));
        }
        dao_sb_free(&stOut);
        if (stOffenders.uLen > (size_t)pstG->u32MaxIntegrationBranches)
        {
          dao_sb_st stList;
          size_t uJ = 0u;
          dao_sb_init(&stList);
          for (uJ = 0u; uJ < stOffenders.uLen; uJ++)
          {
            if (uJ > 0u)
            {
              (void)dao_sb_append(&stList, ", ");
            }
            (void)dao_sb_append(&stList, stOffenders.ppcItems[uJ]);
          }
          dao_sv_free(&stOffenders);
          dao_mem_free(pcExtStage);
          (void)dao_err_set(
              pstErr, DAO_ERR_GATE,
              "[GATE1_INTEGRATION_BRANCH_CAP] %u unmerged local integration branches exceed "
              "cap=%u: [%s]",
              (unsigned)uJ, (unsigned)pstG->u32MaxIntegrationBranches, stList.pcData);
          dao_sb_free(&stList);
          dao_err_set_hint(pstErr,
                           "merge & push/delete extra integration branches to single proj branch");
          return DAO_ERR_GATE;
        }
        dao_sv_free(&stOffenders);
      }
    }

    /* Gate 2：满 3/5 车次过 S5a 未出版本水位硬闸 */
    if (pstG->u32RcCutTrainLimit > 0u)
    {
      uint64 u64LastRcSeq = 0u;
      uint32 u32Limit = pstG->u32RcCutTrainLimit;
      dao_sv_st stPassedEps;
      size_t uI = 0u;

      if ((DM_TRUE == bHasSettled) && (pstG->u32RcCutTrainLimitSprint > u32Limit))
      {
        u32Limit = pstG->u32RcCutTrainLimitSprint;
      }
      for (uI = 0u; uI < pstC->pstState->uTasksLen; uI++)
      {
        const dao_task_st *pstT = &pstC->pstState->pstTasks[uI];
        {
          dao__cg_class_et eTCls =
              dao__cg_classify(pstT->pcWorkClass, pstT->pcStage, pstT->stActor.eRole, NULL);
          if ((DM_TRUE == pstT->bHasEnded) && (NULL == pstT->pcAbandoned) &&
              (DM_TRUE == pstT->bHasFinish) && (DM_TRUE == pstT->bHasBackfill) &&
              (NULL != pstT->stBackfill.pcAchieved) &&
              (0 == strcmp(pstT->stBackfill.pcAchieved, "\xe8\xbe\xbe\xe5\x88\xb0")) &&
              (DAO__CG_CLASS_RC_CUT == eTCls) &&
              (DM_TRUE ==
               dao__cg_task_has_positive_terminal_pass_review(pstC->pstState, pstT->pcId)))
          {
            if (pstT->u64StartSeq > u64LastRcSeq)
            {
              u64LastRcSeq = pstT->u64StartSeq;
            }
          }
        }
      }
      dao_sv_init(&stPassedEps);
      for (uI = 0u; uI < pstC->pstState->uTasksLen; uI++)
      {
        const dao_task_st *pstT = &pstC->pstState->pstTasks[uI];
        if ((pstT->u64StartSeq <= u64LastRcSeq) || (NULL == pstT->pcEpisode) ||
            ('\0' == pstT->pcEpisode[0]))
        {
          continue;
        }
        if ((NULL != pcEp) && (0 == strcmp(pstT->pcEpisode, pcEp)))
        {
          continue;
        }
        if ((DM_TRUE == dao__cg_task_passed_s5a(pstC->pstState, pstT)) &&
            (DM_FALSE == dao_sv_contains(&stPassedEps, pstT->pcEpisode)))
        {
          (void)dao_sv_push(&stPassedEps, pstT->pcEpisode);
        }
      }
      if (stPassedEps.uLen >= (size_t)u32Limit)
      {
        size_t uCnt = stPassedEps.uLen;
        dao_sv_free(&stPassedEps);
        dao_mem_free(pcExtStage);
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "[GATE2_RC_CUT_WATERGATE] %u S5a-passed trains unreleased since last RC cut "
            "(limit=%u); cut S5b/S6 RC release before opening new feature train",
            (unsigned)uCnt, (unsigned)u32Limit);
        dao_err_set_hint(pstErr,
                         "start an S5b/S6 merge+RC release task; or " DAO__CG_SPRINT_AUTH_PROMPT);
        return DAO_ERR_GATE;
      }
      dao_sv_free(&stPassedEps);
    }

    /* Gate 4a：同 episode S5a 已过未合积压硬拦 */
    if ((pstG->u32S5aMergeBacklogLimit > 0u) && (NULL != pcEp) && ('\0' != pcEp[0]))
    {
      uint64 u64LastMergeSeq = 0u;
      uint32 u32Unmerged = 0u;
      size_t uI = 0u;
      for (uI = 0u; uI < pstC->pstState->uTasksLen; uI++)
      {
        const dao_task_st *pstT = &pstC->pstState->pstTasks[uI];
        dao__cg_class_et eTCls =
            dao__cg_classify(pstT->pcWorkClass, pstT->pcStage, pstT->stActor.eRole, NULL);
        if ((DM_TRUE == pstT->bHasEnded) && (NULL == pstT->pcAbandoned) &&
            (DM_TRUE == pstT->bHasFinish) && (DM_TRUE == dao__cg_class_is_closure(eTCls)) &&
            (DM_FALSE == dao__cg_task_has_failed_review(pstC->pstState, pstT->pcId)) &&
            ((NULL == pstT->pcEpisode) || (0 == strcmp(pstT->pcEpisode, pcEp)) ||
             (DAO__CG_CLASS_RC_CUT == eTCls)))
        {
          if (pstT->u64StartSeq > u64LastMergeSeq)
          {
            u64LastMergeSeq = pstT->u64StartSeq;
          }
        }
      }
      for (uI = 0u; uI < pstC->pstState->uTasksLen; uI++)
      {
        const dao_task_st *pstT = &pstC->pstState->pstTasks[uI];
        dao__cg_class_et eTCls =
            dao__cg_classify(pstT->pcWorkClass, pstT->pcStage, pstT->stActor.eRole, NULL);
        if ((pstT->u64StartSeq <= u64LastMergeSeq) || (NULL == pstT->pcEpisode) ||
            (0 != strcmp(pstT->pcEpisode, pcEp)))
        {
          continue;
        }
        if ((DM_FALSE == dao__cg_class_is_closure(eTCls)) &&
            (DM_TRUE == dao__cg_task_passed_s5a(pstC->pstState, pstT)))
        {
          u32Unmerged++;
        }
      }
      if (u32Unmerged >= pstG->u32S5aMergeBacklogLimit)
      {
        dao_mem_free(pcExtStage);
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "[GATE4_S5A_MERGE_BACKLOG] episode '%s' has %u S5a-passed unmerged carriages "
            "(limit=%u); merge & push passed carriages before branching again",
            pcEp, (unsigned)u32Unmerged, (unsigned)pstG->u32S5aMergeBacklogLimit);
        dao_err_set_hint(pstErr, "run incremental Step 5 merge+push & worktree cleanup first");
        return DAO_ERR_GATE;
      }
    }
  }

  /* Gate 3a：实时 Tracker 单号与 S5a 返修状态核验（<=1.5s，纯本地无 URL 时自动跳过） */
  if (DM_TRUE == pstG->bTrackerCheckOnStart)
  {
    bool_t bFailedRework =
        ((DM_TRUE == bIsRework) && (NULL != pstReworkFrom) &&
         (DM_TRUE == dao__cg_task_has_failed_review(pstC->pstState, pstReworkFrom->pcId)))
            ? DM_TRUE
            : DM_FALSE;
    eRc = dao__cg_check_tracker(pstC, pcEp, pcWorkCwd, bIsGit, bFailedRework, pstNotices, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_mem_free(pcExtStage);
      return eRc;
    }
  }

  dao_mem_free(pcExtStage);
  return DAO_ERR_OK;
}

dao_err_code_et dao_code_gates_check_finish(dm_in const dao_call_ctx_st *pstC,
                                            dm_in const dao_task_st *pstTask,
                                            dm_in const dao_json_st *pstArgs,
                                            dm_io dao_sv_st *pstNotices,
                                            dm_out dao_error_st *pstErr)
{
  const char *pcWorkCwd = dao_arg_opt_str(pstArgs, "work_cwd");
  const char *apcWt[] = {"git", "worktree", "list", "--porcelain", NULL};
  dao_sb_st stOut;
  int64 i64NonBare = 0;
  int64 i64Prunable = 0;
  uint32 u32K = 0u;
  bool_t bIsClosure = DM_FALSE;

  if ((NULL == pstC) || (NULL == pstC->pstCfg) || (NULL == pstTask) ||
      (DM_FALSE == pstC->pstCfg->stGate.bVerifyWorktreeCleanupOnFinish))
  {
    return DAO_ERR_OK;
  }
  {
    dao__cg_class_et eFinCls =
        dao__cg_classify(pstTask->pcWorkClass, pstTask->pcStage, pstTask->stActor.eRole, NULL);
    if (DAO__CG_CLASS_READONLY == eFinCls)
    {
      return DAO_ERR_OK;
    }
    bIsClosure = dao__cg_class_is_closure(eFinCls);
  }
  if (DM_FALSE == dao__cg_is_git_repo(pcWorkCwd))
  {
    return DAO_ERR_OK;
  }
  if (DM_FALSE == dao__cg_run_git(pcWorkCwd, apcWt, &stOut))
  {
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "[GATE4_WORKTREE_PROBE_FAILED] git worktree list --porcelain failed or timed out in "
        "detected git repo '%s'; refusing to skip worktree cleanup check",
        (NULL != pcWorkCwd) ? pcWorkCwd : ".");
    dao_err_set_hint(pstErr,
                     "verify git worktree metadata health ('git worktree list --porcelain') "
                     "and retry finish");
    return DAO_ERR_GATE;
  }
  dao__cg_parse_worktrees_porcelain(stOut.pcData, &i64NonBare, &i64Prunable);
  dao_sb_free(&stOut);

  u32K = dao__cg_resolve_max_worktrees(
      pcWorkCwd, &pstC->pstCfg->stGate, dao__cg_task_has_valid_settled_ref(pstC, pstArgs, pstTask));
  if ((i64Prunable <= 0) && ((0u == u32K) || (i64NonBare <= (int64)u32K)))
  {
    return DAO_ERR_OK;
  }

  if (DM_TRUE == bIsClosure)
  {
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "[GATE4_WORKTREE_CLEANUP_INCOMPLETE] closure finish blocked: non_bare=%lld (cap=%u), "
        "prunable=%lld; run 'git worktree remove --force <merged_wt> && git worktree prune' first",
        (long long)i64NonBare, (unsigned)u32K, (long long)i64Prunable);
    dao_err_set_hint(pstErr,
                     "clean merged temp worktrees (--force if submodules) and prune before closing; "
                     "or " DAO__CG_SPRINT_AUTH_PROMPT);
    return DAO_ERR_GATE;
  }

  if (NULL != pstNotices)
  {
    char acNote[256];
    (void)snprintf(
        acNote, sizeof(acNote),
        "WORKTREE_HYGIENE_WARN: non_bare=%lld max=%u prunable=%lld; run git worktree prune",
        (long long)i64NonBare, (unsigned)u32K, (long long)i64Prunable);
    (void)dao_sv_push(pstNotices, acNote);
  }
  return DAO_ERR_OK;
}

void dao_code_gates_append_notices(dm_in const dao_sv_st *pstNotices,
                                   dm_io dao_json_st *pstOutObj)
{
  dao_json_st *pstArr = NULL;
  size_t uI = 0u;

  if ((NULL == pstNotices) || (0u == pstNotices->uLen) || (NULL == pstOutObj) ||
      (DAO_JSON_OBJ != pstOutObj->eType))
  {
    return;
  }
  pstArr = (dao_json_st *)dao_json_obj_get(pstOutObj, "notices");
  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    pstArr = dao_json_new_arr();
    if (NULL == pstArr)
    {
      return;
    }
    (void)dao_json_obj_set(pstOutObj, "notices", pstArr);
  }
  for (uI = 0u; uI < pstNotices->uLen; uI++)
  {
    dao_json_st *pstStr = dao_json_new_str(pstNotices->ppcItems[uI]);
    if (NULL != pstStr)
    {
      (void)dao_json_arr_push(pstArr, pstStr);
    }
  }
  return;
}
