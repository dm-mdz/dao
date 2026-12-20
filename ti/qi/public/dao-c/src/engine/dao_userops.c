/**
 ******************************************************************************
 * @file    dao_userops.c
 * @author  dao
 * @version 0.2.0
 * @brief   用户界面亲手操作（dao_user_edit 绑定/解绑/退役/补写 + preview）
 *          与要新卡登记（dao_request_card，对齐 userops.rs）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / strncmp / strlen */

#define DAO__USEROPS_MARK                                                                          \
  "\xe7\x95\x8c\xe9\x9d\xa2\xe4\xb8\x8a\xe4\xba\xb2\xe6\x89\x8b\xe6\x93\x8d\xe4\xbd\x9c\xef\xbc"   \
  "\x9a\xe7\x94\xa8\xe6\x88\xb7\xe7\xa1\xae\xe8\xae\xa4\xe5\x8d\xb3\xe6\x89\xb9\xe5\x87\x86"

bool_t dao_userops_is_request(dm_in const char *pcGapId)
{
  return ((NULL != pcGapId) && (0 == strncmp(pcGapId, "GU", 2u))) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__is_userops_draft(dm_in const dao_draft_st *pstD)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstD->uAppsLen; uIdx++)
  {
    if ((NULL != pstD->pstApps[uIdx].pcDecision) &&
        (0 == strcmp(pstD->pstApps[uIdx].pcDecision, "\xe6\x89\xb9\xe5\x87\x86")) &&
        (NULL != pstD->pstApps[uIdx].pcNote) &&
        (0 == strcmp(pstD->pstApps[uIdx].pcNote, DAO__USEROPS_MARK)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static dao_err_code_et dao__require_user_in_person(dm_in const dao_call_ctx_st *pstC,
                                                   dm_in const char *pcTool,
                                                   dm_out dao_error_st *pstErr)
{
  if ((DAO_ROLE_USER == pstC->pstActor->eRole) && (DM_TRUE == pstC->pstActor->bVerified) &&
      (NULL == pstC->pstActor->pcRelay))
  {
    return DAO_ERR_OK;
  }
  return dao_err_set(pstErr, DAO_ERR_PERMISSION, "%s requires verified user in person (no relay)",
                     pcTool);
}

dao_json_st *dao_userops_pending_json(dm_in const dao_call_ctx_st *pstC)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    const dao_draft_st *pstD = &pstC->pstState->pstDrafts[uIdx];
    dao_draft_status_st stSt;
    dao_json_st *pstRow = NULL;
    char acTime[32];
    dao_evolve_draft_status(pstC, pstD, &stSt);
    if ((DM_FALSE == dao__is_userops_draft(pstD)) || (DAO_DST_APPROVED != stSt.eKind))
    {
      continue;
    }
    dao_plat_format_local_time(pstD->i64At, acTime, sizeof(acTime));
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "draft", pstD->pcId);
    dao_jset_str(pstRow, "kind", pstD->pcKind);
    dao_jset_opt_str(pstRow, "card", pstD->pcCard);
    dao_jset_bool(pstRow, "ready",
                  (DM_FALSE == dao_evolve_hold_until_wrapup(pstC, pstD, NULL)) ? DM_TRUE
                                                                               : DM_FALSE);
    dao_jset_str(pstRow, "time", acTime);
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  return pstArr;
}

dao_json_st *dao_userops_requests_json(dm_in const dao_call_ctx_st *pstC)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->pstState->uGapsLen; uIdx++)
  {
    const dao_gap_st *pstG = &pstC->pstState->pstGaps[uIdx];
    dao_json_st *pstRow = NULL;
    char acTime[32];
    if ((NULL != pstG->pcResolved) || (DM_FALSE == dao_userops_is_request(pstG->pcId)))
    {
      continue;
    }
    dao_plat_format_local_time(pstG->i64At, acTime, sizeof(acTime));
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "gap", pstG->pcId);
    dao_jset_str(pstRow, "layer", pstG->pcLayer);
    dao_jset_str(pstRow, "goal", pstG->pcGoal);
    dao_jset_str(pstRow, "time", acTime);
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  return pstArr;
}

