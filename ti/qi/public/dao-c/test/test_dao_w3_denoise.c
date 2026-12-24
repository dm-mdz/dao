/**
 ******************************************************************************
 * @file    test_dao_w3_denoise.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-080(W3) 引擎降噪防误报、锁稿门禁、problems[] 与 --flow ti sync 正反成对单测：
 *          TC-080-01 (M3.0): --flow ti sync 写入 ti/data/records、0 生成 yong/ti/、幂等与反向校验；
 *          TC-080-02 (M3.1): OUTPUT_DIFF_MISMATCH 确定性净化 + 子目录/暂存态/未跟踪防绕过；
 *          TC-080-03 (M3.1): SELECTED_WITHOUT_VIEW 服务端 24h 事实校验 + 陌生卡/空名硬拦；
 *          TC-080-04 (M3.2): checklist 1 行模板 + 显式范围归一化 + select_chain 幂等 + 防放水硬拦；
 *          TC-080-05 (M3.3): require_design_review_stages + lane=light + problems[] 聚类扣分与 0 泄漏；
 *          TC-080-06 (M3.4): dao doctor cross_host_records 纯本地只读提醒。
 ******************************************************************************
 */

#include "dao_internal.h"
#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <sys/utime.h>
#else
#include <utime.h>
#endif

static int g_iPass = 0;
static int g_iFail = 0;

#define W3_CHECK(cond, msg)                                                                        \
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

static const char *w3__jstr(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const char *pcVal = (NULL != pstObj) ? dao_st_jstr(pstObj, pcKey) : NULL;
  return (NULL != pcVal) ? pcVal : "";
}

static void w3__unset_probe_env(void)
{
  dao_kvlist_st stBf;
  dao_sb_st stKey;
  size_t uI = 0u;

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
  (void)dm_os_unsetenv("DAO_HOST");
  (void)dm_os_unsetenv("DAO_ORCHESTRATOR");
  (void)dm_os_unsetenv("DSH_SESSION_ID");
  dao_kv_init(&stBf);
  dao_sb_init(&stKey);
  if (DAO_ERR_OK == dao_plat_collect_env_prefix("BOTFLOW_", &stBf))
  {
    for (uI = 0u; uI < stBf.uLen; uI++)
    {
      if (NULL != stBf.pstItems[uI].pcKey)
      {
        dao_sb_clear(&stKey);
        (void)dao_sb_appendf(&stKey, "BOTFLOW_%s", stBf.pstItems[uI].pcKey);
        (void)dm_os_unsetenv(stKey.pcData);
      }
    }
  }
  dao_sb_free(&stKey);
  dao_kv_free(&stBf);
  return;
}

