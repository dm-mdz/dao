/**
 ******************************************************************************
 * @file    vid_handoff.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   模块 4：跨岗交接 Linter（命名规范、模糊词零容忍、base_dir+realpath 防逃逸、
 *          锁外产物存在与 sha256 一致性校验，闭环 TC-VID-08 与 W5D-08）。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <ctype.h>  /* isalpha / isspace */
#include <string.h> /* strlen / strstr / strncmp / memcmp */

static const char *const s_apcBuiltinVague[] = {
    "\xe7\x9c\x8b\xe6\x83\x85\xe5\x86\xb5",             /* 看情况 */
    "\xe5\xbe\x85\xe5\xae\x9a",                         /* 待定 */
    "\xe5\xb7\xae\xe4\xb8\x8d\xe5\xa4\x9a",             /* 差不多 */
    "\xe5\xa4\xa7\xe6\xa6\x82",                         /* 大概 */
    "\xe9\x9a\x8f\xe4\xbe\xbf",                         /* 随便 */
    "\xe7\x9c\x8b\xe7\x9d\x80\xe5\x8a\x9e",             /* 看着办 */
    "\xe8\x87\xaa\xe8\xa1\x8c\xe5\xa4\x84\xe7\x90\x86", /* 自行处理 */
    "\xe6\x9a\x82\xe5\xae\x9a",                         /* 暂定 */
    "TBD",
    "TBA",
    "TODO"};

/* ==========================================================================
 * 1. 命名规范与模糊词扫描
 * ========================================================================== */

