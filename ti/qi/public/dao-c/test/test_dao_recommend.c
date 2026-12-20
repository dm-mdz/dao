/**
 ******************************************************************************
 * @file    test_dao_recommend.c
 * @author  dao
 * @version 0.2.0
 * @brief   选卡推荐与周边卡提示专项单测：覆盖 dao_search(task) M2 防漏、
 *          dao_select below/related 提示、dao_start_task candidates/recommended/
 *          ti_hints，以及 DM SLUB 全槽 0 泄漏核验。
 ******************************************************************************
 */

#include "dao_internal.h"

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
                            dm_in const char *pcName)
{
  memset(pstAct, 0, sizeof(*pstAct));
  pstAct->eRole = eRole;
  pstAct->pcName = dao_strdup_tag(pcName, DAO_MEM_TAG_SERVICE);
  pstAct->pcPlatform = dao_strdup_tag("test", DAO_MEM_TAG_SERVICE);
  pstAct->bVerified = DM_FALSE;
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

  *ppstJson = NULL;
  dao_sb_init(&stOut);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = pstAct;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = pcArgs;
  eRc = dao_call(&stReq, &stOut, &stErr);
  if (DAO_ERR_OK == eRc)
  {
    (void)dao_json_parse(stOut.pcData, ppstJson, &stErr);
  }
  dao_sb_free(&stOut);
  return eRc;
}

static const char *dao__jstr(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);

  if ((NULL != pstV) && (DAO_JSON_STR == pstV->eType))
  {
    return pstV->u.pcStr;
  }
  return NULL;
}

static int64 dao__jint(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);

  if ((NULL != pstV) && (DAO_JSON_INT == pstV->eType))
  {
    return pstV->u.i64Val;
  }
  return -1;
}

static double dao__jnum(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);

  if ((NULL != pstV) && (DAO_JSON_NUM == pstV->eType))
  {
    return pstV->u.dVal;
  }
  if ((NULL != pstV) && (DAO_JSON_INT == pstV->eType))
  {
    return (double)pstV->u.i64Val;
  }
  return -1.0;
}

static const dao_json_st *dao__arr_find_id(dm_in const dao_json_st *pstArr, dm_in const char *pcId)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    const char *pcCur = dao__jstr(pstIt, "id");
    if ((NULL != pcCur) && (0 == strcmp(pcCur, pcId)))
    {
      return pstIt;
    }
  }
  return NULL;
}

static void dao__setup_ti_and_daos(dm_in const char *pcRoot)
{
  dao__write_file(pcRoot, "ti/config.toml",
                  "[storage]\ngit_commit = false\n\n[gate]\nepisode_pattern = \"\"\n");
  dao__write_file(
      pcRoot, "ti/dao/public/dao-ti-root.md",
      "---\nid: dao-ti-root\nlayer: 道\ntitle: 体层总道\nparent: []\nuses: []\n"
      "use_when: 体层维护\nnot_when: 业务流\nproblem_types: [治理]\n"
      "preconditions:\n  - 明确治理目标\n  - 边界清晰\nlifecycle: 在用\nversion: 1\n---\n"
      "# 体层总道\n\n## 原则\n\n中立。\n\n## 执行清单\n\n1. 核对体用\n2. 检门禁\n3. 归档\n");
  dao__write_file(
      pcRoot, "ti/fa/public/fa-ti-judge.md",
      "---\nid: fa-ti-judge\nlayer: 法\ntitle: 裁决方法\nparent: [dao-ti-root]\n"
      "uses: []\nuse_when: 总监裁决待判断\nnot_when: 无\nproblem_types: [裁决]\n"
      "preconditions:\n  - 有待判断\n  - 有证据\nlifecycle: 在用\nversion: 1\n---\n"
      "# 裁决方法\n\n## 原则\n\n客观。\n\n## 执行清单\n\n1. 读证据\n2. 定级\n3. 记录\n");
  dao__write_file(pcRoot, "ti/shu/public/shu-ti-blind-review.md",
                  "---\nid: shu-ti-blind-review\nlayer: 术\ntitle: 独立冷盲审\n"
                  "parent: [fa-ti-judge]\nuses: []\nuse_when: 质检复核交付\nnot_when: 自审\n"
                  "problem_types: [盲区]\npreconditions:\n  - 未参与实现\n  - 有成品\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 独立冷盲审\n\n## 原则\n\n独立。\n");
  dao__write_file(pcRoot, "ti/shu/public/shu-ti-handoff.md",
                  "---\nid: shu-ti-handoff\nlayer: 术\ntitle: 交接防衰减\n"
                  "parent: [fa-ti-judge]\nuses: []\nuse_when: 跨会话交接\nnot_when: 无\n"
                  "problem_types: [交接]\npreconditions:\n  - 有产出\n  - 有状态\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 交接防衰减\n\n## 原则\n\n无损。\n");

  dao__write_file(pcRoot, "yong/rec-flow/dao/public/dao-core.md",
                  "---\nid: dao-core\nlayer: 道\ntitle: 工程质量总道\nparent: []\n"
                  "uses: [shi-side-ref]\nuse_when: 核心系统开发\nnot_when: 纯视觉\n"
                  "problem_types: [稳定性, 质量]\npreconditions:\n  - 有需求\n  - 有设计\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 工程质量总道\n\n## 原则\n\n稳。\n\n"
                  "## 执行清单\n\n1. 对齐\n2. 验证\n3. 归档\n");
  dao__write_file(pcRoot, "yong/rec-flow/dao/public/dao-visual.md",
                  "---\nid: dao-visual\nlayer: 道\ntitle: 视觉呈现总道\nparent: []\nuses: []\n"
                  "use_when: 视觉排版与色彩\nnot_when: 底层内存\nproblem_types: [审美]\n"
                  "preconditions:\n  - 有风格板\n  - 有受众\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 视觉呈现总道\n\n## 原则\n\n克制。\n");
  dao__write_file(
      pcRoot, "yong/rec-flow/dao/public/dao-cand.md",
      "---\nid: dao-cand\nlayer: 道\ntitle: 候选道卡\nparent: []\nuses: []\n"
      "use_when: 未转正\nnot_when: 正式\nproblem_types: [草稿]\n"
      "preconditions:\n  - 仅试写\n  - 未评审\nlifecycle: 候选\nversion: 1\n---\n# 候选\n");
  dao__write_file(
      pcRoot, "yong/rec-flow/dao/public/dao-ret.md",
      "---\nid: dao-ret\nlayer: 道\ntitle: 退役道卡\nparent: []\nuses: []\n"
      "use_when: 旧规范\nnot_when: 新任务\nproblem_types: [废弃]\n"
      "preconditions:\n  - 已淘汰\n  - 勿用\nlifecycle: 退役\nversion: 1\n---\n# 退役\n");
  return;
}

