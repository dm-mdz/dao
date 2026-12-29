/**
 ******************************************************************************
 * @file    dao_config.c
 * @author  dao
 * @version 0.2.0
 * @brief   ti/config.toml 与 yong/<flow>/config.toml 合并加载与默认值管理。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <stdio.h>  /* snprintf */
#include <string.h> /* memset / strcmp */

/* ==========================================================================
 * 辅助提取函数
 * ========================================================================== */

static size_t dao__cfg_size(dm_in const dao_json_st *pstObj, dm_in const char *pcKey,
                            dm_in size_t uDefault)
{
  const dao_json_st *pstVal = dao_json_obj_get(pstObj, pcKey);

  if (NULL == pstVal)
  {
    return uDefault;
  }
  if ((DAO_JSON_INT == pstVal->eType) && (pstVal->u.i64Val >= 0))
  {
    return (size_t)pstVal->u.i64Val;
  }
  if ((DAO_JSON_NUM == pstVal->eType) && (pstVal->u.dVal >= 0.0))
  {
    return (size_t)pstVal->u.dVal;
  }
  return uDefault;
}

static double dao__cfg_double(dm_in const dao_json_st *pstObj, dm_in const char *pcKey,
                              dm_in double dDefault)
{
  const dao_json_st *pstVal = dao_json_obj_get(pstObj, pcKey);

  if (NULL == pstVal)
  {
    return dDefault;
  }
  if (DAO_JSON_NUM == pstVal->eType)
  {
    return pstVal->u.dVal;
  }
  if (DAO_JSON_INT == pstVal->eType)
  {
    return (double)pstVal->u.i64Val;
  }
  return dDefault;
}

static void dao__cfg_str_replace(dm_io char **ppcDst, dm_in const dao_json_st *pstObj,
                                 dm_in const char *pcKey)
{
  const dao_json_st *pstVal = dao_json_obj_get(pstObj, pcKey);

  if ((NULL != pstVal) && (DAO_JSON_STR == pstVal->eType))
  {
    char *pcNew = dao_strdup_tag(pstVal->u.pcStr, DAO_MEM_TAG_TOML);
    if (NULL != pcNew)
    {
      dao_mem_free(*ppcDst);
      *ppcDst = pcNew;
    }
  }
  return;
}

static void dao__cfg_sv_from_arr(dm_in const dao_json_st *pstArr, dm_io dao_sv_st *pstOut)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    return;
  }
  dao_sv_free(pstOut);
  dao_sv_init(pstOut);
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstItem = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstItem) && (DAO_JSON_STR == pstItem->eType))
    {
      (void)dao_sv_push(pstOut, pstItem->u.pcStr);
    }
  }
  return;
}

/* ==========================================================================
 * 生命周期与默认配置
 * ========================================================================== */

static void dao__cfg_score_default(dm_out dao_cfg_score_st *pstS)
{
  pstS->dPrior = 60.0;
  pstS->adStrength[DAO_LAYER_DAO] = 10.0;
  pstS->adStrength[DAO_LAYER_FA] = 8.0;
  pstS->adStrength[DAO_LAYER_SHU] = 5.0;
  pstS->adStrength[DAO_LAYER_QI] = 4.0;
  pstS->adStrength[DAO_LAYER_SHI] = 6.0;
  pstS->dSrcUser = 3.0;
  pstS->dSrcMeas = 2.0;
  pstS->dSrcQc = 1.5;
  pstS->dSrcDown = 1.0;
  pstS->dSrcSelf = 0.5;
  pstS->dInflate = 0.7;
  pstS->dSelfMin = 0.2;
  pstS->dLvSmall = 0.5;
  pstS->dLvMedium = 1.5;
  pstS->dLvSevere = 3.0;
  pstS->dClean = 0.5;
  pstS->dCheck = 0.5;
  pstS->dBack = 0.3;
  pstS->dOffscript = 0.5;
  pstS->dCostCheap = 0.5;
  pstS->dCostFair = 0.25;
  pstS->dCostDear = 0.5;
  pstS->dCostVeryDear = 1.0;
  pstS->dCostCheapRatio = 0.8;
  pstS->dCostFairRatio = 1.25;
  pstS->dCostDearRatio = 2.0;
  pstS->uCostMinPeers = 2u;
  pstS->dGap = 0.5;
  pstS->dExplore = 0.3;
  pstS->dRevisePos = 0.55;
  pstS->dReviseNeg = 0.5;
  pstS->dReviseBoost = 1.5;
  pstS->u32ReviseBoostUses = 3u;
  pstS->dLambda = 0.95;
  pstS->astWeights[DAO_LAYER_DAO] = (dao_cfg_dims_st){0.55, 0.25, 0.20, 0.00};
  pstS->astWeights[DAO_LAYER_FA] = (dao_cfg_dims_st){0.55, 0.25, 0.20, 0.00};
  pstS->astWeights[DAO_LAYER_SHU] = (dao_cfg_dims_st){0.50, 0.20, 0.15, 0.15};
  pstS->astWeights[DAO_LAYER_QI] = (dao_cfg_dims_st){0.40, 0.25, 0.10, 0.25};
  pstS->astWeights[DAO_LAYER_SHI] = (dao_cfg_dims_st){0.50, 0.25, 0.25, 0.00};
  pstS->adMinUses[DAO_LAYER_DAO] = 6.0;
  pstS->adMinUses[DAO_LAYER_FA] = 5.0;
  pstS->adMinUses[DAO_LAYER_SHU] = 3.0;
  pstS->adMinUses[DAO_LAYER_QI] = 3.0;
  pstS->adMinUses[DAO_LAYER_SHI] = 4.0;
  pstS->dBandGood = 80.0;
  pstS->dBandOk = 60.0;
  pstS->dBandDoubt = 40.0;
  pstS->dHyst = 3.0;
  pstS->u64LongUnusedDays = 60u;
  pstS->u8GoodEffect = 4u;
  pstS->bRequireExtForGood = DM_FALSE;
  pstS->dNaPenaltyBelow = 0.0;
  pstS->u32LongUnusedMinFlowTasks = 0u;
  pstS->u32LongUnusedTaskWindow = 0u;
  pstS->bLongUnusedFlowOwnedOnly = DM_FALSE;
  return;
}

static void dao__cfg_problems_default(dm_out dao_cfg_problems_st *pstP)
{
  dao_sv_init(&pstP->stVisible);
  dao_sv_init(&pstP->stScope);
  (void)dao_sv_push(&pstP->stVisible, "\xe9\x9a\x90\xe8\x94\xbd");
  (void)dao_sv_push(&pstP->stVisible, "\xe5\x8f\xaf\xe5\xa4\x8d\xe7\x8e\xb0");
  (void)dao_sv_push(&pstP->stVisible, "\xe9\x98\xbb\xe6\x96\xad");
  (void)dao_sv_push(&pstP->stScope, "\xe5\xb1\x80\xe9\x83\xa8");
  (void)dao_sv_push(&pstP->stScope, "\xe6\xa8\xa1\xe5\x9d\x97");
  (void)dao_sv_push(&pstP->stScope, "\xe5\x85\xa8\xe5\xb1\x80");
  pstP->u32MediumAt = 2u;
  pstP->u32SevereAt = 4u;
  pstP->dConfidence = 0.7;
  pstP->dSameLow = 0.35;
  pstP->dSameHigh = 0.65;
  pstP->dAttrMatch = 0.35;
  pstP->dAttrListMin = 0.15;
  pstP->dAttrMargin = 0.10;
  return;
}

static void dao__cfg_session_evolve_default(dm_out dao_config_st *pstCfg)
{
  pstCfg->stSession.uMinTextChars = 4u;
  pstCfg->stSession.u8EffectProblemMax = 3u;
  pstCfg->stSession.u64OverdueHours = 24u;
  pstCfg->stSession.uNocardTopN = 3u;
  pstCfg->stSession.uNocardMethodMin = 10u;
  pstCfg->stSession.dNocardApproveMatch = 0.6;
  pstCfg->stSession.uNocardRevokeAfter = 2u;
  pstCfg->stSession.u64NocardWindowDays = 30u;
  pstCfg->stSession.dNocardAfterCheck = 0.55;
  pstCfg->stSession.dNocardAfterSure = 0.80;

  pstCfg->stEvolve.uBigChangesPerEp = 2u;
  pstCfg->stEvolve.uSameProbEscalate = 2u;
  pstCfg->stEvolve.uCapRepeat = 2u;
  pstCfg->stEvolve.uSplitMin = 3u;
  pstCfg->stEvolve.uSwayRejects = 2u;
  pstCfg->stEvolve.uHeaderTop = 3u;
  pstCfg->stEvolve.uHeaderListedMin = 10u;
  pstCfg->stEvolve.dHeaderSelectRate = 0.1;
  pstCfg->stEvolve.uNaWindow = 6u;
  pstCfg->stEvolve.uNaMinUses = 4u;
  pstCfg->stEvolve.pcUserFromLevel = dao_strdup_tag("\xe4\xb8\xad", DAO_MEM_TAG_TOML);
  dao_sv_init(&pstCfg->stEvolve.stQuietTriggers);
  (void)dao_sv_push(&pstCfg->stEvolve.stQuietTriggers,
                    "\xe4\xb8\x8a\xe5\xb1\x82\xe6\x94\xb9\xe4\xba\x86");
  (void)dao_sv_push(&pstCfg->stEvolve.stQuietTriggers,
                    "\xe8\xaf\x95\xe8\xa1\x8c\xe7\x94\xa8\xe5\xa4\x9f\xe6\xac\xa1\xe6\x95\xb0");
  (void)dao_sv_push(&pstCfg->stEvolve.stQuietTriggers,
                    "\xe6\x9d\xa1\xe7\x9b\xae\xe5\xb8\xb8\xe4\xb8\x8d\xe9\x80\x82\xe7\x94\xa8");

  pstCfg->bGitCommit = DM_TRUE;
  pstCfg->bGitPull = DM_FALSE;
  return;
}

