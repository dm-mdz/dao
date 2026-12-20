/**
 ******************************************************************************
 * @file    vid_sub_diff.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   模块 3：锁稿/tts_lines/SRT/ASS/JSON 字幕解析、保留全角数字字母的去标点
 *          有界 Myers Diff（D_MAX=256）、达芬奇纯数字图片名拦截与停留时长公式。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <ctype.h>  /* isdigit / isspace */
#include <stdio.h>  /* sscanf */
#include <stdlib.h> /* strtol */
#include <string.h> /* strncmp / strstr / strchr / strrchr / strlen / memcpy */

#define DV__MYERS_DMAX 256
#define DV__SUB_DEFAULT_SLACK 0.15

typedef struct
{
  double dStart;
  double dEnd;
  char *pcText;
  char *pcId;
} dv__sub_item_st;

typedef struct
{
  dv__sub_item_st *pstItems;
  size_t uLen;
  size_t uCap;
} dv__sub_list_st;

static void dv__sub_list_free(dm_io dv__sub_list_st *pstL)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstL->uLen; uI++)
  {
    dv_mem_free(pstL->pstItems[uI].pcText);
    dv_mem_free(pstL->pstItems[uI].pcId);
  }
  dv_mem_free(pstL->pstItems);
  pstL->pstItems = NULL;
  pstL->uLen = 0u;
  pstL->uCap = 0u;
  return;
}

static dv_err_code_et dv__sub_list_push(dm_io dv__sub_list_st *pstL, dm_in double dStart,
                                        dm_in double dEnd, dm_in const char *pcText,
                                        dm_in const char *pcId)
{
  if (pstL->uLen == pstL->uCap)
  {
    size_t uNewCap = (0u == pstL->uCap) ? 64u : (pstL->uCap * 2u);
    dv__sub_item_st *pstNew = (dv__sub_item_st *)dv_mem_realloc(
        pstL->pstItems, uNewCap * sizeof(dv__sub_item_st), DV_MEM_TAG_SUB);
    if (NULL == pstNew)
    {
      return DV_ERR_IO;
    }
    pstL->pstItems = pstNew;
    pstL->uCap = uNewCap;
  }
  pstL->pstItems[pstL->uLen].dStart = dStart;
  pstL->pstItems[pstL->uLen].dEnd = dEnd;
  pstL->pstItems[pstL->uLen].pcText = dv_strdup((NULL != pcText) ? pcText : "", DV_MEM_TAG_SUB);
  pstL->pstItems[pstL->uLen].pcId = dv_strdup((NULL != pcId) ? pcId : "", DV_MEM_TAG_SUB);
  pstL->uLen++;
  return DV_ERR_OK;
}

/* ==========================================================================
 * 1. 锁稿 / tts_lines / SRT / ASS / JSON 字幕解析（闭环 W5D-05）
 * ========================================================================== */

static void dv__norm_newlines(dm_in const char *pcIn, dm_in size_t uLen, dm_out dv_sb_st *pstOut)
{
  size_t uI = 0u;

  dv_sb_clear(pstOut);
  if ((uLen >= 3u) && ('\xef' == pcIn[0]) && ('\xbb' == pcIn[1]) && ('\xbf' == pcIn[2]))
  {
    uI = 3u;
  }
  while (uI < uLen)
  {
    if ('\r' == pcIn[uI])
    {
      (void)dv_sb_append_ch(pstOut, '\n');
      if ((uI + 1u < uLen) && ('\n' == pcIn[uI + 1u]))
      {
        uI++;
      }
    }
    else
    {
      (void)dv_sb_append_ch(pstOut, pcIn[uI]);
    }
    uI++;
  }
  return;
}

dv_err_code_et dv_sub_load_script_text(dm_in const char *pcPath, dm_out dv_sb_st *pstOut,
                                       dm_out dv_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dv_sb_st stNorm;
  const char *pcCur = NULL;
  bool_t bInComment = DM_FALSE;
  dv_err_code_et eRc = dv_plat_read_file(pcPath, DV_MAX_SUB_BYTES, &pcRaw, &uLen, pstErr);

  dv_sb_clear(pstOut);
  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  dv_sb_init(&stNorm);
  dv__norm_newlines(pcRaw, uLen, &stNorm);
  dv_plat_free_file_buf(pcRaw);
  pcCur = (NULL != stNorm.pcData) ? stNorm.pcData : "";
  /* 跳过 YAML Frontmatter */
  if (0 == strncmp(pcCur, "---\n", 4u))
  {
    const char *pcClose = strstr(pcCur + 4, "\n---\n");
    if (NULL != pcClose)
    {
      pcCur = pcClose + 5;
    }
  }
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLineLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    const char *pcP = pcCur;
    size_t uI = 0u;

    /* 忽略 Markdown 标题行 ^#+  */
    if ('#' == *pcP)
    {
      while ((uI < uLineLen) && ('#' == pcP[uI]))
      {
        uI++;
      }
      if ((uI < uLineLen) && (' ' == pcP[uI]))
      {
        pcCur = (NULL != pcNl) ? (pcNl + 1) : (pcCur + uLineLen);
        continue;
      }
    }
    uI = 0u;
    while (uI < uLineLen)
    {
      if (DM_TRUE == bInComment)
      {
        if ((uI + 3u <= uLineLen) && (0 == strncmp(pcP + uI, "-->", 3u)))
        {
          bInComment = DM_FALSE;
          uI += 3u;
        }
        else
        {
          uI++;
        }
      }
      else if ((uI + 4u <= uLineLen) && (0 == strncmp(pcP + uI, "<!--", 4u)))
      {
        bInComment = DM_TRUE;
        uI += 4u;
      }
      else
      {
        (void)dv_sb_append_ch(pstOut, pcP[uI]);
        uI++;
      }
    }
    (void)dv_sb_append_ch(pstOut, '\n');
    pcCur = (NULL != pcNl) ? (pcNl + 1) : (pcCur + uLineLen);
  }
  dv_sb_free(&stNorm);
  return DV_ERR_OK;
}

