/**
 ******************************************************************************
 * @file    dao_toml.c
 * @author  dao
 * @version 0.2.0
 * @brief   轻量 TOML 解析器与递归表合并（支持
 * [a.b]、[[approval]]/[[evolve.tiers]]/[[search.favorites]]）。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <ctype.h>  /* isalnum / isdigit */
#include <errno.h>  /* errno */
#include <math.h>   /* isfinite */
#include <stdlib.h> /* strtod / strtoll */
#include <string.h> /* memset / strncmp / strcmp */

typedef struct dao__tparser
{
  const char *pcSrc;
  size_t uPos;
  size_t uLine;
  size_t uDepth;
  dao_error_st *pstErr;
} dao__tparser_st;

static dao_json_st *dao__toml_parse_value(dm_io dao__tparser_st *pstP);

/* ==========================================================================
 * 词法与空白/注释跳过
 * ========================================================================== */

static void dao__toml_skip_hspace(dm_io dao__tparser_st *pstP)
{
  while ((' ' == pstP->pcSrc[pstP->uPos]) || ('\t' == pstP->pcSrc[pstP->uPos]))
  {
    pstP->uPos++;
  }
  return;
}

static void dao__toml_skip_line_rest(dm_io dao__tparser_st *pstP)
{
  while (('\0' != pstP->pcSrc[pstP->uPos]) && ('\n' != pstP->pcSrc[pstP->uPos]))
  {
    pstP->uPos++;
  }
  return;
}

static void dao__toml_skip_ws_comments(dm_io dao__tparser_st *pstP)
{
  for (;;)
  {
    char cCh = pstP->pcSrc[pstP->uPos];
    if ((' ' == cCh) || ('\t' == cCh) || ('\r' == cCh))
    {
      pstP->uPos++;
    }
    else if ('\n' == cCh)
    {
      pstP->uPos++;
      pstP->uLine++;
    }
    else if ('#' == cCh)
    {
      dao__toml_skip_line_rest(pstP);
    }
    else
    {
      break;
    }
  }
  return;
}

static bool_t dao__toml_is_bare_key_ch(dm_in unsigned char u8Ch)
{
  return ((0 != isalnum((int)u8Ch)) || ('_' == u8Ch) || ('-' == u8Ch)) ? DM_TRUE : DM_FALSE;
}

/* ==========================================================================
 * 字符串与键解析
 * ========================================================================== */

static bool_t dao__toml_read_hex(dm_io dao__tparser_st *pstP, dm_in size_t uDigits,
                                 dm_out uint32 *pu32Out)
{
  uint32 u32Val = 0u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uDigits; uIdx++)
  {
    char cCh = pstP->pcSrc[pstP->uPos];
    uint32 u32Nib = 0u;
    if ((cCh >= '0') && (cCh <= '9'))
    {
      u32Nib = (uint32)(cCh - '0');
    }
    else if ((cCh >= 'a') && (cCh <= 'f'))
    {
      u32Nib = (uint32)(cCh - 'a' + 10);
    }
    else if ((cCh >= 'A') && (cCh <= 'F'))
    {
      u32Nib = (uint32)(cCh - 'A' + 10);
    }
    else
    {
      return DM_FALSE;
    }
    u32Val = (u32Val << 4u) | u32Nib;
    pstP->uPos++;
  }
  *pu32Out = u32Val;
  return DM_TRUE;
}