static void dao__setup_work_cards(dm_in const char *pcRoot)
{
  int iIdx = 0;

  dao__write_file(pcRoot, "yong/rec-flow/fa/public/fa-arch.md",
                  "---\nid: fa-arch\nlayer: 法\ntitle: 架构契约方法\nparent: [dao-core]\n"
                  "uses: [shu-cross-ref]\nuse_when: 架构设计与接口契约\nnot_when: 临时脚本\n"
                  "problem_types: [架构, 契约]\npreconditions:\n  - 有接口清单\n  - 有边界\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 架构契约方法\n\n## 执行清单\n\n"
                  "1. 冻契约\n2. 审边界\n3. 落单测\n");
  dao__write_file(pcRoot, "yong/rec-flow/fa/public/fa-perf.md",
                  "---\nid: fa-perf\nlayer: 法\ntitle: 性能压测方法\nparent: [dao-core]\nuses: []\n"
                  "use_when: 吞吐与延迟优化\nnot_when: 原型期\nproblem_types: [延迟, 吞吐]\n"
                  "preconditions:\n  - 有基线\n  - 有指标\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 性能压测方法\n");
  dao__write_file(pcRoot, "yong/rec-flow/fa/public/fa-stopped.md",
                  "---\nid: fa-stopped\nlayer: 法\ntitle: 停工待批方法\nparent: [dao-core]\n"
                  "uses: []\nuse_when: 测试停工过滤\nnot_when: 正常流\nproblem_types: [停工]\n"
                  "preconditions:\n  - 条件甲\n  - 条件乙\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 停工待批方法\n");
  dao__write_file(pcRoot, "yong/rec-flow/fa/public/fa-style.md",
                  "---\nid: fa-style\nlayer: 法\ntitle: 视觉风格方法\nparent: [dao-visual]\n"
                  "uses: []\nuse_when: 视觉色彩排版\nnot_when: 后端\nproblem_types: [色彩]\n"
                  "preconditions:\n  - 有色板\n  - 有参考\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 视觉风格方法\n");
  dao__write_file(pcRoot, "yong/rec-flow/shu/public/shu-mem.md",
                  "---\nid: shu-mem\nlayer: 术\ntitle: 内存安全术\nparent: [fa-arch]\n"
                  "uses: [shu-cross-ref]\nuse_when: 内存分配与泄漏排查\nnot_when: 纯文案\n"
                  "problem_types: [内存泄漏, 内存安全]\npreconditions:\n  - 有源码\n  - 有编译器\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 内存安全术\n\n## 执行清单\n\n"
                  "1. 配对释放\n2. 跑ASan\n3. 查SLUB\n");
  dao__write_file(pcRoot, "yong/rec-flow/shu/public/shu-proto.md",
                  "---\nid: shu-proto\nlayer: 术\ntitle: 协议对齐术\nparent: [fa-arch]\nuses: []\n"
                  "use_when: 接口联调与字段校验\nnot_when: 单机脚本\nproblem_types: [字段错配]\n"
                  "preconditions:\n  - 有Schema\n  - 有对端\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 协议对齐术\n\n## 执行清单\n\n1. 核字段\n2. 核错误码\n3. 核回归\n");
  dao__write_file(
      pcRoot, "yong/rec-flow/shu/public/shu-cross-ref.md",
      "---\nid: shu-cross-ref\nlayer: 术\ntitle: 跨链压测术\nparent: [fa-perf]\n"
      "uses: []\nuse_when: 基准回归监控\nnot_when: 无\nproblem_types: [性能回归]\n"
      "preconditions:\n  - 有基准\n  - 有机器\nlifecycle: 在用\nversion: 1\n---\n# 跨链\n");
  dao__write_file(pcRoot, "yong/rec-flow/qi/public/qi-gate.md",
                  "---\nid: qi-gate\nlayer: 器\ntitle: 门禁检查器\nparent: [shu-mem]\nuses: []\n"
                  "use_when: 自动静态门禁\nnot_when: 手工评审\nproblem_types: [门禁]\n"
                  "preconditions:\n  - 已安装工具链\n  - 源码已保存\n  - 待起草\n"
                  "lifecycle: 在用\nversion: 1\n---\n# 门禁检查器\n\n## 执行清单\n\n"
                  "1. 跑格式化\n2. 跑编译\n3. 跑单测\n");
  dao__write_file(
      pcRoot, "yong/rec-flow/qi/public/qi-asan.md",
      "---\nid: qi-asan\nlayer: 器\ntitle: 消毒器检查\nparent: [shu-mem]\nuses: []\n"
      "use_when: ASan内存越界检测\nnot_when: 生产发布\nproblem_types: [越界]\n"
      "preconditions:\n  - 支持Sanitizer\n  - 有单测\nlifecycle: 在用\nversion: 1\n---\n"
      "# 消毒器检查\n");
  dao__write_file(
      pcRoot, "yong/rec-flow/shi/public/common/shi-side-ref.md",
      "---\nid: shi-side-ref\nlayer: 势\ntitle: 协作侧卡\nparent: []\nuses: []\n"
      "use_when: 全程协同参考\nnot_when: 无\nproblem_types: [协作]\n"
      "preconditions:\n  - 任务开始\n  - 明确分工\nlifecycle: 在用\nversion: 1\n---\n# 侧卡\n");
  dao__write_file(
      pcRoot, "yong/rec-flow/shi/public/bot/shi-team-core.md",
      "---\nid: shi-team-core\nlayer: 势\ntitle: 核心任务表：核心研发岗位\nparent: []\n"
      "uses: [shu-proto, qi-asan]\nuse_when: 核心岗日常任务\nnot_when: 视觉岗\n"
      "problem_types: [分工]\npreconditions:\n  - 已派活\n  - 有仓\nlifecycle: 在用\nversion: "
      "1\n---\n"
      "# 核心任务表\n\n## 做法\n\n"
      "| # | 阶段 | 小任务（检索目标） | 类 | 产出 | 验收 | 可能命中的卡 |\n"
      "| --- | --- | --- | --- | --- | --- | --- |\n"
      "| 1 | S4 | 1.x 内存安全与契约开发（第1批） | 固定 | 代码 | 绿 | `shu-mem`、`qi-gate` |\n"
      "| 2 | S4 | 接口联调 | 固定 | 日志 | 绿 | `shu-proto` |\n"
      "| 3 | S5 | 接口联调 | 固定 | 报告 | 绿 | `qi-asan` |\n");

  for (iIdx = 1; iIdx <= 12; iIdx++)
  {
    char acRel[128];
    char acBody[512];
    const char *pcTitle = (7 == iIdx) ? "色彩规范校验术" : "视觉排版细则术";
    const char *pcUse = (7 == iIdx) ? "色彩规范与对比度核验" : "常规版式布局";
    const char *pcProb = (7 == iIdx) ? "色彩规范" : "版式";

    (void)snprintf(acRel, sizeof(acRel), "yong/rec-flow/shu/public/shu-s%02d.md", iIdx);
    (void)snprintf(acBody, sizeof(acBody),
                   "---\nid: shu-s%02d\nlayer: 术\ntitle: %s%02d\nparent: [fa-style]\nuses: []\n"
                   "use_when: %s\nnot_when: 后端\nproblem_types: [%s]\n"
                   "preconditions:\n  - 有稿件\n  - 有规范\nlifecycle: 在用\nversion: 1\n---\n"
                   "# %s%02d\n",
                   iIdx, pcTitle, iIdx, pcUse, pcProb, pcTitle, iIdx);
    dao__write_file(pcRoot, acRel, acBody);
  }
  return;
}

