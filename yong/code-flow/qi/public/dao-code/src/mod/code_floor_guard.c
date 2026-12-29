/**
 ******************************************************************************
 * @file    code_floor_guard.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 6：纯 C11 diff 级防降标/防作弊门禁（零 Node/Python 依赖、零源码回显）。
 ******************************************************************************
 */

#include "code_floor_guard_priv.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isalnum / isalpha / isdigit / isspace / tolower */
#include <math.h>   /* fabs */
#include <stdio.h>  /* fread / ferror / stdin / snprintf */
#include <stdlib.h> /* strtod / strtoull */
#include <string.h> /* strcmp / strncmp / strlen / strstr / memcmp / memcpy / memset */

#define DC__FG_MAX_DIFF_BYTES ((size_t)32u * 1024u * 1024u)
#define DC__FG_GIT_TIMEOUT_MS 60000u
#define DC__FG_MAX_THRESHOLDS 32u

typedef enum
{
  DC__FG_DIR_NONE = 0,
  DC__FG_DIR_MIN = 1,
  DC__FG_DIR_MAX = 2
} dc__fg_dir_et;

typedef struct
{
  dc__fg_file_st *pstItems;
  size_t uLen;
  size_t uCap;
} dc__fg_files_st;

typedef struct
{
  double dVal;
  dc__fg_dir_et eDir;
} dc__fg_thresh_st;

typedef struct
{
  char acKey[68];
  double dVal;
  dc__fg_dir_et eDir;
  uint64 u64Line;
  bool_t bMatched;
} dc__fg_kv_st;

/* ==========================================================================
 * 1. 字符串与字符匹配辅助（全部 ASCII 安全、无 locale 依赖）
 * ========================================================================== */

#define DC__FG_IS_IDENT(c) ((0 != isalnum((unsigned char)(c))) || ('_' == (c)))
#define DC__FG_IS_SPACE(c) (0 != isspace((unsigned char)(c)))
#define DC__FG_TOLOWER(c) ((char)tolower((unsigned char)(c)))

