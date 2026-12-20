/**
 ******************************************************************************
 * @file    dao_wall.c
 * @author  dao
 * @version 0.2.0
 * @brief   卡片墙（dao_cards）及供 /api/wall、/api/sheet 复用的完整视图聚合。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <stdlib.h> /* qsort */
#include <string.h> /* strcmp / strstr / memset */

static const char *dao__vis_str(dm_in uint8 u8Vis)
{
  if (1u == u8Vis)
  {
    return "protected";
  }
  if (2u == u8Vis)
  {
    return "private";
  }
  return "public";
}

static const char *dao__src_zh(dm_in const char *pcSrc)
{
  if (NULL == pcSrc)
  {
    return "";
  }
  if (0 == strcmp(pcSrc, "self"))
  {
    return "\xe8\x87\xaa\xe5\xa1\xab";
  }
  if (0 == strcmp(pcSrc, "qc"))
  {
    return "\xe8\xb4\xa8\xe6\xa3\x80";
  }
  if (0 == strcmp(pcSrc, "user"))
  {
    return "\xe7\x94\xa8\xe6\x88\xb7";
  }
  if (0 == strcmp(pcSrc, "meas"))
  {
    return "\xe6\xb5\x8b\xe9\x87\x8f";
  }
  if (0 == strcmp(pcSrc, "down"))
  {
    return "\xe4\xb8\x8b\xe6\xb8\xb8";
  }
  return pcSrc;
}

static const char *dao__task_missing_zh(dm_in const dao_call_ctx_st *pstC,
                                        dm_in const dao_task_st *pstT, dm_in int64 i64Now)
{
  int64 i64Lim = (int64)pstC->pstCfg->stSession.u64OverdueHours * 3600000LL;

  if (DM_FALSE == dao_state_task_is_open(pstT))
  {
    return NULL;
  }
  if (DM_TRUE == pstT->bHasBackfill)
  {
    return "\xe5\x9b\x9e\xe5\xa1\xab\xe4\xba\x86\xe6\xb2\xa1\xe4\xba\xa4\xe5\x9b\x9e";
  }
  if ((i64Now - pstT->i64Started) > i64Lim)
  {
    return "\xe5\xbc\x80\xe4\xba\x86\xe5\xbe\x88\xe4\xb9\x85\xe6\xb2\xa1\xe5\x9b\x9e\xe5\xa1\xab";
  }
  return NULL;
}

static dao_json_st *dao__dims_json(dm_in const double adDims[4])
{
  dao_json_st *pstD = dao_json_new_obj();

  dao_jset_num(pstD, "\xe6\x95\x88\xe6\x9e\x9c", adDims[0]);
  dao_jset_num(pstD, "\xe7\xa8\xb3\xe5\xae\x9a", adDims[1]);
  dao_jset_num(pstD, "\xe5\xa5\xbd\xe7\x94\xa8", adDims[2]);
  dao_jset_num(pstD, "\xe6\x88\x90\xe6\x9c\xac", adDims[3]);
  return pstD;
}

