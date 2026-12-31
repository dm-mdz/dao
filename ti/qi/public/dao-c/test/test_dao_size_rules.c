/**
 ******************************************************************************
 * @file    test_dao_size_rules.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-035 按层体积阈值、势卡去 Mermaid 正文、size_exempt 特例放行、
 *          次父链 48 KB 级联检测与防环单元测试（含 DM SLUB 0 泄漏核查）。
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

#define SIZE_CHECK(cond, msg)                                                                      \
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

static void sz__make_tmp_dir(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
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
  (void)dao_sb_appendf(pstOut, "%s/dao_sz_%s_%d_%u", acTmp, pcTag, (int)iPid, (unsigned)u32Rand);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static void sz__write_file(dm_in const char *pcBase, dm_in const char *pcRel,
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

/* 构造精确目标总字节数的标准 8 节卡片（允许附带可选 Mermaid 块） */
static void sz__build_exact_card(dm_out dao_sb_st *pstOut, dm_in const char *pcHeader,
                                 dm_in size_t uTargetTotalBytes, dm_in size_t uMermaidTargetBytes,
                                 dm_in bool_t bUnclosedMermaid)
{
  dao_sb_st stMerm;
  dao_sb_st stTail;
  size_t uFixed = 0u;
  size_t uPad = 0u;
  size_t uIdx = 0u;

  dao_sb_clear(pstOut);
  dao_sb_init(&stMerm);
  dao_sb_init(&stTail);

  if (uMermaidTargetBytes > 0u)
  {
    size_t uHeadLen = 0u;
    size_t uCloseLen = (DM_TRUE == bUnclosedMermaid) ? 0u : 4u; /* "```\n" */
    (void)dao_sb_append(&stMerm, "```mermaid\nflowchart LR\n");
    uHeadLen = stMerm.uLen;
    if (uMermaidTargetBytes > uHeadLen + uCloseLen)
    {
      size_t uFill = uMermaidTargetBytes - uHeadLen - uCloseLen;
      for (uIdx = 0u; uIdx < uFill; uIdx++)
      {
        (void)dao_sb_append_ch(&stMerm, (0u == ((uIdx + 1u) % 64u)) ? '\n' : 'm');
      }
      if ((uFill > 0u) && ('\n' != stMerm.pcData[stMerm.uLen - 1u]))
      {
        stMerm.pcData[stMerm.uLen - 1u] = '\n';
      }
    }
    if (DM_FALSE == bUnclosedMermaid)
    {
      (void)dao_sb_append(&stMerm, "```\n");
    }
  }

  (void)dao_sb_appendf(pstOut,
                       "---\n%s\n---\n# Card\n\n"
                       "## \xe5\x8e\x9f\xe5\x88\x99\n1. rule\n\n"
                       "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
                       "1. a\n2. b\n3. c\n\n"
                       "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nnone\n\n"
                       "## \xe5\x81\x9a\xe6\xb3\x95\n",
                       pcHeader);
  if (stMerm.uLen > 0u)
  {
    (void)dao_sb_append_n(pstOut, stMerm.pcData, stMerm.uLen);
  }
  (void)dao_sb_append(
      &stTail,
      "\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nok\n\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nwhy\n\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nwarn\n\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nsrc\n");

  uFixed = pstOut->uLen + stTail.uLen;
  if (uTargetTotalBytes > uFixed)
  {
    uPad = uTargetTotalBytes - uFixed;
    for (uIdx = 0u; uIdx < uPad; uIdx++)
    {
      (void)dao_sb_append_ch(pstOut, (0u == (uIdx % 64u)) ? '\n' : 'p');
    }
  }
  (void)dao_sb_append_n(pstOut, stTail.pcData, stTail.uLen);

  dao_sb_free(&stTail);
  dao_sb_free(&stMerm);
  return;
}

static bool_t sz__has_issue(dm_in const dao_check_report_st *pstRep, dm_in const char *pcCardId,
                            dm_in dao_level_et eLvl, dm_in const char *pcSubstr)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstRep->uLen; uIdx++)
  {
    const dao_issue_st *pstIt = &pstRep->pstItems[uIdx];
    if ((0 == strcmp(pstIt->pcCardId, pcCardId)) && (eLvl == pstIt->eLevel) &&
        ((NULL == pcSubstr) || (NULL != strstr(pstIt->pcMessage, pcSubstr))))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static size_t sz__count_card_level(dm_in const dao_check_report_st *pstRep,
                                   dm_in const char *pcCardId, dm_in dao_level_et eLvl)
{
  size_t uIdx = 0u;
  size_t uCnt = 0u;

  for (uIdx = 0u; uIdx < pstRep->uLen; uIdx++)
  {
    if ((0 == strcmp(pstRep->pstItems[uIdx].pcCardId, pcCardId)) &&
        (eLvl == pstRep->pstItems[uIdx].eLevel))
    {
      uCnt++;
    }
  }
  return uCnt;
}

/* ==========================================================================
 * 1. 配置默认值与 TOML 覆盖校验
 * ========================================================================== */

static void test_config_defaults_and_override(void)
{
  dao_config_st stCfg;
  dao_error_st stErr;

  dao_err_clear(&stErr);
  SIZE_CHECK(DAO_ERR_OK == dao_config_default(&stCfg), "cfg default ok");
  SIZE_CHECK(9216u == stCfg.stCards.uDaoWarnBytes, "default dao_warn_bytes == 9216");
  SIZE_CHECK(11264u == stCfg.stCards.uDaoSplitBytes, "default dao_split_bytes == 11264");
  SIZE_CHECK(11264u == stCfg.stCards.uFaWarnBytes, "default fa_warn_bytes == 11264");
  SIZE_CHECK(13312u == stCfg.stCards.uFaSplitBytes, "default fa_split_bytes == 13312");
  SIZE_CHECK(12288u == stCfg.stCards.uShuWarnBytes, "default shu_warn_bytes == 12288");
  SIZE_CHECK(14336u == stCfg.stCards.uShuSplitBytes, "default shu_split_bytes == 14336");
  SIZE_CHECK(14336u == stCfg.stCards.uQiWarnBytes, "default qi_warn_bytes == 14336");
  SIZE_CHECK(16384u == stCfg.stCards.uQiSplitBytes, "default qi_split_bytes == 16384");
  SIZE_CHECK(15360u == stCfg.stCards.uShiFlowWarnBytes, "default shi_flow_warn_bytes == 15360");
  SIZE_CHECK(18432u == stCfg.stCards.uShiFlowSplitBytes, "default shi_flow_split_bytes == 18432");
  SIZE_CHECK(10240u == stCfg.stCards.uShiFlowProseWarnBytes,
             "default shi_flow_prose_warn_bytes == 10240");
  SIZE_CHECK(10240u == stCfg.stCards.uShiPackWarnBytes, "default shi_pack_warn_bytes == 10240");
  SIZE_CHECK(12288u == stCfg.stCards.uShiPackSplitBytes, "default shi_pack_split_bytes == 12288");
  SIZE_CHECK(49152u == stCfg.stCards.uCascadeMaxBytes, "default cascade_max_bytes == 49152");
  dao_config_free(&stCfg);

  SIZE_CHECK(DAO_ERR_OK ==
                 dao_config_parse_text("[cards]\ndao_warn_bytes = 7000\nshi_flow_prose_warn_bytes "
                                       "= 9000\ncascade_max_bytes = 50000\n",
                                       &stCfg, &stErr),
             "cfg override parse ok");
  SIZE_CHECK(7000u == stCfg.stCards.uDaoWarnBytes, "override dao_warn_bytes");
  SIZE_CHECK(11264u == stCfg.stCards.uDaoSplitBytes, "non-overridden dao_split_bytes kept");
  SIZE_CHECK(9000u == stCfg.stCards.uShiFlowProseWarnBytes, "override shi_flow_prose_warn_bytes");
  SIZE_CHECK(50000u == stCfg.stCards.uCascadeMaxBytes, "override cascade_max_bytes");
  dao_config_free(&stCfg);
  return;
}

/* ==========================================================================
 * 2. 6 类按层单卡体积边界校验（道/法/术/器/势流程/势偏好包）
 * ========================================================================== */

static void test_six_layer_size_thresholds(void)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  sz__make_tmp_dir("layers", &stRoot);

  /* 道: 9K / 11K */
  sz__build_exact_card(
      &stTxt,
      "id: dao-sz-ok\nlayer: \xe9\x81\x93\ntitle: d1\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      9000u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/dao/public/dao-sz-ok.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: dao-sz-warn\nlayer: \xe9\x81\x93\ntitle: d2\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      9800u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/dao/public/dao-sz-warn.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: dao-sz-split\nlayer: \xe9\x81\x93\ntitle: d3\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      11600u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/dao/public/dao-sz-split.md", stTxt.pcData);

  /* 法: 11K / 13K */
  sz__build_exact_card(
      &stTxt,
      "id: fa-sz-ok\nlayer: \xe6\xb3\x95\ntitle: f1\nparent: [dao-sz-ok]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      11000u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/fa/public/fa-sz-ok.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: fa-sz-warn\nlayer: \xe6\xb3\x95\ntitle: f2\nparent: [dao-sz-ok]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      12000u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/fa/public/fa-sz-warn.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: fa-sz-split\nlayer: \xe6\xb3\x95\ntitle: f3\nparent: [dao-sz-ok]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      13600u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/fa/public/fa-sz-split.md", stTxt.pcData);

  /* 术: 12K / 14K */
  sz__build_exact_card(
      &stTxt,
      "id: shu-sz-ok\nlayer: \xe6\x9c\xaf\ntitle: s1\nparent: [fa-sz-ok]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      12000u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shu/public/shu-sz-ok.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: shu-sz-warn\nlayer: \xe6\x9c\xaf\ntitle: s2\nparent: [fa-sz-ok]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      13000u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shu/public/shu-sz-warn.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: shu-sz-split\nlayer: \xe6\x9c\xaf\ntitle: s3\nparent: [fa-sz-ok]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      14600u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shu/public/shu-sz-split.md", stTxt.pcData);

  /* 器: 14K / 16K (挂在 shu-sz-ok 下，总级联 9000+11000+12000+16600 = 48600 <= 49152) */
  sz__build_exact_card(
      &stTxt,
      "id: qi-sz-ok\nlayer: \xe5\x99\xa8\ntitle: q1\nparent: [shu-sz-ok]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      14000u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/qi/public/qi-sz-ok.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: qi-sz-warn\nlayer: \xe5\x99\xa8\ntitle: q2\nparent: [shu-sz-ok]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      15000u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/qi/public/qi-sz-warn.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: qi-sz-split\nlayer: \xe5\x99\xa8\ntitle: q3\nparent: [shu-sz-ok]\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      16600u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/qi/public/qi-sz-split.md", stTxt.pcData);

  /* 势·流程: 15K / 18K，去图与去 Frontmatter 纯正文 <= 10K */
  sz__build_exact_card(
      &stTxt,
      "id: shi-sz-flow-ok\nlayer: \xe5\x8a\xbf\ntitle: sf1\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      14500u, 5000u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shi/public/workflow/shi-sz-flow-ok.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: shi-sz-flow-warn\nlayer: \xe5\x8a\xbf\ntitle: sf2\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      16000u, 7000u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shi/public/workflow/shi-sz-flow-warn.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: shi-sz-flow-split\nlayer: \xe5\x8a\xbf\ntitle: sf3\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      19000u, 10500u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shi/public/workflow/shi-sz-flow-split.md", stTxt.pcData);

  /* 势·偏好包: 10K / 12K */
  sz__build_exact_card(
      &stTxt,
      "id: shi-sz-pack-ok\nlayer: \xe5\x8a\xbf\ntitle: sp1\nparent: [shi-sz-flow-ok]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      10000u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shi/public/pack/shi-sz-pack-ok.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: shi-sz-pack-warn\nlayer: \xe5\x8a\xbf\ntitle: sp2\nparent: [shi-sz-flow-ok]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      11000u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shi/public/pack/shi-sz-pack-warn.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: shi-sz-pack-split\nlayer: \xe5\x8a\xbf\ntitle: sp3\nparent: [shi-sz-flow-ok]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      12600u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shi/public/pack/shi-sz-pack-split.md", stTxt.pcData);

  dao_err_clear(&stErr);
  SIZE_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "layers lib load");
  SIZE_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "layers check ok");
  SIZE_CHECK(0u == stRep.uErrors, "layers 0 errors");

  SIZE_CHECK(0u == sz__count_card_level(&stRep, "dao-sz-ok", DAO_LVL_WARN), "dao 9.0KB green");
  SIZE_CHECK(sz__has_issue(&stRep, "dao-sz-warn", DAO_LVL_WARN, "exceeds dao warn_bytes"),
             "dao 9.8KB warn");
  SIZE_CHECK(sz__has_issue(&stRep, "dao-sz-split", DAO_LVL_WARN, "exceeds dao split_bytes"),
             "dao 11.6KB split");

  SIZE_CHECK(0u == sz__count_card_level(&stRep, "fa-sz-ok", DAO_LVL_WARN), "fa 11.0KB green");
  SIZE_CHECK(sz__has_issue(&stRep, "fa-sz-warn", DAO_LVL_WARN, "exceeds fa warn_bytes"),
             "fa 12KB warn");
  SIZE_CHECK(sz__has_issue(&stRep, "fa-sz-split", DAO_LVL_WARN, "exceeds fa split_bytes"),
             "fa 13.6KB split");

  SIZE_CHECK(0u == sz__count_card_level(&stRep, "shu-sz-ok", DAO_LVL_WARN), "shu 12KB green");
  SIZE_CHECK(sz__has_issue(&stRep, "shu-sz-warn", DAO_LVL_WARN, "exceeds shu warn_bytes"),
             "shu 13KB warn");
  SIZE_CHECK(sz__has_issue(&stRep, "shu-sz-split", DAO_LVL_WARN, "exceeds shu split_bytes"),
             "shu 14.6KB split");

  SIZE_CHECK(0u == sz__count_card_level(&stRep, "qi-sz-ok", DAO_LVL_WARN), "qi 14KB green");
  SIZE_CHECK(sz__has_issue(&stRep, "qi-sz-warn", DAO_LVL_WARN, "exceeds qi warn_bytes"),
             "qi 15KB warn");
  SIZE_CHECK(sz__has_issue(&stRep, "qi-sz-split", DAO_LVL_WARN, "exceeds qi split_bytes"),
             "qi 16.6KB split");

  SIZE_CHECK(0u == sz__count_card_level(&stRep, "shi-sz-flow-ok", DAO_LVL_WARN),
             "shi_flow 14.5KB (prose ~9.3KB) green");
  SIZE_CHECK(sz__has_issue(&stRep, "shi-sz-flow-warn", DAO_LVL_WARN, "exceeds shi_flow warn_bytes"),
             "shi_flow 16KB warn");
  SIZE_CHECK(1u == sz__count_card_level(&stRep, "shi-sz-flow-warn", DAO_LVL_WARN),
             "shi_flow 16KB (prose ~8.8KB) no prose warn");
  SIZE_CHECK(
      sz__has_issue(&stRep, "shi-sz-flow-split", DAO_LVL_WARN, "exceeds shi_flow split_bytes"),
      "shi_flow 19KB split");

  SIZE_CHECK(0u == sz__count_card_level(&stRep, "shi-sz-pack-ok", DAO_LVL_WARN),
             "shi_pack 10KB green");
  SIZE_CHECK(sz__has_issue(&stRep, "shi-sz-pack-warn", DAO_LVL_WARN, "exceeds shi_pack warn_bytes"),
             "shi_pack 11KB warn");
  SIZE_CHECK(
      sz__has_issue(&stRep, "shi-sz-pack-split", DAO_LVL_WARN, "exceeds shi_pack split_bytes"),
      "shi_pack 12.6KB split");

  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 3. 势·流程卡 Mermaid 去图正文校验（含 3KB 图正常 / 超正文 / 未闭合围栏防死循环）
 * ========================================================================== */