dao_err_code_et dao_config_default(dm_out dao_config_st *pstCfg)
{
  if (NULL == pstCfg)
  {
    return DAO_ERR_ARGS;
  }
  memset(pstCfg, 0, sizeof(*pstCfg));

  pstCfg->stCards.uPrecondMin = 2u;
  pstCfg->stCards.uPrecondMax = 6u;
  pstCfg->stCards.uChecklistMin = 3u;
  pstCfg->stCards.uChecklistMax = 8u;
  pstCfg->stCards.uChildrenWarn = 7u;
  pstCfg->stCards.uChildrenError = 10u;
  pstCfg->stCards.uWarnBytes = 10240u;
  pstCfg->stCards.uSplitBytes = 12288u;
  pstCfg->stCards.uDaoWarnBytes = 9216u;
  pstCfg->stCards.uDaoSplitBytes = 11264u;
  pstCfg->stCards.uFaWarnBytes = 11264u;
  pstCfg->stCards.uFaSplitBytes = 13312u;
  pstCfg->stCards.uShuWarnBytes = 12288u;
  pstCfg->stCards.uShuSplitBytes = 14336u;
  pstCfg->stCards.uQiWarnBytes = 14336u;
  pstCfg->stCards.uQiSplitBytes = 16384u;
  pstCfg->stCards.uShiFlowWarnBytes = 15360u;
  pstCfg->stCards.uShiFlowSplitBytes = 18432u;
  pstCfg->stCards.uShiFlowProseWarnBytes = 10240u;
  pstCfg->stCards.uShiPackWarnBytes = 10240u;
  pstCfg->stCards.uShiPackSplitBytes = 12288u;
  pstCfg->stCards.uCascadeMaxBytes = 49152u;

  pstCfg->stGate.pcEpisodePattern = dao_strdup_tag("", DAO_MEM_TAG_TOML);
  dao_sv_init(&pstCfg->stGate.stLockPoints);
  dao_sv_init(&pstCfg->stGate.stStrictNoWaive);
  dao_sv_init(&pstCfg->stGate.stRequireArtifactsStages);
  dao_sv_init(&pstCfg->stGate.stRequireReviewStages);
  dao_sv_init(&pstCfg->stGate.stRequireDesignReviewStages);
  pstCfg->stGate.bRequireStructuredProblemOnFail = DM_FALSE;
  pstCfg->stGate.bBlockP2OnlyFail = DM_FALSE;
  pstCfg->stGate.u32MaxReworkRounds = 2u;
  pstCfg->stGate.u32P0MaxReworkRounds = 2u;
  pstCfg->stGate.u32P0HardCeilingRounds = 0u;
  pstCfg->stGate.u32DirectorMaxUnlocks = 0u;
  pstCfg->stGate.u32DirectorMaxP0NewRootUnlocks = 0u;
  pstCfg->stGate.dReworkOverlapThreshold = 0.50;
  pstCfg->stGate.u32MaxActiveCarriages = 0u;
  pstCfg->stGate.u32MaxActiveCarriagesSprint = 0u;
  pstCfg->stGate.u32MaxWorktrees = 0u;
  pstCfg->stGate.u32MaxWorktreesSprint = 0u;
  pstCfg->stGate.u32MaxIntegrationBranches = 0u;
  pstCfg->stGate.u32RcCutTrainLimit = 0u;
  pstCfg->stGate.u32RcCutTrainLimitSprint = 0u;
  pstCfg->stGate.bTrackerCheckOnStart = DM_FALSE;
  pstCfg->stGate.u32TrackerTimeoutMs = 1500u;
  pstCfg->stGate.u32S5aMergeBacklogLimit = 0u;
  pstCfg->stGate.bVerifyWorktreeCleanupOnFinish = DM_FALSE;

  pstCfg->stCtxHealth.u32YellowCompacts = 3u;
  pstCfg->stCtxHealth.u32RedCompacts = 5u;
  pstCfg->stCtxHealth.bBlockRedStart = DM_TRUE;
  pstCfg->stCtxHealth.u64PreCompactWarnTokens = 400000u;
  pstCfg->stCtxHealth.dPreCompactWarnRatio = 0.70;
  dao_kv_init(&pstCfg->stCtxHealth.stModelWindows);
  dao_kv_init(&pstCfg->stCtxHealth.stHostWindows);
  pstCfg->stCtxHealth.u64YellowPeakTokens = 250000u;
  pstCfg->stCtxHealth.u64RedPeakTokens = 400000u;
  pstCfg->stCtxHealth.uStateCapsuleMaxBytes = 2048u;

  pstCfg->stModelEval.dPrior = 75.0;
  pstCfg->stModelEval.u32MinGreenTasks = 3u;
  pstCfg->stModelEval.dWeakPassRate = 0.6;
  pstCfg->stModelEval.dWeakMismatchRate = 0.35;
  pstCfg->stModelEval.dWeakScore = 55.0;

  pstCfg->stJudgeHook.bEnabled = DM_FALSE;
  pstCfg->stJudgeHook.pcEndpoint = dao_strdup_tag("", DAO_MEM_TAG_TOML);
  pstCfg->stJudgeHook.u32TimeoutMs = 5000u;
  pstCfg->stJudgeHook.bFailClosed = DM_FALSE;

  pstCfg->bGuardLocked = DM_FALSE;

  pstCfg->stSearch.dWeightTitle = 3.0;
  pstCfg->stSearch.dWeightProblems = 3.0;
  pstCfg->stSearch.dWeightUseWhen = 2.0;
  pstCfg->stSearch.dWeightId = 1.0;
  pstCfg->stSearch.dWeightNotWhen = 2.0;
  pstCfg->stSearch.dWeightSynonym = 0.5;
  pstCfg->stSearch.uLimit = 10u;
  pstCfg->stSearch.dDefaultQuality = 60.0;
  pstCfg->stSearch.bHideWeak = DM_TRUE;
  pstCfg->stSearch.dFavoriteBoost = 0.2;
  dao__cfg_score_default(&pstCfg->stScore);
  dao__cfg_problems_default(&pstCfg->stProblems);
  dao__cfg_session_evolve_default(pstCfg);

  dao_sv_init(&pstCfg->stBottomLine);
  dao_sv_init(&pstCfg->stRoleOrder);
  pstCfg->pcRecordsDir = dao_strdup_tag("data/records", DAO_MEM_TAG_TOML);
  pstCfg->pcWorkDir = dao_strdup_tag(".dao", DAO_MEM_TAG_TOML);
  pstCfg->u32LockStaleSecs = 30u;
  return DAO_ERR_OK;
}

