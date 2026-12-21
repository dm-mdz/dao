/**
 ******************************************************************************
 * @file    test_code_gate.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   L2 门禁实测（TC-CODE-09 外部门禁调度 + TC-CODE-10 与体层 dao finish 联动闭环）。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* printf / fprintf / snprintf */
#include <string.h> /* strcmp / strncmp / strstr / strlen / memset */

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

static bool_t dc__make_tmp(dm_in const char *pcTag, dm_out dc_sb_st *pstOut)
{
  dc_sb_st stBase;
  uint8 auRand[4];

  dc_sb_init(&stBase);
  if (DC_ERR_OK != dc_plat_tmpdir(&stBase))
  {
    dc_sb_free(&stBase);
    return DM_FALSE;
  }
  (void)dc_plat_random_bytes(auRand, sizeof(auRand));
  dc_sb_clear(pstOut);
  (void)dc_sb_appendf(pstOut, "%s/%s_%02x%02x%02x%02x", stBase.pcData, pcTag,
                      (unsigned int)auRand[0], (unsigned int)auRand[1], (unsigned int)auRand[2],
                      (unsigned int)auRand[3]);
  dc_sb_free(&stBase);
  return (DM_OK == dm_fs_mkdir_p(pstOut->pcData, 0755)) ? DM_TRUE : DM_FALSE;
}

static void dc__write_text(dm_in const char *pcDir, dm_in const char *pcRel,
                           dm_in const char *pcBody)
{
  dc_sb_st stFull;
  char *pcSlash = NULL;

  dc_sb_init(&stFull);
  (void)dc_plat_path_join(&stFull, pcDir, pcRel);
  pcSlash = strrchr(stFull.pcData, '/');
  if (NULL != pcSlash)
  {
    *pcSlash = '\0';
    (void)dm_fs_mkdir_p(stFull.pcData, 0755);
    *pcSlash = '/';
  }
  (void)dm_fs_write_atomic(stFull.pcData, pcBody, strlen(pcBody), 0644);
  dc_sb_free(&stFull);
  return;
}

static bool_t dc__run_cmd(dm_in const char *const *ppcArgv, dm_in uint32 u32TimeoutMs,
                          dm_out dc_spawn_res_st *pstRes)
{
  dc_spawn_cfg_st stCfg;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = ppcArgv[0];
  stCfg.ppcArgv = ppcArgv;
  stCfg.u32TimeoutMs = u32TimeoutMs;
  stCfg.uMaxOutBytes = 65536u;
  return (DM_OK == dc_plat_spawn_sync(&stCfg, pstRes)) ? DM_TRUE : DM_FALSE;
}

/* ==========================================================================
 * TC-CODE-09: 外部门禁调度、64位 sha256 证据、失败退出码 1 与超时强杀防挂死
 * ========================================================================== */

