/**
 ******************************************************************************
 * @file    dv_json.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   RFC 8259 JSON DOM（底层由 DM v3.5.3 dm_ext_json 驱动，保留原始数字词法、
 *          深度上限 64、UTF-8 BOM 兼容，及字节级对齐 Python json.dumps(..., sort_keys=True)）。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <dm.h>
#include <dm/json.h>

#include <errno.h>  /* errno */
#include <math.h>   /* isfinite */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtoll / strtod / qsort */
#include <string.h> /* memcpy / memmove / memchr / strlen / strcmp / strchr */

#define DV__JSON_DEFAULT_MAX_BYTES ((size_t)32u * 1024u * 1024u)

/* ==========================================================================
 * 1. DOM 构造、克隆、修改与释放（全走 DV_MEM_TAG_JSON）
 * ========================================================================== */

static dv_json_st *dv__json_alloc(dm_in dv_json_type_et eType)
{
  dv_json_st *pstNode = (dv_json_st *)dv_mem_calloc(1u, sizeof(dv_json_st), DV_MEM_TAG_JSON);

  if (NULL != pstNode)
  {
    pstNode->eType = eType;
  }
  return pstNode;
}

dv_json_st *dv_json_new_null(void)
{
  return dv__json_alloc(DV_JSON_NULL);
}

dv_json_st *dv_json_new_bool(dm_in bool_t bVal)
{
  dv_json_st *pstN = dv__json_alloc(DV_JSON_BOOL);
  if (NULL != pstN)
  {
    pstN->u.bVal = bVal;
  }
  return pstN;
}

dv_json_st *dv_json_new_int(dm_in int64 i64Val)
{
  dv_json_st *pstN = dv__json_alloc(DV_JSON_INT);
  if (NULL != pstN)
  {
    pstN->u.stNum.i64Val = i64Val;
    pstN->u.stNum.dVal = (double)i64Val;
    (void)snprintf(pstN->u.stNum.acRaw, sizeof(pstN->u.stNum.acRaw), "%lld", (long long)i64Val);
  }
  return pstN;
}

dv_json_st *dv_json_new_float(dm_in double dVal)
{
  dv_json_st *pstN = dv__json_alloc(DV_JSON_FLOAT);
  if (NULL != pstN)
  {
    double dSafe = (0 != isfinite(dVal)) ? dVal : 0.0;
    pstN->u.stNum.dVal = dSafe;
    pstN->u.stNum.i64Val =
        ((dSafe >= -9223372036854775808.0) && (dSafe < 9223372036854775808.0)) ? (int64)dSafe : 0;
    (void)snprintf(pstN->u.stNum.acRaw, sizeof(pstN->u.stNum.acRaw), "%.15g", pstN->u.stNum.dVal);
  }
  return pstN;
}

dv_json_st *dv_json_new_str_n(dm_in const char *pcStr, dm_in size_t uLen)
{
  dv_json_st *pstN = dv__json_alloc(DV_JSON_STR);
  if (NULL == pstN)
  {
    return NULL;
  }
  pstN->u.pcStr = dv_strndup((NULL != pcStr) ? pcStr : "", uLen, DV_MEM_TAG_JSON);
  if (NULL == pstN->u.pcStr)
  {
    dv_mem_free(pstN);
    return NULL;
  }
  pstN->uStrLen = uLen;
  return pstN;
}

dv_json_st *dv_json_new_str(dm_in const char *pcStr)
{
  return dv_json_new_str_n((NULL != pcStr) ? pcStr : "", (NULL != pcStr) ? strlen(pcStr) : 0u);
}

dv_json_st *dv_json_new_arr(void)
{
  return dv__json_alloc(DV_JSON_ARR);
}

dv_json_st *dv_json_new_obj(void)
{
  return dv__json_alloc(DV_JSON_OBJ);
}

void dv_json_free(dm_io dv_json_st *pstNode)
{
  size_t uIdx = 0u;

  if (NULL == pstNode)
  {
    return;
  }
  if (DV_JSON_STR == pstNode->eType)
  {
    dv_mem_free(pstNode->u.pcStr);
  }
  else if (DV_JSON_ARR == pstNode->eType)
  {
    for (uIdx = 0u; uIdx < pstNode->u.stArr.uLen; uIdx++)
    {
      dv_json_free(pstNode->u.stArr.ppstItems[uIdx]);
    }
    dv_mem_free(pstNode->u.stArr.ppstItems);
  }
  else if (DV_JSON_OBJ == pstNode->eType)
  {
    for (uIdx = 0u; uIdx < pstNode->u.stObj.uLen; uIdx++)
    {
      dv_mem_free(pstNode->u.stObj.pstItems[uIdx].pcKey);
      dv_json_free(pstNode->u.stObj.pstItems[uIdx].pstVal);
    }
    dv_mem_free(pstNode->u.stObj.pstItems);
  }
  dv_mem_free(pstNode);
  return;
}

