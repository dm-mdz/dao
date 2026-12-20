/**
 ******************************************************************************
 * @file    dc_json.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   RFC 8259 JSON DOM/解析/序列化 + 声明式表驱动字段提取与响应打包助手。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm.h>
#include <dm/json.h>

#include <math.h>   /* isfinite */
#include <string.h> /* strlen / strcmp */

/* ==========================================================================
 * 1. DOM 构造、克隆与释放
 * ========================================================================== */

static dc_json_st *dc__json_alloc(dm_in dc_json_type_et eType)
{
  dc_json_st *pstV = (dc_json_st *)dc_mem_calloc(1u, sizeof(dc_json_st), DC_MEM_TAG_JSON);

  if (NULL != pstV)
  {
    pstV->eType = eType;
  }
  return pstV;
}

dc_json_st *dc_json_new_null(void)
{
  return dc__json_alloc(DC_JSON_NULL);
}

dc_json_st *dc_json_new_bool(dm_in bool_t bVal)
{
  dc_json_st *pstV = dc__json_alloc(DC_JSON_BOOL);

  if (NULL != pstV)
  {
    pstV->u.bVal = bVal ? DM_TRUE : DM_FALSE;
  }
  return pstV;
}

dc_json_st *dc_json_new_int(dm_in int64 i64Val)
{
  dc_json_st *pstV = dc__json_alloc(DC_JSON_INT);

  if (NULL != pstV)
  {
    pstV->u.i64Val = i64Val;
  }
  return pstV;
}

dc_json_st *dc_json_new_double(dm_in double dVal)
{
  dc_json_st *pstV = dc__json_alloc(DC_JSON_DOUBLE);

  if (NULL != pstV)
  {
    pstV->u.dVal = dVal;
  }
  return pstV;
}

dc_json_st *dc_json_new_str_n(dm_in const char *pcStr, dm_in size_t uLen)
{
  dc_json_st *pstV = dc__json_alloc(DC_JSON_STR);

  if (NULL == pstV)
  {
    return NULL;
  }
  pstV->u.stStr.pcData = dc_strndup(pcStr, uLen, DC_MEM_TAG_JSON);
  if (NULL == pstV->u.stStr.pcData)
  {
    dc_mem_free(pstV);
    return NULL;
  }
  pstV->u.stStr.uLen = uLen;
  return pstV;
}

dc_json_st *dc_json_new_str(dm_in const char *pcStr)
{
  return dc_json_new_str_n((NULL != pcStr) ? pcStr : "", (NULL != pcStr) ? strlen(pcStr) : 0u);
}

dc_json_st *dc_json_new_arr(void)
{
  return dc__json_alloc(DC_JSON_ARR);
}

dc_json_st *dc_json_new_obj(void)
{
  return dc__json_alloc(DC_JSON_OBJ);
}

void dc_json_free(dm_io dc_json_st *pstVal)
{
  size_t uIdx = 0u;

  if (NULL == pstVal)
  {
    return;
  }
  if (DC_JSON_STR == pstVal->eType)
  {
    dc_mem_free(pstVal->u.stStr.pcData);
  }
  else if (DC_JSON_ARR == pstVal->eType)
  {
    for (uIdx = 0u; uIdx < pstVal->u.stArr.uLen; uIdx++)
    {
      dc_json_free(pstVal->u.stArr.ppstItems[uIdx]);
    }
    dc_mem_free(pstVal->u.stArr.ppstItems);
  }
  else if (DC_JSON_OBJ == pstVal->eType)
  {
    for (uIdx = 0u; uIdx < pstVal->u.stObj.uLen; uIdx++)
    {
      dc_mem_free(pstVal->u.stObj.pstPairs[uIdx].pcKey);
      dc_json_free(pstVal->u.stObj.pstPairs[uIdx].pstVal);
    }
    dc_mem_free(pstVal->u.stObj.pstPairs);
  }
  dc_mem_free(pstVal);
  return;
}