static void test_tc09_gate_verify(dm_in const char *pcBin, dm_in const char *pcTmp)
{
  dc_sb_st stCfgPath;
  dc_sb_st stArtPath;
  dc_sb_st stRepPath;
  dc_sb_st stCfgJson;
  dc_spawn_res_st stRes;
  char acExpectedHex[65];
  char *pcRepRaw = NULL;
  size_t uRepLen = 0u;
  dc_json_st *pstRep = NULL;
  dc_error_st stErr;

  dc_sb_init(&stCfgPath);
  dc_sb_init(&stArtPath);
  dc_sb_init(&stRepPath);
  dc_sb_init(&stCfgJson);
  (void)dc_plat_path_join(&stCfgPath, pcTmp, ".dao-code-gates.json");
  (void)dc_plat_path_join(&stArtPath, pcTmp, "build_artifact.txt");
  (void)dc_plat_path_join(&stRepPath, pcTmp, "verify_report.json");
  dc__write_text(pcTmp, "build_artifact.txt", "deterministic-build-output-v1\n");
  CHECK(DC_ERR_OK == dc_plat_sha256_file_hex(stArtPath.pcData, acExpectedHex),
        "TC-CODE-09: computed expected 64-hex sha256 for artifact");

  /* 1. 合法 .dao-code-gates.json 调度（含 argv 执行与 output_files 指纹 + --report-out 落盘） */
  {
    dc_json_st *pstCfg = dc_json_new_obj();
    dc_json_st *pstGates = dc_json_new_arr();
    dc_json_st *pstG1 = dc_json_new_obj();
    dc_json_st *pstArgv = dc_json_new_arr();
    dc_json_st *pstOuts = dc_json_new_arr();

    (void)dc_json_arr_push(pstArgv, dc_json_new_str(pcBin));
    (void)dc_json_arr_push(pstArgv, dc_json_new_str("--version"));
    dc_jset_str(pstG1, "name", "self-version-check");
    (void)dc_json_obj_set(pstG1, "argv", pstArgv);
    (void)dc_json_arr_push(pstGates, pstG1);
    (void)dc_json_arr_push(pstOuts, dc_json_new_str("build_artifact.txt"));
    dc_jset_str(pstCfg, "cwd", pcTmp);
    (void)dc_json_obj_set(pstCfg, "gates", pstGates);
    (void)dc_json_obj_set(pstCfg, "output_files", pstOuts);
    (void)dc_json_serialize(pstCfg, DM_FALSE, &stCfgJson);
    dc_json_free(pstCfg);
    (void)dm_fs_write_atomic(stCfgPath.pcData, stCfgJson.pcData, stCfgJson.uLen, 0644);
  }
  {
    const char *apcCmd[] = {pcBin,          "--data-dir",     pcTmp,
                            "verify",       "--config",       stCfgPath.pcData,
                            "--report-out", stRepPath.pcData, NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcCmd, 10000u, &stRes), "TC-CODE-09: verify pass CLI spawned");
    CHECK(0 == stRes.i64ExitCode, "TC-CODE-09: verify pass exits 0");
    dc_spawn_res_free(&stRes);
  }
  CHECK(DM_OK == dm_fs_read_file(stRepPath.pcData, 65536u, &pcRepRaw, &uRepLen),
        "TC-CODE-09: report_out atomically written");
  if (NULL != pcRepRaw)
  {
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_json_parse(pcRepRaw, uRepLen, &pstRep, &stErr),
          "TC-CODE-09: report_out is valid JSON");
    dm_free(pcRepRaw);
  }
  if (NULL != pstRep)
  {
    const dc_json_st *pstOuts = dc_json_obj_get(pstRep, "outputs");
    const dc_json_st *pstGates = dc_json_obj_get(pstRep, "gates");
    CHECK(DM_TRUE == dc_jget_bool(pstRep, "pass", DM_FALSE), "TC-CODE-09: report pass==true");
    CHECK(1 == dc_jget_int(pstRep, "passed", 0), "TC-CODE-09: passed==1");
    CHECK(0 == dc_jget_int(pstRep, "failed", -1), "TC-CODE-09: failed==0");
    CHECK((NULL != pstGates) && (1u == pstGates->u.stArr.uLen) &&
              (NULL != strstr(dc_jget_str(pstGates->u.stArr.ppstItems[0], "stdout"), "dao-code")),
          "TC-CODE-09: stdout captured in gate entry");
    if ((NULL != pstOuts) && (1u == pstOuts->u.stArr.uLen))
    {
      const dc_json_st *pstO = pstOuts->u.stArr.ppstItems[0];
      const char *pcSha = dc_jget_str(pstO, "sha256");
      const char *pcSha12 = dc_jget_str(pstO, "sha12");
      CHECK((NULL != pcSha) && (64u == strlen(pcSha)) && (0 == strcmp(pcSha, acExpectedHex)),
            "TC-CODE-09: 64-hex lowercase sha256 matches exactly");
      CHECK((NULL != pcSha12) && (12u == strlen(pcSha12)) &&
                (0 == strncmp(pcSha12, acExpectedHex, 12u)),
            "TC-CODE-09: sha12 matches prefix of sha256");
    }
    else
    {
      CHECK(DM_FALSE, "TC-CODE-09: outputs array has 1 entry");
    }
    dc_json_free(pstRep);
    pstRep = NULL;
  }

  /* 2. 失败命令返回退出码 1 且 pass==false */
  {
    const char *apcFail[] = {pcBin, "--data-dir", pcTmp, "verify", "--cmd", "exit 7", NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcFail, 10000u, &stRes), "TC-CODE-09: failing gate spawned");
    CHECK(1 == stRes.i64ExitCode, "TC-CODE-09: failing gate exits with code 1");
    CHECK((NULL != stRes.stStdout.pcData) &&
              (NULL != strstr(stRes.stStdout.pcData, "\"pass\":false")) &&
              (NULL != strstr(stRes.stStdout.pcData, "\"exit_code\":7")),
          "TC-CODE-09: failing gate JSON records pass=false and exit_code=7");
    dc_spawn_res_free(&stRes);
  }

  /* 3. 超时命令强杀防挂死（SIGTERM -> SIGKILL + 主动关闭管道） */
  {
    int64 i64T0 = dc_plat_now_ms();
    int64 i64Elapsed = 0;
    const char *apcHang[] = {pcBin,      "--data-dir",   pcTmp, "verify", "--cmd",
                             "sleep 10", "--timeout-ms", "250", NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcHang, 5000u, &stRes), "TC-CODE-09: timeout gate spawned");
    i64Elapsed = dc_plat_now_ms() - i64T0;
    CHECK(1 == stRes.i64ExitCode, "TC-CODE-09: timed-out gate exits 1");
    CHECK((NULL != stRes.stStdout.pcData) &&
              (NULL != strstr(stRes.stStdout.pcData, "\"timed_out\":true")) &&
              (NULL != strstr(stRes.stStdout.pcData, "\"pass\":false")),
          "TC-CODE-09: timed-out gate reports timed_out=true and pass=false");
    CHECK(i64Elapsed < 3000, "TC-CODE-09: timed-out gate terminated promptly without pipe hang");
    dc_spawn_res_free(&stRes);
  }

  /* 4. 声明缺失产物时 pass==false */
  {
    const char *apcMiss[] = {pcBin,   "--data-dir",           pcTmp,   "verify", "--cmd", "echo ok",
                             "--out", "nonexistent_file.bin", "--cwd", pcTmp,    NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcMiss, 5000u, &stRes), "TC-CODE-09: missing output test");
    CHECK(1 == stRes.i64ExitCode, "TC-CODE-09: missing output file forces exit 1");
    CHECK((NULL != stRes.stStdout.pcData) &&
              (NULL != strstr(stRes.stStdout.pcData, "\"exists\":false")),
          "TC-CODE-09: missing output marks exists=false");
    dc_spawn_res_free(&stRes);
  }

  /* 5. W4-03 回归：子进程被信号终止（如 SIGKILL）严禁误判通过，必须 pass==false 且 term_signal!=0
   */
  {
    const char *apcSig[] = {pcBin, "--data-dir", pcTmp, "verify", "--cmd", "kill -9 $$", NULL};
    dc_json_st *pstSigRep = NULL;
    dc_error_st stSigErr;

    CHECK(DM_TRUE == dc__run_cmd(apcSig, 5000u, &stRes), "W4-03: signal-killed gate spawned");
    CHECK(1 == stRes.i64ExitCode, "W4-03: signal-killed gate exits 1");
    dc_err_clear(&stSigErr);
    if ((NULL != stRes.stStdout.pcData) &&
        (DC_ERR_OK ==
         dc_json_parse(stRes.stStdout.pcData, stRes.stStdout.uLen, &pstSigRep, &stSigErr)))
    {
      const dc_json_st *pstGates = dc_json_obj_get(pstSigRep, "gates");
      CHECK(DM_FALSE == dc_jget_bool(pstSigRep, "pass", DM_TRUE),
            "W4-03: signal-killed gate reports pass==false");
      if ((NULL != pstGates) && (1u == pstGates->u.stArr.uLen))
      {
        const dc_json_st *pstG0 = pstGates->u.stArr.ppstItems[0];
        CHECK(DM_FALSE == dc_jget_bool(pstG0, "pass", DM_TRUE),
              "W4-03: gate entry pass==false on signal death");
        CHECK(0 != dc_jget_int(pstG0, "term_signal", 0),
              "W4-03: gate entry captures non-zero term_signal");
      }
      else
      {
        CHECK(DM_FALSE, "W4-03: signal-killed report has 1 gate entry");
      }
      dc_json_free(pstSigRep);
    }
    else
    {
      CHECK(DM_FALSE, "W4-03: signal-killed gate produced valid JSON");
    }
    dc_spawn_res_free(&stRes);
  }

  dc_sb_free(&stCfgJson);
  dc_sb_free(&stRepPath);
  dc_sb_free(&stArtPath);
  dc_sb_free(&stCfgPath);
  return;
}

