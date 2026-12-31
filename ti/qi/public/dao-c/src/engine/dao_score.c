/**
 ******************************************************************************
 * @file    dao_score.c
 * @author  dao
 * @version 0.2.0
 * @brief   贝叶斯综合评分引擎（严格对齐 score.rs 算法口径与状态档位）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <ctype.h>  /* isspace */
#include <math.h>   /* floor */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* qsort / strtoul */
#include <string.h> /* memset / strcmp / strlen / strstr */

#define DAO__DIM_EFF 0u
#define DAO__DIM_STAB 1u
#define DAO__DIM_USE 2u
#define DAO__DIM_COST 3u

/* ==========================================================================
 * 枚举与中文互转
 * ========================================================================== */

const char *dao_card_grade_zh(dm_in dao_card_grade_et eGrade)
{
  switch (eGrade)
  {
  case DAO_GRADE_WEAK:
    return "\xe5\xbe\x85\xe6\xb7\x98\xe6\xb1\xb0";
  case DAO_GRADE_DOUBT:
    return "\xe5\xad\x98\xe7\x96\x91";
  case DAO_GRADE_OK:
    return "\xe5\x8f\xaf\xe7\x94\xa8";
  case DAO_GRADE_GOOD:
    return "\xe5\xa5\xbd\xe7\x94\xa8";
  case DAO_GRADE_TRIAL:
  default:
    return "\xe8\xaf\x95\xe8\xa1\x8c";
  }
}

dao_score_src_et dao_score_src_parse(dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return DAO_SRC_NONE;
  }
  if (0 == strcmp(pcStr, "user"))
  {
    return DAO_SRC_USER;
  }
  if (0 == strcmp(pcStr, "meas"))
  {
    return DAO_SRC_MEAS;
  }
  if (0 == strcmp(pcStr, "qc"))
  {
    return DAO_SRC_QC;
  }
  if (0 == strcmp(pcStr, "down"))
  {
    return DAO_SRC_DOWN;
  }
  if (0 == strcmp(pcStr, "self"))
  {
    return DAO_SRC_SELF;
  }
  return DAO_SRC_NONE;
}

const char *dao_reason_zh(dm_in dao_reason_et eReason)
{
  switch (eReason)
  {
  case DAO_REASON_CARD_WRONG:
    return "\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86";
  case DAO_REASON_NOT_WRITTEN:
    return "\xe5\x8d\xa1\xe9\x87\x8c\xe6\xb2\xa1\xe5\x86\x99";
  case DAO_REASON_OFF_SCRIPT:
    return "\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a";
  case DAO_REASON_NOT_FIT:
    return "\xe4\xb8\x8d\xe9\x80\x82\xe5\x90\x88\xe8\xbf\x99\xe6\xac\xa1";
  case DAO_REASON_HEADER_MISLED:
    return "\xe5\x8d\xa1\xe5\xa4\xb4\xe8\xae\xa9\xe4\xba\xba\xe9\x80\x89\xe9\x94\x99";
  case DAO_REASON_AI_CANNOT:
    return "AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0";
  case DAO_REASON_STYLE:
    return "\xe6\xa0\x8f\xe7\x9b\xae\xe9\xa3\x8e\xe6\xa0\xbc\xe4\xb8\x8d\xe5\xaf\xb9";
  case DAO_REASON_TASTE:
    return "\xe6\x9c\xac\xe6\x9c\x9f\xe5\x8f\xa3\xe5\x91\xb3";
  case DAO_REASON_TOLERATE:
    return "\xe6\x9a\x82\xe6\x97\xb6\xe5\xae\xb9\xe5\xbf\x8d";
  case DAO_REASON_UNKNOWN:
  default:
    return "\xe5\x8e\x9f\xe5\x9b\xa0\xe4\xb8\x8d\xe6\x98\x8e";
  }
}

dao_reason_et dao_reason_parse(dm_in const char *pcStr)
{
  dao_sb_st stC;
  const char *pcCur = NULL;
  dao_reason_et eRes = DAO_REASON_NONE;

  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    return DAO_REASON_NONE;
  }
  dao_sb_init(&stC);
  for (pcCur = pcStr; '\0' != *pcCur; pcCur++)
  {
    if (0 == isspace((unsigned char)*pcCur))
    {
      (void)dao_sb_append_ch(&stC, *pcCur);
    }
  }
  if ((0 == strcmp(stC.pcData, "\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86")) ||
      (0 == strcmp(stC.pcData, "\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86")) ||
      (0 == strcmp(stC.pcData, "\xe5\x8d\xa1\xe7\x9a\x84\xe9\x97\xae\xe9\xa2\x98")) ||
      (0 == strcmp(stC.pcData, "\xe5\x8d\xa1\xe9\x94\x99\xe4\xba\x86")))
  {
    eRes = DAO_REASON_CARD_WRONG;
  }
  else if ((0 == strcmp(stC.pcData, "\xe5\x8d\xa1\xe9\x87\x8c\xe6\xb2\xa1\xe5\x86\x99")) ||
           (0 == strcmp(stC.pcData, "\xe6\xb2\xa1\xe5\x86\x99")))
  {
    eRes = DAO_REASON_NOT_WRITTEN;
  }
  else if (0 == strcmp(stC.pcData, "\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a"))
  {
    eRes = DAO_REASON_OFF_SCRIPT;
  }
  else if (0 == strcmp(stC.pcData, "\xe4\xb8\x8d\xe9\x80\x82\xe5\x90\x88\xe8\xbf\x99\xe6\xac\xa1"))
  {
    eRes = DAO_REASON_NOT_FIT;
  }
  else if ((0 ==
            strcmp(stC.pcData,
                   "\xe5\x8d\xa1\xe5\xa4\xb4\xe8\xae\xa9\xe4\xba\xba\xe9\x80\x89\xe9\x94\x99")) ||
           (0 == strcmp(stC.pcData, "\xe5\x8d\xa1\xe5\xa4\xb4\xe8\xaf\xaf\xe5\xaf\xbc")))
  {
    eRes = DAO_REASON_HEADER_MISLED;
  }
  else if (0 == strcmp(stC.pcData, "AI\xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0"))
  {
    eRes = DAO_REASON_AI_CANNOT;
  }
  else if ((0 ==
            strcmp(stC.pcData,
                   "\xe6\xa0\x8f\xe7\x9b\xae\xe9\xa3\x8e\xe6\xa0\xbc\xe4\xb8\x8d\xe5\xaf\xb9")) ||
           (0 == strcmp(stC.pcData, "\xe6\xa0\x8f\xe7\x9b\xae\xe9\xa3\x8e\xe6\xa0\xbc")))
  {
    eRes = DAO_REASON_STYLE;
  }
  else if (0 == strcmp(stC.pcData, "\xe6\x9c\xac\xe6\x9c\x9f\xe5\x8f\xa3\xe5\x91\xb3"))
  {
    eRes = DAO_REASON_TASTE;
  }
  else if (0 == strcmp(stC.pcData, "\xe6\x9a\x82\xe6\x97\xb6\xe5\xae\xb9\xe5\xbf\x8d"))
  {
    eRes = DAO_REASON_TOLERATE;
  }
  else if (0 == strcmp(stC.pcData, "\xe5\x8e\x9f\xe5\x9b\xa0\xe4\xb8\x8d\xe6\x98\x8e"))
  {
    eRes = DAO_REASON_UNKNOWN;
  }
  dao_sb_free(&stC);
  return eRes;
}

const char *dao_prob_level_zh(dm_in dao_prob_level_et eLv)
{
  switch (eLv)
  {
  case DAO_PROB_SMALL:
    return "\xe5\xb0\x8f";
  case DAO_PROB_MEDIUM:
    return "\xe4\xb8\xad";
  case DAO_PROB_SEVERE:
    return "\xe4\xb8\xa5\xe9\x87\x8d";
  default:
    return "";
  }
}

dao_prob_level_et dao_prob_level_parse(dm_in const char *pcStr)
{
  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    return DAO_PROB_NONE;
  }
  if ((0 == strcmp(pcStr, "\xe5\xb0\x8f")) || (0 == dao_strcasecmp(pcStr, "P2")) ||
      (0 == dao_strcasecmp(pcStr, "small")) || (0 == dao_strcasecmp(pcStr, "low")))
  {
    return DAO_PROB_SMALL;
  }
  if ((0 == strcmp(pcStr, "\xe4\xb8\xad")) || (0 == strcmp(pcStr, "\xe4\xb8\xad\xe7\xad\x89")) ||
      (0 == dao_strcasecmp(pcStr, "P1")) || (0 == dao_strcasecmp(pcStr, "medium")))
  {
    return DAO_PROB_MEDIUM;
  }
  if ((0 == strcmp(pcStr, "\xe4\xb8\xa5\xe9\x87\x8d")) || (0 == strcmp(pcStr, "\xe9\x87\x8d")) ||
      (0 == dao_strcasecmp(pcStr, "P0")) || (0 == dao_strcasecmp(pcStr, "severe")) ||
      (0 == dao_strcasecmp(pcStr, "critical")))
  {
    return DAO_PROB_SEVERE;
  }
  return DAO_PROB_NONE;
}

