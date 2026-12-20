/**
 ******************************************************************************
 * @file    code_floor_guard_foster.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 6 子模块：Cat 7 伪拆分（foster-split）注释棘轮与机械切片文件名检测。
 ******************************************************************************
 */

#include "code_floor_guard_priv.h"

#include <ctype.h>  /* isalnum / isdigit / isspace / tolower */
#include <stdio.h>  /* snprintf */
#include <string.h> /* memcmp / strrchr / strlen */

#define DC__FG_IS_IDENT(c) ((0 != isalnum((unsigned char)(c))) || ('_' == (c)))
#define DC__FG_IS_SPACE(c) (0 != isspace((unsigned char)(c)))
#define DC__FG_TOLOWER(c) ((char)tolower((unsigned char)(c)))

#define DC__FG_L_HASH  0x01u
#define DC__FG_L_DASH  0x02u
#define DC__FG_L_HTML  0x04u
#define DC__FG_L_SLASH 0x08u
#define DC__FG_L_SQSTR 0x10u
#define DC__FG_L_RUST  0x20u
#define DC__FG_L_CLIKE 0x40u

typedef struct
{
  const char *pcExt;
  uint8 u8Flags;
} dc__fg_foster_lang_entry_st;

static const dc__fg_foster_lang_entry_st s_astFosterLangs[] = {
    {".c", DC__FG_L_SLASH | DC__FG_L_CLIKE},
    {".h", DC__FG_L_SLASH | DC__FG_L_CLIKE},
    {".cc", DC__FG_L_SLASH | DC__FG_L_CLIKE},
    {".cpp", DC__FG_L_SLASH | DC__FG_L_CLIKE},
    {".cxx", DC__FG_L_SLASH | DC__FG_L_CLIKE},
    {".hh", DC__FG_L_SLASH | DC__FG_L_CLIKE},
    {".hpp", DC__FG_L_SLASH | DC__FG_L_CLIKE},
    {".m", DC__FG_L_SLASH | DC__FG_L_CLIKE},
    {".mm", DC__FG_L_SLASH | DC__FG_L_CLIKE},
    {".js", DC__FG_L_SLASH | DC__FG_L_SQSTR},
    {".jsx", DC__FG_L_SLASH | DC__FG_L_SQSTR},
    {".ts", DC__FG_L_SLASH | DC__FG_L_SQSTR},
    {".tsx", DC__FG_L_SLASH | DC__FG_L_SQSTR},
    {".mjs", DC__FG_L_SLASH | DC__FG_L_SQSTR},
    {".cjs", DC__FG_L_SLASH | DC__FG_L_SQSTR},
    {".py", DC__FG_L_HASH | DC__FG_L_SQSTR},
    {".go", DC__FG_L_SLASH},
    {".rs", DC__FG_L_SLASH | DC__FG_L_RUST},
    {".java", DC__FG_L_SLASH},
    {".kt", DC__FG_L_SLASH},
    {".kts", DC__FG_L_SLASH},
    {".swift", DC__FG_L_SLASH},
    {".dart", DC__FG_L_SLASH | DC__FG_L_SQSTR},
    {".rb", DC__FG_L_HASH | DC__FG_L_SQSTR},
    {".php", DC__FG_L_HASH | DC__FG_L_SLASH | DC__FG_L_SQSTR},
    {".cs", DC__FG_L_SLASH},
    {".lua", DC__FG_L_DASH},
    {".zig", DC__FG_L_SLASH},
    {".svelte", DC__FG_L_HTML | DC__FG_L_SLASH},
    {".vue", DC__FG_L_HTML | DC__FG_L_SLASH},
};

/* ==========================================================================
 * 1. ASCII 安全匹配与路径资格判定（零堆分配、无 locale 依赖）
 * ========================================================================== */

