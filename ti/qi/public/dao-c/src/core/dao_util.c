/**
 ******************************************************************************
 * @file    dao_util.c
 * @author  dao
 * @version 0.2.0
 * @brief   DM SLUB 标签容器（sb/sv/kv）、错误辅助、字符串与 UTF-8 工具实现。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/mem.h>

#include <ctype.h>  /* tolower */
#include <stdarg.h> /* va_list */
#include <stdio.h>  /* vsnprintf */
#include <stdlib.h> /* qsort */
#include <string.h> /* memcpy / strlen / strcmp */

/* ==========================================================================
 * DM SLUB 标签初始化与分配封装（全配对 dm_free_tag，零裸 malloc/free）
 * ========================================================================== */

void dao_mem_init(void)
{
  static bool_t s_bInited = DM_FALSE;

  if (DM_TRUE == s_bInited)
  {
    return;
  }
  dm_mem_tag_init();
  dm_mem_tag_name(DAO_MEM_TAG_UTIL, "dao_util");
  dm_mem_tag_name(DAO_MEM_TAG_JSON, "dao_json");
  dm_mem_tag_name(DAO_MEM_TAG_TOML, "dao_toml");
  dm_mem_tag_name(DAO_MEM_TAG_CARD, "dao_card");
  dm_mem_tag_name(DAO_MEM_TAG_STATE, "dao_state");
  dm_mem_tag_name(DAO_MEM_TAG_SEARCH, "dao_search");
  dm_mem_tag_name(DAO_MEM_TAG_SERVICE, "dao_service");
  dm_mem_tag_name(DAO_MEM_TAG_HTTP, "dao_http");
  s_bInited = DM_TRUE;
  return;
}

void *dao_mem_alloc(dm_in size_t uSize, dm_in int iTag)
{
  size_t uReal = (0u == uSize) ? 1u : uSize;
  return dm_malloc_tag(uReal, iTag);
}

void *dao_mem_calloc(dm_in size_t uCount, dm_in size_t uSize, dm_in int iTag)
{
  size_t uRealCount = (0u == uCount) ? 1u : uCount;
  size_t uRealSize = (0u == uSize) ? 1u : uSize;
  return dm_calloc_tag(uRealCount, uRealSize, iTag);
}

void *dao_mem_realloc(dm_io void *pvPtr, dm_in size_t uSize, dm_in int iTag)
{
  size_t uReal = (0u == uSize) ? 1u : uSize;
  if (NULL == pvPtr)
  {
    return dm_malloc_tag(uReal, iTag);
  }
  return dm_realloc_tag(pvPtr, uReal);
}

void dao_mem_free(dm_io void *pvPtr)
{
  if (NULL != pvPtr)
  {
    dm_free_tag(pvPtr);
  }
  return;
}

/* ==========================================================================
 * 错误码与错误对象辅助
 * ========================================================================== */

static const char *dao__err_code_name(dm_in dao_err_code_et eCode)
{
  switch (eCode)
  {
  case DAO_ERR_OK:
    return "ok";
  case DAO_ERR_ARGS:
    return "args";
  case DAO_ERR_PERMISSION:
    return "permission";
  case DAO_ERR_GATE:
    return "gate";
  case DAO_ERR_NOT_FOUND:
    return "not_found";
  case DAO_ERR_CONFLICT:
    return "conflict";
  case DAO_ERR_IO:
    return "io";
  default:
    return "io";
  }
}

void dao_err_clear(dm_out dao_error_st *pstErr)
{
  if (NULL == pstErr)
  {
    return;
  }
  memset(pstErr, 0, sizeof(*pstErr));
  pstErr->eCode = DAO_ERR_OK;
  return;
}

dao_err_code_et dao_err_set(dm_out dao_error_st *pstErr, dm_in dao_err_code_et eCode,
                            dm_in const char *pcFmt, ...)
{
  if (NULL != pstErr)
  {
    va_list stAp;
    const char *pcName = dao__err_code_name(eCode);

    pstErr->eCode = eCode;
    (void)snprintf(pstErr->acCode, sizeof(pstErr->acCode), "%s", pcName);
    pstErr->acHint[0] = '\0';
    va_start(stAp, pcFmt);
    (void)vsnprintf(pstErr->acMessage, sizeof(pstErr->acMessage), pcFmt, stAp);
    va_end(stAp);
  }
  return eCode;
}

