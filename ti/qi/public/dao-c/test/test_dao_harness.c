/**
 ******************************************************************************
 * @file    test_dao_harness.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-078 多 Harness 通用适配底座正反成对单元测试：
 *          TC-078-01 [harness.*] 解析/合并/0 死配置消费闭环；
 *          TC-078-02 4 级实证 orchestrator + runtime 双层探测、防串台与 4 出口；
 *          TC-078-03 harness/ 目录、-ti- 命名、shi_pack、免 Mermaid、<=2 跳与 dao_write；
 *          TC-078-04 门禁 M1（含 optional 正反）与 M2（体层非 harness 卡中立）+ SLUB 0 泄漏。
 ******************************************************************************
 */

#include "dao_internal.h"
#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>
#include <string.h>

static int g_iPass = 0;
static int g_iFail = 0;

#define H_CHECK(cond, msg)                                                                         \
  do                                                                                               \
  {                                                                                                \
    if (cond)                                                                                      \
    {                                                                                              \
      g_iPass++;                                                                                   \
    }                                                                                              \
    else                                                                                           \
    {                                                                                              \
      g_iFail++;                                                                                   \
      fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));                            \
    }                                                                                              \
  } while (0)

static void h__unset_all_probe_env(void)
{
  dao_kvlist_st stBf;
  dao_sb_st stEnvKey;
  size_t uBi = 0u;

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
  (void)dm_os_unsetenv("DSH_SESSION_ID");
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
  return;
}

