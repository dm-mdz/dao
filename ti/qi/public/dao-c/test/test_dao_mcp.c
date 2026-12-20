/**
 ******************************************************************************
 * @file    test_dao_mcp.c
 * @author  dao
 * @version 0.2.0
 * @brief   TC-DAO-33 ~ TC-DAO-35 MCP stdio JSON-RPC 2.0 真实子进程管道测试。
 *
 * 通过 dao_plat_spawn_sync 真实拉起 dao mcp 子进程并经 stdin/stdout/stderr 管道验证：
 * - TC-DAO-33：POST/QC/DIRECTOR 角色过滤、dao_present 与 on_behalf 隐藏、
 *              as_user/quote 注入、readOnlyHint、initialize 协议版本协商；
 * - TC-DAO-34：开启 DM_LOG_DEBUG 跑完整 initialize -> tools/list -> tools/call
 *              管道，逐行校验 stdout 100% 合法 JSON-RPC 2.0、0 字节日志污染；
 * - TC-DAO-35：非法 JSON (-32700)、超长行 (-32700)、未知方法 (-32601)、
 *              缺必选参数 (-32602)、批处理与通知不回、故障后进程持续存活响应。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>
#include <string.h>

static int s_iPass = 0;
static int s_iFail = 0;

#define CHECK(cond, msg)                                                                           \
  do                                                                                               \
  {                                                                                                \
    if (cond)                                                                                      \
    {                                                                                              \
      s_iPass++;                                                                                   \
    }                                                                                              \
    else                                                                                           \
    {                                                                                              \
      s_iFail++;                                                                                   \
      (void)fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));                      \
    }                                                                                              \
  } while (0)

static void dao__write_str(dm_in const char *pcPath, dm_in const char *pcText)
{
  const char *pcSep = dao_path_last_sep(pcPath);
  if (NULL != pcSep)
  {
    dao_sb_st stDir;
    dao_sb_init(&stDir);
    (void)dao_sb_append_n(&stDir, pcPath, (size_t)(pcSep - pcPath));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    dao_sb_free(&stDir);
  }
  (void)dm_fs_write_atomic(pcPath, pcText, strlen(pcText), 0644);
  return;
}

static void dao__setup_repo(dm_in const char *pcRoot)
{
  dao_sb_st stP;
  dao_sb_init(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", pcRoot);
  dao__write_str(stP.pcData, "[storage]\ngit_commit = false\n[gate]\nepisode_pattern = \"\"\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/mcp-flow/dao/public/dao-tool.md", pcRoot);
  dao__write_str(stP.pcData,
                 "---\nid: dao-tool\nlayer: 道\nmode: 固定\ntitle: 管道原则\nparent: []\nuses: []\n"
                 "use_when: 通用\nnot_when: 无\nproblem_types: [测试]\npreconditions:\n  - 就绪\n"
                 "lifecycle: 在用\nversion: 1\n---\n# 管道原则\n\n## 原则\n\n简明。\n\n"
                 "## 执行清单\n\n1. 执行\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/mcp-flow/qi/public/qi-tool.md", pcRoot);
  dao__write_str(stP.pcData,
                 "---\nid: qi-tool\nlayer: 器\nmode: 固定\ntitle: 工具卡\nparent: []\nuses: []\n"
                 "use_when: 通用\nnot_when: 无\nproblem_types: [测试]\npreconditions:\n  - 就绪\n"
                 "lifecycle: 在用\nversion: 1\n---\n# 工具卡\n\n## 原则\n\n简明。\n\n"
                 "## 执行清单\n\n1. 执行\n");
  dao_sb_free(&stP);
  return;
}

static void dao__split_lines(dm_in const char *pcText, dm_out dao_sv_st *pstLines)
{
  const char *pcCur = (NULL != pcText) ? pcText : "";

  dao_sv_init(pstLines);
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    while ((uLen > 0u) && ('\r' == pcCur[uLen - 1u]))
    {
      uLen--;
    }
    if (uLen > 0u)
    {
      (void)dao_sv_push_n(pstLines, pcCur, uLen);
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1;
  }
  return;
}

static const dao_json_st *dao__find_tool(dm_in const dao_json_st *pstToolsArr,
                                         dm_in const char *pcName)
{
  size_t uIdx = 0u;

  if ((NULL == pstToolsArr) || (DAO_JSON_ARR != pstToolsArr->eType))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstToolsArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstT = pstToolsArr->u.stArr.ppstItems[uIdx];
    const dao_json_st *pstN = (NULL != pstT) ? dao_json_obj_get(pstT, "name") : NULL;
    if ((NULL != pstN) && (DAO_JSON_STR == pstN->eType) && (0 == strcmp(pstN->u.pcStr, pcName)))
    {
      return pstT;
    }
  }
  return NULL;
}

typedef struct dao__mcp_run_req
{
  const char *pcBin;
  const char *pcRoot;
  const char *pcRole;
  const char *pcName;
  bool_t bCoreOnly;
} dao__mcp_run_req_st;

static int dao__run_mcp_ex(dm_in const dao__mcp_run_req_st *pstReq, dm_in const char *pcStdin,
                           dm_out dao_spawn_res_st *pstRes)
{
  const char *apcArgv[14];
  dao_spawn_cfg_st stCfg;
  int iN = 0;

  apcArgv[iN++] = pstReq->pcBin;
  apcArgv[iN++] = "--root";
  apcArgv[iN++] = pstReq->pcRoot;
  apcArgv[iN++] = "--flow";
  apcArgv[iN++] = "mcp-flow";
  apcArgv[iN++] = "--role";
  apcArgv[iN++] = pstReq->pcRole;
  if (NULL != pstReq->pcName)
  {
    apcArgv[iN++] = "--name";
    apcArgv[iN++] = pstReq->pcName;
  }
  apcArgv[iN++] = "mcp";
  if (DM_TRUE == pstReq->bCoreOnly)
  {
    apcArgv[iN++] = "--core-tools-only";
  }
  apcArgv[iN] = NULL;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = pstReq->pcBin;
  stCfg.ppcArgv = apcArgv;
  stCfg.u32TimeoutMs = 15000u;
  stCfg.uMaxOutBytes = 2u * 1024u * 1024u;
  stCfg.pcStdinData = pcStdin;
  stCfg.uStdinLen = strlen(pcStdin);
  return dao_plat_spawn_sync(&stCfg, pstRes);
}

static int dao__run_mcp(dm_in const char *pcBin, dm_in const char *pcRoot, dm_in const char *pcRole,
                        dm_in const char *pcName, dm_in const char *pcStdin,
                        dm_out dao_spawn_res_st *pstRes)
{
  dao__mcp_run_req_st stReq;

  stReq.pcBin = pcBin;
  stReq.pcRoot = pcRoot;
  stReq.pcRole = pcRole;
  stReq.pcName = pcName;
  stReq.bCoreOnly = DM_FALSE;
  return dao__run_mcp_ex(&stReq, pcStdin, pstRes);
}

/* TC-DAO-33: initialize 版本协商 + POST/QC/DIRECTOR 角色过滤 + readOnlyHint + 隐藏冻结项 */
static void dao__test_tc33_roles_and_init(dm_in const char *pcBin, dm_in const char *pcRoot)
{
  const char *pcScript = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\","
                         "\"params\":{\"protocolVersion\":\"2025-03-26\"}}\n"
                         "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"initialize\","
                         "\"params\":{\"protocolVersion\":\"9999-unknown\"}}\n"
                         "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"
                         "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\"}\n";
  dao_spawn_res_st stRes;
  dao_sv_st stLines;
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;

  /* 1. POST role */
  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "岗位", "岗·alpha", pcScript, &stRes),
        "TC-DAO-33 spawn POST mcp succeeds");
  CHECK(0 == stRes.i64ExitCode, "TC-DAO-33 POST mcp exits 0");
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  CHECK(3u == stLines.uLen, "TC-DAO-33 notification produces no reply (3 replies for 4 msgs)");
  if (3u == stLines.uLen)
  {
    CHECK(DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr), "parse init #1");
    CHECK(NULL != strstr(stLines.ppcItems[0], "\"protocolVersion\":\"2025-03-26\""),
          "TC-DAO-33 echoes supported version 2025-03-26");
    dao_json_free(pstJ);

    CHECK(NULL != strstr(stLines.ppcItems[1], "\"protocolVersion\":\"2025-06-18\""),
          "TC-DAO-33 falls back to latest 2025-06-18 on unknown version");

    if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[2], &pstJ, &stErr))
    {
      const dao_json_st *pstTools = dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
      const dao_json_st *pstSearch = dao__find_tool(pstTools, "dao_search");
      const dao_json_st *pstSelect = dao__find_tool(pstTools, "dao_select");
      const dao_json_st *pstReview = dao__find_tool(pstTools, "dao_review");
      CHECK(NULL != pstSearch, "POST sees dao_search");
      CHECK((NULL != pstSearch) && (NULL != dao_json_obj_get(pstSearch, "annotations")),
            "TC-DAO-33 read-only dao_search has readOnlyHint annotation");
      CHECK((NULL != pstSelect) && (NULL == dao_json_obj_get(pstSelect, "annotations")),
            "TC-DAO-33 mutating dao_select has no readOnlyHint");
      CHECK(NULL == dao__find_tool(pstTools, "dao_present"), "TC-DAO-33 hides frozen dao_present");
      CHECK(NULL != dao__find_tool(pstTools, "dao_write"), "POST sees dao_write (0.2.1 sep)");
      CHECK(NULL != dao__find_tool(pstTools, "dao_lock_status"), "POST sees read-only dao_lock_status");
      CHECK(NULL == dao__find_tool(pstTools, "dao_lock"), "MCP never exposes dao_lock");
      CHECK(NULL == dao__find_tool(pstTools, "dao_unlock"), "MCP never exposes dao_unlock");
      CHECK(NULL == dao__find_tool(pstTools, "dao_cards"), "POST cannot see dao_cards");
      if (NULL != pstReview)
      {
        const dao_json_st *pstProps =
            dao_json_obj_get(dao_json_obj_get(pstReview, "inputSchema"), "properties");
        CHECK(NULL == dao_json_obj_get(pstProps, "as_user"),
              "POST dao_review schema does not expose as_user");
      }
      dao_json_free(pstJ);
    }
  }
  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);

  /* 2. QC role: 0.2.1 default full tools + --core-tools-only slim (<=18) */
  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "质检", "质检·beta",
                              "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n"
                              "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\","
                              "\"params\":{\"name\":\"dao_cards\",\"arguments\":{}}}\n",
                              &stRes),
        "TC-DAO-33 spawn QC default full mcp succeeds");
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  if ((stLines.uLen >= 2u) && (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr)))
  {
    const dao_json_st *pstTools = dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
    CHECK((NULL != pstTools) && (pstTools->u.stArr.uLen >= 30u),
          "DAO-021 default MCP exposes full role toolset (>=30 for QC)");
    CHECK(NULL != dao__find_tool(pstTools, "dao_review"), "QC full sees dao_review");
    CHECK(NULL != dao__find_tool(pstTools, "dao_judgments"), "QC full sees dao_judgments");
    CHECK(NULL != dao__find_tool(pstTools, "dao_cards"), "QC full sees dao_cards");
    CHECK(NULL != dao__find_tool(pstTools, "dao_model_stats"), "QC full sees dao_model_stats");
    CHECK(NULL == dao__find_tool(pstTools, "dao_approve"), "QC cannot see dao_approve");
    CHECK(NULL == dao__find_tool(pstTools, "dao_present"), "QC hides dao_present");
    CHECK(NULL != strstr(stLines.ppcItems[1], "\"isError\":false"),
          "TC-DAO-33 tools/call dao_cards succeeds");
    dao_json_free(pstJ);
  }
  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);

  {
    dao__mcp_run_req_st stSlimReq = {pcBin, pcRoot, "质检", "质检·beta", DM_TRUE};
    CHECK(DM_OK == dao__run_mcp_ex(&stSlimReq,
                                   "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n",
                                   &stRes),
          "TC-DAO-33 --core-tools-only slim mcp succeeds");
    dao__split_lines(stRes.stStdout.pcData, &stLines);
    if ((stLines.uLen >= 1u) && (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr)))
    {
      const dao_json_st *pstTools = dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
      /* DAO-050: 补齐 0.2.1 核心工具（+select_chain/queue/trace/model_stats/lock_status -backfill）后核心集 <= 25（QC=19） */
      CHECK((NULL != pstTools) && (pstTools->u.stArr.uLen <= 25u),
            "DAO-050 --core-tools-only exposes <= 25 core tools for QC");
      CHECK(NULL != dao__find_tool(pstTools, "dao_select_chain"),
            "DAO-050 QC slim includes dao_select_chain");
      CHECK(NULL != dao__find_tool(pstTools, "dao_trace"), "DAO-050 QC slim includes dao_trace");
      CHECK(NULL != dao__find_tool(pstTools, "dao_model_stats"),
            "DAO-050 QC slim includes dao_model_stats");
      CHECK(NULL != dao__find_tool(pstTools, "dao_lock_status"),
            "DAO-050 QC slim includes dao_lock_status");
      CHECK(NULL == dao__find_tool(pstTools, "dao_backfill"), "DAO-050 QC slim omits dao_backfill");
      CHECK(NULL == dao__find_tool(pstTools, "dao_tools"), "DAO-050 QC slim hides dao_tools");
      CHECK(NULL == dao__find_tool(pstTools, "dao_judgments"), "QC slim hides dao_judgments");
      CHECK(NULL == dao__find_tool(pstTools, "dao_cards"), "QC slim hides dao_cards");
      dao_json_free(pstJ);
    }
    dao_sv_free(&stLines);
    dao_spawn_res_free(&stRes);
  }

  /* Director full default: exposes >= 40 tools, no lock/unlock */
  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "总监", "总监·all",
                              "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n",
                              &stRes),
        "DAO-021 Director default full mcp succeeds");
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  if ((stLines.uLen >= 1u) && (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr)))
  {
    const dao_json_st *pstTools = dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
    CHECK((NULL != pstTools) && (pstTools->u.stArr.uLen >= 40u),
          "DAO-021 Director default MCP exposes >= 40 tools");
    CHECK(NULL != dao__find_tool(pstTools, "dao_select_chain"), "Director sees dao_select_chain");
    CHECK(NULL != dao__find_tool(pstTools, "dao_batch_draft"), "Director sees dao_batch_draft");
    CHECK(NULL != dao__find_tool(pstTools, "dao_lock_status"), "Director sees dao_lock_status");
    CHECK(NULL == dao__find_tool(pstTools, "dao_unlock"), "Director MCP never exposes dao_unlock");
    dao_json_free(pstJ);
  }
  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);

  /* Skip old block below (already covered above) */
  if (0)
  {
    dao__mcp_run_req_st stAllReq = {pcBin, pcRoot, "质检", "质检·beta", DM_FALSE};
    CHECK(DM_OK == dao__run_mcp_ex(&stAllReq,
                                   "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n",
                                   &stRes),
          "TC-DAO-33 spawn QC --all-tools mcp succeeds");
    dao__split_lines(stRes.stStdout.pcData, &stLines);
    if ((stLines.uLen >= 1u) && (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr)))
    {
      const dao_json_st *pstTools = dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
      CHECK(NULL != dao__find_tool(pstTools, "dao_judgments"), "QC --all-tools sees dao_judgments");
      CHECK(NULL != dao__find_tool(pstTools, "dao_cards"), "QC --all-tools sees dao_cards");
      CHECK(NULL == dao__find_tool(pstTools, "dao_present"), "QC --all-tools hides dao_present");
      dao_json_free(pstJ);
    }
    dao_sv_free(&stLines);
    dao_spawn_res_free(&stRes);
  }

  /* 3. DIRECTOR role */
  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "总监", "总监·alpha",
                              "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n", &stRes),
        "TC-DAO-33 spawn DIRECTOR mcp succeeds");
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  if ((stLines.uLen >= 1u) && (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr)))
  {
    const dao_json_st *pstTools = dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
    const dao_json_st *pstApprove = dao__find_tool(pstTools, "dao_approve");
    CHECK(NULL != dao__find_tool(pstTools, "dao_write"), "DIRECTOR sees dao_write");
    CHECK(NULL == dao__find_tool(pstTools, "dao_present"), "DIRECTOR hides frozen dao_present");
    CHECK(NULL != pstApprove, "DIRECTOR sees dao_approve");
    if (NULL != pstApprove)
    {
      const dao_json_st *pstProps =
          dao_json_obj_get(dao_json_obj_get(pstApprove, "inputSchema"), "properties");
      CHECK(NULL != dao_json_obj_get(pstProps, "as_user"),
            "TC-DAO-33 DIRECTOR dao_approve has as_user");
      CHECK(NULL != dao_json_obj_get(pstProps, "quote"),
            "TC-DAO-33 DIRECTOR dao_approve has quote");
      CHECK(NULL == dao_json_obj_get(pstProps, "on_behalf"),
            "TC-DAO-33 dao_approve hides frozen on_behalf");
    }
    dao_json_free(pstJ);
  }
  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);
  return;
}