void dao_err_set_hint(dm_io dao_error_st *pstErr, dm_in const char *pcHint)
{
  if ((NULL == pstErr) || (NULL == pcHint))
  {
    return;
  }
  (void)snprintf(pstErr->acHint, sizeof(pstErr->acHint), "%s", pcHint);
  return;
}

int dao_err_exit_code(dm_in dao_err_code_et eCode)
{
  if (DAO_ERR_OK == eCode)
  {
    return 0;
  }
  if (DAO_ERR_IO == eCode)
  {
    return 2;
  }
  return 1;
}

/* ==========================================================================
 * 字符串复制与大小写无关比较
 * ========================================================================== */

char *dao_strndup_tag(dm_in const char *pcStr, dm_in size_t uLen, dm_in int iTag)
{
  char *pcBuf = NULL;

  pcBuf = (char *)dao_mem_alloc(uLen + 1u, iTag);
  if (NULL == pcBuf)
  {
    return NULL;
  }
  if ((uLen > 0u) && (NULL != pcStr))
  {
    memcpy(pcBuf, pcStr, uLen);
  }
  pcBuf[uLen] = '\0';
  return pcBuf;
}

char *dao_strdup_tag(dm_in const char *pcStr, dm_in int iTag)
{
  if (NULL == pcStr)
  {
    return dao_strndup_tag("", 0u, iTag);
  }
  return dao_strndup_tag(pcStr, strlen(pcStr), iTag);
}

char *dao_strndup(dm_in const char *pcStr, dm_in size_t uLen)
{
  return dao_strndup_tag(pcStr, uLen, DAO_MEM_TAG_UTIL);
}

char *dao_strdup(dm_in const char *pcStr)
{
  return dao_strdup_tag(pcStr, DAO_MEM_TAG_UTIL);
}

int dao_strcasecmp(dm_in const char *pcA, dm_in const char *pcB)
{
  const unsigned char *pu8A = (const unsigned char *)pcA;
  const unsigned char *pu8B = (const unsigned char *)pcB;

  if ((NULL == pu8A) && (NULL == pu8B))
  {
    return 0;
  }
  if (NULL == pu8A)
  {
    return -1;
  }
  if (NULL == pu8B)
  {
    return 1;
  }
  while (('\0' != *pu8A) && ('\0' != *pu8B))
  {
    int iCa = tolower((int)(*pu8A));
    int iCb = tolower((int)(*pu8B));
    if (iCa != iCb)
    {
      return iCa - iCb;
    }
    pu8A++;
    pu8B++;
  }
  return tolower((int)(*pu8A)) - tolower((int)(*pu8B));
}

int dao_strncasecmp(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uLen)
{
  const unsigned char *pu8A = (const unsigned char *)pcA;
  const unsigned char *pu8B = (const unsigned char *)pcB;
  size_t uIdx = 0u;

  if ((NULL == pu8A) || (NULL == pu8B))
  {
    return (pu8A == pu8B) ? 0 : ((NULL == pu8A) ? -1 : 1);
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    int iCa = tolower((int)pu8A[uIdx]);
    int iCb = tolower((int)pu8B[uIdx]);
    if ((iCa != iCb) || (0 == iCa))
    {
      return iCa - iCb;
    }
  }
  return 0;
}

/* ==========================================================================
 * 字符串缓冲 dao_sb_st
 * ========================================================================== */

void dao_sb_init(dm_out dao_sb_st *pstSb)
{
  if (NULL == pstSb)
  {
    return;
  }
  pstSb->pcData = NULL;
  pstSb->uLen = 0u;
  pstSb->uCap = 0u;
  return;
}

void dao_sb_free(dm_io dao_sb_st *pstSb)
{
  if (NULL == pstSb)
  {
    return;
  }
  dao_mem_free(pstSb->pcData);
  pstSb->pcData = NULL;
  pstSb->uLen = 0u;
  pstSb->uCap = 0u;
  return;
}

