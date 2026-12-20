/**
 ******************************************************************************
 * @file    dao_settled.c
 * @author  dao
 * @version 0.2.0
 * @brief   既定事项与不再过问清单（dao_settled_query / dao_settled，对齐 settled.rs）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <ctype.h>  /* isdigit */
#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / strncmp / strlen */

static int dao__scope_rank(dm_in const char *pcScope)
{
  if (NULL == pcScope)
  {
    return -1;
  }
  if (0 == strcmp(pcScope, "\xe6\x9c\xac\xe6\x9c\x9f"))
  {
    return 0;
  }
  if (0 == strcmp(pcScope, "\xe6\xa0\x8f\xe7\x9b\xae"))
  {
    return 1;
  }
  if (0 == strcmp(pcScope, "\xe5\x85\xa8\xe5\xb1\x80"))
  {
    return 2;
  }
  return -1;
}

bool_t dao_settled_covers(dm_in const dao_settled_st *pstItem, dm_in const char *pcEpisode)
{
  if ((NULL == pstItem) || (NULL == pstItem->pcScope))
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pstItem->pcScope, "\xe5\x85\xa8\xe5\xb1\x80"))
  {
    return DM_TRUE;
  }
  if ((NULL == pcEpisode) || ('\0' == pcEpisode[0]))
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pstItem->pcScope, "\xe6\xa0\x8f\xe7\x9b\xae"))
  {
    size_t uPreLen = (NULL != pstItem->pcScopeValue) ? strlen(pstItem->pcScopeValue) : 0u;
    if ((uPreLen > 0u) && (0 == strncmp(pcEpisode, pstItem->pcScopeValue, uPreLen)) &&
        (0 != isdigit((unsigned char)pcEpisode[uPreLen])))
    {
      return DM_TRUE;
    }
    return DM_FALSE;
  }
  return ((NULL != pstItem->pcScopeValue) && (0 == strcmp(pcEpisode, pstItem->pcScopeValue)))
             ? DM_TRUE
             : DM_FALSE;
}

static dao_json_st *dao__settled_to_json(dm_in const dao_settled_st *pstS,
                                         dm_in const char *pcEpisode)
{
  dao_json_st *pstObj = dao_json_new_obj();
  size_t uHere = 0u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstS->uAppliedLen; uIdx++)
  {
    if ((NULL == pcEpisode) || ((NULL != pstS->pstApplied[uIdx].pcEpisode) &&
                                (0 == strcmp(pstS->pstApplied[uIdx].pcEpisode, pcEpisode))))
    {
      uHere++;
    }
  }
  dao_jset_str(pstObj, "id", pstS->pcId);
  dao_jset_str(pstObj, "content", pstS->pcContent);
  dao_jset_str(pstObj, "quote", pstS->pcQuote);
  dao_jset_str(pstObj, "scope", pstS->pcScope);
  dao_jset_str(pstObj, "scope_value", pstS->pcScopeValue);
  dao_jset_str(pstObj, "date", pstS->pcDate);
  dao_jset_opt_str(pstObj, "revoked", pstS->pcRevoked);
  dao_jset_int(pstObj, "applied_total", (int64)pstS->uAppliedLen);
  dao_jset_int(pstObj, "applied_in_episode", (int64)uHere);
  dao_jset_sv(pstObj, "history", &pstS->stHistory);
  return pstObj;
}