static void test_shi_flow_mermaid_prose(void)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  sz__make_tmp_dir("mermaid", &stRoot);

  /* 总 12 KB，Mermaid 3 KB -> 去图正文 9 KB <= 10 KB -> 0 告警 */
  sz__build_exact_card(
      &stTxt,
      "id: shi-m-ok\nlayer: \xe5\x8a\xbf\ntitle: m1\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      12288u, 3072u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shi/public/workflow/shi-m-ok.md", stTxt.pcData);

  /* 总 13.5 KB (<= 15 KB)，Mermaid 2.7 KB -> 扣 165B Frontmatter 后纯正文 ~10.6 KB > 10 KB -> 报纯正文超限 WARN */
  sz__build_exact_card(
      &stTxt,
      "id: shi-m-prose-over\nlayer: \xe5\x8a\xbf\ntitle: m2\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      13824u, 2765u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shi/public/workflow/shi-m-prose-over.md", stTxt.pcData);

  /* 未闭合 ```mermaid 围栏：不死循环、不越界，且不能借未闭合围栏逃避正文统计 */
  sz__build_exact_card(
      &stTxt,
      "id: shi-m-unclosed\nlayer: \xe5\x8a\xbf\ntitle: m3\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      12288u, 3072u, DM_TRUE);
  sz__write_file(stRoot.pcData, "yong/demo/shi/public/workflow/shi-m-unclosed.md", stTxt.pcData);

  /* DAO-105 回归：1.5 KB YAML Frontmatter + 9.5 KB 纯正文 + 2.5 KB Mermaid（总 13.5 KB <= 15 KB）
   * 旧逻辑误把 Frontmatter 计入正文（11.0 KB > 10 KB）误报 WARN，新逻辑剔除 Frontmatter 后纯正文 9.5 KB <= 10 KB -> 0 WARN */
  {
    dao_sb_st stBigHdr;
    size_t uPadIdx = 0u;
    dao_sb_init(&stBigHdr);
    (void)dao_sb_append(
        &stBigHdr,
        "id: shi-m-big-fm\nlayer: \xe5\x8a\xbf\ntitle: m4\nparent: []\nuse_when: u\nnot_when: n\n"
        "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
        "version: 1\nderived_from: ");
    for (uPadIdx = 0u; uPadIdx < 1380u; uPadIdx++)
    {
      (void)dao_sb_append_ch(&stBigHdr, 'f');
    }
    sz__build_exact_card(&stTxt, stBigHdr.pcData, 13824u, 2560u, DM_FALSE);
    sz__write_file(stRoot.pcData, "yong/demo/shi/public/workflow/shi-m-big-fm.md", stTxt.pcData);
    dao_sb_free(&stBigHdr);
  }

  dao_err_clear(&stErr);
  SIZE_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "mermaid lib load");
  SIZE_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "mermaid check ok");

  SIZE_CHECK(0u == sz__count_card_level(&stRep, "shi-m-ok", DAO_LVL_WARN),
             "12KB with 3KB mermaid (9KB prose) -> 0 warns");
  SIZE_CHECK(sz__has_issue(&stRep, "shi-m-prose-over", DAO_LVL_WARN, "shi_flow_prose_warn_bytes"),
             "13.5KB with ~10.6KB body prose -> prose warn");
  SIZE_CHECK(!sz__has_issue(&stRep, "shi-m-prose-over", DAO_LVL_WARN, "exceeds shi_flow warn_bytes"),
             "13.5KB does not trigger 15KB total warn");
  SIZE_CHECK(sz__has_issue(&stRep, "shi-m-unclosed", DAO_LVL_WARN, "shi_flow_prose_warn_bytes"),
             "unclosed mermaid fence does not exempt prose check");
  SIZE_CHECK(0u == sz__count_card_level(&stRep, "shi-m-big-fm", DAO_LVL_WARN),
             "1.5KB FM + 9.5KB body + 2.5KB mermaid -> 0 warns (FM excluded)");
  {
    const dao_card_st *pstBigFm = dao_lib_get(&stLib, "shi-m-big-fm");
    size_t uBigProse = (NULL != pstBigFm) ? dao_check_prose_bytes_excl_mermaid(pstBigFm) : 99999u;
    SIZE_CHECK((NULL != pstBigFm) && (uBigProse <= 10240u) && (uBigProse >= 9000u),
               "shi-m-big-fm pure body prose excl mermaid is ~9.5KB (<= 10240)");
  }

  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 4. size_exempt 特例放行、空串无效、不豁免 48KB 级联 + CLI 回显校验
 * ========================================================================== */

static void test_size_exempt_and_cli(dm_in const char *pcBin)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;
  const dao_card_st *pstCard = NULL;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  sz__make_tmp_dir("exempt", &stRoot);
  sz__write_file(stRoot.pcData, "ti/config.toml", "[guard]\nlocked = false\n");
  sz__write_file(stRoot.pcData, "yong/demo/config.toml", "[flow]\nname = \"demo\"\n");

  /* 道卡 16 KB + 非空 size_exempt -> 放行单卡告警 + 输出 INFO */
  sz__build_exact_card(
      &stTxt,
      "id: dao-ex-ok\nlayer: \xe9\x81\x93\ntitle: ex1\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n"
      "size_exempt: \"\xe7\x94\xa8\xe6\x88\xb7\xe7\xa1\xae\xe8\xae\xa4\xe7\x89\xb9\xe4\xbe\x8b"
      "\xef\xbc\x9a\xe4\xb8\x8d\xe5\x8f\xaf\xe6\x8b\x86\xe5\x88\x86\"",
      16384u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/dao/public/dao-ex-ok.md", stTxt.pcData);

  /* 法卡 15 KB + 空串 size_exempt: "" -> 无效，照常报 WARN 且无 INFO */
  sz__build_exact_card(
      &stTxt,
      "id: fa-ex-empty\nlayer: \xe6\xb3\x95\ntitle: ex2\nparent: [dao-ex-ok]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\nsize_exempt: \"\"",
      15360u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/fa/public/fa-ex-empty.md", stTxt.pcData);

  /* 术卡 15 KB + 纯空白 size_exempt: "   " -> 无效，照常报 WARN 且无 INFO */
  sz__build_exact_card(
      &stTxt,
      "id: shu-ex-spaces\nlayer: \xe6\x9c\xaf\ntitle: ex3\nparent: [fa-ex-empty]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\nsize_exempt: \"   \"",
      15360u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shu/public/shu-ex-spaces.md", stTxt.pcData);

  /* 器卡 16 KB + 非空 size_exempt -> 放行单卡告警，但 16+15+15+16 = 62 KB > 48 KB 仍报 ERROR！ */
  sz__build_exact_card(
      &stTxt,
      "id: qi-ex-cascade\nlayer: \xe5\x99\xa8\ntitle: ex4\nparent: [shu-ex-spaces]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\nsize_exempt: \"\xe7\x94\xa8\xe6\x88\xb7\xe7\xa1\xae\xe8\xae\xa4\xe7\x89\xb9"
      "\xe4\xbe\x8b\xef\xbc\x9a\xe4\xb8\x8d\xe5\x8f\xaf\xe6\x8b\x86\xe5\x88\x86\"",
      16384u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/qi/public/qi-ex-cascade.md", stTxt.pcData);

  dao_err_clear(&stErr);
  SIZE_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "exempt lib load");

  pstCard = dao_lib_get(&stLib, "fa-ex-empty");
  SIZE_CHECK((NULL != pstCard) && (NULL == pstCard->pcSizeExempt),
             "empty size_exempt parses as NULL");
  pstCard = dao_lib_get(&stLib, "shu-ex-spaces");
  SIZE_CHECK((NULL != pstCard) && (NULL == pstCard->pcSizeExempt),
             "whitespace-only size_exempt parses as NULL");
  pstCard = dao_lib_get(&stLib, "dao-ex-ok");
  SIZE_CHECK((NULL != pstCard) && (NULL != pstCard->pcSizeExempt),
             "non-empty size_exempt parsed");

  SIZE_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "exempt check ok");
  SIZE_CHECK(0u == sz__count_card_level(&stRep, "dao-ex-ok", DAO_LVL_WARN),
             "dao-ex-ok single-card warn suppressed");
  SIZE_CHECK(sz__has_issue(&stRep, "dao-ex-ok", DAO_LVL_INFO,
                           "size_exempt active (\xe7\x94\xa8\xe6\x88\xb7\xe7\xa1\xae\xe8\xae\xa4"
                           "\xe7\x89\xb9\xe4\xbe\x8b\xef\xbc\x9a\xe4\xb8\x8d\xe5\x8f\xaf\xe6\x8b"
                           "\x86\xe5\x88\x86)"),
             "dao-ex-ok transparent INFO emitted");
  SIZE_CHECK(sz__has_issue(&stRep, "fa-ex-empty", DAO_LVL_WARN, "exceeds fa split_bytes"),
             "empty size_exempt still warns");
  SIZE_CHECK(0u == sz__count_card_level(&stRep, "fa-ex-empty", DAO_LVL_INFO),
             "empty size_exempt emits 0 INFO");
  SIZE_CHECK(sz__has_issue(&stRep, "shu-ex-spaces", DAO_LVL_WARN, "exceeds shu split_bytes"),
             "spaces size_exempt still warns");
  SIZE_CHECK(0u == sz__count_card_level(&stRep, "qi-ex-cascade", DAO_LVL_WARN),
             "qi-ex-cascade single-card warn suppressed");
  SIZE_CHECK(sz__has_issue(&stRep, "qi-ex-cascade", DAO_LVL_INFO, "size_exempt active ("),
             "qi-ex-cascade INFO emitted");
  SIZE_CHECK(sz__has_issue(&stRep, "qi-ex-cascade", DAO_LVL_ERROR, "cascade_max_bytes"),
             "size_exempt NEVER exempts 48KB cascade ERROR");
  SIZE_CHECK(2u == stRep.uInfos, "exact 2 INFO entries");
  SIZE_CHECK(1u == stRep.uErrors, "exact 1 ERROR entry");
  SIZE_CHECK(2u == stRep.uWarns, "exact 2 WARN entries (empty/spaces only)");

  /* CLI 端到端校验 [INFO] 回显与 --prose-audit [EXEMPT] 标注 */
  if ((NULL != pcBin) && (DM_TRUE == dao_plat_path_is_file(pcBin)))
  {
    const char *apcChk[] = {pcBin, "--root", stRoot.pcData, "--flow", "demo", "check", NULL};
    const char *apcAud[] = {pcBin, "--root", stRoot.pcData, "--flow", "demo", "check",
                            "--prose-audit", NULL};
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stRes;

    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcChk;
    stCfg.u32TimeoutMs = 5000u;
    SIZE_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "CLI check runs");
    SIZE_CHECK(1 == stRes.i64ExitCode, "CLI check exits 1 due to cascade ERROR");
    SIZE_CHECK((NULL != stRes.stStdout.pcData) &&
                   (NULL != strstr(stRes.stStdout.pcData, "[INFO] dao-ex-ok: size_exempt active (")),
               "CLI check prints [INFO] size_exempt active");
    dao_spawn_res_free(&stRes);

    stCfg.ppcArgv = apcAud;
    SIZE_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "CLI --prose-audit runs");
    SIZE_CHECK(0 == stRes.i64ExitCode, "CLI --prose-audit exits 0");
    SIZE_CHECK((NULL != stRes.stStdout.pcData) &&
                   (NULL != strstr(stRes.stStdout.pcData, "[EXEMPT]")),
               "CLI --prose-audit prints [EXEMPT]");
    dao_spawn_res_free(&stRes);
  }

  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 5. 多父卡次父链 (parent[1]) 48KB 级联捕获与环状 parent 防死循环
 * ========================================================================== */