static void w3__make_tmp_dir(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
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
  dao_path_norm_slashes(acTmp);
  (void)dm_random(NULL, NULL, &u32Rand, sizeof(u32Rand), 0u, NULL);
  (void)dao_sb_appendf(pstOut, "%s/dao_w3_%s_%d_%u", acTmp, pcTag, (int)iPid, (unsigned)u32Rand);
  dao_path_norm_slashes(pstOut->pcData);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static bool_t w3__set_mtime_2020(dm_in const char *pcPath)
{
  struct tm stTm;
  time_t tTarget = (time_t)0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  memset(&stTm, 0, sizeof(stTm));
  stTm.tm_year = 2020 - 1900;
  stTm.tm_mon = 0;
  stTm.tm_mday = 1;
  stTm.tm_hour = 0;
  stTm.tm_min = 0;
  stTm.tm_sec = 0;
  tTarget = mktime(&stTm);
  if ((time_t)-1 == tTarget)
  {
    return DM_FALSE;
  }
#ifdef _WIN32
  {
    struct _utimbuf stUt;
    stUt.actime = tTarget;
    stUt.modtime = tTarget;
    return (0 == _utime(pcPath, &stUt)) ? DM_TRUE : DM_FALSE;
  }
#else
  {
    struct utimbuf stUt;
    stUt.actime = tTarget;
    stUt.modtime = tTarget;
    return (0 == utime(pcPath, &stUt)) ? DM_TRUE : DM_FALSE;
  }
#endif
}

static void w3__write_file(dm_in const char *pcBase, dm_in const char *pcRel,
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

static bool_t w3__run_cmd(dm_in const char *pcCwd, dm_in const char *const *ppcArgv)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = ppcArgv[0];
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcCwd = pcCwd;
  stCfg.u32TimeoutMs = 5000u;
  stCfg.uMaxOutBytes = 64u * 1024u;
  if ((0 == dao_plat_spawn_sync(&stCfg, &stRes)) && (DM_FALSE == stRes.bTimedOut) &&
      (0 == stRes.i64ExitCode))
  {
    bOk = DM_TRUE;
  }
  dao_spawn_res_free(&stRes);
  return bOk;
}

static void w3__setup_v5_repo(dm_in const char *pcRoot, dm_in const char *pcExtraGateToml)
{
  dao_sb_st stCfg;

  dao_sb_init(&stCfg);
  (void)dao_sb_append(&stCfg,
                      "[cards]\n"
                      "preconditions_min = 1\n"
                      "checklist_min = 1\n"
                      "[gate]\n"
                      "strict_no_waive = [\"G-strict-demo\"]\n"
                      "require_artifacts_stages = []\n");
  if ((NULL != pcExtraGateToml) && ('\0' != pcExtraGateToml[0]))
  {
    (void)dao_sb_append(&stCfg, pcExtraGateToml);
  }
  (void)dao_sb_append(&stCfg,
                      "[session]\n"
                      "min_text_chars = 2\n");
  w3__write_file(pcRoot, "ti/config.toml", stCfg.pcData);
  dao_sb_free(&stCfg);

  w3__write_file(pcRoot, "yong/demo-flow/config.toml", "[flow]\nname = \"demo-flow\"\n");
  w3__write_file(pcRoot, "yong/demo-flow/dao/public/dao-demo-open.md",
                 "---\n"
                 "id: dao-demo-open\n"
                 "layer: 道\n"
                 "mode: 创新\n"
                 "title: Demo Open Dao Card\n"
                 "parent: []\n"
                 "uses: []\n"
                 "use_when: testing open dao card\n"
                 "not_when: never\n"
                 "problem_types: [\"test-prob\"]\n"
                 "preconditions:\n"
                 "  - ready to test\n"
                 "lifecycle: 在用\n"
                 "version: 1\n"
                 "---\n"
                 "# dao-demo-open\n\n"
                 "## 原则\n1. keep honest\n\n"
                 "## 执行清单\n1. step one\n2. step two\n3. step three\n\n"
                 "## AI 做不到的\nnone\n\n"
                 "## 做法\ndo it\n\n"
                 "## 做到什么算好\ngreen\n\n"
                 "## 为什么成立\nvalid\n\n"
                 "## 什么现象说明它可能错了\nred\n\n"
                 "## 来源与继承\nroot\n");

  w3__write_file(pcRoot, "yong/demo-flow/fa/public/fa-demo-strict.md",
                 "---\n"
                 "id: fa-demo-strict\n"
                 "layer: 法\n"
                 "mode: 固定\n"
                 "title: Demo Strict Fa Card\n"
                 "parent: [dao-demo-open]\n"
                 "uses: []\n"
                 "gates: [G-strict-demo]\n"
                 "use_when: testing strict gate\n"
                 "not_when: never\n"
                 "problem_types: [\"strict-prob\"]\n"
                 "preconditions:\n"
                 "  - ready to test\n"
                 "lifecycle: 在用\n"
                 "version: 1\n"
                 "---\n"
                 "# fa-demo-strict\n\n"
                 "## 原则\n1. strict gate\n\n"
                 "## 执行清单\n1. verify build\n2. verify test\n3. verify gate\n\n"
                 "## AI 做不到的\nnone\n\n"
                 "## 做法\ndo it\n\n"
                 "## 做到什么算好\ngreen\n\n"
                 "## 为什么成立\nvalid\n\n"
                 "## 什么现象说明它可能错了\nred\n\n"
                 "## 来源与继承\nunder dao-demo-open\n");

  w3__write_file(pcRoot, "yong/demo-flow/shu/public/shu-demo-card.md",
                 "---\n"
                 "id: shu-demo-card\n"
                 "layer: 术\n"
                 "mode: 固定\n"
                 "title: Demo Shu Card\n"
                 "parent: [fa-demo-strict]\n"
                 "uses: []\n"
                 "use_when: testing shu card\n"
                 "not_when: never\n"
                 "problem_types: [\"shu-prob\"]\n"
                 "preconditions:\n"
                 "  - ready\n"
                 "lifecycle: 在用\n"
                 "version: 1\n"
                 "---\n"
                 "# shu-demo-card\n\n"
                 "## 原则\n1. do shu\n\n"
                 "## 执行清单\n1. run check\n2. run verify\n\n"
                 "## AI 做不到的\nnone\n\n"
                 "## 做法\ndo it\n\n"
                 "## 做到什么算好\ngreen\n\n"
                 "## 为什么成立\nvalid\n\n"
                 "## 什么现象说明它可能错了\nred\n\n"
                 "## 来源与继承\nunder fa-demo-strict\n");

  w3__write_file(pcRoot, "yong/demo-flow/shi/public/workflow/shi-demo-side.md",
                 "---\n"
                 "id: shi-demo-side\n"
                 "layer: 势\n"
                 "mode: 固定\n"
                 "title: Demo Side Shi Card\n"
                 "parent: []\n"
                 "uses: [dao-demo-open]\n"
                 "use_when: side workflow\n"
                 "not_when: never\n"
                 "problem_types: [\"shi-prob\"]\n"
                 "preconditions:\n"
                 "  - ready\n"
                 "lifecycle: 在用\n"
                 "version: 1\n"
                 "---\n"
                 "# shi-demo-side\n\n"
                 "## 原则\n1. side flow\n\n"
                 "## 执行清单\n1. follow side\n\n"
                 "## AI 做不到的\nnone\n\n"
                 "## 做法\ndo it\n\n"
                 "## 做到什么算好\ngreen\n\n"
                 "## 为什么成立\nvalid\n\n"
                 "## 什么现象说明它可能错了\nred\n\n"
                 "## 来源与继承\nroot\n");
  return;
}

static dao_err_code_et w3__call(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                dm_in dao_role_et eRole, dm_in const char *pcActorName,
                                dm_in const char *pcTool, dm_in const char *pcArgsJson,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stActor;
  dao_call_req_st stReq;
  dao_sb_st stOutJson;
  dao_err_code_et eRc = DAO_ERR_OK;

  *ppstOut = NULL;
  dao_err_clear(pstErr);
  eRc = dao_ctx_open(pcRoot, pcFlow, &pstCtx, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  memset(&stActor, 0, sizeof(stActor));
  stActor.eRole = eRole;
  stActor.pcName = (char *)pcActorName;
  stActor.pcPlatform = "cli";
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = &stActor;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = ((NULL != pcArgsJson) && ('\0' != pcArgsJson[0])) ? pcArgsJson : "{}";
  dao_sb_init(&stOutJson);
  eRc = dao_call(&stReq, &stOutJson, pstErr);
  if ((DAO_ERR_OK == eRc) && (stOutJson.uLen > 0u))
  {
    dao_error_st stParseErr;
    dao_err_clear(&stParseErr);
    (void)dao_json_parse(stOutJson.pcData, ppstOut, &stParseErr);
  }
  dao_sb_free(&stOutJson);
  dao_ctx_free(pstCtx);
  return eRc;
}

/* ==========================================================================
 * TC-080-01 (M3.0): --flow ti sync 路径修复与正反校验
 * ========================================================================== */
static void test_tc01_ti_sync(void)
{
  dao_sb_st stRepo;
  dao_sb_st stPeer;
  dao_sb_st stTiRec;
  dao_sb_st stGhost;
  dao_sb_st stBadFile;
  dao_sync_report_st stRep;
  dao_error_st stErr;

  dao_sb_init(&stRepo);
  dao_sb_init(&stPeer);
  dao_sb_init(&stTiRec);
  dao_sb_init(&stGhost);
  dao_sb_init(&stBadFile);
  w3__make_tmp_dir("tc01_repo", &stRepo);
  w3__make_tmp_dir("tc01_peer", &stPeer);
  w3__setup_v5_repo(stRepo.pcData, NULL);

  w3__write_file(stPeer.pcData, "peer-a.jsonl",
                 "{\"id\":\"ti-ev-1\",\"ts\":1000,\"device\":\"peer-a\","
                 "\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"dev\",\"platform\":"
                 "\"cli\"},\"kind\":\"viewed\",\"data\":{\"card\":\"dao-demo-open\"}}\n");

  dao_err_clear(&stErr);
  W3_CHECK(DAO_ERR_OK == dao_sync_from(stRepo.pcData, "ti", stPeer.pcData, &stRep, &stErr),
           "TC-080-01: --flow ti sync succeeded");
  W3_CHECK(1u == stRep.uEventsAdded, "TC-080-01: added 1 event");
  dao_sync_report_free(&stRep);

  (void)dao_plat_path_join(&stTiRec, stRepo.pcData, "ti/data/records/peer-a.jsonl");
  (void)dao_plat_path_join(&stGhost, stRepo.pcData, "yong/ti");
  W3_CHECK(DM_TRUE == dao_plat_path_is_file(stTiRec.pcData),
           "TC-080-01: event written under <root>/ti/data/records");
  W3_CHECK(DM_FALSE == dao_plat_path_exists(stGhost.pcData),
           "TC-080-01: ghost <root>/yong/ti MUST NOT exist");

  W3_CHECK(DAO_ERR_OK == dao_sync_from(stRepo.pcData, "ti", stPeer.pcData, &stRep, &stErr),
           "TC-080-01: second ti sync succeeded");
  W3_CHECK(0u == stRep.uEventsAdded, "TC-080-01: repeat ti sync is idempotent (0 added)");
  dao_sync_report_free(&stRep);

  /* 反向：非法扩展名与不存在路径 */
  w3__write_file(stPeer.pcData, "bad.txt", "hello\n");
  (void)dao_plat_path_join(&stBadFile, stPeer.pcData, "bad.txt");
  W3_CHECK(DAO_ERR_ARGS == dao_sync_from(stRepo.pcData, "ti", stBadFile.pcData, &stRep, &stErr),
           "TC-080-01(neg): non-.jsonl file rejected with DAO_ERR_ARGS");
  dao_sync_report_free(&stRep);
  {
    dao_sb_st stMissing;
    dao_sb_init(&stMissing);
    (void)dao_plat_path_join(&stMissing, stRepo.pcData, "__nonexistent_w3_src.jsonl");
    W3_CHECK(DAO_ERR_NOT_FOUND ==
                 dao_sync_from(stRepo.pcData, "ti", stMissing.pcData, &stRep, &stErr),
             "TC-080-01(neg): missing source rejected with DAO_ERR_NOT_FOUND");
    dao_sync_report_free(&stRep);
    dao_sb_free(&stMissing);
  }

  dao_sb_free(&stBadFile);
  dao_sb_free(&stGhost);
  dao_sb_free(&stTiRec);
  dao_sb_free(&stPeer);
  dao_sb_free(&stRepo);
  return;
}

/* ==========================================================================
 * TC-080-02 (M3.1): OUTPUT_DIFF_MISMATCH 确定性净化与子目录/暂存态防放水
 * ========================================================================== */
static void test_tc02_output_diff_denoise(void)
{
  dao_sb_st stRepo;
  dao_sb_st stSub;
  dao_sb_st stExtDir;
  dao_sb_st stExtFile;
  dao_sb_st stArgs;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  const char *pcTask = NULL;
  dao_sb_st stTaskId;

  dao_sb_init(&stRepo);
  dao_sb_init(&stSub);
  dao_sb_init(&stExtDir);
  dao_sb_init(&stExtFile);
  dao_sb_init(&stArgs);
  dao_sb_init(&stTaskId);
  w3__make_tmp_dir("tc02_repo", &stRepo);
  w3__make_tmp_dir("tc02_ext", &stExtDir);
  w3__setup_v5_repo(stRepo.pcData, NULL);

  w3__write_file(stRepo.pcData, "sub/a.c", "int a(void) { return 1; }\n");
  w3__write_file(stRepo.pcData, "sub/crlf.sh", "#!/bin/sh\necho hi\n");
  w3__write_file(stRepo.pcData, "\xe4\xb8\xad\xe6\x96\x87\xe4\xba\xa7\xe7\x89\xa9.txt", "v1\n");
  w3__write_file(stExtDir.pcData, "ext_out.txt", "external output\n");
  (void)dao_plat_path_join(&stSub, stRepo.pcData, "sub");
  (void)dao_plat_path_join(&stExtFile, stExtDir.pcData, "ext_out.txt");

  {
    const char *apcInit[] = {"git", "init", "-q", NULL};
    const char *apcCfgU[] = {"git", "config", "user.name", "dao-test", NULL};
    const char *apcCfgE[] = {"git", "config", "user.email", "dao@test.local", NULL};
    const char *apcAdd[] = {"git", "add", ".", NULL};
    const char *apcCi[] = {"git", "commit", "-q", "-m", "init", NULL};
    W3_CHECK(DM_TRUE == w3__run_cmd(stRepo.pcData, apcInit), "TC-080-02: git init");
    W3_CHECK(DM_TRUE == w3__run_cmd(stRepo.pcData, apcCfgU), "TC-080-02: git config user.name");
    W3_CHECK(DM_TRUE == w3__run_cmd(stRepo.pcData, apcCfgE), "TC-080-02: git config user.email");
    W3_CHECK(DM_TRUE == w3__run_cmd(stRepo.pcData, apcAdd), "TC-080-02: git add");
    W3_CHECK(DM_TRUE == w3__run_cmd(stRepo.pcData, apcCi), "TC-080-02: git commit");
  }

  /* 正向：仅 .dao 噪声 + records jsonl + 纯 CRLF(" M") + 已申报中文文件，子目录 work_cwd -> MATCH */
  w3__write_file(stRepo.pcData, ".dao/ti/STATE.md", "state\n");
  w3__write_file(stRepo.pcData, "ti/data/records/peer.jsonl", "{}\n");
  w3__write_file(stRepo.pcData, "sub/crlf.sh", "#!/bin/sh\r\necho hi\r\n");
  w3__write_file(stRepo.pcData, "\xe4\xb8\xad\xe6\x96\x87\xe4\xba\xa7\xe7\x89\xa9.txt", "v2\n");

  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_start_task",
                                  "{\"episode\":\"E1\",\"subtask\":\"S1\",\"goal\":\"g1\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &pstOut, &stErr),
           "TC-080-02(pos): start_task");
  pcTask = dao_st_jstr(pstOut, "task");
  dao_sb_clear(&stTaskId);
  (void)dao_sb_append(&stTaskId, (NULL != pcTask) ? pcTask : "");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"dao-demo-open\"}", stTaskId.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02", "dao_view",
                                  stArgs.pcData, &pstOut, &stErr),
           "TC-080-02(pos): view dao-demo-open");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"fa-demo-strict\","
                       "\"shu-demo-card\"],\"reason\":\"test\"}",
                       stTaskId.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_select_chain", stArgs.pcData, &pstOut, &stErr),
           "TC-080-02(pos): select_chain");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"work_cwd\":\"%s\",\"outputs\":[\"\xe4\xb8\xad\xe6\x96\x87\xe4\xba\xa7\xe7\x89\xa9.txt\"],"
      "\"checklist\":{\"dao-demo-open\":[1,2,3],\"fa-demo-strict\":[1,2,3],\"shu-demo-card\":[1,2]},"
      "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"},\"coverage\":\"1/1\",\"tier\":\"L3\","
      "\"doubles\":\"none\"}",
      stTaskId.pcData, stSub.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_finish", stArgs.pcData, &pstOut, &stErr),
           "TC-080-02(pos): finish with noise+CRLF+CJK output");
  W3_CHECK(0 == strcmp("MATCH", w3__jstr(pstOut, "claim_vs_actual")),
           "TC-080-02(pos): .dao/records/CRLF-only/declared-CJK produces MATCH");
  dao_json_free(pstOut);

  /* 反向 1 (D80-R3)：子目录 work_cwd 下实质改动 sub/a.c 且未申报 -> 必报 OUTPUT_DIFF_MISMATCH */
  w3__write_file(stRepo.pcData, "sub/a.c", "int a(void) { return 42; }\n");
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_start_task",
                                  "{\"episode\":\"E2\",\"subtask\":\"S2\",\"goal\":\"g2\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &pstOut, &stErr),
           "TC-080-02(neg1): start_task");
  dao_sb_clear(&stTaskId);
  (void)dao_sb_append(&stTaskId, dao_st_jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"fa-demo-strict\","
                       "\"shu-demo-card\"],\"reason\":\"test\"}",
                       stTaskId.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_select_chain", stArgs.pcData, &pstOut, &stErr),
           "TC-080-02(neg1): select_chain");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"work_cwd\":\"%s\",\"outputs\":[\"\xe4\xb8\xad\xe6\x96\x87\xe4\xba\xa7\xe7\x89\xa9.txt\"],"
      "\"checklist\":{\"dao-demo-open\":\"1-3\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"},"
      "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"},\"coverage\":\"1/1\",\"tier\":\"L3\","
      "\"doubles\":\"none\"}",
      stTaskId.pcData, stSub.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_finish", stArgs.pcData, &pstOut, &stErr),
           "TC-080-02(neg1): finish from subdir with undeclared sub/a.c change");
  {
    dao_sb_st stSer;
    dao_sb_init(&stSer);
    (void)dao_json_serialize(pstOut, DM_FALSE, &stSer);
    W3_CHECK(0 == strcmp("MISMATCH", w3__jstr(pstOut, "claim_vs_actual")),
             "TC-080-02(neg1/D80-R3): subdir work_cwd real change MUST trigger MISMATCH");
    W3_CHECK(NULL != strstr(stSer.pcData, "OUTPUT_DIFF_MISMATCH:sub/a.c"),
             "TC-080-02(neg1/D80-R3): reports OUTPUT_DIFF_MISMATCH:sub/a.c");
    dao_sb_free(&stSer);
  }
  dao_json_free(pstOut);

  /* 反向 2 (D80-R3)：暂存态 "M " 仍必报 OUTPUT_DIFF_MISMATCH */
  {
    const char *apcStage[] = {"git", "add", "sub/a.c", NULL};
    W3_CHECK(DM_TRUE == w3__run_cmd(stRepo.pcData, apcStage), "TC-080-02(neg2): git add sub/a.c");
  }
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_start_task",
                                  "{\"episode\":\"E3\",\"subtask\":\"S3\",\"goal\":\"g3\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &pstOut, &stErr),
           "TC-080-02(neg2): start_task");
  dao_sb_clear(&stTaskId);
  (void)dao_sb_append(&stTaskId, dao_st_jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"fa-demo-strict\","
                       "\"shu-demo-card\"],\"reason\":\"test\"}",
                       stTaskId.pcData);
  (void)w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02", "dao_select_chain",
                 stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"work_cwd\":\"%s\",\"outputs\":[\"\xe4\xb8\xad\xe6\x96\x87\xe4\xba\xa7\xe7\x89\xa9.txt\"],"
      "\"checklist\":{\"dao-demo-open\":\"1-3\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"},"
      "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"},\"coverage\":\"1/1\",\"tier\":\"L3\","
      "\"doubles\":\"none\"}",
      stTaskId.pcData, stRepo.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_finish", stArgs.pcData, &pstOut, &stErr),
           "TC-080-02(neg2): finish with staged sub/a.c");
  {
    dao_sb_st stSer;
    dao_sb_init(&stSer);
    (void)dao_json_serialize(pstOut, DM_FALSE, &stSer);
    W3_CHECK(NULL != strstr(stSer.pcData, "OUTPUT_DIFF_MISMATCH:sub/a.c"),
             "TC-080-02(neg2/D80-R3): staged M  MUST trigger OUTPUT_DIFF_MISMATCH");
    dao_sb_free(&stSer);
  }
  dao_json_free(pstOut);

  /* 正向跨仓：全部产出为仓外绝对路径 -> 不拿当前仓脏区误报 */
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_start_task",
                                  "{\"episode\":\"E4\",\"subtask\":\"S4\",\"goal\":\"g4\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &pstOut, &stErr),
           "TC-080-02(cross-repo): start_task");
  dao_sb_clear(&stTaskId);
  (void)dao_sb_append(&stTaskId, dao_st_jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"fa-demo-strict\","
                       "\"shu-demo-card\"],\"reason\":\"test\"}",
                       stTaskId.pcData);
  (void)w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02", "dao_select_chain",
                 stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"work_cwd\":\"%s\",\"outputs\":[\"%s\"],"
      "\"checklist\":{\"dao-demo-open\":\"1-3\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"},"
      "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"},\"coverage\":\"1/1\",\"tier\":\"L3\","
      "\"doubles\":\"none\"}",
      stTaskId.pcData, stRepo.pcData, stExtFile.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc02",
                                  "dao_finish", stArgs.pcData, &pstOut, &stErr),
           "TC-080-02(cross-repo): finish");
  W3_CHECK(0 == strcmp("MATCH", w3__jstr(pstOut, "claim_vs_actual")),
           "TC-080-02(cross-repo): all outputs outside repo produces MATCH");
  dao_json_free(pstOut);

  dao_sb_free(&stTaskId);
  dao_sb_free(&stArgs);
  dao_sb_free(&stExtFile);
  dao_sb_free(&stExtDir);
  dao_sb_free(&stSub);
  dao_sb_free(&stRepo);
  return;
}

