/**
 ******************************************************************************
 * @file    test_dao_w_evo.c
 * @author  dao
 * @version 0.2.0
 * @brief   W-EVO 引擎升级全量单元测试（E1 gates 强检 + E2 反复没照卡做触发 + E3 问题关单/陈旧草稿作废/quiet_items + SLUB 0 泄漏）。
 ******************************************************************************
 */

#include "dao_internal.h"
#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* fprintf / printf / snprintf */
#include <string.h> /* memset / strcmp / strlen / strstr */

static int g_iPass = 0;
static int g_iFail = 0;

#define CHECK(cond, msg)                                                                           \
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

static void dao__wevo_mk_tmp(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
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
  (void)dao_sb_appendf(pstOut, "%s/dao_wevo_%s_%d_%u", acTmp, pcTag, (int)iPid, (unsigned)u32Rand);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static void dao__wevo_write_file(dm_in const char *pcRoot, dm_in const char *pcRel,
                                 dm_in const char *pcData)
{
  dao_sb_st stFull;
  dao_sb_st stDir;
  const char *pcSl = NULL;

  dao_sb_init(&stFull);
  dao_sb_init(&stDir);
  (void)dao_plat_path_join(&stFull, pcRoot, pcRel);
  pcSl = dao_path_last_sep(stFull.pcData);
  if ((NULL != pcSl) && (pcSl > stFull.pcData))
  {
    (void)dao_sb_append_n(&stDir, stFull.pcData, (size_t)(pcSl - stFull.pcData));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
  }
  (void)dm_fs_write_atomic(stFull.pcData, pcData, strlen(pcData), 0644);
  dao_sb_free(&stDir);
  dao_sb_free(&stFull);
  return;
}

static void dao__wevo_write_card(dm_in const char *pcRoot, dm_in const char *pcRel,
                                 dm_in const char *pcFm)
{
  dao_sb_st stBody;

  dao_sb_init(&stBody);
  (void)dao_sb_appendf(
      &stBody,
      "---\n%s\n---\n# Card\n\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\n1. rule one\n\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. check step one\n2. check step two\n3. check step three\n\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nnone\n\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nfollow steps carefully\n\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nall checks pass\n\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nbecause evidence proves it\n\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nif steps fail repeatedly\n\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nunit test\n",
      pcFm);
  dao__wevo_write_file(pcRoot, pcRel, stBody.pcData);
  dao_sb_free(&stBody);
  return;
}

static dao_err_code_et dao__wevo_call(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRole,
                                      dm_in const char *pcName, dm_in const char *pcTool,
                                      dm_in const char *pcArgs, dm_out dao_json_st **ppstOut,
                                      dm_out dao_error_st *pstErr)
{
  dao_actor_st stAct;
  dao_call_req_st stReq;
  dao_sb_st stOut;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL != ppstOut)
  {
    *ppstOut = NULL;
  }
  dao_err_clear(pstErr);
  eRc = dao_actor_from(pcRole, pcName, "cli", &stAct, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  dao_sb_init(&stOut);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = &stAct;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = (NULL != pcArgs) ? pcArgs : "{}";
  eRc = dao_call(&stReq, &stOut, pstErr);
  if ((DAO_ERR_OK == eRc) && (NULL != ppstOut))
  {
    dao_error_st stIgn;
    dao_err_clear(&stIgn);
    (void)dao_json_parse((NULL != stOut.pcData) ? stOut.pcData : "{}", ppstOut, &stIgn);
  }
  dao_sb_free(&stOut);
  dao_actor_free(&stAct);
  return eRc;
}

static void dao__wevo_select_chain(dm_io dao_ctx_st *pstCtx, dm_in const char *pcName,
                                   dm_in const char *pcTask, dm_in const char *pcDao,
                                   dm_in const char *pcFa)
{
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  dao_sb_st stArgs;

  dao_sb_init(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"%s\",\"preconditions\":[1,2],"
                       "\"reason\":\"match dao target\",\"expected\":\"good outcome\"}",
                       pcTask, pcDao);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", pcName, "dao_select", stArgs.pcData, &pstRes,
                                     &stErr),
        "select dao ok");
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"%s\",\"preconditions\":[1,2],"
                       "\"reason\":\"match fa method\",\"expected\":\"verified\"}",
                       pcTask, pcFa);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", pcName, "dao_select", stArgs.pcData, &pstRes,
                                     &stErr),
        "select fa ok");
  dao_json_free(pstRes);
  dao_sb_free(&stArgs);
  return;
}

/* ==========================================================================
 * E1: gates frontmatter + dao check + dao finish 门禁强检
 * ========================================================================== */

static void dao__tc_e1_gates(void)
{
  dao_sb_st stRoot;
  dao_sb_st stEvFile;
  dao_sb_st stFmt;
  dao_sb_st stArgs;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  const dao_card_st *pstGCard = NULL;
  const dao_card_st *pstPlainCard = NULL;
  size_t uIdx = 0u;
  bool_t bSawInvalidGate = DM_FALSE;
  bool_t bSawDupGate = DM_FALSE;

  dao_sb_init(&stRoot);
  dao_sb_init(&stEvFile);
  dao_sb_init(&stFmt);
  dao_sb_init(&stArgs);
  dao__wevo_mk_tmp("e1", &stRoot);
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  dao__wevo_write_file(stRoot.pcData, "yong/demo/config.toml", "[export]\nrole_order = [\"core\"]\n");
  dao__wevo_write_file(stRoot.pcData, "out_ev.txt", "real evidence file\n");
  (void)dao_plat_path_join(&stEvFile, stRoot.pcData, "out_ev.txt");

  /* 1. 合法行内 gates 与多行 gates + 无 gates 卡 + 非法/重复 gates 卡 */
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/dao/public/dao-demo-root.md",
      "id: dao-demo-root\nlayer: \xe9\x81\x93\ntitle: Root\nparent: []\nuse_when: root\n"
      "not_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/fa/public/fa-demo-gated.md",
      "id: fa-demo-gated\nlayer: \xe6\xb3\x95\ntitle: Gated\nparent: [dao-demo-root]\n"
      "use_when: gated\nnot_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "gates: [G-no-stub, G-core-path]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/fa/public/fa-demo-plain.md",
      "id: fa-demo-plain\nlayer: \xe6\xb3\x95\ntitle: Plain\nparent: [dao-demo-root]\n"
      "use_when: plain\nnot_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/fa/public/fa-demo-block.md",
      "id: fa-demo-block\nlayer: \xe6\xb3\x95\ntitle: BlockGates\nparent: [dao-demo-root]\n"
      "use_when: block\nnot_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "gates:\n  - G-alpha_1\n  - G-beta.2\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/fa/public/fa-demo-badgate.md",
      "id: fa-demo-badgate\nlayer: \xe6\xb3\x95\ntitle: BadGate\nparent: [dao-demo-root]\n"
      "use_when: bad\nnot_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "gates: [bad gate, G-dup, G-dup]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "E1 lib load ok");
  pstGCard = dao_lib_get(&stLib, "fa-demo-gated");
  pstPlainCard = dao_lib_get(&stLib, "fa-demo-plain");
  CHECK((NULL != pstGCard) && (2u == pstGCard->stGates.uLen) &&
            (0 == strcmp(pstGCard->stGates.ppcItems[0], "G-no-stub")) &&
            (0 == strcmp(pstGCard->stGates.ppcItems[1], "G-core-path")) &&
            (0u == pstGCard->stUnknownKeys.uLen),
        "E1 inline gates parsed without unknown key");
  {
    const dao_card_st *pstBlk = dao_lib_get(&stLib, "fa-demo-block");
    CHECK((NULL != pstBlk) && (2u == pstBlk->stGates.uLen) &&
              (0 == strcmp(pstBlk->stGates.ppcItems[0], "G-alpha_1")) &&
              (0 == strcmp(pstBlk->stGates.ppcItems[1], "G-beta.2")),
          "E1 block YAML gates parsed");
  }
  CHECK((NULL != pstPlainCard) && (0u == pstPlainCard->stGates.uLen),
        "E1 card without gates has 0 gates");

  /* dao_card_format 省流输出包含 gates: 行 */
  CHECK(DAO_ERR_OK == dao_card_format(pstGCard, NULL, DM_TRUE, DM_TRUE, &stFmt),
        "E1 brief format ok");
  CHECK(NULL != strstr(stFmt.pcData, "gates: G-no-stub, G-core-path\n"),
        "E1 brief format outputs gates line");
  CHECK(DAO_ERR_OK == dao_card_format(pstPlainCard, NULL, DM_TRUE, DM_TRUE, &stFmt),
        "E1 plain brief format ok");
  CHECK(NULL == strstr(stFmt.pcData, "gates:"), "E1 plain card omits gates line");

  /* dao check 校验合法通过、非法与重复报 ERROR */
  CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "E1 check runs");
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    const dao_issue_st *pstI = &stRep.pstItems[uIdx];
    if ((0 == strcmp(pstI->pcCardId, "fa-demo-badgate")) && (DAO_LVL_ERROR == pstI->eLevel))
    {
      if (NULL != strstr(pstI->pcMessage, "invalid gate id"))
      {
        bSawInvalidGate = DM_TRUE;
      }
      if (NULL != strstr(pstI->pcMessage, "duplicate gate id"))
      {
        bSawDupGate = DM_TRUE;
      }
    }
    CHECK(!((0 == strcmp(pstI->pcCardId, "fa-demo-gated")) && (DAO_LVL_ERROR == pstI->eLevel)),
          "E1 valid inline gates has 0 check errors");
    CHECK(!((0 == strcmp(pstI->pcCardId, "fa-demo-block")) && (DAO_LVL_ERROR == pstI->eLevel)),
          "E1 valid block gates has 0 check errors");
  }
  CHECK(DM_TRUE == bSawInvalidGate, "E1 check catches invalid gate id format");
  CHECK(DM_TRUE == bSawDupGate, "E1 check catches duplicate gate id");
  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);

  /* 移除 badgate 卡以便后续引擎测试 */
  {
    dao_sb_st stBadPath;
    dao_sb_init(&stBadPath);
    (void)dao_plat_path_join(&stBadPath, stRoot.pcData, "yong/demo/fa/public/fa-demo-badgate.md");
    (void)dao_plat_remove_file(stBadPath.pcData);
    dao_sb_free(&stBadPath);
  }

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "E1 ctx open");

  /* dao_view JSON：有 gates 含 gates 数组，无 gates 不输出 gates 键 */
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.a", "dao_view",
                                     "{\"id\":\"fa-demo-gated\"}", &pstRes, &stErr),
        "E1 dao_view gated ok");
  if (NULL != pstRes)
  {
    const dao_json_st *pstG = dao_json_obj_get(pstRes, "gates");
    CHECK((NULL != pstG) && (DAO_JSON_ARR == pstG->eType) && (2u == pstG->u.stArr.uLen),
          "E1 dao_view JSON includes gates array");
    dao_json_free(pstRes);
  }
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.a", "dao_view",
                                     "{\"id\":\"fa-demo-plain\"}", &pstRes, &stErr),
        "E1 dao_view plain ok");
  if (NULL != pstRes)
  {
    CHECK(NULL == dao_json_obj_get(pstRes, "gates"), "E1 dao_view plain JSON omits gates key");
    dao_json_free(pstRes);
  }

  /* 2. 无 gates 卡任务 finish 100% 兼容不受影响 */
  {
    char acTid[128];
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.plain", "dao_start_task",
                                       "{\"episode\":\"ep1\",\"subtask\":\"s1\",\"goal\":\"plain\","
                                       "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                       &pstRes, &stErr),
          "E1 start plain task ok");
    (void)snprintf(acTid, sizeof(acTid), "%s", dao_st_jstr(pstRes, "task"));
    dao_json_free(pstRes);
    dao__wevo_select_chain(pstCtx, "core.plain", acTid, "dao-demo-root", "fa-demo-plain");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"plain waive bypass attempt\",\"waive.G-fake\":\"attempt bypass\","
        "\"checklist\":{\"dao-demo-root\":[1,2,3],\"fa-demo-plain\":[1,2,3]}}",
        acTid);
    CHECK(DAO_ERR_GATE == dao__wevo_call(pstCtx, "post", "core.plain", "dao_backfill",
                                         stArgs.pcData, &pstRes, &stErr),
          "P2-1 non-gated task cannot bypass backfill file evidence via waive.<x>");
    CHECK(NULL != strstr(stErr.acMessage, "backfill requires at least one evidence file"),
          "P2-1 non-gated bypass attempt returns backfill evidence file error");
    dao_json_free(pstRes);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"plain task done\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-demo-root\":[1,2,3],\"fa-demo-plain\":[1,2,3]}}",
        acTid, stEvFile.pcData, stEvFile.pcData);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.plain", "dao_finish", stArgs.pcData,
                                       &pstRes, &stErr),
          "E1 plain task finishes without gate evidence");
    dao_json_free(pstRes);
  }

  /* 3. 有 gates 卡任务：缺证据拒并报 GATE_EVIDENCE_MISSING，补 evidence.<gate> + waive.<gate> 通过 */
  {
    char acTid[128];
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.gate1", "dao_start_task",
                                       "{\"episode\":\"ep1\",\"subtask\":\"s2\",\"goal\":\"gated\","
                                       "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                       &pstRes, &stErr),
          "E1 start gated task 1 ok");
    (void)snprintf(acTid, sizeof(acTid), "%s", dao_st_jstr(pstRes, "task"));
    dao_json_free(pstRes);
    dao__wevo_select_chain(pstCtx, "core.gate1", acTid, "dao-demo-root", "fa-demo-gated");

    /* 3a. 缺门禁证据 -> 拒绝并列出全部缺失 gate */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"attempt without gates\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-demo-root\":[1,2,3],\"fa-demo-gated\":[1,2,3]}}",
        acTid, stEvFile.pcData, stEvFile.pcData);
    CHECK(DAO_ERR_GATE == dao__wevo_call(pstCtx, "post", "core.gate1", "dao_finish", stArgs.pcData,
                                         &pstRes, &stErr),
          "E1 missing gate evidence rejected with DAO_ERR_GATE");
    CHECK((NULL != strstr(stErr.acMessage, "GATE_EVIDENCE_MISSING")) &&
              (NULL != strstr(stErr.acMessage, "G-no-stub")) &&
              (NULL != strstr(stErr.acMessage, "G-core-path")),
          "E1 error contains GATE_EVIDENCE_MISSING and both gate ids");
    dao_json_free(pstRes);

    /* 3b. 仅补 G-no-stub（且 G-core-path 仅 1 字符）-> 仅报缺 G-core-path */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"partial gates\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"evidence.G-no-stub\":\"scan_cmd; exit=0\",\"waive.G-core-path\":\"x\","
        "\"checklist\":{\"dao-demo-root\":[1,2,3],\"fa-demo-gated\":[1,2,3]}}",
        acTid, stEvFile.pcData, stEvFile.pcData);
    CHECK(DAO_ERR_GATE == dao__wevo_call(pstCtx, "post", "core.gate1", "dao_finish", stArgs.pcData,
                                         &pstRes, &stErr),
          "E1 short waive (<2 chars) still rejected");
    CHECK((NULL != strstr(stErr.acMessage, "GATE_EVIDENCE_MISSING")) &&
              (NULL == strstr(stErr.acMessage, "G-no-stub")) &&
              (NULL != strstr(stErr.acMessage, "G-core-path")),
          "E1 error lists only missing G-core-path");
    dao_json_free(pstRes);

    /* 3c. 补齐 evidence.G-no-stub + evidence.G-core-path -> 放行并附回（0.2.1 G-core-path 为 strict 关口） */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"gates satisfied\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"evidence.G-no-stub\":\"scan_cmd; exit=0\","
        "\"evidence.G-core-path\":\"core_path_test; exit=0\","
        "\"checklist\":{\"dao-demo-root\":[1,2,3],\"fa-demo-gated\":[1,2,3]}}",
        acTid, stEvFile.pcData, stEvFile.pcData);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.gate1", "dao_finish", stArgs.pcData,
                                       &pstRes, &stErr),
          "E1 finish succeeds with flat evidence.<gate>");
    if (NULL != pstRes)
    {
      const dao_json_st *pstGe = dao_json_obj_get(pstRes, "gate_evidence");
      CHECK((NULL != pstGe) && (0 == strcmp(dao_st_jstr(pstGe, "G-no-stub"), "scan_cmd; exit=0")),
            "E1 finish returns gate_evidence G-no-stub");
      CHECK((NULL != pstGe) &&
                (0 == strcmp(dao_st_jstr(pstGe, "G-core-path"), "core_path_test; exit=0")),
            "E1 finish returns gate_evidence G-core-path");
      dao_json_free(pstRes);
    }
  }

  /* 4. JSON object evidence='{"G-no-stub":...}' + 分步 backfill->finish 合并 */
  {
    char acTid[128];
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.gate2", "dao_start_task",
                                       "{\"episode\":\"ep1\",\"subtask\":\"s3\",\"goal\":\"object gates\","
                                       "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                       &pstRes, &stErr),
          "E1 start gated task 2 ok");
    (void)snprintf(acTid, sizeof(acTid), "%s", dao_st_jstr(pstRes, "task"));
    dao_json_free(pstRes);
    dao__wevo_select_chain(pstCtx, "core.gate2", acTid, "dao-demo-root", "fa-demo-gated");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"backfill with gate_evidence\",\"evidence\":[\"%s\"],"
        "\"gate_evidence\":{\"G-no-stub\":\"rg stub 0 hits\"},"
        "\"checklist\":{\"dao-demo-root\":[1,2,3],\"fa-demo-gated\":[1,2,3]}}",
        acTid, stEvFile.pcData);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.gate2", "dao_backfill", stArgs.pcData,
                                       &pstRes, &stErr),
          "E1 backfill with gate_evidence ok");
    dao_json_free(pstRes);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"no_output_reason\":\"doc only\","
        "\"evidence\":{\"G-core-path\":\"real binary run; exit=0\"}}",
        acTid);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.gate2", "dao_finish", stArgs.pcData,
                                       &pstRes, &stErr),
          "E1 finish merges backfill gate_evidence and finish evidence object");
    if (NULL != pstRes)
    {
      const dao_json_st *pstGe = dao_json_obj_get(pstRes, "gate_evidence");
      CHECK((NULL != pstGe) && (NULL != dao_st_jstr(pstGe, "G-no-stub")) &&
                (NULL != dao_st_jstr(pstGe, "G-core-path")),
            "E1 merged gate_evidence has both gates");
      dao_json_free(pstRes);
    }
  }

  dao_ctx_free(pstCtx);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stArgs);
  dao_sb_free(&stFmt);
  dao_sb_free(&stEvFile);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * E2 + E3: 反复没照卡做触发 + P-... 问题关单/重归因 + 陈旧草稿作废 + include_quiet
 * ========================================================================== */

static bool_t dao__arr_has_trig_key(dm_in const dao_json_st *pstArr, dm_in const char *pcKey)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const char *pcK = dao_st_jstr(pstArr->u.stArr.ppstItems[uIdx], "key");
    if ((NULL != pcK) && (0 == strcmp(pcK, pcKey)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__wevo_run_offscript_review(dm_io dao_ctx_st *pstCtx, dm_in const char *pcPost,
                                           dm_in const char *pcEp, dm_in const char *pcFa,
                                           dm_in const char *pcEvFile, dm_in const char *pcPhen)
{
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  dao_sb_st stArgs;
  char acTid[128];

  dao_sb_init(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"%s\",\"subtask\":\"work\",\"goal\":\"test offscript\","
                       "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                       pcEp);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", pcPost, "dao_start_task", stArgs.pcData,
                                     &pstRes, &stErr),
        "E2 start task ok");
  (void)snprintf(acTid, sizeof(acTid), "%s", dao_st_jstr(pstRes, "task"));
  dao_json_free(pstRes);
  dao__wevo_select_chain(pstCtx, pcPost, acTid, "dao-demo-root", pcFa);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
      "\"result\":\"claimed done\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
      "\"checklist\":{\"dao-demo-root\":[1,2,3],\"%s\":[1,2,3]}}",
      acTid, pcEvFile, pcEvFile, pcFa);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", pcPost, "dao_finish", stArgs.pcData, &pstRes,
                                     &stErr),
        "E2 finish task ok");
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,"
      "\"note\":\"missed checklist\",\"problem\":{\"phenomenon\":\"%s\","
      "\"card\":\"%s\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
      "\"confidence\":0.9,"
      "\"answers\":{\"visible\":\"\xe5\x8f\xaf\xe5\xa4\x8d\xe7\x8e\xb0\","
      "\"scope\":\"\xe6\xa8\xa1\xe5\x9d\x97\",\"rework\":true,\"bottom_line\":false}}}",
      acTid, pcPhen, pcFa);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "qc", "qc.blind", "dao_review", stArgs.pcData,
                                     &pstRes, &stErr),
        "E2 qc review offscript ok");
  dao_json_free(pstRes);
  dao_sb_free(&stArgs);
  return;
}