static bool_t dao__toml_append_utf8(dm_io dao_sb_st *pstOut, dm_in uint32 u32Cp)
{
  if ((u32Cp > 0x10FFFFu) || ((u32Cp >= 0xD800u) && (u32Cp <= 0xDFFFu)))
  {
    return DM_FALSE;
  }
  if (u32Cp <= 0x7Fu)
  {
    return (DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)u32Cp)) ? DM_TRUE : DM_FALSE;
  }
  if (u32Cp <= 0x7FFu)
  {
    return ((DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)(0xC0u | (u32Cp >> 6u)))) &&
            (DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)(0x80u | (u32Cp & 0x3Fu)))))
               ? DM_TRUE
               : DM_FALSE;
  }
  if (u32Cp <= 0xFFFFu)
  {
    return ((DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)(0xE0u | (u32Cp >> 12u)))) &&
            (DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)(0x80u | ((u32Cp >> 6u) & 0x3Fu)))) &&
            (DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)(0x80u | (u32Cp & 0x3Fu)))))
               ? DM_TRUE
               : DM_FALSE;
  }
  return ((DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)(0xF0u | (u32Cp >> 18u)))) &&
          (DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)(0x80u | ((u32Cp >> 12u) & 0x3Fu)))) &&
          (DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)(0x80u | ((u32Cp >> 6u) & 0x3Fu)))) &&
          (DAO_ERR_OK == dao_sb_append_ch(pstOut, (char)(0x80u | (u32Cp & 0x3Fu)))))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__toml_parse_escape(dm_io dao__tparser_st *pstP, dm_io dao_sb_st *pstOut)
{
  char cEsc = '\0';
  uint32 u32Cp = 0u;

  if ('\0' == pstP->pcSrc[pstP->uPos])
  {
    (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: unterminated escape",
                      pstP->uLine);
    return DM_FALSE;
  }
  cEsc = pstP->pcSrc[pstP->uPos++];
  switch (cEsc)
  {
  case '"':
  case '\\':
    return (DAO_ERR_OK == dao_sb_append_ch(pstOut, cEsc)) ? DM_TRUE : DM_FALSE;
  case 'n':
    return (DAO_ERR_OK == dao_sb_append_ch(pstOut, '\n')) ? DM_TRUE : DM_FALSE;
  case 'r':
    return (DAO_ERR_OK == dao_sb_append_ch(pstOut, '\r')) ? DM_TRUE : DM_FALSE;
  case 't':
    return (DAO_ERR_OK == dao_sb_append_ch(pstOut, '\t')) ? DM_TRUE : DM_FALSE;
  case 'b':
    return (DAO_ERR_OK == dao_sb_append_ch(pstOut, '\b')) ? DM_TRUE : DM_FALSE;
  case 'f':
    return (DAO_ERR_OK == dao_sb_append_ch(pstOut, '\f')) ? DM_TRUE : DM_FALSE;
  case 'u':
  case 'U':
    if ((DM_FALSE == dao__toml_read_hex(pstP, ('u' == cEsc) ? 4u : 8u, &u32Cp)) ||
        (DM_FALSE == dao__toml_append_utf8(pstOut, u32Cp)))
    {
      (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: invalid \\%c unicode escape",
                        pstP->uLine, cEsc);
      return DM_FALSE;
    }
    return DM_TRUE;
  default:
    (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: invalid escape '\\%c'",
                      pstP->uLine, cEsc);
    return DM_FALSE;
  }
}

static bool_t dao__toml_parse_basic_str(dm_io dao__tparser_st *pstP, dm_in bool_t bMultiline,
                                        dm_out dao_sb_st *pstOut)
{
  dao_sb_clear(pstOut);
  pstP->uPos += (DM_TRUE == bMultiline) ? 3u : 1u;
  if ((DM_TRUE == bMultiline) && ('\r' == pstP->pcSrc[pstP->uPos]))
  {
    pstP->uPos++;
  }
  if ((DM_TRUE == bMultiline) && ('\n' == pstP->pcSrc[pstP->uPos]))
  {
    pstP->uPos++;
    pstP->uLine++;
  }

  while ('\0' != pstP->pcSrc[pstP->uPos])
  {
    char cCh = pstP->pcSrc[pstP->uPos];
    if ((DM_TRUE == bMultiline) && (0 == strncmp(pstP->pcSrc + pstP->uPos, "\"\"\"", 3u)))
    {
      pstP->uPos += 3u;
      return DM_TRUE;
    }
    if ((DM_FALSE == bMultiline) && ('"' == cCh))
    {
      pstP->uPos++;
      return DM_TRUE;
    }
    if ((DM_FALSE == bMultiline) && ('\n' == cCh))
    {
      break;
    }
    pstP->uPos++;
    if ('\n' == cCh)
    {
      pstP->uLine++;
      (void)dao_sb_append_ch(pstOut, '\n');
    }
    else if ('\\' == cCh)
    {
      if (DM_FALSE == dao__toml_parse_escape(pstP, pstOut))
      {
        return DM_FALSE;
      }
    }
    else
    {
      (void)dao_sb_append_ch(pstOut, cCh);
    }
  }
  (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: unterminated basic string",
                    pstP->uLine);
  return DM_FALSE;
}

