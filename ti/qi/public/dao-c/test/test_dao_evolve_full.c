/**
 ******************************************************************************
 * @file    test_dao_evolve_full.c
 * @author  dao
 * @version 0.2.0
 * @brief   Batch 1B 专项单测：覆盖 14 类进化触发器与静默配置、dao_queue 摘要/分页/全量、
 *          dao_draft 全量门禁与回放摘要、4 来源制作期等级、dao_write 预检/rework/notify/
 *          候选改动不自动关/X5 本机提交、dao_report 作废与翻盘率、dao_export 版本/清单比/
 *          待判/暗色模式/--out 安全门禁，以及 DM SLUB 全槽 0 泄漏核验。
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
#ifndef _WIN32
#include <unistd.h>
#endif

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

static void dao__tmp_dir(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
{
  char acTmp[512];
  size_t uSz = sizeof(acTmp);

  dao_sb_init(pstOut);
  if (0 != dm_os_tmpdir(acTmp, &uSz))
  {
    (void)snprintf(acTmp, sizeof(acTmp), ".");
  }
  dao_path_norm_slashes(acTmp);
  (void)dao_sb_appendf(pstOut, "%s/%s_%lld", acTmp, pcTag, (long long)dao_plat_now_ms());
  return;
}

static void dao__write_file(dm_in const char *pcRoot, dm_in const char *pcRel,
                            dm_in const char *pcText)
{
  dao_sb_st stPath;
  const char *pcSep = NULL;

  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/%s", pcRoot, pcRel);
  pcSep = dao_path_last_sep(stPath.pcData);
  if (NULL != pcSep)
  {
    dao_sb_st stDir;
    dao_sb_init(&stDir);
    (void)dao_sb_append_n(&stDir, stPath.pcData, (size_t)(pcSep - stPath.pcData));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    dao_sb_free(&stDir);
  }
  (void)dm_fs_write_atomic(stPath.pcData, pcText, strlen(pcText), 0644);
  dao_sb_free(&stPath);
  return;
}

static void dao__make_actor(dm_out dao_actor_st *pstAct, dm_in dao_role_et eRole,
                            dm_in const char *pcName, dm_in bool_t bVerified)
{
  memset(pstAct, 0, sizeof(*pstAct));
  pstAct->eRole = eRole;
  pstAct->pcName = dao_strdup_tag(pcName, DAO_MEM_TAG_SERVICE);
  pstAct->pcPlatform = dao_strdup_tag("test", DAO_MEM_TAG_SERVICE);
  pstAct->bVerified = bVerified;
  return;
}

static dao_err_code_et dao__call(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstAct,
                                 dm_in const char *pcTool, dm_in const char *pcArgs,
                                 dm_out dao_json_st **ppstJson)
{
  dao_call_req_st stReq;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL != ppstJson)
  {
    *ppstJson = NULL;
  }
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = pstAct;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = pcArgs;
  dao_sb_init(&stOut);
  dao_err_clear(&stErr);
  eRc = dao_call(&stReq, &stOut, &stErr);
  if ((DAO_ERR_OK == eRc) && (NULL != ppstJson))
  {
    *ppstJson = NULL;
    (void)dao_json_parse(stOut.pcData, ppstJson, &stErr);
  }
  dao_sb_free(&stOut);
  return eRc;
}

static const char *dao__jstr(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);

  return ((NULL != pstV) && (DAO_JSON_STR == pstV->eType)) ? pstV->u.pcStr : NULL;
}

static double dao__jnum(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);

  if (NULL == pstV)
  {
    return 0.0;
  }
  if (DAO_JSON_INT == pstV->eType)
  {
    return (double)pstV->u.i64Val;
  }
  if (DAO_JSON_NUM == pstV->eType)
  {
    return pstV->u.dVal;
  }
  return 0.0;
}

static bool_t dao__jarr_has_field(dm_in const dao_json_st *pstArr, dm_in const char *pcKey,
                                  dm_in const char *pcVal)
{
  size_t uI = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const char *pcGot = dao__jstr(pstArr->u.stArr.ppstItems[uI], pcKey);
    if ((NULL != pcGot) && (0 == strcmp(pcGot, pcVal)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__jarr_has_str(dm_in const dao_json_st *pstArr, dm_in const char *pcVal)
{
  size_t uI = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
    if ((DAO_JSON_STR == pstIt->eType) && (0 == strcmp(pstIt->u.pcStr, pcVal)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__seed_base_repo(dm_in const char *pcRoot, dm_in const char *pcExtraCfg)
{
  dao_sb_st stCfg;

  dao_sb_init(&stCfg);
  (void)dao_sb_append(&stCfg, "git_commit = false\n"
                              "[cards]\nchildren_error = 3\n"
                              "[score]\nprior = 70.0\nlong_unused_days = 1\n"
                              "[score.min_uses]\ndao = 1\nqi = 1\n"
                              "[evolve]\nheader_top = 3\nheader_listed_min = 2\n"
                              "header_select_rate = 0.5\ncapability_repeat = 2\n"
                              "split_min = 2\ndense_episodes = 3\ndense_min = 2\n"
                              "na_min_uses = 2\nna_window = 5\nsway_rejects = 2\n"
                              "big_changes_per_episode = 1\n");
  if (NULL != pcExtraCfg)
  {
    (void)dao_sb_append(&stCfg, pcExtraCfg);
  }
  dao__write_file(pcRoot, "ti/config.toml", stCfg.pcData);
  dao_sb_free(&stCfg);
  dao__write_file(pcRoot, "yong/demo/config.toml", "role_order = [\"画面\", \"剪辑\"]\n");
  dao__write_file(pcRoot, "yong/demo/dao/public/dao-root.md",
                  "---\nid: dao-root\nlayer: 道\nmode: 固定\ntitle: 总原则\n"
                  "use_when: 通用\nnot_when: 无\nproblem_types: [质量]\n"
                  "preconditions:\n  - 明确目标\n  - 资源齐备\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 总原则\n\n## 执行清单\n- [ ] 核对目标\n- [ ] 核对底线\n- [ ] 核对规范\n");
  dao__write_file(pcRoot, "yong/demo/fa/public/fa-plan.md",
                  "---\nid: fa-plan\nlayer: 法\nmode: 固定\ntitle: 制作法\nparent: [dao-root]\n"
                  "use_when: 制作\nnot_when: 无\nproblem_types: [流程]\n"
                  "preconditions:\n  - 有方案\n  - 有素材\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 制作法\n\n## 执行清单\n- [ ] 检查流程\n- [ ] 检查分工\n- [ ] 检查交付\n");
  dao__write_file(pcRoot, "yong/demo/shi/public/shi-old.md",
                  "---\nid: shi-old\nlayer: 势\nmode: 固定\ntitle: 旧风格\n"
                  "use_when: 旧版\nnot_when: 新版\nproblem_types: [风格]\n"
                  "preconditions:\n  - 旧栏目\n  - 风格锁定\nlifecycle: 退役\nversion: 2\n---\n"
                  "# 旧风格\n\n## 执行清单\n- [ ] 对齐色板\n- [ ] 对齐字体\n- [ ] 对齐节奏\n");
  dao__write_file(pcRoot, "yong/demo/shu/public/shu-cut.md",
                  "---\nid: shu-cut\nlayer: 术\nmode: 固定\ntitle: 剪辑术\nparent: [fa-plan]\n"
                  "uses: [shi-old]\nuse_when: 剪辑\nnot_when: 仅文本\nproblem_types: [节奏]\n"
                  "preconditions:\n  - 有镜头\n  - 有音频\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 剪辑术\n\n## 执行清单\n- [ ] 踩点\n- [ ] 去气口\n- [ ] 校验音画\n");
  dao__write_file(pcRoot, "yong/demo/qi/public/qi-asset-bgm.md",
                  "---\nid: qi-asset-bgm\nlayer: 器\nmode: 固定\ntitle: 配乐素材器\n"
                  "parent: [shu-cut]\nuse_when: 配乐\nnot_when: 无声\nproblem_types: [配乐]\n"
                  "preconditions:\n  - 音频轨就绪\n  - 版权核验\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 配乐素材器\n\n## 执行清单\n- [ ] 检查响度\n- [ ] 检查淡入\n- [ ] 检查版权\n");
  dao__write_file(pcRoot, "yong/demo/qi/public/qi-mislead.md",
                  "---\nid: qi-mislead\nlayer: 器\nmode: 固定\ntitle: 误导卡头音频\n"
                  "parent: [shu-cut]\nuse_when: 音频\nnot_when: 无\nproblem_types: [音频]\n"
                  "preconditions:\n  - 音频存在\n  - 格式正确\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 误导卡头\n\n## 执行清单\n- [ ] 步骤一\n- [ ] 步骤二\n- [ ] 步骤三\n");
  dao__write_file(pcRoot, "yong/demo/qi/public/qi-render.md",
                  "---\nid: qi-render\nlayer: 器\nmode: 固定\ntitle: 渲染器\n"
                  "parent: [shu-cut]\nuse_when: 导出视频\nnot_when: 草稿\nproblem_types: [渲染]\n"
                  "preconditions:\n  - 工程就绪\n  - 磁盘充足\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 渲染器\n\n## 执行清单\n- [ ] 核对帧率\n- [ ] 核对码率\n- [ ] 核对分辨率\n");
  dao__write_file(pcRoot, "yong/demo/evidence.txt", "ok evidence\n");
  return;
}

static void dao__append_raw_ev(dm_in const char *pcRoot, dm_in int64 i64Ts,
                               dm_in const char *pcKind, dm_in const char *pcTask,
                               dm_in const char *pcDataJson)
{
  dao_sb_st stPath;
  dao_sb_st stLine;
  static int s_iSeq = 1;

  dao_sb_init(&stPath);
  dao_sb_init(&stLine);
  (void)dao_sb_appendf(&stPath, "%s/yong/demo/data/records/seed.jsonl", pcRoot);
  {
    dao_sb_st stDir;
    dao_sb_init(&stDir);
    (void)dao_sb_appendf(&stDir, "%s/yong/demo/data/records", pcRoot);
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    dao_sb_free(&stDir);
  }
  if (NULL != pcTask)
  {
    (void)dao_sb_appendf(&stLine,
                         "{\"id\":\"EV-%d\",\"ts\":%lld,\"device\":\"seed\","
                         "\"actor\":{\"role\":\"总监\",\"name\":\"总监·s\",\"platform\":\"test\"},"
                         "\"kind\":\"%s\",\"task\":\"%s\",\"data\":%s}",
                         s_iSeq++, (long long)i64Ts, pcKind, pcTask, pcDataJson);
  }
  else
  {
    (void)dao_sb_appendf(&stLine,
                         "{\"id\":\"EV-%d\",\"ts\":%lld,\"device\":\"seed\","
                         "\"actor\":{\"role\":\"总监\",\"name\":\"总监·s\",\"platform\":\"test\"},"
                         "\"kind\":\"%s\",\"data\":%s}",
                         s_iSeq++, (long long)i64Ts, pcKind, pcDataJson);
  }
  (void)dm_fs_append_line(stPath.pcData, stLine.pcData, stLine.uLen);
  dao_sb_free(&stLine);
  dao_sb_free(&stPath);
  return;
}

/* ==========================================================================
 * 1. 14 类进化触发器 + quiet_triggers 开关 + 漏填 waiting + dao_queue 摘要/分页
 * ========================================================================== */

static void dao__seed_trigger_events(dm_in const char *pcRoot)
{
  int64 i64Now = dao_plat_now_ms();
  int64 i64Old = i64Now - (5LL * 86400000LL);
  int iEp = 0;

  dao__append_raw_ev(pcRoot, i64Old, "task_started", "T-OLD",
                     "{\"episode\":\"ep0\",\"subtask\":\"old\",\"goal\":\"old\",\"kind\":\"固定\","
                     "\"domain\":\"用\",\"post\":\"画面·p1\"}");
  dao__append_raw_ev(pcRoot, i64Old + 50, "selected", "T-OLD",
                     "{\"how\":\"选定\",\"layer\":\"道\",\"card\":\"dao-root\",\"version\":1,"
                     "\"reason\":\"r\",\"expected\":\"e\"}");
  dao__append_raw_ev(pcRoot, i64Old + 100, "selected", "T-OLD",
                     "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-render\",\"version\":1,"
                     "\"reason\":\"r\",\"expected\":\"e\"}");
  dao__append_raw_ev(pcRoot, i64Old + 200, "backfilled", "T-OLD",
                     "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"ok\","
                     "\"evidence\":[],\"checklist\":{}}");
  dao__append_raw_ev(pcRoot, i64Old + 300, "finished", "T-OLD",
                     "{\"outputs\":[],\"no_output_reason\":\"test\"}");
  dao__append_raw_ev(pcRoot, i64Old + 400, "written", NULL,
                     "{\"draft\":\"D-UP\",\"card\":\"fa-plan\",\"path\":\"fa-plan.md\","
                     "\"from_version\":1,\"to_version\":2,\"change\":\"实质\"}");
  dao__append_raw_ev(pcRoot, i64Old + 500, "written", NULL,
                     "{\"draft\":\"D-REV\",\"card\":\"qi-render\",\"path\":\"qi-render.md\","
                     "\"from_version\":1,\"to_version\":2,\"change\":\"实质\"}");
  for (iEp = 1; iEp <= 2; iEp++)
  {
    char acTid[32];
    char acDat[384];
    (void)snprintf(acTid, sizeof(acTid), "T-E%d", iEp);
    (void)snprintf(acDat, sizeof(acDat),
                   "{\"episode\":\"ep%d\",\"subtask\":\"bgm\",\"goal\":\"bgm\",\"kind\":\"固定\","
                   "\"domain\":\"用\",\"post\":\"画面·p1\"}",
                   iEp);
    dao__append_raw_ev(pcRoot, i64Now - 50000 + (iEp * 1000), "task_started", acTid, acDat);
    dao__append_raw_ev(pcRoot, i64Now - 49900 + (iEp * 1000), "searched", acTid,
                       "{\"layer\":\"器\",\"query\":\"音频\"}");
    dao__append_raw_ev(pcRoot, i64Now - 49800 + (iEp * 1000), "selected", acTid,
                       "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-asset-bgm\",\"version\":1,"
                       "\"reason\":\"r\",\"expected\":\"e\"}");
    dao__append_raw_ev(pcRoot, i64Now - 49700 + (iEp * 1000), "backfilled", acTid,
                       "{\"achieved\":\"达到\",\"effect\":5,\"result\":\"great\","
                       "\"evidence\":[],\"checklist\":{\"qi-asset-bgm\":[2,3]},"
                       "\"not_applicable\":{\"qi-asset-bgm\":[1]}}");
    dao__append_raw_ev(pcRoot, i64Now - 49600 + (iEp * 1000), "finished", acTid,
                       "{\"outputs\":[],\"no_output_reason\":\"ok\"}");
    (void)snprintf(
        acDat, sizeof(acDat),
        "{\"id\":\"R-B%d\",\"src\":\"qc\",\"task\":\"%s\",\"pass\":false,\"rating\":2,"
        "\"note\":\"problem\",\"problem\":{\"phenomenon\":\"响度超标\",\"reason\":\"卡写错了\","
        "\"card\":\"qi-asset-bgm\",\"problem_type\":\"配乐\","
        "\"answers\":{\"visible\":\"可复现\",\"scope\":\"模块\",\"card_itself\":true}}}",
        iEp, acTid);
    dao__append_raw_ev(pcRoot, i64Now - 49500 + (iEp * 1000), "reviewed", acTid, acDat);
    (void)snprintf(
        acDat, sizeof(acDat),
        "{\"id\":\"R-W%d\",\"src\":\"qc\",\"task\":\"T-OLD\",\"pass\":false,\"rating\":2,"
        "\"note\":\"degraded\",\"problem\":{\"phenomenon\":\"新版导出模糊\",\"reason\":"
        "\"卡写错了\","
        "\"card\":\"qi-render\",\"problem_type\":\"渲染\","
        "\"answers\":{\"visible\":\"可复现\",\"scope\":\"模块\",\"card_itself\":true}}}",
        iEp);
    dao__append_raw_ev(pcRoot, i64Now - 49400 + (iEp * 1000), "reviewed", "T-OLD", acDat);
    (void)snprintf(acDat, sizeof(acDat),
                   "{\"id\":\"G-CAP%d\",\"layer\":\"器\",\"kind\":\"能力缺口\","
                   "\"goal\":\"自动降噪\",\"card\":\"qi-asset-bgm\",\"step\":\"分离人声\"}",
                   iEp);
    dao__append_raw_ev(pcRoot, i64Now - 49300 + (iEp * 1000), "gap_reported", acTid, acDat);
  }
  dao__append_raw_ev(pcRoot, i64Now - 20000, "drafted", NULL,
                     "{\"id\":\"D-SW1\",\"kind\":\"改卡\",\"card\":\"qi-mislead\",\"layer\":\"器\","
                     "\"domain\":\"用\",\"fields\":{\"what\":\"a\"}}");
  dao__append_raw_ev(pcRoot, i64Now - 19000, "approved", NULL,
                     "{\"draft\":\"D-SW1\",\"decision\":\"驳回\",\"note\":\"不行1\"}");
  dao__append_raw_ev(pcRoot, i64Now - 18000, "drafted", NULL,
                     "{\"id\":\"D-SW2\",\"kind\":\"改卡\",\"card\":\"qi-mislead\",\"layer\":\"器\","
                     "\"domain\":\"用\",\"fields\":{\"what\":\"b\"}}");
  dao__append_raw_ev(pcRoot, i64Now - 17000, "approved", NULL,
                     "{\"draft\":\"D-SW2\",\"decision\":\"驳回\",\"note\":\"不行2\"}");
  dao__append_raw_ev(pcRoot, i64Now - 10000, "task_started", "T-WAIT",
                     "{\"episode\":\"ep3\",\"subtask\":\"wait\",\"goal\":\"w\",\"kind\":\"固定\","
                     "\"domain\":\"用\",\"post\":\"画面·p1\"}");
  dao__append_raw_ev(pcRoot, i64Now - 9000, "waiting", "T-WAIT", "{\"upstream\":\"等待编导脚本\"}");
  return;
}

static void test_triggers_quiet_and_queue(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDir;
  dao_actor_st stPost;
  dao_json_st *pstJ = NULL;

  dao__tmp_dir("dao_1b_trg", &stRoot);
  dao__seed_base_repo(stRoot.pcData, NULL);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao__make_actor(&stPost, DAO_ROLE_POST, "画面·p1", DM_FALSE);
  dao__seed_trigger_events(stRoot.pcData);

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "open trigger repo");

  /* Default dao_queue summary mode */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue", "{}", &pstJ), "queue summary ok");
  CHECK((NULL != dao__jstr(pstJ, "mode")) && (0 == strcmp(dao__jstr(pstJ, "mode"), "summary")),
        "queue default mode is summary");
  {
    const dao_json_st *pstPrevTrg = dao_json_obj_get(dao_json_obj_get(pstJ, "preview"), "triggers");
    const dao_json_st *pstQc = dao_json_obj_get(pstJ, "quiet_counts");
    CHECK((NULL != pstPrevTrg) && (pstPrevTrg->u.stArr.uLen <= 3u),
          "queue summary preview capped at 3 items");
    CHECK(NULL != dao_json_obj_get(pstQc, "上层改了"), "quiet_counts contains 上层改了");
    CHECK(NULL != dao_json_obj_get(pstQc, "试行用够次数"), "quiet_counts contains 试行用够次数");
    CHECK(NULL != dao_json_obj_get(pstQc, "条目常不适用"), "quiet_counts contains 条目常不适用");
  }
  dao_json_free(pstJ);

  /* Queue section pagination (English + Chinese alias + invalid) */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue",
                                "{\"section\":\"triggers\",\"page\":1,\"page_size\":2}", &pstJ),
        "queue page 1 ok");
  CHECK((NULL != dao_json_obj_get(pstJ, "items")) &&
            (2u == dao_json_obj_get(pstJ, "items")->u.stArr.uLen) &&
            (dao__jnum(pstJ, "total") >= 6.0),
        "queue page 1 returns 2 items and accurate total");
  dao_json_free(pstJ);

  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue",
                                "{\"section\":\"触发\",\"page\":2,\"page_size\":3}", &pstJ),
        "queue Chinese section alias ok");
  CHECK((NULL != dao__jstr(pstJ, "section")) &&
            (0 == strcmp(dao__jstr(pstJ, "section"), "triggers")),
        "queue Chinese alias canonicalized to triggers");
  dao_json_free(pstJ);

  CHECK(DAO_ERR_ARGS == dao__call(pstCtx, &stDir, "dao_queue", "{\"section\":\"unknown_x\"}", NULL),
        "queue unknown section rejected");

  /* Queue all=true verifies loud triggers & missing waiting */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue", "{\"all\":true}", &pstJ),
        "queue all=true ok");
  {
    const dao_json_st *pstTrg = dao_json_obj_get(pstJ, "triggers");
    const dao_json_st *pstMiss = dao_json_obj_get(pstJ, "missing");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "很久没用"), "trigger: long_unused");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "新版比旧版差"),
          "trigger: worse_after_revise");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "问题到门槛"),
          "trigger: problem_threshold");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "卡头不准"), "trigger: header_inaccurate");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "能力缺口反复"),
          "trigger: capability_repeat");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "分裂"), "trigger: split_needed");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "用得太密"), "trigger: too_dense");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "风格版本退役"), "trigger: style_retired");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "摇摆"), "trigger: sway");
    CHECK(DM_FALSE == dao__jarr_has_field(pstTrg, "kind", "上层改了"), "上层改了 quiet by default");
    CHECK(DM_FALSE == dao__jarr_has_field(pstTrg, "kind", "条目常不适用"),
          "条目常不适用 quiet by default");
    CHECK(DM_TRUE == dao__jarr_has_field(pstMiss, "what", "等上游"), "missing marks 等上游");
    CHECK(DM_TRUE == dao__jarr_has_field(pstMiss, "waiting", "等待编导脚本"),
          "missing includes waiting detail");
  }
  dao_json_free(pstJ);
  dao_ctx_free(pstCtx);

  /* Set quiet_triggers = [] -> quiet triggers appear in loud triggers */
  dao__seed_base_repo(stRoot.pcData, "quiet_triggers = []\n");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "reopen quiet=[] repo");
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue", "{\"all\":true}", &pstJ),
        "queue all=true with quiet=[] ok");
  {
    const dao_json_st *pstTrg = dao_json_obj_get(pstJ, "triggers");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "上层改了"), "quiet=[] surfaces 上层改了");
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "试行用够次数"),
          "quiet=[] surfaces 试行用够次数");
    {
      bool_t bDaoTrial = DM_FALSE;
      bool_t bBgmTrial = DM_FALSE;
      size_t uTi = 0u;
      for (uTi = 0u; (NULL != pstTrg) && (uTi < pstTrg->u.stArr.uLen); uTi++)
      {
        const dao_json_st *pstRow = pstTrg->u.stArr.ppstItems[uTi];
        const char *pcK = dao__jstr(pstRow, "kind");
        const char *pcKey = dao__jstr(pstRow, "key");
        if ((NULL != pcK) && (0 == strcmp(pcK, "试行用够次数")) && (NULL != pcKey))
        {
          if (0 == strcmp(pcKey, "trg:试行用够次数:dao-root"))
          {
            bDaoTrial = DM_TRUE;
          }
          if (0 == strcmp(pcKey, "trg:试行用够次数:qi-asset-bgm"))
          {
            bBgmTrial = DM_TRUE;
          }
        }
      }
      CHECK(DM_TRUE == bDaoTrial, "Bug A: DAO_GRADE_TRIAL dao-root triggers 试行用够次数");
      CHECK(DM_FALSE == bBgmTrial,
            "Bug A: graduated active qi-asset-bgm does NOT trigger 试行用够次数");
    }
    CHECK(DM_TRUE == dao__jarr_has_field(pstTrg, "kind", "条目常不适用"),
          "quiet=[] surfaces 条目常不适用");
  }
  dao_json_free(pstJ);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDir);
  dao_actor_free(&stPost);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 2. dao_draft 全门禁 + children_error 自改不误算 + 4 来源制作期等级 + replay_summary
 * ========================================================================== */

static void test_draft_gates_and_hold(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDir;
  dao_actor_st stPost;
  dao_json_st *pstJ = NULL;

  dao__tmp_dir("dao_1b_draft", &stRoot);
  dao__seed_base_repo(stRoot.pcData, NULL);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao__make_actor(&stPost, DAO_ROLE_POST, "画面·p1", DM_FALSE);
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "open draft repo");

  /* New card missing root_cause / observe -> rejected */
  CHECK(DAO_ERR_GATE ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"新卡\",\"what\":\"缺字段新卡\","
                "\"content\":\"---\\nid: qi-x\\nlayer: 器\\nmode: 固定\\ntitle: x\\n"
                "parent: [shu-cut]\\nuse_when: a\\nnot_when: b\\nproblem_types: [c]\\n"
                "preconditions:\\n  - p1\\n  - p2\\nlifecycle: 候选\\nversion: 1\\n---\\n# x\\n\"}",
                NULL),
        "new card without root_cause/observe rejected");

  /* Substantive edit missing positive/negative/guardrail -> rejected */
  CHECK(DAO_ERR_GATE ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"实质\","
                "\"what\":\"缺六项\",\"root_cause\":\"rc\",\"observe\":\"obs\","
                "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器v2\\n"
                "parent: [shu-cut]\\nuse_when: 导出\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
                "preconditions:\\n  - a\\n  - b\\nlifecycle: 在用\\nversion: 1\\n---\\n# 新\\n\"}",
                NULL),
        "substantive edit missing positive/negative/guardrail rejected");

  /* from_user_words missing restatement -> rejected */
  CHECK(DAO_ERR_GATE ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"措辞\","
                "\"what\":\"改措辞\",\"from_user_words\":true,"
                "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器改\\n"
                "parent: [shu-cut]\\nuse_when: 导出\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
                "preconditions:\\n  - a\\n  - b\\nlifecycle: 在用\\nversion: 1\\n---\\n# 新\\n\"}",
                NULL),
        "from_user_words without 4-field restatement rejected");

  /* Edit changing ID / changing lifecycle / version-whitespace-only no-op -> rejected */
  CHECK(DAO_ERR_GATE ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"措辞\","
                "\"what\":\"偷改ID\","
                "\"content\":\"---\\nid: qi-other\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器\\n"
                "parent: [shu-cut]\\nuse_when: 导出\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
                "preconditions:\\n  - a\\n  - b\\nlifecycle: 在用\\nversion: 1\\n---\\n# x\\n\"}",
                NULL),
        "edit changing card id rejected");
  CHECK(DAO_ERR_GATE ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"措辞\","
                "\"what\":\"偷改生命周期\","
                "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器\\n"
                "parent: [shu-cut]\\nuse_when: 导出\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
                "preconditions:\\n  - a\\n  - b\\nlifecycle: 退役\\nversion: 1\\n---\\n# x\\n\"}",
                NULL),
        "edit changing lifecycle rejected");
  CHECK(
      DAO_ERR_GATE ==
          dao__call(
              pstCtx, &stDir, "dao_draft",
              "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"措辞\",\"what\":\"空改动\","
              "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器\\n"
              "parent: [shu-cut]\\nuse_when: 导出视频\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
              "preconditions:\\n  - 工程就绪\\n  - 磁盘充足\\nlifecycle: 在用\\nversion: 9\\n---\\n"
              "# 渲染器\\n\\n## 执行清单\\n- [ ] 核对帧率\\n- [ ] 核对码率\\n- [ ] "
              "核对分辨率\\n\"}",
              NULL),
      "version/whitespace-only no-op edit rejected");

  /* shu-cut already has 3 children (children_error=3); editing existing child qi-render MUST
   * succeed */
  CHECK(
      DAO_ERR_OK ==
          dao__call(
              pstCtx, &stDir, "dao_draft",
              "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"措辞\",\"what\":"
              "\"自改不触发children_error\","
              "\"from_user_words\":true,\"bounds\":\"仅导出\",\"context\":\"终稿\","
              "\"judge\":\"画质清晰\",\"number_kind\":\"参考值\","
              "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器-修辞\\n"
              "parent: [shu-cut]\\nuse_when: 导出视频\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
              "preconditions:\\n  - 工程就绪\\n  - 磁盘充足\\nlifecycle: 在用\\nversion: 1\\n---\\n"
              "# 渲染器-修辞\\n\\n## 执行清单\\n- [ ] 核对帧率\\n- [ ] 核对码率\\n- [ ] "
              "核对分辨率\\n\"}",
              &pstJ),
      "self-edit under parent at children_error limit succeeds (no double-count)");
  dao_json_free(pstJ);

  /* Config draft returns replay_summary */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_draft",
                                "{\"kind\":\"改配置\",\"what\":\"调初始分\",\"config\":\"[score]"
                                "\\nprior = 80.0\\n\"}",
                                &pstJ),
        "config draft succeeds");
  CHECK(NULL != dao_json_obj_get(pstJ, "replay_summary"), "config draft returns replay_summary");
  dao_json_free(pstJ);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDir);
  dao_actor_free(&stPost);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