/* TC-DAO-34: 开启 DM_LOG_DEBUG 跑完整管道，校验 stdout 100% 合法 JSON-RPC、0 字节日志污染 */
static void dao__test_tc34_zero_stdout_pollution(dm_in const char *pcBin, dm_in const char *pcRoot)
{
  dao_sb_st stArt;
  dao_sb_st stScript;
  dao_spawn_res_st stRes;
  dao_sv_st stLines;
  size_t uIdx = 0u;
  bool_t bAllValid = DM_TRUE;

  dao_sb_init(&stArt);
  dao_sb_init(&stScript);
  (void)dao_sb_appendf(&stArt, "%s/mcp_out.txt", pcRoot);
  dao__write_str(stArt.pcData, "mcp pipeline artifact");

  (void)dao_sb_appendf(
      &stScript,
      "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\","
      "\"params\":{\"protocolVersion\":\"2025-06-18\"}}\n"
      "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"dao_start_task\",\"arguments\":{\"episode\":\"mcp-01\","
      "\"subtask\":\"测试\",\"goal\":\"验证管道\",\"kind\":\"固定\"}}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"dao_select\",\"arguments\":{\"card\":\"dao-tool\"}}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"dao_finish\",\"arguments\":{\"outputs\":[\"%s\"],"
      "\"exit_code\":0}}}\n",
      stArt.pcData);

  (void)dm_os_setenv("DM_LOG_DEBUG", "1");
  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "岗位", "岗·pipe", stScript.pcData, &stRes),
        "TC-DAO-34 spawn mcp with DM_LOG_DEBUG=1 succeeds");
  (void)dm_os_unsetenv("DM_LOG_DEBUG");

  CHECK(0 == stRes.i64ExitCode, "TC-DAO-34 mcp exits 0");
  CHECK((NULL != stRes.stStderr.pcData) && (stRes.stStderr.uLen > 0u),
        "TC-DAO-34 DM_LOG_DEBUG actually emitted debug logs to stderr");

  dao__split_lines(stRes.stStdout.pcData, &stLines);
  CHECK(5u == stLines.uLen, "TC-DAO-34 exact 5 JSON-RPC responses on stdout");
  for (uIdx = 0u; uIdx < stLines.uLen; uIdx++)
  {
    dao_json_st *pstDoc = NULL;
    dao_error_st stErr;
    dao_err_clear(&stErr);
    if ((DAO_ERR_OK != dao_json_parse(stLines.ppcItems[uIdx], &pstDoc, &stErr)) ||
        (DAO_JSON_OBJ != pstDoc->eType) || (NULL == dao_json_obj_get(pstDoc, "jsonrpc")))
    {
      bAllValid = DM_FALSE;
    }
    dao_json_free(pstDoc);
  }
  CHECK(DM_TRUE == bAllValid, "TC-DAO-34 every stdout line is strict JSON-RPC 2.0 (0 log bytes)");
  if (stLines.uLen >= 5u)
  {
    CHECK(NULL != strstr(stLines.ppcItems[4], "\"isError\":false"),
          "TC-DAO-34 tools/call dao_finish succeeded cleanly");
  }

  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);
  dao_sb_free(&stScript);
  dao_sb_free(&stArt);
  return;
}