dv_err_code_et dv_sub_load_tts_text(dm_in const char *pcPath, dm_out dv_sb_st *pstOut,
                                    dm_out dv_error_st *pstErr)
{
  dv_json_st *pstDoc = NULL;
  const dv_json_st *pstArr = NULL;
  size_t uI = 0u;
  dv_err_code_et eRc = dv_json_parse_file(pcPath, DV_MAX_SUB_BYTES, &pstDoc, pstErr);

  dv_sb_clear(pstOut);
  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DV_JSON_ARR == pstDoc->eType)
  {
    pstArr = pstDoc;
  }
  else if (DV_JSON_OBJ == pstDoc->eType)
  {
    pstArr = dv_json_obj_get(pstDoc, "lines");
  }
  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType))
  {
    dv_json_free(pstDoc);
    return dv_err_set(pstErr, DV_ERR_ARGS, "tts_lines json must be array or {lines:[...]}");
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
    const char *pcTxt = dv_jget_str(pstIt, "script");
    if (NULL == pcTxt)
    {
      pcTxt = dv_jget_str(pstIt, "text");
    }
    if (NULL != pcTxt)
    {
      (void)dv_sb_append(pstOut, pcTxt);
      (void)dv_sb_append_ch(pstOut, '\n');
    }
  }
  dv_json_free(pstDoc);
  return DV_ERR_OK;
}

static void dv__strip_sub_tags(dm_in const char *pcIn, dm_in size_t uLen, dm_in bool_t bAssEsc,
                               dm_out dv_sb_st *pstOut)
{
  size_t uI = 0u;

  dv_sb_clear(pstOut);
  while (uI < uLen)
  {
    if ('{' == pcIn[uI])
    {
      while ((uI < uLen) && ('}' != pcIn[uI]))
      {
        uI++;
      }
      if (uI < uLen)
      {
        uI++;
      }
      continue;
    }
    if ((DM_FALSE == bAssEsc) && ('<' == pcIn[uI]))
    {
      size_t uK = uI + 1u;
      while ((uK < uLen) && ('>' != pcIn[uK]) && ((uK - uI) < 64u))
      {
        uK++;
      }
      if ((uK < uLen) && ('>' == pcIn[uK]))
      {
        uI = uK + 1u;
        continue;
      }
    }
    if ((DM_TRUE == bAssEsc) && ('\\' == pcIn[uI]) && (uI + 1u < uLen) &&
        (('N' == pcIn[uI + 1u]) || ('n' == pcIn[uI + 1u]) || ('h' == pcIn[uI + 1u])))
    {
      (void)dv_sb_append_ch(pstOut, ' ');
      uI += 2u;
      continue;
    }
    (void)dv_sb_append_ch(pstOut, pcIn[uI]);
    uI++;
  }
  return;
}

static bool_t dv__parse_srt_tc(dm_in const char *pcLine, dm_out double *pdStart,
                               dm_out double *pdEnd)
{
  int iH1 = 0, iM1 = 0, iS1 = 0, iMs1 = 0;
  int iH2 = 0, iM2 = 0, iS2 = 0, iMs2 = 0;
  char cSep1 = ',', cSep2 = ',';

  if (10 != sscanf(pcLine, "%d:%d:%d%c%d --> %d:%d:%d%c%d", &iH1, &iM1, &iS1, &cSep1, &iMs1, &iH2,
                   &iM2, &iS2, &cSep2, &iMs2))
  {
    return DM_FALSE;
  }
  *pdStart = (double)iH1 * 3600.0 + (double)iM1 * 60.0 + (double)iS1 + (double)iMs1 / 1000.0;
  *pdEnd = (double)iH2 * 3600.0 + (double)iM2 * 60.0 + (double)iS2 + (double)iMs2 / 1000.0;
  return DM_TRUE;
}

