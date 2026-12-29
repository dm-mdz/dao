/**
 ******************************************************************************
 * @file    test_dao_core.c
 * @author  dao
 * @version 0.2.0
 * @brief   dao Phase 0 全量单元测试套件（覆盖 TC-DAO-01 ~ TC-DAO-12 + DM SLUB 全标签 0 泄漏核查）。
 ******************************************************************************
 */

#include "dao_internal.h"
#include "lib/dao_oss_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <math.h>   /* fabs */
#include <stdio.h>  /* fprintf / printf / snprintf */
#include <string.h> /* memcmp / strcmp / strlen / strstr */

static int g_iPass = 0;
static int g_iFail = 0;

#define DAO_CHECK(cond, msg)                                                                       \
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

static void dao__test_make_tmp_dir(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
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
  (void)dao_sb_appendf(pstOut, "%s/dao_test_%s_%d_%u", acTmp, pcTag, (int)iPid, (unsigned)u32Rand);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static void dao__test_write_file(dm_in const char *pcBase, dm_in const char *pcRel,
                                 dm_in const char *pcContent)
{
  dao_sb_st stFull;
  dao_sb_st stDir;
  const char *pcSl = NULL;

  dao_sb_init(&stFull);
  dao_sb_init(&stDir);
  (void)dao_plat_path_join(&stFull, pcBase, pcRel);
  pcSl = dao_path_last_sep(stFull.pcData);
  if ((NULL != pcSl) && (pcSl > stFull.pcData))
  {
    (void)dao_sb_append_n(&stDir, stFull.pcData, (size_t)(pcSl - stFull.pcData));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
  }
  (void)dm_fs_write_atomic(stFull.pcData, pcContent, strlen(pcContent), 0644);
  dao_sb_free(&stDir);
  dao_sb_free(&stFull);
  return;
}

static void dao__test_build_card_text(dm_out dao_sb_st *pstOut, dm_in const char *pcHeader,
                                      dm_in size_t uPadBytes)
{
  size_t uIdx = 0u;

  dao_sb_clear(pstOut);
  (void)dao_sb_appendf(pstOut,
                       "---\n%s\n---\n# Card\n\n"
                       "## \xe5\x8e\x9f\xe5\x88\x99\n1. rule\n\n"
                       "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
                       "1. a\n2. b\n3. c\n\n"
                       "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nnone\n\n"
                       "## \xe5\x81\x9a\xe6\xb3\x95\nsteps\n",
                       pcHeader);
  for (uIdx = 0u; uIdx < uPadBytes; uIdx++)
  {
    (void)dao_sb_append_ch(pstOut, (0u == (uIdx % 64u)) ? '\n' : 'x');
  }
  (void)dao_sb_append(
      pstOut,
      "\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nok\n\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nwhy\n\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nwarn\n\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nsrc\n");
  return;
}

/* ==========================================================================
 * TC-DAO-01: dao_json 构造、序列化、特殊转义与 64 层深度边界
 * ========================================================================== */

static void dao__tc_01_json(void)
{
  dao_json_st *pstObj = dao_json_new_obj();
  dao_json_st *pstBack = NULL;
  dao_sb_st stCompact;
  dao_sb_st stPretty;
  dao_sb_st stDeep;
  dao_error_st stErr;
  size_t uIdx = 0u;

  dao_err_clear(&stErr);
  (void)dao_json_obj_set(pstObj, "zh",
                         dao_json_new_str("\xe4\xb8\xad\xe6\x96\x87\xe6\xb5\x8b\xe8\xaf\x95"));
  (void)dao_json_obj_set(pstObj, "esc", dao_json_new_str("a\"b\\c\nd\te"));
  (void)dao_json_obj_set(pstObj, "int", dao_json_new_int(9007199254740993LL));
  (void)dao_json_obj_set(pstObj, "flt", dao_json_new_num(3.141592653589793));

  dao_sb_init(&stCompact);
  dao_sb_init(&stPretty);
  DAO_CHECK(DAO_ERR_OK == dao_json_serialize(pstObj, DM_FALSE, &stCompact), "TC01 compact ser");
  DAO_CHECK(DAO_ERR_OK == dao_json_serialize(pstObj, DM_TRUE, &stPretty), "TC01 pretty ser");
  DAO_CHECK(DAO_ERR_OK == dao_json_parse(stCompact.pcData, &pstBack, &stErr),
            "TC01 compact reparse");
  DAO_CHECK(NULL != pstBack, "TC01 reparse non-null");
  if (NULL != pstBack)
  {
    const dao_json_st *pstInt = dao_json_obj_get(pstBack, "int");
    const dao_json_st *pstFlt = dao_json_obj_get(pstBack, "flt");
    DAO_CHECK((NULL != pstInt) && (DAO_JSON_INT == pstInt->eType) &&
                  (9007199254740993LL == pstInt->u.i64Val),
              "TC01 exact int64");
    DAO_CHECK((NULL != pstFlt) && (DAO_JSON_NUM == pstFlt->eType) &&
                  (fabs(pstFlt->u.dVal - 3.141592653589793) < 1e-15),
              "TC01 exact double");
  }
  dao_json_free(pstBack);
  pstBack = NULL;

  /* \u0000 转义往返 */
  DAO_CHECK(DAO_ERR_OK == dao_json_parse("{\"z\":\"a\\u0000b\"}", &pstBack, &stErr),
            "TC01 parse u0000");
  if (NULL != pstBack)
  {
    dao_sb_clear(&stCompact);
    DAO_CHECK(DAO_ERR_OK == dao_json_serialize(pstBack, DM_FALSE, &stCompact), "TC01 ser u0000");
    DAO_CHECK(NULL != strstr(stCompact.pcData, "\\u0000"), "TC01 preserve u0000 escape");
    dao_json_free(pstBack);
    pstBack = NULL;
  }

  /* 64 层通过，65 层拒收返回 DAO_ERR_ARGS */
  dao_sb_init(&stDeep);
  for (uIdx = 0u; uIdx < 64u; uIdx++)
  {
    (void)dao_sb_append_ch(&stDeep, '[');
  }
  for (uIdx = 0u; uIdx < 64u; uIdx++)
  {
    (void)dao_sb_append_ch(&stDeep, ']');
  }
  DAO_CHECK(DAO_ERR_OK == dao_json_parse(stDeep.pcData, &pstBack, &stErr), "TC01 depth 64 ok");
  dao_json_free(pstBack);
  pstBack = NULL;

  dao_sb_clear(&stDeep);
  for (uIdx = 0u; uIdx < 65u; uIdx++)
  {
    (void)dao_sb_append_ch(&stDeep, '[');
  }
  for (uIdx = 0u; uIdx < 65u; uIdx++)
  {
    (void)dao_sb_append_ch(&stDeep, ']');
  }
  DAO_CHECK(DAO_ERR_ARGS == dao_json_parse(stDeep.pcData, &pstBack, &stErr),
            "TC01 depth 65 rejected with DAO_ERR_ARGS");
  dao_json_free(pstBack);
  pstBack = NULL;
  DAO_CHECK(DAO_ERR_ARGS == dao_json_parse("\"\\", &pstBack, &stErr),
            "TC01 dangling backslash rejected cleanly");
  dao_json_free(pstBack);

  dao_sb_free(&stDeep);
  dao_sb_free(&stPretty);
  dao_sb_free(&stCompact);
  dao_json_free(pstObj);
  return;
}

/* ==========================================================================
 * TC-DAO-02: dao_toml 解析与 ti + flow 递归表合并 + 非法语法精确行号
 * ========================================================================== */

static void dao__tc_02_toml_config(void)
{
  dao_sb_st stRoot;
  dao_config_st stCfg;
  dao_error_st stErr;
  dao_json_st *pstBad = NULL;

  dao_sb_init(&stRoot);
  dao__test_make_tmp_dir("tc02", &stRoot);
  dao__test_write_file(stRoot.pcData, "ti/config.toml",
                       "[cards]\n"
                       "warn_bytes = 10240\n"
                       "split_bytes = 12288\n"
                       "cascade_max_bytes = 32768\n\n"
                       "[[approval]]\n"
                       "layer = \"dao\"\n"
                       "domain = \"ti\"\n"
                       "action = \"edit\"\n"
                       "approver = \"user\"\n"
                       "auto_minutes = 30\n\n"
                       "[[evolve.tiers]]\n"
                       "max_dependents = 5\n"
                       "medium = 2\n"
                       "gap = 3\n"
                       "episodes = 2\n");
  dao__test_write_file(stRoot.pcData, "yong/demo/config.toml",
                       "synonyms = [[\"alpha\", \"beta\"]]\n\n"
                       "[cards]\n"
                       "warn_bytes = 9000\n\n"
                       "[gate.required_cards]\n"
                       "S6 = [\"qi-gate-1\"]\n\n"
                       "[[search.favorites]]\n"
                       "post = \"core\"\n"
                       "subtask = \"*\"\n"
                       "cards = [\"shu-fav-1\"]\n");

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr), "TC02 load ok");
  DAO_CHECK(9000u == stCfg.stCards.uWarnBytes, "TC02 flow override warn_bytes");
  DAO_CHECK(12288u == stCfg.stCards.uSplitBytes, "TC02 base preserved split_bytes");
  DAO_CHECK(2u == stCfg.stGate.u32MaxReworkRounds, "TC02 missing gate key default=2");
  DAO_CHECK(fabs(stCfg.stGate.dReworkOverlapThreshold - 0.50) < 1e-9,
            "TC02 default rework_overlap_threshold == 0.50");
  DAO_CHECK(fabs(stCfg.stSearch.dFavoriteBoost - 0.2) < 1e-9, "TC02 default favorite_boost == 0.2");
  DAO_CHECK((1u == stCfg.uApprovalLen) && (0 == strcmp(stCfg.pstApprovals[0].pcDomain, "ti")) &&
                (0 == strcmp(stCfg.pstApprovals[0].pcAction, "edit")) &&
                (30u == stCfg.pstApprovals[0].u64AutoMinutes),
            "TC02 [[approval]] config.rs fields parsed");
  DAO_CHECK((1u == stCfg.uTierLen) && (5u == stCfg.pstTiers[0].uMaxDependents) &&
                (2u == stCfg.pstTiers[0].uMedium) && (3u == stCfg.pstTiers[0].uGap) &&
                (2u == stCfg.pstTiers[0].uEpisodes),
            "TC02 [[evolve.tiers]] config.rs fields parsed");
  DAO_CHECK((1u == stCfg.stSearch.uFavLen) &&
                (DM_TRUE == dao_sv_contains(&stCfg.stSearch.pstFavs[0].stCards, "shu-fav-1")),
            "TC02 [[search.favorites]] parsed");
  DAO_CHECK((1u == stCfg.stGate.uReqLen) && (0 == strcmp(stCfg.stGate.pstReqList[0].pcStage, "S6")),
            "TC02 [gate.required_cards] parsed");
  dao_config_free(&stCfg);

  /* TC02b: rework_overlap_threshold custom override & invalid value clamping */
  dao__test_write_file(stRoot.pcData, "yong/demo/config.toml",
                       "[gate]\nrework_overlap_threshold = 0.80\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr),
            "TC02b load custom rework_overlap_threshold");
  DAO_CHECK(fabs(stCfg.stGate.dReworkOverlapThreshold - 0.80) < 1e-9,
            "TC02b custom rework_overlap_threshold == 0.80");
  dao_config_free(&stCfg);

  dao__test_write_file(stRoot.pcData, "yong/demo/config.toml",
                       "[gate]\nrework_overlap_threshold = 1.50\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr),
            "TC02c load out-of-range rework_overlap_threshold");
  DAO_CHECK(fabs(stCfg.stGate.dReworkOverlapThreshold - 0.50) < 1e-9,
            "TC02c invalid rework_overlap_threshold (>1.0) clamped to 0.50");
  dao_config_free(&stCfg);

  dao__test_write_file(stRoot.pcData, "yong/demo/config.toml",
                       "[gate]\nrework_overlap_threshold = 0.0\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr),
            "TC02d load zero rework_overlap_threshold");
  DAO_CHECK(fabs(stCfg.stGate.dReworkOverlapThreshold - 0.50) < 1e-9,
            "TC02d invalid rework_overlap_threshold (<=0.0) clamped to 0.50");
  dao_config_free(&stCfg);

  /* 非法语法与重复键精确报行号 + \uXXXX/\UXXXXXXXX + 悬空反斜杠 + 非有限浮点 */
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_toml_parse("a = 1\nb = 2\n[broken\n", &pstBad, &stErr),
            "TC02 bad toml rejected");
  DAO_CHECK(NULL != strstr(stErr.acMessage, "line 3"), "TC02 exact error line 3");
  dao_json_free(pstBad);
  pstBad = NULL;

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_toml_parse("a = 1\nb = 2\na = 3\n", &pstBad, &stErr),
            "TC02 duplicate key rejected");
  DAO_CHECK((NULL != strstr(stErr.acMessage, "line 3")) &&
                (NULL != strstr(stErr.acMessage, "duplicate")),
            "TC02 duplicate key exact line 3");
  dao_json_free(pstBad);
  pstBad = NULL;

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_toml_parse("s = \"\\u4E2D\\U0001F600\"\n", &pstBad, &stErr),
            "TC02 toml \\u and \\U unicode decode ok");
  DAO_CHECK((NULL != pstBad) && (0 == strcmp(dao_json_obj_get(pstBad, "s")->u.pcStr,
                                             "\xe4\xb8\xad\xf0\x9f\x98\x80")),
            "TC02 toml unicode bytes exact");
  dao_json_free(pstBad);
  pstBad = NULL;

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_toml_parse("s = \"\\", &pstBad, &stErr),
            "TC02 dangling backslash rejected");
  dao_json_free(pstBad);
  pstBad = NULL;

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_toml_parse("f = 1e9999\n", &pstBad, &stErr),
            "TC02 non-finite float rejected");
  dao_json_free(pstBad);

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-03: dao_vars 8 级展开、流级覆盖与循环/未定义变量拦截
 * ========================================================================== */

static void dao__tc_03_vars(void)
{
  dao_sb_st stRoot;
  dao_kvlist_st stLocal;
  dao_kvlist_st stVars;
  dao_vars_opts_st stOpts;
  dao_error_st stErr;
  dao_sb_st stOut;

  dao_sb_init(&stRoot);
  dao__test_make_tmp_dir("tc03", &stRoot);
  dao__test_write_file(stRoot.pcData, "ti/qi/private/config/TESTOST.vars.json",
                       "{\"vars\":{\"A\":\"/mnt/dev\",\"B\":\"${A}/sub\",\"C\":\"${B}/c\"}}");

  dao_kv_init(&stLocal);
  (void)dao_kv_set(&stLocal, "B", "${A}/override");
  memset(&stOpts, 0, sizeof(stOpts));
  stOpts.pcRepoRoot = stRoot.pcData;
  stOpts.pcMachine = "TESTOST";
  stOpts.pstLocal = &stLocal;
  stOpts.bIgnoreEnv = DM_TRUE;

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_vars_load(&stOpts, &stVars, &stErr), "TC03 vars load ok");
  DAO_CHECK(0 == strcmp(dao_kv_get(&stVars, "C"), "/mnt/dev/override/c"),
            "TC03 local override + recursive expand");

  dao_sb_init(&stOut);
  DAO_CHECK(DAO_ERR_ARGS ==
                dao_vars_expand_str("${MISSING_VAR}/x", &stVars, DM_TRUE, &stOut, &stErr),
            "TC03 undef rejected");
  dao_kv_free(&stVars);

  /* 循环引用 A -> B -> A */
  dao_kv_free(&stLocal);
  dao_kv_init(&stLocal);
  (void)dao_kv_set(&stLocal, "X", "${Y}");
  (void)dao_kv_set(&stLocal, "Y", "${X}");
  stOpts.pstLocal = &stLocal;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_vars_load(&stOpts, &stVars, &stErr), "TC03 cycle rejected");
  DAO_CHECK(NULL != strstr(stErr.acMessage, "cyclic"), "TC03 cycle msg");
  dao_kv_free(&stVars);

  /* 8 级合法 vs 9 级超深拦截 */
  dao_kv_free(&stLocal);
  dao_kv_init(&stLocal);
  (void)dao_kv_set(&stLocal, "V0", "ok");
  (void)dao_kv_set(&stLocal, "V1", "${V0}");
  (void)dao_kv_set(&stLocal, "V2", "${V1}");
  (void)dao_kv_set(&stLocal, "V3", "${V2}");
  (void)dao_kv_set(&stLocal, "V4", "${V3}");
  (void)dao_kv_set(&stLocal, "V5", "${V4}");
  (void)dao_kv_set(&stLocal, "V6", "${V5}");
  (void)dao_kv_set(&stLocal, "V7", "${V6}");
  (void)dao_kv_set(&stLocal, "V8", "${V7}");
  (void)dao_kv_set(&stLocal, "V9", "${V8}");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_vars_expand_str("${V7}", &stLocal, DM_TRUE, &stOut, &stErr),
            "TC03 8-level chain allowed");
  DAO_CHECK(0 == strcmp(stOut.pcData, "ok"), "TC03 8-level resolved");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_vars_expand_str("${V8}", &stLocal, DM_TRUE, &stOut, &stErr),
            "TC03 9-level chain rejected");

  /* DAO_VARS_FILE + DAO_VAR_* 环境变量覆盖优先级 */
  {
    dao_sb_st stEnvFile;
    dao_sb_init(&stEnvFile);
    dao__test_write_file(stRoot.pcData, "custom.vars.json",
                         "{\"vars\":{\"A\":\"/env/file\",\"B\":\"${A}/b\"}}");
    (void)dao_plat_path_join(&stEnvFile, stRoot.pcData, "custom.vars.json");
    (void)dm_os_setenv("DAO_VARS_FILE", stEnvFile.pcData);
    (void)dm_os_setenv("DAO_VAR_A", "/env/override");
    stOpts.pcMachine = NULL;
    stOpts.pstLocal = NULL;
    stOpts.bIgnoreEnv = DM_FALSE;
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_vars_load(&stOpts, &stVars, &stErr), "TC03 env vars load ok");
    DAO_CHECK(0 == strcmp(dao_kv_get(&stVars, "B"), "/env/override/b"),
              "TC03 DAO_VAR_* overrides DAO_VARS_FILE");
    dao_kv_free(&stVars);
    (void)dm_os_unsetenv("DAO_VAR_A");
    (void)dm_os_unsetenv("DAO_VARS_FILE");
    dao_sb_free(&stEnvFile);
  }

  dao_kv_free(&stLocal);
  dao_sb_free(&stOut);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-04 & TC-DAO-05: 6+6 卡头解析 + 8 节唯一顺序校验
 * ========================================================================== */

static void dao__tc_04_05_card_and_sections(void)
{
  dao_card_st stCard;
  dao_error_st stErr;
  dao_sb_st stTxt;

  dao_sb_init(&stTxt);
  dao__test_build_card_text(&stTxt,
                            "id: shi-demo-flow\n"
                            "layer: \xe5\x8a\xbf\n"
                            "mode: \xe5\x88\x9b\xe6\x84\x8f\n"
                            "context_budget: M\n"
                            "title: Demo\n"
                            "parent: []\n"
                            "uses: []\n"
                            "use_when: test\n"
                            "not_when: never\n"
                            "problem_types: [p1]\n"
                            "preconditions: [a, b]\n"
                            "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                            "version: 1\n"
                            "skip_reason: old\n"
                            "scope: old\n"
                            "derived_from: old",
                            0u);
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_card_parse("/r", "/r/yong/d/shi/public/shi-demo-flow.md",
                                         stTxt.pcData, &stCard, &stErr),
            "TC04 parse 6+6 ok");
  DAO_CHECK(DAO_MODE_INNOVATIVE == stCard.eMode, "TC04 mode alias 创意->创新");
  DAO_CHECK(DAO_BUDGET_M == stCard.eBudget, "TC04 context_budget=M");
  DAO_CHECK(0u == stCard.stUnknownKeys.uLen, "TC04 deprecated keys ignored");
  DAO_CHECK(DM_TRUE == stCard.bSectionOrderOk, "TC05 valid 8-section order");
  dao_card_free(&stCard);

  /* 缺 id 拒收 */
  DAO_CHECK(DAO_ERR_ARGS == dao_card_parse("/r", "/r/a.md", "---\nlayer: \xe9\x81\x93\n---\nbody\n",
                                           &stCard, &stErr),
            "TC04 missing id rejected");

  /* 颠倒 8 节顺序被捕获 */
  DAO_CHECK(
      DAO_ERR_OK ==
          dao_card_parse(
              "/r", "/r/yong/d/dao/public/dao-bad-order.md",
              "---\nid: dao-bad-order\nlayer: \xe9\x81\x93\ntitle: t\nparent: []\n"
              "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a,b]\n"
              "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
              "## \xe5\x81\x9a\xe6\xb3\x95\nx\n"
              "## \xe5\x8e\x9f\xe5\x88\x99\nx\n"
              "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n"
              "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
              "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nx\n"
              "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
              "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae"
              "\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n"
              "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nx\n",
              &stCard, &stErr),
      "TC05 parse bad order");
  DAO_CHECK(DM_FALSE == stCard.bSectionOrderOk, "TC05 detect out-of-order sections");
  dao_card_free(&stCard);
  dao_sb_free(&stTxt);
  return;
}

/* ==========================================================================
 * TC-DAO-06, TC-DAO-07, TC-DAO-08: Bucket A-2 & Bucket A-8 门禁测试
 * ========================================================================== */

static void dao__tc_06_07_08_setup(dm_in const char *pcRoot)
{
  dao_sb_st stTxt;

  dao_sb_init(&stTxt);
  /* dao (7.5 KB green) */
  dao__test_build_card_text(
      &stTxt,
      "id: dao-g-root\nlayer: \xe9\x81\x93\ntitle: root\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      7300u);
  dao__test_write_file(pcRoot, "yong/demo/dao/public/dao-g-root.md", stTxt.pcData);

  /* fa-1 (12 KB WARN > 11264, <= 13312) */
  dao__test_build_card_text(
      &stTxt,
      "id: fa-g-one\nlayer: \xe6\xb3\x95\ntitle: fa1\nparent: [dao-g-root]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      11800u);
  dao__test_write_file(pcRoot, "yong/demo/fa/public/fa-g-one.md", stTxt.pcData);

  /* fa-2 (14 KB WARN split > 13312) */
  dao__test_build_card_text(
      &stTxt,
      "id: fa-g-two\nlayer: \xe6\xb3\x95\ntitle: fa2\nparent: [dao-g-root]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      13800u);
  dao__test_write_file(pcRoot, "yong/demo/fa/public/fa-g-two.md", stTxt.pcData);

  /* shu (multi-parent WARN + 7.5KB -> total cascade via fa-1+dao = ~26KB) */
  dao__test_build_card_text(
      &stTxt,
      "id: shu-g-multi\nlayer: \xe6\x9c\xaf\ntitle: shu\nparent: [fa-g-one, fa-g-two]\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a,b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      7300u);
  dao__test_write_file(pcRoot, "yong/demo/shu/public/shu-g-multi.md", stTxt.pcData);

  /* qi-over (21KB -> cascade 21+7.5+13+7.5 = ~49KB > 48KB ERROR) */
  dao__test_build_card_text(
      &stTxt,
      "id: qi-g-over\nlayer: \xe5\x99\xa8\ntitle: qiover\nparent: [shu-g-multi]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      21000u);
  dao__test_write_file(pcRoot, "yong/demo/qi/public/qi-g-over.md", stTxt.pcData);

  /* qi-ok31 (4.5KB -> 4-layer cascade 4.5+7.5+11+7.5 = ~30.5KB <= 32KB OK) */
  dao__test_build_card_text(
      &stTxt,
      "id: qi-g-ok31\nlayer: \xe5\x99\xa8\ntitle: qiok31\nparent: [shu-g-multi]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      4300u);
  dao__test_write_file(pcRoot, "yong/demo/qi/public/qi-g-ok31.md", stTxt.pcData);

  /* qi-direct-fa (器 -> 法 allowed, cascade ~19KB <= 32KB) + A-8 leak tests */
  dao__test_build_card_text(
      &stTxt,
      "id: qi-g-fa\nlayer: \xe5\x99\xa8\ntitle: qifa\nparent: [fa-g-one]\nuse_when: "
      "${DAO_ROOT}/ok\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      0u);
  (void)dao_sb_append(&stTxt, "\npath: ");
  (void)dao_sb_append(&stTxt, "/Users");
  (void)dao_sb_append(&stTxt, "/alice/x\nip: 192");
  (void)dao_sb_append(&stTxt, ".168.9.9\n-----BEGIN ");
  (void)dao_sb_append(&stTxt, "RSA PRIVATE KEY-----\nsecret_proj_codename\n");
  dao__test_write_file(pcRoot, "yong/demo/qi/public/qi-g-fa.md", stTxt.pcData);

  /* A-8 private_terms.toml */
  dao__test_write_file(pcRoot, "yong/demo/qi/private/private_terms.toml",
                       "terms = [\"secret_proj_codename\"]\n");

  /* A-8 pseudo-frontmatter inside qi/public/docs/ */
  dao__test_write_file(pcRoot, "yong/demo/qi/public/docs/note.md",
                       "---\nid: fake-doc\n---\n# Ref doc\n");
  dao_sb_free(&stTxt);
  return;
}

static void dao__tc_06_07_08_gates(void)
{
  dao_sb_st stRoot;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  size_t uIdx = 0u;
  bool_t bSawWarn10k = DM_FALSE;
  bool_t bSawSplit12k = DM_FALSE;
  bool_t bSawMultiPar = DM_FALSE;
  bool_t bSawCascadeErr = DM_FALSE;
  bool_t bSawRootIssue = DM_FALSE;
  bool_t bSawOk31Err = DM_FALSE;
  bool_t bSawPseudo = DM_FALSE;
  bool_t bSawHardPath = DM_FALSE;
  bool_t bSawSecret = DM_FALSE;
  bool_t bSawPrivTerm = DM_FALSE;

  dao_sb_init(&stRoot);
  dao__test_make_tmp_dir("tc06", &stRoot);
  dao__tc_06_07_08_setup(stRoot.pcData);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "TC06 lib load");
  DAO_CHECK(NULL == dao_lib_get(&stLib, "fake-doc"), "TC07 pseudo doc excluded from active lib");
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "TC06 check ok");

  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    const dao_issue_st *pstIt = &stRep.pstItems[uIdx];
    if (0 == strcmp(pstIt->pcCardId, "dao-g-root"))
    {
      bSawRootIssue = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "qi-g-ok31")) && (DAO_LVL_ERROR == pstIt->eLevel))
    {
      bSawOk31Err = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "fa-g-one")) && (DAO_LVL_WARN == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "warn_bytes")))
    {
      bSawWarn10k = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "fa-g-two")) && (DAO_LVL_WARN == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "split_bytes")))
    {
      bSawSplit12k = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "shu-g-multi")) && (DAO_LVL_WARN == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "multiple parents")))
    {
      bSawMultiPar = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "qi-g-over")) && (DAO_LVL_ERROR == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "cascade_max_bytes")))
    {
      bSawCascadeErr = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "fake-doc")) && (DAO_LVL_WARN == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "pseudo-frontmatter")))
    {
      bSawPseudo = DM_TRUE;
    }
    if (0 == strcmp(pstIt->pcCardId, "qi-g-fa"))
    {
      DAO_CHECK(NULL == strstr(pstIt->pcMessage, "invalid parent layer"), "TC06 qi->fa allowed");
      if (NULL != strstr(pstIt->pcMessage, "hardcoded path/IP"))
      {
        bSawHardPath = DM_TRUE;
      }
      if (NULL != strstr(pstIt->pcMessage, "private key"))
      {
        bSawSecret = DM_TRUE;
      }
      if (NULL != strstr(pstIt->pcMessage, "private term"))
      {
        bSawPrivTerm = DM_TRUE;
      }
    }
  }
  DAO_CHECK(DM_FALSE == bSawRootIssue, "TC06 7.5KB green zero warnings");
  DAO_CHECK(DM_FALSE == bSawOk31Err, "TC06 4-layer 31KB cascade allowed");
  DAO_CHECK(DM_TRUE == bSawWarn10k, "TC06 12KB warn_bytes (>11264)");
  DAO_CHECK(DM_TRUE == bSawSplit12k, "TC06 14KB split_bytes (>13312)");
  DAO_CHECK(DM_TRUE == bSawMultiPar, "TC06 dual parent WARN");
  DAO_CHECK(DM_TRUE == bSawCascadeErr, "TC06 49KB qi cascade ERROR (>48KB)");
  DAO_CHECK(DM_TRUE == bSawPseudo, "TC07 pseudo-frontmatter WARN");
  DAO_CHECK(DM_TRUE == bSawHardPath, "TC08 hard-path/IP caught");
  DAO_CHECK(DM_TRUE == bSawSecret, "TC08 PEM private key caught");
  DAO_CHECK(DM_TRUE == bSawPrivTerm, "TC08 private_terms.toml caught");

  /* 占位路径不误报 */
  {
    dao_sb_st stSnip;
    dao_sb_init(&stSnip);
    DAO_CHECK(NULL == dao_scan_hard_path_rule("use ${DAO_ROOT}/src or <path>/to/file", &stSnip),
              "TC08 placeholder path no false positive");
    dao_sb_free(&stSnip);
  }

  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-09: 三档 oss-check 与 oss-export
 * ========================================================================== */