dao_prob_level_et dao_problem_effective_level(dm_in const dao_problem_report_st *pstRep,
                                              dm_in bool_t bSevereFlag,
                                              dm_in const dao_config_st *pstCfg,
                                              dm_out bool_t *pbExplicit)
{
  bool_t bHas = DM_FALSE;
  dao_prob_level_et eRes = DAO_PROB_SMALL;

  if (NULL != pbExplicit)
  {
    *pbExplicit = DM_FALSE;
  }
  if (DM_TRUE == bSevereFlag)
  {
    if (NULL != pbExplicit)
    {
      *pbExplicit = DM_TRUE;
    }
    return DAO_PROB_SEVERE;
  }
  if (NULL != pstRep)
  {
    if (DM_TRUE == pstRep->bHasAnswers)
    {
      eRes = dao_prob_level_of(&pstRep->stAns, pstCfg);
      bHas = DM_TRUE;
    }
    if ((NULL != pstRep->pcLevel) && ('\0' != pstRep->pcLevel[0]))
    {
      dao_prob_level_et eFld = dao_prob_level_parse(pstRep->pcLevel);
      if (DAO_PROB_NONE != eFld)
      {
        if ((DM_FALSE == bHas) || (eFld > eRes))
        {
          eRes = eFld;
        }
        bHas = DM_TRUE;
      }
    }
  }
  if (DM_TRUE == bHas)
  {
    if (NULL != pbExplicit)
    {
      *pbExplicit = DM_TRUE;
    }
    return eRes;
  }
  return DAO_PROB_MEDIUM;
}

/* ==========================================================================
 * 贝叶斯单卡评分引擎（100% 对齐 score.rs:120-342）
 * ========================================================================== */

static size_t dao__layer_idx(dm_in dao_layer_et eLayer)
{
  if ((eLayer >= DAO_LAYER_DAO) && (eLayer <= DAO_LAYER_SHI))
  {
    return (size_t)eLayer;
  }
  return (size_t)DAO_LAYER_SHU;
}

static double dao__round_half_away(dm_in double dVal, dm_in double dScale)
{
  double dScaled = dVal * dScale;
  double dRounded = (dScaled >= 0.0) ? floor(dScaled + 0.5) : -floor((-dScaled) + 0.5);
  return dRounded / dScale;
}

void dao_score_engine_init(dm_in dao_layer_et eLayer, dm_in const dao_cfg_score_st *pstCfg,
                           dm_out dao_score_engine_st *pstEng)
{
  memset(pstEng, 0, sizeof(*pstEng));
  pstEng->eLayer = eLayer;
  pstEng->eState = DAO_GRADE_TRIAL;
  pstEng->dSelfW = (NULL != pstCfg) ? pstCfg->dSrcSelf : 0.5;
  return;
}

double dao_score_engine_dim(dm_in const dao_score_engine_st *pstEng, dm_in size_t uDim,
                            dm_in const dao_cfg_score_st *pstCfg)
{
  size_t uL = dao__layer_idx(pstEng->eLayer);
  double dK = pstCfg->adStrength[uL];
  double dA0 = (pstCfg->dPrior / 100.0) * dK;
  double dP = pstEng->aadEv[uDim][0];
  double dN = pstEng->aadEv[uDim][1];

  return 100.0 * (dA0 + dP) / (dK + dP + dN);
}

double dao_score_engine_total(dm_in const dao_score_engine_st *pstEng,
                              dm_in const dao_cfg_score_st *pstCfg)
{
  size_t uL = dao__layer_idx(pstEng->eLayer);
  const dao_cfg_dims_st *pstW = &pstCfg->astWeights[uL];
  double adWs[4] = {pstW->dEff, pstW->dStab, pstW->dUse, pstW->dCost};
  double dS = 0.0;
  double dSum = 0.0;
  size_t uD = 0u;

  for (uD = 0u; uD < 4u; uD++)
  {
    double dPn = pstEng->aadEv[uD][0] + pstEng->aadEv[uD][1];
    if (0.0 == adWs[uD])
    {
      continue;
    }
    if ((dPn < 0.05) && (DAO__DIM_EFF != uD))
    {
      continue;
    }
    dS += adWs[uD] * dao_score_engine_dim(pstEng, uD, pstCfg);
    dSum += adWs[uD];
  }
  return (dSum > 0.0) ? (dS / dSum) : pstCfg->dPrior;
}

static dao_card_grade_et dao__band_of(dm_in double dScore, dm_in const dao_cfg_score_st *pstCfg)
{
  if (dScore >= pstCfg->dBandGood)
  {
    return DAO_GRADE_GOOD;
  }
  if (dScore >= pstCfg->dBandOk)
  {
    return DAO_GRADE_OK;
  }
  if (dScore >= pstCfg->dBandDoubt)
  {
    return DAO_GRADE_DOUBT;
  }
  return DAO_GRADE_WEAK;
}

static dao_card_grade_et dao__next_state(dm_io dao_score_engine_st *pstEng, dm_in double dScore,
                                         dm_in const dao_cfg_score_st *pstCfg)
{
  size_t uL = dao__layer_idx(pstEng->eLayer);
  dao_card_grade_et eRaw = DAO_GRADE_TRIAL;
  dao_card_grade_et ePrev = pstEng->eState;
  double adLine[4] = {0.0, pstCfg->dBandDoubt, pstCfg->dBandOk, pstCfg->dBandGood};

  if (DM_TRUE == pstEng->bSevere)
  {
    return DAO_GRADE_DOUBT;
  }
  if ((double)pstEng->u32Uses < pstCfg->adMinUses[uL])
  {
    return DAO_GRADE_TRIAL;
  }
  if ((DAO_LAYER_DAO == pstEng->eLayer) && (0u == pstEng->u32Ext))
  {
    return DAO_GRADE_TRIAL;
  }
  if ((pstEng->u32Boost > 0u) && (DM_TRUE == pstEng->bHasKeep))
  {
    return pstEng->eKeep;
  }
  pstEng->bHasKeep = DM_FALSE;
  eRaw = dao__band_of(dScore, pstCfg);
  if ((DM_TRUE == pstCfg->bRequireExtForGood) && (DAO_GRADE_GOOD == eRaw) &&
      (0u == pstEng->u32Ext))
  {
    eRaw = DAO_GRADE_OK;
  }
  if ((DAO_GRADE_TRIAL == ePrev) || ((DAO_GRADE_DOUBT == ePrev) && (DM_TRUE == pstEng->bWasSevere)))
  {
    return eRaw;
  }
  if ((ePrev == eRaw) || (DAO_GRADE_TRIAL == eRaw))
  {
    return eRaw;
  }
  if ((int)eRaw < (int)ePrev)
  {
    return (dScore <= (adLine[(size_t)ePrev] - pstCfg->dHyst)) ? eRaw : ePrev;
  }
  return (dScore >= (adLine[(size_t)eRaw] + pstCfg->dHyst)) ? eRaw : ePrev;
}

