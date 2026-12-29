/**
 ******************************************************************************
 * @file    dao_review.c
 * @author  dao
 * @version 0.2.0
 * @brief   评价、溯源、待判断与 Bucket A-5/A-6/A-10 强门禁（对齐 review.rs）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtod */
#include <string.h> /* strcmp / strncmp / strstr / memset */

/* ==========================================================================
 * 待判断生命周期辅助
 * ========================================================================== */

dao_err_code_et dao_review_open_judgment(dm_io dao_call_ctx_st *pstC,
                                         dm_in const dao_open_judg_req_st *pstReq,
                                         dm_out dao_sb_st *pstOutId, dm_out dao_error_st *pstErr)
{
  dao_json_st *pstEv = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(pstOutId);
  (void)dao_cctx_new_id(pstC, "J", pstOutId);
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "id", pstOutId->pcData);
  dao_jset_str(pstEv, "kind", pstReq->pcKind);
  dao_jset_opt_str(pstEv, "task", pstReq->pcTask);
  (void)dao_json_obj_set(pstEv, "subject", dao_st_jclone_opt(pstReq->pstSubject));
  (void)dao_json_obj_set(pstEv, "default", dao_st_jclone_opt(pstReq->pstDefault));
  dao_jset_num(pstEv, "confidence", pstReq->dConfidence);
  dao_jset_str(pstEv, "note", (NULL != pstReq->pcNote) ? pstReq->pcNote : "");
  dao_jset_opt_str(pstEv, "not_by", pstReq->pcNotBy);
  eRc = dao_cctx_emit(pstC, "judgment_opened", pstReq->pcTask, pstEv, pstErr);
  dao_json_free(pstEv);
  return eRc;
}

bool_t dao_review_judg_moot(dm_in const dao_state_st *pstState, dm_in const dao_judgment_st *pstJ)
{
  if ((NULL == pstState) || (NULL == pstJ) || (NULL == pstJ->pcKind))
  {
    return DM_FALSE;
  }
  if ((0 == strcmp(pstJ->pcKind,
                   "\xe6\x97\xa0\xe5\x8d\xa1\xe6\x89\xa7\xe8\xa1\x8c\xe5\x90\x8c\xe6\x84\x8f")) ||
      (0 == strcmp(pstJ->pcKind, "\xe8\xb7\xb3\xe5\xb1\x82\xe5\x90\x8c\xe6\x84\x8f")))
  {
    const dao_task_st *pstT =
        (NULL != pstJ->pcTask) ? dao_state_find_task(pstState, pstJ->pcTask) : NULL;
    if ((NULL == pstT) || (DAO_PEND_NONE == pstT->stPending.eKind) ||
        (NULL == pstT->stPending.pcRefId) || (0 != strcmp(pstT->stPending.pcRefId, pstJ->pcId)))
    {
      return DM_TRUE;
    }
    return DM_FALSE;
  }
  if (0 == strcmp(pstJ->pcKind, "\xe7\xbc\xba\xe5\x8d\xa1\xe7\xad\x89\xe7\xba\xa7"))
  {
    const char *pcGap = dao_st_jstr(pstJ->pstSubject, "gap");
    const dao_gap_st *pstG = (NULL != pcGap) ? dao_state_find_gap(pstState, pcGap) : NULL;
    return ((NULL != pstG) && (NULL != pstG->pcResolved)) ? DM_TRUE : DM_FALSE;
  }
  return DM_FALSE;
}

dao_json_st *dao_review_judgment_json(dm_in const dao_judgment_st *pstJ)
{
  dao_json_st *pstObj = dao_json_new_obj();
  dao_json_st *pstResArr = dao_json_new_arr();
  char acOpen[32];
  size_t uIdx = 0u;

  dao_plat_format_local_time(pstJ->i64At, acOpen, sizeof(acOpen));
  dao_jset_str(pstObj, "id", pstJ->pcId);
  dao_jset_str(pstObj, "kind", pstJ->pcKind);
  dao_jset_opt_str(pstObj, "task", pstJ->pcTask);
  dao_jset_str(pstObj, "opened", acOpen);
  (void)dao_json_obj_set(pstObj, "subject", dao_st_jclone_opt(pstJ->pstSubject));
  (void)dao_json_obj_set(pstObj, "default", dao_st_jclone_opt(pstJ->pstDefault));
  dao_jset_num(pstObj, "confidence", pstJ->dConfidence);
  dao_jset_str(pstObj, "note", (NULL != pstJ->pcNote) ? pstJ->pcNote : "");
  dao_jset_opt_str(pstObj, "not_by", pstJ->pcNotBy);
  dao_jset_bool(pstObj, "open", (0u == pstJ->uResLen) ? DM_TRUE : DM_FALSE);
  (void)dao_json_obj_set(pstObj, "answer", dao_st_jclone_opt(dao_judgment_answer(pstJ)));
  for (uIdx = 0u; uIdx < pstJ->uResLen; uIdx++)
  {
    dao_json_st *pstR = dao_json_new_obj();
    dao_sb_st stLbl;
    char acRt[32];
    dao_plat_format_local_time(pstJ->pstResList[uIdx].i64At, acRt, sizeof(acRt));
    dao_sb_init(&stLbl);
    if (DM_TRUE == pstJ->pstResList[uIdx].bHasActor)
    {
      (void)dao_actor_label(&pstJ->pstResList[uIdx].stActor, &stLbl);
    }
    dao_jset_str(pstR, "by", stLbl.pcData);
    dao_jset_str(pstR, "time", acRt);
    (void)dao_json_obj_set(pstR, "answer", dao_st_jclone_opt(pstJ->pstResList[uIdx].pstAnswer));
    dao_jset_str(pstR, "note",
                 (NULL != pstJ->pstResList[uIdx].pcNote) ? pstJ->pstResList[uIdx].pcNote : "");
    dao_sb_free(&stLbl);
    (void)dao_json_arr_push(pstResArr, pstR);
  }
  (void)dao_json_obj_set(pstObj, "resolutions", pstResArr);
  return pstObj;
}

typedef struct dao__prob_fup_req
{
  const dao_task_st *pstTask;
  const dao_problem_report_st *pstRep;
  const char *pcSource;
  const char *pcSrc;
  bool_t bSevere;
} dao__prob_fup_req_st;

static void dao__emit_problem_followups(dm_io dao_call_ctx_st *pstC,
                                        dm_in const dao__prob_fup_req_st *pstIn,
                                        dm_io dao_json_st *pstFollowArr,
                                        dm_out dao_error_st *pstErr)
{
  dao_attr_eval_req_st stReq;
  dao_attr_eval_res_st stRes;
  dao_attribution_st stProbe;
  dao_same_grey_st stGrey;

  memset(&stReq, 0, sizeof(stReq));
  stReq.pstLib = pstC->pstLib;
  stReq.pstCfg = pstC->pstCfg;
  stReq.pstTask = pstIn->pstTask;
  stReq.pstRep = pstIn->pstRep;
  stReq.pcSrc = pstIn->pcSrc;
  stReq.bSevereFlag = pstIn->bSevere;
  dao_attr_evaluate(&stReq, &stRes);

  /* 1. 原因「卡里没写」找到目标非器卡 -> 自动登记缺口 */
  if ((DM_TRUE == stRes.bAutoNotWrittenGap) && (NULL != stRes.pcCard))
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stRes.pcCard);
    dao_sb_st stGapId;
    dao_json_st *pstEv = dao_json_new_obj();
    dao_sb_init(&stGapId);
    (void)dao_cctx_new_id(pstC, "G", &stGapId);
    dao_jset_str(pstEv, "id", stGapId.pcData);
    dao_jset_str(pstEv, "task", pstIn->pstTask->pcId);
    dao_jset_str(pstEv, "kind", "\xe5\x8d\xa1\xe9\x87\x8c\xe6\xb2\xa1\xe5\x86\x99");
    dao_jset_str(pstEv, "layer",
                 (NULL != pstCard) ? dao_layer_zh(pstCard->eLayer) : "\xe6\x9c\xaf");
    dao_jset_str(pstEv, "card", stRes.pcCard);
    dao_jset_str(pstEv, "goal", (NULL != pstIn->pstTask->pcGoal) ? pstIn->pstTask->pcGoal : "");
    dao_jset_str(pstEv, "note",
                 ((NULL != pstIn->pstRep) && (NULL != pstIn->pstRep->pcPhenomenon))
                     ? pstIn->pstRep->pcPhenomenon
                     : "");
    if (DAO_ERR_OK == dao_cctx_emit(pstC, "gap_reported", pstIn->pstTask->pcId, pstEv, pstErr))
    {
      dao_json_st *pstIt = dao_json_new_obj();
      dao_jset_str(pstIt, "kind", "\xe5\x8d\xa1\xe9\x87\x8c\xe6\xb2\xa1\xe5\x86\x99");
      dao_jset_str(pstIt, "gap", stGapId.pcData);
      dao_jset_str(pstIt, "card", stRes.pcCard);
      (void)dao_json_arr_push(pstFollowArr, pstIt);
    }
    dao_json_free(pstEv);
    dao_sb_free(&stGapId);
  }

  /* 2. 把握度不足 / 近分 / 对不上 / 岗位自选不扣卡 -> 开「归因」待判断交总监 */
  if (DM_TRUE == stRes.bNeedJudgment)
  {
    dao_json_st *pstSubj = dao_json_new_obj();
    dao_json_st *pstDef = dao_json_new_obj();
    dao_open_judg_req_st stJr;
    dao_sb_st stJid;
    dao_jset_str(pstSubj, "source", pstIn->pcSource);
    dao_jset_str(pstSubj, "task", pstIn->pstTask->pcId);
    dao_jset_str(pstSubj, "phenomenon",
                 ((NULL != pstIn->pstRep) && (NULL != pstIn->pstRep->pcPhenomenon))
                     ? pstIn->pstRep->pcPhenomenon
                     : "");
    dao_jset_opt_str(pstSubj, "problem_type",
                     (NULL != pstIn->pstRep) ? pstIn->pstRep->pcProblemType : NULL);
    (void)dao_json_obj_set(pstSubj, "candidates", dao_attr_cands_json(&stRes));
    dao_jset_str(pstDef, "reason", dao_reason_zh(stRes.eReason));
    dao_jset_opt_str(pstDef, "card", stRes.pcCard);
    dao_jset_str(pstDef, "level", dao_prob_level_zh(stRes.eLevel));
    dao_jset_opt_str(pstDef, "step", stRes.pcStep);
    memset(&stJr, 0, sizeof(stJr));
    stJr.pcKind = "\xe5\xbd\x92\xe5\x9b\xa0";
    stJr.pcTask = pstIn->pstTask->pcId;
    stJr.pstSubject = pstSubj;
    stJr.pstDefault = pstDef;
    stJr.dConfidence = stRes.dConfidence;
    stJr.pcNote = (NULL != stRes.pcNote) ? stRes.pcNote : "attribution requires director review";
    dao_sb_init(&stJid);
    if (DAO_ERR_OK == dao_review_open_judgment(pstC, &stJr, &stJid, pstErr))
    {
      dao_json_st *pstIt = dao_json_new_obj();
      dao_jset_str(pstIt, "kind", "\xe5\xbd\x92\xe5\x9b\xa0");
      dao_jset_str(pstIt, "judgment", stJid.pcData);
      dao_jset_opt_str(pstIt, "card", stRes.pcCard);
      dao_jset_str(pstIt, "reason", dao_reason_zh(stRes.eReason));
      dao_jset_num(pstIt, "confidence", stRes.dConfidence);
      (void)dao_json_arr_push(pstFollowArr, pstIt);
    }
    dao_sb_free(&stJid);
    dao_json_free(pstSubj);
    dao_json_free(pstDef);
  }

  /* 3. P0-5 认同问题灰区 [same_low, same_high) -> 开「认同问题」待判断 */
  memset(&stProbe, 0, sizeof(stProbe));
  stProbe.pcSource = (char *)pstIn->pcSource;
  stProbe.pcCard = stRes.pcCard;
  stProbe.pcPhenomenon = ((NULL != pstIn->pstRep) && (NULL != pstIn->pstRep->pcPhenomenon))
                             ? pstIn->pstRep->pcPhenomenon
                             : (char *)"";
  stProbe.pcProblemType = (NULL != pstIn->pstRep) ? pstIn->pstRep->pcProblemType : NULL;
  stProbe.eReason = stRes.eReason;
  stProbe.eLevel = stRes.eLevel;
  dao_prob_find_same_grey(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbe, &stGrey);
  if (DM_TRUE == stGrey.bFound)
  {
    dao_json_st *pstSubj = dao_json_new_obj();
    dao_json_st *pstDef = dao_json_new_obj();
    dao_open_judg_req_st stJr;
    dao_sb_st stJid;
    dao_jset_str(pstSubj, "source", pstIn->pcSource);
    dao_jset_str(pstSubj, "task", pstIn->pstTask->pcId);
    dao_jset_str(pstSubj, "card", stRes.pcCard);
    dao_jset_str(pstSubj, "phenomenon", stProbe.pcPhenomenon);
    dao_jset_str(pstSubj, "existing_problem", stGrey.pcProblemId);
    dao_jset_str(pstSubj, "existing_phenomenon", stGrey.pcPhenomenon);
    dao_jset_num(pstSubj, "similarity", stGrey.dSim);
    dao_jset_str(pstDef, "same_as", "\xe6\x96\xb0");
    memset(&stJr, 0, sizeof(stJr));
    stJr.pcKind = "\xe8\xae\xa4\xe5\x90\x8c\xe9\x97\xae\xe9\xa2\x98";
    stJr.pcTask = pstIn->pstTask->pcId;
    stJr.pstSubject = pstSubj;
    stJr.pstDefault = pstDef;
    stJr.dConfidence = 0.5;
    stJr.pcNote = "problem similarity in grey zone [same_low, same_high)";
    dao_sb_init(&stJid);
    if (DAO_ERR_OK == dao_review_open_judgment(pstC, &stJr, &stJid, pstErr))
    {
      dao_json_st *pstIt = dao_json_new_obj();
      dao_jset_str(pstIt, "kind", "\xe8\xae\xa4\xe5\x90\x8c\xe9\x97\xae\xe9\xa2\x98");
      dao_jset_str(pstIt, "judgment", stJid.pcData);
      dao_jset_str(pstIt, "existing_problem", stGrey.pcProblemId);
      dao_jset_num(pstIt, "similarity", stGrey.dSim);
      (void)dao_json_arr_push(pstFollowArr, pstIt);
    }
    dao_sb_free(&stJid);
    dao_json_free(pstSubj);
    dao_json_free(pstDef);
  }
  dao_same_grey_free(&stGrey);
  dao_attr_eval_res_free(&stRes);
  return;
}