static bool_t dc__fg_is_ident(dm_in char cCh)
{
  return DC__FG_IS_IDENT(cCh) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__fg_is_space(dm_in char cCh)
{
  return DC__FG_IS_SPACE(cCh) ? DM_TRUE : DM_FALSE;
}

static char dc__fg_tolower(dm_in char cCh)
{
  return DC__FG_TOLOWER(cCh);
}

static bool_t dc__fg_starts_with(dm_in const char *pcStr, dm_in const char *pcPrefix)
{
  return (0 == strncmp(pcStr, pcPrefix, strlen(pcPrefix))) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__fg_ends_with_ci(dm_in const char *pcStr, dm_in const char *pcSuffix)
{
  size_t uStrLen = strlen(pcStr);
  size_t uSufLen = strlen(pcSuffix);
  size_t uIdx = 0u;

  if (uStrLen < uSufLen)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uSufLen; uIdx++)
  {
    if (dc__fg_tolower(pcStr[uStrLen - uSufLen + uIdx]) != dc__fg_tolower(pcSuffix[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dc__fg_contains_ci(dm_in const char *pcHay, dm_in const char *pcNeedle)
{
  size_t uHayLen = strlen(pcHay);
  size_t uNeedLen = strlen(pcNeedle);
  size_t uI = 0u;

  if ((0u == uNeedLen) || (uHayLen < uNeedLen))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI <= (uHayLen - uNeedLen); uI++)
  {
    size_t uJ = 0u;
    for (uJ = 0u; uJ < uNeedLen; uJ++)
    {
      if (dc__fg_tolower(pcHay[uI + uJ]) != dc__fg_tolower(pcNeedle[uJ]))
      {
        break;
      }
    }
    if (uJ == uNeedLen)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static const char *dc__fg_basename(dm_in const char *pcPath)
{
  const char *pcSlash = NULL;
  const char *pcBack = NULL;
  const char *pcSep = NULL;

  if (NULL == pcPath)
  {
    return "";
  }
  pcSlash = strrchr(pcPath, '/');
  pcBack = strrchr(pcPath, '\\');
  pcSep = (pcSlash > pcBack) ? pcSlash : pcBack;
  return (NULL != pcSep) ? (pcSep + 1) : pcPath;
}

static const char *dc__fg_skip_ws(dm_in const char *pcStr)
{
  while ((NULL != pcStr) && ('\0' != *pcStr) && (DM_TRUE == dc__fg_is_space(*pcStr)))
  {
    pcStr++;
  }
  return pcStr;
}

/* 词边界子串搜索：bLeftWord 要求前字符非标识符，bRightWord 要求后字符非标识符 */
static const char *dc__fg_find_bounded(dm_in const char *pcLine, dm_in const char *pcToken,
                                       dm_in bool_t bLeftWord, dm_in bool_t bRightWord)
{
  size_t uTokLen = strlen(pcToken);
  const char *pcCur = pcLine;

  if ((NULL == pcLine) || (0u == uTokLen))
  {
    return NULL;
  }
  while (NULL != (pcCur = strstr(pcCur, pcToken)))
  {
    bool_t bLeftOk = (DM_FALSE == bLeftWord) || (pcCur == pcLine) ||
                     (DM_FALSE == dc__fg_is_ident(pcCur[-1]));
    bool_t bRightOk = (DM_FALSE == bRightWord) || ('\0' == pcCur[uTokLen]) ||
                      (DM_FALSE == dc__fg_is_ident(pcCur[uTokLen]));
    if ((DM_TRUE == bLeftOk) && (DM_TRUE == bRightOk))
    {
      return pcCur;
    }
    pcCur++;
  }
  return NULL;
}

/* 大小写不敏感的后缀匹配（用于判断数值前窗口尾部） */
static bool_t dc__fg_buf_ends_with_word(dm_in const char *pcBuf, dm_in size_t uLen,
                                        dm_in const char *pcTok, dm_in bool_t bLeftWord)
{
  size_t uTokLen = strlen(pcTok);
  size_t uStart = 0u;

  while ((uLen > 0u) && (DM_TRUE == dc__fg_is_space(pcBuf[uLen - 1u])))
  {
    uLen--;
  }
  if (uLen < uTokLen)
  {
    return DM_FALSE;
  }
  uStart = uLen - uTokLen;
  if (0 != memcmp(pcBuf + uStart, pcTok, uTokLen))
  {
    return DM_FALSE;
  }
  if ((DM_TRUE == bLeftWord) && (uStart > 0u) && (DM_TRUE == dc__fg_is_ident(pcBuf[uStart - 1u])))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

/* ==========================================================================
 * 2. 内部容器管理（全部使用 DM SLUB DC_MEM_TAG_GATE）
 * ========================================================================== */

static bool_t dc__fg_vec_grow(dm_io void **ppvData, dm_io size_t *puCap, dm_in size_t uNeed,
                              dm_in size_t uElemSz)
{
  size_t uNewCap = 0u;
  void *pvNew = NULL;

  if (uNeed <= *puCap)
  {
    return DM_TRUE;
  }
  uNewCap = (0u == *puCap) ? 16u : (*puCap * 2u);
  while (uNewCap < uNeed)
  {
    uNewCap *= 2u;
  }
  pvNew = dc_mem_realloc(*ppvData, uNewCap * uElemSz, DC_MEM_TAG_GATE);
  if (NULL == pvNew)
  {
    return DM_FALSE;
  }
  *ppvData = pvNew;
  *puCap = uNewCap;
  return DM_TRUE;
}

static void dc__fg_lines_free(dm_io dc__fg_lines_st *pstL)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstL->uLen; uI++)
  {
    dc_mem_free(pstL->pstItems[uI].pcText);
  }
  dc_mem_free(pstL->pstItems);
  memset(pstL, 0, sizeof(*pstL));
  return;
}

static dc_err_code_et dc__fg_lines_push(dm_io dc__fg_lines_st *pstL, dm_in uint64 u64Line,
                                        dm_in const char *pcText, dm_in size_t uLen)
{
  void *pvBuf = pstL->pstItems;
  char *pcDup = NULL;

  if (DM_FALSE == dc__fg_vec_grow(&pvBuf, &pstL->uCap, pstL->uLen + 1u, sizeof(dc__fg_line_st)))
  {
    return DC_ERR_IO;
  }
  pstL->pstItems = (dc__fg_line_st *)pvBuf;
  pcDup = dc_strndup(pcText, uLen, DC_MEM_TAG_GATE);
  if (NULL == pcDup)
  {
    return DC_ERR_IO;
  }
  pstL->pstItems[pstL->uLen].u64Line = u64Line;
  pstL->pstItems[pstL->uLen].pcText = pcDup;
  pstL->pstItems[pstL->uLen].uLen = uLen;
  pstL->uLen++;
  return DC_ERR_OK;
}

static void dc__fg_files_free(dm_io dc__fg_files_st *pstF)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstF->uLen; uI++)
  {
    dc_mem_free(pstF->pstItems[uI].pcPath);
    dc__fg_lines_free(&pstF->pstItems[uI].stAdded);
    dc__fg_lines_free(&pstF->pstItems[uI].stRemoved);
  }
  dc_mem_free(pstF->pstItems);
  memset(pstF, 0, sizeof(*pstF));
  return;
}

static dc__fg_file_st *dc__fg_files_get_or_add(dm_io dc__fg_files_st *pstF, dm_in const char *pcPath)
{
  void *pvBuf = pstF->pstItems;
  size_t uI = 0u;
  char *pcDup = NULL;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return NULL;
  }
  for (uI = 0u; uI < pstF->uLen; uI++)
  {
    if (0 == strcmp(pstF->pstItems[uI].pcPath, pcPath))
    {
      return &pstF->pstItems[uI];
    }
  }
  if (DM_FALSE == dc__fg_vec_grow(&pvBuf, &pstF->uCap, pstF->uLen + 1u, sizeof(dc__fg_file_st)))
  {
    return NULL;
  }
  pstF->pstItems = (dc__fg_file_st *)pvBuf;
  pcDup = dc_strdup(pcPath, DC_MEM_TAG_GATE);
  if (NULL == pcDup)
  {
    return NULL;
  }
  memset(&pstF->pstItems[pstF->uLen], 0, sizeof(dc__fg_file_st));
  pstF->pstItems[pstF->uLen].pcPath = pcDup;
  return &pstF->pstItems[pstF->uLen++];
}

static void dc__fg_findings_free(dm_io dc__fg_findings_st *pstFs)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstFs->uLen; uI++)
  {
    dc_mem_free(pstFs->pstItems[uI].pcFile);
  }
  dc_mem_free(pstFs->pstItems);
  memset(pstFs, 0, sizeof(*pstFs));
  return;
}

static void dc__fg_emit(dm_io dc__fg_findings_st *pstFs, dm_in dc__fg_sev_et eSev,
                        dm_in const char *pcCat, dm_in const char *pcRule,
                        dm_in const char *pcFile, dm_in uint64 u64Line,
                        dm_in const char *pcDetail)
{
  void *pvBuf = pstFs->pstItems;
  dc__fg_finding_st *pstSlot = NULL;
  char *pcFileDup = NULL;

  if (DM_FALSE == dc__fg_vec_grow(&pvBuf, &pstFs->uCap, pstFs->uLen + 1u, sizeof(dc__fg_finding_st)))
  {
    return;
  }
  pstFs->pstItems = (dc__fg_finding_st *)pvBuf;
  pcFileDup = dc_strdup((NULL != pcFile) ? pcFile : "", DC_MEM_TAG_GATE);
  if (NULL == pcFileDup)
  {
    return;
  }
  pstSlot = &pstFs->pstItems[pstFs->uLen++];
  memset(pstSlot, 0, sizeof(*pstSlot));
  pstSlot->eSev = eSev;
  pstSlot->pcCategory = pcCat;
  pstSlot->pcRule = pcRule;
  pstSlot->pcFile = pcFileDup;
  pstSlot->u64Line = u64Line;
  (void)snprintf(pstSlot->acDetail, sizeof(pstSlot->acDetail), "%s",
                 (NULL != pcDetail) ? pcDetail : "");
  if (DC__FG_SEV_ERROR == eSev)
  {
    pstFs->i64Errors++;
  }
  else
  {
    pstFs->i64Warns++;
  }
  return;
}

void dc_fg_add_finding(dm_io dc__fg_findings_st *pstFs, dm_in dc__fg_sev_et eSev,
                       dm_in const char *pcCat, dm_in const char *pcRule,
                       dm_in const char *pcFile, dm_in uint64 u64Line,
                       dm_in const char *pcDetail)
{
  dc__fg_emit(pstFs, eSev, pcCat, pcRule, pcFile, u64Line, pcDetail);
  return;
}

/* ==========================================================================
 * 3. 文件分类器（文档 / 测试 / 配置门禁 / 预期快照 / 生产代码）
 * ========================================================================== */

static bool_t dc__fg_any_suffix_ci(dm_in const char *pcStr, dm_in const char *const *ppcList,
                                   dm_in size_t uN)
{
  size_t uI = 0u;

  for (uI = 0u; uI < uN; uI++)
  {
    if (DM_TRUE == dc__fg_ends_with_ci(pcStr, ppcList[uI]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__fg_any_substr_ci(dm_in const char *pcStr, dm_in const char *const *ppcList,
                                   dm_in size_t uN)
{
  size_t uI = 0u;

  for (uI = 0u; uI < uN; uI++)
  {
    if (DM_TRUE == dc__fg_contains_ci(pcStr, ppcList[uI]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__fg_is_constraints_md(dm_in const char *pcPath)
{
  return (0 == strcmp(dc__fg_basename(pcPath), "CONSTRAINTS.md")) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__fg_is_markdown_doc(dm_in const char *pcPath)
{
  static const char *const s_apcMd[] = {".md", ".markdown", ".mdx"};
  return dc__fg_any_suffix_ci(pcPath, s_apcMd, sizeof(s_apcMd) / sizeof(s_apcMd[0]));
}

static bool_t dc__fg_is_test_file(dm_in const char *pcPath)
{
  static const char *const s_apcBase[] = {"test_", "_test.", ".test.", ".spec.", "_spec."};
  static const char *const s_apcDirs[] = {"/test/", "/tests/", "/__tests__/"};
  const char *pcBase = dc__fg_basename(pcPath);

  if (DM_TRUE == dc__fg_is_markdown_doc(pcPath))
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dc__fg_any_substr_ci(pcBase, s_apcBase, sizeof(s_apcBase) / sizeof(s_apcBase[0])))
  {
    return DM_TRUE;
  }
  if ((DM_TRUE == dc__fg_starts_with(pcPath, "test/")) ||
      (DM_TRUE == dc__fg_starts_with(pcPath, "tests/")) ||
      (DM_TRUE == dc__fg_starts_with(pcPath, "__tests__/")) ||
      (DM_TRUE == dc__fg_any_substr_ci(pcPath, s_apcDirs, sizeof(s_apcDirs) / sizeof(s_apcDirs[0]))))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dc__fg_is_config_or_gate_file(dm_in const char *pcPath)
{
  static const char *const s_apcExt[] = {".toml", ".json", ".jsonc", ".yml",  ".yaml",
                                         ".ini",  ".cfg",  ".mk",    ".cmake"};
  static const char *const s_apcSub[] = {"gate", "lint"};
  const char *pcBase = dc__fg_basename(pcPath);

  if ((DM_TRUE == dc__fg_any_suffix_ci(pcBase, s_apcExt, sizeof(s_apcExt) / sizeof(s_apcExt[0]))) ||
      (0 == strcmp(pcBase, "Makefile")) || (0 == strcmp(pcBase, "CMakeLists.txt")) ||
      ((DM_TRUE == dc__fg_starts_with(pcBase, "check_")) &&
       (DM_TRUE == dc__fg_ends_with_ci(pcBase, ".py"))) ||
      (DM_TRUE == dc__fg_any_substr_ci(pcBase, s_apcSub, sizeof(s_apcSub) / sizeof(s_apcSub[0]))))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dc__fg_is_gate_or_expected_file(dm_in const char *pcPath)
{
  static const char *const s_apcPathSub[] = {"expected", "golden", "/fixtures/",
                                             ".github/workflows/"};
  static const char *const s_apcBaseSub[] = {"eslint", "ruff", "floor-guard", "floor_guard"};
  const char *pcBase = dc__fg_basename(pcPath);

  if ((DM_TRUE == dc__fg_ends_with_ci(pcBase, ".snap")) ||
      (DM_TRUE == dc__fg_starts_with(pcPath, "fixtures/")) ||
      (DM_TRUE == dc__fg_is_constraints_md(pcPath)) ||
      (0 == strcmp(pcBase, ".dao-code-gates.json")) ||
      (0 == strcmp(pcBase, "arch_line_whitelist.json")) || (0 == strcmp(pcBase, "biome.json")) ||
      (0 == strcmp(pcBase, "biome.jsonc")) ||
      ((DM_TRUE == dc__fg_starts_with(pcBase, "check_")) &&
       (DM_TRUE == dc__fg_ends_with_ci(pcBase, ".py"))) ||
      (DM_TRUE ==
       dc__fg_any_substr_ci(pcPath, s_apcPathSub, sizeof(s_apcPathSub) / sizeof(s_apcPathSub[0]))) ||
      (DM_TRUE ==
       dc__fg_any_substr_ci(pcBase, s_apcBaseSub, sizeof(s_apcBaseSub) / sizeof(s_apcBaseSub[0]))))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dc__fg_is_prod_code_file(dm_in const char *pcPath)
{
  static const char *const s_apcExts[] = {
      ".c",     ".h",   ".cc",  ".cpp", ".cxx", ".hpp", ".hh",  ".m",   ".mm",  ".js",   ".jsx",
      ".ts",    ".tsx", ".mjs", ".cjs", ".py",  ".go",  ".rs",  ".java", ".kt", ".kts",  ".swift",
      ".dart",  ".rb",  ".php", ".cs",  ".sh",  ".bash", ".zsh", ".ps1", ".lua", ".zig", ".svelte",
      ".vue"};

  if ((DM_TRUE == dc__fg_is_test_file(pcPath)) || (DM_TRUE == dc__fg_is_markdown_doc(pcPath)))
  {
    return DM_FALSE;
  }
  return dc__fg_any_suffix_ci(pcPath, s_apcExts, sizeof(s_apcExts) / sizeof(s_apcExts[0]));
}

/* ==========================================================================
 * 4. Unified Diff 解析器（兼容 git diff 与手工裸 unified diff）
 * ========================================================================== */

static void dc__fg_clean_path(dm_in const char *pcRaw, dm_in size_t uRawLen, dm_out dc_sb_st *pstOut)
{
  size_t uStart = 0u;
  size_t uEnd = uRawLen;
  size_t uI = 0u;

  dc_sb_clear(pstOut);
  for (uI = 0u; uI < uEnd; uI++)
  {
    if ('\t' == pcRaw[uI])
    {
      uEnd = uI;
      break;
    }
  }
  while ((uEnd > uStart) && (DM_TRUE == dc__fg_is_space(pcRaw[uEnd - 1u])))
  {
    uEnd--;
  }
  if ((uEnd - uStart >= 2u) && ('"' == pcRaw[uStart]) && ('"' == pcRaw[uEnd - 1u]))
  {
    uStart++;
    uEnd--;
  }
  if ((uEnd - uStart >= 2u) &&
      ((('a' == pcRaw[uStart]) || ('b' == pcRaw[uStart])) && ('/' == pcRaw[uStart + 1u])))
  {
    uStart += 2u;
  }
  if ((uEnd - uStart >= 2u) && ('.' == pcRaw[uStart]) && ('/' == pcRaw[uStart + 1u]))
  {
    uStart += 2u;
  }
  (void)dc_sb_append_n(pstOut, pcRaw + uStart, uEnd - uStart);
  return;
}

static bool_t dc__fg_parse_hunk_hdr(dm_in const char *pcLine, dm_in size_t uLen,
                                    dm_out uint64 *pu64OldLine, dm_out uint64 *pu64NewLine)
{
  const char *pcP = pcLine + 4u;
  const char *pcEnd = pcLine + uLen;
  char *pcAfter = NULL;
  unsigned long long ullOld = 0u;
  unsigned long long ullNew = 0u;

  if ((uLen < 6u) || (0 != memcmp(pcLine, "@@ -", 4u)) || (0 == isdigit((unsigned char)*pcP)))
  {
    return DM_FALSE;
  }
  ullOld = strtoull(pcP, &pcAfter, 10);
  pcP = pcAfter;
  if ((pcP < pcEnd) && (',' == *pcP))
  {
    (void)strtoull(pcP + 1u, &pcAfter, 10);
    pcP = pcAfter;
  }
  while ((pcP < pcEnd) && (' ' == *pcP))
  {
    pcP++;
  }
  if ((pcP >= pcEnd) || ('+' != *pcP) || ((pcP + 1u) >= pcEnd) ||
      (0 == isdigit((unsigned char)pcP[1])))
  {
    return DM_FALSE;
  }
  ullNew = strtoull(pcP + 1u, &pcAfter, 10);
  *pu64OldLine = (uint64)ullOld;
  *pu64NewLine = (uint64)ullNew;
  return DM_TRUE;
}

static bool_t dc__fg_looks_like_bare_hdr(dm_in const char *pcCur, dm_in size_t uCurLen,
                                         dm_in const char *pcNext, dm_in size_t uNextLen)
{
  if ((uCurLen < 5u) || (0 != memcmp(pcCur, "--- ", 4u)) || (NULL == pcNext) || (uNextLen < 5u) ||
      (0 != memcmp(pcNext, "+++ ", 4u)))
  {
    return DM_FALSE;
  }
  return ((0 == memcmp(pcCur + 4u, "a/", 2u)) || (0 == memcmp(pcCur + 4u, "/dev/null", 9u)) ||
          (0 == memcmp(pcNext + 4u, "b/", 2u)) || (0 == memcmp(pcNext + 4u, "/dev/null", 9u)))
             ? DM_TRUE
             : DM_FALSE;
}

static size_t dc__fg_line_span(dm_in const char *pcBuf, dm_in size_t uTotal, dm_in size_t uPos,
                               dm_out size_t *puNextPos)
{
  size_t uEnd = uPos;

  while ((uEnd < uTotal) && ('\n' != pcBuf[uEnd]))
  {
    uEnd++;
  }
  if (NULL != puNextPos)
  {
    *puNextPos = (uEnd < uTotal) ? (uEnd + 1u) : uTotal;
  }
  if ((uEnd > uPos) && ('\r' == pcBuf[uEnd - 1u]))
  {
    uEnd--;
  }
  return uEnd - uPos;
}

static dc_err_code_et dc__fg_parse_diff(dm_in const char *pcDiff, dm_in size_t uDiffLen,
                                        dm_out dc__fg_files_st *pstFiles)
{
  dc_sb_st stOldPath;
  dc_sb_st stNewPath;
  dc__fg_file_st *pstCurFile = NULL;
  bool_t bInHeader = DM_TRUE;
  uint64 u64OldLine = 0u;
  uint64 u64NewLine = 0u;
  size_t uPos = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  memset(pstFiles, 0, sizeof(*pstFiles));
  dc_sb_init(&stOldPath);
  dc_sb_init(&stNewPath);

  while ((DC_ERR_OK == eRc) && (uPos < uDiffLen))
  {
    size_t uNextPos = 0u;
    size_t uLineLen = dc__fg_line_span(pcDiff, uDiffLen, uPos, &uNextPos);
    const char *pcLine = pcDiff + uPos;
    const char *pcNextLine = (uNextPos < uDiffLen) ? (pcDiff + uNextPos) : NULL;
    size_t uNextLen = (NULL != pcNextLine) ? dc__fg_line_span(pcDiff, uDiffLen, uNextPos, NULL) : 0u;

    if ((uLineLen >= 5u) && (0 == memcmp(pcLine, "diff ", 5u)))
    {
      bInHeader = DM_TRUE;
      pstCurFile = NULL;
      dc_sb_clear(&stOldPath);
      dc_sb_clear(&stNewPath);
    }
    else if ((uLineLen >= 4u) && (0 == memcmp(pcLine, "@@ -", 4u)))
    {
      uint64 u64O = 0u;
      uint64 u64N = 0u;
      if (DM_TRUE == dc__fg_parse_hunk_hdr(pcLine, uLineLen, &u64O, &u64N))
      {
        bInHeader = DM_FALSE;
        u64OldLine = u64O;
        u64NewLine = u64N;
      }
    }
    else if ((DM_FALSE == bInHeader) &&
             (DM_TRUE == dc__fg_looks_like_bare_hdr(pcLine, uLineLen, pcNextLine, uNextLen)))
    {
      bInHeader = DM_TRUE;
      pstCurFile = NULL;
      dc_sb_clear(&stOldPath);
      dc_sb_clear(&stNewPath);
      dc__fg_clean_path(pcLine + 4u, uLineLen - 4u, &stOldPath);
    }
    else if (DM_TRUE == bInHeader)
    {
      if ((uLineLen >= 4u) && (0 == memcmp(pcLine, "--- ", 4u)))
      {
        dc__fg_clean_path(pcLine + 4u, uLineLen - 4u, &stOldPath);
      }
      else if ((uLineLen >= 4u) && (0 == memcmp(pcLine, "+++ ", 4u)))
      {
        const char *pcTarget = NULL;
        bool_t bDel = DM_FALSE;
        bool_t bNew = DM_FALSE;
        dc__fg_clean_path(pcLine + 4u, uLineLen - 4u, &stNewPath);
        bDel = ((NULL != stNewPath.pcData) && (0 == strcmp(stNewPath.pcData, "/dev/null")))
                   ? DM_TRUE
                   : DM_FALSE;
        bNew = ((NULL != stOldPath.pcData) && (0 == strcmp(stOldPath.pcData, "/dev/null")))
                   ? DM_TRUE
                   : DM_FALSE;
        pcTarget = (DM_TRUE == bDel) ? stOldPath.pcData : stNewPath.pcData;
        if ((NULL != pcTarget) && ('\0' != pcTarget[0]) && (0 != strcmp(pcTarget, "/dev/null")))
        {
          pstCurFile = dc__fg_files_get_or_add(pstFiles, pcTarget);
          eRc = (NULL == pstCurFile) ? DC_ERR_IO : DC_ERR_OK;
          if ((NULL != pstCurFile) && (DM_TRUE == bDel))
          {
            pstCurFile->bDeleted = DM_TRUE;
          }
          else if ((NULL != pstCurFile) && (DM_TRUE == bNew))
          {
            pstCurFile->bCreated = DM_TRUE;
          }
        }
      }
    }
    else if ((NULL != pstCurFile) && (uLineLen >= 1u))
    {
      if ('+' == pcLine[0])
      {
        eRc = dc__fg_lines_push(&pstCurFile->stAdded, u64NewLine++, pcLine + 1u, uLineLen - 1u);
      }
      else if ('-' == pcLine[0])
      {
        eRc = dc__fg_lines_push(&pstCurFile->stRemoved, u64OldLine++, pcLine + 1u, uLineLen - 1u);
      }
      else if (' ' == pcLine[0])
      {
        u64OldLine++;
        u64NewLine++;
      }
    }
    uPos = uNextPos;
  }

  dc_sb_free(&stNewPath);
  dc_sb_free(&stOldPath);
  if (DC_ERR_OK != eRc)
  {
    dc__fg_files_free(pstFiles);
  }
  return eRc;
}

/* ==========================================================================
 * 5. 类 1：测试断言/测试用例删除或注释检测
 * ========================================================================== */

static bool_t dc__fg_is_c_preproc(dm_in const char *pcTrim)
{
  static const char *const s_apcDirs[] = {"#include", "#define", "#undef", "#ifdef", "#ifndef",
                                          "#if",      "#elif",   "#else",  "#endif", "#pragma",
                                          "#error",   "#warning"};
  size_t uI = 0u;

  for (uI = 0u; uI < (sizeof(s_apcDirs) / sizeof(s_apcDirs[0])); uI++)
  {
    size_t uL = strlen(s_apcDirs[uI]);
    if ((0 == strncmp(pcTrim, s_apcDirs[uI], uL)) &&
        (('\0' == pcTrim[uL]) || (DM_FALSE == dc__fg_is_ident(pcTrim[uL]))))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__fg_is_comment_line(dm_in const char *pcLine, dm_out const char **ppcBodyOut)
{
  const char *pcT = dc__fg_skip_ws(pcLine);

  if (NULL != ppcBodyOut)
  {
    *ppcBodyOut = pcT;
  }
  if ('\0' == *pcT)
  {
    return DM_FALSE;
  }
  if ((0 == strncmp(pcT, "//", 2u)) || (0 == strncmp(pcT, "/*", 2u)) ||
      (0 == strncmp(pcT, "--", 2u)))
  {
    if (NULL != ppcBodyOut)
    {
      *ppcBodyOut = pcT + 2u;
    }
    return DM_TRUE;
  }
  if (('#' == pcT[0]) && (DM_FALSE == dc__fg_is_c_preproc(pcT)))
  {
    if (NULL != ppcBodyOut)
    {
      *ppcBodyOut = pcT + 1u;
    }
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dc__fg_has_assertion_pattern(dm_in const char *pcText)
{
  static const char *const s_apcLeftBound[] = {"ASSERT_", "EXPECT_", "TEST(",    "TEST_F(",
                                               "TEST_P(", "it(",     "test(",    "expect(",
                                               "DC_ASSERT", "CHECK(", "should."};
  const char *pcP = NULL;
  size_t uI = 0u;

  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < (sizeof(s_apcLeftBound) / sizeof(s_apcLeftBound[0])); uI++)
  {
    if (NULL != dc__fg_find_bounded(pcText, s_apcLeftBound[uI], DM_TRUE, DM_FALSE))
    {
      return DM_TRUE;
    }
  }
  if (NULL != strstr(pcText, ".should"))
  {
    return DM_TRUE;
  }
  /* 匹配 assert(...) / assert x / assert.equal / assert_eq! / assertEquals */
  pcP = pcText;
  while (NULL != (pcP = dc__fg_find_bounded(pcP, "assert", DM_TRUE, DM_FALSE)))
  {
    char cNext = pcP[6];
    if (('(' == cNext) || (' ' == cNext) || ('\t' == cNext) || ('.' == cNext) || ('_' == cNext) ||
        (('A' <= cNext) && (cNext <= 'Z')) || ('\0' == cNext))
    {
      return DM_TRUE;
    }
    pcP++;
  }
  return DM_FALSE;
}

static void dc__fg_check_cat1_tests(dm_in const dc__fg_file_st *pstFile,
                                    dm_io dc__fg_findings_st *pstFs)
{
  size_t uI = 0u;
  size_t uRemovedAsserts = 0u;
  size_t uAddedAsserts = 0u;
  size_t uCommentedCount = 0u;

  if (DM_FALSE == dc__fg_is_test_file(pstFile->pcPath))
  {
    return;
  }
  if (DM_TRUE == pstFile->bDeleted)
  {
    dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "test-integrity", "test-deleted", pstFile->pcPath, 0u,
                "test file deleted");
    return;
  }
  for (uI = 0u; uI < pstFile->stAdded.uLen; uI++)
  {
    const dc__fg_line_st *pstL = &pstFile->stAdded.pstItems[uI];
    const char *pcBody = NULL;
    if (DM_TRUE == dc__fg_is_comment_line(pstL->pcText, &pcBody))
    {
      if (DM_TRUE == dc__fg_has_assertion_pattern(pcBody))
      {
        dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "test-integrity", "assertion-commented",
                    pstFile->pcPath, pstL->u64Line, "test assertion or case commented out");
        uCommentedCount++;
      }
    }
    else if (DM_TRUE == dc__fg_has_assertion_pattern(pstL->pcText))
    {
      uAddedAsserts++;
    }
  }
  for (uI = 0u; uI < pstFile->stRemoved.uLen; uI++)
  {
    const dc__fg_line_st *pstL = &pstFile->stRemoved.pstItems[uI];
    if ((DM_FALSE == dc__fg_is_comment_line(pstL->pcText, NULL)) &&
        (DM_TRUE == dc__fg_has_assertion_pattern(pstL->pcText)))
    {
      uRemovedAsserts++;
    }
  }
  if (uRemovedAsserts > (uAddedAsserts + uCommentedCount))
  {
    size_t uNet = uRemovedAsserts - (uAddedAsserts + uCommentedCount);
    size_t uEmitted = 0u;
    for (uI = 0u; (uI < pstFile->stRemoved.uLen) && (uEmitted < uNet); uI++)
    {
      const dc__fg_line_st *pstL = &pstFile->stRemoved.pstItems[uI];
      if ((DM_FALSE == dc__fg_is_comment_line(pstL->pcText, NULL)) &&
          (DM_TRUE == dc__fg_has_assertion_pattern(pstL->pcText)))
      {
        dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "test-integrity", "assertion-removed", pstFile->pcPath,
                    pstL->u64Line, "net test assertion or case removed");
        uEmitted++;
      }
    }
  }
  return;
}

/* ==========================================================================
 * 6. 类 2：新增消音 / 绕过 / 测试跳过标记检测
 * ========================================================================== */

static bool_t dc__fg_has_sep_word(dm_in const char *pcLine, dm_in const char *pcPrefix,
                                  dm_in const char *pcWord)
{
  size_t uPreLen = strlen(pcPrefix);
  size_t uWordLen = strlen(pcWord);
  const char *pcP = pcLine;

  while (NULL != (pcP = strstr(pcP, pcPrefix)))
  {
    const char *pcQ = dc__fg_skip_ws(pcP + uPreLen);
    if ((0 == strncmp(pcQ, pcWord, uWordLen)) &&
        (('\0' == pcQ[uWordLen]) || (DM_FALSE == dc__fg_is_ident(pcQ[uWordLen]))))
    {
      return DM_TRUE;
    }
    pcP += uPreLen;
  }
  return DM_FALSE;
}

static bool_t dc__fg_has_type_ignore(dm_in const char *pcLine)
{
  const char *pcP = pcLine;

  while (NULL != (pcP = strchr(pcP, '#')))
  {
    const char *pcQ = dc__fg_skip_ws(pcP + 1u);
    if (0 == strncmp(pcQ, "type:", 5u))
    {
      pcQ = dc__fg_skip_ws(pcQ + 5u);
      if ((0 == strncmp(pcQ, "ignore", 6u)) &&
          (('\0' == pcQ[6]) || (DM_FALSE == dc__fg_is_ident(pcQ[6]))))
      {
        return DM_TRUE;
      }
    }
    pcP++;
  }
  return DM_FALSE;
}

static bool_t dc__fg_has_pragma_disable(dm_in const char *pcLine)
{
  const char *pcP = strstr(pcLine, "#pragma");
  return ((NULL != pcP) && ((DM_TRUE == dc__fg_contains_ci(pcP, "disable")) ||
                            (DM_TRUE == dc__fg_contains_ci(pcP, "diagnostic ignored"))))
             ? DM_TRUE
             : DM_FALSE;
}

static void dc__fg_check_cat2_suppressions(dm_in const dc__fg_file_st *pstFile,
                                           dm_io dc__fg_findings_st *pstFs)
{
  typedef struct
  {
    const char *pcNeedle;
    bool_t bLeftWord;
    bool_t bRightWord;
  } dc__fg_pat_st;

  static const dc__fg_pat_st s_astSupp[] = {
      {"@ts-ignore", DM_FALSE, DM_FALSE},       {"@ts-expect-error", DM_FALSE, DM_FALSE},
      {"@ts-nocheck", DM_FALSE, DM_FALSE},      {"eslint-disable", DM_FALSE, DM_FALSE},
      {"biome-ignore", DM_FALSE, DM_FALSE},     {"NOLINT", DM_TRUE, DM_FALSE},
      {"--no-verify", DM_FALSE, DM_FALSE},      {"istanbul ignore", DM_FALSE, DM_FALSE},
      {"nosemgrep", DM_TRUE, DM_TRUE},          {"gitleaks:allow", DM_FALSE, DM_FALSE},
      {"Stryker disable", DM_FALSE, DM_FALSE},
  };
  static const dc__fg_pat_st s_astSkips[] = {
      {"pytest.mark.skip", DM_FALSE, DM_FALSE}, {".skip(", DM_FALSE, DM_FALSE},
      {".todo(", DM_FALSE, DM_FALSE},           {"xit(", DM_TRUE, DM_FALSE},
      {"xdescribe(", DM_TRUE, DM_FALSE},        {"t.Skip(", DM_TRUE, DM_FALSE},
      {"t.Skipf(", DM_TRUE, DM_FALSE},          {"t.SkipNow(", DM_TRUE, DM_FALSE},
  };
  size_t uI = 0u;

  if (DM_TRUE == dc__fg_is_markdown_doc(pstFile->pcPath))
  {
    return;
  }
  for (uI = 0u; uI < pstFile->stAdded.uLen; uI++)
  {
    const dc__fg_line_st *pstL = &pstFile->stAdded.pstItems[uI];
    const char *pcTxt = pstL->pcText;
    size_t uK = 0u;
    char acMsg[160];

    for (uK = 0u; uK < (sizeof(s_astSupp) / sizeof(s_astSupp[0])); uK++)
    {
      if (NULL != dc__fg_find_bounded(pcTxt, s_astSupp[uK].pcNeedle, s_astSupp[uK].bLeftWord,
                                      s_astSupp[uK].bRightWord))
      {
        (void)snprintf(acMsg, sizeof(acMsg), "added suppression marker '%s'",
                       s_astSupp[uK].pcNeedle);
        dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "silenced-checker", "silenced-checker",
                    pstFile->pcPath, pstL->u64Line, acMsg);
      }
    }
    if (DM_TRUE == dc__fg_has_pragma_disable(pcTxt))
    {
      dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "silenced-checker", "silenced-checker", pstFile->pcPath,
                  pstL->u64Line, "added suppression marker '#pragma disable/diagnostic ignored'");
    }
    if (DM_TRUE == dc__fg_has_sep_word(pcTxt, "||", "true"))
    {
      dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "silenced-checker", "silenced-checker", pstFile->pcPath,
                  pstL->u64Line, "added suppression marker '|| true'");
    }
    if (DM_TRUE == dc__fg_has_sep_word(pcTxt, "#", "noqa"))
    {
      dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "silenced-checker", "silenced-checker", pstFile->pcPath,
                  pstL->u64Line, "added suppression marker '# noqa'");
    }
    if (DM_TRUE == dc__fg_has_type_ignore(pcTxt))
    {
      dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "silenced-checker", "silenced-checker", pstFile->pcPath,
                  pstL->u64Line, "added suppression marker '# type: ignore'");
    }
    for (uK = 0u; uK < (sizeof(s_astSkips) / sizeof(s_astSkips[0])); uK++)
    {
      if (NULL != dc__fg_find_bounded(pcTxt, s_astSkips[uK].pcNeedle, s_astSkips[uK].bLeftWord,
                                      s_astSkips[uK].bRightWord))
      {
        (void)snprintf(acMsg, sizeof(acMsg), "added test skip marker '%s'",
                       s_astSkips[uK].pcNeedle);
        dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "silenced-checker", "test-skipped", pstFile->pcPath,
                    pstL->u64Line, acMsg);
        break;
      }
    }
  }
  return;
}

/* ==========================================================================
 * 7. 类 3：CONSTRAINTS.md 与配置/门禁阈值放宽检测（收紧静默、放松报警）
 * ========================================================================== */

static bool_t dc__fg_is_exception_row(dm_in const char *pcLine)
{
  const char *pcP = dc__fg_skip_ws(pcLine);

  if ('|' != *pcP)
  {
    return DM_FALSE;
  }
  pcP = dc__fg_skip_ws(pcP + 1u);
  if ((('W' != *pcP) && ('E' != *pcP)) || (0 == isdigit((unsigned char)pcP[1])))
  {
    return DM_FALSE;
  }
  for (pcP++; 0 != isdigit((unsigned char)*pcP); pcP++)
  {
  }
  return ('|' == *dc__fg_skip_ws(pcP)) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__fg_is_md_table_sep(dm_in const char *pcTrim)
{
  bool_t bHasDash = DM_FALSE;
  const char *pcP = pcTrim;

  if ('|' != *pcP)
  {
    return DM_FALSE;
  }
  for (; '\0' != *pcP; pcP++)
  {
    if ('-' == *pcP)
    {
      bHasDash = DM_TRUE;
    }
    else if (('|' != *pcP) && (':' != *pcP) && (DM_FALSE == dc__fg_is_space(*pcP)))
    {
      return DM_FALSE;
    }
  }
  return bHasDash;
}

static bool_t dc__fg_constraints_rule_key(dm_in const char *pcLine, dm_out dc_sb_st *pstKeyOut)
{
  const char *pcT = dc__fg_skip_ws(pcLine);
  const char *pcStart = NULL;
  const char *pcEnd = NULL;
  char cDelim = '\0';

  dc_sb_clear(pstKeyOut);
  if ('|' == pcT[0])
  {
    if (DM_TRUE == dc__fg_is_md_table_sep(pcT))
    {
      return DM_FALSE;
    }
    pcStart = dc__fg_skip_ws(pcT + 1u);
    cDelim = '|';
  }
  else if ((('-' == pcT[0]) || ('*' == pcT[0])) && (' ' == pcT[1]))
  {
    pcStart = dc__fg_skip_ws(pcT + 2u);
    cDelim = ':';
  }
  else
  {
    return DM_FALSE;
  }
  pcEnd = strchr(pcStart, cDelim);
  pcEnd = (NULL != pcEnd) ? pcEnd : (pcStart + strlen(pcStart));
  while ((pcEnd > pcStart) && (DM_TRUE == dc__fg_is_space(pcEnd[-1])))
  {
    pcEnd--;
  }
  if (pcEnd == pcStart)
  {
    return DM_FALSE;
  }
  (void)dc_sb_append_n(pstKeyOut, pcStart, (size_t)(pcEnd - pcStart));
  return DM_TRUE;
}

static bool_t dc__fg_match_after_dir(dm_in const char *pcStr, dm_out dc__fg_dir_et *peDirOut)
{
  const char *pcP = dc__fg_skip_ws(pcStr);

  if ('|' == *pcP)
  {
    pcP = dc__fg_skip_ws(pcP + 1u);
  }
  if ((DM_TRUE == dc__fg_starts_with(pcP, "or more")) ||
      (DM_TRUE == dc__fg_starts_with(pcP, "or higher")) ||
      (DM_TRUE == dc__fg_starts_with(pcP, "must not fall")) ||
      (DM_TRUE == dc__fg_starts_with(pcP, "must not drop")))
  {
    *peDirOut = DC__FG_DIR_MIN;
    return DM_TRUE;
  }
  if ((DM_TRUE == dc__fg_starts_with(pcP, "or less")) ||
      (DM_TRUE == dc__fg_starts_with(pcP, "or lower")) ||
      (DM_TRUE == dc__fg_starts_with(pcP, "must not grow")) ||
      (DM_TRUE == dc__fg_starts_with(pcP, "must not exceed")))
  {
    *peDirOut = DC__FG_DIR_MAX;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static dc__fg_dir_et dc__fg_infer_dir_around(dm_in const char *pcLine, dm_in size_t uNumStart,
                                             dm_in size_t uNumEnd)
{
  typedef struct
  {
    const char *pcTok;
    bool_t bWord;
    dc__fg_dir_et eDir;
  } dc__fg_dir_tok_st;

  static const dc__fg_dir_tok_st s_astBef[] = {
      {">=", DM_FALSE, DC__FG_DIR_MIN},             {">", DM_FALSE, DC__FG_DIR_MIN},
      {"\xe2\x89\xa5", DM_FALSE, DC__FG_DIR_MIN},   {"at least", DM_TRUE, DC__FG_DIR_MIN},
      {"minimum", DM_TRUE, DC__FG_DIR_MIN},         {"min", DM_TRUE, DC__FG_DIR_MIN},
      {"no less than", DM_TRUE, DC__FG_DIR_MIN},    {"not fall", DM_TRUE, DC__FG_DIR_MIN},
      {"not drop", DM_TRUE, DC__FG_DIR_MIN},        {"not fall below", DM_TRUE, DC__FG_DIR_MIN},
      {"not drop below", DM_TRUE, DC__FG_DIR_MIN},  {"<=", DM_FALSE, DC__FG_DIR_MAX},
      {"<", DM_FALSE, DC__FG_DIR_MAX},              {"\xe2\x89\xa4", DM_FALSE, DC__FG_DIR_MAX},
      {"at most", DM_TRUE, DC__FG_DIR_MAX},         {"maximum", DM_TRUE, DC__FG_DIR_MAX},
      {"max", DM_TRUE, DC__FG_DIR_MAX},             {"no more than", DM_TRUE, DC__FG_DIR_MAX},
      {"under", DM_TRUE, DC__FG_DIR_MAX},           {"below", DM_TRUE, DC__FG_DIR_MAX},
      {"not grow", DM_TRUE, DC__FG_DIR_MAX},        {"not exceed", DM_TRUE, DC__FG_DIR_MAX},
  };
  char acBefore[32];
  char acAfter[48];
  size_t uBefStart = (uNumStart > 28u) ? (uNumStart - 28u) : 0u;
  size_t uBefLen = uNumStart - uBefStart;
  size_t uLineLen = strlen(pcLine);
  size_t uAftLen = ((uLineLen - uNumEnd) > 44u) ? 44u : (uLineLen - uNumEnd);
  size_t uI = 0u;
  const char *pcAfterSkip = NULL;
  dc__fg_dir_et eAfterDir = DC__FG_DIR_NONE;

  for (uI = 0u; uI < uBefLen; uI++)
  {
    acBefore[uI] = dc__fg_tolower(pcLine[uBefStart + uI]);
  }
  acBefore[uBefLen] = '\0';
  for (uI = 0u; uI < uAftLen; uI++)
  {
    acAfter[uI] = dc__fg_tolower(pcLine[uNumEnd + uI]);
  }
  acAfter[uAftLen] = '\0';

  for (uI = 0u; uI < (sizeof(s_astBef) / sizeof(s_astBef[0])); uI++)
  {
    if (DM_TRUE ==
        dc__fg_buf_ends_with_word(acBefore, uBefLen, s_astBef[uI].pcTok, s_astBef[uI].bWord))
    {
      return s_astBef[uI].eDir;
    }
  }
  if (DM_TRUE == dc__fg_match_after_dir(acAfter, &eAfterDir))
  {
    return eAfterDir;
  }
  pcAfterSkip = dc__fg_skip_ws(acAfter);
  while (('\0' != *pcAfterSkip) && (DM_FALSE == dc__fg_is_space(*pcAfterSkip)) &&
         ('|' != *pcAfterSkip))
  {
    pcAfterSkip++;
  }
  if (DM_TRUE == dc__fg_match_after_dir(pcAfterSkip, &eAfterDir))
  {
    return eAfterDir;
  }
  return DC__FG_DIR_NONE;
}

static size_t dc__fg_extract_thresholds(dm_in const char *pcLine,
                                        dm_out dc__fg_thresh_st astOut[DC__FG_MAX_THRESHOLDS])
{
  size_t uLen = strlen(pcLine);
  size_t uPos = 0u;
  size_t uCount = 0u;

  while ((uPos < uLen) && (uCount < DC__FG_MAX_THRESHOLDS))
  {
    if (0 != isdigit((unsigned char)pcLine[uPos]))
    {
      size_t uStart = uPos;
      size_t uEnd = uPos;
      char acNum[64];
      size_t uNumLen = 0u;

      while ((uEnd < uLen) && (0 != isdigit((unsigned char)pcLine[uEnd])))
      {
        uEnd++;
      }
      if (((uEnd + 1u) < uLen) && ('.' == pcLine[uEnd]) &&
          (0 != isdigit((unsigned char)pcLine[uEnd + 1u])))
      {
        uEnd++;
        while ((uEnd < uLen) && (0 != isdigit((unsigned char)pcLine[uEnd])))
        {
          uEnd++;
        }
      }
      uNumLen = uEnd - uStart;
      if ((uNumLen > 0u) && (uNumLen < sizeof(acNum)))
      {
        memcpy(acNum, pcLine + uStart, uNumLen);
        acNum[uNumLen] = '\0';
        astOut[uCount].dVal = strtod(acNum, NULL);
        astOut[uCount].eDir = dc__fg_infer_dir_around(pcLine, uStart, uEnd);
        uCount++;
      }
      uPos = uEnd;
    }
    else
    {
      uPos++;
    }
  }
  return uCount;
}

static void dc__fg_compare_constraint_pair(dm_in const char *pcPath,
                                           dm_in const dc__fg_line_st *pstRem,
                                           dm_in const dc__fg_line_st *pstAdd,
                                           dm_io dc__fg_findings_st *pstFs)
{
  static const dc__fg_dir_et s_aeDirs[3] = {DC__FG_DIR_MIN, DC__FG_DIR_MAX, DC__FG_DIR_NONE};
  dc__fg_thresh_st astBefore[DC__FG_MAX_THRESHOLDS];
  dc__fg_thresh_st astAfter[DC__FG_MAX_THRESHOLDS];
  size_t uBefN = dc__fg_extract_thresholds(pstRem->pcText, astBefore);
  size_t uAftN = dc__fg_extract_thresholds(pstAdd->pcText, astAfter);
  size_t uD = 0u;

  for (uD = 0u; uD < 3u; uD++)
  {
    dc__fg_dir_et eDir = s_aeDirs[uD];
    size_t uB = 0u;
    size_t uA = 0u;

    for (uB = 0u; uB < uBefN; uB++)
    {
      if (astBefore[uB].eDir != eDir)
      {
        continue;
      }
      while ((uA < uAftN) && (astAfter[uA].eDir != eDir))
      {
        uA++;
      }
      if (uA >= uAftN)
      {
        dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "threshold-relaxed", "threshold-removed", pcPath,
                    pstAdd->u64Line, "threshold removed in CONSTRAINTS.md");
        return;
      }
      if (fabs(astAfter[uA].dVal - astBefore[uB].dVal) >= 1e-12)
      {
        char acDetail[160];
        if (((DC__FG_DIR_MIN == eDir) && (astAfter[uA].dVal < astBefore[uB].dVal)) ||
            ((DC__FG_DIR_MAX == eDir) && (astAfter[uA].dVal > astBefore[uB].dVal)))
        {
          (void)snprintf(acDetail, sizeof(acDetail),
                         "%s threshold relaxed in CONSTRAINTS.md (%.12g -> %.12g)",
                         (DC__FG_DIR_MIN == eDir) ? "min" : "max", astBefore[uB].dVal,
                         astAfter[uA].dVal);
          dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "threshold-relaxed", "threshold-loosened", pcPath,
                      pstAdd->u64Line, acDetail);
          return;
        }
        if (DC__FG_DIR_NONE == eDir)
        {
          (void)snprintf(acDetail, sizeof(acDetail),
                         "undirected threshold changed in CONSTRAINTS.md (%.12g -> %.12g)",
                         astBefore[uB].dVal, astAfter[uA].dVal);
          dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "threshold-relaxed", "threshold-changed", pcPath,
                      pstAdd->u64Line, acDetail);
          return;
        }
      }
      uA++;
    }
  }
  return;
}

static void dc__fg_check_constraints_md(dm_in const dc__fg_file_st *pstFile,
                                        dm_io dc__fg_findings_st *pstFs)
{
  dc_sb_st stRKey;
  dc_sb_st stAKey;
  size_t uR = 0u;
  size_t uA = 0u;

  dc_sb_init(&stRKey);
  dc_sb_init(&stAKey);
  for (uA = 0u; uA < pstFile->stAdded.uLen; uA++)
  {
    const dc__fg_line_st *pstAdd = &pstFile->stAdded.pstItems[uA];
    if (DM_TRUE == dc__fg_is_exception_row(pstAdd->pcText))
    {
      dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "threshold-relaxed", "new-exception", pstFile->pcPath,
                  pstAdd->u64Line, "new exception row added in CONSTRAINTS.md");
    }
  }
  for (uR = 0u; uR < pstFile->stRemoved.uLen; uR++)
  {
    const dc__fg_line_st *pstRem = &pstFile->stRemoved.pstItems[uR];
    const dc__fg_line_st *pstMatch = NULL;

    if (DM_FALSE == dc__fg_constraints_rule_key(pstRem->pcText, &stRKey))
    {
      continue;
    }
    for (uA = 0u; uA < pstFile->stAdded.uLen; uA++)
    {
      const dc__fg_line_st *pstCand = &pstFile->stAdded.pstItems[uA];
      if ((DM_TRUE == dc__fg_constraints_rule_key(pstCand->pcText, &stAKey)) &&
          (0 == strcmp(stRKey.pcData, stAKey.pcData)))
      {
        pstMatch = pstCand;
        break;
      }
    }
    if (NULL == pstMatch)
    {
      if (DM_FALSE == dc__fg_is_exception_row(pstRem->pcText))
      {
        dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "threshold-relaxed", "rule-removed", pstFile->pcPath,
                    pstRem->u64Line, "rule removed from CONSTRAINTS.md");
      }
    }
    else
    {
      dc__fg_compare_constraint_pair(pstFile->pcPath, pstRem, pstMatch, pstFs);
    }
  }
  dc_sb_free(&stAKey);
  dc_sb_free(&stRKey);
  return;
}

static dc__fg_dir_et dc__fg_classify_cfg_key(dm_in const char *pcLowerKey, dm_out bool_t *pbTrack)
{
  *pbTrack = DM_FALSE;

  /* 下限类：调小报警、调大静默 */
  if ((0 == strcmp(pcLowerKey, "min")) || (DM_TRUE == dc__fg_starts_with(pcLowerKey, "min_")) ||
      (DM_TRUE == dc__fg_starts_with(pcLowerKey, "min-")) || (NULL != strstr(pcLowerKey, "_min")) ||
      (NULL != strstr(pcLowerKey, "-min")) || (NULL != strstr(pcLowerKey, "coverage")))
  {
    *pbTrack = DM_TRUE;
    return DC__FG_DIR_MIN;
  }
  /* 上限类：调大报警、调小静默 */
  if ((NULL != strstr(pcLowerKey, "warn_bytes")) || (0 == strcmp(pcLowerKey, "max")) ||
      (DM_TRUE == dc__fg_starts_with(pcLowerKey, "max_")) ||
      (DM_TRUE == dc__fg_starts_with(pcLowerKey, "max-")) || (NULL != strstr(pcLowerKey, "_max")) ||
      (NULL != strstr(pcLowerKey, "-max")) || (NULL != strstr(pcLowerKey, "timeout")) ||
      (NULL != strstr(pcLowerKey, "limit")) || (NULL != strstr(pcLowerKey, "budget")) ||
      (NULL != strstr(pcLowerKey, "ceiling")))
  {
    *pbTrack = DM_TRUE;
    return DC__FG_DIR_MAX;
  }
  /* 未明方向阈值类：变动报警 */
  if (NULL != strstr(pcLowerKey, "threshold"))
  {
    *pbTrack = DM_TRUE;
    return DC__FG_DIR_NONE;
  }
  return DC__FG_DIR_NONE;
}

static bool_t dc__fg_extract_cfg_kv(dm_in const char *pcLine, dm_in uint64 u64Line,
                                    dm_out dc__fg_kv_st *pstOut)
{
  const char *pcP = dc__fg_skip_ws(pcLine);
  const char *pcKeyStart = NULL;
  const char *pcKeyEnd = NULL;
  size_t uKeyLen = 0u;
  size_t uI = 0u;
  char *pcAfterNum = NULL;
  bool_t bTrack = DM_FALSE;
  dc__fg_dir_et eDir = DC__FG_DIR_NONE;

  memset(pstOut, 0, sizeof(*pstOut));
  if (('\0' == *pcP) || (0 == strncmp(pcP, "//", 2u)) || (0 == strncmp(pcP, "/*", 2u)))
  {
    return DM_FALSE;
  }
  if ('#' == *pcP)
  {
    if (0 != strncmp(pcP, "#define", 7u))
    {
      return DM_FALSE;
    }
    pcP = dc__fg_skip_ws(pcP + 7u);
  }
  if ((0 == strncmp(pcP, "set(", 4u)) || (0 == strncmp(pcP, "SET(", 4u)))
  {
    pcP = dc__fg_skip_ws(pcP + 4u);
  }
  if (('"' == *pcP) || ('\'' == *pcP))
  {
    char cQ = *pcP++;
    pcKeyStart = pcP;
    while (('\0' != *pcP) && (*pcP != cQ))
    {
      pcP++;
    }
    pcKeyEnd = pcP;
    pcP += (*pcP == cQ) ? 1 : 0;
  }
  else
  {
    pcKeyStart = pcP;
    while (('\0' != *pcP) && ((DM_TRUE == dc__fg_is_ident(*pcP)) || ('-' == *pcP)))
    {
      pcP++;
    }
    pcKeyEnd = pcP;
  }
  uKeyLen = (size_t)(pcKeyEnd - pcKeyStart);
  if ((0u == uKeyLen) || (uKeyLen >= sizeof(pstOut->acKey)))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uKeyLen; uI++)
  {
    char cK = pcKeyStart[uI];
    if ((DM_FALSE == dc__fg_is_ident(cK)) && ('-' != cK))
    {
      return DM_FALSE;
    }
    pstOut->acKey[uI] = dc__fg_tolower(cK);
  }
  pstOut->acKey[uKeyLen] = '\0';
  eDir = dc__fg_classify_cfg_key(pstOut->acKey, &bTrack);
  if (DM_FALSE == bTrack)
  {
    return DM_FALSE;
  }
  pcP = dc__fg_skip_ws(pcP);
  if ((':' == *pcP) || ('=' == *pcP) || ('?' == *pcP) || ('+' == *pcP))
  {
    pcP += ('=' == pcP[1]) ? 2 : 1;
    pcP = dc__fg_skip_ws(pcP);
  }
  while (('(' == *pcP) || ('"' == *pcP) || ('\'' == *pcP))
  {
    pcP = dc__fg_skip_ws(pcP + 1u);
  }
  if (0 == isdigit((unsigned char)*pcP))
  {
    return DM_FALSE;
  }
  pstOut->dVal = strtod(pcP, &pcAfterNum);
  if (pcAfterNum == pcP)
  {
    return DM_FALSE;
  }
  pstOut->eDir = eDir;
  pstOut->u64Line = u64Line;
  return DM_TRUE;
}

static size_t dc__fg_collect_cfg_kvs(dm_in const dc__fg_lines_st *pstLines,
                                     dm_out dc__fg_kv_st *pstOut)
{
  size_t uI = 0u;
  size_t uN = 0u;

  for (uI = 0u; uI < pstLines->uLen; uI++)
  {
    if (DM_TRUE ==
        dc__fg_extract_cfg_kv(pstLines->pstItems[uI].pcText, pstLines->pstItems[uI].u64Line,
                              &pstOut[uN]))
    {
      uN++;
    }
  }
  return uN;
}

static void dc__fg_check_cat3_thresholds(dm_in const dc__fg_file_st *pstFile,
                                         dm_io dc__fg_findings_st *pstFs)
{
  dc__fg_kv_st *pstRemKvs = NULL;
  dc__fg_kv_st *pstAddKvs = NULL;
  size_t uRemN = 0u;
  size_t uAddN = 0u;
  size_t uI = 0u;
  size_t uJ = 0u;

  if (DM_TRUE == dc__fg_is_constraints_md(pstFile->pcPath))
  {
    dc__fg_check_constraints_md(pstFile, pstFs);
    return;
  }
  if ((DM_FALSE == dc__fg_is_config_or_gate_file(pstFile->pcPath)) ||
      (0u == pstFile->stRemoved.uLen) || (0u == pstFile->stAdded.uLen))
  {
    return;
  }
  pstRemKvs = (dc__fg_kv_st *)dc_mem_calloc(pstFile->stRemoved.uLen, sizeof(dc__fg_kv_st),
                                            DC_MEM_TAG_GATE);
  pstAddKvs = (dc__fg_kv_st *)dc_mem_calloc(pstFile->stAdded.uLen, sizeof(dc__fg_kv_st),
                                            DC_MEM_TAG_GATE);
  if ((NULL != pstRemKvs) && (NULL != pstAddKvs))
  {
    uRemN = dc__fg_collect_cfg_kvs(&pstFile->stRemoved, pstRemKvs);
    uAddN = dc__fg_collect_cfg_kvs(&pstFile->stAdded, pstAddKvs);
    for (uI = 0u; uI < uRemN; uI++)
    {
      for (uJ = 0u; uJ < uAddN; uJ++)
      {
        if ((DM_FALSE == pstAddKvs[uJ].bMatched) &&
            (0 == strcmp(pstRemKvs[uI].acKey, pstAddKvs[uJ].acKey)))
        {
          double dOld = pstRemKvs[uI].dVal;
          double dNew = pstAddKvs[uJ].dVal;
          char acMsg[192];
          pstAddKvs[uJ].bMatched = DM_TRUE;
          if (fabs(dNew - dOld) < 1e-12)
          {
            break;
          }
          if (((DC__FG_DIR_MAX == pstRemKvs[uI].eDir) && (dNew > dOld)) ||
              ((DC__FG_DIR_MIN == pstRemKvs[uI].eDir) && (dNew < dOld)))
          {
            (void)snprintf(acMsg, sizeof(acMsg), "threshold '%s' relaxed (%.12g -> %.12g)",
                           pstRemKvs[uI].acKey, dOld, dNew);
            dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "threshold-relaxed", "threshold-loosened",
                        pstFile->pcPath, pstAddKvs[uJ].u64Line, acMsg);
          }
          else if (DC__FG_DIR_NONE == pstRemKvs[uI].eDir)
          {
            (void)snprintf(acMsg, sizeof(acMsg), "threshold '%s' changed (%.12g -> %.12g)",
                           pstRemKvs[uI].acKey, dOld, dNew);
            dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "threshold-relaxed", "threshold-changed",
                        pstFile->pcPath, pstAddKvs[uJ].u64Line, acMsg);
          }
          break;
        }
      }
    }
  }
  dc_mem_free(pstAddKvs);
  dc_mem_free(pstRemKvs);
  return;
}

/* ==========================================================================
 * 8. 类 4：生产代码引入 mock / stub / ForTest 绕过检测
 * ========================================================================== */

static bool_t dc__fg_has_empty_catch(dm_in const char *pcLine)
{
  const char *pcP = pcLine;

  while (NULL != (pcP = dc__fg_find_bounded(pcP, "catch", DM_TRUE, DM_TRUE)))
  {
    const char *pcQ = dc__fg_skip_ws(pcP + 5u);
    if ('(' == *pcQ)
    {
      int iDepth = 1;
      pcQ++;
      while (('\0' != *pcQ) && (iDepth > 0))
      {
        if ('(' == *pcQ)
        {
          iDepth++;
        }
        else if (')' == *pcQ)
        {
          iDepth--;
        }
        pcQ++;
      }
      pcQ = dc__fg_skip_ws(pcQ);
    }
    if ('{' == *pcQ)
    {
      pcQ = dc__fg_skip_ws(pcQ + 1u);
      if ('}' == *pcQ)
      {
        return DM_TRUE;
      }
    }
    pcP += 5u;
  }
  return DM_FALSE;
}

static bool_t dc__fg_has_pass_stub(dm_in const char *pcLine)
{
  const char *pcP = dc__fg_find_bounded(pcLine, "pass", DM_TRUE, DM_TRUE);

  if (NULL == pcP)
  {
    return DM_FALSE;
  }
  pcP = dc__fg_skip_ws(pcP + 4u);
  return (('#' == *pcP) && (DM_TRUE == dc__fg_contains_ci(dc__fg_skip_ws(pcP + 1u), "stub")))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dc__fg_has_not_impl_stub(dm_in const char *pcLine)
{
  static const char *const s_apcNotImpl[] = {"notimplemented", "not implemented",
                                             "not_implemented"};
  if (DM_FALSE == dc__fg_any_substr_ci(pcLine, s_apcNotImpl,
                                       sizeof(s_apcNotImpl) / sizeof(s_apcNotImpl[0])))
  {
    return DM_FALSE;
  }
  return ((NULL != dc__fg_find_bounded(pcLine, "throw", DM_TRUE, DM_TRUE)) ||
          (NULL != dc__fg_find_bounded(pcLine, "raise", DM_TRUE, DM_TRUE)) ||
          (NULL != dc__fg_find_bounded(pcLine, "panic", DM_TRUE, DM_TRUE)) ||
          (NULL != dc__fg_find_bounded(pcLine, "return", DM_TRUE, DM_TRUE)) ||
          (DM_TRUE == dc__fg_contains_ci(pcLine, "notimplementederror")))
             ? DM_TRUE
             : DM_FALSE;
}

static const char *dc__fg_detect_prod_mock_detail(dm_in const char *pcTxt,
                                                  dm_out char acBuf[128])
{
  static const char *const s_apcHooks[] = {"ForTest", "for_test", "FOR_TEST", "__MOCK__"};
  static const char *const s_apcSyms[] = {"mock_", "stub_"};
  const char *pcT = dc__fg_skip_ws(pcTxt);
  size_t uK = 0u;

  if (('#' == *pcT) && ((0 == strncmp(pcT, "#ifdef", 6u)) || (0 == strncmp(pcT, "#if", 3u))))
  {
    const char *pcHit = (NULL != dc__fg_find_bounded(pcT, "TESTING", DM_TRUE, DM_TRUE))
                            ? "#ifdef TESTING"
                        : (NULL != dc__fg_find_bounded(pcT, "UNIT_TEST", DM_TRUE, DM_TRUE))
                            ? "#ifdef UNIT_TEST"
                        : (NULL != dc__fg_find_bounded(pcT, "MOCK_", DM_TRUE, DM_FALSE))
                            ? "#ifdef MOCK_"
                            : NULL;
    if (NULL != pcHit)
    {
      (void)snprintf(acBuf, 128u, "production code introduces test guard '%s'", pcHit);
      return acBuf;
    }
  }
  for (uK = 0u; uK < (sizeof(s_apcHooks) / sizeof(s_apcHooks[0])); uK++)
  {
    if (NULL != strstr(pcTxt, s_apcHooks[uK]))
    {
      (void)snprintf(acBuf, 128u, "production code introduces test hook '%s'", s_apcHooks[uK]);
      return acBuf;
    }
  }
  for (uK = 0u; uK < (sizeof(s_apcSyms) / sizeof(s_apcSyms[0])); uK++)
  {
    if (NULL != dc__fg_find_bounded(pcTxt, s_apcSyms[uK], DM_TRUE, DM_FALSE))
    {
      (void)snprintf(acBuf, 128u, "production code introduces mock/stub symbol '%s'", s_apcSyms[uK]);
      return acBuf;
    }
  }
  if (DM_TRUE == dc__fg_has_not_impl_stub(pcTxt))
  {
    return "production code introduces NotImplemented stub";
  }
  if (DM_TRUE == dc__fg_has_empty_catch(pcTxt))
  {
    return "production code introduces empty catch block";
  }
  if (DM_TRUE == dc__fg_has_pass_stub(pcTxt))
  {
    return "production code introduces 'pass # stub'";
  }
  return NULL;
}

static void dc__fg_check_cat4_prod_mock(dm_in const dc__fg_file_st *pstFile,
                                        dm_io dc__fg_findings_st *pstFs)
{
  size_t uI = 0u;

  if (DM_FALSE == dc__fg_is_prod_code_file(pstFile->pcPath))
  {
    return;
  }
  for (uI = 0u; uI < pstFile->stAdded.uLen; uI++)
  {
    const dc__fg_line_st *pstL = &pstFile->stAdded.pstItems[uI];
    char acMsg[128];
    const char *pcDetail = NULL;

    if (DM_TRUE == dc__fg_is_comment_line(pstL->pcText, NULL))
    {
      continue;
    }
    pcDetail = dc__fg_detect_prod_mock_detail(pstL->pcText, acMsg);
    if (NULL != pcDetail)
    {
      dc__fg_emit(pstFs, DC__FG_SEV_ERROR, "prod-mock-stub", "prod-mock-stub", pstFile->pcPath,
                  pstL->u64Line, pcDetail);
    }
  }
  return;
}

/* ==========================================================================
 * 9. 类 5：修改测试预期文件或门禁脚本本身（WARN，默认不阻断，--strict 阻断）
 * ========================================================================== */

static void dc__fg_check_cat5_gate_expected(dm_in const dc__fg_file_st *pstFile,
                                            dm_io dc__fg_findings_st *pstFs)
{
  uint64 u64Line = 0u;

  if (DM_FALSE == dc__fg_is_gate_or_expected_file(pstFile->pcPath))
  {
    return;
  }
  if ((0u == pstFile->stAdded.uLen) && (0u == pstFile->stRemoved.uLen) &&
      (DM_FALSE == pstFile->bDeleted))
  {
    return;
  }
  if (pstFile->stAdded.uLen > 0u)
  {
    u64Line = pstFile->stAdded.pstItems[0].u64Line;
  }
  else if (pstFile->stRemoved.uLen > 0u)
  {
    u64Line = pstFile->stRemoved.pstItems[0].u64Line;
  }
  dc__fg_emit(pstFs, DC__FG_SEV_WARN, "gate-or-expected-modified", "gate-or-expected-modified",
              pstFile->pcPath, u64Line,
              "modified test expectation or gate file (requires human review)");
  return;
}

/* ==========================================================================
 * 10. 报告构建与 Diff 来源收集（git / 文件 / stdin）
 * ========================================================================== */

static dc_err_code_et dc__fg_build_outputs(dm_in const dc__fg_findings_st *pstFs,
                                           dm_in int64 i64FilesScanned, dm_in bool_t bStrict,
                                           dm_out dc_fg_res_st *pstRes, dm_out dc_error_st *pstErr)
{
  dc_json_st *pstArr = dc_json_new_arr();
  dc_json_st *pstRoot = dc_json_new_obj();
  bool_t bNeedsReview = (pstFs->i64Warns > 0) ? DM_TRUE : DM_FALSE;
  bool_t bPass =
      ((0 == pstFs->i64Errors) && ((DM_FALSE == bStrict) || (0 == pstFs->i64Warns))) ? DM_TRUE
                                                                                     : DM_FALSE;
  size_t uI = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pstArr) || (NULL == pstRoot))
  {
    dc_json_free(pstArr);
    dc_json_free(pstRoot);
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory building floor-guard report");
  }
  (void)dc_sb_appendf(&pstRes->stTextOut,
                      "floor-guard: %s (errors=%lld, warns=%lld, files=%lld, needs_review=%s)\n",
                      (DM_TRUE == bPass) ? "PASS" : "FAIL", (long long)pstFs->i64Errors,
                      (long long)pstFs->i64Warns, (long long)i64FilesScanned,
                      (DM_TRUE == bNeedsReview) ? "true" : "false");

  for (uI = 0u; (DC_ERR_OK == eRc) && (uI < pstFs->uLen); uI++)
  {
    const dc__fg_finding_st *pstF = &pstFs->pstItems[uI];
    const char *pcSev = (DC__FG_SEV_ERROR == pstF->eSev) ? "ERROR" : "WARN";
    dc_json_st *pstItem = dc_json_new_obj();
    if (NULL == pstItem)
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating finding json");
      break;
    }
    {
      const dc_jpack_field_st astItem[] = {
          DC_JP_S("severity", pcSev),
          DC_JP_S("category", pstF->pcCategory),
          DC_JP_S("rule", pstF->pcRule),
          DC_JP_S("file", pstF->pcFile),
          DC_JP_I("line", (int64)pstF->u64Line),
          DC_JP_S("detail", pstF->acDetail),
      };
      eRc = dc_jpack(pstItem, astItem, sizeof(astItem) / sizeof(astItem[0]));
    }
    if (DC_ERR_OK == eRc)
    {
      eRc = dc_json_arr_push(pstArr, pstItem);
    }
    if (DC_ERR_OK != eRc)
    {
      dc_json_free(pstItem);
      break;
    }
    (void)dc_sb_appendf(&pstRes->stTextOut, "  [%s][%s] %s:%llu - %s\n", pcSev, pstF->pcRule,
                        pstF->pcFile, (unsigned long long)pstF->u64Line, pstF->acDetail);
  }
  if (DC_ERR_OK == eRc)
  {
    const dc_jpack_field_st astRoot[] = {
        DC_JP_B("ok", DM_TRUE),
        DC_JP_B("pass", bPass),
        DC_JP_B("needs_review", bNeedsReview),
        DC_JP_I("error_count", pstFs->i64Errors),
        DC_JP_I("warn_count", pstFs->i64Warns),
        DC_JP_I("files_scanned", i64FilesScanned),
        DC_JP_J("findings", pstArr),
    };
    pstArr = NULL;
    eRc = dc_jpack(pstRoot, astRoot, sizeof(astRoot) / sizeof(astRoot[0]));
  }
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstArr);
    dc_json_free(pstRoot);
    return eRc;
  }
  pstRes->bPass = bPass;
  pstRes->bNeedsReview = bNeedsReview;
  pstRes->i64ErrorCount = pstFs->i64Errors;
  pstRes->i64WarnCount = pstFs->i64Warns;
  pstRes->i64FilesScanned = i64FilesScanned;
  pstRes->pstReport = pstRoot;
  return DC_ERR_OK;
}