static bool_t dv__parse_ass_tc(dm_in const char *pcS, dm_out double *pdSec)
{
  int iH = 0, iM = 0, iS = 0, iCs = 0;

  if (4 != sscanf(pcS, "%d:%d:%d.%d", &iH, &iM, &iS, &iCs))
  {
    return DM_FALSE;
  }
  *pdSec = (double)iH * 3600.0 + (double)iM * 60.0 + (double)iS + (double)iCs / 100.0;
  return DM_TRUE;
}

static dv_err_code_et dv__parse_srt(dm_in const char *pcNorm, dm_io dv__sub_list_st *pstList)
{
  const char *pcCur = pcNorm;
  dv_sb_st stBody;
  dv_sb_st stClean;
  size_t uIdx = 0u;

  dv_sb_init(&stBody);
  dv_sb_init(&stClean);
  while ('\0' != *pcCur)
  {
    double dStart = 0.0;
    double dEnd = 0.0;
    const char *pcNl = strchr(pcCur, '\n');
    size_t uL = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);

    if (NULL == strstr(pcCur, "-->"))
    {
      break;
    }
    if ((uL > 10u) && (NULL != strstr(pcCur, "-->")) &&
        ((NULL == pcNl) || (strstr(pcCur, "-->") < pcNl)) &&
        (DM_TRUE == dv__parse_srt_tc(pcCur, &dStart, &dEnd)))
    {
      char acId[24];
      dv_sb_clear(&stBody);
      pcCur = (NULL != pcNl) ? (pcNl + 1) : (pcCur + uL);
      while ('\0' != *pcCur)
      {
        const char *pcN2 = strchr(pcCur, '\n');
        size_t uL2 = (NULL != pcN2) ? (size_t)(pcN2 - pcCur) : strlen(pcCur);
        if (0u == uL2)
        {
          pcCur = (NULL != pcN2) ? (pcN2 + 1) : pcCur;
          break;
        }
        if (stBody.uLen > 0u)
        {
          (void)dv_sb_append_ch(&stBody, ' ');
        }
        (void)dv_sb_append_n(&stBody, pcCur, uL2);
        pcCur = (NULL != pcN2) ? (pcN2 + 1) : (pcCur + uL2);
      }
      dv__strip_sub_tags((NULL != stBody.pcData) ? stBody.pcData : "", stBody.uLen, DM_FALSE,
                         &stClean);
      (void)snprintf(acId, sizeof(acId), "SRT#%zu", ++uIdx);
      (void)dv__sub_list_push(pstList, dStart, dEnd, (NULL != stClean.pcData) ? stClean.pcData : "",
                              acId);
      continue;
    }
    pcCur = (NULL != pcNl) ? (pcNl + 1) : (pcCur + uL);
  }
  dv_sb_free(&stBody);
  dv_sb_free(&stClean);
  return DV_ERR_OK;
}

typedef struct
{
  size_t uCols;
  int iStartCol;
  int iEndCol;
  int iTextCol;
  size_t uIdx;
} dv__ass_fmt_st;

static void dv__ass_parse_format(dm_in const char *pcLine, dm_in size_t uLen,
                                 dm_io dv__ass_fmt_st *pstFmt)
{
  const char *pcP = pcLine + 7; /* after "Format:" */
  const char *pcLim = pcLine + uLen;
  size_t uCol = 0u;

  pstFmt->uCols = 0u;
  pstFmt->iStartCol = -1;
  pstFmt->iEndCol = -1;
  pstFmt->iTextCol = -1;
  while (pcP <= pcLim)
  {
    const char *pcComma = pcP;
    const char *pcS = pcP;
    const char *pcE = NULL;
    while ((pcComma < pcLim) && (',' != *pcComma))
    {
      pcComma++;
    }
    pcE = pcComma;
    while ((pcS < pcE) && (0 != isspace((unsigned char)*pcS)))
    {
      pcS++;
    }
    while ((pcE > pcS) && (0 != isspace((unsigned char)*(pcE - 1))))
    {
      pcE--;
    }
    if ((5u == (size_t)(pcE - pcS)) && (0 == strncmp(pcS, "Start", 5u)))
    {
      pstFmt->iStartCol = (int)uCol;
    }
    else if ((3u == (size_t)(pcE - pcS)) && (0 == strncmp(pcS, "End", 3u)))
    {
      pstFmt->iEndCol = (int)uCol;
    }
    else if ((4u == (size_t)(pcE - pcS)) && (0 == strncmp(pcS, "Text", 4u)))
    {
      pstFmt->iTextCol = (int)uCol;
    }
    uCol++;
    if (pcComma >= pcLim)
    {
      break;
    }
    pcP = pcComma + 1;
  }
  pstFmt->uCols = uCol;
  return;
}

