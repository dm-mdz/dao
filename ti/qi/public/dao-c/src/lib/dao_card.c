/**
 ******************************************************************************
 * @file    dao_card.c
 * @author  dao
 * @version 0.2.0
 * @brief   v5 卡片解析（6+6 卡头、mode/context_budget、废弃键容错、8 节顺序）与格式化。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <ctype.h>  /* isdigit / isspace */
#include <stdlib.h> /* strtoul */
#include <stdio.h>  /* snprintf */
#include <string.h> /* memcmp / memcpy / strcmp / strlen */

/* ==========================================================================
 * 枚举元信息与转换
 * ========================================================================== */

const char *dao_layer_zh(dm_in dao_layer_et eLayer)
{
  switch (eLayer)
  {
  case DAO_LAYER_DAO:
    return "\xe9\x81\x93"; /* 道 */
  case DAO_LAYER_FA:
    return "\xe6\xb3\x95"; /* 法 */
  case DAO_LAYER_SHU:
    return "\xe6\x9c\xaf"; /* 术 */
  case DAO_LAYER_QI:
    return "\xe5\x99\xa8"; /* 器 */
  case DAO_LAYER_SHI:
    return "\xe5\x8a\xbf"; /* 势 */
  default:
    return "";
  }
}

const char *dao_layer_dir(dm_in dao_layer_et eLayer)
{
  switch (eLayer)
  {
  case DAO_LAYER_DAO:
    return "dao";
  case DAO_LAYER_FA:
    return "fa";
  case DAO_LAYER_SHU:
    return "shu";
  case DAO_LAYER_QI:
    return "qi";
  case DAO_LAYER_SHI:
    return "shi";
  default:
    return "";
  }
}

dao_layer_et dao_layer_parse(dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return DAO_LAYER_NONE;
  }
  while (('\0' != *pcStr) && (0 != isspace((unsigned char)*pcStr)))
  {
    pcStr++;
  }
  if ((0 == strcmp(pcStr, "dao")) || (0 == strcmp(pcStr, "\xe9\x81\x93")))
  {
    return DAO_LAYER_DAO;
  }
  if ((0 == strcmp(pcStr, "fa")) || (0 == strcmp(pcStr, "\xe6\xb3\x95")))
  {
    return DAO_LAYER_FA;
  }
  if ((0 == strcmp(pcStr, "shu")) || (0 == strcmp(pcStr, "\xe6\x9c\xaf")))
  {
    return DAO_LAYER_SHU;
  }
  if ((0 == strcmp(pcStr, "qi")) || (0 == strcmp(pcStr, "\xe5\x99\xa8")))
  {
    return DAO_LAYER_QI;
  }
  if ((0 == strcmp(pcStr, "shi")) || (0 == strcmp(pcStr, "\xe5\x8a\xbf")))
  {
    return DAO_LAYER_SHI;
  }
  return DAO_LAYER_NONE;
}

bool_t dao_layer_allowed_parent(dm_in dao_layer_et eChild, dm_in dao_layer_et eParent)
{
  switch (eChild)
  {
  case DAO_LAYER_FA:
    return (DAO_LAYER_DAO == eParent) ? DM_TRUE : DM_FALSE;
  case DAO_LAYER_SHU:
    return (DAO_LAYER_FA == eParent) ? DM_TRUE : DM_FALSE;
  case DAO_LAYER_QI:
    /* Bucket A-2: 允许 器 -> 术 | 法 */
    return ((DAO_LAYER_SHU == eParent) || (DAO_LAYER_FA == eParent)) ? DM_TRUE : DM_FALSE;
  case DAO_LAYER_SHI:
    return (DAO_LAYER_SHI == eParent) ? DM_TRUE : DM_FALSE;
  default:
    return DM_FALSE;
  }
}

const char *dao_mode_zh(dm_in dao_mode_et eMode)
{
  return (DAO_MODE_INNOVATIVE == eMode) ? "\xe5\x88\x9b\xe6\x96\xb0" : "\xe5\x9b\xba\xe5\xae\x9a";
}

const char *dao_budget_str(dm_in dao_budget_et eBudget)
{
  switch (eBudget)
  {
  case DAO_BUDGET_S:
    return "S";
  case DAO_BUDGET_M:
    return "M";
  case DAO_BUDGET_L:
    return "L";
  default:
    return "";
  }
}

const char *dao_domain_zh(dm_in uint8 u8Domain)
{
  if (DAO_DOMAIN_TI == u8Domain)
  {
    return "\xe4\xbd\x93"; /* 体 */
  }
  if (DAO_DOMAIN_YONG == u8Domain)
  {
    return "\xe7\x94\xa8"; /* 用 */
  }
  return "3.0";
}

const char *dao_lifecycle_zh(dm_in uint32 u32Life)
{
  switch (u32Life)
  {
  case DAO_LIFE_CANDIDATE:
    return "\xe5\x80\x99\xe9\x80\x89"; /* 候选 */
  case DAO_LIFE_ACTIVE:
    return "\xe5\x9c\xa8\xe7\x94\xa8"; /* 在用 */
  case DAO_LIFE_RETIRED:
    return "\xe9\x80\x80\xe5\xbd\xb9"; /* 退役 */
  default:
    return "";
  }
}

static dao_lifecycle_et dao__parse_lifecycle(dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return DAO_LIFE_NONE;
  }
  if (0 == strcmp(pcStr, "\xe5\x80\x99\xe9\x80\x89"))
  {
    return DAO_LIFE_CANDIDATE;
  }
  if (0 == strcmp(pcStr, "\xe5\x9c\xa8\xe7\x94\xa8"))
  {
    return DAO_LIFE_ACTIVE;
  }
  if (0 == strcmp(pcStr, "\xe9\x80\x80\xe5\xbd\xb9"))
  {
    return DAO_LIFE_RETIRED;
  }
  return DAO_LIFE_NONE;
}

static dao_mode_et dao__parse_mode(dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return DAO_MODE_FIXED;
  }
  /* 兼容 "创新" / "创意" / "innovative" */
  if ((0 == strcmp(pcStr, "\xe5\x88\x9b\xe6\x96\xb0")) ||
      (0 == strcmp(pcStr, "\xe5\x88\x9b\xe6\x84\x8f")) ||
      (0 == dao_strcasecmp(pcStr, "innovative")))
  {
    return DAO_MODE_INNOVATIVE;
  }
  return DAO_MODE_FIXED;
}

