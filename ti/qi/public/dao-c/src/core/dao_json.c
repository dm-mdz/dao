/**
 ******************************************************************************
 * @file    dao_json.c
 * @author  dao
 * @version 0.2.0
 * @brief   RFC 8259 JSON DOM 薄外立面（解析与序列化 100% 委托 DM v3.5.3 dm_ext_json，最大深度 64）。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/json.h>

#include <math.h>   /* isfinite */
#include <string.h> /* strcmp / strlen */

#define DAO__JSON_MAX_BYTES ((size_t)32u * 1024u * 1024u)

/* ==========================================================================
 * DOM 节点构造与释放（统一 DAO_MEM_TAG_JSON）
 * ========================================================================== */

static dao_json_st *dao__json_alloc(dm_in dao_json_type_et eType)
{
  dao_json_st *pstNode = (dao_json_st *)dao_mem_calloc(1u, sizeof(dao_json_st), DAO_MEM_TAG_JSON);
  if (NULL != pstNode)
  {
    pstNode->eType = eType;
  }
  return pstNode;
}

dao_json_st *dao_json_new_null(void)
{
  return dao__json_alloc(DAO_JSON_NULL);
}

dao_json_st *dao_json_new_bool(dm_in bool_t bVal)
{
  dao_json_st *pstNode = dao__json_alloc(DAO_JSON_BOOL);
  if (NULL != pstNode)
  {
    pstNode->u.bVal = (DM_FALSE != bVal) ? DM_TRUE : DM_FALSE;
  }
  return pstNode;
}

dao_json_st *dao_json_new_int(dm_in int64 i64Val)
{
  dao_json_st *pstNode = dao__json_alloc(DAO_JSON_INT);
  if (NULL != pstNode)
  {
    pstNode->u.i64Val = i64Val;
  }
  return pstNode;
}

dao_json_st *dao_json_new_num(dm_in double dVal)
{
  dao_json_st *pstNode = dao__json_alloc(DAO_JSON_NUM);
  if (NULL != pstNode)
  {
    pstNode->u.dVal = dVal;
  }
  return pstNode;
}

static dao_json_st *dao__json_new_str_n(dm_in const char *pcStr, dm_in size_t uLen)
{
  dao_json_st *pstNode = dao__json_alloc(DAO_JSON_STR);
  char *pcCopy = NULL;

  if (NULL == pstNode)
  {
    return NULL;
  }
  pcCopy = dao_strndup_tag((NULL != pcStr) ? pcStr : "", uLen, DAO_MEM_TAG_JSON);
  if (NULL == pcCopy)
  {
    dao_mem_free(pstNode);
    return NULL;
  }
  pstNode->u.pcStr = pcCopy;
  pstNode->uStrLen = uLen;
  return pstNode;
}

dao_json_st *dao_json_new_str(dm_in const char *pcStr)
{
  const char *pcSafe = (NULL != pcStr) ? pcStr : "";
  return dao__json_new_str_n(pcSafe, strlen(pcSafe));
}

dao_json_st *dao_json_new_arr(void)
{
  return dao__json_alloc(DAO_JSON_ARR);
}

dao_json_st *dao_json_new_obj(void)
{
  return dao__json_alloc(DAO_JSON_OBJ);
}

void dao_json_free(dm_io dao_json_st *pstNode)
{
  size_t uIdx = 0u;

  if (NULL == pstNode)
  {
    return;
  }
  if (DAO_JSON_STR == pstNode->eType)
  {
    dao_mem_free(pstNode->u.pcStr);
  }
  else if (DAO_JSON_ARR == pstNode->eType)
  {
    for (uIdx = 0u; uIdx < pstNode->u.stArr.uLen; uIdx++)
    {
      dao_json_free(pstNode->u.stArr.ppstItems[uIdx]);
    }
    dao_mem_free(pstNode->u.stArr.ppstItems);
  }
  else if (DAO_JSON_OBJ == pstNode->eType)
  {
    for (uIdx = 0u; uIdx < pstNode->u.stObj.uLen; uIdx++)
    {
      dao_mem_free(pstNode->u.stObj.pstItems[uIdx].pcKey);
      dao_json_free(pstNode->u.stObj.pstItems[uIdx].pstVal);
    }
    dao_mem_free(pstNode->u.stObj.pstItems);
  }
  dao_mem_free(pstNode);
  return;
}