static void dao__tc_09_oss(void)
{
  dao_sb_st stSrc;
  dao_sb_st stDst;
  dao_sb_st stChk;
  dao_oss_report_st stRep;
  dao_error_st stErr;

  dao_sb_init(&stSrc);
  dao_sb_init(&stDst);
  dao_sb_init(&stChk);
  dao__test_make_tmp_dir("tc09_src", &stSrc);
  dao__test_make_tmp_dir("tc09_dst", &stDst);

  dao__test_write_file(stSrc.pcData, "README.md", "# clean repo\n");
  dao__test_write_file(stSrc.pcData, "LICENSE", "Apache License 2.0\n");
  dao__test_write_file(stSrc.pcData, "THIRD_PARTY_NOTICES.md", "# notices\n");
  dao__test_write_file(stSrc.pcData, "CONTRIBUTING.md", "# contributing\n");
  dao__test_write_file(stSrc.pcData, "SECURITY.md", "# security\n");
  dao__test_write_file(stSrc.pcData, "PRIVACY.md", "# privacy\n");
  dao__test_write_file(stSrc.pcData, ".gitattributes", "* text=auto\n");
  dao__test_write_file(stSrc.pcData, ".github/workflows/ci.yml", "name: CI\n");
  dao__test_write_file(stSrc.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  dao__test_write_file(stSrc.pcData, "ti/dao/public/dao-ti-ok.md", "# public card\n");
  dao__test_write_file(stSrc.pcData, "ti/dao/private/dao-ti-priv.md",
                       "---\nid: dao-ti-priv\n---\nsecret\n");
  dao__test_write_file(stSrc.pcData, "ti/dao/protected/dao-ti-prot.md",
                       "---\nid: dao-ti-prot\n---\ninternal\n");

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_export(stSrc.pcData, stDst.pcData, DM_FALSE, &stRep, &stErr),
            "TC09 oss-export ok");
  DAO_CHECK((0u == stRep.uFindingsLen) && (DM_FALSE == stRep.bAborted) &&
                (stRep.uExportedFiles >= 2u),
            "TC09 zero findings & exported");
  (void)dao_plat_path_join(&stChk, stDst.pcData, ".dao-oss-export");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChk.pcData), "TC09 marker file written");
  (void)dao_plat_path_join(&stChk, stDst.pcData, "ti/dao/private/dao-ti-priv.md");
  DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChk.pcData), "TC09 private excluded");
  (void)dao_plat_path_join(&stChk, stDst.pcData, "ti/dao/protected/dao-ti-prot.md");
  DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChk.pcData), "TC09 protected excluded");
  {
    static const char *const s_apcOssTops[] = {
        ".gitattributes", "THIRD_PARTY_NOTICES.md", "CONTRIBUTING.md",       "LICENSE",
        "SECURITY.md",    "PRIVACY.md",             ".github/workflows/ci.yml"};
    size_t uTop = 0u;
    for (uTop = 0u; uTop < (sizeof(s_apcOssTops) / sizeof(s_apcOssTops[0])); uTop++)
    {
      (void)dao_plat_path_join(&stChk, stDst.pcData, s_apcOssTops[uTop]);
      DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChk.pcData),
                "TC09 OSS governance/CI file exported");
    }
  }
  dao_oss_report_free(&stRep);

  /* DAO-093: private_terms.toml 加载计数在 oss_check 与 oss_export 中准确透传且私词文件永不导出 */
  dao__test_write_file(stSrc.pcData, "ti/qi/private/private_terms.toml",
                       "terms = [\"secret_codename_xyz\"]\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check(stSrc.pcData, DM_TRUE, &stRep, &stErr),
            "TC09 oss-check with private_terms.toml ok");
  DAO_CHECK((0u == stRep.uFindingsLen) && (stRep.uPrivateTermsLoaded > 0u),
            "TC09 oss-check loads private_terms > 0");
  dao_oss_report_free(&stRep);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_export(stSrc.pcData, stDst.pcData, DM_FALSE, &stRep, &stErr),
            "TC09 oss-export with private_terms.toml ok");
  DAO_CHECK((0u == stRep.uFindingsLen) && (DM_FALSE == stRep.bAborted) &&
                (stRep.uPrivateTermsLoaded > 0u),
            "TC09 oss-export preserves uPrivateTermsLoaded > 0");
  (void)dao_plat_path_join(&stChk, stDst.pcData, "ti/qi/private/private_terms.toml");
  DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChk.pcData),
            "TC09 private_terms.toml never exported to dest");
  dao_oss_report_free(&stRep);

  /* 同目录已有 .dao-oss-export 标记时无 --force 允许幂等覆写 */
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_export(stSrc.pcData, stDst.pcData, DM_FALSE, &stRep, &stErr),
            "TC09 re-export marked dir allowed");
  dao_oss_report_free(&stRep);

  /* 非空无标记目录拒绝覆写，传 bForce=DM_TRUE 放行 */
  {
    dao_sb_st stGuard;
    dao_sb_init(&stGuard);
    dao__test_make_tmp_dir("tc09_guard", &stGuard);
    dao__test_write_file(stGuard.pcData, "keep.txt", "do not delete\n");
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_ARGS ==
                  dao_oss_export(stSrc.pcData, stGuard.pcData, DM_FALSE, &stRep, &stErr),
              "TC09 non-empty unmarked dir protected");
    dao_oss_report_free(&stRep);
    (void)dao_plat_path_join(&stChk, stGuard.pcData, "keep.txt");
    DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChk.pcData), "TC09 user file preserved");
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_oss_export(stSrc.pcData, stGuard.pcData, DM_TRUE, &stRep, &stErr),
              "TC09 force overwrite allowed");
    dao_oss_report_free(&stRep);
    (void)dm_fs_rm_rf(stGuard.pcData);
    dao_sb_free(&stGuard);
  }

  /* public/ 含泄密时 oss-export 中止且不写出泄密文件 */
  {
    dao_sb_st stLeakDst;
    dao_sb_st stLeakLine;
    dao_sb_init(&stLeakDst);
    dao_sb_init(&stLeakLine);
    dao__test_make_tmp_dir("tc09_leak_dst", &stLeakDst);
    (void)dao_sb_append(&stLeakLine, "leaked path ");
    (void)dao_sb_append(&stLeakLine, "/Users");
    (void)dao_sb_append(&stLeakLine, "/bob/secret\n");
    dao__test_write_file(stSrc.pcData, "ti/dao/public/dao-ti-leak.md", stLeakLine.pcData);
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK ==
                  dao_oss_export(stSrc.pcData, stLeakDst.pcData, DM_FALSE, &stRep, &stErr),
              "TC09 leak export returns report");
    DAO_CHECK((DM_TRUE == stRep.bAborted) && (stRep.uFindingsLen > 0u),
              "TC09 leak aborts oss-export");
    (void)dao_plat_path_join(&stChk, stLeakDst.pcData, "ti/dao/public/dao-ti-leak.md");
    DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChk.pcData),
              "TC09 leaked file not exported to dest");
    dao_oss_report_free(&stRep);
    (void)dm_fs_rm_rf(stLeakDst.pcData);
    dao_sb_free(&stLeakLine);
    dao_sb_free(&stLeakDst);
  }

  (void)dm_fs_rm_rf(stSrc.pcData);
  (void)dm_fs_rm_rf(stDst.pcData);
  dao_sb_free(&stChk);
  dao_sb_free(&stDst);
  dao_sb_free(&stSrc);
  return;
}

static bool_t dao__test_make_symlink(dm_in const char *pcTarget, dm_in const char *pcLink)
{
  dm_fs_st stReq;
  int iRc = 0;

  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_symlink(NULL, &stReq, pcTarget, pcLink, 0, NULL);
  dm_fs_req_cleanup(&stReq);
  return (0 == iRc) ? DM_TRUE : DM_FALSE;
}

/* ==========================================================================
 * TC-DAO-09B: ti/skill 白名单对称性（扫描、导出、泄密拦截与 symlink 阻断）
 * ========================================================================== */

static void dao__tc_09b_oss_ti_skill(void)
{
  dao_sb_st stSrc;
  dao_sb_st stDst;
  dao_sb_st stChk;
  dao_oss_report_st stRep;
  dao_error_st stErr;

  dao_sb_init(&stSrc);
  dao_sb_init(&stDst);
  dao_sb_init(&stChk);
  dao__test_make_tmp_dir("tc09b_src", &stSrc);
  dao__test_make_tmp_dir("tc09b_dst", &stDst);

  dao__test_write_file(stSrc.pcData, "README.md", "# clean repo\n");
  dao__test_write_file(stSrc.pcData, "LICENSE", "Apache License 2.0\n");
  dao__test_write_file(stSrc.pcData, "THIRD_PARTY_NOTICES.md", "# notices\n");
  dao__test_write_file(stSrc.pcData, "CONTRIBUTING.md", "# contributing\n");
  dao__test_write_file(stSrc.pcData, "SECURITY.md", "# security\n");
  dao__test_write_file(stSrc.pcData, "PRIVACY.md", "# privacy\n");
  dao__test_write_file(stSrc.pcData, ".gitattributes", "* text=auto\n");
  dao__test_write_file(stSrc.pcData, ".github/workflows/ci.yml", "name: CI\n");
  dao__test_write_file(stSrc.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  dao__test_write_file(stSrc.pcData, "ti/dao/public/dao-ti-ok.md", "# public card\n");
  dao__test_write_file(stSrc.pcData, "ti/dao/private/dao-ti-secret.md",
                       "---\nid: dao-ti-secret\n---\nprivate\n");
  dao__test_write_file(stSrc.pcData, "ti/skill/dao/SKILL.md",
                       "---\nname: dao\ndescription: clean ti skill\n---\n# ti skill\n");

  /* 1. 干净的 ti/skill/dao/SKILL.md 纳入白名单，oss-check 0 findings 且 oss-export 导出 */
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_export(stSrc.pcData, stDst.pcData, DM_FALSE, &stRep, &stErr),
            "TC09B ti/skill clean oss-export ok");
  DAO_CHECK((0u == stRep.uFindingsLen) && (DM_FALSE == stRep.bAborted) &&
                (stRep.uExportedFiles >= 3u),
            "TC09B ti/skill clean exported with 0 findings");
  (void)dao_plat_path_join(&stChk, stDst.pcData, "ti/skill/dao/SKILL.md");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChk.pcData),
            "TC09B ti/skill/dao/SKILL.md exported to dest");
  dao_oss_report_free(&stRep);

  /* 2. ti/skill/dao/SKILL.md 含硬编码路径或引用非公开卡时必须被 oss-check 拦截 */
  {
    dao_sb_st stLeak;
    dao_sb_init(&stLeak);
    (void)dao_sb_append(&stLeak, "---\nname: dao\n---\nleak: ");
    (void)dao_sb_append(&stLeak, "/Users");
    (void)dao_sb_append(&stLeak, "/alice/private\nref: dao-ti-secret\n");
    dao__test_write_file(stSrc.pcData, "ti/skill/dao/SKILL.md", stLeak.pcData);
    dao_sb_free(&stLeak);

    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_oss_check(stSrc.pcData, DM_TRUE, &stRep, &stErr),
              "TC09B ti/skill leak oss-check runs");
    DAO_CHECK(stRep.uFindingsLen >= 2u,
              "TC09B ti/skill catches hardcoded-path and nonpublic-ref leaks");
    dao_oss_report_free(&stRep);
  }

  /* 3. ti/skill 为 symlink 时被 oss-check 触发 symlink-not-allowed 阻断 */
  {
    dao_sb_st stSymSrc;
    dao_sb_st stTarget;
    dao_sb_st stLink;
    bool_t bSymBlocked = DM_FALSE;
    size_t uIdx = 0u;

    dao_sb_init(&stSymSrc);
    dao_sb_init(&stTarget);
    dao_sb_init(&stLink);
    dao__test_make_tmp_dir("tc09b_sym", &stSymSrc);
    dao__test_write_file(stSymSrc.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
    dao__test_write_file(stSymSrc.pcData, "ti/dao/public/dao-ti-ok.md", "# ok\n");
    dao__test_write_file(stSymSrc.pcData, "ext_skill/dao/SKILL.md", "# external\n");
    (void)dao_plat_path_join(&stTarget, stSymSrc.pcData, "ext_skill");
    (void)dao_plat_path_join(&stLink, stSymSrc.pcData, "ti/skill");
    if (DM_TRUE == dao__test_make_symlink(stTarget.pcData, stLink.pcData))
    {
      dao_err_clear(&stErr);
      DAO_CHECK(DAO_ERR_OK == dao_oss_check(stSymSrc.pcData, DM_TRUE, &stRep, &stErr),
                "TC09B ti/skill symlink check runs");
      for (uIdx = 0u; uIdx < stRep.uFindingsLen; uIdx++)
      {
        if (0 == strcmp(stRep.pstFindings[uIdx].pcRule, "symlink-not-allowed"))
        {
          bSymBlocked = DM_TRUE;
        }
      }
      DAO_CHECK(DM_TRUE == bSymBlocked, "TC09B ti/skill symlink rejected by oss-check");
      dao_oss_report_free(&stRep);
    }
    (void)dm_fs_rm_rf(stSymSrc.pcData);
    dao_sb_free(&stLink);
    dao_sb_free(&stTarget);
    dao_sb_free(&stSymSrc);
  }

  (void)dm_fs_rm_rf(stSrc.pcData);
  (void)dm_fs_rm_rf(stDst.pcData);
  dao_sb_free(&stChk);
  dao_sb_free(&stDst);
  dao_sb_free(&stSrc);
  return;
}

/* ==========================================================================
 * TC-DAO-09C: yong/<flow>/lib/ 开源永久隔离校验（含 bootstrap-research.md 与 lib/public/）
 * ========================================================================== */

static void dao__tc_09c_oss_flow_lib_isolated(void)
{
  dao_sb_st stSrc;
  dao_sb_st stDst;
  dao_sb_st stChk;
  dao_init_flow_opt_st stOpt;
  dao_init_flow_res_st stInitRes;
  dao_oss_report_st stRep;
  dao_error_st stErr;
  dao_sb_st stRaw;

  dao_sb_init(&stSrc);
  dao_sb_init(&stDst);
  dao_sb_init(&stChk);
  dao_sb_init(&stRaw);
  dao__test_make_tmp_dir("tc09c_src", &stSrc);
  dao__test_make_tmp_dir("tc09c_dst", &stDst);

  dao__test_write_file(stSrc.pcData, "README.md", "# clean repo\n");
  dao__test_write_file(stSrc.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  dao__test_write_file(stSrc.pcData, "ti/dao/public/dao-ti-ok.md", "# public card\n");

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcRoot = stSrc.pcData;
  stOpt.pcFlow = "lib-iso";
  stOpt.pcTitle = "\xe9\x9a\x94\xe7\xa6\xbb\xe9\xaa\x8c\xe8\xaf\x81\xe6\xb5\x81";
  stOpt.pcRoles = "\xe8\xa7\x84\xe5\x88\x92,\xe6\x89\xa7\xe8\xa1\x8c,\xe8\xb4\xa8\xe6\xa3\x80";
  stOpt.bForce = DM_FALSE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_init_flow(&stOpt, &stInitRes, &stErr),
            "TC09C init-flow lib-iso ok");
  dao_init_flow_res_free(&stInitRes);

  /* 在 yong/lib-iso/lib/ 及恶意构造的 lib/public/ 下放入含版权原文与本机路径的材料 */
  (void)dao_sb_append(&stRaw, "# Bootstrap Research\nCopyright excerpt from external book.\n");
  (void)dao_sb_append(&stRaw, "local note: /Users");
  (void)dao_sb_append(&stRaw, "/alice/internal/notes.txt\n");
  dao__test_write_file(stSrc.pcData, "yong/lib-iso/lib/bootstrap-research.md", stRaw.pcData);
  dao__test_write_file(stSrc.pcData, "yong/lib-iso/lib/public/copyright_raw.md", stRaw.pcData);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check(stSrc.pcData, DM_TRUE, &stRep, &stErr),
            "TC09C oss-check runs ok");
  DAO_CHECK(0u == stRep.uFindingsLen,
            "TC09C yong/<flow>/lib/ isolated with 0 findings despite raw notes");
  DAO_CHECK(DM_TRUE == dao_sv_contains(&stRep.stIsoLib, "yong/lib-iso/lib"),
            "TC09C stIsoLib records yong/lib-iso/lib");
  dao_oss_report_free(&stRep);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_export(stSrc.pcData, stDst.pcData, DM_FALSE, &stRep, &stErr),
            "TC09C oss-export runs ok");
  DAO_CHECK((DM_FALSE == stRep.bAborted) && (0u == stRep.uFindingsLen),
            "TC09C oss-export succeeds cleanly");
  (void)dao_plat_path_join(&stChk, stDst.pcData, "yong/lib-iso/README.md");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChk.pcData),
            "TC09C public flow README.md exported");
  (void)dao_plat_path_join(&stChk, stDst.pcData, "yong/lib-iso/lib");
  DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChk.pcData),
            "TC09C yong/<flow>/lib dir excluded from oss-export");
  (void)dao_plat_path_join(&stChk, stDst.pcData, "yong/lib-iso/lib/README.md");
  DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChk.pcData),
            "TC09C yong/<flow>/lib/README.md excluded from oss-export");
  (void)dao_plat_path_join(&stChk, stDst.pcData, "yong/lib-iso/lib/bootstrap-research.md");
  DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChk.pcData),
            "TC09C yong/<flow>/lib/bootstrap-research.md excluded from oss-export");
  (void)dao_plat_path_join(&stChk, stDst.pcData, "yong/lib-iso/lib/public/copyright_raw.md");
  DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChk.pcData),
            "TC09C yong/<flow>/lib/public/ nested dir also excluded from oss-export");
  dao_oss_report_free(&stRep);

  (void)dm_fs_rm_rf(stSrc.pcData);
  (void)dm_fs_rm_rf(stDst.pcData);
  dao_sb_free(&stRaw);
  dao_sb_free(&stChk);
  dao_sb_free(&stDst);
  dao_sb_free(&stSrc);
  return;
}

/* ==========================================================================
 * TC-DAO-13: dao init-flow 确定性业务流脚手架测试
 * ========================================================================== */

