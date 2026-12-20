/**
 ******************************************************************************
 * @file    vid_aroll.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   模块 1：A-roll EDL 5 项硬规则 + 同块连切作用域 + 字节对齐 Python 的 edl_sha。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <math.h>   /* fabs / fmax / fmin / isfinite */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* qsort / strtod */
#include <string.h> /* strcmp / memcpy */

/* ==========================================================================
 * 1. 字节级对齐 stage_gate.py:edl_sha() 的内容指纹（闭环 W5D-02）
 * ========================================================================== */

static void dv__edl_shift_field(dm_io dv_json_st *pstSeg, dm_in const char *pcKey,
                                dm_in const dv_json_st *pstOff)
{
  dv_json_st *pstCur = dv_json_obj_get_mut(pstSeg, pcKey);

  if ((NULL == pstCur) || ((DV_JSON_INT != pstCur->eType) && (DV_JSON_FLOAT != pstCur->eType)))
  {
    return;
  }
  if ((NULL == pstOff) || (DV_JSON_NULL == pstOff->eType))
  {
    return;
  }
  /* W5C-09：对齐 Python `off = x.pop("clip_off", 0) or 0`（0.0 不提升 int 字段为 float） */
  if (((DV_JSON_INT == pstOff->eType) && (0 == pstOff->u.stNum.i64Val)) ||
      ((DV_JSON_FLOAT == pstOff->eType) && (0.0 == pstOff->u.stNum.dVal)))
  {
    return;
  }
  if ((DV_JSON_INT == pstCur->eType) && (DV_JSON_INT == pstOff->eType))
  {
    pstCur->u.stNum.i64Val += pstOff->u.stNum.i64Val;
    pstCur->u.stNum.dVal = (double)pstCur->u.stNum.i64Val;
  }
  else if ((DV_JSON_INT == pstOff->eType) || (DV_JSON_FLOAT == pstOff->eType))
  {
    double dSum = pstCur->u.stNum.dVal + pstOff->u.stNum.dVal;
    pstCur->eType = DV_JSON_FLOAT;
    pstCur->u.stNum.dVal = (0 != isfinite(dSum)) ? dSum : 0.0;
    pstCur->u.stNum.i64Val = ((pstCur->u.stNum.dVal >= -9223372036854775808.0) &&
                              (pstCur->u.stNum.dVal < 9223372036854775808.0))
                                 ? (int64)pstCur->u.stNum.dVal
                                 : 0;
  }
  return;
}

static void dv__edl_norm_seg_for_sha(dm_io dv_json_st *pstSeg)
{
  const dv_json_st *pstSrcOrig = NULL;
  size_t uI = 0u;

  if ((NULL == pstSeg) || (DV_JSON_OBJ != pstSeg->eType))
  {
    return;
  }
  (void)dv_json_obj_del(pstSeg, "file");
  pstSrcOrig = dv_json_obj_get(pstSeg, "src_orig");
  if (NULL != pstSrcOrig)
  {
    dv_json_st *pstSrcCopy = dv_json_clone(pstSrcOrig);
    dv_json_st *pstOffCopy = NULL;
    const dv_json_st *pstOff = dv_json_obj_get(pstSeg, "clip_off");
    if (NULL != pstOff)
    {
      pstOffCopy = dv_json_clone(pstOff);
    }
    (void)dv_json_obj_del(pstSeg, "clip_off");
    (void)dv_json_obj_del(pstSeg, "src_orig");
    (void)dv_json_obj_set(pstSeg, "src", pstSrcCopy);
    dv__edl_shift_field(pstSeg, "inn", pstOffCopy);
    dv__edl_shift_field(pstSeg, "st0", pstOffCopy);
    dv__edl_shift_field(pstSeg, "st1", pstOffCopy);
    dv_json_free(pstOffCopy);
  }
  /* 精确对齐 stage_gate.py:57：二进制浮点精确十进制 3 位半偶舍入（等价 Python round(v, 3)） */
  for (uI = 0u; uI < pstSeg->u.stObj.uLen; uI++)
  {
    dv_json_st *pstV = pstSeg->u.stObj.pstItems[uI].pstVal;
    if ((NULL != pstV) && (DV_JSON_FLOAT == pstV->eType))
    {
      char acBuf[64];
      double dR = 0.0;
      (void)snprintf(acBuf, sizeof(acBuf), "%.3f", pstV->u.stNum.dVal);
      dR = strtod(acBuf, NULL);
      if (0.0 == dR)
      {
        dR = 0.0;
      }
      pstV->u.stNum.dVal = dR;
    }
  }
  return;
}