static bool_t dv__bad_handoff_name(dm_in const char *pcName)
{
  size_t uLen = 0u;
  size_t uI = 0u;

  if ((NULL == pcName) || ('\0' == pcName[0]))
  {
    return DM_TRUE;
  }
  uLen = strlen(pcName);
  if ((0 != isspace((unsigned char)pcName[0])) || (0 != isspace((unsigned char)pcName[uLen - 1u])))
  {
    return DM_TRUE;
  }
  if (NULL != strstr(pcName, ".."))
  {
    return DM_TRUE;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    unsigned char uC = (unsigned char)pcName[uI];
    if ((uC < 0x20u) || (0x7Fu == uC) || ('<' == uC) || ('>' == uC) || (':' == uC) || ('"' == uC) ||
        ('|' == uC) || ('?' == uC) || ('*' == uC))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static const char *dv__find_word_ci(dm_in const char *pcText, dm_in const char *pcWord)
{
  size_t uWlen = 0u;
  bool_t bAsciiWord = DM_TRUE;
  size_t uI = 0u;
  const char *pcP = pcText;

  if ((NULL == pcText) || (NULL == pcWord) || ('\0' == pcWord[0]))
  {
    return NULL;
  }
  uWlen = strlen(pcWord);
  for (uI = 0u; uI < uWlen; uI++)
  {
    if ((unsigned char)pcWord[uI] >= 0x80u)
    {
      bAsciiWord = DM_FALSE;
      break;
    }
  }
  if (DM_FALSE == bAsciiWord)
  {
    return strstr(pcText, pcWord);
  }
  while ('\0' != *pcP)
  {
    size_t uK = 0u;
    bool_t bMatch = DM_TRUE;
    for (uK = 0u; uK < uWlen; uK++)
    {
      if (('\0' == pcP[uK]) ||
          (tolower((unsigned char)pcP[uK]) != tolower((unsigned char)pcWord[uK])))
      {
        bMatch = DM_FALSE;
        break;
      }
    }
    if (DM_TRUE == bMatch)
    {
      bool_t bLeftOk = (pcP == pcText) || (0 == isalpha((unsigned char)*(pcP - 1)));
      bool_t bRightOk = ('\0' == pcP[uWlen]) || (0 == isalpha((unsigned char)pcP[uWlen]));
      if ((DM_TRUE == bLeftOk) && (DM_TRUE == bRightOk))
      {
        return pcP;
      }
    }
    pcP++;
  }
  return NULL;
}

static void dv__scan_vague_words(dm_in const char *pcText, dm_in const char *pcField,
                                 dm_in const dv_sv_st *pstExtra, dm_io dv_json_st *pstFindings)
{
  size_t uI = 0u;
  size_t uBuiltins = sizeof(s_apcBuiltinVague) / sizeof(s_apcBuiltinVague[0]);

  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return;
  }
  for (uI = 0u; uI < (uBuiltins + ((NULL != pstExtra) ? pstExtra->uLen : 0u)); uI++)
  {
    const char *pcW = (uI < uBuiltins) ? s_apcBuiltinVague[uI] : pstExtra->ppcItems[uI - uBuiltins];
    const char *pcHit = dv__find_word_ci(pcText, pcW);
    if (NULL != pcHit)
    {
      dv_sb_st stCtx;
      size_t uOff = (size_t)(pcHit - pcText);
      size_t uStart = (uOff > 16u) ? (uOff - 16u) : 0u;
      size_t uTotal = strlen(pcText);
      size_t uEnd = ((uStart + 64u) < uTotal) ? (uStart + 64u) : uTotal;
      dv_json_st *pstF = dv_json_new_obj();

      /* W5C-09：按 UTF-8 码点边界回退/截断，绝不劈裂多字节中文字符 */
      while ((uStart > 0u) && (0x80u == ((unsigned char)pcText[uStart] & 0xC0u)))
      {
        uStart--;
      }
      while ((uEnd > uStart) && (uEnd < uTotal) && (0x80u == ((unsigned char)pcText[uEnd] & 0xC0u)))
      {
        uEnd--;
      }
      dv_sb_init(&stCtx);
      (void)dv_sb_append_n(&stCtx, pcText + uStart, uEnd - uStart);
      dv_jset_str(pstF, "code", "HANDOFF_VAGUE_WORD");
      dv_jset_str(pstF, "level", "error");
      dv_jset_str(pstF, "field", (NULL != pcField) ? pcField : "");
      dv_jset_str(pstF, "word", pcW);
      dv_jset_str(pstF, "context", (NULL != stCtx.pcData) ? stCtx.pcData : "");
      (void)dv_json_arr_push(pstFindings, pstF);
      dv_sb_free(&stCtx);
    }
  }
  return;
}

/* ==========================================================================
 * 2. 路径防穿越（base_dir + realpath）与锁外存在/SHA-256 校验
 * ========================================================================== */

static bool_t dv__has_dotdot_segment(dm_in const char *pcPath)
{
  const char *pcP = pcPath;

  while ('\0' != *pcP)
  {
    if (('.' == pcP[0]) && ('.' == pcP[1]) &&
        ((pcP == pcPath) || ('/' == *(pcP - 1)) || ('\\' == *(pcP - 1))) &&
        (('\0' == pcP[2]) || ('/' == pcP[2]) || ('\\' == pcP[2])))
    {
      return DM_TRUE;
    }
    pcP++;
  }
  return DM_FALSE;
}

static bool_t dv__missing_path_escapes(dm_in const char *pcBaseCanon, dm_in const char *pcFull)
{
  dv_sb_st stLink;
  dv_sb_st stProbe;
  dv_sb_st stPar;
  dv_sb_st stParCanon;
  bool_t bEsc = DM_FALSE;
  size_t uDepth = 0u;

  dv_sb_init(&stLink);
  dv_sb_init(&stProbe);
  dv_sb_init(&stPar);
  dv_sb_init(&stParCanon);

  /* 若目标是悬空符号链接，解析其链接目标并按规范父目录判越界（W5C-09） */
  if ((DV_ERR_OK == dv_plat_readlink(pcFull, &stLink)) && (stLink.uLen > 0u))
  {
    if (DM_TRUE == dv_plat_path_is_abs(stLink.pcData))
    {
      (void)dv_sb_append(&stProbe, stLink.pcData);
    }
    else
    {
      (void)dv_plat_path_parent(pcFull, &stPar);
      (void)dv_plat_path_join(&stProbe, stPar.pcData, stLink.pcData);
    }
  }
  else
  {
    (void)dv_sb_append(&stProbe, pcFull);
  }
  for (uDepth = 0u; (uDepth < 16u) && (stProbe.uLen > 0u); uDepth++)
  {
    dv_sb_clear(&stPar);
    if ((DV_ERR_OK != dv_plat_path_parent(stProbe.pcData, &stPar)) ||
        (0 == strcmp(stPar.pcData, stProbe.pcData)))
    {
      break;
    }
    if (DV_ERR_OK == dv_plat_realpath(stPar.pcData, &stParCanon))
    {
      if (DM_FALSE == dv_plat_path_inside_dir(pcBaseCanon, stParCanon.pcData))
      {
        bEsc = DM_TRUE;
      }
      break;
    }
    dv_sb_clear(&stProbe);
    (void)dv_sb_append(&stProbe, stPar.pcData);
  }
  dv_sb_free(&stLink);
  dv_sb_free(&stProbe);
  dv_sb_free(&stPar);
  dv_sb_free(&stParCanon);
  return bEsc;
}

static void dv__check_artifact_path(dm_in const char *pcBaseCanon, dm_in const char *pcPath,
                                    dm_in const char *pcWantSha, dm_io dv_json_st *pstFindings,
                                    dm_io bool_t *pbEscape)
{
  dv_sb_st stFull;
  dv_sb_st stCanon;
  char acActualSha[65];

  acActualSha[0] = '\0';
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return;
  }
  if (DM_TRUE == dv__has_dotdot_segment(pcPath))
  {
    dv_json_st *pstF = dv_json_new_obj();
    dv_jset_str(pstF, "code", "HANDOFF_PATH_ESCAPE");
    dv_jset_str(pstF, "level", "error");
    dv_jset_str(pstF, "path", pcPath);
    (void)dv_json_arr_push(pstFindings, pstF);
    *pbEscape = DM_TRUE;
    return;
  }
  dv_sb_init(&stFull);
  dv_sb_init(&stCanon);
  if (DM_TRUE == dv_plat_path_is_abs(pcPath))
  {
    (void)dv_sb_append(&stFull, pcPath);
  }
  else
  {
    (void)dv_plat_path_join(&stFull, pcBaseCanon, pcPath);
  }
  if (DV_ERR_OK == dv_plat_realpath(stFull.pcData, &stCanon))
  {
    if (DM_FALSE == dv_plat_path_inside_dir(pcBaseCanon, stCanon.pcData))
    {
      dv_json_st *pstF = dv_json_new_obj();
      dv_jset_str(pstF, "code", "HANDOFF_PATH_ESCAPE");
      dv_jset_str(pstF, "level", "error");
      dv_jset_str(pstF, "path", pcPath);
      (void)dv_json_arr_push(pstFindings, pstF);
      *pbEscape = DM_TRUE;
    }
    else if (DM_FALSE == dv_plat_path_is_file(stCanon.pcData))
    {
      dv_json_st *pstF = dv_json_new_obj();
      dv_jset_str(pstF, "code", "HANDOFF_ARTIFACT_MISSING");
      dv_jset_str(pstF, "level", "error");
      dv_jset_str(pstF, "path", pcPath);
      (void)dv_json_arr_push(pstFindings, pstF);
    }
    else if ((NULL != pcWantSha) && ('\0' != pcWantSha[0]))
    {
      size_t uWantLen = strlen(pcWantSha);
      bool_t bShaOk =
          (DV_ERR_OK == dv_plat_sha256_file_hex(stCanon.pcData, acActualSha)) ? DM_TRUE : DM_FALSE;
      if (DM_FALSE == bShaOk)
      {
        acActualSha[0] = '\0';
      }
      if ((DM_FALSE == bShaOk) || ((12u != uWantLen) && (64u != uWantLen)) ||
          (0 != dv_strcasecmp(pcWantSha, (12u == uWantLen) ? (acActualSha[12] = '\0', acActualSha)
                                                           : acActualSha)))
      {
        dv_json_st *pstF = dv_json_new_obj();
        dv_jset_str(pstF, "code", "HANDOFF_SHA_MISMATCH");
        dv_jset_str(pstF, "level", "error");
        dv_jset_str(pstF, "path", pcPath);
        dv_jset_str(pstF, "expect_sha256", pcWantSha);
        dv_jset_str(pstF, "actual_sha256", (DM_TRUE == bShaOk) ? acActualSha : "");
        (void)dv_json_arr_push(pstFindings, pstF);
      }
    }
  }
  else
  {
    /* 文件不存在时仍核查悬空符号链接与父目录规范路径，防止相对/绝对越界漏报逃逸 */
    bool_t bEsc = dv__missing_path_escapes(pcBaseCanon, stFull.pcData);
    dv_json_st *pstF = dv_json_new_obj();
    dv_jset_str(pstF, "code",
                (DM_TRUE == bEsc) ? "HANDOFF_PATH_ESCAPE" : "HANDOFF_ARTIFACT_MISSING");
    dv_jset_str(pstF, "level", "error");
    dv_jset_str(pstF, "path", pcPath);
    (void)dv_json_arr_push(pstFindings, pstF);
    if (DM_TRUE == bEsc)
    {
      *pbEscape = DM_TRUE;
    }
  }
  dv_sb_free(&stFull);
  dv_sb_free(&stCanon);
  return;
}