static void dao__tc_e2_e3_full(void)
{
  dao_sb_st stRoot;
  dao_sb_st stEvFile;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  char acProbId1[128];
  char acProbId2[128];
  char acDraftId1[128];
  char acDraftId2[128];
  const char *pcTrgKey =
      "trg:\xe5\x8f\x8d\xe5\xa4\x8d\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a:fa-demo-verify";

  dao_sb_init(&stRoot);
  dao_sb_init(&stEvFile);
  dao_sb_init(&stArgs);
  dao__wevo_mk_tmp("e2e3", &stRoot);
  dao__wevo_write_file(
      stRoot.pcData, "ti/config.toml",
      "[cards]\nwarn_bytes = 10240\n\n"
      "[score.min_uses]\ndao = 1.0\nfa = 1.0\nshu = 1.0\nqi = 1.0\nshi = 1.0\n\n"
      "[evolve]\nquiet_triggers = [\"\xe8\xaf\x95\xe8\xa1\x8c\xe7\x94\xa8\xe5\xa4\x9f\xe6\xac\xa1\xe6\x95\xb0\"]\n");
  dao__wevo_write_file(stRoot.pcData, "yong/demo/config.toml",
                       "[export]\nrole_order = [\"core\", \"qc\", \"director\"]\n");
  dao__wevo_write_file(stRoot.pcData, "ev.txt", "ev\n");
  (void)dao_plat_path_join(&stEvFile, stRoot.pcData, "ev.txt");

  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/dao/public/dao-demo-root.md",
      "id: dao-demo-root\nlayer: \xe9\x81\x93\ntitle: Root\nparent: []\nuse_when: root\n"
      "not_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/fa/public/fa-demo-verify.md",
      "id: fa-demo-verify\nlayer: \xe6\xb3\x95\ntitle: Verify\nparent: [dao-demo-root]\n"
      "use_when: verify\nnot_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/fa/public/fa-demo-alt.md",
      "id: fa-demo-alt\nlayer: \xe6\xb3\x95\ntitle: Alt\nparent: [dao-demo-root]\n"
      "use_when: alt\nnot_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/shu/public/shu-demo-stale.md",
      "id: shu-demo-stale\nlayer: \xe6\x9c\xaf\ntitle: StaleCard\nparent: [fa-demo-alt]\n"
      "use_when: stale\nnot_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "E2E3 ctx open");

  /* 1. E2: 1 次没照卡做 -> 不触发 */
  dao__wevo_run_offscript_review(pstCtx, "core.a", "ep1", "fa-demo-verify", stEvFile.pcData,
                                 "first independent miss alpha");
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_queue",
                                     "{\"section\":\"triggers\"}", &pstRes, &stErr),
        "E2 queue after 1 offscript ok");
  CHECK(DM_FALSE == dao__arr_has_trig_key(dao_json_obj_get(pstRes, "items"), pcTrgKey),
        "E2 1 offscript does not trigger");
  dao_json_free(pstRes);

  /* 2. E2: 第 2 次没照卡做 -> 生成 loud trigger trg:反复没照卡做:fa-demo-verify */
  dao__wevo_run_offscript_review(pstCtx, "core.b", "ep2", "fa-demo-verify", stEvFile.pcData,
                                 "second distinct miss omega");
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_queue",
                                     "{\"section\":\"triggers\"}", &pstRes, &stErr),
        "E2 queue after 2 offscripts ok");
  CHECK(DM_TRUE == dao__arr_has_trig_key(dao_json_obj_get(pstRes, "items"), pcTrgKey),
        "E2 2 offscripts produces loud trigger trg:反复没照卡做:<card>");
  CHECK(NULL == dao_json_obj_get(dao_json_obj_get(pstRes, "quiet_counts"),
                                 "\xe5\x8f\x8d\xe5\xa4\x8d\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a"),
        "E2 trigger is loud and never placed in quiet_counts");
  CHECK(NULL == dao_json_obj_get(pstRes, "quiet_items"),
        "E3 queue without include_quiet omits quiet_items");
  dao_json_free(pstRes);

  /* 3. E3 include_quiet=true 列出 quiet triggers 精确 key 并可合法关闭 */
  {
    char acQuietKey[224];
    acQuietKey[0] = '\0';
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_queue",
                                       "{\"section\":\"triggers\",\"include_quiet\":true}", &pstRes,
                                       &stErr),
          "E3 queue section=triggers include_quiet=true ok");
    if (NULL != pstRes)
    {
      const dao_json_st *pstQi = dao_json_obj_get(pstRes, "quiet_items");
      CHECK((NULL != pstQi) && (DAO_JSON_ARR == pstQi->eType) && (pstQi->u.stArr.uLen > 0u),
            "E3 include_quiet=true returns non-empty quiet_items");
      if ((NULL != pstQi) && (DAO_JSON_ARR == pstQi->eType) && (pstQi->u.stArr.uLen > 0u))
      {
        const char *pcK = dao_st_jstr(pstQi->u.stArr.ppstItems[0], "key");
        CHECK((NULL != pcK) && (0 == strncmp(pcK, "trg:", 4u)),
              "E3 quiet_item has exact trg: key");
        if (NULL != pcK)
        {
          (void)snprintf(acQuietKey, sizeof(acQuietKey), "%s", pcK);
        }
      }
      dao_json_free(pstRes);
    }
    if ('\0' != acQuietKey[0])
    {
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"judgment\":\"%s\",\"note\":\"ack quiet trigger\"}",
                           acQuietKey);
      CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_judge",
                                         stArgs.pcData, &pstRes, &stErr),
            "E3 judge closes quiet trigger by exact key");
      dao_json_free(pstRes);

      CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_queue",
                                         "{\"section\":\"triggers\",\"include_quiet\":true}",
                                         &pstRes, &stErr),
            "E3 re-query include_quiet ok");
      CHECK(DM_FALSE == dao__arr_has_trig_key(dao_json_obj_get(pstRes, "quiet_items"), acQuietKey),
            "E3 closed quiet trigger removed from quiet_items");
      dao_json_free(pstRes);
    }
  }

  /* 获取 2 条问题 P-... ID */
  acProbId1[0] = '\0';
  acProbId2[0] = '\0';
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_problems", "{}",
                                     &pstRes, &stErr),
        "E3 list problems ok");
  if (NULL != pstRes)
  {
    const dao_json_st *pstArr = dao_json_obj_get(pstRes, "problems");
    CHECK((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (pstArr->u.stArr.uLen >= 2u),
          "E3 has at least 2 problem clusters");
    if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (pstArr->u.stArr.uLen >= 2u))
    {
      (void)snprintf(acProbId1, sizeof(acProbId1), "%s",
                     dao_st_jstr(pstArr->u.stArr.ppstItems[0], "id"));
      (void)snprintf(acProbId2, sizeof(acProbId2), "%s",
                     dao_st_jstr(pstArr->u.stArr.ppstItems[1], "id"));
    }
    dao_json_free(pstRes);
  }

  /* 4. E3 问题关单：qc 拒绝、不存在报 NOT_FOUND、缺 fix_commit 拒、带 fix_commit 关单成功 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"judgment\":\"%s\",\"answer\":{\"status\":\"\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3\","
                       "\"fix_commit\":\"a1b2c3d4\"},\"note\":\"qc attempt\"}",
                       acProbId1);
  CHECK(DAO_ERR_PERMISSION ==
            dao__wevo_call(pstCtx, "qc", "qc.blind", "dao_judge", stArgs.pcData, &pstRes, &stErr),
        "E3 qc forbidden to judge P-...");
  dao_json_free(pstRes);

  CHECK(DAO_ERR_NOT_FOUND ==
            dao__wevo_call(pstCtx, "director", "director.1", "dao_judge",
                           "{\"judgment\":\"P-does-not-exist\","
                           "\"answer\":{\"status\":\"\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3\","
                           "\"fix_commit\":\"a1b2c3d4\"},\"note\":\"missing\"}",
                           &pstRes, &stErr),
        "E3 nonexistent P-... returns DAO_ERR_NOT_FOUND");
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"judgment\":\"%s\",\"answer\":{\"status\":\"\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3\"},"
                       "\"note\":\"closing without commit\"}",
                       acProbId1);
  CHECK(DAO_ERR_GATE == dao__wevo_call(pstCtx, "director", "director.1", "dao_judge", stArgs.pcData,
                                       &pstRes, &stErr),
        "E3 closing P-... without fix_commit rejected");
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"judgment\":\"%s\",\"answer\":{\"status\":\"\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3\","
                       "\"fix_commit\":\"a1b2c3d4\"},\"note\":\"fixed in commit a1b2c3d4\"}",
                       acProbId1);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_judge", stArgs.pcData,
                                     &pstRes, &stErr),
        "E3 closing P-... with fix_commit succeeds");
  dao_json_free(pstRes);

  /* 关单后：该 P-... 状态变为 已解决；无残留 open judgment；且 E2 触发因待处理只剩 1 条而自动消失 */
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_problems",
                                     "{\"status\":\"\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3\"}",
                                     &pstRes, &stErr),
        "E3 problems filter status=已解决 ok");
  CHECK((NULL != pstRes) && (1 == dao_json_obj_get(pstRes, "count")->u.i64Val),
        "E3 closed problem reflected in dao_problems");
  dao_json_free(pstRes);

  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_judgments", "{}",
                                     &pstRes, &stErr),
        "E3 check open judgments ok");
  CHECK((NULL != pstRes) && (0 == dao_json_obj_get(pstRes, "count")->u.i64Val),
        "E3 closing P-... leaves zero open judgments");
  dao_json_free(pstRes);

  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_queue",
                                     "{\"section\":\"triggers\"}", &pstRes, &stErr),
        "E2 queue after closing 1 of 2 offscripts ok");
  CHECK(DM_FALSE == dao__arr_has_trig_key(dao_json_obj_get(pstRes, "items"), pcTrgKey),
        "E2 trigger disappears when pending offscript count drops below 2");
  dao_json_free(pstRes);

  /* 5. E3 重归因：支持同时改 reason 与 card */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"judgment\":\"%s\",\"answer\":{\"status\":\"\xe5\xbe\x85\xe5\xa4\x84\xe7\x90\x86\","
      "\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\",\"card\":\"fa-demo-alt\"},"
      "\"note\":\"re-attribute to card wrong\"}",
      acProbId2);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_judge", stArgs.pcData,
                                     &pstRes, &stErr),
        "E3 re-attribute P-... succeeds");
  dao_json_free(pstRes);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_problems",
                                     "{\"card\":\"fa-demo-alt\"}", &pstRes, &stErr),
        "E3 query re-attributed card ok");
  if (NULL != pstRes)
  {
    const dao_json_st *pstArr = dao_json_obj_get(pstRes, "problems");
    CHECK((NULL != pstArr) && (1u == pstArr->u.stArr.uLen) &&
              (0 == strcmp(dao_st_jstr(pstArr->u.stArr.ppstItems[0], "reason"),
                           "\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86")),
          "E3 problem re-attribution updates card and reason");
    dao_json_free(pstRes);
  }

  /* 6. E2 关闭触发器路径验证：再补 2 次触发后用 dao judge trg:... 关闭 */
  dao__wevo_run_offscript_review(pstCtx, "core.c", "ep3", "fa-demo-verify", stEvFile.pcData,
                                 "third miss delta");
  dao__wevo_run_offscript_review(pstCtx, "core.d", "ep4", "fa-demo-verify", stEvFile.pcData,
                                 "fourth miss epsilon");
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_queue",
                                     "{\"section\":\"triggers\"}", &pstRes, &stErr),
        "E2 queue re-triggered ok");
  CHECK(DM_TRUE == dao__arr_has_trig_key(dao_json_obj_get(pstRes, "items"), pcTrgKey),
        "E2 re-triggered after 2 new pending offscripts");
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"judgment\":\"%s\",\"note\":\"added machine gate\"}", pcTrgKey);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_judge", stArgs.pcData,
                                     &pstRes, &stErr),
        "E2 close trg:反复没照卡做 ok");
  dao_json_free(pstRes);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_queue",
                                     "{\"section\":\"triggers\"}", &pstRes, &stErr),
        "E2 queue after trigger closed ok");
  CHECK(DM_FALSE == dao__arr_has_trig_key(dao_json_obj_get(pstRes, "items"), pcTrgKey),
        "E2 closed trigger does not re-appear");
  dao_json_free(pstRes);

  /* 7. E3 陈旧「已批待写入」草稿可作废（base != now 以及 user/as-user 驳回） */
  acDraftId1[0] = '\0';
  acDraftId2[0] = '\0';
  {
    const char *pcEditContent =
        "---\\nid: shu-demo-stale\\nlayer: \xe6\x9c\xaf\\ntitle: StaleCard v2\\n"
        "parent: [fa-demo-alt]\\nuse_when: stale updated\\nnot_when: never\\n"
        "problem_types: [p1]\\npreconditions: [p1, p2]\\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\\n"
        "version: 1\\n---\\n# Card\\n\\n"
        "## \xe5\x8e\x9f\xe5\x88\x99\\n1. rule updated\\n\\n"
        "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\\n1. a\\n2. b\\n3. c\\n\\n"
        "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\\nnone\\n\\n"
        "## \xe5\x81\x9a\xe6\xb3\x95\\nupdated steps\\n\\n"
        "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\\nok\\n\\n"
        "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\\nwhy\\n\\n"
        "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
        "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\\nwarn\\n\\n"
        "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\\ntest\\n";

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"kind\":\"\xe6\x94\xb9\xe5\x8d\xa1\",\"card\":\"shu-demo-stale\","
                         "\"change\":\"\xe6\x8e\xaa\xe8\xbe\x9e\",\"what\":\"minor phrasing\","
                         "\"content\":\"%s\"}",
                         pcEditContent);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_draft", stArgs.pcData,
                                       &pstRes, &stErr),
          "E3 create draft 1 ok");
    (void)snprintf(acDraftId1, sizeof(acDraftId1), "%s", dao_st_jstr(pstRes, "draft"));
    dao_json_free(pstRes);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"draft\":\"%s\",\"decision\":\"\xe6\x89\xb9\xe5\x87\x86\","
                         "\"note\":\"approve wording\"}",
                         acDraftId1);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_approve",
                                       stArgs.pcData, &pstRes, &stErr),
          "E3 approve draft 1 to approved ok");
    dao_json_free(pstRes);

    /* 版本一致时：总监重批或普通驳回仍被拦截 */
    CHECK(DAO_ERR_GATE == dao__wevo_call(pstCtx, "director", "director.1", "dao_approve",
                                         stArgs.pcData, &pstRes, &stErr),
          "E3 re-approving already-approved draft still blocked");
    dao_json_free(pstRes);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"draft\":\"%s\",\"decision\":\"\xe9\xa9\xb3\xe5\x9b\x9e\","
                         "\"note\":\"director reject non-stale\"}",
                         acDraftId1);
    CHECK(DAO_ERR_GATE == dao__wevo_call(pstCtx, "director", "director.1", "dao_approve",
                                         stArgs.pcData, &pstRes, &stErr),
          "E3 director rejecting non-stale approved draft still blocked");
    dao_json_free(pstRes);

    /* 模拟卡片升级至 version: 2（base != now），总监 approve decision=驳回 可干净作废 */
    dao__wevo_write_card(
        stRoot.pcData, "yong/demo/shu/public/shu-demo-stale.md",
        "id: shu-demo-stale\nlayer: \xe6\x9c\xaf\ntitle: StaleCard\nparent: [fa-demo-alt]\n"
        "use_when: stale\nnot_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
        "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 2");
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_approve",
                                       stArgs.pcData, &pstRes, &stErr),
          "E3 stale approved draft (base!=now) voided via approve decision=驳回");
    CHECK((NULL != pstRes) && (DM_TRUE == dao_st_jbool(pstRes, "voided", DM_FALSE)) &&
              (0 == strcmp(dao_st_jstr(pstRes, "status"), "\xe5\xb7\xb2\xe4\xbd\x9c\xe5\xba\x9f")),
          "E3 stale draft void response has voided=true and status=已作废");
    dao_json_free(pstRes);

    /* 再建一草稿（当前版本=2），验证 user (as_user+quote) 也可驳回作废未过期已批草稿 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"kind\":\"\xe6\x94\xb9\xe5\x8d\xa1\",\"card\":\"shu-demo-stale\","
                         "\"change\":\"\xe6\x8e\xaa\xe8\xbe\x9e\",\"what\":\"phrasing v2\","
                         "\"content\":\"%s\"}",
                         pcEditContent);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_draft", stArgs.pcData,
                                       &pstRes, &stErr),
          "E3 create draft 2 ok");
    (void)snprintf(acDraftId2, sizeof(acDraftId2), "%s", dao_st_jstr(pstRes, "draft"));
    dao_json_free(pstRes);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"draft\":\"%s\",\"decision\":\"\xe6\x89\xb9\xe5\x87\x86\","
                         "\"note\":\"approve v2\"}",
                         acDraftId2);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_approve",
                                       stArgs.pcData, &pstRes, &stErr),
          "E3 approve draft 2 ok");
    dao_json_free(pstRes);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"draft\":\"%s\",\"decision\":\"\xe9\xa9\xb3\xe5\x9b\x9e\","
                         "\"note\":\"user cancel\",\"as_user\":true,\"quote\":\"\xe4\xbd\x9c\xe5\xba\x9f\xe8\xaf\xa5\xe8\x8d\x89\xe7\xa8\xbf\"}",
                         acDraftId2);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_approve",
                                       stArgs.pcData, &pstRes, &stErr),
          "E3 user relay can void approved draft");
    dao_json_free(pstRes);

    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "director.1", "dao_queue", "{}",
                                       &pstRes, &stErr),
          "E3 queue summary after voiding approved drafts ok");
    CHECK((NULL != pstRes) &&
              (0 == dao_json_obj_get(dao_json_obj_get(pstRes, "counts"), "to_write")->u.i64Val),
          "E3 to_write count drops to 0 after voiding");
    dao_json_free(pstRes);
  }

  dao_ctx_free(pstCtx);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stArgs);
  dao_sb_free(&stEvFile);
  dao_sb_free(&stRoot);
  return;
}

static bool_t dao__spec_has_param(dm_in const dao_tool_spec_st *pstSp, dm_in const char *pcName)
{
  size_t uIdx = 0u;

  if (NULL == pstSp)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstSp->uParamLen; uIdx++)
  {
    if (0 == strcmp(pstSp->pstParams[uIdx].pcName, pcName))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__wevo_find_cli_bin(dm_in const char *pcSelfBin, dm_out dao_sb_st *pstOut)
{
  char acEnv[1024];
  const char *pcSep = NULL;

  dao_sb_clear(pstOut);
  if ((DM_OK == dao_plat_getenv("DAO_TEST_BIN_PATH", acEnv, sizeof(acEnv))) &&
      (DM_TRUE == dao_plat_path_is_file(acEnv)))
  {
    (void)dao_sb_append(pstOut, acEnv);
    return DM_TRUE;
  }
  if (NULL != pcSelfBin)
  {
    pcSep = dao_path_last_sep(pcSelfBin);
    if ((NULL != pcSep) && (pcSep > pcSelfBin))
    {
      (void)dao_sb_append_n(pstOut, pcSelfBin, (size_t)(pcSep - pcSelfBin));
      (void)dao_sb_append(pstOut, "/dao.exe");
      if (DM_TRUE == dao_plat_path_is_file(pstOut->pcData))
      {
        return DM_TRUE;
      }
      dao_sb_clear(pstOut);
      (void)dao_sb_append_n(pstOut, pcSelfBin, (size_t)(pcSep - pcSelfBin));
      (void)dao_sb_append(pstOut, "/dao");
      if (DM_TRUE == dao_plat_path_is_file(pstOut->pcData))
      {
        return DM_TRUE;
      }
      dao_sb_clear(pstOut);
    }
  }
  return DM_FALSE;
}

static const dao_json_st *dao__mcp_find_tool_props(dm_in const dao_json_st *pstToolsArr,
                                                   dm_in const char *pcName)
{
  size_t uIdx = 0u;

  if ((NULL == pstToolsArr) || (DAO_JSON_ARR != pstToolsArr->eType))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstToolsArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstTool = pstToolsArr->u.stArr.ppstItems[uIdx];
    const char *pcTn = dao_st_jstr(pstTool, "name");
    if ((NULL != pcTn) && (0 == strcmp(pcTn, pcName)))
    {
      const dao_json_st *pstSchema = dao_json_obj_get(pstTool, "inputSchema");
      return (NULL != pstSchema) ? dao_json_obj_get(pstSchema, "properties") : NULL;
    }
  }
  return NULL;
}

static void dao__tc_mcp_tools_list(dm_in const char *pcSelfBin)
{
  const dao_tool_spec_st *pstBf = dao_tools_find("dao_backfill");
  const dao_tool_spec_st *pstFin = dao_tools_find("dao_finish");
  const dao_tool_spec_st *pstQ = dao_tools_find("dao_queue");
  const dao_tool_spec_st *pstGap = dao_tools_find("dao_report_gap");
  dao_sb_st stBin;
  dao_sb_st stRoot;

  /* 1. 静态参数表长度与关键参数零截断校验 */
  CHECK((NULL != pstBf) && (16u == pstBf->uParamLen), "DAO-121 dao_backfill param count == 16");
  CHECK(DM_TRUE == dao__spec_has_param(pstBf, "checklist"), "P1-1 dao_backfill has checklist");
  CHECK(DM_TRUE == dao__spec_has_param(pstBf, "not_applicable"),
        "DAO-121 dao_backfill has not_applicable");
  CHECK(DM_TRUE == dao__spec_has_param(pstBf, "problem"), "P1-1 dao_backfill has problem");
  CHECK(DM_TRUE == dao__spec_has_param(pstBf, "gate_evidence"),
        "P1-1 dao_backfill has gate_evidence");
  CHECK(DM_TRUE == dao__spec_has_param(pstBf, "waive"), "P1-1 dao_backfill has waive");

  CHECK((NULL != pstFin) && (27u == pstFin->uParamLen), "DAO-121 dao_finish param count == 27");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "not_applicable"),
        "DAO-121 dao_finish has not_applicable");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "escalation_ref"),
        "DAO-097 dao_finish has escalation_ref");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "waive"), "P1-1 dao_finish has waive");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "problem"), "P1-1 dao_finish has problem");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "gate_evidence"),
        "P1-1 dao_finish has gate_evidence");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "conversation_id"),
        "P1-1 dao_finish has conversation_id");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "host"), "P1-1 dao_finish has host");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "orchestrator"),
        "DAO-078 dao_finish has orchestrator");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "coverage"), "DAO-054 dao_finish has coverage");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "tier"), "DAO-054 dao_finish has tier");
  CHECK(DM_TRUE == dao__spec_has_param(pstFin, "doubles"), "DAO-054 dao_finish has doubles");

  CHECK((NULL != pstQ) && (6u == pstQ->uParamLen), "DAO-055 dao_queue param count == 6");
  CHECK(DM_TRUE == dao__spec_has_param(pstQ, "all"), "P1-1 dao_queue has all");
  CHECK(DM_TRUE == dao__spec_has_param(pstQ, "include_quiet"), "P1-1 dao_queue has include_quiet");
  CHECK(DM_TRUE == dao__spec_has_param(pstQ, "all_flows"), "DAO-055 dao_queue has all_flows");

  CHECK((NULL != pstGap) && (13u == pstGap->uParamLen),
        "DAO-191 dao_report_gap param count == 13 (11 + anti_overfit/strict_gate_proposal)");
  CHECK(DM_TRUE == dao__spec_has_param(pstGap, "source_chat"),
        "DAO-055 dao_report_gap has source_chat");
  CHECK(DM_TRUE == dao__spec_has_param(pstGap, "evidence"), "DAO-055 dao_report_gap has evidence");
  CHECK(DM_TRUE == dao__spec_has_param(pstGap, "boundary"), "DAO-055 dao_report_gap has boundary");
  CHECK(DM_TRUE == dao__spec_has_param(pstGap, "user_quotes"),
        "DAO-114 dao_report_gap has user_quotes");
  CHECK(DM_TRUE == dao__spec_has_param(pstGap, "anti_overfit"),
        "DAO-191 dao_report_gap has anti_overfit");
  CHECK(DM_TRUE == dao__spec_has_param(pstGap, "strict_gate_proposal"),
        "DAO-191 dao_report_gap has strict_gate_proposal");

  /* 2. 端到端 MCP tools/list JSON-RPC 2.0 实跑校验 */
  dao_sb_init(&stBin);
  dao_sb_init(&stRoot);
  if (DM_TRUE == dao__wevo_find_cli_bin(pcSelfBin, &stBin))
  {
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stSpawn;
    const char *pcReq =
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\","
        "\"params\":{\"protocolVersion\":\"2024-11-05\",\"capabilities\":{},"
        "\"clientInfo\":{\"name\":\"qa\",\"version\":\"1\"}}}\n"
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}\n";

    dao__wevo_mk_tmp("mcp_tools", &stRoot);
    dao__wevo_write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
    dao__wevo_write_file(stRoot.pcData, "yong/demo/config.toml",
                         "[export]\nrole_order = [\"director\"]\n");
    {
      const char *apcArgv[12] = {stBin.pcData, "--root",   stRoot.pcData, "--flow", "demo",
                                 "--role",     "director", "--name",      "director.qa",
                                 "mcp",        "--all-tools", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcArgv;
      stCfg.u32TimeoutMs = 5000u;
      stCfg.pcStdinData = pcReq;
      stCfg.uStdinLen = strlen(pcReq);
      CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "P1-1 spawn dao mcp ok");
      CHECK((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData),
            "P1-1 dao mcp exited 0");
      if (NULL != stSpawn.stStdout.pcData)
      {
        const char *pcLine2 = strchr(stSpawn.stStdout.pcData, '\n');
        if ((NULL != pcLine2) && ('\0' != pcLine2[1]))
        {
          dao_json_st *pstDoc = NULL;
          dao_error_st stErr;
          dao_err_clear(&stErr);
          CHECK(DAO_ERR_OK == dao_json_parse(pcLine2 + 1, &pstDoc, &stErr),
                "P1-1 MCP tools/list response valid JSON");
          if (NULL != pstDoc)
          {
            const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
            const dao_json_st *pstTools =
                (NULL != pstRes) ? dao_json_obj_get(pstRes, "tools") : NULL;
            const dao_json_st *pstPBf = dao__mcp_find_tool_props(pstTools, "dao_backfill");
            const dao_json_st *pstPFin = dao__mcp_find_tool_props(pstTools, "dao_finish");
            const dao_json_st *pstPQ = dao__mcp_find_tool_props(pstTools, "dao_queue");
            const dao_json_st *pstPGap = dao__mcp_find_tool_props(pstTools, "dao_report_gap");

            CHECK((NULL != pstPBf) && (NULL != dao_json_obj_get(pstPBf, "checklist")) &&
                      (NULL != dao_json_obj_get(pstPBf, "problem")) &&
                      (NULL != dao_json_obj_get(pstPBf, "gate_evidence")) &&
                      (NULL != dao_json_obj_get(pstPBf, "waive")),
                  "P1-1 MCP dao_backfill exposes checklist/problem/gate_evidence/waive");
            CHECK((NULL != pstPFin) && (NULL != dao_json_obj_get(pstPFin, "waive")) &&
                      (NULL != dao_json_obj_get(pstPFin, "problem")) &&
                      (NULL != dao_json_obj_get(pstPFin, "gate_evidence")) &&
                      (NULL != dao_json_obj_get(pstPFin, "coverage")) &&
                      (NULL != dao_json_obj_get(pstPFin, "tier")) &&
                      (NULL != dao_json_obj_get(pstPFin, "doubles")),
                  "P1-1 MCP dao_finish exposes waive/problem/gate_evidence/coverage/tier/doubles");
            {
              const dao_json_st *pstTierP =
                  (NULL != pstPFin) ? dao_json_obj_get(pstPFin, "tier") : NULL;
              const dao_json_st *pstDblP =
                  (NULL != pstPFin) ? dao_json_obj_get(pstPFin, "doubles") : NULL;
              CHECK((NULL != pstTierP) && (NULL != dao_json_obj_get(pstTierP, "enum")),
                    "DAO-054 MCP dao_finish.tier exposes enum");
              CHECK((NULL != pstDblP) && (NULL != dao_json_obj_get(pstDblP, "enum")),
                    "DAO-054 MCP dao_finish.doubles exposes enum");
            }
            CHECK((NULL != pstPQ) && (NULL != dao_json_obj_get(pstPQ, "all")) &&
                      (NULL != dao_json_obj_get(pstPQ, "include_quiet")) &&
                      (NULL != dao_json_obj_get(pstPQ, "all_flows")),
                  "DAO-055 MCP dao_queue exposes all/include_quiet/all_flows");
            CHECK((NULL != pstPGap) && (NULL != dao_json_obj_get(pstPGap, "source_chat")) &&
                      (NULL != dao_json_obj_get(pstPGap, "evidence")) &&
                      (NULL != dao_json_obj_get(pstPGap, "boundary")) &&
                      (NULL != dao_json_obj_get(pstPGap, "user_quotes")),
                  "DAO-114 MCP dao_report_gap exposes source_chat/evidence/boundary/user_quotes");
            dao_json_free(pstDoc);
          }
        }
        else
        {
          CHECK(DM_FALSE, "P1-1 MCP tools/list second JSON-RPC line missing");
        }
      }
      dao_spawn_res_free(&stSpawn);
    }
    (void)dm_fs_rm_rf(stRoot.pcData);
  }
  else
  {
    CHECK(DM_FALSE, "P1-1 dao CLI binary not found for MCP tools/list test");
  }
  dao_sb_free(&stRoot);
  dao_sb_free(&stBin);
  return;
}

/* ==========================================================================
 * 0.2.1 DAO-027 ~ DAO-031: 自动水位探测、双指标红区、折后胶囊、言行对账与模型体检表
 * ========================================================================== */

static void dao__tc_v021_probe_reconcile_model_stats(void)
{
  dao_sb_st stRoot;
  dao_sb_st stEvFile;
  dao_sb_st stTrFile;
  dao_sb_st stStateFile;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  char acT1[64];
  char acT2[64];
  char acT3[64];
  char acT4[64];

  dao_sb_init(&stRoot);
  dao_sb_init(&stEvFile);
  dao_sb_init(&stTrFile);
  dao_sb_init(&stStateFile);
  dao_sb_init(&stArgs);
  dao__wevo_mk_tmp("v021_probe", &stRoot);
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml", "[storage]\ngit_commit = false\n");
  dao__wevo_write_file(stRoot.pcData, "yong/demo/config.toml", "[export]\nrole_order = [\"core\"]\n");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/dao/public/dao-demo-root.md",
      "id: dao-demo-root\nlayer: \xe9\x81\x93\ntitle: Root\nparent: []\nuse_when: root\n"
      "not_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/fa/public/fa-demo-plain.md",
      "id: fa-demo-plain\nlayer: \xe6\xb3\x95\ntitle: Plain\nparent: [dao-demo-root]\n"
      "use_when: plain\nnot_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  (void)dao_plat_path_join(&stEvFile, stRoot.pcData, "out_probe.txt");
  dao__wevo_write_file(stRoot.pcData, "out_probe.txt", "probe output ok");
  (void)dao_plat_path_join(&stTrFile, stRoot.pcData, "mock_transcript.jsonl");
  (void)dao_plat_path_join(&stStateFile, stRoot.pcData, "STATE.md");
  dao__wevo_write_file(stRoot.pcData, "STATE.md",
                       "# STATE\n- Current Wave: W1\n- Hard Fact: Keep C11\n");

  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr),
        "DAO-027..031 open demo ctx ok");

  /* 1. DAO-027 + DAO-030: 自动从 DAO_TRANSCRIPT_PATH 探针采水位 + 折数 0->1 自动注入 STATE.md 胶囊 */
  dao__wevo_write_file(stRoot.pcData, "mock_transcript.jsonl",
                       "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"test-model-weak\","
                       "\"input_tokens\":80000,\"cache_read_tokens\":10000}\n");
  (void)dm_os_setenv("DAO_TRANSCRIPT_PATH", stTrFile.pcData);
  (void)dm_os_setenv("DAO_STATE_FILE", stStateFile.pcData);

  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p1", "dao_start_task",
                                     "{\"episode\":\"ep-p1\",\"subtask\":\"s1\","
                                     "\"goal\":\"自动探针与胶囊\",\"kind\":\"固定\"}",
                                     &pstRes, &stErr),
        "DAO-027 start_task with DAO_TRANSCRIPT_PATH ok");
  (void)snprintf(acT1, sizeof(acT1), "%s", dao_st_jstr(pstRes, "task"));
  CHECK((NULL != pstRes) && (0 == strcmp(dao_st_jstr(pstRes, "context_zone"), "GREEN")),
        "DAO-027 start_task auto-probes GREEN zone from transcript");
  dao_json_free(pstRes);

  /* 模拟上下文发生第 1 次折叠 -> dao_status 自动注入 <=2KB post_compact_capsule */
  dao__wevo_write_file(stRoot.pcData, "mock_transcript.jsonl",
                       "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"test-model-weak\","
                       "\"input_tokens\":80000,\"cache_read_tokens\":10000}\n"
                       "{\"type\":\"CHECKPOINT\",\"content\":\"CONTEXT_SUMMARY\"}\n");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acT1);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p1", "dao_status", stArgs.pcData,
                                     &pstRes, &stErr),
        "DAO-030 status after compaction ok");
  if (NULL != pstRes)
  {
    const char *pcCap = dao_st_jstr(pstRes, "post_compact_capsule");
    const dao_json_st *pstDet = dao_json_obj_get(pstRes, "compact_detected");
    CHECK((NULL != pstDet) && (DM_TRUE == pstDet->u.bVal) && (NULL != pcCap) &&
              (NULL != strstr(pcCap, "Hard Fact: Keep C11")) && (strlen(pcCap) <= 2048u),
          "DAO-030 post_compact_capsule injected (<=2048B) containing STATE.md facts");
    dao_json_free(pstRes);
  }

  /* 2. DAO-028: 模拟 compact_count=5 -> finish 触发 RED_ZONE_HANDOFF_REQUIRED（单步 select 未看卡仍触发 MISMATCH） */
  dao__wevo_write_file(stRoot.pcData, "mock_transcript.jsonl",
                       "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"test-model-red\","
                       "\"input_tokens\":120000,\"compact_count\":5}\n");
  dao__wevo_select_chain(pstCtx, "core.p1", acT1, "dao-demo-root", "fa-demo-plain");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}", acT1,
                       stEvFile.pcData);
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p1", "dao_finish", stArgs.pcData,
                                     &pstRes, &stErr),
        "DAO-028 finish at compact=5 ok");
  if (NULL != pstRes)
  {
    CHECK(0 == strcmp(dao_st_jstr(pstRes, "handoff_alert"), "RED_ZONE_HANDOFF_REQUIRED"),
          "DAO-028 compact>=5 triggers RED_ZONE_HANDOFF_REQUIRED");
    CHECK(0 == strcmp(dao_st_jstr(pstRes, "claim_vs_actual"), "MISMATCH"),
          "DAO-031 single-step dao_select without dao_view triggers claim_vs_actual=MISMATCH");
    dao_json_free(pstRes);
  }

  /* 3. DAO-046: 0 次压缩但 current_context=450000 -> 保持 GREEN + 仅发 PRE_COMPACT_SYNC_ADVISED（绝不锁红！） */
  dao__wevo_write_file(stRoot.pcData, "mock_transcript.jsonl",
                       "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"test-model-big\","
                       "\"input_tokens\":450000}\n");
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p2", "dao_start_task",
                                     "{\"episode\":\"ep-p2\",\"subtask\":\"s1\","
                                     "\"goal\":\"零压高实时量测试\",\"kind\":\"固定\"}",
                                     &pstRes, &stErr),
        "DAO-046 start_task at 0-compact 450k live context ok");
  if (NULL != pstRes)
  {
    const char *pcHandoff = dao_st_jstr(pstRes, "handoff_alert");
    const char *pcPreAlert = dao_st_jstr(pstRes, "pre_compact_alert");
    (void)snprintf(acT2, sizeof(acT2), "%s", dao_st_jstr(pstRes, "task"));
    CHECK((0 == strcmp(dao_st_jstr(pstRes, "context_zone"), "GREEN")) &&
              (NULL != pcPreAlert) && (0 == strcmp(pcPreAlert, "PRE_COMPACT_SYNC_ADVISED")) &&
              (NULL == pcHandoff),
          "DAO-046 0-compact 450k live context stays GREEN + PRE_COMPACT_SYNC_ADVISED (no RED lock)");
    dao_json_free(pstRes);
  }

  /* 4. DAO-031: 绿区 3 笔任务高频言行偏差/失败 -> dao_model_stats 标 REPORT_MODEL_WEAK_TO_USER（只上报不自切） */
  (void)dm_os_unsetenv("DAO_TRANSCRIPT_PATH");
  (void)dm_os_unsetenv("DAO_STATE_FILE");
  {
    int iK = 0;
    for (iK = 0; iK < 3; iK++)
    {
      char acEp[32];
      char *pcTid = (0 == iK) ? acT3 : acT4;
      (void)snprintf(acEp, sizeof(acEp), "ep-m%d", iK + 1);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"episode\":\"%s\",\"subtask\":\"ms\",\"goal\":\"模型体检%d\","
                           "\"kind\":\"固定\",\"model\":\"weak-model-x\"}",
                           acEp, iK + 1);
      CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.weak", "dao_start_task",
                                         stArgs.pcData, &pstRes, &stErr),
            "DAO-031 start green-zone weak-model task ok");
      (void)snprintf(pcTid, 64u, "%s", dao_st_jstr(pstRes, "task"));
      dao_json_free(pstRes);
      /* 刻意不 dao_view 直接单步 dao_select 并交回，制造 100% 言行偏差 */
      dao__wevo_select_chain(pstCtx, "core.weak", pcTid, "dao-demo-root", "fa-demo-plain");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
                           "\"model\":\"weak-model-x\"}",
                           pcTid, stEvFile.pcData);
      CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.weak", "dao_finish", stArgs.pcData,
                                         &pstRes, &stErr),
            "DAO-031 finish weak-model task ok");
      dao_json_free(pstRes);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"task\":\"%s\",\"verdict\":\"退回\",\"note\":\"绿区漏步\"}", pcTid);
      CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "qc", "qc.m", "dao_review", stArgs.pcData, &pstRes,
                                         &stErr),
            "DAO-031 review weak-model task fail ok");
      dao_json_free(pstRes);
    }
  }
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "dir.m", "dao_model_stats",
                                     "{\"model\":\"weak-model-x\"}", &pstRes, &stErr),
        "DAO-031 dao_model_stats query ok");
  if (NULL != pstRes)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstRes, "items");
    const dao_json_st *pstRow = ((NULL != pstItems) && (DAO_JSON_ARR == pstItems->eType) &&
                                 (pstItems->u.stArr.uLen >= 1u))
                                    ? pstItems->u.stArr.ppstItems[0]
                                    : NULL;
    const char *pcPol = dao_st_jstr(pstRes, "policy");
    const char *pcFlag = (NULL != pstRow) ? dao_st_jstr(pstRow, "flag") : NULL;
    const char *pcAct = (NULL != pstRow) ? dao_st_jstr(pstRow, "action") : NULL;
    CHECK((NULL != pcPol) && (0 == strcmp(pcPol, "report_to_user_only_never_auto_switch")),
          "DAO-031 model_stats policy enforces report_to_user_only_never_auto_switch");
    CHECK((NULL != pcFlag) && (0 == strcmp(pcFlag, "REPORT_MODEL_WEAK_TO_USER")) &&
              (NULL != pcAct) && (0 == strcmp(pcAct, "report_to_user_only")),
          "DAO-031 weak model in green zone emits REPORT_MODEL_WEAK_TO_USER (report_to_user_only)");
    dao_json_free(pstRes);
  }

  (void)acT2;
  dao_ctx_free(pstCtx);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stArgs);
  dao_sb_free(&stStateFile);
  dao_sb_free(&stTrFile);
  dao_sb_free(&stEvFile);
  dao_sb_free(&stRoot);
  return;
}