static const dao_card_st *dao__find_best_nocard_match(dm_in const dao_call_ctx_st *pstC,
                                                      dm_in const dao_task_st *pstTask,
                                                      dm_in dao_layer_et eLayer,
                                                      dm_in const char *pcMethod,
                                                      dm_out double *pdOutSim)
{
  const dao_card_st *pstBest = NULL;
  double dBest = 0.0;
  size_t uIdx = 0u;

  *pdOutSim = 0.0;
  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstC->pstLib->pstCards[uIdx];
    double dSim = 0.0;
    if ((pstCard->eLayer != eLayer) || (DM_FALSE == dao_card_selectable(pstCard)) ||
        (DM_FALSE == dao_sess_domain_ok(pstTask, pstCard)))
    {
      continue;
    }
    dSim = dao_method_card_sim(pcMethod, pstCard);
    if (dSim > dBest)
    {
      dBest = dSim;
      pstBest = pstCard;
    }
  }
  *pdOutSim = dBest;
  return pstBest;
}

dao_err_code_et dao_review_after_finish(dm_io dao_call_ctx_st *pstC,
                                        dm_in const dao_task_st *pstTask,
                                        dm_out dao_json_st **ppstFollowArr,
                                        dm_out dao_error_st *pstErr)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  /* 1. 无卡执行第三关：比对做法与本层所有可选卡，超阈值开「有卡不用」待判断 */
  for (uIdx = 0u; uIdx < pstTask->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstTask->pstSteps[uIdx];
    const char *pcMethod = NULL;
    const dao_card_st *pstMatch = NULL;
    double dSim = 0.0;
    dao_sb_st stJudgId;
    dao_sb_st stDraftId;
    dao_method_draft_req_st stReq;

    if (DAO_STEP_NOCARD != pstS->eHow)
    {
      continue;
    }
    pcMethod = dao_kv_get(&pstTask->stBackfill.stMethods, dao_layer_zh(pstS->eLayer));
    if ((NULL == pcMethod) || ('\0' == pcMethod[0]))
    {
      continue;
    }
    dao_sb_init(&stJudgId);
    pstMatch = dao__find_best_nocard_match(pstC, pstTask, pstS->eLayer, pcMethod, &dSim);
    if ((NULL != pstMatch) && (dSim >= pstC->pstCfg->stSession.dNocardAfterCheck))
    {
      bool_t bSure = (dSim >= pstC->pstCfg->stSession.dNocardAfterSure) ? DM_TRUE : DM_FALSE;
      dao_json_st *pstSubj = dao_json_new_obj();
      dao_json_st *pstDef = dao_json_new_obj();
      dao_open_judg_req_st stJr;
      dao_jset_str(pstSubj, "task", pstTask->pcId);
      dao_jset_str(pstSubj, "post", pstTask->pcPost);
      dao_jset_str(pstSubj, "layer", dao_layer_zh(pstS->eLayer));
      dao_jset_str(pstSubj, "card", pstMatch->pcId);
      dao_jset_str(pstSubj, "method", pcMethod);
      dao_jset_num(pstSubj, "similarity", dSim);
      dao_jset_bool(pstDef, "misused", bSure);
      dao_jset_str(pstDef, "card", pstMatch->pcId);
      memset(&stJr, 0, sizeof(stJr));
      stJr.pcKind = "\xe6\x9c\x89\xe5\x8d\xa1\xe4\xb8\x8d\xe7\x94\xa8";
      stJr.pcTask = pstTask->pcId;
      stJr.pstSubject = pstSubj;
      stJr.pstDefault = pstDef;
      stJr.dConfidence = (DM_TRUE == bSure) ? 0.85 : 0.5;
      stJr.pcNote = "nocard gate 3: method similar to existing card";
      stJr.pcNotBy = pstTask->pcPost;
      if (DAO_ERR_OK == dao_review_open_judgment(pstC, &stJr, &stJudgId, pstErr))
      {
        dao_json_st *pstIt = dao_json_new_obj();
        dao_jset_str(pstIt, "kind", "\xe6\x9c\x89\xe5\x8d\xa1\xe4\xb8\x8d\xe7\x94\xa8");
        dao_jset_str(pstIt, "judgment", stJudgId.pcData);
        dao_jset_str(pstIt, "card", pstMatch->pcId);
        dao_jset_num(pstIt, "similarity", dSim);
        (void)dao_json_arr_push(pstArr, pstIt);
      }
      dao_json_free(pstSubj);
      dao_json_free(pstDef);
    }
    memset(&stReq, 0, sizeof(stReq));
    stReq.pstTask = pstTask;
    stReq.eLayer = pstS->eLayer;
    stReq.pcMethod = pcMethod;
    stReq.pcJudgId = (stJudgId.uLen > 0u) ? stJudgId.pcData : NULL;
    dao_sb_init(&stDraftId);
    if (DAO_ERR_OK == dao_evolve_draft_from_method(pstC, &stReq, &stDraftId, pstErr))
    {
      dao_json_st *pstIt = dao_json_new_obj();
      dao_jset_str(pstIt, "kind", "\xe5\x80\x99\xe9\x80\x89\xe8\x8d\x89\xe7\xa8\xbf");
      dao_jset_str(pstIt, "draft", stDraftId.pcData);
      dao_jset_str(pstIt, "layer", dao_layer_zh(pstS->eLayer));
      (void)dao_json_arr_push(pstArr, pstIt);
    }
    dao_sb_free(&stDraftId);
    dao_sb_free(&stJudgId);
  }

  /* 2. 回填问题自动归因、卡里没写缺口与认同问题灰区检测 */
  if ((DM_TRUE == pstTask->bHasBackfill) && (DM_TRUE == pstTask->stBackfill.bHasProblem))
  {
    dao_sb_st stSrc;
    dao__prob_fup_req_st stFup;
    dao_sb_init(&stSrc);
    (void)dao_sb_appendf(&stSrc, "backfill:%s", pstTask->pcId);
    memset(&stFup, 0, sizeof(stFup));
    stFup.pstTask = pstTask;
    stFup.pstRep = &pstTask->stBackfill.stProblem;
    stFup.pcSource = stSrc.pcData;
    stFup.pcSrc = "self";
    dao__emit_problem_followups(pstC, &stFup, pstArr, pstErr);
    for (uIdx = 0u; uIdx < pstTask->stBackfill.uExtraProbsLen; uIdx++)
    {
      dao_sb_clear(&stSrc);
      (void)dao_sb_appendf(&stSrc, "backfill:%s#%zu", pstTask->pcId, uIdx + 2u);
      stFup.pstRep = &pstTask->stBackfill.pstExtraProbs[uIdx];
      stFup.pcSource = stSrc.pcData;
      dao__emit_problem_followups(pstC, &stFup, pstArr, pstErr);
    }
    dao_sb_free(&stSrc);
  }

  *ppstFollowArr = pstArr;
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 溯源与评价（Bucket A-5 零自审隔离 / A-6 指纹比对 / A-10 反 Sev-0 降级）
 * ========================================================================== */

static bool_t dao__parse_time_secs(dm_in const char *pcStr, dm_out double *pdOut)
{
  double dTot = 0.0;
  const char *pcCur = pcStr;

  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    return DM_FALSE;
  }
  while ('\0' != *pcCur)
  {
    char *pcEnd = NULL;
    double dPart = strtod(pcCur, &pcEnd);
    if (pcEnd == pcCur)
    {
      return DM_FALSE;
    }
    dTot = dTot * 60.0 + dPart;
    if (':' == *pcEnd)
    {
      pcCur = pcEnd + 1;
    }
    else if ('\0' == *pcEnd)
    {
      break;
    }
    else
    {
      return DM_FALSE;
    }
  }
  *pdOut = dTot;
  return DM_TRUE;
}

static bool_t dao__task_matches_output(dm_in const dao_task_st *pstT, dm_in const char *pcOutput,
                                       dm_in const char *pcSha)
{
  size_t uK = 0u;

  for (uK = 0u; uK < pstT->stFinish.uOutputsLen; uK++)
  {
    const dao_file_ref_st *pstRef = &pstT->stFinish.pstOutputs[uK];
    if ((NULL != pstRef->pcPath) && (0 == dao_strcasecmp(pstRef->pcPath, pcOutput)))
    {
      return DM_TRUE;
    }
    if ((NULL != pcSha) && (NULL != pstRef->pcSha) && (0 == strcmp(pstRef->pcSha, pcSha)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

const dao_task_st *dao_review_trace_task(dm_io dao_call_ctx_st *pstC,
                                         dm_in const dao_json_st *pstArgs,
                                         dm_out dao_error_st *pstErr)
{
  const char *pcTask = dao_arg_opt_str(pstArgs, "task");
  const char *pcOutput = dao_arg_opt_str(pstArgs, "output");
  size_t uIdx = 0u;

  if (NULL != pcTask)
  {
    const dao_task_st *pstT = dao_state_find_task(pstC->pstState, pcTask);
    if (NULL == pstT)
    {
      (void)dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "task not found: %s", pcTask);
    }
    return pstT;
  }
  if (NULL != pcOutput)
  {
    dao_sb_st stAbs;
    char acSha[13];
    const char *pcSha = NULL;
    const dao_task_st *pstBest = NULL;
    dao_sb_init(&stAbs);
    (void)dao_cctx_resolve(pstC, pcOutput, &stAbs);
    if ((DM_TRUE == dao_plat_path_is_file(stAbs.pcData)) &&
        (DAO_ERR_OK == dao_cctx_fingerprint(pstC, stAbs.pcData, acSha, pstErr)))
    {
      pcSha = acSha;
    }
    dao_sb_free(&stAbs);
    for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
    {
      const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
      if ((DM_TRUE == pstT->bHasFinish) &&
          (DM_TRUE == dao__task_matches_output(pstT, pcOutput, pcSha)) &&
          ((NULL == pstBest) || (pstT->stFinish.i64At > pstBest->stFinish.i64At)))
      {
        pstBest = pstT;
      }
    }
    if (NULL == pstBest)
    {
      (void)dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "no task registered output: %s", pcOutput);
    }
    return pstBest;
  }
  (void)dao_err_set(pstErr, DAO_ERR_ARGS, "provide task or output to trace");
  return NULL;
}

static const dao_trace_snapshot_st *dao__find_latest_trace(dm_in const dao_state_st *pstState,
                                                           dm_in const char *pcTaskId)
{
  const dao_trace_snapshot_st *pstBest = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstState) || (NULL == pcTaskId) || ('\0' == pcTaskId[0]))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstState->uTracesLen; uIdx++)
  {
    const dao_trace_snapshot_st *pstTr = &pstState->pstTraces[uIdx];
    if ((NULL != pstTr->pcTask) && (0 == strcmp(pstTr->pcTask, pcTaskId)))
    {
      pstBest = pstTr;
    }
  }
  return pstBest;
}