static bool_t dao__reason_excluded_boost(dm_in dao_reason_et eR)
{
  return ((DAO_REASON_OFF_SCRIPT == eR) || (DAO_REASON_AI_CANNOT == eR) ||
          (DAO_REASON_NOT_FIT == eR) || (DAO_REASON_TASTE == eR) || (DAO_REASON_TOLERATE == eR) ||
          (DAO_REASON_UNKNOWN == eR))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__reason_no_card_fault(dm_in dao_reason_et eR)
{
  return ((DAO_REASON_NOT_FIT == eR) || (DAO_REASON_HEADER_MISLED == eR) ||
          (DAO_REASON_TASTE == eR) || (DAO_REASON_TOLERATE == eR) || (DAO_REASON_UNKNOWN == eR))
             ? DM_TRUE
             : DM_FALSE;
}

static double dao__src_weight(dm_in const dao_score_engine_st *pstEng, dm_in dao_score_src_et eSrc,
                              dm_in const dao_cfg_score_st *pstCfg)
{
  switch (eSrc)
  {
  case DAO_SRC_SELF:
    return pstEng->dSelfW;
  case DAO_SRC_USER:
    return pstCfg->dSrcUser;
  case DAO_SRC_MEAS:
    return pstCfg->dSrcMeas;
  case DAO_SRC_QC:
    return pstCfg->dSrcQc;
  case DAO_SRC_DOWN:
    return pstCfg->dSrcDown;
  default:
    return 1.0;
  }
}

static void dao__engine_apply_cost(dm_io dao_score_engine_st *pstEng, dm_in double dCost,
                                   dm_in const dao_cfg_score_st *pstCfg)
{
  if (dCost <= pstCfg->dCostCheapRatio)
  {
    pstEng->aadEv[DAO__DIM_COST][0] += pstCfg->dCostCheap;
  }
  else if (dCost <= pstCfg->dCostFairRatio)
  {
    pstEng->aadEv[DAO__DIM_COST][0] += pstCfg->dCostFair;
  }
  else if (dCost <= pstCfg->dCostDearRatio)
  {
    pstEng->aadEv[DAO__DIM_COST][1] += pstCfg->dCostDear;
  }
  else
  {
    pstEng->aadEv[DAO__DIM_COST][1] += pstCfg->dCostVeryDear;
  }
  return;
}

double dao_score_engine_apply(dm_io dao_score_engine_st *pstEng, dm_in const dao_score_ev_st *pstEv,
                              dm_in const dao_cfg_score_st *pstCfg)
{
  size_t uD = 0u;
  double dBo = 1.0;
  double dW = 0.0;
  double dEx = 1.0;
  double dPos = 0.0;
  double dNeg = 0.0;
  bool_t bLevelCounts = DM_FALSE;
  double dTotal = 0.0;

  if (DM_TRUE == pstEv->bUse)
  {
    pstEng->u32Uses++;
    for (uD = 0u; uD < 4u; uD++)
    {
      pstEng->aadEv[uD][0] *= pstCfg->dLambda;
      pstEng->aadEv[uD][1] *= pstCfg->dLambda;
    }
  }
  if (DM_TRUE == pstEv->bFix)
  {
    pstEng->bSevere = DM_FALSE;
    pstEng->bWasSevere = DM_TRUE;
  }
  if (DM_TRUE == pstEv->bRevise)
  {
    for (uD = 0u; uD < 4u; uD++)
    {
      pstEng->aadEv[uD][0] *= pstCfg->dRevisePos;
      pstEng->aadEv[uD][1] *= pstCfg->dReviseNeg;
    }
    pstEng->bSevere = DM_FALSE;
    pstEng->u32Revs++;
    pstEng->u32Boost = pstCfg->u32ReviseBoostUses;
    pstEng->eKeep = pstEng->eState;
    pstEng->bHasKeep = DM_TRUE;
  }
  if ((pstEng->u32Boost > 0u) &&
      ((DAO_PROB_MEDIUM == pstEv->eLevel) || (DAO_PROB_SEVERE == pstEv->eLevel)) &&
      (DM_FALSE == dao__reason_excluded_boost(pstEv->eReason)))
  {
    pstEng->u32Boost = 0u;
    pstEng->bHasKeep = DM_FALSE;
  }
  dBo = (pstEng->u32Boost > 0u) ? pstCfg->dReviseBoost : 1.0;
  if ((DM_TRUE == pstEv->bUse) && (pstEng->u32Boost > 0u))
  {
    pstEng->u32Boost--;
  }
  if ((DAO_SRC_USER == pstEv->eSrc) || (DAO_SRC_MEAS == pstEv->eSrc) ||
      (DAO_SRC_QC == pstEv->eSrc) || (DAO_SRC_DOWN == pstEv->eSrc))
  {
    pstEng->u32Ext++;
  }

  dW = dao__src_weight(pstEng, pstEv->eSrc, pstCfg) * dBo;
  dEx = (DM_TRUE == pstEv->bExplore) ? pstCfg->dExplore : 1.0;
  if (DM_TRUE == pstEv->bHasRating)
  {
    dPos = ((pstEv->dRating - 1.0) / 4.0) * dW;
    dNeg = ((5.0 - pstEv->dRating) / 4.0) * dW;
  }
  if (DM_TRUE == pstEv->bHasPass)
  {
    if (DM_TRUE == pstEv->bPass)
    {
      dPos += dW;
    }
    else
    {
      dNeg += dW;
    }
  }
  dNeg *= dEx;
  if (DAO_REASON_AI_CANNOT == pstEv->eReason)
  {
    dNeg = 0.0;
    pstEng->u32Gaps++;
  }
  else if (DM_TRUE == dao__reason_no_card_fault(pstEv->eReason))
  {
    dNeg = 0.0;
  }
  else if (DAO_REASON_OFF_SCRIPT == pstEv->eReason)
  {
    pstEng->aadEv[DAO__DIM_USE][1] += pstCfg->dOffscript * dW * dEx;
    dNeg = 0.0;
  }
  else if (DAO_REASON_NOT_WRITTEN == pstEv->eReason)
  {
    dNeg *= pstCfg->dGap;
  }
  pstEng->aadEv[DAO__DIM_EFF][0] += dPos;
  pstEng->aadEv[DAO__DIM_EFF][1] += dNeg;

  bLevelCounts =
      ((DAO_PROB_NONE != pstEv->eLevel) &&
       (DM_FALSE == dao__reason_no_card_fault(pstEv->eReason)) &&
       (DAO_REASON_OFF_SCRIPT != pstEv->eReason) && (DAO_REASON_AI_CANNOT != pstEv->eReason))
          ? DM_TRUE
          : DM_FALSE;
  if (DM_TRUE == bLevelCounts)
  {
    double dK = (DAO_PROB_SMALL == pstEv->eLevel)
                    ? pstCfg->dLvSmall
                    : ((DAO_PROB_MEDIUM == pstEv->eLevel) ? pstCfg->dLvMedium : pstCfg->dLvSevere);
    pstEng->aadEv[DAO__DIM_STAB][1] += dK * dEx;
    if (DAO_PROB_SEVERE == pstEv->eLevel)
    {
      pstEng->bSevere = DM_TRUE;
    }
  }
  else if ((DM_TRUE == pstEv->bUse) && (DAO_PROB_NONE == pstEv->eLevel) && (dNeg <= 0.0))
  {
    pstEng->aadEv[DAO__DIM_STAB][0] += pstCfg->dClean;
  }
  if (DM_TRUE == pstEv->bHasCheck)
  {
    pstEng->aadEv[DAO__DIM_USE][0] += pstEv->dCheck * pstCfg->dCheck;
    pstEng->aadEv[DAO__DIM_USE][1] += (1.0 - pstEv->dCheck) * pstCfg->dCheck;
  }
  if (DM_TRUE == pstEv->bHasNaPenalty)
  {
    pstEng->aadEv[DAO__DIM_USE][1] += pstEv->dNaPenalty * dEx;
  }
  if (DM_TRUE == pstEv->bBack)
  {
    pstEng->aadEv[DAO__DIM_USE][1] += pstCfg->dBack;
  }
  if (DM_TRUE == pstEv->bHasCost)
  {
    dao__engine_apply_cost(pstEng, pstEv->dCost, pstCfg);
  }
  if (DM_TRUE == pstEv->bInflate)
  {
    double dFloor = (pstCfg->dSelfMin < pstEng->dSelfW) ? pstCfg->dSelfMin : pstEng->dSelfW;
    double dNewW = pstEng->dSelfW * pstCfg->dInflate;
    if (dNewW < dFloor)
    {
      dNewW = dFloor;
    }
    if (dNewW > pstEng->dSelfW)
    {
      dNewW = pstEng->dSelfW;
    }
    pstEng->dSelfW = dNewW;
  }
  dTotal = dao_score_engine_total(pstEng, pstCfg);
  pstEng->eState = dao__next_state(pstEng, dTotal, pstCfg);
  return dTotal;
}

/* ==========================================================================
 * 证据抽取与全卡库评分聚合（对齐 score.rs:398-596）
 * ========================================================================== */

typedef struct dao__ev_rec
{
  int64 i64At;
  size_t uSeq;
  char *pcCard;
  dao_score_ev_st stEv;
} dao__ev_rec_st;

typedef struct dao__ev_vec
{
  dao__ev_rec_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao__ev_vec_st;

static void dao__ev_vec_push(dm_io dao__ev_vec_st *pstV, dm_in int64 i64At,
                             dm_in const char *pcCard, dm_in const dao_score_ev_st *pstEv)
{
  if (pstV->uLen == pstV->uCap)
  {
    size_t uNewCap = 0u;
    dao__ev_rec_st *pstNew = NULL;
    if (pstV->uCap > (SIZE_MAX / 2u / sizeof(dao__ev_rec_st)))
    {
      return;
    }
    uNewCap = (0u != pstV->uCap) ? (pstV->uCap * 2u) : 64u;
    pstNew = (dao__ev_rec_st *)dao_mem_realloc(pstV->pstItems, uNewCap * sizeof(dao__ev_rec_st),
                                               DAO_MEM_TAG_STATE);
    if (NULL == pstNew)
    {
      return;
    }
    pstV->pstItems = pstNew;
    pstV->uCap = uNewCap;
  }
  pstV->pstItems[pstV->uLen].i64At = i64At;
  pstV->pstItems[pstV->uLen].uSeq = pstV->uLen;
  pstV->pstItems[pstV->uLen].pcCard = dao_strdup_tag(pcCard, DAO_MEM_TAG_STATE);
  pstV->pstItems[pstV->uLen].stEv = *pstEv;
  pstV->uLen++;
  return;
}

static int dao__cmp_ev_rec(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao__ev_rec_st *pstA = (const dao__ev_rec_st *)pvA;
  const dao__ev_rec_st *pstB = (const dao__ev_rec_st *)pvB;

  if (pstA->i64At < pstB->i64At)
  {
    return -1;
  }
  if (pstA->i64At > pstB->i64At)
  {
    return 1;
  }
  if (pstA->uSeq < pstB->uSeq)
  {
    return -1;
  }
  return (pstA->uSeq > pstB->uSeq) ? 1 : 0;
}

static int dao__cmp_double(dm_in const void *pvA, dm_in const void *pvB)
{
  double dA = *(const double *)pvA;
  double dB = *(const double *)pvB;
  if (dA < dB)
  {
    return -1;
  }
  return (dA > dB) ? 1 : 0;
}

static bool_t dao__task_cost(dm_in const dao_task_st *pstT, dm_out uint8 *pu8Kind,
                             dm_out double *pdVal)
{
  if (DM_TRUE == pstT->stUsage.bHasCostUsd)
  {
    *pu8Kind = 0u;
    *pdVal = pstT->stUsage.dCostUsd;
    return DM_TRUE;
  }
  if (DM_TRUE == pstT->stUsage.bHasTokens)
  {
    *pu8Kind = 1u;
    *pdVal = pstT->stUsage.dTokens;
    return DM_TRUE;
  }
  if (DM_TRUE == pstT->stUsage.bHasSeconds)
  {
    *pu8Kind = 2u;
    *pdVal = pstT->stUsage.dSeconds;
    return DM_TRUE;
  }
  if (DM_TRUE == pstT->bHasBackfill)
  {
    int64 i64End = pstT->stBackfill.i64At;
    int64 i64Susp = dao_state_task_suspended_ms(pstT, i64End);
    double dSec = (double)((i64End - pstT->i64Started) - i64Susp) / 1000.0;
    *pu8Kind = 3u;
    *pdVal = (dSec < 1.0) ? 1.0 : dSec;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__cost_ratio(dm_in const dao_state_st *pstSt, dm_in const dao_task_st *pstT,
                              dm_in const dao_cfg_score_st *pstSc, dm_out double *pdRatio)
{
  uint8 u8Kind = 0u;
  double dMine = 0.0;
  double *pdPeers = NULL;
  size_t uPeers = 0u;
  size_t uIdx = 0u;
  double dMed = 0.0;

  dao_sb_st stWantSub;

  if (DM_FALSE == dao__task_cost(pstT, &u8Kind, &dMine))
  {
    return DM_FALSE;
  }
  pdPeers = (double *)dao_mem_calloc((pstSt->uTasksLen > 0u) ? pstSt->uTasksLen : 1u,
                                     sizeof(double), DAO_MEM_TAG_STATE);
  if (NULL == pdPeers)
  {
    return DM_FALSE;
  }
  dao_norm_subtask_name(pstT->pcSubtask, &stWantSub);
  for (uIdx = 0u; uIdx < pstSt->uTasksLen; uIdx++)
  {
    const dao_task_st *pstO = &pstSt->pstTasks[uIdx];
    uint8 u8Okind = 0u;
    double dOval = 0.0;
    dao_sb_st stOtherSub;
    if ((0 == strcmp(pstO->pcId, pstT->pcId)) || (DM_FALSE == pstO->bHasFinish))
    {
      continue;
    }
    dao_norm_subtask_name(pstO->pcSubtask, &stOtherSub);
    if (0 != strcmp((NULL != stOtherSub.pcData) ? stOtherSub.pcData : "",
                    (NULL != stWantSub.pcData) ? stWantSub.pcData : ""))
    {
      dao_sb_free(&stOtherSub);
      continue;
    }
    dao_sb_free(&stOtherSub);
    if ((DM_TRUE == dao__task_cost(pstO, &u8Okind, &dOval)) && (u8Okind == u8Kind))
    {
      pdPeers[uPeers++] = dOval;
    }
  }
  dao_sb_free(&stWantSub);
  if (uPeers < pstSc->uCostMinPeers)
  {
    dao_mem_free(pdPeers);
    return DM_FALSE;
  }
  qsort(pdPeers, uPeers, sizeof(double), dao__cmp_double);
  dMed = (1u == (uPeers % 2u)) ? pdPeers[uPeers / 2u]
                               : ((pdPeers[(uPeers / 2u) - 1u] + pdPeers[uPeers / 2u]) / 2.0);
  dao_mem_free(pdPeers);
  if (dMed <= 0.0)
  {
    return DM_FALSE;
  }
  *pdRatio = dMine / dMed;
  return DM_TRUE;
}

static bool_t dao__is_placeholder_item(dm_in const char *pcStr)
{
  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    return DM_TRUE;
  }
  return ((NULL != strstr(pcStr, "\xe5\xbe\x85\xe8\xb5\xb7\xe8\x8d\x89")) ||
          (NULL != strstr(pcStr, "\xe5\xbe\x85\xe8\xa1\xa5")))
             ? DM_TRUE
             : DM_FALSE;
}

static const dao_card_marks_st *dao__find_marks(dm_in const dao_card_marks_st *pstArr,
                                                dm_in size_t uLen, dm_in const char *pcCardId)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if (0 == strcmp(pstArr[uIdx].pcCardId, pcCardId))
    {
      return &pstArr[uIdx];
    }
  }
  return NULL;
}

static bool_t dao__marks_contains(dm_in const dao_card_marks_st *pstM, dm_in size_t uVal)
{
  size_t uIdx = 0u;

  if (NULL == pstM)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstM->uLen; uIdx++)
  {
    if (pstM->puItems[uIdx] == uVal)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__checklist_ratio(dm_in const dao_card_st *pstCard,
                                   dm_in const dao_backfill_st *pstBf, dm_out double *pdRatio,
                                   dm_out size_t *puRealItems, dm_out double *pdAppRatio)
{
  const dao_card_marks_st *pstTick =
      dao__find_marks(pstBf->pstChecklist, pstBf->uChecklistLen, pstCard->pcId);
  const dao_card_marks_st *pstNa =
      dao__find_marks(pstBf->pstNotApp, pstBf->uNotAppLen, pstCard->pcId);
  const char *pcItemsSnap = dao_kv_get(&pstBf->stItemsCount, pstCard->pcId);
  size_t uRealItems = 0u;
  size_t uTotalApp = 0u;
  size_t uDone = 0u;
  size_t uIdx = 0u;

  if (NULL != puRealItems)
  {
    *puRealItems = 0u;
  }
  if (NULL != pdAppRatio)
  {
    *pdAppRatio = 1.0;
  }
  if ((NULL == pstTick) && (NULL == pstNa))
  {
    return DM_FALSE;
  }
  if ((NULL != pcItemsSnap) && ('\0' != pcItemsSnap[0]))
  {
    size_t uN = (size_t)strtoul(pcItemsSnap, NULL, 10);
    uRealItems = uN;
    for (uIdx = 1u; uIdx <= uN; uIdx++)
    {
      if (DM_TRUE == dao__marks_contains(pstNa, uIdx))
      {
        continue;
      }
      uTotalApp++;
      if (DM_TRUE == dao__marks_contains(pstTick, uIdx))
      {
        uDone++;
      }
    }
  }
  else
  {
    for (uIdx = 0u; uIdx < pstCard->stChecklist.uLen; uIdx++)
    {
      size_t uItemNo = uIdx + 1u;
      if (DM_TRUE == dao__is_placeholder_item(pstCard->stChecklist.ppcItems[uIdx]))
      {
        continue;
      }
      uRealItems++;
      if (DM_TRUE == dao__marks_contains(pstNa, uItemNo))
      {
        continue;
      }
      uTotalApp++;
      if (DM_TRUE == dao__marks_contains(pstTick, uItemNo))
      {
        uDone++;
      }
    }
  }
  if (NULL != puRealItems)
  {
    *puRealItems = uRealItems;
  }
  if (NULL != pdAppRatio)
  {
    *pdAppRatio = (uRealItems > 0u) ? ((double)uTotalApp / (double)uRealItems) : 1.0;
  }
  if (0u == uTotalApp)
  {
    return DM_FALSE;
  }
  *pdRatio = (double)uDone / (double)uTotalApp;
  return DM_TRUE;
}

typedef struct dao__attr_res
{
  char acCard[128];
  const char *pcCard;
  dao_reason_et eReason;
  dao_prob_level_et eLevel;
} dao__attr_res_st;

typedef struct dao__collect_ctx
{
  const dao_lib_st *pstLib;
  const dao_state_st *pstSt;
  const dao_config_st *pstCfg;
  dao__ev_vec_st *pstEvs;
} dao__collect_ctx_st;

typedef struct dao__attr_req
{
  const dao_task_st *pstT;
  const char *pcSource;
  const char *pcSrc;
  const dao_problem_report_st *pstRep;
  bool_t bSevereFlag;
} dao__attr_req_st;

static void dao__resolve_attr(dm_in const dao__collect_ctx_st *pstCtx,
                              dm_in const dao__attr_req_st *pstReq, dm_out dao__attr_res_st *pstOut)
{
  dao_attr_eval_req_st stEvalReq;
  dao_attr_eval_res_st stEvalRes;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  memset(&stEvalReq, 0, sizeof(stEvalReq));
  stEvalReq.pstLib = pstCtx->pstLib;
  stEvalReq.pstCfg = pstCtx->pstCfg;
  stEvalReq.pstTask = pstReq->pstT;
  stEvalReq.pstRep = pstReq->pstRep;
  stEvalReq.pcSrc = pstReq->pcSrc;
  stEvalReq.bSevereFlag = pstReq->bSevereFlag;
  dao_attr_evaluate(&stEvalReq, &stEvalRes);

  pstOut->eReason = stEvalRes.eReason;
  pstOut->eLevel = stEvalRes.eLevel;
  if ((NULL != stEvalRes.pcCard) && ('\0' != stEvalRes.pcCard[0]))
  {
    (void)snprintf(pstOut->acCard, sizeof(pstOut->acCard), "%s", stEvalRes.pcCard);
    pstOut->pcCard = pstOut->acCard;
  }
  dao_attr_eval_res_free(&stEvalRes);

  for (uIdx = 0u; uIdx < pstCtx->pstSt->uJudgsLen; uIdx++)
  {
    const dao_judgment_st *pstJ = &pstCtx->pstSt->pstJudgs[uIdx];
    const dao_json_st *pstSrcF = NULL;
    const dao_json_st *pstAns = NULL;
    if (0 != strcmp(pstJ->pcKind, "\xe5\xbd\x92\xe5\x9b\xa0"))
    {
      continue;
    }
    pstSrcF = dao_json_obj_get(pstJ->pstSubject, "source");
    if ((NULL == pstSrcF) || (DAO_JSON_STR != pstSrcF->eType) ||
        (0 != strcmp(pstSrcF->u.pcStr, pstReq->pcSource)))
    {
      continue;
    }
    pstAns = dao_judgment_answer(pstJ);
    if ((NULL != pstAns) && (DAO_JSON_OBJ == pstAns->eType))
    {
      const dao_json_st *pstR = dao_json_obj_get(pstAns, "reason");
      const dao_json_st *pstC = dao_json_obj_get(pstAns, "card");
      const dao_json_st *pstL = dao_json_obj_get(pstAns, "level");
      if ((NULL != pstR) && (DAO_JSON_STR == pstR->eType))
      {
        dao_reason_et ePr = dao_reason_parse(pstR->u.pcStr);
        if (DAO_REASON_NONE != ePr)
        {
          pstOut->eReason = ePr;
        }
      }
      if (NULL != pstC)
      {
        pstOut->pcCard =
            ((DAO_JSON_STR == pstC->eType) && ('\0' != pstC->u.pcStr[0])) ? pstC->u.pcStr : NULL;
      }
      if ((NULL != pstL) && (DAO_JSON_STR == pstL->eType))
      {
        dao_prob_level_et ePl = dao_prob_level_parse(pstL->u.pcStr);
        if (DAO_PROB_NONE != ePl)
        {
          pstOut->eLevel = ePl;
        }
      }
    }
  }
  return;
}

static void dao__collect_task_steps(dm_in const dao__collect_ctx_st *pstCtx,
                                    dm_in const dao_task_st *pstT,
                                    dm_in const dao__attr_res_st *pstAtt, dm_in bool_t bHasRatio,
                                    dm_in double dRatio)
{
  const dao_backfill_st *pstBf = &pstT->stBackfill;
  const dao_finish_st *pstFin = &pstT->stFinish;
  bool_t bExplore = (DAO_TASK_INNOVATIVE == pstT->eKind) ? DM_TRUE : DM_FALSE;
  bool_t bGood = ((0 == strcmp(pstBf->pcAchieved, "\xe8\xbe\xbe\xe5\x88\xb0")) &&
                  (pstBf->u8Effect >= pstCtx->pstCfg->stScore.u8GoodEffect))
                     ? DM_TRUE
                     : DM_FALSE;
  size_t uPass = 0u;

  for (uPass = 0u; uPass < 2u; uPass++)
  {
    const dao_step_st *pstArr = (0u == uPass) ? pstT->pstSteps : pstT->pstSide;
    size_t uLen = (0u == uPass) ? pstT->uStepsLen : pstT->uSideLen;
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < uLen; uIdx++)
    {
      const dao_step_st *pstS = &pstArr[uIdx];
      const dao_card_st *pstC = NULL;
      dao_score_ev_st stEv;
      if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL == pstS->pcCard))
      {
        continue;
      }
      pstC = dao_lib_get(pstCtx->pstLib, pstS->pcCard);
      if (NULL == pstC)
      {
        continue;
      }
      memset(&stEv, 0, sizeof(stEv));
      stEv.bUse = DM_TRUE;
      stEv.eSrc = DAO_SRC_SELF;
      stEv.bExplore = bExplore;
      if (NULL == pstS->pcAutoBy)
      {
        size_t uRealItems = 0u;
        double dAppRatio = 1.0;
        if (DM_TRUE == dao__checklist_ratio(pstC, pstBf, &stEv.dCheck, &uRealItems, &dAppRatio))
        {
          stEv.bHasCheck = DM_TRUE;
        }
        if ((pstCtx->pstCfg->stScore.dNaPenaltyBelow > 0.0) && (uRealItems > 0u) &&
            (dAppRatio < pstCtx->pstCfg->stScore.dNaPenaltyBelow))
        {
          stEv.bHasNaPenalty = DM_TRUE;
          stEv.dNaPenalty = (pstCtx->pstCfg->stScore.dNaPenaltyBelow - dAppRatio) *
                            pstCtx->pstCfg->stScore.dCheck;
        }
      }
      if ((NULL != pstAtt) && (NULL != pstAtt->pcCard) &&
          (0 == strcmp(pstAtt->pcCard, pstS->pcCard)))
      {
        stEv.dRating = (double)pstBf->u8Effect;
        stEv.bHasRating = DM_TRUE;
        stEv.eReason = pstAtt->eReason;
        stEv.eLevel = pstAtt->eLevel;
      }
      else if ((NULL == pstAtt) || (DM_TRUE == bGood))
      {
        stEv.dRating = (double)pstBf->u8Effect;
        stEv.bHasRating = DM_TRUE;
      }
      if ((DM_TRUE == bHasRatio) && (DAO_LAYER_NONE != pstC->eLayer) &&
          (pstCtx->pstCfg->stScore.astWeights[dao__layer_idx(pstC->eLayer)].dCost > 0.0))
      {
        stEv.dCost = dRatio;
        stEv.bHasCost = DM_TRUE;
      }
      dao__ev_vec_push(pstCtx->pstEvs, pstFin->i64At, pstS->pcCard, &stEv);
    }
  }
  return;
}