dao_err_code_et dao_eng_cards(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcLayer = dao_arg_opt_str(pstArgs, "layer");
  const char *pcDom = dao_arg_opt_str(pstArgs, "domain");
  const char *pcState = dao_arg_opt_str(pstArgs, "state");
  const char *pcQ = dao_arg_opt_str(pstArgs, "query");
  dao_layer_et eL = (NULL != pcLayer) ? dao_layer_parse(pcLayer) : DAO_LAYER_NONE;
  const dao_scores_st *pstScores = dao_cctx_scores(pstC);
  dao_json_st *pstOut = NULL;
  dao_json_st *pstArr = NULL;
  size_t uIdx = 0u;

  if ((NULL != pcLayer) && (DAO_LAYER_NONE == eL))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown layer: %s", pcLayer);
  }
  pstOut = dao_json_new_obj();
  pstArr = dao_json_new_arr();
  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstC->pstLib->pstCards[uIdx];
    const dao_card_score_st *pstSc = dao_scores_find(pstScores, pstCard->pcId);
    dao_json_st *pstRow = NULL;
    if ((DAO_LAYER_NONE != eL) && (pstCard->eLayer != eL))
    {
      continue;
    }
    if ((NULL != pcDom) && (0 != strcmp(dao_domain_zh(pstCard->u8Domain), pcDom)))
    {
      continue;
    }
    if ((NULL != pcState) &&
        ((NULL == pstSc) || (0 != strcmp(dao_card_grade_zh(pstSc->eState), pcState))))
    {
      continue;
    }
    if ((NULL != pcQ) && (NULL == strstr(pstCard->pcTitle, pcQ)) &&
        (NULL == strstr(pstCard->pcId, pcQ)))
    {
      continue;
    }
    pstRow = dao_session_card_summary(pstC, pstCard);
    dao_jset_int(pstRow, "children", (int64)dao_lib_children_count(pstC->pstLib, pstCard->pcId));
    dao_jset_sv(pstRow, "parent", &pstCard->stParents);
    dao_jset_str(pstRow, "visibility", dao__vis_str(pstCard->u8Visibility));
    if (NULL != pstSc)
    {
      (void)dao_json_obj_set(pstRow, "dims", dao__dims_json(pstSc->adDims));
      dao_jset_bool(pstRow, "severe", pstSc->bSevere);
      dao_jset_bool(pstRow, "long_unused", pstSc->bLongUnused);
    }
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  dao_jset_int(pstOut, "count", (int64)pstArr->u.stArr.uLen);
  (void)dao_json_obj_set(pstOut, "cards", pstArr);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

/* ==========================================================================
 * /api/wall：卡片墙、任务、各期汇总（episodes）与逐条问题归因（problems）
 * ========================================================================== */

typedef struct
{
  const char *pcEpisode;
  const char *pcStage;
  int iStageRank;
  int64 i64LastTs;
  size_t uTasks;
  size_t uFinished;
  size_t uOpen;
  size_t uMissing;
} dao__ep_agg_st;

static int dao__ep_cmp_desc(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao__ep_agg_st *pstA = (const dao__ep_agg_st *)pvA;
  const dao__ep_agg_st *pstB = (const dao__ep_agg_st *)pvB;

  if (pstA->i64LastTs > pstB->i64LastTs)
  {
    return -1;
  }
  if (pstA->i64LastTs < pstB->i64LastTs)
  {
    return 1;
  }
  return strcmp(pstB->pcEpisode, pstA->pcEpisode);
}

