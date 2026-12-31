/**
 ******************************************************************************
 * @file    main.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   dao-code CLI 薄壳（scope/doc/tc/tracker/verify/sync-serve/sync/serve/serve-token）。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm/adapter.h>

#include <stdio.h>  /* printf / fprintf */
#include <stdlib.h> /* strtol / strtoll */
#include <string.h> /* strcmp / strncmp / strlen / strchr */

typedef struct
{
  const char *pcDataDir;
  const char *pcActor;
  bool_t bJson;
  int iCmdIdx;
} dc__cli_global_st;

static int dc__err_to_exit(dm_in dc_err_code_et eCode)
{
  if (DC_ERR_OK == eCode)
  {
    return 0;
  }
  return (DC_ERR_IO == eCode) ? 2 : 1;
}

static bool_t dc__is_help_flag(dm_in const char *pcArg)
{
  return ((NULL != pcArg) && ((0 == strcmp(pcArg, "-h")) || (0 == strcmp(pcArg, "--help"))))
             ? DM_TRUE
             : DM_FALSE;
}

typedef struct
{
  const char *pcCmd;
  const char *pcText;
} dc__cmd_help_st;

static const dc__cmd_help_st s_astCmdHelps[] = {
    {"scope",
     "Usage: dao-code [--data-dir <dir>] [--actor <id>] scope <subcmd> [k=v | --args <json>]\n\n"
     "Subcommands (pass params as key=value or --args '<json>'):\n"
     "  project_create  req: project_code, name | opt: repo_root\n"
     "  project_list    (no required params)\n"
     "  stage_create    req: project_code, stage_id, title\n"
     "  stage_list      req: project_code\n"
     "  stage_status    req: project_code, stage_id, status (ACTIVE|LOCKED|ARCHIVED)\n"
     "  stage_rename    req: project_code, stage_id, name (alias: stage-rename)\n"
     "  bootstrap       opt: project_code, stage_id (aggregated projects, stage stats & "
     "summary)\n\n"
     "Examples:\n"
     "  dao-code scope project_create project_code=APP name=\"App Core\" repo_root=/path/repo\n"
     "  dao-code scope stage_create project_code=APP stage_id=P1 title=\"Phase 1\"\n"
     "  dao-code scope stage_rename project_code=APP stage_id=P1 name=\"Phase 1 Core\"\n"
     "  dao-code scope bootstrap project_code=APP stage_id=P1\n"},
    {"doc",
     "Usage: dao-code [--data-dir <dir>] [--actor <id>] doc <subcmd> [k=v | --args <json>]\n\n"
     "Subcommands (all require project_code, stage_id):\n"
     "  list            opt: (none)\n"
     "  get             req: doc_id\n"
     "  scan            opt: project_root (scans <root>/docx/**/*.md & registers idempotently)\n"
     "  read            req: doc_id | opt: project_root (normalized markdown + 3-tier reanchor)\n"
     "  register        req: doc_type (SOW|PRD|HLD|LLD|ICD|STP|STR|RN|OTHER), rel_path, title\n"
     "                  opt: doc_id, req_ids='[\"SR-01\"]'\n"
     "  classify        req: doc_id, doc_type (SOW|PRD|HLD|LLD|ICD|STP|STR|RN|OTHER)\n"
     "  lifecycle       req: doc_id, lifecycle (DRAFT|IN_REVIEW|APPROVED)\n"
     "  revise          req: doc_id, change_impact='{\"modules\":\"...\",\"code\":\"...\","
     "\"tcs\":\"...\",\"compat\":\"...|N/A\"}' (ARCHIVED -> v+1 DRAFT)\n"
     "                  opt: req_ids='[\"SR-01\"]'\n"
     "  thread_open     req: doc_id, quote, line_start, line_end, comment\n"
     "                  opt: thread_id, prefix, suffix, occurrence_index, doc_hash\n"
     "  thread_list     opt: doc_id, status (OPEN|RESOLVED|VERIFIED)\n"
     "  thread_reply    req: thread_id, comment\n"
     "  thread_status   req: thread_id, status (OPEN|RESOLVED|VERIFIED)\n"
     "  anchor_rebind   req: thread_id, quote, line_start, line_end\n"
     "                  opt: prefix, suffix, occurrence_index, doc_hash\n"
     "  archive         req: doc_id | opt: source_path, note (<=500B; APPROVED & 0 OPEN threads)\n"
     "  archives        opt: doc_id\n\n"
     "Examples:\n"
     "  dao-code doc scan project_code=APP stage_id=P1 project_root=/path/repo\n"
     "  dao-code doc read project_code=APP stage_id=P1 doc_id=DOC-1 project_root=/path/repo\n"
     "  dao-code doc archive project_code=APP stage_id=P1 doc_id=DOC-1 note=\"v1 sign-off\"\n"},
    {"tc",
     "Usage: dao-code [--data-dir <dir>] [--actor <id>] tc <subcmd> [k=v | --args <json>]\n\n"
     "Subcommands (all require project_code, stage_id):\n"
     "  list            opt: status, suite, target_device, priority (P0..P3), test_kind, req_id\n"
     "                  (returns test_kind_summary with integer negative/boundary/fault ratio)\n"
     "  get             req: tc_key (full details + reviews[] history)\n"
     "  create          req: title, priority (P0..P3), preconditions, steps, expected\n"
     "                  opt: tc_key, suite, target_device, author_name, reviewer_name,\n"
     "                       linked_doc_id, test_kind (positive|negative|boundary|fault|scenario),\n"
     "                       req_id\n"
     "  review          req: tc_key, status (IN_REVIEW|APPROVED|REJECTED|DEPRECATED|COMMENT)\n"
     "                  opt: review_note (req if REJECTED/COMMENT), reviewer_name\n"
     "  run_list        opt: (none) (each run includes test_kind_summary)\n"
     "  run_create      req: title | opt: run_id, env_label, tc_keys (defaults to all APPROVED;\n"
     "                       returns test_kind_summary)\n"
     "  run_get         req: run_id (includes test_kind_summary)\n"
     "  result_set      req: run_id, tc_key, status (PENDING|PASS|FAIL|BLOCKED|SKIP)\n"
     "                  (alias: result_record) | opt: actual_device, evidence_summary,\n"
     "                  evidence_paths (req for PASS/FAIL); FAIL req: linked_issue_key OR\n"
     "                  auto_file_issue=true\n\n"
     "Examples:\n"
     "  dao-code tc create project_code=APP stage_id=P1 title=\"Login\" suite=auth priority=P0 "
     "steps=\"1.Run\" expected=\"OK\"\n"
     "  dao-code tc get project_code=APP stage_id=P1 tc_key=TC-1\n"
     "  dao-code tc result_set project_code=APP stage_id=P1 run_id=RUN-1 tc_key=TC-1 "
     "status=BLOCKED actual_device=mac\n"},
    {"tracker",
     "Usage: dao-code [--data-dir <dir>] [--actor <id>] tracker <subcmd> [k=v | --args "
     "<json>]\n\n"
     "Subcommands (require project_code; stage_id optional for list):\n"
     "  list            opt: stage_id (omit for cross-stage), status, severity, assignee_id,\n"
     "                       reporter_id, area, branch, parent_issue_key, kind, injected_stage\n"
     "                       (returns pce_summary for closed P0/P1 bugs)\n"
     "  get             req: stage_id, issue_key\n"
     "  create          req: stage_id, title | opt: issue_key, kind (bug|cr|feature|task),\n"
     "                       branch (default: legacy), parent_issue_key, severity (P0|P1|P2),\n"
     "                       area, description, assignee_id, linked_tc_key, linked_doc_id,\n"
     "                       version_ref, repro_freq, env, actual, expected,\n"
     "                       strict_bug_fields=true, acceptance_criteria, injected_stage,\n"
     "                       attachments='[\"/api/uploads/...\"]', dedupe=true\n"
     "                  kind=cr req: capability_scope, compat_impact ('N/A' allowed for greenfield)\n"
     "                  recurrence (is_recurrence=true): req origin_issue_key (CLOSED),\n"
     "                       why_recurred (>=8 chars), root_cause_fix (>=8 chars), "
     "regression_tc_key\n"
     "  patch           req: stage_id, issue_key | opt: branch, parent_issue_key ('' clears),\n"
     "                       assignee_id, severity, linked_tc_key, linked_doc_id, attachments,\n"
     "                       version_ref, repro_freq, env, actual, expected, capability_scope,\n"
     "                       compat_impact, acceptance_criteria, injected_stage\n"
     "  transition      req: stage_id, issue_key, action\n"
     "                       (submit_dev|reporter_pass|mark_committed|reject|wontfix)\n"
     "                  opt: injected_stage (S1|S2|S4|S5a|ENV)\n"
     "                  submit_dev req: commit (7-40 hex), note | reject/wontfix req: note\n\n"
     "Examples:\n"
     "  dao-code tracker list project_code=APP status=OPEN branch=feat/dm-v350\n"
     "  dao-code tracker create project_code=APP stage_id=P1 title=\"Sub bug\" "
     "branch=feat/dm-v350 parent_issue_key=ISS-1\n"
     "  dao-code tracker transition project_code=APP stage_id=P1 issue_key=ISS-1 "
     "action=wontfix note=\"Out of scope\"\n"},
    {"verify",
     "Usage: dao-code verify [options]\n\n"
     "Options:\n"
     "  --config <path>            Gate JSON config (default: <cwd>/.dao-code-gates.json)\n"
     "  --cwd <dir>                Working directory for commands, git guards, and relative files\n"
     "  --cmd <sh>                 Shell gate command to run (repeatable)\n"
     "  --out <file>               Expected output artifact to SHA-256 hash (repeatable)\n"
     "  --require-ancestor <ref>   Require HEAD to contain <ref> (git merge-base --is-ancestor)\n"
     "  --fetch-remote             Fetch <remote> <branch> before --require-ancestor check\n"
     "  --max-worktrees <N>        Require non-bare worktrees <= N and 0 prunable zombies\n"
     "  --timeout-ms <ms>          Per-command timeout in ms (default: 60000)\n"
     "  --report-out <path>        Write JSON verification report atomically to <path>\n\n"
     "Exit code: 0 if all gates pass & all --out files exist, 1 otherwise.\n"
     "Example:\n"
     "  dao-code verify --cwd /path/repo --require-ancestor origin/dev --max-worktrees 4 "
     "--cmd \"ctest --output-on-failure\" --out build/app --report-out /tmp/gate.json\n"},
    {"floor-guard",
     "Usage: dao-code [--json] floor-guard [options]\n\n"
     "Pure-C11 diff-scoped floor guard (8 categories: test weakening, silenced checkers,\n"
     "relaxed thresholds, prod mock/stub hooks, modified gate/expected files,\n"
     "crammed-line multi-statement smuggling, foster-split line-cap dodge / mechanical\n"
     "part-split smells, and C/C++ unsafe-API / .c extern function declarations (c-security)).\n\n"
     "Input sources (mutually exclusive; defaults to --repo .):\n"
     "  --repo <dir>         Scan git working tree + untracked files in <dir>\n"
     "  --base <ref>         Compare merge-base(<ref>, HEAD) to working tree (with --repo)\n"
     "  --diff <file>        Scan a unified diff file\n"
     "  --stdin              Read unified diff from stdin\n\n"
     "Options:\n"
     "  --strict             Fail (exit 1) on WARN findings as well as ERROR\n"
     "  --json               Print compact JSON report (never echoes source lines)\n"
     "  -h, --help           Print help\n\n"
     "Exit codes:\n"
     "  0  Clean (0 ERROR; also 0 WARN with --strict)\n"
     "  1  Floor violation found\n"
     "  2  Tool/argument/git error (never misreported as 0)\n"},
    {"audit-check",
     "Usage: dao-code [--json] audit-check [options]\n\n"
     "Deterministic validator for coverage-ledger.json (8 states) & tri-state findings.json.\n\n"
     "Options (at least one of --ledger / --findings required):\n"
     "  --ledger <file>      Coverage ledger JSON (array or {units:[...]})\n"
     "  --findings <file>    Tri-state findings JSON (array or {findings:[...]})\n"
     "  --strict             Also disallow deferred/blocked units in coverage ledger\n"
     "  --json               Print compact JSON report\n"
     "  -h, --help           Print help\n\n"
     "Exit codes: 0 valid, 1 violations found, 2 args/IO/JSON parse error.\n"},
    {"drift-check",
     "Usage: dao-code [--json] drift-check --doc <file|dir> [--doc <file|dir>]... [options]\n\n"
     "Deterministic doc-to-code drift checker (file existence, line ranges & explicit symbols).\n\n"
     "Options:\n"
     "  --doc <file|dir>     Markdown file or directory to scan recursively (repeatable)\n"
     "  --repo <dir>         Repository root for resolving relative paths (default: .)\n"
     "  --json               Print compact JSON report\n"
     "  -h, --help           Print help\n\n"
     "Exit codes: 0 no drift, 1 drift found, 2 args/path error.\n"},
    {"prose-audit",
     "Usage: dao-code [--json] prose-audit --root <dao-root> --flow <flow> [options]\n\n"
     "Pure-C11 mechanical prose auditor for dao cards (bytes, lines, duplicate paragraph risk,\n"
     "and usage log hit counts across ti/ and yong/<flow>/).\n\n"
     "Options:\n"
     "  --root <dir>         dao repository root (required)\n"
     "  --flow <name>        Flow name under yong/ (required, e.g. code-flow)\n"
     "  --records-dir <dir>  Optional override for usage JSONL records directory\n"
     "  --large-bytes <N>    Large card threshold in bytes (default: 4096)\n"
     "  --json               Print compact JSON report\n"
     "  -h, --help           Print help\n\n"
     "Exit codes: 0 audit completed, 2 args/path/IO error.\n"},
    {"project-audit",
     "Usage: dao-code [--json] project-audit --repo <dir> [--modality <list>] [--seams-budget 5..10] "
     "[--spot-check-mode plan-only|sandbox] [--allow-dirty-baseline] [--strict] [--json-out <p>] [--md-out <p>]\n"
     "Exit codes: 0 clean, 1 Act on found, 2 tool/args/dirty-WT error.\n"},
    {"serve",
     "Usage: dao-code --data-dir <dir> serve --port <p> [--exit-on-stdin-eof]\n\n"
     "Options:\n"
     "  --port <p>           Local loopback port on 127.0.0.1 (required)\n"
     "  --exit-on-stdin-eof  Exit cleanly when stdin closes (daemon mode)\n\n"
     "Auth: Fetch token via 'dao-code serve-token --port <p>' and send header 'X-Dao-Token' "
     "(+ optional 'X-Dao-Actor').\n"},
    {"serve-token",
     "Usage: dao-code serve-token --port <p>\n\n"
     "Options:\n"
     "  --port <p>           Port of a running local 'dao-code serve' instance (required)\n\n"
     "Prints the 64-hex X-Dao-Token for that local instance.\n"},
    {"sync",
     "Usage: dao-code --data-dir <dir> sync --host <ip> --port <p> --cert <pem> --key <pem> "
     "--ca <pem> [options]\n\n"
     "Required options:\n"
     "  --host <ip>          Peer sync-serve IP or hostname\n"
     "  --port <p>           Peer mTLS port\n"
     "  --cert <pem>         Client certificate PEM path\n"
     "  --key <pem>          Client private key PEM path\n"
     "  --ca <pem>           Trusted CA certificate PEM path\n\n"
     "Optional:\n"
     "  --sni <name>         TLS SNI server name override\n"
     "  --timeout-ms <ms>    Sync RPC timeout in ms\n"},
    {"sync-serve",
     "Usage: dao-code --data-dir <dir> sync-serve --port <p> --cert <pem> --key <pem> "
     "--ca <pem> [options]\n\n"
     "Required options:\n"
     "  --port <p>           Listen port for mTLS peer sync\n"
     "  --cert <pem>         Server certificate PEM path\n"
     "  --key <pem>          Server private key PEM path\n"
     "  --ca <pem>           Client-verification CA certificate PEM path\n\n"
     "Optional:\n"
     "  --host <ip>          Bind IP address\n"
     "  --exit-on-stdin-eof  Exit cleanly when stdin closes\n"},
};