dc_json_st *dc_json_clone(dm_in const dc_json_st *pstSrc)
{
  size_t uIdx = 0u;
  dc_json_st *pstCopy = NULL;

  if (NULL == pstSrc)
  {
    return NULL;
  }
  switch (pstSrc->eType)
  {
  case DC_JSON_NULL:
    return dc_json_new_null();
  case DC_JSON_BOOL:
    return dc_json_new_bool(pstSrc->u.bVal);
  case DC_JSON_INT:
    return dc_json_new_int(pstSrc->u.i64Val);
  case DC_JSON_DOUBLE:
    return dc_json_new_double(pstSrc->u.dVal);
  case DC_JSON_STR:
    return dc_json_new_str_n(pstSrc->u.stStr.pcData, pstSrc->u.stStr.uLen);
  case DC_JSON_ARR:
    pstCopy = dc_json_new_arr();
    for (uIdx = 0u; (NULL != pstCopy) && (uIdx < pstSrc->u.stArr.uLen); uIdx++)
    {
      (void)dc_json_arr_push(pstCopy, dc_json_clone(pstSrc->u.stArr.ppstItems[uIdx]));
    }
    return pstCopy;
  case DC_JSON_OBJ:
    pstCopy = dc_json_new_obj();
    for (uIdx = 0u; (NULL != pstCopy) && (uIdx < pstSrc->u.stObj.uLen); uIdx++)
    {
      (void)dc_json_obj_set(pstCopy, pstSrc->u.stObj.pstPairs[uIdx].pcKey,
                            dc_json_clone(pstSrc->u.stObj.pstPairs[uIdx].pstVal));
    }
    return pstCopy;
  default:
    return NULL;
  }
}

dc_err_code_et dc_json_arr_push(dm_io dc_json_st *pstArr, dm_in dc_json_st *pstItem)
{
  if ((NULL == pstArr) || (DC_JSON_ARR != pstArr->eType) || (NULL == pstItem))
  {
    dc_json_free(pstItem);
    return DC_ERR_ARGS;
  }
  if (pstArr->u.stArr.uLen >= pstArr->u.stArr.uCap)
  {
    size_t uCap = (0u == pstArr->u.stArr.uCap) ? 8u : (pstArr->u.stArr.uCap * 2u);
    dc_json_st **ppstNew = (dc_json_st **)dc_mem_realloc(
        pstArr->u.stArr.ppstItems, uCap * sizeof(dc_json_st *), DC_MEM_TAG_JSON);
    if (NULL == ppstNew)
    {
      dc_json_free(pstItem);
      return DC_ERR_IO;
    }
    pstArr->u.stArr.ppstItems = ppstNew;
    pstArr->u.stArr.uCap = uCap;
  }
  pstArr->u.stArr.ppstItems[pstArr->u.stArr.uLen++] = pstItem;
  return DC_ERR_OK;
}

dc_err_code_et dc_json_obj_set(dm_io dc_json_st *pstObj, dm_in const char *pcKey,
                               dm_in dc_json_st *pstVal)
{
  size_t uIdx = 0u;
  char *pcKeyCopy = NULL;

  if ((NULL == pstObj) || (DC_JSON_OBJ != pstObj->eType) || (NULL == pcKey) || (NULL == pstVal))
  {
    dc_json_free(pstVal);
    return DC_ERR_ARGS;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    if (0 == strcmp(pstObj->u.stObj.pstPairs[uIdx].pcKey, pcKey))
    {
      dc_json_free(pstObj->u.stObj.pstPairs[uIdx].pstVal);
      pstObj->u.stObj.pstPairs[uIdx].pstVal = pstVal;
      return DC_ERR_OK;
    }
  }
  if (pstObj->u.stObj.uLen >= pstObj->u.stObj.uCap)
  {
    size_t uCap = (0u == pstObj->u.stObj.uCap) ? 8u : (pstObj->u.stObj.uCap * 2u);
    dc_json_kv_st *pstNew = (dc_json_kv_st *)dc_mem_realloc(
        pstObj->u.stObj.pstPairs, uCap * sizeof(dc_json_kv_st), DC_MEM_TAG_JSON);
    if (NULL == pstNew)
    {
      dc_json_free(pstVal);
      return DC_ERR_IO;
    }
    pstObj->u.stObj.pstPairs = pstNew;
    pstObj->u.stObj.uCap = uCap;
  }
  pcKeyCopy = dc_strdup(pcKey, DC_MEM_TAG_JSON);
  if (NULL == pcKeyCopy)
  {
    dc_json_free(pstVal);
    return DC_ERR_IO;
  }
  pstObj->u.stObj.pstPairs[pstObj->u.stObj.uLen].pcKey = pcKeyCopy;
  pstObj->u.stObj.pstPairs[pstObj->u.stObj.uLen].pstVal = pstVal;
  pstObj->u.stObj.uLen++;
  return DC_ERR_OK;
}

