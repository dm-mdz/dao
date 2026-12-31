/**
 ******************************************************************************
 * @file    dao_session_ops.c
 * @author  dao
 * @version 0.2.0
 * @brief   用卡会话动作工具：select/skip/back/reuse/nocard/report_gap/
 *          backfill/finish/abandon/wait 及 Bucket A-6/A-7 强门禁。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* strcmp / strlen / memset */

/* ==========================================================================
 * 内部辅助：上级链追溯、前提/清单/问题/证据/产出校验
 * ========================================================================== */

#define DAO__MAX_TOP_DOWN_BATCH 6u

typedef struct dao__anchor
{
  dao_layer_et eAfterLayer;
  dao_layer_et eParentLayer;
  const dao_sv_st *pstParents;
} dao__anchor_st;

typedef struct dao__gate_judg
{
  const char *pcKind;
  const char *pcNote;
  dao_layer_et eLayer;
  const char *pcTopCard;
  double dTopMatch;
  const char *pcReason;
} dao__gate_judg_st;

static bool_t dao__sv_contains(dm_in const dao_sv_st *pstSv, dm_in const char *pcVal)
{
  size_t uIdx = 0u;

  if ((NULL == pstSv) || (NULL == pcVal))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    if (0 == strcmp(pstSv->ppcItems[uIdx], pcVal))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

bool_t dao_sess_prev_selected_parents(dm_in const dao_task_st *pstT, dm_in dao_layer_et eLayer,
                                      dm_io dao_sv_st *pstOutParents,
                                      dm_out dao_layer_et *peOutLayer)
{
  static const dao_layer_et aeOrder[4] = {DAO_LAYER_DAO, DAO_LAYER_FA, DAO_LAYER_SHU, DAO_LAYER_QI};
  size_t uLim = 0u;
  size_t uL = 0u;

  *peOutLayer = DAO_LAYER_NONE;
  for (uL = 0u; uL < 4u; uL++)
  {
    if (aeOrder[uL] == eLayer)
    {
      uLim = uL;
      break;
    }
  }
  for (uL = uLim; uL > 0u; uL--)
  {
    dao_layer_et eCand = aeOrder[uL - 1u];
    size_t uS = 0u;
    for (uS = 0u; uS < pstT->uStepsLen; uS++)
    {
      const dao_step_st *pstS = &pstT->pstSteps[uS];
      if ((pstS->eLayer == eCand) && (DAO_STEP_SELECTED == pstS->eHow) && (NULL != pstS->pcCard) &&
          (DM_FALSE == dao__sv_contains(pstOutParents, pstS->pcCard)))
      {
        (void)dao_sv_push(pstOutParents, pstS->pcCard);
      }
    }
    if (pstOutParents->uLen > 0u)
    {
      *peOutLayer = eCand;
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

bool_t dao_sess_card_under_parents(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstCard,
                                   dm_in const dao_sv_st *pstParents, dm_in dao_layer_et ePrevLayer)
{
  size_t uIdx = 0u;

  if ((NULL == pstCard) || (NULL == pstParents) || (0u == pstParents->uLen))
  {
    return DM_TRUE;
  }
  if ((int)pstCard->eLayer == ((int)ePrevLayer + 1))
  {
    for (uIdx = 0u; uIdx < pstCard->stParents.uLen; uIdx++)
    {
      if (DM_TRUE == dao__sv_contains(pstParents, pstCard->stParents.ppcItems[uIdx]))
      {
        return DM_TRUE;
      }
    }
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstParents->uLen; uIdx++)
  {
    dao_sv_st stDesc;
    bool_t bHit = DM_FALSE;
    dao_sv_init(&stDesc);
    dao_session_descendants(pstLib, pstParents->ppcItems[uIdx], &stDesc);
    bHit = dao__sv_contains(&stDesc, pstCard->pcId);
    dao_sv_free(&stDesc);
    if (DM_TRUE == bHit)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static dao_err_code_et dao__check_parent_link(dm_in const dao_call_ctx_st *pstC,
                                              dm_in const dao_task_st *pstT,
                                              dm_in const dao_card_st *pstCard,
                                              dm_out dao_error_st *pstErr)
{
  dao_sv_st stParents;
  dao_layer_et ePrevLayer = DAO_LAYER_NONE;
  dao_sb_st stCardUps;
  dao_sb_st stSelUps;
  size_t uIdx = 0u;

  if ((DAO_FLOW_TOP_DOWN != pstT->eFlow) || (DAO_LAYER_SHI == pstCard->eLayer) ||
      (DAO_LAYER_DAO == pstCard->eLayer))
  {
    return DAO_ERR_OK;
  }
  dao_sv_init(&stParents);
  if (DM_FALSE == dao_sess_prev_selected_parents(pstT, pstCard->eLayer, &stParents, &ePrevLayer))
  {
    dao_sv_free(&stParents);
    return DAO_ERR_OK;
  }
  if (DM_TRUE == dao_sess_card_under_parents(pstC->pstLib, pstCard, &stParents, ePrevLayer))
  {
    dao_sv_free(&stParents);
    return DAO_ERR_OK;
  }
  dao_sb_init(&stCardUps);
  dao_sb_init(&stSelUps);
  for (uIdx = 0u; uIdx < pstCard->stParents.uLen; uIdx++)
  {
    if (uIdx > 0u)
    {
      (void)dao_sb_append(&stCardUps, ",");
    }
    (void)dao_sb_append(&stCardUps, pstCard->stParents.ppcItems[uIdx]);
  }
  for (uIdx = 0u; uIdx < stParents.uLen; uIdx++)
  {
    if (uIdx > 0u)
    {
      (void)dao_sb_append(&stSelUps, ",");
    }
    (void)dao_sb_append(&stSelUps, stParents.ppcItems[uIdx]);
  }
  (void)dao_err_set(pstErr, DAO_ERR_GATE,
                    "card %s (parents=[%s]) is not a child of selected %s card(s) [%s]; "
                    "use dao_back layer=%s to change upper card first",
                    pstCard->pcId, (stCardUps.uLen > 0u) ? stCardUps.pcData : "none",
                    dao_layer_zh(ePrevLayer), stSelUps.pcData, dao_layer_zh(ePrevLayer));
  dao_sb_free(&stCardUps);
  dao_sb_free(&stSelUps);
  dao_sv_free(&stParents);
  return DAO_ERR_GATE;
}

static bool_t dao__has_selectable_child(dm_in const dao_call_ctx_st *pstC,
                                        dm_in const dao_task_st *pstT, dm_in dao_layer_et eLayer,
                                        dm_in const dao__anchor_st *pstAnchor)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstC->pstLib->pstCards[uIdx];
    if ((pstCard->eLayer != eLayer) || (DM_FALSE == dao_card_selectable(pstCard)) ||
        (DM_FALSE == dao_sess_domain_ok(pstT, pstCard)))
    {
      continue;
    }
    if ((NULL == pstAnchor->pstParents) || (0u == pstAnchor->pstParents->uLen) ||
        (DM_TRUE == dao_sess_card_under_parents(pstC->pstLib, pstCard, pstAnchor->pstParents,
                                                pstAnchor->eParentLayer)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__layer_is_covered(dm_in const dao_task_st *pstT, dm_in dao_layer_et eLayer)
{
  size_t uS = 0u;

  for (uS = 0u; uS < pstT->uStepsLen; uS++)
  {
    if (pstT->pstSteps[uS].eLayer == eLayer)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static dao_err_code_et dao__emit_auto_skips(dm_io dao_call_ctx_st *pstC,
                                            dm_in const dao_task_st *pstT,
                                            dm_in const dao__anchor_st *pstAnchor,
                                            dm_io dao_sv_st *pstOutAuto,
                                            dm_out dao_error_st *pstErr)
{
  int iNext = (int)pstAnchor->eAfterLayer + 1;

  while (iNext <= (int)DAO_LAYER_QI)
  {
    dao_layer_et eNext = (dao_layer_et)iNext;
    dao_json_st *pstEv = NULL;
    dao_err_code_et eRc = DAO_ERR_OK;

    if (DM_TRUE == dao__layer_is_covered(pstT, eNext))
    {
      iNext++;
      continue;
    }
    if (DM_TRUE == dao__has_selectable_child(pstC, pstT, eNext, pstAnchor))
    {
      break;
    }
    pstEv = dao_json_new_obj();
    dao_jset_str(pstEv, "layer", dao_layer_zh(eNext));
    dao_jset_str(pstEv, "how", "\xe8\xb7\xb3\xe8\xbf\x87");
    dao_jset_str(pstEv, "reason",
                 "\xe6\x97\xa0\xe4\xb8\x8b\xe6\x8c\x82\xe5\x8f\xaf\xe9\x80\x89\xe5\x8d\xa1"
                 "\xef\xbc\x8c\xe7\xa8\x8b\xe5\xba\x8f\xe8\x87\xaa\xe5\x8a\xa8\xe8\xb7\xb3\xe8\xbf"
                 "\x87");
    dao_jset_bool(pstEv, "auto", DM_TRUE);
    eRc = dao_cctx_emit(pstC, "skipped", pstT->pcId, pstEv, pstErr);
    dao_json_free(pstEv);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    (void)dao_sv_push(pstOutAuto, dao_layer_zh(eNext));
    iNext++;
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_sess_emit_auto_skips_after(dm_io dao_call_ctx_st *pstC,
                                               dm_in const dao_task_st *pstT,
                                               dm_in dao_layer_et eAfterLayer,
                                               dm_io dao_sv_st *pstOutAuto,
                                               dm_out dao_error_st *pstErr)
{
  dao_sv_st stPrev;
  dao_layer_et ePrevLayer = DAO_LAYER_NONE;
  dao__anchor_st stAnc;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pstT) || (DAO_FLOW_TOP_DOWN != pstT->eFlow) || (DAO_LAYER_NONE == eAfterLayer) ||
      (DAO_LAYER_SHI == eAfterLayer))
  {
    return DAO_ERR_OK;
  }
  dao_sv_init(&stPrev);
  (void)dao_sess_prev_selected_parents(pstT, eAfterLayer, &stPrev, &ePrevLayer);
  stAnc.eAfterLayer = eAfterLayer;
  stAnc.eParentLayer = ePrevLayer;
  stAnc.pstParents = (stPrev.uLen > 0u) ? &stPrev : NULL;
  eRc = dao__emit_auto_skips(pstC, pstT, &stAnc, pstOutAuto, pstErr);
  dao_sv_free(&stPrev);
  return eRc;
}

static dao_err_code_et dao__open_gate_judgment(dm_io dao_call_ctx_st *pstC,
                                               dm_in const dao_task_st *pstT,
                                               dm_in const dao__gate_judg_st *pstG,
                                               dm_io dao_sb_st *pstOutId,
                                               dm_out dao_error_st *pstErr)
{
  dao_json_st *pstSubj = dao_json_new_obj();
  dao_json_st *pstDef = dao_json_new_obj();
  dao_open_judg_req_st stJr;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_jset_str(pstSubj, "layer", dao_layer_zh(pstG->eLayer));
  dao_jset_str(pstSubj, "post", pstT->pcPost);
  dao_jset_opt_str(pstSubj, "top_card", pstG->pcTopCard);
  if (pstG->dTopMatch > 0.0)
  {
    dao_jset_num(pstSubj, "top_match", pstG->dTopMatch);
  }
  dao_jset_opt_str(pstSubj, "reason", pstG->pcReason);
  dao_jset_bool(pstDef, "agree", DM_FALSE);
  memset(&stJr, 0, sizeof(stJr));
  stJr.pcKind = pstG->pcKind;
  stJr.pcTask = pstT->pcId;
  stJr.pstSubject = pstSubj;
  stJr.pstDefault = pstDef;
  stJr.pcNote = pstG->pcNote;
  stJr.pcNotBy = pstT->pcPost;
  eRc = dao_review_open_judgment(pstC, &stJr, pstOutId, pstErr);
  dao_json_free(pstSubj);
  dao_json_free(pstDef);
  return eRc;
}

static void dao__collect_auto_parents(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstC,
                                      dm_in const dao_sv_st *pstVia, dm_io dao_sv_st *pstOutUps)
{
  const dao_card_st *pstCur = pstC;
  size_t uDepth = 0u;

  while ((NULL != pstCur) && (pstCur->stParents.uLen > 0u) && (uDepth < 8u))
  {
    const char *pcPick = pstCur->stParents.ppcItems[0];
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < pstCur->stParents.uLen; uIdx++)
    {
      if (DM_TRUE == dao__sv_contains(pstVia, pstCur->stParents.ppcItems[uIdx]))
      {
        pcPick = pstCur->stParents.ppcItems[uIdx];
        break;
      }
    }
    if (DM_TRUE == dao__sv_contains(pstOutUps, pcPick))
    {
      break;
    }
    (void)dao_sv_push(pstOutUps, pcPick);
    pstCur = dao_lib_get(pstLib, pcPick);
    uDepth++;
  }
  return;
}

static dao_err_code_et dao__check_preconds(dm_in const dao_task_st *pstT,
                                           dm_in const dao_card_st *pstCard,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_out dao_sv_st *pstOutPre, dm_out dao_error_st *pstErr)
{
  size_t uReal = 0u;
  size_t uIdx = 0u;

  dao_sv_init(pstOutPre);
  dao_arg_list(pstArgs, "preconditions", pstOutPre);
  for (uIdx = 0u; uIdx < pstCard->stPreconditions.uLen; uIdx++)
  {
    if (DM_FALSE == dao_card_is_placeholder(pstCard->stPreconditions.ppcItems[uIdx]))
    {
      uReal++;
    }
  }
  /* 固定模式（任务或卡片为固定）免逐条强制勾前提，保持低摩擦 */
  if ((DAO_TASK_FIXED == pstT->eKind) || (DAO_MODE_FIXED == pstCard->eMode))
  {
    return DAO_ERR_OK;
  }
  if ((uReal > 0u) && (0u == pstOutPre->uLen))
  {
    dao_sv_free(pstOutPre);
    return dao_err_set(pstErr, DAO_ERR_GATE, "card %s requires preconditions confirmation (%zu)",
                       pstCard->pcId, uReal);
  }
  return DAO_ERR_OK;
}

static const dao_json_st *dao__pick_args_at(dm_in const dao_json_st *pstArgs, dm_in size_t uIdx)
{
  const dao_json_st *pstArr = dao_json_obj_get(pstArgs, "cards");

  if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (uIdx < pstArr->u.stArr.uLen) &&
      (NULL != pstArr->u.stArr.ppstItems[uIdx]) &&
      (DAO_JSON_OBJ == pstArr->u.stArr.ppstItems[uIdx]->eType))
  {
    return pstArr->u.stArr.ppstItems[uIdx];
  }
  return pstArgs;
}

static const char *dao__pick_opt_str(dm_in const dao_json_st *pstPick,
                                     dm_in const dao_json_st *pstTop, dm_in const char *pcKey)
{
  const char *pcVal = dao_arg_opt_str(pstPick, pcKey);

  if ((NULL == pcVal) && (pstPick != pstTop))
  {
    pcVal = dao_arg_opt_str(pstTop, pcKey);
  }
  return pcVal;
}

static dao_layer_et dao__last_selected_layer(dm_in const dao_task_st *pstT)
{
  dao_layer_et eLast = DAO_LAYER_NONE;
  size_t uS = 0u;

  if (NULL == pstT)
  {
    return DAO_LAYER_NONE;
  }
  for (uS = 0u; uS < pstT->uStepsLen; uS++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uS];
    if ((DAO_STEP_SELECTED == pstS->eHow) && (pstS->eLayer <= DAO_LAYER_QI))
    {
      if ((DAO_LAYER_NONE == eLast) || ((int)pstS->eLayer > (int)eLast))
      {
        eLast = pstS->eLayer;
      }
    }
  }
  return eLast;
}

static size_t dao__layer_selected_count(dm_in const dao_task_st *pstT, dm_in dao_layer_et eLayer)
{
  size_t uCnt = 0u;
  size_t uS = 0u;

  for (uS = 0u; uS < pstT->uStepsLen; uS++)
  {
    if ((pstT->pstSteps[uS].eLayer == eLayer) && (DAO_STEP_SELECTED == pstT->pstSteps[uS].eHow))
    {
      uCnt++;
    }
  }
  return uCnt;
}

static bool_t dao__layer_has_card(dm_in const dao_task_st *pstT, dm_in dao_layer_et eLayer,
                                  dm_in const char *pcCardId)
{
  size_t uS = 0u;

  for (uS = 0u; uS < pstT->uStepsLen; uS++)
  {
    if ((pstT->pstSteps[uS].eLayer == eLayer) && (DAO_STEP_SELECTED == pstT->pstSteps[uS].eHow) &&
        (NULL != pstT->pstSteps[uS].pcCard) && (0 == strcmp(pstT->pstSteps[uS].pcCard, pcCardId)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__has_auto_skips_after(dm_in const dao_task_st *pstT, dm_in dao_layer_et eAfter)
{
  size_t uS = 0u;

  for (uS = 0u; uS < pstT->uStepsLen; uS++)
  {
    if ((DAO_STEP_SKIPPED == pstT->pstSteps[uS].eHow) && (DM_TRUE == pstT->pstSteps[uS].bAutoSkip) &&
        ((int)pstT->pstSteps[uS].eLayer > (int)eAfter))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__layer_is_covered_excl_cleared(dm_in const dao_task_st *pstT,
                                                 dm_in dao_layer_et eLayer,
                                                 dm_in bool_t bClearedAuto)
{
  size_t uS = 0u;

  for (uS = 0u; uS < pstT->uStepsLen; uS++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uS];
    if ((DM_TRUE == bClearedAuto) && (DAO_STEP_SKIPPED == pstS->eHow) && (DM_TRUE == pstS->bAutoSkip))
    {
      continue;
    }
    if (pstS->eLayer == eLayer)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static dao_err_code_et dao__emit_auto_skips_opt(dm_io dao_call_ctx_st *pstC,
                                                dm_in const dao_task_st *pstT,
                                                dm_in const dao__anchor_st *pstAnchor,
                                                dm_in bool_t bClearedAuto,
                                                dm_io dao_sv_st *pstOutAuto)
{
  int iNext = (int)pstAnchor->eAfterLayer + 1;
  dao_error_st stIgn;

  dao_err_clear(&stIgn);
  while (iNext <= (int)DAO_LAYER_QI)
  {
    dao_layer_et eNext = (dao_layer_et)iNext;
    dao_json_st *pstEv = NULL;
    dao_err_code_et eRc = DAO_ERR_OK;

    if (DM_TRUE == dao__layer_is_covered_excl_cleared(pstT, eNext, bClearedAuto))
    {
      iNext++;
      continue;
    }
    if (DM_TRUE == dao__has_selectable_child(pstC, pstT, eNext, pstAnchor))
    {
      break;
    }
    pstEv = dao_json_new_obj();
    dao_jset_str(pstEv, "layer", dao_layer_zh(eNext));
    dao_jset_str(pstEv, "how", "\xe8\xb7\xb3\xe8\xbf\x87");
    dao_jset_str(pstEv, "reason",
                 "\xe6\x97\xa0\xe4\xb8\x8b\xe6\x8c\x82\xe5\x8f\xaf\xe9\x80\x89\xe5\x8d\xa1"
                 "\xef\xbc\x8c\xe7\xa8\x8b\xe5\xba\x8f\xe8\x87\xaa\xe5\x8a\xa8\xe8\xb7\xb3\xe8\xbf"
                 "\x87");
    dao_jset_bool(pstEv, "auto", DM_TRUE);
    eRc = dao_cctx_emit(pstC, "skipped", pstT->pcId, pstEv, &stIgn);
    dao_json_free(pstEv);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    (void)dao_sv_push(pstOutAuto, dao_layer_zh(eNext));
    iNext++;
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__validate_one_pick(dm_in const dao_call_ctx_st *pstC,
                                              dm_in const dao_task_st *pstT,
                                              dm_in const dao_card_st *pstCard,
                                              dm_in const dao_json_st *pstPick,
                                              dm_out dao_error_st *pstErr)
{
  bool_t bSide = (DAO_LAYER_SHI == pstCard->eLayer) ? DM_TRUE : DM_FALSE;
  dao_sv_st stPre;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (DM_FALSE == dao_card_selectable(pstCard))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "card %s is not selectable", pstCard->pcId);
  }
  eRc = dao_gate_check_stop_work(pstC, pstCard, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dao_sess_domain_ok(pstT, pstCard))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "card %s domain mismatch for task %s", pstCard->pcId,
                       pstT->pcId);
  }
  if ((DM_FALSE == bSide) && (DAO_FLOW_TOP_DOWN == pstT->eFlow))
  {
    dao_layer_et eCur = dao_sess_current_layer(pstT);
    dao_layer_et eLastSel = dao__last_selected_layer(pstT);
    bool_t bSameLayerAppend =
        ((DAO_LAYER_NONE != eLastSel) && (pstCard->eLayer == eLastSel) &&
         ((DAO_LAYER_NONE == eCur) || ((int)eCur > (int)eLastSel)))
            ? DM_TRUE
            : DM_FALSE;
    if ((DAO_LAYER_NONE == eCur) && (DM_FALSE == bSameLayerAppend))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "top-down chain already complete");
    }
    if ((pstCard->eLayer != eCur) && (DM_FALSE == bSameLayerAppend))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "current layer is %s, card %s is %s",
                         dao_layer_zh(eCur), pstCard->pcId, dao_layer_zh(pstCard->eLayer));
    }
    if (DM_TRUE == bSameLayerAppend)
    {
      if (DM_TRUE == dao__layer_has_card(pstT, eLastSel, pstCard->pcId))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS, "card %s already selected in layer %s",
                           pstCard->pcId, dao_layer_zh(eLastSel));
      }
      if (dao__layer_selected_count(pstT, eLastSel) >= DAO__MAX_TOP_DOWN_BATCH)
      {
        return dao_err_set(pstErr, DAO_ERR_GATE, "layer %s already reached max %u cards",
                           dao_layer_zh(eLastSel), (unsigned)DAO__MAX_TOP_DOWN_BATCH);
      }
    }
    eRc = dao__check_parent_link(pstC, pstT, pstCard, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  eRc = dao__check_preconds(pstT, pstCard, pstPick, &stPre, pstErr);
  dao_sv_free(&stPre);
  return eRc;
}

static dao_err_code_et dao__validate_select_batch(dm_in const dao_call_ctx_st *pstC,
                                                  dm_in const dao_task_st *pstT,
                                                  dm_in const dao_sv_st *pstCards,
                                                  dm_in const dao_json_st *pstArgs,
                                                  dm_out dao_error_st *pstErr)
{
  dao_layer_et eBatchLayer = DAO_LAYER_NONE;
  size_t uIdx = 0u;
  size_t uK = 0u;

  for (uIdx = 0u; uIdx < pstCards->uLen; uIdx++)
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, pstCards->ppcItems[uIdx]);
    const dao_json_st *pstPick = dao__pick_args_at(pstArgs, uIdx);
    const char *pcReason = dao__pick_opt_str(pstPick, pstArgs, "reason");
    dao_err_code_et eRc = DAO_ERR_OK;

    if (NULL == pstCard)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s", pstCards->ppcItems[uIdx]);
    }
    for (uK = 0u; uK < uIdx; uK++)
    {
      if (0 == strcmp(pstCards->ppcItems[uK], pstCards->ppcItems[uIdx]))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS, "duplicate card in select batch: %s",
                           pstCard->pcId);
      }
    }
    if ((DAO_FLOW_TOP_DOWN == pstT->eFlow) && (pstCards->uLen > 1u))
    {
      if (DAO_LAYER_NONE == eBatchLayer)
      {
        eBatchLayer = pstCard->eLayer;
      }
      else if (pstCard->eLayer != eBatchLayer)
      {
        return dao_err_set(pstErr, DAO_ERR_GATE,
                           "multi-select cards must belong to the same layer (%s vs %s)",
                           dao_layer_zh(eBatchLayer), dao_layer_zh(pstCard->eLayer));
      }
    }
    eRc = dao__validate_one_pick(
        pstC, pstT, pstCard,
        (NULL != dao_json_obj_get(pstPick, "preconditions")) ? pstPick : pstArgs, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    if ((DAO_TASK_INNOVATIVE == pstT->eKind) &&
        ((NULL == pcReason) ||
         (dao_utf8_char_count(pcReason) < pstC->pstCfg->stSession.uMinTextChars)))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "innovative select requires reason");
    }
  }
  return DAO_ERR_OK;
}

typedef struct dao__emit_sel_opt
{
  const dao_json_st *pstPick;
  const dao_json_st *pstTopArgs;
  bool_t bViaChainFixed;
} dao__emit_sel_opt_st;

static dao_err_code_et dao__emit_one_select_ex(dm_io dao_call_ctx_st *pstC,
                                               dm_in const dao_task_st *pstT,
                                               dm_in const dao_card_st *pstCard,
                                               dm_in const dao__emit_sel_opt_st *pstOpt)
{
  bool_t bSide = (DAO_LAYER_SHI == pstCard->eLayer) ? DM_TRUE : DM_FALSE;
  const dao_json_st *pstPick = pstOpt->pstPick;
  const dao_json_st *pstTopArgs = pstOpt->pstTopArgs;
  dao_sv_st stPre;
  dao_sv_st stVia;
  dao_sv_st stUps;
  const char *pcReason = dao__pick_opt_str(pstPick, pstTopArgs, "reason");
  const char *pcExpected = dao__pick_opt_str(pstPick, pstTopArgs, "expected");
  dao_json_st *pstEv = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  dao_err_clear(&stErr);
  dao_sv_init(&stPre);
  dao_arg_list((NULL != dao_json_obj_get(pstPick, "preconditions")) ? pstPick : pstTopArgs,
               "preconditions", &stPre);
  dao_sv_init(&stVia);
  dao_sv_init(&stUps);
  dao_arg_list((NULL != dao_json_obj_get(pstPick, "via")) ? pstPick : pstTopArgs, "via", &stVia);
  if ((DAO_FLOW_BOTTOM_UP == pstT->eFlow) && (DM_FALSE == bSide))
  {
    dao__collect_auto_parents(pstC->pstLib, pstCard, &stVia, &stUps);
    for (uIdx = stUps.uLen; uIdx > 0u; uIdx--)
    {
      const dao_card_st *pstUp = dao_lib_get(pstC->pstLib, stUps.ppcItems[uIdx - 1u]);
      dao_json_st *pstUpEv = NULL;
      if (NULL == pstUp)
      {
        continue;
      }
      pstUpEv = dao_json_new_obj();
      dao_jset_str(pstUpEv, "layer", dao_layer_zh(pstUp->eLayer));
      dao_jset_str(pstUpEv, "how", "\xe9\x80\x89\xe5\xae\x9a");
      dao_jset_str(pstUpEv, "card", pstUp->pcId);
      if (DM_TRUE == pstUp->bHasVersion)
      {
        dao_jset_int(pstUpEv, "version", (int64)pstUp->u32Version);
      }
      dao_jset_str(pstUpEv, "auto", pstCard->pcId);
      dao_jset_str(pstUpEv, "reason", "auto parent");
      dao_jset_int(pstUpEv, "items", (int64)dao_sess_card_real_items(pstUp));
      eRc = dao_cctx_emit(pstC, "selected", pstT->pcId, pstUpEv, &stErr);
      dao_json_free(pstUpEv);
      if (DAO_ERR_OK != eRc)
      {
        dao_sv_free(&stPre);
        dao_sv_free(&stVia);
        dao_sv_free(&stUps);
        return eRc;
      }
    }
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "layer", dao_layer_zh(pstCard->eLayer));
  dao_jset_str(pstEv, "how", "\xe9\x80\x89\xe5\xae\x9a");
  dao_jset_str(pstEv, "card", pstCard->pcId);
  if (DM_TRUE == pstCard->bHasVersion)
  {
    dao_jset_int(pstEv, "version", (int64)pstCard->u32Version);
  }
  dao_jset_sv(pstEv, "preconditions", &stPre);
  dao_jset_str(pstEv, "reason", (NULL != pcReason) ? pcReason : "");
  dao_jset_str(pstEv, "expected", (NULL != pcExpected) ? pcExpected : "");
  dao_jset_bool(pstEv, "side", bSide);
  if (DM_TRUE == pstOpt->bViaChainFixed)
  {
    dao_jset_bool(pstEv, "via_chain_fixed", DM_TRUE);
  }
  dao_jset_sv(pstEv, "ups", &stUps);
  dao_jset_int(pstEv, "items", (int64)dao_sess_card_real_items(pstCard));
  eRc = dao_cctx_emit(pstC, "selected", pstT->pcId, pstEv, &stErr);
  dao_json_free(pstEv);
  dao_sv_free(&stPre);
  dao_sv_free(&stVia);
  dao_sv_free(&stUps);
  return eRc;
}

static dao_err_code_et dao__emit_one_select(dm_io dao_call_ctx_st *pstC,
                                            dm_in const dao_task_st *pstT,
                                            dm_in const dao_card_st *pstCard,
                                            dm_in const dao_json_st *pstPick,
                                            dm_in const dao_json_st *pstTopArgs)
{
  dao__emit_sel_opt_st stOpt;

  stOpt.pstPick = pstPick;
  stOpt.pstTopArgs = pstTopArgs;
  stOpt.bViaChainFixed = DM_FALSE;
  return dao__emit_one_select_ex(pstC, pstT, pstCard, &stOpt);
}

static dao_err_code_et dao__collect_select_cards(dm_in const dao_json_st *pstArgs,
                                                 dm_io dao_sv_st *pstCards,
                                                 dm_out dao_error_st *pstErr)
{
  const char *pcSingle = dao_arg_opt_str(pstArgs, "card");
  const dao_json_st *pstArr = NULL;
  size_t uIdx = 0u;

  if (NULL != pcSingle)
  {
    (void)dao_sv_push(pstCards, pcSingle);
    return DAO_ERR_OK;
  }
  pstArr = dao_json_obj_get(pstArgs, "cards");
  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    dao_arg_list(pstArgs, "cards", pstCards);
    return DAO_ERR_OK;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) && ('\0' != pstIt->u.pcStr[0]))
    {
      (void)dao_sv_push(pstCards, pstIt->u.pcStr);
    }
    else if ((NULL != pstIt) && (DAO_JSON_OBJ == pstIt->eType))
    {
      const char *pcCid = dao_st_jstr(pstIt, "card");
      if ((NULL == pcCid) || ('\0' == pcCid[0]))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS, "cards[%zu] object missing non-empty card id",
                           uIdx);
      }
      (void)dao_sv_push(pstCards, pcCid);
    }
    else
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "cards[%zu] must be a non-empty card id string or object", uIdx);
    }
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_select(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  dao_sv_st stCards;
  dao_sv_st stSelected;
  dao_sv_st stAutoSkip;
  dao_layer_et ePicked = DAO_LAYER_NONE;
  dao_json_st *pstOut = NULL;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;
  const char *pcStatus = "\xe5\xbe\x85\xe5\x9b\x9e\xe5\xa1\xab";
  const char *pcNextLayer = NULL;
  dao_layer_et eNextLayer = DAO_LAYER_NONE;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_TRUE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_TRUE == pstT->bHasBackfill)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "task %s is already backfilled", pstT->pcId);
  }
  dao_sv_init(&stCards);
  dao_sv_init(&stSelected);
  dao_sv_init(&stAutoSkip);
  eRc = dao__collect_select_cards(pstArgs, &stCards, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stCards);
    dao_sv_free(&stSelected);
    dao_sv_free(&stAutoSkip);
    return eRc;
  }
  if (0u == stCards.uLen)
  {
    dao_sv_free(&stCards);
    dao_sv_free(&stSelected);
    dao_sv_free(&stAutoSkip);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing card or cards");
  }
  if ((DAO_FLOW_TOP_DOWN == pstT->eFlow) && (stCards.uLen > DAO__MAX_TOP_DOWN_BATCH))
  {
    dao_sv_free(&stCards);
    dao_sv_free(&stSelected);
    dao_sv_free(&stAutoSkip);
    return dao_err_set(pstErr, DAO_ERR_GATE, "top-down flow allows at most %u cards per layer",
                       (unsigned)DAO__MAX_TOP_DOWN_BATCH);
  }
  eRc = dao__validate_select_batch(pstC, pstT, &stCards, pstArgs, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stCards);
    dao_sv_free(&stSelected);
    dao_sv_free(&stAutoSkip);
    return eRc;
  }
  for (uIdx = 0u; uIdx < stCards.uLen; uIdx++)
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stCards.ppcItems[uIdx]);
    ePicked = pstCard->eLayer;
    eRc = dao__emit_one_select(pstC, pstT, pstCard, dao__pick_args_at(pstArgs, uIdx), pstArgs);
    if (DAO_ERR_OK != eRc)
    {
      dao_sv_free(&stCards);
      dao_sv_free(&stSelected);
      dao_sv_free(&stAutoSkip);
      return dao_err_set(pstErr, eRc, "failed to emit selected event for %s", pstCard->pcId);
    }
    (void)dao_sv_push(&stSelected, pstCard->pcId);
  }
  if (DAO_FLOW_TOP_DOWN == pstT->eFlow)
  {
    if ((DAO_LAYER_SHI != ePicked) && (DAO_LAYER_NONE != ePicked))
    {
      dao_sv_st stCombined;
      dao__anchor_st stAnc;
      bool_t bClearedAuto = DM_FALSE;
      int iNext = 0;
      size_t uS = 0u;

      dao_sv_init(&stCombined);
      for (uS = 0u; uS < pstT->uStepsLen; uS++)
      {
        if ((pstT->pstSteps[uS].eLayer == ePicked) &&
            (DAO_STEP_SELECTED == pstT->pstSteps[uS].eHow) &&
            (NULL != pstT->pstSteps[uS].pcCard) &&
            (DM_FALSE == dao_sv_contains(&stCombined, pstT->pstSteps[uS].pcCard)))
        {
          (void)dao_sv_push(&stCombined, pstT->pstSteps[uS].pcCard);
        }
      }
      for (uS = 0u; uS < stSelected.uLen; uS++)
      {
        if (DM_FALSE == dao_sv_contains(&stCombined, stSelected.ppcItems[uS]))
        {
          (void)dao_sv_push(&stCombined, stSelected.ppcItems[uS]);
        }
      }
      if (DM_TRUE == dao__has_auto_skips_after(pstT, ePicked))
      {
        dao_json_st *pstClr = dao_json_new_obj();
        dao_jset_str(pstClr, "after_layer", dao_layer_zh(ePicked));
        eRc = dao_cctx_emit(pstC, "auto_skip_cleared", pstT->pcId, pstClr, pstErr);
        dao_json_free(pstClr);
        if (DAO_ERR_OK != eRc)
        {
          dao_sv_free(&stCombined);
          dao_sv_free(&stCards);
          dao_sv_free(&stSelected);
          dao_sv_free(&stAutoSkip);
          return eRc;
        }
        bClearedAuto = DM_TRUE;
      }
      stAnc.eAfterLayer = ePicked;
      stAnc.eParentLayer = ePicked;
      stAnc.pstParents = &stCombined;
      eRc = dao__emit_auto_skips_opt(pstC, pstT, &stAnc, bClearedAuto, &stAutoSkip);
      dao_sv_free(&stCombined);
      if (DAO_ERR_OK != eRc)
      {
        dao_sv_free(&stCards);
        dao_sv_free(&stSelected);
        dao_sv_free(&stAutoSkip);
        return dao_err_set(pstErr, eRc, "failed to emit auto_skip");
      }
      iNext = (int)ePicked + 1 + (int)stAutoSkip.uLen;
      if (iNext <= (int)DAO_LAYER_QI)
      {
        pcStatus = "\xe9\x80\x89\xe5\x8d\xa1\xe4\xb8\xad";
        eNextLayer = (dao_layer_et)iNext;
        pcNextLayer = dao_layer_zh(eNextLayer);
      }
    }
    else
    {
      dao_layer_et eCur = dao_sess_current_layer(pstT);
      if (DAO_LAYER_NONE != eCur)
      {
        pcStatus = "\xe9\x80\x89\xe5\x8d\xa1\xe4\xb8\xad";
        eNextLayer = eCur;
        pcNextLayer = dao_layer_zh(eNextLayer);
      }
    }
  }
  else if ((DAO_LAYER_SHI == ePicked) && (DM_FALSE == dao_sess_picked(pstC, pstT)))
  {
    pcStatus = "\xe9\x80\x89\xe5\x8d\xa1\xe4\xb8\xad";
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_sv(pstOut, "selected", &stSelected);
  dao_jset_sv(pstOut, "auto_skipped", &stAutoSkip);
  dao_jset_opt_str(pstOut, "next_layer", pcNextLayer);
  dao_jset_str(pstOut, "status", pcStatus);
  /* DAO-023: 同卡反复「没照卡做」提醒 [CARD_HARD_TO_FOLLOW] */
  {
    dao_problem_list_st stProbs;
    dao_json_st *pstWarns = dao_json_new_arr();
    size_t uS = 0u;
    dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
    for (uS = 0u; uS < stSelected.uLen; uS++)
    {
      const char *pcCid = stSelected.ppcItems[uS];
      size_t uOffCnt = 0u;
      size_t uP = 0u;
      dao_sb_st stKey;
      dao_sb_init(&stKey);
      (void)dao_sb_appendf(&stKey, "trg:\xe5\x8f\x8d\xe5\xa4\x8d\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a:%s", pcCid);
      for (uP = 0u; uP < stProbs.uLen; uP++)
      {
        if ((NULL != stProbs.pstItems[uP].pcCard) &&
            (0 == strcmp(stProbs.pstItems[uP].pcCard, pcCid)) &&
            (DAO_REASON_OFF_SCRIPT == stProbs.pstItems[uP].eReason) &&
            (NULL != stProbs.pstItems[uP].pcStatus) &&
            (0 != strcmp(stProbs.pstItems[uP].pcStatus, "\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3")))
        {
          uOffCnt += stProbs.pstItems[uP].uOccLen;
        }
      }
      if ((uOffCnt >= 2u) && (NULL == dao_kv_get(&pstC->pstState->stClosedTrigs, stKey.pcData)))
      {
        dao_sb_st stW;
        dao_sb_init(&stW);
        (void)dao_sb_appendf(
            &stW,
            "[CARD_HARD_TO_FOLLOW] \xe5\x8d\xa1\xe7\x89\x87 %s \xe5\xb7\xb2\xe7\xb4\xaf\xe8\xae\xa1"
            " %zu \xe6\xac\xa1\xe3\x80\x8c\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\xe3\x80"
            "\x8d\xef\xbc\x8c\xe8\xaf\xb7\xe7\x95\x99\xe6\x84\x8f\xe6\x98\xaf\xe5\x90\xa6\xe5\x8d\xa1"
            "\xe8\xae\xbe\xe8\xae\xa1\xe8\xbf\x87\xe9\x87\x8d/\xe4\xb8\x8d\xe5\x8f\xaf\xe6\x89\xa7"
            "\xe8\xa1\x8c\xe3\x80\x82",
            pcCid, uOffCnt);
        (void)dao_json_arr_push(pstWarns, dao_json_new_str(stW.pcData));
        dao_sb_free(&stW);
      }
      dao_sb_free(&stKey);
    }
    dao_prob_list_free(&stProbs);
    if (pstWarns->u.stArr.uLen > 0u)
    {
      (void)dao_json_obj_set(pstOut, "warnings", pstWarns);
    }
    else
    {
      dao_json_free(pstWarns);
    }
  }
  {
    dao_rec_select_hint_st stSelHint;
    stSelHint.pstTask = pstT;
    stSelHint.pstSelected = &stSelected;
    stSelHint.ePickedLayer = ePicked;
    stSelHint.eNextLayer = eNextLayer;
    dao_rec_attach_select_hints(pstC, &stSelHint, pstOut);
  }
  dao_gate_attach_role_drift_select(pstC, pstT, &stSelected, pstOut);
  dao_sv_free(&stCards);
  dao_sv_free(&stSelected);
  dao_sv_free(&stAutoSkip);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static bool_t dao__mid_bridges_down(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstMid,
                                    dm_in const dao_sv_st *pstDownSet)
{
  dao_sv_st stOne;
  size_t uIdx = 0u;
  bool_t bHit = DM_FALSE;

  dao_sv_init(&stOne);
  (void)dao_sv_push(&stOne, pstMid->pcId);
  for (uIdx = 0u; uIdx < pstDownSet->uLen; uIdx++)
  {
    const dao_card_st *pstDown = dao_lib_get(pstLib, pstDownSet->ppcItems[uIdx]);
    if ((NULL != pstDown) &&
        (DM_TRUE == dao_sess_card_under_parents(pstLib, pstDown, &stOne, pstMid->eLayer)))
    {
      bHit = DM_TRUE;
      break;
    }
  }
  dao_sv_free(&stOne);
  return bHit;
}

static dao_err_code_et dao__check_chain_skip_gates(dm_in const dao_call_ctx_st *pstC,
                                                   dm_in const dao_task_st *pstT,
                                                   dm_in const dao_sv_st astByLayer[5],
                                                   dm_in dao_layer_et eMaxMain,
                                                   dm_out dao_error_st *pstErr)
{
  int iL = 0;

  if (DAO_LAYER_NONE == eMaxMain)
  {
    return DAO_ERR_OK;
  }
  for (iL = (int)DAO_LAYER_DAO; iL < (int)eMaxMain; iL++)
  {
    dao_layer_et eMid = (dao_layer_et)iL;
    dao_sv_st stUpSet;
    dao_layer_et eUpLayer = DAO_LAYER_NONE;
    const dao_sv_st *pstDownSet = NULL;
    dao_sb_st stBlocked;
    size_t uBlockedCnt = 0u;
    int iUp = iL - 1;
    int iDown = iL + 1;
    size_t uIdx = 0u;

    if ((astByLayer[iL].uLen > 0u) || (DM_TRUE == dao__layer_is_covered(pstT, eMid)))
    {
      continue;
    }
    while (iDown <= (int)eMaxMain)
    {
      if (astByLayer[iDown].uLen > 0u)
      {
        pstDownSet = &astByLayer[iDown];
        break;
      }
      iDown++;
    }
    if (NULL == pstDownSet)
    {
      continue;
    }
    dao_sv_init(&stUpSet);
    while (iUp >= (int)DAO_LAYER_DAO)
    {
      size_t uP = 0u;
      for (uP = 0u; uP < astByLayer[iUp].uLen; uP++)
      {
        if (DM_FALSE == dao_sv_contains(&stUpSet, astByLayer[iUp].ppcItems[uP]))
        {
          (void)dao_sv_push(&stUpSet, astByLayer[iUp].ppcItems[uP]);
        }
      }
      for (uP = 0u; uP < pstT->uStepsLen; uP++)
      {
        const dao_step_st *pstS = &pstT->pstSteps[uP];
        if ((pstS->eLayer == (dao_layer_et)iUp) && (DAO_STEP_SELECTED == pstS->eHow) &&
            (NULL != pstS->pcCard) && (DM_FALSE == dao_sv_contains(&stUpSet, pstS->pcCard)))
        {
          (void)dao_sv_push(&stUpSet, pstS->pcCard);
        }
      }
      if (stUpSet.uLen > 0u)
      {
        eUpLayer = (dao_layer_et)iUp;
        break;
      }
      iUp--;
    }
    dao_sb_init(&stBlocked);
    for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
    {
      const dao_card_st *pstMid = &pstC->pstLib->pstCards[uIdx];
      if ((pstMid->eLayer != eMid) || (0u == pstMid->stGates.uLen) ||
          (DM_FALSE == dao_card_selectable(pstMid)) ||
          (DM_FALSE == dao_sess_domain_ok(pstT, pstMid)))
      {
        continue;
      }
      if ((stUpSet.uLen > 0u) &&
          (DM_FALSE == dao_sess_card_under_parents(pstC->pstLib, pstMid, &stUpSet, eUpLayer)))
      {
        continue;
      }
      if (DM_FALSE == dao__mid_bridges_down(pstC->pstLib, pstMid, pstDownSet))
      {
        continue;
      }
      if (uBlockedCnt < 6u)
      {
        if (uBlockedCnt > 0u)
        {
          (void)dao_sb_append(&stBlocked, ", ");
        }
        (void)dao_sb_append(&stBlocked, pstMid->pcId);
      }
      uBlockedCnt++;
    }
    dao_sv_free(&stUpSet);
    if (uBlockedCnt > 0u)
    {
      dao_err_code_et eRc = DAO_ERR_GATE;
      if (uBlockedCnt > 6u)
      {
        (void)dao_sb_appendf(&stBlocked, " 等%zu张", uBlockedCnt);
      }
      eRc = dao_err_set(
          pstErr, DAO_ERR_GATE,
          "SELECT_CHAIN_SKIP_GATED_LAYER: 中间层「%s」存在带门禁的可选子卡（%s），"
          "禁止一键选卡自动跳过，请补齐该层选卡或按实际流程显式说明",
          dao_layer_zh(eMid), stBlocked.pcData);
      dao_err_set_hint(pstErr,
                       "add the gated intermediate card(s) to select_chain cards, or run "
                       "step-by-step dao_select + dao_skip/dao_nocard with explicit reason");
      dao_sb_free(&stBlocked);
      return eRc;
    }
    dao_sb_free(&stBlocked);
  }
  return DAO_ERR_OK;
}

static void dao__chain_compact_summary(dm_in const dao_card_st *pstCard, dm_out dao_sb_st *pstOut)
{
  dao_sb_st stSec;
  const char *pcSrc = NULL;
  const char *pcCur = NULL;
  size_t uCut = 0u;

  dao_sb_init(pstOut);
  if (NULL == pstCard)
  {
    return;
  }
  dao_sb_init(&stSec);
  dao_card_section_text(pstCard, "\xe5\x8e\x9f\xe5\x88\x99", &stSec);
  pcSrc = (stSec.uLen > 0u) ? stSec.pcData : NULL;
  if (NULL != pcSrc)
  {
    pcCur = pcSrc;
    while ('\0' != *pcCur)
    {
      const char *pcNl = strchr(pcCur, '\n');
      size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
      while ((uLen > 0u) && (('\r' == pcCur[uLen - 1u]) || (' ' == pcCur[uLen - 1u]) ||
                             ('\t' == pcCur[uLen - 1u])))
      {
        uLen--;
      }
      while ((uLen > 0u) && ((' ' == *pcCur) || ('\t' == *pcCur)))
      {
        pcCur++;
        uLen--;
      }
      if (uLen > 0u)
      {
        (void)dao_sb_append_n(pstOut, pcCur, uLen);
        break;
      }
      if (NULL == pcNl)
      {
        break;
      }
      pcCur = pcNl + 1u;
    }
  }
  dao_sb_free(&stSec);
  if ((0u == pstOut->uLen) && (NULL != pstCard->pcUseWhen) && ('\0' != pstCard->pcUseWhen[0]))
  {
    (void)dao_sb_append(pstOut, pstCard->pcUseWhen);
  }
  if ((0u == pstOut->uLen) && (pstCard->stChecklist.uLen > 0u))
  {
    (void)dao_sb_append(pstOut, pstCard->stChecklist.ppcItems[0]);
  }
  if ((NULL != pstOut->pcData) && (pstOut->uLen > 160u))
  {
    uCut = 160u;
    while ((uCut > 0u) && (0x80u == (((unsigned char)pstOut->pcData[uCut]) & 0xC0u)))
    {
      uCut--;
    }
    pstOut->pcData[uCut] = '\0';
    dao_utf8_trim_tail(pstOut->pcData);
    pstOut->uLen = strlen(pstOut->pcData);
    (void)dao_sb_append(pstOut, "...");
  }
  return;
}

static dao_json_st *dao__chain_checkpoint_json(dm_in const dao_card_st *pstCard)
{
  dao_json_st *pstCp = dao_json_new_obj();
  dao_sb_st stSum;
  size_t uPreReal = 0u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstCard->stPreconditions.uLen; uIdx++)
  {
    if (DM_FALSE == dao_card_is_placeholder(pstCard->stPreconditions.ppcItems[uIdx]))
    {
      uPreReal++;
    }
  }
  dao__chain_compact_summary(pstCard, &stSum);
  dao_jset_str(pstCp, "card", pstCard->pcId);
  dao_jset_str(pstCp, "layer", dao_layer_zh(pstCard->eLayer));
  dao_jset_str(pstCp, "mode", dao_mode_zh(pstCard->eMode));
  dao_jset_str(pstCp, "title", (NULL != pstCard->pcTitle) ? pstCard->pcTitle : "");
  dao_jset_int(pstCp, "preconditions_count", (int64)uPreReal);
  dao_jset_int(pstCp, "checklist_count", (int64)dao_sess_card_real_items(pstCard));
  if (pstCard->stGates.uLen > 0u)
  {
    dao_jset_sv(pstCp, "gates", &pstCard->stGates);
  }
  dao_jset_str(pstCp, "summary", (NULL != stSum.pcData) ? stSum.pcData : "");
  dao_jset_bool(pstCp, "via_chain_fixed", DM_TRUE);
  dao_sb_free(&stSum);
  return pstCp;
}

