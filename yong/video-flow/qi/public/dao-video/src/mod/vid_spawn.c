/**
 ******************************************************************************
 * @file    vid_spawn.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   模块 8：外部重算法受控编排（多根受控 Python 脚本 + 只读 ffmpeg 预设
 *          ebur128/blackframe + 分级超时强杀防僵尸 + 输出产物 SHA-256）。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <ctype.h>  /* isdigit / isspace */
#include <math.h>   /* isfinite */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtod / strtol */
#include <string.h> /* strcmp / strncmp / strstr / strlen / memcpy / memset */

#define DV__TIMEOUT_LIGHT_MS 60000u
#define DV__TIMEOUT_HEAVY_MS 300000u
#define DV__TIMEOUT_MIN_MS 100u
#define DV__TIMEOUT_MAX_MS 1800000u
#define DV__MAX_SCRIPT_ARGS 128u

/* ==========================================================================
 * 1. 路径安全与多根受控目录解析（零硬编码私有频道名）
 * ========================================================================== */

static bool_t dv__path_has_dotdot(dm_in const char *pcPath)
{
  const char *pcP = pcPath;

  if (NULL == pcPath)
  {
    return DM_TRUE;
  }
  while ('\0' != *pcP)
  {
    const char *pcStart = pcP;
    size_t uSeg = 0u;
    while (('\0' != *pcP) && ('/' != *pcP) && ('\\' != *pcP))
    {
      pcP++;
    }
    uSeg = (size_t)(pcP - pcStart);
    if ((2u == uSeg) && ('.' == pcStart[0]) && ('.' == pcStart[1]))
    {
      return DM_TRUE;
    }
    if ('\0' != *pcP)
    {
      pcP++;
    }
  }
  return DM_FALSE;
}

static void dv__roots_push_canon(dm_io dv_sv_st *pstRoots, dm_in const char *pcDir)
{
  dv_sb_st stCanon;

  if ((NULL == pcDir) || ('\0' == pcDir[0]) || (DM_FALSE == dv_plat_path_is_dir(pcDir)))
  {
    return;
  }
  dv_sb_init(&stCanon);
  if ((DV_ERR_OK == dv_plat_realpath(pcDir, &stCanon)) && (stCanon.uLen > 0u) &&
      (DM_FALSE == dv_sv_contains(pstRoots, stCanon.pcData)))
  {
    (void)dv_sv_push(pstRoots, stCanon.pcData);
  }
  dv_sb_free(&stCanon);
  return;
}

static void dv__roots_add_dao_pair(dm_io dv_sv_st *pstRoots, dm_in const char *pcDaoRoot)
{
  dv_sb_st stP;

  if ((NULL == pcDaoRoot) || ('\0' == pcDaoRoot[0]))
  {
    return;
  }
  dv_sb_init(&stP);
  (void)dv_plat_path_join(&stP, pcDaoRoot, "yong/video-flow/qi/public/engine/tools");
  dv__roots_push_canon(pstRoots, stP.pcData);
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, pcDaoRoot, "yong/video-flow/qi/public/tools");
  dv__roots_push_canon(pstRoots, stP.pcData);
  dv_sb_free(&stP);
  return;
}

static void dv__roots_add_env_list(dm_io dv_sv_st *pstRoots, dm_in const char *pcEnvVal)
{
  char cSep = (DM_TRUE == dv_plat_is_windows()) ? ';' : ':';
  const char *pcCur = pcEnvVal;

  while ((NULL != pcCur) && ('\0' != *pcCur))
  {
    const char *pcEnd = strchr(pcCur, cSep);
    size_t uLen = (NULL != pcEnd) ? (size_t)(pcEnd - pcCur) : strlen(pcCur);
    if (uLen > 0u)
    {
      dv_sb_st stOne;
      dv_sb_init(&stOne);
      (void)dv_sb_append_n(&stOne, pcCur, uLen);
      dv__roots_push_canon(pstRoots, stOne.pcData);
      dv_sb_free(&stOne);
    }
    pcCur = (NULL != pcEnd) ? (pcEnd + 1) : NULL;
  }
  return;
}