static bool_t dao__toml_parse_literal_str(dm_io dao__tparser_st *pstP, dm_in bool_t bMultiline,
                                          dm_out dao_sb_st *pstOut)
{
  dao_sb_clear(pstOut);
  pstP->uPos += (DM_TRUE == bMultiline) ? 3u : 1u;
  if ((DM_TRUE == bMultiline) && ('\r' == pstP->pcSrc[pstP->uPos]))
  {
    pstP->uPos++;
  }
  if ((DM_TRUE == bMultiline) && ('\n' == pstP->pcSrc[pstP->uPos]))
  {
    pstP->uPos++;
    pstP->uLine++;
  }
  while ('\0' != pstP->pcSrc[pstP->uPos])
  {
    char cCh = pstP->pcSrc[pstP->uPos];
    if ((DM_TRUE == bMultiline) && (0 == strncmp(pstP->pcSrc + pstP->uPos, "'''", 3u)))
    {
      pstP->uPos += 3u;
      return DM_TRUE;
    }
    if ((DM_FALSE == bMultiline) && ('\'' == cCh))
    {
      pstP->uPos++;
      return DM_TRUE;
    }
    if ((DM_FALSE == bMultiline) && ('\n' == cCh))
    {
      break;
    }
    pstP->uPos++;
    if ('\n' == cCh)
    {
      pstP->uLine++;
    }
    (void)dao_sb_append_ch(pstOut, cCh);
  }
  (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: unterminated literal string",
                    pstP->uLine);
  return DM_FALSE;
}

static bool_t dao__toml_parse_key_seg(dm_io dao__tparser_st *pstP, dm_out dao_sb_st *pstOut)
{
  dao__toml_skip_hspace(pstP);
  if ('"' == pstP->pcSrc[pstP->uPos])
  {
    return dao__toml_parse_basic_str(pstP, DM_FALSE, pstOut);
  }
  if ('\'' == pstP->pcSrc[pstP->uPos])
  {
    return dao__toml_parse_literal_str(pstP, DM_FALSE, pstOut);
  }
  dao_sb_clear(pstOut);
  while (DM_TRUE == dao__toml_is_bare_key_ch((unsigned char)pstP->pcSrc[pstP->uPos]))
  {
    (void)dao_sb_append_ch(pstOut, pstP->pcSrc[pstP->uPos++]);
  }
  if (0u == pstOut->uLen)
  {
    (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: expected key", pstP->uLine);
    return DM_FALSE;
  }
  return DM_TRUE;
}

static bool_t dao__toml_parse_dotted_key(dm_io dao__tparser_st *pstP, dm_out dao_sv_st *pstParts)
{
  dao_sb_st stSeg;

  dao_sv_init(pstParts);
  dao_sb_init(&stSeg);
  for (;;)
  {
    if (DM_FALSE == dao__toml_parse_key_seg(pstP, &stSeg))
    {
      dao_sb_free(&stSeg);
      dao_sv_free(pstParts);
      return DM_FALSE;
    }
    (void)dao_sv_push(pstParts, (NULL != stSeg.pcData) ? stSeg.pcData : "");
    dao__toml_skip_hspace(pstP);
    if ('.' == pstP->pcSrc[pstP->uPos])
    {
      pstP->uPos++;
      continue;
    }
    break;
  }
  dao_sb_free(&stSeg);
  return DM_TRUE;
}

/* ==========================================================================
 * 路径导航与值解析
 * ========================================================================== */

static dao_json_st *dao__toml_ensure_table(dm_io dao_json_st *pstRoot,
                                           dm_in const dao_sv_st *pstParts, dm_in size_t uCount,
                                           dm_in dao__tparser_st *pstP)
{
  dao_json_st *pstCur = pstRoot;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uCount; uIdx++)
  {
    const char *pcKey = pstParts->ppcItems[uIdx];
    dao_json_st *pstChild = (dao_json_st *)(uintptr_t)dao_json_obj_get(pstCur, pcKey);

    if (NULL == pstChild)
    {
      pstChild = dao_json_new_obj();
      if ((NULL == pstChild) || (DAO_ERR_OK != dao_json_obj_set(pstCur, pcKey, pstChild)))
      {
        dao_json_free(pstChild);
        return NULL;
      }
      pstCur = pstChild;
    }
    else if (DAO_JSON_OBJ == pstChild->eType)
    {
      pstCur = pstChild;
    }
    else if ((DAO_JSON_ARR == pstChild->eType) && (pstChild->u.stArr.uLen > 0u) &&
             (DAO_JSON_OBJ == pstChild->u.stArr.ppstItems[pstChild->u.stArr.uLen - 1u]->eType))
    {
      pstCur = pstChild->u.stArr.ppstItems[pstChild->u.stArr.uLen - 1u];
    }
    else
    {
      (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: key '%s' is not a table",
                        pstP->uLine, pcKey);
      return NULL;
    }
  }
  return pstCur;
}