/* ==========================================================================
 * TC-080-03 (M3.1): SELECTED_WITHOUT_VIEW 服务端 24h 事实校验与防放水
 * ========================================================================== */
static void test_tc03_selected_without_view(void)
{
  dao_sb_st stRepo;
  dao_sb_st stOutFile;
  dao_sb_st stArgs;
  dao_sb_st stTaskId;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;

  dao_sb_init(&stRepo);
  dao_sb_init(&stOutFile);
  dao_sb_init(&stArgs);
  dao_sb_init(&stTaskId);
  w3__make_tmp_dir("tc03_repo", &stRepo);
  w3__setup_v5_repo(stRepo.pcData, NULL);
  w3__write_file(stRepo.pcData, "out.txt", "ok\n");
  (void)dao_plat_path_join(&stOutFile, stRepo.pcData, "out.txt");

  /* 同一非空 actor.name 先在前序任务 T1 下真实 dao_view（落账 viewed 事件） */
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "actor-alpha",
                                  "dao_start_task",
                                  "{\"episode\":\"E0\",\"subtask\":\"S0\",\"goal\":\"g0\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &pstOut, &stErr),
           "TC-080-03: actor-alpha start prior task T1");
  dao_sb_clear(&stTaskId);
  (void)dao_sb_append(&stTaskId, w3__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"dao-demo-open\"}", stTaskId.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "actor-alpha",
                                  "dao_view", stArgs.pcData, &pstOut, &stErr),
           "TC-080-03: actor-alpha views dao-demo-open in T1");
  dao_json_free(pstOut);

  /* T2 同 actor.name 不重看直接选阳类卡 -> 24h 服务端历史命中 -> MATCH */
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "actor-alpha",
                                  "dao_start_task",
                                  "{\"episode\":\"E1\",\"subtask\":\"S1\",\"goal\":\"g1\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &pstOut, &stErr),
           "TC-080-03(pos): start_task");
  dao_sb_clear(&stTaskId);
  (void)dao_sb_append(&stTaskId, dao_st_jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"fa-demo-strict\","
                       "\"shu-demo-card\"],\"reason\":\"test\"}",
                       stTaskId.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "actor-alpha",
                                  "dao_select_chain", stArgs.pcData, &pstOut, &stErr),
           "TC-080-03(pos): select_chain");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"outputs\":[\"%s\"],"
      "\"checklist\":{\"dao-demo-open\":\"1-3\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"},"
      "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"},\"coverage\":\"1/1\",\"tier\":\"L3\","
      "\"doubles\":\"none\"}",
      stTaskId.pcData, stOutFile.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "actor-alpha",
                                  "dao_finish", stArgs.pcData, &pstOut, &stErr),
           "TC-080-03(pos): finish");
  W3_CHECK(0 == strcmp("MATCH", w3__jstr(pstOut, "claim_vs_actual")),
           "TC-080-03(pos): same actor 24h viewed history avoids false MISMATCH");
  dao_json_free(pstOut);

  /* 反向：陌生 actor-beta 从未看过 dao-demo-open -> 必报 SELECTED_WITHOUT_VIEW */
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "actor-beta",
                                  "dao_start_task",
                                  "{\"episode\":\"E2\",\"subtask\":\"S2\",\"goal\":\"g2\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &pstOut, &stErr),
           "TC-080-03(neg): start_task");
  dao_sb_clear(&stTaskId);
  (void)dao_sb_append(&stTaskId, dao_st_jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"fa-demo-strict\","
                       "\"shu-demo-card\"],\"reason\":\"test\"}",
                       stTaskId.pcData);
  (void)w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "actor-beta", "dao_select_chain",
                 stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"outputs\":[\"%s\"],\"slice_sha\":\"fake_self_report\","
      "\"checklist\":{\"dao-demo-open\":\"1-3\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"},"
      "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"},\"coverage\":\"1/1\",\"tier\":\"L3\","
      "\"doubles\":\"none\"}",
      stTaskId.pcData, stOutFile.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "actor-beta",
                                  "dao_finish", stArgs.pcData, &pstOut, &stErr),
           "TC-080-03(neg): finish");
  {
    dao_sb_st stSer;
    dao_sb_init(&stSer);
    (void)dao_json_serialize(pstOut, DM_FALSE, &stSer);
    W3_CHECK(0 == strcmp("MISMATCH", w3__jstr(pstOut, "claim_vs_actual")),
             "TC-080-03(neg): first-time unviewed card MUST MISMATCH");
    W3_CHECK(NULL != strstr(stSer.pcData, "SELECTED_WITHOUT_VIEW:dao-demo-open"),
             "TC-080-03(neg): reports SELECTED_WITHOUT_VIEW:dao-demo-open");
    dao_sb_free(&stSer);
  }
  dao_json_free(pstOut);

  dao_sb_free(&stTaskId);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_sb_free(&stRepo);
  return;
}