static bool_t dc__print_cmd_help(dm_in const char *pcCmd)
{
  size_t uIdx = 0u;

  if (NULL == pcCmd)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < (sizeof(s_astCmdHelps) / sizeof(s_astCmdHelps[0])); uIdx++)
  {
    if (0 == strcmp(pcCmd, s_astCmdHelps[uIdx].pcCmd))
    {
      (void)printf("%s", s_astCmdHelps[uIdx].pcText);
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dc__print_usage(void)
{
  (void)printf("dao-code %s - C11 engineering gate & three-ledger CLI (DM v3.4.1)\n"
               "Usage: dao-code [global options] <command> [args...]\n\n"
               "Global options:\n"
               "  --data-dir <dir>   Ledger root (or DAO_CODE_DATA_DIR)\n"
               "  --actor <id>       Actor identity (default: user)\n"
               "  --json             Force compact JSON output\n"
               "  -V, --version      Print version\n"
               "  -h, --help         Print help\n\n"
               "Commands:\n"
               "  scope <subcmd> [k=v | --args <json>]\n"
               "  doc <subcmd> [k=v | --args <json>]\n"
               "  tc <subcmd> [k=v | --args <json>]\n"
               "  tracker <subcmd> [k=v | --args <json>]\n"
               "  verify [--config <path>] [--cwd <dir>] [--require-ancestor <ref>] "
               "[--fetch-remote] [--max-worktrees <N>] [--cmd <sh>]... [--out <file>]... "
               "[--timeout-ms <ms>] [--report-out <path>]\n"
               "  floor-guard [--repo <dir>] [--base <ref>] [--diff <file>] [--stdin] [--strict] "
               "[--json]\n"
               "  audit-check [--ledger <file>] [--findings <file>] [--strict] [--json]\n"
               "  drift-check --doc <file|dir>... [--repo <dir>] [--json]\n"
               "  prose-audit --root <dao-root> --flow <flow> [--records-dir <dir>] "
               "[--large-bytes <N>] [--json]\n"
               "  project-audit --repo <dir> [--modality auto|all|...] [--spot-check-mode "
               "plan-only|sandbox] [--json]\n"
               "  sync-serve --port <p> --cert <pem> --key <pem> --ca <pem> [--host <ip>] "
               "[--exit-on-stdin-eof]\n"
               "  sync --host <ip> --port <p> --cert <pem> --key <pem> --ca <pem> [--sni <name>] "
               "[--timeout-ms <ms>]\n"
               "  serve --port <p> [--exit-on-stdin-eof]\n"
               "  serve-token --port <p>\n"
               "  help [command]\n\n"
               "Run 'dao-code <command> -h' or 'dao-code help <command>' for subcommands & "
               "required args.\n",
               DC_VERSION_STR);
  return;
}

static void dc__print_err(dm_in const dc_error_st *pstErr, dm_in bool_t bJson)
{
  if (DM_TRUE == bJson)
  {
    dc_json_st *pstObj = dc_json_new_obj();
    dc_sb_st stBuf;
    dc_sb_init(&stBuf);
    if (NULL != pstObj)
    {
      dc_jset_bool(pstObj, "ok", DM_FALSE);
      dc_jset_str(pstObj, "code", pstErr->acCode);
      dc_jset_str(pstObj, "message", pstErr->acMessage);
      dc_jset_opt_str(pstObj, "hint", ('\0' != pstErr->acHint[0]) ? pstErr->acHint : NULL);
      (void)dc_json_serialize(pstObj, DM_FALSE, &stBuf);
      dc_json_free(pstObj);
    }
    (void)printf("%s\n", (NULL != stBuf.pcData) ? stBuf.pcData : "{\"ok\":false}");
    dc_sb_free(&stBuf);
  }
  else
  {
    (void)fprintf(stderr, "error[%s]: %s\n", pstErr->acCode, pstErr->acMessage);
    if ('\0' != pstErr->acHint[0])
    {
      (void)fprintf(stderr, "hint: %s\n", pstErr->acHint);
    }
  }
  return;
}

static dc_json_st *dc__parse_kv_val(dm_in const char *pcVal)
{
  dc_json_st *pstParsed = NULL;
  dc_error_st stIgn;

  if ((0 == strcmp(pcVal, "true")) || (0 == strcmp(pcVal, "false")))
  {
    return dc_json_new_bool(0 == strcmp(pcVal, "true"));
  }
  if (('[' == pcVal[0]) || ('{' == pcVal[0]))
  {
    dc_err_clear(&stIgn);
    if (DC_ERR_OK == dc_json_parse(pcVal, strlen(pcVal), &pstParsed, &stIgn))
    {
      return pstParsed;
    }
  }
  {
    char *pcEnd = NULL;
    long long llVal = strtoll(pcVal, &pcEnd, 10);
    if (('\0' != pcVal[0]) && (pcEnd == pcVal + strlen(pcVal)))
    {
      return dc_json_new_int((int64)llVal);
    }
  }
  return dc_json_new_str(pcVal);
}

static int dc__cmd_action(dm_in const dc__cli_global_st *pstG, dm_in const char *pcMod,
                          dm_in int argc, dm_in char **argv)
{
  dc_sb_st stAction;
  dc_sb_st stArgsJson;
  dc_sb_st stOutJson;
  dc_json_st *pstArgs = NULL;
  dc_ctx_st *pstCtx = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  int iIdx = pstG->iCmdIdx + 1;

  dc_err_clear(&stErr);
  if (iIdx >= argc)
  {
    (void)dc_err_set(&stErr, DC_ERR_ARGS, "missing subcommand for %s", pcMod);
    dc__print_err(&stErr, pstG->bJson);
    return 1;
  }
  if (DM_TRUE == dc__is_help_flag(argv[iIdx]))
  {
    (void)dc__print_cmd_help(pcMod);
    return 0;
  }
  dc_sb_init(&stAction);
  dc_sb_init(&stArgsJson);
  dc_sb_init(&stOutJson);
  (void)dc_sb_appendf(&stAction, "%s.%s", pcMod, argv[iIdx]);
  if (NULL != stAction.pcData)
  {
    size_t uC = 0u;
    for (uC = strlen(pcMod) + 1u; uC < stAction.uLen; uC++)
    {
      if ('-' == stAction.pcData[uC])
      {
        stAction.pcData[uC] = '_';
      }
    }
  }
  iIdx++;
  pstArgs = dc_json_new_obj();

  while ((DC_ERR_OK == eRc) && (iIdx < argc))
  {
    if (DM_TRUE == dc__is_help_flag(argv[iIdx]))
    {
      (void)dc__print_cmd_help(pcMod);
      dc_json_free(pstArgs);
      dc_sb_free(&stOutJson);
      dc_sb_free(&stArgsJson);
      dc_sb_free(&stAction);
      return 0;
    }
    if ((0 == strcmp(argv[iIdx], "--args")) && ((iIdx + 1) < argc))
    {
      dc_json_free(pstArgs);
      pstArgs = NULL;
      eRc = dc_json_parse(argv[iIdx + 1], strlen(argv[iIdx + 1]), &pstArgs, &stErr);
      iIdx += 2;
    }
    else
    {
      const char *pcEq = strchr(argv[iIdx], '=');
      if ((NULL != pcEq) && (pcEq != argv[iIdx]))
      {
        char *pcK = dc_strndup(argv[iIdx], (size_t)(pcEq - argv[iIdx]), DC_MEM_TAG_UTIL);
        if (NULL != pcK)
        {
          (void)dc_json_obj_set(pstArgs, pcK, dc__parse_kv_val(pcEq + 1));
          dc_mem_free(pcK);
        }
        iIdx++;
      }
      else
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "expected key=value or --args <json>, got: %s",
                         argv[iIdx]);
      }
    }
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_json_serialize(pstArgs, DM_FALSE, &stArgsJson);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_ctx_open(pstG->pcDataDir, &pstCtx, &stErr);
  }
  if (DC_ERR_OK == eRc)
  {
    dc_call_req_st stReq;
    memset(&stReq, 0, sizeof(stReq));
    stReq.pstCtx = pstCtx;
    stReq.pcActorId = pstG->pcActor;
    stReq.pcAction = stAction.pcData;
    stReq.pcArgsJson = stArgsJson.pcData;
    eRc = dc_call(&stReq, &stOutJson, &stErr);
    dc_ctx_free(pstCtx);
  }
  if (DC_ERR_OK == eRc)
  {
    (void)printf("%s\n", (NULL != stOutJson.pcData) ? stOutJson.pcData : "{}");
  }
  else
  {
    dc__print_err(&stErr, pstG->bJson);
  }
  dc_json_free(pstArgs);
  dc_sb_free(&stOutJson);
  dc_sb_free(&stArgsJson);
  dc_sb_free(&stAction);
  return dc__err_to_exit(eRc);
}

