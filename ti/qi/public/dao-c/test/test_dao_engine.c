/**
 ******************************************************************************
 * @file    test_dao_engine.c
 * @author  dao
 * @version 0.2.0
 * @brief   W2 Stage B1 引擎冒烟测试：dao_call 调度、39 工具表、权限矩阵、
 *          Bucket A 10 项门禁核心红绿路径、dao_write 组事务回滚与 repair=true、
 *          以及 DM SLUB 全 Tag 0 泄漏核验。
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

static void dao__make_tmp_path(dm_in const char *pcPrefix, dm_out dao_sb_st *pstOut)
{
  char acTmp[512];
  size_t uSz = sizeof(acTmp);

  dao_sb_init(pstOut);
  if (0 != dm_os_tmpdir(acTmp, &uSz))
  {
    (void)snprintf(acTmp, sizeof(acTmp), ".");
  }
  dao_path_norm_slashes(acTmp);
  (void)dao_sb_appendf(pstOut, "%s/%s_%lld", acTmp, pcPrefix, (long long)dao_plat_now_ms());
  return;
}

static void dao__write_str_file(dm_in const char *pcPath, dm_in const char *pcText)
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

static dao_err_code_et dao__call_tool(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstAct,
                                      dm_in const char *pcTool, dm_in const char *pcArgs,
                                      dm_out dao_sb_st *pstOut, dm_out dao_error_st *pstErr)
{
  dao_call_req_st stReq;

  dao_sb_clear(pstOut);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = pstAct;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = pcArgs;
  return dao_call(&stReq, pstOut, pstErr);
}

static void dao__extract_str_field(dm_in const char *pcJson, dm_in const char *pcKey,
                                   dm_out char *pcOut, dm_in size_t uOutSz)
{
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;

  if ((NULL == pcOut) || (0u == uOutSz))
  {
    return;
  }
  pcOut[0] = '\0';
  if ((NULL != pcJson) && (DAO_ERR_OK == dao_json_parse(pcJson, &pstJ, &stErr)))
  {
    const dao_json_st *pstV = dao_json_obj_get(pstJ, pcKey);
    if ((NULL != pstV) && (DAO_JSON_STR == pstV->eType))
    {
      (void)snprintf(pcOut, uOutSz, "%s", pstV->u.pcStr);
    }
    dao_json_free(pstJ);
  }
  return;
}

static void dao__setup_fixture_repo(dm_in const char *pcRoot)
{
  dao_sb_st stP;
  const char *pcCfg = "[storage]\ngit_commit = false\n\n"
                      "[problems]\nbottom_line = [\"版权\", \"敏感\"]\n\n"
                      "[gate]\nepisode_pattern = \"^[a-z0-9-]+-[0-9]{3}$\"\n"
                      "lock_points = [\"S5\"]\nmax_rework_rounds = 2\n\n"
                      "[gate.required_cards]\nS6 = [\"qi-render\"]\n";
  const char *pcDao =
      "---\nid: dao-root\nlayer: 道\ntitle: 总原则\nparent: []\nuses: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [质量]\n"
      "preconditions:\n  - 明确目标\n  - 明确受众\nlifecycle: 在用\nversion: 1\n---\n"
      "# 总原则\n\n## 原则\n\n稳。\n\n## 执行清单\n\n1. 对齐目标\n2. 检查边界\n3. 输出记录\n";
  const char *pcFa = "---\nid: fa-plan\nlayer: 法\ntitle: 制作法\nparent: [dao-root]\nuses: []\n"
                     "use_when: 制作\nnot_when: 无\nproblem_types: [流程]\n"
                     "preconditions:\n  - 有方案\n  - 有素材\nlifecycle: 在用\nversion: 1\n---\n"
                     "# 制作法\n\n## 原则\n\n清晰。\n\n## 执行清单\n\n1. 拆步\n2. 核对\n3. 归档\n";
  const char *pcShu =
      "---\nid: shu-cut\nlayer: 术\nmode: 固定\ntitle: 剪辑术\nparent: [fa-plan]\nuses: []\n"
      "use_when: 剪辑\nnot_when: 无\nproblem_types: [节奏]\n"
      "preconditions:\n  - 已有素材\n  - 已有字幕\nlifecycle: 在用\nversion: 1\n---\n"
      "# 剪辑术\n\n## 原则\n\n紧凑。\n\n## 执行清单\n\n1. 切镜头\n2. 对齐音频\n3. 导片\n";
  const char *pcQi =
      "---\nid: qi-render\nlayer: 器\nmode: 固定\ntitle: 渲染器\nparent: [shu-cut]\nuses: []\n"
      "use_when: 导出渲染\nnot_when: 无\nproblem_types: [渲染]\n"
      "preconditions:\n  - 工程就绪\n  - 磁盘充足\nlifecycle: 在用\nversion: 1\n---\n"
      "# 渲染器\n\n## 原则\n\n无损。\n\n## 执行清单\n\n1. 设码率\n2. 导出\n3. 校验\n";

  dao_sb_init(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", pcRoot);
  dao__write_str_file(stP.pcData, pcCfg);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/dao/public/dao-root.md", pcRoot);
  dao__write_str_file(stP.pcData, pcDao);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/fa/public/fa-plan.md", pcRoot);
  dao__write_str_file(stP.pcData, pcFa);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/shu/public/shu-cut.md", pcRoot);
  dao__write_str_file(stP.pcData, pcShu);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/qi/public/qi-render.md", pcRoot);
  dao__write_str_file(stP.pcData, pcQi);
  dao_sb_free(&stP);
  return;
}

static void dao__test_tools_and_permissions(dm_io dao_ctx_st *pstCtx)
{
  dao_actor_st stPost;
  dao_actor_st stDir;
  dao_actor_st stUserUnv;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  CHECK(44u == dao_tools_count(DM_FALSE), "exact 44 active tools");
  CHECK(45u == dao_tools_count(DM_TRUE), "45 tools including frozen dao_present");
  CHECK(NULL != dao_tools_find("dao_present"), "dao_present kept as frozen compat");
  CHECK(NULL == dao_tools_find("dao_import"), "dao_import omitted");
  CHECK(NULL == dao_tools_find("dao_resume"), "no fictional dao_resume");

  dao__make_actor(&stPost, DAO_ROLE_POST, "岗·alpha", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao__make_actor(&stUserUnv, DAO_ROLE_USER, "", DM_FALSE);
  dao_sb_init(&stOut);

  eRc = dao__call_tool(pstCtx, &stPost, "dao_write", "{\"draft\":\"D1\"}", &stOut, &stErr);
  CHECK(DAO_ERR_NOT_FOUND == eRc, "post can invoke dao_write (Consensus #8; missing D1 returns NOT_FOUND)");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_user_edit",
                       "{\"action\":\"退役\",\"card\":\"qi-render\"}", &stOut, &stErr);
  CHECK(DAO_ERR_PERMISSION == eRc, "director cannot call dao_user_edit");

  eRc = dao__call_tool(pstCtx, &stUserUnv, "dao_settled",
                       "{\"action\":\"记录\",\"content\":\"所有字幕不加阴影\",\"scope\":\"全局\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_PERMISSION == eRc, "unverified user mutating without quote rejected");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_settled",
                       "{\"as_user\":true,\"quote\":\"字幕永远不要加阴影\","
                       "\"action\":\"记录\",\"content\":\"所有字幕不加阴影\",\"scope\":\"全局\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "director as_user + quote relay succeeds");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_tools", "{}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL == strstr(stOut.pcData, "dao_present")),
        "dao_tools hides frozen dao_present");

  dao_sb_free(&stOut);
  dao_actor_free(&stPost);
  dao_actor_free(&stDir);
  dao_actor_free(&stUserUnv);
  return;
}

static void dao__select_chain(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstAct,
                              dm_in const char *pcTask, dm_in bool_t bIncludeQi)
{
  static const char *const apcChain[4] = {"dao-root", "fa-plan", "shu-cut", "qi-render"};
  size_t uLim = (DM_TRUE == bIncludeQi) ? 4u : 3u;
  size_t uIdx = 0u;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_error_st stErr;

  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  for (uIdx = 0u; uIdx < uLim; uIdx++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"%s\"}", pcTask, apcChain[uIdx]);
    (void)dao__call_tool(pstCtx, pstAct, "dao_select", stArgs.pcData, &stOut, &stErr);
  }
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  return;
}

static void dao__test_bucket_a_gates(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_sb_st stOut;
  dao_sb_st stArtPath;
  dao_sb_st stArgs;
  dao_error_st stErr;
  char acT1[64];
  char acT2[64];
  char acT3[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stPost, DAO_ROLE_POST, "岗·alpha", DM_FALSE);
  dao__make_actor(&stQc, DAO_ROLE_QC, "质检·beta", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArtPath);
  dao_sb_init(&stArgs);
  (void)dao_sb_appendf(&stArtPath, "%s/artifact_s5.txt", pcRoot);
  dao__write_str_file(stArtPath.pcData, "original render bytes v1");

  /* A-1: episode_pattern reject & accept */
  eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                       "{\"episode\":\"BAD_EP\",\"subtask\":\"渲染\",\"goal\":\"导出主成片\","
                       "\"kind\":\"固定\",\"stage\":\"S5\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "A-1 rejects invalid episode pattern");

  eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                       "{\"episode\":\"ep-001\",\"subtask\":\"渲染\",\"goal\":\"导出主成片\","
                       "\"kind\":\"固定\",\"stage\":\"S5\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "A-1 accepts valid episode pattern");
  dao__extract_str_field(stOut.pcData, "task", acT1, sizeof(acT1));

  /* dao_wait + auto-resume on dao_select (unified top-down: dao->fa->shu->qi) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"upstream\":\"等待配音输出完成\"}", acT1);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_wait", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "dao_wait suspends task");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-root\"}", acT1);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "dao_select auto-resumes waiting task & fixed mode exempts preconds");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-plan\"}", acT1);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
        "T1 top-down select fa-plan");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"shu-cut\"}", acT1);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
        "T1 top-down select shu-cut");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"qi-render\"}", acT1);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
        "T1 top-down select qi-render");

  /* A-3: usage dual sensors + OVERWEIGHT */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"tokens\":12000,\"peak_context\":96000,"
                       "\"compact_count\":1,\"turns\":8,\"session_id\":\"sess-01\",\"add\":true}",
                       acT1);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"overweight\":true")),
        "A-3 usage reports overweight=true");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acT1);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "OVERWEIGHT")),
        "A-3 dao_status shows OVERWEIGHT");

  /* A-6: missing output rejected, existing output + fixed exit_code=0 one-step finish succeeds */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"outputs\":[\"/nonexistent/missing.mp4\"],"
                       "\"exit_code\":0}",
                       acT1);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "A-6 rejects missing output file");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acT1,
                       stArtPath.pcData);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "A-6 + fixed exit_code=0 one-step finish succeeds");

  /* A-5: zero self-review isolation */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\"}", acT1);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_review", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_PERMISSION == eRc, "A-5 blocks self-review");

  /* A-10: anti-Sev-0 / bottom-line downgrade */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"severe\":true}", acT1);
  eRc = dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "A-10 blocks passing severe review");

  /* DAO-144 A-5: free-text note with bottom_line word must NOT false-positive; explicit bottom_line_hit=true blocks */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"pass\":true,\"bottom_line_hit\":true,\"note\":\"hit copyright\"}",
      acT1);
  eRc = dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "A-10 blocks passing bottom_line_hit=true via pass alias");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"pass\":true,\"note\":\"verified 0 \xe7\x89\x88\xe6\x9d\x83\xe9\xa3\x8e\xe9\x99\xa9\"}",
      acT1);
  eRc = dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc,
        "DAO-144 A-5 free-text review.note mentioning bottom_line word no longer false-positives");

  /* A-6: tamper output -> review detects fingerprint_changed:true */
  dao__write_str_file(stArtPath.pcData, "TAMPERED render bytes v2");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"退回\",\"severe\":true,"
                       "\"note\":\"画面花屏严重缺陷\"}",
                       acT1);
  eRc = dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"fingerprint_changed\":true")),
        "A-6 review detects tampered output fingerprint_changed=true");

  /* A-9: S5 is now locked -> S4 task without unlock_reason/impact_scope rejected, with both passes
   */
  eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                       "{\"episode\":\"ep-001\",\"subtask\":\"回改镜头\",\"goal\":\"补拍一个镜头\","
                       "\"kind\":\"固定\",\"stage\":\"S4\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "A-9 blocks back-modifying earlier stage without unlock_reason");

  /* A-4: rework_of round 1 allowed, round 2 after severe review blocked */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"ep-001\",\"subtask\":\"渲染\",\"goal\":\"一轮返工修复花屏\","
                       "\"kind\":\"固定\",\"stage\":\"S6\",\"rework_of\":\"%s\"}",
                       acT1);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "A-4 allows rework round 1");
  dao__extract_str_field(stOut.pcData, "task", acT2, sizeof(acT2));

  /* Finish T2 (has qi-render from rework) and review fail severe */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acT2,
                       stArtPath.pcData);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "T2 finish passes A-7 because qi-render is in chain");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"退回\",\"severe\":true,"
                       "\"note\":\"二轮依然花屏\"}",
                       acT2);
  eRc = dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "T2 severe review recorded");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"ep-001\",\"subtask\":\"渲染\",\"goal\":\"试图开第三轮返工\","
                       "\"kind\":\"固定\",\"stage\":\"S6\",\"rework_of\":\"%s\"}",
                       acT2);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "A-4 hard circuit breaker blocks rework >= 2 rounds on severe defect");

  /* A-7: S6 task missing required qi-render blocked on finish */
  eRc = dao__call_tool(
      pstCtx, &stPost, "dao_start_task",
      "{\"episode\":\"ep-001\",\"subtask\":\"S6缺卡测试\",\"goal\":\"只选剪辑不选渲染\","
      "\"kind\":\"固定\",\"stage\":\"S6\"}",
      &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "start S6 task for A-7 check");
  dao__extract_str_field(stOut.pcData, "task", acT3, sizeof(acT3));

  dao__select_chain(pstCtx, &stPost, acT3, DM_FALSE);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"不涉及导出器卡\"}", acT3);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_skip", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "select dao->fa->shu and skip qi without qi-render");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acT3,
                       stArtPath.pcData);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "A-7 blocks S6 finish missing required card qi-render");

  /* Cleanly abandon T3 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"测试结束清理\"}", acT3);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "abandon T3 succeeds");

  dao_sb_free(&stOut);
  dao_sb_free(&stArtPath);
  dao_sb_free(&stArgs);
  dao_actor_free(&stPost);
  dao_actor_free(&stQc);
  return;
}

static void dao__test_write_rollback_and_repair(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stDir;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stOldPath;
  dao_sb_st stNewPath;
  dao_error_st stErr;
  char acDraft1[64];
  char acDraft2[64];
  char *pcDisk = NULL;
  size_t uLen = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOldPath);
  dao_sb_init(&stNewPath);
  (void)dao_sb_appendf(&stOldPath, "%s/yong/test-flow/qi/public/qi-render.md", pcRoot);
  (void)dao_sb_appendf(&stNewPath, "%s/yong/test-flow/qi/public/qi-render-v2.md", pcRoot);

  /* Multi-file replace draft -> approve -> inject failure at index 1 -> verify rollback! */
  eRc = dao__call_tool(
      pstCtx, &stDir, "dao_draft",
      "{\"kind\":\"替换\",\"card\":\"qi-render\",\"what\":\"替换渲染器测试回滚\","
      "\"episode\":\"维护\",\"root_cause\":\"旧渲染器参数不稳\",\"impact_pos\":\"提高导出稳定\","
      "\"impact_neg\":\"需适配新命令\",\"guard\":\"保留旧卡回滚\",\"observe\":\"观察3期渲染\","
      "\"content\":\"---\\nid: qi-render-v2\\nlayer: 器\\nmode: 固定\\ntitle: 新渲染器\\n"
      "parent: [shu-cut]\\nuses: []\\nuse_when: 新渲染\\nnot_when: 无\\nproblem_types: [渲染]\\n"
      "preconditions:\\n  - 工程就绪\\n  - 磁盘充足\\nlifecycle: 候选\\nversion: 1\\n---\\n# "
      "新\\n\"}",
      &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "draft replace card succeeds");
  dao__extract_str_field(stOut.pcData, "draft", acDraft1, sizeof(acDraft1));

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"draft\":\"%s\",\"decision\":\"批准\",\"review_ref\":\"qc-pass-01\"}",
                       acDraft1);
  eRc = dao__call_tool(pstCtx, &stDir, "dao_approve", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "director approves qi replace draft");

  /* Trigger genuine Phase 2 rename failure via real directory obstacle at stNewPath */
  {
    dao_sb_st stBlockFile;
    dao_sb_st stTmpCheck;
    dao_sb_init(&stBlockFile);
    dao_sb_init(&stTmpCheck);
    (void)dao_sb_appendf(&stBlockFile, "%s/obstacle.txt", stNewPath.pcData);
    dao__write_str_file(stBlockFile.pcData, "block rename");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\"}", acDraft1);
    eRc = dao__call_tool(pstCtx, &stDir, "dao_write", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_IO == eRc, "W2-02 dao_write fails genuinely on directory collision");
    CHECK(DM_OK == dm_fs_read_file(stOldPath.pcData, 0u, &pcDisk, &uLen), "old file intact");
    if (NULL != pcDisk)
    {
      CHECK(NULL != strstr(pcDisk, "lifecycle: 在用"),
            "W2-02 old file genuinely rolled back from snapshot to lifecycle: 在用");
      dm_free(pcDisk);
      pcDisk = NULL;
    }
    (void)dao_sb_appendf(&stTmpCheck, "%s/yong/test-flow/qi/public/.qi-render-v2.md.dao-tmp",
                         pcRoot);
    CHECK(DM_FALSE == dao_plat_path_exists(stTmpCheck.pcData), "W2-02 zero .dao-tmp leftover");
    (void)dm_fs_rm_rf(stNewPath.pcData);
    dao_sb_free(&stBlockFile);
    dao_sb_free(&stTmpCheck);
  }

  /* W2-02: 改配置 draft -> user approve -> dao_write updates ti/config.toml */
  {
    dao_actor_st stUser;
    char acCfgDraft[64];
    dao_sb_st stCfgPath;
    dao__make_actor(&stUser, DAO_ROLE_USER, "", DM_TRUE);
    dao_sb_init(&stCfgPath);
    (void)dao_sb_appendf(&stCfgPath, "%s/ti/config.toml", pcRoot);
    eRc = dao__call_tool(pstCtx, &stDir, "dao_draft",
                         "{\"kind\":\"改配置\",\"what\":\"更新体配置测试\","
                         "\"config\":\"[storage]\\ngit_commit = false\\n\\n"
                         "[problems]\\nbottom_line = [\\\"版权\\\", \\\"敏感\\\"]\\n\\n"
                         "[gate]\\nepisode_pattern = \\\"^[a-z0-9-]+-[0-9]{3}$\\\"\\n"
                         "lock_points = [\\\"S5\\\"]\\nmax_rework_rounds = 2\\n\\n"
                         "[gate.required_cards]\\nS6 = [\\\"qi-render\\\"]\\n\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "W2-02 draft 改配置 succeeds");
    dao__extract_str_field(stOut.pcData, "draft", acCfgDraft, sizeof(acCfgDraft));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"draft\":\"%s\",\"decision\":\"批准\",\"review_ref\":\"qc-cfg-01\"}",
                         acCfgDraft);
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stUser, "dao_approve", stArgs.pcData, &stOut, &stErr),
          "W2-02 user approves 改配置 draft");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\"}", acCfgDraft);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDir, "dao_write", stArgs.pcData, &stOut, &stErr),
          "W2-02 dao_write commits 改配置 to ti/config.toml");
    CHECK(DM_TRUE == dao_plat_path_is_file(stCfgPath.pcData), "W2-02 ti/config.toml exists");
    dao_sb_free(&stCfgPath);
    dao_actor_free(&stUser);
  }

  /* Edit draft -> simulate disk already at v2 (crash before ledger) -> conflict -> repair=true */
  eRc = dao__call_tool(
      pstCtx, &stDir, "dao_draft",
      "{\"kind\":\"改卡\",\"card\":\"qi-render\",\"change\":\"措辞\",\"what\":\"测试补账\","
      "\"content\":\"---\\nid: qi-render\\nlayer: 器\\nmode: 固定\\ntitle: 渲染器增强\\n"
      "parent: [shu-cut]\\nuses: []\\nuse_when: 导出渲染\\nnot_when: 无\\nproblem_types: [渲染]\\n"
      "preconditions:\\n  - 工程就绪\\n  - 磁盘充足\\nlifecycle: 在用\\nversion: 1\\n---\\n# "
      "渲染器\\n\"}",
      &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "draft edit card succeeds");
  dao__extract_str_field(stOut.pcData, "draft", acDraft2, sizeof(acDraft2));

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"draft\":\"%s\",\"decision\":\"批准\",\"note\":\"补账核对通过\"}",
                       acDraft2);
  eRc = dao__call_tool(pstCtx, &stDir, "dao_approve", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "director approves edit draft");

  /* Simulate crash: file on disk already updated to version 2 without 'written' ledger event */
  dao__write_str_file(
      stOldPath.pcData,
      "---\nid: qi-render\nlayer: 器\nmode: 固定\ntitle: 渲染器增强\n"
      "parent: [shu-cut]\nuses: []\nuse_when: 导出渲染\nnot_when: 无\nproblem_types: [渲染]\n"
      "preconditions:\n  - 工程就绪\n  - 磁盘充足\nlifecycle: 在用\nversion: 2\n---\n# 渲染器\n");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\"}", acDraft2);
  eRc = dao__call_tool(pstCtx, &stDir, "dao_write", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_CONFLICT == eRc, "dao_write detects crash-after-disk-write conflict");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"repair\":true}", acDraft2);
  eRc = dao__call_tool(pstCtx, &stDir, "dao_write", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"repaired\":true")),
        "dao_write repair=true repairs ledger idempotently");

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOldPath);
  dao_sb_free(&stNewPath);
  dao_actor_free(&stDir);
  return;
}

static void dao__test_views_reports_export(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stDir;
  dao_sb_st stOut;
  dao_sb_st stNonDao;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stNonDao);

  eRc = dao__call_tool(pstCtx, &stDir, "dao_report", "{\"kind\":\"总账\",\"episode\":\"ep-001\"}",
                       &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "OVERWEIGHT")),
        "dao_report ledger includes OVERWEIGHT");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_export", "{\"episode\":\"ep-001\",\"format\":\"html\"}",
                       &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "<!-- dao-export -->")) &&
            (NULL == strstr(stOut.pcData, "http://")) &&
            (NULL == strstr(stOut.pcData, "https://")) &&
            (NULL != strstr(stOut.pcData, "选卡理由与预期")) &&
            (NULL != strstr(stOut.pcData, "回填与效果")) &&
            (NULL != strstr(stOut.pcData, "证据(sha12)")) &&
            (NULL != strstr(stOut.pcData, "质检/用户评价")) &&
            (NULL != strstr(stOut.pcData, "问题归因与等级")) &&
            (NULL != strstr(stOut.pcData, "OVERWEIGHT")),
        "dao_export html is offline zero-external-link with all 11 columns");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_export", "{\"episode\":\"ep-001\",\"format\":\"md\"}",
                       &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "选卡理由与预期")) &&
            (NULL != strstr(stOut.pcData, "peak=")) && (NULL != strstr(stOut.pcData, "compact=")),
        "dao_export md includes full enriched columns");

  /* dao_view 默认省流 brief vs full=true 全文 */
  eRc = dao__call_tool(pstCtx, &stDir, "dao_view", "{\"id\":\"qi-render\"}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"full\":false")) &&
            (NULL != strstr(stOut.pcData, "执行清单")) && (NULL == strstr(stOut.pcData, "---\\n")),
        "dao_view defaults to compact brief mode (no frontmatter)");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_view", "{\"id\":\"qi-render\",\"full\":true}", &stOut,
                       &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"full\":true")) &&
            (NULL != strstr(stOut.pcData, "---\\n")),
        "dao_view full=true returns complete card markdown");

  /* dao_status brief=true 断点恢复包（严格 <= 2048 字节） */
  {
    dao_json_st *pstBr = NULL;
    const dao_json_st *pstMd = NULL;
    eRc = dao__call_tool(pstCtx, &stDir, "dao_status", "{\"brief\":true}", &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstBr, &stErr)),
          "dao_status brief=true returns valid JSON");
    if (NULL != pstBr)
    {
      pstMd = dao_json_obj_get(pstBr, "brief_md");
      CHECK((NULL != pstMd) && (DAO_JSON_STR == pstMd->eType) && (pstMd->uStrLen > 0u) &&
                (pstMd->uStrLen <= 2048u),
            "dao_status brief_md is non-empty and <= 2048 bytes");
      CHECK((NULL != dao_json_obj_get(pstBr, "open_tasks")) &&
                (NULL != dao_json_obj_get(pstBr, "settled")) &&
                (NULL != dao_json_obj_get(pstBr, "alerts")),
            "dao_status brief includes open_tasks, settled, alerts");
      dao_json_free(pstBr);
    }
  }

  (void)dao_sb_appendf(&stNonDao, "%s/notes.md", pcRoot);
  dao__write_str_file(stNonDao.pcData, "# user manual notes\n");
  eRc = dao_export_check_out_path(pcRoot, stNonDao.pcData, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "dao_export_check_out_path refuses overwriting non-dao file");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_cards", "{}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "qi-render")), "dao_cards works");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_problems", "{}", &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "dao_problems works");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_queue", "{}", &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "dao_queue works");

  eRc = dao__call_tool(pstCtx, &stDir, "dao_check", "{}", &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "dao_check works");

  dao_sb_clear(&stOut);
  eRc = dao_wall_read(pstCtx, &stDir, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"cards\"")) &&
            (NULL != strstr(stOut.pcData, "\"episodes\"")) &&
            (NULL != strstr(stOut.pcData, "\"problems\"")) &&
            (NULL != strstr(stOut.pcData, "\"open_problems\"")) &&
            (NULL != strstr(stOut.pcData, "\"ep-001\"")),
        "dao_wall_read includes episodes, problems, and open_problems");

  dao_sb_clear(&stOut);
  eRc = dao_sheet_read(pstCtx, &stDir, "ep-001", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"rows\"")) &&
            (NULL != strstr(stOut.pcData, "\"steps\"")) &&
            (NULL != strstr(stOut.pcData, "\"reviews\"")) &&
            (NULL != strstr(stOut.pcData, "\"problems\"")) &&
            (NULL != strstr(stOut.pcData, "\"evidence\"")) &&
            (NULL != strstr(stOut.pcData, "\"role\"")) &&
            (NULL != strstr(stOut.pcData, "\"date\"")),
        "dao_sheet_read includes full drawSheet fields");

  dao_sb_free(&stOut);
  dao_sb_free(&stNonDao);
  dao_actor_free(&stDir);
  return;
}