dv_json_st *dv_json_clone(dm_in const dv_json_st *pstNode)
{
  dv_json_st *pstOut = NULL;
  size_t uIdx = 0u;

  if (NULL == pstNode)
  {
    return dv_json_new_null();
  }
  switch (pstNode->eType)
  {
  case DV_JSON_NULL:
    return dv_json_new_null();
  case DV_JSON_BOOL:
    return dv_json_new_bool(pstNode->u.bVal);
  case DV_JSON_INT:
  case DV_JSON_FLOAT:
    pstOut = dv__json_alloc(pstNode->eType);
    if (NULL != pstOut)
    {
      pstOut->u.stNum = pstNode->u.stNum;
    }
    return pstOut;
  case DV_JSON_STR:
    return dv_json_new_str_n(pstNode->u.pcStr, pstNode->uStrLen);
  case DV_JSON_ARR:
    pstOut = dv_json_new_arr();
    for (uIdx = 0u; (NULL != pstOut) && (uIdx < pstNode->u.stArr.uLen); uIdx++)
    {
      (void)dv_json_arr_push(pstOut, dv_json_clone(pstNode->u.stArr.ppstItems[uIdx]));
    }
    return pstOut;
  case DV_JSON_OBJ:
    pstOut = dv_json_new_obj();
    for (uIdx = 0u; (NULL != pstOut) && (uIdx < pstNode->u.stObj.uLen); uIdx++)
    {
      (void)dv_json_obj_set(pstOut, pstNode->u.stObj.pstItems[uIdx].pcKey,
                            dv_json_clone(pstNode->u.stObj.pstItems[uIdx].pstVal));
    }
    return pstOut;
  default:
    return dv_json_new_null();
  }
}

dv_err_code_et dv_json_arr_push(dm_io dv_json_st *pstArr, dm_in dv_json_st *pstVal)
{
  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType) || (NULL == pstVal))
  {
    dv_json_free(pstVal);
    return DV_ERR_ARGS;
  }
  if (pstArr->u.stArr.uLen == pstArr->u.stArr.uCap)
  {
    size_t uNewCap = (0u == pstArr->u.stArr.uCap) ? 8u : (pstArr->u.stArr.uCap * 2u);
    dv_json_st **ppstNew = (dv_json_st **)dv_mem_realloc(
        pstArr->u.stArr.ppstItems, uNewCap * sizeof(dv_json_st *), DV_MEM_TAG_JSON);
    if (NULL == ppstNew)
    {
      dv_json_free(pstVal);
      return DV_ERR_IO;
    }
    pstArr->u.stArr.ppstItems = ppstNew;
    pstArr->u.stArr.uCap = uNewCap;
  }
  pstArr->u.stArr.ppstItems[pstArr->u.stArr.uLen++] = pstVal;
  return DV_ERR_OK;
}

dv_err_code_et dv_json_obj_set(dm_io dv_json_st *pstObj, dm_in const char *pcKey,
                               dm_in dv_json_st *pstVal)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DV_JSON_OBJ != pstObj->eType) || (NULL == pcKey) || (NULL == pstVal))
  {
    dv_json_free(pstVal);
    return DV_ERR_ARGS;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    if (0 == strcmp(pstObj->u.stObj.pstItems[uIdx].pcKey, pcKey))
    {
      dv_json_free(pstObj->u.stObj.pstItems[uIdx].pstVal);
      pstObj->u.stObj.pstItems[uIdx].pstVal = pstVal;
      return DV_ERR_OK;
    }
  }
  if (pstObj->u.stObj.uLen == pstObj->u.stObj.uCap)
  {
    size_t uNewCap = (0u == pstObj->u.stObj.uCap) ? 8u : (pstObj->u.stObj.uCap * 2u);
    dv_json_kv_st *pstNew = (dv_json_kv_st *)dv_mem_realloc(
        pstObj->u.stObj.pstItems, uNewCap * sizeof(dv_json_kv_st), DV_MEM_TAG_JSON);
    if (NULL == pstNew)
    {
      dv_json_free(pstVal);
      return DV_ERR_IO;
    }
    pstObj->u.stObj.pstItems = pstNew;
    pstObj->u.stObj.uCap = uNewCap;
  }
  pstObj->u.stObj.pstItems[pstObj->u.stObj.uLen].pcKey = dv_strdup(pcKey, DV_MEM_TAG_JSON);
  if (NULL == pstObj->u.stObj.pstItems[pstObj->u.stObj.uLen].pcKey)
  {
    dv_json_free(pstVal);
    return DV_ERR_IO;
  }
  pstObj->u.stObj.pstItems[pstObj->u.stObj.uLen].pstVal = pstVal;
  pstObj->u.stObj.uLen++;
  return DV_ERR_OK;
}