dv_err_code_et dv_edl_sha_from_json(dm_in const dv_json_st *pstEdl, dm_out char acSha13[13],
                                    dm_out dv_error_st *pstErr)
{
  dv_json_st *pstClone = NULL;
  dv_json_st *pstSegs = NULL;
  dv_sb_st stSer;
  char acFull[65];
  size_t uI = 0u;
  dv_err_code_et eRc = DV_ERR_OK;

  if ((NULL == pstEdl) || (DV_JSON_OBJ != pstEdl->eType) || (NULL == acSha13))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "edl must be a JSON object");
  }
  pstClone = dv_json_clone(pstEdl);
  if (NULL == pstClone)
  {
    return dv_err_set(pstErr, DV_ERR_IO, "out of memory cloning edl");
  }
  pstSegs = dv_json_obj_get_mut(pstClone, "segs");
  if ((NULL == pstSegs) || (DV_JSON_ARR != pstSegs->eType))
  {
    dv_json_free(pstClone);
    return dv_err_set(pstErr, DV_ERR_ARGS, "edl missing segs array");
  }
  for (uI = 0u; uI < pstSegs->u.stArr.uLen; uI++)
  {
    dv__edl_norm_seg_for_sha(pstSegs->u.stArr.ppstItems[uI]);
  }
  dv_sb_init(&stSer);
  (void)dv_json_serialize_py(pstClone, DM_FALSE, &stSer);
  dv_json_free(pstClone);
  eRc = dv_plat_sha256_buf_hex(stSer.pcData, stSer.uLen, acFull);
  dv_sb_free(&stSer);
  if (DV_ERR_OK != eRc)
  {
    return dv_err_set(pstErr, eRc, "sha256 failed for edl_sha");
  }
  memcpy(acSha13, acFull, 12u);
  acSha13[12] = '\0';
  return DV_ERR_OK;
}

dv_err_code_et dv_edl_sha_file(dm_in const char *pcEdlPath, dm_out char acSha13[13],
                               dm_out dv_error_st *pstErr)
{
  dv_json_st *pstEdl = NULL;
  dv_err_code_et eRc = dv_json_parse_file(pcEdlPath, DV_MAX_EDL_BYTES, &pstEdl, pstErr);

  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dv_edl_sha_from_json(pstEdl, acSha13, pstErr);
  dv_json_free(pstEdl);
  return eRc;
}

/* ==========================================================================
 * 2. A-roll 5 项硬规则与动作库源长校验（闭环 TC-VID-04 与 W5D-06）
 * ========================================================================== */

typedef struct
{
  size_t uOrigIdx;
  double dT0;
  double dT1;
  double dF0;
  double dF1;
  double dInn;
  double dSpeed;
  double dScale;
  double dScaleEnd;
  bool_t bHasScaleEnd;
  bool_t bZoom;
  bool_t bHasFrames;
  const char *pcP;
  const char *pcAr;
  const char *pcShotSize;
} dv__aroll_seg_st;

static const char *dv__shot_size_of(dm_in const dv__aroll_seg_st *pstS)
{
  if ((NULL != pstS->pcShotSize) && ('\0' != pstS->pcShotSize[0]))
  {
    return pstS->pcShotSize;
  }
  if (pstS->dScale < 115.0)
  {
    return "full";
  }
  if (pstS->dScale < 145.0)
  {
    return "medium";
  }
  return "closeup";
}

static int dv__aroll_cmp(const void *pvA, const void *pvB)
{
  const dv__aroll_seg_st *pstA = (const dv__aroll_seg_st *)pvA;
  const dv__aroll_seg_st *pstB = (const dv__aroll_seg_st *)pvB;

  if (pstA->dT0 < pstB->dT0)
  {
    return -1;
  }
  if (pstA->dT0 > pstB->dT0)
  {
    return 1;
  }
  return (pstA->uOrigIdx < pstB->uOrigIdx) ? -1 : ((pstA->uOrigIdx > pstB->uOrigIdx) ? 1 : 0);
}