static void test_multiparent_cascade_and_cycle(void)
{
  dao_sb_st stRoot;
  dao_sb_st stTxt;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTxt);
  sz__make_tmp_dir("cascade", &stRoot);

  /* dao-root: 8 KB */
  sz__build_exact_card(
      &stTxt,
      "id: dao-c-root\nlayer: \xe9\x81\x93\ntitle: r\nparent: []\nuse_when: u\nnot_when: n\n"
      "problem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      8192u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/dao/public/dao-c-root.md", stTxt.pcData);

  /* fa-light (parent[0]): 5 KB */
  sz__build_exact_card(
      &stTxt,
      "id: fa-c-light\nlayer: \xe6\xb3\x95\ntitle: fl\nparent: [dao-c-root]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      5120u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/fa/public/fa-c-light.md", stTxt.pcData);

  /* fa-heavy (parent[1]): 16 KB */
  sz__build_exact_card(
      &stTxt,
      "id: fa-c-heavy\nlayer: \xe6\xb3\x95\ntitle: fh\nparent: [dao-c-root]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      16384u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/fa/public/fa-c-heavy.md", stTxt.pcData);

  /* shu-multi: 13 KB, parent: [fa-c-light, fa-c-heavy] */
  sz__build_exact_card(
      &stTxt,
      "id: shu-c-multi\nlayer: \xe6\x9c\xaf\ntitle: sm\nparent: [fa-c-light, fa-c-heavy]\n"
      "use_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a,b]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1",
      13312u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shu/public/shu-c-multi.md", stTxt.pcData);

  /* qi-sec-over: 13 KB -> 主链(fa-light) = 13+13+5+8 = 39 KB <= 48 KB，
   * 次父链(fa-heavy) = 13+13+16+8 = 50 KB > 48 KB -> 必须捕获 ERROR！ */
  sz__build_exact_card(
      &stTxt,
      "id: qi-c-sec-over\nlayer: \xe5\x99\xa8\ntitle: q1\nparent: [shu-c-multi]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      13312u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/qi/public/qi-c-sec-over.md", stTxt.pcData);

  /* qi-sec-ok: 10 KB -> 次父链 = 10+13+16+8 = 47 KB <= 48 KB -> 0 级联报错 */
  sz__build_exact_card(
      &stTxt,
      "id: qi-c-sec-ok\nlayer: \xe5\x99\xa8\ntitle: q2\nparent: [shu-c-multi]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      10240u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/qi/public/qi-c-sec-ok.md", stTxt.pcData);

  /* 环状 parent：shu-c-cyc-a <-> shu-c-cyc-b，qi-c-cyc 挂在 shu-c-cyc-a 上 -> 绝不死循环 */
  sz__build_exact_card(
      &stTxt,
      "id: shu-c-cyc-a\nlayer: \xe6\x9c\xaf\ntitle: ca\nparent: [shu-c-cyc-b]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      2048u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shu/public/shu-c-cyc-a.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: shu-c-cyc-b\nlayer: \xe6\x9c\xaf\ntitle: cb\nparent: [shu-c-cyc-a]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      2048u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/shu/public/shu-c-cyc-b.md", stTxt.pcData);

  sz__build_exact_card(
      &stTxt,
      "id: qi-c-cyc\nlayer: \xe5\x99\xa8\ntitle: qc\nparent: [shu-c-cyc-a, qi-c-cyc]\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1",
      2048u, 0u, DM_FALSE);
  sz__write_file(stRoot.pcData, "yong/demo/qi/public/qi-c-cyc.md", stTxt.pcData);

  dao_err_clear(&stErr);
  SIZE_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr), "cascade lib load");
  SIZE_CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep),
             "cascade + cycle check terminates cleanly");

  SIZE_CHECK(sz__has_issue(&stRep, "qi-c-sec-over", DAO_LVL_ERROR, "cascade_max_bytes"),
             "secondary parent[1] 50KB cascade caught as ERROR");
  SIZE_CHECK(!sz__has_issue(&stRep, "qi-c-sec-ok", DAO_LVL_ERROR, "cascade_max_bytes"),
             "secondary parent[1] 47KB cascade allowed");
  SIZE_CHECK(sz__has_issue(&stRep, "qi-c-cyc", DAO_LVL_ERROR, "parent cycle"),
             "cyclic parent detected without infinite loop");
  SIZE_CHECK(!sz__has_issue(&stRep, "qi-c-cyc", DAO_LVL_ERROR, "cascade_max_bytes"),
             "cyclic parent finite cascade sum does not overflow");

  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stTxt);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 6. --prose-audit 只读 [LONG_LINE=...] 诊断（跳过表格/围栏，0 改告警与退出码）
 * ========================================================================== */

static void test_prose_audit_long_line_cli(dm_in const char *pcBin)
{
  dao_sb_st stRoot;
  dao_sb_st stCard;
  size_t uI = 0u;

  if ((NULL == pcBin) || (DM_FALSE == dao_plat_path_is_file(pcBin)))
  {
    return;
  }

  dao_sb_init(&stRoot);
  dao_sb_init(&stCard);
  sz__make_tmp_dir("longline", &stRoot);
  sz__write_file(stRoot.pcData, "ti/config.toml", "[guard]\nlocked = false\n");
  sz__write_file(stRoot.pcData, "yong/demo/config.toml", "[flow]\nname = \"demo\"\n");

  /* 含 1 条 >900B 普通正文长行 + 1 条 >900B 表格行 + 1 条 >900B 围栏行 -> 仅统计普通正文行 (1) */
  (void)dao_sb_append(
      &stCard,
      "---\nid: dao-ll-hit\nlayer: \xe9\x81\x93\ntitle: ll1\nparent: []\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n# Card\n\n## \xe5\x8e\x9f\xe5\x88\x99\n1. ");
  for (uI = 0u; uI < 950u; uI++)
  {
    (void)dao_sb_append_ch(&stCard, 'a');
  }
  (void)dao_sb_append(&stCard, "\n\n| col |\n| --- |\n| ");
  for (uI = 0u; uI < 980u; uI++)
  {
    (void)dao_sb_append_ch(&stCard, 't');
  }
  (void)dao_sb_append(&stCard, " |\n\n```text\n");
  for (uI = 0u; uI < 990u; uI++)
  {
    (void)dao_sb_append_ch(&stCard, 'c');
  }
  (void)dao_sb_append(
      &stCard,
      "\n```\n\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nnone\n\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nok\n\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nok\n\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nwhy\n\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nwarn\n\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nsrc\n");
  sz__write_file(stRoot.pcData, "yong/demo/dao/public/dao-ll-hit.md", stCard.pcData);

  /* 仅含表格/围栏长行，无普通正文长行 -> 0 LONG_LINE */
  dao_sb_clear(&stCard);
  (void)dao_sb_append(
      &stCard,
      "---\nid: dao-ll-clean\nlayer: \xe9\x81\x93\ntitle: ll2\nparent: []\nuse_when: u\n"
      "not_when: n\nproblem_types: [p]\npreconditions: [a,b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n---\n# Card\n\n## \xe5\x8e\x9f\xe5\x88\x99\n1. short\n\n| col |\n| --- |\n| ");
  for (uI = 0u; uI < 960u; uI++)
  {
    (void)dao_sb_append_ch(&stCard, 't');
  }
  (void)dao_sb_append(&stCard, " |\n\n~~~\n");
  for (uI = 0u; uI < 960u; uI++)
  {
    (void)dao_sb_append_ch(&stCard, 'f');
  }
  (void)dao_sb_append(
      &stCard,
      "\n~~~\n\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nnone\n\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nok\n\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nok\n\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nwhy\n\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nwarn\n\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nsrc\n");
  sz__write_file(stRoot.pcData, "yong/demo/dao/public/dao-ll-clean.md", stCard.pcData);

  {
    const char *apcAud[] = {pcBin, "--root", stRoot.pcData, "--flow", "demo", "check",
                            "--prose-audit", NULL};
    const char *apcAudJson[] = {pcBin, "--root", stRoot.pcData, "--flow", "demo", "check",
                                "--prose-audit", "--json", NULL};
    const char *apcChk[] = {pcBin, "--root", stRoot.pcData, "--flow", "demo", "check", NULL};
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stRes;

    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.u32TimeoutMs = 5000u;

    stCfg.ppcArgv = apcAud;
    SIZE_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "CLI long-line --prose-audit runs");
    SIZE_CHECK(0 == stRes.i64ExitCode, "CLI long-line --prose-audit exits 0");
    SIZE_CHECK((NULL != stRes.stStdout.pcData) &&
                   (NULL != strstr(stRes.stStdout.pcData, "[LONG_LINE=1,max=953B]")),
               "CLI --prose-audit prints [LONG_LINE=1,max=953B] skipping table/fence");
    SIZE_CHECK((NULL != stRes.stStdout.pcData) &&
                   (NULL == strstr(stRes.stStdout.pcData, "dao-ll-clean")),
               "table/tilde-fence >900B card does not emit LONG_LINE");
    dao_spawn_res_free(&stRes);

    stCfg.ppcArgv = apcAudJson;
    SIZE_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes),
               "CLI long-line --prose-audit --json runs");
    SIZE_CHECK(0 == stRes.i64ExitCode, "CLI long-line --prose-audit --json exits 0");
    SIZE_CHECK((NULL != stRes.stStdout.pcData) &&
                   (NULL != strstr(stRes.stStdout.pcData, "\"long_lines_gt900\": 1")) &&
                   (NULL != strstr(stRes.stStdout.pcData, "\"max_line_bytes\": 953")),
               "CLI --prose-audit --json emits long_lines_gt900 & max_line_bytes");
    dao_spawn_res_free(&stRes);

    stCfg.ppcArgv = apcChk;
    SIZE_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "CLI normal check runs");
    SIZE_CHECK(0 == stRes.i64ExitCode, "CLI normal check exits 0");
    SIZE_CHECK((NULL != stRes.stStdout.pcData) &&
                   (NULL != strstr(stRes.stStdout.pcData, "errors=0 warns=0")),
               "long prose line adds 0 warns to dao check");
    dao_spawn_res_free(&stRes);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stCard);
  dao_sb_free(&stRoot);
  return;
}

