/**
 ******************************************************************************
 * @file    dao_write.c
 * @author  dao
 * @version 0.2.0
 * @brief   写卡组事务落盘（多文件 .tmp 暂存 -> 内存快照备份 -> 顺序原子替换
 *          -> 失败逆序快照回滚 + repair=true 幂等补账 + 仅本机 git commit）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / strlen / memset / memcpy / strncmp */

/* ==========================================================================
 * 卡片头修改、路径规划与单卡结构校验（原属 dao_evolve，写卡共用）
 * ========================================================================== */

void dao_evolve_set_front(dm_in const char *pcContent, dm_in const char *pcKey,
                          dm_in const char *pcValue, dm_out dao_sb_st *pstOut)
{
  const char *pcEndFm = NULL;
  const char *pcCur = ((NULL != pcContent) && (0 == strncmp(pcContent, "---", 3u)))
                          ? strchr(pcContent, '\n')
                          : NULL;
  size_t uKeyLen = strlen(pcKey);
  bool_t bReplaced = DM_FALSE;

  dao_sb_init(pstOut);
  if (NULL != pcCur)
  {
    pcCur++;
    pcEndFm = strstr(pcCur, "\n---");
  }
  if ((NULL == pcCur) || (NULL == pcEndFm))
  {
    (void)dao_sb_append(pstOut, (NULL != pcContent) ? pcContent : "");
    return;
  }
  (void)dao_sb_append(pstOut, "---\n");
  while (pcCur <= pcEndFm)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLineLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    if ((uLineLen > uKeyLen) && (0 == strncmp(pcCur, pcKey, uKeyLen)) && (':' == pcCur[uKeyLen]))
    {
      (void)dao_sb_appendf(pstOut, "%s: %s\n", pcKey, pcValue);
      bReplaced = DM_TRUE;
    }
    else
    {
      (void)dao_sb_append_n(pstOut, pcCur, uLineLen);
      (void)dao_sb_append_ch(pstOut, '\n');
    }
    if ((NULL == pcNl) || (pcNl >= pcEndFm))
    {
      break;
    }
    pcCur = pcNl + 1;
  }
  if (DM_FALSE == bReplaced)
  {
    (void)dao_sb_appendf(pstOut, "%s: %s\n", pcKey, pcValue);
  }
  (void)dao_sb_append(pstOut, pcEndFm + 1);
  return;
}

dao_err_code_et dao_evolve_card_path(dm_in const dao_call_ctx_st *pstC,
                                     dm_in const dao_card_path_req_st *pstReq,
                                     dm_out dao_sb_st *pstOutPath, dm_out dao_error_st *pstErr)
{
  const char *pcVis =
      ((NULL != pstReq->pcVis) && ('\0' != pstReq->pcVis[0])) ? pstReq->pcVis : "public";

  dao_sb_init(pstOutPath);
  if (DM_TRUE == dao_card_is_v5_layout(pstC->pcRoot))
  {
    if ((NULL != pstReq->pcDomain) && (0 == strcmp(pstReq->pcDomain, "\xe4\xbd\x93")))
    {
      if (DAO_LAYER_SHI == pstReq->eLayer)
      {
        if ((NULL != pstReq->pcId) && (0 == strcmp(pstReq->pcId, "shi-ti-lead")))
        {
          (void)dao_sb_appendf(pstOutPath, "%s/ti/shi/%s/shi-ti-lead.md", pstC->pcRoot, pcVis);
          return DAO_ERR_OK;
        }
        {
          const char *pcTiSub = "base";
          if ((NULL != pstReq->pcId) && (NULL != strstr(pstReq->pcId, "-entry")))
          {
            pcTiSub = "entry";
          }
          else if ((NULL != pstReq->pcId) && (NULL != strstr(pstReq->pcId, "-update")))
          {
            pcTiSub = "update";
          }
          else if ((NULL != pstReq->pcId) && (NULL != strstr(pstReq->pcId, "-pack")))
          {
            pcTiSub = "pack";
          }
          else if ((NULL != pstReq->pcId) && (NULL != strstr(pstReq->pcId, "-harness")))
          {
            pcTiSub = "harness";
          }
          (void)dao_sb_appendf(pstOutPath, "%s/ti/shi/%s/%s/%s.md", pstC->pcRoot, pcVis, pcTiSub,
                               pstReq->pcId);
          return DAO_ERR_OK;
        }
      }
      (void)dao_sb_appendf(pstOutPath, "%s/ti/%s/%s/%s.md", pstC->pcRoot,
                           dao_layer_dir(pstReq->eLayer), pcVis, pstReq->pcId);
      return DAO_ERR_OK;
    }
    if ((NULL == pstC->pcFlow) || ('\0' == pstC->pcFlow[0]))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "v5 layout requires --flow for yong card path");
    }
    if ((DAO_LAYER_SHI == pstReq->eLayer) &&
        ((0 == strcmp(pcVis, "public")) || (0 == strcmp(pcVis, "protected")) ||
         (0 == strcmp(pcVis, "private"))))
    {
      const char *pcSub = "workflow";
      size_t uIdLen = (NULL != pstReq->pcId) ? strlen(pstReq->pcId) : 0u;
      if ((NULL != pstReq->pcId) &&
          ((NULL != strstr(pstReq->pcId, "-pack-")) ||
           ((uIdLen >= 5u) && (0 == strcmp(pstReq->pcId + uIdLen - 5u, "-pack")))))
      {
        pcSub = "pack";
      }
      else if ((NULL != pstReq->pcId) && (NULL != strstr(pstReq->pcId, "-team")))
      {
        pcSub = "workflow/roles";
      }
      (void)dao_sb_appendf(pstOutPath, "%s/yong/%s/%s/%s/%s/%s.md", pstC->pcRoot, pstC->pcFlow,
                           dao_layer_dir(pstReq->eLayer), pcVis, pcSub, pstReq->pcId);
      return DAO_ERR_OK;
    }
    (void)dao_sb_appendf(pstOutPath, "%s/yong/%s/%s/%s/%s.md", pstC->pcRoot, pstC->pcFlow,
                         dao_layer_dir(pstReq->eLayer), pcVis, pstReq->pcId);
    return DAO_ERR_OK;
  }
  (void)dao_sb_appendf(
      pstOutPath, "%s/src/%s/%s/%s/%s.md", pstC->pcRoot,
      ((NULL != pstReq->pcDomain) && (0 == strcmp(pstReq->pcDomain, "\xe4\xbd\x93"))) ? "ti"
                                                                                      : "yong",
      dao_layer_dir(pstReq->eLayer), pcVis, pstReq->pcId);
  return DAO_ERR_OK;
}

dao_err_code_et dao_evolve_validate_card(dm_in const dao_call_ctx_st *pstC,
                                         dm_in const dao_lib_st *pstLib,
                                         dm_in const dao_card_st *pstCard,
                                         dm_io dao_sv_st *pstWarnings, dm_out dao_error_st *pstErr)
{
  size_t uIdx = 0u;

  (void)pstWarnings;
  if (DM_TRUE == pstCard->bLegacy)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "draft card must use v5 format with lifecycle");
  }
  if (DM_FALSE == dao_card_id_valid(pstCard->pcId))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "invalid card id: %s", pstCard->pcId);
  }
  if (DAO_LAYER_NONE == pstCard->eLayer)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "card %s missing valid layer", pstCard->pcId);
  }
  if ((0u == pstCard->stParents.uLen) && (DAO_LAYER_DAO != pstCard->eLayer) &&
      (DAO_LAYER_SHI != pstCard->eLayer))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "card %s requires at least one parent", pstCard->pcId);
  }
  for (uIdx = 0u; uIdx < pstCard->stParents.uLen; uIdx++)
  {
    const dao_card_st *pstP = dao_lib_get(pstLib, pstCard->stParents.ppcItems[uIdx]);
    const dao_card_st *pstOld = dao_lib_get(pstLib, pstCard->pcId);
    bool_t bSame =
        (NULL != pstOld) ? dao_sv_contains(&pstOld->stParents, pstP ? pstP->pcId : "") : DM_FALSE;
    if (NULL == pstP)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "parent card not found: %s",
                         pstCard->stParents.ppcItems[uIdx]);
    }
    if ((DM_FALSE == dao_layer_allowed_parent(pstCard->eLayer, pstP->eLayer)) ||
        (pstP->u8Domain != pstCard->u8Domain))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "invalid parent %s for %s", pstP->pcId,
                         pstCard->pcId);
    }
    if ((DM_FALSE == bSame) &&
        (dao_lib_children_count(pstLib, pstP->pcId) >= pstC->pstCfg->stCards.uChildrenError))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "parent %s exceeds children_error limit",
                         pstP->pcId);
    }
  }
  /* 锁 1 加固（R-1）：与 dao_check.c:974-983 同源的 v5 真实 8 节校验（仅真实卡库含 fa-ti-revise 时启用防误杀极简夹具） */
  if ((DM_FALSE == pstCard->bLegacy) && (NULL != pstLib) &&
      (NULL != dao_lib_get(pstLib, "fa-ti-revise")))
  {
    static const char *const s_apcReqSec[8] = {
        "\xe5\x8e\x9f\xe5\x88\x99",
        "\xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95",
        "AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84",
        "\xe5\x81\x9a\xe6\xb3\x95",
        "\xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd",
        "\xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b",
        ("\xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5"
         "\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86"),
        "\xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf"};
    dao_sb_st stMiss;
    size_t uMissCnt = 0u;

    dao_sb_init(&stMiss);
    for (uIdx = 0u; uIdx < 8u; uIdx++)
    {
      if (DM_FALSE == dao_sv_contains(&pstCard->stSections, s_apcReqSec[uIdx]))
      {
        if (stMiss.uLen > 0u)
        {
          (void)dao_sb_append(&stMiss, ", ");
        }
        (void)dao_sb_append(&stMiss, s_apcReqSec[uIdx]);
        uMissCnt++;
      }
    }
    if (uMissCnt > 0u)
    {
      (void)dao_err_set(pstErr, DAO_ERR_ARGS,
                        "DRAFT_MISSING_SECTIONS: card %s missing required v5 sections: %s",
                        pstCard->pcId, (NULL != stMiss.pcData) ? stMiss.pcData : "");
      dao_sb_free(&stMiss);
      return DAO_ERR_ARGS;
    }
    dao_sb_free(&stMiss);
    if ((DM_FALSE == pstCard->bSectionOrderOk) && (DAO_LAYER_QI != pstCard->eLayer) &&
        (DAO_LAYER_SHI != pstCard->eLayer))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "DRAFT_MISSING_SECTIONS: card %s required 8 sections out of order",
                         pstCard->pcId);
    }
  }
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 多文件组事务：暂存 + 快照备份 + 顺序替换 + 逆序回滚
 * ========================================================================== */