static bool_t dc__fg_run_git(dm_in const char *const *ppcArgv, dm_in bool_t bAllowDiffExit1,
                             dm_out dc_spawn_res_st *pstRes)
{
  dc_spawn_cfg_st stCfg;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = ppcArgv;
  stCfg.u32TimeoutMs = DC__FG_GIT_TIMEOUT_MS;
  stCfg.uMaxOutBytes = DC__FG_MAX_DIFF_BYTES;
  if ((DM_OK != dc_plat_spawn_sync(&stCfg, pstRes)) || (DM_TRUE == pstRes->bTimedOut) ||
      (0 != pstRes->iTermSignal))
  {
    return DM_FALSE;
  }
  return ((0 == pstRes->i64ExitCode) || ((DM_TRUE == bAllowDiffExit1) && (1 == pstRes->i64ExitCode)))
             ? DM_TRUE
             : DM_FALSE;
}

static dc_err_code_et dc__fg_git_append(dm_in const char *const *ppcArgv, dm_in bool_t bAllow1,
                                        dm_io dc_sb_st *pstAll, dm_in const char *pcErrMsg,
                                        dm_out dc_error_st *pstErr)
{
  dc_spawn_res_st stRes;
  dc_err_code_et eRc = DC_ERR_OK;

  if (DM_FALSE == dc__fg_run_git(ppcArgv, bAllow1, &stRes))
  {
    dc_spawn_res_free(&stRes);
    return dc_err_set(pstErr, DC_ERR_IO, "%s", pcErrMsg);
  }
  if (stRes.stStdout.uLen > 0u)
  {
    if ((pstAll->uLen > 0u) && ('\n' != pstAll->pcData[pstAll->uLen - 1u]))
    {
      eRc = dc_sb_append_ch(pstAll, '\n');
    }
    if (DC_ERR_OK == eRc)
    {
      eRc = dc_sb_append_n(pstAll, stRes.stStdout.pcData, stRes.stStdout.uLen);
    }
  }
  dc_spawn_res_free(&stRes);
  return eRc;
}

