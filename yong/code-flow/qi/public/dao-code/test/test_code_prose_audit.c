/**
 ******************************************************************************
 * @file    test_code_prose_audit.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   纯 C11 prose-audit 单元测试（卡片扫描、大体积标记、重复段落、用量命中、CLI JSON/表格与错误退出码）。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* fprintf / printf */
#include <string.h> /* memset / strcmp / strrchr / strstr / strlen */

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
  stCfg.uMaxOutBytes = 1024u * 1024u;
  return (DM_OK == dc_plat_spawn_sync(&stCfg, pstRes)) ? DM_TRUE : DM_FALSE;
}

static const dc_json_st *dc__find_card(dm_in const dc_json_st *pstReport, dm_in const char *pcId)
{
  const dc_json_st *pstCards = dc_json_obj_get(pstReport, "cards");
  size_t uI = 0u;

  if ((NULL == pstCards) || (DC_JSON_ARR != pstCards->eType))
  {
    return NULL;
  }
  for (uI = 0u; uI < pstCards->u.stArr.uLen; uI++)
  {
    const char *pcCur = dc_jget_str(pstCards->u.stArr.ppstItems[uI], "id");
    if ((NULL != pcCur) && (0 == strcmp(pcCur, pcId)))
    {
      return pstCards->u.stArr.ppstItems[uI];
    }
  }
  return NULL;
}

