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
  test_slub_zero_leak();

  printf("test_dao_size_rules: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
