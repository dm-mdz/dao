/**
 ******************************************************************************
 * @file    dao_lock.c
 * @author  dao
 * @version 0.2.1
 * @brief   框架加锁模式（共识 #19）：双层 OR 判定（ti/data/dao.lock || [guard].locked）。
 *
 * 安全红线：写锁/解锁仅限本机人类 CLI（dao lock / dao unlock），绝不暴露给 MCP。
 * MCP 仅暴露只读工具 dao_lock_status，加锁时仅拦截写框架（dao_write / dao_init_flow），
 * 100% 放行日常查卡、做任务、交账与 dao_draft 提改卡建议。
 ******************************************************************************
 */

#include "dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <string.h> /* memset / strcmp / strlen */

void dao_lock_info_free(dm_io dao_lock_info_st *pstInfo)
{
  if (NULL == pstInfo)
  {
    return;
  }
  dao_mem_free(pstInfo->pcSource);
  dao_mem_free(pstInfo->pcBy);
  dao_mem_free(pstInfo->pcReason);
  dao_mem_free(pstInfo->pcAt);
  memset(pstInfo, 0, sizeof(*pstInfo));
  return;
}

static void dao__lock_read_file(dm_in const char *pcRoot, dm_io dao_lock_info_st *pstOut)
{
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dao_json_st *pstJson = NULL;
  dao_error_st stErr;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return;
  }
  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/ti/data/dao.lock", pcRoot);
  if (DM_FALSE == dao_plat_path_is_file(stPath.pcData))
  {
    dao_sb_free(&stPath);
    return;
  }
  if (DM_OK != dm_fs_read_file(stPath.pcData, 0u, &pcRaw, &uLen))
  {
    dao_sb_free(&stPath);
    return;
  }
  dao_sb_free(&stPath);

  dao_err_clear(&stErr);
  if ((DAO_ERR_OK == dao_json_parse(pcRaw, &pstJson, &stErr)) && (NULL != pstJson) &&
      (DAO_JSON_OBJ == pstJson->eType))
  {
    const dao_json_st *pstLk = dao_json_obj_get(pstJson, "locked");
    const dao_json_st *pstBy = dao_json_obj_get(pstJson, "by");
    const dao_json_st *pstRe = dao_json_obj_get(pstJson, "reason");
    const dao_json_st *pstAt = dao_json_obj_get(pstJson, "at");
    bool_t bVal = DM_TRUE;

    if ((NULL != pstLk) && (DAO_JSON_BOOL == pstLk->eType))
    {
      bVal = pstLk->u.bVal;
    }
    if (DM_TRUE == bVal)
    {
      pstOut->bLocalFileLock = DM_TRUE;
      if ((NULL != pstBy) && (DAO_JSON_STR == pstBy->eType))
      {
        pstOut->pcBy = dao_strdup_tag(pstBy->u.pcStr, DAO_MEM_TAG_SERVICE);
      }
      if ((NULL != pstRe) && (DAO_JSON_STR == pstRe->eType))
      {
        pstOut->pcReason = dao_strdup_tag(pstRe->u.pcStr, DAO_MEM_TAG_SERVICE);
      }
      if ((NULL != pstAt) && (DAO_JSON_STR == pstAt->eType))
      {
        pstOut->pcAt = dao_strdup_tag(pstAt->u.pcStr, DAO_MEM_TAG_SERVICE);
      }
    }
    dao_json_free(pstJson);
  }
  else
  {
    /* 锁文件存在但非 JSON（如人工 touch）：按保守原则视为已加锁 */
    pstOut->bLocalFileLock = DM_TRUE;
    pstOut->pcReason = dao_strdup_tag("manual lock file", DAO_MEM_TAG_SERVICE);
  }
  dm_free(pcRaw);
  return;
}