typedef struct dao__plan_item
{
  char *pcPath;
  char *pcContent;
  char *pcCardId;
  uint32 u32FromVer;
  bool_t bHasFromVer;
  uint32 u32ToVer;
  char *pcChange;
  char *pcTmpPath;
  char *pcBackup; /* dm_fs_read_file 分配，用 dm_free 释放 */
  size_t uBackupLen;
  bool_t bExisted;
} dao__plan_item_st;

static void dao__plan_free(dm_io dao__plan_item_st *pstItems, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    dao_mem_free(pstItems[uIdx].pcPath);
    dao_mem_free(pstItems[uIdx].pcContent);
    dao_mem_free(pstItems[uIdx].pcCardId);
    dao_mem_free(pstItems[uIdx].pcChange);
    dao_mem_free(pstItems[uIdx].pcTmpPath);
    if (NULL != pstItems[uIdx].pcBackup)
    {
      dm_free(pstItems[uIdx].pcBackup);
    }
  }
  dao_mem_free(pstItems);
  return;
}

static bool_t dao__same_text_file(dm_in const char *pcPath, dm_in const char *pcExpect)
{
  char *pcDisk = NULL;
  size_t uDiskLen = 0u;
  dao_sb_st stA;
  dao_sb_st stB;
  size_t uIdx = 0u;
  bool_t bEq = DM_FALSE;

  if (DM_OK != dm_fs_read_file(pcPath, 0u, &pcDisk, &uDiskLen))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stA);
  dao_sb_init(&stB);
  for (uIdx = 0u; uIdx < uDiskLen; uIdx++)
  {
    if ('\r' != pcDisk[uIdx])
    {
      (void)dao_sb_append_ch(&stA, pcDisk[uIdx]);
    }
  }
  dm_free(pcDisk);
  for (uIdx = 0u; '\0' != pcExpect[uIdx]; uIdx++)
  {
    if ('\r' != pcExpect[uIdx])
    {
      (void)dao_sb_append_ch(&stB, pcExpect[uIdx]);
    }
  }
  while ((stA.uLen > 0u) &&
         ((' ' == stA.pcData[stA.uLen - 1u]) || ('\n' == stA.pcData[stA.uLen - 1u]) ||
          ('\t' == stA.pcData[stA.uLen - 1u])))
  {
    stA.pcData[--stA.uLen] = '\0';
  }
  while ((stB.uLen > 0u) &&
         ((' ' == stB.pcData[stB.uLen - 1u]) || ('\n' == stB.pcData[stB.uLen - 1u]) ||
          ('\t' == stB.pcData[stB.uLen - 1u])))
  {
    stB.pcData[--stB.uLen] = '\0';
  }
  bEq = (0 == strcmp(stA.pcData, stB.pcData)) ? DM_TRUE : DM_FALSE;
  dao_sb_free(&stA);
  dao_sb_free(&stB);
  return bEq;
}

static void dao__rollback_group(dm_in const dao__plan_item_st *pstItems, dm_in size_t uReplacedCnt)
{
  size_t uIdx = 0u;

  for (uIdx = uReplacedCnt; uIdx > 0u; uIdx--)
  {
    const dao__plan_item_st *pstIt = &pstItems[uIdx - 1u];
    if (DM_TRUE == pstIt->bExisted)
    {
      (void)dm_fs_write_atomic(pstIt->pcPath, (NULL != pstIt->pcBackup) ? pstIt->pcBackup : "",
                               pstIt->uBackupLen, 0644);
    }
    else
    {
      (void)dao_plat_remove_file(pstIt->pcPath);
    }
  }
  return;
}

static dao_err_code_et dao__commit_group(dm_io dao__plan_item_st *pstItems, dm_in size_t uLen,
                                         dm_out dao_error_st *pstErr)
{
  size_t uIdx = 0u;
  size_t uK = 0u;

  /* 阶段 1: 备份原文件内容到内存 + 全部写入同目录 .tmp */
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    dao_sb_st stTmp;
    dao_err_code_et eRc = DAO_ERR_OK;
    if (DM_TRUE == dao_plat_path_is_file(pstItems[uIdx].pcPath))
    {
      if (DM_OK != dm_fs_read_file(pstItems[uIdx].pcPath, 0u, &pstItems[uIdx].pcBackup,
                                   &pstItems[uIdx].uBackupLen))
      {
        return dao_err_set(pstErr, DAO_ERR_IO, "failed to snapshot %s", pstItems[uIdx].pcPath);
      }
      pstItems[uIdx].bExisted = DM_TRUE;
    }
    eRc = dao_plat_write_temp_file(pstItems[uIdx].pcPath, pstItems[uIdx].pcContent,
                                   strlen(pstItems[uIdx].pcContent), &stTmp);
    if (DAO_ERR_OK != eRc)
    {
      for (uK = 0u; uK < uIdx; uK++)
      {
        (void)dao_plat_remove_file(pstItems[uK].pcTmpPath);
      }
      return dao_err_set(pstErr, DAO_ERR_IO, "failed to stage temp file for %s; no files touched",
                         pstItems[uIdx].pcPath);
    }
    pstItems[uIdx].pcTmpPath = dao_strdup_tag(stTmp.pcData, DAO_MEM_TAG_SERVICE);
    dao_sb_free(&stTmp);
  }

  /* 阶段 2: 顺序原子替换；任意一步失败时逆序用快照回滚已替换文件 */
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if (DM_OK != dao_plat_rename_file(pstItems[uIdx].pcTmpPath, pstItems[uIdx].pcPath))
    {
      for (uK = uIdx; uK < uLen; uK++)
      {
        (void)dao_plat_remove_file(pstItems[uK].pcTmpPath);
      }
      dao__rollback_group(pstItems, uIdx);
      return dao_err_set(pstErr, DAO_ERR_IO,
                         "atomic replace failed at %s; rolled back %zu file(s) from snapshot",
                         pstItems[uIdx].pcPath, uIdx);
    }
  }
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 仅本机 git commit（严禁 git push）
 * ========================================================================== */

static bool_t dao__git_run(dm_in const char *pcRoot, dm_in const char *const *ppcArgv,
                           dm_out dao_sb_st *pstOut)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  int iRc = 0;

  dao_sb_init(pstOut);
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcCwd = pcRoot;
  stCfg.u32TimeoutMs = 15000u;
  stCfg.uMaxOutBytes = 65536u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((DM_OK == iRc) && (DM_FALSE == stRes.bTimedOut) && (0 == stRes.i64ExitCode))
  {
    (void)dao_sb_append(pstOut, stRes.stStdout.pcData);
    while ((pstOut->uLen > 0u) && (('\n' == pstOut->pcData[pstOut->uLen - 1u]) ||
                                   ('\r' == pstOut->pcData[pstOut->uLen - 1u]) ||
                                   (' ' == pstOut->pcData[pstOut->uLen - 1u])))
    {
      pstOut->pcData[--pstOut->uLen] = '\0';
    }
    dao_spawn_res_free(&stRes);
    return DM_TRUE;
  }
  dao_spawn_res_free(&stRes);
  return DM_FALSE;
}