void dao_config_free(dm_io dao_config_st *pstCfg)
{
  size_t uIdx = 0u;

  if (NULL == pstCfg)
  {
    return;
  }
  dao_mem_free(pstCfg->stGate.pcEpisodePattern);
  dao_sv_free(&pstCfg->stGate.stLockPoints);
  dao_sv_free(&pstCfg->stGate.stStrictNoWaive);
  dao_sv_free(&pstCfg->stGate.stRequireArtifactsStages);
  dao_sv_free(&pstCfg->stGate.stRequireReviewStages);
  dao_sv_free(&pstCfg->stGate.stRequireDesignReviewStages);
  for (uIdx = 0u; uIdx < pstCfg->stGate.uReqLen; uIdx++)
  {
    dao_mem_free(pstCfg->stGate.pstReqList[uIdx].pcStage);
    dao_sv_free(&pstCfg->stGate.pstReqList[uIdx].stCards);
  }
  dao_mem_free(pstCfg->stGate.pstReqList);

  for (uIdx = 0u; uIdx < pstCfg->stSearch.uSynonymGroups; uIdx++)
  {
    dao_sv_free(&pstCfg->stSearch.pstSynonyms[uIdx]);
  }
  dao_mem_free(pstCfg->stSearch.pstSynonyms);

  for (uIdx = 0u; uIdx < pstCfg->stSearch.uFavLen; uIdx++)
  {
    dao_mem_free(pstCfg->stSearch.pstFavs[uIdx].pcPost);
    dao_mem_free(pstCfg->stSearch.pstFavs[uIdx].pcSubtask);
    dao_sv_free(&pstCfg->stSearch.pstFavs[uIdx].stCards);
  }
  dao_mem_free(pstCfg->stSearch.pstFavs);

  dao_sv_free(&pstCfg->stProblems.stVisible);
  dao_sv_free(&pstCfg->stProblems.stScope);
  dao_mem_free(pstCfg->stEvolve.pcUserFromLevel);
  dao_sv_free(&pstCfg->stEvolve.stQuietTriggers);
  dao_kv_free(&pstCfg->stCtxHealth.stModelWindows);
  dao_kv_free(&pstCfg->stCtxHealth.stHostWindows);
  dao_sv_free(&pstCfg->stBottomLine);
  dao_sv_free(&pstCfg->stRoleOrder);

  for (uIdx = 0u; uIdx < pstCfg->uApprovalLen; uIdx++)
  {
    dao_mem_free(pstCfg->pstApprovals[uIdx].pcLayer);
    dao_mem_free(pstCfg->pstApprovals[uIdx].pcDomain);
    dao_mem_free(pstCfg->pstApprovals[uIdx].pcAction);
    dao_mem_free(pstCfg->pstApprovals[uIdx].pcApprover);
  }
  dao_mem_free(pstCfg->pstApprovals);

  dao_mem_free(pstCfg->pstTiers);

  for (uIdx = 0u; uIdx < pstCfg->uHarnessLen; uIdx++)
  {
    dao_mem_free(pstCfg->pstHarnesses[uIdx].pcId);
    dao_mem_free(pstCfg->pstHarnesses[uIdx].pcCard);
  }
  dao_mem_free(pstCfg->pstHarnesses);

  dao_mem_free(pstCfg->pcRecordsDir);
  dao_mem_free(pstCfg->pcWorkDir);
  dao_mem_free(pstCfg->stJudgeHook.pcEndpoint);
  dao_json_free(pstCfg->pstMergedTree);
  memset(pstCfg, 0, sizeof(*pstCfg));
  return;
}

/* ==========================================================================
 * 分节反序列化
 * ========================================================================== */