void dao_sb_clear(dm_io dao_sb_st *pstSb)
{
  if (NULL == pstSb)
  {
    return;
  }
  pstSb->uLen = 0u;
  if (NULL != pstSb->pcData)
  {
    pstSb->pcData[0] = '\0';
  }
  return;
}

dao_err_code_et dao_sb_reserve(dm_io dao_sb_st *pstSb, dm_in size_t uExtra)
{
  size_t uNeed = 0u;
  size_t uNewCap = 0u;
  char *pcBuf = NULL;

  if (NULL == pstSb)
  {
    return DAO_ERR_ARGS;
  }
  if (uExtra > (SIZE_MAX - pstSb->uLen - 1u))
  {
    return DAO_ERR_IO;
  }
  uNeed = pstSb->uLen + uExtra + 1u;
  if (uNeed <= pstSb->uCap)
  {
    return DAO_ERR_OK;
  }
  uNewCap = (0u != pstSb->uCap) ? pstSb->uCap : 64u;
  while (uNewCap < uNeed)
  {
    if (uNewCap > (SIZE_MAX / 2u))
    {
      return DAO_ERR_IO;
    }
    uNewCap *= 2u;
  }
  pcBuf = (char *)dao_mem_realloc(pstSb->pcData, uNewCap, DAO_MEM_TAG_UTIL);
  if (NULL == pcBuf)
  {
    return DAO_ERR_IO;
  }
  pstSb->pcData = pcBuf;
  pstSb->uCap = uNewCap;
  if (0u == pstSb->uLen)
  {
    pstSb->pcData[0] = '\0';
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_sb_append_n(dm_io dao_sb_st *pstSb, dm_in const char *pcStr, dm_in size_t uLen)
{
  dao_err_code_et eRc = dao_sb_reserve(pstSb, uLen);

  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((uLen > 0u) && (NULL != pcStr))
  {
    memcpy(pstSb->pcData + pstSb->uLen, pcStr, uLen);
  }
  pstSb->uLen += uLen;
  pstSb->pcData[pstSb->uLen] = '\0';
  return DAO_ERR_OK;
}

dao_err_code_et dao_sb_append(dm_io dao_sb_st *pstSb, dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return DAO_ERR_OK;
  }
  return dao_sb_append_n(pstSb, pcStr, strlen(pcStr));
}

dao_err_code_et dao_sb_append_ch(dm_io dao_sb_st *pstSb, dm_in char cCh)
{
  return dao_sb_append_n(pstSb, &cCh, 1u);
}

dao_err_code_et dao_sb_appendf(dm_io dao_sb_st *pstSb, dm_in const char *pcFmt, ...)
{
  va_list stAp;
  va_list stAp2;
  int iNeed = 0;
  dao_err_code_et eRc = DAO_ERR_OK;

  va_start(stAp, pcFmt);
  va_copy(stAp2, stAp);
  iNeed = vsnprintf(NULL, 0u, pcFmt, stAp);
  va_end(stAp);
  if (iNeed < 0)
  {
    va_end(stAp2);
    return DAO_ERR_ARGS;
  }
  eRc = dao_sb_reserve(pstSb, (size_t)iNeed);
  if (DAO_ERR_OK != eRc)
  {
    va_end(stAp2);
    return eRc;
  }
  (void)vsnprintf(pstSb->pcData + pstSb->uLen, (size_t)iNeed + 1u, pcFmt, stAp2);
  va_end(stAp2);
  pstSb->uLen += (size_t)iNeed;
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 字符串数组 dao_sv_st
 * ========================================================================== */

void dao_sv_init(dm_out dao_sv_st *pstSv)
{
  if (NULL == pstSv)
  {
    return;
  }
  pstSv->ppcItems = NULL;
  pstSv->uLen = 0u;
  pstSv->uCap = 0u;
  return;
}

void dao_sv_free(dm_io dao_sv_st *pstSv)
{
  size_t uIdx = 0u;

  if (NULL == pstSv)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    dao_mem_free(pstSv->ppcItems[uIdx]);
  }
  dao_mem_free(pstSv->ppcItems);
  pstSv->ppcItems = NULL;
  pstSv->uLen = 0u;
  pstSv->uCap = 0u;
  return;
}

dao_err_code_et dao_sv_push_n(dm_io dao_sv_st *pstSv, dm_in const char *pcStr, dm_in size_t uLen)
{
  char *pcCopy = NULL;

  if (NULL == pstSv)
  {
    return DAO_ERR_ARGS;
  }
  if (pstSv->uLen == pstSv->uCap)
  {
    size_t uNewCap = 0u;
    char **ppcNew = NULL;
    if (pstSv->uCap > (SIZE_MAX / 2u / sizeof(char *)))
    {
      return DAO_ERR_IO;
    }
    uNewCap = (0u != pstSv->uCap) ? (pstSv->uCap * 2u) : 8u;
    ppcNew = (char **)dao_mem_realloc(pstSv->ppcItems, uNewCap * sizeof(char *), DAO_MEM_TAG_UTIL);
    if (NULL == ppcNew)
    {
      return DAO_ERR_IO;
    }
    pstSv->ppcItems = ppcNew;
    pstSv->uCap = uNewCap;
  }
  pcCopy = dao_strndup(pcStr, uLen);
  if (NULL == pcCopy)
  {
    return DAO_ERR_IO;
  }
  pstSv->ppcItems[pstSv->uLen++] = pcCopy;
  return DAO_ERR_OK;
}

dao_err_code_et dao_sv_push(dm_io dao_sv_st *pstSv, dm_in const char *pcStr)
{
  return dao_sv_push_n(pstSv, (NULL != pcStr) ? pcStr : "", (NULL != pcStr) ? strlen(pcStr) : 0u);
}

bool_t dao_sv_contains(dm_in const dao_sv_st *pstSv, dm_in const char *pcStr)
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

static int dao__cmp_str_ptr(dm_in const void *pvA, dm_in const void *pvB)
{
  const char *pcA = *(const char *const *)pvA;
  const char *pcB = *(const char *const *)pvB;
  return strcmp(pcA, pcB);
}

void dao_sv_sort(dm_io dao_sv_st *pstSv)
{
  if ((NULL != pstSv) && (pstSv->uLen > 1u))
  {
    qsort(pstSv->ppcItems, pstSv->uLen, sizeof(char *), dao__cmp_str_ptr);
  }
  return;
}

/* ==========================================================================
 * 键值对列表 dao_kvlist_st
 * ========================================================================== */

void dao_kv_init(dm_out dao_kvlist_st *pstKv)
{
  if (NULL == pstKv)
  {
    return;
  }
  pstKv->pstItems = NULL;
  pstKv->uLen = 0u;
  pstKv->uCap = 0u;
  return;
}

void dao_kv_free(dm_io dao_kvlist_st *pstKv)
{
  size_t uIdx = 0u;

  if (NULL == pstKv)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstKv->uLen; uIdx++)
  {
    dao_mem_free(pstKv->pstItems[uIdx].pcKey);
    dao_mem_free(pstKv->pstItems[uIdx].pcVal);
  }
  dao_mem_free(pstKv->pstItems);
  pstKv->pstItems = NULL;
  pstKv->uLen = 0u;
  pstKv->uCap = 0u;
  return;
}