static bool_t dao__git_local_commit(dm_in const char *pcRoot, dm_in const dao_sv_st *pstRelPaths,
                                    dm_in const char *pcMsg, dm_out dao_sb_st *pstHash)
{
  const char *apcCheck[4] = {"git", "rev-parse", "--is-inside-work-tree", NULL};
  const char *apcRevArgs[5] = {"git", "rev-parse", "--short", "HEAD", NULL};
  const char **ppcAdd = NULL;
  const char **ppcCommit = NULL;
  dao_sb_st stTmp;
  size_t uIdx = 0u;
  bool_t bOk = DM_FALSE;

  dao_sb_init(pstHash);
  if ((NULL == pstRelPaths) || (0u == pstRelPaths->uLen))
  {
    return DM_FALSE;
  }
  if ((DM_FALSE == dao__git_run(pcRoot, apcCheck, &stTmp)) || (0 != strcmp(stTmp.pcData, "true")))
  {
    dao_sb_free(&stTmp);
    return DM_FALSE;
  }
  dao_sb_free(&stTmp);

  ppcAdd =
      (const char **)dao_mem_calloc(pstRelPaths->uLen + 4u, sizeof(char *), DAO_MEM_TAG_SERVICE);
  ppcCommit =
      (const char **)dao_mem_calloc(pstRelPaths->uLen + 10u, sizeof(char *), DAO_MEM_TAG_SERVICE);
  if ((NULL == ppcAdd) || (NULL == ppcCommit))
  {
    dao_mem_free((void *)ppcAdd);
    dao_mem_free((void *)ppcCommit);
    return DM_FALSE;
  }
  ppcAdd[0] = "git";
  ppcAdd[1] = "add";
  ppcAdd[2] = "--";
  for (uIdx = 0u; uIdx < pstRelPaths->uLen; uIdx++)
  {
    ppcAdd[3u + uIdx] = pstRelPaths->ppcItems[uIdx];
  }
  if (DM_FALSE == dao__git_run(pcRoot, ppcAdd, &stTmp))
  {
    dao_sb_free(&stTmp);
    dao_mem_free((void *)ppcAdd);
    dao_mem_free((void *)ppcCommit);
    return DM_FALSE;
  }
  dao_sb_free(&stTmp);

  ppcCommit[0] = "git";
  ppcCommit[1] = "-c";
  ppcCommit[2] = "user.name=dao";
  ppcCommit[3] = "-c";
  ppcCommit[4] = "user.email=dao@localhost";
  ppcCommit[5] = "commit";
  ppcCommit[6] = "-m";
  ppcCommit[7] = pcMsg;
  ppcCommit[8] = "--";
  for (uIdx = 0u; uIdx < pstRelPaths->uLen; uIdx++)
  {
    ppcCommit[9u + uIdx] = pstRelPaths->ppcItems[uIdx];
  }
  if (DM_TRUE == dao__git_run(pcRoot, ppcCommit, &stTmp))
  {
    dao_sb_free(&stTmp);
    bOk = dao__git_run(pcRoot, apcRevArgs, pstHash);
  }
  else
  {
    dao_sb_free(&stTmp);
  }
  dao_mem_free((void *)ppcAdd);
  dao_mem_free((void *)ppcCommit);
  return bOk;
}

/* ==========================================================================
 * 路径安全边界与写卡计划构造
 * ========================================================================== */

static bool_t dao__path_allowed(dm_in const dao_call_ctx_st *pstC, dm_in const char *pcPath)
{
  dao_sb_st stDir;
  bool_t bOk = DM_FALSE;

  dao_sb_init(&stDir);
  if (DM_TRUE == dao_card_is_v5_layout(pstC->pcRoot))
  {
    (void)dao_sb_appendf(&stDir, "%s/ti", pstC->pcRoot);
    if (DM_TRUE == dao_path_inside_dir(stDir.pcData, pcPath))
    {
      bOk = DM_TRUE;
    }
    if (DM_FALSE == bOk)
    {
      dao_sb_clear(&stDir);
      if ((NULL != pstC->pcFlow) && ('\0' != pstC->pcFlow[0]))
      {
        (void)dao_sb_appendf(&stDir, "%s/yong/%s", pstC->pcRoot, pstC->pcFlow);
      }
      else
      {
        (void)dao_sb_appendf(&stDir, "%s/yong", pstC->pcRoot);
      }
      bOk = dao_path_inside_dir(stDir.pcData, pcPath);
    }
  }
  else
  {
    (void)dao_sb_appendf(&stDir, "%s/src", pstC->pcRoot);
    bOk = dao_path_inside_dir(stDir.pcData, pcPath);
    if (DM_FALSE == bOk)
    {
      dao_sb_clear(&stDir);
      (void)dao_sb_appendf(&stDir, "%s/config.toml", pstC->pcRoot);
      if (0 == dao_plat_path_ncmp(stDir.pcData, pcPath, strlen(stDir.pcData) + 1u))
      {
        bOk = DM_TRUE;
      }
    }
  }
  dao_sb_free(&stDir);
  return bOk;
}

static dao_err_code_et dao__make_retire_item(dm_in const dao_lib_st *pstLib, dm_in const char *pcId,
                                             dm_out dao__plan_item_st *pstItem,
                                             dm_out dao_error_st *pstErr)
{
  const dao_card_st *pstC = dao_lib_get(pstLib, pcId);
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dao_sb_st stStep1;
  dao_sb_st stStep2;
  char acVer[16];
  uint32 u32NextV = 1u;

  if (NULL == pstC)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s", pcId);
  }
  if (DM_OK != dm_fs_read_file(pstC->pcPath, 0u, &pcRaw, &uLen))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to read card file: %s", pstC->pcPath);
  }
  u32NextV = (DM_TRUE == pstC->bHasVersion) ? (pstC->u32Version + 1u) : 1u;
  (void)snprintf(acVer, sizeof(acVer), "%u", (unsigned)u32NextV);
  dao_evolve_set_front(pcRaw, "lifecycle", "\xe9\x80\x80\xe5\xbd\xb9", &stStep1);
  dm_free(pcRaw);
  dao_evolve_set_front(stStep1.pcData, "version", acVer, &stStep2);
  dao_sb_free(&stStep1);
  memset(pstItem, 0, sizeof(*pstItem));
  pstItem->pcPath = dao_strdup_tag(pstC->pcPath, DAO_MEM_TAG_SERVICE);
  pstItem->pcContent = dao_strdup_tag(stStep2.pcData, DAO_MEM_TAG_SERVICE);
  pstItem->pcCardId = dao_strdup_tag(pcId, DAO_MEM_TAG_SERVICE);
  pstItem->u32FromVer = pstC->u32Version;
  pstItem->bHasFromVer = pstC->bHasVersion;
  pstItem->u32ToVer = u32NextV;
  pstItem->pcChange = dao_strdup_tag("\xe9\x80\x80\xe5\xbd\xb9", DAO_MEM_TAG_SERVICE);
  dao_sb_free(&stStep2);
  return DAO_ERR_OK;
}

typedef struct dao__plan_out
{
  dao__plan_item_st *pstItems;
  size_t uLen;
  size_t uPrimaryIdx;
  bool_t bRepaired;
  dao_json_st *pstRepairOut;
} dao__plan_out_st;

typedef struct dao__repair_spec
{
  const dao_draft_st *pstD;
  const char *pcCardId;
  uint32 u32ToVer;
} dao__repair_spec_st;

static dao_err_code_et dao__emit_repair(dm_io dao_call_ctx_st *pstC,
                                        dm_in const dao__repair_spec_st *pstSpec,
                                        dm_out dao__plan_out_st *pstPlanOut,
                                        dm_out dao_error_st *pstErr)
{
  const dao_draft_st *pstD = pstSpec->pstD;
  dao_json_st *pstEv = dao_json_new_obj();
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_jset_str(pstEv, "draft", pstD->pcId);
  dao_jset_str(pstEv, "card", pstSpec->pcCardId);
  dao_jset_str(pstEv, "path", "");
  if (DM_TRUE == pstD->bHasBaseVer)
  {
    dao_jset_int(pstEv, "from_version", (int64)pstD->u32BaseVer);
  }
  dao_jset_int(pstEv, "to_version", (int64)pstSpec->u32ToVer);
  dao_jset_str(pstEv, "change", (NULL != pstD->pcChange) ? pstD->pcChange : pstD->pcKind);
  dao_jset_bool(pstEv, "repaired", DM_TRUE);
  eRc = dao_cctx_emit(pstC, "written", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "draft", pstD->pcId);
  dao_jset_str(pstOut, "card", pstSpec->pcCardId);
  dao_jset_int(pstOut, "version", (int64)pstSpec->u32ToVer);
  dao_jset_bool(pstOut, "repaired", DM_TRUE);
  pstPlanOut->bRepaired = DM_TRUE;
  pstPlanOut->pstRepairOut = pstOut;
  return DAO_ERR_OK;
}

