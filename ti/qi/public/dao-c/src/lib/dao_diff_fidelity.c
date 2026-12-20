/**
 ******************************************************************************
 * @file    dao_diff_fidelity.c
 * @author  dao
 * @version 0.2.1
 * @brief   .md 变更只读语义保真风险雷达（DAO-066）：
 *          复用 dao_couple.c 单次 git diff 原始输出，仅对变更且未删除的 .md 文件
 *          提取 3 类纯机械只读线索（DIFF_SYM / DIFF_NUM / DIFF_SHRINK），永不阻断退出码。
 *          纯 C11、DM v3.4.0 原语与 SLUB 标签、0 goto、0 泄漏。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <ctype.h>  /* isalnum / isalpha / isdigit / isspace / tolower */
#include <string.h> /* memchr / memcmp / memset / strchr / strcmp / strlen / strstr */

#define DAO__FID_MAX_PER_FILE 20u
#define DAO__FID_GIT_TIMEOUT_MS 15000u
#define DAO__FID_MAX_FILE_BYTES ((size_t)4u * 1024u * 1024u)

/* ==========================================================================
 * 通用辅助：信号追加、路径判断与 git ref 校验
 * ========================================================================== */

static bool_t dao__fid_is_md(dm_in const char *pcPath)
{
  size_t uLen = 0u;

  if (NULL == pcPath)
  {
    return DM_FALSE;
  }
  uLen = strlen(pcPath);
  if (uLen < 3u)
  {
    return DM_FALSE;
  }
  return (0 == dao_strcasecmp(pcPath + uLen - 3u, ".md")) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__fid_valid_ref(dm_in const char *pcRef)
{
  const char *pcP = pcRef;

  if ((NULL == pcRef) || ('\0' == pcRef[0]) || ('-' == pcRef[0]))
  {
    return DM_FALSE;
  }
  while ('\0' != *pcP)
  {
    unsigned char u8Ch = (unsigned char)*pcP++;
    if ((u8Ch < 0x20u) || (0x7Fu == u8Ch) || (0 != isspace((int)u8Ch)))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dao__fid_add_signal(dm_io dao_couple_report_st *pstRep, dm_in const char *pcKind,
                                dm_in const char *pcFile, dm_in const char *pcToken,
                                dm_in const char *pcMsg)
{
  dao_fidelity_signal_st *pstSig = NULL;

  if (NULL == pstRep)
  {
    return;
  }
  if (pstRep->uFidelityLen == pstRep->uFidelityCap)
  {
    size_t uNewCap = (0u != pstRep->uFidelityCap) ? (pstRep->uFidelityCap * 2u) : 16u;
    dao_fidelity_signal_st *pstNew = (dao_fidelity_signal_st *)dao_mem_realloc(
        pstRep->pstFidelity, uNewCap * sizeof(dao_fidelity_signal_st), DAO_MEM_TAG_UTIL);
    if (NULL == pstNew)
    {
      return;
    }
    pstRep->pstFidelity = pstNew;
    pstRep->uFidelityCap = uNewCap;
  }
  pstSig = &pstRep->pstFidelity[pstRep->uFidelityLen++];
  pstSig->pcKind = dao_strdup_tag((NULL != pcKind) ? pcKind : "", DAO_MEM_TAG_UTIL);
  pstSig->pcFile = dao_strdup_tag((NULL != pcFile) ? pcFile : "", DAO_MEM_TAG_UTIL);
  pstSig->pcToken = dao_strdup_tag((NULL != pcToken) ? pcToken : "", DAO_MEM_TAG_UTIL);
  pstSig->pcMessage = dao_strdup_tag((NULL != pcMsg) ? pcMsg : "", DAO_MEM_TAG_UTIL);
  return;
}

/* ==========================================================================
 * 新版全文读取（严格对齐 diff 模式：staged / A..B / 工作区磁盘）
 * ========================================================================== */

static bool_t dao__fid_git_show(dm_in const char *pcRepo, dm_in const char *pcSpec,
                                dm_out dao_sb_st *pstOut)
{
  const char *apcCmd[6];
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;

  dao_sb_clear(pstOut);
  apcCmd[0] = "git";
  apcCmd[1] = "-C";
  apcCmd[2] = pcRepo;
  apcCmd[3] = "show";
  apcCmd[4] = pcSpec;
  apcCmd[5] = NULL;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcCmd;
  stCfg.u32TimeoutMs = DAO__FID_GIT_TIMEOUT_MS;
  stCfg.uMaxOutBytes = DAO__FID_MAX_FILE_BYTES;
  if (DM_OK != dao_plat_spawn_sync(&stCfg, &stRes))
  {
    dao_spawn_res_free(&stRes);
    return DM_FALSE;
  }
  if ((DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) && (0 == stRes.i64ExitCode))
  {
    const char *pcData = (NULL != stRes.stStdout.pcData) ? stRes.stStdout.pcData : "";
    size_t uLen = stRes.stStdout.uLen;
    if (NULL == memchr(pcData, '\0', uLen))
    {
      if ((uLen >= 3u) && (0xEFu == (unsigned char)pcData[0]) &&
          (0xBBu == (unsigned char)pcData[1]) && (0xBFu == (unsigned char)pcData[2]))
      {
        (void)dao_sb_append_n(pstOut, pcData + 3u, uLen - 3u);
      }
      else
      {
        dao_sb_free(pstOut);
        *pstOut = stRes.stStdout;
        dao_sb_init(&stRes.stStdout);
      }
      bOk = DM_TRUE;
    }
  }
  dao_spawn_res_free(&stRes);
  return bOk;
}

static bool_t dao__fid_read_new_text(dm_in const char *pcRepo,
                                     dm_in const dao_couple_opt_st *pstOpt,
                                     dm_in bool_t bUsedStaged, dm_in const char *pcRelPath,
                                     dm_out dao_sb_st *pstOut)
{
  const char *pcBase = (NULL != pstOpt) ? pstOpt->pcBase : NULL;
  const char *pcDots = NULL;

  dao_sb_clear(pstOut);
  if ((NULL == pcRepo) || (NULL == pcRelPath) || ('\0' == pcRelPath[0]))
  {
    return DM_FALSE;
  }

  /* 1. --staged（或无 HEAD 回退 --staged）：严格读索引版本 git show :<path> */
  if (DM_TRUE == bUsedStaged)
  {
    dao_sb_st stSpec;
    bool_t bOk = DM_FALSE;
    dao_sb_init(&stSpec);
    (void)dao_sb_append_ch(&stSpec, ':');
    (void)dao_sb_append(&stSpec, pcRelPath);
    bOk = dao__fid_git_show(pcRepo, stSpec.pcData, pstOut);
    dao_sb_free(&stSpec);
    return bOk;
  }

  /* 2. pcBase 含 ".."（A..B / A...B / A..）：提取右端 ref B 读 git show <B>:<path> */
  if ((NULL != pcBase) && ('\0' != pcBase[0]))
  {
    pcDots = strstr(pcBase, "..");
    if (NULL != pcDots)
    {
      const char *pcRight = pcDots + 2u;
      dao_sb_st stSpec;
      bool_t bOk = DM_FALSE;

      if ('.' == *pcRight)
      {
        pcRight++;
      }
      if ('\0' == *pcRight)
      {
        pcRight = "HEAD";
      }
      if (DM_FALSE == dao__fid_valid_ref(pcRight))
      {
        return DM_FALSE;
      }
      dao_sb_init(&stSpec);
      (void)dao_sb_append(&stSpec, pcRight);
      (void)dao_sb_append_ch(&stSpec, ':');
      (void)dao_sb_append(&stSpec, pcRelPath);
      bOk = dao__fid_git_show(pcRepo, stSpec.pcData, pstOut);
      dao_sb_free(&stSpec);
      return bOk;
    }
  }

  /* 3. 其余（单 ref --base A 或默认 HEAD）：读工作区磁盘文件 */
  {
    dao_sb_st stFull;
    char *pcBuf = NULL;
    size_t uLen = 0u;
    bool_t bOk = DM_FALSE;

    dao_sb_init(&stFull);
    (void)dao_plat_path_join(&stFull, pcRepo, pcRelPath);
    if ((DM_TRUE == dao_plat_path_is_file(stFull.pcData)) &&
        (DM_OK == dm_fs_read_file(stFull.pcData, DAO__FID_MAX_FILE_BYTES, &pcBuf, &uLen)))
    {
      if (NULL == memchr(pcBuf, '\0', uLen))
      {
        const char *pcText = pcBuf;
        size_t uTextLen = uLen;
        if ((uTextLen >= 3u) && (0xEFu == (unsigned char)pcText[0]) &&
            (0xBBu == (unsigned char)pcText[1]) && (0xBFu == (unsigned char)pcText[2]))
        {
          pcText += 3u;
          uTextLen -= 3u;
        }
        (void)dao_sb_append_n(pstOut, pcText, uTextLen);
        bOk = DM_TRUE;
      }
      dm_free(pcBuf);
    }
    dao_sb_free(&stFull);
    return bOk;
  }
}

/* ==========================================================================
 * 候选提取：DIFF_SYM（反引号符号）与 DIFF_NUM（比较符/单位阈值数字）
 * ========================================================================== */

static bool_t dao__fid_sym_eligible(dm_in const char *pcStr, dm_in size_t uLen)
{
  size_t uI = 0u;

  if (uLen < 3u)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    unsigned char u8Ch = (unsigned char)pcStr[uI];
    if ((0 != isalpha((int)u8Ch)) || ('/' == u8Ch) || ('_' == u8Ch) || ('-' == u8Ch))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__fid_extract_syms(dm_in const char *pcLine, dm_in size_t uLen,
                                  dm_io dao_sv_st *pstSymCands)
{
  size_t uI = 0u;
  dao_sb_st stTok;

  dao_sb_init(&stTok);
  while (uI < uLen)
  {
    size_t uTicks = 0u;
    size_t uContentStart = 0u;
    size_t uJ = 0u;
    bool_t bClosed = DM_FALSE;

    if ('`' != pcLine[uI])
    {
      uI++;
      continue;
    }
    while ((uI + uTicks < uLen) && ('`' == pcLine[uI + uTicks]))
    {
      uTicks++;
    }
    /* 三连及以上反引号视为围栏标记，直接跳过 */
    if (uTicks >= 3u)
    {
      uI += uTicks;
      continue;
    }
    uContentStart = uI + uTicks;
    uJ = uContentStart;
    while (uJ < uLen)
    {
      if ('`' == pcLine[uJ])
      {
        size_t uCloseTicks = 0u;
        while ((uJ + uCloseTicks < uLen) && ('`' == pcLine[uJ + uCloseTicks]))
        {
          uCloseTicks++;
        }
        if (uCloseTicks == uTicks)
        {
          const char *pcSpan = pcLine + uContentStart;
          size_t uSpanLen = uJ - uContentStart;
          while ((uSpanLen > 0u) && (0 != isspace((unsigned char)*pcSpan)))
          {
            pcSpan++;
            uSpanLen--;
          }
          while ((uSpanLen > 0u) && (0 != isspace((unsigned char)pcSpan[uSpanLen - 1u])))
          {
            uSpanLen--;
          }
          if (DM_TRUE == dao__fid_sym_eligible(pcSpan, uSpanLen))
          {
            dao_sb_clear(&stTok);
            (void)dao_sb_append_n(&stTok, pcSpan, uSpanLen);
            if ((NULL != stTok.pcData) && (DM_FALSE == dao_sv_contains(pstSymCands, stTok.pcData)))
            {
              (void)dao_sv_push(pstSymCands, stTok.pcData);
            }
          }
          uI = uJ + uCloseTicks;
          bClosed = DM_TRUE;
          break;
        }
        uJ += uCloseTicks;
      }
      else
      {
        uJ++;
      }
    }
    if (DM_FALSE == bClosed)
    {
      uI = uContentStart;
    }
  }
  dao_sb_free(&stTok);
  return;
}

typedef enum dao__fid_comp
{
  DAO__FID_COMP_NONE = 0,
  DAO__FID_COMP_LE, /* ≤, <=, 不超过, 不超, 最多, 至多, 上限 | 右侧后缀: 以内/以下/封口/封顶/上限/为止 */
  DAO__FID_COMP_GE, /* ≥, >=, 不少于, 不低于, 至少, 最少     | 右侧后缀: 及以上/以上 */
  DAO__FID_COMP_LT, /* <, 小于, 低于, 少于 */
  DAO__FID_COMP_GT, /* >, 大于, 高于, 超过 */
  DAO__FID_COMP_EQ, /* =, == */
  DAO__FID_COMP_NE  /* !=, ≠ */
} dao__fid_comp_et;

typedef struct dao__fid_num_cand
{
  char *pcNum;            /* 规范数字串，如 "2" / "48" / "1.0" */
  dao__fid_comp_et eComp; /* 归一化比较类 */
  char *pcUnit;           /* 归一化右单位/量词串（ASCII 小写，秒->s，分->min，无单位为 ""） */
  char *pcSnip;           /* 原文片段展示，如 "≤ 5 条" / "最多 2 轮" / "48 KB" */
} dao__fid_num_cand_st;

typedef struct dao__fid_num_vec
{
  dao__fid_num_cand_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao__fid_num_vec_st;

typedef struct dao__fid_op_rule
{
  const char *pcTok;
  size_t uLen;
  dao__fid_comp_et eComp;
} dao__fid_op_rule_st;

static void dao__fid_num_vec_init(dm_out dao__fid_num_vec_st *pstV)
{
  if (NULL != pstV)
  {
    memset(pstV, 0, sizeof(*pstV));
  }
  return;
}

static void dao__fid_num_vec_free(dm_io dao__fid_num_vec_st *pstV)
{
  size_t uI = 0u;

  if (NULL == pstV)
  {
    return;
  }
  for (uI = 0u; uI < pstV->uLen; uI++)
  {
    dao_mem_free(pstV->pstItems[uI].pcNum);
    dao_mem_free(pstV->pstItems[uI].pcUnit);
    dao_mem_free(pstV->pstItems[uI].pcSnip);
  }
  dao_mem_free(pstV->pstItems);
  memset(pstV, 0, sizeof(*pstV));
  return;
}

static void dao__fid_num_vec_push_uniq(dm_io dao__fid_num_vec_st *pstV, dm_in const char *pcNum,
                                       dm_in dao__fid_comp_et eComp, dm_in const char *pcNormUnit,
                                       dm_in const char *pcSnip)
{
  const char *pcUnit = (NULL != pcNormUnit) ? pcNormUnit : "";
  const char *pcDisp = (NULL != pcSnip) ? pcSnip : pcNum;
  size_t uI = 0u;
  char *pcNumDup = NULL;
  char *pcUnitDup = NULL;
  char *pcSnipDup = NULL;

  if ((NULL == pstV) || (NULL == pcNum) || ('\0' == pcNum[0]))
  {
    return;
  }
  for (uI = 0u; uI < pstV->uLen; uI++)
  {
    const dao__fid_num_cand_st *pstCur = &pstV->pstItems[uI];
    const char *pcCurUnit = (NULL != pstCur->pcUnit) ? pstCur->pcUnit : "";
    if ((pstCur->eComp == eComp) && (0 == strcmp(pstCur->pcNum, pcNum)) &&
        (0 == strcmp(pcCurUnit, pcUnit)))
    {
      return;
    }
  }
  if (pstV->uLen == pstV->uCap)
  {
    size_t uNewCap = (0u != pstV->uCap) ? (pstV->uCap * 2u) : 16u;
    dao__fid_num_cand_st *pstNew = (dao__fid_num_cand_st *)dao_mem_realloc(
        pstV->pstItems, uNewCap * sizeof(dao__fid_num_cand_st), DAO_MEM_TAG_UTIL);
    if (NULL == pstNew)
    {
      return;
    }
    pstV->pstItems = pstNew;
    pstV->uCap = uNewCap;
  }
  pcNumDup = dao_strdup_tag(pcNum, DAO_MEM_TAG_UTIL);
  pcUnitDup = dao_strdup_tag(pcUnit, DAO_MEM_TAG_UTIL);
  pcSnipDup = dao_strdup_tag((NULL != pcDisp) ? pcDisp : pcNum, DAO_MEM_TAG_UTIL);
  if ((NULL == pcNumDup) || (NULL == pcUnitDup) || (NULL == pcSnipDup))
  {
    dao_mem_free(pcNumDup);
    dao_mem_free(pcUnitDup);
    dao_mem_free(pcSnipDup);
    return;
  }
  pstV->pstItems[pstV->uLen].pcNum = pcNumDup;
  pstV->pstItems[pstV->uLen].eComp = eComp;
  pstV->pstItems[pstV->uLen].pcUnit = pcUnitDup;
  pstV->pstItems[pstV->uLen].pcSnip = pcSnipDup;
  pstV->uLen++;
  return;
}

static bool_t dao__fid_is_md_wrap(dm_in unsigned char u8Ch)
{
  return ((' ' == u8Ch) || ('\t' == u8Ch) || ('`' == u8Ch) || ('*' == u8Ch)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__fid_is_ordinal_left(dm_in const char *pcText, dm_in size_t uNumStart)
{
  size_t uPos = uNumStart;

  if (NULL == pcText)
  {
    return DM_FALSE;
  }
  while ((uPos > 0u) && (DM_TRUE == dao__fid_is_md_wrap((unsigned char)pcText[uPos - 1u])))
  {
    uPos--;
  }
  /* UTF-8 第 (\xe7\xac\xac) */
  if ((uPos >= 3u) && (0 == memcmp(pcText + uPos - 3u, "\xe7\xac\xac", 3u)))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static dao__fid_comp_et dao__fid_match_left_comp_ctx(dm_in const char *pcText,
                                                     dm_in size_t uNumStart,
                                                     dm_out size_t *puCompStart)
{
  static const dao__fid_op_rule_st s_astLeftOps[] = {
      /* 9 字节中文比较词（最长前缀优先：不超过/不少于/不低于 优先于 超过/少于/低于） */
      {"\xe4\xb8\x8d\xe8\xb6\x85\xe8\xbf\x87", 9u, DAO__FID_COMP_LE}, /* 不超过 */
      {"\xe4\xb8\x8d\xe5\xb0\x91\xe4\xba\x8e", 9u, DAO__FID_COMP_GE}, /* 不少于 */
      {"\xe4\xb8\x8d\xe4\xbd\x8e\xe4\xba\x8e", 9u, DAO__FID_COMP_GE}, /* 不低于 */
      /* 6 字节中文比较词 */
      {"\xe4\xb8\x8d\xe8\xb6\x85", 6u, DAO__FID_COMP_LE}, /* 不超 */
      {"\xe6\x9c\x80\xe5\xa4\x9a", 6u, DAO__FID_COMP_LE}, /* 最多 */
      {"\xe8\x87\xb3\xe5\xa4\x9a", 6u, DAO__FID_COMP_LE}, /* 至多 */
      {"\xe4\xb8\x8a\xe9\x99\x90", 6u, DAO__FID_COMP_LE}, /* 上限 */
      {"\xe8\x87\xb3\xe5\xb0\x91", 6u, DAO__FID_COMP_GE}, /* 至少 */
      {"\xe6\x9c\x80\xe5\xb0\x91", 6u, DAO__FID_COMP_GE}, /* 最少 */
      {"\xe5\xb0\x8f\xe4\xba\x8e", 6u, DAO__FID_COMP_LT}, /* 小于 */
      {"\xe4\xbd\x8e\xe4\xba\x8e", 6u, DAO__FID_COMP_LT}, /* 低于 */
      {"\xe5\xb0\x91\xe4\xba\x8e", 6u, DAO__FID_COMP_LT}, /* 少于 */
      {"\xe5\xa4\xa7\xe4\xba\x8e", 6u, DAO__FID_COMP_GT}, /* 大于 */
      {"\xe9\xab\x98\xe4\xba\x8e", 6u, DAO__FID_COMP_GT}, /* 高于 */
      {"\xe8\xb6\x85\xe8\xbf\x87", 6u, DAO__FID_COMP_GT}, /* 超过 */
      /* 3 字节 UTF-8 比较符 */
      {"\xe2\x89\xa4", 3u, DAO__FID_COMP_LE}, /* ≤ */
      {"\xe2\x89\xa5", 3u, DAO__FID_COMP_GE}, /* ≥ */
      {"\xe2\x89\xa0", 3u, DAO__FID_COMP_NE}, /* ≠ */
      /* 2 字节 ASCII 比较符 */
      {"<=", 2u, DAO__FID_COMP_LE},
      {">=", 2u, DAO__FID_COMP_GE},
      {"!=", 2u, DAO__FID_COMP_NE}
  };
  size_t uPos = uNumStart;
  size_t uIdx = 0u;
  bool_t bHadSpace = DM_FALSE;

  if (NULL != puCompStart)
  {
    *puCompStart = uNumStart;
  }
  if (NULL == pcText)
  {
    return DAO__FID_COMP_NONE;
  }
  while ((uPos > 0u) && (DM_TRUE == dao__fid_is_md_wrap((unsigned char)pcText[uPos - 1u])))
  {
    if ((' ' == pcText[uPos - 1u]) || ('\t' == pcText[uPos - 1u]))
    {
      bHadSpace = DM_TRUE;
    }
    uPos--;
  }
  for (uIdx = 0u; uIdx < (sizeof(s_astLeftOps) / sizeof(s_astLeftOps[0])); uIdx++)
  {
    size_t uOpLen = s_astLeftOps[uIdx].uLen;
    if ((uPos >= uOpLen) && (0 == memcmp(pcText + uPos - uOpLen, s_astLeftOps[uIdx].pcTok, uOpLen)))
    {
      if (NULL != puCompStart)
      {
        *puCompStart = uPos - uOpLen;
      }
      return s_astLeftOps[uIdx].eComp;
    }
  }
  /* ASCII ==（排除三连等号 ===） */
  if ((uPos >= 2u) && (0 == memcmp(pcText + uPos - 2u, "==", 2u)))
  {
    if (!((uPos >= 3u) && ('=' == pcText[uPos - 3u])))
    {
      if (NULL != puCompStart)
      {
        *puCompStart = uPos - 2u;
      }
      return DAO__FID_COMP_EQ;
    }
    return DAO__FID_COMP_NONE;
  }
  /* ASCII =（键值阈值如 timeout=30 / limit = 100；排除三连等号 ===） */
  if ((uPos >= 1u) && ('=' == pcText[uPos - 1u]))
  {
    size_t uEq = uPos - 1u;
    if (!((uEq >= 2u) && ('=' == pcText[uEq - 1u]) && ('=' == pcText[uEq - 2u])))
    {
      if (NULL != puCompStart)
      {
        *puCompStart = uEq;
      }
      return DAO__FID_COMP_EQ;
    }
    return DAO__FID_COMP_NONE;
  }
  /* ASCII < */
  if ((uPos >= 1u) && ('<' == pcText[uPos - 1u]))
  {
    if (NULL != puCompStart)
    {
      *puCompStart = uPos - 1u;
    }
    return DAO__FID_COMP_LT;
  }
  /* ASCII >（排除箭头 -> / -->、HTML 闭合标签 </tag>、以及按当前行起算的 Markdown 引用块 > 5.） */
  if ((uPos >= 1u) && ('>' == pcText[uPos - 1u]))
  {
    size_t uGt = uPos - 1u;
    if (uGt > 0u)
    {
      unsigned char u8Prev = (unsigned char)pcText[uGt - 1u];
      if (('-' == u8Prev) || ('/' == u8Prev) || ('"' == u8Prev) || ('\'' == u8Prev) ||
          (0 != isalpha((int)u8Prev)) || (0 != isdigit((int)u8Prev)))
      {
        return DAO__FID_COMP_NONE;
      }
    }
    if (DM_TRUE == bHadSpace)
    {
      size_t uLineStart = uGt;
      size_t uK = 0u;
      bool_t bOnlyQuotePrefix = DM_TRUE;
      while ((uLineStart > 0u) && ('\n' != pcText[uLineStart - 1u]))
      {
        uLineStart--;
      }
      for (uK = uLineStart; uK < uGt; uK++)
      {
        if ((' ' != pcText[uK]) && ('\t' != pcText[uK]) && ('>' != pcText[uK]))
        {
          bOnlyQuotePrefix = DM_FALSE;
          break;
        }
      }
      if (DM_TRUE == bOnlyQuotePrefix)
      {
        return DAO__FID_COMP_NONE;
      }
    }
    if (NULL != puCompStart)
    {
      *puCompStart = uGt;
    }
    return DAO__FID_COMP_GT;
  }
  return DAO__FID_COMP_NONE;
}

static size_t dao__fid_match_right_unit_ctx(dm_in const char *pcText, dm_in size_t uLen,
                                            dm_in size_t uNumEnd, dm_out char *pcNormUnit,
                                            dm_in size_t uNormCap)
{
  static const char *const s_apcZhUnits[] = {
      "\xe5\xb0\x8f\xe6\x97\xb6", /* 小时 */
      "\xe7\xa7\x92",             /* 秒 */
      "\xe5\x88\x86",             /* 分 */
      "\xe5\xa4\xa9",             /* 天 */
      "\xe9\x95\x9c",             /* 镜 */
      "\xe5\xbc\xa0",             /* 张 */
      "\xe6\x9d\xa1",             /* 条 */
      "\xe9\xa1\xb9",             /* 项 */
      "\xe8\xb7\xaf",             /* 路 */
      "\xe8\xbd\xae",             /* 轮 */
      "\xe6\xac\xa1",             /* 次 */
      "\xe8\xa1\x8c",             /* 行 */
      "\xe5\xad\x97",             /* 字 */
      "\xe5\xb1\x82",             /* 层 */
      "\xe6\xa1\xa3",             /* 档 */
      "\xe8\xb7\xb3"              /* 跳 */
  };
  static const char *const s_apcAsciiUnits[] = {"LUFS", "KB", "kb", "MB", "mb", "GB", "gb",
                                                "ms",   "min", "fps", "dB", "db", "B",  "s"};
  size_t uPos = uNumEnd;
  size_t uRem = 0u;
  size_t uIdx = 0u;

  if ((NULL != pcNormUnit) && (uNormCap > 0u))
  {
    pcNormUnit[0] = '\0';
  }
  if (NULL == pcText)
  {
    return uNumEnd;
  }
  while ((uPos < uLen) && (DM_TRUE == dao__fid_is_md_wrap((unsigned char)pcText[uPos])))
  {
    uPos++;
  }
  if (uPos >= uLen)
  {
    return uNumEnd;
  }
  uRem = uLen - uPos;
  if ('%' == pcText[uPos])
  {
    if ((NULL != pcNormUnit) && (uNormCap >= 2u))
    {
      pcNormUnit[0] = '%';
      pcNormUnit[1] = '\0';
    }
    return uPos + 1u;
  }
  for (uIdx = 0u; uIdx < (sizeof(s_apcAsciiUnits) / sizeof(s_apcAsciiUnits[0])); uIdx++)
  {
    size_t uUl = strlen(s_apcAsciiUnits[uIdx]);
    if ((uRem >= uUl) && (0 == memcmp(pcText + uPos, s_apcAsciiUnits[uIdx], uUl)))
    {
      if ((uPos + uUl == uLen) || (0 == isalpha((unsigned char)pcText[uPos + uUl])))
      {
        if ((NULL != pcNormUnit) && (uNormCap > uUl))
        {
          size_t uK = 0u;
          for (uK = 0u; uK < uUl; uK++)
          {
            pcNormUnit[uK] = (char)tolower((unsigned char)s_apcAsciiUnits[uIdx][uK]);
          }
          pcNormUnit[uUl] = '\0';
        }
        return uPos + uUl;
      }
    }
  }
  for (uIdx = 0u; uIdx < (sizeof(s_apcZhUnits) / sizeof(s_apcZhUnits[0])); uIdx++)
  {
    size_t uUl = strlen(s_apcZhUnits[uIdx]);
    if ((uRem >= uUl) && (0 == memcmp(pcText + uPos, s_apcZhUnits[uIdx], uUl)))
    {
      const char *pcNorm = s_apcZhUnits[uIdx];
      size_t uNormLen = uUl;
      /* 时间等价归一化：秒 -> "s"，分 -> "min" */
      if ((3u == uUl) && (0 == memcmp(s_apcZhUnits[uIdx], "\xe7\xa7\x92", 3u)))
      {
        pcNorm = "s";
        uNormLen = 1u;
      }
      else if ((3u == uUl) && (0 == memcmp(s_apcZhUnits[uIdx], "\xe5\x88\x86", 3u)))
      {
        pcNorm = "min";
        uNormLen = 3u;
      }
      if ((NULL != pcNormUnit) && (uNormCap > uNormLen))
      {
        memcpy(pcNormUnit, pcNorm, uNormLen);
        pcNormUnit[uNormLen] = '\0';
      }
      return uPos + uUl;
    }
  }
  return uNumEnd;
}

static dao__fid_comp_et dao__fid_match_right_suffix_comp(dm_in const char *pcText,
                                                         dm_in size_t uLen,
                                                         dm_in size_t uAfterUnit,
                                                         dm_out size_t *puSuffixEnd)
{
  static const dao__fid_op_rule_st s_astRightSuf[] = {
      {"\xe5\x8f\x8a\xe4\xbb\xa5\xe4\xb8\x8a", 9u, DAO__FID_COMP_GE}, /* 及以上 */
      {"\xe4\xbb\xa5\xe5\x86\x85", 6u, DAO__FID_COMP_LE},             /* 以内 */
      {"\xe4\xbb\xa5\xe4\xb8\x8b", 6u, DAO__FID_COMP_LE},             /* 以下 */
      {"\xe5\xb0\x81\xe5\x8f\xa3", 6u, DAO__FID_COMP_LE},             /* 封口 */
      {"\xe5\xb0\x81\xe9\xa1\xb6", 6u, DAO__FID_COMP_LE},             /* 封顶 */
      {"\xe4\xb8\x8a\xe9\x99\x90", 6u, DAO__FID_COMP_LE},             /* 上限 */
      {"\xe4\xb8\xba\xe6\xad\xa2", 6u, DAO__FID_COMP_LE},             /* 为止 */
      {"\xe4\xbb\xa5\xe4\xb8\x8a", 6u, DAO__FID_COMP_GE}              /* 以上 */
  };
  size_t uPos = uAfterUnit;
  size_t uRem = 0u;
  size_t uIdx = 0u;

  if (NULL != puSuffixEnd)
  {
    *puSuffixEnd = uAfterUnit;
  }
  if (NULL == pcText)
  {
    return DAO__FID_COMP_NONE;
  }
  while ((uPos < uLen) && (DM_TRUE == dao__fid_is_md_wrap((unsigned char)pcText[uPos])))
  {
    uPos++;
  }
  if (uPos >= uLen)
  {
    return DAO__FID_COMP_NONE;
  }
  uRem = uLen - uPos;
  for (uIdx = 0u; uIdx < (sizeof(s_astRightSuf) / sizeof(s_astRightSuf[0])); uIdx++)
  {
    size_t uSl = s_astRightSuf[uIdx].uLen;
    if ((uRem >= uSl) && (0 == memcmp(pcText + uPos, s_astRightSuf[uIdx].pcTok, uSl)))
    {
      if (NULL != puSuffixEnd)
      {
        *puSuffixEnd = uPos + uSl;
      }
      return s_astRightSuf[uIdx].eComp;
    }
  }
  return DAO__FID_COMP_NONE;
}

static void dao__fid_extract_nums(dm_in const char *pcLine, dm_in size_t uLen,
                                  dm_io dao__fid_num_vec_st *pstNumCands)
{
  size_t uI = 0u;
  dao_sb_st stNum;
  dao_sb_st stSnip;

  dao_sb_init(&stNum);
  dao_sb_init(&stSnip);
  while (uI < uLen)
  {
    size_t uStart = 0u;
    size_t uEnd = 0u;
    size_t uCompStart = 0u;
    size_t uUnitEnd = 0u;
    size_t uSnipEnd = 0u;
    dao__fid_comp_et eComp = DAO__FID_COMP_NONE;
    char acNormUnit[32];

    if (0 == isdigit((unsigned char)pcLine[uI]))
    {
      uI++;
      continue;
    }
    /* 若数字紧跟在字母、下划线或小数点后（如 v2 / S6 / 0.2.1），跳过整个段 */
    if (uI > 0u)
    {
      unsigned char u8Prev = (unsigned char)pcLine[uI - 1u];
      if ((0 != isalpha((int)u8Prev)) || ('_' == u8Prev) || ('.' == u8Prev))
      {
        while ((uI < uLen) && (0 != isdigit((unsigned char)pcLine[uI])))
        {
          uI++;
        }
        continue;
      }
    }

    uStart = uI;
    while ((uI < uLen) && (0 != isdigit((unsigned char)pcLine[uI])))
    {
      uI++;
    }
    /* 可选小数部分；若出现双小数点（如版本号 0.2.1）则整段跳过 */
    if ((uI + 1u < uLen) && ('.' == pcLine[uI]) && (0 != isdigit((unsigned char)pcLine[uI + 1u])))
    {
      uI++;
      while ((uI < uLen) && (0 != isdigit((unsigned char)pcLine[uI])))
      {
        uI++;
      }
      if ((uI + 1u < uLen) && ('.' == pcLine[uI]) &&
          (0 != isdigit((unsigned char)pcLine[uI + 1u])))
      {
        while ((uI < uLen) && (('.' == pcLine[uI]) || (0 != isdigit((unsigned char)pcLine[uI]))))
        {
          uI++;
        }
        continue;
      }
    }
    uEnd = uI;

    /* 序数免疫（如 第 2 轮 不进入阈值候选） */
    if (DM_TRUE == dao__fid_is_ordinal_left(pcLine, uStart))
    {
      continue;
    }

    acNormUnit[0] = '\0';
    eComp = dao__fid_match_left_comp_ctx(pcLine, uStart, &uCompStart);
    uUnitEnd = dao__fid_match_right_unit_ctx(pcLine, uLen, uEnd, acNormUnit, sizeof(acNormUnit));
    uSnipEnd = uUnitEnd;
    if (DAO__FID_COMP_NONE == eComp)
    {
      size_t uSufEnd = uUnitEnd;
      eComp = dao__fid_match_right_suffix_comp(pcLine, uLen, uUnitEnd, &uSufEnd);
      if (DAO__FID_COMP_NONE != eComp)
      {
        uSnipEnd = uSufEnd;
      }
    }
    if ((DAO__FID_COMP_NONE != eComp) || ('\0' != acNormUnit[0]))
    {
      dao_sb_clear(&stNum);
      (void)dao_sb_append_n(&stNum, pcLine + uStart, uEnd - uStart);
      if (NULL != stNum.pcData)
      {
        dao_sb_clear(&stSnip);
        (void)dao_sb_append_n(&stSnip, pcLine + uCompStart, uSnipEnd - uCompStart);
        dao__fid_num_vec_push_uniq(pstNumCands, stNum.pcData, eComp, acNormUnit,
                                   (NULL != stSnip.pcData) ? stSnip.pcData : stNum.pcData);
      }
    }
  }
  dao_sb_free(&stSnip);
  dao_sb_free(&stNum);
  return;
}

static bool_t dao__fid_num_cand_in_text(dm_in const char *pcText, dm_in size_t uTextLen,
                                        dm_in const dao__fid_num_cand_st *pstCand)
{
  size_t uNumLen = 0u;
  const char *pcPos = pcText;
  const char *pcCandUnit = "";
  bool_t bHasComp = DM_FALSE;
  bool_t bHasUnit = DM_FALSE;

  if ((NULL == pcText) || (NULL == pstCand) || (NULL == pstCand->pcNum) ||
      ('\0' == pstCand->pcNum[0]))
  {
    return DM_FALSE;
  }
  uNumLen = strlen(pstCand->pcNum);
  pcCandUnit = (NULL != pstCand->pcUnit) ? pstCand->pcUnit : "";
  bHasComp = (DAO__FID_COMP_NONE != pstCand->eComp) ? DM_TRUE : DM_FALSE;
  bHasUnit = ('\0' != pcCandUnit[0]) ? DM_TRUE : DM_FALSE;

  while (NULL != (pcPos = strstr(pcPos, pstCand->pcNum)))
  {
    size_t uOff = (size_t)(pcPos - pcText);
    bool_t bLeftOk = DM_TRUE;
    bool_t bRightOk = DM_TRUE;

    if (uOff + uNumLen > uTextLen)
    {
      break;
    }
    if (uOff > 0u)
    {
      unsigned char u8Prev = (unsigned char)pcText[uOff - 1u];
      if ((0 != isdigit((int)u8Prev)) || (0 != isalpha((int)u8Prev)) || ('_' == u8Prev))
      {
        bLeftOk = DM_FALSE;
      }
      else if (('.' == u8Prev) && (uOff >= 2u) &&
               (0 != isdigit((unsigned char)pcText[uOff - 2u])))
      {
        bLeftOk = DM_FALSE;
      }
    }
    if (uOff + uNumLen < uTextLen)
    {
      unsigned char u8Next = (unsigned char)pcText[uOff + uNumLen];
      if (0 != isdigit((int)u8Next))
      {
        bRightOk = DM_FALSE;
      }
      else if (('.' == u8Next) && (uOff + uNumLen + 1u < uTextLen) &&
               (0 != isdigit((unsigned char)pcText[uOff + uNumLen + 1u])))
      {
        bRightOk = DM_FALSE;
      }
    }
    if ((DM_TRUE == bLeftOk) && (DM_TRUE == bRightOk) &&
        (DM_FALSE == dao__fid_is_ordinal_left(pcText, uOff)))
    {
      size_t uDummyStart = uOff;
      size_t uNewUnitEnd = 0u;
      dao__fid_comp_et eNewComp = dao__fid_match_left_comp_ctx(pcText, uOff, &uDummyStart);
      char acNewUnit[32];

      acNewUnit[0] = '\0';
      uNewUnitEnd = dao__fid_match_right_unit_ctx(pcText, uTextLen, uOff + uNumLen, acNewUnit,
                                                  sizeof(acNewUnit));
      if (DAO__FID_COMP_NONE == eNewComp)
      {
        size_t uDummySuf = uNewUnitEnd;
        eNewComp = dao__fid_match_right_suffix_comp(pcText, uTextLen, uNewUnitEnd, &uDummySuf);
      }

      if ((DM_TRUE == bHasComp) && (DM_TRUE == bHasUnit))
      {
        if ((eNewComp == pstCand->eComp) && (0 == strcmp(acNewUnit, pcCandUnit)))
        {
          return DM_TRUE;
        }
      }
      else if (DM_TRUE == bHasComp)
      {
        if (eNewComp == pstCand->eComp)
        {
          return DM_TRUE;
        }
      }
      else if (DM_TRUE == bHasUnit)
      {
        if (0 == strcmp(acNewUnit, pcCandUnit))
        {
          return DM_TRUE;
        }
      }
    }
    pcPos++;
  }
  return DM_FALSE;
}

static bool_t dao__fid_is_word_ch(dm_in unsigned char u8Ch)
{
  return ((0 != isalnum((int)u8Ch)) || ('_' == u8Ch)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__fid_sym_in_text(dm_in const char *pcText, dm_in size_t uTextLen,
                                   dm_in const char *pcSym)
{
  size_t uSymLen = 0u;
  const char *pcPos = pcText;
  bool_t bLeftWord = DM_FALSE;
  bool_t bRightWord = DM_FALSE;

  if ((NULL == pcText) || (NULL == pcSym) || ('\0' == pcSym[0]))
  {
    return DM_FALSE;
  }
  uSymLen = strlen(pcSym);
  bLeftWord = dao__fid_is_word_ch((unsigned char)pcSym[0]);
  bRightWord = dao__fid_is_word_ch((unsigned char)pcSym[uSymLen - 1u]);
  while (NULL != (pcPos = strstr(pcPos, pcSym)))
  {
    size_t uOff = (size_t)(pcPos - pcText);
    bool_t bLeftOk = DM_TRUE;
    bool_t bRightOk = DM_TRUE;

    if ((DM_TRUE == bLeftWord) && (uOff > 0u) &&
        (DM_TRUE == dao__fid_is_word_ch((unsigned char)pcText[uOff - 1u])))
    {
      bLeftOk = DM_FALSE;
    }
    if ((DM_TRUE == bRightWord) && (uOff + uSymLen < uTextLen) &&
        (DM_TRUE == dao__fid_is_word_ch((unsigned char)pcText[uOff + uSymLen])))
    {
      bRightOk = DM_FALSE;
    }
    if ((DM_TRUE == bLeftOk) && (DM_TRUE == bRightOk))
    {
      return DM_TRUE;
    }
    pcPos++;
  }
  return DM_FALSE;
}

static size_t dao__fid_count_lines(dm_in const char *pcText, dm_in size_t uLen)
{
  size_t uLines = 0u;
  size_t uI = 0u;

  if ((NULL == pcText) || (0u == uLen))
  {
    return 0u;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    if ('\n' == pcText[uI])
    {
      uLines++;
    }
  }
  if ('\n' != pcText[uLen - 1u])
  {
    uLines++;
  }
  return uLines;
}

/* ==========================================================================
 * 单文件评估与统一 diff 扫描入口
 * ========================================================================== */

typedef struct dao__fid_file_ctx
{
  dao_sb_st stPath;
  size_t uAdd;
  size_t uDel;
  dao_sv_st stSymCands;
  dao__fid_num_vec_st stNumCands;
} dao__fid_file_ctx_st;

static void dao__fid_file_ctx_reset(dm_io dao__fid_file_ctx_st *pstCtx)
{
  dao_sb_clear(&pstCtx->stPath);
  pstCtx->uAdd = 0u;
  pstCtx->uDel = 0u;
  dao_sv_free(&pstCtx->stSymCands);
  dao_sv_init(&pstCtx->stSymCands);
  dao__fid_num_vec_free(&pstCtx->stNumCands);
  dao__fid_num_vec_init(&pstCtx->stNumCands);
  return;
}

static void dao__fid_eval_file(dm_in const char *pcRepo, dm_in const dao_couple_opt_st *pstOpt,
                               dm_in bool_t bUsedStaged, dm_in const dao__fid_file_ctx_st *pstCtx,
                               dm_io dao_couple_report_st *pstRep)
{
  dao_sb_st stNewText;
  dao_sb_st stMsg;
  dao_sb_st stTok;
  const char *pcNew = "";
  size_t uNewLen = 0u;
  size_t uNewLines = 0u;
  size_t uEmitted = 0u;
  size_t uIdx = 0u;
  bool_t bHasOld = DM_FALSE;
  size_t uOldLines = 0u;
  bool_t bNetShrink = DM_FALSE;

  if ((NULL == pstCtx->stPath.pcData) || (0u == pstCtx->stPath.uLen) || (0u == pstCtx->uDel))
  {
    return;
  }

  dao_sb_init(&stNewText);
  if (DM_FALSE ==
      dao__fid_read_new_text(pcRepo, pstOpt, bUsedStaged, pstCtx->stPath.pcData, &stNewText))
  {
    dao_sb_free(&stNewText);
    return;
  }
  pcNew = (NULL != stNewText.pcData) ? stNewText.pcData : "";
  uNewLen = stNewText.uLen;
  uNewLines = dao__fid_count_lines(pcNew, uNewLen);

  dao_sb_init(&stMsg);
  dao_sb_init(&stTok);

  /* 1. DIFF_SHRINK（优先输出，防被其他线索挤出单文件上限） */
  bHasOld = (uNewLines + pstCtx->uDel > pstCtx->uAdd) ? DM_TRUE : DM_FALSE;
  uOldLines = (DM_TRUE == bHasOld) ? (uNewLines + pstCtx->uDel - pstCtx->uAdd) : 0u;
  bNetShrink = ((DM_TRUE == bHasOld) && (pstCtx->uDel > pstCtx->uAdd) &&
                (((uint64)(pstCtx->uDel - pstCtx->uAdd) * 100u) > ((uint64)uOldLines * 15u)))
                   ? DM_TRUE
                   : DM_FALSE;
  if ((pstCtx->uDel > 20u) || (DM_TRUE == bNetShrink))
  {
    dao_sb_clear(&stTok);
    dao_sb_clear(&stMsg);
    if ((DM_TRUE == bHasOld) && (pstCtx->uDel > pstCtx->uAdd) && (uOldLines > 0u))
    {
      size_t uPct = (size_t)(((uint64)(pstCtx->uDel - pstCtx->uAdd) * 100u) / (uint64)uOldLines);
      (void)dao_sb_appendf(&stTok, "-%zu/+%zu (-%zu%%)", pstCtx->uDel, pstCtx->uAdd, uPct);
      (void)dao_sb_appendf(
          &stMsg,
          "\xe6\x96\x87\xe4\xbb\xb6\xe5\xa4\xa7\xe5\xb9\x85\xe5\x88\xa0\xe5\x87\x8f\xef\xbc\x9a"
          "\xe5\x88\xa0 %zu \xe8\xa1\x8c\xe3\x80\x81\xe5\xa2\x9e %zu \xe8\xa1\x8c\xef\xbc\x88"
          "\xe6\x96\xb0\xe7\x89\x88\xe5\x85\xb1 %zu \xe8\xa1\x8c\xef\xbc\x8c\xe5\x87\x80\xe7"
          "\xbc\xa9\xe6\xb0\xb4 %zu%%\xef\xbc\x89",
          pstCtx->uDel, pstCtx->uAdd, uNewLines, uPct);
    }
    else
    {
      (void)dao_sb_appendf(&stTok, "-%zu/+%zu (del>20)", pstCtx->uDel, pstCtx->uAdd);
      (void)dao_sb_appendf(
          &stMsg,
          "\xe6\x96\x87\xe4\xbb\xb6\xe5\xa4\xa7\xe5\xb9\x85\xe5\x88\xa0\xe5\x87\x8f\xef\xbc\x9a"
          "\xe5\x88\xa0 %zu \xe8\xa1\x8c\xe3\x80\x81\xe5\xa2\x9e %zu \xe8\xa1\x8c\xef\xbc\x88"
          "\xe6\x96\xb0\xe7\x89\x88\xe5\x85\xb1 %zu \xe8\xa1\x8c\xef\xbc\x8c\xe5\x88\xa0\xe8"
          "\xa1\x8c > 20\xef\xbc\x89",
          pstCtx->uDel, pstCtx->uAdd, uNewLines);
    }
    dao__fid_add_signal(pstRep, "DIFF_SHRINK", pstCtx->stPath.pcData, stTok.pcData, stMsg.pcData);
    uEmitted++;
  }

  /* 2. DIFF_NUM（消失的阈值数字，带比较类与单位/量词上下文校验） */
  for (uIdx = 0u; (uIdx < pstCtx->stNumCands.uLen) && (uEmitted < DAO__FID_MAX_PER_FILE); uIdx++)
  {
    const dao__fid_num_cand_st *pstCand = &pstCtx->stNumCands.pstItems[uIdx];
    if (DM_FALSE == dao__fid_num_cand_in_text(pcNew, uNewLen, pstCand))
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(
          &stMsg,
          "\xe5\x88\xa0\xe9\x99\xa4\xe8\xa1\x8c\xe4\xb8\xad\xe7\x9a\x84\xe9\x98\x88\xe5\x80\xbc"
          "\xe6\x95\xb0\xe5\xad\x97 '%s'\xef\xbc\x88\xe5\x8e\x9f\xe7\x89\x87\xe6\xae\xb5 '%s'"
          "\xef\xbc\x89\xe5\x9c\xa8\xe6\x96\xb0\xe7\x89\x88\xe5\x85\xa8\xe6\x96\x87\xe4\xb8\xad"
          "\xe5\xb7\xb2\xe6\xb6\x88\xe5\xa4\xb1",
          pstCand->pcNum, pstCand->pcSnip);
      dao__fid_add_signal(pstRep, "DIFF_NUM", pstCtx->stPath.pcData, pstCand->pcSnip, stMsg.pcData);
      uEmitted++;
    }
  }

  /* 3. DIFF_SYM（消失的反引号符号/命令/卡号/路径，带词边界校验防子串掩盖） */
  for (uIdx = 0u; (uIdx < pstCtx->stSymCands.uLen) && (uEmitted < DAO__FID_MAX_PER_FILE); uIdx++)
  {
    const char *pcSym = pstCtx->stSymCands.ppcItems[uIdx];
    if (DM_FALSE == dao__fid_sym_in_text(pcNew, uNewLen, pcSym))
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(
          &stMsg,
          "\xe5\x88\xa0\xe9\x99\xa4\xe8\xa1\x8c\xe4\xb8\xad\xe7\x9a\x84\xe5\x8f\x8d\xe5\xbc\x95"
          "\xe5\x8f\xb7\xe7\xac\xa6\xe5\x8f\xb7 '%s' \xe5\x9c\xa8\xe6\x96\xb0\xe7\x89\x88\xe5"
          "\x85\xa8\xe6\x96\x87\xe4\xb8\xad\xe5\xb7\xb2\xe6\xb6\x88\xe5\xa4\xb1",
          pcSym);
      dao__fid_add_signal(pstRep, "DIFF_SYM", pstCtx->stPath.pcData, pcSym, stMsg.pcData);
      uEmitted++;
    }
  }

  dao_sb_free(&stTok);
  dao_sb_free(&stMsg);
  dao_sb_free(&stNewText);
  return;
}

void dao_diff_fidelity_scan(dm_in const char *pcRepo, dm_in const dao_couple_opt_st *pstOpt,
                            dm_in bool_t bUsedStaged, dm_in const char *pcRawDiff,
                            dm_in size_t uRawDiffLen, dm_io dao_couple_report_st *pstRep)
{
  const char *pcCur = pcRawDiff;
  const char *pcEnd = (NULL != pcRawDiff) ? (pcRawDiff + uRawDiffLen) : NULL;
  bool_t bInHeader = DM_FALSE;
  bool_t bTrackMd = DM_FALSE;
  dao_sb_st stNewPath;
  dao__fid_file_ctx_st stFileCtx;

  if ((NULL == pcRepo) || (NULL == pstRep) || (NULL == pcRawDiff) || (0u == uRawDiffLen))
  {
    return;
  }

  dao_sb_init(&stNewPath);
  memset(&stFileCtx, 0, sizeof(stFileCtx));
  dao_sb_init(&stFileCtx.stPath);
  dao_sv_init(&stFileCtx.stSymCands);
  dao__fid_num_vec_init(&stFileCtx.stNumCands);

  while (pcCur < pcEnd)
  {
    size_t uRem = (size_t)(pcEnd - pcCur);
    const char *pcNl = (const char *)memchr(pcCur, '\n', uRem);
    size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : uRem;

    while ((uLl > 0u) && ('\r' == pcCur[uLl - 1u]))
    {
      uLl--;
    }

    if ((uLl >= 11u) && (0 == memcmp(pcCur, "diff --git ", 11u)))
    {
      if (DM_TRUE == bTrackMd)
      {
        dao__fid_eval_file(pcRepo, pstOpt, bUsedStaged, &stFileCtx, pstRep);
      }
      dao__fid_file_ctx_reset(&stFileCtx);
      dao_sb_clear(&stNewPath);
      bInHeader = DM_TRUE;
      bTrackMd = DM_FALSE;
    }
    else if ((DM_TRUE == bInHeader) && (uLl >= 4u) && (0 == memcmp(pcCur, "+++ ", 4u)))
    {
      dao_couple_parse_diff_path(pcCur + 4u, uLl - 4u, 'b', &stNewPath);
      if ((NULL != stNewPath.pcData) && (stNewPath.uLen > 0u) &&
          (0 != strcmp(stNewPath.pcData, "/dev/null")) &&
          (DM_TRUE == dao__fid_is_md(stNewPath.pcData)))
      {
        dao_sb_clear(&stFileCtx.stPath);
        (void)dao_sb_append_n(&stFileCtx.stPath, stNewPath.pcData, stNewPath.uLen);
        bTrackMd = DM_TRUE;
      }
      else
      {
        bTrackMd = DM_FALSE;
      }
    }
    else if ((uLl >= 6u) && (0 == memcmp(pcCur, "@@ ", 3u)))
    {
      bInHeader = DM_FALSE;
    }
    else if ((DM_FALSE == bInHeader) && (DM_TRUE == bTrackMd) && (uLl >= 1u))
    {
      if ('+' == pcCur[0])
      {
        stFileCtx.uAdd++;
      }
      else if ('-' == pcCur[0])
      {
        stFileCtx.uDel++;
        if (uLl > 1u)
        {
          dao__fid_extract_syms(pcCur + 1u, uLl - 1u, &stFileCtx.stSymCands);
          dao__fid_extract_nums(pcCur + 1u, uLl - 1u, &stFileCtx.stNumCands);
        }
      }
    }

    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }

  if (DM_TRUE == bTrackMd)
  {
    dao__fid_eval_file(pcRepo, pstOpt, bUsedStaged, &stFileCtx, pstRep);
  }

  dao__fid_num_vec_free(&stFileCtx.stNumCands);
  dao_sv_free(&stFileCtx.stSymCands);
  dao_sb_free(&stFileCtx.stPath);
  dao_sb_free(&stNewPath);
  return;
}