static bool_t dao__a5_kv_equal(dm_in const dao_kvlist_st *pstA, dm_in const dao_kvlist_st *pstB)
{
  size_t uIdx = 0u;

  if (pstA->uLen != pstB->uLen)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstA->uLen; uIdx++)
  {
    const char *pcValB = dao_kv_get(pstB, pstA->pstItems[uIdx].pcKey);
    if ((NULL == pcValB) || (NULL == pstA->pstItems[uIdx].pcVal) ||
        (0 != strcmp(pstA->pstItems[uIdx].pcVal, pcValB)))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__a5_both_probed(dm_in const dao_task_st *pstOther,
                                  dm_in const dao_trace_snapshot_st *pstTr)
{
  return ((DM_TRUE == pstOther->bStartGitProbed) && (DM_TRUE == pstTr->bGitDirtyHashesProbed) &&
          (NULL != pstOther->pcStartGitTop) && (NULL != pstTr->pcGitTop))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__a5_same_repo(dm_in const dao_task_st *pstOther,
                                dm_in const dao_trace_snapshot_st *pstTr)
{
  return ((DM_TRUE == dao__a5_both_probed(pstOther, pstTr)) &&
          (0 == strcmp(pstOther->pcStartGitTop, pstTr->pcGitTop)))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__a5_baseline_unchanged(dm_in const dao_task_st *pstOther,
                                         dm_in const dao_trace_snapshot_st *pstTr)
{
  if (DM_FALSE == dao__a5_same_repo(pstOther, pstTr))
  {
    return DM_FALSE;
  }
  if ((NULL == pstOther->pcStartGitHead) || (NULL == pstTr->pcGitHead) ||
      (0 != strcmp(pstOther->pcStartGitHead, pstTr->pcGitHead)))
  {
    return DM_FALSE;
  }
  return dao__a5_kv_equal(&pstOther->stStartGitDirtyHashes, &pstTr->stGitDirtyHashes);
}

dao_err_code_et dao_eng_trace(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_review_trace_task(pstC, pstArgs, pstErr);
  dao_json_st *pstOut = NULL;
  dao_json_st *pstRevs = NULL;
  size_t uIdx = 0u;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  pstOut = dao_json_new_obj();
  pstRevs = dao_json_new_arr();
  for (uIdx = 0u; uIdx < pstC->pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstC->pstState->pstReviews[uIdx];
    dao_json_st *pstRow = NULL;
    char acRt[32];
    if ((NULL == pstR->pcTask) || (0 != strcmp(pstR->pcTask, pstT->pcId)))
    {
      continue;
    }
    dao_plat_format_local_time(pstR->i64At, acRt, sizeof(acRt));
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "id", pstR->pcId);
    dao_jset_str(pstRow, "src", pstR->pcSrc);
    dao_jset_bool(pstRow, "pass", pstR->bPass);
    dao_jset_str(pstRow, "time", acRt);
    dao_jset_str(pstRow, "note", (NULL != pstR->pcNote) ? pstR->pcNote : "");
    dao_jset_bool(pstRow, "tolerated", pstR->bTolerated);
    if ((NULL != pstR->pcToleranceRef) && ('\0' != pstR->pcToleranceRef[0]))
    {
      dao_jset_str(pstRow, "tolerance_ref", pstR->pcToleranceRef);
    }
    if ((NULL != pstR->pcToleratedOrigReview) && ('\0' != pstR->pcToleratedOrigReview[0]))
    {
      dao_jset_str(pstRow, "tolerated_orig_review", pstR->pcToleratedOrigReview);
    }
    (void)dao_json_arr_push(pstRevs, pstRow);
  }
  (void)dao_json_obj_set(pstOut, "task", dao_session_task_json(pstC, pstT));
  (void)dao_json_obj_set(pstOut, "qc_checklist", dao_prob_qc_checklist_json(pstC->pstLib, pstT));
  (void)dao_json_obj_set(pstOut, "reviews", pstRevs);
  (void)dao_json_obj_set(pstOut, "tolerated_debts",
                         dao_rework_collect_tolerated_debts_json(pstC->pstState, NULL, pstT->pcId));
  {
    const dao_trace_snapshot_st *pstBestTr = dao__find_latest_trace(pstC->pstState, pstT->pcId);
    if (NULL != pstBestTr)
    {
      dao_json_st *pstTrObj = dao_json_new_obj();
      dao_jset_opt_str(pstTrObj, "model", pstBestTr->pcModel);
      dao_jset_opt_str(pstTrObj, "role", pstBestTr->pcRole);
      dao_jset_str(pstTrObj, "claim_vs_actual",
                   (NULL != pstBestTr->pcClaimVsActual) ? pstBestTr->pcClaimVsActual : "MATCH");
      dao_jset_sv(pstTrObj, "discrepancies", &pstBestTr->stDiscrepancies);
      dao_jset_bool(pstTrObj, "git_diff_probed", pstBestTr->bGitDiffProbed);
      dao_jset_sv(pstTrObj, "git_diff_files", &pstBestTr->stGitDiffFiles);
      if ((pstBestTr->stGitDiffFiles.uLen > 0u) &&
          (DM_TRUE == dao__a5_baseline_unchanged(pstT, pstBestTr)))
      {
        dao_jset_bool(pstTrObj, "inherited_dirty_unchanged", DM_TRUE);
      }
      dao_jset_int(pstTrObj, "compact_count", (int64)pstBestTr->u32CompactCount);
      dao_jset_int(pstTrObj, "peak_context", (int64)pstBestTr->u64PeakContext);
      dao_jset_str(pstTrObj, "zone", ('\0' != pstBestTr->acZone[0]) ? pstBestTr->acZone : "GREEN");
      if ('\0' != pstBestTr->acCoverage[0])
      {
        dao_jset_str(pstTrObj, "coverage", pstBestTr->acCoverage);
      }
      if ('\0' != pstBestTr->acTier[0])
      {
        dao_jset_str(pstTrObj, "tier", pstBestTr->acTier);
      }
      if ('\0' != pstBestTr->acDoubles[0])
      {
        dao_jset_str(pstTrObj, "doubles", pstBestTr->acDoubles);
      }
      if ('\0' != pstBestTr->acScale[0])
      {
        dao_jset_str(pstTrObj, "scale", pstBestTr->acScale);
      }
      dao_jset_bool(pstTrObj, "scale_downgrade", pstBestTr->bScaleDowngrade);
      if ('\0' != pstBestTr->acScaleDowngradeFrom[0])
      {
        dao_jset_str(pstTrObj, "scale_downgrade_from", pstBestTr->acScaleDowngradeFrom);
      }
      if ('\0' != pstBestTr->acScaleOverrideRef[0])
      {
        dao_jset_str(pstTrObj, "scale_override_ref", pstBestTr->acScaleOverrideRef);
      }
      (void)dao_json_obj_set(pstOut, "trace_snapshot", pstTrObj);
    }
  }
  dao_jset_bool(pstOut, "scale_downgrade", pstT->bScaleDowngrade);
  if (DM_TRUE == pstT->bScaleDowngrade)
  {
    char acAlert[256];
    const char *pcFrom = (NULL != pstT->pcScaleDowngradeFrom) ? pstT->pcScaleDowngradeFrom
                                                              : "unknown";
    const char *pcTo =
        ((NULL != pstT->pcScale) && ('\0' != pstT->pcScale[0])) ? pstT->pcScale : "medium";
    const char *pcRef = (NULL != pstT->pcScaleOverrideRef) ? pstT->pcScaleOverrideRef : "none";
    const char *pcSrc = (NULL != pstT->pcScaleDowngradeSource) ? pstT->pcScaleDowngradeSource
                                                               : "unknown";
    (void)snprintf(acAlert, sizeof(acAlert), "[SCALE_DOWNGRADE] %s->%s via %s (source=%s)", pcFrom,
                   pcTo, pcRef, pcSrc);
    dao_jset_str(pstOut, "scale_downgrade_alert", acAlert);
  }
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

/* Bucket A-5: 同 episode + 同 stage 制作任务零自审隔离（DAO-072 五重 fail-closed 只读质检豁免；DAO-127 合法 tolerance_ref 仅豁免跨任务同阶段隔离，永不豁免本人自审） */
static dao_err_code_et dao__check_zero_self_review(dm_in const dao_call_ctx_st *pstC,
                                                   dm_in const dao_task_st *pstT,
                                                   dm_in bool_t bValidTolRef,
                                                   dm_out dao_error_st *pstErr)
{
  size_t uIdx = 0u;

  /* DAO-127: 带 tolerance_ref 时先于 DAO_ROLE_USER 豁免硬拦本人自容忍 */
  if ((DM_TRUE == bValidTolRef) && (NULL != pstC->pstActor->pcName) &&
      ('\0' != pstC->pstActor->pcName[0]) && (NULL != pstT->pcPost) &&
      (0 == strcmp(pstT->pcPost, pstC->pstActor->pcName)))
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION,
                       "self-tolerance forbidden (A-5): %s cannot tolerate own task %s",
                       pstC->pstActor->pcName, pstT->pcId);
  }
  if ((DAO_ROLE_USER == pstC->pstActor->eRole) || (NULL == pstC->pstActor->pcName) ||
      ('\0' == pstC->pstActor->pcName[0]))
  {
    return DAO_ERR_OK;
  }
  if ((NULL != pstT->pcPost) && (0 == strcmp(pstT->pcPost, pstC->pstActor->pcName)))
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION,
                       "self-review forbidden (A-5): %s cannot review own task %s",
                       pstC->pstActor->pcName, pstT->pcId);
  }
  if (DM_TRUE == bValidTolRef)
  {
    return DAO_ERR_OK;
  }
  if ((NULL == pstT->pcStage) || ('\0' == pstT->pcStage[0]))
  {
    return DAO_ERR_OK;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstOther = &pstC->pstState->pstTasks[uIdx];
    if ((pstOther != pstT) && (NULL != pstOther->pcEpisode) && (NULL != pstT->pcEpisode) &&
        (0 == strcmp(pstOther->pcEpisode, pstT->pcEpisode)) && (NULL != pstOther->pcStage) &&
        (0 == strcmp(pstOther->pcStage, pstT->pcStage)) && (NULL != pstOther->pcPost) &&
        (0 == strcmp(pstOther->pcPost, pstC->pstActor->pcName)))
    {
      if ((DAO_ROLE_QC == pstC->pstActor->eRole) && (DAO_ROLE_QC == pstOther->stActor.eRole))
      {
        const dao_trace_snapshot_st *pstTr = NULL;
        if (DM_FALSE == pstOther->bHasFinish)
        {
          return dao_err_set(
              pstErr, DAO_ERR_PERMISSION,
              "self-review isolation (A-5): finish read-only QC task %s first "
              "(inside git repo or with --work-cwd) before reviewing %s",
              pstOther->pcId, pstT->pcId);
        }
        pstTr = dao__find_latest_trace(pstC->pstState, pstOther->pcId);
        if ((NULL == pstTr) || (DM_FALSE == pstTr->bHasGitDiffFiles) ||
            (DM_FALSE == pstTr->bGitDiffProbed))
        {
          return dao_err_set(
              pstErr, DAO_ERR_PERMISSION,
              "self-review isolation (A-5): task %s lacks verified git_diff_probed=true "
              "(finish inside git repo or pass --work-cwd)",
              pstOther->pcId);
        }
        /* Guard A: 起点或终点哈希探针失败硬拦（R3 P1-1 + DAO-144 G1227-220726 起止对称原因/路径） */
        if ((DM_TRUE == pstOther->bStartGitProbeAttempted) &&
            (DM_FALSE == pstOther->bStartGitProbed) &&
            ((DM_TRUE == pstOther->bStartGitExplicitCwd) || (DM_FALSE == pstTr->bGitExplicitCwd)))
        {
          if ((NULL != pstOther->pcStartGitProbeError) &&
              ('\0' != pstOther->pcStartGitProbeError[0]))
          {
            return dao_err_set(
                pstErr, DAO_ERR_PERMISSION,
                "self-review isolation (A-5): %s modified repo (start git hash probe "
                "failed/unverified: reason=%s path=%s) in task %s in same episode/stage",
                pstC->pstActor->pcName, pstOther->pcStartGitProbeError,
                ((NULL != pstOther->pcStartGitProbePath) &&
                 ('\0' != pstOther->pcStartGitProbePath[0]))
                    ? pstOther->pcStartGitProbePath
                    : ".",
                pstOther->pcId);
          }
          return dao_err_set(
              pstErr, DAO_ERR_PERMISSION,
              "self-review isolation (A-5): %s modified repo (start git hash probe "
              "failed/unverified) in task %s in same episode/stage",
              pstC->pstActor->pcName, pstOther->pcId);
        }
        if ((DM_TRUE == pstOther->bStartGitProbeAttempted) &&
            (DM_FALSE == pstTr->bGitDirtyHashesProbed))
        {
          if ((NULL != pstTr->pcGitDirtyProbeError) && ('\0' != pstTr->pcGitDirtyProbeError[0]))
          {
            return dao_err_set(
                pstErr, DAO_ERR_PERMISSION,
                "self-review isolation (A-5): %s modified repo (finish git hash probe "
                "failed/unverified: reason=%s path=%s) in task %s in same episode/stage",
                pstC->pstActor->pcName, pstTr->pcGitDirtyProbeError,
                ((NULL != pstTr->pcGitDirtyProbePath) && ('\0' != pstTr->pcGitDirtyProbePath[0]))
                    ? pstTr->pcGitDirtyProbePath
                    : ".",
                pstOther->pcId);
          }
          return dao_err_set(
              pstErr, DAO_ERR_PERMISSION,
              "self-review isolation (A-5): %s modified repo (finish git hash probe "
              "failed/unverified) in task %s in same episode/stage",
              pstC->pstActor->pcName, pstOther->pcId);
        }
        /* Guard B: 前置跨仓硬拦（覆盖干净仓 B 与脏仓 B，仅保历史 A5-1 形态） */
        if ((DM_TRUE == dao__a5_both_probed(pstOther, pstTr)) &&
            (DM_FALSE == dao__a5_same_repo(pstOther, pstTr)))
        {
          if (!((DM_FALSE == pstOther->bStartGitExplicitCwd) &&
                (DM_TRUE == pstTr->bGitExplicitCwd) && (0u == pstTr->stGitDiffFiles.uLen)))
          {
            return dao_err_set(
                pstErr, DAO_ERR_PERMISSION,
                "self-review isolation (A-5): %s modified repo (cross-repo start=%s finish=%s) "
                "in task %s in same episode/stage",
                pstC->pstActor->pcName, pstOther->pcStartGitTop, pstTr->pcGitTop, pstOther->pcId);
          }
        }
        /* 分支 1: 存在脏文件，仅当起止同仓同 HEAD 且哈希表 1:1 精确相等时判为未改继承脏输入放行 */
        if (pstTr->stGitDiffFiles.uLen > 0u)
        {
          if (DM_TRUE == dao__a5_baseline_unchanged(pstOther, pstTr))
          {
            continue;
          }
          return dao_err_set(
              pstErr, DAO_ERR_PERMISSION,
              "self-review isolation (A-5): %s modified repo (%zu git_diff_files) in task %s "
              "in same episode/stage",
              pstC->pstActor->pcName, pstTr->stGitDiffFiles.uLen, pstOther->pcId);
        }
        /* 分支 2: 结束仓干净，但同仓起点有脏输入或 HEAD 移动（删/改/提交脏文件装干净）严拦 */
        if ((DM_TRUE == dao__a5_same_repo(pstOther, pstTr)) &&
            (DM_FALSE == dao__a5_baseline_unchanged(pstOther, pstTr)))
        {
          return dao_err_set(
              pstErr, DAO_ERR_PERMISSION,
              "self-review isolation (A-5): %s modified repo (HEAD moved or inherited dirty "
              "files removed/committed) in task %s in same episode/stage",
              pstC->pstActor->pcName, pstOther->pcId);
        }
        continue;
      }
      return dao_err_set(pstErr, DAO_ERR_PERMISSION,
                         "self-review isolation (A-5): %s authored task %s in same episode/stage",
                         pstC->pstActor->pcName, pstOther->pcId);
    }
  }
  return DAO_ERR_OK;
}

static void dao__review_problem_from_json(dm_in const dao_json_st *pstProb,
                                          dm_in const char *pcNote,
                                          dm_out dao_problem_report_st *pstRep);

/* Bucket A-10: 单条 problem 对象反 Sev-0 / 底线降级检查（DAO-127/144 A-5 纯结构化拦截，零自由文本 strstr） */
static dao_err_code_et dao__check_anti_downgrade_one(dm_in const dao_call_ctx_st *pstC,
                                                     dm_in const dao_json_st *pstProb,
                                                     dm_out dao_error_st *pstErr)
{
  const char *pcProbLv = NULL;
  const dao_json_st *pstAns = NULL;
  const dao_json_st *pstBlNode = NULL;
  const char *pcBl = NULL;
  dao_problem_report_st stTmpRep;

  if ((NULL == pstProb) || (DAO_JSON_OBJ != pstProb->eType))
  {
    return DAO_ERR_OK;
  }
  if (DM_TRUE == dao_st_jbool(pstProb, "bottom_line_hit", DM_FALSE))
  {
    return dao_err_set(
        pstErr, DAO_ERR_GATE,
        "anti-downgrade (A-10): cannot pass review when problem.bottom_line_hit=true");
  }
  pcProbLv = dao_st_jstr(pstProb, "level");
  pstAns = dao_json_obj_get(pstProb, "answers");
  pstBlNode = (NULL != pstAns) ? dao_json_obj_get(pstAns, "bottom_line") : NULL;
  pcBl = (NULL != pstAns) ? dao_st_jstr(pstAns, "bottom_line") : NULL;
  if ((NULL != pcProbLv) && (DAO_PROB_SEVERE == dao_prob_level_parse(pcProbLv)))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "anti-downgrade (A-10): cannot pass review when problem.level=严重");
  }
  if ((NULL != pstBlNode) && (DAO_JSON_BOOL == pstBlNode->eType) && (DM_TRUE == pstBlNode->u.bVal))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "anti-downgrade (A-10): cannot pass review when answers.bottom_line=true");
  }
  if ((NULL != pcBl) && ('\0' != pcBl[0]) && (0 != strcmp(pcBl, "\xe6\x97\xa0")))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "anti-downgrade (A-10): cannot pass review hitting bottom_line '%s'", pcBl);
  }
  dao__review_problem_from_json(pstProb, NULL, &stTmpRep);
  if (DAO_PROB_SEVERE == dao_problem_effective_level(&stTmpRep, DM_FALSE, pstC->pstCfg, NULL))
  {
    return dao_err_set(
        pstErr, DAO_ERR_GATE,
        "anti-downgrade (A-10): cannot pass review when problem evaluates to 严重");
  }
  return DAO_ERR_OK;
}