static void dv__collect_scripts_roots(dm_in const dv_json_st *pstArgs, dm_io dv_sv_st *pstRoots)
{
  const dv_json_st *pstArr = dv_json_obj_get(pstArgs, "scripts_roots");
  const char *pcOne = dv_jget_str(pstArgs, "scripts_root");
  char acEnv[2048];
  dv_sb_st stExe;
  dv_sb_st stDir;
  size_t uI = 0u;

  if ((NULL != pstArr) && (DV_JSON_ARR == pstArr->eType))
  {
    for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
      if ((NULL != pstIt) && (DV_JSON_STR == pstIt->eType))
      {
        dv__roots_push_canon(pstRoots, pstIt->u.pcStr);
      }
    }
  }
  if ((NULL != pcOne) && ('\0' != pcOne[0]))
  {
    dv__roots_push_canon(pstRoots, pcOne);
  }
  if (0 == dv_plat_getenv("DAO_VIDEO_SCRIPTS_ROOT", acEnv, sizeof(acEnv)))
  {
    dv__roots_add_env_list(pstRoots, acEnv);
  }
  if (0 == dv_plat_getenv("DAO_ROOT", acEnv, sizeof(acEnv)))
  {
    dv__roots_add_dao_pair(pstRoots, acEnv);
  }
  /* 可执行文件向上最多探测 6 级查找公共双根 */
  dv_sb_init(&stExe);
  dv_sb_init(&stDir);
  if (DV_ERR_OK == dv_plat_exepath(&stExe))
  {
    (void)dv_plat_path_parent(stExe.pcData, &stDir);
    for (uI = 0u; (uI < 6u) && (stDir.uLen > 0u); uI++)
    {
      dv_sb_st stNext;
      dv__roots_add_dao_pair(pstRoots, stDir.pcData);
      dv_sb_init(&stNext);
      if ((DV_ERR_OK != dv_plat_path_parent(stDir.pcData, &stNext)) ||
          (0 == strcmp(stNext.pcData, stDir.pcData)))
      {
        dv_sb_free(&stNext);
        break;
      }
      dv_sb_clear(&stDir);
      (void)dv_sb_append(&stDir, stNext.pcData);
      dv_sb_free(&stNext);
    }
  }
  dv_sb_free(&stExe);
  dv_sb_free(&stDir);
  return;
}

static dv_err_code_et dv__resolve_python_script(dm_in const char *pcScript,
                                                dm_in const dv_sv_st *pstRoots,
                                                dm_out dv_sb_st *pstCanonOut,
                                                dm_out dv_error_st *pstErr)
{
  dv_sb_st stCand;
  bool_t bFoundRaw = DM_FALSE;
  bool_t bInside = DM_FALSE;
  size_t uI = 0u;

  dv_sb_clear(pstCanonOut);
  if ((NULL == pcScript) || ('\0' == pcScript[0]))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "external python requires non-empty 'script'");
  }
  if (('-' == pcScript[0]) || (DM_TRUE == dv__path_has_dotdot(pcScript)))
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN,
                      "script path rejected (leading '-' or '..' segment): %s", pcScript);
  }
  if (DM_FALSE == dv_str_ends_with_ci(pcScript, ".py"))
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "only .py scripts are permitted: %s", pcScript);
  }
  if (0u == pstRoots->uLen)
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "no controlled scripts_roots configured");
  }
  dv_sb_init(&stCand);
  if (DM_TRUE == dv_plat_path_is_abs(pcScript))
  {
    (void)dv_sb_append(&stCand, pcScript);
    bFoundRaw = dv_plat_path_exists(stCand.pcData);
  }
  else
  {
    for (uI = 0u; uI < pstRoots->uLen; uI++)
    {
      dv_sb_clear(&stCand);
      (void)dv_plat_path_join(&stCand, pstRoots->ppcItems[uI], pcScript);
      if (DM_TRUE == dv_plat_path_exists(stCand.pcData))
      {
        bFoundRaw = DM_TRUE;
        break;
      }
    }
  }
  if (DM_FALSE == bFoundRaw)
  {
    dv_sb_free(&stCand);
    return dv_err_set(pstErr, DV_ERR_NOT_FOUND, "script not found in scripts_roots: %s", pcScript);
  }
  if (DV_ERR_OK != dv_plat_realpath(stCand.pcData, pstCanonOut))
  {
    dv_sb_free(&stCand);
    return dv_err_set(pstErr, DV_ERR_NOT_FOUND, "failed to resolve script realpath: %s", pcScript);
  }
  dv_sb_free(&stCand);
  for (uI = 0u; uI < pstRoots->uLen; uI++)
  {
    if (DM_TRUE == dv_plat_path_inside_dir(pstRoots->ppcItems[uI], pstCanonOut->pcData))
    {
      bInside = DM_TRUE;
      break;
    }
  }
  if (DM_FALSE == bInside)
  {
    dv_sb_clear(pstCanonOut);
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "script escapes controlled scripts_roots: %s",
                      pcScript);
  }
  if ((DM_FALSE == dv_plat_path_is_file(pstCanonOut->pcData)) ||
      (DM_FALSE == dv_str_ends_with_ci(pstCanonOut->pcData, ".py")))
  {
    dv_sb_clear(pstCanonOut);
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "resolved script is not a regular .py file: %s",
                      pcScript);
  }
  return DV_ERR_OK;
}