static bool_t dao__task_has_selected_card(dm_in const dao_task_st *pstT, dm_in const char *pcCardId)
{
  size_t uIdx = 0u;

  if ((NULL == pstT) || (NULL == pcCardId))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uIdx];
    if ((DAO_STEP_SELECTED == pstS->eHow) && (NULL != pstS->pcCard) &&
        (0 == strcmp(pstS->pcCard, pcCardId)))
    {
      return DM_TRUE;
    }
  }
  for (uIdx = 0u; uIdx < pstT->uSideLen; uIdx++)
  {
    const dao_step_st *pstS = &pstT->pstSide[uIdx];
    if ((DAO_STEP_SELECTED == pstS->eHow) && (NULL != pstS->pcCard) &&
        (0 == strcmp(pstS->pcCard, pcCardId)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

dao_err_code_et dao_eng_select_chain(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                     dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  dao_sv_st stCards;
  dao_sv_st stByLayer[5];
  dao_sv_st stSelected;
  dao_sv_st stSkippedExisting;
  dao_sv_st stAutoSkip;
  dao_layer_et eMaxMain = DAO_LAYER_NONE;
  size_t uIdx = 0u;
  int iL = 0;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_TRUE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_TRUE == pstT->bHasBackfill)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "task %s is already backfilled", pstT->pcId);
  }
  dao_sv_init(&stCards);
  dao_sv_init(&stSelected);
  dao_sv_init(&stSkippedExisting);
  dao_sv_init(&stAutoSkip);
  for (iL = 0; iL < 5; iL++)
  {
    dao_sv_init(&stByLayer[iL]);
  }
  eRc = dao__collect_select_cards(pstArgs, &stCards, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto cleanup;
  }
  if ((0u == stCards.uLen) || (stCards.uLen > 8u))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "select_chain requires 1..8 cards");
    goto cleanup;
  }
  /* 阶段 1：原子全量校验（任一失败零写入） */
  {
    int iPrevMain = -1;
    for (uIdx = 0u; uIdx < stCards.uLen; uIdx++)
    {
      const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stCards.ppcItems[uIdx]);
      const dao_json_st *pstPick = dao__pick_args_at(pstArgs, uIdx);
      const char *pcReason = dao__pick_opt_str(pstPick, pstArgs, "reason");
      dao_sv_st stPre;
      size_t uK = 0u;

      if (NULL == pstCard)
      {
        eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s", stCards.ppcItems[uIdx]);
        goto cleanup;
      }
      if (DM_TRUE == dao__task_has_selected_card(pstT, pstCard->pcId))
      {
        if (DM_FALSE == dao_sv_contains(&stSkippedExisting, pstCard->pcId))
        {
          (void)dao_sv_push(&stSkippedExisting, pstCard->pcId);
        }
        continue;
      }
      for (uK = 0u; uK < uIdx; uK++)
      {
        if (0 == strcmp(stCards.ppcItems[uK], stCards.ppcItems[uIdx]))
        {
          eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "duplicate card in select_chain: %s",
                            pstCard->pcId);
          goto cleanup;
        }
      }
      if (DM_FALSE == dao_card_selectable(pstCard))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_GATE, "card %s is not selectable", pstCard->pcId);
        goto cleanup;
      }
      eRc = dao_gate_check_stop_work(pstC, pstCard, pstErr);
      if (DAO_ERR_OK != eRc)
      {
        goto cleanup;
      }
      if (DM_FALSE == dao_sess_domain_ok(pstT, pstCard))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_GATE, "card %s domain mismatch for task %s",
                          pstCard->pcId, pstT->pcId);
        goto cleanup;
      }
      if ((DAO_LAYER_SHI != pstCard->eLayer) && ((int)pstCard->eLayer < iPrevMain))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_GATE,
                          "select_chain cards must be in top-down order (道→法→术→器): %s",
                          pstCard->pcId);
        goto cleanup;
      }
      if (DAO_LAYER_SHI != pstCard->eLayer)
      {
        iPrevMain = (int)pstCard->eLayer;
        eMaxMain = pstCard->eLayer;
      }
      if (stByLayer[pstCard->eLayer].uLen >= DAO__MAX_TOP_DOWN_BATCH)
      {
        eRc = dao_err_set(pstErr, DAO_ERR_GATE, "too many cards in layer %s",
                          dao_layer_zh(pstCard->eLayer));
        goto cleanup;
      }
      (void)dao_sv_push(&stByLayer[pstCard->eLayer], pstCard->pcId);
      eRc = dao__check_preconds(pstT, pstCard,
                                (NULL != dao_json_obj_get(pstPick, "preconditions")) ? pstPick
                                                                                     : pstArgs,
                                &stPre, pstErr);
      dao_sv_free(&stPre);
      if (DAO_ERR_OK != eRc)
      {
        goto cleanup;
      }
      if ((DAO_TASK_INNOVATIVE == pstT->eKind) &&
          ((NULL == pcReason) ||
           (dao_utf8_char_count(pcReason) < pstC->pstCfg->stSession.uMinTextChars)))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_GATE, "innovative select_chain requires reason");
        goto cleanup;
      }
    }
    /* 校验父子挂载关系（同时兼容本次批次与任务中已先行单选的上层卡） */
    for (iL = (int)DAO_LAYER_FA; iL <= (int)DAO_LAYER_QI; iL++)
    {
      int iUp = iL - 1;
      dao_sv_st stParSet;
      dao_layer_et eParLayer = DAO_LAYER_NONE;
      if (0u == stByLayer[iL].uLen)
      {
        continue;
      }
      dao_sv_init(&stParSet);
      while (iUp >= (int)DAO_LAYER_DAO)
      {
        size_t uP = 0u;
        for (uP = 0u; uP < stByLayer[iUp].uLen; uP++)
        {
          if (DM_FALSE == dao_sv_contains(&stParSet, stByLayer[iUp].ppcItems[uP]))
          {
            (void)dao_sv_push(&stParSet, stByLayer[iUp].ppcItems[uP]);
          }
        }
        for (uP = 0u; uP < pstT->uStepsLen; uP++)
        {
          const dao_step_st *pstS = &pstT->pstSteps[uP];
          if ((pstS->eLayer == (dao_layer_et)iUp) && (DAO_STEP_SELECTED == pstS->eHow) &&
              (NULL != pstS->pcCard) && (DM_FALSE == dao_sv_contains(&stParSet, pstS->pcCard)))
          {
            (void)dao_sv_push(&stParSet, pstS->pcCard);
          }
        }
        if (stParSet.uLen > 0u)
        {
          eParLayer = (dao_layer_et)iUp;
          break;
        }
        iUp--;
      }
      if (stParSet.uLen > 0u)
      {
        for (uIdx = 0u; uIdx < stByLayer[iL].uLen; uIdx++)
        {
          const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stByLayer[iL].ppcItems[uIdx]);
          if (DM_FALSE == dao_sess_card_under_parents(pstC->pstLib, pstCard, &stParSet, eParLayer))
          {
            dao_sv_free(&stParSet);
            eRc = dao_err_set(pstErr, DAO_ERR_GATE,
                              "card %s is not under selected %s card(s) in select_chain",
                              pstCard->pcId, dao_layer_zh(eParLayer));
            goto cleanup;
          }
        }
      }
      dao_sv_free(&stParSet);
    }
    /* DAO-041: 禁止 select_chain 自动跳过承接下层选卡且带硬门禁的中间层 */
    eRc = dao__check_chain_skip_gates(pstC, pstT, stByLayer, eMaxMain, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      goto cleanup;
    }
  }
  /* 阶段 2：按层序落盘 selected 与中间缺层 auto_skip（保留每卡精确 pick 参数） */
  for (iL = (int)DAO_LAYER_DAO; iL <= (int)DAO_LAYER_QI; iL++)
  {
    if (stByLayer[iL].uLen > 0u)
    {
      for (uIdx = 0u; uIdx < stByLayer[iL].uLen; uIdx++)
      {
        const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stByLayer[iL].ppcItems[uIdx]);
        const dao_json_st *pstPick = pstArgs;
        size_t uOrig = 0u;
        for (uOrig = 0u; uOrig < stCards.uLen; uOrig++)
        {
          if (0 == strcmp(stCards.ppcItems[uOrig], pstCard->pcId))
          {
            pstPick = dao__pick_args_at(pstArgs, uOrig);
            break;
          }
        }
        {
          dao__emit_sel_opt_st stOpt;
          stOpt.pstPick = pstPick;
          stOpt.pstTopArgs = pstArgs;
          stOpt.bViaChainFixed = (DAO_MODE_FIXED == pstCard->eMode) ? DM_TRUE : DM_FALSE;
          eRc = dao__emit_one_select_ex(pstC, pstT, pstCard, &stOpt);
        }
        if (DAO_ERR_OK != eRc)
        {
          (void)dao_err_set(pstErr, eRc, "failed to emit selected for %s", pstCard->pcId);
          goto cleanup;
        }
        (void)dao_sv_push(&stSelected, pstCard->pcId);
      }
    }
    else if ((DAO_LAYER_NONE != eMaxMain) && (iL < (int)eMaxMain) &&
             (DM_FALSE == dao__layer_is_covered(pstT, (dao_layer_et)iL)))
    {
      dao_json_st *pstSkipEv = dao_json_new_obj();
      dao_jset_str(pstSkipEv, "layer", dao_layer_zh((dao_layer_et)iL));
      dao_jset_str(pstSkipEv, "how", "\xe8\xb7\xb3\xe8\xbf\x87");
      dao_jset_str(pstSkipEv, "reason", "select_chain auto skip intermediate layer");
      dao_jset_bool(pstSkipEv, "auto", DM_TRUE);
      eRc = dao_cctx_emit(pstC, "skipped", pstT->pcId, pstSkipEv, pstErr);
      dao_json_free(pstSkipEv);
      if (DAO_ERR_OK != eRc)
      {
        goto cleanup;
      }
      (void)dao_sv_push(&stAutoSkip, dao_layer_zh((dao_layer_et)iL));
    }
  }
  for (uIdx = 0u; uIdx < stByLayer[DAO_LAYER_SHI].uLen; uIdx++)
  {
    const dao_card_st *pstCard =
        dao_lib_get(pstC->pstLib, stByLayer[DAO_LAYER_SHI].ppcItems[uIdx]);
    const dao_json_st *pstPick = pstArgs;
    size_t uOrig = 0u;
    for (uOrig = 0u; uOrig < stCards.uLen; uOrig++)
    {
      if (0 == strcmp(stCards.ppcItems[uOrig], pstCard->pcId))
      {
        pstPick = dao__pick_args_at(pstArgs, uOrig);
        break;
      }
    }
    {
      dao__emit_sel_opt_st stOpt;
      stOpt.pstPick = pstPick;
      stOpt.pstTopArgs = pstArgs;
      stOpt.bViaChainFixed = (DAO_MODE_FIXED == pstCard->eMode) ? DM_TRUE : DM_FALSE;
      eRc = dao__emit_one_select_ex(pstC, pstT, pstCard, &stOpt);
    }
    if (DAO_ERR_OK != eRc)
    {
      (void)dao_err_set(pstErr, eRc, "failed to emit selected for %s", pstCard->pcId);
      goto cleanup;
    }
    (void)dao_sv_push(&stSelected, pstCard->pcId);
  }
  if ((DAO_LAYER_NONE != eMaxMain) && (eMaxMain < DAO_LAYER_QI))
  {
    dao__anchor_st stAnc;
    stAnc.eAfterLayer = eMaxMain;
    stAnc.eParentLayer = eMaxMain;
    stAnc.pstParents = &stByLayer[eMaxMain];
    eRc = dao__emit_auto_skips(pstC, pstT, &stAnc, &stAutoSkip, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      goto cleanup;
    }
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_sv(pstOut, "selected", &stSelected);
  if (stSkippedExisting.uLen > 0u)
  {
    dao_jset_sv(pstOut, "skipped_existing", &stSkippedExisting);
  }
  dao_jset_sv(pstOut, "auto_skipped", &stAutoSkip);
  {
    bool_t bReadyToBackfill = DM_FALSE;
    if (DAO_LAYER_NONE != eMaxMain)
    {
      bReadyToBackfill =
          (((int)eMaxMain + (int)stAutoSkip.uLen) >= (int)DAO_LAYER_QI) ? DM_TRUE : DM_FALSE;
    }
    else if (stByLayer[DAO_LAYER_SHI].uLen > 0u)
    {
      bReadyToBackfill = (DAO_LAYER_NONE == dao_sess_current_layer(pstT)) ? DM_TRUE : DM_FALSE;
    }
    dao_jset_str(pstOut, "status",
                 (DM_TRUE == bReadyToBackfill) ? "\xe5\xbe\x85\xe5\x9b\x9e\xe5\xa1\xab"
                                               : "\xe9\x80\x89\xe5\x8d\xa1\xe4\xb8\xad");
  }
  {
    dao_json_st *pstCps = dao_json_new_arr();
    for (uIdx = 0u; uIdx < stSelected.uLen; uIdx++)
    {
      const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stSelected.ppcItems[uIdx]);
      if ((NULL != pstCard) && (DAO_MODE_FIXED == pstCard->eMode))
      {
        (void)dao_json_arr_push(pstCps, dao__chain_checkpoint_json(pstCard));
      }
    }
    if (pstCps->u.stArr.uLen > 0u)
    {
      (void)dao_json_obj_set(pstOut, "checkpoints", pstCps);
    }
    else
    {
      dao_json_free(pstCps);
    }
  }
  dao_gate_attach_role_drift_select(pstC, pstT, &stSelected, pstOut);
  dao_upfront_attach_select_hint(pstC, pstT, &stSelected, pstOut);
  *ppstOut = pstOut;

