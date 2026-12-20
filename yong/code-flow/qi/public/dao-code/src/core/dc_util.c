/**
 ******************************************************************************
 * @file    dc_util.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   DM SLUB 标签内存、错误模型、dc_sb_st / dc_sv_st、ID 校验与无撞号生成。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm.h>
#include <dm/mem.h>

#include <ctype.h>  /* isalnum / isspace */
#include <stdarg.h> /* va_list */
#include <stdio.h>  /* vsnprintf / snprintf */
#include <string.h> /* memcpy / strlen / strcmp / memset */

/* ==========================================================================
 * 1. DM SLUB 标签初始化与分配封装（零可变全局 static，全配对 dm_free_tag）
 * ========================================================================== */

static dm_once_t s_stDcMemOnce = DM_ONCE_INIT;

static void dc__mem_init_once(void)
{
  dm_mem_tag_init();
  dm_mem_tag_name(DC_MEM_TAG_UTIL, "dc_util");
  dm_mem_tag_name(DC_MEM_TAG_JSON, "dc_json");
  dm_mem_tag_name(DC_MEM_TAG_STORE, "dc_store");
  dm_mem_tag_name(DC_MEM_TAG_SCOPE, "dc_scope");
  dm_mem_tag_name(DC_MEM_TAG_DOC, "dc_doc");
  dm_mem_tag_name(DC_MEM_TAG_TC, "dc_tc");
  dm_mem_tag_name(DC_MEM_TAG_TRACKER, "dc_tracker");
  dm_mem_tag_name(DC_MEM_TAG_GATE, "dc_gate");
  dm_mem_tag_name(DC_MEM_TAG_SYNC, "dc_sync");
  dm_mem_tag_name(DC_MEM_TAG_HTTP, "dc_http");
  return;
}

void dc_mem_init(void)
{
  dm_once(&s_stDcMemOnce, dc__mem_init_once);
  return;
}

void *dc_mem_alloc(dm_in size_t uSize, dm_in int iTag)
{
  size_t uReal = (0u == uSize) ? 1u : uSize;
  return dm_malloc_tag(uReal, iTag);
}

void *dc_mem_calloc(dm_in size_t uCount, dm_in size_t uSize, dm_in int iTag)
{
  size_t uRealC = (0u == uCount) ? 1u : uCount;
  size_t uRealS = (0u == uSize) ? 1u : uSize;
  return dm_calloc_tag(uRealC, uRealS, iTag);
}

void *dc_mem_realloc(dm_io void *pvPtr, dm_in size_t uSize, dm_in int iTag)
{
  size_t uReal = (0u == uSize) ? 1u : uSize;
  if (NULL == pvPtr)
  {
    return dm_malloc_tag(uReal, iTag);
  }
  return dm_realloc_tag(pvPtr, uReal);
}

void dc_mem_free(dm_io void *pvPtr)
{
  if (NULL != pvPtr)
  {
    dm_free_tag(pvPtr);
  }
  return;
}

