/**
 ******************************************************************************
 * @file    main.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   dao-video 薄壳 CLI 入口（gate/aroll/blacklist/sub-diff/handoff/ledger/
 *          external/reports/serve/serve-token），全量委托 dv_call() 与 vid_http。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <math.h>   /* isfinite */
#include <stdio.h>  /* printf / fprintf / stderr / stdout */
#include <stdlib.h> /* strtol / strtod */
#include <string.h> /* strcmp / strncmp / strchr / strlen */

static void dv__print_usage(void)
{
  (void)printf(
      "dao-video %s - deterministic video production gate & tool engine\n\n"
      "Usage:\n"
      "  dao-video gate --project <dir> --stage S4|S5|S6|S7|S8 --ver <v>\n"
      "                 [--blacklist <p>] [--scripts-root <dir>]... [--base-dir <dir>]\n"
      "                 [--projects-root <dir>] [--board <p>] [--tag <s>]\n"
      "                 [--skip-media-probe] [--warn-only --user-quote <q>]\n"
      "                 [--report-out <p>] [--actor <id>] [--json]\n"
      "  dao-video <aroll|blacklist|sub-diff|handoff|ledger|external|reports>\n"
      "                 [--scripts-root <dir>]... [--base-dir <dir>] [--projects-root <dir>]\n"
      "                 [--args <json> | --key val | k=v ...] [--actor <id>] [--json]\n"
      "  dao-video serve [--port <p>] [--projects-root <dir>] [--scripts-root <dir>]...\n"
      "                 [--exit-on-stdin-eof]\n"
      "  dao-video serve-token [--port <p>]\n"
      "  dao-video -V | --version | -h | --help\n",
      DV_VERSION_STR);
  return;
}

static bool_t dv__parse_port_u16(dm_in const char *pcStr, dm_out uint16 *pu16Out)
{
  char *pcEnd = NULL;
  long lVal = 0;

  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    return DM_FALSE;
  }
  lVal = strtol(pcStr, &pcEnd, 10);
  if ((NULL == pcEnd) || ('\0' != *pcEnd) || (lVal < 1L) || (lVal > 65535L))
  {
    return DM_FALSE;
  }
  *pu16Out = (uint16)lVal;
  return DM_TRUE;
}

static int dv__cmd_serve(dm_in int iArgc, dm_in char **ppcArgv)
{
  dv_http_opt_st stOpt;
  dv_sv_st stRoots;
  dv_error_st stErr;
  dv_err_code_et eRc = DV_ERR_OK;
  int i = 2;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.u16Port = 18766u;
  dv_sv_init(&stRoots);
  while (i < iArgc)
  {
    const char *pcA = ppcArgv[i];
    if ((0 == strcmp(pcA, "--port")) && ((i + 1) < iArgc))
    {
      if (DM_FALSE == dv__parse_port_u16(ppcArgv[++i], &stOpt.u16Port))
      {
        (void)fprintf(stderr, "error: invalid --port\n");
        dv_sv_free(&stRoots);
        return 2;
      }
    }
    else if ((0 == strcmp(pcA, "--projects-root")) && ((i + 1) < iArgc))
    {
      stOpt.pcProjectsRoot = ppcArgv[++i];
    }
    else if ((0 == strcmp(pcA, "--scripts-root")) && ((i + 1) < iArgc))
    {
      (void)dv_sv_push(&stRoots, ppcArgv[++i]);
    }
    else if (0 == strcmp(pcA, "--exit-on-stdin-eof"))
    {
      stOpt.bExitOnStdinEof = DM_TRUE;
    }
    else
    {
      (void)fprintf(stderr, "error: unknown serve option: %s\n", pcA);
      dv_sv_free(&stRoots);
      return 2;
    }
    i++;
  }
  stOpt.pstScriptsRoots = &stRoots;
  eRc = dv_http_serve_run(&stOpt, &stErr);
  dv_sv_free(&stRoots);
  if (DV_ERR_OK != eRc)
  {
    (void)fprintf(stderr, "error [%s]: %s\n", stErr.acCode, stErr.acMessage);
    return dv_err_exit_code(eRc);
  }
  return 0;
}

static int dv__cmd_serve_token(dm_in int iArgc, dm_in char **ppcArgv)
{
  uint16 u16Port = 18766u;
  dv_sb_st stTok;
  dv_error_st stErr;
  dv_err_code_et eRc = DV_ERR_OK;
  int i = 2;

  while (i < iArgc)
  {
    if ((0 == strcmp(ppcArgv[i], "--port")) && ((i + 1) < iArgc))
    {
      if (DM_FALSE == dv__parse_port_u16(ppcArgv[++i], &u16Port))
      {
        (void)fprintf(stderr, "error: invalid --port\n");
        return 2;
      }
    }
    else
    {
      (void)fprintf(stderr, "error: unknown serve-token option: %s\n", ppcArgv[i]);
      return 2;
    }
    i++;
  }
  dv_sb_init(&stTok);
  eRc = dv_http_token_read(u16Port, &stTok, &stErr);
  if (DV_ERR_OK != eRc)
  {
    (void)fprintf(stderr, "error [%s]: %s\n", stErr.acCode, stErr.acMessage);
    dv_sb_free(&stTok);
    return dv_err_exit_code(eRc);
  }
  (void)printf("%s\n", stTok.pcData);
  dv_sb_free(&stTok);
  return 0;
}