/* ==========================================================================
 * TC-080-04 (M3.2): checklist 范围归一化、模板提示、select_chain 幂等与防放水
 * ========================================================================== */
static void test_tc04_checklist_and_select_chain(void)
{
  dao_sb_st stRepo;
  dao_sb_st stOutFile;
  dao_sb_st stArgs;
  dao_sb_st stTaskId;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;

  dao_sb_init(&stRepo);
  dao_sb_init(&stOutFile);
  dao_sb_init(&stArgs);
  dao_sb_init(&stTaskId);
  w3__make_tmp_dir("tc04_repo", &stRepo);
  w3__setup_v5_repo(stRepo.pcData, NULL);
  w3__write_file(stRepo.pcData, "out.txt", "ok\n");
  (void)dao_plat_path_join(&stOutFile, stRepo.pcData, "out.txt");

  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc04",
                                  "dao_start_task",
                                  "{\"episode\":\"E1\",\"subtask\":\"S1\",\"goal\":\"g1\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &pstOut, &stErr),
           "TC-080-04: start_task");
  dao_sb_clear(&stTaskId);
  (void)dao_sb_append(&stTaskId, dao_st_jstr(pstOut, "task"));
  dao_json_free(pstOut);

  /* 先选 dao-demo-open 与势卡 shi-demo-side */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"shi-demo-side\"],"
                       "\"reason\":\"step1\"}",
                       stTaskId.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc04",
                                  "dao_select_chain", stArgs.pcData, &pstOut, &stErr),
           "TC-080-04: initial select_chain with dao + shi");
  dao_json_free(pstOut);

  /* 重复带入已选的 dao-demo-open 与 shi-demo-side，叠加 fa/shu -> 幂等跳过并返回 skipped_existing */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"fa-demo-strict\","
                       "\"shu-demo-card\",\"shi-demo-side\"],\"reason\":\"step2\"}",
                       stTaskId.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc04",
                                  "dao_select_chain", stArgs.pcData, &pstOut, &stErr),
           "TC-080-04(D80-P2-1): idempotent select_chain skips existing steps+side");
  {
    dao_sb_st stSer;
    dao_sb_init(&stSer);
    (void)dao_json_serialize(pstOut, DM_FALSE, &stSer);
    W3_CHECK(NULL != strstr(stSer.pcData, "skipped_existing"),
             "TC-080-04: returns skipped_existing");
    W3_CHECK(NULL != strstr(stSer.pcData, "shi-demo-side"),
             "TC-080-04(D80-P2-1): skipped_existing includes side shi card");
    dao_sb_free(&stSer);
  }
  dao_json_free(pstOut);

  /* 反向 1：缺 checklist -> 报错并动态吐 1 行模板；传 checklist_all_ok 仍拒单 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\","
                       "\"result\":\"ok\",\"effect\":5,\"evidence\":[\"%s\"],"
                       "\"checklist_all_ok\":true}",
                       stTaskId.pcData, stOutFile.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc04",
                                    "dao_backfill", stArgs.pcData, &pstOut, &stErr),
           "TC-080-04(neg): missing checklist rejected even with fake checklist_all_ok");
  W3_CHECK(NULL != strstr(stErr.acHint, "checklist='{"),
           "TC-080-04: error hint includes copyable checklist template");
  dao_json_free(pstOut);

  /* 反向 2：越界 "1-99" 与倒序 "3-1" 均硬拦 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"evidence\":[\"%s\"],"
      "\"checklist\":{\"dao-demo-open\":\"1-99\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"}}",
      stTaskId.pcData, stOutFile.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc04",
                                    "dao_backfill", stArgs.pcData, &pstOut, &stErr),
           "TC-080-04(neg): out-of-range '1-99' rejected");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"evidence\":[\"%s\"],"
      "\"checklist\":{\"dao-demo-open\":\"3-1\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"}}",
      stTaskId.pcData, stOutFile.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc04",
                                    "dao_backfill", stArgs.pcData, &pstOut, &stErr),
           "TC-080-04(neg): reversed range '3-1' rejected");
  dao_json_free(pstOut);

  /* 反向 3 (D80-R1)：一步 finish 传 "1-3" 全勾但缺 G-strict-demo 门禁证据 -> 必硬拦 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"outputs\":[\"%s\"],"
      "\"checklist\":{\"dao-demo-open\":\"1-3\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"},"
      "\"coverage\":\"1/1\",\"tier\":\"L3\",\"doubles\":\"none\"}",
      stTaskId.pcData, stOutFile.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc04",
                                    "dao_finish", stArgs.pcData, &pstOut, &stErr),
           "TC-080-04(neg/D80-R1): '1-3' range MUST NOT bypass strict gate conflict");
  W3_CHECK((NULL != strstr(stErr.acMessage, "FINISH_STRICT_CHECKLIST_CONFLICT")) ||
               (NULL != strstr(stErr.acMessage, "GATE_EVIDENCE_MISSING")),
           "TC-080-04(neg/D80-R1): strict gate error code emitted");
  dao_json_free(pstOut);

  /* 反向 3b：验证 FINISH_TIER_MISMATCH 1 字节不松（strict 卡传 tier=L2 + achieved=达到必硬拦） */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"outputs\":[\"%s\"],"
      "\"checklist\":{\"dao-demo-open\":\"1-3\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"},"
      "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"},\"coverage\":\"1/1\",\"tier\":\"L2\","
      "\"doubles\":\"none\"}",
      stTaskId.pcData, stOutFile.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc04",
                                    "dao_finish", stArgs.pcData, &pstOut, &stErr),
           "TC-080-04(neg): FINISH_TIER_MISMATCH strictly enforced");
  W3_CHECK(NULL != strstr(stErr.acMessage, "FINISH_TIER_MISMATCH"),
           "TC-080-04(neg): FINISH_TIER_MISMATCH message present");
  dao_json_free(pstOut);

  /* 正向：使用 "1-2" + not_applicable "3" 回填并验证落盘归一化与状态折叠 uLen == 2 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"evidence\":[\"%s\"],"
      "\"checklist\":{\"dao-demo-open\":\"1-2\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"},"
      "\"not_applicable\":{\"dao-demo-open\":\"3\"},"
      "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"}}",
      stTaskId.pcData, stOutFile.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc04",
                                  "dao_backfill", stArgs.pcData, &pstOut, &stErr),
           "TC-080-04(pos/D80-R1): range backfill with disjoint not_applicable succeeds");
  dao_json_free(pstOut);

  {
    dao_record_store_st stStore;
    dao_event_list_st stEvs;
    dao_load_report_st stLRep;
    dao_state_st stSt;
    dao_sb_st stRecDir;
    const dao_task_st *pstLoaded = NULL;
    size_t uC = 0u;
    bool_t bFoundDao = DM_FALSE;

    dao_sb_init(&stRecDir);
    (void)dao_plat_path_join(&stRecDir, stRepo.pcData, "yong/demo-flow/data/records");
    (void)dao_records_store_init(stRecDir.pcData, "dev", &stStore);
    W3_CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stLRep, &stErr),
             "TC-080-04: load records after range backfill");
    dao_state_fold(&stEvs, &stSt);
    pstLoaded = dao_state_find_task(&stSt, stTaskId.pcData);
    W3_CHECK((NULL != pstLoaded) && (DM_TRUE == pstLoaded->bHasBackfill),
             "TC-080-04: folded task has backfill");
    if (NULL != pstLoaded)
    {
      for (uC = 0u; uC < pstLoaded->stBackfill.uChecklistLen; uC++)
      {
        if (0 == strcmp(pstLoaded->stBackfill.pstChecklist[uC].pcCardId, "dao-demo-open"))
        {
          bFoundDao = DM_TRUE;
          W3_CHECK(2u == pstLoaded->stBackfill.pstChecklist[uC].uLen,
                   "TC-080-04(D80-R1): folded '1-2' has uLen==2");
        }
      }
    }
    W3_CHECK(DM_TRUE == bFoundDao, "TC-080-04: found dao-demo-open in folded checklist");
    dao_state_free(&stSt);
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stLRep);
    dao_records_store_free(&stStore);
    dao_sb_free(&stRecDir);
  }

  dao_sb_free(&stTaskId);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_sb_free(&stRepo);
  return;
}

/* ==========================================================================
 * TC-080-05 (M3.3): require_design_review_stages + lane + problems[] 聚类/扣分
 * ========================================================================== */
