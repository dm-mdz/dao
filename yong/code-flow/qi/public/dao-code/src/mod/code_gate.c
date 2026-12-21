/**
 ******************************************************************************
 * @file    code_gate.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 5：外部门禁调度与证据指纹汇总（dc_plat_spawn_sync + 64位 sha256）。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtoll */
#include <string.h> /* strcmp / strlen / memcpy / strchr / strstr / strncmp */

#define DC__GATE_DEFAULT_TIMEOUT_MS 60000u
#define DC__GATE_MAX_SUMMARY_BYTES 4096u
#define DC__GATE_MAX_CONFIG_BYTES ((size_t)1024u * 1024u)
#define DC__GATE_MAX_ARGV 64u

typedef struct
{
  const char *pcCwd;
  uint32 u32DefTimeoutMs;
  dc_sv_st *pstOutFiles;
} dc__gate_run_ctx_st;

static void dc__gate_trim_summary(dm_in const dc_sb_st *pstRaw, dm_out dc_sb_st *pstOut)
{
  size_t uLen = 0u;

  dc_sb_clear(pstOut);
  if ((NULL == pstRaw) || (NULL == pstRaw->pcData) || (0u == pstRaw->uLen))
  {
    return;
  }
  uLen = pstRaw->uLen;
  while ((uLen > 0u) &&
         (('\n' == pstRaw->pcData[uLen - 1u]) || ('\r' == pstRaw->pcData[uLen - 1u])))
  {
    uLen--;
  }
  if (uLen > DC__GATE_MAX_SUMMARY_BYTES)
  {
    uLen = DC__GATE_MAX_SUMMARY_BYTES;
  }
  (void)dc_sb_append_n(pstOut, pstRaw->pcData, uLen);
  return;
}

static dc_err_code_et dc__gate_collect_outputs(dm_in const dc_json_st *pstArr,
                                               dm_io dc_sv_st *pstOutFiles)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DC_JSON_ARR != pstArr->eType))
  {
    return DC_ERR_OK;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dc_json_st *pstItem = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstItem) && (DC_JSON_STR == pstItem->eType) && (pstItem->u.stStr.uLen > 0u))
    {
      if (DM_FALSE == dc_sv_contains(pstOutFiles, pstItem->u.stStr.pcData))
      {
        dc_err_code_et eRc = dc_sv_push(pstOutFiles, pstItem->u.stStr.pcData);
        if (DC_ERR_OK != eRc)
        {
          return eRc;
        }
      }
    }
  }
  return DC_ERR_OK;
}

static dc_err_code_et dc__gate_resolve_path(dm_in const char *pcBaseCwd, dm_in const char *pcPath,
                                            dm_out dc_sb_st *pstOut)
{
  dc_sb_clear(pstOut);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DC_ERR_ARGS;
  }
  if ((DM_TRUE == dc_plat_path_is_abs(pcPath)) || (NULL == pcBaseCwd) || ('\0' == pcBaseCwd[0]))
  {
    return dc_sb_append(pstOut, pcPath);
  }
  return dc_plat_path_join(pstOut, pcBaseCwd, pcPath);
}

static dc_err_code_et dc__gate_spawn_argv(dm_in const dc_json_st *pstArgvArr,
                                          dm_in const char *pcCwd, dm_in uint32 u32TimeoutMs,
                                          dm_out dc_spawn_res_st *pstRes,
                                          dm_out dc_error_st *pstErr)
{
  const char *apcArgv[DC__GATE_MAX_ARGV + 1u];
  dc_spawn_cfg_st stCfg;
  size_t uIdx = 0u;
  int iRc = 0;

  if ((NULL == pstArgvArr) || (DC_JSON_ARR != pstArgvArr->eType) ||
      (0u == pstArgvArr->u.stArr.uLen) || (pstArgvArr->u.stArr.uLen > DC__GATE_MAX_ARGV))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "gate argv must be a non-empty string array (<= 64)");
  }
  for (uIdx = 0u; uIdx < pstArgvArr->u.stArr.uLen; uIdx++)
  {
    const dc_json_st *pstEl = pstArgvArr->u.stArr.ppstItems[uIdx];
    if ((NULL == pstEl) || (DC_JSON_STR != pstEl->eType))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "gate argv element %zu must be a string", uIdx);
    }
    apcArgv[uIdx] = pstEl->u.stStr.pcData;
  }
  apcArgv[pstArgvArr->u.stArr.uLen] = NULL;
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = apcArgv[0];
  stCfg.ppcArgv = apcArgv;
  stCfg.pcCwd = pcCwd;
  stCfg.u32TimeoutMs = u32TimeoutMs;
  stCfg.uMaxOutBytes = 65536u;
  iRc = dc_plat_spawn_sync(&stCfg, pstRes);
  if (DM_OK != iRc)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to spawn gate command: %s", apcArgv[0]);
  }
  return DC_ERR_OK;
}