const dc_json_st *dc_json_obj_get(dm_in const dc_json_st *pstObj, dm_in const char *pcKey)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DC_JSON_OBJ != pstObj->eType) || (NULL == pcKey))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    if (0 == strcmp(pstObj->u.stObj.pstPairs[uIdx].pcKey, pcKey))
    {
      return pstObj->u.stObj.pstPairs[uIdx].pstVal;
    }
  }
  return NULL;
}

/* ==========================================================================
 * 2. JSON 解析（底层托管给 DM v3.5.3 dm_ext_json / yyjson，递归深度上限 64）
 * ========================================================================== */

#define DC__JSON_MAX_BYTES ((size_t)32u * 1024u * 1024u)

static dc_err_code_et dc__json_from_dm(dm_in const dm_json_val_t *pstVal, dm_in uint32 u32Depth,
                                       dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  dm_json_type_et eType = dm_json_val_type(pstVal);

  *ppstOut = NULL;
  switch (eType)
  {
  case DM_JSON_NULL:
    *ppstOut = dc_json_new_null();
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  case DM_JSON_BOOL:
  {
    bool_t bV = DM_FALSE;
    (void)dm_json_val_bool(pstVal, &bV);
    *ppstOut = dc_json_new_bool(bV);
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  }
  case DM_JSON_INT:
  {
    int64 i64V = 0;
    (void)dm_json_val_int(pstVal, &i64V);
    *ppstOut = dc_json_new_int(i64V);
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  }
  case DM_JSON_UINT:
  {
    int64 i64V = 0;
    if (DM_TRUE == dm_json_val_int(pstVal, &i64V))
    {
      *ppstOut = dc_json_new_int(i64V);
      return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
    }
    {
      double dV = 0.0;
      if ((DM_FALSE == dm_json_val_double(pstVal, &dV)) || (0 == isfinite(dV)))
      {
        return dc_err_set(pstErr, DC_ERR_ARGS, "JSON number out of range");
      }
      *ppstOut = dc_json_new_double(dV);
      return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
    }
  }
  case DM_JSON_REAL:
  {
    double dV = 0.0;
    if ((DM_FALSE == dm_json_val_double(pstVal, &dV)) || (0 == isfinite(dV)))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "JSON number out of range");
    }
    *ppstOut = dc_json_new_double(dV);
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  }
  case DM_JSON_STR:
  {
    size_t uStrLen = 0u;
    const char *pcS = dm_json_val_str(pstVal, &uStrLen);
    *ppstOut = dc_json_new_str_n((NULL != pcS) ? pcS : "", uStrLen);
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  }
  case DM_JSON_ARR:
  {
    size_t uLen = 0u;
    size_t uIdx = 0u;
    dc_json_st *pstArr = NULL;

    if (u32Depth >= DC_JSON_MAX_DEPTH)
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "JSON nesting depth exceeded (%u)",
                        DC_JSON_MAX_DEPTH);
    }
    pstArr = dc_json_new_arr();
    if (NULL == pstArr)
    {
      return DC_ERR_IO;
    }
    uLen = dm_json_arr_size(pstVal);
    for (uIdx = 0u; uIdx < uLen; uIdx++)
    {
      dc_json_st *pstItem = NULL;
      dc_err_code_et eRc =
          dc__json_from_dm(dm_json_arr_get(pstVal, uIdx), u32Depth + 1u, &pstItem, pstErr);
      if (DC_ERR_OK != eRc)
      {
        dc_json_free(pstArr);
        return eRc;
      }
      eRc = dc_json_arr_push(pstArr, pstItem);
      if (DC_ERR_OK != eRc)
      {
        dc_json_free(pstArr);
        return eRc;
      }
    }
    *ppstOut = pstArr;
    return DC_ERR_OK;
  }
  case DM_JSON_OBJ:
  {
    dc_json_st *pstObj = NULL;
    dm_json_obj_iter_st stIt;
    const char *pcKey = NULL;
    size_t uKeyLen = 0u;
    const dm_json_val_t *pstChild = NULL;

    if (u32Depth >= DC_JSON_MAX_DEPTH)
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "JSON nesting depth exceeded (%u)",
                        DC_JSON_MAX_DEPTH);
    }
    pstObj = dc_json_new_obj();
    if (NULL == pstObj)
    {
      return DC_ERR_IO;
    }
    dm_json_obj_iter_init(pstVal, &stIt);
    while (DM_TRUE == dm_json_obj_iter_next(&stIt, &pcKey, &uKeyLen, &pstChild))
    {
      dc_json_st *pstItem = NULL;
      dc_err_code_et eRc = dc__json_from_dm(pstChild, u32Depth + 1u, &pstItem, pstErr);
      (void)uKeyLen;
      if (DC_ERR_OK != eRc)
      {
        dc_json_free(pstObj);
        return eRc;
      }
      eRc = dc_json_obj_set(pstObj, (NULL != pcKey) ? pcKey : "", pstItem);
      if (DC_ERR_OK != eRc)
      {
        dc_json_free(pstObj);
        return eRc;
      }
    }
    *ppstOut = pstObj;
    return DC_ERR_OK;
  }
  default:
    return dc_err_set(pstErr, DC_ERR_ARGS, "unsupported JSON value type");
  }
}

