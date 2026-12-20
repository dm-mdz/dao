/**
 ******************************************************************************
 * @file    dao_sync.c
 * @author  dao
 * @version 0.2.0
 * @brief   跨机 .jsonl 账本单调水位线无冲突合并（按事件 ID 去重幂等，持排他写锁）。
 *
 * 对齐 TC-DAO-46：支持三机/多设备 .jsonl 目录或单文件交叉合并；
 * 仅追加本地尚不存在的合法 JSON 事件行（dm_fs_append_line），重复执行增量严格为 0。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* qsort / bsearch */
#include <string.h> /* strcmp / strlen / strchr / memset */

static int dao__cmp_str_ptr(dm_in const void *pvA, dm_in const void *pvB)
{
  const char *const *ppcA = (const char *const *)pvA;
  const char *const *ppcB = (const char *const *)pvB;

  return strcmp(*ppcA, *ppcB);
}

static bool_t dao__sv_bsearch_has(dm_in const dao_sv_st *pstSorted, dm_in const char *pcKey)
{
  const char *pcNeedle = pcKey;

  if ((NULL == pstSorted) || (0u == pstSorted->uLen) || (NULL == pcKey))
  {
    return DM_FALSE;
  }
  return (NULL != bsearch(&pcNeedle, pstSorted->ppcItems, pstSorted->uLen, sizeof(char *),
                          dao__cmp_str_ptr))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__has_jsonl_ext(dm_in const char *pcName)
{
  size_t uLen = (NULL != pcName) ? strlen(pcName) : 0u;

  return ((uLen > 6u) && (0 == dao_strcasecmp(pcName + uLen - 6u, ".jsonl"))) ? DM_TRUE : DM_FALSE;
}

static int dao__collect_jsonl_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao_sv_st *pstFiles = (dao_sv_st *)pvUser;

  if ((DAO_DIRENT_FILE == iType) && (DM_TRUE == dao__has_jsonl_ext(pcName)))
  {
    (void)dao_sv_push(pstFiles, pcName);
  }
  return 0;
}

static void dao__index_file_ids(dm_in const char *pcFilePath, dm_io dao_sv_st *pstIds)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  const char *pcCur = NULL;

  if (DM_OK != dm_fs_read_file(pcFilePath, 0u, &pcRaw, &uLen))
  {
    return;
  }
  pcCur = pcRaw;
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLineLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    while ((uLineLen > 0u) && ('\r' == pcCur[uLineLen - 1u]))
    {
      uLineLen--;
    }
    if (uLineLen > 0u)
    {
      char *pcLine = dao_strndup_tag(pcCur, uLineLen, DAO_MEM_TAG_STATE);
      dao_json_st *pstObj = NULL;
      dao_error_st stIgn;
      dao_err_clear(&stIgn);
      if ((NULL != pcLine) && (DAO_ERR_OK == dao_json_parse(pcLine, &pstObj, &stIgn)))
      {
        const char *pcId = dao_st_jstr(pstObj, "id");
        if ((NULL != pcId) && ('\0' != pcId[0]))
        {
          (void)dao_sv_push(pstIds, pcId);
        }
        dao_json_free(pstObj);
      }
      dao_mem_free(pcLine);
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1;
  }
  dm_free(pcRaw);
  return;
}

static void dao__index_existing_ids(dm_in const char *pcRecDir, dm_out dao_sv_st *pstSortedIds)
{
  dao_sv_st stNames;
  size_t uIdx = 0u;

  dao_sv_init(pstSortedIds);
  if (DM_FALSE == dao_plat_path_is_dir(pcRecDir))
  {
    return;
  }
  dao_sv_init(&stNames);
  (void)dao_plat_scandir(pcRecDir, dao__collect_jsonl_cb, &stNames);
  for (uIdx = 0u; uIdx < stNames.uLen; uIdx++)
  {
    dao_sb_st stFull;
    dao_sb_init(&stFull);
    (void)dao_plat_path_join(&stFull, pcRecDir, stNames.ppcItems[uIdx]);
    dao__index_file_ids(stFull.pcData, pstSortedIds);
    dao_sb_free(&stFull);
  }
  dao_sv_free(&stNames);
  if (pstSortedIds->uLen > 1u)
  {
    qsort(pstSortedIds->ppcItems, pstSortedIds->uLen, sizeof(char *), dao__cmp_str_ptr);
  }
  return;
}