const char *dao_kv_get(dm_in const dao_kvlist_st *pstKv, dm_in const char *pcKey)
{
  size_t uIdx = 0u;

  if ((NULL == pstKv) || (NULL == pcKey))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstKv->uLen; uIdx++)
  {
    if (0 == strcmp(pstKv->pstItems[uIdx].pcKey, pcKey))
    {
      return pstKv->pstItems[uIdx].pcVal;
    }
  }
  return NULL;
}

dao_err_code_et dao_kv_set(dm_io dao_kvlist_st *pstKv, dm_in const char *pcKey,
                           dm_in const char *pcVal)
{
  size_t uIdx = 0u;
  char *pcNewKey = NULL;
  char *pcNewVal = NULL;

  if ((NULL == pstKv) || (NULL == pcKey))
  {
    return DAO_ERR_ARGS;
  }
  for (uIdx = 0u; uIdx < pstKv->uLen; uIdx++)
  {
    if (0 == strcmp(pstKv->pstItems[uIdx].pcKey, pcKey))
    {
      pcNewVal = dao_strdup((NULL != pcVal) ? pcVal : "");
      if (NULL == pcNewVal)
      {
        return DAO_ERR_IO;
      }
      dao_mem_free(pstKv->pstItems[uIdx].pcVal);
      pstKv->pstItems[uIdx].pcVal = pcNewVal;
      return DAO_ERR_OK;
    }
  }
  if (pstKv->uLen == pstKv->uCap)
  {
    size_t uNewCap = 0u;
    dao_kv_st *pstNew = NULL;
    if (pstKv->uCap > (SIZE_MAX / 2u / sizeof(dao_kv_st)))
    {
      return DAO_ERR_IO;
    }
    uNewCap = (0u != pstKv->uCap) ? (pstKv->uCap * 2u) : 16u;
    pstNew = (dao_kv_st *)dao_mem_realloc(pstKv->pstItems, uNewCap * sizeof(dao_kv_st),
                                          DAO_MEM_TAG_UTIL);
    if (NULL == pstNew)
    {
      return DAO_ERR_IO;
    }
    pstKv->pstItems = pstNew;
    pstKv->uCap = uNewCap;
  }
  pcNewKey = dao_strdup(pcKey);
  pcNewVal = dao_strdup((NULL != pcVal) ? pcVal : "");
  if ((NULL == pcNewKey) || (NULL == pcNewVal))
  {
    dao_mem_free(pcNewKey);
    dao_mem_free(pcNewVal);
    return DAO_ERR_IO;
  }
  pstKv->pstItems[pstKv->uLen].pcKey = pcNewKey;
  pstKv->pstItems[pstKv->uLen].pcVal = pcNewVal;
  pstKv->uLen++;
  return DAO_ERR_OK;
}