static void test_tc05_design_review_and_problems(void)
{
  dao_sb_st stRepo;
  dao_sb_st stOutFile;
  dao_sb_st stRptFile;
  dao_sb_st stEmptyFile;
  dao_sb_st stArgs;
  dao_sb_st stTask1;
  dao_sb_st stPassRev;
  dao_sb_st stFailRev;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;

  dao_sb_init(&stRepo);
  dao_sb_init(&stOutFile);
  dao_sb_init(&stRptFile);
  dao_sb_init(&stEmptyFile);
  dao_sb_init(&stArgs);
  dao_sb_init(&stTask1);
  dao_sb_init(&stPassRev);
  dao_sb_init(&stFailRev);
  w3__make_tmp_dir("tc05_repo", &stRepo);
  w3__setup_v5_repo(stRepo.pcData,
                    "require_design_review_stages = [\"U2\"]\n"
                    "require_structured_problem_on_fail = true\n");
  w3__write_file(stRepo.pcData, "out.txt", "ok\n");
  w3__write_file(stRepo.pcData, "qa_report.md", "# Gate 1 PASS\n");
  w3__write_file(stRepo.pcData, "empty_report.md", "");
  (void)dao_plat_path_join(&stOutFile, stRepo.pcData, "out.txt");
  (void)dao_plat_path_join(&stRptFile, stRepo.pcData, "qa_report.md");
  (void)dao_plat_path_join(&stEmptyFile, stRepo.pcData, "empty_report.md");

  /* 反向 1 (D80-P2-3)：scale=large + lane=light -> 硬拒 DAO_ERR_ARGS */
  W3_CHECK(DAO_ERR_ARGS == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05",
                                    "dao_start_task",
                                    "{\"episode\":\"E1\",\"subtask\":\"S1\",\"goal\":\"g1\","
                                    "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U2\","
                                    "\"scale\":\"large\",\"lane\":\"light\"}",
                                    &pstOut, &stErr),
           "TC-080-05(neg/D80-P2-3): scale=large + lane=light rejected with DAO_ERR_ARGS");
  dao_json_free(pstOut);

  /* 反向 2：U2 缺 ref / 传 "ok" / 传空文件 -> 硬拒 DESIGN_REVIEW_REF_REQUIRED */
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05",
                                    "dao_start_task",
                                    "{\"episode\":\"E1\",\"subtask\":\"S1\",\"goal\":\"g1\","
                                    "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U2\","
                                    "\"design_review_ref\":\"ok\"}",
                                    &pstOut, &stErr),
           "TC-080-05(neg): literal 'ok' design_review_ref rejected");
  W3_CHECK(NULL != strstr(stErr.acMessage, "DESIGN_REVIEW_REF_REQUIRED"),
           "TC-080-05(neg): error includes DESIGN_REVIEW_REF_REQUIRED");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"E1\",\"subtask\":\"S1\",\"goal\":\"g1\","
                       "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U2\","
                       "\"design_review_ref\":\"%s\"}",
                       stEmptyFile.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05",
                                    "dao_start_task", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(neg): empty report file rejected");
  dao_json_free(pstOut);

  /* 正向 1：scale=small 与 lane=light 均豁免 */
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05-sm",
                                  "dao_start_task",
                                  "{\"episode\":\"E1\",\"subtask\":\"S1\",\"goal\":\"g1\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U2\","
                                  "\"scale\":\"small\"}",
                                  &pstOut, &stErr),
           "TC-080-05(pos): scale=small exempt from design_review_ref");
  dao_json_free(pstOut);

  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05-lt",
                                  "dao_start_task",
                                  "{\"episode\":\"E1\",\"subtask\":\"S2\",\"goal\":\"g2\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U2\","
                                  "\"lane\":\"light\"}",
                                  &pstOut, &stErr),
           "TC-080-05(pos): lane=light exempt from design_review_ref");
  dao_json_free(pstOut);

  /* 正向 2：传真实非空审阅报告文件放行，跑通交账并供 rework_of 继承与 review 测试 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"E2\",\"subtask\":\"S3\",\"goal\":\"g3\","
                       "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U2\","
                       "\"design_review_ref\":\"%s\"}",
                       stRptFile.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05",
                                  "dao_start_task", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(pos): valid non-empty report file passes gate");
  dao_sb_clear(&stTask1);
  (void)dao_sb_append(&stTask1, dao_st_jstr(pstOut, "task"));
  dao_json_free(pstOut);

  /* 选卡并交账 stTask1 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"fa-demo-strict\","
                       "\"shu-demo-card\"],\"reason\":\"test\"}",
                       stTask1.pcData);
  (void)w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05", "dao_select_chain",
                 stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
      "\"effect\":5,\"outputs\":[\"%s\"],"
      "\"checklist\":{\"dao-demo-open\":\"1-3\",\"fa-demo-strict\":\"1-3\",\"shu-demo-card\":\"1-2\"},"
      "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"},\"coverage\":\"1/1\",\"tier\":\"L3\","
      "\"doubles\":\"none\"}",
      stTask1.pcData, stOutFile.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05",
                                  "dao_finish", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05: finish task1");
  dao_json_free(pstOut);

  /* 反向 3：require_structured_problem_on_fail=true 时 pass=false 仅传 note -> 硬拦 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\","
                       "\"note\":\"just text\"}",
                       stTask1.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_QC, "qa-tc05",
                                    "dao_review", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(neg): failed review without structured problem rejected");
  W3_CHECK(NULL != strstr(stErr.acMessage, "STRUCTURED_PROBLEM_REQUIRED"),
           "TC-080-05(neg): error includes STRUCTURED_PROBLEM_REQUIRED");
  dao_json_free(pstOut);

  /* 反向 3b (DAO-127)：有 phenomenon+reason 但缺 level/answers -> 硬拦 STRUCTURED_PROBLEM_REQUIRED */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,"
      "\"note\":\"missing level\",\"problems\":["
      "{\"phenomenon\":\"p1-fa\",\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\","
      "\"card\":\"fa-demo-strict\",\"problem_type\":\"strict-prob\"}]}",
      stTask1.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_QC, "qa-tc05",
                                    "dao_review", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(neg-no-level): phenomenon+reason without level/answers rejected");
  W3_CHECK(NULL != strstr(stErr.acMessage, "STRUCTURED_PROBLEM_REQUIRED"),
           "TC-080-05(neg-no-level): error includes STRUCTURED_PROBLEM_REQUIRED");
  dao_json_free(pstOut);

  /* 反向 3c (DAO-127)：problems[] 部分缺 level -> 100% 全条目强检硬拦 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,"
      "\"note\":\"partial level\",\"problems\":["
      "{\"phenomenon\":\"p1-fa\",\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\","
      "\"level\":\"P1\",\"card\":\"fa-demo-strict\"},"
      "{\"phenomenon\":\"p2-shu\",\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\","
      "\"card\":\"shu-demo-card\"}]}",
      stTask1.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_QC, "qa-tc05",
                                    "dao_review", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(neg-partial-array): second item missing level rejected");
  W3_CHECK(NULL != strstr(stErr.acMessage, "STRUCTURED_PROBLEM_REQUIRED"),
           "TC-080-05(neg-partial-array): error includes STRUCTURED_PROBLEM_REQUIRED");
  dao_json_free(pstOut);

  /* 反向 3d (DAO-127)：非法 level 拼写（P3 / high）-> 硬拦 DAO_ERR_ARGS */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,"
      "\"note\":\"bad level P3\",\"problems\":["
      "{\"phenomenon\":\"p1-fa\",\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\","
      "\"level\":\"P3\",\"card\":\"fa-demo-strict\"}]}",
      stTask1.pcData);
  W3_CHECK(DAO_ERR_ARGS == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_QC, "qa-tc05",
                                    "dao_review", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(neg-invalid-level): level=P3 rejected with DAO_ERR_ARGS");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,"
      "\"note\":\"bad level high\",\"problems\":["
      "{\"phenomenon\":\"p1-fa\",\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\","
      "\"level\":\"high\",\"card\":\"fa-demo-strict\"}]}",
      stTask1.pcData);
  W3_CHECK(DAO_ERR_ARGS == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_QC, "qa-tc05",
                                    "dao_review", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(neg-invalid-level): ambiguous level=high rejected with DAO_ERR_ARGS");
  dao_json_free(pstOut);

  /* 反向 3e (DAO-127)：block_p2_only_fail=true 时纯 P2 退回硬拦 P2_SHOULD_PASS_AND_LOG，通过+P2 放行 */
  {
    dao_sb_st stP2Repo;
    dao_sb_st stP2OutFile;
    dao_sb_st stP2Task;
    dao_sb_init(&stP2Repo);
    dao_sb_init(&stP2OutFile);
    dao_sb_init(&stP2Task);
    w3__make_tmp_dir("tc05_p2", &stP2Repo);
    w3__setup_v5_repo(stP2Repo.pcData,
                      "require_structured_problem_on_fail = true\n"
                      "block_p2_only_fail = true\n");
    w3__write_file(stP2Repo.pcData, "out.txt", "ok\n");
    (void)dao_plat_path_join(&stP2OutFile, stP2Repo.pcData, "out.txt");
    W3_CHECK(DAO_ERR_OK == w3__call(stP2Repo.pcData, "demo-flow", DAO_ROLE_POST, "dev-p2",
                                    "dao_start_task",
                                    "{\"episode\":\"EP2\",\"subtask\":\"S1\",\"goal\":\"g1\","
                                    "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
                                    &pstOut, &stErr),
             "TC-080-05(neg-p2-only): start task ok");
    (void)dao_sb_append(&stP2Task, dao_st_jstr(pstOut, "task"));
    dao_json_free(pstOut);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"cards\":[\"dao-demo-open\",\"fa-demo-strict\","
                         "\"shu-demo-card\"],\"reason\":\"test\"}",
                         stP2Task.pcData);
    (void)w3__call(stP2Repo.pcData, "demo-flow", DAO_ROLE_POST, "dev-p2", "dao_select_chain",
                   stArgs.pcData, &pstOut, &stErr);
    dao_json_free(pstOut);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"result\":\"ok\","
        "\"effect\":5,\"outputs\":[\"%s\"],"
        "\"checklist\":{\"dao-demo-open\":\"1-3\",\"fa-demo-strict\":\"1-3\","
        "\"shu-demo-card\":\"1-2\"},"
        "\"gate_evidence\":{\"G-strict-demo\":\"ok exit=0\"},\"coverage\":\"1/1\","
        "\"tier\":\"L3\",\"doubles\":\"none\"}",
        stP2Task.pcData, stP2OutFile.pcData);
    W3_CHECK(DAO_ERR_OK == w3__call(stP2Repo.pcData, "demo-flow", DAO_ROLE_POST, "dev-p2",
                                    "dao_finish", stArgs.pcData, &pstOut, &stErr),
             "TC-080-05(neg-p2-only): finish task ok");
    dao_json_free(pstOut);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":4,"
        "\"note\":\"only p2\",\"problems\":["
        "{\"phenomenon\":\"minor nit\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
        "\"level\":\"P2\",\"card\":\"shu-demo-card\"}]}",
        stP2Task.pcData);
    W3_CHECK(DAO_ERR_GATE == w3__call(stP2Repo.pcData, "demo-flow", DAO_ROLE_QC, "qa-p2",
                                      "dao_review", stArgs.pcData, &pstOut, &stErr),
             "TC-080-05(neg-p2-only): pure P2 fail blocked when block_p2_only_fail=true");
    W3_CHECK(NULL != strstr(stErr.acMessage, "P2_SHOULD_PASS_AND_LOG"),
             "TC-080-05(neg-p2-only): error includes P2_SHOULD_PASS_AND_LOG");
    dao_json_free(pstOut);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,"
        "\"note\":\"pass with p2\",\"problems\":["
        "{\"phenomenon\":\"minor nit\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
        "\"level\":\"P2\",\"card\":\"shu-demo-card\"}]}",
        stP2Task.pcData);
    W3_CHECK(DAO_ERR_OK == w3__call(stP2Repo.pcData, "demo-flow", DAO_ROLE_QC, "qa-p2",
                                    "dao_review", stArgs.pcData, &pstOut, &stErr),
             "TC-080-05(neg-p2-only): pass=true with P2 problem succeeds and logs");
    dao_json_free(pstOut);
    (void)dm_fs_rm_rf(stP2Repo.pcData);
    dao_sb_free(&stP2Task);
    dao_sb_free(&stP2OutFile);
    dao_sb_free(&stP2Repo);
  }

  /* 正向 3 (D80-R2)：传 problems[] 含 2 条结构化问题（分别归因 fa-demo-strict 与 shu-demo-card，均带 level=P1） */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,"
      "\"note\":\"two issues\",\"problems\":["
      "{\"phenomenon\":\"p1-fa\",\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\","
      "\"level\":\"P1\",\"card\":\"fa-demo-strict\",\"problem_type\":\"strict-prob\"},"
      "{\"phenomenon\":\"p2-shu\",\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\","
      "\"level\":\"P1\",\"card\":\"shu-demo-card\",\"problem_type\":\"shu-prob\"}"
      "]}",
      stTask1.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_QC, "qa-tc05", "dao_review",
                                  stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(pos/D80-R2): review with problems[p1,p2] succeeds");
  dao_sb_clear(&stFailRev);
  (void)dao_sb_append(&stFailRev, dao_st_jstr(pstOut, "review"));
  dao_json_free(pstOut);

  /* 验证 dao_prob_compute 对 p2 (shu-demo-card) 计入复发聚类，且 dao_score 对其真实扣分 */
  {
    dao_config_st stCfg;
    dao_lib_st stLib;
    dao_record_store_st stStore;
    dao_event_list_st stEvs;
    dao_load_report_st stLRep;
    dao_state_st stSt;
    dao_problem_list_st stProbs;
    dao_scores_st stSc;
    dao_sb_st stRecDir;
    const dao_card_score_st *pstShuSc = NULL;
    size_t uI = 0u;
    bool_t bFoundP2Cluster = DM_FALSE;

    dao_sb_init(&stRecDir);
    (void)dao_plat_path_join(&stRecDir, stRepo.pcData, "yong/demo-flow/data/records");
    (void)dao_config_load(stRepo.pcData, "demo-flow", &stCfg, &stErr);
    (void)dao_lib_load(stRepo.pcData, "demo-flow", &stLib, &stErr);
    (void)dao_records_store_init(stRecDir.pcData, "dev", &stStore);
    (void)dao_records_load(&stStore, &stEvs, &stLRep, &stErr);
    dao_state_fold(&stEvs, &stSt);

    W3_CHECK(stSt.uReviewsLen == 1u, "TC-080-05(D80-R2): 1 review folded");
    if (stSt.uReviewsLen >= 1u)
    {
      W3_CHECK(1u == stSt.pstReviews[0].uExtraProblemsLen,
               "TC-080-05(D80-R2): pstExtraProblems folded with len==1");
    }
    dao_prob_compute(&stLib, &stSt, &stCfg, &stProbs);
    for (uI = 0u; uI < stProbs.uLen; uI++)
    {
      if ((NULL != stProbs.pstItems[uI].pcCard) &&
          (0 == strcmp(stProbs.pstItems[uI].pcCard, "shu-demo-card")))
      {
        bFoundP2Cluster = DM_TRUE;
      }
    }
    W3_CHECK(DM_TRUE == bFoundP2Cluster,
             "TC-080-05(D80-R2): problems[1] (shu-demo-card) enters dao_prob_compute clustering");

    (void)dao_score_compute(&stLib, &stSt, &stCfg, &stSc);
    pstShuSc = dao_scores_find(&stSc, "shu-demo-card");
    W3_CHECK((NULL != pstShuSc) && (DM_TRUE == pstShuSc->bRated) && (pstShuSc->dScore < 75.0),
             "TC-080-05(D80-R2): problems[1] (shu-demo-card) penalized in dao_score_compute");

    dao_scores_free(&stSc);
    dao_prob_list_free(&stProbs);
    dao_state_free(&stSt);
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stLRep);
    dao_records_store_free(&stStore);
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
    dao_sb_free(&stRecDir);
  }

  /* 反向 4：传 bPass==false 的 R-* 作为 design_review_ref -> 硬拒 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"E3\",\"subtask\":\"S4\",\"goal\":\"g4\","
                       "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U2\","
                       "\"design_review_ref\":\"%s\"}",
                       stFailRev.pcData);
  W3_CHECK(DAO_ERR_GATE == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05",
                                    "dao_start_task", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(neg): failed R-* rejected as design_review_ref");
  dao_json_free(pstOut);

  /* 正向 4：pass=true && rating=4 无结构化问题 -> 不硬拦，返 structured_problem_hint */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\","
                       "\"rating\":4,\"note\":\"minor p2\"}",
                       stTask1.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_QC, "qa-tc05", "dao_review",
                                  stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(pos): pass=true rating=4 never hard-blocked");
  W3_CHECK(NULL != dao_st_jstr(pstOut, "structured_problem_hint"),
           "TC-080-05(pos): pass=true rating<5 returns structured_problem_hint");
  dao_sb_clear(&stPassRev);
  (void)dao_sb_append(&stPassRev, dao_st_jstr(pstOut, "review"));
  dao_json_free(pstOut);

  /* 正向 5：传 pass=true 的 R-* 与 rework_of 继承均放行 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"E3\",\"subtask\":\"S5\",\"goal\":\"g5\","
                       "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U2\","
                       "\"design_review_ref\":\"%s\"}",
                       stPassRev.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05",
                                  "dao_start_task", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(pos): passing R-* accepted as design_review_ref");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"E2\",\"subtask\":\"S3-rw\",\"goal\":\"rework\","
                       "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U2\","
                       "\"rework_of\":\"%s\"}",
                       stTask1.pcData);
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "dev-tc05-rw",
                                  "dao_start_task", stArgs.pcData, &pstOut, &stErr),
           "TC-080-05(pos): rework_of inherits parent design_review_ref");
  dao_json_free(pstOut);

  dao_sb_free(&stFailRev);
  dao_sb_free(&stPassRev);
  dao_sb_free(&stTask1);
  dao_sb_free(&stArgs);
  dao_sb_free(&stEmptyFile);
  dao_sb_free(&stRptFile);
  dao_sb_free(&stOutFile);
  dao_sb_free(&stRepo);
  return;
}

/* ==========================================================================
 * TC-080-06 (M3.4): dao doctor cross_host_records 纯本地只读提醒
 * ========================================================================== */
