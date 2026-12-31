/**
 ******************************************************************************
 * @file    main.c
 * @author  dao
 * @version 0.2.0
 * @brief   dao Phase 0 薄 CLI 外壳（vars/config/check/search/view/pick/oss-check/oss-export）。
 *
 * 退出码契约：0 = 成功，1 = 参数/业务/门禁错误，2 = I/O 或系统错误。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"
#include "lib/dao_oss_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <ctype.h>  /* isspace */
#include <stdio.h>  /* fprintf / fputs / printf / puts / fgetc / stdin */
#include <stdlib.h> /* strtol */
#include <string.h> /* strcmp / strncmp / strchr / strlen */

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include <shellapi.h>
#endif

typedef struct dao__cli_opt
{
  const char *pcRoot;
  const char *pcFlow;
  const char *pcMachine;
  const char *pcRole;
  const char *pcName;
  const char *pcPlatform;
  const char *pcModel;
  const char *pcBinPath;
  const char *pcQuote;
  const char *pcOut;
  const char *pcArgsJson;
  bool_t bAsUser;
  bool_t bJson;
  bool_t bDebugLog;
  bool_t bAllTools;
  bool_t bNoHub;
  bool_t bHasPort;
  uint16 u16Port;
} dao__cli_opt_st;

static void dao__print_usage(void)
{
  puts("dao " DAO_VERSION_STR " - C11 dao-v5 card, engine, CLI, MCP & HTTP tool (DM v3.4)\n"
       "\n"
       "Global options:\n"
       "  --root <dir>              Card repo root (default: $DAO_ROOT or auto-detect)\n"
       "  --flow <name>             Flow name under yong/ (default: $DAO_FLOW)\n"
       "  --role <role>             Actor role (岗位/质检/总监/用户/测量 or "
       "post/qc/director/user/measure)\n"
       "  --name <name>             Actor name (e.g. 研发·alpha)\n"
       "  --platform <plat>         Actor platform (default: cli)\n"
       "  --model <name>            Optional LLM model identifier (default: $DAO_MODEL)\n"
       "  --as-user                 Director relay as unverified user (requires --quote)\n"
       "  --quote <text>            Original user quote (>= 2 chars)\n"
       "  --out <path>              Output file path for dao export (safe overwrite check)\n"
       "  --json [json_obj]         JSON output flag, or JSON arguments object for tool calls\n"
       "  --args <json_obj>         JSON arguments object for tool calls\n"
       "  --debug-log               Enable DM_LOG_DEBUG (stderr only in mcp)\n"
       "  --no-hub                  Bypass DAO_HUB_URL and execute locally\n"
       "  -h, --help                Show help\n"
       "  -V, --version             Show version\n"
       "\n"
       "Subcommands:\n"
       "  vars [--machine <HOST>]                           Show resolved path variables\n"
       "  expand <template> [--machine <HOST>]              Expand ${VAR} in template\n"
       "  check-vars                                        Verify all flow config/*.json\n"
       "  config                                            Show merged ti + flow config\n"
       "  check [--all-flows] [--prose-audit]               Validate cards, Mermaid refs & prose bloat\n"
       "  couple-check [--repo <dir>] [--base <ref>] [--staged] [--config <path>] [--strict] [--diff-fidelity] [--json]\n"
       "                                                    Check LINT.IfChange, coupled.toml & optional .md diff radar\n"
       "  doctor [--json]                                   Run deterministic environment check\n"
       "  search <query> [--limit N] [--layer L] [--domain ti|yong] [--mode 固定|创新]\n"
       "  view <card_id> [task=<T>] [--brief|--full|--raw]  Display card (--full keeps Mermaid full text)\n"
       "  pick --post <post> --goal <goal> [--stage S] [--limit N]\n"
       "  oss-check [--target <dir>] [--terms-file <path>] [--exclude <dir>] [--include <dir>] [--max-file-bytes <N>] [--json]\n"
       "                                                    Run 3-mode OSS gate (v5 / generic-dao / external repo)\n"
       "  oss-export [--force] <dest_dir>                   Pre-check & export OSS tree\n"
       "  init-flow <flow> [--title T] [--roles R] [--force]  Scaffold a new v5 flow under yong/\n"
       "  lock [--reason R]                                 Lock framework against edits (CLI only)\n"
       "  unlock [--reason R]                               Unlock local framework lock (CLI only)\n"
       "  lock-status [--json]                              Show framework lock status\n"
       "  inject-agents [--target <path>] [--check] | [--sync-hosts] | [--host-audit]\n"
       "                                                    Inject/audit/sync dao block in AGENTS.md / host rules\n"
       "  sync [--from <dir_or_file>]                       Merge peer records idempotently\n"
       "  replay --config <toml_path>                       Read-only replay with alt config\n"
       "  usage-probe [--transcript <path>] [--conversation-id <id>] [--host <h>]\n"
       "              [--task T --apply]  Probe live context & cumulative compactions\n"
       "  serve [--port <p>] [--bind <ip>] [--allow-host <csv>] [--hub-token-file <path>]\n"
       "        [--hub-propose-token-file <path>] [--code-port <p>] [--video-port <p>]\n"
       "        [--exit-on-stdin-eof] [--no-auto-sidecar]\n"
       "  serve-token [--port <p>] [--role <r>] [--name N]  Read/derive serve auth token\n"
       "  mcp [--all-tools|--core-tools-only]               Run MCP stdio JSON-RPC 2.0 server "
       "(all governance tools by default)\n"
       "  help <subcmd> | <subcmd> -h                       Show detailed syntax & examples");
  printf("  <tool> [k=v ...] [--brief] [--json '{...}']       Invoke any of the %u dao tools\n",
         (unsigned)dao_tools_count(DM_FALSE));
  return;
}

static bool_t dao__is_valid_dao_root(dm_in const char *pcDir, dm_in const char *pcSubcmd)
{
  dao_sb_st stPath;
  dao_sb_st stSrc;
  bool_t bOk = DM_FALSE;

  if ((NULL == pcDir) || ('\0' == pcDir[0]))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stPath);
  dao_sb_init(&stSrc);
  if ((DAO_ERR_OK == dao_plat_path_join(&stPath, pcDir, "ti/config.toml")) &&
      (DM_TRUE == dao_plat_path_is_file(stPath.pcData)))
  {
    bOk = DM_TRUE;
  }
  if ((DM_FALSE == bOk) && (DAO_ERR_OK == dao_plat_path_join(&stPath, pcDir, "config.toml")) &&
      (DM_TRUE == dao_plat_path_is_file(stPath.pcData)) &&
      (DAO_ERR_OK == dao_plat_path_join(&stSrc, pcDir, "src")) &&
      (DM_TRUE == dao_plat_path_is_dir(stSrc.pcData)))
  {
    bOk = DM_TRUE;
  }
  if ((DM_FALSE == bOk) && (NULL != pcSubcmd) &&
      ((0 == strcmp(pcSubcmd, "init-flow")) || (0 == strcmp(pcSubcmd, "oss-check")) ||
       (0 == strcmp(pcSubcmd, "oss-export")) || (0 == strcmp(pcSubcmd, "check")) ||
       (0 == strcmp(pcSubcmd, "vars")) || (0 == strcmp(pcSubcmd, "expand")) ||
       (0 == strcmp(pcSubcmd, "check-vars")) || (0 == strcmp(pcSubcmd, "check-prose")) ||
       (0 == strcmp(pcSubcmd, "major-gate-check")) || (0 == strcmp(pcSubcmd, "self-audit"))) &&
      (DAO_ERR_OK == dao_plat_path_join(&stPath, pcDir, "ti")) &&
      (DM_TRUE == dao_plat_path_is_dir(stPath.pcData)))
  {
    bOk = DM_TRUE;
  }
  dao_sb_free(&stSrc);
  dao_sb_free(&stPath);
  return bOk;
}

static dao_err_code_et dao__resolve_root(dm_in const dao__cli_opt_st *pstOpt,
                                         dm_in const char *pcSubcmd, dm_out dao_sb_st *pstOut)
{
  char acEnv[1024];

  if ((NULL != pstOpt->pcRoot) && ('\0' != pstOpt->pcRoot[0]))
  {
    if (DAO_ERR_OK != dao_plat_path_realpath(pstOpt->pcRoot, pstOut))
    {
      return DAO_ERR_ARGS;
    }
    return (DM_TRUE == dao__is_valid_dao_root(pstOut->pcData, pcSubcmd)) ? DAO_ERR_OK
                                                                         : DAO_ERR_ARGS;
  }
  if (DM_OK == dao_plat_getenv("DAO_ROOT", acEnv, sizeof(acEnv)))
  {
    if (DAO_ERR_OK != dao_plat_path_realpath(acEnv, pstOut))
    {
      return DAO_ERR_ARGS;
    }
    return (DM_TRUE == dao__is_valid_dao_root(pstOut->pcData, pcSubcmd)) ? DAO_ERR_OK
                                                                         : DAO_ERR_ARGS;
  }
  if (DAO_ERR_OK == dao_find_repo_root(NULL, pstOut))
  {
    if (DM_TRUE == dao__is_valid_dao_root(pstOut->pcData, pcSubcmd))
    {
      return DAO_ERR_OK;
    }
  }
  return DAO_ERR_ARGS;
}

static const char *dao__resolve_flow(dm_in const dao__cli_opt_st *pstOpt, dm_out char *pcBuf,
                                     dm_in size_t uBufSz)
{
  if ((NULL != pstOpt->pcFlow) && ('\0' != pstOpt->pcFlow[0]))
  {
    return pstOpt->pcFlow;
  }
  if (DM_OK == dao_plat_getenv("DAO_FLOW", pcBuf, uBufSz))
  {
    return pcBuf;
  }
  return NULL;
}

static void dao__print_json_str(dm_in const char *pcStr)
{
  dao_sb_st stSb;

  dao_sb_init(&stSb);
  (void)dao_json_append_str(&stSb, pcStr);
  fputs((NULL != stSb.pcData) ? stSb.pcData : "\"\"", stdout);
  dao_sb_free(&stSb);
  return;
}

static int dao__cmd_vars(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot)
{
  dao_vars_opts_st stOpts;
  dao_kvlist_st stVars;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  memset(&stOpts, 0, sizeof(stOpts));
  stOpts.pcRepoRoot = pcRoot;
  stOpts.pcMachine = pstOpt->pcMachine;
  dao_err_clear(&stErr);
  eRc = dao_vars_load(&stOpts, &stVars, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  if (DM_TRUE == pstOpt->bJson)
  {
    puts("{");
    for (uIdx = 0u; uIdx < stVars.uLen; uIdx++)
    {
      printf("  ");
      dao__print_json_str(stVars.pstItems[uIdx].pcKey);
      printf(": ");
      dao__print_json_str(stVars.pstItems[uIdx].pcVal);
      printf("%s\n", (uIdx + 1u < stVars.uLen) ? "," : "");
    }
    puts("}");
  }
  else
  {
    for (uIdx = 0u; uIdx < stVars.uLen; uIdx++)
    {
      printf("%-18s %s\n", stVars.pstItems[uIdx].pcKey, stVars.pstItems[uIdx].pcVal);
    }
  }
  dao_kv_free(&stVars);
  return 0;
}

static int dao__cmd_expand(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                           dm_in const char *pcTmpl)
{
  dao_vars_opts_st stOpts;
  dao_kvlist_st stVars;
  dao_error_st stErr;
  dao_sb_st stOut;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pcTmpl)
  {
    fprintf(stderr, "usage: dao expand <template>\n");
    return 1;
  }
  memset(&stOpts, 0, sizeof(stOpts));
  stOpts.pcRepoRoot = pcRoot;
  stOpts.pcMachine = pstOpt->pcMachine;
  dao_err_clear(&stErr);
  eRc = dao_vars_load(&stOpts, &stVars, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  dao_sb_init(&stOut);
  eRc = dao_vars_expand_str(pcTmpl, &stVars, DM_TRUE, &stOut, &stErr);
  dao_kv_free(&stVars);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    dao_sb_free(&stOut);
    return dao_err_exit_code(eRc);
  }
  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"expanded\": ");
    dao__print_json_str((NULL != stOut.pcData) ? stOut.pcData : "");
    puts("}");
  }
  else
  {
    puts((NULL != stOut.pcData) ? stOut.pcData : "");
  }
  dao_sb_free(&stOut);
  return 0;
}

static int dao__cmd_check_vars(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot)
{
  dao_var_check_report_st stRep;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  dao_err_clear(&stErr);
  eRc = dao_vars_check_all(pcRoot, &stRep, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    dao_var_check_report_free(&stRep);
    return dao_err_exit_code(eRc);
  }
  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"ok\": true, \"configs\": [");
    for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
    {
      if (uIdx > 0u)
      {
        printf(", ");
      }
      printf("{\"file\": ");
      dao__print_json_str(stRep.pstItems[uIdx].pcRelPath);
      printf(", \"host\": ");
      dao__print_json_str(stRep.pstItems[uIdx].pcHost);
      printf(", \"vars\": %zu}", stRep.pstItems[uIdx].uVarCount);
    }
    puts("]}");
  }
  else
  {
    for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
    {
      printf("OK  %s (host=%s, vars=%zu)\n", stRep.pstItems[uIdx].pcRelPath,
             stRep.pstItems[uIdx].pcHost, stRep.pstItems[uIdx].uVarCount);
    }
  }
  dao_var_check_report_free(&stRep);
  return 0;
}