static void dao__test_tc14_to_25_extended(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_actor_st stDir;
  dao_actor_st stUser;
  dao_actor_st stMeas;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_error_st stErr;
  char acTask[64];
  char acTask2[64];
  char acDraft[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stPost, DAO_ROLE_POST, "岗·alpha", DM_FALSE);
  dao__make_actor(&stQc, DAO_ROLE_QC, "质检·beta", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao__make_actor(&stUser, DAO_ROLE_USER, "", DM_TRUE);
  dao__make_actor(&stMeas, DAO_ROLE_MEASURE, "测量·bot", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/artifact_ext.txt", pcRoot);
  dao__write_str_file(stArt.pcData, "ext artifact bytes");

  /* TC-DAO-14: fixed auto_reuse=true auto-reuses last chain -> one-step finish */
  eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                       "{\"episode\":\"ep-002\",\"subtask\":\"渲染\",\"goal\":\"自动沿用直通\","
                       "\"kind\":\"固定\",\"stage\":\"S6\",\"auto_reuse\":true}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "TC-DAO-14 fixed auto_reuse=true starts task");
  dao__extract_str_field(stOut.pcData, "task", acTask, sizeof(acTask));

  /* TC-DAO-22: 3x usage add=true -> peak_context=max(40k,95k,70k)=95000, compact=0+1+1=2 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"peak_context\":40000,\"compact_count\":0,\"add\":true}", acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-22 usage #1");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"peak_context\":95000,\"compact_count\":1,\"add\":true}", acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-22 usage #2");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"peak_context\":70000,\"compact_count\":1,\"add\":true}", acTask);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"peak_context\":95000")) &&
            (NULL != strstr(stOut.pcData, "\"compact_count\":2")) &&
            (NULL != strstr(stOut.pcData, "\"overweight\":true")),
        "TC-DAO-22 peak_context=max(95000) & compact_count=sum(2) & overweight");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acTask,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-14/18 auto-reused chain passes required_cards[S6] and one-step finish");

  /* TC-DAO-21 extra: verdict=好用 with problem.level=严重 rejected */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"好用\","
                       "\"problem\":{\"phenomenon\":\"崩\",\"reason\":\"卡错了\","
                       "\"level\":\"严重\"}}",
                       acTask);
  CHECK(DAO_ERR_GATE == dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-21 verdict=好用 + problem.level=严重 hard blocked");

  /* TC-DAO-15: kind=创意 normalized to 创新; direct finish rejected; search+select+backfill ok */
  eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                       "{\"episode\":\"ep-002\",\"subtask\":\"创意开场\",\"goal\":\"创新剪辑\","
                       "\"kind\":\"创意\",\"stage\":\"S5\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "TC-DAO-15 kind=创意 accepted");
  dao__extract_str_field(stOut.pcData, "task", acTask, sizeof(acTask));

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"]}", acTask, stArt.pcData);
  CHECK(DAO_ERR_GATE ==
            dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-15 innovative task without search/select blocked on finish");

  /* TC-DAO-23: wait -> open parallel task -> auto-resume original on select */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"upstream\":\"等待配音终版\"}", acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_wait", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-23 dao_wait suspends innovative task");

  /* TC-DAO-17 green path: S4 back-modify with BOTH unlock_reason & impact_scope allowed */
  eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                       "{\"episode\":\"ep-001\",\"subtask\":\"回改镜头\",\"goal\":\"补拍镜头\","
                       "\"kind\":\"固定\",\"stage\":\"S4\","
                       "\"unlock_reason\":\"导演审片要求补镜头\","
                       "\"impact_scope\":\"影响S5粗剪与S6精剪\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "TC-DAO-17/23 parallel task & lock_point unlock_reason+impact_scope ok");
  dao__extract_str_field(stOut.pcData, "task", acTask2, sizeof(acTask2));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"并行测试清理\"}", acTask2);
  (void)dao__call_tool(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &stOut, &stErr);

  /* Resume innovative task via search + select + backfill (A-6 missing evidence vs real) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"总原则\"}", acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_search", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-15 dao_search on dao layer");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"dao-root\",\"preconditions\":[1,2],"
                       "\"reason\":\"总原则适用\",\"expected\":\"方向不跑偏\"}",
                       acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-15/23 dao_select auto-resumes & picks dao-root");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"已定方向跳过法层\"}", acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_skip", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-15 skip fa layer");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"剪辑\"}", acTask);
  (void)dao__call_tool(pstCtx, &stPost, "dao_search", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"shu-cut\",\"preconditions\":[1,2],"
                       "\"reason\":\"剪辑节奏匹配\",\"expected\":\"成片紧凑\"}",
                       acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-15 select shu-cut");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"仅剪辑跳过器层\"}", acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_skip", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-15 skip qi layer");

  /* TC-DAO-19 backfill missing evidence rejected, real evidence succeeds */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"达到\",\"result\":\"完成创新剪辑\","
                       "\"evidence\":[\"/nonexistent/ev.txt\"],\"effect\":5,"
                       "\"checklist\":{\"dao-root\":[1,2,3],\"shu-cut\":[1,2,3]}}",
                       acTask);
  CHECK(DAO_ERR_GATE ==
            dao__call_tool(pstCtx, &stPost, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-19 backfill rejects missing evidence file");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"达到\",\"result\":\"完成创新剪辑\","
                       "\"evidence\":[\"%s\"],\"effect\":5,"
                       "\"checklist\":{\"dao-root\":[1,2,3],\"shu-cut\":[1,2,3]}}",
                       acTask, stArt.pcData);
  CHECK(DAO_ERR_OK ==
            dao__call_tool(pstCtx, &stPost, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-19 backfill with real evidence succeeds");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"]}", acTask, stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-15 innovative task finishes cleanly");

  /* TC-DAO-24: user_edit preview + request_card */
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stUser, "dao_user_edit",
                                     "{\"action\":\"退役\",\"card\":\"shu-cut\","
                                     "\"note\":\"预览退役\",\"preview\":true}",
                                     &stOut, &stErr),
        "TC-DAO-24 user_edit preview succeeds");
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stUser, "dao_request_card",
                                     "{\"layer\":\"术\",\"title\":\"转场衔接术\","
                                     "\"parent\":\"fa-plan\",\"use_when\":\"镜头衔接\"}",
                                     &stOut, &stErr),
        "TC-DAO-24 user request_card succeeds");

  /* TC-DAO-25: approval permission + quote relay on dao_approve */
  eRc = dao__call_tool(
      pstCtx, &stDir, "dao_draft",
      "{\"kind\":\"改卡\",\"card\":\"fa-plan\",\"change\":\"实质\",\"what\":\"测试审批流\","
      "\"episode\":\"维护\",\"root_cause\":\"流程需补充核对\",\"impact_pos\":\"减少漏项\","
      "\"impact_neg\":\"增加核对耗时\",\"guard\":\"质检复核兜底\",\"observe\":\"观察下期返工\","
      "\"content\":\"---\\nid: fa-plan\\nlayer: 法\\ntitle: 制作法v2\\nparent: [dao-root]\\n"
      "uses: []\\nuse_when: 制作\\nnot_when: 无\\nproblem_types: [流程]\\npreconditions:\\n"
      "  - 有方案\\n  - 有素材\\nlifecycle: 在用\\nversion: 1\\n---\\n# 制作法\\n\"}",
      &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "TC-DAO-25 draft fa-plan succeeds");
  dao__extract_str_field(stOut.pcData, "draft", acDraft, sizeof(acDraft));

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"decision\":\"批准\"}", acDraft);
  CHECK(DAO_ERR_PERMISSION ==
            dao__call_tool(pstCtx, &stPost, "dao_approve", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-25 post cannot approve draft");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"decision\":\"批准\",\"as_user\":true}",
                       acDraft);
  CHECK(DAO_ERR_PERMISSION ==
            dao__call_tool(pstCtx, &stDir, "dao_approve", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-25 director as_user without quote rejected");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"draft\":\"%s\",\"decision\":\"批准\",\"level\":\"中\",\"as_user\":true,"
                       "\"review_ref\":\"qc-fa-01\",\"quote\":\"用户确认批准此法卡\"}",
                       acDraft);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDir, "dao_approve", stArgs.pcData, &stOut, &stErr),
        "TC-DAO-25 director as_user with quote approves draft");

  /* TC-DAO-27: MEASURE role & exit codes */
  CHECK(DAO_ERR_PERMISSION == dao__call_tool(pstCtx, &stMeas, "dao_start_task",
                                             "{\"episode\":\"ep-002\",\"subtask\":\"x\","
                                             "\"goal\":\"y\",\"kind\":\"固定\"}",
                                             &stOut, &stErr),
        "TC-DAO-27 measure cannot call dao_start_task");
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stMeas, "dao_cards", "{}", &stOut, &stErr),
        "TC-DAO-27 measure can call dao_cards");
  CHECK((0 == dao_err_exit_code(DAO_ERR_OK)) && (1 == dao_err_exit_code(DAO_ERR_GATE)) &&
            (1 == dao_err_exit_code(DAO_ERR_PERMISSION)) &&
            (1 == dao_err_exit_code(DAO_ERR_ARGS)) && (2 == dao_err_exit_code(DAO_ERR_IO)),
        "TC-DAO-27 exit code contract 0/1/2");

  /* TC-DAO-36: dao_export_check_out_path allows overwriting file with dao-export marker */
  {
    dao_sb_st stDaoExp;
    dao_sb_init(&stDaoExp);
    (void)dao_sb_appendf(&stDaoExp, "%s/existing_dao_export.html", pcRoot);
    dao__write_str_file(stDaoExp.pcData, "<!-- dao-export -->\n<html></html>\n");
    CHECK(DAO_ERR_OK == dao_export_check_out_path(pcRoot, stDaoExp.pcData, &stErr),
          "TC-DAO-36 allows overwriting existing dao-export file");
    dao_sb_free(&stDaoExp);
  }

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_actor_free(&stPost);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  dao_actor_free(&stUser);
  dao_actor_free(&stMeas);
  return;
}

typedef struct dao__tc32_arg
{
  const char *pcRoot;
  const char *pcTask;
  const char *pcBigPath;
  dao_err_code_et eRc;
  uint64_t u64ElapsedMs;
} dao__tc32_arg_st;

static void dao__tc32_finish_thread(dm_io void *pvArg)
{
  dao__tc32_arg_st *pstA = (dao__tc32_arg_st *)pvArg;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stAct;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_error_st stErr;
  uint64_t u64T0 = dm_hrtime();

  dao__make_actor(&stAct, DAO_ROLE_POST, "岗·heavy", DM_FALSE);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  if (DAO_ERR_OK == dao_ctx_open(pstA->pcRoot, "test-flow", &pstCtx, &stErr))
  {
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}",
                         pstA->pcTask, pstA->pcBigPath);
    pstA->eRc = dao__call_tool(pstCtx, &stAct, "dao_finish", stArgs.pcData, &stOut, &stErr);
    dao_ctx_free(pstCtx);
  }
  else
  {
    pstA->eRc = DAO_ERR_IO;
  }
  pstA->u64ElapsedMs = (dm_hrtime() - u64T0) / 1000000u;
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_actor_free(&stAct);
  return;
}

/* TC-DAO-32: 200 MB 大文件在锁外预哈希，不阻塞并发短写超过 50 ms；测完即删大文件 */
static void dao__test_tc32_prehash_nonblocking(dm_in const char *pcRoot)
{
  dao_sb_st stBigPath;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stHeavy;
  dao_actor_st stFast;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_error_st stErr;
  char acTaskHeavy[64];
  char acTaskFast[64];
  FILE *pfBig = NULL;
  char *pcChunk = NULL;
  size_t uMb = 0u;
  dm_thread_t hThr;
  dao__tc32_arg_st stArg;
  uint64_t u64FastMs = 9999u;
  dao_err_code_et eFastRc = DAO_ERR_IO;

  dao_sb_init(&stBigPath);
  dao__make_tmp_path("dao_tc32_200mb", &stBigPath);
  (void)dao_sb_append(&stBigPath, ".bin");
  pcChunk = (char *)dao_mem_calloc(1u, 1024u * 1024u, DAO_MEM_TAG_UTIL);
  pfBig = fopen(stBigPath.pcData, "wb");
  if ((NULL != pfBig) && (NULL != pcChunk))
  {
    memset(pcChunk, 0x5a, 1024u * 1024u);
    for (uMb = 0u; uMb < 200u; uMb++)
    {
      (void)fwrite(pcChunk, 1u, 1024u * 1024u, pfBig);
    }
    (void)fclose(pfBig);
    pfBig = NULL;
  }
  dao_mem_free(pcChunk);
  CHECK(DM_TRUE == dao_plat_path_is_file(stBigPath.pcData), "TC-DAO-32 created 200MB temp file");

  dao__make_actor(&stHeavy, DAO_ROLE_POST, "岗·heavy", DM_FALSE);
  dao__make_actor(&stFast, DAO_ROLE_POST, "岗·fast", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  if (DAO_ERR_OK == dao_ctx_open(pcRoot, "test-flow", &pstCtx, &stErr))
  {
    (void)dao__call_tool(pstCtx, &stHeavy, "dao_start_task",
                         "{\"episode\":\"ep-003\",\"subtask\":\"大文件\",\"goal\":\"测预哈希\","
                         "\"kind\":\"固定\",\"stage\":\"S5\"}",
                         &stOut, &stErr);
    dao__extract_str_field(stOut.pcData, "task", acTaskHeavy, sizeof(acTaskHeavy));
    dao__select_chain(pstCtx, &stHeavy, acTaskHeavy, DM_TRUE);

    (void)dao__call_tool(pstCtx, &stFast, "dao_start_task",
                         "{\"episode\":\"ep-003\",\"subtask\":\"短写\",\"goal\":\"测非阻塞\","
                         "\"kind\":\"固定\",\"stage\":\"S5\"}",
                         &stOut, &stErr);
    dao__extract_str_field(stOut.pcData, "task", acTaskFast, sizeof(acTaskFast));

    memset(&stArg, 0, sizeof(stArg));
    stArg.pcRoot = pcRoot;
    stArg.pcTask = acTaskHeavy;
    stArg.pcBigPath = stBigPath.pcData;
    (void)dm_thread_create(&hThr, dao__tc32_finish_thread, &stArg);
    dm_sleep(10u);

    {
      uint64_t u64T0 = dm_hrtime();
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"tokens\":1000,\"add\":true}", acTaskFast);
      eFastRc = dao__call_tool(pstCtx, &stFast, "dao_usage", stArgs.pcData, &stOut, &stErr);
      u64FastMs = (dm_hrtime() - u64T0) / 1000000u;
    }
    (void)dm_thread_join(&hThr);

    CHECK(DAO_ERR_OK == stArg.eRc, "TC-DAO-32 200MB finish succeeds");
    CHECK(DAO_ERR_OK == eFastRc, "TC-DAO-32 concurrent short write succeeds");
    CHECK(u64FastMs < 50u, "TC-DAO-32 concurrent short write not blocked > 50ms by 200MB hash");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理\"}", acTaskFast);
    (void)dao__call_tool(pstCtx, &stFast, "dao_abandon", stArgs.pcData, &stOut, &stErr);
    dao_ctx_free(pstCtx);
  }

  (void)dao_plat_remove_file(stBigPath.pcData);
  CHECK(DM_FALSE == dao_plat_path_exists(stBigPath.pcData), "TC-DAO-32 deleted 200MB temp file");
  dao_sb_free(&stBigPath);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_actor_free(&stHeavy);
  dao_actor_free(&stFast);
  return;
}

static void dao__test_w2_fixes_extra(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stPost;
  dao_actor_st stDir;
  dao_actor_st stUser;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acTask[64];
  char acDraft[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stPost, DAO_ROLE_POST, "岗·gamma", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao__make_actor(&stUser, DAO_ROLE_USER, "", DM_TRUE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/artifact_w2.txt", pcRoot);
  dao__write_str_file(stArt.pcData, "w2 extra artifact");

  /* W2-03: negative usage rejected + add=false overwrite matches folded state */
  eRc = dao__call_tool(
      pstCtx, &stPost, "dao_start_task",
      "{\"episode\":\"ep-004\",\"subtask\":\"用量测试\",\"goal\":\"验证覆盖与无卡回填\","
      "\"kind\":\"固定\",\"stage\":\"S5\"}",
      &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "W2-03 start task succeeds");
  acTask[0] = '\0';
  if ((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr)))
  {
    const dao_json_st *pstTid = dao_json_obj_get(pstJ, "task");
    if ((NULL != pstTid) && (DAO_JSON_STR == pstTid->eType))
    {
      (void)snprintf(acTask, sizeof(acTask), "%s", pstTid->u.pcStr);
    }
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"peak_context\":-10}", acTask);
  CHECK(DAO_ERR_ARGS == dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr),
        "W2-03 negative peak_context rejected with DAO_ERR_ARGS");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"compact_count\":-1}", acTask);
  CHECK(DAO_ERR_ARGS == dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr),
        "W2-03 negative compact_count rejected with DAO_ERR_ARGS");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"turns\":-2}", acTask);
  CHECK(DAO_ERR_ARGS == dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr),
        "W2-03 negative turns rejected with DAO_ERR_ARGS");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"peak_context\":95000,\"compact_count\":2,\"add\":true}", acTask);
  (void)dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"peak_context\":40000,\"compact_count\":0,\"add\":false}",
                       acTask);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"peak_context\":40000")) &&
            (NULL != strstr(stOut.pcData, "\"compact_count\":0")) &&
            (NULL != strstr(stOut.pcData, "\"overweight\":false")),
        "W2-03 add=false overwrite return matches folded state");

  /* W2-06: top-down dao->fa, then search + view + nocard(术) + skip(器) -> finish follow_ups */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-root\"}", acTask);
  (void)dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-plan\"}", acTask);
  (void)dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"术\",\"query\":\"三段式编排\"}",
                       acTask);
  (void)dao__call_tool(pstCtx, &stPost, "dao_search", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-cut\"}", acTask);
  (void)dao__call_tool(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"layer\":\"术\",\"rejected\":{\"shu-cut\":\"不适用新方法\"}}",
      acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_nocard", stArgs.pcData, &stOut, &stErr),
        "W2-06 dao_nocard succeeds");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"无卡场景跳过器层\"}", acTask);
  (void)dao__call_tool(pstCtx, &stPost, "dao_skip", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"achieved\":\"达到\",\"result\":\"无卡完成\","
      "\"effect\":5,\"checklist\":{\"dao-root\":[1,2,3],\"fa-plan\":[1,2,3]},"
      "\"methods\":{\"术\":\"按三段式结构编排并校验输出\"}}",
      acTask, stArt.pcData);
  eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"follow_ups\"")) &&
            (NULL != strstr(stOut.pcData, "\"draft\":\"D")),
        "W2-06 dao_finish wires dao_review_after_finish and emits candidate draft in follow_ups");

  /* W2-05: HTML export <title> escapes <script>& */
  eRc = dao__call_tool(pstCtx, &stDir, "dao_export",
                       "{\"episode\":\"ep-<script>&\\\"1\",\"format\":\"html\"}", &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "W2-05 HTML export special chars succeeds");
  if ((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr)))
  {
    const dao_json_st *pstContent = dao_json_obj_get(pstJ, "content");
    const char *pcHtml =
        ((NULL != pstContent) && (DAO_JSON_STR == pstContent->eType)) ? pstContent->u.pcStr : "";
    CHECK((NULL != strstr(pcHtml, "<title>ep-&lt;script&gt;&amp;&quot;1</title>")) &&
              (NULL == strstr(pcHtml, "<script>")),
          "W2-05 HTML export escapes <title> special chars");
    dao_json_free(pstJ);
    pstJ = NULL;
  }

  /* W2-07①: decision=定等级 with level=小 returns 等总监批 (not hardcoded 等用户批) */
  eRc = dao__call_tool(
      pstCtx, &stDir, "dao_draft",
      "{\"kind\":\"改卡\",\"card\":\"fa-plan\",\"change\":\"措辞\",\"what\":\"小改定等级测试\","
      "\"content\":\"---\\nid: fa-plan\\nlayer: 法\\ntitle: 制作法微调\\nparent: [dao-root]\\n"
      "uses: []\\nuse_when: 制作\\nnot_when: 无\\nproblem_types: [流程]\\npreconditions:\\n"
      "  - 有方案\\n  - 有素材\\nlifecycle: 在用\\nversion: 1\\n---\\n# 制作法\\n\"}",
      &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "W2-07 draft fa-plan for level test");
  dao__extract_str_field(stOut.pcData, "draft", acDraft, sizeof(acDraft));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"decision\":\"定等级\",\"level\":\"小\"}",
                       acDraft);
  eRc = dao__call_tool(pstCtx, &stDir, "dao_approve", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) &&
            (NULL != strstr(stOut.pcData, "\xe7\xad\x89\xe6\x80\xbb\xe7\x9b\x91\xe6\x89\xb9")),
        "W2-07 decision=定等级 level=小 returns 等总监批");

  /* W2-07④: dao_user_edit invalid action returns DAO_ERR_ARGS */
  CHECK(DAO_ERR_ARGS == dao__call_tool(pstCtx, &stUser, "dao_user_edit",
                                       "{\"action\":\"未知动作\",\"card\":\"qi-render\"}", &stOut,
                                       &stErr),
        "W2-07 dao_user_edit rejects invalid action with DAO_ERR_ARGS");

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_actor_free(&stPost);
  dao_actor_free(&stDir);
  dao_actor_free(&stUser);
  return;
}

static void dao__setup_p6_repo(dm_in const char *pcRoot)
{
  dao_sb_st stP;
  const char *pcCfg = "[storage]\ngit_commit = false\n\n"
                      "[gate]\nepisode_pattern = \"\"\n\n"
                      "[export]\nrole_order = [\"策划\", \"开发\"]\n";
  const char *pcDaoA =
      "---\nid: dao-a\nlayer: 道\ntitle: 架构原则\nparent: []\nuses: []\n"
      "use_when: 系统设计\nnot_when: 无\nproblem_types: [架构]\n"
      "preconditions:\n  - 明确边界\n  - 明确目标\nlifecycle: 在用\nversion: 1\n---\n"
      "# 架构原则\n\n## 原则\n\n稳。\n\n## 执行清单\n\n1. 边界\n2. 约束\n3. 核对\n";
  const char *pcDaoB =
      "---\nid: dao-b\nlayer: 道\ntitle: 视觉原则\nparent: []\nuses: []\n"
      "use_when: 界面风格\nnot_when: 无\nproblem_types: [审美]\n"
      "preconditions:\n  - 明确受众\n  - 明确色板\nlifecycle: 在用\nversion: 1\n---\n"
      "# 视觉原则\n\n## 原则\n\n克制。\n\n## 执行清单\n\n1. 对齐\n2. 对比\n3. 留白\n";
  const char *pcDaoLeaf =
      "---\nid: dao-leaf\nlayer: 道\ntitle: 独立叶子原则\nparent: []\nuses: []\n"
      "use_when: 独立任务\nnot_when: 无\nproblem_types: [独立]\n"
      "preconditions:\n  - 独立条件\n  - 独立目标\nlifecycle: 在用\nversion: 1\n---\n"
      "# 独立叶子原则\n\n## 原则\n\n独立。\n\n## 执行清单\n\n1. 条目一\n2. 条目二\n3. 条目三\n";
  const char *pcFaA =
      "---\nid: fa-a\nlayer: 法\ntitle: 工程方法\nparent: [dao-a]\nuses: []\n"
      "use_when: 代码开发\nnot_when: 无\nproblem_types: [工程]\n"
      "preconditions:\n  - 有详设\n  - 有单测\nlifecycle: 在用\nversion: 1\n---\n"
      "# 工程方法\n\n## 原则\n\n先测。\n\n## 执行清单\n\n1. 设计\n2. 编码\n3. 验收\n";
  const char *pcFaB =
      "---\nid: fa-b\nlayer: 法\ntitle: 视觉方法\nparent: [dao-b]\nuses: []\n"
      "use_when: 原型设计\nnot_when: 无\nproblem_types: [视觉]\n"
      "preconditions:\n  - 有草图\n  - 有规范\nlifecycle: 在用\nversion: 1\n---\n"
      "# 视觉方法\n\n## 原则\n\n简洁。\n\n## 执行清单\n\n1. 线框\n2. 配色\n3. 走查\n";
  const char *pcShu1 =
      "---\nid: shu-a1\nlayer: 术\nmode: 固定\ntitle: 内存安全术\nparent: [fa-a]\nuses: []\n"
      "use_when: 内存管理与泄漏检查\nnot_when: 无\nproblem_types: [内存泄漏, 内存安全]\n"
      "preconditions:\n  - 有源码\n  - 有编译器\nlifecycle: 在用\nversion: 1\n---\n"
      "# 内存安全术\n\n## 原则\n\n零泄漏。\n\n## 执行清单\n\n1. 配对释放\n2. 跑ASan\n3. 查SLUB\n";
  const char *pcShu2 =
      "---\nid: shu-a2\nlayer: 术\nmode: 固定\ntitle: 接口契约术\nparent: [fa-a]\nuses: []\n"
      "use_when: 接口契约校验\nnot_when: 无\nproblem_types: [接口契约]\n"
      "preconditions:\n  - 有契约\n  - 有用例\nlifecycle: 在用\nversion: 1\n---\n"
      "# 接口契约术\n\n## 原则\n\n严守边界。\n\n## 执行清单\n\n1. 验参数\n2. 验错误码\n3. 验回包\n";
  const char *pcShi =
      "---\nid: shi-side\nlayer: 势\nmode: 固定\ntitle: 侧卡规范\nparent: []\nuses: []\n"
      "use_when: 全程辅助\nnot_when: 无\nproblem_types: [协作]\n"
      "preconditions:\n  - 任务开始\n  - 明确分工\nlifecycle: 在用\nversion: 1\n---\n"
      "# 侧卡规范\n\n## 原则\n\n协同。\n\n## 执行清单\n\n1. 同步状态\n";

  dao_sb_init(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", pcRoot);
  dao__write_str_file(stP.pcData, pcCfg);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/p6-flow/dao/public/dao-a.md", pcRoot);
  dao__write_str_file(stP.pcData, pcDaoA);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/p6-flow/dao/public/dao-b.md", pcRoot);
  dao__write_str_file(stP.pcData, pcDaoB);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/p6-flow/dao/public/dao-leaf.md", pcRoot);
  dao__write_str_file(stP.pcData, pcDaoLeaf);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/p6-flow/fa/public/fa-a.md", pcRoot);
  dao__write_str_file(stP.pcData, pcFaA);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/p6-flow/fa/public/fa-b.md", pcRoot);
  dao__write_str_file(stP.pcData, pcFaB);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/p6-flow/shu/public/shu-a1.md", pcRoot);
  dao__write_str_file(stP.pcData, pcShu1);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/p6-flow/shu/public/shu-a2.md", pcRoot);
  dao__write_str_file(stP.pcData, pcShu2);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/p6-flow/shi/public/common/shi-side.md", pcRoot);
  dao__write_str_file(stP.pcData, pcShi);
  dao_sb_free(&stP);
  return;
}

static void dao__test_p6_topdown_and_reuse(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stDev;
  dao_actor_st stPlan;
  dao_actor_st stUser;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_error_st stErr;
  char acT1[64];
  char acT2[64];
  char acT3[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stDev, DAO_ROLE_POST, "开发·alpha", DM_FALSE);
  dao__make_actor(&stPlan, DAO_ROLE_POST, "策划·beta", DM_FALSE);
  dao__make_actor(&stUser, DAO_ROLE_USER, "", DM_TRUE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/p6_art.txt", pcRoot);
  dao__write_str_file(stArt.pcData, "p6 artifact bytes");

  /* P1: explicit flow=往上带 rejected with DAO_ERR_GATE */
  eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                       "{\"episode\":\"P6-01\",\"subtask\":\"底层\",\"goal\":\"测禁用往上带\","
                       "\"kind\":\"固定\",\"flow\":\"往上带\",\"stage\":\"S2\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "P1 rejects explicit flow=往上带 with DAO_ERR_GATE");

  /* P1+P2: fixed defaults to 逐层 + true parent-child link check + dao_back + multi-select */
  eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                       "{\"episode\":\"P6-01\",\"subtask\":\"并发开发\",\"goal\":\"多选与父子链\","
                       "\"kind\":\"固定\",\"stage\":\"S2\"}",
                       &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\xe9\x80\x90\xe5\xb1\x82")),
        "P1 fixed task defaults to top-down (逐层)");
  dao__extract_str_field(stOut.pcData, "task", acT1, sizeof(acT1));

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-a\"}", acT1);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
        "P1 select dao-a");

  /* fa-b is child of dao-b, NOT dao-a -> must be rejected with dao_back hint */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-b\"}", acT1);
  eRc = dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "dao_back")),
        "P1 rejects unrelated child fa-b under dao-a with dao_back hint");

  /* dao_back to 道 -> pick dao-b -> pick fa-b -> auto_skipped [术, 器] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"道\",\"reason\":\"切换分支\"}", acT1);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_back", stArgs.pcData, &stOut, &stErr),
        "P1 dao_back to 道 succeeds");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-b\"}", acT1);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
        "P1 select dao-b after dao_back");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-b\"}", acT1);
  eRc = dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) &&
            (NULL != strstr(stOut.pcData, "\"auto_skipped\":[\"\xe6\x9c\xaf\",\"\xe5\x99\xa8\"]")),
        "P2 fa-b under dao-b auto-skips empty 术 and 器 layers");

  /* Switch back to dao-a -> fa-a -> test >6 batch rejection and 2-card multi-select [shu-a1,
   * shu-a2] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"道\",\"reason\":\"回切工程分支\"}",
                       acT1);
  (void)dao__call_tool(pstCtx, &stDev, "dao_back", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-a\"}", acT1);
  (void)dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-a\"}", acT1);
  (void)dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"shu-a1\",\"shu-a2\",\"shu-a1\","
                       "\"shu-a2\",\"shu-a1\",\"shu-a2\",\"shu-a1\"]}",
                       acT1);
  CHECK(DAO_ERR_GATE == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
        "P2 rejects > 6 cards in one top-down multi-select call");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"shu-a1\",\"shu-a2\"]}", acT1);
  eRc = dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "shu-a1")) &&
            (NULL != strstr(stOut.pcData, "shu-a2")) &&
            (NULL != strstr(stOut.pcData, "\"auto_skipped\":[\"\xe5\x99\xa8\"]")),
        "P2 same-layer multi-select [shu-a1, shu-a2] succeeds & auto-skips empty 器");

  /* Wait briefly then finish T1 with exit_code=0 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"upstream\":\"等待联调环境就绪\"}", acT1);
  (void)dao__call_tool(pstCtx, &stDev, "dao_wait", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acT1,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "P2 finish multi-select fixed task T1");

  /* P2: dao_reuse copies verified chain (including skipped 器) */
  eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                       "{\"episode\":\"P6-01\",\"subtask\":\"并发开发\",\"goal\":\"复用上次链\","
                       "\"kind\":\"固定\",\"stage\":\"S2\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "P2 start T2 for dao_reuse");
  dao__extract_str_field(stOut.pcData, "task", acT2, sizeof(acT2));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"from_task\":\"%s\",\"reason\":\"复用已验证链\"}", acT2, acT1);
  eRc = dao__call_tool(pstCtx, &stDev, "dao_reuse", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "shu-a1")) &&
            (NULL != strstr(stOut.pcData, "shu-a2")),
        "P2 dao_reuse copies full verified multi-card chain");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acT2,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "P2 finish reused task T2");

  /* Retire shu-a2 via user_edit -> dao_reuse must reject retired card in chain */
  CHECK(DAO_ERR_OK ==
            dao__call_tool(pstCtx, &stUser, "dao_user_edit",
                           "{\"action\":\"退役\",\"card\":\"shu-a2\",\"note\":\"测复用拒绝\"}",
                           &stOut, &stErr),
        "P2 retire shu-a2 for reuse rejection test");
  eRc =
      dao__call_tool(pstCtx, &stPlan, "dao_start_task",
                     "{\"episode\":\"P6-01\",\"subtask\":\"并发开发\",\"goal\":\"测复用退役拦截\","
                     "\"kind\":\"固定\",\"stage\":\"S1\"}",
                     &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "P2 start T3 (S1 策划)");
  dao__extract_str_field(stOut.pcData, "task", acT3, sizeof(acT3));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"from_task\":\"%s\",\"reason\":\"尝试复用含退役卡\"}",
                       acT3, acT1);
  CHECK(DAO_ERR_GATE == dao__call_tool(pstCtx, &stPlan, "dao_reuse", stArgs.pcData, &stOut, &stErr),
        "P2 dao_reuse rejects chain containing retired card");

  /* Finish T3 on dao-leaf (auto_skipped [法, 术, 器]) with low effect & problem for export test */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-leaf\"}", acT3);
  eRc = dao__call_tool(pstCtx, &stPlan, "dao_select", stArgs.pcData, &stOut, &stErr);
  CHECK(
      (DAO_ERR_OK == eRc) &&
          (NULL != strstr(stOut.pcData,
                          "\"auto_skipped\":[\"\xe6\xb3\x95\",\"\xe6\x9c\xaf\",\"\xe5\x99\xa8\"]")),
      "P2 dao-leaf auto-skips all 3 empty lower layers");

  /* P4: backfill checklist mandatory marks & effect<=3 non-empty problem gate */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"缺清单回填\","
                       "\"evidence\":[\"%s\"],\"effect\":5}",
                       acT3, stArt.pcData);
  CHECK(DAO_ERR_GATE ==
            dao__call_tool(pstCtx, &stPlan, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P4 backfill rejects missing checklist marks");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"重叠清单回填\","
                       "\"evidence\":[\"%s\"],\"effect\":5,\"checklist\":{\"dao-leaf\":[1,2]},"
                       "\"not_applicable\":{\"dao-leaf\":[2]}}",
                       acT3, stArt.pcData);
  CHECK(DAO_ERR_GATE ==
            dao__call_tool(pstCtx, &stPlan, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P4 backfill rejects overlapping checklist and not_applicable items");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"低效空问题测试\","
                       "\"evidence\":[\"%s\"],\"effect\":2,"
                       "\"marks\":{\"dao-leaf\":[1,2]},\"not_applicable\":{\"dao-leaf\":[3]},"
                       "\"problem\":{\"phenomenon\":\"\"}}",
                       acT3, stArt.pcData);
  CHECK(DAO_ERR_GATE ==
            dao__call_tool(pstCtx, &stPlan, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P4 backfill rejects effect<=3 with empty problem phenomenon");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"低效带问题回填\","
                       "\"evidence\":[\"%s\"],\"effect\":2,"
                       "\"marks\":{\"dao-leaf\":[1,2]},\"not_applicable\":{\"dao-leaf\":[3]},"
                       "\"problems\":[{\"phenomenon\":\"策划边界模糊\",\"reason\":\"卡里没写\","
                       "\"card\":\"dao-leaf\",\"answers\":{\"visible\":\"可复现\","
                       "\"scope\":\"局部\",\"bottom_line\":\"无\",\"card_itself\":true}}]}",
                       acT3, stArt.pcData);
  CHECK(DAO_ERR_OK ==
            dao__call_tool(pstCtx, &stPlan, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P4 backfill accepts marks + not_applicable + non-empty problems array with answers");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"]}", acT3, stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPlan, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "P4 finish T3 succeeds");

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_actor_free(&stDev);
  dao_actor_free(&stPlan);
  dao_actor_free(&stUser);
  return;
}

static void dao__test_p6_gates_rated_export(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stDev;
  dao_actor_st stDir;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_error_st stErr;
  char acTask[64];
  char acJudg[64];
  int iRun = 0;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stDev, DAO_ROLE_POST, "开发·alpha", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/p6_art.txt", pcRoot);

  /* P4: dao_skip & dao_nocard >= 0.6 match open pending judgment (not_by = self) */
  eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                       "{\"episode\":\"P6-02\",\"subtask\":\"内存安全术\","
                       "\"goal\":\"内存管理与泄漏检查\",\"kind\":\"固定\",\"stage\":\"S2\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "P4 start high-match skip task");
  dao__extract_str_field(stOut.pcData, "task", acTask, sizeof(acTask));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-a\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-a\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"尝试跳过高匹配内存安全术\"}",
                       acTask);
  eRc = dao__call_tool(pstCtx, &stDev, "dao_skip", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"need_approval\":true")) &&
            (NULL != strstr(stOut.pcData, "\"judgment_opened\":true")),
        "P4 dao_skip opens pending judgment when top_match >= 0.6");
  dao__extract_str_field(stOut.pcData, "judgment", acJudg, sizeof(acJudg));
  CHECK('\0' != acJudg[0], "P4 dao_skip returns judgment id");
  eRc = dao__call_tool(pstCtx, &stDir, "dao_judgments", "{}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, acJudg)) &&
            (NULL != strstr(stOut.pcData, "开发·alpha")),
        "P4 skip pending judgment records not_by=post in queue");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理跳层挂起测试\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_abandon", stArgs.pcData, &stOut, &stErr);

  /* Same high-match check on dao_nocard */
  eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                       "{\"episode\":\"P6-02\",\"subtask\":\"内存安全术\","
                       "\"goal\":\"内存管理与泄漏检查\",\"kind\":\"固定\",\"stage\":\"S2\"}",
                       &stOut, &stErr);
  dao__extract_str_field(stOut.pcData, "task", acTask, sizeof(acTask));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-a\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-a\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"术\",\"query\":\"内存\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_search", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-a1\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"rejected\":{\"shu-a1\":\"想自己写不用这张卡\"}}", acTask);
  eRc = dao__call_tool(pstCtx, &stDev, "dao_nocard", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"need_approval\":true")) &&
            (NULL != strstr(stOut.pcData, "\"judgment_opened\":true")),
        "P4 dao_nocard opens pending judgment when top_match >= 0.6");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理无卡挂起测试\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_abandon", stArgs.pcData, &stOut, &stErr);

  /* P4 rated anti-inflation: 7 self-only tasks on dao-leaf (no external review) stays 试行 */
  for (iRun = 0; iRun < 7; iRun++)
  {
    (void)dao__call_tool(
        pstCtx, &stDev, "dao_start_task",
        "{\"episode\":\"P6-03\",\"subtask\":\"独立自评\",\"goal\":\"验未评不转正\","
        "\"kind\":\"固定\",\"stage\":\"S2\"}",
        &stOut, &stErr);
    dao__extract_str_field(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-leaf\"}", acTask);
    (void)dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acTask,
                         stArt.pcData);
    (void)dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr);
  }
  eRc = dao__call_tool(pstCtx, &stDir, "dao_cards", "{\"query\":\"dao-leaf\"}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\xe8\xaf\x95\xe8\xa1\x8c")),
        "P4 self-only 7x uses without external review keeps dao-leaf in 试行");
  eRc = dao__call_tool(pstCtx, &stDev, "dao_search",
                       "{\"query\":\"独立叶子原则\",\"layer\":\"道\"}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "dao-leaf")),
        "P4 unrated card not hidden by hide_weak=true in dao_search");

  /* P6: grouped export (stage x role) + net duration + rework/revision candidates */
  eRc = dao__call_tool(pstCtx, &stDir, "dao_export", "{\"episode\":\"P6-01\",\"format\":\"html\"}",
                       &stOut, &stErr);
  {
    const char *pcData = (NULL != stOut.pcData) ? stOut.pcData : "";
    const char *pcG1 = strstr(pcData, "S1 \xc2\xb7 \xe7\xad\x96\xe5\x88\x92");
    const char *pcG2 = strstr(pcData, "S2 \xc2\xb7 \xe5\xbc\x80\xe5\x8f\x91");
    CHECK((DAO_ERR_OK == eRc) && (NULL != pcG1) && (NULL != pcG2) && (pcG1 < pcG2) &&
              (NULL != strstr(pcData, "\xe5\x87\x80\xe8\x80\x97\xe6\x97\xb6")) &&
              (NULL != strstr(pcData, "\xe6\x9c\xac\xe6\x9c\x9f\xe5\x8e\x9f\xe5\x9c\xb0"
                                      "\xe6\x94\xb9\xe5\x8d\xa1")) &&
              (NULL == strstr(pcData, "http://")) && (NULL == strstr(pcData, "https://")),
          "P6 HTML export groups S1·策划 before S2·开发, shows 净耗时 & rework candidates, 0 URLs");
  }
  eRc = dao__call_tool(pstCtx, &stDir, "dao_export", "{\"episode\":\"P6-01\",\"format\":\"md\"}",
                       &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != stOut.pcData) &&
            (NULL != strstr(stOut.pcData, "## S1 \xc2\xb7 \xe7\xad\x96\xe5\x88\x92")) &&
            (NULL != strstr(stOut.pcData, "## S2 \xc2\xb7 \xe5\xbc\x80\xe5\x8f\x91")) &&
            (NULL != strstr(stOut.pcData, "\xe5\x87\x80\xe8\x80\x97\xe6\x97\xb6")) &&
            (NULL != strstr(stOut.pcData, "## \xe6\x9c\xac\xe6\x9c\x9f\xe5\x8e\x9f\xe5\x9c\xb0"
                                          "\xe6\x94\xb9\xe5\x8d\xa1")),
        "P6 MD export groups stage x role, shows 净耗时 & rework candidates");

  /* P5: domain-neutral default config + real repo code-flow vs video-flow separation */
  {
    dao_config_st stDef;
    char acRepo[1024];
    (void)dao_config_default(&stDef);
    CHECK((3u == stDef.stProblems.stVisible.uLen) &&
              (0 == strcmp(stDef.stProblems.stVisible.ppcItems[0], "\xe9\x9a\x90\xe8\x94\xbd")) &&
              (3u == stDef.stProblems.stScope.uLen) &&
              (0 == strcmp(stDef.stProblems.stScope.ppcItems[0], "\xe5\xb1\x80\xe9\x83\xa8")),
          "P5 default config problems.visible/scope are domain-neutral");
    dao_config_free(&stDef);
    if ((DM_OK == dao_plat_getenv("DAO_TEST_REPO_ROOT", acRepo, sizeof(acRepo))) &&
        ('\0' != acRepo[0]))
    {
      dao_config_st stCode;
      dao_config_st stVid;
      if (DAO_ERR_OK == dao_config_load(acRepo, "code-flow", &stCode, &stErr))
      {
        CHECK(
            (3u == stCode.stProblems.stVisible.uLen) &&
                (0 == strcmp(stCode.stProblems.stVisible.ppcItems[2], "\xe9\x98\xbb\xe6\x96\xad")),
            "P5 code-flow inherits neutral problems.visible");
        dao_config_free(&stCode);
      }
      if (DAO_ERR_OK == dao_config_load(acRepo, "video-flow", &stVid, &stErr))
      {
        CHECK((3u == stVid.stProblems.stVisible.uLen) &&
                  (0 == strcmp(stVid.stProblems.stVisible.ppcItems[0], "\xe7\x9c\x8b\xe4\xb8\x8d"
                                                                       "\xe5\x87\xba")) &&
                  (3u == stVid.stProblems.stScope.uLen) &&
                  (0 == strcmp(stVid.stProblems.stScope.ppcItems[2], "\xe6\x95\xb4\xe6\x9c\x9f")),
              "P5 video-flow overrides problems.visible/scope cleanly");
        dao_config_free(&stVid);
      }
    }
  }

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_actor_free(&stDev);
  dao_actor_free(&stDir);
  return;
}