/* DAO-036 #1: model-stats 按岗位大类聚合（核心·P3-A + 核心·w0 -> 核心）及 --role 精确/前缀过滤 */
static void dao__tc_v021_model_stats_role_class_agg(void)
{
  dao_sb_st stRoot;
  dao_sb_st stEvFile;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  const char *apcPosts[5] = {
      "\xe6\xa0\xb8\xe5\xbf\x83\xc2\xb7P3-A",             /* 核心·P3-A */
      "\xe6\xa0\xb8\xe5\xbf\x83\xc2\xb7w0",               /* 核心·w0 */
      "\xe6\xa0\xb8\xe5\xbf\x83\xef\xbc\x88\xe5\xa4\x87\xef\xbc\x89", /* 核心（备） */
      "\xe7\xbc\x96\xe5\xaf\xbc\xc2\xb7\xe7\x94\xb2",     /* 编导·甲 */
      "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7mac"               /* 总监·mac */
  };
  size_t uI = 0u;

  dao_sb_init(&stRoot);
  dao_sb_init(&stEvFile);
  dao_sb_init(&stArgs);
  dao__wevo_mk_tmp("mstats_agg", &stRoot);
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  dao__wevo_write_file(stRoot.pcData, "yong/demo/config.toml",
                       "[gate]\nstrict_no_waive = []\n[export]\nrole_order = [\"core\"]\n");
  dao__wevo_write_file(stRoot.pcData, "ev_agg.txt", "ok evidence\n");
  (void)dao_plat_path_join(&stEvFile, stRoot.pcData, "ev_agg.txt");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/dao/public/dao-demo-root.md",
      "id: dao-demo-root\nlayer: \xe9\x81\x93\ntitle: Root\nparent: []\nuse_when: root\n"
      "not_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr),
        "DAO-036 #1 open ctx ok");
  for (uI = 0u; uI < 5u; uI++)
  {
    const char *pcRoleArg = (4u == uI) ? "director" : "post";
    char acTid[64];
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-agg-%zu\",\"subtask\":\"agg\",\"goal\":\"聚合测试%zu\","
                         "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"model\":\"agg-model-a\"}",
                         uI + 1u, uI + 1u);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, pcRoleArg, apcPosts[uI], "dao_start_task",
                                       stArgs.pcData, &pstRes, &stErr),
          "DAO-036 #1 start task ok");
    (void)snprintf(acTid, sizeof(acTid), "%s", dao_st_jstr(pstRes, "task"));
    dao_json_free(pstRes);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-demo-root\",\"task\":\"%s\"}", acTid);
    (void)dao__wevo_call(pstCtx, pcRoleArg, apcPosts[uI], "dao_view", stArgs.pcData, &pstRes,
                         &stErr);
    dao_json_free(pstRes);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs, "{\"task\":\"%s\",\"card\":\"dao-demo-root\",\"preconditions\":[1,2]}", acTid);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, pcRoleArg, apcPosts[uI], "dao_select",
                                       stArgs.pcData, &pstRes, &stErr),
          "DAO-036 #1 select ok");
    dao_json_free(pstRes);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
                         "\"model\":\"agg-model-a\"}",
                         acTid, stEvFile.pcData);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, pcRoleArg, apcPosts[uI], "dao_finish",
                                       stArgs.pcData, &pstRes, &stErr),
          "DAO-036 #1 finish ok");
    dao_json_free(pstRes);
  }

  /* 1. 全量聚合: 5 笔实例名任务应聚合为 3 个岗位大类（核心=3、编导=1、总监=1） */
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "dir.agg", "dao_model_stats",
                                     "{\"model\":\"agg-model-a\"}", &pstRes, &stErr),
        "DAO-036 #1 dao_model_stats all ok");
  if (NULL != pstRes)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstRes, "items");
    int64 i64Core = 0;
    int64 i64Dir = 0;
    int64 i64Boss = 0;
    CHECK((NULL != pstItems) && (DAO_JSON_ARR == pstItems->eType) &&
              (3u == pstItems->u.stArr.uLen),
          "DAO-036 #1 5 instance tasks aggregated into 3 role-class rows");
    for (uI = 0u; (NULL != pstItems) && (uI < pstItems->u.stArr.uLen); uI++)
    {
      const dao_json_st *pstIt = pstItems->u.stArr.ppstItems[uI];
      const char *pcR = dao_st_jstr(pstIt, "role");
      const dao_json_st *pstTot = dao_json_obj_get(pstIt, "total_tasks");
      int64 i64N = ((NULL != pstTot) && (DAO_JSON_INT == pstTot->eType)) ? pstTot->u.i64Val : 0;
      if ((NULL != pcR) && (0 == strcmp(pcR, "\xe6\xa0\xb8\xe5\xbf\x83")))
      {
        i64Core = i64N;
      }
      else if ((NULL != pcR) && (0 == strcmp(pcR, "\xe7\xbc\x96\xe5\xaf\xbc")))
      {
        i64Dir = i64N;
      }
      else if ((NULL != pcR) && (0 == strcmp(pcR, "\xe6\x80\xbb\xe7\x9b\x91")))
      {
        i64Boss = i64N;
      }
    }
    CHECK(3 == i64Core, "DAO-036 #1 核心·P3-A + 核心·w0 + 核心（备） merged into (agg-model-a, 核心) count=3");
    CHECK(1 == i64Dir, "DAO-036 #1 编导·甲 aggregated into 编导 count=1");
    CHECK(1 == i64Boss, "DAO-036 #1 总监·mac aggregated into 总监 count=1");
    dao_json_free(pstRes);
  }

  /* 2. --role 大类/前缀过滤与精确实例名过滤 */
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "dir.agg", "dao_model_stats",
                                     "{\"model\":\"agg-model-a\",\"role\":\"\xe6\xa0\xb8\xe5\xbf\x83\"}",
                                     &pstRes, &stErr),
        "DAO-036 #1 filter by role class 核心 ok");
  if (NULL != pstRes)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstRes, "items");
    const dao_json_st *pstRow = ((NULL != pstItems) && (1u == pstItems->u.stArr.uLen))
                                    ? pstItems->u.stArr.ppstItems[0]
                                    : NULL;
    const dao_json_st *pstTot = (NULL != pstRow) ? dao_json_obj_get(pstRow, "total_tasks") : NULL;
    CHECK((NULL != pstTot) && (3 == pstTot->u.i64Val),
          "DAO-036 #1 role filter 核心 matches all 3 核心* tasks");
    dao_json_free(pstRes);
  }
  CHECK(DAO_ERR_OK == dao__wevo_call(
                          pstCtx, "director", "dir.agg", "dao_model_stats",
                          "{\"model\":\"agg-model-a\",\"role\":\"\xe6\xa0\xb8\xe5\xbf\x83\xc2\xb7P3-A\"}",
                          &pstRes, &stErr),
        "DAO-036 #1 filter by exact instance 核心·P3-A ok");
  if (NULL != pstRes)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstRes, "items");
    const dao_json_st *pstRow = ((NULL != pstItems) && (1u == pstItems->u.stArr.uLen))
                                    ? pstItems->u.stArr.ppstItems[0]
                                    : NULL;
    const dao_json_st *pstTot = (NULL != pstRow) ? dao_json_obj_get(pstRow, "total_tasks") : NULL;
    CHECK((NULL != pstTot) && (1 == pstTot->u.i64Val),
          "DAO-036 #1 exact role filter 核心·P3-A matches 1 task");
    dao_json_free(pstRes);
  }

  dao_ctx_free(pstCtx);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stArgs);
  dao_sb_free(&stEvFile);
  dao_sb_free(&stRoot);
  return;
}

/* DAO-036 #5: CLI 嵌套门禁证据保留短横线 + 交账失败必须向 stderr 输出清晰提示 */
static void dao__tc_v021_cli_hyphen_gate_and_stderr(dm_in const char *pcSelfBin)
{
  dao_sb_st stBin;
  dao_sb_st stRoot;
  dao_sb_st stOutFile;
  dao_sb_st stTaskArg;
  dao_sb_st stOutArg;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  dao_json_st *pstDoc = NULL;
  dao_error_st stErr;
  char acTaskId[64];

  dao_sb_init(&stBin);
  dao_sb_init(&stRoot);
  dao_sb_init(&stOutFile);
  dao_sb_init(&stTaskArg);
  dao_sb_init(&stOutArg);
  acTaskId[0] = '\0';

  if (DM_FALSE == dao__wevo_find_cli_bin(pcSelfBin, &stBin))
  {
    dao_sb_free(&stOutArg);
    dao_sb_free(&stTaskArg);
    dao_sb_free(&stOutFile);
    dao_sb_free(&stRoot);
    dao_sb_free(&stBin);
    return;
  }

  dao__wevo_mk_tmp("cli_gate", &stRoot);
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml",
                       "[cards]\nwarn_bytes = 10240\n[gate]\nstrict_no_waive = []\n");
  dao__wevo_write_file(stRoot.pcData, "yong/vid-cli/config.toml",
                       "[gate]\nstrict_no_waive = [\"G-vid-no-watermark\"]\n");
  dao__wevo_write_file(stRoot.pcData, "out_vid.mp4", "fake mp4 artifact\n");
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "out_vid.mp4");
  dao__wevo_write_card(
      stRoot.pcData, "yong/vid-cli/dao/public/dao-vid-cli.md",
      "id: dao-vid-cli\nlayer: \xe9\x81\x93\ntitle: VidGate\nparent: []\nuse_when: vid\n"
      "not_when: never\nproblem_types: [p1]\npreconditions: [p1, p2]\n"
      "gates: [G-vid-no-watermark, G-vid-loudness-lufs]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1");

  /* 1. start-task */
  {
    const char *apcStart[] = {stBin.pcData, "--root",   stRoot.pcData,
                              "--flow",     "vid-cli",  "--role",
                              "\xe5\xb2\x97\xe4\xbd\x8d", "--name",
                              "\xe7\x94\xbb\xe9\x9d\xa2\xc2\xb7v1", "start-task",
                              "episode=ep01", "subtask=cut", "goal=verify_hyphen_gates",
                              "kind=\xe5\x9b\xba\xe5\xae\x9a", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = stBin.pcData;
    stCfg.ppcArgv = apcStart;
    stCfg.u32TimeoutMs = 5000u;
    CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "DAO-036 #5 CLI start-task ok");
    CHECK((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData),
          "DAO-036 #5 CLI start-task exits 0");
    if (NULL != stRes.stStdout.pcData)
    {
      dao_err_clear(&stErr);
      if ((DAO_ERR_OK == dao_json_parse(stRes.stStdout.pcData, &pstDoc, &stErr)) &&
          (NULL != pstDoc))
      {
        const char *pcT = dao_st_jstr(pstDoc, "task");
        if (NULL != pcT)
        {
          (void)snprintf(acTaskId, sizeof(acTaskId), "%s", pcT);
        }
        dao_json_free(pstDoc);
        pstDoc = NULL;
      }
    }
    dao_spawn_res_free(&stRes);
  }
  CHECK('\0' != acTaskId[0], "DAO-036 #5 got CLI task id");

  if ('\0' != acTaskId[0])
  {
    (void)dao_sb_appendf(&stTaskArg, "task=%s", acTaskId);
    (void)dao_sb_appendf(&stOutArg, "outputs=%s", stOutFile.pcData);

    /* view + select */
    {
      const char *apcView[] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "vid-cli",
                               "--role", "\xe5\xb2\x97\xe4\xbd\x8d", "--name",
                               "\xe7\x94\xbb\xe9\x9d\xa2\xc2\xb7v1", "view", "dao-vid-cli",
                               stTaskArg.pcData, NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcView;
      stCfg.u32TimeoutMs = 5000u;
      (void)dao_plat_spawn_sync(&stCfg, &stRes);
      dao_spawn_res_free(&stRes);
    }
    {
      const char *apcSel[] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "vid-cli",
                              "--role", "\xe5\xb2\x97\xe4\xbd\x8d", "--name",
                              "\xe7\x94\xbb\xe9\x9d\xa2\xc2\xb7v1", "select", stTaskArg.pcData,
                              "card=dao-vid-cli", "preconditions=[1,2]", "reason=check_gates",
                              NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcSel;
      stCfg.u32TimeoutMs = 5000u;
      CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
            "DAO-036 #5 CLI select dao-vid-cli ok");
      dao_spawn_res_free(&stRes);
    }

    /* 2a. 缺证据 finish -> 必须返回 1 且 stderr 打印清晰 GATE_EVIDENCE_MISSING */
    {
      const char *apcFail[] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "vid-cli",
                               "--role", "\xe5\xb2\x97\xe4\xbd\x8d", "--name",
                               "\xe7\x94\xbb\xe9\x9d\xa2\xc2\xb7v1", "finish", stTaskArg.pcData,
                               "--quick", stOutArg.pcData, NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcFail;
      stCfg.u32TimeoutMs = 5000u;
      CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "DAO-036 #5 CLI missing-gate finish");
      CHECK(1 == stRes.i64ExitCode, "DAO-036 #5 missing-gate finish exits 1");
      CHECK((NULL != stRes.stStderr.pcData) &&
                (NULL != strstr(stRes.stStderr.pcData, "GATE_EVIDENCE_MISSING")) &&
                (NULL != strstr(stRes.stStderr.pcData, "G-vid-no-watermark")),
            "DAO-036 #5 missing-gate finish prints GATE_EVIDENCE_MISSING to stderr");
      dao_spawn_res_free(&stRes);
    }

    /* 2b. POST 单方面 waive 严格门禁 -> 返回 1 且 stderr 同时打印 error 与 hint */
    {
      const char *apcWaive[] = {
          stBin.pcData, "--root", stRoot.pcData, "--flow", "vid-cli", "--role",
          "\xe5\xb2\x97\xe4\xbd\x8d", "--name", "\xe7\x94\xbb\xe9\x9d\xa2\xc2\xb7v1", "finish",
          stTaskArg.pcData, "--quick", stOutArg.pcData,
          "--waive.G-vid-no-watermark=skip_for_test",
          "evidence.G-vid-loudness-lufs=ffmpeg lufs -14.0 LUFS", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcWaive;
      stCfg.u32TimeoutMs = 5000u;
      CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "DAO-036 #5 CLI strict-waive finish");
      CHECK(1 == stRes.i64ExitCode, "DAO-036 #5 strict-waive finish exits 1");
      CHECK((NULL != stRes.stStderr.pcData) &&
                (NULL != strstr(stRes.stStderr.pcData, "STRICT_GATE_WAIVE_FORBIDDEN")) &&
                (NULL != strstr(stRes.stStderr.pcData, "hint:")),
            "DAO-036 #5 strict-waive finish prints STRICT_GATE_WAIVE_FORBIDDEN and hint to stderr");
      dao_spawn_res_free(&stRes);
    }

    /* 2c. 传入带短横线 evidence.G-vid-no-watermark=... 与 --gate-evidence.G-vid-loudness-lufs=... -> 成功且短横线原样保留 */
    {
      const char *apcOk[] = {
          stBin.pcData, "--root", stRoot.pcData, "--flow", "vid-cli", "--role",
          "\xe5\xb2\x97\xe4\xbd\x8d", "--name", "\xe7\x94\xbb\xe9\x9d\xa2\xc2\xb7v1", "finish",
          stTaskArg.pcData, "--quick", stOutArg.pcData,
          "evidence.G-vid-no-watermark=ok: verified 0 watermarks",
          "--gate-evidence.G-vid-loudness-lufs=ffmpeg loudnorm -14.0 LUFS", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcOk;
      stCfg.u32TimeoutMs = 5000u;
      CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "DAO-036 #5 CLI hyphen-gate finish");
      CHECK((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData),
            "DAO-036 #5 CLI hyphen-gate finish exits 0");
      if (NULL != stRes.stStdout.pcData)
      {
        dao_err_clear(&stErr);
        if ((DAO_ERR_OK == dao_json_parse(stRes.stStdout.pcData, &pstDoc, &stErr)) &&
            (NULL != pstDoc))
        {
          const dao_json_st *pstGe = dao_json_obj_get(pstDoc, "gate_evidence");
          const char *pcW = (NULL != pstGe) ? dao_st_jstr(pstGe, "G-vid-no-watermark") : NULL;
          const char *pcL = (NULL != pstGe) ? dao_st_jstr(pstGe, "G-vid-loudness-lufs") : NULL;
          CHECK((NULL != pcW) && (0 == strcmp(pcW, "ok: verified 0 watermarks")),
                "DAO-036 #5 evidence.G-vid-no-watermark preserves hyphens verbatim");
          CHECK((NULL != pcL) && (0 == strcmp(pcL, "ffmpeg loudnorm -14.0 LUFS")),
                "DAO-036 #5 --gate-evidence.G-vid-loudness-lufs preserves gate hyphens verbatim");
          dao_json_free(pstDoc);
          pstDoc = NULL;
        }
      }
      dao_spawn_res_free(&stRes);
    }
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stOutArg);
  dao_sb_free(&stTaskArg);
  dao_sb_free(&stOutFile);
  dao_sb_free(&stRoot);
  dao_sb_free(&stBin);
  return;
}

static int dao__find_first_jsonl_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao_sb_st *pstOut = (dao_sb_st *)pvUser;
  size_t uLen = (NULL != pcName) ? strlen(pcName) : 0u;

  (void)iType;
  if ((uLen > 6u) && (0 == strcmp(pcName + (uLen - 6u), ".jsonl")))
  {
    (void)dao_sb_append(pstOut, pcName);
    return 1;
  }
  return 0;
}

static void dao__unset_probe_env(void)
{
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
  return;
}

/* DAO-046: 两块独立仪表盘、防 strstr 假阳性、ANTIGRAVITY_CONVERSATION_ID/显式ID定位、
 * Codex 原生 JSONL 解析、probe_adapter 统一契约与 status --brief 去硬编码校验 */