static void test_draft_inuse_and_ep_cap(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDir;
  dao_json_st *pstJ = NULL;
  char acDraft[64];
  char acArgs[512];

  dao__tmp_dir("dao_1b_cap", &stRoot);
  dao__seed_base_repo(stRoot.pcData, NULL);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao__append_raw_ev(stRoot.pcData, dao_plat_now_ms() - 1000, "task_started", "T-LIVE",
                     "{\"episode\":\"ep9\",\"subtask\":\"r\",\"goal\":\"g\",\"kind\":\"固定\","
                     "\"domain\":\"用\",\"post\":\"画面·p1\"}");
  dao__append_raw_ev(stRoot.pcData, dao_plat_now_ms() - 500, "selected", "T-LIVE",
                     "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-render\",\"version\":1,"
                     "\"reason\":\"r\",\"expected\":\"e\"}");
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "open live repo");

  CHECK(DAO_ERR_GATE ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"措辞\","
                "\"what\":\"在用未写等级\","
                "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器2\\n"
                "parent: [shu-cut]\\nuse_when: 导出视频\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
                "preconditions:\\n  - 工程就绪\\n  - 磁盘充足\\nlifecycle: 在用\\nversion: "
                "1\\n---\\n# 2\\n\"}",
                NULL),
        "editing in-use card without level rejected");

  CHECK(DAO_ERR_OK ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"实质\","
                "\"what\":\"小问题实质改\",\"episode\":\"ep9\",\"level\":\"小\","
                "\"root_cause\":\"rc\",\"positive\":\"p\",\"negative\":\"n\","
                "\"guardrail\":\"g\",\"observe\":\"o\","
                "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器3\\n"
                "parent: [shu-cut]\\nuse_when: 导出视频\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
                "preconditions:\\n  - 工程就绪\\n  - 磁盘充足\\nlifecycle: 在用\\nversion: "
                "1\\n---\\n# 3\\n\"}",
                &pstJ),
        "first small substantive draft in ep9 succeeds");
  (void)snprintf(acDraft, sizeof(acDraft), "%s", dao__jstr(pstJ, "draft"));
  dao_json_free(pstJ);

  CHECK(DAO_ERR_GATE ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"qi-mislead\",\"change\":\"实质\","
                "\"what\":\"超上限小改\",\"episode\":\"ep9\",\"level\":\"小\","
                "\"root_cause\":\"rc\",\"positive\":\"p\",\"negative\":\"n\","
                "\"guardrail\":\"g\",\"observe\":\"o\","
                "\"content\":\"---\\nid: qi-mislead\\nlayer: 器\\nmode: 固定\\ntitle: 音频2\\n"
                "parent: [shu-cut]\\nuse_when: 音频\\nnot_when: 无\\nproblem_types: [音频]\\n"
                "preconditions:\\n  - a\\n  - b\\nlifecycle: 在用\\nversion: 1\\n---\\n# 2\\n\"}",
                NULL),
        "second small substantive draft in ep9 blocked by big_changes_per_episode");

  CHECK(DAO_ERR_OK ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"qi-mislead\",\"change\":\"实质\","
                "\"what\":\"中级不受限\",\"episode\":\"ep9\",\"level\":\"中\","
                "\"root_cause\":\"rc\",\"positive\":\"p\",\"negative\":\"n\","
                "\"guardrail\":\"g\",\"observe\":\"o\","
                "\"content\":\"---\\nid: qi-mislead\\nlayer: 器\\nmode: 固定\\ntitle: 音频3\\n"
                "parent: [shu-cut]\\nuse_when: 音频\\nnot_when: 无\\nproblem_types: [音频]\\n"
                "preconditions:\\n  - a\\n  - b\\nlifecycle: 在用\\nversion: 1\\n---\\n# 3\\n\"}",
                &pstJ),
        "medium substantive draft bypasses big_changes_per_episode");
  dao_json_free(pstJ);

  (void)snprintf(
      acArgs, sizeof(acArgs),
      "{\"draft\":\"%s\",\"decision\":\"批准\",\"review_ref\":\"qc-small-subst-01\"}", acDraft);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_approve", acArgs, &pstJ),
        "approve small draft");
  dao_json_free(pstJ);
  (void)snprintf(acArgs, sizeof(acArgs), "{\"draft\":\"%s\"}", acDraft);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stDir, "dao_write", acArgs, NULL),
        "small draft on in-use card held until wrapup on dao_write");

  dao_ctx_free(pstCtx);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 3. dao_write 整体预检 + rework/notify + 候选改动不自动关 + X5 本机 git commit
 * ========================================================================== */

static bool_t dao__run_cmd_out(dm_in const char *pcCwd, dm_in const char *const *ppcArgv,
                               dm_out dao_sb_st *pstOut)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  int iRc = 0;

  dao_sb_init(pstOut);
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = ppcArgv[0];
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcCwd = pcCwd;
  stCfg.u32TimeoutMs = 15000u;
  stCfg.uMaxOutBytes = 65536u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((DM_OK == iRc) && (0 == stRes.i64ExitCode))
  {
    (void)dao_sb_append(pstOut, stRes.stStdout.pcData);
    dao_spawn_res_free(&stRes);
    return DM_TRUE;
  }
  dao_spawn_res_free(&stRes);
  return DM_FALSE;
}

static void dao__seed_write_events(dm_in const char *pcRoot)
{
  int64 i64Now = dao_plat_now_ms();

  dao__append_raw_ev(pcRoot, i64Now - 5000, "task_started", "T-OLD",
                     "{\"episode\":\"epW\",\"subtask\":\"render\",\"goal\":\"g\",\"kind\":\"固定\","
                     "\"domain\":\"用\",\"post\":\"画面·p1\"}");
  dao__append_raw_ev(pcRoot, i64Now - 4900, "selected", "T-OLD",
                     "{\"how\":\"选定\",\"layer\":\"术\",\"card\":\"shu-cut\",\"version\":1,"
                     "\"reason\":\"r\",\"expected\":\"e\"}");
  dao__append_raw_ev(pcRoot, i64Now - 4800, "selected", "T-OLD",
                     "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-render\",\"version\":1,"
                     "\"reason\":\"r\",\"expected\":\"e\"}");
  dao__append_raw_ev(
      pcRoot, i64Now - 4700, "backfilled", "T-OLD",
      "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"ok\",\"evidence\":[],\"checklist\":{}}");
  dao__append_raw_ev(pcRoot, i64Now - 4600, "finished", "T-OLD",
                     "{\"outputs\":[{\"path\":\"out.mp4\",\"sha\":\"1234567890ab\"}]}");
  dao__append_raw_ev(pcRoot, i64Now - 4000, "task_started", "T-DOWN",
                     "{\"episode\":\"epW\",\"subtask\":\"mix\",\"goal\":\"g\",\"kind\":\"固定\","
                     "\"domain\":\"用\",\"post\":\"剪辑·p2\"}");
  dao__append_raw_ev(pcRoot, i64Now - 3900, "selected", "T-DOWN",
                     "{\"how\":\"选定\",\"layer\":\"术\",\"card\":\"shu-cut\",\"version\":1,"
                     "\"reason\":\"r\",\"expected\":\"e\"}");
  dao__append_raw_ev(
      pcRoot, i64Now - 3800, "backfilled", "T-DOWN",
      "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"ok\","
      "\"evidence\":[{\"path\":\"out.mp4\",\"sha\":\"1234567890ab\"}],\"checklist\":{}}");
  dao__append_raw_ev(pcRoot, i64Now - 3000, "task_started", "T-OPEN",
                     "{\"episode\":\"epW\",\"subtask\":\"r2\",\"goal\":\"g\",\"kind\":\"固定\","
                     "\"domain\":\"用\",\"post\":\"画面·p1\"}");
  dao__append_raw_ev(pcRoot, i64Now - 2900, "selected", "T-OPEN",
                     "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-render\",\"version\":1,"
                     "\"reason\":\"r\",\"expected\":\"e\"}");
  dao__append_raw_ev(pcRoot, i64Now - 2500, "gap_reported", "T-OPEN",
                     "{\"id\":\"G-CAND\",\"layer\":\"器\",\"kind\":\"候选改动\","
                     "\"goal\":\"候选修订\",\"card\":\"qi-render\"}");
  return;
}

static void test_write_precheck_rework_gap_git(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDir;
  dao_actor_st stUser;
  dao_json_st *pstJ = NULL;
  char acDraft[64];
  char acArgs[256];
  const char *apcInit[3] = {"git", "init", NULL};
  const char *apcAdd[4] = {"git", "add", ".", NULL};
  const char *apcCi[9] = {"git",    "-c", "user.name=t", "-c", "user.email=t@t",
                          "commit", "-m", "init",        NULL};
  const char *apcShow[5] = {"git", "show", "--name-only", "--format=", NULL};
  dao_sb_st stGitOut;

  dao__tmp_dir("dao_1b_wr", &stRoot);
  dao__seed_base_repo(stRoot.pcData, NULL);
  dao__write_file(stRoot.pcData, "ti/config.toml",
                  "git_commit = true\n[cards]\nchildren_error = 5\n");
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao__make_actor(&stUser, DAO_ROLE_USER, "用户", DM_TRUE);
  dao__seed_write_events(stRoot.pcData);

  CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcInit, &stGitOut), "git init temp repo");
  dao_sb_free(&stGitOut);
  CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcAdd, &stGitOut), "git add initial");
  dao_sb_free(&stGitOut);
  CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcCi, &stGitOut), "git commit initial");
  dao_sb_free(&stGitOut);

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "open write repo");

  /* Pre-write whole-library check rejects introducing a secret leak on write */
  {
    dao_sb_st stSecArgs;
    dao_sb_init(&stSecArgs);
    (void)dao_sb_appendf(
        &stSecArgs,
        "{\"kind\":\"改卡\",\"card\":\"qi-mislead\",\"change\":\"措辞\","
        "\"what\":\"含密钥测试预检\",\"level\":\"中\","
        "\"content\":\"---\\nid: qi-mislead\\nlayer: 器\\nmode: 固定\\ntitle: 密钥卡\\n"
        "parent: [shu-cut]\\nuse_when: a\\nnot_when: b\\nproblem_types: [音频]\\n"
        "preconditions:\\n  - a\\n  - b\\nlifecycle: 在用\\nversion: 1\\n---\\n"
        "# 密钥\\n%s %s\\n\"}",
        "-----BEGIN", "PRIVATE KEY-----");
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_draft", stSecArgs.pcData, &pstJ),
          "draft with secret parses");
    dao_sb_free(&stSecArgs);
  }
  (void)snprintf(acDraft, sizeof(acDraft), "%s", dao__jstr(pstJ, "draft"));
  dao_json_free(pstJ);
  (void)snprintf(acArgs, sizeof(acArgs),
                 "{\"draft\":\"%s\",\"decision\":\"批准\",\"review_ref\":\"qc-sec-01\"}", acDraft);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_approve", acArgs, &pstJ),
        "approve secret draft");
  dao_json_free(pstJ);
  (void)snprintf(acArgs, sizeof(acArgs), "{\"draft\":\"%s\"}", acDraft);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stDir, "dao_write", acArgs, NULL),
        "dao_write pre-check blocks secret leak before touching disk");

  /* Medium edit on qi-render with gap=G-CAND -> approve -> write -> check rework, notify, G-CAND,
   * X5 */
  CHECK(
      DAO_ERR_OK ==
          dao__call(
              pstCtx, &stDir, "dao_draft",
              "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"实质\","
              "\"what\":\"中级当场改\",\"episode\":\"epW\",\"level\":\"中\",\"gap\":\"G-CAND\","
              "\"root_cause\":\"码率偏低\",\"positive\":\"清晰度升\",\"negative\":\"文件略大\","
              "\"guardrail\":\"质检抽查\",\"observe\":\"看下期成片\","
              "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器v2\\n"
              "parent: [shu-cut]\\nuse_when: 导出视频\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
              "preconditions:\\n  - 工程就绪\\n  - 磁盘充足\\nlifecycle: 在用\\nversion: 1\\n---\\n"
              "# 渲染器v2\\n\\n## 执行清单\\n- [ ] 核对帧率\\n- [ ] 核对码率\\n- [ ] "
              "核对分辨率\\n\"}",
              &pstJ),
      "draft medium edit with G-CAND");
  (void)snprintf(acDraft, sizeof(acDraft), "%s", dao__jstr(pstJ, "draft"));
  dao_json_free(pstJ);
  (void)snprintf(acArgs, sizeof(acArgs),
                 "{\"draft\":\"%s\",\"decision\":\"批准\",\"review_ref\":\"qc-render-v2\"}",
                 acDraft);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_approve", acArgs, &pstJ),
        "approve qi-render v2");
  dao_json_free(pstJ);
  (void)snprintf(acArgs, sizeof(acArgs), "{\"draft\":\"%s\"}", acDraft);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_write", acArgs, &pstJ), "write qi-render v2");
  if (NULL != pstJ)
  {
    const dao_json_st *pstRw = dao_json_obj_get(pstJ, "rework");
    const dao_json_st *pstOld = dao_json_obj_get(pstRw, "old_version_tasks");
    const dao_json_st *pstDown = dao_json_obj_get(pstRw, "downstream_tasks");
    const dao_json_st *pstNot = dao_json_obj_get(pstJ, "notify");
    const dao_json_st *pstPushed = dao_json_obj_get(pstJ, "pushed");
    const char *pcCommit = dao__jstr(pstJ, "commit");
    CHECK(DM_TRUE == dao__jarr_has_str(pstNot, "T-OPEN"), "write notify lists open task T-OPEN");
    CHECK((DM_TRUE == dao__jarr_has_str(pstOld, "T-OPEN")) &&
              (DM_TRUE == dao__jarr_has_str(pstOld, "T-OLD")),
          "write rework.old_version_tasks lists T-OPEN and T-OLD");
    CHECK(DM_TRUE == dao__jarr_has_str(pstDown, "T-DOWN"),
          "write rework.downstream_tasks lists T-DOWN");
    CHECK((NULL != pcCommit) && ('\0' != pcCommit[0]), "X5 local git commit hash returned");
    CHECK((NULL != pstPushed) && (DM_FALSE == pstPushed->u.bVal), "X5 never pushes");
  }
  dao_json_free(pstJ);

  /* Verify X5 git HEAD includes BOTH card file and local .jsonl */
  CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcShow, &stGitOut), "git show HEAD ok");
  CHECK(NULL != strstr(stGitOut.pcData, "qi-render.md"), "X5 commit includes qi-render.md");
  CHECK(NULL != strstr(stGitOut.pcData, ".jsonl"), "X5 commit includes local device .jsonl");
  dao_sb_free(&stGitOut);

  /* Verify 候选改动 gap G-CAND is NOT auto-resolved */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue", "{\"all\":true}", &pstJ),
        "queue after write ok");
  CHECK(DM_TRUE == dao__jarr_has_field(dao_json_obj_get(pstJ, "gaps"), "gap", "G-CAND"),
        "候选改动 gap stays open after dao_write");
  dao_json_free(pstJ);

  dao_ctx_free(pstCtx);
  dao_actor_free(&stDir);
  dao_actor_free(&stUser);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 4. dao_report (作废等你批 + 用户翻盘率) + dao_export (版本/清单比/待判/暗色/--out)
 * ========================================================================== */

static void test_report_and_export(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDir;
  dao_actor_st stUser;
  dao_json_st *pstJ = NULL;
  char acDraft[64];
  char acArgs[256];
  int64 i64Now = dao_plat_now_ms();

  dao__tmp_dir("dao_1b_rep", &stRoot);
  dao__seed_base_repo(stRoot.pcData, NULL);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao__make_actor(&stUser, DAO_ROLE_USER, "用户", DM_TRUE);

  /* Seed task using qi-render v1 (later bumped to v2), checklist 1/2 (1 ticked, 1 N/A on 3 items),
   * 1 resolved judgment overridden by user, and 1 open judgment for this task */
  dao__append_raw_ev(stRoot.pcData, i64Now - 6000, "task_started", "T-EXP",
                     "{\"episode\":\"epR\",\"subtask\":\"exp\",\"goal\":\"g\",\"kind\":\"固定\","
                     "\"domain\":\"用\",\"post\":\"画面·p1\",\"stage\":\"S4\"}");
  dao__append_raw_ev(stRoot.pcData, i64Now - 5900, "selected", "T-EXP",
                     "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-render\",\"version\":1,"
                     "\"reason\":\"r\",\"expected\":\"e\"}");
  dao__append_raw_ev(stRoot.pcData, i64Now - 5800, "backfilled", "T-EXP",
                     "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"done\",\"evidence\":[],"
                     "\"checklist\":{\"qi-render\":[1]},\"not_applicable\":{\"qi-render\":[3]}}");
  dao__append_raw_ev(
      stRoot.pcData, i64Now - 5700, "judgment_opened", "T-EXP",
      "{\"id\":\"J-OVR\",\"kind\":\"归因\",\"task\":\"T-EXP\",\"subject\":{\"task\":\"T-EXP\"},"
      "\"default\":{},\"confidence\":0.6,\"note\":\"check\"}");
  dao__append_raw_ev(
      stRoot.pcData, i64Now - 5600, "judged", "T-EXP",
      "{\"judgment\":\"J-OVR\",\"answer\":{\"reason\":\"操作失误\"},\"note\":\"dir\"}");
  dao__append_raw_ev(
      stRoot.pcData, i64Now - 5500, "judgment_opened", "T-EXP",
      "{\"id\":\"J-OPEN\",\"kind\":\"归因\",\"task\":\"T-EXP\",\"subject\":{\"task\":\"T-EXP\"},"
      "\"default\":{},\"confidence\":0.5,\"note\":\"pending\"}");

  /* Upgrade qi-render on disk to v2 so export detects (现v2) */
  dao__write_file(stRoot.pcData, "yong/demo/qi/public/qi-render.md",
                  "---\nid: qi-render\nlayer: 器\nmode: 固定\ntitle: 渲染器\n"
                  "parent: [shu-cut]\nuse_when: 导出视频\nnot_when: 草稿\nproblem_types: [渲染]\n"
                  "preconditions:\n  - 工程就绪\n  - 磁盘充足\nlifecycle: 在用\nversion: 2\n---\n"
                  "# 渲染器\n\n## 执行清单\n- [ ] 核对帧率\n- [ ] 核对码率\n- [ ] 核对分辨率\n");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "open report repo");

  /* User overrides J-OVR -> user_overturn_rate = 1.0 */
  CHECK(
      DAO_ERR_OK ==
          dao__call(
              pstCtx, &stUser, "dao_judge",
              "{\"judgment\":\"J-OVR\",\"answer\":{\"reason\":\"卡有问题\"},\"note\":\"用户翻盘\"}",
              &pstJ),
      "user overrides judgment");
  dao_json_free(pstJ);

  /* Director drafts a config change (routes to 等用户批) and then voids it */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_draft",
                                "{\"kind\":\"改配置\",\"what\":\"作废测试\",\"episode\":\"epR\","
                                "\"config\":\"[score]\\nprior = 75.0\\n\"}",
                                &pstJ),
        "draft config (await user)");
  (void)snprintf(acDraft, sizeof(acDraft), "%s", dao__jstr(pstJ, "draft"));
  dao_json_free(pstJ);
  (void)snprintf(acArgs, sizeof(acArgs), "{\"draft\":\"%s\",\"reason\":\"改方案作废\"}", acDraft);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_void_draft", acArgs, &pstJ),
        "director voids await-user draft");
  dao_json_free(pstJ);

  /* dao_report 变更 includes voided_await_user + markdown section */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_report",
                                "{\"kind\":\"变更\",\"episode\":\"epR\"}", &pstJ),
        "report changes ok");
  CHECK(DM_TRUE ==
            dao__jarr_has_field(dao_json_obj_get(pstJ, "voided_await_user"), "draft", acDraft),
        "report changes includes director-voided await-user draft");
  CHECK(NULL != strstr(dao__jstr(pstJ, "markdown"), "作废（等你批的）"),
        "report changes markdown includes 作废（等你批的）");
  dao_json_free(pstJ);

  /* dao_report 总账 includes user_overturn_rate */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_report",
                                "{\"kind\":\"总账\",\"episode\":\"epR\"}", &pstJ),
        "report ledger ok");
  {
    const dao_json_st *pstData = dao_json_obj_get(pstJ, "data");
    CHECK(1.0 == dao__jnum(pstData, "judged_total"), "ledger judged_total == 1");
    CHECK(1.0 == dao__jnum(pstData, "user_overturned"), "ledger user_overturned == 1");
    CHECK(dao__jnum(pstData, "user_overturn_rate") > 0.99, "ledger user_overturn_rate == 1.0");
  }
  dao_json_free(pstJ);

  /* dao_export HTML verifies version + (现v2) + 清单1/2 + [待判:J-OPEN] + dark mode CSS */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_export",
                                "{\"episode\":\"epR\",\"format\":\"html\"}", &pstJ),
        "export html ok");
  {
    const char *pcHtml = dao__jstr(pstJ, "content");
    CHECK(NULL != strstr(pcHtml, "qi-render v1(现v2)"), "export shows card version & (现v2)");
    CHECK(NULL != strstr(pcHtml, "清单1/2"), "export shows checklist ticked/applicable ratio");
    CHECK(NULL != strstr(pcHtml, "[待判:J-OPEN:归因]"), "export shows pending task judgment");
    CHECK(NULL != strstr(pcHtml, "prefers-color-scheme:dark"),
          "export html includes dark mode CSS");
  }
  dao_json_free(pstJ);

  /* dao_export_check_out_path safety checks (W55-04) */
  {
    char acTmpBase[512];
    size_t uTmpSz = sizeof(acTmpBase);
    dao_sb_st stFakeRepo;
    dao_sb_st stTmpPath;

    if (0 != dm_os_tmpdir(acTmpBase, &uTmpSz))
    {
      (void)snprintf(acTmpBase, sizeof(acTmpBase), ".");
    }
    dao_path_norm_slashes(acTmpBase);
    dao_sb_init(&stFakeRepo);
    dao_sb_init(&stTmpPath);
    (void)dao_sb_appendf(&stFakeRepo, "%s/dao_fake_repo", acTmpBase);

    CHECK(DAO_ERR_GATE == dao_export_check_out_path(stFakeRepo.pcData, "../escape.md", &stErr),
          "export --out rejects .. traversal");
    dao_sb_clear(&stTmpPath);
    (void)dao_sb_appendf(&stTmpPath, "%s/report.txt", acTmpBase);
    CHECK(DAO_ERR_ARGS == dao_export_check_out_path(stFakeRepo.pcData, stTmpPath.pcData, &stErr),
          "export --out rejects non-.md/.html");
    dao_sb_clear(&stTmpPath);
    (void)dao_sb_appendf(&stTmpPath, "%s/ti/x.md", stFakeRepo.pcData);
    CHECK(DAO_ERR_GATE == dao_export_check_out_path(stFakeRepo.pcData, stTmpPath.pcData, &stErr),
          "export --out rejects ti/ dir inside root");
    dao_sb_clear(&stTmpPath);
    (void)dao_sb_appendf(&stTmpPath, "%s/yong/flow/x.html", stFakeRepo.pcData);
    CHECK(DAO_ERR_GATE == dao_export_check_out_path(stFakeRepo.pcData, stTmpPath.pcData, &stErr),
          "export --out rejects yong/ dir inside root");
    dao_sb_clear(&stTmpPath);
    (void)dao_sb_appendf(&stTmpPath, "%s/src/x.md", stFakeRepo.pcData);
    CHECK(DAO_ERR_GATE == dao_export_check_out_path(stFakeRepo.pcData, stTmpPath.pcData, &stErr),
          "export --out rejects src/ dir inside root");
    dao_sb_clear(&stTmpPath);
    (void)dao_sb_appendf(&stTmpPath, "%s/data/x.md", stFakeRepo.pcData);
    CHECK(DAO_ERR_GATE == dao_export_check_out_path(stFakeRepo.pcData, stTmpPath.pcData, &stErr),
          "export --out rejects data/ dir inside root");
    dao_sb_clear(&stTmpPath);
    (void)dao_sb_appendf(&stTmpPath, "%s/.dao/x.md", stFakeRepo.pcData);
    CHECK(DAO_ERR_GATE == dao_export_check_out_path(stFakeRepo.pcData, stTmpPath.pcData, &stErr),
          "export --out rejects .dao/ dir inside root");
    dao_sb_clear(&stTmpPath);
    (void)dao_sb_appendf(&stTmpPath, "%s/dao_ext_app/src/report.html", acTmpBase);
    CHECK(DAO_ERR_OK == dao_export_check_out_path(stRoot.pcData, stTmpPath.pcData, &stErr),
          "W55-04 export --out allows external path containing src/");
    dao_sb_free(&stTmpPath);
    dao_sb_free(&stFakeRepo);
  }
  {
    dao_sb_st stSafe;
    dao_sb_init(&stSafe);
    (void)dao_sb_appendf(&stSafe, "%s/safe_export.html", stRoot.pcData);
    CHECK(DAO_ERR_OK == dao_export_check_out_path(stRoot.pcData, stSafe.pcData, &stErr),
          "export --out accepts clean .html path");
    dao_sb_free(&stSafe);
  }
#ifndef _WIN32
  {
    dao_sb_st stLinkDir;
    dao_sb_st stTargetTi;
    dao_sb_st stViaLink;
    dao_sb_init(&stLinkDir);
    dao_sb_init(&stTargetTi);
    dao_sb_init(&stViaLink);
    (void)dao_sb_appendf(&stLinkDir, "%s_sym_ti", stRoot.pcData);
    (void)dao_sb_appendf(&stTargetTi, "%s/ti", stRoot.pcData);
    (void)dao_sb_appendf(&stViaLink, "%s/escape.md", stLinkDir.pcData);
    (void)unlink(stLinkDir.pcData);
    if (0 == symlink(stTargetTi.pcData, stLinkDir.pcData))
    {
      CHECK(DAO_ERR_GATE == dao_export_check_out_path(stRoot.pcData, stViaLink.pcData, &stErr),
            "W55-04 export --out blocks symlink pointing into root/ti/");
      (void)unlink(stLinkDir.pcData);
    }
    dao_sb_free(&stViaLink);
    dao_sb_free(&stTargetTi);
    dao_sb_free(&stLinkDir);
  }
#endif

  dao_ctx_free(pstCtx);
  dao_actor_free(&stDir);
  dao_actor_free(&stUser);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