static dao_err_code_et dao__user_edit_flush(dm_io dao_call_ctx_st *pstC,
                                            dm_out dao_json_st **ppstOut,
                                            dm_out dao_error_st *pstErr)
{
  dao_sv_st stWritten;
  dao_sv_st stWaiting;
  dao_json_st *pstOut = dao_json_new_obj();
  size_t uIdx = 0u;

  dao_sv_init(&stWritten);
  dao_sv_init(&stWaiting);
  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    const dao_draft_st *pstD = &pstC->pstState->pstDrafts[uIdx];
    dao_draft_status_st stSt;
    dao_evolve_draft_status(pstC, pstD, &stSt);
    if ((DM_FALSE == dao__is_userops_draft(pstD)) || (DAO_DST_APPROVED != stSt.eKind))
    {
      continue;
    }
    if (DM_TRUE == dao_evolve_hold_until_wrapup(pstC, pstD, NULL))
    {
      (void)dao_sv_push(&stWaiting, pstD->pcId);
      continue;
    }
    {
      dao_json_st *pstWa = dao_json_new_obj();
      dao_json_st *pstWr = NULL;
      dao_error_st stSubErr;
      dao_err_clear(&stSubErr);
      dao_jset_str(pstWa, "draft", pstD->pcId);
      if (DAO_ERR_OK == dao_eng_write(pstC, pstWa, &pstWr, &stSubErr))
      {
        (void)dao_sv_push(&stWritten, pstD->pcId);
        dao_json_free(pstWr);
      }
      else
      {
        (void)dao_sv_push(&stWaiting, pstD->pcId);
      }
      dao_json_free(pstWa);
    }
  }
  (void)pstErr;
  dao_jset_sv(pstOut, "written", &stWritten);
  dao_jset_sv(pstOut, "waiting", &stWaiting);
  dao_sv_free(&stWritten);
  dao_sv_free(&stWaiting);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static dao_err_code_et dao__build_parent_content(dm_in const dao_card_st *pstCard,
                                                 dm_in const char *pcAction,
                                                 dm_in const char *pcParent,
                                                 dm_out dao_sb_st *pstOutContent,
                                                 dm_out dao_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  dao_sv_st stNext;
  dao_sb_st stList;
  size_t uIdx = 0u;
  bool_t bFound = DM_FALSE;

  dao_sb_init(pstOutContent);
  dao_sv_init(&stNext);
  for (uIdx = 0u; uIdx < pstCard->stParents.uLen; uIdx++)
  {
    if (0 == strcmp(pstCard->stParents.ppcItems[uIdx], pcParent))
    {
      bFound = DM_TRUE;
      if (0 == strcmp(pcAction, "\xe8\xa7\xa3\xe7\xbb\x91"))
      {
        continue;
      }
    }
    (void)dao_sv_push(&stNext, pstCard->stParents.ppcItems[uIdx]);
  }
  if (0 == strcmp(pcAction, "\xe7\xbb\x91\xe5\xae\x9a"))
  {
    if (DM_TRUE == bFound)
    {
      dao_sv_free(&stNext);
      return dao_err_set(pstErr, DAO_ERR_GATE, "%s is already parent of %s", pcParent,
                         pstCard->pcId);
    }
    (void)dao_sv_push(&stNext, pcParent);
  }
  else if (DM_FALSE == bFound)
  {
    dao_sv_free(&stNext);
    return dao_err_set(pstErr, DAO_ERR_GATE, "%s is not a parent of %s", pcParent, pstCard->pcId);
  }
  if (DM_OK != dm_fs_read_file(pstCard->pcPath, 0u, &pcRaw, &uRawLen))
  {
    dao_sv_free(&stNext);
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to read card %s", pstCard->pcPath);
  }
  dao_sb_init(&stList);
  (void)dao_sb_append_ch(&stList, '[');
  for (uIdx = 0u; uIdx < stNext.uLen; uIdx++)
  {
    if (uIdx > 0u)
    {
      (void)dao_sb_append(&stList, ", ");
    }
    (void)dao_sb_append(&stList, stNext.ppcItems[uIdx]);
  }
  (void)dao_sb_append_ch(&stList, ']');
  dao_evolve_set_front(pcRaw, "parent", stList.pcData, pstOutContent);
  dm_free(pcRaw);
  dao_sb_free(&stList);
  dao_sv_free(&stNext);
  return DAO_ERR_OK;
}

static dao_err_code_et dao__user_edit_prepare_parent(dm_in const dao_call_ctx_st *pstC,
                                                     dm_in const dao_json_st *pstArgs,
                                                     dm_in const dao_card_st *pstCard,
                                                     dm_out dao_sb_st *pstNewContent,
                                                     dm_out dao_error_st *pstErr)
{
  const char *pcAct = dao_arg_opt_str(pstArgs, "action");
  const char *pcParent = NULL;
  dao_err_code_et eRc = dao_arg_req_str(pstArgs, "parent", "parent card", &pcParent, pstErr);

  if ((DAO_ERR_OK == eRc) && (NULL != pcAct) && (0 == strcmp(pcAct, "\xe7\xbb\x91\xe5\xae\x9a")) &&
      (NULL == dao_lib_get(pstC->pstLib, pcParent)))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "parent card not found: %s", pcParent);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__build_parent_content(pstCard, (NULL != pcAct) ? pcAct : "", pcParent, pstNewContent,
                                    pstErr);
  }
  return eRc;
}