char *dc_strndup(dm_in const char *pcStr, dm_in size_t uLen, dm_in int iTag)
{
  char *pcOut = (char *)dc_mem_alloc(uLen + 1u, iTag);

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

char *dc_strdup(dm_in const char *pcStr, dm_in int iTag)
{
  if (NULL == pcStr)
  {
    return dc_strndup("", 0u, iTag);
  }
  return dc_strndup(pcStr, strlen(pcStr), iTag);
}

/* ==========================================================================
 * 2. 错误模型
 * ========================================================================== */

const char *dc_err_code_str(dm_in dc_err_code_et eCode)
{
  switch (eCode)
  {
  case DC_ERR_OK:
    return "ok";
  case DC_ERR_ARGS:
    return "args";
  case DC_ERR_AUTH:
    return "auth";
  case DC_ERR_FORBIDDEN:
    return "forbidden";
  case DC_ERR_NOT_FOUND:
    return "not_found";
  case DC_ERR_CONFLICT:
    return "conflict";
  case DC_ERR_IO:
    return "io";
  default:
    return "io";
  }
}

void dc_err_clear(dm_out dc_error_st *pstErr)
{
  if (NULL == pstErr)
  {
    return;
  }
  memset(pstErr, 0, sizeof(*pstErr));
  pstErr->eCode = DC_ERR_OK;
  return;
}

dc_err_code_et dc_err_set(dm_out dc_error_st *pstErr, dm_in dc_err_code_et eCode,
                          dm_in const char *pcFmt, ...)
{
  if (NULL != pstErr)
  {
    const char *pcCode = dc_err_code_str(eCode);
    va_list stAp;

    memset(pstErr, 0, sizeof(*pstErr));
    pstErr->eCode = eCode;
    (void)snprintf(pstErr->acCode, sizeof(pstErr->acCode), "%s", pcCode);
    if (NULL != pcFmt)
    {
      va_start(stAp, pcFmt);
      (void)vsnprintf(pstErr->acMessage, sizeof(pstErr->acMessage), pcFmt, stAp);
      va_end(stAp);
    }
  }
  return eCode;
}

void dc_err_hint(dm_io dc_error_st *pstErr, dm_in const char *pcFmt, ...)
{
  va_list stAp;

  if ((NULL == pstErr) || (NULL == pcFmt))
  {
    return;
  }
  va_start(stAp, pcFmt);
  (void)vsnprintf(pstErr->acHint, sizeof(pstErr->acHint), pcFmt, stAp);
  va_end(stAp);
  return;
}

/* ==========================================================================
 * 3. 变长字符串缓冲区 dc_sb_st 与字符串向量 dc_sv_st
 * ========================================================================== */

static dc_err_code_et dc__sb_reserve(dm_io dc_sb_st *pstSb, dm_in size_t uNeed)
{
  size_t uNewCap = 0u;
  char *pcBuf = NULL;

  if (uNeed <= pstSb->uCap)
  {
    return DC_ERR_OK;
  }
  uNewCap = (0u == pstSb->uCap) ? 64u : pstSb->uCap;
  while (uNewCap < uNeed)
  {
    if (uNewCap > ((size_t)-1 / 2u))
    {
      return DC_ERR_IO;
    }
    uNewCap *= 2u;
  }
  pcBuf = (char *)dc_mem_realloc(pstSb->pcData, uNewCap, DC_MEM_TAG_UTIL);
  if (NULL == pcBuf)
  {
    return DC_ERR_IO;
  }
  pstSb->pcData = pcBuf;
  pstSb->uCap = uNewCap;
  return DC_ERR_OK;
}

void dc_sb_init(dm_out dc_sb_st *pstSb)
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

void dc_sb_free(dm_io dc_sb_st *pstSb)
{
  if (NULL == pstSb)
  {
    return;
  }
  dc_mem_free(pstSb->pcData);
  pstSb->pcData = NULL;
  pstSb->uLen = 0u;
  pstSb->uCap = 0u;
  return;
}

void dc_sb_clear(dm_io dc_sb_st *pstSb)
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

dc_err_code_et dc_sb_append_n(dm_io dc_sb_st *pstSb, dm_in const char *pcData, dm_in size_t uLen)
{
  dc_err_code_et eRc = DC_ERR_OK;

  if (NULL == pstSb)
  {
    return DC_ERR_ARGS;
  }
  eRc = dc__sb_reserve(pstSb, pstSb->uLen + uLen + 1u);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL != pcData) && (uLen > 0u))
  {
    memcpy(pstSb->pcData + pstSb->uLen, pcData, uLen);
    pstSb->uLen += uLen;
  }
  pstSb->pcData[pstSb->uLen] = '\0';
  return DC_ERR_OK;
}

dc_err_code_et dc_sb_append(dm_io dc_sb_st *pstSb, dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return dc_sb_append_n(pstSb, "", 0u);
  }
  return dc_sb_append_n(pstSb, pcStr, strlen(pcStr));
}

dc_err_code_et dc_sb_append_ch(dm_io dc_sb_st *pstSb, dm_in char cCh)
{
  return dc_sb_append_n(pstSb, &cCh, 1u);
}

dc_err_code_et dc_sb_appendf(dm_io dc_sb_st *pstSb, dm_in const char *pcFmt, ...)
{
  char acStack[512];
  va_list stAp;
  va_list stAp2;
  int iNeed = 0;

  if ((NULL == pstSb) || (NULL == pcFmt))
  {
    return DC_ERR_ARGS;
  }
  va_start(stAp, pcFmt);
  va_copy(stAp2, stAp);
  iNeed = vsnprintf(acStack, sizeof(acStack), pcFmt, stAp);
  va_end(stAp);
  if (iNeed < 0)
  {
    va_end(stAp2);
    return DC_ERR_IO;
  }
  if ((size_t)iNeed < sizeof(acStack))
  {
    va_end(stAp2);
    return dc_sb_append_n(pstSb, acStack, (size_t)iNeed);
  }
  else
  {
    char *pcDyn = (char *)dc_mem_alloc((size_t)iNeed + 1u, DC_MEM_TAG_UTIL);
    dc_err_code_et eRc = DC_ERR_IO;
    if (NULL != pcDyn)
    {
      (void)vsnprintf(pcDyn, (size_t)iNeed + 1u, pcFmt, stAp2);
      eRc = dc_sb_append_n(pstSb, pcDyn, (size_t)iNeed);
      dc_mem_free(pcDyn);
    }
    va_end(stAp2);
    return eRc;
  }
}