static const dv_json_st *dv__find_action_meta(dm_in const dv_json_st *pstIdx,
                                              dm_in const char *pcAr)
{
  const dv_json_st *pstItems = NULL;
  size_t uI = 0u;

  if ((NULL == pstIdx) || (DV_JSON_OBJ != pstIdx->eType) || (NULL == pcAr) || ('\0' == pcAr[0]))
  {
    return NULL;
  }
  pstItems = dv_json_obj_get(pstIdx, "items");
  if ((NULL != pstItems) && (DV_JSON_ARR == pstItems->eType))
  {
    for (uI = 0u; uI < pstItems->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstIt = pstItems->u.stArr.ppstItems[uI];
      const char *pcId = dv_jget_str(pstIt, "id");
      if ((NULL != pcId) && (0 == strcmp(pcId, pcAr)))
      {
        return pstIt;
      }
    }
    return NULL;
  }
  return dv_json_obj_get(pstIdx, pcAr);
}

static void dv__aroll_check_single(dm_in const dv__aroll_seg_st *pstS, dm_in double dFps,
                                   dm_in const dv_blacklist_st *pstBl,
                                   dm_in const dv_json_st *pstActionIdx,
                                   dm_io dv_json_st *pstFindings)
{
  char acTc[24];
  const dv_json_st *pstMeta = NULL;

  dv_format_tc(pstS->dT0, acTc);
  /* 规则 3：禁推镜 */
  if ((DM_TRUE == pstS->bZoom) ||
      ((DM_TRUE == pstS->bHasScaleEnd) && (fabs(pstS->dScaleEnd - pstS->dScale) > 1e-3)))
  {
    dv_json_st *pstF = dv_json_new_obj();
    dv_jset_str(pstF, "code", "AROLL_ZOOM_FORBIDDEN");
    dv_jset_str(pstF, "level", "error");
    dv_jset_str(pstF, "tc", acTc);
    dv_jset_num(pstF, "scale", pstS->dScale);
    dv_jset_num(pstF, "scale_end",
                (DM_TRUE == pstS->bHasScaleEnd) ? pstS->dScaleEnd : pstS->dScale);
    (void)dv_json_arr_push(pstFindings, pstF);
  }
  /* 规则 5：动作黑名单（--blacklist 或动作索引 status != ok / blocked == true） */
  pstMeta = dv__find_action_meta(pstActionIdx, pstS->pcAr);
  if ((NULL != pstS->pcAr) && ('\0' != pstS->pcAr[0]))
  {
    bool_t bBlk = dv_bl_hit_action(pstBl, pstS->pcAr);
    const char *pcReason = "blacklist";
    if ((DM_FALSE == bBlk) && (NULL != pstMeta) && (DV_JSON_OBJ == pstMeta->eType))
    {
      const char *pcSt = dv_jget_str(pstMeta, "status");
      if ((DM_TRUE == dv_jget_bool(pstMeta, "blocked", DM_FALSE)) ||
          ((NULL != pcSt) && (0 != strcmp(pcSt, "ok"))))
      {
        bBlk = DM_TRUE;
        pcReason = (NULL != pcSt) ? pcSt : "blocked";
      }
    }
    if (DM_TRUE == bBlk)
    {
      dv_json_st *pstF = dv_json_new_obj();
      dv_jset_str(pstF, "code", "AROLL_ACTION_BLOCKED");
      dv_jset_str(pstF, "level", "error");
      dv_jset_str(pstF, "tc", acTc);
      dv_jset_str(pstF, "ar", pstS->pcAr);
      dv_jset_str(pstF, "reason", pcReason);
      (void)dv_json_arr_push(pstFindings, pstF);
    }
  }
  /* 附加源长检查（防黑场/停帧） */
  if ((NULL != pstMeta) && (DV_JSON_OBJ == pstMeta->eType) && (DM_TRUE == pstS->bHasFrames))
  {
    double dDur = 0.0;
    if ((DM_TRUE == dv_jget_num(pstMeta, "duration", &dDur)) && (dDur > 0.0))
    {
      double dUse = pstS->dInn + ((pstS->dF1 - pstS->dF0) / dFps) * pstS->dSpeed;
      if (dUse > (dDur - 0.1 + (1.0 / dFps)))
      {
        dv_json_st *pstF = dv_json_new_obj();
        dv_jset_str(pstF, "code", "AROLL_SRC_TOO_SHORT");
        dv_jset_str(pstF, "level", "error");
        dv_jset_str(pstF, "tc", acTc);
        dv_jset_str(pstF, "ar", (NULL != pstS->pcAr) ? pstS->pcAr : "");
        dv_jset_num(pstF, "need_sec", dUse);
        dv_jset_num(pstF, "duration_sec", dDur);
        (void)dv_json_arr_push(pstFindings, pstF);
      }
    }
  }
  return;
}