dao_err_code_et dao_json_arr_push(dm_io dao_json_st *pstArr, dm_in dao_json_st *pstItem)
{
  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType) || (NULL == pstItem))
  {
    return DAO_ERR_ARGS;
  }
  if (pstArr->u.stArr.uLen == pstArr->u.stArr.uCap)
  {
    size_t uNewCap = 0u;
    dao_json_st **ppstNew = NULL;
    if (pstArr->u.stArr.uCap > (SIZE_MAX / 2u / sizeof(dao_json_st *)))
    {
      return DAO_ERR_IO;
    }
    uNewCap = (0u != pstArr->u.stArr.uCap) ? (pstArr->u.stArr.uCap * 2u) : 8u;
    ppstNew = (dao_json_st **)dao_mem_realloc(pstArr->u.stArr.ppstItems,
                                              uNewCap * sizeof(dao_json_st *), DAO_MEM_TAG_JSON);
    if (NULL == ppstNew)
    {
      return DAO_ERR_IO;
    }
    pstArr->u.stArr.ppstItems = ppstNew;
    pstArr->u.stArr.uCap = uNewCap;
  }
  pstArr->u.stArr.ppstItems[pstArr->u.stArr.uLen++] = pstItem;
  return DAO_ERR_OK;
}

dao_err_code_et dao_json_obj_set(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                 dm_in dao_json_st *pstVal)
{
  size_t uIdx = 0u;
  char *pcKeyCopy = NULL;

  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType) || (NULL == pcKey) || (NULL == pstVal))
  {
    return DAO_ERR_ARGS;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    if (0 == strcmp(pstObj->u.stObj.pstItems[uIdx].pcKey, pcKey))
    {
      dao_json_free(pstObj->u.stObj.pstItems[uIdx].pstVal);
      pstObj->u.stObj.pstItems[uIdx].pstVal = pstVal;
      return DAO_ERR_OK;
    }
  }
  if (pstObj->u.stObj.uLen == pstObj->u.stObj.uCap)
  {
    size_t uNewCap = 0u;
    dao_json_member_st *pstNew = NULL;
    if (pstObj->u.stObj.uCap > (SIZE_MAX / 2u / sizeof(dao_json_member_st)))
    {
      return DAO_ERR_IO;
    }
    uNewCap = (0u != pstObj->u.stObj.uCap) ? (pstObj->u.stObj.uCap * 2u) : 8u;
    pstNew = (dao_json_member_st *)dao_mem_realloc(
        pstObj->u.stObj.pstItems, uNewCap * sizeof(dao_json_member_st), DAO_MEM_TAG_JSON);
    if (NULL == pstNew)
    {
      return DAO_ERR_IO;
    }
    pstObj->u.stObj.pstItems = pstNew;
    pstObj->u.stObj.uCap = uNewCap;
  }
  pcKeyCopy = dao_strdup_tag(pcKey, DAO_MEM_TAG_JSON);
  if (NULL == pcKeyCopy)
  {
    return DAO_ERR_IO;
  }
  pstObj->u.stObj.pstItems[pstObj->u.stObj.uLen].pcKey = pcKeyCopy;
  pstObj->u.stObj.pstItems[pstObj->u.stObj.uLen].pstVal = pstVal;
  pstObj->u.stObj.uLen++;
  return DAO_ERR_OK;
}

const dao_json_st *dao_json_obj_get(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType) || (NULL == pcKey))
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
 * RFC 8259 解析（100% 委托 DM v3.5.3 dm_ext_json）
 * ========================================================================== */