static void dao__collect_task_evidence(dm_in const dao__collect_ctx_st *pstCtx)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstCtx->pstSt->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstCtx->pstSt->pstTasks[uIdx];
    dao__attr_res_st stAtt;
    const dao__attr_res_st *pstAtt = NULL;
    double dRatio = 0.0;
    bool_t bHasRatio = DM_FALSE;

    if ((DM_FALSE == pstT->bHasBackfill) || (DM_FALSE == pstT->bHasFinish))
    {
      continue;
    }
    if (DM_TRUE == pstT->stBackfill.bHasProblem)
    {
      dao_sb_st stSrcKey;
      dao__attr_req_st stReq;
      dao_sb_init(&stSrcKey);
      (void)dao_sb_appendf(&stSrcKey, "backfill:%s", pstT->pcId);
      stReq.pstT = pstT;
      stReq.pcSource = stSrcKey.pcData;
      stReq.pcSrc = "self";
      stReq.pstRep = &pstT->stBackfill.stProblem;
      stReq.bSevereFlag = DM_FALSE;
      dao__resolve_attr(pstCtx, &stReq, &stAtt);
      dao_sb_free(&stSrcKey);
      pstAtt = &stAtt;
    }
    bHasRatio = dao__cost_ratio(pstCtx->pstSt, pstT, &pstCtx->pstCfg->stScore, &dRatio);
    dao__collect_task_steps(pstCtx, pstT, pstAtt, bHasRatio, dRatio);
    if ((NULL != pstAtt) && (NULL != pstAtt->pcCard) &&
        (NULL != dao_lib_get(pstCtx->pstLib, pstAtt->pcCard)))
    {
      dao_sv_st stChosen;
      (void)dao_state_task_chosen_cards(pstT, &stChosen);
      if (DM_FALSE == dao_sv_contains(&stChosen, pstAtt->pcCard))
      {
        dao_score_ev_st stOutEv;
        memset(&stOutEv, 0, sizeof(stOutEv));
        stOutEv.eSrc = DAO_SRC_SELF;
        stOutEv.dRating = (double)pstT->stBackfill.u8Effect;
        stOutEv.bHasRating = DM_TRUE;
        stOutEv.eReason = pstAtt->eReason;
        stOutEv.eLevel = pstAtt->eLevel;
        stOutEv.bExplore = (DAO_TASK_INNOVATIVE == pstT->eKind) ? DM_TRUE : DM_FALSE;
        dao__ev_vec_push(pstCtx->pstEvs, pstT->stFinish.i64At, pstAtt->pcCard, &stOutEv);
      }
      dao_sv_free(&stChosen);
    }
    {
      size_t uE = 0u;
      for (uE = 0u; uE < pstT->stBackfill.uExtraProbsLen; uE++)
      {
        dao_sb_st stSrcKey;
        dao__attr_req_st stReq;
        dao__attr_res_st stExtraAtt;
        dao_sb_init(&stSrcKey);
        (void)dao_sb_appendf(&stSrcKey, "backfill:%s#%zu", pstT->pcId, uE + 2u);
        stReq.pstT = pstT;
        stReq.pcSource = stSrcKey.pcData;
        stReq.pcSrc = "self";
        stReq.pstRep = &pstT->stBackfill.pstExtraProbs[uE];
        stReq.bSevereFlag = DM_FALSE;
        dao__resolve_attr(pstCtx, &stReq, &stExtraAtt);
        dao_sb_free(&stSrcKey);
        if ((NULL != stExtraAtt.pcCard) && (NULL != dao_lib_get(pstCtx->pstLib, stExtraAtt.pcCard)))
        {
          dao_score_ev_st stExEv;
          memset(&stExEv, 0, sizeof(stExEv));
          stExEv.eSrc = DAO_SRC_SELF;
          stExEv.dRating = (double)pstT->stBackfill.u8Effect;
          stExEv.bHasRating = DM_TRUE;
          stExEv.eReason = stExtraAtt.eReason;
          stExEv.eLevel = stExtraAtt.eLevel;
          stExEv.bExplore = (DAO_TASK_INNOVATIVE == pstT->eKind) ? DM_TRUE : DM_FALSE;
          dao__ev_vec_push(pstCtx->pstEvs, pstT->stFinish.i64At, stExtraAtt.pcCard, &stExEv);
        }
      }
    }
  }
  return;
}