static void dao__tc_dao046_two_gauges_and_hosts(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stAgyDir;
  dao_sb_st stCodexHome;
  dao_sb_st stWorkDir;
  dao_sb_st stPath;
  dao_sb_st stArgs;
  dao_sb_st stBin;
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  dao_cfg_ctx_health_st stHealth;
  dao_probe_locate_req_st stLoc;
  dao_probe_res_st stProbe;
  char acSrc[32];
  char acTaskId[64];

  acTaskId[0] = '\0';
  dao__unset_probe_env();
  dao_sb_init(&stRoot);
  dao__wevo_mk_tmp("dao046", &stRoot);
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml",
                       "[cards]\nwarn_bytes = 10240\n"
                       "[context_health]\nyellow_compacts = 3\nred_compacts = 5\n"
                       "pre_compact_warn_tokens = 400000\n");
  dao__wevo_write_file(stRoot.pcData, "yong/demo-flow/config.toml",
                       "[export]\nrole_order = [\"core\"]\n");
  dao_sb_init(&stAgyDir);
  dao_sb_init(&stCodexHome);
  dao_sb_init(&stWorkDir);
  dao_sb_init(&stPath);
  dao_sb_init(&stArgs);
  dao_sb_init(&stBin);

  memset(&stHealth, 0, sizeof(stHealth));
  stHealth.u32YellowCompacts = 3u;
  stHealth.u32RedCompacts = 5u;
  stHealth.u64PreCompactWarnTokens = 400000u;
  stHealth.u64YellowPeakTokens = 250000u;
  stHealth.u64RedPeakTokens = 400000u;

  (void)dao_sb_appendf(&stAgyDir, "%s/agy_appdata", stRoot.pcData);
  (void)dao_sb_appendf(&stCodexHome, "%s/codex_home", stRoot.pcData);
  (void)dao_sb_appendf(&stWorkDir, "%s/work_proj", stRoot.pcData);
  (void)dm_fs_mkdir_p(stWorkDir.pcData, 0755);

  /* 1. 正文含 CONTEXT_SUMMARY 与 Resuming from a compaction -> 0 假阳性 */
  dao__wevo_write_file(
      stAgyDir.pcData, "brain/conv-fp-001/.system_generated/logs/transcript.jsonl",
      "{\"type\":\"USER_MESSAGE\",\"content\":\"请排查 CONTEXT_SUMMARY 和 Resuming from a compaction 假阳性\"}\n"
      "{\"type\":\"PLANNER_RESPONSE\",\"source\":\"MODEL\",\"model\":\"gemini-4-neon\","
      "\"input_tokens\":50000,\"cache_read_tokens\":100000,"
      "\"content\":\"代码里提到了 CONTEXT_SUMMARY 和 Resuming from a compaction 关键词\"}\n");
  (void)dm_os_setenv("ANTIGRAVITY_APP_DATA_DIR", stAgyDir.pcData);
  (void)dm_os_setenv("ANTIGRAVITY_CONVERSATION_ID", "conv-fp-001");
  memset(&stLoc, 0, sizeof(stLoc));
  CHECK((DM_TRUE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc)) &&
            (0 == strcmp(acSrc, "antigravity_env")),
        "DAO-046 #1 ANTIGRAVITY_CONVERSATION_ID + ANTIGRAVITY_APP_DATA_DIR auto-locate ok");
  CHECK(DM_TRUE == dao_probe_scan_transcript(stPath.pcData, &stHealth, &stProbe),
        "DAO-046 #1 scan transcript ok");
  CHECK((0u == stProbe.u32Compacts) && (150000u == stProbe.u64CurrentContext) &&
            (150000u == stProbe.u64PeakContext) && (DAO_ZONE_GREEN == stProbe.eZone) &&
            (DM_FALSE == stProbe.bPreCompactWarn),
        "DAO-046 #3 prose CONTEXT_SUMMARY / Resuming from a compaction produces 0 false positives");
  dao_sb_free(&stPath);

  /* 2. 真实 Antigravity CHECKPOINT + 压前 51 万 -> 压后 2.9 万（表 1 回落解除提醒，表 2 = 1 绿区） */
  dao__wevo_write_file(
      stAgyDir.pcData, "brain/conv-compact-002/.system_generated/logs/transcript.jsonl",
      "{\"type\":\"PLANNER_RESPONSE\",\"source\":\"MODEL\",\"model\":\"gemini-4-neon\","
      "\"input_tokens\":110000,\"cache_read_tokens\":400000}\n"
      "{\"type\":\"CHECKPOINT\",\"source\":\"SYSTEM\",\"status\":\"DONE\"}\n"
      "{\"type\":\"PLANNER_RESPONSE\",\"source\":\"MODEL\",\"model\":\"gemini-4-neon\","
      "\"input_tokens\":9000,\"cache_read_tokens\":20000}\n");
  /* 清除环境变量，仅靠显式 conversation_id 定位（模拟常驻 MCP 场景） */
  (void)dm_os_unsetenv("ANTIGRAVITY_CONVERSATION_ID");
  memset(&stLoc, 0, sizeof(stLoc));
  stLoc.pcConversationId = "conv-compact-002";
  CHECK((DM_TRUE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc)) &&
            (0 == strcmp(acSrc, "antigravity_exact")),
        "DAO-046 #2 explicit conversation_id locates Antigravity transcript without env");
  CHECK(DM_TRUE == dao_probe_scan_transcript(stPath.pcData, &stHealth, &stProbe),
        "DAO-046 #4 scan pre-510k -> CHECKPOINT -> post-29k ok");
  CHECK((1u == stProbe.u32Compacts) && (29000u == stProbe.u64CurrentContext) &&
            (510000u == stProbe.u64PeakContext) && (DAO_ZONE_GREEN == stProbe.eZone) &&
            (DM_FALSE == stProbe.bPreCompactWarn),
        "DAO-046 #4 post-compact drops current_context=29k (clears warn), keeps peak=510k & compact=1 GREEN");
  dao_sb_free(&stPath);

  /* 3. 表 2 三色分区：0-2 绿、3-4 黄、>=5 红（独立于 peak） */
  CHECK(DAO_ZONE_GREEN == dao_probe_eval_zone(2u, 900000u, &stHealth),
        "DAO-046 #4 compact=2 with 900k peak stays GREEN");
  CHECK(DAO_ZONE_YELLOW == dao_probe_eval_zone(3u, 50000u, &stHealth),
        "DAO-046 #4 compact=3 is YELLOW");
  CHECK(DAO_ZONE_YELLOW == dao_probe_eval_zone(4u, 50000u, &stHealth),
        "DAO-046 #4 compact=4 is YELLOW");
  CHECK(DAO_ZONE_RED == dao_probe_eval_zone(5u, 20000u, &stHealth),
        "DAO-046 #4 compact=5 is RED");

  /* 4. 压满 5 次在 dao_start_task 触发新版大白话 RED_ZONE_HANDOFF_REQUIRED + 显式 conversation_id 透传 */
  dao__wevo_write_file(
      stAgyDir.pcData, "brain/conv-red-005/.system_generated/logs/transcript.jsonl",
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"gemini-4-neon\",\"input_tokens\":32000,\"cache_read_tokens\":8000}\n");
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo-flow", &pstCtx, &stErr),
        "DAO-046 ctx open ok");
  /* DAO-059 锁 3：红区须显式 handover=true 放行以核验探针红区回显 */
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p46", "dao_start_task",
                                     "{\"episode\":\"ep-46\",\"subtask\":\"s46\","
                                     "\"goal\":\"验证显式会话ID与红区文案\",\"kind\":\"固定\","
                                     "\"conversation_id\":\"conv-red-005\",\"handover\":true}",
                                     &pstRes, &stErr),
        "DAO-046 dao_start_task with explicit conversation_id ok");
  if (NULL != pstRes)
  {
    dao_sb_st stSer;
    dao_sb_init(&stSer);
    (void)dao_json_serialize(pstRes, DM_FALSE, &stSer);
    (void)snprintf(acTaskId, sizeof(acTaskId), "%s", dao_st_jstr(pstRes, "task"));
    CHECK((0 == strcmp(dao_st_jstr(pstRes, "context_zone"), "RED")) &&
              (0 == strcmp(dao_st_jstr(pstRes, "handoff_alert"), "RED_ZONE_HANDOFF_REQUIRED")) &&
              (0 == strcmp(dao_st_jstr(pstRes, "probe_source"), "antigravity_exact")) &&
              (NULL != strstr(stSer.pcData, "请眼前最小活收口后写独立岗位交接单")) &&
              (NULL != strstr(stSer.pcData, "由管理者自主调度同模型 0 压缩新会话接班")),
          "DAO-046 RED_ZONE_HANDOFF_REQUIRED carries updated autonomous handoff wording & current_context");
    dao_sb_free(&stSer);
    dao_json_free(pstRes);
  }

  /* 5. dao_usage 透传 conversation_id 采样 + dao_status --brief 统一用 dao_probe_eval_zone & 输出 PRE_COMPACT_SYNC_ADVISED */
  dao__wevo_write_file(
      stAgyDir.pcData, "brain/conv-prewarn-450k/.system_generated/logs/transcript.jsonl",
      "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"gemini-4-neon\","
      "\"input_tokens\":50000,\"cache_read_tokens\":400000}\n");
  CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p46b", "dao_start_task",
                                     "{\"episode\":\"ep-46b\",\"subtask\":\"s46b\","
                                     "\"goal\":\"验证压前整理提醒\",\"kind\":\"固定\"}",
                                     &pstRes, &stErr),
        "DAO-046 start_task for pre-compact status brief ok");
  if (NULL != pstRes)
  {
    char acTask2[64];
    (void)snprintf(acTask2, sizeof(acTask2), "%s", dao_st_jstr(pstRes, "task"));
    dao_json_free(pstRes);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"conversation_id\":\"conv-prewarn-450k\"}",
                         acTask2);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p46b", "dao_usage", stArgs.pcData,
                                       &pstRes, &stErr),
          "DAO-046 dao_usage probes via explicit conversation_id ok");
    if (NULL != pstRes)
    {
      CHECK((0 == strcmp(dao_st_jstr(pstRes, "context_zone"), "GREEN")) &&
                (0 == strcmp(dao_st_jstr(pstRes, "pre_compact_alert"), "PRE_COMPACT_SYNC_ADVISED")) &&
                (NULL == dao_st_jstr(pstRes, "handoff_alert")),
            "DAO-046 dao_usage with 450k live context outputs GREEN + PRE_COMPACT_SYNC_ADVISED");
      dao_json_free(pstRes);
    }
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p46b", "dao_status",
                                       "{\"brief\":true}", &pstRes, &stErr),
          "DAO-046 dao_status --brief with pre-compact task ok");
    if (NULL != pstRes)
    {
      const char *pcMd = dao_st_jstr(pstRes, "brief_md");
      CHECK((NULL != pcMd) && (NULL != strstr(pcMd, "PRE_COMPACT_SYNC_ADVISED")) &&
                (NULL == strstr(pcMd, "HANDOVER_RECOMMENDED")),
            "DAO-046 status --brief reports PRE_COMPACT_SYNC_ADVISED without RED handover");
      dao_json_free(pstRes);
    }
  }
  dao_ctx_free(pstCtx);

  /* 5b. 漏洞 3 回归校验：自定义 red_compacts = 3 时，compact_count == 3 触发 dao_status --brief 红区告警（不再硬编码 >=5） */
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml",
                       "[cards]\nwarn_bytes = 10240\n"
                       "[context_health]\nyellow_compacts = 2\nred_compacts = 3\n"
                       "pre_compact_warn_tokens = 400000\n");
  dao_err_clear(&stErr);
  if (DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo-flow", &pstCtx, &stErr))
  {
    if (DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p46c", "dao_start_task",
                                     "{\"episode\":\"ep-46c\",\"subtask\":\"s46c\","
                                     "\"goal\":\"自定义红区阈值校验\",\"kind\":\"固定\"}",
                                     &pstRes, &stErr))
    {
      char acTask3[64];
      (void)snprintf(acTask3, sizeof(acTask3), "%s", dao_st_jstr(pstRes, "task"));
      dao_json_free(pstRes);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"compact_count\":3,\"current_context\":50000}",
                           acTask3);
      if (DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p46c", "dao_usage", stArgs.pcData,
                                       &pstRes, &stErr))
      {
        dao_json_free(pstRes);
      }
      if (DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.p46c", "dao_status",
                                       "{\"brief\":true}", &pstRes, &stErr))
      {
        const char *pcMd = dao_st_jstr(pstRes, "brief_md");
        CHECK((NULL != pcMd) && (NULL != strstr(pcMd, "HANDOVER_RECOMMENDED")) &&
                  (NULL != strstr(pcMd, "压缩>=3次")),
              "DAO-046 #5b status --brief uses dao_probe_eval_zone() with custom red_compacts=3 (no hardcoded >=5)");
        dao_json_free(pstRes);
      }
    }
    dao_ctx_free(pstCtx);
  }

  /* 6. Codex 原生 JSONL 解析 + CODEX_HOME exact & cwd_match 定位 */
  dao__unset_probe_env();
  (void)dm_os_setenv("CODEX_HOME", stCodexHome.pcData);
  {
    dao_sb_st stCodexContent;
    dao_sb_init(&stCodexContent);
    (void)dao_sb_appendf(
        &stCodexContent,
        "{\"type\":\"session_meta\",\"payload\":{\"session_id\":\"cdx-uuid-999\",\"cwd\":\"%s\"}}\n"
        "{\"type\":\"event_msg\",\"payload\":{\"type\":\"thread_settings_applied\","
        "\"thread_id\":\"cdx-uuid-999\",\"thread_settings\":{\"model\":\"gpt-5.4-medium\"}}}\n"
        "{\"type\":\"response_item\",\"payload\":{\"type\":\"message\",\"role\":\"assistant\"}}\n"
        "{\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\","
        "\"info\":{\"last_token_usage\":{\"input_tokens\":420000,\"total_tokens\":425000}}}}\n"
        "{\"type\":\"compacted\",\"payload\":{}}\n"
        "{\"type\":\"event_msg\",\"payload\":{\"type\":\"context_compacted\"}}\n"
        "{\"type\":\"response_item\",\"payload\":{\"type\":\"message\",\"role\":\"assistant\"}}\n"
        "{\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\","
        "\"info\":{\"last_token_usage\":{\"total_tokens\":38000}}}}\n",
        stWorkDir.pcData);
    dao__wevo_write_file(stCodexHome.pcData,
                         "sessions/2026/12/10/rollout-2026-12-10T10-00-00-cdx-uuid-999.jsonl",
                         stCodexContent.pcData);
    dao_sb_free(&stCodexContent);
  }
  memset(&stLoc, 0, sizeof(stLoc));
  stLoc.pcConversationId = "cdx-uuid-999";
  stLoc.pcHost = "codex";
  CHECK((DM_TRUE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc)) &&
            (0 == strcmp(acSrc, "codex_exact")),
        "DAO-046 #5 Codex exact session id locator succeeds with codex_exact");
  CHECK(DM_TRUE == dao_probe_scan_transcript(stPath.pcData, &stHealth, &stProbe),
        "DAO-046 #5 Codex native JSONL scan succeeds");
  CHECK((2u == stProbe.u32Compacts) && (38000u == stProbe.u64CurrentContext) &&
            (420000u == stProbe.u64PeakContext) && (2u == stProbe.u32Turns) &&
            (0 == strcmp(stProbe.acModel, "gpt-5.4-medium")) &&
            (0 == strcmp(stProbe.acSessionId, "cdx-uuid-999")) &&
            (DAO_ZONE_GREEN == stProbe.eZone) && (DM_FALSE == stProbe.bPreCompactWarn),
        "DAO-046 #5 Codex parser accurately counts compacted/context_compacted=2, cur=38k, peak=420k, model");
  dao_sb_free(&stPath);

  memset(&stLoc, 0, sizeof(stLoc));
  stLoc.pcHost = "codex";
  stLoc.pcCwd = stWorkDir.pcData;
  CHECK((DM_TRUE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc)) &&
            (0 == strcmp(acSrc, "codex_cwd_match")),
        "DAO-046 #5 Codex CWD match locator succeeds with codex_cwd_match");
  dao_sb_free(&stPath);

  /* 7. 统一 probe_adapter JSON 契约（OpenCode 适配器输出喂入 C 引擎 & CLI usage-probe） */
  dao__wevo_write_file(
      stRoot.pcData, "opencode_adapter.json",
      "{\"probe_adapter\":true,\"found\":true,\"host\":\"opencode\","
      "\"probe_source\":\"opencode_exact\",\"session_id\":\"ses_test_01\","
      "\"model\":\"gemini-4-neon\",\"turns\":9,\"compact_count\":3,"
      "\"current_context\":410000,\"peak_context\":410000}\n");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "%s/opencode_adapter.json", stRoot.pcData);
  CHECK(DM_TRUE == dao_probe_scan_transcript(stArgs.pcData, &stHealth, &stProbe),
        "DAO-046 #6 probe_adapter JSON scanned cleanly by C engine");
  CHECK((3u == stProbe.u32Compacts) && (410000u == stProbe.u64CurrentContext) &&
            (DAO_ZONE_YELLOW == stProbe.eZone) && (DM_TRUE == stProbe.bPreCompactWarn) &&
            (0 == strcmp(stProbe.acProbeSource, "opencode_exact")) &&
            (0 == strcmp(stProbe.acModel, "gemini-4-neon")),
        "DAO-046 #6 probe_adapter yields YELLOW (3 compacts) + PRE_COMPACT_SYNC_ADVISED (410k)");

  if (DM_TRUE == dao__wevo_find_cli_bin(pcSelfBin, &stBin))
  {
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stSpawn;
    const char *apcCmd[] = {stBin.pcData, "usage-probe", "--transcript", stArgs.pcData, NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = stBin.pcData;
    stCfg.ppcArgv = apcCmd;
    stCfg.u32TimeoutMs = 5000u;
    CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn)) && (0 == stSpawn.i64ExitCode) &&
              (NULL != stSpawn.stStdout.pcData) &&
              (NULL != strstr(stSpawn.stStdout.pcData, "\"context_zone\":\"YELLOW\"")) &&
              (NULL != strstr(stSpawn.stStdout.pcData, "\"pre_compact_alert\":\"PRE_COMPACT_SYNC_ADVISED\"")) &&
              (NULL != strstr(stSpawn.stStdout.pcData, "\"probe_source\":\"opencode_exact\"")),
          "DAO-046 #6 CLI dao usage-probe supports probe_adapter JSON without repo root");
    dao_spawn_res_free(&stSpawn);
  }

  /* 8. P0 #2 回归校验：环境变量已指向有效会话时，显式传入不存在 --transcript / 不存在 --conversation-id / 路径穿越必须严格失败，严禁串话 */
  dao__unset_probe_env();
  (void)dm_os_setenv("ANTIGRAVITY_APP_DATA_DIR", stAgyDir.pcData);
  (void)dm_os_setenv("ANTIGRAVITY_CONVERSATION_ID", "conv-fp-001");
  {
    memset(&stLoc, 0, sizeof(stLoc));
    stLoc.pcExplicit = "/nonexistent/dao046/missing.jsonl";
    CHECK(DM_FALSE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc),
          "DAO-046 P0#2 nonexistent explicit --transcript fails closed (no env fallback)");
    dao_sb_free(&stPath);

    memset(&stLoc, 0, sizeof(stLoc));
    stLoc.pcConversationId = "nonexistent-subagent-12345";
    CHECK(DM_FALSE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc),
          "DAO-046 P0#2 nonexistent explicit conversation_id fails closed (no env fallback)");
    dao_sb_free(&stPath);

    memset(&stLoc, 0, sizeof(stLoc));
    stLoc.pcConversationId = "../../etc/passwd";
    CHECK(DM_FALSE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc),
          "DAO-046 P0#2 path-traversal conversation_id fails closed (no env fallback)");
    dao_sb_free(&stPath);

    if (stBin.uLen > 0u)
    {
      dao_spawn_cfg_st stCfg;
      dao_spawn_res_st stSpawn;
      const char *apcBadConv[] = {stBin.pcData, "usage-probe", "--conversation-id",
                                  "nonexistent-subagent-12345", NULL};
      const char *apcBadTrav[] = {stBin.pcData, "usage-probe", "--conversation-id",
                                  "../../etc/passwd", NULL};
      const char *apcBadFile[] = {stBin.pcData, "usage-probe", "--transcript",
                                  "/nonexistent/dao046/missing.jsonl", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.u32TimeoutMs = 5000u;

      stCfg.ppcArgv = apcBadConv;
      CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn)) && (0 != stSpawn.i64ExitCode) &&
                ((NULL == stSpawn.stStdout.pcData) ||
                 (NULL == strstr(stSpawn.stStdout.pcData, "\"ok\":true"))),
            "DAO-046 P0#2 CLI usage-probe --conversation-id nonexistent exits non-zero without cross-talk");
      dao_spawn_res_free(&stSpawn);

      stCfg.ppcArgv = apcBadTrav;
      CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn)) && (0 != stSpawn.i64ExitCode) &&
                ((NULL == stSpawn.stStdout.pcData) ||
                 (NULL == strstr(stSpawn.stStdout.pcData, "\"ok\":true"))),
            "DAO-046 P0#2 CLI usage-probe --conversation-id ../../etc/passwd exits non-zero");
      dao_spawn_res_free(&stSpawn);

      stCfg.ppcArgv = apcBadFile;
      CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn)) && (0 != stSpawn.i64ExitCode) &&
                ((NULL == stSpawn.stStdout.pcData) ||
                 (NULL == strstr(stSpawn.stStdout.pcData, "\"ok\":true"))),
            "DAO-046 P0#2 CLI usage-probe --transcript nonexistent exits non-zero");
      dao_spawn_res_free(&stSpawn);
    }
  }

  /* 9. P0 #1 回归校验：只读 dao_status 命中环境变量探针时返回实时水位，但对账本文件 0 字节修改 */
  {
    dao_sb_st stRecDir;
    dao_sb_st stLedger;
    char *pcBefore = NULL;
    char *pcAfter = NULL;
    size_t uBeforeLen = 0u;
    size_t uAfterLen = 0u;
    dao_sb_init(&stRecDir);
    dao_sb_init(&stLedger);
    (void)dao_sb_appendf(&stRecDir, "%s/yong/demo-flow/data/records", stRoot.pcData);
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo-flow", &pstCtx, &stErr))
    {
      /* 用最新压缩日志覆盖环境变量指向的 transcript，使探针必有差异数据 */
      dao__wevo_write_file(
          stAgyDir.pcData, "brain/conv-fp-001/.system_generated/logs/transcript.jsonl",
          "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
          "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"gemini-4-neon\","
          "\"input_tokens\":88000,\"cache_read_tokens\":12000}\n");
      /* 先找出唯一账本文件并记录调用前字节快照 */
      {
        dao_sb_st stFileName;
        dao_sb_init(&stFileName);
        (void)dao_plat_scandir(stRecDir.pcData, dao__find_first_jsonl_cb, &stFileName);
        if (stFileName.uLen > 0u)
        {
          (void)dao_plat_path_join(&stLedger, stRecDir.pcData, stFileName.pcData);
        }
        dao_sb_free(&stFileName);
      }
      CHECK((stLedger.uLen > 0u) &&
                (DM_OK == dm_fs_read_file(stLedger.pcData, 0u, &pcBefore, &uBeforeLen)),
            "DAO-046 P0#1 read ledger snapshot before read-only dao_status");
      /* 调用无 task 与带 task 两种 dao_status */
      CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "dir.ro", "dao_status", "{}",
                                         &pstRes, &stErr),
            "DAO-046 P0#1 read-only dao_status (open tasks) succeeds");
      if (NULL != pstRes)
      {
        const dao_json_st *pstCur = dao_json_obj_get(pstRes, "current_context");
        CHECK((NULL != dao_st_jstr(pstRes, "context_zone")) &&
                  (0 == strcmp(dao_st_jstr(pstRes, "probe_source"), "antigravity_env")) &&
                  (NULL != pstCur) && (DAO_JSON_INT == pstCur->eType) &&
                  (100000 == pstCur->u.i64Val),
              "DAO-046 P0#1 read-only dao_status still returns live probed metrics");
        dao_json_free(pstRes);
      }
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTaskId);
      CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "dir.ro", "dao_status", stArgs.pcData,
                                         &pstRes, &stErr),
            "DAO-046 P0#1 read-only dao_status (single task) succeeds");
      if (NULL != pstRes)
      {
        dao_json_free(pstRes);
      }
      CHECK(DM_OK == dm_fs_read_file(stLedger.pcData, 0u, &pcAfter, &uAfterLen),
            "DAO-046 P0#1 read ledger snapshot after read-only dao_status");
      CHECK((uBeforeLen == uAfterLen) && (NULL != pcBefore) && (NULL != pcAfter) &&
                (0 == memcmp(pcBefore, pcAfter, uBeforeLen)),
            "DAO-046 P0#1 read-only dao_status modifies 0 bytes of ledger file even on env probe hit");
      dm_free(pcBefore);
      dm_free(pcAfter);
      dao_ctx_free(pstCtx);
    }
    dao_sb_free(&stLedger);
    dao_sb_free(&stRecDir);
  }

  dao__unset_probe_env();
  (void)acTaskId;
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stBin);
  dao_sb_free(&stArgs);
  dao_sb_free(&stWorkDir);
  dao_sb_free(&stCodexHome);
  dao_sb_free(&stAgyDir);
  dao_sb_free(&stRoot);
  return;
}

/* DAO-047: 嵌套宿主防串台、OpenCode 探针自动直连、动态压前阈值、model-stats 归一化 */
static void dao__tc_dao047_multi_harness_and_norm(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stAgyDir;
  dao_sb_st stEmptyCodex;
  dao_sb_st stMockPy;
  dao_sb_st stBin;
  dao_sb_st stPath;
  dao_sb_st stTrOut;
  dao_probe_locate_req_st stLoc;
  dao_probe_res_st stProbe;
  dao_config_st stCfg;
  dao_error_st stErr;
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstRes = NULL;
  char acSrc[32];
  char acNorm[64];

  dao__unset_probe_env();
  dao_sb_init(&stRoot);
  dao_sb_init(&stAgyDir);
  dao_sb_init(&stEmptyCodex);
  dao_sb_init(&stMockPy);
  dao_sb_init(&stBin);
  dao__wevo_mk_tmp("dao047", &stRoot);

  dao__wevo_write_file(stRoot.pcData, "ti/config.toml",
                       "[cards]\nwarn_bytes = 10240\n"
                       "[context_health]\nyellow_compacts = 3\nred_compacts = 5\n"
                       "pre_compact_warn_tokens = 400000\npre_compact_warn_ratio = 0.70\n");
  dao__wevo_write_file(stRoot.pcData, "yong/demo-flow/config.toml",
                       "[export]\nrole_order = [\"core\"]\n"
                       "[storage]\ngit_commit = false\n");
  dao__wevo_write_file(
      stRoot.pcData, "yong/demo-flow/dao/public/dao-47.md",
      "---\nid: dao-47\nlayer: 道\nmode: 固定\ntitle: 47测试道卡\nparent: []\n"
      "use_when: test\nnot_when: none\nproblem_types: [test]\npreconditions: [a, b]\n"
      "lifecycle: 在用\nversion: 1\n---\n"
      "## 原则\nx\n## 执行清单\n1. a\n2. b\n3. c\n## AI 做不到的\nx\n"
      "## 做法\nx\n## 做到什么算好\nx\n## 为什么成立\nx\n"
      "## 什么现象说明它可能错了\nx\n## 来源与继承\nx\n");

  (void)dao_sb_appendf(&stAgyDir, "%s/agy_parent", stRoot.pcData);
  (void)dao_sb_appendf(&stEmptyCodex, "%s/codex_empty", stRoot.pcData);
  (void)dm_fs_mkdir_p(stEmptyCodex.pcData, 0755);
  dao__wevo_write_file(
      stAgyDir.pcData, "brain/conv-parent-999/.system_generated/logs/transcript.jsonl",
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"gemini-4-neon\","
      "\"input_tokens\":50000,\"cache_read_tokens\":100000}\n");

  /* 1. 嵌套宿主防串台：父进程留有 Antigravity env，子进程在 Codex 内且无匹配文件 -> 严禁回退 Antigravity */
  (void)dm_os_setenv("ANTIGRAVITY_APP_DATA_DIR", stAgyDir.pcData);
  (void)dm_os_setenv("ANTIGRAVITY_CONVERSATION_ID", "conv-parent-999");
  (void)dm_os_setenv("CODEX_HOME", stEmptyCodex.pcData);
  (void)dm_os_setenv("CODEX_SESSION_ID", "cdx-missing-047");
  memset(&stLoc, 0, sizeof(stLoc));
  CHECK(DM_FALSE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc),
        "DAO-047 #1 nested Codex inside Antigravity fails closed without cross-talk");
  dao_sb_free(&stPath);
  CHECK(DM_FALSE == dao_probe_run_ex(&stLoc, NULL, stRoot.pcData, &stProbe, &stTrOut),
        "DAO-047 #1 dao_probe_run_ex in nested Codex fails closed without Antigravity fallback");
  dao_sb_free(&stTrOut);

  /* 2. 嵌套宿主防串台：OpenCode 内脚本缺失 -> 严禁回退 Antigravity，且 scan_transcript session_id 不串台 */
  (void)dm_os_unsetenv("CODEX_HOME");
  (void)dm_os_unsetenv("CODEX_SESSION_ID");
  (void)dm_os_setenv("AI_AGENT", "opencode");
  (void)dm_os_setenv("OPENCODE", "1");
  (void)dm_os_setenv("OPENCODE_SESSION_ID", "ses_inner_047");
  (void)dm_os_setenv("DAO_OPENCODE_PROBE_SCRIPT", "/nonexistent/dao_probe_opencode_missing.py");
  CHECK(DM_FALSE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc),
        "DAO-047 #1 nested OpenCode inside Antigravity never locates Antigravity transcript");
  dao_sb_free(&stPath);
  {
    dao_sb_st stNoSidFile;
    dao_sb_init(&stNoSidFile);
    dao__wevo_write_file(stRoot.pcData, "no_sid.jsonl",
                         "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"deepseek-chat\","
                         "\"input_tokens\":10000,\"cache_read_tokens\":5000}\n");
    (void)dao_sb_appendf(&stNoSidFile, "%s/no_sid.jsonl", stRoot.pcData);
    CHECK(DM_TRUE == dao_probe_scan_transcript(stNoSidFile.pcData, NULL, &stProbe),
          "DAO-047 #1 scan transcript without session_id succeeds");
    CHECK(0 == strcmp(stProbe.acSessionId, "ses_inner_047"),
          "DAO-047 #1 scan_transcript session_id fallback uses active host (OPENCODE_SESSION_ID), not Antigravity");
    dao_sb_free(&stNoSidFile);
  }

  /* 3. OpenCode mock Python 探针自动直连（含嵌套 Antigravity 残留 + DeepSeek 比例压前提醒） */
  dao__wevo_write_file(
      stRoot.pcData, "mock_probe_opencode.py",
      "import json, sys\n"
      "sid = ''\n"
      "for i, a in enumerate(sys.argv):\n"
      "    if a == '--session-id' and i + 1 < len(sys.argv):\n"
      "        sid = sys.argv[i + 1]\n"
      "print(json.dumps({\n"
      "    'probe_adapter': True,\n"
      "    'found': True,\n"
      "    'host': 'opencode',\n"
      "    'probe_source': 'opencode_exact',\n"
      "    'session_id': sid or 'ses_fallback',\n"
      "    'model': 'deepseek/deepseek-v3',\n"
      "    'turns': 4,\n"
      "    'compact_count': 0,\n"
      "    'current_context': 95000,\n"
      "    'peak_context': 95000\n"
      "}))\n");
  (void)dao_sb_appendf(&stMockPy, "%s/mock_probe_opencode.py", stRoot.pcData);
  (void)dm_os_setenv("DAO_OPENCODE_PROBE_SCRIPT", stMockPy.pcData);
  memset(&stLoc, 0, sizeof(stLoc));
  CHECK(DM_TRUE == dao_probe_run_ex(&stLoc, NULL, stRoot.pcData, &stProbe, &stTrOut),
        "DAO-047 #1 dao_probe_run_ex invokes OpenCode mock adapter automatically");
  CHECK((0 == strcmp(stProbe.acProbeSource, "opencode_exact")) &&
            (0 == strcmp(stProbe.acSessionId, "ses_inner_047")) &&
            (0 == strcmp(stProbe.acModel, "deepseek/deepseek-v3")) &&
            (0u == stProbe.u32Compacts) && (95000u == stProbe.u64CurrentContext) &&
            (DAO_ZONE_GREEN == stProbe.eZone) && (DM_TRUE == stProbe.bPreCompactWarn) &&
            (NULL != stTrOut.pcData) && (0 == strcmp(stTrOut.pcData, "opencode://ses_inner_047")),
        "DAO-047 #1 OpenCode adapter beats stale Antigravity RED env and triggers DeepSeek-V3 89.6k pre-compact warn");
  dao_sb_free(&stTrOut);

  if (DM_TRUE == dao__wevo_find_cli_bin(pcSelfBin, &stBin))
  {
    dao_spawn_cfg_st stSpawnCfg;
    dao_spawn_res_st stSpawnRes;
    const char *apcCmd[] = {stBin.pcData, "--root", stRoot.pcData, "usage-probe", NULL};
    memset(&stSpawnCfg, 0, sizeof(stSpawnCfg));
    stSpawnCfg.pcFile = stBin.pcData;
    stSpawnCfg.ppcArgv = apcCmd;
    stSpawnCfg.u32TimeoutMs = 5000u;
    CHECK((DM_OK == dao_plat_spawn_sync(&stSpawnCfg, &stSpawnRes)) &&
              (0 == stSpawnRes.i64ExitCode) && (NULL != stSpawnRes.stStdout.pcData) &&
              (NULL != strstr(stSpawnRes.stStdout.pcData, "\"probe_source\":\"opencode_exact\"")) &&
              (NULL != strstr(stSpawnRes.stStdout.pcData, "\"session_id\":\"ses_inner_047\"")) &&
              (NULL != strstr(stSpawnRes.stStdout.pcData, "\"context_zone\":\"GREEN\"")) &&
              (NULL != strstr(stSpawnRes.stStdout.pcData,
                              "\"pre_compact_alert\":\"PRE_COMPACT_SYNC_ADVISED\"")),
          "DAO-047 #1 CLI dao usage-probe auto-probes OpenCode in nested env with DeepSeek warn");
    dao_spawn_res_free(&stSpawnRes);
  }

  /* 4. 压前整理动态阈值（2026-12 校准模型表 + 1m + 自定义 [context_health.model_windows] 最长前缀） */
  dao__unset_probe_env();
  CHECK(89600u == dao_probe_pre_compact_threshold("deepseek-v3", NULL),
        "DAO-047/050 deepseek-v3 threshold == 89600 (128k * 0.70)");
  CHECK(89600u == dao_probe_pre_compact_threshold("deepseek-r1", NULL),
        "DAO-047/050 deepseek-r1 threshold == 89600 (128k * 0.70)");
  CHECK(400000u == dao_probe_pre_compact_threshold("deepseek-v4", NULL),
        "DAO-047/050 deepseek-v4 1M capped at 400000");
  CHECK(190400u == dao_probe_pre_compact_threshold("openai/GPT-5.3-Codex", NULL),
        "DAO-047 #2 openai/GPT-5.3-Codex threshold == 190400 (272k * 0.70)");
  CHECK(190400u == dao_probe_pre_compact_threshold("codex-mini", NULL),
        "DAO-047 #2 codex-mini threshold == 190400 (272k * 0.70)");
  CHECK(140000u == dao_probe_pre_compact_threshold("anthropic/claude-3-5-sonnet", NULL),
        "DAO-047/050 legacy claude-3-5-sonnet threshold == 140000 (200k * 0.70)");
  CHECK(400000u == dao_probe_pre_compact_threshold("anthropic/claude-sonnet-4", NULL),
        "DAO-047/050 modern claude-sonnet-4 1M capped at 400000");
  CHECK(400000u == dao_probe_pre_compact_threshold("anthropic/claude-sonnet-4-1m", NULL),
        "DAO-047 #2 claude-sonnet-4-1m capped at 400000 fallback");
  CHECK(400000u == dao_probe_pre_compact_threshold("google-ai-plan/gemini-4-neon", NULL),
        "DAO-047 #2 gemini-4-neon capped at 400000 fallback (DAO-046 compatible)");
  CHECK(400000u == dao_probe_pre_compact_threshold("my-unlisted-model", NULL),
        "DAO-047 #2 unknown model falls back to 400000");
  CHECK((DM_FALSE == dao_probe_pre_compact_warn_for(89599u, "deepseek-v3", NULL)) &&
            (DM_TRUE == dao_probe_pre_compact_warn_for(89600u, "deepseek-v3", NULL)),
        "DAO-047/050 deepseek-v3 warn boundary at 89600");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK ==
            dao_config_parse_text("[context_health]\n"
                                  "pre_compact_warn_tokens = 400000\n"
                                  "pre_compact_warn_ratio = 0.75\n"
                                  "[context_health.model_windows]\n"
                                  "\"deepseek\" = 64000\n"
                                  "\"deepseek-reasoner\" = 100000\n"
                                  "\"custom-xl\" = 1000000\n",
                                  &stCfg, &stErr),
        "DAO-047 #2 parse custom context_health.model_windows ok");
  CHECK(48000u == dao_probe_pre_compact_threshold("deepseek-chat", &stCfg.stCtxHealth),
        "DAO-047 #2 custom model_windows deepseek=64k * 0.75 == 48000");
  CHECK(75000u == dao_probe_pre_compact_threshold("deepseek/DeepSeek-Reasoner-v2", &stCfg.stCtxHealth),
        "DAO-047 #2 custom model_windows longest prefix deepseek-reasoner=100k * 0.75 == 75000");
  CHECK(750000u == dao_probe_pre_compact_threshold("custom-xl-pro", &stCfg.stCtxHealth),
        "DAO-047 #2 custom model_windows explicit override computes window * ratio directly");
  dao_config_free(&stCfg);

  /* 5. model-stats 模型名归一化（去 provider/ 前缀 + ASCII 小写 + 去空白 + 空串 unknown） */
  dao_model_name_normalize("  Google-AI-Plan/Gemini-4-Neon  ", acNorm, sizeof(acNorm));
  CHECK(0 == strcmp(acNorm, "gemini-4-neon"),
        "DAO-047 #5 dao_model_name_normalize strips provider prefix, spaces & lowercases");
  dao_model_name_normalize("   ", acNorm, sizeof(acNorm));
  CHECK(0 == strcmp(acNorm, "unknown"),
        "DAO-047 #5 dao_model_name_normalize maps blank string to unknown");
  dao_model_name_normalize("openrouter/openai/GPT-5.4", acNorm, sizeof(acNorm));
  CHECK(0 == strcmp(acNorm, "gpt-5.4"),
        "DAO-047 #5 dao_model_name_normalize uses substring after LAST '/'");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo-flow", &pstCtx, &stErr),
        "DAO-047 #5 ctx open ok");
  if (NULL != pstCtx)
  {
    static const char *const s_apcRawModels[3] = {"google-ai-plan/Gemini-4-Neon", "gemini-4-neon",
                                                  "  GEMINI-4-NEON  "};
    size_t uI = 0u;
    dao_sb_st stArt;
    dao_sb_st stArg;
    dao_sb_init(&stArt);
    dao_sb_init(&stArg);
    (void)dao_sb_appendf(&stArt, "%s/out47.txt", stRoot.pcData);
    dao__wevo_write_file(stRoot.pcData, "out47.txt", "ok\n");

    for (uI = 0u; uI < 3u; uI++)
    {
      char acTid[64];
      acTid[0] = '\0';
      dao_sb_clear(&stArg);
      (void)dao_sb_appendf(&stArg,
                           "{\"episode\":\"ep-47-%zu\",\"subtask\":\"norm\",\"goal\":\"模型归一化测试\","
                           "\"kind\":\"固定\",\"model\":\"%s\"}",
                           uI, s_apcRawModels[uI]);
      if (DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.n47", "dao_start_task", stArg.pcData,
                                       &pstRes, &stErr))
      {
        (void)snprintf(acTid, sizeof(acTid), "%s", dao_st_jstr(pstRes, "task"));
        dao_json_free(pstRes);
      }
      dao_sb_clear(&stArg);
      (void)dao_sb_appendf(&stArg, "{\"id\":\"dao-47\",\"task\":\"%s\"}", acTid);
      if (DAO_ERR_OK ==
          dao__wevo_call(pstCtx, "post", "core.n47", "dao_view", stArg.pcData, &pstRes, &stErr))
      {
        dao_json_free(pstRes);
      }
      dao_sb_clear(&stArg);
      (void)dao_sb_appendf(&stArg, "{\"task\":\"%s\",\"card\":\"dao-47\",\"preconditions\":[1,2]}",
                           acTid);
      CHECK(DAO_ERR_OK ==
                dao__wevo_call(pstCtx, "post", "core.n47", "dao_select", stArg.pcData, &pstRes,
                               &stErr),
            "DAO-047 #5 select dao-47 ok");
      if (NULL != pstRes)
      {
        dao_json_free(pstRes);
        pstRes = NULL;
      }
      dao_sb_clear(&stArg);
      (void)dao_sb_appendf(
          &stArg,
          "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"exit_code\":0,\"model\":\"%s\"}",
          acTid, stArt.pcData, s_apcRawModels[uI]);
      CHECK(DAO_ERR_OK ==
                dao__wevo_call(pstCtx, "post", "core.n47", "dao_finish", stArg.pcData, &pstRes,
                               &stErr),
            "DAO-047 #5 finish norm task ok");
      if (NULL != pstRes)
      {
        dao_json_free(pstRes);
        pstRes = NULL;
      }
    }

    CHECK(DAO_ERR_OK ==
              dao__wevo_call(pstCtx, "director", "dir.n47", "dao_model_stats", "{}", &pstRes,
                             &stErr),
          "DAO-047 #5 dao_model_stats all ok");
    if (NULL != pstRes)
    {
      const dao_json_st *pstPairs = dao_json_obj_get(pstRes, "total_pairs");
      const dao_json_st *pstItems = dao_json_obj_get(pstRes, "items");
      const dao_json_st *pstFirst =
          ((NULL != pstItems) && (DAO_JSON_ARR == pstItems->eType) &&
           (pstItems->u.stArr.uLen > 0u))
              ? pstItems->u.stArr.ppstItems[0]
              : NULL;
      const dao_json_st *pstFinCnt = dao_json_obj_get(pstFirst, "finished_tasks");
      CHECK((NULL != pstPairs) && (DAO_JSON_INT == pstPairs->eType) &&
                (1 == pstPairs->u.i64Val) && (NULL != pstFirst) &&
                (0 == strcmp(dao_st_jstr(pstFirst, "model"), "gemini-4-neon")) &&
                (NULL != pstFinCnt) && (3 == pstFinCnt->u.i64Val),
            "DAO-047 #5 model-stats merges google-ai-plan/Gemini-4-Neon + gemini-4-neon + GEMINI-4-NEON into 1 row");
      dao_json_free(pstRes);
    }

    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "director", "dir.n47", "dao_model_stats",
                                       "{\"model\":\"Google-AI-Plan/GEMINI-4-NEON\"}", &pstRes,
                                       &stErr),
          "DAO-047 #5 dao_model_stats filter with prefixed uppercase model ok");
    if (NULL != pstRes)
    {
      const dao_json_st *pstPairs = dao_json_obj_get(pstRes, "total_pairs");
      CHECK((NULL != pstPairs) && (DAO_JSON_INT == pstPairs->eType) && (1 == pstPairs->u.i64Val),
            "DAO-047 #5 model-stats --model filter normalizes input and matches merged pair");
      dao_json_free(pstRes);
    }

    dao_sb_free(&stArg);
    dao_sb_free(&stArt);
    dao_ctx_free(pstCtx);
  }

  dao__unset_probe_env();
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stBin);
  dao_sb_free(&stMockPy);
  dao_sb_free(&stEmptyCodex);
  dao_sb_free(&stAgyDir);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * DAO-050: A3 (3 级宿主优先窗口 + 2026-12 模型表 + host_windows) + A6 (胶囊截断标记)
 * ========================================================================== */