static void dao__test_p6_round1_fixes(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stDev;
  dao_actor_st stDir;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_error_st stErr;
  char acTask[64];
  char acJudg[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stDev, DAO_ROLE_POST, "开发·alpha", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/p6_art.txt", pcRoot);

  /* P6-03: auto_reuse on retired-card chain fails BEFORE emitting task_started -> no orphan lock */
  eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                       "{\"episode\":\"P6-R1\",\"subtask\":\"并发开发\","
                       "\"goal\":\"测预校验防孤儿自锁\",\"kind\":\"固定\",\"stage\":\"S2\","
                       "\"auto_reuse\":true}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "P6-03 auto_reuse on retired chain rejected before task_started");

  /* Same actor in same episode can immediately start a clean task (proves zero orphan task!) */
  eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                       "{\"episode\":\"P6-R1\",\"subtask\":\"双格式回归\","
                       "\"goal\":\"验清单对象映射与多问题\",\"kind\":\"固定\",\"stage\":\"S2\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "P6-03 next start_task succeeds with zero orphan self-lock");
  dao__extract_str_field(stOut.pcData, "task", acTask, sizeof(acTask));

  /* P6-04: malformed cards[] elements rejected with DAO_ERR_ARGS */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-leaf\",123]}", acTask);
  CHECK(DAO_ERR_ARGS == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
        "P6-04 rejects non-string/non-object element in cards[]");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[{\"reason\":\"缺卡号\"}]}", acTask);
  CHECK(DAO_ERR_ARGS == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
        "P6-04 rejects object without card field in cards[]");

  /* P6-04: selecting DAO_LAYER_SHI side card reports status=选卡中 & next_layer=道 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"shi-side\"}", acTask);
  eRc = dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"status\":\"选卡中\"")) &&
            (NULL != strstr(stOut.pcData, "\"next_layer\":\"道\"")),
        "P6-04 side card select preserves accurate status=选卡中 & next_layer=道");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-leaf\"}", acTask);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
        "P6-01 select dao-leaf");

  /* P6-01: object-map checklist with false/invalid keys rejected; valid object-map passes */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"达到\",\"result\":\"测对象false不计覆盖\","
      "\"evidence\":[\"%s\"],\"effect\":5,"
      "\"checklist\":{\"dao-leaf\":{\"1\":true,\"2\":true,\"3\":false,\"foo\":true,\"99\":true}}}",
      acTask, stArt.pcData);
  CHECK(DAO_ERR_GATE ==
            dao__call_tool(pstCtx, &stDev, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P6-01 object-map checklist rejects false/invalid/out-of-range keys as uncovered");

  /* P6-02: reject pure string, string array, missing phenomenon, and mixed junk array */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"测纯字符串问题拦截\","
      "\"evidence\":[\"%s\"],\"effect\":2,"
      "\"checklist\":{\"dao-leaf\":{\"1\":true,\"2\":true,\"3\":true}},\"problem\":\"纯字符串\"}",
      acTask, stArt.pcData);
  CHECK(DAO_ERR_GATE ==
            dao__call_tool(pstCtx, &stDev, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P6-02 rejects pure string problem");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"测缺phenomenon对象拦截\","
      "\"evidence\":[\"%s\"],\"effect\":2,"
      "\"checklist\":{\"dao-leaf\":{\"1\":true,\"2\":true,\"3\":true}},"
      "\"problem\":{\"note\":\"无现象字段\"}}",
      acTask, stArt.pcData);
  CHECK(DAO_ERR_GATE ==
            dao__call_tool(pstCtx, &stDev, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P6-02 rejects problem object missing phenomenon");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"测字符串数组问题拦截\","
                       "\"evidence\":[\"%s\"],\"effect\":2,"
                       "\"checklist\":{\"dao-leaf\":{\"1\":true,\"2\":true,\"3\":true}},"
                       "\"problems\":[\"坏了\"]}",
                       acTask, stArt.pcData);
  CHECK(DAO_ERR_GATE ==
            dao__call_tool(pstCtx, &stDev, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P6-02 rejects string-array problems");

  /* P6-01 + P6-02 green path: object-map checklist + not_applicable + 2-item problems[] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"对象清单与双问题回填\","
      "\"evidence\":[\"%s\"],\"effect\":2,"
      "\"checklist\":{\"dao-leaf\":{\"1\":true,\"2\":true}},"
      "\"not_applicable\":{\"dao-leaf\":{\"3\":true}},"
      "\"problems\":[{\"phenomenon\":\"多问题第一条\",\"reason\":\"卡里没写\","
      "\"card\":\"dao-leaf\",\"answers\":{\"visible\":\"可复现\",\"scope\":\"局部\","
      "\"bottom_line\":\"无\",\"card_itself\":true}},"
      "{\"phenomenon\":\"多问题第二条\",\"reason\":\"卡里没写\","
      "\"card\":\"dao-leaf\",\"answers\":{\"visible\":\"可复现\",\"scope\":\"局部\","
      "\"bottom_line\":\"无\",\"card_itself\":true}}]}",
      acTask, stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P6-01+02 object-map checklist/not_applicable + 2-item problems[] backfill succeeds");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"]}", acTask, stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "P6-01+02 finish task succeeds");

  /* Verify object-map marks folded (ticked=2, applicable=2) AND both problems persisted */
  eRc = dao_sheet_read(pstCtx, &stDir, "P6-R1", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"ticked\":2")) &&
            (NULL != strstr(stOut.pcData, "\"applicable\":2")) &&
            (NULL != strstr(stOut.pcData, "多问题第一条")) &&
            (NULL != strstr(stOut.pcData, "多问题第二条")),
        "P6-01+02 folded sheet preserves object-map ticked=2/applicable=2 AND both problems");

  /* P6-05: skip judgment approved -> auto-skips empty downstream 器 so task can finish */
  eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                       "{\"episode\":\"P6-R1\",\"subtask\":\"内存安全术\","
                       "\"goal\":\"内存管理与泄漏检查\",\"kind\":\"固定\",\"stage\":\"S2\"}",
                       &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "P6-05 start high-match skip task");
  dao__extract_str_field(stOut.pcData, "task", acTask, sizeof(acTask));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-a\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-a\"}", acTask);
  (void)dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"申请批准跳术层测试\"}", acTask);
  eRc = dao__call_tool(pstCtx, &stDev, "dao_skip", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"judgment_opened\":true")),
        "P6-05 dao_skip opens pending judgment");
  dao__extract_str_field(stOut.pcData, "judgment", acJudg, sizeof(acJudg));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"judgment\":\"%s\",\"answer\":{\"agree\":true},\"note\":\"批准跳过术层\"}",
      acJudg);
  eRc = dao__call_tool(pstCtx, &stDir, "dao_judge", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"auto_skipped\":[\"器\"]")),
        "P6-05 dao_judge approving skip auto-skips empty downstream 器");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acTask,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "P6-05 task finishes immediately after approved skip + auto_skipped 器");

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_actor_free(&stDev);
  dao_actor_free(&stDir);
  return;
}

static void dao__test_six_principles(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;

  dao__make_tmp_path("dao_p6_test", &stRoot);
  dao__setup_p6_repo(stRoot.pcData);
  if (DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "p6-flow", &pstCtx, &stErr))
  {
    dao__test_p6_topdown_and_reuse(pstCtx, stRoot.pcData);
    dao__test_p6_gates_rated_export(pstCtx, stRoot.pcData);
    dao__test_p6_round1_fixes(pstCtx, stRoot.pcData);
    dao_ctx_free(pstCtx);
  }
  else
  {
    CHECK(DM_FALSE, "P6 ctx open succeeds");
  }
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

static void dao__test_tc13_empty_pattern(void)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stPost;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_tmp_path("dao_ep_empty", &stRoot);
  dao_sb_init(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_str_file(stP.pcData,
                      "[storage]\ngit_commit = false\n[gate]\nepisode_pattern = \"\"\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/dao/public/dao-a.md", stRoot.pcData);
  dao__write_str_file(stP.pcData,
                      "---\nid: dao-a\nlayer: 道\ntitle: A\nparent: []\nuses: []\n"
                      "use_when: x\nnot_when: y\nproblem_types: [z]\npreconditions: [p]\n"
                      "lifecycle: 在用\nversion: 1\n---\n# A\n");
  dao__make_actor(&stPost, DAO_ROLE_POST, "岗·alpha", DM_FALSE);
  dao_sb_init(&stOut);
  if (DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr))
  {
    eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                         "{\"episode\":\"随便写的\",\"subtask\":\"测试\",\"goal\":\"测试空正则\","
                         "\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-DAO-13 empty episode_pattern does not block freeform episode");
    dao_ctx_free(pstCtx);
  }
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stOut);
  dao_sb_free(&stP);
  dao_actor_free(&stPost);
  return;
}

static void dao__test_usage_notices_and_3k_brief(void)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_sb_st stState;
  dao_sb_st stRoster;
  dao_sb_st stMissing;
  dao_sb_st stBigText;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stPost;
  dao_actor_st stDir;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acTask1[128];
  char acTask2[128];
  char acTask3[128];
  char acTaskRed[128];
  size_t uIdx = 0u;

  dao__make_tmp_path("dao_3k_brief", &stRoot);
  dao_sb_init(&stP);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  dao_sb_init(&stState);
  dao_sb_init(&stRoster);
  dao_sb_init(&stMissing);
  dao_sb_init(&stBigText);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_str_file(stP.pcData,
                      "[storage]\ngit_commit = false\n[gate]\nepisode_pattern = \"\"\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/dao/public/dao-a.md", stRoot.pcData);
  dao__write_str_file(stP.pcData,
                      "---\nid: dao-a\nlayer: 道\ntitle: 测试道卡\nparent: []\nuses: []\n"
                      "use_when: 通用编码测试\nnot_when: 无\nproblem_types: [测试]\n"
                      "preconditions: [前提一, 前提二]\nlifecycle: 在用\nversion: 1\n---\n"
                      "# 测试道卡\n## 执行清单\n- [ ] 检查项一\n- [ ] 检查项二\n- [ ] 检查项三\n");
  (void)dao_sb_appendf(&stArt, "%s/deliverable.txt", stRoot.pcData);
  dao__write_str_file(stArt.pcData, "deliverable ok\n");
  (void)dao_sb_appendf(&stState, "%s/SESSION_STATE.md", stRoot.pcData);
  (void)dao_sb_append(&stBigText, "# 波次恢复状态\n");
  for (uIdx = 0u; uIdx < 36u; uIdx++)
  {
    (void)dao_sb_appendf(
        &stBigText,
        "- 中文段落%02zu：用于验证多字节UTF-8摘要截断边界安全，确保不把任何汉字从中间劈开。\n",
        uIdx);
  }
  dao__write_str_file(stState.pcData, stBigText.pcData);
  (void)dao_sb_appendf(&stRoster, "%s/ROSTER.md", stRoot.pcData);
  dao__write_str_file(stRoster.pcData, "# 花名册\n- 核心·P3-A\n");
  (void)dao_sb_appendf(&stMissing, "%s/NO_SUCH_STATE.md", stRoot.pcData);

  dao__make_actor(&stPost, DAO_ROLE_POST, "核心·P3-A", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监", DM_FALSE);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "3k-brief ctx open succeeds");
  if (NULL != pstCtx)
  {
    /* 1. dao_finish 未上报水位 -> USAGE_UNREPORTED */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_start_task",
                             "{\"episode\":\"ep-3l\",\"subtask\":\"子任务一\",\"goal\":\"测未报水位\","
                             "\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "finish-notice task1 start");
    dao__extract_str_field(stOut.pcData, "task", acTask1, sizeof(acTask1));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-a\",\"task\":\"%s\"}", acTask1);
    (void)dao__call_tool(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-a\",\"reason\":\"选定测试道卡\"}",
                         acTask1);
    (void)dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}",
                         acTask1, stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"notices\":[")) &&
              (NULL != strstr(stOut.pcData, "USAGE_UNREPORTED:")) &&
              (NULL == strstr(stOut.pcData, "HANDOVER_RECOMMENDED:")),
          "dao_finish without usage emits USAGE_UNREPORTED notice");

    /* 2. dao_finish 绿区已上报 (peak>0, compact==0) -> notices 空数组 */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_start_task",
                             "{\"episode\":\"ep-3l\",\"subtask\":\"子任务二\",\"goal\":\"测绿区水位\","
                             "\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "finish-notice task2 start");
    dao__extract_str_field(stOut.pcData, "task", acTask2, sizeof(acTask2));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-a\",\"task\":\"%s\"}", acTask2);
    (void)dao__call_tool(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-a\",\"reason\":\"选定测试道卡\"}",
                         acTask2);
    (void)dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs, "{\"task\":\"%s\",\"peak_context\":42000,\"compact_count\":0,\"turns\":4}",
        acTask2);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr),
          "finish-notice task2 green usage");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}",
                         acTask2, stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"notices\":[]")) &&
              (NULL == strstr(stOut.pcData, "USAGE_UNREPORTED:")) &&
              (NULL == strstr(stOut.pcData, "HANDOVER_RECOMMENDED:")),
          "dao_finish with green usage emits empty notices");

    /* 2b. compact_count = 1 / 2 / 4 均不触发 HANDOVER_RECOMMENDED（finish + status --brief 双端） */
    {
      static const uint32 s_au32BelowRed[3] = {1u, 2u, 4u};
      size_t uCase = 0u;
      for (uCase = 0u; uCase < 3u; uCase++)
      {
        char acTaskMid[128];
        dao_json_st *pstDocMid = NULL;
        const dao_json_st *pstMdMid = NULL;
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(
            &stArgs,
            "{\"episode\":\"ep-3l\",\"subtask\":\"非红区折叠%u\",\"goal\":\"测compact=%u不误报红区\","
            "\"kind\":\"固定\"}",
            (unsigned)s_au32BelowRed[uCase], (unsigned)s_au32BelowRed[uCase]);
        CHECK(DAO_ERR_OK ==
                  dao__call_tool(pstCtx, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr),
              "below-red task start");
        dao__extract_str_field(stOut.pcData, "task", acTaskMid, sizeof(acTaskMid));
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-a\",\"task\":\"%s\"}", acTaskMid);
        (void)dao__call_tool(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs,
                             "{\"task\":\"%s\",\"card\":\"dao-a\",\"reason\":\"选定测试道卡\"}",
                             acTaskMid);
        (void)dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(
            &stArgs, "{\"task\":\"%s\",\"peak_context\":95000,\"compact_count\":%u,\"turns\":10}",
            acTaskMid, (unsigned)s_au32BelowRed[uCase]);
        CHECK(DAO_ERR_OK ==
                  dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr),
              "below-red task usage");
        eRc = dao__call_tool(pstCtx, &stPost, "dao_status", "{\"brief\":true}", &stOut, &stErr);
        CHECK((DAO_ERR_OK == eRc) &&
                  (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDocMid, &stErr)),
              "below-red status brief returns valid JSON");
        if (NULL != pstDocMid)
        {
          pstMdMid = dao_json_obj_get(pstDocMid, "brief_md");
          CHECK((NULL != pstMdMid) && (DAO_JSON_STR == pstMdMid->eType) &&
                    (NULL == strstr(pstMdMid->u.pcStr, "HANDOVER_RECOMMENDED")) &&
                    (NULL != strstr(stOut.pcData, "\"overweight\":true")),
                "compact 1/2/4 keeps overweight=true without HANDOVER_RECOMMENDED in status brief");
          dao_json_free(pstDocMid);
        }
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}",
                             acTaskMid, stArt.pcData);
        eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
        CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"notices\":[]")) &&
                  (NULL == strstr(stOut.pcData, "HANDOVER_RECOMMENDED:")) &&
                  (NULL == strstr(stOut.pcData, "USAGE_UNREPORTED:")),
              "compact 1/2/4 does not trigger HANDOVER_RECOMMENDED in dao_finish");
      }
    }

    /* 3. dao_finish 红区 (compact_count=5) -> HANDOVER_RECOMMENDED */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_start_task",
                             "{\"episode\":\"ep-3l\",\"subtask\":\"子任务三\",\"goal\":\"测红区换班\","
                             "\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "finish-notice task3 start");
    dao__extract_str_field(stOut.pcData, "task", acTask3, sizeof(acTask3));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-a\",\"task\":\"%s\"}", acTask3);
    (void)dao__call_tool(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-a\",\"reason\":\"选定测试道卡\"}",
                         acTask3);
    (void)dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs, "{\"task\":\"%s\",\"peak_context\":185000,\"compact_count\":5,\"turns\":20}",
        acTask3);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr),
          "finish-notice task3 red usage");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}",
                         acTask3, stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "HANDOVER_RECOMMENDED:")) &&
              (NULL == strstr(stOut.pcData, "USAGE_UNREPORTED:")),
          "dao_finish in red zone emits HANDOVER_RECOMMENDED notice");

    /* 4. dao_status --brief 携带 state_file + roster_file + 红区告警 + <=3072 UTF-8 安全 */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_start_task",
                             "{\"episode\":\"ep-3l\",\"subtask\":\"红区进行中\","
                             "\"goal\":\"验证断点恢复胶囊携带红区告警与状态摘要\",\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "brief red task start");
    dao__extract_str_field(stOut.pcData, "task", acTaskRed, sizeof(acTaskRed));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs, "{\"task\":\"%s\",\"peak_context\":192000,\"compact_count\":5,\"turns\":18}",
        acTaskRed);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_usage", stArgs.pcData, &stOut, &stErr),
          "brief red task usage");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"brief\":true,\"state_file\":\"%s\",\"roster_file\":\"%s\"}",
                         stState.pcData, stRoster.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
    {
      dao_json_st *pstDoc = NULL;
      const dao_json_st *pstMd = NULL;
      const dao_json_st *pstSf = NULL;
      const dao_json_st *pstRf = NULL;
      CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr)),
            "dao_status brief with state_file & roster_file returns valid JSON");
      if (NULL != pstDoc)
      {
        pstMd = dao_json_obj_get(pstDoc, "brief_md");
        pstSf = dao_json_obj_get(pstDoc, "state_file");
        pstRf = dao_json_obj_get(pstDoc, "roster_file");
        CHECK((NULL != pstSf) && (DAO_JSON_STR == pstSf->eType) &&
                  (0 == strcmp(pstSf->u.pcStr, stState.pcData)),
              "dao_status brief JSON includes state_file");
        CHECK((NULL != pstRf) && (DAO_JSON_STR == pstRf->eType) &&
                  (0 == strcmp(pstRf->u.pcStr, stRoster.pcData)),
              "dao_status brief JSON includes roster_file");
        CHECK((NULL != pstMd) && (DAO_JSON_STR == pstMd->eType) && (pstMd->uStrLen <= 3072u) &&
                  (DM_TRUE == dao_utf8_valid(pstMd->u.pcStr, pstMd->uStrLen)),
              "dao_status brief_md <= 3072 bytes and valid UTF-8");
        CHECK((NULL != pstMd) && (NULL != strstr(pstMd->u.pcStr, "HANDOVER_RECOMMENDED")) &&
                  (NULL != strstr(pstMd->u.pcStr, stRoster.pcData)) &&
                  (NULL != strstr(pstMd->u.pcStr, stState.pcData)) &&
                  (NULL != strstr(pstMd->u.pcStr, "波次恢复状态")),
              "dao_status brief_md includes HANDOVER_RECOMMENDED, roster pointer and state excerpt");
        dao_json_free(pstDoc);
      }
    }

    /* 5. dao_status --brief 缺失 state_file -> (missing)，存在不可读 -> (unreadable)，短文件尾残 UTF-8 安全修剪 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"brief\":true,\"state_file\":\"%s\"}", stMissing.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
    {
      dao_json_st *pstDoc = NULL;
      const dao_json_st *pstMd = NULL;
      CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr)),
            "dao_status brief with missing state_file does not error");
      if (NULL != pstDoc)
      {
        pstMd = dao_json_obj_get(pstDoc, "brief_md");
        CHECK((NULL != pstMd) && (DAO_JSON_STR == pstMd->eType) &&
                  (NULL != strstr(pstMd->u.pcStr, "(missing)")),
              "dao_status brief_md gently marks missing state_file");
        dao_json_free(pstDoc);
      }
    }
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"brief\":true,\"state_file\":\"%s\"}", stRoot.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
    {
      dao_json_st *pstDoc = NULL;
      const dao_json_st *pstMd = NULL;
      CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr)),
            "dao_status brief with unreadable dir state_file does not error");
      if (NULL != pstDoc)
      {
        pstMd = dao_json_obj_get(pstDoc, "brief_md");
        CHECK((NULL != pstMd) && (DAO_JSON_STR == pstMd->eType) &&
                  (NULL != strstr(pstMd->u.pcStr, "(unreadable)")),
              "dao_status brief_md marks existing unreadable state_file as (unreadable)");
        dao_json_free(pstDoc);
      }
    }
    {
      dao_sb_st stTruncUtf8;
      static const char s_acHalfUtf8[] = "短状态摘要\xe4\xb8"; /* 尾字节残缺 3B UTF-8 */
      dao_json_st *pstDoc = NULL;
      const dao_json_st *pstMd = NULL;
      dao_sb_init(&stTruncUtf8);
      (void)dao_sb_appendf(&stTruncUtf8, "%s/SHORT_TRUNC.md", stRoot.pcData);
      (void)dm_fs_write_atomic(stTruncUtf8.pcData, s_acHalfUtf8, sizeof(s_acHalfUtf8) - 1u, 0644);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"brief\":true,\"state_file\":\"%s\"}", stTruncUtf8.pcData);
      eRc = dao__call_tool(pstCtx, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
      CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr)),
            "dao_status brief with <=900B trailing partial UTF-8 returns valid JSON");
      if (NULL != pstDoc)
      {
        pstMd = dao_json_obj_get(pstDoc, "brief_md");
        CHECK((NULL != pstMd) && (DAO_JSON_STR == pstMd->eType) &&
                  (DM_TRUE == dao_utf8_valid(pstMd->u.pcStr, pstMd->uStrLen)) &&
                  (NULL != strstr(pstMd->u.pcStr, "短状态摘要")),
              "dao_status brief trims trailing partial UTF-8 even for <=900B state_file");
        dao_json_free(pstDoc);
      }
      dao_sb_free(&stTruncUtf8);
    }

    /* 6. 超大中文负载压力验证：3072 字节硬上限 + UTF-8 安全截断不劈字 */
    for (uIdx = 0u; uIdx < 20u; uIdx++)
    {
      dao_actor_st stWorker;
      char acWorkerName[64];
      (void)snprintf(acWorkerName, sizeof(acWorkerName), "核心·压测%02zu", uIdx);
      dao__make_actor(&stWorker, DAO_ROLE_POST, acWorkerName, DM_FALSE);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"episode\":\"ep-3l\",\"subtask\":\"批量并发子任务%02zu\","
          "\"goal\":\"验证大量中文开放任务与状态摘要共同挤压超过三千字节上限时的安全截断行为%02zu\","
          "\"kind\":\"固定\"}",
          uIdx, uIdx);
      CHECK(DAO_ERR_OK ==
                dao__call_tool(pstCtx, &stWorker, "dao_start_task", stArgs.pcData, &stOut, &stErr),
            "stress worker start_task succeeds");
      dao_actor_free(&stWorker);
    }
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"brief\":true,\"state_file\":\"%s\",\"roster_file\":\"%s\"}",
                         stState.pcData, stRoster.pcData);
    eRc = dao__call_tool(pstCtx, &stDir, "dao_status", stArgs.pcData, &stOut, &stErr);
    {
      dao_json_st *pstDoc = NULL;
      const dao_json_st *pstMd = NULL;
      CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr)),
            "dao_status brief stress returns valid JSON");
      if (NULL != pstDoc)
      {
        pstMd = dao_json_obj_get(pstDoc, "brief_md");
        CHECK((NULL != pstMd) && (DAO_JSON_STR == pstMd->eType) && (pstMd->uStrLen > 2048u) &&
                  (pstMd->uStrLen <= 3072u) &&
                  (DM_TRUE == dao_utf8_valid(pstMd->u.pcStr, pstMd->uStrLen)) &&
                  (NULL != strstr(pstMd->u.pcStr, "...(truncated)")) &&
                  (NULL != strstr(pstMd->u.pcStr, "HANDOVER_RECOMMENDED")),
              "dao_status brief stress uses >2KiB..<=3072B cap with valid UTF-8 & top handover");
        dao_json_free(pstDoc);
      }
    }

    dao_ctx_free(pstCtx);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stP);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_sb_free(&stState);
  dao_sb_free(&stRoster);
  dao_sb_free(&stMissing);
  dao_sb_free(&stBigText);
  dao_actor_free(&stPost);
  dao_actor_free(&stDir);
  return;
}