dc_err_code_et dc_json_parse(dm_in const char *pcText, dm_in size_t uLen,
                             dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  dm_json_doc_t *pstDoc = NULL;
  dc_json_st *pstRoot = NULL;
  dc_err_code_et eRc = DC_ERR_OK;
  int iDmErr = DM_OK;

  if ((NULL == pcText) || (NULL == ppstOut))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "null JSON input");
  }
  *ppstOut = NULL;
  if ((uLen >= 3u) && (0xEFu == (unsigned char)pcText[0]) &&
      (0xBBu == (unsigned char)pcText[1]) && (0xBFu == (unsigned char)pcText[2]))
  {
    pcText += 3u;
    uLen -= 3u;
  }
  pstDoc = dm_json_read(pcText, uLen, DC__JSON_MAX_BYTES, &iDmErr);
  if (NULL == pstDoc)
  {
    if (DM_OVERFLOW == iDmErr)
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "JSON input exceeds 32 MiB limit");
    }
    if (DM_ALLOC == iDmErr)
    {
      return dc_err_set(pstErr, DC_ERR_IO, "out of memory parsing JSON");
    }
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid JSON input");
  }
  eRc = dc__json_from_dm(dm_json_doc_root(pstDoc), 0u, &pstRoot, pstErr);
  dm_json_doc_free(pstDoc);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  *ppstOut = pstRoot;
  return DC_ERR_OK;
}

/* ==========================================================================
 * 3. JSON 序列化（底层托管给 DM v3.5.3 dm_ext_json / yyjson）
 * ========================================================================== */