static void test_tc06_doctor_cross_host(void)
{
  dao_sb_st stRepo;
  dao_sb_st stPeerFile;
  dao_sb_st stOutJson;
  bool_t bHealthy = DM_FALSE;

  dao_sb_init(&stRepo);
  dao_sb_init(&stPeerFile);
  dao_sb_init(&stOutJson);
  w3__make_tmp_dir("tc06_repo", &stRepo);
  w3__setup_v5_repo(stRepo.pcData, NULL);
  w3__write_file(stRepo.pcData, "ti/data/records/devhost_peer.jsonl", "{}\n");
  (void)dao_plat_path_join(&stPeerFile, stRepo.pcData, "ti/data/records/devhost_peer.jsonl");

  /* 新鲜外机文件 -> ok */
  W3_CHECK(DAO_ERR_OK ==
               dao_doctor_run(stRepo.pcData, "ti", "/usr/bin/true", &stOutJson, &bHealthy),
           "TC-080-06: doctor_run fresh peer succeeded");
  W3_CHECK(NULL != strstr(stOutJson.pcData, "\"cross_host_records\""),
           "TC-080-06: doctor output includes cross_host_records");
  W3_CHECK(NULL != strstr(stOutJson.pcData, "all fresh (<=7d)"),
           "TC-080-06: fresh peer reported as ok/fresh");

  /* 将外机文件 mtime 拨回 2020 年 (>7d) -> warn + dao sync 建议命令 */
  W3_CHECK(DM_TRUE == w3__set_mtime_2020(stPeerFile.pcData), "TC-080-06: set stale mtime");
  dao_sb_clear(&stOutJson);
  W3_CHECK(DAO_ERR_OK ==
               dao_doctor_run(stRepo.pcData, "ti", "/usr/bin/true", &stOutJson, &bHealthy),
           "TC-080-06: doctor_run stale peer succeeded");
  W3_CHECK(NULL != strstr(stOutJson.pcData, "stale_peer_records=1"),
           "TC-080-06: stale peer (>7d) triggers warn detail");
  W3_CHECK(NULL != strstr(stOutJson.pcData, "sync --from"),
           "TC-080-06: stale peer reminder includes dao sync command");

  dao_sb_free(&stOutJson);
  dao_sb_free(&stPeerFile);
  dao_sb_free(&stRepo);
  return;
}

/* ==========================================================================
 * TC-083 (DAO-083 W0): ISSUE-01 (5 sites) + ISSUE-02 (fail-closed + doctor)
 * ========================================================================== */