static void test_w55_regressions(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDir;
  dao_actor_st stPost;
  dao_config_st stDefCfg;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_sb_st stSlug;
  char acTask[64];
  char acGapUnjudged[64];
  char acGapJudgedSmall[64];
  char acGapNotWritten[64];
  char acDraft[64];
  size_t uI = 0u;

  /* W55-05: config defaults align with approve_matching=0.6 & revoke_after=2 */
  dao_config_default(&stDefCfg);
  CHECK((stDefCfg.stSession.dNocardApproveMatch > 0.59) &&
            (stDefCfg.stSession.dNocardApproveMatch < 0.61),
        "W55-05 default approve_matching == 0.6");
  CHECK(2u == stDefCfg.stSession.uNocardRevokeAfter, "W55-05 default revoke_after == 2");
  dao_config_free(&stDefCfg);

  /* W55-11: dao_slugify_id lowercases and normalizes non-[a-z0-9-] */
  dao_sb_init(&stSlug);
  dao_slugify_id("T1203-215434-Dev_Host.local", &stSlug);
  CHECK(0 == strcmp(stSlug.pcData, "t1203-215434-dev-host-local"),
        "W55-11 dao_slugify_id produces lowercase [a-z0-9-] slug");
  dao_sb_free(&stSlug);

  dao__tmp_dir("dao_w55_reg", &stRoot);
  dao__write_file(stRoot.pcData, "ti/config.toml",
                  "[cards]\npreconditions_min = 2\npreconditions_max = 6\n"
                  "checklist_min = 3\nchecklist_max = 8\n"
                  "[nocard]\napprove_matching = 0.6\nrevoke_after = 2\n"
                  "[evolve]\nheader_top = 3\nheader_listed_min = 2\nheader_select_rate = 0.2\n"
                  "big_changes_per_episode = 2\n"
                  "[approval_settings]\nuser_from_level = \"中\"\n"
                  "[[approval]]\nlayer = \"道\"\ndomain = \"*\"\naction = \"*\"\n"
                  "approver = \"按等级\"\n"
                  "[[approval]]\nlayer = \"法\"\ndomain = \"*\"\naction = \"*\"\n"
                  "approver = \"按等级\"\n"
                  "[[approval]]\nlayer = \"*\"\ndomain = \"*\"\naction = \"*\"\n"
                  "approver = \"总监\"\n");
  dao__write_file(stRoot.pcData, "yong/test-flow/config.toml", "");
  dao__write_file(stRoot.pcData, "ti/dao/public/dao-ti-only.md",
                  "---\nid: dao-ti-only\nlayer: 道\nmode: 固定\ntitle: 专属体域治理原则\n"
                  "use_when: 体域治理专用关键词量子校准\nnot_when: 不用\n"
                  "problem_types: [治理]\npreconditions:\n  - 体域条件甲\n  - 体域条件乙\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 专属体域治理原则\n\n## 执行清单\n"
                  "- [ ] 体域步骤一\n- [ ] 体域步骤二\n- [ ] 体域步骤三\n");
  dao__write_file(stRoot.pcData, "yong/test-flow/dao/public/dao-yong-main.md",
                  "---\nid: dao-yong-main\nlayer: 道\nmode: 固定\ntitle: 用域主道卡\n"
                  "use_when: 日常用域任务\nnot_when: 不用\n"
                  "problem_types: [质量]\npreconditions:\n  - 用域条件甲\n  - 用域条件乙\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 用域主道卡\n\n## 执行清单\n"
                  "- [ ] 用域步骤一\n- [ ] 用域步骤二\n- [ ] 用域步骤三\n");
  dao__write_file(stRoot.pcData, "yong/test-flow/fa/public/fa-yong-plan.md",
                  "---\nid: fa-yong-plan\nlayer: 法\nmode: 固定\ntitle: 用域制作法\n"
                  "parent: [dao-yong-main]\nuse_when: 制作\nnot_when: 不用\n"
                  "problem_types: [流程]\npreconditions:\n  - 有方案\n  - 有素材\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 用域制作法\n\n## 执行清单\n"
                  "- [ ] 确认脚本\n- [ ] 确认分工\n- [ ] 确认排期\n");
  dao__write_file(stRoot.pcData, "yong/test-flow/shu/public/shu-yong-edit.md",
                  "---\nid: shu-yong-edit\nlayer: 术\nmode: 固定\ntitle: 剪辑标准做法\n"
                  "parent: [fa-yong-plan]\nuse_when: 剪辑\nnot_when: 不用\n"
                  "problem_types: [剪辑]\npreconditions:\n  - 有粗剪\n  - 有字幕\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 剪辑标准做法\n\n## 执行清单\n"
                  "- [ ] 检查音画同步\n- [ ] 检查字幕边距\n- [ ] 检查导出码率\n");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr),
        "W55 fixture ctx open succeeds");
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·老王", DM_FALSE);
  dao__make_actor(&stPost, DAO_ROLE_POST, "剪辑·阿明", DM_FALSE);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);

  /* W55-02: substantive edit omitting episode is blocked; episode=维护 succeeds */
  CHECK(DAO_ERR_GATE ==
            dao__call(pstCtx, &stDir, "dao_draft",
                      "{\"kind\":\"改卡\",\"card\":\"shu-yong-edit\",\"change\":\"实质\","
                      "\"what\":\"省略期次实质改卡\",\"root_cause\":\"规则不全\","
                      "\"impact_pos\":\"提高稳定性\",\"impact_neg\":\"增加耗时\","
                      "\"guard\":\"质检复核\",\"observe\":\"观察两期\","
                      "\"content\":\"---\\nid: shu-yong-edit\\nlayer: 术\\nmode: 固定\\n"
                      "title: 剪辑v2\\nparent: [fa-yong-plan]\\nuse_when: 剪辑\\nnot_when: 不用\\n"
                      "problem_types: [剪辑]\\npreconditions:\\n  - 有粗剪\\n  - 有字幕\\n"
                      "lifecycle: 在用\\nversion: 1\\n---\\n# 剪辑v2\\n\\n## 执行清单\\n"
                      "- [ ] 检查音画同步\\n- [ ] 检查字幕边距\\n- [ ] 检查导出码率\\n\"}",
                      &pstJ),
        "W55-02 substantive edit without episode rejected");
  dao_json_free(pstJ);
  CHECK(DAO_ERR_OK ==
            dao__call(pstCtx, &stDir, "dao_draft",
                      "{\"kind\":\"改卡\",\"card\":\"shu-yong-edit\",\"change\":\"实质\","
                      "\"episode\":\"维护\",\"what\":\"补维护期次实质改卡\","
                      "\"root_cause\":\"规则不全\",\"impact_pos\":\"提高稳定性\","
                      "\"impact_neg\":\"增加耗时\",\"guard\":\"质检复核\",\"observe\":\"观察两期\","
                      "\"content\":\"---\\nid: shu-yong-edit\\nlayer: 术\\nmode: 固定\\n"
                      "title: 剪辑v2\\nparent: [fa-yong-plan]\\nuse_when: 剪辑\\nnot_when: 不用\\n"
                      "problem_types: [剪辑]\\npreconditions:\\n  - 有粗剪\\n  - 有字幕\\n"
                      "lifecycle: 在用\\nversion: 1\\n---\\n# 剪辑v2\\n\\n## 执行清单\\n"
                      "- [ ] 检查音画同步\\n- [ ] 检查字幕边距\\n- [ ] 检查导出码率\\n\"}",
                      &pstJ),
        "W55-02 substantive edit with episode=维护 accepted");
  dao_json_free(pstJ);

  /* W55-01: 3 scenarios for gap level floor */
  /* (a) unjudged 缺卡 on 道: omit level on dao_draft -> director dao_approve(level=小) rejected */
  CHECK(DAO_ERR_OK ==
            dao__call(pstCtx, &stPost, "dao_start_task",
                      "{\"episode\":\"ep-w55\",\"subtask\":\"缺卡测试\",\"goal\":\"测道层缺卡\","
                      "\"kind\":\"固定\"}",
                      &pstJ),
        "W55-01 start task for unjudged gap");
  (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"道\",\"goal\":\"缺道卡甲\"}", acTask);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_report_gap", stArgs.pcData, &pstJ),
        "W55-01 report unjudged 道 缺卡");
  (void)snprintf(acGapUnjudged, sizeof(acGapUnjudged), "%s", dao__jstr(pstJ, "gap"));
  dao_json_free(pstJ);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"kind\":\"新卡\",\"layer\":\"道\",\"gap\":\"%s\",\"what\":\"省略等级补道卡\","
      "\"root_cause\":\"缺道卡\",\"observe\":\"下期观察\",\"episode\":\"ep-w55\","
      "\"content\":\"---\\nid: dao-new-a\\nlayer: 道\\ntitle: 新道卡甲\\n"
      "use_when: 测试\\nnot_when: 无\\nproblem_types: [测试]\\n"
      "preconditions:\\n  - 甲\\n  - 乙\\nlifecycle: 候选\\nversion: 1\\n---\\n"
      "# 新道卡甲\\n\\n## 执行清单\\n1. 一\\n2. 二\\n3. 三\\n\"}",
      acGapUnjudged);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_draft", stArgs.pcData, &pstJ),
        "W55-01(a) draft omitting level enters await_level");
  (void)snprintf(acDraft, sizeof(acDraft), "%s", dao__jstr(pstJ, "draft"));
  dao_json_free(pstJ);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"decision\":\"定等级\",\"level\":\"小\"}",
                       acDraft);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stDir, "dao_approve", stArgs.pcData, &pstJ),
        "W55-01(a) director setting level=小 on unjudged 道 缺卡 draft rejected");
  dao_json_free(pstJ);

  /* (b) judged 缺卡等级=小 allows level=小 on dao_draft */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"道\",\"goal\":\"缺道卡乙\"}", acTask);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_report_gap", stArgs.pcData, &pstJ),
        "W55-01(b) report second 道 缺卡");
  (void)snprintf(acGapJudgedSmall, sizeof(acGapJudgedSmall), "%s", dao__jstr(pstJ, "gap"));
  dao_json_free(pstJ);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_judgments", "{\"kind\":\"缺卡等级\"}", &pstJ),
        "W55-01(b) list 缺卡等级 judgments");
  {
    const dao_json_st *pstArr = dao_json_obj_get(pstJ, "judgments");
    const char *pcJid = NULL;
    for (uI = 0u; (NULL != pstArr) && (uI < pstArr->u.stArr.uLen); uI++)
    {
      const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
      const char *pcG = dao__jstr(dao_json_obj_get(pstIt, "subject"), "gap");
      if ((NULL != pcG) && (0 == strcmp(pcG, acGapJudgedSmall)))
      {
        pcJid = dao__jstr(pstIt, "id");
      }
    }
    CHECK(NULL != pcJid, "W55-01(b) found 缺卡等级 judgment for gap");
    if (NULL != pcJid)
    {
      dao_json_st *pstResJ = NULL;
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs, "{\"judgment\":\"%s\",\"answer\":{\"level\":\"小\"},\"reason\":\"局部小补丁\"}",
          pcJid);
      CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_judge", stArgs.pcData, &pstResJ),
            "W55-01(b) director judges 缺卡等级=小");
      dao_json_free(pstResJ);
    }
  }
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"kind\":\"新卡\",\"layer\":\"道\",\"gap\":\"%s\",\"level\":\"小\","
      "\"what\":\"已判小缺卡补道卡\",\"root_cause\":\"小缺口\",\"observe\":\"下期观察\","
      "\"episode\":\"ep-w55\",\"content\":\"---\\nid: dao-new-b\\nlayer: 道\\ntitle: 新道卡乙\\n"
      "use_when: 测试\\nnot_when: 无\\nproblem_types: [测试]\\n"
      "preconditions:\\n  - 甲\\n  - 乙\\nlifecycle: 候选\\nversion: 1\\n---\\n"
      "# 新道卡乙\\n\\n## 执行清单\\n1. 一\\n2. 二\\n3. 三\\n\"}",
      acGapJudgedSmall);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_draft", stArgs.pcData, &pstJ),
        "W55-01(b) judged 缺卡等级=小 allows level=小 on draft");
  dao_json_free(pstJ);

  /* (c) non-缺卡 gap (卡里没写) imposes no medium floor */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"kind\":\"卡里没写\",\"layer\":\"道\",\"card\":\"dao-yong-main\","
      "\"goal\":\"补写一条边界说明\"}",
      acTask);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_report_gap", stArgs.pcData, &pstJ),
        "W55-01(c) report 卡里没写 gap on 道");
  (void)snprintf(acGapNotWritten, sizeof(acGapNotWritten), "%s", dao__jstr(pstJ, "gap"));
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"kind\":\"改卡\",\"card\":\"dao-yong-main\",\"change\":\"措辞\",\"gap\":\"%s\","
      "\"level\":\"小\",\"what\":\"非缺卡缺口小改\",\"episode\":\"ep-w55\","
      "\"content\":\"---\\nid: dao-yong-main\\nlayer: 道\\nmode: 固定\\ntitle: 用域主道卡\\n"
      "use_when: 日常用域任务\\nnot_when: 不用\\nproblem_types: [质量]\\n"
      "preconditions:\\n  - 用域条件甲\\n  - 用域条件乙\\nlifecycle: 在用\\nversion: 1\\n---\\n"
      "# 用域主道卡\\n\\n## 执行清单\\n- [ ] 用域步骤一\\n- [ ] 用域步骤二\\n"
      "- [ ] 用域步骤三（润色）\\n\"}",
      acGapNotWritten);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_draft", stArgs.pcData, &pstJ),
        "W55-01(c) non-缺卡 gap allows level=小 without medium floor");
  dao_json_free(pstJ);

  /* W55-06: 用域 tasks searching a 体-card keyword do not trigger 卡头不准 on 体 card */
  for (uI = 0u; uI < 3u; uI++)
  {
    char acT[64];
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-hdr-%zu\",\"subtask\":\"用域搜体词\","
                         "\"goal\":\"测跨域卡头统计\",\"kind\":\"固定\"}",
                         uI);
    (void)dao__call(pstCtx, &stPost, "dao_start_task", stArgs.pcData, &pstJ);
    (void)snprintf(acT, sizeof(acT), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"体域治理专用关键词量子校准\"}",
                         acT);
    (void)dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &pstJ);
    dao_json_free(pstJ);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"收尾\"}", acT);
    (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &pstJ);
    dao_json_free(pstJ);
  }
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue", "{\"all\":true}", &pstJ),
        "W55-06 queue all succeeds");
  {
    dao_sb_st stSer;
    dao_sb_init(&stSer);
    (void)dao_json_serialize(pstJ, DM_FALSE, &stSer);
    CHECK(NULL == strstr(stSer.pcData, "dao-ti-only"),
          "W55-06 用域 search of 体 keyword does not emit 卡头不准 for 体 card");
    dao_sb_free(&stSer);
  }
  dao_json_free(pstJ);

  /* W55-07: super-long Chinese goal truncated in queue preview remains valid UTF-8 */
  {
    dao_sb_st stLongGoal;
    dao_call_req_st stReq;
    dao_sb_init(&stLongGoal);
    for (uI = 0u; uI < 40u; uI++)
    {
      (void)dao_sb_append(&stLongGoal, "中文超长目标边界验证");
    }
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"道\",\"goal\":\"%s\"}", acTask,
                         stLongGoal.pcData);
    (void)dao__call(pstCtx, &stPost, "dao_report_gap", stArgs.pcData, &pstJ);
    dao_json_free(pstJ);
    dao_sb_free(&stLongGoal);

    memset(&stReq, 0, sizeof(stReq));
    stReq.pstCtx = pstCtx;
    stReq.pstActor = &stDir;
    stReq.pcTool = "dao_queue";
    stReq.pcArgsJson = "{}";
    dao_sb_clear(&stOut);
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stOut, &stErr), "W55-07 dao_queue summary succeeds");
    CHECK(DM_TRUE == dao_utf8_valid(stOut.pcData, stOut.uLen),
          "W55-07 dao_queue summary JSON is valid UTF-8 after Chinese truncation");
  }

  /* W55-09: huge double page / page_size clamped safely (0 UB under UBSan) */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue",
                                "{\"section\":\"drafts\",\"page\":1e30,\"page_size\":1e30}", &pstJ),
        "W55-09 dao_queue handles page=1e30 and page_size=1e30 with 0 UB");
  dao_json_free(pstJ);

  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_actor_free(&stDir);
  dao_actor_free(&stPost);
  dao_ctx_free(pstCtx);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 7. 0.2.1 进化闭环：DAO-024 include_quiet/quiet_triggers、DAO-023 强提醒与 open_problems、
 *    DAO-025 batch_draft + sync_only、DAO-026 体卡统计、共识 #7/#8 审写分离 + #19 加锁
 * ========================================================================== */

static void test_v021_evolve_closed_loop(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_ctx_st *pstTiCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDir;
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_json_st *pstJ = NULL;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  char acBatch[64];
  char acTask1[64];
  char acTask2[64];
  char acTask3[64];

  dao__tmp_dir("evo_v021", &stRoot);
  dao__write_file(stRoot.pcData, "ti/config.toml",
                  "git_commit = false\n[cards]\nchildren_error = 10\n"
                  "[score]\nprior = 70.0\nlong_unused_days = 1\n"
                  "[score.min_uses]\nshu = 2\nqi = 1\n");
  dao__write_file(stRoot.pcData, "yong/demo/config.toml", "role_order = [\"维护\", \"质检\"]\n");
  {
    const char *pcBody =
        "\n## 原则\n稳扎稳打。\n## 执行清单\n- [ ] 步骤1\n- [ ] 步骤2\n- [ ] 步骤3\n"
        "## AI 做不到的\n需人工终审。\n## 做法\n1. 按步骤执行。\n"
        "## 做到什么算好\n通过校验。\n## 为什么成立\n实践验证。\n"
        "## 什么现象说明它可能错了\n产出不符。\n## 来源与继承\n内部。\n";
    dao_sb_st stCard;
    dao_sb_init(&stCard);
    (void)dao_sb_appendf(&stCard,
                         "---\nid: dao-root\nlayer: 道\ntitle: 总原则\nparent: []\n"
                         "use_when: 通用\nnot_when: 无\nproblem_types: [质量]\n"
                         "preconditions: [明确目标, 资源齐备]\nlifecycle: 在用\nversion: 1\n---\n"
                         "# 总原则\n%s",
                         pcBody);
    dao__write_file(stRoot.pcData, "yong/demo/dao/public/dao-root.md", stCard.pcData);
    dao_sb_clear(&stCard);
    (void)dao_sb_appendf(&stCard,
                         "---\nid: fa-plan\nlayer: 法\ntitle: 制作法\nparent: [dao-root]\n"
                         "use_when: 制作\nnot_when: 无\nproblem_types: [流程]\n"
                         "preconditions: [有方案, 有素材]\nlifecycle: 在用\nversion: 1\n---\n"
                         "# 制作法\n%s",
                         pcBody);
    dao__write_file(stRoot.pcData, "yong/demo/fa/public/fa-plan.md", stCard.pcData);
    dao_sb_clear(&stCard);
    (void)dao_sb_appendf(&stCard,
                         "---\nid: shu-cut\nlayer: 术\nmode: 固定\ntitle: 剪辑术\n"
                         "parent: [fa-plan]\nuse_when: 剪辑\nnot_when: 无\nproblem_types: [节奏]\n"
                         "preconditions: [有镜头, 有音频]\nlifecycle: 在用\nversion: 1\n---\n"
                         "# 剪辑术\n%s",
                         pcBody);
    dao__write_file(stRoot.pcData, "yong/demo/shu/public/shu-cut.md", stCard.pcData);
    dao_sb_clear(&stCard);
    (void)dao_sb_appendf(&stCard,
                         "---\nid: qi-render\nlayer: 器\nmode: 固定\ntitle: 渲染器\n"
                         "parent: [shu-cut]\nuse_when: 导出\nnot_when: 草稿\nproblem_types: [渲染]\n"
                         "preconditions: [工程就绪, 磁盘充足]\nlifecycle: 在用\nversion: 1\n---\n"
                         "# 渲染器\n%s",
                         pcBody);
    dao__write_file(stRoot.pcData, "yong/demo/qi/public/qi-render.md", stCard.pcData);
    dao_sb_clear(&stCard);
    (void)dao_sb_appendf(&stCard,
                         "---\nid: dao-ti-demo\nlayer: 道\ntitle: 体道示例\nparent: []\n"
                         "use_when: 通用\nnot_when: 无\nproblem_types: [通用]\n"
                         "preconditions: [目标明确, 环境就绪]\nlifecycle: 在用\nversion: 1\n---\n"
                         "# 体道示例\n%s",
                         pcBody);
    dao__write_file(stRoot.pcData, "ti/dao/public/dao-ti-demo.md", stCard.pcData);
    dao_sb_free(&stCard);
  }
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·v21", DM_FALSE);
  dao__make_actor(&stPost, DAO_ROLE_POST, "维护·v21", DM_FALSE);
  dao__make_actor(&stQc, DAO_ROLE_QC, "质检·v21", DM_FALSE);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/out_v21.txt", stRoot.pcData);
  dao__write_file(stRoot.pcData, "out_v21.txt", "v21 artifact");

  /* 1. DAO-024: 制造静默触发（「上层改了」written on fa-plan）并用 include_quiet=true / quiet_triggers 查出 */
  dao__append_raw_ev(stRoot.pcData, dao_plat_now_ms() - 5000, "written", NULL,
                     "{\"draft\":\"D-UP\",\"card\":\"fa-plan\",\"path\":\"fa-plan.md\","
                     "\"from_version\":1,\"to_version\":2,\"change\":\"实质\"}");

  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr),
        "v021 evo open demo ctx ok");
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue",
                                "{\"section\":\"triggers\",\"include_quiet\":true}", &pstJ),
        "DAO-024 queue section=triggers include_quiet=true ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstJ, "items");
    const dao_json_st *pstTot = dao_json_obj_get(pstJ, "total");
    CHECK((NULL != pstTot) && (pstTot->u.i64Val >= 1) && (NULL != pstItems) &&
              (pstItems->u.stArr.uLen >= 1u),
          "DAO-024 queue include_quiet=true returns non-zero quiet trigger items");
    dao_json_free(pstJ);
  }
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue",
                                "{\"section\":\"quiet_triggers\"}", &pstJ),
        "DAO-024 queue section=quiet_triggers ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstJ, "items");
    CHECK((NULL != pstItems) && (pstItems->u.stArr.uLen >= 1u),
          "DAO-024 section=quiet_triggers returns quiet items directly");
    dao_json_free(pstJ);
  }

  /* 2. DAO-023: 同卡反复「没照卡做」-> review 返 reattribution_required, select 亮 [CARD_HARD_TO_FOLLOW] */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_start_task",
                                "{\"episode\":\"ep-o1\",\"subtask\":\"s1\","
                                "\"goal\":\"测试反复没照卡做1\",\"kind\":\"固定\"}",
                                &pstJ),
        "DAO-023 start T1 ok");
  (void)snprintf(acTask1, sizeof(acTask1), "%s", dao__jstr(pstJ, "task"));
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\",\"qi-render\"],"
      "\"preconditions\":[1,2]}",
      acTask1);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &pstJ),
        "DAO-023 T1 select_chain ok");
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}", acTask1,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &pstJ),
        "DAO-023 T1 finish ok");
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"退回\",\"note\":\"未按渲染步骤核对\","
      "\"problem\":{\"phenomenon\":\"渲染漏核对帧率\",\"reason\":\"没照卡做\",\"card\":\"qi-render\"}}",
      acTask1);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstJ),
        "DAO-023 first off-script review ok");
  dao_json_free(pstJ);

  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_start_task",
                                "{\"episode\":\"ep-o2\",\"subtask\":\"s1\","
                                "\"goal\":\"测试反复没照卡做2\",\"kind\":\"固定\"}",
                                &pstJ),
        "DAO-023 start T2 ok");
  (void)snprintf(acTask2, sizeof(acTask2), "%s", dao__jstr(pstJ, "task"));
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\",\"qi-render\"],"
      "\"preconditions\":[1,2]}",
      acTask2);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &pstJ),
        "DAO-023 T2 select_chain ok");
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}", acTask2,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &pstJ),
        "DAO-023 T2 finish ok");
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"退回\",\"note\":\"再次未按渲染步骤核对\","
      "\"problem\":{\"phenomenon\":\"渲染再次漏核对帧率\",\"reason\":\"没照卡做\",\"card\":\"qi-render\"}}",
      acTask2);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstJ),
        "DAO-023 second off-script review ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstRe = dao_json_obj_get(pstJ, "reattribution_required");
    CHECK((NULL != pstRe) && (DM_TRUE == pstRe->u.bVal),
          "DAO-023 repeat off-script review sets reattribution_required=true");
    dao_json_free(pstJ);
  }
  /* 第三次选中 qi-render 时 select 必须亮 [CARD_HARD_TO_FOLLOW] */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_start_task",
                                "{\"episode\":\"ep-o3\",\"subtask\":\"s1\","
                                "\"goal\":\"测试select强警告\",\"kind\":\"固定\"}",
                                &pstJ),
        "DAO-023 start T3 ok");
  (void)snprintf(acTask3, sizeof(acTask3), "%s", dao__jstr(pstJ, "task"));
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\"],\"preconditions\":[1,2]}",
      acTask3);
  (void)dao__call(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"qi-render\",\"preconditions\":[1,2]}", acTask3);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ),
        "DAO-023 T3 select qi-render ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstW = dao_json_obj_get(pstJ, "warnings");
    CHECK((NULL != pstW) && (DAO_JSON_ARR == pstW->eType) && (pstW->u.stArr.uLen >= 1u) &&
              (NULL != strstr(pstW->u.stArr.ppstItems[0]->u.pcStr, "CARD_HARD_TO_FOLLOW")),
          "DAO-023 dao_select emits [CARD_HARD_TO_FOLLOW] warning on repeat off-script card");
    dao_json_free(pstJ);
  }

  /* 3. DAO-025 + 共识 #7/#8 + 共识 #19: batch_draft -> approve(review_ref) -> lock 拦截 -> unlock -> 维护岗 write(sync_only) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"id\":\"qi-render\",\"task\":\"%s\"}", acTask3);
  (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_batch_draft",
                                "{\"files\":[\"yong/demo/qi/public/qi-render.md\"],"
                                "\"what\":\"打包补账升级\",\"change\":\"实质\",\"level\":\"中\"}",
                                &pstJ),
        "DAO-025 dao_batch_draft creates B... draft ok");
  (void)snprintf(acBatch, sizeof(acBatch), "%s", dao__jstr(pstJ, "draft"));
  CHECK('B' == acBatch[0], "DAO-025 batch draft id starts with B");
  dao_json_free(pstJ);

  /* 共识 #7: 缺 review_ref 审批实质打包草稿必须被拦 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"decision\":\"批准\"}", acBatch);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stDir, "dao_approve", stArgs.pcData, NULL),
        "Consensus #7 approve batch/substantive draft without review_ref rejected");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"draft\":\"%s\",\"decision\":\"批准\",\"review_ref\":\"qc-wave1-pass\"}",
                       acBatch);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_approve", stArgs.pcData, &pstJ),
        "Consensus #7 approve batch draft with review_ref succeeds");
  dao_json_free(pstJ);

  /* 共识 #19 + DAO-068: 加锁后 dao_write 与公有包 batch_draft 均被 FRAMEWORK_LOCKED 硬拦 */
  CHECK(DAO_ERR_OK == dao_lock_set(stRoot.pcData, "owner", "freeze", &stErr), "lock set ok");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"sync_only\":true}", acBatch);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stPost, "dao_write", stArgs.pcData, NULL),
        "Consensus #19 lock hard-blocks dao_write");
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stPost, "dao_batch_draft",
                                  "{\"files\":[\"yong/demo/qi/public/qi-render.md\"],"
                                  "\"what\":\"加锁期公有卡打包应被拦\",\"change\":\"措辞\"}",
                                  &pstJ),
        "DAO-068 lock hard-blocks public batch_draft (only private pack allowed)");
  dao_json_free(pstJ);
  pstJ = NULL;
  CHECK(DAO_ERR_OK == dao_lock_unlock(stRoot.pcData, "owner", "resume", &stErr), "unlock ok");

  /* 共识 #8: 维护岗（非审批人）持已批凭证执行 dao_write sync_only=true -> 双签名落盘 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"sync_only\":true}", acBatch);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_write", stArgs.pcData, &pstJ),
        "DAO-025 + Consensus #8 post executes sync_only batch write with approved draft");
  if (NULL != pstJ)
  {
    CHECK((NULL != dao_json_obj_get(pstJ, "written_by")) &&
              (NULL != dao_json_obj_get(pstJ, "approved_by")),
          "Consensus #8 dao_write returns written_by & approved_by dual signature");
    dao_json_free(pstJ);
  }

  /* 4. DAO-026: --flow ti 独立体账本 + report kind=体卡统计 跨流归集 */
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTiCtx, &stErr),
        "DAO-026 open --flow ti context ok");
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_report", "{\"kind\":\"体卡统计\"}", &pstJ),
        "DAO-026 report kind=体卡统计 ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstCnt = dao_json_obj_get(pstJ, "ti_cards_count");
    CHECK((NULL != pstCnt) && (pstCnt->u.i64Val >= 1) && (NULL != dao_json_obj_get(pstJ, "rows")),
          "DAO-026 体卡统计 report includes ti_cards_count >= 1 and rows");
    dao_json_free(pstJ);
  }

  /* 5. Bug #1 回归：真实 git init + commit 改卡 -> batch_draft(from_git=HEAD~1) -> approve -> write(sync_only) */
  {
    const char *apcInit[3] = {"git", "init", NULL};
    const char *apcAdd[4] = {"git", "add", ".", NULL};
    const char *apcCi1[9] = {"git", "-c", "user.name=t", "-c", "user.email=t@t",
                             "commit", "-m", "base", NULL};
    const char *apcCi2[9] = {"git", "-c", "user.name=t", "-c", "user.email=t@t",
                             "commit", "-m", "update qi-render", NULL};
    dao_sb_st stGitOut;
    char acGitBatch[64];

    CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcInit, &stGitOut),
          "Bug#1 git init for from_git regression ok");
    dao_sb_free(&stGitOut);
    CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcAdd, &stGitOut),
          "Bug#1 git add base ok");
    dao_sb_free(&stGitOut);
    CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcCi1, &stGitOut),
          "Bug#1 git commit base ok");
    dao_sb_free(&stGitOut);

    /* 修改一张 .md 卡片并提交第二次 commit */
    dao__write_file(
        stRoot.pcData, "yong/demo/qi/public/qi-render.md",
        "---\nid: qi-render\nlayer: 器\nmode: 固定\ntitle: 渲染器v2\n"
        "parent: [shu-cut]\nuse_when: 导出\nnot_when: 草稿\nproblem_types: [渲染]\n"
        "preconditions: [工程就绪, 磁盘充足]\nlifecycle: 在用\nversion: 2\n---\n"
        "# 渲染器v2\n\n## 原则\n稳扎稳打。\n## 执行清单\n- [ ] 步骤1\n- [ ] 步骤2\n- [ ] 步骤3\n"
        "## AI 做不到的\n需人工终审。\n## 做法\n1. 按步骤执行。\n"
        "## 做到什么算好\n通过校验。\n## 为什么成立\n实践验证。\n"
        "## 什么现象说明它可能错了\n产出不符。\n## 来源与继承\n内部。\n");
    CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcAdd, &stGitOut),
          "Bug#1 git add modified card ok");
    dao_sb_free(&stGitOut);
    CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcCi2, &stGitOut),
          "Bug#1 git commit modified card ok");
    dao_sb_free(&stGitOut);

    {
      char acTmpBase[512];
      size_t uTmpSz = sizeof(acTmpBase);
      dao_sb_st stNoExist;
      dao_sb_st stOptArgs;

      if (0 != dm_os_tmpdir(acTmpBase, &uTmpSz))
      {
        (void)snprintf(acTmpBase, sizeof(acTmpBase), ".");
      }
      dao_path_norm_slashes(acTmpBase);
      dao_sb_init(&stNoExist);
      dao_sb_init(&stOptArgs);
      (void)dao_sb_appendf(&stNoExist, "%s/dao_should_not_exist", acTmpBase);
      (void)dao_plat_remove_file(stNoExist.pcData);
      (void)dao_sb_appendf(&stOptArgs,
                           "{\"from_git\":\"--output=%s\","
                           "\"what\":\"防选项注入\",\"root_cause\":\"安全回归\"}",
                           stNoExist.pcData);
      CHECK(DAO_ERR_ARGS ==
                dao__call(pstCtx, &stPost, "dao_batch_draft", stOptArgs.pcData, &pstJ),
            "Major#1 from_git starting with '-' is rejected with DAO_ERR_ARGS");
      dao_json_free(pstJ);
      CHECK(DM_FALSE == dao_plat_path_exists(stNoExist.pcData),
            "Major#1 rejected from_git=--output=... does not create file");
      dao_sb_free(&stOptArgs);
      dao_sb_free(&stNoExist);
    }
    CHECK(DAO_ERR_ARGS ==
              dao__call(pstCtx, &stPost, "dao_batch_draft",
                        "{\"from_git\":\"HEAD..main\",\"what\":\"防范围注入\","
                        "\"root_cause\":\"安全回归\"}",
                        &pstJ),
          "Major#1 from_git containing '..' is rejected with DAO_ERR_ARGS");
    dao_json_free(pstJ);

    CHECK(DAO_ERR_OK ==
              dao__call(pstCtx, &stPost, "dao_batch_draft",
                        "{\"from_git\":\"HEAD~1\",\"what\":\"真实git变更打包\","
                        "\"root_cause\":\"升级渲染标准\",\"level\":\"中\",\"episode\":\"dao-021\"}",
                        &pstJ),
          "Bug#1 dao_batch_draft from_git=HEAD~1 collects .md diff and succeeds");
    acGitBatch[0] = '\0';
    if (NULL != pstJ)
    {
      const dao_json_st *pstFiles = dao_json_obj_get(pstJ, "files");
      const dao_json_st *pstCards = dao_json_obj_get(pstJ, "cards");
      (void)snprintf(acGitBatch, sizeof(acGitBatch), "%s", dao__jstr(pstJ, "draft"));
      CHECK(('B' == acGitBatch[0]) &&
                (DM_TRUE == dao__jarr_has_str(pstFiles, "yong/demo/qi/public/qi-render.md")) &&
                (DM_TRUE == dao__jarr_has_str(pstCards, "qi-render")),
            "Bug#1 from_git=HEAD~1 captures yong/demo/qi/public/qi-render.md and card qi-render");
      dao_json_free(pstJ);
    }
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"draft\":\"%s\",\"decision\":\"批准\",\"review_ref\":\"qc-git-01\"}",
                         acGitBatch);
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_approve", stArgs.pcData, &pstJ),
          "Bug#1 approve from_git batch draft ok");
    dao_json_free(pstJ);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"sync_only\":true}", acGitBatch);
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_write", stArgs.pcData, &pstJ),
          "Bug#1 post sync_only write after from_git batch_draft succeeds");
    dao_json_free(pstJ);

    /* 实跑瑕疵回归：同一提交中同时修改 1 张卡并 git rm 删掉 1 张旧卡 -> --diff-filter=ACMR 跳过已删文件 */
    {
      const char *apcCiAddOld[9] = {"git", "-c", "user.name=t", "-c", "user.email=t@t",
                                    "commit", "-m", "add old card", NULL};
      const char *apcRmOld[4] = {"git", "rm", "yong/demo/qi/public/qi-old.md", NULL};
      const char *apcCiModRm[9] = {"git", "-c", "user.name=t", "-c", "user.email=t@t",
                                   "commit", "-m", "modify qi-render and rm qi-old", NULL};
      char acDelBatch[64];

      dao__write_file(
          stRoot.pcData, "yong/demo/qi/public/qi-old.md",
          "---\nid: qi-old\nlayer: 器\nmode: 固定\ntitle: 待删旧卡\n"
          "parent: [shu-cut]\nuse_when: 旧场景\nnot_when: 新场景\nproblem_types: [渲染]\n"
          "preconditions: [环境就绪]\nlifecycle: 在用\nversion: 1\n---\n"
          "# 待删旧卡\n\n## 执行清单\n- [ ] 旧步骤\n");
      CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcAdd, &stGitOut),
            "ACMR git add qi-old ok");
      dao_sb_free(&stGitOut);
      CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcCiAddOld, &stGitOut),
            "ACMR git commit qi-old ok");
      dao_sb_free(&stGitOut);

      dao__write_file(
          stRoot.pcData, "yong/demo/qi/public/qi-render.md",
          "---\nid: qi-render\nlayer: 器\nmode: 固定\ntitle: 渲染器v3\n"
          "parent: [shu-cut]\nuse_when: 导出\nnot_when: 草稿\nproblem_types: [渲染]\n"
          "preconditions: [工程就绪, 磁盘充足]\nlifecycle: 在用\nversion: 3\n---\n"
          "# 渲染器v3\n\n## 原则\n稳扎稳打。\n## 执行清单\n- [ ] 步骤1\n- [ ] 步骤2\n- [ ] 步骤3\n"
          "## AI 做不到的\n需人工终审。\n## 做法\n1. 按步骤执行。\n"
          "## 做到什么算好\n通过校验。\n## 为什么成立\n实践验证。\n"
          "## 什么现象说明它可能错了\n产出不符。\n## 来源与继承\n内部。\n");
      CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcRmOld, &stGitOut),
            "ACMR git rm qi-old ok");
      dao_sb_free(&stGitOut);
      CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcAdd, &stGitOut),
            "ACMR git add modified qi-render ok");
      dao_sb_free(&stGitOut);
      CHECK(DM_TRUE == dao__run_cmd_out(stRoot.pcData, apcCiModRm, &stGitOut),
            "ACMR git commit modify+rm ok");
      dao_sb_free(&stGitOut);

      CHECK(DAO_ERR_OK ==
                dao__call(pstCtx, &stPost, "dao_batch_draft",
                          "{\"from_git\":\"HEAD~1\",\"what\":\"改卡并删除旧卡打包\","
                          "\"root_cause\":\"清理废弃旧卡\",\"level\":\"中\",\"episode\":\"dao-021\"}",
                          &pstJ),
            "ACMR batch_draft from_git=HEAD~1 succeeds when commit also deletes a card");
      acDelBatch[0] = '\0';
      if (NULL != pstJ)
      {
        const dao_json_st *pstFiles = dao_json_obj_get(pstJ, "files");
        (void)snprintf(acDelBatch, sizeof(acDelBatch), "%s", dao__jstr(pstJ, "draft"));
        CHECK(('B' == acDelBatch[0]) &&
                  (DM_TRUE == dao__jarr_has_str(pstFiles, "yong/demo/qi/public/qi-render.md")) &&
                  (DM_FALSE == dao__jarr_has_str(pstFiles, "yong/demo/qi/public/qi-old.md")),
              "ACMR batch_draft includes modified card and excludes deleted card");
        dao_json_free(pstJ);
      }
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"draft\":\"%s\",\"decision\":\"批准\",\"review_ref\":\"qc-acmr-01\"}",
                           acDelBatch);
      CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_approve", stArgs.pcData, &pstJ),
            "ACMR approve batch draft succeeds");
      dao_json_free(pstJ);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"sync_only\":true}", acDelBatch);
      CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_write", stArgs.pcData, &pstJ),
            "ACMR sync_only write succeeds without batch file missing on disk");
      dao_json_free(pstJ);
    }
  }
  dao_ctx_free(pstTiCtx);
  dao_ctx_free(pstCtx);
  dao_sb_free(&stArt);
  dao_sb_free(&stArgs);
  dao_actor_free(&stQc);
  dao_actor_free(&stPost);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 8. DAO-050 (G1): dao_draft confounded 防混杂门禁 + evidence_moment 轨迹举证落账
 * ========================================================================== */