static dao_json_st *dao__json_from_dm(dm_in const dm_json_val_t *pstVal, dm_in size_t uDepth,
                                      dm_out dao_error_st *pstErr)
{
  dm_json_type_et eType = dm_json_val_type(pstVal);

  switch (eType)
  {
  case DM_JSON_NULL:
    return dao_json_new_null();
  case DM_JSON_BOOL:
  {
    bool_t bVal = DM_FALSE;
    (void)dm_json_val_bool(pstVal, &bVal);
    return dao_json_new_bool(bVal);
  }
  case DM_JSON_INT:
  {
    int64 i64Val = 0;
    (void)dm_json_val_int(pstVal, &i64Val);
    return dao_json_new_int(i64Val);
  }
  case DM_JSON_UINT:
  {
    int64 i64Val = 0;
    double dVal = 0.0;
    if (DM_TRUE == dm_json_val_int(pstVal, &i64Val))
    {
      return dao_json_new_int(i64Val);
    }
    if ((DM_TRUE == dm_json_val_double(pstVal, &dVal)) && (0 != isfinite(dVal)))
    {
      return dao_json_new_num(dVal);
    }
    (void)dao_err_set(pstErr, DAO_ERR_ARGS, "JSON integer out of range");
    return NULL;
  }
  case DM_JSON_REAL:
  {
    double dVal = 0.0;
    if ((DM_FALSE == dm_json_val_double(pstVal, &dVal)) || (0 == isfinite(dVal)))
    {
      (void)dao_err_set(pstErr, DAO_ERR_ARGS, "JSON number out of range");
      return NULL;
    }
    return dao_json_new_num(dVal);
  }
  case DM_JSON_STR:
  {
    size_t uStrLen = 0u;
    const char *pcStr = dm_json_val_str(pstVal, &uStrLen);
    return dao__json_new_str_n((NULL != pcStr) ? pcStr : "", uStrLen);
  }
  case DM_JSON_ARR:
  {
    dao_json_st *pstArr = NULL;
    size_t uLen = 0u;
    size_t uIdx = 0u;

    if (uDepth >= DAO_JSON_MAX_DEPTH)
    {
      (void)dao_err_set(pstErr, DAO_ERR_ARGS, "JSON nesting exceeds max depth %u",
                        (unsigned)DAO_JSON_MAX_DEPTH);
      return NULL;
    }
    pstArr = dao_json_new_arr();
    if (NULL == pstArr)
    {
      return NULL;
    }
    uLen = dm_json_arr_size(pstVal);
    for (uIdx = 0u; uIdx < uLen; uIdx++)
    {
      const dm_json_val_t *pstElem = dm_json_arr_get(pstVal, uIdx);
      dao_json_st *pstChild = dao__json_from_dm(pstElem, uDepth + 1u, pstErr);
      if ((NULL == pstChild) || (DAO_ERR_OK != dao_json_arr_push(pstArr, pstChild)))
      {
        dao_json_free(pstChild);
        dao_json_free(pstArr);
        return NULL;
      }
    }
    return pstArr;
  }
  case DM_JSON_OBJ:
  {
    dao_json_st *pstObj = NULL;
    dm_json_obj_iter_st stIt;
    const char *pcKey = NULL;
    size_t uKeyLen = 0u;
    const dm_json_val_t *pstChildVal = NULL;

    if (uDepth >= DAO_JSON_MAX_DEPTH)
    {
      (void)dao_err_set(pstErr, DAO_ERR_ARGS, "JSON nesting exceeds max depth %u",
                        (unsigned)DAO_JSON_MAX_DEPTH);
      return NULL;
    }
    pstObj = dao_json_new_obj();
    if (NULL == pstObj)
    {
      return NULL;
    }
    dm_json_obj_iter_init(pstVal, &stIt);
    while (DM_TRUE == dm_json_obj_iter_next(&stIt, &pcKey, &uKeyLen, &pstChildVal))
    {
      dao_json_st *pstChild = dao__json_from_dm(pstChildVal, uDepth + 1u, pstErr);
      (void)uKeyLen;
      if ((NULL == pstChild) ||
          (DAO_ERR_OK != dao_json_obj_set(pstObj, (NULL != pcKey) ? pcKey : "", pstChild)))
      {
        dao_json_free(pstChild);
        dao_json_free(pstObj);
        return NULL;
      }
    }
    return pstObj;
  }
  default:
    (void)dao_err_set(pstErr, DAO_ERR_ARGS, "unsupported JSON value type");
    return NULL;
  }
}