static uint32 dv__clamp_timeout_ms(dm_in const dv_json_st *pstArgs, dm_in const char *pcName,
                                   dm_in bool_t bIsFfmpeg)
{
  int64 i64Explicit = 0;
  uint32 u32Def = DV__TIMEOUT_LIGHT_MS;

  if ((DM_TRUE == bIsFfmpeg) ||
      ((NULL != pcName) &&
       ((NULL != strstr(pcName, "continuity_audit")) ||
        (NULL != strstr(pcName, "blind_review_kit")) || (NULL != strstr(pcName, "focus_trace")))))
  {
    u32Def = DV__TIMEOUT_HEAVY_MS;
  }
  if ((NULL != pstArgs) && (DM_TRUE == dv_jget_i64(pstArgs, "timeout_ms", &i64Explicit)))
  {
    if (i64Explicit < (int64)DV__TIMEOUT_MIN_MS)
    {
      return DV__TIMEOUT_MIN_MS;
    }
    if (i64Explicit > (int64)DV__TIMEOUT_MAX_MS)
    {
      return DV__TIMEOUT_MAX_MS;
    }
    return (uint32)i64Explicit;
  }
  return u32Def;
}

/* ==========================================================================
 * 2. 只读 ffmpeg 预设解析（ebur128 与 blackframe，锁死 -f null -）
 * ========================================================================== */

static dv_err_code_et dv__validate_media_path(dm_in const char *pcMedia,
                                              dm_in const char *pcProjectsRoot,
                                              dm_out dv_sb_st *pstCanonOut,
                                              dm_out dv_error_st *pstErr)
{
  dv_sb_clear(pstCanonOut);
  if ((NULL == pcMedia) || ('\0' == pcMedia[0]))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "ffmpeg preset requires non-empty 'media' path");
  }
  if (('-' == pcMedia[0]) || (DM_TRUE == dv__path_has_dotdot(pcMedia)))
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "media path rejected: %s", pcMedia);
  }
  if (DV_ERR_OK != dv_plat_realpath(pcMedia, pstCanonOut))
  {
    return dv_err_set(pstErr, DV_ERR_NOT_FOUND, "media file not found: %s", pcMedia);
  }
  if (DM_FALSE == dv_plat_path_is_file(pstCanonOut->pcData))
  {
    dv_sb_clear(pstCanonOut);
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "media path is not a regular file: %s", pcMedia);
  }
  if ((NULL != pcProjectsRoot) && ('\0' != pcProjectsRoot[0]))
  {
    dv_sb_st stRootCanon;
    bool_t bOk = DM_FALSE;
    dv_sb_init(&stRootCanon);
    if (DV_ERR_OK == dv_plat_realpath(pcProjectsRoot, &stRootCanon))
    {
      bOk = dv_plat_path_inside_dir(stRootCanon.pcData, pstCanonOut->pcData);
    }
    dv_sb_free(&stRootCanon);
    if (DM_FALSE == bOk)
    {
      dv_sb_clear(pstCanonOut);
      return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "media escapes projects_root: %s", pcMedia);
    }
  }
  return DV_ERR_OK;
}