static int dao__cmd_config(dm_in const char *pcRoot, dm_in const char *pcFlow)
{
  dao_config_st stCfg;
  dao_error_st stErr;
  dao_sb_st stOut;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_err_clear(&stErr);
  eRc = dao_config_load(pcRoot, pcFlow, &stCfg, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  dao_sb_init(&stOut);
  (void)dao_json_serialize(stCfg.pstMergedTree, DM_TRUE, &stOut);
  puts((NULL != stOut.pcData) ? stOut.pcData : "{}");
  dao_sb_free(&stOut);
  dao_config_free(&stCfg);
  return 0;
}

static int dao__cmd_check(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                          dm_in const char *pcFlow, dm_in int iArgc, dm_in char **ppcArgv)
{
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bOk = DM_FALSE;
  bool_t bProseAudit = DM_FALSE;
  bool_t bAllFlows = DM_FALSE;
  int iA = 0;
  size_t uIdx = 0u;

  for (iA = 0; iA < iArgc; iA++)
  {
    if (0 == strcmp(ppcArgv[iA], "--prose-audit"))
    {
      bProseAudit = DM_TRUE;
    }
    else if (0 == strcmp(ppcArgv[iA], "--all-flows"))
    {
      bAllFlows = DM_TRUE;
    }
  }
  if (DM_TRUE == bAllFlows)
  {
    pcFlow = NULL;
  }
  dao_err_clear(&stErr);
  eRc = dao_config_load(pcRoot, pcFlow, &stCfg, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  eRc = dao_lib_load(pcRoot, pcFlow, &stLib, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_config_free(&stCfg);
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  if (DM_TRUE == bProseAudit)
  {
    size_t uWarnCnt = 0u;
    if (DM_TRUE == pstOpt->bJson)
    {
      printf("{\"ok\": true, \"prose_audit\": [");
    }
    else
    {
      printf("[dao] prose-audit: cards=%zu (dao=%zu/%zu, fa=%zu/%zu, shu=%zu/%zu, qi=%zu/%zu, "
             "shi_flow=%zu/%zu[prose<=%zu], shi_pack=%zu/%zu, cascade<=%zu)\n",
             stLib.uLen, stCfg.stCards.uDaoWarnBytes, stCfg.stCards.uDaoSplitBytes,
             stCfg.stCards.uFaWarnBytes, stCfg.stCards.uFaSplitBytes,
             stCfg.stCards.uShuWarnBytes, stCfg.stCards.uShuSplitBytes,
             stCfg.stCards.uQiWarnBytes, stCfg.stCards.uQiSplitBytes,
             stCfg.stCards.uShiFlowWarnBytes, stCfg.stCards.uShiFlowSplitBytes,
             stCfg.stCards.uShiFlowProseWarnBytes, stCfg.stCards.uShiPackWarnBytes,
             stCfg.stCards.uShiPackSplitBytes, stCfg.stCards.uCascadeMaxBytes);
    }
    for (uIdx = 0u; uIdx < stLib.uLen; uIdx++)
    {
      const dao_card_st *pstC = &stLib.pstCards[uIdx];
      const char *pcBody = (NULL != pstC->pcBody) ? pstC->pcBody : "";
      dao_card_size_limits_st stLim;
      bool_t bExempt =
          ((NULL != pstC->pcSizeExempt) && ('\0' != pstC->pcSizeExempt[0])) ? DM_TRUE : DM_FALSE;
      size_t uProseBytes = 0u;
      size_t uTotalLines = 0u;
      size_t uProseLines = 0u;
      size_t uLongLineCnt = 0u;
      size_t uMaxLineBytes = 0u;
      char cFence = '\0';
      const char *pcCur = pcBody;
      double dRatio = 0.0;
      dao_check_card_size_limits(pstC, &stCfg.stCards, &stLim);
      if (stLim.uProseWarnBytes > 0u)
      {
        uProseBytes = dao_check_prose_bytes_excl_mermaid(pstC);
      }
      while ('\0' != *pcCur)
      {
        const char *pcNl = strchr(pcCur, '\n');
        size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
        const char *pcT = NULL;
        size_t uTl = 0u;
        while ((uLl > 0u) && ('\r' == pcCur[uLl - 1u]))
        {
          uLl--;
        }
        pcT = pcCur;
        uTl = uLl;
        while ((uTl > 0u) && ((' ' == *pcT) || ('\t' == *pcT)))
        {
          pcT++;
          uTl--;
        }
        if ('\0' != cFence)
        {
          if ((uTl >= 3u) && (pcT[0] == cFence) && (pcT[1] == cFence) && (pcT[2] == cFence))
          {
            size_t uF = 3u;
            while ((uF < uTl) && (pcT[uF] == cFence))
            {
              uF++;
            }
            while ((uF < uTl) && ((' ' == pcT[uF]) || ('\t' == pcT[uF])))
            {
              uF++;
            }
            if (uF == uTl)
            {
              cFence = '\0';
            }
          }
        }
        else if ((uTl >= 3u) &&
                 ((('`' == pcT[0]) && ('`' == pcT[1]) && ('`' == pcT[2])) ||
                  (('~' == pcT[0]) && ('~' == pcT[1]) && ('~' == pcT[2]))))
        {
          cFence = pcT[0];
        }
        else if (uTl > 0u)
        {
          uTotalLines++;
          if (('#' != *pcT) && ('-' != *pcT) && ('*' != *pcT) && ('|' != *pcT) && ('>' != *pcT) &&
              !((*pcT >= '0') && (*pcT <= '9')))
          {
            uProseLines++;
          }
          if ('|' != *pcT)
          {
            if (uLl > uMaxLineBytes)
            {
              uMaxLineBytes = uLl;
            }
            if (uLl > 900u)
            {
              uLongLineCnt++;
            }
          }
        }
        if (NULL == pcNl)
        {
          break;
        }
        pcCur = pcNl + 1u;
      }
      dRatio = (uTotalLines > 0u) ? ((double)uProseLines / (double)uTotalLines) : 0.0;
      if ((pstC->uFileBytes >= 6144u) || (pstC->uFileBytes > stLim.uWarnBytes) ||
          ((stLim.uProseWarnBytes > 0u) && (uProseBytes > stLim.uProseWarnBytes)) ||
          (DM_TRUE == bExempt) || ((uTotalLines >= 20u) && (dRatio >= 0.45)) ||
          (uLongLineCnt > 0u))
      {
        if (DM_TRUE == pstOpt->bJson)
        {
          if (uWarnCnt > 0u)
          {
            printf(", ");
          }
          printf("{\"id\": ");
          dao__print_json_str(pstC->pcId);
          printf(", \"layer_kind\": \"%s\", \"bytes\": %zu, \"warn_bytes\": %zu, "
                 "\"split_bytes\": %zu, \"exempt\": %s",
                 stLim.pcKind, pstC->uFileBytes, stLim.uWarnBytes, stLim.uSplitBytes,
                 (DM_TRUE == bExempt) ? "true" : "false");
          if (stLim.uProseWarnBytes > 0u)
          {
            printf(", \"prose_bytes_excl_mermaid\": %zu, \"prose_warn_bytes\": %zu", uProseBytes,
                   stLim.uProseWarnBytes);
          }
          printf(", \"prose_ratio\": %.2f, \"long_lines_gt900\": %zu, \"max_line_bytes\": %zu, "
                 "\"path\": ",
                 dRatio, uLongLineCnt, uMaxLineBytes);
          dao__print_json_str(pstC->pcRelPath);
          printf("}");
        }
        else
        {
          char acLongTag[64];
          acLongTag[0] = '\0';
          if (uLongLineCnt > 0u)
          {
            (void)snprintf(acLongTag, sizeof(acLongTag), "  [LONG_LINE=%zu,max=%zuB]", uLongLineCnt,
                           uMaxLineBytes);
          }
          if (stLim.uProseWarnBytes > 0u)
          {
            printf("  [PROSE] %-32s %6zu B (limit %s %zu/%zu, prose %zu/%zu)  prose=%.0f%%%s%s  "
                   "%s\n",
                   pstC->pcId, pstC->uFileBytes, stLim.pcKind, stLim.uWarnBytes, stLim.uSplitBytes,
                   uProseBytes, stLim.uProseWarnBytes, dRatio * 100.0,
                   (DM_TRUE == bExempt) ? "  [EXEMPT]" : "", acLongTag, pstC->pcRelPath);
          }
          else
          {
            printf("  [PROSE] %-32s %6zu B (limit %s %zu/%zu)  prose=%.0f%%%s%s  %s\n", pstC->pcId,
                   pstC->uFileBytes, stLim.pcKind, stLim.uWarnBytes, stLim.uSplitBytes,
                   dRatio * 100.0, (DM_TRUE == bExempt) ? "  [EXEMPT]" : "", acLongTag,
                   pstC->pcRelPath);
          }
        }
        uWarnCnt++;
      }
    }
    if (DM_TRUE == pstOpt->bJson)
    {
      puts("]}");
    }
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
    return 0;
  }
  (void)dao_check_library(&stLib, &stCfg, &stRep);
  bOk = ((0u == stRep.uErrors) && (0u == stRep.uMissed)) ? DM_TRUE : DM_FALSE;

  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"ok\": %s, \"files\": %zu, \"cards\": %zu, \"errors\": %zu, \"warns\": %zu, "
           "\"imports\": %zu, \"infos\": %zu, \"missed\": %zu, \"issues\": [",
           (DM_TRUE == bOk) ? "true" : "false", stRep.uFiles, stRep.uCards, stRep.uErrors,
           stRep.uWarns, stRep.uImports, stRep.uInfos, stRep.uMissed);
    for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
    {
      const char *pcLvl = (DAO_LVL_ERROR == stRep.pstItems[uIdx].eLevel)
                              ? "error"
                              : ((DAO_LVL_WARN == stRep.pstItems[uIdx].eLevel)
                                     ? "warn"
                                     : ((DAO_LVL_INFO == stRep.pstItems[uIdx].eLevel) ? "info"
                                                                                      : "import"));
      if (uIdx > 0u)
      {
        printf(", ");
      }
      printf("{\"level\": \"%s\", \"card\": ", pcLvl);
      dao__print_json_str(stRep.pstItems[uIdx].pcCardId);
      printf(", \"message\": ");
      dao__print_json_str(stRep.pstItems[uIdx].pcMessage);
      printf("}");
    }
    puts("]}");
  }
  else
  {
    size_t uYongCards = 0u;
    if ((NULL != pcFlow) && ('\0' != pcFlow[0]))
    {
      for (uIdx = 0u; uIdx < stLib.uLen; uIdx++)
      {
        if (DAO_DOMAIN_YONG == stLib.pstCards[uIdx].u8Domain)
        {
          uYongCards++;
        }
      }
    }
    printf("[dao] check: files=%zu cards=%zu (legacy=%zu) | errors=%zu warns=%zu imports=%zu "
           "infos=%zu missed=%zu\n",
           stRep.uFiles, stRep.uCards, stRep.uLegacyCards, stRep.uErrors, stRep.uWarns,
           stRep.uImports, stRep.uInfos, stRep.uMissed);
    if ((NULL != pcFlow) && ('\0' != pcFlow[0]) && (0u == uYongCards))
    {
      printf("  [INFO] flow '%s' has 0 cards under yong/%s (only ti/ cards checked)\n", pcFlow,
             pcFlow);
    }
    for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
    {
      const char *pcLvl = (DAO_LVL_ERROR == stRep.pstItems[uIdx].eLevel)
                              ? "ERROR"
                              : ((DAO_LVL_WARN == stRep.pstItems[uIdx].eLevel)
                                     ? "WARN"
                                     : ((DAO_LVL_INFO == stRep.pstItems[uIdx].eLevel) ? "INFO"
                                                                                      : "IMPORT"));
      printf("  [%s] %s: %s\n", pcLvl, stRep.pstItems[uIdx].pcCardId,
             stRep.pstItems[uIdx].pcMessage);
    }
  }
  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  return (DM_TRUE == bOk) ? 0 : 1;
}

static int dao__cmd_search(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                           dm_in const char *pcFlow, dm_in int iArgc, dm_in char **ppcArgv)
{
  const char *pcQuery = NULL;
  dao_search_filter_st stF;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_search_result_st stRes;
  dao_sb_st stPostPfx;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iIdx = 0;
  size_t uIdx = 0u;

  memset(&stF, 0, sizeof(stF));
  dao_sb_init(&stPostPfx);
  stF.eLayer = DAO_LAYER_NONE;
  stF.uLimit = 10u;

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    if ((0 == strcmp(ppcArgv[iIdx], "--limit")) && (iIdx + 1 < iArgc))
    {
      long lV = strtol(ppcArgv[++iIdx], NULL, 10);
      if (lV <= 0)
      {
        fprintf(stderr, "error: invalid --limit\n");
        return 1;
      }
      stF.uLimit = (size_t)lV;
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--layer")) && (iIdx + 1 < iArgc))
    {
      stF.eLayer = dao_layer_parse(ppcArgv[++iIdx]);
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--domain")) && (iIdx + 1 < iArgc))
    {
      const char *pcD = ppcArgv[++iIdx];
      stF.bFilterDomain = DM_TRUE;
      stF.u8Domain = (0 == strcmp(pcD, "ti")) ? DAO_DOMAIN_TI : DAO_DOMAIN_YONG;
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--mode")) && (iIdx + 1 < iArgc))
    {
      const char *pcM = ppcArgv[++iIdx];
      stF.bFilterMode = DM_TRUE;
      stF.eMode = ((0 == strcmp(pcM, "\xe5\x88\x9b\xe6\x96\xb0")) ||
                   (0 == strcmp(pcM, "\xe5\x88\x9b\xe6\x84\x8f")) ||
                   (0 == dao_strcasecmp(pcM, "innovative")))
                      ? DAO_MODE_INNOVATIVE
                      : DAO_MODE_FIXED;
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--post")) && (iIdx + 1 < iArgc))
    {
      stF.pcPost = ppcArgv[++iIdx];
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--all-roles"))
    {
      stF.bAllRoles = DM_TRUE;
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--pack")) && (iIdx + 1 < iArgc))
    {
      stF.pcPackId = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--anchor")) && (iIdx + 1 < iArgc))
    {
      stF.pcAnchorDao = ppcArgv[++iIdx];
    }
    else if (NULL == pcQuery)
    {
      pcQuery = ppcArgv[iIdx];
    }
  }
  if (NULL == pcQuery)
  {
    dao_sb_free(&stPostPfx);
    fprintf(stderr, "usage: dao search <query>\n");
    return 1;
  }
  /* Bug #2: 未显式传 --post 时，回落全局 --name 推导岗位前缀激活 roles: 过滤（不误滤总监/用户） */
  if ((NULL == stF.pcPost) && (NULL != pstOpt->pcName) && ('\0' != pstOpt->pcName[0]))
  {
    dao_role_et eCliRole = DAO_ROLE_POST;
    dao_role_et eNameRole = DAO_ROLE_POST;
    bool_t bSkipDirectorUser = DM_FALSE;
    if ((NULL != pstOpt->pcRole) && ('\0' != pstOpt->pcRole[0]) &&
        (DM_TRUE == dao_role_parse(pstOpt->pcRole, &eCliRole)) &&
        ((DAO_ROLE_DIRECTOR == eCliRole) || (DAO_ROLE_USER == eCliRole)))
    {
      bSkipDirectorUser = DM_TRUE;
    }
    (void)dao_actor_post(pstOpt->pcName, &stPostPfx);
    if ((stPostPfx.uLen > 0u) && (DM_TRUE == dao_role_parse(stPostPfx.pcData, &eNameRole)) &&
        ((DAO_ROLE_DIRECTOR == eNameRole) || (DAO_ROLE_USER == eNameRole)))
    {
      bSkipDirectorUser = DM_TRUE;
    }
    if (DM_FALSE == bSkipDirectorUser)
    {
      stF.pcPost = (stPostPfx.uLen > 0u) ? stPostPfx.pcData : pstOpt->pcName;
    }
  }
  dao_err_clear(&stErr);
  eRc = dao_config_load(pcRoot, pcFlow, &stCfg, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stPostPfx);
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  eRc = dao_lib_load(pcRoot, pcFlow, &stLib, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stPostPfx);
    dao_config_free(&stCfg);
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  stF.pstCfg = &stCfg;
  (void)dao_search_run(&stLib, pcQuery, &stF, &stRes);
  dao_sb_free(&stPostPfx);

  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"count\": %zu, \"hits\": [", stRes.uLen);
    for (uIdx = 0u; uIdx < stRes.uLen; uIdx++)
    {
      const dao_card_st *pstC = stRes.pstItems[uIdx].pstCard;
      if (uIdx > 0u)
      {
        printf(", ");
      }
      printf("{\"id\": ");
      dao__print_json_str(pstC->pcId);
      printf(", \"layer\": ");
      dao__print_json_str(dao_layer_zh(pstC->eLayer));
      printf(", \"mode\": ");
      dao__print_json_str(dao_mode_zh(pstC->eMode));
      printf(", \"score\": %.3f", stRes.pstItems[uIdx].dScore);
      if (NULL != stRes.pstItems[uIdx].pcPinnedBy)
      {
        printf(", \"pinned_by\": ");
        dao__print_json_str(stRes.pstItems[uIdx].pcPinnedBy);
      }
      printf(", \"title\": ");
      dao__print_json_str(pstC->pcTitle);
      printf("}");
    }
    puts("]}");
  }
  else
  {
    for (uIdx = 0u; uIdx < stRes.uLen; uIdx++)
    {
      const dao_card_st *pstC = stRes.pstItems[uIdx].pstCard;
      printf("%zu. [%s/%s] %s (%.3f) %s\n", uIdx + 1u, dao_layer_zh(pstC->eLayer),
             dao_mode_zh(pstC->eMode), pstC->pcId, stRes.pstItems[uIdx].dScore,
             (NULL != pstC->pcTitle) ? pstC->pcTitle : "");
    }
  }
  dao_search_result_free(&stRes);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  return 0;
}

static int dao__cmd_view(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                         dm_in const char *pcFlow, dm_in int iArgc, dm_in char **ppcArgv)
{
  const char *pcId = NULL;
  bool_t bBrief = DM_TRUE;
  bool_t bRaw = DM_FALSE;
  bool_t bExpandMust = DM_FALSE;
  dao_lib_st stLib;
  const dao_card_st *pstCard = NULL;
  dao_kvlist_st stVars;
  dao_vars_opts_st stVopts;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iIdx = 0;

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    if (0 == strcmp(ppcArgv[iIdx], "--brief"))
    {
      bBrief = DM_TRUE;
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--full"))
    {
      bBrief = DM_FALSE;
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--raw"))
    {
      bRaw = DM_TRUE;
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--expand-must"))
    {
      bExpandMust = DM_TRUE;
    }
    else if (NULL == pcId)
    {
      pcId = ppcArgv[iIdx];
    }
  }
  if (NULL == pcId)
  {
    fprintf(stderr, "usage: dao view <card_id> [task=<T>] [--brief|--full|--raw]  |  "
                    "dao view id=<id>|card=<id> [task=<T>] [sections='[...]']\n");
    return 1;
  }
  dao_err_clear(&stErr);
  eRc = dao_lib_load(pcRoot, pcFlow, &stLib, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  pstCard = dao_lib_get(&stLib, pcId);
  if (NULL == pstCard)
  {
    dao_lib_free(&stLib);
    fprintf(stderr, "error: card not found: %s\n", pcId);
    return 1;
  }
  memset(&stVopts, 0, sizeof(stVopts));
  stVopts.pcRepoRoot = pcRoot;
  stVopts.pcMachine = pstOpt->pcMachine;
  if (DAO_ERR_OK != dao_vars_load(&stVopts, &stVars, &stErr))
  {
    dao_kv_init(&stVars);
  }
  dao_sb_init(&stOut);
  (void)dao_card_format(pstCard, &stVars, bBrief, bRaw, &stOut);
  if ((DM_TRUE == bExpandMust) && (pstCard->stMustRead.uLen > 0u))
  {
    size_t uM = 0u;
    size_t uExtra = 0u;
    dao_sb_st stSub;
    dao_sb_init(&stSub);
    for (uM = 0u; uM < pstCard->stMustRead.uLen; uM++)
    {
      const dao_card_st *pstMc = dao_lib_get(&stLib, pstCard->stMustRead.ppcItems[uM]);
      if (NULL == pstMc)
      {
        continue;
      }
      dao_sb_clear(&stSub);
      (void)dao_card_format(pstMc, &stVars, DM_TRUE, DM_FALSE, &stSub);
      if (uExtra + stSub.uLen > 12288u)
      {
        (void)dao_sb_append(&stOut, "\n<!-- must_read truncated at 12KB -->\n");
        break;
      }
      uExtra += stSub.uLen;
      (void)dao_sb_appendf(&stOut, "\n---\n# [must_read] %s\n\n", pstMc->pcId);
      (void)dao_sb_append_n(&stOut, (NULL != stSub.pcData) ? stSub.pcData : "", stSub.uLen);
    }
    dao_sb_free(&stSub);
  }
  fputs((NULL != stOut.pcData) ? stOut.pcData : "", stdout);
  dao_sb_free(&stOut);
  dao_kv_free(&stVars);
  dao_lib_free(&stLib);
  return 0;
}

static int dao__cmd_pick(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                         dm_in const char *pcFlow, dm_in int iArgc, dm_in char **ppcArgv)
{
  dao_pick_req_st stReq;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_pick_result_st stRes;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iIdx = 0;
  size_t uIdx = 0u;

  memset(&stReq, 0, sizeof(stReq));
  stReq.pcRepoRoot = pcRoot;
  stReq.pcMachine = pstOpt->pcMachine;
  stReq.uLimit = 5u;
  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    if ((0 == strcmp(ppcArgv[iIdx], "--post")) && (iIdx + 1 < iArgc))
    {
      stReq.pcPost = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--goal")) && (iIdx + 1 < iArgc))
    {
      stReq.pcGoal = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--stage")) && (iIdx + 1 < iArgc))
    {
      stReq.pcStage = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--limit")) && (iIdx + 1 < iArgc))
    {
      long lV = strtol(ppcArgv[++iIdx], NULL, 10);
      if (lV > 0)
      {
        stReq.uLimit = (size_t)lV;
      }
    }
  }
  if (NULL == stReq.pcPost)
  {
    fprintf(stderr, "usage: dao pick --post <post> --goal <goal>\n");
    return 1;
  }
  dao_err_clear(&stErr);
  eRc = dao_config_load(pcRoot, pcFlow, &stCfg, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  eRc = dao_lib_load(pcRoot, pcFlow, &stLib, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_config_free(&stCfg);
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  stReq.pstCfg = &stCfg;
  eRc = dao_pick_run(&stLib, &stReq, &stRes, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"post_card\": ");
    dao__print_json_str(stRes.pstPostCard->pcId);
    printf(", \"recommended\": [");
    for (uIdx = 0u; uIdx < stRes.uRecLen; uIdx++)
    {
      if (uIdx > 0u)
      {
        printf(", ");
      }
      dao__print_json_str(stRes.ppstRecs[uIdx]->pcId);
    }
    puts("]}");
  }
  else
  {
    printf("post_card: %s\n", stRes.pstPostCard->pcId);
    for (uIdx = 0u; uIdx < stRes.uRecLen; uIdx++)
    {
      printf("  - %s (%s)\n", stRes.ppstRecs[uIdx]->pcId, stRes.ppstRecs[uIdx]->pcTitle);
    }
  }
  dao_pick_result_free(&stRes);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  return 0;
}

static void dao__print_oss_findings_json(dm_in const dao_oss_report_st *pstRep)
{
  size_t uIdx = 0u;

  fputs(", \"finding_items\": [", stdout);
  for (uIdx = 0u; uIdx < pstRep->uFindingsLen; uIdx++)
  {
    if (uIdx > 0u)
    {
      fputs(", ", stdout);
    }
    fputs("{\"file\": ", stdout);
    dao__print_json_str(pstRep->pstFindings[uIdx].pcFile);
    printf(", \"line\": %zu, \"category\": ", pstRep->pstFindings[uIdx].uLine);
    dao__print_json_str(pstRep->pstFindings[uIdx].pcCategory);
    fputs(", \"rule\": ", stdout);
    dao__print_json_str(pstRep->pstFindings[uIdx].pcRule);
    fputs(", \"snippet\": ", stdout);
    dao__print_json_str(pstRep->pstFindings[uIdx].pcSnippet);
    fputs("}", stdout);
  }
  fputs("]", stdout);
  return;
}

static int dao__cmd_oss_render(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcDest,
                               dm_in const dao_oss_report_st *pstRep,
                               dm_in const dao_oss_ext_meta_st *pstMeta)
{
  bool_t bExport = (NULL != pcDest) ? DM_TRUE : DM_FALSE;
  dao_oss_layout_et eLayout =
      (NULL != pstMeta) ? pstMeta->eLayout
                        : ((DM_TRUE == pstRep->bIsV5) ? DAO_OSS_LAYOUT_V5
                                                      : DAO_OSS_LAYOUT_GENERIC_DAO);
  size_t uBinSkip = (NULL != pstMeta) ? pstMeta->uBinarySkipped : 0u;
  size_t uIdx = 0u;

  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"ok\": %s, \"layout\": \"%s\", \"whitelisted\": %zu, \"files_scanned\": %zu, "
           "\"binary_skipped\": %zu, \"nonpublic_cards\": %zu, \"private_terms\": %zu, "
           "\"findings\": %zu",
           ((0u == pstRep->uFindingsLen) && (DM_FALSE == pstRep->bAborted)) ? "true" : "false",
           dao_oss_layout_name(eLayout), pstRep->uFilesScanned, pstRep->uFilesScanned, uBinSkip,
           pstRep->uNonpublicIndexed, pstRep->uPrivateTermsLoaded, pstRep->uFindingsLen);
    if (pstRep->uFindingsLen > 0u)
    {
      dao__print_oss_findings_json(pstRep);
    }
    puts("}");
  }
  else
  {
    if (DM_TRUE == bExport)
    {
      if (DM_TRUE == pstRep->bAborted)
      {
        printf("[dao oss-export] pre-check failed, export aborted (%s)\n", pcDest);
      }
      else
      {
        printf("[dao oss-export] exported %zu files -> %s (blocked %zu)\n", pstRep->uExportedFiles,
               pcDest, pstRep->uBlockedFiles);
      }
    }
    if (DAO_OSS_LAYOUT_EXTERNAL == eLayout)
    {
      printf("[dao oss-check] layout=%s | files_scanned=%zu | binary_skipped=%zu | "
             "private_terms=%zu | findings=%zu\n",
             dao_oss_layout_name(eLayout), pstRep->uFilesScanned, uBinSkip,
             pstRep->uPrivateTermsLoaded, pstRep->uFindingsLen);
    }
    else
    {
      printf("[dao oss-check] layout=%s | whitelisted=%zu | nonpublic_cards=%zu | "
             "private_terms=%zu | findings=%zu\n",
             dao_oss_layout_name(eLayout), pstRep->uFilesScanned, pstRep->uNonpublicIndexed,
             pstRep->uPrivateTermsLoaded, pstRep->uFindingsLen);
      if ((0u == pstRep->uPrivateTermsLoaded) &&
          ((pstRep->stIsoPrivate.uLen > 0u) || (pstRep->stIsoProtected.uLen > 0u)))
      {
        fprintf(stderr,
                "[dao oss-check] WARN: 0 private_terms loaded while private/protected dirs exist; "
                "add ti/qi/private/private_terms.toml\n");
      }
    }
    for (uIdx = 0u; uIdx < pstRep->uFindingsLen; uIdx++)
    {
      printf("  [%s/%s] %s:%zu -> %s\n", pstRep->pstFindings[uIdx].pcCategory,
             pstRep->pstFindings[uIdx].pcRule, pstRep->pstFindings[uIdx].pcFile,
             pstRep->pstFindings[uIdx].uLine, pstRep->pstFindings[uIdx].pcSnippet);
    }
  }
  return ((0u == pstRep->uFindingsLen) && (DM_FALSE == pstRep->bAborted)) ? 0 : 1;
}

static int dao__cmd_oss(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                        dm_in const char *pcDest, dm_in bool_t bForce)
{
  dao_oss_report_st stRep;
  dao_oss_ext_meta_st stMeta;
  dao_oss_check_opt_st stCOpt;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bExport = (NULL != pcDest) ? DM_TRUE : DM_FALSE;
  int iRet = 1;

  memset(&stMeta, 0, sizeof(stMeta));
  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.bIncludeTop = DM_TRUE;
  dao_err_clear(&stErr);
  if (DM_TRUE == bExport)
  {
    eRc = dao_oss_export(pcRoot, pcDest, bForce, &stRep, &stErr);
    if (DAO_ERR_OK == eRc)
    {
      stMeta.eLayout = (DM_TRUE == stRep.bIsV5) ? DAO_OSS_LAYOUT_V5 : DAO_OSS_LAYOUT_GENERIC_DAO;
    }
  }
  else
  {
    eRc = dao_oss_check_ex(pcRoot, &stCOpt, &stRep, &stMeta, &stErr);
  }
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  iRet = dao__cmd_oss_render(pstOpt, pcDest, &stRep, &stMeta);
  dao_oss_report_free(&stRep);
  return iRet;
}

static bool_t dao__oss_parse_size_arg(dm_in const char *pcVal, dm_out size_t *puOut)
{
  char *pcEnd = NULL;
  unsigned long long ullVal = 0ull;

  if ((NULL == pcVal) || ('\0' == pcVal[0]) || ('-' == pcVal[0]))
  {
    return DM_FALSE;
  }
  ullVal = strtoull(pcVal, &pcEnd, 10);
  if ((NULL == pcEnd) || ('\0' != *pcEnd) || (0ull == ullVal))
  {
    return DM_FALSE;
  }
  *puOut = (size_t)ullVal;
  return DM_TRUE;
}

static int dao__cmd_oss_check_early(dm_in const dao__cli_opt_st *pstOpt, dm_in int iArgc,
                                    dm_in char **ppcArgv)
{
  const char *pcTarget = NULL;
  dao_sv_st stTermsFiles;
  dao_sv_st stExcludes;
  dao_sv_st stIncludes;
  dao_sb_st stRoot;
  dao_oss_check_opt_st stCOpt;
  dao_oss_report_st stRep;
  dao_oss_ext_meta_st stMeta;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acEnv[1024];
  size_t uMaxFileBytes = 0u;
  int iArg = 0;
  int iRet = 1;

  dao_sv_init(&stTermsFiles);
  dao_sv_init(&stExcludes);
  dao_sv_init(&stIncludes);
  dao_sb_init(&stRoot);
  memset(&stCOpt, 0, sizeof(stCOpt));
  memset(&stMeta, 0, sizeof(stMeta));

  for (iArg = 0; iArg < iArgc; iArg++)
  {
    const char *pcA = ppcArgv[iArg];
    if (0 == strcmp(pcA, "--target"))
    {
      if (iArg + 1 >= iArgc)
      {
        fprintf(stderr, "error: --target requires a directory argument\n");
        goto cleanup;
      }
      pcTarget = ppcArgv[++iArg];
    }
    else if (0 == strncmp(pcA, "--target=", 9u))
    {
      pcTarget = pcA + 9u;
    }
    else if (0 == strcmp(pcA, "--terms-file"))
    {
      if (iArg + 1 >= iArgc)
      {
        fprintf(stderr, "error: --terms-file requires a path argument\n");
        goto cleanup;
      }
      (void)dao_sv_push(&stTermsFiles, ppcArgv[++iArg]);
    }
    else if (0 == strncmp(pcA, "--terms-file=", 13u))
    {
      (void)dao_sv_push(&stTermsFiles, pcA + 13u);
    }
    else if (0 == strcmp(pcA, "--exclude"))
    {
      if (iArg + 1 >= iArgc)
      {
        fprintf(stderr, "error: --exclude requires a path argument\n");
        goto cleanup;
      }
      (void)dao_sv_push(&stExcludes, ppcArgv[++iArg]);
    }
    else if (0 == strncmp(pcA, "--exclude=", 10u))
    {
      (void)dao_sv_push(&stExcludes, pcA + 10u);
    }
    else if (0 == strcmp(pcA, "--include"))
    {
      if (iArg + 1 >= iArgc)
      {
        fprintf(stderr, "error: --include requires a path argument\n");
        goto cleanup;
      }
      (void)dao_sv_push(&stIncludes, ppcArgv[++iArg]);
    }
    else if (0 == strncmp(pcA, "--include=", 10u))
    {
      (void)dao_sv_push(&stIncludes, pcA + 10u);
    }
    else if (0 == strcmp(pcA, "--max-file-bytes"))
    {
      if ((iArg + 1 >= iArgc) ||
          (DM_FALSE == dao__oss_parse_size_arg(ppcArgv[iArg + 1], &uMaxFileBytes)))
      {
        fprintf(stderr, "error: --max-file-bytes requires a positive integer\n");
        goto cleanup;
      }
      iArg++;
    }
    else if (0 == strncmp(pcA, "--max-file-bytes=", 17u))
    {
      if (DM_FALSE == dao__oss_parse_size_arg(pcA + 17u, &uMaxFileBytes))
      {
        fprintf(stderr, "error: --max-file-bytes requires a positive integer\n");
        goto cleanup;
      }
    }
    else
    {
      fprintf(stderr, "error: unknown option for oss-check: %s\n", pcA);
      goto cleanup;
    }
  }

  /* 目标目录解析优先级：--target -> --root -> DAO_ROOT -> dao_find_repo_root */
  if ((NULL != pcTarget) && ('\0' != pcTarget[0]))
  {
    (void)dao_sb_append(&stRoot, pcTarget);
  }
  else if ((NULL != pstOpt->pcRoot) && ('\0' != pstOpt->pcRoot[0]))
  {
    (void)dao_sb_append(&stRoot, pstOpt->pcRoot);
  }
  else if (DM_OK == dao_plat_getenv("DAO_ROOT", acEnv, sizeof(acEnv)))
  {
    (void)dao_sb_append(&stRoot, acEnv);
  }
  else if (DAO_ERR_OK != dao_find_repo_root(NULL, &stRoot))
  {
    fprintf(stderr,
            "error: oss-check target directory not found; pass --target <dir>, --root <dir>, "
            "or set DAO_ROOT\n");
    goto cleanup;
  }

  stCOpt.bIncludeTop = DM_TRUE;
  stCOpt.pstTermsFiles = (stTermsFiles.uLen > 0u) ? &stTermsFiles : NULL;
  stCOpt.pstExcludes = (stExcludes.uLen > 0u) ? &stExcludes : NULL;
  stCOpt.pstIncludes = (stIncludes.uLen > 0u) ? &stIncludes : NULL;
  stCOpt.uMaxFileBytes = uMaxFileBytes;

  dao_err_clear(&stErr);
  eRc = dao_oss_check_ex(stRoot.pcData, &stCOpt, &stRep, &stMeta, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    iRet = dao_err_exit_code(eRc);
    goto cleanup;
  }
  iRet = dao__cmd_oss_render(pstOpt, NULL, &stRep, &stMeta);
  dao_oss_report_free(&stRep);

cleanup:
  dao_sb_free(&stRoot);
  dao_sv_free(&stIncludes);
  dao_sv_free(&stExcludes);
  dao_sv_free(&stTermsFiles);
  return iRet;
}

static int dao__cmd_oss_export(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                               dm_in int iArgc, dm_in char **ppcArgv)
{
  const char *pcDest = NULL;
  bool_t bForce = DM_FALSE;
  int iArg = 0;

  for (iArg = 0; iArg < iArgc; iArg++)
  {
    if (0 == strcmp(ppcArgv[iArg], "--force"))
    {
      bForce = DM_TRUE;
    }
    else if (NULL == pcDest)
    {
      pcDest = ppcArgv[iArg];
    }
  }
  if (NULL == pcDest)
  {
    fprintf(stderr, "usage: dao oss-export [--force] <dest_dir>\n");
    return 1;
  }
  return dao__cmd_oss(pstOpt, pcRoot, pcDest, bForce);
}

static int dao__cmd_init_flow(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                              dm_in int iArgc, dm_in char **ppcArgv)
{
  dao_init_flow_opt_st stInitOpt;
  dao_init_flow_res_st stRes;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iIdx = 0;
  size_t uIdx = 0u;

  memset(&stInitOpt, 0, sizeof(stInitOpt));
  stInitOpt.pcRoot = pcRoot;

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    const char *pcArg = ppcArgv[iIdx];
    if (0 == strcmp(pcArg, "--title"))
    {
      if (iIdx + 1 >= iArgc)
      {
        fprintf(stderr, "error: --title requires a value\n");
        return 1;
      }
      stInitOpt.pcTitle = ppcArgv[++iIdx];
    }
    else if (0 == strncmp(pcArg, "--title=", 8u))
    {
      stInitOpt.pcTitle = pcArg + 8;
    }
    else if (0 == strcmp(pcArg, "--roles"))
    {
      if (iIdx + 1 >= iArgc)
      {
        fprintf(stderr, "error: --roles requires a value\n");
        return 1;
      }
      stInitOpt.pcRoles = ppcArgv[++iIdx];
    }
    else if (0 == strncmp(pcArg, "--roles=", 8u))
    {
      stInitOpt.pcRoles = pcArg + 8;
    }
    else if (0 == strcmp(pcArg, "--force"))
    {
      stInitOpt.bForce = DM_TRUE;
    }
    else if (0 == strncmp(pcArg, "--", 2u))
    {
      fprintf(stderr, "error: unknown option for init-flow: %s\n", pcArg);
      return 1;
    }
    else if (NULL == stInitOpt.pcFlow)
    {
      stInitOpt.pcFlow = pcArg;
    }
    else
    {
      fprintf(stderr, "error: unexpected extra argument: %s\n", pcArg);
      return 1;
    }
  }
  if ((NULL == stInitOpt.pcFlow) || ('\0' == stInitOpt.pcFlow[0]))
  {
    fprintf(stderr,
            "usage: dao [--root <dir>] init-flow <flow-name> "
            "[--title \"<title>\"] [--roles \"r1,r2,...\"] [--force] [--json]\n");
    return 1;
  }

  dao_err_clear(&stErr);
  eRc = dao_init_flow(&stInitOpt, &stRes, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }

  if (DM_TRUE == pstOpt->bJson)
  {
    dao_json_st *pstObj = dao_json_new_obj();
    dao_json_st *pstDirs = dao_json_new_arr();
    dao_json_st *pstFiles = dao_json_new_arr();
    dao_sb_st stOut;

    (void)dao_json_obj_set(pstObj, "ok", dao_json_new_bool(DM_TRUE));
    (void)dao_json_obj_set(pstObj, "flow", dao_json_new_str(stRes.pcFlow));
    (void)dao_json_obj_set(pstObj, "path", dao_json_new_str(stRes.pcFlowPath));
    for (uIdx = 0u; uIdx < stRes.stDirsCreated.uLen; uIdx++)
    {
      (void)dao_json_arr_push(pstDirs, dao_json_new_str(stRes.stDirsCreated.ppcItems[uIdx]));
    }
    for (uIdx = 0u; uIdx < stRes.stFilesWritten.uLen; uIdx++)
    {
      (void)dao_json_arr_push(pstFiles, dao_json_new_str(stRes.stFilesWritten.ppcItems[uIdx]));
    }
    (void)dao_json_obj_set(pstObj, "dirs_created", pstDirs);
    (void)dao_json_obj_set(pstObj, "files_written", pstFiles);
    dao_sb_init(&stOut);
    (void)dao_json_serialize(pstObj, DM_FALSE, &stOut);
    puts((NULL != stOut.pcData) ? stOut.pcData : "{}");
    dao_sb_free(&stOut);
    dao_json_free(pstObj);
  }
  else
  {
    printf("[dao init-flow] flow=%s path=%s | dirs_created=%zu files_written=%zu\n", stRes.pcFlow,
           stRes.pcFlowPath, stRes.stDirsCreated.uLen, stRes.stFilesWritten.uLen);
    for (uIdx = 0u; uIdx < stRes.stFilesWritten.uLen; uIdx++)
    {
      printf("  wrote %s\n", stRes.stFilesWritten.ppcItems[uIdx]);
    }
  }
  dao_init_flow_res_free(&stRes);
  return 0;
}

static bool_t dao__looks_like_json_obj(dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return DM_FALSE;
  }
  while (('\0' != *pcStr) && (0 != isspace((unsigned char)*pcStr)))
  {
    pcStr++;
  }
  return ('{' == *pcStr) ? DM_TRUE : DM_FALSE;
}

static dao_err_code_et dao__merge_json_obj(dm_io dao_json_st *pstDst, dm_in const char *pcJsonText,
                                           dm_out dao_error_st *pstErr)
{
  const char *pcCur = pcJsonText;
  dao_json_st *pstSrc = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  if ((NULL != pcCur) && ('\xef' == pcCur[0]) && ('\xbb' == pcCur[1]) && ('\xbf' == pcCur[2]))
  {
    pcCur += 3;
  }
  eRc = dao_json_parse((NULL != pcCur) ? pcCur : "{}", &pstSrc, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DAO_JSON_OBJ != pstSrc->eType)
  {
    dao_json_free(pstSrc);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "JSON arguments must be an object");
  }
  for (uIdx = 0u; uIdx < pstSrc->u.stObj.uLen; uIdx++)
  {
    dao_json_st *pstMoved = pstSrc->u.stObj.pstItems[uIdx].pstVal;
    pstSrc->u.stObj.pstItems[uIdx].pstVal = NULL;
    (void)dao_json_obj_set(pstDst, pstSrc->u.stObj.pstItems[uIdx].pcKey, pstMoved);
  }
  dao_json_free(pstSrc);
  return DAO_ERR_OK;
}

static dao_json_st *dao__parse_kv_value(dm_in const char *pcVal)
{
  dao_json_st *pstParsed = NULL;
  dao_error_st stIgn;

  dao_err_clear(&stIgn);
  if (DAO_ERR_OK == dao_json_parse(pcVal, &pstParsed, &stIgn))
  {
    if ((DAO_JSON_INT == pstParsed->eType) || (DAO_JSON_NUM == pstParsed->eType) ||
        (DAO_JSON_BOOL == pstParsed->eType) || (DAO_JSON_NULL == pstParsed->eType) ||
        (DAO_JSON_ARR == pstParsed->eType) || (DAO_JSON_OBJ == pstParsed->eType))
    {
      return pstParsed;
    }
    dao_json_free(pstParsed);
  }
  return dao_json_new_str(pcVal);
}

static dao_err_code_et dao__read_stdin_all(dm_out dao_sb_st *pstOut)
{
  int iCh = 0;

  dao_sb_clear(pstOut);
  while (EOF != (iCh = fgetc(stdin)))
  {
    (void)dao_sb_append_ch(pstOut, (char)iCh);
  }
  return DAO_ERR_OK;
}

static void dao__print_err(dm_in const char *pcCtx, dm_in dao_err_code_et eRc,
                           dm_in const dao_error_st *pstErr)
{
  const char *pcMsg = ((NULL != pstErr) && ('\0' != pstErr->acMessage[0])) ? pstErr->acMessage : NULL;
  const char *pcHint = ((NULL != pstErr) && ('\0' != pstErr->acHint[0])) ? pstErr->acHint : NULL;

  if (NULL != pcMsg)
  {
    fprintf(stderr, "error: %s\n", pcMsg);
  }
  else
  {
    fprintf(stderr, "error: %s failed (code=%d)\n", (NULL != pcCtx) ? pcCtx : "dao", (int)eRc);
  }
  if (NULL != pcHint)
  {
    fprintf(stderr, "hint: %s\n", pcHint);
  }
  fflush(stderr);
  return;
}

static void dao__normalize_flag_key(dm_in const char *pcSrc, dm_in size_t uSrcLen,
                                    dm_out char *pcOut, dm_in size_t uCap)
{
  size_t uK = 0u;
  bool_t bAfterDot = DM_FALSE;

  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  for (uK = 0u; (uK < uSrcLen) && (uK + 1u < uCap); uK++)
  {
    char cCh = pcSrc[uK];
    if ('.' == cCh)
    {
      bAfterDot = DM_TRUE;
      pcOut[uK] = cCh;
    }
    else if ((DM_FALSE == bAfterDot) && ('-' == cCh))
    {
      pcOut[uK] = '_';
    }
    else
    {
      pcOut[uK] = cCh;
    }
  }
  pcOut[uK] = '\0';
  return;
}

static bool_t dao__is_dotted_str_key(dm_in const char *pcKey)
{
  if (NULL == pcKey)
  {
    return DM_FALSE;
  }
  return ((0 == strncmp(pcKey, "evidence.", 9u)) || (0 == strncmp(pcKey, "gate_evidence.", 14u)) ||
          (0 == strncmp(pcKey, "waive.", 6u)) || (0 == strncmp(pcKey, "waive_approval.", 15u)))
             ? DM_TRUE
             : DM_FALSE;
}

static dao_json_st *dao__obj_ensure_arr(dm_io dao_json_st *pstObj, dm_in const char *pcKey)
{
  size_t uIdx = 0u;
  dao_json_st *pstArr = NULL;

  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    if ((NULL != pstObj->u.stObj.pstItems[uIdx].pcKey) &&
        (0 == strcmp(pstObj->u.stObj.pstItems[uIdx].pcKey, pcKey)) &&
        (NULL != pstObj->u.stObj.pstItems[uIdx].pstVal) &&
        (DAO_JSON_ARR == pstObj->u.stObj.pstItems[uIdx].pstVal->eType))
    {
      return pstObj->u.stObj.pstItems[uIdx].pstVal;
    }
  }
  pstArr = dao_json_new_arr();
  (void)dao_json_obj_set(pstObj, pcKey, pstArr);
  return pstArr;
}

static void dao__append_design_artifacts(dm_io dao_json_st *pstObj, dm_in const char *pcVal)
{
  dao_json_st *pstArr = NULL;

  if (NULL == pcVal)
  {
    return;
  }
  if ('[' == pcVal[0])
  {
    dao_json_st *pstParsed = dao__parse_kv_value(pcVal);
    if ((NULL != pstParsed) && (DAO_JSON_ARR == pstParsed->eType))
    {
      size_t uIdx = 0u;
      pstArr = dao__obj_ensure_arr(pstObj, "design_artifacts");
      for (uIdx = 0u; uIdx < pstParsed->u.stArr.uLen; uIdx++)
      {
        dao_json_st *pstMoved = pstParsed->u.stArr.ppstItems[uIdx];
        pstParsed->u.stArr.ppstItems[uIdx] = NULL;
        (void)dao_json_arr_push(pstArr, pstMoved);
      }
      dao_json_free(pstParsed);
      return;
    }
    dao_json_free(pstParsed);
  }
  pstArr = dao__obj_ensure_arr(pstObj, "design_artifacts");
  if ('\0' == pcVal[0])
  {
    (void)dao_json_arr_push(pstArr, dao_json_new_str(""));
    return;
  }
  {
    const char *pcCur = pcVal;
    for (;;)
    {
      const char *pcComma = strchr(pcCur, ',');
      size_t uSegLen = (NULL != pcComma) ? (size_t)(pcComma - pcCur) : strlen(pcCur);
      char *pcSeg = dao_strndup_tag(pcCur, uSegLen, DAO_MEM_TAG_UTIL);
      (void)dao_json_arr_push(pstArr, dao_json_new_str((NULL != pcSeg) ? pcSeg : ""));
      dao_mem_free(pcSeg);
      if (NULL == pcComma)
      {
        break;
      }
      pcCur = pcComma + 1;
    }
  }
  return;
}

static dao_err_code_et dao__build_tool_args(dm_in const dao__cli_opt_st *pstOpt, dm_in int iArgc,
                                            dm_in char **ppcArgv, dm_out dao_sb_st *pstArgsJson,
                                            dm_out dao_error_st *pstErr)
{
  dao_json_st *pstObj = dao_json_new_obj();
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bIsView = DM_FALSE;
  bool_t bIsReportGap = DM_FALSE;
  int iIdx = 0;

  if ((iArgc > 0) && (NULL != ppcArgv) && (NULL != ppcArgv[0]))
  {
    bIsView = ((0 == strcmp(ppcArgv[0], "view")) || (0 == strcmp(ppcArgv[0], "dao_view")) ||
               (0 == strcmp(ppcArgv[0], "dao-view")))
                  ? DM_TRUE
                  : DM_FALSE;
    bIsReportGap =
        ((0 == strcmp(ppcArgv[0], "report-gap")) || (0 == strcmp(ppcArgv[0], "report_gap")) ||
         (0 == strcmp(ppcArgv[0], "dao_report_gap")) ||
         (0 == strcmp(ppcArgv[0], "dao-report-gap")))
            ? DM_TRUE
            : DM_FALSE;
  }
  if (NULL != pstOpt->pcArgsJson)
  {
    eRc = dao__merge_json_obj(pstObj, pstOpt->pcArgsJson, pstErr);
  }
  for (iIdx = 1; (DAO_ERR_OK == eRc) && (iIdx < iArgc); iIdx++)
  {
    const char *pcArg = ppcArgv[iIdx];
    const char *pcEq = NULL;
    if (0 == strcmp(pcArg, "-"))
    {
      dao_sb_st stIn;
      dao_sb_init(&stIn);
      (void)dao__read_stdin_all(&stIn);
      eRc = dao__merge_json_obj(pstObj, (NULL != stIn.pcData) ? stIn.pcData : "{}", pstErr);
      dao_sb_free(&stIn);
      continue;
    }
    if (0 == strncmp(pcArg, "--args=", 7u))
    {
      eRc = dao__merge_json_obj(pstObj, pcArg + 7, pstErr);
      continue;
    }
    if ((0 == strcmp(pcArg, "--config")) && (iIdx + 1 < iArgc))
    {
      (void)dao_json_obj_set(pstObj, "config", dao_json_new_str(ppcArgv[++iIdx]));
      continue;
    }
    if (0 == strcmp(pcArg, "--brief"))
    {
      (void)dao_json_obj_set(pstObj, "brief", dao_json_new_bool(DM_TRUE));
      continue;
    }
    if (0 == strcmp(pcArg, "--full"))
    {
      (void)dao_json_obj_set(pstObj, "full", dao_json_new_bool(DM_TRUE));
      continue;
    }
    if ((DM_TRUE == bIsView) && (0 == strcmp(pcArg, "--raw")))
    {
      (void)dao_json_obj_set(pstObj, "full", dao_json_new_bool(DM_TRUE));
      continue;
    }
    if ((0 == strcmp(pcArg, "--quick")) || (0 == strcmp(pcArg, "--sync-only")) ||
        (0 == strcmp(pcArg, "--all-roles")) || (0 == strcmp(pcArg, "--expand-must")) ||
        (0 == strcmp(pcArg, "--include-quiet")) || (0 == strcmp(pcArg, "--all-flows")) ||
        (0 == strcmp(pcArg, "--handover")))
    {
      char acKey[64];
      size_t uK = 0u;
      const char *pcSrc = pcArg + 2;
      while (('\0' != pcSrc[uK]) && (uK + 1u < sizeof(acKey)))
      {
        acKey[uK] = ('-' == pcSrc[uK]) ? '_' : pcSrc[uK];
        uK++;
      }
      acKey[uK] = '\0';
      (void)dao_json_obj_set(pstObj, acKey, dao_json_new_bool(DM_TRUE));
      continue;
    }
    pcEq = strchr(pcArg, '=');
    if (NULL == pcEq)
    {
      if ((0 == strncmp(pcArg, "--", 2u)) && (iIdx + 1 < iArgc))
      {
        char acKey[128];
        const char *pcSrc = pcArg + 2;
        const char *pcVal = ppcArgv[++iIdx];
        dao__normalize_flag_key(pcSrc, strlen(pcSrc), acKey, sizeof(acKey));
        if ((0 == strcmp(acKey, "design_artifact")) || (0 == strcmp(acKey, "design_artifacts")))
        {
          dao__append_design_artifacts(pstObj, pcVal);
        }
        else if (((0 == strcmp(acKey, "outputs")) || (0 == strcmp(acKey, "cards")) ||
                  (0 == strcmp(acKey, "files"))) &&
                 ('[' != pcVal[0]))
        {
          dao_json_st *pstArr = dao_json_new_arr();
          const char *pcCur = pcVal;
          while ('\0' != *pcCur)
          {
            const char *pcComma = strchr(pcCur, ',');
            size_t uSegLen = (NULL != pcComma) ? (size_t)(pcComma - pcCur) : strlen(pcCur);
            if (uSegLen > 0u)
            {
              char *pcSeg = dao_strndup_tag(pcCur, uSegLen, DAO_MEM_TAG_UTIL);
              (void)dao_json_arr_push(pstArr, dao_json_new_str(pcSeg));
              dao_mem_free(pcSeg);
            }
            if (NULL == pcComma)
            {
              break;
            }
            pcCur = pcComma + 1;
          }
          (void)dao_json_obj_set(pstObj, acKey, pstArr);
        }
        else if ((DM_TRUE == dao__is_dotted_str_key(acKey)) || (0 == strcmp(acKey, "from_git")) ||
                 (0 == strcmp(acKey, "what")) || (0 == strcmp(acKey, "root_cause")) ||
                 (0 == strcmp(acKey, "episode")) || (0 == strcmp(acKey, "level")) ||
                 (0 == strcmp(acKey, "change")) || (0 == strcmp(acKey, "domain")) ||
                 (0 == strcmp(acKey, "review_ref")) || (0 == strcmp(acKey, "note")) ||
                 (0 == strcmp(acKey, "reason")) || (0 == strcmp(acKey, "result")) ||
                 (0 == strcmp(acKey, "achieved")) || (0 == strcmp(acKey, "task")) ||
                 (0 == strcmp(acKey, "draft")) || (0 == strcmp(acKey, "conversation_id")) ||
                 (0 == strcmp(acKey, "host")) || (0 == strcmp(acKey, "orchestrator")) ||
                 (0 == strcmp(acKey, "transcript")) ||
                 (0 == strcmp(acKey, "evidence_moment")) ||
                 (0 == strcmp(acKey, "attribution_clarity")) || (0 == strcmp(acKey, "coverage")) ||
                 (0 == strcmp(acKey, "tier")) || (0 == strcmp(acKey, "doubles")) ||
                 (0 == strcmp(acKey, "source_chat")) || (0 == strcmp(acKey, "boundary")) ||
                 (0 == strcmp(acKey, "user_quotes")) ||
                 (0 == strcmp(acKey, "brief_design")) || (0 == strcmp(acKey, "scale")) ||
                 (0 == strcmp(acKey, "parent_task")) || (0 == strcmp(acKey, "expected_scale")) ||
                 (0 == strcmp(acKey, "scale_override_ref")) ||
                 (0 == strcmp(acKey, "lane")) || (0 == strcmp(acKey, "design_review_ref")) ||
                 (0 == strcmp(acKey, "escalation_ref")) ||
                 (0 == strcmp(acKey, "work_cwd")) || (0 == strcmp(acKey, "gap")) ||
                 (0 == strcmp(acKey, "resolution")) || (0 == strcmp(acKey, "commit")) ||
                 (0 == strcmp(acKey, "issue")) || (0 == strcmp(acKey, "u4b")) ||
                 (0 == strcmp(acKey, "u4b_note")) ||
                 ((DM_TRUE == bIsReportGap) &&
                  ((0 == strcmp(acKey, "evidence")) || (0 == strcmp(acKey, "goal")) ||
                   (0 == strcmp(acKey, "note")) || (0 == strcmp(acKey, "step")))))
        {
          (void)dao_json_obj_set(pstObj, acKey, dao_json_new_str(pcVal));
        }
        else
        {
          (void)dao_json_obj_set(pstObj, acKey, dao__parse_kv_value(pcVal));
        }
        continue;
      }
      if ((DM_TRUE == bIsView) && ('-' != pcArg[0]) && (NULL == dao_json_obj_get(pstObj, "card")) &&
          (NULL == dao_json_obj_get(pstObj, "id")))
      {
        (void)dao_json_obj_set(pstObj, "card", dao_json_new_str(pcArg));
        continue;
      }
      eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "tool argument must be key=value or --key value: %s",
                        pcArg);
      break;
    }
    {
      bool_t bIsDashFlag = (0 == strncmp(pcArg, "--", 2u)) ? DM_TRUE : DM_FALSE;
      const char *pcKey = (DM_TRUE == bIsDashFlag) ? (pcArg + 2) : pcArg;
      char *pcKeyDup = dao_strndup_tag(pcKey, (size_t)(pcEq - pcKey), DAO_MEM_TAG_UTIL);
      const char *pcVal = pcEq + 1;
      if ((NULL != pcKeyDup) && (DM_TRUE == bIsDashFlag))
      {
        size_t uK = 0u;
        for (uK = 0u; ('\0' != pcKeyDup[uK]) && ('.' != pcKeyDup[uK]); uK++)
        {
          if ('-' == pcKeyDup[uK])
          {
            pcKeyDup[uK] = '_';
          }
        }
      }
      if ((NULL != pcKeyDup) &&
          ((0 == strcmp(pcKeyDup, "design_artifact")) ||
           (0 == strcmp(pcKeyDup, "design_artifacts"))))
      {
        dao__append_design_artifacts(pstObj, pcVal);
      }
      else if ((NULL != pcKeyDup) &&
               ((0 == strcmp(pcKeyDup, "outputs")) || (0 == strcmp(pcKeyDup, "cards")) ||
                (0 == strcmp(pcKeyDup, "files"))) &&
               ('[' != pcVal[0]))
      {
        dao_json_st *pstArr = dao_json_new_arr();
        const char *pcCur = pcVal;
        while ('\0' != *pcCur)
        {
          const char *pcComma = strchr(pcCur, ',');
          size_t uSegLen = (NULL != pcComma) ? (size_t)(pcComma - pcCur) : strlen(pcCur);
          if (uSegLen > 0u)
          {
            char *pcSeg = dao_strndup_tag(pcCur, uSegLen, DAO_MEM_TAG_UTIL);
            (void)dao_json_arr_push(pstArr, dao_json_new_str(pcSeg));
            dao_mem_free(pcSeg);
          }
          if (NULL == pcComma)
          {
            break;
          }
          pcCur = pcComma + 1;
        }
        (void)dao_json_obj_set(pstObj, pcKeyDup, pstArr);
      }
      else if ((NULL != pcKeyDup) &&
               ((DM_TRUE == dao__is_dotted_str_key(pcKeyDup)) ||
                (0 == strcmp(pcKeyDup, "from_git")) || (0 == strcmp(pcKeyDup, "what")) ||
                (0 == strcmp(pcKeyDup, "root_cause")) || (0 == strcmp(pcKeyDup, "episode")) ||
                (0 == strcmp(pcKeyDup, "level")) || (0 == strcmp(pcKeyDup, "change")) ||
                (0 == strcmp(pcKeyDup, "domain")) || (0 == strcmp(pcKeyDup, "review_ref")) ||
                (0 == strcmp(pcKeyDup, "conversation_id")) || (0 == strcmp(pcKeyDup, "host")) ||
                (0 == strcmp(pcKeyDup, "orchestrator")) || (0 == strcmp(pcKeyDup, "transcript")) ||
                (0 == strcmp(pcKeyDup, "evidence_moment")) ||
                (0 == strcmp(pcKeyDup, "attribution_clarity")) ||
                (0 == strcmp(pcKeyDup, "coverage")) || (0 == strcmp(pcKeyDup, "tier")) ||
                (0 == strcmp(pcKeyDup, "doubles")) || (0 == strcmp(pcKeyDup, "source_chat")) ||
                (0 == strcmp(pcKeyDup, "boundary")) || (0 == strcmp(pcKeyDup, "user_quotes")) ||
                (0 == strcmp(pcKeyDup, "brief_design")) ||
                (0 == strcmp(pcKeyDup, "scale")) || (0 == strcmp(pcKeyDup, "parent_task")) ||
                (0 == strcmp(pcKeyDup, "expected_scale")) ||
                (0 == strcmp(pcKeyDup, "scale_override_ref")) ||
                (0 == strcmp(pcKeyDup, "lane")) ||
                (0 == strcmp(pcKeyDup, "design_review_ref")) ||
                (0 == strcmp(pcKeyDup, "escalation_ref")) ||
                (0 == strcmp(pcKeyDup, "work_cwd")) ||
                (0 == strcmp(pcKeyDup, "gap")) || (0 == strcmp(pcKeyDup, "resolution")) ||
                (0 == strcmp(pcKeyDup, "commit")) || (0 == strcmp(pcKeyDup, "issue")) ||
                (0 == strcmp(pcKeyDup, "u4b")) || (0 == strcmp(pcKeyDup, "u4b_note")) ||
                (0 == strcmp(pcKeyDup, "reason")) ||
                ((DM_TRUE == bIsReportGap) &&
                 ((0 == strcmp(pcKeyDup, "evidence")) || (0 == strcmp(pcKeyDup, "goal")) ||
                  (0 == strcmp(pcKeyDup, "note")) || (0 == strcmp(pcKeyDup, "step"))))))
      {
        (void)dao_json_obj_set(pstObj, pcKeyDup, dao_json_new_str(pcVal));
      }
      else if (NULL != pcKeyDup)
      {
        (void)dao_json_obj_set(pstObj, pcKeyDup, dao__parse_kv_value(pcVal));
      }
      dao_mem_free(pcKeyDup);
    }
  }
  if ((DAO_ERR_OK == eRc) && (DM_TRUE == bIsView) && (NULL == dao_json_obj_get(pstObj, "id")))
  {
    const dao_json_st *pstCard = dao_json_obj_get(pstObj, "card");
    if ((NULL != pstCard) && (DAO_JSON_STR == pstCard->eType) && (NULL != pstCard->u.pcStr))
    {
      (void)dao_json_obj_set(pstObj, "id", dao_json_new_str(pstCard->u.pcStr));
    }
  }
  if ((DAO_ERR_OK == eRc) && (DM_TRUE == pstOpt->bAsUser))
  {
    (void)dao_json_obj_set(pstObj, "as_user", dao_json_new_bool(DM_TRUE));
  }
  if ((DAO_ERR_OK == eRc) && (NULL != pstOpt->pcQuote))
  {
    (void)dao_json_obj_set(pstObj, "quote", dao_json_new_str(pstOpt->pcQuote));
  }
  if ((DAO_ERR_OK == eRc) && (NULL == dao_json_obj_get(pstObj, "model")))
  {
    char acModEnv[128];
    if ((NULL != pstOpt->pcModel) && ('\0' != pstOpt->pcModel[0]))
    {
      (void)dao_json_obj_set(pstObj, "model", dao_json_new_str(pstOpt->pcModel));
    }
    else if ((DM_OK == dao_plat_getenv("DAO_MODEL", acModEnv, sizeof(acModEnv))) &&
             ('\0' != acModEnv[0]))
    {
      (void)dao_json_obj_set(pstObj, "model", dao_json_new_str(acModEnv));
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_json_serialize(pstObj, DM_FALSE, pstArgsJson);
  }
  dao_json_free(pstObj);
  return eRc;
}

static int dao__write_export_out(dm_in const char *pcOutPath, dm_in const char *pcResJson)
{
  dao_json_st *pstDoc = NULL;
  const dao_json_st *pstContent = NULL;
  dao_error_st stErr;
  const char *pcSep = NULL;
  dao_sb_st stPrinted;

  dao_err_clear(&stErr);
  if (DAO_ERR_OK != dao_json_parse(pcResJson, &pstDoc, &stErr))
  {
    fprintf(stderr, "error: invalid export json: %s\n", stErr.acMessage);
    return 2;
  }
  pstContent = dao_json_obj_get(pstDoc, "content");
  if ((NULL == pstContent) || (DAO_JSON_STR != pstContent->eType))
  {
    puts(pcResJson);
    dao_json_free(pstDoc);
    return 0;
  }
  pcSep = dao_path_last_sep(pcOutPath);
  if (NULL != pcSep)
  {
    dao_sb_st stDir;
    dao_sb_init(&stDir);
    (void)dao_sb_append_n(&stDir, pcOutPath, (size_t)(pcSep - pcOutPath));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    dao_sb_free(&stDir);
  }
  if (DM_OK != dm_fs_write_atomic(pcOutPath, pstContent->u.pcStr, pstContent->uStrLen, 0644))
  {
    fprintf(stderr, "error: failed to write export file: %s\n", pcOutPath);
    dao_json_free(pstDoc);
    return 2;
  }
  (void)dao_json_obj_set(pstDoc, "content", dao_json_new_null());
  (void)dao_json_obj_set(pstDoc, "path", dao_json_new_str(pcOutPath));
  dao_sb_init(&stPrinted);
  (void)dao_json_serialize(pstDoc, DM_TRUE, &stPrinted);
  puts((NULL != stPrinted.pcData) ? stPrinted.pcData : "{}");
  dao_sb_free(&stPrinted);
  dao_json_free(pstDoc);
  return 0;
}

static void dao__print_tool_output(dm_in const dao__cli_opt_st *pstOpt,
                                   dm_in const dao_tool_spec_st *pstSp, dm_in const char *pcResJson)
{
  dao_json_st *pstDoc = NULL;
  dao_error_st stIgn;

  dao_err_clear(&stIgn);
  if ((0 == strcmp(pstSp->pcName, "dao_export")) && (DM_FALSE == pstOpt->bJson) &&
      (DAO_ERR_OK == dao_json_parse(pcResJson, &pstDoc, &stIgn)))
  {
    const dao_json_st *pstContent = dao_json_obj_get(pstDoc, "content");
    if ((NULL != pstContent) && (DAO_JSON_STR == pstContent->eType))
    {
      fputs(pstContent->u.pcStr, stdout);
      dao_json_free(pstDoc);
      return;
    }
    dao_json_free(pstDoc);
  }
  if ((0 == strcmp(pstSp->pcName, "dao_status")) && (DM_FALSE == pstOpt->bJson) &&
      (DAO_ERR_OK == dao_json_parse(pcResJson, &pstDoc, &stIgn)))
  {
    const dao_json_st *pstMd = dao_json_obj_get(pstDoc, "brief_md");
    if ((NULL != pstMd) && (DAO_JSON_STR == pstMd->eType))
    {
      fputs(pstMd->u.pcStr, stdout);
      dao_json_free(pstDoc);
      return;
    }
    dao_json_free(pstDoc);
  }
  puts((NULL != pcResJson) ? pcResJson : "{}");
  return;
}

static int dao__cmd_tool(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                         dm_in const char *pcFlow, dm_in int iArgc, dm_in char **ppcArgv)
{
  const dao_tool_spec_st *pstSp = dao_tools_find(ppcArgv[0]);
  dao_actor_st stAct;
  dao_ctx_st *pstCtx = NULL;
  dao_sb_st stArgsJson;
  dao_sb_st stOutJson;
  dao_call_req_st stReq;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iRet = 0;

  if (NULL == pstSp)
  {
    fprintf(stderr, "unknown subcommand: %s\n", ppcArgv[0]);
    return 1;
  }
  dao_err_clear(&stErr);
  if ((0 == strcmp(pstSp->pcName, "dao_export")) && (NULL != pstOpt->pcOut))
  {
    eRc = dao_export_check_out_path(pcRoot, pstOpt->pcOut, &stErr);
    if (DAO_ERR_OK != eRc)
    {
      dao__print_err(pstSp->pcName, eRc, &stErr);
      return dao_err_exit_code(eRc);
    }
  }
  eRc = dao_actor_from(pstOpt->pcRole, pstOpt->pcName, pstOpt->pcPlatform, &stAct, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    dao__print_err(pstSp->pcName, eRc, &stErr);
    return dao_err_exit_code(eRc);
  }
  dao_sb_init(&stArgsJson);
  dao_sb_init(&stOutJson);
  eRc = dao__build_tool_args(pstOpt, iArgc, ppcArgv, &stArgsJson, &stErr);
  if ((DAO_ERR_OK == eRc) && (DM_TRUE == dao_hub_should_forward(pstSp->pcName, pstOpt->bNoHub)))
  {
    dao_hub_fwd_req_st stFwd;
    memset(&stFwd, 0, sizeof(stFwd));
    stFwd.pcRoot = pcRoot;
    stFwd.pcTool = pstSp->pcName;
    stFwd.pcFlow = (0 == strcmp(pstSp->pcName, "dao_resolve_gap")) ? pstOpt->pcFlow : pcFlow;
    stFwd.pstActor = &stAct;
    stFwd.pcArgsJson = (NULL != stArgsJson.pcData) ? stArgsJson.pcData : "{}";
    eRc = dao_hub_forward_call(&stFwd, &stOutJson, &stErr);
  }
  else
  {
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_ctx_open(pcRoot, pcFlow, &pstCtx, &stErr);
    }
    if (DAO_ERR_OK == eRc)
    {
      memset(&stReq, 0, sizeof(stReq));
      stReq.pstCtx = pstCtx;
      stReq.pstActor = &stAct;
      stReq.pcTool = pstSp->pcName;
      stReq.pcArgsJson = (NULL != stArgsJson.pcData) ? stArgsJson.pcData : "{}";
      eRc = dao_call(&stReq, &stOutJson, &stErr);
    }
  }
  if (DAO_ERR_OK != eRc)
  {
    dao__print_err(pstSp->pcName, eRc, &stErr);
    iRet = dao_err_exit_code(eRc);
  }
  else if ((0 == strcmp(pstSp->pcName, "dao_export")) && (NULL != pstOpt->pcOut))
  {
    iRet = dao__write_export_out(pstOpt->pcOut, stOutJson.pcData);
  }
  else
  {
    dao__print_tool_output(pstOpt, pstSp, stOutJson.pcData);
    iRet = 0;
  }
  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgsJson);
  dao_sb_free(&stOutJson);
  dao_actor_free(&stAct);
  return iRet;
}

static bool_t dao__parse_port_str(dm_in const char *pcStr, dm_out uint16 *pu16Out)
{
  const char *pcCur = pcStr;
  unsigned long ulVal = 0u;

  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    return DM_FALSE;
  }
  while ('\0' != *pcCur)
  {
    if ((*pcCur < '0') || (*pcCur > '9'))
    {
      return DM_FALSE;
    }
    ulVal = ulVal * 10u + (unsigned long)(*pcCur - '0');
    if (ulVal > 65535u)
    {
      return DM_FALSE;
    }
    pcCur++;
  }
  *pu16Out = (uint16)ulVal;
  return DM_TRUE;
}

static int dao__cmd_serve(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                          dm_in const char *pcFlow, dm_in int iArgc, dm_in char **ppcArgv)
{
  dao_serve_opt_st stServeOpt;
  int iIdx = 0;

  memset(&stServeOpt, 0, sizeof(stServeOpt));
  stServeOpt.pcRoot = pcRoot;
  stServeOpt.pcFlow = pcFlow;
  stServeOpt.u16Port = (DM_TRUE == pstOpt->bHasPort) ? pstOpt->u16Port : 8765u;
  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    if ((0 == strcmp(ppcArgv[iIdx], "--port")) && (iIdx + 1 < iArgc))
    {
      if (DM_FALSE == dao__parse_port_str(ppcArgv[++iIdx], &stServeOpt.u16Port))
      {
        fprintf(stderr, "error: invalid --port\n");
        return 1;
      }
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--code-port")) && (iIdx + 1 < iArgc))
    {
      if (DM_FALSE == dao__parse_port_str(ppcArgv[++iIdx], &stServeOpt.u16CodePort))
      {
        fprintf(stderr, "error: invalid --code-port\n");
        return 1;
      }
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--video-port")) && (iIdx + 1 < iArgc))
    {
      if (DM_FALSE == dao__parse_port_str(ppcArgv[++iIdx], &stServeOpt.u16VideoPort))
      {
        fprintf(stderr, "error: invalid --video-port\n");
        return 1;
      }
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--bind"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr, "error: --bind requires an IP address\n");
        return 1;
      }
      stServeOpt.pcBind = ppcArgv[++iIdx];
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--allow-host"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr, "error: --allow-host requires a comma-separated host list\n");
        return 1;
      }
      stServeOpt.pcAllowHosts = ppcArgv[++iIdx];
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--hub-token-file"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr, "error: --hub-token-file requires a file path\n");
        return 1;
      }
      stServeOpt.pcHubTokenFile = ppcArgv[++iIdx];
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--hub-propose-token-file"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr, "error: --hub-propose-token-file requires a file path\n");
        return 1;
      }
      stServeOpt.pcHubProposeFile = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--hub-token")) ||
             (0 == strncmp(ppcArgv[iIdx], "--hub-token=", 12u)))
    {
      fprintf(stderr,
              "error: --hub-token is forbidden for security; use --hub-token-file or "
              "DAO_HUB_TOKEN env\n");
      return 1;
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--exit-on-stdin-eof"))
    {
      stServeOpt.bExitOnStdinEof = DM_TRUE;
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--no-auto-sidecar"))
    {
      stServeOpt.bNoAutoSidecar = DM_TRUE;
    }
  }
  return dao_serve_run_opt(&stServeOpt);
}

static int dao__cmd_serve_token(dm_in const dao__cli_opt_st *pstOpt, dm_in int iArgc,
                                dm_in char **ppcArgv)
{
  uint16 u16Port = (DM_TRUE == pstOpt->bHasPort) ? pstOpt->u16Port : 8765u;
  dao_role_et eRole = DAO_ROLE_POST;
  dao_sb_st stTok;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iIdx = 0;

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    if ((0 == strcmp(ppcArgv[iIdx], "--port")) && (iIdx + 1 < iArgc))
    {
      if (DM_FALSE == dao__parse_port_str(ppcArgv[++iIdx], &u16Port))
      {
        fprintf(stderr, "error: invalid --port\n");
        return 1;
      }
    }
  }
  dao_err_clear(&stErr);
  if ((NULL != pstOpt->pcRole) && ('\0' != pstOpt->pcRole[0]))
  {
    if (DM_FALSE == dao_role_parse(pstOpt->pcRole, &eRole))
    {
      fprintf(stderr, "error: invalid --role: %s\n", pstOpt->pcRole);
      return 1;
    }
  }
  else if ((NULL != pstOpt->pcName) && ('\0' != pstOpt->pcName[0]))
  {
    eRole = DAO_ROLE_POST;
  }
  else
  {
    eRole = DAO_ROLE_DIRECTOR;
  }
  dao_sb_init(&stTok);
  eRc = dao_serve_token_read_for(u16Port, eRole, pstOpt->pcName, &stTok, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    dao_sb_free(&stTok);
    return dao_err_exit_code(eRc);
  }
  puts((NULL != stTok.pcData) ? stTok.pcData : "");
  dao_sb_free(&stTok);
  return 0;
}