static void h__make_tmp_dir(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
{
  char acTmp[512];
  size_t uSz = sizeof(acTmp);
  uint32 u32Rand = 0u;
  dm_pid_t iPid = dm_os_getpid();

  dao_sb_clear(pstOut);
  if (0 != dm_os_tmpdir(acTmp, &uSz))
  {
    (void)snprintf(acTmp, sizeof(acTmp), "/tmp");
  }
  (void)dm_random(NULL, NULL, &u32Rand, sizeof(u32Rand), 0u, NULL);
  (void)dao_sb_appendf(pstOut, "%s/dao_har_%s_%d_%u", acTmp, pcTag, (int)iPid, (unsigned)u32Rand);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static void h__write_file(dm_in const char *pcBase, dm_in const char *pcRel,
                          dm_in const char *pcContent)
{
  dao_sb_st stFull;
  dao_sb_st stDir;
  const char *pcSl = NULL;

  dao_sb_init(&stFull);
  dao_sb_init(&stDir);
  (void)dao_plat_path_join(&stFull, pcBase, pcRel);
  pcSl = dao_path_last_sep(stFull.pcData);
  if (NULL != pcSl)
  {
    (void)dao_sb_append_n(&stDir, stFull.pcData, (size_t)(pcSl - stFull.pcData));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
  }
  (void)dm_fs_write_atomic(stFull.pcData, pcContent, strlen(pcContent), 0644);
  dao_sb_free(&stDir);
  dao_sb_free(&stFull);
  return;
}

static void h__write_card(dm_in const char *pcBase, dm_in const char *pcRel, dm_in const char *pcId,
                          dm_in const char *pcLayer, dm_in const char *pcParent,
                          dm_in const char *pcExtraBody)
{
  dao_sb_st stBuf;

  dao_sb_init(&stBuf);
  (void)dao_sb_appendf(
      &stBuf,
      "---\n"
      "id: %s\n"
      "layer: %s\n"
      "title: \xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1 %s\n"
      "parent: [%s]\n"
      "uses: []\n"
      "use_when: \xe6\xb5\x8b\xe8\xaf\x95\xe5\x9c\xba\xe6\x99\xaf\xe4\xb8\x8b\n"
      "not_when: \xe9\x9d\x9e\xe6\xb5\x8b\xe8\xaf\x95\xe5\x9c\xba\xe6\x99\xaf\n"
      "problem_types: [\"\xe6\xb5\x8b\xe8\xaf\x95\xe9\x97\xae\xe9\xa2\x98\"]\n"
      "preconditions:\n"
      "  - \xe5\x89\x8d\xe6\x8f\x90\xe4\xb8\x80\xe6\xb8\x85\xe6\x99\xb0\n"
      "  - \xe5\x89\x8d\xe6\x8f\x90\xe4\xba\x8c\xe6\xb8\x85\xe6\x99\xb0\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n"
      "---\n"
      "# %s \xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1\n\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\n\n"
      "1. \xe5\x8e\x9f\xe5\x88\x99\xe4\xb8\x80\xe3\x80\x82\n\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n"
      "1. \xe6\xad\xa5\xe9\xaa\xa4\xe4\xb8\x80\n"
      "2. \xe6\xad\xa5\xe9\xaa\xa4\xe4\xba\x8c\n"
      "3. \xe6\xad\xa5\xe9\xaa\xa4\xe4\xb8\x89\n\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\n\n"
      "\xe9\x9c\x80\xe8\xa6\x81\xe4\xba\xba\xe5\xb7\xa5\xe7\xa1\xae\xe8\xae\xa4\xe3\x80\x82\n\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\n\n"
      "%s\n\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\n\n"
      "\xe6\x89\xa7\xe8\xa1\x8c\xe9\x80\x9a\xe8\xbf\x87\xe3\x80\x82\n\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\n\n"
      "\xe6\xb5\x8b\xe8\xaf\x95\xe7\x90\x86\xe7\x94\xb1\xe3\x80\x82\n\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5"
      "\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\n\n"
      "- \xe5\xbc\x82\xe5\xb8\xb8\xe7\x8e\xb0\xe8\xb1\xa1\xe3\x80\x82\n\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\n\n"
      "v1 \xe5\x8d\x95\xe6\xb5\x8b\xe7\x94\xa8\xe4\xbe\x8b\xe3\x80\x82\n",
      pcId, pcLayer, pcId, (NULL != pcParent) ? pcParent : "", pcId,
      (NULL != pcExtraBody) ? pcExtraBody : "\xe6\xa0\x87\xe5\x87\x86\xe5\x81\x9a\xe6\xb3\x95\xe3\x80\x82");
  h__write_file(pcBase, pcRel, stBuf.pcData);
  dao_sb_free(&stBuf);
  return;
}

static void h__setup_minimal_ti_repo(dm_in const char *pcRoot, dm_in const char *pcCfgToml)
{
  h__write_file(pcRoot, "ti/config.toml", pcCfgToml);
  h__write_card(pcRoot, "ti/dao/public/dao-ti-01.md", "dao-ti-01", "\xe9\x81\x93", "", NULL);
  h__write_card(pcRoot, "ti/shi/public/shi-ti-lead.md", "shi-ti-lead", "\xe5\x8a\xbf", "",
                NULL);
  h__write_card(pcRoot, "ti/shi/public/harness/shi-ti-harness-default.md", "shi-ti-harness-default",
                "\xe5\x8a\xbf", "shi-ti-lead", NULL);
  h__write_card(pcRoot, "ti/shi/public/harness/shi-ti-harness-botflow.md", "shi-ti-harness-botflow",
                "\xe5\x8a\xbf", "shi-ti-harness-default",
                "\xe6\x94\xaf\xe6\x8c\x81 botflow_task_create \xe4\xb8\x8e botflow_chat_handoff_trigger\xe3\x80\x82");
  return;
}

static bool_t h__report_has_msg(dm_in const dao_check_report_st *pstRep, dm_in dao_level_et eLvl,
                                dm_in const char *pcNeedle)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstRep->uLen; uI++)
  {
    if ((pstRep->pstItems[uI].eLevel == eLvl) && (NULL != pstRep->pstItems[uI].pcMessage) &&
        (NULL != strstr(pstRep->pstItems[uI].pcMessage, pcNeedle)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

/* ==========================================================================
 * TC-078-01: [harness.*] 解析、合并与 0 死配置消费闭环
 * ========================================================================== */
static void h__tc01_config_and_active_harness(void)
{
  static const char s_acToml[] =
      "[harness.default]\n"
      "layer = \"runtime\"\n"
      "card = \"shi-ti-harness-default\"\n"
      "optional = false\n"
      "event_driven_wake = false\n"
      "supports_defer_handoff = false\n"
      "role_slice_memory = false\n\n"
      "[harness.botflow]\n"
      "layer = \"orchestrator\"\n"
      "card = \"shi-ti-harness-botflow\"\n"
      "optional = false\n"
      "event_driven_wake = true\n"
      "supports_defer_handoff = true\n"
      "role_slice_memory = true\n\n"
      "[harness.antigravity_cli]\n"
      "layer = \"runtime\"\n"
      "card = \"\"\n"
      "event_driven_wake = false\n"
      "supports_defer_handoff = false\n"
      "role_slice_memory = false\n\n"
      "[harness.codex]\n"
      "layer = \"runtime\"\n"
      "card = \"\"\n\n"
      "[harness.opencode]\n"
      "layer = \"runtime\"\n"
      "card = \"\"\n";
  dao_config_st stCfg;
  dao_error_st stErr;
  const dao_cfg_harness_st *pstBf = NULL;
  const dao_cfg_harness_st *pstDef = NULL;
  dao_json_st *pstWrap = NULL;
  dao_sb_st stJson;

  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_config_parse_text(s_acToml, &stCfg, &stErr),
          "TC-078-01: parse 5-entry [harness.*] TOML succeeds");
  H_CHECK(5u == stCfg.uHarnessLen, "TC-078-01: parsed exactly 5 harness entries");
  pstBf = dao_config_find_harness(&stCfg, "BotFlow");
  H_CHECK((NULL != pstBf) && (DAO_HARNESS_ORCHESTRATOR == pstBf->eLayer) &&
              (0 == strcmp(pstBf->pcCard, "shi-ti-harness-botflow")) &&
              (DM_FALSE == pstBf->bOptional) && (DM_TRUE == pstBf->bEventDrivenWake) &&
              (DM_TRUE == pstBf->bSupportsDeferHandoff) && (DM_TRUE == pstBf->bRoleSliceMemory),
          "TC-078-01: dao_config_find_harness(\"BotFlow\") case-insensitive hit with all 6 fields");
  pstDef = dao_config_find_harness(&stCfg, "default");
  H_CHECK((NULL != pstDef) && (DAO_HARNESS_RUNTIME == pstDef->eLayer) &&
              (0 == strcmp(pstDef->pcCard, "shi-ti-harness-default")),
          "TC-078-01: default harness parsed as runtime");
  H_CHECK(NULL == dao_config_find_harness(&stCfg, "nonexistent_harness"),
          "TC-078-01: unknown harness id safely returns NULL");

  pstWrap = dao_json_new_obj();
  dao_probe_build_active_harness(&stCfg, "botflow", "antigravity_cli", pstWrap);
  dao_sb_init(&stJson);
  H_CHECK(DAO_ERR_OK == dao_json_serialize(pstWrap, DM_FALSE, &stJson),
          "TC-078-01: serialize active_harness JSON");
  H_CHECK((NULL != strstr(stJson.pcData, "\"orchestrator\":\"botflow\"")) &&
              (NULL != strstr(stJson.pcData, "\"runtime\":\"antigravity_cli\"")) &&
              (NULL != strstr(stJson.pcData,
                              "\"cards\":[\"shi-ti-harness-default\",\"shi-ti-harness-botflow\"]")) &&
              (NULL != strstr(stJson.pcData, "\"event_driven_wake\":true")) &&
              (NULL != strstr(stJson.pcData, "\"supports_defer_handoff\":true")) &&
              (NULL != strstr(stJson.pcData, "\"role_slice_memory\":true")),
          "TC-078-01: active_harness overlays default->runtime->orchestrator cards & capabilities");
  dao_json_free(pstWrap);

  /* 未命中 ID 回落 default */
  pstWrap = dao_json_new_obj();
  dao_probe_build_active_harness(&stCfg, "none", "unknown_runtime", pstWrap);
  dao_sb_clear(&stJson);
  (void)dao_json_serialize(pstWrap, DM_FALSE, &stJson);
  H_CHECK((NULL != strstr(stJson.pcData, "\"cards\":[\"shi-ti-harness-default\"]")) &&
              (NULL != strstr(stJson.pcData, "\"event_driven_wake\":false")),
          "TC-078-01: unknown runtime + orchestrator=none falls back safely to default");
  dao_json_free(pstWrap);
  dao_sb_free(&stJson);
  dao_config_free(&stCfg);

  /* 反向：缺 [harness] 旧 TOML 正常返回 DAO_ERR_OK 且 uHarnessLen == 0 */
  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_config_parse_text("[cards]\nwarn_bytes = 8192\n", &stCfg, &stErr),
          "TC-078-01 neg: legacy TOML without [harness] parses cleanly");
  H_CHECK(0u == stCfg.uHarnessLen, "TC-078-01 neg: legacy TOML has uHarnessLen == 0");
  dao_config_free(&stCfg);
  return;
}

/* ==========================================================================
 * TC-078-02: 4 级实证 orchestrator + runtime 双层探测、防串台与 4 出口
 * ========================================================================== */
static void h__tc02_dual_layer_probe_and_exits(void)
{
  dao_sb_st stTmp;
  dao_sb_st stAppDirA;
  dao_sb_st stAppDirB;
  dao_sb_st stMcpSub;
  dao_sb_st stRepo;
  dao_sb_st stDocJson;
  char acOrch[32];
  char acRt[32];
  dao_probe_locate_req_st stReq;
  dao_probe_res_st stProbe;
  dao_cfg_ctx_health_st stHealth;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stPost;
  dao_call_req_st stCallReq;
  dao_sb_st stSer;
  dao_error_st stErr;
  bool_t bHealthy = DM_FALSE;

  static const char s_acCfg[] =
      "[context_health]\n"
      "pre_compact_warn_ratio = 0.70\n"
      "[context_health.host_windows]\n"
      "antigravity_cli = 1000000\n"
      "codex = 272000\n"
      "[harness.default]\n"
      "layer = \"runtime\"\n"
      "card = \"shi-ti-harness-default\"\n"
      "[harness.botflow]\n"
      "layer = \"orchestrator\"\n"
      "card = \"shi-ti-harness-botflow\"\n"
      "event_driven_wake = true\n"
      "supports_defer_handoff = true\n"
      "role_slice_memory = true\n";

  h__unset_all_probe_env();
  dao_sb_init(&stTmp);
  dao_sb_init(&stAppDirA);
  dao_sb_init(&stAppDirB);
  dao_sb_init(&stMcpSub);
  dao_sb_init(&stRepo);
  dao_sb_init(&stDocJson);
  dao_sb_init(&stSer);
  h__make_tmp_dir("tc02", &stTmp);

  /* 空环境 -> orchestrator="none", runtime="unknown", host="" */
  dao_probe_detect_orchestrator(NULL, acOrch, sizeof(acOrch));
  dao_probe_detect_runtime(NULL, NULL, NULL, DM_FALSE, acRt, sizeof(acRt));
  H_CHECK(0 == strcmp(acOrch, "none"), "TC-078-02 neg: clean env orchestrator == none");
  H_CHECK(0 == strcmp(acRt, "unknown"), "TC-078-02 neg: clean env runtime == unknown");

  memset(&stHealth, 0, sizeof(stHealth));
  stHealth.dPreCompactWarnRatio = 0.70;
  memset(&stReq, 0, sizeof(stReq));
  (void)dao_probe_run_ex(&stReq, &stHealth, NULL, &stProbe, NULL);
  H_CHECK((0 == strcmp(stProbe.acOrchestrator, "none")) &&
              (0 == strcmp(stProbe.acRuntime, "unknown")) && ('\0' == stProbe.acHost[0]),
          "TC-078-02 neg: probe_run_ex in clean env yields orchestrator=none runtime=unknown host=''");

  /* 优先级 4A：无 BOTFLOW_*，仅 ANTIGRAVITY_APP_DATA_DIR 含 botflow-desktop + ANTIGRAVITY_CONVERSATION_ID */
  (void)dao_sb_appendf(&stAppDirA, "%s/botflow-desktop/data/agy_profiles/minimal/antigravity-cli",
                       stTmp.pcData);
  (void)dm_fs_mkdir_p(stAppDirA.pcData, 0755);
  (void)dm_os_setenv("ANTIGRAVITY_APP_DATA_DIR", stAppDirA.pcData);
  (void)dm_os_setenv("ANTIGRAVITY_CONVERSATION_ID", "conv-bf-001");
  dao_probe_detect_orchestrator(NULL, acOrch, sizeof(acOrch));
  dao_probe_detect_runtime(NULL, NULL, NULL, DM_FALSE, acRt, sizeof(acRt));
  H_CHECK(0 == strcmp(acOrch, "botflow"),
          "TC-078-02: priority 4A detects botflow from ANTIGRAVITY_APP_DATA_DIR path without BOTFLOW_*");
  H_CHECK(0 == strcmp(acRt, "antigravity_cli"),
          "TC-078-02: runtime stays antigravity_cli under botflow-desktop");
  H_CHECK(1000000u == dao_probe_effective_window_ex(acRt, NULL, 0u, &stHealth),
          "TC-078-02: window stays 1000000 for antigravity_cli (orchestrator never overrides window)");

  /* 反向防串台：botflow-desktop + CODEX_SESSION_ID（缺失文件）+ 残留 ANTIGRAVITY_CONVERSATION_ID */
  (void)dm_os_setenv("CODEX_SESSION_ID", "missing-codex-sess-999");
  (void)dm_os_setenv("CODEX_HOME", stTmp.pcData);
  memset(&stReq, 0, sizeof(stReq));
  H_CHECK(DM_FALSE == dao_probe_run_ex(&stReq, &stHealth, NULL, &stProbe, NULL),
          "TC-078-02 neg: missing Codex session fails closed (does not read Antigravity)");
  H_CHECK((0 == strcmp(stProbe.acOrchestrator, "botflow")) &&
              (0 == strcmp(stProbe.acRuntime, "codex")) &&
              (0 == strcmp(stProbe.acHost, "codex")),
          "TC-078-02 neg: failed Codex probe under BotFlow still reports orchestrator=botflow runtime=codex");
  (void)dm_os_unsetenv("CODEX_SESSION_ID");
  (void)dm_os_unsetenv("CODEX_HOME");

  /* 优先级 4B：普通路径 ANTIGRAVITY_APP_DATA_DIR 下存在 <dir>/mcp/botflow_1234 */
  (void)dao_sb_appendf(&stAppDirB, "%s/plain_agy_dir", stTmp.pcData);
  (void)dao_sb_appendf(&stMcpSub, "%s/mcp/botflow_1234", stAppDirB.pcData);
  (void)dm_fs_mkdir_p(stMcpSub.pcData, 0755);
  (void)dm_os_setenv("ANTIGRAVITY_APP_DATA_DIR", stAppDirB.pcData);
  dao_probe_detect_orchestrator(NULL, acOrch, sizeof(acOrch));
  H_CHECK(0 == strcmp(acOrch, "botflow"),
          "TC-078-02: priority 4B detects botflow from <ANTIGRAVITY_APP_DATA_DIR>/mcp/botflow_*");

  /* 优先级 2：DAO_ORCHESTRATOR=none 压制优先级 3/4 */
  (void)dm_os_setenv("BOTFLOW_BOT_ID", "86869");
  (void)dm_os_setenv("DAO_ORCHESTRATOR", "none");
  dao_probe_detect_orchestrator(NULL, acOrch, sizeof(acOrch));
  H_CHECK(0 == strcmp(acOrch, "none"),
          "TC-078-02: priority 2 DAO_ORCHESTRATOR=none suppresses BOTFLOW_* and path hints");

  /* 优先级 1：显式参数高于 DAO_ORCHESTRATOR */
  dao_probe_detect_orchestrator("BotFlow", acOrch, sizeof(acOrch));
  H_CHECK(0 == strcmp(acOrch, "botflow"),
          "TC-078-02: priority 1 explicit orchestrator overrides DAO_ORCHESTRATOR");

  /* 优先级 3：BOTFLOW_* 命中 */
  (void)dm_os_unsetenv("DAO_ORCHESTRATOR");
  (void)dm_os_unsetenv("ANTIGRAVITY_APP_DATA_DIR");
  dao_probe_detect_orchestrator(NULL, acOrch, sizeof(acOrch));
  H_CHECK(0 == strcmp(acOrch, "botflow"), "TC-078-02: priority 3 BOTFLOW_* detects botflow");

  /* 端到端 4 出口：start-task（无转录文件）/ status / status --brief / doctor 均输出 active_harness */
  (void)dao_sb_appendf(&stRepo, "%s/repo", stTmp.pcData);
  h__setup_minimal_ti_repo(stRepo.pcData, s_acCfg);
  (void)dm_os_setenv("ANTIGRAVITY_APP_DATA_DIR", stAppDirA.pcData);
  (void)dm_os_setenv("ANTIGRAVITY_CONVERSATION_ID", "conv-no-file-xyz");
  (void)dm_os_unsetenv("BOTFLOW_BOT_ID");

  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_doctor_run(stRepo.pcData, NULL, "dao", &stDocJson, &bHealthy),
          "TC-078-02: dao_doctor_run succeeds");
  H_CHECK((NULL != strstr(stDocJson.pcData, "\"active_harness\"")) &&
              (NULL != strstr(stDocJson.pcData, "\"orchestrator\": \"botflow\"")) &&
              (NULL != strstr(stDocJson.pcData, "\"shi-ti-harness-botflow\"")),
          "TC-078-02: doctor JSON outputs active_harness with botflow + cards");

  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_ctx_open(stRepo.pcData, "ti", &pstCtx, &stErr),
          "TC-078-02: dao_ctx_open ti succeeds");
  if (NULL != pstCtx)
  {
    dao_err_clear(&stErr);
    (void)dao_actor_from("\xe5\xb2\x97\xe4\xbd\x8d", "\xe4\xbd\x93\xc2\xb7\xe5\xbc\x80\xe5\x8f\x91",
                         "cli", &stPost, &stErr);
    /* status (no open tasks) */
    memset(&stCallReq, 0, sizeof(stCallReq));
    stCallReq.pstCtx = pstCtx;
    stCallReq.pstActor = &stPost;
    stCallReq.pcTool = "dao_status";
    stCallReq.pcArgsJson = "{}";
    dao_sb_clear(&stSer);
    H_CHECK(DAO_ERR_OK == dao_call(&stCallReq, &stSer, &stErr),
            "TC-078-02: dao_status (no open tasks) succeeds");
    H_CHECK((NULL != strstr(stSer.pcData, "\"orchestrator\":\"botflow\"")) &&
                (NULL != strstr(stSer.pcData, "\"runtime\":\"antigravity_cli\"")) &&
                (NULL != strstr(stSer.pcData, "\"active_harness\":{")),
            "TC-078-02: status (empty) outputs orchestrator, runtime, active_harness");

    /* status --brief */
    stCallReq.pcTool = "dao_status";
    stCallReq.pcArgsJson = "{\"brief\":true}";
    dao_sb_clear(&stSer);
    H_CHECK(DAO_ERR_OK == dao_call(&stCallReq, &stSer, &stErr),
            "TC-078-02: dao_status --brief succeeds");
    H_CHECK((NULL != strstr(stSer.pcData, "\"active_harness\":{")) &&
                (NULL != strstr(stSer.pcData, "\"shi-ti-harness-botflow\"")),
            "TC-078-02: status --brief outputs active_harness");

    /* start-task (no transcript file on disk -> still outputs active_harness) */
    stCallReq.pcTool = "dao_start_task";
    stCallReq.pcArgsJson =
        "{\"episode\":\"EP-H1\",\"subtask\":\"harness-smoke\","
        "\"goal\":\"verify active_harness output\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\","
        "\"scale\":\"small\",\"brief_design\":\"brief test note for harness output\"}";
    dao_sb_clear(&stSer);
    H_CHECK(DAO_ERR_OK == dao_call(&stCallReq, &stSer, &stErr),
            "TC-078-02: dao_start_task without transcript file succeeds");
    H_CHECK((NULL != strstr(stSer.pcData, "\"orchestrator\":\"botflow\"")) &&
                (NULL != strstr(stSer.pcData, "\"runtime\":\"antigravity_cli\"")) &&
                (NULL != strstr(stSer.pcData, "\"active_harness\":{")) &&
                (NULL != strstr(stSer.pcData, "\"event_driven_wake\":true")),
            "TC-078-02: start-task outputs active_harness even when transcript file is absent");

    dao_actor_free(&stPost);
    dao_ctx_free(pstCtx);
  }

  h__unset_all_probe_env();
  (void)dm_fs_rm_rf(stTmp.pcData);
  dao_sb_free(&stSer);
  dao_sb_free(&stDocJson);
  dao_sb_free(&stRepo);
  dao_sb_free(&stMcpSub);
  dao_sb_free(&stAppDirB);
  dao_sb_free(&stAppDirA);
  dao_sb_free(&stTmp);
  return;
}