static bool_t dv__parse_ebur128_stderr(dm_in const char *pcErr, dm_out bool_t *pbHasLufs,
                                       dm_out double *pdLufs, dm_out bool_t *pbHasPeak,
                                       dm_out double *pdPeak)
{
  const char *pcTail = NULL;
  const char *pcHit = NULL;
  const char *pcScan = NULL;

  *pbHasLufs = DM_FALSE;
  *pdLufs = 0.0;
  *pbHasPeak = DM_FALSE;
  *pdPeak = 0.0;
  if (NULL == pcErr)
  {
    return DM_FALSE;
  }
  pcScan = pcErr;
  while (NULL != (pcHit = strstr(pcScan, "Summary:")))
  {
    pcTail = pcHit;
    pcScan = pcHit + 8;
  }
  if (NULL == pcTail)
  {
    pcTail = pcErr;
  }
  pcHit = strstr(pcTail, "I:");
  if (NULL != pcHit)
  {
    char *pcEnd = NULL;
    double dV = strtod(pcHit + 2, &pcEnd);
    if ((NULL != pcEnd) && (pcEnd != (pcHit + 2)) && (0 != isfinite(dV)) &&
        (NULL != strstr(pcEnd, "LUFS")))
    {
      *pdLufs = dV;
      *pbHasLufs = DM_TRUE;
    }
  }
  pcHit = strstr(pcTail, "Peak:");
  if (NULL != pcHit)
  {
    char *pcEnd = NULL;
    double dV = strtod(pcHit + 5, &pcEnd);
    if ((NULL != pcEnd) && (pcEnd != (pcHit + 5)) && (0 != isfinite(dV)) &&
        (NULL != strstr(pcEnd, "dBFS")))
    {
      *pdPeak = dV;
      *pbHasPeak = DM_TRUE;
    }
  }
  return *pbHasLufs;
}

static double dv__parse_duration_sec(dm_in const char *pcErr)
{
  const char *pcHit = (NULL != pcErr) ? strstr(pcErr, "Duration: ") : NULL;
  long lH = 0;
  long lM = 0;
  double dS = 0.0;
  char *pcEnd = NULL;

  if (NULL == pcHit)
  {
    return 0.0;
  }
  pcHit += 10;
  lH = strtol(pcHit, &pcEnd, 10);
  if ((NULL == pcEnd) || (':' != *pcEnd))
  {
    return 0.0;
  }
  lM = strtol(pcEnd + 1, &pcEnd, 10);
  if ((NULL == pcEnd) || (':' != *pcEnd))
  {
    return 0.0;
  }
  dS = strtod(pcEnd + 1, &pcEnd);
  return ((double)lH * 3600.0) + ((double)lM * 60.0) + dS;
}

static void dv__bf_record_run(dm_in int64 i64Start, dm_in int64 i64End, dm_in double dTotFrames,
                              dm_io size_t *puLoneOut, dm_io size_t *puLongOut)
{
  int64 i64Len = 0;

  if ((i64Start <= 15) || ((double)i64End >= (dTotFrames - 15.0)))
  {
    return;
  }
  i64Len = i64End - i64Start + 1;
  if (i64Len <= 2)
  {
    (*puLoneOut)++;
  }
  else
  {
    (*puLongOut)++;
  }
  return;
}

static void dv__parse_blackframe_stderr(dm_in const char *pcErr, dm_out size_t *puLoneOut,
                                        dm_out size_t *puLongOut, dm_out char acDesc[256])
{
  double dDur = dv__parse_duration_sec(pcErr);
  double dTotFrames = (dDur > 0.0) ? (dDur * 30.0) : 1e9;
  const char *pcScan = pcErr;
  int64 i64RunStart = -1;
  int64 i64RunEnd = -1;
  dv_sb_st stDesc;

  *puLoneOut = 0u;
  *puLongOut = 0u;
  acDesc[0] = '\0';
  if (NULL == pcErr)
  {
    return;
  }
  dv_sb_init(&stDesc);
  while (NULL != (pcScan = strstr(pcScan, "frame:")))
  {
    char *pcEnd = NULL;
    long lFrame = strtol(pcScan + 6, &pcEnd, 10);
    pcScan += 6;
    if ((NULL == pcEnd) || (pcEnd == pcScan) || (0 != strncmp(pcEnd, " pblack:", 8u)))
    {
      continue;
    }
    if (i64RunStart < 0)
    {
      i64RunStart = (int64)lFrame;
      i64RunEnd = (int64)lFrame;
      continue;
    }
    if ((int64)lFrame == (i64RunEnd + 1))
    {
      i64RunEnd = (int64)lFrame;
      continue;
    }
    {
      size_t uBefore = *puLoneOut;
      dv__bf_record_run(i64RunStart, i64RunEnd, dTotFrames, puLoneOut, puLongOut);
      if ((*puLoneOut > uBefore) && (stDesc.uLen < 200u))
      {
        (void)dv_sb_appendf(&stDesc, "%s%.2fs(%lldf)", (stDesc.uLen > 0u) ? "; " : "",
                            (double)i64RunStart / 30.0, (long long)(i64RunEnd - i64RunStart + 1));
      }
    }
    i64RunStart = (int64)lFrame;
    i64RunEnd = (int64)lFrame;
  }
  if (i64RunStart >= 0)
  {
    size_t uBefore = *puLoneOut;
    dv__bf_record_run(i64RunStart, i64RunEnd, dTotFrames, puLoneOut, puLongOut);
    if ((*puLoneOut > uBefore) && (stDesc.uLen < 200u))
    {
      (void)dv_sb_appendf(&stDesc, "%s%.2fs(%lldf)", (stDesc.uLen > 0u) ? "; " : "",
                          (double)i64RunStart / 30.0, (long long)(i64RunEnd - i64RunStart + 1));
    }
  }
  if ((NULL != stDesc.pcData) && (stDesc.uLen > 0u))
  {
    (void)snprintf(acDesc, 256u, "%s", stDesc.pcData);
  }
  dv_sb_free(&stDesc);
  return;
}