static dao_json_st *dao__toml_append_array_table(dm_io dao_json_st *pstRoot,
                                                 dm_in const dao_sv_st *pstParts,
                                                 dm_in dao__tparser_st *pstP)
{
  dao_json_st *pstParent = NULL;
  dao_json_st *pstArr = NULL;
  dao_json_st *pstElem = NULL;
  const char *pcLast = NULL;

  if (0u == pstParts->uLen)
  {
    return NULL;
  }
  pstParent = dao__toml_ensure_table(pstRoot, pstParts, pstParts->uLen - 1u, pstP);
  if (NULL == pstParent)
  {
    return NULL;
  }
  pcLast = pstParts->ppcItems[pstParts->uLen - 1u];
  pstArr = (dao_json_st *)(uintptr_t)dao_json_obj_get(pstParent, pcLast);
  if (NULL == pstArr)
  {
    pstArr = dao_json_new_arr();
    if ((NULL == pstArr) || (DAO_ERR_OK != dao_json_obj_set(pstParent, pcLast, pstArr)))
    {
      dao_json_free(pstArr);
      return NULL;
    }
  }
  else if (DAO_JSON_ARR != pstArr->eType)
  {
    (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: '%s' conflicts with array table",
                      pstP->uLine, pcLast);
    return NULL;
  }
  pstElem = dao_json_new_obj();
  if ((NULL == pstElem) || (DAO_ERR_OK != dao_json_arr_push(pstArr, pstElem)))
  {
    dao_json_free(pstElem);
    return NULL;
  }
  return pstElem;
}

static dao_json_st *dao__toml_parse_array(dm_io dao__tparser_st *pstP)
{
  dao_json_st *pstArr = dao_json_new_arr();

  if (NULL == pstArr)
  {
    return NULL;
  }
  pstP->uPos++;
  for (;;)
  {
    dao_json_st *pstVal = NULL;
    dao__toml_skip_ws_comments(pstP);
    if (']' == pstP->pcSrc[pstP->uPos])
    {
      pstP->uPos++;
      return pstArr;
    }
    pstVal = dao__toml_parse_value(pstP);
    if ((NULL == pstVal) || (DAO_ERR_OK != dao_json_arr_push(pstArr, pstVal)))
    {
      dao_json_free(pstVal);
      dao_json_free(pstArr);
      return NULL;
    }
    dao__toml_skip_ws_comments(pstP);
    if (',' == pstP->pcSrc[pstP->uPos])
    {
      pstP->uPos++;
      continue;
    }
    if (']' == pstP->pcSrc[pstP->uPos])
    {
      pstP->uPos++;
      return pstArr;
    }
    (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: expected ',' or ']'",
                      pstP->uLine);
    dao_json_free(pstArr);
    return NULL;
  }
}

