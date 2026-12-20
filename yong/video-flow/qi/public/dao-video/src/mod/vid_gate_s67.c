/**
 ******************************************************************************
 * @file    vid_gate_s67.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   S6 粗剪与 S7 成片阶段门禁实现（与 stage_gate.py 逐项齐平）。
 ******************************************************************************
 */

#include "vid_gate_priv.h"

#include <math.h>   /* fabs */
#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / strncmp / strstr / strlen / memcpy */

#define DV__S6_LIST_CAP 15u

typedef struct
{
  const char *pcP;
  const char *pcAr;
  int64 i64F0;
  int64 i64F1;
  double dSpeed;
  bool_t bUsed;
} dv__speed_exc_st;

static void dv__sb_list_add(dm_io dv_sb_st *pstSb, dm_io size_t *puCnt, dm_in size_t uCap,
                            dm_in const char *pcEntry)
{
  if ((NULL == pstSb) || (NULL == puCnt) || (NULL == pcEntry) || ('\0' == pcEntry[0]))
  {
    return;
  }
  if (*puCnt < uCap)
  {
    if (*puCnt > 0u)
    {
      (void)dv_sb_append(pstSb, "; ");
    }
    (void)dv_sb_append(pstSb, pcEntry);
  }
  else if (*puCnt == uCap)
  {
    (void)dv_sb_append(pstSb, "...");
  }
  (*puCnt)++;
  return;
}

static const char *dv__s6_plan_block_id(dm_in const dv_json_st *pstHostItem)
{
  const dv_json_st *pstA = dv_json_obj_get(pstHostItem, "a");

  if ((NULL != pstA) && (DV_JSON_ARR == pstA->eType) && (pstA->u.stArr.uLen > 0u) &&
      (NULL != pstA->u.stArr.ppstItems[0]) && (DV_JSON_STR == pstA->u.stArr.ppstItems[0]->eType))
  {
    return pstA->u.stArr.ppstItems[0]->u.pcStr;
  }
  return dv_jget_str(pstHostItem, "p");
}

static size_t dv__s6_load_speed_exc(dm_io dv_gate_ctx_st *pstG, dm_out dv__speed_exc_st **ppstOut)
{
  const dv_json_st *pstRaw =
      (NULL != pstG->pstDec) ? dv_json_obj_get(pstG->pstDec, "host_speed_\xe4\xbe\x8b\xe5\xa4\x96")
                             : NULL;
  dv__speed_exc_st *pstArr = NULL;
  size_t uCnt = 0u;
  size_t uI = 0u;

  *ppstOut = NULL;
  if ((NULL == pstRaw) || (DV_JSON_NULL == pstRaw->eType))
  {
    return 0u;
  }
  if (DV_JSON_ARR != pstRaw->eType)
  {
    (void)dv_sv_push(&pstG->stMissingDec,
                     "host_speed_\xe4\xbe\x8b\xe5\xa4\x96 must be a JSON array");
    return 0u;
  }
  if (0u == pstRaw->u.stArr.uLen)
  {
    return 0u;
  }
  pstArr = (dv__speed_exc_st *)dv_mem_calloc(pstRaw->u.stArr.uLen, sizeof(dv__speed_exc_st),
                                             DV_MEM_TAG_GATE);
  if (NULL == pstArr)
  {
    return 0u;
  }
  for (uI = 0u; uI < pstRaw->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstE = pstRaw->u.stArr.ppstItems[uI];
    const char *pcP = dv_jget_str(pstE, "p");
    const char *pcAr = dv_jget_str(pstE, "ar");
    const char *pcSrc = dv_jget_str(pstE, "\xe6\x9d\xa5\xe6\xba\x90");
    int64 i64F0 = 0;
    int64 i64F1 = 0;
    double dSpd = 0.0;
    bool_t bOk = (NULL != pcP) && ('\0' != pcP[0]) && (NULL != pcAr) && ('\0' != pcAr[0]) &&
                 (NULL != pcSrc) && (dv_utf8_trimmed_char_count(pcSrc) > 0u) &&
                 (DM_TRUE == dv_jget_i64(pstE, "f0", &i64F0)) &&
                 (DM_TRUE == dv_jget_i64(pstE, "f1", &i64F1)) && (i64F0 <= i64F1) &&
                 (DM_TRUE == dv_jget_num(pstE, "speed", &dSpd)) && (dSpd > 0.0);
    if (DM_FALSE == bOk)
    {
      (void)dv_sv_push(&pstG->stMissingDec, "host_speed_\xe4\xbe\x8b\xe5\xa4\x96 entry missing "
                                            "required p/ar/f0<=f1/speed/\xe6\x9d\xa5\xe6\xba\x90");
      continue;
    }
    pstArr[uCnt].pcP = pcP;
    pstArr[uCnt].pcAr = pcAr;
    pstArr[uCnt].i64F0 = i64F0;
    pstArr[uCnt].i64F1 = i64F1;
    pstArr[uCnt].dSpeed = dSpd;
    pstArr[uCnt].bUsed = DM_FALSE;
    uCnt++;
  }
  *ppstOut = pstArr;
  return uCnt;
}