static void dao__tc_13_init_flow(void)
{
  dao_sb_st stRoot;
  dao_sb_st stChk;
  dao_init_flow_opt_st stOpt;
  dao_init_flow_res_st stRes;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_check_report_st stChkRep;
  dao_oss_report_st stOssRep;
  dao_error_st stErr;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  char acLongName[65];

  dao_sb_init(&stRoot);
  dao_sb_init(&stChk);
  dao__test_make_tmp_dir("tc13_init", &stRoot);
  dao__test_write_file(stRoot.pcData, "ti/config.toml",
                       "[cards]\nwarn_bytes = 10240\ncascade_max_bytes = 32768\n");
  dao__test_write_file(stRoot.pcData, "ti/skill/dao/SKILL.md",
                       "---\nname: dao\ndescription: ti skill\n---\n# dao\n");

  /* 1. 合法/非法流名边界与保留名校验 */
  DAO_CHECK(DM_TRUE == dao_init_flow_name_valid("a"), "TC13 single char flow valid");
  DAO_CHECK(DM_TRUE == dao_init_flow_name_valid("demo-flow_01"), "TC13 normal flow valid");
  memset(acLongName, 'a', 63u);
  acLongName[63] = '\0';
  DAO_CHECK(DM_TRUE == dao_init_flow_name_valid(acLongName), "TC13 63-byte flow valid");
  acLongName[63] = 'a';
  acLongName[64] = '\0';
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid(acLongName), "TC13 64-byte flow rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid(""), "TC13 empty rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid("../evil"), "TC13 traversal rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid("a/b"), "TC13 slash rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid("a\\b"), "TC13 backslash rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid("DemoFlow"), "TC13 uppercase rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid("has space"), "TC13 whitespace rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid("-lead"), "TC13 leading dash rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid("_lead"), "TC13 leading underscore rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid("ti"), "TC13 reserved 'ti' rejected");
  DAO_CHECK(DM_FALSE == dao_init_flow_name_valid("yong"), "TC13 reserved 'yong' rejected");

  /* 2. 通过 dao_init_flow 拒绝非法名与保留名 */
  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcRoot = stRoot.pcData;
  stOpt.pcFlow = "../evil";
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_init_flow(&stOpt, &stRes, &stErr),
            "TC13 dao_init_flow rejects traversal");
  stOpt.pcFlow = "ti";
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_init_flow(&stOpt, &stRes, &stErr),
            "TC13 dao_init_flow rejects reserved ti");
  stOpt.pcFlow = "yong";
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_init_flow(&stOpt, &stRes, &stErr),
            "TC13 dao_init_flow rejects reserved yong");

  /* 3. 合法创建（含 --title 与 --roles，含空格/空项/重复与特殊字符转义） */
  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcRoot = stRoot.pcData;
  stOpt.pcFlow = "demo-flow";
  stOpt.pcTitle = "  \xe6\xbc\x94\xe7\xa4\xba\xe6\xb5\x81 \"alpha\" \\ test  ";
  stOpt.pcRoles =
      " \xe8\xa7\x84\xe5\x88\x92 , , \xe6\x89\xa7\xe8\xa1\x8c , \xe8\xb4\xa8\xe6\xa3\x80 , "
      "\xe8\xa7\x84\xe5\x88\x92 , \xe6\x80\xbb\xe7\x9b\x91 ";
  stOpt.bForce = DM_FALSE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_init_flow(&stOpt, &stRes, &stErr), "TC13 init-flow demo-flow ok");
  DAO_CHECK(31u == stRes.stDirsCreated.uLen, "TC13 31 scaffold dirs created");
  DAO_CHECK(5u == stRes.stFilesWritten.uLen, "TC13 5 scaffold files written");
  dao_init_flow_res_free(&stRes);

  /* 验证目录与关键文件完整存在 */
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/dao/public");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 dao/public exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/shi/private");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 shi/private exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/shi/public/workflow");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 shi/public/workflow exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/shi/public/workflow/roles");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 shi/public/workflow/roles exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/shi/protected/pack");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 shi/protected/pack exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/shi/public/pack");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 shi/public/pack exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/shi/private/workflow");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 shi/private/workflow exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/shi/private/tmp");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 shi/private/tmp exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/shi/private/pack");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 shi/private/pack exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/data/records");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 data/records exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/qi/private/config");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 qi/private/config exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/lib");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_dir(stChk.pcData), "TC13 lib/ exists");
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/lib/README.md");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChk.pcData), "TC13 lib/README.md exists");
  DAO_CHECK(DM_OK == dm_fs_read_file(stChk.pcData, 0u, &pcRaw, &uRawLen), "TC13 read lib/README.md");
  if (NULL != pcRaw)
  {
    DAO_CHECK(NULL != strstr(pcRaw, "bootstrap-research.md"),
              "TC13 lib/README.md specifies bootstrap-research.md");
    DAO_CHECK(NULL != strstr(pcRaw, "\xe9\x9d\x9e\xe5\xbc\x80\xe6\xba\x90\xe9\x9a\x94\xe7\xa6\xbb\xe5\x8c\xba"),
              "TC13 lib/README.md declares non-OSS isolation zone");
    dm_free(pcRaw);
    pcRaw = NULL;
  }
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/qi/public/config/machine.example.json");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChk.pcData), "TC13 machine.example.json exists");

  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/config.toml");
  DAO_CHECK(DM_OK == dm_fs_read_file(stChk.pcData, 0u, &pcRaw, &uRawLen), "TC13 read config.toml");
  if (NULL != pcRaw)
  {
    DAO_CHECK(NULL != strstr(pcRaw, "require_artifacts_stages"),
              "TC13 config.toml v5 includes require_artifacts_stages comment template");
    dm_free(pcRaw);
    pcRaw = NULL;
  }

  /* 验证 machine.example.json 可被 JSON 解析且含 ${DAO_ROOT} */
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/qi/public/config/machine.example.json");
  DAO_CHECK(DM_OK == dm_fs_read_file(stChk.pcData, 0u, &pcRaw, &uRawLen),
            "TC13 read machine.example.json");
  if (NULL != pcRaw)
  {
    dao_json_st *pstDoc = NULL;
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_json_parse(pcRaw, &pstDoc, &stErr),
              "TC13 machine.example.json valid JSON with escaped title");
    DAO_CHECK(NULL != strstr(pcRaw, "${DAO_ROOT}"), "TC13 machine.example.json uses ${DAO_ROOT}");
    dao_json_free(pstDoc);
    dm_free(pcRaw);
    pcRaw = NULL;
  }

  /* 验证 SKILL.md 含 frontmatter 与五大身份切片 */
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/skill/demo-flow/SKILL.md");
  DAO_CHECK(DM_OK == dm_fs_read_file(stChk.pcData, 0u, &pcRaw, &uRawLen), "TC13 read SKILL.md");
  if (NULL != pcRaw)
  {
    DAO_CHECK(NULL != strstr(pcRaw, "name: demo-flow"), "TC13 SKILL.md has name");
    DAO_CHECK(NULL != strstr(pcRaw, "description: "), "TC13 SKILL.md has description");
    DAO_CHECK(NULL != strstr(pcRaw, "## \xe5\x85\xa8\xe5\x91\x98"), "TC13 SKILL.md has 全员");
    DAO_CHECK(NULL != strstr(pcRaw, "## \xe5\xb2\x97\xe4\xbd\x8d"), "TC13 SKILL.md has 岗位");
    DAO_CHECK(NULL != strstr(pcRaw, "## \xe8\xb4\xa8\xe6\xa3\x80"), "TC13 SKILL.md has 质检");
    DAO_CHECK(NULL != strstr(pcRaw, "## \xe5\xb7\xa5\xe5\xa4\xb4"), "TC13 SKILL.md has 工头");
    DAO_CHECK(NULL != strstr(pcRaw, "## \xe6\x80\xbb\xe7\x9b\x91"), "TC13 SKILL.md has 总监");
    DAO_CHECK(NULL == strstr(pcRaw, "## \xe6\x80\xbb\xe6\x8e\xa7"),
              "TC13 SKILL.md does not use old 总控 heading");
    DAO_CHECK(NULL != strstr(pcRaw, "select-chain"),
              "TC13 SKILL.md v5 documents select-chain");
    DAO_CHECK(NULL != strstr(pcRaw, "delivery_receipt"),
              "TC13 SKILL.md v5 documents one-step finish delivery_receipt");
    DAO_CHECK(NULL != strstr(pcRaw, "\xe4\xb8\x89\xe6\xa1\xa3\xe9\x98\xb5\xe5\x9e\x8b"),
              "TC13 SKILL.md v5 uses 三档阵型");
    DAO_CHECK(NULL != strstr(pcRaw, "\xe6\x89\xb9\xe5\x86\x99\xe5\x88\x86\xe7\xa6\xbb"),
              "TC13 SKILL.md v5 documents approve/write separation");
    DAO_CHECK(NULL != strstr(pcRaw, "dao report-gap"),
              "TC13 SKILL.md v5 documents MPSC dao report-gap");
    DAO_CHECK(NULL == strstr(pcRaw, "\xe5\x94\xaf\xe4\xb8\x80 `dao write`"),
              "TC13 SKILL.md v5 has no legacy 唯一 dao write");
    DAO_CHECK(NULL == strstr(pcRaw, "\xe5\x8f\x8c\xe6\xae\xb5\xe9\x98\xb5\xe5\x9e\x8b"),
              "TC13 SKILL.md v5 has no legacy 双段阵型");
    DAO_CHECK(NULL == strstr(pcRaw, "\xe5\x9b\x9b\xe5\xb1\x82\xe5\x8d\x8f\xe4\xbd\x9c"),
              "TC13 SKILL.md has no deprecated 四层协作");
    DAO_CHECK(NULL == strstr(pcRaw, "\xe8\xae\xbe\xe8\xae\xa1\xe5\xb7\xa5\xe5\xa4\xb4"),
              "TC13 SKILL.md has no deprecated 设计工头");
    DAO_CHECK(NULL == strstr(pcRaw, "shi/public/common"),
              "TC13 SKILL.md has no legacy shi/public/common");
    DAO_CHECK(NULL == strstr(pcRaw, "shi/public/bot"),
              "TC13 SKILL.md has no legacy shi/public/bot");
    DAO_CHECK(NULL == strstr(pcRaw, "shi/public/agent"),
              "TC13 SKILL.md has no legacy shi/public/agent");
    dm_free(pcRaw);
    pcRaw = NULL;
  }

  /* 验证 README.md 对齐 0.2.1 新势层目录（workflow/roles + pack + tmp）、不含旧目录与 --roles 岗位编制表 */
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/README.md");
  DAO_CHECK(DM_OK == dm_fs_read_file(stChk.pcData, 0u, &pcRaw, &uRawLen), "TC13 read README.md");
  if (NULL != pcRaw)
  {
    DAO_CHECK(NULL != strstr(pcRaw, "shi/public/workflow/"),
              "TC13 README has 0.2.1 shi/public/workflow/");
    DAO_CHECK(NULL != strstr(pcRaw, "shi/public/workflow/roles/"),
              "TC13 README has 0.2.1 shi/public/workflow/roles/");
    DAO_CHECK(NULL != strstr(pcRaw, "shi/public/pack/"), "TC13 README has shi/public/pack/");
    DAO_CHECK(NULL != strstr(pcRaw, "shi/protected/"), "TC13 README has shi/protected/");
    DAO_CHECK(NULL != strstr(pcRaw, "shi/private/"), "TC13 README has shi/private/");
    DAO_CHECK(NULL != strstr(pcRaw, "tmp/"), "TC13 README documents tmp/");
    DAO_CHECK(NULL != strstr(pcRaw, "shi-ti-base-roles"),
              "TC13 README notes unified shi-ti-base-roles inheritance");
    DAO_CHECK(NULL == strstr(pcRaw, "shi/public/common"),
              "TC13 README has no legacy shi/public/common");
    DAO_CHECK(NULL == strstr(pcRaw, "shi/public/bot"),
              "TC13 README has no legacy shi/public/bot");
    DAO_CHECK(NULL == strstr(pcRaw, "shi/public/agent"),
              "TC13 README has no legacy shi/public/agent");
    DAO_CHECK(NULL == strstr(pcRaw, "shi/private/common"),
              "TC13 README has no legacy shi/private/common");
    DAO_CHECK(NULL == strstr(pcRaw, "common,bot,agent"),
              "TC13 README has no legacy common,bot,agent brace list");
    DAO_CHECK(NULL != strstr(pcRaw, "`lib/`"), "TC13 README documents lib/ directory");
    DAO_CHECK(NULL != strstr(pcRaw, "shi-demo-flow-pack-default"),
              "TC13 README notes default public pack naming");
    DAO_CHECK(NULL != strstr(pcRaw, "L2\xe2\x86\x92L1\xe2\x86\x92\xe5\x85\xac\xe5\x85\xb1\xe5\x8c\x85"),
              "TC13 README notes L2->L1->public fallback");
    DAO_CHECK(NULL != strstr(pcRaw, "<layer>-<flow>-<slug>"),
              "TC13 README notes unified card naming");
    DAO_CHECK(NULL != strstr(pcRaw, "\xe5\x8f\x8c\xe6\xa0\xb9\xe5\xb9\xb6\xe8\xa1\x8c"),
              "TC13 README notes dual-root parallel");
    DAO_CHECK(NULL != strstr(pcRaw, "\xe5\x88\x9d\xe5\xa7\x8b\xe5\xb2\x97\xe4\xbd\x8d\xe7\xbc\x96\xe5\x88\xb6\xe8\xa1\xa8"),
              "TC13 README has initial role table");
    DAO_CHECK(NULL != strstr(pcRaw,
                             "\xe8\x96\x84\xe4\xb8\xbb\xe6\x8e\xa7 + "
                             "\xe7\xba\xb5\xe5\x90\x91\xe9\xa2\x86\xe5\x9f\x9f"
                             "\xe6\x9e\xb6\xe6\x9e\x84\xe5\xb8\x88/\xe4\xb8\xbb\xe5\x88\x9b"),
              "TC13 README notes thin coordinator + vertical domain architect skeleton");
    DAO_CHECK(NULL == strstr(pcRaw, "\xe8\x96\x84\xe4\xb8\xbb\xe6\x8e\xa7 + \xe6\xb3\xa2\xe6\xac\xa1\xe5\xb7\xa5\xe5\xa4\xb4"),
              "TC13 README has no deprecated thin coordinator + wave foreman skeleton");
    DAO_CHECK(NULL != strstr(pcRaw,
                             "\xe6\x8c\x89\xe7\xb2\x92\xe5\xba\xa6\xe5\x88\x86\xe8\xb4\xa3\xe4\xb8\x8e\xe4\xb8\x89\xe6\xa1\xa3\xe9\x98\xb5\xe5\x9e\x8b\xe5\xae\x9a\xe4\xbd\x8d"),
              "TC13 README role table header matches granularity + three-tier formation");
    DAO_CHECK(NULL != strstr(pcRaw, "select-chain"),
              "TC13 README v5 documents select-chain");
    DAO_CHECK(NULL != strstr(pcRaw, "delivery_receipt"),
              "TC13 README v5 documents one-step finish delivery_receipt");
    DAO_CHECK(NULL == strstr(pcRaw, "\xe5\x8f\x8c\xe6\xae\xb5\xe9\x98\xb5\xe5\x9e\x8b"),
              "TC13 README v5 has no legacy 双段阵型");
    DAO_CHECK(NULL == strstr(pcRaw, "\xe5\x94\xaf\xe4\xb8\x80 `dao write`"),
              "TC13 README v5 has no legacy 唯一 dao write");
    DAO_CHECK(NULL == strstr(pcRaw, "\xe5\x9b\x9b\xe5\xb1\x82\xe5\x8d\x8f\xe4\xbd\x9c"),
              "TC13 README has no deprecated 四层协作");
    DAO_CHECK(NULL == strstr(pcRaw, "\xe8\xae\xbe\xe8\xae\xa1\xe5\xb7\xa5\xe5\xa4\xb4"),
              "TC13 README has no deprecated 设计工头");
    DAO_CHECK(NULL != strstr(pcRaw, "| \xe8\xa7\x84\xe5\x88\x92 |"), "TC13 README renders role 规划");
    DAO_CHECK(NULL != strstr(pcRaw, "| \xe6\x89\xa7\xe8\xa1\x8c |"), "TC13 README renders role 执行");
    DAO_CHECK(NULL != strstr(pcRaw, "| \xe8\xb4\xa8\xe6\xa3\x80 |"), "TC13 README renders role 质检");
    DAO_CHECK(NULL != strstr(pcRaw, "| \xe6\x80\xbb\xe7\x9b\x91 |"), "TC13 README renders role 总监");
    dm_free(pcRaw);
    pcRaw = NULL;
  }

  /* 验证 config.toml 可加载且 role_order 自动去重补齐 总监 */
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo-flow", &stCfg, &stErr),
            "TC13 generated config.toml loads cleanly");
  DAO_CHECK(4u == stCfg.stRoleOrder.uLen, "TC13 role_order deduped and completed to 4");
  DAO_CHECK(DM_TRUE == dao_sv_contains(&stCfg.stRoleOrder, "\xe8\xa7\x84\xe5\x88\x92"),
            "TC13 role_order has 规划");
  DAO_CHECK(DM_FALSE == dao_sv_contains(&stCfg.stRoleOrder, "\xe6\x80\xbb\xe6\x8e\xa7"),
            "TC13 role_order does not auto-append 总控");
  DAO_CHECK(DM_TRUE == dao_sv_contains(&stCfg.stRoleOrder, "\xe6\x80\xbb\xe7\x9b\x91"),
            "TC13 role_order has 总监");
  DAO_CHECK(stCfg.stBottomLine.uLen >= 3u, "TC13 bottom_line populated");
  DAO_CHECK(stCfg.stSearch.uSynonymGroups >= 3u, "TC13 synonyms populated");

  /* 验证 dao check（0 errors）与 dao oss-check（0 findings） */
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo-flow", &stLib, &stErr),
            "TC13 lib load ok");
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, &stCfg, &stChkRep), "TC13 check runs");
  DAO_CHECK((0u == stChkRep.uErrors) && (0u == stChkRep.uMissed), "TC13 check 0 errors");
  dao_check_report_free(&stChkRep);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check(stRoot.pcData, DM_TRUE, &stOssRep, &stErr),
            "TC13 oss-check runs");
  DAO_CHECK(0u == stOssRep.uFindingsLen, "TC13 generated flow passes oss-check with 0 findings");
  dao_oss_report_free(&stOssRep);

  /* 4. 目标已存在无 --force 拒绝，绝不覆盖；写入运行数据后 --force 成功且不删运行数据 */
  dao__test_write_file(stRoot.pcData, "yong/demo-flow/data/records/keep.jsonl", "{\"k\":1}\n");
  stOpt.bForce = DM_FALSE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_CONFLICT == dao_init_flow(&stOpt, &stRes, &stErr),
            "TC13 existing flow without --force rejected");
  stOpt.bForce = DM_TRUE;
  stOpt.pcTitle = "\xe6\x96\xb0\xe6\xa0\x87\xe9\xa2\x98";
  stOpt.pcRoles = NULL;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_init_flow(&stOpt, &stRes, &stErr),
            "TC13 existing flow with --force succeeds");
  DAO_CHECK(0u == stRes.stDirsCreated.uLen, "TC13 force on complete tree creates 0 new dirs");
  DAO_CHECK(5u == stRes.stFilesWritten.uLen, "TC13 force overwrites 5 scaffold files");
  dao_init_flow_res_free(&stRes);
  (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/data/records/keep.jsonl");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChk.pcData),
            "TC13 force preserves existing data/records files");

  /* 5. symlink 目标即使传 --force 也必须拒绝 */
  {
    dao_sb_st stExtDir;
    dao_sb_st stSymFlow;
    dao_sb_init(&stExtDir);
    dao_sb_init(&stSymFlow);
    dao__test_make_tmp_dir("tc13_ext", &stExtDir);
    (void)dao_plat_path_join(&stSymFlow, stRoot.pcData, "yong/sym-flow");
    if (DM_TRUE == dao__test_make_symlink(stExtDir.pcData, stSymFlow.pcData))
    {
      stOpt.pcFlow = "sym-flow";
      stOpt.bForce = DM_TRUE;
      dao_err_clear(&stErr);
      DAO_CHECK(DAO_ERR_CONFLICT == dao_init_flow(&stOpt, &stRes, &stErr),
                "TC13 symlink target rejected even with --force");
      (void)dao_plat_path_join(&stChk, stExtDir.pcData, "config.toml");
      DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChk.pcData),
                "TC13 symlink target directory untouched");
    }
    /* 5b. 新增 shi/public/workflow 子目录为 symlink 时，即使 --force 也必须拒绝 */
    {
      (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/demo-flow/shi/public/workflow");
      (void)dm_fs_rm_rf(stChk.pcData);
      if (DM_TRUE == dao__test_make_symlink(stExtDir.pcData, stChk.pcData))
      {
        stOpt.pcFlow = "demo-flow";
        stOpt.bForce = DM_TRUE;
        dao_err_clear(&stErr);
        DAO_CHECK(DAO_ERR_CONFLICT == dao_init_flow(&stOpt, &stRes, &stErr),
                  "TC13 symlink shi/public/workflow rejected even with --force");
      }
    }
    (void)dm_fs_rm_rf(stExtDir.pcData);
    dao_sb_free(&stSymFlow);
    dao_sb_free(&stExtDir);
  }

  /* 6. 回归测试（D-1 & D-2）：含「工头」角色必须输出合法 --role 岗位，禁止非法 --role 工头 */
  {
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.pcRoot = stRoot.pcData;
    stOpt.pcFlow = "foreman-flow";
    stOpt.pcTitle = "\xe5\xb7\xa5\xe5\xa4\xb4\xe5\x9b\x9e\xe5\xbd\x92\xe6\xb5\x81";
    stOpt.pcRoles =
        "\xe6\xb3\xa2\xe6\xac\xa1\xe5\xb7\xa5\xe5\xa4\xb4,\xe7\xad\x96\xe5\x88\x92,"
        "\xe6\x89\xa7\xe7\xac\x94,\xe8\xb4\xa8\xe6\xa3\x80";
    stOpt.bForce = DM_FALSE;
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_init_flow(&stOpt, &stRes, &stErr),
              "TC13 init-flow foreman-flow ok");
    dao_init_flow_res_free(&stRes);

    (void)dao_plat_path_join(&stChk, stRoot.pcData, "yong/foreman-flow/README.md");
    DAO_CHECK(DM_OK == dm_fs_read_file(stChk.pcData, 0u, &pcRaw, &uRawLen),
              "TC13 read foreman-flow README.md");
    if (NULL != pcRaw)
    {
      DAO_CHECK(NULL != strstr(pcRaw,
                               "--role \xe5\xb2\x97\xe4\xbd\x8d --name "
                               "\"\xe6\xb3\xa2\xe6\xac\xa1\xe5\xb7\xa5\xe5\xa4\xb4"
                               "\xc2\xb7<\xe5\x90\x8d\xe5\xad\x97>\""),
                "TC13 foreman role uses valid --role 岗位");
      DAO_CHECK(NULL == strstr(pcRaw, "--role \xe5\xb7\xa5\xe5\xa4\xb4"),
                "TC13 README never emits invalid --role 工头");
      DAO_CHECK(NULL != strstr(pcRaw,
                               "\xe6\x8c\x89\xe7\xb2\x92\xe5\xba\xa6\xe5\x88\x86\xe8\xb4\xa3\xe4\xb8\x8e\xe4\xb8\x89\xe6\xa1\xa3\xe9\x98\xb5\xe5\x9e\x8b\xe5\xae\x9a\xe4\xbd\x8d"),
                "TC13 README uses granularity + three-tier formation header");
      DAO_CHECK(NULL != strstr(pcRaw,
                               "\xe7\xba\xb5\xe5\x90\x91\xe9\xa2\x86\xe5\x9f\x9f"
                               "\xe6\x9e\xb6\xe6\x9e\x84\xe5\xb8\x88 / \xe4\xb8\xbb\xe5\x88\x9b"),
                "TC13 README foreman hint matches vertical domain architect spec");
      DAO_CHECK(NULL != strstr(pcRaw,
                               "\xe6\x8c\x89\xe5\x9f\x9f\xe7\x9b\xb4\xe7\xae\xa1"
                               "\xe6\x9c\xac\xe5\x9f\x9f\xe6\x83\xb3+\xe5\x81\x9a"),
                "TC13 README foreman hint notes vertical think+build ownership");
      DAO_CHECK(NULL == strstr(pcRaw,
                               "\xe4\xbb\x85\xe8\x90\xbd\xe5\x9c\xb0\xe3\x80\x8c\xe5\x81\x9a\xe3\x80\x8d\xe9\x98\xb6\xe6\xae\xb5\xe5\xa4\xa7\xe6\xb4\xbb\xe5\x90\xaf\xe7\x94\xa8"),
                "TC13 README foreman hint has no deprecated build-phase-only wording");
      DAO_CHECK(NULL == strstr(pcRaw, "\xe5\x9b\x9b\xe5\xb1\x82\xe5\x8d\x8f\xe4\xbd\x9c"),
                "TC13 foreman README has no deprecated 四层协作");
      DAO_CHECK(NULL == strstr(pcRaw, "\xe8\xae\xbe\xe8\xae\xa1\xe5\xb7\xa5\xe5\xa4\xb4"),
                "TC13 foreman README has no deprecated 设计工头");
      dm_free(pcRaw);
      pcRaw = NULL;
    }
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stChk);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-14: UAT 闭环修复（view 省流 preconditions、空流 check 提示、help 清理）
 * ========================================================================== */

static bool_t dao__test_find_cli_bin(dm_in const char *pcSelfBin, dm_out dao_sb_st *pstOut)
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

static void dao__tc_14_uat_fixes(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_sb_st stFmt;
  dao_sb_st stBin;
  dao_card_st stCard;
  dao_init_flow_opt_st stOpt;
  dao_init_flow_res_st stRes;
  dao_error_st stErr;
  const dao_tool_spec_st *pstStart = NULL;
  bool_t bFoundFlowParam = DM_FALSE;
  size_t uIdx = 0u;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  dao_sb_init(&stFmt);
  dao_sb_init(&stBin);

  /* 1. [P1-3] dao_card_format 省流模式输出带编号 preconditions */
  dao__test_build_card_text(
      &stTxt,
      "id: dao-ti-uat-view\nlayer: \xe9\x81\x93\ntitle: UAT View\nparent: []\n"
      "use_when: testing brief preconditions\nnot_when: never\nproblem_types: [p1]\n"
      "preconditions:\n  - \xe5\xb7\xb2\xe8\xaf\xbb\xe5\xae\x8c\xe6\x96\x87\xe6\xa1\xa3\n"
      "  - \xe5\xb7\xb2\xe7\xa1\xae\xe8\xae\xa4\xe8\xbe\xb9\xe7\x95\x8c\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_card_parse("/r", "/r/ti/dao/public/dao-ti-uat-view.md", stTxt.pcData,
                                         &stCard, &stErr),
            "TC14 parse card ok");
  DAO_CHECK(DAO_ERR_OK == dao_card_format(&stCard, NULL, DM_TRUE, DM_TRUE, &stFmt),
            "TC14 brief format ok");
  DAO_CHECK(NULL != strstr(stFmt.pcData, "preconditions:\n"),
            "TC14 brief format includes preconditions header");
  DAO_CHECK(NULL != strstr(stFmt.pcData,
                           "  1. \xe5\xb7\xb2\xe8\xaf\xbb\xe5\xae\x8c\xe6\x96\x87\xe6\xa1\xa3\n"),
            "TC14 brief format includes numbered precondition 1");
  DAO_CHECK(NULL != strstr(stFmt.pcData,
                           "  2. \xe5\xb7\xb2\xe7\xa1\xae\xe8\xae\xa4\xe8\xbe\xb9\xe7\x95\x8c\n"),
            "TC14 brief format includes numbered precondition 2");
  DAO_CHECK(NULL != strstr(stFmt.pcData, "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"),
            "TC14 brief format preserves checklist");
  dao_card_free(&stCard);

  /* 2. [P2-2] dao_start_task flow 参数描述已清除废弃「往上带」措辞 */
  pstStart = dao_tools_find("dao_start_task");
  DAO_CHECK(NULL != pstStart, "TC14 dao_start_task spec found");
  if (NULL != pstStart)
  {
    for (uIdx = 0u; uIdx < pstStart->uParamLen; uIdx++)
    {
      if (0 == strcmp(pstStart->pstParams[uIdx].pcName, "flow"))
      {
        bFoundFlowParam = DM_TRUE;
        DAO_CHECK(NULL == strstr(pstStart->pstParams[uIdx].pcDesc, "\xe5\xbe\x80\xe4\xb8\x8a\xe5\xb8\xa6"),
                  "TC14 start-task flow param description has no 往上带");
        DAO_CHECK(0 == strcmp(pstStart->pstParams[uIdx].pcDesc, "\xe9\x80\x90\xe5\xb1\x82"),
                  "TC14 start-task flow param description is 逐层");
      }
    }
  }
  DAO_CHECK(DM_TRUE == bFoundFlowParam, "TC14 flow param exists on dao_start_task");

  /* 3. CLI 端到端实跑校验：view 省流、help start-task、空流 check 温和提示 */
  if (DM_TRUE == dao__test_find_cli_bin(pcSelfBin, &stBin))
  {
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stSpawn;

    dao__test_make_tmp_dir("tc14_cli", &stRoot);
    dao__test_write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
    dao__test_write_file(stRoot.pcData, "ti/dao/public/dao-ti-uat-view.md", stTxt.pcData);

    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.pcRoot = stRoot.pcData;
    stOpt.pcFlow = "empty-flow";
    stOpt.pcRoles = "\xe6\x9e\xb6\xe6\x9e\x84,\xe6\x89\xa7\xe7\xac\x94,\xe8\xb4\xa8\xe6\xa3\x80";
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_init_flow(&stOpt, &stRes, &stErr), "TC14 init empty-flow ok");
    dao_init_flow_res_free(&stRes);

    /* 3a. CLI dao view 默认省流带编号 preconditions */
    {
      const char *apcView[6] = {stBin.pcData, "--root", stRoot.pcData, "view", "dao-ti-uat-view",
                                NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcView;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "TC14 spawn dao view ok");
      DAO_CHECK((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData) &&
                    (NULL != strstr(stSpawn.stStdout.pcData, "preconditions:\n")) &&
                    (NULL != strstr(stSpawn.stStdout.pcData,
                                    "  1. \xe5\xb7\xb2\xe8\xaf\xbb\xe5\xae\x8c\xe6\x96\x87\xe6\xa1\xa3")),
                "TC14 CLI dao view brief shows numbered preconditions");
      dao_spawn_res_free(&stSpawn);
    }

    /* 3b. CLI dao help start-task 0 处「往上带」残留 */
    {
      const char *apcHelp[4] = {stBin.pcData, "help", "start-task", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcHelp;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "TC14 spawn help start-task ok");
      DAO_CHECK((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData) &&
                    (NULL == strstr(stSpawn.stStdout.pcData,
                                    "\xe5\xbe\x80\xe4\xb8\x8a\xe5\xb8\xa6")),
                "TC14 CLI help start-task has no 往上带");
      dao_spawn_res_free(&stSpawn);
    }

    /* 3c. CLI dao --flow empty-flow check 输出温和 [INFO] 提示且退出 0、errors=0 */
    {
      const char *apcChk[7] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "empty-flow",
                               "check",      NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcChk;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "TC14 spawn empty check ok");
      DAO_CHECK((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData) &&
                    (NULL != strstr(stSpawn.stStdout.pcData, "errors=0")) &&
                    (NULL != strstr(stSpawn.stStdout.pcData,
                                    "[INFO] flow 'empty-flow' has 0 cards under yong/empty-flow")),
                "TC14 CLI check on 0-card flow prints gentle INFO and exits 0");
      dao_spawn_res_free(&stSpawn);
    }

    /* 3d. 加入一张用层卡后再跑 dao check，[INFO] 提示不再出现 */
    {
      dao_sb_st stYongCard;
      const char *apcChk[7] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "empty-flow",
                               "check",      NULL};
      dao_sb_init(&stYongCard);
      dao__test_build_card_text(
          &stYongCard,
          "id: dao-empty-seed\nlayer: \xe9\x81\x93\ntitle: Seed\nparent: []\n"
          "use_when: seed\nnot_when: never\nproblem_types: [p1]\n"
          "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
          0u);
      dao__test_write_file(stRoot.pcData, "yong/empty-flow/dao/public/dao-empty-seed.md",
                           stYongCard.pcData);
      dao_sb_free(&stYongCard);

      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcChk;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "TC14 spawn non-empty check ok");
      DAO_CHECK((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData) &&
                    (NULL == strstr(stSpawn.stStdout.pcData, "[INFO] flow 'empty-flow' has 0 cards")),
                "TC14 CLI check hides empty-flow INFO once flow has cards");
      dao_spawn_res_free(&stSpawn);
    }

    (void)dm_fs_rm_rf(stRoot.pcData);
  }
  else
  {
    DAO_CHECK(DM_FALSE, "TC14 dao CLI binary not found for CLI tests");
  }

  dao_sb_free(&stBin);
  dao_sb_free(&stFmt);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-10: CJK bigram + TF-IDF + 动态 synonyms + favorites + mode 过滤
 * ========================================================================== */

static void dao__tc_10_search(void)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_search_filter_st stF;
  dao_search_result_st stRes;
  dao_error_st stErr;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  dao__test_make_tmp_dir("tc10", &stRoot);
  dao__test_write_file(
      stRoot.pcData, "yong/demo/config.toml",
      "synonyms = [[\"\xe6\xb8\xb2\xe6\x9f\x93\", \"\xe5\xaf\xbc\xe5\x87\xba\"]]\n\n"
      "[search]\n"
      "favorite_boost = 0.5\n\n"
      "[[search.favorites]]\n"
      "post = \"core\"\n"
      "subtask = \"*\"\n"
      "cards = [\"shu-fav-card\"]\n");

  dao__test_build_card_text(
      &stTxt,
      "id: shu-plain-card\nlayer: \xe6\x9c\xaf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: \xe8\xa7\x86\xe9\xa2\x91\xe5\xaf\xbc\xe5\x87\xba\xe6\xb5\x81\xe7\xa8\x8b\n"
      "parent: []\nuse_when: export video\nnot_when: none\nproblem_types: [p1]\n"
      "preconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shu/public/shu-plain-card.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shu-fav-card\nlayer: \xe6\x9c\xaf\nmode: \xe5\x88\x9b\xe6\x96\xb0\n"
      "title: \xe8\xa7\x86\xe9\xa2\x91\xe5\xaf\xbc\xe5\x87\xba\xe6\xb5\x81\xe7\xa8\x8b\n"
      "parent: []\nuse_when: export video\nnot_when: none\nproblem_types: [p1]\n"
      "preconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shu/public/shu-fav-card.md", stTxt.pcData);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr), "TC10 cfg");
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "TC10 lib");

  /* 用同义词 "渲染" 搜 "导出" + favorites 加权使 shu-fav-card 排第 1 */
  memset(&stF, 0, sizeof(stF));
  stF.eLayer = DAO_LAYER_NONE;
  stF.pcPost = "core";
  stF.pstCfg = &stCfg;
  DAO_CHECK(DAO_ERR_OK == dao_search_run(&stLib, "\xe6\xb8\xb2\xe6\x9f\x93", &stF, &stRes),
            "TC10 search ok");
  DAO_CHECK((2u == stRes.uLen) && (0 == strcmp(stRes.pstItems[0].pstCard->pcId, "shu-fav-card")),
            "TC10 dynamic synonym + favorites rank #1");
  dao_search_result_free(&stRes);

  /* 按 mode=创新 过滤 */
  stF.bFilterMode = DM_TRUE;
  stF.eMode = DAO_MODE_INNOVATIVE;
  DAO_CHECK(DAO_ERR_OK == dao_search_run(&stLib, "export", &stF, &stRes), "TC10 mode filter ok");
  DAO_CHECK((1u == stRes.uLen) && (0 == strcmp(stRes.pstItems[0].pstCard->pcId, "shu-fav-card")),
            "TC10 mode=创新 only returns innovative card");
  dao_search_result_free(&stRes);

  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-11: DM 平台同步子进程封装 + 编码规范/类型不变量
 * ========================================================================== */

static void dao__tc_11_plat_and_hygiene(dm_in const char *pcSelfBin)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  dao_sb_st stNorm;
  const char *apcOk[4] = {pcSelfBin, "--helper", "echo", NULL};
  const char *apcFail[4] = {pcSelfBin, "--helper", "exit7", NULL};
  const char *apcSleep[4] = {pcSelfBin, "--helper", "sleep", NULL};

  /* 1. 正常退出 + stdout 捕获（100% 跨平台，零 /bin/echo 依赖） */
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = pcSelfBin;
  stCfg.ppcArgv = apcOk;
  stCfg.u32TimeoutMs = 5000u;
  DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC11 spawn_sync ok");
  DAO_CHECK((0 == stRes.i64ExitCode) && (DM_FALSE == stRes.bTimedOut) &&
                (NULL != stRes.stStdout.pcData) &&
                (NULL != strstr(stRes.stStdout.pcData, "dao_dm_ok")),
            "TC11 spawn stdout captured");
  dao_spawn_res_free(&stRes);

  /* 2. 非零退出码 + stderr 捕获 */
  stCfg.ppcArgv = apcFail;
  DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC11 spawn nonzero ok");
  DAO_CHECK((7 == stRes.i64ExitCode) && (DM_FALSE == stRes.bTimedOut) &&
                (NULL != stRes.stStderr.pcData) &&
                (NULL != strstr(stRes.stStderr.pcData, "helper_err")),
            "TC11 spawn nonzero exit 7 + stderr");
  dao_spawn_res_free(&stRes);

  /* 3. 超时强杀不阻塞 */
  stCfg.ppcArgv = apcSleep;
  stCfg.u32TimeoutMs = 150u;
  DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC11 spawn timeout returns");
  DAO_CHECK(DM_TRUE == stRes.bTimedOut, "TC11 spawn marked timed out");
  dao_spawn_res_free(&stRes);

  /* 4. Windows 盘符根路径规范化保护 */
  {
    dao_sb_st stWinIn;
    dao_sb_init(&stWinIn);
    dao_sb_init(&stNorm);
    (void)dao_sb_append(&stWinIn, "C:");
    (void)dao_sb_append(&stWinIn, "/a/../..");
    DAO_CHECK(DAO_ERR_OK == dao_plat_path_realpath(stWinIn.pcData, &stNorm),
              "TC11 win drive normalize ok");
    DAO_CHECK((3u == stNorm.uLen) && ('C' == stNorm.pcData[0]) && (':' == stNorm.pcData[1]) &&
                  ('/' == stNorm.pcData[2]),
              "TC11 win drive root preserved");
    dao_sb_free(&stNorm);
    dao_sb_free(&stWinIn);
  }
  return;
}

/* ==========================================================================
 * TC-DAO-12: DM SLUB 全标签 0 泄漏 + 0 bad_free 核查
 * ========================================================================== */

static void dao__tc_12_slub_zero_leak(void)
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
  DAO_CHECK(0u == u64Leaks, "TC12 all DM SLUB tags live blocks==0 && live bytes==0");
  DAO_CHECK(0u == dm_mem_bad_free_count(), "TC12 dm_mem_bad_free_count()==0");
  return;
}