/* 0.2.1 DAO-018: 同层追加 select、select_chain 一步选链、view --expand-must 12KB 上限、finish --quick */
static void dao__test_v021_select_chain_and_quick(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArt;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev;
  dao_error_st stErr;
  char acTask1[64];
  char acTask2[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_tmp_path("dao_v021_sel", &stRoot);
  dao__setup_fixture_repo(stRoot.pcData);
  /* 添加一张第二法卡 fa-b 挂在 dao-root 下，以及 must_read */
  {
    dao_sb_st stP;
    dao_sb_init(&stP);
    (void)dao_sb_appendf(&stP, "%s/yong/test-flow/fa/public/fa-b.md", stRoot.pcData);
    dao__write_str_file(
        stP.pcData,
        "---\nid: fa-b\nlayer: 法\nmode: 固定\ntitle: 第二法卡\nparent: [dao-root]\n"
        "must_read: [dao-root]\nuse_when: 补充法\nnot_when: 无\nproblem_types: [渲染]\n"
        "preconditions: [a, b]\nlifecycle: 在用\nversion: 1\n---\n# 第二法卡\n\n"
        "## 执行清单\n- [ ] 核对1\n- [ ] 核对2\n");
    dao_sb_free(&stP);
  }
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/v021_out.txt", stRoot.pcData);
  dao__write_str_file(stArt.pcData, "v021 quick output");
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao__make_actor(&stDev, DAO_ROLE_POST, "开发·v021", DM_FALSE);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "v021 open ctx ok");
  if (NULL != pstCtx)
  {
    /* 1. dao_view expand_must=true 展开 must_read */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_view",
                         "{\"id\":\"fa-b\",\"expand_must\":true}", &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "must_read_expanded")) &&
              (NULL != strstr(stOut.pcData, "dao-root")),
          "DAO-018 dao_view expand_must returns must_read_expanded with dao-root");

    /* 2. 同层分次追加 select + auto_skip_cleared */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                         "{\"episode\":\"v21-001\",\"subtask\":\"同层追加\","
                         "\"goal\":\"测试同层二次选卡不报错\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-018 start task1 ok");
    dao__extract_str_field(stOut.pcData, "task", acTask1, sizeof(acTask1));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-root\",\"preconditions\":[1,2]}",
                         acTask1);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
          "DAO-018 select dao-root ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-b\",\"preconditions\":[1,2]}",
                         acTask1);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
          "DAO-018 select fa-b (auto-skips 术/器) ok");
    /* 再次在法层追加 fa-plan（有下挂 shu-cut），应自动清掉 auto_skip 并允许追加！ */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"fa-plan\",\"preconditions\":[1,2]}",
                         acTask1);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
          "DAO-018 same-layer append fa-plan succeeds without layer rejection");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"shu-cut\",\"preconditions\":[1,2]}",
                         acTask1);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
          "DAO-018 selecting shu-cut after auto_skip_cleared succeeds");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"qi-render\",\"preconditions\":[1,2]}",
                         acTask1);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_select", stArgs.pcData, &stOut, &stErr),
          "DAO-018 selecting qi-render succeeds");
    /* finish quick=true 一步交回 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"result\":\"quick ok\","
                         "\"outputs\":[\"%s\"]}",
                         acTask1, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-018 dao_finish quick=true succeeds in one step");

    /* 3. dao_select_chain 一步原子选齐四层链 */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                         "{\"episode\":\"v21-002\",\"subtask\":\"一步选链\","
                         "\"goal\":\"测试 select_chain 一次选齐四层\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-018 start task2 ok");
    dao__extract_str_field(stOut.pcData, "task", acTask2, sizeof(acTask2));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\",\"qi-render\"],"
        "\"preconditions\":[1,2]}",
        acTask2);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "qi-render")) &&
              (NULL != strstr(stOut.pcData, "\xe5\xbe\x85\xe5\x9b\x9e\xe5\xa1\xab")),
          "DAO-018 dao_select_chain selects 4-layer chain atomically in 1 call");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}", acTask2,
                         stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-018 finish after select_chain succeeds");
    dao_ctx_free(pstCtx);
  }
  dao_actor_free(&stDev);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stArt);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* DAO-041: select_chain 禁止自动跳过带门禁中间层（防跳层绕过门禁 + 合法直通不误杀） */
static void dao__test_dao041_select_chain_skip_gate(void)
{
  dao_sb_st stRoot;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stP;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acTaskA[64];
  char acTaskC1[64];
  char acTaskC2[64];
  char acTaskFa[64];

  dao__make_tmp_path("dao_041_sc_guard", &stRoot);
  dao__setup_fixture_repo(stRoot.pcData);
  dao_sb_init(&stP);

  /* 场景 A/B 卡片：dao-root -> fa-plan -> shu-gated (带 gates) -> qi-gated-child */
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/shu/public/shu-gated.md", stRoot.pcData);
  dao__write_str_file(
      stP.pcData,
      "---\nid: shu-gated\nlayer: 术\nmode: 固定\ntitle: 带门禁选镜术\n"
      "parent: [fa-plan]\ngates: [G-no-watermark, G-material-blacklist]\n"
      "use_when: 选镜取材\nnot_when: 无\nproblem_types: [水印]\n"
      "preconditions: [a, b]\nlifecycle: 在用\nversion: 1\n---\n"
      "# 带门禁选镜术\n\n## 执行清单\n- [ ] 检查无水印\n- [ ] 检查黑名单\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/qi/public/qi-gated-child.md", stRoot.pcData);
  dao__write_str_file(
      stP.pcData,
      "---\nid: qi-gated-child\nlayer: 器\nmode: 固定\ntitle: 素材库工具\n"
      "parent: [shu-gated]\nuse_when: 检索素材\nnot_when: 无\nproblem_types: [水印]\n"
      "preconditions: [a, b]\nlifecycle: 在用\nversion: 1\n---\n"
      "# 素材库工具\n\n## 执行清单\n- [ ] 登记来源\n");

  /* 场景 C1 卡片：dao-root -> fa-direct (无术子卡) -> qi-direct (直挂法卡) */
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/fa/public/fa-direct.md", stRoot.pcData);
  dao__write_str_file(
      stP.pcData,
      "---\nid: fa-direct\nlayer: 法\nmode: 固定\ntitle: 直通法卡\n"
      "parent: [dao-root]\nuse_when: 直通\nnot_when: 无\nproblem_types: [流程]\n"
      "preconditions: [a, b]\nlifecycle: 在用\nversion: 1\n---\n"
      "# 直通法卡\n\n## 执行清单\n- [ ] 执行\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/qi/public/qi-direct.md", stRoot.pcData);
  dao__write_str_file(
      stP.pcData,
      "---\nid: qi-direct\nlayer: 器\nmode: 固定\ntitle: 直通器卡\n"
      "parent: [fa-direct]\nuse_when: 直通工具\nnot_when: 无\nproblem_types: [流程]\n"
      "preconditions: [a, b]\nlifecycle: 在用\nversion: 1\n---\n"
      "# 直通器卡\n\n## 执行清单\n- [ ] 运行\n");

  /* 场景 C2（对齐 code-flow 拓扑）：fa-plan 下另有无门禁 shu-cut -> qi-render（已有），
   * 虽然 fa-plan 下存在旁支带门禁卡 shu-gated，但 qi-render 挂在无门禁 shu-cut 下，
   * 不应误杀 [dao-root, fa-plan, qi-render]！ */

  /* 额外场景：跳带门禁的法层 fa-gated -> shu-under-fa-gated */
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/fa/public/fa-gated.md", stRoot.pcData);
  dao__write_str_file(
      stP.pcData,
      "---\nid: fa-gated\nlayer: 法\nmode: 固定\ntitle: 带门禁法卡\n"
      "parent: [dao-root]\ngates: [G-fa-hard]\nuse_when: 法门禁\nnot_when: 无\n"
      "problem_types: [流程]\npreconditions: [a, b]\nlifecycle: 在用\nversion: 1\n---\n"
      "# 带门禁法卡\n\n## 执行清单\n- [ ] 核对门禁\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/shu/public/shu-under-fa-gated.md", stRoot.pcData);
  dao__write_str_file(
      stP.pcData,
      "---\nid: shu-under-fa-gated\nlayer: 术\nmode: 固定\ntitle: 法门禁下术卡\n"
      "parent: [fa-gated]\nuse_when: 执行\nnot_when: 无\nproblem_types: [流程]\n"
      "preconditions: [a, b]\nlifecycle: 在用\nversion: 1\n---\n"
      "# 法门禁下术卡\n\n## 执行清单\n- [ ] 落实\n");

  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao__make_actor(&stDev, DAO_ROLE_POST, "画面·guard", DM_FALSE);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "DAO-041 open ctx ok");
  if (NULL != pstCtx)
  {
    /* 场景 A：传 [dao-root, fa-plan, qi-gated-child] 跳过带门禁 shu-gated，必须拦截且零落账 */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                         "{\"episode\":\"sc41-001\",\"subtask\":\"跳层拦截测试\","
                         "\"goal\":\"验证 select_chain 禁止跳过带门禁术层\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-041 start taskA ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskA, sizeof(acTaskA));

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"qi-gated-child\"],"
        "\"preconditions\":[1,2]}",
        acTaskA);
    dao_err_clear(&stErr);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "DAO-041 Scenario A: skipping gated shu layer returns DAO_ERR_GATE");
    CHECK(NULL != strstr(stErr.acMessage, "SELECT_CHAIN_SKIP_GATED_LAYER"),
          "DAO-041 Scenario A: error message contains SELECT_CHAIN_SKIP_GATED_LAYER");
    CHECK(NULL != strstr(stErr.acMessage, "shu-gated"),
          "DAO-041 Scenario A: error message names gated intermediate card shu-gated");

    /* 校验零落账：dao_status 仍处于道层，且未写入 dao-root / fa-plan / qi-gated-child / auto_skip */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTaskA);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_status", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL == strstr(stOut.pcData, "dao-root")) &&
              (NULL == strstr(stOut.pcData, "fa-plan")) &&
              (NULL == strstr(stOut.pcData, "qi-gated-child")),
          "DAO-041 Scenario A: rejected select_chain performs zero event writes");

    /* 场景 B：同一任务补齐 [dao-root, fa-plan, shu-gated, qi-gated-child] 后成功通过 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-gated\",\"qi-gated-child\"],"
        "\"preconditions\":[1,2]}",
        acTaskA);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "shu-gated")) &&
              (NULL != strstr(stOut.pcData, "qi-gated-child")),
          "DAO-041 Scenario B: complete 4-layer chain with shu-gated succeeds");

    /* 场景 C1：中间层无子卡且下层直挂上层 [dao-root, fa-direct, qi-direct] 合法直通 */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                         "{\"episode\":\"sc41-002\",\"subtask\":\"合法直通无术子卡\","
                         "\"goal\":\"验证无术子卡直挂法卡时跨层仍通过\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-041 start taskC1 ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskC1, sizeof(acTaskC1));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-direct\",\"qi-direct\"],"
        "\"preconditions\":[1,2]}",
        acTaskC1);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "qi-direct")),
          "DAO-041 Scenario C1: direct fa->qi without gated intermediate succeeds");

    /* 场景 C2：中间层承接桥 shu-cut 无门禁（即便同法卡下有旁支带门禁卡 shu-gated），
     * 传 [dao-root, fa-plan, qi-render] 保持兼容不误杀（对齐 code-flow / video-flow AE 场景） */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                         "{\"episode\":\"sc41-003\",\"subtask\":\"合法直通无门禁桥接\","
                         "\"goal\":\"验证无门禁桥接链不被旁支带门禁卡误杀\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-041 start taskC2 ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskC2, sizeof(acTaskC2));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"qi-render\"],"
        "\"preconditions\":[1,2]}",
        acTaskC2);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "qi-render")),
          "DAO-041 Scenario C2: ungated bridge fa-plan->qi-render is not false-positived");

    /* 额外场景：跳过带门禁的法层 [dao-root, shu-under-fa-gated] 同样被拦截且零落账 */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                         "{\"episode\":\"sc41-004\",\"subtask\":\"跳过带门禁法层\","
                         "\"goal\":\"验证跳过带门禁法层同样被拦截\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-041 start taskFa ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskFa, sizeof(acTaskFa));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"shu-under-fa-gated\"],"
        "\"preconditions\":[1,2]}",
        acTaskFa);
    dao_err_clear(&stErr);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "SELECT_CHAIN_SKIP_GATED_LAYER")) &&
              (NULL != strstr(stErr.acMessage, "fa-gated")),
          "DAO-041 skipping gated fa layer returns DAO_ERR_GATE naming fa-gated");

    dao_ctx_free(pstCtx);
  }
  dao_actor_free(&stDev);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stP);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* DAO-050: A7 (dao_view 默认剥离 Mermaid, full=true 保留) + B5 (阴类 select_chain 检查点 & 免先 view 豁免) */
static void dao__test_dao050_a7_b5(void)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stArt;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acTaskFixed[64];
  char acTaskInnov[64];
  char acTaskSingle[64];
  const char *pcMermaidCard =
      "---\nid: fa-mermaid\nlayer: 法\nmode: 固定\ntitle: 含图法卡\nparent: [dao-root]\n"
      "uses: []\nuse_when: 流程可视化\nnot_when: 无\nproblem_types: [流程]\n"
      "preconditions:\n  - 明确步骤\n  - 明确角色\nlifecycle: 在用\nversion: 1\n---\n"
      "# 含图法卡\n\n## 原则\n先定边界再画图。\n\n## 做法\n开始步骤。\n\n"
      "```mermaid\ngraph TD\n  A[Start] --> B[End]\n```\n\n"
      "```c\nint x = 42;\n```\n\n结束步骤。\n\n"
      "## 执行清单\n1. 步骤一\n2. 步骤二\n3. 步骤三\n";
  const char *pcInnovFa =
      "---\nid: fa-innov\nlayer: 法\nmode: 创新\ntitle: 创新法卡\nparent: [dao-root]\n"
      "uses: []\nuse_when: 创新探索\nnot_when: 无\nproblem_types: [探索]\n"
      "preconditions:\n  - 明确方向\n  - 明确风险\nlifecycle: 在用\nversion: 1\n---\n"
      "# 创新法卡\n\n## 原则\n先看全卡再选。\n\n## 执行清单\n1. 探索一\n2. 探索二\n3. 探索三\n";

  dao__make_tmp_path("dao_050_a7_b5", &stRoot);
  dao__setup_fixture_repo(stRoot.pcData);
  dao_sb_init(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/fa/public/fa-mermaid.md", stRoot.pcData);
  dao__write_str_file(stP.pcData, pcMermaidCard);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/fa/public/fa-innov.md", stRoot.pcData);
  dao__write_str_file(stP.pcData, pcInnovFa);

  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/out_050.txt", stRoot.pcData);
  dao__write_str_file(stArt.pcData, "dao-050 deliverable ok\n");
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao__make_actor(&stDev, DAO_ROLE_POST, "开发·d50", DM_FALSE);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "DAO-050 A7/B5 open ctx ok");
  if (NULL != pstCtx)
  {
    /* A7.1: dao_view 默认剥离 Mermaid（保留普通代码块 & 不改磁盘原件），mermaid_omitted=true */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_view", "{\"id\":\"fa-mermaid\"}", &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"mermaid_omitted\":true")) &&
              (NULL != strstr(stOut.pcData,
                              "<!-- [mermaid omitted; pass full=true / --full to view] -->")) &&
              (NULL == strstr(stOut.pcData, "graph TD")) &&
              (NULL != strstr(stOut.pcData, "int x = 42;")),
          "DAO-050 A7 default dao_view strips mermaid block, sets mermaid_omitted=true, keeps C code block");

    /* A7.2: dao_view full=true 保留完整 Mermaid 图，mermaid_omitted=false */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_view", "{\"id\":\"fa-mermaid\",\"full\":true}",
                         &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"mermaid_omitted\":false")) &&
              (NULL != strstr(stOut.pcData, "graph TD")) &&
              (NULL != strstr(stOut.pcData, "A[Start] --> B[End]")),
          "DAO-050 A7 dao_view full=true preserves full mermaid diagram & mermaid_omitted=false");

    /* A7.3: 无 Mermaid 的普通卡默认 view 返回 mermaid_omitted=false */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_view", "{\"id\":\"dao-root\"}", &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"mermaid_omitted\":false")),
          "DAO-050 A7 card without mermaid returns mermaid_omitted=false");

    /* A7.4: 验证磁盘原文件 0 字节被改动 */
    {
      char *pcDisk = NULL;
      size_t uDiskLen = 0u;
      dao_sb_clear(&stP);
      (void)dao_sb_appendf(&stP, "%s/yong/test-flow/fa/public/fa-mermaid.md", stRoot.pcData);
      CHECK((DM_OK == dm_fs_read_file(stP.pcData, 65536u, &pcDisk, &uDiskLen)) &&
                (uDiskLen == strlen(pcMermaidCard)) &&
                (0 == memcmp(pcDisk, pcMermaidCard, uDiskLen)),
            "DAO-050 A7 disk card file remains byte-for-byte unchanged");
      dm_free(pcDisk);
    }

    /* B5.1: 阴类（mode: 固定）经 dao_select_chain 选中免先 view -> 附精简 checkpoints 且 finish MATCH */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                         "{\"episode\":\"d50-001\",\"subtask\":\"阴类一键链\","
                         "\"goal\":\"验证固定卡 select_chain 附检查点且豁免未看先选\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-050 B5 start fixed chain task ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskFixed, sizeof(acTaskFixed));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\",\"qi-render\"]}",
        acTaskFixed);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"checkpoints\":[")) &&
              (NULL != strstr(stOut.pcData, "\"preconditions_count\":2")) &&
              (NULL != strstr(stOut.pcData, "\"via_chain_fixed\":true")),
          "DAO-050 B5 select_chain returns compact checkpoints for fixed cards");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}",
                         acTaskFixed, stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"claim_vs_actual\":\"MATCH\"")) &&
              (NULL == strstr(stOut.pcData, "SELECTED_WITHOUT_VIEW")),
          "DAO-050 B5 fixed select_chain exempts SELECTED_WITHOUT_VIEW (claim_vs_actual=MATCH)");

    /* B5.2: 阳类（mode: 创新）即便走 select_chain 未先 view 仍严格报 SELECTED_WITHOUT_VIEW */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                         "{\"episode\":\"d50-002\",\"subtask\":\"阳类创新链\","
                         "\"goal\":\"验证创新卡未先看卡仍严格报错\",\"kind\":\"创新\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-050 B5 start innovative task ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskInnov, sizeof(acTaskInnov));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-innov\"],"
        "\"preconditions\":[1,2],\"reason\":\"探索新方案验证\",\"expected\":\"通过\"}",
        acTaskInnov);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-050 B5 innovative select_chain ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"result\":\"完成创新验证\","
        "\"evidence\":[\"%s\"],\"effect\":5,"
        "\"checklist\":{\"dao-root\":[1,2,3],\"fa-innov\":[1,2,3]}}",
        acTaskInnov, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDev, "dao_backfill", stArgs.pcData, &stOut, &stErr),
          "DAO-050 B5 innovative backfill ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"]}", acTaskInnov,
                         stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"claim_vs_actual\":\"MISMATCH\"")) &&
              (NULL != strstr(stOut.pcData, "SELECTED_WITHOUT_VIEW:fa-innov")),
          "DAO-050 B5 innovative card without view still triggers SELECTED_WITHOUT_VIEW:fa-innov");

    /* B5.3: 单步 dao_select（哪怕是固定卡）未先 view 仍严格报 SELECTED_WITHOUT_VIEW */
    eRc = dao__call_tool(pstCtx, &stDev, "dao_start_task",
                         "{\"episode\":\"d50-003\",\"subtask\":\"单步选卡严检\","
                         "\"goal\":\"验证单步 dao_select 未先看卡仍报偏差\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-050 B5 start single-select task ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskSingle, sizeof(acTaskSingle));
    dao__select_chain(pstCtx, &stDev, acTaskSingle, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}",
                         acTaskSingle, stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stDev, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"claim_vs_actual\":\"MISMATCH\"")) &&
              (NULL != strstr(stOut.pcData, "SELECTED_WITHOUT_VIEW:dao-root")),
          "DAO-050 B5 single-step dao_select without view still triggers SELECTED_WITHOUT_VIEW");

    dao_ctx_free(pstCtx);
  }
  dao_actor_free(&stDev);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stArt);
  dao_sb_free(&stP);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

static bool_t dao__run_git_in(dm_in const char *pcDir, dm_in const char *const *ppcArgv)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcCwd = pcDir;
  stCfg.u32TimeoutMs = 10000u;
  stCfg.uMaxOutBytes = 64u * 1024u;
  if ((0 == dao_plat_spawn_sync(&stCfg, &stRes)) && (DM_FALSE == stRes.bTimedOut) &&
      (0 == stRes.i64ExitCode))
  {
    bOk = DM_TRUE;
  }
  dao_spawn_res_free(&stRes);
  return bOk;
}