static void dao__test_start_task_hints(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stPost;
  dao_json_st *pstJ = NULL;
  dao_sb_st stArt;
  dao_sb_st stArgs;
  char acTask[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stPost, DAO_ROLE_POST, "核心·alpha");
  dao_sb_init(&stArt);
  dao_sb_init(&stArgs);
  (void)dao_sb_appendf(&stArt, "%s/rec_art.txt", pcRoot);
  dao__write_file(pcRoot, "rec_art.txt", "artifact");

  /* 0) flow=往上带 依然强制拒绝 */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-01\",\"subtask\":\"测试\",\"goal\":\"验证禁往上带\","
                  "\"kind\":\"固定\",\"flow\":\"往上带\"}",
                  &pstJ);
  CHECK(DAO_ERR_GATE == eRc, "flow=往上带 remains strictly rejected");
  dao_json_free(pstJ);

  /* 1) 开任务：next_layer=道 + candidates 全览（过滤候选/退役/体卡）+ team_card 匹配 + goal_match
   */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-01\",\"subtask\":\"内存安全与契约开发（第2批）\","
                  "\"goal\":\"排查延迟与架构契约\",\"kind\":\"固定\",\"stage\":\"S4\"}",
                  &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "start_task succeeds for 核心·alpha");
  if (NULL != pstJ)
  {
    const dao_json_st *pstCands = dao_json_obj_get(pstJ, "candidates");
    const dao_json_st *pstRecs = dao_json_obj_get(pstJ, "recommended");
    const dao_json_st *pstQiRec = dao__arr_find_id(pstRecs, "qi-gate");
    const dao_json_st *pstMemRec = dao__arr_find_id(pstRecs, "shu-mem");
    const dao_json_st *pstPar = (NULL != pstQiRec) ? dao_json_obj_get(pstQiRec, "parent") : NULL;
    size_t uI = 0u;
    bool_t bHasGoalMatch = DM_FALSE;
    bool_t bHasDaoInRec = DM_FALSE;

    (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
    CHECK((NULL != dao__jstr(pstJ, "next_layer")) &&
              (0 == strcmp(dao__jstr(pstJ, "next_layer"), "\xe9\x81\x93")),
          "start_task returns next_layer=道");
    CHECK((NULL != pstCands) && (DAO_JSON_ARR == pstCands->eType) &&
              (2u == pstCands->u.stArr.uLen) && (NULL != dao__arr_find_id(pstCands, "dao-core")) &&
              (NULL != dao__arr_find_id(pstCands, "dao-visual")) &&
              (NULL == dao__arr_find_id(pstCands, "dao-cand")) &&
              (NULL == dao__arr_find_id(pstCands, "dao-ret")) &&
              (NULL == dao__arr_find_id(pstCands, "dao-ti-root")),
          "candidates lists all eligible yong dao cards and filters candidate/retired/ti");
    CHECK((NULL != pstRecs) && (DAO_JSON_ARR == pstRecs->eType) && (pstRecs->u.stArr.uLen <= 8u) &&
              (NULL != pstMemRec) && (0 == strcmp(dao__jstr(pstMemRec, "source"), "team_card")) &&
              (NULL != pstQiRec) && (0 == strcmp(dao__jstr(pstQiRec, "source"), "team_card")),
          "recommended extracts team_card row matches after normalizing index/parens");
    CHECK((NULL != pstPar) && (DAO_JSON_ARR == pstPar->eType) && (3u == pstPar->u.stArr.uLen) &&
              (0 == strcmp(pstPar->u.stArr.ppstItems[0]->u.pcStr, "shu-mem")) &&
              (0 == strcmp(pstPar->u.stArr.ppstItems[1]->u.pcStr, "fa-arch")) &&
              (0 == strcmp(pstPar->u.stArr.ppstItems[2]->u.pcStr, "dao-core")),
          "recommended qi-gate includes full parent chain up to dao layer");
    for (uI = 0u; (NULL != pstRecs) && (uI < pstRecs->u.stArr.uLen); uI++)
    {
      const char *pcSrc = dao__jstr(pstRecs->u.stArr.ppstItems[uI], "source");
      const char *pcLay = dao__jstr(pstRecs->u.stArr.ppstItems[uI], "layer");
      if ((NULL != pcSrc) && (0 == strcmp(pcSrc, "goal_match")))
      {
        bHasGoalMatch = DM_TRUE;
      }
      if ((NULL != pcLay) && (0 == strcmp(pcLay, "\xe9\x81\x93")))
      {
        bHasDaoInRec = DM_TRUE;
      }
    }
    CHECK((DM_TRUE == bHasGoalMatch) && (DM_FALSE == bHasDaoInRec),
          "recommended supplements goal_match work cards and excludes dao cards");
    CHECK(NULL == dao_json_obj_get(pstJ, "ti_hints"), "post role does not receive ti_hints");
    dao_json_free(pstJ);
  }

  /* 完成一次任务（选 dao-core -> fa-arch -> shu-proto），测试 history 来源 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-core\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-arch\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"shu-proto\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acTask,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &pstJ),
        "finish first task to seed history");
  dao_json_free(pstJ);

  /* 再开同类小任务：shu-proto 出现在 recommended 中且 source=history */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-01\",\"subtask\":\"内存安全与契约开发（第3批）\","
                  "\"goal\":\"复验历史推荐来源\",\"kind\":\"固定\",\"stage\":\"S4\"}",
                  &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "start_task #2 succeeds");
  if (NULL != pstJ)
  {
    const dao_json_st *pstRecs = dao_json_obj_get(pstJ, "recommended");
    const dao_json_st *pstHist = dao__arr_find_id(pstRecs, "shu-proto");
    CHECK((NULL != pstHist) && (0 == strcmp(dao__jstr(pstHist, "source"), "history")),
          "recommended includes previous same-subtask card with source=history");
    (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
  }
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理历史测试\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);

  dao_sb_free(&stArt);
  dao_sb_free(&stArgs);
  dao_actor_free(&stPost);
  return;
}