static dc_err_code_et dc__json_to_dm(dm_io dm_json_mut_doc_t *pstMut,
                                     dm_in const dc_json_st *pstVal, dm_in uint32 u32Depth,
                                     dm_out dm_json_mut_val_t **ppstOut)
{
  size_t uIdx = 0u;

  *ppstOut = NULL;
  if ((NULL == pstVal) || (DC_JSON_NULL == pstVal->eType))
  {
    *ppstOut = dm_json_mut_null(pstMut);
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  }
  if (DC_JSON_BOOL == pstVal->eType)
  {
    *ppstOut = dm_json_mut_bool(pstMut, pstVal->u.bVal);
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  }
  if (DC_JSON_INT == pstVal->eType)
  {
    *ppstOut = dm_json_mut_int(pstMut, pstVal->u.i64Val);
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  }
  if (DC_JSON_DOUBLE == pstVal->eType)
  {
    *ppstOut = (0 != isfinite(pstVal->u.dVal)) ? dm_json_mut_double(pstMut, pstVal->u.dVal)
                                               : dm_json_mut_null(pstMut);
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  }
  if (DC_JSON_STR == pstVal->eType)
  {
    const char *pcData = (NULL != pstVal->u.stStr.pcData) ? pstVal->u.stStr.pcData : "";
    *ppstOut = dm_json_mut_strn(pstMut, pcData, pstVal->u.stStr.uLen);
    return (NULL != *ppstOut) ? DC_ERR_OK : DC_ERR_IO;
  }
  if (DC_JSON_ARR == pstVal->eType)
  {
    dm_json_mut_val_t *pstArr = NULL;

    if (u32Depth >= DC_JSON_MAX_DEPTH)
    {
      return DC_ERR_ARGS;
    }
    pstArr = dm_json_mut_arr(pstMut);
    if (NULL == pstArr)
    {
      return DC_ERR_IO;
    }
    for (uIdx = 0u; uIdx < pstVal->u.stArr.uLen; uIdx++)
    {
      dm_json_mut_val_t *pstItem = NULL;
      dc_err_code_et eRc =
          dc__json_to_dm(pstMut, pstVal->u.stArr.ppstItems[uIdx], u32Depth + 1u, &pstItem);
      if ((DC_ERR_OK != eRc) || (DM_FALSE == dm_json_mut_arr_add(pstArr, pstItem)))
      {
        return (DC_ERR_OK != eRc) ? eRc : DC_ERR_IO;
      }
    }
    *ppstOut = pstArr;
    return DC_ERR_OK;
  }
  if (DC_JSON_OBJ == pstVal->eType)
  {
    dm_json_mut_val_t *pstObj = NULL;

    if (u32Depth >= DC_JSON_MAX_DEPTH)
    {
      return DC_ERR_ARGS;
    }
    pstObj = dm_json_mut_obj(pstMut);
    if (NULL == pstObj)
    {
      return DC_ERR_IO;
    }
    for (uIdx = 0u; uIdx < pstVal->u.stObj.uLen; uIdx++)
    {
      const dc_json_kv_st *pstKv = &pstVal->u.stObj.pstPairs[uIdx];
      dm_json_mut_val_t *pstItem = NULL;
      dc_err_code_et eRc = dc__json_to_dm(pstMut, pstKv->pstVal, u32Depth + 1u, &pstItem);
      if ((DC_ERR_OK != eRc) ||
          (DM_FALSE == dm_json_mut_obj_put(pstMut, pstObj, pstKv->pcKey, pstItem)))
      {
        return (DC_ERR_OK != eRc) ? eRc : DC_ERR_IO;
      }
    }
    *ppstOut = pstObj;
    return DC_ERR_OK;
  }
  return DC_ERR_ARGS;
}

dc_err_code_et dc_json_serialize(dm_in const dc_json_st *pstVal, dm_in bool_t bPretty,
                                 dm_out dc_sb_st *pstOut)
{
  dm_json_mut_doc_t *pstMut = NULL;
  dm_json_mut_val_t *pstRoot = NULL;
  char *pcText = NULL;
  size_t uOutLen = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if (NULL == pstOut)
  {
    return DC_ERR_ARGS;
  }
  dc_sb_clear(pstOut);
  pstMut = dm_json_mut_new(DM_FALSE);
  if (NULL == pstMut)
  {
    return DC_ERR_IO;
  }
  eRc = dc__json_to_dm(pstMut, pstVal, 0u, &pstRoot);
  if (DC_ERR_OK != eRc)
  {
    dm_json_mut_free(pstMut);
    return eRc;
  }
  dm_json_mut_set_root(pstMut, pstRoot);
  pcText = dm_json_write_opts(
      pstMut, (DM_TRUE == bPretty) ? DM_JSON_WRITE_PRETTY_2SP : DM_JSON_WRITE_COMPACT, &uOutLen);
  if (NULL == pcText)
  {
    dm_json_mut_free(pstMut);
    return DC_ERR_IO;
  }
  eRc = dc_sb_append_n(pstOut, pcText, uOutLen);
  dm_json_free(pcText);
  dm_json_mut_free(pstMut);
  return eRc;
}

/* ==========================================================================
 * 4. 声明式表驱动字段提取（dc_jextract）与紧凑响应打包（dc_jpack）
 * ========================================================================== */