static void dao__tc_section_order_layers(void)
{
  dao_sb_st stRoot;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  size_t uIdx = 0u;
  bool_t bDaoOrderErr = DM_FALSE;
  bool_t bQiOrderErr = DM_FALSE;
  bool_t bShiOrderErr = DM_FALSE;
  bool_t bQiMissingErr = DM_FALSE;

  dao_sb_init(&stRoot);
  dao__test_make_tmp_dir("sec_layers", &stRoot);
  dao__test_write_file(stRoot.pcData, "ti/config.toml", "[cards]\ncascade_max_bytes = 32768\n");
  /* 道层节序颠倒仍报 ERROR */
  dao__test_write_file(
      stRoot.pcData, "yong/demo/dao/public/dao-ord-bad.md",
      "---\nid: dao-ord-bad\nlayer: \xe9\x81\x93\ntitle: t\nparent: []\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a,b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae"
      "\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nx\n");
  /* 器层执行清单前置（8 节齐全）允许 0 错 */
  dao__test_write_file(
      stRoot.pcData, "yong/demo/qi/public/qi-ord-ok.md",
      "---\nid: qi-ord-ok\nlayer: \xe5\x99\xa8\ntitle: t\nparent: [dao-ord-bad]\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a,b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nx\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae"
      "\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nx\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n");
  /* 势层执行清单前置（8 节齐全）允许 0 错 */
  dao__test_write_file(
      stRoot.pcData, "yong/demo/shi/public/shi-ord-ok.md",
      "---\nid: shi-ord-ok\nlayer: \xe5\x8a\xbf\ntitle: t\nparent: []\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a,b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nx\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae"
      "\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nx\n");
  /* 器层缺任一必选节仍报 ERROR */
  dao__test_write_file(
      stRoot.pcData, "yong/demo/qi/public/qi-missing.md",
      "---\nid: qi-missing\nlayer: \xe5\x99\xa8\ntitle: t\nparent: [dao-ord-bad]\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a,b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nx\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae"
      "\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n");

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr),
            "sec_layers lib load");
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "sec_layers check ok");
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    const dao_issue_st *pstIt = &stRep.pstItems[uIdx];
    if ((0 == strcmp(pstIt->pcCardId, "dao-ord-bad")) && (DAO_LVL_ERROR == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "out of order")))
    {
      bDaoOrderErr = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "qi-ord-ok")) && (DAO_LVL_ERROR == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "out of order")))
    {
      bQiOrderErr = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "shi-ord-ok")) && (DAO_LVL_ERROR == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "out of order")))
    {
      bShiOrderErr = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "qi-missing")) && (DAO_LVL_ERROR == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "missing required sections")))
    {
      bQiMissingErr = DM_TRUE;
    }
  }
  DAO_CHECK(DM_TRUE == bDaoOrderErr, "dao layer out-of-order still ERROR");
  DAO_CHECK(DM_FALSE == bQiOrderErr, "qi layer checklist-first 8-complete allowed");
  DAO_CHECK(DM_FALSE == bShiOrderErr, "shi layer checklist-first 8-complete allowed");
  DAO_CHECK(DM_TRUE == bQiMissingErr, "qi layer missing required section still ERROR");

  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-15: 业务流 shi/{public,private} 根目录散卡拦截与四子目录合法放行校验
 * ========================================================================== */

static void dao__tc_15_shi_public_subdir_check(void)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  size_t uIdx = 0u;
  bool_t bScatterErr = DM_FALSE;
  bool_t bBadSubErr = DM_FALSE;
  bool_t bPrivScatterErr = DM_FALSE;
  bool_t bPrivBadSubErr = DM_FALSE;
  bool_t bValidErr = DM_FALSE;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  dao__test_make_tmp_dir("tc15_shi", &stRoot);
  dao__test_write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");

  /* 体层 shi/public/agent/ 合法卡 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-ti-agent-main\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: ti agent\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "ti/shi/public/agent/shi-ti-agent-main.md", stTxt.pcData);

  /* 业务流 shi/public/{common,bot,agent,pack}/ 与 shi/private/{common,pack}/ 合法卡 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-workflow\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: demo workflow\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/public/common/shi-demo-workflow.md",
                       stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-team\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: demo team\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/public/bot/shi-demo-team.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-agent\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: demo agent\nparent: [shi-demo-workflow]\nuses: [shi-ti-agent-main]\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/public/agent/shi-demo-agent.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-pack-default\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: demo default pack\nparent: [shi-demo-workflow]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/public/pack/shi-demo-pack-default.md",
                       stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-facts\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: demo facts\nparent: [shi-demo-workflow]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/common/shi-demo-facts.md",
                       stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-proj\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: demo proj pack\nparent: [shi-demo-pack-default]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/pack/shi-demo-proj.md", stTxt.pcData);

  /* 非法 1：业务流 shi/public 根目录散卡 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-scatter\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: root scatter\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/public/shi-demo-scatter.md", stTxt.pcData);

  /* 非法 2：业务流 shi/public 非标准子目录 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-badsub\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: bad subdir\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/public/misc/shi-demo-badsub.md", stTxt.pcData);

  /* 非法 3：业务流 shi/private 根目录散卡 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-priv-scatter\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: priv root scatter\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/shi-demo-priv-scatter.md", stTxt.pcData);

  /* 非法 4：业务流 shi/private 非标准子目录 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-priv-badsub\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: priv bad subdir\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/misc/shi-demo-priv-badsub.md",
                       stTxt.pcData);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "TC15 lib load ok");
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "TC15 check runs ok");
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    const dao_issue_st *pstIt = &stRep.pstItems[uIdx];
    if ((DAO_LVL_ERROR == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "common/, bot/, agent/; not root")))
    {
      if (0 == strcmp(pstIt->pcCardId, "shi-demo-scatter"))
      {
        bScatterErr = DM_TRUE;
      }
      else if (0 == strcmp(pstIt->pcCardId, "shi-demo-badsub"))
      {
        bBadSubErr = DM_TRUE;
      }
      else if (0 == strcmp(pstIt->pcCardId, "shi-demo-priv-scatter"))
      {
        bPrivScatterErr = DM_TRUE;
      }
      else if (0 == strcmp(pstIt->pcCardId, "shi-demo-priv-badsub"))
      {
        bPrivBadSubErr = DM_TRUE;
      }
      else
      {
        bValidErr = DM_TRUE;
      }
    }
  }
  DAO_CHECK(DM_TRUE == bScatterErr, "TC15 root scatter in yong shi/public raises ERROR");
  DAO_CHECK(DM_TRUE == bBadSubErr, "TC15 unknown subdir in yong shi/public raises ERROR");
  DAO_CHECK(DM_TRUE == bPrivScatterErr, "TC15 root scatter in yong shi/private raises ERROR");
  DAO_CHECK(DM_TRUE == bPrivBadSubErr, "TC15 unknown subdir in yong shi/private raises ERROR");
  DAO_CHECK(DM_FALSE == bValidErr,
            "TC15 valid common/bot/agent/pack shi cards have 0 errors");
  DAO_CHECK(4u == stRep.uErrors, "TC15 total errors == 4 (only public/private scatter & badsub)");

  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-16: 偏好包继承深度硬门禁（L0 公共包 -> L1 -> L2 放行，L3 硬拦截，uses 不计深度）
 * ========================================================================== */

static void dao__tc_16_pack_depth_gate(void)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  size_t uIdx = 0u;
  bool_t bL3Err = DM_FALSE;
  bool_t bDirectL3Err = DM_FALSE;
  bool_t bMultiL3Err = DM_FALSE;
  bool_t bOtherPackErr = DM_FALSE;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  dao__test_make_tmp_dir("tc16_pack", &stRoot);
  dao__test_write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");

  /* 根流程势 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-workflow\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: demo workflow\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/public/common/shi-demo-workflow.md",
                       stTxt.pcData);

  /* L0 公共默认偏好包 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-pack-default\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: default pack\nparent: [shi-demo-workflow]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/public/pack/shi-demo-pack-default.md",
                       stTxt.pcData);

  /* L1 项目/频道包 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-proj\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: L1 proj pack\nparent: [shi-demo-pack-default]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/pack/shi-demo-proj.md", stTxt.pcData);

  /* L2 系列包 + 同层 uses 附属卡（L2 均必须放行） */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-series-extra\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: L2 sibling extra\nparent: [shi-demo-proj]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/pack/shi-demo-series-extra.md",
                       stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-series\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: L2 series pack\nparent: [shi-demo-proj]\nuses: [shi-demo-series-extra]\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/pack/shi-demo-series.md",
                       stTxt.pcData);

  /* 负例 1：标准链 L3 必须硬拦截 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-l3\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: L3 illegal pack\nparent: [shi-demo-series]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/pack/shi-demo-l3.md", stTxt.pcData);

  /* 跳过公共默认包直挂根流程势：纯跳数 L0->L1->L2 放行，L3 硬拦截 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-direct-l0\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: direct L0\nparent: [shi-demo-workflow]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/protected/pack/shi-demo-direct-l0.md",
                       stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-direct-l1\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: direct L1\nparent: [shi-demo-direct-l0]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/pack/shi-demo-direct-l1.md",
                       stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-direct-l2\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: direct L2\nparent: [shi-demo-direct-l1]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/pack/shi-demo-direct-l2.md",
                       stTxt.pcData);

  /* 负例 2：3 跳（L3）必须硬拦截 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-direct-l3\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: direct L3 illegal\nparent: [shi-demo-direct-l2]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/pack/shi-demo-direct-l3.md",
                       stTxt.pcData);

  /* 负例 3：多 parent 含 L2 父卡企图绕过，同样必须硬拦截 */
  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-multi-l3\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: multi-parent L3 illegal\nparent: [shi-demo-pack-default, shi-demo-series]\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/pack/shi-demo-multi-l3.md",
                       stTxt.pcData);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "TC16 lib load ok");
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "TC16 check runs ok");
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    const dao_issue_st *pstIt = &stRep.pstItems[uIdx];
    if ((DAO_LVL_ERROR == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "pack inheritance depth")))
    {
      if (0 == strcmp(pstIt->pcCardId, "shi-demo-l3"))
      {
        bL3Err = DM_TRUE;
      }
      else if (0 == strcmp(pstIt->pcCardId, "shi-demo-direct-l3"))
      {
        bDirectL3Err = DM_TRUE;
      }
      else if (0 == strcmp(pstIt->pcCardId, "shi-demo-multi-l3"))
      {
        bMultiL3Err = DM_TRUE;
      }
      else
      {
        bOtherPackErr = DM_TRUE;
      }
    }
  }
  DAO_CHECK(DM_TRUE == bL3Err, "TC16 standard L3 pack raises ERROR");
  DAO_CHECK(DM_TRUE == bDirectL3Err, "TC16 direct-from-workflow L3 pack raises ERROR");
  DAO_CHECK(DM_TRUE == bMultiL3Err, "TC16 multi-parent L3 pack raises ERROR");
  DAO_CHECK(DM_FALSE == bOtherPackErr, "TC16 L0/L1/L2 and uses-sibling packs pass with 0 errors");
  DAO_CHECK(3u == stRep.uErrors, "TC16 total errors == 3 (only the 3 L3 packs)");

  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-17 (0.2.1): DAO-019 根目录硬校验、Mermaid 防悬空、roles/pack/anchor、
 *                    doctor/oss 白名单、lock 加锁拦截、inject-agents 原子注入
 * ========================================================================== */

static void dao__tc_17_v021_core_features(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_sb_st stPath;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  dao_search_filter_st stSOpt;
  dao_search_result_st stSRes;
  dao_lock_info_st stLInfo;
  dao_inject_res_st stInjRes;
  dao_oss_report_st stOss;
  dao_sb_st stDocJson;
  bool_t bHealthy = DM_FALSE;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  size_t uIdx = 0u;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  dao_sb_init(&stPath);
  dao_sb_init(&stDocJson);
  dao__test_make_tmp_dir("tc17_v021", &stRoot);

  /* 1. DAO-019: 空目录无 --root 时 CLI 直接报 exit 1 且不创建 data/records */
  {
    dao_sb_st stBin;
    dao_sb_st stAbsBin;
    dao_sb_st stEmpty;
    const char *pcSlash = dao_path_last_sep(pcSelfBin);
    dao_sb_init(&stBin);
    dao_sb_init(&stAbsBin);
    dao_sb_init(&stEmpty);
    dao__test_make_tmp_dir("tc17_noroot", &stEmpty);
    if (NULL != pcSlash)
    {
      (void)dao_sb_append_n(&stBin, pcSelfBin, (size_t)(pcSlash - pcSelfBin));
      (void)dao_sb_append(&stBin, "/dao.exe");
      if (DM_FALSE == dao_plat_path_is_file(stBin.pcData))
      {
        dao_sb_clear(&stBin);
        (void)dao_sb_append_n(&stBin, pcSelfBin, (size_t)(pcSlash - pcSelfBin));
        (void)dao_sb_append(&stBin, "/dao");
      }
      if (DAO_ERR_OK != dao_plat_path_realpath(stBin.pcData, &stAbsBin))
      {
        (void)dao_sb_append(&stAbsBin, stBin.pcData);
      }
    }
    if ((stAbsBin.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stAbsBin.pcData)))
    {
      const char *apcCmd[] = {stAbsBin.pcData, "status", NULL};
      char acSavedRoot[1024];
      bool_t bHadRoot =
          (DM_OK == dao_plat_getenv("DAO_ROOT", acSavedRoot, sizeof(acSavedRoot))) ? DM_TRUE
                                                                                   : DM_FALSE;
      dao_spawn_cfg_st stCfg;
      dao_spawn_res_st stRes;
      dao_sb_st stRec;
      (void)dm_os_unsetenv("DAO_ROOT");
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stAbsBin.pcData;
      stCfg.ppcArgv = apcCmd;
      stCfg.pcCwd = stEmpty.pcData;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(0 == dao_plat_spawn_sync(&stCfg, &stRes), "TC17 spawn dao without root ok");
      if (DM_TRUE == bHadRoot)
      {
        (void)dm_os_setenv("DAO_ROOT", acSavedRoot);
      }
      DAO_CHECK(1 == stRes.i64ExitCode, "TC17 DAO-019 missing root exits 1");
      dao_sb_init(&stRec);
      (void)dao_plat_path_join(&stRec, stEmpty.pcData, "data/records");
      DAO_CHECK(DM_FALSE == dao_plat_path_exists(stRec.pcData),
                "TC17 DAO-019 missing root creates zero data/records");
      dao_sb_free(&stRec);
      dao_spawn_res_free(&stRes);
    }
    (void)dm_fs_rm_rf(stEmpty.pcData);
    dao_sb_free(&stEmpty);
    dao_sb_free(&stAbsBin);
    dao_sb_free(&stBin);
  }

  /* 2. 构造迷你 0.2.1 仓 */
  dao__test_write_file(stRoot.pcData, "ti/config.toml", "[guard]\nlocked = false\n");
  dao__test_write_file(stRoot.pcData, "yong/demo/config.toml", "[flow]\nname = \"demo\"\n");
  dao__test_write_file(stRoot.pcData, "README.md", "# demo\n");
  dao__test_write_file(stRoot.pcData, "README.en.md", "# demo en\n");
  dao__test_write_file(stRoot.pcData, "scripts/install.sh", "#!/bin/sh\necho ok\n");
  dao__test_write_file(stRoot.pcData, ".githooks/setup_hooks.sh", "#!/bin/sh\n");
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/private/tmp/scratch.md", "not a card\n");

  dao__test_build_card_text(
      &stTxt,
      "id: dao-demo-a\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: Anchor A\nparent: []\nuse_when: alpha build\nnot_when: beta\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/dao/public/dao-demo-a.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: fa-demo-core\nlayer: \xe6\xb3\x95\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: Core Only\nparent: [dao-demo-a]\nroles: [\xe6\xa0\xb8\xe5\xbf\x83]\n"
      "must_read: [dao-demo-a]\nuse_when: alpha build\nnot_when: beta\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/fa/public/fa-demo-core.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: fa-demo-ui\nlayer: \xe6\xb3\x95\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: UI Only\nparent: [dao-demo-a]\nroles: [\xe5\x89\x8d\xe7\xab\xaf]\n"
      "use_when: alpha build\nnot_when: beta\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/fa/public/fa-demo-ui.md", stTxt.pcData);

  dao__test_write_file(
      stRoot.pcData, "yong/demo/shi/public/workflow/shi-demo-flow.md",
      "---\nid: shi-demo-flow\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: Flow\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "# Flow\n\n```mermaid\nflowchart LR\n  A[dao-demo-a] --> B[fa-ghost-missing]\n```\n\n"
      "## \xe4\xbd\x9c\xe7\x94\xa8\nx\n\n## \xe5\x81\x9a\xe6\xb3\x95\n1. a\n\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n- [ ] x\n");

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-pack-p1\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: Pack P1\nparent: [shi-demo-flow]\npin_cards: [fa-demo-ui]\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/protected/pack/shi-demo-pack-p1.md",
                       stTxt.pcData);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "TC17 lib load ok");
  DAO_CHECK(NULL == dao_lib_get(&stLib, "scratch"), "TC17 tmp/ directory skipped by lib load");

  /* 3. Mermaid 防悬空校验报 ERROR */
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "TC17 check_library runs");
  {
    bool_t bFoundMermaidErr = DM_FALSE;
    for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
    {
      if ((DAO_LVL_ERROR == stRep.pstItems[uIdx].eLevel) &&
          (NULL != strstr(stRep.pstItems[uIdx].pcMessage, "fa-ghost-missing")))
      {
        bFoundMermaidErr = DM_TRUE;
      }
    }
    DAO_CHECK(DM_TRUE == bFoundMermaidErr, "TC17 Mermaid dangling card id raises ERROR");
  }
  dao_check_report_free(&stRep);

  /* 4. roles 过滤 + all_roles + pack pin_cards 置顶 + anchor 限定 */
  memset(&stSOpt, 0, sizeof(stSOpt));
  stSOpt.eLayer = DAO_LAYER_FA;
  stSOpt.pcPost = "\xe6\xa0\xb8\xe5\xbf\x83";
  stSOpt.bAllRoles = DM_FALSE;
  stSOpt.pcAnchorDao = "dao-demo-a";
  stSOpt.uLimit = 10u;
  DAO_CHECK(DAO_ERR_OK == dao_search_run(&stLib, "alpha build", &stSOpt, &stSRes),
            "TC17 roles search ok");
  DAO_CHECK((1u == stSRes.uLen) && (0 == strcmp(stSRes.pstItems[0].pstCard->pcId, "fa-demo-core")),
            "TC17 roles filter keeps only matching role card");
  dao_search_result_free(&stSRes);

  stSOpt.bAllRoles = DM_TRUE;
  stSOpt.pcPackId = "shi-demo-pack-p1";
  DAO_CHECK(DAO_ERR_OK == dao_search_run(&stLib, "alpha build", &stSOpt, &stSRes),
            "TC17 all_roles + pack boost search ok");
  DAO_CHECK((2u == stSRes.uLen) && (0 == strcmp(stSRes.pstItems[0].pstCard->pcId, "fa-demo-ui")) &&
                (NULL != stSRes.pstItems[0].pcPinnedBy),
            "TC17 all_roles bypasses filter and pack pin_cards boosts fa-demo-ui to top");
  dao_search_result_free(&stSRes);
  dao_lib_free(&stLib);

  /* 4b. Bug #2 回归：CLI 快捷 dao --name "核心·alpha" search 触发 roles 过滤 + --all-roles 逃生 + 总监不误滤 */
  {
    dao_sb_st stBin;
    const char *pcSlash = dao_path_last_sep(pcSelfBin);
    dao_sb_init(&stBin);
    if (NULL != pcSlash)
    {
      (void)dao_sb_append_n(&stBin, pcSelfBin, (size_t)(pcSlash - pcSelfBin));
      (void)dao_sb_append(&stBin, "/dao.exe");
      if (DM_FALSE == dao_plat_path_is_file(stBin.pcData))
      {
        dao_sb_clear(&stBin);
        (void)dao_sb_append_n(&stBin, pcSelfBin, (size_t)(pcSlash - pcSelfBin));
        (void)dao_sb_append(&stBin, "/dao");
      }
    }
    if ((stBin.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stBin.pcData)))
    {
      const char *apcCore[] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "demo",
                               "--name", "\xe6\xa0\xb8\xe5\xbf\x83\xc2\xb7" "alpha", "search",
                               "alpha build", "--layer", "\xe6\xb3\x95", "--json", NULL};
      const char *apcAll[] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "demo",
                              "--name", "\xe6\xa0\xb8\xe5\xbf\x83\xc2\xb7" "alpha", "search",
                              "alpha build", "--layer", "\xe6\xb3\x95", "--all-roles", "--json",
                              NULL};
      const char *apcDir[] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "demo",
                              "--role", "\xe6\x80\xbb\xe7\x9b\x91", "--name",
                              "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7" "alpha", "search", "alpha build",
                              "--layer", "\xe6\xb3\x95", "--json", NULL};
      dao_spawn_cfg_st stCfg;
      dao_spawn_res_st stRes;

      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcCore;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK((0 == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode) &&
                    (NULL != stRes.stStdout.pcData) &&
                    (NULL != strstr(stRes.stStdout.pcData, "fa-demo-core")) &&
                    (NULL == strstr(stRes.stStdout.pcData, "fa-demo-ui")),
                "Bug#2 CLI --name 核心·alpha search filters roles: keeping fa-demo-core only");
      dao_spawn_res_free(&stRes);

      stCfg.ppcArgv = apcAll;
      DAO_CHECK((0 == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode) &&
                    (NULL != stRes.stStdout.pcData) &&
                    (NULL != strstr(stRes.stStdout.pcData, "fa-demo-core")) &&
                    (NULL != strstr(stRes.stStdout.pcData, "fa-demo-ui")),
                "Bug#2 CLI --name 核心·alpha search --all-roles returns both cards");
      dao_spawn_res_free(&stRes);

      stCfg.ppcArgv = apcDir;
      DAO_CHECK((0 == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode) &&
                    (NULL != stRes.stStdout.pcData) &&
                    (NULL != strstr(stRes.stStdout.pcData, "fa-demo-core")) &&
                    (NULL != strstr(stRes.stStdout.pcData, "fa-demo-ui")),
                "Bug#2 CLI --role 总监 --name 总监·alpha search does not mis-filter director");
      dao_spawn_res_free(&stRes);
    }
    dao_sb_free(&stBin);
  }

  /* 5. DAO-034: doctor 与 oss 白名单补齐（通过 oss_export 验证导出树含关键文件、排除 tmp/private/protected） */
  {
    dao_sb_st stOssDest;
    dao_sb_st stChkFile;
    dao_sb_init(&stOssDest);
    dao_sb_init(&stChkFile);
    dao__test_make_tmp_dir("tc17_oss_out", &stOssDest);
    DAO_CHECK(DAO_ERR_OK == dao_oss_check(stRoot.pcData, DM_TRUE, &stOss, &stErr),
              "TC17 oss_check ok");
    DAO_CHECK(0u == stOss.uFindingsLen, "TC17 oss_check 0 findings");
    dao_oss_report_free(&stOss);

    DAO_CHECK(DAO_ERR_OK == dao_oss_export(stRoot.pcData, stOssDest.pcData, DM_TRUE, &stOss, &stErr),
              "TC17 oss_export ok");
    (void)dao_plat_path_join(&stChkFile, stOssDest.pcData, "ti/config.toml");
    DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChkFile.pcData),
              "TC17 oss_export includes ti/config.toml");
    (void)dao_plat_path_join(&stChkFile, stOssDest.pcData, "yong/demo/config.toml");
    DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChkFile.pcData),
              "TC17 oss_export includes yong/demo/config.toml");
    (void)dao_plat_path_join(&stChkFile, stOssDest.pcData, "README.en.md");
    DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChkFile.pcData),
              "TC17 oss_export includes README.en.md");
    (void)dao_plat_path_join(&stChkFile, stOssDest.pcData, "scripts/install.sh");
    DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChkFile.pcData),
              "TC17 oss_export includes scripts/install.sh");
    (void)dao_plat_path_join(&stChkFile, stOssDest.pcData, ".githooks/setup_hooks.sh");
    DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChkFile.pcData),
              "TC17 oss_export includes .githooks/setup_hooks.sh");
    (void)dao_plat_path_join(&stChkFile, stOssDest.pcData, "yong/demo/shi/private/tmp/scratch.md");
    DAO_CHECK(DM_FALSE == dao_plat_path_exists(stChkFile.pcData),
              "TC17 oss_export excludes private/tmp");
    dao_oss_report_free(&stOss);
    (void)dm_fs_rm_rf(stOssDest.pcData);
    dao_sb_free(&stChkFile);
    dao_sb_free(&stOssDest);
  }

  DAO_CHECK(DAO_ERR_OK == dao_doctor_run(stRoot.pcData, "demo", pcSelfBin, &stDocJson, &bHealthy),
            "TC17 dao_doctor_run executes");
  DAO_CHECK((NULL != stDocJson.pcData) && (NULL != strstr(stDocJson.pcData, "\"checks\"")) &&
                (NULL != strstr(stDocJson.pcData, "0.2.1")),
            "TC17 dao_doctor returns valid JSON with checks and version 0.2.1");

  /* 6. 共识 #19: dao_lock 拦截 init-flow，unlock 恢复 */
  DAO_CHECK(DAO_ERR_OK == dao_lock_check(stRoot.pcData, NULL, &stLInfo),
            "TC17 initial lock status read ok");
  DAO_CHECK(DM_FALSE == stLInfo.bLocked, "TC17 initially unlocked");
  dao_lock_info_free(&stLInfo);
  DAO_CHECK(DAO_ERR_OK == dao_lock_set(stRoot.pcData, "tester", "release freeze", &stErr),
            "TC17 dao_lock_set ok");
  DAO_CHECK(DAO_ERR_OK == dao_lock_check(stRoot.pcData, NULL, &stLInfo),
            "TC17 locked status read ok");
  DAO_CHECK((DM_TRUE == stLInfo.bLocked) && (DM_TRUE == stLInfo.bLocalFileLock),
            "TC17 lock file activates dual-layer OR lock");
  dao_lock_info_free(&stLInfo);
  {
    dao_init_flow_opt_st stIOpt;
    dao_init_flow_res_st stIRes;
    memset(&stIOpt, 0, sizeof(stIOpt));
    stIOpt.pcRoot = stRoot.pcData;
    stIOpt.pcFlow = "blocked-flow";
    DAO_CHECK(DAO_ERR_GATE == dao_init_flow(&stIOpt, &stIRes, &stErr),
              "TC17 lock hard-blocks dao_init_flow");
    DAO_CHECK(NULL != strstr(stErr.acMessage, "FRAMEWORK_LOCKED"),
              "TC17 init_flow error reports FRAMEWORK_LOCKED");
  }
  DAO_CHECK(DAO_ERR_OK == dao_lock_unlock(stRoot.pcData, "tester", "done", &stErr),
            "TC17 dao_lock_unlock ok");
  DAO_CHECK(DAO_ERR_OK == dao_lock_check(stRoot.pcData, NULL, &stLInfo),
            "TC17 unlocked status read ok");
  DAO_CHECK(DM_FALSE == stLInfo.bLocked, "TC17 unlocked after dao_lock_unlock");
  dao_lock_info_free(&stLInfo);

  /* 7. 共识 #19: dao_inject_agents 新建/追加/幂等替换且保留用户原规则，畸形标记拒写 */
  (void)dao_plat_path_join(&stPath, stRoot.pcData, "AGENTS.md");
  DAO_CHECK(DAO_ERR_OK == dao_inject_agents(stPath.pcData, DM_FALSE, &stInjRes, &stErr),
            "TC17 inject-agents create ok");
  DAO_CHECK(0 == strcmp(stInjRes.acAction, "created"), "TC17 inject-agents action == created");
  DAO_CHECK(DAO_ERR_OK == dao_inject_agents(stPath.pcData, DM_TRUE, &stInjRes, &stErr),
            "TC17 inject-agents --check matches latest version");
  DAO_CHECK(DM_TRUE == stInjRes.bUpToDate, "TC17 inject-agents --check reports bUpToDate=true");

  dao__test_write_file(stRoot.pcData, "AGENTS.md",
                       "# My Personal Rules\nKeep my rule 1.\n\n"
                       "<!-- dao:begin version=\"0.2.0\" -->\nold block\n<!-- dao:end -->\n\n"
                       "Keep my footer rule.\n");
  DAO_CHECK(DAO_ERR_OK == dao_inject_agents(stPath.pcData, DM_FALSE, &stInjRes, &stErr),
            "TC17 inject-agents upgrade existing block ok");
  DAO_CHECK(DM_OK == dm_fs_read_file(stPath.pcData, 0u, &pcRaw, &uRawLen), "TC17 read AGENTS.md");
  DAO_CHECK((NULL != pcRaw) && (NULL != strstr(pcRaw, "Keep my rule 1.")) &&
                (NULL != strstr(pcRaw, "Keep my footer rule.")) &&
                (NULL != strstr(pcRaw, "version=\"0.2.1\"")) &&
                (NULL == strstr(pcRaw, "old block")),
            "TC17 inject-agents replaces only marker block and preserves user rules verbatim");
  dm_free(pcRaw);
  pcRaw = NULL;

  dao__test_write_file(stRoot.pcData, "AGENTS.md",
                       "<!-- dao:begin version=\"0.2.0\" -->\nunterminated\n");
  DAO_CHECK(DAO_ERR_ARGS == dao_inject_agents(stPath.pcData, DM_FALSE, &stInjRes, &stErr),
            "TC17 inject-agents rejects unmatched begin/end markers");

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stDocJson);
  dao_sb_free(&stPath);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