cleanup:
  for (iL = 0; iL < 5; iL++)
  {
    dao_sv_free(&stByLayer[iL]);
  }
  dao_sv_free(&stCards);
  dao_sv_free(&stSelected);
  dao_sv_free(&stSkippedExisting);
  dao_sv_free(&stAutoSkip);
  return eRc;
}

dao_err_code_et dao_eng_skip(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                             dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  const char *pcLayer = dao_arg_opt_str(pstArgs, "layer");
  const char *pcReason = dao_arg_opt_str(pstArgs, "reason");
  dao_layer_et eCur = DAO_LAYER_NONE;
  dao_layer_gate_res_st stGate;
  dao_sb_st stJudgId;
  dao_sv_st stAutoSkip;
  bool_t bNeedApproval = DM_FALSE;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_TRUE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DAO_FLOW_BOTTOM_UP == pstT->eFlow)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "bottom-up task does not need skip");
  }
  eCur = dao_sess_current_layer(pstT);
  if (DAO_LAYER_NONE == eCur)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "all layers already chosen");
  }
  if ((NULL != pcLayer) && (dao_layer_parse(pcLayer) != eCur))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "current layer is %s, cannot skip %s",
                       dao_layer_zh(eCur), pcLayer);
  }
  eRc =
      dao_arg_text(pstArgs, "reason", "skip reason", pstC->pstCfg->stSession.uMinTextChars, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  dao_sb_init(&stJudgId);
  dao_sv_init(&stAutoSkip);
  dao_gate_eval_layer_approval(pstC, pstT, eCur, DM_FALSE, &stGate);
  if ((DM_TRUE == stGate.bHighMatch) || (DM_TRUE == stGate.bPrevUsed))
  {
    dao__gate_judg_st stG;
    memset(&stG, 0, sizeof(stG));
    stG.pcKind = "\xe8\xb7\xb3\xe5\xb1\x82\xe5\x90\x8c\xe6\x84\x8f";
    stG.pcNote = (DM_TRUE == stGate.bHighMatch)
                     ? "skip layer approval required (high-match card exists)"
                     : "skip layer approval required (previous same subtask used card at layer)";
    stG.eLayer = eCur;
    stG.pcTopCard = (stGate.stTopCard.uLen > 0u) ? stGate.stTopCard.pcData : NULL;
    stG.dTopMatch = stGate.dTopMatch;
    stG.pcReason = pcReason;
    eRc = dao__open_gate_judgment(pstC, pstT, &stG, &stJudgId, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_layer_gate_res_free(&stGate);
      dao_sb_free(&stJudgId);
      dao_sv_free(&stAutoSkip);
      return eRc;
    }
    bNeedApproval = DM_TRUE;
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "layer", dao_layer_zh(eCur));
  dao_jset_str(pstEv, "how", "\xe8\xb7\xb3\xe8\xbf\x87");
  dao_jset_str(pstEv, "reason", pcReason);
  dao_jset_bool(pstEv, "auto", DM_FALSE);
  dao_jset_opt_str(pstEv, "approval", (DM_TRUE == bNeedApproval) ? stJudgId.pcData : NULL);
  eRc = dao_cctx_emit(pstC, "skipped", pstT->pcId, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_layer_gate_res_free(&stGate);
    dao_sb_free(&stJudgId);
    dao_sv_free(&stAutoSkip);
    return eRc;
  }
  if (DM_FALSE == bNeedApproval)
  {
    eRc = dao_sess_emit_auto_skips_after(pstC, pstT, eCur, &stAutoSkip, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_layer_gate_res_free(&stGate);
      dao_sb_free(&stJudgId);
      dao_sv_free(&stAutoSkip);
      return eRc;
    }
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_str(pstOut, "skipped", dao_layer_zh(eCur));
  dao_jset_bool(pstOut, "need_approval", bNeedApproval);
  dao_jset_bool(pstOut, "judgment_opened", bNeedApproval);
  dao_jset_bool(pstOut, "prev_used", stGate.bPrevUsed);
  dao_jset_opt_str(pstOut, "judgment", (DM_TRUE == bNeedApproval) ? stJudgId.pcData : NULL);
  dao_jset_num(pstOut, "top_match", stGate.dTopMatch);
  dao_jset_opt_str(pstOut, "top_card",
                   (stGate.stTopCard.uLen > 0u) ? stGate.stTopCard.pcData : NULL);
  dao_jset_sv(pstOut, "auto_skipped", &stAutoSkip);
  dao_layer_gate_res_free(&stGate);
  dao_sb_free(&stJudgId);
  dao_sv_free(&stAutoSkip);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_back(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                             dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  const char *pcLayer = dao_arg_opt_str(pstArgs, "layer");
  const char *pcCard = dao_arg_opt_str(pstArgs, "card");
  dao_sv_st stDrop;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_FALSE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_TRUE == pstT->bHasBackfill)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "already backfilled, cannot go back");
  }
  dao_sv_init(&stDrop);
  dao_arg_list(pstArgs, "cards", &stDrop);
  if (NULL != pcCard)
  {
    (void)dao_sv_push(&stDrop, pcCard);
  }
  pstEv = dao_json_new_obj();
  if (DAO_FLOW_BOTTOM_UP == pstT->eFlow)
  {
    if ((0u == stDrop.uLen) && (NULL == pcLayer))
    {
      dao_sv_free(&stDrop);
      dao_json_free(pstEv);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "bottom-up back requires card/cards or layer");
    }
    dao_jset_opt_str(pstEv, "layer", pcLayer);
    dao_jset_sv(pstEv, "remove", &stDrop);
    if (NULL != pcLayer)
    {
      dao_sv_st stNc;
      dao_sv_init(&stNc);
      (void)dao_sv_push(&stNc, pcLayer);
      dao_jset_sv(pstEv, "remove_nocard", &stNc);
      dao_sv_free(&stNc);
    }
  }
  else
  {
    dao_layer_et eL = (NULL != pcLayer) ? dao_layer_parse(pcLayer) : DAO_LAYER_NONE;
    if (DAO_LAYER_NONE == eL)
    {
      dao_sv_free(&stDrop);
      dao_json_free(pstEv);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "top-down back requires valid layer");
    }
    dao_jset_str(pstEv, "layer", dao_layer_zh(eL));
  }
  dao_jset_str(pstEv, "reason",
               (NULL != dao_arg_opt_str(pstArgs, "reason")) ? dao_arg_opt_str(pstArgs, "reason")
                                                            : "");
  eRc = dao_cctx_emit(pstC, "backed", pstT->pcId, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stDrop);
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_opt_str(pstOut, "back_to", pcLayer);
  dao_jset_sv(pstOut, "voided", &stDrop);
  dao_sv_free(&stDrop);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_reuse(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  const char *pcFromId = dao_arg_opt_str(pstArgs, "from_task");
  const dao_task_st *pstFrom = NULL;
  dao_copy_chain_req_st stCp;
  dao_sv_st stCards;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_TRUE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DAO_TASK_FIXED != pstT->eKind)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "innovative task cannot reuse previous chain");
  }
  if ((pstT->uStepsLen > 0u) || (pstT->uSideLen > 0u))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "selection already started, back first to reuse");
  }
  eRc = dao_arg_text(pstArgs, "reason", "reuse reason", pstC->pstCfg->stSession.uMinTextChars,
                     pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstFrom = (NULL != pcFromId) ? dao_state_find_task(pstC->pstState, pcFromId)
                               : dao_sess_last_chain(pstC->pstState, pstT->pcSubtask, pstT->pcPost);
  if ((NULL == pstFrom) || (DM_FALSE == pstFrom->bHasFinish))
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "no completed previous task to reuse");
  }
  stCp.pcTaskId = pstT->pcId;
  stCp.pstFrom = pstFrom;
  stCp.pcReason = dao_arg_opt_str(pstArgs, "reason");
  stCp.bRework = DM_FALSE;
  eRc = dao_sess_emit_copied_chain(pstC, &stCp, &stCards, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stCards);
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_str(pstOut, "reused_from", pstFrom->pcId);
  dao_jset_sv(pstOut, "chain", &stCards);
  dao_sv_free(&stCards);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_nocard(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  dao_layer_et eLayer = DAO_LAYER_NONE;
  dao_kvlist_st stRej;
  dao_layer_gate_res_st stGate;
  dao_sb_st stJudgId;
  dao_sv_st stAutoSkip;
  bool_t bNeedApproval = DM_FALSE;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_TRUE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eLayer = (DAO_FLOW_BOTTOM_UP == pstT->eFlow) ? dao_layer_parse(dao_arg_opt_str(pstArgs, "layer"))
                                               : dao_sess_current_layer(pstT);
  if ((DAO_LAYER_SHU != eLayer) && (DAO_LAYER_QI != eLayer))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "nocard only allowed for 术/器 layers; use dao_report_gap for 道/法");
  }
  dao_kv_init(&stRej);
  dao_arg_card_map(pstArgs, "rejected", &stRej);
  eRc = dao_gate_check_nocard_gate1(pstC, pstT, eLayer, &stRej, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_kv_free(&stRej);
    return eRc;
  }
  dao_sb_init(&stJudgId);
  dao_sv_init(&stAutoSkip);
  dao_gate_eval_layer_approval(pstC, pstT, eLayer, DM_TRUE, &stGate);
  if ((DM_TRUE == stGate.bHighMatch) || (DM_TRUE == stGate.bPrevUsed) ||
      (DM_TRUE == stGate.bMisuseLimit))
  {
    dao__gate_judg_st stG;
    memset(&stG, 0, sizeof(stG));
    stG.pcKind = "\xe6\x97\xa0\xe5\x8d\xa1\xe6\x89\xa7\xe8\xa1\x8c\xe5\x90\x8c\xe6\x84\x8f";
    if (DM_TRUE == stGate.bMisuseLimit)
    {
      stG.pcNote = "nocard approval required (recent misuse count reached threshold)";
    }
    else if (DM_TRUE == stGate.bHighMatch)
    {
      stG.pcNote = "nocard approval required (high-match card exists)";
    }
    else
    {
      stG.pcNote = "nocard approval required (previous same subtask used card at layer)";
    }
    stG.eLayer = eLayer;
    stG.pcTopCard = (stGate.stTopCard.uLen > 0u) ? stGate.stTopCard.pcData : NULL;
    stG.dTopMatch = stGate.dTopMatch;
    eRc = dao__open_gate_judgment(pstC, pstT, &stG, &stJudgId, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_kv_free(&stRej);
      dao_layer_gate_res_free(&stGate);
      dao_sb_free(&stJudgId);
      dao_sv_free(&stAutoSkip);
      return eRc;
    }
    bNeedApproval = DM_TRUE;
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "layer", dao_layer_zh(eLayer));
  dao_jset_str(pstEv, "how", "\xe6\x97\xa0\xe5\x8d\xa1\xe6\x89\xa7\xe8\xa1\x8c");
  dao_jset_kv(pstEv, "rejected", &stRej);
  dao_jset_opt_str(pstEv, "approval", (DM_TRUE == bNeedApproval) ? stJudgId.pcData : NULL);
  eRc = dao_cctx_emit(pstC, "nocard", pstT->pcId, pstEv, pstErr);
  dao_json_free(pstEv);
  dao_kv_free(&stRej);
  if (DAO_ERR_OK != eRc)
  {
    dao_layer_gate_res_free(&stGate);
    dao_sb_free(&stJudgId);
    dao_sv_free(&stAutoSkip);
    return eRc;
  }
  if ((DM_FALSE == bNeedApproval) && (DAO_LAYER_SHU == eLayer))
  {
    eRc = dao_sess_emit_auto_skips_after(pstC, pstT, eLayer, &stAutoSkip, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_layer_gate_res_free(&stGate);
      dao_sb_free(&stJudgId);
      dao_sv_free(&stAutoSkip);
      return eRc;
    }
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_str(pstOut, "layer", dao_layer_zh(eLayer));
  dao_jset_bool(pstOut, "need_approval", bNeedApproval);
  dao_jset_bool(pstOut, "judgment_opened", bNeedApproval);
  dao_jset_bool(pstOut, "prev_used", stGate.bPrevUsed);
  dao_jset_bool(pstOut, "misuse_limit", stGate.bMisuseLimit);
  dao_jset_opt_str(pstOut, "judgment", (DM_TRUE == bNeedApproval) ? stJudgId.pcData : NULL);
  dao_jset_num(pstOut, "top_match", stGate.dTopMatch);
  dao_jset_opt_str(pstOut, "top_card",
                   (stGate.stTopCard.uLen > 0u) ? stGate.stTopCard.pcData : NULL);
  dao_jset_sv(pstOut, "auto_skipped", &stAutoSkip);
  dao_layer_gate_res_free(&stGate);
  dao_sb_free(&stJudgId);
  dao_sv_free(&stAutoSkip);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

#define DAO__GAP_USER_QUOTES_MAX_CHARS 1500u

static bool_t dao__is_ascii_alnum(dm_in unsigned char u8Ch)
{
  return (((u8Ch >= (unsigned char)'A') && (u8Ch <= (unsigned char)'Z')) ||
          ((u8Ch >= (unsigned char)'a') && (u8Ch <= (unsigned char)'z')) ||
          ((u8Ch >= (unsigned char)'0') && (u8Ch <= (unsigned char)'9')))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_ascii_word(dm_in unsigned char u8Ch)
{
  return ((DM_TRUE == dao__is_ascii_alnum(u8Ch)) || ((unsigned char)'_' == u8Ch)) ? DM_TRUE
                                                                                  : DM_FALSE;
}

static bool_t dao__is_ascii_upper_alnum(dm_in unsigned char u8Ch)
{
  return (((u8Ch >= (unsigned char)'A') && (u8Ch <= (unsigned char)'Z')) ||
          ((u8Ch >= (unsigned char)'0') && (u8Ch <= (unsigned char)'9')))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_ascii_space(dm_in unsigned char u8Ch)
{
  return (((unsigned char)' ' == u8Ch) || ((unsigned char)'\t' == u8Ch) ||
          ((unsigned char)'\r' == u8Ch) || ((unsigned char)'\n' == u8Ch) ||
          ((unsigned char)'\v' == u8Ch) || ((unsigned char)'\f' == u8Ch))
             ? DM_TRUE
             : DM_FALSE;
}

static unsigned char dao__ascii_tolower(dm_in unsigned char u8Ch)
{
  if ((u8Ch >= (unsigned char)'A') && (u8Ch <= (unsigned char)'Z'))
  {
    return (unsigned char)(u8Ch + ((unsigned char)'a' - (unsigned char)'A'));
  }
  return u8Ch;
}

static bool_t dao__ci_prefix(dm_in const char *pcStr, dm_in const char *pcLit)
{
  size_t uI = 0u;

  while ('\0' != pcLit[uI])
  {
    if (dao__ascii_tolower((unsigned char)pcStr[uI]) !=
        dao__ascii_tolower((unsigned char)pcLit[uI]))
    {
      return DM_FALSE;
    }
    uI++;
  }
  return DM_TRUE;
}

static bool_t dao__ci_contains_redacted(dm_in const char *pcVal, dm_in size_t uValLen)
{
  static const char s_acTag[] = "redacted";
  const size_t uTagLen = sizeof(s_acTag) - 1u;
  size_t uI = 0u;

  if ((NULL == pcVal) || (uValLen < uTagLen))
  {
    return DM_FALSE;
  }
  for (uI = 0u; (uI + uTagLen) <= uValLen; uI++)
  {
    size_t uJ = 0u;
    bool_t bMatch = DM_TRUE;
    for (uJ = 0u; uJ < uTagLen; uJ++)
    {
      if (dao__ascii_tolower((unsigned char)pcVal[uI + uJ]) != (unsigned char)s_acTag[uJ])
      {
        bMatch = DM_FALSE;
        break;
      }
    }
    if (DM_TRUE == bMatch)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__text_has_unredacted_secret(dm_in const char *pcText)
{
  static const char *const s_apcSecretKeys[] = {"access_token", "password", "passwd", "api_key",
                                                "apikey",       "secret",   "token"};
  static const char *const s_apcHighEntropy[] = {"ghp" "_", "gho" "_", "glpat" "-"};
  size_t uLen = 0u;
  size_t uI = 0u;

  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcText);
  for (uI = 0u; uI < uLen; uI++)
  {
    const char *pcCur = pcText + uI;
    bool_t bPreBound =
        ((0u == uI) || (DM_FALSE == dao__is_ascii_word((unsigned char)pcText[uI - 1u]))) ? DM_TRUE
                                                                                         : DM_FALSE;

    /* 1a. PEM private key header */
    if (((uLen - uI) >= 11u) && (0 == strncmp(pcCur, "-----" "BEGIN ", 11u)))
    {
      return DM_TRUE;
    }

    if (DM_TRUE == bPreBound)
    {
      /* 1b. sk- followed by >= 12 [A-Za-z0-9_-] */
      if (((uLen - uI) >= 15u) && (0 == strncmp(pcCur, "sk" "-", 3u)))
      {
        size_t uCnt = 0u;
        while ((uI + 3u + uCnt) < uLen)
        {
          unsigned char u8Ch = (unsigned char)pcCur[3u + uCnt];
          if ((DM_TRUE == dao__is_ascii_word(u8Ch)) || ((unsigned char)'-' == u8Ch))
          {
            uCnt++;
          }
          else
          {
            break;
          }
        }
        if ((uCnt >= 12u) && (DM_FALSE == dao__ci_contains_redacted(pcCur + 3u, uCnt)))
        {
          return DM_TRUE;
        }
      }

      /* 1c. ghp_ / gho_ / glpat- followed by >= 8 [A-Za-z0-9_-] */
      {
        size_t uP = 0u;
        for (uP = 0u; uP < (sizeof(s_apcHighEntropy) / sizeof(s_apcHighEntropy[0])); uP++)
        {
          size_t uPl = strlen(s_apcHighEntropy[uP]);
          if (((uLen - uI) >= (uPl + 8u)) && (0 == strncmp(pcCur, s_apcHighEntropy[uP], uPl)))
          {
            size_t uCnt = 0u;
            while ((uI + uPl + uCnt) < uLen)
            {
              unsigned char u8Ch = (unsigned char)pcCur[uPl + uCnt];
              if ((DM_TRUE == dao__is_ascii_word(u8Ch)) || ((unsigned char)'-' == u8Ch))
              {
                uCnt++;
              }
              else
              {
                break;
              }
            }
            if ((uCnt >= 8u) && (DM_FALSE == dao__ci_contains_redacted(pcCur + uPl, uCnt)))
            {
              return DM_TRUE;
            }
          }
        }
      }

      /* 1d. AKIA followed by >= 12 [A-Z0-9] */
      if (((uLen - uI) >= 16u) && (0 == strncmp(pcCur, "AK" "IA", 4u)))
      {
        size_t uCnt = 0u;
        while (((uI + 4u + uCnt) < uLen) &&
               (DM_TRUE == dao__is_ascii_upper_alnum((unsigned char)pcCur[4u + uCnt])))
        {
          uCnt++;
        }
        if ((uCnt >= 12u) && (DM_FALSE == dao__ci_contains_redacted(pcCur + 4u, uCnt)))
        {
          return DM_TRUE;
        }
      }

      /* 2. Bearer <token> (>= 16 non-whitespace chars, excluding [REDACTED]/<REDACTED>) */
      if (((uLen - uI) >= 7u) && (DM_TRUE == dao__ci_prefix(pcCur, "bearer")) &&
          ((' ' == pcCur[6]) || ('\t' == pcCur[6])))
      {
        size_t uPos = uI + 6u;
        size_t uValStart = 0u;
        size_t uValLen = 0u;
        while ((uPos < uLen) && ((' ' == pcText[uPos]) || ('\t' == pcText[uPos])))
        {
          uPos++;
        }
        uValStart = uPos;
        while (uPos < uLen)
        {
          unsigned char u8Ch = (unsigned char)pcText[uPos];
          if ((DM_TRUE == dao__is_ascii_space(u8Ch)) || ((unsigned char)'"' == u8Ch) ||
              ((unsigned char)'\'' == u8Ch) || ((unsigned char)',' == u8Ch) ||
              ((unsigned char)';' == u8Ch) || ((unsigned char)')' == u8Ch) ||
              ((unsigned char)'}' == u8Ch) || ((unsigned char)'`' == u8Ch))
          {
            break;
          }
          uPos++;
        }
        uValLen = uPos - uValStart;
        if ((uValLen >= 16u) &&
            (DM_FALSE == dao__ci_contains_redacted(pcText + uValStart, uValLen)))
        {
          return DM_TRUE;
        }
      }

      /* 3. Key=value / Key:value with strict pre/post boundary (P2-2) */
      {
        size_t uK = 0u;
        for (uK = 0u; uK < (sizeof(s_apcSecretKeys) / sizeof(s_apcSecretKeys[0])); uK++)
        {
          size_t uKl = strlen(s_apcSecretKeys[uK]);
          if (((uLen - uI) > uKl) && (DM_TRUE == dao__ci_prefix(pcCur, s_apcSecretKeys[uK])))
          {
            size_t uPos = uI + uKl;
            if ((uI > 0u) && (('"' == pcText[uI - 1u]) || ('\'' == pcText[uI - 1u])) &&
                (uPos < uLen) && (pcText[uPos] == pcText[uI - 1u]))
            {
              uPos++;
            }
            while ((uPos < uLen) && ((' ' == pcText[uPos]) || ('\t' == pcText[uPos])))
            {
              uPos++;
            }
            if ((uPos < uLen) && (('=' == pcText[uPos]) || (':' == pcText[uPos])))
            {
              char cQuote = '\0';
              size_t uValStart = 0u;
              size_t uValLen = 0u;
              size_t uNonSpace = 0u;
              uPos++;
              while ((uPos < uLen) && ((' ' == pcText[uPos]) || ('\t' == pcText[uPos])))
              {
                uPos++;
              }
              if ((uPos < uLen) && (('"' == pcText[uPos]) || ('\'' == pcText[uPos])))
              {
                cQuote = pcText[uPos];
                uPos++;
              }
              uValStart = uPos;
              while (uPos < uLen)
              {
                unsigned char u8Ch = (unsigned char)pcText[uPos];
                if ('\0' != cQuote)
                {
                  if ((cQuote == pcText[uPos]) || ('\r' == pcText[uPos]) || ('\n' == pcText[uPos]))
                  {
                    break;
                  }
                  if (DM_FALSE == dao__is_ascii_space(u8Ch))
                  {
                    uNonSpace++;
                  }
                }
                else
                {
                  if ((DM_TRUE == dao__is_ascii_space(u8Ch)) || ((unsigned char)',' == u8Ch) ||
                      ((unsigned char)';' == u8Ch) || ((unsigned char)')' == u8Ch) ||
                      ((unsigned char)'}' == u8Ch) || ((unsigned char)'"' == u8Ch) ||
                      ((unsigned char)'\'' == u8Ch) || ((unsigned char)'`' == u8Ch))
                  {
                    break;
                  }
                  uNonSpace++;
                }
                uPos++;
              }
              uValLen = uPos - uValStart;
              if ((uNonSpace >= 8u) &&
                  (DM_FALSE == dao__ci_contains_redacted(pcText + uValStart, uValLen)))
              {
                return DM_TRUE;
              }
            }
          }
        }
      }
    }
  }
  return DM_FALSE;
}

dao_err_code_et dao_eng_report_gap(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                   dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcKind = dao_arg_opt_str(pstArgs, "kind");
  const char *pcTaskId = dao_arg_opt_str(pstArgs, "task");
  const char *pcSourceChat = dao_arg_opt_str(pstArgs, "source_chat");
  const char *pcEvidence = dao_arg_opt_str(pstArgs, "evidence");
  const char *pcBoundary = dao_arg_opt_str(pstArgs, "boundary");
  const char *pcUserQuotes = dao_arg_opt_str(pstArgs, "user_quotes");
  const dao_task_st *pstT =
      (NULL != pcTaskId) ? dao_state_find_task(pstC->pstState, pcTaskId) : NULL;
  dao_sb_st stGapId;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstAntiAdv = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bHold = DM_FALSE;

  if ((NULL != pcTaskId) && (NULL == pstT) &&
      ((NULL == pstC->pcOriginDevice) || ('\0' == pstC->pcOriginDevice[0])))
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "task not found: %s", pcTaskId);
  }
  if ((NULL != pcUserQuotes) && ('\0' != pcUserQuotes[0]))
  {
    if (dao_utf8_char_count(pcUserQuotes) > DAO__GAP_USER_QUOTES_MAX_CHARS)
    {
      return dao_err_set(
          pstErr, DAO_ERR_ARGS,
          "user_quotes exceeds %u UTF-8 chars; persist full transcript to whiteboard .md and pass "
          "excerpt + path",
          (unsigned)DAO__GAP_USER_QUOTES_MAX_CHARS);
    }
    if (DM_TRUE == dao__text_has_unredacted_secret(pcUserQuotes))
    {
      return dao_err_set(
          pstErr, DAO_ERR_ARGS,
          "user_quotes contains unredacted secret/token; replace with [REDACTED] before reporting");
    }
  }
  if (NULL == pcKind)
  {
    pcKind = "\xe7\xbc\xba\xe5\x8d\xa1";
  }
  dao_sb_init(&stGapId);
  (void)dao_cctx_new_id(pstC, "G", &stGapId);
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "id", stGapId.pcData);
  dao_jset_opt_str(pstEv, "task", pcTaskId);
  dao_jset_str(pstEv, "kind", pcKind);
  dao_jset_str(pstEv, "note",
               (NULL != dao_arg_opt_str(pstArgs, "note")) ? dao_arg_opt_str(pstArgs, "note") : "");
  if ((NULL != pcSourceChat) && ('\0' != pcSourceChat[0]))
  {
    dao_jset_str(pstEv, "source_chat", pcSourceChat);
  }
  if ((NULL != pcEvidence) && ('\0' != pcEvidence[0]))
  {
    dao_jset_str(pstEv, "evidence", pcEvidence);
  }
  if ((NULL != pcBoundary) && ('\0' != pcBoundary[0]))
  {
    dao_jset_str(pstEv, "boundary", pcBoundary);
  }
  if ((NULL != pcUserQuotes) && ('\0' != pcUserQuotes[0]))
  {
    dao_jset_str(pstEv, "user_quotes", pcUserQuotes);
  }
  if ((NULL != pstC->pcOriginDevice) && ('\0' != pstC->pcOriginDevice[0]))
  {
    dao_jset_str(pstEv, "origin_device", pstC->pcOriginDevice);
  }

  {
    const char *pcCard = NULL;
    const char *pcGoal = NULL;

    if (0 == strcmp(pcKind, "\xe8\x83\xbd\xe5\x8a\x9b\xe7\xbc\xba\xe5\x8f\xa3"))
    {
      const dao_card_st *pstCard = NULL;
      eRc = dao_arg_req_str(pstArgs, "card", "card", &pcCard, pstErr);
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao_arg_text(pstArgs, "step", "step", 2u, pstErr);
      }
      if (DAO_ERR_OK == eRc)
      {
        pstCard = dao_lib_get(pstC->pstLib, pcCard);
        if (NULL == pstCard)
        {
          eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s", pcCard);
        }
      }
      if (DAO_ERR_OK != eRc)
      {
        dao_json_free(pstEv);
        dao_sb_free(&stGapId);
        return eRc;
      }
      pcGoal = dao_arg_opt_str(pstArgs, "goal");
      if (((NULL == pcGoal) || ('\0' == pcGoal[0])) && (NULL != pstT))
      {
        pcGoal = pstT->pcGoal;
      }
      dao_jset_str(pstEv, "layer", dao_layer_zh(pstCard->eLayer));
      dao_jset_str(pstEv, "card", pcCard);
      dao_jset_str(pstEv, "step", dao_arg_opt_str(pstArgs, "step"));
      dao_jset_str(pstEv, "goal", (NULL != pcGoal) ? pcGoal : "");
    }
    else
    {
      const char *pcL = dao_arg_opt_str(pstArgs, "layer");
      dao_layer_et eL = (NULL != pcL)
                            ? dao_layer_parse(pcL)
                            : ((NULL != pstT) ? dao_sess_current_layer(pstT) : DAO_LAYER_NONE);
      pcGoal = dao_arg_opt_str(pstArgs, "goal");
      pcCard = dao_arg_opt_str(pstArgs, "card");
      if (DAO_LAYER_NONE == eL)
      {
        dao_json_free(pstEv);
        dao_sb_free(&stGapId);
        return dao_err_set(pstErr, DAO_ERR_ARGS, "missing valid layer for gap");
      }
      if (((NULL == pcGoal) || ('\0' == pcGoal[0])) && (NULL != pstT))
      {
        pcGoal = pstT->pcGoal;
      }
      if ((NULL == pcGoal) || ('\0' == pcGoal[0]))
      {
        dao_json_free(pstEv);
        dao_sb_free(&stGapId);
        return dao_err_set(pstErr, DAO_ERR_ARGS, "missing goal for gap");
      }
      if ((NULL != pstT) && ((DAO_LAYER_DAO == eL) || (DAO_LAYER_FA == eL)))
      {
        bHold = DM_TRUE;
      }
      dao_jset_str(pstEv, "layer", dao_layer_zh(eL));
      if ((NULL != pcCard) && ('\0' != pcCard[0]))
      {
        dao_jset_str(pstEv, "card", pcCard);
      }
      dao_jset_str(pstEv, "goal", pcGoal);
      dao_jset_bool(pstEv, "hold", bHold);
    }
    eRc = dao_anti_overfit_check_gap(pstC, pstArgs, pcKind, &pstAntiAdv, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_json_free(pstAntiAdv);
      dao_json_free(pstEv);
      dao_sb_free(&stGapId);
      return eRc;
    }
    eRc = dao_cctx_emit(pstC, "gap_reported", pcTaskId, pstEv, pstErr);
    dao_json_free(pstEv);
    if (DAO_ERR_OK != eRc)
    {
      dao_json_free(pstAntiAdv);
      dao_sb_free(&stGapId);
      return eRc;
    }
    if (DM_TRUE == bHold)
    {
      dao_json_st *pstSubj = dao_json_new_obj();
      dao_json_st *pstDef = dao_json_new_obj();
      dao_sb_st stSrc;
      dao_sb_st stJid;
      dao_open_judg_req_st stJr;
      dao_sb_init(&stSrc);
      dao_sb_init(&stJid);
      (void)dao_sb_appendf(&stSrc, "gap:%s", stGapId.pcData);
      dao_jset_str(pstSubj, "source", stSrc.pcData);
      dao_jset_str(pstSubj, "gap", stGapId.pcData);
      dao_jset_str(pstDef, "level", "\xe4\xb8\xad");
      memset(&stJr, 0, sizeof(stJr));
      stJr.pcKind = "\xe7\xbc\xba\xe5\x8d\xa1\xe7\xad\x89\xe7\xba\xa7";
      stJr.pcTask = pcTaskId;
      stJr.pstSubject = pstSubj;
      stJr.pstDefault = pstDef;
      stJr.pcNote = "determine gap level";
      (void)dao_review_open_judgment(pstC, &stJr, &stJid, pstErr);
      dao_sb_free(&stSrc);
      dao_sb_free(&stJid);
      dao_json_free(pstSubj);
      dao_json_free(pstDef);
    }
    pstOut = dao_json_new_obj();
    dao_jset_str(pstOut, "gap", stGapId.pcData);
    dao_jset_str(pstOut, "kind", pcKind);
    dao_jset_bool(pstOut, "hold", bHold);
    if ((NULL != pcCard) && ('\0' != pcCard[0]))
    {
      dao_jset_str(pstOut, "card", pcCard);
    }
    if ((NULL != pcGoal) && ('\0' != pcGoal[0]))
    {
      dao_jset_str(pstOut, "goal", pcGoal);
    }
    if ((NULL != pcSourceChat) && ('\0' != pcSourceChat[0]))
    {
      dao_jset_str(pstOut, "source_chat", pcSourceChat);
    }
    if ((NULL != pcEvidence) && ('\0' != pcEvidence[0]))
    {
      dao_jset_str(pstOut, "evidence", pcEvidence);
    }
    if ((NULL != pcBoundary) && ('\0' != pcBoundary[0]))
    {
      dao_jset_str(pstOut, "boundary", pcBoundary);
    }
    if ((NULL != pcUserQuotes) && ('\0' != pcUserQuotes[0]))
    {
      dao_jset_str(pstOut, "user_quotes", pcUserQuotes);
    }
    else if ((NULL != pcSourceChat) && ('\0' != pcSourceChat[0]))
    {
      dao_jset_str(pstOut, "warning",
                   "source_chat is set without user_quotes; attach verbatim user quotes (<=1500 "
                   "chars, [REDACTED]) or N/A for pure technical discovery");
    }
    if ((NULL != pstC->pcOriginDevice) && ('\0' != pstC->pcOriginDevice[0]))
    {
      dao_jset_str(pstOut, "origin_device", pstC->pcOriginDevice);
    }
    if (NULL != pstAntiAdv)
    {
      (void)dao_json_obj_set(pstOut, "anti_overfit_advisory", pstAntiAdv);
      pstAntiAdv = NULL;
    }
  }
  dao_sb_free(&stGapId);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 回填与交回（Bucket A-6 指纹绑定 + Bucket A-7 阶段必选卡 + 固定类一步交回）
 * ========================================================================== */

static dao_err_code_et dao__build_file_refs(dm_io dao_call_ctx_st *pstC,
                                            dm_in const dao_sv_st *pstPaths,
                                            dm_in const char *pcLabel, dm_out dao_json_st **ppstArr,
                                            dm_out dao_error_st *pstErr)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstPaths->uLen; uIdx++)
  {
    dao_sb_st stAbs;
    char acSha[13];
    dao_json_st *pstItem = NULL;
    dao_err_code_et eRc = DAO_ERR_OK;

    dao_sb_init(&stAbs);
    (void)dao_cctx_resolve(pstC, pstPaths->ppcItems[uIdx], &stAbs);
    if (DM_FALSE == dao_plat_path_is_file(stAbs.pcData))
    {
      dao_sb_free(&stAbs);
      dao_json_free(pstArr);
      return dao_err_set(pstErr, DAO_ERR_GATE, "%s file does not exist: %s", pcLabel,
                         pstPaths->ppcItems[uIdx]);
    }
    eRc = dao_cctx_fingerprint(pstC, stAbs.pcData, acSha, pstErr);
    dao_sb_free(&stAbs);
    if (DAO_ERR_OK != eRc)
    {
      dao_json_free(pstArr);
      return eRc;
    }
    pstItem = dao_json_new_obj();
    dao_jset_str(pstItem, "path", pstPaths->ppcItems[uIdx]);
    dao_jset_str(pstItem, "sha", acSha);
    (void)dao_json_arr_push(pstArr, pstItem);
  }
  *ppstArr = pstArr;
  return DAO_ERR_OK;
}