static void dao__cfg_apply_cards_gate(dm_in const dao_json_st *pstRoot, dm_io dao_config_st *pstCfg)
{
  const dao_json_st *pstCards = dao_json_obj_get(pstRoot, "cards");
  const dao_json_st *pstGate = dao_json_obj_get(pstRoot, "gate");

  if ((NULL != pstCards) && (DAO_JSON_OBJ == pstCards->eType))
  {
    pstCfg->stCards.uPrecondMin = dao__cfg_size(pstCards, "preconditions_min", 2u);
    pstCfg->stCards.uPrecondMax = dao__cfg_size(pstCards, "preconditions_max", 6u);
    pstCfg->stCards.uChecklistMin = dao__cfg_size(pstCards, "checklist_min", 3u);
    pstCfg->stCards.uChecklistMax = dao__cfg_size(pstCards, "checklist_max", 8u);
    pstCfg->stCards.uChildrenWarn = dao__cfg_size(pstCards, "children_warn", 7u);
    pstCfg->stCards.uChildrenError = dao__cfg_size(pstCards, "children_error", 10u);
    pstCfg->stCards.uWarnBytes = dao__cfg_size(pstCards, "warn_bytes", pstCfg->stCards.uWarnBytes);
    pstCfg->stCards.uSplitBytes =
        dao__cfg_size(pstCards, "split_bytes", pstCfg->stCards.uSplitBytes);
    pstCfg->stCards.uDaoWarnBytes =
        dao__cfg_size(pstCards, "dao_warn_bytes", pstCfg->stCards.uDaoWarnBytes);
    pstCfg->stCards.uDaoSplitBytes =
        dao__cfg_size(pstCards, "dao_split_bytes", pstCfg->stCards.uDaoSplitBytes);
    pstCfg->stCards.uFaWarnBytes =
        dao__cfg_size(pstCards, "fa_warn_bytes", pstCfg->stCards.uFaWarnBytes);
    pstCfg->stCards.uFaSplitBytes =
        dao__cfg_size(pstCards, "fa_split_bytes", pstCfg->stCards.uFaSplitBytes);
    pstCfg->stCards.uShuWarnBytes =
        dao__cfg_size(pstCards, "shu_warn_bytes", pstCfg->stCards.uShuWarnBytes);
    pstCfg->stCards.uShuSplitBytes =
        dao__cfg_size(pstCards, "shu_split_bytes", pstCfg->stCards.uShuSplitBytes);
    pstCfg->stCards.uQiWarnBytes =
        dao__cfg_size(pstCards, "qi_warn_bytes", pstCfg->stCards.uQiWarnBytes);
    pstCfg->stCards.uQiSplitBytes =
        dao__cfg_size(pstCards, "qi_split_bytes", pstCfg->stCards.uQiSplitBytes);
    pstCfg->stCards.uShiFlowWarnBytes =
        dao__cfg_size(pstCards, "shi_flow_warn_bytes", pstCfg->stCards.uShiFlowWarnBytes);
    pstCfg->stCards.uShiFlowSplitBytes =
        dao__cfg_size(pstCards, "shi_flow_split_bytes", pstCfg->stCards.uShiFlowSplitBytes);
    pstCfg->stCards.uShiFlowProseWarnBytes = dao__cfg_size(
        pstCards, "shi_flow_prose_warn_bytes", pstCfg->stCards.uShiFlowProseWarnBytes);
    pstCfg->stCards.uShiPackWarnBytes =
        dao__cfg_size(pstCards, "shi_pack_warn_bytes", pstCfg->stCards.uShiPackWarnBytes);
    pstCfg->stCards.uShiPackSplitBytes =
        dao__cfg_size(pstCards, "shi_pack_split_bytes", pstCfg->stCards.uShiPackSplitBytes);
    pstCfg->stCards.uCascadeMaxBytes =
        dao__cfg_size(pstCards, "cascade_max_bytes", pstCfg->stCards.uCascadeMaxBytes);
  }
  if ((NULL != pstGate) && (DAO_JSON_OBJ == pstGate->eType))
  {
    const dao_json_st *pstReq = dao_json_obj_get(pstGate, "required_cards");
    dao__cfg_str_replace(&pstCfg->stGate.pcEpisodePattern, pstGate, "episode_pattern");
    dao__cfg_sv_from_arr(dao_json_obj_get(pstGate, "lock_points"), &pstCfg->stGate.stLockPoints);
    if (NULL != dao_json_obj_get(pstGate, "strict_no_waive"))
    {
      dao__cfg_sv_from_arr(dao_json_obj_get(pstGate, "strict_no_waive"),
                           &pstCfg->stGate.stStrictNoWaive);
    }
    if (NULL != dao_json_obj_get(pstGate, "require_artifacts_stages"))
    {
      dao__cfg_sv_from_arr(dao_json_obj_get(pstGate, "require_artifacts_stages"),
                           &pstCfg->stGate.stRequireArtifactsStages);
    }
    if (NULL != dao_json_obj_get(pstGate, "require_review_stages"))
    {
      dao__cfg_sv_from_arr(dao_json_obj_get(pstGate, "require_review_stages"),
                           &pstCfg->stGate.stRequireReviewStages);
    }
    if (NULL != dao_json_obj_get(pstGate, "require_design_review_stages"))
    {
      dao__cfg_sv_from_arr(dao_json_obj_get(pstGate, "require_design_review_stages"),
                           &pstCfg->stGate.stRequireDesignReviewStages);
    }
    {
      const dao_json_st *pstRsp = dao_json_obj_get(pstGate, "require_structured_problem_on_fail");
      if ((NULL != pstRsp) && (DAO_JSON_BOOL == pstRsp->eType))
      {
        pstCfg->stGate.bRequireStructuredProblemOnFail = pstRsp->u.bVal;
      }
    }
    {
      const dao_json_st *pstBp2 = dao_json_obj_get(pstGate, "block_p2_only_fail");
      if ((NULL != pstBp2) && (DAO_JSON_BOOL == pstBp2->eType))
      {
        pstCfg->stGate.bBlockP2OnlyFail = pstBp2->u.bVal;
      }
    }
    pstCfg->stGate.u32MaxReworkRounds =
        (uint32)dao__cfg_size(pstGate, "max_rework_rounds", pstCfg->stGate.u32MaxReworkRounds);
    pstCfg->stGate.u32P0MaxReworkRounds =
        (uint32)dao__cfg_size(pstGate, "p0_max_rework_rounds", pstCfg->stGate.u32P0MaxReworkRounds);
    pstCfg->stGate.u32P0HardCeilingRounds = (uint32)dao__cfg_size(
        pstGate, "p0_hard_ceiling_rounds", pstCfg->stGate.u32P0HardCeilingRounds);
    pstCfg->stGate.u32DirectorMaxUnlocks = (uint32)dao__cfg_size(
        pstGate, "director_max_unlocks", pstCfg->stGate.u32DirectorMaxUnlocks);
    pstCfg->stGate.u32DirectorMaxP0NewRootUnlocks = (uint32)dao__cfg_size(
        pstGate, "director_max_p0_new_root_unlocks",
        pstCfg->stGate.u32DirectorMaxP0NewRootUnlocks);
    if ((pstCfg->stGate.u32MaxReworkRounds > 0u) && (0u == pstCfg->stGate.u32P0MaxReworkRounds))
    {
      pstCfg->stGate.u32P0MaxReworkRounds = pstCfg->stGate.u32MaxReworkRounds;
    }
    if ((pstCfg->stGate.u32P0HardCeilingRounds > 0u) &&
        (pstCfg->stGate.u32P0HardCeilingRounds < pstCfg->stGate.u32P0MaxReworkRounds))
    {
      pstCfg->stGate.u32P0HardCeilingRounds = pstCfg->stGate.u32P0MaxReworkRounds;
    }
    if (NULL != dao_json_obj_get(pstGate, "rework_overlap_threshold"))
    {
      double dThr = dao__cfg_double(pstGate, "rework_overlap_threshold", 0.50);
      if (!((dThr > 0.0) && (dThr <= 1.0)))
      {
        dThr = 0.50;
      }
      pstCfg->stGate.dReworkOverlapThreshold = dThr;
    }
    if (NULL != dao_json_obj_get(pstGate, "max_active_carriages"))
    {
      pstCfg->stGate.u32MaxActiveCarriages =
          (uint32)dao__cfg_size(pstGate, "max_active_carriages", 0u);
    }
    if (NULL != dao_json_obj_get(pstGate, "max_active_carriages_sprint"))
    {
      pstCfg->stGate.u32MaxActiveCarriagesSprint =
          (uint32)dao__cfg_size(pstGate, "max_active_carriages_sprint", 0u);
    }
    if (NULL != dao_json_obj_get(pstGate, "max_worktrees"))
    {
      pstCfg->stGate.u32MaxWorktrees = (uint32)dao__cfg_size(pstGate, "max_worktrees", 0u);
    }
    if (NULL != dao_json_obj_get(pstGate, "max_worktrees_sprint"))
    {
      pstCfg->stGate.u32MaxWorktreesSprint =
          (uint32)dao__cfg_size(pstGate, "max_worktrees_sprint", 0u);
    }
    if (NULL != dao_json_obj_get(pstGate, "max_integration_branches"))
    {
      pstCfg->stGate.u32MaxIntegrationBranches =
          (uint32)dao__cfg_size(pstGate, "max_integration_branches", 0u);
    }
    if (NULL != dao_json_obj_get(pstGate, "rc_cut_train_limit"))
    {
      pstCfg->stGate.u32RcCutTrainLimit =
          (uint32)dao__cfg_size(pstGate, "rc_cut_train_limit", 0u);
    }
    if (NULL != dao_json_obj_get(pstGate, "rc_cut_train_limit_sprint"))
    {
      pstCfg->stGate.u32RcCutTrainLimitSprint =
          (uint32)dao__cfg_size(pstGate, "rc_cut_train_limit_sprint", 0u);
    }
    {
      const dao_json_st *pstTc = dao_json_obj_get(pstGate, "tracker_check_on_start");
      if ((NULL != pstTc) && (DAO_JSON_BOOL == pstTc->eType))
      {
        pstCfg->stGate.bTrackerCheckOnStart = pstTc->u.bVal;
      }
    }
    if (NULL != dao_json_obj_get(pstGate, "tracker_timeout_ms"))
    {
      uint32 u32Ms = (uint32)dao__cfg_size(pstGate, "tracker_timeout_ms", 1500u);
      if (u32Ms < 200u)
      {
        u32Ms = 200u;
      }
      if (u32Ms > 2000u)
      {
        u32Ms = 2000u;
      }
      pstCfg->stGate.u32TrackerTimeoutMs = u32Ms;
    }
    if (NULL != dao_json_obj_get(pstGate, "s5a_merge_backlog_limit"))
    {
      pstCfg->stGate.u32S5aMergeBacklogLimit =
          (uint32)dao__cfg_size(pstGate, "s5a_merge_backlog_limit", 0u);
    }
    {
      const dao_json_st *pstVw = dao_json_obj_get(pstGate, "verify_worktree_cleanup_on_finish");
      if ((NULL != pstVw) && (DAO_JSON_BOOL == pstVw->eType))
      {
        pstCfg->stGate.bVerifyWorktreeCleanupOnFinish = pstVw->u.bVal;
      }
    }
    if ((NULL != pstReq) && (DAO_JSON_OBJ == pstReq->eType) && (pstReq->u.stObj.uLen > 0u))
    {
      size_t uIdx = 0u;
      pstCfg->stGate.pstReqList = (dao_stage_cards_st *)dao_mem_calloc(
          pstReq->u.stObj.uLen, sizeof(dao_stage_cards_st), DAO_MEM_TAG_TOML);
      if (NULL != pstCfg->stGate.pstReqList)
      {
        pstCfg->stGate.uReqLen = pstReq->u.stObj.uLen;
        for (uIdx = 0u; uIdx < pstReq->u.stObj.uLen; uIdx++)
        {
          pstCfg->stGate.pstReqList[uIdx].pcStage =
              dao_strdup_tag(pstReq->u.stObj.pstItems[uIdx].pcKey, DAO_MEM_TAG_TOML);
          dao_sv_init(&pstCfg->stGate.pstReqList[uIdx].stCards);
          dao__cfg_sv_from_arr(pstReq->u.stObj.pstItems[uIdx].pstVal,
                               &pstCfg->stGate.pstReqList[uIdx].stCards);
        }
      }
    }
  }
  return;
}

static void dao__cfg_apply_favs(dm_in const dao_json_st *pstFavs, dm_io dao_cfg_search_st *pstS)
{
  size_t uIdx = 0u;

  if ((NULL == pstFavs) || (DAO_JSON_ARR != pstFavs->eType) || (0u == pstFavs->u.stArr.uLen))
  {
    return;
  }
  pstS->pstFavs = (dao_cfg_fav_st *)dao_mem_calloc(pstFavs->u.stArr.uLen, sizeof(dao_cfg_fav_st),
                                                   DAO_MEM_TAG_TOML);
  if (NULL == pstS->pstFavs)
  {
    return;
  }
  pstS->uFavLen = pstFavs->u.stArr.uLen;
  for (uIdx = 0u; uIdx < pstFavs->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstF = pstFavs->u.stArr.ppstItems[uIdx];
    pstS->pstFavs[uIdx].pcPost = dao_strdup_tag("*", DAO_MEM_TAG_TOML);
    pstS->pstFavs[uIdx].pcSubtask = dao_strdup_tag("*", DAO_MEM_TAG_TOML);
    dao_sv_init(&pstS->pstFavs[uIdx].stCards);
    if ((NULL != pstF) && (DAO_JSON_OBJ == pstF->eType))
    {
      dao__cfg_str_replace(&pstS->pstFavs[uIdx].pcPost, pstF, "post");
      dao__cfg_str_replace(&pstS->pstFavs[uIdx].pcSubtask, pstF, "subtask");
      dao__cfg_sv_from_arr(dao_json_obj_get(pstF, "cards"), &pstS->pstFavs[uIdx].stCards);
    }
  }
  return;
}