static void dao__test_start_stage_and_ti(dm_io dao_ctx_st *pstCtx)
{
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_actor_st stDir;
  dao_json_st *pstJ = NULL;
  dao_sb_st stArgs;
  char acTask[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stPost, DAO_ROLE_POST, "核心·alpha");
  dao__make_actor(&stQc, DAO_ROLE_QC, "质检·beta");
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·boss");
  dao_sb_init(&stArgs);

  /* 2) 同名多行时按 stage 精筛（接口联调 + S5 -> qi-asan） */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-01\",\"subtask\":\"接口联调\","
                  "\"goal\":\"阶段精筛\",\"kind\":\"固定\",\"stage\":\"S5\"}",
                  &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "start_task stage disambiguation succeeds");
  if (NULL != pstJ)
  {
    const dao_json_st *pstRecs = dao_json_obj_get(pstJ, "recommended");
    const dao_json_st *pstRow = dao__arr_find_id(pstRecs, "qi-asan");
    CHECK((NULL != pstRow) && (0 == strcmp(dao__jstr(pstRow, "source"), "team_card")),
          "team_card disambiguates duplicate subtask rows by stage=S5");
    (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理阶段测试\"}", acTask);
    (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &pstJ);
    dao_json_free(pstJ);
  }

  /* 3) 表格未命中行回退岗位卡 uses（shu-proto / qi-asan） */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-01\",\"subtask\":\"未登记新任务\","
                  "\"goal\":\"测试回退uses\",\"kind\":\"固定\"}",
                  &pstJ);
  if (NULL != pstJ)
  {
    const dao_json_st *pstRecs = dao_json_obj_get(pstJ, "recommended");
    const dao_json_st *pstU1 = dao__arr_find_id(pstRecs, "shu-proto");
    const dao_json_st *pstU2 = dao__arr_find_id(pstRecs, "qi-asan");
    CHECK((NULL != pstU1) && (0 == strcmp(dao__jstr(pstU1, "source"), "team_card")) &&
              (NULL != pstU2) && (0 == strcmp(dao__jstr(pstU2, "source"), "team_card")),
          "team_card falls back to post card uses when subtask row does not match");
    (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理回退测试\"}", acTask);
    (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &pstJ);
    dao_json_free(pstJ);
  }

  /* 4) 质检与总监在用域开任务获得 ti_hints（仅列存在的体卡），体域不开跨层 ti_hints */
  eRc = dao__call(pstCtx, &stQc, "dao_start_task",
                  "{\"episode\":\"ep-01\",\"subtask\":\"冷盲质检\","
                  "\"goal\":\"独立复核产出\",\"kind\":\"固定\"}",
                  &pstJ);
  if (NULL != pstJ)
  {
    const dao_json_st *pstTi = dao_json_obj_get(pstJ, "ti_hints");
    CHECK((NULL != pstTi) && (DAO_JSON_ARR == pstTi->eType) &&
              (NULL != dao__arr_find_id(pstTi, "shu-ti-blind-review")) &&
              (NULL != dao__arr_find_id(pstTi, "shu-ti-handoff")) &&
              (NULL != dao__arr_find_id(pstTi, "fa-ti-judge")) &&
              (NULL == dao__arr_find_id(pstTi, "fa-ti-revise")),
          "QC in yong domain receives existing ti_hints only");
    (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理质检测试\"}", acTask);
    (void)dao__call(pstCtx, &stQc, "dao_abandon", stArgs.pcData, &pstJ);
    dao_json_free(pstJ);
  }
  eRc = dao__call(pstCtx, &stDir, "dao_start_task",
                  "{\"episode\":\"ep-01\",\"subtask\":\"总监抽查\","
                  "\"goal\":\"裁决与交接\",\"kind\":\"固定\"}",
                  &pstJ);
  if (NULL != pstJ)
  {
    const dao_json_st *pstTi = dao_json_obj_get(pstJ, "ti_hints");
    CHECK((NULL != pstTi) && (DAO_JSON_ARR == pstTi->eType) && (pstTi->u.stArr.uLen >= 3u) &&
              (0 == strcmp(dao__jstr(pstTi->u.stArr.ppstItems[0], "id"), "fa-ti-judge")),
          "director in yong domain receives ti_hints led by fa-ti-judge");
    (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理总监用域测试\"}", acTask);
    (void)dao__call(pstCtx, &stDir, "dao_abandon", stArgs.pcData, &pstJ);
    dao_json_free(pstJ);
  }
  eRc = dao__call(pstCtx, &stDir, "dao_start_task",
                  "{\"episode\":\"ep-01\",\"subtask\":\"体层维护\","
                  "\"goal\":\"治理卡库\",\"kind\":\"固定\",\"domain\":\"体\"}",
                  &pstJ);
  if (NULL != pstJ)
  {
    const dao_json_st *pstCands = dao_json_obj_get(pstJ, "candidates");
    CHECK((NULL != dao__arr_find_id(pstCands, "dao-ti-root")) &&
              (NULL == dao_json_obj_get(pstJ, "ti_hints")),
          "director in ti domain gets ti candidates without duplicate ti_hints");
    (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
    dao_json_free(pstJ);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理总监体域测试\"}", acTask);
    (void)dao__call(pstCtx, &stDir, "dao_abandon", stArgs.pcData, &pstJ);
    dao_json_free(pstJ);
  }

  dao_sb_free(&stArgs);
  dao_actor_free(&stPost);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  return;
}