/* ==========================================================================
 * TC-078-03: harness/ 目录、-ti- 命名、shi_pack、免 Mermaid、<=2 跳与 dao_write
 * ========================================================================== */
static void h__tc03_dir_naming_depth_and_write_routing(void)
{
  dao_sb_st stRoot;
  dao_lib_st stLib;
  dao_config_st stCfg;
  dao_check_report_st stRep;
  dao_error_st stErr;
  dao_sb_st stBig;
  size_t uI = 0u;
  dao_call_ctx_st stCallCtx;
  dao_card_path_req_st stPr;
  dao_sb_st stOutPath;

  static const char s_acCfg[] =
      "[cards]\n"
      "shi_pack_warn_bytes = 8704\n"
      "shi_pack_split_bytes = 10240\n"
      "[harness.default]\n"
      "layer = \"runtime\"\n"
      "card = \"shi-ti-harness-default\"\n"
      "[harness.botflow]\n"
      "layer = \"orchestrator\"\n"
      "card = \"shi-ti-harness-botflow\"\n";

  dao_sb_init(&stRoot);
  dao_sb_init(&stBig);
  dao_sb_init(&stOutPath);
  h__make_tmp_dir("tc03", &stRoot);
  h__setup_minimal_ti_repo(stRoot.pcData, s_acCfg);
  /* L2 (2 hops): default(0) -> botflow(1) -> botflow-priv(2) */
  h__write_card(stRoot.pcData, "ti/shi/private/harness/shi-ti-harness-botflow-priv.md",
                "shi-ti-harness-botflow-priv", "\xe5\x8a\xbf", "shi-ti-harness-botflow", NULL);

  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr),
          "TC-078-03: load config");
  H_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr),
          "TC-078-03: load lib with L0->L1->L2 harness cards");
  (void)dao_check_library(&stLib, &stCfg, &stRep);
  if ((0u != stRep.uErrors) || (0u != stRep.uWarns))
  {
    for (uI = 0u; uI < stRep.uLen; uI++)
    {
      fprintf(stderr, "  tc03 issue[%zu] lvl=%d id=%s msg=%s\n", uI, (int)stRep.pstItems[uI].eLevel,
              stRep.pstItems[uI].pcCardId ? stRep.pstItems[uI].pcCardId : "?",
              stRep.pstItems[uI].pcMessage ? stRep.pstItems[uI].pcMessage : "?");
    }
  }
  H_CHECK((0u == stRep.uErrors) && (0u == stRep.uWarns),
          "TC-078-03: L0->L1->L2 pure-text harness chain passes with 0 errors and 0 warns");
  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);

  /* dao_evolve_card_path 路由 shi-ti-harness-foo -> ti/shi/public/harness/shi-ti-harness-foo.md */
  memset(&stCallCtx, 0, sizeof(stCallCtx));
  stCallCtx.pcRoot = stRoot.pcData;
  memset(&stPr, 0, sizeof(stPr));
  stPr.eLayer = DAO_LAYER_SHI;
  stPr.pcDomain = "\xe4\xbd\x93";
  stPr.pcVis = "public";
  stPr.pcId = "shi-ti-harness-foo";
  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_evolve_card_path(&stCallCtx, &stPr, &stOutPath, &stErr),
          "TC-078-03: dao_evolve_card_path succeeds for shi-ti-harness-foo");
  H_CHECK(NULL != strstr(stOutPath.pcData, "/ti/shi/public/harness/shi-ti-harness-foo.md"),
          "TC-078-03: dao_evolve_card_path routes -harness card into ti/shi/<vis>/harness/");

  /* 反向 1：L3（3 跳）硬报错（验证 L571 递归计数生效） */
  h__write_card(stRoot.pcData, "ti/shi/private/harness/shi-ti-harness-l3.md", "shi-ti-harness-l3",
                "\xe5\x8a\xbf", "shi-ti-harness-botflow-priv", NULL);
  /* 反向 2：缺 -ti- 的 shi-harness-foo 硬报错 */
  h__write_card(stRoot.pcData, "ti/shi/public/harness/shi-harness-foo.md", "shi-harness-foo",
                "\xe5\x8a\xbf", "shi-ti-harness-default", NULL);
  /* 反向 3：未知子目录 ti/shi/public/bogus/ 硬报错 */
  h__write_card(stRoot.pcData, "ti/shi/public/bogus/shi-ti-bogus.md", "shi-ti-bogus", "\xe5\x8a\xbf",
                "shi-ti-lead", NULL);
  /* 反向 4：> 8,704 B 触发 shi_pack warn */
  for (uI = 0u; uI < 300u; uI++)
  {
    (void)dao_sb_append(&stBig, "123456789012345678901234567890\n");
  }
  h__write_card(stRoot.pcData, "ti/shi/public/harness/shi-ti-harness-big.md", "shi-ti-harness-big",
                "\xe5\x8a\xbf", "shi-ti-harness-default", stBig.pcData);

  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr),
          "TC-078-03 neg: load lib with 4 negative cases");
  (void)dao_check_library(&stLib, &stCfg, &stRep);
  H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_ERROR, "harness inheritance depth 3"),
          "TC-078-03 neg: L3 (3 hops) triggers DAO_LVL_ERROR");
  H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_ERROR, "ti card id must include -ti-"),
          "TC-078-03 neg: missing -ti- triggers DAO_LVL_ERROR");
  H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_ERROR, "must reside under entry/"),
          "TC-078-03 neg: unknown subdir bogus/ triggers DAO_LVL_ERROR");
  H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_WARN, "shi_pack"),
          "TC-078-03 neg: >8704B harness card triggers shi_pack warn");
  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stOutPath);
  dao_sb_free(&stBig);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-078-04: 门禁 M1（含 optional 正反）与 M2（体层非 harness 卡中立）
 * ========================================================================== */
