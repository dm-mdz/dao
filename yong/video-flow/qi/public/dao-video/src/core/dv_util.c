/**
 ******************************************************************************
 * @file    dv_util.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   DM SLUB 标签内存（450..459）、错误模型、dv_sb_st/dv_sv_st、UTF-8 去标点
 *          与防溢出整数微单位金额工具。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <dm.h>
#include <dm/mem.h>

#include <ctype.h>  /* tolower / isspace */
#include <limits.h> /* INT64_MAX */
#include <math.h>   /* isfinite / floor */
#include <stdarg.h> /* va_list */
#include <stdio.h>  /* vsnprintf / snprintf */
#include <string.h> /* memcpy / strlen / strcmp / memset */

/* ==========================================================================
 * 1. DM SLUB 标签初始化与分配封装（dm_once 线程安全，零可变全局 static）
 * ========================================================================== */

static dm_once_t s_stDvMemOnce = DM_ONCE_INIT;

static void dv__mem_init_once(void)
{
  dm_mem_tag_init();
  dm_mem_tag_name(DV_MEM_TAG_UTIL, "dv_util");
  dm_mem_tag_name(DV_MEM_TAG_JSON, "dv_json");
  dm_mem_tag_name(DV_MEM_TAG_GATE, "dv_gate");
  dm_mem_tag_name(DV_MEM_TAG_AROLL, "dv_aroll");
  dm_mem_tag_name(DV_MEM_TAG_BLACKLIST, "dv_blacklist");
  dm_mem_tag_name(DV_MEM_TAG_SUB, "dv_sub");
  dm_mem_tag_name(DV_MEM_TAG_HANDOFF, "dv_handoff");
  dm_mem_tag_name(DV_MEM_TAG_LEDGER, "dv_ledger");
  dm_mem_tag_name(DV_MEM_TAG_SPAWN, "dv_spawn");
  dm_mem_tag_name(DV_MEM_TAG_HTTP, "dv_http");
  return;
}

void dv_mem_init(void)
{
  dm_once(&s_stDvMemOnce, dv__mem_init_once);
  return;
}

void *dv_mem_alloc(dm_in size_t uSize, dm_in int iTag)
{
  size_t uReal = (0u == uSize) ? 1u : uSize;
  return dm_malloc_tag(uReal, iTag);
}

void *dv_mem_calloc(dm_in size_t uCount, dm_in size_t uSize, dm_in int iTag)
{
  size_t uRealC = (0u == uCount) ? 1u : uCount;
  size_t uRealS = (0u == uSize) ? 1u : uSize;
  return dm_calloc_tag(uRealC, uRealS, iTag);
}

void *dv_mem_realloc(dm_io void *pvPtr, dm_in size_t uSize, dm_in int iTag)
{
  size_t uReal = (0u == uSize) ? 1u : uSize;
  if (NULL == pvPtr)
  {
    return dm_malloc_tag(uReal, iTag);
  }
  return dm_realloc_tag(pvPtr, uReal);
}

void dv_mem_free(dm_io void *pvPtr)
{
  if (NULL != pvPtr)
  {
    dm_free_tag(pvPtr);
  }
  return;
}

char *dv_strndup(dm_in const char *pcStr, dm_in size_t uLen, dm_in int iTag)
{
  char *pcOut = (char *)dv_mem_alloc(uLen + 1u, iTag);

  if (NULL == pcOut)
  {
    return NULL;
  }
  if ((NULL != pcStr) && (uLen > 0u))
  {
    memcpy(pcOut, pcStr, uLen);
  }
  pcOut[uLen] = '\0';
  return pcOut;
}

char *dv_strdup(dm_in const char *pcStr, dm_in int iTag)
{
  if (NULL == pcStr)
  {
    return dv_strndup("", 0u, iTag);
  }
  return dv_strndup(pcStr, strlen(pcStr), iTag);
}

/* ==========================================================================
 * 2. 错误模型
 * ========================================================================== */

const char *dv_err_code_str(dm_in dv_err_code_et eCode)
{
  switch (eCode)
  {
  case DV_ERR_OK:
    return "ok";
  case DV_ERR_ARGS:
    return "args";
  case DV_ERR_AUTH:
    return "auth";
  case DV_ERR_FORBIDDEN:
    return "forbidden";
  case DV_ERR_NOT_FOUND:
    return "not_found";
  case DV_ERR_GATE_FAIL:
    return "gate_fail";
  case DV_ERR_IO:
    return "io";
  default:
    return "io";
  }
}