typedef struct dao__sync_ctx
{
  const char *pcDstDir;
  dao_sv_st *pstKnownSorted;
  dao_sv_st *pstNewSeen;
  dao_sync_report_st *pstRep;
} dao__sync_ctx_st;

static bool_t dao__seen_any(dm_in const dao__sync_ctx_st *pstCtx, dm_in const char *pcId)
{
  size_t uIdx = 0u;

  if (DM_TRUE == dao__sv_bsearch_has(pstCtx->pstKnownSorted, pcId))
  {
    return DM_TRUE;
  }
  for (uIdx = 0u; uIdx < pstCtx->pstNewSeen->uLen; uIdx++)
  {
    if (0 == strcmp(pstCtx->pstNewSeen->ppcItems[uIdx], pcId))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static dao_err_code_et dao__merge_one_line(dm_io dao__sync_ctx_st *pstCtx,
                                           dm_in const char *pcDstPath, dm_in const char *pcLine,
                                           dm_in size_t uLineLen, dm_io size_t *puAddedInFile)
{
  char *pcCopy = dao_strndup_tag(pcLine, uLineLen, DAO_MEM_TAG_STATE);
  dao_json_st *pstObj = NULL;
  const char *pcId = NULL;
  dao_error_st stIgn;
  int iRc = DM_OK;

  if (NULL == pcCopy)
  {
    return DAO_ERR_IO;
  }
  dao_err_clear(&stIgn);
  if ((DAO_ERR_OK != dao_json_parse(pcCopy, &pstObj, &stIgn)) || (DAO_JSON_OBJ != pstObj->eType))
  {
    dao_json_free(pstObj);
    dao_mem_free(pcCopy);
    pstCtx->pstRep->uEventsSkipped++;
    return DAO_ERR_OK;
  }
  pcId = dao_st_jstr(pstObj, "id");
  if ((NULL == pcId) || ('\0' == pcId[0]) || (DM_TRUE == dao__seen_any(pstCtx, pcId)))
  {
    dao_json_free(pstObj);
    dao_mem_free(pcCopy);
    pstCtx->pstRep->uEventsSkipped++;
    return DAO_ERR_OK;
  }
  iRc = dm_fs_append_line(pcDstPath, pcCopy, uLineLen);
  if (DM_OK == iRc)
  {
    (void)dao_sv_push(pstCtx->pstNewSeen, pcId);
    (*puAddedInFile)++;
    pstCtx->pstRep->uEventsAdded++;
  }
  dao_json_free(pstObj);
  dao_mem_free(pcCopy);
  return (DM_OK == iRc) ? DAO_ERR_OK : DAO_ERR_IO;
}

static dao_err_code_et dao__merge_one_file(dm_io dao__sync_ctx_st *pstCtx,
                                           dm_in const char *pcSrcPath,
                                           dm_in const char *pcBaseName,
                                           dm_out dao_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  const char *pcCur = NULL;
  dao_sb_st stDstPath;
  size_t uAdded = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (DM_OK != dm_fs_read_file(pcSrcPath, 0u, &pcRaw, &uLen))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "cannot read sync source: %s", pcSrcPath);
  }
  pstCtx->pstRep->uFilesScanned++;
  dao_sb_init(&stDstPath);
  (void)dao_plat_path_join(&stDstPath, pstCtx->pcDstDir, pcBaseName);

  pcCur = pcRaw;
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLineLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    while ((uLineLen > 0u) && ('\r' == pcCur[uLineLen - 1u]))
    {
      uLineLen--;
    }
    if (uLineLen > 0u)
    {
      eRc = dao__merge_one_line(pstCtx, stDstPath.pcData, pcCur, uLineLen, &uAdded);
      if (DAO_ERR_OK != eRc)
      {
        (void)dao_err_set(pstErr, DAO_ERR_IO, "failed appending synced line to %s",
                          stDstPath.pcData);
        break;
      }
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1;
  }
  if ((DAO_ERR_OK == eRc) && (uAdded > 0u))
  {
    char acDetail[192];
    pstCtx->pstRep->uFilesUpdated++;
    (void)snprintf(acDetail, sizeof(acDetail), "%s: +%zu events", pcBaseName, uAdded);
    (void)dao_sv_push(&pstCtx->pstRep->stDetails, acDetail);
  }
  dao_sb_free(&stDstPath);
  dm_free(pcRaw);
  return eRc;
}

