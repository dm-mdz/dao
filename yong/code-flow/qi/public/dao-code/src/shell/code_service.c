/**
 ******************************************************************************
 * @file    code_service.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   唯一统一核心入口 dc_call() 与无全局态上下文生命周期管理。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm/fs_util.h>

#include <string.h> /* strncmp / strlen */

dc_err_code_et dc_ctx_open(dm_in const char *pcDataDir, dm_out dc_ctx_st **ppstOut,
                           dm_out dc_error_st *pstErr)
{
  char acEnvDir[512];
  const char *pcDir = pcDataDir;
  dc_ctx_st *pstCtx = NULL;

  dc_err_clear(pstErr);
  if (NULL == ppstOut)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "output context pointer is NULL");
  }
  *ppstOut = NULL;
  dc_mem_init();
  if ((NULL == pcDir) || ('\0' == pcDir[0]))
  {
    if (DM_OK == dc_plat_getenv("DAO_CODE_DATA_DIR", acEnvDir, sizeof(acEnvDir)))
    {
      pcDir = acEnvDir;
    }
    else
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "data_dir is required (or set DAO_CODE_DATA_DIR)");
    }
  }
  if (DM_OK != dm_fs_mkdir_p(pcDir, 0755))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to create data_dir: %s", pcDir);
  }
  pstCtx = (dc_ctx_st *)dc_mem_calloc(1u, sizeof(dc_ctx_st), DC_MEM_TAG_SCOPE);
  if (NULL == pstCtx)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating context");
  }
  pstCtx->pcDataDir = dc_strdup(pcDir, DC_MEM_TAG_SCOPE);
  if (NULL == pstCtx->pcDataDir)
  {
    dc_mem_free(pstCtx);
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating data_dir");
  }
  (void)dc_plat_hostname(pstCtx->acDevice, sizeof(pstCtx->acDevice));
  *ppstOut = pstCtx;
  return DC_ERR_OK;
}

void dc_ctx_free(dm_io dc_ctx_st *pstCtx)
{
  if (NULL == pstCtx)
  {
    return;
  }
  dc_mem_free(pstCtx->pcDataDir);
  dc_mem_free(pstCtx);
  return;
}

dc_err_code_et dc_call(dm_in const dc_call_req_st *pstReq, dm_out dc_sb_st *pstOutJson,
                       dm_out dc_error_st *pstErr)
{
  dc_json_st *pstArgs = NULL;
  dc_json_st *pstOut = NULL;
  dc_exec_ctx_st stExec;
  const char *pcArgsTxt = NULL;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_err_clear(pstErr);
  if (NULL != pstOutJson)
  {
    dc_sb_clear(pstOutJson);
  }
  if ((NULL == pstReq) || (NULL == pstReq->pstCtx) || (NULL == pstReq->pcAction) ||
      ('\0' == pstReq->pcAction[0]) || (NULL == pstOutJson))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid dc_call request");
  }
  pcArgsTxt =
      ((NULL != pstReq->pcArgsJson) && ('\0' != pstReq->pcArgsJson[0])) ? pstReq->pcArgsJson : "{}";
  eRc = dc_json_parse(pcArgsTxt, strlen(pcArgsTxt), &pstArgs, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DC_JSON_OBJ != pstArgs->eType)
  {
    dc_json_free(pstArgs);
    return dc_err_set(pstErr, DC_ERR_ARGS, "args_json must be a JSON object");
  }
  stExec.pstCtx = pstReq->pstCtx;
  stExec.pcActor =
      ((NULL != pstReq->pcActorId) && ('\0' != pstReq->pcActorId[0])) ? pstReq->pcActorId : "user";

  if (0 == strncmp(pstReq->pcAction, "scope.", 6u))
  {
    eRc = dc_mod_scope_dispatch(&stExec, pstReq->pcAction, pstArgs, &pstOut, pstErr);
  }
  else if (0 == strncmp(pstReq->pcAction, "doc.", 4u))
  {
    eRc = dc_mod_doc_dispatch(&stExec, pstReq->pcAction, pstArgs, &pstOut, pstErr);
  }
  else if (0 == strncmp(pstReq->pcAction, "tc.", 3u))
  {
    eRc = dc_mod_tc_dispatch(&stExec, pstReq->pcAction, pstArgs, &pstOut, pstErr);
  }
  else if (0 == strncmp(pstReq->pcAction, "tracker.", 8u))
  {
    eRc = dc_mod_tracker_dispatch(&stExec, pstReq->pcAction, pstArgs, &pstOut, pstErr);
  }
  else if ((0 == strcmp(pstReq->pcAction, "verify")) ||
           (0 == strncmp(pstReq->pcAction, "gate.", 5u)))
  {
    eRc = dc_mod_gate_dispatch(&stExec, pstReq->pcAction, pstArgs, &pstOut, pstErr);
  }
  else
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "unknown action: %s", pstReq->pcAction);
  }
  dc_json_free(pstArgs);

  if (DC_ERR_OK == eRc)
  {
    if (NULL == pstOut)
    {
      pstOut = dc_json_new_obj();
    }
    eRc = dc_json_serialize(pstOut, DM_FALSE, pstOutJson);
    if (DC_ERR_OK != eRc)
    {
      (void)dc_err_set(pstErr, DC_ERR_IO, "failed to serialize response JSON");
    }
  }
  dc_json_free(pstOut);
  return eRc;
}