static void dao__test_dao072_a5_qc_exemption(void)
{
  dao_sb_st stRoot;
  dao_sb_st stGitRepo;
  dao_sb_st stNoGitDir;
  dao_sb_st stArt;
  dao_sb_st stP;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stTester;
  dao_actor_st stQaR2;
  dao_actor_st stQaDirty;
  dao_actor_st stQaOpen;
  dao_actor_st stQaNoGit;
  dao_actor_st stQaLegacy;
  dao_actor_st stDevA;
  dao_actor_st stDevASpoof;
  dao_actor_st stDevB;
  dao_actor_st stTestA;
  char acTaskQc[64];
  char acTaskQa[64];
  char acTaskDirty[64];
  char acTaskOpen[64];
  char acTaskNoGit[64];
  char acTaskDev1[64];
  char acTaskDev2[64];
  char acTaskTestA[64];
  dao_err_code_et eRc = DAO_ERR_OK;
  const char *apcGitInit[] = {"git", "init", NULL};
  const char *apcGitEmail[] = {"git", "config", "user.email", "dao072@test.local", NULL};
  const char *apcGitName[] = {"git", "config", "user.name", "dao072", NULL};
  const char *apcGitAdd[] = {"git", "add", "README.md", "src/foo.c", NULL};
  const char *apcGitCommit[] = {"git", "commit", "-m", "init", NULL};

  dao__make_tmp_path("dao_a5_root", &stRoot);
  dao__make_tmp_path("dao_a5_git", &stGitRepo);
  dao__make_tmp_path("dao_a5_nogit", &stNoGitDir);
  dao_sb_init(&stArt);
  dao_sb_init(&stP);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);

  dao__setup_fixture_repo(stRoot.pcData);
  (void)dm_fs_mkdir_p(stGitRepo.pcData, 0755);
  (void)dm_fs_mkdir_p(stNoGitDir.pcData, 0755);

  (void)dao_sb_appendf(&stP, "%s/README.md", stGitRepo.pcData);
  dao__write_str_file(stP.pcData, "clean repo\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/src/foo.c", stGitRepo.pcData);
  dao__write_str_file(stP.pcData, "int clean_fn(void) { return 0; }\n");
  CHECK(DM_TRUE == dao__run_git_in(stGitRepo.pcData, apcGitInit), "A5 fixture git init ok");
  CHECK(DM_TRUE == dao__run_git_in(stGitRepo.pcData, apcGitEmail), "A5 fixture git email ok");
  CHECK(DM_TRUE == dao__run_git_in(stGitRepo.pcData, apcGitName), "A5 fixture git name ok");
  CHECK(DM_TRUE == dao__run_git_in(stGitRepo.pcData, apcGitAdd), "A5 fixture git add ok");
  CHECK(DM_TRUE == dao__run_git_in(stGitRepo.pcData, apcGitCommit), "A5 fixture git commit ok");

  (void)dao_sb_appendf(&stArt, "%s/a5_artifact.txt", stRoot.pcData);
  dao__write_str_file(stArt.pcData, "a5 verified output\n");

  dao__make_actor(&stTester, DAO_ROLE_POST, "测试·W1", DM_FALSE);
  dao__make_actor(&stQaR2, DAO_ROLE_QC, "质检·R2", DM_FALSE);
  dao__make_actor(&stQaDirty, DAO_ROLE_QC, "质检·Dirty", DM_FALSE);
  dao__make_actor(&stQaOpen, DAO_ROLE_QC, "质检·Open", DM_FALSE);
  dao__make_actor(&stQaNoGit, DAO_ROLE_QC, "质检·NoGit", DM_FALSE);
  dao__make_actor(&stQaLegacy, DAO_ROLE_QC, "质检·Legacy", DM_FALSE);
  dao__make_actor(&stDevA, DAO_ROLE_POST, "核心·A", DM_FALSE);
  dao__make_actor(&stDevASpoof, DAO_ROLE_QC, "核心·A", DM_FALSE);
  dao__make_actor(&stDevB, DAO_ROLE_POST, "核心·B", DM_FALSE);
  dao__make_actor(&stTestA, DAO_ROLE_POST, "测试·A", DM_FALSE);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "A5 dao_ctx_open ok");
  if (NULL != pstCtx)
  {
    /* 准备同阶段被审任务 T_qc（测试·W1, ep-072, 验） */
    eRc = dao__call_tool(pstCtx, &stTester, "dao_start_task",
                         "{\"episode\":\"ep-072\",\"subtask\":\"回归测试\","
                         "\"goal\":\"跑完单测与真机验证\",\"kind\":\"固定\",\"stage\":\"验\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "A5 start T_qc ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQc, sizeof(acTaskQc));
    dao__select_chain(pstCtx, &stTester, acTaskQc, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}",
                         acTaskQc, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stTester, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "A5 finish T_qc ok");

    /* A5-1 正向：质检·R2 在干净 git 仓 finish 自身只读 QA 任务后审他人 T_qc 放行 */
    eRc = dao__call_tool(pstCtx, &stQaR2, "dao_start_task",
                         "{\"episode\":\"ep-072\",\"subtask\":\"独立盲审\","
                         "\"goal\":\"只读终审验证\",\"kind\":\"固定\",\"stage\":\"验\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "A5-1 start T_qa ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQaR2, acTaskQa, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stGitRepo.pcData);
    eRc = dao__call_tool(pstCtx, &stQaR2, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"git_diff_probed\":true")) &&
              (NULL != strstr(stOut.pcData, "\"git_diff_files\":[]")),
          "A5-1 finish T_qa records git_diff_probed=true & empty git_diff_files");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"独立只读终审通过\"}",
                         acTaskQc);
    eRc = dao__call_tool(pstCtx, &stQaR2, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "A5-1 read-only QC reviews other task in same episode/stage PASS");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTaskQa);
    eRc = dao__call_tool(pstCtx, &stQaR2, "dao_trace", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"git_diff_probed\":true")) &&
              (NULL != strstr(stOut.pcData, "\"git_diff_files\":[]")),
          "A5-1 dao_trace exposes git_diff_probed=true & git_diff_files");

    /* A5-2 负向：质检·R2 严禁自审本人任务 T_qa */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"尝试自审\"}",
                         acTaskQa);
    eRc = dao__call_tool(pstCtx, &stQaR2, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_PERMISSION == eRc) &&
              (NULL != strstr(stErr.acMessage, "self-review forbidden (A-5)")),
          "A5-2 QC still forbidden from reviewing own task");

    /* A5-4 负向：未交账的质检·Open 直接 review 严拦 */
    eRc = dao__call_tool(pstCtx, &stQaOpen, "dao_start_task",
                         "{\"episode\":\"ep-072\",\"subtask\":\"未完终审\","
                         "\"goal\":\"验证未finish拦截\",\"kind\":\"固定\",\"stage\":\"验\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "A5-4 start T_qa_open ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskOpen, sizeof(acTaskOpen));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"未交账先审\"}",
                         acTaskQc);
    eRc = dao__call_tool(pstCtx, &stQaOpen, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_PERMISSION == eRc) &&
              (NULL != strstr(stErr.acMessage, "finish read-only QC task")) &&
              (NULL != strstr(stErr.acMessage, acTaskOpen)),
          "A5-4 unfinished QC task blocked fail-closed");

    /* A5-5 负向：施工/测试岗互审 & 改 --role 质检冒充同名岗位均严拦 */
    eRc = dao__call_tool(pstCtx, &stDevA, "dao_start_task",
                         "{\"episode\":\"ep-072\",\"subtask\":\"开发模块A\","
                         "\"goal\":\"实现功能A\",\"kind\":\"固定\",\"stage\":\"做\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "A5-5 start T_dev1 ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskDev1, sizeof(acTaskDev1));
    dao__select_chain(pstCtx, &stDevA, acTaskDev1, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskDev1, stArt.pcData, stGitRepo.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDevA, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "A5-5 finish T_dev1 ok");

    eRc = dao__call_tool(pstCtx, &stDevB, "dao_start_task",
                         "{\"episode\":\"ep-072\",\"subtask\":\"开发模块B\","
                         "\"goal\":\"实现功能B\",\"kind\":\"固定\",\"stage\":\"做\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "A5-5 start T_dev2 ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskDev2, sizeof(acTaskDev2));
    dao__select_chain(pstCtx, &stDevB, acTaskDev2, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskDev2, stArt.pcData, stGitRepo.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stDevB, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "A5-5 finish T_dev2 ok");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"施工互审\"}",
                         acTaskDev2);
    eRc = dao__call_tool(pstCtx, &stDevA, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "A5-5 dev post reviewing peer dev in same stage blocked");

    eRc = dao__call_tool(pstCtx, &stDevASpoof, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "A5-5 dev spoofing role=QC with same name blocked");

    eRc = dao__call_tool(pstCtx, &stTestA, "dao_start_task",
                         "{\"episode\":\"ep-072\",\"subtask\":\"测试模块A\","
                         "\"goal\":\"同阶段测试\",\"kind\":\"固定\",\"stage\":\"做\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "A5-5 start T_test_a ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskTestA, sizeof(acTaskTestA));
    dao__select_chain(pstCtx, &stTestA, acTaskTestA, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskTestA, stArt.pcData, stGitRepo.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stTestA, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "A5-5 finish T_test_a ok");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"同阶段测试审开发\"}",
                         acTaskDev2);
    eRc = dao__call_tool(pstCtx, &stTestA, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "A5-5 test post reviewing dev in same stage blocked");

    /* A5-3 负向：脏 git 仓（含 src/foo.c）finish 的质检任务审他人严拦 */
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/src/foo.c", stGitRepo.pcData);
    dao__write_str_file(stP.pcData, "int dirty_fn(void) { return 1; }\n");

    eRc = dao__call_tool(pstCtx, &stQaDirty, "dao_start_task",
                         "{\"episode\":\"ep-072\",\"subtask\":\"脏仓终审\","
                         "\"goal\":\"验证改仓质检被拦\",\"kind\":\"固定\",\"stage\":\"验\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "A5-3 start T_qa_dirty ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskDirty, sizeof(acTaskDirty));
    dao__select_chain(pstCtx, &stQaDirty, acTaskDirty, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskDirty, stArt.pcData, stGitRepo.pcData);
    eRc = dao__call_tool(pstCtx, &stQaDirty, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"git_diff_probed\":true")) &&
              (NULL != strstr(stOut.pcData, "src/foo.c")),
          "A5-3 dirty git repo finish records git_diff_probed=true & src/foo.c");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"脏仓尝试审\"}",
                         acTaskQc);
    eRc = dao__call_tool(pstCtx, &stQaDirty, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_PERMISSION == eRc) && (NULL != strstr(stErr.acMessage, "modified repo")),
          "A5-3 dirty QC task blocked with modified repo");

    /* A5-6 ① 负向：非 git 目录 finish（git_diff_probed=false）严拦 fail-closed */
    eRc = dao__call_tool(pstCtx, &stQaNoGit, "dao_start_task",
                         "{\"episode\":\"ep-072\",\"subtask\":\"非git终审\","
                         "\"goal\":\"验证非git目录fail-closed\",\"kind\":\"固定\",\"stage\":\"验\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "A5-6 start T_qa_nogit ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskNoGit, sizeof(acTaskNoGit));
    dao__select_chain(pstCtx, &stQaNoGit, acTaskNoGit, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskNoGit, stArt.pcData, stNoGitDir.pcData);
    eRc = dao__call_tool(pstCtx, &stQaNoGit, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"git_diff_probed\":false")),
          "A5-6 non-git work_cwd records git_diff_probed=false");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"非git尝试审\"}",
                         acTaskQc);
    eRc = dao__call_tool(pstCtx, &stQaNoGit, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_PERMISSION == eRc) &&
              (NULL != strstr(stErr.acMessage, "lacks verified git_diff_probed=true")),
          "A5-6 non-git QC task blocked fail-closed");

    dao_ctx_free(pstCtx);
    pstCtx = NULL;
  }

  /* A5-6 ② 负向：老账本 trace_snapshot 缺失 git_diff_probed/git_diff_files 严拦 fail-closed */
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/data/records/legacy.jsonl", stRoot.pcData);
  dao__write_str_file(
      stP.pcData,
      "{\"id\":\"E-LEG-1\",\"ts\":1700000001000,\"device\":\"legacy\","
      "\"actor\":{\"role\":\"质检\",\"name\":\"质检·Legacy\",\"platform\":\"test\","
      "\"verified\":false},\"kind\":\"task_started\",\"task\":\"T-LEG-1\","
      "\"data\":{\"episode\":\"ep-072\",\"subtask\":\"老账本终审\",\"goal\":\"验证老账本\","
      "\"kind\":\"固定\",\"stage\":\"验\"}}\n"
      "{\"id\":\"E-LEG-2\",\"ts\":1700000002000,\"device\":\"legacy\","
      "\"actor\":{\"role\":\"质检\",\"name\":\"质检·Legacy\",\"platform\":\"test\","
      "\"verified\":false},\"kind\":\"finished\",\"task\":\"T-LEG-1\","
      "\"data\":{\"outputs\":[]}}\n"
      "{\"id\":\"E-LEG-3\",\"ts\":1700000003000,\"device\":\"legacy\","
      "\"actor\":{\"role\":\"质检\",\"name\":\"质检·Legacy\",\"platform\":\"test\","
      "\"verified\":false},\"kind\":\"trace_snapshot\",\"task\":\"T-LEG-1\","
      "\"data\":{\"task\":\"T-LEG-1\",\"model\":\"legacy\",\"role\":\"质检·Legacy\","
      "\"claim_vs_actual\":\"MATCH\",\"discrepancies\":[],\"compact_count\":0,"
      "\"peak_context\":1000,\"zone\":\"GREEN\"}}\n");

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "A5-6 reopen ctx with legacy ledger ok");
  if (NULL != pstCtx)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"老账本尝试审\"}",
                         acTaskQc);
    eRc = dao__call_tool(pstCtx, &stQaLegacy, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_PERMISSION == eRc) &&
              (NULL != strstr(stErr.acMessage, "lacks verified git_diff_probed=true")),
          "A5-6 legacy ledger trace_snapshot missing git_diff_probed blocked fail-closed");
    dao_ctx_free(pstCtx);
  }

  dao_actor_free(&stTester);
  dao_actor_free(&stQaR2);
  dao_actor_free(&stQaDirty);
  dao_actor_free(&stQaOpen);
  dao_actor_free(&stQaNoGit);
  dao_actor_free(&stQaLegacy);
  dao_actor_free(&stDevA);
  dao_actor_free(&stDevASpoof);
  dao_actor_free(&stDevB);
  dao_actor_free(&stTestA);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stP);
  dao_sb_free(&stArt);
  (void)dm_fs_rm_rf(stGitRepo.pcData);
  (void)dm_fs_rm_rf(stNoGitDir.pcData);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stGitRepo);
  dao_sb_free(&stNoGitDir);
  dao_sb_free(&stRoot);
  return;
}

static void dao__test_dao088_review_and_select_chain(void)
{
  dao_sb_st stRoot;
  dao_sb_st stPath;
  dao_sb_st stArt;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acT1[64];
  char acT2[64];
  char acT3[64];
  char acT4[64];
  char acT5[64];

  dao__make_tmp_path("dao088_eng", &stRoot);
  dao_sb_init(&stPath);
  dao_sb_init(&stArt);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao__make_actor(&stPost, DAO_ROLE_POST, "研发·088", DM_FALSE);
  dao__make_actor(&stQc, DAO_ROLE_QC, "质检·088", DM_FALSE);

  (void)dao_sb_appendf(&stPath, "%s/ti/config.toml", stRoot.pcData);
  dao__write_str_file(stPath.pcData,
                      "[storage]\ngit_commit = false\n\n"
                      "[problems]\nbottom_line = [\"密钥泄漏\", \"底线红线\"]\n\n"
                      "[gate]\nepisode_pattern = \"\"\n");
  dao_sb_clear(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/yong/r88-flow/dao/public/dao-r88.md", stRoot.pcData);
  dao__write_str_file(stPath.pcData,
                      "---\nid: dao-r88\nlayer: 道\nmode: 固定\ntitle: 原则\nparent: []\n"
                      "uses: []\nuse_when: 通用\nnot_when: 无\nproblem_types: [测试]\n"
                      "preconditions:\n  - c1\nlifecycle: 在用\nversion: 1\n---\n"
                      "# 原则\n\n## 原则\n稳。\n\n## 执行清单\n1. 对齐\n");
  dao_sb_clear(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/yong/r88-flow/fa/public/fa-r88.md", stRoot.pcData);
  dao__write_str_file(stPath.pcData,
                      "---\nid: fa-r88\nlayer: 法\nmode: 固定\ntitle: 方法\nparent: [dao-r88]\n"
                      "uses: []\nuse_when: 通用\nnot_when: 无\nproblem_types: [测试]\n"
                      "preconditions:\n  - c1\nlifecycle: 在用\nversion: 1\n---\n"
                      "# 方法\n\n## 原则\n稳。\n\n## 执行清单\n1. 拆步\n");
  dao_sb_clear(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/yong/r88-flow/shu/public/shu-r88.md", stRoot.pcData);
  dao__write_str_file(stPath.pcData,
                      "---\nid: shu-r88\nlayer: 术\nmode: 固定\ntitle: 技法\nparent: [fa-r88]\n"
                      "uses: []\nuse_when: 通用\nnot_when: 无\nproblem_types: [测试]\n"
                      "preconditions:\n  - c1\nlifecycle: 在用\nversion: 1\n---\n"
                      "# 技法\n\n## 原则\n稳。\n\n## 执行清单\n1. 执行\n");
  dao_sb_clear(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/yong/r88-flow/qi/public/qi-r88.md", stRoot.pcData);
  dao__write_str_file(stPath.pcData,
                      "---\nid: qi-r88\nlayer: 器\nmode: 固定\ntitle: 工具\nparent: [shu-r88]\n"
                      "uses: []\nuse_when: 通用\nnot_when: 无\nproblem_types: [测试]\n"
                      "preconditions:\n  - c1\nlifecycle: 在用\nversion: 1\n---\n"
                      "# 工具\n\n## 原则\n稳。\n\n## 执行清单\n1. 运行\n");
  dao_sb_clear(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/yong/r88-flow/shi/public/workflow/shi-r88.md", stRoot.pcData);
  dao__write_str_file(stPath.pcData,
                      "---\nid: shi-r88\nlayer: 势\nmode: 固定\ntitle: 流程势\nparent: []\n"
                      "uses: []\nuse_when: 通用\nnot_when: 无\nproblem_types: [测试]\n"
                      "preconditions:\n  - c1\nlifecycle: 在用\nversion: 1\n---\n"
                      "# 流程势\n\n## 原则\n稳。\n\n## 执行清单\n1. 推进\n");
  (void)dao_sb_appendf(&stArt, "%s/r88_out.txt", stRoot.pcData);
  dao__write_str_file(stArt.pcData, "ok\n");

  eRc = dao_ctx_open(stRoot.pcData, "r88-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "DAO-088 engine fixture open ok");
  if (NULL != pstCtx)
  {
    /* Finish T1 for A-10 problems[] anti-downgrade checks */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_start_task",
                             "{\"episode\":\"R88-01\",\"subtask\":\"t1\",\"goal\":\"测A10\","
                             "\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-088 start T1 ok");
    dao__extract_str_field(stOut.pcData, "task", acT1, sizeof(acT1));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"cards\":[\"dao-r88\",\"fa-r88\",\"shu-r88\",\"qi-r88\"]}",
                         acT1);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &stOut, &stErr),
          "DAO-088 T1 select_chain ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"quick\":true}", acT1,
                         stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-088 T1 finish ok");

    /* A-10 neg 1: problems[1].level == 严重 must block PASS */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"通过\",\"rating\":4,\"problems\":["
        "{\"phenomenon\":\"小问题\",\"reason\":\"卡里没写\",\"level\":\"小\"},"
        "{\"phenomenon\":\"大事故\",\"reason\":\"没照卡做\",\"level\":\"严重\"}]}",
        acT1);
    CHECK(DAO_ERR_GATE == dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "DAO-088 A-10 rejects PASS when problems[1].level=严重");

    /* A-10 neg 2: problems[0].answers.bottom_line != 无 must block PASS */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"通过\",\"rating\":4,\"problems\":["
        "{\"phenomenon\":\"常规现象\",\"reason\":\"卡里没写\","
        "\"answers\":{\"bottom_line\":\"越权写盘\"}}]}",
        acT1);
    CHECK(DAO_ERR_GATE == dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "DAO-088 A-10 rejects PASS when problems[0].answers.bottom_line is non-empty");

    /* A-10 neg 3 (DAO-144 A-5): problems[1].bottom_line_hit=true must block PASS */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"通过\",\"rating\":4,\"problems\":["
        "{\"phenomenon\":\"普通问题\",\"reason\":\"卡里没写\"},"
        "{\"phenomenon\":\"发现密钥泄漏风险\",\"reason\":\"没照卡做\",\"bottom_line_hit\":true}]}",
        acT1);
    CHECK(DAO_ERR_GATE == dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "DAO-144 A-10 rejects PASS when problems[1].bottom_line_hit=true");

    /* A-10 pos (DAO-144 A-5): free-text phenomenon mentioning bottom_line word passes cleanly */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"通过\",\"rating\":4,\"problems\":["
        "{\"phenomenon\":\"已确认无密钥泄漏风险\",\"reason\":\"卡里没写\",\"level\":\"小\","
        "\"answers\":{\"visible\":\"可复现\",\"scope\":\"局部\",\"bottom_line\":\"无\","
        "\"card_itself\":true}}]}",
        acT1);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "DAO-144 A-10 allows PASS for free-text phenomenon without structured bottom_line");

    /* Repeat off-script in problems[1]: seed open off-script on shu-r88 via T2, then hit in T3 problems[1] */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_start_task",
                             "{\"episode\":\"R88-02\",\"subtask\":\"t2\",\"goal\":\"首报没照卡做\","
                             "\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-088 start T2 ok");
    dao__extract_str_field(stOut.pcData, "task", acT2, sizeof(acT2));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"cards\":[\"dao-r88\",\"fa-r88\",\"shu-r88\",\"qi-r88\"]}",
                         acT2);
    (void)dao__call_tool(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"quick\":true}", acT2,
                         stArt.pcData);
    (void)dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":2,\"problems\":["
        "{\"phenomenon\":\"首次没照卡做\",\"reason\":\"没照卡做\",\"card\":\"shu-r88\"}]}",
        acT2);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "DAO-088 T2 initial off-script review ok");

    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_start_task",
                             "{\"episode\":\"R88-03\",\"subtask\":\"t3\",\"goal\":\"复发没照卡做\","
                             "\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-088 start T3 ok");
    dao__extract_str_field(stOut.pcData, "task", acT3, sizeof(acT3));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"cards\":[\"dao-r88\",\"fa-r88\",\"shu-r88\",\"qi-r88\"]}",
                         acT3);
    (void)dao__call_tool(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"quick\":true}", acT3,
                         stArt.pcData);
    (void)dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":2,\"problems\":["
        "{\"phenomenon\":\"次要缺漏\",\"reason\":\"卡里没写\",\"card\":\"fa-r88\"},"
        "{\"phenomenon\":\"再次没照卡做\",\"reason\":\"没照卡做\",\"card\":\"shu-r88\"}]}",
        acT3);
    eRc = dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"reattribution_required\":true")),
          "DAO-088 repeat off-script in problems[1] triggers reattribution_required=true");

    /* E6⑤: select_chain shi-only status check */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_start_task",
                             "{\"episode\":\"R88-04\",\"subtask\":\"t4\",\"goal\":\"测纯势选卡中\","
                             "\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-088 start T4 ok");
    dao__extract_str_field(stOut.pcData, "task", acT4, sizeof(acT4));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"shi-r88\"]}", acT4);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"status\":\"\xe9\x80\x89\xe5\x8d\xa1\xe4\xb8\xad\"")),
          "DAO-088 shi-only select_chain before main layers reports 选卡中");

    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_start_task",
                             "{\"episode\":\"R88-05\",\"subtask\":\"t5\",\"goal\":\"测纯势待回填\","
                             "\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-088 start T5 ok");
    dao__extract_str_field(stOut.pcData, "task", acT5, sizeof(acT5));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"cards\":[\"dao-r88\",\"fa-r88\",\"shu-r88\",\"qi-r88\"]}",
                         acT5);
    (void)dao__call_tool(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"shi-r88\"]}", acT5);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"status\":\"\xe5\xbe\x85\xe5\x9b\x9e\xe5\xa1\xab\"")),
          "DAO-088 shi-only select_chain after all main layers reports 待回填");

    dao_ctx_free(pstCtx);
  }

  dao_actor_free(&stPost);
  dao_actor_free(&stQc);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stArt);
  dao_sb_free(&stPath);
  dao_sb_free(&stRoot);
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

static void dao__test_long_device_e2e(void)
{
  char acOrig[256];
  bool_t bHadOrig = DM_FALSE;
  dao_sb_st stRoot;
  dao_sb_st stDev;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_actor_st stPost;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  char acT[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  memset(acOrig, 0, sizeof(acOrig));
  if (DM_OK == dao_plat_getenv("DAO_DEVICE", acOrig, sizeof(acOrig)))
  {
    bHadOrig = DM_TRUE;
  }
  (void)dm_os_setenv("DAO_DEVICE", "macos-26-arm64-maccloud-runner-0123456789abcde-host-alpha001");

  dao_sb_init(&stDev);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao__make_actor(&stPost, DAO_ROLE_POST, "岗·longdev", DM_FALSE);
  dao__make_tmp_path("dao_long_dev_e2e", &stRoot);
  dao__setup_fixture_repo(stRoot.pcData);

  CHECK((DAO_ERR_OK == dao_records_device_name(&stDev)) && (32u == stDev.uLen),
        "DAO-096 long-device device_name capped to 32 chars");
  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "DAO-096 long-device dao_ctx_open ok");
  if (NULL != pstCtx)
  {
    eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                         "{\"episode\":\"ep-096\",\"subtask\":\"长主机名\","
                         "\"goal\":\"验证60字符设备名端到端\",\"kind\":\"固定\",\"stage\":\"S5\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-096 long-device dao_start_task ok");
    dao__extract_str_field(stOut.pcData, "task", acT, sizeof(acT));
    CHECK((strlen(acT) > 0u) && (strlen(acT) < 63u) && (NULL != stDev.pcData) &&
              (NULL != strstr(acT, stDev.pcData)),
          "DAO-096 long-device generated task id contains 32-char device and fits in char[64]");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"upstream\":\"等待上游\"}", acT);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_wait", stArgs.pcData, &stOut, &stErr),
          "DAO-096 long-device dao_wait ok");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-root\",\"preconditions\":[1,2],"
                         "\"reason\":\"long device e2e\",\"expected\":\"pass\"}",
                         acT);
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
          "DAO-096 long-device dao_select ok");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"长设备名测试清理\"}", acT);
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &stOut, &stErr),
          "DAO-096 long-device dao_abandon ok");

    dao_ctx_free(pstCtx);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stDev);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_actor_free(&stPost);

  if (DM_TRUE == bHadOrig)
  {
    (void)dm_os_setenv("DAO_DEVICE", acOrig);
  }
  else
  {
    (void)dm_os_unsetenv("DAO_DEVICE");
  }
  return;
}

static bool_t dao__tool_has_param(dm_in const dao_tool_spec_st *pstSpec, dm_in const char *pcName)
{
  size_t uIdx = 0u;

  if ((NULL == pstSpec) || (NULL == pcName))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstSpec->uParamLen; uIdx++)
  {
    if ((NULL != pstSpec->pstParams[uIdx].pcName) &&
        (0 == strcmp(pstSpec->pstParams[uIdx].pcName, pcName)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__test_make_symlink_a5(dm_in const char *pcTarget, dm_in const char *pcLink)
{
  dm_fs_st stReq;
  int iRc = 0;

  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_symlink(NULL, &stReq, pcTarget, pcLink, 0, NULL);
  dm_fs_req_cleanup(&stReq);
  return (0 == iRc) ? DM_TRUE : DM_FALSE;
}

static void dao__test_dao121_m4_not_applicable(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArt;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_sb_st stToolsJson;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stPost;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  const dao_tool_spec_st *pstFinSpec = dao_tools_find("dao_finish");
  const dao_tool_spec_st *pstBfSpec = dao_tools_find("dao_backfill");
  char acT1[64];
  char acT2[64];
  char acT3[64];
  char acT4[64];

  /* TC-121-M4a: dao_finish / dao_backfill schema & dao_tools_list_json */
  CHECK((NULL != pstFinSpec) && (DM_TRUE == dao__tool_has_param(pstFinSpec, "not_applicable")),
        "TC-121-M4a dao_finish schema has not_applicable");
  CHECK((NULL != pstBfSpec) && (DM_TRUE == dao__tool_has_param(pstBfSpec, "not_applicable")),
        "TC-121-M4a dao_backfill schema has not_applicable");
  dao_sb_init(&stToolsJson);
  eRc = dao_tools_list_json(DM_FALSE, DAO_ROLE_POST, &stToolsJson);
  CHECK((DAO_ERR_OK == eRc) && (NULL != stToolsJson.pcData) &&
            (NULL != strstr(stToolsJson.pcData, "\"dao_finish\"")) &&
            (NULL != strstr(stToolsJson.pcData, "\"dao_backfill\"")),
        "TC-121-M4a dao_tools_list_json includes dao_finish & dao_backfill");
  dao_sb_free(&stToolsJson);

  dao__make_tmp_path("dao121_m4_root", &stRoot);
  dao_sb_init(&stArt);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao__setup_fixture_repo(stRoot.pcData);
  (void)dao_sb_appendf(&stArt, "%s/m4_out.txt", stRoot.pcData);
  dao__write_str_file(stArt.pcData, "m4 artifact\n");
  dao__make_actor(&stPost, DAO_ROLE_POST, "岗·M4", DM_FALSE);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "TC-121-M4 open ctx ok");
  if (NULL != pstCtx)
  {
    /* TC-121-M4b(1) + M4c: one-step finish with not_applicable */
    eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                         "{\"episode\":\"ep-121\",\"subtask\":\"M4一步交账\","
                         "\"goal\":\"验证一步finish透出not_applicable\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-121-M4b(1) start T1 ok");
    dao__extract_str_field(stOut.pcData, "task", acT1, sizeof(acT1));
    dao__select_chain(pstCtx, &stPost, acT1, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"一步完成\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-root\":[1,2,3],\"fa-plan\":[1,2,3],\"shu-cut\":[1,2,3],"
        "\"qi-render\":[1,3]},\"not_applicable\":{\"qi-render\":[2]}}",
        acT1, stArt.pcData, stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"not_applicable\":{\"qi-render\":[2]}")),
          "TC-121-M4b(1) one-step finish echoes not_applicable");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acT1);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"not_applicable\":{\"qi-render\":[2]}")),
          "TC-121-M4c(1) status exposes one-step not_applicable");
    eRc = dao__call_tool(pstCtx, &stPost, "dao_trace", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"not_applicable\":{\"qi-render\":[2]}")),
          "TC-121-M4c(1) trace exposes one-step not_applicable");

    /* TC-121-M4b(2) + M4c: two-step backfill(not_applicable) -> finish() */
    eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                         "{\"episode\":\"ep-121\",\"subtask\":\"M4两步交账\","
                         "\"goal\":\"验证两步backfill后finish透出not_applicable\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-121-M4b(2) start T2 ok");
    dao__extract_str_field(stOut.pcData, "task", acT2, sizeof(acT2));
    dao__select_chain(pstCtx, &stPost, acT2, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"两步先回填\","
        "\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-root\":[1,2,3],\"fa-plan\":[1,2,3],\"shu-cut\":[1,2,3],"
        "\"qi-render\":[1,3]},\"not_applicable\":{\"qi-render\":[2]}}",
        acT2, stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_backfill", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-121-M4b(2) backfill T2 ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"]}", acT2, stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"not_applicable\":{\"qi-render\":[2]}")),
          "TC-121-M4b(2) two-step finish echoes folded backfill not_applicable");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acT2);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"not_applicable\":{\"qi-render\":[2]}")),
          "TC-121-M4c(2) status exposes two-step not_applicable");
    eRc = dao__call_tool(pstCtx, &stPost, "dao_trace", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"not_applicable\":{\"qi-render\":[2]}")),
          "TC-121-M4c(2) trace exposes two-step not_applicable");

    /* TC-121-M4b(3): conflicting two-step backfill([2]) -> finish([3]) preserves [2] everywhere */
    eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                         "{\"episode\":\"ep-121\",\"subtask\":\"M4冲突两步\","
                         "\"goal\":\"验证冲突两步finish与status/trace一致\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-121-M4b(3) start T3 ok");
    dao__extract_str_field(stOut.pcData, "task", acT3, sizeof(acT3));
    dao__select_chain(pstCtx, &stPost, acT3, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"回填[2]\","
        "\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-root\":[1,2,3],\"fa-plan\":[1,2,3],\"shu-cut\":[1,2,3],"
        "\"qi-render\":[1,3]},\"not_applicable\":{\"qi-render\":[2]}}",
        acT3, stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_backfill", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-121-M4b(3) backfill([2]) ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"not_applicable\":{\"qi-render\":[3]}}", acT3,
        stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"not_applicable\":{\"qi-render\":[2]}")) &&
              (NULL == strstr(stOut.pcData, "\"qi-render\":[3]")),
          "TC-121-M4b(3) conflicting two-step finish echoes folded [2] not [3]");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acT3);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"not_applicable\":{\"qi-render\":[2]}")) &&
              (NULL == strstr(stOut.pcData, "\"qi-render\":[3]")),
          "TC-121-M4b(3) conflicting two-step status keeps [2]");
    eRc = dao__call_tool(pstCtx, &stPost, "dao_trace", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) &&
              (NULL != strstr(stOut.pcData, "\"not_applicable\":{\"qi-render\":[2]}")) &&
              (NULL == strstr(stOut.pcData, "\"qi-render\":[3]")),
          "TC-121-M4b(3) conflicting two-step trace keeps [2]");

    /* TC-121-M4d: absent not_applicable omits key in finish/status/trace */
    eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task",
                         "{\"episode\":\"ep-121\",\"subtask\":\"M4无NA\","
                         "\"goal\":\"验证未传not_applicable不输出空键\",\"kind\":\"固定\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-121-M4d start T4 ok");
    dao__extract_str_field(stOut.pcData, "task", acT4, sizeof(acT4));
    dao__select_chain(pstCtx, &stPost, acT4, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}", acT4,
                         stArt.pcData);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL == strstr(stOut.pcData, "\"not_applicable\"")),
          "TC-121-M4d finish omits not_applicable when empty");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acT4);
    eRc = dao__call_tool(pstCtx, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL == strstr(stOut.pcData, "\"not_applicable\"")),
          "TC-121-M4d status omits not_applicable when empty");
    eRc = dao__call_tool(pstCtx, &stPost, "dao_trace", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL == strstr(stOut.pcData, "\"not_applicable\"")),
          "TC-121-M4d trace omits not_applicable when empty");

    dao_ctx_free(pstCtx);
  }

  dao_actor_free(&stPost);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stArt);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