static dao_err_code_et dao__toml_set_unique(dm_io dao_json_st *pstTarget, dm_in const char *pcKey,
                                            dm_in dao_json_st *pstVal, dm_io dao__tparser_st *pstP)
{
  if (NULL != dao_json_obj_get(pstTarget, pcKey))
  {
    return dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: duplicate key '%s'", pstP->uLine,
                       pcKey);
  }
  return dao_json_obj_set(pstTarget, pcKey, pstVal);
}

static dao_json_st *dao__toml_parse_inline_table(dm_io dao__tparser_st *pstP)
{
  dao_json_st *pstObj = dao_json_new_obj();

  if (NULL == pstObj)
  {
    return NULL;
  }
  pstP->uPos++;
  dao__toml_skip_hspace(pstP);
  if ('}' == pstP->pcSrc[pstP->uPos])
  {
    pstP->uPos++;
    return pstObj;
  }
  for (;;)
  {
    dao_sv_st stParts;
    dao_json_st *pstTarget = NULL;
    dao_json_st *pstVal = NULL;

    dao__toml_skip_hspace(pstP);
    if (DM_FALSE == dao__toml_parse_dotted_key(pstP, &stParts))
    {
      break;
    }
    dao__toml_skip_hspace(pstP);
    if ('=' != pstP->pcSrc[pstP->uPos])
    {
      (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: expected '=' in inline table",
                        pstP->uLine);
      dao_sv_free(&stParts);
      break;
    }
    pstP->uPos++;
    dao__toml_skip_hspace(pstP);
    pstVal = dao__toml_parse_value(pstP);
    pstTarget =
        (NULL != pstVal) ? dao__toml_ensure_table(pstObj, &stParts, stParts.uLen - 1u, pstP) : NULL;
    if ((NULL == pstTarget) ||
        (DAO_ERR_OK !=
         dao__toml_set_unique(pstTarget, stParts.ppcItems[stParts.uLen - 1u], pstVal, pstP)))
    {
      dao_json_free(pstVal);
      dao_sv_free(&stParts);
      break;
    }
    dao_sv_free(&stParts);
    dao__toml_skip_hspace(pstP);
    if (',' == pstP->pcSrc[pstP->uPos])
    {
      pstP->uPos++;
      continue;
    }
    if ('}' == pstP->pcSrc[pstP->uPos])
    {
      pstP->uPos++;
      return pstObj;
    }
    (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: expected ',' or '}'",
                      pstP->uLine);
    break;
  }
  dao_json_free(pstObj);
  return NULL;
}