static const char *dv__resolve_ffmpeg_bin(dm_out char acBuf[512])
{
  if ((0 == dv_plat_getenv("DAO_VIDEO_FFMPEG", acBuf, 512u)) && ('\0' != acBuf[0]))
  {
    return acBuf;
  }
  return "ffmpeg";
}

dv_err_code_et dv_media_probe_run(dm_in const char *pcMediaPath, dm_in const char *pcProjectsRoot,
                                  dm_out dv_media_probe_res_st *pstOut, dm_out dv_error_st *pstErr)
{
  dv_sb_st stCanon;
  char acFfEnv[512];
  const char *pcFf = dv__resolve_ffmpeg_bin(acFfEnv);
  dv_spawn_cfg_st stCfg;
  dv_spawn_res_st stRes;
  dv_err_code_et eSp = DV_ERR_OK;
  dv_err_code_et eRc = DV_ERR_OK;

  memset(pstOut, 0, sizeof(*pstOut));
  dv_sb_init(&stCanon);
  eRc = dv__validate_media_path(pcMediaPath, pcProjectsRoot, &stCanon, pstErr);
  if (DV_ERR_OK != eRc)
  {
    dv_sb_free(&stCanon);
    return eRc;
  }

  /* 预设 1：ebur128 响度与真峰值（只读锁死 -f null -） */
  {
    const char *apcArgv[12];
    apcArgv[0] = pcFf;
    apcArgv[1] = "-nostats";
    apcArgv[2] = "-i";
    apcArgv[3] = stCanon.pcData;
    apcArgv[4] = "-map";
    apcArgv[5] = "0:a:0";
    apcArgv[6] = "-af";
    apcArgv[7] = "ebur128=peak=true";
    apcArgv[8] = "-f";
    apcArgv[9] = "null";
    apcArgv[10] = "-";
    apcArgv[11] = NULL;
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcFf;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = DV__TIMEOUT_HEAVY_MS;
    eSp = dv_plat_spawn_sync(&stCfg, &stRes);
    if (DV_ERR_OK != eSp)
    {
      dv_spawn_res_free(&stRes);
      dv_sb_free(&stCanon);
      return dv_err_set(pstErr, eSp, "failed to invoke ffmpeg for ebur128");
    }
    if ((0 == stRes.i64ExitCode) && (0 == stRes.iTermSignal) && (DM_FALSE == stRes.bTimedOut))
    {
      (void)dv__parse_ebur128_stderr(stRes.stStderr.pcData, &pstOut->bHasLufs, &pstOut->dLufs,
                                     &pstOut->bHasPeak, &pstOut->dPeak);
    }
    dv_spawn_res_free(&stRes);
  }

  /* 预设 2：blackframe 孤立黑帧检测（只读锁死 -f null -） */
  {
    const char *apcArgv[11];
    apcArgv[0] = pcFf;
    apcArgv[1] = "-nostats";
    apcArgv[2] = "-i";
    apcArgv[3] = stCanon.pcData;
    apcArgv[4] = "-an";
    apcArgv[5] = "-vf";
    apcArgv[6] = "scale=160:90,blackframe=amount=95:threshold=24";
    apcArgv[7] = "-f";
    apcArgv[8] = "null";
    apcArgv[9] = "-";
    apcArgv[10] = NULL;
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcFf;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = DV__TIMEOUT_HEAVY_MS;
    eSp = dv_plat_spawn_sync(&stCfg, &stRes);
    if (DV_ERR_OK != eSp)
    {
      dv_spawn_res_free(&stRes);
      dv_sb_free(&stCanon);
      return dv_err_set(pstErr, eSp, "failed to invoke ffmpeg for blackframe");
    }
    if ((0 == stRes.i64ExitCode) && (0 == stRes.iTermSignal) && (DM_FALSE == stRes.bTimedOut))
    {
      dv__parse_blackframe_stderr(stRes.stStderr.pcData, &pstOut->uLoneBlackCount,
                                  &pstOut->uLongBlackCount, pstOut->acBlackDesc);
      pstOut->bBlackOk = DM_TRUE;
    }
    dv_spawn_res_free(&stRes);
  }

  dv_sb_free(&stCanon);
  return DV_ERR_OK;
}