static int dao__cmp_kv_key(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao_kv_st *pstA = (const dao_kv_st *)pvA;
  const dao_kv_st *pstB = (const dao_kv_st *)pvB;
  return strcmp(pstA->pcKey, pstB->pcKey);
}

void dao_kv_sort_by_key(dm_io dao_kvlist_st *pstKv)
{
  if ((NULL != pstKv) && (pstKv->uLen > 1u))
  {
    qsort(pstKv->pstItems, pstKv->uLen, sizeof(dao_kv_st), dao__cmp_kv_key);
  }
  return;
}

/* ==========================================================================
 * UTF-8 解码与合法性校验
 * ========================================================================== */

size_t dao_utf8_decode(dm_in const char *pcStr, dm_in size_t uLen, dm_out uint32 *pu32Cp)
{
  const unsigned char *pu8 = (const unsigned char *)pcStr;
  unsigned char u8C0 = 0u;
  uint32 u32Cp = 0u;

  if ((NULL == pcStr) || (0u == uLen))
  {
    return 0u;
  }
  u8C0 = pu8[0];
  if (u8C0 < 0x80u)
  {
    if (NULL != pu32Cp)
    {
      *pu32Cp = (uint32)u8C0;
    }
    return 1u;
  }
  if ((u8C0 & 0xE0u) == 0xC0u)
  {
    if ((uLen < 2u) || ((pu8[1] & 0xC0u) != 0x80u))
    {
      return 0u;
    }
    u32Cp = (((uint32)(u8C0 & 0x1Fu)) << 6u) | (uint32)(pu8[1] & 0x3Fu);
    if (u32Cp < 0x80u)
    {
      return 0u;
    }
    if (NULL != pu32Cp)
    {
      *pu32Cp = u32Cp;
    }
    return 2u;
  }
  if ((u8C0 & 0xF0u) == 0xE0u)
  {
    if ((uLen < 3u) || ((pu8[1] & 0xC0u) != 0x80u) || ((pu8[2] & 0xC0u) != 0x80u))
    {
      return 0u;
    }
    u32Cp = (((uint32)(u8C0 & 0x0Fu)) << 12u) | (((uint32)(pu8[1] & 0x3Fu)) << 6u) |
            (uint32)(pu8[2] & 0x3Fu);
    if ((u32Cp < 0x800u) || ((u32Cp >= 0xD800u) && (u32Cp <= 0xDFFFu)))
    {
      return 0u;
    }
    if (NULL != pu32Cp)
    {
      *pu32Cp = u32Cp;
    }
    return 3u;
  }
  if ((u8C0 & 0xF8u) == 0xF0u)
  {
    if ((uLen < 4u) || ((pu8[1] & 0xC0u) != 0x80u) || ((pu8[2] & 0xC0u) != 0x80u) ||
        ((pu8[3] & 0xC0u) != 0x80u))
    {
      return 0u;
    }
    u32Cp = (((uint32)(u8C0 & 0x07u)) << 18u) | (((uint32)(pu8[1] & 0x3Fu)) << 12u) |
            (((uint32)(pu8[2] & 0x3Fu)) << 6u) | (uint32)(pu8[3] & 0x3Fu);
    if ((u32Cp < 0x10000u) || (u32Cp > 0x10FFFFu))
    {
      return 0u;
    }
    if (NULL != pu32Cp)
    {
      *pu32Cp = u32Cp;
    }
    return 4u;
  }
  return 0u;
}