static void test_slub_zero_leak(void)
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
  SIZE_CHECK(0u == u64Leaks, "SLUB zero leak across all DM tags");
  return;
}

static void sz__append_settled(dm_in const char *pcRoot, dm_in const char *pcId,
                               dm_in const char *pcRole, dm_in const char *pcQuote,
                               dm_in const char *pcContent, dm_in bool_t bRevoke)
{
  dao_sb_st stPath;
  dao_sb_st stLine;
  dao_sb_init(&stPath);
  dao_sb_init(&stLine);
  (void)dao_plat_path_join(&stPath, pcRoot, "ti/data/records/TESTHOST.jsonl");
  (void)dao_sb_appendf(
      &stLine,
      "{\"id\":\"E-%s\",\"ts\":1735550000000,\"device\":\"TESTHOST\","
      "\"actor\":{\"role\":\"%s\",\"name\":\"tester\",\"platform\":\"cli\",\"verified\":true},"
      "\"kind\":\"settled_recorded\",\"data\":{\"id\":\"%s\",\"content\":\"%s\",\"quote\":\"%s\","
      "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}}\n",
      pcId, pcRole, pcId, pcContent, pcQuote);
  if (DM_TRUE == bRevoke)
  {
    (void)dao_sb_appendf(
        &stLine,
        "{\"id\":\"E-%s-r\",\"ts\":1735550001000,\"device\":\"TESTHOST\","
        "\"actor\":{\"role\":\"\xe7\x94\xa8\xe6\x88\xb7\",\"name\":\"boss\",\"platform\":\"cli\"},"
        "\"kind\":\"settled_changed\",\"data\":{\"settled\":\"%s\",\"action\":\"\xe6\x92\xa4\xe5\x9b\x9e\",\"note\":\"revoked\"}}\n",
        pcId, pcId);
  }
  sz__write_file(pcRoot, "ti/data/records/TESTHOST.jsonl", stLine.pcData);
  dao_sb_free(&stLine);
  dao_sb_free(&stPath);
}

static void tc_dao189_major_gate(dm_in const char *pcBin)
{
  dao_sb_st stPol, stExp;
  dao_major_gate_opt_st stO;
  dao_major_gate_res_st stR;
  dao_error_st stE;

  dao_sb_init(&stPol);
  dao_sb_init(&stExp);
  sz__make_tmp_dir("mg_pol", &stPol);
  sz__make_tmp_dir("mg_exp", &stExp);
  sz__write_file(stPol.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  sz__write_file(stPol.pcData, "ti/qi/public/dao-c/CMakeLists.txt", "project(dao VERSION 0.2.1)\n");
  sz__write_file(stExp.pcData, "ti/config.toml", "[cards]\ncard_format = \"json\"\n");
  sz__write_file(stExp.pcData, "ti/qi/public/dao-c/CMakeLists.txt", "project(dao VERSION 0.2.1)\n");

  /* (1) v5->v5 same-major PASS */
  memset(&stO, 0, sizeof(stO)); dao_err_clear(&stE);
  stO.pcRepo = stPol.pcData; stO.pcPolicyRoot = stPol.pcData; stO.eMode = DAO_MAJOR_MODE_MERGE;
  stO.pcTargetBranch = "dao-v5"; stO.pcSourceBranch = "feat/v5-fix";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_TRUE == stR.bAllowed) && (DM_FALSE == stR.bCrossMajor),
             "DAO189-MG1 v5->v5 same-major allowed");

  /* (2) v6->v5 without approval BLOCK */
  stO.pcSourceBranch = "dao-v6";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed) &&
                 (0 == strcmp(stR.acErrorCode, "ERR_MAJOR_PROMOTION_UNAPPROVED")) && ('\0' != stR.acFixHint[0]),
             "DAO189-MG2 v6->v5 w/o approval blocked with fix_hint");

  /* (3) unrelated Boss S-* BLOCK */
  sz__append_settled(stPol.pcData, "S1230-100001-HOST", "\xe7\x94\xa8\xe6\x88\xb7", "\xe6\x99\xae\xe9\x80\x9a\xe7\xba\xa2\xe7\xba\xbf", "unrelated redline", DM_FALSE);
  stO.pcApprovalRef = "S1230-100001-HOST";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed),
             "DAO189-MG3 unrelated Boss S-* rejected");

  /* (4) revoked Boss S-* BLOCK */
  sz__append_settled(stPol.pcData, "S1230-100002-HOST", "\xe7\x94\xa8\xe6\x88\xb7", "\xe5\x90\x8c\xe6\x84\x8f\xe5\x88\x87\xe6\x8d\xa2", "MAJOR_PROMOTE_APPROVAL:v5->v6", DM_TRUE);
  stO.pcApprovalRef = "S1230-100002-HOST";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed),
             "DAO189-MG4 revoked S-* rejected");

  /* (5) AI-only / placeholder quote S-* BLOCK via dao_rework_boss_auth_ok */
  sz__append_settled(stPol.pcData, "S1230-100003-HOST", "\xe5\xb2\x97\xe4\xbd\x8d", "\xe8\x87\xaa\xe7\xad\xbe\xe6\x94\xbe\xe8\xa1\x8c", "MAJOR_PROMOTE_APPROVAL:v5->v6", DM_FALSE);
  stO.pcApprovalRef = "S1230-100003-HOST";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed),
             "DAO189-MG5 AI-only post S-* rejected by dao_rework_boss_auth_ok");

  /* (6) real Boss-signed S-* in primary policy-root PASS */
  sz__append_settled(stPol.pcData, "S1230-100004-HOST", "\xe7\x94\xa8\xe6\x88\xb7", "\xe6\x98\x8e\xe7\xa1\xae\xe6\x8b\x8d\xe6\x9d\xbf\xe5\x8d\x87\xe7\xba\xa7", "Boss ok: MAJOR_PROMOTE_APPROVAL:v5->v6.", DM_FALSE);
  stO.pcApprovalRef = "S1230-100004-HOST";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_TRUE == stR.bAllowed),
             "DAO189-MG6 Boss-signed S-* with exact bounded token passes");

  /* (6b)-(6d) P1-2 token boundary check: v5->v60, XMAJOR_..., v5->v6a MUST be rejected */
  sz__append_settled(stPol.pcData, "S1230-100006-HOST", "\xe7\x94\xa8\xe6\x88\xb7", "\xe6\x8b\x8d\xe6\x9d\xbf", "MAJOR_PROMOTE_APPROVAL:v5->v60", DM_FALSE);
  stO.pcApprovalRef = "S1230-100006-HOST";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed),
             "DAO189-MG6b suffix digit v5->v60 rejected by boundary check");
  sz__append_settled(stPol.pcData, "S1230-100007-HOST", "\xe7\x94\xa8\xe6\x88\xb7", "\xe6\x8b\x8d\xe6\x9d\xbf", "XMAJOR_PROMOTE_APPROVAL:v5->v6", DM_FALSE);
  stO.pcApprovalRef = "S1230-100007-HOST";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed),
             "DAO189-MG6c prefix char XMAJOR_PROMOTE_APPROVAL:v5->v6 rejected");
  sz__append_settled(stPol.pcData, "S1230-100008-HOST", "\xe7\x94\xa8\xe6\x88\xb7", "\xe6\x8b\x8d\xe6\x9d\xbf", "MAJOR_PROMOTE_APPROVAL:v5->v6a", DM_FALSE);
  stO.pcApprovalRef = "S1230-100008-HOST";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed),
             "DAO189-MG6d suffix alpha v5->v6a rejected by boundary check");
  if ((NULL != pcBin) && ('\0' != pcBin[0]))
  {
    const char *apcBad60[] = {pcBin, "major-gate-check", "--repo", stPol.pcData, "--policy-root", stPol.pcData,
                              "--mode", "merge", "--target-branch", "dao-v5", "--source-branch", "dao-v6",
                              "--boss-major-approval", "S1230-100006-HOST", "--json", NULL};
    dao_spawn_cfg_st stCfg; dao_spawn_res_st stRes;
    memset(&stCfg, 0, sizeof(stCfg)); stCfg.pcFile = pcBin; stCfg.ppcArgv = apcBad60; stCfg.u32TimeoutMs = 5000u;
    SIZE_CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (1 == stRes.i64ExitCode),
               "DAO189-MG6e CLI rejects v5->v60 approval token with exit=1");
    dao_spawn_res_free(&stRes);
  }

  /* (7) S-* ONLY in experimental worktree (not in policy-root) BLOCK */
  sz__append_settled(stExp.pcData, "S1230-100005-HOST", "\xe7\x94\xa8\xe6\x88\xb7", "\xe5\xae\x9e\xe9\xaa\x8c\xe4\xbb\x93\xe8\x87\xaa\xe5\x86\x99", "MAJOR_PROMOTE_APPROVAL:v5->v6", DM_FALSE);
  stO.pcRepo = stExp.pcData; stO.pcPolicyRoot = stPol.pcData; stO.pcApprovalRef = "S1230-100005-HOST";
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed),
             "DAO189-MG7 S-* only in experimental worktree rejected");

  /* (8) card_format=json on renamed branch BLOCK */
  stO.pcSourceBranch = "feat/innocent-squash"; stO.pcApprovalRef = NULL;
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed) && (stR.iSourceMajor >= 6),
             "DAO189-MG8 card_format=json detected on renamed branch");

  /* (9) CMakeLists.txt major bump BLOCK (including Line 1 cmake_minimum_required(VERSION 3.18)) */
  sz__write_file(stPol.pcData, "ti/qi/public/dao-c/CMakeLists.txt",
                 "cmake_minimum_required(VERSION 3.18)\nset(CMAKE_EXPORT_COMPILE_COMMANDS ON)\nproject(dao\n  VERSION 0.2.1\n  LANGUAGES C)\n");
  sz__write_file(stExp.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  sz__write_file(stExp.pcData, "ti/qi/public/dao-c/CMakeLists.txt",
                 "cmake_minimum_required(VERSION 3.18)\nset(CMAKE_EXPORT_COMPILE_COMMANDS ON)\nproject(dao\n  VERSION 1.0.0\n  LANGUAGES C)\n");
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed) &&
                 (DM_TRUE == stR.bCrossMajor) && (0 == strcmp(stR.acErrorCode, "ERR_MAJOR_PROMOTION_UNAPPROVED")),
             "DAO189-MG9 CMakeLists with cmake_minimum_required(VERSION 3.18) + project(dao VERSION 1.0.0) blocked");
  if ((NULL != pcBin) && ('\0' != pcBin[0]))
  {
    const char *apcCm[] = {pcBin, "major-gate-check", "--repo", stExp.pcData, "--policy-root", stPol.pcData,
                           "--mode", "merge", "--target-branch", "dao-v5", "--source-branch", "feat/innocent-squash", "--json", NULL};
    dao_spawn_cfg_st stCfg; dao_spawn_res_st stRes;
    memset(&stCfg, 0, sizeof(stCfg)); stCfg.pcFile = pcBin; stCfg.ppcArgv = apcCm; stCfg.u32TimeoutMs = 5000u;
    SIZE_CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (1 == stRes.i64ExitCode) &&
                   (NULL != stRes.stStdout.pcData) && (NULL != strstr(stRes.stStdout.pcData, "\"cross_major\":true")) &&
                   (NULL != strstr(stRes.stStdout.pcData, "ERR_MAJOR_PROMOTION_UNAPPROVED")),
               "DAO189-MG9b CLI detects project(dao VERSION 1.0.0) past cmake_minimum_required(VERSION 3.18) exit=1");
    dao_spawn_res_free(&stRes);
  }

  /* (10)-(11) install host-prod BLOCK vs isolated staging PASS */
  stO.eMode = DAO_MAJOR_MODE_INSTALL; stO.pcSourceBranch = "dao-v6"; stO.bTouchesHostProd = DM_TRUE;
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_FALSE == stR.bAllowed),
             "DAO189-MG10 install host-prod from dao-v6 blocked");
  stO.bTouchesHostProd = DM_FALSE;
  SIZE_CHECK((DAO_ERR_OK == dao_major_gate_check(&stO, &stR, &stE)) && (DM_TRUE == stR.bAllowed),
             "DAO189-MG11 install isolated non-host staging allowed");

  if ((NULL != pcBin) && ('\0' != pcBin[0]))
  {
    const char *apcCli[] = {pcBin, "major-gate-check", "--repo", stExp.pcData, "--policy-root", stPol.pcData,
                            "--mode", "install", "--source-branch", "dao-v6", "--host-prod", "--json", NULL};
    dao_spawn_cfg_st stCfg; dao_spawn_res_st stRes;
    memset(&stCfg, 0, sizeof(stCfg)); stCfg.pcFile = pcBin; stCfg.ppcArgv = apcCli; stCfg.u32TimeoutMs = 5000u;
    SIZE_CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (1 == stRes.i64ExitCode) &&
                   (NULL != stRes.stStdout.pcData) && (NULL != strstr(stRes.stStdout.pcData, "ERR_MAJOR_PROMOTION_UNAPPROVED")),
               "DAO189-MG CLI major-gate-check blocks exit=1 with JSON error_code");
    dao_spawn_res_free(&stRes);
  }
  (void)dm_fs_rm_rf(stExp.pcData); (void)dm_fs_rm_rf(stPol.pcData);
  dao_sb_free(&stExp); dao_sb_free(&stPol);
}