static dao_err_code_et dao__plan_edit_card(dm_io dao_call_ctx_st *pstC,
                                           dm_in const dao_draft_st *pstD, dm_in bool_t bRepair,
                                           dm_out dao__plan_out_st *pstOut,
                                           dm_out dao_error_st *pstErr)
{
  const dao_card_st *pstOld =
      (NULL != pstD->pcCard) ? dao_lib_get(pstC->pstLib, pstD->pcCard) : NULL;
  uint32 u32NextV = 0u;
  char acVer[16];
  dao_sb_st stNewText;

  if (NULL == pstOld)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s",
                       (NULL != pstD->pcCard) ? pstD->pcCard : "");
  }
  u32NextV = (DM_TRUE == pstD->bHasBaseVer) ? (pstD->u32BaseVer + 1u) : (pstOld->u32Version + 1u);
  (void)snprintf(acVer, sizeof(acVer), "%u", (unsigned)u32NextV);
  dao_evolve_set_front((NULL != pstD->pcContent) ? pstD->pcContent : "", "version", acVer,
                       &stNewText);
  if ((DM_TRUE == pstD->bHasBaseVer) && (pstOld->u32Version != pstD->u32BaseVer))
  {
    if ((pstOld->u32Version == u32NextV) &&
        (DM_TRUE == dao__same_text_file(pstOld->pcPath, stNewText.pcData)))
    {
      dao_sb_free(&stNewText);
      if (DM_TRUE == bRepair)
      {
        dao__repair_spec_st stSpec;
        stSpec.pstD = pstD;
        stSpec.pcCardId = pstD->pcCard;
        stSpec.u32ToVer = u32NextV;
        return dao__emit_repair(pstC, &stSpec, pstOut, pstErr);
      }
      (void)dao_err_set(pstErr, DAO_ERR_CONFLICT,
                        "card %s already at v%u with identical content; pass repair=true",
                        pstD->pcCard, (unsigned)u32NextV);
      return DAO_ERR_CONFLICT;
    }
    dao_sb_free(&stNewText);
    return dao_err_set(pstErr, DAO_ERR_CONFLICT, "card %s version conflict (base=%u, now=%u)",
                       pstD->pcCard, (unsigned)pstD->u32BaseVer, (unsigned)pstOld->u32Version);
  }
  pstOut->pstItems =
      (dao__plan_item_st *)dao_mem_calloc(1u, sizeof(dao__plan_item_st), DAO_MEM_TAG_SERVICE);
  if (NULL == pstOut->pstItems)
  {
    dao_sb_free(&stNewText);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  pstOut->uLen = 1u;
  pstOut->uPrimaryIdx = 0u;
  pstOut->pstItems[0].pcPath = dao_strdup_tag(pstOld->pcPath, DAO_MEM_TAG_SERVICE);
  pstOut->pstItems[0].pcContent = dao_strdup_tag(stNewText.pcData, DAO_MEM_TAG_SERVICE);
  pstOut->pstItems[0].pcCardId = dao_strdup_tag(pstOld->pcId, DAO_MEM_TAG_SERVICE);
  pstOut->pstItems[0].u32FromVer = pstOld->u32Version;
  pstOut->pstItems[0].bHasFromVer = pstOld->bHasVersion;
  pstOut->pstItems[0].u32ToVer = u32NextV;
  pstOut->pstItems[0].pcChange = dao_strdup_tag(
      (NULL != pstD->pcChange) ? pstD->pcChange : "\xe5\xae\x9e\xe8\xb4\xa8", DAO_MEM_TAG_SERVICE);
  dao_sb_free(&stNewText);
  return DAO_ERR_OK;
}

static dao_err_code_et dao__plan_edit_config(dm_io dao_call_ctx_st *pstC,
                                             dm_in const dao_draft_st *pstD, dm_in bool_t bRepair,
                                             dm_out dao__plan_out_st *pstOut,
                                             dm_out dao_error_st *pstErr)
{
  const char *pcCfgText = pstD->pcConfig;
  dao_config_st stProbe;
  dao_sb_st stPath;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pcCfgText) || ('\0' == pcCfgText[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "config draft missing config TOML");
  }
  eRc = dao_config_parse_text(pcCfgText, &stProbe, pstErr);
  dao_config_free(&stProbe);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  dao_sb_init(&stPath);
  if (DM_TRUE == dao_card_is_v5_layout(pstC->pcRoot))
  {
    (void)dao_sb_appendf(&stPath, "%s/ti/config.toml", pstC->pcRoot);
  }
  else
  {
    (void)dao_sb_appendf(&stPath, "%s/config.toml", pstC->pcRoot);
  }
  if ((DM_TRUE == bRepair) && (DM_TRUE == dao__same_text_file(stPath.pcData, pcCfgText)))
  {
    dao__repair_spec_st stSpec;
    stSpec.pstD = pstD;
    stSpec.pcCardId = "config.toml";
    stSpec.u32ToVer = 1u;
    dao_sb_free(&stPath);
    return dao__emit_repair(pstC, &stSpec, pstOut, pstErr);
  }
  pstOut->pstItems =
      (dao__plan_item_st *)dao_mem_calloc(1u, sizeof(dao__plan_item_st), DAO_MEM_TAG_SERVICE);
  if (NULL == pstOut->pstItems)
  {
    dao_sb_free(&stPath);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  pstOut->uLen = 1u;
  pstOut->uPrimaryIdx = 0u;
  pstOut->pstItems[0].pcPath = dao_strdup_tag(stPath.pcData, DAO_MEM_TAG_SERVICE);
  pstOut->pstItems[0].pcContent = dao_strdup_tag(pcCfgText, DAO_MEM_TAG_SERVICE);
  pstOut->pstItems[0].pcCardId = dao_strdup_tag("config.toml", DAO_MEM_TAG_SERVICE);
  pstOut->pstItems[0].u32ToVer = 1u;
  pstOut->pstItems[0].pcChange =
      dao_strdup_tag("\xe6\x94\xb9\xe9\x85\x8d\xe7\xbd\xae", DAO_MEM_TAG_SERVICE);
  dao_sb_free(&stPath);
  return DAO_ERR_OK;
}