static void dv__aroll_check_pair(dm_in const dv__aroll_seg_st *pstPrev,
                                 dm_in const dv__aroll_seg_st *pstCurr, dm_in bool_t bSameBlock,
                                 dm_in bool_t bCheckCrossBlock, dm_io dv_json_st *pstFindings)
{
  char acTc[24];

  dv_format_tc(pstCurr->dT0, acTc);
  /* 规则 2：同块连切缩放步差 >= 1.25x（支持可选 check_cross_block_scale） */
  if (((DM_TRUE == bSameBlock) || (DM_TRUE == bCheckCrossBlock)) && (pstPrev->dScale > 0.0) &&
      (pstCurr->dScale > 0.0) && (fabs(pstPrev->dScale - pstCurr->dScale) > 1e-6))
  {
    double dRatio = fmax(pstPrev->dScale, pstCurr->dScale) / fmin(pstPrev->dScale, pstCurr->dScale);
    if (dRatio < (1.25 - 1e-6))
    {
      dv_json_st *pstF = dv_json_new_obj();
      dv_jset_str(pstF, "code", "AROLL_SCALE_STEP_SMALL");
      dv_jset_str(pstF, "level", "error");
      dv_jset_str(pstF, "tc", acTc);
      dv_jset_num(pstF, "prev_scale", pstPrev->dScale);
      dv_jset_num(pstF, "curr_scale", pstCurr->dScale);
      dv_jset_num(pstF, "ratio", dRatio);
      (void)dv_json_arr_push(pstFindings, pstF);
    }
  }
  /* 规则 4：同块连切禁止同景别 */
  if (DM_TRUE == bSameBlock)
  {
    const char *pcSh1 = dv__shot_size_of(pstPrev);
    const char *pcSh2 = dv__shot_size_of(pstCurr);
    if (0 == strcmp(pcSh1, pcSh2))
    {
      dv_json_st *pstF = dv_json_new_obj();
      dv_jset_str(pstF, "code", "AROLL_SAME_SHOT_ADJACENT");
      dv_jset_str(pstF, "level", "error");
      dv_jset_str(pstF, "tc", acTc);
      dv_jset_str(pstF, "shot_size", pcSh2);
      dv_jset_str(pstF, "prev_ar", (NULL != pstPrev->pcAr) ? pstPrev->pcAr : "");
      dv_jset_str(pstF, "curr_ar", (NULL != pstCurr->pcAr) ? pstCurr->pcAr : "");
      (void)dv_json_arr_push(pstFindings, pstF);
    }
  }
  return;
}

static void dv__aroll_check_block_dur(dm_in double dBlockStart, dm_in double dBlockEnd,
                                      dm_io dv_json_st *pstFindings)
{
  double dDur = dBlockEnd - dBlockStart;

  if ((dDur < (3.0 - 1e-3)) || (dDur > (8.0 + 1e-3)))
  {
    char acTc[24];
    dv_json_st *pstF = dv_json_new_obj();
    dv_format_tc(dBlockStart, acTc);
    dv_jset_str(pstF, "code", "AROLL_DUR_OUT_OF_RANGE");
    dv_jset_str(pstF, "level", "error");
    dv_jset_str(pstF, "tc", acTc);
    dv_jset_num(pstF, "actual_sec", dDur);
    dv_jset_str(pstF, "expect", "3.0-8.0s");
    (void)dv_json_arr_push(pstFindings, pstF);
  }
  return;
}