bool_t dv_json_obj_del(dm_io dv_json_st *pstObj, dm_in const char *pcKey)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DV_JSON_OBJ != pstObj->eType) || (NULL == pcKey))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    if (0 == strcmp(pstObj->u.stObj.pstItems[uIdx].pcKey, pcKey))
    {
      dv_mem_free(pstObj->u.stObj.pstItems[uIdx].pcKey);
      dv_json_free(pstObj->u.stObj.pstItems[uIdx].pstVal);
      if (uIdx + 1u < pstObj->u.stObj.uLen)
      {
        memmove(&pstObj->u.stObj.pstItems[uIdx], &pstObj->u.stObj.pstItems[uIdx + 1u],
                (pstObj->u.stObj.uLen - uIdx - 1u) * sizeof(dv_json_kv_st));
      }
      pstObj->u.stObj.uLen--;
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

const dv_json_st *dv_json_obj_get(dm_in const dv_json_st *pstObj, dm_in const char *pcKey)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DV_JSON_OBJ != pstObj->eType) || (NULL == pcKey))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    if (0 == strcmp(pstObj->u.stObj.pstItems[uIdx].pcKey, pcKey))
    {
      return pstObj->u.stObj.pstItems[uIdx].pstVal;
    }
  }
  return NULL;
}

dv_json_st *dv_json_obj_get_mut(dm_io dv_json_st *pstObj, dm_in const char *pcKey)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DV_JSON_OBJ != pstObj->eType) || (NULL == pcKey))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    if (0 == strcmp(pstObj->u.stObj.pstItems[uIdx].pcKey, pcKey))
    {
      return pstObj->u.stObj.pstItems[uIdx].pstVal;
    }
  }
  return NULL;
}

/* ==========================================================================
 * 2. 解析（100% 由 dm_ext_json + DM_JSON_READ_NUMBER_AS_RAW 驱动，深度上限 64）
 * ========================================================================== */

static dv_json_st *dv__json_from_raw(dm_in const char *pcRaw, dm_in size_t uRawLen,
                                     dm_out dv_error_st *pstErr)
{
  char acBuf[64];
  bool_t bIsFloat = DM_FALSE;
  char *pcEnd = NULL;
  dv_json_st *pstN = NULL;

  if ((NULL == pcRaw) || (0u == uRawLen) || (uRawLen >= sizeof(acBuf)))
  {
    (void)dv_err_set(pstErr, DV_ERR_ARGS, "json number token too long");
    return NULL;
  }
  memcpy(acBuf, pcRaw, uRawLen);
  acBuf[uRawLen] = '\0';
  bIsFloat = ((NULL != memchr(pcRaw, '.', uRawLen)) || (NULL != memchr(pcRaw, 'e', uRawLen)) ||
              (NULL != memchr(pcRaw, 'E', uRawLen)))
                 ? DM_TRUE
                 : DM_FALSE;
  if (DM_FALSE == bIsFloat)
  {
    long long llV = 0;
    errno = 0;
    llV = strtoll(acBuf, &pcEnd, 10);
    if ((0 == errno) && (NULL != pcEnd) && ('\0' == *pcEnd))
    {
      pstN = dv_json_new_int((int64)llV);
      if (NULL != pstN)
      {
        memcpy(pstN->u.stNum.acRaw, acBuf, uRawLen + 1u);
      }
      return pstN;
    }
  }
  {
    double dV = strtod(acBuf, &pcEnd);
    if ((NULL == pcEnd) || ('\0' != *pcEnd) || (0 == isfinite(dV)))
    {
      (void)dv_err_set(pstErr, DV_ERR_ARGS, "json non-finite float");
      return NULL;
    }
    pstN = dv_json_new_float(dV);
    if (NULL != pstN)
    {
      memcpy(pstN->u.stNum.acRaw, acBuf, uRawLen + 1u);
    }
    return pstN;
  }
}