static int dc__cmd_verify(dm_in const dc__cli_global_st *pstG, dm_in int argc, dm_in char **argv)
{
  dc_json_st *pstArgs = dc_json_new_obj();
  dc_json_st *pstCmds = NULL;
  dc_json_st *pstOuts = NULL;
  dc_sb_st stArgsJson;
  dc_sb_st stOutJson;
  dc_ctx_st *pstCtx = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  int iIdx = pstG->iCmdIdx + 1;
  int iExit = 0;

  dc_err_clear(&stErr);
  dc_sb_init(&stArgsJson);
  dc_sb_init(&stOutJson);
  while ((DC_ERR_OK == eRc) && (iIdx < argc))
  {
    if (DM_TRUE == dc__is_help_flag(argv[iIdx]))
    {
      (void)dc__print_cmd_help("verify");
      dc_json_free(pstArgs);
      dc_sb_free(&stOutJson);
      dc_sb_free(&stArgsJson);
      return 0;
    }
    if ((0 == strcmp(argv[iIdx], "--config")) && ((iIdx + 1) < argc))
    {
      dc_jset_str(pstArgs, "config", argv[iIdx + 1]);
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--cwd")) && ((iIdx + 1) < argc))
    {
      dc_jset_str(pstArgs, "cwd", argv[iIdx + 1]);
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--report-out")) && ((iIdx + 1) < argc))
    {
      dc_jset_str(pstArgs, "report_out", argv[iIdx + 1]);
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--timeout-ms")) && ((iIdx + 1) < argc))
    {
      dc_jset_int(pstArgs, "timeout_ms", (int64)strtoll(argv[iIdx + 1], NULL, 10));
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--require-ancestor")) && ((iIdx + 1) < argc))
    {
      dc_jset_str(pstArgs, "require_ancestor", argv[iIdx + 1]);
      iIdx += 2;
    }
    else if (0 == strcmp(argv[iIdx], "--fetch-remote"))
    {
      dc_jset_bool(pstArgs, "fetch_remote", DM_TRUE);
      iIdx += 1;
    }
    else if ((0 == strcmp(argv[iIdx], "--max-worktrees")) && ((iIdx + 1) < argc))
    {
      char *pcEnd = NULL;
      long long llVal = strtoll(argv[iIdx + 1], &pcEnd, 10);
      if ((NULL == pcEnd) || (pcEnd == argv[iIdx + 1]) || ('\0' != *pcEnd) || (llVal < 1))
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS,
                         "--max-worktrees requires a positive integer >= 1: %s", argv[iIdx + 1]);
      }
      else
      {
        dc_jset_int(pstArgs, "max_worktrees", (int64)llVal);
        iIdx += 2;
      }
    }
    else if ((0 == strcmp(argv[iIdx], "--cmd")) && ((iIdx + 1) < argc))
    {
      if (NULL == pstCmds)
      {
        pstCmds = dc_json_new_arr();
        (void)dc_json_obj_set(pstArgs, "commands", pstCmds);
      }
      (void)dc_json_arr_push(pstCmds, dc_json_new_str(argv[iIdx + 1]));
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--out")) && ((iIdx + 1) < argc))
    {
      if (NULL == pstOuts)
      {
        pstOuts = dc_json_new_arr();
        (void)dc_json_obj_set(pstArgs, "output_files", pstOuts);
      }
      (void)dc_json_arr_push(pstOuts, dc_json_new_str(argv[iIdx + 1]));
      iIdx += 2;
    }
    else
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS, "unknown verify option: %s", argv[iIdx]);
    }
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_json_serialize(pstArgs, DM_FALSE, &stArgsJson);
  }
  if (DC_ERR_OK == eRc)
  {
    const char *pcDir =
        ((NULL != pstG->pcDataDir) && ('\0' != pstG->pcDataDir[0])) ? pstG->pcDataDir : ".";
    eRc = dc_ctx_open(pcDir, &pstCtx, &stErr);
  }
  if (DC_ERR_OK == eRc)
  {
    dc_call_req_st stReq;
    memset(&stReq, 0, sizeof(stReq));
    stReq.pstCtx = pstCtx;
    stReq.pcActorId = pstG->pcActor;
    stReq.pcAction = "verify";
    stReq.pcArgsJson = stArgsJson.pcData;
    eRc = dc_call(&stReq, &stOutJson, &stErr);
    dc_ctx_free(pstCtx);
  }
  if (DC_ERR_OK == eRc)
  {
    dc_json_st *pstDoc = NULL;
    dc_error_st stIgn;
    (void)printf("%s\n", (NULL != stOutJson.pcData) ? stOutJson.pcData : "{}");
    dc_err_clear(&stIgn);
    if ((NULL != stOutJson.pcData) &&
        (DC_ERR_OK == dc_json_parse(stOutJson.pcData, stOutJson.uLen, &pstDoc, &stIgn)))
    {
      iExit = (DM_TRUE == dc_jget_bool(pstDoc, "pass", DM_FALSE)) ? 0 : 1;
      dc_json_free(pstDoc);
    }
  }
  else
  {
    dc__print_err(&stErr, pstG->bJson);
    iExit = dc__err_to_exit(eRc);
  }
  dc_json_free(pstArgs);
  dc_sb_free(&stOutJson);
  dc_sb_free(&stArgsJson);
  return iExit;
}

static int dc__cmd_floor_guard(dm_in const dc__cli_global_st *pstG, dm_in int argc, dm_in char **argv)
{
  dc_fg_opt_st stOpt;
  dc_fg_res_st stRes;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  bool_t bHasDiff = DM_FALSE;
  bool_t bHasRepo = DM_FALSE;
  bool_t bHasStdin = DM_FALSE;
  bool_t bHasBase = DM_FALSE;
  int iIdx = pstG->iCmdIdx + 1;
  int iScan = 0;
  int iExit = 2;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.eSource = DC_FG_SRC_REPO;
  stOpt.pcRepoDir = ".";
  stOpt.bJson = pstG->bJson;
  dc_fg_res_init(&stRes);
  dc_err_clear(&stErr);

  for (iScan = iIdx; iScan < argc; iScan++)
  {
    if (DM_TRUE == dc__is_help_flag(argv[iScan]))
    {
      (void)dc__print_cmd_help("floor-guard");
      return 0;
    }
    if (0 == strcmp(argv[iScan], "--json"))
    {
      stOpt.bJson = DM_TRUE;
    }
  }

  while ((DC_ERR_OK == eRc) && (iIdx < argc))
  {
    if (0 == strcmp(argv[iIdx], "--diff"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "floor-guard --diff requires a file path");
      }
      else
      {
        bHasDiff = DM_TRUE;
        stOpt.eSource = DC_FG_SRC_DIFF_FILE;
        stOpt.pcDiffFile = argv[iIdx + 1];
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--repo"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "floor-guard --repo requires a directory path");
      }
      else
      {
        bHasRepo = DM_TRUE;
        stOpt.eSource = DC_FG_SRC_REPO;
        stOpt.pcRepoDir = argv[iIdx + 1];
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--base"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "floor-guard --base requires a git ref");
      }
      else
      {
        bHasBase = DM_TRUE;
        stOpt.pcBaseRef = argv[iIdx + 1];
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--stdin"))
    {
      bHasStdin = DM_TRUE;
      stOpt.eSource = DC_FG_SRC_STDIN;
      iIdx++;
    }
    else if (0 == strcmp(argv[iIdx], "--strict"))
    {
      stOpt.bStrict = DM_TRUE;
      iIdx++;
    }
    else if (0 == strcmp(argv[iIdx], "--json"))
    {
      stOpt.bJson = DM_TRUE;
      iIdx++;
    }
    else
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS, "unknown floor-guard option: %s", argv[iIdx]);
    }
  }

  if (DC_ERR_OK == eRc)
  {
    int iSrcCount = ((DM_TRUE == bHasDiff) ? 1 : 0) + ((DM_TRUE == bHasRepo) ? 1 : 0) +
                    ((DM_TRUE == bHasStdin) ? 1 : 0);
    if (iSrcCount > 1)
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS,
                       "floor-guard input options (--diff / --repo / --stdin) are mutually exclusive");
    }
    else if ((DM_TRUE == bHasBase) && ((DM_TRUE == bHasDiff) || (DM_TRUE == bHasStdin)))
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS,
                       "floor-guard --base can only be used with --repo (or default repo)");
    }
  }

  if (DC_ERR_OK == eRc)
  {
    eRc = dc_floor_guard_run(&stOpt, &stRes, &stErr);
  }
  if (DC_ERR_OK == eRc)
  {
    if (DM_TRUE == stOpt.bJson)
    {
      dc_sb_st stJsonOut;
      dc_sb_init(&stJsonOut);
      if ((NULL != stRes.pstReport) &&
          (DC_ERR_OK == dc_json_serialize(stRes.pstReport, DM_FALSE, &stJsonOut)))
      {
        (void)printf("%s\n", (NULL != stJsonOut.pcData) ? stJsonOut.pcData : "{}");
      }
      else
      {
        (void)printf("{}\n");
      }
      dc_sb_free(&stJsonOut);
    }
    else if (NULL != stRes.stTextOut.pcData)
    {
      (void)printf("%s", stRes.stTextOut.pcData);
    }
    iExit = (DM_TRUE == stRes.bPass) ? 0 : 1;
  }
  else
  {
    dc__print_err(&stErr, stOpt.bJson);
    iExit = 2;
  }
  dc_fg_res_free(&stRes);
  return iExit;
}