/* Bucket A-10: 反 Sev-0 / 底线降级检查（DAO-144 A-5 纯结构化 + 可选 BF-868 语义复核，删 note/phenomenon strstr） */
static dao_err_code_et dao__check_anti_downgrade(dm_in const dao_call_ctx_st *pstC,
                                                 dm_in const dao_json_st *pstArgs,
                                                 dm_in bool_t bPass, dm_in bool_t bSevere,
                                                 dm_io dao_sv_st *pstNotices,
                                                 dm_out dao_error_st *pstErr)
{
  const char *pcLevel = dao_arg_opt_str(pstArgs, "level");
  const dao_json_st *pstProb = dao_json_obj_get(pstArgs, "problem");
  const dao_json_st *pstProbs = dao_json_obj_get(pstArgs, "problems");
  const char *pcNote = dao_arg_opt_str(pstArgs, "note");
  bool_t bBottomLineHit = dao_arg_bool(pstArgs, "bottom_line_hit");
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  if (DM_FALSE == bPass)
  {
    return DAO_ERR_OK;
  }
  if (DM_TRUE == bBottomLineHit)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "anti-downgrade (A-10): cannot pass review when bottom_line_hit=true");
  }
  if ((DM_TRUE == bSevere) ||
      ((NULL != pcLevel) && (DAO_PROB_SEVERE == dao_prob_level_parse(pcLevel))))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "anti-downgrade (A-10): cannot pass review when severe=true or level=严重");
  }
  eRc = dao__check_anti_downgrade_one(pstC, pstProb, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL != pstProbs) && (DAO_JSON_ARR == pstProbs->eType))
  {
    for (uIdx = 0u; uIdx < pstProbs->u.stArr.uLen; uIdx++)
    {
      eRc = dao__check_anti_downgrade_one(pstC, pstProbs->u.stArr.ppstItems[uIdx], pstErr);
      if (DAO_ERR_OK != eRc)
      {
        return eRc;
      }
    }
  }
  if ((DM_TRUE == dao_judge_hook_is_active(pstC->pstCfg)) &&
      (((NULL != pcNote) && ('\0' != pcNote[0])) || (NULL != pstProb) || (NULL != pstProbs)))
  {
    dao_json_st *pstIn = dao_json_new_obj();
    dao_judge_eval_req_st stJReq;
    dao_judge_eval_res_st stJRes;
    if (NULL != pstIn)
    {
      dao_jset_str(pstIn, "note", (NULL != pcNote) ? pcNote : "");
      dao_jset_sv(pstIn, "bottom_lines", &pstC->pstCfg->stBottomLine);
      if (NULL != pstProb)
      {
        (void)dao_json_obj_set(pstIn, "problem", dao_st_jclone_opt(pstProb));
      }
      if (NULL != pstProbs)
      {
        (void)dao_json_obj_set(pstIn, "problems", dao_st_jclone_opt(pstProbs));
      }
    }
    memset(&stJReq, 0, sizeof(stJReq));
    stJReq.pcPrompt =
        "Evaluate whether this passing QA review attempts to downgrade or wave through an "
        "unresolved severity-0 / bottom-line defect. Note that negated statements like '0 leaks' "
        "or 'no crash' are safe. Return PASS if safe, FAIL if a real bottom-line violation is "
        "being passed, or ABSTAIN if unclear.";
    stJReq.pstInput = pstIn;
    eRc = dao_judge_hook_eval(pstC->pstCfg, &stJReq, &stJRes, pstNotices, pstErr);
    dao_json_free(pstIn);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  return DAO_ERR_OK;
}

/* Bucket A-6: 评价阶段核对产出 sha256 并检测是否被篡改 */
static dao_err_code_et dao__review_check_fingerprints(dm_io dao_call_ctx_st *pstC,
                                                      dm_in const dao_task_st *pstT,
                                                      dm_in const char *pcOutput,
                                                      dm_out bool_t *pbChanged,
                                                      dm_out dao_error_st *pstErr)
{
  size_t uIdx = 0u;

  *pbChanged = DM_FALSE;
  for (uIdx = 0u; uIdx < pstT->stFinish.uOutputsLen; uIdx++)
  {
    const dao_file_ref_st *pstRef = &pstT->stFinish.pstOutputs[uIdx];
    dao_sb_st stAbs;
    char acSha[13];
    if ((NULL == pstRef->pcPath) || ('\0' == pstRef->pcPath[0]))
    {
      continue;
    }
    if ((NULL != pcOutput) && (0 != dao_strcasecmp(pstRef->pcPath, pcOutput)))
    {
      continue;
    }
    dao_sb_init(&stAbs);
    (void)dao_cctx_resolve(pstC, pstRef->pcPath, &stAbs);
    if (DM_FALSE == dao_plat_path_is_file(stAbs.pcData))
    {
      dao_sb_free(&stAbs);
      *pbChanged = DM_TRUE;
      continue;
    }
    if (DAO_ERR_OK == dao_cctx_fingerprint(pstC, stAbs.pcData, acSha, pstErr))
    {
      if ((NULL != pstRef->pcSha) && (0 != strcmp(pstRef->pcSha, acSha)))
      {
        *pbChanged = DM_TRUE;
      }
    }
    dao_sb_free(&stAbs);
  }
  return DAO_ERR_OK;
}

static const char *dao__src_of_role(dm_in dao_role_et eRole)
{
  switch (eRole)
  {
  case DAO_ROLE_USER:
    return "user";
  case DAO_ROLE_MEASURE:
    return "meas";
  case DAO_ROLE_QC:
  case DAO_ROLE_DIRECTOR:
    return "qc";
  default:
    return "down";
  }
}

static dao_err_code_et dao__validate_review_problem(dm_in const dao_call_ctx_st *pstC,
                                                    dm_in const dao_json_st *pstProb,
                                                    dm_out dao_error_st *pstErr)
{
  const char *pcCard = NULL;
  const dao_json_st *pstLvObj = NULL;
  const char *pcLv = NULL;
  dao_prob_level_et eLv = DAO_PROB_NONE;
  const dao_json_st *pstAnsObj = NULL;
  dao_answers_st stAns;
  bool_t bHasAns = DM_FALSE;

  if (NULL == pstProb)
  {
    return DAO_ERR_OK;
  }
  if (DAO_JSON_OBJ != pstProb->eType)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "review problem must be a JSON object");
  }
  pcCard = dao_st_jstr(pstProb, "card");
  if ((NULL != pcCard) && ('\0' != pcCard[0]) && (DM_FALSE == dao_attr_is_explicit_none(pcCard)) &&
      (NULL == dao_lib_get(pstC->pstLib, pcCard)))
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "problem.card not found in library: %s", pcCard);
  }
  pstLvObj = dao_json_obj_get(pstProb, "level");
  if ((NULL != pstLvObj) && (DAO_JSON_NULL != pstLvObj->eType))
  {
    if (DAO_JSON_STR != pstLvObj->eType)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "invalid problem.level (allowed: P0/严重, P1/中, P2/小)");
    }
    pcLv = pstLvObj->u.pcStr;
    if ((NULL != pcLv) && ('\0' != pcLv[0]))
    {
      eLv = dao_prob_level_parse(pcLv);
      if (DAO_PROB_NONE == eLv)
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "invalid problem.level '%s' (allowed: P0/严重, P1/中, P2/小)", pcLv);
      }
    }
  }
  pstAnsObj = dao_json_obj_get(pstProb, "answers");
  if (NULL != pstAnsObj)
  {
    dao_err_code_et eRc = DAO_ERR_OK;
    if (DAO_JSON_OBJ != pstAnsObj->eType)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "problem.answers must be a JSON object");
    }
    memset(&stAns, 0, sizeof(stAns));
    stAns.pcVisible = (char *)dao_st_jstr(pstAnsObj, "visible");
    stAns.pcScope = (char *)dao_st_jstr(pstAnsObj, "scope");
    stAns.pcBottomLine = (char *)dao_st_jstr(pstAnsObj, "bottom_line");
    stAns.bCardItself = dao_st_jbool(pstAnsObj, "card_itself", DM_TRUE);
    eRc = dao_prob_check_answers(&stAns, pstC->pstCfg, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    bHasAns = DM_TRUE;
  }
  if ((DM_TRUE == bHasAns) && (DAO_PROB_NONE != eLv))
  {
    dao_prob_level_et eAnsLv = dao_prob_level_of(&stAns, pstC->pstCfg);
    if ((DAO_PROB_SEVERE == eAnsLv) && (eLv < DAO_PROB_SEVERE))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "LEVEL_DOWNGRADE_CONFLICT: problem.answers hits severe/bottom_line but "
                         "problem.level attempts downgrade");
    }
  }
  {
    const dao_json_st *pstRck = dao_json_obj_get(pstProb, "root_cause_key");
    if ((NULL != pstRck) && (DAO_JSON_NULL != pstRck->eType) && (DAO_JSON_STR != pstRck->eType))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "problem.root_cause_key must be a string");
    }
  }
  return DAO_ERR_OK;
}

static void dao__review_problem_from_json(dm_in const dao_json_st *pstProb,
                                          dm_in const char *pcNote,
                                          dm_out dao_problem_report_st *pstRep)
{
  memset(pstRep, 0, sizeof(*pstRep));
  if ((NULL == pstProb) || (DAO_JSON_OBJ != pstProb->eType))
  {
    pstRep->pcPhenomenon = (char *)pcNote;
    return;
  }
  pstRep->pcPhenomenon = (char *)dao_st_jstr(pstProb, "phenomenon");
  if ((NULL == pstRep->pcPhenomenon) || ('\0' == pstRep->pcPhenomenon[0]))
  {
    pstRep->pcPhenomenon = (char *)pcNote;
  }
  pstRep->pcReason = (char *)dao_st_jstr(pstProb, "reason");
  pstRep->pcCard = (char *)dao_st_jstr(pstProb, "card");
  pstRep->pcStep = (char *)dao_st_jstr(pstProb, "step");
  pstRep->pcProblemType = (char *)dao_st_jstr(pstProb, "problem_type");
  pstRep->pcLevel = (char *)dao_st_jstr(pstProb, "level");
  pstRep->pcRootCauseKey = (char *)dao_st_jstr(pstProb, "root_cause_key");
  if (DM_TRUE == dao_st_jnum(pstProb, "confidence", &pstRep->dConfidence))
  {
    pstRep->bHasConfidence = DM_TRUE;
  }
  {
    const dao_json_st *pstAns = dao_json_obj_get(pstProb, "answers");
    if ((NULL != pstAns) && (DAO_JSON_OBJ == pstAns->eType))
    {
      pstRep->bHasAnswers = DM_TRUE;
      pstRep->stAns.pcVisible = (char *)dao_st_jstr(pstAns, "visible");
      pstRep->stAns.pcScope = (char *)dao_st_jstr(pstAns, "scope");
      pstRep->stAns.pcBottomLine = (char *)dao_st_jstr(pstAns, "bottom_line");
      pstRep->stAns.bCardItself = dao_st_jbool(pstAns, "card_itself", DM_TRUE);
    }
  }
  return;
}

static bool_t dao__review_problem_is_structured(dm_in const dao_json_st *pstProb,
                                                dm_in bool_t bSevere)
{
  const char *pcPh = NULL;
  const char *pcRe = NULL;
  const char *pcPt = NULL;
  const char *pcLv = NULL;
  const dao_json_st *pstAns = NULL;
  bool_t bHasLevel = DM_FALSE;

  if ((NULL == pstProb) || (DAO_JSON_OBJ != pstProb->eType))
  {
    return DM_FALSE;
  }
  pcPh = dao_st_jstr(pstProb, "phenomenon");
  pcRe = dao_st_jstr(pstProb, "reason");
  pcPt = dao_st_jstr(pstProb, "problem_type");
  if ((NULL == pcPh) || (0u == dao_utf8_trimmed_char_count(pcPh)))
  {
    return DM_FALSE;
  }
  if (((NULL == pcRe) || (0u == dao_utf8_trimmed_char_count(pcRe))) &&
      ((NULL == pcPt) || (0u == dao_utf8_trimmed_char_count(pcPt))))
  {
    return DM_FALSE;
  }
  if (DM_TRUE == bSevere)
  {
    bHasLevel = DM_TRUE;
  }
  pstAns = dao_json_obj_get(pstProb, "answers");
  if ((NULL != pstAns) && (DAO_JSON_OBJ == pstAns->eType))
  {
    bHasLevel = DM_TRUE;
  }
  pcLv = dao_st_jstr(pstProb, "level");
  if ((NULL != pcLv) && (DAO_PROB_NONE != dao_prob_level_parse(pcLv)))
  {
    bHasLevel = DM_TRUE;
  }
  return bHasLevel;
}

static void dao__normalize_problem_level_inplace(dm_io dao_json_st *pstProb)
{
  const char *pcLv = NULL;
  dao_prob_level_et eLv = DAO_PROB_NONE;

  if ((NULL == pstProb) || (DAO_JSON_OBJ != pstProb->eType))
  {
    return;
  }
  pcLv = dao_st_jstr(pstProb, "level");
  if ((NULL != pcLv) && ('\0' != pcLv[0]))
  {
    eLv = dao_prob_level_parse(pcLv);
    if (DAO_PROB_NONE != eLv)
    {
      dao_jset_str(pstProb, "level", dao_prob_level_zh(eLv));
    }
  }
  return;
}

static dao_err_code_et dao__collect_review_problems(dm_in const dao_call_ctx_st *pstC,
                                                    dm_in const dao_json_st *pstArgs,
                                                    dm_out dao_json_st **ppstNormArr,
                                                    dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstSingle = dao_json_obj_get(pstArgs, "problem");
  const dao_json_st *pstMulti = dao_json_obj_get(pstArgs, "problems");
  dao_json_st *pstArr = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  *ppstNormArr = NULL;
  eRc = dao__validate_review_problem(pstC, pstSingle, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL != pstMulti) && (DAO_JSON_NULL != pstMulti->eType))
  {
    if (DAO_JSON_ARR != pstMulti->eType)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "review problems must be a JSON array");
    }
    for (uIdx = 0u; uIdx < pstMulti->u.stArr.uLen; uIdx++)
    {
      eRc = dao__validate_review_problem(pstC, pstMulti->u.stArr.ppstItems[uIdx], pstErr);
      if (DAO_ERR_OK != eRc)
      {
        return eRc;
      }
    }
  }
  pstArr = dao_json_new_arr();
  if (NULL == pstArr)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory building review problems array");
  }
  if (NULL != pstSingle)
  {
    dao_json_st *pstCl = dao_st_jclone_opt(pstSingle);
    if ((NULL == pstCl) || (DAO_JSON_OBJ != pstCl->eType))
    {
      dao_json_free(pstCl);
      dao_json_free(pstArr);
      return dao_err_set(pstErr, DAO_ERR_IO, "out of memory cloning review problem");
    }
    dao__normalize_problem_level_inplace(pstCl);
    if ((DAO_RW_OOM_REVIEW_BUILD == dao_rework_test_get_oom_point()) ||
        (DAO_ERR_OK != dao_json_arr_push(pstArr, pstCl)))
    {
      dao_json_free(pstCl);
      dao_json_free(pstArr);
      return dao_err_set(pstErr, DAO_ERR_IO, "out of memory pushing review problem");
    }
  }
  if ((NULL != pstMulti) && (DAO_JSON_ARR == pstMulti->eType))
  {
    for (uIdx = 0u; uIdx < pstMulti->u.stArr.uLen; uIdx++)
    {
      const dao_json_st *pstIt = pstMulti->u.stArr.ppstItems[uIdx];
      if ((NULL != pstIt) && (DAO_JSON_OBJ == pstIt->eType))
      {
        dao_json_st *pstCl = dao_st_jclone_opt(pstIt);
        if ((NULL == pstCl) || (DAO_JSON_OBJ != pstCl->eType))
        {
          dao_json_free(pstCl);
          dao_json_free(pstArr);
          return dao_err_set(pstErr, DAO_ERR_IO, "out of memory cloning review problems item");
        }
        dao__normalize_problem_level_inplace(pstCl);
        if ((DAO_RW_OOM_REVIEW_BUILD == dao_rework_test_get_oom_point()) ||
            (DAO_ERR_OK != dao_json_arr_push(pstArr, pstCl)))
        {
          dao_json_free(pstCl);
          dao_json_free(pstArr);
          return dao_err_set(pstErr, DAO_ERR_IO, "out of memory pushing review problems item");
        }
      }
    }
  }
  *ppstNormArr = pstArr;
  return DAO_ERR_OK;
}