static void test_dao050_g1_confounded_and_evidence_moment(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDir;
  dao_json_st *pstJ = NULL;
  dao_sb_st stArgs;
  char acDraftId[64];

  dao__tmp_dir("dao050_g1", &stRoot);
  dao__seed_base_repo(stRoot.pcData, NULL);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·g1", DM_FALSE);
  dao_sb_init(&stArgs);
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr),
        "G1 open temp repo ok");

  /* 1. 非法 attribution_clarity 值 -> DAO_ERR_ARGS */
  CHECK(DAO_ERR_ARGS ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"dao-root\",\"change\":\"措辞\","
                "\"what\":\"非法归因清晰度\",\"attribution_clarity\":\"ambiguous\","
                "\"content\":\"---\\nid: dao-root\\nlayer: 道\\nmode: 固定\\ntitle: 总原则2\\n"
                "use_when: 通用\\nnot_when: 无\\nproblem_types: [质量]\\n"
                "preconditions:\\n  - 明确目标\\n  - 资源齐备\\nlifecycle: 在用\\nversion: 1\\n---\\n"
                "# 总原则2\\n\\n## 执行清单\\n- [ ] 核对目标\\n- [ ] 核对底线\\n- [ ] 核对规范\\n\"}",
                NULL),
        "G1 invalid attribution_clarity rejected with DAO_ERR_ARGS");

  /* 2. confounded 改道卡 -> 硬拦截 DAO_ERR_CONFLICT */
  CHECK(DAO_ERR_CONFLICT ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"dao-root\",\"change\":\"措辞\","
                "\"what\":\"混杂改道卡\",\"attribution_clarity\":\"confounded\","
                "\"evidence_moment\":\"T-01#step3\",\"content\":\"---\\nid: dao-root\\n"
                "layer: 道\\nmode: 固定\\ntitle: 总原则-混杂\\nuse_when: 通用\\nnot_when: 无\\n"
                "problem_types: [质量]\\npreconditions:\\n  - 明确目标\\n  - 资源齐备\\n"
                "lifecycle: 在用\\nversion: 1\\n---\\n# 总原则-混杂\\n\\n## 执行清单\\n"
                "- [ ] 核对目标\\n- [ ] 核对底线\\n- [ ] 核对规范\\n\"}",
                NULL),
        "G1 confounded edit on 道 card hard-blocked with DAO_ERR_CONFLICT");

  /* 3. confounded 改法卡 -> 硬拦截 DAO_ERR_CONFLICT */
  CHECK(DAO_ERR_CONFLICT ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"fa-plan\",\"change\":\"措辞\","
                "\"what\":\"混杂改法卡\",\"attribution_clarity\":\"confounded\","
                "\"content\":\"---\\nid: fa-plan\\nlayer: 法\\nmode: 固定\\ntitle: 制作法-混杂\\n"
                "parent: [dao-root]\\nuse_when: 制作\\nnot_when: 无\\nproblem_types: [流程]\\n"
                "preconditions:\\n  - 有方案\\n  - 有素材\\nlifecycle: 在用\\nversion: 1\\n---\\n"
                "# 制作法-混杂\\n\\n## 执行清单\\n- [ ] 检查流程\\n- [ ] 检查分工\\n- [ ] 检查交付\\n\"}",
                NULL),
        "G1 confounded edit on 法 card hard-blocked with DAO_ERR_CONFLICT");

  /* 4. confounded 新建道卡（未显式传 layer，仅在 markdown frontmatter 写 layer: 道）-> 硬拦截 */
  CHECK(DAO_ERR_CONFLICT ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"新卡\",\"what\":\"混杂新建道卡\",\"root_cause\":\"rc\","
                "\"observe\":\"obs\",\"attribution_clarity\":\"confounded\","
                "\"content\":\"---\\nid: dao-conf-new\\nlayer: 道\\nmode: 固定\\ntitle: 新混杂道\\n"
                "use_when: 通用\\nnot_when: 无\\nproblem_types: [质量]\\n"
                "preconditions:\\n  - 条件1\\n  - 条件2\\nlifecycle: 候选\\nversion: 1\\n---\\n"
                "# 新混杂道\\n\\n## 原则\\na\\n## 执行清单\\n1. a\\n2. b\\n3. c\\n"
                "## AI 做不到的\\na\\n## 做法\\na\\n## 做到什么算好\\na\\n## 为什么成立\\na\\n"
                "## 什么现象说明它可能错了\\na\\n## 来源与继承\\na\\n\"}",
                NULL),
        "G1 confounded new 道 card (layer in frontmatter) hard-blocked with DAO_ERR_CONFLICT");

  /* 5. confounded 改器卡（非道/法层）-> 允许落盘并原样保留字段 */
  CHECK(DAO_ERR_OK ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"措辞\","
                "\"what\":\"器卡带混杂标记可先记观察\",\"attribution_clarity\":\"confounded\","
                "\"evidence_moment\":\"T-02#step9\","
                "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器-观察\\n"
                "parent: [shu-cut]\\nuse_when: 导出视频\\nnot_when: 草稿\\nproblem_types: [渲染]\\n"
                "preconditions:\\n  - 工程就绪\\n  - 磁盘充足\\nlifecycle: 在用\\nversion: 1\\n---\\n"
                "# 渲染器-观察\\n\\n## 执行清单\\n- [ ] 核对帧率\\n- [ ] 核对码率\\n- [ ] 核对分辨率\\n\"}",
                &pstJ),
        "G1 confounded edit on 器 card is allowed");
  dao_json_free(pstJ);

  /* 6. isolated + evidence_moment 改道卡 -> 正常落账且 dao_drafts 查回原样保留 */
  CHECK(DAO_ERR_OK ==
            dao__call(
                pstCtx, &stDir, "dao_draft",
                "{\"kind\":\"改卡\",\"card\":\"dao-root\",\"change\":\"措辞\","
                "\"what\":\"单变量归因改道卡\",\"attribution_clarity\":\"isolated\","
                "\"evidence_moment\":\"T-09#step4(review=R-09)\","
                "\"content\":\"---\\nid: dao-root\\nlayer: 道\\nmode: 固定\\ntitle: 总原则-单变量\\n"
                "use_when: 通用\\nnot_when: 无\\nproblem_types: [质量]\\n"
                "preconditions:\\n  - 明确目标\\n  - 资源齐备\\nlifecycle: 在用\\nversion: 1\\n---\\n"
                "# 总原则-单变量\\n\\n## 执行清单\\n- [ ] 核对目标\\n- [ ] 核对底线\\n- [ ] 核对规范\\n\"}",
                &pstJ),
        "G1 isolated + evidence_moment edit on 道 card succeeds");
  acDraftId[0] = '\0';
  if (NULL != pstJ)
  {
    const char *pcId = dao__jstr(pstJ, "draft");
    CHECK((NULL != pcId) && ('D' == pcId[0]), "G1 returns valid draft id");
    if (NULL != pcId)
    {
      (void)snprintf(acDraftId, sizeof(acDraftId), "%s", pcId);
    }
    CHECK((NULL != dao__jstr(pstJ, "attribution_clarity")) &&
              (0 == strcmp(dao__jstr(pstJ, "attribution_clarity"), "isolated")),
          "G1 draft output echoes attribution_clarity=isolated");
    CHECK((NULL != dao__jstr(pstJ, "evidence_moment")) &&
              (0 == strcmp(dao__jstr(pstJ, "evidence_moment"), "T-09#step4(review=R-09)")),
          "G1 draft output echoes evidence_moment verbatim");
    dao_json_free(pstJ);
  }
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\"}", acDraftId);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_drafts", stArgs.pcData, &pstJ),
        "G1 dao_drafts fetches recorded draft ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstFields = dao_json_obj_get(pstJ, "fields");
    CHECK((NULL != dao__jstr(pstJ, "attribution_clarity")) &&
              (0 == strcmp(dao__jstr(pstJ, "attribution_clarity"), "isolated")),
          "G1 persisted draft preserves top-level attribution_clarity");
    CHECK((NULL != dao__jstr(pstJ, "evidence_moment")) &&
              (0 == strcmp(dao__jstr(pstJ, "evidence_moment"), "T-09#step4(review=R-09)")),
          "G1 persisted draft preserves top-level evidence_moment");
    CHECK((NULL != dao__jstr(pstFields, "attribution_clarity")) &&
              (0 == strcmp(dao__jstr(pstFields, "attribution_clarity"), "isolated")),
          "G1 persisted draft fields preserves attribution_clarity");
    CHECK((NULL != dao__jstr(pstFields, "evidence_moment")) &&
              (0 == strcmp(dao__jstr(pstFields, "evidence_moment"), "T-09#step4(review=R-09)")),
          "G1 persisted draft fields preserves evidence_moment");
    dao_json_free(pstJ);
  }

  dao_sb_free(&stArgs);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* DAO-052 锁 1（TC-05 / TC-06 / R-1）：前置 dao_view 拦截 + v5 真实 8 节校验 + 用户豁免 */