static bool_t dc__card_has_flag(dm_in const dc_json_st *pstCard, dm_in const char *pcFlag)
{
  const dc_json_st *pstFlags = dc_json_obj_get(pstCard, "flags");
  size_t uI = 0u;

  if ((NULL == pstFlags) || (DC_JSON_ARR != pstFlags->eType))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstFlags->u.stArr.uLen; uI++)
  {
    const dc_json_st *pstIt = pstFlags->u.stArr.ppstItems[uI];
    if ((NULL != pstIt) && (DC_JSON_STR == pstIt->eType) &&
        (0 == strcmp(pstIt->u.stStr.pcData, pcFlag)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void test_prose_audit_core(dm_in const char *pcBin, dm_in const char *pcTmp)
{
  dc_sb_st stLargeCard;
  dc_prose_opt_st stOpt;
  dc_prose_res_st stRes;
  dc_error_st stErr;
  size_t uI = 0u;

  /* 1) ti/ 卡（带一段与 yong/ 重复的长规则段落） */
  dc__write_text(
      pcTmp, "ti/dao/public/dao-ti-sample.md",
      "---\n"
      "id: dao-ti-sample\n"
      "layer: 道\n"
      "---\n"
      "# dao-ti-sample\n\n"
      "## 原则\n\n"
      "1. 机械可校验规则必须优先下沉到静态检查器与回归单元测试中，禁止持续往散文卡片里堆字。\n");

  /* 2) yong/code-flow/ 超大卡（> 512 B 阈值用于测试，且包含同样重复段落） */
  dc_sb_init(&stLargeCard);
  (void)dc_sb_append(
      &stLargeCard,
      "---\n"
      "id: shu-code-bloated\n"
      "layer: 术\n"
      "---\n"
      "# shu-code-bloated\n\n"
      "## 原则\n\n"
      "- 机械可校验规则必须优先下沉到静态检查器与回归单元测试中，禁止持续往散文卡片里堆字。\n\n");
  for (uI = 0u; uI < 40u; uI++)
  {
    (void)dc_sb_appendf(&stLargeCard,
                        "Line %zu padding prose to make this card exceed the large threshold.\n",
                        uI);
  }
  dc__write_text(pcTmp, "yong/code-flow/shu/public/shu-code-bloated.md", stLargeCard.pcData);
  dc_sb_free(&stLargeCard);

  /* 3) yong/code-flow/ 零命中精炼小卡 */
  dc__write_text(pcTmp, "yong/code-flow/fa/public/fa-code-slim.md",
                 "---\n"
                 "id: fa-code-slim\n"
                 "layer: 法\n"
                 "---\n"
                 "# fa-code-slim\n\n"
                 "Unique concise judgment rule without duplication.\n");

  /* 4) 非卡片 README（无 frontmatter id）和 dao-code 子目录应被跳过 */
  dc__write_text(pcTmp, "yong/code-flow/qi/public/README.md", "# Not a card\n");
  dc__write_text(pcTmp, "yong/code-flow/qi/public/dao-code/README.md",
                 "---\nid: should-ignore\n---\n");

  /* 5) 其他 flow（如 novel-flow）绝不应被扫描 */
  dc__write_text(pcTmp, "yong/novel-flow/dao/public/dao-novel-x.md",
                 "---\nid: dao-novel-x\n---\n# Novel\n");

  /* 6) 真实格式 JSONL 用量日志（selected / viewed / reused） */
  dc__write_text(
      pcTmp, "yong/code-flow/data/records/local.jsonl",
      "{\"kind\":\"selected\",\"data\":{\"card\":\"dao-ti-sample\"}}\n"
      "{\"kind\":\"viewed\",\"data\":{\"card\":\"dao-ti-sample\"}}\n"
      "{\"kind\":\"reused\",\"data\":{\"steps\":[{\"card\":\"shu-code-bloated\"}]}}\n"
      "not-json-line-must-be-ignored\n");

  /* API 直接调用验证 */
  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcDaoRoot = pcTmp;
  stOpt.pcFlow = "code-flow";
  stOpt.u64LargeBytes = 512u;
  dc_prose_res_init(&stRes);
  dc_err_clear(&stErr);

  CHECK(DC_ERR_OK == dc_prose_audit_run(&stOpt, &stRes, &stErr), "prose_audit_run succeeds");
  CHECK(3 == stRes.i64TotalCards, "total_cards == 3 (ignores README, dao-code, novel-flow)");
  CHECK(1 == stRes.i64TiCards, "ti_cards == 1");
  CHECK(2 == stRes.i64YongCards, "yong_cards == 2");
  CHECK(DM_TRUE == stRes.bRecordsLoaded, "records_loaded == true");
  CHECK(3 == stRes.i64RecordsEvents, "records_events == 3 valid JSONL lines");
  CHECK(1 == stRes.i64LargeCount, "large_count == 1 (shu-code-bloated)");
  CHECK(1 == stRes.i64ZeroHitCount, "zero_hit_count == 1 (fa-code-slim)");
  CHECK(2 == stRes.i64DupRiskCount, "dup_risk_count == 2 (shared paragraph)");
  CHECK(3 == stRes.i64CandidateCount, "candidate_count == 3");

  {
    const dc_json_st *pstB = dc__find_card(stRes.pstReport, "shu-code-bloated");
    const dc_json_st *pstT = dc__find_card(stRes.pstReport, "dao-ti-sample");
    const dc_json_st *pstS = dc__find_card(stRes.pstReport, "fa-code-slim");
    const dc_json_st *pstDg = dc_json_obj_get(stRes.pstReport, "duplicate_groups");

    CHECK((NULL != pstB) && (NULL != pstT) && (NULL != pstS), "all 3 cards present in JSON");
    CHECK(1 == dc_jget_int(pstB, "hits", -1), "shu-code-bloated hits == 1 (via reused.steps)");
    CHECK(DM_TRUE == dc__card_has_flag(pstB, "large"), "shu-code-bloated flagged large");
    CHECK(DM_TRUE == dc__card_has_flag(pstB, "dup_risk"), "shu-code-bloated flagged dup_risk");
    CHECK(2 == dc_jget_int(pstT, "hits", -1), "dao-ti-sample hits == 2 (selected+viewed)");
    CHECK(1 == dc_jget_int(pstT, "selected_hits", -1), "dao-ti-sample selected_hits == 1");
    CHECK(1 == dc_jget_int(pstT, "viewed_hits", -1), "dao-ti-sample viewed_hits == 1");
    CHECK(0 == dc_jget_int(pstS, "hits", -1), "fa-code-slim hits == 0");
    CHECK(DM_TRUE == dc__card_has_flag(pstS, "zero_hit"), "fa-code-slim flagged zero_hit");
    CHECK((NULL != pstDg) && (DC_JSON_ARR == pstDg->eType) && (1u == pstDg->u.stArr.uLen),
          "duplicate_groups has 1 shared paragraph group");
    CHECK((NULL != stRes.stTextOut.pcData) &&
              (NULL != strstr(stRes.stTextOut.pcData, "shu-code-bloated")) &&
              (NULL != strstr(stRes.stTextOut.pcData, "Duplicate paragraph groups (1)")),
          "text output contains summary table and duplicate group");
  }
  dc_prose_res_free(&stRes);

  /* CLI 集成测试：JSON、文本模式与参数错误退出码 2 */
  if ((NULL != pcBin) && ('\0' != pcBin[0]))
  {
    dc_spawn_res_st stRun;
    const char *apcJsonCmd[] = {pcBin,    "prose-audit", "--root",       pcTmp,  "--flow",
                                "code-flow", "--large-bytes", "512",     "--json", NULL};
    const char *apcBadCmd[] = {pcBin, "prose-audit", "--root", pcTmp, "--flow", "no-such-flow",
                               NULL};
    const char *apcHelpCmd[] = {pcBin, "prose-audit", "-h", NULL};

    memset(&stRun, 0, sizeof(stRun));
    CHECK(DM_TRUE == dc__run_cmd(apcJsonCmd, 15000u, &stRun), "CLI prose-audit --json spawn");
    CHECK(0 == stRun.i64ExitCode, "CLI prose-audit --json exit 0");
    CHECK((NULL != stRun.stStdout.pcData) &&
              (NULL != strstr(stRun.stStdout.pcData, "\"total_cards\":3")),
          "CLI JSON stdout contains total_cards:3");
    dc_spawn_res_free(&stRun);

    memset(&stRun, 0, sizeof(stRun));
    CHECK(DM_TRUE == dc__run_cmd(apcBadCmd, 15000u, &stRun), "CLI bad flow spawn");
    CHECK(2 == stRun.i64ExitCode, "CLI missing flow exits 2");
    dc_spawn_res_free(&stRun);

    memset(&stRun, 0, sizeof(stRun));
    CHECK(DM_TRUE == dc__run_cmd(apcHelpCmd, 15000u, &stRun), "CLI help spawn");
    CHECK(0 == stRun.i64ExitCode, "CLI help exits 0");
    CHECK((NULL != stRun.stStdout.pcData) && (NULL != strstr(stRun.stStdout.pcData, "--flow")),
          "CLI help prints usage");
    dc_spawn_res_free(&stRun);
  }
  return;
}

int main(void)
{
  char acBin[512];
  dc_sb_st stTmp;

  dc_mem_init();
  memset(acBin, 0, sizeof(acBin));
  (void)dc_plat_getenv("DC_TEST_BIN_PATH", acBin, sizeof(acBin));

  dc_sb_init(&stTmp);
  CHECK(DM_TRUE == dc__make_tmp("dc_prose_audit_test", &stTmp), "create temp dir");
  if (stTmp.uLen > 0u)
  {
    test_prose_audit_core(acBin, stTmp.pcData);
    (void)dm_fs_rm_rf(stTmp.pcData);
  }
  dc_sb_free(&stTmp);

  (void)printf("test_code_prose_audit: pass=%d fail=%d\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