static dao_budget_et dao__parse_budget(dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return DAO_BUDGET_NONE;
  }
  if (0 == dao_strcasecmp(pcStr, "S"))
  {
    return DAO_BUDGET_S;
  }
  if (0 == dao_strcasecmp(pcStr, "M"))
  {
    return DAO_BUDGET_M;
  }
  if (0 == dao_strcasecmp(pcStr, "L"))
  {
    return DAO_BUDGET_L;
  }
  return DAO_BUDGET_NONE;
}

void dao_card_free(dm_io dao_card_st *pstCard)
{
  if (NULL == pstCard)
  {
    return;
  }
  dao_mem_free(pstCard->pcId);
  dao_mem_free(pstCard->pcTitle);
  dao_sv_free(&pstCard->stParents);
  dao_sv_free(&pstCard->stUses);
  dao_mem_free(pstCard->pcUseWhen);
  dao_mem_free(pstCard->pcNotWhen);
  dao_sv_free(&pstCard->stProblemTypes);
  dao_sv_free(&pstCard->stPreconditions);
  dao_sv_free(&pstCard->stGates);
  dao_sv_free(&pstCard->stRoles);
  dao_sv_free(&pstCard->stPinCards);
  dao_sv_free(&pstCard->stMustRead);
  dao_mem_free(pstCard->pcSizeExempt);
  dao_mem_free(pstCard->pcPath);
  dao_mem_free(pstCard->pcRelPath);
  dao_sv_free(&pstCard->stSections);
  dao_sv_free(&pstCard->stChecklist);
  dao_sv_free(&pstCard->stUnknownKeys);
  dao_mem_free(pstCard->pcRawFrontmatter);
  dao_mem_free(pstCard->pcBody);
  memset(pstCard, 0, sizeof(*pstCard));
  return;
}

/* ==========================================================================
 * 扁平 YAML 卡头与 8 节正文解析
 * ========================================================================== */