int dv_err_exit_code(dm_in dv_err_code_et eCode)
{
  if (DV_ERR_OK == eCode)
  {
    return 0;
  }
  if (DV_ERR_GATE_FAIL == eCode)
  {
    return 1;
  }
  return 2;
}

void dv_err_clear(dm_out dv_error_st *pstErr)
{
  if (NULL != pstErr)
  {
    memset(pstErr, 0, sizeof(*pstErr));
    (void)snprintf(pstErr->acCode, sizeof(pstErr->acCode), "ok");
  }
  return;
}

dv_err_code_et dv_err_set(dm_out dv_error_st *pstErr, dm_in dv_err_code_et eCode,
                          dm_in const char *pcFmt, ...)
{
  va_list stAp;

  if (NULL != pstErr)
  {
    memset(pstErr, 0, sizeof(*pstErr));
    pstErr->eCode = eCode;
    (void)snprintf(pstErr->acCode, sizeof(pstErr->acCode), "%s", dv_err_code_str(eCode));
    if (NULL != pcFmt)
    {
      va_start(stAp, pcFmt);
      (void)vsnprintf(pstErr->acMessage, sizeof(pstErr->acMessage), pcFmt, stAp);
      va_end(stAp);
    }
  }
  return eCode;
}

void dv_err_set_hint(dm_io dv_error_st *pstErr, dm_in const char *pcHint)
{
  if ((NULL != pstErr) && (NULL != pcHint))
  {
    (void)snprintf(pstErr->acHint, sizeof(pstErr->acHint), "%s", pcHint);
  }
  return;
}

/* ==========================================================================
 * 3. dv_sb_st 变长字符串缓冲区与 dv_sv_st 动态字符串数组
 * ========================================================================== */

void dv_sb_init(dm_out dv_sb_st *pstSb)
{
  if (NULL != pstSb)
  {
    pstSb->pcData = NULL;
    pstSb->uLen = 0u;
    pstSb->uCap = 0u;
  }
  return;
}

void dv_sb_free(dm_io dv_sb_st *pstSb)
{
  if (NULL != pstSb)
  {
    dv_mem_free(pstSb->pcData);
    pstSb->pcData = NULL;
    pstSb->uLen = 0u;
    pstSb->uCap = 0u;
  }
  return;
}

void dv_sb_clear(dm_io dv_sb_st *pstSb)
{
  if (NULL != pstSb)
  {
    pstSb->uLen = 0u;
    if (NULL != pstSb->pcData)
    {
      pstSb->pcData[0] = '\0';
    }
  }
  return;
}

static dv_err_code_et dv__sb_reserve(dm_io dv_sb_st *pstSb, dm_in size_t uAdd)
{
  size_t uNeed = 0u;
  size_t uNewCap = 0u;
  char *pcNew = NULL;

  if (uAdd > ((size_t)-1 - pstSb->uLen - 1u))
  {
    return DV_ERR_IO;
  }
  uNeed = pstSb->uLen + uAdd + 1u;
  if (uNeed <= pstSb->uCap)
  {
    return DV_ERR_OK;
  }
  uNewCap = (0u == pstSb->uCap) ? 64u : pstSb->uCap;
  while (uNewCap < uNeed)
  {
    if (uNewCap > ((size_t)-1 / 2u))
    {
      uNewCap = uNeed;
      break;
    }
    uNewCap *= 2u;
  }
  pcNew = (char *)dv_mem_realloc(pstSb->pcData, uNewCap, DV_MEM_TAG_UTIL);
  if (NULL == pcNew)
  {
    return DV_ERR_IO;
  }
  pstSb->pcData = pcNew;
  pstSb->uCap = uNewCap;
  return DV_ERR_OK;
}

dv_err_code_et dv_sb_append_n(dm_io dv_sb_st *pstSb, dm_in const char *pcData, dm_in size_t uLen)
{
  dv_err_code_et eRc = DV_ERR_OK;

  if (NULL == pstSb)
  {
    return DV_ERR_ARGS;
  }
  eRc = dv__sb_reserve(pstSb, uLen);
  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL != pcData) && (uLen > 0u))
  {
    memcpy(pstSb->pcData + pstSb->uLen, pcData, uLen);
    pstSb->uLen += uLen;
  }
  pstSb->pcData[pstSb->uLen] = '\0';
  return DV_ERR_OK;
}