dao_err_code_et dao_eng_user_edit(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                  dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcAct = NULL;
  const char *pcCardId = NULL;
  const dao_card_st *pstCard = NULL;
  dao_sb_st stNewContent;
  dao_json_st *pstDraftArgs = NULL;
  dao_json_st *pstDraftRes = NULL;
  dao_json_st *pstAppArgs = NULL;
  dao_json_st *pstAppRes = NULL;
  dao_json_st *pstWArgs = NULL;
  dao_json_st *pstWRes = NULL;
  dao_state_st stFresh;
  const dao_state_st *pstSaved = pstC->pstState;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao__require_user_in_person(pstC, "dao_user_edit", pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_arg_req_str(pstArgs, "action", "绑定/解绑/退役/补写", &pcAct, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == strcmp(pcAct, "\xe8\xa1\xa5\xe5\x86\x99"))
  {
    return dao__user_edit_flush(pstC, ppstOut, pstErr);
  }
  if ((0 != strcmp(pcAct, "\xe7\xbb\x91\xe5\xae\x9a")) &&
      (0 != strcmp(pcAct, "\xe8\xa7\xa3\xe7\xbb\x91")) &&
      (0 != strcmp(pcAct, "\xe9\x80\x80\xe5\xbd\xb9")))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid user_edit action: %s", pcAct);
  }
  eRc = dao_arg_req_str(pstArgs, "card", "card id", &pcCardId, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstCard = dao_lib_get(pstC->pstLib, pcCardId);
  if (NULL == pstCard)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s", pcCardId);
  }
  dao_sb_init(&stNewContent);
  if ((0 == strcmp(pcAct, "\xe7\xbb\x91\xe5\xae\x9a")) ||
      (0 == strcmp(pcAct, "\xe8\xa7\xa3\xe7\xbb\x91")))
  {
    eRc = dao__user_edit_prepare_parent(pstC, pstArgs, pstCard, &stNewContent, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_sb_free(&stNewContent);
      return eRc;
    }
  }
  if (DM_TRUE == dao_arg_bool(pstArgs, "preview"))
  {
    dao_json_st *pstPrev = dao_json_new_obj();
    dao_jset_bool(pstPrev, "preview", DM_TRUE);
    dao_jset_str(pstPrev, "action", pcAct);
    dao_jset_str(pstPrev, "card", pcCardId);
    dao_sb_free(&stNewContent);
    *ppstOut = pstPrev;
    return DAO_ERR_OK;
  }
  pstDraftArgs = dao_json_new_obj();
  dao_jset_str(pstDraftArgs, "kind",
               (0 == strcmp(pcAct, "\xe9\x80\x80\xe5\xbd\xb9")) ? "\xe9\x80\x80\xe5\xbd\xb9"
                                                                : "\xe6\x94\xb9\xe5\x8d\xa1");
  dao_jset_str(pstDraftArgs, "card", pcCardId);
  dao_jset_str(pstDraftArgs, "what", pcAct);
  dao_jset_str(pstDraftArgs, "root_cause", DAO__USEROPS_MARK);
  dao_jset_str(pstDraftArgs, "level", "\xe5\xb0\x8f");
  if (stNewContent.uLen > 0u)
  {
    dao_jset_str(pstDraftArgs, "content", stNewContent.pcData);
    dao_jset_str(pstDraftArgs, "change", "\xe6\x8e\xaa\xe8\xbe\x9e");
  }
  eRc = dao_eng_draft(pstC, pstDraftArgs, &pstDraftRes, pstErr);
  dao_json_free(pstDraftArgs);
  dao_sb_free(&stNewContent);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_cctx_reload_state(pstC, &stFresh, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstDraftRes);
    return eRc;
  }
  pstC->pstState = &stFresh;
  pstAppArgs = dao_json_new_obj();
  dao_jset_str(pstAppArgs, "draft", dao_st_jstr(pstDraftRes, "draft"));
  dao_jset_str(pstAppArgs, "decision", "\xe6\x89\xb9\xe5\x87\x86");
  dao_jset_str(pstAppArgs, "level", "\xe5\xb0\x8f");
  dao_jset_str(pstAppArgs, "review_ref", "user_in_person");
  dao_jset_str(pstAppArgs, "note", DAO__USEROPS_MARK);
  eRc = dao_eng_approve(pstC, pstAppArgs, &pstAppRes, pstErr);
  dao_json_free(pstAppArgs);
  dao_json_free(pstAppRes);
  dao_state_free(&stFresh);
  pstC->pstState = pstSaved;
  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstDraftRes);
    return eRc;
  }
  eRc = dao_cctx_reload_state(pstC, &stFresh, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstDraftRes);
    return eRc;
  }
  pstC->pstState = &stFresh;
  pstWArgs = dao_json_new_obj();
  dao_jset_str(pstWArgs, "draft", dao_st_jstr(pstDraftRes, "draft"));
  if (DAO_ERR_OK == dao_eng_write(pstC, pstWArgs, &pstWRes, pstErr))
  {
    dao_jset_bool(pstWRes, "written", DM_TRUE);
    dao_jset_bool(pstWRes, "approved", DM_TRUE);
    *ppstOut = pstWRes;
  }
  else
  {
    dao_json_st *pstWaitOut = dao_json_new_obj();
    dao_jset_str(pstWaitOut, "draft", dao_st_jstr(pstDraftRes, "draft"));
    dao_jset_bool(pstWaitOut, "written", DM_FALSE);
    dao_jset_bool(pstWaitOut, "approved", DM_TRUE);
    dao_jset_str(pstWaitOut, "error", pstErr->acMessage);
    dao_err_clear(pstErr);
    *ppstOut = pstWaitOut;
  }
  dao_json_free(pstWArgs);
  dao_json_free(pstDraftRes);
  dao_state_free(&stFresh);
  pstC->pstState = pstSaved;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_request_card(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                     dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcLayer = NULL;
  const char *pcTitle = NULL;
  const char *pcParent = dao_arg_opt_str(pstArgs, "parent");
  const char *pcDom = dao_arg_opt_str(pstArgs, "domain");
  const char *pcCardId = dao_arg_opt_str(pstArgs, "id");
  dao_layer_et eL = DAO_LAYER_NONE;
  dao_sb_st stGapId;
  dao_sb_st stAutoId;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao__require_user_in_person(pstC, "dao_request_card", pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_arg_req_str(pstArgs, "layer", "layer", &pcLayer, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eL = dao_layer_parse(pcLayer);
  if (DAO_LAYER_NONE == eL)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown layer: %s", pcLayer);
  }
  eRc = dao_arg_text(pstArgs, "title", "title", 2u, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pcTitle = dao_arg_opt_str(pstArgs, "title");
  if ((NULL != pcParent) && (DAO_LAYER_DAO == eL))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "dao layer card cannot have parent");
  }
  if (NULL != pcParent)
  {
    const dao_card_st *pstP = dao_lib_get(pstC->pstLib, pcParent);
    if (NULL == pstP)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "parent card not found: %s", pcParent);
    }
    if (DM_FALSE == dao_layer_allowed_parent(eL, pstP->eLayer))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "invalid parent layer");
    }
  }
  dao_sb_init(&stGapId);
  dao_sb_init(&stAutoId);
  (void)dao_cctx_new_id(pstC, "GU", &stGapId);
  if (NULL != pcCardId)
  {
    if (DM_FALSE == dao_card_id_valid(pcCardId))
    {
      dao_sb_free(&stGapId);
      dao_sb_free(&stAutoId);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid card id: %s", pcCardId);
    }
    (void)dao_sb_append(&stAutoId, pcCardId);
  }
  else
  {
    (void)dao_sb_appendf(&stAutoId, "%s-u%lld", dao_layer_dir(eL),
                         (long long)(dao_cctx_now(pstC) / 1000));
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "id", stGapId.pcData);
  dao_jset_str(pstEv, "layer", dao_layer_zh(eL));
  dao_jset_str(pstEv, "kind", "\xe7\xbc\xba\xe5\x8d\xa1");
  dao_jset_str(pstEv, "goal", pcTitle);
  dao_jset_str(pstEv, "note", dao_default_domain_for_flow(pstC->pcFlow, pcDom));
  dao_jset_bool(pstEv, "hold", DM_FALSE);
  eRc = dao_cctx_emit(pstC, "gap_reported", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stGapId);
    dao_sb_free(&stAutoId);
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "gap", stGapId.pcData);
  dao_jset_str(pstOut, "id", stAutoId.pcData);
  dao_sb_free(&stGapId);
  dao_sb_free(&stAutoId);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}
