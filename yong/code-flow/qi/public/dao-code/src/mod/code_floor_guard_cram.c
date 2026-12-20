/**
 ******************************************************************************
 * @file    code_floor_guard_cram.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 6 子模块：Cat 6 横向压行（crammed-line）词法判定与文件级棘轮。
 ******************************************************************************
 */

#include "code_floor_guard_priv.h"

#include <ctype.h>  /* isalnum / isalpha / isspace / tolower */
#include <stdio.h>  /* snprintf */
#include <string.h> /* memcmp / memset / strlen */

#define DC__FG_CRAM_MAX_DEPTH 16u
#define DC__FG_CRAM_ENTITY_MAX 32u
#define DC__FG_CRAM_RAW_DELIM_MAX 16u

#define DC__FG_CRAM_RAW_NONE 0u
#define DC__FG_CRAM_RAW_CPP 1u
#define DC__FG_CRAM_RAW_RUST 2u
#define DC__FG_CRAM_RAW_CSHARP 3u

#define DC__FG_CRAM_HDR_NONE 0u
#define DC__FG_CRAM_HDR_FOR 1u
#define DC__FG_CRAM_HDR_CPP_IF 2u
#define DC__FG_CRAM_HDR_OTHER 3u

typedef struct
{
  bool_t bIsGo;
  bool_t bIsTsLike;
  bool_t bIsJsx;
  bool_t bIsJsLike;
  bool_t bSingleQuoteStr;
  bool_t bIsCLike;
  bool_t bIsCpp;
  bool_t bIsRust;
  bool_t bIsCSharp;
  bool_t bIsJava;
} dc__fg_cram_lang_st;

typedef struct
{
  size_t auSemiAtDepth[DC__FG_CRAM_MAX_DEPTH];
  bool_t abTypeBrace[DC__FG_CRAM_MAX_DEPTH];
  size_t auTplBraceBase[DC__FG_CRAM_MAX_DEPTH];
  size_t uTplDepth;
  size_t uBraceDepth;
  size_t uBracketDepth;
  size_t uParenDepth;
  size_t uHeaderParenDepth;
  size_t uLastCodeEnd;
  size_t uRawDelimLen;
  size_t uRustHashes;
  uint8 u8RawMode;
  uint8 u8HeaderKind;
  bool_t bWaitHeaderParen;
  bool_t bGoForHeader;
  bool_t bInString;
  bool_t bInBlockComment;
  bool_t bCanStartRegex;
  bool_t bInRegex;
  bool_t bInRegexClass;
  bool_t bInTsTypeDecl;
  bool_t bTsTypeIsInterface;
  bool_t bAfterCloseParen;
  bool_t bWaitTsVarColon;
  bool_t bInTsVarTypeAnn;
  char cQuote;
  char cLastPunct;
  char acRawDelim[24];
} dc__fg_cram_lex_st;

/* ==========================================================================
 * 1. ASCII 安全字符串与路径段边界辅助（零堆分配、无 locale 依赖）
 * ========================================================================== */