static void dao__test_dao121_m5_a5_hash_isolation(void)
{
  dao_sb_st stRoot;
  dao_sb_st stRepoA;
  dao_sb_st stRepoB;
  dao_sb_st stArt;
  dao_sb_st stP;
  dao_sb_st stP2;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  dao_actor_st stTester;
  dao_actor_st stQa;
  char acTaskPeer[64];
  char acTaskQa[64];
  const char *apcGitInit[] = {"git", "init", NULL};
  const char *apcGitEmail[] = {"git", "config", "user.email", "dao121@test.local", NULL};
  const char *apcGitName[] = {"git", "config", "user.name", "dao121", NULL};
  const char *apcGitAddAll[] = {"git", "add", ".", NULL};
  const char *apcGitAddFoo[] = {"git", "add", "src/foo.c", NULL};
  const char *apcGitCommit[] = {"git", "commit", "-m", "init", NULL};
  const char *apcGitCommit2[] = {"git", "commit", "-m", "hide-change", NULL};
  const char *apcGitResetHard[] = {"git", "reset", "--hard", "HEAD", NULL};

  dao__make_tmp_path("dao121_m5_root", &stRoot);
  dao__make_tmp_path("dao121_m5_repoA", &stRepoA);
  dao__make_tmp_path("dao121_m5_repoB", &stRepoB);
  dao_sb_init(&stArt);
  dao_sb_init(&stP);
  dao_sb_init(&stP2);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);

  dao__setup_fixture_repo(stRoot.pcData);
  (void)dm_fs_mkdir_p(stRepoA.pcData, 0755);
  (void)dm_fs_mkdir_p(stRepoB.pcData, 0755);

  /* Init repoA */
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/README.md", stRepoA.pcData);
  dao__write_str_file(stP.pcData, "repo A\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/src/foo.c", stRepoA.pcData);
  dao__write_str_file(stP.pcData, "int foo(void) { return 0; }\n");
  CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitInit), "M5 repoA git init");
  CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitEmail), "M5 repoA git email");
  CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitName), "M5 repoA git name");
  CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitAddAll), "M5 repoA git add");
  CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitCommit), "M5 repoA git commit");

  /* Init repoB (clean separate repo) */
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/README.md", stRepoB.pcData);
  dao__write_str_file(stP.pcData, "repo B\n");
  CHECK(DM_TRUE == dao__run_git_in(stRepoB.pcData, apcGitInit), "M5 repoB git init");
  CHECK(DM_TRUE == dao__run_git_in(stRepoB.pcData, apcGitEmail), "M5 repoB git email");
  CHECK(DM_TRUE == dao__run_git_in(stRepoB.pcData, apcGitName), "M5 repoB git name");
  CHECK(DM_TRUE == dao__run_git_in(stRepoB.pcData, apcGitAddAll), "M5 repoB git add");
  CHECK(DM_TRUE == dao__run_git_in(stRepoB.pcData, apcGitCommit), "M5 repoB git commit");

  (void)dao_sb_appendf(&stArt, "%s/m5_art.txt", stRoot.pcData);
  dao__write_str_file(stArt.pcData, "m5 verified artifact\n");
  dao__make_actor(&stTester, DAO_ROLE_POST, "测试·M5", DM_FALSE);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "M5 dao_ctx_open ok");
  if (NULL != pstCtx)
  {
    /* Peer task to review (测试·M5, ep-121, 验) */
    eRc = dao__call_tool(pstCtx, &stTester, "dao_start_task",
                         "{\"episode\":\"ep-121\",\"subtask\":\"被审任务\","
                         "\"goal\":\"验证M5起止哈希\",\"kind\":\"固定\",\"stage\":\"验\"}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "M5 start peer task ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskPeer, sizeof(acTaskPeer));
    dao__select_chain(pstCtx, &stTester, acTaskPeer, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"]}",
                         acTaskPeer, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stTester, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "M5 finish peer task ok");

    /* TC-121-M5a (Positive): inherited dirty untracked + modified tracked unchanged -> PASS + trace flag */
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/draft/ch01.md", stRepoA.pcData);
    dao__write_str_file(stP.pcData, "inherited manuscript v1\n");
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/src/foo.c", stRepoA.pcData);
    dao__write_str_file(stP.pcData, "int foo(void) { return 42; }\n");

    dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5a", DM_FALSE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-121\",\"subtask\":\"M5a盲审\","
                         "\"goal\":\"未改继承脏输入\",\"kind\":\"固定\",\"stage\":\"验\","
                         "\"work_cwd\":\"%s\"}",
                         stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5a start ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5a finish ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"未改继承脏输入\"}",
                         acTaskPeer);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-121-M5a unchanged inherited dirty input PASS");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTaskQa);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_trace", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"inherited_dirty_unchanged\":true")),
          "TC-121-M5a trace exposes inherited_dirty_unchanged=true");
    dao_actor_free(&stQa);

    /* TC-121-M5b (Negative): mutate 1 byte of inherited dirty file -> BLOCK */
    dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5b", DM_FALSE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-121\",\"subtask\":\"M5b篡改\",\"goal\":\"改1字节\","
                         "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                         stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5b start ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/draft/ch01.md", stRepoA.pcData);
    dao__write_str_file(stP.pcData, "inherited manuscript v2\n");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5b finish ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"改字节尝试审\"}",
                         acTaskPeer);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "TC-121-M5b 1-byte mutation BLOCKED");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTaskQa);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_trace", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL == strstr(stOut.pcData, "\"inherited_dirty_unchanged\":true")),
          "TC-121-M5b trace omits inherited_dirty_unchanged on mutation");
    dao_actor_free(&stQa);

    /* TC-121-M5c (Negative): add new untracked file during QA -> BLOCK */
    dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5c", DM_FALSE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-121\",\"subtask\":\"M5c新增\",\"goal\":\"新增文件\","
                         "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                         stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5c start ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/extra_by_qa.txt", stRepoA.pcData);
    dao__write_str_file(stP.pcData, "sneaky\n");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5c finish ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"新增文件尝试审\"}",
                         acTaskPeer);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "TC-121-M5c added untracked file BLOCKED");
    (void)dao_plat_remove_file(stP.pcData);
    dao_actor_free(&stQa);

    /* TC-121-M5d (Negative): delete/revert all inherited dirty files so finish is clean -> BLOCK */
    CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitResetHard), "M5d reset tracked");
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/draft/ch01.md", stRepoA.pcData);
    dao__write_str_file(stP.pcData, "sole inherited dirty\n");

    dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5d", DM_FALSE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-121\",\"subtask\":\"M5d删脏装净\",\"goal\":\"删脏装净\","
                         "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                         stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5d start ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
    (void)dao_plat_remove_file(stP.pcData);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stRepoA.pcData);
    CHECK((DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr)) &&
              (NULL != strstr(stOut.pcData, "\"git_diff_files\":[]")),
          "TC-121-M5d finish sees clean repo");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"删脏装净尝试审\"}",
                         acTaskPeer);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "TC-121-M5d deleting inherited dirty file to fake clean BLOCKED");
    dao_actor_free(&stQa);

    /* TC-121-M5e-1 (Negative): git add inherited unstaged file (XY ' M' -> 'M ') -> BLOCK */
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/src/foo.c", stRepoA.pcData);
    dao__write_str_file(stP.pcData, "int foo(void) { return 11; }\n");
    dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5e1", DM_FALSE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-121\",\"subtask\":\"M5e1暂存\",\"goal\":\"git add\","
                         "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                         stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5e-1 start ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
    CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitAddFoo), "TC-121-M5e-1 git add");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5e-1 finish ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"暂存尝试审\"}",
                         acTaskPeer);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "TC-121-M5e-1 git add on inherited dirty file BLOCKED");
    dao_actor_free(&stQa);

    /* TC-121-M5e-2 (Negative): MM index-only tamper preserving XY='MM' and WT sha256 -> BLOCK */
    CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitResetHard), "M5e2 reset");
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/src/foo.c", stRepoA.pcData);
    dao__write_str_file(stP.pcData, "int foo(void) { return 101; }\n");
    CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitAddFoo), "M5e2 stage v1");
    dao__write_str_file(stP.pcData, "int foo(void) { return 202; }\n");

    dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5e2", DM_FALSE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-121\",\"subtask\":\"M5e2索引篡改\",\"goal\":\"MM索引\","
                         "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                         stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5e-2 start ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
    /* Mutate staged index to v1.5 then restore WT back to v2 (XY stays MM, WT hash unchanged!) */
    dao__write_str_file(stP.pcData, "int foo(void) { return 150; }\n");
    CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitAddFoo), "M5e2 stage v1.5");
    dao__write_str_file(stP.pcData, "int foo(void) { return 202; }\n");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5e-2 finish ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"MM索引篡改\"}",
                         acTaskPeer);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "TC-121-M5e-2 MM index-only tamper BLOCKED");
    dao_actor_free(&stQa);

    /* TC-121-M5f (Negative): git commit hiding changes -> HEAD moved -> BLOCK */
    CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitResetHard), "M5f reset");
    dao__write_str_file(stP.pcData, "int foo(void) { return 303; }\n");
    dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5f", DM_FALSE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-121\",\"subtask\":\"M5f提交隐匿\",\"goal\":\"commit\","
                         "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                         stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5f start ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
    CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitAddFoo), "M5f add");
    CHECK(DM_TRUE == dao__run_git_in(stRepoA.pcData, apcGitCommit2), "M5f commit");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stRepoA.pcData);
    CHECK((DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr)) &&
              (NULL != strstr(stOut.pcData, "\"git_diff_files\":[]")),
          "TC-121-M5f finish clean after commit");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"提交隐匿\"}",
                         acTaskPeer);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "TC-121-M5f git commit moving HEAD BLOCKED");
    dao_actor_free(&stQa);

    /* TC-121-M5g-1 (Negative): cross-repo spoofing start=repoA -> finish=clean repoB -> BLOCK */
    dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5g1", DM_FALSE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-121\",\"subtask\":\"M5g1跨仓净B\",\"goal\":\"跨仓净B\","
                         "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                         stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5g-1 start repoA ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stRepoB.pcData);
    CHECK((DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr)) &&
              (NULL != strstr(stOut.pcData, "\"git_diff_files\":[]")),
          "TC-121-M5g-1 finish clean repoB ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"跨仓净B\"}",
                         acTaskPeer);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_PERMISSION == eRc) && (NULL != strstr(stErr.acMessage, "cross-repo")),
          "TC-121-M5g-1 cross-repo clean-B BLOCKED by Guard B");
    dao_actor_free(&stQa);

    /* TC-121-M5g-2 (Negative): cross-repo spoofing start=repoA -> finish=dirty repoB -> BLOCK */
    dao_sb_clear(&stP2);
    (void)dao_sb_appendf(&stP2, "%s/dirty_b.txt", stRepoB.pcData);
    dao__write_str_file(stP2.pcData, "dirty B\n");
    dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5g2", DM_FALSE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"ep-121\",\"subtask\":\"M5g2跨仓脏B\",\"goal\":\"跨仓脏B\","
                         "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                         stRepoA.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5g-2 start repoA ok");
    dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
    dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
                         acTaskQa, stArt.pcData, stRepoB.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-121-M5g-2 finish dirty repoB ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"跨仓脏B\"}",
                         acTaskPeer);
    eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_PERMISSION == eRc) && (NULL != strstr(stErr.acMessage, "modified repo")),
          "TC-121-M5g-2 cross-repo dirty-B BLOCKED");
    (void)dao_plat_remove_file(stP2.pcData);
    dao_actor_free(&stQa);

    /* TC-121-M5h & TC-121-M5i: symlink fail-closed (kept at finish & deleted before clean finish) */
    dao_sb_clear(&stP2);
    (void)dao_sb_appendf(&stP2, "%s/README.md", stRepoA.pcData);
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/sym_dirty_link", stRepoA.pcData);
    if (DM_TRUE == dao__test_make_symlink_a5(stP2.pcData, stP.pcData))
    {
      /* TC-121-M5h: symlink kept across start and finish -> BLOCK */
      dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5h", DM_FALSE);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"episode\":\"ep-121\",\"subtask\":\"M5h符号链接\",\"goal\":\"symlink\","
                           "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                           stRepoA.pcData);
      CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
            "TC-121-M5h start with symlink ok");
      dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
      dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
          acTaskQa, stArt.pcData, stRepoA.pcData);
      CHECK((DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr)) &&
                (NULL != strstr(stOut.pcData, "\"git_diff_probed\":true")) &&
                (NULL != strstr(stOut.pcData, "\"git_dirty_hashes_probed\":false")),
            "TC-121-M5h finish preserves git_diff_probed=true & sets git_dirty_hashes_probed=false");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"符号链接\"}",
                           acTaskPeer);
      eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
      CHECK(DAO_ERR_PERMISSION == eRc, "TC-121-M5h symlink dirty entry fail-closed BLOCKED");
      dao_actor_free(&stQa);

      /* TC-121-M5i: failed explicit start (symlink) -> QA removes symlink -> clean finish -> Guard A BLOCK */
      dao__make_actor(&stQa, DAO_ROLE_QC, "质检·M5i", DM_FALSE);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"episode\":\"ep-121\",\"subtask\":\"M5i失探清仓\",\"goal\":\"GuardA\","
                           "\"kind\":\"固定\",\"stage\":\"验\",\"work_cwd\":\"%s\"}",
                           stRepoA.pcData);
      CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_start_task", stArgs.pcData, &stOut, &stErr),
            "TC-121-M5i start with failed explicit probe ok");
      dao__extract_str_field(stOut.pcData, "task", acTaskQa, sizeof(acTaskQa));
      dao__select_chain(pstCtx, &stQa, acTaskQa, DM_TRUE);
      (void)dao_plat_remove_file(stP.pcData);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs, "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"work_cwd\":\"%s\"}",
          acTaskQa, stArt.pcData, stRepoA.pcData);
      CHECK((DAO_ERR_OK == dao__call_tool(pstCtx, &stQa, "dao_finish", stArgs.pcData, &stOut, &stErr)) &&
                (NULL != strstr(stOut.pcData, "\"git_diff_files\":[]")) &&
                (NULL != strstr(stOut.pcData, "\"git_dirty_hashes_probed\":true")),
            "TC-121-M5i finish sees completely clean repo after removing symlink");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"失探清仓\"}",
                           acTaskPeer);
      eRc = dao__call_tool(pstCtx, &stQa, "dao_review", stArgs.pcData, &stOut, &stErr);
      CHECK((DAO_ERR_PERMISSION == eRc) &&
                (NULL != strstr(stErr.acMessage, "start git hash probe failed/unverified")),
            "TC-121-M5i failed explicit start + clean finish BLOCKED by Guard A");
      dao_actor_free(&stQa);
    }

    dao_ctx_free(pstCtx);
  }

  dao_actor_free(&stTester);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stP2);
  dao_sb_free(&stP);
  dao_sb_free(&stArt);
  (void)dm_fs_rm_rf(stRepoA.pcData);
  (void)dm_fs_rm_rf(stRepoB.pcData);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRepoA);
  dao_sb_free(&stRepoB);
  dao_sb_free(&stRoot);
  return;
}

static double dao__dbl_abs(dm_in double dVal)
{
  return (dVal < 0.0) ? -dVal : dVal;
}