static int dc__cmd_audit_check(dm_in const dc__cli_global_st *pstG, dm_in int argc,
                               dm_in char **argv)
{
  dc_audit_opt_st stOpt;
  dc_audit_res_st stRes;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  int iIdx = pstG->iCmdIdx + 1;
  int iScan = 0;
  int iExit = 2;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.bJson = pstG->bJson;
  dc_audit_res_init(&stRes);
  dc_err_clear(&stErr);

  for (iScan = iIdx; iScan < argc; iScan++)
  {
    if (DM_TRUE == dc__is_help_flag(argv[iScan]))
    {
      (void)dc__print_cmd_help("audit-check");
      return 0;
    }
    if (0 == strcmp(argv[iScan], "--json"))
    {
      stOpt.bJson = DM_TRUE;
    }
  }

  while ((DC_ERR_OK == eRc) && (iIdx < argc))
  {
    if (0 == strcmp(argv[iIdx], "--ledger"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "audit-check --ledger requires a file path");
      }
      else
      {
        stOpt.pcLedgerPath = argv[iIdx + 1];
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--findings"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "audit-check --findings requires a file path");
      }
      else
      {
        stOpt.pcFindingsPath = argv[iIdx + 1];
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--strict"))
    {
      stOpt.bStrict = DM_TRUE;
      iIdx++;
    }
    else if (0 == strcmp(argv[iIdx], "--json"))
    {
      stOpt.bJson = DM_TRUE;
      iIdx++;
    }
    else
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS, "unknown audit-check option: %s", argv[iIdx]);
    }
  }

  if (DC_ERR_OK == eRc)
  {
    eRc = dc_audit_check_run(&stOpt, &stRes, &stErr);
  }
  if (DC_ERR_OK == eRc)
  {
    if (DM_TRUE == stOpt.bJson)
    {
      dc_sb_st stJsonOut;
      dc_sb_init(&stJsonOut);
      if ((NULL != stRes.pstReport) &&
          (DC_ERR_OK == dc_json_serialize(stRes.pstReport, DM_FALSE, &stJsonOut)))
      {
        (void)printf("%s\n", (NULL != stJsonOut.pcData) ? stJsonOut.pcData : "{}");
      }
      else
      {
        (void)printf("{}\n");
      }
      dc_sb_free(&stJsonOut);
    }
    else if (NULL != stRes.stTextOut.pcData)
    {
      (void)printf("%s", stRes.stTextOut.pcData);
    }
    iExit = (DM_TRUE == stRes.bPass) ? 0 : 1;
  }
  else
  {
    dc__print_err(&stErr, stOpt.bJson);
    iExit = 2;
  }
  dc_audit_res_free(&stRes);
  return iExit;
}