/* ==========================================================================
 * TC-CODE-10: 与体层 dao finish 联动闭环（独立临时卡库，零污染真仓）
 * ========================================================================== */

static void dc__setup_temp_dao_repo(dm_in const char *pcRepo)
{
  dc__write_text(pcRepo, "ti/config.toml", "[cards]\ncascade_max_bytes = 32768\n");
  dc__write_text(
      pcRepo, "yong/demo-flow/dao/public/dao-demo.md",
      "---\nid: dao-demo\nlayer: \xe9\x81\x93\ntitle: Demo Root\nparent: []\n"
      "use_when: testing gate linkage\nnot_when: never\nproblem_types: [test]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nKeep gates honest.\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nNone.\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nRun verify.\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nPass.\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nDeterministic.\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae"
      "\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nMismatch.\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nTest fixture.\n");
  {
    dc_sb_st stRec;
    dc_sb_init(&stRec);
    (void)dc_plat_path_join(&stRec, pcRepo, "yong/demo-flow/data/records");
    (void)dm_fs_mkdir_p(stRec.pcData, 0755);
    dc_sb_free(&stRec);
  }
  return;
}

typedef struct
{
  const char *pcRecDir;
  const char *pcNeedle;
  bool_t bFound;
} dc__rec_scan_st;

static int dc__scan_rec_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dc__rec_scan_st *pstS = (dc__rec_scan_st *)pvUser;
  dc_sb_st stFull;
  char *pcBuf = NULL;
  size_t uLen = 0u;

  if ((DC_DIRENT_FILE != iType) || (NULL == strstr(pcName, ".jsonl")))
  {
    return 0;
  }
  dc_sb_init(&stFull);
  (void)dc_plat_path_join(&stFull, pstS->pcRecDir, pcName);
  if (DM_OK == dm_fs_read_file(stFull.pcData, 1024u * 1024u, &pcBuf, &uLen))
  {
    if (NULL != strstr(pcBuf, pstS->pcNeedle))
    {
      pstS->bFound = DM_TRUE;
    }
    dm_free(pcBuf);
  }
  dc_sb_free(&stFull);
  return 0;
}

