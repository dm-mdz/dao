/**
 ******************************************************************************
 * @file    code_drift_check.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 8：纯 C11 文档-代码漂移巡检（文件存在性、行号范围与显式符号锚点）。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isalnum / isalpha / isdigit / isspace / tolower */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtoull */
#include <string.h> /* strcmp / strncmp / strlen / strstr / strchr / strrchr / memcmp / memset */

#define DC__DR_MAX_FILE_BYTES ((size_t)16u * 1024u * 1024u)
#define DC__DR_MAX_SPANS 64u

typedef struct
{
  size_t uStart;
  size_t uEnd;
} dc__dr_span_st;

typedef struct
{
  char *pcPath;
  bool_t bExists;
  char *pcContent;
  size_t uLen;
  uint64 u64TotalLines;
} dc__dr_fentry_st;

typedef struct
{
  dc__dr_fentry_st *pstItems;
  size_t uLen;
  size_t uCap;
} dc__dr_fcache_st;

typedef struct
{
  const char *pcRepoDir;
  dc__dr_fcache_st stCache;
  dc_json_st *pstDrifts;
  dc_sb_st *pstDetails;
  int64 i64Anchors;
  int64 i64Drifts;
  dc_err_code_et eFatal;
} dc__dr_ctx_st;

typedef struct
{
  const char *pcDocPath;
  uint64 u64DocLine;
  const char *pcRawTarget;
  bool_t bHasLines;
  uint64 u64LineStart;
  uint64 u64LineEnd;
  const char *pcSymbol;
} dc__dr_anchor_st;

/* ==========================================================================
 * 1. 字符串与路径分类辅助
 * ========================================================================== */