static int dc__cmd_drift_check(dm_in const dc__cli_global_st *pstG, dm_in int argc,
                               dm_in char **argv)
{
  dc_drift_opt_st stOpt;
  dc_drift_res_st stRes;
  dc_sv_st stDocs;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  int iIdx = pstG->iCmdIdx + 1;
  int iScan = 0;
  int iExit = 2;

  memset(&stOpt, 0, sizeof(stOpt));
  dc_sv_init(&stDocs);
  stOpt.pstDocPaths = &stDocs;
  stOpt.pcRepoDir = ".";
  stOpt.bJson = pstG->bJson;
  dc_drift_res_init(&stRes);
  dc_err_clear(&stErr);

  for (iScan = iIdx; iScan < argc; iScan++)
  {
    if (DM_TRUE == dc__is_help_flag(argv[iScan]))
    {
      (void)dc__print_cmd_help("drift-check");
      dc_sv_free(&stDocs);
      return 0;
    }
    if (0 == strcmp(argv[iScan], "--json"))
    {
      stOpt.bJson = DM_TRUE;
    }
  }

  while ((DC_ERR_OK == eRc) && (iIdx < argc))
  {
    if (0 == strcmp(argv[iIdx], "--doc"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "drift-check --doc requires a file or directory path");
      }
      else
      {
        eRc = dc_sv_push(&stDocs, argv[iIdx + 1]);
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--repo"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "drift-check --repo requires a directory path");
      }
      else
      {
        stOpt.pcRepoDir = argv[iIdx + 1];
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--json"))
    {
      stOpt.bJson = DM_TRUE;
      iIdx++;
    }
    else
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS, "unknown drift-check option: %s", argv[iIdx]);
    }
  }

  if (DC_ERR_OK == eRc)
  {
    eRc = dc_drift_check_run(&stOpt, &stRes, &stErr);
  }
  if (DC_ERR_OK == eRc)
  {
    if (DM_TRUE == stOpt.bJson)
    {
      dc_sb_st stJsonOut;
      dc_sb_init(&stJsonOut);
      if ((NULL != stRes.pstReport) &&
          (DC_ERR_OK == dc_json_serialize(stRes.pstReport, DM_FALSE, &stJsonOut)))
      {
        (void)printf("%s\n", (NULL != stJsonOut.pcData) ? stJsonOut.pcData : "{}");
      }
      else
      {
        (void)printf("{}\n");
      }
      dc_sb_free(&stJsonOut);
    }
    else if (NULL != stRes.stTextOut.pcData)
    {
      (void)printf("%s", stRes.stTextOut.pcData);
    }
    iExit = (DM_TRUE == stRes.bPass) ? 0 : 1;
  }
  else
  {
    dc__print_err(&stErr, stOpt.bJson);
    iExit = 2;
  }
  dc_drift_res_free(&stRes);
  dc_sv_free(&stDocs);
  return iExit;
}