static void h__tc04_gates_m1_and_m2(void)
{
  dao_sb_st stRoot;
  dao_lib_st stLib;
  dao_config_st stCfg;
  dao_check_report_st stRep;
  dao_error_st stErr;

  /* 1. 正向：optional=true 且卡缺失 -> 0 error；harness 卡含 botflow_task_create -> 0 error */
  static const char s_acCfgOptOk[] =
      "[harness.default]\n"
      "layer = \"runtime\"\n"
      "card = \"shi-ti-harness-default\"\n"
      "[harness.botflow]\n"
      "layer = \"orchestrator\"\n"
      "card = \"shi-ti-harness-botflow\"\n"
      "[harness.priv_opt]\n"
      "layer = \"orchestrator\"\n"
      "card = \"shi-ti-harness-not-exported\"\n"
      "optional = true\n";

  dao_sb_init(&stRoot);
  h__make_tmp_dir("tc04", &stRoot);
  h__setup_minimal_ti_repo(stRoot.pcData, s_acCfgOptOk);
  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr),
          "TC-078-04: load optional-ok config");
  H_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr),
          "TC-078-04: load lib");
  (void)dao_check_library(&stLib, &stCfg, &stRep);
  H_CHECK(0u == stRep.uErrors,
          "TC-078-04: optional=true missing card & botflow_* inside harness/ both pass with 0 error");
  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);

  /* 2. 反向：M1 optional=false 缺卡 + M1 optional=true 卡落在 base/ + M2 非 harness 体卡含 botflow_task_create */
  {
    static const char s_acCfgBad[] =
        "[harness.default]\n"
        "layer = \"runtime\"\n"
        "card = \"shi-ti-harness-default\"\n"
        "[harness.missing_req]\n"
        "layer = \"orchestrator\"\n"
        "card = \"shi-ti-nonexist\"\n"
        "optional = false\n"
        "[harness.wrong_dir_opt]\n"
        "layer = \"orchestrator\"\n"
        "card = \"shi-ti-wrong-dir\"\n"
        "optional = true\n";
    h__write_file(stRoot.pcData, "ti/config.toml", s_acCfgBad);
    h__write_card(stRoot.pcData, "ti/shi/public/base/shi-ti-wrong-dir.md", "shi-ti-wrong-dir",
                  "\xe5\x8a\xbf", "shi-ti-lead", NULL);
    h__write_card(stRoot.pcData, "ti/shi/public/base/shi-ti-base-leak.md", "shi-ti-base-leak",
                  "\xe5\x8a\xbf", "shi-ti-lead",
                  "\xe9\x9d\x9e\xe6\xb3\x95\xe5\xbc\x95\xe7\x94\xa8 botflow_task_create\xe3\x80\x82");
    dao_err_clear(&stErr);
    H_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr),
            "TC-078-04 neg: load bad config");
    H_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr),
            "TC-078-04 neg: load lib");
    (void)dao_check_library(&stLib, &stCfg, &stRep);
    H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_ERROR, "references missing card: shi-ti-nonexist"),
            "TC-078-04 neg: M1 optional=false missing card triggers DAO_LVL_ERROR");
    H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_ERROR, "must reside under ti/shi/<vis>/harness/"),
            "TC-078-04 neg: M1 optional=true card placed in base/ triggers DAO_LVL_ERROR");
    H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_ERROR, "non-harness ti card must stay harness-neutral"),
            "TC-078-04 neg: M2 botflow_task_create in non-harness ti card triggers DAO_LVL_ERROR");
    dao_check_report_free(&stRep);
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
  }

  /* 3. DAO-088 M2: botflow_worker_* 同样受控于 harness/ 隔离门禁（正例通过、非 harness 体卡报错） */
  {
    dao_sb_st stRootW;
    dao_sb_init(&stRootW);
    h__make_tmp_dir("dao088_m2", &stRootW);
    h__write_file(stRootW.pcData, "ti/config.toml",
                  "[harness.default]\nlayer = \"runtime\"\ncard = \"shi-ti-harness-default\"\n"
                  "[harness.botflow]\nlayer = \"orchestrator\"\ncard = \"shi-ti-harness-botflow\"\n"
                  "optional = true\n");
    h__write_card(stRootW.pcData, "ti/shi/public/shi-ti-lead.md", "shi-ti-lead", "\xe5\x8a\xbf",
                  NULL, NULL);
    h__write_card(stRootW.pcData, "ti/shi/public/harness/shi-ti-harness-default.md",
                  "shi-ti-harness-default", "\xe5\x8a\xbf", "shi-ti-lead", NULL);
    h__write_card(stRootW.pcData, "ti/shi/public/harness/shi-ti-harness-botflow.md",
                  "shi-ti-harness-botflow", "\xe5\x8a\xbf", "shi-ti-harness-default",
                  "\xe5\xbc\xb9\xe6\x80\xa7\xe5\x88\x86\xe8\xba\xab\xe8\xb0\x83\xe7\x94\xa8 "
                  "botflow_worker_spawn \xe4\xb8\x8e botflow_worker_retire\xe3\x80\x82");
    dao_err_clear(&stErr);
    H_CHECK(DAO_ERR_OK == dao_config_load(stRootW.pcData, "ti", &stCfg, &stErr),
            "DAO-088 M2 pos: load config");
    H_CHECK(DAO_ERR_OK == dao_lib_load(stRootW.pcData, "ti", &stLib, &stErr),
            "DAO-088 M2 pos: load lib");
    (void)dao_check_library(&stLib, &stCfg, &stRep);
    H_CHECK(0u == stRep.uErrors,
            "DAO-088 M2 pos: shi-ti-harness-botflow using botflow_worker_spawn passes with 0 error");
    dao_check_report_free(&stRep);
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);

    h__write_card(stRootW.pcData, "ti/shi/public/base/shi-ti-base-worker-leak.md",
                  "shi-ti-base-worker-leak", "\xe5\x8a\xbf", "shi-ti-lead",
                  "\xe9\x9d\x9e\xe6\xb3\x95\xe5\xbc\x95\xe7\x94\xa8 botflow_worker_spawn\xe3\x80\x82");
    dao_err_clear(&stErr);
    H_CHECK(DAO_ERR_OK == dao_config_load(stRootW.pcData, "ti", &stCfg, &stErr),
            "DAO-088 M2 neg: load config");
    H_CHECK(DAO_ERR_OK == dao_lib_load(stRootW.pcData, "ti", &stLib, &stErr),
            "DAO-088 M2 neg: load lib");
    (void)dao_check_library(&stLib, &stCfg, &stRep);
    H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_ERROR, "botflow_worker_"),
            "DAO-088 M2 neg: non-harness ti card with botflow_worker_spawn triggers DAO_LVL_ERROR");
    dao_check_report_free(&stRep);
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
    (void)dm_fs_rm_rf(stRootW.pcData);
    dao_sb_free(&stRootW);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* TC-099-05: 门禁 M3（体层公开卡模型/厂商中立，跳过围栏代码块，豁免私有卡） */