static bool_t dao__tol_is_delim(dm_in unsigned char ucC)
{
  if (ucC >= 0x80u)
  {
    return DM_TRUE;
  }
  return ((' ' == ucC) || ('\t' == ucC) || ('\r' == ucC) || ('\n' == ucC) || (',' == ucC) ||
          (';' == ucC) || ('(' == ucC) || (')' == ucC) || ('[' == ucC) || (']' == ucC) ||
          ('{' == ucC) || ('}' == ucC) || ('=' == ucC) || ('\'' == ucC) || ('"' == ucC) ||
          (':' == ucC))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__tol_is_id_token(dm_in const char *pcTok, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  if ((NULL == pcTok) || (uLen < 2u))
  {
    return DM_FALSE;
  }
  if (('T' != pcTok[0]) && ('R' != pcTok[0]))
  {
    return DM_FALSE;
  }
  if (!((('-' == pcTok[1]) || ((pcTok[1] >= '0') && (pcTok[1] <= '9')))))
  {
    return DM_FALSE;
  }
  for (uIdx = 1u; uIdx < uLen; uIdx++)
  {
    unsigned char ucC = (unsigned char)pcTok[uIdx];
    bool_t bOk = (((ucC >= 'A') && (ucC <= 'Z')) || ((ucC >= 'a') && (ucC <= 'z')) ||
                  ((ucC >= '0') && (ucC <= '9')) || ('-' == ucC) || ('_' == ucC) || ('.' == ucC))
                     ? DM_TRUE
                     : DM_FALSE;
    if (DM_FALSE == bOk)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static dao_err_code_et dao__tol_check_single_target_id(dm_in const char *pcTolRef,
                                                       dm_in const char *pcContent,
                                                       dm_in const char *pcTaskId,
                                                       dm_in const char *pcOrigRevId,
                                                       dm_out dao_error_st *pstErr)
{
  const char *pcP = pcContent;
  size_t uIdCount = 0u;
  char acOnlyId[256];

  acOnlyId[0] = '\0';
  if (NULL != pcP)
  {
    while ('\0' != *pcP)
    {
      const char *pcStart = NULL;
      size_t uLen = 0u;
      while (('\0' != *pcP) && (DM_TRUE == dao__tol_is_delim((unsigned char)*pcP)))
      {
        pcP++;
      }
      if ('\0' == *pcP)
      {
        break;
      }
      pcStart = pcP;
      while (('\0' != *pcP) && (DM_FALSE == dao__tol_is_delim((unsigned char)*pcP)))
      {
        pcP++;
      }
      uLen = (size_t)(pcP - pcStart);
      /* Strip optional trailing sentence dot */
      while ((uLen > 0u) && ('.' == pcStart[uLen - 1u]))
      {
        uLen--;
      }
      if (DM_TRUE == dao__tol_is_id_token(pcStart, uLen))
      {
        uIdCount++;
        if ((1u == uIdCount) && (uLen < sizeof(acOnlyId)))
        {
          memcpy(acOnlyId, pcStart, uLen);
          acOnlyId[uLen] = '\0';
        }
      }
    }
  }
  if (1u != uIdCount)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "TOLERANCE_REF_AMBIGUOUS_TARGET: settled '%s' must bind exactly 1 target "
                       "task/review ID (found %zu)",
                       pcTolRef, uIdCount);
  }
  if (((NULL != pcTaskId) && (0 == strcmp(acOnlyId, pcTaskId))) ||
      ((NULL != pcOrigRevId) && (0 == strcmp(acOnlyId, pcOrigRevId))))
  {
    return DAO_ERR_OK;
  }
  return dao_err_set(pstErr, DAO_ERR_GATE,
                     "TOLERANCE_REF_AMBIGUOUS_TARGET: settled '%s' target '%s' does not match "
                     "task '%s' or review '%s'",
                     pcTolRef, acOnlyId, (NULL != pcTaskId) ? pcTaskId : "",
                     (NULL != pcOrigRevId) ? pcOrigRevId : "");
}

static const dao_review_st *dao__find_latest_task_review(dm_in const dao_state_st *pstState,
                                                         dm_in const char *pcTaskId)
{
  const dao_review_st *pstBest = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstState) || (NULL == pcTaskId))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstState->pstReviews[uIdx];
    if ((NULL != pstR->pcTask) && (0 == strcmp(pstR->pcTask, pcTaskId)))
    {
      if ((NULL == pstBest) || (pstR->u64ReviewSeq >= pstBest->u64ReviewSeq))
      {
        pstBest = pstR;
      }
    }
  }
  return pstBest;
}