static dv_json_st *dv__json_from_dm(dm_in const dm_json_val_t *pstVal, dm_in size_t uDepth,
                                    dm_out dv_error_st *pstErr)
{
  dm_json_type_et eType = dm_json_val_type(pstVal);

  switch (eType)
  {
  case DM_JSON_NULL:
    return dv_json_new_null();
  case DM_JSON_BOOL:
  {
    bool_t bV = DM_FALSE;
    (void)dm_json_val_bool(pstVal, &bV);
    return dv_json_new_bool(bV);
  }
  case DM_JSON_RAW:
  {
    size_t uRawLen = 0u;
    const char *pcRaw = dm_json_val_raw(pstVal, &uRawLen);
    return dv__json_from_raw(pcRaw, uRawLen, pstErr);
  }
  case DM_JSON_INT:
  {
    int64 i64V = 0;
    (void)dm_json_val_int(pstVal, &i64V);
    return dv_json_new_int(i64V);
  }
  case DM_JSON_UINT:
  {
    int64 i64V = 0;
    double dV = 0.0;
    if (DM_TRUE == dm_json_val_int(pstVal, &i64V))
    {
      return dv_json_new_int(i64V);
    }
    (void)dm_json_val_double(pstVal, &dV);
    return dv_json_new_float(dV);
  }
  case DM_JSON_REAL:
  {
    double dV = 0.0;
    (void)dm_json_val_double(pstVal, &dV);
    return dv_json_new_float(dV);
  }
  case DM_JSON_STR:
  {
    size_t uSLen = 0u;
    const char *pcS = dm_json_val_str(pstVal, &uSLen);
    return dv_json_new_str_n((NULL != pcS) ? pcS : "", uSLen);
  }
  case DM_JSON_ARR:
  {
    size_t uLen = 0u;
    size_t uI = 0u;
    dv_json_st *pstArr = NULL;

    if (uDepth >= DV_JSON_MAX_DEPTH)
    {
      (void)dv_err_set(pstErr, DV_ERR_ARGS, "json nesting depth exceeds %u",
                       (unsigned)DV_JSON_MAX_DEPTH);
      return NULL;
    }
    pstArr = dv_json_new_arr();
    if (NULL == pstArr)
    {
      (void)dv_err_set(pstErr, DV_ERR_IO, "out of memory allocating json array");
      return NULL;
    }
    uLen = dm_json_arr_size(pstVal);
    for (uI = 0u; uI < uLen; uI++)
    {
      dv_json_st *pstItem = dv__json_from_dm(dm_json_arr_get(pstVal, uI), uDepth + 1u, pstErr);
      if (NULL == pstItem)
      {
        dv_json_free(pstArr);
        return NULL;
      }
      if (DV_ERR_OK != dv_json_arr_push(pstArr, pstItem))
      {
        dv_json_free(pstArr);
        (void)dv_err_set(pstErr, DV_ERR_IO, "failed to push json array item");
        return NULL;
      }
    }
    return pstArr;
  }
  case DM_JSON_OBJ:
  {
    dm_json_obj_iter_st stIt;
    const char *pcKey = NULL;
    size_t uKeyLen = 0u;
    const dm_json_val_t *pstChild = NULL;
    dv_json_st *pstObj = NULL;

    if (uDepth >= DV_JSON_MAX_DEPTH)
    {
      (void)dv_err_set(pstErr, DV_ERR_ARGS, "json nesting depth exceeds %u",
                       (unsigned)DV_JSON_MAX_DEPTH);
      return NULL;
    }
    pstObj = dv_json_new_obj();
    if (NULL == pstObj)
    {
      (void)dv_err_set(pstErr, DV_ERR_IO, "out of memory allocating json object");
      return NULL;
    }
    dm_json_obj_iter_init(pstVal, &stIt);
    while (DM_TRUE == dm_json_obj_iter_next(&stIt, &pcKey, &uKeyLen, &pstChild))
    {
      dv_json_st *pstItem = dv__json_from_dm(pstChild, uDepth + 1u, pstErr);
      (void)uKeyLen;
      if (NULL == pstItem)
      {
        dv_json_free(pstObj);
        return NULL;
      }
      if (DV_ERR_OK != dv_json_obj_set(pstObj, (NULL != pcKey) ? pcKey : "", pstItem))
      {
        dv_json_free(pstObj);
        (void)dv_err_set(pstErr, DV_ERR_IO, "failed to insert json object field");
        return NULL;
      }
    }
    return pstObj;
  }
  default:
    (void)dv_err_set(pstErr, DV_ERR_ARGS, "json unexpected node type");
    return NULL;
  }
}