/* TC-DAO-35: 非法 JSON(-32700)、超长行(-32700)、未知方法(-32601)、缺必选(-32602)、批处理与存活 */
static void dao__test_tc35_errors_and_batch(dm_in const char *pcBin, dm_in const char *pcRoot)
{
  dao_sb_st stScript;
  dao_spawn_res_st stRes;
  dao_sv_st stLines;
  size_t uIdx = 0u;

  dao_sb_init(&stScript);
  /* 1. 非法 JSON -> -32700 */
  (void)dao_sb_append(&stScript, "{broken json line\n");
  /* 2. 超长行（> DAO_MCP_MAX_LINE=512）-> -32700 */
  (void)dao_sb_append(&stScript, "{\"jsonrpc\":\"2.0\",\"id\":99,\"pad\":\"");
  for (uIdx = 0u; uIdx < 700u; uIdx++)
  {
    (void)dao_sb_append_ch(&stScript, 'x');
  }
  (void)dao_sb_append(&stScript, "\"}\n");
  /* 3. 未知方法 -> -32601 */
  (void)dao_sb_append(&stScript, "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"no/such\"}\n");
  /* 4. tools/call 缺必选参数 -> -32602 */
  (void)dao_sb_append(
      &stScript,
      "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"dao_start_task\",\"arguments\":{\"episode\":\"mcp-01\"}}}\n");
  /* 5. JSON-RPC 2.0 批处理（含 1 个通知 + 2 个合法请求） */
  (void)dao_sb_append(&stScript,
                      "[{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"},"
                      "{\"jsonrpc\":\"2.0\",\"id\":20,\"method\":\"ping\"},"
                      "{\"jsonrpc\":\"2.0\",\"id\":21,\"method\":\"resources/list\"}]\n");
  /* 6. 畸形报文后进程依然存活响应最终 ping */
  (void)dao_sb_append(&stScript, "{\"jsonrpc\":\"2.0\",\"id\":30,\"method\":\"ping\"}\n");

  (void)dm_os_setenv("DAO_MCP_MAX_LINE", "512");
  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "总监", "总监·err", stScript.pcData, &stRes),
        "TC-DAO-35 spawn mcp for error resilience succeeds");
  (void)dm_os_unsetenv("DAO_MCP_MAX_LINE");

  CHECK(0 == stRes.i64ExitCode, "TC-DAO-35 process stays alive and exits 0 cleanly");
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  CHECK(6u == stLines.uLen,
        "TC-DAO-35 exact 6 responses (bad json, overlong, -32601, -32602, batch, ping)");
  if (6u == stLines.uLen)
  {
    CHECK(NULL != strstr(stLines.ppcItems[0], "\"code\":-32700"),
          "TC-DAO-35 invalid JSON returns -32700");
    CHECK(NULL != strstr(stLines.ppcItems[1], "\"code\":-32700"),
          "TC-DAO-35 overlong line returns -32700");
    CHECK(NULL != strstr(stLines.ppcItems[2], "\"code\":-32601"),
          "TC-DAO-35 unknown method returns -32601");
    CHECK(NULL != strstr(stLines.ppcItems[3], "\"code\":-32602"),
          "TC-DAO-35 missing required tool arg returns -32602");
    CHECK(('[' == stLines.ppcItems[4][0]) && (NULL != strstr(stLines.ppcItems[4], "\"id\":20")) &&
              (NULL != strstr(stLines.ppcItems[4], "\"id\":21")),
          "TC-DAO-35 batch array returns 2 responses omitting notification");
    CHECK((NULL != strstr(stLines.ppcItems[5], "\"id\":30")) &&
              (NULL != strstr(stLines.ppcItems[5], "\"result\":{}")),
          "TC-DAO-35 process survives all malformed packets and answers final ping");
  }

  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);
  dao_sb_free(&stScript);
  return;
}