dao_err_code_et dao_eng_review(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_review_trace_task(pstC, pstArgs, pstErr);
  const char *pcVerdict = dao_arg_opt_str(pstArgs, "verdict");
  const char *pcTolRef = dao_arg_opt_str(pstArgs, "tolerance_ref");
  bool_t bValidTolRef = DM_FALSE;
  const char *pcTolOrigRev = NULL;
  bool_t bPass = DM_FALSE;
  bool_t bSevere = dao_arg_bool(pstArgs, "severe");
  bool_t bPriorP0Closed = dao_arg_bool(pstArgs, "prior_p0_closed");
  bool_t bFpChanged = DM_FALSE;
  double dRating = 0.0;
  bool_t bHasRating = dao_arg_f64(pstArgs, "rating", &dRating);
  double dTime = 0.0;
  bool_t bHasTime = DM_FALSE;
  const char *pcTime = dao_arg_opt_str(pstArgs, "time");
  const char *pcNote = dao_arg_opt_str(pstArgs, "note");
  dao_json_st *pstNormProbs = NULL;
  size_t uProbCnt = 0u;
  dao_sb_st stRevId;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_sv_st stHookNotices;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sv_init(&stHookNotices);

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  if (DM_FALSE == pstT->bHasFinish)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "task %s is not finished yet", pstT->pcId);
  }
  if (NULL != pcVerdict)
  {
    if ((0 == strcmp(pcVerdict, "\xe9\x80\x9a\xe8\xbf\x87")) ||
        (0 == strcmp(pcVerdict, "\xe8\x82\xaf\xe5\xae\x9a")) ||
        (0 == strcmp(pcVerdict, "\xe5\xa5\xbd\xe7\x94\xa8")) ||
        (0 == dao_strcasecmp(pcVerdict, "pass")))
    {
      bPass = DM_TRUE;
    }
    else if ((0 == strcmp(pcVerdict, "\xe9\x80\x80\xe5\x9b\x9e")) ||
             (0 == strcmp(pcVerdict, "\xe9\x97\xae\xe9\xa2\x98")) ||
             (0 == strcmp(pcVerdict, "\xe8\xa6\x81\xe8\xa1\xa5")) ||
             (0 == strcmp(pcVerdict, "\xe4\xb8\x8d\xe8\x83\xbd\xe7\x94\xa8")) ||
             (0 == dao_strcasecmp(pcVerdict, "fail")))
    {
      bPass = DM_FALSE;
    }
    else
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown verdict: %s", pcVerdict);
    }
  }
  else if (DM_TRUE == dao_arg_has(pstArgs, "pass"))
  {
    bPass = dao_arg_bool(pstArgs, "pass");
  }
  else
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing verdict (or pass alias)");
  }
  /* DAO-136: prior_p0_closed=true 仅允许独立质检在退回评价时签发，严禁开发/总监自证或通过态误传 */
  if (DM_TRUE == bPriorP0Closed)
  {
    if (DM_TRUE == bPass)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "prior_p0_closed=true is only valid on failed reviews (verdict=退回)");
    }
    if (DAO_ROLE_QC != pstC->pstActor->eRole)
    {
      return dao_err_set(
          pstErr, DAO_ERR_PERMISSION,
          "PRIOR_P0_CLOSED_QC_ONLY: only independent QA (role=质检) may attest "
          "prior_p0_closed=true");
    }
  }
  /* DAO-127: tolerance_ref 显式容忍 6 护栏（前置 owner 检查 -> 全链未重置 P0 硬拦 -> S-* 防伪/R4老板门禁/单ID精确绑定 -> A-5 精准放行） */
  if ((NULL != pcTolRef) && ('\0' != pcTolRef[0]))
  {
    const dao_review_st *pstLatestR = NULL;
    const dao_settled_st *pstS = NULL;
    dao_rw_act_et eReqAct = DAO_RW_ACT_ALLOW;
    uint32 u32TolRounds = 0u;
    bool_t bHasUnresetP0 = DM_FALSE;
    dao_settled_tag_et eTag = DAO_TAG_NONE;
    size_t uTagCnt = 0u;

    if (DM_FALSE == bPass)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "tolerance_ref requires passing verdict");
    }
    if ((DAO_ROLE_DIRECTOR != pstC->pstActor->eRole) && (DAO_ROLE_USER != pstC->pstActor->eRole))
    {
      return dao_err_set(pstErr, DAO_ERR_PERMISSION,
                         "tolerance_ref requires director or user role");
    }
    if ((NULL != pstT->pcPost) && (NULL != pstC->pstActor->pcName) &&
        ('\0' != pstC->pstActor->pcName[0]) && (0 == strcmp(pstT->pcPost, pstC->pstActor->pcName)))
    {
      return dao_err_set(pstErr, DAO_ERR_PERMISSION,
                         "self-tolerance forbidden (A-5): %s cannot tolerate own task %s",
                         pstC->pstActor->pcName, pstT->pcId);
    }
    pstLatestR = dao__find_latest_task_review(pstC->pstState, pstT->pcId);
    if ((NULL == pstLatestR) || (DM_TRUE == pstLatestR->bPass))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "TOLERANCE_REF_INVALID: task %s has no unreset failed review to tolerate",
                         pstT->pcId);
    }
    dao_rework_eval_task_action(pstC, pstT, &eReqAct, &u32TolRounds, &bHasUnresetP0);
    (void)u32TolRounds;
    if (DM_TRUE == bHasUnresetP0)
    {
      return dao_err_set(
          pstErr, DAO_ERR_GATE,
          "P0_TOLERANCE_FORBIDDEN: unreset P0/严重 defect exists on active chain of %s; clean "
          "non-tolerated pass required",
          pstT->pcId);
    }
    pstS = dao_state_find_settled(pstC->pstState, pcTolRef);
    if (NULL == pstS)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "TOLERANCE_REF_INVALID: settled decision '%s' not found", pcTolRef);
    }
    if ((NULL != pstS->pcRevoked) && ('\0' != pstS->pcRevoked[0]))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "TOLERANCE_REF_INVALID: settled decision '%s' has been revoked", pcTolRef);
    }
    if ((NULL == pstS->pcScope) || (0 != strcmp(pstS->pcScope, "\xe6\x9c\xac\xe6\x9c\x9f")) ||
        (DM_FALSE == dao_settled_covers(pstS, pstT->pcEpisode)))
    {
      return dao_err_set(
          pstErr, DAO_ERR_GATE,
          "TOLERANCE_REF_INVALID: settled '%s' must have scope=本期 covering episode '%s'",
          pcTolRef, (NULL != pstT->pcEpisode) ? pstT->pcEpisode : "");
    }
    if (pstS->u64RecordedSeq <= pstLatestR->u64ReviewSeq)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "TOLERANCE_REF_STALE: settled '%s' predates latest failed review '%s'",
                         pcTolRef, pstLatestR->pcId);
    }
    if ((DM_FALSE == pstS->bHasActor) || ((DAO_ROLE_DIRECTOR != pstS->stActor.eRole) &&
                                          (DAO_ROLE_USER != pstS->stActor.eRole)))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "TOLERANCE_REF_FORBIDDEN: settled '%s' must be recorded by director/user",
                         pcTolRef);
    }
    dao_rework_parse_settled_tag(pstS->pcContent, &eTag, &uTagCnt);
    if ((1u != uTagCnt) || ((DAO_TAG_DIR_TOLERATE != eTag) && (DAO_TAG_BOSS_TOLERATE != eTag)))
    {
      return dao_err_set(
          pstErr, DAO_ERR_GATE,
          "TOLERANCE_REF_FORBIDDEN: settled '%s' must contain exactly one tolerance tag "
          "([tolerate_and_proceed] or [boss_tolerate_and_proceed])",
          pcTolRef);
    }
    if (DAO_RW_ACT_BOSS_ESCALATE == eReqAct)
    {
      if (DAO_TAG_DIR_TOLERATE == eTag)
      {
        return dao_err_set(pstErr, DAO_ERR_GATE,
                           "BOSS_ESCALATION_REQUIRED: director-only tolerance forbidden at R4+");
      }
      if (DM_FALSE == dao_rework_boss_auth_ok(pstS))
      {
        return dao_err_set(pstErr, DAO_ERR_GATE,
                           "BOSS_ESCALATION_REQUIRED: [boss_tolerate_and_proceed] requires user "
                           "role or substantive user quote");
      }
    }
    else if ((DAO_TAG_BOSS_TOLERATE == eTag) && (DM_FALSE == dao_rework_boss_auth_ok(pstS)))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "TOLERANCE_REF_FORBIDDEN: [boss_tolerate_and_proceed] requires user role "
                         "or substantive user quote");
    }
    eRc = dao__tol_check_single_target_id(pcTolRef, pstS->pcContent, pstT->pcId, pstLatestR->pcId,
                                          pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    bValidTolRef = DM_TRUE;
    pcTolOrigRev = pstLatestR->pcId;
  }
  eRc = dao__check_zero_self_review(pstC, pstT, bValidTolRef, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((DM_TRUE == bHasRating) && ((dRating < 1.0) || (dRating > 5.0)))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "rating must be 1..5");
  }
  if (NULL != pcTime)
  {
    if ((DM_FALSE == dao__parse_time_secs(pcTime, &dTime)) || (dTime < 0.0))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid time: %s", pcTime);
    }
    bHasTime = DM_TRUE;
  }
  eRc = dao__check_anti_downgrade(pstC, pstArgs, bPass, bSevere, &stHookNotices, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stHookNotices);
    return eRc;
  }
  eRc = dao__collect_review_problems(pstC, pstArgs, &pstNormProbs, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stHookNotices);
    return eRc;
  }
  uProbCnt = (NULL != pstNormProbs) ? pstNormProbs->u.stArr.uLen : 0u;
  if (DM_FALSE == bPass)
  {
    if (DM_TRUE == pstC->pstCfg->stGate.bRequireStructuredProblemOnFail)
    {
      bool_t bAllStruct = (uProbCnt > 0u) ? DM_TRUE : DM_FALSE;
      size_t uP = 0u;
      for (uP = 0u; uP < uProbCnt; uP++)
      {
        if (DM_FALSE ==
            dao__review_problem_is_structured(pstNormProbs->u.stArr.ppstItems[uP], bSevere))
        {
          bAllStruct = DM_FALSE;
          break;
        }
      }
      if (DM_FALSE == bAllStruct)
      {
        dao_json_free(pstNormProbs);
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "STRUCTURED_PROBLEM_REQUIRED: failed review requires 100%% of problem/problems[] "
            "items to include phenomenon, reason/problem_type, and explicit level (or answers)");
        dao_err_set_hint(
            pstErr,
            "problems='[{\"phenomenon\":\"...\",\"reason\":\"...\",\"level\":\"P1\","
            "\"card\":\"<card_id>|none\"}]' (card fault: <card_id>; pure impl/code bug: \"none\"; "
            "level: P0/严重 | P1/中 | P2/小, or answers:{visible,scope,bottom_line})");
        return DAO_ERR_GATE;
      }
    }
    else if ((0u == uProbCnt) && ((NULL == pcNote) || ('\0' == pcNote[0])))
    {
      dao_json_free(pstNormProbs);
      return dao_err_set(pstErr, DAO_ERR_GATE, "failed review requires problem.phenomenon or note");
    }
    if ((DM_TRUE == pstC->pstCfg->stGate.bBlockP2OnlyFail) && (DM_FALSE == bSevere) &&
        (uProbCnt > 0u))
    {
      bool_t bAllExp = DM_TRUE;
      dao_prob_level_et eMaxLv = DAO_PROB_SMALL;
      size_t uP = 0u;
      for (uP = 0u; uP < uProbCnt; uP++)
      {
        dao_problem_report_st stChk;
        bool_t bExp = DM_FALSE;
        dao_prob_level_et eOne = DAO_PROB_NONE;
        dao__review_problem_from_json(pstNormProbs->u.stArr.ppstItems[uP], pcNote, &stChk);
        eOne = dao_problem_effective_level(&stChk, DM_FALSE, pstC->pstCfg, &bExp);
        if (DM_FALSE == bExp)
        {
          bAllExp = DM_FALSE;
          break;
        }
        if (eOne > eMaxLv)
        {
          eMaxLv = eOne;
        }
      }
      if ((DM_TRUE == bAllExp) && (DAO_PROB_SMALL == eMaxLv))
      {
        dao_json_free(pstNormProbs);
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "P2_SHOULD_PASS_AND_LOG: P2-only defects must not block the pipeline with verdict=退回");
        dao_err_set_hint(pstErr,
                         "use verdict=通过 with problems[] to log P2 defects and let the task "
                         "proceed");
        return DAO_ERR_GATE;
      }
    }
  }
  (void)dao__review_check_fingerprints(pstC, pstT, dao_arg_opt_str(pstArgs, "output"), &bFpChanged,
                                       pstErr);
  dao_sb_init(&stRevId);
  (void)dao_cctx_new_id(pstC, "R", &stRevId);
  pstEv = dao_json_new_obj();
  if (NULL == pstEv)
  {
    dao_sv_free(&stHookNotices);
    dao_json_free(pstNormProbs);
    dao_sb_free(&stRevId);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory allocating review event");
  }
  {
    bool_t bEvOk = DM_TRUE;
    dao_json_st *pstV = NULL;

    pstV = dao_json_new_str((NULL != stRevId.pcData) ? stRevId.pcData : "");
    if ((NULL == pstV) || (DAO_ERR_OK != dao_json_obj_set(pstEv, "id", pstV)))
    {
      dao_json_free(pstV);
      bEvOk = DM_FALSE;
    }
    pstV = dao_json_new_str(dao__src_of_role(pstC->pstActor->eRole));
    if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
        (DAO_ERR_OK != dao_json_obj_set(pstEv, "src", pstV)))
    {
      dao_json_free(pstV);
      bEvOk = DM_FALSE;
    }
    pstV = dao_json_new_str((NULL != pstT->pcId) ? pstT->pcId : "");
    if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
        (DAO_ERR_OK != dao_json_obj_set(pstEv, "task", pstV)))
    {
      dao_json_free(pstV);
      bEvOk = DM_FALSE;
    }
    dao_jset_opt_str(pstEv, "output", dao_arg_opt_str(pstArgs, "output"));
    if (DM_TRUE == bHasTime)
    {
      dao_jset_num(pstEv, "time", dTime);
    }
    dao_jset_opt_str(pstEv, "episode", dao_arg_opt_str(pstArgs, "episode"));
    pstV = dao_json_new_bool(bPass);
    if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
        (DAO_ERR_OK != dao_json_obj_set(pstEv, "pass", pstV)))
    {
      dao_json_free(pstV);
      bEvOk = DM_FALSE;
    }
    if (DM_TRUE == bHasRating)
    {
      dao_jset_int(pstEv, "rating", (int64)dRating);
    }
    pstV = dao_json_new_bool(bSevere);
    if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
        (DAO_ERR_OK != dao_json_obj_set(pstEv, "severe", pstV)))
    {
      dao_json_free(pstV);
      bEvOk = DM_FALSE;
    }
    if (DM_TRUE == bPriorP0Closed)
    {
      pstV = dao_json_new_bool(DM_TRUE);
      if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
          (DAO_ERR_OK != dao_json_obj_set(pstEv, "prior_p0_closed", pstV)))
      {
        dao_json_free(pstV);
        bEvOk = DM_FALSE;
      }
    }
    pstV = dao_json_new_bool(bFpChanged);
    if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
        (DAO_ERR_OK != dao_json_obj_set(pstEv, "fingerprint_changed", pstV)))
    {
      dao_json_free(pstV);
      bEvOk = DM_FALSE;
    }
    pstV = dao_json_new_str((NULL != pcNote) ? pcNote : "");
    if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
        (DAO_ERR_OK != dao_json_obj_set(pstEv, "note", pstV)))
    {
      dao_json_free(pstV);
      bEvOk = DM_FALSE;
    }
    if (DM_TRUE == bValidTolRef)
    {
      pstV = dao_json_new_bool(DM_TRUE);
      if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
          (DAO_ERR_OK != dao_json_obj_set(pstEv, "tolerated", pstV)))
      {
        dao_json_free(pstV);
        bEvOk = DM_FALSE;
      }
      pstV = dao_json_new_str((NULL != pcTolRef) ? pcTolRef : "");
      if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
          (DAO_ERR_OK != dao_json_obj_set(pstEv, "tolerance_ref", pstV)))
      {
        dao_json_free(pstV);
        bEvOk = DM_FALSE;
      }
      pstV = dao_json_new_str((NULL != pcTolOrigRev) ? pcTolOrigRev : "");
      if ((DM_FALSE == bEvOk) || (NULL == pstV) ||
          (DAO_ERR_OK != dao_json_obj_set(pstEv, "tolerated_orig_review", pstV)))
      {
        dao_json_free(pstV);
        bEvOk = DM_FALSE;
      }
    }
    if (DM_FALSE == bEvOk)
    {
      dao_sv_free(&stHookNotices);
      dao_json_free(pstEv);
      dao_json_free(pstNormProbs);
      dao_sb_free(&stRevId);
      return dao_err_set(pstErr, DAO_ERR_IO, "out of memory populating review event");
    }
  }
  if (uProbCnt > 0u)
  {
    dao_json_st *pstFirst = dao_st_jclone_opt(pstNormProbs->u.stArr.ppstItems[0]);
    dao_json_st *pstAll = dao_st_jclone_opt(pstNormProbs);
    if ((NULL == pstFirst) || (DAO_JSON_OBJ != pstFirst->eType) || (NULL == pstAll) ||
        (DAO_JSON_ARR != pstAll->eType) || (pstAll->u.stArr.uLen != uProbCnt) ||
        (DAO_ERR_OK != dao_json_obj_set(pstEv, "problem", pstFirst)))
    {
      dao_json_free(pstFirst);
      dao_json_free(pstAll);
      dao_json_free(pstEv);
      dao_json_free(pstNormProbs);
      dao_sb_free(&stRevId);
      return dao_err_set(pstErr, DAO_ERR_IO, "out of memory attaching review problem");
    }
    if (DAO_ERR_OK != dao_json_obj_set(pstEv, "problems", pstAll))
    {
      dao_json_free(pstAll);
      dao_json_free(pstEv);
      dao_json_free(pstNormProbs);
      dao_sb_free(&stRevId);
      return dao_err_set(pstErr, DAO_ERR_IO, "out of memory attaching review problems");
    }
  }
  eRc = dao_cctx_emit(pstC, "reviewed", pstT->pcId, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stHookNotices);
    dao_json_free(pstNormProbs);
    dao_sb_free(&stRevId);
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "review", stRevId.pcData);
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_str(pstOut, "src", dao__src_of_role(pstC->pstActor->eRole));
  dao_jset_bool(pstOut, "pass", bPass);
  dao_jset_bool(pstOut, "fingerprint_changed", bFpChanged);
  if (DM_TRUE == bValidTolRef)
  {
    dao_jset_bool(pstOut, "tolerated", DM_TRUE);
    dao_jset_str(pstOut, "tolerance_ref", pcTolRef);
    dao_jset_str(pstOut, "tolerated_orig_review", (NULL != pcTolOrigRev) ? pcTolOrigRev : "");
  }
  if ((DM_TRUE == bPass) && (DM_TRUE == bHasRating) && (dRating < 5.0) && (0u == uProbCnt))
  {
    dao_jset_str(pstOut, "structured_problem_hint",
                 "rating < 5 without structured problem; consider passing "
                 "problems=[{phenomenon,reason,card}] for recurrence tracking");
  }
  if (DM_FALSE == bPass)
  {
    dao_json_st *pstFups = dao_json_new_arr();
    dao_problem_report_st stRep;
    dao_sb_st stSrcKey;
    dao__prob_fup_req_st stFup;
    const dao_json_st *pstFirstProb = (uProbCnt > 0u) ? pstNormProbs->u.stArr.ppstItems[0] : NULL;
    size_t uP = 0u;

    dao__review_problem_from_json(pstFirstProb, pcNote, &stRep);
    dao_sb_init(&stSrcKey);
    (void)dao_sb_appendf(&stSrcKey, "review:%s", stRevId.pcData);
    memset(&stFup, 0, sizeof(stFup));
    stFup.pstTask = pstT;
    stFup.pstRep = &stRep;
    stFup.pcSource = stSrcKey.pcData;
    stFup.pcSrc = dao__src_of_role(pstC->pstActor->eRole);
    stFup.bSevere = bSevere;
    dao__emit_problem_followups(pstC, &stFup, pstFups, pstErr);
    for (uP = 1u; uP < uProbCnt; uP++)
    {
      dao_problem_report_st stExtraRep;
      dao__review_problem_from_json(pstNormProbs->u.stArr.ppstItems[uP], pcNote, &stExtraRep);
      dao_sb_clear(&stSrcKey);
      (void)dao_sb_appendf(&stSrcKey, "review:%s#%zu", stRevId.pcData, uP + 1u);
      stFup.pstRep = &stExtraRep;
      stFup.pcSource = stSrcKey.pcData;
      dao__emit_problem_followups(pstC, &stFup, pstFups, pstErr);
    }
    dao_sb_free(&stSrcKey);
    (void)dao_json_obj_set(pstOut, "follow_ups", pstFups);
    {
      bool_t bMissingCard = (0u == uProbCnt) ? DM_TRUE : DM_FALSE;
      for (uP = 0u; (DM_FALSE == bMissingCard) && (uP < uProbCnt); uP++)
      {
        const char *pcProbCard = dao_st_jstr(pstNormProbs->u.stArr.ppstItems[uP], "card");
        if ((NULL == pcProbCard) || ('\0' == pcProbCard[0]))
        {
          bMissingCard = DM_TRUE;
        }
      }
      if (DM_TRUE == bMissingCard)
      {
        dao_jset_str(pstOut, "attribution_hint",
                     "pass problem.card=<card_id> (card fault) or card=none (pure impl bug) to "
                     "avoid unmatched attribution judgments");
      }
    }
    /* DAO-023 / DAO-088: 检查全部已规整 problems[0..N-1]，同卡 30 天内已有未闭环「没照卡做」再报 -> 强制标 reattribution_required */
    {
      bool_t bHasOffScript = (DAO_REASON_OFF_SCRIPT == dao_reason_parse(stRep.pcReason))
                                 ? DM_TRUE
                                 : DM_FALSE;
      for (uP = 1u; (DM_FALSE == bHasOffScript) && (uP < uProbCnt); uP++)
      {
        dao_problem_report_st stScanRep;
        dao__review_problem_from_json(pstNormProbs->u.stArr.ppstItems[uP], pcNote, &stScanRep);
        if (DAO_REASON_OFF_SCRIPT == dao_reason_parse(stScanRep.pcReason))
        {
          bHasOffScript = DM_TRUE;
        }
      }
      if (DM_TRUE == bHasOffScript)
      {
        dao_problem_list_st stProbs;
        dao_sv_st stChosen;
        int64 i64Cut = dao_cctx_now(pstC) - (30LL * 86400000LL);
        bool_t bRepeatOff = DM_FALSE;
        size_t uCheckCnt = (uProbCnt > 0u) ? uProbCnt : 1u;
        size_t uCIdx = 0u;

        dao_sv_init(&stChosen);
        (void)dao_state_task_chosen_cards(pstT, &stChosen);
        dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
        for (uCIdx = 0u; (DM_FALSE == bRepeatOff) && (uCIdx < uCheckCnt); uCIdx++)
        {
          dao_problem_report_st stChkRep;
          const char *pcTargetCard = NULL;
          size_t uHist = 0u;
          if (0u == uCIdx)
          {
            stChkRep = stRep;
          }
          else
          {
            dao__review_problem_from_json(pstNormProbs->u.stArr.ppstItems[uCIdx], pcNote,
                                          &stChkRep);
          }
          if (DAO_REASON_OFF_SCRIPT != dao_reason_parse(stChkRep.pcReason))
          {
            continue;
          }
          pcTargetCard = stChkRep.pcCard;
          if ((NULL != pcTargetCard) && (DM_TRUE == dao_attr_is_explicit_none(pcTargetCard)))
          {
            continue;
          }
          if (((NULL == pcTargetCard) || ('\0' == pcTargetCard[0])) && (stChosen.uLen > 0u))
          {
            pcTargetCard = stChosen.ppcItems[0];
          }
          for (uHist = 0u; (NULL != pcTargetCard) && (uHist < stProbs.uLen); uHist++)
          {
            size_t uO = 0u;
            if ((NULL == stProbs.pstItems[uHist].pcCard) ||
                (0 != strcmp(stProbs.pstItems[uHist].pcCard, pcTargetCard)) ||
                (DAO_REASON_OFF_SCRIPT != stProbs.pstItems[uHist].eReason) ||
                ((NULL != stProbs.pstItems[uHist].pcStatus) &&
                 (0 == strcmp(stProbs.pstItems[uHist].pcStatus,
                              "\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3"))))
            {
              continue;
            }
            for (uO = 0u; uO < stProbs.pstItems[uHist].uOccLen; uO++)
            {
              if (stProbs.pstItems[uHist].pstOccs[uO].i64At >= i64Cut)
              {
                bRepeatOff = DM_TRUE;
                break;
              }
            }
            if (DM_TRUE == bRepeatOff)
            {
              break;
            }
          }
        }
        if (DM_TRUE == bRepeatOff)
        {
          dao_jset_bool(pstOut, "reattribution_required", DM_TRUE);
          dao_jset_str(
              pstOut, "reattribution_hint",
              "\xe5\x90\x8c\xe5\x8d\xa1 30 \xe5\xa4\xa9\xe5\x86\x85\xe5\xb7\xb2\xe5\x8f\x8d\xe5\xa4"
              "\x8d\xe5\x87\xba\xe7\x8e\xb0\xe3\x80\x8c\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81"
              "\x9a\xe3\x80\x8d\xef\xbc\x8c\xe8\xaf\xb7\xe5\xa4\x8d\xe6\xa0\xb8\xe6\x98\xaf\xe5\x90"
              "\xa6\xe5\xba\x94\xe9\x87\x8d\xe6\x96\xb0\xe5\xbd\x92\xe5\x9b\xa0\xe4\xb8\xba\xe3\x80"
              "\x8c\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86/\xe8\xbf\x87\xe9\x87\x8d\xe3\x80"
              "\x8d\xe3\x80\x82");
        }
        dao_prob_list_free(&stProbs);
        dao_sv_free(&stChosen);
      }
    }
    /* DAO-097/127 关口 3：review pass=false (>= MEDIUM) 统一调 SSOT 计算严重度并吐出分级熔断/提醒信号 */
    {
      dao_prob_level_et eCurLv = DAO_PROB_MEDIUM;
      if (DM_TRUE == bSevere)
      {
        eCurLv = DAO_PROB_SEVERE;
      }
      else if (uProbCnt > 0u)
      {
        dao_prob_level_et eMaxLv = DAO_PROB_SMALL;
        for (uP = 0u; uP < uProbCnt; uP++)
        {
          dao_problem_report_st stLvRep;
          dao_prob_level_et eOne = DAO_PROB_NONE;
          dao__review_problem_from_json(pstNormProbs->u.stArr.ppstItems[uP], pcNote, &stLvRep);
          eOne = dao_problem_effective_level(&stLvRep, DM_FALSE, pstC->pstCfg, NULL);
          if ((0u == uP) || (eOne > eMaxLv))
          {
            eMaxLv = eOne;
          }
        }
        eCurLv = eMaxLv;
      }
      if (eCurLv >= DAO_PROB_MEDIUM)
      {
        dao_rework_attach_review_breaker(pstC, pstT, eCurLv, bSevere, bPriorP0Closed, pstNormProbs,
                                         pstOut);
      }
    }
  }
  dao_code_gates_append_notices(&stHookNotices, pstOut);
  dao_sv_free(&stHookNotices);
  dao_json_free(pstNormProbs);
  dao_sb_free(&stRevId);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_judgments(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                  dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcKind = dao_arg_opt_str(pstArgs, "kind");
  bool_t bAll = dao_arg_bool(pstArgs, "all");
  dao_json_st *pstOut = dao_json_new_obj();
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  (void)pstErr;
  for (uIdx = 0u; uIdx < pstC->pstState->uJudgsLen; uIdx++)
  {
    const dao_judgment_st *pstJ = &pstC->pstState->pstJudgs[uIdx];
    bool_t bIsOpen = (0u == pstJ->uResLen) ? DM_TRUE : DM_FALSE;
    if ((DM_FALSE == bAll) &&
        ((DM_FALSE == bIsOpen) || (DM_TRUE == dao_review_judg_moot(pstC->pstState, pstJ))))
    {
      continue;
    }
    if ((NULL != pcKind) && ((NULL == pstJ->pcKind) || (0 != strcmp(pstJ->pcKind, pcKind))))
    {
      continue;
    }
    (void)dao_json_arr_push(pstArr, dao_review_judgment_json(pstJ));
  }
  dao_jset_int(pstOut, "count", (int64)pstArr->u.stArr.uLen);
  (void)dao_json_obj_set(pstOut, "judgments", pstArr);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static dao_err_code_et dao__judge_trigger(dm_io dao_call_ctx_st *pstC, dm_in const char *pcId,
                                          dm_in const dao_json_st *pstArgs,
                                          dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcNote = dao_arg_opt_str(pstArgs, "note");
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (DAO_ROLE_QC == pstC->pstActor->eRole)
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION, "only director/user can close trigger");
  }
  if ((NULL == pcNote) || (dao_utf8_char_count(pcNote) < 2u))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "closing trigger requires note (>= 2 chars)");
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "key", pcId);
  dao_jset_str(pstEv, "note", pcNote);
  eRc = dao_cctx_emit(pstC, "trigger_closed", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "closed", pcId);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static bool_t dao__prob_is_close_status(dm_in const char *pcSt)
{
  return ((NULL != pcSt) &&
          ((0 == strcmp(pcSt, "\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3")) ||
           (0 == strcmp(pcSt, "\xe5\xb7\xb2\xe5\x85\xb3\xe9\x97\xad"))))
             ? DM_TRUE
             : DM_FALSE;
}