void dao_sync_report_free(dm_io dao_sync_report_st *pstRep)
{
  if (NULL == pstRep)
  {
    return;
  }
  dao_sv_free(&pstRep->stDetails);
  memset(pstRep, 0, sizeof(*pstRep));
  return;
}

dao_err_code_et dao_sync_from(dm_in const char *pcRoot, dm_in const char *pcFlow,
                              dm_in const char *pcFromPath, dm_out dao_sync_report_st *pstOut,
                              dm_out dao_error_st *pstErr)
{
  dao_config_st stCfg;
  dao_sb_st stRecDir;
  dao_lock_t *pstLock = NULL;
  dao_sv_st stKnown;
  dao_sv_st stNewSeen;
  dao__sync_ctx_st stCtx;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_err_clear(pstErr);
  if ((NULL == pcRoot) || (NULL == pcFromPath) || ('\0' == pcFromPath[0]) || (NULL == pstOut))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid dao_sync_from arguments");
  }
  memset(pstOut, 0, sizeof(*pstOut));
  dao_sv_init(&pstOut->stDetails);
  if (DM_FALSE == dao_plat_path_exists(pcFromPath))
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "sync source not found: %s", pcFromPath);
  }
  eRc = dao_config_load(pcRoot, pcFlow, &stCfg, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  dao_resolve_records_dir(pcRoot, &stCfg, pcFlow, &stRecDir);
  eRc = dao_records_lock_acquire(pcRoot, pcFlow, stCfg.u32LockStaleSecs, &pstLock, pstErr);
  dao_config_free(&stCfg);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stRecDir);
    return eRc;
  }
  if (DM_OK != dm_fs_mkdir_p(stRecDir.pcData, 0755))
  {
    dao_records_lock_release(pstLock);
    dao_sb_free(&stRecDir);
    return dao_err_set(pstErr, DAO_ERR_IO, "cannot create records dir: %s", stRecDir.pcData);
  }

  dao__index_existing_ids(stRecDir.pcData, &stKnown);
  dao_sv_init(&stNewSeen);
  stCtx.pcDstDir = stRecDir.pcData;
  stCtx.pstKnownSorted = &stKnown;
  stCtx.pstNewSeen = &stNewSeen;
  stCtx.pstRep = pstOut;

  if (DM_TRUE == dao_plat_path_is_file(pcFromPath))
  {
    const char *pcSep = dao_path_last_sep(pcFromPath);
    const char *pcBase = (NULL != pcSep) ? (pcSep + 1) : pcFromPath;
    if (DM_FALSE == dao__has_jsonl_ext(pcBase))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "sync source file must end with .jsonl: %s", pcBase);
    }
    else
    {
      eRc = dao__merge_one_file(&stCtx, pcFromPath, pcBase, pstErr);
    }
  }
  else
  {
    dao_sv_st stSrcFiles;
    size_t uIdx = 0u;
    dao_sv_init(&stSrcFiles);
    (void)dao_plat_scandir(pcFromPath, dao__collect_jsonl_cb, &stSrcFiles);
    if (stSrcFiles.uLen > 1u)
    {
      qsort(stSrcFiles.ppcItems, stSrcFiles.uLen, sizeof(char *), dao__cmp_str_ptr);
    }
    for (uIdx = 0u; (DAO_ERR_OK == eRc) && (uIdx < stSrcFiles.uLen); uIdx++)
    {
      dao_sb_st stFull;
      dao_sb_init(&stFull);
      (void)dao_plat_path_join(&stFull, pcFromPath, stSrcFiles.ppcItems[uIdx]);
      eRc = dao__merge_one_file(&stCtx, stFull.pcData, stSrcFiles.ppcItems[uIdx], pstErr);
      dao_sb_free(&stFull);
    }
    dao_sv_free(&stSrcFiles);
  }

  dao_sv_free(&stNewSeen);
  dao_sv_free(&stKnown);
  dao_records_lock_release(pstLock);
  dao_sb_free(&stRecDir);
  return eRc;
}