void dc_sv_init(dm_out dc_sv_st *pstSv)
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

void dc_sv_free(dm_io dc_sv_st *pstSv)
{
  size_t uIdx = 0u;

  if (NULL == pstSv)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    dc_mem_free(pstSv->ppcItems[uIdx]);
  }
  dc_mem_free(pstSv->ppcItems);
  pstSv->ppcItems = NULL;
  pstSv->uLen = 0u;
  pstSv->uCap = 0u;
  return;
}

dc_err_code_et dc_sv_push_n(dm_io dc_sv_st *pstSv, dm_in const char *pcStr, dm_in size_t uLen)
{
  char *pcCopy = NULL;

  if (NULL == pstSv)
  {
    return DC_ERR_ARGS;
  }
  if (pstSv->uLen >= pstSv->uCap)
  {
    size_t uNewCap = (0u == pstSv->uCap) ? 8u : (pstSv->uCap * 2u);
    char **ppcNew =
        (char **)dc_mem_realloc(pstSv->ppcItems, uNewCap * sizeof(char *), DC_MEM_TAG_UTIL);
    if (NULL == ppcNew)
    {
      return DC_ERR_IO;
    }
    pstSv->ppcItems = ppcNew;
    pstSv->uCap = uNewCap;
  }
  pcCopy = dc_strndup(pcStr, uLen, DC_MEM_TAG_UTIL);
  if (NULL == pcCopy)
  {
    return DC_ERR_IO;
  }
  pstSv->ppcItems[pstSv->uLen++] = pcCopy;
  return DC_ERR_OK;
}

dc_err_code_et dc_sv_push(dm_io dc_sv_st *pstSv, dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return dc_sv_push_n(pstSv, "", 0u);
  }
  return dc_sv_push_n(pstSv, pcStr, strlen(pcStr));
}

bool_t dc_sv_contains(dm_in const dc_sv_st *pstSv, dm_in const char *pcStr)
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

/* ==========================================================================
 * 4. UTF-8 计数、作用域/实体/相对路径校验与离线无撞号 ID 生成
 * ========================================================================== */

size_t dc_utf8_trimmed_count(dm_in const char *pcStr)
{
  size_t uStart = 0u;
  size_t uEnd = 0u;
  size_t uCount = 0u;
  size_t uIdx = 0u;

  if (NULL == pcStr)
  {
    return 0u;
  }
  uEnd = strlen(pcStr);
  while ((uStart < uEnd) && (0 != isspace((unsigned char)pcStr[uStart])))
  {
    uStart++;
  }
  while ((uEnd > uStart) && (0 != isspace((unsigned char)pcStr[uEnd - 1u])))
  {
    uEnd--;
  }
  for (uIdx = uStart; uIdx < uEnd; uIdx++)
  {
    if (0x80u != (((unsigned char)pcStr[uIdx]) & 0xC0u))
    {
      uCount++;
    }
  }
  return uCount;
}

size_t dc_utf8_trunc_len(dm_in const char *pcStr, dm_in size_t uMaxBytes)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcStr) || (0u == uMaxBytes))
  {
    return 0u;
  }
  uLen = strlen(pcStr);
  if (uLen <= uMaxBytes)
  {
    return uLen;
  }
  uIdx = uMaxBytes;
  while ((uIdx > 0u) && (0x80u == (((unsigned char)pcStr[uIdx]) & 0xC0u)))
  {
    uIdx--;
  }
  return uIdx;
}

char *dc_strdup_utf8_trunc(dm_in const char *pcStr, dm_in size_t uMaxBytes, dm_in int iTag)
{
  size_t uSafe = 0u;

  if (NULL == pcStr)
  {
    return dc_strndup("", 0u, iTag);
  }
  uSafe = dc_utf8_trunc_len(pcStr, uMaxBytes);
  return dc_strndup(pcStr, uSafe, iTag);
}

char *dc_strdup_utf8_tail_trunc(dm_in const char *pcStr, dm_in size_t uMaxBytes, dm_in int iTag)
{
  size_t uLen = 0u;
  size_t uStart = 0u;

  if ((NULL == pcStr) || (0u == uMaxBytes))
  {
    return dc_strndup("", 0u, iTag);
  }
  uLen = strlen(pcStr);
  if (uLen <= uMaxBytes)
  {
    return dc_strndup(pcStr, uLen, iTag);
  }
  uStart = uLen - uMaxBytes;
  while ((uStart < uLen) && (0x80u == (((unsigned char)pcStr[uStart]) & 0xC0u)))
  {
    uStart++;
  }
  return dc_strndup(pcStr + uStart, uLen - uStart, iTag);
}