static dv_err_code_et dv__aroll_extract(dm_in const dv_json_st *pstSegs, dm_in double dFps,
                                        dm_out dv__aroll_seg_st **ppstOut, dm_out size_t *puLenOut,
                                        dm_io dv_json_st *pstFindings)
{
  dv__aroll_seg_st *pstArr = NULL;
  size_t uCnt = 0u;
  size_t uI = 0u;

  *ppstOut = NULL;
  *puLenOut = 0u;
  if (0u == pstSegs->u.stArr.uLen)
  {
    return DV_ERR_OK;
  }
  pstArr = (dv__aroll_seg_st *)dv_mem_calloc(pstSegs->u.stArr.uLen, sizeof(dv__aroll_seg_st),
                                             DV_MEM_TAG_AROLL);
  if (NULL == pstArr)
  {
    return DV_ERR_IO;
  }
  for (uI = 0u; uI < pstSegs->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstX = pstSegs->u.stArr.ppstItems[uI];
    const char *pcKind = dv_jget_str(pstX, "kind");
    dv__aroll_seg_st stS;
    bool_t bHasT0 = DM_FALSE;
    bool_t bHasT1 = DM_FALSE;

    if ((NULL == pcKind) || ((0 != strcmp(pcKind, "host")) && (0 != strcmp(pcKind, "aroll"))))
    {
      continue;
    }
    memset(&stS, 0, sizeof(stS));
    stS.uOrigIdx = uI;
    stS.dScale = 100.0;
    stS.dSpeed = 1.0;
    stS.pcP = dv_jget_str(pstX, "p");
    stS.pcAr = dv_jget_str(pstX, "ar");
    stS.pcShotSize = dv_jget_str(pstX, "shot_size");
    stS.bZoom = dv_jget_bool(pstX, "zoom", DM_FALSE);
    (void)dv_jget_num(pstX, "scale", &stS.dScale);
    stS.bHasScaleEnd = dv_jget_num(pstX, "scale_end", &stS.dScaleEnd);
    (void)dv_jget_num(pstX, "inn", &stS.dInn);
    (void)dv_jget_num(pstX, "speed", &stS.dSpeed);
    if ((DM_TRUE == dv_jget_num(pstX, "f0", &stS.dF0)) &&
        (DM_TRUE == dv_jget_num(pstX, "f1", &stS.dF1)))
    {
      stS.bHasFrames = DM_TRUE;
    }
    bHasT0 = dv_jget_num(pstX, "t0", &stS.dT0);
    bHasT1 = dv_jget_num(pstX, "t1", &stS.dT1);
    if (((DM_FALSE == bHasT0) || (DM_FALSE == bHasT1)) && (DM_TRUE == stS.bHasFrames))
    {
      stS.dT0 = stS.dF0 / dFps;
      stS.dT1 = stS.dF1 / dFps;
      bHasT0 = DM_TRUE;
      bHasT1 = DM_TRUE;
    }
    if ((DM_FALSE == bHasT0) || (DM_FALSE == bHasT1) || !(stS.dT1 > stS.dT0))
    {
      dv_json_st *pstF = dv_json_new_obj();
      dv_jset_str(pstF, "code", "AROLL_INVALID_TIME_RANGE");
      dv_jset_str(pstF, "level", "error");
      dv_jset_int(pstF, "index", (int64)uI);
      dv_jset_num(pstF, "t0", stS.dT0);
      dv_jset_num(pstF, "t1", stS.dT1);
      (void)dv_json_arr_push(pstFindings, pstF);
      continue;
    }
    pstArr[uCnt++] = stS;
  }
  *ppstOut = pstArr;
  *puLenOut = uCnt;
  return DV_ERR_OK;
}

dv_err_code_et dv_aroll_eval_doc(dm_in const dv_json_st *pstEdl, dm_in const dv_blacklist_st *pstBl,
                                 dm_in const dv_json_st *pstActionIdx,
                                 dm_in bool_t bCheckCrossBlock, dm_io dv_json_st *pstFindings)
{
  double dFps = 30.0;
  const dv_json_st *pstSegs = NULL;
  dv__aroll_seg_st *pstHost = NULL;
  size_t uHostLen = 0u;
  size_t uI = 0u;
  double dBlockStart = 0.0;
  double dBlockEnd = 0.0;

  if ((NULL == pstEdl) || (DV_JSON_OBJ != pstEdl->eType))
  {
    return DV_ERR_ARGS;
  }
  if (DM_TRUE == dv_jget_num(pstEdl, "fps", &dFps))
  {
    if ((0 == isfinite(dFps)) || (dFps <= 0.0) || (dFps > 240.0))
    {
      dv_json_st *pstF = dv_json_new_obj();
      dv_jset_str(pstF, "code", "AROLL_INVALID_FPS");
      dv_jset_str(pstF, "level", "error");
      dv_jset_num(pstF, "fps", dFps);
      (void)dv_json_arr_push(pstFindings, pstF);
      return DV_ERR_ARGS;
    }
  }
  pstSegs = dv_json_obj_get(pstEdl, "segs");
  if ((NULL == pstSegs) || (DV_JSON_ARR != pstSegs->eType))
  {
    return DV_ERR_ARGS;
  }
  if (DV_ERR_OK != dv__aroll_extract(pstSegs, dFps, &pstHost, &uHostLen, pstFindings))
  {
    return DV_ERR_IO;
  }
  if (uHostLen > 1u)
  {
    qsort(pstHost, uHostLen, sizeof(dv__aroll_seg_st), dv__aroll_cmp);
  }
  for (uI = 0u; uI < uHostLen; uI++)
  {
    dv__aroll_check_single(&pstHost[uI], dFps, pstBl, pstActionIdx, pstFindings);
    if (0u == uI)
    {
      dBlockStart = pstHost[0].dT0;
      dBlockEnd = pstHost[0].dT1;
      continue;
    }
    if ((pstHost[uI].dT0 - dBlockEnd) <= 0.05)
    {
      dv__aroll_check_pair(&pstHost[uI - 1u], &pstHost[uI], DM_TRUE, bCheckCrossBlock, pstFindings);
      if (pstHost[uI].dT1 > dBlockEnd)
      {
        dBlockEnd = pstHost[uI].dT1;
      }
    }
    else
    {
      dv__aroll_check_block_dur(dBlockStart, dBlockEnd, pstFindings);
      dv__aroll_check_pair(&pstHost[uI - 1u], &pstHost[uI], DM_FALSE, bCheckCrossBlock,
                           pstFindings);
      dBlockStart = pstHost[uI].dT0;
      dBlockEnd = pstHost[uI].dT1;
    }
  }
  if (uHostLen > 0u)
  {
    dv__aroll_check_block_dur(dBlockStart, dBlockEnd, pstFindings);
  }
  dv_mem_free(pstHost);
  return DV_ERR_OK;
}