static void dv__ass_parse_dialogue(dm_in const char *pcLine, dm_in size_t uLen,
                                   dm_io dv__ass_fmt_st *pstFmt, dm_io dv_sb_st *pstClean,
                                   dm_io dv__sub_list_st *pstList)
{
  const char *pcP = pcLine + 9;
  const char *pcLim = pcLine + uLen;
  double dStart = 0.0;
  double dEnd = 0.0;
  bool_t bHasS = DM_FALSE;
  bool_t bHasE = DM_FALSE;
  size_t uC = 0u;

  while (uC < pstFmt->uCols)
  {
    const char *pcEnd = pcLim;
    if (uC + 1u < pstFmt->uCols)
    {
      pcEnd = pcP;
      while ((pcEnd < pcLim) && (',' != *pcEnd))
      {
        pcEnd++;
      }
    }
    if ((int)uC == pstFmt->iStartCol)
    {
      bHasS = dv__parse_ass_tc(pcP, &dStart);
    }
    else if ((int)uC == pstFmt->iEndCol)
    {
      bHasE = dv__parse_ass_tc(pcP, &dEnd);
    }
    else if ((int)uC == pstFmt->iTextCol)
    {
      char acId[24];
      dv__strip_sub_tags(pcP, (size_t)(pcLim - pcP), DM_TRUE, pstClean);
      if ((DM_TRUE == bHasS) && (DM_TRUE == bHasE))
      {
        (void)snprintf(acId, sizeof(acId), "ASS#%zu", ++pstFmt->uIdx);
        (void)dv__sub_list_push(pstList, dStart, dEnd,
                                (NULL != pstClean->pcData) ? pstClean->pcData : "", acId);
      }
      break;
    }
    pcP = (pcEnd < pcLim) ? (pcEnd + 1) : pcLim;
    uC++;
  }
  return;
}

static dv_err_code_et dv__parse_ass(dm_in const char *pcNorm, dm_io dv__sub_list_st *pstList)
{
  const char *pcCur = pcNorm;
  bool_t bInEvents = DM_FALSE;
  dv__ass_fmt_st stFmt;
  dv_sb_st stClean;

  stFmt.uCols = 10u;
  stFmt.iStartCol = 1;
  stFmt.iEndCol = 2;
  stFmt.iTextCol = 9;
  stFmt.uIdx = 0u;
  dv_sb_init(&stClean);
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);

    if ((uLen >= 8u) && (0 == strncmp(pcCur, "[Events]", 8u)))
    {
      bInEvents = DM_TRUE;
    }
    else if ((uLen > 0u) && ('[' == pcCur[0]))
    {
      bInEvents = DM_FALSE;
    }
    else if ((DM_TRUE == bInEvents) && (uLen > 7u) && (0 == strncmp(pcCur, "Format:", 7u)))
    {
      dv__ass_parse_format(pcCur, uLen, &stFmt);
    }
    else if ((DM_TRUE == bInEvents) && (uLen > 9u) && (0 == strncmp(pcCur, "Dialogue:", 9u)) &&
             (stFmt.iStartCol >= 0) && (stFmt.iEndCol >= 0) && (stFmt.iTextCol >= 0) &&
             (stFmt.uCols > 1u))
    {
      dv__ass_parse_dialogue(pcCur, uLen, &stFmt, &stClean, pstList);
    }
    pcCur = (NULL != pcNl) ? (pcNl + 1) : (pcCur + uLen);
  }
  dv_sb_free(&stClean);
  return DV_ERR_OK;
}