static int dao__cmd_sync(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                         dm_in const char *pcFlow, dm_in int iArgc, dm_in char **ppcArgv)
{
  const char *pcFrom = NULL;
  dao_sync_report_st stRep;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iIdx = 0;

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    if ((0 == strcmp(ppcArgv[iIdx], "--from")) && (iIdx + 1 < iArgc))
    {
      pcFrom = ppcArgv[++iIdx];
    }
    else if (NULL == pcFrom)
    {
      pcFrom = ppcArgv[iIdx];
    }
  }
  if (NULL == pcFrom)
  {
    fprintf(stderr, "usage: dao sync --from <dir_or_jsonl>\n");
    return 1;
  }
  dao_err_clear(&stErr);
  eRc = dao_sync_from(pcRoot, pcFlow, pcFrom, &stRep, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"ok\": true, \"files_scanned\": %zu, \"files_updated\": %zu, "
           "\"events_added\": %zu, \"events_skipped\": %zu}\n",
           stRep.uFilesScanned, stRep.uFilesUpdated, stRep.uEventsAdded, stRep.uEventsSkipped);
  }
  else
  {
    printf("[dao sync] files=%zu updated=%zu added=%zu skipped=%zu\n", stRep.uFilesScanned,
           stRep.uFilesUpdated, stRep.uEventsAdded, stRep.uEventsSkipped);
  }
  dao_sync_report_free(&stRep);
  return 0;
}