dao_err_code_et dao_json_parse(dm_in const char *pcText, dm_out dao_json_st **ppstOut,
                               dm_out dao_error_st *pstErr)
{
  const unsigned char *pu8 = NULL;
  dm_json_doc_t *pstDoc = NULL;
  dao_json_st *pstNode = NULL;
  int iErr = DM_OK;
  size_t uLen = 0u;

  if (NULL != ppstOut)
  {
    *ppstOut = NULL;
  }
  if ((NULL == pcText) || (NULL == ppstOut))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "JSON input is NULL");
  }
  pu8 = (const unsigned char *)pcText;
  if ((0xEFu == pu8[0]) && (0xBBu == pu8[1]) && (0xBFu == pu8[2]))
  {
    pcText += 3u;
  }
  uLen = strlen(pcText);
  pstDoc = dm_json_read(pcText, uLen, DAO__JSON_MAX_BYTES, &iErr);
  if (NULL == pstDoc)
  {
    if (DM_OVERFLOW == iErr)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "JSON input exceeds max size");
    }
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid JSON syntax");
  }
  pstNode = dao__json_from_dm(dm_json_doc_root(pstDoc), 0u, pstErr);
  dm_json_doc_free(pstDoc);
  if (NULL == pstNode)
  {
    return ((NULL != pstErr) && (DAO_ERR_OK != pstErr->eCode)) ? pstErr->eCode : DAO_ERR_ARGS;
  }
  *ppstOut = pstNode;
  return DAO_ERR_OK;
}

/* ==========================================================================
 * RFC 8259 序列化（100% 委托 DM v3.5.3 dm_ext_json）
 * ========================================================================== */

static dm_json_mut_val_t *dao__json_to_dm(dm_io dm_json_mut_doc_t *pstDoc,
                                          dm_in const dao_json_st *pstNode, dm_in size_t uDepth)
{
  if (NULL == pstNode)
  {
    return dm_json_mut_null(pstDoc);
  }
  switch (pstNode->eType)
  {
  case DAO_JSON_NULL:
    return dm_json_mut_null(pstDoc);
  case DAO_JSON_BOOL:
    return dm_json_mut_bool(pstDoc, pstNode->u.bVal);
  case DAO_JSON_INT:
    return dm_json_mut_int(pstDoc, pstNode->u.i64Val);
  case DAO_JSON_NUM:
    if (0 == isfinite(pstNode->u.dVal))
    {
      return dm_json_mut_null(pstDoc);
    }
    return dm_json_mut_double(pstDoc, pstNode->u.dVal);
  case DAO_JSON_STR:
    return dm_json_mut_strn(pstDoc, (NULL != pstNode->u.pcStr) ? pstNode->u.pcStr : "",
                            pstNode->uStrLen);
  case DAO_JSON_ARR:
  {
    dm_json_mut_val_t *pstArr = NULL;
    size_t uIdx = 0u;

    if (uDepth >= DAO_JSON_MAX_DEPTH)
    {
      return NULL;
    }
    pstArr = dm_json_mut_arr(pstDoc);
    if (NULL == pstArr)
    {
      return NULL;
    }
    for (uIdx = 0u; uIdx < pstNode->u.stArr.uLen; uIdx++)
    {
      dm_json_mut_val_t *pstChild =
          dao__json_to_dm(pstDoc, pstNode->u.stArr.ppstItems[uIdx], uDepth + 1u);
      if ((NULL == pstChild) || (DM_FALSE == dm_json_mut_arr_add(pstArr, pstChild)))
      {
        return NULL;
      }
    }
    return pstArr;
  }
  case DAO_JSON_OBJ:
  {
    dm_json_mut_val_t *pstObj = NULL;
    size_t uIdx = 0u;

    if (uDepth >= DAO_JSON_MAX_DEPTH)
    {
      return NULL;
    }
    pstObj = dm_json_mut_obj(pstDoc);
    if (NULL == pstObj)
    {
      return NULL;
    }
    for (uIdx = 0u; uIdx < pstNode->u.stObj.uLen; uIdx++)
    {
      const char *pcKey = pstNode->u.stObj.pstItems[uIdx].pcKey;
      dm_json_mut_val_t *pstChild =
          dao__json_to_dm(pstDoc, pstNode->u.stObj.pstItems[uIdx].pstVal, uDepth + 1u);
      if ((NULL == pstChild) ||
          (DM_FALSE == dm_json_mut_obj_put(pstDoc, pstObj, (NULL != pcKey) ? pcKey : "", pstChild)))
      {
        return NULL;
      }
    }
    return pstObj;
  }
  default:
    return NULL;
  }
}