static void test_tc10_dao_finish_linkage(dm_in const char *pcBin, dm_in const char *pcDaoBin,
                                         dm_in const char *pcTmp)
{
  dc_sb_st stRepo;
  dc_sb_st stArt;
  dc_sb_st stRep;
  dc_sb_st stTaskId;
  dc_sb_st stTaskArg;
  dc_sb_st stEvArg;
  dc_sb_st stOutArg;
  dc_spawn_res_st stRes;
  char acHex64[65];
  char acSha12[13];
  dc_json_st *pstDoc = NULL;
  dc_error_st stErr;

  dc_sb_init(&stRepo);
  dc_sb_init(&stArt);
  dc_sb_init(&stRep);
  dc_sb_init(&stTaskId);
  dc_sb_init(&stTaskArg);
  dc_sb_init(&stEvArg);
  dc_sb_init(&stOutArg);
  (void)dc_plat_path_join(&stRepo, pcTmp, "dao_repo");
  (void)dm_fs_mkdir_p(stRepo.pcData, 0755);
  dc__setup_temp_dao_repo(stRepo.pcData);
  (void)dc_plat_path_join(&stArt, pcTmp, "deliverable.bin");
  (void)dc_plat_path_join(&stRep, pcTmp, "gate_evidence.json");
  dc__write_text(pcTmp, "deliverable.bin", "verified-payload-for-dao-finish\n");

  /* 1. 在临时卡库开小任务并选卡 */
  {
    const char *apcStart[] = {pcDaoBin,
                              "--root",
                              stRepo.pcData,
                              "--flow",
                              "demo-flow",
                              "--name",
                              "dev\xc2\xb7"
                              "alpha",
                              "--json",
                              "start-task",
                              "episode=EP-10",
                              "subtask=gate-linkage",
                              "kind=\xe5\x88\x9b\xe6\x96\xb0",
                              "goal=verify sha256 linkage with dao finish",
                              NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcStart, 10000u, &stRes), "TC-CODE-10: dao start-task spawned");
    CHECK(0 == stRes.i64ExitCode, "TC-CODE-10: dao start-task exited 0");
    dc_err_clear(&stErr);
    if ((NULL != stRes.stStdout.pcData) &&
        (DC_ERR_OK == dc_json_parse(stRes.stStdout.pcData, stRes.stStdout.uLen, &pstDoc, &stErr)))
    {
      const char *pcTid = dc_jget_str(pstDoc, "task");
      if (NULL != pcTid)
      {
        (void)dc_sb_append(&stTaskId, pcTid);
      }
      dc_json_free(pstDoc);
      pstDoc = NULL;
    }
    dc_spawn_res_free(&stRes);
    CHECK(stTaskId.uLen > 0u, "TC-CODE-10: obtained task id from dao start-task");
  }
  (void)dc_sb_appendf(&stTaskArg, "task=%s", stTaskId.pcData);
  {
    const char *apcSel[] = {pcDaoBin,
                            "--root",
                            stRepo.pcData,
                            "--flow",
                            "demo-flow",
                            "--name",
                            "dev\xc2\xb7"
                            "alpha",
                            "--json",
                            "select",
                            stTaskArg.pcData,
                            "card=dao-demo",
                            "reason=verify linkage",
                            "expected=sha12 exact match",
                            NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcSel, 10000u, &stRes), "TC-CODE-10: dao select spawned");
    CHECK(0 == stRes.i64ExitCode, "TC-CODE-10: dao select exited 0");
    dc_spawn_res_free(&stRes);
  }

  /* 2. dao-code verify 失败 -> 退出码 1 阻断交回；缺失文件送 dao finish 亦被拒收 */
  {
    const char *apcBad[] = {pcBin, "--data-dir", pcTmp, "verify", "--cmd", "exit 2", NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcBad, 5000u, &stRes), "TC-CODE-10: failing verify spawned");
    CHECK(1 == stRes.i64ExitCode, "TC-CODE-10: failing verify exits 1 blocking handoff");
    dc_spawn_res_free(&stRes);
  }
  {
    const char *apcBadFin[] = {pcDaoBin,
                               "--root",
                               stRepo.pcData,
                               "--flow",
                               "demo-flow",
                               "--name",
                               "dev\xc2\xb7"
                               "alpha",
                               "--json",
                               "finish",
                               stTaskArg.pcData,
                               "outputs=[\"/nonexistent/missing.bin\"]",
                               NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcBadFin, 5000u, &stRes),
          "TC-CODE-10: dao finish before backfill/missing file spawned");
    CHECK(0 != stRes.i64ExitCode, "TC-CODE-10: dao finish rejects unbackfilled/missing outputs");
    dc_spawn_res_free(&stRes);
  }

  /* 3. dao-code verify 通过 -> 产出 64位 sha256 报告 -> 送入 dao backfill & finish 独立复算匹配 */
  {
    const char *apcOk[] = {pcBin,          "--data-dir",     pcTmp,   "verify",
                           "--cmd",        "echo gate_pass", "--out", stArt.pcData,
                           "--report-out", stRep.pcData,     NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcOk, 10000u, &stRes), "TC-CODE-10: passing verify spawned");
    CHECK(0 == stRes.i64ExitCode, "TC-CODE-10: passing verify exits 0");
    dc_err_clear(&stErr);
    memset(acHex64, 0, sizeof(acHex64));
    memset(acSha12, 0, sizeof(acSha12));
    if ((NULL != stRes.stStdout.pcData) &&
        (DC_ERR_OK == dc_json_parse(stRes.stStdout.pcData, stRes.stStdout.uLen, &pstDoc, &stErr)))
    {
      const dc_json_st *pstOuts = dc_json_obj_get(pstDoc, "outputs");
      if ((NULL != pstOuts) && (pstOuts->u.stArr.uLen >= 1u))
      {
        const char *pcS = dc_jget_str(pstOuts->u.stArr.ppstItems[0], "sha256");
        if ((NULL != pcS) && (64u == strlen(pcS)))
        {
          memcpy(acHex64, pcS, 65u);
          memcpy(acSha12, pcS, 12u);
          acSha12[12] = '\0';
        }
      }
      dc_json_free(pstDoc);
      pstDoc = NULL;
    }
    dc_spawn_res_free(&stRes);
    CHECK(64u == strlen(acHex64), "TC-CODE-10: extracted 64-hex sha256 from verify report");
  }

  (void)dc_sb_appendf(&stEvArg, "evidence=[\"%s\",\"%s\"]", stArt.pcData, stRep.pcData);
  (void)dc_sb_appendf(&stOutArg, "outputs=[\"%s\",\"%s\"]", stArt.pcData, stRep.pcData);
  {
    const char *apcBf[] = {pcDaoBin,
                           "--root",
                           stRepo.pcData,
                           "--flow",
                           "demo-flow",
                           "--name",
                           "dev\xc2\xb7"
                           "alpha",
                           "--json",
                           "backfill",
                           stTaskArg.pcData,
                           "achieved=\xe8\xbe\xbe\xe5\x88\xb0",
                           "result=gate verify passed with 64-hex sha256",
                           "effect=5",
                           "checklist={\"dao-demo\":{\"1\":true,\"2\":true,\"3\":true}}",
                           stEvArg.pcData,
                           NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcBf, 10000u, &stRes), "TC-CODE-10: dao backfill spawned");
    CHECK(0 == stRes.i64ExitCode, "TC-CODE-10: dao backfill exited 0");
    dc_spawn_res_free(&stRes);
  }
  {
    const char *apcFin[] = {pcDaoBin,
                            "--root",
                            stRepo.pcData,
                            "--flow",
                            "demo-flow",
                            "--name",
                            "dev\xc2\xb7"
                            "alpha",
                            "--json",
                            "finish",
                            stTaskArg.pcData,
                            stOutArg.pcData,
                            NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcFin, 10000u, &stRes), "TC-CODE-10: dao finish spawned");
    CHECK(0 == stRes.i64ExitCode, "TC-CODE-10: dao finish exited 0");
    dc_spawn_res_free(&stRes);
    {
      dc_sb_st stRecDir;
      dc__rec_scan_st stScan;
      dc_sb_init(&stRecDir);
      (void)dc_plat_path_join(&stRecDir, stRepo.pcData, "yong/demo-flow/data/records");
      stScan.pcRecDir = stRecDir.pcData;
      stScan.pcNeedle = acSha12;
      stScan.bFound = DM_FALSE;
      (void)dc_plat_scandir(stRecDir.pcData, dc__scan_rec_cb, &stScan);
      CHECK(DM_TRUE == stScan.bFound,
            "TC-CODE-10: dao finish ledger sha12 matches verify sha256[:12]");
      dc_sb_free(&stRecDir);
    }
  }

  dc_sb_free(&stOutArg);
  dc_sb_free(&stEvArg);
  dc_sb_free(&stTaskArg);
  dc_sb_free(&stTaskId);
  dc_sb_free(&stRep);
  dc_sb_free(&stArt);
  dc_sb_free(&stRepo);
  return;
}

/* ==========================================================================
 * TC-CODE-11: DAO-100 Git 防旧包回滚 (--require-ancestor / --fetch-remote)
 *             与工作区定额/僵尸拦截 (--max-worktrees) + 注入防护 + 双模式配置
 * ========================================================================== */

static bool_t dc__git_ok(dm_in const char *pcDir, dm_in const char *const *ppcArgs)
{
  const char *apcFull[24];
  dc_spawn_res_st stRes;
  size_t uIdx = 0u;
  bool_t bOk = DM_FALSE;

  apcFull[0] = "git";
  apcFull[1] = "-C";
  apcFull[2] = pcDir;
  while ((NULL != ppcArgs[uIdx]) && (uIdx < 20u))
  {
    apcFull[3u + uIdx] = ppcArgs[uIdx];
    uIdx++;
  }
  apcFull[3u + uIdx] = NULL;
  if (DM_TRUE == dc__run_cmd(apcFull, 15000u, &stRes))
  {
    bOk = (0 == stRes.i64ExitCode) ? DM_TRUE : DM_FALSE;
    dc_spawn_res_free(&stRes);
  }
  return bOk;
}

static bool_t dc__git_commit_file(dm_in const char *pcDir, dm_in const char *pcFile,
                                  dm_in const char *pcBody, dm_in const char *pcMsg)
{
  const char *apcAdd[] = {"add", pcFile, NULL};
  const char *apcCi[] = {"commit", "-m", pcMsg, NULL};

  dc__write_text(pcDir, pcFile, pcBody);
  return ((DM_TRUE == dc__git_ok(pcDir, apcAdd)) && (DM_TRUE == dc__git_ok(pcDir, apcCi)))
             ? DM_TRUE
             : DM_FALSE;
}