static bool_t dao__probe_jset_owned(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                    dm_in dao_json_st *pstVal)
{
  if ((NULL == pstObj) || (NULL == pcKey) || (NULL == pstVal))
  {
    dao_json_free(pstVal);
    return DM_FALSE;
  }
  if (DAO_ERR_OK != dao_json_obj_set(pstObj, pcKey, pstVal))
  {
    dao_json_free(pstVal);
    return DM_FALSE;
  }
  return DM_TRUE;
}

static int dao__probe_apply_usage(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                                  dm_in const char *pcFlow, dm_in const char *pcTask,
                                  dm_in const dao_probe_res_st *pstRes, dm_out bool_t *pbApplied,
                                  dm_out char *pcReasonCode, dm_in size_t uReasonCodeCap,
                                  dm_out char *pcReason, dm_in size_t uReasonCap)
{
  dao_actor_st stAct;
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstArgsObj = NULL;
  dao_json_st *pstResp = NULL;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_call_req_st stReq;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bBuildOk = DM_TRUE;

  if (NULL != pbApplied)
  {
    *pbApplied = DM_FALSE;
  }
  if ((NULL != pcReasonCode) && (uReasonCodeCap > 0u))
  {
    pcReasonCode[0] = '\0';
  }
  if ((NULL != pcReason) && (uReasonCap > 0u))
  {
    pcReason[0] = '\0';
  }
  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    fprintf(stderr, "error: usage-probe --apply requires a valid dao repo root\n");
    return 1;
  }
  if ((NULL == pcTask) || ('\0' == pcTask[0]))
  {
    fprintf(stderr, "error: usage-probe --apply requires a non-empty --task id\n");
    return dao_err_exit_code(DAO_ERR_ARGS);
  }
  dao_err_clear(&stErr);
  eRc = dao_actor_from(pstOpt->pcRole, pstOpt->pcName, pstOpt->pcPlatform, &stAct, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  eRc = dao_ctx_open(pcRoot, pcFlow, &pstCtx, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_actor_free(&stAct);
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  pstArgsObj = dao_json_new_obj();
  if (NULL == pstArgsObj)
  {
    bBuildOk = DM_FALSE;
  }
  if (DM_TRUE == bBuildOk)
  {
    bBuildOk = dao__probe_jset_owned(pstArgsObj, "task", dao_json_new_str(pcTask));
  }
  if (DM_TRUE == bBuildOk)
  {
    bBuildOk = dao__probe_jset_owned(pstArgsObj, "current_context",
                                     dao_json_new_int((int64)pstRes->u64CurrentContext));
  }
  if (DM_TRUE == bBuildOk)
  {
    bBuildOk = dao__probe_jset_owned(pstArgsObj, "peak_context",
                                     dao_json_new_int((int64)pstRes->u64PeakContext));
  }
  if (DM_TRUE == bBuildOk)
  {
    bBuildOk = dao__probe_jset_owned(pstArgsObj, "compact_count",
                                     dao_json_new_int((int64)pstRes->u32Compacts));
  }
  if (DM_TRUE == bBuildOk)
  {
    bBuildOk = dao__probe_jset_owned(pstArgsObj, "turns", dao_json_new_int((int64)pstRes->u32Turns));
  }
  if ((DM_TRUE == bBuildOk) && ('\0' != pstRes->acModel[0]))
  {
    bBuildOk = dao__probe_jset_owned(pstArgsObj, "model", dao_json_new_str(pstRes->acModel));
  }
  if ((DM_TRUE == bBuildOk) && ('\0' != pstRes->acSessionId[0]))
  {
    bBuildOk =
        dao__probe_jset_owned(pstArgsObj, "session_id", dao_json_new_str(pstRes->acSessionId));
  }
  if (DM_TRUE == bBuildOk)
  {
    bBuildOk = dao__probe_jset_owned(pstArgsObj, "add", dao_json_new_bool(DM_FALSE));
  }

  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  if ((DM_FALSE == bBuildOk) || (DAO_ERR_OK != dao_json_serialize(pstArgsObj, DM_FALSE, &stArgs)) ||
      (NULL == stArgs.pcData) || ('\0' == stArgs.pcData[0]))
  {
    dao_json_free(pstArgsObj);
    dao_sb_free(&stArgs);
    dao_sb_free(&stOut);
    dao_ctx_free(pstCtx);
    dao_actor_free(&stAct);
    fprintf(stderr, "error: out of memory preparing usage-probe --apply arguments\n");
    return dao_err_exit_code(DAO_ERR_IO);
  }
  dao_json_free(pstArgsObj);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = &stAct;
  stReq.pcTool = "dao_usage";
  stReq.pcArgsJson = stArgs.pcData;
  eRc = dao_call(&stReq, &stOut, &stErr);
  if ((DAO_ERR_OK == eRc) && (NULL != stOut.pcData) && ('\0' != stOut.pcData[0]))
  {
    dao_error_st stParseErr;
    dao_err_clear(&stParseErr);
    if ((DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstResp, &stParseErr)) && (NULL != pstResp))
    {
      const dao_json_st *pstRec = dao_json_obj_get(pstResp, "recorded");
      const dao_json_st *pstRcCode = dao_json_obj_get(pstResp, "reason_code");
      const dao_json_st *pstRsn = dao_json_obj_get(pstResp, "reason");
      bool_t bRec = ((NULL != pstRec) && (DAO_JSON_BOOL == pstRec->eType)) ? pstRec->u.bVal
                                                                           : DM_FALSE;
      if (NULL != pbApplied)
      {
        *pbApplied = bRec;
      }
      if ((NULL != pcReasonCode) && (uReasonCodeCap > 0u) && (NULL != pstRcCode) &&
          (DAO_JSON_STR == pstRcCode->eType) && (NULL != pstRcCode->u.pcStr))
      {
        snprintf(pcReasonCode, uReasonCodeCap, "%s", pstRcCode->u.pcStr);
      }
      if ((NULL != pcReason) && (uReasonCap > 0u) && (NULL != pstRsn) &&
          (DAO_JSON_STR == pstRsn->eType) && (NULL != pstRsn->u.pcStr))
      {
        snprintf(pcReason, uReasonCap, "%s", pstRsn->u.pcStr);
      }
      dao_json_free(pstResp);
    }
  }
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stAct);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  return 0;
}