static dv_err_code_et dv__json_parse_buf(dm_in const char *pcText, dm_in size_t uLen,
                                         dm_in size_t uMaxBytes, dm_out dv_json_st **ppstOut,
                                         dm_out dv_error_st *pstErr)
{
  size_t uLimit = (uMaxBytes > 0u) ? uMaxBytes : DV__JSON_DEFAULT_MAX_BYTES;
  dm_json_doc_t *pstDmDoc = NULL;
  dv_json_st *pstDom = NULL;
  int iErr = DM_OK;

  if ((NULL == pcText) || (NULL == ppstOut))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "null json input");
  }
  *ppstOut = NULL;
  /* 自动剥离 UTF-8 BOM */
  if ((uLen >= 3u) && (0xEFu == (unsigned char)pcText[0]) && (0xBBu == (unsigned char)pcText[1]) &&
      (0xBFu == (unsigned char)pcText[2]))
  {
    pcText += 3u;
    uLen -= 3u;
  }
  pstDmDoc = dm_json_read_opts(pcText, uLen, uLimit, DM_JSON_READ_NUMBER_AS_RAW, &iErr);
  if (NULL == pstDmDoc)
  {
    if (DM_OVERFLOW == iErr)
    {
      return dv_err_set(pstErr, DV_ERR_ARGS, "json exceeds size limit");
    }
    if (DM_ALLOC == iErr)
    {
      return dv_err_set(pstErr, DV_ERR_IO, "json parse out of memory");
    }
    return dv_err_set(pstErr, DV_ERR_ARGS, "json syntax error");
  }
  pstDom = dv__json_from_dm(dm_json_doc_root(pstDmDoc), 0u, pstErr);
  dm_json_doc_free(pstDmDoc);
  if (NULL == pstDom)
  {
    return (NULL != pstErr) ? pstErr->eCode : DV_ERR_ARGS;
  }
  *ppstOut = pstDom;
  return DV_ERR_OK;
}

dv_err_code_et dv_json_parse(dm_in const char *pcText, dm_out dv_json_st **ppstOut,
                             dm_out dv_error_st *pstErr)
{
  if ((NULL == pcText) || (NULL == ppstOut))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "null json input");
  }
  return dv__json_parse_buf(pcText, strlen(pcText), DV__JSON_DEFAULT_MAX_BYTES, ppstOut, pstErr);
}

dv_err_code_et dv_json_parse_file(dm_in const char *pcPath, dm_in size_t uMaxBytes,
                                  dm_out dv_json_st **ppstOut, dm_out dv_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dv_err_code_et eRc = dv_plat_read_file(pcPath, uMaxBytes, &pcRaw, &uLen, pstErr);

  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dv__json_parse_buf(pcRaw, uLen, uMaxBytes, ppstOut, pstErr);
  dv_plat_free_file_buf(pcRaw);
  return eRc;
}

/* ==========================================================================
 * 3. 标准紧凑序列化（100% 由 dm_ext_json 驱动）+ Python 字节级对齐序列化
 * ========================================================================== */