/* ==========================================================================
 * 3. external 模块入口（受控 Python 脚本 + 只读 ffmpeg 预设）
 * ========================================================================== */

static dv_err_code_et dv__spawn_python_with_fallback(dm_in const char *pcScriptCanon,
                                                     dm_in const dv_json_st *pstExtraArgs,
                                                     dm_in const char *pcCwd,
                                                     dm_in uint32 u32TimeoutMs,
                                                     dm_out dv_spawn_res_st *pstRes)
{
  char acPyEnv[512];
  const char *apcArgv[DV__MAX_SCRIPT_ARGS + 4u];
  size_t uExtraN = ((NULL != pstExtraArgs) && (DV_JSON_ARR == pstExtraArgs->eType))
                       ? pstExtraArgs->u.stArr.uLen
                       : 0u;
  size_t uI = 0u;
  size_t uCand = 0u;
  dv_spawn_cfg_st stCfg;
  dv_err_code_et eSp = DV_ERR_NOT_FOUND;
  const char *apcBin[3];
  bool_t abDash3[3];
  size_t uCandCnt = 0u;

  if (uExtraN > DV__MAX_SCRIPT_ARGS)
  {
    uExtraN = DV__MAX_SCRIPT_ARGS;
  }
  if ((0 == dv_plat_getenv("DAO_VIDEO_PYTHON", acPyEnv, sizeof(acPyEnv))) && ('\0' != acPyEnv[0]))
  {
    apcBin[0] = acPyEnv;
    abDash3[0] = DM_FALSE;
    uCandCnt = 1u;
  }
  else if (DM_TRUE == dv_plat_is_windows())
  {
    apcBin[0] = "py";
    abDash3[0] = DM_TRUE;
    apcBin[1] = "python";
    abDash3[1] = DM_FALSE;
    uCandCnt = 2u;
  }
  else
  {
    apcBin[0] = "python3";
    abDash3[0] = DM_FALSE;
    apcBin[1] = "python";
    abDash3[1] = DM_FALSE;
    uCandCnt = 2u;
  }

  for (uCand = 0u; uCand < uCandCnt; uCand++)
  {
    size_t uPos = 0u;
    apcArgv[uPos++] = apcBin[uCand];
    if (DM_TRUE == abDash3[uCand])
    {
      apcArgv[uPos++] = "-3";
    }
    apcArgv[uPos++] = pcScriptCanon;
    for (uI = 0u; uI < uExtraN; uI++)
    {
      const dv_json_st *pstIt = pstExtraArgs->u.stArr.ppstItems[uI];
      if ((NULL != pstIt) && (DV_JSON_STR == pstIt->eType))
      {
        apcArgv[uPos++] = pstIt->u.pcStr;
      }
    }
    apcArgv[uPos] = NULL;
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = apcBin[uCand];
    stCfg.ppcArgv = apcArgv;
    stCfg.pcCwd = pcCwd;
    stCfg.u32TimeoutMs = u32TimeoutMs;
    eSp = dv_plat_spawn_sync(&stCfg, pstRes);
    if (DV_ERR_NOT_FOUND != eSp)
    {
      return eSp;
    }
    dv_spawn_res_free(pstRes);
  }
  return eSp;
}