static void dao__test_select_below_and_related(dm_io dao_ctx_st *pstCtx)
{
  dao_actor_st stPost;
  dao_json_st *pstJ = NULL;
  dao_sb_st stArgs;
  char acTask[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stPost, DAO_ROLE_POST, "核心·sel");
  dao_sb_init(&stArgs);

  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-02\",\"subtask\":\"验证选卡提示\","
                  "\"goal\":\"校验below和related\",\"kind\":\"固定\"}",
                  &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "start task for select hints test");
  (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
  dao_json_free(pstJ);

  /* 选 dao-core -> below=[fa-arch, fa-perf, fa-stopped], related=[shi-side-ref(uses),
   * dao-visual(sibling)] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-core\"}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "select dao-core succeeds");
  if (NULL != pstJ)
  {
    const dao_json_st *pstBelow = dao_json_obj_get(pstJ, "below");
    const dao_json_st *pstRel = dao_json_obj_get(pstJ, "related");
    const dao_json_st *pstFaArch = dao__arr_find_id(pstBelow, "fa-arch");
    const dao_json_st *pstUses = dao__arr_find_id(pstRel, "shi-side-ref");
    const dao_json_st *pstSib = dao__arr_find_id(pstRel, "dao-visual");

    CHECK((NULL != pstBelow) && (3u == pstBelow->u.stArr.uLen) && (NULL != pstFaArch) &&
              (NULL != dao__arr_find_id(pstBelow, "fa-perf")) &&
              (NULL == dao__arr_find_id(pstBelow, "fa-style")) &&
              (2 == dao__jint(pstFaArch, "preconditions_count")) &&
              (NULL != dao__jstr(pstFaArch, "use_when")) &&
              (NULL != dao__jstr(pstFaArch, "not_when")),
          "select dao-core attaches below with direct fa children and preconditions_count");
    CHECK((NULL != pstRel) && (pstRel->u.stArr.uLen <= 6u) && (NULL != pstUses) &&
              (0 == strcmp(dao__jstr(pstUses, "relation"), "uses")) && (NULL != pstSib) &&
              (0 == strcmp(dao__jstr(pstSib, "relation"), "sibling")) &&
              (NULL == dao__arr_find_id(pstRel, "dao-core")) &&
              (NULL == dao__arr_find_id(pstRel, "fa-arch")),
          "select dao-core attaches related (uses + sibling) without duplicating selected/below");
    dao_json_free(pstJ);
  }

  /* 选 fa-arch -> below=[shu-mem, shu-proto], related=[shu-cross-ref(uses), fa-perf(sibling)] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-arch\"}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "select fa-arch succeeds");
  if (NULL != pstJ)
  {
    const dao_json_st *pstBelow = dao_json_obj_get(pstJ, "below");
    const dao_json_st *pstRel = dao_json_obj_get(pstJ, "related");
    const dao_json_st *pstUses = dao__arr_find_id(pstRel, "shu-cross-ref");
    const dao_json_st *pstSib = dao__arr_find_id(pstRel, "fa-perf");

    CHECK((NULL != pstBelow) && (2u == pstBelow->u.stArr.uLen) &&
              (NULL != dao__arr_find_id(pstBelow, "shu-mem")) &&
              (NULL != dao__arr_find_id(pstBelow, "shu-proto")),
          "select fa-arch attaches direct shu below cards");
    CHECK((NULL != pstUses) && (0 == strcmp(dao__jstr(pstUses, "relation"), "uses")) &&
              (NULL != pstSib) && (0 == strcmp(dao__jstr(pstSib, "relation"), "sibling")),
          "select fa-arch attaches uses=shu-cross-ref and sibling=fa-perf");
    dao_json_free(pstJ);
  }

  /* 选 shu-mem -> below=[qi-asan, qi-gate(preconditions_count=2 跳过占位)], related 含 shu-proto */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"shu-mem\"}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "select shu-mem succeeds");
  if (NULL != pstJ)
  {
    const dao_json_st *pstBelow = dao_json_obj_get(pstJ, "below");
    const dao_json_st *pstQiGate = dao__arr_find_id(pstBelow, "qi-gate");
    const dao_json_st *pstRel = dao_json_obj_get(pstJ, "related");

    CHECK((NULL != pstBelow) && (2u == pstBelow->u.stArr.uLen) && (NULL != pstQiGate) &&
              (2 == dao__jint(pstQiGate, "preconditions_count")),
          "select shu-mem attaches qi below cards with non-placeholder preconditions_count");
    CHECK((NULL != dao__arr_find_id(pstRel, "shu-proto")) &&
              (NULL != dao__arr_find_id(pstRel, "shu-cross-ref")),
          "select shu-mem attaches sibling shu-proto and uses shu-cross-ref");
    dao_json_free(pstJ);
  }

  /* 选 qi-gate -> 链结束无 below，related 提示兄弟 qi-asan */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"qi-gate\"}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  if (NULL != pstJ)
  {
    const dao_json_st *pstRel = dao_json_obj_get(pstJ, "related");
    CHECK((NULL == dao_json_obj_get(pstJ, "below")) &&
              (NULL != dao__arr_find_id(pstRel, "qi-asan")),
          "select final qi-gate omits below and still hints sibling qi-asan");
    dao_json_free(pstJ);
  }

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理选卡提示测试\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);

  dao_sb_free(&stArgs);
  dao_actor_free(&stPost);
  return;
}