static size_t dao__trimmed_len(dm_in const char *pcStr)
{
  size_t uLen = 0u;

  if (NULL == pcStr)
  {
    return 0u;
  }
  while ((' ' == *pcStr) || ('\t' == *pcStr) || ('\r' == *pcStr) || ('\n' == *pcStr))
  {
    pcStr++;
  }
  uLen = strlen(pcStr);
  while ((uLen > 0u) && ((' ' == pcStr[uLen - 1u]) || ('\t' == pcStr[uLen - 1u]) ||
                         ('\r' == pcStr[uLen - 1u]) || ('\n' == pcStr[uLen - 1u])))
  {
    uLen--;
  }
  return uLen;
}

static dao_err_code_et dao__judge_problem(dm_io dao_call_ctx_st *pstC, dm_in const char *pcId,
                                          dm_in const dao_json_st *pstArgs,
                                          dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstAns = dao_json_obj_get(pstArgs, "answer");
  const char *pcNote = dao_arg_opt_str(pstArgs, "note");
  const char *pcStatus = NULL;
  const char *pcReason = NULL;
  dao_problem_list_st stProbs;
  bool_t bFound = DM_FALSE;
  size_t uIdx = 0u;
  dao_sb_st stJid;
  dao_json_st *pstSubj = NULL;
  dao_json_st *pstOpenEv = NULL;
  dao_json_st *pstJudgEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((DAO_ROLE_DIRECTOR != pstC->pstActor->eRole) && (DAO_ROLE_USER != pstC->pstActor->eRole))
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION, "only director/user can judge problem status");
  }
  dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
  for (uIdx = 0u; uIdx < stProbs.uLen; uIdx++)
  {
    if ((NULL != stProbs.pstItems[uIdx].pcId) && (0 == strcmp(stProbs.pstItems[uIdx].pcId, pcId)))
    {
      bFound = DM_TRUE;
      break;
    }
  }
  dao_prob_list_free(&stProbs);
  if (DM_FALSE == bFound)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "problem not found: %s", pcId);
  }
  if ((NULL == pstAns) || (DAO_JSON_OBJ != pstAns->eType))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "answer must be a JSON object with status");
  }
  pcStatus = dao_st_jstr(pstAns, "status");
  if ((NULL == pcStatus) || (0u == dao__trimmed_len(pcStatus)))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "answer.status is required for problem %s", pcId);
  }
  if (DM_TRUE == dao__prob_is_close_status(pcStatus))
  {
    const char *pcCommit = dao_st_jstr(pstAns, "fix_commit");
    if (NULL == pcCommit)
    {
      pcCommit = dao_st_jstr(pstAns, "commit");
    }
    if ((NULL == pcCommit) || (dao__trimmed_len(pcCommit) < 4u))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "closing problem %s (%s) requires answer.fix_commit (>= 4 chars)", pcId,
                         pcStatus);
    }
    if ((NULL == pcNote) || (dao_utf8_char_count(pcNote) < 2u))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "closing problem %s requires note (>= 2 chars)",
                         pcId);
    }
  }
  pcReason = dao_st_jstr(pstAns, "reason");
  if ((NULL != pcReason) && ('\0' != pcReason[0]) && (DAO_REASON_NONE == dao_reason_parse(pcReason)))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid re-attribution reason: %s", pcReason);
  }

  dao_sb_init(&stJid);
  (void)dao_cctx_new_id(pstC, "J-prob", &stJid);
  pstSubj = dao_json_new_obj();
  dao_jset_str(pstSubj, "problem", pcId);
  pstOpenEv = dao_json_new_obj();
  dao_jset_str(pstOpenEv, "id", stJid.pcData);
  dao_jset_str(pstOpenEv, "kind", "\xe9\x97\xae\xe9\xa2\x98\xe7\x8a\xb6\xe6\x80\x81");
  (void)dao_json_obj_set(pstOpenEv, "subject", pstSubj);
  dao_jset_num(pstOpenEv, "confidence", 1.0);
  dao_jset_str(pstOpenEv, "note", (NULL != pcNote) ? pcNote : "");
  eRc = dao_cctx_emit(pstC, "judgment_opened", NULL, pstOpenEv, pstErr);
  dao_json_free(pstOpenEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stJid);
    return eRc;
  }

  pstJudgEv = dao_json_new_obj();
  dao_jset_str(pstJudgEv, "judgment", stJid.pcData);
  (void)dao_json_obj_set(pstJudgEv, "answer", dao_st_jclone_opt(pstAns));
  dao_jset_str(pstJudgEv, "note", (NULL != pcNote) ? pcNote : "");
  dao_jset_bool(pstJudgEv, "override", DM_FALSE);
  eRc = dao_cctx_emit(pstC, "judged", NULL, pstJudgEv, pstErr);
  dao_json_free(pstJudgEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stJid);
    return eRc;
  }

  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "problem", pcId);
  dao_jset_str(pstOut, "judgment", stJid.pcData);
  dao_jset_str(pstOut, "status", pcStatus);
  (void)dao_json_obj_set(pstOut, "answer", dao_st_jclone_opt(pstAns));
  dao_sb_free(&stJid);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_review_try_void_approved_draft(dm_io dao_call_ctx_st *pstC,
                                                   dm_in const dao_draft_st *pstD,
                                                   dm_in const char *pcNote,
                                                   dm_out dao_json_st **ppstOut,
                                                   dm_out dao_error_st *pstErr)
{
  const dao_card_st *pstCard =
      (NULL != pstD->pcCard) ? dao_lib_get(pstC->pstLib, pstD->pcCard) : NULL;
  bool_t bStale = ((DM_TRUE == pstD->bHasBaseVer) &&
                   ((NULL == pstCard) || (pstCard->u32Version != pstD->u32BaseVer)))
                      ? DM_TRUE
                      : DM_FALSE;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((DM_FALSE == bStale) && (DAO_ROLE_USER != pstC->pstActor->eRole))
  {
    return DAO_ERR_NOT_FOUND;
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "draft", pstD->pcId);
  dao_jset_str(pstEv, "reason", (NULL != pcNote) ? pcNote : "");
  eRc = dao_cctx_emit(pstC, "draft_voided", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "draft", pstD->pcId);
  dao_jset_str(pstOut, "decision", "\xe9\xa9\xb3\xe5\x9b\x9e");
  dao_jset_str(pstOut, "status", "\xe5\xb7\xb2\xe4\xbd\x9c\xe5\xba\x9f");
  dao_jset_bool(pstOut, "voided", DM_TRUE);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static bool_t dao__is_director_only_judg(dm_in const char *pcKind)
{
  if (NULL == pcKind)
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(pcKind, "\xe5\xbd\x92\xe5\x9b\xa0")) ||
          (0 == strcmp(pcKind, "\xe7\xbc\xba\xe5\x8d\xa1\xe7\xad\x89\xe7\xba\xa7")) ||
          (0 == strcmp(pcKind, "\xe6\x89\xa9\xe5\xa4\xa7\xe6\x97\xa2\xe5\xae\x9a\xe4\xba\x8b"
                               "\xe9\xa1\xb9")))
             ? DM_TRUE
             : DM_FALSE;
}

static void dao__void_misused_nocard_draft(dm_io dao_call_ctx_st *pstC,
                                           dm_in const dao_judgment_st *pstJ,
                                           dm_io dao_json_st *pstOut, dm_out dao_error_st *pstErr)
{
  size_t uIdx = 0u;
  const char *pcLayer = dao_st_jstr(pstJ->pstSubject, "layer");

  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    const dao_draft_st *pstD = &pstC->pstState->pstDrafts[uIdx];
    const char *pcJref = NULL;
    bool_t bMatch = DM_FALSE;

    if ((DM_TRUE == pstD->bWritten) || (NULL != pstD->pcVoided))
    {
      continue;
    }
    pcJref = dao_kv_get(&pstD->stFields, "nocard_judgment");
    if ((NULL != pcJref) && (0 == strcmp(pcJref, pstJ->pcId)))
    {
      bMatch = DM_TRUE;
    }
    else if ((NULL != pstD->pcFromTask) && (NULL != pstJ->pcTask) &&
             (0 == strcmp(pstD->pcFromTask, pstJ->pcTask)) && (NULL != pcLayer) &&
             (NULL != pstD->pcLayer) && (0 == strcmp(pstD->pcLayer, pcLayer)))
    {
      bMatch = DM_TRUE;
    }
    if (DM_TRUE == bMatch)
    {
      dao_draft_status_st stSt;
      dao_json_st *pstEv = dao_json_new_obj();
      dao_evolve_draft_status(pstC, pstD, &stSt);
      dao_jset_str(pstEv, "draft", pstD->pcId);
      dao_jset_str(pstEv, "reason",
                   "\xe5\x88\xa4\xe5\xae\x9a\xe6\x9c\x89\xe5\x8d\xa1\xe4\xb8\x8d\xe7\x94\xa8"
                   "\xef\xbc\x8c\xe5\x80\x99\xe9\x80\x89\xe8\x8d\x89\xe7\xa8\xbf\xe8\x87\xaa"
                   "\xe5\x8a\xa8\xe4\xbd\x9c\xe5\xba\x9f");
      dao_jset_str(pstEv, "was", dao_draft_status_zh(stSt.eKind));
      if (DAO_ERR_OK == dao_cctx_emit(pstC, "draft_voided", NULL, pstEv, pstErr))
      {
        dao_jset_str(pstOut, "voided_draft", pstD->pcId);
      }
      dao_json_free(pstEv);
      break;
    }
  }
  return;
}