static dc_err_code_et dc__jextract_one(dm_in const dc_json_st *pstObj,
                                       dm_in const dc_jfield_spec_st *pstSp,
                                       dm_out dc_error_st *pstErr)
{
  const dc_json_st *pstV = dc_json_obj_get(pstObj, pstSp->pcKey);
  bool_t bPresent = (NULL != pstV) && (DC_JSON_NULL != pstV->eType);

  switch (pstSp->eType)
  {
  case DC_JF_STR:
    if ((DM_FALSE == bPresent) || (DC_JSON_STR != pstV->eType))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "missing or invalid string field '%s'", pstSp->pcKey);
    }
    if ((pstSp->uMinUtf8 > 0u) && (dc_utf8_trimmed_count(pstV->u.stStr.pcData) < pstSp->uMinUtf8))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "field '%s' requires at least %zu characters",
                        pstSp->pcKey, pstSp->uMinUtf8);
    }
    *(const char **)pstSp->pvOut = pstV->u.stStr.pcData;
    return DC_ERR_OK;
  case DC_JF_OPT_STR:
    if (DM_FALSE == bPresent)
    {
      *(const char **)pstSp->pvOut = NULL;
      return DC_ERR_OK;
    }
    if (DC_JSON_STR != pstV->eType)
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "field '%s' must be a string", pstSp->pcKey);
    }
    *(const char **)pstSp->pvOut = pstV->u.stStr.pcData;
    return DC_ERR_OK;
  case DC_JF_INT:
    if ((DM_FALSE == bPresent) || (DC_JSON_INT != pstV->eType))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "missing or invalid integer field '%s'", pstSp->pcKey);
    }
    *(int64 *)pstSp->pvOut = pstV->u.i64Val;
    return DC_ERR_OK;
  case DC_JF_OPT_INT:
    if (DM_FALSE == bPresent)
    {
      return DC_ERR_OK;
    }
    if (DC_JSON_INT != pstV->eType)
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "field '%s' must be an integer", pstSp->pcKey);
    }
    *(int64 *)pstSp->pvOut = pstV->u.i64Val;
    return DC_ERR_OK;
  case DC_JF_BOOL:
    if ((DM_FALSE == bPresent) || (DC_JSON_BOOL != pstV->eType))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "missing or invalid boolean field '%s'", pstSp->pcKey);
    }
    *(bool_t *)pstSp->pvOut = pstV->u.bVal;
    return DC_ERR_OK;
  case DC_JF_OPT_BOOL:
    if (DM_FALSE == bPresent)
    {
      return DC_ERR_OK;
    }
    if (DC_JSON_BOOL != pstV->eType)
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "field '%s' must be a boolean", pstSp->pcKey);
    }
    *(bool_t *)pstSp->pvOut = pstV->u.bVal;
    return DC_ERR_OK;
  case DC_JF_ARR:
    if ((DM_FALSE == bPresent) || (DC_JSON_ARR != pstV->eType))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "missing or invalid array field '%s'", pstSp->pcKey);
    }
    *(const dc_json_st **)pstSp->pvOut = pstV;
    return DC_ERR_OK;
  case DC_JF_OPT_ARR:
    if (DM_FALSE == bPresent)
    {
      *(const dc_json_st **)pstSp->pvOut = NULL;
      return DC_ERR_OK;
    }
    if (DC_JSON_ARR != pstV->eType)
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "field '%s' must be an array", pstSp->pcKey);
    }
    *(const dc_json_st **)pstSp->pvOut = pstV;
    return DC_ERR_OK;
  case DC_JF_OBJ:
    if ((DM_FALSE == bPresent) || (DC_JSON_OBJ != pstV->eType))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "missing or invalid object field '%s'", pstSp->pcKey);
    }
    *(const dc_json_st **)pstSp->pvOut = pstV;
    return DC_ERR_OK;
  case DC_JF_OPT_OBJ:
    if (DM_FALSE == bPresent)
    {
      *(const dc_json_st **)pstSp->pvOut = NULL;
      return DC_ERR_OK;
    }
    if (DC_JSON_OBJ != pstV->eType)
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "field '%s' must be an object", pstSp->pcKey);
    }
    *(const dc_json_st **)pstSp->pvOut = pstV;
    return DC_ERR_OK;
  default:
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid field spec");
  }
}