dao_err_code_et dao_lock_check(dm_in const char *pcRoot, dm_in const dao_config_st *pstCfg,
                               dm_out dao_lock_info_st *pstOut)
{
  dao_config_st stTmpCfg;
  bool_t bLoadedTmp = DM_FALSE;

  if (NULL == pstOut)
  {
    return DAO_ERR_ARGS;
  }
  memset(pstOut, 0, sizeof(*pstOut));

  dao__lock_read_file(pcRoot, pstOut);

  if (NULL != pstCfg)
  {
    pstOut->bConfigLock = pstCfg->bGuardLocked;
  }
  else if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    dao_error_st stTmpErr;
    dao_err_clear(&stTmpErr);
    if (DAO_ERR_OK == dao_config_load(pcRoot, NULL, &stTmpCfg, &stTmpErr))
    {
      bLoadedTmp = DM_TRUE;
      pstOut->bConfigLock = stTmpCfg.bGuardLocked;
    }
  }
  if (DM_TRUE == bLoadedTmp)
  {
    dao_config_free(&stTmpCfg);
  }

  pstOut->bLocked =
      ((DM_TRUE == pstOut->bLocalFileLock) || (DM_TRUE == pstOut->bConfigLock)) ? DM_TRUE
                                                                                : DM_FALSE;
  if ((DM_TRUE == pstOut->bLocalFileLock) && (DM_TRUE == pstOut->bConfigLock))
  {
    pstOut->pcSource = dao_strdup_tag("both", DAO_MEM_TAG_SERVICE);
  }
  else if (DM_TRUE == pstOut->bLocalFileLock)
  {
    pstOut->pcSource = dao_strdup_tag("local_file", DAO_MEM_TAG_SERVICE);
  }
  else if (DM_TRUE == pstOut->bConfigLock)
  {
    pstOut->pcSource = dao_strdup_tag("config_toml", DAO_MEM_TAG_SERVICE);
  }
  else
  {
    pstOut->pcSource = dao_strdup_tag("none", DAO_MEM_TAG_SERVICE);
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_lock_set(dm_in const char *pcRoot, dm_in const char *pcBy,
                             dm_in const char *pcReason, dm_out dao_error_st *pstErr)
{
  dao_sb_st stDir;
  dao_sb_st stPath;
  dao_sb_st stJsonText;
  dao_json_st *pstObj = NULL;
  char acTime[64];
  int iRc = 0;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing repository root");
  }
  dao_sb_init(&stDir);
  dao_sb_init(&stPath);
  dao_sb_init(&stJsonText);

  (void)dao_sb_appendf(&stDir, "%s/ti/data", pcRoot);
  if (DM_OK != dm_fs_mkdir_p(stDir.pcData, 0755))
  {
    (void)dao_err_set(pstErr, DAO_ERR_IO, "failed to create %s", stDir.pcData);
    dao_sb_free(&stDir);
    dao_sb_free(&stPath);
    dao_sb_free(&stJsonText);
    return DAO_ERR_IO;
  }
  (void)dao_sb_appendf(&stPath, "%s/dao.lock", stDir.pcData);

  dao_plat_format_local_time(dao_plat_now_ms(), acTime, sizeof(acTime));
  pstObj = dao_json_new_obj();
  if (NULL == pstObj)
  {
    dao_sb_free(&stDir);
    dao_sb_free(&stPath);
    dao_sb_free(&stJsonText);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  dao_jset_bool(pstObj, "locked", DM_TRUE);
  dao_jset_str(pstObj, "by", ((NULL != pcBy) && ('\0' != pcBy[0])) ? pcBy : "user");
  dao_jset_str(pstObj, "reason",
               ((NULL != pcReason) && ('\0' != pcReason[0])) ? pcReason : "framework locked");
  dao_jset_str(pstObj, "at", acTime);

  (void)dao_json_serialize(pstObj, DM_TRUE, &stJsonText);
  (void)dao_sb_append_ch(&stJsonText, '\n');
  dao_json_free(pstObj);

  iRc = dm_fs_write_atomic(stPath.pcData, (NULL != stJsonText.pcData) ? stJsonText.pcData : "{}\n",
                           stJsonText.uLen, 0644);
  dao_sb_free(&stDir);
  dao_sb_free(&stPath);
  dao_sb_free(&stJsonText);
  if (DM_OK != iRc)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to write ti/data/dao.lock");
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_lock_unlock(dm_in const char *pcRoot, dm_in const char *pcBy,
                                dm_in const char *pcReason, dm_out dao_error_st *pstErr)
{
  dao_sb_st stPath;

  (void)pcBy;
  (void)pcReason;
  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing repository root");
  }
  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/ti/data/dao.lock", pcRoot);
  if (DM_TRUE == dao_plat_path_exists(stPath.pcData))
  {
    if (0 != dao_plat_remove_file(stPath.pcData))
    {
      dao_sb_free(&stPath);
      return dao_err_set(pstErr, DAO_ERR_IO, "failed to remove ti/data/dao.lock");
    }
  }
  dao_sb_free(&stPath);
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_lock_status(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao_lock_info_st stInfo;
  dao_json_st *pstOut = NULL;

  (void)pstArgs;
  (void)dao_lock_check(pstC->pcRoot, pstC->pstCfg, &stInfo);
  pstOut = dao_json_new_obj();
  if (NULL == pstOut)
  {
    dao_lock_info_free(&stInfo);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  dao_jset_bool(pstOut, "locked", stInfo.bLocked);
  dao_jset_str(pstOut, "source", (NULL != stInfo.pcSource) ? stInfo.pcSource : "none");
  dao_jset_bool(pstOut, "local_file_lock", stInfo.bLocalFileLock);
  dao_jset_bool(pstOut, "config_lock", stInfo.bConfigLock);
  if (NULL != stInfo.pcBy)
  {
    dao_jset_str(pstOut, "by", stInfo.pcBy);
  }
  if (NULL != stInfo.pcReason)
  {
    dao_jset_str(pstOut, "reason", stInfo.pcReason);
  }
  if (NULL != stInfo.pcAt)
  {
    dao_jset_str(pstOut, "at", stInfo.pcAt);
  }
  if (DM_TRUE == stInfo.bLocked)
  {
    dao_jset_str(
        pstOut, "hint",
        "\xe6\xa1\x86\xe6\x9e\xb6\xe5\xb7\xb2\xe5\x8a\xa0\xe9\x94\x81\xef\xbc\x9a\xe7\xa6\x81"
        "\xe6\xad\xa2\xe5\x86\x99\xe5\x8d\xa1\xe4\xb8\x8e\xe5\x88\x9d\xe5\xa7\x8b\xe5\x8c\x96"
        "\xe6\x96\xb0\xe6\xb5\x81\xef\xbc\x8c\xe6\x97\xa5\xe5\xb8\xb8\xe4\xb8\x9a\xe5\x8a\xa1"
        "\xe4\xb8\x8e dao_draft \xe4\xb8\x8d\xe5\x8f\x97\xe5\xbd\xb1\xe5\x93\x8d\xe3\x80\x82");
  }
  dao_lock_info_free(&stInfo);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}