static bool_t dao__is_known_key(dm_in const char *pcKey)
{
  /* 6+6 卡头 + shi 层 context_budget + 容错忽略的废弃键（skip_reason/scope/derived_from）+ 3.0
   * 兼容键 */
  static const char *const s_apcKeys[] = {
      "id",        "layer",       "mode",     "context_budget", "title",         "parent",
      "uses",      "use_when",    "not_when", "problem_types",  "preconditions", "gates",
      "roles",     "pin_cards",   "must_read", "size_exempt",   "lifecycle",     "version",
      "skip_reason", "scope",     "derived_from", "status",     "checked",       "supports",
      "inherits",    "modality_slot"};
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < (sizeof(s_apcKeys) / sizeof(s_apcKeys[0])); uIdx++)
  {
    if (0 == strcmp(pcKey, s_apcKeys[uIdx]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__is_none_mark(dm_in const char *pcStr)
{
  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    return DM_TRUE;
  }
  if ((0 == strcmp(pcStr, "-")) || (0 == strcmp(pcStr, "\xe2\x80\x94")) ||
      (0 == strcmp(pcStr, "\xe2\x80\x94\xe2\x80\x94")) || (0 == strcmp(pcStr, "\xe6\x97\xa0")) ||
      (0 == dao_strcasecmp(pcStr, "none")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static char *dao__trim_unquote(dm_in const char *pcStr, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  while ((uLen > 0u) && (0 != isspace((unsigned char)*pcStr)))
  {
    pcStr++;
    uLen--;
  }
  while ((uLen > 0u) && (0 != isspace((unsigned char)pcStr[uLen - 1u])))
  {
    uLen--;
  }
  if ((uLen > 0u) && ('"' != pcStr[0]) && ('\'' != pcStr[0]))
  {
    for (uIdx = 0u; uIdx + 1u < uLen; uIdx++)
    {
      if ((' ' == pcStr[uIdx]) && ('#' == pcStr[uIdx + 1u]))
      {
        uLen = uIdx;
        while ((uLen > 0u) && (0 != isspace((unsigned char)pcStr[uLen - 1u])))
        {
          uLen--;
        }
        break;
      }
    }
  }
  if ((uLen >= 2u) && ((('"' == pcStr[0]) && ('"' == pcStr[uLen - 1u])) ||
                       (('\'' == pcStr[0]) && ('\'' == pcStr[uLen - 1u]))))
  {
    pcStr++;
    uLen -= 2u;
  }
  return dao_strndup_tag(pcStr, uLen, DAO_MEM_TAG_CARD);
}

static size_t dao__strip_yaml_comment(dm_in const char *pcStr, dm_in size_t uLen)
{
  char cQuote = '\0';
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    char cCh = pcStr[uIdx];
    if ('\0' != cQuote)
    {
      if (('\\' == cCh) && ('"' == cQuote) && (uIdx + 1u < uLen))
      {
        uIdx++;
      }
      else if (cCh == cQuote)
      {
        cQuote = '\0';
      }
    }
    else if (('"' == cCh) || ('\'' == cCh))
    {
      cQuote = cCh;
    }
    else if (('#' == cCh) && ((0u == uIdx) || (0 != isspace((unsigned char)pcStr[uIdx - 1u]))))
    {
      uLen = uIdx;
      break;
    }
  }
  while ((uLen > 0u) && (0 != isspace((unsigned char)pcStr[uLen - 1u])))
  {
    uLen--;
  }
  return uLen;
}

static const char *dao__skip_quoted_flow(dm_in const char *pcCur, dm_in const char *pcEnd)
{
  char cQ = *pcCur++;

  while ((pcCur < pcEnd) && (*pcCur != cQ))
  {
    if (('\\' == *pcCur) && ('"' == cQ) && (pcCur + 1u < pcEnd))
    {
      pcCur++;
    }
    pcCur++;
  }
  return (pcCur < pcEnd) ? (pcCur + 1u) : pcCur;
}

static void dao__parse_flow_list(dm_in const char *pcVal, dm_io dao_sv_st *pstOut,
                                 dm_in bool_t bDropNone)
{
  const char *pcCur = pcVal;
  size_t uLen = 0u;
  const char *pcEnd = NULL;

  while (('\0' != *pcCur) && (0 != isspace((unsigned char)*pcCur)))
  {
    pcCur++;
  }
  uLen = dao__strip_yaml_comment(pcCur, strlen(pcCur));
  if ((uLen >= 2u) && ('[' == pcCur[0]) && (']' == pcCur[uLen - 1u]))
  {
    pcCur++;
    pcEnd = pcCur + (uLen - 2u);
    while (pcCur < pcEnd)
    {
      const char *pcStart = NULL;
      char *pcItem = NULL;
      while ((pcCur < pcEnd) && (0 != isspace((unsigned char)*pcCur)))
      {
        pcCur++;
      }
      if (pcCur >= pcEnd)
      {
        break;
      }
      pcStart = pcCur;
      if (('"' == *pcCur) || ('\'' == *pcCur))
      {
        pcCur = dao__skip_quoted_flow(pcCur, pcEnd);
      }
      while ((pcCur < pcEnd) && (',' != *pcCur))
      {
        pcCur++;
      }
      pcItem = dao__trim_unquote(pcStart, (size_t)(pcCur - pcStart));
      if ((NULL != pcItem) && ('\0' != pcItem[0]) &&
          ((DM_FALSE == bDropNone) || (DM_FALSE == dao__is_none_mark(pcItem))))
      {
        (void)dao_sv_push(pstOut, pcItem);
      }
      dao_mem_free(pcItem);
      if ((pcCur < pcEnd) && (',' == *pcCur))
      {
        pcCur++;
      }
    }
    return;
  }

  if (0u == uLen)
  {
    return;
  }
  pcEnd = pcCur + uLen;
  while (pcCur < pcEnd)
  {
    const char *pcSep = pcCur;
    size_t uSepLen = 0u;
    char *pcItem = NULL;
    while (pcSep < pcEnd)
    {
      if (',' == *pcSep)
      {
        uSepLen = 1u;
        break;
      }
      if ((pcSep + 3u <= pcEnd) &&
          ((0 == memcmp(pcSep, "\xef\xbc\x8c", 3u)) || (0 == memcmp(pcSep, "\xe3\x80\x81", 3u))))
      {
        uSepLen = 3u;
        break;
      }
      pcSep++;
    }
    pcItem = dao__trim_unquote(pcCur, (size_t)(pcSep - pcCur));
    if ((NULL != pcItem) && ('\0' != pcItem[0]) &&
        ((DM_FALSE == bDropNone) || (DM_FALSE == dao__is_none_mark(pcItem))))
    {
      (void)dao_sv_push(pstOut, pcItem);
    }
    dao_mem_free(pcItem);
    if (0u == uSepLen)
    {
      break;
    }
    pcCur = pcSep + uSepLen;
  }
  return;
}

static bool_t dao__split_frontmatter(dm_in const char *pcText, dm_out const char **ppcFmStart,
                                     dm_out size_t *puFmLen, dm_out const char **ppcBody)
{
  const unsigned char *pu8 = (const unsigned char *)pcText;
  const char *pcCur = pcText;
  const char *pcStart = NULL;

  if ((0xEFu == pu8[0]) && (0xBBu == pu8[1]) && (0xBFu == pu8[2]))
  {
    pcCur += 3u;
  }
  if (0 != strncmp(pcCur, "---", 3u))
  {
    return DM_FALSE;
  }
  pcCur += 3u;
  if ('\r' == *pcCur)
  {
    pcCur++;
  }
  if ('\n' != *pcCur)
  {
    return DM_FALSE;
  }
  pcCur++;
  pcStart = pcCur;
  while ('\0' != *pcCur)
  {
    const char *pcLine = pcCur;
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLlen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    size_t uTrim = uLlen;
    while ((uTrim > 0u) && (('\r' == pcLine[uTrim - 1u]) || (' ' == pcLine[uTrim - 1u]) ||
                            ('\t' == pcLine[uTrim - 1u])))
    {
      uTrim--;
    }
    if ((3u == uTrim) && (0 == memcmp(pcLine, "---", 3u)))
    {
      *ppcFmStart = pcStart;
      *puFmLen = (size_t)(pcLine - pcStart);
      *ppcBody = (NULL != pcNl) ? (pcNl + 1u) : (pcLine + uLlen);
      return DM_TRUE;
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  return DM_FALSE;
}

static uint8 dao__vis_code(dm_in const char *pcVis)
{
  if (0 == strcmp(pcVis, "protected"))
  {
    return 1u;
  }
  if (0 == strcmp(pcVis, "private"))
  {
    return 2u;
  }
  return 0u;
}

static void dao__locate_card(dm_in const char *pcRoot, dm_in const char *pcPath,
                             dm_io dao_card_st *pstCard)
{
  size_t uRlen = (NULL != pcRoot) ? strlen(pcRoot) : 0u;
  const char *pcRel = pcPath;
  dao_sv_st stSegs;
  const char *pcCur = NULL;
  size_t uIdx = 0u;

  if ((uRlen > 0u) && (0 == strncmp(pcPath, pcRoot, uRlen)) &&
      (('/' == pcPath[uRlen]) || ('\\' == pcPath[uRlen])))
  {
    pcRel = pcPath + uRlen + 1u;
  }
  pstCard->pcRelPath = dao_strdup_tag(pcRel, DAO_MEM_TAG_CARD);
  pstCard->u8Domain = DAO_DOMAIN_LEGACY;
  pstCard->eDirLayer = DAO_LAYER_NONE;
  pstCard->u8Visibility = 0u;

  dao_sv_init(&stSegs);
  pcCur = pcRel;
  while ('\0' != *pcCur)
  {
    const char *pcS = NULL;
    while (('/' == *pcCur) || ('\\' == *pcCur))
    {
      pcCur++;
    }
    if ('\0' == *pcCur)
    {
      break;
    }
    pcS = pcCur;
    while (('\0' != *pcCur) && ('/' != *pcCur) && ('\\' != *pcCur))
    {
      pcCur++;
    }
    (void)dao_sv_push_n(&stSegs, pcS, (size_t)(pcCur - pcS));
  }

  for (uIdx = 0u; uIdx < stSegs.uLen; uIdx++)
  {
    if ((0 == strcmp(stSegs.ppcItems[uIdx], "ti")) && (uIdx + 1u < stSegs.uLen))
    {
      dao_layer_et eDl = dao_layer_parse(stSegs.ppcItems[uIdx + 1u]);
      if (DAO_LAYER_NONE != eDl)
      {
        pstCard->u8Domain = DAO_DOMAIN_TI;
        pstCard->eDirLayer = eDl;
        if (uIdx + 2u < stSegs.uLen)
        {
          pstCard->u8Visibility = dao__vis_code(stSegs.ppcItems[uIdx + 2u]);
        }
        dao_sv_free(&stSegs);
        return;
      }
    }
    else if (0 == strcmp(stSegs.ppcItems[uIdx], "yong"))
    {
      size_t uOff = 1u;
      for (uOff = 1u; (uOff <= 2u) && (uIdx + uOff < stSegs.uLen); uOff++)
      {
        dao_layer_et eDl = dao_layer_parse(stSegs.ppcItems[uIdx + uOff]);
        if (DAO_LAYER_NONE == eDl)
        {
          continue;
        }
        pstCard->u8Domain = DAO_DOMAIN_YONG;
        pstCard->eDirLayer = eDl;
        if (uIdx + uOff + 1u < stSegs.uLen)
        {
          pstCard->u8Visibility = dao__vis_code(stSegs.ppcItems[uIdx + uOff + 1u]);
        }
        dao_sv_free(&stSegs);
        return;
      }
    }
  }
  dao_sv_free(&stSegs);
  return;
}

static bool_t dao__match_checklist_line(dm_in const char *pcLine, dm_in size_t uLen,
                                        dm_out const char **ppcOut, dm_out size_t *puOutLen)
{
  size_t uIdx = 0u;

  while ((uIdx < uLen) && ((' ' == pcLine[uIdx]) || ('\t' == pcLine[uIdx])))
  {
    uIdx++;
  }
  if (uIdx >= uLen)
  {
    return DM_FALSE;
  }
  if ((('-' == pcLine[uIdx]) || ('*' == pcLine[uIdx])) && (uIdx + 1u < uLen) &&
      (' ' == pcLine[uIdx + 1u]))
  {
    uIdx += 2u;
  }
  else if (0 != isdigit((unsigned char)pcLine[uIdx]))
  {
    while ((uIdx < uLen) && (0 != isdigit((unsigned char)pcLine[uIdx])))
    {
      uIdx++;
    }
    if ((uIdx < uLen) && (('.' == pcLine[uIdx]) || (')' == pcLine[uIdx])))
    {
      uIdx++;
    }
    else if ((uIdx + 3u <= uLen) && (0 == memcmp(pcLine + uIdx, "\xe3\x80\x81", 3u)))
    {
      uIdx += 3u;
    }
    else
    {
      return DM_FALSE;
    }
    if ((uIdx >= uLen) || (0 == isspace((unsigned char)pcLine[uIdx])))
    {
      return DM_FALSE;
    }
  }
  else
  {
    return DM_FALSE;
  }
  while ((uIdx < uLen) && (0 != isspace((unsigned char)pcLine[uIdx])))
  {
    uIdx++;
  }
  while ((uLen > uIdx) && (0 != isspace((unsigned char)pcLine[uLen - 1u])))
  {
    uLen--;
  }
  if (uLen <= uIdx)
  {
    return DM_FALSE;
  }
  *ppcOut = pcLine + uIdx;
  *puOutLen = uLen - uIdx;
  return DM_TRUE;
}

static bool_t dao__is_fence_line(dm_in const char *pcLine, dm_in size_t uLen, dm_out char *pcCh)
{
  size_t uIdx = 0u;

  while ((uIdx < uLen) && (uIdx < 3u) && (' ' == pcLine[uIdx]))
  {
    uIdx++;
  }
  if ((uIdx + 3u <= uLen) && (('`' == pcLine[uIdx]) || ('~' == pcLine[uIdx])) &&
      (pcLine[uIdx + 1u] == pcLine[uIdx]) && (pcLine[uIdx + 2u] == pcLine[uIdx]))
  {
    if (NULL != pcCh)
    {
      *pcCh = pcLine[uIdx];
    }
    return DM_TRUE;
  }
  return DM_FALSE;
}

static void dao__check_section_order(dm_io dao_card_st *pstCard)
{
  static const char *const s_apcOrder[8] = {
      "\xe5\x8e\x9f\xe5\x88\x99",
      "\xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95",
      "AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84",
      "\xe5\x81\x9a\xe6\xb3\x95",
      "\xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd",
      "\xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b",
      ("\xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5"
       "\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86"),
      "\xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf"};
  int iPrev = -1;
  size_t uSec = 0u;

  pstCard->bSectionOrderOk = DM_TRUE;
  for (uSec = 0u; uSec < 8u; uSec++)
  {
    size_t uIdx = 0u;
    int iFound = -1;
    for (uIdx = 0u; uIdx < pstCard->stSections.uLen; uIdx++)
    {
      if (0 == strcmp(pstCard->stSections.ppcItems[uIdx], s_apcOrder[uSec]))
      {
        iFound = (int)uIdx;
        break;
      }
    }
    if ((iFound < 0) || (iFound <= iPrev))
    {
      pstCard->bSectionOrderOk = DM_FALSE;
      return;
    }
    iPrev = iFound;
  }
  return;
}

static void dao__parse_body(dm_in const char *pcBody, dm_io dao_card_st *pstCard)
{
  bool_t bInChecklist = DM_FALSE;
  char cFence = '\0';
  const char *pcCur = pcBody;

  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLlen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    char cFch = '\0';

    while ((uLlen > 0u) && ('\r' == pcCur[uLlen - 1u]))
    {
      uLlen--;
    }
    if (DM_TRUE == dao__is_fence_line(pcCur, uLlen, &cFch))
    {
      if ('\0' == cFence)
      {
        cFence = cFch;
      }
      else if (cFence == cFch)
      {
        cFence = '\0';
      }
    }
    else if ('\0' == cFence)
    {
      if ((uLlen >= 3u) && (0 == memcmp(pcCur, "## ", 3u)))
      {
        const char *pcH = pcCur + 3u;
        size_t uHl = uLlen - 3u;
        while ((uHl > 0u) && (0 != isspace((unsigned char)*pcH)))
        {
          pcH++;
          uHl--;
        }
        while ((uHl > 0u) && (0 != isspace((unsigned char)pcH[uHl - 1u])))
        {
          uHl--;
        }
        (void)dao_sv_push_n(&pstCard->stSections, pcH, uHl);
        bInChecklist = ((12u == uHl) &&
                        (0 == memcmp(pcH, "\xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95", 12u)))
                           ? DM_TRUE
                           : DM_FALSE;
      }
      else if ((uLlen >= 2u) && (0 == memcmp(pcCur, "# ", 2u)))
      {
        bInChecklist = DM_FALSE;
      }
      else if (DM_TRUE == bInChecklist)
      {
        const char *pcIt = NULL;
        size_t uIl = 0u;
        if (DM_TRUE == dao__match_checklist_line(pcCur, uLlen, &pcIt, &uIl))
        {
          (void)dao_sv_push_n(&pstCard->stChecklist, pcIt, uIl);
        }
      }
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  dao__check_section_order(pstCard);
  return;
}

typedef struct dao__fm_state
{
  dao_card_st *pstCard;
  dao_sv_st stSupports;
  dao_sv_st stInherits;
  char acListKey[64];
  bool_t bHasLifecycle;
  bool_t bHasStatus;
  bool_t bHasSupports;
} dao__fm_state_st;

static void dao__apply_fm_kv(dm_io dao__fm_state_st *pstSt, dm_in const char *pcKey,
                             dm_in const char *pcVal, dm_in const char *pcRaw)
{
  dao_card_st *pstC = pstSt->pstCard;

  pstSt->acListKey[0] = '\0';
  if (0 == strcmp(pcKey, "id"))
  {
    dao_mem_free(pstC->pcId);
    pstC->pcId = dao_strdup_tag(pcVal, DAO_MEM_TAG_CARD);
  }
  else if (0 == strcmp(pcKey, "layer"))
  {
    pstC->eLayer = dao_layer_parse(pcVal);
  }
  else if (0 == strcmp(pcKey, "mode"))
  {
    pstC->eMode = dao__parse_mode(pcVal);
  }
  else if (0 == strcmp(pcKey, "context_budget"))
  {
    pstC->eBudget = dao__parse_budget(pcVal);
  }
  else if (0 == strcmp(pcKey, "title"))
  {
    dao_mem_free(pstC->pcTitle);
    pstC->pcTitle = dao_strdup_tag(pcVal, DAO_MEM_TAG_CARD);
  }
  else if (0 == strcmp(pcKey, "use_when"))
  {
    dao_mem_free(pstC->pcUseWhen);
    pstC->pcUseWhen = dao_strdup_tag(pcVal, DAO_MEM_TAG_CARD);
  }
  else if (0 == strcmp(pcKey, "not_when"))
  {
    dao_mem_free(pstC->pcNotWhen);
    pstC->pcNotWhen = dao_strdup_tag(pcVal, DAO_MEM_TAG_CARD);
  }
  else if (0 == strcmp(pcKey, "size_exempt"))
  {
    const char *pcS = pcVal;
    size_t uL = strlen(pcS);
    while ((uL > 0u) && (0 != isspace((unsigned char)*pcS)))
    {
      pcS++;
      uL--;
    }
    while ((uL > 0u) && (0 != isspace((unsigned char)pcS[uL - 1u])))
    {
      uL--;
    }
    dao_mem_free(pstC->pcSizeExempt);
    pstC->pcSizeExempt = (uL > 0u) ? dao_strndup_tag(pcS, uL, DAO_MEM_TAG_CARD) : NULL;
  }
  else if (0 == strcmp(pcKey, "lifecycle"))
  {
    pstSt->bHasLifecycle = DM_TRUE;
    pstC->u32Lifecycle = (uint32)dao__parse_lifecycle(pcVal);
  }
  else if (0 == strcmp(pcKey, "version"))
  {
    char *pcEnd = NULL;
    unsigned long ulNum = strtoul(pcVal, &pcEnd, 10);
    if ((NULL != pcEnd) && (pcEnd != pcVal) && ('\0' == *pcEnd))
    {
      pstC->bHasVersion = DM_TRUE;
      pstC->u32Version = (uint32)ulNum;
    }
  }
  else if (0 == strcmp(pcKey, "status"))
  {
    pstSt->bHasStatus = DM_TRUE;
  }
  else if ((0 == strcmp(pcKey, "parent")) || (0 == strcmp(pcKey, "uses")) ||
           (0 == strcmp(pcKey, "problem_types")) || (0 == strcmp(pcKey, "preconditions")) ||
           (0 == strcmp(pcKey, "gates")) || (0 == strcmp(pcKey, "roles")) ||
           (0 == strcmp(pcKey, "pin_cards")) || (0 == strcmp(pcKey, "must_read")) ||
           (0 == strcmp(pcKey, "supports")) || (0 == strcmp(pcKey, "inherits")))
  {
    if (0 == strcmp(pcKey, "supports"))
    {
      pstSt->bHasSupports = DM_TRUE;
    }
    if ('\0' == pcVal[0])
    {
      (void)snprintf(pstSt->acListKey, sizeof(pstSt->acListKey), "%s", pcKey);
    }
    else if (0 == strcmp(pcKey, "parent"))
    {
      dao__parse_flow_list(pcRaw, &pstC->stParents, DM_TRUE);
    }
    else if (0 == strcmp(pcKey, "uses"))
    {
      dao__parse_flow_list(pcRaw, &pstC->stUses, DM_TRUE);
    }
    else if (0 == strcmp(pcKey, "problem_types"))
    {
      dao__parse_flow_list(pcRaw, &pstC->stProblemTypes, DM_TRUE);
    }
    else if (0 == strcmp(pcKey, "preconditions"))
    {
      dao__parse_flow_list(pcRaw, &pstC->stPreconditions, DM_FALSE);
    }
    else if (0 == strcmp(pcKey, "gates"))
    {
      dao__parse_flow_list(pcRaw, &pstC->stGates, DM_FALSE);
    }
    else if (0 == strcmp(pcKey, "roles"))
    {
      dao__parse_flow_list(pcRaw, &pstC->stRoles, DM_TRUE);
    }
    else if (0 == strcmp(pcKey, "pin_cards"))
    {
      dao__parse_flow_list(pcRaw, &pstC->stPinCards, DM_TRUE);
    }
    else if (0 == strcmp(pcKey, "must_read"))
    {
      dao__parse_flow_list(pcRaw, &pstC->stMustRead, DM_TRUE);
    }
    else if (0 == strcmp(pcKey, "supports"))
    {
      dao__parse_flow_list(pcRaw, &pstSt->stSupports, DM_TRUE);
    }
    else
    {
      dao__parse_flow_list(pcRaw, &pstSt->stInherits, DM_TRUE);
    }
  }
  return;
}

static void dao__apply_fm_block_item(dm_io dao__fm_state_st *pstSt, dm_in const char *pcItem)
{
  dao_card_st *pstC = pstSt->pstCard;

  if (0 == strcmp(pstSt->acListKey, "parent"))
  {
    if (DM_FALSE == dao__is_none_mark(pcItem))
    {
      (void)dao_sv_push(&pstC->stParents, pcItem);
    }
  }
  else if (0 == strcmp(pstSt->acListKey, "uses"))
  {
    if (DM_FALSE == dao__is_none_mark(pcItem))
    {
      (void)dao_sv_push(&pstC->stUses, pcItem);
    }
  }
  else if (0 == strcmp(pstSt->acListKey, "problem_types"))
  {
    if (DM_FALSE == dao__is_none_mark(pcItem))
    {
      (void)dao_sv_push(&pstC->stProblemTypes, pcItem);
    }
  }
  else if (0 == strcmp(pstSt->acListKey, "preconditions"))
  {
    (void)dao_sv_push(&pstC->stPreconditions, pcItem);
  }
  else if (0 == strcmp(pstSt->acListKey, "gates"))
  {
    (void)dao_sv_push(&pstC->stGates, pcItem);
  }
  else if (0 == strcmp(pstSt->acListKey, "roles"))
  {
    if (DM_FALSE == dao__is_none_mark(pcItem))
    {
      (void)dao_sv_push(&pstC->stRoles, pcItem);
    }
  }
  else if (0 == strcmp(pstSt->acListKey, "pin_cards"))
  {
    if (DM_FALSE == dao__is_none_mark(pcItem))
    {
      (void)dao_sv_push(&pstC->stPinCards, pcItem);
    }
  }
  else if (0 == strcmp(pstSt->acListKey, "must_read"))
  {
    if (DM_FALSE == dao__is_none_mark(pcItem))
    {
      (void)dao_sv_push(&pstC->stMustRead, pcItem);
    }
  }
  else if (0 == strcmp(pstSt->acListKey, "supports"))
  {
    if (DM_FALSE == dao__is_none_mark(pcItem))
    {
      (void)dao_sv_push(&pstSt->stSupports, pcItem);
    }
  }
  else if (0 == strcmp(pstSt->acListKey, "inherits"))
  {
    if (DM_FALSE == dao__is_none_mark(pcItem))
    {
      (void)dao_sv_push(&pstSt->stInherits, pcItem);
    }
  }
  return;
}

static void dao__parse_fm_kv_line(dm_io dao__fm_state_st *pstSt, dm_in const char *pcCur,
                                  dm_in size_t uLlen)
{
  const char *pcColon = (const char *)memchr(pcCur, ':', uLlen);
  size_t uKlen = 0u;
  char acKey[64];
  const char *pcVstart = NULL;
  size_t uVlen = 0u;
  char *pcVal = NULL;
  char *pcRaw = NULL;

  if (NULL == pcColon)
  {
    return;
  }
  uKlen = (size_t)(pcColon - pcCur);
  while ((uKlen > 0u) && (0 != isspace((unsigned char)pcCur[uKlen - 1u])))
  {
    uKlen--;
  }
  if ((0u == uKlen) || (uKlen >= sizeof(acKey)))
  {
    return;
  }
  pcVstart = pcColon + 1u;
  uVlen = uLlen - (size_t)(pcVstart - pcCur);
  pcVal = dao__trim_unquote(pcVstart, uVlen);
  pcRaw = dao_strndup_tag(pcVstart, uVlen, DAO_MEM_TAG_CARD);
  memcpy(acKey, pcCur, uKlen);
  acKey[uKlen] = '\0';
  if ((DM_FALSE == dao__is_known_key(acKey)) &&
      (DM_FALSE == dao_sv_contains(&pstSt->pstCard->stUnknownKeys, acKey)))
  {
    (void)dao_sv_push(&pstSt->pstCard->stUnknownKeys, acKey);
  }
  if ((NULL != pcVal) && (NULL != pcRaw))
  {
    dao__apply_fm_kv(pstSt, acKey, pcVal, pcRaw);
  }
  dao_mem_free(pcVal);
  dao_mem_free(pcRaw);
  return;
}

static void dao__parse_fm_lines(dm_in const char *pcFm, dm_in size_t uFmLen,
                                dm_io dao__fm_state_st *pstSt)
{
  const char *pcCur = pcFm;
  const char *pcEnd = pcFm + uFmLen;

  while (pcCur < pcEnd)
  {
    const char *pcNl = (const char *)memchr(pcCur, '\n', (size_t)(pcEnd - pcCur));
    size_t uLlen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : (size_t)(pcEnd - pcCur);
    size_t uSp = 0u;

    while ((uLlen > 0u) && ('\r' == pcCur[uLlen - 1u]))
    {
      uLlen--;
    }
    while ((uSp < uLlen) && ((' ' == pcCur[uSp]) || ('\t' == pcCur[uSp])))
    {
      uSp++;
    }
    if ((uSp < uLlen) && ('#' != pcCur[uSp]))
    {
      if (('-' == pcCur[uSp]) && ((uSp + 1u == uLlen) || (' ' == pcCur[uSp + 1u])) &&
          ('\0' != pstSt->acListKey[0]))
      {
        char *pcItem = dao__trim_unquote(pcCur + uSp + 1u, uLlen - uSp - 1u);
        if ((NULL != pcItem) && ('\0' != pcItem[0]))
        {
          dao__apply_fm_block_item(pstSt, pcItem);
        }
        dao_mem_free(pcItem);
      }
      else if (0u == uSp)
      {
        dao__parse_fm_kv_line(pstSt, pcCur, uLlen);
      }
    }
    pcCur = (NULL != pcNl) ? (pcNl + 1u) : pcEnd;
  }
  return;
}

dao_err_code_et dao_card_parse(dm_in const char *pcRoot, dm_in const char *pcPath,
                               dm_in const char *pcText, dm_out dao_card_st *pstOut,
                               dm_out dao_error_st *pstErr)
{
  const char *pcFm = NULL;
  const char *pcBody = NULL;
  size_t uFmLen = 0u;
  dao__fm_state_st stFm;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  pstOut->eLayer = DAO_LAYER_NONE;
  pstOut->eDirLayer = DAO_LAYER_NONE;
  pstOut->eMode = DAO_MODE_FIXED;
  pstOut->eBudget = DAO_BUDGET_NONE;

  if (DM_FALSE == dao__split_frontmatter(pcText, &pcFm, &uFmLen, &pcBody))
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "no frontmatter");
  }
  pstOut->uFileBytes = strlen(pcText);
  pstOut->pcPath = dao_strdup_tag(pcPath, DAO_MEM_TAG_CARD);
  pstOut->pcRawFrontmatter = dao_strndup_tag(pcFm, uFmLen, DAO_MEM_TAG_CARD);
  pstOut->pcBody = dao_strdup_tag(pcBody, DAO_MEM_TAG_CARD);
  dao__locate_card(pcRoot, pcPath, pstOut);

  memset(&stFm, 0, sizeof(stFm));
  stFm.pstCard = pstOut;
  dao_sv_init(&stFm.stSupports);
  dao_sv_init(&stFm.stInherits);
  dao__parse_fm_lines(pcFm, uFmLen, &stFm);

  if ((NULL == pstOut->pcId) || ('\0' == pstOut->pcId[0]))
  {
    dao_sv_free(&stFm.stSupports);
    dao_sv_free(&stFm.stInherits);
    dao_card_free(pstOut);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "frontmatter missing id");
  }

  pstOut->bLegacy = ((DM_FALSE == stFm.bHasLifecycle) &&
                     ((DM_TRUE == stFm.bHasStatus) || (DM_TRUE == stFm.bHasSupports)))
                        ? DM_TRUE
                        : DM_FALSE;
  if ((DM_TRUE == pstOut->bLegacy) && (0u == pstOut->stParents.uLen))
  {
    if (DAO_LAYER_SHI == pstOut->eLayer)
    {
      for (uIdx = 0u; uIdx < stFm.stInherits.uLen; uIdx++)
      {
        (void)dao_sv_push(&pstOut->stParents, stFm.stInherits.ppcItems[uIdx]);
      }
      for (uIdx = 0u; uIdx < stFm.stSupports.uLen; uIdx++)
      {
        const char *pcSup = stFm.stSupports.ppcItems[uIdx];
        if ((DM_FALSE == dao_sv_contains(&pstOut->stUses, pcSup)) &&
            (DM_FALSE == dao_sv_contains(&pstOut->stParents, pcSup)))
        {
          (void)dao_sv_push(&pstOut->stUses, pcSup);
        }
      }
    }
    else
    {
      for (uIdx = 0u; uIdx < stFm.stSupports.uLen; uIdx++)
      {
        (void)dao_sv_push(&pstOut->stParents, stFm.stSupports.ppcItems[uIdx]);
      }
    }
  }
  dao_sv_free(&stFm.stSupports);
  dao_sv_free(&stFm.stInherits);
  dao__parse_body(pcBody, pstOut);
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 卡片格式化（--brief 与读时 ${VAR} 展开）
 * ========================================================================== */

static void dao__append_sv_joined(dm_io dao_sb_st *pstOut, dm_in const dao_sv_st *pstSv,
                                  dm_in const char *pcSep)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    if (uIdx > 0u)
    {
      (void)dao_sb_append(pstOut, pcSep);
    }
    (void)dao_sb_append(pstOut, pstSv->ppcItems[uIdx]);
  }
  return;
}

dao_err_code_et dao_card_format(dm_in const dao_card_st *pstCard,
                                dm_in const dao_kvlist_st *pstVars, dm_in bool_t bBrief,
                                dm_in bool_t bRaw, dm_out dao_sb_st *pstOut)
{
  dao_sb_st stBuf;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  dao_sb_init(&stBuf);
  if (DM_FALSE == bBrief)
  {
    (void)dao_sb_append(&stBuf, "---\n");
    (void)dao_sb_append(&stBuf,
                        (NULL != pstCard->pcRawFrontmatter) ? pstCard->pcRawFrontmatter : "");
    if ((stBuf.uLen > 0u) && ('\n' != stBuf.pcData[stBuf.uLen - 1u]))
    {
      (void)dao_sb_append_ch(&stBuf, '\n');
    }
    (void)dao_sb_append(&stBuf, "---\n");
    (void)dao_sb_append(&stBuf, (NULL != pstCard->pcBody) ? pstCard->pcBody : "");
  }
  else
  {
    (void)dao_sb_appendf(&stBuf, "# %s [%s/%s] %s\n", pstCard->pcId, dao_layer_zh(pstCard->eLayer),
                         dao_mode_zh(pstCard->eMode),
                         (NULL != pstCard->pcTitle) ? pstCard->pcTitle : "");
    if (pstCard->stParents.uLen > 0u)
    {
      (void)dao_sb_append(&stBuf, "parent: ");
      dao__append_sv_joined(&stBuf, &pstCard->stParents, ", ");
      (void)dao_sb_append_ch(&stBuf, '\n');
    }
    if ((NULL != pstCard->pcUseWhen) && ('\0' != pstCard->pcUseWhen[0]))
    {
      (void)dao_sb_appendf(&stBuf, "use_when: %s\n", pstCard->pcUseWhen);
    }
    if (pstCard->stGates.uLen > 0u)
    {
      (void)dao_sb_append(&stBuf, "gates: ");
      dao__append_sv_joined(&stBuf, &pstCard->stGates, ", ");
      (void)dao_sb_append_ch(&stBuf, '\n');
    }
    if (pstCard->stPreconditions.uLen > 0u)
    {
      (void)dao_sb_append(&stBuf, "\npreconditions:\n");
      for (uIdx = 0u; uIdx < pstCard->stPreconditions.uLen; uIdx++)
      {
        (void)dao_sb_appendf(&stBuf, "  %zu. %s\n", uIdx + 1u,
                             pstCard->stPreconditions.ppcItems[uIdx]);
      }
    }
    (void)dao_sb_append(&stBuf, "\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n");
    for (uIdx = 0u; uIdx < pstCard->stChecklist.uLen; uIdx++)
    {
      (void)dao_sb_appendf(&stBuf, "%zu. %s\n", uIdx + 1u, pstCard->stChecklist.ppcItems[uIdx]);
    }
  }
  if ((DM_FALSE == bRaw) && (NULL != pstVars) && (pstVars->uLen > 0u))
  {
    eRc = dao_vars_expand_str((NULL != stBuf.pcData) ? stBuf.pcData : "", pstVars, DM_FALSE, pstOut,
                              NULL);
  }
  else
  {
    eRc = dao_sb_append_n(pstOut, (NULL != stBuf.pcData) ? stBuf.pcData : "", stBuf.uLen);
  }
  dao_sb_free(&stBuf);
  return eRc;
}

static void dao__card_extract_sec(dm_in const dao_card_st *pstCard, dm_in const char *pcHeading,
                                  dm_out dao_sb_st *pstOut)
{
  const char *pcCur = NULL;
  size_t uHLen = 0u;
  bool_t bIn = DM_FALSE;

  dao_sb_init(pstOut);
  if ((NULL == pstCard) || (NULL == pstCard->pcBody) || (NULL == pcHeading))
  {
    return;
  }
  pcCur = pstCard->pcBody;
  uHLen = strlen(pcHeading);
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    if ((uLen >= 3u) && (0 == strncmp(pcCur, "## ", 3u)))
    {
      const char *pcT = pcCur + 3;
      size_t uTLen = uLen - 3u;
      while ((uTLen > 0u) && (('\r' == pcT[uTLen - 1u]) || (' ' == pcT[uTLen - 1u])))
      {
        uTLen--;
      }
      if (DM_TRUE == bIn)
      {
        break;
      }
      if ((uTLen == uHLen) && (0 == strncmp(pcT, pcHeading, uHLen)))
      {
        bIn = DM_TRUE;
      }
    }
    else if (DM_TRUE == bIn)
    {
      (void)dao_sb_append_n(pstOut, pcCur, uLen);
      (void)dao_sb_append_ch(pstOut, '\n');
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1;
  }
  return;
}

static bool_t dao__sec_in_default_set(dm_in const char *pcSec)
{
  return ((0 == strcmp(pcSec, "\xe5\x8e\x9f\xe5\x88\x99")) ||
          (0 == strcmp(pcSec, "\xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95")) ||
          (0 == strcmp(pcSec, "\xe5\x81\x9a\xe6\xb3\x95")) ||
          (0 == strcmp(pcSec, "\xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97"
                              "\xe5\xa5\xbd")))
             ? DM_TRUE
             : DM_FALSE;
}

dao_err_code_et dao_card_format_sections(dm_in const dao_card_st *pstCard,
                                         dm_in const dao_sv_st *pstWantSections,
                                         dm_out dao_sb_st *pstOutBody,
                                         dm_out dao_sv_st *pstOutOther)
{
  bool_t bCustom = ((NULL != pstWantSections) && (pstWantSections->uLen > 0u)) ? DM_TRUE : DM_FALSE;
  size_t uIdx = 0u;

  dao_sb_clear(pstOutBody);
  dao_sv_init(pstOutOther);
  if (NULL == pstCard)
  {
    return DAO_ERR_ARGS;
  }
  (void)dao_sb_appendf(pstOutBody, "# %s [%s/%s] %s\n", pstCard->pcId,
                       dao_layer_zh(pstCard->eLayer), dao_mode_zh(pstCard->eMode),
                       (NULL != pstCard->pcTitle) ? pstCard->pcTitle : "");
  if (pstCard->stParents.uLen > 0u)
  {
    (void)dao_sb_append(pstOutBody, "parent: ");
    dao__append_sv_joined(pstOutBody, &pstCard->stParents, ", ");
    (void)dao_sb_append_ch(pstOutBody, '\n');
  }
  if ((NULL != pstCard->pcUseWhen) && ('\0' != pstCard->pcUseWhen[0]))
  {
    (void)dao_sb_appendf(pstOutBody, "use_when: %s\n", pstCard->pcUseWhen);
  }
  if ((NULL != pstCard->pcNotWhen) && ('\0' != pstCard->pcNotWhen[0]))
  {
    (void)dao_sb_appendf(pstOutBody, "not_when: %s\n", pstCard->pcNotWhen);
  }
  if (pstCard->stGates.uLen > 0u)
  {
    (void)dao_sb_append(pstOutBody, "gates: ");
    dao__append_sv_joined(pstOutBody, &pstCard->stGates, ", ");
    (void)dao_sb_append_ch(pstOutBody, '\n');
  }
  for (uIdx = 0u; uIdx < pstCard->stSections.uLen; uIdx++)
  {
    const char *pcSec = pstCard->stSections.ppcItems[uIdx];
    bool_t bInclude = (DM_TRUE == bCustom) ? dao_sv_contains(pstWantSections, pcSec)
                                           : dao__sec_in_default_set(pcSec);
    if (DM_TRUE == bInclude)
    {
      dao_sb_st stContent;
      dao__card_extract_sec(pstCard, pcSec, &stContent);
      (void)dao_sb_appendf(pstOutBody, "\n## %s\n%s", pcSec,
                           (NULL != stContent.pcData) ? stContent.pcData : "");
      dao_sb_free(&stContent);
    }
    else
    {
      (void)dao_sv_push(pstOutOther, pcSec);
    }
  }
  if ((DM_FALSE == bCustom) && (0u == pstCard->stSections.uLen))
  {
    (void)dao_sb_append(pstOutBody, "\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n");
    for (uIdx = 0u; uIdx < pstCard->stChecklist.uLen; uIdx++)
    {
      (void)dao_sb_appendf(pstOutBody, "%zu. %s\n", uIdx + 1u, pstCard->stChecklist.ppcItems[uIdx]);
    }
  }
  return DAO_ERR_OK;
}