static bool_t dao__brief_md_equal_excl_at(dm_in const char *pcA, dm_in const char *pcB)
{
  const char *pcAtA = NULL;
  const char *pcAtB = NULL;
  const char *pcEndA = NULL;
  const char *pcEndB = NULL;
  size_t uPreA = 0u;
  size_t uPreB = 0u;

  if ((NULL == pcA) || (NULL == pcB))
  {
    return DM_FALSE;
  }
  pcAtA = strstr(pcA, " at=");
  pcAtB = strstr(pcB, " at=");
  if ((NULL == pcAtA) || (NULL == pcAtB))
  {
    return (0 == strcmp(pcA, pcB)) ? DM_TRUE : DM_FALSE;
  }
  pcEndA = strchr(pcAtA, ']');
  pcEndB = strchr(pcAtB, ']');
  if ((NULL == pcEndA) || (NULL == pcEndB))
  {
    return DM_FALSE;
  }
  uPreA = (size_t)(pcAtA - pcA);
  uPreB = (size_t)(pcAtB - pcB);
  if ((uPreA != uPreB) || (0 != memcmp(pcA, pcB, uPreA)))
  {
    return DM_FALSE;
  }
  return (0 == strcmp(pcEndA, pcEndB)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__clone_fixture_jsonl(dm_in const char *pcSrcRoot, dm_in const char *pcDstRoot,
                                       dm_in const char *pcCfgOverride,
                                       dm_in const char *pcFind, dm_in const char *pcRepl)
{
  dao_sb_st stDev;
  dao_sb_st stSrcFile;
  dao_sb_st stDstDir;
  dao_sb_st stDstFile;
  dao_sb_st stCfgPath;
  char *pcBuf = NULL;
  size_t uLen = 0u;
  bool_t bPatched = DM_FALSE;

  dao__setup_fixture_repo(pcDstRoot);
  if (NULL != pcCfgOverride)
  {
    dao_sb_init(&stCfgPath);
    (void)dao_sb_appendf(&stCfgPath, "%s/ti/config.toml", pcDstRoot);
    dao__write_str_file(stCfgPath.pcData, pcCfgOverride);
    dao_sb_free(&stCfgPath);
  }
  dao_sb_init(&stDev);
  dao_sb_init(&stSrcFile);
  dao_sb_init(&stDstDir);
  dao_sb_init(&stDstFile);
  if (DAO_ERR_OK == dao_records_device_name(&stDev))
  {
    (void)dao_sb_appendf(&stSrcFile, "%s/yong/test-flow/data/records/%s.jsonl", pcSrcRoot,
                         stDev.pcData);
    (void)dao_sb_appendf(&stDstDir, "%s/yong/test-flow/data/records", pcDstRoot);
    (void)dao_sb_appendf(&stDstFile, "%s/%s.jsonl", stDstDir.pcData, stDev.pcData);
    (void)dm_fs_mkdir_p(stDstDir.pcData, 0755);
    if (DM_OK == dm_fs_read_file(stSrcFile.pcData, 0u, &pcBuf, &uLen))
    {
      const char *pcHit = ((NULL != pcFind) && (NULL != pcRepl)) ? strstr(pcBuf, pcFind) : NULL;
      if (NULL != pcHit)
      {
        dao_sb_st stMod;
        size_t uOff = (size_t)(pcHit - pcBuf);
        size_t uFindLen = strlen(pcFind);
        dao_sb_init(&stMod);
        (void)dao_sb_append_n(&stMod, pcBuf, uOff);
        (void)dao_sb_append(&stMod, pcRepl);
        (void)dao_sb_append_n(&stMod, pcBuf + uOff + uFindLen, uLen - (uOff + uFindLen));
        dao__write_str_file(stDstFile.pcData, stMod.pcData);
        dao_sb_free(&stMod);
        bPatched = DM_TRUE;
      }
      else
      {
        dao__write_str_file(stDstFile.pcData, pcBuf);
      }
      dm_free(pcBuf);
    }
  }
  dao_sb_free(&stDstFile);
  dao_sb_free(&stDstDir);
  dao_sb_free(&stSrcFile);
  dao_sb_free(&stDev);
  return bPatched;
}

static bool_t dao__patch_jsonl_line_match(dm_in const char *pcRoot, dm_in const char *pcMust1,
                                          dm_in const char *pcMust2, dm_in const char *pcFind,
                                          dm_in const char *pcRepl, dm_out size_t *puHits)
{
  dao_sb_st stDev;
  dao_sb_st stFile;
  dao_sb_st stOut;
  dao_sb_st stLine;
  char *pcBuf = NULL;
  size_t uLen = 0u;
  size_t uHits = 0u;

  if (NULL != puHits)
  {
    *puHits = 0u;
  }
  dao_sb_init(&stDev);
  dao_sb_init(&stFile);
  dao_sb_init(&stOut);
  dao_sb_init(&stLine);
  if (DAO_ERR_OK == dao_records_device_name(&stDev))
  {
    (void)dao_sb_appendf(&stFile, "%s/yong/test-flow/data/records/%s.jsonl", pcRoot, stDev.pcData);
    if (DM_OK == dm_fs_read_file(stFile.pcData, 0u, &pcBuf, &uLen))
    {
      size_t uPos = 0u;
      size_t uFindLen = strlen(pcFind);
      while (uPos < uLen)
      {
        const char *pcStart = pcBuf + uPos;
        const char *pcNl = (const char *)memchr(pcStart, '\n', uLen - uPos);
        size_t uLineLen = (NULL != pcNl) ? ((size_t)(pcNl - pcStart) + 1u) : (uLen - uPos);
        const char *pcHit = NULL;

        dao_sb_clear(&stLine);
        (void)dao_sb_append_n(&stLine, pcStart, uLineLen);
        if ((NULL != strstr(stLine.pcData, pcMust1)) &&
            ((NULL == pcMust2) || (NULL != strstr(stLine.pcData, pcMust2))))
        {
          pcHit = strstr(stLine.pcData, pcFind);
        }
        if (NULL != pcHit)
        {
          size_t uOff = (size_t)(pcHit - stLine.pcData);
          (void)dao_sb_append_n(&stOut, stLine.pcData, uOff);
          (void)dao_sb_append(&stOut, pcRepl);
          (void)dao_sb_append_n(&stOut, stLine.pcData + uOff + uFindLen,
                                stLine.uLen - (uOff + uFindLen));
          uHits++;
        }
        else
        {
          (void)dao_sb_append_n(&stOut, stLine.pcData, stLine.uLen);
        }
        uPos += uLineLen;
      }
      dao__write_str_file(stFile.pcData, stOut.pcData);
      dm_free(pcBuf);
    }
  }
  dao_sb_free(&stLine);
  dao_sb_free(&stOut);
  dao_sb_free(&stFile);
  dao_sb_free(&stDev);
  if (NULL != puHits)
  {
    *puHits = uHits;
  }
  return (uHits > 0u) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__json_subobj_ints_eq(dm_in const dao_json_st *pstA,
                                       dm_in const dao_json_st *pstB,
                                       dm_in const char *const *ppcKeys, dm_in size_t uCnt)
{
  size_t uIdx = 0u;
  if ((NULL == pstA) || (NULL == pstB))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uCnt; uIdx++)
  {
    const dao_json_st *pstVA = dao_json_obj_get(pstA, ppcKeys[uIdx]);
    const dao_json_st *pstVB = dao_json_obj_get(pstB, ppcKeys[uIdx]);
    if ((NULL == pstVA) || (NULL == pstVB) || (DAO_JSON_INT != pstVA->eType) ||
        (DAO_JSON_INT != pstVB->eType) || (pstVA->u.i64Val != pstVB->u.i64Val))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dao__test_dao134_isolated_rate_digests(void)
{
  static const char *const s_apcTaskKeys[] = {"total", "open", "finished", "abandoned",
                                              "overweight"};
  static const char *const s_apcTierKeys[] = {"L1", "L2", "L3", "L3-script", "L3-live",
                                              "unspecified"};
  static const char *const s_apcDblKeys[] = {"none", "non_none", "unspecified"};
  static const char *const s_apcRevKeys[] = {"total", "passed", "rejected", "tolerated"};
  const char *pcCfgWide = "[storage]\ngit_commit = false\n\n"
                          "[problems]\nbottom_line = [\"版权\", \"敏感\"]\n\n"
                          "[gate]\nepisode_pattern = \"^[a-z0-9-]+-[0-9]{3}$\"\n"
                          "lock_points = [\"S5\"]\nmax_rework_rounds = 5\n\n"
                          "[gate.required_cards]\nS6 = [\"qi-render\"]\n";
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_actor_st stDir;
  dao_sb_st stOutA;
  dao_sb_st stOutB;
  dao_error_st stErr;

  dao__make_actor(&stPost, DAO_ROLE_POST, "核心·dev1", DM_FALSE);
  dao__make_actor(&stQc, DAO_ROLE_QC, "质检·qa1", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·d1", DM_FALSE);
  dao_sb_init(&stOutA);
  dao_sb_init(&stOutB);

  /* (c1) Pure mm-only digest test: t0 rejected + 2 reworks => dTaskScore clamped at max(0,20-30)=0.0 */
  {
    dao_sb_st stRootA;
    dao_sb_st stRootB;
    dao_sb_st stCfgP;
    dao_ctx_st *pstCtxA = NULL;
    dao_ctx_st *pstCtxB = NULL;
    dao_json_st *pstJA = NULL;
    dao_json_st *pstJB = NULL;
    char acT0[64];
    int iIdx = 0;

    dao_sb_init(&stRootA);
    dao_sb_init(&stRootB);
    dao_sb_init(&stCfgP);
    acT0[0] = '\0';
    dao__make_tmp_path("dao134_mm_a", &stRootA);
    dao__make_tmp_path("dao134_mm_b", &stRootB);
    dao__setup_fixture_repo(stRootA.pcData);
    (void)dao_sb_appendf(&stCfgP, "%s/ti/config.toml", stRootA.pcData);
    dao__write_str_file(stCfgP.pcData, pcCfgWide);

    CHECK(DAO_ERR_OK == dao_ctx_open(stRootA.pcData, "test-flow", &pstCtxA, &stErr),
          "DAO-134 mm fixture open A");
    if (NULL != pstCtxA)
    {
      for (iIdx = 0; iIdx < 3; iIdx++)
      {
        dao_sb_st stArgs;
        dao_sb_st stArt;
        char acTid[64];
        dao_sb_init(&stArgs);
        dao_sb_init(&stArt);
        (void)dao_sb_appendf(&stArt, "%s/mm_art_%d.txt", stRootA.pcData, iIdx);
        dao__write_str_file(stArt.pcData, "mm fixture");
        if (0 == iIdx)
        {
          (void)dao_sb_appendf(&stArgs,
                               "{\"episode\":\"ep-mm-001\",\"subtask\":\"mm-0\","
                               "\"goal\":\"mm base task\",\"kind\":\"固定\","
                               "\"model\":\"synth-weak-mm\"}");
        }
        else
        {
          (void)dao_sb_appendf(&stArgs,
                               "{\"episode\":\"ep-mm-001\",\"subtask\":\"mm-%d\","
                               "\"goal\":\"mm rework %d\",\"kind\":\"固定\","
                               "\"model\":\"synth-weak-mm\",\"rework_of\":\"%s\"}",
                               iIdx, iIdx, acT0);
        }
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stPost, "dao_start_task", stArgs.pcData,
                                           &stOutA, &stErr),
              "DAO-134 mm start task");
        dao__extract_str_field(stOutA.pcData, "task", acTid, sizeof(acTid));
        if (0 == iIdx)
        {
          (void)snprintf(acT0, sizeof(acT0), "%s", acTid);
        }
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs,
                             "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\","
                             "\"qi-render\"],\"preconditions\":[1,2]}",
                             acTid);
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stPost, "dao_select_chain", stArgs.pcData,
                                           &stOutA, &stErr),
              "DAO-134 mm select_chain");
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs,
                             "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
                             "\"tier\":\"L2\",\"doubles\":\"none\"}",
                             acTid, stArt.pcData);
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stPost, "dao_finish", stArgs.pcData, &stOutA,
                                           &stErr),
              "DAO-134 mm finish");
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs,
                             "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":2,"
                             "\"note\":\"mm reject\",\"problem\":{\"phenomenon\":\"缺陷现象\","
                             "\"reason\":\"缺陷原因\",\"level\":\"P1\"}}",
                             acTid);
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stQc, "dao_review", stArgs.pcData, &stOutA,
                                           &stErr),
              "DAO-134 mm review reject");
        dao_sb_free(&stArt);
        dao_sb_free(&stArgs);
      }
      dao_ctx_free(pstCtxA);
      pstCtxA = NULL;
    }

    CHECK(DM_TRUE == dao__clone_fixture_jsonl(stRootA.pcData, stRootB.pcData, pcCfgWide,
                                              "\"claim_vs_actual\":\"MATCH\"",
                                              "\"claim_vs_actual\":\"MISMATCH\""),
          "DAO-134 mm clone flipped ONLY t0 claim_vs_actual to MISMATCH");

    CHECK((DAO_ERR_OK == dao_ctx_open(stRootA.pcData, "test-flow", &pstCtxA, &stErr)) &&
              (DAO_ERR_OK == dao_ctx_open(stRootB.pcData, "test-flow", &pstCtxB, &stErr)),
          "DAO-134 mm reopen A & B");
    if ((NULL != pstCtxA) && (NULL != pstCtxB))
    {
      CHECK((DAO_ERR_OK == dao__call_tool(pstCtxA, &stDir, "dao_report",
                                          "{\"kind\":\"delivery_brief\"}", &stOutA, &stErr)) &&
                (DAO_ERR_OK == dao__call_tool(pstCtxB, &stDir, "dao_report",
                                              "{\"kind\":\"delivery_brief\"}", &stOutB, &stErr)) &&
                (DAO_ERR_OK == dao_json_parse(stOutA.pcData, &pstJA, &stErr)) &&
                (DAO_ERR_OK == dao_json_parse(stOutB.pcData, &pstJB, &stErr)),
            "DAO-134 mm delivery_brief A & B succeed");
      if ((NULL != pstJA) && (NULL != pstJB))
      {
        const dao_json_st *pstMsA = dao_json_obj_get(pstJA, "model_stats");
        const dao_json_st *pstMsB = dao_json_obj_get(pstJB, "model_stats");
        const dao_json_st *pstWiA =
            (NULL != pstMsA) ? dao_json_obj_get(pstMsA, "weak_items") : NULL;
        const dao_json_st *pstWiB =
            (NULL != pstMsB) ? dao_json_obj_get(pstMsB, "weak_items") : NULL;
        const dao_json_st *pstIA =
            ((NULL != pstWiA) && (pstWiA->u.stArr.uLen == 1u)) ? pstWiA->u.stArr.ppstItems[0]
                                                               : NULL;
        const dao_json_st *pstIB =
            ((NULL != pstWiB) && (pstWiB->u.stArr.uLen == 1u)) ? pstWiB->u.stArr.ppstItems[0]
                                                               : NULL;
        CHECK((dao_json_obj_get(pstJA, "ledger_events")->u.i64Val ==
               dao_json_obj_get(pstJB, "ledger_events")->u.i64Val) &&
                  (dao_json_obj_get(pstJA, "ledger_last_ts")->u.i64Val ==
                   dao_json_obj_get(pstJB, "ledger_last_ts")->u.i64Val) &&
                  (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJA, "tasks"),
                                                       dao_json_obj_get(pstJB, "tasks"),
                                                       s_apcTaskKeys, 5u)) &&
                  (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJA, "tiers"),
                                                       dao_json_obj_get(pstJB, "tiers"),
                                                       s_apcTierKeys, 6u)) &&
                  (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJA, "doubles"),
                                                       dao_json_obj_get(pstJB, "doubles"),
                                                       s_apcDblKeys, 3u)) &&
                  (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJA, "reviews"),
                                                       dao_json_obj_get(pstJB, "reviews"),
                                                       s_apcRevKeys, 4u)) &&
                  (dao_json_obj_get(pstMsA, "weak_alerts")->u.i64Val ==
                   dao_json_obj_get(pstMsB, "weak_alerts")->u.i64Val),
              "DAO-134 mm-only: rev/tasks/tiers/doubles/reviews/weak_alerts identical");
        CHECK((NULL != pstIA) && (NULL != pstIB) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIA, "score")->u.dVal -
                                dao_json_obj_get(pstIB, "score")->u.dVal) < 1e-9) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIA, "green_pass_rate")->u.dVal -
                                dao_json_obj_get(pstIB, "green_pass_rate")->u.dVal) < 1e-9) &&
                  (0 == strcmp(dao_json_obj_get(pstIA, "flag")->u.pcStr,
                               dao_json_obj_get(pstIB, "flag")->u.pcStr)) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIA, "mismatch_rate")->u.dVal -
                                dao_json_obj_get(pstIB, "mismatch_rate")->u.dVal) > 0.1) &&
                  (0 != strcmp(dao_json_obj_get(pstJA, "brief_digest")->u.pcStr,
                               dao_json_obj_get(pstJB, "brief_digest")->u.pcStr)),
              "DAO-134 mm-only: score/gp/flag identical, ONLY mismatch_rate differs, digest changes");
      }
      dao_json_free(pstJA);
      dao_json_free(pstJB);
    }
    dao_ctx_free(pstCtxA);
    dao_ctx_free(pstCtxB);
    (void)dm_fs_rm_rf(stRootA.pcData);
    (void)dm_fs_rm_rf(stRootB.pcData);
    dao_sb_free(&stCfgP);
    dao_sb_free(&stRootB);
    dao_sb_free(&stRootA);
  }

  /* (c2) Pure gp-only digest test with IEEE-754 exact score lock (365/8 = 45.625):
   * 5 green tasks on synth-weak-model (0 reviews, pass/fail via backfilled.achieved)
   * + 4 green passing rework child tasks on synth-helper-model (not flagged).
   * State A (gp=2/5=0.40, mm=2/5=0.40): T0=40, T1=40, T2=20, T3=20, T4=20 => sum=140, score=45.625
   * State B (gp=1/5=0.20, mm=2/5=0.40): T0=100, T1=0, T2=0, T3=20, T4=20  => sum=140, score=45.625 */
  {
    dao_sb_st stRootA;
    dao_sb_st stRootB;
    dao_sb_st stCfgP;
    dao_ctx_st *pstCtxA = NULL;
    dao_ctx_st *pstCtxB = NULL;
    dao_json_st *pstJA = NULL;
    dao_json_st *pstJB = NULL;
    char aacT[5][64];
    char aacTaskKey[5][96];
    size_t uHits = 0u;
    int iIdx = 0;

    dao_sb_init(&stRootA);
    dao_sb_init(&stRootB);
    dao_sb_init(&stCfgP);
    memset(aacT, 0, sizeof(aacT));
    memset(aacTaskKey, 0, sizeof(aacTaskKey));
    dao__make_tmp_path("dao134_gp_a", &stRootA);
    dao__make_tmp_path("dao134_gp_b", &stRootB);
    dao__setup_fixture_repo(stRootA.pcData);
    (void)dao_sb_appendf(&stCfgP, "%s/ti/config.toml", stRootA.pcData);
    dao__write_str_file(stCfgP.pcData, pcCfgWide);

    CHECK(DAO_ERR_OK == dao_ctx_open(stRootA.pcData, "test-flow", &pstCtxA, &stErr),
          "DAO-134 gp-only fixture open A");
    if (NULL != pstCtxA)
    {
      /* 5 green tasks on synth-weak-model (0 reviews; T2..T4 achieved patched to 没达到 below) */
      for (iIdx = 0; iIdx < 5; iIdx++)
      {
        dao_sb_st stArgs;
        dao_sb_st stArt;
        dao_sb_init(&stArgs);
        dao_sb_init(&stArt);
        (void)dao_sb_appendf(&stArt, "%s/gp_art_%d.txt", stRootA.pcData, iIdx);
        dao__write_str_file(stArt.pcData, "gp fixture");
        (void)dao_sb_appendf(&stArgs,
                             "{\"episode\":\"ep-gp-001\",\"subtask\":\"gp-%d\","
                             "\"goal\":\"gp task %d\",\"kind\":\"固定\","
                             "\"model\":\"synth-weak-model\"}",
                             iIdx, iIdx);
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stPost, "dao_start_task", stArgs.pcData,
                                           &stOutA, &stErr),
              "DAO-134 gp-only start weak task");
        dao__extract_str_field(stOutA.pcData, "task", aacT[iIdx], sizeof(aacT[iIdx]));
        (void)snprintf(aacTaskKey[iIdx], sizeof(aacTaskKey[iIdx]), "\"task\":\"%.63s\"",
                       aacT[iIdx]);
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs,
                             "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\","
                             "\"qi-render\"],\"preconditions\":[1,2]}",
                             aacT[iIdx]);
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stPost, "dao_select_chain", stArgs.pcData,
                                           &stOutA, &stErr),
              "DAO-134 gp-only select_chain weak task");
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs,
                             "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
                             "\"tier\":\"L2\",\"doubles\":\"none\"}",
                             aacT[iIdx], stArt.pcData);
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stPost, "dao_finish", stArgs.pcData, &stOutA,
                                           &stErr),
              "DAO-134 gp-only finish weak task");
        dao_sb_free(&stArt);
        dao_sb_free(&stArgs);
      }

      /* 4 green passing rework child tasks on synth-helper-model (2 on T0, 2 on T1; not flagged) */
      for (iIdx = 0; iIdx < 4; iIdx++)
      {
        dao_sb_st stArgs;
        dao_sb_st stArt;
        char acRid[64];
        const char *pcParentTid = (iIdx < 2) ? aacT[0] : aacT[1];
        dao_sb_init(&stArgs);
        dao_sb_init(&stArt);
        acRid[0] = '\0';
        (void)dao_sb_appendf(&stArt, "%s/gp_rew_%d.txt", stRootA.pcData, iIdx);
        dao__write_str_file(stArt.pcData, "gp rework helper fixture");
        (void)dao_sb_appendf(&stArgs,
                             "{\"episode\":\"ep-gp-001\",\"subtask\":\"gp-rew-%d\","
                             "\"goal\":\"gp helper rework %d\",\"kind\":\"固定\","
                             "\"model\":\"synth-helper-model\",\"rework_of\":\"%s\"}",
                             iIdx, iIdx, pcParentTid);
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stPost, "dao_start_task", stArgs.pcData,
                                           &stOutA, &stErr),
              "DAO-134 gp-only start helper rework task");
        dao__extract_str_field(stOutA.pcData, "task", acRid, sizeof(acRid));
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs,
                             "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\","
                             "\"qi-render\"],\"preconditions\":[1,2]}",
                             acRid);
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stPost, "dao_select_chain", stArgs.pcData,
                                           &stOutA, &stErr),
              "DAO-134 gp-only select_chain helper task");
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(&stArgs,
                             "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
                             "\"tier\":\"L2\",\"doubles\":\"none\"}",
                             acRid, stArt.pcData);
        CHECK(DAO_ERR_OK == dao__call_tool(pstCtxA, &stPost, "dao_finish", stArgs.pcData, &stOutA,
                                           &stErr),
              "DAO-134 gp-only finish helper task");
        dao_sb_free(&stArt);
        dao_sb_free(&stArgs);
      }
      dao_ctx_free(pstCtxA);
      pstCtxA = NULL;
    }

    /* Finalize State A: T2..T4 achieved=没达到 (gp=2/5=0.40) and T0..T1 MISMATCH (mm=2/5=0.40) */
    for (iIdx = 2; iIdx < 5; iIdx++)
    {
      CHECK((DM_TRUE == dao__patch_jsonl_line_match(stRootA.pcData, "\"kind\":\"backfilled\"",
                                                    aacTaskKey[iIdx], "\"achieved\":\"达到\"",
                                                    "\"achieved\":\"没达到\"", &uHits)) &&
                (1u == uHits),
            "DAO-134 gp-only State A: set T2..T4 achieved=没达到 (1 hit each)");
    }
    CHECK((DM_TRUE == dao__patch_jsonl_line_match(stRootA.pcData, "\"kind\":\"trace_snapshot\"",
                                                  aacTaskKey[0], "\"claim_vs_actual\":\"MATCH\"",
                                                  "\"claim_vs_actual\":\"MISMATCH\"", &uHits)) &&
              (1u == uHits),
          "DAO-134 gp-only State A: set T0 MISMATCH (1 hit)");
    CHECK((DM_TRUE == dao__patch_jsonl_line_match(stRootA.pcData, "\"kind\":\"trace_snapshot\"",
                                                  aacTaskKey[1], "\"claim_vs_actual\":\"MATCH\"",
                                                  "\"claim_vs_actual\":\"MISMATCH\"", &uHits)) &&
              (1u == uHits),
          "DAO-134 gp-only State A: set T1 MISMATCH (1 hit)");

    /* Clone State A JSONL verbatim (identical timestamps & rev) into State B */
    (void)dao__clone_fixture_jsonl(stRootA.pcData, stRootB.pcData, pcCfgWide, NULL, NULL);

    /* Apply 3 surgical JSONL replacements on State B (gp 0.40->0.20, mm=0.40, score=45.625 exact):
     * 1) T1 backfilled achieved: 达到 -> 没达到;
     * 2) T0 trace_snapshot MISMATCH -> MATCH, T2 trace_snapshot MATCH -> MISMATCH;
     * 3) T0's 2 rework task_started events: rework_of T0 -> rework_of T2. */
    {
      dao_sb_st stRewFind;
      dao_sb_st stRewRepl;
      dao_sb_init(&stRewFind);
      dao_sb_init(&stRewRepl);
      (void)dao_sb_appendf(&stRewFind, "\"rework_of\":\"%s\"", aacT[0]);
      (void)dao_sb_appendf(&stRewRepl, "\"rework_of\":\"%s\"", aacT[2]);

      CHECK((DM_TRUE == dao__patch_jsonl_line_match(stRootB.pcData, "\"kind\":\"backfilled\"",
                                                    aacTaskKey[1], "\"achieved\":\"达到\"",
                                                    "\"achieved\":\"没达到\"", &uHits)) &&
                (1u == uHits),
            "DAO-134 gp-only State B patch 1: T1 achieved 达到->没达到 (1 hit)");
      CHECK((DM_TRUE == dao__patch_jsonl_line_match(stRootB.pcData, "\"kind\":\"trace_snapshot\"",
                                                    aacTaskKey[0],
                                                    "\"claim_vs_actual\":\"MISMATCH\"",
                                                    "\"claim_vs_actual\":\"MATCH\"", &uHits)) &&
                (1u == uHits),
            "DAO-134 gp-only State B patch 2a: T0 MISMATCH->MATCH (1 hit)");
      CHECK((DM_TRUE == dao__patch_jsonl_line_match(stRootB.pcData, "\"kind\":\"trace_snapshot\"",
                                                    aacTaskKey[2], "\"claim_vs_actual\":\"MATCH\"",
                                                    "\"claim_vs_actual\":\"MISMATCH\"", &uHits)) &&
                (1u == uHits),
            "DAO-134 gp-only State B patch 2b: T2 MATCH->MISMATCH (1 hit)");
      CHECK((DM_TRUE == dao__patch_jsonl_line_match(stRootB.pcData, "\"kind\":\"task_started\"",
                                                    "\"synth-helper-model\"", stRewFind.pcData,
                                                    stRewRepl.pcData, &uHits)) &&
                (2u == uHits),
            "DAO-134 gp-only State B patch 3: 2 rework_of T0->T2 (2 hits)");

      dao_sb_free(&stRewRepl);
      dao_sb_free(&stRewFind);
    }

    CHECK((DAO_ERR_OK == dao_ctx_open(stRootA.pcData, "test-flow", &pstCtxA, &stErr)) &&
              (DAO_ERR_OK == dao_ctx_open(stRootB.pcData, "test-flow", &pstCtxB, &stErr)),
          "DAO-134 gp-only reopen A & B");
    if ((NULL != pstCtxA) && (NULL != pstCtxB))
    {
      CHECK((DAO_ERR_OK == dao__call_tool(pstCtxA, &stDir, "dao_report",
                                          "{\"kind\":\"delivery_brief\"}", &stOutA, &stErr)) &&
                (DAO_ERR_OK == dao__call_tool(pstCtxB, &stDir, "dao_report",
                                              "{\"kind\":\"delivery_brief\"}", &stOutB, &stErr)) &&
                (DAO_ERR_OK == dao_json_parse(stOutA.pcData, &pstJA, &stErr)) &&
                (DAO_ERR_OK == dao_json_parse(stOutB.pcData, &pstJB, &stErr)),
            "DAO-134 gp-only delivery_brief A & B succeed");
      if ((NULL != pstJA) && (NULL != pstJB))
      {
        const dao_json_st *pstMsA = dao_json_obj_get(pstJA, "model_stats");
        const dao_json_st *pstMsB = dao_json_obj_get(pstJB, "model_stats");
        const dao_json_st *pstWiA =
            (NULL != pstMsA) ? dao_json_obj_get(pstMsA, "weak_items") : NULL;
        const dao_json_st *pstWiB =
            (NULL != pstMsB) ? dao_json_obj_get(pstMsB, "weak_items") : NULL;
        const dao_json_st *pstIA =
            ((NULL != pstWiA) && (pstWiA->u.stArr.uLen == 1u)) ? pstWiA->u.stArr.ppstItems[0]
                                                               : NULL;
        const dao_json_st *pstIB =
            ((NULL != pstWiB) && (pstWiB->u.stArr.uLen == 1u)) ? pstWiB->u.stArr.ppstItems[0]
                                                               : NULL;
        CHECK((dao_json_obj_get(pstJA, "ledger_events")->u.i64Val ==
               dao_json_obj_get(pstJB, "ledger_events")->u.i64Val) &&
                  (dao_json_obj_get(pstJA, "ledger_last_ts")->u.i64Val ==
                   dao_json_obj_get(pstJB, "ledger_last_ts")->u.i64Val) &&
                  (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJA, "tasks"),
                                                       dao_json_obj_get(pstJB, "tasks"),
                                                       s_apcTaskKeys, 5u)) &&
                  (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJA, "tiers"),
                                                       dao_json_obj_get(pstJB, "tiers"),
                                                       s_apcTierKeys, 6u)) &&
                  (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJA, "doubles"),
                                                       dao_json_obj_get(pstJB, "doubles"),
                                                       s_apcDblKeys, 3u)) &&
                  (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJA, "reviews"),
                                                       dao_json_obj_get(pstJB, "reviews"),
                                                       s_apcRevKeys, 4u)) &&
                  (dao_json_obj_get(pstMsA, "weak_alerts")->u.i64Val == 1) &&
                  (dao_json_obj_get(pstMsA, "weak_alerts")->u.i64Val ==
                   dao_json_obj_get(pstMsB, "weak_alerts")->u.i64Val),
              "DAO-134 gp-only: rev/tasks/tiers/doubles/reviews/weak_alerts strictly equal");
        CHECK((NULL != pstIA) && (NULL != pstIB) &&
                  (0 == strcmp(dao_json_obj_get(pstIA, "model")->u.pcStr, "synth-weak-model")) &&
                  (0 == strcmp(dao_json_obj_get(pstIB, "model")->u.pcStr, "synth-weak-model")) &&
                  (0 == strcmp(dao_json_obj_get(pstIA, "flag")->u.pcStr,
                               dao_json_obj_get(pstIB, "flag")->u.pcStr)) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIA, "mismatch_rate")->u.dVal -
                                dao_json_obj_get(pstIB, "mismatch_rate")->u.dVal) < 1e-9) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIA, "mismatch_rate")->u.dVal - 0.40) < 1e-9) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIA, "score")->u.dVal -
                                dao_json_obj_get(pstIB, "score")->u.dVal) < 1e-9) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIA, "score")->u.dVal - 45.625) < 1e-9),
              "DAO-134 gp-only: flag, mm (0.40), and score (45.625 exact) strictly equal");
        CHECK((NULL != pstIA) && (NULL != pstIB) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIA, "green_pass_rate")->u.dVal - 0.40) <
                   1e-9) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIB, "green_pass_rate")->u.dVal - 0.20) <
                   1e-9) &&
                  (dao__dbl_abs(dao_json_obj_get(pstIA, "green_pass_rate")->u.dVal -
                                dao_json_obj_get(pstIB, "green_pass_rate")->u.dVal) > 0.1) &&
                  (0 != strcmp(dao_json_obj_get(pstJA, "brief_digest")->u.pcStr,
                               dao_json_obj_get(pstJB, "brief_digest")->u.pcStr)),
              "DAO-134 gp-only: ONLY green_pass_rate differs (0.40 vs 0.20) and brief_digest mutates");
      }
      dao_json_free(pstJA);
      dao_json_free(pstJB);
    }
    dao_ctx_free(pstCtxA);
    dao_ctx_free(pstCtxB);
    (void)dm_fs_rm_rf(stRootA.pcData);
    (void)dm_fs_rm_rf(stRootB.pcData);
    dao_sb_free(&stCfgP);
    dao_sb_free(&stRootB);
    dao_sb_free(&stRootA);
  }

  dao_sb_free(&stOutB);
  dao_sb_free(&stOutA);
  dao_actor_free(&stPost);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  return;
}