dv_err_code_et dv_mod_aroll(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                            dm_out dv_error_st *pstErr)
{
  const char *pcEdl = dv_jget_str(pstArgs, "edl");
  const char *pcBl = dv_jget_str(pstArgs, "blacklist");
  const char *pcActIdx = dv_jget_str(pstArgs, "action_index");
  bool_t bCross = dv_jget_bool(pstArgs, "check_cross_block_scale", DM_FALSE);
  dv_json_st *pstEdl = NULL;
  dv_json_st *pstActDoc = NULL;
  dv_json_st *pstFindings = NULL;
  dv_json_st *pstOut = NULL;
  dv_blacklist_st stBl;
  char acSha13[13];
  dv_err_code_et eRc = DV_ERR_OK;

  if ((NULL == pcEdl) || ('\0' == pcEdl[0]))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "aroll requires 'edl' path");
  }
  eRc = dv_json_parse_file(pcEdl, DV_MAX_EDL_BYTES, &pstEdl, pstErr);
  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  dv_bl_init(&stBl);
  if ((NULL != pcBl) && ('\0' != pcBl[0]))
  {
    eRc = dv_bl_load_file(&stBl, pcBl, pstErr);
    if (DV_ERR_OK != eRc)
    {
      dv_json_free(pstEdl);
      dv_bl_free(&stBl);
      return eRc;
    }
  }
  if ((NULL != pcActIdx) && ('\0' != pcActIdx[0]))
  {
    eRc = dv_json_parse_file(pcActIdx, DV_MAX_SMALL_BYTES, &pstActDoc, pstErr);
    if (DV_ERR_OK != eRc)
    {
      dv_json_free(pstEdl);
      dv_bl_free(&stBl);
      return eRc;
    }
  }
  pstFindings = dv_json_new_arr();
  eRc = dv_aroll_eval_doc(pstEdl, &stBl, pstActDoc, bCross, pstFindings);
  acSha13[0] = '\0';
  if (DV_ERR_OK == eRc)
  {
    (void)dv_edl_sha_from_json(pstEdl, acSha13, pstErr);
  }
  dv_json_free(pstActDoc);
  dv_json_free(pstEdl);
  dv_bl_free(&stBl);
  if (DV_ERR_OK != eRc)
  {
    dv_json_free(pstFindings);
    return dv_err_set(pstErr, eRc, "invalid EDL parameters (e.g. fps or segs)");
  }
  pstOut = dv_json_new_obj();
  dv_jset_bool(pstOut, "pass", (0u == pstFindings->u.stArr.uLen) ? DM_TRUE : DM_FALSE);
  dv_jset_str(pstOut, "edl_sha", acSha13);
  dv_jset_int(pstOut, "violations", (int64)pstFindings->u.stArr.uLen);
  (void)dv_json_obj_set(pstOut, "findings", pstFindings);
  *ppstOut = pstOut;
  return (0u == pstFindings->u.stArr.uLen) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
}