/* DAO-021: 单 MCP 实例动态切流（target_flow / flow 别名 / ti 独立账本，start_task 保留 flow=逐层） */
static void dao__test_v021_dynamic_flow_switch(dm_in const char *pcBin, dm_in const char *pcRoot)
{
  dao_sb_st stPath;
  dao_spawn_res_st stRes;
  dao_sv_st stLines;
  const char *pcScript =
      "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"dao_start_task\",\"arguments\":{\"target_flow\":\"flow-b\","
      "\"episode\":\"ep-b1\",\"subtask\":\"s1\",\"goal\":\"动态切流开单测试\","
      "\"kind\":\"固定\",\"flow\":\"逐层\"}}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"dao_status\",\"arguments\":{\"flow\":\"flow-b\"}}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"dao_status\",\"arguments\":{\"target_flow\":\"mcp-flow\"}}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"dao_lock_status\",\"arguments\":{\"target_flow\":\"ti\"}}}\n";

  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/yong/flow-b/config.toml", pcRoot);
  dao__write_str(stPath.pcData, "[storage]\ngit_commit = false\n");
  dao_sb_clear(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/yong/flow-b/dao/public/dao-b.md", pcRoot);
  dao__write_str(stPath.pcData,
                 "---\nid: dao-b\nlayer: 道\nmode: 固定\ntitle: B道\nparent: []\n"
                 "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\n"
                 "lifecycle: 在用\nversion: 1\n---\n# B\n");
  dao_sb_free(&stPath);

  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "总监", "总监·dyn", pcScript, &stRes),
        "DAO-021 dynamic flow switch mcp run ok");
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  CHECK(4u == stLines.uLen, "DAO-021 dynamic flow switch returns 4 responses");
  if (4u == stLines.uLen)
  {
    CHECK(NULL != strstr(stLines.ppcItems[0], "\"isError\":false"),
          "DAO-021 start_task with target_flow=flow-b and flow=逐层 succeeds");
    CHECK((NULL != strstr(stLines.ppcItems[1], "\"isError\":false")) &&
              (NULL != strstr(stLines.ppcItems[1], "ep-b1")),
          "DAO-021 status flow=flow-b sees flow-b task ep-b1");
    CHECK((NULL != strstr(stLines.ppcItems[2], "\"isError\":false")) &&
              (NULL == strstr(stLines.ppcItems[2], "ep-b1")),
          "DAO-021 status target_flow=mcp-flow does NOT leak flow-b task");
    CHECK((NULL != strstr(stLines.ppcItems[3], "\"isError\":false")) &&
              (NULL != strstr(stLines.ppcItems[3], "locked")),
          "DAO-021 dao_lock_status target_flow=ti succeeds");
  }
  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);
  return;
}

static size_t dao__count_array_type_fields(dm_in const dao_json_st *pstNode)
{
  size_t uBad = 0u;
  size_t uIdx = 0u;

  if (NULL == pstNode)
  {
    return 0u;
  }
  if (DAO_JSON_OBJ == pstNode->eType)
  {
    for (uIdx = 0u; uIdx < pstNode->u.stObj.uLen; uIdx++)
    {
      const char *pcK = pstNode->u.stObj.pstItems[uIdx].pcKey;
      const dao_json_st *pstV = pstNode->u.stObj.pstItems[uIdx].pstVal;
      if ((NULL != pcK) && (0 == strcmp(pcK, "type")) && (NULL != pstV) &&
          (DAO_JSON_ARR == pstV->eType))
      {
        uBad++;
      }
      uBad += dao__count_array_type_fields(pstV);
    }
  }
  else if (DAO_JSON_ARR == pstNode->eType)
  {
    for (uIdx = 0u; uIdx < pstNode->u.stArr.uLen; uIdx++)
    {
      uBad += dao__count_array_type_fields(pstNode->u.stArr.ppstItems[uIdx]);
    }
  }
  return uBad;
}