static void dao__cfg_apply_tiers(dm_in const dao_json_st *pstTiers, dm_io dao_config_st *pstCfg)
{
  size_t uIdx = 0u;

  if ((NULL == pstTiers) || (DAO_JSON_ARR != pstTiers->eType) || (0u == pstTiers->u.stArr.uLen))
  {
    return;
  }
  pstCfg->pstTiers = (dao_cfg_tier_st *)dao_mem_calloc(pstTiers->u.stArr.uLen,
                                                       sizeof(dao_cfg_tier_st), DAO_MEM_TAG_TOML);
  if (NULL == pstCfg->pstTiers)
  {
    return;
  }
  pstCfg->uTierLen = pstTiers->u.stArr.uLen;
  for (uIdx = 0u; uIdx < pstTiers->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstT = pstTiers->u.stArr.ppstItems[uIdx];
    if ((NULL != pstT) && (DAO_JSON_OBJ == pstT->eType))
    {
      pstCfg->pstTiers[uIdx].uMaxDependents = dao__cfg_size(pstT, "max_dependents", 0u);
      pstCfg->pstTiers[uIdx].uMedium = dao__cfg_size(pstT, "medium", 0u);
      pstCfg->pstTiers[uIdx].uGap = dao__cfg_size(pstT, "gap", 0u);
      pstCfg->pstTiers[uIdx].uEpisodes = dao__cfg_size(pstT, "episodes", 0u);
    }
  }
  return;
}

static void dao__cfg_apply_search(dm_in const dao_json_st *pstRoot, dm_io dao_config_st *pstCfg)
{
  const dao_json_st *pstSearch = dao_json_obj_get(pstRoot, "search");
  const dao_json_st *pstSyns = dao_json_obj_get(pstRoot, "synonyms");
  size_t uIdx = 0u;

  if ((NULL != pstSearch) && (DAO_JSON_OBJ == pstSearch->eType))
  {
    const dao_json_st *pstFavs = dao_json_obj_get(pstSearch, "favorites");
    pstCfg->stSearch.dWeightTitle = dao__cfg_double(pstSearch, "weight_title", 3.0);
    pstCfg->stSearch.dWeightProblems = dao__cfg_double(pstSearch, "weight_problem_types", 3.0);
    pstCfg->stSearch.dWeightUseWhen = dao__cfg_double(pstSearch, "weight_use_when", 2.0);
    pstCfg->stSearch.dWeightId = dao__cfg_double(pstSearch, "weight_id", 1.0);
    pstCfg->stSearch.dWeightNotWhen = dao__cfg_double(pstSearch, "weight_not_when", 2.0);
    pstCfg->stSearch.dWeightSynonym = dao__cfg_double(pstSearch, "weight_synonym", 0.5);
    pstCfg->stSearch.uLimit = dao__cfg_size(pstSearch, "limit", 10u);
    pstCfg->stSearch.dDefaultQuality = dao__cfg_double(pstSearch, "default_quality", 60.0);
    {
      const dao_json_st *pstHw = dao_json_obj_get(pstSearch, "hide_weak");
      if ((NULL != pstHw) && (DAO_JSON_BOOL == pstHw->eType))
      {
        pstCfg->stSearch.bHideWeak = pstHw->u.bVal;
      }
    }
    pstCfg->stSearch.dFavoriteBoost = dao__cfg_double(pstSearch, "favorite_boost", 0.2);

    dao__cfg_apply_favs(pstFavs, &pstCfg->stSearch);
  }

  if ((NULL != pstSyns) && (DAO_JSON_ARR == pstSyns->eType) && (pstSyns->u.stArr.uLen > 0u))
  {
    pstCfg->stSearch.pstSynonyms =
        (dao_sv_st *)dao_mem_calloc(pstSyns->u.stArr.uLen, sizeof(dao_sv_st), DAO_MEM_TAG_TOML);
    if (NULL != pstCfg->stSearch.pstSynonyms)
    {
      pstCfg->stSearch.uSynonymGroups = pstSyns->u.stArr.uLen;
      for (uIdx = 0u; uIdx < pstSyns->u.stArr.uLen; uIdx++)
      {
        dao_sv_init(&pstCfg->stSearch.pstSynonyms[uIdx]);
        dao__cfg_sv_from_arr(pstSyns->u.stArr.ppstItems[uIdx], &pstCfg->stSearch.pstSynonyms[uIdx]);
      }
    }
  }
  return;
}

static void dao__cfg_apply_layer_nums(dm_in const dao_json_st *pstObj, dm_io double adOut[5])
{
  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType))
  {
    return;
  }
  adOut[DAO_LAYER_DAO] = dao__cfg_double(pstObj, "dao", adOut[DAO_LAYER_DAO]);
  adOut[DAO_LAYER_FA] = dao__cfg_double(pstObj, "fa", adOut[DAO_LAYER_FA]);
  adOut[DAO_LAYER_SHU] = dao__cfg_double(pstObj, "shu", adOut[DAO_LAYER_SHU]);
  adOut[DAO_LAYER_QI] = dao__cfg_double(pstObj, "qi", adOut[DAO_LAYER_QI]);
  adOut[DAO_LAYER_SHI] = dao__cfg_double(pstObj, "shi", adOut[DAO_LAYER_SHI]);
  return;
}

static void dao__cfg_apply_score(dm_in const dao_json_st *pstRoot, dm_io dao_cfg_score_st *pstS)
{
  const dao_json_st *pstSc = dao_json_obj_get(pstRoot, "score");
  const dao_json_st *pstSub = NULL;

  if ((NULL == pstSc) || (DAO_JSON_OBJ != pstSc->eType))
  {
    return;
  }
  pstS->dPrior = dao__cfg_double(pstSc, "prior", pstS->dPrior);
  dao__cfg_apply_layer_nums(dao_json_obj_get(pstSc, "strength"), pstS->adStrength);
  dao__cfg_apply_layer_nums(dao_json_obj_get(pstSc, "min_uses"), pstS->adMinUses);
  pstSub = dao_json_obj_get(pstSc, "source");
  if ((NULL != pstSub) && (DAO_JSON_OBJ == pstSub->eType))
  {
    pstS->dSrcUser = dao__cfg_double(pstSub, "user", pstS->dSrcUser);
    pstS->dSrcMeas = dao__cfg_double(pstSub, "meas", pstS->dSrcMeas);
    pstS->dSrcQc = dao__cfg_double(pstSub, "qc", pstS->dSrcQc);
    pstS->dSrcDown = dao__cfg_double(pstSub, "down", pstS->dSrcDown);
    pstS->dSrcSelf = dao__cfg_double(pstSub, "self", pstS->dSrcSelf);
  }
  pstS->dInflate = dao__cfg_double(pstSc, "inflate", pstS->dInflate);
  pstS->dSelfMin = dao__cfg_double(pstSc, "self_min", pstS->dSelfMin);
  if (pstS->dSelfMin > pstS->dSrcSelf)
  {
    pstS->dSelfMin = pstS->dSrcSelf;
  }
  pstSub = dao_json_obj_get(pstSc, "level");
  if ((NULL != pstSub) && (DAO_JSON_OBJ == pstSub->eType))
  {
    pstS->dLvSmall = dao__cfg_double(pstSub, "small", pstS->dLvSmall);
    pstS->dLvMedium = dao__cfg_double(pstSub, "medium", pstS->dLvMedium);
    pstS->dLvSevere = dao__cfg_double(pstSub, "severe", pstS->dLvSevere);
  }
  pstS->dClean = dao__cfg_double(pstSc, "clean", pstS->dClean);
  pstS->dCheck = dao__cfg_double(pstSc, "check", pstS->dCheck);
  pstS->dBack = dao__cfg_double(pstSc, "back", pstS->dBack);
  pstS->dOffscript = dao__cfg_double(pstSc, "offscript", pstS->dOffscript);
  pstS->dGap = dao__cfg_double(pstSc, "gap", pstS->dGap);
  pstS->dExplore = dao__cfg_double(pstSc, "explore", pstS->dExplore);
  pstS->dLambda = dao__cfg_double(pstSc, "lambda", pstS->dLambda);
  pstS->dHyst = dao__cfg_double(pstSc, "hyst", pstS->dHyst);
  pstS->u64LongUnusedDays = (uint64)dao__cfg_size(pstSc, "long_unused_days", 60u);
  pstS->u8GoodEffect = (uint8)dao__cfg_size(pstSc, "good_effect", 4u);
  {
    const dao_json_st *pstReqExt = dao_json_obj_get(pstSc, "require_ext_for_good");
    const dao_json_st *pstFlowOwn = dao_json_obj_get(pstSc, "long_unused_flow_owned_only");
    double dNaPen = dao__cfg_double(pstSc, "na_penalty_below", pstS->dNaPenaltyBelow);
    if ((NULL != pstReqExt) && (DAO_JSON_BOOL == pstReqExt->eType))
    {
      pstS->bRequireExtForGood = pstReqExt->u.bVal;
    }
    if (dNaPen < 0.0)
    {
      dNaPen = 0.0;
    }
    if (dNaPen > 0.5)
    {
      dNaPen = 0.5;
    }
    pstS->dNaPenaltyBelow = dNaPen;
    pstS->u32LongUnusedMinFlowTasks = (uint32)dao__cfg_size(
        pstSc, "long_unused_min_flow_tasks", (size_t)pstS->u32LongUnusedMinFlowTasks);
    pstS->u32LongUnusedTaskWindow = (uint32)dao__cfg_size(pstSc, "long_unused_task_window",
                                                          (size_t)pstS->u32LongUnusedTaskWindow);
    if ((NULL != pstFlowOwn) && (DAO_JSON_BOOL == pstFlowOwn->eType))
    {
      pstS->bLongUnusedFlowOwnedOnly = pstFlowOwn->u.bVal;
    }
  }
  pstSub = dao_json_obj_get(pstSc, "bands");
  if ((NULL != pstSub) && (DAO_JSON_OBJ == pstSub->eType))
  {
    pstS->dBandGood = dao__cfg_double(pstSub, "good", pstS->dBandGood);
    pstS->dBandOk = dao__cfg_double(pstSub, "ok", pstS->dBandOk);
    pstS->dBandDoubt = dao__cfg_double(pstSub, "doubt", pstS->dBandDoubt);
  }
  pstSub = dao_json_obj_get(pstSc, "revise");
  if ((NULL != pstSub) && (DAO_JSON_OBJ == pstSub->eType))
  {
    pstS->dRevisePos = dao__cfg_double(pstSub, "pos", pstS->dRevisePos);
    pstS->dReviseNeg = dao__cfg_double(pstSub, "neg", pstS->dReviseNeg);
    pstS->dReviseBoost = dao__cfg_double(pstSub, "boost", pstS->dReviseBoost);
    pstS->u32ReviseBoostUses = (uint32)dao__cfg_size(pstSub, "boost_uses", 3u);
  }
  pstSub = dao_json_obj_get(pstSc, "cost");
  if ((NULL != pstSub) && (DAO_JSON_OBJ == pstSub->eType))
  {
    pstS->dCostCheap = dao__cfg_double(pstSub, "cheap", pstS->dCostCheap);
    pstS->dCostFair = dao__cfg_double(pstSub, "fair", pstS->dCostFair);
    pstS->dCostDear = dao__cfg_double(pstSub, "dear", pstS->dCostDear);
    pstS->dCostVeryDear = dao__cfg_double(pstSub, "very_dear", pstS->dCostVeryDear);
    pstS->dCostCheapRatio = dao__cfg_double(pstSub, "cheap_ratio", pstS->dCostCheapRatio);
    pstS->dCostFairRatio = dao__cfg_double(pstSub, "fair_ratio", pstS->dCostFairRatio);
    pstS->dCostDearRatio = dao__cfg_double(pstSub, "dear_ratio", pstS->dCostDearRatio);
    pstS->uCostMinPeers = dao__cfg_size(pstSub, "min_peers", pstS->uCostMinPeers);
  }
  return;
}