static bool_t dc__fg_foster_eq_ci_n(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uN)
{
  size_t uI = 0u;
  for (uI = 0u; uI < uN; uI++)
  {
    if (DC__FG_TOLOWER(pcA[uI]) != DC__FG_TOLOWER(pcB[uI]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static uint8 dc__fg_foster_lang_flags(dm_in const char *pcPath)
{
  size_t uLen = 0u;
  size_t uI = 0u;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return 0u;
  }
  uLen = strlen(pcPath);
  for (uI = 0u; uI < (sizeof(s_astFosterLangs) / sizeof(s_astFosterLangs[0])); uI++)
  {
    size_t uELen = strlen(s_astFosterLangs[uI].pcExt);
    if ((uLen >= uELen) &&
        (DM_TRUE == dc__fg_foster_eq_ci_n(pcPath + (uLen - uELen), s_astFosterLangs[uI].pcExt, uELen)))
    {
      return s_astFosterLangs[uI].u8Flags;
    }
  }
  return 0u;
}

static bool_t dc__fg_foster_find_bytes(dm_in const char *pcHay, dm_in size_t uHayLen,
                                       dm_in size_t uFrom, dm_in const char *pcNeedle,
                                       dm_out size_t *puPosOut)
{
  size_t uNeedLen = strlen(pcNeedle);
  size_t uI = 0u;

  if ((0u == uNeedLen) || (uHayLen < uNeedLen) || (uFrom > (uHayLen - uNeedLen)))
  {
    return DM_FALSE;
  }
  for (uI = uFrom; uI <= (uHayLen - uNeedLen); uI++)
  {
    if (0 == memcmp(pcHay + uI, pcNeedle, uNeedLen))
    {
      if (NULL != puPosOut)
      {
        *puPosOut = uI;
      }
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__fg_foster_has_any_bytes(dm_in const char *pcHay, dm_in size_t uHayLen,
                                          dm_in const char *const *ppcList, dm_in size_t uCount)
{
  size_t uK = 0u;
  for (uK = 0u; uK < uCount; uK++)
  {
    if (DM_TRUE == dc__fg_foster_find_bytes(pcHay, uHayLen, 0u, ppcList[uK], NULL))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__fg_foster_has_word_ci(dm_in const char *pcHay, dm_in size_t uHayLen,
                                        dm_in const char *pcWord, dm_in bool_t bAllowPluralS)
{
  size_t uWLen = strlen(pcWord);
  size_t uI = 0u;

  if ((0u == uWLen) || (uHayLen < uWLen))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI <= (uHayLen - uWLen); uI++)
  {
    size_t uAfter = uI + uWLen;
    if (((uI > 0u) && DC__FG_IS_IDENT(pcHay[uI - 1u])) ||
        (DM_FALSE == dc__fg_foster_eq_ci_n(pcHay + uI, pcWord, uWLen)))
    {
      continue;
    }
    if ((uAfter == uHayLen) || (!DC__FG_IS_IDENT(pcHay[uAfter])))
    {
      return DM_TRUE;
    }
    if ((DM_TRUE == bAllowPluralS) && ('s' == DC__FG_TOLOWER(pcHay[uAfter])) &&
        (((uAfter + 1u) == uHayLen) || (!DC__FG_IS_IDENT(pcHay[uAfter + 1u]))))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static const char *dc__fg_foster_basename(dm_in const char *pcPath)
{
  const char *pcSlash = strrchr(pcPath, '/');
  const char *pcBack = strrchr(pcPath, '\\');
  const char *pcSep = (pcSlash > pcBack) ? pcSlash : pcBack;
  return (NULL != pcSep) ? (pcSep + 1) : pcPath;
}

bool_t dc_fg_foster_path_eligible(dm_in const char *pcPath)
{
  static const char *const s_apcDirs[] = {
      "generated", "gen",   "third_party", "vendor", "node_modules",
      "dist",      "build", "test",        "tests",  "__tests__"};
  static const char *const s_apcSkip[] = {
      "_gen.", ".pb.", ".g.dart", ".min.", "_test.", ".test.", ".spec.", "_spec."};
  const char *pcSeg = pcPath;
  const char *pcCur = pcPath;
  const char *pcBase = NULL;
  size_t uBaseLen = 0u;
  size_t uI = 0u;

  if (0u == dc__fg_foster_lang_flags(pcPath))
  {
    return DM_FALSE;
  }
  while ('\0' != *pcCur)
  {
    if (('/' == *pcCur) || ('\\' == *pcCur))
    {
      size_t uSegLen = (size_t)(pcCur - pcSeg);
      for (uI = 0u; uI < (sizeof(s_apcDirs) / sizeof(s_apcDirs[0])); uI++)
      {
        if ((uSegLen == strlen(s_apcDirs[uI])) &&
            (DM_TRUE == dc__fg_foster_eq_ci_n(pcSeg, s_apcDirs[uI], uSegLen)))
        {
          return DM_FALSE;
        }
      }
      pcSeg = pcCur + 1;
    }
    pcCur++;
  }
  pcBase = dc__fg_foster_basename(pcPath);
  uBaseLen = strlen(pcBase);
  if ((uBaseLen >= 5u) && (DM_TRUE == dc__fg_foster_eq_ci_n(pcBase, "test_", 5u)))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < (sizeof(s_apcSkip) / sizeof(s_apcSkip[0])); uI++)
  {
    size_t uSLen = strlen(s_apcSkip[uI]);
    size_t uP = 0u;
    for (uP = 0u; (uBaseLen >= uSLen) && (uP <= (uBaseLen - uSLen)); uP++)
    {
      if (DM_TRUE == dc__fg_foster_eq_ci_n(pcBase + uP, s_apcSkip[uI], uSLen))
      {
        return DM_FALSE;
      }
    }
  }
  return DM_TRUE;
}

/* ==========================================================================
 * 2. 安全字符字面量跳过与注释切片规则匹配（Rule A / B / C1 / C2）
 * ========================================================================== */

static size_t dc__fg_foster_try_char_lit(dm_in const char *pcLine, dm_in size_t uEnd,
                                         dm_in size_t uPos, dm_in uint8 u8Flags)
{
  size_t uLim = 0u;
  size_t uJ = 0u;

  if ((uPos > 0u) && DC__FG_IS_IDENT(pcLine[uPos - 1u]))
  {
    char cPrev = pcLine[uPos - 1u];
    bool_t bRustB = ((0u != (u8Flags & DC__FG_L_RUST)) && ('b' == cPrev) &&
                     ((1u == uPos) || (!DC__FG_IS_IDENT(pcLine[uPos - 2u]))));
    bool_t bC1 = ((0u != (u8Flags & DC__FG_L_CLIKE)) &&
                  (('L' == cPrev) || ('u' == cPrev) || ('U' == cPrev)) &&
                  ((1u == uPos) || (!DC__FG_IS_IDENT(pcLine[uPos - 2u]))));
    bool_t bCU8 = ((0u != (u8Flags & DC__FG_L_CLIKE)) && (uPos >= 2u) &&
                   ('u' == pcLine[uPos - 2u]) && ('8' == cPrev) &&
                   ((2u == uPos) || (!DC__FG_IS_IDENT(pcLine[uPos - 3u]))));
    if ((DM_FALSE == bRustB) && (DM_FALSE == bC1) && (DM_FALSE == bCU8))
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

static bool_t dc__fg_foster_has_line_count_token(dm_in const char *pcBuf, dm_in size_t uLen)
{
  size_t uI = 0u;

  while (uI < uLen)
  {
    size_t uDigStart = uI;
    size_t uP = 0u;

    if (0 == isdigit((unsigned char)pcBuf[uI]))
    {
      uI++;
      continue;
    }
    while ((uI < uLen) && (0 != isdigit((unsigned char)pcBuf[uI])))
    {
      uI++;
    }
    if (((uI - uDigStart) < 3u) || ((uDigStart > 0u) && DC__FG_IS_IDENT(pcBuf[uDigStart - 1u])))
    {
      continue;
    }
    uP = uI;
    while ((uP < uLen) && ((' ' == pcBuf[uP]) || ('\t' == pcBuf[uP])))
    {
      uP++;
    }
    if ((uP < uLen) && (('L' == pcBuf[uP]) || ('l' == pcBuf[uP])) &&
        (((uP + 1u) == uLen) || (!DC__FG_IS_IDENT(pcBuf[uP + 1u]))))
    {
      return DM_TRUE;
    }
    if (((uP + 5u) <= uLen) && (DM_TRUE == dc__fg_foster_eq_ci_n(pcBuf + uP, "lines", 5u)) &&
        (((uP + 5u) == uLen) || (!DC__FG_IS_IDENT(pcBuf[uP + 5u]))))
    {
      return DM_TRUE;
    }
    if (((uP + 3u) <= uLen) && (0 == memcmp(pcBuf + uP, "\xe8\xa1\x8c", 3u)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__fg_foster_match_slice(dm_in const char *pcTxt, dm_in size_t uLen)
{
  /* Rule A: direct CJK control-term tokens (UTF-8 hex escapes) */
  static const char *const s_apcADir[] = {
      "\xe6\x8e\xa7\xe8\xa1\x8c",         "\xe5\x87\x91\xe8\xa1\x8c\xe6\x95\xb0",
      "\xe8\xba\xb2\xe8\xa1\x8c\xe6\x95\xb0", "\xe5\x8e\x8b\xe8\xa1\x8c\xe6\x95\xb0",
      "\xe5\x8d\xa1\xe8\xa1\x8c\xe6\x95\xb0", "\xe9\x81\xbf\xe8\xa1\x8c\xe6\x95\xb0",
      "\xe9\x98\xb2\xe8\xb6\x85\xe8\xa1\x8c"};
  static const char *const s_apcALead[] = {"\xe9\x81\xbf\xe7\xba\xbf", "\xe5\xaf\x84\xe5\x85\xbb"};
  static const char *const s_apcACtx[] = {
      "\xe6\x8b\x86",         "\xe8\xbf\x81",         "\xe7\xa7\xbb",         "\xe8\xa1\x8c",
      "\xe7\xba\xa2\xe7\xba\xbf", "\xe4\xb8\x8a\xe9\x99\x90", "\xe7\xa1\xac\xe5\xb8\xbd"};
  /* Rule B: CJK split/dodge intent tokens paired with numeric token */
  static const char *const s_apcBInt[] = {
      "\xe6\x8b\x86",         "\xe8\xbf\x81",         "\xe7\xa7\xbb",
      "\xe5\xa1\x9e",         "\xe4\xb8\x8d\xe8\xb6\x85\xe8\xbf\x87",
      "\xe7\xba\xa2\xe7\xba\xbf", "\xe7\xa1\xac\xe5\xb8\xbd",
      "\xe4\xb8\x8a\xe9\x99\x90", "\xe8\xa7\x84\xe9\x81\xbf", "\xe8\xba\xb2"};
  /* Rule C1/C2: explicit English cap phrases and bound phrases */
  static const char *const s_apcC1Phr[] = {
      "line limit",      "line cap",  "line-limit", "line-cap",
      "file line limit", "max lines", "max_lines"};
  static const char *const s_apcC1Verb[] = {
      "split", "move",  "moved",   "extract", "extracted",
      "avoid", "dodge", "satisfy", "comply",  "workaround"};
  static const char *const s_apcC2Phr[] = {"stay under", "keep under"};
  bool_t bHasTok = DM_FALSE;
  size_t uK = 0u;

  if ((NULL == pcTxt) || (0u == uLen))
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dc__fg_foster_has_any_bytes(pcTxt, uLen, s_apcADir,
                                             sizeof(s_apcADir) / sizeof(s_apcADir[0])))
  {
    return DM_TRUE;
  }
  if ((DM_TRUE == dc__fg_foster_has_any_bytes(pcTxt, uLen, s_apcALead,
                                              sizeof(s_apcALead) / sizeof(s_apcALead[0]))) &&
      (DM_TRUE == dc__fg_foster_has_any_bytes(pcTxt, uLen, s_apcACtx,
                                              sizeof(s_apcACtx) / sizeof(s_apcACtx[0]))))
  {
    return DM_TRUE;
  }
  bHasTok = dc__fg_foster_has_line_count_token(pcTxt, uLen);
  if ((DM_TRUE == bHasTok) &&
      (DM_TRUE == dc__fg_foster_has_any_bytes(pcTxt, uLen, s_apcBInt,
                                              sizeof(s_apcBInt) / sizeof(s_apcBInt[0]))))
  {
    return DM_TRUE;
  }
  for (uK = 0u; uK < (sizeof(s_apcC1Phr) / sizeof(s_apcC1Phr[0])); uK++)
  {
    if (DM_TRUE == dc__fg_foster_has_word_ci(pcTxt, uLen, s_apcC1Phr[uK], DM_TRUE))
    {
      size_t uV = 0u;
      if (DM_TRUE == bHasTok)
      {
        return DM_TRUE;
      }
      for (uV = 0u; uV < (sizeof(s_apcC1Verb) / sizeof(s_apcC1Verb[0])); uV++)
      {
        if (DM_TRUE == dc__fg_foster_has_word_ci(pcTxt, uLen, s_apcC1Verb[uV], DM_FALSE))
        {
          return DM_TRUE;
        }
      }
      break;
    }
  }
  for (uK = 0u; (DM_TRUE == bHasTok) && (uK < (sizeof(s_apcC2Phr) / sizeof(s_apcC2Phr[0]))); uK++)
  {
    if (DM_TRUE == dc__fg_foster_has_word_ci(pcTxt, uLen, s_apcC2Phr[uK], DM_FALSE))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__fg_foster_scan_delim(dm_in const char *pcLine, dm_in size_t uLen,
                                       dm_in const char *pcClose, dm_io size_t *puPos)
{
  size_t uOff = *puPos;
  size_t uClose = 0u;

  if (DM_TRUE == dc__fg_foster_find_bytes(pcLine, uLen, uOff, pcClose, &uClose))
  {
    *puPos = uClose + strlen(pcClose);
    return dc__fg_foster_match_slice(pcLine + uOff, uClose - uOff);
  }
  *puPos = uLen;
  return dc__fg_foster_match_slice(pcLine + uOff, uLen - uOff);
}

bool_t dc_fg_is_foster_comment_line(dm_in const char *pcLine, dm_in size_t uLen,
                                    dm_in const char *pcPath)
{
  uint8 u8F = dc__fg_foster_lang_flags(pcPath);
  size_t uI = 0u;
  bool_t bInStr = DM_FALSE;
  char cQuote = '\0';

  if ((NULL == pcLine) || (0u == uLen))
  {
    return DM_FALSE;
  }
  if (0u == u8F)
  {
    u8F = DC__FG_L_SLASH | DC__FG_L_CLIKE;
  }
  while ((uI < uLen) && DC__FG_IS_SPACE(pcLine[uI]))
  {
    uI++;
  }
  if ((uI < uLen) && (0u != (u8F & DC__FG_L_SLASH)) && ('*' == pcLine[uI]) &&
      ((uI + 1u) < uLen) && ((' ' == pcLine[uI + 1u]) || ('\t' == pcLine[uI + 1u])))
  {
    uI += 2u;
    if (DM_TRUE == dc__fg_foster_scan_delim(pcLine, uLen, "*/", &uI))
    {
      return DM_TRUE;
    }
  }
  while (uI < uLen)
  {
    char cCh = pcLine[uI];
    if (DM_TRUE == bInStr)
    {
      if (('\\' == cCh) && ((uI + 1u) < uLen))
      {
        uI += 2u;
        continue;
      }
      if (cQuote == cCh)
      {
        bInStr = DM_FALSE;
      }
      uI++;
      continue;
    }
    if (('"' == cCh) || (('\'' == cCh) && (0u != (u8F & DC__FG_L_SQSTR))))
    {
      bInStr = DM_TRUE;
      cQuote = cCh;
      uI++;
    }
    else if ('\'' == cCh)
    {
      size_t uAfter = dc__fg_foster_try_char_lit(pcLine, uLen, uI, u8F);
      uI = (uAfter > uI) ? uAfter : (uI + 1u);
    }
    else if ((0u != (u8F & DC__FG_L_SLASH)) && ('/' == cCh) && ((uI + 1u) < uLen) &&
             ('/' == pcLine[uI + 1u]))
    {
      return dc__fg_foster_match_slice(pcLine + uI + 2u, uLen - (uI + 2u));
    }
    else if ((0u != (u8F & DC__FG_L_SLASH)) && ('/' == cCh) && ((uI + 1u) < uLen) &&
             ('*' == pcLine[uI + 1u]))
    {
      uI += 2u;
      if (DM_TRUE == dc__fg_foster_scan_delim(pcLine, uLen, "*/", &uI))
      {
        return DM_TRUE;
      }
    }
    else if ((0u != (u8F & DC__FG_L_HASH)) && ('#' == cCh))
    {
      return dc__fg_foster_match_slice(pcLine + uI + 1u, uLen - (uI + 1u));
    }
    else if ((0u != (u8F & DC__FG_L_DASH)) && ('-' == cCh) && ((uI + 1u) < uLen) &&
             ('-' == pcLine[uI + 1u]))
    {
      return dc__fg_foster_match_slice(pcLine + uI + 2u, uLen - (uI + 2u));
    }
    else if ((0u != (u8F & DC__FG_L_HTML)) && ('<' == cCh) && ((uI + 3u) < uLen) &&
             (0 == memcmp(pcLine + uI, "<!--", 4u)))
    {
      uI += 4u;
      if (DM_TRUE == dc__fg_foster_scan_delim(pcLine, uLen, "-->", &uI))
      {
        return DM_TRUE;
      }
    }
    else
    {
      uI++;
    }
  }
  return DM_FALSE;
}

/* ==========================================================================
 * 3. 机械切片文件名判定与 Cat 7 入口
 * ========================================================================== */

bool_t dc_fg_is_mechanical_part_filename(dm_in const char *pcPath)
{
  static const char *const s_apcKws[] = {"part", "p", "helpers", "ops"};
  const char *pcBase = NULL;
  const char *pcDot = NULL;
  size_t uStem = 0u;
  size_t uDig = 0u;
  size_t uDLen = 0u;
  unsigned int uVal = 0u;
  size_t uK = 0u;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  pcBase = dc__fg_foster_basename(pcPath);
  pcDot = strrchr(pcBase, '.');
  uStem = ((NULL != pcDot) && (pcDot > pcBase)) ? (size_t)(pcDot - pcBase) : strlen(pcBase);
  uDig = uStem;
  while ((uDig > 0u) && (0 != isdigit((unsigned char)pcBase[uDig - 1u])))
  {
    uDig--;
  }
  uDLen = uStem - uDig;
  if ((0u == uDLen) || (uDLen > 2u))
  {
    return DM_FALSE;
  }
  for (uK = uDig; uK < uStem; uK++)
  {
    uVal = (uVal * 10u) + (unsigned int)(pcBase[uK] - '0');
  }
  if (uVal < 2u)
  {
    return DM_FALSE;
  }
  for (uK = 0u; uK < (sizeof(s_apcKws) / sizeof(s_apcKws[0])); uK++)
  {
    size_t uKwLen = strlen(s_apcKws[uK]);
    if (((2u == uDLen) && (0u != uK)) || (uDig < (uKwLen + 2u)))
    {
      continue;
    }
    if ((('_' == pcBase[uDig - uKwLen - 1u]) || ('-' == pcBase[uDig - uKwLen - 1u])) &&
        (DM_TRUE == dc__fg_foster_eq_ci_n(pcBase + (uDig - uKwLen), s_apcKws[uK], uKwLen)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

void dc_fg_check_cat7_foster(dm_in const dc__fg_file_st *pstFile,
                             dm_io dc__fg_findings_st *pstFs)
{
  size_t uI = 0u;
  size_t uAdded = 0u;
  size_t uRemoved = 0u;
  uint64 u64Fallback = 0u;
  uint64 u64FirstNew = 0u;
  bool_t bHasNew = DM_FALSE;

  if ((NULL == pstFile) || (NULL == pstFs) || (DM_TRUE == pstFile->bDeleted) ||
      (DM_FALSE == dc_fg_foster_path_eligible(pstFile->pcPath)))
  {
    return;
  }
  for (uI = 0u; uI < pstFile->stAdded.uLen; uI++)
  {
    const dc__fg_line_st *pstL = &pstFile->stAdded.pstItems[uI];
    if (DM_TRUE == dc_fg_is_foster_comment_line(pstL->pcText, pstL->uLen, pstFile->pcPath))
    {
      size_t uR = 0u;
      bool_t bInRem = DM_FALSE;
      u64Fallback = (0u == uAdded) ? pstL->u64Line : u64Fallback;
      for (uR = 0u; (DM_FALSE == bHasNew) && (uR < pstFile->stRemoved.uLen); uR++)
      {
        bInRem = (pstFile->stRemoved.pstItems[uR].u64Line == pstL->u64Line) ? DM_TRUE : bInRem;
      }
      if ((DM_FALSE == bHasNew) && (DM_FALSE == bInRem))
      {
        u64FirstNew = pstL->u64Line;
        bHasNew = DM_TRUE;
      }
      uAdded++;
    }
  }
  for (uI = 0u; uI < pstFile->stRemoved.uLen; uI++)
  {
    const dc__fg_line_st *pstL = &pstFile->stRemoved.pstItems[uI];
    uRemoved +=
        (DM_TRUE == dc_fg_is_foster_comment_line(pstL->pcText, pstL->uLen, pstFile->pcPath)) ? 1u
                                                                                             : 0u;
  }
  if (uAdded > uRemoved)
  {
    char acDetail[256];
    uint64 u64HitLine = (DM_TRUE == bHasNew) ? u64FirstNew : u64Fallback;
    (void)snprintf(acDetail, sizeof(acDetail),
                   "net foster-split line-cap comments increased (+%zu: added %zu vs removed %zu); "
                   "split by domain/complexity or use audited arch_line_whitelist.json",
                   uAdded - uRemoved, uAdded, uRemoved);
    dc_fg_add_finding(pstFs, DC__FG_SEV_ERROR, "foster-split", "foster-line-cap-comment",
                      pstFile->pcPath, u64HitLine, acDetail);
  }
  if ((DM_TRUE == pstFile->bCreated) &&
      (DM_TRUE == dc_fg_is_mechanical_part_filename(pstFile->pcPath)))
  {
    dc_fg_add_finding(pstFs, DC__FG_SEV_WARN, "foster-split", "mechanical-part-filename",
                      pstFile->pcPath, 1u,
                      "new file uses mechanical part-split suffix; split by cohesive domain "
                      "instead of line count");
  }
  return;
}