static void dao__collect_review_evidence(dm_in const dao__collect_ctx_st *pstCtx)
{
  dao_sv_st stSeen;
  dao_sb_st stKey;
  size_t uIdx = 0u;

  dao_sv_init(&stSeen);
  dao_sb_init(&stKey);
  for (uIdx = 0u; uIdx < pstCtx->pstSt->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstCtx->pstSt->pstReviews[uIdx];
    const dao_task_st *pstT = NULL;
    dao_score_src_et eSrc = DAO_SRC_NONE;

    /* DAO-127: 显式容忍放行 0 正向加分且不占去重键 */
    if ((DM_TRUE == pstR->bPass) && (DM_TRUE == pstR->bTolerated))
    {
      continue;
    }
    dao_sb_clear(&stKey);
    if (DM_TRUE == pstR->bHasActor)
    {
      (void)dao_sb_appendf(&stKey, "%s|%s|%s|", dao_role_zh(pstR->stActor.eRole),
                           (NULL != pstR->stActor.pcName) ? pstR->stActor.pcName : "",
                           pstR->pcTask);
    }
    else
    {
      (void)dao_sb_appendf(&stKey, "%s|%s|", pstR->pcSrc, pstR->pcTask);
    }
    if (DM_TRUE == pstR->bPass)
    {
      (void)dao_sb_append(&stKey, "\xe9\x80\x9a\xe8\xbf\x87");
    }
    else if (DM_TRUE == pstR->bHasTime)
    {
      (void)dao_sb_appendf(&stKey, "\xe4\xb8\x8d\xe9\x80\x9a\xe8\xbf\x87|%.0f", pstR->dTime);
    }
    else
    {
      const char *pcPhen =
          (DM_TRUE == pstR->bHasProblem) ? pstR->stProblem.pcPhenomenon : pstR->pcNote;
      (void)dao_sb_appendf(&stKey, "\xe4\xb8\x8d\xe9\x80\x9a\xe8\xbf\x87|%s",
                           (NULL != pcPhen) ? pcPhen : "");
    }
    if (DM_TRUE == dao_sv_contains(&stSeen, stKey.pcData))
    {
      continue;
    }
    (void)dao_sv_push(&stSeen, stKey.pcData);

    pstT = dao_state_find_task(pstCtx->pstSt, pstR->pcTask);
    if (NULL == pstT)
    {
      continue;
    }
    eSrc = dao_score_src_parse(pstR->pcSrc);
    if (DM_TRUE == pstR->bPass)
    {
      dao_sv_st stChosen;
      size_t uC = 0u;
      (void)dao_state_task_chosen_cards(pstT, &stChosen);
      for (uC = 0u; uC < stChosen.uLen; uC++)
      {
        dao_score_ev_st stEv;
        memset(&stEv, 0, sizeof(stEv));
        stEv.eSrc = eSrc;
        if (DM_TRUE == pstR->bHasRating)
        {
          stEv.dRating = (double)pstR->u8Rating;
          stEv.bHasRating = DM_TRUE;
        }
        else
        {
          stEv.bPass = DM_TRUE;
          stEv.bHasPass = DM_TRUE;
        }
        dao__ev_vec_push(pstCtx->pstEvs, pstR->i64At, stChosen.ppcItems[uC], &stEv);
      }
      dao_sv_free(&stChosen);
    }
    else
    {
      dao__attr_res_st stAtt;
      dao__attr_req_st stReq;
      dao_sb_st stSrcKey;
      dao_score_ev_st stEv;
      dao_problem_report_st stFallback;
      bool_t bExplore = (DAO_TASK_INNOVATIVE == pstT->eKind) ? DM_TRUE : DM_FALSE;
      bool_t bSelfInflated =
          ((DM_TRUE == pstT->bHasBackfill) &&
           (pstT->stBackfill.u8Effect >= pstCtx->pstCfg->stScore.u8GoodEffect))
              ? DM_TRUE
              : DM_FALSE;
      bool_t bEmittedUnattrInflate = DM_FALSE;
      memset(&stFallback, 0, sizeof(stFallback));
      stFallback.pcPhenomenon = pstR->pcNote;
      dao_sb_init(&stSrcKey);
      (void)dao_sb_appendf(&stSrcKey, "review:%s", pstR->pcId);
      stReq.pstT = pstT;
      stReq.pcSource = stSrcKey.pcData;
      stReq.pcSrc = (NULL != pstR->pcSrc) ? pstR->pcSrc : "qc";
      stReq.pstRep = (DM_TRUE == pstR->bHasProblem) ? &pstR->stProblem : &stFallback;
      stReq.bSevereFlag = pstR->bSevere;
      dao__resolve_attr(pstCtx, &stReq, &stAtt);
      if (NULL != stAtt.pcCard)
      {
        memset(&stEv, 0, sizeof(stEv));
        stEv.eSrc = eSrc;
        stEv.eReason = stAtt.eReason;
        stEv.eLevel = stAtt.eLevel;
        stEv.bExplore = bExplore;
        stEv.bInflate = bSelfInflated;
        if (DM_TRUE == pstR->bHasRating)
        {
          stEv.dRating = (double)pstR->u8Rating;
          stEv.bHasRating = DM_TRUE;
        }
        else
        {
          stEv.bPass = DM_FALSE;
          stEv.bHasPass = DM_TRUE;
        }
        dao__ev_vec_push(pstCtx->pstEvs, pstR->i64At, stAtt.pcCard, &stEv);
      }
      else if ((DM_TRUE == bSelfInflated) &&
               (DM_FALSE ==
                dao_attr_is_explicit_none((NULL != stReq.pstRep) ? stReq.pstRep->pcCard : NULL)) &&
               (DAO_REASON_OFF_SCRIPT != stAtt.eReason))
      {
        /* F2: 0 叶卡连坐；仅对真正未归因且自评虚高的驳回向非道卡发射纯 bInflate 事件（0 扣分、0 虚增 u32Ext） */
        dao_sv_st stChosen;
        size_t uC = 0u;
        dao_sv_init(&stChosen);
        (void)dao_state_task_chosen_cards(pstT, &stChosen);
        for (uC = 0u; uC < stChosen.uLen; uC++)
        {
          const dao_card_st *pstCard = dao_lib_get(pstCtx->pstLib, stChosen.ppcItems[uC]);
          if ((NULL == pstCard) || (DAO_LAYER_DAO == pstCard->eLayer))
          {
            continue;
          }
          memset(&stEv, 0, sizeof(stEv));
          stEv.eSrc = DAO_SRC_NONE;
          stEv.bInflate = DM_TRUE;
          dao__ev_vec_push(pstCtx->pstEvs, pstR->i64At, stChosen.ppcItems[uC], &stEv);
        }
        dao_sv_free(&stChosen);
        bEmittedUnattrInflate = DM_TRUE;
      }
      {
        size_t uE = 0u;
        for (uE = 0u; uE < pstR->uExtraProblemsLen; uE++)
        {
          dao__attr_res_st stExtraAtt;
          dao_sb_clear(&stSrcKey);
          (void)dao_sb_appendf(&stSrcKey, "review:%s#%zu", pstR->pcId, uE + 2u);
          stReq.pcSource = stSrcKey.pcData;
          stReq.pstRep = &pstR->pstExtraProblems[uE];
          dao__resolve_attr(pstCtx, &stReq, &stExtraAtt);
          if (NULL != stExtraAtt.pcCard)
          {
            memset(&stEv, 0, sizeof(stEv));
            stEv.eSrc = eSrc;
            stEv.eReason = stExtraAtt.eReason;
            stEv.eLevel = stExtraAtt.eLevel;
            stEv.bExplore = bExplore;
            stEv.bInflate = bSelfInflated;
            if (DM_TRUE == pstR->bHasRating)
            {
              stEv.dRating = (double)pstR->u8Rating;
              stEv.bHasRating = DM_TRUE;
            }
            else
            {
              stEv.bPass = DM_FALSE;
              stEv.bHasPass = DM_TRUE;
            }
            dao__ev_vec_push(pstCtx->pstEvs, pstR->i64At, stExtraAtt.pcCard, &stEv);
          }
          else if ((DM_FALSE == bEmittedUnattrInflate) && (DM_TRUE == bSelfInflated) &&
                   (DM_FALSE == dao_attr_is_explicit_none(pstR->pstExtraProblems[uE].pcCard)) &&
                   (DAO_REASON_OFF_SCRIPT != stExtraAtt.eReason))
          {
            dao_sv_st stChosen;
            size_t uC = 0u;
            dao_sv_init(&stChosen);
            (void)dao_state_task_chosen_cards(pstT, &stChosen);
            for (uC = 0u; uC < stChosen.uLen; uC++)
            {
              const dao_card_st *pstCard = dao_lib_get(pstCtx->pstLib, stChosen.ppcItems[uC]);
              if ((NULL == pstCard) || (DAO_LAYER_DAO == pstCard->eLayer))
              {
                continue;
              }
              memset(&stEv, 0, sizeof(stEv));
              stEv.eSrc = DAO_SRC_NONE;
              stEv.bInflate = DM_TRUE;
              dao__ev_vec_push(pstCtx->pstEvs, pstR->i64At, stChosen.ppcItems[uC], &stEv);
            }
            dao_sv_free(&stChosen);
            bEmittedUnattrInflate = DM_TRUE;
          }
        }
      }
      dao_sb_free(&stSrcKey);
    }
  }
  dao_sb_free(&stKey);
  dao_sv_free(&stSeen);
  return;
}