static bool_t dao__tc18_resolve_cli_bin(dm_in const char *pcSelfBin, dm_out dao_sb_st *pstOut)
{
  char acEnv[1024];
  const char *pcSlash = NULL;
  dao_sb_st stCand;

  dao_sb_clear(pstOut);
  if ((DM_OK == dao_plat_getenv("DAO_TEST_BIN_PATH", acEnv, sizeof(acEnv))) &&
      (DM_TRUE == dao_plat_path_is_file(acEnv)))
  {
    if (DAO_ERR_OK == dao_plat_path_realpath(acEnv, pstOut))
    {
      return DM_TRUE;
    }
    (void)dao_sb_append(pstOut, acEnv);
    return DM_TRUE;
  }
  dao_sb_init(&stCand);
  pcSlash = dao_path_last_sep(pcSelfBin);
  if ((NULL != pcSlash) && (pcSlash > pcSelfBin))
  {
    (void)dao_sb_append_n(&stCand, pcSelfBin, (size_t)(pcSlash - pcSelfBin));
    (void)dao_sb_append(&stCand, "/dao.exe");
    if (DM_FALSE == dao_plat_path_is_file(stCand.pcData))
    {
      dao_sb_clear(&stCand);
      (void)dao_sb_append_n(&stCand, pcSelfBin, (size_t)(pcSlash - pcSelfBin));
      (void)dao_sb_append(&stCand, "/dao");
    }
    if (DM_TRUE == dao_plat_path_is_file(stCand.pcData))
    {
      if (DAO_ERR_OK != dao_plat_path_realpath(stCand.pcData, pstOut))
      {
        (void)dao_sb_append(pstOut, stCand.pcData);
      }
      dao_sb_free(&stCand);
      return DM_TRUE;
    }
  }
  dao_sb_free(&stCand);
  return DM_FALSE;
}

/* TC18: DAO-036 改盘命令严拒陌生参数 + dao_plat_self_exe_path / dao doctor 真实可执行路径 */
static void dao__tc_18_audit_fixes(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stBin;
  dao_sb_st stSelfExe;
  dao_sb_st stLockFile;
  dao_sb_st stAgents;
  dao_sb_st stDocJson;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bHealthy = DM_FALSE;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;

  dao_sb_init(&stRoot);
  dao_sb_init(&stBin);
  dao_sb_init(&stSelfExe);
  dao_sb_init(&stLockFile);
  dao_sb_init(&stAgents);
  dao_sb_init(&stDocJson);
  dao__test_make_tmp_dir("tc18_audit", &stRoot);
  dao__test_write_file(stRoot.pcData, "ti/config.toml", "[guard]\nlocked = false\n");
  dao__test_write_file(stRoot.pcData, "yong/demo/config.toml", "[gate]\nstrict_no_waive = []\n");
  (void)dao_plat_path_join(&stLockFile, stRoot.pcData, "ti/data/dao.lock");
  (void)dao_plat_path_join(&stAgents, stRoot.pcData, "custom_agents.md");
  dao__test_write_file(stRoot.pcData, "custom_agents.md", "# SENTINEL_AGENTS_UNTOUCHED\n");

  /* 1. dao_plat_self_exe_path 返回真实可执行绝对路径，且 dao_doctor_run 传 "dao" 不误拼 cwd/dao */
  DAO_CHECK(DM_TRUE == dao_plat_self_exe_path(&stSelfExe),
            "TC18 dao_plat_self_exe_path succeeds");
  DAO_CHECK((stSelfExe.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stSelfExe.pcData)),
            "TC18 self_exe_path points to real executable file");
  DAO_CHECK(DAO_ERR_OK == dao_doctor_run(stRoot.pcData, "demo", "dao", &stDocJson, &bHealthy),
            "TC18 dao_doctor_run with bare 'dao' succeeds");
  DAO_CHECK((NULL != stDocJson.pcData) && (NULL != strstr(stDocJson.pcData, stSelfExe.pcData)),
            "TC18 dao_doctor_run resolves OS real exe path instead of cwd/dao");

  DAO_CHECK(DM_TRUE == dao__tc18_resolve_cli_bin(pcSelfBin, &stBin),
            "TC18 resolve dao CLI binary ok");
  if (stBin.uLen > 0u)
  {
    /* 2. dao lock status / --reason 缺值 必须退出 1 且绝不创建 dao.lock */
    {
      const char *apcCmd[] = {stBin.pcData, "--root", stRoot.pcData, "lock", "status", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC18 spawn dao lock status");
      DAO_CHECK(1 == stRes.i64ExitCode, "TC18 dao lock status exits 1");
      DAO_CHECK((NULL != stRes.stStderr.pcData) && (stRes.stStderr.uLen > 0u) &&
                    (NULL != strstr(stRes.stStderr.pcData, "lock-status")),
                "TC18 dao lock status prints clear hint to stderr");
      DAO_CHECK(DM_FALSE == dao_plat_path_exists(stLockFile.pcData),
                "TC18 dao lock status does NOT create ti/data/dao.lock");
      dao_spawn_res_free(&stRes);
    }
    {
      const char *apcCmd[] = {stBin.pcData, "--root", stRoot.pcData, "lock", "--reason", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC18 spawn dao lock --reason");
      DAO_CHECK(1 == stRes.i64ExitCode, "TC18 dao lock --reason missing value exits 1");
      DAO_CHECK(DM_FALSE == dao_plat_path_exists(stLockFile.pcData),
                "TC18 dao lock --reason missing value does NOT lock");
      dao_spawn_res_free(&stRes);
    }

    /* 3. 先合法加锁，再跑 dao unlock bogus / --reason 缺值 -> 必须退出 1 且原锁未被解开 */
    {
      const char *apcLock[] = {stBin.pcData, "--root", stRoot.pcData, "lock", "--reason",
                               "keep-lock", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcLock;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC18 spawn valid dao lock");
      DAO_CHECK(0 == stRes.i64ExitCode, "TC18 valid dao lock exits 0");
      DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stLockFile.pcData), "TC18 dao.lock created");
      dao_spawn_res_free(&stRes);
    }
    {
      const char *apcCmd[] = {stBin.pcData, "--root", stRoot.pcData, "unlock", "bogus", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC18 spawn dao unlock bogus");
      DAO_CHECK(1 == stRes.i64ExitCode, "TC18 dao unlock bogus exits 1");
      DAO_CHECK((NULL != stRes.stStderr.pcData) && (stRes.stStderr.uLen > 0u),
                "TC18 dao unlock bogus prints error to stderr");
      DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stLockFile.pcData),
                "TC18 dao unlock bogus preserves existing dao.lock");
      dao_spawn_res_free(&stRes);
    }
    {
      const char *apcCmd[] = {stBin.pcData, "--root", stRoot.pcData, "unlock", "--reason", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC18 spawn dao unlock --reason");
      DAO_CHECK(1 == stRes.i64ExitCode, "TC18 dao unlock --reason missing value exits 1");
      DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stLockFile.pcData),
                "TC18 dao unlock --reason preserves existing dao.lock");
      dao_spawn_res_free(&stRes);
    }

    /* 4. dao inject-agents --bogus / --target 缺值 -> 退出 1 且目标文件分毫未改 */
    {
      const char *apcCmd[] = {stBin.pcData, "inject-agents", "--target", stAgents.pcData,
                              "--bogus",    NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes),
                "TC18 spawn dao inject-agents --bogus");
      DAO_CHECK(1 == stRes.i64ExitCode, "TC18 dao inject-agents --bogus exits 1");
      DAO_CHECK((NULL != stRes.stStderr.pcData) && (stRes.stStderr.uLen > 0u),
                "TC18 dao inject-agents --bogus prints error to stderr");
      dao_spawn_res_free(&stRes);
      DAO_CHECK(DM_OK == dm_fs_read_file(stAgents.pcData, 0u, &pcRaw, &uRawLen),
                "TC18 read custom_agents.md after rejected inject");
      DAO_CHECK((NULL != pcRaw) && (0 == strcmp(pcRaw, "# SENTINEL_AGENTS_UNTOUCHED\n")),
                "TC18 rejected inject-agents did NOT modify target file");
      dm_free(pcRaw);
      pcRaw = NULL;
    }
    {
      const char *apcCmd[] = {stBin.pcData, "inject-agents", "--target", NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes),
                "TC18 spawn dao inject-agents --target missing value");
      DAO_CHECK(1 == stRes.i64ExitCode, "TC18 dao inject-agents --target missing value exits 1");
      DAO_CHECK((NULL != stRes.stStderr.pcData) && (stRes.stStderr.uLen > 0u),
                "TC18 dao inject-agents --target missing value prints error to stderr");
      dao_spawn_res_free(&stRes);
    }

#ifndef _WIN32
    /* 5. CLI 端到端: 复制 dao 到系统盘 /tmp 目录，从外置盘 cwd 通过 PATH 敲裸命令 'dao doctor --json' */
    {
      dao_sb_st stSysDir;
      dao_sb_st stSysBin;
      dao_sb_st stShellCmd;
      dao_sb_st stCwd;
      dao_sb_init(&stSysDir);
      dao_sb_init(&stSysBin);
      dao_sb_init(&stShellCmd);
      dao_sb_init(&stCwd);
      dao__test_make_tmp_dir("tc18_sysbin", &stSysDir);
      (void)dao_plat_path_join(&stSysBin, stSysDir.pcData, "dao");
      {
        const char *apcCp[] = {"cp", "-p", stBin.pcData, stSysBin.pcData, NULL};
        memset(&stCfg, 0, sizeof(stCfg));
        stCfg.pcFile = "cp";
        stCfg.ppcArgv = apcCp;
        stCfg.u32TimeoutMs = 5000u;
        DAO_CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
                  "TC18 copy dao to system temp dir");
        dao_spawn_res_free(&stRes);
      }
      (void)dao_plat_path_getcwd(&stCwd);
      (void)dao_sb_appendf(&stShellCmd, "PATH=\"%s:$PATH\" exec dao --root \"%s\" doctor --json",
                           stSysDir.pcData, stRoot.pcData);
      {
        const char *apcSh[] = {"/bin/sh", "-c", stShellCmd.pcData, NULL};
        memset(&stCfg, 0, sizeof(stCfg));
        stCfg.pcFile = "/bin/sh";
        stCfg.ppcArgv = apcSh;
        stCfg.pcCwd = (stCwd.uLen > 0u) ? stCwd.pcData : stRoot.pcData;
        stCfg.u32TimeoutMs = 5000u;
        DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes),
                  "TC18 spawn bare 'dao doctor --json' via PATH");
        DAO_CHECK((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData),
                  "TC18 bare 'dao doctor --json' exits 0");
        if (NULL != stRes.stStdout.pcData)
        {
          DAO_CHECK(NULL == strstr(stRes.stStdout.pcData, "binary on external disk"),
                    "TC18 bare 'dao doctor' from external disk cwd does NOT misreport external disk");
          DAO_CHECK(NULL != strstr(stRes.stStdout.pcData, stSysDir.pcData),
                    "TC18 bare 'dao doctor' reports real system-disk executable path");
        }
        dao_spawn_res_free(&stRes);
      }
      (void)dm_fs_rm_rf(stSysDir.pcData);
      dao_sb_free(&stCwd);
      dao_sb_free(&stShellCmd);
      dao_sb_free(&stSysBin);
      dao_sb_free(&stSysDir);
    }
#endif
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stDocJson);
  dao_sb_free(&stAgents);
  dao_sb_free(&stLockFile);
  dao_sb_free(&stSelfExe);
  dao_sb_free(&stBin);
  dao_sb_free(&stRoot);
  return;
}

static void dao__tc_19_dao047_doctor_and_config(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stFakeHome;
  dao_sb_st stDir;
  dao_sb_st stDocJson;
  dao_config_st stCfg;
  dao_error_st stErr;
  bool_t bHealthy = DM_FALSE;
  char acOrigHome[512];
  char acOrigUserProfile[512];
  bool_t bHadHome =
      (DM_OK == dao_plat_getenv("HOME", acOrigHome, sizeof(acOrigHome))) ? DM_TRUE : DM_FALSE;
  bool_t bHadUserProfile =
      (DM_OK == dao_plat_getenv("USERPROFILE", acOrigUserProfile, sizeof(acOrigUserProfile)))
          ? DM_TRUE
          : DM_FALSE;

  dao_sb_init(&stRoot);
  dao_sb_init(&stFakeHome);
  dao_sb_init(&stDir);
  dao_sb_init(&stDocJson);
  dao__test_make_tmp_dir("tc19_dao047", &stRoot);
  dao__test_make_tmp_dir("tc19_home", &stFakeHome);

  /* 1. [context_health] pre_compact_warn_ratio + model_windows 合并解析与零泄漏 */
  dao__test_write_file(stRoot.pcData, "ti/config.toml",
                       "[context_health]\n"
                       "pre_compact_warn_tokens = 400000\n"
                       "pre_compact_warn_ratio = 0.70\n"
                       "[context_health.model_windows]\n"
                       "\"deepseek\" = 128000\n"
                       "\"custom-a\" = 64000\n");
  dao__test_write_file(stRoot.pcData, "yong/demo/config.toml",
                       "[context_health]\n"
                       "pre_compact_warn_ratio = 0.75\n"
                       "[context_health.model_windows]\n"
                       "\"custom-a\" = 96000\n"
                       "\"custom-b\" = 256000\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr),
            "TC19 dao_config_load with context_health.model_windows succeeds");
  DAO_CHECK((stCfg.stCtxHealth.dPreCompactWarnRatio > 0.74) &&
                (stCfg.stCtxHealth.dPreCompactWarnRatio < 0.76),
            "TC19 flow pre_compact_warn_ratio overrides ti default to 0.75");
  DAO_CHECK((NULL != dao_kv_get(&stCfg.stCtxHealth.stModelWindows, "deepseek")) &&
                (0 == strcmp(dao_kv_get(&stCfg.stCtxHealth.stModelWindows, "deepseek"), "128000")),
            "TC19 ti model_windows deepseek preserved");
  DAO_CHECK((NULL != dao_kv_get(&stCfg.stCtxHealth.stModelWindows, "custom-a")) &&
                (0 == strcmp(dao_kv_get(&stCfg.stCtxHealth.stModelWindows, "custom-a"), "96000")),
            "TC19 flow model_windows custom-a overrides ti");
  DAO_CHECK((NULL != dao_kv_get(&stCfg.stCtxHealth.stModelWindows, "custom-b")) &&
                (0 == strcmp(dao_kv_get(&stCfg.stCtxHealth.stModelWindows, "custom-b"), "256000")),
            "TC19 flow model_windows custom-b merged");
  dao_config_free(&stCfg);

  /* 2. dao_doctor_run 多宿主技能目录探测（Codex / OpenCode / .agents / USERPROFILE 回退） */
  (void)dm_os_setenv("HOME", stFakeHome.pcData);
  (void)dm_os_unsetenv("USERPROFILE");
  DAO_CHECK(DAO_ERR_OK == dao_doctor_run(stRoot.pcData, "demo", pcSelfBin, &stDocJson, &bHealthy),
            "TC19 dao_doctor_run with empty fake HOME succeeds");
  DAO_CHECK((NULL != stDocJson.pcData) && (NULL != strstr(stDocJson.pcData, "plugin_dir=no")),
            "TC19 doctor reports plugin_dir=no when no host skill dir exists");

  (void)dao_plat_path_join(&stDir, stFakeHome.pcData, ".codex/skills/dao");
  (void)dm_fs_mkdir_p(stDir.pcData, 0755);
  (void)dao_plat_path_join(&stDir, stFakeHome.pcData, ".config/opencode/skills/dao");
  (void)dm_fs_mkdir_p(stDir.pcData, 0755);
  dao_sb_clear(&stDocJson);
  DAO_CHECK(DAO_ERR_OK == dao_doctor_run(stRoot.pcData, "demo", pcSelfBin, &stDocJson, &bHealthy),
            "TC19 dao_doctor_run with Codex+OpenCode skills succeeds");
  DAO_CHECK((NULL != stDocJson.pcData) &&
                (NULL != strstr(stDocJson.pcData, "plugin_dir=yes")) &&
                (NULL != strstr(stDocJson.pcData, "hosts=")) &&
                (NULL != strstr(stDocJson.pcData, "codex")) &&
                (NULL != strstr(stDocJson.pcData, "opencode")),
            "TC19 doctor detects Codex & OpenCode skills with hosts= listing");

  /* USERPROFILE 回退 + 项目级 .agents/skills/dao */
  (void)dm_os_unsetenv("HOME");
  (void)dm_os_setenv("USERPROFILE", stFakeHome.pcData);
  (void)dao_plat_path_join(&stDir, stFakeHome.pcData, ".agents/skills/dao");
  (void)dm_fs_mkdir_p(stDir.pcData, 0755);
  (void)dao_plat_path_join(&stDir, stRoot.pcData, ".agents/skills/dao");
  (void)dm_fs_mkdir_p(stDir.pcData, 0755);
  dao_sb_clear(&stDocJson);
  DAO_CHECK(DAO_ERR_OK == dao_doctor_run(stRoot.pcData, "demo", pcSelfBin, &stDocJson, &bHealthy),
            "TC19 dao_doctor_run with USERPROFILE fallback succeeds");
  DAO_CHECK((NULL != stDocJson.pcData) &&
                (NULL != strstr(stDocJson.pcData, "plugin_dir=yes")) &&
                (NULL != strstr(stDocJson.pcData, "agents")) &&
                (NULL != strstr(stDocJson.pcData, "project-agents")),
            "TC19 doctor falls back to USERPROFILE and detects ~/.agents & <root>/.agents");

  if (DM_TRUE == bHadHome)
  {
    (void)dm_os_setenv("HOME", acOrigHome);
  }
  else
  {
    (void)dm_os_unsetenv("HOME");
  }
  if (DM_TRUE == bHadUserProfile)
  {
    (void)dm_os_setenv("USERPROFILE", acOrigUserProfile);
  }
  else
  {
    (void)dm_os_unsetenv("USERPROFILE");
  }

  (void)dm_fs_rm_rf(stFakeHome.pcData);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stDocJson);
  dao_sb_free(&stDir);
  dao_sb_free(&stFakeHome);
  dao_sb_free(&stRoot);
  return;
}

static void dao__tc20_git(dm_in const char *pcRepo, dm_in const char *const *ppcArgs)
{
  const char *apcCmd[12];
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  size_t uN = 0u;
  size_t uI = 0u;

  apcCmd[uN++] = "git";
  apcCmd[uN++] = "-C";
  apcCmd[uN++] = pcRepo;
  for (uI = 0u; (NULL != ppcArgs[uI]) && (uN + 1u < 12u); uI++)
  {
    apcCmd[uN++] = ppcArgs[uI];
  }
  apcCmd[uN] = NULL;
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcCmd;
  stCfg.u32TimeoutMs = 10000u;
  (void)dao_plat_spawn_sync(&stCfg, &stRes);
  dao_spawn_res_free(&stRes);
  return;
}