static void dv__lint_json_handoff(dm_in const dv_json_st *pstDoc, dm_in const char *pcBaseCanon,
                                  dm_in const dv_sv_st *pstExtra, dm_io dv_json_st *pstFindings,
                                  dm_io bool_t *pbEscape)
{
  const dv_json_st *pstArts = dv_json_obj_get(pstDoc, "artifacts");
  size_t uI = 0u;

  dv__scan_vague_words(dv_jget_str(pstDoc, "notes"), "notes", pstExtra, pstFindings);
  dv__scan_vague_words(dv_jget_str(pstDoc, "summary"), "summary", pstExtra, pstFindings);
  dv__scan_vague_words(dv_jget_str(pstDoc, "todo"), "todo", pstExtra, pstFindings);
  if ((NULL != pstArts) && (DV_JSON_ARR == pstArts->eType))
  {
    for (uI = 0u; uI < pstArts->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstA = pstArts->u.stArr.ppstItems[uI];
      const char *pcName = dv_jget_str(pstA, "name");
      const char *pcPath = dv_jget_str(pstA, "path");
      const char *pcSha = dv_jget_str(pstA, "sha256");
      const char *pcDesc = dv_jget_str(pstA, "note");
      if (NULL == pcDesc)
      {
        pcDesc = dv_jget_str(pstA, "description");
      }
      if ((NULL != pcName) && (DM_TRUE == dv__bad_handoff_name(pcName)))
      {
        dv_json_st *pstF = dv_json_new_obj();
        dv_jset_str(pstF, "code", "HANDOFF_BAD_NAME");
        dv_jset_str(pstF, "level", "error");
        dv_jset_str(pstF, "name", pcName);
        (void)dv_json_arr_push(pstFindings, pstF);
      }
      dv__scan_vague_words(pcDesc, "artifact.note", pstExtra, pstFindings);
      dv__check_artifact_path(pcBaseCanon, pcPath, pcSha, pstFindings, pbEscape);
    }
  }
  return;
}