static void dv__arr_push_str(dm_io dv_json_st *pstObj, dm_in const char *pcKey,
                             dm_in const char *pcVal)
{
  dv_json_st *pstArr = dv_json_obj_get_mut(pstObj, pcKey);

  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType))
  {
    pstArr = dv_json_new_arr();
    (void)dv_json_obj_set(pstObj, pcKey, pstArr);
  }
  (void)dv_json_arr_push(pstArr, dv_json_new_str(pcVal));
  return;
}

static void dv__set_kv_arg(dm_io dv_json_st *pstObj, dm_in const char *pcKey,
                           dm_in const char *pcVal)
{
  if (0 == strcmp(pcKey, "timeout_ms"))
  {
    char *pcEnd = NULL;
    long lV = strtol(pcVal, &pcEnd, 10);
    if ((NULL != pcEnd) && ('\0' == *pcEnd))
    {
      dv_jset_int(pstObj, pcKey, (int64)lV);
      return;
    }
  }
  if (0 == strcmp(pcKey, "slack"))
  {
    char *pcEnd = NULL;
    double dV = strtod(pcVal, &pcEnd);
    if ((NULL != pcEnd) && ('\0' == *pcEnd) && (0 != isfinite(dV)))
    {
      dv_jset_num(pstObj, pcKey, dV);
      return;
    }
  }
  if ((0 == strcmp(pcVal, "true")) &&
      ((0 == strcmp(pcKey, "warn_only")) || (0 == strcmp(pcKey, "skip_media_probe")) ||
       (0 == strcmp(pcKey, "check_cross_block_scale")) || (0 == strcmp(pcKey, "check_duration"))))
  {
    dv_jset_bool(pstObj, pcKey, DM_TRUE);
    return;
  }
  if ((0 == strcmp(pcVal, "false")) &&
      ((0 == strcmp(pcKey, "warn_only")) || (0 == strcmp(pcKey, "skip_media_probe")) ||
       (0 == strcmp(pcKey, "check_cross_block_scale")) || (0 == strcmp(pcKey, "check_duration"))))
  {
    dv_jset_bool(pstObj, pcKey, DM_FALSE);
    return;
  }
  dv_jset_str(pstObj, pcKey, pcVal);
  return;
}

static void dv__key_dash_to_under(dm_in const char *pcFlag, dm_out char acOut[64])
{
  size_t uI = 0u;

  while ((uI < 63u) && ('\0' != pcFlag[uI]))
  {
    acOut[uI] = ('-' == pcFlag[uI]) ? '_' : pcFlag[uI];
    uI++;
  }
  acOut[uI] = '\0';
  return;
}

static dv_err_code_et dv__parse_action_args(dm_in int iArgc, dm_in char **ppcArgv,
                                            dm_out dv_json_st **ppstArgsOut,
                                            dm_out const char **ppcActorOut,
                                            dm_out bool_t *pbJsonOut)
{
  dv_json_st *pstObj = dv_json_new_obj();
  dv_error_st stErr;
  int i = 2;

  *ppstArgsOut = NULL;
  *ppcActorOut = "cli";
  *pbJsonOut = DM_FALSE;
  while (i < iArgc)
  {
    const char *pcA = ppcArgv[i];
    if (0 == strcmp(pcA, "--json"))
    {
      *pbJsonOut = DM_TRUE;
    }
    else if (0 == strcmp(pcA, "--warn-only"))
    {
      dv_jset_bool(pstObj, "warn_only", DM_TRUE);
    }
    else if (0 == strcmp(pcA, "--skip-media-probe"))
    {
      dv_jset_bool(pstObj, "skip_media_probe", DM_TRUE);
    }
    else if (0 == strcmp(pcA, "--check-cross-block-scale"))
    {
      dv_jset_bool(pstObj, "check_cross_block_scale", DM_TRUE);
    }
    else if ((0 == strcmp(pcA, "--actor")) && ((i + 1) < iArgc))
    {
      *ppcActorOut = ppcArgv[++i];
    }
    else if ((0 == strcmp(pcA, "--scripts-root")) && ((i + 1) < iArgc))
    {
      dv__arr_push_str(pstObj, "scripts_roots", ppcArgv[++i]);
    }
    else if ((0 == strcmp(pcA, "--arg")) && ((i + 1) < iArgc))
    {
      dv__arr_push_str(pstObj, "args", ppcArgv[++i]);
    }
    else if ((0 == strcmp(pcA, "--output-file")) && ((i + 1) < iArgc))
    {
      dv__arr_push_str(pstObj, "output_files", ppcArgv[++i]);
    }
    else if ((0 == strcmp(pcA, "--args")) && ((i + 1) < iArgc))
    {
      dv_json_st *pstParsed = NULL;
      dv_err_clear(&stErr);
      if ((DV_ERR_OK != dv_json_parse(ppcArgv[++i], &pstParsed, &stErr)) ||
          (DV_JSON_OBJ != pstParsed->eType))
      {
        dv_json_free(pstParsed);
        dv_json_free(pstObj);
        (void)fprintf(stderr, "error: invalid --args JSON object\n");
        return DV_ERR_ARGS;
      }
      {
        size_t uK = 0u;
        for (uK = 0u; uK < pstParsed->u.stObj.uLen; uK++)
        {
          (void)dv_json_obj_set(pstObj, pstParsed->u.stObj.pstItems[uK].pcKey,
                                dv_json_clone(pstParsed->u.stObj.pstItems[uK].pstVal));
        }
      }
      dv_json_free(pstParsed);
    }
    else if ((0 == strncmp(pcA, "--", 2u)) && ((i + 1) < iArgc))
    {
      char acKey[64];
      dv__key_dash_to_under(pcA + 2, acKey);
      dv__set_kv_arg(pstObj, acKey, ppcArgv[++i]);
    }
    else
    {
      const char *pcEq = strchr(pcA, '=');
      if ((NULL != pcEq) && (pcEq > pcA))
      {
        dv_sb_st stK;
        dv_sb_init(&stK);
        (void)dv_sb_append_n(&stK, pcA, (size_t)(pcEq - pcA));
        dv__set_kv_arg(pstObj, stK.pcData, pcEq + 1);
        dv_sb_free(&stK);
      }
      else
      {
        dv_json_free(pstObj);
        (void)fprintf(stderr, "error: unrecognized argument: %s\n", pcA);
        return DV_ERR_ARGS;
      }
    }
    i++;
  }
  *ppstArgsOut = pstObj;
  return DV_ERR_OK;
}