static void h__tc05_gate_m3_model_neutrality(void)
{
  dao_sb_st stRoot;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  static const char s_acCfg[] =
      "[harness.default]\nlayer = \"runtime\"\ncard = \"shi-ti-harness-default\"\n";

  dao_sb_init(&stRoot);
  h__make_tmp_dir("dao099_m3", &stRoot);
  h__write_file(stRoot.pcData, "ti/config.toml", s_acCfg);
  h__write_card(stRoot.pcData, "ti/shi/public/shi-ti-lead.md", "shi-ti-lead", "\xe5\x8a\xbf", NULL,
                NULL);
  h__write_card(stRoot.pcData, "ti/shi/public/harness/shi-ti-harness-default.md",
                "shi-ti-harness-default", "\xe5\x8a\xbf", "shi-ti-lead", NULL);

  /* 1. 正例：中性体卡 + 围栏代码块内 CLI 模型示例 + ti/<layer>/private/ 私有卡均 0 错 */
  h__write_card(
      stRoot.pcData, "ti/dao/public/dao-ti-neutral-ok.md", "dao-ti-neutral-ok", "\xe9\x81\x93", "",
      "\xe6\x8c\x89\xe4\xbb\xbb\xe5\x8a\xa1\xe5\xa4\x8d\xe6\x9d\x82\xe5\xba\xa6\xe5\x8a\xa8\xe6"
      "\x80\x81\xe5\xae\x9a\xe6\xa1\xa3\xe3\x80\x82\n\n```bash\n# fenced example exempt\necho "
      "claude-sonnet gpt-4o gemini-2\n```\n");
  h__write_card(stRoot.pcData, "ti/dao/private/dao-ti-priv-model.md", "dao-ti-priv-model",
                "\xe9\x81\x93", "",
                "\xe7\xa7\x81\xe6\x9c\x89\xe5\x8d\xa1\xe5\x8f\xaf\xe8\xae\xb0\xe5\xbd\x95 "
                "claude-sonnet \xe4\xb8\x8e gpt-4o\xe3\x80\x82");
  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr),
          "DAO-099 M3 pos: load config");
  H_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr),
          "DAO-099 M3 pos: load lib");
  (void)dao_check_library(&stLib, &stCfg, &stRep);
  H_CHECK(0u == stRep.uErrors,
          "DAO-099 M3 pos: neutral card + fenced code block + private card pass with 0 error");
  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);

  /* 2. 反例：公开体卡正文硬编码 claude-sonnet 与大写 GPT-4o 均触发 DAO_LVL_ERROR */
  h__write_card(stRoot.pcData, "ti/dao/public/dao-ti-bad-claude.md", "dao-ti-bad-claude",
                "\xe9\x81\x93", "",
                "\xe5\xbc\xba\xe5\x88\xb6\xe4\xbd\xbf\xe7\x94\xa8 claude-sonnet \xe6\x89\xa7\xe8"
                "\xa1\x8c\xe3\x80\x82");
  h__write_card(stRoot.pcData, "ti/dao/public/dao-ti-bad-gpt.md", "dao-ti-bad-gpt",
                "\xe9\x81\x93", "",
                "\xe5\xbc\xba\xe5\x88\xb6\xe4\xbd\xbf\xe7\x94\xa8 GPT-4o \xe6\x89\xa7\xe8\xa1\x8c"
                "\xe3\x80\x82");
  dao_err_clear(&stErr);
  H_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr),
          "DAO-099 M3 neg: load config");
  H_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr),
          "DAO-099 M3 neg: load lib");
  (void)dao_check_library(&stLib, &stCfg, &stRep);
  H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_ERROR,
                                       "found hardcoded model SKU claude-sonnet"),
          "DAO-099 M3 neg: public ti card with claude-sonnet triggers DAO_LVL_ERROR");
  H_CHECK(DM_TRUE == h__report_has_msg(&stRep, DAO_LVL_ERROR, "found hardcoded model SKU gpt-4"),
          "DAO-099 M3 neg: public ti card with GPT-4o (case-insensitive) triggers DAO_LVL_ERROR");
  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