static dao_err_code_et dao__check_required_stage_cards(dm_in const dao_call_ctx_st *pstC,
                                                       dm_in const dao_task_st *pstT,
                                                       dm_out dao_error_st *pstErr)
{
  size_t uIdx = 0u;
  dao_sv_st stChosen;
  dao_sb_st stMissing;
  bool_t bHasMiss = DM_FALSE;

  if ((NULL == pstT->pcStage) || ('\0' == pstT->pcStage[0]))
  {
    return DAO_ERR_OK;
  }
  dao_sv_init(&stChosen);
  (void)dao_state_task_chosen_cards(pstT, &stChosen);
  dao_sb_init(&stMissing);

  for (uIdx = 0u; uIdx < pstC->pstCfg->stGate.uReqLen; uIdx++)
  {
    const dao_stage_cards_st *pstReq = &pstC->pstCfg->stGate.pstReqList[uIdx];
    size_t uK = 0u;
    if ((NULL == pstReq->pcStage) || (0 != strcmp(pstReq->pcStage, pstT->pcStage)))
    {
      continue;
    }
    for (uK = 0u; uK < pstReq->stCards.uLen; uK++)
    {
      const char *pcNeed = pstReq->stCards.ppcItems[uK];
      if (DM_FALSE == dao__sv_contains(&stChosen, pcNeed))
      {
        if (DM_TRUE == bHasMiss)
        {
          (void)dao_sb_append(&stMissing, ", ");
        }
        (void)dao_sb_append(&stMissing, pcNeed);
        bHasMiss = DM_TRUE;
      }
    }
  }
  dao_sv_free(&stChosen);
  if (DM_TRUE == bHasMiss)
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE, "stage %s missing required cards: %s", pstT->pcStage,
                      stMissing.pcData);
    dao_sb_free(&stMissing);
    return DAO_ERR_GATE;
  }
  dao_sb_free(&stMissing);
  return DAO_ERR_OK;
}