static dc_err_code_et dc__gate_run_one(dm_in const dc__gate_run_ctx_st *pstRC,
                                       dm_in const dc_json_st *pstItem, dm_in size_t uIdx,
                                       dm_out dc_json_st **ppstEntryOut, dm_out dc_error_st *pstErr)
{
  char acDefName[32];
  const char *pcName = acDefName;
  const char *pcCmd = NULL;
  const char *pcCwd = pstRC->pcCwd;
  const dc_json_st *pstArgv = NULL;
  uint32 u32Timeout = pstRC->u32DefTimeoutMs;
  dc_spawn_res_st stRes;
  dc_sb_st stOutSum;
  dc_sb_st stErrSum;
  int64 i64T0 = 0;
  int64 i64Dur = 0;
  bool_t bPass = DM_FALSE;
  dc_err_code_et eRc = DC_ERR_OK;
  dc_json_st *pstObj = NULL;

  (void)snprintf(acDefName, sizeof(acDefName), "gate-%zu", uIdx + 1u);
  memset(&stRes, 0, sizeof(stRes));
  if (DC_JSON_STR == pstItem->eType)
  {
    pcCmd = pstItem->u.stStr.pcData;
  }
  else if (DC_JSON_OBJ == pstItem->eType)
  {
    const char *pcN = dc_jget_str(pstItem, "name");
    const char *pcLocalCwd = dc_jget_str(pstItem, "cwd");
    int64 i64To = dc_jget_int(pstItem, "timeout_ms", (int64)u32Timeout);
    if ((NULL != pcN) && ('\0' != pcN[0]))
    {
      pcName = pcN;
    }
    if ((NULL != pcLocalCwd) && ('\0' != pcLocalCwd[0]))
    {
      pcCwd = pcLocalCwd;
    }
    if (i64To > 0)
    {
      u32Timeout = (uint32)i64To;
    }
    pstArgv = dc_json_obj_get(pstItem, "argv");
    pcCmd = dc_jget_str(pstItem, "cmd");
    eRc = dc__gate_collect_outputs(dc_json_obj_get(pstItem, "output_files"), pstRC->pstOutFiles);
    if (DC_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  else
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "gate entry %zu must be string or object", uIdx);
  }

  i64T0 = dc_plat_now_ms();
  if (NULL != pstArgv)
  {
    eRc = dc__gate_spawn_argv(pstArgv, pcCwd, u32Timeout, &stRes, pstErr);
  }
  else if ((NULL != pcCmd) && ('\0' != pcCmd[0]))
  {
    if (DM_OK != dc_plat_spawn_shell_sync(pcCmd, pcCwd, u32Timeout, &stRes))
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "failed to spawn shell gate: %s", pcName);
    }
  }
  else
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "gate '%s' requires non-empty cmd or argv", pcName);
  }
  i64Dur = dc_plat_now_ms() - i64T0;
  if (i64Dur < 0)
  {
    i64Dur = 0;
  }
  if (DC_ERR_OK != eRc)
  {
    dc_spawn_res_free(&stRes);
    return eRc;
  }

  bPass = ((0 == stRes.i64ExitCode) && (0 == stRes.iTermSignal) && (DM_FALSE == stRes.bTimedOut))
              ? DM_TRUE
              : DM_FALSE;
  dc_sb_init(&stOutSum);
  dc_sb_init(&stErrSum);
  dc__gate_trim_summary(&stRes.stStdout, &stOutSum);
  dc__gate_trim_summary(&stRes.stStderr, &stErrSum);

  pstObj = dc_json_new_obj();
  if (NULL == pstObj)
  {
    eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory building gate result");
  }
  else
  {
    const dc_jpack_field_st astF[] = {
        DC_JP_S("name", pcName),
        DC_JP_B("pass", bPass),
        DC_JP_I("exit_code", stRes.i64ExitCode),
        DC_JP_B("timed_out", stRes.bTimedOut),
        DC_JP_I("term_signal", (int64)stRes.iTermSignal),
        DC_JP_I("duration_ms", i64Dur),
        DC_JP_S("stdout", (NULL != stOutSum.pcData) ? stOutSum.pcData : ""),
        DC_JP_S("stderr", (NULL != stErrSum.pcData) ? stErrSum.pcData : ""),
    };
    eRc = dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  }
  dc_sb_free(&stOutSum);
  dc_sb_free(&stErrSum);
  dc_spawn_res_free(&stRes);
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstObj);
    return eRc;
  }
  *ppstEntryOut = pstObj;
  return DC_ERR_OK;
}

static dc_err_code_et dc__gate_hash_outputs(dm_in const char *pcBaseCwd,
                                            dm_in const dc_sv_st *pstOutFiles,
                                            dm_out dc_json_st **ppstArrOut, dm_io bool_t *pbAllOk)
{
  dc_json_st *pstArr = dc_json_new_arr();
  dc_sb_st stFull;
  size_t uIdx = 0u;

  if (NULL == pstArr)
  {
    return DC_ERR_IO;
  }
  dc_sb_init(&stFull);
  for (uIdx = 0u; uIdx < pstOutFiles->uLen; uIdx++)
  {
    const char *pcRaw = pstOutFiles->ppcItems[uIdx];
    char acHex[65];
    char acSha12[13];
    uint64 u64Sz = 0u;
    bool_t bExists = DM_FALSE;
    dc_json_st *pstItem = dc_json_new_obj();

    if (NULL == pstItem)
    {
      dc_sb_free(&stFull);
      dc_json_free(pstArr);
      return DC_ERR_IO;
    }
    memset(acHex, 0, sizeof(acHex));
    memset(acSha12, 0, sizeof(acSha12));
    if (DC_ERR_OK == dc__gate_resolve_path(pcBaseCwd, pcRaw, &stFull))
    {
      if ((DM_TRUE == dc_plat_path_is_file(stFull.pcData)) &&
          (DC_ERR_OK == dc_plat_sha256_file_hex(stFull.pcData, acHex)))
      {
        (void)dc_plat_file_size(stFull.pcData, &u64Sz);
        memcpy(acSha12, acHex, DC_SHA12_LEN);
        acSha12[DC_SHA12_LEN] = '\0';
        bExists = DM_TRUE;
      }
    }
    if (DM_FALSE == bExists)
    {
      *pbAllOk = DM_FALSE;
    }
    {
      const dc_jpack_field_st astF[] = {
          DC_JP_S("path", (NULL != stFull.pcData) ? stFull.pcData : pcRaw),
          DC_JP_B("exists", bExists),
          DC_JP_S("sha256", acHex),
          DC_JP_S("sha12", acSha12),
          DC_JP_I("bytes", (int64)u64Sz),
      };
      if ((DC_ERR_OK != dc_jpack(pstItem, astF, sizeof(astF) / sizeof(astF[0]))) ||
          (DC_ERR_OK != dc_json_arr_push(pstArr, pstItem)))
      {
        dc_json_free(pstItem);
        dc_sb_free(&stFull);
        dc_json_free(pstArr);
        return DC_ERR_IO;
      }
    }
  }
  dc_sb_free(&stFull);
  *ppstArrOut = pstArr;
  return DC_ERR_OK;
}