static void test_dao052_lock1_draft_guards(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stPost;
  dao_actor_st stUser;
  dao_call_req_st stReq;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acTask[64];
  dao_err_code_et eRc = DAO_ERR_OK;
  static const char s_acFullCard[] =
      "---\\nid: shu-ti-target\\nlayer: 术\\nmode: 固定\\ntitle: 目标术卡\\n"
      "parent: [fa-ti-revise]\\nuse_when: 修订\\nnot_when: 无\\nproblem_types: [校验]\\n"
      "preconditions: [条件1, 条件2]\\nlifecycle: 在用\\nversion: 1\\n---\\n"
      "# 目标术卡\\n\\n## 原则\\n稳健升级。\\n## 执行清单\\n- [ ] 核对1\\n- [ ] 核对2\\n- [ ] 核对3\\n"
      "## AI 做不到的\\n人工终审。\\n## 做法\\n1. 按步执行。\\n"
      "## 做到什么算好\\n全绿。\\n## 为什么成立\\n实证。\\n"
      "## 什么现象说明它可能错了\\n报错。\\n## 来源与继承\\n内部。\\n";
  static const char s_acIncompleteCard[] =
      "---\\nid: shu-ti-target\\nlayer: 术\\nmode: 固定\\ntitle: 残缺术卡\\n"
      "parent: [fa-ti-revise]\\nuse_when: 修订\\nnot_when: 无\\nproblem_types: [校验]\\n"
      "preconditions: [条件1, 条件2]\\nlifecycle: 在用\\nversion: 1\\n---\\n"
      "# 残缺术卡\\n\\n## 原则\\n稳健。\\n## 执行清单\\n- [ ] 核对1\\n"
      "## 做法\\n1. 少写了4节。\\n## 做到什么算好\\n残缺。\\n";
  static const char s_acBadOrderCard[] =
      "---\\nid: shu-ti-target\\nlayer: 术\\nmode: 固定\\ntitle: 乱序术卡\\n"
      "parent: [fa-ti-revise]\\nuse_when: 修订\\nnot_when: 无\\nproblem_types: [校验]\\n"
      "preconditions: [条件1, 条件2]\\nlifecycle: 在用\\nversion: 1\\n---\\n"
      "# 乱序术卡\\n\\n## 做法\\n1. 颠倒顺序。\\n## 原则\\n稳健。\\n"
      "## 执行清单\\n- [ ] 核对1\\n## AI 做不到的\\n人工。\\n"
      "## 做到什么算好\\n全绿。\\n## 为什么成立\\n实证。\\n"
      "## 什么现象说明它可能错了\\n报错。\\n## 来源与继承\\n内部。\\n";

  dao__tmp_dir("dao052_l1", &stRoot);
  dao__write_file(stRoot.pcData, "ti/config.toml",
                  "[storage]\ngit_commit = false\n[cards]\nwarn_bytes = 10240\n");
  dao__write_file(stRoot.pcData, "yong/demo/config.toml", "[cards]\nwarn_bytes = 10240\n");
  dao__write_file(stRoot.pcData, "ti/dao/public/dao-ti-01.md",
                  "---\nid: dao-ti-01\nlayer: 道\nmode: 固定\ntitle: 体道\nparent: []\n"
                  "use_when: 总纲\nnot_when: 无\nproblem_types: [总纲]\n"
                  "preconditions: [p1, p2]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 体道\n\n## 原则\n稳。\n## 执行清单\n- [ ] a\n- [ ] b\n- [ ] c\n"
                  "## AI 做不到的\n人工。\n## 做法\n1. 做。\n## 做到什么算好\n好。\n"
                  "## 为什么成立\n验。\n## 什么现象说明它可能错了\n错。\n## 来源与继承\n内。\n");
  dao__write_file(stRoot.pcData, "ti/fa/public/fa-ti-revise.md",
                  "---\nid: fa-ti-revise\nlayer: 法\nmode: 固定\ntitle: 改卡规矩\n"
                  "parent: [dao-ti-01]\nuse_when: 改卡\nnot_when: 无\nproblem_types: [改卡]\n"
                  "preconditions: [p1, p2]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 改卡规矩\n\n## 原则\n稳。\n## 执行清单\n- [ ] a\n- [ ] b\n- [ ] c\n"
                  "## AI 做不到的\n人工。\n## 做法\n1. 做。\n## 做到什么算好\n好。\n"
                  "## 为什么成立\n验。\n## 什么现象说明它可能错了\n错。\n## 来源与继承\n内。\n");
  dao__write_file(stRoot.pcData, "ti/shu/public/shu-ti-target.md",
                  "---\nid: shu-ti-target\nlayer: 术\nmode: 固定\ntitle: 目标术卡\n"
                  "parent: [fa-ti-revise]\nuse_when: 修订\nnot_when: 无\nproblem_types: [校验]\n"
                  "preconditions: [条件1, 条件2]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 目标术卡\n\n## 原则\n稳健。\n## 执行清单\n- [ ] 核对1\n- [ ] 核对2\n- [ ] 核对3\n"
                  "## AI 做不到的\n人工终审。\n## 做法\n1. 按步执行。\n"
                  "## 做到什么算好\n全绿。\n## 为什么成立\n实证。\n"
                  "## 什么现象说明它可能错了\n报错。\n## 来源与继承\n内部。\n");

  dao__make_actor(&stPost, DAO_ROLE_POST, "实施·l1", DM_FALSE);
  dao__make_actor(&stUser, DAO_ROLE_USER, "用户", DM_TRUE);
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr),
        "DAO-052 L1 open ctx ok");
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);

  /* 开单但不看卡 */
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_start_task",
                                "{\"episode\":\"e52\",\"subtask\":\"改卡\",\"goal\":\"锁1测试\","
                                "\"kind\":\"固定\"}",
                                &pstJ),
        "DAO-052 L1 start task ok");
  acTask[0] = '\0';
  if (NULL != pstJ)
  {
    (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
  }

  /* TC-05a: 未调 dao_view，显式传 from_task 提 dao_draft -> DRAFT_PREREQ_VIEW_REQUIRED */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"kind\":\"改卡\",\"card\":\"shu-ti-target\",\"from_task\":\"%s\","
                       "\"what\":\"未看卡尝试改卡\",\"change\":\"措辞\",\"content\":\"%s\"}",
                       acTask, s_acFullCard);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = &stPost;
  stReq.pcTool = "dao_draft";
  stReq.pcArgsJson = stArgs.pcData;
  dao_err_clear(&stErr);
  eRc = dao_call(&stReq, &stOut, &stErr);
  CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "DRAFT_PREREQ_VIEW_REQUIRED")),
        "TC-05 dao_draft with from_task without dao_view rejected with DRAFT_PREREQ_VIEW_REQUIRED");

  /* TC-05b: 不传 from_task 但当前 actor 持有活跃任务 -> 同样被 DRAFT_PREREQ_VIEW_REQUIRED 拦 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"kind\":\"改卡\",\"card\":\"shu-ti-target\","
                       "\"what\":\"隐式活跃任务未看卡\",\"change\":\"措辞\",\"content\":\"%s\"}",
                       s_acFullCard);
  stReq.pcArgsJson = stArgs.pcData;
  dao_err_clear(&stErr);
  eRc = dao_call(&stReq, &stOut, &stErr);
  CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "DRAFT_PREREQ_VIEW_REQUIRED")),
        "TC-05 dao_draft implicit active task without dao_view rejected");

  /* TC-05c: dao_batch_draft 传 from_task 未看卡 -> DRAFT_PREREQ_VIEW_REQUIRED */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"files\":[\"ti/shu/public/shu-ti-target.md\"],\"from_task\":\"%s\","
                       "\"what\":\"未看卡打包草稿\"}",
                       acTask);
  stReq.pcTool = "dao_batch_draft";
  stReq.pcArgsJson = stArgs.pcData;
  dao_err_clear(&stErr);
  eRc = dao_call(&stReq, &stOut, &stErr);
  CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "DRAFT_PREREQ_VIEW_REQUIRED")),
        "TC-05 dao_batch_draft without dao_view rejected with DRAFT_PREREQ_VIEW_REQUIRED");

  /* 用户角色豁免（无须先看卡） */
  stReq.pstActor = &stUser;
  dao_err_clear(&stErr);
  eRc = dao_call(&stReq, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "TC-05 user role exempt from DRAFT_PREREQ_VIEW_REQUIRED");

  /* TC-06: 先 dao_view fa-ti-revise -> 残缺 4 节卡被 DRAFT_MISSING_SECTIONS 拦截；乱序被拦截；完整 8 节放行 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"id\":\"fa-ti-revise\",\"task\":\"%s\"}", acTask);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &pstJ),
        "TC-06 dao_view fa-ti-revise ok");
  dao_json_free(pstJ);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"kind\":\"改卡\",\"card\":\"shu-ti-target\",\"from_task\":\"%s\","
                       "\"what\":\"残缺4节草稿\",\"change\":\"措辞\",\"content\":\"%s\"}",
                       acTask, s_acIncompleteCard);
  stReq.pstActor = &stPost;
  stReq.pcTool = "dao_draft";
  stReq.pcArgsJson = stArgs.pcData;
  dao_err_clear(&stErr);
  eRc = dao_call(&stReq, &stOut, &stErr);
  CHECK((DAO_ERR_ARGS == eRc) && (NULL != strstr(stErr.acMessage, "DRAFT_MISSING_SECTIONS")),
        "TC-06 incomplete 4-section draft rejected with DRAFT_MISSING_SECTIONS");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"kind\":\"改卡\",\"card\":\"shu-ti-target\",\"from_task\":\"%s\","
                       "\"what\":\"乱序8节草稿\",\"change\":\"措辞\",\"content\":\"%s\"}",
                       acTask, s_acBadOrderCard);
  stReq.pcArgsJson = stArgs.pcData;
  dao_err_clear(&stErr);
  eRc = dao_call(&stReq, &stOut, &stErr);
  CHECK((DAO_ERR_ARGS == eRc) && (NULL != strstr(stErr.acMessage, "DRAFT_MISSING_SECTIONS")),
        "TC-06 out-of-order 8-section shu draft rejected with DRAFT_MISSING_SECTIONS");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"kind\":\"改卡\",\"card\":\"shu-ti-target\",\"from_task\":\"%s\","
                       "\"what\":\"完整8节草稿\",\"change\":\"措辞\",\"content\":\"%s\"}",
                       acTask, s_acFullCard);
  stReq.pcArgsJson = stArgs.pcData;
  dao_err_clear(&stErr);
  eRc = dao_call(&stReq, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "TC-06 viewed fa-ti-revise + complete 8-section draft passes");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"files\":[\"ti/shu/public/shu-ti-target.md\"],\"from_task\":\"%s\","
                       "\"what\":\"看卡后打包草稿\"}",
                       acTask);
  stReq.pcTool = "dao_batch_draft";
  stReq.pcArgsJson = stArgs.pcData;
  dao_err_clear(&stErr);
  eRc = dao_call(&stReq, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "TC-06 viewed fa-ti-revise + dao_batch_draft with from_task passes");

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stPost);
  dao_actor_free(&stUser);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

static void test_dao055_inbox_and_gap_fields(void)
{
  dao_sb_st stRoot;
  dao_sb_st stEmptyRecDir;
  dao_sb_st stLegacyRoot;
  dao_ctx_st *pstTiCtx = NULL;
  dao_ctx_st *pstAlphaCtx = NULL;
  dao_ctx_st *pstBetaCtx = NULL;
  dao_ctx_st *pstLegCtx = NULL;
  dao_actor_st stDir;
  dao_actor_st stPost;
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_err_clear(&stErr);
  dao__tmp_dir("dao055_inbox", &stRoot);
  dao_sb_init(&stEmptyRecDir);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·055", DM_FALSE);
  dao__make_actor(&stPost, DAO_ROLE_POST, "开发·055", DM_FALSE);

  dao__write_file(stRoot.pcData, "ti/config.toml", "git_commit = false\n");
  dao__write_file(stRoot.pcData, "yong/alpha-flow/config.toml",
                  "[export]\nrole_order = [\"开发\", \"总监\"]\n");
  dao__write_file(stRoot.pcData, "yong/beta-flow/config.toml",
                  "[export]\nrole_order = [\"开发\", \"总监\"]\n");
  dao__write_file(stRoot.pcData, "yong/empty-flow/config.toml",
                  "[export]\nrole_order = [\"开发\", \"总监\"]\n");

  /* Lock framework to prove report-gap works under LOCKED state */
  CHECK(DAO_ERR_OK == dao_lock_set(stRoot.pcData, "总监·055", "DAO-055 lock test", &stErr),
        "DAO-055 dao_lock_set succeeds");

  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTiCtx, &stErr),
        "DAO-055 open ti ctx ok");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "alpha-flow", &pstAlphaCtx, &stErr),
        "DAO-055 open alpha-flow ctx ok");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "beta-flow", &pstBetaCtx, &stErr),
        "DAO-055 open beta-flow ctx ok");

  /* 1. report-gap with 3 tracking fields under LOCKED state on ti */
  eRc = dao__call(
      pstTiCtx, &stPost, "dao_report_gap",
      "{\"layer\":\"势\",\"goal\":\"补跨流收敛规则\",\"note\":\"业务实测漏看\","
      "\"source_chat\":\"壁纸\",\"evidence\":\"6/40 跨流漏收\",\"boundary\":\"仅适用体层治理\"}",
      &pstJ);
  CHECK(DAO_ERR_OK == eRc, "DAO-055 report-gap succeeds under LOCKED framework");
  if (NULL != pstJ)
  {
    CHECK((NULL != dao__jstr(pstJ, "source_chat")) &&
              (0 == strcmp(dao__jstr(pstJ, "source_chat"), "壁纸")),
          "DAO-055 report-gap echoes source_chat");
    CHECK((NULL != dao__jstr(pstJ, "evidence")) &&
              (0 == strcmp(dao__jstr(pstJ, "evidence"), "6/40 跨流漏收")),
          "DAO-055 report-gap echoes evidence");
    CHECK((NULL != dao__jstr(pstJ, "boundary")) &&
              (0 == strcmp(dao__jstr(pstJ, "boundary"), "仅适用体层治理")),
          "DAO-055 report-gap echoes boundary");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* 2. Single-flow queue section=gaps & all=true echo tracking fields */
  CHECK(DAO_ERR_OK == dao__call(pstTiCtx, &stDir, "dao_queue", "{\"section\":\"gaps\"}", &pstJ),
        "DAO-055 ti queue section=gaps ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstJ, "items");
    const dao_json_st *pstRow = ((NULL != pstItems) && (pstItems->u.stArr.uLen > 0u))
                                    ? pstItems->u.stArr.ppstItems[0]
                                    : NULL;
    CHECK((NULL != pstRow) && (NULL != dao__jstr(pstRow, "source_chat")) &&
              (0 == strcmp(dao__jstr(pstRow, "source_chat"), "壁纸")),
          "DAO-055 queue section=gaps echoes source_chat");
    CHECK((NULL != pstRow) && (NULL != dao__jstr(pstRow, "evidence")) &&
              (0 == strcmp(dao__jstr(pstRow, "evidence"), "6/40 跨流漏收")),
          "DAO-055 queue section=gaps echoes evidence");
    CHECK((NULL != pstRow) && (NULL != dao__jstr(pstRow, "boundary")) &&
              (0 == strcmp(dao__jstr(pstRow, "boundary"), "仅适用体层治理")),
          "DAO-055 queue section=gaps echoes boundary");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* 3. Legacy report-gap on alpha-flow (no tracking fields) */
  CHECK(DAO_ERR_OK == dao__call(pstAlphaCtx, &stPost, "dao_report_gap",
                                "{\"layer\":\"术\",\"goal\":\"补本地渲染卡\"}", &pstJ),
        "DAO-055 legacy report-gap backward compatible");
  if (NULL != pstJ)
  {
    CHECK(NULL == dao_json_obj_get(pstJ, "source_chat"),
          "DAO-055 legacy report-gap omits source_chat when unset");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* 4. Pending private-pack draft on beta-flow (legal under LOCKED state) */
  CHECK(DAO_ERR_OK ==
            dao__call(
                pstBetaCtx, &stDir, "dao_draft",
                "{\"kind\":\"新卡\",\"visibility\":\"private\",\"what\":\"补 beta 私有偏好包\","
                "\"root_cause\":\"本地项目偏好\",\"observe\":\"下期核验\","
                "\"content\":\"---\\nid: shi-beta-priv\\nlayer: 势\\nmode: 固定\\n"
                "title: Beta私有包\\nparent: []\\nuse_when: 本项目\\nnot_when: 他项目\\n"
                "problem_types: [偏好]\\npreconditions:\\n  - 条件1\\n  - 条件2\\n"
                "lifecycle: 候选\\nversion: 1\\n---\\n# Beta私有包\\n\\n## 原则\\na\\n"
                "## 执行清单\\n1. a\\n2. b\\n3. c\\n## AI 做不到的\\na\\n## 做法\\na\\n"
                "## 做到什么算好\\na\\n## 为什么成立\\na\\n## 什么现象说明它可能错了\\na\\n"
                "## 来源与继承\\na\\n\"}",
                &pstJ),
        "DAO-055 beta-flow pending private draft ok under LOCKED framework");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 5. Single-flow queue regression (all_flows omitted / false) */
  CHECK(DAO_ERR_OK == dao__call(pstTiCtx, &stDir, "dao_queue", "{}", &pstJ),
        "DAO-055 single-flow queue unchanged");
  if (NULL != pstJ)
  {
    CHECK((NULL != dao__jstr(pstJ, "mode")) && (0 == strcmp(dao__jstr(pstJ, "mode"), "summary")),
          "DAO-055 single-flow queue still returns mode=summary");
    CHECK(NULL == dao_json_obj_get(pstJ, "all_flows"),
          "DAO-055 single-flow queue does not emit all_flows");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* 6. Cross-flow queue all_flows=true aggregates ti + alpha-flow + beta-flow + empty-flow */
  (void)dao_sb_appendf(&stEmptyRecDir, "%s/yong/empty-flow/data/records", stRoot.pcData);
  CHECK(DM_FALSE == dao_plat_path_is_dir(stEmptyRecDir.pcData),
        "DAO-055 empty-flow has no data/records before scan");

  CHECK(DAO_ERR_OK == dao__call(pstTiCtx, &stDir, "dao_queue", "{\"all_flows\":true}", &pstJ),
        "DAO-055 queue all_flows=true ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstAf = dao_json_obj_get(pstJ, "all_flows");
    const dao_json_st *pstScanned = dao_json_obj_get(pstJ, "flows_scanned");
    const dao_json_st *pstByFlow = dao_json_obj_get(pstJ, "by_flow");
    const dao_json_st *pstItems = dao_json_obj_get(pstJ, "items");
    CHECK((NULL != pstAf) && (DAO_JSON_BOOL == pstAf->eType) && (DM_TRUE == pstAf->u.bVal),
          "DAO-055 all_flows == true");
    CHECK((NULL != pstScanned) && (DAO_JSON_ARR == pstScanned->eType) &&
              (4u == pstScanned->u.stArr.uLen) &&
              (0 == strcmp(pstScanned->u.stArr.ppstItems[0]->u.pcStr, "ti")) &&
              (0 == strcmp(pstScanned->u.stArr.ppstItems[1]->u.pcStr, "alpha-flow")) &&
              (0 == strcmp(pstScanned->u.stArr.ppstItems[2]->u.pcStr, "beta-flow")) &&
              (0 == strcmp(pstScanned->u.stArr.ppstItems[3]->u.pcStr, "empty-flow")),
          "DAO-055 flows_scanned deterministic order ti + sorted yong/*");
    CHECK(1.0 == dao__jnum(pstJ, "total_drafts"), "DAO-055 total_drafts == 1");
    CHECK(2.0 == dao__jnum(pstJ, "total_gaps"), "DAO-055 total_gaps == 2");
    CHECK((NULL != pstByFlow) && (NULL != dao_json_obj_get(pstByFlow, "ti")) &&
              (NULL != dao_json_obj_get(pstByFlow, "alpha-flow")) &&
              (NULL != dao_json_obj_get(pstByFlow, "beta-flow")) &&
              (NULL != dao_json_obj_get(pstByFlow, "empty-flow")),
          "DAO-055 by_flow contains all 4 flows");
    CHECK((NULL != pstItems) && (DAO_JSON_ARR == pstItems->eType) &&
              (3u == pstItems->u.stArr.uLen),
          "DAO-055 items aggregates 1 draft + 2 gaps");
    CHECK(DM_TRUE == dao__jarr_has_field(pstItems, "flow", "ti"),
          "DAO-055 items has ti entry");
    CHECK(DM_TRUE == dao__jarr_has_field(pstItems, "flow", "alpha-flow"),
          "DAO-055 items has alpha-flow entry");
    CHECK(DM_TRUE == dao__jarr_has_field(pstItems, "flow", "beta-flow"),
          "DAO-055 items has beta-flow entry");
    CHECK(DM_TRUE == dao__jarr_has_field(pstItems, "source_chat", "壁纸"),
          "DAO-055 all_flows items preserves source_chat");
    CHECK(DM_TRUE == dao__jarr_has_field(pstItems, "evidence", "6/40 跨流漏收"),
          "DAO-055 all_flows items preserves evidence");
    CHECK(DM_TRUE == dao__jarr_has_field(pstItems, "boundary", "仅适用体层治理"),
          "DAO-055 all_flows items preserves boundary");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* 7. Read-only guarantee: empty-flow data/records still absent */
  CHECK(DM_FALSE == dao_plat_path_is_dir(stEmptyRecDir.pcData),
        "DAO-055 all_flows scan does not create data/records in empty-flow");

  /* 8. section=gaps, section=drafts, and invalid section filtering */
  CHECK(DAO_ERR_OK == dao__call(pstTiCtx, &stDir, "dao_queue",
                                "{\"all_flows\":true,\"section\":\"gaps\"}", &pstJ),
        "DAO-055 all_flows section=gaps ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstJ, "items");
    CHECK((NULL != dao__jstr(pstJ, "section")) && (0 == strcmp(dao__jstr(pstJ, "section"), "gaps")),
          "DAO-055 all_flows section=gaps echoed");
    CHECK((NULL != pstItems) && (2u == pstItems->u.stArr.uLen) &&
              (DM_FALSE == dao__jarr_has_field(pstItems, "item_type", "draft")),
          "DAO-055 all_flows section=gaps returns only 2 gaps");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  CHECK(DAO_ERR_OK == dao__call(pstTiCtx, &stDir, "dao_queue",
                                "{\"all_flows\":true,\"section\":\"drafts\"}", &pstJ),
        "DAO-055 all_flows section=drafts ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstJ, "items");
    CHECK((NULL != pstItems) && (1u == pstItems->u.stArr.uLen) &&
              (DM_TRUE == dao__jarr_has_field(pstItems, "item_type", "draft")) &&
              (DM_TRUE == dao__jarr_has_field(pstItems, "flow", "beta-flow")),
          "DAO-055 all_flows section=drafts returns only beta-flow draft");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  CHECK(DAO_ERR_ARGS == dao__call(pstTiCtx, &stDir, "dao_queue",
                                  "{\"all_flows\":true,\"section\":\"unknown_x\"}", &pstJ),
        "DAO-055 all_flows invalid section rejected with DAO_ERR_ARGS");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 9. Non-v5 legacy repo graceful degradation */
  dao__tmp_dir("dao055_legacy", &stLegacyRoot);
  dao__write_file(stLegacyRoot.pcData, "README.txt", "legacy flat repo\n");
  CHECK(DAO_ERR_OK == dao_ctx_open(stLegacyRoot.pcData, NULL, &pstLegCtx, &stErr),
        "DAO-055 open non-v5 legacy ctx ok");
  CHECK(DAO_ERR_OK == dao__call(pstLegCtx, &stPost, "dao_report_gap",
                                "{\"layer\":\"术\",\"goal\":\"旧仓缺口\"}", &pstJ),
        "DAO-055 legacy repo report-gap ok");
  dao_json_free(pstJ);
  pstJ = NULL;
  CHECK(DAO_ERR_OK == dao__call(pstLegCtx, &stDir, "dao_queue", "{\"all_flows\":true}", &pstJ),
        "DAO-055 non-v5 repo all_flows degrades gracefully");
  if (NULL != pstJ)
  {
    const dao_json_st *pstScanned = dao_json_obj_get(pstJ, "flows_scanned");
    CHECK((NULL != pstScanned) && (1u == pstScanned->u.stArr.uLen) &&
              (0 == strcmp(pstScanned->u.stArr.ppstItems[0]->u.pcStr, "default")),
          "DAO-055 non-v5 repo scans current default flow");
    CHECK(1.0 == dao__jnum(pstJ, "total_gaps"), "DAO-055 non-v5 repo total_gaps == 1");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  dao_ctx_free(pstLegCtx);
  dao_ctx_free(pstBetaCtx);
  dao_ctx_free(pstAlphaCtx);
  dao_ctx_free(pstTiCtx);
  dao_actor_free(&stPost);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stLegacyRoot.pcData);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stLegacyRoot);
  dao_sb_free(&stEmptyRecDir);
  dao_sb_free(&stRoot);
  return;
}

static dao_err_code_et dao__call_err(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstAct,
                                     dm_in const char *pcTool, dm_in const char *pcArgs,
                                     dm_out dao_json_st **ppstJson, dm_out dao_error_st *pstErr)
{
  dao_call_req_st stReq;
  dao_sb_st stOut;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL != ppstJson)
  {
    *ppstJson = NULL;
  }
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = pstAct;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = pcArgs;
  dao_sb_init(&stOut);
  dao_err_clear(pstErr);
  eRc = dao_call(&stReq, &stOut, pstErr);
  if ((DAO_ERR_OK == eRc) && (NULL != ppstJson))
  {
    dao_error_st stIgn;
    dao_err_clear(&stIgn);
    (void)dao_json_parse(stOut.pcData, ppstJson, &stIgn);
  }
  dao_sb_free(&stOut);
  return eRc;
}

static bool_t dao__records_has_substr(dm_in const char *pcRecDir, dm_in const char *pcSub)
{
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_error_st stErr;
  size_t uI = 0u;
  bool_t bFound = DM_FALSE;

  dao_err_clear(&stErr);
  if (DAO_ERR_OK != dao_records_store_init(pcRecDir, "test", &stStore))
  {
    return DM_FALSE;
  }
  if (DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr))
  {
    for (uI = 0u; uI < stEvs.uLen; uI++)
    {
      if ((NULL != stEvs.pstItems[uI].pcKind) &&
          (0 == strcmp(stEvs.pstItems[uI].pcKind, "drafted")) &&
          (NULL != stEvs.pstItems[uI].pstData))
      {
        dao_sb_st stJson;
        dao_sb_init(&stJson);
        if ((DAO_ERR_OK == dao_json_serialize(stEvs.pstItems[uI].pstData, DM_FALSE, &stJson)) &&
            (NULL != stJson.pcData) && (NULL != strstr(stJson.pcData, pcSub)))
        {
          bFound = DM_TRUE;
        }
        dao_sb_free(&stJson);
      }
    }
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);
  }
  dao_records_store_free(&stStore);
  return bFound;
}

static void test_dao068_locked_draft_boundaries(void)
{
  dao_sb_st stRoot;
  dao_sb_st stAlphaRec;
  dao_ctx_st *pstTiCtx = NULL;
  dao_ctx_st *pstAlphaCtx = NULL;
  dao_actor_st stDir;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;
  const char *pcPubCard =
      "---\nid: dao-a-pub\nlayer: 道\nmode: 固定\ntitle: 公有道卡\nparent: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [质量]\n"
      "preconditions:\n  - 条件1\n  - 条件2\nlifecycle: 在用\nversion: 1\n---\n"
      "# 公有道卡\n\n## 原则\na\n## 执行清单\n1. a\n2. b\n3. c\n## AI 做不到的\na\n"
      "## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n## 什么现象说明它可能错了\na\n"
      "## 来源与继承\na\n";
  const char *pcPrivCard =
      "---\nid: shi-a-priv\nlayer: 势\nmode: 固定\ntitle: 甲流私有包\nparent: []\n"
      "use_when: 甲项目\nnot_when: 他项目\nproblem_types: [偏好]\n"
      "preconditions:\n  - 条件1\n  - 条件2\nlifecycle: 在用\nversion: 1\n---\n"
      "# 甲流私有包\n\n## 原则\na\n## 执行清单\n1. a\n2. b\n3. c\n## AI 做不到的\na\n"
      "## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n## 什么现象说明它可能错了\na\n"
      "## 来源与继承\na\n";
  const char *pcBetaPrivCard =
      "---\nid: shi-b-priv\nlayer: 势\nmode: 固定\ntitle: 乙流私有包\nparent: []\n"
      "use_when: 乙项目\nnot_when: 他项目\nproblem_types: [偏好]\n"
      "preconditions:\n  - 条件1\n  - 条件2\nlifecycle: 在用\nversion: 1\n---\n"
      "# 乙流私有包\n\n## 原则\na\n## 执行清单\n1. a\n2. b\n3. c\n## AI 做不到的\na\n"
      "## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n## 什么现象说明它可能错了\na\n"
      "## 来源与继承\na\n";

  dao_sb_init(&stRoot);
  dao_sb_init(&stAlphaRec);
  dao__tmp_dir("dao068_lock_draft", &stRoot);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·068", DM_FALSE);

  dao__write_file(stRoot.pcData, "ti/config.toml", "[storage]\ngit_commit = false\n");
  dao__write_file(stRoot.pcData, "yong/alpha-flow/config.toml",
                  "[export]\nrole_order = [\"开发\", \"总监\"]\n");
  dao__write_file(stRoot.pcData, "yong/beta-flow/config.toml",
                  "[export]\nrole_order = [\"开发\", \"总监\"]\n");
  dao__write_file(stRoot.pcData, "yong/alpha-flow/dao/public/dao-a-pub.md", pcPubCard);
  dao__write_file(stRoot.pcData, "yong/alpha-flow/shi/private/pack/shi-a-priv.md", pcPrivCard);
  dao__write_file(stRoot.pcData, "yong/beta-flow/shi/private/pack/shi-b-priv.md", pcBetaPrivCard);

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_lock_set(stRoot.pcData, "总监·068", "DAO-068 lock boundary", &stErr),
        "DAO-068 lock set ok");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTiCtx, &stErr),
        "DAO-068 open ti ctx ok");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "alpha-flow", &pstAlphaCtx, &stErr),
        "DAO-068 open alpha-flow ctx ok");

  /* 1. Locked dao_draft kind=改配置 -> DAO_ERR_GATE + report-gap hint */
  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_draft",
                      "{\"kind\":\"改配置\",\"what\":\"加锁期改配置\","
                      "\"config\":\"[cards]\\nwarn_bytes = 9000\\n\"}",
                      &pstJ, &stErr);
  CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acHint, "dao report-gap")),
        "DAO-068(1) locked dao_draft 改配置 blocked with report-gap hint");

  /* 2. Locked dao_draft on --flow ti (even visibility=private) -> DAO_ERR_GATE */
  eRc = dao__call_err(pstTiCtx, &stDir, "dao_draft",
                      "{\"kind\":\"新卡\",\"visibility\":\"private\",\"what\":\"体层建卡\","
                      "\"root_cause\":\"rc\",\"observe\":\"obs\",\"content\":\"x\"}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "DAO-068(2) locked dao_draft on ti blocked even with private");

  /* 3. Locked dao_draft on yong default/public visibility -> DAO_ERR_GATE */
  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_draft",
                      "{\"kind\":\"新卡\",\"what\":\"缺省公有新卡\","
                      "\"root_cause\":\"rc\",\"observe\":\"obs\",\"content\":\"x\"}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "DAO-068(3) locked dao_draft 新卡 omitting visibility blocked");

  /* 4. Locked dao_draft editing existing public card -> DAO_ERR_GATE */
  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_draft",
                      "{\"kind\":\"改卡\",\"card\":\"dao-a-pub\",\"change\":\"措辞\","
                      "\"what\":\"加锁改公卡\",\"content\":\"x\"}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "DAO-068(4) locked dao_draft 改卡 on public card blocked");

  /* 5. Locked dao_draft kind=替换 on private card WITHOUT explicit visibility=private -> DAO_ERR_GATE */
  eRc = dao__call_err(
      pstAlphaCtx, &stDir, "dao_draft",
      "{\"kind\":\"替换\",\"card\":\"shi-a-priv\",\"what\":\"替换私有卡提权测试\","
      "\"root_cause\":\"rc\",\"observe\":\"obs\",\"content\":\"x\"}",
      &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc,
        "DAO-068(5) locked dao_draft 替换 on private card without visibility=private blocked");

  /* 6. Locked dao_draft editing nonexistent card -> DAO_ERR_GATE */
  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_draft",
                      "{\"kind\":\"改卡\",\"card\":\"no-such-card\",\"change\":\"措辞\","
                      "\"what\":\"改未知卡\",\"content\":\"x\"}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "DAO-068(6) locked dao_draft on nonexistent card blocked");

  /* 6b. Whitespace-only what blocked */
  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_draft",
                      "{\"kind\":\"新卡\",\"visibility\":\"private\","
                      "\"what\":\"\xe3\x80\x80\xe3\x80\x80\"}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "DAO-068(6b) dao_draft full-width whitespace what blocked");

  /* 7. Locked dao_batch_draft 5 hard checks */
  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_batch_draft",
                      "{\"what\":\"含ti路径\",\"files\":[\"ti/dao/public/x.md\"]}",
                      &pstJ, &stErr);
  CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acHint, "dao report-gap")),
        "DAO-068(7a) locked batch_draft touching ti/ blocked");

  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_batch_draft",
                      "{\"what\":\"含public路径\","
                      "\"files\":[\"yong/alpha-flow/dao/public/dao-a-pub.md\"]}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "DAO-068(7b) locked batch_draft touching public/ blocked");

  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_batch_draft",
                      "{\"what\":\"跨流私有路径\","
                      "\"files\":[\"yong/beta-flow/shi/private/pack/shi-b-priv.md\"]}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "DAO-068(7c) locked batch_draft cross-flow private path blocked");

  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_batch_draft",
                      "{\"what\":\"路径穿越\","
                      "\"files\":[\"yong/alpha-flow/shi/private/../../ti/dao/public/x.md\"]}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "DAO-068(7d) locked batch_draft path traversal '..' blocked");

  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_batch_draft",
                      "{\"what\":\"未知卡ID\",\"cards\":[\"unknown-card-id\"]}", &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "DAO-068(7e) locked batch_draft unknown card ID blocked");

  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_batch_draft",
                      "{\"what\":\"   \",\"cards\":[\"shi-a-priv\"]}", &pstJ, &stErr);
  CHECK(DAO_ERR_ARGS == eRc, "DAO-068(7f) batch_draft whitespace-only what rejected");

  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_batch_draft",
                      "{\"what\":\"合法私有包打包\","
                      "\"files\":[\"yong/alpha-flow/shi/private/pack/shi-a-priv.md\"]}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_OK == eRc, "DAO-068(7g) locked batch_draft legal same-flow private pack passes");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 8. Locked dao_draft legal operations on private cards + event visibility=="private" */
  eRc = dao__call_err(
      pstAlphaCtx, &stDir, "dao_draft",
      "{\"kind\":\"改卡\",\"card\":\"shi-a-priv\",\"change\":\"措辞\",\"what\":\"改私有卡措辞\","
      "\"content\":\"---\\nid: shi-a-priv\\nlayer: 势\\nmode: 固定\\ntitle: 甲流私有包\\n"
      "parent: []\\nuse_when: 甲项目\\nnot_when: 他项目\\nproblem_types: [偏好]\\n"
      "preconditions:\\n  - 条件1\\n  - 条件2\\nlifecycle: 在用\\nversion: 1\\n---\\n"
      "# 甲流私有包\\n\\n## 原则\\nb\\n## 执行清单\\n1. a\\n2. b\\n3. c\\n## AI 做不到的\\na\\n"
      "## 做法\\na\\n## 做到什么算好\\na\\n## 为什么成立\\na\\n## 什么现象说明它可能错了\\na\\n"
      "## 来源与继承\\na\\n\"}",
      &pstJ, &stErr);
  CHECK(DAO_ERR_OK == eRc, "DAO-068(8a) locked dao_draft 改卡 on existing yong private card passes");
  dao_json_free(pstJ);
  pstJ = NULL;

  (void)dao_sb_appendf(&stAlphaRec, "%s/yong/alpha-flow/data/records", stRoot.pcData);
  CHECK(DM_TRUE == dao__records_has_substr(stAlphaRec.pcData, "\"visibility\":\"private\""),
        "DAO-068(8b) locked draft event writes visibility=private");
  CHECK(DM_FALSE == dao__records_has_substr(stAlphaRec.pcData, "\"visibility\":\"public\""),
        "DAO-068(8c) locked draft event NEVER writes visibility=public");

  eRc = dao__call_err(
      pstAlphaCtx, &stDir, "dao_draft",
      "{\"kind\":\"新卡\",\"visibility\":\"private\",\"what\":\"新建甲流私有卡\","
      "\"root_cause\":\"项目约束\",\"observe\":\"下期观察\","
      "\"content\":\"---\\nid: shi-a-priv-new\\nlayer: 势\\nmode: 固定\\ntitle: 新私有包\\n"
      "parent: []\\nuse_when: 甲项目\\nnot_when: 他项目\\nproblem_types: [偏好]\\n"
      "preconditions:\\n  - 条件1\\n  - 条件2\\nlifecycle: 候选\\nversion: 1\\n---\\n"
      "# 新私有包\\n\\n## 原则\\na\\n## 执行清单\\n1. a\\n2. b\\n3. c\\n## AI 做不到的\\na\\n"
      "## 做法\\na\\n## 做到什么算好\\na\\n## 为什么成立\\na\\n## 什么现象说明它可能错了\\na\\n"
      "## 来源与继承\\na\\n\"}",
      &pstJ, &stErr);
  CHECK(DAO_ERR_OK == eRc, "DAO-068(8d) locked dao_draft 新卡 with visibility=private passes");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 9. After unlock, config draft & default public new card succeed again */
  CHECK(DAO_ERR_OK == dao_lock_unlock(stRoot.pcData, "总监·068", "unlock test", &stErr),
        "DAO-068(9a) unlock succeeds");
  eRc = dao__call_err(pstAlphaCtx, &stDir, "dao_draft",
                      "{\"kind\":\"改配置\",\"what\":\"解锁后改配置\","
                      "\"config\":\"[cards]\\nwarn_bytes = 9500\\n\"}",
                      &pstJ, &stErr);
  CHECK(DAO_ERR_OK == eRc, "DAO-068(9b) unlocked dao_draft 改配置 succeeds");
  dao_json_free(pstJ);
  pstJ = NULL;

  dao_ctx_free(pstAlphaCtx);
  dao_ctx_free(pstTiCtx);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stAlphaRec);
  dao_sb_free(&stRoot);
  return;
}

static bool_t dao__utf8_valid_str(dm_in const char *pcS)
{
  const unsigned char *pu = (const unsigned char *)pcS;
  if (NULL == pu)
  {
    return DM_FALSE;
  }
  while (0u != *pu)
  {
    if (*pu < 0x80u)
    {
      pu++;
    }
    else if ((*pu & 0xE0u) == 0xC0u)
    {
      if ((pu[1] & 0xC0u) != 0x80u)
      {
        return DM_FALSE;
      }
      pu += 2;
    }
    else if ((*pu & 0xF0u) == 0xE0u)
    {
      if (((pu[1] & 0xC0u) != 0x80u) || ((pu[2] & 0xC0u) != 0x80u))
      {
        return DM_FALSE;
      }
      pu += 3;
    }
    else if ((*pu & 0xF8u) == 0xF0u)
    {
      if (((pu[1] & 0xC0u) != 0x80u) || ((pu[2] & 0xC0u) != 0x80u) ||
          ((pu[3] & 0xC0u) != 0x80u))
      {
        return DM_FALSE;
      }
      pu += 4;
    }
    else
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void test_dao088_gap_queue_batch_approve(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstFlowCtx = NULL;
  dao_ctx_st *pstTiCtx = NULL;
  dao_actor_st stPost;
  dao_actor_st stDir;
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acTask[64];
  char acGap1[64];
  char acDraft1[64];

  dao__tmp_dir("dao088_evolve", &stRoot);
  dao_sb_init(&stArgs);
  dao__make_actor(&stPost, DAO_ROLE_POST, "研发·088", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·088", DM_FALSE);

  dao__write_file(stRoot.pcData, "ti/config.toml",
                  "[storage]\ngit_commit = false\n[gate]\nepisode_pattern = \"\"\n");
  dao__write_file(
      stRoot.pcData, "ti/dao/public/dao-ti-01.md",
      "---\nid: dao-ti-01\nlayer: 道\nmode: 固定\ntitle: 体层总规\nparent: []\nuses: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [规则]\npreconditions:\n  - c1\n  - c2\n"
      "lifecycle: 在用\nversion: 1\n---\n# 体层总规\n\n## 原则\na\n## 执行清单\n1. a\n2. b\n"
      "3. c\n## AI 做不到的\na\n## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n"
      "## 什么现象说明它可能错了\na\n## 来源与继承\na\n");
  dao__write_file(
      stRoot.pcData, "yong/alpha-flow/dao/public/dao-a88.md",
      "---\nid: dao-a88\nlayer: 道\nmode: 固定\ntitle: 甲道\nparent: []\nuses: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [测试]\npreconditions:\n  - c1\n  - c2\n"
      "lifecycle: 在用\nversion: 1\n---\n# 甲道\n\n## 原则\na\n## 执行清单\n1. a\n2. b\n"
      "3. c\n## AI 做不到的\na\n## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n"
      "## 什么现象说明它可能错了\na\n## 来源与继承\na\n");
  dao__write_file(
      stRoot.pcData, "yong/alpha-flow/fa/public/fa-a88.md",
      "---\nid: fa-a88\nlayer: 法\nmode: 固定\ntitle: 甲法\nparent: [dao-a88]\nuses: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [测试]\npreconditions:\n  - c1\n  - c2\n"
      "lifecycle: 在用\nversion: 1\n---\n# 甲法\n\n## 原则\na\n## 执行清单\n1. a\n2. b\n"
      "3. c\n## AI 做不到的\na\n## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n"
      "## 什么现象说明它可能错了\na\n## 来源与继承\na\n");
  dao__write_file(
      stRoot.pcData, "yong/alpha-flow/shu/public/shu-a88.md",
      "---\nid: shu-a88\nlayer: 术\nmode: 固定\ntitle: 甲术\nparent: [fa-a88]\nuses: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [测试]\npreconditions:\n  - c1\n  - c2\n"
      "lifecycle: 在用\nversion: 1\n---\n# 甲术\n\n## 原则\na\n## 执行清单\n1. a\n2. b\n"
      "3. c\n## AI 做不到的\na\n## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n"
      "## 什么现象说明它可能错了\na\n## 来源与继承\na\n");
  dao__write_file(
      stRoot.pcData, "yong/alpha-flow/shi/public/workflow/shi-a88.md",
      "---\nid: shi-a88\nlayer: 势\nmode: 固定\ntitle: 甲势\nparent: []\nuses: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [测试]\npreconditions:\n  - c1\n  - c2\n"
      "lifecycle: 在用\nversion: 1\n---\n# 甲势\n\n## 原则\na\n## 执行清单\n1. a\n2. b\n"
      "3. c\n## AI 做不到的\na\n## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n"
      "## 什么现象说明它可能错了\na\n## 来源与继承\na\n");

  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "alpha-flow", &pstFlowCtx, &stErr),
        "DAO-088 open alpha-flow ctx ok");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTiCtx, &stErr),
        "DAO-088 open ti ctx ok");

  /* 1. report_gap preserves goal/card, echoes them, and falls back to task goal on empty string */
  CHECK(DAO_ERR_OK ==
            dao__call(pstFlowCtx, &stPost, "dao_start_task",
                      "{\"episode\":\"E88\",\"subtask\":\"gap\",\"goal\":\"任务默认目标\","
                      "\"kind\":\"固定\"}",
                      &pstJ),
        "DAO-088 start task for report_gap ok");
  (void)snprintf(acTask, sizeof(acTask), "%s",
                 (NULL != dao__jstr(pstJ, "task")) ? dao__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  eRc = dao__call(pstFlowCtx, &stPost, "dao_report_gap",
                  "{\"kind\":\"能力缺口\",\"card\":\"dao-a88\",\"step\":\"核验步骤\","
                  "\"goal\":\"显式能力目标\",\"note\":\"补充备注\"}",
                  &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ) &&
            (0 == strcmp(dao__jstr(pstJ, "goal"), "显式能力目标")) &&
            (0 == strcmp(dao__jstr(pstJ, "card"), "dao-a88")),
        "DAO-088(E6-1a) 能力缺口 preserves & echoes explicit goal and card");
  (void)snprintf(acGap1, sizeof(acGap1), "%s",
                 (NULL != dao__jstr(pstJ, "gap")) ? dao__jstr(pstJ, "gap") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"kind\":\"能力缺口\",\"task\":\"%s\",\"card\":\"dao-a88\","
                       "\"step\":\"空串回退\",\"goal\":\"\"}",
                       acTask);
  eRc = dao__call(pstFlowCtx, &stPost, "dao_report_gap", stArgs.pcData, &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ) &&
            (0 == strcmp(dao__jstr(pstJ, "goal"), "任务默认目标")) &&
            (0 == strcmp(dao__jstr(pstJ, "card"), "dao-a88")),
        "DAO-088(E6-1b) 能力缺口 empty goal falls back to pstT->pcGoal");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 缺卡 with optional card + empty goal fallback */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"kind\":\"缺卡\",\"task\":\"%s\",\"layer\":\"势\","
                       "\"card\":\"shi-a88\",\"goal\":\"\"}",
                       acTask);
  eRc = dao__call(pstFlowCtx, &stPost, "dao_report_gap", stArgs.pcData, &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ) &&
            (0 == strcmp(dao__jstr(pstJ, "goal"), "任务默认目标")) &&
            (0 == strcmp(dao__jstr(pstJ, "card"), "shi-a88")),
        "DAO-088(E6-1c) 缺卡 empty goal falls back & echoes optional card");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 2. queue preview: [kind|card], goal priority, note fallback, UTF-8 trim, & D88-R1 draft isolation */
  eRc = dao__call(pstFlowCtx, &stPost, "dao_report_gap",
                  "{\"kind\":\"能力缺口\",\"card\":\"dao-a88\",\"step\":\"仅备注\","
                  "\"note\":\"仅备注兜底\"}",
                  &pstJ);
  CHECK(DAO_ERR_OK == eRc, "DAO-088(E6-2a) gap with empty goal + note ok");
  dao_json_free(pstJ);
  pstJ = NULL;

  eRc = dao__call(pstFlowCtx, &stPost, "dao_report_gap",
                  "{\"kind\":\"缺卡\",\"layer\":\"术\",\"card\":\"shu-a88\",\"goal\":"
                  "\"超长中文目标文本用于验证队列预览缓冲区截断不会破坏尾部多字节字符"
                  "超长中文目标文本用于验证队列预览缓冲区截断不会破坏尾部多字节字符"
                  "超长中文目标文本用于验证队列预览缓冲区截断不会破坏尾部多字节字符"
                  "超长中文目标文本用于验证队列预览缓冲区截断不会破坏尾部多字节字符\"}",
                  &pstJ);
  CHECK(DAO_ERR_OK == eRc, "DAO-088(E6-2b) long UTF-8 goal gap ok");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* D88-R1: draft linked to gap must still render "<draft_id> [<kind>] <fields.what>" */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"kind\":\"改卡\",\"card\":\"shu-a88\",\"change\":\"措辞\",\"what\":\"关联缺口草稿摘要\","
      "\"gap\":\"%s\","
      "\"content\":\"---\\nid: shu-a88\\nlayer: 术\\nmode: 固定\\ntitle: 甲术\\nparent: [fa-a88]\\n"
      "uses: []\\nuse_when: 通用\\nnot_when: 无\\nproblem_types: [测试]\\npreconditions:\\n"
      "  - c1\\n  - c2\\nlifecycle: 在用\\nversion: 1\\n---\\n# 甲术\\n\\n## 原则\\nb\\n"
      "## 执行清单\\n1. a\\n2. b\\n3. c\\n## AI 做不到的\\na\\n## 做法\\na\\n"
      "## 做到什么算好\\na\\n## 为什么成立\\na\\n## 什么现象说明它可能错了\\na\\n"
      "## 来源与继承\\na\\n\"}",
      acGap1);
  eRc = dao__call(pstFlowCtx, &stDir, "dao_draft", stArgs.pcData, &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "DAO-088(D88-R1) gap-linked draft created ok");
  (void)snprintf(acDraft1, sizeof(acDraft1), "%s",
                 (NULL != dao__jstr(pstJ, "draft")) ? dao__jstr(pstJ, "draft") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  eRc = dao__call(pstFlowCtx, &stDir, "dao_queue", "{}", &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "DAO-088(E6-2c) dao_queue ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstPrev = dao_json_obj_get(pstJ, "preview");
    const dao_json_st *pstGaps = (NULL != pstPrev) ? dao_json_obj_get(pstPrev, "gaps") : NULL;
    const dao_json_st *pstToApp =
        (NULL != pstPrev) ? dao_json_obj_get(pstPrev, "to_approve") : NULL;
    CHECK((NULL != pstGaps) && (DAO_JSON_ARR == pstGaps->eType) && (pstGaps->u.stArr.uLen >= 1u),
          "DAO-088(E6-2d) preview.gaps populated");
    if ((NULL != pstGaps) && (pstGaps->u.stArr.uLen >= 1u))
    {
      const char *pcFirst = pstGaps->u.stArr.ppstItems[0]->u.pcStr;
      size_t uGi = 0u;
      CHECK((NULL != pcFirst) && (NULL != strstr(pcFirst, "[能力缺口|dao-a88] 显式能力目标")),
            "DAO-088(E6-2e) preview.gaps[0] renders [能力缺口|dao-a88] goal before note");
      for (uGi = 0u; uGi < pstGaps->u.stArr.uLen; uGi++)
      {
        CHECK(DM_TRUE == dao__utf8_valid_str(pstGaps->u.stArr.ppstItems[uGi]->u.pcStr),
              "DAO-088(E6-2f) preview.gaps entry is valid UTF-8");
      }
    }
    CHECK((NULL != pstToApp) && (DAO_JSON_ARR == pstToApp->eType) &&
              (pstToApp->u.stArr.uLen == 1u) &&
              (NULL != strstr(pstToApp->u.stArr.ppstItems[0]->u.pcStr, "[改卡] 关联缺口草稿摘要")) &&
              (NULL == strstr(pstToApp->u.stArr.ppstItems[0]->u.pcStr, "[改卡|")),
          "DAO-088(D88-R1) gap-linked draft in to_approve still renders [改卡] fields.what");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* Verify note fallback & long UTF-8 trim on a clean ti ctx */
  eRc = dao__call(pstTiCtx, &stPost, "dao_report_gap",
                  "{\"kind\":\"能力缺口\",\"card\":\"dao-ti-01\",\"step\":\"备注兜底\","
                  "\"note\":\"无goal回退note\"}",
                  &pstJ);
  CHECK(DAO_ERR_OK == eRc, "DAO-088(E6-2g) ti gap without goal ok");
  dao_json_free(pstJ);
  pstJ = NULL;
  eRc = dao__call(pstTiCtx, &stPost, "dao_report_gap",
                  "{\"kind\":\"缺卡\",\"layer\":\"道\",\"card\":\"dao-ti-01\",\"goal\":"
                  "\"超长体层中文目标文本测试尾部截断完整性超长体层中文目标文本测试尾部截断完整性"
                  "超长体层中文目标文本测试尾部截断完整性超长体层中文目标文本测试尾部截断完整性"
                  "超长体层中文目标文本测试尾部截断完整性超长体层中文目标文本测试尾部截断完整性\"}",
                  &pstJ);
  CHECK(DAO_ERR_OK == eRc, "DAO-088(E6-2h) ti long UTF-8 gap ok");
  dao_json_free(pstJ);
  pstJ = NULL;
  eRc = dao__call(pstTiCtx, &stDir, "dao_queue", "{}", &pstJ);
  if ((DAO_ERR_OK == eRc) && (NULL != pstJ))
  {
    const dao_json_st *pstGaps =
        dao_json_obj_get(dao_json_obj_get(pstJ, "preview"), "gaps");
    CHECK((NULL != pstGaps) && (pstGaps->u.stArr.uLen >= 2u) &&
              (NULL != strstr(pstGaps->u.stArr.ppstItems[0]->u.pcStr,
                              "[能力缺口|dao-ti-01] 无goal回退note")),
          "DAO-088(E6-2i) preview.gaps falls back to note when goal is empty");
    if ((NULL != pstGaps) && (pstGaps->u.stArr.uLen >= 2u))
    {
      CHECK(DM_TRUE == dao__utf8_valid_str(pstGaps->u.stArr.ppstItems[1]->u.pcStr),
            "DAO-088(E6-2j) long Chinese gap preview truncated with valid UTF-8");
    }
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* 3. E6④: batch_draft(cards=["dao-ti-01"]) without files detects domain="体" & 等用户批 */
  eRc = dao__call(pstTiCtx, &stDir, "dao_batch_draft",
                  "{\"cards\":[\"dao-ti-01\"],\"what\":\"纯卡号打包体卡\"}", &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ) &&
            (0 == strcmp(dao__jstr(pstJ, "domain"), "\xe4\xbd\x93")) &&
            (0 == strcmp(dao__jstr(pstJ, "status"), "\xe7\xad\x89\xe7\x94\xa8\xe6\x88\xb7\xe6\x89\xb9")),
        "DAO-088(E6-4) batch_draft(cards=[dao-ti-01]) resolves domain=体 and status=等用户批");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 4. E6⑤: approve(decision="定等级") rejected with DAO_ERR_GATE when eKind != AWAIT_LEVEL */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"draft\":\"%s\",\"decision\":\"定等级\",\"level\":\"小\","
                       "\"note\":\"非等定级应拒返\"}",
                       acDraft1);
  eRc = dao__call_err(pstFlowCtx, &stDir, "dao_approve", stArgs.pcData, &pstJ, &stErr);
  CHECK(DAO_ERR_GATE == eRc,
        "DAO-088(E6-5) approve(decision=定等级) on AWAIT_DIRECTOR draft returns DAO_ERR_GATE");
  dao_json_free(pstJ);
  pstJ = NULL;

  dao_ctx_free(pstFlowCtx);
  dao_ctx_free(pstTiCtx);
  dao_actor_free(&stPost);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stArgs);
  dao_sb_free(&stRoot);
  return;
}