static dao_json_st *dao__wall_episodes_json(dm_in const dao_call_ctx_st *pstC, dm_in int64 i64Now)
{
  dao_json_st *pstArr = dao_json_new_arr();
  dao__ep_agg_st *pstEps = NULL;
  size_t uLen = 0u;
  size_t uCap = 0u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    size_t uE = 0u;
    dao__ep_agg_st *pstSlot = NULL;
    int64 i64Act = (pstT->i64LastActivity > 0) ? pstT->i64LastActivity : pstT->i64Started;

    if ((NULL == pstT->pcEpisode) || ('\0' == pstT->pcEpisode[0]))
    {
      continue;
    }
    for (uE = 0u; uE < uLen; uE++)
    {
      if (0 == strcmp(pstEps[uE].pcEpisode, pstT->pcEpisode))
      {
        pstSlot = &pstEps[uE];
        break;
      }
    }
    if (NULL == pstSlot)
    {
      if (uLen >= uCap)
      {
        size_t uNewCap = (0u == uCap) ? 16u : (uCap * 2u);
        dao__ep_agg_st *pstNew = (dao__ep_agg_st *)dao_mem_realloc(
            pstEps, uNewCap * sizeof(dao__ep_agg_st), DAO_MEM_TAG_SERVICE);
        if (NULL == pstNew)
        {
          break;
        }
        pstEps = pstNew;
        uCap = uNewCap;
      }
      pstSlot = &pstEps[uLen++];
      memset(pstSlot, 0, sizeof(*pstSlot));
      pstSlot->pcEpisode = pstT->pcEpisode;
      pstSlot->iStageRank = -1;
    }
    pstSlot->uTasks++;
    if (i64Act > pstSlot->i64LastTs)
    {
      pstSlot->i64LastTs = i64Act;
    }
    if ((NULL != pstT->pcStage) && ('\0' != pstT->pcStage[0]))
    {
      int iRank = dao_stage_rank(pstT->pcStage);
      if ((NULL == pstSlot->pcStage) || ((iRank < 99) && (iRank >= pstSlot->iStageRank)))
      {
        pstSlot->pcStage = pstT->pcStage;
        pstSlot->iStageRank = iRank;
      }
    }
    if (DM_TRUE == pstT->bHasFinish)
    {
      pstSlot->uFinished++;
    }
    else if (DM_TRUE == dao_state_task_is_open(pstT))
    {
      pstSlot->uOpen++;
      if (NULL != dao__task_missing_zh(pstC, pstT, i64Now))
      {
        pstSlot->uMissing++;
      }
    }
  }
  if (uLen > 1u)
  {
    qsort(pstEps, uLen, sizeof(dao__ep_agg_st), dao__ep_cmp_desc);
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    dao_json_st *pstRow = dao_json_new_obj();
    char acLast[32];
    dao_plat_format_local_time(pstEps[uIdx].i64LastTs, acLast, sizeof(acLast));
    dao_jset_str(pstRow, "episode", pstEps[uIdx].pcEpisode);
    dao_jset_opt_str(pstRow, "stage", pstEps[uIdx].pcStage);
    dao_jset_str(pstRow, "last", acLast);
    dao_jset_int(pstRow, "tasks", (int64)pstEps[uIdx].uTasks);
    dao_jset_int(pstRow, "finished", (int64)pstEps[uIdx].uFinished);
    dao_jset_int(pstRow, "open", (int64)pstEps[uIdx].uOpen);
    dao_jset_int(pstRow, "missing", (int64)pstEps[uIdx].uMissing);
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  dao_mem_free(pstEps);
  return pstArr;
}