static void dao__tc_20_dao049_couple_and_doctor(dm_in const char *pcSelfBin)
{
  dao_sb_st stRepo;
  dao_sb_st stBin;
  dao_sb_st stDocJson;
  dao_sb_st stOssDest;
  dao_sb_st stChk;
  dao_couple_opt_st stCOpt;
  dao_couple_report_st stCRep;
  dao_oss_report_st stOss;
  dao_error_st stErr;
  bool_t bHealthy = DM_FALSE;

  dao_sb_init(&stRepo);
  dao_sb_init(&stBin);
  dao_sb_init(&stDocJson);
  dao_sb_init(&stOssDest);
  dao_sb_init(&stChk);
  dao__test_make_tmp_dir("tc20_dao049", &stRepo);

  /* 1. 初始化临时 git 仓库与基线文件（覆盖 C / HTML / Shell 注释、多目标、path:block、coupled.toml） */
  {
    const char *apcInit[] = {"init", "-q", NULL};
    const char *apcUser[] = {"config", "user.name", "dao-test", NULL};
    const char *apcMail[] = {"config", "user.email", "dao-test@example.local", NULL};
    dao__tc20_git(stRepo.pcData, apcInit);
    dao__tc20_git(stRepo.pcData, apcUser);
    dao__tc20_git(stRepo.pcData, apcMail);
  }

  dao__test_write_file(stRepo.pcData, "ti/config.toml", "[guard]\nlocked = false\n");
  dao__test_write_file(stRepo.pcData, "ti/coupled.toml",
                       "[[couple]]\n"
                       "name = \"bidir-pair\"\n"
                       "files = [\"pkg/x.txt\", \"pkg/y.txt\", \"pkg/not_exists.txt\"]\n\n"
                       "[[couple]]\n"
                       "name = \"unidir-cfg\"\n"
                       "trigger = [\"cfg/src.toml\"]\n"
                       "targets = [\"cfg/dst.txt\"]\n");
  dao__test_write_file(stRepo.pcData, "src/a.c",
                       "/* header outside */\n"
                       "int g_outside = 0;\n"
                       "// " "LINT." "IfChange\n"
                       "int g_one = 1;\n"
                       "// " "LINT." "ThenChange(docs/guide.md)\n"
                       "int g_mid = 2;\n"
                       "/* " "LINT." "IfChange(proto) */\n"
                       "int g_proto = 3;\n"
                       "// " "LINT." "ThenChange(\n"
                       "//   \"docs/spec.md:proto_doc\",\n"
                       "//   \"./b.sh\"\n"
                       "// )\n"
                       "int g_tail = 4;\n");
  dao__test_write_file(stRepo.pcData, "docs/guide.md",
                       "# Guide\n"
                       "<!-- " "LINT." "IfChange(guide_blk) -->\n"
                       "guide v1\n"
                       "<!-- " "LINT." "ThenChange(src/a.c) -->\n");
  dao__test_write_file(stRepo.pcData, "docs/spec.md",
                       "# Spec\n"
                       "outside line\n"
                       "<!-- " "LINT." "IfChange(proto_doc) -->\n"
                       "proto v1\n"
                       "<!-- " "LINT." "ThenChange(src/a.c:proto) -->\n"
                       "footer line\n");
  dao__test_write_file(stRepo.pcData, "src/b.sh",
                       "#!/bin/sh\n"
                       "# " "LINT." "IfChange(sh_blk)\n"
                       "VAL=1\n"
                       "# " "LINT." "ThenChange(../docs/guide.md)\n"
                       "echo $VAL\n");
  dao__test_write_file(stRepo.pcData, "pkg/x.txt", "x1\n");
  dao__test_write_file(stRepo.pcData, "pkg/y.txt", "y1\n");
  dao__test_write_file(stRepo.pcData, "cfg/src.toml", "v = 1\n");
  dao__test_write_file(stRepo.pcData, "cfg/dst.txt", "d1\n");

  {
    const char *apcAdd[] = {"add", ".", NULL};
    const char *apcCommit[] = {"commit", "-q", "-m", "init baseline", NULL};
    dao__tc20_git(stRepo.pcData, apcAdd);
    dao__tc20_git(stRepo.pcData, apcCommit);
  }

  /* 2. 仅改块外行：绝不误报 */
  dao__test_write_file(stRepo.pcData, "src/a.c",
                       "/* header outside */\n"
                       "int g_outside = 99;\n"
                       "// " "LINT." "IfChange\n"
                       "int g_one = 1;\n"
                       "// " "LINT." "ThenChange(docs/guide.md)\n"
                       "int g_mid = 2;\n"
                       "/* " "LINT." "IfChange(proto) */\n"
                       "int g_proto = 3;\n"
                       "// " "LINT." "ThenChange(\n"
                       "//   \"docs/spec.md:proto_doc\",\n"
                       "//   \"./b.sh\"\n"
                       "// )\n"
                       "int g_tail = 4;\n");
  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.pcRepo = stRepo.pcData;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC20 outside-block edit check runs");
  DAO_CHECK((1u == stCRep.uChangedFiles) && (0u == stCRep.uCheckedRules) && (0u == stCRep.uLen),
            "TC20 editing outside IfChange block triggers 0 findings and 0 rules");
  dao_couple_report_free(&stCRep);

  /* 3. 改块 1 内部：命中未同步的 docs/guide.md；同步后清零 */
  dao__test_write_file(stRepo.pcData, "src/a.c",
                       "/* header outside */\n"
                       "int g_outside = 99;\n"
                       "// " "LINT." "IfChange\n"
                       "int g_one = 100;\n"
                       "// " "LINT." "ThenChange(docs/guide.md)\n"
                       "int g_mid = 2;\n"
                       "/* " "LINT." "IfChange(proto) */\n"
                       "int g_proto = 3;\n"
                       "// " "LINT." "ThenChange(\n"
                       "//   \"docs/spec.md:proto_doc\",\n"
                       "//   \"./b.sh\"\n"
                       "// )\n"
                       "int g_tail = 4;\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC20 inside-block1 edit check runs");
  DAO_CHECK((1u == stCRep.uLen) && (0 == strcmp(stCRep.pstItems[0].pcKind, "ifchange")) &&
                (0 == strcmp(stCRep.pstItems[0].pcTargetFile, "docs/guide.md")),
            "TC20 inside block1 reports missing docs/guide.md");
  dao_couple_report_free(&stCRep);

  /* 4. 改块 2（多目标 + ./b.sh 相对路径 + path:block 精确块校验） */
  dao__test_write_file(stRepo.pcData, "docs/guide.md",
                       "# Guide\n"
                       "<!-- " "LINT." "IfChange(guide_blk) -->\n"
                       "guide v2\n"
                       "<!-- " "LINT." "ThenChange(src/a.c) -->\n");
  dao__test_write_file(stRepo.pcData, "src/a.c",
                       "/* header outside */\n"
                       "int g_outside = 99;\n"
                       "// " "LINT." "IfChange\n"
                       "int g_one = 100;\n"
                       "// " "LINT." "ThenChange(docs/guide.md)\n"
                       "int g_mid = 2;\n"
                       "/* " "LINT." "IfChange(proto) */\n"
                       "int g_proto = 300;\n"
                       "// " "LINT." "ThenChange(\n"
                       "//   \"docs/spec.md:proto_doc\",\n"
                       "//   \"./b.sh\"\n"
                       "// )\n"
                       "int g_tail = 4;\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC20 multi-target block2 check runs");
  DAO_CHECK(2u == stCRep.uLen, "TC20 block2 reports 2 missing targets (docs/spec.md:proto_doc + src/b.sh)");
  dao_couple_report_free(&stCRep);

  /* 修改 src/b.sh 和 docs/spec.md 的块外行：b.sh 满足，但 docs/spec.md:proto_doc 仍必须报错 */
  dao__test_write_file(stRepo.pcData, "src/b.sh",
                       "#!/bin/sh\n"
                       "# " "LINT." "IfChange(sh_blk)\n"
                       "VAL=1\n"
                       "# " "LINT." "ThenChange(../docs/guide.md)\n"
                       "echo \"updated $VAL\"\n");
  dao__test_write_file(stRepo.pcData, "docs/spec.md",
                       "# Spec\n"
                       "outside line edited\n"
                       "<!-- " "LINT." "IfChange(proto_doc) -->\n"
                       "proto v1\n"
                       "<!-- " "LINT." "ThenChange(src/a.c:proto) -->\n"
                       "footer line\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC20 target-block-only check runs");
  DAO_CHECK((1u == stCRep.uLen) &&
                (0 == strcmp(stCRep.pstItems[0].pcTargetFile, "docs/spec.md")) &&
                (0 == strcmp(stCRep.pstItems[0].pcTargetBlock, "proto_doc")),
            "TC20 editing target file outside target block still flags path:block");
  dao_couple_report_free(&stCRep);

  /* 修改 docs/spec.md 的 proto_doc 块内 -> 全部通过 0 findings */
  dao__test_write_file(stRepo.pcData, "docs/spec.md",
                       "# Spec\n"
                       "outside line edited\n"
                       "<!-- " "LINT." "IfChange(proto_doc) -->\n"
                       "proto v2\n"
                       "<!-- " "LINT." "ThenChange(src/a.c:proto) -->\n"
                       "footer line\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC20 synced target block check runs");
  DAO_CHECK(0u == stCRep.uLen, "TC20 syncing target block clears all findings");
  dao_couple_report_free(&stCRep);

  /* 4b. 负向回归测试（Tricorder 行首指令语法）：正文反引号与注释说明绝不误报，真实行首指令精准命中 */
  {
    const char *apcResetNeg[] = {"checkout", "--", ".", NULL};
    dao__tc20_git(stRepo.pcData, apcResetNeg);
    dao__test_write_file(stRepo.pcData, "docs/prose_mentions.md",
                         "# Usage Notes\n"
                         "Use `" "LINT." "IfChange(x)` and `" "LINT." "ThenChange(nonexistent.c)` in prose.\n"
                         "# see " "LINT." "IfChange / " "LINT." "ThenChange(foo.txt)\n"
                         "/* " "LINT." "IfChange extra description text */\n"
                         "/* " "LINT." "ThenChange(bar.txt) trailing prose */\n"
                         "  size_t line; /* " "LINT." "IfChange field comment */\n"
                         "  size_t end;  /* " "LINT." "ThenChange(baz.txt) field comment */\n");
    {
      const char *apcAddNeg[] = {"add", "docs/prose_mentions.md", NULL};
      dao__tc20_git(stRepo.pcData, apcAddNeg);
    }
    stCOpt.bStaged = DM_TRUE;
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
              "TC20 prose/comment mention negative test runs");
    DAO_CHECK((0u == stCRep.uCheckedRules) && (0u == stCRep.uLen),
              "TC20 prose backtick and descriptive comments trigger 0 false positives");
    dao_couple_report_free(&stCRep);

    /* 在同一文件追加真实行首注释指令，验证精准命中且仅报真实指令 */
    dao__test_write_file(stRepo.pcData, "docs/prose_mentions.md",
                         "# Usage Notes\n"
                         "Use `" "LINT." "IfChange(x)` and `" "LINT." "ThenChange(nonexistent.c)` in prose.\n"
                         "# see " "LINT." "IfChange / " "LINT." "ThenChange(foo.txt)\n"
                         "<!-- " "LINT." "IfChange(real_a) -->\n"
                         "real directive line\n"
                         "// " "LINT." "ThenChange(docs/guide.md)\n");
    {
      const char *apcAddNeg2[] = {"add", "docs/prose_mentions.md", NULL};
      dao__tc20_git(stRepo.pcData, apcAddNeg2);
    }
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
              "TC20 real directive alongside prose mentions runs");
    DAO_CHECK((1u == stCRep.uCheckedRules) && (1u == stCRep.uLen) &&
                  (0 == strcmp(stCRep.pstItems[0].pcBlock, "real_a")) &&
                  (0 == strcmp(stCRep.pstItems[0].pcTargetFile, "docs/guide.md")),
              "TC20 real line-start directive triggers precisely while prose mentions stay silent");
    dao_couple_report_free(&stCRep);

    /* 清理暂存与未跟踪夹具文件 */
    {
      const char *apcUnstage[] = {"reset", "-q", "HEAD", "docs/prose_mentions.md", NULL};
      dao__tc20_git(stRepo.pcData, apcUnstage);
    }
    (void)dao_plat_path_join(&stChk, stRepo.pcData, "docs/prose_mentions.md");
    (void)dao_plat_remove_file(stChk.pcData);
    stCOpt.bStaged = DM_FALSE;
  }

  /* 重置工作区后测试 Shell 注释 + ../ 相对路径 + coupled.toml 双向/单向组 */
  {
    const char *apcReset[] = {"checkout", "--", ".", NULL};
    dao__tc20_git(stRepo.pcData, apcReset);
  }
  dao__test_write_file(stRepo.pcData, "src/b.sh",
                       "#!/bin/sh\n"
                       "# " "LINT." "IfChange(sh_blk)\n"
                       "VAL=2\n"
                       "# " "LINT." "ThenChange(../docs/guide.md)\n"
                       "echo $VAL\n");
  dao__test_write_file(stRepo.pcData, "pkg/x.txt", "x2\n");
  dao__test_write_file(stRepo.pcData, "cfg/dst.txt", "d2\n");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC20 shell + bidir + reverse-unidir check runs");
  /* 期望 2 条：src/b.sh -> docs/guide.md，pkg/x.txt -> pkg/y.txt；不报 pkg/not_exists.txt 也不反向报 cfg/src.toml */
  DAO_CHECK(2u == stCRep.uLen,
            "TC20 flags shell ../docs/guide.md + bidir pkg/y.txt, skips missing file & reverse unidir");
  dao_couple_report_free(&stCRep);

  /* 单向组正向触发 + [couple.<id>] 命名表格式兼容 */
  dao__test_write_file(stRepo.pcData, "cfg/src.toml", "v = 2\n");
  {
    const char *apcResetDst[] = {"checkout", "--", "cfg/dst.txt", "src/b.sh", "pkg/x.txt", NULL};
    dao__tc20_git(stRepo.pcData, apcResetDst);
  }
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC20 unidir trigger check runs");
  DAO_CHECK((1u == stCRep.uLen) &&
                (0 == strcmp(stCRep.pstItems[0].pcKind, "coupled_unidir")) &&
                (0 == strcmp(stCRep.pstItems[0].pcTargetFile, "cfg/dst.txt")),
            "TC20 unidir trigger flags missing cfg/dst.txt");
  dao_couple_report_free(&stCRep);

  dao__test_write_file(stRepo.pcData, "alt_coupled.toml",
                       "[couple.alt_named]\n"
                       "trigger = [\"cfg/src.toml\"]\n"
                       "targets = [\"pkg/y.txt\"]\n");
  stCOpt.pcConfig = "alt_coupled.toml";
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC20 named [couple.<id>] config runs");
  DAO_CHECK((1u == stCRep.uLen) && (0 == strcmp(stCRep.pstItems[0].pcBlock, "alt_named")) &&
                (0 == strcmp(stCRep.pstItems[0].pcTargetFile, "pkg/y.txt")),
            "TC20 named [couple.<id>] table syntax supported cleanly");
  dao_couple_report_free(&stCRep);
  stCOpt.pcConfig = NULL;

  /* 5. CLI 端到端：--staged / --strict / --json / --allow-skip / --base */
  if (DM_TRUE == dao__tc18_resolve_cli_bin(pcSelfBin, &stBin))
  {
    dao_spawn_cfg_st stSCfg;
    dao_spawn_res_st stSRes;
    const char *apcStage[] = {"add", "cfg/src.toml", NULL};
    dao__tc20_git(stRepo.pcData, apcStage);

    /* 非 strict 退出 0 */
    {
      const char *apcCmd[] = {stBin.pcData, "couple-check", "--repo", stRepo.pcData, "--staged",
                              NULL};
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC20 cli non-strict spawn");
      DAO_CHECK(0 == stSRes.i64ExitCode, "TC20 cli non-strict exits 0 even with findings");
      dao_spawn_res_free(&stSRes);
    }
    /* strict + --json 退出 1 且输出合法 JSON */
    {
      const char *apcCmd[] = {stBin.pcData, "couple-check", "--repo", stRepo.pcData, "--staged",
                              "--strict",   "--json",       NULL};
      dao_json_st *pstJ = NULL;
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC20 cli strict json spawn");
      DAO_CHECK(1 == stSRes.i64ExitCode, "TC20 cli --strict exits 1 on findings");
      dao_err_clear(&stErr);
      DAO_CHECK((NULL != stSRes.stStdout.pcData) &&
                    (DAO_ERR_OK == dao_json_parse(stSRes.stStdout.pcData, &pstJ, &stErr)),
                "TC20 cli --json emits valid JSON");
      if (NULL != pstJ)
      {
        const dao_json_st *pstOk = dao_json_obj_get(pstJ, "ok");
        const dao_json_st *pstF = dao_json_obj_get(pstJ, "findings");
        DAO_CHECK((NULL != pstOk) && (DAO_JSON_BOOL == pstOk->eType) && (DM_FALSE == pstOk->u.bVal),
                  "TC20 cli --json ok == false");
        DAO_CHECK((NULL != pstF) && (DAO_JSON_ARR == pstF->eType) && (1u == pstF->u.stArr.uLen),
                  "TC20 cli --json findings len == 1");
        dao_json_free(pstJ);
      }
      dao_spawn_res_free(&stSRes);
    }
    /* --allow-skip 跳过并返回 0 */
    {
      const char *apcCmd[] = {stBin.pcData, "couple-check", "--repo", stRepo.pcData,
                              "--staged",   "--strict",     "--allow-skip", "intentional",
                              NULL};
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC20 cli allow-skip spawn");
      DAO_CHECK((0 == stSRes.i64ExitCode) && (NULL != stSRes.stStdout.pcData) &&
                    (NULL != strstr(stSRes.stStdout.pcData, "[SKIP]")),
                "TC20 cli --allow-skip prints [SKIP] and exits 0");
      dao_spawn_res_free(&stSRes);
    }
    /* 提交后测 --base HEAD~1 */
    {
      const char *apcC2[] = {"commit", "-q", "-m", "second commit", NULL};
      const char *apcCmd[] = {stBin.pcData, "couple-check", "--repo", stRepo.pcData,
                              "--base",     "HEAD~1",       "--strict", NULL};
      dao__tc20_git(stRepo.pcData, apcC2);
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC20 cli --base spawn");
      DAO_CHECK(1 == stSRes.i64ExitCode, "TC20 cli --base HEAD~1 --strict exits 1");
      dao_spawn_res_free(&stSRes);
    }
  }

  /* 5b. P0 回归（Heap UAF）：>18 个关联文件触发 pstCache->pstDocs 从 16 扩容 realloc，
   *     验证外层多 path:block 目标零悬垂指针、精准命中未改块的目标，且 SLUB 0 泄漏 */
  {
    dao_sb_st stHub;
    dao_sb_st stRel;
    dao_sb_st stBody;
    size_t uK = 0u;
    const size_t uTotal = 20u;
    const char *apcAddAll[] = {"add", "p0", NULL};
    const char *apcCommitP0[] = {"commit", "-q", "-m", "p0 baseline", NULL};

    dao_sb_init(&stHub);
    dao_sb_init(&stRel);
    dao_sb_init(&stBody);

    (void)dao_sb_append(&stHub, "// " "LINT." "IfChange(hub)\nint hub_val = 1;\n// " "LINT." "ThenChange(\n");
    for (uK = 0u; uK < uTotal; uK++)
    {
      dao_sb_clear(&stRel);
      dao_sb_clear(&stBody);
      (void)dao_sb_appendf(&stRel, "p0/tgt_%02zu.c", uK);
      (void)dao_sb_appendf(&stBody,
                           "int outer_%zu = 0;\n"
                           "// " "LINT." "IfChange(b%02zu)\n"
                           "int val_%zu = 1;\n"
                           "// " "LINT." "ThenChange(p0/hub.c:hub)\n",
                           uK, uK, uK);
      dao__test_write_file(stRepo.pcData, stRel.pcData, stBody.pcData);
      (void)dao_sb_appendf(&stHub, "//   \"p0/tgt_%02zu.c:b%02zu\"%s\n", uK, uK,
                           (uK + 1u < uTotal) ? "," : "");
    }
    (void)dao_sb_append(&stHub, "// )\n");
    dao__test_write_file(stRepo.pcData, "p0/hub.c", stHub.pcData);
    dao__tc20_git(stRepo.pcData, apcAddAll);
    dao__tc20_git(stRepo.pcData, apcCommitP0);

    /* 修改 p0/hub.c 块内 + 修改 tgt_00..tgt_18 块内，故意仅修改 tgt_19 块外 */
    dao_sb_clear(&stHub);
    (void)dao_sb_append(&stHub, "// " "LINT." "IfChange(hub)\nint hub_val = 2;\n// " "LINT." "ThenChange(\n");
    for (uK = 0u; uK < uTotal; uK++)
    {
      dao_sb_clear(&stRel);
      dao_sb_clear(&stBody);
      (void)dao_sb_appendf(&stRel, "p0/tgt_%02zu.c", uK);
      if (uK + 1u < uTotal)
      {
        (void)dao_sb_appendf(&stBody,
                             "int outer_%zu = 0;\n"
                             "// " "LINT." "IfChange(b%02zu)\n"
                             "int val_%zu = 2;\n"
                             "// " "LINT." "ThenChange(p0/hub.c:hub)\n",
                             uK, uK, uK);
      }
      else
      {
        (void)dao_sb_appendf(&stBody,
                             "int outer_%zu = 999;\n"
                             "// " "LINT." "IfChange(b%02zu)\n"
                             "int val_%zu = 1;\n"
                             "// " "LINT." "ThenChange(p0/hub.c:hub)\n",
                             uK, uK, uK);
      }
      dao__test_write_file(stRepo.pcData, stRel.pcData, stBody.pcData);
      (void)dao_sb_appendf(&stHub, "//   \"p0/tgt_%02zu.c:b%02zu\"%s\n", uK, uK,
                           (uK + 1u < uTotal) ? "," : "");
    }
    (void)dao_sb_append(&stHub, "// )\n");
    dao__test_write_file(stRepo.pcData, "p0/hub.c", stHub.pcData);

    memset(&stCOpt, 0, sizeof(stCOpt));
    stCOpt.pcRepo = stRepo.pcData;
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
              "TC20 P0 realloc >18 coupled files runs without UAF");
    DAO_CHECK((21u == stCRep.uChangedFiles) && (1u == stCRep.uLen) &&
                  (0 == strcmp(stCRep.pstItems[0].pcSourceFile, "p0/hub.c")) &&
                  (0 == strcmp(stCRep.pstItems[0].pcTargetFile, "p0/tgt_19.c")) &&
                  (0 == strcmp(stCRep.pstItems[0].pcTargetBlock, "b19")),
              "TC20 P0 realloc accurately reports only p0/tgt_19.c:b19");
    dao_couple_report_free(&stCRep);

    {
      const char *apcResetP0[] = {"checkout", "--", "p0", NULL};
      dao__tc20_git(stRepo.pcData, apcResetP0);
    }
    dao_sb_free(&stBody);
    dao_sb_free(&stRel);
    dao_sb_free(&stHub);
  }

  /* 5c. P1 回归（Git Option Injection）：--base 以 '-' 开头必须被拒绝且不创建探针文件 */
  {
    dao_sb_st stProbePath;
    dao_sb_st stBadBase;
    dao_sb_init(&stProbePath);
    dao_sb_init(&stBadBase);
    (void)dao_plat_path_join(&stProbePath, stRepo.pcData, "p1_injected_probe.txt");
    (void)dao_sb_appendf(&stBadBase, "--output=%s", stProbePath.pcData);
    memset(&stCOpt, 0, sizeof(stCOpt));
    stCOpt.pcRepo = stRepo.pcData;
    stCOpt.pcBase = stBadBase.pcData;
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_ARGS == dao_couple_check(&stCOpt, &stCRep, &stErr),
              "TC20 P1 git option injection in pcBase rejected with DAO_ERR_ARGS");
    DAO_CHECK(DM_FALSE == dao_plat_path_exists(stProbePath.pcData),
              "TC20 P1 rejected pcBase never creates injected output file");
    dao_couple_report_free(&stCRep);
    dao_sb_free(&stBadBase);
    dao_sb_free(&stProbePath);
  }

  /* 5d. P2 回归：diff 正文新增 '++ fake' 行不篡改文件路径 + '..' 越出仓库根判非法 */
  {
    const char *apcAddP2[] = {"add", "p2", NULL};
    const char *apcCommitP2[] = {"commit", "-q", "-m", "p2 baseline", NULL};
    dao__test_write_file(stRepo.pcData, "p2/real.c",
                         "int x = 0;\n"
                         "// " "LINT." "IfChange(p2_blk)\n"
                         "int y = 1;\n"
                         "// " "LINT." "ThenChange(docs/guide.md, ../../../../escape_outside.txt)\n");
    dao__tc20_git(stRepo.pcData, apcAddP2);
    dao__tc20_git(stRepo.pcData, apcCommitP2);

    /* 在文件顶部新增 '++ fake/hijack.c'（diff 中变成 '+++ fake/hijack.c'）并修改块内行 */
    dao__test_write_file(stRepo.pcData, "p2/real.c",
                         "++ fake/hijack.c\n"
                         "int x = 0;\n"
                         "// " "LINT." "IfChange(p2_blk)\n"
                         "int y = 2;\n"
                         "// " "LINT." "ThenChange(docs/guide.md, ../../../../escape_outside.txt)\n");
    memset(&stCOpt, 0, sizeof(stCOpt));
    stCOpt.pcRepo = stRepo.pcData;
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
              "TC20 P2 body '++ fake' diff parsing runs");
    DAO_CHECK((1u == stCRep.uChangedFiles) && (1u == stCRep.uLen) &&
                  (0 == strcmp(stCRep.pstItems[0].pcSourceFile, "p2/real.c")) &&
                  (0 == strcmp(stCRep.pstItems[0].pcTargetFile, "docs/guide.md")),
              "TC20 P2 body '++ fake' does not hijack filename and '..' escape is rejected");
    dao_couple_report_free(&stCRep);
    {
      const char *apcResetP2[] = {"checkout", "--", "p2", NULL};
      dao__tc20_git(stRepo.pcData, apcResetP2);
    }
  }

  /* 6. OSS 白名单覆盖 ti/coupled.toml + dao doctor 默认必装 code-flow 校验 */
  dao__test_make_tmp_dir("tc20_oss_out", &stOssDest);
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check(stRepo.pcData, DM_TRUE, &stOss, &stErr),
            "TC20 oss_check with ti/coupled.toml ok");
  DAO_CHECK(0u == stOss.uFindingsLen, "TC20 oss_check 0 findings with ti/coupled.toml");
  dao_oss_report_free(&stOss);
  DAO_CHECK(DAO_ERR_OK == dao_oss_export(stRepo.pcData, stOssDest.pcData, DM_TRUE, &stOss, &stErr),
            "TC20 oss_export with ti/coupled.toml ok");
  (void)dao_plat_path_join(&stChk, stOssDest.pcData, "ti/coupled.toml");
  DAO_CHECK(DM_TRUE == dao_plat_path_is_file(stChk.pcData),
            "TC20 oss_export whitelists and exports ti/coupled.toml");
  dao_oss_report_free(&stOss);
  (void)dm_fs_rm_rf(stOssDest.pcData);

  /* doctor: 无 yong/code-flow -> code_flow=no (warn); 有 yong/code-flow -> code_flow=yes (ok) */
  DAO_CHECK(DAO_ERR_OK == dao_doctor_run(stRepo.pcData, NULL, pcSelfBin, &stDocJson, &bHealthy),
            "TC20 doctor without code-flow runs");
  DAO_CHECK((NULL != stDocJson.pcData) && (NULL != strstr(stDocJson.pcData, "code_flow=no")) &&
                (NULL != strstr(stDocJson.pcData, "\"warn\"")),
            "TC20 doctor warns code_flow=no when yong/code-flow is absent");

  dao__test_write_file(stRepo.pcData, "yong/code-flow/config.toml", "[gate]\nstrict_no_waive = []\n");
  dao_sb_clear(&stDocJson);
  DAO_CHECK(DAO_ERR_OK == dao_doctor_run(stRepo.pcData, NULL, pcSelfBin, &stDocJson, &bHealthy),
            "TC20 doctor with code-flow runs");
  DAO_CHECK((NULL != stDocJson.pcData) && (NULL != strstr(stDocJson.pcData, "code_flow=yes")),
            "TC20 doctor reports code_flow=yes when yong/code-flow exists");

  (void)dm_fs_rm_rf(stRepo.pcData);
  dao_sb_free(&stChk);
  dao_sb_free(&stOssDest);
  dao_sb_free(&stDocJson);
  dao_sb_free(&stBin);
  dao_sb_free(&stRepo);
  return;
}

/* ==========================================================================
 * TC-DAO-21 (DAO-050 G2): dao check 孤岛阳卡 [INFO] + 冷启常驻预算 32KB [WARN]
 * ========================================================================== */

static void dao__tc_21_dao050_check_g2(void)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_sb_st stPad;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  size_t uIdx = 0u;
  bool_t bFoundOrphan = DM_FALSE;
  bool_t bFalsePositive = DM_FALSE;
  bool_t bFoundTiBudgetWarn = DM_FALSE;
  bool_t bFoundFlowBudgetWarn = DM_FALSE;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  dao_sb_init(&stPad);
  dao__test_make_tmp_dir("tc21_g2", &stRoot);

  dao__test_write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  dao__test_write_file(stRoot.pcData, "yong/demo/config.toml", "[flow]\nname = \"demo\"\n");

  /* 构造 4 张阳卡 + 1 张势入口卡 + 1 张子卡：
   * - dao-demo-innov: 顶层道卡（创新）-> 不报孤岛
   * - fa-demo-parented: 有子卡 shu-demo-child 指向它（创新）-> 不报孤岛
   * - shu-demo-used: 被 shi-demo-entry 的 uses 引用（创新）-> 不报孤岛
   * - shu-demo-orphan: 孤岛阳卡（无任何在用卡 uses/parent 引用它）-> 报 DAO_LVL_INFO */
  dao__test_build_card_text(
      &stTxt,
      "id: dao-demo-innov\nlayer: \xe9\x81\x93\nmode: \xe5\x88\x9b\xe6\x96\xb0\n"
      "title: Innov Dao\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/dao/public/dao-demo-innov.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: fa-demo-parented\nlayer: \xe6\xb3\x95\nmode: \xe5\x88\x9b\xe6\x96\xb0\n"
      "title: Parented Fa\nparent: [dao-demo-innov]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/fa/public/fa-demo-parented.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shu-demo-child\nlayer: \xe6\x9c\xaf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: Fixed Child\nparent: [fa-demo-parented]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shu/public/shu-demo-child.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shu-demo-used\nlayer: \xe6\x9c\xaf\nmode: \xe5\x88\x9b\xe6\x96\xb0\n"
      "title: Used Shu\nparent: [fa-demo-parented]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shu/public/shu-demo-used.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shu-demo-orphan\nlayer: \xe6\x9c\xaf\nmode: \xe5\x88\x9b\xe6\x96\xb0\n"
      "title: Orphan Shu\nparent: [fa-demo-parented]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shu/public/shu-demo-orphan.md", stTxt.pcData);

  dao__test_build_card_text(
      &stTxt,
      "id: shi-demo-entry\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: Entry\nparent: []\nuses: [shu-demo-used]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      0u);
  dao__test_write_file(stRoot.pcData, "yong/demo/shi/public/workflow/shi-demo-entry.md",
                       stTxt.pcData);

  /* 冷启常驻包初始在预算内（15KB + 10KB = 25KB <= 32KB） */
  for (uIdx = 0u; uIdx < 15000u; uIdx++)
  {
    (void)dao_sb_append_ch(&stPad, 'a');
  }
  dao__test_write_file(stRoot.pcData, "ti/skill/dao/SKILL.md", stPad.pcData);
  dao_sb_clear(&stPad);
  for (uIdx = 0u; uIdx < 10000u; uIdx++)
  {
    (void)dao_sb_append_ch(&stPad, 'b');
  }
  dao__test_write_file(stRoot.pcData, "ti/shi/public/shi-ti-lead.md", stPad.pcData);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "TC21 lib load ok");
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "TC21 check under budget ok");
  DAO_CHECK(0u == stRep.uErrors, "TC21 G2 checks introduce 0 errors");
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    const dao_issue_st *pstIt = &stRep.pstItems[uIdx];
    if ((DAO_LVL_INFO == pstIt->eLevel) &&
        (NULL != strstr(pstIt->pcMessage, "orphan_innovative_card")))
    {
      if (0 == strcmp(pstIt->pcCardId, "shu-demo-orphan"))
      {
        bFoundOrphan = DM_TRUE;
      }
      else
      {
        bFalsePositive = DM_TRUE;
      }
    }
    if ((DAO_LVL_WARN == pstIt->eLevel) && (NULL != strstr(pstIt->pcMessage, "always_on_budget")))
    {
      bFoundTiBudgetWarn = DM_TRUE;
    }
  }
  DAO_CHECK(DM_TRUE == bFoundOrphan, "TC21 orphan innovative card raises [INFO] orphan_innovative_card");
  DAO_CHECK(DM_FALSE == bFalsePositive,
            "TC21 referenced/parented/top-layer innovative cards do NOT raise orphan info");
  DAO_CHECK(DM_FALSE == bFoundTiBudgetWarn,
            "TC21 always-on entry 25KB <= 32KB raises 0 always_on_budget warn");
  dao_check_report_free(&stRep);

  /* 体层冷启常驻包扩充到 24KB + 10KB = 34KB > 32KB -> 报 [WARN] always_on_budget */
  dao_sb_clear(&stPad);
  for (uIdx = 0u; uIdx < 24000u; uIdx++)
  {
    (void)dao_sb_append_ch(&stPad, 'x');
  }
  dao__test_write_file(stRoot.pcData, "ti/skill/dao/SKILL.md", stPad.pcData);
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "TC21 check over ti budget ok");
  DAO_CHECK(0u == stRep.uErrors, "TC21 over ti budget does not add error");
  bFoundTiBudgetWarn = DM_FALSE;
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    if ((DAO_LVL_WARN == stRep.pstItems[uIdx].eLevel) &&
        (NULL != strstr(stRep.pstItems[uIdx].pcMessage, "always_on_budget")) &&
        (NULL != strstr(stRep.pstItems[uIdx].pcMessage, "ti always-on")))
    {
      bFoundTiBudgetWarn = DM_TRUE;
    }
  }
  DAO_CHECK(DM_TRUE == bFoundTiBudgetWarn,
            "TC21 always-on ti entry 34KB > 32KB raises [WARN] always_on_budget");
  dao_check_report_free(&stRep);

  /* 恢复体层在预算内，构造业务流 SKILL.md 33KB > 32KB -> 报流级 [WARN] always_on_budget */
  dao__test_write_file(stRoot.pcData, "ti/skill/dao/SKILL.md", "# slim ti\n");
  dao_sb_clear(&stPad);
  for (uIdx = 0u; uIdx < 33000u; uIdx++)
  {
    (void)dao_sb_append_ch(&stPad, 'y');
  }
  dao__test_write_file(stRoot.pcData, "yong/demo/skill/demo/SKILL.md", stPad.pcData);
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep),
            "TC21 check over flow budget ok");
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    if ((DAO_LVL_WARN == stRep.pstItems[uIdx].eLevel) &&
        (NULL != strstr(stRep.pstItems[uIdx].pcMessage, "always_on_budget")) &&
        (NULL != strstr(stRep.pstItems[uIdx].pcMessage, "flow 'demo'")))
    {
      bFoundFlowBudgetWarn = DM_TRUE;
    }
  }
  DAO_CHECK(DM_TRUE == bFoundFlowBudgetWarn,
            "TC21 flow SKILL.md 33KB > 32KB raises [WARN] always_on_budget");
  dao_check_report_free(&stRep);

  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stPad);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

static void dao__tc_22_dao065_ti_roles_error(void)
{
  dao_sb_st stRoot;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  bool_t bFoundTiRolesErr = DM_FALSE;
  bool_t bFoundYongRolesErr = DM_FALSE;
  size_t uIdx = 0u;

  dao_sb_init(&stRoot);
  dao__test_make_tmp_dir("tc22_ti_roles", &stRoot);
  dao__test_write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  dao__test_write_file(stRoot.pcData, "yong/demo/config.toml", "[flow]\nname = \"demo\"\n");
  dao__test_write_file(
      stRoot.pcData, "ti/dao/public/dao-ti-ok.md",
      "---\nid: dao-ti-ok\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: \xe4\xbd\x93\xe9\x81\x93\xe5\x8d\xa1\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88"
      "\xe7\xae\x97\xe5\xa5\xbd\nx\n## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e"
      "\xe7\xbb\xa7\xe6\x89\xbf\nx\n");
  dao__test_write_file(
      stRoot.pcData, "ti/shu/public/shu-ti-bad-roles.md",
      "---\nid: shu-ti-bad-roles\nlayer: \xe6\x9c\xaf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: \xe4\xbd\x93\xe6\x9c\xaf\xe5\xb8\xa6roles\nparent: [dao-ti-ok]\n"
      "roles: [\xe7\xa0\x94\xe5\x8f\x91]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88"
      "\xe7\xae\x97\xe5\xa5\xbd\nx\n## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e"
      "\xe7\xbb\xa7\xe6\x89\xbf\nx\n");
  dao__test_write_file(
      stRoot.pcData, "yong/demo/dao/public/dao-demo-roles.md",
      "---\nid: dao-demo-roles\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: \xe7\x94\xa8\xe5\x9f\x9f\xe5\xb8\xa6roles\nparent: []\n"
      "roles: [\xe7\xa0\x94\xe5\x8f\x91]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88"
      "\xe7\xae\x97\xe5\xa5\xbd\nx\n## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e"
      "\xe7\xbb\xa7\xe6\x89\xbf\nx\n");

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr),
            "TC22 load demo+ti lib ok");
  DAO_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "TC22 check library ok");
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    const dao_issue_st *pstIt = &stRep.pstItems[uIdx];
    if ((DAO_LVL_ERROR == pstIt->eLevel) && (0 == strcmp(pstIt->pcCardId, "shu-ti-bad-roles")) &&
        (NULL != strstr(pstIt->pcMessage, "roles:")))
    {
      bFoundTiRolesErr = DM_TRUE;
    }
    if ((0 == strcmp(pstIt->pcCardId, "dao-demo-roles")) &&
        (NULL != strstr(pstIt->pcMessage, "roles:")))
    {
      bFoundYongRolesErr = DM_TRUE;
    }
  }
  DAO_CHECK(DM_TRUE == bFoundTiRolesErr, "TC22 ti card with roles: raises DAO_LVL_ERROR");
  DAO_CHECK(DM_FALSE == bFoundYongRolesErr, "TC22 yong card with roles: is allowed");
  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