static void test_dao141_qc_queue_gaps_readonly(void)
{
  static const char *const apcBlockedSecs[9] = {
      "for_user", "to_approve", "to_write",       "drafts",    "judgments",
      "triggers", "quiet_triggers", "missing", "stop_work"};
  dao_sb_st stRoot;
  dao_ctx_st *pstTiCtx = NULL;
  dao_ctx_st *pstFlowCtx = NULL;
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_actor_st stDir;
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acGapTi[64];
  size_t uI = 0u;

  dao__tmp_dir("dao141_qc_q", &stRoot);
  dao__write_file(stRoot.pcData, "ti/config.toml", "[storage]\ngit_commit = false\n[cards]\npreconditions_min = 2\n");
  dao__write_file(stRoot.pcData, "ti/dao/public/dao-ti-01.md",
                  "---\nid: dao-ti-01\nlayer: 道\nmode: 固定\ntitle: 体道\n"
                  "use_when: u\nnot_when: n\nproblem_types: [\"p\"]\n"
                  "preconditions:\n  - a\n  - b\nlifecycle: 在用\nversion: 1\n---\n# dao-ti-01\n"
                  "## 原则\n1. p\n## 执行清单\n1. a\n2. b\n3. c\n## AI 做不到的\nx\n"
                  "## 做法\nx\n## 做到什么算好\nx\n## 为什么成立\nx\n## 什么现象说明它可能错了\nx\n");
  dao__write_file(stRoot.pcData, "yong/beta-flow/config.toml", "[storage]\ngit_commit = false\n[cards]\npreconditions_min = 2\n");
  dao__write_file(
      stRoot.pcData, "yong/beta-flow/dao/public/dao-beta-01.md",
      "---\nid: dao-beta-01\nlayer: 道\nmode: 固定\ntitle: 业务道\nparent: []\nuses: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [测试]\npreconditions:\n  - a\n  - b\n"
      "lifecycle: 在用\nversion: 1\n---\n# 业务道\n\n## 原则\n1. p\n## 执行清单\n1. a\n2. b\n3. c\n"
      "## AI 做不到的\nx\n## 做法\nx\n## 做到什么算好\nx\n## 为什么成立\nx\n"
      "## 什么现象说明它可能错了\nx\n## 来源与继承\nx\n");

  dao__make_actor(&stPost, DAO_ROLE_POST, "核心·dev1", DM_FALSE);
  dao__make_actor(&stQc, DAO_ROLE_QC, "质检·codex", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·main", DM_FALSE);
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTiCtx, &stErr),
        "DAO-141 open ti ctx ok");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "beta-flow", &pstFlowCtx, &stErr),
        "DAO-141 open beta-flow ctx ok");

  /* Seed 1 gap in ti, 1 gap in beta-flow, and 1 private draft in beta-flow */
  acGapTi[0] = '\0';
  eRc = dao__call(pstTiCtx, &stPost, "dao_report_gap",
                  "{\"layer\":\"术\",\"goal\":\"体层取证缺口\",\"evidence\":\"direct\","
                  "\"boundary\":\"qa ro\",\"user_quotes\":\"原始原话留证\"}",
                  &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "DAO-141 seed ti gap ok");
  if ((NULL != pstJ) && (NULL != dao__jstr(pstJ, "gap")))
  {
    (void)snprintf(acGapTi, sizeof(acGapTi), "%s", dao__jstr(pstJ, "gap"));
  }
  dao_json_free(pstJ);
  pstJ = NULL;

  eRc = dao__call(pstFlowCtx, &stPost, "dao_report_gap",
                  "{\"layer\":\"术\",\"goal\":\"业务流缺口\",\"evidence\":\"direct\","
                  "\"boundary\":\"beta ro\"}",
                  &pstJ);
  CHECK(DAO_ERR_OK == eRc, "DAO-141 seed beta-flow gap ok");
  dao_json_free(pstJ);
  pstJ = NULL;

  eRc = dao__call(
      pstFlowCtx, &stDir, "dao_draft",
      "{\"kind\":\"改卡\",\"card\":\"dao-beta-01\",\"change\":\"措辞\",\"what\":\"待审草稿\","
      "\"content\":\"---\\nid: dao-beta-01\\nlayer: 道\\nmode: 固定\\ntitle: 业务道\\n"
      "parent: []\\nuses: []\\nuse_when: 通用\\nnot_when: 无\\nproblem_types: [测试]\\n"
      "preconditions:\\n  - a\\n  - b\\nlifecycle: 在用\\nversion: 1\\n---\\n# 业务道\\n\\n"
      "## 原则\\n1. p2\\n## 执行清单\\n1. a\\n2. b\\n3. c\\n## AI 做不到的\\nx\\n"
      "## 做法\\nx\\n## 做到什么算好\\nx\\n## 为什么成立\\nx\\n"
      "## 什么现象说明它可能错了\\nx\\n## 来源与继承\\nx\\n\"}",
      &pstJ);
  CHECK(DAO_ERR_OK == eRc, "DAO-141 seed beta-flow draft ok");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* Lock framework to verify QC read-only gap query works while LOCKED */
  dao__write_file(stRoot.pcData, "ti/data/dao.lock", "{\"locked\":true,\"by\":\"test\"}\n");

  /* 1. QC single-flow section=gaps & Chinese alias 缺口 PASS with zero quiet_counts leak */
  eRc = dao__call(pstTiCtx, &stQc, "dao_queue", "{\"section\":\"gaps\"}", &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "DAO-141(1a) QC single-flow section=gaps ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstJ, "items");
    CHECK((NULL != dao__jstr(pstJ, "section")) && (0 == strcmp(dao__jstr(pstJ, "section"), "gaps")),
          "DAO-141(1b) QC single-flow section echoed as gaps");
    CHECK((NULL != pstItems) && (1u == pstItems->u.stArr.uLen) &&
              (NULL != dao__jstr(pstItems->u.stArr.ppstItems[0], "user_quotes")),
          "DAO-141(1c) QC single-flow returns ti gap with user_quotes");
    CHECK(NULL == dao_json_obj_get(pstJ, "quiet_counts"),
          "DAO-141(1d) QC single-flow omits quiet_counts");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  eRc = dao__call(pstTiCtx, &stQc, "dao_queue", "{\"section\":\"\xe7\xbc\xba\xe5\x8f\xa3\"}", &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ) &&
            (NULL != dao__jstr(pstJ, "section")) &&
            (0 == strcmp(dao__jstr(pstJ, "section"), "gaps")),
        "DAO-141(1e) QC single-flow Chinese alias 缺口 ok");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 2. QC all_flows=true + section=gaps (and 缺口) PASS with gaps-only by_flow & zero drafts leak */
  eRc = dao__call(pstTiCtx, &stQc, "dao_queue",
                  "{\"all_flows\":true,\"section\":\"gaps\"}", &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "DAO-141(2a) QC all_flows section=gaps ok");
  if (NULL != pstJ)
  {
    const dao_json_st *pstItems = dao_json_obj_get(pstJ, "items");
    const dao_json_st *pstByFlow = dao_json_obj_get(pstJ, "by_flow");
    const dao_json_st *pstBeta = (NULL != pstByFlow) ? dao_json_obj_get(pstByFlow, "beta-flow") : NULL;
    const dao_json_st *pstBCnt = (NULL != pstBeta) ? dao_json_obj_get(pstBeta, "counts") : NULL;
    const dao_json_st *pstBPrev = (NULL != pstBeta) ? dao_json_obj_get(pstBeta, "preview") : NULL;
    CHECK((NULL != pstItems) && (2u == pstItems->u.stArr.uLen) &&
              (DM_FALSE == dao__jarr_has_field(pstItems, "item_type", "draft")),
          "DAO-141(2b) QC all_flows returns only 2 gaps across ti + beta-flow");
    CHECK(NULL == dao_json_obj_get(pstJ, "total_drafts"),
          "DAO-141(2c) QC all_flows omits top-level total_drafts");
    CHECK((NULL != pstBCnt) && (NULL != dao_json_obj_get(pstBCnt, "gaps")) &&
              (NULL == dao_json_obj_get(pstBCnt, "drafts")) &&
              (NULL == dao_json_obj_get(pstBCnt, "for_user")) &&
              (NULL == dao_json_obj_get(pstBCnt, "to_approve")) &&
              (NULL == dao_json_obj_get(pstBCnt, "triggers")),
          "DAO-141(2d) QC all_flows by_flow.counts exposes gaps only");
    CHECK((NULL != pstBPrev) && (NULL != dao_json_obj_get(pstBPrev, "gaps")) &&
              (NULL == dao_json_obj_get(pstBPrev, "for_user")) &&
              (NULL == dao_json_obj_get(pstBPrev, "to_approve")),
          "DAO-141(2e) QC all_flows by_flow.preview exposes gaps only");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  eRc = dao__call(pstTiCtx, &stQc, "dao_queue",
                  "{\"all_flows\":true,\"section\":\"\xe7\xbc\xba\xe5\x8f\xa3\"}", &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ) &&
            (NULL != dao_json_obj_get(pstJ, "items")) &&
            (2u == dao_json_obj_get(pstJ, "items")->u.stArr.uLen),
        "DAO-141(2f) QC all_flows Chinese alias 缺口 ok");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 3. QC blocked on omitted section, all=true, include_quiet=true, non-gap sections, non-string */
  CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stQc, "dao_queue", "{}", NULL),
        "DAO-141(3a) QC omitted section blocked with DAO_ERR_PERMISSION");
  CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stQc, "dao_queue", "{\"all_flows\":true}", NULL),
        "DAO-141(3b) QC all_flows without section blocked with DAO_ERR_PERMISSION");
  CHECK(DAO_ERR_PERMISSION ==
            dao__call(pstTiCtx, &stQc, "dao_queue", "{\"section\":\"gaps\",\"all\":true}", NULL),
        "DAO-141(3c) QC all=true blocked with DAO_ERR_PERMISSION");
  CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stQc, "dao_queue",
                                        "{\"section\":\"gaps\",\"include_quiet\":true}", NULL),
        "DAO-141(3d) QC include_quiet=true blocked with DAO_ERR_PERMISSION");
  CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stQc, "dao_queue", "{\"section\":null}", NULL),
        "DAO-141(3e) QC section=null blocked with DAO_ERR_PERMISSION");
  CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stQc, "dao_queue", "{\"section\":123}", NULL),
        "DAO-141(3f) QC non-string section blocked with DAO_ERR_PERMISSION");
  CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stQc, "dao_queue", "{\"section\":\"\"}", NULL),
        "DAO-141(3g) QC empty section blocked with DAO_ERR_PERMISSION");
  CHECK(DAO_ERR_ARGS == dao__call(pstTiCtx, &stQc, "dao_queue", "{\"section\":\"unknown_x\"}", NULL),
        "DAO-141(3h) QC unknown section rejected with DAO_ERR_ARGS");

  for (uI = 0u; uI < 9u; uI++)
  {
    dao_sb_st stSecArgs;
    dao_sb_init(&stSecArgs);
    (void)dao_sb_appendf(&stSecArgs, "{\"section\":\"%s\"}", apcBlockedSecs[uI]);
    CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stQc, "dao_queue", stSecArgs.pcData, NULL),
          "DAO-141(3i) QC non-gaps section blocked with DAO_ERR_PERMISSION");
    dao_sb_free(&stSecArgs);
  }

  /* 4. Strict role isolation preserved: POST still blocked; QC still blocked on resolve/approve/write */
  CHECK(DAO_ERR_PERMISSION ==
            dao__call(pstTiCtx, &stPost, "dao_queue", "{\"section\":\"gaps\"}", NULL),
        "DAO-141(4a) POST role still blocked on dao_queue section=gaps");
  CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stPost, "dao_queue",
                                        "{\"all_flows\":true,\"section\":\"gaps\"}", NULL),
        "DAO-141(4b) POST role still blocked on dao_queue all_flows section=gaps");
  {
    dao_sb_st stResArgs;
    dao_sb_init(&stResArgs);
    (void)dao_sb_appendf(&stResArgs,
                         "{\"gap\":\"%s\",\"resolution\":\"已落地\",\"note\":\"qc forbid\"}",
                         acGapTi);
    CHECK(DAO_ERR_PERMISSION ==
              dao__call(pstTiCtx, &stQc, "dao_resolve_gap", stResArgs.pcData, NULL),
          "DAO-141(4c) QC still blocked on dao_resolve_gap");
    dao_sb_free(&stResArgs);
  }
  CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stQc, "dao_approve",
                                        "{\"draft\":\"D-001\",\"decision\":\"批准\"}", NULL),
        "DAO-141(4d) QC still blocked on dao_approve");
  CHECK(DAO_ERR_PERMISSION == dao__call(pstTiCtx, &stQc, "dao_write", "{\"draft\":\"D-001\"}", NULL),
        "DAO-141(4e) QC still blocked on dao_write");

  /* 5. Director parity preserved */
  eRc = dao__call(pstTiCtx, &stDir, "dao_queue", "{\"all_flows\":true}", &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ) && (NULL != dao_json_obj_get(pstJ, "total_drafts")),
        "DAO-141(5a) Director all_flows summary parity preserved");
  dao_json_free(pstJ);
  pstJ = NULL;

  dao_ctx_free(pstFlowCtx);
  dao_ctx_free(pstTiCtx);
  dao_actor_free(&stPost);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * DAO-144 Track C (G1227-220726 / V-10..V-13): A-5 起止对称早报与 160000 gitlink 4 守卫
 * ========================================================================== */

static bool_t evf__run_git(dm_in const char *pcDir, dm_in const char *const *ppcArgv)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcCwd = pcDir;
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

static bool_t evf__git_out(dm_in const char *pcDir, dm_in const char *const *ppcArgv,
                           dm_out char *pcOut, dm_in size_t uCap)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;

  pcOut[0] = '\0';
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcCwd = pcDir;
  stCfg.u32TimeoutMs = 5000u;
  stCfg.uMaxOutBytes = 64u * 1024u;
  if ((0 == dao_plat_spawn_sync(&stCfg, &stRes)) && (DM_FALSE == stRes.bTimedOut) &&
      (0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData))
  {
    size_t uL = stRes.stStdout.uLen;
    while ((uL > 0u) && (('\n' == stRes.stStdout.pcData[uL - 1u]) ||
                         ('\r' == stRes.stStdout.pcData[uL - 1u])))
    {
      uL--;
    }
    if (uL >= uCap)
    {
      uL = uCap - 1u;
    }
    memcpy(pcOut, stRes.stStdout.pcData, uL);
    pcOut[uL] = '\0';
    bOk = DM_TRUE;
  }
  dao_spawn_res_free(&stRes);
  return bOk;
}

static void evf__init_git_repo(dm_in const char *pcDir)
{
  const char *aInit[] = {"git", "init", "-q", NULL};
  const char *aName[] = {"git", "config", "user.name", "dao-test", NULL};
  const char *aEmail[] = {"git", "config", "user.email", "dao@example.test", NULL};
  const char *aCrlf[] = {"git", "config", "core.autocrlf", "false", NULL};
  const char *aAdd[] = {"git", "add", ".", NULL};
  const char *aCom[] = {"git", "commit", "-q", "-m", "init", NULL};

  (void)dm_fs_mkdir_p(pcDir, 0755);
  dao__write_file(pcDir, "base.txt", "hello base\n");
  CHECK(DM_TRUE == evf__run_git(pcDir, aInit), "TrackC git init ok");
  CHECK(DM_TRUE == evf__run_git(pcDir, aName), "TrackC git user.name ok");
  CHECK(DM_TRUE == evf__run_git(pcDir, aEmail), "TrackC git user.email ok");
  (void)evf__run_git(pcDir, aCrlf);
  CHECK(DM_TRUE == evf__run_git(pcDir, aAdd), "TrackC git add ok");
  CHECK(DM_TRUE == evf__run_git(pcDir, aCom), "TrackC git commit ok");
}