static dao_json_st *dao__toml_parse_scalar(dm_io dao__tparser_st *pstP)
{
  dao_sb_st stRaw;
  bool_t bHasDotOrExp = DM_FALSE;
  char *pcEnd = NULL;
  dao_json_st *pstNode = NULL;

  dao_sb_init(&stRaw);
  while ('\0' != pstP->pcSrc[pstP->uPos])
  {
    char cCh = pstP->pcSrc[pstP->uPos];
    if ((' ' == cCh) || ('\t' == cCh) || ('\r' == cCh) || ('\n' == cCh) || ('#' == cCh) ||
        (',' == cCh) || (']' == cCh) || ('}' == cCh))
    {
      break;
    }
    pstP->uPos++;
    if ('_' != cCh)
    {
      if (('.' == cCh) || ('e' == cCh) || ('E' == cCh))
      {
        bHasDotOrExp = DM_TRUE;
      }
      (void)dao_sb_append_ch(&stRaw, cCh);
    }
  }
  if ((NULL == stRaw.pcData) || (0u == stRaw.uLen))
  {
    (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: expected value", pstP->uLine);
    dao_sb_free(&stRaw);
    return NULL;
  }
  if (0 == strcmp(stRaw.pcData, "true"))
  {
    pstNode = dao_json_new_bool(DM_TRUE);
  }
  else if (0 == strcmp(stRaw.pcData, "false"))
  {
    pstNode = dao_json_new_bool(DM_FALSE);
  }
  else if (DM_FALSE == bHasDotOrExp)
  {
    long long llVal = 0;
    errno = 0;
    llVal = strtoll(stRaw.pcData, &pcEnd, 0);
    if ((0 == errno) && (NULL != pcEnd) && ('\0' == *pcEnd))
    {
      pstNode = dao_json_new_int((int64)llVal);
    }
  }
  else
  {
    double dVal = 0.0;
    errno = 0;
    dVal = strtod(stRaw.pcData, &pcEnd);
    if ((0 == errno) && (NULL != pcEnd) && ('\0' == *pcEnd) && (0 != isfinite(dVal)))
    {
      pstNode = dao_json_new_num(dVal);
    }
  }
  if (NULL == pstNode)
  {
    (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: invalid literal '%s'",
                      pstP->uLine, stRaw.pcData);
  }
  dao_sb_free(&stRaw);
  return pstNode;
}

static dao_json_st *dao__toml_parse_value(dm_io dao__tparser_st *pstP)
{
  char cCh = '\0';
  dao_sb_st stBuf;
  dao_json_st *pstNode = NULL;

  dao__toml_skip_hspace(pstP);
  cCh = pstP->pcSrc[pstP->uPos];
  if ('"' == cCh)
  {
    bool_t bMl = (0 == strncmp(pstP->pcSrc + pstP->uPos, "\"\"\"", 3u)) ? DM_TRUE : DM_FALSE;
    dao_sb_init(&stBuf);
    if (DM_TRUE == dao__toml_parse_basic_str(pstP, bMl, &stBuf))
    {
      pstNode = dao_json_new_str((NULL != stBuf.pcData) ? stBuf.pcData : "");
    }
    dao_sb_free(&stBuf);
    return pstNode;
  }
  if ('\'' == cCh)
  {
    bool_t bMl = (0 == strncmp(pstP->pcSrc + pstP->uPos, "'''", 3u)) ? DM_TRUE : DM_FALSE;
    dao_sb_init(&stBuf);
    if (DM_TRUE == dao__toml_parse_literal_str(pstP, bMl, &stBuf))
    {
      pstNode = dao_json_new_str((NULL != stBuf.pcData) ? stBuf.pcData : "");
    }
    dao_sb_free(&stBuf);
    return pstNode;
  }
  if (('[' == cCh) || ('{' == cCh))
  {
    if (pstP->uDepth >= DAO_JSON_MAX_DEPTH)
    {
      (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: nesting too deep", pstP->uLine);
      return NULL;
    }
    pstP->uDepth++;
    pstNode = ('[' == cCh) ? dao__toml_parse_array(pstP) : dao__toml_parse_inline_table(pstP);
    pstP->uDepth--;
    return pstNode;
  }
  return dao__toml_parse_scalar(pstP);
}

static bool_t dao__toml_expect_eol(dm_io dao__tparser_st *pstP)
{
  dao__toml_skip_hspace(pstP);
  if ('#' == pstP->pcSrc[pstP->uPos])
  {
    dao__toml_skip_line_rest(pstP);
  }
  if ('\r' == pstP->pcSrc[pstP->uPos])
  {
    pstP->uPos++;
  }
  if ('\n' == pstP->pcSrc[pstP->uPos])
  {
    pstP->uPos++;
    pstP->uLine++;
    return DM_TRUE;
  }
  if ('\0' == pstP->pcSrc[pstP->uPos])
  {
    return DM_TRUE;
  }
  (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: unexpected trailing token",
                    pstP->uLine);
  return DM_FALSE;
}

static dao_json_st *dao__toml_parse_header(dm_io dao__tparser_st *pstP, dm_io dao_json_st *pstRoot)
{
  bool_t bArrayTable = DM_FALSE;
  dao_sv_st stParts;
  dao_json_st *pstTarget = NULL;

  pstP->uPos++;
  if ('[' == pstP->pcSrc[pstP->uPos])
  {
    bArrayTable = DM_TRUE;
    pstP->uPos++;
  }
  if (DM_FALSE == dao__toml_parse_dotted_key(pstP, &stParts))
  {
    return NULL;
  }
  dao__toml_skip_hspace(pstP);
  if (DM_TRUE == bArrayTable)
  {
    if (0 != strncmp(pstP->pcSrc + pstP->uPos, "]]", 2u))
    {
      (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: expected ']]'", pstP->uLine);
      dao_sv_free(&stParts);
      return NULL;
    }
    pstP->uPos += 2u;
    pstTarget = dao__toml_append_array_table(pstRoot, &stParts, pstP);
  }
  else
  {
    if (']' != pstP->pcSrc[pstP->uPos])
    {
      (void)dao_err_set(pstP->pstErr, DAO_ERR_ARGS, "TOML line %zu: expected ']'", pstP->uLine);
      dao_sv_free(&stParts);
      return NULL;
    }
    pstP->uPos++;
    pstTarget = dao__toml_ensure_table(pstRoot, &stParts, stParts.uLen, pstP);
  }
  dao_sv_free(&stParts);
  if ((NULL == pstTarget) || (DM_FALSE == dao__toml_expect_eol(pstP)))
  {
    return NULL;
  }
  return pstTarget;
}

dao_err_code_et dao_toml_parse(dm_in const char *pcText, dm_out dao_json_st **ppstOut,
                               dm_out dao_error_st *pstErr)
{
  const unsigned char *pu8 = NULL;
  dao__tparser_st stP;
  dao_json_st *pstRoot = NULL;
  dao_json_st *pstCur = NULL;

  if (NULL != ppstOut)
  {
    *ppstOut = NULL;
  }
  if ((NULL == pcText) || (NULL == ppstOut))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "TOML input is NULL");
  }
  pu8 = (const unsigned char *)pcText;
  if ((0xEFu == pu8[0]) && (0xBBu == pu8[1]) && (0xBFu == pu8[2]))
  {
    pcText += 3u;
  }
  pstRoot = dao_json_new_obj();
  if (NULL == pstRoot)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  memset(&stP, 0, sizeof(stP));
  stP.pcSrc = pcText;
  stP.uLine = 1u;
  stP.pstErr = pstErr;
  pstCur = pstRoot;

  for (;;)
  {
    dao__toml_skip_ws_comments(&stP);
    if ('\0' == stP.pcSrc[stP.uPos])
    {
      *ppstOut = pstRoot;
      return DAO_ERR_OK;
    }
    if ('[' == stP.pcSrc[stP.uPos])
    {
      pstCur = dao__toml_parse_header(&stP, pstRoot);
      if (NULL == pstCur)
      {
        break;
      }
      continue;
    }
    {
      dao_sv_st stParts;
      dao_json_st *pstTarget = NULL;
      dao_json_st *pstVal = NULL;

      if (DM_FALSE == dao__toml_parse_dotted_key(&stP, &stParts))
      {
        break;
      }
      dao__toml_skip_hspace(&stP);
      if ('=' != stP.pcSrc[stP.uPos])
      {
        (void)dao_err_set(pstErr, DAO_ERR_ARGS, "TOML line %zu: expected '=' after key", stP.uLine);
        dao_sv_free(&stParts);
        break;
      }
      stP.uPos++;
      pstVal = dao__toml_parse_value(&stP);
      pstTarget = (NULL != pstVal)
                      ? dao__toml_ensure_table(pstCur, &stParts, stParts.uLen - 1u, &stP)
                      : NULL;
      if ((NULL == pstTarget) ||
          (DAO_ERR_OK !=
           dao__toml_set_unique(pstTarget, stParts.ppcItems[stParts.uLen - 1u], pstVal, &stP)))
      {
        dao_json_free(pstVal);
        dao_sv_free(&stParts);
        break;
      }
      dao_sv_free(&stParts);
      if (DM_FALSE == dao__toml_expect_eol(&stP))
      {
        break;
      }
    }
  }
  dao_json_free(pstRoot);
  return ((NULL != pstErr) && (DAO_ERR_OK != pstErr->eCode)) ? pstErr->eCode : DAO_ERR_ARGS;
}

/* ==========================================================================
 * 递归深拷贝与表合并
 * ========================================================================== */

static dao_json_st *dao__json_clone(dm_in const dao_json_st *pstSrc)
{
  dao_json_st *pstDst = NULL;
  size_t uIdx = 0u;

  if (NULL == pstSrc)
  {
    return dao_json_new_null();
  }
  switch (pstSrc->eType)
  {
  case DAO_JSON_NULL:
    return dao_json_new_null();
  case DAO_JSON_BOOL:
    return dao_json_new_bool(pstSrc->u.bVal);
  case DAO_JSON_INT:
    return dao_json_new_int(pstSrc->u.i64Val);
  case DAO_JSON_NUM:
    return dao_json_new_num(pstSrc->u.dVal);
  case DAO_JSON_STR:
    return dao_json_new_str(pstSrc->u.pcStr);
  case DAO_JSON_ARR:
    pstDst = dao_json_new_arr();
    for (uIdx = 0u; (NULL != pstDst) && (uIdx < pstSrc->u.stArr.uLen); uIdx++)
    {
      dao_json_st *pstC = dao__json_clone(pstSrc->u.stArr.ppstItems[uIdx]);
      if ((NULL == pstC) || (DAO_ERR_OK != dao_json_arr_push(pstDst, pstC)))
      {
        dao_json_free(pstC);
        dao_json_free(pstDst);
        return NULL;
      }
    }
    return pstDst;
  case DAO_JSON_OBJ:
    pstDst = dao_json_new_obj();
    for (uIdx = 0u; (NULL != pstDst) && (uIdx < pstSrc->u.stObj.uLen); uIdx++)
    {
      dao_json_st *pstC = dao__json_clone(pstSrc->u.stObj.pstItems[uIdx].pstVal);
      if ((NULL == pstC) ||
          (DAO_ERR_OK != dao_json_obj_set(pstDst, pstSrc->u.stObj.pstItems[uIdx].pcKey, pstC)))
      {
        dao_json_free(pstC);
        dao_json_free(pstDst);
        return NULL;
      }
    }
    return pstDst;
  default:
    return NULL;
  }
}

dao_err_code_et dao_toml_merge(dm_io dao_json_st *pstBase, dm_in const dao_json_st *pstOverlay)
{
  size_t uIdx = 0u;

  if ((NULL == pstBase) || (NULL == pstOverlay) || (DAO_JSON_OBJ != pstBase->eType) ||
      (DAO_JSON_OBJ != pstOverlay->eType))
  {
    return DAO_ERR_ARGS;
  }
  for (uIdx = 0u; uIdx < pstOverlay->u.stObj.uLen; uIdx++)
  {
    const char *pcKey = pstOverlay->u.stObj.pstItems[uIdx].pcKey;
    const dao_json_st *pstOvVal = pstOverlay->u.stObj.pstItems[uIdx].pstVal;
    dao_json_st *pstExisting = (dao_json_st *)(uintptr_t)dao_json_obj_get(pstBase, pcKey);

    if ((NULL != pstExisting) && (DAO_JSON_OBJ == pstExisting->eType) &&
        (DAO_JSON_OBJ == pstOvVal->eType))
    {
      dao_err_code_et eRc = dao_toml_merge(pstExisting, pstOvVal);
      if (DAO_ERR_OK != eRc)
      {
        return eRc;
      }
    }
    else
    {
      dao_json_st *pstCopy = dao__json_clone(pstOvVal);
      if ((NULL == pstCopy) || (DAO_ERR_OK != dao_json_obj_set(pstBase, pcKey, pstCopy)))
      {
        dao_json_free(pstCopy);
        return DAO_ERR_IO;
      }
    }
  }
  return DAO_ERR_OK;
}