static dv_json_st *dv__hash_output_files(dm_in const dv_json_st *pstFiles)
{
  dv_json_st *pstArr = dv_json_new_arr();
  size_t uI = 0u;

  if ((NULL == pstFiles) || (DV_JSON_ARR != pstFiles->eType))
  {
    return pstArr;
  }
  for (uI = 0u; uI < pstFiles->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstIt = pstFiles->u.stArr.ppstItems[uI];
    dv_json_st *pstRow = NULL;
    char acSha64[65];
    char acSha12[13];

    if ((NULL == pstIt) || (DV_JSON_STR != pstIt->eType) || ('\0' == pstIt->u.pcStr[0]))
    {
      continue;
    }
    pstRow = dv_json_new_obj();
    dv_jset_str(pstRow, "path", pstIt->u.pcStr);
    if ((DM_TRUE == dv_plat_path_is_file(pstIt->u.pcStr)) &&
        (DV_ERR_OK == dv_plat_sha256_file_hex(pstIt->u.pcStr, acSha64)))
    {
      memcpy(acSha12, acSha64, 12u);
      acSha12[12] = '\0';
      dv_jset_bool(pstRow, "exists", DM_TRUE);
      dv_jset_str(pstRow, "sha256", acSha64);
      dv_jset_str(pstRow, "sha12", acSha12);
    }
    else
    {
      dv_jset_bool(pstRow, "exists", DM_FALSE);
      dv_jset_str(pstRow, "sha256", "");
      dv_jset_str(pstRow, "sha12", "");
    }
    (void)dv_json_arr_push(pstArr, pstRow);
  }
  return pstArr;
}

static dv_err_code_et dv__external_ffmpeg(dm_in const dv_json_st *pstArgs,
                                          dm_out dv_json_st **ppstOut, dm_out dv_error_st *pstErr)
{
  const char *pcPreset = dv_jget_str(pstArgs, "preset");
  const char *pcMedia = dv_jget_str(pstArgs, "media");
  const char *pcProjRoot = dv_jget_str(pstArgs, "projects_root");
  dv_sb_st stCanon;
  char acFfEnv[512];
  const char *pcFf = dv__resolve_ffmpeg_bin(acFfEnv);
  dv_spawn_cfg_st stCfg;
  dv_spawn_res_st stRes;
  dv_json_st *pstOut = NULL;
  bool_t bOk = DM_FALSE;
  dv_err_code_et eSp = DV_ERR_OK;
  dv_err_code_et eRc = DV_ERR_OK;

  if ((NULL == pcPreset) ||
      ((0 != strcmp(pcPreset, "ebur128")) && (0 != strcmp(pcPreset, "blackframe"))))
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN,
                      "ffmpeg only allows read-only presets 'ebur128' or 'blackframe'");
  }
  dv_sb_init(&stCanon);
  eRc = dv__validate_media_path(pcMedia, pcProjRoot, &stCanon, pstErr);
  if (DV_ERR_OK != eRc)
  {
    dv_sb_free(&stCanon);
    return eRc;
  }
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = pcFf;
  stCfg.u32TimeoutMs = dv__clamp_timeout_ms(pstArgs, pcPreset, DM_TRUE);
  if (0 == strcmp(pcPreset, "ebur128"))
  {
    const char *apcArgv[12] = {pcFf,  "-nostats",          "-i", stCanon.pcData, "-map", "0:a:0",
                               "-af", "ebur128=peak=true", "-f", "null",         "-",    NULL};
    stCfg.ppcArgv = apcArgv;
    eSp = dv_plat_spawn_sync(&stCfg, &stRes);
  }
  else
  {
    const char *apcArgv[11] = {pcFf,
                               "-nostats",
                               "-i",
                               stCanon.pcData,
                               "-an",
                               "-vf",
                               "scale=160:90,blackframe=amount=95:threshold=24",
                               "-f",
                               "null",
                               "-",
                               NULL};
    stCfg.ppcArgv = apcArgv;
    eSp = dv_plat_spawn_sync(&stCfg, &stRes);
  }
  dv_sb_free(&stCanon);
  if (DV_ERR_OK != eSp)
  {
    dv_spawn_res_free(&stRes);
    return dv_err_set(pstErr, eSp, "failed to spawn ffmpeg preset: %s", pcPreset);
  }
  bOk = ((0 == stRes.i64ExitCode) && (0 == stRes.iTermSignal) && (DM_FALSE == stRes.bTimedOut))
            ? DM_TRUE
            : DM_FALSE;
  pstOut = dv_json_new_obj();
  dv_jset_bool(pstOut, "pass", bOk);
  dv_jset_str(pstOut, "tool", "ffmpeg");
  dv_jset_str(pstOut, "preset", pcPreset);
  dv_jset_int(pstOut, "exit_code", stRes.i64ExitCode);
  dv_jset_int(pstOut, "term_signal", (int64)stRes.iTermSignal);
  dv_jset_bool(pstOut, "timed_out", stRes.bTimedOut);
  if ((DM_TRUE == bOk) && (0 == strcmp(pcPreset, "ebur128")))
  {
    bool_t bHasL = DM_FALSE;
    bool_t bHasP = DM_FALSE;
    double dL = 0.0;
    double dP = 0.0;
    (void)dv__parse_ebur128_stderr(stRes.stStderr.pcData, &bHasL, &dL, &bHasP, &dP);
    if (DM_TRUE == bHasL)
    {
      dv_jset_num(pstOut, "lufs", dL);
    }
    if (DM_TRUE == bHasP)
    {
      dv_jset_num(pstOut, "true_peak", dP);
    }
  }
  else if ((DM_TRUE == bOk) && (0 == strcmp(pcPreset, "blackframe")))
  {
    size_t uLone = 0u;
    size_t uLong = 0u;
    char acDesc[256];
    dv__parse_blackframe_stderr(stRes.stStderr.pcData, &uLone, &uLong, acDesc);
    dv_jset_int(pstOut, "lone_blackframes", (int64)uLone);
    dv_jset_int(pstOut, "long_blackframes", (int64)uLong);
    dv_jset_str(pstOut, "detail", acDesc);
  }
  dv_spawn_res_free(&stRes);
  *ppstOut = pstOut;
  return (DM_TRUE == bOk) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
}