static void h__check_slub_zero_leak(void)
{
  size_t uTagCount = dm_mem_tag_count();
  size_t uTag = 0u;
  uint64 u64Leaks = 0u;

  for (uTag = 0u; uTag < uTagCount; uTag++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat((int)uTag, &stStat);
    if ((0u != stStat.u64LiveBlocks) || (0u != stStat.u64LiveBytes))
    {
      const char *pcName = dm_mem_tag_get_name((int)uTag);
      fprintf(stderr, "LEAK tag=%zu (%s): blocks=%llu bytes=%llu\n", uTag,
              (NULL != pcName) ? pcName : "?", (unsigned long long)stStat.u64LiveBlocks,
              (unsigned long long)stStat.u64LiveBytes);
      u64Leaks++;
    }
  }
  H_CHECK(0u == u64Leaks, "DM SLUB all-tag zero leak");
  return;
}

int main(void)
{
  dao_mem_init();
  h__unset_all_probe_env();

  h__tc01_config_and_active_harness();
  h__tc02_dual_layer_probe_and_exits();
  h__tc03_dir_naming_depth_and_write_routing();
  h__tc04_gates_m1_and_m2();
  h__tc05_gate_m3_model_neutrality();
  h__check_slub_zero_leak();

  printf("test_dao_harness: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