static void dao__cfg_apply_misc(dm_in const dao_json_st *pstRoot, dm_io dao_config_st *pstCfg)
{
  const dao_json_st *pstProb = dao_json_obj_get(pstRoot, "problems");
  const dao_json_st *pstExp = dao_json_obj_get(pstRoot, "export");
  const dao_json_st *pstSto = dao_json_obj_get(pstRoot, "storage");
  const dao_json_st *pstApp = dao_json_obj_get(pstRoot, "approval");
  const dao_json_st *pstEvo = dao_json_obj_get(pstRoot, "evolve");
  size_t uIdx = 0u;

  if ((NULL != pstProb) && (DAO_JSON_OBJ == pstProb->eType))
  {
    const dao_json_st *pstVis = dao_json_obj_get(pstProb, "visible");
    const dao_json_st *pstScp = dao_json_obj_get(pstProb, "scope");
    dao__cfg_sv_from_arr(dao_json_obj_get(pstProb, "bottom_line"), &pstCfg->stBottomLine);
    if ((NULL != pstVis) && (DAO_JSON_ARR == pstVis->eType))
    {
      dao__cfg_sv_from_arr(pstVis, &pstCfg->stProblems.stVisible);
    }
    if ((NULL != pstScp) && (DAO_JSON_ARR == pstScp->eType))
    {
      dao__cfg_sv_from_arr(pstScp, &pstCfg->stProblems.stScope);
    }
    pstCfg->stProblems.u32MediumAt = (uint32)dao__cfg_size(pstProb, "medium_at", 2u);
    pstCfg->stProblems.u32SevereAt = (uint32)dao__cfg_size(pstProb, "severe_at", 4u);
    pstCfg->stProblems.dConfidence = dao__cfg_double(pstProb, "confidence", 0.7);
    pstCfg->stProblems.dSameLow = dao__cfg_double(pstProb, "same_low", 0.35);
    pstCfg->stProblems.dSameHigh = dao__cfg_double(pstProb, "same_high", 0.65);
    pstCfg->stProblems.dAttrMatch = dao__cfg_double(pstProb, "attr_match", 0.35);
    pstCfg->stProblems.dAttrListMin = dao__cfg_double(pstProb, "attr_list_min", 0.15);
    pstCfg->stProblems.dAttrMargin = dao__cfg_double(pstProb, "attr_margin", 0.10);
  }
  dao__cfg_apply_score(pstRoot, &pstCfg->stScore);
  if ((NULL != pstExp) && (DAO_JSON_OBJ == pstExp->eType))
  {
    dao__cfg_sv_from_arr(dao_json_obj_get(pstExp, "role_order"), &pstCfg->stRoleOrder);
  }
  if ((NULL != pstSto) && (DAO_JSON_OBJ == pstSto->eType))
  {
    const dao_json_st *pstGc = dao_json_obj_get(pstSto, "git_commit");
    const dao_json_st *pstGp = dao_json_obj_get(pstSto, "git_pull");
    dao__cfg_str_replace(&pstCfg->pcRecordsDir, pstSto, "records_dir");
    dao__cfg_str_replace(&pstCfg->pcWorkDir, pstSto, "work_dir");
    pstCfg->u32LockStaleSecs = (uint32)dao__cfg_size(pstSto, "lock_stale_secs", 30u);
    if ((NULL != pstGc) && (DAO_JSON_BOOL == pstGc->eType))
    {
      pstCfg->bGitCommit = pstGc->u.bVal;
    }
    if ((NULL != pstGp) && (DAO_JSON_BOOL == pstGp->eType))
    {
      pstCfg->bGitPull = pstGp->u.bVal;
    }
  }
  if ((NULL != pstApp) && (DAO_JSON_ARR == pstApp->eType) && (pstApp->u.stArr.uLen > 0u))
  {
    pstCfg->pstApprovals = (dao_cfg_approval_st *)dao_mem_calloc(
        pstApp->u.stArr.uLen, sizeof(dao_cfg_approval_st), DAO_MEM_TAG_TOML);
    if (NULL != pstCfg->pstApprovals)
    {
      pstCfg->uApprovalLen = pstApp->u.stArr.uLen;
      for (uIdx = 0u; uIdx < pstApp->u.stArr.uLen; uIdx++)
      {
        const dao_json_st *pstA = pstApp->u.stArr.ppstItems[uIdx];
        if ((NULL != pstA) && (DAO_JSON_OBJ == pstA->eType))
        {
          dao__cfg_str_replace(&pstCfg->pstApprovals[uIdx].pcLayer, pstA, "layer");
          dao__cfg_str_replace(&pstCfg->pstApprovals[uIdx].pcDomain, pstA, "domain");
          dao__cfg_str_replace(&pstCfg->pstApprovals[uIdx].pcAction, pstA, "action");
          dao__cfg_str_replace(&pstCfg->pstApprovals[uIdx].pcApprover, pstA, "approver");
          pstCfg->pstApprovals[uIdx].u64AutoMinutes =
              (uint64)dao__cfg_size(pstA, "auto_minutes", 0u);
        }
      }
    }
  }
  if ((NULL != pstEvo) && (DAO_JSON_OBJ == pstEvo->eType))
  {
    dao__cfg_apply_tiers(dao_json_obj_get(pstEvo, "tiers"), pstCfg);
    pstCfg->stEvolve.uBigChangesPerEp = dao__cfg_size(pstEvo, "big_changes_per_episode", 2u);
    pstCfg->stEvolve.uSameProbEscalate = dao__cfg_size(pstEvo, "same_problem_escalate", 2u);
    pstCfg->stEvolve.uCapRepeat = dao__cfg_size(pstEvo, "capability_repeat", 2u);
    pstCfg->stEvolve.uSplitMin = dao__cfg_size(pstEvo, "split_min", 3u);
    pstCfg->stEvolve.uSwayRejects = dao__cfg_size(pstEvo, "sway_rejects", 2u);
    pstCfg->stEvolve.uHeaderTop = dao__cfg_size(pstEvo, "header_top", 3u);
    pstCfg->stEvolve.uHeaderListedMin = dao__cfg_size(pstEvo, "header_listed_min", 10u);
    pstCfg->stEvolve.dHeaderSelectRate = dao__cfg_double(pstEvo, "header_select_rate", 0.1);
    pstCfg->stEvolve.uNaWindow = dao__cfg_size(pstEvo, "na_window", 6u);
    pstCfg->stEvolve.uNaMinUses = dao__cfg_size(pstEvo, "na_min_uses", 4u);
    dao__cfg_sv_from_arr(dao_json_obj_get(pstEvo, "quiet_triggers"),
                         &pstCfg->stEvolve.stQuietTriggers);
  }
  {
    const dao_json_st *pstSes = dao_json_obj_get(pstRoot, "session");
    const dao_json_st *pstNc = dao_json_obj_get(pstRoot, "nocard");
    const dao_json_st *pstAs = dao_json_obj_get(pstRoot, "approval_settings");

    if ((NULL != pstSes) && (DAO_JSON_OBJ == pstSes->eType))
    {
      pstCfg->stSession.uMinTextChars = dao__cfg_size(pstSes, "min_text_chars", 4u);
      pstCfg->stSession.u8EffectProblemMax = (uint8)dao__cfg_size(pstSes, "effect_problem_max", 3u);
      pstCfg->stSession.u64OverdueHours = (uint64)dao__cfg_size(pstSes, "overdue_hours", 24u);
    }
    if ((NULL != pstNc) && (DAO_JSON_OBJ == pstNc->eType))
    {
      pstCfg->stSession.uNocardTopN = dao__cfg_size(pstNc, "top_n", 3u);
      pstCfg->stSession.uNocardMethodMin = dao__cfg_size(pstNc, "method_min_chars", 10u);
      pstCfg->stSession.dNocardApproveMatch = dao__cfg_double(pstNc, "approve_matching", 0.6);
      pstCfg->stSession.uNocardRevokeAfter = dao__cfg_size(pstNc, "revoke_after", 2u);
      pstCfg->stSession.u64NocardWindowDays = (uint64)dao__cfg_size(pstNc, "window_days", 30u);
      pstCfg->stSession.dNocardAfterCheck = dao__cfg_double(pstNc, "after_check", 0.55);
      pstCfg->stSession.dNocardAfterSure = dao__cfg_double(pstNc, "after_sure", 0.80);
    }
    if ((NULL != pstAs) && (DAO_JSON_OBJ == pstAs->eType))
    {
      dao__cfg_str_replace(&pstCfg->stEvolve.pcUserFromLevel, pstAs, "user_from_level");
    }
  }
  {
    const dao_json_st *pstCh = dao_json_obj_get(pstRoot, "context_health");
    const dao_json_st *pstGuard = dao_json_obj_get(pstRoot, "guard");
    const dao_json_st *pstMe = dao_json_obj_get(pstRoot, "model_eval");

    if ((NULL != pstCh) && (DAO_JSON_OBJ == pstCh->eType))
    {
      const dao_json_st *pstMw = dao_json_obj_get(pstCh, "model_windows");
      const dao_json_st *pstHw = dao_json_obj_get(pstCh, "host_windows");
      pstCfg->stCtxHealth.u32YellowCompacts =
          (uint32)dao__cfg_size(pstCh, "yellow_compacts", pstCfg->stCtxHealth.u32YellowCompacts);
      pstCfg->stCtxHealth.u32RedCompacts =
          (uint32)dao__cfg_size(pstCh, "red_compacts", pstCfg->stCtxHealth.u32RedCompacts);
      {
        const dao_json_st *pstBrs = dao_json_obj_get(pstCh, "block_red_start");
        if ((NULL != pstBrs) && (DAO_JSON_BOOL == pstBrs->eType))
        {
          pstCfg->stCtxHealth.bBlockRedStart = pstBrs->u.bVal;
        }
      }
      pstCfg->stCtxHealth.u64PreCompactWarnTokens = (uint64)dao__cfg_size(
          pstCh, "pre_compact_warn_tokens", (size_t)pstCfg->stCtxHealth.u64PreCompactWarnTokens);
      pstCfg->stCtxHealth.dPreCompactWarnRatio = dao__cfg_double(
          pstCh, "pre_compact_warn_ratio", pstCfg->stCtxHealth.dPreCompactWarnRatio);
      if ((NULL != pstMw) && (DAO_JSON_OBJ == pstMw->eType))
      {
        size_t uM = 0u;
        for (uM = 0u; uM < pstMw->u.stObj.uLen; uM++)
        {
          const char *pcKey = pstMw->u.stObj.pstItems[uM].pcKey;
          const dao_json_st *pstVal = pstMw->u.stObj.pstItems[uM].pstVal;
          uint64 u64Win = 0u;
          if ((NULL == pcKey) || ('\0' == pcKey[0]) || (NULL == pstVal))
          {
            continue;
          }
          if ((DAO_JSON_INT == pstVal->eType) && (pstVal->u.i64Val > 0))
          {
            u64Win = (uint64)pstVal->u.i64Val;
          }
          else if ((DAO_JSON_NUM == pstVal->eType) && (pstVal->u.dVal > 0.0))
          {
            u64Win = (uint64)pstVal->u.dVal;
          }
          if (u64Win > 0u)
          {
            char acNum[32];
            (void)snprintf(acNum, sizeof(acNum), "%llu", (unsigned long long)u64Win);
            (void)dao_kv_set(&pstCfg->stCtxHealth.stModelWindows, pcKey, acNum);
          }
        }
      }
      if ((NULL != pstHw) && (DAO_JSON_OBJ == pstHw->eType))
      {
        size_t uH = 0u;
        for (uH = 0u; uH < pstHw->u.stObj.uLen; uH++)
        {
          const char *pcKey = pstHw->u.stObj.pstItems[uH].pcKey;
          const dao_json_st *pstVal = pstHw->u.stObj.pstItems[uH].pstVal;
          uint64 u64Win = 0u;
          if ((NULL == pcKey) || ('\0' == pcKey[0]) || (NULL == pstVal))
          {
            continue;
          }
          if ((DAO_JSON_INT == pstVal->eType) && (pstVal->u.i64Val > 0))
          {
            u64Win = (uint64)pstVal->u.i64Val;
          }
          else if ((DAO_JSON_NUM == pstVal->eType) && (pstVal->u.dVal > 0.0))
          {
            u64Win = (uint64)pstVal->u.dVal;
          }
          if (u64Win > 0u)
          {
            char acNum[32];
            (void)snprintf(acNum, sizeof(acNum), "%llu", (unsigned long long)u64Win);
            (void)dao_kv_set(&pstCfg->stCtxHealth.stHostWindows, pcKey, acNum);
          }
        }
      }
      pstCfg->stCtxHealth.u64YellowPeakTokens = (uint64)dao__cfg_size(
          pstCh, "yellow_peak_tokens", (size_t)pstCfg->stCtxHealth.u64YellowPeakTokens);
      pstCfg->stCtxHealth.u64RedPeakTokens = (uint64)dao__cfg_size(
          pstCh, "red_peak_tokens", (size_t)pstCfg->stCtxHealth.u64RedPeakTokens);
      pstCfg->stCtxHealth.uStateCapsuleMaxBytes = dao__cfg_size(
          pstCh, "state_capsule_max_bytes", pstCfg->stCtxHealth.uStateCapsuleMaxBytes);
    }
    if ((NULL != pstGuard) && (DAO_JSON_OBJ == pstGuard->eType))
    {
      const dao_json_st *pstLk = dao_json_obj_get(pstGuard, "locked");
      if ((NULL != pstLk) && (DAO_JSON_BOOL == pstLk->eType))
      {
        pstCfg->bGuardLocked = pstLk->u.bVal;
      }
    }
    if ((NULL != pstMe) && (DAO_JSON_OBJ == pstMe->eType))
    {
      pstCfg->stModelEval.dPrior = dao__cfg_double(pstMe, "prior", pstCfg->stModelEval.dPrior);
      pstCfg->stModelEval.u32MinGreenTasks =
          (uint32)dao__cfg_size(pstMe, "min_green_tasks", pstCfg->stModelEval.u32MinGreenTasks);
      pstCfg->stModelEval.dWeakPassRate =
          dao__cfg_double(pstMe, "weak_pass_rate", pstCfg->stModelEval.dWeakPassRate);
      pstCfg->stModelEval.dWeakMismatchRate =
          dao__cfg_double(pstMe, "weak_mismatch_rate", pstCfg->stModelEval.dWeakMismatchRate);
      pstCfg->stModelEval.dWeakScore =
          dao__cfg_double(pstMe, "weak_score", pstCfg->stModelEval.dWeakScore);
    }
    {
      const dao_json_st *pstJh = dao_json_obj_get(pstRoot, "judge_hook");
      if ((NULL != pstJh) && (DAO_JSON_OBJ == pstJh->eType))
      {
        const dao_json_st *pstEn = dao_json_obj_get(pstJh, "enabled");
        const dao_json_st *pstFc = dao_json_obj_get(pstJh, "fail_closed");
        if ((NULL != pstEn) && (DAO_JSON_BOOL == pstEn->eType))
        {
          pstCfg->stJudgeHook.bEnabled = pstEn->u.bVal;
        }
        dao__cfg_str_replace(&pstCfg->stJudgeHook.pcEndpoint, pstJh, "endpoint");
        if (NULL != dao_json_obj_get(pstJh, "timeout_ms"))
        {
          uint32 u32Ms = (uint32)dao__cfg_size(pstJh, "timeout_ms", 5000u);
          if (u32Ms < 500u)
          {
            u32Ms = 500u;
          }
          if (u32Ms > 15000u)
          {
            u32Ms = 15000u;
          }
          pstCfg->stJudgeHook.u32TimeoutMs = u32Ms;
        }
        if ((NULL != pstFc) && (DAO_JSON_BOOL == pstFc->eType))
        {
          pstCfg->stJudgeHook.bFailClosed = pstFc->u.bVal;
        }
      }
    }
  }
  return;
}