static void tc_dao189_prose_gate(dm_in const char *pcBin)
{
  dao_prose_opt_st stO; dao_prose_report_st stR; dao_error_st stE;
  dao_sb_st stRepo;
  memset(&stO, 0, sizeof(stO)); dao_err_clear(&stE);

  /* (1) clean plain Chinese PASS */
  const char *pcClean = "\xe6\x9c\xac\xe8\xbd\xae\xe5\xb7\xb2\xe5\xae\x8c\xe6\x88\x90\xe7\xbc\x96\xe8\xaf\x91\xe4\xb8\x8e 20 \xe9\xa1\xb9\xe6\xb5\x8b\xe8\xaf\x95\xe9\x80\x9a\xe8\xbf\x87\xe3\x80\x82";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcClean, strlen(pcClean), &stO, &stR, &stE)) && (0u == stR.uErrors) && (0u == stR.uWarns),
             "DAO189-PR1 clean plain Chinese passes");
  dao_prose_report_free(&stR);

  /* (2) false release + opaque jargon FAIL */
  const char *pcBad = "\xe5\xb1\x80\xe5\x9f\x9f\xe7\xbd\x91\xe9\xa2\x84\xe8\xa7\x88\xe4\xb8\x8a\xe7\xba\xbf\xef\xbc\x8c\xe5\xa2\x9e\xe9\x87\x8f\xe7\x83\xad\xe7\xbc\x93\xe5\xad\x98\xe6\x9b\xb4\xe6\x96\xb0\xef\xbc\x8c\xe5\xbe\xae\xe4\xbf\xae\xe4\xb8\x8e\xe5\xbe\xae\xe6\xb5\x81";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcBad, strlen(pcBad), &stO, &stR, &stE)) && (stR.uErrors >= 4u) &&
                 (0 == strcmp(stR.pstItems[0].acErrorCode, "JARGON_OR_AMBIGUOUS_REPORT")) && ('\0' != stR.pstItems[0].acFixHint[0]),
             "DAO189-PR2 false release & opaque jargon blocked with fix_hint");
  dao_prose_report_free(&stR);

  /* (3) release-context exempts 已上线 */
  const char *pcRel = "\xe6\x9c\xac\xe7\x89\x88\xe5\xb7\xb2\xe4\xb8\x8a\xe7\xba\xbf\xe3\x80\x82";
  stO.bReleaseContext = DM_TRUE;
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcRel, strlen(pcRel), &stO, &stR, &stE)) && (0u == stR.uErrors),
             "DAO189-PR3 --release-context allows real release wording");
  dao_prose_report_free(&stR);
  stO.bReleaseContext = DM_FALSE;

  /* (4) negation window skips 严禁说已上线 / 反例：微修 */
  const char *pcNeg = "\xe4\xb8\xa5\xe7\xa6\x81\xe8\xaf\xb4\xe5\xb7\xb2\xe4\xb8\x8a\xe7\xba\xbf\xe3\x80\x82\xe5\x8f\x8d\xe4\xbe\x8b\xef\xbc\x9a\xe5\xbe\xae\xe4\xbf\xae";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcNeg, strlen(pcNeg), &stO, &stR, &stE)) && (0u == stR.uErrors),
             "DAO189-PR4 negation/counterexample window exempts prohibition examples");
  dao_prose_report_free(&stR);

  /* (5) code fence & inline backticks masked */
  const char *pcCode = "```\n\xe5\xbe\xae\xe4\xbf\xae \xe5\xb7\xb2\xe4\xb8\x8a\xe7\xba\xbf\n```\n`\xe5\xa2\x9e\xe9\x87\x8f\xe7\x83\xad\xe7\xbc\x93\xe5\xad\x98\xe6\x9b\xb4\xe6\x96\xb0`";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcCode, strlen(pcCode), &stO, &stR, &stE)) && (0u == stR.uErrors),
             "DAO189-PR5 fenced and inline code spans masked");
  dao_prose_report_free(&stR);

  /* (6) BOT_TELEGRAPHIC skipped */
  const char *pcBot = "[BOT_TELEGRAPHIC]\nstatus=READY task=#13038 L2a U4-R3 FT-6";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcBot, strlen(pcBot), &stO, &stR, &stE)) && (DM_TRUE == stR.bSkippedBotWire) && (0u == stR.uErrors),
             "DAO189-PR6 BOT_TELEGRAPHIC wire skipped");
  dao_prose_report_free(&stR);

  /* (7)-(8) acronym wall vs glossed */
  const char *pcWall = "L2a + U4-R3 + FT-6 \xe5\x85\xa8\xe9\x80\x9a\xe8\xbf\x87";
  stO.bStrict = DM_TRUE;
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcWall, strlen(pcWall), &stO, &stR, &stE)) && (stR.uErrors >= 1u),
             "DAO189-PR7 unexplained acronym wall caught under --strict");
  dao_prose_report_free(&stR);
  const char *pcGl = "L2a\xef\xbc\x88\xe4\xba\xa7\xe5\x90\x8e\xe4\xb8\x80\xe8\x87\xb4\xe5\xae\xa1\xe6\xa0\xb8\xef\xbc\x89\xe4\xb8\x8e FT-6\xef\xbc\x88\xe7\xac\xac\xe5\x85\xad\xe9\xa1\xb9\xef\xbc\x89\xe9\x80\x9a\xe8\xbf\x87";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcGl, strlen(pcGl), &stO, &stR, &stE)) && (0u == stR.uErrors) && (0u == stR.uWarns),
             "DAO189-PR8 glossed acronyms pass");
  dao_prose_report_free(&stR);

  /* (9) ambiguous claims */
  const char *pcAmb = "\xe5\x9f\xba\xe6\x9c\xac\xe5\xae\x8c\xe6\x88\x90\xef\xbc\x8c\xe5\xa4\xa7\xe6\xa6\x82\xe6\xb2\xa1\xe9\x97\xae\xe9\xa2\x98";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcAmb, strlen(pcAmb), &stO, &stR, &stE)) && (stR.uErrors >= 2u),
             "DAO189-PR9 ambiguous claims caught under --strict");
  dao_prose_report_free(&stR);

  /* (10)-(11) template mode: live repo 0 FP + injected jargon caught */
  stO.eMode = DAO_PROSE_MODE_TEMPLATE;
  const char *pcBadTpl = "# Tpl\n\xe5\xa2\x9e\xe9\x87\x8f\xe7\x83\xad\xe7\xbc\x93\xe5\xad\x98\xe6\x9b\xb4\xe6\x96\xb0\n";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcBadTpl, strlen(pcBadTpl), &stO, &stR, &stE)) && (stR.uErrors >= 1u),
             "DAO189-PR11 template mode catches injected opaque jargon");
  dao_prose_report_free(&stR);

  dao_sb_init(&stRepo);
  {
    char acRepoEnv[1024];
    if (DM_OK == dao_plat_getenv("DAO_TEST_REPO_ROOT", acRepoEnv, sizeof(acRepoEnv)))
    {
      (void)dao_sb_append(&stRepo, acRepoEnv);
    }
    else
    {
      (void)dao_find_repo_root(NULL, &stRepo);
    }
  }
  if ((NULL != pcBin) && ('\0' != pcBin[0]) && (stRepo.uLen > 0u))
  {
    const char *apcT[] = {pcBin, "--root", stRepo.pcData, "check-prose", "--templates", "--strict", "--json", NULL};
    dao_spawn_cfg_st stCfg; dao_spawn_res_st stRes;
    memset(&stCfg, 0, sizeof(stCfg)); stCfg.pcFile = pcBin; stCfg.ppcArgv = apcT; stCfg.u32TimeoutMs = 5000u;
    SIZE_CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
               "DAO189-PR10 live dao-v5 templates pass check-prose --templates --strict with 0 FP");
    dao_spawn_res_free(&stRes);
  }
  dao_sb_free(&stRepo);
}