static void dao__tc_dao050_a3_a6(void)
{
  dao_sb_st stRoot;
  dao_sb_st stIdeDir;
  dao_sb_st stCliDir;
  dao_sb_st stCodexFile;
  dao_sb_st stStateBig;
  dao_sb_st stStateSmall;
  dao_sb_st stTrFile;
  dao_sb_st stArgs;
  dao_sb_st stOutPath;
  dao_config_st stCfg;
  dao_probe_locate_req_st stLoc;
  dao_probe_res_st stProbe;
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  char acTid[64];
  size_t uIdx = 0u;

  dao__unset_probe_env();
  dao_sb_init(&stRoot);
  dao_sb_init(&stIdeDir);
  dao_sb_init(&stCliDir);
  dao_sb_init(&stCodexFile);
  dao_sb_init(&stStateBig);
  dao_sb_init(&stStateSmall);
  dao_sb_init(&stTrFile);
  dao_sb_init(&stArgs);
  dao__wevo_mk_tmp("dao050_a3a6", &stRoot);

  /* A3.1: 3 级窗口算法核心阈值矩阵验证 */
  CHECK(367001u == dao_probe_pre_compact_threshold_ex("antigravity", "gemini-4-neon", 0u, NULL),
        "DAO-050 A3 Antigravity IDE (512K) * 0.70 == 367001");
  CHECK(400000u == dao_probe_pre_compact_threshold_ex("antigravity_cli", "gemini-4-neon", 0u, NULL),
        "DAO-050 A3 antigravity_cli (1M) capped at 400000");
  CHECK(400000u == dao_probe_pre_compact_threshold_ex("agy", "claude-opus-4-6", 0u, NULL),
        "DAO-050 A3 agy alias normalized to antigravity_cli (1M) -> 400000");
  CHECK(400000u == dao_probe_pre_compact_threshold_ex("opencode", "deepseek-v4", 0u, NULL),
        "DAO-050 A3 opencode + deepseek-v4 (1M) -> 400000");
  CHECK(400000u == dao_probe_pre_compact_threshold_ex("opencode", "deepseek-flash", 0u, NULL),
        "DAO-050 A3 opencode + deepseek-flash (1M) -> 400000");
  CHECK(400000u == dao_probe_pre_compact_threshold_ex("dsh", "claude-sonnet-4-6", 0u, NULL),
        "DAO-050 A3 dsh + claude-sonnet-4-6 (1M) -> 400000");
  CHECK(190400u == dao_probe_pre_compact_threshold_ex("codex", "gpt-5.3-codex", 0u, NULL),
        "DAO-050 A3 codex default 272K -> 190400");
  CHECK(350000u == dao_probe_pre_compact_threshold_ex("codex", "gpt-5.3-codex", 500000u, NULL),
        "DAO-050 A3 codex reported 500K overrides 272K -> 350000");
  CHECK(367001u == dao_probe_pre_compact_threshold_ex("antigravity", "gemini-4-neon", 1000000u, NULL),
        "DAO-050 A3 antigravity IDE clamps 1M reported window to 512K host limit -> 367001");
  CHECK(89600u == dao_probe_pre_compact_threshold_ex("opencode", "deepseek-v3", 0u, NULL),
        "DAO-050 A3 legacy deepseek-v3 (128K) -> 89600");
  CHECK(89600u == dao_probe_pre_compact_threshold_ex("opencode", "deepseek-r1", 0u, NULL),
        "DAO-050 A3 legacy deepseek-r1 (128K) -> 89600");
  CHECK(140000u == dao_probe_pre_compact_threshold_ex("opencode", "claude-3-7-sonnet", 0u, NULL),
        "DAO-050 A3 legacy claude-3 (200K) -> 140000");
  CHECK(140000u == dao_probe_pre_compact_threshold_ex("opencode", "claude-4-0-sonnet", 0u, NULL),
        "DAO-050 A3 legacy claude-4-0 (200K) -> 140000");
  CHECK(140000u == dao_probe_pre_compact_threshold_ex("opencode", "claude-haiku-4-5", 0u, NULL),
        "DAO-050 A3 legacy claude-haiku-4-5 (200K) -> 140000");
  CHECK(89600u == dao_probe_pre_compact_threshold_ex("opencode", "gpt-4o", 0u, NULL),
        "DAO-050 A3 legacy gpt-4 (128K) -> 89600");
  CHECK(140000u == dao_probe_pre_compact_threshold_ex("opencode", "o3-mini", 0u, NULL),
        "DAO-050 A3 o3 (200K) -> 140000");
  CHECK(140000u == dao_probe_pre_compact_threshold_ex("opencode", "o4-mini", 0u, NULL),
        "DAO-050 A3 o4 (200K) -> 140000");

  /* A3.2: [context_health.host_windows] 配置覆写 + SLUB 0 泄漏 */
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK ==
            dao_config_parse_text("[context_health]\n"
                                  "pre_compact_warn_tokens = 400000\n"
                                  "pre_compact_warn_ratio = 0.70\n"
                                  "[context_health.host_windows]\n"
                                  "antigravity = 300000\n"
                                  "antigravity_cli = 1000000\n"
                                  "codex = 200000\n",
                                  &stCfg, &stErr),
        "DAO-050 A3 parse [context_health.host_windows] ok");
  CHECK(210000u == dao_probe_pre_compact_threshold_ex("antigravity", "gemini-4-neon", 0u,
                                                      &stCfg.stCtxHealth),
        "DAO-050 A3 host_windows override antigravity=300k * 0.70 == 210000");
  CHECK(140000u == dao_probe_pre_compact_threshold_ex("codex", "gpt-5.3-codex", 0u,
                                                      &stCfg.stCtxHealth),
        "DAO-050 A3 host_windows override codex=200k * 0.70 == 140000");
  CHECK(400000u == dao_probe_pre_compact_threshold_ex("antigravity_cli", "gemini-4-neon", 0u,
                                                      &stCfg.stCtxHealth),
        "DAO-050 A3 host_windows antigravity_cli=1M still capped at 400000");
  dao_config_free(&stCfg);

  /* A3.3: Antigravity IDE vs antigravity-cli 路径/环境变量精确区分 */
  (void)dao_sb_appendf(&stIdeDir, "%s/antigravity", stRoot.pcData);
  (void)dao_sb_appendf(&stCliDir, "%s/antigravity-cli", stRoot.pcData);
  dao__wevo_write_file(
      stIdeDir.pcData, "brain/conv-ide/.system_generated/logs/transcript.jsonl",
      "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"gemini-4-neon\","
      "\"input_tokens\":100000,\"cache_read_tokens\":280000}\n");
  dao__wevo_write_file(
      stCliDir.pcData, "brain/conv-cli/.system_generated/logs/transcript.jsonl",
      "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"gemini-4-neon\","
      "\"input_tokens\":100000,\"cache_read_tokens\":280000}\n");

  (void)dm_os_setenv("ANTIGRAVITY_APP_DATA_DIR", stIdeDir.pcData);
  memset(&stLoc, 0, sizeof(stLoc));
  stLoc.pcConversationId = "conv-ide";
  CHECK(DM_TRUE == dao_probe_run_ex(&stLoc, NULL, stRoot.pcData, &stProbe, &stOutPath),
        "DAO-050 A3 Antigravity IDE probe ok");
  CHECK((0 == strcmp(stProbe.acHost, "antigravity")) && (367001u == stProbe.u64WarnThreshold) &&
            (DM_TRUE == stProbe.bPreCompactWarn),
        "DAO-050 A3 Antigravity IDE 380k >= 367001 triggers pre-compact warn");
  dao_sb_free(&stOutPath);

  (void)dm_os_setenv("ANTIGRAVITY_APP_DATA_DIR", stCliDir.pcData);
  memset(&stLoc, 0, sizeof(stLoc));
  stLoc.pcConversationId = "conv-cli";
  CHECK(DM_TRUE == dao_probe_run_ex(&stLoc, NULL, stRoot.pcData, &stProbe, &stOutPath),
        "DAO-050 A3 antigravity-cli probe ok");
  CHECK((0 == strcmp(stProbe.acHost, "antigravity_cli")) && (400000u == stProbe.u64WarnThreshold) &&
            (DM_FALSE == stProbe.bPreCompactWarn),
        "DAO-050 A3 antigravity_cli (1M) 380k < 400000 does NOT false-warn");
  dao_sb_free(&stOutPath);
  dao__unset_probe_env();

  /* A3.4: Codex JSONL 实读 payload.info.model_context_window = 500000 -> 350000 */
  dao__wevo_write_file(
      stRoot.pcData, "codex_500k.jsonl",
      "{\"type\":\"session_meta\",\"payload\":{\"session_id\":\"cdx-500k\",\"cwd\":\"/tmp\"}}\n"
      "{\"type\":\"turn_context\",\"payload\":{\"model\":\"gpt-5.3-codex\"}}\n"
      "{\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":{"
      "\"model_context_window\":500000,"
      "\"last_token_usage\":{\"input_tokens\":340000,\"total_tokens\":345000}}}}\n");
  (void)dao_sb_appendf(&stCodexFile, "%s/codex_500k.jsonl", stRoot.pcData);
  CHECK(DM_TRUE == dao_probe_scan_transcript(stCodexFile.pcData, NULL, &stProbe),
        "DAO-050 A3 Codex 500k JSONL scan ok");
  CHECK((0 == strcmp(stProbe.acHost, "codex")) && (500000u == stProbe.u64ContextWindow) &&
            (350000u == stProbe.u64WarnThreshold) && (DM_FALSE == stProbe.bPreCompactWarn),
        "DAO-050 A3 Codex reported 500k window yields threshold=350000 (340k < 350k no warn)");

  /* A6: post_compact_capsule 超 2KB 截断标记 + UTF-8 安全 + capsule_truncated 布尔字段 */
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml",
                       "[cards]\nwarn_bytes = 10240\n"
                       "[context_health]\nyellow_compacts = 3\nred_compacts = 5\n"
                       "pre_compact_warn_tokens = 400000\npre_compact_warn_ratio = 0.70\n"
                       "state_capsule_max_bytes = 2048\n");
  dao__wevo_write_file(stRoot.pcData, "yong/demo-flow/config.toml",
                       "[export]\nrole_order = [\"core\"]\n[storage]\ngit_commit = false\n");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo-flow/dao/public/dao-50.md",
      "id: dao-50\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: 50Test\nparent: []\n"
      "use_when: test\nnot_when: none\nproblem_types: [test]\npreconditions: [a, b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");

  {
    dao_sb_st stBig;
    dao_sb_init(&stBig);
    (void)dao_sb_append(&stBig, "# STATE.md 超长硬事实\n");
    for (uIdx = 0u; uIdx < 60u; uIdx++)
    {
      (void)dao_sb_appendf(
          &stBig,
          "- 第%02zu条中文状态记录：用于测试超过2KB上限时UTF-8安全截断并在末尾明确附带TRUNCATED标记。\n",
          uIdx);
    }
    dao__wevo_write_file(stRoot.pcData, "STATE_BIG.md", stBig.pcData);
    dao_sb_free(&stBig);
  }
  dao__wevo_write_file(stRoot.pcData, "STATE_SMALL.md", "# 短状态\n- 一切正常\n");
  (void)dao_sb_appendf(&stStateBig, "%s/STATE_BIG.md", stRoot.pcData);
  (void)dao_sb_appendf(&stStateSmall, "%s/STATE_SMALL.md", stRoot.pcData);
  (void)dao_sb_appendf(&stTrFile, "%s/tr50.jsonl", stRoot.pcData);

  dao__wevo_write_file(stRoot.pcData, "tr50.jsonl",
                       "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"gemini-4-neon\","
                       "\"input_tokens\":50000,\"cache_read_tokens\":50000}\n");
  (void)dm_os_setenv("DAO_TRANSCRIPT_PATH", stTrFile.pcData);
  (void)dm_os_setenv("DAO_STATE_FILE", stStateBig.pcData);

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo-flow", &pstCtx, &stErr),
        "DAO-050 A6 open ctx ok");
  if (NULL != pstCtx)
  {
    acTid[0] = '\0';
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.a6", "dao_start_task",
                                       "{\"episode\":\"ep-50\",\"subtask\":\"a6\","
                                       "\"goal\":\"测试胶囊截断标记\",\"kind\":\"固定\"}",
                                       &pstRes, &stErr),
          "DAO-050 A6 start task ok");
    if (NULL != pstRes)
    {
      (void)snprintf(acTid, sizeof(acTid), "%s", dao_st_jstr(pstRes, "task"));
      CHECK((NULL != dao_json_obj_get(pstRes, "warn_threshold")) &&
                (NULL != dao_json_obj_get(pstRes, "context_window")),
            "DAO-050 A3 auto_hook outputs warn_threshold & context_window");
      dao_json_free(pstRes);
    }

    /* 第 1 次折叠 + 超 2KB STATE.md -> capsule_truncated: true + 末尾含 [TRUNCATED + UTF-8 合法 */
    dao__wevo_write_file(stRoot.pcData, "tr50.jsonl",
                         "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"gemini-4-neon\","
                         "\"input_tokens\":50000,\"cache_read_tokens\":50000}\n"
                         "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTid);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.a6", "dao_status", stArgs.pcData,
                                       &pstRes, &stErr),
          "DAO-050 A6 status after compact (big STATE.md) ok");
    if (NULL != pstRes)
    {
      const char *pcCap = dao_st_jstr(pstRes, "post_compact_capsule");
      const dao_json_st *pstTrFlag = dao_json_obj_get(pstRes, "capsule_truncated");
      CHECK((NULL != pstTrFlag) && (DAO_JSON_BOOL == pstTrFlag->eType) &&
                (DM_TRUE == pstTrFlag->u.bVal),
            "DAO-050 A6 >2KB STATE.md sets capsule_truncated=true");
      CHECK((NULL != pcCap) && (strlen(pcCap) <= 2048u) &&
                (DM_TRUE == dao_utf8_valid(pcCap, strlen(pcCap))) &&
                (NULL != strstr(pcCap, "[TRUNCATED: \xe8\xaf\xb7\xe8\xaf\xbb\xe5\xae\x8c\xe6\x95\xb4 STATE.md]")),
            "DAO-050 A6 truncated capsule <=2048B, valid UTF-8, contains [TRUNCATED marker");
      dao_json_free(pstRes);
    }

    /* 短 STATE.md (< 2KB) -> capsule_truncated: false，无 [TRUNCATED */
    (void)dm_os_setenv("DAO_STATE_FILE", stStateSmall.pcData);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTid);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.a6", "dao_status", stArgs.pcData,
                                       &pstRes, &stErr),
          "DAO-050 A6 status after compact (small STATE.md) ok");
    if (NULL != pstRes)
    {
      const char *pcCap = dao_st_jstr(pstRes, "post_compact_capsule");
      const dao_json_st *pstTrFlag = dao_json_obj_get(pstRes, "capsule_truncated");
      CHECK((NULL != pstTrFlag) && (DAO_JSON_BOOL == pstTrFlag->eType) &&
                (DM_FALSE == pstTrFlag->u.bVal) && (NULL != pcCap) &&
                (NULL == strstr(pcCap, "[TRUNCATED")),
            "DAO-050 A6 small STATE.md sets capsule_truncated=false without [TRUNCATED marker");
      dao_json_free(pstRes);
    }
    dao_ctx_free(pstCtx);
  }

  dao__unset_probe_env();
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stArgs);
  dao_sb_free(&stTrFile);
  dao_sb_free(&stStateSmall);
  dao_sb_free(&stStateBig);
  dao_sb_free(&stCodexFile);
  dao_sb_free(&stCliDir);
  dao_sb_free(&stIdeDir);
  dao_sb_free(&stRoot);
  return;
}

/* DAO-052 TC-03 & TC-04: Windows UTF-8 argv 落盘零乱码 + dao_probe 反斜杠/中文路径/DAO_PYTHON 回退 */
static void dao__tc_dao052_win_probe_and_utf8(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stBin;
  dao_sb_st stWinTr;
  dao_sb_st stZhDir;
  dao_sb_st stCodexHome;
  dao_sb_st stMockPy;
  dao_sb_st stPath;
  dao_probe_locate_req_st stLoc;
  dao_probe_res_st stProbe;
  char acSrc[32];

  dao_sb_init(&stRoot);
  dao_sb_init(&stBin);
  dao_sb_init(&stWinTr);
  dao_sb_init(&stZhDir);
  dao_sb_init(&stCodexHome);
  dao_sb_init(&stMockPy);
  dao_sb_init(&stPath);
  dao__unset_probe_env();
  dao__wevo_mk_tmp("dao052_win", &stRoot);

  /* TC-04a: Windows 反斜杠 / POSIX 正斜杠路径 .system_generated/logs/transcript.jsonl 正确识别 antigravity 宿主 */
  dao__wevo_write_file(
      stRoot.pcData, "conv_win/.system_generated/logs/transcript.jsonl",
      "{\"model\":\"gemini-4-neon\",\"usage\":{\"prompt_tokens\":12000}}\n");
#ifdef _WIN32
  (void)dao_sb_appendf(&stWinTr, "%s\\conv_win\\.system_generated\\logs\\transcript.jsonl",
                       stRoot.pcData);
#else
  (void)dao_sb_appendf(&stWinTr, "%s/conv_win/.system_generated/logs/transcript.jsonl",
                       stRoot.pcData);
#endif
  CHECK(DM_TRUE == dao_probe_scan_transcript(stWinTr.pcData, NULL, &stProbe),
        "TC-04 dao_probe_scan_transcript reads platform transcript path");
  CHECK(0 == strcmp(stProbe.acHost, "antigravity"),
        "TC-04 .system_generated/logs/transcript.jsonl resolves host=antigravity");

  /* TC-04b: 中文 UTF-8 路径 Codex session_meta 读取（dm_fs_read_file 替代 fopen） */
  (void)dao_sb_appendf(&stZhDir, "%s/\xe4\xb8\xad\xe6\x96\x87\xe5\xb7\xa5\xe4\xbd\x9c\xe5\x8c\xba",
                       stRoot.pcData);
  (void)dm_fs_mkdir_p(stZhDir.pcData, 0755);
  (void)dao_sb_appendf(&stCodexHome, "%s/\xe4\xb8\xad\xe6\x96\x87" "codex", stRoot.pcData);
  (void)dm_fs_mkdir_p(stCodexHome.pcData, 0755);
  {
    dao_sb_st stMeta;
    dao_sb_init(&stMeta);
    (void)dao_sb_appendf(
        &stMeta,
        "{\"type\":\"session_meta\",\"payload\":{\"session_id\":\"zh-cdx-01\",\"cwd\":\"%s\"}}\n"
        "{\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\","
        "\"info\":{\"last_token_usage\":{\"total_tokens\":5000}}}}\n",
        stZhDir.pcData);
    dao__wevo_write_file(stCodexHome.pcData, "sessions/2026/12/12/rollout-zh-cdx-01.jsonl",
                         stMeta.pcData);
    dao_sb_free(&stMeta);
  }
  (void)dm_os_setenv("CODEX_HOME", stCodexHome.pcData);
  memset(&stLoc, 0, sizeof(stLoc));
  stLoc.pcHost = "codex";
  stLoc.pcCwd = stZhDir.pcData;
  CHECK((DM_TRUE == dao_probe_locate_transcript_ex(&stLoc, &stPath, acSrc)) &&
            (0 == strcmp(acSrc, "codex_cwd_match")),
        "TC-04 Codex CWD match reads UTF-8 Chinese path via dm_fs_read_file");
  dao_sb_free(&stPath);
  (void)dm_os_unsetenv("CODEX_HOME");

  /* TC-04c: DAO_PYTHON 指向无效命令时自动回退 python3 -> python */
  dao__wevo_write_file(
      stRoot.pcData, "mock_py_fallback.py",
      "import json\n"
      "print(json.dumps({'probe_adapter':True,'found':True,'host':'opencode',"
      "'probe_source':'opencode_exact','session_id':'ses_pyfb','model':'gpt-5',"
      "'turns':2,'compact_count':0,'current_context':1234,'peak_context':1234}))\n");
  (void)dao_sb_appendf(&stMockPy, "%s/mock_py_fallback.py", stRoot.pcData);
  (void)dm_os_setenv("DAO_OPENCODE_PROBE_SCRIPT", stMockPy.pcData);
  (void)dm_os_setenv("DAO_PYTHON", "nonexistent_python_binary_dao052");
  (void)dm_os_setenv("OPENCODE_SESSION_ID", "ses_pyfb");
  memset(&stLoc, 0, sizeof(stLoc));
  CHECK((DM_TRUE == dao_probe_run_ex(&stLoc, NULL, stRoot.pcData, &stProbe, NULL)) &&
            (0 == strcmp(stProbe.acSessionId, "ses_pyfb")),
        "TC-04 OpenCode probe falls back cleanly from invalid DAO_PYTHON to python3/python");
  (void)dm_os_unsetenv("DAO_PYTHON");
  dao__unset_probe_env();

  /* TC-03: 新编 dao.exe 传中文 --role 总监 --name 总监·main 写 JSONL 原始字节严格 UTF-8 无 GBK */
  if (DM_TRUE == dao__wevo_find_cli_bin(pcSelfBin, &stBin))
  {
    dao_sb_st stCliRoot;
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stRes;
    dao_sb_st stRecDir;

    dao_sb_init(&stCliRoot);
    dao_sb_init(&stRecDir);
    dao__wevo_mk_tmp("dao052_utf8", &stCliRoot);
    dao__wevo_write_file(stCliRoot.pcData, "ti/config.toml",
                         "[storage]\ngit_commit = false\n[cards]\nwarn_bytes = 10240\n");
    dao__wevo_write_file(stCliRoot.pcData, "yong/code-flow/config.toml",
                         "[cards]\nwarn_bytes = 10240\n");
    {
      const char *apcCmd[] = {
          stBin.pcData,
          "--root",
          stCliRoot.pcData,
          "--flow",
          "code-flow",
          "--role",
          "\xe6\x80\xbb\xe7\x9b\x91",
          "--name",
          "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7main",
          "start-task",
          "episode=ep-utf8",
          "subtask=\xe4\xb8\xad\xe6\x96\x87\xe6\xb5\x8b\xe8\xaf\x95",
          "goal=\xe9\xaa\x8c\xe8\xaf\x81UTF8",
          "kind=\xe5\x9b\xba\xe5\xae\x9a",
          NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
            "TC-03 CLI start-task with UTF-8 Chinese --role/--name exits 0");
      dao_spawn_res_free(&stRes);
    }
    {
      dao_record_store_st stStore;
      dao_event_list_st stEvs;
      dao_load_report_st stRep;
      dao_error_st stIgn;
      bool_t bFoundUtf8 = DM_FALSE;
      size_t uE = 0u;

      (void)dao_sb_appendf(&stRecDir, "%s/yong/code-flow/data/records", stCliRoot.pcData);
      dao_err_clear(&stIgn);
      if (DAO_ERR_OK == dao_records_store_init(stRecDir.pcData, NULL, &stStore))
      {
        if (DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stIgn))
        {
          for (uE = 0u; uE < stEvs.uLen; uE++)
          {
            if ((DAO_ROLE_DIRECTOR == stEvs.pstItems[uE].stActor.eRole) &&
                (NULL != stEvs.pstItems[uE].stActor.pcName) &&
                (0 == strcmp(stEvs.pstItems[uE].stActor.pcName,
                             "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7main")))
            {
              bFoundUtf8 = DM_TRUE;
            }
          }
          dao_event_list_free(&stEvs);
          dao_load_report_free(&stRep);
        }
        dao_records_store_free(&stStore);
      }
      CHECK(DM_TRUE == bFoundUtf8,
            "TC-03 JSONL actor.name is exact UTF-8 '总监·main' (zero GBK corruption)");
    }
    (void)dm_fs_rm_rf(stCliRoot.pcData);
    dao_sb_free(&stRecDir);
    dao_sb_free(&stCliRoot);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stMockPy);
  dao_sb_free(&stCodexHome);
  dao_sb_free(&stZhDir);
  dao_sb_free(&stWinTr);
  dao_sb_free(&stBin);
  dao_sb_free(&stRoot);
  return;
}