static void test_dao144_track_c_gitlink_and_early_notice(void)
{
  dao_sb_st stDaoRoot;
  dao_sb_st stWorkRepo;
  dao_sb_st stSubOrigin;
  dao_sb_st stSubInParent;
  dao_sb_st stUninitDir;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev;
  dao_actor_st stQc;
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acSubHead[65];
  char acSubHead2[65];
  char acDevTask[64];
  char acQcTask[64];
  dao_git_dirty_snap_st stSnap;

  dao__tmp_dir("dao144_tc_dao", &stDaoRoot);
  dao__tmp_dir("dao144_tc_work", &stWorkRepo);
  dao__tmp_dir("dao144_tc_suborig", &stSubOrigin);
  dao_sb_init(&stSubInParent);
  dao_sb_init(&stUninitDir);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);

  /* Seed minimal dao repo */
  dao__write_file(stDaoRoot.pcData, "ti/config.toml", "[storage]\ngit_commit = false\n");
  dao__write_file(stDaoRoot.pcData, "yong/code-flow/config.toml", "[storage]\ngit_commit = false\n");
  dao__write_file(
      stDaoRoot.pcData, "yong/code-flow/dao/public/dao-tc-01.md",
      "---\nid: dao-tc-01\nlayer: \xe9\x81\x93\ntitle: TC\nparent: []\nuses: []\n"
      "use_when: tc\nnot_when: none\nproblem_types: [\"p\"]\npreconditions: [\"p1\",\"p2\"]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n# dao-tc-01\n\n## \xe5\x8e\x9f\xe5\x88\x99\n1. a\n\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\n- none\n\n## \xe5\x81\x9a\xe6\xb3\x95\n1. x\n\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\n- ok\n\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\n- ok\n\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\n- err\n\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\n- root\n");

  (void)dao_sb_appendf(&stArt, "%s/out.txt", stDaoRoot.pcData);
  dao__write_file(stDaoRoot.pcData, "out.txt", "artifact\n");

  evf__init_git_repo(stWorkRepo.pcData);
  evf__init_git_repo(stSubOrigin.pcData);
  {
    const char *aRev[] = {"git", "rev-parse", "HEAD", NULL};
    CHECK(DM_TRUE == evf__git_out(stSubOrigin.pcData, aRev, acSubHead, sizeof(acSubHead)),
          "TrackC get suborigin HEAD ok");
  }

  CHECK(DAO_ERR_OK == dao_ctx_open(stDaoRoot.pcData, "code-flow", &pstCtx, &stErr),
        "TrackC open dao ctx ok");
  dao__make_actor(&stDev, DAO_ROLE_POST, "dev-tc", DM_FALSE);
  dao__make_actor(&stQc, DAO_ROLE_QC, "qc-tc", DM_FALSE);

  /* Author a finished dev task in EP-TC1 / S5a to review */
  CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stDev, "dao_start_task",
                                    "{\"episode\":\"EP-TC1\",\"subtask\":\"impl\",\"goal\":\"implement tc1\","
                                    "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5a\"}",
                                    &pstJ, &stErr),
        "TrackC dev start ok");
  (void)snprintf(acDevTask, sizeof(acDevTask), "%s", dao__jstr(pstJ, "task"));
  dao_json_free(pstJ);
  pstJ = NULL;
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-tc-01\"]}", acDevTask);
  CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, NULL, &stErr),
        "TrackC dev select ok");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"quick\":true}", acDevTask,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stDev, "dao_finish", stArgs.pcData, NULL, &stErr),
        "TrackC dev finish ok");

  /* ===== V-10: Untracked nested subrepo ?? llhttp/ -> A5_START_PROBE_UNVERIFIED + symmetric finish/review reason+path ===== */
  {
    dao_sb_st stLlhttp;
    dao_sb_init(&stLlhttp);
    (void)dao_sb_appendf(&stLlhttp, "%s/llhttp", stWorkRepo.pcData);
    evf__init_git_repo(stLlhttp.pcData);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-TC1\",\"subtask\":\"qa-v10\",\"goal\":\"ro qa\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5a\",\"work_cwd\":\"%s\"}",
        stWorkRepo.pcData);
    CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stQc, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "V-10 QC start-task with untracked subrepo succeeds with early notice");
    (void)snprintf(acQcTask, sizeof(acQcTask), "%s", dao__jstr(pstJ, "task"));
    {
      const dao_json_st *pstNotices = dao_json_obj_get(pstJ, "notices");
      bool_t bFoundEarly = DM_FALSE;
      if ((NULL != pstNotices) && (DAO_JSON_ARR == pstNotices->eType))
      {
        size_t uN = 0u;
        for (uN = 0u; uN < pstNotices->u.stArr.uLen; uN++)
        {
          const dao_json_st *pstIt = pstNotices->u.stArr.ppstItems[uN];
          if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) &&
              (NULL != strstr(pstIt->u.pcStr, "A5_START_PROBE_UNVERIFIED")) &&
              (NULL != strstr(pstIt->u.pcStr, "UNTRACKED_DIR_OR_SUBREPO")) &&
              (NULL != strstr(pstIt->u.pcStr, "llhttp")))
          {
            bFoundEarly = DM_TRUE;
          }
        }
      }
      CHECK(DM_TRUE == bFoundEarly,
            "V-10 start-task notices[] emits A5_START_PROBE_UNVERIFIED with exact reason + path");
    }
    dao_json_free(pstJ);
    pstJ = NULL;

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-tc-01\"]}", acQcTask);
    (void)dao__call_err(pstCtx, &stQc, "dao_select_chain", stArgs.pcData, NULL, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"no_output_reason\":\"ro qa\",\"quick\":true,\"work_cwd\":\"%s\"}",
        acQcTask, stWorkRepo.pcData);
    CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stQc, "dao_finish", stArgs.pcData, NULL, &stErr),
          "V-10 QC finish ok");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\"}",
                         acDevTask);
    eRc = dao__call_err(pstCtx, &stQc, "dao_review", stArgs.pcData, NULL, &stErr);
    CHECK((DAO_ERR_PERMISSION == eRc) &&
              (NULL != strstr(stErr.acMessage, "UNTRACKED_DIR_OR_SUBREPO")) &&
              (NULL != strstr(stErr.acMessage, "llhttp")),
          "V-10 review A-5 rejects with exact reason=UNTRACKED_DIR_OR_SUBREPO and path=llhttp");

    (void)dm_fs_rm_rf(stLlhttp.pcData);
    dao_sb_free(&stLlhttp);
  }

  /* ===== V-11 & V-12: Real tracked 160000 gitlink submodule (offset + dirty + UNINIT) ===== */
  {
    char acCacheInfo[160];
    const char *aUpdIdx[] = {"git", "update-index", "--add", "--cacheinfo", acCacheInfo, NULL};
    const char *aComSub[] = {"git", "commit", "-q", "-m", "add gitlinks", NULL};
    const char *aClone[] = {"git", "clone", "-q", stSubOrigin.pcData, NULL, NULL};

    (void)dao_sb_appendf(&stSubInParent, "%s/deps/submod", stWorkRepo.pcData);
    (void)dao_sb_appendf(&stUninitDir, "%s/deps/empty_sub", stWorkRepo.pcData);
    (void)dm_fs_mkdir_p(stUninitDir.pcData, 0755);
    aClone[4] = stSubInParent.pcData;
    CHECK(DM_TRUE == evf__run_git(stWorkRepo.pcData, aClone), "V-11 clone submod into parent ok");

    (void)snprintf(acCacheInfo, sizeof(acCacheInfo), "160000,%s,deps/submod", acSubHead);
    CHECK(DM_TRUE == evf__run_git(stWorkRepo.pcData, aUpdIdx), "V-11 register 160000 deps/submod");
    (void)snprintf(acCacheInfo, sizeof(acCacheInfo), "160000,%s,deps/empty_sub", acSubHead);
    CHECK(DM_TRUE == evf__run_git(stWorkRepo.pcData, aUpdIdx),
          "V-11 register 160000 deps/empty_sub");
    CHECK(DM_TRUE == evf__run_git(stWorkRepo.pcData, aComSub), "V-11 commit gitlinks ok");

    /* Make submod have offset commit + dirty file (pre-existing baseline before QA starts) */
    dao__write_file(stSubInParent.pcData, "sub_a.txt", "v1\n");
    {
      const char *aSName[] = {"git", "config", "user.name", "dao-test", NULL};
      const char *aSEmail[] = {"git", "config", "user.email", "dao@example.test", NULL};
      const char *aSAdd[] = {"git", "add", "sub_a.txt", NULL};
      const char *aSCom[] = {"git", "commit", "-q", "-m", "sub advance", NULL};
      const char *aSRev[] = {"git", "rev-parse", "HEAD", NULL};
      (void)evf__run_git(stSubInParent.pcData, aSName);
      (void)evf__run_git(stSubInParent.pcData, aSEmail);
      CHECK(DM_TRUE == evf__run_git(stSubInParent.pcData, aSAdd), "V-11 sub add ok");
      CHECK(DM_TRUE == evf__run_git(stSubInParent.pcData, aSCom), "V-11 sub commit ok");
      CHECK(DM_TRUE == evf__git_out(stSubInParent.pcData, aSRev, acSubHead2, sizeof(acSubHead2)),
            "V-11 sub new HEAD ok");
    }
    dao__write_file(stSubInParent.pcData, "dirty_in_sub.txt", "baseline dirty\n");

    /* Direct probe check: succeeds and formats 160000:<XY>:<idx>:<sub_head>:<sha> */
    dao_git_dirty_snap_init(&stSnap);
    CHECK(DM_TRUE == dao_probe_collect_git_dirty_hashes(stWorkRepo.pcData, &stSnap),
          "V-11 git dirty probe succeeds on tracked 160000 gitlink with offset + dirty file");
    {
      const char *pcH = dao_kv_get(&stSnap.stHashes, "deps/submod");
      CHECK((NULL != pcH) && (0 == strncmp(pcH, "160000:", 7u)) &&
                (NULL != strstr(pcH, acSubHead)) && (NULL != strstr(pcH, acSubHead2)),
            "V-11 gitlink hash contains 160000 + idx_oid + sub_head + sub_dirty_sha");
    }
    dao_git_dirty_snap_free(&stSnap);

    /* V-11 end-to-end: EP-TC2 dev task + QC read-only session with untouched dirty 160000 gitlink -> PASSES A-5 */
    CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stDev, "dao_start_task",
                                      "{\"episode\":\"EP-TC2\",\"subtask\":\"impl2\",\"goal\":\"implement tc2\","
                                      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5a\"}",
                                      &pstJ, &stErr),
          "V-11 EP-TC2 dev start ok");
    (void)snprintf(acDevTask, sizeof(acDevTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    pstJ = NULL;
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-tc-01\"]}", acDevTask);
    (void)dao__call_err(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, NULL, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"quick\":true}",
                         acDevTask, stArt.pcData);
    (void)dao__call_err(pstCtx, &stDev, "dao_finish", stArgs.pcData, NULL, &stErr);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-TC2\",\"subtask\":\"qa-v11\",\"goal\":\"ro qa gitlink\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5a\",\"work_cwd\":\"%s\"}",
        stWorkRepo.pcData);
    CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stQc, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "V-11 QC start ok on 160000 gitlink");
    (void)snprintf(acQcTask, sizeof(acQcTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    pstJ = NULL;
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-tc-01\"]}", acQcTask);
    (void)dao__call_err(pstCtx, &stQc, "dao_select_chain", stArgs.pcData, NULL, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"no_output_reason\":\"ro qa\",\"quick\":true,\"work_cwd\":\"%s\"}",
        acQcTask, stWorkRepo.pcData);
    CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stQc, "dao_finish", stArgs.pcData, NULL, &stErr),
          "V-11 QC finish ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\"}",
                         acDevTask);
    CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stQc, "dao_review", stArgs.pcData, NULL, &stErr),
          "V-11 untouched 160000 gitlink passes A-5 read-only isolation");

    /* V-12: Edit 1 byte inside 160000 gitlink during QC session -> A-5 MUST BLOCK */
    CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stDev, "dao_start_task",
                                      "{\"episode\":\"EP-TC3\",\"subtask\":\"impl3\",\"goal\":\"implement tc3\","
                                      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5a\"}",
                                      &pstJ, &stErr),
          "V-12 EP-TC3 dev start ok");
    (void)snprintf(acDevTask, sizeof(acDevTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    pstJ = NULL;
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-tc-01\"]}", acDevTask);
    (void)dao__call_err(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, NULL, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"quick\":true}",
                         acDevTask, stArt.pcData);
    (void)dao__call_err(pstCtx, &stDev, "dao_finish", stArgs.pcData, NULL, &stErr);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-TC3\",\"subtask\":\"qa-v12\",\"goal\":\"ro qa tamper\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5a\",\"work_cwd\":\"%s\"}",
        stWorkRepo.pcData);
    CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stQc, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "V-12 QC start ok");
    (void)snprintf(acQcTask, sizeof(acQcTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    pstJ = NULL;
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-tc-01\"]}", acQcTask);
    (void)dao__call_err(pstCtx, &stQc, "dao_select_chain", stArgs.pcData, NULL, &stErr);

    /* Tamper 1 byte inside submodule! */
    dao__write_file(stSubInParent.pcData, "dirty_in_sub.txt", "baseline dirtX\n");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"no_output_reason\":\"ro qa\",\"quick\":true,\"work_cwd\":\"%s\"}",
        acQcTask, stWorkRepo.pcData);
    (void)dao__call_err(pstCtx, &stQc, "dao_finish", stArgs.pcData, NULL, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\"}",
                         acDevTask);
    CHECK(DAO_ERR_PERMISSION ==
              dao__call_err(pstCtx, &stQc, "dao_review", stArgs.pcData, NULL, &stErr),
          "V-12 1-byte edit inside 160000 gitlink during QA blocked by A-5");

    /* V-11b: Strict UNINIT (0 entries in deps/empty_sub) when staged -> 160000:<XY>:<idx>:UNINIT */
    {
      char acUpdUninit[160];
      const char *aStageUninit[] = {"git", "update-index", "--cacheinfo", acUpdUninit, NULL};
      (void)snprintf(acUpdUninit, sizeof(acUpdUninit), "160000,%s,deps/empty_sub", acSubHead2);
      CHECK(DM_TRUE == evf__run_git(stWorkRepo.pcData, aStageUninit),
            "V-11b stage UNINIT gitlink pointer ok");
      dao_git_dirty_snap_init(&stSnap);
      CHECK(DM_TRUE == dao_probe_collect_git_dirty_hashes(stWorkRepo.pcData, &stSnap),
            "V-11b probe succeeds with strictly 0-entry UNINIT gitlink");
      {
        const char *pcU = dao_kv_get(&stSnap.stHashes, "deps/empty_sub");
        CHECK((NULL != pcU) && (NULL != strstr(pcU, ":UNINIT")),
              "V-11b strictly 0-entry gitlink hashes as 160000:<XY>:<idx>:UNINIT");
      }
      dao_git_dirty_snap_free(&stSnap);

      /* V-13(1): Guard ④ non-empty dir without .git (tries to penetrate parent repo) -> GITLINK_UNVERIFIED */
      dao__write_file(stUninitDir.pcData, "sneaky.txt", "not empty\n");
      dao_git_dirty_snap_init(&stSnap);
      CHECK((DM_FALSE == dao_probe_collect_git_dirty_hashes(stWorkRepo.pcData, &stSnap)) &&
                (0 == strcmp(stSnap.acFailReason, "GITLINK_UNVERIFIED")) &&
                (0 == strcmp(stSnap.acFailPath, "deps/empty_sub")),
            "V-13(1) non-empty 160000 dir without .git fails closed with GITLINK_UNVERIFIED");
      dao_git_dirty_snap_free(&stSnap);
      (void)dm_fs_rm_rf(stUninitDir.pcData);
      (void)dm_fs_mkdir_p(stUninitDir.pcData, 0755);
    }

    /* V-13(2): Guard ③ >16 dirty files inside 160000 submodule -> GITLINK_MAX_FILES_EXCEEDED */
    {
      int iF = 0;
      char acFn[32];
      for (iF = 0; iF < 17; iF++)
      {
        (void)snprintf(acFn, sizeof(acFn), "extra_%02d.txt", iF);
        dao__write_file(stSubInParent.pcData, acFn, "x\n");
      }
      dao_git_dirty_snap_init(&stSnap);
      CHECK((DM_FALSE == dao_probe_collect_git_dirty_hashes(stWorkRepo.pcData, &stSnap)) &&
                (0 == strcmp(stSnap.acFailReason, "GITLINK_MAX_FILES_EXCEEDED")),
            "V-13(2) >16 dirty files in gitlink fails closed with GITLINK_MAX_FILES_EXCEEDED");
      dao_git_dirty_snap_free(&stSnap);
      for (iF = 0; iF < 17; iF++)
      {
        dao_sb_st stRm;
        dao_sb_init(&stRm);
        (void)dao_sb_appendf(&stRm, "%s/extra_%02d.txt", stSubInParent.pcData, iF);
        (void)dao_plat_remove_file(stRm.pcData);
        dao_sb_free(&stRm);
      }
    }

    /* V-13(3): Guard ③ nested subrepo/dir inside 160000 submodule -> GITLINK_NESTED_UNSUPPORTED */
    {
      dao_sb_st stNested;
      dao_sb_init(&stNested);
      (void)dao_sb_appendf(&stNested, "%s/nested_sub", stSubInParent.pcData);
      evf__init_git_repo(stNested.pcData);
      dao_git_dirty_snap_init(&stSnap);
      CHECK((DM_FALSE == dao_probe_collect_git_dirty_hashes(stWorkRepo.pcData, &stSnap)) &&
                (0 == strcmp(stSnap.acFailReason, "GITLINK_NESTED_UNSUPPORTED")),
            "V-13(3) nested subrepo inside gitlink fails closed with GITLINK_NESTED_UNSUPPORTED");
      dao_git_dirty_snap_free(&stSnap);
      (void)dm_fs_rm_rf(stNested.pcData);
      dao_sb_free(&stNested);
    }
  }

  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  dao_actor_free(&stQc);
  (void)dm_fs_rm_rf(stDaoRoot.pcData);
  (void)dm_fs_rm_rf(stWorkRepo.pcData);
  (void)dm_fs_rm_rf(stSubOrigin.pcData);
  dao_sb_free(&stArt);
  dao_sb_free(&stArgs);
  dao_sb_free(&stUninitDir);
  dao_sb_free(&stSubInParent);
  dao_sb_free(&stSubOrigin);
  dao_sb_free(&stWorkRepo);
  dao_sb_free(&stDaoRoot);
  return;
}

/* ==========================================================================
 * 15. DAO-147 Train 1 引擎综合单测（V-01 ~ V-09 全矩阵覆盖）
 * ========================================================================== */