static void dc__tc11_setup_repo(dm_in const char *pcRepo)
{
  const char *apcInit[] = {"init", "-b", "dev", NULL};
  const char *apcEmail[] = {"config", "user.email", "test@dao.local", NULL};
  const char *apcName[] = {"config", "user.name", "dao-test", NULL};

  CHECK(DM_OK == dm_fs_mkdir_p(pcRepo, 0755), "TC-CODE-11: mkdir git repo");
  CHECK(DM_TRUE == dc__git_ok(pcRepo, apcInit), "TC-CODE-11: git init -b dev");
  CHECK(DM_TRUE == dc__git_ok(pcRepo, apcEmail), "TC-CODE-11: git config user.email");
  CHECK(DM_TRUE == dc__git_ok(pcRepo, apcName), "TC-CODE-11: git config user.name");
  CHECK(DM_TRUE == dc__git_commit_file(pcRepo, "base.txt", "v0\n", "base commit"),
        "TC-CODE-11: base commit on dev");
  return;
}

static dc_json_st *dc__tc11_run_verify(dm_in const char *const *ppcCmd,
                                       dm_out int64 *pi64ExitOut)
{
  dc_spawn_res_st stRes;
  dc_json_st *pstDoc = NULL;
  dc_error_st stErr;

  *pi64ExitOut = -1;
  if (DM_FALSE == dc__run_cmd(ppcCmd, 15000u, &stRes))
  {
    return NULL;
  }
  *pi64ExitOut = stRes.i64ExitCode;
  dc_err_clear(&stErr);
  if ((NULL != stRes.stStdout.pcData) && (stRes.stStdout.uLen > 0u))
  {
    (void)dc_json_parse(stRes.stStdout.pcData, stRes.stStdout.uLen, &pstDoc, &stErr);
  }
  dc_spawn_res_free(&stRes);
  return pstDoc;
}

static void dc__tc11_case_remote_fetch(dm_in const char *pcBin, dm_in const char *pcTmp)
{
  dc_sb_st stBare;
  dc_sb_st stCloneA;
  dc_sb_st stCloneB;
  dc_json_st *pstDoc = NULL;
  int64 i64Exit = -1;

  dc_sb_init(&stBare);
  dc_sb_init(&stCloneA);
  dc_sb_init(&stCloneB);
  (void)dc_plat_path_join(&stBare, pcTmp, "tc11_bare.git");
  (void)dc_plat_path_join(&stCloneA, pcTmp, "tc11_clone_a");
  (void)dc_plat_path_join(&stCloneB, pcTmp, "tc11_clone_b");

  {
    const char *apcBare[] = {"git", "init", "--bare", "-b", "dev", stBare.pcData, NULL};
    dc_spawn_res_st stRes;
    CHECK((DM_TRUE == dc__run_cmd(apcBare, 15000u, &stRes)) && (0 == stRes.i64ExitCode),
          "TC-CODE-11d: init bare remote");
    dc_spawn_res_free(&stRes);
  }
  {
    const char *apcClA[] = {"git", "clone", stBare.pcData, stCloneA.pcData, NULL};
    dc_spawn_res_st stRes;
    CHECK((DM_TRUE == dc__run_cmd(apcClA, 15000u, &stRes)) && (0 == stRes.i64ExitCode),
          "TC-CODE-11d: clone A");
    dc_spawn_res_free(&stRes);
  }
  {
    const char *apcEmail[] = {"config", "user.email", "a@dao.local", NULL};
    const char *apcName[] = {"config", "user.name", "dev-a", NULL};
    const char *apcCo[] = {"checkout", "-B", "dev", NULL};
    const char *apcPush[] = {"push", "-u", "origin", "dev", NULL};
    CHECK(DM_TRUE == dc__git_ok(stCloneA.pcData, apcEmail), "TC-CODE-11d: A email");
    CHECK(DM_TRUE == dc__git_ok(stCloneA.pcData, apcName), "TC-CODE-11d: A name");
    CHECK(DM_TRUE == dc__git_ok(stCloneA.pcData, apcCo), "TC-CODE-11d: A checkout dev");
    CHECK(DM_TRUE == dc__git_commit_file(stCloneA.pcData, "r.txt", "r1\n", "r1"),
          "TC-CODE-11d: A commit r1");
    CHECK(DM_TRUE == dc__git_ok(stCloneA.pcData, apcPush), "TC-CODE-11d: A push r1");
  }
  {
    const char *apcClB[] = {"git", "clone", "-b", "dev", stBare.pcData, stCloneB.pcData, NULL};
    dc_spawn_res_st stRes;
    CHECK((DM_TRUE == dc__run_cmd(apcClB, 15000u, &stRes)) && (0 == stRes.i64ExitCode),
          "TC-CODE-11d: clone B");
    dc_spawn_res_free(&stRes);
  }
  {
    const char *apcEmail[] = {"config", "user.email", "b@dao.local", NULL};
    const char *apcName[] = {"config", "user.name", "dev-b", NULL};
    const char *apcPush[] = {"push", "origin", "dev", NULL};
    CHECK(DM_TRUE == dc__git_ok(stCloneB.pcData, apcEmail), "TC-CODE-11d: B email");
    CHECK(DM_TRUE == dc__git_ok(stCloneB.pcData, apcName), "TC-CODE-11d: B name");
    CHECK(DM_TRUE == dc__git_commit_file(stCloneA.pcData, "r.txt", "r2\n", "r2"),
          "TC-CODE-11d: A commit r2");
    CHECK(DM_TRUE == dc__git_ok(stCloneA.pcData, apcPush), "TC-CODE-11d: A push r2");
  }
  {
    const char *apcCmd[] = {pcBin,     "--data-dir",       pcTmp,        "verify",
                            "--cwd",   stCloneB.pcData,    "--require-ancestor",
                            "origin/dev", "--fetch-remote", NULL};
    pstDoc = dc__tc11_run_verify(apcCmd, &i64Exit);
    CHECK(1 == i64Exit, "TC-CODE-11d: --fetch-remote catches stale origin/dev (exit 1)");
    if (NULL != pstDoc)
    {
      const dc_json_st *pstGates = dc_json_obj_get(pstDoc, "gates");
      CHECK(DM_FALSE == dc_jget_bool(pstDoc, "pass", DM_TRUE), "TC-CODE-11d: pass=false");
      if ((NULL != pstGates) && (pstGates->u.stArr.uLen >= 1u))
      {
        const dc_json_st *pstG0 = pstGates->u.stArr.ppstItems[0];
        CHECK(DM_FALSE == dc_jget_bool(pstG0, "is_ancestor", DM_TRUE),
              "TC-CODE-11d: is_ancestor=false");
        CHECK(1 == dc_jget_int(pstG0, "behind_count", -1), "TC-CODE-11d: behind_count==1");
      }
      dc_json_free(pstDoc);
    }
  }
  {
    const char *apcMerge[] = {"merge", "--no-edit", "origin/dev", NULL};
    const char *apcCmd[] = {pcBin,     "--data-dir",       pcTmp,        "verify",
                            "--cwd",   stCloneB.pcData,    "--require-ancestor",
                            "origin/dev", "--fetch-remote", NULL};
    CHECK(DM_TRUE == dc__git_ok(stCloneB.pcData, apcMerge), "TC-CODE-11d: B merges origin/dev");
    pstDoc = dc__tc11_run_verify(apcCmd, &i64Exit);
    CHECK(0 == i64Exit, "TC-CODE-11d: after merge --fetch-remote passes (exit 0)");
    if (NULL != pstDoc)
    {
      CHECK(DM_TRUE == dc_jget_bool(pstDoc, "pass", DM_FALSE), "TC-CODE-11d: pass=true");
      dc_json_free(pstDoc);
    }
  }

  dc_sb_free(&stCloneB);
  dc_sb_free(&stCloneA);
  dc_sb_free(&stBare);
  return;
}