static dc_err_code_et dc__gate_load_config(dm_in const char *pcCfgPath,
                                           dm_out dc_json_st **ppstCfgOut,
                                           dm_out dc_error_st *pstErr)
{
  char *pcBuf = NULL;
  size_t uLen = 0u;
  int iRc = 0;
  dc_err_code_et eRc = DC_ERR_OK;

  *ppstCfgOut = NULL;
  iRc = dm_fs_read_file(pcCfgPath, DC__GATE_MAX_CONFIG_BYTES, &pcBuf, &uLen);
  if (DM_NOT_FOUND == iRc)
  {
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "gate config not found: %s", pcCfgPath);
  }
  if (DM_OK != iRc)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to read gate config: %s", pcCfgPath);
  }
  eRc = dc_json_parse(pcBuf, uLen, ppstCfgOut, pstErr);
  dm_free(pcBuf);
  if ((DC_ERR_OK == eRc) && ((NULL == *ppstCfgOut) || (DC_JSON_OBJ != (*ppstCfgOut)->eType)))
  {
    dc_json_free(*ppstCfgOut);
    *ppstCfgOut = NULL;
    return dc_err_set(pstErr, DC_ERR_ARGS, "gate config must be a JSON object");
  }
  return eRc;
}

static dc_err_code_et dc__gate_write_report(dm_in const char *pcReportOut,
                                            dm_in const dc_json_st *pstReport,
                                            dm_out dc_error_st *pstErr)
{
  dc_sb_st stBuf;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pcReportOut) || ('\0' == pcReportOut[0]))
  {
    return DC_ERR_OK;
  }
  dc_sb_init(&stBuf);
  eRc = dc_json_serialize(pstReport, DM_FALSE, &stBuf);
  if (DC_ERR_OK == eRc)
  {
    if (DM_OK != dm_fs_write_atomic(pcReportOut, stBuf.pcData, stBuf.uLen, 0644))
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "failed to write gate report: %s", pcReportOut);
    }
  }
  dc_sb_free(&stBuf);
  return eRc;
}