static bool_t dao__jstr_nonempty(dm_in const dao_json_st *pstV)
{
  const char *pcP = NULL;

  if ((NULL == pstV) || (DAO_JSON_STR != pstV->eType) || (NULL == pstV->u.pcStr))
  {
    return DM_FALSE;
  }
  for (pcP = pstV->u.pcStr; '\0' != *pcP; pcP++)
  {
    if ((' ' != *pcP) && ('\t' != *pcP) && ('\n' != *pcP) && ('\r' != *pcP))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__problem_obj_valid(dm_in const dao_json_st *pstObj)
{
  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType))
  {
    return DM_FALSE;
  }
  return dao__jstr_nonempty(dao_json_obj_get(pstObj, "phenomenon"));
}

static bool_t dao__problems_arr_valid(dm_in const dao_json_st *pstArr)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType) || (0u == pstArr->u.stArr.uLen))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    if (DM_FALSE == dao__problem_obj_valid(pstArr->u.stArr.ppstItems[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dao__attach_backfill_problems(dm_in const dao_json_st *pstProb,
                                          dm_in const dao_json_st *pstProbs,
                                          dm_io dao_json_st *pstData)
{
  if (DM_TRUE == dao__problem_obj_valid(pstProb))
  {
    (void)dao_json_obj_set(pstData, "problem", dao_st_jclone_opt(pstProb));
  }
  if (DM_TRUE == dao__problems_arr_valid(pstProbs))
  {
    (void)dao_json_obj_set(pstData, "problems", dao_st_jclone_opt(pstProbs));
    if (NULL == dao_json_obj_get(pstData, "problem"))
    {
      (void)dao_json_obj_set(pstData, "problem", dao_st_jclone_opt(pstProbs->u.stArr.ppstItems[0]));
    }
  }
  return;
}

static dao_json_st *dao__build_items_snapshot(dm_in const dao_call_ctx_st *pstC,
                                              dm_in const dao_task_st *pstT)
{
  dao_json_st *pstItems = dao_json_new_obj();
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uIdx];
    size_t uCnt = 0u;
    if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL == pstS->pcCard))
    {
      continue;
    }
    uCnt = (DM_TRUE == pstS->bHasItems)
               ? pstS->uItems
               : dao_sess_card_real_items(dao_lib_get(pstC->pstLib, pstS->pcCard));
    if (uCnt > 0u)
    {
      dao_jset_int(pstItems, pstS->pcCard, (int64)uCnt);
    }
  }
  return pstItems;
}