static void dao__collect_aux_evidence(dm_in const dao__collect_ctx_st *pstCtx)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstCtx->pstSt->uJudgsLen; uIdx++)
  {
    const dao_judgment_st *pstJ = &pstCtx->pstSt->pstJudgs[uIdx];
    const dao_json_st *pstAns = dao_judgment_answer(pstJ);
    int64 i64At = (pstJ->uResLen > 0u) ? pstJ->pstResList[pstJ->uResLen - 1u].i64At : pstJ->i64At;

    if (0 == strcmp(pstJ->pcKind, "\xe6\x9c\x89\xe5\x8d\xa1\xe4\xb8\x8d\xe7\x94\xa8"))
    {
      const dao_json_st *pstM = dao_json_obj_get(pstAns, "misused");
      const dao_json_st *pstC = dao_json_obj_get(pstAns, "card");
      if ((NULL != pstM) && (DAO_JSON_BOOL == pstM->eType) && (DM_TRUE == pstM->u.bVal) &&
          (NULL != pstC) && (DAO_JSON_STR == pstC->eType))
      {
        dao_score_ev_st stEv;
        memset(&stEv, 0, sizeof(stEv));
        stEv.eSrc = DAO_SRC_SELF;
        stEv.eReason = DAO_REASON_OFF_SCRIPT;
        stEv.dRating = 3.0;
        stEv.bHasRating = DM_TRUE;
        dao__ev_vec_push(pstCtx->pstEvs, i64At, pstC->u.pcStr, &stEv);
      }
    }
    else if ((0 ==
              strcmp(pstJ->pcKind,
                     "\xe4\xb8\xa5\xe9\x87\x8d\xe9\x97\xae\xe9\xa2\x98\xe5\xa4\x84\xe7\x90\x86")) &&
             (pstJ->uResLen > 0u))
    {
      const dao_json_st *pstH = dao_json_obj_get(pstAns, "handled");
      const dao_json_st *pstC = dao_json_obj_get(pstJ->pstSubject, "card");
      if ((NULL != pstH) && (DAO_JSON_BOOL == pstH->eType) && (DM_TRUE == pstH->u.bVal) &&
          (NULL != pstC) && (DAO_JSON_STR == pstC->eType))
      {
        dao_score_ev_st stEv;
        memset(&stEv, 0, sizeof(stEv));
        stEv.bFix = DM_TRUE;
        dao__ev_vec_push(pstCtx->pstEvs, i64At, pstC->u.pcStr, &stEv);
      }
    }
  }
  for (uIdx = 0u; uIdx < pstCtx->pstSt->stClosedTrigs.uLen; uIdx++)
  {
    const char *pcKey = pstCtx->pstSt->stClosedTrigs.pstItems[uIdx].pcKey;
    const char *pcPrefix = "trg:\xe4\xb8\xa5\xe9\x87\x8d:";
    size_t uPreLen = strlen(pcPrefix);
    if ((NULL != pcKey) && (0 == strncmp(pcKey, pcPrefix, uPreLen)) && ('\0' != pcKey[uPreLen]))
    {
      const char *pcTs = dao_kv_get(&pstCtx->pstSt->stClosedTrigTs, pcKey);
      int64 i64Ts = (NULL != pcTs)
                        ? strtoll(pcTs, NULL, 10)
                        : ((DM_TRUE == pstCtx->pstSt->bHasLastTs) ? pstCtx->pstSt->i64LastTs : 0);
      dao_score_ev_st stEv;
      memset(&stEv, 0, sizeof(stEv));
      stEv.bFix = DM_TRUE;
      dao__ev_vec_push(pstCtx->pstEvs, i64Ts, pcKey + uPreLen, &stEv);
    }
  }
  for (uIdx = 0u; uIdx < pstCtx->pstSt->uWritesLen; uIdx++)
  {
    const dao_written_st *pstW = &pstCtx->pstSt->pstWrites[uIdx];
    if (0 == strcmp(pstW->pcChange, "\xe5\xae\x9e\xe8\xb4\xa8"))
    {
      dao_score_ev_st stEv;
      memset(&stEv, 0, sizeof(stEv));
      stEv.bRevise = DM_TRUE;
      dao__ev_vec_push(pstCtx->pstEvs, pstW->i64At, pstW->pcCard, &stEv);
    }
  }
  return;
}