static int dao__cmd_usage_probe(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                                dm_in const char *pcFlow, dm_in int iArgc, dm_in char **ppcArgv)
{
  const char *pcTranscript = NULL;
  const char *pcConvId = NULL;
  const char *pcHost = NULL;
  const char *pcOrch = NULL;
  const char *pcCwd = NULL;
  const char *pcTask = NULL;
  bool_t bApply = DM_FALSE;
  bool_t bApplied = DM_FALSE;
  char acApplyReasonCode[64];
  char acApplyReason[256];
  dao_probe_locate_req_st stLocReq;
  dao_sb_st stPath;
  dao_config_st stCfg;
  dao_error_st stErr;
  dao_probe_res_st stRes;
  int iIdx = 0;

  acApplyReasonCode[0] = '\0';
  acApplyReason[0] = '\0';

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    if ((0 == strcmp(ppcArgv[iIdx], "--transcript")) && (iIdx + 1 < iArgc))
    {
      pcTranscript = ppcArgv[++iIdx];
    }
    else if (((0 == strcmp(ppcArgv[iIdx], "--conversation-id")) ||
              (0 == strcmp(ppcArgv[iIdx], "--conversation_id"))) &&
             (iIdx + 1 < iArgc))
    {
      pcConvId = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--host")) && (iIdx + 1 < iArgc))
    {
      pcHost = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--orchestrator")) && (iIdx + 1 < iArgc))
    {
      pcOrch = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--cwd")) && (iIdx + 1 < iArgc))
    {
      pcCwd = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(ppcArgv[iIdx], "--task")) && (iIdx + 1 < iArgc))
    {
      pcTask = ppcArgv[++iIdx];
    }
    else if (0 == strcmp(ppcArgv[iIdx], "--apply"))
    {
      bApply = DM_TRUE;
    }
    else if ((NULL == pcTranscript) && ('-' != ppcArgv[iIdx][0]))
    {
      pcTranscript = ppcArgv[iIdx];
    }
  }
  dao_err_clear(&stErr);
  if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    if (DAO_ERR_OK != dao_config_load(pcRoot, pcFlow, &stCfg, &stErr))
    {
      (void)dao_config_default(&stCfg);
    }
  }
  else
  {
    (void)dao_config_default(&stCfg);
  }
  memset(&stLocReq, 0, sizeof(stLocReq));
  stLocReq.pcExplicit = pcTranscript;
  stLocReq.pcConversationId = pcConvId;
  stLocReq.pcHost = pcHost;
  stLocReq.pcCwd = pcCwd;
  stLocReq.pcOrchestrator = pcOrch;
  memset(&stRes, 0, sizeof(stRes));
  if (DM_FALSE == dao_probe_run_ex(&stLocReq, &stCfg.stCtxHealth, pcRoot, &stRes, &stPath))
  {
    dao_config_free(&stCfg);
    dao_sb_free(&stPath);
    if ((NULL != pcTranscript) && ('\0' != pcTranscript[0]))
    {
      fprintf(stderr, "error: cannot read transcript: %s\n", pcTranscript);
      return 2;
    }
    if ((NULL != pcConvId) && ('\0' != pcConvId[0]))
    {
      fprintf(stderr, "error: transcript not found for conversation_id: %s\n", pcConvId);
      return 1;
    }
    fprintf(stderr,
            "error: no transcript located (pass --transcript <path> or --conversation-id <id> "
            "or set OPENCODE_SESSION_ID / CODEX_SESSION_ID / ANTIGRAVITY_CONVERSATION_ID / "
            "DAO_TRANSCRIPT_PATH)\n");
    return 1;
  }
  if ((DM_TRUE == bApply) && (NULL != pcTask) && ('\0' != pcTask[0]))
  {
    int iRc = dao__probe_apply_usage(pstOpt, pcRoot, pcFlow, pcTask, &stRes, &bApplied,
                                     acApplyReasonCode, sizeof(acApplyReasonCode), acApplyReason,
                                     sizeof(acApplyReason));
    if (0 != iRc)
    {
      dao_config_free(&stCfg);
      dao_sb_free(&stPath);
      return iRc;
    }
  }
  printf("{\"ok\":true,\"transcript\":");
  dao__print_json_str(stPath.pcData);
  if ('\0' != stRes.acProbeSource[0])
  {
    printf(",\"probe_source\":");
    dao__print_json_str(stRes.acProbeSource);
  }
  printf(",\"lines\":%zu,\"turns\":%u,\"compact_count\":%u,\"current_context\":%llu,"
         "\"peak_context\":%llu,\"context_zone\":\"%s\",\"overweight\":%s,\"applied\":%s",
         stRes.uLines, (unsigned)stRes.u32Turns, (unsigned)stRes.u32Compacts,
         (unsigned long long)stRes.u64CurrentContext, (unsigned long long)stRes.u64PeakContext,
         dao_probe_zone_str(stRes.eZone), (stRes.u32Compacts >= 1u) ? "true" : "false",
         (DM_TRUE == bApplied) ? "true" : "false");
  if ((DM_TRUE == bApply) && (NULL != pcTask) && ('\0' != pcTask[0]) && (DM_FALSE == bApplied))
  {
    if ('\0' != acApplyReasonCode[0])
    {
      printf(",\"apply_reason_code\":");
      dao__print_json_str(acApplyReasonCode);
    }
    if ('\0' != acApplyReason[0])
    {
      printf(",\"apply_reason\":");
      dao__print_json_str(acApplyReason);
    }
  }
  if (DM_TRUE == stRes.bPreCompactWarn)
  {
    printf(",\"pre_compact_alert\":\"PRE_COMPACT_SYNC_ADVISED\"");
  }
  if (DAO_ZONE_RED == stRes.eZone)
  {
    printf(",\"handoff_alert\":\"RED_ZONE_HANDOFF_REQUIRED\"");
  }
  if ('\0' != stRes.acModel[0])
  {
    printf(",\"model\":");
    dao__print_json_str(stRes.acModel);
  }
  if ('\0' != stRes.acSessionId[0])
  {
    printf(",\"session_id\":");
    dao__print_json_str(stRes.acSessionId);
  }
  if ((NULL != pcTask) && ('\0' != pcTask[0]))
  {
    printf(",\"task\":");
    dao__print_json_str(pcTask);
  }
  if ('\0' != stRes.acHost[0])
  {
    printf(",\"host\":");
    dao__print_json_str(stRes.acHost);
  }
  printf(",\"orchestrator\":");
  dao__print_json_str(('\0' != stRes.acOrchestrator[0]) ? stRes.acOrchestrator : "none");
  printf(",\"runtime\":");
  dao__print_json_str(('\0' != stRes.acRuntime[0]) ? stRes.acRuntime : "unknown");
  {
    dao_json_st *pstWrap = dao_json_new_obj();
    const dao_json_st *pstAh = NULL;
    dao_sb_st stAhJson;
    dao_probe_build_active_harness(&stCfg, stRes.acOrchestrator, stRes.acRuntime, pstWrap);
    pstAh = dao_json_obj_get(pstWrap, "active_harness");
    dao_sb_init(&stAhJson);
    if ((NULL != pstAh) && (DAO_ERR_OK == dao_json_serialize(pstAh, DM_FALSE, &stAhJson)) &&
        (stAhJson.uLen > 0u))
    {
      printf(",\"active_harness\":%s", stAhJson.pcData);
    }
    dao_sb_free(&stAhJson);
    dao_json_free(pstWrap);
  }
  puts("}");
  dao_config_free(&stCfg);
  dao_sb_free(&stPath);
  return 0;
}