/* DAO-047: 全工具 Schema 严格 JSON Schema 校验（0 多类型数组 type，精确 anyOf/string items） */
static void dao__test_dao047_strict_json_schema(dm_in const char *pcBin, dm_in const char *pcRoot)
{
  const char *pcScript = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n";
  dao_spawn_res_st stRes;
  dao_sv_st stLines;
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;

  /* 1. --core-tools-only 18 核心工具遍历 */
  {
    dao__mcp_run_req_st stReq;
    stReq.pcBin = pcBin;
    stReq.pcRoot = pcRoot;
    stReq.pcRole = "总监";
    stReq.pcName = "总监·sch";
    stReq.bCoreOnly = DM_TRUE;
    CHECK(DM_OK == dao__run_mcp_ex(&stReq, pcScript, &stRes),
          "DAO-047 core tools/list spawn ok");
  }
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  CHECK(1u == stLines.uLen, "DAO-047 core tools/list returns 1 line");
  if (1u == stLines.uLen)
  {
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr))
    {
      const dao_json_st *pstTools =
          dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
      /* DAO-050 / DAO-088: 补齐 dao_report_gap/dao_resolve_gap 后 Director 精简核心集为 24 个（<= 25 上限） */
      CHECK((NULL != pstTools) && (DAO_JSON_ARR == pstTools->eType) &&
                (24u == pstTools->u.stArr.uLen) && (pstTools->u.stArr.uLen <= 25u),
            "DAO-050/088 core MCP tool count is 24 (<= 25 after adding report_gap/resolve_gap)");
      CHECK(NULL != dao__find_tool(pstTools, "dao_report_gap"),
            "DAO-088 core MCP tools include dao_report_gap");
      CHECK(NULL != dao__find_tool(pstTools, "dao_resolve_gap"),
            "DAO-088 core MCP tools include dao_resolve_gap");
      CHECK(0u == dao__count_array_type_fields(pstTools),
            "DAO-047 core MCP schemas have ZERO array-valued 'type' fields");
      dao_json_free(pstJ);
    }
  }
  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);

  /* 2. 全量工具遍历 + preconditions / outputs / cards 精确结构校验 */
  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "总监", "总监·all", pcScript, &stRes),
        "DAO-047 all-tools tools/list spawn ok");
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  CHECK(1u == stLines.uLen, "DAO-047 all-tools tools/list returns 1 line");
  if (1u == stLines.uLen)
  {
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr))
    {
      const dao_json_st *pstTools =
          dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
      const dao_json_st *pstSel = dao__find_tool(pstTools, "dao_select");
      const dao_json_st *pstFin = dao__find_tool(pstTools, "dao_finish");
      const dao_json_st *pstView = dao__find_tool(pstTools, "dao_view");

      CHECK((NULL != pstTools) && (0u == dao__count_array_type_fields(pstTools)),
            "DAO-047 all-tools MCP schemas have ZERO array-valued 'type' fields");
      if (NULL != pstSel)
      {
        const dao_json_st *pstProps =
            dao_json_obj_get(dao_json_obj_get(pstSel, "inputSchema"), "properties");
        const dao_json_st *pstPreItems =
            dao_json_obj_get(dao_json_obj_get(pstProps, "preconditions"), "items");
        const dao_json_st *pstPreAny = dao_json_obj_get(pstPreItems, "anyOf");
        const dao_json_st *pstCardsItems =
            dao_json_obj_get(dao_json_obj_get(pstProps, "cards"), "items");
        const dao_json_st *pstCardsType = dao_json_obj_get(pstCardsItems, "type");
        CHECK((NULL != pstPreAny) && (DAO_JSON_ARR == pstPreAny->eType) &&
                  (2u == pstPreAny->u.stArr.uLen),
              "DAO-047 preconditions items uses anyOf with 2 branches (integer, string)");
        CHECK((NULL != pstCardsType) && (DAO_JSON_STR == pstCardsType->eType) &&
                  (0 == strcmp(pstCardsType->u.pcStr, "string")),
              "DAO-047 cards items uses plain {type: string}");
      }
      if (NULL != pstFin)
      {
        const dao_json_st *pstProps =
            dao_json_obj_get(dao_json_obj_get(pstFin, "inputSchema"), "properties");
        const dao_json_st *pstOutItems =
            dao_json_obj_get(dao_json_obj_get(pstProps, "outputs"), "items");
        const dao_json_st *pstOutAny = dao_json_obj_get(pstOutItems, "anyOf");
        const dao_json_st *pstObjBranch =
            ((NULL != pstOutAny) && (DAO_JSON_ARR == pstOutAny->eType) &&
             (2u == pstOutAny->u.stArr.uLen))
                ? pstOutAny->u.stArr.ppstItems[1]
                : NULL;
        const dao_json_st *pstObjReq = dao_json_obj_get(pstObjBranch, "required");
        CHECK((NULL != pstOutAny) && (DAO_JSON_ARR == pstOutAny->eType) &&
                  (2u == pstOutAny->u.stArr.uLen) && (NULL != pstObjReq) &&
                  (DAO_JSON_ARR == pstObjReq->eType) && (1u == pstObjReq->u.stArr.uLen),
              "DAO-047 outputs items uses anyOf [string, object(required:[path])]");
      }
      if (NULL != pstView)
      {
        const dao_json_st *pstProps =
            dao_json_obj_get(dao_json_obj_get(pstView, "inputSchema"), "properties");
        const dao_json_st *pstSecType =
            dao_json_obj_get(dao_json_obj_get(dao_json_obj_get(pstProps, "sections"), "items"),
                             "type");
        CHECK((NULL != pstSecType) && (DAO_JSON_STR == pstSecType->eType) &&
                  (0 == strcmp(pstSecType->u.pcStr, "string")),
              "DAO-047 sections items uses plain {type: string}");
      }
      dao_json_free(pstJ);
    }
  }
  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);
  return;
}