static dao_json_st *dao__wall_problems_json(dm_in const dao_call_ctx_st *pstC)
{
  dao_json_st *pstArr = dao_json_new_arr();
  dao_attr_list_st stAtts;
  size_t uIdx = 0u;

  dao_prob_all_attributions(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stAtts);
  for (uIdx = 0u; uIdx < stAtts.uLen; uIdx++)
  {
    const dao_attribution_st *pstA = &stAtts.pstItems[uIdx];
    dao_json_st *pstRow = dao_json_new_obj();
    char acDate[32];

    dao_plat_format_local_time(pstA->i64At, acDate, sizeof(acDate));
    dao_jset_opt_str(pstRow, "task", pstA->pcTask);
    dao_jset_opt_str(pstRow, "card", pstA->pcCard);
    dao_jset_str(pstRow, "date", acDate);
    dao_jset_str(pstRow, "level", dao_prob_level_zh(pstA->eLevel));
    dao_jset_str(pstRow, "src", dao__src_zh(pstA->pcSrc));
    dao_jset_str(pstRow, "reason", dao_reason_zh(pstA->eReason));
    dao_jset_str(pstRow, "phenomenon", (NULL != pstA->pcPhenomenon) ? pstA->pcPhenomenon : "");
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  dao_prob_attr_list_free(&stAtts);
  return pstArr;
}

static size_t dao__count_open_problems(dm_in const dao_call_ctx_st *pstC)
{
  dao_problem_list_st stProbs;
  size_t uIdx = 0u;
  size_t uOpen = 0u;

  dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
  for (uIdx = 0u; uIdx < stProbs.uLen; uIdx++)
  {
    const dao_problem_cluster_st *pstP = &stProbs.pstItems[uIdx];
    if ((NULL != pstP->pcStatus) &&
        (0 == strcmp(pstP->pcStatus, "\xe5\xbe\x85\xe5\xa4\x84\xe7\x90\x86")))
    {
      uOpen++;
    }
  }
  dao_prob_list_free(&stProbs);
  return uOpen;
}

static dao_json_st *dao__wall_limits_json(dm_in const dao_call_ctx_st *pstC)
{
  dao_json_st *pstLim = dao_json_new_obj();
  dao_json_st *pstMin = dao_json_new_obj();

  dao_jset_int(pstLim, "children_warn", (int64)pstC->pstCfg->stCards.uChildrenWarn);
  dao_jset_int(pstLim, "children_max", (int64)pstC->pstCfg->stCards.uChildrenError);
  dao_jset_num(pstMin, "dao", pstC->pstCfg->stScore.adMinUses[DAO_LAYER_DAO]);
  dao_jset_num(pstMin, "fa", pstC->pstCfg->stScore.adMinUses[DAO_LAYER_FA]);
  dao_jset_num(pstMin, "shu", pstC->pstCfg->stScore.adMinUses[DAO_LAYER_SHU]);
  dao_jset_num(pstMin, "qi", pstC->pstCfg->stScore.adMinUses[DAO_LAYER_QI]);
  dao_jset_num(pstMin, "shi", pstC->pstCfg->stScore.adMinUses[DAO_LAYER_SHI]);
  (void)dao_json_obj_set(pstLim, "min_uses", pstMin);
  return pstLim;
}

dao_json_st *dao_wall_build_json(dm_io dao_call_ctx_st *pstC)
{
  dao_json_st *pstOut = dao_json_new_obj();
  dao_json_st *pstCards = dao_json_new_arr();
  dao_json_st *pstTasks = dao_json_new_arr();
  const dao_scores_st *pstScores = dao_cctx_scores(pstC);
  dao_sb_st stLbl;
  size_t uIdx = 0u;
  size_t uSkip = (pstC->pstState->uTasksLen > 600u) ? (pstC->pstState->uTasksLen - 600u) : 0u;
  size_t uForUser = 0u;
  size_t uOpenProblems = dao__count_open_problems(pstC);
  int64 i64Now = dao_cctx_now(pstC);

  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstC->pstLib->pstCards[uIdx];
    const dao_card_score_st *pstSc = dao_scores_find(pstScores, pstCard->pcId);
    dao_json_st *pstRow = dao_session_card_summary(pstC, pstCard);
    dao_jset_sv(pstRow, "parent", &pstCard->stParents);
    dao_jset_sv(pstRow, "uses_cards", &pstCard->stUses);
    dao_jset_str(pstRow, "visibility", dao__vis_str(pstCard->u8Visibility));
    dao_jset_str(pstRow, "path", pstCard->pcRelPath);
    if (NULL != pstSc)
    {
      (void)dao_json_obj_set(pstRow, "dims", dao__dims_json(pstSc->adDims));
      dao_jset_bool(pstRow, "severe", pstSc->bSevere);
      dao_jset_bool(pstRow, "long_unused", pstSc->bLongUnused);
    }
    (void)dao_json_arr_push(pstCards, pstRow);
  }
  for (uIdx = uSkip; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    dao_json_st *pstRow = dao_json_new_obj();
    dao_sv_st stChosen;
    dao_sb_st stRole;
    char acTime[32];
    const char *pcMiss = dao__task_missing_zh(pstC, pstT, i64Now);

    dao_plat_format_local_time(pstT->i64Started, acTime, sizeof(acTime));
    dao_sv_init(&stChosen);
    (void)dao_state_task_chosen_cards(pstT, &stChosen);
    dao_sb_init(&stRole);
    (void)dao_actor_post(pstT->pcPost, &stRole);
    dao_jset_str(pstRow, "id", pstT->pcId);
    dao_jset_str(pstRow, "episode", pstT->pcEpisode);
    dao_jset_str(pstRow, "post", pstT->pcPost);
    dao_jset_str(pstRow, "role", stRole.pcData);
    dao_jset_str(pstRow, "subtask", pstT->pcSubtask);
    dao_jset_opt_str(pstRow, "stage", pstT->pcStage);
    dao_jset_str(pstRow, "date", acTime);
    dao_jset_str(pstRow, "status", dao_session_phase_zh(pstC, pstT));
    if ((DM_TRUE == pstT->bHasBackfill) && (pstT->stBackfill.u8Effect > 0u))
    {
      dao_jset_int(pstRow, "effect", (int64)pstT->stBackfill.u8Effect);
    }
    dao_jset_opt_str(pstRow, "missing", pcMiss);
    dao_jset_bool(pstRow, "overweight", (pstT->stUsage.u32CompactCount >= 1u) ? DM_TRUE : DM_FALSE);
    dao_jset_sv(pstRow, "cards", &stChosen);
    dao_sv_free(&stChosen);
    dao_sb_free(&stRole);
    (void)dao_json_arr_push(pstTasks, pstRow);
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    dao_draft_status_st stSt;
    dao_evolve_draft_status(pstC, &pstC->pstState->pstDrafts[uIdx], &stSt);
    if (DAO_DST_AWAIT_USER == stSt.eKind)
    {
      uForUser++;
    }
  }
  dao_sb_init(&stLbl);
  (void)dao_actor_label(pstC->pstActor, &stLbl);
  dao_jset_int(pstOut, "for_user", (int64)uForUser);
  dao_jset_int(pstOut, "open_problems", (int64)uOpenProblems);
  (void)dao_json_obj_set(pstOut, "pending", dao_userops_pending_json(pstC));
  (void)dao_json_obj_set(pstOut, "requests", dao_userops_requests_json(pstC));
  dao_jset_str(pstOut, "role", dao_role_zh(pstC->pstActor->eRole));
  dao_jset_opt_str(pstOut, "name", pstC->pstActor->pcName);
  dao_jset_str(pstOut, "label", stLbl.pcData);
  (void)dao_json_obj_set(pstOut, "cards", pstCards);
  (void)dao_json_obj_set(pstOut, "tasks", pstTasks);
  (void)dao_json_obj_set(pstOut, "episodes", dao__wall_episodes_json(pstC, i64Now));
  (void)dao_json_obj_set(pstOut, "problems", dao__wall_problems_json(pstC));
  (void)dao_json_obj_set(pstOut, "limits", dao__wall_limits_json(pstC));
  dao_jset_sv(pstOut, "records_bad_lines", &pstC->pstState->stBadLines);
  dao_sb_free(&stLbl);
  return pstOut;
}