static dao_err_code_et dao__backfill_core(dm_io dao_call_ctx_st *pstC,
                                          dm_in const dao_task_st *pstT,
                                          dm_in const dao_json_st *pstArgs,
                                          dm_in const dao_sv_st *pstDefEv,
                                          dm_out dao_error_st *pstErr)
{
  const char *pcAch = dao_arg_opt_str(pstArgs, "achieved");
  const char *pcRes = dao_arg_opt_str(pstArgs, "result");
  const dao_json_st *pstChk = dao_json_obj_get(pstArgs, "checklist");
  const dao_json_st *pstProb = dao_json_obj_get(pstArgs, "problem");
  const dao_json_st *pstProbs = dao_json_obj_get(pstArgs, "problems");
  const dao_json_st *pstUpper = dao_json_obj_get(pstArgs, "upper");
  const dao_json_st *pstUsage = dao_json_obj_get(pstArgs, "usage");
  double dEff = 0.0;
  bool_t bHasEff = dao_arg_f64(pstArgs, "effect", &dEff);
  double dExit = 0.0;
  bool_t bQuick = ((DAO_TASK_FIXED == pstT->eKind) && (DM_TRUE == dao_arg_bool(pstArgs, "quick")) &&
                   (NULL == pstProb) && (NULL == pstProbs))
                      ? DM_TRUE
                      : DM_FALSE;
  bool_t bFixedFast = (((DAO_TASK_FIXED == pstT->eKind) && (NULL == pcAch) &&
                        (DM_TRUE == dao_arg_f64(pstArgs, "exit_code", &dExit))) ||
                       (DM_TRUE == bQuick))
                          ? DM_TRUE
                          : DM_FALSE;
  dao_sv_st stEvPaths;
  dao_kvlist_st stGateEv;
  dao_kvlist_st stGateWaive;
  dao_json_st *pstEvRefs = NULL;
  dao_json_st *pstData = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (DM_TRUE == pstT->bHasBackfill)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "task %s already backfilled", pstT->pcId);
  }
  if ((DAO_FLOW_BOTTOM_UP == pstT->eFlow) && (DM_FALSE == dao_sess_picked(pstC, pstT)))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "must select working cards before backfill");
  }
  if ((DAO_FLOW_TOP_DOWN == pstT->eFlow) && (DAO_LAYER_NONE != dao_sess_current_layer(pstT)))
  {
    dao_layer_et eMissing = dao_sess_current_layer(pstT);
    dao_sb_st stHint;
    dao_sb_init(&stHint);
    (void)dao_sb_appendf(&stHint,
                         "run: dao select-chain task=%s cards='[...]' or dao skip task=%s "
                         "layer=%s reason=\"...\"",
                         pstT->pcId, pstT->pcId, dao_layer_zh(eMissing));
    (void)dao_err_set(pstErr, DAO_ERR_GATE, "top-down selection incomplete: current layer is %s",
                      dao_layer_zh(eMissing));
    dao_err_set_hint(pstErr, stHint.pcData);
    dao_sb_free(&stHint);
    return DAO_ERR_GATE;
  }
  if (DM_TRUE == bFixedFast)
  {
    if (DM_TRUE == bQuick)
    {
      pcAch = (NULL != pcAch) ? pcAch : "\xe8\xbe\xbe\xe5\x88\xb0";
      pcRes = (NULL != pcRes) ? pcRes : "quick finish";
      if (DM_FALSE == bHasEff)
      {
        dEff = 5.0;
        bHasEff = DM_TRUE;
      }
    }
    else
    {
      pcAch = (0.0 == dExit) ? "\xe8\xbe\xbe\xe5\x88\xb0" : "\xe6\xb2\xa1\xe8\xbe\xbe\xe5\x88\xb0";
      pcRes = (NULL != pcRes) ? pcRes : ((0.0 == dExit) ? "exit_code=0" : "exit_code!=0");
      dEff = (0.0 == dExit) ? 5.0 : 2.0;
      bHasEff = DM_TRUE;
    }
  }
  else
  {
    if (NULL == pcAch)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "missing achieved");
    }
    if ((0 != strcmp(pcAch, "\xe8\xbe\xbe\xe5\x88\xb0")) &&
        (0 != strcmp(pcAch, "\xe9\x83\xa8\xe5\x88\x86")) &&
        (0 != strcmp(pcAch, "\xe6\xb2\xa1\xe8\xbe\xbe\xe5\x88\xb0")))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "achieved must be 达到/部分/没达到");
    }
    eRc = dao_arg_text(pstArgs, "result", "result", pstC->pstCfg->stSession.uMinTextChars, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    if ((DM_FALSE == bHasEff) || (dEff < 1.0) || (dEff > 5.0))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "effect must be integer 1..5");
    }
  }
  eRc = dao_gate_validate_backfill(pstC, pstT, pstArgs, bFixedFast, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  dao_sv_init(&stEvPaths);
  dao_kv_init(&stGateEv);
  dao_kv_init(&stGateWaive);
  dao_gate_extract_kv(pstArgs, &stGateEv, &stGateWaive);
  dao_arg_list(pstArgs, "evidence", &stEvPaths);
  if ((0u == stEvPaths.uLen) && (NULL != pstDefEv))
  {
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < pstDefEv->uLen; uIdx++)
    {
      (void)dao_sv_push(&stEvPaths, pstDefEv->ppcItems[uIdx]);
    }
  }
  if ((0u == stEvPaths.uLen) && (DM_FALSE == bFixedFast) &&
      (DM_FALSE == dao_gate_task_has_valid_gate_proof(pstC, pstT, &stGateEv, &stGateWaive)))
  {
    dao_kv_free(&stGateWaive);
    dao_kv_free(&stGateEv);
    dao_sv_free(&stEvPaths);
    return dao_err_set(pstErr, DAO_ERR_GATE, "backfill requires at least one evidence file");
  }
  eRc = dao__build_file_refs(pstC, &stEvPaths, "evidence", &pstEvRefs, pstErr);
  dao_sv_free(&stEvPaths);
  if (DAO_ERR_OK != eRc)
  {
    dao_kv_free(&stGateWaive);
    dao_kv_free(&stGateEv);
    return eRc;
  }
  if (NULL == pstChk)
  {
    pstChk = dao_json_obj_get(pstArgs, "marks");
  }
  pstData = dao_json_new_obj();
  dao_jset_str(pstData, "achieved", pcAch);
  dao_jset_str(pstData, "result", (NULL != pcRes) ? pcRes : "");
  dao_jset_int(pstData, "effect", (int64)dEff);
  (void)dao_json_obj_set(pstData, "evidence", pstEvRefs);
  (void)dao_json_obj_set(pstData, "items", dao__build_items_snapshot(pstC, pstT));
  if (NULL != pstChk)
  {
    (void)dao_json_obj_set(pstData, "checklist", dao_gate_normalize_marks_obj(pstChk, pstC->pstLib));
  }
  if (NULL != dao_json_obj_get(pstArgs, "not_applicable"))
  {
    (void)dao_json_obj_set(
        pstData, "not_applicable",
        dao_gate_normalize_marks_obj(dao_json_obj_get(pstArgs, "not_applicable"), pstC->pstLib));
  }
  if ((NULL != pstUpper) && (DAO_JSON_OBJ == pstUpper->eType))
  {
    (void)dao_json_obj_set(pstData, "upper", dao_st_jclone_opt(pstUpper));
  }
  if (NULL != dao_json_obj_get(pstArgs, "methods"))
  {
    (void)dao_json_obj_set(pstData, "methods",
                           dao_st_jclone_opt(dao_json_obj_get(pstArgs, "methods")));
  }
  if (stGateEv.uLen > 0u)
  {
    dao_jset_kv(pstData, "gate_evidence", &stGateEv);
  }
  if (stGateWaive.uLen > 0u)
  {
    dao_jset_kv(pstData, "gate_waive", &stGateWaive);
  }
  dao_kv_free(&stGateWaive);
  dao_kv_free(&stGateEv);
  dao__attach_backfill_problems(pstProb, pstProbs, pstData);
  eRc = dao_cctx_emit(pstC, "backfilled", pstT->pcId, pstData, pstErr);
  dao_json_free(pstData);
  if ((DAO_ERR_OK == eRc) && (NULL != pstUsage) && (DAO_JSON_OBJ == pstUsage->eType))
  {
    eRc = dao_gate_emit_backfill_usage(pstC, pstT, pstUsage, pstErr);
  }
  return eRc;
}