dao_err_code_et dao_json_append_str(dm_io dao_sb_st *pstSb, dm_in const char *pcStr)
{
  const char *pcSafe = (NULL != pcStr) ? pcStr : "";
  dm_json_mut_doc_t *pstMut = NULL;
  dm_json_mut_val_t *pstRoot = NULL;
  char *pcOut = NULL;
  size_t uOutLen = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstSb)
  {
    return DAO_ERR_ARGS;
  }
  pstMut = dm_json_mut_new(DM_FALSE);
  if (NULL == pstMut)
  {
    return DAO_ERR_IO;
  }
  pstRoot = dm_json_mut_strn(pstMut, pcSafe, strlen(pcSafe));
  if (NULL == pstRoot)
  {
    dm_json_mut_free(pstMut);
    return DAO_ERR_IO;
  }
  dm_json_mut_set_root(pstMut, pstRoot);
  pcOut = dm_json_write_opts(pstMut, DM_JSON_WRITE_COMPACT, &uOutLen);
  dm_json_mut_free(pstMut);
  if (NULL == pcOut)
  {
    return DAO_ERR_IO;
  }
  eRc = dao_sb_append_n(pstSb, pcOut, uOutLen);
  dm_json_free(pcOut);
  return eRc;
}

dao_err_code_et dao_json_serialize(dm_in const dao_json_st *pstNode, dm_in bool_t bPretty,
                                   dm_out dao_sb_st *pstOut)
{
  dm_json_mut_doc_t *pstMut = NULL;
  dm_json_mut_val_t *pstRoot = NULL;
  uint32 u32Flags = DM_JSON_WRITE_COMPACT;
  char *pcOut = NULL;
  size_t uOutLen = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstOut)
  {
    return DAO_ERR_ARGS;
  }
  dao_sb_clear(pstOut);
  pstMut = dm_json_mut_new(DM_FALSE);
  if (NULL == pstMut)
  {
    return DAO_ERR_IO;
  }
  pstRoot = dao__json_to_dm(pstMut, pstNode, 0u);
  if (NULL == pstRoot)
  {
    dm_json_mut_free(pstMut);
    return DAO_ERR_ARGS;
  }
  dm_json_mut_set_root(pstMut, pstRoot);
  u32Flags = (DM_TRUE == bPretty) ? DM_JSON_WRITE_PRETTY_2SP : DM_JSON_WRITE_COMPACT;
  pcOut = dm_json_write_opts(pstMut, u32Flags, &uOutLen);
  dm_json_mut_free(pstMut);
  if (NULL == pcOut)
  {
    return DAO_ERR_IO;
  }
  eRc = dao_sb_append_n(pstOut, pcOut, uOutLen);
  dm_json_free(pcOut);
  return eRc;
}