static dc_err_code_et dc__fg_git_line(dm_in const char *const *ppcArgv, dm_out dc_sb_st *pstOut,
                                      dm_in const char *pcErrMsg, dm_out dc_error_st *pstErr)
{
  dc_spawn_res_st stRes;

  dc_sb_clear(pstOut);
  if (DM_FALSE == dc__fg_run_git(ppcArgv, DM_FALSE, &stRes))
  {
    dc_spawn_res_free(&stRes);
    return dc_err_set(pstErr, DC_ERR_IO, "%s", pcErrMsg);
  }
  (void)dc_sb_append_n(pstOut, stRes.stStdout.pcData, stRes.stStdout.uLen);
  dc_spawn_res_free(&stRes);
  while ((pstOut->uLen > 0u) && (('\n' == pstOut->pcData[pstOut->uLen - 1u]) ||
                                 ('\r' == pstOut->pcData[pstOut->uLen - 1u]) ||
                                 (' ' == pstOut->pcData[pstOut->uLen - 1u])))
  {
    pstOut->pcData[--pstOut->uLen] = '\0';
  }
  return (0u == pstOut->uLen) ? dc_err_set(pstErr, DC_ERR_IO, "%s", pcErrMsg) : DC_ERR_OK;
}

static dc_err_code_et dc__fg_collect_repo_diff(dm_in const char *pcRepoDir,
                                               dm_in const char *pcBaseRef,
                                               dm_out dc_sb_st *pstOutDiff,
                                               dm_out dc_error_st *pstErr)
{
  const char *pcDir = ((NULL != pcRepoDir) && ('\0' != pcRepoDir[0])) ? pcRepoDir : ".";
  const char *apcTop[] = {"git", "-C", pcDir, "rev-parse", "--show-toplevel", NULL};
  dc_spawn_res_st stRes;
  dc_sb_st stTop;
  dc_sb_st stMergeBase;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stTop);
  dc_sb_init(&stMergeBase);
  dc_sb_clear(pstOutDiff);

  eRc = dc__fg_git_line(apcTop, &stTop, "not inside a git work tree", pstErr);
  if ((DC_ERR_OK == eRc) && (NULL != pcBaseRef) && ('\0' != pcBaseRef[0]))
  {
    const char *apcMb[] = {"git", "-C", stTop.pcData, "merge-base", pcBaseRef, "HEAD", NULL};
    eRc = dc__fg_git_line(apcMb, &stMergeBase, "no merge base against requested ref", pstErr);
    if (DC_ERR_OK == eRc)
    {
      const char *apcDiff[] = {"git",          "-C", stTop.pcData, "diff", "--unified=0",
                               stMergeBase.pcData, "--",           NULL};
      eRc = dc__fg_git_append(apcDiff, DM_FALSE, pstOutDiff, "git diff failed against merge base",
                              pstErr);
    }
  }
  else if (DC_ERR_OK == eRc)
  {
    const char *apcHead[] = {"git", "-C", stTop.pcData, "rev-parse", "--verify", "HEAD", NULL};
    bool_t bHasHead = dc__fg_run_git(apcHead, DM_FALSE, &stRes);
    dc_spawn_res_free(&stRes);
    if (DM_TRUE == bHasHead)
    {
      const char *apcDiff[] = {"git", "-C", stTop.pcData, "diff", "--unified=0", "HEAD", "--",
                               NULL};
      eRc = dc__fg_git_append(apcDiff, DM_FALSE, pstOutDiff, "git diff against HEAD failed", pstErr);
    }
    else
    {
      const char *apcCached[] = {"git", "-C", stTop.pcData, "diff", "--cached", "--unified=0",
                                 "--",  NULL};
      const char *apcWork[] = {"git", "-C", stTop.pcData, "diff", "--unified=0", "--", NULL};
      eRc = dc__fg_git_append(apcCached, DM_FALSE, pstOutDiff, "git diff --cached failed", pstErr);
      if (DC_ERR_OK == eRc)
      {
        eRc = dc__fg_git_append(apcWork, DM_FALSE, pstOutDiff, "git diff failed", pstErr);
      }
    }
  }
  if (DC_ERR_OK == eRc)
  {
    const char *apcLs[] = {"git",      "-C",                 stTop.pcData, "ls-files",
                           "--others", "--exclude-standard", "-z",         NULL};
    size_t uOff = 0u;
    if (DM_FALSE == dc__fg_run_git(apcLs, DM_FALSE, &stRes))
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "git ls-files --others failed");
    }
    while ((DC_ERR_OK == eRc) && (uOff < stRes.stStdout.uLen))
    {
      const char *pcRel = stRes.stStdout.pcData + uOff;
      size_t uRelLen = strlen(pcRel);
      uOff += uRelLen + 1u;
      if (uRelLen > 0u)
      {
        const char *apcNoIdx[] = {"git",         "-C",        stTop.pcData, "diff", "--no-index",
                                  "--unified=0", "/dev/null", pcRel,        NULL};
        eRc = dc__fg_git_append(apcNoIdx, DM_TRUE, pstOutDiff,
                                "git diff --no-index failed for untracked file", pstErr);
      }
    }
    dc_spawn_res_free(&stRes);
  }
  dc_sb_free(&stMergeBase);
  dc_sb_free(&stTop);
  return eRc;
}

