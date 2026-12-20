/**
 ******************************************************************************
 * @file    dao_scan.c
 * @author  dao
 * @version 0.2.0
 * @brief   确定性隐私、硬编码路径、私网 IP、密钥头与流级 private_terms.toml 扫描器。
 *
 * 零正则依赖、零内嵌私密字面量，确保本文件自身通过 oss_gate 与 dao oss-check 0 发现。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <ctype.h>  /* isalnum / isdigit / tolower / toupper */
#include <string.h> /* memchr / memcmp / strlen / strstr */

/* ==========================================================================
 * 路径、IP 与边界判定辅助
 * ========================================================================== */

static bool_t dao__is_path_delim(dm_in char cCh)
{
  return ((' ' == cCh) || ('\t' == cCh) || ('`' == cCh) || ('\'' == cCh) || ('"' == cCh) ||
          ('(' == cCh) || ('=' == cCh) || (':' == cCh))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_path_stop(dm_in unsigned char u8Ch)
{
  return ((0u == u8Ch) || (u8Ch <= 0x20u) || ('`' == u8Ch) || ('\'' == u8Ch) || ('"' == u8Ch) ||
          (')' == u8Ch) || ('<' == u8Ch) || ('>' == u8Ch) || ('|' == u8Ch))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_word_ch(dm_in unsigned char u8Ch)
{
  return ((0 != isalnum((int)u8Ch)) || ('_' == u8Ch)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__has_path_boundary(dm_in const char *pcLine, dm_in size_t uIdx)
{
  if (0u == uIdx)
  {
    return DM_TRUE;
  }
  if (DM_TRUE == dao__is_path_delim(pcLine[uIdx - 1u]))
  {
    return DM_TRUE;
  }
  return ((uIdx >= 3u) && (0 == memcmp(pcLine + uIdx - 3u, "\xef\xbc\x88", 3u))) ? DM_TRUE
                                                                                 : DM_FALSE;
}

static void dao__set_snip(dm_out dao_sb_st *pstSnip, dm_in const char *pcStr, dm_in size_t uLen)
{
  if (NULL != pstSnip)
  {
    size_t uKeep = (uLen > 120u) ? 120u : uLen;
    dao_sb_clear(pstSnip);
    (void)dao_sb_append_n(pstSnip, pcStr, uKeep);
  }
  return;
}

static bool_t dao__is_regex_escape_at(dm_in const char *pcLine, dm_in size_t uPos)
{
  char cNc = pcLine[uPos];
  char cNext = pcLine[uPos + 1u];

  if (('s' != cNc) && ('d' != cNc) && ('w' != cNc) && ('S' != cNc) && ('D' != cNc) &&
      ('W' != cNc) && ('n' != cNc) && ('r' != cNc) && ('t' != cNc))
  {
    return DM_FALSE;
  }
  return (('+' == cNext) || ('*' == cNext) || ('?' == cNext) || ('(' == cNext) || ('[' == cNext))
             ? DM_TRUE
             : DM_FALSE;
}

static size_t dao__scan_path_end(dm_in const char *pcLine, dm_in size_t uLen, dm_in size_t uPos)
{
  size_t uEnd = uPos;

  while ((uEnd < uLen) && (DM_FALSE == dao__is_path_stop((unsigned char)pcLine[uEnd])))
  {
    if ((uEnd + 3u <= uLen) && (0 == memcmp(pcLine + uEnd, "\xef\xbc\x89", 3u)))
    {
      break;
    }
    uEnd++;
  }
  return uEnd;
}

static bool_t dao__match_win_drive_at(dm_in const char *pcLine, dm_in size_t uLen, dm_in size_t uCi,
                                      dm_out dao_sb_st *pstSnip)
{
  size_t uStart = 0u;
  char cDrv = '\0';
  size_t uPos = 0u;
  size_t uEnd = 0u;

  if ((uCi < 1u) || (uCi + 2u >= uLen))
  {
    return DM_FALSE;
  }
  uStart = uCi - 1u;
  cDrv = (char)tolower((unsigned char)pcLine[uStart]);
  if ((cDrv < 'c') || (cDrv > 'z') || (DM_FALSE == dao__has_path_boundary(pcLine, uStart)))
  {
    return DM_FALSE;
  }
  uPos = uCi + 1u;
  if (('\\' == pcLine[uPos]) && ('\\' == pcLine[uPos + 1u]))
  {
    uPos += 2u;
  }
  else if (('\\' == pcLine[uPos]) || ('/' == pcLine[uPos]))
  {
    uPos += 1u;
  }
  else
  {
    return DM_FALSE;
  }
  if ((uPos >= uLen) || (DM_TRUE == dao__is_path_stop((unsigned char)pcLine[uPos])) ||
      (DM_TRUE == dao__is_regex_escape_at(pcLine, uPos)))
  {
    return DM_FALSE;
  }
  uEnd = dao__scan_path_end(pcLine, uLen, uPos);
  dao__set_snip(pstSnip, pcLine + uStart, uEnd - uStart);
  return DM_TRUE;
}

static bool_t dao__detect_win_drive(dm_in const char *pcLine, dm_in size_t uLen,
                                    dm_out dao_sb_st *pstSnip)
{
  const char *pcColon = (const char *)memchr(pcLine, ':', uLen);

  while (NULL != pcColon)
  {
    size_t uCi = (size_t)(pcColon - pcLine);
    if (DM_TRUE == dao__match_win_drive_at(pcLine, uLen, uCi, pstSnip))
    {
      return DM_TRUE;
    }
    pcColon = (const char *)memchr(pcColon + 1u, ':', uLen - uCi - 1u);
  }
  return DM_FALSE;
}

static bool_t dao__detect_prefix_path(dm_in const char *pcLine, dm_in size_t uLen,
                                      dm_in const char *pcPrefix, dm_out dao_sb_st *pstSnip)
{
  size_t uPlen = strlen(pcPrefix);
  const char *pcHit = strstr(pcLine, pcPrefix);

  while (NULL != pcHit)
  {
    size_t uIdx = (size_t)(pcHit - pcLine);
    if ((uIdx + uPlen < uLen) && (DM_TRUE == dao__has_path_boundary(pcLine, uIdx)) &&
        (DM_FALSE == dao__is_path_stop((unsigned char)pcLine[uIdx + uPlen])))
    {
      size_t uEnd = dao__scan_path_end(pcLine, uLen, uIdx + uPlen);
      dao__set_snip(pstSnip, pcLine + uIdx, uEnd - uIdx);
      return DM_TRUE;
    }
    pcHit = strstr(pcHit + 1u, pcPrefix);
  }
  return DM_FALSE;
}

static bool_t dao__match_unc_at(dm_in const char *pcLine, dm_in size_t uLen, dm_in size_t uIdx,
                                dm_out dao_sb_st *pstSnip)
{
  size_t uPos = uIdx + 2u;
  size_t uHostStart = uPos;
  size_t uEnd = 0u;

  if ((uIdx + 4u >= uLen) || (DM_FALSE == dao__has_path_boundary(pcLine, uIdx)))
  {
    return DM_FALSE;
  }
  while ((uPos < uLen) && ((0 != isalnum((unsigned char)pcLine[uPos])) || ('_' == pcLine[uPos]) ||
                           ('.' == pcLine[uPos]) || ('-' == pcLine[uPos])))
  {
    uPos++;
  }
  if ((uPos <= uHostStart) || (uPos + 1u >= uLen) || ('\\' != pcLine[uPos]) ||
      ('\\' == pcLine[uPos + 1u]))
  {
    return DM_FALSE;
  }
  uPos++;
  if (DM_TRUE == dao__is_path_stop((unsigned char)pcLine[uPos]))
  {
    return DM_FALSE;
  }
  uEnd = dao__scan_path_end(pcLine, uLen, uPos);
  dao__set_snip(pstSnip, pcLine + uIdx, uEnd - uIdx);
  return DM_TRUE;
}

static bool_t dao__detect_unc_path(dm_in const char *pcLine, dm_in size_t uLen,
                                   dm_out dao_sb_st *pstSnip)
{
  const char *pcHit = strstr(pcLine, "\\\\");

  while (NULL != pcHit)
  {
    if (DM_TRUE == dao__match_unc_at(pcLine, uLen, (size_t)(pcHit - pcLine), pstSnip))
    {
      return DM_TRUE;
    }
    pcHit = strstr(pcHit + 2u, "\\\\");
  }
  return DM_FALSE;
}

static bool_t dao__parse_octet(dm_in const char *pcStr, dm_out size_t *puAdv, dm_out int *piVal)
{
  int iVal = 0;
  size_t uCnt = 0u;

  if (0 == isdigit((unsigned char)pcStr[0]))
  {
    return DM_FALSE;
  }
  while ((uCnt < 3u) && (0 != isdigit((unsigned char)pcStr[uCnt])))
  {
    iVal = (iVal * 10) + (pcStr[uCnt] - '0');
    uCnt++;
  }
  if (iVal > 255)
  {
    return DM_FALSE;
  }
  *puAdv = uCnt;
  *piVal = iVal;
  return DM_TRUE;
}

static bool_t dao__detect_private_ip(dm_in const char *pcLine, dm_in size_t uLen,
                                     dm_out dao_sb_st *pstSnip)
{
  size_t uIdx = 0u;

  if (NULL == memchr(pcLine, '.', uLen))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    int aiOct[4] = {0, 0, 0, 0};
    size_t uPos = uIdx;
    int iK = 0;
    bool_t bOk = DM_TRUE;

    if ('1' != pcLine[uIdx])
    {
      continue;
    }
    if ((uIdx > 0u) &&
        ((0 != isdigit((unsigned char)pcLine[uIdx - 1u])) || ('.' == pcLine[uIdx - 1u])))
    {
      continue;
    }
    for (iK = 0; iK < 4; iK++)
    {
      size_t uAdv = 0u;
      if (DM_FALSE == dao__parse_octet(pcLine + uPos, &uAdv, &aiOct[iK]))
      {
        bOk = DM_FALSE;
        break;
      }
      uPos += uAdv;
      if (iK < 3)
      {
        if ('.' != pcLine[uPos])
        {
          bOk = DM_FALSE;
          break;
        }
        uPos++;
      }
    }
    if ((DM_FALSE == bOk) || (0 != isdigit((unsigned char)pcLine[uPos])) || ('.' == pcLine[uPos]))
    {
      continue;
    }
    if (((192 == aiOct[0]) && (168 == aiOct[1])) || (10 == aiOct[0]) ||
        ((172 == aiOct[0]) && (aiOct[1] >= 16) && (aiOct[1] <= 31)) ||
        ((100 == aiOct[0]) && (aiOct[1] >= 64) && (aiOct[1] <= 127)))
    {
      dao__set_snip(pstSnip, pcLine + uIdx, uPos - uIdx);
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

/* ==========================================================================
 * 对外扫描入口
 * ========================================================================== */

bool_t dao_scan_card_hard_path(dm_in const char *pcLine, dm_out dao_sb_st *pstSnip)
{
  size_t uLen = strlen(pcLine);

  if (uLen < 4u)
  {
    return DM_FALSE;
  }
  if ((NULL != memchr(pcLine, ':', uLen)) &&
      (DM_TRUE == dao__detect_win_drive(pcLine, uLen, pstSnip)))
  {
    return DM_TRUE;
  }
  if (NULL != memchr(pcLine, '/', uLen))
  {
    if ((DM_TRUE == dao__detect_prefix_path(pcLine, uLen,
                                            "/"
                                            "Users"
                                            "/",
                                            pstSnip)) ||
        (DM_TRUE == dao__detect_prefix_path(pcLine, uLen,
                                            "/"
                                            "home"
                                            "/",
                                            pstSnip)) ||
        (DM_TRUE == dao__detect_prefix_path(pcLine, uLen,
                                            "/"
                                            "Volumes"
                                            "/",
                                            pstSnip)))
    {
      return DM_TRUE;
    }
  }
  if ((NULL != memchr(pcLine, '\\', uLen)) &&
      (DM_TRUE == dao__detect_unc_path(pcLine, uLen, pstSnip)))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

const char *dao_scan_hard_path_rule(dm_in const char *pcLine, dm_out dao_sb_st *pstSnip)
{
  size_t uLen = strlen(pcLine);

  if (uLen < 4u)
  {
    return NULL;
  }
  if ((NULL != memchr(pcLine, ':', uLen)) &&
      (DM_TRUE == dao__detect_win_drive(pcLine, uLen, pstSnip)))
  {
    return "windows-drive-path";
  }
  if (NULL != memchr(pcLine, '/', uLen))
  {
    if ((DM_TRUE == dao__detect_prefix_path(pcLine, uLen,
                                            "/"
                                            "Users"
                                            "/",
                                            pstSnip)) ||
        (DM_TRUE == dao__detect_prefix_path(pcLine, uLen,
                                            "/"
                                            "home"
                                            "/",
                                            pstSnip)))
    {
      return "unix-user-home-path";
    }
    if (DM_TRUE == dao__detect_prefix_path(pcLine, uLen,
                                           "/"
                                           "Volumes"
                                           "/",
                                           pstSnip))
    {
      return "macos-volume-path";
    }
  }
  if ((NULL != memchr(pcLine, '\\', uLen)) &&
      (DM_TRUE == dao__detect_unc_path(pcLine, uLen, pstSnip)))
  {
    return "unc-network-path";
  }
  if (DM_TRUE == dao__detect_private_ip(pcLine, uLen, pstSnip))
  {
    return "lan-or-tailscale-ip";
  }
  return NULL;
}

static bool_t dao__has_placeholder_word(dm_in const char *pcStr, dm_in size_t uLen)
{
  static const char *const s_apcPh[] = {"example", "placeholder", "your_",
                                        "xxxx",    "changeme",    "dummy"};
  size_t uK = 0u;

  for (uK = 0u; uK < (sizeof(s_apcPh) / sizeof(s_apcPh[0])); uK++)
  {
    size_t uPl = strlen(s_apcPh[uK]);
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx + uPl <= uLen; uIdx++)
    {
      if (0 == dao_strncasecmp(pcStr + uIdx, s_apcPh[uK], uPl))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

static const char *dao__scan_inline_cred(dm_in const char *pcLine, dm_in size_t uLen,
                                         dm_out dao_sb_st *pstSnip)
{
  static const char *const s_apcKws[] = {"api_key",      "api-key",    "apikey",     "access_token",
                                         "access-token", "auth_token", "auth-token", "token",
                                         "password",     "passwd",     "secret"};
  size_t uK = 0u;

  if (((NULL == memchr(pcLine, '=', uLen)) && (NULL == memchr(pcLine, ':', uLen))) ||
      ((NULL == memchr(pcLine, '"', uLen)) && (NULL == memchr(pcLine, '\'', uLen))))
  {
    return NULL;
  }
  for (uK = 0u; uK < (sizeof(s_apcKws) / sizeof(s_apcKws[0])); uK++)
  {
    size_t uKl = strlen(s_apcKws[uK]);
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx + uKl + 18u < uLen; uIdx++)
    {
      size_t uPos = uIdx + uKl;
      char cQuote = '\0';
      size_t uVs = 0u;

      if ((0 != dao_strncasecmp(pcLine + uIdx, s_apcKws[uK], uKl)) ||
          ((uIdx > 0u) && (DM_TRUE == dao__is_word_ch((unsigned char)pcLine[uIdx - 1u]))) ||
          (DM_TRUE == dao__is_word_ch((unsigned char)pcLine[uPos])))
      {
        continue;
      }
      while ((uPos < uLen) && ((' ' == pcLine[uPos]) || ('\t' == pcLine[uPos])))
      {
        uPos++;
      }
      if ((uPos >= uLen) || ((':' != pcLine[uPos]) && ('=' != pcLine[uPos])))
      {
        continue;
      }
      uPos++;
      while ((uPos < uLen) && ((' ' == pcLine[uPos]) || ('\t' == pcLine[uPos])))
      {
        uPos++;
      }
      if ((uPos >= uLen) || (('\'' != pcLine[uPos]) && ('"' != pcLine[uPos])))
      {
        continue;
      }
      cQuote = pcLine[uPos++];
      uVs = uPos;
      while ((uPos < uLen) &&
             ((0 != isalnum((unsigned char)pcLine[uPos])) || ('_' == pcLine[uPos]) ||
              ('-' == pcLine[uPos]) || ('/' == pcLine[uPos]) || ('+' == pcLine[uPos]) ||
              ('=' == pcLine[uPos]) || ('.' == pcLine[uPos])))
      {
        uPos++;
      }
      if ((uPos - uVs >= 16u) && (uPos < uLen) && (cQuote == pcLine[uPos]))
      {
        size_t uTotal = (uPos + 1u) - uIdx;
        if (DM_FALSE == dao__has_placeholder_word(pcLine + uIdx, uTotal))
        {
          dao__set_snip(pstSnip, pcLine + uIdx, uTotal);
          return "inline-credential-assignment";
        }
      }
    }
  }
  return NULL;
}

const char *dao_scan_secret(dm_in const char *pcLine, dm_out dao_sb_st *pstSnip)
{
  size_t uLen = strlen(pcLine);
  const char *pcPem = NULL;
  size_t uIdx = 0u;

  if (uLen < 20u)
  {
    return NULL;
  }
  /* PEM 私钥头检测（Bucket A-8） */
  pcPem = strstr(pcLine, "-----BEGIN ");
  if (NULL != pcPem)
  {
    const char *pcKey = strstr(pcPem + 11u, "PRIVATE KEY-----");
    if ((NULL != pcKey) && ((size_t)(pcKey - (pcPem + 11u)) <= 24u))
    {
      const char *pcP = pcPem + 11u;
      bool_t bValid = DM_TRUE;
      while (pcP < pcKey)
      {
        if ((0 == isupper((unsigned char)*pcP)) && (' ' != *pcP))
        {
          bValid = DM_FALSE;
          break;
        }
        pcP++;
      }
      if (DM_TRUE == bValid)
      {
        dao__set_snip(pstSnip, pcPem, (size_t)((pcKey + 16u) - pcPem));
        return "private-key-header";
      }
    }
  }

  for (uIdx = 0u; uIdx + 20u <= uLen; uIdx++)
  {
    char cCh = pcLine[uIdx];
    if ((('s' != cCh) && ('S' != cCh) && ('g' != cCh) && ('A' != cCh)) ||
        ((uIdx > 0u) && (DM_TRUE == dao__is_word_ch((unsigned char)pcLine[uIdx - 1u]))))
    {
      continue;
    }
    if ((('s' == cCh) || ('S' == cCh)) && (uIdx + 23u <= uLen) &&
        (('k' == pcLine[uIdx + 1u]) || ('K' == pcLine[uIdx + 1u])) && ('-' == pcLine[uIdx + 2u]))
    {
      size_t uPos = uIdx + 3u;
      while ((uPos < uLen) && ((0 != isalnum((unsigned char)pcLine[uPos])) ||
                               ('_' == pcLine[uPos]) || ('-' == pcLine[uPos])))
      {
        uPos++;
      }
      if ((uPos - (uIdx + 3u) >= 20u) &&
          (DM_FALSE == dao__has_placeholder_word(pcLine + uIdx, uPos - uIdx)))
      {
        dao__set_snip(pstSnip, pcLine + uIdx, uPos - uIdx);
        return "openai-or-sk-key";
      }
    }
    else if (('g' == cCh) && (uIdx + 34u <= uLen) &&
             (0 == memcmp(pcLine + uIdx,
                          "ghp"
                          "_",
                          4u)))
    {
      size_t uPos = uIdx + 4u;
      while ((uPos < uLen) && (0 != isalnum((unsigned char)pcLine[uPos])))
      {
        uPos++;
      }
      if ((uPos - (uIdx + 4u) >= 30u) &&
          (DM_FALSE == dao__has_placeholder_word(pcLine + uIdx, uPos - uIdx)))
      {
        dao__set_snip(pstSnip, pcLine + uIdx, uPos - uIdx);
        return "github-pat";
      }
    }
    else if (('A' == cCh) && (0 == memcmp(pcLine + uIdx,
                                          "AK"
                                          "IA",
                                          4u)))
    {
      size_t uPos = uIdx + 4u;
      while ((uPos < uLen) && (((pcLine[uPos] >= '0') && (pcLine[uPos] <= '9')) ||
                               ((pcLine[uPos] >= 'A') && (pcLine[uPos] <= 'Z'))))
      {
        uPos++;
      }
      if ((16u == (uPos - (uIdx + 4u))) &&
          ((uPos == uLen) || (DM_FALSE == dao__is_word_ch((unsigned char)pcLine[uPos]))) &&
          (DM_FALSE == dao__has_placeholder_word(pcLine + uIdx, 20u)))
      {
        dao__set_snip(pstSnip, pcLine + uIdx, 20u);
        return "aws-access-key";
      }
    }
  }
  return dao__scan_inline_cred(pcLine, uLen, pstSnip);
}

/* ==========================================================================
 * 流级私密敏感词表加载与匹配（yong/<flow>/qi/private/private_terms.toml）
 * ========================================================================== */

bool_t dao_scan_private_terms(dm_in const char *pcLine, dm_in const dao_sv_st *pstTerms,
                              dm_out dao_sb_st *pstSnip)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcLine) || (NULL == pstTerms) || (0u == pstTerms->uLen))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcLine);
  for (uIdx = 0u; uIdx < pstTerms->uLen; uIdx++)
  {
    const char *pcTerm = pstTerms->ppcItems[uIdx];
    size_t uTl = (NULL != pcTerm) ? strlen(pcTerm) : 0u;
    size_t uPos = 0u;

    if ((0u == uTl) || (uTl > uLen))
    {
      continue;
    }
    for (uPos = 0u; uPos + uTl <= uLen; uPos++)
    {
      if (0 == dao_strncasecmp(pcLine + uPos, pcTerm, uTl))
      {
        dao__set_snip(pstSnip, pcLine + uPos, uTl);
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

static dao_err_code_et dao__load_terms_file(dm_in const char *pcPath, dm_io dao_sv_st *pstOutTerms)
{
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  dao_json_st *pstDoc = NULL;
  const dao_json_st *pstTerms = NULL;
  dao_error_st stErr;
  size_t uIdx = 0u;

  if (DM_FALSE == dao_plat_path_is_file(pcPath))
  {
    return DAO_ERR_OK;
  }
  if (DM_OK != dm_fs_read_file(pcPath, 0u, &pcRaw, &uRawLen))
  {
    return DAO_ERR_OK;
  }
  dao_err_clear(&stErr);
  if (DAO_ERR_OK != dao_toml_parse(pcRaw, &pstDoc, &stErr))
  {
    dm_free(pcRaw);
    return DAO_ERR_OK;
  }
  dm_free(pcRaw);

  pstTerms = dao_json_obj_get(pstDoc, "terms");
  if ((NULL != pstTerms) && (DAO_JSON_ARR == pstTerms->eType))
  {
    for (uIdx = 0u; uIdx < pstTerms->u.stArr.uLen; uIdx++)
    {
      const dao_json_st *pstIt = pstTerms->u.stArr.ppstItems[uIdx];
      if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) && ('\0' != pstIt->u.pcStr[0]) &&
          (DM_FALSE == dao_sv_contains(pstOutTerms, pstIt->u.pcStr)))
      {
        (void)dao_sv_push(pstOutTerms, pstIt->u.pcStr);
      }
    }
  }
  dao_json_free(pstDoc);
  return DAO_ERR_OK;
}

dao_err_code_et dao_scan_load_private_terms(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                            dm_io dao_sv_st *pstOutTerms)
{
  dao_sb_st stPath;

  if ((NULL == pcRoot) || (NULL == pstOutTerms))
  {
    return DAO_ERR_OK;
  }
  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/ti/qi/private/private_terms.toml", pcRoot);
  (void)dao__load_terms_file(stPath.pcData, pstOutTerms);
  if ((NULL != pcFlow) && ('\0' != pcFlow[0]))
  {
    dao_sb_clear(&stPath);
    (void)dao_sb_appendf(&stPath, "%s/yong/%s/qi/private/private_terms.toml", pcRoot, pcFlow);
    (void)dao__load_terms_file(stPath.pcData, pstOutTerms);
  }
  dao_sb_free(&stPath);
  return DAO_ERR_OK;
}

static int dao__scan_flow_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  if ((DAO_DIRENT_DIR == iType) && ('.' != pcName[0]))
  {
    (void)dao_sv_push((dao_sv_st *)pvUser, pcName);
  }
  return 0;
}

dao_err_code_et dao_scan_load_all_private_terms(dm_in const char *pcRoot,
                                                dm_io dao_sv_st *pstOutTerms)
{
  dao_sb_st stYong;
  dao_sv_st stFlows;
  size_t uIdx = 0u;

  if ((NULL == pcRoot) || (NULL == pstOutTerms))
  {
    return DAO_ERR_OK;
  }
  (void)dao_scan_load_private_terms(pcRoot, NULL, pstOutTerms);
  dao_sb_init(&stYong);
  dao_sv_init(&stFlows);
  if ((DAO_ERR_OK == dao_plat_path_join(&stYong, pcRoot, "yong")) &&
      (DM_TRUE == dao_plat_path_is_dir(stYong.pcData)))
  {
    (void)dao_plat_scandir(stYong.pcData, dao__scan_flow_cb, &stFlows);
    for (uIdx = 0u; uIdx < stFlows.uLen; uIdx++)
    {
      (void)dao_scan_load_private_terms(pcRoot, stFlows.ppcItems[uIdx], pstOutTerms);
    }
  }
  dao_sv_free(&stFlows);
  dao_sb_free(&stYong);
  return DAO_ERR_OK;
}