static void dao__tc_dao055_cli_evidence_and_all_flows(dm_in const char *pcSelfBin)
{
  dao_sb_st stBin;
  dao_sb_st stRoot;
  dao_sb_st stArtPath;
  dao_sb_st stEvArg;
  dao_sb_st stOutArg;
  dao_sb_st stTaskArg;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stSpawn;
  dao_json_st *pstDoc = NULL;
  dao_error_st stErr;
  char acTaskId[64];

  dao_sb_init(&stBin);
  dao_sb_init(&stRoot);
  dao_sb_init(&stArtPath);
  dao_sb_init(&stEvArg);
  dao_sb_init(&stOutArg);
  dao_sb_init(&stTaskArg);
  dao_err_clear(&stErr);
  acTaskId[0] = '\0';

  if (DM_FALSE == dao__wevo_find_cli_bin(pcSelfBin, &stBin))
  {
    CHECK(DM_FALSE, "DAO-055 CLI binary found");
    dao_sb_free(&stTaskArg);
    dao_sb_free(&stOutArg);
    dao_sb_free(&stEvArg);
    dao_sb_free(&stArtPath);
    dao_sb_free(&stRoot);
    dao_sb_free(&stBin);
    return;
  }

  dao__wevo_mk_tmp("dao055_cli", &stRoot);
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml", "git_commit = false\n");
  dao__wevo_write_file(stRoot.pcData, "yong/alpha/config.toml",
                       "[export]\nrole_order = [\"岗位\", \"总监\"]\n");
  dao__wevo_write_file(
      stRoot.pcData, "yong/alpha/dao/public/dao-a.md",
      "---\nid: dao-a\nlayer: 道\ntitle: 测试道卡\nparent: []\nuse_when: 通用\nnot_when: 无\n"
      "problem_types: [质量]\npreconditions: [有目标, 有环境]\nlifecycle: 在用\nversion: 1\n---\n"
      "# 测试道卡\n## 原则\n稳。\n## 执行清单\n- [ ] 检查1\n- [ ] 检查2\n"
      "## AI 做不到的\n人工。\n## 做法\n1. 做。\n## 做到什么算好\n好。\n"
      "## 为什么成立\n稳。\n## 什么现象说明它可能错了\n错。\n## 来源与继承\n无。\n");
  dao__wevo_write_file(stRoot.pcData, "art.txt", "dao055 artifact evidence\n");
  (void)dao_sb_appendf(&stArtPath, "%s/art.txt", stRoot.pcData);

  /* 1. report-gap with numeric/bool-like string values (evidence="100", source_chat="42", boundary="true") */
  {
    const char *apcArgv[] = {
        stBin.pcData, "--no-hub",   "--root",      stRoot.pcData, "--flow", "ti",
        "--role",     "岗位",       "--name",      "研发·1",      "report-gap",
        "layer=势",   "goal=6/40",  "evidence=100", "source_chat=42",
        "boundary=true", "--note",  "12345",       NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = stBin.pcData;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 5000u;
    CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "DAO-055 CLI report-gap spawn ok");
    CHECK(0 == stSpawn.i64ExitCode, "DAO-055 CLI report-gap exits 0 with numeric evidence=100");
    if ((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData))
    {
      CHECK(DAO_ERR_OK == dao_json_parse(stSpawn.stStdout.pcData, &pstDoc, &stErr),
            "DAO-055 CLI report-gap output valid JSON");
      if (NULL != pstDoc)
      {
        const dao_json_st *pstEv = dao_json_obj_get(pstDoc, "evidence");
        const dao_json_st *pstSc = dao_json_obj_get(pstDoc, "source_chat");
        const dao_json_st *pstBd = dao_json_obj_get(pstDoc, "boundary");
        CHECK((NULL != pstEv) && (DAO_JSON_STR == pstEv->eType) &&
                  (0 == strcmp(pstEv->u.pcStr, "100")),
              "DAO-055 CLI report-gap preserves evidence='100' as string");
        CHECK((NULL != pstSc) && (DAO_JSON_STR == pstSc->eType) &&
                  (0 == strcmp(pstSc->u.pcStr, "42")),
              "DAO-055 CLI report-gap preserves source_chat='42' as string");
        CHECK((NULL != pstBd) && (DAO_JSON_STR == pstBd->eType) &&
                  (0 == strcmp(pstBd->u.pcStr, "true")),
              "DAO-055 CLI report-gap preserves boundary='true' as string");
        dao_json_free(pstDoc);
        pstDoc = NULL;
      }
    }
    dao_spawn_res_free(&stSpawn);
  }

  /* 2. dao finish with JSON array evidence='[".../art.txt"]' must still parse as array */
  {
    const char *apcStart[16] = {stBin.pcData,    "--root", stRoot.pcData, "--flow",
                                "alpha",         "--role", "岗位",        "--name",
                                "研发·1",        "start-task", "episode=ep01",
                                "subtask=回填",  "goal=测试finish数组evidence",
                                "kind=固定",     NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = stBin.pcData;
    stCfg.ppcArgv = apcStart;
    stCfg.u32TimeoutMs = 5000u;
    CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "DAO-055 CLI start-task spawn ok");
    if ((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData) &&
        (DAO_ERR_OK == dao_json_parse(stSpawn.stStdout.pcData, &pstDoc, &stErr)))
    {
      const dao_json_st *pstTid = dao_json_obj_get(pstDoc, "task");
      if ((NULL != pstTid) && (DAO_JSON_STR == pstTid->eType))
      {
        (void)snprintf(acTaskId, sizeof(acTaskId), "%s", pstTid->u.pcStr);
      }
      dao_json_free(pstDoc);
      pstDoc = NULL;
    }
    dao_spawn_res_free(&stSpawn);
  }
  CHECK('\0' != acTaskId[0], "DAO-055 CLI got task id for finish evidence regression");

  if ('\0' != acTaskId[0])
  {
    (void)dao_sb_appendf(&stTaskArg, "task=%s", acTaskId);
    {
      const char *apcSel[14] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "alpha",
                                "--role",     "岗位",   "--name",      "研发·1", "select-chain",
                                stTaskArg.pcData, "cards=[\"dao-a\"]",
                                "preconditions=[1,2]", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcSel;
      stCfg.u32TimeoutMs = 5000u;
      CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "DAO-055 CLI select-chain ok");
      CHECK(0 == stSpawn.i64ExitCode, "DAO-055 CLI select-chain exits 0");
      dao_spawn_res_free(&stSpawn);
    }

    (void)dao_sb_appendf(&stOutArg, "outputs=[\"%s\"]", stArtPath.pcData);
    (void)dao_sb_appendf(&stEvArg, "evidence=[\"%s\"]", stArtPath.pcData);
    {
      const char *apcFin[18] = {stBin.pcData,
                                "--root",
                                stRoot.pcData,
                                "--flow",
                                "alpha",
                                "--role",
                                "岗位",
                                "--name",
                                "研发·1",
                                "finish",
                                stTaskArg.pcData,
                                stOutArg.pcData,
                                "achieved=达到",
                                "effect=5",
                                "result=验证evidence数组不受report-gap影响",
                                "checklist={\"dao-a\":[1,2]}",
                                stEvArg.pcData,
                                NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcFin;
      stCfg.u32TimeoutMs = 5000u;
      CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "DAO-055 CLI finish spawn ok");
      CHECK(0 == stSpawn.i64ExitCode,
            "DAO-055 CLI finish accepts JSON array evidence='[...]' without conflict");
      dao_spawn_res_free(&stSpawn);
    }
  }

  /* 3. dao queue --all-flows CLI switch end-to-end */
  {
    const char *apcQ[] = {stBin.pcData, "--no-hub", "--root", stRoot.pcData, "--flow", "alpha",
                          "--role",     "总监",     "--name", "总监·qa",     "queue",
                          "--all-flows", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = stBin.pcData;
    stCfg.ppcArgv = apcQ;
    stCfg.u32TimeoutMs = 5000u;
    CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "DAO-055 CLI queue --all-flows spawn ok");
    CHECK(0 == stSpawn.i64ExitCode, "DAO-055 CLI queue --all-flows exits 0");
    if ((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData))
    {
      CHECK(DAO_ERR_OK == dao_json_parse(stSpawn.stStdout.pcData, &pstDoc, &stErr),
            "DAO-055 CLI queue --all-flows valid JSON");
      if (NULL != pstDoc)
      {
        const dao_json_st *pstAf = dao_json_obj_get(pstDoc, "all_flows");
        const dao_json_st *pstTg = dao_json_obj_get(pstDoc, "total_gaps");
        const dao_json_st *pstItems = dao_json_obj_get(pstDoc, "items");
        CHECK((NULL != pstAf) && (DAO_JSON_BOOL == pstAf->eType) && (DM_TRUE == pstAf->u.bVal),
              "DAO-055 CLI queue --all-flows returns all_flows=true");
        CHECK((NULL != pstTg) && (DAO_JSON_INT == pstTg->eType) && (1 == pstTg->u.i64Val),
              "DAO-055 CLI queue --all-flows sees ti gap from alpha flow");
        CHECK((NULL != pstItems) && (DAO_JSON_ARR == pstItems->eType) &&
                  (1u == pstItems->u.stArr.uLen),
              "DAO-055 CLI queue --all-flows items has 1 gap");
        dao_json_free(pstDoc);
        pstDoc = NULL;
      }
    }
    dao_spawn_res_free(&stSpawn);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stTaskArg);
  dao_sb_free(&stOutArg);
  dao_sb_free(&stEvArg);
  dao_sb_free(&stArtPath);
  dao_sb_free(&stRoot);
  dao_sb_free(&stBin);
  return;
}

static size_t dao__wevo_count_kind_in_dir(dm_in const char *pcRecDir, dm_in const char *pcKind)
{
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_error_st stIgn;
  size_t uCnt = 0u;
  size_t uIdx = 0u;

  dao_err_clear(&stIgn);
  if (DAO_ERR_OK != dao_records_store_init(pcRecDir, "local", &stStore))
  {
    return 0u;
  }
  if (DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stIgn))
  {
    for (uIdx = 0u; uIdx < stEvs.uLen; uIdx++)
    {
      if ((NULL != stEvs.pstItems[uIdx].pcKind) &&
          (0 == strcmp(stEvs.pstItems[uIdx].pcKind, pcKind)))
      {
        uCnt++;
      }
    }
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);
  }
  dao_records_store_free(&stStore);
  return uCnt;
}

static void dao__tc_dao065_resolve_gap(dm_in const char *pcSelfBin)
{
  dao_sb_st stBin;
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_sb_st stDirPath;
  dao_ctx_st *pstTiCtx = NULL;
  dao_ctx_st *pstAlphaCtx = NULL;
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_actor_st stDir;
  dao_actor_st stUser;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  dao_call_req_st stReq;
  char acGapTiMissing[64];
  char acGapAlphaCap[64];
  char acGapTiJudge[64];
  char acGapUser[64];
  const char *pcVal = NULL;

  dao_sb_init(&stBin);
  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao_sb_init(&stDirPath);
  acGapTiMissing[0] = '\0';
  acGapAlphaCap[0] = '\0';
  acGapTiJudge[0] = '\0';
  acGapUser[0] = '\0';

  dao__wevo_mk_tmp("dao065_rgap", &stRoot);
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml",
                       "[storage]\ngit_commit = false\n[cards]\nwarn_bytes = 10240\n");
  dao__wevo_write_file(stRoot.pcData, "yong/alpha/config.toml",
                       "[storage]\ngit_commit = false\n[cards]\nwarn_bytes = 10240\n");
  dao__wevo_write_file(
      stRoot.pcData, "ti/dao/public/dao-ti-rg.md",
      "---\nid: dao-ti-rg\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: \xe4\xbd\x93\xe9\x81\x93\xe5\x8d\xa1\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  dao__wevo_write_file(
      stRoot.pcData, "yong/alpha/dao/public/dao-alpha-rg.md",
      "---\nid: dao-alpha-rg\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: alpha\xe9\x81\x93\xe5\x8d\xa1\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");

  dao_err_clear(&stErr);
  (void)dm_os_setenv("DAO_DEVICE", "TIHOST");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTiCtx, &stErr),
        "DAO-065 open ti ctx ok");
  (void)dm_os_setenv("DAO_DEVICE", "ALPHAHOST");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "alpha", &pstAlphaCtx, &stErr),
        "DAO-065 open alpha ctx ok");
  (void)dm_os_unsetenv("DAO_DEVICE");
  CHECK(DAO_ERR_OK == dao_actor_from("岗位", "研发·rg", "test", &stPost, &stErr),
        "DAO-065 make post actor ok");
  CHECK(DAO_ERR_OK == dao_actor_from("质检", "质检·rg", "test", &stQc, &stErr),
        "DAO-065 make qc actor ok");
  CHECK(DAO_ERR_OK == dao_actor_from("总监", "总监·rg", "test", &stDir, &stErr),
        "DAO-065 make director actor ok");
  CHECK(DAO_ERR_OK == dao_actor_from("用户", "", "test", &stUser, &stErr),
        "DAO-065 make user actor ok");
  stUser.bVerified = DM_TRUE;

  /* 1. Report 4 gaps across ti (缺卡 x2, 能力缺口 x1) and alpha (能力缺口 x1) */
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstTiCtx;
  stReq.pstActor = &stPost;
  stReq.pcTool = "dao_report_gap";
  stReq.pcArgsJson = "{\"kind\":\"缺卡\",\"layer\":\"术\",\"goal\":\"体层缺卡测试一\","
                     "\"source_chat\":\"chat-a\",\"evidence\":\"实证一\",\"boundary\":\"仅体层\"}";
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-065 report ti 缺卡 #1 ok");
  if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
  {
    pcVal = dao_st_jstr(pstJ, "gap");
    (void)snprintf(acGapTiMissing, sizeof(acGapTiMissing), "%s", (NULL != pcVal) ? pcVal : "");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  stReq.pcArgsJson = "{\"kind\":\"缺卡\",\"layer\":\"法\",\"goal\":\"体层缺卡供judge测试\","
                     "\"source_chat\":\"chat-b\",\"evidence\":\"实证二\",\"boundary\":\"仅体层\"}";
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-065 report ti 缺卡 #2 ok");
  if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
  {
    pcVal = dao_st_jstr(pstJ, "gap");
    (void)snprintf(acGapTiJudge, sizeof(acGapTiJudge), "%s", (NULL != pcVal) ? pcVal : "");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-rg\",\"step\":\"校验步骤\","
                     "\"note\":\"体层能力缺口供用户销账\","
                     "\"source_chat\":\"chat-c\",\"evidence\":\"实证三\",\"boundary\":\"不适用旧流\"}";
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-065 report ti 能力缺口 ok");
  if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
  {
    pcVal = dao_st_jstr(pstJ, "gap");
    (void)snprintf(acGapUser, sizeof(acGapUser), "%s", (NULL != pcVal) ? pcVal : "");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  stReq.pstCtx = pstAlphaCtx;
  stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-alpha-rg\",\"step\":\"跨流步骤\","
                     "\"note\":\"alpha流能力缺口跨流定位\","
                     "\"source_chat\":\"chat-d\",\"evidence\":\"实证四\",\"boundary\":\"仅alpha\"}";
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-065 report alpha 能力缺口 ok");
  if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
  {
    pcVal = dao_st_jstr(pstJ, "gap");
    (void)snprintf(acGapAlphaCap, sizeof(acGapAlphaCap), "%s", (NULL != pcVal) ? pcVal : "");
    dao_json_free(pstJ);
    pstJ = NULL;
  }
  CHECK(('\0' != acGapTiMissing[0]) && ('\0' != acGapAlphaCap[0]) && ('\0' != acGapTiJudge[0]) &&
            ('\0' != acGapUser[0]),
        "DAO-065 all 4 gap IDs generated");

  /* 2. Permission check: post and qc must be rejected by dao_resolve_gap */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"权限校验\"}",
                       acGapAlphaCap);
  stReq.pstCtx = pstAlphaCtx;
  stReq.pcTool = "dao_resolve_gap";
  stReq.pcArgsJson = stArgs.pcData;
  stReq.pstActor = &stPost;
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_PERMISSION == dao_call(&stReq, &stOut, &stErr),
        "DAO-065 post role rejected by dao_resolve_gap");
  stReq.pstActor = &stQc;
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_PERMISSION == dao_call(&stReq, &stOut, &stErr),
        "DAO-065 qc role rejected by dao_resolve_gap");

  /* 3. Invalid resolution rejected */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"gap\":\"%s\",\"resolution\":\"随便关\",\"reason\":\"非法结论\"}",
                       acGapAlphaCap);
  stReq.pstActor = &stDir;
  stReq.pcArgsJson = stArgs.pcData;
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_ARGS == dao_call(&stReq, &stOut, &stErr),
        "DAO-065 invalid resolution rejected with DAO_ERR_ARGS");

  /* 3b. DAO-067 U4b physical hard lock: negative checks before step 4 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"缺少u4b应被拦\"}",
                       acGapAlphaCap);
  stReq.pstCtx = pstAlphaCtx;
  stReq.pstActor = &stDir;
  stReq.pcTool = "dao_resolve_gap";
  stReq.pcArgsJson = stArgs.pcData;
  dao_sb_clear(&stOut);
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
        "DAO-067 resolve-gap with source_chat & 已落地 missing u4b rejected with DAO_ERR_GATE");
  CHECK((NULL != strstr(stErr.acMessage, "chat-d")) &&
            (NULL != strstr(stErr.acMessage, "--u4b")),
        "DAO-067 missing u4b error mentions source_chat and --u4b guidance");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"非法u4b应被拦\","
      "\"u4b\":\"BYPASS\",\"u4b_note\":\"非法枚举说明\"}",
      acGapAlphaCap);
  stReq.pcArgsJson = stArgs.pcData;
  dao_sb_clear(&stOut);
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
        "DAO-067 resolve-gap with illegal u4b rejected with DAO_ERR_GATE");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"过短u4b_note应被拦\","
      "\"u4b\":\"PASS\",\"u4b_note\":\"好\"}",
      acGapAlphaCap);
  stReq.pcArgsJson = stArgs.pcData;
  dao_sb_clear(&stOut);
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
        "DAO-067 resolve-gap with too-short u4b_note (<2 UTF-8 chars) rejected with DAO_ERR_GATE");

  /* 4. CLI resolve-gap without --flow auto-locates alpha gap & parses all-numeric --commit 1234567 as string */
  if (DM_TRUE == dao__wevo_find_cli_bin(pcSelfBin, &stBin))
  {
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stSpawn;
    const char *apcResCli[] = {
        stBin.pcData,   "--root",       stRoot.pcData, "--role",    "director",
        "--name",       "总监·cli",     "resolve-gap", "--gap",     acGapAlphaCap,
        "--resolution", "已落地",       "--reason",    "跨流自动定位销账",
        "--commit",     "1234567",      "--issue",     "DAO-065",   "--u4b",
        "PASS",         "--u4b-note",   "原对话三问回审通过",        NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = stBin.pcData;
    stCfg.ppcArgv = apcResCli;
    stCfg.u32TimeoutMs = 5000u;
    CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn)) && (0 == stSpawn.i64ExitCode),
          "DAO-065 CLI resolve-gap without --flow exits 0");
    if (NULL != stSpawn.stStdout.pcData)
    {
      dao_err_clear(&stErr);
      if (DAO_ERR_OK == dao_json_parse(stSpawn.stStdout.pcData, &pstJ, &stErr))
      {
        const dao_json_st *pstCmt = dao_json_obj_get(pstJ, "commit");
        const char *pcHow = dao_st_jstr(pstJ, "how");
        CHECK(0 == strcmp(dao_st_jstr(pstJ, "flow"), "alpha"),
              "DAO-065 CLI auto-located owning flow=alpha");
        CHECK((NULL != pstCmt) && (DAO_JSON_STR == pstCmt->eType) &&
                  (0 == strcmp(pstCmt->u.pcStr, "1234567")),
              "DAO-065 all-numeric --commit 1234567 parsed as string");
        CHECK(0 == strcmp(dao_st_jstr(pstJ, "issue"), "DAO-065"),
              "DAO-065 --issue DAO-065 preserved");
        CHECK(0 == strcmp(dao_st_jstr(pstJ, "u4b"), "PASS"),
              "DAO-067 CLI resolve-gap echoes u4b=PASS");
        CHECK(0 == strcmp(dao_st_jstr(pstJ, "u4b_note"), "原对话三问回审通过"),
              "DAO-067 CLI resolve-gap echoes --u4b-note");
        CHECK((NULL != pcHow) && (NULL != strstr(pcHow, "[\xe5\xb7\xb2\xe8\x90\xbd\xe5\x9c\xb0]")) &&
                  (NULL != strstr(pcHow, "commit=1234567")) &&
                  (NULL != strstr(pcHow, "issue=DAO-065")) &&
                  (NULL != strstr(pcHow, "u4b=PASS")),
              "DAO-065/067 backward-compatible how field formatted with actor/resolution/commit/issue/u4b");
        dao_json_free(pstJ);
        pstJ = NULL;
      }
    }
    dao_spawn_res_free(&stSpawn);
  }
  else
  {
    CHECK(DM_FALSE, "DAO-065 dao CLI binary found");
  }

  /* Verify gap_resolved landed ONLY in yong/alpha/data/records and NOT in ti or root */
  dao_sb_clear(&stDirPath);
  (void)dao_sb_appendf(&stDirPath, "%s/yong/alpha/data/records", stRoot.pcData);
  CHECK(1u == dao__wevo_count_kind_in_dir(stDirPath.pcData, "gap_resolved"),
        "DAO-065 alpha records received 1 gap_resolved event");
  dao_sb_clear(&stDirPath);
  (void)dao_sb_appendf(&stDirPath, "%s/ti/data/records", stRoot.pcData);
  CHECK(0u == dao__wevo_count_kind_in_dir(stDirPath.pcData, "gap_resolved"),
        "DAO-065 ti records received 0 cross-flow miswritten gap_resolved events");
  dao_sb_clear(&stDirPath);
  (void)dao_sb_appendf(&stDirPath, "%s/data/records", stRoot.pcData);
  CHECK(0u == dao__wevo_count_kind_in_dir(stDirPath.pcData, "gap_resolved"),
        "DAO-065 root data/records received 0 miswritten gap_resolved events");

  /* 5. Verify queue --all-flows total_gaps decremented from 4 -> 3 */
  stReq.pstCtx = pstAlphaCtx;
  stReq.pstActor = &stDir;
  stReq.pcTool = "dao_queue";
  stReq.pcArgsJson = "{\"all_flows\":true}";
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-065 queue all_flows ok");
  if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
  {
    const dao_json_st *pstTg = dao_json_obj_get(pstJ, "total_gaps");
    CHECK((NULL != pstTg) && (DAO_JSON_INT == pstTg->eType) && (3 == pstTg->u.i64Val),
          "DAO-065 queue all_flows total_gaps decremented 4 -> 3");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* 6. Duplicate close protection: resolving same gap again must fail with DAO_ERR_GATE */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"gap\":\"%s\",\"resolution\":\"不采纳\",\"reason\":\"重复覆写尝试\"}",
                       acGapAlphaCap);
  stReq.pstCtx = pstTiCtx;
  stReq.pstActor = &stDir;
  stReq.pcTool = "dao_resolve_gap";
  stReq.pcArgsJson = stArgs.pcData;
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
        "DAO-065 duplicate resolve-gap rejected with DAO_ERR_GATE (no overwrite)");
  dao_sb_clear(&stDirPath);
  (void)dao_sb_appendf(&stDirPath, "%s/yong/alpha/data/records", stRoot.pcData);
  CHECK(1u == dao__wevo_count_kind_in_dir(stDirPath.pcData, "gap_resolved"),
        "DAO-065 duplicate attempt wrote 0 extra gap_resolved events");

  /* 7. Cross-flow resolve-gap from alpha ctx closes ti 缺卡 gap into ti/data/records */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"gap\":\"%s\",\"resolution\":\"已合并\",\"reason\":\"已合入本波治理\"}",
                       acGapTiMissing);
  stReq.pstCtx = pstAlphaCtx;
  stReq.pstActor = &stDir;
  stReq.pcTool = "dao_resolve_gap";
  stReq.pcArgsJson = stArgs.pcData;
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
        "DAO-065 cross-flow resolve-gap closes ti 缺卡 from alpha ctx");
  if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
  {
    CHECK(0 == strcmp(dao_st_jstr(pstJ, "flow"), "ti"),
          "DAO-065 resolved ti 缺卡 reports flow=ti");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* 8. User role can also close gap via dao_resolve_gap */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"gap\":\"%s\",\"resolution\":\"重复\",\"reason\":\"与既有提案重复\"}",
                       acGapUser);
  stReq.pstCtx = pstAlphaCtx;
  stReq.pstActor = &stUser;
  stReq.pcTool = "dao_resolve_gap";
  stReq.pcArgsJson = stArgs.pcData;
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
        "DAO-065 user role resolves ti 能力缺口 via cross-flow dao_resolve_gap");

  /* 9a. DAO-068 P0-1: dao_judge MUST reject gap carrying source_chat (prevents U4b bypass) */
  {
    size_t uTiResBefore = 0u;
    dao_sb_clear(&stDirPath);
    (void)dao_sb_appendf(&stDirPath, "%s/ti/data/records", stRoot.pcData);
    uTiResBefore = dao__wevo_count_kind_in_dir(stDirPath.pcData, "gap_resolved");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"judgment\":\"%s\",\"note\":\"试图绕过U4b直接关单\"}",
                         acGapTiJudge);
    stReq.pstCtx = pstTiCtx;
    stReq.pstActor = &stDir;
    stReq.pcTool = "dao_judge";
    stReq.pcArgsJson = stArgs.pcData;
    dao_sb_clear(&stOut);
    dao_err_clear(&stErr);
    CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
          "DAO-068 dao_judge blocks gap with source_chat (prevents U4b bypass)");
    CHECK((NULL != strstr(stErr.acMessage, "chat-b")) &&
              (NULL != strstr(stErr.acMessage, "resolve-gap")),
          "DAO-068 dao_judge error cites source_chat and resolve-gap");
    CHECK(uTiResBefore == dao__wevo_count_kind_in_dir(stDirPath.pcData, "gap_resolved"),
          "DAO-068 blocked dao_judge wrote 0 gap_resolved events");

    /* Close acGapTiJudge legally via dao_resolve_gap with U4b=PASS */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"合法闭环缺卡\","
                         "\"u4b\":\"PASS\",\"u4b_note\":\"原对话回审确认\"}",
                         acGapTiJudge);
    stReq.pcTool = "dao_resolve_gap";
    stReq.pcArgsJson = stArgs.pcData;
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
          "DAO-068 acGapTiJudge closed via dao_resolve_gap with U4b=PASS");
  }

  /* 9b. DAO-068: dao_judge still supports no-source_chat gap, blocks whitespace note & dup close */
  {
    char acGapNoSrcJudge[64];
    acGapNoSrcJudge[0] = '\0';
    stReq.pstCtx = pstTiCtx;
    stReq.pstActor = &stPost;
    stReq.pcTool = "dao_report_gap";
    stReq.pcArgsJson = "{\"layer\":\"道\",\"goal\":\"内部无source_chat缺卡\"}";
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
          "DAO-068 report no-source_chat gap for judge compat ok");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      pcVal = dao_st_jstr(pstJ, "gap");
      (void)snprintf(acGapNoSrcJudge, sizeof(acGapNoSrcJudge), "%s", (NULL != pcVal) ? pcVal : "");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    stReq.pstActor = &stDir;
    stReq.pcTool = "dao_judge";

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"judgment\":\"%s\",\"note\":\"   \"}", acGapNoSrcJudge);
    stReq.pcArgsJson = stArgs.pcData;
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
          "DAO-068 dao_judge rejects whitespace-only note");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"judgment\":\"%s\",\"note\":\"内部缺卡经judge闭环\"}",
                         acGapNoSrcJudge);
    stReq.pcArgsJson = stArgs.pcData;
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
          "DAO-068 dao_judge closes no-source_chat gap successfully");

    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
          "DAO-068 duplicate dao_judge on closed gap rejected with DAO_ERR_GATE");
  }

  /* 10. Verify queue --all-flows total_gaps is now 0 */
  stReq.pstCtx = pstAlphaCtx;
  stReq.pstActor = &stDir;
  stReq.pcTool = "dao_queue";
  stReq.pcArgsJson = "{\"all_flows\":true}";
  dao_sb_clear(&stOut);
  CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-065 final queue all_flows ok");
  if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
  {
    const dao_json_st *pstTg = dao_json_obj_get(pstJ, "total_gaps");
    CHECK((NULL != pstTg) && (DAO_JSON_INT == pstTg->eType) && (0 == pstTg->u.i64Val),
          "DAO-065 final queue all_flows total_gaps == 0");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* 11. DAO-067 U4b SKIP_USER / SKIP_CLOSED pass + no-source_chat & 不采纳 exemptions */
  {
    char acGapSkipUser[64];
    char acGapSkipClosed[64];
    char acGapNoSrc[64];
    char acGapReject[64];

    acGapSkipUser[0] = '\0';
    acGapSkipClosed[0] = '\0';
    acGapNoSrc[0] = '\0';
    acGapReject[0] = '\0';

    stReq.pstCtx = pstTiCtx;
    stReq.pstActor = &stPost;
    stReq.pcTool = "dao_report_gap";

    stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-rg\",\"step\":\"s1\","
                       "\"note\":\"SKIP_USER验证\",\"source_chat\":\"chat-u\","
                       "\"evidence\":\"实证U\",\"boundary\":\"仅体层\"}";
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-067 report gap for SKIP_USER ok");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      pcVal = dao_st_jstr(pstJ, "gap");
      (void)snprintf(acGapSkipUser, sizeof(acGapSkipUser), "%s", (NULL != pcVal) ? pcVal : "");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-rg\",\"step\":\"s2\","
                       "\"note\":\"SKIP_CLOSED验证\",\"source_chat\":\"chat-cl\","
                       "\"evidence\":\"实证CL\",\"boundary\":\"仅体层\"}";
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-067 report gap for SKIP_CLOSED ok");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      pcVal = dao_st_jstr(pstJ, "gap");
      (void)snprintf(acGapSkipClosed, sizeof(acGapSkipClosed), "%s", (NULL != pcVal) ? pcVal : "");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-rg\",\"step\":\"s3\","
                       "\"note\":\"无source_chat内部提案\","
                       "\"evidence\":\"内部自研\",\"boundary\":\"仅体层\"}";
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-067 report gap without source_chat ok");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      pcVal = dao_st_jstr(pstJ, "gap");
      (void)snprintf(acGapNoSrc, sizeof(acGapNoSrc), "%s", (NULL != pcVal) ? pcVal : "");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-rg\",\"step\":\"s4\","
                       "\"note\":\"不采纳豁免验证\",\"source_chat\":\"chat-rej\","
                       "\"evidence\":\"实证R\",\"boundary\":\"仅体层\"}";
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-067 report gap for 不采纳 ok");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      pcVal = dao_st_jstr(pstJ, "gap");
      (void)snprintf(acGapReject, sizeof(acGapReject), "%s", (NULL != pcVal) ? pcVal : "");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    stReq.pstActor = &stDir;
    stReq.pcTool = "dao_resolve_gap";

    /* SKIP_USER passes and echoes u4b/u4b_note */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"用户直认落地\","
        "\"u4b\":\"SKIP_USER\",\"u4b_note\":\"用户拍板代核放行\"}",
        acGapSkipUser);
    stReq.pcArgsJson = stArgs.pcData;
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
          "DAO-067 resolve-gap with u4b=SKIP_USER succeeds");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      CHECK(0 == strcmp(dao_st_jstr(pstJ, "u4b"), "SKIP_USER"),
            "DAO-067 resolve-gap echoes u4b=SKIP_USER");
      CHECK(0 == strcmp(dao_st_jstr(pstJ, "u4b_note"), "用户拍板代核放行"),
            "DAO-067 resolve-gap echoes u4b_note for SKIP_USER");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    /* SKIP_CLOSED passes and echoes u4b/u4b_note */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"原会话已关闭\","
        "\"u4b\":\"SKIP_CLOSED\",\"u4b_note\":\"原对话已关由用户直认\"}",
        acGapSkipClosed);
    stReq.pcArgsJson = stArgs.pcData;
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
          "DAO-067 resolve-gap with u4b=SKIP_CLOSED succeeds");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      CHECK(0 == strcmp(dao_st_jstr(pstJ, "u4b"), "SKIP_CLOSED"),
            "DAO-067 resolve-gap echoes u4b=SKIP_CLOSED");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    /* Pre-check rejects illegal u4b even when source_chat is absent */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"非法u4b前置拦截\","
        "\"u4b\":\"INVALID\"}",
        acGapNoSrc);
    stReq.pcArgsJson = stArgs.pcData;
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
          "DAO-067 illegal u4b rejected upfront even on no-source_chat gap");

    /* No source_chat internal gap closes as 已落地 without u4b */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"内部自研免u4b\"}",
        acGapNoSrc);
    stReq.pcArgsJson = stArgs.pcData;
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
          "DAO-067 gap without source_chat closes as 已落地 without u4b");

    /* 不采纳 with source_chat closes without u4b (exempt alongside 已合并/重复) */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"gap\":\"%s\",\"resolution\":\"不采纳\",\"reason\":\"与体层定位不符\"}",
        acGapReject);
    stReq.pcArgsJson = stArgs.pcData;
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
          "DAO-067 resolution=不采纳 with source_chat exempted from u4b");
  }

  /* 12. DAO-068 P0-2 + P1-6: same-dir explicit flow="ti" & pcFlow==NULL default ctx +
   * whitespace bypass rejection on reason / u4b_note / --as-user quote */
  {
    dao_ctx_st *pstDefCtx = NULL;
    dao_sb_st stLegRoot;
    dao_ctx_st *pstLegCtx = NULL;
    char acGapDefA[64];
    char acGapDefB[64];
    char acGapDefU4b[64];
    char acGapLegA[64];

    acGapDefA[0] = '\0';
    acGapDefB[0] = '\0';
    acGapDefU4b[0] = '\0';
    acGapLegA[0] = '\0';
    dao_sb_init(&stLegRoot);

    /* 12-pre: Non-v5 repo where pcFlow==NULL and flow="ti" resolve to the EXACT same dir */
    dao__wevo_mk_tmp("dao068_samedir", &stLegRoot);
    dao__wevo_write_file(stLegRoot.pcData, "config.toml", "[storage]\ngit_commit = false\n");
    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_ctx_open(stLegRoot.pcData, NULL, &pstLegCtx, &stErr),
          "DAO-068 open same-dir non-v5 default ctx ok");
    if (NULL != pstLegCtx)
    {
      stReq.pstCtx = pstLegCtx;
      stReq.pstActor = &stPost;
      stReq.pcTool = "dao_report_gap";
      stReq.pcArgsJson = "{\"layer\":\"道\",\"goal\":\"同目录显式flow回归\"}";
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-068 report gapLegA ok");
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
      {
        pcVal = dao_st_jstr(pstJ, "gap");
        (void)snprintf(acGapLegA, sizeof(acGapLegA), "%s", (NULL != pcVal) ? pcVal : "");
        dao_json_free(pstJ);
        pstJ = NULL;
      }

      stReq.pstActor = &stDir;
      stReq.pcTool = "dao_resolve_gap";
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"gap\":\"%s\",\"flow\":\"ti\",\"resolution\":\"已落地\","
                           "\"reason\":\"同目录显式flow成功\"}",
                           acGapLegA);
      stReq.pcArgsJson = stArgs.pcData;
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
            "DAO-068 P0-2 same-dir explicit flow=ti succeeds (not NOT_FOUND)");
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
      {
        CHECK(0 == strcmp(dao_st_jstr(pstJ, "flow"), "ti"),
              "DAO-068 same-dir explicit flow=ti reports flow=ti");
        dao_json_free(pstJ);
        pstJ = NULL;
      }
      dao_ctx_free(pstLegCtx);
    }
    (void)dm_fs_rm_rf(stLegRoot.pcData);
    dao_sb_free(&stLegRoot);

    /* 12a-12g: v5 default (pcFlow==NULL) ctx fail-closed mutating guard + cross-flow resolve-gap */
    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, NULL, &pstDefCtx, &stErr),
          "DAO-068 open default (pcFlow==NULL) ctx ok");
    if (NULL != pstDefCtx)
    {
      dao_sb_st stOrphanDir;
      dao_sb_init(&stOrphanDir);
      (void)dao_plat_path_join(&stOrphanDir, stRoot.pcData, "data/records");

      /* DAO-083 ISSUE-02: v5 pcFlow==NULL MUST reject dao_report_gap with DAO_ERR_ARGS */
      stReq.pstCtx = pstDefCtx;
      stReq.pstActor = &stPost;
      stReq.pcTool = "dao_report_gap";
      stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-rg\",\"step\":\"d0\","
                         "\"note\":\"v5缺flow硬拦回归\",\"evidence\":\"实证D0\",\"boundary\":\"体层\"}";
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_ARGS == dao_call(&stReq, &stOut, &stErr),
            "DAO-083 v5 pcFlow==NULL rejects dao_report_gap fail-closed");
      CHECK(DM_FALSE == dao_plat_path_exists(stOrphanDir.pcData),
            "DAO-083 v5 pcFlow==NULL does not create orphan <root>/data/records/");

      /* Report gaps in ti/data/records so default ctx can resolve them explicitly or via discovery */
      stReq.pstCtx = pstTiCtx;
      stReq.pstActor = &stPost;
      stReq.pcTool = "dao_report_gap";
      stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-rg\",\"step\":\"d1\","
                         "\"note\":\"默认流显式flow回归\",\"evidence\":\"实证D1\",\"boundary\":\"体层\"}";
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-068 report gapDefA ok");
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
      {
        pcVal = dao_st_jstr(pstJ, "gap");
        (void)snprintf(acGapDefA, sizeof(acGapDefA), "%s", (NULL != pcVal) ? pcVal : "");
        dao_json_free(pstJ);
        pstJ = NULL;
      }

      stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-rg\",\"step\":\"d2\","
                         "\"note\":\"默认流跨流自动发现回归\",\"evidence\":\"实证D2\",\"boundary\":\"体层\"}";
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-068 report gapDefB ok");
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
      {
        pcVal = dao_st_jstr(pstJ, "gap");
        (void)snprintf(acGapDefB, sizeof(acGapDefB), "%s", (NULL != pcVal) ? pcVal : "");
        dao_json_free(pstJ);
        pstJ = NULL;
      }

      stReq.pcArgsJson = "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-rg\",\"step\":\"d3\","
                         "\"note\":\"空白u4b_note校验\",\"source_chat\":\"chat-ws\","
                         "\"evidence\":\"实证D3\",\"boundary\":\"体层\"}";
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-068 report gapDefU4b ok");
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
      {
        pcVal = dao_st_jstr(pstJ, "gap");
        (void)snprintf(acGapDefU4b, sizeof(acGapDefU4b), "%s", (NULL != pcVal) ? pcVal : "");
        dao_json_free(pstJ);
        pstJ = NULL;
      }

      stReq.pstCtx = pstDefCtx;
      stReq.pstActor = &stDir;
      stReq.pcTool = "dao_resolve_gap";

      /* 12a. Explicit flow="ti" from default ctx MUST succeed */
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"gap\":\"%s\",\"flow\":\"ti\",\"resolution\":\"已落地\","
                           "\"reason\":\"默认上下文显式flow成功\"}",
                           acGapDefA);
      stReq.pcArgsJson = stArgs.pcData;
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
            "DAO-068 P0-2 default ctx resolve-gap with explicit flow=ti succeeds (not NOT_FOUND)");
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
      {
        CHECK(0 == strcmp(dao_st_jstr(pstJ, "flow"), "ti"),
              "DAO-068 explicit flow=ti reports flow=ti");
        dao_json_free(pstJ);
        pstJ = NULL;
      }

      /* 12b. Cross-flow resolve-gap (pcFlow==NULL without flow arg) discovers ti and reports flow="ti" */
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"gap\":\"%s\",\"resolution\":\"已落地\","
                           "\"reason\":\"默认上下文跨流发现成功\"}",
                           acGapDefB);
      stReq.pcArgsJson = stArgs.pcData;
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr),
            "DAO-068 pcFlow==NULL resolve-gap without flow discovers ti gap");
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
      {
        CHECK(0 == strcmp(dao_st_jstr(pstJ, "flow"), "ti"),
              "DAO-068 pcFlow==NULL cross-flow resolve-gap reports flow=ti");
        dao_json_free(pstJ);
        pstJ = NULL;
      }

      /* 12c. Whitespace-only reason (ASCII & full-width) blocked */
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"gap\":\"%s\",\"resolution\":\"不采纳\",\"reason\":\"   \"}",
                           acGapDefU4b);
      stReq.pcArgsJson = stArgs.pcData;
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
            "DAO-068 resolve-gap rejects ASCII whitespace reason");

      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"gap\":\"%s\",\"resolution\":\"不采纳\","
                           "\"reason\":\"\xe3\x80\x80\xe3\x80\x80\"}",
                           acGapDefU4b);
      stReq.pcArgsJson = stArgs.pcData;
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
            "DAO-068 resolve-gap rejects full-width whitespace reason");

      /* 12d. Whitespace-only u4b_note blocked */
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"reason\":\"正常说明\","
                           "\"u4b\":\"PASS\",\"u4b_note\":\"  \xe3\x80\x80  \"}",
                           acGapDefU4b);
      stReq.pcArgsJson = stArgs.pcData;
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_GATE == dao_call(&stReq, &stOut, &stErr),
            "DAO-068 resolve-gap rejects whitespace-only u4b_note");

      /* 12e. --as-user whitespace-only quote rejected without leaking orphan root records */
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"gap\":\"%s\",\"resolution\":\"不采纳\",\"reason\":\"正常说明\","
                           "\"as_user\":true,\"quote\":\"   \"}",
                           acGapDefU4b);
      stReq.pcArgsJson = stArgs.pcData;
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_PERMISSION == dao_call(&stReq, &stOut, &stErr),
            "DAO-068 as_user rejects whitespace-only quote");
      CHECK(DM_FALSE == dao_plat_path_exists(stOrphanDir.pcData),
            "DAO-083 resolve-gap refusals under pcFlow==NULL leak zero orphan root records");
      dao_sb_free(&stOrphanDir);

      /* 12f. Close acGapDefU4b cleanly */
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"gap\":\"%s\",\"resolution\":\"不采纳\",\"reason\":\"测完销账\"}",
                           acGapDefU4b);
      stReq.pcArgsJson = stArgs.pcData;
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-068 close acGapDefU4b ok");

      /* 12g. Verify dao_tools summaries & dao_draft schema expose target_flow/domain/visibility */
      stReq.pcTool = "dao_tools";
      stReq.pcArgsJson = "{}";
      dao_sb_clear(&stOut);
      CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "DAO-068 dao_tools ok");
      CHECK((NULL != stOut.pcData) && (NULL != strstr(stOut.pcData, "target_flow")) &&
                (NULL != strstr(stOut.pcData, "visibility=private")),
            "DAO-068 dao_tools exposes target_flow and dao_draft private-only summary");
      {
        const dao_tool_spec_st *pstDraftSp = dao_tools_find("dao_draft");
        bool_t bHasDom = DM_FALSE;
        bool_t bHasVis = DM_FALSE;
        size_t uPi = 0u;
        if (NULL != pstDraftSp)
        {
          for (uPi = 0u; uPi < pstDraftSp->uParamLen; uPi++)
          {
            if (0 == strcmp(pstDraftSp->pstParams[uPi].pcName, "domain"))
            {
              bHasDom = DM_TRUE;
            }
            if (0 == strcmp(pstDraftSp->pstParams[uPi].pcName, "visibility"))
            {
              bHasVis = DM_TRUE;
            }
          }
        }
        CHECK((DM_TRUE == bHasDom) && (DM_TRUE == bHasVis),
              "DAO-068 dao_draft tool spec exposes domain and visibility params");
      }

      dao_ctx_free(pstDefCtx);
    }
  }

  dao_actor_free(&stUser);
  dao_actor_free(&stDir);
  dao_actor_free(&stQc);
  dao_actor_free(&stPost);
  dao_ctx_free(pstAlphaCtx);
  dao_ctx_free(pstTiCtx);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stDirPath);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stRoot);
  dao_sb_free(&stBin);
  return;
}