dao_err_code_et dao_eng_backfill(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                 dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_TRUE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao__backfill_core(pstC, pstT, pstArgs, NULL, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_str(pstOut, "status", "\xe5\xbe\x85\xe4\xba\xa4\xe5\x9b\x9e");
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static void dao__extract_output_paths(dm_in const dao_json_st *pstArgs, dm_io dao_sv_st *pstPaths)
{
  const dao_json_st *pstArr = dao_json_obj_get(pstArgs, "outputs");
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    dao_arg_list(pstArgs, "outputs", pstPaths);
    return;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) && ('\0' != pstIt->u.pcStr[0]))
    {
      (void)dao_sv_push(pstPaths, pstIt->u.pcStr);
    }
    else if ((NULL != pstIt) && (DAO_JSON_OBJ == pstIt->eType))
    {
      const char *pcP = dao_st_jstr(pstIt, "path");
      if ((NULL != pcP) && ('\0' != pcP[0]))
      {
        (void)dao_sv_push(pstPaths, pcP);
      }
    }
  }
  return;
}

static void dao__finish_append_usage_notices(dm_in const dao_call_ctx_st *pstC,
                                             dm_in const dao_task_st *pstT,
                                             dm_in const dao_json_st *pstOutObj,
                                             dm_io dao_json_st *pstNotices)
{
  bool_t bHasProbeCtx =
      ((NULL != pstOutObj) && (NULL != dao_json_obj_get(pstOutObj, "context_zone"))) ? DM_TRUE
                                                                                     : DM_FALSE;
  bool_t bUnreported = DM_FALSE;
  dao_ctx_zone_et eZone = DAO_ZONE_GREEN;

  if ((NULL == pstT) || (NULL == pstNotices))
  {
    return;
  }
  bUnreported = ((DM_FALSE == bHasProbeCtx) && (0u == pstT->stUsage.u32CompactCount) &&
                 (0u == pstT->stUsage.u64CurrentContext) && (0u == pstT->stUsage.u64PeakContext))
                    ? DM_TRUE
                    : DM_FALSE;
  eZone = dao_probe_eval_zone(pstT->stUsage.u32CompactCount, pstT->stUsage.u64PeakContext,
                              (NULL != pstC) ? &pstC->pstCfg->stCtxHealth : NULL);
  if (DM_TRUE == bUnreported)
  {
    dao_sb_st stMsg;
    dao_sb_init(&stMsg);
    (void)dao_sb_appendf(
        &stMsg,
        "USAGE_UNREPORTED: 本任务尚未上报上下文水位，请补跑 dao usage-probe "
        "--task %s --apply",
        (NULL != pstT->pcId) ? pstT->pcId : "<T>");
    (void)dao_json_arr_push(pstNotices,
                            dao_json_new_str((NULL != stMsg.pcData) ? stMsg.pcData : ""));
    dao_sb_free(&stMsg);
  }
  if (DAO_ZONE_RED == eZone)
  {
    uint32 u32RComp = ((NULL != pstC) && (pstC->pstCfg->stCtxHealth.u32RedCompacts > 0u))
                          ? pstC->pstCfg->stCtxHealth.u32RedCompacts
                          : 5u;
    dao_sb_st stMsg;
    dao_sb_init(&stMsg);
    (void)dao_sb_appendf(
        &stMsg,
        "HANDOVER_RECOMMENDED: 上下文已累计压缩达红区(>=%u次)，"
        "请眼前最小活收口后写独立岗位交接单，由管理者自主调度同模型 0 压缩新会话接班",
        (unsigned)u32RComp);
    (void)dao_json_arr_push(pstNotices,
                            dao_json_new_str((NULL != stMsg.pcData) ? stMsg.pcData : ""));
    dao_sb_free(&stMsg);
  }
  return;
}