dv_err_code_et dv_sb_append(dm_io dv_sb_st *pstSb, dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return dv_sb_append_n(pstSb, "", 0u);
  }
  return dv_sb_append_n(pstSb, pcStr, strlen(pcStr));
}

dv_err_code_et dv_sb_append_ch(dm_io dv_sb_st *pstSb, dm_in char cCh)
{
  return dv_sb_append_n(pstSb, &cCh, 1u);
}

dv_err_code_et dv_sb_appendf(dm_io dv_sb_st *pstSb, dm_in const char *pcFmt, ...)
{
  char acStack[512];
  va_list stAp;
  va_list stAp2;
  int iNeed = 0;

  if ((NULL == pstSb) || (NULL == pcFmt))
  {
    return DV_ERR_ARGS;
  }
  va_start(stAp, pcFmt);
  va_copy(stAp2, stAp);
  iNeed = vsnprintf(acStack, sizeof(acStack), pcFmt, stAp);
  va_end(stAp);
  if (iNeed < 0)
  {
    va_end(stAp2);
    return DV_ERR_IO;
  }
  if ((size_t)iNeed < sizeof(acStack))
  {
    va_end(stAp2);
    return dv_sb_append_n(pstSb, acStack, (size_t)iNeed);
  }
  {
    char *pcDyn = (char *)dv_mem_alloc((size_t)iNeed + 1u, DV_MEM_TAG_UTIL);
    dv_err_code_et eRc = DV_ERR_IO;
    if (NULL != pcDyn)
    {
      (void)vsnprintf(pcDyn, (size_t)iNeed + 1u, pcFmt, stAp2);
      eRc = dv_sb_append_n(pstSb, pcDyn, (size_t)iNeed);
      dv_mem_free(pcDyn);
    }
    va_end(stAp2);
    return eRc;
  }
}

void dv_sv_init(dm_out dv_sv_st *pstSv)
{
  if (NULL != pstSv)
  {
    pstSv->ppcItems = NULL;
    pstSv->uLen = 0u;
    pstSv->uCap = 0u;
  }
  return;
}

void dv_sv_free(dm_io dv_sv_st *pstSv)
{
  size_t uIdx = 0u;

  if (NULL == pstSv)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    dv_mem_free(pstSv->ppcItems[uIdx]);
  }
  dv_mem_free(pstSv->ppcItems);
  pstSv->ppcItems = NULL;
  pstSv->uLen = 0u;
  pstSv->uCap = 0u;
  return;
}

dv_err_code_et dv_sv_push_n(dm_io dv_sv_st *pstSv, dm_in const char *pcStr, dm_in size_t uLen)
{
  char *pcCopy = NULL;

  if (NULL == pstSv)
  {
    return DV_ERR_ARGS;
  }
  if (pstSv->uLen == pstSv->uCap)
  {
    size_t uNewCap = (0u == pstSv->uCap) ? 8u : (pstSv->uCap * 2u);
    char **ppcNew =
        (char **)dv_mem_realloc(pstSv->ppcItems, uNewCap * sizeof(char *), DV_MEM_TAG_UTIL);
    if (NULL == ppcNew)
    {
      return DV_ERR_IO;
    }
    pstSv->ppcItems = ppcNew;
    pstSv->uCap = uNewCap;
  }
  pcCopy = dv_strndup((NULL != pcStr) ? pcStr : "", uLen, DV_MEM_TAG_UTIL);
  if (NULL == pcCopy)
  {
    return DV_ERR_IO;
  }
  pstSv->ppcItems[pstSv->uLen++] = pcCopy;
  return DV_ERR_OK;
}

dv_err_code_et dv_sv_push(dm_io dv_sv_st *pstSv, dm_in const char *pcStr)
{
  return dv_sv_push_n(pstSv, (NULL != pcStr) ? pcStr : "", (NULL != pcStr) ? strlen(pcStr) : 0u);
}