static bool_t dc__gate_valid_git_ref(dm_in const char *pcRef)
{
  const char *pcSlash = NULL;
  size_t uIdx = 0u;

  if ((NULL == pcRef) || ('\0' == pcRef[0]) || ('-' == pcRef[0]))
  {
    return DM_FALSE;
  }
  if (NULL != strstr(pcRef, ".."))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; '\0' != pcRef[uIdx]; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcRef[uIdx];
    if ((uCh <= 0x20u) || (0x7fu == uCh) || (':' == uCh) || ('*' == uCh) || ('?' == uCh) ||
        ('[' == uCh) || ('\\' == uCh) || ('~' == uCh) || ('^' == uCh))
    {
      return DM_FALSE;
    }
  }
  pcSlash = strchr(pcRef, '/');
  if (NULL != pcSlash)
  {
    if ((pcSlash == pcRef) || ('\0' == pcSlash[1]) || ('-' == pcSlash[1]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static dc_err_code_et dc__gate_run_git(dm_in const char *pcCwd, dm_in const char *const *ppcArgv,
                                       dm_in uint32 u32TimeoutMs, dm_out dc_spawn_res_st *pstRes,
                                       dm_out dc_error_st *pstErr)
{
  dc_spawn_cfg_st stCfg;

  memset(&stCfg, 0, sizeof(stCfg));
  memset(pstRes, 0, sizeof(*pstRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcCwd = ((NULL != pcCwd) && ('\0' != pcCwd[0])) ? pcCwd : NULL;
  stCfg.u32TimeoutMs = u32TimeoutMs;
  stCfg.uMaxOutBytes = 65536u;
  if (DM_OK != dc_plat_spawn_sync(&stCfg, pstRes))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to spawn git");
  }
  return DC_ERR_OK;
}

static dc_err_code_et dc__gate_git_rev_parse(dm_in const char *pcDir, dm_in const char *pcTarget,
                                             dm_in bool_t bEndOfOpts, dm_in uint32 u32TimeoutMs,
                                             dm_out dc_sb_st *pstShaOut,
                                             dm_out dc_sb_st *pstErrOut, dm_out int64 *pi64ExitOut,
                                             dm_out bool_t *pbTimedOut, dm_out int *piSigOut,
                                             dm_out dc_error_st *pstErr)
{
  dc_spawn_res_st stRes;
  dc_err_code_et eRc = DC_ERR_OK;

  if (DM_TRUE == bEndOfOpts)
  {
    const char *apcArgv[] = {"git",      "-C", pcDir, "rev-parse", "--verify", "--end-of-options",
                             pcTarget, NULL};
    eRc = dc__gate_run_git(NULL, apcArgv, u32TimeoutMs, &stRes, pstErr);
  }
  else
  {
    const char *apcArgv[] = {"git", "-C", pcDir, "rev-parse", "--verify", pcTarget, NULL};
    eRc = dc__gate_run_git(NULL, apcArgv, u32TimeoutMs, &stRes, pstErr);
  }
  if (DC_ERR_OK != eRc)
  {
    dc_spawn_res_free(&stRes);
    return eRc;
  }
  *pi64ExitOut = stRes.i64ExitCode;
  *pbTimedOut = stRes.bTimedOut;
  *piSigOut = stRes.iTermSignal;
  dc__gate_trim_summary(&stRes.stStdout, pstShaOut);
  dc__gate_trim_summary(&stRes.stStderr, pstErrOut);
  dc_spawn_res_free(&stRes);
  return DC_ERR_OK;
}

static dc_err_code_et dc__gate_fetch_remote_ref(dm_in const char *pcDir, dm_in const char *pcRef,
                                                dm_in uint32 u32TimeoutMs,
                                                dm_out dc_sb_st *pstErrOut,
                                                dm_out int64 *pi64ExitOut,
                                                dm_out bool_t *pbTimedOut, dm_out int *piSigOut,
                                                dm_out bool_t *pbFetchOk, dm_out dc_error_st *pstErr)
{
  const char *pcSlash = strchr(pcRef, '/');
  dc_sb_st stRemote;
  dc_spawn_res_st stRes;
  dc_err_code_et eRc = DC_ERR_OK;

  *pbFetchOk = DM_TRUE;
  if (NULL == pcSlash)
  {
    return DC_ERR_OK;
  }
  dc_sb_init(&stRemote);
  eRc = dc_sb_append_n(&stRemote, pcRef, (size_t)(pcSlash - pcRef));
  if (DC_ERR_OK == eRc)
  {
    const char *apcArgv[] = {"git", "-C", pcDir, "fetch", "--", stRemote.pcData, pcSlash + 1, NULL};
    eRc = dc__gate_run_git(NULL, apcArgv, u32TimeoutMs, &stRes, pstErr);
    if (DC_ERR_OK == eRc)
    {
      *pi64ExitOut = stRes.i64ExitCode;
      *pbTimedOut = stRes.bTimedOut;
      *piSigOut = stRes.iTermSignal;
      if ((0 != stRes.i64ExitCode) || (DM_TRUE == stRes.bTimedOut) || (0 != stRes.iTermSignal))
      {
        dc_sb_st stTrim;
        dc_sb_init(&stTrim);
        dc__gate_trim_summary(&stRes.stStderr, &stTrim);
        (void)dc_sb_appendf(pstErrOut, "git fetch failed for %s: %s", pcRef,
                            (NULL != stTrim.pcData) ? stTrim.pcData : "");
        dc_sb_free(&stTrim);
        *pbFetchOk = DM_FALSE;
      }
    }
    dc_spawn_res_free(&stRes);
  }
  dc_sb_free(&stRemote);
  return eRc;
}

static int64 dc__gate_count_behind(dm_in const char *pcDir, dm_in const char *pcRef,
                                   dm_in uint32 u32TimeoutMs)
{
  dc_sb_st stRange;
  dc_spawn_res_st stCnt;
  dc_error_st stIgn;
  int64 i64Behind = -1;

  dc_sb_init(&stRange);
  dc_err_clear(&stIgn);
  (void)dc_sb_appendf(&stRange, "HEAD..%s", pcRef);
  {
    const char *apcCnt[] = {"git", "-C", pcDir, "rev-list", "--count", stRange.pcData, NULL};
    if ((DC_ERR_OK == dc__gate_run_git(NULL, apcCnt, u32TimeoutMs, &stCnt, &stIgn)) &&
        (0 == stCnt.i64ExitCode) && (NULL != stCnt.stStdout.pcData) &&
        ('\0' != stCnt.stStdout.pcData[0]))
    {
      char *pcEnd = NULL;
      long long llVal = strtoll(stCnt.stStdout.pcData, &pcEnd, 10);
      if ((pcEnd != stCnt.stStdout.pcData) && (llVal >= 0))
      {
        i64Behind = (int64)llVal;
      }
    }
    dc_spawn_res_free(&stCnt);
  }
  dc_sb_free(&stRange);
  return i64Behind;
}

static dc_err_code_et dc__gate_build_ancestor_obj(
    dm_in const char *pcRef, dm_in bool_t bPass, dm_in int64 i64ExitCode, dm_in bool_t bTimedOut,
    dm_in int iTermSig, dm_in int64 i64Dur, dm_in const dc_sb_st *pstOut,
    dm_in const dc_sb_st *pstErrSb, dm_in const dc_sb_st *pstAncSha,
    dm_in const dc_sb_st *pstHeadSha, dm_in bool_t bIsAnc, dm_in int64 i64Behind,
    dm_out dc_json_st **ppstObjOut, dm_out dc_error_st *pstErr)
{
  dc_json_st *pstObj = dc_json_new_obj();
  dc_err_code_et eRc = DC_ERR_OK;

  if (NULL == pstObj)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory building git-ancestor gate");
  }
  {
    const dc_jpack_field_st astF[] = {
        DC_JP_S("name", "git-ancestor"),
        DC_JP_B("pass", bPass),
        DC_JP_I("exit_code", i64ExitCode),
        DC_JP_B("timed_out", bTimedOut),
        DC_JP_I("term_signal", (int64)iTermSig),
        DC_JP_I("duration_ms", (i64Dur < 0) ? 0 : i64Dur),
        DC_JP_S("stdout", (NULL != pstOut->pcData) ? pstOut->pcData : ""),
        DC_JP_S("stderr", (NULL != pstErrSb->pcData) ? pstErrSb->pcData : ""),
        DC_JP_S("ancestor_ref", pcRef),
        DC_JP_S("ancestor_sha", (NULL != pstAncSha->pcData) ? pstAncSha->pcData : ""),
        DC_JP_S("head_sha", (NULL != pstHeadSha->pcData) ? pstHeadSha->pcData : ""),
        DC_JP_B("is_ancestor", bIsAnc),
        DC_JP_I("behind_count", i64Behind),
    };
    eRc = dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  }
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstObj);
    return eRc;
  }
  *ppstObjOut = pstObj;
  return DC_ERR_OK;
}

static dc_err_code_et dc__gate_check_ancestor(dm_in const char *pcCwd, dm_in const char *pcRef,
                                              dm_in bool_t bFetchRemote, dm_in uint32 u32TimeoutMs,
                                              dm_out dc_json_st **ppstEntryOut,
                                              dm_out dc_error_st *pstErr)
{
  const char *pcDir = ((NULL != pcCwd) && ('\0' != pcCwd[0])) ? pcCwd : ".";
  int64 i64T0 = dc_plat_now_ms();
  int64 i64ExitCode = 1;
  int64 i64Behind = 0;
  int iTermSig = 0;
  bool_t bTimedOut = DM_FALSE;
  bool_t bPass = DM_FALSE;
  bool_t bIsAnc = DM_FALSE;
  bool_t bStepOk = DM_TRUE;
  dc_sb_st stHeadSha;
  dc_sb_st stAncSha;
  dc_sb_st stStdOut;
  dc_sb_st stStdErr;
  dc_sb_st stSubErr;
  dc_err_code_et eRc = DC_ERR_OK;

  if (DM_FALSE == dc__gate_valid_git_ref(pcRef))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid require_ancestor git ref: %s",
                      (NULL != pcRef) ? pcRef : "");
  }
  dc_sb_init(&stHeadSha);
  dc_sb_init(&stAncSha);
  dc_sb_init(&stStdOut);
  dc_sb_init(&stStdErr);
  dc_sb_init(&stSubErr);

  if (DM_TRUE == bFetchRemote)
  {
    eRc = dc__gate_fetch_remote_ref(pcDir, pcRef, u32TimeoutMs, &stStdErr, &i64ExitCode, &bTimedOut,
                                    &iTermSig, &bStepOk, pstErr);
  }
  if ((DC_ERR_OK == eRc) && (DM_TRUE == bStepOk))
  {
    eRc = dc__gate_git_rev_parse(pcDir, "HEAD", DM_FALSE, u32TimeoutMs, &stHeadSha, &stSubErr,
                                 &i64ExitCode, &bTimedOut, &iTermSig, pstErr);
    if ((DC_ERR_OK == eRc) &&
        ((0 != i64ExitCode) || (DM_TRUE == bTimedOut) || (0 != iTermSig) || (0u == stHeadSha.uLen)))
    {
      (void)dc_sb_appendf(&stStdErr, "git rev-parse HEAD failed: %s",
                          (NULL != stSubErr.pcData) ? stSubErr.pcData : "");
      bStepOk = DM_FALSE;
    }
  }
  if ((DC_ERR_OK == eRc) && (DM_TRUE == bStepOk))
  {
    eRc = dc__gate_git_rev_parse(pcDir, pcRef, DM_TRUE, u32TimeoutMs, &stAncSha, &stSubErr,
                                 &i64ExitCode, &bTimedOut, &iTermSig, pstErr);
    if ((DC_ERR_OK == eRc) &&
        ((0 != i64ExitCode) || (DM_TRUE == bTimedOut) || (0 != iTermSig) || (0u == stAncSha.uLen)))
    {
      (void)dc_sb_appendf(&stStdErr, "git rev-parse %s failed: %s", pcRef,
                          (NULL != stSubErr.pcData) ? stSubErr.pcData : "");
      bStepOk = DM_FALSE;
    }
  }
  if ((DC_ERR_OK == eRc) && (DM_TRUE == bStepOk))
  {
    dc_spawn_res_st stRes;
    const char *apcMb[] = {"git", "-C", pcDir, "merge-base", "--is-ancestor", pcRef, "HEAD", NULL};
    eRc = dc__gate_run_git(NULL, apcMb, u32TimeoutMs, &stRes, pstErr);
    if (DC_ERR_OK == eRc)
    {
      i64ExitCode = stRes.i64ExitCode;
      bTimedOut = stRes.bTimedOut;
      iTermSig = stRes.iTermSignal;
      if ((0 == i64ExitCode) && (0 == iTermSig) && (DM_FALSE == bTimedOut))
      {
        bPass = DM_TRUE;
        bIsAnc = DM_TRUE;
        (void)dc_sb_appendf(&stStdOut, "HEAD includes ancestor %s (%s)", pcRef, stAncSha.pcData);
      }
      else if ((1 == i64ExitCode) && (0 == iTermSig) && (DM_FALSE == bTimedOut))
      {
        i64Behind = dc__gate_count_behind(pcDir, pcRef, u32TimeoutMs);
        (void)dc_sb_appendf(&stStdErr, "HEAD (%s) is missing ancestor %s (%s); behind_count=%lld",
                            stHeadSha.pcData, pcRef, stAncSha.pcData, (long long)i64Behind);
      }
      else
      {
        i64Behind = -1;
        dc__gate_trim_summary(&stRes.stStderr, &stStdErr);
      }
    }
    dc_spawn_res_free(&stRes);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__gate_build_ancestor_obj(pcRef, bPass, i64ExitCode, bTimedOut, iTermSig,
                                      dc_plat_now_ms() - i64T0, &stStdOut, &stStdErr, &stAncSha,
                                      &stHeadSha, bIsAnc, i64Behind, ppstEntryOut, pstErr);
  }
  dc_sb_free(&stSubErr);
  dc_sb_free(&stStdErr);
  dc_sb_free(&stStdOut);
  dc_sb_free(&stAncSha);
  dc_sb_free(&stHeadSha);
  return eRc;
}