static dao_json_st *dao__finish_follow_ups(dm_io dao_call_ctx_st *pstC,
                                           dm_in const dao_task_st *pstFallbackTask,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_in const dao_finish_gates_st *pstGates,
                                           dm_io dao_json_st *pstOutObj)
{
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stFresh;
  dao_json_st *pstFollowUps = NULL;
  dao_json_st *pstNotices = dao_json_new_arr();
  dao_error_st stIgn;
  bool_t bCheckedUsage = DM_FALSE;

  (void)dao_json_obj_set(pstOutObj, "notices", pstNotices);
  dao_err_clear(&stIgn);
  memset(&stFresh, 0, sizeof(stFresh));
  if (DAO_ERR_OK == dao_records_load(pstC->pstStore, &stEvs, &stRep, &stIgn))
  {
    if (DAO_ERR_OK == dao_state_fold(&stEvs, &stFresh))
    {
      const dao_task_st *pstFT = dao_state_find_task(&stFresh, pstFallbackTask->pcId);
      if (NULL != pstFT)
      {
        bool_t bAttachedDelivery = DM_FALSE;
        dao_probe_auto_hook(pstC, pstFT, pstArgs, pstOutObj);
        dao_probe_reconcile_finish(pstC, pstFT, pstArgs, pstGates, pstOutObj);
        (void)dao_review_after_finish(pstC, pstFT, &pstFollowUps, &stIgn);
        dao__finish_append_usage_notices(pstC, pstFT, pstOutObj, pstNotices);
        if ((NULL != pstFollowUps) && (DAO_JSON_ARR == pstFollowUps->eType) &&
            (pstFollowUps->u.stArr.uLen > 0u))
        {
          dao_state_st stAfter;
          memset(&stAfter, 0, sizeof(stAfter));
          if (DAO_ERR_OK == dao_cctx_reload_state(pstC, &stAfter, &stIgn))
          {
            const dao_task_st *pstAT = dao_state_find_task(&stAfter, pstFallbackTask->pcId);
            if (NULL != pstAT)
            {
              dao_session_attach_delivery(pstC, &stAfter, pstAT, pstGates, pstOutObj);
              bAttachedDelivery = DM_TRUE;
            }
            dao_state_free(&stAfter);
          }
        }
        if (DM_FALSE == bAttachedDelivery)
        {
          dao_session_attach_delivery(pstC, &stFresh, pstFT, pstGates, pstOutObj);
        }
        bCheckedUsage = DM_TRUE;
      }
      dao_state_free(&stFresh);
    }
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);
  }
  if (DM_FALSE == bCheckedUsage)
  {
    dao_probe_auto_hook(pstC, pstFallbackTask, pstArgs, pstOutObj);
    dao_probe_reconcile_finish(pstC, pstFallbackTask, pstArgs, pstGates, pstOutObj);
    dao__finish_append_usage_notices(pstC, pstFallbackTask, pstOutObj, pstNotices);
    dao_session_attach_delivery(pstC, pstC->pstState, pstFallbackTask, pstGates, pstOutObj);
  }
  return (NULL != pstFollowUps) ? pstFollowUps : dao_json_new_arr();
}

dao_err_code_et dao_eng_finish(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  const char *pcNoOut = dao_arg_opt_str(pstArgs, "no_output_reason");
  dao_sv_st stOutPaths;
  dao_finish_gates_st stGates;
  dao_json_st *pstOutRefs = NULL;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstFollowUps = NULL;
  dao_sv_st stGateNotices;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bMerged = DM_FALSE;

  dao_sv_init(&stGateNotices);

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_TRUE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  /* Bucket A-7: 阶段必选卡强检 */
  eRc = dao__check_required_stage_cards(pstC, pstT, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  bMerged = (DM_FALSE == pstT->bHasBackfill) ? DM_TRUE : DM_FALSE;
  if ((DM_TRUE == bMerged) && (DM_FALSE == dao_arg_has(pstArgs, "achieved")) &&
      !((DAO_TASK_FIXED == pstT->eKind) &&
        ((DM_TRUE == dao_arg_has(pstArgs, "exit_code")) ||
         (DM_TRUE == dao_arg_bool(pstArgs, "quick")))))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "task %s not backfilled yet (provide achieved or exit_code/quick for fixed)",
                      pstT->pcId);
    dao_err_set_hint(pstErr,
                     "example: dao finish task=<T> --quick --outputs <file> --result 'done'");
    return DAO_ERR_GATE;
  }
  /* W-EVO E1: 卡片 gates 门禁证据/豁免强检（在落盘任何事件前阻断） */
  eRc = dao_gate_check_finish_gates(pstC, pstT, pstArgs, &stGates, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stGateNotices);
    dao_kv_free(&stGates.stEvidence);
    dao_kv_free(&stGates.stWaive);
    return eRc;
  }
  dao_sv_init(&stOutPaths);
  dao__extract_output_paths(pstArgs, &stOutPaths);
  if ((0u == stOutPaths.uLen) && (NULL == pcNoOut))
  {
    dao_sv_free(&stOutPaths);
    dao_kv_free(&stGates.stEvidence);
    dao_kv_free(&stGates.stWaive);
    return dao_err_set(pstErr, DAO_ERR_GATE, "finish requires outputs[] or no_output_reason");
  }
  eRc = dao__build_file_refs(pstC, &stOutPaths, "output", &pstOutRefs, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stOutPaths);
    dao_kv_free(&stGates.stEvidence);
    dao_kv_free(&stGates.stWaive);
    return eRc;
  }
  /* 锁 3（R-2）：严门禁与矛盾声明前置硬拦截（在 dao__backfill_core 落账之前阻断） */
  eRc = dao_gate_check_finish_hard_consistency(pstC, pstT, pstArgs, &stGates, &stOutPaths,
                                               &stGateNotices, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stOutPaths);
    dao_sv_free(&stGateNotices);
    dao_json_free(pstOutRefs);
    dao_kv_free(&stGates.stEvidence);
    dao_kv_free(&stGates.stWaive);
    return eRc;
  }
  /* DAO-142 Gate 4b：合入/发版/清理交账前硬验 worktree 清理闭环（普通任务仅发 notices 预警） */
  eRc = dao_code_gates_check_finish(pstC, pstT, pstArgs, &stGateNotices, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stOutPaths);
    dao_sv_free(&stGateNotices);
    dao_json_free(pstOutRefs);
    dao_kv_free(&stGates.stEvidence);
    dao_kv_free(&stGates.stWaive);
    return eRc;
  }
  /* DAO-097 关口 2：finish.outputs 全执行者防绕过硬拦截（在 dao__backfill_core 落账前阻断） */
  {
    const char *pcEscRef = dao_arg_opt_str(pstArgs, "escalation_ref");
    eRc = dao_rework_check_finish(pstC, pstT, &stOutPaths, pcEscRef, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_sv_free(&stOutPaths);
      dao_sv_free(&stGateNotices);
      dao_json_free(pstOutRefs);
      dao_kv_free(&stGates.stEvidence);
      dao_kv_free(&stGates.stWaive);
      return eRc;
    }
  }
  if (DM_TRUE == bMerged)
  {
    eRc = dao__backfill_core(pstC, pstT, pstArgs, &stOutPaths, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_sv_free(&stOutPaths);
      dao_sv_free(&stGateNotices);
      dao_json_free(pstOutRefs);
      dao_kv_free(&stGates.stEvidence);
      dao_kv_free(&stGates.stWaive);
      return eRc;
    }
  }
  dao_sv_free(&stOutPaths);
  pstEv = dao_json_new_obj();
  (void)dao_json_obj_set(pstEv, "outputs", pstOutRefs);
  dao_jset_opt_str(pstEv, "no_output_reason", pcNoOut);
  if (stGates.stEvidence.uLen > 0u)
  {
    dao_jset_kv(pstEv, "gate_evidence", &stGates.stEvidence);
  }
  if (stGates.stWaive.uLen > 0u)
  {
    dao_jset_kv(pstEv, "gate_waive", &stGates.stWaive);
  }
  if ('\0' != stGates.acCoverage[0])
  {
    dao_jset_str(pstEv, "coverage", stGates.acCoverage);
  }
  if ('\0' != stGates.acTier[0])
  {
    dao_jset_str(pstEv, "tier", stGates.acTier);
  }
  if ('\0' != stGates.acDoubles[0])
  {
    dao_jset_str(pstEv, "doubles", stGates.acDoubles);
  }
  {
    const char *pcFinEscRef = dao_arg_opt_str(pstArgs, "escalation_ref");
    if ((NULL != pcFinEscRef) && ('\0' != pcFinEscRef[0]))
    {
      dao_jset_str(pstEv, "escalation_ref", pcFinEscRef);
    }
  }
  eRc = dao_cctx_emit(pstC, "finished", pstT->pcId, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stGateNotices);
    dao_kv_free(&stGates.stEvidence);
    dao_kv_free(&stGates.stWaive);
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_str(pstOut, "status", "\xe5\xb7\xb2\xe5\xae\x8c\xe6\x88\x90");
  if (stGates.stEvidence.uLen > 0u)
  {
    dao_jset_kv(pstOut, "gate_evidence", &stGates.stEvidence);
  }
  if (stGates.stWaive.uLen > 0u)
  {
    dao_jset_kv(pstOut, "gate_waive", &stGates.stWaive);
  }
  if ('\0' != stGates.acCoverage[0])
  {
    dao_jset_str(pstOut, "coverage", stGates.acCoverage);
  }
  if ('\0' != stGates.acTier[0])
  {
    dao_jset_str(pstOut, "tier", stGates.acTier);
  }
  if ('\0' != stGates.acDoubles[0])
  {
    dao_jset_str(pstOut, "doubles", stGates.acDoubles);
  }
  {
    if (DM_TRUE == bMerged)
    {
      const dao_json_st *pstArgNa = dao_json_obj_get(pstArgs, "not_applicable");
      if (NULL != pstArgNa)
      {
        dao_json_st *pstNaNorm = dao_gate_normalize_marks_obj(pstArgNa, pstC->pstLib);
        if ((NULL != pstNaNorm) && (DAO_JSON_OBJ == pstNaNorm->eType) &&
            (pstNaNorm->u.stObj.uLen > 0u))
        {
          (void)dao_json_obj_set(pstOut, "not_applicable", pstNaNorm);
        }
        else
        {
          dao_json_free(pstNaNorm);
        }
      }
    }
    else if ((DM_TRUE == pstT->bHasBackfill) && (pstT->stBackfill.uNotAppLen > 0u))
    {
      (void)dao_json_obj_set(pstOut, "not_applicable",
                             dao_session_marks_to_json(pstT->stBackfill.pstNotApp,
                                                       pstT->stBackfill.uNotAppLen));
    }
  }
  pstFollowUps = dao__finish_follow_ups(pstC, pstT, pstArgs, &stGates, pstOut);
  dao_code_gates_append_notices(&stGateNotices, pstOut);
  dao_sv_free(&stGateNotices);
  dao_kv_free(&stGates.stEvidence);
  dao_kv_free(&stGates.stWaive);
  (void)dao_json_obj_set(pstOut, "follow_ups", pstFollowUps);
  {
    /* DAO-110/111/120: TOP1:合trunk前必过真机实数实图验收+测试禁伪造桩(兼容桩必审标报人)+QA一票否决 |
     *                  TOP2:双向防裸回—提审/遇阻/补发/关单及异步派活/打回/催办必显式唤醒(纯ACK带[no-wake]防乒乓)禁裸回IDLE */
    static const char s_acRedlineFooter[] =
        "TOP1:\xe5\x90\x88" "trunk\xe5\x89\x8d\xe5\xbf\x85\xe8\xbf\x87\xe7\x9c\x9f\xe6\x9c\xba"
        "\xe5\xae\x9e\xe6\x95\xb0\xe5\xae\x9e\xe5\x9b\xbe\xe9\xaa\x8c\xe6\x94\xb6+\xe6\xb5"
        "\x8b\xe8\xaf\x95\xe7\xa6\x81\xe4\xbc\xaa\xe9\x80\xa0\xe6\xa1\xa9(\xe5\x85\xbc\xe5"
        "\xae\xb9\xe6\xa1\xa9\xe5\xbf\x85\xe5\xae\xa1\xe6\xa0\x87\xe6\x8a\xa5\xe4\xba\xba)+QA"
        "\xe4\xb8\x80\xe7\xa5\xa8\xe5\x90\xa6\xe5\x86\xb3 | TOP2:\xe5\x8f\x8c\xe5\x90\x91\xe9"
        "\x98\xb2\xe8\xa3\xb8\xe5\x9b\x9e\xe2\x80\x94\xe6\x8f\x90\xe5\xae\xa1/\xe9\x81\x87"
        "\xe9\x98\xbb/\xe8\xa1\xa5\xe5\x8f\x91/\xe5\x85\xb3\xe5\x8d\x95\xe5\x8f\x8a\xe5\xbc"
        "\x82\xe6\xad\xa5\xe6\xb4\xbe\xe6\xb4\xbb/\xe6\x89\x93\xe5\x9b\x9e/\xe5\x82\xac\xe5"
        "\x8a\x9e\xe5\xbf\x85\xe6\x98\xbe\xe5\xbc\x8f\xe5\x94\xa4\xe9\x86\x92(\xe7\xba\xaf"
        "ACK\xe5\xb8\xa6[no-wake]\xe9\x98\xb2\xe4\xb9\x92\xe4\xb9\x93)\xe7\xa6\x81\xe8\xa3"
        "\xb8\xe5\x9b\x9e" "IDLE";
    dao_jset_str(pstOut, "redline_footer", s_acRedlineFooter);
  }
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_abandon(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_FALSE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_arg_text(pstArgs, "reason", "abandon reason", pstC->pstCfg->stSession.uMinTextChars,
                     pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "reason", dao_arg_opt_str(pstArgs, "reason"));
  eRc = dao_cctx_emit(pstC, "abandoned", pstT->pcId, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_str(pstOut, "status", "\xe5\xb7\xb2\xe6\x94\xbe\xe5\xbc\x83");
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_wait(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                             dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  eRc = dao_sess_check_own_open(pstC, pstT, DM_TRUE, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_TRUE == pstT->bHasBackfill)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "already backfilled, call dao_finish");
  }
  if (NULL != pstT->pcWaiting)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "task %s is already waiting on %s", pstT->pcId,
                       pstT->pcWaiting);
  }
  eRc =
      dao_arg_text(pstArgs, "upstream", "upstream", pstC->pstCfg->stSession.uMinTextChars, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "upstream", dao_arg_opt_str(pstArgs, "upstream"));
  dao_jset_opt_str(pstEv, "note", dao_arg_opt_str(pstArgs, "note"));
  eRc = dao_cctx_emit(pstC, "waiting", pstT->pcId, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_str(pstOut, "status", "\xe7\xad\x89\xe4\xb8\x8a\xe6\xb8\xb8");
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}