static void tc_dao189_preflight(dm_in const char *pcBin)
{
  dao_sb_st stRoot, stOut, stRec;
  dao_preflight_opt_st stO;
  dao_error_st stE;
  dao_json_st *pstA = NULL;
  bool_t bRdy = DM_FALSE;
  char *pcBefore = NULL, *pcAfter = NULL;
  size_t uLB = 0u, uLA = 0u;
  (void)pcBin;

  dao_sb_init(&stRoot); dao_sb_init(&stOut); dao_sb_init(&stRec);
  sz__make_tmp_dir("pf_u2", &stRoot);
  sz__write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");
  sz__write_file(stRoot.pcData, "ti/dao/public/dao-ti-01.md",
                 "---\nid: dao-ti-01\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: d1\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  sz__write_file(stRoot.pcData, "ti/dao/public/dao-ti-02.md",
                 "---\nid: dao-ti-02\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: d2\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  sz__write_file(stRoot.pcData, "ti/fa/public/fa-ti-revise.md",
                 "---\nid: fa-ti-revise\nlayer: \xe6\xb3\x95\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: fr\nparent: [dao-ti-02]\nuse_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\ngates: [G-blind-review-evidence]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  sz__write_file(stRoot.pcData, "ti/shu/public/shu-ti-handoff.md",
                 "---\nid: shu-ti-handoff\nlayer: \xe6\x9c\xaf\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: sh\nparent: [fa-ti-revise]\nuse_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  sz__write_file(stRoot.pcData, "ti/qi/public/qi-ti-dao-engine.md",
                 "---\nid: qi-ti-dao-engine\nlayer: \xe5\x99\xa8\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: qe\nparent: [shu-ti-handoff]\nuse_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  sz__write_file(stRoot.pcData, "deliverable.txt", "ok\n");
  sz__write_file(
      stRoot.pcData, "ti/data/records/TESTHOST.jsonl",
      "{\"id\":\"E1\",\"ts\":1735550000000,\"device\":\"TESTHOST\",\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"dev\"},\"kind\":\"task_started\",\"task\":\"T-COD\",\"data\":{\"episode\":\"DAO-189\",\"subtask\":\"s\",\"goal\":\"g\",\"stage\":\"U2\",\"work_class\":\"coding\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"domain\":\"\xe4\xbd\x93\"}}\n"
      "{\"id\":\"E2\",\"ts\":1735550001000,\"device\":\"TESTHOST\",\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"dev\"},\"kind\":\"selected\",\"task\":\"T-COD\",\"data\":{\"layer\":\"\xe6\xb3\x95\",\"how\":\"\xe9\x80\x89\xe5\xae\x9a\",\"card\":\"fa-ti-revise\",\"version\":1}}\n"
      "{\"id\":\"E3\",\"ts\":1735550002000,\"device\":\"TESTHOST\",\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"ro\"},\"kind\":\"task_started\",\"task\":\"T-RO\",\"data\":{\"episode\":\"DAO-189\",\"subtask\":\"r\",\"goal\":\"g\",\"stage\":\"U2\",\"work_class\":\"readonly\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"domain\":\"\xe4\xbd\x93\"}}\n");

  (void)dao_plat_path_join(&stRec, stRoot.pcData, "ti/data/records/TESTHOST.jsonl");
  (void)dm_fs_read_file(stRec.pcData, 0u, &pcBefore, &uLB);

  /* (1)-(3) All 5 blockers reported in ONE <600B JSON, 0 refused events written */
  pstA = dao_json_new_obj(); dao_jset_str(pstA, "outputs", "nonexistent.bin");
  memset(&stO, 0, sizeof(stO)); dao_err_clear(&stE);
  stO.pcRoot = stRoot.pcData; stO.pcTaskId = "T-COD"; stO.pcTier = "L3"; stO.pcDoubles = "mock"; stO.pstArgs = pstA;
  SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stO, &stOut, &bRdy, &stE)) && (DM_FALSE == bRdy) &&
                 (stOut.uLen < 600u) && (NULL != strstr(stOut.pcData, "\"G-blind-review-evidence\"")) &&
                 (NULL != strstr(stOut.pcData, "\"tier_ok\":false")) &&
                 (NULL != strstr(stOut.pcData, "\"missing_outputs\":[\"nonexistent.bin\"]")) &&
                 (NULL != strstr(stOut.pcData, "\"missing_neg_proof\":true")) &&
                 (NULL != strstr(stOut.pcData, "\"fix_hint\":")),
             "DAO189-PF1 all 5 blockers reported in single <600B JSON with fix_hint");
  dao_json_free(pstA);
  (void)dm_fs_read_file(stRec.pcData, 0u, &pcAfter, &uLA);
  SIZE_CHECK((uLB == uLA) && (NULL != pcBefore) && (NULL != pcAfter) && (0 == memcmp(pcBefore, pcAfter, uLB)),
             "DAO189-PF2 preflight writes 0 bytes and 0 refused events");
  if (NULL != pcBefore) dm_free(pcBefore);
  if (NULL != pcAfter) dm_free(pcAfter);

  /* (4) coding task with neg_proof + valid gate/checklist/output -> ready:true */
  pstA = dao_json_new_obj();
  dao_jset_str(pstA, "outputs", "deliverable.txt");
  dao_jset_str(pstA, "evidence.G-blind-review-evidence", "R1230-001 invalid input rejected exit=0");
  stO.pcTier = "L2"; stO.pcDoubles = "none"; stO.bQuick = DM_TRUE; stO.pcNegProof = "invalid config fail-closed"; stO.pstArgs = pstA;
  dao_sb_clear(&stOut); dao_err_clear(&stE);
  SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stO, &stOut, &bRdy, &stE)) && (DM_TRUE == bRdy) &&
                 (NULL != strstr(stOut.pcData, "\"missing_neg_proof\":false")),
             "DAO189-PF4 coding task with neg_proof + valid gates -> ready=true");
  dao_json_free(pstA);

  /* (5) readonly task skips neg_proof requirement */
  memset(&stO, 0, sizeof(stO)); dao_sb_clear(&stOut); dao_err_clear(&stE);
  stO.pcRoot = stRoot.pcData; stO.pcTaskId = "T-RO"; stO.bQuick = DM_TRUE;
  SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stO, &stOut, &bRdy, &stE)) && (DM_TRUE == bRdy) &&
                 (NULL != strstr(stOut.pcData, "\"missing_neg_proof\":false")),
             "DAO189-PF5 readonly task skips neg_proof requirement");

  /* (6) --cards parent closure */
  memset(&stO, 0, sizeof(stO)); dao_sb_clear(&stOut); dao_err_clear(&stE);
  stO.pcRoot = stRoot.pcData; stO.pcCardsCsv = "dao-ti-01,fa-ti-revise,qi-ti-dao-engine";
  SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stO, &stOut, &bRdy, &stE)) && (DM_FALSE == bRdy) &&
                 (NULL != strstr(stOut.pcData, "\"dao-ti-02\"")) &&
                 (NULL != strstr(stOut.pcData, "\"shu-ti-handoff\"")) &&
                 (NULL != strstr(stOut.pcData, "\"suggested_chain\"")) &&
                 (NULL != strstr(stOut.pcData, "\"fix_hint\"")),
             "DAO189-PF6 --cards reports missing_parents + suggested_chain + fix_hint");

  /* (7)-(9) strict_no_waive enforcement: reject L1+quick, reject waive.<gate>, accept L3+doubles=none+evidence & --flags */
  sz__write_file(stRoot.pcData, "ti/config.toml",
                 "[cards]\nwarn_bytes = 10240\n[gate]\nstrict_no_waive = [\"G-blind-review-evidence\"]\n");
  pstA = dao_json_new_obj();
  dao_jset_str(pstA, "evidence.G-blind-review-evidence", "R1230-001 invalid input rejected exit=0");
  memset(&stO, 0, sizeof(stO)); dao_sb_clear(&stOut); dao_err_clear(&stE);
  stO.pcRoot = stRoot.pcData; stO.pcTaskId = "T-COD"; stO.pcTier = "L1"; stO.pcDoubles = "none"; stO.bQuick = DM_TRUE; stO.pstArgs = pstA;
  SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stO, &stOut, &bRdy, &stE)) && (DM_FALSE == bRdy) &&
                 (NULL != strstr(stOut.pcData, "\"tier_ok\":false")) && (NULL != strstr(stOut.pcData, "Strict gate task")),
             "DAO189-PF7 strict_no_waive rejects L1+quick with ready=false & actionable fix_hint");
  dao_json_free(pstA);

  pstA = dao_json_new_obj();
  dao_jset_str(pstA, "waive.G-blind-review-evidence", "unilateral waive attempt");
  memset(&stO, 0, sizeof(stO)); dao_sb_clear(&stOut); dao_err_clear(&stE);
  stO.pcRoot = stRoot.pcData; stO.pcTaskId = "T-COD"; stO.pcTier = "L3"; stO.pcDoubles = "none"; stO.bQuick = DM_TRUE;
  stO.pcNegProof = "invalid input rejected"; stO.pstArgs = pstA;
  SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stO, &stOut, &bRdy, &stE)) && (DM_FALSE == bRdy) &&
                 (NULL != strstr(stOut.pcData, "\"G-blind-review-evidence\"")) &&
                 (NULL != strstr(stOut.pcData, "cannot be waived unilaterally")),
             "DAO189-PF8 strict_no_waive rejects waive.<gate> with ready=false & actionable fix_hint");
  dao_json_free(pstA);

  if ((NULL != pcBin) && ('\0' != pcBin[0]))
  {
    dao_spawn_cfg_st stCfg; dao_spawn_res_st stRes;
    const char *apcL1[] = {pcBin, "--root", stRoot.pcData, "preflight", "--task", "T-COD", "--tier", "L1", "--doubles", "none", "--quick",
                           "evidence.G-blind-review-evidence=R1230-001 invalid input rejected", NULL};
    const char *apcWv[] = {pcBin, "--root", stRoot.pcData, "preflight", "--task", "T-COD", "--tier", "L3", "--doubles", "none", "--quick",
                           "waive.G-blind-review-evidence=skip", "--neg-proof", "invalid input rejected", NULL};
    const char *apcOk[] = {pcBin, "--root", stRoot.pcData, "preflight", "--task", "T-COD", "--tier", "L3", "--doubles", "none", "--quick",
                           "evidence.G-blind-review-evidence=R1230-001 invalid input rejected", NULL};
    memset(&stCfg, 0, sizeof(stCfg)); stCfg.pcFile = pcBin; stCfg.u32TimeoutMs = 5000u;

    stCfg.ppcArgv = apcL1;
    SIZE_CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (1 == stRes.i64ExitCode) &&
                   (NULL != stRes.stStdout.pcData) && (NULL != strstr(stRes.stStdout.pcData, "\"ready\":false")) &&
                   (NULL != strstr(stRes.stStdout.pcData, "\"tier_ok\":false")),
               "DAO189-PF9a CLI --task/--tier/--doubles/--quick rejects strict-gate L1+quick exit=1");
    dao_spawn_res_free(&stRes);

    stCfg.ppcArgv = apcWv;
    SIZE_CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (1 == stRes.i64ExitCode) &&
                   (NULL != stRes.stStdout.pcData) && (NULL != strstr(stRes.stStdout.pcData, "\"ready\":false")) &&
                   (NULL != strstr(stRes.stStdout.pcData, "cannot be waived unilaterally")),
               "DAO189-PF9b CLI rejects strict-gate waive.<gate> exit=1");
    dao_spawn_res_free(&stRes);

    stCfg.ppcArgv = apcOk;
    SIZE_CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode) &&
                   (NULL != stRes.stStdout.pcData) && (NULL != strstr(stRes.stStdout.pcData, "\"ready\":true")),
               "DAO189-PF9c CLI --task/--tier/--doubles/--quick passes strict-gate L3+doubles=none+evidence exit=0");
    dao_spawn_res_free(&stRes);
  }

  /* (10) P1-3 hard <600B wire cap with 4 long 120-char paths & 4 missing absolute paths (valid JSON) */
  {
    dao_json_st *pstArr = dao_json_new_arr(), *pstParsed = NULL;
    pstA = dao_json_new_obj();
    (void)dao_json_arr_push(pstArr, dao_json_new_str("very/deep/nested/directory/structure/alpha/beta/gamma/delta/epsilon/zeta/eta/theta/iota/kappa/lambda/deliverable_alpha_001.bin"));
    (void)dao_json_arr_push(pstArr, dao_json_new_str("very/deep/nested/directory/structure/alpha/beta/gamma/delta/epsilon/zeta/eta/theta/iota/kappa/lambda/deliverable_bravo_002.bin"));
    (void)dao_json_arr_push(pstArr, dao_json_new_str("very/deep/nested/directory/structure/alpha/beta/gamma/delta/epsilon/zeta/eta/theta/iota/kappa/lambda/deliverable_charlie_003.bin"));
    (void)dao_json_arr_push(pstArr, dao_json_new_str("very/deep/nested/directory/structure/alpha/beta/gamma/delta/epsilon/zeta/eta/theta/iota/kappa/lambda/deliverable_delta_004.bin"));
    (void)dao_json_obj_set(pstA, "outputs", pstArr);
    memset(&stO, 0, sizeof(stO)); dao_sb_clear(&stOut); dao_err_clear(&stE);
    stO.pcRoot = stRoot.pcData; stO.pcTaskId = "T-COD"; stO.pcTier = "L1"; stO.pcDoubles = "mock"; stO.pstArgs = pstA;
    SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stO, &stOut, &bRdy, &stE)) && (DM_FALSE == bRdy) &&
                   (stOut.uLen < 600u) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstParsed, &stE)) && (NULL != pstParsed),
               "DAO189-PF10a 4x120B missing relative paths compacted strictly <600B valid JSON");
    if (NULL != pstParsed) { dao_json_free(pstParsed); pstParsed = NULL; }
    dao_json_free(pstA);

    pstArr = dao_json_new_arr(); pstA = dao_json_new_obj();
    (void)dao_json_arr_push(pstArr, dao_json_new_str("/nonexistent_pf_abs_root_01/workspace_dir_01/nested_subdir/artifacts/output_file_one.exe"));
    (void)dao_json_arr_push(pstArr, dao_json_new_str("/nonexistent_pf_abs_root_02/workspace_dir_02/nested_subdir/artifacts/output_file_two.exe"));
    (void)dao_json_arr_push(pstArr, dao_json_new_str("/nonexistent_pf_abs_root_03/workspace_dir_03/nested_subdir/artifacts/output_file_three.exe"));
    (void)dao_json_arr_push(pstArr, dao_json_new_str("\\\\nonexistent_pf_abs_root_04\\workspace_dir_04\\nested_subdir\\artifacts\\output_file_four.exe"));
    (void)dao_json_arr_push(pstArr, dao_json_new_str("\\\\nonexistent_pf_abs_root_05\\workspace_dir_05\\nested_subdir\\artifacts\\output_file_five.exe"));
    (void)dao_json_obj_set(pstA, "outputs", pstArr);
    memset(&stO, 0, sizeof(stO)); dao_sb_clear(&stOut); dao_err_clear(&stE);
    stO.pcRoot = stRoot.pcData; stO.pcTaskId = "T-COD"; stO.pcTier = "L1"; stO.pcDoubles = "mock"; stO.pstArgs = pstA;
    SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stO, &stOut, &bRdy, &stE)) && (DM_FALSE == bRdy) &&
                   (stOut.uLen < 600u) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstParsed, &stE)) && (NULL != pstParsed),
               "DAO189-PF10b 5 missing absolute Win paths compacted strictly <600B valid JSON");
    if (NULL != pstParsed) { dao_json_free(pstParsed); pstParsed = NULL; }
    dao_json_free(pstA);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRec); dao_sb_free(&stOut); dao_sb_free(&stRoot);
}