static int dao__cmd_mcp(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                        dm_in const char *pcFlow)
{
  dao_actor_st stAct;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iRet = 0;

  dao_err_clear(&stErr);
  eRc = dao_actor_from(pstOpt->pcRole, pstOpt->pcName,
                       (NULL != pstOpt->pcPlatform) ? pstOpt->pcPlatform : "mcp", &stAct, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  iRet = dao_mcp_serve(pcRoot, pcFlow, &stAct, pstOpt->bDebugLog, pstOpt->bAllTools);
  dao_actor_free(&stAct);
  return iRet;
}

static bool_t dao__has_kv_or_task_args(dm_in const dao__cli_opt_st *pstOpt, dm_in int iArgc,
                                       dm_in char **ppcArgv)
{
  int iIdx = 0;

  if (NULL != pstOpt->pcArgsJson)
  {
    return DM_TRUE;
  }
  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    if ((NULL != strchr(ppcArgv[iIdx], '=')) || (0 == strcmp(ppcArgv[iIdx], "-")) ||
        (0 == strcmp(ppcArgv[iIdx], "--task")))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

typedef struct dao__help_entry
{
  const char *pcCmd;
  const char *pcTool;
  const char *pcUsage;
  const char *pcExample;
} dao__help_entry_st;

static void dao__norm_tool_name(dm_in const char *pcSub, dm_out char *pcOut, dm_in size_t uCap)
{
  size_t uW = 0u;
  size_t uI = 0u;
  const char *pcSrc = pcSub;

  if (0 != strncmp(pcSrc, "dao_", 4u))
  {
    (void)snprintf(pcOut, uCap, "dao_");
    uW = strlen(pcOut);
  }
  for (uI = 0u; ('\0' != pcSrc[uI]) && (uW + 1u < uCap); uI++)
  {
    pcOut[uW++] = ('-' == pcSrc[uI]) ? '_' : pcSrc[uI];
  }
  pcOut[uW] = '\0';
  return;
}

static int dao__cmd_help(dm_in const char *pcSub)
{
  static const dao__help_entry_st s_astHelp[] = {
      {"start-task", "dao_start_task",
       "dao start-task episode=<ep> subtask=<name> goal=<goal> [kind=固定|创新] [stage=S4]",
       "dao --role 岗位 --name 画面·v1 start-task episode=ep01 subtask=出图 goal=分镜首帧"},
      {"select", "dao_select",
       "dao select task=<T> card=<id> reason=<why> [expected=<exp>] [preconditions='[...]']",
       "dao select task=T-01 card=dao-quality reason=匹配本期核心目标 expected=首帧一致"},
      {"search", "dao_search",
       "dao search <query> [--layer L] [--limit N]  |  dao search query=<q> task=<T> [limit=10]",
       "dao search query=构图 task=T-01 limit=10"},
      {"view", "dao_view",
       "dao view <card_id> [task=<T>|--task <T>] [--brief|--full|--raw]  |  "
       "dao view id=<id>|card=<id> [task=<T>] [sections='[...]'] [--full]",
       "dao view fa-shot task=T-01 --full"},
      {"skip", "dao_skip", "dao skip task=<T> layer=<法|术|器> reason=<why> [evidence='[...]']",
       "dao skip task=T-01 layer=器 reason=纯文案任务无需器卡"},
      {"nocard", "dao_nocard", "dao nocard task=<T> layer=<层> reason=<why> method=<做法>",
       "dao nocard task=T-01 layer=术 reason=库里无此技法 method=手动对齐首尾帧"},
      {"check", NULL, "dao check [--all-flows] [--prose-audit] [--json]",
       "dao check --all-flows  |  dao --flow code-flow check --prose-audit"},
      {"report-gap", "dao_report_gap",
       "dao report-gap [kind=缺卡|能力缺口] [task=<T>] [layer=<道|法|术|器|势>] [card=<id>] "
       "[step=<步骤>] [goal=<目标>] [note=<说明>] [source_chat=<来源对话>] "
       "[evidence=<现场证据>] [boundary=<反一刀切边界>] [user_quotes=<用户原话摘录|N/A>]",
       "dao --flow ti report-gap layer=势 goal=补跨流收敛规则 source_chat=壁纸 "
       "evidence=实测6/40漏收 boundary=仅适用体层治理不改业务流"},
      {"resolve-gap", "dao_resolve_gap",
       "dao resolve-gap gap=<G-...> resolution=<已落地|已合并|不采纳|重复> reason=<理由> "
       "[commit=<sha>] [issue=<ID>] [u4b=PASS|SKIP_CLOSED|SKIP_USER] [u4b_note=<说明>]",
       "dao --role 总监 resolve-gap gap=G1218-073720-DEVHOST resolution=已落地 "
       "reason=已完成落地验收 issue=DAO-088 u4b=PASS u4b_note=原提案对话回审通过"},
      {"backfill", "dao_backfill",
       "dao backfill task=<T> achieved=<达到|部分|没达到> effect=<1..5> result=<desc> "
       "[checklist='{\"card\":[1,2]}'] [not_applicable='{\"card\":[3]}'] [evidence='[...]']",
       "dao backfill task=T-01 achieved=达到 effect=4 result=完成 "
       "checklist='{\"qi-x\":[1,2]}' not_applicable='{\"qi-x\":[3]}'"},
      {"finish", "dao_finish",
       "dao finish task=<T> outputs='[{\"path\":\"...\"}]' | no_output_reason=<why> "
       "[checklist='{\"card\":[1,2]}'] [not_applicable='{\"card\":[3]}'] "
       "[evidence.<gate>=<text>|waive.<gate>=<reason>|gate_evidence='{...}'|waive='{...}'] "
       "[coverage=<done/total>] [tier=<L1|L2|L3|L3-script|L3-live>] [doubles=<none|loopback|mock|partial>]",
       "dao finish task=T-01 outputs='[{\"path\":\"out/shot01.png\"}]' "
       "evidence.G-no-stub='scan; exit=0' coverage=40/40 tier=L3 doubles=none"},
      {"review", "dao_review",
       "dao review task=<T> verdict=<通过|退回|好用|要补|不能用|肯定|问题> [rating=1..5] "
       "[severe=true] [prior_p0_closed=true] [tolerance_ref=S-*] [note=<评语>] [problem='{...}'] "
       "[problems='[{\"phenomenon\":\"...\",\"reason\":\"...\",\"level\":\"P0|P1\","
       "\"root_cause_key\":\"...\"}]']",
       "dao --role 质检 --name 质检·q1 review task=T-01 verdict=退回 prior_p0_closed=true "
       "problems='[{\"phenomenon\":\"超时误判通过\",\"reason\":\"代码缺陷\",\"level\":\"P0\","
       "\"root_cause_key\":\"sim-timeout-pass\"}]'"},
      {"judge", "dao_judge", "dao judge judgment=<J> answer='{...}' [note=<说明>]",
       "dao --role 总监 judge judgment=J-01 answer='{\"allow\":true}' note=同意跳层"},
      {"draft", "dao_draft",
       "dao draft kind=<新卡|改卡|退役|合并|替换|改配置> what=<改了什么> [card=<id>] "
       "[change=措辞|实质] [root_cause=...] [observe=...] [positive=...] [negative=...] "
       "[guardrail=...] [content=<md>]",
       "dao --role 总监 draft kind=新卡 what=补分镜卡 root_cause=缺卡 observe=下期观察 "
       "content='---\\n...'"},
      {"batch-draft", "dao_batch_draft",
       "dao batch-draft [from_git=<ref>] [files='[...]'] [cards='[...]'] what=<摘要> "
       "[change=措辞|实质] [domain=体|用] [level=小|中|严重] [episode=<ep>]",
       "dao --flow ti --role 岗位 batch-draft from_git=dao-v5 what=DAO-088全量同步"},
      {"approve", "dao_approve",
       "dao approve draft=<D> decision=<批准|驳回|定等级> [level=小|中|严重] "
       "[review_ref=<R-...>] [note=<说明>]",
       "dao --role 总监 approve draft=D-01 decision=批准 review_ref=R-01 note=核验通过"},
      {"write", "dao_write", "dao write draft=<D> [repair=true] [sync_only=true]",
       "dao --role 岗位 write draft=D-01"},
      {"queue", "dao_queue",
       "dao queue [section=<drafts|judgments|triggers|gaps|missing|stop_work>] "
       "[page=1] [page_size=20] [include_quiet=true] [all=true] [--all-flows]",
       "dao queue  |  dao queue --all-flows  |  dao queue section=triggers include_quiet=true"},
      {"status", "dao_status", "dao status [episode=<ep>]", "dao status episode=ep01"},
      {"report", "dao_report",
       "dao report kind=<变更|总账|漏填|不再过问|自动处理|体卡统计|交付体征|delivery_brief|自查体检|self_audit> [episode=<ep>]",
       "dao --role 质检 report kind=交付体征 episode=ep01"},
      {"self-audit", NULL,
       "dao self-audit [--all-flows|--flow <f>] [--window-hours <N>] [--fail-on-p0] [--json]",
       "dao --role 总监 self-audit --all-flows --json"},
      {"export", "dao_export",
       "dao export episode=<ep> [format=md|html] [role=<post>] [--out <file.md|.html>]",
       "dao export episode=ep01 format=html --out /tmp/ep01.html"},
      {"usage-probe", NULL,
       "dao usage-probe [--transcript <path>] [--conversation-id <id>] [--host <h>] [--task <T> --apply]",
       "dao usage-probe  # 自动探测当前 Antigravity / Codex 会话水位"},
      {"oss-check", NULL,
       "dao oss-check [--target <dir>] [--terms-file <path>] [--exclude <dir>] "
       "[--include <dir>] [--max-file-bytes <N>] [--json]",
       "dao oss-check --json  |  dao oss-check --target /path/to/repo --terms-file terms.toml --json"},
      {"couple-check", NULL,
       "dao couple-check [--repo <dir>] [--base <ref>] [--staged] [--config <path>] [--strict] "
       "[--diff-fidelity] [--allow-skip <reason>] [--json]",
       "dao couple-check --staged --strict  |  dao couple-check --base A..B --diff-fidelity --json"},
      {"major-gate-check", NULL,
       "dao major-gate-check --repo <dir> --mode <merge|install|push> [--policy-root <dir>] "
       "[--target-branch <br>] [--source-branch <br>] [--boss-major-approval <S-ID>] [--host-prod] [--json]",
       "dao major-gate-check --repo . --mode install --host-prod --json"},
      {"check-prose", NULL,
       "dao check-prose [--file <p>|--text <s>|--stdin|--templates] [--mode report|template] "
       "[--release-context] [--strict] [--dict <toml>] [--json]",
       "dao check-prose --templates --strict  |  dao check-prose --text \"...\" --strict --json"},
      {"preflight", NULL,
       "dao preflight [task=<T> [tier=...] [doubles=...] [outputs=...] [--neg-proof <s>] | --cards <csv>] [--json]",
       "dao preflight task=T1230-... --neg-proof \"invalid input rejected\"  |  dao preflight --cards a,b"},
      {"init-flow", NULL,
       "dao [--root <dir>] init-flow <flow-name> [--title \"<中文名>\"] "
       "[--roles \"角色1,角色2,...\"] [--force] [--json]",
       "dao --root \"$DAO_ROOT\" init-flow demo-flow --title \"演示流\" "
       "--roles \"规划,执行,质检\""},
      {"serve", NULL,
       "dao serve [--port <port>] [--bind <ip>] [--allow-host <csv>] "
       "[--hub-token-file <path>] [--hub-propose-token-file <path>] [--exit-on-stdin-eof]",
       "dao --root . --flow ti serve --bind <LAN_IP> --port 8765 --hub-token-file <path>"}};
  const dao__help_entry_st *pstHit = NULL;
  const dao_tool_spec_st *pstSpec = NULL;
  char acTool[96];
  size_t uI = 0u;

  if ((NULL == pcSub) || ('\0' == pcSub[0]))
  {
    dao__print_usage();
    return 0;
  }
  dao__norm_tool_name(pcSub, acTool, sizeof(acTool));
  for (uI = 0u; uI < (sizeof(s_astHelp) / sizeof(s_astHelp[0])); uI++)
  {
    if ((0 == strcmp(pcSub, s_astHelp[uI].pcCmd)) ||
        ((NULL != s_astHelp[uI].pcTool) && (0 == strcmp(acTool, s_astHelp[uI].pcTool))))
    {
      pstHit = &s_astHelp[uI];
      break;
    }
  }
  pstSpec = dao_tools_find(acTool);
  if ((NULL == pstHit) && (NULL == pstSpec))
  {
    fprintf(stderr, "unknown subcommand/tool: %s (run 'dao -h' for overview)\n", pcSub);
    return 1;
  }
  if (NULL != pstHit)
  {
    printf("Command:  %s", pstHit->pcCmd);
    if (NULL != pstHit->pcTool)
    {
      printf(" (%s)", pstHit->pcTool);
    }
    printf("\nUsage:    %s\nExample:  %s\n", pstHit->pcUsage, pstHit->pcExample);
  }
  else
  {
    printf("Tool:     %s\n", pstSpec->pcName);
  }
  if (NULL != pstSpec)
  {
    printf("Summary:  %s\n", (NULL != pstSpec->pcSummary) ? pstSpec->pcSummary : "");
    if (pstSpec->uParamLen > 0u)
    {
      puts("Params:");
      for (uI = 0u; uI < pstSpec->uParamLen; uI++)
      {
        const dao_tool_param_st *pstP = &pstSpec->pstParams[uI];
        printf("  %-18s (%s, %s)  %s\n", pstP->pcName, pstP->pcType,
               (DM_TRUE == pstP->bRequired) ? "required" : "optional",
               (NULL != pstP->pcDesc) ? pstP->pcDesc : "");
      }
    }
  }
  return 0;
}

static bool_t dao__want_sub_help(dm_in int iRest, dm_in char **ppcRest, dm_out const char **ppcSub)
{
  int iIdx = 0;

  *ppcSub = NULL;
  if (iRest <= 0)
  {
    return DM_FALSE;
  }
  if (0 == strcmp(ppcRest[0], "help"))
  {
    *ppcSub = (iRest >= 2) ? ppcRest[1] : NULL;
    return DM_TRUE;
  }
  for (iIdx = 1; iIdx < iRest; iIdx++)
  {
    if ((0 == strcmp(ppcRest[iIdx], "-h")) || (0 == strcmp(ppcRest[iIdx], "--help")))
    {
      *ppcSub = ppcRest[0];
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static int dao__parse_global_opts(dm_in int iArgc, dm_in char **ppcArgv,
                                  dm_io dao__cli_opt_st *pstOpt, dm_out char **ppcRest,
                                  dm_out int *piRest)
{
  int iIdx = 0;
  int iRest = 0;

  for (iIdx = 1; iIdx < iArgc; iIdx++)
  {
    const char *pcA = ppcArgv[iIdx];
    if ((0 == strcmp(pcA, "--root")) && (iIdx + 1 < iArgc))
    {
      pstOpt->pcRoot = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(pcA, "--flow")) && (iIdx + 1 < iArgc))
    {
      pstOpt->pcFlow = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(pcA, "--role")) && (iIdx + 1 < iArgc))
    {
      pstOpt->pcRole = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(pcA, "--name")) && (iIdx + 1 < iArgc))
    {
      pstOpt->pcName = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(pcA, "--platform")) && (iIdx + 1 < iArgc))
    {
      pstOpt->pcPlatform = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(pcA, "--model")) && (iIdx + 1 < iArgc))
    {
      pstOpt->pcModel = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(pcA, "--quote")) && (iIdx + 1 < iArgc))
    {
      pstOpt->pcQuote = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(pcA, "--out")) && (iIdx + 1 < iArgc))
    {
      pstOpt->pcOut = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(pcA, "--args")) && (iIdx + 1 < iArgc))
    {
      pstOpt->pcArgsJson = ppcArgv[++iIdx];
    }
    else if ((0 == strcmp(pcA, "--port")) && (iIdx + 1 < iArgc))
    {
      if (DM_TRUE == dao__parse_port_str(ppcArgv[++iIdx], &pstOpt->u16Port))
      {
        pstOpt->bHasPort = DM_TRUE;
      }
      else
      {
        ppcRest[iRest++] = (char *)"--port";
        ppcRest[iRest++] = ppcArgv[iIdx];
      }
    }
    else if (0 == strcmp(pcA, "--as-user"))
    {
      pstOpt->bAsUser = DM_TRUE;
    }
    else if (0 == strcmp(pcA, "--debug-log"))
    {
      pstOpt->bDebugLog = DM_TRUE;
    }
    else if (0 == strcmp(pcA, "--all-tools"))
    {
      pstOpt->bAllTools = DM_TRUE;
    }
    else if (0 == strcmp(pcA, "--core-tools-only"))
    {
      pstOpt->bAllTools = DM_FALSE;
    }
    else if (0 == strcmp(pcA, "--no-hub"))
    {
      pstOpt->bNoHub = DM_TRUE;
    }
    else if (0 == strcmp(pcA, "--json"))
    {
      if ((iIdx + 1 < iArgc) && (DM_TRUE == dao__looks_like_json_obj(ppcArgv[iIdx + 1])))
      {
        pstOpt->pcArgsJson = ppcArgv[++iIdx];
      }
      else
      {
        pstOpt->bJson = DM_TRUE;
      }
    }
    else if ((0 == strcmp(pcA, "-h")) || (0 == strcmp(pcA, "--help")))
    {
      if (0 == iRest)
      {
        dao__print_usage();
        return 1;
      }
      ppcRest[iRest++] = ppcArgv[iIdx];
    }
    else if ((0 == strcmp(pcA, "-V")) || (0 == strcmp(pcA, "--version")))
    {
      puts("dao " DAO_VERSION_STR);
      return 1;
    }
    else
    {
      ppcRest[iRest++] = ppcArgv[iIdx];
    }
  }
  *piRest = iRest;
  return 0;
}

static int dao__cmd_lock(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                         dm_in int iArgc, dm_in char **ppcArgv)
{
  const char *pcReason = NULL;
  const char *pcBy = (NULL != pstOpt->pcName) ? pstOpt->pcName : "user";
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iIdx = 0;

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    const char *pcArg = ppcArgv[iIdx];
    if (0 == strcmp(pcArg, "--reason"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr,
                "\xe9\x94\x99\xe8\xaf\xaf: dao lock --reason \xe7\xbc\xba\xe5\xb0\x91\xe5\x8e\x9f"
                "\xe5\x9b\xa0\xe5\x8f\x82\xe6\x95\xb0\xef\xbc\x88\xe7\x94\xa8\xe6\xb3\x95: dao "
                "lock [--reason <\xe5\x8e\x9f\xe5\x9b\xa0>]\xef\xbc\x89\n");
        return 1;
      }
      pcReason = ppcArgv[++iIdx];
    }
    else if (0 == strncmp(pcArg, "--reason=", 9u))
    {
      if ('\0' == pcArg[9])
      {
        fprintf(stderr,
                "\xe9\x94\x99\xe8\xaf\xaf: dao lock --reason= \xe4\xb8\x8d\xe8\x83\xbd\xe4\xb8\xba"
                "\xe7\xa9\xba\xef\xbc\x88\xe7\x94\xa8\xe6\xb3\x95: dao lock [--reason "
                "<\xe5\x8e\x9f\xe5\x9b\xa0>]\xef\xbc\x89\n");
        return 1;
      }
      pcReason = pcArg + 9u;
    }
    else if (0 == strncmp(pcArg, "reason=", 7u))
    {
      if ('\0' == pcArg[7])
      {
        fprintf(stderr,
                "\xe9\x94\x99\xe8\xaf\xaf: dao lock reason= \xe4\xb8\x8d\xe8\x83\xbd\xe4\xb8\xba"
                "\xe7\xa9\xba\xef\xbc\x88\xe7\x94\xa8\xe6\xb3\x95: dao lock [--reason "
                "<\xe5\x8e\x9f\xe5\x9b\xa0>]\xef\xbc\x89\n");
        return 1;
      }
      pcReason = pcArg + 7u;
    }
    else
    {
      fprintf(stderr,
              "\xe9\x94\x99\xe8\xaf\xaf: dao lock \xe4\xb8\x8d\xe8\xaf\x86\xe5\x88\xab\xe7\x9a\x84"
              "\xe5\x8f\x82\xe6\x95\xb0 '%s'\xef\xbc\x88\xe5\xa6\x82\xe9\x9c\x80\xe6\x9f\xa5\xe7"
              "\x9c\x8b\xe9\x94\x81\xe7\x8a\xb6\xe6\x80\x81\xe8\xaf\xb7\xe4\xbd\xbf\xe7\x94\xa8 "
              "dao lock-status\xef\xbc\x9b\xe7\x94\xa8\xe6\xb3\x95: dao lock [--reason "
              "<\xe5\x8e\x9f\xe5\x9b\xa0>]\xef\xbc\x89\n",
              pcArg);
      return 1;
    }
  }
  dao_err_clear(&stErr);
  eRc = dao_lock_set(pcRoot, pcBy, pcReason, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"ok\": true, \"locked\": true, \"source\": \"local_file\", \"reason\": ");
    dao__print_json_str((NULL != pcReason) ? pcReason : "framework locked");
    puts("}");
  }
  else
  {
    printf("LOCKED  %s/ti/data/dao.lock (%s)\n", pcRoot,
           (NULL != pcReason) ? pcReason : "framework locked");
  }
  return 0;
}

static int dao__cmd_unlock(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                           dm_in int iArgc, dm_in char **ppcArgv)
{
  const char *pcReason = NULL;
  const char *pcBy = (NULL != pstOpt->pcName) ? pstOpt->pcName : "user";
  dao_lock_info_st stAfter;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iIdx = 0;

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    const char *pcArg = ppcArgv[iIdx];
    if (0 == strcmp(pcArg, "--reason"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr,
                "\xe9\x94\x99\xe8\xaf\xaf: dao unlock --reason \xe7\xbc\xba\xe5\xb0\x91\xe5\x8e"
                "\x9f\xe5\x9b\xa0\xe5\x8f\x82\xe6\x95\xb0\xef\xbc\x88\xe7\x94\xa8\xe6\xb3\x95: "
                "dao unlock [--reason <\xe5\x8e\x9f\xe5\x9b\xa0>]\xef\xbc\x89\n");
        return 1;
      }
      pcReason = ppcArgv[++iIdx];
    }
    else if (0 == strncmp(pcArg, "--reason=", 9u))
    {
      if ('\0' == pcArg[9])
      {
        fprintf(stderr,
                "\xe9\x94\x99\xe8\xaf\xaf: dao unlock --reason= \xe4\xb8\x8d\xe8\x83\xbd\xe4\xb8"
                "\xba\xe7\xa9\xba\xef\xbc\x88\xe7\x94\xa8\xe6\xb3\x95: dao unlock [--reason "
                "<\xe5\x8e\x9f\xe5\x9b\xa0>]\xef\xbc\x89\n");
        return 1;
      }
      pcReason = pcArg + 9u;
    }
    else if (0 == strncmp(pcArg, "reason=", 7u))
    {
      if ('\0' == pcArg[7])
      {
        fprintf(stderr,
                "\xe9\x94\x99\xe8\xaf\xaf: dao unlock reason= \xe4\xb8\x8d\xe8\x83\xbd\xe4\xb8\xba"
                "\xe7\xa9\xba\xef\xbc\x88\xe7\x94\xa8\xe6\xb3\x95: dao unlock [--reason "
                "<\xe5\x8e\x9f\xe5\x9b\xa0>]\xef\xbc\x89\n");
        return 1;
      }
      pcReason = pcArg + 7u;
    }
    else
    {
      fprintf(stderr,
              "\xe9\x94\x99\xe8\xaf\xaf: dao unlock \xe4\xb8\x8d\xe8\xaf\x86\xe5\x88\xab\xe7\x9a"
              "\x84\xe5\x8f\x82\xe6\x95\xb0 '%s'\xef\xbc\x88\xe7\x94\xa8\xe6\xb3\x95: dao unlock "
              "[--reason <\xe5\x8e\x9f\xe5\x9b\xa0>]\xef\xbc\x89\n",
              pcArg);
      return 1;
    }
  }
  dao_err_clear(&stErr);
  eRc = dao_lock_unlock(pcRoot, pcBy, pcReason, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }
  (void)dao_lock_check(pcRoot, NULL, &stAfter);
  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"ok\": true, \"locked\": %s, \"config_lock\": %s}\n",
           (DM_TRUE == stAfter.bLocked) ? "true" : "false",
           (DM_TRUE == stAfter.bConfigLock) ? "true" : "false");
  }
  else if (DM_TRUE == stAfter.bConfigLock)
  {
    puts("UNLOCKED local ti/data/dao.lock, NOTE: ti/config.toml [guard].locked is still true");
  }
  else
  {
    puts("UNLOCKED framework lock");
  }
  dao_lock_info_free(&stAfter);
  return 0;
}

static int dao__cmd_lock_status(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot)
{
  dao_lock_info_st stInfo;

  (void)dao_lock_check(pcRoot, NULL, &stInfo);
  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"locked\": %s, \"source\": ", (DM_TRUE == stInfo.bLocked) ? "true" : "false");
    dao__print_json_str((NULL != stInfo.pcSource) ? stInfo.pcSource : "none");
    printf(", \"local_file_lock\": %s, \"config_lock\": %s",
           (DM_TRUE == stInfo.bLocalFileLock) ? "true" : "false",
           (DM_TRUE == stInfo.bConfigLock) ? "true" : "false");
    if (NULL != stInfo.pcBy)
    {
      printf(", \"by\": ");
      dao__print_json_str(stInfo.pcBy);
    }
    if (NULL != stInfo.pcReason)
    {
      printf(", \"reason\": ");
      dao__print_json_str(stInfo.pcReason);
    }
    if (NULL != stInfo.pcAt)
    {
      printf(", \"at\": ");
      dao__print_json_str(stInfo.pcAt);
    }
    puts("}");
  }
  else if (DM_TRUE == stInfo.bLocked)
  {
    printf("LOCKED   source=%s by=%s at=%s reason=%s\n",
           (NULL != stInfo.pcSource) ? stInfo.pcSource : "unknown",
           (NULL != stInfo.pcBy) ? stInfo.pcBy : "-", (NULL != stInfo.pcAt) ? stInfo.pcAt : "-",
           (NULL != stInfo.pcReason) ? stInfo.pcReason : "-");
  }
  else
  {
    puts("UNLOCKED source=none");
  }
  dao_lock_info_free(&stInfo);
  return 0;
}

