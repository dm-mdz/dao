/**
 ******************************************************************************
 * @file    vid_service.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   dao-video 唯一核心调度入口 dv_call()（零共享可变全局态）。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <string.h> /* strcmp */

dv_err_code_et dv_call(dm_in const dv_call_req_st *pstReq, dm_out dv_sb_st *pstOutJson,
                       dm_out dv_error_st *pstErr)
{
  const char *pcArgs = NULL;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstRes = NULL;
  dv_err_code_et eRc = DV_ERR_OK;

  dv_mem_init();
  dv_err_clear(pstErr);
  if ((NULL == pstReq) || (NULL == pstReq->pcAction) || ('\0' == pstReq->pcAction[0]) ||
      (NULL == pstOutJson))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "missing action or output buffer");
  }
  dv_sb_clear(pstOutJson);
  pcArgs =
      ((NULL != pstReq->pcArgsJson) && ('\0' != pstReq->pcArgsJson[0])) ? pstReq->pcArgsJson : "{}";
  eRc = dv_json_parse(pcArgs, &pstArgs, pstErr);
  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DV_JSON_OBJ != pstArgs->eType)
  {
    dv_json_free(pstArgs);
    return dv_err_set(pstErr, DV_ERR_ARGS, "args must be a JSON object");
  }
  if (0 == strcmp(pstReq->pcAction, "gate"))
  {
    eRc = dv_mod_gate(pstArgs, pstReq->pcActorId, &pstRes, pstErr);
  }
  else if (0 == strcmp(pstReq->pcAction, "aroll"))
  {
    eRc = dv_mod_aroll(pstArgs, &pstRes, pstErr);
  }
  else if (0 == strcmp(pstReq->pcAction, "blacklist"))
  {
    eRc = dv_mod_blacklist(pstArgs, &pstRes, pstErr);
  }
  else if ((0 == strcmp(pstReq->pcAction, "sub_diff")) ||
           (0 == strcmp(pstReq->pcAction, "sub-diff")))
  {
    eRc = dv_mod_sub_diff(pstArgs, &pstRes, pstErr);
  }
  else if (0 == strcmp(pstReq->pcAction, "handoff"))
  {
    eRc = dv_mod_handoff(pstArgs, &pstRes, pstErr);
  }
  else if (0 == strcmp(pstReq->pcAction, "ledger"))
  {
    eRc = dv_mod_ledger(pstArgs, &pstRes, pstErr);
  }
  else if (0 == strcmp(pstReq->pcAction, "external"))
  {
    eRc = dv_mod_external(pstArgs, &pstRes, pstErr);
  }
  else if (0 == strcmp(pstReq->pcAction, "reports"))
  {
    eRc = dv_mod_reports(pstArgs, &pstRes, pstErr);
  }
  else
  {
    eRc = dv_err_set(pstErr, DV_ERR_ARGS, "unknown action: %s", pstReq->pcAction);
  }
  dv_json_free(pstArgs);
  if (NULL != pstRes)
  {
    (void)dv_json_serialize(pstRes, pstOutJson);
    dv_json_free(pstRes);
  }
  return eRc;
}