static dm_json_mut_val_t *dv__json_to_dm(dm_io dm_json_mut_doc_t *pstMut,
                                         dm_in const dv_json_st *pstN, dm_in size_t uDepth)
{
  size_t uI = 0u;

  if ((NULL == pstN) || (DV_JSON_NULL == pstN->eType))
  {
    return dm_json_mut_null(pstMut);
  }
  switch (pstN->eType)
  {
  case DV_JSON_BOOL:
    return dm_json_mut_bool(pstMut, pstN->u.bVal);
  case DV_JSON_INT:
    return dm_json_mut_int(pstMut, pstN->u.stNum.i64Val);
  case DV_JSON_FLOAT:
    if (0 == isfinite(pstN->u.stNum.dVal))
    {
      return dm_json_mut_null(pstMut);
    }
    return dm_json_mut_double(pstMut, pstN->u.stNum.dVal);
  case DV_JSON_STR:
    return dm_json_mut_strn(pstMut, (NULL != pstN->u.pcStr) ? pstN->u.pcStr : "", pstN->uStrLen);
  case DV_JSON_ARR:
  {
    dm_json_mut_val_t *pstArr = NULL;
    if (uDepth >= DV_JSON_MAX_DEPTH)
    {
      return NULL;
    }
    pstArr = dm_json_mut_arr(pstMut);
    if (NULL == pstArr)
    {
      return NULL;
    }
    for (uI = 0u; uI < pstN->u.stArr.uLen; uI++)
    {
      dm_json_mut_val_t *pstItem = dv__json_to_dm(pstMut, pstN->u.stArr.ppstItems[uI], uDepth + 1u);
      if ((NULL == pstItem) || (DM_FALSE == dm_json_mut_arr_add(pstArr, pstItem)))
      {
        return NULL;
      }
    }
    return pstArr;
  }
  case DV_JSON_OBJ:
  {
    dm_json_mut_val_t *pstObj = NULL;
    if (uDepth >= DV_JSON_MAX_DEPTH)
    {
      return NULL;
    }
    pstObj = dm_json_mut_obj(pstMut);
    if (NULL == pstObj)
    {
      return NULL;
    }
    for (uI = 0u; uI < pstN->u.stObj.uLen; uI++)
    {
      dm_json_mut_val_t *pstVal =
          dv__json_to_dm(pstMut, pstN->u.stObj.pstItems[uI].pstVal, uDepth + 1u);
      if ((NULL == pstVal) ||
          (DM_FALSE == dm_json_mut_obj_put(pstMut, pstObj, pstN->u.stObj.pstItems[uI].pcKey,
                                           pstVal)))
      {
        return NULL;
      }
    }
    return pstObj;
  }
  default:
    return dm_json_mut_null(pstMut);
  }
}

dv_err_code_et dv_json_serialize(dm_in const dv_json_st *pstNode, dm_out dv_sb_st *pstOut)
{
  dm_json_mut_doc_t *pstMut = NULL;
  dm_json_mut_val_t *pstRoot = NULL;
  char *pcText = NULL;
  size_t uOutLen = 0u;
  dv_err_code_et eRc = DV_ERR_OK;

  if (NULL == pstOut)
  {
    return DV_ERR_ARGS;
  }
  dv_sb_clear(pstOut);
  pstMut = dm_json_mut_new(DM_FALSE);
  if (NULL == pstMut)
  {
    return DV_ERR_IO;
  }
  pstRoot = dv__json_to_dm(pstMut, pstNode, 0u);
  if (NULL == pstRoot)
  {
    dm_json_mut_free(pstMut);
    return DV_ERR_ARGS;
  }
  dm_json_mut_set_root(pstMut, pstRoot);
  pcText = dm_json_write_opts(pstMut, DM_JSON_WRITE_COMPACT, &uOutLen);
  dm_json_mut_free(pstMut);
  if (NULL == pcText)
  {
    return DV_ERR_IO;
  }
  eRc = dv_sb_append_n(pstOut, pcText, uOutLen);
  dm_json_free(pcText);
  return eRc;
}

static void dv__jser_py_str(dm_in const char *pcStr, dm_in size_t uLen, dm_io dv_sb_st *pstOut)
{
  size_t uI = 0u;

  (void)dv_sb_append_ch(pstOut, '"');
  for (uI = 0u; uI < uLen; uI++)
  {
    unsigned char uC = (unsigned char)pcStr[uI];
    if ('"' == uC)
    {
      (void)dv_sb_append(pstOut, "\\\"");
    }
    else if ('\\' == uC)
    {
      (void)dv_sb_append(pstOut, "\\\\");
    }
    else if ('\b' == uC)
    {
      (void)dv_sb_append(pstOut, "\\b");
    }
    else if ('\f' == uC)
    {
      (void)dv_sb_append(pstOut, "\\f");
    }
    else if ('\n' == uC)
    {
      (void)dv_sb_append(pstOut, "\\n");
    }
    else if ('\r' == uC)
    {
      (void)dv_sb_append(pstOut, "\\r");
    }
    else if ('\t' == uC)
    {
      (void)dv_sb_append(pstOut, "\\t");
    }
    else if (uC < 0x20u)
    {
      (void)dv_sb_appendf(pstOut, "\\u%04x", (unsigned)uC);
    }
    else
    {
      (void)dv_sb_append_ch(pstOut, (char)uC);
    }
  }
  (void)dv_sb_append_ch(pstOut, '"');
  return;
}