/* DAO-050 (A4/G1/A7): 引导语刷新 + 隐藏 dao_tools + 去冗余 flow 别名 + 核心集与新参契约校验 */
static void dao__test_dao050_mcp_contract_and_schema(dm_in const char *pcBin,
                                                     dm_in const char *pcRoot)
{
  const char *pcScript = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\","
                         "\"params\":{\"protocolVersion\":\"2025-06-18\"}}\n"
                         "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n";
  dao_spawn_res_st stRes;
  dao_sv_st stLines;
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;
  size_t uIdx = 0u;

  /* 1. 全量工具：验证 instructions、隐藏 dao_tools、非 dao_start_task 工具无重复 flow 别名 */
  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "总监", "总监·a4", pcScript, &stRes),
        "DAO-050 all-tools initialize + tools/list spawn ok");
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  CHECK(2u == stLines.uLen, "DAO-050 returns 2 lines");
  if (2u == stLines.uLen)
  {
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr))
    {
      const dao_json_st *pstInst =
          dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "instructions");
      const char *pcInst =
          ((NULL != pstInst) && (DAO_JSON_STR == pstInst->eType)) ? pstInst->u.pcStr : "";
      CHECK(NULL != strstr(pcInst, "dao_select_chain"),
            "DAO-050 instructions mentions dao_select_chain");
      CHECK(NULL != strstr(pcInst, "dao_finish"), "DAO-050 instructions mentions dao_finish");
      CHECK(NULL != strstr(pcInst, "--name"), "DAO-050 instructions mentions CLI --name");
      dao_json_free(pstJ);
    }
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[1], &pstJ, &stErr))
    {
      const dao_json_st *pstTools =
          dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
      const dao_json_st *pstStart = dao__find_tool(pstTools, "dao_start_task");
      const dao_json_st *pstView = dao__find_tool(pstTools, "dao_view");
      const dao_json_st *pstDraft = dao__find_tool(pstTools, "dao_draft");
      const dao_json_st *pstResGap = dao__find_tool(pstTools, "dao_resolve_gap");
      bool_t bNoDupFlow = DM_TRUE;
      bool_t bAllHaveTargetFlow = DM_TRUE;

      CHECK(NULL == dao__find_tool(pstTools, "dao_tools"),
            "DAO-050 MCP tools/list hides redundant CLI tool dao_tools");
      for (uIdx = 0u; (NULL != pstTools) && (uIdx < pstTools->u.stArr.uLen); uIdx++)
      {
        const dao_json_st *pstT = pstTools->u.stArr.ppstItems[uIdx];
        const dao_json_st *pstName = dao_json_obj_get(pstT, "name");
        const dao_json_st *pstProps =
            dao_json_obj_get(dao_json_obj_get(pstT, "inputSchema"), "properties");
        if (NULL == dao_json_obj_get(pstProps, "target_flow"))
        {
          bAllHaveTargetFlow = DM_FALSE;
        }
        if ((NULL != pstName) && (DAO_JSON_STR == pstName->eType) &&
            (0 != strcmp(pstName->u.pcStr, "dao_start_task")) &&
            (NULL != dao_json_obj_get(pstProps, "flow")))
        {
          bNoDupFlow = DM_FALSE;
        }
      }
      CHECK(DM_TRUE == bAllHaveTargetFlow, "DAO-050 every MCP tool schema has target_flow");
      CHECK(DM_TRUE == bNoDupFlow,
            "DAO-050 non-start_task MCP tool schemas have ZERO duplicate flow alias");
      if (NULL != pstStart)
      {
        const dao_json_st *pstProps =
            dao_json_obj_get(dao_json_obj_get(pstStart, "inputSchema"), "properties");
        CHECK(NULL != dao_json_obj_get(pstProps, "flow"),
              "DAO-050 dao_start_task keeps its own flow parameter");
      }
      if (NULL != pstView)
      {
        const dao_json_st *pstProps =
            dao_json_obj_get(dao_json_obj_get(pstView, "inputSchema"), "properties");
        const dao_json_st *pstFull = dao_json_obj_get(pstProps, "full");
        CHECK((NULL != pstFull) &&
                  (NULL != dao_json_obj_get(pstFull, "type")) &&
                  (0 == strcmp(dao_json_obj_get(pstFull, "type")->u.pcStr, "boolean")),
              "DAO-050 dao_view exposes boolean full parameter");
      }
      CHECK(NULL != pstResGap, "DAO-065 MCP tools/list exposes dao_resolve_gap for director");
      if (NULL != pstResGap)
      {
        const dao_json_st *pstIn = dao_json_obj_get(pstResGap, "inputSchema");
        const dao_json_st *pstProps = dao_json_obj_get(pstIn, "properties");
        const dao_json_st *pstResProp = dao_json_obj_get(pstProps, "resolution");
        const dao_json_st *pstEnum = dao_json_obj_get(pstResProp, "enum");
        const dao_json_st *pstU4bProp = dao_json_obj_get(pstProps, "u4b");
        const dao_json_st *pstU4bEnum =
            (NULL != pstU4bProp) ? dao_json_obj_get(pstU4bProp, "enum") : NULL;
        static const char *const s_apcWantU4b[] = {"PASS", "SKIP_CLOSED", "SKIP_USER"};
        bool_t bU4bEnumOk = DM_FALSE;
        CHECK((NULL != dao_json_obj_get(pstProps, "gap")) &&
                  (NULL != pstResProp) && (NULL != dao_json_obj_get(pstProps, "reason")) &&
                  (NULL != dao_json_obj_get(pstProps, "commit")) &&
                  (NULL != dao_json_obj_get(pstProps, "issue")) &&
                  (NULL != pstU4bProp) && (NULL != dao_json_obj_get(pstProps, "u4b_note")) &&
                  (NULL != dao_json_obj_get(pstProps, "target_flow")),
              "DAO-065/067 MCP dao_resolve_gap exposes gap/resolution/reason/commit/issue/u4b/u4b_note/target_flow");
        CHECK((NULL != pstEnum) && (DAO_JSON_ARR == pstEnum->eType) &&
                  (4u == pstEnum->u.stArr.uLen),
              "DAO-065 MCP dao_resolve_gap resolution enum has 4 values");
        if ((NULL != pstU4bEnum) && (DAO_JSON_ARR == pstU4bEnum->eType) &&
            (3u == pstU4bEnum->u.stArr.uLen))
        {
          size_t uUi = 0u;
          bU4bEnumOk = DM_TRUE;
          for (uUi = 0u; uUi < 3u; uUi++)
          {
            const dao_json_st *pstItem = pstU4bEnum->u.stArr.ppstItems[uUi];
            if ((NULL == pstItem) || (DAO_JSON_STR != pstItem->eType) ||
                (0 != strcmp(pstItem->u.pcStr, s_apcWantU4b[uUi])))
            {
              bU4bEnumOk = DM_FALSE;
              break;
            }
          }
        }
        CHECK(DM_TRUE == bU4bEnumOk,
              "DAO-067 MCP dao_resolve_gap u4b enum exposes PASS/SKIP_CLOSED/SKIP_USER");
      }
      if (NULL != pstDraft)
      {
        const dao_json_st *pstProps =
            dao_json_obj_get(dao_json_obj_get(pstDraft, "inputSchema"), "properties");
        CHECK(NULL != dao_json_obj_get(pstProps, "evidence_moment"),
              "DAO-050 dao_draft exposes evidence_moment parameter");
        CHECK(NULL != dao_json_obj_get(pstProps, "attribution_clarity"),
              "DAO-050 dao_draft exposes attribution_clarity parameter");
      }
      /* TC-058-07: dao_finish schema tier.enum exposes 5 values (L1/L2/L3/L3-script/L3-live) */
      {
        const dao_json_st *pstFinish = dao__find_tool(pstTools, "dao_finish");
        const dao_json_st *pstProps =
            (NULL != pstFinish)
                ? dao_json_obj_get(dao_json_obj_get(pstFinish, "inputSchema"), "properties")
                : NULL;
        const dao_json_st *pstTier = (NULL != pstProps) ? dao_json_obj_get(pstProps, "tier") : NULL;
        const dao_json_st *pstEnum = (NULL != pstTier) ? dao_json_obj_get(pstTier, "enum") : NULL;
        static const char *const s_apcWantTier[] = {"L1", "L2", "L3", "L3-script", "L3-live"};
        bool_t bTierEnumOk = DM_FALSE;
        if ((NULL != pstEnum) && (DAO_JSON_ARR == pstEnum->eType) &&
            (5u == pstEnum->u.stArr.uLen))
        {
          size_t uTi = 0u;
          bTierEnumOk = DM_TRUE;
          for (uTi = 0u; uTi < 5u; uTi++)
          {
            const dao_json_st *pstItem = pstEnum->u.stArr.ppstItems[uTi];
            if ((NULL == pstItem) || (DAO_JSON_STR != pstItem->eType) ||
                (0 != strcmp(pstItem->u.pcStr, s_apcWantTier[uTi])))
            {
              bTierEnumOk = DM_FALSE;
              break;
            }
          }
        }
        CHECK(DM_TRUE == bTierEnumOk,
              "TC-058-07 dao_finish schema tier.enum has 5 items: L1/L2/L3/L3-script/L3-live");
      }
      dao_json_free(pstJ);
    }
  }
  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);

  /* 2. Director 精简核心集含 0.2.1 核心工具且 <= 25 */
  {
    dao__mcp_run_req_st stReq = {pcBin, pcRoot, "总监", "总监·core", DM_TRUE};
    CHECK(DM_OK == dao__run_mcp_ex(&stReq,
                                   "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n",
                                   &stRes),
          "DAO-050 director --core-tools-only spawn ok");
    dao__split_lines(stRes.stStdout.pcData, &stLines);
    if ((1u == stLines.uLen) && (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr)))
    {
      const dao_json_st *pstTools =
          dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
      CHECK((NULL != pstTools) && (pstTools->u.stArr.uLen <= 25u),
            "DAO-050 director core tools <= 25");
      CHECK(NULL != dao__find_tool(pstTools, "dao_select_chain"),
            "DAO-050 director core includes dao_select_chain");
      CHECK(NULL != dao__find_tool(pstTools, "dao_queue"),
            "DAO-050 director core includes dao_queue");
      CHECK(NULL != dao__find_tool(pstTools, "dao_trace"),
            "DAO-050 director core includes dao_trace");
      CHECK(NULL != dao__find_tool(pstTools, "dao_model_stats"),
            "DAO-050 director core includes dao_model_stats");
      CHECK(NULL != dao__find_tool(pstTools, "dao_lock_status"),
            "DAO-050 director core includes dao_lock_status");
      CHECK(NULL == dao__find_tool(pstTools, "dao_backfill"),
            "DAO-050 director core removes legacy dao_backfill");
      CHECK(NULL == dao__find_tool(pstTools, "dao_tools"),
            "DAO-050 director core hides dao_tools");
      dao_json_free(pstJ);
    }
    dao_sv_free(&stLines);
    dao_spawn_res_free(&stRes);
  }
  return;
}