static dv_err_code_et dv__load_subtitles(dm_in const char *pcPath, dm_out dv__sub_list_st *pstList,
                                         dm_out dv_sb_st *pstAllText, dm_out dv_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  size_t uI = 0u;
  dv_err_code_et eRc = DV_ERR_OK;

  memset(pstList, 0, sizeof(*pstList));
  dv_sb_clear(pstAllText);
  if (DM_TRUE == dv_str_ends_with_ci(pcPath, ".json"))
  {
    dv_json_st *pstDoc = NULL;
    const dv_json_st *pstArr = NULL;
    eRc = dv_json_parse_file(pcPath, DV_MAX_SUB_BYTES, &pstDoc, pstErr);
    if (DV_ERR_OK != eRc)
    {
      return eRc;
    }
    pstArr = (DV_JSON_ARR == pstDoc->eType) ? pstDoc : dv_json_obj_get(pstDoc, "items");
    if (NULL == pstArr)
    {
      pstArr = dv_json_obj_get(pstDoc, "subs");
    }
    if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType))
    {
      dv_json_free(pstDoc);
      return dv_err_set(pstErr, DV_ERR_ARGS, "json subtitle must be array or {items/subs:[...]}");
    }
    for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
      double dS = 0.0;
      double dE = 0.0;
      const char *pcTxt = dv_jget_str(pstIt, "text");
      const char *pcId = dv_jget_str(pstIt, "id");
      if (DM_FALSE == dv_jget_num(pstIt, "start", &dS))
      {
        (void)dv_jget_num(pstIt, "t0", &dS);
      }
      if (DM_FALSE == dv_jget_num(pstIt, "end", &dE))
      {
        (void)dv_jget_num(pstIt, "t1", &dE);
      }
      (void)dv__sub_list_push(pstList, dS, dE, pcTxt, (NULL != pcId) ? pcId : "");
    }
    dv_json_free(pstDoc);
  }
  else
  {
    dv_sb_st stNorm;
    eRc = dv_plat_read_file(pcPath, DV_MAX_SUB_BYTES, &pcRaw, &uLen, pstErr);
    if (DV_ERR_OK != eRc)
    {
      return eRc;
    }
    dv_sb_init(&stNorm);
    dv__norm_newlines(pcRaw, uLen, &stNorm);
    dv_plat_free_file_buf(pcRaw);
    if (DM_TRUE == dv_str_ends_with_ci(pcPath, ".ass"))
    {
      eRc = dv__parse_ass((NULL != stNorm.pcData) ? stNorm.pcData : "", pstList);
    }
    else
    {
      eRc = dv__parse_srt((NULL != stNorm.pcData) ? stNorm.pcData : "", pstList);
    }
    dv_sb_free(&stNorm);
    if (DV_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  for (uI = 0u; uI < pstList->uLen; uI++)
  {
    (void)dv_sb_append(pstAllText, pstList->pstItems[uI].pcText);
    (void)dv_sb_append_ch(pstAllText, '\n');
  }
  return DV_ERR_OK;
}

/* ==========================================================================
 * 2. 有界 Myers Diff（D_MAX = 256，全同快速路径 < 1 ms）
 * ========================================================================== */

static void dv__emit_diff_hunk(dm_in const dv_cp_vec_st *pstExp, dm_in const dv_cp_vec_st *pstAct,
                               dm_in size_t uPosE, dm_in size_t uPosA, dm_io dv_json_st *pstOut)
{
  dv_sb_st stECtx;
  dv_sb_st stACtx;
  size_t uStartE = (uPosE > 8u) ? (uPosE - 8u) : 0u;
  size_t uStartA = (uPosA > 8u) ? (uPosA - 8u) : 0u;

  dv_sb_init(&stECtx);
  dv_sb_init(&stACtx);
  (void)dv_cp_vec_to_utf8(pstExp, uStartE, 24u, &stECtx);
  (void)dv_cp_vec_to_utf8(pstAct, uStartA, 24u, &stACtx);
  dv_jset_str(pstOut, "code", "SUB_TEXT_MISMATCH");
  dv_jset_str(pstOut, "level", "error");
  dv_jset_int(pstOut, "pos", (int64)uPosE);
  dv_jset_str(pstOut, "expect_ctx", (NULL != stECtx.pcData) ? stECtx.pcData : "");
  dv_jset_str(pstOut, "actual_ctx", (NULL != stACtx.pcData) ? stACtx.pcData : "");
  dv_sb_free(&stECtx);
  dv_sb_free(&stACtx);
  return;
}

typedef struct
{
  int iX;
  int iY;
  char cOp; /* 'D' delete, 'I' insert */
} dv__diff_op_st;

typedef struct
{
  const uint32 *puData;
  int iLen;
} dv__cp_slice_st;

static bool_t dv__myers_bounded(dm_in dv__cp_slice_st stA, dm_in dv__cp_slice_st stB,
                                dm_out dv__diff_op_st *pstOps, dm_out int *piOpsLen)
{
  const uint32 *puA = stA.puData;
  const uint32 *puB = stB.puData;
  int iN = stA.iLen;
  int iM = stB.iLen;
  int iMaxD = DV__MYERS_DMAX;
  int iWidth = 2 * iMaxD + 3;
  int iOff = iMaxD + 1;
  int *piTrace = NULL;
  int iD = 0;
  int iFoundD = -1;

  *piOpsLen = 0;
  if ((iN - iM > iMaxD) || (iM - iN > iMaxD))
  {
    return DM_FALSE;
  }
  piTrace = (int *)dv_mem_calloc((size_t)(iMaxD + 1) * (size_t)iWidth, sizeof(int), DV_MEM_TAG_SUB);
  if (NULL == piTrace)
  {
    return DM_FALSE;
  }
  for (iD = 0; iD <= iMaxD; iD++)
  {
    int *piV = piTrace + (size_t)iD * (size_t)iWidth;
    int iK = 0;
    if (iD > 0)
    {
      memcpy(piV, piTrace + (size_t)(iD - 1) * (size_t)iWidth, (size_t)iWidth * sizeof(int));
    }
    for (iK = -iD; iK <= iD; iK += 2)
    {
      int iX = 0;
      int iY = 0;
      if ((iK == -iD) || ((iK != iD) && (piV[iOff + iK - 1] < piV[iOff + iK + 1])))
      {
        iX = piV[iOff + iK + 1];
      }
      else
      {
        iX = piV[iOff + iK - 1] + 1;
      }
      iY = iX - iK;
      while ((iX < iN) && (iY < iM) && (puA[iX] == puB[iY]))
      {
        iX++;
        iY++;
      }
      piV[iOff + iK] = iX;
      if ((iX >= iN) && (iY >= iM))
      {
        iFoundD = iD;
        break;
      }
    }
    if (iFoundD >= 0)
    {
      break;
    }
  }
  if (iFoundD < 0)
  {
    dv_mem_free(piTrace);
    return DM_FALSE;
  }
  /* 回溯编辑路径 */
  {
    int iX = iN;
    int iY = iM;
    int iStep = iFoundD;
    int iCnt = 0;
    while (iStep > 0)
    {
      const int *piPrev = piTrace + (size_t)(iStep - 1) * (size_t)iWidth;
      int iK = iX - iY;
      int iPrevK =
          ((iK == -iStep) || ((iK != iStep) && (piPrev[iOff + iK - 1] < piPrev[iOff + iK + 1])))
              ? (iK + 1)
              : (iK - 1);
      int iPrevX = piPrev[iOff + iPrevK];
      int iPrevY = iPrevX - iPrevK;
      while ((iX > iPrevX) && (iY > iPrevY))
      {
        iX--;
        iY--;
      }
      if (iX == iPrevX)
      {
        pstOps[iCnt].iX = iPrevX;
        pstOps[iCnt].iY = iPrevY;
        pstOps[iCnt].cOp = 'I';
      }
      else
      {
        pstOps[iCnt].iX = iPrevX;
        pstOps[iCnt].iY = iPrevY;
        pstOps[iCnt].cOp = 'D';
      }
      iCnt++;
      iX = iPrevX;
      iY = iPrevY;
      iStep--;
    }
    *piOpsLen = iCnt;
  }
  dv_mem_free(piTrace);
  return DM_TRUE;
}

dv_err_code_et dv_sub_diff_texts(dm_in const char *pcExpect, dm_in const char *pcActual,
                                 dm_in const char *pcLabel, dm_io dv_json_st *pstFindings)
{
  dv_cp_vec_st stE;
  dv_cp_vec_st stA;
  size_t uPre = 0u;
  size_t uSuf = 0u;
  size_t uMidE = 0u;
  size_t uMidA = 0u;
  dv__diff_op_st astOps[DV__MYERS_DMAX];
  int iOpsLen = 0;

  (void)dv_utf8_strip_punct((NULL != pcExpect) ? pcExpect : "",
                            (NULL != pcExpect) ? strlen(pcExpect) : 0u, &stE);
  (void)dv_utf8_strip_punct((NULL != pcActual) ? pcActual : "",
                            (NULL != pcActual) ? strlen(pcActual) : 0u, &stA);
  while ((uPre < stE.uLen) && (uPre < stA.uLen) && (stE.pu32Cps[uPre] == stA.pu32Cps[uPre]))
  {
    uPre++;
  }
  while ((uSuf < (stE.uLen - uPre)) && (uSuf < (stA.uLen - uPre)) &&
         (stE.pu32Cps[stE.uLen - 1u - uSuf] == stA.pu32Cps[stA.uLen - 1u - uSuf]))
  {
    uSuf++;
  }
  uMidE = stE.uLen - uPre - uSuf;
  uMidA = stA.uLen - uPre - uSuf;
  if ((0u == uMidE) && (0u == uMidA))
  {
    dv_cp_vec_free(&stE);
    dv_cp_vec_free(&stA);
    return DV_ERR_OK;
  }
  if ((uMidE <= 32768u) && (uMidA <= 32768u))
  {
    dv__cp_slice_st stSliceE = {stE.pu32Cps + uPre, (int)uMidE};
    dv__cp_slice_st stSliceA = {stA.pu32Cps + uPre, (int)uMidA};
    if ((DM_TRUE == dv__myers_bounded(stSliceE, stSliceA, astOps, &iOpsLen)) && (iOpsLen > 0))
    {
      int iIdx = iOpsLen - 1;
      int iEmitted = 0;
      while ((iIdx >= 0) && (iEmitted < 32))
      {
        const char *pcKind = ('D' == astOps[iIdx].cOp) ? "delete" : "insert";
        size_t uPosE = uPre + (size_t)astOps[iIdx].iX;
        size_t uPosA = uPre + (size_t)astOps[iIdx].iY;
        dv_json_st *pstF = dv_json_new_obj();
        if ((iIdx > 0) && ('D' == astOps[iIdx].cOp) && ('I' == astOps[iIdx - 1].cOp) &&
            (astOps[iIdx - 1].iX == (astOps[iIdx].iX + 1)) &&
            (astOps[iIdx - 1].iY == astOps[iIdx].iY))
        {
          pcKind = "replace";
          iIdx--;
        }
        dv__emit_diff_hunk(&stE, &stA, uPosE, uPosA, pstF);
        dv_jset_str(pstF, "kind", pcKind);
        dv_jset_str(pstF, "segment_id", (NULL != pcLabel) ? pcLabel : "");
        (void)dv_json_arr_push(pstFindings, pstF);
        iEmitted++;
        iIdx--;
      }
      dv_cp_vec_free(&stE);
      dv_cp_vec_free(&stA);
      return DV_ERR_OK;
    }
  }
  {
    dv_json_st *pstF = dv_json_new_obj();
    dv__emit_diff_hunk(&stE, &stA, uPre, uPre, pstF);
    dv_jset_str(pstF, "kind", (0u == uMidE) ? "insert" : ((0u == uMidA) ? "delete" : "replace"));
    dv_jset_str(pstF, "segment_id", (NULL != pcLabel) ? pcLabel : "");
    (void)dv_json_arr_push(pstFindings, pstF);
  }
  dv_cp_vec_free(&stE);
  dv_cp_vec_free(&stA);
  return DV_ERR_OK;
}

/* ==========================================================================
 * 3. 达芬奇纯数字图片名拦截与停留时长公式（TC-VID-07）
 * ========================================================================== */

static bool_t dv__is_image_ext(dm_in const char *pcName)
{
  return ((DM_TRUE == dv_str_ends_with_ci(pcName, ".png")) ||
          (DM_TRUE == dv_str_ends_with_ci(pcName, ".jpg")) ||
          (DM_TRUE == dv_str_ends_with_ci(pcName, ".jpeg")) ||
          (DM_TRUE == dv_str_ends_with_ci(pcName, ".webp")) ||
          (DM_TRUE == dv_str_ends_with_ci(pcName, ".tif")) ||
          (DM_TRUE == dv_str_ends_with_ci(pcName, ".tiff")))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dv__is_pure_numeric_stem(dm_in const char *pcName)
{
  const char *pcBase = dv_plat_path_basename(pcName);
  const char *pcDot = strrchr(pcBase, '.');
  const char *pcP = pcBase;

  if ((NULL == pcDot) || (pcDot == pcBase))
  {
    return DM_FALSE;
  }
  while (pcP < pcDot)
  {
    if ((*pcP < '0') || (*pcP > '9'))
    {
      return DM_FALSE;
    }
    pcP++;
  }
  return DM_TRUE;
}

static int dv__img_scan_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dv_json_st *pstFindings = (dv_json_st *)pvUser;

  if ((DV_DIRENT_DIR != iType) && (DM_TRUE == dv__is_image_ext(pcName)) &&
      (DM_TRUE == dv__is_pure_numeric_stem(pcName)))
  {
    dv_json_st *pstF = dv_json_new_obj();
    dv_jset_str(pstF, "code", "RESOLVE_NUMERIC_IMAGE_NAME");
    dv_jset_str(pstF, "level", "error");
    dv_jset_str(pstF, "file", pcName);
    (void)dv_json_arr_push(pstFindings, pstF);
  }
  return 0;
}

dv_err_code_et dv_sub_check_numeric_images(dm_in const char *pcDir, dm_in const dv_sv_st *pstFiles,
                                           dm_io dv_json_st *pstFindings)
{
  size_t uI = 0u;

  if ((NULL != pcDir) && ('\0' != pcDir[0]) && (DM_TRUE == dv_plat_path_is_dir(pcDir)))
  {
    (void)dv_plat_scandir(pcDir, dv__img_scan_cb, pstFindings);
  }
  if (NULL != pstFiles)
  {
    for (uI = 0u; uI < pstFiles->uLen; uI++)
    {
      if ((DM_TRUE == dv__is_image_ext(pstFiles->ppcItems[uI])) &&
          (DM_TRUE == dv__is_pure_numeric_stem(pstFiles->ppcItems[uI])))
      {
        dv_json_st *pstF = dv_json_new_obj();
        dv_jset_str(pstF, "code", "RESOLVE_NUMERIC_IMAGE_NAME");
        dv_jset_str(pstF, "level", "error");
        dv_jset_str(pstF, "file", pstFiles->ppcItems[uI]);
        (void)dv_json_arr_push(pstFindings, pstF);
      }
    }
  }
  return DV_ERR_OK;
}

static void dv__check_stay_durations(dm_in const dv__sub_list_st *pstList, dm_in double dSlack,
                                     dm_io dv_json_st *pstFindings)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstList->uLen; uI++)
  {
    const dv__sub_item_st *pstIt = &pstList->pstItems[uI];
    dv_cp_vec_st stV;
    size_t uChars = 1u;
    double dMinDur = 0.0;
    double dActual = pstIt->dEnd - pstIt->dStart;

    (void)dv_utf8_strip_punct(pstIt->pcText, strlen(pstIt->pcText), &stV);
    uChars = (stV.uLen > 0u) ? stV.uLen : 1u;
    dv_cp_vec_free(&stV);
    dMinDur = ((double)uChars / 6.0) + 0.5;
    if ((dActual <= 0.0) || ((dActual + dSlack) < dMinDur))
    {
      char acTc[24];
      dv_json_st *pstF = dv_json_new_obj();
      dv_format_tc(pstIt->dStart, acTc);
      dv_jset_str(pstF, "code", "SUB_DURATION_TOO_SHORT");
      dv_jset_str(pstF, "level", "error");
      dv_jset_str(pstF, "id", pstIt->pcId);
      dv_jset_str(pstF, "tc", acTc);
      dv_jset_int(pstF, "chars", (int64)uChars);
      dv_jset_num(pstF, "actual_sec", dActual);
      dv_jset_num(pstF, "min_sec", dMinDur);
      (void)dv_json_arr_push(pstFindings, pstF);
    }
  }
  return;
}