dv_err_code_et dv_mod_external(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                               dm_out dv_error_st *pstErr)
{
  const char *pcTool = dv_jget_str(pstArgs, "tool");
  const char *pcScript = dv_jget_str(pstArgs, "script");
  const char *pcCwd = dv_jget_str(pstArgs, "cwd");
  dv_sv_st stRoots;
  dv_sb_st stCanon;
  dv_spawn_res_st stRes;
  dv_json_st *pstOut = NULL;
  uint32 u32TimeoutMs = 0u;
  bool_t bPass = DM_FALSE;
  dv_err_code_et eSp = DV_ERR_OK;
  dv_err_code_et eRc = DV_ERR_OK;

  if ((NULL != pcTool) && (0 == strcmp(pcTool, "ffmpeg")))
  {
    return dv__external_ffmpeg(pstArgs, ppstOut, pstErr);
  }
  if ((NULL != pcTool) && ('\0' != pcTool[0]) && (0 != strcmp(pcTool, "python")))
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "external only permits tool 'python' or 'ffmpeg'");
  }
  if ((NULL != pcCwd) && ('\0' != pcCwd[0]) && (DM_TRUE == dv__path_has_dotdot(pcCwd)))
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "cwd cannot contain '..': %s", pcCwd);
  }
  dv_sv_init(&stRoots);
  dv_sb_init(&stCanon);
  dv__collect_scripts_roots(pstArgs, &stRoots);
  eRc = dv__resolve_python_script(pcScript, &stRoots, &stCanon, pstErr);
  dv_sv_free(&stRoots);
  if (DV_ERR_OK != eRc)
  {
    dv_sb_free(&stCanon);
    return eRc;
  }

  u32TimeoutMs = dv__clamp_timeout_ms(pstArgs, stCanon.pcData, DM_FALSE);
  eSp = dv__spawn_python_with_fallback(stCanon.pcData, dv_json_obj_get(pstArgs, "args"), pcCwd,
                                       u32TimeoutMs, &stRes);
  if (DV_ERR_OK != eSp)
  {
    dv_sb_free(&stCanon);
    return dv_err_set(pstErr, eSp, "failed to spawn python interpreter for %s", pcScript);
  }
  bPass = ((0 == stRes.i64ExitCode) && (0 == stRes.iTermSignal) && (DM_FALSE == stRes.bTimedOut))
              ? DM_TRUE
              : DM_FALSE;
  pstOut = dv_json_new_obj();
  dv_jset_bool(pstOut, "pass", bPass);
  dv_jset_str(pstOut, "tool", "python");
  dv_jset_str(pstOut, "script", stCanon.pcData);
  dv_jset_int(pstOut, "exit_code", stRes.i64ExitCode);
  dv_jset_int(pstOut, "term_signal", (int64)stRes.iTermSignal);
  dv_jset_bool(pstOut, "timed_out", stRes.bTimedOut);
  dv_jset_str(pstOut, "stdout", (NULL != stRes.stStdout.pcData) ? stRes.stStdout.pcData : "");
  dv_jset_str(pstOut, "stderr", (NULL != stRes.stStderr.pcData) ? stRes.stStderr.pcData : "");
  (void)dv_json_obj_set(pstOut, "outputs",
                        dv__hash_output_files(dv_json_obj_get(pstArgs, "output_files")));
  dv_spawn_res_free(&stRes);
  dv_sb_free(&stCanon);
  *ppstOut = pstOut;
  return (DM_TRUE == bPass) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
}