int main(int iArgc, char **ppcArgv)
{
  const char *pcCmd = NULL;
  const char *pcActor = "cli";
  bool_t bJson = DM_FALSE;
  dv_json_st *pstArgs = NULL;
  dv_sb_st stArgsJson;
  dv_sb_st stOutJson;
  dv_call_req_st stReq;
  dv_error_st stErr;
  dv_err_code_et eRc = DV_ERR_OK;

  dv_mem_init();
  if (iArgc < 2)
  {
    dv__print_usage();
    return 2;
  }
  pcCmd = ppcArgv[1];
  if ((0 == strcmp(pcCmd, "-h")) || (0 == strcmp(pcCmd, "--help")))
  {
    dv__print_usage();
    return 0;
  }
  if ((0 == strcmp(pcCmd, "-V")) || (0 == strcmp(pcCmd, "--version")))
  {
    (void)printf("dao-video %s\n", DV_VERSION_STR);
    return 0;
  }
  if (0 == strcmp(pcCmd, "serve"))
  {
    return dv__cmd_serve(iArgc, ppcArgv);
  }
  if (0 == strcmp(pcCmd, "serve-token"))
  {
    return dv__cmd_serve_token(iArgc, ppcArgv);
  }

  eRc = dv__parse_action_args(iArgc, ppcArgv, &pstArgs, &pcActor, &bJson);
  if (DV_ERR_OK != eRc)
  {
    return dv_err_exit_code(eRc);
  }
  dv_sb_init(&stArgsJson);
  dv_sb_init(&stOutJson);
  (void)dv_json_serialize(pstArgs, &stArgsJson);
  dv_json_free(pstArgs);

  memset(&stReq, 0, sizeof(stReq));
  stReq.pcAction = pcCmd;
  stReq.pcActorId = pcActor;
  stReq.pcArgsJson = stArgsJson.pcData;
  dv_err_clear(&stErr);
  eRc = dv_call(&stReq, &stOutJson, &stErr);
  dv_sb_free(&stArgsJson);

  if ((DV_ERR_OK == eRc) || (DV_ERR_GATE_FAIL == eRc))
  {
    if (stOutJson.uLen > 0u)
    {
      (void)printf("%s\n", stOutJson.pcData);
    }
    else
    {
      (void)printf("{\"ok\":%s}\n", (DV_ERR_OK == eRc) ? "true" : "false");
    }
  }
  else if (DM_TRUE == bJson)
  {
    dv_json_st *pstErrObj = dv_json_new_obj();
    dv_sb_st stErrJson;
    dv_sb_init(&stErrJson);
    dv_jset_bool(pstErrObj, "ok", DM_FALSE);
    dv_jset_str(pstErrObj, "code", stErr.acCode);
    dv_jset_str(pstErrObj, "message", stErr.acMessage);
    (void)dv_json_serialize(pstErrObj, &stErrJson);
    (void)printf("%s\n", stErrJson.pcData);
    dv_json_free(pstErrObj);
    dv_sb_free(&stErrJson);
  }
  else
  {
    (void)fprintf(stderr, "error [%s]: %s\n", stErr.acCode, stErr.acMessage);
  }
  dv_sb_free(&stOutJson);
  return dv_err_exit_code(eRc);
}
