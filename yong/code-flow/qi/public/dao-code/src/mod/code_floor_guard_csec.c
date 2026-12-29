/**
 ******************************************************************************
 * @file    code_floor_guard_csec.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 6 子模块：Cat 8 C/C++ 安全编码确定性词法扫描（DAO-145）。
 *          仅扫 diff 新增行（存量棘轮），0 源码回显，0 自然语言猜词：
 *          - Rule 8a (ERROR): gets( / strcpy( / sprintf( / strcat(
 *          - Rule 8b (WARN, --strict ERROR): .c 文件顶层 extern 函数声明
 ******************************************************************************
 */

#include "code_floor_guard_priv.h"

#include <ctype.h>  /* isalnum / isalpha / isspace / tolower */
#include <string.h> /* memcmp / memset / strcmp / strlen */

#define DC__FG_CSEC_STACK_CAP 4096u
#define DC__FG_CSEC_RAW_DELIM_MAX 16u

static bool_t dc__fg_csec_is_ident_start(dm_in char cCh)
{
  return ((0 != isalpha((unsigned char)cCh)) || ('_' == cCh)) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__fg_csec_is_ident(dm_in char cCh)
{
  return ((0 != isalnum((unsigned char)cCh)) || ('_' == cCh)) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__fg_csec_is_space(dm_in char cCh)
{
  return ((' ' == cCh) || ('\t' == cCh) || ('\r' == cCh) || ('\n' == cCh) || ('\f' == cCh) ||
          ('\v' == cCh))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dc__fg_csec_ends_with_ci(dm_in const char *pcStr, dm_in const char *pcSuf)
{
  size_t uStrLen = 0u;
  size_t uSufLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcStr) || (NULL == pcSuf))
  {
    return DM_FALSE;
  }
  uStrLen = strlen(pcStr);
  uSufLen = strlen(pcSuf);
  if (uStrLen < uSufLen)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uSufLen; uIdx++)
  {
    if (tolower((unsigned char)pcStr[uStrLen - uSufLen + uIdx]) !=
        tolower((unsigned char)pcSuf[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

bool_t dc_fg_csec_path_eligible(dm_in const char *pcPath, dm_out bool_t *pbIsCImplOut)
{
  static const char *const s_apcExts[] = {".c",   ".h",   ".cc",  ".cpp", ".cxx",
                                          ".hh",  ".hpp", ".hxx", ".m",   ".mm"};
  size_t uIdx = 0u;
  bool_t bIsC = DM_FALSE;

  if (NULL != pbIsCImplOut)
  {
    *pbIsCImplOut = DM_FALSE;
  }
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  bIsC = dc__fg_csec_ends_with_ci(pcPath, ".c");
  if (DM_TRUE == bIsC)
  {
    if (NULL != pbIsCImplOut)
    {
      *pbIsCImplOut = DM_TRUE;
    }
    return DM_TRUE;
  }
  for (uIdx = 1u; uIdx < (sizeof(s_apcExts) / sizeof(s_apcExts[0])); uIdx++)
  {
    if (DM_TRUE == dc__fg_csec_ends_with_ci(pcPath, s_apcExts[uIdx]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__fg_csec_is_orphan_block_cont(dm_in const char *pcLine, dm_in size_t uLen)
{
  size_t uStart = 0u;
  size_t uEnd = uLen;

  while ((uStart < uLen) && (DM_TRUE == dc__fg_csec_is_space(pcLine[uStart])))
  {
    uStart++;
  }
  if ((uStart >= uLen) || ('*' != pcLine[uStart]))
  {
    return DM_FALSE;
  }
  if ((uStart + 1u < uLen) && (' ' != pcLine[uStart + 1u]) && ('\t' != pcLine[uStart + 1u]) &&
      ('*' != pcLine[uStart + 1u]) && ('/' != pcLine[uStart + 1u]) &&
      ('\r' != pcLine[uStart + 1u]) && ('\n' != pcLine[uStart + 1u]))
  {
    return DM_FALSE;
  }
  while ((uEnd > uStart) && (DM_TRUE == dc__fg_csec_is_space(pcLine[uEnd - 1u])))
  {
    uEnd--;
  }
  if ((uEnd > uStart) && (';' == pcLine[uEnd - 1u]))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

static bool_t dc__fg_csec_try_cpp_raw(dm_in const char *pcLine, dm_in size_t uLen,
                                      dm_in size_t uPos, dm_out size_t *puAfterOut)
{
  size_t uDelimStart = 0u;
  size_t uDelimLen = 0u;
  size_t uCur = 0u;

  if ((uPos + 2u >= uLen) || ('R' != pcLine[uPos]) || ('"' != pcLine[uPos + 1u]))
  {
    return DM_FALSE;
  }
  if (uPos > 0u)
  {
    char cPrev = pcLine[uPos - 1u];
    if (DM_TRUE == dc__fg_csec_is_ident(cPrev))
    {
      bool_t bEncPref = DM_FALSE;
      if ((('L' == cPrev) || ('u' == cPrev) || ('U' == cPrev)) &&
          ((1u == uPos) || (DM_FALSE == dc__fg_csec_is_ident(pcLine[uPos - 2u]))))
      {
        bEncPref = DM_TRUE;
      }
      else if ((uPos >= 2u) && ('8' == cPrev) && ('u' == pcLine[uPos - 2u]) &&
               ((2u == uPos) || (DM_FALSE == dc__fg_csec_is_ident(pcLine[uPos - 3u]))))
      {
        bEncPref = DM_TRUE;
      }
      if (DM_FALSE == bEncPref)
      {
        return DM_FALSE;
      }
    }
  }
  uDelimStart = uPos + 2u;
  uCur = uDelimStart;
  while ((uCur < uLen) && ('(' != pcLine[uCur]))
  {
    char cCh = pcLine[uCur];
    if ((uCur - uDelimStart >= DC__FG_CSEC_RAW_DELIM_MAX) || (')' == cCh) || ('\\' == cCh) ||
        (DM_TRUE == dc__fg_csec_is_space(cCh)))
    {
      return DM_FALSE;
    }
    uCur++;
  }
  if ((uCur >= uLen) || ('(' != pcLine[uCur]))
  {
    return DM_FALSE;
  }
  uDelimLen = uCur - uDelimStart;
  uCur++;
  while (uCur < uLen)
  {
    if ((')' == pcLine[uCur]) && (uCur + 1u + uDelimLen < uLen) &&
        (0 == memcmp(pcLine + uCur + 1u, pcLine + uDelimStart, uDelimLen)) &&
        ('"' == pcLine[uCur + 1u + uDelimLen]))
    {
      *puAfterOut = uCur + 2u + uDelimLen;
      return DM_TRUE;
    }
    uCur++;
  }
  *puAfterOut = uLen;
  return DM_TRUE;
}

static void dc__fg_csec_strip_line(dm_in const char *pcLine, dm_in size_t uLen,
                                   dm_io bool_t *pbInBlock, dm_out char *pcOut,
                                   dm_out size_t *puOutLen)
{
  size_t uI = 0u;
  size_t uOut = 0u;

  *puOutLen = 0u;
  if ((DM_FALSE == *pbInBlock) && (DM_TRUE == dc__fg_csec_is_orphan_block_cont(pcLine, uLen)))
  {
    pcOut[0] = '\0';
    return;
  }
  while (uI < uLen)
  {
    if (DM_TRUE == *pbInBlock)
    {
      if ((uI + 1u < uLen) && ('*' == pcLine[uI]) && ('/' == pcLine[uI + 1u]))
      {
        *pbInBlock = DM_FALSE;
        pcOut[uOut++] = ' ';
        uI += 2u;
      }
      else
      {
        uI++;
      }
      continue;
    }
    if ((uI + 1u < uLen) && ('/' == pcLine[uI]) && ('/' == pcLine[uI + 1u]))
    {
      break;
    }
    if ((uI + 1u < uLen) && ('/' == pcLine[uI]) && ('*' == pcLine[uI + 1u]))
    {
      *pbInBlock = DM_TRUE;
      pcOut[uOut++] = ' ';
      uI += 2u;
      continue;
    }
    if ('R' == pcLine[uI])
    {
      size_t uAfterRaw = 0u;
      if (DM_TRUE == dc__fg_csec_try_cpp_raw(pcLine, uLen, uI, &uAfterRaw))
      {
        pcOut[uOut++] = '"';
        pcOut[uOut++] = '"';
        uI = uAfterRaw;
        continue;
      }
    }
    if ('"' == pcLine[uI])
    {
      pcOut[uOut++] = '"';
      pcOut[uOut++] = '"';
      uI++;
      while (uI < uLen)
      {
        if (('\\' == pcLine[uI]) && (uI + 1u < uLen))
        {
          uI += 2u;
          continue;
        }
        if ('"' == pcLine[uI])
        {
          uI++;
          break;
        }
        uI++;
      }
      continue;
    }
    if ('\'' == pcLine[uI])
    {
      pcOut[uOut++] = ' ';
      uI++;
      while (uI < uLen)
      {
        if (('\\' == pcLine[uI]) && (uI + 1u < uLen))
        {
          uI += 2u;
          continue;
        }
        if ('\'' == pcLine[uI])
        {
          uI++;
          break;
        }
        uI++;
      }
      continue;
    }
    pcOut[uOut++] = pcLine[uI++];
  }
  pcOut[uOut] = '\0';
  *puOutLen = uOut;
  return;
}

static bool_t dc__fg_csec_skip_preproc_line(dm_in const char *pcClean, dm_in size_t uLen,
                                            dm_out bool_t *pbIsPreprocOut)
{
  size_t uPos = 0u;
  size_t uWordStart = 0u;
  size_t uWordLen = 0u;

  *pbIsPreprocOut = DM_FALSE;
  while ((uPos < uLen) && (DM_TRUE == dc__fg_csec_is_space(pcClean[uPos])))
  {
    uPos++;
  }
  if ((uPos >= uLen) || ('#' != pcClean[uPos]))
  {
    return DM_FALSE;
  }
  *pbIsPreprocOut = DM_TRUE;
  uPos++;
  while ((uPos < uLen) && ((' ' == pcClean[uPos]) || ('\t' == pcClean[uPos])))
  {
    uPos++;
  }
  uWordStart = uPos;
  while ((uPos < uLen) && (DM_TRUE == dc__fg_csec_is_ident(pcClean[uPos])))
  {
    uPos++;
  }
  uWordLen = uPos - uWordStart;
  if (((7u == uWordLen) && (0 == memcmp(pcClean + uWordStart, "include", 7u))) ||
      ((5u == uWordLen) && (0 == memcmp(pcClean + uWordStart, "error", 5u))) ||
      ((7u == uWordLen) && (0 == memcmp(pcClean + uWordStart, "warning", 7u))) ||
      ((6u == uWordLen) && (0 == memcmp(pcClean + uWordStart, "pragma", 6u))))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dc__fg_csec_preceding_allows_call(dm_in const char *pcClean, dm_in size_t uTokStart)
{
  size_t uPrev = uTokStart;

  while ((uPrev > 0u) && ((' ' == pcClean[uPrev - 1u]) || ('\t' == pcClean[uPrev - 1u])))
  {
    uPrev--;
  }
  if (0u == uPrev)
  {
    return DM_TRUE;
  }
  if ('.' == pcClean[uPrev - 1u])
  {
    return DM_FALSE;
  }
  if ((uPrev >= 2u) && ('-' == pcClean[uPrev - 2u]) && ('>' == pcClean[uPrev - 1u]))
  {
    return DM_FALSE;
  }
  if ((uPrev >= 2u) && (':' == pcClean[uPrev - 2u]) && (':' == pcClean[uPrev - 1u]))
  {
    size_t uNsEnd = uPrev - 2u;
    size_t uNsStart = 0u;
    while ((uNsEnd > 0u) && ((' ' == pcClean[uNsEnd - 1u]) || ('\t' == pcClean[uNsEnd - 1u])))
    {
      uNsEnd--;
    }
    if ((0u == uNsEnd) || (DM_FALSE == dc__fg_csec_is_ident(pcClean[uNsEnd - 1u])))
    {
      return DM_TRUE;
    }
    uNsStart = uNsEnd;
    while ((uNsStart > 0u) && (DM_TRUE == dc__fg_csec_is_ident(pcClean[uNsStart - 1u])))
    {
      uNsStart--;
    }
    if ((3u == (uNsEnd - uNsStart)) && (0 == memcmp(pcClean + uNsStart, "std", 3u)))
    {
      return DM_TRUE;
    }
    return DM_FALSE;
  }
  return DM_TRUE;
}

static void dc__fg_csec_scan_rule8a(dm_in const char *pcClean, dm_in size_t uLen,
                                    dm_in const char *pcFile, dm_in uint64 u64Line,
                                    dm_io dc__fg_findings_st *pstFs)
{
  static const struct
  {
    const char *pcName;
    size_t uNameLen;
    const char *pcDetail;
  } s_astBanned[4] = {
      {"gets", 4u, "banned unsafe C API 'gets(' added (use bounded fgets)"},
      {"strcpy", 6u, "banned unsafe C API 'strcpy(' added (use bounded snprintf/memcpy)"},
      {"sprintf", 7u, "banned unsafe C API 'sprintf(' added (use bounded snprintf)"},
      {"strcat", 6u, "banned unsafe C API 'strcat(' added (use bounded snprintf/memcpy)"}};
  bool_t abSeen[4] = {DM_FALSE, DM_FALSE, DM_FALSE, DM_FALSE};
  size_t uPos = 0u;

  while (uPos < uLen)
  {
    size_t uTokStart = 0u;
    size_t uTokLen = 0u;
    size_t uAfter = 0u;
    size_t uK = 0u;

    if (DM_FALSE == dc__fg_csec_is_ident_start(pcClean[uPos]))
    {
      uPos++;
      continue;
    }
    uTokStart = uPos;
    while ((uPos < uLen) && (DM_TRUE == dc__fg_csec_is_ident(pcClean[uPos])))
    {
      uPos++;
    }
    uTokLen = uPos - uTokStart;
    for (uK = 0u; uK < 4u; uK++)
    {
      if ((DM_TRUE == abSeen[uK]) || (uTokLen != s_astBanned[uK].uNameLen) ||
          (0 != memcmp(pcClean + uTokStart, s_astBanned[uK].pcName, uTokLen)))
      {
        continue;
      }
      uAfter = uPos;
      while ((uAfter < uLen) && ((' ' == pcClean[uAfter]) || ('\t' == pcClean[uAfter])))
      {
        uAfter++;
      }
      if ((uAfter < uLen) && ('(' == pcClean[uAfter]) &&
          (DM_TRUE == dc__fg_csec_preceding_allows_call(pcClean, uTokStart)))
      {
        abSeen[uK] = DM_TRUE;
        dc_fg_add_finding(pstFs, DC__FG_SEV_ERROR, "c-security", "csec-unsafe-c-api", pcFile,
                          u64Line, s_astBanned[uK].pcDetail);
      }
      break;
    }
  }
  return;
}

static bool_t dc__fg_csec_is_c_extern_func(dm_in const char *pcClean, dm_in size_t uLen)
{
  size_t uPos = 0u;
  size_t uFirstWordStart = 0u;
  size_t uFirstWordLen = 0u;
  size_t uParenPos = uLen;
  bool_t bSawIdentBeforeParen = DM_FALSE;

  while ((uPos < uLen) && (DM_TRUE == dc__fg_csec_is_space(pcClean[uPos])))
  {
    uPos++;
  }
  if ((uPos + 6u >= uLen) || (0 != memcmp(pcClean + uPos, "extern", 6u)) ||
      (DM_FALSE == dc__fg_csec_is_space(pcClean[uPos + 6u])))
  {
    return DM_FALSE;
  }
  uPos += 6u;
  while ((uPos < uLen) && (DM_TRUE == dc__fg_csec_is_space(pcClean[uPos])))
  {
    uPos++;
  }
  if ((uPos >= uLen) || ('"' == pcClean[uPos]))
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dc__fg_csec_is_ident_start(pcClean[uPos]))
  {
    size_t uScan = uPos;
    uFirstWordStart = uPos;
    while ((uScan < uLen) && (DM_TRUE == dc__fg_csec_is_ident(pcClean[uScan])))
    {
      uScan++;
    }
    uFirstWordLen = uScan - uFirstWordStart;
    if (((6u == uFirstWordLen) && (0 == memcmp(pcClean + uFirstWordStart, "inline", 6u))) ||
        ((8u == uFirstWordLen) && (0 == memcmp(pcClean + uFirstWordStart, "__inline", 8u))) ||
        ((10u == uFirstWordLen) && (0 == memcmp(pcClean + uFirstWordStart, "__inline__", 10u))))
    {
      return DM_FALSE;
    }
  }
  while (uPos < uLen)
  {
    char cCh = pcClean[uPos];
    if (('=' == cCh) || ('{' == cCh))
    {
      return DM_FALSE;
    }
    if ('(' == cCh)
    {
      uParenPos = uPos;
      break;
    }
    if (DM_TRUE == dc__fg_csec_is_ident_start(cCh))
    {
      bSawIdentBeforeParen = DM_TRUE;
    }
    uPos++;
  }
  if ((uParenPos >= uLen) || (DM_FALSE == bSawIdentBeforeParen))
  {
    return DM_FALSE;
  }
  uPos = uParenPos + 1u;
  while ((uPos < uLen) && (DM_TRUE == dc__fg_csec_is_space(pcClean[uPos])))
  {
    uPos++;
  }
  if ((uPos < uLen) && ('*' == pcClean[uPos]))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

void dc_fg_check_cat8_csec(dm_in const dc__fg_file_st *pstFile, dm_io dc__fg_findings_st *pstFs)
{
  bool_t bIsCImpl = DM_FALSE;
  bool_t bInBlock = DM_FALSE;
  uint64 u64PrevLine = 0u;
  char acStack[DC__FG_CSEC_STACK_CAP];
  size_t uIdx = 0u;

  if ((NULL == pstFile) || (NULL == pstFs) || (DM_TRUE == pstFile->bDeleted) ||
      (DM_FALSE == dc_fg_csec_path_eligible(pstFile->pcPath, &bIsCImpl)))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstFile->stAdded.uLen; uIdx++)
  {
    const dc__fg_line_st *pstLine = &pstFile->stAdded.pstItems[uIdx];
    char *pcClean = acStack;
    size_t uCleanLen = 0u;
    bool_t bIsPreproc = DM_FALSE;
    bool_t bHeapClean = DM_FALSE;

    if ((uIdx > 0u) && (pstLine->u64Line != (u64PrevLine + 1u)))
    {
      bInBlock = DM_FALSE;
    }
    u64PrevLine = pstLine->u64Line;

    if ((NULL == pstLine->pcText) || (0u == pstLine->uLen))
    {
      continue;
    }
    if ((pstLine->uLen * 2u + 2u) > sizeof(acStack))
    {
      pcClean = (char *)dc_mem_alloc(pstLine->uLen * 2u + 2u, DC_MEM_TAG_GATE);
      if (NULL == pcClean)
      {
        continue;
      }
      bHeapClean = DM_TRUE;
    }

    dc__fg_csec_strip_line(pstLine->pcText, pstLine->uLen, &bInBlock, pcClean, &uCleanLen);
    if ((uCleanLen > 0u) &&
        (DM_FALSE == dc__fg_csec_skip_preproc_line(pcClean, uCleanLen, &bIsPreproc)))
    {
      dc__fg_csec_scan_rule8a(pcClean, uCleanLen, pstFile->pcPath, pstLine->u64Line, pstFs);
      if ((DM_TRUE == bIsCImpl) && (DM_FALSE == bIsPreproc) &&
          (DM_TRUE == dc__fg_csec_is_c_extern_func(pcClean, uCleanLen)))
      {
        dc_fg_add_finding(
            pstFs, DC__FG_SEV_WARN, "c-security", "csec-c-file-extern-func", pstFile->pcPath,
            pstLine->u64Line,
            "extern function declaration in .c file (move declaration to shared .h header)");
      }
    }

    if (DM_TRUE == bHeapClean)
    {
      dc_mem_free(pcClean);
    }
  }
  return;
}