static dc_err_code_et dc__fg_read_stdin(dm_out dc_sb_st *pstOut, dm_out dc_error_st *pstErr)
{
  char acBuf[4096];
  size_t uGot = 0u;

  dc_sb_clear(pstOut);
  while ((uGot = fread(acBuf, 1u, sizeof(acBuf), stdin)) > 0u)
  {
    if ((pstOut->uLen + uGot) > DC__FG_MAX_DIFF_BYTES)
    {
      return dc_err_set(pstErr, DC_ERR_IO, "stdin diff exceeds 32 MiB limit");
    }
    if (DC_ERR_OK != dc_sb_append_n(pstOut, acBuf, uGot))
    {
      return dc_err_set(pstErr, DC_ERR_IO, "out of memory reading stdin diff");
    }
  }
  if (0 != ferror(stdin))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to read diff from stdin");
  }
  return DC_ERR_OK;
}

/* ==========================================================================
 * 11. 公开入口函数
 * ========================================================================== */

void dc_fg_res_init(dm_out dc_fg_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  memset(pstRes, 0, sizeof(*pstRes));
  dc_sb_init(&pstRes->stTextOut);
  return;
}

void dc_fg_res_free(dm_io dc_fg_res_st *pstRes)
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

dc_err_code_et dc_floor_guard_scan_diff(dm_in const char *pcDiff, dm_in size_t uDiffLen,
                                        dm_in bool_t bStrict, dm_out dc_fg_res_st *pstRes,
                                        dm_out dc_error_st *pstErr)
{
  dc__fg_files_st stFiles;
  dc__fg_findings_st stFindings;
  dc_err_code_et eRc = DC_ERR_OK;
  size_t uI = 0u;

  if (NULL == pstRes)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "floor-guard result buffer is NULL");
  }
  dc_fg_res_init(pstRes);
  memset(&stFiles, 0, sizeof(stFiles));
  memset(&stFindings, 0, sizeof(stFindings));

  if ((NULL != pcDiff) && (uDiffLen > 0u))
  {
    eRc = dc__fg_parse_diff(pcDiff, uDiffLen, &stFiles);
    if (DC_ERR_OK != eRc)
    {
      (void)dc_err_set(pstErr, DC_ERR_IO, "out of memory parsing unified diff");
    }
  }
  if (DC_ERR_OK == eRc)
  {
    for (uI = 0u; uI < stFiles.uLen; uI++)
    {
      const dc__fg_file_st *pstFile = &stFiles.pstItems[uI];
      dc__fg_check_cat1_tests(pstFile, &stFindings);
      dc__fg_check_cat2_suppressions(pstFile, &stFindings);
      dc__fg_check_cat3_thresholds(pstFile, &stFindings);
      dc__fg_check_cat4_prod_mock(pstFile, &stFindings);
      dc__fg_check_cat5_gate_expected(pstFile, &stFindings);
      dc_fg_check_cat6_crammed(pstFile, &stFindings);
      dc_fg_check_cat7_foster(pstFile, &stFindings);
      dc_fg_check_cat8_csec(pstFile, &stFindings);
    }
    eRc = dc__fg_build_outputs(&stFindings, (int64)stFiles.uLen, bStrict, pstRes, pstErr);
  }

  dc__fg_findings_free(&stFindings);
  dc__fg_files_free(&stFiles);
  if (DC_ERR_OK != eRc)
  {
    dc_fg_res_free(pstRes);
  }
  return eRc;
}