static int dc__cmd_prose_audit(dm_in const dc__cli_global_st *pstG, dm_in int argc,
                               dm_in char **argv)
{
  dc_prose_opt_st stOpt;
  dc_prose_res_st stRes;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  int iIdx = pstG->iCmdIdx + 1;
  int iScan = 0;
  int iExit = 2;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.bJson = pstG->bJson;
  dc_prose_res_init(&stRes);
  dc_err_clear(&stErr);

  for (iScan = iIdx; iScan < argc; iScan++)
  {
    if (DM_TRUE == dc__is_help_flag(argv[iScan]))
    {
      (void)dc__print_cmd_help("prose-audit");
      return 0;
    }
    if (0 == strcmp(argv[iScan], "--json"))
    {
      stOpt.bJson = DM_TRUE;
    }
  }

  while ((DC_ERR_OK == eRc) && (iIdx < argc))
  {
    if (0 == strcmp(argv[iIdx], "--root"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "prose-audit --root requires a directory path");
      }
      else
      {
        stOpt.pcDaoRoot = argv[iIdx + 1];
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--flow"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "prose-audit --flow requires a flow name");
      }
      else
      {
        stOpt.pcFlow = argv[iIdx + 1];
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--records-dir"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "prose-audit --records-dir requires a directory");
      }
      else
      {
        stOpt.pcRecordsDir = argv[iIdx + 1];
        iIdx += 2;
      }
    }
    else if (0 == strcmp(argv[iIdx], "--large-bytes"))
    {
      if ((iIdx + 1) >= argc)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "prose-audit --large-bytes requires a positive int");
      }
      else
      {
        char *pcEnd = NULL;
        long long llV = strtoll(argv[iIdx + 1], &pcEnd, 10);
        if (('\0' == argv[iIdx + 1][0]) || ('\0' != *pcEnd) || (llV <= 0))
        {
          eRc = dc_err_set(&stErr, DC_ERR_ARGS, "invalid --large-bytes value: %s", argv[iIdx + 1]);
        }
        else
        {
          stOpt.u64LargeBytes = (uint64)llV;
          iIdx += 2;
        }
      }
    }
    else if (0 == strcmp(argv[iIdx], "--json"))
    {
      stOpt.bJson = DM_TRUE;
      iIdx++;
    }
    else
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS, "unknown prose-audit option: %s", argv[iIdx]);
    }
  }

  if (DC_ERR_OK == eRc)
  {
    eRc = dc_prose_audit_run(&stOpt, &stRes, &stErr);
  }
  if (DC_ERR_OK == eRc)
  {
    if (DM_TRUE == stOpt.bJson)
    {
      dc_sb_st stJsonOut;
      dc_sb_init(&stJsonOut);
      if ((NULL != stRes.pstReport) &&
          (DC_ERR_OK == dc_json_serialize(stRes.pstReport, DM_FALSE, &stJsonOut)))
      {
        (void)printf("%s\n", (NULL != stJsonOut.pcData) ? stJsonOut.pcData : "{}");
      }
      else
      {
        (void)printf("{}\n");
      }
      dc_sb_free(&stJsonOut);
    }
    else if (NULL != stRes.stTextOut.pcData)
    {
      (void)printf("%s", stRes.stTextOut.pcData);
    }
    iExit = 0;
  }
  else
  {
    dc__print_err(&stErr, stOpt.bJson);
    iExit = 2;
  }
  dc_prose_res_free(&stRes);
  return iExit;
}