static void dao__test_dao134_delivery_brief(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArt;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_actor_st stDir;
  dao_actor_st stUser;
  dao_sb_st stOut;
  dao_sb_st stOut2;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  dao_json_st *pstJ = NULL;
  dao_json_st *pstJ2 = NULL;
  char acDig0[32];
  char acDig1[32];
  char acDig2[32];
  char acWeakT0[64];
  int64 i64Ev1 = 0LL;
  int iIdx = 0;

  acDig0[0] = '\0';
  acDig1[0] = '\0';
  acDig2[0] = '\0';
  acWeakT0[0] = '\0';
  dao_sb_init(&stRoot);
  dao_sb_init(&stArt);
  dao_sb_init(&stOut);
  dao_sb_init(&stOut2);

  /* 0) Ownership safety test: failed attach/setters free untransferred children cleanly (0 SLUB leaks) */
  {
    dao_json_st *pstNotObj = dao_json_new_int(1);
    dao_json_st *pstChild1 = dao_json_new_str("orphan-obj-child");
    dao_json_st *pstChild2 = dao_json_new_str("orphan-arr-child");
    CHECK(DAO_ERR_ARGS == dao_brief_attach_obj(pstNotObj, "k", pstChild1),
          "DAO-134 attach_obj rejects non-object parent and frees untransferred child");
    CHECK(DAO_ERR_ARGS == dao_brief_attach_arr(pstNotObj, pstChild2),
          "DAO-134 attach_arr rejects non-array parent and frees untransferred child");
    CHECK(DAO_ERR_IO == dao_brief_attach_obj(pstNotObj, "k", NULL),
          "DAO-134 attach_obj propagates IO error on NULL child");
    CHECK(DAO_ERR_IO == dao_brief_attach_arr(pstNotObj, NULL),
          "DAO-134 attach_arr propagates IO error on NULL child");
    CHECK(DAO_ERR_ARGS == dao_brief_set_str(pstNotObj, "s", "v"),
          "DAO-134 set_str rejects non-object and frees allocated string");
    CHECK(DAO_ERR_ARGS == dao_brief_set_opt_str(pstNotObj, "o", NULL),
          "DAO-134 set_opt_str rejects non-object and frees allocated null node");
    CHECK(DAO_ERR_ARGS == dao_brief_set_int(pstNotObj, "i", 7),
          "DAO-134 set_int rejects non-object and frees allocated int node");
    CHECK(DAO_ERR_ARGS == dao_brief_set_num(pstNotObj, "n", 1.5),
          "DAO-134 set_num rejects non-object and frees allocated num node");
    dao_json_free(pstNotObj);
  }

  dao__make_tmp_path("dao134_brief", &stRoot);
  dao__setup_fixture_repo(stRoot.pcData);
  (void)dao_sb_appendf(&stArt, "%s/dao134_art.txt", stRoot.pcData);
  dao__write_str_file(stArt.pcData, "dao134 brief fixture output");
  dao__make_actor(&stPost, DAO_ROLE_POST, "核心·dev1", DM_FALSE);
  dao__make_actor(&stQc, DAO_ROLE_QC, "质检·qa1", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·d1", DM_FALSE);
  dao__make_actor(&stUser, DAO_ROLE_USER, "用户", DM_TRUE);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "DAO-134 open fresh fixture repo");
  if (NULL != pstCtx)
  {
    /* 1) Role gate: post denied, QC/Director/User allowed */
    eRc = dao__call_tool(pstCtx, &stPost, "dao_report", "{\"kind\":\"delivery_brief\"}", &stOut,
                         &stErr);
    CHECK(DAO_ERR_PERMISSION == eRc, "DAO-134 delivery_brief rejects post role");

    eRc = dao__call_tool(pstCtx, &stQc, "dao_report", "{\"kind\":\"交付体征\"}", &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr)),
          "DAO-134 delivery_brief zh works for QC on empty ledger");
    eRc = dao__call_tool(pstCtx, &stUser, "dao_report", "{\"kind\":\"DELIVERY_BRIEF\"}", &stOut2,
                         &stErr);
    CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut2.pcData, &pstJ2, &stErr)),
          "DAO-134 delivery_brief en works for User on empty ledger");
    if ((NULL != pstJ) && (NULL != pstJ2))
    {
      const dao_json_st *pstD1 = dao_json_obj_get(pstJ, "brief_digest");
      const dao_json_st *pstD2 = dao_json_obj_get(pstJ2, "brief_digest");
      const dao_json_st *pstMd = dao_json_obj_get(pstJ, "markdown");
      const dao_json_st *pstAl = dao_json_obj_get(pstJ, "alerts");
      const dao_json_st *pstEv = dao_json_obj_get(pstJ, "ledger_events");
      CHECK((NULL != pstD1) && (DAO_JSON_STR == pstD1->eType) && (16u == pstD1->uStrLen) &&
                (NULL != pstD2) && (0 == strcmp(pstD1->u.pcStr, pstD2->u.pcStr)),
            "DAO-134 brief_digest is deterministic 16-hex across zh/en aliases");
      CHECK((NULL != pstMd) && (DAO_JSON_STR == pstMd->eType) &&
                (NULL != strstr(pstMd->u.pcStr, "[dao-delivery-brief")) &&
                (NULL != strstr(pstMd->u.pcStr, "rev=")),
            "DAO-134 markdown includes tamper-evident header with rev watermark");
      CHECK((NULL != pstEv) && (DAO_JSON_INT == pstEv->eType) && (0 == pstEv->u.i64Val),
            "DAO-134 empty ledger has ledger_events=0");
      CHECK((NULL != pstAl) && (DAO_JSON_ARR == pstAl->eType) && (0u == pstAl->u.stArr.uLen),
            "DAO-134 empty ledger has 0 alerts");
      (void)snprintf(acDig0, sizeof(acDig0), "%s", pstD1->u.pcStr);
    }
    dao_json_free(pstJ);
    dao_json_free(pstJ2);
    pstJ = NULL;
    pstJ2 = NULL;

    /* 2) Seed 3 distinct green-zone rejected tasks on synth-weak-model (triggers weak_alerts>=1) */
    for (iIdx = 0; iIdx < 3; iIdx++)
    {
      dao_sb_st stArgs;
      dao_sb_st stWeakArt;
      char acTid[64];
      const char *pcTier = (0 == iIdx) ? "L1" : "L2";
      const char *pcDbl = (0 == iIdx) ? "mock" : "none";
      dao_sb_init(&stArgs);
      dao_sb_init(&stWeakArt);
      (void)dao_sb_appendf(&stWeakArt, "%s/dao134_art_%d.txt", stRoot.pcData, iIdx);
      dao__write_str_file(stWeakArt.pcData, "dao134 brief weak fixture output");
      (void)dao_sb_appendf(&stArgs,
                           "{\"episode\":\"ep-weak-001\",\"subtask\":\"weak-sub-%d\","
                           "\"goal\":\"verify weak model brief %d\",\"kind\":\"固定\","
                           "\"model\":\"synth-weak-model\"}",
                           iIdx, iIdx);
      eRc = dao__call_tool(pstCtx, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
      CHECK(DAO_ERR_OK == eRc, "DAO-134 start weak task");
      dao__extract_str_field(stOut.pcData, "task", acTid, sizeof(acTid));
      if (0 == iIdx)
      {
        (void)snprintf(acWeakT0, sizeof(acWeakT0), "%s", acTid);
      }
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\","
          "\"qi-render\"],\"preconditions\":[1,2]}",
          acTid);
      CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &stOut,
                                         &stErr),
            "DAO-134 select_chain weak task");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
                           "\"tier\":\"%s\",\"doubles\":\"%s\"}",
                           acTid, stWeakArt.pcData, pcTier, pcDbl);
      CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut,
                                         &stErr),
            "DAO-134 finish weak task");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":2,"
          "\"note\":\"unit test reject\",\"problem\":{\"phenomenon\":\"缺陷复现现象\","
          "\"reason\":\"代码缺陷原因\",\"level\":\"P1\"}}",
          acTid);
      CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut,
                                         &stErr),
            "DAO-134 reject weak task");
      dao_sb_free(&stWeakArt);
      dao_sb_free(&stArgs);
    }

    /* Seed 1 L3-live clean task in ep-clean-002 + 1 open task in ep-clean-002 */
    {
      char acTid[64];
      dao_sb_st stArgs;
      dao_sb_init(&stArgs);
      eRc = dao__call_tool(
          pstCtx, &stPost, "dao_start_task",
          "{\"episode\":\"ep-clean-002\",\"subtask\":\"clean-sub-1\","
          "\"goal\":\"verify l3-live clean task\",\"kind\":\"固定\","
          "\"model\":\"synth-strong-model\"}",
          &stOut, &stErr);
      CHECK(DAO_ERR_OK == eRc, "DAO-134 start clean task");
      dao__extract_str_field(stOut.pcData, "task", acTid, sizeof(acTid));
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"cards\":[\"dao-root\",\"fa-plan\",\"shu-cut\","
          "\"qi-render\"],\"preconditions\":[1,2]}",
          acTid);
      CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_select_chain", stArgs.pcData, &stOut,
                                         &stErr),
            "DAO-134 select_chain clean task");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs,
                           "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
                           "\"tier\":\"L3-live\",\"doubles\":\"none\"}",
                           acTid, stArt.pcData);
      CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut,
                                         &stErr),
            "DAO-134 finish clean task");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"rating\":5}",
                           acTid);
      CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut,
                                         &stErr),
            "DAO-134 pass clean task");
      dao_sb_free(&stArgs);
      CHECK(DAO_ERR_OK == dao__call_tool(
                              pstCtx, &stPost, "dao_start_task",
                              "{\"episode\":\"ep-clean-002\",\"subtask\":\"open-sub-2\","
                              "\"goal\":\"verify open task counter\",\"kind\":\"固定\"}",
                              &stOut, &stErr),
            "DAO-134 start open task");
    }

    /* 3) Verify flow-wide brief counters, weak_alerts (incl. rates in markdown), rev watermark */
    eRc = dao__call_tool(pstCtx, &stDir, "dao_report", "{\"kind\":\"delivery_brief\"}", &stOut,
                         &stErr);
    CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr)),
          "DAO-134 populated flow-wide delivery_brief succeeds");
    if (NULL != pstJ)
    {
      const dao_json_st *pstTk = dao_json_obj_get(pstJ, "tasks");
      const dao_json_st *pstTr = dao_json_obj_get(pstJ, "tiers");
      const dao_json_st *pstDb = dao_json_obj_get(pstJ, "doubles");
      const dao_json_st *pstRv = dao_json_obj_get(pstJ, "reviews");
      const dao_json_st *pstMs = dao_json_obj_get(pstJ, "model_stats");
      const dao_json_st *pstDg = dao_json_obj_get(pstJ, "brief_digest");
      const dao_json_st *pstEv = dao_json_obj_get(pstJ, "ledger_events");
      const dao_json_st *pstMd = dao_json_obj_get(pstJ, "markdown");
      CHECK((NULL != pstTk) && (5 == dao_json_obj_get(pstTk, "total")->u.i64Val) &&
                (1 == dao_json_obj_get(pstTk, "open")->u.i64Val) &&
                (4 == dao_json_obj_get(pstTk, "finished")->u.i64Val),
            "DAO-134 task counts accurate (total=5 open=1 finished=4)");
      CHECK((NULL != pstTr) && (1 == dao_json_obj_get(pstTr, "L1")->u.i64Val) &&
                (2 == dao_json_obj_get(pstTr, "L2")->u.i64Val) &&
                (1 == dao_json_obj_get(pstTr, "L3-live")->u.i64Val),
            "DAO-134 tier counts accurate (L1=1 L2=2 L3-live=1)");
      CHECK((NULL != pstDb) && (3 == dao_json_obj_get(pstDb, "none")->u.i64Val) &&
                (1 == dao_json_obj_get(pstDb, "non_none")->u.i64Val),
            "DAO-134 doubles counts accurate (none=3 non_none=1)");
      CHECK((NULL != pstRv) && (4 == dao_json_obj_get(pstRv, "total")->u.i64Val) &&
                (1 == dao_json_obj_get(pstRv, "passed")->u.i64Val) &&
                (3 == dao_json_obj_get(pstRv, "rejected")->u.i64Val),
            "DAO-134 review counts accurate (passed=1 rejected=3)");
      CHECK((NULL != pstMs) && (1 == dao_json_obj_get(pstMs, "weak_alerts")->u.i64Val) &&
                (1u == dao_json_obj_get(pstMs, "weak_items")->u.stArr.uLen),
            "DAO-134 weak_alerts surfaces synth-weak-model");
      CHECK((NULL != pstMd) && (NULL != strstr(pstMd->u.pcStr, "gp=")) &&
                (NULL != strstr(pstMd->u.pcStr, "mm=")),
            "DAO-134 markdown includes weak_item green_pass_rate & mismatch_rate");
      CHECK((NULL != pstEv) && (pstEv->u.i64Val > 0),
            "DAO-134 ledger_events watermark advances");
      CHECK((NULL != pstDg) && (0 != strcmp(pstDg->u.pcStr, acDig0)),
            "DAO-134 brief_digest changes when ledger state changes");
      i64Ev1 = pstEv->u.i64Val;
      (void)snprintf(acDig1, sizeof(acDig1), "%s", pstDg->u.pcStr);
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    /* 4) Anti-hiding invariant: episode=ep-clean-002 scopes tasks=2 but STILL exposes weak_alerts=1 */
    eRc = dao__call_tool(pstCtx, &stQc, "dao_report",
                         "{\"kind\":\"交付体征\",\"episode\":\"ep-clean-002\"}", &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr)),
          "DAO-134 episode-scoped brief succeeds");
    if (NULL != pstJ)
    {
      const dao_json_st *pstTk = dao_json_obj_get(pstJ, "tasks");
      const dao_json_st *pstMs = dao_json_obj_get(pstJ, "model_stats");
      CHECK((NULL != pstTk) && (2 == dao_json_obj_get(pstTk, "total")->u.i64Val) &&
                (NULL != pstMs) && (1 == dao_json_obj_get(pstMs, "weak_alerts")->u.i64Val),
            "DAO-134 episode filter scopes tasks=2 while keeping flow-wide weak_alerts=1 visible");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    /* 5) Adding 1 open gap advances ledger_events watermark, sets gaps.open=1, mutates brief_digest */
    CHECK(DAO_ERR_OK == dao__call_tool(
                            pstCtx, &stPost, "dao_report_gap",
                            "{\"kind\":\"缺卡\",\"layer\":\"术\",\"goal\":\"测试缺口目标\","
                            "\"note\":\"测试缺口说明\",\"user_quotes\":\"N/A\"}",
                            &stOut, &stErr),
          "DAO-134 report_gap succeeds");
    eRc = dao__call_tool(pstCtx, &stDir, "dao_report", "{\"kind\":\"delivery_brief\"}", &stOut,
                         &stErr);
    CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr)),
          "DAO-134 delivery_brief after gap succeeds and parses");
    if (NULL != pstJ)
    {
      const dao_json_st *pstGp = dao_json_obj_get(pstJ, "gaps");
      const dao_json_st *pstDg = dao_json_obj_get(pstJ, "brief_digest");
      const dao_json_st *pstEv = dao_json_obj_get(pstJ, "ledger_events");
      CHECK((NULL != pstGp) && (1 == dao_json_obj_get(pstGp, "open")->u.i64Val) &&
                (NULL != pstEv) && (pstEv->u.i64Val > i64Ev1) && (NULL != pstDg) &&
                (0 != strcmp(pstDg->u.pcStr, acDig1)),
            "DAO-134 new open gap advances ledger_events, sets gaps.open=1, mutates brief_digest");
      (void)snprintf(acDig2, sizeof(acDig2), "%s", pstDg->u.pcStr);
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    /* 6) Tolerated debt check: [tolerate_and_proceed] surfaces flow_tolerated_debts_count=1 */
    CHECK('\0' != acWeakT0[0], "DAO-134 weak task 0 ID captured");
    if ('\0' != acWeakT0[0])
    {
      dao_sb_st stArgs;
      char acSTol[64];
      dao_sb_init(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-weak-001\","
          "\"content\":\"[tolerate_and_proceed] task=%s accept p1\","
          "\"quote\":\"总监容忍放行\"}",
          acWeakT0);
      eRc = dao__call_tool(pstCtx, &stDir, "dao_settled", stArgs.pcData, &stOut, &stErr);
      CHECK(DAO_ERR_OK == eRc, "DAO-134 record tolerance settled");
      dao__extract_str_field(stOut.pcData, "settled", acSTol, sizeof(acSTol));
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"verdict\":\"通过\",\"rating\":4,\"note\":\"tolerate\","
          "\"tolerance_ref\":\"%s\"}",
          acWeakT0, acSTol);
      eRc = dao__call_tool(pstCtx, &stDir, "dao_review", stArgs.pcData, &stOut, &stErr);
      CHECK(DAO_ERR_OK == eRc, "DAO-134 tolerated review succeeds");
      dao_sb_free(&stArgs);

      eRc = dao__call_tool(pstCtx, &stQc, "dao_report",
                           "{\"kind\":\"delivery_brief\",\"episode\":\"ep-clean-002\"}",
                           &stOut, &stErr);
      CHECK((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr)),
            "DAO-134 delivery_brief after tolerance succeeds and parses");
      if (NULL != pstJ)
      {
        const dao_json_st *pstTd = dao_json_obj_get(pstJ, "tolerated_debts_count");
        const dao_json_st *pstFTd = dao_json_obj_get(pstJ, "flow_tolerated_debts_count");
        const dao_json_st *pstDg = dao_json_obj_get(pstJ, "brief_digest");
        CHECK((NULL != pstTd) && (0 == pstTd->u.i64Val) && (NULL != pstFTd) &&
                  (1 == pstFTd->u.i64Val) && (NULL != pstDg) &&
                  (0 != strcmp(pstDg->u.pcStr, acDig2)),
              "DAO-134 episode filter keeps flow_tolerated_debts_count=1 visible & mutates digest");
        dao_json_free(pstJ);
        pstJ = NULL;
      }

      /* 7a) Explicit episode="*" vs omitted episode on populated ledger WITH rejected reviews + tolerated debt */
      {
        static const char *const s_apcTkK[] = {"total", "open", "finished", "abandoned",
                                               "overweight"};
        static const char *const s_apcRvK[] = {"total", "passed", "rejected", "tolerated"};
        CHECK((DAO_ERR_OK == dao__call_tool(pstCtx, &stDir, "dao_report",
                                            "{\"kind\":\"delivery_brief\"}", &stOut, &stErr)) &&
                  (DAO_ERR_OK == dao__call_tool(pstCtx, &stDir, "dao_report",
                                                "{\"kind\":\"delivery_brief\",\"episode\":\"*\"}",
                                                &stOut2, &stErr)) &&
                  (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr)) &&
                  (DAO_ERR_OK == dao_json_parse(stOut2.pcData, &pstJ2, &stErr)),
              "DAO-134 omitted episode & explicit episode='*' both succeed on populated ledger");
        if ((NULL != pstJ) && (NULL != pstJ2))
        {
          const dao_json_st *pstTd1 = dao_json_obj_get(pstJ, "tolerated_debts");
          const dao_json_st *pstTd2 = dao_json_obj_get(pstJ2, "tolerated_debts");
          CHECK((0 == strcmp(dao_json_obj_get(pstJ, "episode")->u.pcStr, "*")) &&
                    (0 == strcmp(dao_json_obj_get(pstJ2, "episode")->u.pcStr, "*")) &&
                    (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJ, "tasks"),
                                                         dao_json_obj_get(pstJ2, "tasks"),
                                                         s_apcTkK, 5u)) &&
                    (5 == dao_json_obj_get(dao_json_obj_get(pstJ2, "tasks"), "total")->u.i64Val) &&
                    (DM_TRUE == dao__json_subobj_ints_eq(dao_json_obj_get(pstJ, "reviews"),
                                                         dao_json_obj_get(pstJ2, "reviews"),
                                                         s_apcRvK, 4u)) &&
                    (dao_json_obj_get(dao_json_obj_get(pstJ2, "reviews"), "rejected")->u.i64Val >=
                     1) &&
                    (1 == dao_json_obj_get(pstJ, "tolerated_debts_count")->u.i64Val) &&
                    (1 == dao_json_obj_get(pstJ2, "tolerated_debts_count")->u.i64Val) &&
                    (NULL != pstTd1) && (NULL != pstTd2) && (1u == pstTd1->u.stArr.uLen) &&
                    (1u == pstTd2->u.stArr.uLen) &&
                    (0 == strcmp(dao_json_obj_get(pstTd1->u.stArr.ppstItems[0], "task")->u.pcStr,
                                 dao_json_obj_get(pstTd2->u.stArr.ppstItems[0], "task")->u.pcStr)) &&
                    (0 == strcmp(dao_json_obj_get(pstTd1->u.stArr.ppstItems[0], "tolerance_ref")
                                     ->u.pcStr,
                                 dao_json_obj_get(pstTd2->u.stArr.ppstItems[0], "tolerance_ref")
                                     ->u.pcStr)) &&
                    (0 == strcmp(dao_json_obj_get(pstJ, "brief_digest")->u.pcStr,
                                 dao_json_obj_get(pstJ2, "brief_digest")->u.pcStr)) &&
                    (DM_TRUE == dao__brief_md_equal_excl_at(
                                    dao_json_obj_get(pstJ, "markdown")->u.pcStr,
                                    dao_json_obj_get(pstJ2, "markdown")->u.pcStr)),
                "DAO-134 explicit episode='*' matches omitted episode (tasks/reviews/debts/md/digest)");

          /* 7b) Field parity: all flagged weak_items match contemporaneous dao_model_stats */
          {
            dao_json_st *pstMsFull = NULL;
            CHECK((DAO_ERR_OK ==
                   dao__call_tool(pstCtx, &stDir, "dao_model_stats", "{}", &stOut2, &stErr)) &&
                      (DAO_ERR_OK == dao_json_parse(stOut2.pcData, &pstMsFull, &stErr)),
                  "DAO-134 contemporaneous dao_model_stats succeeds");
            if (NULL != pstMsFull)
            {
              const dao_json_st *pstBrMs = dao_json_obj_get(pstJ, "model_stats");
              const dao_json_st *pstWi =
                  (NULL != pstBrMs) ? dao_json_obj_get(pstBrMs, "weak_items") : NULL;
              const dao_json_st *pstItems = dao_json_obj_get(pstMsFull, "items");
              size_t uFlagCnt = 0u;
              size_t uK = 0u;
              bool_t bParity = ((NULL != pstWi) && (DAO_JSON_ARR == pstWi->eType) &&
                                (NULL != pstItems) && (DAO_JSON_ARR == pstItems->eType))
                                   ? DM_TRUE
                                   : DM_FALSE;
              for (uK = 0u; (DM_TRUE == bParity) && (uK < pstItems->u.stArr.uLen); uK++)
              {
                const dao_json_st *pstMItem = pstItems->u.stArr.ppstItems[uK];
                const dao_json_st *pstFlag = dao_json_obj_get(pstMItem, "flag");
                if ((NULL != pstFlag) && (DAO_JSON_STR == pstFlag->eType) &&
                    ('\0' != pstFlag->u.pcStr[0]))
                {
                  if (uFlagCnt >= pstWi->u.stArr.uLen)
                  {
                    bParity = DM_FALSE;
                    break;
                  }
                  {
                    const dao_json_st *pstWItem = pstWi->u.stArr.ppstItems[uFlagCnt];
                    if ((0 != strcmp(dao_json_obj_get(pstWItem, "model")->u.pcStr,
                                     dao_json_obj_get(pstMItem, "model")->u.pcStr)) ||
                        (0 != strcmp(dao_json_obj_get(pstWItem, "role")->u.pcStr,
                                     dao_json_obj_get(pstMItem, "role")->u.pcStr)) ||
                        (dao__dbl_abs(dao_json_obj_get(pstWItem, "score")->u.dVal -
                                      dao_json_obj_get(pstMItem, "score")->u.dVal) > 1e-9) ||
                        (dao__dbl_abs(dao_json_obj_get(pstWItem, "green_pass_rate")->u.dVal -
                                      dao_json_obj_get(pstMItem, "green_pass_rate")->u.dVal) >
                         1e-9) ||
                        (dao__dbl_abs(dao_json_obj_get(pstWItem, "mismatch_rate")->u.dVal -
                                      dao_json_obj_get(pstMItem, "mismatch_rate")->u.dVal) >
                         1e-9) ||
                        (0 != strcmp(dao_json_obj_get(pstWItem, "flag")->u.pcStr,
                                     pstFlag->u.pcStr)))
                    {
                      bParity = DM_FALSE;
                      break;
                    }
                  }
                  uFlagCnt++;
                }
              }
              CHECK((DM_TRUE == bParity) && (uFlagCnt >= 1u) && (uFlagCnt == pstWi->u.stArr.uLen),
                    "DAO-134 weak_items full field parity (model/role/score/gp/mm/flag) vs model_stats");
              dao_json_free(pstMsFull);
            }
          }
          dao_json_free(pstJ);
          dao_json_free(pstJ2);
          pstJ = NULL;
          pstJ2 = NULL;
        }
      }
    }

    dao_ctx_free(pstCtx);
  }
  dao_actor_free(&stPost);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  dao_actor_free(&stUser);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stOut2);
  dao_sb_free(&stOut);
  dao_sb_free(&stArt);
  dao_sb_free(&stRoot);

  /* 7c) Isolated rate-only digest checks (V-06#2: mm-only clamped score + gp-only score-locked flip) */
  dao__test_dao134_isolated_rate_digests();
  return;
}

static void dao__test_usage_explicit_closed_no_fallback(void)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_ctx_st *pstCtx = NULL;
  dao_ctx_st *pstTiCtx = NULL;
  dao_actor_st stPostA;
  dao_actor_st stPostB;
  dao_actor_st stPostEmpty;
  dao_actor_st stDir;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acClosed[128];
  char acAbandoned[128];
  char acWait[128];
  char acOpenA[128];
  char acOpenB[128];
  char acDirTi[128];

  dao__make_tmp_path("dao_usage_nofallback", &stRoot);
  dao_sb_init(&stP);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_str_file(stP.pcData,
                      "[storage]\ngit_commit = false\n[gate]\nepisode_pattern = \"\"\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/dao/public/dao-ti-a.md", stRoot.pcData);
  dao__write_str_file(stP.pcData,
                      "---\nid: dao-ti-a\nlayer: 道\ntitle: 测试体道卡\nparent: []\nuses: []\n"
                      "use_when: 测试\nnot_when: 无\nproblem_types: [测试]\n"
                      "preconditions: [前提一]\nlifecycle: 在用\nversion: 1\n---\n"
                      "# 测试体道卡\n## 执行清单\n- [ ] 检查项一\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/dao/public/dao-a.md", stRoot.pcData);
  dao__write_str_file(stP.pcData,
                      "---\nid: dao-a\nlayer: 道\ntitle: 测试道卡\nparent: []\nuses: []\n"
                      "use_when: 测试\nnot_when: 无\nproblem_types: [测试]\n"
                      "preconditions: [前提一]\nlifecycle: 在用\nversion: 1\n---\n"
                      "# 测试道卡\n## 执行清单\n- [ ] 检查项一\n");
  (void)dao_sb_appendf(&stArt, "%s/out.txt", stRoot.pcData);
  dao__write_str_file(stArt.pcData, "ok\n");

  dao__make_actor(&stPostA, DAO_ROLE_POST, "编导·A", DM_FALSE);
  dao__make_actor(&stPostB, DAO_ROLE_POST, "编导·B", DM_FALSE);
  dao__make_actor(&stPostEmpty, DAO_ROLE_POST, "编导·空", DM_FALSE);
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监", DM_FALSE);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "DAO-138 usage ctx open succeeds");
  if (NULL != pstCtx)
  {
    /* Setup 1: waiting sibling task T_wait (initial watermark 139688 / 139688 / 0) */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPostA, "dao_start_task",
                             "{\"episode\":\"ep-u138\",\"subtask\":\"等待任务\",\"goal\":\"测等待任务不被覆盖\",\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-138 start T_wait");
    dao__extract_str_field(stOut.pcData, "task", acWait, sizeof(acWait));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"current_context\":139688,\"peak_context\":139688,\"compact_count\":0,\"turns\":12}",
                         acWait);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPostA, "dao_usage", stArgs.pcData, &stOut, &stErr),
          "DAO-138 seed T_wait watermark");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"upstream\":\"等待上游任务完成\"}", acWait);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPostA, "dao_wait", stArgs.pcData, &stOut, &stErr),
          "DAO-138 put T_wait into waiting");

    /* Setup 2: closed/finished task T_closed */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPostA, "dao_start_task",
                             "{\"episode\":\"ep-u138\",\"subtask\":\"已结案任务\",\"goal\":\"测显式已结案拒写\",\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-138 start T_closed");
    dao__extract_str_field(stOut.pcData, "task", acClosed, sizeof(acClosed));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-a\",\"task\":\"%s\"}", acClosed);
    (void)dao__call_tool(pstCtx, &stPostA, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-a\",\"reason\":\"选定\"}", acClosed);
    (void)dao__call_tool(pstCtx, &stPostA, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}",
                         acClosed, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPostA, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-138 finish T_closed");

    /* Setup 3: abandoned task T_abandoned */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPostA, "dao_start_task",
                             "{\"episode\":\"ep-u138\",\"subtask\":\"废弃任务\",\"goal\":\"测显式废弃拒写\",\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-138 start T_abandoned");
    dao__extract_str_field(stOut.pcData, "task", acAbandoned, sizeof(acAbandoned));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"撤销不再执行的任务\"}", acAbandoned);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPostA, "dao_abandon", stArgs.pcData, &stOut, &stErr),
          "DAO-138 abandon T_abandoned");

    /* Setup 4: active open sibling task T_openA (initial watermark 25000 / 25000 / 0) */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPostA, "dao_start_task",
                             "{\"episode\":\"ep-u138\",\"subtask\":\"进行中任务A\",\"goal\":\"测进行中任务不被污染\",\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-138 start T_openA");
    dao__extract_str_field(stOut.pcData, "task", acOpenA, sizeof(acOpenA));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"current_context\":25000,\"peak_context\":25000,\"compact_count\":0,\"turns\":3}",
                         acOpenA);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPostA, "dao_usage", stArgs.pcData, &stOut, &stErr),
          "DAO-138 seed T_openA watermark");

    /* Setup 5: another actor's open task T_openB (initial watermark 11000 / 11000 / 0) */
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstCtx, &stPostB, "dao_start_task",
                             "{\"episode\":\"ep-u138\",\"subtask\":\"进行中任务B\",\"goal\":\"测跨角色显式task拒写\",\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-138 start T_openB");
    dao__extract_str_field(stOut.pcData, "task", acOpenB, sizeof(acOpenB));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"current_context\":11000,\"peak_context\":11000,\"compact_count\":0,\"turns\":1}",
                         acOpenB);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPostB, "dao_usage", stArgs.pcData, &stOut, &stErr),
          "DAO-138 seed T_openB watermark");

    /* TC-138-U1: explicit closed task -> recorded=false EXPLICIT_TASK_CLOSED, 0 fallback */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"current_context\":83625,\"peak_context\":243814,\"compact_count\":2,\"turns\":99}",
                         acClosed);
    eRc = dao__call_tool(pstCtx, &stPostA, "dao_usage", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":false")) &&
              (NULL != strstr(stOut.pcData, "\"reason_code\":\"EXPLICIT_TASK_CLOSED\"")) &&
              (NULL != strstr(stOut.pcData, acClosed)),
          "TC-138-U1 explicit closed task returns recorded=false EXPLICIT_TASK_CLOSED");

    /* TC-138-U2: explicit abandoned task -> recorded=false EXPLICIT_TASK_ABANDONED */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"current_context\":77777,\"peak_context\":77777,\"compact_count\":1}",
                         acAbandoned);
    eRc = dao__call_tool(pstCtx, &stPostA, "dao_usage", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":false")) &&
              (NULL != strstr(stOut.pcData, "\"reason_code\":\"EXPLICIT_TASK_ABANDONED\"")),
          "TC-138-U2 explicit abandoned task returns recorded=false EXPLICIT_TASK_ABANDONED");

    /* TC-138-U3: explicit non-existent task -> recorded=false EXPLICIT_TASK_NOT_FOUND */
    eRc = dao__call_tool(pstCtx, &stPostA, "dao_usage",
                         "{\"task\":\"T9999-999999-NOPE\",\"current_context\":66666,\"peak_context\":66666}",
                         &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":false")) &&
              (NULL != strstr(stOut.pcData, "\"reason_code\":\"EXPLICIT_TASK_NOT_FOUND\"")),
          "TC-138-U3 explicit non-existent task returns recorded=false EXPLICIT_TASK_NOT_FOUND");

    /* TC-138-U4: explicit open task owned by another actor -> recorded=false EXPLICIT_TASK_NOT_OWNED */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"current_context\":55555,\"peak_context\":55555}",
                         acOpenA);
    eRc = dao__call_tool(pstCtx, &stPostB, "dao_usage", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":false")) &&
              (NULL != strstr(stOut.pcData, "\"reason_code\":\"EXPLICIT_TASK_NOT_OWNED\"")),
          "TC-138-U4 explicit task owned by another actor returns EXPLICIT_TASK_NOT_OWNED");

    /* TC-138-U5: non-string & explicit JSON null task args rejected with DAO_ERR_ARGS (0 fallback) */
    eRc = dao__call_tool(pstCtx, &stPostA, "dao_usage",
                         "{\"task\":12345,\"current_context\":1000}", &stOut, &stErr);
    CHECK(DAO_ERR_ARGS == eRc, "TC-138-U5a non-string task arg rejected with DAO_ERR_ARGS");

    eRc = dao__call_tool(pstCtx, &stPostA, "dao_usage",
                         "{\"task\":null,\"current_context\":99999,\"peak_context\":99999,\"compact_count\":3}",
                         &stOut, &stErr);
    CHECK(DAO_ERR_ARGS == eRc,
          "TC-138-U5b explicit JSON null task rejected with DAO_ERR_ARGS (never falls back to sibling)");

    /* Verify ZERO contamination of T_wait, T_openA, T_openB via dao_trace */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acWait);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPostA, "dao_trace", stArgs.pcData, &stOut, &stErr),
          "TC-138 trace T_wait");
    CHECK((NULL != strstr(stOut.pcData, "\"current_context\":139688")) &&
              (NULL != strstr(stOut.pcData, "\"peak_context\":139688")) &&
              (NULL != strstr(stOut.pcData, "\"compact_count\":0")),
          "TC-138 T_wait watermark 100% uncontaminated");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acOpenA);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPostA, "dao_trace", stArgs.pcData, &stOut, &stErr),
          "TC-138 trace T_openA");
    CHECK((NULL != strstr(stOut.pcData, "\"current_context\":25000")) &&
              (NULL != strstr(stOut.pcData, "\"peak_context\":25000")) &&
              (NULL != strstr(stOut.pcData, "\"compact_count\":0")),
          "TC-138 T_openA watermark 100% uncontaminated");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acOpenB);
    CHECK(DAO_ERR_OK == dao__call_tool(pstCtx, &stPostB, "dao_trace", stArgs.pcData, &stOut, &stErr),
          "TC-138 trace T_openB");
    CHECK((NULL != strstr(stOut.pcData, "\"current_context\":11000")) &&
              (NULL != strstr(stOut.pcData, "\"peak_context\":11000")),
          "TC-138 T_openB watermark 100% uncontaminated");

    /* TC-138-U6: omitted task preserves auto-selection (updates latest open task T_openA) */
    eRc = dao__call_tool(pstCtx, &stPostA, "dao_usage",
                         "{\"current_context\":31000,\"peak_context\":31000,\"turns\":5}",
                         &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":true")) &&
              (NULL != strstr(stOut.pcData, acOpenA)),
          "TC-138-U6 omitted task preserves auto-selection to latest open task T_openA");

    /* TC-138-U7: empty string task "" behaves like omitted (auto-selects T_openA) */
    eRc = dao__call_tool(pstCtx, &stPostA, "dao_usage",
                         "{\"task\":\"\",\"current_context\":32000,\"peak_context\":32000,\"turns\":6}",
                         &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":true")) &&
              (NULL != strstr(stOut.pcData, acOpenA)),
          "TC-138-U7 empty task string preserves auto-selection parity");

    /* TC-138-U8: omitted task with NO open tasks -> recorded=false NO_OPEN_TASK + legacy reason */
    eRc = dao__call_tool(pstCtx, &stPostEmpty, "dao_usage",
                         "{\"current_context\":1000,\"peak_context\":1000}", &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":false")) &&
              (NULL != strstr(stOut.pcData, "\"reason_code\":\"NO_OPEN_TASK\"")) &&
              (NULL != strstr(stOut.pcData, "no open task for current actor")),
          "TC-138-U8 omitted task with no open task keeps legacy reason + NO_OPEN_TASK");

    /* TC-138-U9: director explicit non-ti task -> recorded=false EXPLICIT_TASK_NOT_WRITABLE */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"current_context\":44444,\"peak_context\":44444}",
                         acOpenA);
    eRc = dao__call_tool(pstCtx, &stDir, "dao_usage", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":false")) &&
              (NULL != strstr(stOut.pcData, "\"reason_code\":\"EXPLICIT_TASK_NOT_WRITABLE\"")),
          "TC-138-U9 director explicit non-ti task returns EXPLICIT_TASK_NOT_WRITABLE");

    dao_ctx_free(pstCtx);
  }

  /* Verify director explicit open ti task still succeeds */
  eRc = dao_ctx_open(stRoot.pcData, "ti", &pstTiCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstTiCtx), "DAO-138 ti ctx open succeeds");
  if (NULL != pstTiCtx)
  {
    CHECK(DAO_ERR_OK ==
              dao__call_tool(pstTiCtx, &stDir, "dao_start_task",
                             "{\"episode\":\"ep-ti138\",\"subtask\":\"体维护\",\"goal\":\"测总监体任务可写\",\"kind\":\"固定\"}",
                             &stOut, &stErr),
          "DAO-138 director start ti task");
    dao__extract_str_field(stOut.pcData, "task", acDirTi, sizeof(acDirTi));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"current_context\":18000,\"peak_context\":18000}",
                         acDirTi);
    eRc = dao__call_tool(pstTiCtx, &stDir, "dao_usage", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":true")) &&
              (NULL != strstr(stOut.pcData, acDirTi)),
          "TC-138-U10 director explicit open ti task records successfully");
    dao_ctx_free(pstTiCtx);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stArt);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stP);
  dao_sb_free(&stRoot);
  dao_actor_free(&stDir);
  dao_actor_free(&stPostEmpty);
  dao_actor_free(&stPostB);
  dao_actor_free(&stPostA);
  return;
}

int main(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_mem_init();
  /* 隔离宿主机会话环境变量，防止单测在 Antigravity/Codex 内跑时误采宿主实时日志 */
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
  dao__make_tmp_path("dao_eng_test", &stRoot);
  dao__setup_fixture_repo(stRoot.pcData);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "dao_ctx_open fixture repo succeeds");
  if (NULL != pstCtx)
  {
    dao__test_tools_and_permissions(pstCtx);
    dao__test_bucket_a_gates(pstCtx, stRoot.pcData);
    dao__test_tc14_to_25_extended(pstCtx, stRoot.pcData);
    dao__test_write_rollback_and_repair(pstCtx, stRoot.pcData);
    dao__test_views_reports_export(pstCtx, stRoot.pcData);
    dao__test_w2_fixes_extra(pstCtx, stRoot.pcData);
    dao_ctx_free(pstCtx);
  }
  dao__test_tc13_empty_pattern();
  dao__test_usage_notices_and_3k_brief();
  dao__test_usage_explicit_closed_no_fallback();
  dao__test_six_principles();
  dao__test_v021_select_chain_and_quick();
  dao__test_dao041_select_chain_skip_gate();
  dao__test_dao050_a7_b5();
  dao__test_dao072_a5_qc_exemption();
  dao__test_dao088_review_and_select_chain();
  dao__test_dao121_m4_not_applicable();
  dao__test_dao121_m5_a5_hash_isolation();
  dao__test_tc32_prehash_nonblocking(stRoot.pcData);

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  dao__test_dao134_delivery_brief();
  dao__test_long_device_e2e();
  dao__check_slub_zero_leak();
  (void)printf("test_dao_engine: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