static void dao__test_search_task_m2(dm_io dao_ctx_st *pstCtx)
{
  dao_actor_st stPost;
  dao_actor_st stDir;
  dao_json_st *pstJ = NULL;
  dao_sb_st stArgs;
  char acTask[64];
  char acDraft[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stPost, DAO_ROLE_POST, "核心·srch");
  dao__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·srch");
  dao_sb_init(&stArgs);

  /* 构造停工卡 fa-stopped：改法卡草稿 + 总监定等级=中 -> 待用户批(bStop=true) */
  eRc = dao__call(
      pstCtx, &stDir, "dao_draft",
      "{\"kind\":\"改卡\",\"card\":\"fa-stopped\",\"change\":\"措辞\",\"what\":\"停工测试\","
      "\"content\":\"---\\nid: fa-stopped\\nlayer: 法\\ntitle: 停工待批方法修订\\n"
      "parent: [dao-core]\\nuses: []\\nuse_when: 测试停工过滤\\nnot_when: 正常流\\n"
      "problem_types: [停工]\\npreconditions:\\n  - 条件甲\\n  - 条件乙\\n"
      "lifecycle: 在用\\nversion: 1\\n---\\n# 停工待批方法\\n\"}",
      &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "draft fa-stopped for stop-work filtering test");
  (void)snprintf(acDraft, sizeof(acDraft), "%s", dao__jstr(pstJ, "draft"));
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"decision\":\"定等级\",\"level\":\"中\"}",
                       acDraft);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_approve", stArgs.pcData, &pstJ),
        "mark fa-stopped draft as medium -> enters stop-work state");
  dao_json_free(pstJ);

  /* 1) 道层 <=10 候选池：搜完全不匹配的随机词也全部列出（matching=0.0，绝不返回空） */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-03\",\"subtask\":\"验证M2搜索\","
                  "\"goal\":\"防漏检索测试\",\"kind\":\"固定\"}",
                  &pstJ);
  (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
  dao_json_free(pstJ);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"xyz完全不可能命中的词999\"}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "task search with unmatched query succeeds");
  if (NULL != pstJ)
  {
    const dao_json_st *pstHits = dao_json_obj_get(pstJ, "hits");
    CHECK((0 == strcmp(dao__jstr(pstJ, "scope"), "task_layer")) &&
              (0 == strcmp(dao__jstr(pstJ, "current_layer"), "\xe9\x81\x93")) &&
              (2 == dao__jint(pstJ, "pool_size")) && (2 == dao__jint(pstJ, "count")) &&
              (NULL != dao__arr_find_id(pstHits, "dao-core")) &&
              (NULL != dao__arr_find_id(pstHits, "dao-visual")) &&
              (0.0 == dao__jnum(pstHits->u.stArr.ppstItems[0], "matching")) &&
              (0.0 == dao__jnum(pstHits->u.stArr.ppstItems[1], "matching")),
          "M2 <=10 pool lists all zero-matching dao cards and never returns empty");
    dao_json_free(pstJ);
  }

  /* 2) 选 dao-core -> 法层搜索：仅含挂在 dao-core 下的合法未停工法卡，命中排前，0 匹配排后 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-core\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"架构契约\"}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &pstJ);
  if (NULL != pstJ)
  {
    const dao_json_st *pstHits = dao_json_obj_get(pstJ, "hits");
    const dao_json_st *pstFirst =
        ((NULL != pstHits) && (pstHits->u.stArr.uLen > 0u)) ? pstHits->u.stArr.ppstItems[0] : NULL;
    const dao_json_st *pstSecond =
        ((NULL != pstHits) && (pstHits->u.stArr.uLen > 1u)) ? pstHits->u.stArr.ppstItems[1] : NULL;
    const dao_json_st *pstPar = (NULL != pstFirst) ? dao_json_obj_get(pstFirst, "parent") : NULL;

    CHECK((0 == strcmp(dao__jstr(pstJ, "scope"), "task_layer")) &&
              (0 == strcmp(dao__jstr(pstJ, "current_layer"), "\xe6\xb3\x95")) &&
              (2 == dao__jint(pstJ, "pool_size")) && (2 == dao__jint(pstJ, "count")) &&
              (NULL == dao__arr_find_id(pstHits, "fa-stopped")) &&
              (NULL == dao__arr_find_id(pstHits, "fa-style")),
          "M2 fa pool narrows to dao-core children and excludes stopped fa-stopped");
    CHECK((NULL != pstFirst) && (0 == strcmp(dao__jstr(pstFirst, "id"), "fa-arch")) &&
              (dao__jnum(pstFirst, "matching") > 0.0) && (NULL != pstPar) &&
              (DAO_JSON_ARR == pstPar->eType) && (1u == pstPar->u.stArr.uLen) &&
              (0 == strcmp(pstPar->u.stArr.ppstItems[0]->u.pcStr, "dao-core")) &&
              (NULL != pstSecond) && (0 == strcmp(dao__jstr(pstSecond, "id"), "fa-perf")) &&
              (0.0 == dao__jnum(pstSecond, "matching")),
          "M2 ranks matched fa-arch first with parent field and keeps 0-match fa-perf behind");
    dao_json_free(pstJ);
  }

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理搜索测试1\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);

  dao_sb_free(&stArgs);
  dao_actor_free(&stPost);
  dao_actor_free(&stDir);
  return;
}

static void dao__test_search_large_and_skip(dm_io dao_ctx_st *pstCtx)
{
  dao_actor_st stPost;
  dao_json_st *pstJ = NULL;
  dao_sb_st stArgs;
  char acTask[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__make_actor(&stPost, DAO_ROLE_POST, "核心·srch2");
  dao_sb_init(&stArgs);

  /* 3) dao-visual -> fa-style（12 张术卡 > 10）：验证 pool_size=12 与 limit 截断 */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-03\",\"subtask\":\"大池测试\","
                  "\"goal\":\"无关目标避免跳层挂起\",\"kind\":\"固定\"}",
                  &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "start task for >10 pool & skip-layer test");
  (void)snprintf(acTask, sizeof(acTask), "%s", dao__jstr(pstJ, "task"));
  dao_json_free(pstJ);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-visual\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-style\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"色彩规范\"}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &pstJ);
  if (NULL != pstJ)
  {
    const dao_json_st *pstHits = dao_json_obj_get(pstJ, "hits");
    CHECK((12 == dao__jint(pstJ, "pool_size")) && (10 == dao__jint(pstJ, "count")) &&
              (0 == strcmp(dao__jstr(pstJ, "current_layer"), "\xe6\x9c\xaf")) &&
              (0 == strcmp(dao__jstr(pstHits->u.stArr.ppstItems[0], "id"), "shu-s07")) &&
              (dao__jnum(pstHits->u.stArr.ppstItems[0], "matching") > 0.0),
          "M2 >10 pool reports pool_size=12, truncates to default limit=10, ranks shu-s07 #1");
    dao_json_free(pstJ);
  }
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"色彩规范\",\"limit\":5}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &pstJ);
  if (NULL != pstJ)
  {
    CHECK((12 == dao__jint(pstJ, "pool_size")) && (5 == dao__jint(pstJ, "count")),
          "M2 >10 pool respects explicit limit=5 while keeping pool_size=12");
    dao_json_free(pstJ);
  }

  /* 4) 跳过法层直连验证：回退道层选 dao-core -> dao_skip 法层 -> 术层搜索直连 dao-core 后代 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"道\",\"reason\":\"切回核心测跳层\"}",
                       acTask);
  (void)dao__call(pstCtx, &stPost, "dao_back", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-core\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"验证跳过法层直连后代术卡\"}",
                       acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_skip", stArgs.pcData, &pstJ);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstJ), "skip fa layer succeeds for skip-link search test");
  dao_json_free(pstJ);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"内存\"}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &pstJ);
  if (NULL != pstJ)
  {
    const dao_json_st *pstHits = dao_json_obj_get(pstJ, "hits");
    CHECK((0 == strcmp(dao__jstr(pstJ, "current_layer"), "\xe6\x9c\xaf")) &&
              (3 == dao__jint(pstJ, "pool_size")) &&
              (NULL != dao__arr_find_id(pstHits, "shu-mem")) &&
              (NULL != dao__arr_find_id(pstHits, "shu-proto")) &&
              (NULL != dao__arr_find_id(pstHits, "shu-cross-ref")) &&
              (NULL == dao__arr_find_id(pstHits, "shu-s07")),
          "M2 across skipped fa layer narrows shu pool to dao-core descendants only");
    dao_json_free(pstJ);
  }

  /* 5) 不带 task 保持原全局搜索行为 */
  eRc = dao__call(pstCtx, &stPost, "dao_search", "{\"query\":\"xyz完全不可能命中的词999\"}", &pstJ);
  if (NULL != pstJ)
  {
    CHECK((NULL == dao_json_obj_get(pstJ, "scope")) && (0 == dao__jint(pstJ, "count")),
          "global dao_search without task keeps original behavior");
    dao_json_free(pstJ);
  }

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理搜索测试2\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &pstJ);
  dao_json_free(pstJ);

  dao_sb_free(&stArgs);
  dao_actor_free(&stPost);
  return;
}