dc_err_code_et dc_jextract(dm_in const dc_json_st *pstObj, dm_in const dc_jfield_spec_st *pstSpecs,
                           dm_in size_t uCount, dm_out dc_error_st *pstErr)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DC_JSON_OBJ != pstObj->eType))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "args must be a JSON object");
  }
  for (uIdx = 0u; uIdx < uCount; uIdx++)
  {
    dc_err_code_et eRc = dc__jextract_one(pstObj, &pstSpecs[uIdx], pstErr);
    if (DC_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  return DC_ERR_OK;
}

dc_err_code_et dc_jpack(dm_io dc_json_st *pstObj, dm_in const dc_jpack_field_st *pstFields,
                        dm_in size_t uCount)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DC_JSON_OBJ != pstObj->eType))
  {
    return DC_ERR_ARGS;
  }
  for (uIdx = 0u; uIdx < uCount; uIdx++)
  {
    const dc_jpack_field_st *pstF = &pstFields[uIdx];
    dc_err_code_et eRc = DC_ERR_OK;
    if (DC_JP_STR == pstF->eType)
    {
      eRc = dc_json_obj_set(pstObj, pstF->pcKey, dc_json_new_str(pstF->pcStr));
    }
    else if (DC_JP_OPT_STR == pstF->eType)
    {
      if ((NULL != pstF->pcStr) && ('\0' != pstF->pcStr[0]))
      {
        eRc = dc_json_obj_set(pstObj, pstF->pcKey, dc_json_new_str(pstF->pcStr));
      }
    }
    else if (DC_JP_INT == pstF->eType)
    {
      eRc = dc_json_obj_set(pstObj, pstF->pcKey, dc_json_new_int(pstF->i64Val));
    }
    else if (DC_JP_BOOL == pstF->eType)
    {
      eRc =
          dc_json_obj_set(pstObj, pstF->pcKey, dc_json_new_bool(pstF->i64Val ? DM_TRUE : DM_FALSE));
    }
    else if (DC_JP_OBJ == pstF->eType)
    {
      if (NULL != pstF->pstSub)
      {
        eRc = dc_json_obj_set(pstObj, pstF->pcKey, pstF->pstSub);
      }
    }
    if (DC_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  return DC_ERR_OK;
}

void dc_jset_str(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal)
{
  (void)dc_json_obj_set(pstObj, pcKey, dc_json_new_str(pcVal));
  return;
}

void dc_jset_opt_str(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal)
{
  if ((NULL != pcVal) && ('\0' != pcVal[0]))
  {
    (void)dc_json_obj_set(pstObj, pcKey, dc_json_new_str(pcVal));
  }
  return;
}

void dc_jset_int(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in int64 i64Val)
{
  (void)dc_json_obj_set(pstObj, pcKey, dc_json_new_int(i64Val));
  return;
}

void dc_jset_bool(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bVal)
{
  (void)dc_json_obj_set(pstObj, pcKey, dc_json_new_bool(bVal));
  return;
}

void dc_jset_sv(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in const dc_sv_st *pstSv)
{
  dc_json_st *pstArr = dc_json_new_arr();
  size_t uIdx = 0u;

  if (NULL == pstArr)
  {
    return;
  }
  for (uIdx = 0u; (NULL != pstSv) && (uIdx < pstSv->uLen); uIdx++)
  {
    (void)dc_json_arr_push(pstArr, dc_json_new_str(pstSv->ppcItems[uIdx]));
  }
  (void)dc_json_obj_set(pstObj, pcKey, pstArr);
  return;
}

const char *dc_jget_str(dm_in const dc_json_st *pstObj, dm_in const char *pcKey)
{
  const dc_json_st *pstV = dc_json_obj_get(pstObj, pcKey);

  if ((NULL != pstV) && (DC_JSON_STR == pstV->eType))
  {
    return pstV->u.stStr.pcData;
  }
  return NULL;
}

int64 dc_jget_int(dm_in const dc_json_st *pstObj, dm_in const char *pcKey, dm_in int64 i64Def)
{
  const dc_json_st *pstV = dc_json_obj_get(pstObj, pcKey);

  if ((NULL != pstV) && (DC_JSON_INT == pstV->eType))
  {
    return pstV->u.i64Val;
  }
  return i64Def;
}

bool_t dc_jget_bool(dm_in const dc_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bDef)
{
  const dc_json_st *pstV = dc_json_obj_get(pstObj, pcKey);

  if ((NULL != pstV) && (DC_JSON_BOOL == pstV->eType))
  {
    return pstV->u.bVal;
  }
  return bDef;
}

const char *dc_jget_project(dm_in const dc_json_st *pstObj)
{
  const char *pcProj = dc_jget_str(pstObj, "project_code");

  if ((NULL == pcProj) || ('\0' == pcProj[0]))
  {
    pcProj = dc_jget_str(pstObj, "project");
  }
  return pcProj;
}