static dao_err_code_et dao__settled_record(dm_io dao_call_ctx_st *pstC,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_out dao_json_st **ppstOut,
                                           dm_out dao_error_st *pstErr)
{
  const char *pcScope = NULL;
  const char *pcSv = dao_arg_opt_str(pstArgs, "scope_value");
  const char *pcDate = dao_arg_opt_str(pstArgs, "date");
  dao_sb_st stId;
  char acNow[32];
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((DAO_ROLE_USER != pstC->pstActor->eRole) && (DAO_ROLE_DIRECTOR != pstC->pstActor->eRole))
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION, "only user or director can record settled");
  }
  eRc = dao_arg_text(pstArgs, "content", "content", 4u, pstErr);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_arg_text(pstArgs, "quote", "quote", 2u, pstErr);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_arg_req_str(pstArgs, "scope", "scope", &pcScope, pstErr);
  }
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (dao__scope_rank(pcScope) < 0)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "scope must be 本期/栏目/全局");
  }
  if ((2 != dao__scope_rank(pcScope)) && ((NULL == pcSv) || ('\0' == pcSv[0])))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "non-global settled requires scope_value");
  }
  dao_sb_init(&stId);
  (void)dao_cctx_new_id(pstC, "S", &stId);
  dao_plat_format_local_time(dao_cctx_now(pstC), acNow, sizeof(acNow));
  acNow[10] = '\0';
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "id", stId.pcData);
  dao_jset_str(pstEv, "content", dao_arg_opt_str(pstArgs, "content"));
  dao_jset_str(pstEv, "quote", dao_arg_opt_str(pstArgs, "quote"));
  dao_jset_str(pstEv, "scope", pcScope);
  dao_jset_str(pstEv, "scope_value", (NULL != pcSv) ? pcSv : "");
  dao_jset_str(pstEv, "date", (NULL != pcDate) ? pcDate : acNow);
  eRc = dao_cctx_emit(pstC, "settled_recorded", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stId);
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "settled", stId.pcData);
  dao_jset_str(pstOut, "scope", pcScope);
  dao_jset_str(pstOut, "scope_value", (NULL != pcSv) ? pcSv : "");
  dao_sb_free(&stId);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static dao_err_code_et dao__settled_apply(dm_io dao_call_ctx_st *pstC,
                                          dm_in const dao_json_st *pstArgs,
                                          dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcId = NULL;
  const dao_settled_st *pstS = NULL;
  const char *pcTaskId = dao_arg_opt_str(pstArgs, "task");
  const char *pcEp = dao_arg_opt_str(pstArgs, "episode");
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (DAO_ROLE_MEASURE == pstC->pstActor->eRole)
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION, "measure role cannot apply settled");
  }
  eRc = dao_arg_req_str(pstArgs, "settled", "settled id", &pcId, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstS = dao_state_find_settled(pstC->pstState, pcId);
  if (NULL == pstS)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "settled not found: %s", pcId);
  }
  if (NULL != pstS->pcRevoked)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "settled %s is revoked", pcId);
  }
  eRc = dao_arg_text(pstArgs, "what", "what", 4u, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (NULL != pcTaskId)
  {
    const dao_task_st *pstT = dao_state_find_task(pstC->pstState, pcTaskId);
    if (NULL == pstT)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "task not found: %s", pcTaskId);
    }
    pcEp = pstT->pcEpisode;
  }
  else if (NULL == pcEp)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing task or episode");
  }
  if (DM_FALSE == dao_settled_covers(pstS, pcEp))
  {
    dao_json_st *pstSubj = dao_json_new_obj();
    dao_json_st *pstDef = dao_json_new_obj();
    dao_sb_st stJid;
    dao_open_judg_req_st stJr;
    dao_jset_str(pstSubj, "settled", pcId);
    dao_jset_str(pstSubj, "want_episode", pcEp);
    dao_jset_bool(pstDef, "agree", DM_FALSE);
    memset(&stJr, 0, sizeof(stJr));
    stJr.pcKind = "\xe6\x89\xa9\xe5\xa4\xa7\xe6\x97\xa2\xe5\xae\x9a\xe4\xba\x8b\xe9\xa1\xb9";
    stJr.pcTask = pcTaskId;
    stJr.pstSubject = pstSubj;
    stJr.pstDefault = pstDef;
    stJr.pcNote = "widening settled scope requires director judgment";
    (void)dao_review_open_judgment(pstC, &stJr, &stJid, pstErr);
    dao_json_free(pstSubj);
    dao_json_free(pstDef);
    (void)dao_err_set(pstErr, DAO_ERR_GATE, "settled %s does not cover %s; opened judgment %s",
                      pcId, pcEp, stJid.pcData);
    dao_sb_free(&stJid);
    return DAO_ERR_GATE;
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "settled", pcId);
  dao_jset_str(pstEv, "what", dao_arg_opt_str(pstArgs, "what"));
  dao_jset_str(pstEv, "episode", pcEp);
  dao_jset_opt_str(pstEv, "time", dao_arg_opt_str(pstArgs, "time"));
  dao_jset_opt_str(pstEv, "task", pcTaskId);
  eRc = dao_cctx_emit(pstC, "settled_applied", pcTaskId, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "settled", pcId);
  dao_jset_bool(pstOut, "recorded", DM_TRUE);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_settled_query(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                      dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcQ = dao_arg_opt_str(pstArgs, "query");
  const char *pcTaskId = dao_arg_opt_str(pstArgs, "task");
  const char *pcEp = dao_arg_opt_str(pstArgs, "episode");
  bool_t bAll = dao_arg_bool(pstArgs, "all");
  dao_json_st *pstOut = dao_json_new_obj();
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  (void)pstErr;
  if (NULL != pcTaskId)
  {
    const dao_task_st *pstT = dao_state_find_task(pstC->pstState, pcTaskId);
    if (NULL != pstT)
    {
      pcEp = pstT->pcEpisode;
    }
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uSettledLen; uIdx++)
  {
    const dao_settled_st *pstS = &pstC->pstState->pstSettled[uIdx];
    dao_json_st *pstRow = NULL;
    if ((DM_FALSE == bAll) && (NULL != pstS->pcRevoked))
    {
      continue;
    }
    if (NULL != pcQ)
    {
      dao_sb_st stText;
      double dSim = 0.0;
      dao_sb_init(&stText);
      (void)dao_sb_appendf(&stText, "%s %s", pstS->pcContent, pstS->pcQuote);
      dSim = dao_text_overlap_sim(pcQ, stText.pcData);
      dao_sb_free(&stText);
      if (dSim < 0.3)
      {
        continue;
      }
      pstRow = dao__settled_to_json(pstS, pcEp);
      dao_jset_num(pstRow, "similarity", dSim);
      dao_jset_bool(pstRow, "covers", dao_settled_covers(pstS, pcEp));
    }
    else
    {
      pstRow = dao__settled_to_json(pstS, pcEp);
    }
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  (void)dao_json_obj_set(pstOut, (NULL != pcQ) ? "matches" : "settled", pstArr);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_settled(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcAct = NULL;
  dao_err_code_et eRc = dao_arg_req_str(pstArgs, "action", "settled action", &pcAct, pstErr);

  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == strcmp(pcAct, "\xe8\xae\xb0\xe5\xbd\x95"))
  {
    return dao__settled_record(pstC, pstArgs, ppstOut, pstErr);
  }
  if ((0 == strcmp(pcAct, "\xe6\x9f\xa5\xe8\xaf\xa2")) ||
      (0 == strcmp(pcAct, "\xe5\x88\x97\xe8\xa1\xa8")))
  {
    return dao_eng_settled_query(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcAct, "\xe8\x87\xaa\xe5\x8a\xa8\xe5\xa4\x84\xe7\x90\x86"))
  {
    return dao__settled_apply(pstC, pstArgs, ppstOut, pstErr);
  }
  if ((0 == strcmp(pcAct, "\xe6\x92\xa4\xe5\x9b\x9e")) ||
      (0 == strcmp(pcAct, "\xe6\x94\xb6\xe7\xaa\x84")))
  {
    const char *pcId = NULL;
    const dao_settled_st *pstS = NULL;
    dao_json_st *pstEv = NULL;
    dao_json_st *pstOut = NULL;
    if (DAO_ROLE_USER != pstC->pstActor->eRole)
    {
      return dao_err_set(pstErr, DAO_ERR_PERMISSION, "only user can revoke/narrow settled");
    }
    eRc = dao_arg_req_str(pstArgs, "settled", "settled id", &pcId, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    pstS = dao_state_find_settled(pstC->pstState, pcId);
    if (NULL == pstS)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "settled not found: %s", pcId);
    }
    pstEv = dao_json_new_obj();
    dao_jset_str(pstEv, "settled", pcId);
    dao_jset_str(pstEv, "action", pcAct);
    if (0 == strcmp(pcAct, "\xe6\x94\xb6\xe7\xaa\x84"))
    {
      const char *pcNewScope = NULL;
      const char *pcNewVal = NULL;
      eRc = dao_arg_req_str(pstArgs, "scope", "narrowed scope", &pcNewScope, pstErr);
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao_arg_req_str(pstArgs, "scope_value", "scope_value", &pcNewVal, pstErr);
      }
      if ((DAO_ERR_OK == eRc) && ((dao__scope_rank(pcNewScope) < 0) ||
                                  (dao__scope_rank(pcNewScope) >= dao__scope_rank(pstS->pcScope))))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_GATE, "narrowing must reduce scope");
      }
      if (DAO_ERR_OK != eRc)
      {
        dao_json_free(pstEv);
        return eRc;
      }
      dao_jset_str(pstEv, "scope", pcNewScope);
      dao_jset_str(pstEv, "scope_value", pcNewVal);
    }
    dao_jset_str(pstEv, "note",
                 (NULL != dao_arg_opt_str(pstArgs, "note")) ? dao_arg_opt_str(pstArgs, "note")
                                                            : "user changed");
    eRc = dao_cctx_emit(pstC, "settled_changed", NULL, pstEv, pstErr);
    dao_json_free(pstEv);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    pstOut = dao_json_new_obj();
    dao_jset_str(pstOut, "settled", pcId);
    dao_jset_bool(pstOut, "revoked",
                  (0 == strcmp(pcAct, "\xe6\x92\xa4\xe5\x9b\x9e")) ? DM_TRUE : DM_FALSE);
    *ppstOut = pstOut;
    return DAO_ERR_OK;
  }
  return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown settled action: %s", pcAct);
}