typedef struct dao__eng_slot
{
  const char *pcId;
  dao_score_engine_st stEng;
  int64 i64LastUsed;
  bool_t bHasLastUsed;
} dao__eng_slot_st;

static int dao__cmp_eng_slot(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao__eng_slot_st *pstA = (const dao__eng_slot_st *)pvA;
  const dao__eng_slot_st *pstB = (const dao__eng_slot_st *)pvB;

  return strcmp(pstA->pcId, pstB->pcId);
}

static dao__eng_slot_st *dao__find_eng_slot(dm_io dao__eng_slot_st *pstSlots, dm_in size_t uSlots,
                                            dm_in const char *pcCardId)
{
  size_t uLo = 0u;
  size_t uHi = uSlots;

  if ((NULL == pstSlots) || (NULL == pcCardId))
  {
    return NULL;
  }
  while (uLo < uHi)
  {
    size_t uMid = uLo + ((uHi - uLo) >> 1u);
    int iCmp = strcmp(pcCardId, pstSlots[uMid].pcId);
    if (0 == iCmp)
    {
      return &pstSlots[uMid];
    }
    if (iCmp < 0)
    {
      uHi = uMid;
    }
    else
    {
      uLo = uMid + 1u;
    }
  }
  return NULL;
}

dao_err_code_et dao_score_compute(dm_in const dao_lib_st *pstLib,
                                  dm_in const dao_state_st *pstState,
                                  dm_in const dao_config_st *pstCfg, dm_out dao_scores_st *pstOut)
{
  dao_config_st stDefCfg;
  const dao_config_st *pstUseCfg = pstCfg;
  dao__ev_vec_st stEvs;
  dao__collect_ctx_st stCtx;
  dao__eng_slot_st *pstSlots = NULL;
  size_t uSlots = 0u;
  size_t uIdx = 0u;
  int64 i64Now = 0;
  int64 i64Horizon = 0;
  int64 i64Span = 0;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pstLib) || (NULL == pstState))
  {
    return DAO_ERR_ARGS;
  }
  if (NULL == pstUseCfg)
  {
    (void)dao_config_default(&stDefCfg);
    pstUseCfg = &stDefCfg;
  }
  memset(&stEvs, 0, sizeof(stEvs));
  stCtx.pstLib = pstLib;
  stCtx.pstSt = pstState;
  stCtx.pstCfg = pstUseCfg;
  stCtx.pstEvs = &stEvs;
  dao__collect_task_evidence(&stCtx);
  dao__collect_review_evidence(&stCtx);
  dao__collect_aux_evidence(&stCtx);
  if (stEvs.uLen > 1u)
  {
    qsort(stEvs.pstItems, stEvs.uLen, sizeof(dao__ev_rec_st), dao__cmp_ev_rec);
  }

  pstSlots = (dao__eng_slot_st *)dao_mem_calloc((pstLib->uLen > 0u) ? pstLib->uLen : 1u,
                                                sizeof(dao__eng_slot_st), DAO_MEM_TAG_STATE);
  if (NULL == pstSlots)
  {
    for (uIdx = 0u; uIdx < stEvs.uLen; uIdx++)
    {
      dao_mem_free(stEvs.pstItems[uIdx].pcCard);
    }
    dao_mem_free(stEvs.pstItems);
    if (NULL == pstCfg)
    {
      dao_config_free(&stDefCfg);
    }
    return DAO_ERR_IO;
  }
  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    if (DAO_LAYER_NONE != pstLib->pstCards[uIdx].eLayer)
    {
      pstSlots[uSlots].pcId = pstLib->pstCards[uIdx].pcId;
      dao_score_engine_init(pstLib->pstCards[uIdx].eLayer, &pstUseCfg->stScore,
                            &pstSlots[uSlots].stEng);
      uSlots++;
    }
  }
  if (uSlots > 1u)
  {
    qsort(pstSlots, uSlots, sizeof(dao__eng_slot_st), dao__cmp_eng_slot);
  }
  for (uIdx = 0u; uIdx < stEvs.uLen; uIdx++)
  {
    dao__eng_slot_st *pstSlot = dao__find_eng_slot(pstSlots, uSlots, stEvs.pstItems[uIdx].pcCard);
    if (NULL != pstSlot)
    {
      (void)dao_score_engine_apply(&pstSlot->stEng, &stEvs.pstItems[uIdx].stEv,
                                   &pstUseCfg->stScore);
      if (DM_TRUE == stEvs.pstItems[uIdx].stEv.bUse)
      {
        pstSlot->i64LastUsed = stEvs.pstItems[uIdx].i64At;
        pstSlot->bHasLastUsed = DM_TRUE;
      }
    }
    dao_mem_free(stEvs.pstItems[uIdx].pcCard);
  }
  dao_mem_free(stEvs.pstItems);

  i64Now = (DM_TRUE == pstState->bHasLastTs) ? pstState->i64LastTs : 0;
  i64Horizon = (int64)pstUseCfg->stScore.u64LongUnusedDays * 86400000LL;
  i64Span = (DM_TRUE == pstState->bHasFirstTs) ? (i64Now - pstState->i64FirstTs) : 0;
  if (uSlots > 0u)
  {
    size_t uFinishedTasks = 0u;
    size_t uT = 0u;
    for (uT = 0u; uT < pstState->uTasksLen; uT++)
    {
      if (DM_TRUE == pstState->pstTasks[uT].bHasFinish)
      {
        uFinishedTasks++;
      }
    }
    pstOut->pstItems =
        (dao_card_score_st *)dao_mem_calloc(uSlots, sizeof(dao_card_score_st), DAO_MEM_TAG_STATE);
    if (NULL != pstOut->pstItems)
    {
      pstOut->uLen = uSlots;
      pstOut->uCap = uSlots;
      for (uIdx = 0u; uIdx < uSlots; uIdx++)
      {
        dao_card_score_st *pstCs = &pstOut->pstItems[uIdx];
        const dao_score_engine_st *pstE = &pstSlots[uIdx].stEng;
        const dao_card_st *pstCard = dao_lib_get(pstLib, pstSlots[uIdx].pcId);
        bool_t bEligible = DM_TRUE;
        size_t uD = 0u;
        pstCs->pcId = dao_strdup_tag(pstSlots[uIdx].pcId, DAO_MEM_TAG_STATE);
        pstCs->eLayer = pstE->eLayer;
        pstCs->dScore =
            dao__round_half_away(dao_score_engine_total(pstE, &pstUseCfg->stScore), 10.0);
        pstCs->eState = pstE->eState;
        pstCs->u32Uses = pstE->u32Uses;
        for (uD = 0u; uD < 4u; uD++)
        {
          pstCs->adDims[uD] =
              dao__round_half_away(dao_score_engine_dim(pstE, uD, &pstUseCfg->stScore), 10.0);
        }
        pstCs->bSevere = pstE->bSevere;
        pstCs->u32Gaps = pstE->u32Gaps;
        pstCs->dSelfWeight = dao__round_half_away(pstE->dSelfW, 100.0);
        pstCs->u32Boost = pstE->u32Boost;
        pstCs->bRated = (pstE->u32Ext > 0u) ? DM_TRUE : DM_FALSE;
        pstCs->u32Revisions = pstE->u32Revs;
        pstCs->i64LastUsed = pstSlots[uIdx].i64LastUsed;
        pstCs->bHasLastUsed = pstSlots[uIdx].bHasLastUsed;

        /* F4: 整层豁免 DAO_LAYER_SHI + 退役豁免 + 活跃子孙道根卡豁免 + 活跃流门槛 + 域归属 + 双时钟 */
        if ((NULL == pstCard) || (DAO_LIFE_RETIRED == pstCard->u32Lifecycle) ||
            (DAO_LAYER_SHI == pstCard->eLayer))
        {
          bEligible = DM_FALSE;
        }
        if ((DM_TRUE == bEligible) && (DAO_LAYER_DAO == pstCard->eLayer))
        {
          dao_sv_st stDesc;
          size_t uK = 0u;
          dao_sv_init(&stDesc);
          dao_session_descendants(pstLib, pstCard->pcId, &stDesc);
          for (uK = 0u; uK < stDesc.uLen; uK++)
          {
            const dao__eng_slot_st *pstDescSlot =
                dao__find_eng_slot(pstSlots, uSlots, stDesc.ppcItems[uK]);
            if ((NULL != pstDescSlot) && (pstDescSlot->stEng.u32Uses > 0u))
            {
              bEligible = DM_FALSE;
              break;
            }
          }
          dao_sv_free(&stDesc);
        }
        if ((DM_TRUE == bEligible) &&
            (uFinishedTasks < (size_t)pstUseCfg->stScore.u32LongUnusedMinFlowTasks))
        {
          bEligible = DM_FALSE;
        }
        if ((DM_TRUE == bEligible) && (DM_TRUE == pstUseCfg->stScore.bLongUnusedFlowOwnedOnly) &&
            (NULL != pstLib->pcFlow) && ('\0' != pstLib->pcFlow[0]))
        {
          uint8 u8ExpectedDom =
              (0 == strcmp(pstLib->pcFlow, "ti")) ? DAO_DOMAIN_TI : DAO_DOMAIN_YONG;
          if (pstCard->u8Domain != u8ExpectedDom)
          {
            bEligible = DM_FALSE;
          }
        }
        if (DM_TRUE == bEligible)
        {
          uint32 uTaskWin = pstUseCfg->stScore.u32LongUnusedTaskWindow;
          int64 i64AntiBurstFloor = i64Horizon / 3LL;
          if (i64AntiBurstFloor > (7LL * 86400000LL))
          {
            i64AntiBurstFloor = 7LL * 86400000LL;
          }
          if (DM_TRUE == pstCs->bHasLastUsed)
          {
            int64 i64Elapsed = i64Now - pstCs->i64LastUsed;
            size_t uSince = 0u;
            if (uTaskWin > 0u)
            {
              for (uT = 0u; uT < pstState->uTasksLen; uT++)
              {
                if ((DM_TRUE == pstState->pstTasks[uT].bHasFinish) &&
                    (pstState->pstTasks[uT].stFinish.i64At > pstCs->i64LastUsed))
                {
                  uSince++;
                }
              }
            }
            pstCs->bLongUnused =
                ((i64Elapsed > i64Horizon) ||
                 ((uTaskWin > 0u) && (uSince >= (size_t)uTaskWin) &&
                  (i64Elapsed >= i64AntiBurstFloor)))
                    ? DM_TRUE
                    : DM_FALSE;
          }
          else
          {
            pstCs->bLongUnused =
                ((i64Span > i64Horizon) ||
                 ((uTaskWin > 0u) && (uFinishedTasks >= (size_t)uTaskWin) &&
                  (i64Span >= i64AntiBurstFloor)))
                    ? DM_TRUE
                    : DM_FALSE;
          }
        }
        else
        {
          pstCs->bLongUnused = DM_FALSE;
        }
      }
    }
  }
  dao_mem_free(pstSlots);
  if (NULL == pstCfg)
  {
    dao_config_free(&stDefCfg);
  }
  return DAO_ERR_OK;
}

const dao_card_score_st *dao_scores_find(dm_in const dao_scores_st *pstScores,
                                         dm_in const char *pcCardId)
{
  size_t uLo = 0u;
  size_t uHi = 0u;

  if ((NULL == pstScores) || (NULL == pcCardId) || (0u == pstScores->uLen))
  {
    return NULL;
  }
  uHi = pstScores->uLen;
  while (uLo < uHi)
  {
    size_t uMid = uLo + ((uHi - uLo) >> 1u);
    int iCmp = strcmp(pcCardId, pstScores->pstItems[uMid].pcId);
    if (0 == iCmp)
    {
      return &pstScores->pstItems[uMid];
    }
    if (iCmp < 0)
    {
      uHi = uMid;
    }
    else
    {
      uLo = uMid + 1u;
    }
  }
  return NULL;
}

void dao_scores_free(dm_io dao_scores_st *pstScores)
{
  size_t uIdx = 0u;

  if (NULL == pstScores)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstScores->uLen; uIdx++)
  {
    dao_mem_free(pstScores->pstItems[uIdx].pcId);
  }
  dao_mem_free(pstScores->pstItems);
  memset(pstScores, 0, sizeof(*pstScores));
  return;
}