static int dc__cmd_sync(dm_in const dc__cli_global_st *pstG, dm_in bool_t bServer, dm_in int argc,
                        dm_in char **argv)
{
  dc_sync_opt_st stOpt;
  dc_sb_st stOut;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  int iIdx = pstG->iCmdIdx + 1;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcDataDir = pstG->pcDataDir;
  dc_err_clear(&stErr);
  dc_sb_init(&stOut);
  while ((DC_ERR_OK == eRc) && (iIdx < argc))
  {
    if (DM_TRUE == dc__is_help_flag(argv[iIdx]))
    {
      (void)dc__print_cmd_help((DM_TRUE == bServer) ? "sync-serve" : "sync");
      dc_sb_free(&stOut);
      return 0;
    }
    if ((0 == strcmp(argv[iIdx], "--host")) && ((iIdx + 1) < argc))
    {
      stOpt.pcHost = argv[iIdx + 1];
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--port")) && ((iIdx + 1) < argc))
    {
      stOpt.u16Port = (uint16)strtol(argv[iIdx + 1], NULL, 10);
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--cert")) && ((iIdx + 1) < argc))
    {
      stOpt.pcCertPem = argv[iIdx + 1];
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--key")) && ((iIdx + 1) < argc))
    {
      stOpt.pcKeyPem = argv[iIdx + 1];
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--ca")) && ((iIdx + 1) < argc))
    {
      stOpt.pcCaPem = argv[iIdx + 1];
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--sni")) && ((iIdx + 1) < argc))
    {
      stOpt.pcServerName = argv[iIdx + 1];
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--timeout-ms")) && ((iIdx + 1) < argc))
    {
      stOpt.u32TimeoutMs = (uint32)strtol(argv[iIdx + 1], NULL, 10);
      iIdx += 2;
    }
    else if (0 == strcmp(argv[iIdx], "--exit-on-stdin-eof"))
    {
      stOpt.bExitOnStdinEof = DM_TRUE;
      iIdx++;
    }
    else
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS, "unknown sync option: %s", argv[iIdx]);
    }
  }
  if (DC_ERR_OK == eRc)
  {
    if (DM_TRUE == bServer)
    {
      eRc = dc_sync_serve_run(&stOpt, &stErr);
    }
    else
    {
      eRc = dc_sync_client_run(&stOpt, &stOut, &stErr);
      if (DC_ERR_OK == eRc)
      {
        (void)printf("%s\n", (NULL != stOut.pcData) ? stOut.pcData : "{}");
      }
    }
  }
  if (DC_ERR_OK != eRc)
  {
    dc__print_err(&stErr, pstG->bJson);
  }
  dc_sb_free(&stOut);
  return dc__err_to_exit(eRc);
}

static int dc__cmd_serve(dm_in const dc__cli_global_st *pstG, dm_in bool_t bTokenOnly,
                         dm_in int argc, dm_in char **argv)
{
  dc_http_opt_st stOpt;
  dc_sb_st stTok;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  int iIdx = pstG->iCmdIdx + 1;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcDataDir = pstG->pcDataDir;
  dc_err_clear(&stErr);
  dc_sb_init(&stTok);
  while ((DC_ERR_OK == eRc) && (iIdx < argc))
  {
    if (DM_TRUE == dc__is_help_flag(argv[iIdx]))
    {
      (void)dc__print_cmd_help((DM_TRUE == bTokenOnly) ? "serve-token" : "serve");
      dc_sb_free(&stTok);
      return 0;
    }
    if ((0 == strcmp(argv[iIdx], "--port")) && ((iIdx + 1) < argc))
    {
      stOpt.u16Port = (uint16)strtol(argv[iIdx + 1], NULL, 10);
      iIdx += 2;
    }
    else if (0 == strcmp(argv[iIdx], "--exit-on-stdin-eof"))
    {
      stOpt.bExitOnStdinEof = DM_TRUE;
      iIdx++;
    }
    else
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS, "unknown serve option: %s", argv[iIdx]);
    }
  }
  if (DC_ERR_OK == eRc)
  {
    if (DM_TRUE == bTokenOnly)
    {
      eRc = dc_http_token_read(stOpt.u16Port, &stTok, &stErr);
      if (DC_ERR_OK == eRc)
      {
        (void)printf("%s\n", stTok.pcData);
      }
    }
    else
    {
      eRc = dc_http_serve_run(&stOpt, &stErr);
    }
  }
  if (DC_ERR_OK != eRc)
  {
    dc__print_err(&stErr, pstG->bJson);
  }
  dc_sb_free(&stTok);
  return dc__err_to_exit(eRc);
}

static bool_t dc__find_project_audit_script(dm_in const char *pcArgv0, dm_out dc_sb_st *pstOut)
{
  static const char *const s_apcRel[] = {
      "../tools/project_health_audit.py",
      "../../tools/project_health_audit.py",
      "../../yong/code-flow/qi/public/tools/project_health_audit.py",
  };
  char acBuf[1024];
  size_t uLen = sizeof(acBuf);
  const char *pcExe = NULL;

  dc_sb_clear(pstOut);
  if ((0 == dc_plat_getenv("DAO_ROOT", acBuf, sizeof(acBuf))) && ('\0' != acBuf[0]))
  {
    (void)dc_plat_path_join(pstOut, acBuf,
                            "yong/code-flow/qi/public/tools/project_health_audit.py");
    if (DM_TRUE == dc_plat_path_is_file(pstOut->pcData))
    {
      return DM_TRUE;
    }
  }
  if ((0 == dm_exepath(acBuf, &uLen)) && ('\0' != acBuf[0]))
  {
    pcExe = acBuf;
  }
  else if ((NULL != pcArgv0) && ('\0' != pcArgv0[0]))
  {
    pcExe = pcArgv0;
  }
  if (NULL != pcExe)
  {
    const char *pcSlash = strrchr(pcExe, '/');
    const char *pcBack = strrchr(pcExe, '\\');
    const char *pcSep = (NULL == pcSlash)
                            ? pcBack
                            : ((NULL == pcBack) ? pcSlash : ((pcSlash > pcBack) ? pcSlash : pcBack));
    if (NULL != pcSep)
    {
      dc_sb_st stDir;
      size_t uK = 0u;
      dc_sb_init(&stDir);
      (void)dc_sb_append_n(&stDir, pcExe, (size_t)(pcSep - pcExe));
      for (uK = 0u; uK < (sizeof(s_apcRel) / sizeof(s_apcRel[0])); uK++)
      {
        (void)dc_plat_path_join(pstOut, stDir.pcData, s_apcRel[uK]);
        if (DM_TRUE == dc_plat_path_is_file(pstOut->pcData))
        {
          dc_sb_free(&stDir);
          return DM_TRUE;
        }
      }
      dc_sb_free(&stDir);
    }
  }
  dc_sb_clear(pstOut);
  (void)dc_sb_append(pstOut, "yong/code-flow/qi/public/tools/project_health_audit.py");
  return dc_plat_path_is_file(pstOut->pcData);
}

static int dc__cmd_project_audit(dm_in const dc__cli_global_st *pstG, dm_in int argc,
                                 dm_in char **argv)
{
  static const char *const s_apcPy[2] = {
#if defined(_WIN32)
      "python", "python3"
#else
      "python3", "python"
#endif
  };
  const char *apcArgs[96] = {s_apcPy[0], "-I", "-B", NULL};
  dc_sb_st stScript;
  dc_spawn_cfg_st stCfg;
  dc_spawn_res_st stRes;
  bool_t bHasJson = DM_FALSE;
  int iIdx = pstG->iCmdIdx + 1;
  int iArgc = 4;
  int iRc = 2;

  memset(&stCfg, 0, sizeof(stCfg));
  for (; iIdx < argc; iIdx++)
  {
    if (DM_TRUE == dc__is_help_flag(argv[iIdx]))
    {
      (void)dc__print_cmd_help("project-audit");
      return 0;
    }
    if (0 == strcmp(argv[iIdx], "--json"))
    {
      bHasJson = DM_TRUE;
    }
  }
  dc_sb_init(&stScript);
  if (DM_FALSE == dc__find_project_audit_script((argc > 0) ? argv[0] : NULL, &stScript))
  {
    (void)fprintf(stderr, "error[io]: project_health_audit.py not found\n");
    dc_sb_free(&stScript);
    return 2;
  }
  apcArgs[3] = stScript.pcData;
  if ((DM_TRUE == pstG->bJson) && (DM_FALSE == bHasJson))
  {
    apcArgs[iArgc++] = "--json";
  }
  for (iIdx = pstG->iCmdIdx + 1; (iIdx < argc) && (iArgc < 95); iIdx++)
  {
    apcArgs[iArgc++] = argv[iIdx];
  }
  stCfg.ppcArgv = apcArgs;
  stCfg.u32TimeoutMs = 180000u;
  for (iIdx = 0; iIdx < 2; iIdx++)
  {
    apcArgs[0] = s_apcPy[iIdx];
    stCfg.pcFile = s_apcPy[iIdx];
    memset(&stRes, 0, sizeof(stRes));
    if ((DM_OK == dc_plat_spawn_sync(&stCfg, &stRes)) && (9009 != stRes.i64ExitCode) &&
        (127 != stRes.i64ExitCode))
    {
      break;
    }
    dc_spawn_res_free(&stRes);
  }
  if (2 == iIdx)
  {
    (void)fprintf(stderr, "error[io]: failed to spawn python3/python for project-audit\n");
  }
  else
  {
    if ((NULL != stRes.stStdout.pcData) && (stRes.stStdout.uLen > 0u))
    {
      (void)fwrite(stRes.stStdout.pcData, 1u, stRes.stStdout.uLen, stdout);
    }
    if ((NULL != stRes.stStderr.pcData) && (stRes.stStderr.uLen > 0u))
    {
      (void)fwrite(stRes.stStderr.pcData, 1u, stRes.stStderr.uLen, stderr);
    }
    iRc = (DM_TRUE == stRes.bTimedOut) ? 2 : (int)stRes.i64ExitCode;
    dc_spawn_res_free(&stRes);
  }
  dc_sb_free(&stScript);
  return iRc;
}

int main(int argc, char **argv)
{
  dc__cli_global_st stG;
  const char *pcCmd = NULL;
  int iIdx = 1;

  dc_mem_init();
  memset(&stG, 0, sizeof(stG));
  stG.pcActor = "user";

  while (iIdx < argc)
  {
    if ((0 == strcmp(argv[iIdx], "-h")) || (0 == strcmp(argv[iIdx], "--help")))
    {
      dc__print_usage();
      return 0;
    }
    if ((0 == strcmp(argv[iIdx], "-V")) || (0 == strcmp(argv[iIdx], "--version")))
    {
      (void)printf("dao-code %s\n", DC_VERSION_STR);
      return 0;
    }
    if ((0 == strcmp(argv[iIdx], "--data-dir")) && ((iIdx + 1) < argc))
    {
      stG.pcDataDir = argv[iIdx + 1];
      iIdx += 2;
    }
    else if ((0 == strcmp(argv[iIdx], "--actor")) && ((iIdx + 1) < argc))
    {
      stG.pcActor = argv[iIdx + 1];
      iIdx += 2;
    }
    else if (0 == strcmp(argv[iIdx], "--json"))
    {
      stG.bJson = DM_TRUE;
      iIdx++;
    }
    else
    {
      break;
    }
  }
  if (iIdx >= argc)
  {
    dc__print_usage();
    return 1;
  }
  stG.iCmdIdx = iIdx;
  pcCmd = argv[iIdx];

  if (0 == strcmp(pcCmd, "help"))
  {
    if ((iIdx + 1) < argc)
    {
      if (DM_TRUE == dc__print_cmd_help(argv[iIdx + 1]))
      {
        return 0;
      }
      (void)fprintf(stderr, "error[args]: unknown command: %s\n", argv[iIdx + 1]);
      return 1;
    }
    dc__print_usage();
    return 0;
  }
  if ((0 == strcmp(pcCmd, "scope")) || (0 == strcmp(pcCmd, "doc")) || (0 == strcmp(pcCmd, "tc")) ||
      (0 == strcmp(pcCmd, "tracker")))
  {
    return dc__cmd_action(&stG, pcCmd, argc, argv);
  }
  if (0 == strcmp(pcCmd, "verify"))
  {
    return dc__cmd_verify(&stG, argc, argv);
  }
  if (0 == strcmp(pcCmd, "floor-guard"))
  {
    return dc__cmd_floor_guard(&stG, argc, argv);
  }
  if (0 == strcmp(pcCmd, "audit-check"))
  {
    return dc__cmd_audit_check(&stG, argc, argv);
  }
  if (0 == strcmp(pcCmd, "drift-check"))
  {
    return dc__cmd_drift_check(&stG, argc, argv);
  }
  if (0 == strcmp(pcCmd, "prose-audit"))
  {
    return dc__cmd_prose_audit(&stG, argc, argv);
  }
  if (0 == strcmp(pcCmd, "project-audit"))
  {
    return dc__cmd_project_audit(&stG, argc, argv);
  }
  if (0 == strcmp(pcCmd, "sync-serve"))
  {
    return dc__cmd_sync(&stG, DM_TRUE, argc, argv);
  }
  if (0 == strcmp(pcCmd, "sync"))
  {
    return dc__cmd_sync(&stG, DM_FALSE, argc, argv);
  }
  if (0 == strcmp(pcCmd, "serve"))
  {
    return dc__cmd_serve(&stG, DM_FALSE, argc, argv);
  }
  if (0 == strcmp(pcCmd, "serve-token"))
  {
    return dc__cmd_serve(&stG, DM_TRUE, argc, argv);
  }
  (void)fprintf(stderr, "error[args]: unknown command: %s\n", pcCmd);
  return 1;
}