/* ==========================================================================
 * /api/sheet：各期完整登记表（精确对齐 web/index.html drawSheet() 消费字段）
 * ========================================================================== */

static dao_json_st *dao__sheet_step_json(dm_in const dao_call_ctx_st *pstC,
                                         dm_in const dao_task_st *pstT,
                                         dm_in const dao_step_st *pstS, dm_in bool_t bSide)
{
  dao_json_st *pstObj = dao_json_new_obj();

  dao_jset_str(pstObj, "layer", dao_layer_zh(pstS->eLayer));
  dao_jset_bool(pstObj, "side", bSide);
  if (DAO_STEP_SELECTED == pstS->eHow)
  {
    const dao_card_st *pstCard =
        (NULL != pstS->pcCard) ? dao_lib_get(pstC->pstLib, pstS->pcCard) : NULL;
    dao_jset_str(pstObj, "how", "\xe9\x80\x89\xe5\xae\x9a");
    dao_jset_opt_str(pstObj, "card", pstS->pcCard);
    dao_jset_opt_str(pstObj, "auto", pstS->pcAutoBy);
    dao_jset_opt_str(pstObj, "reason", pstS->pcReason);
    dao_jset_opt_str(pstObj, "expected", pstS->pcExpected);
    if (DM_TRUE == pstS->bHasVersion)
    {
      dao_jset_int(pstObj, "version", (int64)pstS->u32Version);
    }
    if (NULL != pstCard)
    {
      if (DM_TRUE == pstCard->bHasVersion)
      {
        dao_jset_int(pstObj, "now_version", (int64)pstCard->u32Version);
      }
      if (DM_TRUE == pstT->bHasBackfill)
      {
        dao_marks_stat_st stMs;
        dao_prob_marks_stat(pstCard, &pstT->stBackfill, &stMs);
        dao_jset_int(pstObj, "applicable", (int64)stMs.uApplicable);
        dao_jset_int(pstObj, "ticked", (int64)stMs.uTicked);
      }
    }
  }
  else if (DAO_STEP_SKIPPED == pstS->eHow)
  {
    dao_jset_str(pstObj, "how", "\xe8\xb7\xb3\xe8\xbf\x87");
    dao_jset_opt_str(pstObj, "reason", pstS->pcReason);
    dao_jset_bool(pstObj, "auto", pstS->bAutoSkip);
  }
  else
  {
    dao_jset_str(pstObj, "how", "\xe6\x97\xa0\xe5\x8d\xa1\xe6\x89\xa7\xe8\xa1\x8c");
    dao_jset_opt_str(pstObj, "reason", pstS->pcReason);
  }
  return pstObj;
}