static void dc__gate_parse_worktrees_porcelain(dm_in const char *pcText, dm_out int64 *pi64Total,
                                               dm_out int64 *pi64NonBare,
                                               dm_out int64 *pi64Prunable)
{
  const char *pcCur = pcText;
  bool_t bInBlock = DM_FALSE;
  bool_t bBare = DM_FALSE;

  *pi64Total = 0;
  *pi64NonBare = 0;
  *pi64Prunable = 0;
  if (NULL == pcCur)
  {
    return;
  }
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    while ((uLen > 0u) && ('\r' == pcCur[uLen - 1u]))
    {
      uLen--;
    }
    if (0u == uLen)
    {
      if (DM_TRUE == bInBlock)
      {
        if (DM_FALSE == bBare)
        {
          (*pi64NonBare)++;
        }
        bInBlock = DM_FALSE;
        bBare = DM_FALSE;
      }
    }
    else if ((uLen >= 9u) && (0 == strncmp(pcCur, "worktree ", 9u)))
    {
      if ((DM_TRUE == bInBlock) && (DM_FALSE == bBare))
      {
        (*pi64NonBare)++;
      }
      bInBlock = DM_TRUE;
      bBare = DM_FALSE;
      (*pi64Total)++;
    }
    else if ((DM_TRUE == bInBlock) && (4u == uLen) && (0 == strncmp(pcCur, "bare", 4u)))
    {
      bBare = DM_TRUE;
    }
    else if ((DM_TRUE == bInBlock) && (uLen >= 8u) && (0 == strncmp(pcCur, "prunable", 8u)))
    {
      (*pi64Prunable)++;
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  if ((DM_TRUE == bInBlock) && (DM_FALSE == bBare))
  {
    (*pi64NonBare)++;
  }
  return;
}

static dc_err_code_et dc__gate_check_worktrees(dm_in const char *pcCwd,
                                               dm_in int64 i64MaxWorktrees,
                                               dm_in uint32 u32TimeoutMs,
                                               dm_out dc_json_st **ppstEntryOut,
                                               dm_out dc_error_st *pstErr)
{
  const char *pcDir = ((NULL != pcCwd) && ('\0' != pcCwd[0])) ? pcCwd : ".";
  const char *apcArgv[] = {"git", "-C", pcDir, "worktree", "list", "--porcelain", NULL};
  int64 i64T0 = dc_plat_now_ms();
  int64 i64Total = 0;
  int64 i64NonBare = 0;
  int64 i64Prunable = 0;
  int64 i64ExitCode = 1;
  int iTermSig = 0;
  bool_t bTimedOut = DM_FALSE;
  bool_t bPass = DM_FALSE;
  dc_spawn_res_st stRes;
  dc_sb_st stStdOut;
  dc_sb_st stStdErr;
  dc_json_st *pstObj = NULL;
  dc_err_code_et eRc = DC_ERR_OK;

  if (i64MaxWorktrees < 1)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "max_worktrees must be an integer >= 1");
  }
  dc_sb_init(&stStdOut);
  dc_sb_init(&stStdErr);
  eRc = dc__gate_run_git(NULL, apcArgv, u32TimeoutMs, &stRes, pstErr);
  if (DC_ERR_OK == eRc)
  {
    i64ExitCode = stRes.i64ExitCode;
    bTimedOut = stRes.bTimedOut;
    iTermSig = stRes.iTermSignal;
    if ((0 == i64ExitCode) && (0 == iTermSig) && (DM_FALSE == bTimedOut))
    {
      dc__gate_parse_worktrees_porcelain(stRes.stStdout.pcData, &i64Total, &i64NonBare,
                                         &i64Prunable);
      if ((i64NonBare <= i64MaxWorktrees) && (0 == i64Prunable))
      {
        bPass = DM_TRUE;
        (void)dc_sb_appendf(&stStdOut, "worktrees ok: non_bare=%lld <= max=%lld, prunable=0",
                            (long long)i64NonBare, (long long)i64MaxWorktrees);
      }
      else
      {
        i64ExitCode = 1;
        if (i64NonBare > i64MaxWorktrees)
        {
          (void)dc_sb_appendf(&stStdErr, "worktree_non_bare=%lld > max_worktrees=%lld",
                              (long long)i64NonBare, (long long)i64MaxWorktrees);
        }
        if (i64Prunable > 0)
        {
          if (stStdErr.uLen > 0u)
          {
            (void)dc_sb_append(&stStdErr, "; ");
          }
          (void)dc_sb_appendf(&stStdErr, "worktree_prunable=%lld; run git worktree prune",
                              (long long)i64Prunable);
        }
      }
    }
    else
    {
      dc__gate_trim_summary(&stRes.stStderr, &stStdErr);
    }
  }
  dc_spawn_res_free(&stRes);
  if (DC_ERR_OK == eRc)
  {
    int64 i64Dur = dc_plat_now_ms() - i64T0;
    pstObj = dc_json_new_obj();
    if (NULL == pstObj)
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory building git-worktree-quota gate");
    }
    else
    {
      const dc_jpack_field_st astF[] = {
          DC_JP_S("name", "git-worktree-quota"),
          DC_JP_B("pass", bPass),
          DC_JP_I("exit_code", i64ExitCode),
          DC_JP_B("timed_out", bTimedOut),
          DC_JP_I("term_signal", (int64)iTermSig),
          DC_JP_I("duration_ms", (i64Dur < 0) ? 0 : i64Dur),
          DC_JP_S("stdout", (NULL != stStdOut.pcData) ? stStdOut.pcData : ""),
          DC_JP_S("stderr", (NULL != stStdErr.pcData) ? stStdErr.pcData : ""),
          DC_JP_I("max_worktrees", i64MaxWorktrees),
          DC_JP_I("worktree_total", i64Total),
          DC_JP_I("worktree_non_bare", i64NonBare),
          DC_JP_I("worktree_prunable", i64Prunable),
      };
      eRc = dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
    }
  }
  dc_sb_free(&stStdErr);
  dc_sb_free(&stStdOut);
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstObj);
    return eRc;
  }
  *ppstEntryOut = pstObj;
  return DC_ERR_OK;
}