bool_t dao_utf8_valid(dm_in const char *pcData, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  while (uIdx < uLen)
  {
    size_t uAdv = dao_utf8_decode(pcData + uIdx, uLen - uIdx, NULL);
    if (0u == uAdv)
    {
      return DM_FALSE;
    }
    uIdx += uAdv;
  }
  return DM_TRUE;
}

void dao_utf8_trim_tail(dm_io char *pcBuf)
{
  size_t uLen = 0u;
  size_t uPos = 0u;
  unsigned char u8Lead = 0u;
  size_t uExp = 0u;

  if ((NULL == pcBuf) || ('\0' == pcBuf[0]))
  {
    return;
  }
  uLen = strlen(pcBuf);
  uPos = uLen - 1u;
  while ((uPos > 0u) && (0x80u == (((unsigned char)pcBuf[uPos]) & 0xC0u)))
  {
    uPos--;
  }
  u8Lead = (unsigned char)pcBuf[uPos];
  if (u8Lead < 0x80u)
  {
    uExp = 1u;
  }
  else if (0xC0u == (u8Lead & 0xE0u))
  {
    uExp = 2u;
  }
  else if (0xE0u == (u8Lead & 0xF0u))
  {
    uExp = 3u;
  }
  else if (0xF0u == (u8Lead & 0xF8u))
  {
    uExp = 4u;
  }
  else
  {
    pcBuf[uPos] = '\0';
    return;
  }
  if ((uLen - uPos) < uExp)
  {
    pcBuf[uPos] = '\0';
  }
  return;
}

void dao_slugify_id(dm_in const char *pcIn, dm_out dao_sb_st *pstOut)
{
  size_t uIdx = 0u;
  bool_t bLastDash = DM_FALSE;

  dao_sb_clear(pstOut);
  if (NULL == pcIn)
  {
    return;
  }
  for (uIdx = 0u; '\0' != pcIn[uIdx]; uIdx++)
  {
    unsigned char u8Ch = (unsigned char)pcIn[uIdx];
    char cOut = '-';
    if ((u8Ch >= 'A') && (u8Ch <= 'Z'))
    {
      cOut = (char)(u8Ch - 'A' + 'a');
    }
    else if (((u8Ch >= 'a') && (u8Ch <= 'z')) || ((u8Ch >= '0') && (u8Ch <= '9')) || ('-' == u8Ch))
    {
      cOut = (char)u8Ch;
    }
    if (('-' == cOut) && ((0u == pstOut->uLen) || (DM_TRUE == bLastDash)))
    {
      continue;
    }
    (void)dao_sb_append_ch(pstOut, cOut);
    bLastDash = ('-' == cOut) ? DM_TRUE : DM_FALSE;
  }
  while ((pstOut->uLen > 0u) && ('-' == pstOut->pcData[pstOut->uLen - 1u]))
  {
    pstOut->pcData[--pstOut->uLen] = '\0';
  }
  return;
}