static int dao__cmd_inject_agents(dm_in const dao__cli_opt_st *pstOpt, dm_in int iArgc,
                                  dm_in char **ppcArgv)
{
  const char *pcTarget = "AGENTS.md";
  bool_t bHasTarget = DM_FALSE;
  bool_t bCheck = DM_FALSE;
  bool_t bHostAudit = DM_FALSE;
  bool_t bSyncHosts = DM_FALSE;
  dao_inject_res_st stRes;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iIdx = 0;

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    const char *pcArg = ppcArgv[iIdx];
    if (0 == strcmp(pcArg, "--target"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr,
                "\xe9\x94\x99\xe8\xaf\xaf: dao inject-agents --target \xe7\xbc\xba\xe5\xb0\x91"
                "\xe7\x9b\xae\xe6\xa0\x87\xe8\xb7\xaf\xe5\xbe\x84\xef\xbc\x88\xe7\x94\xa8\xe6\xb3"
                "\x95: dao inject-agents [--target <\xe8\xb7\xaf\xe5\xbe\x84>] [--check] | "
                "[--sync-hosts] | [--host-audit]\xef\xbc\x89\n");
        return 1;
      }
      pcTarget = ppcArgv[++iIdx];
      bHasTarget = DM_TRUE;
    }
    else if (0 == strncmp(pcArg, "--target=", 9u))
    {
      if ('\0' == pcArg[9])
      {
        fprintf(stderr,
                "\xe9\x94\x99\xe8\xaf\xaf: dao inject-agents --target= \xe4\xb8\x8d\xe8\x83\xbd"
                "\xe4\xb8\xba\xe7\xa9\xba\xef\xbc\x88\xe7\x94\xa8\xe6\xb3\x95: dao inject-agents "
                "[--target <\xe8\xb7\xaf\xe5\xbe\x84>] [--check] | [--sync-hosts] | "
                "[--host-audit]\xef\xbc\x89\n");
        return 1;
      }
      pcTarget = pcArg + 9u;
      bHasTarget = DM_TRUE;
    }
    else if (0 == strcmp(pcArg, "--check"))
    {
      bCheck = DM_TRUE;
    }
    else if (0 == strcmp(pcArg, "--host-audit"))
    {
      bHostAudit = DM_TRUE;
    }
    else if (0 == strcmp(pcArg, "--sync-hosts"))
    {
      bSyncHosts = DM_TRUE;
    }
    else
    {
      fprintf(stderr,
              "\xe9\x94\x99\xe8\xaf\xaf: dao inject-agents \xe4\xb8\x8d\xe8\xaf\x86\xe5\x88\xab"
              "\xe7\x9a\x84\xe5\x8f\x82\xe6\x95\xb0 '%s'\xef\xbc\x88\xe7\x94\xa8\xe6\xb3\x95: dao "
              "inject-agents [--target <\xe8\xb7\xaf\xe5\xbe\x84>] [--check] | [--sync-hosts] | "
              "[--host-audit]\xef\xbc\x89\n",
              pcArg);
      return 1;
    }
  }
  if (((DM_TRUE == bHasTarget) && ((DM_TRUE == bHostAudit) || (DM_TRUE == bSyncHosts))) ||
      ((DM_TRUE == bCheck) && (DM_TRUE == bSyncHosts)) ||
      ((DM_TRUE == bHostAudit) && (DM_TRUE == bSyncHosts)) ||
      ((DM_TRUE == bHostAudit) && (DM_TRUE == bCheck)))
  {
    fprintf(stderr,
            "error: mutually exclusive flags for dao inject-agents "
            "(usage: dao inject-agents [--target <path>] [--check] | [--sync-hosts] | "
            "[--host-audit])\n");
    return 1;
  }
  if ((DM_TRUE == bHostAudit) || (DM_TRUE == bSyncHosts))
  {
    dao_inject_host_audit_st stHostRes;
    dao_sb_st stDetail;
    const char *pcMode = (DM_TRUE == bSyncHosts) ? "sync-hosts" : "host-audit";

    memset(&stHostRes, 0, sizeof(stHostRes));
    dao_sb_init(&stDetail);
    dao_err_clear(&stErr);
    eRc = (DM_TRUE == bSyncHosts) ? dao_inject_sync_hosts(NULL, &stHostRes, &stDetail, &stErr)
                                  : dao_inject_host_audit(NULL, DM_TRUE, &stHostRes, &stDetail,
                                                          &stErr);
    if (DM_TRUE == pstOpt->bJson)
    {
      printf("{\"ok\": %s, \"mode\": \"%s\", \"hosts_found\": %u, \"managed_hosts\": %u, "
             "\"updated\": %u, \"conflicts\": %u, \"parity_ok\": %s, \"blocks_up_to_date\": %s, "
             "\"block_sha12\": ",
             (DAO_ERR_OK == eRc) ? "true" : "false", pcMode, (unsigned)stHostRes.u32HostsFound,
             (unsigned)stHostRes.u32ManagedHosts, (unsigned)stHostRes.u32Updated,
             (unsigned)stHostRes.u32Conflicts, (DM_TRUE == stHostRes.bParityOk) ? "true" : "false",
             (DM_TRUE == stHostRes.bBlocksUpToDate) ? "true" : "false");
      dao__print_json_str(stHostRes.acBlockSha12);
      printf(", \"outside_sha12\": ");
      dao__print_json_str(stHostRes.acOutsideSha12);
      printf(", \"detail\": ");
      dao__print_json_str((NULL != stDetail.pcData) ? stDetail.pcData : "");
      if (DAO_ERR_OK != eRc)
      {
        printf(", \"error\": ");
        dao__print_json_str(stErr.acMessage);
      }
      puts("}");
    }
    else if (DAO_ERR_OK != eRc)
    {
      fprintf(stderr, "error: %s\n", stErr.acMessage);
    }
    else
    {
      printf("OK  %s (hosts=%u, managed=%u, updated=%u, conflicts=%u, parity=%s, up_to_date=%s, "
             "block_sha12=%s, outside_sha12=%s)\n",
             pcMode, (unsigned)stHostRes.u32HostsFound, (unsigned)stHostRes.u32ManagedHosts,
             (unsigned)stHostRes.u32Updated, (unsigned)stHostRes.u32Conflicts,
             (DM_TRUE == stHostRes.bParityOk) ? "ok" : "drift",
             (DM_TRUE == stHostRes.bBlocksUpToDate) ? "yes" : "no",
             ('\0' != stHostRes.acBlockSha12[0]) ? stHostRes.acBlockSha12 : "-",
             ('\0' != stHostRes.acOutsideSha12[0]) ? stHostRes.acOutsideSha12 : "-");
    }
    dao_sb_free(&stDetail);
    return dao_err_exit_code(eRc);
  }
  dao_err_clear(&stErr);
  eRc = dao_inject_agents(pcTarget, bCheck, &stRes, &stErr);
  if (DM_TRUE == pstOpt->bJson)
  {
    printf("{\"ok\": %s, \"action\": ", (DAO_ERR_OK == eRc) ? "true" : "false");
    dao__print_json_str(stRes.acAction);
    printf(", \"target\": ");
    dao__print_json_str(stRes.acTarget);
    printf(", \"up_to_date\": %s", (DM_TRUE == stRes.bUpToDate) ? "true" : "false");
    if (DAO_ERR_OK != eRc)
    {
      printf(", \"error\": ");
      dao__print_json_str(stErr.acMessage);
    }
    puts("}");
  }
  else if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
  }
  else
  {
    printf("OK  %s (%s, version=%s)\n", stRes.acTarget, stRes.acAction, DAO_VERSION_STR);
  }
  return dao_err_exit_code(eRc);
}

static int dao__cmd_doctor(dm_in const dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                           dm_in const char *pcFlow, dm_in const char *pcBinPath)
{
  dao_sb_st stJson;
  dao_sb_st stRealBin;
  const char *pcNormBin = pcBinPath;
  bool_t bHealthy = DM_FALSE;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stJson);
  dao_sb_init(&stRealBin);
  if ((DM_TRUE == dao_plat_self_exe_path(&stRealBin)) && (stRealBin.uLen > 0u))
  {
    pcNormBin = stRealBin.pcData;
  }
  else if ((NULL != pcBinPath) && ('\0' != pcBinPath[0]) &&
           (DAO_ERR_OK == dao_plat_path_realpath(pcBinPath, &stRealBin)) && (stRealBin.uLen > 0u))
  {
    pcNormBin = stRealBin.pcData;
  }
  eRc = dao_doctor_run(pcRoot, pcFlow, pcNormBin, &stJson, &bHealthy);
  dao_sb_free(&stRealBin);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stJson);
    fprintf(stderr, "error: doctor failed\n");
    return 2;
  }
  if (DM_TRUE == pstOpt->bJson)
  {
    puts((NULL != stJson.pcData) ? stJson.pcData : "{}");
  }
  else
  {
    dao_json_st *pstParsed = NULL;
    dao_error_st stErr;
    dao_err_clear(&stErr);
    if ((DAO_ERR_OK == dao_json_parse(stJson.pcData, &pstParsed, &stErr)) && (NULL != pstParsed))
    {
      const dao_json_st *pstChecks = dao_json_obj_get(pstParsed, "checks");
      const dao_json_st *pstPrompt = dao_json_obj_get(pstParsed, "starter_prompt");
      size_t uI = 0u;
      printf("[dao doctor] version=%s status=%s\n", DAO_VERSION_STR,
             (DM_TRUE == bHealthy) ? "OK" : "ERROR");
      if ((NULL != pstChecks) && (DAO_JSON_ARR == pstChecks->eType))
      {
        for (uI = 0u; uI < pstChecks->u.stArr.uLen; uI++)
        {
          const dao_json_st *pstIt = pstChecks->u.stArr.ppstItems[uI];
          const dao_json_st *pstN = dao_json_obj_get(pstIt, "name");
          const dao_json_st *pstS = dao_json_obj_get(pstIt, "status");
          const dao_json_st *pstD = dao_json_obj_get(pstIt, "detail");
          printf("  [%-5s] %-22s %s\n", (NULL != pstS) ? pstS->u.pcStr : "?",
                 (NULL != pstN) ? pstN->u.pcStr : "?", (NULL != pstD) ? pstD->u.pcStr : "");
        }
      }
      if ((NULL != pstPrompt) && (DAO_JSON_STR == pstPrompt->eType))
      {
        printf("\nStarter prompt:\n  %s\n", pstPrompt->u.pcStr);
      }
      dao_json_free(pstParsed);
    }
  }
  dao_sb_free(&stJson);
  return (DM_TRUE == bHealthy) ? 0 : 1;
}

static int dao__cmd_couple_check(dm_in const dao__cli_opt_st *pstOpt,
                                 dm_in const char *pcDefaultRepo, dm_in int iArgc,
                                 dm_in char **ppcArgv)
{
  dao_couple_opt_st stCOpt;
  dao_couple_report_st stRep;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  const char *pcAllowSkip = NULL;
  char acSkipEnv[256];
  bool_t bJson = pstOpt->bJson;
  int iIdx = 0;
  size_t uIdx = 0u;
  int iExit = 0;

  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.pcRepo = pcDefaultRepo;
  memset(acSkipEnv, 0, sizeof(acSkipEnv));

  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    const char *pcArg = ppcArgv[iIdx];
    if (0 == strcmp(pcArg, "--repo"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr, "error: --repo requires a directory path\n");
        return 1;
      }
      stCOpt.pcRepo = ppcArgv[++iIdx];
    }
    else if (0 == strncmp(pcArg, "--repo=", 7u))
    {
      if ('\0' == pcArg[7])
      {
        fprintf(stderr, "error: --repo= cannot be empty\n");
        return 1;
      }
      stCOpt.pcRepo = pcArg + 7u;
    }
    else if (0 == strcmp(pcArg, "--base"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr, "error: --base requires a git ref\n");
        return 1;
      }
      stCOpt.pcBase = ppcArgv[++iIdx];
    }
    else if (0 == strncmp(pcArg, "--base=", 7u))
    {
      if ('\0' == pcArg[7])
      {
        fprintf(stderr, "error: --base= cannot be empty\n");
        return 1;
      }
      stCOpt.pcBase = pcArg + 7u;
    }
    else if (0 == strcmp(pcArg, "--config"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr, "error: --config requires a file path\n");
        return 1;
      }
      stCOpt.pcConfig = ppcArgv[++iIdx];
    }
    else if (0 == strncmp(pcArg, "--config=", 9u))
    {
      if ('\0' == pcArg[9])
      {
        fprintf(stderr, "error: --config= cannot be empty\n");
        return 1;
      }
      stCOpt.pcConfig = pcArg + 9u;
    }
    else if (0 == strcmp(pcArg, "--allow-skip"))
    {
      if ((iIdx + 1 >= iArgc) || ('\0' == ppcArgv[iIdx + 1][0]))
      {
        fprintf(stderr, "error: --allow-skip requires a reason\n");
        return 1;
      }
      pcAllowSkip = ppcArgv[++iIdx];
    }
    else if (0 == strncmp(pcArg, "--allow-skip=", 13u))
    {
      if ('\0' == pcArg[13])
      {
        fprintf(stderr, "error: --allow-skip= cannot be empty\n");
        return 1;
      }
      pcAllowSkip = pcArg + 13u;
    }
    else if (0 == strcmp(pcArg, "--staged"))
    {
      stCOpt.bStaged = DM_TRUE;
    }
    else if (0 == strcmp(pcArg, "--strict"))
    {
      stCOpt.bStrict = DM_TRUE;
    }
    else if (0 == strcmp(pcArg, "--diff-fidelity"))
    {
      stCOpt.bDiffFidelity = DM_TRUE;
    }
    else if (0 == strcmp(pcArg, "--json"))
    {
      bJson = DM_TRUE;
    }
    else
    {
      fprintf(stderr, "error: unknown option for couple-check: %s\n", pcArg);
      return 1;
    }
  }

  /* 显式豁免：环境变量 DAO_COUPLE_SKIP 非空或 --allow-skip <reason> */
  if ((NULL == pcAllowSkip) &&
      (DM_OK == dao_plat_getenv("DAO_COUPLE_SKIP", acSkipEnv, sizeof(acSkipEnv))) &&
      ('\0' != acSkipEnv[0]))
  {
    pcAllowSkip = acSkipEnv;
  }
  if ((NULL != pcAllowSkip) && ('\0' != pcAllowSkip[0]))
  {
    if (DM_TRUE == bJson)
    {
      dao_json_st *pstObj = dao_json_new_obj();
      dao_sb_st stOut;
      (void)dao_json_obj_set(pstObj, "ok", dao_json_new_bool(DM_TRUE));
      (void)dao_json_obj_set(pstObj, "skipped", dao_json_new_bool(DM_TRUE));
      (void)dao_json_obj_set(pstObj, "skip_reason", dao_json_new_str(pcAllowSkip));
      (void)dao_json_obj_set(pstObj, "repo",
                             dao_json_new_str((NULL != stCOpt.pcRepo) ? stCOpt.pcRepo : "."));
      (void)dao_json_obj_set(pstObj, "changed_files", dao_json_new_int(0));
      (void)dao_json_obj_set(pstObj, "checked_rules", dao_json_new_int(0));
      (void)dao_json_obj_set(pstObj, "findings", dao_json_new_arr());
      dao_sb_init(&stOut);
      (void)dao_json_serialize(pstObj, DM_FALSE, &stOut);
      puts((NULL != stOut.pcData) ? stOut.pcData : "{}");
      dao_sb_free(&stOut);
      dao_json_free(pstObj);
    }
    else
    {
      printf("[SKIP] \xe5\x85\xb3\xe8\x81\x94\xe9\x98\xb2\xe6\xbc\x8f\xe6\x94\xb9\xe6\xa3\x80\xe6"
             "\x9f\xa5\xe5\xb7\xb2\xe8\xb7\xb3\xe8\xbf\x87\xef\xbc\x9a%s\n",
             pcAllowSkip);
    }
    return 0;
  }

  dao_err_clear(&stErr);
  eRc = dao_couple_check(&stCOpt, &stRep, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n", stErr.acMessage);
    return dao_err_exit_code(eRc);
  }

  if (DM_TRUE == bJson)
  {
    dao_json_st *pstObj = dao_json_new_obj();
    dao_json_st *pstArr = dao_json_new_arr();
    dao_sb_st stOut;

    (void)dao_json_obj_set(pstObj, "ok",
                           dao_json_new_bool((0u == stRep.uLen) ? DM_TRUE : DM_FALSE));
    (void)dao_json_obj_set(pstObj, "repo",
                           dao_json_new_str((NULL != stRep.pcRepo) ? stRep.pcRepo : ""));
    (void)dao_json_obj_set(pstObj, "changed_files", dao_json_new_int((int64)stRep.uChangedFiles));
    (void)dao_json_obj_set(pstObj, "checked_rules", dao_json_new_int((int64)stRep.uCheckedRules));
    for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
    {
      const dao_couple_finding_st *pstF = &stRep.pstItems[uIdx];
      dao_json_st *pstRow = dao_json_new_obj();
      (void)dao_json_obj_set(pstRow, "kind", dao_json_new_str(pstF->pcKind));
      (void)dao_json_obj_set(pstRow, "source_file", dao_json_new_str(pstF->pcSourceFile));
      (void)dao_json_obj_set(pstRow, "block", dao_json_new_str(pstF->pcBlock));
      (void)dao_json_obj_set(pstRow, "target_file", dao_json_new_str(pstF->pcTargetFile));
      (void)dao_json_obj_set(pstRow, "target_block", dao_json_new_str(pstF->pcTargetBlock));
      (void)dao_json_obj_set(pstRow, "line", dao_json_new_int((int64)pstF->uLine));
      (void)dao_json_obj_set(pstRow, "message", dao_json_new_str(pstF->pcMessage));
      (void)dao_json_arr_push(pstArr, pstRow);
    }
    (void)dao_json_obj_set(pstObj, "findings", pstArr);
    if (DM_TRUE == stCOpt.bDiffFidelity)
    {
      dao_json_st *pstFidArr = dao_json_new_arr();
      for (uIdx = 0u; uIdx < stRep.uFidelityLen; uIdx++)
      {
        const dao_fidelity_signal_st *pstSig = &stRep.pstFidelity[uIdx];
        dao_json_st *pstRow = dao_json_new_obj();
        (void)dao_json_obj_set(pstRow, "kind", dao_json_new_str(pstSig->pcKind));
        (void)dao_json_obj_set(pstRow, "file", dao_json_new_str(pstSig->pcFile));
        (void)dao_json_obj_set(pstRow, "token", dao_json_new_str(pstSig->pcToken));
        (void)dao_json_obj_set(pstRow, "message", dao_json_new_str(pstSig->pcMessage));
        (void)dao_json_arr_push(pstFidArr, pstRow);
      }
      (void)dao_json_obj_set(pstObj, "fidelity_signals", pstFidArr);
    }
    dao_sb_init(&stOut);
    (void)dao_json_serialize(pstObj, DM_FALSE, &stOut);
    puts((NULL != stOut.pcData) ? stOut.pcData : "{}");
    dao_sb_free(&stOut);
    dao_json_free(pstObj);
  }
  else
  {
    if (0u == stRep.uLen)
    {
      printf("[dao couple-check] \xe9\x80\x9a\xe8\xbf\x87\xef\xbc\x9a\xe5\x85\xb1\xe6\xa3\x80\xe6"
             "\x9f\xa5 %zu \xe4\xb8\xaa\xe5\x8f\x98\xe6\x9b\xb4\xe6\x96\x87\xe4\xbb\xb6\xe3\x80\x81"
             "%zu \xe6\x9d\xa1\xe5\x85\xb3\xe8\x81\x94\xe8\xa7\x84\xe5\x88\x99\xef\xbc\x8c\xe6\x9c"
             "\xaa\xe5\x8f\x91\xe7\x8e\xb0\xe6\xbc\x8f\xe6\x94\xb9\xe9\xa1\xb9\xe3\x80\x82\n",
             stRep.uChangedFiles, stRep.uCheckedRules);
    }
    else
    {
      printf("[dao couple-check] \xe5\x8f\x91\xe7\x8e\xb0 %zu \xe5\xa4\x84\xe5\x85\xb3\xe8\x81\x94"
             "\xe6\x96\x87\xe4\xbb\xb6\xe5\x8f\xaf\xe8\x83\xbd\xe6\xbc\x8f\xe6\x94\xb9\xef\xbc\x88"
             "\xe5\xb7\xb2\xe6\x9f\xa5 %zu \xe4\xb8\xaa\xe5\x8f\x98\xe6\x9b\xb4\xe6\x96\x87\xe4\xbb"
             "\xb6\xe3\x80\x81%zu \xe6\x9d\xa1\xe8\xa7\x84\xe5\x88\x99\xef\xbc\x89\xef\xbc\x9a\n",
             stRep.uLen, stRep.uChangedFiles, stRep.uCheckedRules);
      for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
      {
        const dao_couple_finding_st *pstF = &stRep.pstItems[uIdx];
        if (0 == strcmp(pstF->pcKind, "ifchange"))
        {
          printf("  %zu. [LINT.IfChange] %s:%zu", uIdx + 1u, pstF->pcSourceFile, pstF->uLine);
          if ('\0' != pstF->pcBlock[0])
          {
            printf(" (\xe5\x9d\x97: %s)", pstF->pcBlock);
          }
          printf(" -> %s", pstF->pcTargetFile);
          if ('\0' != pstF->pcTargetBlock[0])
          {
            printf(":%s", pstF->pcTargetBlock);
          }
          printf("\n     %s\n", pstF->pcMessage);
        }
        else
        {
          printf("  %zu. [%s: %s] %s -> %s\n     %s\n", uIdx + 1u, pstF->pcKind, pstF->pcBlock,
                 pstF->pcSourceFile, pstF->pcTargetFile, pstF->pcMessage);
        }
      }
      puts("\xe6\x8f\x90\xe7\xa4\xba\xef\xbc\x9a\xe5\xa6\x82\xe7\xa1\xae\xe5\xb1\x9e\xe5\x88\xbb"
           "\xe6\x84\x8f\xe4\xb8\x8d\xe5\x90\x8c\xe6\xad\xa5\xef\xbc\x8c\xe5\x8f\xaf\xe8\xae\xbe"
           "\xe7\xbd\xae DAO_COUPLE_SKIP=\"\xe5\x8e\x9f\xe5\x9b\xa0\" \xe6\x88\x96\xe4\xbc\xa0 "
           "--allow-skip \"\xe5\x8e\x9f\xe5\x9b\xa0\" \xe8\xb7\xb3\xe8\xbf\x87\xe3\x80\x82");
    }
    if (DM_TRUE == stCOpt.bDiffFidelity)
    {
      if (0u == stRep.uFidelityLen)
      {
        puts("[dao diff-fidelity] \xe5\x8f\xaa\xe8\xaf\xbb\xe7\xba\xbf\xe7\xb4\xa2\xef\xbc\x9a"
             "0 \xe6\x9d\xa1\xef\xbc\x88\xe6\x9c\xaa\xe5\x8f\x91\xe7\x8e\xb0\xe6\xb6\x88\xe5\xa4\xb1"
             "\xe7\x9a\x84\xe5\x8f\x8d\xe5\xbc\x95\xe5\x8f\xb7\xe7\xac\xa6\xe5\x8f\xb7\xe3\x80\x81"
             "\xe9\x98\x88\xe5\x80\xbc\xe6\x95\xb0\xe5\xad\x97\xe6\x88\x96\xe5\xa4\xa7\xe5\xb9\x85"
             "\xe7\xbc\xa9\xe6\xb0\xb4\xef\xbc\x89\xe3\x80\x82");
      }
      else
      {
        printf("[dao diff-fidelity] \xe5\x8f\xaa\xe8\xaf\xbb\xe7\xba\xbf\xe7\xb4\xa2\xef\xbc\x88"
               "\xe4\xbe\x9b U4 \xe6\x8a\xbd\xe6\xa3\x80\xef\xbc\x8c\xe4\xb8\x8d\xe9\x98\xbb\xe6"
               "\x96\xad\xe9\x80\x80\xe5\x87\xba\xe7\xa0\x81\xef\xbc\x89\xef\xbc\x9a\xe5\x85\xb1 "
               "%zu \xe6\x9d\xa1\n",
               stRep.uFidelityLen);
        for (uIdx = 0u; uIdx < stRep.uFidelityLen; uIdx++)
        {
          const dao_fidelity_signal_st *pstSig = &stRep.pstFidelity[uIdx];
          printf("  %zu. [%s] %s (%s)\n     %s\n", uIdx + 1u, pstSig->pcKind, pstSig->pcFile,
                 pstSig->pcToken, pstSig->pcMessage);
        }
      }
    }
  }

  iExit = ((stRep.uLen > 0u) && (DM_TRUE == stCOpt.bStrict)) ? 1 : 0;
  dao_couple_report_free(&stRep);
  return iExit;
}