static void dao__cfg_apply_harnesses(dm_in const dao_json_st *pstRoot,
                                     dm_io dao_config_st *pstCfg)
{
  const dao_json_st *pstHar = dao_json_obj_get(pstRoot, "harness");
  size_t uIdx = 0u;
  size_t uCount = 0u;

  if ((NULL == pstHar) || (DAO_JSON_OBJ != pstHar->eType) || (0u == pstHar->u.stObj.uLen))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstHar->u.stObj.uLen; uIdx++)
  {
    const dao_json_st *pstV = pstHar->u.stObj.pstItems[uIdx].pstVal;
    if ((NULL != pstV) && (DAO_JSON_OBJ == pstV->eType))
    {
      uCount++;
    }
  }
  if (0u == uCount)
  {
    return;
  }
  pstCfg->pstHarnesses =
      (dao_cfg_harness_st *)dao_mem_calloc(uCount, sizeof(dao_cfg_harness_st), DAO_MEM_TAG_TOML);
  if (NULL == pstCfg->pstHarnesses)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstHar->u.stObj.uLen; uIdx++)
  {
    const char *pcKey = pstHar->u.stObj.pstItems[uIdx].pcKey;
    const dao_json_st *pstItem = pstHar->u.stObj.pstItems[uIdx].pstVal;
    dao_cfg_harness_st *pstOut = NULL;
    const dao_json_st *pstF = NULL;
    char *pcId = NULL;
    size_t uCh = 0u;

    if ((NULL == pcKey) || ('\0' == pcKey[0]) || (NULL == pstItem) ||
        (DAO_JSON_OBJ != pstItem->eType))
    {
      continue;
    }
    pcId = dao_strdup_tag(pcKey, DAO_MEM_TAG_TOML);
    if (NULL == pcId)
    {
      continue;
    }
    for (uCh = 0u; '\0' != pcId[uCh]; uCh++)
    {
      if ((pcId[uCh] >= 'A') && (pcId[uCh] <= 'Z'))
      {
        pcId[uCh] = (char)(pcId[uCh] - 'A' + 'a');
      }
    }
    pstOut = &pstCfg->pstHarnesses[pstCfg->uHarnessLen++];
    pstOut->pcId = pcId;
    pstOut->eLayer = DAO_HARNESS_RUNTIME;
    pstF = dao_json_obj_get(pstItem, "layer");
    if ((NULL != pstF) && (DAO_JSON_STR == pstF->eType) &&
        (0 == dao_strcasecmp(pstF->u.pcStr, "orchestrator")))
    {
      pstOut->eLayer = DAO_HARNESS_ORCHESTRATOR;
    }
    pstF = dao_json_obj_get(pstItem, "card");
    if ((NULL != pstF) && (DAO_JSON_STR == pstF->eType))
    {
      pstOut->pcCard = dao_strdup_tag(pstF->u.pcStr, DAO_MEM_TAG_TOML);
    }
    else
    {
      pstOut->pcCard = dao_strdup_tag("", DAO_MEM_TAG_TOML);
    }
    pstF = dao_json_obj_get(pstItem, "optional");
    if ((NULL != pstF) && (DAO_JSON_BOOL == pstF->eType))
    {
      pstOut->bOptional = pstF->u.bVal;
    }
    pstF = dao_json_obj_get(pstItem, "event_driven_wake");
    if ((NULL != pstF) && (DAO_JSON_BOOL == pstF->eType))
    {
      pstOut->bEventDrivenWake = pstF->u.bVal;
    }
    pstF = dao_json_obj_get(pstItem, "supports_defer_handoff");
    if ((NULL != pstF) && (DAO_JSON_BOOL == pstF->eType))
    {
      pstOut->bSupportsDeferHandoff = pstF->u.bVal;
    }
    pstF = dao_json_obj_get(pstItem, "role_slice_memory");
    if ((NULL != pstF) && (DAO_JSON_BOOL == pstF->eType))
    {
      pstOut->bRoleSliceMemory = pstF->u.bVal;
    }
  }
  return;
}