static bool_t dv__s6_lookup_block_speed(dm_in const dv_json_st *pstHs, dm_in const char *pcP,
                                        dm_out double *pdOut)
{
  const char *pcBestKey = NULL;
  double dBestVal = 0.0;
  size_t uI = 0u;

  if (NULL == pstHs)
  {
    return DM_FALSE;
  }
  if ((DV_JSON_INT == pstHs->eType) || (DV_JSON_FLOAT == pstHs->eType))
  {
    *pdOut = pstHs->u.stNum.dVal;
    return (*pdOut > 0.0) ? DM_TRUE : DM_FALSE;
  }
  if ((DV_JSON_OBJ != pstHs->eType) || (NULL == pcP))
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dv_jget_num(pstHs, pcP, pdOut))
  {
    return (*pdOut > 0.0) ? DM_TRUE : DM_FALSE;
  }
  for (uI = 0u; uI < pstHs->u.stObj.uLen; uI++)
  {
    const char *pcK = pstHs->u.stObj.pstItems[uI].pcKey;
    const dv_json_st *pstV = pstHs->u.stObj.pstItems[uI].pstVal;
    if (((DV_JSON_INT == pstV->eType) || (DV_JSON_FLOAT == pstV->eType)) &&
        (strcmp(pcK, pcP) <= 0) && ((NULL == pcBestKey) || (strcmp(pcK, pcBestKey) > 0)))
    {
      pcBestKey = pcK;
      dBestVal = pstV->u.stNum.dVal;
    }
  }
  if ((NULL != pcBestKey) && (dBestVal > 0.0))
  {
    *pdOut = dBestVal;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dv__s6_match_speed_exc(dm_in const dv_json_st *pstSeg, dm_io dv__speed_exc_st *pstExc,
                                     dm_in size_t uExcLen, dm_out double *pdExpOut)
{
  const char *pcP = dv_jget_str(pstSeg, "p");
  const char *pcAr = dv_jget_str(pstSeg, "ar");
  int64 i64F0 = 0;
  int64 i64F1 = 0;
  size_t uE = 0u;

  if ((NULL == pcP) || (NULL == pcAr) || (DM_FALSE == dv_jget_i64(pstSeg, "f0", &i64F0)) ||
      (DM_FALSE == dv_jget_i64(pstSeg, "f1", &i64F1)))
  {
    return DM_FALSE;
  }
  for (uE = 0u; uE < uExcLen; uE++)
  {
    if ((0 == strcmp(pstExc[uE].pcP, pcP)) && (0 == strcmp(pstExc[uE].pcAr, pcAr)) &&
        (pstExc[uE].i64F0 <= i64F0) && ((i64F1 - 1) <= pstExc[uE].i64F1))
    {
      pstExc[uE].bUsed = DM_TRUE;
      *pdExpOut = pstExc[uE].dSpeed;
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dv__s6_check_host_block_keys(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstHs,
                                         dm_in const dv_json_st *pstHostSpec)
{
  dv_sb_st stLack;
  size_t uLack = 0u;
  size_t uI = 0u;

  if ((DV_JSON_OBJ != pstHs->eType) || (NULL == pstHostSpec) || (DV_JSON_ARR != pstHostSpec->eType))
  {
    return;
  }
  dv_sb_init(&stLack);
  for (uI = 0u; uI < pstHostSpec->u.stArr.uLen; uI++)
  {
    const char *pcBlk = dv__s6_plan_block_id(pstHostSpec->u.stArr.ppstItems[uI]);
    double dTmp = 0.0;
    if ((NULL != pcBlk) && (DM_FALSE == dv_jget_num(pstHs, pcBlk, &dTmp)))
    {
      dv__sb_list_add(&stLack, &uLack, DV__S6_LIST_CAP, pcBlk);
    }
  }
  dv_gate_row(pstG, "S6 host_speed block keys", "all host blocks specified",
              (0u == uLack) ? "ok" : stLack.pcData,
              (0u == uLack) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  dv_sb_free(&stLack);
  return;
}

static void dv__s6_host_speed(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstPlan,
                              dm_in const dv_json_st *pstSegs)
{
  const dv_json_st *pstHs =
      (NULL != pstG->pstDec) ? dv_json_obj_get(pstG->pstDec, "host_speed") : NULL;
  dv__speed_exc_st *pstExc = NULL;
  size_t uExcLen = 0u;
  size_t uFailSpd = 0u;
  size_t uJudgeSpd = 0u;
  size_t uUnusedExc = 0u;
  size_t uOffCnt = 0u;
  size_t uI = 0u;
  dv_sb_st stOff;
  dv_sb_st stNote;

  if ((NULL == pstHs) || ((DV_JSON_OBJ != pstHs->eType) && (DV_JSON_INT != pstHs->eType) &&
                          (DV_JSON_FLOAT != pstHs->eType)))
  {
    (void)dv_sv_push(&pstG->stMissingDec, "missing decision: host_speed");
    dv_gate_row(pstG, "S6 host_speed", "host_speed in decision", "missing or invalid type",
                DV__VERDICT_FAIL);
    return;
  }
  dv__s6_check_host_block_keys(pstG, pstHs, dv_json_obj_get(pstPlan, "host"));
  uExcLen = dv__s6_load_speed_exc(pstG, &pstExc);
  dv_sb_init(&stOff);
  dv_sb_init(&stNote);
  for (uI = 0u;
       (NULL != pstSegs) && (DV_JSON_ARR == pstSegs->eType) && (uI < pstSegs->u.stArr.uLen); uI++)
  {
    const dv_json_st *pstS = pstSegs->u.stArr.ppstItems[uI];
    const char *pcKind = dv_jget_str(pstS, "kind");
    const char *pcP = dv_jget_str(pstS, "p");
    double dSpd = 0.0;
    double dExp = 0.0;
    double dT0 = 0.0;
    bool_t bHasExp = DM_FALSE;

    if ((NULL == pcKind) || ((0 != strcmp(pcKind, "aroll")) && (0 != strcmp(pcKind, "host"))) ||
        (DM_FALSE == dv_jget_num(pstS, "speed", &dSpd)))
    {
      continue;
    }
    (void)dv_jget_num(pstS, "t0", &dT0);
    bHasExp = dv__s6_match_speed_exc(pstS, pstExc, uExcLen, &dExp);
    if (DM_FALSE == bHasExp)
    {
      bHasExp = dv__s6_lookup_block_speed(pstHs, pcP, &dExp);
    }
    if ((DM_TRUE == bHasExp) && (dExp > 1e-6))
    {
      double dRel = fabs(dSpd - dExp) / dExp;
      if (dRel > 0.01)
      {
        char acBuf[96];
        (void)snprintf(acBuf, sizeof(acBuf), "%s@%.1fs %.3g(expect %.3g)",
                       (NULL != pcP) ? pcP : "?", dT0, dSpd, dExp);
        dv_gate_utf8_trim_tail(acBuf);
        dv__sb_list_add(&stOff, &uOffCnt, DV__S6_LIST_CAP, acBuf);
        if (dRel > 0.05)
        {
          uFailSpd++;
        }
        else
        {
          uJudgeSpd++;
        }
      }
    }
  }
  for (uI = 0u; uI < uExcLen; uI++)
  {
    if (DM_FALSE == pstExc[uI].bUsed)
    {
      uUnusedExc++;
    }
  }
  if (uJudgeSpd > 0u)
  {
    (void)dv_sb_append(&stNote, "1%-5% diff needs review; >5% fails");
  }
  if (uUnusedExc > 0u)
  {
    if (stNote.uLen > 0u)
    {
      (void)dv_sb_append(&stNote, "; ");
    }
    (void)dv_sb_appendf(&stNote, "%zu unused host_speed exception(s)", uUnusedExc);
  }
  dv_mem_free(pstExc);
  {
    const char *pcAct =
        (uOffCnt > 0u) ? stOff.pcData : ((uUnusedExc > 0u) ? "unused host_speed exception" : "ok");
    const char *pcVerd =
        (uFailSpd > 0u)
            ? DV__VERDICT_FAIL
            : (((uJudgeSpd > 0u) || (uUnusedExc > 0u)) ? DV__VERDICT_JUDGE : DV__VERDICT_PASS);
    dv_gate_row(pstG, "S6 host_speed match", "diff <= 5%", pcAct, pcVerd);
    dv_gate_set_last_note(pstG, (stNote.uLen > 0u) ? stNote.pcData : "");
  }
  dv_sb_free(&stOff);
  dv_sb_free(&stNote);
  return;
}

static void dv__s6_plan_host(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstEdl)
{
  const dv_json_st *pstSegs = dv_json_obj_get(pstEdl, "segs");
  const dv_json_st *pstHostSpec = NULL;
  dv_sb_st stPlanP;
  dv_sb_st stMiss;
  dv_json_st *pstPlan = NULL;
  dv_error_st stErr;
  size_t uI = 0u;

  dv_err_clear(&stErr);
  dv_sb_init(&stPlanP);
  dv_sb_init(&stMiss);
  (void)dv_plat_path_join(&stPlanP, pstG->pcProj, "production/plan_v1.json");
  if (DV_ERR_OK != dv_json_parse_file(stPlanP.pcData, DV_MAX_SMALL_BYTES, &pstPlan, &stErr))
  {
    dv_gate_row(pstG, "S6 plan_v1.json", stPlanP.pcData, "missing or invalid", DV__VERDICT_FAIL);
    dv_sb_free(&stPlanP);
    dv_sb_free(&stMiss);
    return;
  }
  dv_sb_free(&stPlanP);

  pstHostSpec = dv_json_obj_get(pstPlan, "host");
  if ((NULL != pstHostSpec) && (DV_JSON_ARR == pstHostSpec->eType) && (NULL != pstSegs) &&
      (DV_JSON_ARR == pstSegs->eType))
  {
    size_t uMissHost = 0u;
    for (uI = 0u; uI < pstHostSpec->u.stArr.uLen; uI++)
    {
      const char *pcId = dv__s6_plan_block_id(pstHostSpec->u.stArr.ppstItems[uI]);
      bool_t bFound = DM_FALSE;
      size_t uK = 0u;
      if (NULL == pcId)
      {
        continue;
      }
      for (uK = 0u; uK < pstSegs->u.stArr.uLen; uK++)
      {
        const dv_json_st *pstS = pstSegs->u.stArr.ppstItems[uK];
        const char *pcKind = dv_jget_str(pstS, "kind");
        const char *pcP = dv_jget_str(pstS, "p");
        if ((NULL != pcKind) && ((0 == strcmp(pcKind, "aroll")) || (0 == strcmp(pcKind, "host"))) &&
            (NULL != pcP) && (0 == strcmp(pcP, pcId)))
        {
          bFound = DM_TRUE;
          break;
        }
      }
      if (DM_FALSE == bFound)
      {
        dv__sb_list_add(&stMiss, &uMissHost, DV__S6_LIST_CAP, pcId);
      }
    }
    dv_gate_row(pstG, "S6 plan host coverage", "all host blocks present",
                (0u == uMissHost) ? "ok" : stMiss.pcData,
                (0u == uMissHost) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }
  dv_sb_free(&stMiss);
  dv__s6_host_speed(pstG, pstPlan, pstSegs);
  dv_json_free(pstPlan);
  return;
}

static bool_t dv__s6_has_back(dm_in const dv_json_st *pstSeg)
{
  const dv_json_st *pstB = dv_json_obj_get(pstSeg, "back");

  if (NULL == pstB)
  {
    return DM_FALSE;
  }
  if (DV_JSON_BOOL == pstB->eType)
  {
    return pstB->u.bVal;
  }
  if (DV_JSON_STR == pstB->eType)
  {
    return (dv_utf8_trimmed_char_count(pstB->u.pcStr) > 0u) ? DM_TRUE : DM_FALSE;
  }
  return DM_FALSE;
}

static bool_t dv__s6_dup_broll_missing_back(dm_in const dv_json_st *pstSegs, dm_in size_t uIdx)
{
  const dv_json_st *pstX = pstSegs->u.stArr.ppstItems[uIdx];
  const char *pcMd5 = dv_jget_str(pstX, "md5");
  int64 i64Idx = 0;
  size_t uK = 0u;

  if ((NULL == pcMd5) || (DM_FALSE == dv_jget_i64(pstX, "idx", &i64Idx)))
  {
    return DM_FALSE;
  }
  for (uK = 0u; uK < uIdx; uK++)
  {
    const dv_json_st *pstPrev = pstSegs->u.stArr.ppstItems[uK];
    const char *pcPKind = dv_jget_str(pstPrev, "kind");
    const char *pcPMd5 = dv_jget_str(pstPrev, "md5");
    int64 i64PIdx = 0;
    if ((NULL != pcPKind) && (0 == strcmp(pcPKind, "broll")) && (NULL != pcPMd5) &&
        (0 == strcmp(pcMd5, pcPMd5)) && (DM_TRUE == dv_jget_i64(pstPrev, "idx", &i64PIdx)) &&
        (i64Idx == i64PIdx))
    {
      return (DM_FALSE == dv__s6_has_back(pstX)) ? DM_TRUE : DM_FALSE;
    }
  }
  return DM_FALSE;
}

typedef struct
{
  dv_sb_st stNoReason;
  dv_sb_st stBacks;
  dv_sb_st stShort;
  dv_sb_st stSlow;
  dv_sb_st stTemp;
  dv_sb_st stFill;
  size_t uBrollCnt;
  size_t uNoReason;
  size_t uBacks;
  size_t uShortFail;
  size_t uShortJudge;
  size_t uShortListed;
  size_t uSlow;
  size_t uTemp;
  size_t uFill;
} dv__s6_broll_acc_st;

static void dv__s6_broll_acc_seg(dm_in const dv_json_st *pstSegs, dm_in size_t uIdx,
                                 dm_in double dFps, dm_io dv__s6_broll_acc_st *pstA)
{
  const dv_json_st *pstX = pstSegs->u.stArr.ppstItems[uIdx];
  const char *pcP = dv_jget_str(pstX, "p");
  const char *pcRef = dv_jget_str(pstX, "ref");
  const char *pcNote = dv_jget_str(pstX, "note");
  double dT0 = 0.0;
  double dSt0 = 0.0;
  double dSt1 = 0.0;
  double dSrcLen = 0.0;
  double dSpeed = 1.0;
  char acBuf[160];

  (void)dv_jget_num(pstX, "t0", &dT0);
  if (NULL == pcP)
  {
    pcP = "?";
  }
  if (NULL == pcRef)
  {
    pcRef = dv_jget_str(pstX, "src");
    if (NULL == pcRef)
    {
      pcRef = "";
    }
  }
  pstA->uBrollCnt++;
  if (DM_TRUE == dv__s6_dup_broll_missing_back(pstSegs, uIdx))
  {
    (void)snprintf(acBuf, sizeof(acBuf), "%s@%.1fs", pcP, dT0);
    dv_gate_utf8_trim_tail(acBuf);
    dv__sb_list_add(&pstA->stNoReason, &pstA->uNoReason, DV__S6_LIST_CAP, acBuf);
  }
  if (DM_TRUE == dv__s6_has_back(pstX))
  {
    const char *pcReason = pcNote;
    if ((NULL == pcReason) || ('\0' == pcReason[0]))
    {
      pcReason = dv_jget_str(pstX, "back");
    }
    (void)snprintf(acBuf, sizeof(acBuf), "%s@%.1fs: %s", pcP, dT0,
                   (NULL != pcReason) ? pcReason : "");
    dv_gate_utf8_trim_tail(acBuf);
    dv__sb_list_add(&pstA->stBacks, &pstA->uBacks, DV__S6_LIST_CAP, acBuf);
  }
  if ((DM_TRUE == dv_jget_num(pstX, "st0", &dSt0)) &&
      (DM_TRUE == dv_jget_num(pstX, "st1", &dSt1)) &&
      (DM_TRUE == dv_jget_num(pstX, "src_len", &dSrcLen)))
  {
    double dShort = dSrcLen - (dSt1 - dSt0 - 0.3);
    if (dShort > (1.0 / dFps))
    {
      (void)snprintf(acBuf, sizeof(acBuf), "%s@%.1fs %s -%.2fs", pcP, dT0, pcRef, dShort);
      dv_gate_utf8_trim_tail(acBuf);
      dv__sb_list_add(&pstA->stShort, &pstA->uShortListed, DV__S6_LIST_CAP, acBuf);
      if (dShort > 0.2)
      {
        pstA->uShortFail++;
      }
      else
      {
        pstA->uShortJudge++;
      }
    }
  }
  if ((DM_TRUE == dv_jget_num(pstX, "speed", &dSpeed)) && (dSpeed < 0.9))
  {
    (void)snprintf(acBuf, sizeof(acBuf), "%s %s x%.2g", pcP, pcRef, dSpeed);
    dv_gate_utf8_trim_tail(acBuf);
    dv__sb_list_add(&pstA->stSlow, &pstA->uSlow, DV__S6_LIST_CAP, acBuf);
  }
  if ((NULL != pcNote) && (NULL != strstr(pcNote, "\xe6\x9a\x82\xe4\xbb\xa3")))
  {
    (void)snprintf(acBuf, sizeof(acBuf), "%s@%.1fs %s", pcP, dT0, pcNote);
    dv_gate_utf8_trim_tail(acBuf);
    dv__sb_list_add(&pstA->stTemp, &pstA->uTemp, DV__S6_LIST_CAP, acBuf);
  }
  if ((NULL != pcNote) && (0 == strncmp(pcNote, "\xe8\xa1\xa5", 3u)))
  {
    (void)snprintf(acBuf, sizeof(acBuf), "%s@%.1fs", pcP, dT0);
    dv_gate_utf8_trim_tail(acBuf);
    dv__sb_list_add(&pstA->stFill, &pstA->uFill, DV__S6_LIST_CAP, acBuf);
  }
  return;
}

static void dv__s6_broll_emit_rows(dm_io dv_gate_ctx_st *pstG,
                                   dm_in const dv__s6_broll_acc_st *pstA)
{
  dv_gate_row(pstG, "S6 duplicate broll back reason", "0 without reason",
              (0u == pstA->uNoReason) ? "ok" : pstA->stNoReason.pcData,
              (0u == pstA->uNoReason) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  if (pstA->uBacks > 0u)
  {
    dv_gate_row(pstG, "S6 broll back list", "each back cut has reason", pstA->stBacks.pcData,
                DV__VERDICT_JUDGE);
    dv_gate_set_last_note(pstG, "\xe7\x9c\x8b\xe7\x94\xbb\xe9\x9d\xa2\xe5\x89\x8d\xe5\x90\x8e"
                                "\xe6\x98\xaf\xe5\x90\xa6\xe6\x8e\xa5\xe5\xbe\x97\xe4\xb8\x8a");
  }
  dv_gate_row(pstG, "S6 broll source length", "short <= 0.2s",
              (pstA->uShortListed > 0u) ? pstA->stShort.pcData : "ok",
              (pstA->uShortFail > 0u)
                  ? DV__VERDICT_FAIL
                  : ((pstA->uShortJudge > 0u) ? DV__VERDICT_JUDGE : DV__VERDICT_PASS));
  if (pstA->uShortListed > 0u)
  {
    dv_gate_set_last_note(pstG, "short <= 0.2s needs review; > 0.2s fails");
  }
  dv_gate_row(pstG, "S6 broll slow (<0.9x)", "review slow-motion shots",
              (0u == pstA->uSlow) ? "none" : pstA->stSlow.pcData,
              (0u == pstA->uSlow) ? DV__VERDICT_INFO : DV__VERDICT_JUDGE);
  if (pstA->uTemp > 0u)
  {
    dv_gate_row(pstG, "S6 placeholder broll (\xe6\x9a\x82\xe4\xbb\xa3)",
                "replace with final shot or justify", pstA->stTemp.pcData, DV__VERDICT_JUDGE);
  }
  if (pstA->uFill > 0u)
  {
    dv_sb_st stAct;
    dv_sb_init(&stAct);
    (void)dv_sb_appendf(&stAct, "%zu / %zu: %s", pstA->uFill, pstA->uBrollCnt,
                        (NULL != pstA->stFill.pcData) ? pstA->stFill.pcData : "");
    dv_gate_row(pstG, "S6 fallback fill broll (\xe8\xa1\xa5)",
                "check each fill shot matches narration", stAct.pcData, DV__VERDICT_JUDGE);
    dv_sb_free(&stAct);
  }
  return;
}

static void dv__s6_gfx_checks(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstSegs,
                              dm_in double dFps)
{
  dv_sb_st stAll;
  dv_sb_st stLong;
  size_t uAll = 0u;
  size_t uLong = 0u;
  size_t uI = 0u;

  dv_sb_init(&stAll);
  dv_sb_init(&stLong);
  for (uI = 0u; uI < pstSegs->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstX = pstSegs->u.stArr.ppstItems[uI];
    const char *pcKind = dv_jget_str(pstX, "kind");
    const char *pcGfx = NULL;
    double dF0 = 0.0;
    double dF1 = 0.0;
    double dT0 = 0.0;
    double dT1 = 0.0;
    double dDur = 0.0;
    char acBuf[128];

    if ((NULL == pcKind) || (0 != strcmp(pcKind, "gfx")))
    {
      continue;
    }
    pcGfx = dv_jget_str(pstX, "gfx");
    if (NULL == pcGfx)
    {
      pcGfx = dv_jget_str(pstX, "p");
    }
    if ((DM_TRUE == dv_jget_num(pstX, "f0", &dF0)) && (DM_TRUE == dv_jget_num(pstX, "f1", &dF1)))
    {
      dDur = (dF1 - dF0) / dFps;
    }
    else if ((DM_TRUE == dv_jget_num(pstX, "t0", &dT0)) &&
             (DM_TRUE == dv_jget_num(pstX, "t1", &dT1)))
    {
      dDur = dT1 - dT0;
    }
    (void)snprintf(acBuf, sizeof(acBuf), "%s %.1fs", (NULL != pcGfx) ? pcGfx : "gfx", dDur);
    dv_gate_utf8_trim_tail(acBuf);
    dv__sb_list_add(&stAll, &uAll, 32u, acBuf);
    if (dDur > 12.0)
    {
      dv__sb_list_add(&stLong, &uLong, DV__S6_LIST_CAP, acBuf);
    }
  }
  dv_gate_row(pstG, "S6 gfx duration", "check readability", (0u == uAll) ? "none" : stAll.pcData,
              DV__VERDICT_INFO);
  if (uLong > 0u)
  {
    dv_gate_row(pstG, "S6 long gfx (>12s)", "confirm motion & readability in S7", stLong.pcData,
                DV__VERDICT_JUDGE);
  }
  dv_sb_free(&stAll);
  dv_sb_free(&stLong);
  return;
}

static void dv__s6_broll_and_gfx(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstEdl)
{
  const dv_json_st *pstSegs = dv_json_obj_get(pstEdl, "segs");
  double dFps = 30.0;
  dv__s6_broll_acc_st stAcc;
  size_t uI = 0u;

  if (DM_TRUE == dv_jget_num(pstEdl, "fps", &dFps))
  {
    if (dFps <= 0.0)
    {
      dFps = 30.0;
    }
  }
  if ((NULL == pstSegs) || (DV_JSON_ARR != pstSegs->eType))
  {
    return;
  }
  memset(&stAcc, 0, sizeof(stAcc));
  dv_sb_init(&stAcc.stNoReason);
  dv_sb_init(&stAcc.stBacks);
  dv_sb_init(&stAcc.stShort);
  dv_sb_init(&stAcc.stSlow);
  dv_sb_init(&stAcc.stTemp);
  dv_sb_init(&stAcc.stFill);
  for (uI = 0u; uI < pstSegs->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstX = pstSegs->u.stArr.ppstItems[uI];
    const char *pcKind = dv_jget_str(pstX, "kind");
    if ((NULL != pcKind) && (0 == strcmp(pcKind, "broll")))
    {
      dv__s6_broll_acc_seg(pstSegs, uI, dFps, &stAcc);
    }
  }
  dv__s6_broll_emit_rows(pstG, &stAcc);
  dv_sb_free(&stAcc.stNoReason);
  dv_sb_free(&stAcc.stBacks);
  dv_sb_free(&stAcc.stShort);
  dv_sb_free(&stAcc.stSlow);
  dv_sb_free(&stAcc.stTemp);
  dv_sb_free(&stAcc.stFill);
  dv__s6_gfx_checks(pstG, pstSegs, dFps);
  return;
}

static dv_json_st *dv__s6_auto_probe_action_index(dm_io dv_gate_ctx_st *pstG)
{
  const char *pcProjRoot = dv_jget_str(pstG->pstArgs, "projects_root");
  bool_t bHasRoot = (NULL != pcProjRoot) && ('\0' != pcProjRoot[0]);
  dv_json_st *pstActIdx = NULL;
  dv_error_st stErr;
  dv_sb_st stReal;
  dv_sb_st stP1;
  dv_sb_st stP2;
  dv_sb_st stP2Canon;
  dv_sb_st stRootCanon;
  dv_sb_st stCand;
  dv_sb_st stCandCanon;
  bool_t bProceed = DM_TRUE;

  dv_err_clear(&stErr);
  dv_sb_init(&stReal);
  dv_sb_init(&stP1);
  dv_sb_init(&stP2);
  dv_sb_init(&stP2Canon);
  dv_sb_init(&stRootCanon);
  dv_sb_init(&stCand);
  dv_sb_init(&stCandCanon);
  if ((DV_ERR_OK != dv_plat_realpath(pstG->pcProj, &stReal)) ||
      (DV_ERR_OK != dv_plat_path_parent(stReal.pcData, &stP1)) ||
      (DV_ERR_OK != dv_plat_path_parent(stP1.pcData, &stP2)) ||
      (0 == strcmp(stP1.pcData, stP2.pcData)) ||
      (DV_ERR_OK != dv_plat_realpath(stP2.pcData, &stP2Canon)))
  {
    bProceed = DM_FALSE;
  }
  if ((DM_TRUE == bProceed) && (DM_TRUE == bHasRoot))
  {
    if ((DV_ERR_OK != dv_plat_realpath(pcProjRoot, &stRootCanon)) ||
        (DM_FALSE == dv_plat_path_inside_dir(stRootCanon.pcData, stP2Canon.pcData)))
    {
      bProceed = DM_FALSE;
    }
  }
  if (DM_TRUE == bProceed)
  {
    (void)dv_plat_path_join(&stCand, stP2Canon.pcData,
                            "\xe5\x85\xb1\xe7\x94\xa8\xe7\xb4\xa0\xe6\x9d\x90/"
                            "A-roll\xe5\x8a\xa8\xe4\xbd\x9c\xe5\xba\x93/"
                            "\xe5\x8a\xa8\xe4\xbd\x9c\xe7\xb4\xa2\xe5\xbc\x95.json");
    if (DM_TRUE == dv_plat_path_exists(stCand.pcData))
    {
      bool_t bSafe = (DV_ERR_OK == dv_plat_realpath(stCand.pcData, &stCandCanon)) &&
                     (DM_TRUE == dv_plat_path_inside_dir(stP2Canon.pcData, stCandCanon.pcData)) &&
                     ((DM_FALSE == bHasRoot) ||
                      (DM_TRUE == dv_plat_path_inside_dir(stRootCanon.pcData, stCandCanon.pcData)));
      if (DM_FALSE == bSafe)
      {
        pstG->bForbidden = DM_TRUE;
        dv_gate_row(pstG, "S6 action_index auto-probe", "inside workspace sandbox",
                    "symlink escape rejected", DV__VERDICT_FAIL);
      }
      else if (DV_ERR_OK !=
               dv_json_parse_file(stCandCanon.pcData, DV_MAX_SMALL_BYTES, &pstActIdx, &stErr))
      {
        dv_gate_row(pstG, "S6 action_index auto-probe", stCand.pcData, stErr.acMessage,
                    DV__VERDICT_FAIL);
      }
    }
  }
  dv_sb_free(&stReal);
  dv_sb_free(&stP1);
  dv_sb_free(&stP2);
  dv_sb_free(&stP2Canon);
  dv_sb_free(&stRootCanon);
  dv_sb_free(&stCand);
  dv_sb_free(&stCandCanon);
  return pstActIdx;
}

static dv_json_st *dv__s6_load_action_index(dm_io dv_gate_ctx_st *pstG)
{
  const char *pcArg = dv_jget_str(pstG->pstArgs, "action_index");
  dv_json_st *pstActIdx = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  if ((NULL != pcArg) && ('\0' != pcArg[0]))
  {
    if (DV_ERR_OK != dv_json_parse_file(pcArg, DV_MAX_SMALL_BYTES, &pstActIdx, &stErr))
    {
      dv_gate_row(pstG, "S6 action_index load", pcArg, stErr.acMessage, DV__VERDICT_FAIL);
      return NULL;
    }
    return pstActIdx;
  }
  return dv__s6_auto_probe_action_index(pstG);
}

static void dv__s6_check_roughcut_notes(dm_io dv_gate_ctx_st *pstG)
{
  dv_sb_st stP;
  dv_error_st stErr;
  char *pcRaw = NULL;
  size_t uLen = 0u;
  bool_t bPass = DM_FALSE;
  bool_t bFail = DM_FALSE;

  dv_err_clear(&stErr);
  dv_sb_init(&stP);
  (void)dv_plat_path_join(&stP, pstG->pcProj,
                          "production/S6_\xe7\xb2\x97\xe5\x89\xaa\xe8\xa6\x81\xe7\x82\xb9"
                          "\xe8\xa1\xa8_v1.md");
  if (DV_ERR_OK != dv_plat_read_file(stP.pcData, DV_MAX_SMALL_BYTES, &pcRaw, &uLen, &stErr))
  {
    dv_gate_row(pstG, "S6 roughcut notes", pstG->pcVer, "missing", DV__VERDICT_FAIL);
    dv_sb_free(&stP);
    return;
  }
  if (NULL == strstr(pcRaw, pstG->pcVer))
  {
    dv_gate_row(pstG, "S6 roughcut notes", pstG->pcVer, "missing version binding",
                DV__VERDICT_FAIL);
  }
  else
  {
    (void)dv_gate_md_check_verdict_lines(pcRaw, &bPass, &bFail);
    if (DM_TRUE == bFail)
    {
      dv_gate_row(pstG, "S6 roughcut notes", "bound & not fail", DV__VERDICT_FAIL,
                  DV__VERDICT_FAIL);
      dv_gate_set_last_note(pstG, "fix issues in roughcut notes and re-verify");
    }
    else
    {
      dv_gate_row(pstG, "S6 roughcut notes", pstG->pcVer, "bound", DV__VERDICT_PASS);
    }
  }
  dv_plat_free_file_buf(pcRaw);
  dv_sb_free(&stP);
  return;
}

void dv_gate_run_s6(dm_io dv_gate_ctx_st *pstG)
{
  dv_sb_st stEdlP;
  dv_sb_st stP;
  dv_json_st *pstEdl = NULL;
  dv_json_st *pstTim = NULL;
  dv_blacklist_st stBl;
  dv_error_st stErr;
  char acEdlSha[13];
  char acFileSha[65];
  char acFileSha12[13];
  char acNote[96];

  dv_err_clear(&stErr);
  dv_sb_init(&stEdlP);
  dv_sb_init(&stP);
  (void)dv_sb_appendf(&stEdlP, "%s/review/v1/edl_%s.json", pstG->pcProj, pstG->pcVer);
  if (DV_ERR_OK != dv_json_parse_file(stEdlP.pcData, DV_MAX_EDL_BYTES, &pstEdl, &stErr))
  {
    dv_gate_row(pstG, "S6 edl", stEdlP.pcData, "missing", DV__VERDICT_FAIL);
    dv_sb_free(&stEdlP);
    dv_sb_free(&stP);
    return;
  }
  acEdlSha[0] = '\0';
  (void)dv_edl_sha_from_json(pstEdl, acEdlSha, &stErr);
  acFileSha[0] = '\0';
  acFileSha12[0] = '\0';
  if (DV_ERR_OK == dv_plat_sha256_file_hex(stEdlP.pcData, acFileSha))
  {
    memcpy(acFileSha12, acFileSha, 12u);
    acFileSha12[12] = '\0';
    dv_gate_add_output(pstG, stEdlP.pcData, acFileSha);
  }
  (void)dv_sb_appendf(&stP, "%s/review/v1/edl_missing_%s.json", pstG->pcProj, pstG->pcVer);
  {
    int64 i64MtEdl = 0;
    int64 i64MtMiss = 0;
    bool_t bStale = (DV_ERR_OK == dv_plat_file_mtime_ms(stP.pcData, &i64MtMiss)) &&
                    (DV_ERR_OK == dv_plat_file_mtime_ms(stEdlP.pcData, &i64MtEdl)) &&
                    (i64MtMiss > i64MtEdl);
    dv_gate_row(pstG, "S6 edl_missing", "0 stale missing",
                (DM_TRUE == bStale) ? "stale edl_missing" : "ok",
                (DM_TRUE == bStale) ? DV__VERDICT_FAIL : DV__VERDICT_PASS);
    (void)snprintf(acNote, sizeof(acNote), "edl_sha=%s file=%s", acEdlSha, acFileSha12);
    dv_gate_set_last_note(pstG, acNote);
  }
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_timing_%s.json", pstG->pcProj, pstG->pcVer);
  if (DV_ERR_OK == dv_json_parse_file(stP.pcData, DV_MAX_SMALL_BYTES, &pstTim, &stErr))
  {
    double dT = 0.0;
    double dE = 0.0;
    if ((DM_TRUE == dv_jget_num(pstTim, "END", &dT)) &&
        (DM_TRUE == dv_jget_num(pstEdl, "END", &dE)))
    {
      char acAct[80];
      (void)snprintf(acAct, sizeof(acAct), "edl=%.3fs timing=%.3fs", dE, dT);
      dv_gate_row(pstG, "S6 edl END vs narr_timing", "diff < 0.01s", acAct,
                  (fabs(dT - dE) < 0.01) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
    }
    dv_json_free(pstTim);
  }
  dv_bl_init(&stBl);
  if ((NULL != dv_jget_str(pstG->pstArgs, "blacklist")) &&
      ('\0' != dv_jget_str(pstG->pstArgs, "blacklist")[0]))
  {
    if (DV_ERR_OK != dv_bl_load_file(&stBl, dv_jget_str(pstG->pstArgs, "blacklist"), &stErr))
    {
      dv_gate_row(pstG, "S6 blacklist load", dv_jget_str(pstG->pstArgs, "blacklist"),
                  stErr.acMessage, DV__VERDICT_FAIL);
    }
  }
  {
    dv_json_st *pstActIdx = dv__s6_load_action_index(pstG);
    size_t uBefore = pstG->pstFindings->u.stArr.uLen;
    dv_err_code_et eArRc = dv_aroll_eval_doc(pstEdl, &stBl, pstActIdx, DM_FALSE, pstG->pstFindings);
    dv_json_free(pstActIdx);
    dv_gate_row(pstG, "S6 A-roll 5 hard rules", "0 violations",
                (DV_ERR_OK != eArRc)
                    ? "invalid edl/fps"
                    : ((pstG->pstFindings->u.stArr.uLen == uBefore) ? "ok" : "violations found"),
                ((DV_ERR_OK == eArRc) && (pstG->pstFindings->u.stArr.uLen == uBefore))
                    ? DV__VERDICT_PASS
                    : DV__VERDICT_FAIL);
  }
  {
    size_t uHits = 0u;
    (void)dv_bl_scan_json(&stBl, pstEdl, pstG->pstFindings, &uHits);
    dv_gate_row(pstG, "S6 blacklist", "0 hits", (0u == uHits) ? "ok" : "blacklist hit",
                (0u == uHits) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }
  dv_bl_free(&stBl);
  dv__s6_plan_host(pstG, pstEdl);
  dv__s6_broll_and_gfx(pstG, pstEdl);
  dv_json_free(pstEdl);

  dv__s6_check_roughcut_notes(pstG);
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S6_%s.md",
                      pstG->pcProj, pstG->pcVer);
  dv_gate_judge_md_file(pstG, "S6 independent review", stP.pcData, acEdlSha, acFileSha12);

  dv_sb_free(&stEdlP);
  dv_sb_free(&stP);
  return;
}

/* ==========================================================================
 * S7 成片门禁实现
 * ========================================================================== */

static bool_t dv__bkw_find_cp(dm_in const dv_cp_vec_st *pstSc, dm_in const dv_cp_vec_st *pstPh,
                              dm_out size_t *puMatchStartOut)
{
  size_t uI = 0u;
  size_t uJ = 0u;

  if ((0u == pstPh->uLen) || (pstPh->uLen > pstSc->uLen))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI <= (pstSc->uLen - pstPh->uLen); uI++)
  {
    bool_t bEq = DM_TRUE;
    for (uJ = 0u; uJ < pstPh->uLen; uJ++)
    {
      if (pstSc->pu32Cps[uI + uJ] != pstPh->pu32Cps[uJ])
      {
        bEq = DM_FALSE;
        break;
      }
    }
    if (DM_TRUE == bEq)
    {
      *puMatchStartOut = uI;
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dv__bkw_is_half_sentence(dm_in const char *pcSc, dm_in const dv_cp_vec_st *pstSc,
                                       dm_in size_t uEndCp)
{
  size_t uLastOff = 0u;
  uint32 u32Tmp = 0u;
  size_t uStep = 0u;

  if ((0u == uEndCp) || (uEndCp >= pstSc->uLen))
  {
    return DM_FALSE;
  }
  uLastOff = pstSc->puOrigOff[uEndCp - 1u];
  uStep = dv_utf8_decode(pcSc + uLastOff, strlen(pcSc) - uLastOff, &u32Tmp);
  return ((uLastOff + uStep) == pstSc->puOrigOff[uEndCp]) ? DM_TRUE : DM_FALSE;
}

static const char *dv__s7_find_script(dm_in const dv_json_st *pstLines, dm_in const char *pcPid)
{
  size_t uK = 0u;

  for (uK = 0u; uK < pstLines->u.stArr.uLen; uK++)
  {
    const char *pcId = dv_jget_str(pstLines->u.stArr.ppstItems[uK], "id");
    if ((NULL != pcId) && (0 == strcmp(pcId, pcPid)))
    {
      const char *pcS = dv_jget_str(pstLines->u.stArr.ppstItems[uK], "script");
      return (NULL != pcS) ? pcS : "";
    }
  }
  return "";
}

static void dv__s7_bkw(dm_io dv_gate_ctx_st *pstG)
{
  dv_sb_st stPlanP;
  dv_sb_st stTtsP;
  dv_sb_st stBad;
  dv_sb_st stHalf;
  dv_json_st *pstPlan = NULL;
  dv_json_st *pstTts = NULL;
  const dv_json_st *pstBkw = NULL;
  const dv_json_st *pstLines = NULL;
  dv_error_st stErr;
  size_t uBad = 0u;
  size_t uHalf = 0u;
  size_t uI = 0u;

  dv_err_clear(&stErr);
  dv_sb_init(&stPlanP);
  dv_sb_init(&stTtsP);
  (void)dv_plat_path_join(&stPlanP, pstG->pcProj, "production/plan_v1.json");
  (void)dv_plat_path_join(&stTtsP, pstG->pcProj, "drafts/\xe8\xaf\xbb\xe9\x9f\xb3/tts_lines.json");
  if ((DV_ERR_OK != dv_json_parse_file(stPlanP.pcData, DV_MAX_SMALL_BYTES, &pstPlan, &stErr)) ||
      (DV_ERR_OK != dv_json_parse_file(stTtsP.pcData, DV_MAX_SUB_BYTES, &pstTts, &stErr)))
  {
    dv_json_free(pstPlan);
    dv_json_free(pstTts);
    dv_sb_free(&stPlanP);
    dv_sb_free(&stTtsP);
    return;
  }
  pstLines = (DV_JSON_ARR == pstTts->eType) ? pstTts : dv_json_obj_get(pstTts, "lines");
  pstBkw = dv_json_obj_get(pstPlan, "bkw");
  if ((NULL == pstBkw) || (DV_JSON_ARR != pstBkw->eType) || (0u == pstBkw->u.stArr.uLen) ||
      (NULL == pstLines) || (DV_JSON_ARR != pstLines->eType))
  {
    dv_json_free(pstPlan);
    dv_json_free(pstTts);
    dv_sb_free(&stPlanP);
    dv_sb_free(&stTtsP);
    return;
  }
  dv_sb_init(&stBad);
  dv_sb_init(&stHalf);
  for (uI = 0u; uI < pstBkw->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstPair = pstBkw->u.stArr.ppstItems[uI];
    const char *pcPid = NULL;
    const char *pcPh = NULL;
    const char *pcSc = "";
    size_t uMatchStart = 0u;
    dv_cp_vec_st stSc;
    dv_cp_vec_st stPh;
    char acBuf[128];

    if ((NULL == pstPair) || (DV_JSON_ARR != pstPair->eType) || (pstPair->u.stArr.uLen < 2u) ||
        (DV_JSON_STR != pstPair->u.stArr.ppstItems[0]->eType) ||
        (DV_JSON_STR != pstPair->u.stArr.ppstItems[1]->eType))
    {
      continue;
    }
    pcPid = pstPair->u.stArr.ppstItems[0]->u.pcStr;
    pcPh = pstPair->u.stArr.ppstItems[1]->u.pcStr;
    pcSc = dv__s7_find_script(pstLines, pcPid);
    (void)dv_utf8_strip_punct(pcSc, strlen(pcSc), &stSc);
    (void)dv_utf8_strip_punct(pcPh, strlen(pcPh), &stPh);
    if (DM_FALSE == dv__bkw_find_cp(&stSc, &stPh, &uMatchStart))
    {
      (void)snprintf(acBuf, sizeof(acBuf), "%s[%s]", pcPid, pcPh);
      dv_gate_utf8_trim_tail(acBuf);
      dv__sb_list_add(&stBad, &uBad, DV__S6_LIST_CAP, acBuf);
    }
    else if (DM_TRUE == dv__bkw_is_half_sentence(pcSc, &stSc, uMatchStart + stPh.uLen))
    {
      (void)snprintf(acBuf, sizeof(acBuf), "%s[%s]", pcPid, pcPh);
      dv_gate_utf8_trim_tail(acBuf);
      dv__sb_list_add(&stHalf, &uHalf, DV__S6_LIST_CAP, acBuf);
    }
    dv_cp_vec_free(&stSc);
    dv_cp_vec_free(&stPh);
  }
  dv_gate_row(pstG, "S7 bkw verbatim substring", "all match script",
              (0u == uBad) ? "ok" : stBad.pcData,
              (0u == uBad) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  if (uHalf > 0u)
  {
    dv_gate_row(pstG, "S7 bkw half-sentence check", "ends at punctuation", stHalf.pcData,
                DV__VERDICT_JUDGE);
    dv_gate_set_last_note(pstG, "half-sentence keyword found; verify standalone meaning");
  }
  dv_sb_free(&stBad);
  dv_sb_free(&stHalf);
  dv_json_free(pstPlan);
  dv_json_free(pstTts);
  dv_sb_free(&stPlanP);
  dv_sb_free(&stTtsP);
  return;
}

static void dv__s7_check_qa_need_n(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcQaPath,
                                   dm_in const char *pcQaName, dm_in const dv_json_st *pstVerdDoc)
{
  dv_json_st *pstQDoc = NULL;
  const dv_json_st *pstCand = NULL;
  const dv_json_st *pstFind = NULL;
  const dv_json_st *pstItems = NULL;
  dv_error_st stErr;
  size_t uNeedN = 0u;
  int64 i64Need = 0;
  size_t uCnt = 0u;
  size_t uSameReasonMax = 0u;
  size_t uK = 0u;
  char acAct[64];

  dv_err_clear(&stErr);
  if (DV_ERR_OK != dv_json_parse_file(pcQaPath, DV_MAX_SMALL_BYTES, &pstQDoc, &stErr))
  {
    return;
  }
  pstCand = dv_json_obj_get(pstQDoc, "candidates");
  pstFind = dv_json_obj_get(pstQDoc, "findings");
  if ((NULL != pstCand) && (DV_JSON_ARR == pstCand->eType) && (pstCand->u.stArr.uLen > 0u))
  {
    uNeedN = pstCand->u.stArr.uLen;
  }
  else if ((NULL != pstFind) && (DV_JSON_ARR == pstFind->eType) && (pstFind->u.stArr.uLen > 0u))
  {
    uNeedN = pstFind->u.stArr.uLen;
  }
  else if ((DM_TRUE == dv_jget_i64(pstQDoc, "need_n", &i64Need)) && (i64Need > 0))
  {
    uNeedN = (size_t)i64Need;
  }
  dv_json_free(pstQDoc);
  if (0u == uNeedN)
  {
    return;
  }
  pstItems = dv_json_obj_get(pstVerdDoc, "items");
  for (uK = 0u;
       (NULL != pstItems) && (DV_JSON_ARR == pstItems->eType) && (uK < pstItems->u.stArr.uLen);
       uK++)
  {
    const dv_json_st *pstIt = pstItems->u.stArr.ppstItems[uK];
    const char *pcSrc = dv_jget_str(pstIt, "src");
    const char *pcRsn = dv_jget_str(pstIt, "\xe7\x90\x86\xe7\x94\xb1");
    size_t uJ = 0u;
    size_t uFreq = 0u;
    if ((NULL == pcSrc) || (0 != strcmp(pcSrc, pcQaName)))
    {
      continue;
    }
    uCnt++;
    if (NULL == pcRsn)
    {
      pcRsn = "";
    }
    for (uJ = 0u; uJ < pstItems->u.stArr.uLen; uJ++)
    {
      const dv_json_st *pstO = pstItems->u.stArr.ppstItems[uJ];
      const char *pcOSrc = dv_jget_str(pstO, "src");
      const char *pcORsn = dv_jget_str(pstO, "\xe7\x90\x86\xe7\x94\xb1");
      if ((NULL != pcOSrc) && (0 == strcmp(pcOSrc, pcQaName)) &&
          (0 == strcmp((NULL != pcORsn) ? pcORsn : "", pcRsn)))
      {
        uFreq++;
      }
    }
    if (uFreq > uSameReasonMax)
    {
      uSameReasonMax = uFreq;
    }
  }
  (void)snprintf(acAct, sizeof(acAct), "%zu / %zu", uCnt, uNeedN);
  dv_gate_row(pstG, pcQaName, "items >= need_n", acAct,
              (uCnt >= uNeedN) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  if (uSameReasonMax >= 8u)
  {
    (void)snprintf(acAct, sizeof(acAct), "same reason >= 8 items (%zu)", uSameReasonMax);
    dv_gate_row(pstG, pcQaName, "diverse reasons (< 8 identical)", acAct, DV__VERDICT_JUDGE);
  }
  return;
}

static void dv__s7_qa_reports(dm_io dv_gate_ctx_st *pstG)
{
  static const char *const s_apcQa[4] = {"motion", "cadence", "continuity", "levels"};
  dv_sb_st stQaDir;
  dv_sb_st stVerdP;
  dv_sb_st stP;
  char *pcVerdRaw = NULL;
  size_t uVerdLen = 0u;
  dv_json_st *pstVerdDoc = NULL;
  dv_error_st stErr;
  size_t uI = 0u;

  dv_err_clear(&stErr);
  dv_sb_init(&stQaDir);
  dv_sb_init(&stVerdP);
  dv_sb_init(&stP);
  (void)dv_sb_appendf(&stQaDir, "%s/tmp/qa_%s", pstG->pcProj, pstG->pcVer);
  (void)dv_sb_appendf(&stVerdP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/S7_qa\xe5\x80\x99\xe9\x80"
                      "\x89\xe7\xbb\x93\xe8\xae\xba_%s.json",
                      pstG->pcProj, pstG->pcVer);
  if (DV_ERR_OK ==
      dv_plat_read_file(stVerdP.pcData, DV_MAX_SMALL_BYTES, &pcVerdRaw, &uVerdLen, &stErr))
  {
    (void)dv_json_parse(pcVerdRaw, &pstVerdDoc, &stErr);
  }
  dv_gate_judge_json_file(pstG, "S7 qa verdict json", stVerdP.pcData, NULL);

  for (uI = 0u; uI < 4u; uI++)
  {
    char acQSha[65];
    char acQSha12[13];
    dv_sb_clear(&stP);
    (void)dv_sb_appendf(&stP, "%s/%s.json", stQaDir.pcData, s_apcQa[uI]);
    if (DM_FALSE == dv_plat_path_is_file(stP.pcData))
    {
      dv_gate_row(pstG, s_apcQa[uI], "present", "missing", DV__VERDICT_FAIL);
      continue;
    }
    dv_gate_row(pstG, s_apcQa[uI], "present", "ok", DV__VERDICT_PASS);
    if ((NULL != pcVerdRaw) && (DV_ERR_OK == dv_plat_sha256_file_hex(stP.pcData, acQSha)))
    {
      memcpy(acQSha12, acQSha, 12u);
      acQSha12[12] = '\0';
      if (NULL == strstr(pcVerdRaw, acQSha12))
      {
        dv_gate_row(pstG, s_apcQa[uI], acQSha12, "qa sha12 unbound in verdict json",
                    DV__VERDICT_FAIL);
      }
    }
    if ((uI >= 2u) && (NULL != pstVerdDoc))
    {
      dv__s7_check_qa_need_n(pstG, stP.pcData, s_apcQa[uI], pstVerdDoc);
    }
  }
  dv_json_free(pstVerdDoc);
  dv_plat_free_file_buf(pcVerdRaw);
  dv_sb_free(&stQaDir);
  dv_sb_free(&stVerdP);
  dv_sb_free(&stP);
  return;
}

static bool_t dv__s7_check_channel_decision(dm_io dv_gate_ctx_st *pstG)
{
  const dv_json_st *pstCh =
      (NULL != pstG->pstDec) ? dv_json_obj_get(pstG->pstDec, "channel") : NULL;
  double dLufs = 0.0;
  double dPeak = 0.0;
  bool_t bHasLufs = DM_FALSE;
  bool_t bHasPeak = DM_FALSE;

  if ((NULL == pstCh) || (DV_JSON_OBJ != pstCh->eType))
  {
    (void)dv_sv_push(&pstG->stMissingDec, "missing decision: channel");
    dv_gate_row(pstG, "S7 channel decision", "channel {lufs, true_peak_max}",
                "missing decision: channel", DV__VERDICT_FAIL);
    return DM_FALSE;
  }
  bHasLufs = dv_jget_num(pstCh, "lufs", &dLufs);
  bHasPeak = dv_jget_num(pstCh, "true_peak_max", &dPeak);
  if (DM_FALSE == bHasLufs)
  {
    (void)dv_sv_push(&pstG->stMissingDec, "missing decision: channel.lufs");
  }
  if (DM_FALSE == bHasPeak)
  {
    (void)dv_sv_push(&pstG->stMissingDec, "missing decision: channel.true_peak_max");
  }
  if ((DM_FALSE == bHasLufs) || (DM_FALSE == bHasPeak))
  {
    dv_gate_row(pstG, "S7 channel decision", "channel.lufs & channel.true_peak_max",
                "missing lufs or true_peak_max", DV__VERDICT_FAIL);
    return DM_FALSE;
  }
  return DM_TRUE;
}

static void dv__s7_media_probe(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcMediaPath,
                               dm_in const char *pcDeliverSha12)
{
  const dv_json_st *pstCh =
      (NULL != pstG->pstDec) ? dv_json_obj_get(pstG->pstDec, "channel") : NULL;
  const char *pcProjRoot = dv_jget_str(pstG->pstArgs, "projects_root");
  dv_media_probe_res_st stProbe;
  dv_error_st stErr;
  double dTargetLufs = 0.0;
  double dLufsTol = 1.0;
  double dPeakMax = 0.0;
  bool_t bHasTarget = DM_FALSE;
  bool_t bHasPeakMax = DM_FALSE;
  char acExp[64];
  char acAct[320];

  dv_err_clear(&stErr);
  if ((NULL == pcMediaPath) || ('\0' == pcMediaPath[0]) ||
      (DM_FALSE == dv_plat_path_is_file(pcMediaPath)))
  {
    dv_gate_row(pstG, "S7 media_probe (ebur128/blackframe)", "deliverable exists",
                "deliverable missing", DV__VERDICT_FAIL);
    return;
  }
  if (DV_ERR_OK != dv_media_probe_run(pcMediaPath, pcProjRoot, &stProbe, &stErr))
  {
    dv_gate_row(pstG, "S7 media_probe (ebur128/blackframe)", "ffmpeg probe", stErr.acMessage,
                DV__VERDICT_FAIL);
    return;
  }
  if ((NULL != pstCh) && (DV_JSON_OBJ == pstCh->eType))
  {
    bHasTarget = dv_jget_num(pstCh, "lufs", &dTargetLufs);
    (void)dv_jget_num(pstCh, "lufs_tol", &dLufsTol);
    bHasPeakMax = dv_jget_num(pstCh, "true_peak_max", &dPeakMax);
  }
  if (DM_FALSE == stProbe.bHasLufs)
  {
    dv_gate_row(pstG, "S7 media_probe ebur128 LUFS", "measurable LUFS", "ffmpeg ebur128 failed",
                DV__VERDICT_FAIL);
  }
  else
  {
    bool_t bOk = (DM_TRUE == bHasTarget) && (fabs(stProbe.dLufs - dTargetLufs) <= dLufsTol);
    (void)snprintf(acExp, sizeof(acExp), "%.1f +/- %.1f LUFS", dTargetLufs, dLufsTol);
    (void)snprintf(acAct, sizeof(acAct), "%.2f LUFS", stProbe.dLufs);
    dv_gate_row(pstG, "S7 media_probe ebur128 LUFS",
                (DM_TRUE == bHasTarget) ? acExp : "channel.lufs required", acAct,
                (DM_TRUE == bOk) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
    if ((NULL != pcDeliverSha12) && ('\0' != pcDeliverSha12[0]))
    {
      dv_gate_set_last_note(pstG, pcDeliverSha12);
    }
  }
  if (DM_TRUE == stProbe.bHasPeak)
  {
    bool_t bOk = (DM_TRUE == bHasPeakMax) && (stProbe.dPeak <= dPeakMax);
    (void)snprintf(acExp, sizeof(acExp), "<= %.1f dBTP", dPeakMax);
    (void)snprintf(acAct, sizeof(acAct), "%.2f dBTP", stProbe.dPeak);
    dv_gate_row(pstG, "S7 media_probe true_peak",
                (DM_TRUE == bHasPeakMax) ? acExp : "channel.true_peak_max required", acAct,
                (DM_TRUE == bOk) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }
  if (DM_FALSE == stProbe.bBlackOk)
  {
    dv_gate_row(pstG, "S7 media_probe blackframe", "0 lone blackframes", "ffmpeg blackframe failed",
                DV__VERDICT_FAIL);
  }
  else
  {
    (void)snprintf(acAct, sizeof(acAct), "%zu lone%s%s", stProbe.uLoneBlackCount,
                   ('\0' != stProbe.acBlackDesc[0]) ? ": " : "", stProbe.acBlackDesc);
    dv_gate_row(pstG, "S7 media_probe lone blackframes (1-2f)", "0", acAct,
                (0u == stProbe.uLoneBlackCount) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
    if (stProbe.uLoneBlackCount > 0u)
    {
      dv_gate_set_last_note(pstG, "check clip head/tail frames and timestamps");
    }
    if (stProbe.uLongBlackCount > 0u)
    {
      (void)snprintf(acAct, sizeof(acAct), "%zu long (>2f) black segments",
                     stProbe.uLongBlackCount);
      dv_gate_row(pstG, "S7 media_probe long black segments", "manual review", acAct,
                  DV__VERDICT_JUDGE);
    }
  }
  return;
}

static bool_t dv__is_ws_at(dm_in const char *pcStr, dm_in size_t uLen, dm_out size_t *puStepOut)
{
  unsigned char uc = (unsigned char)pcStr[0];

  if ((' ' == uc) || ('\t' == uc) || ('\r' == uc) || ('\n' == uc) || ('\v' == uc) || ('\f' == uc))
  {
    *puStepOut = 1u;
    return DM_TRUE;
  }
  if ((uLen >= 2u) && (0xC2u == uc) && (0xA0u == (unsigned char)pcStr[1]))
  {
    *puStepOut = 2u;
    return DM_TRUE;
  }
  if ((uLen >= 3u) && (0xE3u == uc) && (0x80u == (unsigned char)pcStr[1]) &&
      (0x80u == (unsigned char)pcStr[2]))
  {
    *puStepOut = 3u;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dv__str_eq_trimmed_utf8(dm_in const char *pcStr, dm_in const char *pcTarget)
{
  size_t uStart = 0u;
  size_t uEnd = 0u;
  size_t uStep = 0u;
  size_t uTgtLen = 0u;

  if ((NULL == pcStr) || (NULL == pcTarget))
  {
    return DM_FALSE;
  }
  uEnd = strlen(pcStr);
  while ((uStart < uEnd) && (DM_TRUE == dv__is_ws_at(pcStr + uStart, uEnd - uStart, &uStep)))
  {
    uStart += uStep;
  }
  while (uEnd > uStart)
  {
    if (((uEnd - uStart) >= 3u) && (0xE3u == (unsigned char)pcStr[uEnd - 3u]) &&
        (0x80u == (unsigned char)pcStr[uEnd - 2u]) && (0x80u == (unsigned char)pcStr[uEnd - 1u]))
    {
      uEnd -= 3u;
    }
    else if (((uEnd - uStart) >= 2u) && (0xC2u == (unsigned char)pcStr[uEnd - 2u]) &&
             (0xA0u == (unsigned char)pcStr[uEnd - 1u]))
    {
      uEnd -= 2u;
    }
    else if (DM_TRUE == dv__is_ws_at(pcStr + uEnd - 1u, 1u, &uStep))
    {
      uEnd -= 1u;
    }
    else
    {
      break;
    }
  }
  uTgtLen = strlen(pcTarget);
  return (((uEnd - uStart) == uTgtLen) && (0 == memcmp(pcStr + uStart, pcTarget, uTgtLen)))
             ? DM_TRUE
             : DM_FALSE;
}

static void dv__s7_check_subcheck_json(dm_io dv_gate_ctx_st *pstG)
{
  dv_sb_st stSubP;
  dv_error_st stErr;
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dv_json_st *pstDoc = NULL;
  const char *pcVer = NULL;
  bool_t bPass = DM_FALSE;
  bool_t bFail = DM_FALSE;

  dv_err_clear(&stErr);
  dv_sb_init(&stSubP);
  (void)dv_sb_appendf(&stSubP, "%s/review/v1/subcheck_%s.json", pstG->pcProj, pstG->pcVer);
  if (DV_ERR_OK != dv_plat_read_file(stSubP.pcData, DV_MAX_SMALL_BYTES, &pcRaw, &uLen, &stErr))
  {
    dv_gate_row(pstG, "S7 subtitle subcheck", stSubP.pcData, "missing", DV__VERDICT_FAIL);
    dv_sb_free(&stSubP);
    return;
  }
  if (DV_ERR_OK != dv_json_parse(pcRaw, &pstDoc, &stErr))
  {
    dv_gate_row(pstG, "S7 subtitle subcheck", "valid json object", "parse error", DV__VERDICT_FAIL);
    dv_plat_free_file_buf(pcRaw);
    dv_sb_free(&stSubP);
    return;
  }
  if (DV_JSON_OBJ != pstDoc->eType)
  {
    dv_gate_row(pstG, "S7 subtitle subcheck", "valid json object", "expected json object",
                DV__VERDICT_FAIL);
    dv_json_free(pstDoc);
    dv_plat_free_file_buf(pcRaw);
    dv_sb_free(&stSubP);
    return;
  }
  pcVer = dv_jget_str(pstDoc, "\xe7\xbb\x93\xe8\xae\xba");
  (void)dv_gate_md_check_verdict_lines(pcRaw, &bPass, &bFail);
  if ((DM_TRUE == dv__str_eq_trimmed_utf8(pcVer, DV__VERDICT_FAIL)) || (DM_TRUE == bFail))
  {
    dv_gate_row(pstG, "S7 subtitle subcheck", "conclusion not fail", DV__VERDICT_FAIL,
                DV__VERDICT_FAIL);
    dv_gate_set_last_note(pstG, "fix subtitle mismatch and re-run subcheck");
  }
  else
  {
    dv_gate_row(pstG, "S7 subtitle subcheck", "valid subcheck json",
                dv_plat_path_basename(stSubP.pcData), DV__VERDICT_PASS);
  }
  dv_json_free(pstDoc);
  dv_plat_free_file_buf(pcRaw);
  dv_sb_free(&stSubP);
  return;
}

static void dv__s7_check_subtitle(dm_io dv_gate_ctx_st *pstG)
{
  const char *pcSub = dv_jget_str(pstG->pstArgs, "subtitle");
  const char *pcScript = dv_jget_str(pstG->pstArgs, "script");
  const char *pcTts = dv_jget_str(pstG->pstArgs, "tts_lines");

  if ((NULL == pcSub) || ('\0' == pcSub[0]))
  {
    dv__s7_check_subcheck_json(pstG);
    return;
  }
  {
    dv_json_st *pstSubArgs = dv_json_clone(pstG->pstArgs);
    dv_json_st *pstSubOut = NULL;
    dv_error_st stSubErr;
    dv_err_code_et eSubRc = DV_ERR_OK;

    dv_err_clear(&stSubErr);
    if (((NULL == pcScript) || ('\0' == pcScript[0])) && ((NULL == pcTts) || ('\0' == pcTts[0])))
    {
      dv_sb_st stAutoTts;
      dv_sb_init(&stAutoTts);
      (void)dv_plat_path_join(&stAutoTts, pstG->pcProj,
                              "drafts/\xe8\xaf\xbb\xe9\x9f\xb3/tts_lines.json");
      if (DM_TRUE == dv_plat_path_is_file(stAutoTts.pcData))
      {
        dv_jset_str(pstSubArgs, "tts_lines", stAutoTts.pcData);
      }
      dv_sb_free(&stAutoTts);
    }
    eSubRc = dv_mod_sub_diff(pstSubArgs, &pstSubOut, &stSubErr);
    if (NULL != pstSubOut)
    {
      dv_gate_merge_findings(pstG, dv_json_obj_get(pstSubOut, "findings"));
      dv_json_free(pstSubOut);
    }
    dv_json_free(pstSubArgs);
    dv_gate_row(pstG, "S7 subtitle diff & duration", "0 violations",
                (DV_ERR_OK == eSubRc)
                    ? "ok"
                    : (('\0' != stSubErr.acMessage[0]) ? stSubErr.acMessage : "violations found"),
                (DV_ERR_OK == eSubRc) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }
  return;
}

void dv_gate_run_s7(dm_io dv_gate_ctx_st *pstG)
{
  const char *pcDeliver = (NULL != pstG->pstDec) ? dv_jget_str(pstG->pstDec, "deliver") : NULL;
  bool_t bSkipProbe = dv_jget_bool(pstG->pstArgs, "skip_media_probe", DM_FALSE);
  dv_sb_st stP;
  dv_sb_st stDeliverP;
  char acSha64[65];
  char acSha12[13];

  dv_sb_init(&stP);
  dv_sb_init(&stDeliverP);
  acSha64[0] = '\0';
  acSha12[0] = '\0';
  (void)dv__s7_check_channel_decision(pstG);
  if ((NULL == pcDeliver) || ('\0' == pcDeliver[0]))
  {
    (void)dv_sv_push(&pstG->stMissingDec, "missing decision: deliver");
    dv_gate_row(pstG, "S7 deliverable", "deliver file", "missing decision", DV__VERDICT_FAIL);
  }
  else if (DM_TRUE == dv_gate_resolve_deliver(pstG, pcDeliver, &stDeliverP))
  {
    if ((DM_TRUE == dv_plat_path_is_file(stDeliverP.pcData)) &&
        (DV_ERR_OK == dv_plat_sha256_file_hex(stDeliverP.pcData, acSha64)))
    {
      memcpy(acSha12, acSha64, 12u);
      acSha12[12] = '\0';
      dv_gate_add_output(pstG, stDeliverP.pcData, acSha64);
      dv_gate_row(pstG, "S7 deliverable sha256", pcDeliver, acSha12, DV__VERDICT_PASS);
    }
    else
    {
      dv_gate_row(pstG, "S7 deliverable", stDeliverP.pcData, "missing", DV__VERDICT_FAIL);
    }
  }
  if (DM_TRUE == bSkipProbe)
  {
    dv_gate_row(pstG, "S7 media_probe (ebur128/blackframe)", "enabled", "skipped by flag",
                DV__VERDICT_SKIP);
  }
  else
  {
    dv__s7_media_probe(pstG, stDeliverP.pcData, acSha12);
  }
  dv_sb_free(&stDeliverP);
  dv__s7_check_subtitle(pstG);
  dv__s7_qa_reports(pstG);
  dv__s7_bkw(pstG);
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S7_%s.md",
                      pstG->pcProj, pstG->pcVer);
  dv_gate_judge_md_file(pstG, "S7 independent review", stP.pcData,
                        ('\0' != acSha12[0]) ? acSha12 : "MISSING_DELIVERABLE",
                        ('\0' != acSha64[0]) ? acSha64 : NULL);

  dv_sb_free(&stP);
  return;
}