static bool_t dao__tc23_has_sig(dm_in const dao_couple_report_st *pstRep, dm_in const char *pcKind,
                                dm_in const char *pcFile, dm_in const char *pcTokenSub)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstRep->uFidelityLen; uI++)
  {
    const dao_fidelity_signal_st *pstS = &pstRep->pstFidelity[uI];
    if ((0 == strcmp(pstS->pcKind, pcKind)) && (0 == strcmp(pstS->pcFile, pcFile)) &&
        ((NULL == pcTokenSub) || (NULL != strstr(pstS->pcToken, pcTokenSub))))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__tc23_git_rev(dm_in const char *pcRepo, dm_in const char *pcRef,
                                dm_out dao_sb_st *pstOut)
{
  const char *apcCmd[] = {"git", "-C", pcRepo, "rev-parse", pcRef, NULL};
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;

  dao_sb_clear(pstOut);
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcCmd;
  stCfg.u32TimeoutMs = 10000u;
  if ((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode) &&
      (NULL != stRes.stStdout.pcData) && (stRes.stStdout.uLen > 0u))
  {
    size_t uL = stRes.stStdout.uLen;
    while ((uL > 0u) && (('\n' == stRes.stStdout.pcData[uL - 1u]) ||
                         ('\r' == stRes.stStdout.pcData[uL - 1u])))
    {
      uL--;
    }
    (void)dao_sb_append_n(pstOut, stRes.stStdout.pcData, uL);
    bOk = (pstOut->uLen > 0u) ? DM_TRUE : DM_FALSE;
  }
  dao_spawn_res_free(&stRes);
  return bOk;
}

static void dao__tc_23_dao066_diff_fidelity(dm_in const char *pcSelfBin)
{
  dao_sb_st stRepo;
  dao_sb_st stBin;
  dao_sb_st stBase1;
  dao_sb_st stBase2;
  dao_sb_st stRange;
  dao_couple_opt_st stCOpt;
  dao_couple_report_st stCRep;
  dao_error_st stErr;
  size_t uI = 0u;

  dao_sb_init(&stRepo);
  dao_sb_init(&stBin);
  dao_sb_init(&stBase1);
  dao_sb_init(&stBase2);
  dao_sb_init(&stRange);
  dao__test_make_tmp_dir("tc23_dao066", &stRepo);

  {
    const char *apcInit[] = {"init", "-q", NULL};
    const char *apcUser[] = {"config", "user.name", "dao-test", NULL};
    const char *apcMail[] = {"config", "user.email", "dao-test@example.local", NULL};
    dao__tc20_git(stRepo.pcData, apcInit);
    dao__tc20_git(stRepo.pcData, apcUser);
    dao__tc20_git(stRepo.pcData, apcMail);
  }

  /* 基线文件：覆盖 DIFF_SYM / DIFF_NUM / DIFF_SHRINK（>15% 与 >20 删行）/ 非 .md / 删除 .md */
  dao__test_write_file(
      stRepo.pcData, "docs/card.md",
      "# Card\n"
      "cmd: `dao_removed_cmd` and `dao_kept_sym` and `x` and `123`\n"
      "limit1: \xe2\x89\xa4" "5 \xe6\xac\xa1\n"
      "limit2: >=2 \xe8\xbd\xae\n"
      "limit3: 48 KB\n"
      "limit4: 60 \xe7\xa7\x92\n"
      "limit5: 70%\n"
      "limit6: \xe2\x89\xa5 3 \xe6\x9d\xa1\n"
      "kept_line: `dao_kept_sym` still mentions 2 items\n"
      "line09\nline10\nline11\nline12\nline13\nline14\nline15\nline16\n"
      "line17\nline18\nline19\nline20\nline21\nline22\nline23\nline24\n"
      "line25\nline26\nline27\nline28\nline29\nline30\n");
  dao__test_write_file(stRepo.pcData, "docs/shrink_pct.md",
                       "p1\np2\np3\np4\np5\np6\np7\np8\np9\np10\n");
  dao__test_write_file(stRepo.pcData, "docs/del21.md",
                       "d01\nd02\nd03\nd04\nd05\nd06\nd07\nd08\nd09\nd10\n"
                       "d11\nd12\nd13\nd14\nd15\nd16\nd17\nd18\nd19\nd20\n"
                       "d21\nd22\nd23\nd24\nd25\n");
  dao__test_write_file(stRepo.pcData, "docs/deleted.md", "gone `del_md_sym` 99 KB\n");
  dao__test_write_file(stRepo.pcData, "src/code.c", "/* `code_sym_gone` 77 KB */\nint x = 1;\n");
  dao__test_write_file(stRepo.pcData, "docs/staged_case.md",
                       "keep `staged_kept_sym` and `staged_vanished_sym`\n");
  dao__test_write_file(stRepo.pcData, "docs/range_case.md",
                       "range `range_gone_sym` and 88 KB\n");

  {
    const char *apcAdd[] = {"add", ".", NULL};
    const char *apcCommit[] = {"commit", "-q", "-m", "c1 baseline", NULL};
    dao__tc20_git(stRepo.pcData, apcAdd);
    dao__tc20_git(stRepo.pcData, apcCommit);
  }
  DAO_CHECK(DM_TRUE == dao__tc23_git_rev(stRepo.pcData, "HEAD", &stBase1), "TC23 rev-parse c1");

  /* 1. 工作区模式测试：DIFF_SYM / DIFF_NUM / DIFF_SHRINK + 边界不误报 + 关闭开关零输出 */
  dao__test_write_file(
      stRepo.pcData, "docs/card.md",
      "# Card\n"
      "only 15 items now (digit boundary check)\n"
      "rewritten: \xe8\x87\xb3\xe5\xb0\x91 3 \xe6\x9d\xa1\n"
      "kept_line: `dao_kept_sym` still mentions 2 items\n");
  dao__test_write_file(stRepo.pcData, "docs/shrink_pct.md",
                       "p1\np2\np3\np4\np5\np6\np7\np8\n");
  dao__test_write_file(stRepo.pcData, "docs/del21.md",
                       "n01\nn02\nn03\nn04\nn05\nn06\nn07\nn08\nn09\nn10\n"
                       "n11\nn12\nn13\nn14\nn15\nn16\nn17\nn18\nn19\nn20\n"
                       "n21\nn22\nn23\nn24\nn25\nn26\n"
                       "d22\nd23\nd24\nd25\n");
  dao__test_write_file(stRepo.pcData, "src/code.c", "int x = 2;\n");
  {
    const char *apcRm[] = {"rm", "-q", "docs/deleted.md", NULL};
    dao__tc20_git(stRepo.pcData, apcRm);
  }

  /* 1a. 未开 bDiffFidelity 时 0 线索 */
  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.pcRepo = stRepo.pcData;
  stCOpt.bDiffFidelity = DM_FALSE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC23 couple-check without diff-fidelity ok");
  DAO_CHECK(0u == stCRep.uFidelityLen, "TC23 diff-fidelity off produces 0 signals");
  dao_couple_report_free(&stCRep);

  /* 1b. 开启 bDiffFidelity 验证 3 类信号与零误报 */
  stCOpt.bDiffFidelity = DM_TRUE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC23 couple-check with diff-fidelity ok");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_SYM", "docs/card.md", "dao_removed_cmd"),
            "TC23 DIFF_SYM detects vanished backtick symbol");
  DAO_CHECK(DM_FALSE == dao__tc23_has_sig(&stCRep, "DIFF_SYM", "docs/card.md", "dao_kept_sym"),
            "TC23 DIFF_SYM skips symbol still present in new file");
  DAO_CHECK(DM_FALSE == dao__tc23_has_sig(&stCRep, "DIFF_SYM", "docs/card.md", "123"),
            "TC23 DIFF_SYM skips pure digits without alpha/_/-//");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/card.md", "5"),
            "TC23 DIFF_NUM detects vanished UTF-8 <=5 (not fooled by 15)");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/card.md", "48"),
            "TC23 DIFF_NUM detects vanished 48 KB");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/card.md", "60"),
            "TC23 DIFF_NUM detects vanished 60 seconds");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/card.md", "70"),
            "TC23 DIFF_NUM detects vanished 70%");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/card.md", "2"),
            "TC23 DIFF_NUM detects vanished >=2 rounds even when bare '2 items' remains");
  DAO_CHECK(DM_FALSE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/card.md", "3"),
            "TC23 DIFF_NUM accepts equivalent rewrite >= 3 items -> at least 3 items");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_SHRINK", "docs/card.md", NULL),
            "TC23 DIFF_SHRINK triggers on heavy deletion");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_SHRINK", "docs/shrink_pct.md", NULL),
            "TC23 DIFF_SHRINK triggers on >15% net shrink even with del<=20");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_SHRINK", "docs/del21.md", NULL),
            "TC23 DIFF_SHRINK triggers on >20 deleted lines even without net shrink");
  for (uI = 0u; uI < stCRep.uFidelityLen; uI++)
  {
    DAO_CHECK(0 != strcmp(stCRep.pstFidelity[uI].pcFile, "src/code.c"),
              "TC23 non-.md file ignored by fidelity radar");
    DAO_CHECK(0 != strcmp(stCRep.pstFidelity[uI].pcFile, "docs/deleted.md"),
              "TC23 deleted .md file ignored by fidelity radar");
  }
  dao_couple_report_free(&stCRep);

  /* 复位工作区准备测 --staged 与 A..B */
  {
    const char *apcResetHard[] = {"reset", "--hard", "-q", "HEAD", NULL};
    dao__tc20_git(stRepo.pcData, apcResetHard);
  }

  /* 2. --staged 模式：严格读 git show :<path>，绝不误读工作区磁盘 */
  dao__test_write_file(stRepo.pcData, "docs/staged_case.md", "keep `staged_kept_sym` only\n");
  {
    const char *apcAddSt[] = {"add", "docs/staged_case.md", NULL};
    dao__tc20_git(stRepo.pcData, apcAddSt);
  }
  /* 故意让磁盘与暂存区相反：磁盘恢复 staged_vanished_sym、删掉 staged_kept_sym */
  dao__test_write_file(stRepo.pcData, "docs/staged_case.md", "disk has `staged_vanished_sym`\n");

  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.pcRepo = stRepo.pcData;
  stCOpt.bStaged = DM_TRUE;
  stCOpt.bDiffFidelity = DM_TRUE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC23 staged diff-fidelity ok");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_SYM", "docs/staged_case.md",
                                         "staged_vanished_sym"),
            "TC23 --staged reads index (detects staged_vanished_sym despite disk restore)");
  DAO_CHECK(DM_FALSE == dao__tc23_has_sig(&stCRep, "DIFF_SYM", "docs/staged_case.md",
                                          "staged_kept_sym"),
            "TC23 --staged reads index (does not false-report staged_kept_sym deleted on disk)");
  dao_couple_report_free(&stCRep);

  /* 3. --base A..B 模式：严格读 git show <B>:<path>，绝不误读 HEAD 或磁盘 */
  {
    const char *apcResetHard2[] = {"reset", "--hard", "-q", "HEAD", NULL};
    dao__tc20_git(stRepo.pcData, apcResetHard2);
  }
  dao__test_write_file(stRepo.pcData, "docs/range_case.md", "compressed range file\n");
  {
    const char *apcAdd2[] = {"add", "docs/range_case.md", NULL};
    const char *apcCom2[] = {"commit", "-q", "-m", "c2 drop range tokens", NULL};
    dao__tc20_git(stRepo.pcData, apcAdd2);
    dao__tc20_git(stRepo.pcData, apcCom2);
  }
  DAO_CHECK(DM_TRUE == dao__tc23_git_rev(stRepo.pcData, "HEAD", &stBase2), "TC23 rev-parse c2");

  /* c3 与工作区磁盘均恢复原符号和阈值，再查 c1..c2 */
  dao__test_write_file(stRepo.pcData, "docs/range_case.md",
                       "range `range_gone_sym` and 88 KB restored\n");
  {
    const char *apcAdd3[] = {"add", "docs/range_case.md", NULL};
    const char *apcCom3[] = {"commit", "-q", "-m", "c3 restore range tokens", NULL};
    dao__tc20_git(stRepo.pcData, apcAdd3);
    dao__tc20_git(stRepo.pcData, apcCom3);
  }
  (void)dao_sb_appendf(&stRange, "%s..%s", stBase1.pcData, stBase2.pcData);

  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.pcRepo = stRepo.pcData;
  stCOpt.pcBase = stRange.pcData;
  stCOpt.bDiffFidelity = DM_TRUE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC23 base A..B diff-fidelity ok");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_SYM", "docs/range_case.md",
                                         "range_gone_sym"),
            "TC23 A..B reads commit B blob (detects range_gone_sym despite HEAD/disk restore)");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/range_case.md", "88"),
            "TC23 A..B reads commit B blob (detects 88 KB despite HEAD/disk restore)");
  dao_couple_report_free(&stCRep);

  /* 4. CLI 端到端：--strict --diff-fidelity 有线索仍 exit 0 & ok:true，且未传开关无 fidelity_signals */
  if (DM_TRUE == dao__tc18_resolve_cli_bin(pcSelfBin, &stBin))
  {
    dao_spawn_cfg_st stSCfg;
    dao_spawn_res_st stSRes;

    /* 4a. 不传 --diff-fidelity：JSON 100% 保持原样，无 fidelity_signals */
    {
      const char *apcCmd[] = {stBin.pcData, "couple-check", "--repo", stRepo.pcData, "--base",
                              stRange.pcData, "--strict", "--json", NULL};
      dao_json_st *pstJ = NULL;
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC23 cli compat json spawn");
      DAO_CHECK(0 == stSRes.i64ExitCode, "TC23 cli compat exit 0");
      dao_err_clear(&stErr);
      DAO_CHECK((NULL != stSRes.stStdout.pcData) &&
                    (DAO_ERR_OK == dao_json_parse(stSRes.stStdout.pcData, &pstJ, &stErr)),
                "TC23 cli compat valid JSON");
      if (NULL != pstJ)
      {
        DAO_CHECK(NULL == dao_json_obj_get(pstJ, "fidelity_signals"),
                  "TC23 cli without --diff-fidelity omits fidelity_signals");
        dao_json_free(pstJ);
      }
      dao_spawn_res_free(&stSRes);
    }

    /* 4b. 传 --strict --diff-fidelity --json：有雷达线索仍 exit 0 且 ok == true */
    {
      const char *apcCmd[] = {stBin.pcData, "couple-check", "--repo", stRepo.pcData, "--base",
                              stRange.pcData, "--strict", "--diff-fidelity", "--json", NULL};
      dao_json_st *pstJ = NULL;
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC23 cli fidelity json spawn");
      DAO_CHECK(0 == stSRes.i64ExitCode,
                "TC23 cli --strict --diff-fidelity exits 0 even with radar signals");
      dao_err_clear(&stErr);
      DAO_CHECK((NULL != stSRes.stStdout.pcData) &&
                    (DAO_ERR_OK == dao_json_parse(stSRes.stStdout.pcData, &pstJ, &stErr)),
                "TC23 cli fidelity valid JSON");
      if (NULL != pstJ)
      {
        const dao_json_st *pstOk = dao_json_obj_get(pstJ, "ok");
        const dao_json_st *pstFid = dao_json_obj_get(pstJ, "fidelity_signals");
        DAO_CHECK((NULL != pstOk) && (DAO_JSON_BOOL == pstOk->eType) && (DM_TRUE == pstOk->u.bVal),
                  "TC23 cli --strict --diff-fidelity ok remains true");
        DAO_CHECK((NULL != pstFid) && (DAO_JSON_ARR == pstFid->eType) &&
                      (pstFid->u.stArr.uLen >= 2u),
                  "TC23 cli --diff-fidelity emits fidelity_signals array");
        dao_json_free(pstJ);
      }
      dao_spawn_res_free(&stSRes);
    }

    /* 4c. couple-check --help 同步包含 --diff-fidelity */
    {
      const char *apcCmd[] = {stBin.pcData, "couple-check", "--help", NULL};
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC23 cli couple-check --help");
      DAO_CHECK((0 == stSRes.i64ExitCode) && (NULL != stSRes.stStdout.pcData) &&
                    (NULL != strstr(stSRes.stStdout.pcData, "--diff-fidelity")),
                "TC23 couple-check --help documents --diff-fidelity");
      dao_spawn_res_free(&stSRes);
    }
  }

  (void)dm_fs_rm_rf(stRepo.pcData);
  dao_sb_free(&stRange);
  dao_sb_free(&stBase2);
  dao_sb_free(&stBase1);
  dao_sb_free(&stBin);
  dao_sb_free(&stRepo);
  return;
}

static void dao__tc_24_dao068_spawn_couple_fidelity(dm_in const char *pcSelfBin)
{
  dao_sb_st stRepo;
  dao_spawn_cfg_st stSCfg;
  dao_spawn_res_st stSRes;
  dao_couple_opt_st stCOpt;
  dao_couple_report_st stCRep;
  dao_error_st stErr;

  dao_sb_init(&stRepo);

  /* 1. dao_plat_spawn_sync bTruncated flag verification */
  {
    const char *apcCmd[] = {pcSelfBin, "--helper", "echo", NULL};
    memset(&stSCfg, 0, sizeof(stSCfg));
    stSCfg.pcFile = pcSelfBin;
    stSCfg.ppcArgv = apcCmd;
    stSCfg.u32TimeoutMs = 5000u;
    stSCfg.uMaxOutBytes = 4u;
    DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC24 spawn echo with 4B cap ok");
    DAO_CHECK((DM_TRUE == stSRes.bTruncated) && (4u == stSRes.stStdout.uLen),
              "TC24 spawn sets bTruncated=DM_TRUE when output exceeds uMaxOutBytes");
    dao_spawn_res_free(&stSRes);

    stSCfg.uMaxOutBytes = 64u;
    DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC24 spawn echo with 64B cap ok");
    DAO_CHECK((DM_FALSE == stSRes.bTruncated) && (stSRes.stStdout.uLen >= 9u),
              "TC24 spawn keeps bTruncated=DM_FALSE when output fits");
    dao_spawn_res_free(&stSRes);
  }

  /* 2. .gitconfig diff.mnemonicPrefix=true & diff.noprefix=true + word boundary + new units & = */
  dao__test_make_tmp_dir("tc24_dao068", &stRepo);
  {
    const char *apcInit[] = {"init", "-q", NULL};
    const char *apcUser[] = {"config", "user.name", "dao-test", NULL};
    const char *apcMail[] = {"config", "user.email", "dao-test@example.local", NULL};
    const char *apcMnem[] = {"config", "diff.mnemonicPrefix", "true", NULL};
    const char *apcNopre[] = {"config", "diff.noprefix", "true", NULL};
    dao__tc20_git(stRepo.pcData, apcInit);
    dao__tc20_git(stRepo.pcData, apcUser);
    dao__tc20_git(stRepo.pcData, apcMail);
    dao__tc20_git(stRepo.pcData, apcMnem);
    dao__tc20_git(stRepo.pcData, apcNopre);
  }

  dao__test_write_file(
      stRepo.pcData, "docs/spec.md",
      "# Spec\n"
      "guard: `lock` and `keep_tok`\n"
      "cfg: timeout=30, disk 2 GB, window 15 min, video 60 fps, audio -14 LUFS, peak 6 dB\n");
  dao__test_write_file(stRepo.pcData, "docs/nul_after.md", "keep `after_nul_sym`\n");
  {
    const char *apcAdd[] = {"add", ".", NULL};
    const char *apcCommit[] = {"commit", "-q", "-m", "c1", NULL};
    dao__tc20_git(stRepo.pcData, apcAdd);
    dao__tc20_git(stRepo.pcData, apcCommit);
  }

  /* Replace `lock` with substring-containing words `blocked` and `unlocked`, drop all thresholds */
  dao__test_write_file(stRepo.pcData, "docs/spec.md",
                       "# Spec\n"
                       "guard: blocked and unlocked, `keep_tok` stays\n"
                       "cfg: simplified without numbers\n");
  dao__test_write_file(stRepo.pcData, "docs/nul_after.md", "replaced text\n");

  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.pcRepo = stRepo.pcData;
  stCOpt.bDiffFidelity = DM_TRUE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC24 couple-check succeeds despite diff.mnemonicPrefix=true and diff.noprefix=true");
  DAO_CHECK(stCRep.uChangedFiles >= 2u, "TC24 parses changed files cleanly with prefix overrides");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_SYM", "docs/spec.md", "lock"),
            "TC24 DIFF_SYM word-boundary catches vanished `lock` not masked by blocked/unlocked");
  DAO_CHECK(DM_FALSE == dao__tc23_has_sig(&stCRep, "DIFF_SYM", "docs/spec.md", "keep_tok"),
            "TC24 DIFF_SYM does not false-report kept symbol");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/spec.md", "30"),
            "TC24 DIFF_NUM detects = threshold (timeout=30)");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/spec.md", "2"),
            "TC24 DIFF_NUM detects GB unit");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/spec.md", "15"),
            "TC24 DIFF_NUM detects min unit");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/spec.md", "60"),
            "TC24 DIFF_NUM detects fps unit");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/spec.md", "14"),
            "TC24 DIFF_NUM detects LUFS unit");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/spec.md", "6"),
            "TC24 DIFF_NUM detects dB unit");
  dao_couple_report_free(&stCRep);

  /* 3. Direct length-bounded scan: embedded NUL before .md hunk MUST NOT truncate scan */
  {
    const char acBinHead[] = "diff --git a/bin.dat b/bin.dat\n--- a/bin.dat\n+++ b/bin.dat\n"
                             "@@ -1 +1 @@\n-foo";
    const char acBinTail[] = "bar\n+baz\n"
                             "diff --git a/docs/nul_after.md b/docs/nul_after.md\n"
                             "--- a/docs/nul_after.md\n+++ b/docs/nul_after.md\n"
                             "@@ -1 +1 @@\n-keep `after_nul_sym`\n+replaced text\n";
    dao_sb_st stSyn;
    dao_sb_init(&stSyn);
    (void)dao_sb_append_n(&stSyn, acBinHead, sizeof(acBinHead) - 1u);
    (void)dao_sb_append_ch(&stSyn, '\0');
    (void)dao_sb_append_n(&stSyn, acBinTail, sizeof(acBinTail) - 1u);

    memset(&stCRep, 0, sizeof(stCRep));
    memset(&stCOpt, 0, sizeof(stCOpt));
    stCOpt.pcRepo = stRepo.pcData;
    stCOpt.bDiffFidelity = DM_TRUE;
    dao_diff_fidelity_scan(stRepo.pcData, &stCOpt, DM_FALSE, stSyn.pcData, stSyn.uLen, &stCRep);
    DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_SYM", "docs/nul_after.md",
                                           "after_nul_sym"),
              "TC24 length-bounded diff_fidelity_scan scans past embedded NUL byte");
    dao_couple_report_free(&stCRep);
    dao_sb_free(&stSyn);
  }

  (void)dm_fs_rm_rf(stRepo.pcData);
  dao_sb_free(&stRepo);
  return;
}

static void dao__tc_25_dao073_diff_num_context(dm_in const char *pcSelfBin)
{
  dao_sb_st stRepo;
  dao_sb_st stBin;
  dao_couple_opt_st stCOpt;
  dao_couple_report_st stCRep;
  dao_error_st stErr;
  size_t uI = 0u;
  size_t uRewriteNumSigs = 0u;

  dao_sb_init(&stRepo);
  dao_sb_init(&stBin);
  dao__test_make_tmp_dir("tc25_dao073", &stRepo);

  {
    const char *apcInit[] = {"init", "-q", NULL};
    const char *apcUser[] = {"config", "user.name", "dao-test", NULL};
    const char *apcMail[] = {"config", "user.email", "dao-test@example.local", NULL};
    dao__tc20_git(stRepo.pcData, apcInit);
    dao__tc20_git(stRepo.pcData, apcUser);
    dao__tc20_git(stRepo.pcData, apcMail);
  }

  /* 正例（必报 DIFF_NUM）基线：7 组核心小数字/边界/方向反转/多单位碰撞 + 无单位右后缀 */
  dao__test_write_file(
      stRepo.pcData, "docs/pos_list_ord.md",
      "# Positive List & Ordinal\n"
      "rule1: \xe2\x89\xa4 5 \xe6\x9d\xa1\n"
      "rule2: \xe2\x89\xa5 2 \xe9\xa1\xb9\n"
      "rule3: \xe6\x9c\x80\xe5\xa4\x9a 2 \xe8\xbd\xae\n"
      "rule4: \xe2\x89\xa4 48 KB\n"
      "rule5: 85%\n"
      "rule6: 3 \xe4\xbb\xa5\xe5\x86\x85\n");
  dao__test_write_file(
      stRepo.pcData, "docs/pos_flip_collision.md",
      "# Flip & Same-Number Multi-Unit\n"
      "flip: \xe2\x89\xa4 4 \xe8\xbd\xae\n"
      "multi: <= 2 \xe8\xb7\xb3 and \xe2\x89\xa4 2 \xe8\xbd\xae\n");

  /* 反例（合法同义改写/序数免疫，必须 0 误报）基线 */
  dao__test_write_file(
      stRepo.pcData, "docs/neg_rewrites.md",
      "# Equivalent Rewrites & Ordinal Immunity\n"
      "r1: \xe6\x9c\x80\xe5\xa4\x9a 2 \xe8\xbd\xae\n"
      "r2: \xe6\x9c\x80\xe5\xa4\x9a 3 \xe8\xbd\xae\n"
      "r3: \xe6\x9c\x80\xe5\xa4\x9a 4 \xe8\xbd\xae\n"
      "r4: \xe6\x9c\x80\xe5\xa4\x9a 5 \xe8\xbd\xae\n"
      "r5: \xe2\x89\xa5 2 \xe9\xa1\xb9\n"
      "r6: \xe2\x89\xa5 6 \xe9\xa1\xb9\n"
      "r7: 60 \xe7\xa7\x92\xe6\xad\xa2\xe6\x8d\x9f\n"
      "r8: 48 KB\n"
      "r9: 15 \xe5\x88\x86\n"
      "r10: 6 dB\n"
      "r11: \xe7\xac\xac 7 \xe8\xbd\xae\xe5\xa4\x8d\xe6\xa0\xb8\n");

  {
    const char *apcAdd[] = {"add", ".", NULL};
    const char *apcCommit[] = {"commit", "-q", "-m", "tc25 baseline", NULL};
    dao__tc20_git(stRepo.pcData, apcAdd);
    dao__tc20_git(stRepo.pcData, apcCommit);
  }

  /* 写入修改后新版文件 */
  dao__test_write_file(
      stRepo.pcData, "docs/pos_list_ord.md",
      "# Positive List & Ordinal\n"
      "5. \xe9\x80\x90\xe6\x9d\xa1\xe5\xae\x9e\xe8\xaf\x81\n"
      "2. \xe5\x88\xa4\xe5\xae\x9a\xe5\xbd\x92\xe5\xb1\x9e\n"
      "\xe7\xac\xac 2 \xe8\xbd\xae\xe5\xa4\x8d\xe6\xa0\xb8\n"
      "line 48\n"
      "score 85\n"
      "item 3\n");
  dao__test_write_file(
      stRepo.pcData, "docs/pos_flip_collision.md",
      "# Flip & Same-Number Multi-Unit\n"
      "flip: \xe2\x89\xa5 4 \xe8\xbd\xae\n"
      "multi: \xe2\x89\xa4 2 \xe8\xbd\xae\n");
  dao__test_write_file(
      stRepo.pcData, "docs/neg_rewrites.md",
      "# Equivalent Rewrites & Ordinal Immunity\n"
      "r1: `\xe2\x89\xa4 2` \xe8\xbd\xae\n"
      "r2: <= 3 \xe8\xbd\xae\n"
      "r3: 4 \xe8\xbd\xae\xe5\xb0\x81\xe5\x8f\xa3\n"
      "r4: 5 \xe8\xbd\xae\xe4\xbb\xa5\xe5\x86\x85\n"
      "r5: \xe8\x87\xb3\xe5\xb0\x91 2 \xe9\xa1\xb9\n"
      "r6: 6 \xe9\xa1\xb9\xe4\xbb\xa5\xe4\xb8\x8a\n"
      "r7: 60s\n"
      "r8: 48kb\n"
      "r9: 15 min\n"
      "r10: 6 db\n"
      "r11: \xe5\xa4\x8d\xe6\xa0\xb8\xe8\xbd\xae\n");

  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.pcRepo = stRepo.pcData;
  stCOpt.bDiffFidelity = DM_TRUE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_couple_check(&stCOpt, &stCRep, &stErr),
            "TC25 couple-check with diff-fidelity ok");

  /* 正例断言：7 组全部必报 */
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/pos_list_ord.md", "5"),
            "TC25 detects vanished <= 5 items not masked by list numbering '5.'");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/pos_list_ord.md",
                                         "2 \xe9\xa1\xb9"),
            "TC25 detects vanished >= 2 items not masked by list numbering '2.'");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/pos_list_ord.md",
                                         "2 \xe8\xbd\xae"),
            "TC25 detects vanished max 2 rounds not masked by ordinal '第 2 轮'");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/pos_list_ord.md", "48"),
            "TC25 detects vanished <= 48 KB not masked by bare 'line 48'");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/pos_list_ord.md", "85"),
            "TC25 detects vanished 85% not masked by bare 'score 85'");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/pos_list_ord.md",
                                         "3 \xe4\xbb\xa5\xe5\x86\x85"),
            "TC25 detects vanished unitless right-suffix '3 以内'");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/pos_flip_collision.md", "4"),
            "TC25 detects direction flip <= 4 rounds -> >= 4 rounds");
  DAO_CHECK(DM_TRUE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/pos_flip_collision.md",
                                         "2 \xe8\xb7\xb3"),
            "TC25 detects vanished <= 2 hops despite same-number <= 2 rounds kept");
  DAO_CHECK(DM_FALSE == dao__tc23_has_sig(&stCRep, "DIFF_NUM", "docs/pos_flip_collision.md",
                                          "2 \xe8\xbd\xae"),
            "TC25 does not false-report kept <= 2 rounds on same line");

  /* 反例断言：合法改写/单位归一化/Markdown包裹/序数免疫 0 误报 */
  for (uI = 0u; uI < stCRep.uFidelityLen; uI++)
  {
    if ((0 == strcmp(stCRep.pstFidelity[uI].pcKind, "DIFF_NUM")) &&
        (0 == strcmp(stCRep.pstFidelity[uI].pcFile, "docs/neg_rewrites.md")))
    {
      uRewriteNumSigs++;
    }
  }
  DAO_CHECK(0u == uRewriteNumSigs,
            "TC25 equivalent rewrites, unit aliases, md-wrap and ordinal produce 0 DIFF_NUM");
  dao_couple_report_free(&stCRep);

  /* CLI 0 阻断契约：--strict --diff-fidelity --json 有雷达线索仍 exit 0 & ok: true */
  if (DM_TRUE == dao__tc18_resolve_cli_bin(pcSelfBin, &stBin))
  {
    const char *apcCmd[] = {stBin.pcData, "couple-check", "--repo", stRepo.pcData,
                            "--strict", "--diff-fidelity", "--json", NULL};
    dao_spawn_cfg_st stSCfg;
    dao_spawn_res_st stSRes;
    dao_json_st *pstJ = NULL;

    memset(&stSCfg, 0, sizeof(stSCfg));
    stSCfg.pcFile = stBin.pcData;
    stSCfg.ppcArgv = apcCmd;
    stSCfg.u32TimeoutMs = 5000u;
    DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC25 cli strict fidelity spawn");
    DAO_CHECK(0 == stSRes.i64ExitCode,
              "TC25 cli --strict --diff-fidelity exits 0 even with DIFF_NUM signals");
    dao_err_clear(&stErr);
    if ((NULL != stSRes.stStdout.pcData) &&
        (DAO_ERR_OK == dao_json_parse(stSRes.stStdout.pcData, &pstJ, &stErr)) && (NULL != pstJ))
    {
      const dao_json_st *pstOk = dao_json_obj_get(pstJ, "ok");
      const dao_json_st *pstFid = dao_json_obj_get(pstJ, "fidelity_signals");
      DAO_CHECK((NULL != pstOk) && (DAO_JSON_BOOL == pstOk->eType) && (DM_TRUE == pstOk->u.bVal),
                "TC25 cli --strict --diff-fidelity keeps ok == true");
      DAO_CHECK((NULL != pstFid) && (DAO_JSON_ARR == pstFid->eType) &&
                    (pstFid->u.stArr.uLen >= 8u),
                "TC25 cli --diff-fidelity emits all positive DIFF_NUM signals");
      dao_json_free(pstJ);
    }
    dao_spawn_res_free(&stSRes);
  }

  (void)dm_fs_rm_rf(stRepo.pcData);
  dao_sb_free(&stBin);
  dao_sb_free(&stRepo);
  return;
}