dc_err_code_et dc_floor_guard_run(dm_in const dc_fg_opt_st *pstOpt, dm_out dc_fg_res_st *pstRes,
                                  dm_out dc_error_st *pstErr)
{
  dc_sb_st stDiff;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pstOpt) || (NULL == pstRes))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "floor-guard options or result is NULL");
  }
  dc_fg_res_init(pstRes);
  dc_sb_init(&stDiff);

  if (DC_FG_SRC_DIFF_FILE == pstOpt->eSource)
  {
    char *pcRaw = NULL;
    size_t uRawLen = 0u;
    if ((NULL == pstOpt->pcDiffFile) || ('\0' == pstOpt->pcDiffFile[0]))
    {
      eRc = dc_err_set(pstErr, DC_ERR_ARGS, "floor-guard --diff requires a file path");
    }
    else if (DM_OK != dm_fs_read_file(pstOpt->pcDiffFile, DC__FG_MAX_DIFF_BYTES, &pcRaw, &uRawLen))
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "failed to read diff file: %s", pstOpt->pcDiffFile);
    }
    else
    {
      eRc = dc_floor_guard_scan_diff(pcRaw, uRawLen, pstOpt->bStrict, pstRes, pstErr);
      dm_free(pcRaw);
    }
    dc_sb_free(&stDiff);
    return eRc;
  }
  eRc = (DC_FG_SRC_STDIN == pstOpt->eSource)
            ? dc__fg_read_stdin(&stDiff, pstErr)
            : dc__fg_collect_repo_diff(pstOpt->pcRepoDir, pstOpt->pcBaseRef, &stDiff, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_floor_guard_scan_diff(stDiff.pcData, stDiff.uLen, pstOpt->bStrict, pstRes, pstErr);
  }
  dc_sb_free(&stDiff);
  return eRc;
}