static void dao__check_slub_zero_leak(void)
{
  int iCount = dm_mem_tag_count();
  int iMax = (iCount > DM_MEM_TAG_COUNT) ? iCount : DM_MEM_TAG_COUNT;
  int iIdx = 0;
  uint64 u64LiveBlocks = 0u;
  uint64 u64LiveBytes = 0u;
  uint64 u64BadFree = dm_mem_bad_free_count();

  for (iIdx = 0; iIdx < iMax; iIdx++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat(iIdx, &stStat);
    u64LiveBlocks += stStat.u64LiveBlocks;
    u64LiveBytes += stStat.u64LiveBytes;
  }
  CHECK(0u == u64BadFree, "DM SLUB bad_free_count == 0");
  CHECK((0u == u64LiveBlocks) && (0u == u64LiveBytes), "DM SLUB 0..DM_MEM_TAG_COUNT-1 zero leak");
  return;
}

int main(void)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_mem_init();
  dao__make_tmp_path("dao_rec_test", &stRoot);
  dao__setup_ti_and_daos(stRoot.pcData);
  dao__setup_work_cards(stRoot.pcData);

  eRc = dao_ctx_open(stRoot.pcData, "rec-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "dao_ctx_open recommend fixture succeeds");
  if (NULL != pstCtx)
  {
    dao__test_start_task_hints(pstCtx, stRoot.pcData);
    dao__test_start_stage_and_ti(pstCtx);
    dao__test_select_below_and_related(pstCtx);
    dao__test_search_task_m2(pstCtx);
    dao__test_search_large_and_skip(pstCtx);
    dao_ctx_free(pstCtx);
  }
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  dao__check_slub_zero_leak();
  (void)printf("test_dao_recommend: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