static int dao__dispatch_subcmd(dm_io dao__cli_opt_st *pstOpt, dm_in const char *pcRoot,
                                dm_in const char *pcFlow, dm_in int iRest, dm_in char **ppcRest)
{
  const char *pcSub = ppcRest[0];
  int iIdx = 0;

  if (0 == strcmp(pcSub, "couple-check"))
  {
    return dao__cmd_couple_check(pstOpt, pcRoot, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "mcp"))
  {
    return dao__cmd_mcp(pstOpt, pcRoot, pcFlow);
  }
  if (0 == strcmp(pcSub, "serve"))
  {
    return dao__cmd_serve(pstOpt, pcRoot, pcFlow, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "serve-token"))
  {
    return dao__cmd_serve_token(pstOpt, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "sync"))
  {
    return dao__cmd_sync(pstOpt, pcRoot, pcFlow, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "usage-probe"))
  {
    return dao__cmd_usage_probe(pstOpt, pcRoot, pcFlow, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "vars"))
  {
    for (iIdx = 1; iIdx < iRest; iIdx++)
    {
      if ((0 == strcmp(ppcRest[iIdx], "--machine")) && (iIdx + 1 < iRest))
      {
        pstOpt->pcMachine = ppcRest[++iIdx];
      }
    }
    return dao__cmd_vars(pstOpt, pcRoot);
  }
  if (0 == strcmp(pcSub, "expand"))
  {
    const char *pcTmpl = NULL;
    for (iIdx = 1; iIdx < iRest; iIdx++)
    {
      if ((0 == strcmp(ppcRest[iIdx], "--machine")) && (iIdx + 1 < iRest))
      {
        pstOpt->pcMachine = ppcRest[++iIdx];
      }
      else if (NULL == pcTmpl)
      {
        pcTmpl = ppcRest[iIdx];
      }
    }
    return dao__cmd_expand(pstOpt, pcRoot, pcTmpl);
  }
  if (0 == strcmp(pcSub, "check-vars"))
  {
    return dao__cmd_check_vars(pstOpt, pcRoot);
  }
  if (0 == strcmp(pcSub, "config"))
  {
    return dao__cmd_config(pcRoot, pcFlow);
  }
  if (0 == strcmp(pcSub, "pick"))
  {
    return dao__cmd_pick(pstOpt, pcRoot, pcFlow, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "oss-check"))
  {
    return dao__cmd_oss(pstOpt, pcRoot, NULL, DM_FALSE);
  }
  if (0 == strcmp(pcSub, "oss-export"))
  {
    return dao__cmd_oss_export(pstOpt, pcRoot, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "init-flow"))
  {
    return dao__cmd_init_flow(pstOpt, pcRoot, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "lock"))
  {
    return dao__cmd_lock(pstOpt, pcRoot, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "unlock"))
  {
    return dao__cmd_unlock(pstOpt, pcRoot, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "lock-status"))
  {
    return dao__cmd_lock_status(pstOpt, pcRoot);
  }
  if (0 == strcmp(pcSub, "preflight"))
  {
    return dao_lock_cli_preflight(pcRoot, pcFlow, pstOpt->bJson, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "self-audit"))
  {
    const char *pcUseFlow = pcFlow;
    uint32 u32WinH = 168u;
    bool_t bAll = DM_FALSE;
    bool_t bFailP0 = DM_FALSE;
    bool_t bJson = pstOpt->bJson;
    for (iIdx = 1; iIdx < iRest; iIdx++)
    {
      const char *pcA = ppcRest[iIdx];
      if (0 == strcmp(pcA, "--all-flows"))
      {
        bAll = DM_TRUE;
      }
      else if ((0 == strcmp(pcA, "--flow")) && (iIdx + 1 < iRest))
      {
        pcUseFlow = ppcRest[++iIdx];
      }
      else if ((0 == strcmp(pcA, "--window-hours")) && (iIdx + 1 < iRest))
      {
        unsigned long uParsed = strtoul(ppcRest[++iIdx], NULL, 10);
        if (uParsed >= 1ul)
        {
          u32WinH = (uint32)uParsed;
        }
      }
      else if (0 == strcmp(pcA, "--fail-on-p0"))
      {
        bFailP0 = DM_TRUE;
      }
      else if (0 == strcmp(pcA, "--json"))
      {
        bJson = DM_TRUE;
      }
    }
    return dao_self_audit_cli(pcRoot, pcUseFlow, u32WinH, bAll, bFailP0, bJson);
  }
  if (0 == strcmp(pcSub, "inject-agents"))
  {
    return dao__cmd_inject_agents(pstOpt, iRest - 1, ppcRest + 1);
  }
  if (0 == strcmp(pcSub, "doctor"))
  {
    return dao__cmd_doctor(pstOpt, pcRoot, pcFlow,
                           (NULL != pstOpt->pcBinPath) ? pstOpt->pcBinPath : "dao");
  }
  if ((0 == strcmp(pcSub, "check")) &&
      (DM_FALSE == dao__has_kv_or_task_args(pstOpt, iRest - 1, ppcRest + 1)))
  {
    return dao__cmd_check(pstOpt, pcRoot, pcFlow, iRest - 1, ppcRest + 1);
  }
  if ((0 == strcmp(pcSub, "search")) &&
      (DM_FALSE == dao__has_kv_or_task_args(pstOpt, iRest - 1, ppcRest + 1)))
  {
    return dao__cmd_search(pstOpt, pcRoot, pcFlow, iRest - 1, ppcRest + 1);
  }
  if ((0 == strcmp(pcSub, "view")) &&
      (DM_FALSE == dao__has_kv_or_task_args(pstOpt, iRest - 1, ppcRest + 1)))
  {
    return dao__cmd_view(pstOpt, pcRoot, pcFlow, iRest - 1, ppcRest + 1);
  }
  return dao__cmd_tool(pstOpt, pcRoot, pcFlow, iRest, ppcRest);
}

static int dao__cmd_major_gate_check(dm_in const dao__cli_opt_st *pstOpt, dm_in int iArgc,
                                     dm_in char **ppcArgv)
{
  dao_major_gate_opt_st stO; dao_major_gate_res_st stR; dao_error_st stE;
  bool_t bJson = pstOpt->bJson;
  memset(&stO, 0, sizeof(stO)); stO.pcRepo = pstOpt->pcRoot;
  for (int i = 0; i < iArgc; i++) {
    const char *pcA = ppcArgv[i];
    if ((0 == strcmp(pcA, "--repo")) && (i + 1 < iArgc)) stO.pcRepo = ppcArgv[++i];
    else if ((0 == strcmp(pcA, "--policy-root")) && (i + 1 < iArgc)) stO.pcPolicyRoot = ppcArgv[++i];
    else if ((0 == strcmp(pcA, "--mode")) && (i + 1 < iArgc)) { const char *m = ppcArgv[++i]; stO.eMode = (0 == strcmp(m, "install")) ? DAO_MAJOR_MODE_INSTALL : ((0 == strcmp(m, "push")) ? DAO_MAJOR_MODE_PUSH : DAO_MAJOR_MODE_MERGE); }
    else if ((0 == strcmp(pcA, "--target-branch")) && (i + 1 < iArgc)) stO.pcTargetBranch = ppcArgv[++i];
    else if ((0 == strcmp(pcA, "--source-branch")) && (i + 1 < iArgc)) stO.pcSourceBranch = ppcArgv[++i];
    else if ((0 == strcmp(pcA, "--target-major")) && (i + 1 < iArgc)) stO.iTargetMajorHint = (int)strtol(ppcArgv[++i], NULL, 10);
    else if ((0 == strcmp(pcA, "--source-major")) && (i + 1 < iArgc)) stO.iSourceMajorHint = (int)strtol(ppcArgv[++i], NULL, 10);
    else if ((0 == strcmp(pcA, "--boss-major-approval")) && (i + 1 < iArgc)) stO.pcApprovalRef = ppcArgv[++i];
    else if (0 == strcmp(pcA, "--host-prod")) stO.bTouchesHostProd = DM_TRUE;
    else if (0 == strcmp(pcA, "--json")) bJson = DM_TRUE;
  }
  dao_err_clear(&stE);
  if (DAO_ERR_OK != dao_major_gate_check(&stO, &stR, &stE)) { fprintf(stderr, "error: %s\n", stE.acMessage); return 2; }
  if (DM_TRUE == bJson) {
    dao_sb_st stOut; dao_json_st *pstJ = dao_json_new_obj(); dao_sb_init(&stOut);
    dao_jset_bool(pstJ, "ok", stR.bAllowed); dao_jset_bool(pstJ, "cross_major", stR.bCrossMajor);
    dao_jset_int(pstJ, "target_major", stR.iTargetMajor); dao_jset_int(pstJ, "source_major", stR.iSourceMajor);
    dao_jset_str(pstJ, "error_code", stR.acErrorCode); dao_jset_str(pstJ, "detail", stR.acDetail); dao_jset_str(pstJ, "fix_hint", stR.acFixHint);
    (void)dao_json_serialize(pstJ, DM_FALSE, &stOut); puts((NULL != stOut.pcData) ? stOut.pcData : "{}");
    dao_json_free(pstJ); dao_sb_free(&stOut);
  } else if (DM_TRUE == stR.bAllowed) printf("ALLOW v%d->v%d: %s\n", stR.iSourceMajor, stR.iTargetMajor, stR.acDetail);
  else fprintf(stderr, "BLOCK %s: %s\nfix: %s\n", stR.acErrorCode, stR.acDetail, stR.acFixHint);
  return (DM_TRUE == stR.bAllowed) ? 0 : 1;
}

static int dao__main_run(dm_in int iArgc, dm_in char **ppcArgv)
{
  dao__cli_opt_st stOpt;
  char **ppcRest = NULL;
  int iRest = 0;
  dao_sb_st stRoot;
  char acFlowEnv[128];
  const char *pcFlow = NULL;
  int iRc = 1;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.bAllTools = DM_TRUE;
  stOpt.pcBinPath = (iArgc > 0) ? ppcArgv[0] : "dao";
  ppcRest = (char **)dao_mem_calloc((size_t)iArgc + 1u, sizeof(char *), DAO_MEM_TAG_UTIL);
  if (NULL == ppcRest)
  {
    return 2;
  }
  if (0 != dao__parse_global_opts(iArgc, ppcArgv, &stOpt, ppcRest, &iRest))
  {
    dao_mem_free((void *)ppcRest);
    return 0;
  }
  if (0 == iRest)
  {
    dao__print_usage();
    dao_mem_free((void *)ppcRest);
    return 1;
  }
  {
    const char *pcHelpSub = NULL;
    if (DM_TRUE == dao__want_sub_help(iRest, ppcRest, &pcHelpSub))
    {
      iRc = dao__cmd_help(pcHelpSub);
      dao_mem_free((void *)ppcRest);
      return iRc;
    }
  }
  if (0 == strcmp(ppcRest[0], "serve-token"))
  {
    iRc = dao__cmd_serve_token(&stOpt, iRest - 1, ppcRest + 1);
    dao_mem_free((void *)ppcRest);
    return iRc;
  }
  if (0 == strcmp(ppcRest[0], "inject-agents"))
  {
    iRc = dao__cmd_inject_agents(&stOpt, iRest - 1, ppcRest + 1);
    dao_mem_free((void *)ppcRest);
    return iRc;
  }
  if (0 == strcmp(ppcRest[0], "couple-check"))
  {
    iRc = dao__cmd_couple_check(&stOpt, stOpt.pcRoot, iRest - 1, ppcRest + 1);
    dao_mem_free((void *)ppcRest);
    return iRc;
  }
  if (0 == strcmp(ppcRest[0], "oss-check"))
  {
    iRc = dao__cmd_oss_check_early(&stOpt, iRest - 1, ppcRest + 1);
    dao_mem_free((void *)ppcRest);
    return iRc;
  }
  if (0 == strcmp(ppcRest[0], "major-gate-check"))
  {
    iRc = dao__cmd_major_gate_check(&stOpt, iRest - 1, ppcRest + 1);
    dao_mem_free((void *)ppcRest);
    return iRc;
  }
  if (0 == strcmp(ppcRest[0], "check-prose"))
  {
    iRc = dao_lock_cli_check_prose(stOpt.pcRoot, stOpt.bJson, iRest - 1, ppcRest + 1);
    dao_mem_free((void *)ppcRest);
    return iRc;
  }
  dao_sb_init(&stRoot);
  if (DAO_ERR_OK != dao__resolve_root(&stOpt, ppcRest[0], &stRoot))
  {
    if (0 == strcmp(ppcRest[0], "usage-probe"))
    {
      pcFlow = dao__resolve_flow(&stOpt, acFlowEnv, sizeof(acFlowEnv));
      iRc = dao__cmd_usage_probe(&stOpt, NULL, pcFlow, iRest - 1, ppcRest + 1);
      dao_sb_free(&stRoot);
      dao_mem_free((void *)ppcRest);
      return iRc;
    }
    if (DM_TRUE == dao_hub_should_forward(ppcRest[0], stOpt.bNoHub))
    {
      pcFlow = dao__resolve_flow(&stOpt, acFlowEnv, sizeof(acFlowEnv));
      iRc = dao__cmd_tool(&stOpt, NULL, pcFlow, iRest, ppcRest);
      dao_sb_free(&stRoot);
      dao_mem_free((void *)ppcRest);
      return iRc;
    }
    fprintf(stderr,
            "error: \xe6\x9c\xaa\xe6\x89\xbe\xe5\x88\xb0\xe5\x90\x88\xe6\xb3\x95\xe7\x9a\x84 dao "
            "\xe4\xbb\x93\xe5\xba\x93\xe6\xa0\xb9\xe7\x9b\xae\xe5\xbd\x95\xef\xbc\x88\xe7\xbc\xba"
            "\xe5\xb0\x91 ti/config.toml\xef\xbc\x89\xe3\x80\x82\xe8\xaf\xb7\xe6\x98\xbe\xe5\xbc"
            "\x8f\xe4\xbc\xa0\xe5\x85\xa5 --root <dao\xe7\x9b\xae\xe5\xbd\x95> \xe6\x88\x96\xe8"
            "\xae\xbe\xe7\xbd\xae\xe7\x8e\xaf\xe5\xa2\x83\xe5\x8f\x98\xe9\x87\x8f DAO_ROOT\xe3\x80"
            "\x82\n");
    dao_sb_free(&stRoot);
    dao_mem_free((void *)ppcRest);
    return 1;
  }
  pcFlow = dao__resolve_flow(&stOpt, acFlowEnv, sizeof(acFlowEnv));
  iRc = dao__dispatch_subcmd(&stOpt, stRoot.pcData, pcFlow, iRest, ppcRest);

  dao_sb_free(&stRoot);
  dao_mem_free((void *)ppcRest);
  return iRc;
}

#ifdef _WIN32
static void dao__win32_argv_free(dm_in int iArgc, dm_io char **ppcArgv)
{
  int iIdx = 0;

  if (NULL == ppcArgv)
  {
    return;
  }
  for (iIdx = 0; iIdx < iArgc; iIdx++)
  {
    dao_mem_free(ppcArgv[iIdx]);
  }
  dao_mem_free((void *)ppcArgv);
  return;
}

static bool_t dao__win32_argv_utf8(dm_out int *piArgc, dm_out char ***pppcArgv)
{
  LPWSTR pwCmd = NULL;
  LPWSTR *ppwArgv = NULL;
  int iWideArgc = 0;
  char **ppcOut = NULL;
  int iIdx = 0;

  if ((NULL == piArgc) || (NULL == pppcArgv))
  {
    return DM_FALSE;
  }
  *piArgc = 0;
  *pppcArgv = NULL;
  pwCmd = GetCommandLineW();
  if (NULL == pwCmd)
  {
    return DM_FALSE;
  }
  ppwArgv = CommandLineToArgvW(pwCmd, &iWideArgc);
  if ((NULL == ppwArgv) || (iWideArgc <= 0))
  {
    if (NULL != ppwArgv)
    {
      (void)LocalFree((HLOCAL)ppwArgv);
    }
    return DM_FALSE;
  }
  ppcOut = (char **)dao_mem_calloc((size_t)iWideArgc + 1u, sizeof(char *), DAO_MEM_TAG_UTIL);
  if (NULL == ppcOut)
  {
    (void)LocalFree((HLOCAL)ppwArgv);
    return DM_FALSE;
  }
  for (iIdx = 0; iIdx < iWideArgc; iIdx++)
  {
    int iNeed = WideCharToMultiByte(CP_UTF8, 0u, ppwArgv[iIdx], -1, NULL, 0, NULL, NULL);
    char *pcStr = NULL;
    int iWritten = 0;
    if (iNeed <= 0)
    {
      dao__win32_argv_free(iIdx, ppcOut);
      (void)LocalFree((HLOCAL)ppwArgv);
      return DM_FALSE;
    }
    pcStr = (char *)dao_mem_alloc((size_t)iNeed, DAO_MEM_TAG_UTIL);
    if (NULL == pcStr)
    {
      dao__win32_argv_free(iIdx, ppcOut);
      (void)LocalFree((HLOCAL)ppwArgv);
      return DM_FALSE;
    }
    iWritten = WideCharToMultiByte(CP_UTF8, 0u, ppwArgv[iIdx], -1, pcStr, iNeed, NULL, NULL);
    if (iWritten <= 0)
    {
      dao_mem_free(pcStr);
      dao__win32_argv_free(iIdx, ppcOut);
      (void)LocalFree((HLOCAL)ppwArgv);
      return DM_FALSE;
    }
    ppcOut[iIdx] = pcStr;
  }
  (void)LocalFree((HLOCAL)ppwArgv);
  *piArgc = iWideArgc;
  *pppcArgv = ppcOut;
  return DM_TRUE;
}
#endif

int main(int argc, char **argv)
{
  int iRc = 1;

  dao_mem_init();
#ifdef _WIN32
  {
    int iUtf8Argc = 0;
    char **ppcUtf8Argv = NULL;
    (void)SetConsoleOutputCP(CP_UTF8);
    (void)SetConsoleCP(CP_UTF8);
    (void)_setmode(_fileno(stdout), _O_BINARY);
    if (DM_TRUE == dao__win32_argv_utf8(&iUtf8Argc, &ppcUtf8Argv))
    {
      iRc = dao__main_run(iUtf8Argc, ppcUtf8Argv);
      dao__win32_argv_free(iUtf8Argc, ppcUtf8Argv);
      return iRc;
    }
  }
#endif
  iRc = dao__main_run(argc, argv);
  return iRc;
}