bool_t dv_sv_contains(dm_in const dv_sv_st *pstSv, dm_in const char *pcStr)
{
  size_t uIdx = 0u;

  if ((NULL == pstSv) || (NULL == pcStr))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    if (0 == strcmp(pstSv->ppcItems[uIdx], pcStr))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

int dv_strcasecmp(dm_in const char *pcA, dm_in const char *pcB)
{
  const unsigned char *puA = (const unsigned char *)((NULL != pcA) ? pcA : "");
  const unsigned char *puB = (const unsigned char *)((NULL != pcB) ? pcB : "");

  while (('\0' != *puA) && ('\0' != *puB))
  {
    int iDiff = tolower(*puA) - tolower(*puB);
    if (0 != iDiff)
    {
      return iDiff;
    }
    puA++;
    puB++;
  }
  return tolower(*puA) - tolower(*puB);
}

bool_t dv_str_ends_with_ci(dm_in const char *pcStr, dm_in const char *pcSuffix)
{
  size_t uLenS = 0u;
  size_t uLenX = 0u;

  if ((NULL == pcStr) || (NULL == pcSuffix))
  {
    return DM_FALSE;
  }
  uLenS = strlen(pcStr);
  uLenX = strlen(pcSuffix);
  if (uLenX > uLenS)
  {
    return DM_FALSE;
  }
  return (0 == dv_strcasecmp(pcStr + (uLenS - uLenX), pcSuffix)) ? DM_TRUE : DM_FALSE;
}

void dv_format_tc(dm_in double dSec, dm_out char acOut[24])
{
  uint64 u64Ms = 0u;
  uint64 u64H = 0u;
  unsigned int uM = 0u;
  unsigned int uS = 0u;
  unsigned int uRem = 0u;

  if ((0 == isfinite(dSec)) || (dSec < 0.0))
  {
    dSec = 0.0;
  }
  else if (dSec > 359999999.999)
  {
    dSec = 359999999.999;
  }
  u64Ms = (uint64)floor(dSec * 1000.0 + 0.5);
  if (u64Ms > 359999999999ULL)
  {
    u64Ms = 359999999999ULL;
  }
  u64H = u64Ms / 3600000ULL;
  u64Ms %= 3600000ULL;
  uM = (unsigned int)(u64Ms / 60000ULL);
  u64Ms %= 60000ULL;
  uS = (unsigned int)(u64Ms / 1000ULL);
  uRem = (unsigned int)(u64Ms % 1000ULL);
  (void)snprintf(acOut, 24u, "%02llu:%02u:%02u.%03u", (unsigned long long)u64H, uM, uS, uRem);
  return;
}

/* ==========================================================================
 * 4. UTF-8 码点工具与去标点归一化（严格保留全角数字与字母，对齐 W5D-05）
 * ========================================================================== */

size_t dv_utf8_decode(dm_in const char *pcStr, dm_in size_t uLen, dm_out uint32 *pu32Cp)
{
  const unsigned char *puS = (const unsigned char *)pcStr;

  if ((NULL == pcStr) || (0u == uLen))
  {
    *pu32Cp = 0u;
    return 0u;
  }
  if (puS[0] < 0x80u)
  {
    *pu32Cp = (uint32)puS[0];
    return 1u;
  }
  if (((puS[0] & 0xE0u) == 0xC0u) && (uLen >= 2u) && ((puS[1] & 0xC0u) == 0x80u))
  {
    *pu32Cp = (((uint32)(puS[0] & 0x1Fu)) << 6) | (uint32)(puS[1] & 0x3Fu);
    return 2u;
  }
  if (((puS[0] & 0xF0u) == 0xE0u) && (uLen >= 3u) && ((puS[1] & 0xC0u) == 0x80u) &&
      ((puS[2] & 0xC0u) == 0x80u))
  {
    *pu32Cp = (((uint32)(puS[0] & 0x0Fu)) << 12) | (((uint32)(puS[1] & 0x3Fu)) << 6) |
              (uint32)(puS[2] & 0x3Fu);
    return 3u;
  }
  if (((puS[0] & 0xF8u) == 0xF0u) && (uLen >= 4u) && ((puS[1] & 0xC0u) == 0x80u) &&
      ((puS[2] & 0xC0u) == 0x80u) && ((puS[3] & 0xC0u) == 0x80u))
  {
    *pu32Cp = (((uint32)(puS[0] & 0x07u)) << 18) | (((uint32)(puS[1] & 0x3Fu)) << 12) |
              (((uint32)(puS[2] & 0x3Fu)) << 6) | (uint32)(puS[3] & 0x3Fu);
    return 4u;
  }
  *pu32Cp = 0xFFFDu;
  return 1u;
}

size_t dv_utf8_encode(dm_in uint32 u32Cp, dm_out char acOut[4])
{
  if (u32Cp < 0x80u)
  {
    acOut[0] = (char)u32Cp;
    return 1u;
  }
  if (u32Cp < 0x800u)
  {
    acOut[0] = (char)(0xC0u | (u32Cp >> 6));
    acOut[1] = (char)(0x80u | (u32Cp & 0x3Fu));
    return 2u;
  }
  if (u32Cp < 0x10000u)
  {
    acOut[0] = (char)(0xE0u | (u32Cp >> 12));
    acOut[1] = (char)(0x80u | ((u32Cp >> 6) & 0x3Fu));
    acOut[2] = (char)(0x80u | (u32Cp & 0x3Fu));
    return 3u;
  }
  acOut[0] = (char)(0xF0u | ((u32Cp >> 18) & 0x07u));
  acOut[1] = (char)(0x80u | ((u32Cp >> 12) & 0x3Fu));
  acOut[2] = (char)(0x80u | ((u32Cp >> 6) & 0x3Fu));
  acOut[3] = (char)(0x80u | (u32Cp & 0x3Fu));
  return 4u;
}

size_t dv_utf8_char_count(dm_in const char *pcStr)
{
  size_t uLen = 0u;
  size_t uPos = 0u;
  size_t uCnt = 0u;

  if (NULL == pcStr)
  {
    return 0u;
  }
  uLen = strlen(pcStr);
  while (uPos < uLen)
  {
    uint32 u32Cp = 0u;
    size_t uStep = dv_utf8_decode(pcStr + uPos, uLen - uPos, &u32Cp);
    if (0u == uStep)
    {
      break;
    }
    uPos += uStep;
    uCnt++;
  }
  return uCnt;
}

size_t dv_utf8_trimmed_char_count(dm_in const char *pcStr)
{
  size_t uLen = 0u;
  size_t uPos = 0u;
  size_t uTotal = 0u;
  size_t uLastNonWs = 0u;
  bool_t bSeenNonWs = DM_FALSE;

  if (NULL == pcStr)
  {
    return 0u;
  }
  uLen = strlen(pcStr);
  while (uPos < uLen)
  {
    uint32 u32Cp = 0u;
    size_t uStep = dv_utf8_decode(pcStr + uPos, uLen - uPos, &u32Cp);
    bool_t bIsWs = DM_FALSE;

    if (0u == uStep)
    {
      break;
    }
    bIsWs = ((u32Cp <= 0x20u) || (0x3000u == u32Cp) || (0x00A0u == u32Cp) || (0xFEFFu == u32Cp))
                ? DM_TRUE
                : DM_FALSE;
    uPos += uStep;
    if ((DM_FALSE == bSeenNonWs) && (DM_TRUE == bIsWs))
    {
      continue;
    }
    bSeenNonWs = DM_TRUE;
    uTotal++;
    if (DM_FALSE == bIsWs)
    {
      uLastNonWs = uTotal;
    }
  }
  return uLastNonWs;
}

void dv_cp_vec_init(dm_out dv_cp_vec_st *pstVec)
{
  if (NULL != pstVec)
  {
    pstVec->pu32Cps = NULL;
    pstVec->puOrigOff = NULL;
    pstVec->uLen = 0u;
    pstVec->uCap = 0u;
  }
  return;
}

void dv_cp_vec_free(dm_io dv_cp_vec_st *pstVec)
{
  if (NULL != pstVec)
  {
    dv_mem_free(pstVec->pu32Cps);
    dv_mem_free(pstVec->puOrigOff);
    pstVec->pu32Cps = NULL;
    pstVec->puOrigOff = NULL;
    pstVec->uLen = 0u;
    pstVec->uCap = 0u;
  }
  return;
}

static bool_t dv__is_stripped_punct(dm_in uint32 u32Cp)
{
  if ((u32Cp <= 0x2Fu) || ((u32Cp >= 0x3Au) && (u32Cp <= 0x40u)) ||
      ((u32Cp >= 0x5Bu) && (u32Cp <= 0x60u)) || ((u32Cp >= 0x7Bu) && (u32Cp <= 0x7Fu)))
  {
    return DM_TRUE;
  }
  if (((u32Cp >= 0x2000u) && (u32Cp <= 0x206Fu)) || ((u32Cp >= 0x3000u) && (u32Cp <= 0x303Fu)) ||
      (0xFEFFu == u32Cp))
  {
    return DM_TRUE;
  }
  if (((u32Cp >= 0xFF01u) && (u32Cp <= 0xFF0Fu)) || ((u32Cp >= 0xFF1Au) && (u32Cp <= 0xFF20u)) ||
      ((u32Cp >= 0xFF3Bu) && (u32Cp <= 0xFF40u)) || ((u32Cp >= 0xFF5Bu) && (u32Cp <= 0xFF65u)))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static uint32 dv__norm_cp(dm_in uint32 u32Cp)
{
  if ((u32Cp >= (uint32)'A') && (u32Cp <= (uint32)'Z'))
  {
    return u32Cp + 32u;
  }
  if ((u32Cp >= 0xFF10u) && (u32Cp <= 0xFF19u))
  {
    return (uint32)'0' + (u32Cp - 0xFF10u);
  }
  if ((u32Cp >= 0xFF21u) && (u32Cp <= 0xFF3Au))
  {
    return (uint32)'a' + (u32Cp - 0xFF21u);
  }
  if ((u32Cp >= 0xFF41u) && (u32Cp <= 0xFF5Au))
  {
    return (uint32)'a' + (u32Cp - 0xFF41u);
  }
  return u32Cp;
}

static dv_err_code_et dv__cp_vec_push(dm_io dv_cp_vec_st *pstOut, dm_in uint32 u32Cp,
                                      dm_in size_t uOff)
{
  if (pstOut->uLen == pstOut->uCap)
  {
    size_t uNewCap = (0u == pstOut->uCap) ? 128u : (pstOut->uCap * 2u);
    uint32 *puNewC =
        (uint32 *)dv_mem_realloc(pstOut->pu32Cps, uNewCap * sizeof(uint32), DV_MEM_TAG_SUB);
    size_t *puNewO =
        (size_t *)dv_mem_realloc(pstOut->puOrigOff, uNewCap * sizeof(size_t), DV_MEM_TAG_SUB);
    if ((NULL == puNewC) || (NULL == puNewO))
    {
      if (NULL != puNewC)
      {
        pstOut->pu32Cps = puNewC;
      }
      if (NULL != puNewO)
      {
        pstOut->puOrigOff = puNewO;
      }
      dv_cp_vec_free(pstOut);
      return DV_ERR_IO;
    }
    pstOut->pu32Cps = puNewC;
    pstOut->puOrigOff = puNewO;
    pstOut->uCap = uNewCap;
  }
  pstOut->pu32Cps[pstOut->uLen] = u32Cp;
  pstOut->puOrigOff[pstOut->uLen] = uOff;
  pstOut->uLen++;
  return DV_ERR_OK;
}

dv_err_code_et dv_utf8_strip_punct(dm_in const char *pcStr, dm_in size_t uLen,
                                   dm_out dv_cp_vec_st *pstOut)
{
  size_t uPos = 0u;

  dv_cp_vec_init(pstOut);
  if ((NULL == pcStr) || (0u == uLen))
  {
    return DV_ERR_OK;
  }
  while (uPos < uLen)
  {
    uint32 u32Cp = 0u;
    size_t uStep = dv_utf8_decode(pcStr + uPos, uLen - uPos, &u32Cp);
    if (0u == uStep)
    {
      break;
    }
    if (DM_FALSE == dv__is_stripped_punct(u32Cp))
    {
      dv_err_code_et eRc = dv__cp_vec_push(pstOut, dv__norm_cp(u32Cp), uPos);
      if (DV_ERR_OK != eRc)
      {
        return eRc;
      }
    }
    uPos += uStep;
  }
  return DV_ERR_OK;
}

dv_err_code_et dv_cp_vec_to_utf8(dm_in const dv_cp_vec_st *pstVec, dm_in size_t uStart,
                                 dm_in size_t uCount, dm_out dv_sb_st *pstOut)
{
  size_t uEnd = 0u;
  size_t uIdx = 0u;

  dv_sb_clear(pstOut);
  if ((NULL == pstVec) || (uStart >= pstVec->uLen))
  {
    return DV_ERR_OK;
  }
  uEnd = ((uStart + uCount) < pstVec->uLen) ? (uStart + uCount) : pstVec->uLen;
  for (uIdx = uStart; uIdx < uEnd; uIdx++)
  {
    char acBuf[4];
    size_t uN = dv_utf8_encode(pstVec->pu32Cps[uIdx], acBuf);
    dv_err_code_et eRc = dv_sb_append_n(pstOut, acBuf, uN);
    if (DV_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  return DV_ERR_OK;
}

/* ==========================================================================
 * 5. 严格微单位金额词法解析与防溢出整数运算（闭环 W5D-04）
 * ========================================================================== */

bool_t dv_parse_micro_amount(dm_in const char *pcRaw, dm_out int64 *pi64MicroOut)
{
  const char *pcP = pcRaw;
  int64 i64Int = 0;
  int64 i64Frac = 0;
  size_t uIntDigits = 0u;
  size_t uFracDigits = 0u;

  if ((NULL == pcP) || ('\0' == *pcP) || (NULL == pi64MicroOut))
  {
    return DM_FALSE;
  }
  while (('\0' != *pcP) && (*pcP >= '0') && (*pcP <= '9'))
  {
    if (i64Int > 10000000000LL)
    {
      return DM_FALSE;
    }
    i64Int = i64Int * 10LL + (int64)(*pcP - '0');
    uIntDigits++;
    pcP++;
  }
  if (0u == uIntDigits)
  {
    return DM_FALSE;
  }
  if ('.' == *pcP)
  {
    int64 i64Scale = 100000LL;
    pcP++;
    while (('\0' != *pcP) && (*pcP >= '0') && (*pcP <= '9'))
    {
      if (uFracDigits >= 6u)
      {
        return DM_FALSE;
      }
      i64Frac += (int64)(*pcP - '0') * i64Scale;
      i64Scale /= 10LL;
      uFracDigits++;
      pcP++;
    }
    if (0u == uFracDigits)
    {
      return DM_FALSE;
    }
  }
  if ('\0' != *pcP)
  {
    return DM_FALSE;
  }
  if ((i64Int > 10000000000LL) || ((10000000000LL == i64Int) && (i64Frac > 0)))
  {
    return DM_FALSE;
  }
  *pi64MicroOut = i64Int * DV_MICRO_SCALE + i64Frac;
  return DM_TRUE;
}

bool_t dv_checked_add_i64(dm_in int64 i64A, dm_in int64 i64B, dm_out int64 *pi64Out)
{
  if ((i64A < 0) || (i64B < 0) || (i64A > (INT64_MAX - i64B)))
  {
    return DM_FALSE;
  }
  *pi64Out = i64A + i64B;
  return DM_TRUE;
}

bool_t dv_overrun_gt_130pct(dm_in int64 i64Actual, dm_in int64 i64Quote)
{
  int64 i64Q10 = 0;
  int64 i64R10 = 0;
  int64 i64Limit = 0;

  if (0 == i64Quote)
  {
    return (i64Actual > 0) ? DM_TRUE : DM_FALSE;
  }
  if (i64Actual <= i64Quote)
  {
    return DM_FALSE;
  }
  i64Q10 = i64Quote / 10LL;
  i64R10 = i64Quote % 10LL;
  if (i64Q10 > (INT64_MAX / 13LL))
  {
    return DM_FALSE;
  }
  i64Limit = i64Q10 * 13LL + (i64R10 * 13LL) / 10LL;
  return (i64Actual > i64Limit) ? DM_TRUE : DM_FALSE;
}

void dv_format_micro(dm_in int64 i64Micro, dm_out char acBuf[40])
{
  int64 i64Int = i64Micro / DV_MICRO_SCALE;
  int64 i64Frac = i64Micro % DV_MICRO_SCALE;
  size_t uLen = 0u;

  if (0 == i64Frac)
  {
    (void)snprintf(acBuf, 40u, "%lld", (long long)i64Int);
    return;
  }
  (void)snprintf(acBuf, 40u, "%lld.%06lld", (long long)i64Int, (long long)i64Frac);
  uLen = strlen(acBuf);
  while ((uLen > 0u) && ('0' == acBuf[uLen - 1u]))
  {
    acBuf[--uLen] = '\0';
  }
  return;
}