static bool_t dao__wevo_contains_ci(dm_in const char *pcHay, dm_in const char *pcNeedle)
{
  size_t uHayLen = 0u;
  size_t uNeedLen = 0u;
  size_t uPos = 0u;

  if ((NULL == pcHay) || (NULL == pcNeedle) || ('\0' == pcNeedle[0]))
  {
    return DM_FALSE;
  }
  uHayLen = strlen(pcHay);
  uNeedLen = strlen(pcNeedle);
  if (uHayLen < uNeedLen)
  {
    return DM_FALSE;
  }
  for (uPos = 0u; (uPos + uNeedLen) <= uHayLen; uPos++)
  {
    if (0 == dao_strncasecmp(pcHay + uPos, pcNeedle, uNeedLen))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__tc_dao110_111_redline_anchors(void)
{
  dao_sb_st stRoot;
  dao_sb_st stTrFile;
  dao_sb_st stStateBig;
  dao_sb_st stEvFile;
  dao_sb_st stArgs;
  dao_sb_st stCapTop2;
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  char acTid[64];

  dao_sb_init(&stRoot);
  dao_sb_init(&stTrFile);
  dao_sb_init(&stStateBig);
  dao_sb_init(&stEvFile);
  dao_sb_init(&stArgs);
  dao_sb_init(&stCapTop2);
  dao_err_clear(&stErr);
  dao__unset_probe_env();

  dao__wevo_mk_tmp("dao110_111", &stRoot);
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml",
                       "[storage]\ngit_commit = false\n[cards]\nwarn_bytes = 10240\n");
  dao__wevo_write_file(stRoot.pcData, "yong/demo/config.toml",
                       "[cards]\nwarn_bytes = 10240\n[context_health]\n"
                       "state_capsule_max_bytes = 2048\n");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/dao/public/dao-r110.md",
      "id: dao-r110\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: Redline Dao\nparent: []\nuse_when: test\nnot_when: never\n"
      "problem_types: [test]\npreconditions: [p1, p2]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1");
  dao__wevo_write_card(
      stRoot.pcData, "yong/demo/fa/public/fa-r110.md",
      "id: fa-r110\nlayer: \xe6\xb3\x95\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: Redline Fa\nparent: [dao-r110]\nuse_when: test\nnot_when: never\n"
      "problem_types: [test]\npreconditions: [p1, p2]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1");
  dao__wevo_write_file(stRoot.pcData, "ev.txt", "real evidence\n");

  /* >2KB STATE.md to prove redlines=TOP1/TOP2 stays BEFORE --- STATE.md --- and never truncates */
  {
    dao_sb_st stBigBody;
    size_t uI = 0u;
    dao_sb_init(&stBigBody);
    for (uI = 0u; uI < 90u; uI++)
    {
      (void)dao_sb_append(&stBigBody,
                          "STATE fact line: keep strict C11 zero-warning builds and tests.\n");
    }
    dao__wevo_write_file(stRoot.pcData, "STATE_BIG.md", stBigBody.pcData);
    dao_sb_free(&stBigBody);
  }
  dao__wevo_write_file(stRoot.pcData, "tr110.jsonl",
                       "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"test-model\","
                       "\"input_tokens\":30000}\n");
  (void)dao_sb_appendf(&stTrFile, "%s/tr110.jsonl", stRoot.pcData);
  (void)dao_sb_appendf(&stStateBig, "%s/STATE_BIG.md", stRoot.pcData);
  (void)dao_sb_appendf(&stEvFile, "%s/ev.txt", stRoot.pcData);
  (void)dm_os_setenv("DAO_TRANSCRIPT_PATH", stTrFile.pcData);
  (void)dm_os_setenv("DAO_STATE_FILE", stStateBig.pcData);

  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr),
        "TC-110-111 open ctx ok");
  if (NULL != pstCtx)
  {
    acTid[0] = '\0';
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.r110", "dao_start_task",
                                       "{\"episode\":\"ep-110\",\"subtask\":\"s1\","
                                       "\"goal\":\"verify redline anchors\","
                                       "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                       &pstRes, &stErr),
          "TC-110-111 start_task ok");
    if (NULL != pstRes)
    {
      (void)snprintf(acTid, sizeof(acTid), "%s", dao_st_jstr(pstRes, "task"));
      dao_json_free(pstRes);
      pstRes = NULL;
    }

    /* Trigger compaction -> TC-120-A1: post_compact_capsule redlines=TOP1/TOP2 before STATE.md */
    dao__wevo_write_file(stRoot.pcData, "tr110.jsonl",
                         "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"test-model\","
                         "\"input_tokens\":50000,\"cache_read_tokens\":10000}\n"
                         "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTid);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.r110", "dao_status", stArgs.pcData,
                                       &pstRes, &stErr),
          "TC-110-111 status after compaction ok");
    if (NULL != pstRes)
    {
      const char *pcCap = dao_st_jstr(pstRes, "post_compact_capsule");
      const char *pcRed = (NULL != pcCap) ? strstr(pcCap, "redlines=TOP1:") : NULL;
      const char *pcTop2 = (NULL != pcCap) ? strstr(pcCap, "TOP2:") : NULL;
      const char *pcStateHdr = (NULL != pcCap) ? strstr(pcCap, "--- STATE.md ---") : NULL;
      CHECK((NULL != pcCap) && (strlen(pcCap) <= 2048u) &&
                (DM_TRUE == dao_utf8_valid(pcCap, strlen(pcCap))),
            "TC-110-111 post_compact_capsule <=2048B and valid UTF-8");
      CHECK((NULL != pcRed) && (NULL != pcTop2) && (NULL != pcStateHdr) && (pcRed < pcStateHdr) &&
                (pcTop2 < pcStateHdr),
            "TC-110-111 capsule embeds redlines=TOP1 + TOP2 strictly before --- STATE.md ---");
      CHECK((NULL != pcTop2) &&
                (NULL != strstr(pcTop2, "\xe5\x8f\x8c\xe5\x90\x91\xe9\x98\xb2\xe8\xa3\xb8\xe5\x9b\x9e")) &&
                (NULL != strstr(pcTop2, "\xe6\xb4\xbe\xe6\xb4\xbb/\xe6\x89\x93\xe5\x9b\x9e/\xe5\x82\xac\xe5\x8a\x9e")) &&
                (NULL != strstr(pcTop2, "[no-wake]")) && (NULL != strstr(pcTop2, "IDLE")),
            "TC-120-A1 capsule TOP2 includes bidirectional no-bare-reply + [no-wake] + IDLE");
      CHECK((NULL != pcCap) && (DM_FALSE == dao__wevo_contains_ci(pcCap, "botflow_")),
            "TC-120-A1 capsule is M2 neutral (0 botflow_)");
      /* Deep copy TOP2 before dao_json_free(pstRes) to prevent UAF in TC-120-A3/A5 */
      if (NULL != pcTop2)
      {
        const char *pcNl = strchr(pcTop2, '\n');
        size_t uTop2Len = (NULL != pcNl) ? (size_t)(pcNl - pcTop2) : strlen(pcTop2);
        dao_sb_clear(&stCapTop2);
        (void)dao_sb_append_n(&stCapTop2, pcTop2, uTop2Len);
      }
      dao_json_free(pstRes);
      pstRes = NULL;
    }

    /* TC-120-A2 & A3: dao_finish redline_footer + exact byte match with stCapTop2 */
    dao__wevo_select_chain(pstCtx, "core.r110", acTid, "dao-r110", "fa-r110");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}", acTid,
                         stEvFile.pcData);
    CHECK(DAO_ERR_OK == dao__wevo_call(pstCtx, "post", "core.r110", "dao_finish", stArgs.pcData,
                                       &pstRes, &stErr),
          "TC-110-111 dao_finish ok");
    if (NULL != pstRes)
    {
      const char *pcFooter = dao_st_jstr(pstRes, "redline_footer");
      const char *pcFooterTop2 = (NULL != pcFooter) ? strstr(pcFooter, "TOP2:") : NULL;
      CHECK((NULL != pcFooter) && (NULL != strstr(pcFooter, "TOP1:")) &&
                (NULL != pcFooterTop2) &&
                (DM_TRUE == dao_utf8_valid(pcFooter, strlen(pcFooter))),
            "TC-110-111 dao_finish exposes valid UTF-8 redline_footer with TOP1 & TOP2");
      CHECK((NULL != pcFooterTop2) &&
                (NULL != strstr(pcFooterTop2, "\xe5\x8f\x8c\xe5\x90\x91\xe9\x98\xb2\xe8\xa3\xb8\xe5\x9b\x9e")) &&
                (NULL != strstr(pcFooterTop2, "\xe6\xb4\xbe\xe6\xb4\xbb/\xe6\x89\x93\xe5\x9b\x9e/\xe5\x82\xac\xe5\x8a\x9e")) &&
                (NULL != strstr(pcFooterTop2, "[no-wake]")) &&
                (NULL != strstr(pcFooterTop2, "IDLE")),
            "TC-120-A2 finish redline_footer includes bidirectional no-bare-reply + [no-wake] + IDLE");
      CHECK((NULL != pcFooter) && (DM_FALSE == dao__wevo_contains_ci(pcFooter, "botflow_")),
            "TC-120-A2 finish redline_footer is M2 neutral (0 botflow_)");
      CHECK((NULL != pcFooterTop2) && (stCapTop2.uLen > 0u) &&
                (strlen(pcFooterTop2) == stCapTop2.uLen) &&
                (0 == memcmp(pcFooterTop2, stCapTop2.pcData, stCapTop2.uLen)),
            "TC-120-A3 finish TOP2 matches capsule TOP2 byte-for-byte");
      dao_json_free(pstRes);
      pstRes = NULL;
    }
    dao_ctx_free(pstCtx);
  }

  /* TC-120-A4: dao_inject_agents() built-in mirror anchors + <=18432B + 0 botflow_ */
  {
    dao_sb_st stInjDir;
    dao_sb_st stInjPath;
    dao_inject_res_st stInjRes;
    char *pcInj = NULL;
    size_t uInjLen = 0u;
    dao_sb_init(&stInjDir);
    dao_sb_init(&stInjPath);
    dao__wevo_mk_tmp("dao120_a4_inj", &stInjDir);
    (void)dao_sb_appendf(&stInjPath, "%s/AGENTS.md", stInjDir.pcData);
    CHECK(DAO_ERR_OK == dao_inject_agents(stInjPath.pcData, DM_FALSE, &stInjRes, &stErr),
          "TC-120-A4 dao_inject_agents creates temp AGENTS.md");
    CHECK(DM_OK == dm_fs_read_file(stInjPath.pcData, 0u, &pcInj, &uInjLen),
          "TC-120-A4 read injected AGENTS.md ok");
    if (NULL != pcInj)
    {
      CHECK(uInjLen <= 18432u, "TC-120-A4 injected AGENTS.md <= 18432 bytes");
      CHECK((NULL != strstr(pcInj, "\xe5\x8f\x8c\xe5\x90\x91\xe6\x98\xbe\xe5\xbc\x8f\xe5\x94\xa4\xe9\x86\x92")) &&
                (NULL != strstr(pcInj, "[no-wake]")) &&
                (NULL != strstr(pcInj, "shu-ti-handoff")) &&
                (NULL != strstr(pcInj, "shu-ti-agent-doc-craft")) &&
                (NULL != strstr(pcInj, "shu-ti-blind-review")),
            "TC-120-A4 injected AGENTS.md includes DAO-120 bidirectional & pointer anchors");
      CHECK(DM_FALSE == dao__wevo_contains_ci(pcInj, "botflow_"),
            "TC-120-A4 injected AGENTS.md has 0 botflow_");
      dm_free(pcInj);
    }
    (void)dm_fs_rm_rf(stInjDir.pcData);
    dao_sb_free(&stInjPath);
    dao_sb_free(&stInjDir);
  }

  /* TC-120-A5a/A5b/A5c: 3-band deterministic budget (1810B +/- STATE, cap=280/256/253) */
  {
    dao_config_st stCapCfg;
    dao_call_ctx_st stCallC;
    dao_task_st stLongTask;
    dao_task_st stShortTask;
    dao_sb_st stLongGoal;
    dao_sb_st stCap;
    dao_sb_st stMissingState;
    dao_json_st *pstArgNoState = dao_json_new_obj();
    dao_json_st *pstArgBigState = dao_json_new_obj();
    bool_t bTrunc = DM_FALSE;
    size_t uI = 0u;

    memset(&stCapCfg, 0, sizeof(stCapCfg));
    memset(&stCallC, 0, sizeof(stCallC));
    memset(&stLongTask, 0, sizeof(stLongTask));
    memset(&stShortTask, 0, sizeof(stShortTask));
    dao_sb_init(&stLongGoal);
    dao_sb_init(&stMissingState);
    (void)dao_sb_appendf(&stMissingState, "%s/NO_SUCH_STATE.md", stRoot.pcData);
    (void)dao_json_obj_set(pstArgNoState, "state_file", dao_json_new_str(stMissingState.pcData));
    (void)dao_json_obj_set(pstArgBigState, "state_file", dao_json_new_str(stStateBig.pcData));

    /* Build ~1810 B metadata prefix with multibyte Chinese chars spanning 1755 B UTF-8 boundary */
    for (uI = 0u; uI < 58u; uI++)
    {
      (void)dao_sb_append(&stLongGoal, "\xe4\xb8\xad\xe6\x96\x87\xe7\x9b\xae\xe6\xa0\x87\xe8\xbe\xb9\xe7\x95\x8c\xe6\xb5\x8b\xe8\xaf\x95_abc123 ");
    }
    stCapCfg.stCtxHealth.uStateCapsuleMaxBytes = 2048u;
    stCallC.pcRoot = stRoot.pcData;
    stCallC.pstCfg = &stCapCfg;
    stLongTask.pcId = "T-LONG-1810";
    stLongTask.pcPost = "core.r120";
    stLongTask.pcGoal = stLongGoal.pcData;

    /* TC-120-A5a: ~1810B prefix WITHOUT STATE.md */
    dao_probe_build_state_capsule(&stCallC, &stLongTask, pstArgNoState, &stCap, &bTrunc);
    {
      const char *pcTop2 = (NULL != stCap.pcData) ? strstr(stCap.pcData, "TOP2:") : NULL;
      const char *pcNl = (NULL != pcTop2) ? strchr(pcTop2, '\n') : NULL;
      size_t uT2Len = (NULL != pcNl) ? (size_t)(pcNl - pcTop2) : ((NULL != pcTop2) ? strlen(pcTop2) : 0u);
      CHECK((stCap.uLen <= 2048u) && (DM_TRUE == dao_utf8_valid(stCap.pcData, stCap.uLen)),
            "TC-120-A5a ~1810B no-STATE capsule <=2048B & valid UTF-8");
      CHECK((DM_TRUE == bTrunc) && (NULL != strstr(stCap.pcData, "[TRUNCATED:")),
            "TC-120-A5a ~1810B no-STATE sets bTruncated & emits [TRUNCATED:");
      CHECK((NULL != pcTop2) && (stCapTop2.uLen > 0u) && (uT2Len == stCapTop2.uLen) &&
                (0 == memcmp(pcTop2, stCapTop2.pcData, stCapTop2.uLen)),
            "TC-120-A5a ~1810B no-STATE preserves full TOP2 byte-for-byte");
      CHECK(DM_FALSE == dao__wevo_contains_ci(stCap.pcData, "botflow_"),
            "TC-120-A5a ~1810B no-STATE has 0 botflow_");
    }
    dao_sb_free(&stCap);

    /* TC-120-A5b: ~1810B prefix WITH >2KB STATE_BIG.md */
    dao_probe_build_state_capsule(&stCallC, &stLongTask, pstArgBigState, &stCap, &bTrunc);
    {
      const char *pcTop2 = (NULL != stCap.pcData) ? strstr(stCap.pcData, "TOP2:") : NULL;
      const char *pcNl = (NULL != pcTop2) ? strchr(pcTop2, '\n') : NULL;
      size_t uT2Len = (NULL != pcNl) ? (size_t)(pcNl - pcTop2) : ((NULL != pcTop2) ? strlen(pcTop2) : 0u);
      CHECK((stCap.uLen <= 2048u) && (DM_TRUE == dao_utf8_valid(stCap.pcData, stCap.uLen)),
            "TC-120-A5b ~1810B with-STATE capsule <=2048B & valid UTF-8");
      CHECK((DM_TRUE == bTrunc) && (NULL != strstr(stCap.pcData, "[TRUNCATED:")),
            "TC-120-A5b ~1810B with-STATE sets bTruncated & emits [TRUNCATED:");
      CHECK((NULL != pcTop2) && (stCapTop2.uLen > 0u) && (uT2Len == stCapTop2.uLen) &&
                (0 == memcmp(pcTop2, stCapTop2.pcData, stCapTop2.uLen)),
            "TC-120-A5b ~1810B with-STATE preserves full TOP2 byte-for-byte");
      CHECK(DM_FALSE == dao__wevo_contains_ci(stCap.pcData, "botflow_"),
            "TC-120-A5b ~1810B with-STATE has 0 botflow_");
    }
    dao_sb_free(&stCap);

    /* TC-120-A5c: Narrow custom caps (cap=280, cap=256 in Band 2; cap=253 in Band 3) */
    stShortTask.pcId = "T-NARROW";
    stShortTask.pcPost = "core.r120";
    stShortTask.pcGoal = "short goal for ~80B meta boundary test";

    /* cap=280, meta~80, state=0 -> full 254B redlines beat 38B marker, bTrunc=TRUE, no [TRUNCATED: */
    stCapCfg.stCtxHealth.uStateCapsuleMaxBytes = 280u;
    dao_probe_build_state_capsule(&stCallC, &stShortTask, pstArgNoState, &stCap, &bTrunc);
    {
      const char *pcTop2 = (NULL != stCap.pcData) ? strstr(stCap.pcData, "TOP2:") : NULL;
      const char *pcNl = (NULL != pcTop2) ? strchr(pcTop2, '\n') : NULL;
      size_t uT2Len = (NULL != pcNl) ? (size_t)(pcNl - pcTop2) : ((NULL != pcTop2) ? strlen(pcTop2) : 0u);
      CHECK((stCap.uLen <= 280u) && (DM_TRUE == dao_utf8_valid(stCap.pcData, stCap.uLen)),
            "TC-120-A5c(280) capsule <=280B & valid UTF-8");
      CHECK((DM_TRUE == bTrunc) && (NULL == strstr(stCap.pcData, "[TRUNCATED:")),
            "TC-120-A5c(280) Band 2 sets bTruncated=TRUE and omits optional 38B marker");
      CHECK((NULL != strstr(stCap.pcData, "redlines=TOP1:")) && (NULL != pcTop2) &&
                (stCapTop2.uLen > 0u) && (uT2Len == stCapTop2.uLen) &&
                (0 == memcmp(pcTop2, stCapTop2.pcData, stCapTop2.uLen)),
            "TC-120-A5c(280) Band 2 preserves complete 254B redlines + TOP2 byte-for-byte");
    }
    dao_sb_free(&stCap);

    /* cap=256, meta~80, state=0 -> Band 2 preserves complete 254B redlines */
    stCapCfg.stCtxHealth.uStateCapsuleMaxBytes = 256u;
    dao_probe_build_state_capsule(&stCallC, &stShortTask, pstArgNoState, &stCap, &bTrunc);
    {
      const char *pcTop2 = (NULL != stCap.pcData) ? strstr(stCap.pcData, "TOP2:") : NULL;
      const char *pcNl = (NULL != pcTop2) ? strchr(pcTop2, '\n') : NULL;
      size_t uT2Len = (NULL != pcNl) ? (size_t)(pcNl - pcTop2) : ((NULL != pcTop2) ? strlen(pcTop2) : 0u);
      CHECK((stCap.uLen <= 256u) && (DM_TRUE == dao_utf8_valid(stCap.pcData, stCap.uLen)),
            "TC-120-A5c(256) capsule <=256B & valid UTF-8");
      CHECK((DM_TRUE == bTrunc) && (NULL == strstr(stCap.pcData, "[TRUNCATED:")),
            "TC-120-A5c(256) Band 2 sets bTruncated=TRUE and omits optional 38B marker");
      CHECK((NULL != strstr(stCap.pcData, "redlines=TOP1:")) && (NULL != pcTop2) &&
                (stCapTop2.uLen > 0u) && (uT2Len == stCapTop2.uLen) &&
                (0 == memcmp(pcTop2, stCapTop2.pcData, stCapTop2.uLen)),
            "TC-120-A5c(256) Band 2 preserves complete 254B redlines + TOP2 byte-for-byte");
    }
    dao_sb_free(&stCap);

    /* cap=253 (<254B Band 3) -> deterministic valid UTF-8 redline prefix, bTrunc=TRUE, 0 OOB */
    stCapCfg.stCtxHealth.uStateCapsuleMaxBytes = 253u;
    dao_probe_build_state_capsule(&stCallC, &stShortTask, pstArgNoState, &stCap, &bTrunc);
    CHECK((stCap.uLen <= 253u) && (stCap.uLen > 0u) &&
              (DM_TRUE == dao_utf8_valid(stCap.pcData, stCap.uLen)),
          "TC-120-A5c(253) Band 3 capsule <=253B & valid UTF-8");
    CHECK((DM_TRUE == bTrunc) && (NULL == strstr(stCap.pcData, "[TRUNCATED:")) &&
              (NULL != strstr(stCap.pcData, "redlines=TOP1:")),
          "TC-120-A5c(253) Band 3 sets bTruncated=TRUE, omits marker, emits redline prefix");
    dao_sb_free(&stCap);

    stCapCfg.stCtxHealth.uStateCapsuleMaxBytes = 2048u;
    dao_json_free(pstArgBigState);
    dao_json_free(pstArgNoState);
    dao_sb_free(&stMissingState);
    dao_sb_free(&stLongGoal);
  }

  dao__unset_probe_env();
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stCapTop2);
  dao_sb_free(&stArgs);
  dao_sb_free(&stEvFile);
  dao_sb_free(&stStateBig);
  dao_sb_free(&stTrFile);
  dao_sb_free(&stRoot);
  return;
}