static void dv__jser_py_float(dm_in double dVal, dm_in bool_t bRound3, dm_io dv_sb_st *pstOut)
{
  char acBuf[64];
  size_t uLen = 0u;

  if (0 == isfinite(dVal))
  {
    (void)dv_sb_append(pstOut, "0.0");
    return;
  }
  if (DM_TRUE == bRound3)
  {
    (void)snprintf(acBuf, sizeof(acBuf), "%.3f", dVal);
    if (0 == strcmp(acBuf, "-0.000"))
    {
      (void)snprintf(acBuf, sizeof(acBuf), "0.000");
    }
    uLen = strlen(acBuf);
    while ((uLen > 2u) && ('0' == acBuf[uLen - 1u]) && ('.' != acBuf[uLen - 2u]))
    {
      acBuf[--uLen] = '\0';
    }
    (void)dv_sb_append(pstOut, acBuf);
    return;
  }
  if (0.0 == dVal)
  {
    (void)dv_sb_append(pstOut, "0.0");
    return;
  }
  (void)snprintf(acBuf, sizeof(acBuf), "%.15g", dVal);
  if (strtod(acBuf, NULL) != dVal)
  {
    (void)snprintf(acBuf, sizeof(acBuf), "%.17g", dVal);
  }
  if (0 == strcmp(acBuf, "-0"))
  {
    (void)dv_sb_append(pstOut, "0.0");
    return;
  }
  (void)dv_sb_append(pstOut, acBuf);
  if ((NULL == strchr(acBuf, '.')) && (NULL == strchr(acBuf, 'e')) && (NULL == strchr(acBuf, 'E')))
  {
    (void)dv_sb_append(pstOut, ".0");
  }
  return;
}

static int dv__kv_cmp(const void *pvA, const void *pvB)
{
  const dv_json_kv_st *const *ppA = (const dv_json_kv_st *const *)pvA;
  const dv_json_kv_st *const *ppB = (const dv_json_kv_st *const *)pvB;
  return strcmp((*ppA)->pcKey, (*ppB)->pcKey);
}

static void dv__jser_py_node(dm_in const dv_json_st *pstN, dm_in bool_t bRound3,
                             dm_io dv_sb_st *pstOut);

static bool_t dv__jser_py_obj_sorted(dm_in const dv_json_st *pstN, dm_in bool_t bRound3,
                                     dm_io dv_sb_st *pstOut)
{
  size_t uLen = pstN->u.stObj.uLen;
  const dv_json_kv_st **ppSorted =
      (const dv_json_kv_st **)dv_mem_alloc(uLen * sizeof(const dv_json_kv_st *), DV_MEM_TAG_JSON);
  size_t uI = 0u;

  if (NULL == ppSorted)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    ppSorted[uI] = &pstN->u.stObj.pstItems[uI];
  }
  qsort(ppSorted, uLen, sizeof(const dv_json_kv_st *), dv__kv_cmp);
  for (uI = 0u; uI < uLen; uI++)
  {
    if (uI > 0u)
    {
      (void)dv_sb_append(pstOut, ", ");
    }
    dv__jser_py_str(ppSorted[uI]->pcKey, strlen(ppSorted[uI]->pcKey), pstOut);
    (void)dv_sb_append(pstOut, ": ");
    dv__jser_py_node(ppSorted[uI]->pstVal, bRound3, pstOut);
  }
  dv_mem_free(ppSorted);
  return DM_TRUE;
}