dao_err_code_et dao_config_parse_text(dm_in const char *pcText, dm_out dao_config_st *pstCfg,
                                      dm_out dao_error_st *pstErr)
{
  dao_json_st *pstParsed = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pcText) || (NULL == pstCfg))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid config text");
  }
  eRc = dao_config_default(pstCfg);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_toml_parse(pcText, &pstParsed, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_config_free(pstCfg);
    return eRc;
  }
  pstCfg->pstMergedTree = pstParsed;
  dao__cfg_apply_cards_gate(pstParsed, pstCfg);
  dao__cfg_apply_search(pstParsed, pstCfg);
  dao__cfg_apply_misc(pstParsed, pstCfg);
  dao__cfg_apply_harnesses(pstParsed, pstCfg);
  return DAO_ERR_OK;
}

static dao_err_code_et dao__cfg_merge_file(dm_in const char *pcPath, dm_io dao_json_st *pstMerged,
                                           dm_out dao_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  int iFsRc = 0;
  dao_json_st *pstParsed = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (DM_FALSE == dao_plat_path_is_file(pcPath))
  {
    return DAO_ERR_OK;
  }
  iFsRc = dm_fs_read_file(pcPath, 0u, &pcRaw, &uLen);
  if (DM_OK != iFsRc)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to read config: %s", pcPath);
  }
  eRc = dao_toml_parse(pcRaw, &pstParsed, pstErr);
  dm_free(pcRaw);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_toml_merge(pstMerged, pstParsed);
  dao_json_free(pstParsed);
  return eRc;
}

dao_err_code_et dao_config_load(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                dm_out dao_config_st *pstCfg, dm_out dao_error_st *pstErr)
{
  dao_json_st *pstMerged = NULL;
  dao_sb_st stPath;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao_config_default(pstCfg);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstMerged = dao_json_new_obj();
  if (NULL == pstMerged)
  {
    dao_config_free(pstCfg);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  dao_sb_init(&stPath);

  if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    (void)dao_sb_appendf(&stPath, "%s/ti/config.toml", pcRoot);
    eRc = dao__cfg_merge_file(stPath.pcData, pstMerged, pstErr);
    if ((DAO_ERR_OK == eRc) && (NULL != pcFlow) && ('\0' != pcFlow[0]))
    {
      dao_sb_clear(&stPath);
      (void)dao_sb_appendf(&stPath, "%s/yong/%s/config.toml", pcRoot, pcFlow);
      eRc = dao__cfg_merge_file(stPath.pcData, pstMerged, pstErr);
    }
  }
  dao_sb_free(&stPath);

  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstMerged);
    dao_config_free(pstCfg);
    return eRc;
  }
  pstCfg->pstMergedTree = pstMerged;
  dao__cfg_apply_cards_gate(pstMerged, pstCfg);
  dao__cfg_apply_search(pstMerged, pstCfg);
  dao__cfg_apply_misc(pstMerged, pstCfg);
  dao__cfg_apply_harnesses(pstMerged, pstCfg);
  return DAO_ERR_OK;
}

const dao_cfg_harness_st *dao_config_find_harness(dm_in const dao_config_st *pstCfg,
                                                  dm_in const char *pcId)
{
  size_t uIdx = 0u;

  if ((NULL == pstCfg) || (NULL == pcId) || ('\0' == pcId[0]))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstCfg->uHarnessLen; uIdx++)
  {
    if ((NULL != pstCfg->pstHarnesses[uIdx].pcId) &&
        (0 == dao_strcasecmp(pstCfg->pstHarnesses[uIdx].pcId, pcId)))
    {
      return &pstCfg->pstHarnesses[uIdx];
    }
  }
  return NULL;
}