static const char *dao__mcp_jstr(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const dao_json_st *pstV = (NULL != pstObj) ? dao_json_obj_get(pstObj, pcKey) : NULL;
  return ((NULL != pstV) && (DAO_JSON_STR == pstV->eType)) ? pstV->u.pcStr : NULL;
}

static void dao__test_dao088_mcp_schema_and_gap_e2e(dm_in const char *pcBin,
                                                    dm_in const char *pcRoot)
{
  dao_spawn_res_st stRes;
  dao_sv_st stLines;
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;

  /* 1. tools/list: verify E2 schema fixes across review/finish/backfill/draft/start_task */
  CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "总监", "总监·088",
                              "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n", &stRes),
        "DAO-088 tools/list spawn ok");
  dao__split_lines(stRes.stStdout.pcData, &stLines);
  CHECK(1u == stLines.uLen, "DAO-088 tools/list returns 1 line");
  if (1u == stLines.uLen)
  {
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstJ, &stErr))
    {
      const dao_json_st *pstTools =
          dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
      const dao_json_st *pstRev = dao__find_tool(pstTools, "dao_review");
      const dao_json_st *pstFin = dao__find_tool(pstTools, "dao_finish");
      const dao_json_st *pstBf = dao__find_tool(pstTools, "dao_backfill");
      const dao_json_st *pstDr = dao__find_tool(pstTools, "dao_draft");
      const dao_json_st *pstSt = dao__find_tool(pstTools, "dao_start_task");
      const dao_json_st *pstProps = NULL;
      const dao_json_st *pstP = NULL;
      const dao_json_st *pstIt = NULL;

      /* dao_review.problems.items.type == "object" */
      pstProps = (NULL != pstRev) ? dao_json_obj_get(dao_json_obj_get(pstRev, "inputSchema"),
                                                     "properties")
                                  : NULL;
      pstP = (NULL != pstProps) ? dao_json_obj_get(pstProps, "problems") : NULL;
      pstIt = (NULL != pstP) ? dao_json_obj_get(pstP, "items") : NULL;
      CHECK((NULL != pstIt) && (NULL != dao__mcp_jstr(pstIt, "type")) &&
                (0 == strcmp(dao__mcp_jstr(pstIt, "type"), "object")),
            "DAO-088 dao_review.problems.items.type == object");

      /* dao_finish.problems.items.type == "object", usage.type == "object", no top-level tokens */
      pstProps = (NULL != pstFin) ? dao_json_obj_get(dao_json_obj_get(pstFin, "inputSchema"),
                                                     "properties")
                                  : NULL;
      pstP = (NULL != pstProps) ? dao_json_obj_get(pstProps, "problems") : NULL;
      pstIt = (NULL != pstP) ? dao_json_obj_get(pstP, "items") : NULL;
      CHECK((NULL != pstIt) && (NULL != dao__mcp_jstr(pstIt, "type")) &&
                (0 == strcmp(dao__mcp_jstr(pstIt, "type"), "object")),
            "DAO-088 dao_finish.problems.items.type == object");
      pstP = (NULL != pstProps) ? dao_json_obj_get(pstProps, "usage") : NULL;
      CHECK((NULL != pstP) && (NULL != dao__mcp_jstr(pstP, "type")) &&
                (0 == strcmp(dao__mcp_jstr(pstP, "type"), "object")),
            "DAO-088 dao_finish.usage.type == object");
      CHECK((NULL != pstProps) && (NULL == dao_json_obj_get(pstProps, "tokens")) &&
                (NULL == dao_json_obj_get(pstProps, "cost_usd")) &&
                (NULL == dao_json_obj_get(pstProps, "seconds")) &&
                (NULL == dao_json_obj_get(pstProps, "turns")),
            "DAO-088 dao_finish has NO top-level tokens/cost_usd/seconds/turns");

      /* dao_backfill: problems(object[]), usage(object), coverage/tier/doubles/waive_approval */
      pstProps = (NULL != pstBf) ? dao_json_obj_get(dao_json_obj_get(pstBf, "inputSchema"),
                                                    "properties")
                                 : NULL;
      pstP = (NULL != pstProps) ? dao_json_obj_get(pstProps, "problems") : NULL;
      pstIt = (NULL != pstP) ? dao_json_obj_get(pstP, "items") : NULL;
      CHECK((NULL != pstIt) && (NULL != dao__mcp_jstr(pstIt, "type")) &&
                (0 == strcmp(dao__mcp_jstr(pstIt, "type"), "object")),
            "DAO-088 dao_backfill.problems.items.type == object");
      CHECK((NULL != pstProps) && (NULL != dao_json_obj_get(pstProps, "usage")) &&
                (NULL != dao_json_obj_get(pstProps, "coverage")) &&
                (NULL != dao_json_obj_get(pstProps, "tier")) &&
                (NULL != dao_json_obj_get(pstProps, "doubles")) &&
                (NULL != dao_json_obj_get(pstProps, "waive_approval")),
            "DAO-088 dao_backfill exposes usage/coverage/tier/doubles/waive_approval");

      /* dao_draft: problems.items.type == "string" + all real engine params, no phantom params */
      pstProps = (NULL != pstDr) ? dao_json_obj_get(dao_json_obj_get(pstDr, "inputSchema"),
                                                    "properties")
                                 : NULL;
      pstP = (NULL != pstProps) ? dao_json_obj_get(pstProps, "problems") : NULL;
      pstIt = (NULL != pstP) ? dao_json_obj_get(pstP, "items") : NULL;
      CHECK((NULL != pstIt) && (NULL != dao__mcp_jstr(pstIt, "type")) &&
                (0 == strcmp(dao__mcp_jstr(pstIt, "type"), "string")),
            "DAO-088 dao_draft.problems.items.type stays string");
      CHECK((NULL != pstProps) && (NULL != dao_json_obj_get(pstProps, "root_cause")) &&
                (NULL != dao_json_obj_get(pstProps, "observe")) &&
                (NULL != dao_json_obj_get(pstProps, "positive")) &&
                (NULL != dao_json_obj_get(pstProps, "negative")) &&
                (NULL != dao_json_obj_get(pstProps, "guardrail")) &&
                (NULL != dao_json_obj_get(pstProps, "episode")) &&
                (NULL != dao_json_obj_get(pstProps, "gap")) &&
                (NULL != dao_json_obj_get(pstProps, "level")) &&
                (NULL != dao_json_obj_get(pstProps, "layer")) &&
                (NULL != dao_json_obj_get(pstProps, "from_user_words")) &&
                (NULL != dao_json_obj_get(pstProps, "restatement")),
            "DAO-088 dao_draft exposes all real engine params");
      CHECK((NULL != pstProps) && (NULL == dao_json_obj_get(pstProps, "why")) &&
                (NULL == dao_json_obj_get(pstProps, "trigger")) &&
                (NULL == dao_json_obj_get(pstProps, "boundary")) &&
                (NULL == dao_json_obj_get(pstProps, "preconditions")),
            "DAO-088 dao_draft does not expose unread phantom params");

      /* dao_start_task: lane enum + target_flow desc mentions theme-flow/ops-flow */
      pstProps = (NULL != pstSt) ? dao_json_obj_get(dao_json_obj_get(pstSt, "inputSchema"),
                                                    "properties")
                                 : NULL;
      pstP = (NULL != pstProps) ? dao_json_obj_get(pstProps, "lane") : NULL;
      pstIt = (NULL != pstP) ? dao_json_obj_get(pstP, "enum") : NULL;
      CHECK((NULL != pstIt) && (DAO_JSON_ARR == pstIt->eType) && (2u == pstIt->u.stArr.uLen) &&
                (0 == strcmp(pstIt->u.stArr.ppstItems[0]->u.pcStr, "standard")) &&
                (0 == strcmp(pstIt->u.stArr.ppstItems[1]->u.pcStr, "light")),
            "DAO-088 dao_start_task.lane enum is [standard, light]");
      pstP = (NULL != pstProps) ? dao_json_obj_get(pstProps, "target_flow") : NULL;
      CHECK((NULL != pstP) && (NULL != dao__mcp_jstr(pstP, "description")) &&
                (NULL != strstr(dao__mcp_jstr(pstP, "description"), "theme-flow")) &&
                (NULL != strstr(dao__mcp_jstr(pstP, "description"), "ops-flow")),
            "DAO-088 target_flow description includes theme-flow and ops-flow");

      dao_json_free(pstJ);
    }
  }
  dao_sv_free(&stLines);
  dao_spawn_res_free(&stRes);

  /* 2. Real stdio JSON-RPC E2E: dao_report_gap + dao_queue preview */
  {
    static const char s_acE2e[] =
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":"
        "{\"name\":\"dao_report_gap\",\"arguments\":{\"kind\":\"能力缺口\","
        "\"card\":\"dao-tool\",\"step\":\"校验步骤\",\"goal\":\"MCP目标\",\"note\":\"MCP备注\"}}}\n"
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":"
        "{\"name\":\"dao_queue\",\"arguments\":{}}}\n";
    CHECK(DM_OK == dao__run_mcp(pcBin, pcRoot, "总监", "总监·088", s_acE2e, &stRes),
          "DAO-088 stdio E2E report_gap + queue spawn ok");
    dao__split_lines(stRes.stStdout.pcData, &stLines);
    CHECK(2u == stLines.uLen, "DAO-088 stdio E2E returns 2 JSON-RPC lines");
    if (2u == stLines.uLen)
    {
      CHECK((NULL != strstr(stLines.ppcItems[0], "MCP目标")) &&
                (NULL != strstr(stLines.ppcItems[0], "dao-tool")),
            "DAO-088 stdio E2E dao_report_gap echoes goal and card");
      CHECK(NULL != strstr(stLines.ppcItems[1], "[能力缺口|dao-tool] MCP目标"),
            "DAO-088 stdio E2E dao_queue preview.gaps formats [能力缺口|dao-tool] MCP目标");
    }
    dao_sv_free(&stLines);
    dao_spawn_res_free(&stRes);
  }
  return;
}