static void dao__tc_26_dao088_check_all_flows(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stBin;
  dao_sb_st stBigSkill;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  char acOldFlow[128];
  bool_t bHadOldFlow = DM_FALSE;
  size_t uIdx = 0u;
  bool_t bFoundBudgetWarn = DM_FALSE;

  dao_sb_init(&stRoot);
  dao_sb_init(&stBin);
  dao_sb_init(&stBigSkill);
  dao__test_make_tmp_dir("tc26_all_flows", &stRoot);

  dao__test_write_file(stRoot.pcData, "ti/config.toml",
                       "[cards]\nwarn_bytes = 10240\ncascade_max_bytes = 32768\n");
  dao__test_write_file(stRoot.pcData, "ti/skill/dao/SKILL.md",
                       "---\nname: dao\ndescription: ti\n---\n# dao\n");
  dao__test_write_file(
      stRoot.pcData, "ti/dao/public/dao-ti-base.md",
      "---\nid: dao-ti-base\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: ti base\nparent: []\nuses: []\nuse_when: a\nnot_when: b\n"
      "problem_types: [p]\npreconditions:\n  - c1\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n# ti base\n\n## \xe5\x8e\x9f\xe5\x88\x99\na\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\na\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\na\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\na\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\na\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\na\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\na\n");

  /* flow-a: oversized SKILL.md (> 32KB) + valid card */
  (void)dao_sb_append(&stBigSkill, "---\nname: flow-a\ndescription: big\n---\n# flow-a\n");
  for (uIdx = 0u; uIdx < 3400u; uIdx++)
  {
    (void)dao_sb_append(&stBigSkill, "0123456789");
  }
  dao__test_write_file(stRoot.pcData, "yong/flow-a/skill/flow-a/SKILL.md", stBigSkill.pcData);
  dao__test_write_file(
      stRoot.pcData, "yong/flow-a/dao/public/dao-fa-01.md",
      "---\nid: dao-fa-01\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: flow-a dao\nparent: []\nuses: []\nuse_when: a\nnot_when: b\n"
      "problem_types: [p]\npreconditions:\n  - c1\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n# flow-a dao\n\n## \xe5\x8e\x9f\xe5\x88\x99\na\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\na\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\na\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\na\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\na\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\na\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\na\n");

  /* flow-b: broken card placed directly in shi/public root -> triggers error + checks msg without 'or pack/' */
  dao__test_write_file(stRoot.pcData, "yong/flow-b/skill/flow-b/SKILL.md",
                       "---\nname: flow-b\ndescription: ok\n---\n# flow-b\n");
  dao__test_write_file(
      stRoot.pcData, "yong/flow-b/shi/public/shi-fb-bad.md",
      "---\nid: shi-fb-bad\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: bad root shi\nparent: []\nuses: []\nuse_when: a\nnot_when: b\n"
      "problem_types: [p]\npreconditions:\n  - c1\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n# bad root shi\n\n## \xe5\x8e\x9f\xe5\x88\x99\na\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\na\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\na\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\na\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\na\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\na\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\na\n");

  /* 1. Direct library API with pcFlow==NULL scans all flow SKILL.md & fixes legacy list */
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, NULL, &stCfg, &stErr),
            "TC26 load config pcFlow=NULL ok");
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, NULL, &stLib, &stErr),
            "TC26 load lib pcFlow=NULL ok");
  (void)dao_check_library(&stLib, &stCfg, &stRep);
  DAO_CHECK(3u == stRep.uCards, "TC26 pcFlow=NULL loads all 3 cards across ti + flow-a + flow-b");
  DAO_CHECK(stRep.uErrors >= 1u, "TC26 pcFlow=NULL detects flow-b root shi error");
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    if ((DAO_LVL_WARN == stRep.pstItems[uIdx].eLevel) &&
        (NULL != strstr(stRep.pstItems[uIdx].pcMessage, "flow 'flow-a' SKILL.md")))
    {
      bFoundBudgetWarn = DM_TRUE;
    }
    if ((DAO_LVL_ERROR == stRep.pstItems[uIdx].eLevel) &&
        (NULL != strstr(stRep.pstItems[uIdx].pcMessage, "must reside under workflow/, pack/")))
    {
      DAO_CHECK(NULL == strstr(stRep.pstItems[uIdx].pcMessage, "or pack/"),
                "TC26 shi legacy list no longer includes 'or pack/'");
    }
  }
  DAO_CHECK(DM_TRUE == bFoundBudgetWarn,
            "TC26 always_on_budget scans yong/flow-a/skill/flow-a/SKILL.md when pcFlow==NULL");
  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);

  /* 2. CLI `dao check --all-flows` overrides DAO_FLOW=ti & catches flow-b error + flow-a SKILL.md */
  if (DM_OK == dao_plat_getenv("DAO_FLOW", acOldFlow, sizeof(acOldFlow)))
  {
    bHadOldFlow = DM_TRUE;
  }
  (void)dm_os_setenv("DAO_FLOW", "ti");
  if (DM_TRUE == dao__tc18_resolve_cli_bin(pcSelfBin, &stBin))
  {
    const char *apcCmd[] = {stBin.pcData, "--root", stRoot.pcData, "check", "--all-flows",
                            "--json",     NULL};
    dao_spawn_cfg_st stSCfg;
    dao_spawn_res_st stSRes;
    memset(&stSCfg, 0, sizeof(stSCfg));
    stSCfg.pcFile = stBin.pcData;
    stSCfg.ppcArgv = apcCmd;
    stSCfg.u32TimeoutMs = 5000u;
    DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC26 cli check --all-flows spawn");
    DAO_CHECK(0 != stSRes.i64ExitCode,
              "TC26 cli check --all-flows overrides DAO_FLOW=ti and fails on flow-b error");
    DAO_CHECK((NULL != stSRes.stStdout.pcData) &&
                  (NULL != strstr(stSRes.stStdout.pcData, "\"cards\": 3")) &&
                  (NULL != strstr(stSRes.stStdout.pcData, "flow 'flow-a' SKILL.md")),
              "TC26 cli check --all-flows JSON reports all 3 cards + flow-a SKILL.md budget warn");
    dao_spawn_res_free(&stSRes);
  }
  if (DM_TRUE == bHadOldFlow)
  {
    (void)dm_os_setenv("DAO_FLOW", acOldFlow);
  }
  else
  {
    (void)dm_os_unsetenv("DAO_FLOW");
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stBigSkill);
  dao_sb_free(&stBin);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-DAO-27 (DAO-144 Track B / G1228-021518): 三模式 oss-check 外部仓扫描
 * ========================================================================== */

static bool_t dao__tc27_has_finding(dm_in const dao_oss_report_st *pstRep,
                                    dm_in const char *pcCat, dm_in const char *pcRule)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstRep->uFindingsLen; uIdx++)
  {
    bool_t bCatOk = (NULL == pcCat) || (0 == strcmp(pstRep->pstFindings[uIdx].pcCategory, pcCat));
    bool_t bRuleOk = (NULL == pcRule) || (0 == strcmp(pstRep->pstFindings[uIdx].pcRule, pcRule));
    if ((DM_TRUE == bCatOk) && (DM_TRUE == bRuleOk))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__tc_27_dao144_external_oss_check(dm_in const char *pcSelfBin)
{
  dao_sb_st stExt;
  dao_sb_st stBareTi;
  dao_sb_st stGenDao;
  dao_sb_st stEmpty;
  dao_sb_st stBinOnly;
  dao_sb_st stExpDst;
  dao_sb_st stTermsFile;
  dao_sb_st stBin;
  dao_sb_st stPayload;
  dao_oss_report_st stRep;
  dao_oss_ext_meta_st stMeta;
  dao_oss_check_opt_st stCOpt;
  dao_error_st stErr;
  dao_sv_st stTerms;
  dao_sv_st stExcl;
  dao_sv_st stIncl;
  char acOldRoot[1024];
  bool_t bHadOldRoot = DM_FALSE;

  dao_sb_init(&stExt);
  dao_sb_init(&stBareTi);
  dao_sb_init(&stGenDao);
  dao_sb_init(&stEmpty);
  dao_sb_init(&stBinOnly);
  dao_sb_init(&stExpDst);
  dao_sb_init(&stTermsFile);
  dao_sb_init(&stBin);
  dao_sb_init(&stPayload);
  dao_sv_init(&stTerms);
  dao_sv_init(&stExcl);
  dao_sv_init(&stIncl);

  dao__test_make_tmp_dir("tc27_ext", &stExt);
  dao__test_make_tmp_dir("tc27_bare_ti", &stBareTi);
  dao__test_make_tmp_dir("tc27_gen_dao", &stGenDao);
  dao__test_make_tmp_dir("tc27_empty", &stEmpty);
  dao__test_make_tmp_dir("tc27_binonly", &stBinOnly);
  dao__test_make_tmp_dir("tc27_terms_dir", &stTermsFile);

  /* 1. 严格三模式布局判定：裸 ti/ 无 ti/config.toml 不得误入 V5 */
  dao__test_write_file(stBareTi.pcData, "ti/notes.txt", "plain external dir named ti\n");
  DAO_CHECK(DAO_OSS_LAYOUT_EXTERNAL == dao_oss_detect_layout(stBareTi.pcData),
            "TC27 bare ti/ without ti/config.toml is EXTERNAL, not V5");

  dao__test_write_file(stGenDao.pcData, "config.toml", "[flow]\nname = \"legacy\"\n");
  dao__test_write_file(stGenDao.pcData, "dao/public/dao-01.md", "# legacy public card\n");
  DAO_CHECK(DAO_OSS_LAYOUT_GENERIC_DAO == dao_oss_detect_layout(stGenDao.pcData),
            "TC27 config.toml + dao/ detected as GENERIC_DAO");

  /* 2. 干净外部仓（含 src/include/lib/.env.example + 二进制 + build/.dart_tool 排除目录） */
  dao__test_write_file(stExt.pcData, "CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\n");
  dao__test_write_file(stExt.pcData, "src/app.c", "int app_main(void) { return 0; }\n");
  dao__test_write_file(stExt.pcData, "include/app.h", "int app_main(void);\n");
  dao__test_write_file(stExt.pcData, "lib/main.dart", "void main() {}\n");
  dao__test_write_file(stExt.pcData, ".env.example", "API_URL=https://example.com\n");
  dao__test_write_file(stExt.pcData, "assets/logo.png", "PNG_BINARY_STUB");
  dao__test_write_file(stExt.pcData, "assets/weights.onnx", "ONNX_BINARY_STUB");
  dao_sb_clear(&stPayload);
  (void)dao_sb_append(&stPayload, "ignored: /Us");
  (void)dao_sb_append(&stPayload, "ers/alice/local\n");
  dao__test_write_file(stExt.pcData, "build/generated.c", stPayload.pcData);
  dao__test_write_file(stExt.pcData, ".dart_tool/cache.json", stPayload.pcData);

  DAO_CHECK(DAO_OSS_LAYOUT_EXTERNAL == dao_oss_detect_layout(stExt.pcData),
            "TC27 CMake/Flutter repo detected as EXTERNAL");
  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.bIncludeTop = DM_TRUE;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check_ex(stExt.pcData, &stCOpt, &stRep, &stMeta, &stErr),
            "TC27 clean external repo oss_check_ex ok");
  DAO_CHECK(DAO_OSS_LAYOUT_EXTERNAL == stMeta.eLayout, "TC27 meta layout is EXTERNAL");
  DAO_CHECK(5u == stRep.uFilesScanned,
            "TC27 external scans all 5 text files incl. src/include/lib/.env.example");
  DAO_CHECK(2u == stMeta.uBinarySkipped, "TC27 external counts 2 skipped binaries (.png/.onnx)");
  DAO_CHECK(0u == stRep.uFindingsLen, "TC27 clean external repo has 0 findings");
  dao_oss_report_free(&stRep);

  /* 3. dao_oss_export() 遇 EXTERNAL 前置拒绝（0 扫描、0 建目标目录） */
  (void)dao_plat_path_join(&stExpDst, stTermsFile.pcData, "must_not_exist_dst");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_ARGS == dao_oss_export(stExt.pcData, stExpDst.pcData, DM_FALSE, &stRep, &stErr),
            "TC27 oss_export rejects EXTERNAL repo with DAO_ERR_ARGS");
  DAO_CHECK(DM_FALSE == dao_plat_path_exists(stExpDst.pcData),
            "TC27 oss_export does not create dest dir on EXTERNAL reject");
  dao_oss_report_free(&stRep);

  dao_err_clear(&stErr);
  DAO_CHECK(
      DAO_ERR_ARGS == dao_oss_export(stBareTi.pcData, stExpDst.pcData, DM_FALSE, &stRep, &stErr),
      "TC27 oss_export rejects bare ti/ (no ti/config.toml) with DAO_ERR_ARGS");
  dao_oss_report_free(&stRep);

  /* 4. 空目录与纯二进制目录均 fail-closed 报 empty-scan-tree */
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check_ex(stEmpty.pcData, &stCOpt, &stRep, &stMeta, &stErr),
            "TC27 empty dir oss_check_ex returns report");
  DAO_CHECK((0u == stRep.uFilesScanned) &&
                (DM_TRUE == dao__tc27_has_finding(&stRep, "empty-scan-tree", "empty-scan-tree")),
            "TC27 empty dir fail-closed with empty-scan-tree finding");
  dao_oss_report_free(&stRep);

  dao__test_write_file(stBinOnly.pcData, "a.png", "PNG");
  dao__test_write_file(stBinOnly.pcData, "b.gguf", "GGUF");
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check_ex(stBinOnly.pcData, &stCOpt, &stRep, &stMeta, &stErr),
            "TC27 binary-only dir oss_check_ex returns report");
  DAO_CHECK((0u == stRep.uFilesScanned) && (2u == stMeta.uBinarySkipped) &&
                (DM_TRUE == dao__tc27_has_finding(&stRep, "empty-scan-tree", "empty-scan-tree")),
            "TC27 binary-only dir fail-closed with empty-scan-tree & binary_skipped=2");
  dao_oss_report_free(&stRep);

  /* 5. CLI E2E（未设 DAO_ROOT）：--target 与 --root 均可直接扫外部仓，oss-export/check 仍拦截 */
  if (DM_OK == dao_plat_getenv("DAO_ROOT", acOldRoot, sizeof(acOldRoot)))
  {
    bHadOldRoot = DM_TRUE;
  }
  (void)dm_os_unsetenv("DAO_ROOT");
  if (DM_TRUE == dao__tc18_resolve_cli_bin(pcSelfBin, &stBin))
  {
    {
      const char *apcCmd[] = {stBin.pcData, "oss-check", "--target", stExt.pcData, "--json", NULL};
      dao_spawn_cfg_st stSCfg;
      dao_spawn_res_st stSRes;
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.pcCwd = stEmpty.pcData;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC27 cli --target spawn");
      DAO_CHECK(0 == stSRes.i64ExitCode, "TC27 cli oss-check --target clean external exit=0");
      DAO_CHECK((NULL != stSRes.stStdout.pcData) &&
                    (NULL != strstr(stSRes.stStdout.pcData, "\"layout\": \"external\"")) &&
                    (NULL != strstr(stSRes.stStdout.pcData, "\"files_scanned\": 5")) &&
                    (NULL != strstr(stSRes.stStdout.pcData, "\"binary_skipped\": 2")) &&
                    (NULL != strstr(stSRes.stStdout.pcData, "\"findings\": 0")),
                "TC27 cli --target JSON reports layout=external, files_scanned=5, binary_skipped=2");
      dao_spawn_res_free(&stSRes);
    }
    {
      const char *apcCmd[] = {stBin.pcData, "--root", stExt.pcData, "oss-check", "--json", NULL};
      dao_spawn_cfg_st stSCfg;
      dao_spawn_res_st stSRes;
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.pcCwd = stEmpty.pcData;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC27 cli --root oss-check spawn");
      DAO_CHECK(0 == stSRes.i64ExitCode, "TC27 cli --root <ext> oss-check exit=0");
      dao_spawn_res_free(&stSRes);
    }
    {
      const char *apcCmd[] = {stBin.pcData, "oss-check", "--target", stEmpty.pcData, "--json", NULL};
      dao_spawn_cfg_st stSCfg;
      dao_spawn_res_st stSRes;
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.pcCwd = stEmpty.pcData;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC27 cli empty target spawn");
      DAO_CHECK(0 != stSRes.i64ExitCode, "TC27 cli empty target exit!=0");
      DAO_CHECK((NULL != stSRes.stStdout.pcData) &&
                    (NULL != strstr(stSRes.stStdout.pcData, "empty-scan-tree")),
                "TC27 cli empty target reports empty-scan-tree");
      dao_spawn_res_free(&stSRes);
    }
    {
      const char *apcCmd[] = {stBin.pcData, "--root", stExt.pcData, "check", NULL};
      dao_spawn_cfg_st stSCfg;
      dao_spawn_res_st stSRes;
      memset(&stSCfg, 0, sizeof(stSCfg));
      stSCfg.pcFile = stBin.pcData;
      stSCfg.ppcArgv = apcCmd;
      stSCfg.pcCwd = stEmpty.pcData;
      stSCfg.u32TimeoutMs = 5000u;
      DAO_CHECK(DM_OK == dao_plat_spawn_sync(&stSCfg, &stSRes), "TC27 cli --root <ext> check spawn");
      DAO_CHECK(0 != stSRes.i64ExitCode,
                "TC27 non-oss-check subcommand still rejects external repo root");
      dao_spawn_res_free(&stSRes);
    }
  }

  /* 6. 外部仓全量检出：hardcoded-path / secret-leak(含 lib/) / secret-file / isolated / terms / exclude / include / max-file-bytes */
  dao_sb_clear(&stPayload);
  (void)dao_sb_append(&stPayload, "const char *p = \"C");
  (void)dao_sb_append(&stPayload, ":\\\\Users\\\\alice\\\\secret\";\n");
  dao__test_write_file(stExt.pcData, "src/leak_path.c", stPayload.pcData);

  dao_sb_clear(&stPayload);
  (void)dao_sb_append(&stPayload, "final k = 'AK");
  (void)dao_sb_append(&stPayload, "IA1234567890ABCDEF';\n");
  dao__test_write_file(stExt.pcData, "lib/leak_secret.dart", stPayload.pcData);

  dao__test_write_file(stExt.pcData, ".env", "DB_PASS=demo\n");
  dao__test_write_file(stExt.pcData, "certs/prod.pem", "CERT_BODY\n");
  dao__test_write_file(stExt.pcData, "certs/bundle.p12", "P12_BINARY");
  dao__test_write_file(stExt.pcData, "ssh/id_ed25519", "KEY_BODY\n");
  dao__test_write_file(stExt.pcData, "private/internal.txt", "not public\n");
  dao__test_write_file(stExt.pcData, ".dao-oss-terms.toml", "terms = [\"codename_hydra_99\"]\n");
  dao__test_write_file(stExt.pcData, "src/term_hit.c", "// codename_hydra_99 + cli_secret_77\n");
  dao__test_write_file(stExt.pcData, "vendor/skipme.c", "// codename_hydra_99\n");

  dao__test_write_file(stTermsFile.pcData, "extra_terms.toml", "terms = [\"cli_secret_77\"]\n");
  (void)dao_plat_path_join(&stPayload, stTermsFile.pcData, "extra_terms.toml");
  (void)dao_sv_push(&stTerms, stPayload.pcData);
  (void)dao_sv_push(&stExcl, "vendor");

  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.bIncludeTop = DM_TRUE;
  stCOpt.pstTermsFiles = &stTerms;
  stCOpt.pstExcludes = &stExcl;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check_ex(stExt.pcData, &stCOpt, &stRep, &stMeta, &stErr),
            "TC27 dirty external repo oss_check_ex runs");
  DAO_CHECK(DM_TRUE == dao__tc27_has_finding(&stRep, "hardcoded-path", NULL),
            "TC27 catches hardcoded-path in src/");
  DAO_CHECK(DM_TRUE == dao__tc27_has_finding(&stRep, "secret-leak", "aws-access-key"),
            "TC27 catches secret-leak inside lib/ (proves lib/ is scanned)");
  DAO_CHECK(DM_TRUE == dao__tc27_has_finding(&stRep, "secret-file", "forbidden-secret-file"),
            "TC27 catches .env/.pem/.p12/id_ed25519 as secret-file");
  DAO_CHECK(DM_TRUE == dao__tc27_has_finding(&stRep, "isolated-leak", "nested-private"),
            "TC27 hard-blocks private/ in external repo");
  DAO_CHECK(DM_TRUE == dao__tc27_has_finding(&stRep, "private-term", "flow-private-term"),
            "TC27 catches private-term from .dao-oss-terms.toml & --terms-file");
  DAO_CHECK(2u == stRep.uPrivateTermsLoaded,
            "TC27 merges .dao-oss-terms.toml + explicit --terms-file (2 terms)");
  {
    size_t uI = 0u;
    size_t uSecFiles = 0u;
    bool_t bSawVendor = DM_FALSE;
    bool_t bSawTermsSelf = DM_FALSE;
    for (uI = 0u; uI < stRep.uFindingsLen; uI++)
    {
      if (0 == strcmp(stRep.pstFindings[uI].pcCategory, "secret-file"))
      {
        uSecFiles++;
      }
      if (NULL != strstr(stRep.pstFindings[uI].pcFile, "vendor"))
      {
        bSawVendor = DM_TRUE;
      }
      if (NULL != strstr(stRep.pstFindings[uI].pcFile, ".dao-oss-terms.toml"))
      {
        bSawTermsSelf = DM_TRUE;
      }
    }
    DAO_CHECK(4u == uSecFiles, "TC27 catches all 4 secret files (.env, .pem, .p12, id_ed25519)");
    DAO_CHECK(DM_FALSE == bSawVendor, "TC27 --exclude vendor skips vendor/skipme.c");
    DAO_CHECK(DM_FALSE == bSawTermsSelf, "TC27 .dao-oss-terms.toml does not self-trigger");
  }
  dao_oss_report_free(&stRep);

  /* --include 仅扫 include/（全干净）+ --max-file-bytes 拦截超大文本 */
  (void)dao_sv_push(&stIncl, "include");
  memset(&stCOpt, 0, sizeof(stCOpt));
  stCOpt.bIncludeTop = DM_TRUE;
  stCOpt.pstIncludes = &stIncl;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check_ex(stExt.pcData, &stCOpt, &stRep, &stMeta, &stErr),
            "TC27 --include include/ runs");
  DAO_CHECK((1u == stRep.uFilesScanned) && (0u == stRep.uFindingsLen),
            "TC27 --include include/ scans only include/app.h with 0 findings");
  dao_oss_report_free(&stRep);

  stCOpt.uMaxFileBytes = 8u;
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_oss_check_ex(stExt.pcData, &stCOpt, &stRep, &stMeta, &stErr),
            "TC27 --max-file-bytes runs");
  DAO_CHECK(DM_TRUE == dao__tc27_has_finding(&stRep, "read-error", "file-too-large"),
            "TC27 --max-file-bytes=8 flags oversized file-too-large");
  dao_oss_report_free(&stRep);

  if (DM_TRUE == bHadOldRoot)
  {
    (void)dm_os_setenv("DAO_ROOT", acOldRoot);
  }

  (void)dm_fs_rm_rf(stExt.pcData);
  (void)dm_fs_rm_rf(stBareTi.pcData);
  (void)dm_fs_rm_rf(stGenDao.pcData);
  (void)dm_fs_rm_rf(stEmpty.pcData);
  (void)dm_fs_rm_rf(stBinOnly.pcData);
  (void)dm_fs_rm_rf(stTermsFile.pcData);
  dao_sv_free(&stIncl);
  dao_sv_free(&stExcl);
  dao_sv_free(&stTerms);
  dao_sb_free(&stPayload);
  dao_sb_free(&stBin);
  dao_sb_free(&stTermsFile);
  dao_sb_free(&stExpDst);
  dao_sb_free(&stBinOnly);
  dao_sb_free(&stEmpty);
  dao_sb_free(&stGenDao);
  dao_sb_free(&stBareTi);
  dao_sb_free(&stExt);
  return;
}

int main(int argc, char **argv)
{
  if ((3 == argc) && (0 == strcmp(argv[1], "--helper")))
  {
    if (0 == strcmp(argv[2], "echo"))
    {
      printf("dao_dm_ok\n");
      return 0;
    }
    if (0 == strcmp(argv[2], "exit7"))
    {
      fprintf(stderr, "helper_err\n");
      return 7;
    }
    if (0 == strcmp(argv[2], "sleep"))
    {
      dm_sleep(5000u);
      return 0;
    }
    return 2;
  }

  dao_mem_init();
  dao__tc_01_json();
  dao__tc_02_toml_config();
  dao__tc_03_vars();
  dao__tc_04_05_card_and_sections();
  dao__tc_06_07_08_gates();
  dao__tc_section_order_layers();
  dao__tc_09_oss();
  dao__tc_09b_oss_ti_skill();
  dao__tc_09c_oss_flow_lib_isolated();
  dao__tc_10_search();
  dao__tc_11_plat_and_hygiene((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_13_init_flow();
  dao__tc_14_uat_fixes((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_15_shi_public_subdir_check();
  dao__tc_16_pack_depth_gate();
  dao__tc_17_v021_core_features((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_18_audit_fixes((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_19_dao047_doctor_and_config((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_20_dao049_couple_and_doctor((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_21_dao050_check_g2();
  dao__tc_22_dao065_ti_roles_error();
  dao__tc_23_dao066_diff_fidelity((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_24_dao068_spawn_couple_fidelity((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_25_dao073_diff_num_context((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_26_dao088_check_all_flows((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_27_dao144_external_oss_check((argc > 0) ? argv[0] : "test_dao_core");
  dao__tc_12_slub_zero_leak();

  printf("test_dao_core: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