static bool_t dc__dr_is_ident(dm_in char cCh)
{
  return ((0 != isalnum((unsigned char)cCh)) || ('_' == cCh)) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__dr_is_path_char(dm_in char cCh)
{
  return ((DM_TRUE == dc__dr_is_ident(cCh)) || ('/' == cCh) || ('.' == cCh) || ('-' == cCh))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dc__dr_ends_with_ci(dm_in const char *pcStr, dm_in const char *pcSuf)
{
  size_t uLen = strlen(pcStr);
  size_t uSuf = strlen(pcSuf);
  size_t uI = 0u;

  if (uLen < uSuf)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uSuf; uI++)
  {
    if (tolower((unsigned char)pcStr[uLen - uSuf + uI]) != tolower((unsigned char)pcSuf[uI]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static const char *dc__dr_basename(dm_in const char *pcPath)
{
  const char *pcS = strrchr(pcPath, '/');
  const char *pcB = strrchr(pcPath, '\\');
  const char *pcSep = (pcS > pcB) ? pcS : pcB;
  return (NULL != pcSep) ? (pcSep + 1) : pcPath;
}

static bool_t dc__dr_is_md_file(dm_in const char *pcPath)
{
  return ((DM_TRUE == dc__dr_ends_with_ci(pcPath, ".md")) ||
          (DM_TRUE == dc__dr_ends_with_ci(pcPath, ".markdown")) ||
          (DM_TRUE == dc__dr_ends_with_ci(pcPath, ".mdx")))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dc__dr_is_known_target_path(dm_in const char *pcPath)
{
  static const char *const s_apcExts[] = {
      ".c",    ".h",    ".cc",     ".cpp",  ".cxx", ".hpp",  ".hh",    ".py",  ".ts",   ".tsx",
      ".js",   ".jsx",  ".mjs",    ".cjs",  ".go",  ".rs",   ".java",  ".kt",  ".dart", ".svelte",
      ".vue",  ".json", ".toml",   ".yaml", ".yml", ".md",   ".sh",    ".sql", ".cmake"};
  const char *pcBase = dc__dr_basename(pcPath);
  size_t uI = 0u;

  if ((0 == strcmp(pcBase, "CMakeLists.txt")) || (0 == strcmp(pcBase, "Makefile")))
  {
    return DM_TRUE;
  }
  for (uI = 0u; uI < (sizeof(s_apcExts) / sizeof(s_apcExts[0])); uI++)
  {
    if (DM_TRUE == dc__dr_ends_with_ci(pcBase, s_apcExts[uI]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__dr_is_valid_symbol(dm_in const char *pcSym, dm_in size_t uLen)
{
  size_t uI = 0u;

  if ((uLen < 3u) || ((0 == isalpha((unsigned char)pcSym[0])) && ('_' != pcSym[0])))
  {
    return DM_FALSE;
  }
  for (uI = 1u; uI < uLen; uI++)
  {
    if (DM_FALSE == dc__dr_is_ident(pcSym[uI]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dc__dr_parse_line_spec(dm_in const char *pcSpec, dm_in size_t uLen,
                                     dm_in bool_t bRequireLPrefix, dm_out uint64 *pu64Start,
                                     dm_out uint64 *pu64End)
{
  const char *pcP = pcSpec;
  const char *pcEnd = pcSpec + uLen;
  char *pcAfter = NULL;
  unsigned long long ullA = 0u;
  unsigned long long ullB = 0u;

  if (0u == uLen)
  {
    return DM_FALSE;
  }
  if (DM_TRUE == bRequireLPrefix)
  {
    if (('L' != *pcP) && ('l' != *pcP))
    {
      return DM_FALSE;
    }
    pcP++;
  }
  if ((pcP >= pcEnd) || (0 == isdigit((unsigned char)*pcP)))
  {
    return DM_FALSE;
  }
  ullA = strtoull(pcP, &pcAfter, 10);
  if ((pcAfter <= pcP) || (pcAfter > pcEnd))
  {
    return DM_FALSE;
  }
  pcP = pcAfter;
  if (pcP == pcEnd)
  {
    *pu64Start = (uint64)ullA;
    *pu64End = (uint64)ullA;
    return DM_TRUE;
  }
  if ('-' != *pcP)
  {
    return DM_FALSE;
  }
  pcP++;
  if ((pcP < pcEnd) && (('L' == *pcP) || ('l' == *pcP)))
  {
    pcP++;
  }
  if ((pcP >= pcEnd) || (0 == isdigit((unsigned char)*pcP)))
  {
    return DM_FALSE;
  }
  ullB = strtoull(pcP, &pcAfter, 10);
  if (pcAfter != pcEnd)
  {
    return DM_FALSE;
  }
  *pu64Start = (uint64)ullA;
  *pu64End = (uint64)ullB;
  return DM_TRUE;
}

/* ==========================================================================
 * 2. 目标文件缓存与三项确定性校验
 * ========================================================================== */

static void dc__dr_fcache_free(dm_io dc__dr_fcache_st *pstC)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstC->uLen; uI++)
  {
    dc_mem_free(pstC->pstItems[uI].pcPath);
    dm_free(pstC->pstItems[uI].pcContent);
  }
  dc_mem_free(pstC->pstItems);
  memset(pstC, 0, sizeof(*pstC));
  return;
}

static uint64 dc__dr_count_lines(dm_in const char *pcBuf, dm_in size_t uLen)
{
  size_t uI = 0u;
  uint64 u64Lines = 0u;

  if (0u == uLen)
  {
    return 0u;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    if ('\n' == pcBuf[uI])
    {
      u64Lines++;
    }
  }
  if ('\n' != pcBuf[uLen - 1u])
  {
    u64Lines++;
  }
  return u64Lines;
}

static const dc__dr_fentry_st *dc__dr_fcache_get(dm_io dc__dr_fcache_st *pstC,
                                                 dm_in const char *pcFullPath,
                                                 dm_io dc_err_code_et *peFatal)
{
  size_t uI = 0u;
  dc__dr_fentry_st *pstSlot = NULL;
  char *pcPathDup = NULL;

  for (uI = 0u; uI < pstC->uLen; uI++)
  {
    if (0 == strcmp(pstC->pstItems[uI].pcPath, pcFullPath))
    {
      return &pstC->pstItems[uI];
    }
  }
  if (pstC->uLen >= pstC->uCap)
  {
    size_t uNewCap = (0u == pstC->uCap) ? 16u : (pstC->uCap * 2u);
    dc__dr_fentry_st *pstNew = (dc__dr_fentry_st *)dc_mem_realloc(
        pstC->pstItems, uNewCap * sizeof(dc__dr_fentry_st), DC_MEM_TAG_GATE);
    if (NULL == pstNew)
    {
      *peFatal = DC_ERR_IO;
      return NULL;
    }
    pstC->pstItems = pstNew;
    pstC->uCap = uNewCap;
  }
  pcPathDup = dc_strdup(pcFullPath, DC_MEM_TAG_GATE);
  if (NULL == pcPathDup)
  {
    *peFatal = DC_ERR_IO;
    return NULL;
  }
  pstSlot = &pstC->pstItems[pstC->uLen++];
  memset(pstSlot, 0, sizeof(*pstSlot));
  pstSlot->pcPath = pcPathDup;
  if (DM_TRUE == dc_plat_path_is_file(pcFullPath))
  {
    char *pcRaw = NULL;
    size_t uRawLen = 0u;
    if (DM_OK == dm_fs_read_file(pcFullPath, DC__DR_MAX_FILE_BYTES, &pcRaw, &uRawLen))
    {
      pstSlot->bExists = DM_TRUE;
      pstSlot->pcContent = pcRaw;
      pstSlot->uLen = uRawLen;
      pstSlot->u64TotalLines = dc__dr_count_lines(pcRaw, uRawLen);
    }
  }
  return pstSlot;
}

static bool_t dc__dr_contains_symbol(dm_in const char *pcContent, dm_in size_t uLen,
                                     dm_in const char *pcSym)
{
  size_t uSymLen = strlen(pcSym);
  const char *pcP = pcContent;

  if ((NULL == pcContent) || (0u == uSymLen) || (uLen < uSymLen))
  {
    return DM_FALSE;
  }
  while (NULL != (pcP = strstr(pcP, pcSym)))
  {
    size_t uOff = (size_t)(pcP - pcContent);
    bool_t bLeftOk = (0u == uOff) || (DM_FALSE == dc__dr_is_ident(pcContent[uOff - 1u]));
    bool_t bRightOk =
        ((uOff + uSymLen) >= uLen) || (DM_FALSE == dc__dr_is_ident(pcContent[uOff + uSymLen]));
    if ((DM_TRUE == bLeftOk) && (DM_TRUE == bRightOk))
    {
      return DM_TRUE;
    }
    pcP++;
  }
  return DM_FALSE;
}

static void dc__dr_emit(dm_io dc__dr_ctx_st *pstCtx, dm_in const char *pcRule,
                        dm_in const dc__dr_anchor_st *pstA, dm_in const char *pcDetail)
{
  dc_json_st *pstItem = NULL;

  if (DC_ERR_OK != pstCtx->eFatal)
  {
    return;
  }
  pstItem = dc_json_new_obj();
  if (NULL == pstItem)
  {
    pstCtx->eFatal = DC_ERR_IO;
    return;
  }
  {
    const dc_jpack_field_st astF[] = {
        DC_JP_S("rule", pcRule),
        DC_JP_S("doc", pstA->pcDocPath),
        DC_JP_I("doc_line", (int64)pstA->u64DocLine),
        DC_JP_S("target", pstA->pcRawTarget),
        DC_JP_S("detail", pcDetail),
    };
    if ((DC_ERR_OK != dc_jpack(pstItem, astF, sizeof(astF) / sizeof(astF[0]))) ||
        (DC_ERR_OK != dc_json_arr_push(pstCtx->pstDrifts, pstItem)))
    {
      dc_json_free(pstItem);
      pstCtx->eFatal = DC_ERR_IO;
      return;
    }
  }
  pstCtx->i64Drifts++;
  (void)dc_sb_appendf(pstCtx->pstDetails, "  [%s] %s:%llu -> %s - %s\n", pcRule, pstA->pcDocPath,
                      (unsigned long long)pstA->u64DocLine, pstA->pcRawTarget, pcDetail);
  return;
}

static void dc__dr_resolve_target(dm_in const char *pcDocPath, dm_in const char *pcRepoDir,
                                  dm_in const char *pcRawTarget, dm_out dc_sb_st *pstResolved)
{
  const char *pcSlash = NULL;

  dc_sb_clear(pstResolved);
  if (DM_TRUE == dc_plat_path_is_abs(pcRawTarget))
  {
    (void)dc_sb_append(pstResolved, pcRawTarget);
    return;
  }
  pcSlash = strrchr(pcDocPath, '/');
  if (NULL != pcSlash)
  {
    dc_sb_st stDocDir;
    dc_sb_st stCand;
    dc_sb_init(&stDocDir);
    dc_sb_init(&stCand);
    (void)dc_sb_append_n(&stDocDir, pcDocPath, (size_t)(pcSlash - pcDocPath));
    (void)dc_plat_path_join(&stCand, (stDocDir.uLen > 0u) ? stDocDir.pcData : "/", pcRawTarget);
    if (DM_TRUE == dc_plat_path_is_file(stCand.pcData))
    {
      (void)dc_sb_append(pstResolved, stCand.pcData);
      dc_sb_free(&stCand);
      dc_sb_free(&stDocDir);
      return;
    }
    dc_sb_free(&stCand);
    dc_sb_free(&stDocDir);
  }
  (void)dc_plat_path_join(pstResolved, pcRepoDir, pcRawTarget);
  return;
}

static void dc__dr_verify_anchor(dm_io dc__dr_ctx_st *pstCtx, dm_in const dc__dr_anchor_st *pstA)
{
  dc_sb_st stResolved;
  const dc__dr_fentry_st *pstFile = NULL;

  pstCtx->i64Anchors++;
  dc_sb_init(&stResolved);
  dc__dr_resolve_target(pstA->pcDocPath, pstCtx->pcRepoDir, pstA->pcRawTarget, &stResolved);
  pstFile = dc__dr_fcache_get(&pstCtx->stCache, stResolved.pcData, &pstCtx->eFatal);
  dc_sb_free(&stResolved);
  if ((NULL == pstFile) || (DC_ERR_OK != pstCtx->eFatal))
  {
    return;
  }
  if (DM_FALSE == pstFile->bExists)
  {
    dc__dr_emit(pstCtx, "missing-file", pstA, "referenced target file does not exist");
    return;
  }
  if (DM_TRUE == pstA->bHasLines)
  {
    if ((pstA->u64LineStart < 1u) || (pstA->u64LineEnd < pstA->u64LineStart) ||
        (pstA->u64LineStart > pstFile->u64TotalLines) ||
        (pstA->u64LineEnd > pstFile->u64TotalLines))
    {
      char acMsg[160];
      if (pstA->u64LineStart == pstA->u64LineEnd)
      {
        (void)snprintf(acMsg, sizeof(acMsg), "requested line %llu out of range (file has %llu lines)",
                       (unsigned long long)pstA->u64LineStart,
                       (unsigned long long)pstFile->u64TotalLines);
      }
      else
      {
        (void)snprintf(acMsg, sizeof(acMsg),
                       "requested lines %llu-%llu out of range (file has %llu lines)",
                       (unsigned long long)pstA->u64LineStart, (unsigned long long)pstA->u64LineEnd,
                       (unsigned long long)pstFile->u64TotalLines);
      }
      dc__dr_emit(pstCtx, "line-out-of-range", pstA, acMsg);
    }
  }
  if ((NULL != pstA->pcSymbol) && ('\0' != pstA->pcSymbol[0]))
  {
    if (DM_FALSE == dc__dr_contains_symbol(pstFile->pcContent, pstFile->uLen, pstA->pcSymbol))
    {
      char acMsg[192];
      (void)snprintf(acMsg, sizeof(acMsg), "symbol '%s' not found in target file", pstA->pcSymbol);
      dc__dr_emit(pstCtx, "missing-symbol", pstA, acMsg);
    }
  }
  return;
}

/* ==========================================================================
 * 3. Markdown 单行三类显式锚点解析（跳过 fenced code blocks）
 * ========================================================================== */

static bool_t dc__dr_in_spans(dm_in const dc__dr_span_st *pstSpans, dm_in size_t uSpanN,
                              dm_in size_t uPos)
{
  size_t uI = 0u;

  for (uI = 0u; uI < uSpanN; uI++)
  {
    if ((uPos >= pstSpans[uI].uStart) && (uPos < pstSpans[uI].uEnd))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dc__dr_add_span(dm_io dc__dr_span_st astSpans[DC__DR_MAX_SPANS], dm_io size_t *puSpanN,
                            dm_in size_t uStart, dm_in size_t uEnd)
{
  if (*puSpanN < DC__DR_MAX_SPANS)
  {
    astSpans[*puSpanN].uStart = uStart;
    astSpans[*puSpanN].uEnd = uEnd;
    (*puSpanN)++;
  }
  return;
}

static void dc__dr_scan_html_comments(dm_io dc__dr_ctx_st *pstCtx, dm_in const char *pcDocPath,
                                      dm_in uint64 u64LineNo, dm_in const char *pcLine,
                                      dm_io dc__dr_span_st astSpans[DC__DR_MAX_SPANS],
                                      dm_io size_t *puSpanN)
{
  const char *pcP = pcLine;

  while (NULL != (pcP = strstr(pcP, "<!--")))
  {
    const char *pcClose = strstr(pcP + 4u, "-->");
    const char *pcBody = NULL;
    const char *pcSep = NULL;

    if (NULL == pcClose)
    {
      break;
    }
    dc__dr_add_span(astSpans, puSpanN, (size_t)(pcP - pcLine), (size_t)((pcClose + 3u) - pcLine));
    pcBody = pcP + 4u;
    while ((pcBody < pcClose) && (0 != isspace((unsigned char)*pcBody)))
    {
      pcBody++;
    }
    if (((size_t)(pcClose - pcBody) > 13u) && (0 == strncmp(pcBody, "drift-symbol:", 13u)))
    {
      pcBody += 13u;
      pcSep = strstr(pcBody, "::");
      if ((NULL != pcSep) && (pcSep < pcClose))
      {
        const char *pcPathS = pcBody;
        const char *pcPathE = pcSep;
        const char *pcSymS = pcSep + 2u;
        const char *pcSymE = pcClose;
        dc_sb_st stPath;
        dc_sb_st stSym;

        while ((pcPathS < pcPathE) && (0 != isspace((unsigned char)*pcPathS)))
        {
          pcPathS++;
        }
        while ((pcPathE > pcPathS) && (0 != isspace((unsigned char)pcPathE[-1])))
        {
          pcPathE--;
        }
        while ((pcSymS < pcSymE) && (0 != isspace((unsigned char)*pcSymS)))
        {
          pcSymS++;
        }
        while ((pcSymE > pcSymS) && (0 != isspace((unsigned char)pcSymE[-1])))
        {
          pcSymE--;
        }
        dc_sb_init(&stPath);
        dc_sb_init(&stSym);
        if ((pcPathE > pcPathS) &&
            (DM_TRUE == dc__dr_is_valid_symbol(pcSymS, (size_t)(pcSymE - pcSymS))))
        {
          dc__dr_anchor_st stA;
          (void)dc_sb_append_n(&stPath, pcPathS, (size_t)(pcPathE - pcPathS));
          (void)dc_sb_append_n(&stSym, pcSymS, (size_t)(pcSymE - pcSymS));
          memset(&stA, 0, sizeof(stA));
          stA.pcDocPath = pcDocPath;
          stA.u64DocLine = u64LineNo;
          stA.pcRawTarget = stPath.pcData;
          stA.pcSymbol = stSym.pcData;
          dc__dr_verify_anchor(pstCtx, &stA);
        }
        dc_sb_free(&stSym);
        dc_sb_free(&stPath);
      }
    }
    pcP = pcClose + 3u;
  }
  return;
}

static void dc__dr_scan_md_links(dm_io dc__dr_ctx_st *pstCtx, dm_in const char *pcDocPath,
                                 dm_in uint64 u64LineNo, dm_in const char *pcLine,
                                 dm_io dc__dr_span_st astSpans[DC__DR_MAX_SPANS],
                                 dm_io size_t *puSpanN)
{
  const char *pcP = pcLine;

  while (NULL != (pcP = strstr(pcP, "](")))
  {
    const char *pcOpen = pcP;
    const char *pcStart = pcP + 2u;
    const char *pcEnd = strchr(pcStart, ')');
    const char *pcUrlE = NULL;
    const char *pcHash = NULL;
    bool_t bIsImg = DM_FALSE;
    dc_sb_st stPath;
    dc_sb_st stSym;

    if (NULL == pcEnd)
    {
      break;
    }
    while ((pcOpen > pcLine) && ('[' != pcOpen[-1]) && (']' != pcOpen[-1]))
    {
      pcOpen--;
    }
    if ((pcOpen > pcLine) && ('[' == pcOpen[-1]))
    {
      pcOpen--;
      if ((pcOpen > pcLine) && ('!' == pcOpen[-1]))
      {
        bIsImg = DM_TRUE;
      }
    }
    else
    {
      pcOpen = pcP;
    }
    dc__dr_add_span(astSpans, puSpanN, (size_t)(pcOpen - pcLine), (size_t)((pcEnd + 1u) - pcLine));
    if (DM_TRUE == bIsImg)
    {
      pcP = pcEnd + 1u;
      continue;
    }
    while ((pcStart < pcEnd) && (0 != isspace((unsigned char)*pcStart)))
    {
      pcStart++;
    }
    if ((pcStart < pcEnd) && ('<' == *pcStart))
    {
      pcStart++;
    }
    pcUrlE = pcStart;
    while ((pcUrlE < pcEnd) && (0 == isspace((unsigned char)*pcUrlE)) && ('>' != *pcUrlE))
    {
      pcUrlE++;
    }
    if (pcUrlE > pcStart)
    {
      size_t uUrlLen = (size_t)(pcUrlE - pcStart);
      bool_t bSkip = (('#' == pcStart[0]) ||
                      ((uUrlLen >= 7u) && (0 == strncmp(pcStart, "http://", 7u))) ||
                      ((uUrlLen >= 8u) && (0 == strncmp(pcStart, "https://", 8u))) ||
                      ((uUrlLen >= 7u) && (0 == strncmp(pcStart, "mailto:", 7u))) ||
                      ((uUrlLen >= 15u) && (0 == strncmp(pcStart, "conversation://", 15u))));
      if (DM_FALSE == bSkip)
      {
        const char *pcPathS = pcStart;
        const char *pcPathE = pcUrlE;
        dc__dr_anchor_st stA;

        if ((uUrlLen >= 7u) && (0 == strncmp(pcPathS, "file://", 7u)))
        {
          pcPathS += 7u;
        }
        pcHash = (const char *)memchr(pcPathS, '#', (size_t)(pcPathE - pcPathS));
        if (NULL != pcHash)
        {
          pcPathE = pcHash;
        }
        dc_sb_init(&stPath);
        dc_sb_init(&stSym);
        if (pcPathE > pcPathS)
        {
          (void)dc_sb_append_n(&stPath, pcPathS, (size_t)(pcPathE - pcPathS));
          memset(&stA, 0, sizeof(stA));
          stA.pcDocPath = pcDocPath;
          stA.u64DocLine = u64LineNo;
          stA.pcRawTarget = stPath.pcData;
          if ((NULL != pcHash) && ((pcHash + 1u) < pcUrlE))
          {
            const char *pcFrag = pcHash + 1u;
            size_t uFragLen = (size_t)(pcUrlE - pcFrag);
            if (DM_TRUE == dc__dr_parse_line_spec(pcFrag, uFragLen, DM_TRUE, &stA.u64LineStart,
                                                  &stA.u64LineEnd))
            {
              stA.bHasLines = DM_TRUE;
            }
            else if ((DM_FALSE == dc__dr_is_md_file(stPath.pcData)) &&
                     (DM_TRUE == dc__dr_is_valid_symbol(pcFrag, uFragLen)))
            {
              (void)dc_sb_append_n(&stSym, pcFrag, uFragLen);
              stA.pcSymbol = stSym.pcData;
            }
          }
          dc__dr_verify_anchor(pstCtx, &stA);
        }
        dc_sb_free(&stSym);
        dc_sb_free(&stPath);
      }
    }
    pcP = pcEnd + 1u;
  }
  return;
}

static void dc__dr_scan_inline_anchors(dm_io dc__dr_ctx_st *pstCtx, dm_in const char *pcDocPath,
                                       dm_in uint64 u64LineNo, dm_in const char *pcLine,
                                       dm_in const dc__dr_span_st *pstSpans, dm_in size_t uSpanN)
{
  size_t uLen = strlen(pcLine);
  size_t uI = 0u;

  while (uI < uLen)
  {
    size_t uStart = 0u;
    size_t uEnd = 0u;
    dc_sb_st stPath;
    dc_sb_st stSym;

    if ((DM_TRUE == dc__dr_in_spans(pstSpans, uSpanN, uI)) ||
        (DM_FALSE == dc__dr_is_path_char(pcLine[uI])))
    {
      uI++;
      continue;
    }
    uStart = uI;
    while ((uI < uLen) && (DM_FALSE == dc__dr_in_spans(pstSpans, uSpanN, uI)) &&
           (DM_TRUE == dc__dr_is_path_char(pcLine[uI])))
    {
      uI++;
    }
    uEnd = uI;
    if ((uStart >= 3u) && (0 == memcmp(pcLine + uStart - 3u, "://", 3u)))
    {
      continue;
    }
    if ((uEnd >= uLen) || ((':' != pcLine[uEnd]) && ('#' != pcLine[uEnd])))
    {
      continue;
    }
    dc_sb_init(&stPath);
    dc_sb_init(&stSym);
    (void)dc_sb_append_n(&stPath, pcLine + uStart, uEnd - uStart);
    if (DM_TRUE == dc__dr_is_known_target_path(stPath.pcData))
    {
      dc__dr_anchor_st stA;
      memset(&stA, 0, sizeof(stA));
      stA.pcDocPath = pcDocPath;
      stA.u64DocLine = u64LineNo;
      stA.pcRawTarget = stPath.pcData;

      if ((':' == pcLine[uEnd]) && ((uEnd + 1u) < uLen) && (':' == pcLine[uEnd + 1u]))
      {
        size_t uS = uEnd + 2u;
        size_t uE = uS;
        while ((uE < uLen) && (DM_TRUE == dc__dr_is_ident(pcLine[uE])))
        {
          uE++;
        }
        if ((DM_FALSE == dc__dr_is_md_file(stPath.pcData)) &&
            (DM_TRUE == dc__dr_is_valid_symbol(pcLine + uS, uE - uS)))
        {
          (void)dc_sb_append_n(&stSym, pcLine + uS, uE - uS);
          stA.pcSymbol = stSym.pcData;
          dc__dr_verify_anchor(pstCtx, &stA);
          uI = uE;
        }
      }
      else if ('#' == pcLine[uEnd])
      {
        size_t uS = uEnd + 1u;
        size_t uE = uS;
        while ((uE < uLen) && ((DM_TRUE == dc__dr_is_ident(pcLine[uE])) || ('-' == pcLine[uE])))
        {
          uE++;
        }
        if (DM_TRUE ==
            dc__dr_parse_line_spec(pcLine + uS, uE - uS, DM_TRUE, &stA.u64LineStart, &stA.u64LineEnd))
        {
          stA.bHasLines = DM_TRUE;
          dc__dr_verify_anchor(pstCtx, &stA);
          uI = uE;
        }
        else if ((DM_FALSE == dc__dr_is_md_file(stPath.pcData)) &&
                 (DM_TRUE == dc__dr_is_valid_symbol(pcLine + uS, uE - uS)))
        {
          (void)dc_sb_append_n(&stSym, pcLine + uS, uE - uS);
          stA.pcSymbol = stSym.pcData;
          dc__dr_verify_anchor(pstCtx, &stA);
          uI = uE;
        }
      }
      else if ((':' == pcLine[uEnd]) && ((uEnd + 1u) < uLen) &&
               (0 != isdigit((unsigned char)pcLine[uEnd + 1u])))
      {
        size_t uS = uEnd + 1u;
        size_t uE = uS;
        while ((uE < uLen) && ((0 != isdigit((unsigned char)pcLine[uE])) || ('-' == pcLine[uE])))
        {
          uE++;
        }
        if (((uE >= uLen) || ((':' != pcLine[uE]) && ('/' != pcLine[uE]))) &&
            (DM_TRUE == dc__dr_parse_line_spec(pcLine + uS, uE - uS, DM_FALSE, &stA.u64LineStart,
                                               &stA.u64LineEnd)))
        {
          stA.bHasLines = DM_TRUE;
          dc__dr_verify_anchor(pstCtx, &stA);
          uI = uE;
        }
      }
    }
    dc_sb_free(&stSym);
    dc_sb_free(&stPath);
  }
  return;
}

static bool_t dc__dr_update_fence(dm_in const char *pcLine, dm_io bool_t *pbInFence,
                                  dm_io char *pcFenceCh, dm_io size_t *puFenceLen)
{
  size_t uLead = 0u;
  char cCh = '\0';
  size_t uCnt = 0u;
  const char *pcP = pcLine;

  while ((uLead < 4u) && (' ' == *pcP))
  {
    pcP++;
    uLead++;
  }
  if ((uLead >= 4u) || (('`' != *pcP) && ('~' != *pcP)))
  {
    return DM_FALSE;
  }
  cCh = *pcP;
  while (*pcP == cCh)
  {
    uCnt++;
    pcP++;
  }
  if (uCnt < 3u)
  {
    return DM_FALSE;
  }
  if (DM_FALSE == *pbInFence)
  {
    *pbInFence = DM_TRUE;
    *pcFenceCh = cCh;
    *puFenceLen = uCnt;
    return DM_TRUE;
  }
  if ((cCh == *pcFenceCh) && (uCnt >= *puFenceLen))
  {
    while ('\0' != *pcP)
    {
      if (0 == isspace((unsigned char)*pcP))
      {
        return DM_FALSE;
      }
      pcP++;
    }
    *pbInFence = DM_FALSE;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static dc_err_code_et dc__dr_scan_doc(dm_io dc__dr_ctx_st *pstCtx, dm_in const char *pcDocPath,
                                      dm_out dc_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  size_t uPos = 0u;
  uint64 u64LineNo = 1u;
  bool_t bInFence = DM_FALSE;
  char cFenceCh = '\0';
  size_t uFenceLen = 0u;
  dc_sb_st stLine;

  if (DM_OK != dm_fs_read_file(pcDocPath, DC__DR_MAX_FILE_BYTES, &pcRaw, &uLen))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to read doc file: %s", pcDocPath);
  }
  dc_sb_init(&stLine);
  while ((DC_ERR_OK == pstCtx->eFatal) && (uPos < uLen))
  {
    size_t uEnd = uPos;
    size_t uNext = 0u;
    dc__dr_span_st astSpans[DC__DR_MAX_SPANS];
    size_t uSpanN = 0u;

    while ((uEnd < uLen) && ('\n' != pcRaw[uEnd]))
    {
      uEnd++;
    }
    uNext = (uEnd < uLen) ? (uEnd + 1u) : uLen;
    if ((uEnd > uPos) && ('\r' == pcRaw[uEnd - 1u]))
    {
      uEnd--;
    }
    dc_sb_clear(&stLine);
    (void)dc_sb_append_n(&stLine, pcRaw + uPos, uEnd - uPos);
    if (NULL != stLine.pcData)
    {
      if (DM_FALSE == dc__dr_update_fence(stLine.pcData, &bInFence, &cFenceCh, &uFenceLen))
      {
        if (DM_FALSE == bInFence)
        {
          dc__dr_scan_html_comments(pstCtx, pcDocPath, u64LineNo, stLine.pcData, astSpans, &uSpanN);
          dc__dr_scan_md_links(pstCtx, pcDocPath, u64LineNo, stLine.pcData, astSpans, &uSpanN);
          dc__dr_scan_inline_anchors(pstCtx, pcDocPath, u64LineNo, stLine.pcData, astSpans, uSpanN);
        }
      }
    }
    uPos = uNext;
    u64LineNo++;
  }
  dc_sb_free(&stLine);
  dm_free(pcRaw);
  return pstCtx->eFatal;
}

/* ==========================================================================
 * 4. 文档目录递归收集与公开入口
 * ========================================================================== */

typedef struct
{
  const char *pcDir;
  dc_sv_st *pstOut;
  dc_err_code_et eRc;
} dc__dr_walk_st;

static dc_err_code_et dc__dr_collect_dir(dm_in const char *pcDir, dm_io dc_sv_st *pstOut);

static int dc__dr_walk_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dc__dr_walk_st *pstW = (dc__dr_walk_st *)pvUser;
  dc_sb_st stFull;

  if (('.' == pcName[0]) || (0 == strcmp(pcName, "node_modules")) || (0 == strcmp(pcName, "build")))
  {
    return 0;
  }
  dc_sb_init(&stFull);
  if (DC_ERR_OK != dc_plat_path_join(&stFull, pstW->pcDir, pcName))
  {
    pstW->eRc = DC_ERR_IO;
    dc_sb_free(&stFull);
    return 1;
  }
  if (DC_DIRENT_DIR == iType)
  {
    pstW->eRc = dc__dr_collect_dir(stFull.pcData, pstW->pstOut);
  }
  else if ((DC_DIRENT_FILE == iType) && (DM_TRUE == dc__dr_is_md_file(pcName)))
  {
    if (DM_FALSE == dc_sv_contains(pstW->pstOut, stFull.pcData))
    {
      pstW->eRc = dc_sv_push(pstW->pstOut, stFull.pcData);
    }
  }
  dc_sb_free(&stFull);
  return (DC_ERR_OK == pstW->eRc) ? 0 : 1;
}

static dc_err_code_et dc__dr_collect_dir(dm_in const char *pcDir, dm_io dc_sv_st *pstOut)
{
  dc__dr_walk_st stW;

  stW.pcDir = pcDir;
  stW.pstOut = pstOut;
  stW.eRc = DC_ERR_OK;
  if (DM_OK != dc_plat_scandir(pcDir, dc__dr_walk_cb, &stW))
  {
    return DC_ERR_IO;
  }
  return stW.eRc;
}

void dc_drift_res_init(dm_out dc_drift_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  memset(pstRes, 0, sizeof(*pstRes));
  dc_sb_init(&pstRes->stTextOut);
  return;
}

void dc_drift_res_free(dm_io dc_drift_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  dc_json_free(pstRes->pstReport);
  dc_sb_free(&pstRes->stTextOut);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

dc_err_code_et dc_drift_check_run(dm_in const dc_drift_opt_st *pstOpt,
                                  dm_out dc_drift_res_st *pstRes, dm_out dc_error_st *pstErr)
{
  const char *pcRepo = ".";
  dc_sv_st stDocs;
  dc_sb_st stDetails;
  dc__dr_ctx_st stCtx;
  dc_json_st *pstReport = NULL;
  size_t uI = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pstOpt) || (NULL == pstRes) || (NULL == pstOpt->pstDocPaths) ||
      (0u == pstOpt->pstDocPaths->uLen))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "drift-check requires at least one --doc <file|dir>");
  }
  dc_drift_res_init(pstRes);
  if ((NULL != pstOpt->pcRepoDir) && ('\0' != pstOpt->pcRepoDir[0]))
  {
    pcRepo = pstOpt->pcRepoDir;
  }
  if (DM_FALSE == dc_plat_path_is_dir(pcRepo))
  {
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "drift-check --repo directory not found: %s",
                      pcRepo);
  }

  dc_sv_init(&stDocs);
  dc_sb_init(&stDetails);
  memset(&stCtx, 0, sizeof(stCtx));

  for (uI = 0u; (DC_ERR_OK == eRc) && (uI < pstOpt->pstDocPaths->uLen); uI++)
  {
    const char *pcIn = pstOpt->pstDocPaths->ppcItems[uI];
    if (DM_TRUE == dc_plat_path_is_file(pcIn))
    {
      if (DM_FALSE == dc_sv_contains(&stDocs, pcIn))
      {
        eRc = dc_sv_push(&stDocs, pcIn);
      }
    }
    else if (DM_TRUE == dc_plat_path_is_dir(pcIn))
    {
      eRc = dc__dr_collect_dir(pcIn, &stDocs);
    }
    else
    {
      eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "drift-check --doc path not found: %s", pcIn);
    }
  }

  if (DC_ERR_OK == eRc)
  {
    stCtx.pcRepoDir = pcRepo;
    stCtx.pstDrifts = dc_json_new_arr();
    stCtx.pstDetails = &stDetails;
    pstReport = dc_json_new_obj();
    if ((NULL == stCtx.pstDrifts) || (NULL == pstReport))
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating drift-check report");
    }
  }
  for (uI = 0u; (DC_ERR_OK == eRc) && (uI < stDocs.uLen); uI++)
  {
    eRc = dc__dr_scan_doc(&stCtx, stDocs.ppcItems[uI], pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    bool_t bPass = (0 == stCtx.i64Drifts) ? DM_TRUE : DM_FALSE;
    const dc_jpack_field_st astRoot[] = {
        DC_JP_B("ok", DM_TRUE),
        DC_JP_B("pass", bPass),
        DC_JP_I("docs_scanned", (int64)stDocs.uLen),
        DC_JP_I("anchors_checked", stCtx.i64Anchors),
        DC_JP_I("drift_count", stCtx.i64Drifts),
        DC_JP_J("drifts", stCtx.pstDrifts),
    };
    stCtx.pstDrifts = NULL;
    eRc = dc_jpack(pstReport, astRoot, sizeof(astRoot) / sizeof(astRoot[0]));
    if (DC_ERR_OK == eRc)
    {
      pstRes->bPass = bPass;
      pstRes->i64DocsScanned = (int64)stDocs.uLen;
      pstRes->i64AnchorsChecked = stCtx.i64Anchors;
      pstRes->i64DriftCount = stCtx.i64Drifts;
      pstRes->pstReport = pstReport;
      pstReport = NULL;
      (void)dc_sb_appendf(&pstRes->stTextOut,
                          "drift-check: %s (docs=%lld, anchors=%lld, drifts=%lld)\n",
                          (DM_TRUE == bPass) ? "PASS" : "FAIL", (long long)pstRes->i64DocsScanned,
                          (long long)pstRes->i64AnchorsChecked, (long long)pstRes->i64DriftCount);
      if (stDetails.uLen > 0u)
      {
        (void)dc_sb_append_n(&pstRes->stTextOut, stDetails.pcData, stDetails.uLen);
      }
    }
  }

  dc__dr_fcache_free(&stCtx.stCache);
  dc_json_free(stCtx.pstDrifts);
  dc_json_free(pstReport);
  dc_sb_free(&stDetails);
  dc_sv_free(&stDocs);
  if (DC_ERR_OK != eRc)
  {
    dc_drift_res_free(pstRes);
  }
  return eRc;
}