bool_t dc_id_valid_scope(dm_in const char *pcId)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if (NULL == pcId)
  {
    return DM_FALSE;
  }
  uLen = strlen(pcId);
  if ((0u == uLen) || (uLen > 48u))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uc = (unsigned char)pcId[uIdx];
    if ((0 == isalnum(uc)) && ('_' != uc) && ('-' != uc))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

bool_t dc_id_valid_entity(dm_in const char *pcId)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if (NULL == pcId)
  {
    return DM_FALSE;
  }
  uLen = strlen(pcId);
  if ((0u == uLen) || (uLen > 64u))
  {
    return DM_FALSE;
  }
  if ((NULL != strstr(pcId, "..")) || ('.' == pcId[0]))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uc = (unsigned char)pcId[uIdx];
    if ((0 == isalnum(uc)) && ('_' != uc) && ('-' != uc) && ('.' != uc))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

bool_t dc_id_valid_relpath(dm_in const char *pcPath)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if (NULL == pcPath)
  {
    return DM_FALSE;
  }
  uLen = strlen(pcPath);
  if ((0u == uLen) || (uLen > 256u))
  {
    return DM_FALSE;
  }
  if (('/' == pcPath[0]) || ('\\' == pcPath[0]))
  {
    return DM_FALSE;
  }
  if ((uLen >= 2u) && (':' == pcPath[1]))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    char cCh = pcPath[uIdx];
    if (('\r' == cCh) || ('\n' == cCh))
    {
      return DM_FALSE;
    }
    if (('.' == cCh) && ((uIdx + 1u) < uLen) && ('.' == pcPath[uIdx + 1u]))
    {
      bool_t bPrevSep = (0u == uIdx) || ('/' == pcPath[uIdx - 1u]) || ('\\' == pcPath[uIdx - 1u]);
      bool_t bNextSep =
          ((uIdx + 2u) == uLen) || ('/' == pcPath[uIdx + 2u]) || ('\\' == pcPath[uIdx + 2u]);
      if ((DM_TRUE == bPrevSep) && (DM_TRUE == bNextSep))
      {
        return DM_FALSE;
      }
    }
  }
  return DM_TRUE;
}

bool_t dc_id_valid_commit_sha(dm_in const char *pcSha)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if (NULL == pcSha)
  {
    return DM_FALSE;
  }
  uLen = strlen(pcSha);
  if ((uLen < 7u) || (uLen > 40u))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uc = (unsigned char)pcSha[uIdx];
    bool_t bHex = ((uc >= '0') && (uc <= '9')) || ((uc >= 'a') && (uc <= 'f')) ||
                  ((uc >= 'A') && (uc <= 'F'));
    if (DM_FALSE == bHex)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

bool_t dc_id_valid_upload_name(dm_in const char *pcName)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if (NULL == pcName)
  {
    return DM_FALSE;
  }
  uLen = strlen(pcName);
  if ((0u == uLen) || (uLen > 128u))
  {
    return DM_FALSE;
  }
  if (('.' == pcName[0]) || (NULL != strstr(pcName, "..")))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uc = (unsigned char)pcName[uIdx];
    if ((0 == isalnum(uc)) && ('.' != uc) && ('_' != uc) && ('-' != uc))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

dc_err_code_et dc_gen_id(dm_in const char *pcPrefix, dm_in const char *pcDevice,
                         dm_out dc_sb_st *pstOut)
{
  char acDevHash[65];
  uint8 auRand[2] = {0u, 0u};
  uint64 u64Ms = (uint64)dc_plat_now_ms() & 0xFFFFFFFFFFFFULL;
  const char *pcDev = (NULL != pcDevice) ? pcDevice : "local";

  if ((NULL == pcPrefix) || (NULL == pstOut))
  {
    return DC_ERR_ARGS;
  }
  dc_sb_clear(pstOut);
  if (DC_ERR_OK != dc_plat_sha256_buf_hex(pcDev, strlen(pcDev), acDevHash))
  {
    return DC_ERR_IO;
  }
  if (DC_ERR_OK != dc_plat_random_bytes(auRand, sizeof(auRand)))
  {
    return DC_ERR_IO;
  }
  return dc_sb_appendf(pstOut, "%s-%.4s-%llx-%02x%02x", pcPrefix, acDevHash,
                       (unsigned long long)u64Ms, (unsigned int)auRand[0], (unsigned int)auRand[1]);
}