static void dao__tc_dao114_user_quotes_and_dao115_scan(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_sb_st stLongQ;
  dao_ctx_st *pstTiCtx = NULL;
  dao_ctx_st *pstAlphaCtx = NULL;
  dao_json_st *pstRes = NULL;
  dao_error_st stErr;
  char acGapA[64];
  char acGapWarn[64];
  char acGapNa[64];
  char acGapAlpha[64];
  char acSecretBuf[128];

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  dao_sb_init(&stLongQ);
  dao_err_clear(&stErr);
  acGapA[0] = '\0';
  acGapWarn[0] = '\0';
  acGapNa[0] = '\0';
  acGapAlpha[0] = '\0';

  dao__wevo_mk_tmp("dao114_115", &stRoot);
  dao__wevo_write_file(stRoot.pcData, "ti/config.toml",
                       "[storage]\ngit_commit = false\n[cards]\nwarn_bytes = 10240\n");
  dao__wevo_write_file(stRoot.pcData, "yong/alpha/config.toml",
                       "[storage]\ngit_commit = false\n[cards]\nwarn_bytes = 10240\n");

  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTiCtx, &stErr),
        "TC-114 open ti ctx ok");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "alpha", &pstAlphaCtx, &stErr),
        "TC-114 open alpha ctx ok");

  if ((NULL != pstTiCtx) && (NULL != pstAlphaCtx))
  {
    /* TC-114a: report-gap with user_quotes + source_chat persists and appears in queue --all-flows */
    CHECK(DAO_ERR_OK == dao__wevo_call(
                            pstTiCtx, "post", "core.q114", "dao_report_gap",
                            "{\"layer\":\"\xe5\x8a\xbf\",\"goal\":\"preserve boss quote\","
                            "\"source_chat\":\"conv_28:1900\","
                            "\"user_quotes\":\"\xe8\x80\x81\xe6\x9d\xbf\xe5\x8e\x9f\xe8\xaf\x9d:"
                            " no fake stubs in test\"}",
                            &pstRes, &stErr),
          "TC-114a report-gap with user_quotes ok");
    if (NULL != pstRes)
    {
      (void)snprintf(acGapA, sizeof(acGapA), "%s", dao_st_jstr(pstRes, "gap"));
      CHECK((NULL != dao_st_jstr(pstRes, "user_quotes")) &&
                (NULL != strstr(dao_st_jstr(pstRes, "user_quotes"), "no fake stubs in test")),
            "TC-114a report-gap echoes user_quotes");
      CHECK(NULL == dao_json_obj_get(pstRes, "warning"),
            "TC-114a report-gap with user_quotes emits 0 warning");
      dao_json_free(pstRes);
      pstRes = NULL;
    }

    /* TC-114b: 1500 UTF-8 multi-byte chars passes; 1501 UTF-8 chars rejected with DAO_ERR_ARGS */
    {
      size_t uI = 0u;
      dao_sb_clear(&stLongQ);
      for (uI = 0u; uI < 1500u; uI++)
      {
        (void)dao_sb_append(&stLongQ, "\xe6\xb5\x8b"); /* 1 UTF-8 char (3 bytes) */
      }
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"layer\":\"\xe5\x8a\xbf\",\"goal\":\"boundary 1500 chars\","
                           "\"user_quotes\":\"%s\"}",
                           stLongQ.pcData);
      CHECK(DAO_ERR_OK == dao__wevo_call(pstTiCtx, "post", "core.q114", "dao_report_gap",
                                         stArgs.pcData, &pstRes, &stErr),
            "TC-114b exactly 1500 UTF-8 chars accepted");
      if (NULL != pstRes)
      {
        /* Resolve this helper gap so TC-115 scan also verifies resolved exclusion */
        const char *pcResId = dao_st_jstr(pstRes, "gap");
        dao_json_st *pstClose = NULL;
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs,
                             "{\"gap\":\"%s\",\"resolution\":\"\xe5\xb7\xb2\xe8\x90\xbd\xe5\x9c\xb0\","
                             "\"reason\":\"close boundary test gap\"}",
                             pcResId);
        CHECK(DAO_ERR_OK == dao__wevo_call(pstTiCtx, "director", "dir.q114", "dao_resolve_gap",
                                           stArgs.pcData, &pstClose, &stErr),
              "TC-114b resolve boundary gap ok");
        dao_json_free(pstClose);
        dao_json_free(pstRes);
        pstRes = NULL;
      }

      (void)dao_sb_append(&stLongQ, "\xe6\xb5\x8b"); /* 1501 UTF-8 chars */
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"layer\":\"\xe5\x8a\xbf\",\"goal\":\"exceed 1501 chars\","
                           "\"user_quotes\":\"%s\"}",
                           stLongQ.pcData);
      CHECK(DAO_ERR_ARGS == dao__wevo_call(pstTiCtx, "post", "core.q114", "dao_report_gap",
                                           stArgs.pcData, &pstRes, &stErr),
            "TC-114b 1501 UTF-8 chars rejected with DAO_ERR_ARGS");
      dao_json_free(pstRes);
      pstRes = NULL;
    }

    /* TC-114b: secret rejection (split literals via snprintf to keep oss-check clean) */
    {
      static const char *const s_apcParts[][3] = {
          {"sk", "-", "1234567890abcdef"},
          {"ghp", "_", "1234567890abcdef"},
          {"AK", "IA", "1234567890ABCDEF"},
          {"-----", "BEGIN ", "PRIVATE KEY-----"},
          {"Bear", "er ", "abcdefghijklmnop1234"},
          {"pass", "word=", "mysecret123"},
          {"tok", "en: ", "supersecret99"},
          {"api_", "key=", "\"quoted_secret_val\""}};
      size_t uS = 0u;
      for (uS = 0u; uS < (sizeof(s_apcParts) / sizeof(s_apcParts[0])); uS++)
      {
        dao_sb_st stEsc;
        dao_sb_init(&stEsc);
        (void)snprintf(acSecretBuf, sizeof(acSecretBuf), "quote %s%s%s end", s_apcParts[uS][0],
                       s_apcParts[uS][1], s_apcParts[uS][2]);
        dao_sb_clear(&stArgs);
        {
          dao_json_st *pstObj = dao_json_new_obj();
          dao_jset_str(pstObj, "layer", "\xe5\x8a\xbf");
          dao_jset_str(pstObj, "goal", "reject unredacted secret");
          dao_jset_str(pstObj, "user_quotes", acSecretBuf);
          (void)dao_json_serialize(pstObj, DM_FALSE, &stEsc);
          dao_json_free(pstObj);
        }
        CHECK(DAO_ERR_ARGS == dao__wevo_call(pstTiCtx, "post", "core.q114", "dao_report_gap",
                                             stEsc.pcData, &pstRes, &stErr),
              "TC-114b unredacted secret in user_quotes rejected with DAO_ERR_ARGS");
        dao_json_free(pstRes);
        pstRes = NULL;
        dao_sb_free(&stEsc);
      }
    }

    /* TC-114b: redacted values and technical fields (max_token/token_file/context_token) MUST pass */
    {
      (void)snprintf(acSecretBuf, sizeof(acSecretBuf),
                     "%s%s[REDACTED] %s%s<REDACTED> %s%s[REDACTED] "
                     "max_token=400000 token_file=/tmp/dao_tok context_token:12345678",
                     "pass", "word=", "Bear", "er ", "sk", "-");
      {
        dao_json_st *pstObj = dao_json_new_obj();
        dao_sb_st stEsc;
        dao_sb_init(&stEsc);
        dao_jset_str(pstObj, "layer", "\xe5\x8a\xbf");
        dao_jset_str(pstObj, "goal", "redacted and tech params pass");
        dao_jset_str(pstObj, "user_quotes", acSecretBuf);
        (void)dao_json_serialize(pstObj, DM_FALSE, &stEsc);
        dao_json_free(pstObj);
        CHECK(DAO_ERR_OK == dao__wevo_call(pstAlphaCtx, "post", "core.q114", "dao_report_gap",
                                           stEsc.pcData, &pstRes, &stErr),
              "TC-114b [REDACTED] & max_token/token_file/context_token pass with 0 false positive");
        if (NULL != pstRes)
        {
          (void)snprintf(acGapAlpha, sizeof(acGapAlpha), "%s", dao_st_jstr(pstRes, "gap"));
          dao_json_free(pstRes);
          pstRes = NULL;
        }
        dao_sb_free(&stEsc);
      }
    }

    /* TC-114c: source_chat without user_quotes emits warning + missing_user_quotes=true in queue */
    CHECK(DAO_ERR_OK == dao__wevo_call(
                            pstTiCtx, "post", "core.q114", "dao_report_gap",
                            "{\"layer\":\"\xe5\x8a\xbf\",\"goal\":\"source_chat missing quotes\","
                            "\"source_chat\":\"conv_28:1950\"}",
                            &pstRes, &stErr),
          "TC-114c report-gap with source_chat but no user_quotes still succeeds");
    if (NULL != pstRes)
    {
      const char *pcWarn = dao_st_jstr(pstRes, "warning");
      (void)snprintf(acGapWarn, sizeof(acGapWarn), "%s", dao_st_jstr(pstRes, "gap"));
      CHECK((NULL != pcWarn) && (NULL != strstr(pcWarn, "user_quotes")),
            "TC-114c source_chat without user_quotes returns soft warning");
      dao_json_free(pstRes);
      pstRes = NULL;
    }

    /* TC-114c: pure technical discovery with N/A emits 0 warning and no missing_user_quotes */
    CHECK(DAO_ERR_OK == dao__wevo_call(
                            pstTiCtx, "post", "core.q114", "dao_report_gap",
                            "{\"layer\":\"\xe5\x8a\xbf\",\"goal\":\"pure tech discovery\","
                            "\"source_chat\":\"ci_log:1\","
                            "\"user_quotes\":\"N/A (pure technical discovery)\"}",
                            &pstRes, &stErr),
          "TC-114c N/A user_quotes succeeds");
    if (NULL != pstRes)
    {
      (void)snprintf(acGapNa, sizeof(acGapNa), "%s", dao_st_jstr(pstRes, "gap"));
      CHECK(NULL == dao_json_obj_get(pstRes, "warning"), "TC-114c N/A user_quotes emits 0 warning");
      dao_json_free(pstRes);
      pstRes = NULL;
    }

    /* Verify queue --all-flows exposes user_quotes and missing_user_quotes accurately */
    CHECK(DAO_ERR_OK == dao__wevo_call(pstTiCtx, "director", "dir.q114", "dao_queue",
                                       "{\"all_flows\":true,\"section\":\"gaps\"}", &pstRes,
                                       &stErr),
          "TC-114 queue --all-flows section=gaps ok");
    if (NULL != pstRes)
    {
      const dao_json_st *pstItems = dao_json_obj_get(pstRes, "items");
      size_t uI = 0u;
      bool_t bSawA = DM_FALSE;
      bool_t bSawWarn = DM_FALSE;
      bool_t bSawNa = DM_FALSE;
      if ((NULL != pstItems) && (DAO_JSON_ARR == pstItems->eType))
      {
        for (uI = 0u; uI < pstItems->u.stArr.uLen; uI++)
        {
          const dao_json_st *pstIt = pstItems->u.stArr.ppstItems[uI];
          const char *pcId = dao_st_jstr(pstIt, "gap");
          const char *pcFlow = dao_st_jstr(pstIt, "flow");
          if ((NULL != pcFlow) && (0 == strcmp(pcFlow, "ti")) && (NULL != pcId) &&
              (0 == strcmp(pcId, acGapA)))
          {
            const char *pcUq = dao_st_jstr(pstIt, "user_quotes");
            bSawA = ((NULL != pcUq) && (NULL != strstr(pcUq, "no fake stubs in test")) &&
                     (NULL == dao_json_obj_get(pstIt, "missing_user_quotes")))
                        ? DM_TRUE
                        : DM_FALSE;
          }
          else if ((NULL != pcFlow) && (0 == strcmp(pcFlow, "ti")) && (NULL != pcId) &&
                   (0 == strcmp(pcId, acGapWarn)))
          {
            const dao_json_st *pstMiss = dao_json_obj_get(pstIt, "missing_user_quotes");
            bSawWarn = ((NULL != pstMiss) && (DAO_JSON_BOOL == pstMiss->eType) &&
                        (DM_TRUE == pstMiss->u.bVal) &&
                        (NULL == dao_json_obj_get(pstIt, "user_quotes")))
                           ? DM_TRUE
                           : DM_FALSE;
          }
          else if ((NULL != pcFlow) && (0 == strcmp(pcFlow, "ti")) && (NULL != pcId) &&
                   (0 == strcmp(pcId, acGapNa)))
          {
            bSawNa = ((NULL != dao_st_jstr(pstIt, "user_quotes")) &&
                      (NULL == dao_json_obj_get(pstIt, "missing_user_quotes")))
                         ? DM_TRUE
                         : DM_FALSE;
          }
        }
      }
      CHECK(DM_TRUE == bSawA, "TC-114a queue exposes verbatim user_quotes without missing flag");
      CHECK(DM_TRUE == bSawWarn, "TC-114c queue flags missing_user_quotes=true when absent");
      CHECK(DM_TRUE == bSawNa, "TC-114c queue exposes N/A user_quotes without missing flag");
      dao_json_free(pstRes);
      pstRes = NULL;
    }

    /* TC-115-scan: dao_state_scan_local_open_gaps across ti (3 open, 1 resolved) + alpha (1 open) */
    {
      dao_sv_st stIds;
      size_t uTot = 0u;

      dao_sv_init(&stIds);
      CHECK(DAO_ERR_OK == dao_state_scan_local_open_gaps(stRoot.pcData, &uTot, &stIds, 0u),
            "TC-115 scan all open gaps ok");
      CHECK((4u == uTot) && (4u == stIds.uLen),
            "TC-115 scan finds 4 open gaps across ti+alpha (excludes resolved gap)");
      CHECK((DM_TRUE == dao_sv_contains(&stIds, acGapA)) &&
                (DM_TRUE == dao_sv_contains(&stIds, acGapWarn)) &&
                (DM_TRUE == dao_sv_contains(&stIds, acGapNa)) &&
                (DM_TRUE == dao_sv_contains(&stIds, acGapAlpha)),
            "TC-115 scan returns exact open gap IDs from both flows");
      dao_sv_free(&stIds);

      dao_sv_init(&stIds);
      uTot = 0u;
      CHECK(DAO_ERR_OK == dao_state_scan_local_open_gaps(stRoot.pcData, &uTot, &stIds, 2u),
            "TC-115 scan with uMaxSamples=2 ok");
      CHECK((4u == uTot) && (2u == stIds.uLen),
            "TC-115 scan respects uMaxSamples=2 while reporting full total=4");
      dao_sv_free(&stIds);

      uTot = 0u;
      CHECK(DAO_ERR_OK == dao_state_scan_local_open_gaps(stRoot.pcData, &uTot, NULL, 0u),
            "TC-115 scan with NULL pstSampleIds ok");
      CHECK(4u == uTot, "TC-115 scan with NULL pstSampleIds reports total=4");
    }
  }

  dao_ctx_free(pstAlphaCtx);
  dao_ctx_free(pstTiCtx);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stLongQ);
  dao_sb_free(&stArgs);
  dao_sb_free(&stRoot);
  return;
}

/* TC-121-M7: Sentinel hub.json isolation positive / negative / --no-hub controls */
static void dao__tc_dao121_hub_leak_guard(dm_in const char *pcSelfBin)
{
  dao_sb_st stBin;
  dao_sb_st stRepo;
  dao_sb_st stSentinelHome;
  dao_sb_st stSentinelLocal;
  dao_sb_st stEmptyLocal;
  char acOldHome[1024];
  char acOldLocalAppData[1024];
  char acOldLocalDir[1024];
  bool_t bHadHome = DM_FALSE;
  bool_t bHadLocalAppData = DM_FALSE;
  bool_t bHadLocalDir = DM_FALSE;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stSpawn;
  dao_json_st *pstDoc = NULL;
  dao_error_st stErr;
  size_t uTot = 0u;

  dao_sb_init(&stBin);
  dao_sb_init(&stRepo);
  dao_sb_init(&stSentinelHome);
  dao_sb_init(&stSentinelLocal);
  dao_sb_init(&stEmptyLocal);
  dao_err_clear(&stErr);

  CHECK(DM_TRUE == dao__wevo_find_cli_bin(pcSelfBin, &stBin),
        "TC-121-M7 locates dao CLI binary");
  if (0u == stBin.uLen)
  {
    dao_sb_free(&stEmptyLocal);
    dao_sb_free(&stSentinelLocal);
    dao_sb_free(&stSentinelHome);
    dao_sb_free(&stRepo);
    dao_sb_free(&stBin);
    return;
  }

  memset(acOldHome, 0, sizeof(acOldHome));
  memset(acOldLocalAppData, 0, sizeof(acOldLocalAppData));
  memset(acOldLocalDir, 0, sizeof(acOldLocalDir));
  if (DM_OK == dao_plat_getenv("HOME", acOldHome, sizeof(acOldHome)))
  {
    bHadHome = DM_TRUE;
  }
  if (DM_OK == dao_plat_getenv("LOCALAPPDATA", acOldLocalAppData, sizeof(acOldLocalAppData)))
  {
    bHadLocalAppData = DM_TRUE;
  }
  if (DM_OK == dao_plat_getenv("DAO_LOCAL_DIR", acOldLocalDir, sizeof(acOldLocalDir)))
  {
    bHadLocalDir = DM_TRUE;
  }

  dao__wevo_mk_tmp("dao121_m7_repo", &stRepo);
  dao__wevo_mk_tmp("dao121_m7_home", &stSentinelHome);
  dao__wevo_mk_tmp("dao121_m7_empty", &stEmptyLocal);
  dao__wevo_write_file(stRepo.pcData, "ti/config.toml", "git_commit = false\n");
  dao__wevo_write_file(stSentinelHome.pcData, ".dao-local/hub.json",
                       "{\"enabled\":true,\"hub_url\":\"http://127.0.0.1:1\"}\n");
  (void)dao_plat_path_join(&stSentinelLocal, stSentinelHome.pcData, ".dao-local");

  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  (void)dm_os_unsetenv("LOCALAPPDATA");
  (void)dm_os_setenv("HOME", stSentinelHome.pcData);

  /* 1. Positive control: empty DAO_LOCAL_DIR blocks HOME/.dao-local/hub.json fallback */
  (void)dm_os_setenv("DAO_LOCAL_DIR", stEmptyLocal.pcData);
  {
    const char *apcPos[] = {
        stBin.pcData,       "--root",
        stRepo.pcData,      "--flow",
        "ti",               "--role",
        "岗位",             "--name",
        "研发·1",           "report-gap",
        "layer=器",         "goal=TC121M7_isolated",
        "evidence=unit",    "source_chat=N/A",
        "boundary=local",   NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = stBin.pcData;
    stCfg.ppcArgv = apcPos;
    stCfg.u32TimeoutMs = 5000u;
    CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn),
          "TC-121-M7 positive isolated report-gap spawn ok");
    CHECK(0 == stSpawn.i64ExitCode,
          "TC-121-M7 empty DAO_LOCAL_DIR blocks HOME/.dao-local/hub.json sentinel (exit 0)");
    if ((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData))
    {
      CHECK(DAO_ERR_OK == dao_json_parse(stSpawn.stStdout.pcData, &pstDoc, &stErr),
            "TC-121-M7 positive report-gap outputs valid JSON");
      if (NULL != pstDoc)
      {
        const dao_json_st *pstGoal = dao_json_obj_get(pstDoc, "goal");
        CHECK((NULL != pstGoal) && (DAO_JSON_STR == pstGoal->eType) &&
                  (0 == strcmp(pstGoal->u.pcStr, "TC121M7_isolated")),
              "TC-121-M7 positive report-gap echoes goal");
        dao_json_free(pstDoc);
        pstDoc = NULL;
      }
    }
    dao_spawn_res_free(&stSpawn);
  }
  uTot = 0u;
  CHECK((DAO_ERR_OK == dao_state_scan_local_open_gaps(stRepo.pcData, &uTot, NULL, 0u)) &&
            (1u == uTot),
        "TC-121-M7 positive control wrote 1 gap strictly to local temp repo");

  /* 2. Negative control: pointing DAO_LOCAL_DIR at sentinel hub.json must fail-fast non-zero */
  (void)dm_os_setenv("DAO_LOCAL_DIR", stSentinelLocal.pcData);
  {
    const char *apcNeg[] = {
        stBin.pcData,       "--root",
        stRepo.pcData,      "--flow",
        "ti",               "--role",
        "岗位",             "--name",
        "研发·1",           "report-gap",
        "layer=器",         "goal=TC121M7_sentinel_fail",
        "evidence=unit",    "source_chat=N/A",
        "boundary=local",   NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = stBin.pcData;
    stCfg.ppcArgv = apcNeg;
    stCfg.u32TimeoutMs = 5000u;
    CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn),
          "TC-121-M7 negative sentinel report-gap spawn ok");
    CHECK(0 != stSpawn.i64ExitCode,
          "TC-121-M7 sentinel hub_url without --no-hub fails fast non-zero (sentinel active)");
    dao_spawn_res_free(&stSpawn);
  }
  uTot = 0u;
  CHECK((DAO_ERR_OK == dao_state_scan_local_open_gaps(stRepo.pcData, &uTot, NULL, 0u)) &&
            (1u == uTot),
        "TC-121-M7 negative control did not silently fall back to local repo (still 1 gap)");

  /* 3. --no-hub control: explicit --no-hub overrides sentinel DAO_LOCAL_DIR and writes locally */
  {
    const char *apcNoHub[] = {
        stBin.pcData,       "--no-hub",
        "--root",           stRepo.pcData,
        "--flow",           "ti",
        "--role",           "岗位",
        "--name",           "研发·1",
        "report-gap",       "layer=器",
        "goal=TC121M7_no_hub", "evidence=unit",
        "source_chat=N/A",  "boundary=local",
        NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = stBin.pcData;
    stCfg.ppcArgv = apcNoHub;
    stCfg.u32TimeoutMs = 5000u;
    CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn),
          "TC-121-M7 --no-hub report-gap spawn ok");
    CHECK(0 == stSpawn.i64ExitCode,
          "TC-121-M7 --no-hub bypasses sentinel hub.json and exits 0");
    dao_spawn_res_free(&stSpawn);
  }
  uTot = 0u;
  CHECK((DAO_ERR_OK == dao_state_scan_local_open_gaps(stRepo.pcData, &uTot, NULL, 0u)) &&
            (2u == uTot),
        "TC-121-M7 --no-hub control wrote 2nd gap locally");

  /* Restore environment and clean temp directories before SLUB check */
  if (DM_TRUE == bHadHome)
  {
    (void)dm_os_setenv("HOME", acOldHome);
  }
  else
  {
    (void)dm_os_unsetenv("HOME");
  }
  if (DM_TRUE == bHadLocalAppData)
  {
    (void)dm_os_setenv("LOCALAPPDATA", acOldLocalAppData);
  }
  else
  {
    (void)dm_os_unsetenv("LOCALAPPDATA");
  }
  if (DM_TRUE == bHadLocalDir)
  {
    (void)dm_os_setenv("DAO_LOCAL_DIR", acOldLocalDir);
  }
  else
  {
    (void)dm_os_unsetenv("DAO_LOCAL_DIR");
  }
  (void)dm_fs_rm_rf(stEmptyLocal.pcData);
  (void)dm_fs_rm_rf(stSentinelHome.pcData);
  (void)dm_fs_rm_rf(stRepo.pcData);
  dao_sb_free(&stEmptyLocal);
  dao_sb_free(&stSentinelLocal);
  dao_sb_free(&stSentinelHome);
  dao_sb_free(&stRepo);
  dao_sb_free(&stBin);
  return;
}

static void dao__tc_slub_zero_leak(void)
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
  CHECK(0u == u64Leaks, "W-EVO all DM SLUB tags 0 live blocks and 0 live bytes");
  CHECK(0u == dm_mem_bad_free_count(), "W-EVO dm_mem_bad_free_count()==0");
  return;
}

int main(int argc, char **argv)
{
  dao_sb_st stHubIsoDir;

  dao_mem_init();
  dao__unset_probe_env();
  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  dao_sb_init(&stHubIsoDir);
  dao__wevo_mk_tmp("hub_iso", &stHubIsoDir);
  (void)dm_os_setenv("DAO_LOCAL_DIR", stHubIsoDir.pcData);
  dao__tc_e1_gates();
  dao__tc_e2_e3_full();
  dao__tc_mcp_tools_list((argc > 0) ? argv[0] : "test_dao_w_evo");
  dao__tc_v021_probe_reconcile_model_stats();
  dao__tc_v021_model_stats_role_class_agg();
  dao__tc_v021_cli_hyphen_gate_and_stderr((argc > 0) ? argv[0] : "test_dao_w_evo");
  dao__tc_dao046_two_gauges_and_hosts((argc > 0) ? argv[0] : "test_dao_w_evo");
  dao__tc_dao047_multi_harness_and_norm((argc > 0) ? argv[0] : "test_dao_w_evo");
  dao__tc_dao050_a3_a6();
  dao__tc_dao052_win_probe_and_utf8((argc > 0) ? argv[0] : "test_dao_w_evo");
  dao__tc_dao055_cli_evidence_and_all_flows((argc > 0) ? argv[0] : "test_dao_w_evo");
  dao__tc_dao065_resolve_gap((argc > 0) ? argv[0] : "test_dao_w_evo");
  dao__tc_dao110_111_redline_anchors();
  dao__tc_dao114_user_quotes_and_dao115_scan();
  dao__tc_dao121_hub_leak_guard((argc > 0) ? argv[0] : "test_dao_w_evo");
  (void)dm_os_unsetenv("DAO_LOCAL_DIR");
  (void)dm_fs_rm_rf(stHubIsoDir.pcData);
  dao_sb_free(&stHubIsoDir);
  dao__tc_slub_zero_leak();
  printf("test_dao_w_evo: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