static dao_err_code_et sz__dao_call(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstAct,
                                    dm_in const char *pcTool, dm_in const char *pcArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao_call_req_st stReq;
  dao_sb_st stOut;
  dao_err_code_et eRc = DAO_ERR_OK;
  *ppstOut = NULL;
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = pstAct;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = pcArgs;
  dao_sb_init(&stOut);
  eRc = dao_call(&stReq, &stOut, pstErr);
  if ((DAO_ERR_OK == eRc) && (stOut.uLen > 0u))
  {
    dao_error_st stPE;
    dao_err_clear(&stPE);
    (void)dao_json_parse(stOut.pcData, ppstOut, &stPE);
  }
  dao_sb_free(&stOut);
  return eRc;
}

static size_t sz__upf_wire_len(dm_in const dao_json_st *pstResp, dm_out dao_sb_st *pstSer)
{
  const dao_json_st *pstU = (NULL != pstResp) ? dao_json_obj_get(pstResp, "upfront_self_check") : NULL;
  dao_sb_clear(pstSer);
  if (NULL == pstU) return 0u;
  (void)dao_json_serialize(pstU, DM_FALSE, pstSer);
  return pstSer->uLen;
}

static void tc_dao190_batch_prose(void)
{
  dao_prose_opt_st stO;
  dao_prose_report_st stR;
  dao_error_st stE;
  memset(&stO, 0, sizeof(stO));
  dao_err_clear(&stE);

  /* (1) deprecated scheduling jargon 批次 / 第X批 flagged in report mode */
  const char *pcBad = "\xe6\x9c\xac\xe6\x89\xb9\xe6\xac\xa1\xe5\xb7\xb2\xe5\xae\x8c\xe6\x88\x90\xef\xbc\x8c\xe7\xac\xac""2\xe6\x89\xb9\xe6\x98\x8e\xe5\xa4\xa9\xe5\x8f\x91\xe8\xbd\xa6\xef\xbc\x8c\xe7\xac\xac\xe4\xb8\x89\xe6\x89\xb9\xe5\xbe\x85\xe5\xae\x9a";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcBad, strlen(pcBad), &stO, &stR, &stE)) && (stR.uErrors >= 3u) &&
                 (0 == strcmp(stR.pstItems[0].acRuleId, "PROSE_DEPRECATED_BATCH_TERM")),
             "DAO190-BP1 check-prose flags 批次 / 第2批 / 第三批 as ERROR");
  dao_prose_report_free(&stR);

  /* (2) 批量 and batch-draft MUST NOT false-positive */
  const char *pcOk = "\xe6\x89\xb9\xe9\x87\x8f\xe5\xa4\x84\xe7\x90\x86\xe4\xb8\x8e dao batch-draft \xe6\xad\xa3\xe5\xb8\xb8\xe9\x80\x9a\xe8\xbf\x87\xe3\x80\x82";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcOk, strlen(pcOk), &stO, &stR, &stE)) && (0u == stR.uErrors) && (0u == stR.uWarns),
             "DAO190-BP2 批量 and batch-draft pass with 0 FP");
  dao_prose_report_free(&stR);

  /* (3) negation window exempts prohibition examples */
  const char *pcNeg = "\xe4\xb8\xa5\xe7\xa6\x81\xe8\xaf\xb4\xe6\x89\xb9\xe6\xac\xa1\xe6\x88\x96\xe7\xac\xac""2\xe6\x89\xb9\xe3\x80\x82";
  SIZE_CHECK((DAO_ERR_OK == dao_prose_gate_scan(pcNeg, strlen(pcNeg), &stO, &stR, &stE)) && (0u == stR.uErrors),
             "DAO190-BP3 negation window exempts 严禁说批次或第2批");
  dao_prose_report_free(&stR);
}

static void sz__dao190_seed_upfront_repo(dm_in const char *pcRoot)
{
  sz__write_file(pcRoot, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n[gate]\nstrict_no_waive = [\"G-no-stub\"]\n");
  sz__write_file(pcRoot, "ti/dao/public/dao-t1.md",
                 "---\nid: dao-t1\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: d1\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  sz__write_file(pcRoot, "ti/fa/public/fa-t1.md",
                 "---\nid: fa-t1\nlayer: \xe6\xb3\x95\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: f1\nparent: [dao-t1]\nuse_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\ngates: [G-no-stub, G-soft-check]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  sz__write_file(pcRoot, "ti/shu/public/shu-t1.md",
                 "---\nid: shu-t1\nlayer: \xe6\x9c\xaf\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: s1\nparent: [fa-t1]\nuse_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  sz__write_file(pcRoot, "ti/qi/public/qi-t1.md",
                 "---\nid: qi-t1\nlayer: \xe5\x99\xa8\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: q1\nparent: [shu-t1]\nuse_when: u\nnot_when: n\nproblem_types: [p]\npreconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n");
  sz__write_file(pcRoot, "out.txt", "ok\n");
}

static void tc_dao190_upfront_injection_part1(dm_in const char *pcRoot)
{
  dao_ctx_st *pstCtx = NULL;
  dao_json_st *pstOut = NULL;
  dao_error_st stE;
  dao_sb_st stSer, stArgs;
  dao_actor_st stDev;
  char acT1[64];

  memset(&stDev, 0, sizeof(stDev));
  stDev.eRole = DAO_ROLE_POST; stDev.pcName = "dev1"; stDev.pcPlatform = "cli";
  dao_sb_init(&stSer); dao_sb_init(&stArgs); dao_err_clear(&stE);
  acT1[0] = '\0';
  SIZE_CHECK((DAO_ERR_OK == dao_ctx_open(pcRoot, "ti", &pstCtx, &stE)) && (NULL != pstCtx), "DAO190-V2 open ctx");

  /* (1) Fresh start-task emits upfront_self_check <=500B */
  SIZE_CHECK(DAO_ERR_OK == sz__dao_call(pstCtx, &stDev, "dao_start_task",
      "{\"episode\":\"DAO-190\",\"subtask\":\"s1\",\"goal\":\"upfront fresh start test\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"scale\":\"small\",\"brief_design\":\"brief design note here\"}",
      &pstOut, &stE), "DAO190-V2-1 fresh start-task succeeds");
  {
    size_t uW = sz__upf_wire_len(pstOut, &stSer);
    const char *pcTid = (NULL != pstOut) ? dao_st_jstr(pstOut, "task") : NULL;
    if (NULL != pcTid) (void)snprintf(acT1, sizeof(acT1), "%s", pcTid);
    SIZE_CHECK((uW > 0u) && (uW <= DAO_UPFRONT_MAX_BYTES) && (NULL != strstr(stSer.pcData, "\"required_gates\":[]")) &&
                   (NULL != strstr(stSer.pcData, "\"tier_rule\":")) && (NULL != strstr(stSer.pcData, "Self-converge")),
               "DAO190-V2-1 fresh start-task emits upfront_self_check <=500B");
  }
  dao_json_free(pstOut); pstOut = NULL;

  /* (2) select-chain populates strict_gates, required_gates, checklists, strict tier_rule <=500B */
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-t1\",\"fa-t1\",\"shu-t1\",\"qi-t1\"]}", acT1);
  SIZE_CHECK(DAO_ERR_OK == sz__dao_call(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, &pstOut, &stE),
             "DAO190-V2-2 select-chain succeeds");
  {
    size_t uW = sz__upf_wire_len(pstOut, &stSer);
    SIZE_CHECK((uW > 0u) && (uW <= DAO_UPFRONT_MAX_BYTES) && (NULL != strstr(stSer.pcData, "\"G-no-stub\"")) &&
                   (NULL != strstr(stSer.pcData, "\"strict_gates\":[\"G-no-stub\"]")) &&
                   (NULL != strstr(stSer.pcData, "\"quick_eligible\":true")) &&
                   (NULL != strstr(stSer.pcData, "L3|L3-live")),
               "DAO190-V2-2 select-chain emits strict_gates + tier_rule <=500B");
  }
  dao_json_free(pstOut); pstOut = NULL;

  /* (6) Negative safety-net proof: dao_eng_finish STILL blocks GATE_EVIDENCE_MISSING & FINISH_TIER_MISMATCH */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"out.txt\"]}", acT1);
  dao_err_clear(&stE);
  SIZE_CHECK((DAO_ERR_GATE == sz__dao_call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stE)) &&
                 (NULL != strstr(stE.acMessage, "GATE_EVIDENCE_MISSING")),
             "DAO190-V2-6a safety-net finish still rejects GATE_EVIDENCE_MISSING");
  dao_json_free(pstOut); pstOut = NULL;

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
      "{\"task\":\"%s\",\"quick\":true,\"tier\":\"L1\",\"doubles\":\"none\",\"outputs\":[\"out.txt\"],"
      "\"evidence.G-no-stub\":\"real ctest 20/20 invalid rejected\",\"evidence.G-soft-check\":\"checked ok\"}", acT1);
  dao_err_clear(&stE);
  SIZE_CHECK((DAO_ERR_GATE == sz__dao_call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stE)) &&
                 (NULL != strstr(stE.acMessage, "FINISH_TIER_MISMATCH")),
             "DAO190-V2-6b safety-net finish still rejects FINISH_TIER_MISMATCH on L1+quick");
  dao_json_free(pstOut); pstOut = NULL;

  /* (3) rework_of start-task populates strict_gates immediately <=500B */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
      "{\"task\":\"%s\",\"quick\":true,\"tier\":\"L3\",\"doubles\":\"none\",\"outputs\":[\"out.txt\"],"
      "\"evidence.G-no-stub\":\"real ctest 20/20 invalid rejected\",\"evidence.G-soft-check\":\"checked ok\"}", acT1);
  (void)sz__dao_call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stE);
  dao_json_free(pstOut); pstOut = NULL;

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
      "{\"episode\":\"DAO-190\",\"subtask\":\"s1\",\"goal\":\"rework\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\","
      "\"stage\":\"S4\",\"scale\":\"small\",\"brief_design\":\"rework design note\",\"rework_of\":\"%s\"}", acT1);
  SIZE_CHECK(DAO_ERR_OK == sz__dao_call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stE),
             "DAO190-V2-3 rework_of start-task succeeds");
  {
    size_t uW = sz__upf_wire_len(pstOut, &stSer);
    SIZE_CHECK((uW > 0u) && (uW <= DAO_UPFRONT_MAX_BYTES) &&
                   (NULL != strstr(stSer.pcData, "\"strict_gates\":[\"G-no-stub\"]")),
               "DAO190-V2-3 rework_of start-task populates strict_gates at start-time <=500B");
  }
  dao_json_free(pstOut); pstOut = NULL;

  /* (4) Read-only work_class emits read-only audit reminder */
  {
    dao_actor_st stQa;
    memset(&stQa, 0, sizeof(stQa));
    stQa.eRole = DAO_ROLE_QC; stQa.pcName = "qa1"; stQa.pcPlatform = "cli";
    SIZE_CHECK(DAO_ERR_OK == sz__dao_call(pstCtx, &stQa, "dao_start_task",
        "{\"episode\":\"DAO-190\",\"subtask\":\"ro\",\"goal\":\"readonly audit check\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U4\",\"work_class\":\"readonly\",\"scale\":\"small\",\"brief_design\":\"readonly audit note\"}",
        &pstOut, &stE), "DAO190-V2-4 readonly start-task succeeds");
  }
  {
    size_t uW = sz__upf_wire_len(pstOut, &stSer);
    SIZE_CHECK((uW > 0u) && (uW <= DAO_UPFRONT_MAX_BYTES) && (NULL != strstr(stSer.pcData, "Read-only audit")),
               "DAO190-V2-4 readonly task emits Read-only audit reminder <=500B");
  }
  dao_json_free(pstOut); pstOut = NULL;
  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs); dao_sb_free(&stSer);
}