static void dv__lint_md_handoff(dm_in const char *pcText, dm_in const char *pcBaseCanon,
                                dm_in const dv_sv_st *pstExtra, dm_io dv_json_st *pstFindings,
                                dm_io bool_t *pbEscape)
{
  const char *pcP = pcText;

  dv__scan_vague_words(pcText, "markdown", pstExtra, pstFindings);
  while (NULL != (pcP = strchr(pcP, '`')))
  {
    const char *pcEnd = strchr(pcP + 1, '`');
    if (NULL == pcEnd)
    {
      break;
    }
    if ((pcEnd > pcP + 1) && ((size_t)(pcEnd - (pcP + 1)) < 256u))
    {
      dv_sb_st stTok;
      dv_sb_init(&stTok);
      (void)dv_sb_append_n(&stTok, pcP + 1, (size_t)(pcEnd - (pcP + 1)));
      if ((NULL != strchr(stTok.pcData, '/')) || (NULL != strchr(stTok.pcData, '\\')))
      {
        dv__check_artifact_path(pcBaseCanon, stTok.pcData, NULL, pstFindings, pbEscape);
      }
      dv_sb_free(&stTok);
    }
    pcP = pcEnd + 1;
  }
  return;
}

dv_err_code_et dv_mod_handoff(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                              dm_out dv_error_st *pstErr)
{
  const char *pcPath = dv_jget_str(pstArgs, "handoff");
  const char *pcBaseArg = dv_jget_str(pstArgs, "base_dir");
  const dv_json_st *pstExArr = dv_json_obj_get(pstArgs, "extra_vague_words");
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dv_sb_st stBaseDir;
  dv_sb_st stBaseCanon;
  dv_sv_st stExtra;
  dv_json_st *pstFindings = NULL;
  dv_json_st *pstOut = NULL;
  bool_t bEscape = DM_FALSE;
  dv_err_code_et eRc = DV_ERR_OK;

  if (NULL == pcPath)
  {
    pcPath = dv_jget_str(pstArgs, "path");
  }
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "handoff requires 'handoff' (or 'path')");
  }
  dv_sb_init(&stBaseDir);
  dv_sb_init(&stBaseCanon);
  if ((NULL != pcBaseArg) && ('\0' != pcBaseArg[0]))
  {
    (void)dv_sb_append(&stBaseDir, pcBaseArg);
  }
  else
  {
    (void)dv_plat_path_parent(pcPath, &stBaseDir);
  }
  eRc = dv_plat_realpath(stBaseDir.pcData, &stBaseCanon);
  dv_sb_free(&stBaseDir);
  if (DV_ERR_OK != eRc)
  {
    dv_sb_free(&stBaseCanon);
    return dv_err_set(pstErr, eRc, "invalid base_dir for handoff");
  }
  eRc = dv_plat_read_file(pcPath, DV_MAX_SMALL_BYTES, &pcRaw, &uLen, pstErr);
  if (DV_ERR_OK != eRc)
  {
    dv_sb_free(&stBaseCanon);
    return eRc;
  }
  dv_sv_init(&stExtra);
  if ((NULL != pstExArr) && (DV_JSON_ARR == pstExArr->eType))
  {
    size_t uI = 0u;
    for (uI = 0u; uI < pstExArr->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstW = pstExArr->u.stArr.ppstItems[uI];
      if ((NULL != pstW) && (DV_JSON_STR == pstW->eType))
      {
        (void)dv_sv_push(&stExtra, pstW->u.pcStr);
      }
    }
  }
  pstFindings = dv_json_new_arr();
  if (DM_TRUE == dv__bad_handoff_name(dv_plat_path_basename(pcPath)))
  {
    dv_json_st *pstF = dv_json_new_obj();
    dv_jset_str(pstF, "code", "HANDOFF_BAD_NAME");
    dv_jset_str(pstF, "level", "error");
    dv_jset_str(pstF, "name", dv_plat_path_basename(pcPath));
    (void)dv_json_arr_push(pstFindings, pstF);
  }
  {
    const char *pcS = pcRaw;
    if ((uLen >= 3u) && ('\xef' == pcS[0]) && ('\xbb' == pcS[1]) && ('\xbf' == pcS[2]))
    {
      pcS += 3;
    }
    while (('\0' != *pcS) && (0 != isspace((unsigned char)*pcS)))
    {
      pcS++;
    }
    if ('{' == *pcS)
    {
      dv_json_st *pstDoc = NULL;
      eRc = dv_json_parse(pcS, &pstDoc, pstErr);
      if (DV_ERR_OK != eRc)
      {
        dv_plat_free_file_buf(pcRaw);
        dv_sb_free(&stBaseCanon);
        dv_sv_free(&stExtra);
        dv_json_free(pstFindings);
        return eRc;
      }
      dv__lint_json_handoff(pstDoc, stBaseCanon.pcData, &stExtra, pstFindings, &bEscape);
      dv_json_free(pstDoc);
    }
    else
    {
      dv__lint_md_handoff(pcS, stBaseCanon.pcData, &stExtra, pstFindings, &bEscape);
    }
  }
  dv_plat_free_file_buf(pcRaw);
  dv_sb_free(&stBaseCanon);
  dv_sv_free(&stExtra);

  pstOut = dv_json_new_obj();
  dv_jset_bool(pstOut, "pass", (0u == pstFindings->u.stArr.uLen) ? DM_TRUE : DM_FALSE);
  dv_jset_int(pstOut, "violations", (int64)pstFindings->u.stArr.uLen);
  (void)dv_json_obj_set(pstOut, "findings", pstFindings);
  *ppstOut = pstOut;
  if (DM_TRUE == bEscape)
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "handoff artifact path escapes base_dir");
  }
  return (0u == pstFindings->u.stArr.uLen) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
}