static void test_tc07_dao083_engine_fixes(void)
{
  dao_sb_st stRepo;
  dao_sb_st stLegRepo;
  dao_sb_st stOrphanDir;
  dao_sb_st stArgs;
  dao_sb_st stOutJson;
  dao_sb_st stTaskId;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  bool_t bHealthy = DM_FALSE;

  dao_sb_init(&stRepo);
  dao_sb_init(&stLegRepo);
  dao_sb_init(&stOrphanDir);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOutJson);
  dao_sb_init(&stTaskId);

  w3__make_tmp_dir("tc07_v5", &stRepo);
  w3__setup_v5_repo(stRepo.pcData, NULL);
  w3__write_file(stRepo.pcData, "ti/dao/public/dao-ti-01.md",
                 "---\n"
                 "id: dao-ti-01\n"
                 "layer: 道\n"
                 "mode: 固定\n"
                 "title: Ti Core Dao Card\n"
                 "parent: []\n"
                 "uses: []\n"
                 "use_when: framework governance and ti upgrades\n"
                 "not_when: never\n"
                 "problem_types: [\"ti-prob\"]\n"
                 "preconditions:\n"
                 "  - ready for ti work\n"
                 "lifecycle: 在用\n"
                 "version: 1\n"
                 "---\n"
                 "# dao-ti-01\n\n"
                 "## 原则\n1. ti core rule\n\n"
                 "## 执行清单\n1. verify ti rule\n\n"
                 "## AI 做不到的\nnone\n\n"
                 "## 做法\nfollow ti\n\n"
                 "## 做到什么算好\ngreen\n\n"
                 "## 为什么成立\nvalid\n\n"
                 "## 什么现象说明它可能错了\nred\n\n"
                 "## 来源与继承\nroot\n");
  (void)dao_plat_path_join(&stOrphanDir, stRepo.pcData, "data/records");

  /* 1. --flow ti omit domain -> domain="体", candidates contains dao-ti-01, select-chain passes */
  W3_CHECK(DAO_ERR_OK ==
               w3__call(stRepo.pcData, "ti", DAO_ROLE_POST, "体·开发", "dao_start_task",
                        "{\"episode\":\"DAO-083\",\"subtask\":\"ti-default-dom\","
                        "\"goal\":\"ti core governance\",\"kind\":\"固定\"}",
                        &pstOut, &stErr),
           "TC-083-1: --flow ti omit domain start-task succeeds");
  if (NULL != pstOut)
  {
    const dao_json_st *pstCands = dao_json_obj_get(pstOut, "candidates");
    bool_t bFoundTi01 = DM_FALSE;
    size_t uCi = 0u;
    dao_sb_clear(&stTaskId);
    (void)dao_sb_append(&stTaskId, w3__jstr(pstOut, "task"));
    if ((NULL != pstCands) && (DAO_JSON_ARR == pstCands->eType))
    {
      for (uCi = 0u; uCi < pstCands->u.stArr.uLen; uCi++)
      {
        const dao_json_st *pstC = pstCands->u.stArr.ppstItems[uCi];
        if ((NULL != pstC) && (0 == strcmp(w3__jstr(pstC, "id"), "dao-ti-01")))
        {
          bFoundTi01 = DM_TRUE;
        }
      }
    }
    W3_CHECK(DM_TRUE == bFoundTi01,
             "TC-083-1: --flow ti start-task candidates includes dao-ti-01 (L2072 fix)");
    dao_json_free(pstOut);
    pstOut = NULL;

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", stTaskId.pcData);
    W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "ti", DAO_ROLE_DIRECTOR, "总监", "dao_status",
                                    stArgs.pcData, &pstOut, &stErr),
             "TC-083-1: status query for ti task ok");
    if (NULL != pstOut)
    {
      W3_CHECK(0 == strcmp(w3__jstr(pstOut, "domain"), "\xe4\xbd\x93"),
               "TC-083-1: persisted task domain defaults to 体 (L1962 fix)");
      dao_json_free(pstOut);
      pstOut = NULL;
    }

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"cards\":[\"dao-ti-01\"],\"reason\":\"ti chain ok\"}",
                         stTaskId.pcData);
    W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "ti", DAO_ROLE_POST, "体·开发",
                                    "dao_select_chain", stArgs.pcData, &pstOut, &stErr),
             "TC-083-1: select-chain dao-ti-01 succeeds without domain mismatch");
    dao_json_free(pstOut);
    pstOut = NULL;
  }

  /* 2. explicit domain="用" on --flow ti NOT overridden; business flow omit domain stays "用" */
  W3_CHECK(DAO_ERR_OK ==
               w3__call(stRepo.pcData, "ti", DAO_ROLE_POST, "体·开发2", "dao_start_task",
                        "{\"episode\":\"DAO-083\",\"subtask\":\"ti-explicit-yong\","
                        "\"goal\":\"explicit domain\",\"kind\":\"固定\",\"domain\":\"用\"}",
                        &pstOut, &stErr),
           "TC-083-2: --flow ti explicit domain=用 start-task ok");
  if (NULL != pstOut)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", w3__jstr(pstOut, "task"));
    dao_json_free(pstOut);
    pstOut = NULL;
    W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "ti", DAO_ROLE_DIRECTOR, "总监", "dao_status",
                                    stArgs.pcData, &pstOut, &stErr),
             "TC-083-2: status explicit domain=用 ok");
    if (NULL != pstOut)
    {
      W3_CHECK(0 == strcmp(w3__jstr(pstOut, "domain"), "\xe7\x94\xa8"),
               "TC-083-2: explicit domain=用 on --flow ti is preserved");
      dao_json_free(pstOut);
      pstOut = NULL;
    }
  }
  W3_CHECK(DAO_ERR_OK ==
               w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_POST, "开发", "dao_start_task",
                        "{\"episode\":\"DAO-083\",\"subtask\":\"biz-default-yong\","
                        "\"goal\":\"biz default\",\"kind\":\"固定\"}",
                        &pstOut, &stErr),
           "TC-083-2: business flow omit domain start-task ok");
  if (NULL != pstOut)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", w3__jstr(pstOut, "task"));
    dao_json_free(pstOut);
    pstOut = NULL;
    W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "demo-flow", DAO_ROLE_DIRECTOR, "总监",
                                    "dao_status", stArgs.pcData, &pstOut, &stErr),
             "TC-083-2: status business flow ok");
    if (NULL != pstOut)
    {
      W3_CHECK(0 == strcmp(w3__jstr(pstOut, "domain"), "\xe7\x94\xa8"),
               "TC-083-2: business flow omit domain remains 用");
      dao_json_free(pstOut);
      pstOut = NULL;
    }
  }

  /* 3. --flow ti omit domain on dao_draft & dao_request_card defaults to "体" (L1564/L1992/L471) */
  {
    const char *pcDraftArgs =
        "{\"kind\":\"新卡\",\"visibility\":\"public\",\"what\":\"体层默认域草稿回归\","
        "\"root_cause\":\"实证回归根因\",\"observe\":\"观察默认域落盘\","
        "\"content\":\"---\\nid: fa-ti-reg83\\nlayer: 法\\nmode: 固定\\n"
        "title: Reg83 Ti Fa\\nparent: [dao-ti-01]\\nuses: []\\n"
        "use_when: testing ti default domain\\nnot_when: never\\n"
        "problem_types: [\\\"ti-prob\\\"]\\npreconditions:\\n  - ready\\n"
        "lifecycle: 在用\\nversion: 1\\n---\\n# fa-ti-reg83\\n\\n"
        "## 原则\\n1. rule\\n\\n## 执行清单\\n1. check\\n\\n"
        "## AI 做不到的\\nnone\\n\\n## 做法\\ndo\\n\\n"
        "## 做到什么算好\\nok\\n\\n## 为什么成立\\nyes\\n\\n"
        "## 什么现象说明它可能错了\\nno\\n\\n## 来源与继承\\nunder dao-ti-01\\n\"}";
    W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "ti", DAO_ROLE_POST, "体·开发", "dao_draft",
                                    pcDraftArgs, &pstOut, &stErr),
             "TC-083-3: --flow ti omit domain dao_draft validates against ti/ and succeeds");
    dao_json_free(pstOut);
    pstOut = NULL;

    W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, "ti", DAO_ROLE_DIRECTOR, "总监", "dao_drafts",
                                    "{}", &pstOut, &stErr),
             "TC-083-3: dao_drafts query ok");
    if (NULL != pstOut)
    {
      const dao_json_st *pstArr = dao_json_obj_get(pstOut, "drafts");
      bool_t bHasTiDom = DM_FALSE;
      size_t uDi = 0u;
      if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType))
      {
        for (uDi = 0u; uDi < pstArr->u.stArr.uLen; uDi++)
        {
          if (0 == strcmp(w3__jstr(pstArr->u.stArr.ppstItems[uDi], "domain"), "\xe4\xbd\x93"))
          {
            bHasTiDom = DM_TRUE;
          }
        }
      }
      W3_CHECK(DM_TRUE == bHasTiDom,
               "TC-083-3: --flow ti dao_draft persists domain=体 (L1564+L1992 fix)");
      dao_json_free(pstOut);
      pstOut = NULL;
    }

    {
      dao_ctx_st *pstTiUserCtx = NULL;
      dao_actor_st stVerUser;
      dao_call_req_st stUReq;
      dao_sb_st stUOut;
      dao_err_clear(&stErr);
      W3_CHECK(DAO_ERR_OK == dao_ctx_open(stRepo.pcData, "ti", &pstTiUserCtx, &stErr),
               "TC-083-3: open ti ctx for verified user ok");
      if (NULL != pstTiUserCtx)
      {
        memset(&stVerUser, 0, sizeof(stVerUser));
        stVerUser.eRole = DAO_ROLE_USER;
        stVerUser.pcName = "用户";
        stVerUser.pcPlatform = "cli";
        stVerUser.bVerified = DM_TRUE;
        memset(&stUReq, 0, sizeof(stUReq));
        stUReq.pstCtx = pstTiUserCtx;
        stUReq.pstActor = &stVerUser;
        stUReq.pcTool = "dao_request_card";
        stUReq.pcArgsJson = "{\"layer\":\"法\",\"title\":\"体层缺卡默认域回归\"}";
        dao_sb_init(&stUOut);
        W3_CHECK(DAO_ERR_OK == dao_call(&stUReq, &stUOut, &stErr),
                 "TC-083-3: --flow ti omit domain dao_request_card succeeds");
        dao_sb_free(&stUOut);
        dao_ctx_free(pstTiUserCtx);
      }
    }

    {
      dao_sb_st stTiRecDir;
      dao_record_store_st stRecStore;
      dao_event_list_st stEvs;
      dao_load_report_st stLRep;
      dao_state_st stFolded;
      bool_t bHasTiNote = DM_FALSE;
      size_t uGi = 0u;
      dao_sb_init(&stTiRecDir);
      (void)dao_plat_path_join(&stTiRecDir, stRepo.pcData, "ti/data/records");
      dao_err_clear(&stErr);
      if (DAO_ERR_OK == dao_records_store_init(stTiRecDir.pcData, "test", &stRecStore))
      {
        if (DAO_ERR_OK == dao_records_load(&stRecStore, &stEvs, &stLRep, &stErr))
        {
          memset(&stFolded, 0, sizeof(stFolded));
          if (DAO_ERR_OK == dao_state_fold(&stEvs, &stFolded))
          {
            for (uGi = 0u; uGi < stFolded.uGapsLen; uGi++)
            {
              if ((DM_TRUE == dao_userops_is_request(stFolded.pstGaps[uGi].pcId)) &&
                  (NULL != stFolded.pstGaps[uGi].pcNote) &&
                  (0 == strcmp(stFolded.pstGaps[uGi].pcNote, "\xe4\xbd\x93")))
              {
                bHasTiNote = DM_TRUE;
              }
            }
            dao_state_free(&stFolded);
          }
          dao_event_list_free(&stEvs);
          dao_load_report_free(&stLRep);
        }
        dao_records_store_free(&stRecStore);
      }
      dao_sb_free(&stTiRecDir);
      W3_CHECK(DM_TRUE == bHasTiNote,
               "TC-083-3: --flow ti dao_request_card defaults note=体 (L471 fix)");
    }
  }

  /* 4. v5 omit --flow rejects start-task, report-gap, and all 4 task-scoped browse tools */
  W3_CHECK(DAO_ERR_ARGS ==
               w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_start_task",
                        "{\"episode\":\"E\",\"subtask\":\"S\",\"goal\":\"G\",\"kind\":\"固定\"}",
                        &pstOut, &stErr),
           "TC-083-4: v5 omit --flow rejects dao_start_task");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_ARGS ==
               w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_report_gap",
                        "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-01\",\"step\":\"s1\","
                        "\"note\":\"n1\",\"evidence\":\"e1\",\"boundary\":\"ti\"}",
                        &pstOut, &stErr),
           "TC-083-4: v5 omit --flow rejects dao_report_gap");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_ARGS == w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_view",
                                    "{\"id\":\"dao-ti-01\",\"task\":\"T01\"}", &pstOut, &stErr),
           "TC-083-4: v5 omit --flow rejects task-scoped dao_view");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_ARGS == w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_search",
                                    "{\"query\":\"ti\",\"task\":\"T01\"}", &pstOut, &stErr),
           "TC-083-4: v5 omit --flow rejects task-scoped dao_search");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_ARGS ==
               w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_compare",
                        "{\"ids\":[\"dao-ti-01\"],\"task\":\"T01\"}", &pstOut, &stErr),
           "TC-083-4: v5 omit --flow rejects task-scoped dao_compare");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_ARGS == w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_preview",
                                    "{\"id\":\"dao-ti-01\",\"task\":\"T01\"}", &pstOut, &stErr),
           "TC-083-4: v5 omit --flow rejects task-scoped dao_preview");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DM_FALSE == dao_plat_path_exists(stOrphanDir.pcData),
           "TC-083-4: rejected calls create NO orphan <root>/data/records/");

  /* 5. v5 omit --flow dao_resolve_gap refusal MUST NOT create orphan <root>/data/records/ */
  W3_CHECK(DAO_ERR_PERMISSION ==
               w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_resolve_gap",
                        "{\"gap\":\"G-none\",\"resolution\":\"不采纳\",\"reason\":\"无权拒答\"}",
                        &pstOut, &stErr),
           "TC-083-5: v5 omit --flow dao_resolve_gap permission refusal returns PERMISSION");
  dao_json_free(pstOut);
  pstOut = NULL;
  W3_CHECK(DAO_ERR_GATE ==
               w3__call(stRepo.pcData, NULL, DAO_ROLE_DIRECTOR, "总监", "dao_resolve_gap",
                        "{\"gap\":\"G-none\",\"resolution\":\"不采纳\",\"reason\":\"   \"}",
                        &pstOut, &stErr),
           "TC-083-5: v5 omit --flow dao_resolve_gap gate refusal returns GATE");
  dao_json_free(pstOut);
  pstOut = NULL;
  W3_CHECK(DM_FALSE == dao_plat_path_exists(stOrphanDir.pcData),
           "TC-083-5: dao__emit_refused_locked creates NO orphan <root>/data/records/");

  /* 6. v5 omit --flow allows read-only & taskless browse; non-v5 legacy allows mutating */
  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, NULL, DAO_ROLE_DIRECTOR, "总监", "dao_queue",
                                  "{\"all_flows\":true}", &pstOut, &stErr),
           "TC-083-6: v5 omit --flow allows dao_queue(all_flows=true)");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, NULL, DAO_ROLE_DIRECTOR, "总监", "dao_lock_status",
                                  "{}", &pstOut, &stErr),
           "TC-083-6: v5 omit --flow allows dao_lock_status");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, NULL, DAO_ROLE_DIRECTOR, "总监", "dao_cards",
                                  "{}", &pstOut, &stErr),
           "TC-083-6: v5 omit --flow allows dao_cards");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_view",
                                  "{\"id\":\"dao-ti-01\"}", &pstOut, &stErr),
           "TC-083-6: v5 omit --flow allows taskless dao_view");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_search",
                                  "{\"query\":\"ti\"}", &pstOut, &stErr),
           "TC-083-6: v5 omit --flow allows taskless dao_search");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_compare",
                                  "{\"ids\":[\"dao-ti-01\"]}", &pstOut, &stErr),
           "TC-083-6: v5 omit --flow allows taskless dao_compare");
  dao_json_free(pstOut);
  pstOut = NULL;

  W3_CHECK(DAO_ERR_OK == w3__call(stRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_preview",
                                  "{\"id\":\"dao-ti-01\"}", &pstOut, &stErr),
           "TC-083-6: v5 omit --flow allows taskless dao_preview");
  dao_json_free(pstOut);
  pstOut = NULL;

  w3__make_tmp_dir("tc07_legacy", &stLegRepo);
  w3__write_file(stLegRepo.pcData, "config.toml",
                 "[cards]\npreconditions_min = 1\nchecklist_min = 1\n"
                 "[gate]\nrequire_artifacts_stages = []\n"
                 "[session]\nmin_text_chars = 2\n");
  W3_CHECK(DAO_ERR_OK ==
               w3__call(stLegRepo.pcData, NULL, DAO_ROLE_POST, "dev", "dao_start_task",
                        "{\"episode\":\"L1\",\"subtask\":\"legacy-ok\",\"goal\":\"non-v5\","
                        "\"kind\":\"固定\"}",
                        &pstOut, &stErr),
           "TC-083-6: non-v5 legacy repo with pcFlow==NULL still allows dao_start_task");
  dao_json_free(pstOut);
  pstOut = NULL;

  /* 7. dao_doctor_run warns on orphan <root>/data/records/x.jsonl and stays silent when clean */
  dao_sb_clear(&stOutJson);
  W3_CHECK(DAO_ERR_OK == dao_doctor_run(stRepo.pcData, "ti", "/usr/bin/true", &stOutJson, &bHealthy),
           "TC-083-7: doctor_run on clean v5 repo succeeds");
  W3_CHECK(NULL == strstr(stOutJson.pcData, "\"orphan_root_records\""),
           "TC-083-7: clean v5 repo emits NO orphan_root_records warning");

  w3__write_file(stRepo.pcData, "data/records/orphan_x.jsonl", "{}\n");
  dao_sb_clear(&stOutJson);
  W3_CHECK(DAO_ERR_OK == dao_doctor_run(stRepo.pcData, "ti", "/usr/bin/true", &stOutJson, &bHealthy),
           "TC-083-7: doctor_run on v5 repo with orphan jsonl succeeds");
  W3_CHECK((NULL != strstr(stOutJson.pcData, "\"orphan_root_records\"")) &&
               (NULL != strstr(stOutJson.pcData, "\"warn\"")) &&
               (NULL != strstr(stOutJson.pcData, "orphan_root_records=1")),
           "TC-083-7: orphan <root>/data/records/orphan_x.jsonl triggers orphan_root_records warn");

  (void)dm_fs_rm_rf(stLegRepo.pcData);
  (void)dm_fs_rm_rf(stRepo.pcData);
  dao_sb_free(&stTaskId);
  dao_sb_free(&stOutJson);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOrphanDir);
  dao_sb_free(&stLegRepo);
  dao_sb_free(&stRepo);
  return;
}

static void w3__check_slub_zero_leak(void)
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
  W3_CHECK(0u == u64Leaks, "DM SLUB all-tag zero leak");
  return;
}

int main(void)
{
  dao_mem_init();
  w3__unset_probe_env();

  test_tc01_ti_sync();
  test_tc02_output_diff_denoise();
  test_tc03_selected_without_view();
  test_tc04_checklist_and_select_chain();
  test_tc05_design_review_and_problems();
  test_tc06_doctor_cross_host();
  test_tc07_dao083_engine_fixes();
  w3__check_slub_zero_leak();

  printf("test_dao_w3_denoise: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