static void test_tc11_git_ancestor_and_worktree_quota(dm_in const char *pcBin,
                                                      dm_in const char *pcTmp)
{
  dc_sb_st stRepo;
  dc_sb_st stWt1;
  dc_sb_st stWt2;
  dc_sb_st stCfgOnly;
  dc_json_st *pstDoc = NULL;
  int64 i64Exit = -1;

  dc_sb_init(&stRepo);
  dc_sb_init(&stWt1);
  dc_sb_init(&stWt2);
  dc_sb_init(&stCfgOnly);
  (void)dc_plat_path_join(&stRepo, pcTmp, "tc11_repo");
  (void)dc_plat_path_join(&stWt1, pcTmp, "tc11_wt1");
  (void)dc_plat_path_join(&stWt2, pcTmp, "tc11_wt2");
  (void)dc_plat_path_join(&stCfgOnly, pcTmp, "tc11_git_only_cfg.json");

  dc__tc11_setup_repo(stRepo.pcData);

  /* Case 11a + 11b: stale branch fails (behind_count=2), merged branch passes (pure-Git mode) */
  {
    const char *apcBrStale[] = {"branch", "feat/stale", NULL};
    const char *apcSwOk[] = {"checkout", "-b", "feat/ok", NULL};
    const char *apcSwStale[] = {"checkout", "feat/stale", NULL};
    const char *apcMergeDev[] = {"merge", "--no-edit", "dev", NULL};

    CHECK(DM_TRUE == dc__git_ok(stRepo.pcData, apcBrStale), "TC-CODE-11b: create feat/stale");
    CHECK(DM_TRUE == dc__git_commit_file(stRepo.pcData, "d1.txt", "d1\n", "dev c1"),
          "TC-CODE-11b: dev commit 1");
    CHECK(DM_TRUE == dc__git_commit_file(stRepo.pcData, "d2.txt", "d2\n", "dev c2"),
          "TC-CODE-11b: dev commit 2");
    CHECK(DM_TRUE == dc__git_ok(stRepo.pcData, apcSwOk), "TC-CODE-11a: checkout -b feat/ok");
    CHECK(DM_TRUE == dc__git_commit_file(stRepo.pcData, "ok.txt", "ok\n", "feat ok"),
          "TC-CODE-11a: feat/ok commit");

    {
      const char *apcCmd[] = {pcBin,   "--data-dir",     pcTmp, "verify",
                              "--cwd", stRepo.pcData,    "--require-ancestor",
                              "dev",   NULL};
      pstDoc = dc__tc11_run_verify(apcCmd, &i64Exit);
      CHECK(0 == i64Exit, "TC-CODE-11a: up-to-date branch passes pure-Git verify (exit 0)");
      if (NULL != pstDoc)
      {
        const dc_json_st *pstGates = dc_json_obj_get(pstDoc, "gates");
        CHECK(DM_TRUE == dc_jget_bool(pstDoc, "pass", DM_FALSE), "TC-CODE-11a: pass=true");
        CHECK(1 == dc_jget_int(pstDoc, "total", 0), "TC-CODE-11a: total==1");
        if ((NULL != pstGates) && (pstGates->u.stArr.uLen >= 1u))
        {
          const dc_json_st *pstG0 = pstGates->u.stArr.ppstItems[0];
          CHECK(0 == strcmp(dc_jget_str(pstG0, "name"), "git-ancestor"),
                "TC-CODE-11a: gate name==git-ancestor");
          CHECK(DM_TRUE == dc_jget_bool(pstG0, "is_ancestor", DM_FALSE),
                "TC-CODE-11a: is_ancestor=true");
          CHECK(0 == dc_jget_int(pstG0, "behind_count", -1), "TC-CODE-11a: behind_count==0");
          CHECK(40u == strlen(dc_jget_str(pstG0, "head_sha")), "TC-CODE-11a: 40-hex head_sha");
          CHECK(40u == strlen(dc_jget_str(pstG0, "ancestor_sha")),
                "TC-CODE-11a: 40-hex ancestor_sha");
        }
        dc_json_free(pstDoc);
      }
    }

    CHECK(DM_TRUE == dc__git_ok(stRepo.pcData, apcSwStale), "TC-CODE-11b: switch to feat/stale");
    CHECK(DM_TRUE == dc__git_commit_file(stRepo.pcData, "s.txt", "stale\n", "stale work"),
          "TC-CODE-11b: commit on feat/stale");
    {
      const char *apcCmd[] = {pcBin,   "--data-dir",     pcTmp, "verify",
                              "--cwd", stRepo.pcData,    "--require-ancestor",
                              "dev",   NULL};
      pstDoc = dc__tc11_run_verify(apcCmd, &i64Exit);
      CHECK(1 == i64Exit, "TC-CODE-11b: stale branch fails verify (exit 1)");
      if (NULL != pstDoc)
      {
        const dc_json_st *pstGates = dc_json_obj_get(pstDoc, "gates");
        CHECK(DM_FALSE == dc_jget_bool(pstDoc, "pass", DM_TRUE), "TC-CODE-11b: pass=false");
        if ((NULL != pstGates) && (pstGates->u.stArr.uLen >= 1u))
        {
          const dc_json_st *pstG0 = pstGates->u.stArr.ppstItems[0];
          CHECK(DM_FALSE == dc_jget_bool(pstG0, "is_ancestor", DM_TRUE),
                "TC-CODE-11b: is_ancestor=false");
          CHECK(2 == dc_jget_int(pstG0, "behind_count", -1), "TC-CODE-11b: behind_count==2");
        }
        dc_json_free(pstDoc);
      }
    }

    CHECK(DM_TRUE == dc__git_ok(stRepo.pcData, apcMergeDev), "TC-CODE-11b: merge dev into stale");
    {
      const char *apcCmd[] = {pcBin,   "--data-dir",     pcTmp, "verify",
                              "--cwd", stRepo.pcData,    "--require-ancestor",
                              "dev",   NULL};
      pstDoc = dc__tc11_run_verify(apcCmd, &i64Exit);
      CHECK(0 == i64Exit, "TC-CODE-11b: merged stale branch now passes (exit 0)");
      if (NULL != pstDoc)
      {
        CHECK(DM_TRUE == dc_jget_bool(pstDoc, "pass", DM_FALSE), "TC-CODE-11b: pass=true");
        dc_json_free(pstDoc);
      }
    }
  }

  /* Case 11c: worktree quota PASS / FAIL & prunable zombie detection */
  {
    const char *apcWtAdd1[] = {"worktree", "add", "-b", "wt/one", stWt1.pcData, "dev", NULL};
    const char *apcWtAdd2[] = {"worktree", "add", "-b", "wt/two", stWt2.pcData, "dev", NULL};
    const char *apcPrune[] = {"worktree", "prune", NULL};

    CHECK(DM_TRUE == dc__git_ok(stRepo.pcData, apcWtAdd1), "TC-CODE-11c: add worktree 1");
    CHECK(DM_TRUE == dc__git_ok(stRepo.pcData, apcWtAdd2), "TC-CODE-11c: add worktree 2");
    {
      const char *apcOk[] = {pcBin,   "--data-dir",    pcTmp, "verify",
                             "--cwd", stRepo.pcData,   "--max-worktrees",
                             "3",     NULL};
      pstDoc = dc__tc11_run_verify(apcOk, &i64Exit);
      CHECK(0 == i64Exit, "TC-CODE-11c: 3 worktrees <= max 3 passes (exit 0)");
      if (NULL != pstDoc)
      {
        const dc_json_st *pstGates = dc_json_obj_get(pstDoc, "gates");
        if ((NULL != pstGates) && (pstGates->u.stArr.uLen >= 1u))
        {
          const dc_json_st *pstG0 = pstGates->u.stArr.ppstItems[0];
          CHECK(3 == dc_jget_int(pstG0, "worktree_non_bare", 0),
                "TC-CODE-11c: worktree_non_bare==3");
          CHECK(0 == dc_jget_int(pstG0, "worktree_prunable", -1),
                "TC-CODE-11c: worktree_prunable==0");
        }
        dc_json_free(pstDoc);
      }
    }
    {
      const char *apcFail[] = {pcBin,   "--data-dir",    pcTmp, "verify",
                               "--cwd", stRepo.pcData,   "--max-worktrees",
                               "2",     NULL};
      pstDoc = dc__tc11_run_verify(apcFail, &i64Exit);
      CHECK(1 == i64Exit, "TC-CODE-11c: 3 worktrees > max 2 fails (exit 1)");
      dc_json_free(pstDoc);
    }
    CHECK(DM_OK == dm_fs_rm_rf(stWt2.pcData), "TC-CODE-11c: delete wt2 dir to create zombie");
    {
      const char *apcZomb[] = {pcBin,   "--data-dir",    pcTmp, "verify",
                               "--cwd", stRepo.pcData,   "--max-worktrees",
                               "5",     NULL};
      pstDoc = dc__tc11_run_verify(apcZomb, &i64Exit);
      CHECK(1 == i64Exit, "TC-CODE-11c: prunable zombie fails even with max 5 (exit 1)");
      if (NULL != pstDoc)
      {
        const dc_json_st *pstGates = dc_json_obj_get(pstDoc, "gates");
        if ((NULL != pstGates) && (pstGates->u.stArr.uLen >= 1u))
        {
          const dc_json_st *pstG0 = pstGates->u.stArr.ppstItems[0];
          CHECK(1 == dc_jget_int(pstG0, "worktree_prunable", 0),
                "TC-CODE-11c: worktree_prunable==1");
        }
        dc_json_free(pstDoc);
      }
    }
    CHECK(DM_TRUE == dc__git_ok(stRepo.pcData, apcPrune), "TC-CODE-11c: git worktree prune");
    {
      const char *apcClean[] = {pcBin,   "--data-dir",    pcTmp, "verify",
                                "--cwd", stRepo.pcData,   "--max-worktrees",
                                "5",     NULL};
      pstDoc = dc__tc11_run_verify(apcClean, &i64Exit);
      CHECK(0 == i64Exit, "TC-CODE-11c: after prune passes (exit 0)");
      if (NULL != pstDoc)
      {
        const dc_json_st *pstGates = dc_json_obj_get(pstDoc, "gates");
        if ((NULL != pstGates) && (pstGates->u.stArr.uLen >= 1u))
        {
          const dc_json_st *pstG0 = pstGates->u.stArr.ppstItems[0];
          CHECK(2 == dc_jget_int(pstG0, "worktree_non_bare", 0),
                "TC-CODE-11c: worktree_non_bare==2 after prune");
          CHECK(0 == dc_jget_int(pstG0, "worktree_prunable", -1),
                "TC-CODE-11c: worktree_prunable==0 after prune");
        }
        dc_json_free(pstDoc);
      }
    }
  }

  /* Case 11d: remote --fetch-remote */
  dc__tc11_case_remote_fetch(pcBin, pcTmp);

  /* Case 11e: injection & invalid args security rejection (R-3) */
  {
    const char *apcBadRefs[] = {"-bad", "origin/--upload-pack=id", "a..b", "", NULL};
    size_t uI = 0u;
    for (uI = 0u; NULL != apcBadRefs[uI]; uI++)
    {
      const char *apcInj[] = {pcBin,   "--data-dir",     pcTmp, "verify",
                              "--cwd", stRepo.pcData,    "--require-ancestor",
                              apcBadRefs[uI], NULL};
      pstDoc = dc__tc11_run_verify(apcInj, &i64Exit);
      CHECK(0 != i64Exit, "TC-CODE-11e: dangerous/invalid ref rejected non-zero");
      dc_json_free(pstDoc);
    }
    {
      const char *apcBadWt0[] = {pcBin,   "--data-dir",    pcTmp, "verify",
                                 "--cwd", stRepo.pcData,   "--max-worktrees",
                                 "0",     NULL};
      const char *apcBadWtStr[] = {pcBin,   "--data-dir",    pcTmp, "verify",
                                   "--cwd", stRepo.pcData,   "--max-worktrees",
                                   "abc",   NULL};
      pstDoc = dc__tc11_run_verify(apcBadWt0, &i64Exit);
      CHECK(0 != i64Exit, "TC-CODE-11e: --max-worktrees 0 rejected");
      dc_json_free(pstDoc);
      pstDoc = dc__tc11_run_verify(apcBadWtStr, &i64Exit);
      CHECK(0 != i64Exit, "TC-CODE-11e: --max-worktrees abc rejected");
      dc_json_free(pstDoc);
    }
  }

  /* Case 11f: dual-mode config contract (R-2: skip default .dao-code-gates.json & NULL pstList) */
  {
    dc__write_text(stRepo.pcData, ".dao-code-gates.json",
                   "{\"commands\":[\"exit 99\"]}\n");
    {
      const char *apcPure[] = {pcBin,   "--data-dir",     pcTmp, "verify",
                               "--cwd", stRepo.pcData,    "--require-ancestor",
                               "dev",   NULL};
      pstDoc = dc__tc11_run_verify(apcPure, &i64Exit);
      CHECK(0 == i64Exit,
            "TC-CODE-11f: CLI git-only verify skips default .dao-code-gates.json (exit 0)");
      if (NULL != pstDoc)
      {
        CHECK(1 == dc_jget_int(pstDoc, "total", 0), "TC-CODE-11f: pure git-only total==1");
        dc_json_free(pstDoc);
      }
    }
    dc__write_text(pcTmp, "tc11_git_only_cfg.json",
                   "{\"require_ancestor\":\"dev\",\"max_worktrees\":5}\n");
    {
      const char *apcCfg[] = {pcBin,      "--data-dir",      pcTmp,           "verify",
                              "--cwd",    stRepo.pcData,     "--config",      stCfgOnly.pcData,
                              NULL};
      pstDoc = dc__tc11_run_verify(apcCfg, &i64Exit);
      CHECK(0 == i64Exit, "TC-CODE-11f: git-only config without commands/gates passes (0 SIGSEGV)");
      if (NULL != pstDoc)
      {
        CHECK(2 == dc_jget_int(pstDoc, "total", 0), "TC-CODE-11f: git-only config total==2");
        CHECK(DM_TRUE == dc_jget_bool(pstDoc, "pass", DM_FALSE), "TC-CODE-11f: pass=true");
        dc_json_free(pstDoc);
      }
    }
    {
      const char *apcCombo[] = {pcBin,   "--data-dir",     pcTmp,          "verify",
                                "--cwd", stRepo.pcData,    "--require-ancestor",
                                "dev",   "--cmd",          "echo combo-ok", NULL};
      pstDoc = dc__tc11_run_verify(apcCombo, &i64Exit);
      CHECK(0 == i64Exit, "TC-CODE-11f: combined git guard + --cmd passes (exit 0)");
      if (NULL != pstDoc)
      {
        CHECK(2 == dc_jget_int(pstDoc, "total", 0), "TC-CODE-11f: combined total==2");
        dc_json_free(pstDoc);
      }
    }
  }

  dc_sb_free(&stCfgOnly);
  dc_sb_free(&stWt2);
  dc_sb_free(&stWt1);
  dc_sb_free(&stRepo);
  return;
}