static void dv__jser_py_node(dm_in const dv_json_st *pstN, dm_in bool_t bRound3,
                             dm_io dv_sb_st *pstOut)
{
  size_t uI = 0u;

  if ((NULL == pstN) || (DV_JSON_NULL == pstN->eType))
  {
    (void)dv_sb_append(pstOut, "null");
    return;
  }
  if (DV_JSON_BOOL == pstN->eType)
  {
    (void)dv_sb_append(pstOut, (DM_TRUE == pstN->u.bVal) ? "true" : "false");
    return;
  }
  if (DV_JSON_INT == pstN->eType)
  {
    (void)dv_sb_appendf(pstOut, "%lld", (long long)pstN->u.stNum.i64Val);
    return;
  }
  if (DV_JSON_FLOAT == pstN->eType)
  {
    dv__jser_py_float(pstN->u.stNum.dVal, bRound3, pstOut);
    return;
  }
  if (DV_JSON_STR == pstN->eType)
  {
    dv__jser_py_str(pstN->u.pcStr, pstN->uStrLen, pstOut);
    return;
  }
  if (DV_JSON_ARR == pstN->eType)
  {
    (void)dv_sb_append_ch(pstOut, '[');
    for (uI = 0u; uI < pstN->u.stArr.uLen; uI++)
    {
      if (uI > 0u)
      {
        (void)dv_sb_append(pstOut, ", ");
      }
      dv__jser_py_node(pstN->u.stArr.ppstItems[uI], bRound3, pstOut);
    }
    (void)dv_sb_append_ch(pstOut, ']');
    return;
  }
  if (DV_JSON_OBJ == pstN->eType)
  {
    size_t uLen = pstN->u.stObj.uLen;
    (void)dv_sb_append_ch(pstOut, '{');
    if ((uLen > 1u) && (DM_TRUE == dv__jser_py_obj_sorted(pstN, bRound3, pstOut)))
    {
      (void)dv_sb_append_ch(pstOut, '}');
      return;
    }
    for (uI = 0u; uI < uLen; uI++)
    {
      if (uI > 0u)
      {
        (void)dv_sb_append(pstOut, ", ");
      }
      dv__jser_py_str(pstN->u.stObj.pstItems[uI].pcKey, strlen(pstN->u.stObj.pstItems[uI].pcKey),
                      pstOut);
      (void)dv_sb_append(pstOut, ": ");
      dv__jser_py_node(pstN->u.stObj.pstItems[uI].pstVal, bRound3, pstOut);
    }
    (void)dv_sb_append_ch(pstOut, '}');
  }
  return;
}

dv_err_code_et dv_json_serialize_py(dm_in const dv_json_st *pstNode, dm_in bool_t bRoundSegFloats,
                                    dm_out dv_sb_st *pstOut)
{
  dv_sb_clear(pstOut);
  dv__jser_py_node(pstNode, bRoundSegFloats, pstOut);
  return DV_ERR_OK;
}

/* ==========================================================================
 * 4. 便捷读写助手
 * ========================================================================== */

const char *dv_jget_str(dm_in const dv_json_st *pstObj, dm_in const char *pcKey)
{
  const dv_json_st *pstV = dv_json_obj_get(pstObj, pcKey);
  return ((NULL != pstV) && (DV_JSON_STR == pstV->eType)) ? pstV->u.pcStr : NULL;
}

bool_t dv_jget_bool(dm_in const dv_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bDef)
{
  const dv_json_st *pstV = dv_json_obj_get(pstObj, pcKey);
  return ((NULL != pstV) && (DV_JSON_BOOL == pstV->eType)) ? pstV->u.bVal : bDef;
}

bool_t dv_jget_num(dm_in const dv_json_st *pstObj, dm_in const char *pcKey, dm_out double *pdOut)
{
  const dv_json_st *pstV = dv_json_obj_get(pstObj, pcKey);
  if ((NULL == pstV) || ((DV_JSON_INT != pstV->eType) && (DV_JSON_FLOAT != pstV->eType)))
  {
    return DM_FALSE;
  }
  *pdOut = pstV->u.stNum.dVal;
  return DM_TRUE;
}

bool_t dv_jget_i64(dm_in const dv_json_st *pstObj, dm_in const char *pcKey, dm_out int64 *pi64Out)
{
  const dv_json_st *pstV = dv_json_obj_get(pstObj, pcKey);
  if ((NULL == pstV) || (DV_JSON_INT != pstV->eType))
  {
    return DM_FALSE;
  }
  *pi64Out = pstV->u.stNum.i64Val;
  return DM_TRUE;
}

void dv_jset_str(dm_io dv_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal)
{
  (void)dv_json_obj_set(pstObj, pcKey, dv_json_new_str((NULL != pcVal) ? pcVal : ""));
  return;
}

void dv_jset_int(dm_io dv_json_st *pstObj, dm_in const char *pcKey, dm_in int64 i64Val)
{
  (void)dv_json_obj_set(pstObj, pcKey, dv_json_new_int(i64Val));
  return;
}

void dv_jset_num(dm_io dv_json_st *pstObj, dm_in const char *pcKey, dm_in double dVal)
{
  (void)dv_json_obj_set(pstObj, pcKey, dv_json_new_float(dVal));
  return;
}

void dv_jset_bool(dm_io dv_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bVal)
{
  (void)dv_json_obj_set(pstObj, pcKey, dv_json_new_bool(bVal));
  return;
}
