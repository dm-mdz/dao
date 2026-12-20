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
#include <string.h> /* strcmp / strlen / memcpy */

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

static dc_err_code_et dc__gate_verify(dm_in const dc_json_st *pstArgs, dm_out dc_json_st **ppstOut,
                                      dm_out dc_error_st *pstErr)
{
  const char *pcCfgArg = dc_jget_str(pstArgs, "config");
  const char *pcCwd = dc_jget_str(pstArgs, "cwd");
  const char *pcReportOut = dc_jget_str(pstArgs, "report_out");
  int64 i64TimeoutArg = dc_jget_int(pstArgs, "timeout_ms", (int64)DC__GATE_DEFAULT_TIMEOUT_MS);
  const dc_json_st *pstList = dc_json_obj_get(pstArgs, "commands");
  dc_json_st *pstCfgDoc = NULL;
  dc_json_st *pstGatesArr = NULL;
  dc_json_st *pstOutputsArr = NULL;
  dc_json_st *pstOut = NULL;
  dc_sv_st stOutFiles;
  dc_sb_st stDefCfg;
  dc__gate_run_ctx_st stRC;
  int64 i64T0 = dc_plat_now_ms();
  int64 i64Passed = 0;
  int64 i64Failed = 0;
  bool_t bAllPass = DM_TRUE;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sv_init(&stOutFiles);
  dc_sb_init(&stDefCfg);
  if (NULL == pstList)
  {
    pstList = dc_json_obj_get(pstArgs, "gates");
  }
  if ((NULL != pcCfgArg) && ('\0' != pcCfgArg[0]))
  {
    eRc = dc__gate_load_config(pcCfgArg, &pstCfgDoc, pstErr);
  }
  else if (NULL == pstList)
  {
    const char *pcBase = ((NULL != pcCwd) && ('\0' != pcCwd[0])) ? pcCwd : ".";
    (void)dc_plat_path_join(&stDefCfg, pcBase, ".dao-code-gates.json");
    eRc = dc__gate_load_config(stDefCfg.pcData, &pstCfgDoc, pstErr);
  }
  if ((DC_ERR_OK == eRc) && (NULL != pstCfgDoc))
  {
    if ((NULL == pcCwd) || ('\0' == pcCwd[0]))
    {
      pcCwd = dc_jget_str(pstCfgDoc, "cwd");
    }
    if (NULL == dc_json_obj_get(pstArgs, "timeout_ms"))
    {
      i64TimeoutArg = dc_jget_int(pstCfgDoc, "timeout_ms", i64TimeoutArg);
    }
    if (NULL == pstList)
    {
      pstList = dc_json_obj_get(pstCfgDoc, "gates");
      if (NULL == pstList)
      {
        pstList = dc_json_obj_get(pstCfgDoc, "commands");
      }
    }
    eRc = dc__gate_collect_outputs(dc_json_obj_get(pstCfgDoc, "output_files"), &stOutFiles);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__gate_collect_outputs(dc_json_obj_get(pstArgs, "output_files"), &stOutFiles);
  }
  if ((DC_ERR_OK == eRc) && ((NULL == pstList) || (DC_JSON_ARR != pstList->eType)))
  {
    eRc = dc_err_set(pstErr, DC_ERR_ARGS, "verify requires commands/gates array or config file");
  }
  if (DC_ERR_OK == eRc)
  {
    pstGatesArr = dc_json_new_arr();
    stRC.pcCwd = ((NULL != pcCwd) && ('\0' != pcCwd[0])) ? pcCwd : NULL;
    stRC.u32DefTimeoutMs =
        (i64TimeoutArg > 0) ? (uint32)i64TimeoutArg : DC__GATE_DEFAULT_TIMEOUT_MS;
    stRC.pstOutFiles = &stOutFiles;
    if (NULL == pstGatesArr)
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating gates array");
    }
  }
  for (uIdx = 0u; (DC_ERR_OK == eRc) && (uIdx < pstList->u.stArr.uLen); uIdx++)
  {
    dc_json_st *pstEntry = NULL;
    eRc = dc__gate_run_one(&stRC, pstList->u.stArr.ppstItems[uIdx], uIdx, &pstEntry, pstErr);
    if (DC_ERR_OK == eRc)
    {
      if (DM_TRUE == dc_jget_bool(pstEntry, "pass", DM_FALSE))
      {
        i64Passed++;
      }
      else
      {
        i64Failed++;
        bAllPass = DM_FALSE;
      }
      if (DC_ERR_OK != dc_json_arr_push(pstGatesArr, pstEntry))
      {
        dc_json_free(pstEntry);
        eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory appending gate entry");
      }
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
          DC_JP_OS("report_out", pcReportOut),
      };
      pstGatesArr = NULL;
      pstOutputsArr = NULL;
      eRc = dc_jpack(pstOut, astOut, sizeof(astOut) / sizeof(astOut[0]));
    }
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__gate_write_report(pcReportOut, pstOut, pstErr);
  }
  dc_json_free(pstGatesArr);
  dc_json_free(pstOutputsArr);
  dc_json_free(pstCfgDoc);
  dc_sv_free(&stOutFiles);
  dc_sb_free(&stDefCfg);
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