static dao_json_st *dao__sheet_row_json(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT,
                                        dm_in const dao_attr_list_st *pstAtts, dm_in int64 i64Now)
{
  dao_json_st *pstRow = dao_session_task_json(pstC, pstT);
  dao_json_st *pstSteps = dao_json_new_arr();
  dao_json_st *pstRevs = dao_json_new_arr();
  dao_json_st *pstProbs = dao_json_new_arr();
  dao_sv_st stEv;
  dao_sb_st stRole;
  char acDate[32];
  bool_t bPraise = DM_FALSE;
  size_t uIdx = 0u;

  dao_plat_format_local_time(pstT->i64Started, acDate, sizeof(acDate));
  dao_sb_init(&stRole);
  (void)dao_actor_post(pstT->pcPost, &stRole);
  dao_jset_str(pstRow, "role", stRole.pcData);
  dao_jset_str(pstRow, "date", acDate);
  dao_jset_opt_str(pstRow, "missing", dao__task_missing_zh(pstC, pstT, i64Now));
  dao_sb_free(&stRole);

  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    (void)dao_json_arr_push(pstSteps,
                            dao__sheet_step_json(pstC, pstT, &pstT->pstSteps[uIdx], DM_FALSE));
  }
  for (uIdx = 0u; uIdx < pstT->uSideLen; uIdx++)
  {
    (void)dao_json_arr_push(pstSteps,
                            dao__sheet_step_json(pstC, pstT, &pstT->pstSide[uIdx], DM_TRUE));
  }
  (void)dao_json_obj_set(pstRow, "steps", pstSteps);

  dao_sv_init(&stEv);
  if (DM_TRUE == pstT->bHasBackfill)
  {
    dao_json_st *pstBf = dao_json_new_obj();
    dao_jset_opt_str(pstBf, "achieved", pstT->stBackfill.pcAchieved);
    dao_jset_opt_str(pstBf, "result", pstT->stBackfill.pcResult);
    if (pstT->stBackfill.u8Effect > 0u)
    {
      dao_jset_int(pstBf, "effect", (int64)pstT->stBackfill.u8Effect);
    }
    (void)dao_json_obj_set(pstRow, "backfill", pstBf);
    for (uIdx = 0u; uIdx < pstT->stBackfill.uEvidenceLen; uIdx++)
    {
      if (NULL != pstT->stBackfill.pstEvidence[uIdx].pcPath)
      {
        (void)dao_sv_push(&stEv, pstT->stBackfill.pstEvidence[uIdx].pcPath);
      }
    }
  }
  else
  {
    (void)dao_json_obj_set(pstRow, "backfill", dao_json_new_null());
  }
  if (DM_TRUE == pstT->bHasFinish)
  {
    for (uIdx = 0u; uIdx < pstT->stFinish.uOutputsLen; uIdx++)
    {
      const char *pcP = pstT->stFinish.pstOutputs[uIdx].pcPath;
      if (NULL != pcP)
      {
        size_t uE = 0u;
        bool_t bDup = DM_FALSE;
        for (uE = 0u; uE < stEv.uLen; uE++)
        {
          if (0 == strcmp(stEv.ppcItems[uE], pcP))
          {
            bDup = DM_TRUE;
            break;
          }
        }
        if (DM_FALSE == bDup)
        {
          (void)dao_sv_push(&stEv, pcP);
        }
      }
    }
  }
  dao_jset_sv(pstRow, "evidence", &stEv);
  dao_sv_free(&stEv);

  for (uIdx = 0u; uIdx < pstC->pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstC->pstState->pstReviews[uIdx];
    dao_json_st *pstRv = NULL;
    dao_sb_st stWho;
    if ((NULL == pstR->pcTask) || (0 != strcmp(pstR->pcTask, pstT->pcId)))
    {
      continue;
    }
    dao_sb_init(&stWho);
    if (DM_TRUE == pstR->bHasActor)
    {
      (void)dao_actor_label(&pstR->stActor, &stWho);
    }
    else
    {
      (void)dao_sb_append(&stWho, dao__src_zh(pstR->pcSrc));
    }
    pstRv = dao_json_new_obj();
    dao_jset_str(pstRv, "who", stWho.pcData);
    dao_jset_bool(pstRv, "pass", pstR->bPass);
    if (DM_TRUE == pstR->bHasRating)
    {
      dao_jset_int(pstRv, "rating", (int64)pstR->u8Rating);
    }
    dao_jset_opt_str(pstRv, "note", pstR->pcNote);
    (void)dao_json_arr_push(pstRevs, pstRv);
    if ((NULL != pstR->pcSrc) && (0 == strcmp(pstR->pcSrc, "user")) && (DM_TRUE == pstR->bPass))
    {
      bPraise = DM_TRUE;
    }
    dao_sb_free(&stWho);
  }
  (void)dao_json_obj_set(pstRow, "reviews", pstRevs);
  dao_jset_bool(pstRow, "praise", bPraise);

  for (uIdx = 0u; uIdx < pstAtts->uLen; uIdx++)
  {
    const dao_attribution_st *pstA = &pstAtts->pstItems[uIdx];
    dao_json_st *pstPr = NULL;
    if ((NULL == pstA->pcTask) || (0 != strcmp(pstA->pcTask, pstT->pcId)))
    {
      continue;
    }
    pstPr = dao_json_new_obj();
    dao_jset_opt_str(pstPr, "card", pstA->pcCard);
    dao_jset_str(pstPr, "reason", dao_reason_zh(pstA->eReason));
    dao_jset_str(pstPr, "level", dao_prob_level_zh(pstA->eLevel));
    dao_jset_str(pstPr, "src", dao__src_zh(pstA->pcSrc));
    dao_jset_str(pstPr, "phenomenon", (NULL != pstA->pcPhenomenon) ? pstA->pcPhenomenon : "");
    (void)dao_json_arr_push(pstProbs, pstPr);
  }
  (void)dao_json_obj_set(pstRow, "problems", pstProbs);
  return pstRow;
}

dao_json_st *dao_sheet_build_json(dm_io dao_call_ctx_st *pstC, dm_in const char *pcEpisode)
{
  dao_json_st *pstOut = dao_json_new_obj();
  dao_json_st *pstRows = dao_json_new_arr();
  dao_attr_list_st stAtts;
  int64 i64Now = dao_cctx_now(pstC);
  size_t uIdx = 0u;

  dao_prob_all_attributions(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stAtts);
  dao_jset_str(pstOut, "episode", (NULL != pcEpisode) ? pcEpisode : "");
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    if ((NULL == pstT->pcEpisode) || (NULL == pcEpisode) ||
        (0 != strcmp(pstT->pcEpisode, pcEpisode)))
    {
      continue;
    }
    (void)dao_json_arr_push(pstRows, dao__sheet_row_json(pstC, pstT, &stAtts, i64Now));
  }
  dao_prob_attr_list_free(&stAtts);
  (void)dao_json_obj_set(pstOut, "rows", pstRows);
  return pstOut;
}