static dao_err_code_et dao__judge_batch(dm_io dao_call_ctx_st *pstC,
                                        dm_in const dao_json_st *pstArgs,
                                        dm_in const char *pcBatchFilter,
                                        dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstAnsArg = dao_json_obj_get(pstArgs, "answer");
  const dao_json_st *pstDryArg = dao_json_obj_get(pstArgs, "dry_run");
  const dao_json_st *pstLimArg = dao_json_obj_get(pstArgs, "limit");
  const char *pcVerdict = dao_arg_opt_str(pstArgs, "verdict");
  const char *pcNote = dao_arg_opt_str(pstArgs, "note");
  bool_t bDryRun = DM_TRUE;
  size_t uLimit = 0u;
  dao_json_st *pstResolvedAns = NULL;
  dao_sv_st stSamples;
  size_t uMatched = 0u;
  size_t uClosed = 0u;
  size_t uIdx = 0u;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((DAO_ROLE_DIRECTOR != pstC->pstActor->eRole) && (DAO_ROLE_USER != pstC->pstActor->eRole))
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION,
                       "only director or user can run dao_judge batch_filter");
  }
  if ((0 != dao_strcasecmp(pcBatchFilter, "unmatched_attr")) &&
      (0 != dao_strcasecmp(pcBatchFilter, "no_match")))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "unknown batch_filter '%s' (allowed: unmatched_attr|no_match)",
                       pcBatchFilter);
  }

  /* R-3: dry_run 默认 DM_TRUE，绝不调 dao_arg_bool 防缺省退化为 false 误落账 */
  if ((NULL != pstDryArg) && (DAO_JSON_NULL != pstDryArg->eType))
  {
    if (DAO_JSON_BOOL == pstDryArg->eType)
    {
      bDryRun = dao_st_jbool(pstArgs, "dry_run", DM_TRUE);
    }
    else if (DAO_JSON_STR == pstDryArg->eType)
    {
      const char *pcD = pstDryArg->u.pcStr;
      if ((0 == dao_strcasecmp(pcD, "false")) || (0 == strcmp(pcD, "0")) ||
          (0 == dao_strcasecmp(pcD, "no")) || (0 == strcmp(pcD, "\xe5\x90\xa6")))
      {
        bDryRun = DM_FALSE;
      }
      else if ((0 == dao_strcasecmp(pcD, "true")) || (0 == strcmp(pcD, "1")) ||
               (0 == dao_strcasecmp(pcD, "yes")) || (0 == strcmp(pcD, "\xe6\x98\xaf")))
      {
        bDryRun = DM_TRUE;
      }
      else
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "invalid dry_run value '%s' (allowed: true/false)", pcD);
      }
    }
    else
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "dry_run must be a boolean");
    }
  }

  if ((NULL != pstLimArg) && (DAO_JSON_NULL != pstLimArg->eType))
  {
    double dLim = 0.0;
    if ((DM_FALSE == dao_arg_f64(pstArgs, "limit", &dLim)) || (dLim < 1.0))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "limit must be a positive integer");
    }
    uLimit = (size_t)dLim;
  }

  if ((NULL != pcVerdict) && ('\0' != pcVerdict[0]))
  {
    if ((0 == dao_strcasecmp(pcVerdict, "none")) || (0 == dao_strcasecmp(pcVerdict, "impl_bug")) ||
        (0 == dao_strcasecmp(pcVerdict, "off_script")))
    {
      pstResolvedAns = dao_json_new_obj();
      dao_jset_str(pstResolvedAns, "reason", "\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a");
      (void)dao_json_obj_set(pstResolvedAns, "card", dao_json_new_null());
    }
    else
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "unknown batch verdict '%s' (allowed: none|impl_bug|off_script)",
                         pcVerdict);
    }
  }
  else if ((NULL != pstAnsArg) && (DAO_JSON_OBJ == pstAnsArg->eType))
  {
    pstResolvedAns = dao_st_jclone_opt(pstAnsArg);
  }
  else if (DM_FALSE == bDryRun)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "batch_filter with dry_run=false requires verdict=none|impl_bug|off_script "
                       "or answer object");
  }

  if ((DM_FALSE == bDryRun) &&
      ((NULL == pcNote) || (dao_utf8_trimmed_char_count(pcNote) < 4u)))
  {
    dao_json_free(pstResolvedAns);
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "batch judge with dry_run=false requires note (>= 4 chars)");
  }

  dao_sv_init(&stSamples);
  for (uIdx = 0u; uIdx < pstC->pstState->uJudgsLen; uIdx++)
  {
    const dao_judgment_st *pstJ = &pstC->pstState->pstJudgs[uIdx];
    if ((pstJ->uResLen > 0u) || (DM_TRUE == dao_review_judg_moot(pstC->pstState, pstJ)))
    {
      continue;
    }
    if ((NULL == pstJ->pcKind) || (0 != strcmp(pstJ->pcKind, "\xe5\xbd\x92\xe5\x9b\xa0")))
    {
      continue;
    }
    if ((NULL == pstJ->pcNote) ||
        (NULL == strstr(pstJ->pcNote, "matched no chain sentence above attr_match")))
    {
      continue;
    }
    uMatched++;
    if (stSamples.uLen < 5u)
    {
      (void)dao_sv_push(&stSamples, pstJ->pcId);
    }
    if ((DM_FALSE == bDryRun) && ((0u == uLimit) || (uClosed < uLimit)))
    {
      dao_json_st *pstEv = dao_json_new_obj();
      dao_jset_str(pstEv, "judgment", pstJ->pcId);
      (void)dao_json_obj_set(pstEv, "answer", dao_st_jclone_opt(pstResolvedAns));
      dao_jset_str(pstEv, "note", pcNote);
      dao_jset_bool(pstEv, "override", DM_FALSE);
      dao_jset_str(pstEv, "batch_filter", pcBatchFilter);
      eRc = dao_cctx_emit(pstC, "judged", pstJ->pcTask, pstEv, pstErr);
      dao_json_free(pstEv);
      if (DAO_ERR_OK != eRc)
      {
        dao_sv_free(&stSamples);
        dao_json_free(pstResolvedAns);
        return eRc;
      }
      uClosed++;
    }
  }

  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "batch_filter", pcBatchFilter);
  dao_jset_bool(pstOut, "dry_run", bDryRun);
  dao_jset_int(pstOut, "matched_count", (int64)uMatched);
  dao_jset_int(pstOut, "closed_count", (int64)uClosed);
  dao_jset_sv(pstOut, "sample_ids", &stSamples);
  if ((NULL != pcVerdict) && ('\0' != pcVerdict[0]))
  {
    dao_jset_str(pstOut, "verdict", pcVerdict);
  }
  dao_sv_free(&stSamples);
  dao_json_free(pstResolvedAns);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_judge(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcBatchFilter = dao_arg_opt_str(pstArgs, "batch_filter");
  const char *pcJudgOpt = dao_arg_opt_str(pstArgs, "judgment");
  const char *pcId = NULL;
  const dao_json_st *pstAns = dao_json_obj_get(pstArgs, "answer");
  const char *pcNote = dao_arg_opt_str(pstArgs, "note");
  const dao_judgment_st *pstJ = NULL;
  const dao_gap_st *pstG = NULL;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  bool_t bOverride = DM_FALSE;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL != pcBatchFilter) && ('\0' != pcBatchFilter[0]))
  {
    if ((NULL != pcJudgOpt) && ('\0' != pcJudgOpt[0]))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "batch_filter and judgment are mutually exclusive");
    }
    return dao__judge_batch(pstC, pstArgs, pcBatchFilter, ppstOut, pstErr);
  }

  eRc = dao_arg_req_str(pstArgs, "judgment", "judgment id", &pcId, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == strncmp(pcId, "trg:", 4u))
  {
    return dao__judge_trigger(pstC, pcId, pstArgs, ppstOut, pstErr);
  }
  if (0 == strncmp(pcId, "P-", 2u))
  {
    return dao__judge_problem(pstC, pcId, pstArgs, ppstOut, pstErr);
  }
  pstG = dao_state_find_gap(pstC->pstState, pcId);
  if (NULL != pstG)
  {
    dao_sb_st stHow;
    dao_sb_st stLbl;
    if ((DAO_ROLE_DIRECTOR != pstC->pstActor->eRole) && (DAO_ROLE_USER != pstC->pstActor->eRole))
    {
      return dao_err_set(pstErr, DAO_ERR_PERMISSION, "only director/user can close gap");
    }
    if (NULL != pstG->pcResolved)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "gap %s already resolved (%s); refusing to overwrite", pcId,
                         pstG->pcResolved);
    }
    if ((NULL != pstG->pcSourceChat) && ('\0' != pstG->pcSourceChat[0]))
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "gap %s carries source_chat=%s and cannot be closed via dao_judge (bypasses U4b gate); "
          "use dao resolve-gap --gap %s --resolution <\xe5\xb7\xb2\xe8\x90\xbd\xe5\x9c\xb0|"
          "\xe5\xb7\xb2\xe5\x90\x88\xe5\xb9\xb6|\xe4\xb8\x8d\xe9\x87\x87\xe7\xba\xb3|"
          "\xe9\x87\x8d\xe5\xa4\x8d> --reason <\xe8\xaf\xb4\xe6\x98\x8e> "
          "[--u4b PASS|SKIP_CLOSED|SKIP_USER --u4b-note <\xe5\x9b\x9e\xe5\xae\xa1\xe8\xaf\xb4\xe6\x98\x8e>]",
          pcId, pstG->pcSourceChat, pcId);
      dao_err_set_hint(pstErr,
                       "dao resolve-gap --gap <G...> --resolution ... --reason ... "
                       "--u4b PASS|SKIP_CLOSED|SKIP_USER --u4b-note '...'");
      return DAO_ERR_GATE;
    }
    if ((NULL == pcNote) || (dao_utf8_trimmed_char_count(pcNote) < 2u))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "closing gap requires note");
    }
    dao_sb_init(&stHow);
    dao_sb_init(&stLbl);
    (void)dao_actor_label(pstC->pstActor, &stLbl);
    (void)dao_sb_appendf(&stHow, "%s: %s", stLbl.pcData, pcNote);
    pstEv = dao_json_new_obj();
    dao_jset_str(pstEv, "gap", pcId);
    dao_jset_str(pstEv, "how", stHow.pcData);
    eRc = dao_cctx_emit(pstC, "gap_resolved", pstG->pcTask, pstEv, pstErr);
    dao_json_free(pstEv);
    dao_sb_free(&stHow);
    dao_sb_free(&stLbl);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    pstOut = dao_json_new_obj();
    dao_jset_str(pstOut, "gap", pcId);
    dao_jset_bool(pstOut, "closed", DM_TRUE);
    *ppstOut = pstOut;
    return DAO_ERR_OK;
  }
  pstJ = dao_state_find_judgment(pstC->pstState, pcId);
  if (NULL == pstJ)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "judgment not found: %s", pcId);
  }
  if ((DM_TRUE == dao__is_director_only_judg(pstJ->pcKind)) &&
      (DAO_ROLE_DIRECTOR != pstC->pstActor->eRole) && (DAO_ROLE_USER != pstC->pstActor->eRole))
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION,
                       "only director or user can decide %s judgment (qc forbidden)", pstJ->pcKind);
  }
  if ((NULL != pstJ->pcNotBy) && (NULL != pstC->pstActor->pcName) &&
      (0 == strcmp(pstJ->pcNotBy, pstC->pstActor->pcName)) &&
      (DAO_ROLE_USER != pstC->pstActor->eRole))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "judgment %s cannot be decided by %s", pcId,
                       pstC->pstActor->pcName);
  }
  if ((pstJ->uResLen > 0u) && (DAO_ROLE_USER != pstC->pstActor->eRole))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "judgment %s already decided; only user can override",
                       pcId);
  }
  if ((NULL == pstAns) || (DAO_JSON_OBJ != pstAns->eType))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "answer must be a JSON object");
  }
  bOverride = (pstJ->uResLen > 0u) ? DM_TRUE : DM_FALSE;
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "judgment", pcId);
  (void)dao_json_obj_set(pstEv, "answer", dao_st_jclone_opt(pstAns));
  dao_jset_str(pstEv, "note", (NULL != pcNote) ? pcNote : "");
  dao_jset_bool(pstEv, "override", bOverride);
  eRc = dao_cctx_emit(pstC, "judged", pstJ->pcTask, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "judgment", pcId);
  dao_jset_str(pstOut, "kind", pstJ->pcKind);
  (void)dao_json_obj_set(pstOut, "answer", dao_st_jclone_opt(pstAns));
  dao_jset_bool(pstOut, "override", bOverride);
  if ((NULL != pstJ->pcKind) &&
      (0 == strcmp(pstJ->pcKind, "\xe6\x9c\x89\xe5\x8d\xa1\xe4\xb8\x8d\xe7\x94\xa8")) &&
      (DM_TRUE == dao_st_jbool(pstAns, "misused", DM_FALSE)))
  {
    dao__void_misused_nocard_draft(pstC, pstJ, pstOut, pstErr);
  }
  if ((NULL != pstJ->pcKind) &&
      ((0 == strcmp(pstJ->pcKind, "\xe8\xb7\xb3\xe5\xb1\x82\xe5\x90\x8c\xe6\x84\x8f")) ||
       (0 == strcmp(pstJ->pcKind,
                    "\xe6\x97\xa0\xe5\x8d\xa1\xe6\x89\xa7\xe8\xa1\x8c\xe5\x90\x8c\xe6\x84\x8f"))) &&
      (DM_TRUE == dao_st_jbool(pstAns, "agree", DM_FALSE)) && (NULL != pstJ->pcTask))
  {
    const dao_task_st *pstT = dao_state_find_task(pstC->pstState, pstJ->pcTask);
    const char *pcL = dao_st_jstr(pstJ->pstSubject, "layer");
    dao_layer_et eSkipLayer = (NULL != pcL) ? dao_layer_parse(pcL) : DAO_LAYER_NONE;
    if ((NULL != pstT) && (DAO_LAYER_NONE == eSkipLayer) && (NULL != pstT->stPending.pcLayer))
    {
      eSkipLayer = dao_layer_parse(pstT->stPending.pcLayer);
    }
    if ((NULL != pstT) && (DAO_LAYER_NONE != eSkipLayer))
    {
      dao_sv_st stAutoSkip;
      dao_sv_init(&stAutoSkip);
      eRc = dao_sess_emit_auto_skips_after(pstC, pstT, eSkipLayer, &stAutoSkip, pstErr);
      if (DAO_ERR_OK != eRc)
      {
        dao_sv_free(&stAutoSkip);
        dao_json_free(pstOut);
        return eRc;
      }
      dao_jset_sv(pstOut, "auto_skipped", &stAutoSkip);
      dao_sv_free(&stAutoSkip);
    }
  }
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}