static void check_slub_zero_leaks(void)
{
  size_t uTags = dm_mem_tag_count();
  size_t uIdx = 0u;
  uint64 u64Blocks = 0u;
  uint64 u64Bytes = 0u;

  for (uIdx = 0u; uIdx < uTags; uIdx++)
  {
    dm_mem_tag_stat_st stS;
    memset(&stS, 0, sizeof(stS));
    dm_mem_tag_stat((int)uIdx, &stS);
    u64Blocks += stS.u64LiveBlocks;
    u64Bytes += stS.u64LiveBytes;
  }
  CHECK(0u == u64Blocks, "SLUB: all tags u64LiveBlocks == 0");
  CHECK(0u == u64Bytes, "SLUB: all tags u64LiveBytes == 0");
  CHECK(0u == dm_mem_bad_free_count(), "SLUB: dm_mem_bad_free_count() == 0");
  return;
}

int main(void)
{
  char acBin[512];
  char acDaoBin[512];
  dc_sb_st stTmp;

  dc_mem_init();
  if ((DM_OK != dc_plat_getenv("DC_TEST_BIN_PATH", acBin, sizeof(acBin))) || ('\0' == acBin[0]))
  {
    (void)fprintf(stderr, "DC_TEST_BIN_PATH not set\n");
    return 1;
  }
  dc_sb_init(&stTmp);
  CHECK(DM_TRUE == dc__make_tmp("dc_gate_test", &stTmp), "created temp test directory");
  if (stTmp.uLen > 0u)
  {
    test_tc09_gate_verify(acBin, stTmp.pcData);
    test_tc11_git_ancestor_and_worktree_quota(acBin, stTmp.pcData);
    if ((DM_OK == dc_plat_getenv("DC_TEST_DAO_BIN", acDaoBin, sizeof(acDaoBin))) &&
        ('\0' != acDaoBin[0]) && (DM_TRUE == dc_plat_path_is_file(acDaoBin)))
    {
      test_tc10_dao_finish_linkage(acBin, acDaoBin, stTmp.pcData);
    }
    (void)dm_fs_rm_rf(stTmp.pcData);
  }
  dc_sb_free(&stTmp);
  check_slub_zero_leaks();
  (void)printf("test_code_gate: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