static dc_err_code_et dc__gate_record_entry(dm_io dc_json_st *pstGatesArr,
                                            dm_in dc_json_st *pstEntry, dm_io int64 *pi64Passed,
                                            dm_io int64 *pi64Failed, dm_io bool_t *pbAllPass,
                                            dm_out dc_error_st *pstErr)
{
  if (DM_TRUE == dc_jget_bool(pstEntry, "pass", DM_FALSE))
  {
    (*pi64Passed)++;
  }
  else
  {
    (*pi64Failed)++;
    *pbAllPass = DM_FALSE;
  }
  if (DC_ERR_OK != dc_json_arr_push(pstGatesArr, pstEntry))
  {
    dc_json_free(pstEntry);
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory appending gate entry");
  }
  return DC_ERR_OK;
}

typedef struct
{
  const char *pcCwd;
  const char *pcReportOut;
  const char *pcReqAnc;
  const dc_json_st *pstList;
  int64 i64TimeoutArg;
  int64 i64MaxWt;
  bool_t bFetchRemote;
  bool_t bHasMaxWt;
} dc__gate_verify_opts_st;

static dc_err_code_et dc__gate_resolve_verify_opts(dm_in const dc_json_st *pstArgs,
                                                   dm_out dc__gate_verify_opts_st *pstO,
                                                   dm_out dc_json_st **ppstCfgDoc,
                                                   dm_io dc_sv_st *pstOutFiles,
                                                   dm_out dc_error_st *pstErr)
{
  const char *pcCfgArg = dc_jget_str(pstArgs, "config");
  const dc_json_st *pstCliReqAnc = dc_json_obj_get(pstArgs, "require_ancestor");
  const dc_json_st *pstCliFetch = dc_json_obj_get(pstArgs, "fetch_remote");
  const dc_json_st *pstCliMaxWt = dc_json_obj_get(pstArgs, "max_worktrees");
  bool_t bHasCliGitGuards = DM_FALSE;
  bool_t bHasGitGuards = DM_FALSE;
  dc_sb_st stDefCfg;
  dc_err_code_et eRc = DC_ERR_OK;

  memset(pstO, 0, sizeof(*pstO));
  *ppstCfgDoc = NULL;
  dc_sb_init(&stDefCfg);
  pstO->pcCwd = dc_jget_str(pstArgs, "cwd");
  pstO->pcReportOut = dc_jget_str(pstArgs, "report_out");
  pstO->i64TimeoutArg = dc_jget_int(pstArgs, "timeout_ms", (int64)DC__GATE_DEFAULT_TIMEOUT_MS);
  pstO->pstList = dc_json_obj_get(pstArgs, "commands");
  if (NULL == pstO->pstList)
  {
    pstO->pstList = dc_json_obj_get(pstArgs, "gates");
  }
  pstO->pcReqAnc = dc_jget_str(pstArgs, "require_ancestor");
  pstO->bFetchRemote = dc_jget_bool(pstArgs, "fetch_remote", DM_FALSE);
  pstO->bHasMaxWt = (NULL != pstCliMaxWt) ? DM_TRUE : DM_FALSE;
  pstO->i64MaxWt = dc_jget_int(pstArgs, "max_worktrees", 0);

  if ((NULL != pstCliReqAnc) && ((NULL == pstO->pcReqAnc) || ('\0' == pstO->pcReqAnc[0])))
  {
    eRc = dc_err_set(pstErr, DC_ERR_ARGS, "require_ancestor must be a non-empty git ref");
  }
  if ((DC_ERR_OK == eRc) && (DM_TRUE == pstO->bHasMaxWt) &&
      ((DC_JSON_INT != pstCliMaxWt->eType) || (pstO->i64MaxWt < 1)))
  {
    eRc = dc_err_set(pstErr, DC_ERR_ARGS, "max_worktrees must be an integer >= 1");
  }
  bHasCliGitGuards =
      (((NULL != pstO->pcReqAnc) && ('\0' != pstO->pcReqAnc[0])) || (DM_TRUE == pstO->bHasMaxWt))
          ? DM_TRUE
          : DM_FALSE;
  if (DC_ERR_OK == eRc)
  {
    if ((NULL != pcCfgArg) && ('\0' != pcCfgArg[0]))
    {
      eRc = dc__gate_load_config(pcCfgArg, ppstCfgDoc, pstErr);
    }
    else if ((NULL == pstO->pstList) && (DM_FALSE == bHasCliGitGuards))
    {
      const char *pcBase = ((NULL != pstO->pcCwd) && ('\0' != pstO->pcCwd[0])) ? pstO->pcCwd : ".";
      (void)dc_plat_path_join(&stDefCfg, pcBase, ".dao-code-gates.json");
      eRc = dc__gate_load_config(stDefCfg.pcData, ppstCfgDoc, pstErr);
    }
  }
  if ((DC_ERR_OK == eRc) && (NULL != *ppstCfgDoc))
  {
    const dc_json_st *pstCfg = *ppstCfgDoc;
    if ((NULL == pstO->pcCwd) || ('\0' == pstO->pcCwd[0]))
    {
      pstO->pcCwd = dc_jget_str(pstCfg, "cwd");
    }
    if (NULL == dc_json_obj_get(pstArgs, "timeout_ms"))
    {
      pstO->i64TimeoutArg = dc_jget_int(pstCfg, "timeout_ms", pstO->i64TimeoutArg);
    }
    if ((NULL == pstO->pcReqAnc) || ('\0' == pstO->pcReqAnc[0]))
    {
      pstO->pcReqAnc = dc_jget_str(pstCfg, "require_ancestor");
    }
    if (NULL == pstCliFetch)
    {
      pstO->bFetchRemote = dc_jget_bool(pstCfg, "fetch_remote", pstO->bFetchRemote);
    }
    if (DM_FALSE == pstO->bHasMaxWt)
    {
      const dc_json_st *pstCfgMaxWt = dc_json_obj_get(pstCfg, "max_worktrees");
      if (NULL != pstCfgMaxWt)
      {
        pstO->i64MaxWt = dc_jget_int(pstCfg, "max_worktrees", 0);
        if ((DC_JSON_INT != pstCfgMaxWt->eType) || (pstO->i64MaxWt < 1))
        {
          eRc = dc_err_set(pstErr, DC_ERR_ARGS, "config max_worktrees must be an integer >= 1");
        }
        else
        {
          pstO->bHasMaxWt = DM_TRUE;
        }
      }
    }
    if ((DC_ERR_OK == eRc) && (NULL == pstO->pstList))
    {
      pstO->pstList = dc_json_obj_get(pstCfg, "gates");
      if (NULL == pstO->pstList)
      {
        pstO->pstList = dc_json_obj_get(pstCfg, "commands");
      }
    }
    if (DC_ERR_OK == eRc)
    {
      eRc = dc__gate_collect_outputs(dc_json_obj_get(pstCfg, "output_files"), pstOutFiles);
    }
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__gate_collect_outputs(dc_json_obj_get(pstArgs, "output_files"), pstOutFiles);
  }
  bHasGitGuards =
      (((NULL != pstO->pcReqAnc) && ('\0' != pstO->pcReqAnc[0])) || (DM_TRUE == pstO->bHasMaxWt))
          ? DM_TRUE
          : DM_FALSE;
  if ((DC_ERR_OK == eRc) && (NULL != pstO->pstList) && (DC_JSON_ARR != pstO->pstList->eType))
  {
    eRc = dc_err_set(pstErr, DC_ERR_ARGS, "commands/gates must be a JSON array");
  }
  if ((DC_ERR_OK == eRc) && (DM_FALSE == bHasGitGuards) && (NULL == pstO->pstList))
  {
    eRc = dc_err_set(pstErr, DC_ERR_ARGS,
                     "verify requires commands/gates array, git guards, or config file");
  }
  dc_sb_free(&stDefCfg);
  return eRc;
}