dv_err_code_et dv_mod_sub_diff(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                               dm_out dv_error_st *pstErr)
{
  const char *pcScript = dv_jget_str(pstArgs, "script");
  const char *pcTts = dv_jget_str(pstArgs, "tts_lines");
  const char *pcSub = dv_jget_str(pstArgs, "subtitle");
  const char *pcImgDir = dv_jget_str(pstArgs, "images_dir");
  const dv_json_st *pstImgArr = dv_json_obj_get(pstArgs, "images");
  double dSlack = DV__SUB_DEFAULT_SLACK;
  bool_t bCheckDur = dv_jget_bool(pstArgs, "check_duration", DM_TRUE);
  dv_sb_st stScriptTxt;
  dv_sb_st stTtsTxt;
  dv_sb_st stSubTxt;
  dv__sub_list_st stSubs;
  dv_sv_st stImgs;
  dv_json_st *pstFindings = dv_json_new_arr();
  dv_json_st *pstOut = NULL;
  dv_err_code_et eRc = DV_ERR_OK;

  (void)dv_jget_num(pstArgs, "slack", &dSlack);
  dv_sb_init(&stScriptTxt);
  dv_sb_init(&stTtsTxt);
  dv_sb_init(&stSubTxt);
  memset(&stSubs, 0, sizeof(stSubs));
  dv_sv_init(&stImgs);

  if ((NULL != pcScript) && ('\0' != pcScript[0]))
  {
    eRc = dv_sub_load_script_text(pcScript, &stScriptTxt, pstErr);
  }
  if ((DV_ERR_OK == eRc) && (NULL != pcTts) && ('\0' != pcTts[0]))
  {
    eRc = dv_sub_load_tts_text(pcTts, &stTtsTxt, pstErr);
  }
  if ((DV_ERR_OK == eRc) && (NULL != pcSub) && ('\0' != pcSub[0]))
  {
    eRc = dv__load_subtitles(pcSub, &stSubs, &stSubTxt, pstErr);
  }
  if (DV_ERR_OK != eRc)
  {
    dv_sb_free(&stScriptTxt);
    dv_sb_free(&stTtsTxt);
    dv_sb_free(&stSubTxt);
    dv__sub_list_free(&stSubs);
    dv_sv_free(&stImgs);
    dv_json_free(pstFindings);
    return eRc;
  }
  if ((NULL != pcScript) && ('\0' != pcScript[0]) && (NULL != pcTts) && ('\0' != pcTts[0]))
  {
    (void)dv_sub_diff_texts(stScriptTxt.pcData, stTtsTxt.pcData, "script_vs_tts", pstFindings);
  }
  if ((NULL != pcTts) && ('\0' != pcTts[0]) && (NULL != pcSub) && ('\0' != pcSub[0]))
  {
    (void)dv_sub_diff_texts(stTtsTxt.pcData, stSubTxt.pcData, "tts_vs_subtitle", pstFindings);
  }
  else if ((NULL != pcScript) && ('\0' != pcScript[0]) && (NULL != pcSub) && ('\0' != pcSub[0]))
  {
    (void)dv_sub_diff_texts(stScriptTxt.pcData, stSubTxt.pcData, "script_vs_subtitle", pstFindings);
  }
  if ((DM_TRUE == bCheckDur) && (stSubs.uLen > 0u))
  {
    dv__check_stay_durations(&stSubs, dSlack, pstFindings);
  }
  if ((NULL != pstImgArr) && (DV_JSON_ARR == pstImgArr->eType))
  {
    size_t uI = 0u;
    for (uI = 0u; uI < pstImgArr->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstIt = pstImgArr->u.stArr.ppstItems[uI];
      if ((NULL != pstIt) && (DV_JSON_STR == pstIt->eType))
      {
        (void)dv_sv_push(&stImgs, pstIt->u.pcStr);
      }
    }
  }
  (void)dv_sub_check_numeric_images(pcImgDir, &stImgs, pstFindings);

  pstOut = dv_json_new_obj();
  dv_jset_bool(pstOut, "pass", (0u == pstFindings->u.stArr.uLen) ? DM_TRUE : DM_FALSE);
  dv_jset_int(pstOut, "subtitle_count", (int64)stSubs.uLen);
  dv_jset_int(pstOut, "violations", (int64)pstFindings->u.stArr.uLen);
  (void)dv_json_obj_set(pstOut, "findings", pstFindings);

  dv_sb_free(&stScriptTxt);
  dv_sb_free(&stTtsTxt);
  dv_sb_free(&stSubTxt);
  dv__sub_list_free(&stSubs);
  dv_sv_free(&stImgs);
  *ppstOut = pstOut;
  return (0u == pstFindings->u.stArr.uLen) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
}