static dao_err_code_et dao__plan_new_or_merge(dm_io dao_call_ctx_st *pstC,
                                              dm_in const dao_draft_st *pstD, dm_in bool_t bRepair,
                                              dm_out dao__plan_out_st *pstOut,
                                              dm_out dao_error_st *pstErr)
{
  dao_card_st stProbe;
  dao_card_path_req_st stPr;
  dao_sb_st stPath;
  dao_sb_st stStep1;
  dao_sb_st stStep2;
  const dao_card_st *pstExisting = NULL;
  size_t uExtra = 0u;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao_card_parse(pstC->pcRoot, "draft.md", (NULL != pstD->pcContent) ? pstD->pcContent : "",
                       &stProbe, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstExisting = dao_lib_get(pstC->pstLib, stProbe.pcId);
  dao_evolve_set_front(pstD->pcContent, "lifecycle", "\xe5\x9c\xa8\xe7\x94\xa8", &stStep1);
  dao_evolve_set_front(stStep1.pcData, "version", "1", &stStep2);
  dao_sb_free(&stStep1);
  if ((NULL != pstExisting) && (0 == strcmp(pstD->pcKind, "\xe6\x96\xb0\xe5\x8d\xa1")))
  {
    if ((1u == pstExisting->u32Version) &&
        (DM_TRUE == dao__same_text_file(pstExisting->pcPath, stStep2.pcData)))
    {
      char *pcCid = dao_strdup_tag(stProbe.pcId, DAO_MEM_TAG_SERVICE);
      dao_card_free(&stProbe);
      dao_sb_free(&stStep2);
      if (DM_TRUE == bRepair)
      {
        dao__repair_spec_st stSpec;
        stSpec.pstD = pstD;
        stSpec.pcCardId = pcCid;
        stSpec.u32ToVer = 1u;
        eRc = dao__emit_repair(pstC, &stSpec, pstOut, pstErr);
        dao_mem_free(pcCid);
        return eRc;
      }
      dao_mem_free(pcCid);
      return dao_err_set(pstErr, DAO_ERR_CONFLICT,
                         "new card already written with same content; pass repair=true");
    }
    dao_card_free(&stProbe);
    dao_sb_free(&stStep2);
    return dao_err_set(pstErr, DAO_ERR_CONFLICT, "card id already exists");
  }
  stPr.eLayer = stProbe.eLayer;
  stPr.pcDomain = (NULL != pstD->pcDomain) ? pstD->pcDomain : "\xe7\x94\xa8";
  stPr.pcVis = (NULL != pstD->pcVisibility) ? pstD->pcVisibility : "public";
  stPr.pcId = stProbe.pcId;
  eRc = dao_evolve_card_path(pstC, &stPr, &stPath, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_card_free(&stProbe);
    dao_sb_free(&stStep2);
    dao_sb_free(&stPath);
    return eRc;
  }
  if (0 == strcmp(pstD->pcKind, "\xe5\x90\x88\xe5\xb9\xb6"))
  {
    uExtra = pstD->stCards.uLen;
  }
  else if ((0 == strcmp(pstD->pcKind, "\xe6\x9b\xbf\xe6\x8d\xa2")) && (NULL != pstD->pcCard))
  {
    uExtra = 1u;
  }
  pstOut->pstItems = (dao__plan_item_st *)dao_mem_calloc(1u + uExtra, sizeof(dao__plan_item_st),
                                                         DAO_MEM_TAG_SERVICE);
  if (NULL == pstOut->pstItems)
  {
    dao_card_free(&stProbe);
    dao_sb_free(&stPath);
    dao_sb_free(&stStep2);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  pstOut->uLen = 0u;
  if (0 == strcmp(pstD->pcKind, "\xe5\x90\x88\xe5\xb9\xb6"))
  {
    for (uIdx = 0u; uIdx < pstD->stCards.uLen; uIdx++)
    {
      if (0 == strcmp(pstD->stCards.ppcItems[uIdx], stProbe.pcId))
      {
        continue;
      }
      eRc = dao__make_retire_item(pstC->pstLib, pstD->stCards.ppcItems[uIdx],
                                  &pstOut->pstItems[pstOut->uLen], pstErr);
      if (DAO_ERR_OK != eRc)
      {
        dao_card_free(&stProbe);
        dao_sb_free(&stPath);
        dao_sb_free(&stStep2);
        dao__plan_free(pstOut->pstItems, pstOut->uLen);
        pstOut->pstItems = NULL;
        pstOut->uLen = 0u;
        return eRc;
      }
      pstOut->uLen++;
    }
  }
  else if ((0 == strcmp(pstD->pcKind, "\xe6\x9b\xbf\xe6\x8d\xa2")) && (NULL != pstD->pcCard))
  {
    eRc =
        dao__make_retire_item(pstC->pstLib, pstD->pcCard, &pstOut->pstItems[pstOut->uLen], pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_card_free(&stProbe);
      dao_sb_free(&stPath);
      dao_sb_free(&stStep2);
      dao__plan_free(pstOut->pstItems, pstOut->uLen);
      pstOut->pstItems = NULL;
      pstOut->uLen = 0u;
      return eRc;
    }
    pstOut->uLen++;
  }
  pstOut->uPrimaryIdx = pstOut->uLen;
  pstOut->pstItems[pstOut->uLen].pcPath = dao_strdup_tag(stPath.pcData, DAO_MEM_TAG_SERVICE);
  pstOut->pstItems[pstOut->uLen].pcContent = dao_strdup_tag(stStep2.pcData, DAO_MEM_TAG_SERVICE);
  pstOut->pstItems[pstOut->uLen].pcCardId = dao_strdup_tag(stProbe.pcId, DAO_MEM_TAG_SERVICE);
  pstOut->pstItems[pstOut->uLen].u32ToVer = 1u;
  pstOut->pstItems[pstOut->uLen].pcChange = dao_strdup_tag(pstD->pcKind, DAO_MEM_TAG_SERVICE);
  pstOut->uLen++;
  dao_sb_free(&stPath);
  dao_sb_free(&stStep2);
  dao_card_free(&stProbe);
  return DAO_ERR_OK;
}

static dao_err_code_et dao__plan_draft(dm_io dao_call_ctx_st *pstC, dm_in const dao_draft_st *pstD,
                                       dm_in bool_t bRepair, dm_out dao__plan_out_st *pstOut,
                                       dm_out dao_error_st *pstErr)
{
  memset(pstOut, 0, sizeof(*pstOut));
  if (0 == strcmp(pstD->pcKind, "\xe6\x94\xb9\xe9\x85\x8d\xe7\xbd\xae"))
  {
    return dao__plan_edit_config(pstC, pstD, bRepair, pstOut, pstErr);
  }
  if (0 == strcmp(pstD->pcKind, "\xe6\x94\xb9\xe5\x8d\xa1"))
  {
    return dao__plan_edit_card(pstC, pstD, bRepair, pstOut, pstErr);
  }
  if (0 == strcmp(pstD->pcKind, "\xe9\x80\x80\xe5\xbd\xb9"))
  {
    pstOut->pstItems =
        (dao__plan_item_st *)dao_mem_calloc(1u, sizeof(dao__plan_item_st), DAO_MEM_TAG_SERVICE);
    if (NULL == pstOut->pstItems)
    {
      return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
    }
    pstOut->uLen = 1u;
    pstOut->uPrimaryIdx = 0u;
    return dao__make_retire_item(pstC->pstLib, (NULL != pstD->pcCard) ? pstD->pcCard : "",
                                 &pstOut->pstItems[0], pstErr);
  }
  return dao__plan_new_or_merge(pstC, pstD, bRepair, pstOut, pstErr);
}

static void dao__push_rel_if_under_root(dm_in const char *pcRootN, dm_in size_t uRLen,
                                        dm_in const char *pcAbs, dm_io dao_sv_st *pstOutRels)
{
  dao_sb_st stPathN;
  const char *pcRel = NULL;

  dao_sb_init(&stPathN);
  (void)dao_sb_append(&stPathN, pcAbs);
  dao_path_norm_slashes(stPathN.pcData);
  pcRel =
      ((0 == dao_plat_path_ncmp(stPathN.pcData, pcRootN, uRLen)) && ('/' == stPathN.pcData[uRLen]))
          ? (stPathN.pcData + uRLen + 1u)
          : stPathN.pcData;
  if (DM_FALSE == dao_sv_contains(pstOutRels, pcRel))
  {
    (void)dao_sv_push(pstOutRels, pcRel);
  }
  dao_sb_free(&stPathN);
  return;
}

static void dao__try_add_local_jsonl(dm_in const dao_call_ctx_st *pstC, dm_in const char *pcRootN,
                                     dm_in size_t uRLen, dm_io dao_sv_st *pstOutRels)
{
  dao_sb_st stRec;
  dao_sv_st stTmpRel;
  const char *apcIgn[6] = {"git", "check-ignore", "-q", "--", NULL, NULL};
  dao_sb_st stIgnOut;

  if ((NULL == pstC->pstStore) || (NULL == pstC->pstStore->pcDir) ||
      (NULL == pstC->pstStore->pcDevice))
  {
    return;
  }
  dao_sb_init(&stRec);
  (void)dao_sb_appendf(&stRec, "%s/%s.jsonl", pstC->pstStore->pcDir, pstC->pstStore->pcDevice);
  if ((DM_FALSE == dao_plat_path_is_file(stRec.pcData)) ||
      (DM_FALSE == dao_path_inside_dir(pstC->pcRoot, stRec.pcData)))
  {
    dao_sb_free(&stRec);
    return;
  }
  dao_sv_init(&stTmpRel);
  dao__push_rel_if_under_root(pcRootN, uRLen, stRec.pcData, &stTmpRel);
  dao_sb_free(&stRec);
  if (stTmpRel.uLen > 0u)
  {
    apcIgn[4] = stTmpRel.ppcItems[0];
    if ((DM_FALSE == dao__git_run(pstC->pcRoot, apcIgn, &stIgnOut)) &&
        (DM_FALSE == dao_sv_contains(pstOutRels, stTmpRel.ppcItems[0])))
    {
      (void)dao_sv_push(pstOutRels, stTmpRel.ppcItems[0]);
    }
    dao_sb_free(&stIgnOut);
  }
  dao_sv_free(&stTmpRel);
  return;
}

static void dao__collect_git_relpaths(dm_in const dao_call_ctx_st *pstC,
                                      dm_in const dao__plan_item_st *pstItems, dm_in size_t uLen,
                                      dm_out dao_sv_st *pstOutRels)
{
  dao_sb_st stRootN;
  size_t uRLen = 0u;
  size_t uIdx = 0u;

  dao_sv_init(pstOutRels);
  dao_sb_init(&stRootN);
  (void)dao_sb_append(&stRootN, pstC->pcRoot);
  dao_path_norm_slashes(stRootN.pcData);
  uRLen = stRootN.uLen;
  while ((uRLen > 1u) && ('/' == stRootN.pcData[uRLen - 1u]))
  {
    stRootN.pcData[--uRLen] = '\0';
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    dao__push_rel_if_under_root(stRootN.pcData, uRLen, pstItems[uIdx].pcPath, pstOutRels);
  }
  dao__try_add_local_jsonl(pstC, stRootN.pcData, uRLen, pstOutRels);
  dao_sb_free(&stRootN);
  return;
}

static bool_t dao__is_template_only_err(dm_in const char *pcMsg)
{
  if (NULL == pcMsg)
  {
    return DM_FALSE;
  }
  if ((0 == strncmp(pcMsg, "missing required sections:", 26u)) ||
      (0 == strncmp(pcMsg, "checklist count ", 16u)) ||
      (0 == strncmp(pcMsg, "preconditions count ", 20u)) ||
      (0 == strncmp(pcMsg, "required 8 sections out of order", 32u)))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static size_t dao__count_blocking_errs(dm_in const dao_check_report_st *pstRep,
                                       dm_in bool_t bStrictTemplate, dm_out const char **ppcFirst)
{
  size_t uCnt = 0u;
  size_t uI = 0u;

  if (NULL != ppcFirst)
  {
    *ppcFirst = NULL;
  }
  for (uI = 0u; uI < pstRep->uLen; uI++)
  {
    const dao_issue_st *pstIt = &pstRep->pstItems[uI];
    if (DAO_LVL_ERROR != pstIt->eLevel)
    {
      continue;
    }
    if ((DM_FALSE == bStrictTemplate) && (DM_TRUE == dao__is_template_only_err(pstIt->pcMessage)))
    {
      continue;
    }
    uCnt++;
    if ((NULL != ppcFirst) && (NULL == *ppcFirst))
    {
      *ppcFirst = pstIt->pcMessage;
    }
  }
  return uCnt;
}

static dao_err_code_et dao__precheck_plan(dm_in const dao_call_ctx_st *pstC,
                                          dm_in const dao_draft_st *pstD,
                                          dm_in const dao__plan_item_st *pstItems,
                                          dm_in size_t uLen, dm_out dao_error_st *pstErr)
{
  dao_lib_st stSim;
  dao_card_st *pstCards = NULL;
  bool_t *pbOwned = NULL;
  size_t uCap = pstC->pstLib->uLen + uLen;
  size_t uIdx = 0u;
  dao_check_report_st stBase;
  dao_check_report_st stAfter;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((0u == uLen) || (0 == strcmp(pstD->pcKind, "\xe6\x94\xb9\xe9\x85\x8d\xe7\xbd\xae")))
  {
    return DAO_ERR_OK;
  }
  memset(&stSim, 0, sizeof(stSim));
  stSim.pcRoot = pstC->pstLib->pcRoot;
  stSim.pcFlow = pstC->pstLib->pcFlow;
  pstCards = (dao_card_st *)dao_mem_calloc(uCap, sizeof(dao_card_st), DAO_MEM_TAG_SERVICE);
  pbOwned = (bool_t *)dao_mem_calloc(uCap, sizeof(bool_t), DAO_MEM_TAG_SERVICE);
  if ((NULL == pstCards) || (NULL == pbOwned))
  {
    dao_mem_free(pstCards);
    dao_mem_free(pbOwned);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory for precheck");
  }
  if (pstC->pstLib->uLen > 0u)
  {
    memcpy(pstCards, pstC->pstLib->pstCards, pstC->pstLib->uLen * sizeof(dao_card_st));
  }
  stSim.pstCards = pstCards;
  stSim.uLen = pstC->pstLib->uLen;
  stSim.uCap = uCap;
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    dao_card_st stParsed;
    size_t uK = 0u;
    bool_t bRep = DM_FALSE;
    eRc = dao_card_parse(pstC->pcRoot, pstItems[uIdx].pcPath, pstItems[uIdx].pcContent, &stParsed,
                         pstErr);
    if (DAO_ERR_OK != eRc)
    {
      break;
    }
    for (uK = 0u; uK < stSim.uLen; uK++)
    {
      if ((NULL != stSim.pstCards[uK].pcId) &&
          (0 == strcmp(stSim.pstCards[uK].pcId, stParsed.pcId)))
      {
        if (DM_TRUE == pbOwned[uK])
        {
          dao_card_free(&stSim.pstCards[uK]);
        }
        stSim.pstCards[uK] = stParsed;
        pbOwned[uK] = DM_TRUE;
        bRep = DM_TRUE;
        break;
      }
    }
    if (DM_FALSE == bRep)
    {
      stSim.pstCards[stSim.uLen] = stParsed;
      pbOwned[stSim.uLen] = DM_TRUE;
      stSim.uLen++;
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    bool_t bStrict = DM_FALSE;
    size_t uBaseE = 0u;
    size_t uAfterE = 0u;
    const char *pcFirst = NULL;
    (void)dao_check_library(pstC->pstLib, pstC->pstCfg, &stBase);
    (void)dao_check_library(&stSim, pstC->pstCfg, &stAfter);
    bStrict = (0u == stBase.uErrors) ? DM_TRUE : DM_FALSE;
    uBaseE = dao__count_blocking_errs(&stBase, bStrict, NULL);
    uAfterE = dao__count_blocking_errs(&stAfter, bStrict, &pcFirst);
    if (uAfterE > uBaseE)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_GATE, "pre-write check failed (%zu -> %zu errors): %s",
                        uBaseE, uAfterE,
                        (NULL != pcFirst) ? pcFirst : "write introduces new library check error");
    }
    dao_check_report_free(&stBase);
    dao_check_report_free(&stAfter);
  }
  for (uIdx = 0u; uIdx < stSim.uLen; uIdx++)
  {
    if (DM_TRUE == pbOwned[uIdx])
    {
      dao_card_free(&stSim.pstCards[uIdx]);
    }
  }
  dao_mem_free(pstCards);
  dao_mem_free(pbOwned);
  return eRc;
}

static bool_t dao__task_used_old_ver(dm_in const dao_task_st *pstT,
                                     dm_in const dao__plan_item_st *pstItems, dm_in size_t uLen)
{
  size_t uS = 0u;
  size_t uI = 0u;

  for (uS = 0u; uS < pstT->uStepsLen; uS++)
  {
    const dao_step_st *pstSt = &pstT->pstSteps[uS];
    if ((DAO_STEP_SELECTED != pstSt->eHow) || (NULL == pstSt->pcCard))
    {
      continue;
    }
    for (uI = 0u; uI < uLen; uI++)
    {
      if ((DM_TRUE == pstItems[uI].bHasFromVer) && (NULL != pstItems[uI].pcCardId) &&
          (0 == strcmp(pstSt->pcCard, pstItems[uI].pcCardId)) &&
          ((DM_FALSE == pstSt->bHasVersion) || (pstSt->u32Version < pstItems[uI].u32ToVer)))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

static bool_t dao__tasks_downstream_link(dm_in const dao_task_st *pstOld,
                                         dm_in const dao_task_st *pstCand)
{
  size_t uA = 0u;
  size_t uB = 0u;

  if ((NULL == pstOld->pcEpisode) || (NULL == pstCand->pcEpisode) ||
      ('\0' == pstOld->pcEpisode[0]) || (0 != strcmp(pstOld->pcEpisode, pstCand->pcEpisode)) ||
      (pstCand->i64Started < pstOld->i64Started))
  {
    return DM_FALSE;
  }
  for (uA = 0u; uA < pstOld->uStepsLen; uA++)
  {
    const dao_step_st *pstSa = &pstOld->pstSteps[uA];
    if ((DAO_STEP_SELECTED != pstSa->eHow) || (NULL == pstSa->pcCard) ||
        ((DAO_LAYER_SHU != pstSa->eLayer) && (DAO_LAYER_QI != pstSa->eLayer)))
    {
      continue;
    }
    for (uB = 0u; uB < pstCand->uStepsLen; uB++)
    {
      if ((DAO_STEP_SELECTED == pstCand->pstSteps[uB].eHow) &&
          (NULL != pstCand->pstSteps[uB].pcCard) &&
          (0 == strcmp(pstSa->pcCard, pstCand->pstSteps[uB].pcCard)))
      {
        return DM_TRUE;
      }
    }
  }
  if ((DM_TRUE == pstOld->bHasFinish) && (DM_TRUE == pstCand->bHasBackfill))
  {
    for (uA = 0u; uA < pstOld->stFinish.uOutputsLen; uA++)
    {
      const char *pcOutP = pstOld->stFinish.pstOutputs[uA].pcPath;
      for (uB = 0u; (NULL != pcOutP) && (uB < pstCand->stBackfill.uEvidenceLen); uB++)
      {
        if ((NULL != pstCand->stBackfill.pstEvidence[uB].pcPath) &&
            (0 == strcmp(pcOutP, pstCand->stBackfill.pstEvidence[uB].pcPath)))
        {
          return DM_TRUE;
        }
      }
    }
  }
  return DM_FALSE;
}

typedef struct dao__rework_info
{
  dao_sv_st stNotify;
  dao_sv_st stOldTasks;
  dao_sv_st stDownTasks;
} dao__rework_info_st;

static void dao__compute_rework_and_notify(dm_in const dao_call_ctx_st *pstC,
                                           dm_in const dao_draft_st *pstD,
                                           dm_in const dao__plan_item_st *pstItems,
                                           dm_in size_t uLen, dm_out dao__rework_info_st *pstRw)
{
  const char *pcDraftEp = dao_kv_get(&pstD->stFields, "episode");
  dao_sv_st stEps;
  size_t uI = 0u;
  size_t uJ = 0u;

  dao_sv_init(&pstRw->stNotify);
  dao_sv_init(&pstRw->stOldTasks);
  dao_sv_init(&pstRw->stDownTasks);
  dao_sv_init(&stEps);
  if ((NULL != pcDraftEp) && ('\0' != pcDraftEp[0]))
  {
    (void)dao_sv_push(&stEps, pcDraftEp);
  }
  for (uI = 0u; uI < pstC->pstState->uTasksLen; uI++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uI];
    if (DM_FALSE == dao__task_used_old_ver(pstT, pstItems, uLen))
    {
      continue;
    }
    if (DM_TRUE == dao_state_task_is_open(pstT))
    {
      (void)dao_sv_push(&pstRw->stNotify, pstT->pcId);
      if ((NULL != pstT->pcEpisode) && ('\0' != pstT->pcEpisode[0]) &&
          (DM_FALSE == dao_sv_contains(&stEps, pstT->pcEpisode)))
      {
        (void)dao_sv_push(&stEps, pstT->pcEpisode);
      }
    }
  }
  for (uI = 0u; uI < pstC->pstState->uTasksLen; uI++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uI];
    if (DM_FALSE == dao__task_used_old_ver(pstT, pstItems, uLen))
    {
      continue;
    }
    if ((0u == stEps.uLen) ||
        ((NULL != pstT->pcEpisode) && (DM_TRUE == dao_sv_contains(&stEps, pstT->pcEpisode))))
    {
      (void)dao_sv_push(&pstRw->stOldTasks, pstT->pcId);
    }
  }
  for (uI = 0u; uI < pstC->pstState->uTasksLen; uI++)
  {
    const dao_task_st *pstCand = &pstC->pstState->pstTasks[uI];
    if (DM_TRUE == dao_sv_contains(&pstRw->stOldTasks, pstCand->pcId))
    {
      continue;
    }
    for (uJ = 0u; uJ < pstRw->stOldTasks.uLen; uJ++)
    {
      const dao_task_st *pstOld =
          dao_state_find_task(pstC->pstState, pstRw->stOldTasks.ppcItems[uJ]);
      if ((NULL != pstOld) && (DM_TRUE == dao__tasks_downstream_link(pstOld, pstCand)))
      {
        (void)dao_sv_push(&pstRw->stDownTasks, pstCand->pcId);
        break;
      }
    }
  }
  dao_sv_free(&stEps);
  return;
}

static void dao__draft_last_approver(dm_in const dao_draft_st *pstD, dm_out dao_sb_st *pstOut)
{
  size_t uIdx = 0u;

  dao_sb_init(pstOut);
  if (NULL == pstD)
  {
    return;
  }
  for (uIdx = pstD->uAppsLen; uIdx > 0u; uIdx--)
  {
    const dao_approval_rec_st *pstA = &pstD->pstApps[uIdx - 1u];
    if ((NULL != pstA->pcDecision) && (0 == strcmp(pstA->pcDecision, "\xe6\x89\xb9\xe5\x87\x86")) &&
        (DM_TRUE == pstA->bHasActor))
    {
      (void)dao_actor_label(&pstA->stActor, pstOut);
      return;
    }
  }
  return;
}

static dao_err_code_et dao__emit_write_events(dm_io dao_call_ctx_st *pstC,
                                              dm_in const dao_draft_st *pstD,
                                              dm_in const dao__plan_item_st *pstPrim,
                                              dm_in const dao_sv_st *pstNotify,
                                              dm_out dao_error_st *pstErr)
{
  dao_json_st *pstEv = dao_json_new_obj();
  dao_sb_st stWriter;
  dao_sb_st stApprover;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stWriter);
  (void)dao_actor_label(pstC->pstActor, &stWriter);
  dao__draft_last_approver(pstD, &stApprover);

  dao_jset_str(pstEv, "draft", pstD->pcId);
  dao_jset_str(pstEv, "card", pstPrim->pcCardId);
  dao_jset_str(pstEv, "path", pstPrim->pcPath);
  if (DM_TRUE == pstPrim->bHasFromVer)
  {
    dao_jset_int(pstEv, "from_version", (int64)pstPrim->u32FromVer);
  }
  dao_jset_int(pstEv, "to_version", (int64)pstPrim->u32ToVer);
  dao_jset_str(pstEv, "change", pstPrim->pcChange);
  dao_jset_opt_str(pstEv, "written_by", (stWriter.uLen > 0u) ? stWriter.pcData : NULL);
  dao_jset_opt_str(pstEv, "approved_by", (stApprover.uLen > 0u) ? stApprover.pcData : NULL);
  if ((NULL != pstNotify) && (pstNotify->uLen > 0u))
  {
    dao_jset_sv(pstEv, "notify", pstNotify);
  }
  eRc = dao_cctx_emit(pstC, "written", NULL, pstEv, pstErr);
  dao_sb_free(&stApprover);
  dao_sb_free(&stWriter);
  dao_json_free(pstEv);
  if ((DAO_ERR_OK == eRc) && (NULL != pstD->pcGap))
  {
    const dao_gap_st *pstGap = dao_state_find_gap(pstC->pstState, pstD->pcGap);
    if ((NULL == pstGap) || (NULL == pstGap->pcKind) ||
        (0 != strcmp(pstGap->pcKind, "\xe5\x80\x99\xe9\x80\x89\xe6\x94\xb9\xe5\x8a\xa8")))
    {
      dao_json_st *pstGe = dao_json_new_obj();
      dao_jset_str(pstGe, "gap", pstD->pcGap);
      dao_jset_str(pstGe, "how", "written");
      (void)dao_cctx_emit(pstC, "gap_resolved", NULL, pstGe, pstErr);
      dao_json_free(pstGe);
    }
  }
  return eRc;
}

dao_err_code_et dao_eng_write(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcId = NULL;
  const dao_draft_st *pstD = NULL;
  dao_draft_status_st stSt;
  dao_sb_st stHoldWhy;
  dao__plan_out_st stPlan;
  const dao__plan_item_st *pstPrim = NULL;
  dao__rework_info_st stRw;
  size_t uIdx = 0u;
  dao_sb_st stCommit;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstRwJson = NULL;
  dao_sv_st stFiles;
  dao_lock_info_st stLock;
  dao_err_code_et eRc = DAO_ERR_OK;

  (void)dao_lock_check(pstC->pcRoot, pstC->pstCfg, &stLock);
  if (DM_TRUE == stLock.bLocked)
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE, "FRAMEWORK_LOCKED: framework is locked (%s: %s)",
                      (NULL != stLock.pcSource) ? stLock.pcSource : "lock",
                      (NULL != stLock.pcReason) ? stLock.pcReason : "locked");
    dao_err_set_hint(pstErr, "run 'dao unlock' in terminal or set [guard].locked=false");
    dao_lock_info_free(&stLock);
    return DAO_ERR_GATE;
  }
  dao_lock_info_free(&stLock);

  eRc = dao_arg_req_str(pstArgs, "draft", "draft id", &pcId, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstD = dao_state_find_draft(pstC->pstState, pcId);
  if (NULL == pstD)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "draft not found: %s", pcId);
  }
  dao_evolve_draft_status(pstC, pstD, &stSt);
  if (DAO_DST_APPROVED != stSt.eKind)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "draft %s status is %s, cannot write", pcId,
                       dao_draft_status_zh(stSt.eKind));
  }
  /* 共识 #8 拍板与落盘分离：岗位持凭证落盘时校验 written_by != approved_by */
  {
    dao_sb_st stWriter;
    dao_sb_st stApprover;
    dao_sb_init(&stWriter);
    (void)dao_actor_label(pstC->pstActor, &stWriter);
    dao__draft_last_approver(pstD, &stApprover);
    if ((DAO_ROLE_POST == pstC->pstActor->eRole) &&
        ((0u == stApprover.uLen) || (0 == strcmp(stWriter.pcData, stApprover.pcData))))
    {
      dao_sb_free(&stApprover);
      dao_sb_free(&stWriter);
      return dao_err_set(pstErr, DAO_ERR_PERMISSION,
                         "WRITE_SEPARATION_REQUIRED: writer cannot be the same actor as approver");
    }
    dao_sb_free(&stApprover);
    dao_sb_free(&stWriter);
  }
  /* DAO-025 批量草稿 B... 与 sync_only=true 补账模式 */
  if ((DM_TRUE == pstD->bIsBatch) || (DM_TRUE == dao_arg_bool(pstArgs, "sync_only")))
  {
    dao_sb_st stWriter;
    dao_sb_st stApprover;
    dao_sv_st stSyncedCards;
    size_t uF = 0u;
    size_t uC = 0u;

    for (uF = 0u; uF < pstD->stBatchFiles.uLen; uF++)
    {
      dao_sb_st stAbs;
      char acSha[13];
      dao_sb_init(&stAbs);
      (void)dao_cctx_resolve(pstC, pstD->stBatchFiles.ppcItems[uF], &stAbs);
      if (DM_FALSE == dao_plat_path_is_file(stAbs.pcData))
      {
        (void)dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "batch file missing on disk: %s",
                          pstD->stBatchFiles.ppcItems[uF]);
        dao_sb_free(&stAbs);
        return DAO_ERR_NOT_FOUND;
      }
      eRc = dao_cctx_fingerprint(pstC, stAbs.pcData, acSha, pstErr);
      dao_sb_free(&stAbs);
      if (DAO_ERR_OK != eRc)
      {
        return eRc;
      }
    }
    dao_sb_init(&stWriter);
    (void)dao_actor_label(pstC->pstActor, &stWriter);
    dao__draft_last_approver(pstD, &stApprover);
    dao_sv_init(&stSyncedCards);
    if (pstD->stCards.uLen > 0u)
    {
      for (uC = 0u; uC < pstD->stCards.uLen; uC++)
      {
        (void)dao_sv_push(&stSyncedCards, pstD->stCards.ppcItems[uC]);
      }
    }
    else if (NULL != pstD->pcCard)
    {
      (void)dao_sv_push(&stSyncedCards, pstD->pcCard);
    }
    else
    {
      (void)dao_sv_push(&stSyncedCards, pcId);
    }
    for (uC = 0u; uC < stSyncedCards.uLen; uC++)
    {
      const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stSyncedCards.ppcItems[uC]);
      dao_json_st *pstEv = dao_json_new_obj();
      dao_jset_str(pstEv, "draft", pcId);
      dao_jset_str(pstEv, "card", stSyncedCards.ppcItems[uC]);
      dao_jset_str(pstEv, "path",
                   ((NULL != pstCard) && (NULL != pstCard->pcRelPath))
                       ? pstCard->pcRelPath
                       : ((uC < pstD->stBatchFiles.uLen) ? pstD->stBatchFiles.ppcItems[uC] : ""));
      dao_jset_int(pstEv, "to_version",
                   ((NULL != pstCard) && (DM_TRUE == pstCard->bHasVersion))
                       ? (int64)pstCard->u32Version
                       : 1);
      dao_jset_str(pstEv, "change", (NULL != pstD->pcChange) ? pstD->pcChange : "\xe5\xae\x9e\xe8\xb4\xa8");
      dao_jset_bool(pstEv, "sync_only", DM_TRUE);
      dao_jset_opt_str(pstEv, "written_by", (stWriter.uLen > 0u) ? stWriter.pcData : NULL);
      dao_jset_opt_str(pstEv, "approved_by", (stApprover.uLen > 0u) ? stApprover.pcData : NULL);
      eRc = dao_cctx_emit(pstC, "written", NULL, pstEv, pstErr);
      dao_json_free(pstEv);
      if (DAO_ERR_OK != eRc)
      {
        dao_sv_free(&stSyncedCards);
        dao_sb_free(&stApprover);
        dao_sb_free(&stWriter);
        return eRc;
      }
    }
    pstOut = dao_json_new_obj();
    dao_jset_str(pstOut, "draft", pcId);
    dao_jset_bool(pstOut, "sync_only", DM_TRUE);
    dao_jset_sv(pstOut, "cards", &stSyncedCards);
    dao_jset_sv(pstOut, "files", &pstD->stBatchFiles);
    dao_jset_opt_str(pstOut, "written_by", (stWriter.uLen > 0u) ? stWriter.pcData : NULL);
    dao_jset_opt_str(pstOut, "approved_by", (stApprover.uLen > 0u) ? stApprover.pcData : NULL);
    dao_sv_free(&stSyncedCards);
    dao_sb_free(&stApprover);
    dao_sb_free(&stWriter);
    *ppstOut = pstOut;
    return DAO_ERR_OK;
  }
  if (DM_TRUE == dao_evolve_hold_until_wrapup(pstC, pstD, &stHoldWhy))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE, "draft %s held until wrapup: %s", pcId,
                      stHoldWhy.pcData);
    dao_sb_free(&stHoldWhy);
    return DAO_ERR_GATE;
  }
  dao_sb_free(&stHoldWhy);

  eRc = dao__plan_draft(pstC, pstD, dao_arg_bool(pstArgs, "repair"), &stPlan, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao__plan_free(stPlan.pstItems, stPlan.uLen);
    return eRc;
  }
  if (DM_TRUE == stPlan.bRepaired)
  {
    dao__plan_free(stPlan.pstItems, stPlan.uLen);
    *ppstOut = stPlan.pstRepairOut;
    return DAO_ERR_OK;
  }
  for (uIdx = 0u; uIdx < stPlan.uLen; uIdx++)
  {
    if (DM_FALSE == dao__path_allowed(pstC, stPlan.pstItems[uIdx].pcPath))
    {
      (void)dao_err_set(pstErr, DAO_ERR_GATE, "target path outside allowed card library: %s",
                        stPlan.pstItems[uIdx].pcPath);
      dao__plan_free(stPlan.pstItems, stPlan.uLen);
      return DAO_ERR_GATE;
    }
  }
  eRc = dao__precheck_plan(pstC, pstD, stPlan.pstItems, stPlan.uLen, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao__plan_free(stPlan.pstItems, stPlan.uLen);
    return eRc;
  }
  dao__compute_rework_and_notify(pstC, pstD, stPlan.pstItems, stPlan.uLen, &stRw);
  eRc = dao__commit_group(stPlan.pstItems, stPlan.uLen, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stRw.stNotify);
    dao_sv_free(&stRw.stOldTasks);
    dao_sv_free(&stRw.stDownTasks);
    dao__plan_free(stPlan.pstItems, stPlan.uLen);
    return eRc;
  }
  pstPrim = &stPlan.pstItems[stPlan.uPrimaryIdx];
  eRc = dao__emit_write_events(pstC, pstD, pstPrim, &stRw.stNotify, pstErr);
  dao_sb_init(&stCommit);
  if ((DAO_ERR_OK == eRc) && (DM_TRUE == pstC->pstCfg->bGitCommit) && (stPlan.uLen > 0u))
  {
    dao_sv_st stRels;
    dao_sb_st stMsg;
    dao__collect_git_relpaths(pstC, stPlan.pstItems, stPlan.uLen, &stRels);
    dao_sb_init(&stMsg);
    (void)dao_sb_appendf(&stMsg, "dao write: %s v%u (%s)", pstPrim->pcCardId,
                         (unsigned)pstPrim->u32ToVer, pcId);
    (void)dao__git_local_commit(pstC->pcRoot, &stRels, stMsg.pcData, &stCommit);
    dao_sb_free(&stMsg);
    dao_sv_free(&stRels);
  }
  dao_sv_init(&stFiles);
  for (uIdx = 0u; uIdx < stPlan.uLen; uIdx++)
  {
    (void)dao_sv_push(&stFiles, stPlan.pstItems[uIdx].pcPath);
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "draft", pcId);
  dao_jset_str(pstOut, "card", pstPrim->pcCardId);
  dao_jset_int(pstOut, "version", (int64)pstPrim->u32ToVer);
  dao_jset_sv(pstOut, "files", &stFiles);
  dao_jset_sv(pstOut, "notify", &stRw.stNotify);
  pstRwJson = dao_json_new_obj();
  dao_jset_sv(pstRwJson, "old_version_tasks", &stRw.stOldTasks);
  dao_jset_sv(pstRwJson, "downstream_tasks", &stRw.stDownTasks);
  (void)dao_json_obj_set(pstOut, "rework", pstRwJson);
  dao_jset_opt_str(pstOut, "commit", (stCommit.uLen > 0u) ? stCommit.pcData : NULL);
  dao_jset_bool(pstOut, "pushed", DM_FALSE);
  {
    dao_sb_st stWlbl;
    dao_sb_st stAlbl;
    dao_sb_init(&stWlbl);
    (void)dao_actor_label(pstC->pstActor, &stWlbl);
    dao__draft_last_approver(pstD, &stAlbl);
    dao_jset_opt_str(pstOut, "written_by", (stWlbl.uLen > 0u) ? stWlbl.pcData : NULL);
    dao_jset_opt_str(pstOut, "approved_by", (stAlbl.uLen > 0u) ? stAlbl.pcData : NULL);
    dao_sb_free(&stAlbl);
    dao_sb_free(&stWlbl);
  }
  dao_sv_free(&stFiles);
  dao_sv_free(&stRw.stNotify);
  dao_sv_free(&stRw.stOldTasks);
  dao_sv_free(&stRw.stDownTasks);
  dao_sb_free(&stCommit);
  dao__plan_free(stPlan.pstItems, stPlan.uLen);
  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstOut);
    return eRc;
  }
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_evolve_draft_from_method(dm_io dao_call_ctx_st *pstC,
                                             dm_in const dao_method_draft_req_st *pstReq,
                                             dm_out dao_sb_st *pstOutDraftId,
                                             dm_out dao_error_st *pstErr)
{
  dao_json_st *pstEv = NULL;
  dao_json_st *pstFields = NULL;
  dao_sb_st stSlug;
  dao_sb_st stContent;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(pstOutDraftId);
  (void)dao_cctx_new_id(pstC, "D", pstOutDraftId);
  dao_sb_init(&stSlug);
  dao_slugify_id(pstReq->pstTask->pcId, &stSlug);
  dao_sb_init(&stContent);
  (void)dao_sb_appendf(
      &stContent,
      "---\nid: %s-cand-%s\nlayer: %s\ntitle: %s\nlifecycle: \xe5\x80\x99\xe9\x80\x89\nversion: "
      "1\n---\n"
      "# %s\n\n## \xe5\x81\x9a\xe6\xb3\x95\n\n%s\n",
      dao_layer_dir(pstReq->eLayer), (stSlug.uLen > 0u) ? stSlug.pcData : "task",
      dao_layer_zh(pstReq->eLayer), pstReq->pstTask->pcGoal, pstReq->pstTask->pcGoal,
      pstReq->pcMethod);
  dao_sb_free(&stSlug);
  pstEv = dao_json_new_obj();
  pstFields = dao_json_new_obj();
  dao_jset_str(pstFields, "what", "candidate card from nocard method");
  dao_jset_str(pstFields, "root_cause", "missing card");
  dao_jset_str(pstFields, "episode", pstReq->pstTask->pcEpisode);
  dao_jset_opt_str(pstFields, "nocard_judgment", pstReq->pcJudgId);
  dao_jset_str(pstEv, "id", pstOutDraftId->pcData);
  dao_jset_str(pstEv, "kind", "\xe6\x96\xb0\xe5\x8d\xa1");
  dao_jset_str(pstEv, "layer", dao_layer_zh(pstReq->eLayer));
  dao_jset_str(pstEv, "domain",
               (NULL != pstReq->pstTask->pcDomain) ? pstReq->pstTask->pcDomain : "\xe7\x94\xa8");
  dao_jset_str(pstEv, "content", stContent.pcData);
  dao_jset_str(pstEv, "from_task", pstReq->pstTask->pcId);
  dao_jset_str(pstEv, "visibility", "public");
  (void)dao_json_obj_set(pstEv, "fields", pstFields);
  eRc = dao_cctx_emit(pstC, "drafted", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  dao_sb_free(&stContent);
  return eRc;
}

dao_err_code_et dao_eng_present(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao_sv_st stIds;
  dao_sv_st stDone;
  const char *pcVia = dao_arg_opt_str(pstArgs, "via");
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sv_init(&stIds);
  dao_sv_init(&stDone);
  dao_arg_list(pstArgs, "drafts", &stIds);
  if (0u == stIds.uLen)
  {
    eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "missing drafts");
  }
  for (uIdx = 0u; (DAO_ERR_OK == eRc) && (uIdx < stIds.uLen); uIdx++)
  {
    const dao_draft_st *pstD = dao_state_find_draft(pstC->pstState, stIds.ppcItems[uIdx]);
    dao_json_st *pstEv = NULL;
    if (NULL == pstD)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "draft not found: %s", stIds.ppcItems[uIdx]);
      break;
    }
    if (DM_TRUE == pstD->bHasPresentedAt)
    {
      continue;
    }
    pstEv = dao_json_new_obj();
    dao_jset_str(pstEv, "draft", pstD->pcId);
    dao_jset_str(pstEv, "via", (NULL != pcVia) ? pcVia : "cli");
    eRc = dao_cctx_emit(pstC, "presented", NULL, pstEv, pstErr);
    dao_json_free(pstEv);
    if (DAO_ERR_OK == eRc)
    {
      (void)dao_sv_push(&stDone, pstD->pcId);
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    dao_json_st *pstOut = dao_json_new_obj();
    dao_jset_sv(pstOut, "presented", &stDone);
    *ppstOut = pstOut;
  }
  dao_sv_free(&stIds);
  dao_sv_free(&stDone);
  return eRc;
}