static dc_err_code_et dc__gate_verify(dm_in const dc_json_st *pstArgs, dm_out dc_json_st **ppstOut,
                                      dm_out dc_error_st *pstErr)
{
  dc__gate_verify_opts_st stO;
  dc_json_st *pstCfgDoc = NULL;
  dc_json_st *pstGatesArr = NULL;
  dc_json_st *pstOutputsArr = NULL;
  dc_json_st *pstOut = NULL;
  dc_sv_st stOutFiles;
  dc__gate_run_ctx_st stRC;
  int64 i64T0 = dc_plat_now_ms();
  int64 i64Passed = 0;
  int64 i64Failed = 0;
  bool_t bAllPass = DM_TRUE;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sv_init(&stOutFiles);
  eRc = dc__gate_resolve_verify_opts(pstArgs, &stO, &pstCfgDoc, &stOutFiles, pstErr);
  if (DC_ERR_OK == eRc)
  {
    pstGatesArr = dc_json_new_arr();
    stRC.pcCwd = ((NULL != stO.pcCwd) && ('\0' != stO.pcCwd[0])) ? stO.pcCwd : NULL;
    stRC.u32DefTimeoutMs =
        (stO.i64TimeoutArg > 0) ? (uint32)stO.i64TimeoutArg : DC__GATE_DEFAULT_TIMEOUT_MS;
    stRC.pstOutFiles = &stOutFiles;
    if (NULL == pstGatesArr)
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating gates array");
    }
  }
  if ((DC_ERR_OK == eRc) && (NULL != stO.pcReqAnc) && ('\0' != stO.pcReqAnc[0]))
  {
    dc_json_st *pstEntry = NULL;
    eRc = dc__gate_check_ancestor(stRC.pcCwd, stO.pcReqAnc, stO.bFetchRemote, stRC.u32DefTimeoutMs,
                                  &pstEntry, pstErr);
    if (DC_ERR_OK == eRc)
    {
      eRc = dc__gate_record_entry(pstGatesArr, pstEntry, &i64Passed, &i64Failed, &bAllPass, pstErr);
    }
  }
  if ((DC_ERR_OK == eRc) && (DM_TRUE == stO.bHasMaxWt))
  {
    dc_json_st *pstEntry = NULL;
    eRc = dc__gate_check_worktrees(stRC.pcCwd, stO.i64MaxWt, stRC.u32DefTimeoutMs, &pstEntry,
                                   pstErr);
    if (DC_ERR_OK == eRc)
    {
      eRc = dc__gate_record_entry(pstGatesArr, pstEntry, &i64Passed, &i64Failed, &bAllPass, pstErr);
    }
  }
  for (uIdx = 0u; (DC_ERR_OK == eRc) && (NULL != stO.pstList) && (uIdx < stO.pstList->u.stArr.uLen);
       uIdx++)
  {
    dc_json_st *pstEntry = NULL;
    eRc = dc__gate_run_one(&stRC, stO.pstList->u.stArr.ppstItems[uIdx], uIdx, &pstEntry, pstErr);
    if (DC_ERR_OK == eRc)
    {
      eRc = dc__gate_record_entry(pstGatesArr, pstEntry, &i64Passed, &i64Failed, &bAllPass, pstErr);
    }
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__gate_hash_outputs(stRC.pcCwd, &stOutFiles, &pstOutputsArr, &bAllPass);
  }
  if (DC_ERR_OK == eRc)
  {
    int64 i64TotalDur = dc_plat_now_ms() - i64T0;
    pstOut = dc_json_new_obj();
    if (NULL == pstOut)
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating verify output");
    }
    else
    {
      const dc_jpack_field_st astOut[] = {
          DC_JP_B("ok", DM_TRUE),
          DC_JP_B("pass", bAllPass),
          DC_JP_I("passed", i64Passed),
          DC_JP_I("failed", i64Failed),
          DC_JP_I("total", i64Passed + i64Failed),
          DC_JP_I("duration_ms", (i64TotalDur < 0) ? 0 : i64TotalDur),
          DC_JP_J("gates", pstGatesArr),
          DC_JP_J("outputs", pstOutputsArr),
          DC_JP_OS("report_out", stO.pcReportOut),
      };
      pstGatesArr = NULL;
      pstOutputsArr = NULL;
      eRc = dc_jpack(pstOut, astOut, sizeof(astOut) / sizeof(astOut[0]));
    }
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__gate_write_report(stO.pcReportOut, pstOut, pstErr);
  }
  dc_json_free(pstGatesArr);
  dc_json_free(pstOutputsArr);
  dc_json_free(pstCfgDoc);
  dc_sv_free(&stOutFiles);
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstOut);
    return eRc;
  }
  *ppstOut = pstOut;
  return DC_ERR_OK;
}

dc_err_code_et dc_mod_gate_dispatch(dm_in const dc_exec_ctx_st *pstExec, dm_in const char *pcAction,
                                    dm_in const dc_json_st *pstArgs, dm_out dc_json_st **ppstOut,
                                    dm_out dc_error_st *pstErr)
{
  (void)pstExec;
  if ((0 == strcmp(pcAction, "verify")) || (0 == strcmp(pcAction, "gate.verify")))
  {
    return dc__gate_verify(pstArgs, ppstOut, pstErr);
  }
  return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "unknown gate action: %s", pcAction);
}