static bool_t dc__fg_cram_is_ident(dm_in char cCh)
{
  return ((0 != isalnum((unsigned char)cCh)) || ('_' == cCh)) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__fg_cram_is_space(dm_in char cCh)
{
  return (0 != isspace((unsigned char)cCh)) ? DM_TRUE : DM_FALSE;
}

static char dc__fg_cram_tolower(dm_in char cCh)
{
  return (char)tolower((unsigned char)cCh);
}

static bool_t dc__fg_cram_ends_with_ci(dm_in const char *pcStr, dm_in const char *pcSuffix)
{
  size_t uStrLen = 0u;
  size_t uSufLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcStr) || (NULL == pcSuffix))
  {
    return DM_FALSE;
  }
  uStrLen = strlen(pcStr);
  uSufLen = strlen(pcSuffix);
  if (uStrLen < uSufLen)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uSufLen; uIdx++)
  {
    if (dc__fg_cram_tolower(pcStr[uStrLen - uSufLen + uIdx]) != dc__fg_cram_tolower(pcSuffix[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dc__fg_cram_starts_with_ci(dm_in const char *pcStr, dm_in const char *pcPrefix)
{
  size_t uPreLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcStr) || (NULL == pcPrefix))
  {
    return DM_FALSE;
  }
  uPreLen = strlen(pcPrefix);
  for (uIdx = 0u; uIdx < uPreLen; uIdx++)
  {
    if (('\0' == pcStr[uIdx]) ||
        (dc__fg_cram_tolower(pcStr[uIdx]) != dc__fg_cram_tolower(pcPrefix[uIdx])))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dc__fg_cram_contains_ci(dm_in const char *pcHay, dm_in const char *pcNeedle)
{
  size_t uHayLen = 0u;
  size_t uNeedLen = 0u;
  size_t uI = 0u;

  if ((NULL == pcHay) || (NULL == pcNeedle))
  {
    return DM_FALSE;
  }
  uHayLen = strlen(pcHay);
  uNeedLen = strlen(pcNeedle);
  if ((0u == uNeedLen) || (uHayLen < uNeedLen))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI <= (uHayLen - uNeedLen); uI++)
  {
    size_t uJ = 0u;
    for (uJ = 0u; uJ < uNeedLen; uJ++)
    {
      if (dc__fg_cram_tolower(pcHay[uI + uJ]) != dc__fg_cram_tolower(pcNeedle[uJ]))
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

static bool_t dc__fg_cram_seg_eq_ci(dm_in const char *pcSeg, dm_in size_t uSegLen,
                                    dm_in const char *pcTarget)
{
  size_t uTarLen = strlen(pcTarget);
  size_t uI = 0u;

  if (uSegLen != uTarLen)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uSegLen; uI++)
  {
    if (dc__fg_cram_tolower(pcSeg[uI]) != dc__fg_cram_tolower(pcTarget[uI]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static const char *dc__fg_cram_basename(dm_in const char *pcPath)
{
  const char *pcBase = pcPath;
  const char *pcCur = pcPath;

  while ('\0' != *pcCur)
  {
    if (('/' == *pcCur) || ('\\' == *pcCur))
    {
      pcBase = pcCur + 1;
    }
    pcCur++;
  }
  return pcBase;
}

static bool_t dc__fg_cram_has_excluded_dir(dm_in const char *pcPath)
{
  static const char *const s_apcDirs[] = {
      "generated", "gen",   "third_party", "vendor", "node_modules",
      "dist",      "build", "test",        "tests",  "__tests__"};
  const char *pcSeg = pcPath;
  const char *pcCur = pcPath;

  while ('\0' != *pcCur)
  {
    if (('/' == *pcCur) || ('\\' == *pcCur))
    {
      size_t uSegLen = (size_t)(pcCur - pcSeg);
      if (uSegLen > 0u)
      {
        size_t uK = 0u;
        for (uK = 0u; uK < (sizeof(s_apcDirs) / sizeof(s_apcDirs[0])); uK++)
        {
          if (DM_TRUE == dc__fg_cram_seg_eq_ci(pcSeg, uSegLen, s_apcDirs[uK]))
          {
            return DM_TRUE;
          }
        }
      }
      pcSeg = pcCur + 1;
    }
    pcCur++;
  }
  return DM_FALSE;
}

bool_t dc_fg_cram_path_eligible(dm_in const char *pcPath)
{
  static const char *const s_apcExts[] = {
      ".c",    ".h",    ".cc",   ".cpp", ".cxx", ".hh",  ".hpp",
      ".m",    ".mm",   ".js",   ".mjs", ".cjs", ".ts",  ".tsx",
      ".jsx",  ".dart", ".java", ".cs",  ".rs",  ".go",  ".swift"};
  static const char *const s_apcSkipNames[] = {
      "_gen.", ".pb.", ".g.dart", ".min.", "_test.", ".test.", ".spec.", "_spec."};
  const char *pcBase = NULL;
  bool_t bExtMatch = DM_FALSE;
  size_t uI = 0u;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < (sizeof(s_apcExts) / sizeof(s_apcExts[0])); uI++)
  {
    if (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, s_apcExts[uI]))
    {
      bExtMatch = DM_TRUE;
      break;
    }
  }
  if (DM_FALSE == bExtMatch)
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dc__fg_cram_has_excluded_dir(pcPath))
  {
    return DM_FALSE;
  }
  pcBase = dc__fg_cram_basename(pcPath);
  if (DM_TRUE == dc__fg_cram_starts_with_ci(pcBase, "test_"))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < (sizeof(s_apcSkipNames) / sizeof(s_apcSkipNames[0])); uI++)
  {
    if (DM_TRUE == dc__fg_cram_contains_ci(pcBase, s_apcSkipNames[uI]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

/* ==========================================================================
 * 2. 语言标志、行级豁免与防串态词法子步
 * ========================================================================== */

static void dc__fg_cram_detect_lang(dm_in const char *pcPath, dm_out dc__fg_cram_lang_st *pstLang)
{
  memset(pstLang, 0, sizeof(*pstLang));
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return;
  }
  pstLang->bIsGo = dc__fg_cram_ends_with_ci(pcPath, ".go");
  pstLang->bIsJsx = (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".tsx")) ||
                    (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".jsx"));
  pstLang->bIsTsLike = (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".ts")) ||
                       (DM_TRUE == pstLang->bIsJsx);
  pstLang->bIsJsLike = (DM_TRUE == pstLang->bIsTsLike) ||
                       (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".js")) ||
                       (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".mjs")) ||
                       (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".cjs"));
  pstLang->bSingleQuoteStr = (DM_TRUE == pstLang->bIsJsLike) ||
                             (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".dart"));
  pstLang->bIsCpp = (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".cc")) ||
                    (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".cpp")) ||
                    (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".cxx")) ||
                    (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".hh")) ||
                    (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".hpp")) ||
                    (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".mm"));
  pstLang->bIsCLike = (DM_TRUE == pstLang->bIsCpp) ||
                      (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".c")) ||
                      (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".h")) ||
                      (DM_TRUE == dc__fg_cram_ends_with_ci(pcPath, ".m"));
  pstLang->bIsRust = dc__fg_cram_ends_with_ci(pcPath, ".rs");
  pstLang->bIsCSharp = dc__fg_cram_ends_with_ci(pcPath, ".cs");
  pstLang->bIsJava = dc__fg_cram_ends_with_ci(pcPath, ".java");
  return;
}

static bool_t dc__fg_cram_word_prefix(dm_in const char *pcBuf, dm_in size_t uLen,
                                      dm_in const char *pcWord, dm_out size_t *puAfter)
{
  size_t uWLen = strlen(pcWord);

  if ((uLen <= uWLen) || (0 != memcmp(pcBuf, pcWord, uWLen)) ||
      (DM_FALSE == dc__fg_cram_is_space(pcBuf[uWLen])))
  {
    return DM_FALSE;
  }
  if (NULL != puAfter)
  {
    size_t uPos = uWLen;
    while ((uPos < uLen) && (DM_TRUE == dc__fg_cram_is_space(pcBuf[uPos])))
    {
      uPos++;
    }
    *puAfter = uPos;
  }
  return DM_TRUE;
}

static void dc__fg_cram_detect_ts_type_decl(dm_in const char *pcStr, dm_in size_t uLen,
                                            dm_out bool_t *pbIsTypeDecl,
                                            dm_out bool_t *pbIsInterface)
{
  size_t uOff = 0u;

  *pbIsTypeDecl = DM_FALSE;
  *pbIsInterface = DM_FALSE;
  if (DM_TRUE == dc__fg_cram_word_prefix(pcStr, uLen, "export", &uOff))
  {
    pcStr += uOff;
    uLen -= uOff;
  }
  if (DM_TRUE == dc__fg_cram_word_prefix(pcStr, uLen, "declare", &uOff))
  {
    pcStr += uOff;
    uLen -= uOff;
  }
  if (DM_TRUE == dc__fg_cram_word_prefix(pcStr, uLen, "type", NULL))
  {
    *pbIsTypeDecl = DM_TRUE;
    *pbIsInterface = DM_FALSE;
    return;
  }
  if (DM_TRUE == dc__fg_cram_word_prefix(pcStr, uLen, "interface", NULL))
  {
    *pbIsTypeDecl = DM_TRUE;
    *pbIsInterface = DM_TRUE;
    return;
  }
  return;
}