static void test_dao147_t1_engine_suite(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDir;
  dao_actor_st stQc;
  dao_actor_st stPost;
  dao_json_st *pstJ = NULL;

  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·d147", DM_FALSE);
  dao__make_actor(&stQc, DAO_ROLE_QC, "质检·d147", DM_FALSE);
  dao__make_actor(&stPost, DAO_ROLE_POST, "画面·d147", DM_FALSE);

  /* ---- V-01 (F1): bExplore on review + na_penalty_below (default 0.0 vs 0.25 all-N/A) ---- */
  {
    dao_config_st stCfg;
    dao_lib_st stLib;
    dao_record_store_st stStore;
    dao_event_list_st stEvs;
    dao_load_report_st stRep;
    dao_state_st stState;
    dao_scores_st stScores;
    dao_sb_st stRecDir;
    int64 i64Now = dao_plat_now_ms();
    double dFixedScore = 0.0;
    double dInnovScore = 0.0;
    double dUseNoPen = 0.0;
    double dUseWithPen = 0.0;

    dao__tmp_dir("dao_147_v01", &stRoot);
    dao__seed_base_repo(stRoot.pcData, NULL);
    /* Fixed task using qi-asset-bgm + innovative task using qi-render, identical QC P1 reject */
    dao__append_raw_ev(stRoot.pcData, i64Now - 5000, "task_started", "T-FIX",
                       "{\"episode\":\"ep1\",\"subtask\":\"f\",\"goal\":\"g\",\"kind\":\"固定\","
                       "\"domain\":\"用\",\"post\":\"画面·d147\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 4900, "selected", "T-FIX",
                       "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-asset-bgm\",\"version\":1,"
                       "\"reason\":\"r\",\"expected\":\"e\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 4800, "backfilled", "T-FIX",
                       "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"ok\","
                       "\"evidence\":[],\"checklist\":{},\"not_applicable\":{\"qi-asset-bgm\":[1,2,3]}}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 4700, "finished", "T-FIX",
                       "{\"outputs\":[],\"no_output_reason\":\"ok\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 4600, "reviewed", "T-FIX",
                       "{\"id\":\"R-FIX\",\"src\":\"qc\",\"task\":\"T-FIX\",\"pass\":false,"
                       "\"rating\":2,\"note\":\"p\",\"problem\":{\"phenomenon\":\"响度错\","
                       "\"reason\":\"卡写错了\",\"card\":\"qi-asset-bgm\",\"level\":\"P1\"}}");

    dao__append_raw_ev(stRoot.pcData, i64Now - 4000, "task_started", "T-INN",
                       "{\"episode\":\"ep1\",\"subtask\":\"i\",\"goal\":\"g\",\"kind\":\"创新\","
                       "\"domain\":\"用\",\"post\":\"画面·d147\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 3900, "selected", "T-INN",
                       "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-render\",\"version\":1,"
                       "\"reason\":\"r\",\"expected\":\"e\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 3800, "backfilled", "T-INN",
                       "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"ok\","
                       "\"evidence\":[],\"checklist\":{}}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 3700, "finished", "T-INN",
                       "{\"outputs\":[],\"no_output_reason\":\"ok\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 3600, "reviewed", "T-INN",
                       "{\"id\":\"R-INN\",\"src\":\"qc\",\"task\":\"T-INN\",\"pass\":false,"
                       "\"rating\":2,\"note\":\"p\",\"problem\":{\"phenomenon\":\"渲染错\","
                       "\"reason\":\"卡写错了\",\"card\":\"qi-render\",\"level\":\"P1\"}}");

    dao_err_clear(&stErr);
    dao_sb_init(&stRecDir);
    CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr), "V-01 cfg load");
    CHECK(0.0 == stCfg.stScore.dNaPenaltyBelow, "V-01 default na_penalty_below == 0.0");
    dao_resolve_records_dir(stRoot.pcData, &stCfg, "demo", &stRecDir);
    CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "V-01 lib load");
    CHECK(DAO_ERR_OK == dao_records_store_init(stRecDir.pcData, "t", &stStore), "V-01 store");
    CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr), "V-01 load evs");
    CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "V-01 fold");
    CHECK(DAO_ERR_OK == dao_score_compute(&stLib, &stState, &stCfg, &stScores), "V-01 score 0.0");
    {
      const dao_card_score_st *pstFix = dao_scores_find(&stScores, "qi-asset-bgm");
      const dao_card_score_st *pstInn = dao_scores_find(&stScores, "qi-render");
      CHECK((NULL != pstFix) && (NULL != pstInn), "V-01 both cards scored");
      if ((NULL != pstFix) && (NULL != pstInn))
      {
        dFixedScore = pstFix->dScore;
        dInnovScore = pstInn->dScore;
        dUseNoPen = pstFix->adDims[2];
        CHECK(dInnovScore > dFixedScore, "V-01 innovative task review gets 0.3x exploration discount");
        CHECK(dUseNoPen >= 70.0, "V-01 na_penalty_below=0.0 gives 0 penalty on all-N/A checklist");
      }
    }
    dao_scores_free(&stScores);

    /* Now enable na_penalty_below=0.25 and verify all-N/A checklist penalizes USE dim (#120 P2-1) */
    stCfg.stScore.dNaPenaltyBelow = 0.25;
    CHECK(DAO_ERR_OK == dao_score_compute(&stLib, &stState, &stCfg, &stScores), "V-01 score 0.25");
    {
      const dao_card_score_st *pstFix = dao_scores_find(&stScores, "qi-asset-bgm");
      if (NULL != pstFix)
      {
        dUseWithPen = pstFix->adDims[2];
        CHECK(dUseWithPen < dUseNoPen,
              "V-01 (#120 P2-1) na_penalty_below=0.25 penalizes USE dim on all-N/A card");
      }
    }
    dao_scores_free(&stScores);
    dao_state_free(&stState);
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);
    dao_records_store_free(&stStore);
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
    dao_sb_free(&stRecDir);
    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stRoot);
  }

  /* ---- V-02 (F2) & V-03 (F3): 0 leaf chain penalty, require_ext_for_good, 2x P1->WEAK, self_min clamp ---- */
  {
    dao_config_st stCfg;
    dao_score_engine_st stEng;
    dao_score_ev_st stEv;
    dao_lib_st stLib;
    dao_record_store_st stStore;
    dao_event_list_st stEvs;
    dao_load_report_st stRep;
    dao_state_st stState;
    dao_scores_st stScores;
    dao_sb_st stRecDir;
    int64 i64Now = dao_plat_now_ms();
    int iK = 0;

    dao__tmp_dir("dao_147_v02_03", &stRoot);
    dao__write_file(stRoot.pcData, "ti/config.toml",
                    "git_commit = false\n"
                    "[score]\nprior = 60.0\nself_min = 0.20\nclean = 0.15\ninflate = 0.7\n"
                    "require_ext_for_good = true\n"
                    "[score.source]\nself = 0.15\n"
                    "[score.bands]\ngood = 80.0\nok = 60.0\ndoubt = 50.0\n"
                    "[score.strength]\ndao = 8.0\nfa = 6.0\nshu = 4.0\nqi = 3.0\nshi = 5.0\n"
                    "[score.min_uses]\nqi = 3\n");
    dao__write_file(stRoot.pcData, "yong/demo/config.toml", "role_order = [\"画面\"]\n");
    dao__write_file(stRoot.pcData, "yong/demo/qi/public/qi-self.md",
                    "---\nid: qi-self\nlayer: 器\nmode: 固定\ntitle: 自评测试器\n"
                    "use_when: 测试\nnot_when: 无\nproblem_types: [音频]\n"
                    "preconditions:\n  - p1\n  - p2\nlifecycle: 在用\nversion: 1\n---\n"
                    "# 自评测试器\n\n## 执行清单\n- [ ] 检查A\n- [ ] 检查B\n");
    dao__write_file(stRoot.pcData, "yong/demo/qi/public/qi-fail2.md",
                    "---\nid: qi-fail2\nlayer: 器\nmode: 固定\ntitle: 淘汰测试器\n"
                    "use_when: 淘汰\nnot_when: 无\nproblem_types: [崩溃]\n"
                    "preconditions:\n  - p1\n  - p2\nlifecycle: 在用\nversion: 1\n---\n"
                    "# 淘汰测试器\n\n## 执行清单\n- [ ] 步骤1\n- [ ] 步骤2\n");

    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr), "V-03 cfg load");
    CHECK(stCfg.stScore.dSelfMin <= 0.15 + 1e-9,
          "V-03 F3 self_min=0.20 clamped to self=0.15 on load");

    /* Monotonic bInflate guard test */
    stCfg.stScore.dSelfMin = 0.05;
    dao_score_engine_init(DAO_LAYER_QI, &stCfg.stScore, &stEng);
    memset(&stEv, 0, sizeof(stEv));
    stEv.eSrc = DAO_SRC_NONE;
    stEv.bInflate = DM_TRUE;
    {
      double dPrev = stEng.dSelfW;
      for (iK = 0; iK < 5; iK++)
      {
        (void)dao_score_engine_apply(&stEng, &stEv, &stCfg.stScore);
        CHECK(stEng.dSelfW <= dPrev + 1e-12, "V-03 dSelfW strictly non-increasing under bInflate");
        dPrev = stEng.dSelfW;
      }
      CHECK((stEng.dSelfW >= 0.05 - 1e-9) && (stEng.dSelfW <= 0.05 + 1e-9),
            "V-03 dSelfW floors at self_min=0.05");
    }

    /* 10 self-only effect=5 tasks on qi-self + 1 unattributed QA fail -> cap at OK, 0 EFF/STAB drop, u32Ext==0, dSelfW compressed */
    for (iK = 0; iK < 10; iK++)
    {
      char acTid[32];
      (void)snprintf(acTid, sizeof(acTid), "T-SELF-%d", iK);
      dao__append_raw_ev(stRoot.pcData, i64Now - 50000 + (iK * 1000), "task_started", acTid,
                         "{\"episode\":\"ep1\",\"subtask\":\"s\",\"goal\":\"g\",\"kind\":\"固定\","
                         "\"domain\":\"用\",\"post\":\"画面·d147\"}");
      dao__append_raw_ev(stRoot.pcData, i64Now - 49900 + (iK * 1000), "selected", acTid,
                         "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-self\",\"version\":1,"
                         "\"reason\":\"r\",\"expected\":\"e\"}");
      dao__append_raw_ev(stRoot.pcData, i64Now - 49800 + (iK * 1000), "backfilled", acTid,
                         "{\"achieved\":\"达到\",\"effect\":5,\"result\":\"ok\","
                         "\"evidence\":[],\"checklist\":{\"qi-self\":[1,2]}}");
      dao__append_raw_ev(stRoot.pcData, i64Now - 49700 + (iK * 1000), "finished", acTid,
                         "{\"outputs\":[],\"no_output_reason\":\"ok\"}");
    }
    dao__append_raw_ev(stRoot.pcData, i64Now - 30000, "reviewed", "T-SELF-9",
                       "{\"id\":\"R-UNATTR\",\"src\":\"qc\",\"task\":\"T-SELF-9\",\"pass\":false,"
                       "\"note\":\"完全无关无匹配现象zzz\",\"problem\":{\"phenomenon\":\"完全无关无匹配现象zzz\","
                       "\"reason\":\"卡写错了\",\"level\":\"P1\"}}");

    /* 3 uses + 2 explicit card=qi-fail2 QC P1 rejections -> DAO_GRADE_WEAK (<47.0) */
    for (iK = 0; iK < 3; iK++)
    {
      char acTid[32];
      char acStartDat[256];
      (void)snprintf(acTid, sizeof(acTid), "T-F2-%d", iK);
      (void)snprintf(acStartDat, sizeof(acStartDat),
                     "{\"episode\":\"ep2\",\"subtask\":\"f-%d\",\"goal\":\"g\",\"kind\":\"固定\","
                     "\"domain\":\"用\",\"post\":\"画面·d147\"}",
                     iK);
      dao__append_raw_ev(stRoot.pcData, i64Now - 20000 + (iK * 1000), "task_started", acTid,
                         acStartDat);
      dao__append_raw_ev(stRoot.pcData, i64Now - 19900 + (iK * 1000), "selected", acTid,
                         "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-fail2\",\"version\":1,"
                         "\"reason\":\"r\",\"expected\":\"e\"}");
      dao__append_raw_ev(stRoot.pcData, i64Now - 19800 + (iK * 1000), "backfilled", acTid,
                         "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"ok\","
                         "\"evidence\":[],\"checklist\":{}}");
      dao__append_raw_ev(stRoot.pcData, i64Now - 19700 + (iK * 1000), "finished", acTid,
                         "{\"outputs\":[],\"no_output_reason\":\"ok\"}");
      if (iK < 2)
      {
        char acRev[384];
        (void)snprintf(acRev, sizeof(acRev),
                       "{\"id\":\"R-F2-%d\",\"src\":\"qc\",\"task\":\"%s\",\"pass\":false,"
                       "\"note\":\"bad\",\"problem\":{\"phenomenon\":\"崩溃%d\","
                       "\"reason\":\"卡写错了\",\"card\":\"qi-fail2\",\"level\":\"P1\"}}",
                       iK, acTid, iK);
        dao__append_raw_ev(stRoot.pcData, i64Now - 19600 + (iK * 1000), "reviewed", acTid, acRev);
      }
    }

    dao_sb_init(&stRecDir);
    dao_resolve_records_dir(stRoot.pcData, &stCfg, "demo", &stRecDir);
    CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "V-02 lib load");
    CHECK(DAO_ERR_OK == dao_records_store_init(stRecDir.pcData, "t", &stStore), "V-02 store");
    CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr), "V-02 load evs");
    CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "V-02 fold");
    CHECK(DAO_ERR_OK == dao_score_compute(&stLib, &stState, &stCfg, &stScores), "V-02 score");
    {
      const dao_card_score_st *pstSelf = dao_scores_find(&stScores, "qi-self");
      const dao_card_score_st *pstFail2 = dao_scores_find(&stScores, "qi-fail2");
      CHECK(NULL != pstSelf, "V-02 qi-self scored");
      if (NULL != pstSelf)
      {
        CHECK(DAO_GRADE_OK == pstSelf->eState,
              "V-02 require_ext_for_good caps self-only 10x5 card at OK (not GOOD)");
        CHECK(DM_FALSE == pstSelf->bRated,
              "V-02 unattributed review pure-inflate does NOT increment u32Ext");
        CHECK(pstSelf->dSelfWeight < 0.15, "V-02 unattributed review compresses dSelfWeight");
        CHECK(pstSelf->adDims[0] >= 65.0,
              "V-02 0 leaf chain penalty keeps EFF dim untouched by unattributed review");
      }
      CHECK(NULL != pstFail2, "V-02 qi-fail2 scored");
      if (NULL != pstFail2)
      {
        if (!((DAO_GRADE_WEAK == pstFail2->eState) && (pstFail2->dScore < 47.0)))
        {
          (void)fprintf(stderr,
                        "[DIAG V-02] qi-fail2 score=%.2f state=%d uses=%u dims=%.1f/%.1f/%.1f/%.1f\n",
                        pstFail2->dScore, (int)pstFail2->eState, (unsigned)pstFail2->u32Uses,
                        pstFail2->adDims[0], pstFail2->adDims[1], pstFail2->adDims[2],
                        pstFail2->adDims[3]);
        }
        CHECK((DAO_GRADE_WEAK == pstFail2->eState) && (pstFail2->dScore < 47.0),
              "V-02 2x explicit QC P1 rejects drive qi-fail2 into DAO_GRADE_WEAK (<47.0)");
      }
    }
    dao_scores_free(&stScores);
    dao_state_free(&stState);
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);
    dao_records_store_free(&stStore);
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
    dao_sb_free(&stRecDir);
    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stRoot);
  }

  /* ---- V-04 (F4): DAO_LAYER_SHI exemption + min_flow_tasks + flow_owned_only + dual clock ---- */
  {
    dao_config_st stCfg;
    dao_lib_st stLib;
    dao_record_store_st stStore;
    dao_event_list_st stEvs;
    dao_load_report_st stRep;
    dao_state_st stState;
    dao_scores_st stScores;
    dao_sb_st stRecDir;
    int64 i64Now = dao_plat_now_ms();
    int iT = 0;

    dao__tmp_dir("dao_147_v04", &stRoot);
    dao__write_file(stRoot.pcData, "ti/config.toml",
                    "git_commit = false\n"
                    "[score]\nprior = 70.0\nlong_unused_days = 21\n"
                    "long_unused_min_flow_tasks = 20\nlong_unused_task_window = 60\n"
                    "long_unused_flow_owned_only = true\n");
    dao__write_file(stRoot.pcData, "ti/qi/public/qi-ti-unused.md",
                    "---\nid: qi-ti-unused\nlayer: 器\nmode: 固定\ntitle: 体未用卡\n"
                    "use_when: a\nnot_when: b\nproblem_types: [c]\n"
                    "preconditions:\n  - p1\n  - p2\nlifecycle: 在用\nversion: 1\n---\n# ti\n");
    dao__write_file(stRoot.pcData, "yong/demo/config.toml", "role_order = [\"画面\"]\n");
    dao__write_file(stRoot.pcData, "yong/demo/shi/public/shi-active.md",
                    "---\nid: shi-active\nlayer: 势\nmode: 固定\ntitle: 势入口卡\n"
                    "use_when: a\nnot_when: b\nproblem_types: [c]\n"
                    "preconditions:\n  - p1\n  - p2\nlifecycle: 在用\nversion: 1\n---\n# shi\n");
    dao__write_file(stRoot.pcData, "yong/demo/qi/public/qi-used.md",
                    "---\nid: qi-used\nlayer: 器\nmode: 固定\ntitle: 在用器\n"
                    "use_when: a\nnot_when: b\nproblem_types: [c]\n"
                    "preconditions:\n  - p1\n  - p2\nlifecycle: 在用\nversion: 1\n---\n# u\n");
    dao__write_file(stRoot.pcData, "yong/demo/qi/public/qi-demo-unused.md",
                    "---\nid: qi-demo-unused\nlayer: 器\nmode: 固定\ntitle: 流内未用器\n"
                    "use_when: a\nnot_when: b\nproblem_types: [c]\n"
                    "preconditions:\n  - p1\n  - p2\nlifecycle: 在用\nversion: 1\n---\n# nu\n");

    /* 5 finished tasks spanning 30 days (< 20 min_flow_tasks -> 0 unused alerts) */
    for (iT = 0; iT < 5; iT++)
    {
      char acTid[32];
      int64 i64Ts = i64Now - ((30LL - (int64)iT) * 86400000LL);
      (void)snprintf(acTid, sizeof(acTid), "T-LOW-%d", iT);
      dao__append_raw_ev(stRoot.pcData, i64Ts, "task_started", acTid,
                         "{\"episode\":\"ep1\",\"subtask\":\"s\",\"goal\":\"g\",\"kind\":\"固定\","
                         "\"domain\":\"用\",\"post\":\"画面·d147\"}");
      dao__append_raw_ev(stRoot.pcData, i64Ts + 10, "selected", acTid,
                         "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-used\",\"version\":1,"
                         "\"reason\":\"r\",\"expected\":\"e\"}");
      dao__append_raw_ev(stRoot.pcData, i64Ts + 20, "backfilled", acTid,
                         "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"ok\","
                         "\"evidence\":[],\"checklist\":{}}");
      dao__append_raw_ev(stRoot.pcData, i64Ts + 30, "finished", acTid,
                         "{\"outputs\":[],\"no_output_reason\":\"ok\"}");
    }
    dao_err_clear(&stErr);
    dao_sb_init(&stRecDir);
    CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr), "V-04 cfg");
    dao_resolve_records_dir(stRoot.pcData, &stCfg, "demo", &stRecDir);
    CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "V-04 lib");
    CHECK(DAO_ERR_OK == dao_records_store_init(stRecDir.pcData, "t", &stStore), "V-04 store");
    CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr), "V-04 evs");
    CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "V-04 fold");
    CHECK(DAO_ERR_OK == dao_score_compute(&stLib, &stState, &stCfg, &stScores), "V-04 score <20");
    {
      const dao_card_score_st *pstNu = dao_scores_find(&stScores, "qi-demo-unused");
      CHECK((NULL != pstNu) && (DM_FALSE == pstNu->bLongUnused),
            "V-04 <20 finished tasks suppresses long_unused");
    }
    dao_scores_free(&stScores);
    dao_state_free(&stState);
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);

    /* Add 16 more finished tasks (total 21 >= 20, span 25d > 21d) */
    for (iT = 5; iT < 21; iT++)
    {
      char acTid[32];
      int64 i64Ts = i64Now - ((29LL - (int64)iT) * 86400000LL);
      (void)snprintf(acTid, sizeof(acTid), "T-ACT-%d", iT);
      dao__append_raw_ev(stRoot.pcData, i64Ts, "task_started", acTid,
                         "{\"episode\":\"ep1\",\"subtask\":\"s\",\"goal\":\"g\",\"kind\":\"固定\","
                         "\"domain\":\"用\",\"post\":\"画面·d147\"}");
      dao__append_raw_ev(stRoot.pcData, i64Ts + 10, "selected", acTid,
                         "{\"how\":\"选定\",\"layer\":\"器\",\"card\":\"qi-used\",\"version\":1,"
                         "\"reason\":\"r\",\"expected\":\"e\"}");
      dao__append_raw_ev(stRoot.pcData, i64Ts + 20, "backfilled", acTid,
                         "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"ok\","
                         "\"evidence\":[],\"checklist\":{}}");
      dao__append_raw_ev(stRoot.pcData, i64Ts + 30, "finished", acTid,
                         "{\"outputs\":[],\"no_output_reason\":\"ok\"}");
    }
    CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr), "V-04 evs 21");
    CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "V-04 fold 21");
    CHECK(DAO_ERR_OK == dao_score_compute(&stLib, &stState, &stCfg, &stScores), "V-04 score 21");
    {
      const dao_card_score_st *pstShi = dao_scores_find(&stScores, "shi-active");
      const dao_card_score_st *pstTi = dao_scores_find(&stScores, "qi-ti-unused");
      const dao_card_score_st *pstNu = dao_scores_find(&stScores, "qi-demo-unused");
      CHECK((NULL != pstShi) && (DM_FALSE == pstShi->bLongUnused),
            "V-04 DAO_LAYER_SHI card always exempt from bLongUnused");
      CHECK((NULL != pstTi) && (DM_FALSE == pstTi->bLongUnused),
            "V-04 ti/ card exempt in yong/demo when flow_owned_only=true");
      CHECK((NULL != pstNu) && (DM_TRUE == pstNu->bLongUnused),
            "V-04 yong/demo unused qi card flagged bLongUnused on active flow");
    }
    dao_scores_free(&stScores);
    dao_state_free(&stState);
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);
    dao_records_store_free(&stStore);
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
    dao_sb_free(&stRecDir);
    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stRoot);
  }

  /* ---- V-05 (Bug B): 3 sequential substantive writes on fa-plan -> exactly 1 上层改了 per descendant ---- */
  {
    int64 i64Now = dao_plat_now_ms();
    dao__tmp_dir("dao_147_v05", &stRoot);
    dao__seed_base_repo(stRoot.pcData, "quiet_triggers = []\n");
    dao__append_raw_ev(stRoot.pcData, i64Now - 3000, "written", NULL,
                       "{\"draft\":\"D-U1\",\"card\":\"fa-plan\",\"path\":\"fa-plan.md\","
                       "\"from_version\":1,\"to_version\":2,\"change\":\"实质\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 2000, "written", NULL,
                       "{\"draft\":\"D-U2\",\"card\":\"fa-plan\",\"path\":\"fa-plan.md\","
                       "\"from_version\":2,\"to_version\":3,\"change\":\"实质\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 1000, "written", NULL,
                       "{\"draft\":\"D-U3\",\"card\":\"fa-plan\",\"path\":\"fa-plan.md\","
                       "\"from_version\":3,\"to_version\":4,\"change\":\"实质\"}");
    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "V-05 open");
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue", "{\"all\":true}", &pstJ),
          "V-05 queue");
    {
      const dao_json_st *pstTrg = dao_json_obj_get(pstJ, "triggers");
      size_t uShuCnt = 0u;
      bool_t bHasV4 = DM_FALSE;
      size_t uI = 0u;
      for (uI = 0u; (NULL != pstTrg) && (uI < pstTrg->u.stArr.uLen); uI++)
      {
        const dao_json_st *pstR = pstTrg->u.stArr.ppstItems[uI];
        const char *pcK = dao__jstr(pstR, "kind");
        const char *pcKey = dao__jstr(pstR, "key");
        if ((NULL != pcK) && (0 == strcmp(pcK, "上层改了")) && (NULL != pcKey) &&
            (NULL != strstr(pcKey, "shu-cut:fa-plan:")))
        {
          uShuCnt++;
          if (0 == strcmp(pcKey, "trg:上层改了:shu-cut:fa-plan:v4"))
          {
            bHasV4 = DM_TRUE;
          }
        }
      }
      CHECK((1u == uShuCnt) && (DM_TRUE == bHasV4),
            "V-05 Bug B: 3 substantive upper writes yield exactly 1 上层改了 (latest v4 only)");
    }
    dao_json_free(pstJ);
    dao_ctx_free(pstCtx);
    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stRoot);
  }

  /* ---- V-06 (R-1 & R-2): card=none at finish+review, no reattribution_required, R-2 explicit card ---- */
  {
    dao_sb_st stArgs;
    dao_sb_init(&stArgs);
    dao__tmp_dir("dao_147_v06", &stRoot);
    dao__seed_base_repo(stRoot.pcData, NULL);
    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "V-06 open");

    /* Start + select + finish with effect=2 and problem.card="none" (R-1 finish entry!) */
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_start_task",
                                  "{\"episode\":\"ep6\",\"subtask\":\"subtask_v06\",\"goal\":\"test finish card none\","
                                  "\"kind\":\"固定\",\"domain\":\"用\"}",
                                  &pstJ),
          "V-06 start T1");
    {
      char acTid[64];
      (void)snprintf(acTid, sizeof(acTid), "%s", dao__jstr(pstJ, "task"));
      dao_json_free(pstJ);

      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\",\"qi-asset-bgm\"]}",
                           acTid);
      CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &pstJ),
            "V-06 select chain");
      dao_json_free(pstJ);

      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"no_output_reason\":\"test finish card=none\",\"achieved\":\"部分\","
          "\"effect\":2,\"result\":\"pure impl typo\",\"evidence\":[\"yong/demo/evidence.txt\"],"
          "\"checklist\":{\"dao-root\":[1,2,3],\"fa-plan\":[1,2,3],\"shu-cut\":[1,2,3],"
          "\"qi-asset-bgm\":[1,2,3]},"
          "\"problem\":{\"phenomenon\":\"拼写错\",\"reason\":\"没照卡做\",\"card\":\"none\","
          "\"answers\":{\"visible\":\"可复现\",\"scope\":\"局部\",\"card_itself\":false}}}",
          acTid);
      dao_err_clear(&stErr);
      CHECK(DAO_ERR_OK == dao__call_err(pstCtx, &stPost, "dao_finish", stArgs.pcData, &pstJ, &stErr),
            "V-06 R-1 dao_finish accepts problem.card=none without DAO_ERR_NOT_FOUND");
      if ('\0' != stErr.acMessage[0])
      {
        (void)fprintf(stderr, "[DIAG V-06 finish] %s\n", stErr.acMessage);
      }
      dao_json_free(pstJ);

      /* R-1 review entry: card="none" and card="无卡责任" both pass validation, 0 judgment, no reattribution_required */
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"verdict\":\"退回\",\"note\":\"impl bug 1\","
          "\"problem\":{\"phenomenon\":\"空指针1\",\"reason\":\"没照卡做\",\"level\":\"P1\",\"card\":\"none\"}}",
          acTid);
      CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstJ),
            "V-06 R-1 dao_review accepts problem.card=none");
      CHECK(NULL == dao_json_obj_get(pstJ, "attribution_hint"),
            "V-06 explicit card=none suppresses attribution_hint");
      CHECK(NULL == dao_json_obj_get(pstJ, "reattribution_required"),
            "V-06 R-1 explicit card=none does not trigger reattribution_required (1st)");
      dao_json_free(pstJ);

      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"verdict\":\"退回\",\"note\":\"impl bug 2\","
          "\"problem\":{\"phenomenon\":\"空指针2\",\"reason\":\"没照卡做\",\"level\":\"P1\",\"card\":\"无卡责任\"}}",
          acTid);
      CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstJ),
            "V-06 R-1 dao_review accepts problem.card=无卡责任");
      CHECK(NULL == dao_json_obj_get(pstJ, "reattribution_required"),
            "V-06 R-1 repeated explicit card=无卡责任 skips reattribution_required");
      dao_json_free(pstJ);

      /* Missing card in failed review -> returns attribution_hint */
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"verdict\":\"退回\",\"note\":\"missing card\","
          "\"problem\":{\"phenomenon\":\"未指定卡现象xyz\",\"reason\":\"卡写错了\",\"level\":\"P1\"}}",
          acTid);
      CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstJ),
            "V-06 review without card succeeds");
      CHECK(NULL != dao__jstr(pstJ, "attribution_hint"),
            "V-06 failed review missing card returns attribution_hint");
      dao_json_free(pstJ);
    }

    /* R-2 direct unit checks on dao_attr_evaluate (explicit card, omitted reason) */
    {
      dao_config_st stCfg;
      dao_lib_st stLib;
      dao_task_st stTask;
      dao_step_st stStep;
      dao_card_marks_st stMark;
      size_t uTickItem = 1u;
      dao_problem_report_st stProb;
      dao_attr_eval_req_st stReq;
      dao_attr_eval_res_st stRes;

      dao_err_clear(&stErr);
      CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr), "V-06 R-2 cfg");
      CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "V-06 R-2 lib");

      memset(&stTask, 0, sizeof(stTask));
      memset(&stStep, 0, sizeof(stStep));
      memset(&stProb, 0, sizeof(stProb));
      memset(&stReq, 0, sizeof(stReq));
      stStep.eHow = DAO_STEP_SELECTED;
      stStep.pcCard = "qi-asset-bgm";
      stStep.pcAutoBy = NULL;
      stTask.pstSteps = &stStep;
      stTask.uStepsLen = 1u;
      stProb.pcPhenomenon = "任意现象不依赖中文猜词";
      stProb.pcCard = "qi-asset-bgm";
      stReq.pstLib = &stLib;
      stReq.pstCfg = &stCfg;
      stReq.pstTask = &stTask;
      stReq.pstRep = &stProb;
      stReq.pcSrc = "qc";

      /* (a) bHasBackfill == DM_FALSE -> CARD_WRONG */
      stTask.bHasBackfill = DM_FALSE;
      dao_attr_evaluate(&stReq, &stRes);
      CHECK(DAO_REASON_CARD_WRONG == stRes.eReason, "V-06 R-2 no backfill -> CARD_WRONG");
      dao_attr_eval_res_free(&stRes);

      /* (b) quick=true empty checklist:{} -> CARD_WRONG */
      stTask.bHasBackfill = DM_TRUE;
      stTask.stBackfill.uChecklistLen = 0u;
      stTask.stBackfill.uNotAppLen = 0u;
      dao_attr_evaluate(&stReq, &stRes);
      CHECK(DAO_REASON_CARD_WRONG == stRes.eReason, "V-06 R-2 empty checklist -> CARD_WRONG");
      dao_attr_eval_res_free(&stRes);

      /* (c) explicit partial checklist (1/3 ticked) -> OFF_SCRIPT */
      memset(&stMark, 0, sizeof(stMark));
      stMark.pcCardId = "qi-asset-bgm";
      stMark.puItems = &uTickItem;
      stMark.uLen = 1u;
      stTask.stBackfill.pstChecklist = &stMark;
      stTask.stBackfill.uChecklistLen = 1u;
      dao_attr_evaluate(&stReq, &stRes);
      CHECK(DAO_REASON_OFF_SCRIPT == stRes.eReason,
            "V-06 R-2 partial explicit checklist (1/3) -> OFF_SCRIPT");
      dao_attr_eval_res_free(&stRes);

      /* (d) auto-parent selected (pcAutoBy != NULL) -> CARD_WRONG even with partial checklist */
      stStep.pcAutoBy = "auto-parent";
      dao_attr_evaluate(&stReq, &stRes);
      CHECK(DAO_REASON_CARD_WRONG == stRes.eReason, "V-06 R-2 auto-selected card -> CARD_WRONG");
      dao_attr_eval_res_free(&stRes);

      /* (e) unknown card (NULL == pstGiven) -> CARD_WRONG without crash */
      stStep.pcAutoBy = NULL;
      stProb.pcCard = "nonexistent-card-id";
      dao_attr_evaluate(&stReq, &stRes);
      CHECK(DAO_REASON_CARD_WRONG == stRes.eReason, "V-06 R-2 unknown card -> CARD_WRONG safely");
      dao_attr_eval_res_free(&stRes);

      dao_lib_free(&stLib);
      dao_config_free(&stCfg);
    }

    dao_ctx_free(pstCtx);
    dao_sb_free(&stArgs);
    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stRoot);
  }

  /* ---- V-07 (R-3 batch_filter) & V-08 (卡库体检 + doctor #12 + queue) ---- */
  {
    int64 i64Now = dao_plat_now_ms();
    dao_sb_st stDocJson;
    dao_doctor_opt_st stDopt;
    bool_t bHealthy = DM_FALSE;
    dao_json_st *pstDoc = NULL;

    dao__tmp_dir("dao_147_v07_08", &stRoot);
    dao__seed_base_repo(stRoot.pcData, NULL);
    /* Add a ti/ card (DAO_DOMAIN_TI) with trial_ready uses to verify yong/demo excludes ti/ domain */
    dao__write_file(stRoot.pcData, "ti/dao/public/dao-ti-trial.md",
                    "---\nid: dao-ti-trial\nlayer: 道\nmode: 固定\ntitle: 体试行道卡\n"
                    "use_when: a\nnot_when: b\nproblem_types: [c]\n"
                    "preconditions:\n  - p1\n  - p2\nlifecycle: 在用\nversion: 1\n---\n# ti\n");
    dao__append_raw_ev(stRoot.pcData, i64Now - 5000, "task_started", "T-CLEAN",
                       "{\"episode\":\"ep7\",\"subtask\":\"s\",\"goal\":\"g\",\"kind\":\"固定\","
                       "\"domain\":\"用\",\"post\":\"画面·d147\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 4900, "selected", "T-CLEAN",
                       "{\"how\":\"选定\",\"layer\":\"道\",\"card\":\"dao-ti-trial\",\"version\":1,"
                       "\"reason\":\"r\",\"expected\":\"e\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 4800, "backfilled", "T-CLEAN",
                       "{\"achieved\":\"达到\",\"effect\":4,\"result\":\"ok\","
                       "\"evidence\":[],\"checklist\":{}}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 4700, "finished", "T-CLEAN",
                       "{\"outputs\":[],\"no_output_reason\":\"ok\"}");

    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "V-08 clean open");
    /* Clean (<3 actionable) checks */
    CHECK(DAO_ERR_OK ==
              dao__call(pstCtx, &stDir, "dao_report", "{\"kind\":\"卡库体检\"}", &pstJ),
          "V-08 report kind=卡库体检 ok");
    CHECK((NULL != dao__jstr(pstJ, "verdict")) &&
              (0 == strcmp(dao__jstr(pstJ, "verdict"), "CLEAN_SKIP")),
          "V-08 clean repo verdict is CLEAN_SKIP");
    CHECK(0.0 == dao__jnum(dao_json_obj_get(pstJ, "counts"), "trial_ready"),
          "V-08 R-3 yong/demo trial_ready excludes ti/ domain card");
    dao_json_free(pstJ);

    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_report", "{\"kind\":\"meditate\"}", &pstJ),
          "V-08 report alias meditate ok");
    dao_json_free(pstJ);

    /* QC queue section=gaps must NOT include card_health */
    CHECK(DAO_ERR_OK ==
              dao__call(pstCtx, &stQc, "dao_queue", "{\"section\":\"gaps\"}", &pstJ),
          "V-08 QC queue section=gaps ok");
    CHECK(NULL == dao_json_obj_get(pstJ, "card_health"),
          "V-08 QC queue section=gaps omits card_health");
    dao_json_free(pstJ);
    dao_ctx_free(pstCtx);

    /* Seed 3 open unmatched_attr judgments + 1 non-matching judgment + 1 source_chat gap */
    dao__append_raw_ev(
        stRoot.pcData, i64Now - 3000, "judgment_opened", "T-CLEAN",
        "{\"id\":\"J-UM1\",\"kind\":\"归因\",\"subject\":{\"source\":\"review:R1\"},"
        "\"default\":{},\"confidence\":0.2,"
        "\"note\":\"phenomenon matched no chain sentence above attr_match\"}");
    dao__append_raw_ev(
        stRoot.pcData, i64Now - 2900, "judgment_opened", "T-CLEAN",
        "{\"id\":\"J-UM2\",\"kind\":\"归因\",\"subject\":{\"source\":\"review:R2\"},"
        "\"default\":{},\"confidence\":0.2,"
        "\"note\":\"phenomenon matched no chain sentence above attr_match\"}");
    dao__append_raw_ev(
        stRoot.pcData, i64Now - 2800, "judgment_opened", "T-CLEAN",
        "{\"id\":\"J-UM3\",\"kind\":\"归因\",\"subject\":{\"source\":\"review:R3\"},"
        "\"default\":{},\"confidence\":0.2,"
        "\"note\":\"phenomenon matched no chain sentence above attr_match\"}");
    dao__append_raw_ev(
        stRoot.pcData, i64Now - 2700, "judgment_opened", "T-CLEAN",
        "{\"id\":\"J-OTHER\",\"kind\":\"归因\",\"subject\":{\"source\":\"review:R4\"},"
        "\"default\":{},\"confidence\":0.55,\"note\":\"top two candidate cards within attr_margin\"}");
    dao__append_raw_ev(
        stRoot.pcData, i64Now - 2600, "gap_reported", "T-CLEAN",
        "{\"id\":\"G-CHAT1\",\"layer\":\"器\",\"kind\":\"缺卡\",\"goal\":\"chat gap\","
        "\"source_chat\":\"dm_human:1\"}");

    CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "V-07 open");

    /* V-08 actionable (>=3) checks: report, queue summary, queue all_flows, doctor #12 */
    CHECK(DAO_ERR_OK ==
              dao__call(pstCtx, &stDir, "dao_report", "{\"kind\":\"card_health\"}", &pstJ),
          "V-08 report card_health actionable ok");
    CHECK((NULL != dao__jstr(pstJ, "verdict")) &&
              (0 == strcmp(dao__jstr(pstJ, "verdict"), "ACTION_NEEDED")) &&
              (3.0 == dao__jnum(pstJ, "actionable_total")),
          "V-08 actionable repo verdict=ACTION_NEEDED total=3");
    dao_json_free(pstJ);

    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue", "{}", &pstJ),
          "V-08 queue summary actionable ok");
    CHECK((NULL != dao_json_obj_get(pstJ, "card_health")) &&
              (0 == strcmp(dao__jstr(dao_json_obj_get(pstJ, "card_health"), "status"),
                           "ACTION_NEEDED")),
          "V-08 queue summary exposes card_health=ACTION_NEEDED");
    dao_json_free(pstJ);

    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_queue", "{\"all_flows\":true}", &pstJ),
          "V-08 queue all_flows actionable ok");
    CHECK((NULL != dao__jstr(pstJ, "card_health_summary")) &&
              (NULL != strstr(dao__jstr(pstJ, "card_health_summary"), "report kind=卡库体检")),
          "V-08 queue --all-flows surfaces card_health_summary with command hint");
    dao_json_free(pstJ);

    memset(&stDopt, 0, sizeof(stDopt));
    stDopt.pcRoot = stRoot.pcData;
    stDopt.pcFlow = "demo";
    stDopt.bSkipHubProbe = DM_TRUE;
    dao_sb_init(&stDocJson);
    CHECK(DAO_ERR_OK == dao_doctor_run_ex(&stDopt, &stDocJson, &bHealthy), "V-08 doctor run");
    CHECK(DAO_ERR_OK == dao_json_parse(stDocJson.pcData, &pstDoc, &stErr), "V-08 doctor parse");
    {
      const dao_json_st *pstChecks = dao_json_obj_get(pstDoc, "checks");
      bool_t bFoundWarn = DM_FALSE;
      size_t uCi = 0u;
      for (uCi = 0u; (NULL != pstChecks) && (uCi < pstChecks->u.stArr.uLen); uCi++)
      {
        const dao_json_st *pstC = pstChecks->u.stArr.ppstItems[uCi];
        const char *pcN = dao__jstr(pstC, "name");
        const char *pcS = dao__jstr(pstC, "status");
        const char *pcD = dao__jstr(pstC, "detail");
        if ((NULL != pcN) && (0 == strcmp(pcN, "card_health")) && (NULL != pcS) &&
            (0 == strcmp(pcS, "warn")) && (NULL != pcD) &&
            (NULL != strstr(pcD, "report kind=卡库体检")))
        {
          bFoundWarn = DM_TRUE;
        }
      }
      CHECK(DM_TRUE == bFoundWarn, "V-08 doctor #12 card_health emits non-blocking warn w/ hint");
    }
    dao_json_free(pstDoc);
    dao_sb_free(&stDocJson);

    /* V-07: permissions, default dry_run=true, invalid dry_run string, short note, limit + full close */
    CHECK(DAO_ERR_PERMISSION ==
              dao__call(pstCtx, &stPost, "dao_judge", "{\"batch_filter\":\"unmatched_attr\"}",
                        NULL),
          "V-07 post forbidden on batch_filter");
    CHECK(DAO_ERR_PERMISSION ==
              dao__call(pstCtx, &stQc, "dao_judge", "{\"batch_filter\":\"unmatched_attr\"}", NULL),
          "V-07 qc forbidden on batch_filter");
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_judge",
                                  "{\"batch_filter\":\"unmatched_attr\"}", &pstJ),
          "V-07 default dry_run=true preview ok");
    CHECK((3.0 == dao__jnum(pstJ, "matched_count")) && (0.0 == dao__jnum(pstJ, "closed_count")),
          "V-07 R-3 omitted dry_run defaults true (0 writes, matched=3)");
    dao_json_free(pstJ);

    CHECK(DAO_ERR_ARGS == dao__call(pstCtx, &stDir, "dao_judge",
                                    "{\"batch_filter\":\"unmatched_attr\",\"dry_run\":\"bogus\","
                                    "\"verdict\":\"none\",\"note\":\"batch close note\"}",
                                    NULL),
          "V-07 R-3 invalid dry_run string rejected fail-safe");
    CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stDir, "dao_judge",
                                    "{\"batch_filter\":\"unmatched_attr\",\"dry_run\":\"false\","
                                    "\"verdict\":\"none\",\"note\":\"ok\"}",
                                    NULL),
          "V-07 dry_run=false requires note >= 4 chars");
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_judge",
                                  "{\"batch_filter\":\"unmatched_attr\",\"dry_run\":\"false\","
                                  "\"verdict\":\"none\",\"limit\":2,\"note\":\"DAO-147 batch 1\"}",
                                  &pstJ),
          "V-07 string dry_run=\"false\" + limit=2 closes 2");
    CHECK((3.0 == dao__jnum(pstJ, "matched_count")) && (2.0 == dao__jnum(pstJ, "closed_count")),
          "V-07 limit=2 matched=3 closed=2");
    dao_json_free(pstJ);

    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_judge",
                                  "{\"batch_filter\":\"unmatched_attr\",\"dry_run\":false,"
                                  "\"verdict\":\"none\",\"note\":\"DAO-147 batch 2\"}",
                                  &pstJ),
          "V-07 bool dry_run=false closes remaining 1");
    CHECK((1.0 == dao__jnum(pstJ, "matched_count")) && (1.0 == dao__jnum(pstJ, "closed_count")),
          "V-07 remaining matched=1 closed=1");
    dao_json_free(pstJ);

    /* Verify J-OTHER untouched & report now CLEAN_SKIP */
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_judgments", "{}", &pstJ),
          "V-07 judgments after batch close");
    CHECK((1u == dao_json_obj_get(pstJ, "judgments")->u.stArr.uLen) &&
              (DM_TRUE == dao__jarr_has_field(dao_json_obj_get(pstJ, "judgments"), "id", "J-OTHER")),
          "V-07 J-OTHER untouched after unmatched_attr batch close");
    dao_json_free(pstJ);

    CHECK(DAO_ERR_OK ==
              dao__call(pstCtx, &stDir, "dao_report", "{\"kind\":\"卡库体检\"}", &pstJ),
          "V-07 report after batch close");
    CHECK((NULL != dao__jstr(pstJ, "verdict")) &&
              (0 == strcmp(dao__jstr(pstJ, "verdict"), "CLEAN_SKIP")),
          "V-07/V-08 after clearing 3 unmatched_attr -> CLEAN_SKIP");
    dao_json_free(pstJ);

    dao_ctx_free(pstCtx);
    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stRoot);
  }

  /* ---- V-09 (#390 P2-2 + Boss S1228-184942 unbounded episode redlines) ---- */
  {
    int64 i64Now = dao_plat_now_ms();
    int iR = 0;

    dao__tmp_dir("dao_147_v09", &stRoot);
    dao__seed_base_repo(stRoot.pcData, NULL);
    /* Inject 12 matching scope=本期 + 2 scope=全局 (1 with dirty scope_value) */
    for (iR = 1; iR <= 12; iR++)
    {
      char acDat[384];
      (void)snprintf(
          acDat, sizeof(acDat),
          "{\"id\":\"S-EP-%02d\",\"date\":\"2026-12-28\",\"scope\":\"本期\","
          "\"scope_value\":\"EP-UNB\",\"quote\":\"原话%02d\",\"content\":\"本期红线%02d\"}",
          iR, iR, iR);
      dao__append_raw_ev(stRoot.pcData, i64Now - 20000 + (iR * 100), "settled_recorded", NULL,
                         acDat);
    }
    dao__append_raw_ev(
        stRoot.pcData, i64Now - 5000, "settled_recorded", NULL,
        "{\"id\":\"S-GL-01\",\"date\":\"2026-12-28\",\"scope\":\"全局\","
        "\"scope_value\":\"DIRTY-LEGACY\",\"quote\":\"全局原话1\",\"content\":\"全局红线1\"}");
    dao__append_raw_ev(stRoot.pcData, i64Now - 4000, "settled_recorded", NULL,
                       "{\"id\":\"S-GL-02\",\"date\":\"2026-12-28\",\"scope\":\"全局\","
                       "\"quote\":\"全局原话2\",\"content\":\"全局红线2\"}");

    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr), "V-09 open");

    /* Start task on EP-UNB -> ALL 12 matching scope=本期 emitted unbounded, redline_total=14, truncated=true */
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_start_task",
                                  "{\"episode\":\"EP-UNB\",\"subtask\":\"subtask_v09a\",\"goal\":\"test unbounded episode redlines\","
                                  "\"kind\":\"固定\",\"domain\":\"用\"}",
                                  &pstJ),
          "V-09 start EP-UNB ok");
    {
      const dao_json_st *pstReds = dao_json_obj_get(pstJ, "active_redlines");
      const dao_json_st *pstTrunc = dao_json_obj_get(pstJ, "redline_truncated");
      CHECK((NULL != pstReds) && (12u == pstReds->u.stArr.uLen),
            "V-09 S1228-184942 emits ALL 12 matching scope=本期 redlines unbounded");
      CHECK(14.0 == dao__jnum(pstJ, "redline_total"), "V-09 redline_total == 14 (12 ep + 2 global)");
      CHECK((NULL != pstTrunc) && (DAO_JSON_BOOL == pstTrunc->eType) && (DM_TRUE == pstTrunc->u.bVal),
            "V-09 redline_truncated == true when 2 global redlines did not fit");
    }
    dao_json_free(pstJ);

    /* Start task on EP-OTHER -> 2 global redlines emitted, redline_truncated=false, 0 scope_value leak (#390 P2-2) */
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_start_task",
                                  "{\"episode\":\"EP-OTHER\",\"subtask\":\"subtask_v09b\",\"goal\":\"test global redline scope_value\","
                                  "\"kind\":\"固定\",\"domain\":\"用\"}",
                                  &pstJ),
          "V-09 start EP-OTHER ok");
    {
      const dao_json_st *pstReds = dao_json_obj_get(pstJ, "active_redlines");
      const dao_json_st *pstTrunc = dao_json_obj_get(pstJ, "redline_truncated");
      size_t uI = 0u;
      bool_t bDirtyLeaked = DM_FALSE;
      CHECK((NULL != pstReds) && (2u == pstReds->u.stArr.uLen),
            "V-09 EP-OTHER emits 2 global redlines");
      CHECK((NULL != pstTrunc) && (DAO_JSON_BOOL == pstTrunc->eType) &&
                (DM_FALSE == pstTrunc->u.bVal),
            "V-09 EP-OTHER redline_truncated == false");
      for (uI = 0u; (NULL != pstReds) && (uI < pstReds->u.stArr.uLen); uI++)
      {
        if (NULL != dao_json_obj_get(pstReds->u.stArr.ppstItems[uI], "scope_value"))
        {
          bDirtyLeaked = DM_TRUE;
        }
      }
      CHECK(DM_FALSE == bDirtyLeaked,
            "V-09 (#390 P2-2) scope=全局 redlines never leak historical dirty scope_value");
    }
    dao_json_free(pstJ);

    dao_ctx_free(pstCtx);
    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stRoot);
  }

  dao_actor_free(&stDir);
  dao_actor_free(&stQc);
  dao_actor_free(&stPost);
  return;
}

int main(void)
{
  int iTag = 0;
  uint64 u64LiveBlocks = 0u;
  uint64 u64LiveBytes = 0u;

  dao_mem_init();
  test_triggers_quiet_and_queue();
  test_draft_gates_and_hold();
  test_draft_inuse_and_ep_cap();
  test_write_precheck_rework_gap_git();
  test_report_and_export();
  test_w55_regressions();
  test_v021_evolve_closed_loop();
  test_dao050_g1_confounded_and_evidence_moment();
  test_dao052_lock1_draft_guards();
  test_dao055_inbox_and_gap_fields();
  test_dao068_locked_draft_boundaries();
  test_dao088_gap_queue_batch_approve();
  test_dao141_qc_queue_gaps_readonly();
  test_dao144_track_c_gitlink_and_early_notice();
  test_dao147_t1_engine_suite();

  for (iTag = 0; iTag < DM_MEM_TAG_COUNT; iTag++)
  {
    dm_mem_tag_stat_st stStat;
    dm_mem_tag_stat(iTag, &stStat);
    u64LiveBlocks += stStat.u64LiveBlocks;
    u64LiveBytes += stStat.u64LiveBytes;
  }
  CHECK(0u == dm_mem_bad_free_count(), "DM SLUB bad_free_count == 0");
  CHECK((0u == u64LiveBlocks) && (0u == u64LiveBytes), "DM SLUB 0..DM_MEM_TAG_COUNT-1 zero leak");

  printf("test_dao_evolve_full: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