static void tc_dao190_upfront_worst_case(void)
{
  dao_sb_st stRoot, stSer;
  dao_config_st stCfg; dao_lib_st stLib; dao_call_ctx_st stC; dao_task_st stT;
  dao_sv_st stSel; dao_json_st *pstOut = NULL; dao_error_st stE;
  dao_actor_st stDev;
  dao_sb_init(&stRoot); dao_sb_init(&stSer); dao_sv_init(&stSel);
  memset(&stCfg, 0, sizeof(stCfg)); memset(&stLib, 0, sizeof(stLib));
  memset(&stC, 0, sizeof(stC)); memset(&stT, 0, sizeof(stT)); memset(&stDev, 0, sizeof(stDev));
  sz__make_tmp_dir("upf_wc", &stRoot);
  sz__write_file(stRoot.pcData, "ti/config.toml",
      "[cards]\nwarn_bytes = 10240\n[gate]\nstrict_no_waive = [\"G-long-strict-gate-01\",\"G-long-strict-gate-02\",\"G-long-strict-gate-03\",\"G-long-strict-gate-04\",\"G-long-strict-gate-05\",\"G-long-strict-gate-06\"]\n");
  for (int i = 0; i < 8; i++) {
    char acPath[96], acBody[512], acId[32];
    (void)snprintf(acId, sizeof(acId), "fa-heavy-card-%02d", i);
    (void)snprintf(acPath, sizeof(acPath), "ti/fa/public/%s.md", acId);
    (void)snprintf(acBody, sizeof(acBody),
        "---\nid: %s\nlayer: \xe6\xb3\x95\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: h%d\nparent: []\nuse_when: u\nnot_when: n\n"
        "problem_types: [p]\npreconditions: [a, b]\ngates: [G-long-strict-gate-01, G-long-strict-gate-02, G-long-strict-gate-03, G-long-strict-gate-04, G-long-strict-gate-05, G-long-strict-gate-06, G-extra-%02d]\n"
        "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. a\n2. b\n3. c\n", acId, i, i);
    sz__write_file(stRoot.pcData, acPath, acBody);
    (void)dao_sv_push(&stSel, acId);
  }
  dao_err_clear(&stE);
  (void)dao_config_load(stRoot.pcData, "ti", &stCfg, &stE);
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stE);
  stDev.eRole = DAO_ROLE_POST; stDev.pcName = "dev1";
  stC.pstCfg = &stCfg; stC.pstLib = &stLib; stC.pstActor = &stDev;
  stT.eKind = DAO_TASK_FIXED; stT.pcStage = "S4";
  pstOut = dao_json_new_obj();
  dao_upfront_attach_select_hint(&stC, &stT, &stSel, pstOut);
  {
    size_t uW = sz__upf_wire_len(pstOut, &stSer);
    dao_json_st *pstP = NULL;
    dao_err_clear(&stE);
    SIZE_CHECK((uW > 0u) && (uW <= DAO_UPFRONT_MAX_BYTES) && (DAO_ERR_OK == dao_json_parse(stSer.pcData, &pstP, &stE)) && (NULL != pstP),
               "DAO190-V2-5 worst-case 8-card x 7-gate chain compacted strictly <=500B valid JSON");
    dao_json_free(pstP);
  }
  dao_json_free(pstOut); dao_lib_free(&stLib); dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sv_free(&stSel); dao_sb_free(&stSer); dao_sb_free(&stRoot);
}

static void sz__dao190_write_refusals(dm_in const char *pcRoot, dm_in size_t uCount, dm_in int64 i64Ts)
{
  dao_sb_st stJ;
  dao_sb_init(&stJ);
  (void)dao_sb_append(&stJ,
      "{\"id\":\"E0\",\"ts\":1735550000000,\"device\":\"HOST\",\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"dev\"},"
      "\"kind\":\"task_started\",\"task\":\"T-COL\",\"data\":{\"episode\":\"DAO-190\",\"subtask\":\"s\",\"goal\":\"g\","
      "\"stage\":\"S4\",\"work_class\":\"coding\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"domain\":\"\xe4\xbd\x93\"}}\n");
  for (size_t uI = 0u; uI < uCount; uI++) {
    (void)dao_sb_appendf(&stJ,
        "{\"id\":\"R%zu\",\"ts\":%lld,\"device\":\"HOST\",\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"dev\"},"
        "\"kind\":\"refused\",\"data\":{\"tool\":\"dao_finish\",\"code\":\"DAO_ERR_GATE\",\"message\":\"GATE_EVIDENCE_MISSING: missing evidence.G-no-stub\"}}\n",
        uI, (long long)i64Ts);
  }
  sz__write_file(pcRoot, "ti/data/records/HOST.jsonl", stJ.pcData);
  dao_sb_free(&stJ);
}

static void tc_dao190_collision_alert(void)
{
  dao_sb_st stRoot, stSer, stPf, stRec;
  dao_ctx_st *pstCtx = NULL; dao_json_st *pstOut = NULL; dao_error_st stE;
  dao_actor_st stDir; dao_preflight_opt_st stPO;
  int64 i64Now = dao_plat_now_ms();
  bool_t bRdy = DM_FALSE;
  char *pcB = NULL, *pcA = NULL; size_t uLB = 0u, uLA = 0u;

  memset(&stDir, 0, sizeof(stDir));
  stDir.eRole = DAO_ROLE_DIRECTOR; stDir.pcName = "dir"; stDir.pcPlatform = "cli";
  dao_sb_init(&stRoot); dao_sb_init(&stSer); dao_sb_init(&stPf); dao_sb_init(&stRec);
  sz__make_tmp_dir("col_v3", &stRoot);
  sz__dao190_seed_upfront_repo(stRoot.pcData);

  /* (1) 9 refusals in window -> triggered:false, no alert, clean preflight <600B */
  sz__dao190_write_refusals(stRoot.pcData, 9u, i64Now - 1000);
  dao_err_clear(&stE);
  (void)dao_ctx_open(stRoot.pcData, "ti", &pstCtx, &stE);
  SIZE_CHECK(DAO_ERR_OK == sz__dao_call(pstCtx, &stDir, "dao_report", "{\"kind\":\"delivery_brief\"}", &pstOut, &stE),
             "DAO190-V3-1 delivery_brief runs on 9 refusals");
  (void)dao_json_serialize(pstOut, DM_FALSE, &stSer);
  SIZE_CHECK((NULL != strstr(stSer.pcData, "\"triggered\":false")) && (NULL == strstr(stSer.pcData, "UPSTREAM_CONVERGENCE_ALERT")),
             "DAO190-V3-1 9 refusals < threshold 10 -> triggered=false & 0 alerts");
  dao_json_free(pstOut); pstOut = NULL; dao_ctx_free(pstCtx); pstCtx = NULL;

  memset(&stPO, 0, sizeof(stPO)); dao_sb_clear(&stPf); dao_err_clear(&stE);
  stPO.pcRoot = stRoot.pcData; stPO.pcTaskId = "T-COL"; stPO.pcNegProof = "invalid rejected";
  SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stPO, &stPf, &bRdy, &stE)) && (stPf.uLen < 600u) &&
                 (NULL == strstr(stPf.pcData, "UPSTREAM_CONVERGENCE_ALERT")),
             "DAO190-V3-5a clean preflight (<10 refusals) omits gate_collisions & stays <600B");

  /* (2) 10 refusals in window -> triggered:true in delivery_brief, alerts, markdown, ledger & preflight; 0 ledger writes */
  sz__dao190_write_refusals(stRoot.pcData, 10u, i64Now - 1000);
  (void)dao_plat_path_join(&stRec, stRoot.pcData, "ti/data/records/HOST.jsonl");
  (void)dm_fs_read_file(stRec.pcData, 0u, &pcB, &uLB);
  dao_err_clear(&stE);
  (void)dao_ctx_open(stRoot.pcData, "ti", &pstCtx, &stE);
  SIZE_CHECK(DAO_ERR_OK == sz__dao_call(pstCtx, &stDir, "dao_report", "{\"kind\":\"delivery_brief\"}", &pstOut, &stE),
             "DAO190-V3-2 delivery_brief runs on 10 refusals");
  dao_sb_clear(&stSer); (void)dao_json_serialize(pstOut, DM_FALSE, &stSer);
  {
    const char *pcMd = (NULL != pstOut) ? dao_st_jstr(pstOut, "markdown") : NULL;
    SIZE_CHECK((NULL != strstr(stSer.pcData, "\"triggered\":true")) &&
                   (NULL != strstr(stSer.pcData, "\"UPSTREAM_CONVERGENCE_ALERT\"")) &&
                   (NULL != strstr(stSer.pcData, "\"GATE_EVIDENCE_MISSING\"")) &&
                   (NULL != strstr(stSer.pcData, "\"count\":10")) &&
                   (NULL != strstr(stSer.pcData, "NEVER_loosen_gate")) &&
                   (NULL != pcMd) && (NULL != strstr(pcMd, "UPSTREAM_CONVERGENCE_ALERT: top=GATE_EVIDENCE_MISSING(10)")),
               "DAO190-V3-2 10 refusals triggers UPSTREAM_CONVERGENCE_ALERT in alerts, gate_collisions & markdown");
  }
  dao_json_free(pstOut); pstOut = NULL;

  SIZE_CHECK(DAO_ERR_OK == sz__dao_call(pstCtx, &stDir, "dao_report", "{\"kind\":\"\xe6\x80\xbb\xe8\xb4\xa6\",\"episode\":\"DAO-190\"}", &pstOut, &stE),
             "DAO190-V3-4 ledger report runs on 10 refusals");
  dao_sb_clear(&stSer); (void)dao_json_serialize(pstOut, DM_FALSE, &stSer);
  SIZE_CHECK((NULL != strstr(stSer.pcData, "\"triggered\":true")) && (NULL != strstr(stSer.pcData, "UPSTREAM_CONVERGENCE_ALERT")),
             "DAO190-V3-4 ledger (总账) attaches triggered gate_collisions");
  dao_json_free(pstOut); pstOut = NULL; dao_ctx_free(pstCtx); pstCtx = NULL;

  dao_sb_clear(&stPf); dao_err_clear(&stE);
  SIZE_CHECK((DAO_ERR_OK == dao_preflight_eval(&stPO, &stPf, &bRdy, &stE)) &&
                 (NULL != strstr(stPf.pcData, "\"gate_collisions\":")) &&
                 (NULL != strstr(stPf.pcData, "UPSTREAM_CONVERGENCE_ALERT")),
             "DAO190-V3-5b preflight surfaces gate_collisions + UPSTREAM_CONVERGENCE_ALERT when >=10");
  (void)dm_fs_read_file(stRec.pcData, 0u, &pcA, &uLA);
  SIZE_CHECK((uLB == uLA) && (NULL != pcB) && (NULL != pcA) && (0 == memcmp(pcB, pcA, uLB)),
             "DAO190-V3-6 report and preflight perform 0 ledger writes");
  if (NULL != pcB) dm_free(pcB);
  if (NULL != pcA) dm_free(pcA);

  /* (3) 12 refusals older than 168h window -> ignored (triggered:false) */
  sz__dao190_write_refusals(stRoot.pcData, 12u, i64Now - ((int64)200 * 3600 * 1000));
  dao_err_clear(&stE);
  (void)dao_ctx_open(stRoot.pcData, "ti", &pstCtx, &stE);
  SIZE_CHECK(DAO_ERR_OK == sz__dao_call(pstCtx, &stDir, "dao_report", "{\"kind\":\"delivery_brief\"}", &pstOut, &stE),
             "DAO190-V3-3 delivery_brief runs on 12 stale (>168h) refusals");
  dao_sb_clear(&stSer); (void)dao_json_serialize(pstOut, DM_FALSE, &stSer);
  SIZE_CHECK((NULL != strstr(stSer.pcData, "\"triggered\":false")) && (NULL != strstr(stSer.pcData, "\"total_refusals_in_window\":0")),
             "DAO190-V3-3 12 refusals older than 168h window ignored");
  dao_json_free(pstOut); pstOut = NULL; dao_ctx_free(pstCtx);

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRec); dao_sb_free(&stPf); dao_sb_free(&stSer); dao_sb_free(&stRoot);
}

static void tc_dao190_upfront_injection(void)
{
  dao_sb_st stRoot;
  dao_sb_init(&stRoot);
  sz__make_tmp_dir("upf_v2", &stRoot);
  sz__dao190_seed_upfront_repo(stRoot.pcData);
  tc_dao190_upfront_injection_part1(stRoot.pcData);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  tc_dao190_upfront_worst_case();
}

int main(void)
{
  char acBin[1024];
  const char *pcBin = NULL;

  dao_mem_init();
  acBin[0] = '\0';
  if (DM_OK == dao_plat_getenv("DAO_TEST_BIN_PATH", acBin, sizeof(acBin)))
  {
    pcBin = acBin;
  }

  test_config_defaults_and_override();
  test_six_layer_size_thresholds();
  test_shi_flow_mermaid_prose();
  test_size_exempt_and_cli(pcBin);
  test_multiparent_cascade_and_cycle();
  test_prose_audit_long_line_cli(pcBin);
  tc_dao189_major_gate(pcBin);
  tc_dao189_prose_gate(pcBin);
  tc_dao189_preflight(pcBin);
  tc_dao190_batch_prose();
  tc_dao190_upfront_injection();
  tc_dao190_collision_alert();
  test_slub_zero_leak();

  printf("test_dao_size_rules: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