static bool_t dc__fg_cram_is_case_break_line(dm_in const char *pcLine, dm_in size_t uStart,
                                             dm_in size_t uLastCodeEnd)
{
  const char *pcBody = pcLine + uStart;
  size_t uBodyLen = 0u;
  bool_t bCaseStart = DM_FALSE;

  if (uLastCodeEnd <= uStart)
  {
    return DM_FALSE;
  }
  uBodyLen = uLastCodeEnd - uStart;
  if (DM_TRUE == dc__fg_cram_word_prefix(pcBody, uBodyLen, "case", NULL))
  {
    bCaseStart = DM_TRUE;
  }
  else if ((uBodyLen >= 8u) && (0 == memcmp(pcBody, "default", 7u)))
  {
    size_t uP = 7u;
    while ((uP < uBodyLen) && (DM_TRUE == dc__fg_cram_is_space(pcBody[uP])))
    {
      uP++;
    }
    if ((uP < uBodyLen) && (':' == pcBody[uP]))
    {
      bCaseStart = DM_TRUE;
    }
  }
  if ((DM_FALSE == bCaseStart) || (uBodyLen < 6u))
  {
    return DM_FALSE;
  }
  if (0 != memcmp(pcBody + (uBodyLen - 6u), "break;", 6u))
  {
    return DM_FALSE;
  }
  if ((uBodyLen > 6u) && (DM_TRUE == dc__fg_cram_is_ident(pcBody[uBodyLen - 7u])))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

/* 防串态字符字面量匹配：防 Rust 'a 生命周期与 C++ 1'000 数字分隔符误开单引号，
 * 同时放行 Rust b'...' 与 C/C++ L'...' / u'...' / U'...' / u8'...' 前缀 */
static size_t dc__fg_cram_try_char_lit(dm_in const char *pcLine, dm_in size_t uEnd,
                                       dm_in size_t uPos,
                                       dm_in const dc__fg_cram_lang_st *pstLang)
{
  size_t uLim = 0u;
  size_t uJ = 0u;

  if ((uPos > 0u) && (DM_TRUE == dc__fg_cram_is_ident(pcLine[uPos - 1u])))
  {
    bool_t bPrefixOk = DM_FALSE;
    char cPrev = pcLine[uPos - 1u];

    if ((DM_TRUE == pstLang->bIsRust) && ('b' == cPrev) &&
        ((1u == uPos) || (DM_FALSE == dc__fg_cram_is_ident(pcLine[uPos - 2u]))))
    {
      bPrefixOk = DM_TRUE;
    }
    else if ((DM_TRUE == pstLang->bIsCLike) &&
             (('L' == cPrev) || ('u' == cPrev) || ('U' == cPrev)) &&
             ((1u == uPos) || (DM_FALSE == dc__fg_cram_is_ident(pcLine[uPos - 2u]))))
    {
      bPrefixOk = DM_TRUE;
    }
    else if ((DM_TRUE == pstLang->bIsCLike) && (uPos >= 2u) && ('u' == pcLine[uPos - 2u]) &&
             ('8' == cPrev) &&
             ((2u == uPos) || (DM_FALSE == dc__fg_cram_is_ident(pcLine[uPos - 3u]))))
    {
      bPrefixOk = DM_TRUE;
    }
    if (DM_FALSE == bPrefixOk)
    {
      return 0u;
    }
  }
  if ((uPos + 2u) >= uEnd)
  {
    return 0u;
  }
  if ('\\' == pcLine[uPos + 1u])
  {
    uLim = ((uPos + 6u) < uEnd) ? (uPos + 6u) : (uEnd - 1u);
    for (uJ = uPos + 3u; uJ <= uLim; uJ++)
    {
      if ('\'' == pcLine[uJ])
      {
        return uJ + 1u;
      }
    }
    return 0u;
  }
  if ('\'' == pcLine[uPos + 2u])
  {
    return uPos + 3u;
  }
  if ((unsigned char)pcLine[uPos + 1u] >= 0x80u)
  {
    uLim = ((uPos + 5u) < uEnd) ? (uPos + 5u) : (uEnd - 1u);
    for (uJ = uPos + 2u; uJ <= uLim; uJ++)
    {
      if ('\'' == pcLine[uJ])
      {
        return uJ + 1u;
      }
      if ((unsigned char)pcLine[uJ] < 0x80u)
      {
        return 0u;
      }
    }
  }
  return 0u;
}

static size_t dc__fg_cram_try_jsx_entity(dm_in const char *pcLine, dm_in size_t uEnd,
                                         dm_in size_t uPos)
{
  size_t uJ = uPos + 1u;
  size_t uLim = uPos + 1u + DC__FG_CRAM_ENTITY_MAX;

  if (uLim > uEnd)
  {
    uLim = uEnd;
  }
  while ((uJ < uLim) && ((0 != isalnum((unsigned char)pcLine[uJ])) || ('#' == pcLine[uJ])))
  {
    uJ++;
  }
  if ((uJ > (uPos + 1u)) && (uJ < uEnd) && (';' == pcLine[uJ]))
  {
    return uJ + 1u;
  }
  return 0u;
}

/* ==========================================================================
 * 3. 原始串、正则、模板串与单行作用域层级词法状态机
 * ========================================================================== */

static bool_t dc__fg_cram_word_eq(dm_in const char *pcWord, dm_in size_t uLen,
                                  dm_in const char *pcTarget)
{
  size_t uTarLen = strlen(pcTarget);
  return ((uLen == uTarLen) && (0 == memcmp(pcWord, pcTarget, uLen))) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__fg_cram_is_regex_prefix_kw(dm_in const char *pcWord, dm_in size_t uLen)
{
  static const char *const s_apcKws[] = {
      "return", "case",   "throw", "in",    "of",   "typeof",
      "void",   "delete", "yield", "await", "else", "do"};
  size_t uK = 0u;

  for (uK = 0u; uK < (sizeof(s_apcKws) / sizeof(s_apcKws[0])); uK++)
  {
    if (DM_TRUE == dc__fg_cram_word_eq(pcWord, uLen, s_apcKws[uK]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__fg_cram_punct_starts_regex(dm_in char cCh)
{
  switch (cCh)
  {
    case '=':
    case '(':
    case '[':
    case ',':
    case ':':
    case ';':
    case '!':
    case '&':
    case '|':
    case '?':
    case '{':
    case '~':
    case '+':
    case '-':
    case '*':
    case '%':
    case '^':
      return DM_TRUE;
    default:
      return DM_FALSE;
  }
}

static size_t dc__fg_cram_try_cpp_raw_start(dm_in const char *pcLine, dm_in size_t uEnd,
                                            dm_in size_t uQuotePos,
                                            dm_io dc__fg_cram_lex_st *pstLex)
{
  size_t uRPos = 0u;
  size_t uP = 0u;
  size_t uDLen = 0u;
  bool_t bPrefixOk = DM_FALSE;

  if ((0u == uQuotePos) || ('R' != pcLine[uQuotePos - 1u]))
  {
    return 0u;
  }
  uRPos = uQuotePos - 1u;
  if ((0u == uRPos) || (DM_FALSE == dc__fg_cram_is_ident(pcLine[uRPos - 1u])))
  {
    bPrefixOk = DM_TRUE;
  }
  else if ((uRPos >= 1u) &&
           (('L' == pcLine[uRPos - 1u]) || ('u' == pcLine[uRPos - 1u]) ||
            ('U' == pcLine[uRPos - 1u])) &&
           ((1u == uRPos) || (DM_FALSE == dc__fg_cram_is_ident(pcLine[uRPos - 2u]))))
  {
    bPrefixOk = DM_TRUE;
  }
  else if ((uRPos >= 2u) && ('u' == pcLine[uRPos - 2u]) && ('8' == pcLine[uRPos - 1u]) &&
           ((2u == uRPos) || (DM_FALSE == dc__fg_cram_is_ident(pcLine[uRPos - 3u]))))
  {
    bPrefixOk = DM_TRUE;
  }
  if (DM_FALSE == bPrefixOk)
  {
    return 0u;
  }

  uP = uQuotePos + 1u;
  while ((uP < uEnd) && ('(' != pcLine[uP]))
  {
    if ((uDLen >= DC__FG_CRAM_RAW_DELIM_MAX) || (DM_TRUE == dc__fg_cram_is_space(pcLine[uP])) ||
        (')' == pcLine[uP]) || ('\\' == pcLine[uP]))
    {
      return 0u;
    }
    uDLen++;
    uP++;
  }
  if ((uP >= uEnd) || ('(' != pcLine[uP]))
  {
    return 0u;
  }
  if (uDLen > 0u)
  {
    memcpy(pstLex->acRawDelim, pcLine + uQuotePos + 1u, uDLen);
  }
  pstLex->acRawDelim[uDLen] = '\0';
  pstLex->uRawDelimLen = uDLen;
  pstLex->bInString = DM_TRUE;
  pstLex->u8RawMode = DC__FG_CRAM_RAW_CPP;
  pstLex->cQuote = '"';
  pstLex->bWaitHeaderParen = DM_FALSE;
  pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
  pstLex->bAfterCloseParen = DM_FALSE;
  pstLex->bCanStartRegex = DM_FALSE;
  pstLex->cLastPunct = '\0';
  return uP + 1u;
}

static size_t dc__fg_cram_try_rust_raw_start(dm_in const char *pcLine, dm_in size_t uEnd,
                                             dm_in size_t uWordStart, dm_in size_t uWordEnd,
                                             dm_io dc__fg_cram_lex_st *pstLex)
{
  size_t uWLen = uWordEnd - uWordStart;
  size_t uP = uWordEnd;
  bool_t bRawPrefix = DM_FALSE;

  if ((1u == uWLen) && ('r' == pcLine[uWordStart]))
  {
    bRawPrefix = DM_TRUE;
  }
  else if ((2u == uWLen) && (('b' == pcLine[uWordStart]) || ('c' == pcLine[uWordStart])) &&
           ('r' == pcLine[uWordStart + 1u]))
  {
    bRawPrefix = DM_TRUE;
  }
  if (DM_FALSE == bRawPrefix)
  {
    return 0u;
  }
  while ((uP < uEnd) && ('#' == pcLine[uP]))
  {
    uP++;
  }
  if ((uP >= uEnd) || ('"' != pcLine[uP]))
  {
    return 0u;
  }
  pstLex->bInString = DM_TRUE;
  pstLex->u8RawMode = DC__FG_CRAM_RAW_RUST;
  pstLex->cQuote = '"';
  pstLex->uRustHashes = uP - uWordEnd;
  pstLex->bWaitHeaderParen = DM_FALSE;
  pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
  pstLex->bAfterCloseParen = DM_FALSE;
  pstLex->bCanStartRegex = DM_FALSE;
  pstLex->cLastPunct = '\0';
  return uP + 1u;
}

static size_t dc__fg_cram_try_csharp_raw_start(dm_in const char *pcLine, dm_in size_t uEnd,
                                               dm_in size_t uPos,
                                               dm_io dc__fg_cram_lex_st *pstLex)
{
  size_t uNext = 0u;

  if (('@' == pcLine[uPos]) && ((uPos + 1u) < uEnd) && ('"' == pcLine[uPos + 1u]))
  {
    uNext = uPos + 2u;
  }
  else if (('@' == pcLine[uPos]) && ((uPos + 2u) < uEnd) && ('$' == pcLine[uPos + 1u]) &&
           ('"' == pcLine[uPos + 2u]))
  {
    uNext = uPos + 3u;
  }
  else if (('$' == pcLine[uPos]) && ((uPos + 2u) < uEnd) && ('@' == pcLine[uPos + 1u]) &&
           ('"' == pcLine[uPos + 2u]))
  {
    uNext = uPos + 3u;
  }
  if (0u == uNext)
  {
    return 0u;
  }
  pstLex->bInString = DM_TRUE;
  pstLex->u8RawMode = DC__FG_CRAM_RAW_CSHARP;
  pstLex->cQuote = '"';
  pstLex->bWaitHeaderParen = DM_FALSE;
  pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
  pstLex->bAfterCloseParen = DM_FALSE;
  pstLex->bCanStartRegex = DM_FALSE;
  pstLex->cLastPunct = '\0';
  return uNext;
}

static size_t dc__fg_cram_scan_string_step(dm_in const char *pcLine, dm_in size_t uEnd,
                                           dm_in size_t uI,
                                           dm_in const dc__fg_cram_lang_st *pstLang,
                                           dm_io dc__fg_cram_lex_st *pstLex)
{
  char cCh = pcLine[uI];

  if (DC__FG_CRAM_RAW_CPP == pstLex->u8RawMode)
  {
    size_t uCloseEnd = uI + 1u + pstLex->uRawDelimLen;
    if ((')' == cCh) && (uCloseEnd < uEnd) && ('"' == pcLine[uCloseEnd]) &&
        ((0u == pstLex->uRawDelimLen) ||
         (0 == memcmp(pcLine + uI + 1u, pstLex->acRawDelim, pstLex->uRawDelimLen))))
    {
      pstLex->bInString = DM_FALSE;
      pstLex->u8RawMode = DC__FG_CRAM_RAW_NONE;
      pstLex->cQuote = '\0';
      pstLex->uRawDelimLen = 0u;
      pstLex->bCanStartRegex = DM_FALSE;
      pstLex->uLastCodeEnd = uCloseEnd + 1u;
      return uCloseEnd + 1u;
    }
    pstLex->uLastCodeEnd = uI + 1u;
    return uI + 1u;
  }

  if (DC__FG_CRAM_RAW_RUST == pstLex->u8RawMode)
  {
    if (('"' == cCh) && ((uI + pstLex->uRustHashes) < uEnd))
    {
      size_t uH = 0u;
      bool_t bAllHash = DM_TRUE;
      for (uH = 0u; uH < pstLex->uRustHashes; uH++)
      {
        if ('#' != pcLine[uI + 1u + uH])
        {
          bAllHash = DM_FALSE;
          break;
        }
      }
      if (DM_TRUE == bAllHash)
      {
        size_t uAfter = uI + 1u + pstLex->uRustHashes;
        pstLex->bInString = DM_FALSE;
        pstLex->u8RawMode = DC__FG_CRAM_RAW_NONE;
        pstLex->cQuote = '\0';
        pstLex->uRustHashes = 0u;
        pstLex->bCanStartRegex = DM_FALSE;
        pstLex->uLastCodeEnd = uAfter;
        return uAfter;
      }
    }
    pstLex->uLastCodeEnd = uI + 1u;
    return uI + 1u;
  }

  if (DC__FG_CRAM_RAW_CSHARP == pstLex->u8RawMode)
  {
    if ('"' == cCh)
    {
      if (((uI + 1u) < uEnd) && ('"' == pcLine[uI + 1u]))
      {
        pstLex->uLastCodeEnd = uI + 2u;
        return uI + 2u;
      }
      pstLex->bInString = DM_FALSE;
      pstLex->u8RawMode = DC__FG_CRAM_RAW_NONE;
      pstLex->cQuote = '\0';
      pstLex->bCanStartRegex = DM_FALSE;
    }
    pstLex->uLastCodeEnd = uI + 1u;
    return uI + 1u;
  }

  {
    bool_t bGoRaw = (DM_TRUE == pstLang->bIsGo) && ('`' == pstLex->cQuote);
    if ((DM_FALSE == bGoRaw) && ('\\' == cCh) && ((uI + 1u) < uEnd))
    {
      pstLex->uLastCodeEnd = uI + 2u;
      return uI + 2u;
    }
    if ((DM_TRUE == pstLang->bIsJsLike) && ('`' == pstLex->cQuote) && ('$' == cCh) &&
        ((uI + 1u) < uEnd) && ('{' == pcLine[uI + 1u]))
    {
      if (pstLex->uTplDepth < DC__FG_CRAM_MAX_DEPTH)
      {
        pstLex->auTplBraceBase[pstLex->uTplDepth] = pstLex->uBraceDepth;
        pstLex->uTplDepth++;
      }
      pstLex->uBraceDepth++;
      if (pstLex->uBraceDepth < DC__FG_CRAM_MAX_DEPTH)
      {
        pstLex->abTypeBrace[pstLex->uBraceDepth] = DM_FALSE;
      }
      pstLex->bInString = DM_FALSE;
      pstLex->cQuote = '\0';
      pstLex->bCanStartRegex = DM_TRUE;
      pstLex->bAfterCloseParen = DM_FALSE;
      pstLex->cLastPunct = '{';
      pstLex->uLastCodeEnd = uI + 2u;
      return uI + 2u;
    }
    if (cCh == pstLex->cQuote)
    {
      pstLex->bInString = DM_FALSE;
      pstLex->cQuote = '\0';
      pstLex->bCanStartRegex = DM_FALSE;
    }
    pstLex->uLastCodeEnd = uI + 1u;
    return uI + 1u;
  }
}

static size_t dc__fg_cram_scan_regex_step(dm_in const char *pcLine, dm_in size_t uEnd,
                                          dm_in size_t uI, dm_io dc__fg_cram_lex_st *pstLex)
{
  char cCh = pcLine[uI];

  if (('\\' == cCh) && ((uI + 1u) < uEnd))
  {
    pstLex->uLastCodeEnd = uI + 2u;
    return uI + 2u;
  }
  if ('[' == cCh)
  {
    pstLex->bInRegexClass = DM_TRUE;
    pstLex->uLastCodeEnd = uI + 1u;
    return uI + 1u;
  }
  if (']' == cCh)
  {
    pstLex->bInRegexClass = DM_FALSE;
    pstLex->uLastCodeEnd = uI + 1u;
    return uI + 1u;
  }
  if (('/' == cCh) && (DM_FALSE == pstLex->bInRegexClass))
  {
    size_t uNext = uI + 1u;
    while ((uNext < uEnd) && (0 != isalpha((unsigned char)pcLine[uNext])))
    {
      uNext++;
    }
    pstLex->bInRegex = DM_FALSE;
    pstLex->bCanStartRegex = DM_FALSE;
    pstLex->bAfterCloseParen = DM_FALSE;
    pstLex->cLastPunct = '\0';
    pstLex->uLastCodeEnd = uNext;
    return uNext;
  }
  pstLex->uLastCodeEnd = uI + 1u;
  return uI + 1u;
}

static void dc__fg_cram_scan_punct(dm_in char cCh, dm_in const dc__fg_cram_lang_st *pstLang,
                                   dm_io dc__fg_cram_lex_st *pstLex)
{
  if ('(' == cCh)
  {
    pstLex->uParenDepth++;
    if (pstLex->uHeaderParenDepth > 0u)
    {
      pstLex->uHeaderParenDepth++;
    }
    else if (DM_TRUE == pstLex->bWaitHeaderParen)
    {
      pstLex->uHeaderParenDepth = 1u;
      pstLex->bWaitHeaderParen = DM_FALSE;
      pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
    }
    pstLex->bAfterCloseParen = DM_FALSE;
    pstLex->bCanStartRegex = DM_TRUE;
    pstLex->cLastPunct = '(';
    return;
  }

  pstLex->bWaitHeaderParen = DM_FALSE;
  pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;

  if (')' == cCh)
  {
    if (pstLex->uParenDepth > 0u)
    {
      pstLex->uParenDepth--;
    }
    if (pstLex->uHeaderParenDepth > 0u)
    {
      pstLex->uHeaderParenDepth--;
    }
    pstLex->bAfterCloseParen = DM_TRUE;
    pstLex->bCanStartRegex = DM_FALSE;
    pstLex->cLastPunct = ')';
    return;
  }

  if (':' == cCh)
  {
    if ((DM_TRUE == pstLang->bIsTsLike) && (DM_TRUE == pstLex->bWaitTsVarColon) &&
        (0u == pstLex->uBraceDepth) && (0u == pstLex->uParenDepth) &&
        (0u == pstLex->uBracketDepth))
    {
      pstLex->bWaitTsVarColon = DM_FALSE;
      pstLex->bInTsVarTypeAnn = DM_TRUE;
    }
    /* bAfterCloseParen 跨 ':' 保持，支持 TS function f(): { a: number; b: string; } { */
    pstLex->bCanStartRegex = DM_TRUE;
    pstLex->cLastPunct = ':';
    return;
  }

  {
    bool_t bWasAfterCloseParen = pstLex->bAfterCloseParen;
    pstLex->bAfterCloseParen = DM_FALSE;

    if ('[' == cCh)
    {
      pstLex->uBracketDepth++;
    }
    else if (']' == cCh)
    {
      if (pstLex->uBracketDepth > 0u)
      {
        pstLex->uBracketDepth--;
      }
    }
    else if ('{' == cCh)
    {
      bool_t bParentType = (pstLex->uBraceDepth > 0u) &&
                           (pstLex->uBraceDepth < DC__FG_CRAM_MAX_DEPTH) &&
                           (DM_TRUE == pstLex->abTypeBrace[pstLex->uBraceDepth]);
      bool_t bStartType = DM_FALSE;

      pstLex->bGoForHeader = DM_FALSE;
      if (DM_TRUE == pstLang->bIsTsLike)
      {
        if ((DM_TRUE == pstLex->bInTsTypeDecl) || (DM_TRUE == bParentType) ||
            ((':' == pstLex->cLastPunct) &&
             ((pstLex->uParenDepth > 0u) || (DM_TRUE == bWasAfterCloseParen) ||
              (DM_TRUE == pstLex->bInTsVarTypeAnn))))
        {
          bStartType = DM_TRUE;
        }
      }
      pstLex->uBraceDepth++;
      if (pstLex->uBraceDepth < DC__FG_CRAM_MAX_DEPTH)
      {
        pstLex->abTypeBrace[pstLex->uBraceDepth] = bStartType;
      }
    }
    else if ('}' == cCh)
    {
      if (pstLex->uBraceDepth > 0u)
      {
        if (pstLex->uBraceDepth < DC__FG_CRAM_MAX_DEPTH)
        {
          pstLex->abTypeBrace[pstLex->uBraceDepth] = DM_FALSE;
        }
        pstLex->uBraceDepth--;
      }
      if ((0u == pstLex->uBraceDepth) && (DM_TRUE == pstLex->bTsTypeIsInterface))
      {
        pstLex->bInTsTypeDecl = DM_FALSE;
        pstLex->bTsTypeIsInterface = DM_FALSE;
      }
      if ((DM_TRUE == pstLang->bIsJsLike) && (pstLex->uTplDepth > 0u) &&
          (pstLex->uBraceDepth == pstLex->auTplBraceBase[pstLex->uTplDepth - 1u]))
      {
        pstLex->uTplDepth--;
        pstLex->bInString = DM_TRUE;
        pstLex->cQuote = '`';
        pstLex->bCanStartRegex = DM_FALSE;
        pstLex->cLastPunct = '\0';
        return;
      }
    }
    else if ('=' == cCh)
    {
      if ((0u == pstLex->uBraceDepth) && (0u == pstLex->uParenDepth) &&
          (0u == pstLex->uBracketDepth))
      {
        pstLex->bWaitTsVarColon = DM_FALSE;
        pstLex->bInTsVarTypeAnn = DM_FALSE;
      }
    }
    else if (';' == cCh)
    {
      bool_t bInTypeBrace = (pstLex->uBraceDepth > 0u) &&
                            (pstLex->uBraceDepth < DC__FG_CRAM_MAX_DEPTH) &&
                            (DM_TRUE == pstLex->abTypeBrace[pstLex->uBraceDepth]);

      if ((0u == pstLex->uHeaderParenDepth) && (0u == pstLex->uBracketDepth) &&
          (DM_FALSE == pstLex->bGoForHeader) && (DM_FALSE == bInTypeBrace))
      {
        size_t uSlot = (pstLex->uBraceDepth < DC__FG_CRAM_MAX_DEPTH) ? pstLex->uBraceDepth
                                                                     : (DC__FG_CRAM_MAX_DEPTH - 1u);
        pstLex->auSemiAtDepth[uSlot]++;
      }
      if (0u == pstLex->uBraceDepth)
      {
        pstLex->bInTsTypeDecl = DM_FALSE;
        pstLex->bTsTypeIsInterface = DM_FALSE;
        pstLex->bWaitTsVarColon = DM_FALSE;
        pstLex->bInTsVarTypeAnn = DM_FALSE;
      }
    }
  }

  pstLex->bCanStartRegex = dc__fg_cram_punct_starts_regex(cCh);
  pstLex->cLastPunct = (0 != isdigit((unsigned char)cCh)) ? '\0' : cCh;
  return;
}

static size_t dc__fg_cram_scan_step(dm_in const char *pcLine, dm_in size_t uEnd, dm_in size_t uI,
                                    dm_in const dc__fg_cram_lang_st *pstLang,
                                    dm_io dc__fg_cram_lex_st *pstLex)
{
  char cCh = pcLine[uI];

  if (DM_TRUE == pstLex->bInBlockComment)
  {
    if (('*' == cCh) && ((uI + 1u) < uEnd) && ('/' == pcLine[uI + 1u]))
    {
      pstLex->bInBlockComment = DM_FALSE;
      return uI + 2u;
    }
    return uI + 1u;
  }
  if (DM_TRUE == pstLex->bInString)
  {
    return dc__fg_cram_scan_string_step(pcLine, uEnd, uI, pstLang, pstLex);
  }
  if (DM_TRUE == pstLex->bInRegex)
  {
    return dc__fg_cram_scan_regex_step(pcLine, uEnd, uI, pstLex);
  }
  if (('/' == cCh) && ((uI + 1u) < uEnd) && ('/' == pcLine[uI + 1u]))
  {
    return uEnd;
  }
  if (('/' == cCh) && ((uI + 1u) < uEnd) && ('*' == pcLine[uI + 1u]))
  {
    pstLex->bInBlockComment = DM_TRUE;
    return uI + 2u;
  }
  if (DM_TRUE == dc__fg_cram_is_space(cCh))
  {
    return uI + 1u;
  }
  if ((DM_TRUE == pstLang->bIsJsLike) && (DM_TRUE == pstLex->bCanStartRegex) && ('/' == cCh))
  {
    pstLex->bInRegex = DM_TRUE;
    pstLex->bInRegexClass = DM_FALSE;
    pstLex->bWaitHeaderParen = DM_FALSE;
    pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
    pstLex->bAfterCloseParen = DM_FALSE;
    pstLex->cLastPunct = '\0';
    pstLex->uLastCodeEnd = uI + 1u;
    return uI + 1u;
  }
  if (('=' == cCh) && ((uI + 1u) < uEnd) && ('>' == pcLine[uI + 1u]))
  {
    pstLex->bWaitHeaderParen = DM_FALSE;
    pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
    pstLex->bAfterCloseParen = DM_FALSE;
    pstLex->bCanStartRegex = DM_TRUE;
    pstLex->cLastPunct = '>';
    pstLex->uLastCodeEnd = uI + 2u;
    return uI + 2u;
  }
  if ((DM_TRUE == pstLang->bIsCSharp) && (('@' == cCh) || ('$' == cCh)))
  {
    size_t uNext = dc__fg_cram_try_csharp_raw_start(pcLine, uEnd, uI, pstLex);
    if (uNext > uI)
    {
      pstLex->uLastCodeEnd = uNext;
      return uNext;
    }
  }
  if ((DM_TRUE == pstLang->bIsCpp) && ('"' == cCh))
  {
    size_t uNext = dc__fg_cram_try_cpp_raw_start(pcLine, uEnd, uI, pstLex);
    if (uNext > uI)
    {
      pstLex->uLastCodeEnd = uNext;
      return uNext;
    }
  }
  if (('"' == cCh) || ('`' == cCh) || ((DM_TRUE == pstLang->bSingleQuoteStr) && ('\'' == cCh)))
  {
    pstLex->bWaitHeaderParen = DM_FALSE;
    pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
    pstLex->bAfterCloseParen = DM_FALSE;
    pstLex->bCanStartRegex = DM_FALSE;
    pstLex->cLastPunct = '\0';
    pstLex->bInString = DM_TRUE;
    pstLex->u8RawMode = DC__FG_CRAM_RAW_NONE;
    pstLex->cQuote = cCh;
    pstLex->uLastCodeEnd = uI + 1u;
    return uI + 1u;
  }
  if ('\'' == cCh)
  {
    size_t uNext = dc__fg_cram_try_char_lit(pcLine, uEnd, uI, pstLang);
    pstLex->bWaitHeaderParen = DM_FALSE;
    pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
    pstLex->bAfterCloseParen = DM_FALSE;
    pstLex->bCanStartRegex = DM_FALSE;
    pstLex->cLastPunct = '\0';
    if (uNext > uI)
    {
      pstLex->uLastCodeEnd = uNext;
      return uNext;
    }
    pstLex->uLastCodeEnd = uI + 1u;
    return uI + 1u;
  }
  if ((DM_TRUE == pstLang->bIsJsx) && ('&' == cCh))
  {
    size_t uNext = dc__fg_cram_try_jsx_entity(pcLine, uEnd, uI);
    if (uNext > uI)
    {
      pstLex->bWaitHeaderParen = DM_FALSE;
      pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
      pstLex->bAfterCloseParen = DM_FALSE;
      pstLex->bCanStartRegex = DM_FALSE;
      pstLex->cLastPunct = '\0';
      pstLex->uLastCodeEnd = uNext;
      return uNext;
    }
  }
  if ((0 != isalpha((unsigned char)cCh)) || ('_' == cCh))
  {
    size_t uWordEnd = uI + 1u;
    size_t uWordLen = 0u;
    while ((uWordEnd < uEnd) && (DM_TRUE == dc__fg_cram_is_ident(pcLine[uWordEnd])))
    {
      uWordEnd++;
    }
    uWordLen = uWordEnd - uI;
    if (DM_TRUE == pstLang->bIsRust)
    {
      size_t uNext = dc__fg_cram_try_rust_raw_start(pcLine, uEnd, uI, uWordEnd, pstLex);
      if (uNext > uI)
      {
        pstLex->uLastCodeEnd = uNext;
        return uNext;
      }
    }
    if (DM_TRUE == dc__fg_cram_word_eq(pcLine + uI, uWordLen, "for"))
    {
      pstLex->bWaitHeaderParen = DM_TRUE;
      pstLex->u8HeaderKind = DC__FG_CRAM_HDR_FOR;
      if (DM_TRUE == pstLang->bIsGo)
      {
        pstLex->bGoForHeader = DM_TRUE;
      }
    }
    else if ((DM_TRUE == pstLang->bIsCpp) &&
             (DM_TRUE == dc__fg_cram_word_eq(pcLine + uI, uWordLen, "if")))
    {
      pstLex->bWaitHeaderParen = DM_TRUE;
      pstLex->u8HeaderKind = DC__FG_CRAM_HDR_CPP_IF;
    }
    else if ((DM_TRUE == pstLang->bIsCpp) &&
             (DM_TRUE == dc__fg_cram_word_eq(pcLine + uI, uWordLen, "switch")))
    {
      pstLex->bWaitHeaderParen = DM_TRUE;
      pstLex->u8HeaderKind = DC__FG_CRAM_HDR_OTHER;
    }
    else if ((DM_TRUE == pstLang->bIsJava) &&
             (DM_TRUE == dc__fg_cram_word_eq(pcLine + uI, uWordLen, "try")))
    {
      pstLex->bWaitHeaderParen = DM_TRUE;
      pstLex->u8HeaderKind = DC__FG_CRAM_HDR_OTHER;
    }
    else if ((DM_TRUE == pstLex->bWaitHeaderParen) &&
             (DC__FG_CRAM_HDR_FOR == pstLex->u8HeaderKind) &&
             (DM_TRUE == dc__fg_cram_word_eq(pcLine + uI, uWordLen, "await")))
    {
      /* for await (...) 保持等待括号 */
    }
    else if ((DM_TRUE == pstLex->bWaitHeaderParen) &&
             (DC__FG_CRAM_HDR_CPP_IF == pstLex->u8HeaderKind) &&
             (DM_TRUE == dc__fg_cram_word_eq(pcLine + uI, uWordLen, "constexpr")))
    {
      /* C++17 if constexpr (...) 保持等待括号 */
    }
    else
    {
      pstLex->bWaitHeaderParen = DM_FALSE;
      pstLex->u8HeaderKind = DC__FG_CRAM_HDR_NONE;
    }

    if ((DM_TRUE == pstLang->bIsTsLike) && (0u == pstLex->uBraceDepth) &&
        (0u == pstLex->uParenDepth) && (0u == pstLex->uBracketDepth) &&
        ((DM_TRUE == dc__fg_cram_word_eq(pcLine + uI, uWordLen, "const")) ||
         (DM_TRUE == dc__fg_cram_word_eq(pcLine + uI, uWordLen, "let")) ||
         (DM_TRUE == dc__fg_cram_word_eq(pcLine + uI, uWordLen, "var"))))
    {
      pstLex->bWaitTsVarColon = DM_TRUE;
    }

    pstLex->bAfterCloseParen = DM_FALSE;
    pstLex->cLastPunct = '\0';
    pstLex->bCanStartRegex = dc__fg_cram_is_regex_prefix_kw(pcLine + uI, uWordLen);
    pstLex->uLastCodeEnd = uWordEnd;
    return uWordEnd;
  }

  pstLex->uLastCodeEnd = uI + 1u;
  dc__fg_cram_scan_punct(cCh, pstLang, pstLex);
  return uI + 1u;
}

static bool_t dc__fg_cram_line_in_removed(dm_in const dc__fg_lines_st *pstRemoved,
                                          dm_in uint64 u64Line)
{
  size_t uJ = 0u;

  for (uJ = 0u; uJ < pstRemoved->uLen; uJ++)
  {
    if (pstRemoved->pstItems[uJ].u64Line == u64Line)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

bool_t dc_fg_is_crammed_line(dm_in const char *pcLine, dm_in size_t uLen,
                             dm_in const char *pcPath)
{
  dc__fg_cram_lang_st stLang;
  dc__fg_cram_lex_st stLex;
  size_t uStart = 0u;
  size_t uEnd = uLen;
  size_t uI = 0u;
  size_t uMaxSemi = 0u;

  if ((NULL == pcLine) || (0u == uLen))
  {
    return DM_FALSE;
  }
  while ((uEnd > 0u) && (('\r' == pcLine[uEnd - 1u]) || ('\n' == pcLine[uEnd - 1u])))
  {
    uEnd--;
  }
  while ((uStart < uEnd) && (DM_TRUE == dc__fg_cram_is_space(pcLine[uStart])))
  {
    uStart++;
  }
  if (uStart >= uEnd)
  {
    return DM_FALSE;
  }
  if ('#' == pcLine[uStart])
  {
    return DM_FALSE;
  }
  if (('/' == pcLine[uStart]) && ((uStart + 1u) < uEnd) && ('/' == pcLine[uStart + 1u]))
  {
    return DM_FALSE;
  }
  if ('*' == pcLine[uStart])
  {
    if (((uStart + 1u) == uEnd) || (DM_TRUE == dc__fg_cram_is_space(pcLine[uStart + 1u])) ||
        ('/' == pcLine[uStart + 1u]))
    {
      return DM_FALSE;
    }
    if (('*' == pcLine[uStart + 1u]) &&
        (((uStart + 2u) == uEnd) || (DM_TRUE == dc__fg_cram_is_space(pcLine[uStart + 2u])) ||
         ('/' == pcLine[uStart + 2u]) || ('*' == pcLine[uStart + 2u])))
    {
      return DM_FALSE;
    }
  }

  dc__fg_cram_detect_lang(pcPath, &stLang);
  memset(&stLex, 0, sizeof(stLex));
  stLex.bCanStartRegex = DM_TRUE;
  if (DM_TRUE == stLang.bIsTsLike)
  {
    dc__fg_cram_detect_ts_type_decl(pcLine + uStart, uEnd - uStart, &stLex.bInTsTypeDecl,
                                    &stLex.bTsTypeIsInterface);
  }

  uI = uStart;
  while (uI < uEnd)
  {
    uI = dc__fg_cram_scan_step(pcLine, uEnd, uI, &stLang, &stLex);
  }

  if ((DM_TRUE == stLang.bIsCLike) && (stLex.uLastCodeEnd > uStart) &&
      ('\\' == pcLine[stLex.uLastCodeEnd - 1u]))
  {
    return DM_FALSE;
  }

  for (uI = 0u; uI < DC__FG_CRAM_MAX_DEPTH; uI++)
  {
    if (stLex.auSemiAtDepth[uI] > uMaxSemi)
    {
      uMaxSemi = stLex.auSemiAtDepth[uI];
    }
  }
  if (uMaxSemi < 2u)
  {
    return DM_FALSE;
  }
  if ((2u == uMaxSemi) && (2u == stLex.auSemiAtDepth[0]) &&
      (DM_TRUE == dc__fg_cram_is_case_break_line(pcLine, uStart, stLex.uLastCodeEnd)))
  {
    bool_t bDeeperSemi = DM_FALSE;
    size_t uD = 0u;

    for (uD = 1u; uD < DC__FG_CRAM_MAX_DEPTH; uD++)
    {
      if (stLex.auSemiAtDepth[uD] > 0u)
      {
        bDeeperSemi = DM_TRUE;
        break;
      }
    }
    if (DM_FALSE == bDeeperSemi)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

void dc_fg_check_cat6_crammed(dm_in const dc__fg_file_st *pstFile, dm_io dc__fg_findings_st *pstFs)
{
  size_t uI = 0u;
  size_t uAddedCram = 0u;
  size_t uRemovedCram = 0u;
  uint64 u64FirstFallback = 0u;
  uint64 u64FirstNew = 0u;
  bool_t bHasFirstNew = DM_FALSE;
  uint64 u64FirstLine = 0u;

  if ((NULL == pstFile) || (NULL == pstFs) || (DM_TRUE == pstFile->bDeleted))
  {
    return;
  }
  if (DM_FALSE == dc_fg_cram_path_eligible(pstFile->pcPath))
  {
    return;
  }
  for (uI = 0u; uI < pstFile->stAdded.uLen; uI++)
  {
    const dc__fg_line_st *pstL = &pstFile->stAdded.pstItems[uI];
    if (DM_TRUE == dc_fg_is_crammed_line(pstL->pcText, pstL->uLen, pstFile->pcPath))
    {
      if (0u == uAddedCram)
      {
        u64FirstFallback = pstL->u64Line;
      }
      if ((DM_FALSE == bHasFirstNew) &&
          (DM_FALSE == dc__fg_cram_line_in_removed(&pstFile->stRemoved, pstL->u64Line)))
      {
        u64FirstNew = pstL->u64Line;
        bHasFirstNew = DM_TRUE;
      }
      uAddedCram++;
    }
  }
  for (uI = 0u; uI < pstFile->stRemoved.uLen; uI++)
  {
    const dc__fg_line_st *pstL = &pstFile->stRemoved.pstItems[uI];
    if (DM_TRUE == dc_fg_is_crammed_line(pstL->pcText, pstL->uLen, pstFile->pcPath))
    {
      uRemovedCram++;
    }
  }
  if (uAddedCram > uRemovedCram)
  {
    char acDetail[256];
    size_t uNet = uAddedCram - uRemovedCram;
    u64FirstLine = (DM_TRUE == bHasFirstNew) ? u64FirstNew : u64FirstFallback;
    (void)snprintf(
        acDetail, sizeof(acDetail),
        "net crammed lines increased (+%zu: added %zu vs removed %zu); "
        "use one statement/field per line",
        uNet, uAddedCram, uRemovedCram);
    dc_fg_add_finding(pstFs, DC__FG_SEV_ERROR, "crammed-line", "crammed-multiline-statements",
                      pstFile->pcPath, u64FirstLine, acDetail);
  }
  return;
}