static void dao__check_slub_zero_leak(void)
{
  int iCount = dm_mem_tag_count();
  int iIdx = 0;
  uint64 u64LiveBlocks = 0u;
  uint64 u64LiveBytes = 0u;
  uint64 u64BadFree = dm_mem_bad_free_count();

  for (iIdx = 0; iIdx < iCount; iIdx++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat(iIdx, &stStat);
    u64LiveBlocks += stStat.u64LiveBlocks;
    u64LiveBytes += stStat.u64LiveBytes;
  }
  CHECK(0u == u64BadFree, "DM SLUB bad_free_count == 0");
  CHECK((0u == u64LiveBlocks) && (0u == u64LiveBytes), "DM SLUB all-tag zero leak");
  return;
}

int main(void)
{
  char acBin[1024];
  char acTmp[512];
  size_t uTmpSz = sizeof(acTmp);
  dao_sb_st stRoot;

  dao_mem_init();
  /* 隔离宿主机多宿主探针环境变量，避免 MCP 子进程误采宿主机实时会话 */
  (void)dm_os_unsetenv("DAO_TRANSCRIPT_PATH");
  (void)dm_os_unsetenv("DAO_CONVERSATION_ID");
  (void)dm_os_unsetenv("ANTIGRAVITY_CONVERSATION_ID");
  (void)dm_os_unsetenv("ANTIGRAVITY_APP_DATA_DIR");
  (void)dm_os_unsetenv("AGY_CONVERSATION_ID");
  (void)dm_os_unsetenv("CODEX_HOME");
  (void)dm_os_unsetenv("CODEX_SESSION_ID");
  (void)dm_os_unsetenv("CODEX_THREAD_ID");
  (void)dm_os_unsetenv("AI_AGENT");
  (void)dm_os_unsetenv("OPENCODE");
  (void)dm_os_unsetenv("OPENCODE_SESSION_ID");
  (void)dm_os_unsetenv("OPENCODE_DB");
  (void)dm_os_unsetenv("DAO_OPENCODE_PROBE_SCRIPT");
  (void)dm_os_unsetenv("DAO_HOST");
  (void)dm_os_unsetenv("DAO_ORCHESTRATOR");
  {
    dao_kvlist_st stBf;
    dao_sb_st stEnvKey;
    size_t uBi = 0u;
    dao_kv_init(&stBf);
    dao_sb_init(&stEnvKey);
    if (DAO_ERR_OK == dao_plat_collect_env_prefix("BOTFLOW_", &stBf))
    {
      for (uBi = 0u; uBi < stBf.uLen; uBi++)
      {
        if (NULL != stBf.pstItems[uBi].pcKey)
        {
          dao_sb_clear(&stEnvKey);
          (void)dao_sb_appendf(&stEnvKey, "BOTFLOW_%s", stBf.pstItems[uBi].pcKey);
          (void)dm_os_unsetenv(stEnvKey.pcData);
        }
      }
    }
    dao_sb_free(&stEnvKey);
    dao_kv_free(&stBf);
  }
  if (DM_OK != dao_plat_getenv("DAO_TEST_BIN_PATH", acBin, sizeof(acBin)))
  {
#ifdef _WIN32
    (void)snprintf(acBin, sizeof(acBin), "./dao.exe");
#else
    (void)snprintf(acBin, sizeof(acBin), "./dao");
#endif
  }
  if (0 != dm_os_tmpdir(acTmp, &uTmpSz))
  {
    (void)snprintf(acTmp, sizeof(acTmp), ".");
  }
  dao_path_norm_slashes(acTmp);
  dao_sb_init(&stRoot);
  (void)dao_sb_appendf(&stRoot, "%s/dao_mcp_test_%lld", acTmp, (long long)dao_plat_now_ms());
  dao__setup_repo(stRoot.pcData);

  dao__test_tc33_roles_and_init(acBin, stRoot.pcData);
  dao__test_tc34_zero_stdout_pollution(acBin, stRoot.pcData);
  dao__test_tc35_errors_and_batch(acBin, stRoot.pcData);
  dao__test_v021_dynamic_flow_switch(acBin, stRoot.pcData);
  dao__test_dao047_strict_json_schema(acBin, stRoot.pcData);
  dao__test_dao050_mcp_contract_and_schema(acBin, stRoot.pcData);
  dao__test_dao088_mcp_schema_and_gap_e2e(acBin, stRoot.pcData);

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  dao__check_slub_zero_leak();
  (void)printf("test_dao_mcp: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
