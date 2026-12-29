/**
 ******************************************************************************
 * @file    test_dao_attr_gates.c
 * @author  dao
 * @version 0.2.0
 * @brief   Batch 1A 专项回归套件：跨层逐句自动归因（含真卡库）、认同问题灰区、
 *          dao_nocard 完整四关、dao_skip 历史用卡、stop_work 停工拦截、
 *          dao_backfill 完整校验、dao_judge 质检越权、dao_usage 归属隔离、
 *          dao_view sections/other_sections 与 P2 清理 + 全 500 槽 SLUB 0 泄漏。
 ******************************************************************************
 */

#include "dao_internal.h"
#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/adapter.h>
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

static void dao__tmp_dir(dm_in const char *pcPrefix, dm_out dao_sb_st *pstOut)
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

static void dao__write_file(dm_in const char *pcPath, dm_in const char *pcText)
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

static void dao__actor(dm_out dao_actor_st *pstAct, dm_in dao_role_et eRole, dm_in const char *pcN,
                       dm_in bool_t bVer)
{
  memset(pstAct, 0, sizeof(*pstAct));
  pstAct->eRole = eRole;
  pstAct->pcName = dao_strdup_tag(pcN, DAO_MEM_TAG_SERVICE);
  pstAct->pcPlatform = dao_strdup_tag("test", DAO_MEM_TAG_SERVICE);
  pstAct->bVerified = bVer;
  return;
}

static dao_err_code_et dao__call(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstAct,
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

static void dao__get_str(dm_in const char *pcJson, dm_in const char *pcKey, dm_out char *pcBuf,
                         dm_in size_t uSz)
{
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;

  pcBuf[0] = '\0';
  if (DAO_ERR_OK == dao_json_parse(pcJson, &pstJ, &stErr))
  {
    const dao_json_st *pstV = dao_json_obj_get(pstJ, pcKey);
    if ((NULL != pstV) && (DAO_JSON_STR == pstV->eType))
    {
      (void)snprintf(pcBuf, uSz, "%s", pstV->u.pcStr);
    }
    dao_json_free(pstJ);
  }
  return;
}

static void dao__get_fup_field(dm_in const char *pcJson, dm_in const char *pcKind,
                               dm_in const char *pcField, dm_out char *pcBuf, dm_in size_t uSz)
{
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;
  size_t uIdx = 0u;

  pcBuf[0] = '\0';
  if (DAO_ERR_OK != dao_json_parse(pcJson, &pstJ, &stErr))
  {
    return;
  }
  {
    const dao_json_st *pstArr = dao_json_obj_get(pstJ, "follow_ups");
    if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType))
    {
      for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
      {
        const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
        const char *pcK = dao_st_jstr(pstIt, "kind");
        const char *pcVal = dao_st_jstr(pstIt, pcField);
        if ((NULL != pcK) && (0 == strcmp(pcK, pcKind)) && (NULL != pcVal))
        {
          (void)snprintf(pcBuf, uSz, "%s", pcVal);
          break;
        }
      }
    }
  }
  dao_json_free(pstJ);
  return;
}

/* ==========================================================================
 * 夹具仓库搭建
 * ========================================================================== */

static void dao__setup_repo(dm_in const char *pcRoot)
{
  dao_sb_st stP;
  const char *pcCfg =
      "[storage]\ngit_commit = false\n\n"
      "[search]\nsynonyms = [[\"花屏\", \"黑屏\"], [\"错字\", \"漏字\"]]\n\n"
      "[nocard]\ntop_n = 3\nmethod_min_chars = 10\napprove_matching = 0.6\n"
      "revoke_after = 2\nwindow_days = 30\nafter_check = 0.45\nafter_sure = 0.75\n\n"
      "[problems]\nbottom_line = [\"事实错误\", \"安全泄漏\"]\n"
      "visible = [\"隐蔽\", \"可复现\", \"阻断\"]\n"
      "scope = [\"局部\", \"模块\", \"全局\"]\n"
      "confidence = 0.7\nsame_low = 0.35\nsame_high = 0.65\n"
      "attr_match = 0.35\nattr_list_min = 0.15\nattr_margin = 0.10\n";

  const char *pcDao =
      "---\nid: dao-quality\nlayer: 道\ntitle: 视听质量总原则\nparent: []\nuses: []\n"
      "use_when: 通用制作质量把关\nnot_when: 无\nproblem_types: [质量, 规范]\n"
      "preconditions:\n  - 明确目标\n  - 明确标准\nlifecycle: 在用\nversion: 1\n---\n"
      "# 视听质量总原则\n\n## 原则\n\n观众体验第一，绝不敷衍交付。\n\n"
      "## 执行清单\n\n1. 核对叙事逻辑连贯性\n2. 核对画面边界与构图安全\n3. 核对交付归档完整\n\n"
      "## AI 做不到的\n\n- 主观情绪共鸣与真人配音细腻情感拿捏\n\n"
      "## 做法\n\n从观众视角审视成片整体叙事节奏与视听一致性。\n\n"
      "## 做到什么算好\n\n成片叙事节奏流畅自然且全片风格统一。\n\n"
      "## 为什么成立\n\n观众第一时间感受整体观感。\n\n"
      "## 什么现象说明它可能错了\n\n全片叙事逻辑断裂或者前后观点自相矛盾。\n\n"
      "## 来源与继承\n\n自研实践。\n";

  const char *pcFa =
      "---\nid: fa-subtitle\nlayer: 法\ntitle: 字幕排版与校对法\nparent: [dao-quality]\nuses: []\n"
      "use_when: 字幕制作与时间轴校对\nnot_when: 纯音频无字幕\nproblem_types: [字幕, 错字, 遮挡]\n"
      "preconditions:\n  - 已有定稿台词\n  - 已有配音时间轴\nlifecycle: 在用\nversion: 1\n---\n"
      "# 字幕排版与校对法\n\n## 原则\n\n字幕清晰不遮挡关键画面。\n\n"
      "## 执行清单\n\n1. 检查底部字幕是否遮挡主体人脸\n2. 逐句核对字幕错字与标点规范\n"
      "3. 核对字幕出现时机与语音口型同步\n\n"
      "## AI 做不到的\n\n- 识别方言谐音梗与生僻人名正确写法\n\n"
      "## 做法\n\n先做字级校对，再统一设定底部安全区边距与双行换行规则。\n\n"
      "## 做到什么算好\n\n全片字幕零错字且不遮挡画面关键信息。\n\n"
      "## 为什么成立\n\n字幕是观众阅读主通道。\n\n"
      "## 什么现象说明它可能错了\n\n字幕频繁跨屏闪烁或字号忽大忽小。\n\n"
      "## 来源与继承\n\n实战沉淀。\n";

  const char *pcShu1 =
      "---\nid: shu-render\nlayer: 术\nmode: 固定\ntitle: 导出渲染参数调优术\n"
      "parent: [fa-subtitle]\nuses: []\n"
      "use_when: 视频成片导出渲染与码率检查\nnot_when: 纯文字稿件\n"
      "problem_types: [渲染, 黑屏, 码率]\n"
      "preconditions:\n  - 工程时间轴已定版\n  - 磁盘空间充足\nlifecycle: 在用\nversion: 1\n---\n"
      "# 导出渲染参数调优术\n\n## 原则\n\n渲染参数固定可复现。\n\n"
      "## 执行清单\n\n1. 设定恒定帧率与目标码率参数\n2. 导出后抽检首尾与转场帧画面\n"
      "3. 校验音画同步与导出文件完整\n\n"
      "## AI 做不到的\n\n- 现场肉眼监看色域偏色与硬件解码器兼容\n\n"
      "## 做法\n\n按固定帧率与目标码率导出成片，抽检首尾转场帧画面并校验音画同步。\n\n"
      "## 做到什么算好\n\n导出成片无黑屏无卡顿且码率达标。\n\n"
      "## 为什么成立\n\n参数漂移易引发编码损坏。\n\n"
      "## 什么现象说明它可能错了\n\n导出成片出现严重黑屏掉帧或码率暴跌。\n\n"
      "## 来源与继承\n\n渲染排障记录。\n";

  const char *pcShu2 =
      "---\nid: shu-audio\nlayer: 术\nmode: 固定\ntitle: 音频响度与底噪治理术\n"
      "parent: [fa-subtitle]\nuses: []\n"
      "use_when: 人声混音与背景音乐响度平衡\nnot_when: 无声画面\n"
      "problem_types: [响度, 底噪, 破音]\n"
      "preconditions:\n  - 已有干声轨\n  - 已有配乐轨\nlifecycle: 在用\nversion: 1\n---\n"
      "# 音频响度与底噪治理术\n\n## 原则\n\n人声清晰压过背景音乐。\n\n"
      "## 执行清单\n\n1. 测量人声响度达标\n2. 清除明显环境底噪\n3. 检查峰值避免破音\n\n"
      "## 做法\n\n降噪后压缩人声动态，统一主输出响度到目标值。\n\n"
      "## 做到什么算好\n\n人声通透无底噪且全程不破音。\n\n"
      "## 什么现象说明它可能错了\n\n人声忽大忽小或背景音乐盖过旁白。\n";

  const char *pcShuTieA =
      "---\nid: shu-tie-a\nlayer: 术\nmode: 固定\ntitle: 转场特效甲术\n"
      "parent: [fa-subtitle]\nuses: []\n"
      "use_when: 镜头转场衔接处理\nnot_when: 无\nproblem_types: [转场]\n"
      "preconditions:\n  - 有分镜\n  - 有素材\nlifecycle: 在用\nversion: 1\n---\n"
      "# 转场特效甲术\n\n## 原则\n\n顺滑。\n\n"
      "## 执行清单\n\n1. 检查镜头转场衔接节奏平滑过渡\n2. 核对转场时长统一\n3. 导片复核\n";

  const char *pcShuTieB =
      "---\nid: shu-tie-b\nlayer: 术\nmode: 固定\ntitle: 转场特效乙术\n"
      "parent: [fa-subtitle]\nuses: []\n"
      "use_when: 镜头转场衔接处理\nnot_when: 无\nproblem_types: [转场]\n"
      "preconditions:\n  - 有分镜\n  - 有素材\nlifecycle: 在用\nversion: 1\n---\n"
      "# 转场特效乙术\n\n## 原则\n\n顺滑。\n\n"
      "## 执行清单\n\n1. 检查镜头转场衔接节奏平滑过渡\n2. 核对转场曲线流畅\n3. 导片复核\n";

  const char *pcQi =
      "---\nid: qi-ffmpeg\nlayer: 器\nmode: 固定\ntitle: FFmpeg 封装校验器\n"
      "parent: [shu-render]\nuses: []\n"
      "use_when: 命令行封装与码率校验\nnot_when: 手动剪辑\nproblem_types: [封装, 码率]\n"
      "preconditions:\n  - 已安装工具\n  - 有源文件\nlifecycle: 在用\nversion: 1\n---\n"
      "# FFmpeg 封装校验器\n\n## 原则\n\n命令行自动化校验。\n\n"
      "## 执行清单\n\n1. 执行封装完整性校验\n2. 读取码率与帧率报告\n3. 留存校验日志\n\n"
      "## 做法\n\n使用命令行校验封装容器和码率。\n\n"
      "## 做到什么算好\n\n封装容器零报错且参数全通过。\n";

  const char *pcTiDao =
      "---\nid: dao-ti-maint\nlayer: 道\ntitle: 体层维护总原则\nparent: []\nuses: []\n"
      "use_when: 体层维护\nnot_when: 无\nproblem_types: [维护]\n"
      "preconditions:\n  - 有方案\n  - 有记录\nlifecycle: 在用\nversion: 1\n---\n"
      "# 体层维护总原则\n\n## 原则\n\n体用隔离。\n\n## 执行清单\n\n1. 核边界\n2. 留记录\n3. "
      "验单测\n";

  dao_sb_init(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", pcRoot);
  dao__write_file(stP.pcData, pcCfg);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/dao/public/dao-ti-maint.md", pcRoot);
  dao__write_file(stP.pcData, pcTiDao);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/dao/public/dao-quality.md", pcRoot);
  dao__write_file(stP.pcData, pcDao);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/fa/public/fa-subtitle.md", pcRoot);
  dao__write_file(stP.pcData, pcFa);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/shu/public/shu-render.md", pcRoot);
  dao__write_file(stP.pcData, pcShu1);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/shu/public/shu-audio.md", pcRoot);
  dao__write_file(stP.pcData, pcShu2);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/shu/public/shu-tie-a.md", pcRoot);
  dao__write_file(stP.pcData, pcShuTieA);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/shu/public/shu-tie-b.md", pcRoot);
  dao__write_file(stP.pcData, pcShuTieB);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/test-flow/qi/public/qi-ffmpeg.md", pcRoot);
  dao__write_file(stP.pcData, pcQi);
  dao_sb_free(&stP);
  return;
}

/* ==========================================================================
 * 1. P0-2 跨层逐句自动归因（含同义词、短词折半、4类句、近分、卡里没写、真卡库）
 * ========================================================================== */

static void dao__test_attribution_engine(dm_in const char *pcRoot)
{
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_error_st stErr;
  dao_task_st stTask;
  dao_step_st astSteps[4];
  dao_card_marks_st astChk[2];
  size_t auFaChk[2] = {2u, 3u};
  size_t auShuChk[3] = {1u, 2u, 3u};
  dao_problem_report_st stRep;
  dao_attr_eval_req_st stReq;
  dao_attr_eval_res_st stRes;
  double dShortRel = 0.0;
  double dSynRel = 0.0;

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_config_load(pcRoot, "test-flow", &stCfg, &stErr), "attr load cfg");
  CHECK(DAO_ERR_OK == dao_lib_load(pcRoot, "test-flow", &stLib, &stErr), "attr load lib");

  /* 短词单段打五折 vs 同义词扩展 */
  dShortRel =
      dao_attr_sentence_rel("导出文件格式错误导致严重崩溃", "检查音频格式设置是否正确", &stCfg);
  CHECK(dShortRel < 0.2, "P0-2 single 2-char coincidence halved below attr_match");

  dSynRel = dao_attr_sentence_rel("导出成片出现严重花屏掉帧", "导出成片出现严重黑屏掉帧或码率暴跌",
                                  &stCfg);
  CHECK(dSynRel >= 0.75, "P0-2 synonym expansion boosts 花屏->黑屏 relevance");

  /* 构造 4 层选定任务：fa-subtitle 仅勾 [2,3]（第 1 条遮挡人脸未勾），shu-render 全勾 */
  memset(&stTask, 0, sizeof(stTask));
  memset(astSteps, 0, sizeof(astSteps));
  stTask.pcId = "T-ATTR-1";
  stTask.pcGoal = "字幕渲染交付";
  stTask.pstSteps = astSteps;
  stTask.uStepsLen = 4u;
  astSteps[0].eLayer = DAO_LAYER_DAO;
  astSteps[0].eHow = DAO_STEP_SELECTED;
  astSteps[0].pcCard = "dao-quality";
  astSteps[0].pcAutoBy = "fa-subtitle"; /* 自动带出上级 */
  astSteps[1].eLayer = DAO_LAYER_FA;
  astSteps[1].eHow = DAO_STEP_SELECTED;
  astSteps[1].pcCard = "fa-subtitle";
  astSteps[2].eLayer = DAO_LAYER_SHU;
  astSteps[2].eHow = DAO_STEP_SELECTED;
  astSteps[2].pcCard = "shu-render";
  astSteps[3].eLayer = DAO_LAYER_QI;
  astSteps[3].eHow = DAO_STEP_SELECTED;
  astSteps[3].pcCard = "qi-ffmpeg";

  stTask.bHasBackfill = DM_TRUE;
  memset(astChk, 0, sizeof(astChk));
  astChk[0].pcCardId = "fa-subtitle";
  astChk[0].puItems = auFaChk;
  astChk[0].uLen = 2u;
  astChk[1].pcCardId = "shu-render";
  astChk[1].puItems = auShuChk;
  astChk[1].uLen = 3u;
  stTask.stBackfill.pstChecklist = astChk;
  stTask.stBackfill.uChecklistLen = 2u;

  /* Case A: 命中 fa-subtitle 未勾条目 #1 -> 跨层定位到法层且判「没照卡做」 */
  memset(&stRep, 0, sizeof(stRep));
  stRep.pcPhenomenon = "底部字幕遮挡主体人脸";
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstLib = &stLib;
  stReq.pstCfg = &stCfg;
  stReq.pstTask = &stTask;
  stReq.pstRep = &stRep;
  stReq.pcSrc = "qc";
  dao_attr_evaluate(&stReq, &stRes);
  CHECK((NULL != stRes.pcCard) && (0 == strcmp(stRes.pcCard, "fa-subtitle")) &&
            (DAO_REASON_OFF_SCRIPT == stRes.eReason),
        "P0-2 unticked fa checklist item attributes across layers to fa-subtitle as 没照卡做");
  dao_attr_eval_res_free(&stRes);

  /* Case B: 命中 shu-render 错症（含同义词 花屏->黑屏）-> 卡的问题 */
  memset(&stRep, 0, sizeof(stRep));
  stRep.pcPhenomenon = "导出成片出现严重花屏掉帧";
  stReq.pstRep = &stRep;
  dao_attr_evaluate(&stReq, &stRes);
  CHECK((NULL != stRes.pcCard) && (0 == strcmp(stRes.pcCard, "shu-render")) &&
            (DAO_REASON_CARD_WRONG == stRes.eReason),
        "P0-2 synonym + wrong-symptom attributes to shu-render as 卡的问题");
  dao_attr_eval_res_free(&stRes);

  /* Case C: 命中自动带出上级 dao-quality 未勾清单 -> 不判没照卡做，按 ×0.8 判卡的问题 */
  memset(&stRep, 0, sizeof(stRep));
  stRep.pcPhenomenon = "核对叙事逻辑连贯性出现明显缺失";
  stReq.pstRep = &stRep;
  dao_attr_evaluate(&stReq, &stRes);
  CHECK((NULL != stRes.pcCard) && (0 == strcmp(stRes.pcCard, "dao-quality")) &&
            (DAO_REASON_CARD_WRONG == stRes.eReason),
        "P0-2 auto-parent unticked checklist attributes as 卡的问题 (not 没照卡做)");
  dao_attr_eval_res_free(&stRes);

  /* Case D: 命中 AI 做不到的 -> AI 做不到并提取具体步骤 */
  memset(&stRep, 0, sizeof(stRep));
  stRep.pcPhenomenon = "方言谐音梗与生僻人名正确写法出错";
  stReq.pstRep = &stRep;
  dao_attr_evaluate(&stReq, &stRes);
  CHECK((NULL != stRes.pcCard) && (0 == strcmp(stRes.pcCard, "fa-subtitle")) &&
            (DAO_REASON_AI_CANNOT == stRes.eReason) && (NULL != stRes.pcStep) &&
            (NULL != strstr(stRes.pcStep, "方言谐音梗")),
        "P0-2 AI-cannot section attributes as AI 做不到 with extracted step");
  dao_attr_eval_res_free(&stRes);

  /* Case E: 都对不上 -> 不默认扣分（原因不明 + card=NULL + bNeedJudgment=true） */
  memset(&stRep, 0, sizeof(stRep));
  stRep.pcPhenomenon = "第三方云盘下载接口超时返回504";
  stReq.pstRep = &stRep;
  dao_attr_evaluate(&stReq, &stRes);
  CHECK((NULL == stRes.pcCard) && (DAO_REASON_UNKNOWN == stRes.eReason) &&
            (DM_TRUE == stRes.bNeedJudgment),
        "P0-2 unmatched phenomenon does not deduct (card=NULL, 原因不明, opens judgment)");
  dao_attr_eval_res_free(&stRes);

  /* Case F: 原因「卡里没写」无卡 -> 按非器卡范围找卡并排除器卡，自动标记缺口 */
  memset(&stRep, 0, sizeof(stRep));
  stRep.pcPhenomenon = "封装容器和码率校验未覆盖特殊格式";
  stRep.pcReason = "卡里没写";
  stReq.pstRep = &stRep;
  dao_attr_evaluate(&stReq, &stRes);
  CHECK((NULL == stRes.pcCard) || (0 != strcmp(stRes.pcCard, "qi-ffmpeg")),
        "P0-2 卡里没写 excludes qi-layer cards");
  dao_attr_eval_res_free(&stRes);

  memset(&stRep, 0, sizeof(stRep));
  stRep.pcPhenomenon = "字幕制作与时间轴校对缺少双语换行规则";
  stRep.pcReason = "卡里没写";
  stReq.pstRep = &stRep;
  dao_attr_evaluate(&stReq, &stRes);
  CHECK((NULL != stRes.pcCard) && (0 == strcmp(stRes.pcCard, "fa-subtitle")) &&
            (DM_TRUE == stRes.bAutoNotWrittenGap),
        "P0-2 卡里没写 finds non-qi card by title/use_when/做法 and marks auto gap");
  dao_attr_eval_res_free(&stRes);

  /* Case G: 双卡近分 (< attr_margin) -> 把握压低到 < 0.6 并开待判断 */
  astSteps[2].pcCard = "shu-tie-a";
  astSteps[3].eLayer = DAO_LAYER_SHU;
  astSteps[3].pcCard = "shu-tie-b";
  memset(&stRep, 0, sizeof(stRep));
  stRep.pcPhenomenon = "镜头转场衔接节奏平滑过渡异常";
  stReq.pstRep = &stRep;
  dao_attr_evaluate(&stReq, &stRes);
  CHECK((stRes.dConfidence < 0.6) && (DM_TRUE == stRes.bNeedJudgment) && (stRes.uCandLen >= 2u),
        "P0-2 close margin (< 0.1) lowers confidence < 0.6 and opens judgment with candidates");
  dao_attr_eval_res_free(&stRes);

  dao_lib_free(&stLib);
  dao_config_free(&stCfg);

  /* 真仓卡库跨层逐句归因冒烟 */
  {
    char acRepo[1024];
    if ((DM_OK == dao_plat_getenv("DAO_TEST_REPO_ROOT", acRepo, sizeof(acRepo))) &&
        ('\0' != acRepo[0]))
    {
      dao_config_st stRealCfg;
      dao_lib_st stRealLib;
      if ((DAO_ERR_OK == dao_config_load(acRepo, "code-flow", &stRealCfg, &stErr)) &&
          (DAO_ERR_OK == dao_lib_load(acRepo, "code-flow", &stRealLib, &stErr)))
      {
        const dao_card_st *pstC = NULL;
        size_t uI = 0u;
        for (uI = 0u; uI < stRealLib.uLen; uI++)
        {
          if ((stRealLib.pstCards[uI].stChecklist.uLen > 0u) &&
              (DM_FALSE == dao_card_is_placeholder(stRealLib.pstCards[uI].stChecklist.ppcItems[0])))
          {
            pstC = &stRealLib.pstCards[uI];
            break;
          }
        }
        if (NULL != pstC)
        {
          dao_task_st stRT;
          dao_step_st stRS;
          memset(&stRT, 0, sizeof(stRT));
          memset(&stRS, 0, sizeof(stRS));
          stRT.pcId = "T-REAL";
          stRS.eLayer = pstC->eLayer;
          stRS.eHow = DAO_STEP_SELECTED;
          stRS.pcCard = pstC->pcId;
          stRT.pstSteps = &stRS;
          stRT.uStepsLen = 1u;
          memset(&stRep, 0, sizeof(stRep));
          stRep.pcPhenomenon = pstC->stChecklist.ppcItems[0];
          stReq.pstLib = &stRealLib;
          stReq.pstCfg = &stRealCfg;
          stReq.pstTask = &stRT;
          stReq.pstRep = &stRep;
          stReq.pcSrc = "qc";
          dao_attr_evaluate(&stReq, &stRes);
          CHECK((NULL != stRes.pcCard) && (0 == strcmp(stRes.pcCard, pstC->pcId)),
                "P0-2 real repo card checklist sentence attributes back to exact card");
          dao_attr_eval_res_free(&stRes);
        }
        dao_lib_free(&stRealLib);
        dao_config_free(&stRealCfg);
      }
    }
  }
  return;
}

/* ==========================================================================
 * 2. P0-5 认同问题灰区 + P1-9 质检越权 + dao_review 校验 + P2 严重关单恢复
 * ========================================================================== */

static void dao__test_grey_zone_and_review_judge(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_actor_st stDir;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_error_st stErr;
  char acT1[64];
  char acT2[64];
  char acJudg[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__actor(&stPost, DAO_ROLE_POST, "剪辑·alpha", DM_FALSE);
  dao__actor(&stQc, DAO_ROLE_QC, "质检·beta", DM_FALSE);
  dao__actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/art_attr.txt", pcRoot);
  dao__write_file(stArt.pcData, "attr artifact v1");

  /* 开任务 T1 -> 选链 -> 回填 + 交回 */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-101\",\"subtask\":\"成片渲染\",\"goal\":\"导出渲染成片\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "start T1 for grey-zone/review test");
  dao__get_str(stOut.pcData, "task", acT1, sizeof(acT1));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-quality\"}", acT1);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-subtitle\"}", acT1);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"shu-render\"}", acT1);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"qi-ffmpeg\"}", acT1);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acT1,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "finish T1 succeeds");

  /* P1-9: dao_review 校验 problem.card 存在 & problem.answers 合法 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"退回\",\"problem\":{\"phenomenon\":\"坏了\","
                       "\"card\":\"non-existent-card\"}}",
                       acT1);
  CHECK(DAO_ERR_NOT_FOUND == dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
        "P1-9 dao_review rejects non-existent problem.card");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"退回\",\"problem\":{\"phenomenon\":\"坏了\","
      "\"answers\":{\"visible\":\"乱填\",\"scope\":\"局部\",\"bottom_line\":\"无\"}}}",
      acT1);
  CHECK(DAO_ERR_ARGS == dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
        "P1-9 dao_review validates problem.answers via dao_prob_check_answers");

  /* 评价 1: 无卡/对不上 -> 自动开「归因」待判断；质检试图裁决「归因」被拒 DAO_ERR_PERMISSION */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"退回\",\"problem\":{"
                       "\"phenomenon\":\"第三方云盘接口莫名超时断开连接\"}}",
                       acT1);
  eRc = dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "P0-2 review with unmatched phenomenon succeeds");
  dao__get_fup_field(stOut.pcData, "归因", "judgment", acJudg, sizeof(acJudg));
  CHECK('\0' != acJudg[0], "P0-2 dao_review opens 归因 judgment when phenomenon unmatched");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"judgment\":\"%s\",\"answer\":{\"reason\":\"卡的问题\",\"card\":\"shu-render\"},"
      "\"note\":\"质检越权尝试\"}",
      acJudg);
  CHECK(DAO_ERR_PERMISSION == dao__call(pstCtx, &stQc, "dao_judge", stArgs.pcData, &stOut, &stErr),
        "P1-9 QC forbidden from deciding 归因 judgment (DAO_ERR_PERMISSION)");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"judgment\":\"%s\",\"answer\":{\"reason\":\"卡的问题\",\"card\":\"shu-render\"},"
      "\"note\":\"总监裁决\"}",
      acJudg);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_judge", stArgs.pcData, &stOut, &stErr),
        "P1-9 director decides 归因 judgment cleanly");

  /* P0-5 认同问题灰区：给 shu-render 记第 1 个清晰问题，再给 shu-render 记灰区相似问题 (0.35..0.65)
   */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"退回\",\"time\":\"00:10\",\"severe\":true,"
      "\"problem\":{\"phenomenon\":\"导出成片出现严重黑屏掉帧现象\","
      "\"reason\":\"卡的问题\",\"card\":\"shu-render\","
      "\"answers\":{\"visible\":\"阻断\",\"scope\":\"全局\",\"bottom_line\":\"无\"}}}",
      acT1);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
        "record base severe problem on shu-render");

  /* 检查 shu-render 因严重问题进入存疑，随后总监关闭 trg:严重:shu-render 后恢复（P2） */
  eRc = dao__call(pstCtx, &stDir, "dao_cards", "{\"query\":\"shu-render\"}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"severe\":true")) &&
            (NULL != strstr(stOut.pcData, "\"state\":\"存疑\"")),
        "P2 severe problem forces shu-render into 存疑");

  eRc = dao__call(pstCtx, &stDir, "dao_judge",
                  "{\"judgment\":\"trg:严重:shu-render\",\"note\":\"已排查修复完成\"}", &stOut,
                  &stErr);
  CHECK(DAO_ERR_OK == eRc, "P2 director closes trg:严重:shu-render");

  eRc = dao__call(pstCtx, &stDir, "dao_cards", "{\"query\":\"shu-render\"}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"severe\":false")),
        "P2 closing trg:严重:<card> clears severe flag and restores card state");

  /* 开 T2 触发「认同问题」灰区：[0.35, 0.65) */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-102\",\"subtask\":\"成片渲染\",\"goal\":\"二次导出\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acT2, sizeof(acT2));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-quality\"}", acT2);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-subtitle\"}", acT2);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"shu-render\"}", acT2);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"qi-ffmpeg\"}", acT2);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acT2,
                       stArt.pcData);
  (void)dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"退回\",\"time\":\"00:20\","
      "\"problem\":{\"phenomenon\":\"导出成片出现严重音画偏移且字幕闪烁\","
      "\"reason\":\"卡的问题\",\"card\":\"shu-render\","
      "\"answers\":{\"visible\":\"可复现\",\"scope\":\"局部\",\"bottom_line\":\"无\"}}}",
      acT2);
  eRc = dao__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "P0-5 grey-zone review succeeds");
  dao__get_fup_field(stOut.pcData, "认同问题", "judgment", acJudg, sizeof(acJudg));
  CHECK('\0' != acJudg[0],
        "P0-5 grey-zone similarity [same_low, same_high) opens 认同问题 judgment");

  /* P1-9: 缺卡等级也不允许质检越权 */
  {
    char acGapTask[64];
    char acGapJudg[64];
    dao_json_st *pstJ = NULL;
    eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                    "{\"episode\":\"ep-103\",\"subtask\":\"缺卡测试\",\"goal\":\"测试缺卡等级\","
                    "\"kind\":\"固定\"}",
                    &stOut, &stErr);
    dao__get_str(stOut.pcData, "task", acGapTask, sizeof(acGapTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"道\",\"goal\":\"缺少新道卡\"}",
                         acGapTask);
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_report_gap", stArgs.pcData, &stOut, &stErr),
          "report missing dao card gap");
    eRc = dao__call(pstCtx, &stDir, "dao_judgments", "{\"kind\":\"缺卡等级\"}", &stOut, &stErr);
    acGapJudg[0] = '\0';
    if ((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr)))
    {
      const dao_json_st *pstArr = dao_json_obj_get(pstJ, "judgments");
      if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (pstArr->u.stArr.uLen > 0u))
      {
        const char *pcId = dao_st_jstr(pstArr->u.stArr.ppstItems[0], "id");
        if (NULL != pcId)
        {
          (void)snprintf(acGapJudg, sizeof(acGapJudg), "%s", pcId);
        }
      }
      dao_json_free(pstJ);
    }
    CHECK('\0' != acGapJudg[0], "missing dao card opens 缺卡等级 judgment");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs, "{\"judgment\":\"%s\",\"answer\":{\"level\":\"小\"},\"note\":\"质检越权\"}",
        acGapJudg);
    CHECK(DAO_ERR_PERMISSION ==
              dao__call(pstCtx, &stQc, "dao_judge", stArgs.pcData, &stOut, &stErr),
          "P1-9 QC forbidden from deciding 缺卡等级 judgment");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理缺卡测试\"}", acGapTask);
    (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &stOut, &stErr);
  }

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_actor_free(&stPost);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  return;
}

/* ==========================================================================
 * 3. P0-3 dao_nocard 完整四关 & dao_skip 历史用卡 & 术无卡自动跳空器
 * ========================================================================== */

static void dao__test_nocard_four_gates_and_skip_hist(dm_io dao_ctx_st *pstCtx,
                                                      dm_in const char *pcRoot)
{
  dao_actor_st stPost;
  dao_actor_st stOther;
  dao_actor_st stQc;
  dao_actor_st stDir;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_error_st stErr;
  char acTask[64];
  char acJudg[64];
  int iMis = 0;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__actor(&stPost, DAO_ROLE_POST, "画面·judy", DM_FALSE);
  dao__actor(&stOther, DAO_ROLE_POST, "声音·bob", DM_FALSE);
  dao__actor(&stQc, DAO_ROLE_QC, "质检·beta", DM_FALSE);
  dao__actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/art_nc.txt", pcRoot);
  dao__write_file(stArt.pcData, "nocard artifact v1");

  /* 历史任务：同一小任务「调色渲染」在术层用过 shu-audio，用于测 dao_skip 历史用卡 */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-200\",\"subtask\":\"调色渲染\",\"goal\":\"完全无关的实验\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-quality\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-subtitle\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"shu-audio\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"exit_code\":0}", acTask,
                       stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "finish history task using shu-audio");

  /* 新任务同一小任务「调色渲染」+ 极低匹配度目标 -> dao_skip 术层仍因历史用卡须审批 */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-201\",\"subtask\":\"调色渲染\",\"goal\":\"全新构思\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-quality\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-subtitle\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"尝试跳过曾用卡的术层\"}", acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_skip", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"need_approval\":true")) &&
            (NULL != strstr(stOut.pcData, "\"prev_used\":true")),
        "P0-3 dao_skip requires approval when previous same subtask used card at layer");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理历史跳过测试\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &stOut, &stErr);

  /* 第一关测试：逐关验收 + 总监看卡算数 + 质检/他人看卡不算数 */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-202\",\"subtask\":\"全新实验\",\"goal\":\"做粒子动画\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-quality\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"跳过法层测试第一关\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_skip", stArgs.pcData, &stOut, &stErr);
  /* 上一层（法层）是跳过而非选定 -> 术层 nocard 必须被第一关拦截 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"粒子\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"rejected\":{\"shu-audio\":\"不适用\"}}",
                       acTask);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stPost, "dao_nocard", stArgs.pcData, &stOut, &stErr),
        "P0-3 gate 1 rejects nocard when immediate upper layer was skipped");

  /* 回退到法层改选 fa-subtitle */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"法\",\"reason\":\"改选法卡\"}",
                       acTask);
  (void)dao__call(pstCtx, &stPost, "dao_back", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-subtitle\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"粒子\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &stOut, &stErr);

  /* 质检和其他岗位看前 3 张卡不算数 -> nocard 仍被拦 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-audio\"}", acTask);
  (void)dao__call(pstCtx, &stQc, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-render\"}", acTask);
  (void)dao__call(pstCtx, &stOther, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-tie-a\"}", acTask);
  (void)dao__call(pstCtx, &stQc, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"rejected\":{\"shu-audio\":\"无关\",\"shu-render\":\"无关\","
      "\"shu-tie-a\":\"无关\"}}",
      acTask);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stPost, "dao_nocard", stArgs.pcData, &stOut, &stErr),
        "P0-3 gate 1 ignores views by QC or other post");

  /* 本人看 2 张 + 总监看 1 张 -> 总监看卡算数，第一关通过！ */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-audio\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-render\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-tie-a\"}", acTask);
  (void)dao__call(pstCtx, &stDir, "dao_view", stArgs.pcData, &stOut, &stErr);

  /* 缺第 3 张 rejected -> 被拒 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"rejected\":{\"shu-audio\":\"无关\",\"shu-render\":\"无关\"}}",
      acTask);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stPost, "dao_nocard", stArgs.pcData, &stOut, &stErr),
        "P0-3 gate 1 requires rejected reason for all top-3 cards");

  /* 补齐第 3 张 rejected -> 成功通过第一关且免审批 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"rejected\":{\"shu-audio\":\"无关\",\"shu-render\":\"无关\","
      "\"shu-tie-a\":\"无关\"}}",
      acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_nocard", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"need_approval\":false")),
        "P0-3 gate 1 passes when post+director viewed top-3 and rejected all 3");

  /* 跳过器层，准备测试第三关与第四关（连续 2 次有卡不用 -> 第 3 次触发第四关） */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"粒子无需封装器\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_skip", stArgs.pcData, &stOut, &stErr);

  for (iMis = 0; iMis < 2; iMis++)
  {
    if (iMis > 0)
    {
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"episode\":\"ep-20%d\",\"subtask\":\"全新实验%d\",\"goal\":\"做粒子动画\","
          "\"kind\":\"固定\"}",
          iMis + 2, iMis);
      (void)dao__call(pstCtx, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
      dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-quality\"}", acTask);
      (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-subtitle\"}", acTask);
      (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"粒子\"}", acTask);
      (void)dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &stOut, &stErr);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-audio\"}", acTask);
      (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-render\"}", acTask);
      (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-tie-a\"}", acTask);
      (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"rejected\":{\"shu-audio\":\"无关\",\"shu-render\":\"无关\","
          "\"shu-tie-a\":\"无关\"}}",
          acTask);
      (void)dao__call(pstCtx, &stPost, "dao_nocard", stArgs.pcData, &stOut, &stErr);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"跳过器层\"}", acTask);
      (void)dao__call(pstCtx, &stPost, "dao_skip", stArgs.pcData, &stOut, &stErr);
    }
    /* 写和 shu-render 高度重合的做法 -> 第三关自动开「有卡不用」待判断 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"achieved\":\"达到\","
        "\"result\":\"导出渲染完成\",\"effect\":5,"
        "\"checklist\":{\"dao-quality\":[1,2,3],\"fa-subtitle\":[1,2,3]},"
        "\"methods\":{\"术\":\"按固定帧率与目标码率导出成片，抽检首尾转场帧画面并校验音画同步\"}}",
        acTask, stArt.pcData);
    eRc = dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "P0-3 gate 3 finish with similar nocard method succeeds");
    dao__get_fup_field(stOut.pcData, "有卡不用", "judgment", acJudg, sizeof(acJudg));
    CHECK('\0' != acJudg[0], "P0-3 gate 3 opens 有卡不用 judgment via dao_method_card_sim");

    /* 总监判定 misused=true -> 自动作废候选草稿 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"judgment\":\"%s\",\"answer\":{\"misused\":true,\"card\":\"shu-render\"},"
        "\"note\":\"实为有卡不用\"}",
        acJudg);
    eRc = dao__call(pstCtx, &stDir, "dao_judge", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"voided_draft\":\"D")),
          "P0-3 gate 3 misused=true auto-voids candidate draft");
  }

  /* 第四关：近 30 天已达 revoke_after=2 次有卡不用 -> 第 3 次低匹配无卡也强制审批 */
  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"ep-205\",\"subtask\":\"全新实验3\",\"goal\":\"做粒子动画\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-quality\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-subtitle\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"粒子\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_search", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-audio\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-render\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-tie-a\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"rejected\":{\"shu-audio\":\"无关\",\"shu-render\":\"无关\","
      "\"shu-tie-a\":\"无关\"}}",
      acTask);
  eRc = dao__call(pstCtx, &stPost, "dao_nocard", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"need_approval\":true")) &&
            (NULL != strstr(stOut.pcData, "\"misuse_limit\":true")),
        "P0-3 gate 4 forces approval once 30-day misuse count reaches revoke_after");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理第四关测试\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_abandon", stArgs.pcData, &stOut, &stErr);

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_actor_free(&stPost);
  dao_actor_free(&stOther);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  return;
}

/* ==========================================================================
 * 4. P1-7 stop_work / P1-8 backfill / P1-11 usage / P1-12 view / P2
 * ========================================================================== */

static void dao__test_p1_gates(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stA;
  dao_actor_st stB;
  dao_actor_st stDir;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_error_st stErr;
  char acTaskA[64];
  char acPrevFaTask[64];
  char acTaskB[64];
  char acDraft[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__actor(&stA, DAO_ROLE_POST, "开发·alice", DM_FALSE);
  dao__actor(&stB, DAO_ROLE_POST, "开发·bob", DM_FALSE);
  dao__actor(&stDir, DAO_ROLE_DIRECTOR, "总监·alpha", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  (void)dao_sb_appendf(&stArt, "%s/art_p1.txt", pcRoot);
  dao__write_file(stArt.pcData, "p1 artifact");

  /* P1-12: dao_view 默认 4 节 + other_sections + sections 点名 + compare/preview 记 viewed */
  eRc = dao__call(pstCtx, &stA, "dao_view", "{\"id\":\"dao-quality\"}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "原则")) &&
            (NULL != strstr(stOut.pcData, "执行清单")) && (NULL != strstr(stOut.pcData, "做法")) &&
            (NULL != strstr(stOut.pcData, "做到什么算好")) &&
            (NULL != strstr(stOut.pcData, "\"other_sections\"")) &&
            (NULL != strstr(stOut.pcData, "为什么成立")) &&
            (NULL != strstr(stOut.pcData, "什么现象说明它可能错了")),
        "P1-12 dao_view default returns 4 sections and lists remaining in other_sections");

  eRc = dao__call(pstCtx, &stA, "dao_view",
                  "{\"id\":\"dao-quality\",\"sections\":[\"什么现象说明它可能错了\"]}", &stOut,
                  &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "前后观点自相矛盾")) &&
            (NULL != strstr(stOut.pcData, "\"other_sections\"")),
        "P1-12 dao_view sections=[] fetches requested section on demand");

  /* P1-11: dao_usage 归属隔离 */
  eRc = dao__call(pstCtx, &stA, "dao_start_task",
                  "{\"episode\":\"ep-301\",\"subtask\":\"回填隔离\",\"goal\":\"验证回填与用量\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acTaskA, sizeof(acTaskA));

  /* Bob 没有未完成任务，传 Alice 的 task ID -> 不报错，返回 recorded:false */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"tokens\":5000}", acTaskA);
  eRc = dao__call(pstCtx, &stB, "dao_usage", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":false")),
        "P1-11 dao_usage ignores other actor's task and returns recorded=false when none open");

  /* 总监没有体任务 -> recorded:false；开体任务后正确记录 */
  eRc = dao__call(pstCtx, &stDir, "dao_usage", "{\"tokens\":1000}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":false")),
        "P1-11 director dao_usage returns recorded=false without open ti task");
  eRc = dao__call(pstCtx, &stDir, "dao_start_task",
                  "{\"episode\":\"ep-301\",\"subtask\":\"体维护\",\"goal\":\"维护体层规则\","
                  "\"kind\":\"固定\",\"domain\":\"体\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acTaskB, sizeof(acTaskB));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"tokens\":1000}", acTaskA);
  eRc = dao__call(pstCtx, &stDir, "dao_usage", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":false")) &&
            (NULL != strstr(stOut.pcData, "\"reason_code\":\"EXPLICIT_TASK_NOT_WRITABLE\"")),
        "P1-11/DAO-138 director passing explicit non-ti task refuses fallback (recorded=false)");
  eRc = dao__call(pstCtx, &stDir, "dao_usage", "{\"tokens\":1000}", &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"recorded\":true")) &&
            (NULL != strstr(stOut.pcData, acTaskB)),
        "P1-11/DAO-138 director omitting task auto-selects own open ti task");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理体维护任务\"}", acTaskB);
  (void)dao__call(pstCtx, &stDir, "dao_abandon", stArgs.pcData, &stOut, &stErr);

  /* P2: dao_compare / dao_preview 带 task 记 viewed */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"ids\":[\"dao-quality\",\"fa-subtitle\"]}",
                       acTaskA);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stA, "dao_compare", stArgs.pcData, &stOut, &stErr),
        "P2 dao_compare with task records viewed");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"shu-render\"}", acTaskA);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stA, "dao_preview", stArgs.pcData, &stOut, &stErr),
        "P2 dao_preview with task records viewed");

  /* P1-8: 全跳过禁止回填 */
  eRc = dao__call(pstCtx, &stB, "dao_start_task",
                  "{\"episode\":\"ep-301\",\"subtask\":\"全跳过测试\",\"goal\":\"做完全陌生实验\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acTaskB, sizeof(acTaskB));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"跳过道层测试全跳过\"}", acTaskB);
  (void)dao__call(pstCtx, &stB, "dao_skip", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"跳过法层测试全跳过\"}", acTaskB);
  (void)dao__call(pstCtx, &stB, "dao_skip", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"跳过术层测试全跳过\"}", acTaskB);
  (void)dao__call(pstCtx, &stB, "dao_skip", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"跳过器层测试全跳过\"}", acTaskB);
  (void)dao__call(pstCtx, &stB, "dao_skip", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"达到\",\"result\":\"试图全跳过回填\","
                       "\"evidence\":[\"%s\"],\"effect\":5}",
                       acTaskB, stArt.pcData);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stB, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P1-8 backfill rejects all-skipped chain (0 selected cards)");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理全跳过任务\"}", acTaskB);
  (void)dao__call(pstCtx, &stB, "dao_abandon", stArgs.pcData, &stOut, &stErr);

  /* P1-8: Alice 选链后验证清单未勾允许、重叠拒绝、effect<=3 四问+step、upper/items/usage */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-quality\"}", acTaskA);
  (void)dao__call(pstCtx, &stA, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-subtitle\"}", acTaskA);
  (void)dao__call(pstCtx, &stA, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"shu-audio\"}", acTaskA);
  (void)dao__call(pstCtx, &stA, "dao_select", stArgs.pcData, &stOut, &stErr);

  /* effect<=3 缺四问被拒 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"未勾清单测试\","
                       "\"evidence\":[\"%s\"],\"effect\":2,"
                       "\"checklist\":{\"dao-quality\":[],\"fa-subtitle\":[2],\"shu-audio\":[1,2]},"
                       "\"problem\":{\"phenomenon\":\"底噪略大\",\"reason\":\"AI 做不到\"}}",
                       acTaskA, stArt.pcData);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stA, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P1-8 backfill rejects AI 做不到 missing step and answers");

  /* 允许未勾（dao-quality=[], fa-subtitle=[2]）+ 合法四问 + step + upper + usage 累加 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"部分\",\"result\":\"未勾清单与附带用量测试\","
      "\"evidence\":[\"%s\"],\"effect\":2,"
      "\"checklist\":{\"dao-quality\":[],\"fa-subtitle\":[2],\"shu-audio\":[1,2]},"
      "\"not_applicable\":{\"fa-subtitle\":[3]},"
      "\"upper\":{\"dao-quality\":\"符合\"},"
      "\"usage\":{\"tokens\":3200,\"seconds\":45},"
      "\"problem\":{\"phenomenon\":\"方言谐音梗识别出错\",\"reason\":\"AI 做不到\","
      "\"step\":\"识别方言谐音梗\",\"answers\":{\"visible\":\"可复现\",\"scope\":\"局部\","
      "\"bottom_line\":\"无\",\"card_itself\":false}}}",
      acTaskA, stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stA, "dao_backfill", stArgs.pcData, &stOut, &stErr),
        "P1-8 backfill allows unticked items, checks answers+step, persists upper+usage");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"%s\"]}", acTaskA, stArt.pcData);
  eRc = dao__call(pstCtx, &stA, "dao_finish", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"kind\":\"归因\"")),
        "P0-2 self-selected non-deducting reason opens 归因 judgment on finish");
  (void)snprintf(acPrevFaTask, sizeof(acPrevFaTask), "%s", acTaskA);

  /* P1-7: stop_work 拦截——对 fa-subtitle 起草改卡并定等级「中」使其进入停工待用户批 */
  eRc = dao__call(
      pstCtx, &stDir, "dao_draft",
      "{\"kind\":\"改卡\",\"card\":\"fa-subtitle\",\"change\":\"实质\",\"what\":\"触发法卡停工\","
      "\"episode\":\"维护\",\"root_cause\":\"字幕规则冲突\",\"impact_pos\":\"消除遮挡\","
      "\"impact_neg\":\"需重校模板\",\"guard\":\"质检复核\",\"observe\":\"观察下期字幕\","
      "\"content\":\"---\\nid: fa-subtitle\\nlayer: 法\\ntitle: 字幕排版法v2\\n"
      "parent: [dao-quality]\\nuses: []\\nuse_when: 字幕制作\\nnot_when: 无\\n"
      "problem_types: [字幕]\\npreconditions:\\n  - 有台词\\n  - 有时间轴\\n"
      "lifecycle: 在用\\nversion: 1\\n---\\n# 字幕排版法\\n\"}",
      &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "P1-7 draft fa-subtitle for stop_work test");
  dao__get_str(stOut.pcData, "draft", acDraft, sizeof(acDraft));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\",\"decision\":\"定等级\",\"level\":\"中\"}",
                       acDraft);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_approve", stArgs.pcData, &stOut, &stErr),
        "P1-7 set level=中 puts fa-subtitle into stop_work await-user state");

  /* 新开任务试图选停工的 fa-subtitle -> 被拦截 */
  eRc = dao__call(pstCtx, &stA, "dao_start_task",
                  "{\"episode\":\"ep-302\",\"subtask\":\"停工拦截\",\"goal\":\"测停工卡与子卡\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acTaskA, sizeof(acTaskA));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-quality\"}", acTaskA);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stA, "dao_select", stArgs.pcData, &stOut, &stErr),
        "P1-7 unstopped dao-quality still selectable");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"fa-subtitle\"}", acTaskA);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stA, "dao_select", stArgs.pcData, &stOut, &stErr),
        "P1-7 stopped card fa-subtitle rejected on dao_select");

  /* 跳过法层后试图选其下挂子卡 shu-render（祖先 fa-subtitle 停工）-> 同样被拦截！ */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"跳过停工法层\"}", acTaskA);
  (void)dao__call(pstCtx, &stA, "dao_skip", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"shu-render\"}", acTaskA);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stA, "dao_select", stArgs.pcData, &stOut, &stErr),
        "P1-7 descendant shu-render of stopped ancestor fa-subtitle rejected on dao_select");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理停工测试\"}", acTaskA);
  (void)dao__call(pstCtx, &stA, "dao_abandon", stArgs.pcData, &stOut, &stErr);

  /* W55-03: dao_reuse 与 rework_of 均拦截停工卡 */
  eRc = dao__call(pstCtx, &stA, "dao_start_task",
                  "{\"episode\":\"ep-303\",\"subtask\":\"复用停工拦截\",\"goal\":\"测reuse停工\","
                  "\"kind\":\"固定\"}",
                  &stOut, &stErr);
  dao__get_str(stOut.pcData, "task", acTaskA, sizeof(acTaskA));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"from_task\":\"%s\",\"reason\":\"沿用旧链\"}",
                       acTaskA, acPrevFaTask);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stA, "dao_reuse", stArgs.pcData, &stOut, &stErr),
        "W55-03 dao_reuse rejects chain containing stopped card fa-subtitle");
  /* W55-09: dao_search limit=1e30 clamped safely with 0 UB */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"query\":\"画质\",\"limit\":1e30}", acTaskA);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stA, "dao_search", stArgs.pcData, &stOut, &stErr),
        "W55-09 dao_search handles limit=1e30 with 0 UB");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理reuse测试\"}", acTaskA);
  (void)dao__call(pstCtx, &stA, "dao_abandon", stArgs.pcData, &stOut, &stErr);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"ep-304\",\"subtask\":\"返工停工拦截\","
                       "\"goal\":\"测rework停工\",\"kind\":\"固定\",\"rework_of\":\"%s\"}",
                       acPrevFaTask);
  CHECK(DAO_ERR_GATE == dao__call(pstCtx, &stA, "dao_start_task", stArgs.pcData, &stOut, &stErr),
        "W55-03 start_task rework_of rejects chain containing stopped card fa-subtitle");

  /* W55-08: dao_prob_marks_stat honors historical items=5 even after card shrinks to 2 items */
  {
    dao_card_st stShrink;
    dao_backfill_st stBf;
    dao_card_marks_st stTick;
    size_t auItems[5] = {1u, 2u, 3u, 4u, 5u};
    dao_marks_stat_st stMs;

    memset(&stShrink, 0, sizeof(stShrink));
    memset(&stBf, 0, sizeof(stBf));
    memset(&stTick, 0, sizeof(stTick));
    stShrink.pcId = "shu-shrink-test";
    dao_sv_init(&stShrink.stChecklist);
    (void)dao_sv_push(&stShrink.stChecklist, "条目一");
    (void)dao_sv_push(&stShrink.stChecklist, "条目二");
    dao_kv_init(&stBf.stItemsCount);
    (void)dao_kv_set(&stBf.stItemsCount, "shu-shrink-test", "5");
    stTick.pcCardId = "shu-shrink-test";
    stTick.puItems = auItems;
    stTick.uLen = 5u;
    stBf.pstChecklist = &stTick;
    stBf.uChecklistLen = 1u;
    dao_prob_marks_stat(&stShrink, &stBf, &stMs);
    CHECK((5u == stMs.uReal) && (5u == stMs.uApplicable) && (5u == stMs.uTicked),
          "W55-08 dao_prob_marks_stat counts all 5 historical items after card shrinks to 2");
    dao_kv_free(&stBf.stItemsCount);
    dao_sv_free(&stShrink.stChecklist);
  }

  /* W55-11: verify auto-generated nocard candidate drafts have lowercase [a-z0-9-] card id */
  eRc = dao__call(pstCtx, &stDir, "dao_drafts", "{\"all\":true}", &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "W55-11 list all drafts succeeds");
  {
    dao_json_st *pstList = NULL;
    bool_t bSlugOk = DM_FALSE;
    if ((DAO_ERR_OK == eRc) && (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstList, &stErr)))
    {
      const dao_json_st *pstArr = dao_json_obj_get(pstList, "drafts");
      size_t uD = 0u;
      for (uD = 0u;
           (NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (uD < pstArr->u.stArr.uLen); uD++)
      {
        const dao_json_st *pstItem = pstArr->u.stArr.ppstItems[uD];
        const dao_json_st *pstK = dao_json_obj_get(pstItem, "kind");
        const dao_json_st *pstId = dao_json_obj_get(pstItem, "id");
        if ((NULL != pstK) && (DAO_JSON_STR == pstK->eType) &&
            (0 == strcmp(pstK->u.pcStr, "新卡")) && (NULL != pstId) &&
            (DAO_JSON_STR == pstId->eType))
        {
          dao_sb_st stDetOut;
          dao_sb_init(&stDetOut);
          dao_sb_clear(&stArgs);
          (void)dao_sb_appendf(&stArgs, "{\"draft\":\"%s\"}", pstId->u.pcStr);
          if (DAO_ERR_OK ==
              dao__call(pstCtx, &stDir, "dao_drafts", stArgs.pcData, &stDetOut, &stErr))
          {
            const char *pcCand = strstr(stDetOut.pcData, "shu-cand-");
            if (NULL != pcCand)
            {
              const char *pcP = pcCand;
              bSlugOk = DM_TRUE;
              while (('\0' != *pcP) && ('\\' != *pcP) && ('\n' != *pcP) && ('"' != *pcP))
              {
                unsigned char uCh = (unsigned char)*pcP;
                if (!(((uCh >= 'a') && (uCh <= 'z')) || ((uCh >= '0') && (uCh <= '9')) ||
                      ('-' == uCh)))
                {
                  bSlugOk = DM_FALSE;
                  break;
                }
                pcP++;
              }
            }
          }
          dao_sb_free(&stDetOut);
          if (DM_TRUE == bSlugOk)
          {
            break;
          }
        }
      }
      dao_json_free(pstList);
    }
    CHECK(DM_TRUE == bSlugOk, "W55-11 nocard candidate draft id is normalized lowercase [a-z0-9-]");
  }

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_actor_free(&stA);
  dao_actor_free(&stB);
  dao_actor_free(&stDir);
  return;
}

/* DAO-022: strict_no_waive 禁 POST 单方面跳过核心关口 + gate_evidence 防敷衍校验 */
static void dao__test_v021_strict_no_waive(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRoot)
{
  dao_actor_st stPost;
  dao_actor_st stDir;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  dao_sb_st stCardPath;
  dao_error_st stErr;
  char acTask[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao__actor(&stPost, DAO_ROLE_POST, "开发·strict", DM_FALSE);
  dao__actor(&stDir, DAO_ROLE_DIRECTOR, "总监·strict", DM_FALSE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  dao_sb_init(&stCardPath);
  (void)dao_sb_appendf(&stCardPath, "%s/yong/test-flow/config.toml", pcRoot);
  dao__write_file(stCardPath.pcData, "[gate]\nstrict_no_waive = [\"G-core-path\"]\n");
  dao_sb_clear(&stCardPath);
  (void)dao_sb_appendf(&stArt, "%s/strict_art.txt", pcRoot);
  dao__write_file(stArt.pcData, "strict gate artifact");
  (void)dao_sb_appendf(&stCardPath, "%s/yong/test-flow/dao/public/dao-strict.md", pcRoot);
  dao__write_file(stCardPath.pcData,
                  "---\nid: dao-strict\nlayer: 道\nmode: 固定\ntitle: 严格关口卡\nparent: []\n"
                  "gates: [G-core-path, G-demo-soft]\nuse_when: 严格测试\nnot_when: 无\n"
                  "problem_types: [测试]\npreconditions: [a, b]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 严格关口\n\n## 执行清单\n- [ ] 核对路径\n");

  eRc = dao__call(pstCtx, &stPost, "dao_start_task",
                  "{\"episode\":\"st-01\",\"subtask\":\"严格关口\","
                  "\"goal\":\"验证严格关口禁单方面跳过\",\"kind\":\"固定\"}",
                  &stOut, &stErr);
  CHECK(DAO_ERR_OK == eRc, "DAO-022 start strict gate task ok");
  dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-strict\",\"task\":\"%s\"}", acTask);
  (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-strict\"}", acTask);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
        "DAO-022 select dao-strict ok");

  /* 1. POST 试图单方面 waive 核心关口 G-core-path -> 必须硬拦截 STRICT_GATE_WAIVE_FORBIDDEN */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
      "\"waive\":{\"G-core-path\":\"今天不想测\",\"G-demo-soft\":\"纯文本改动\"}}",
      acTask, stArt.pcData);
  eRc = dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "STRICT_GATE_WAIVE_FORBIDDEN")),
        "DAO-022 POST cannot unilaterally waive strict gate G-core-path");

  /* 2. 敷衍 gate_evidence ("ok" / <6 chars) -> 必须拦截 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
      "\"gate_evidence\":{\"G-core-path\":\"ok\"},\"waive\":{\"G-demo-soft\":\"纯文本改动\"}}",
      acTask, stArt.pcData);
  eRc = dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
  CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "GATE_EVIDENCE_TOO_WEAK")),
        "DAO-022 perfunctory gate_evidence 'ok' rejected with GATE_EVIDENCE_TOO_WEAK");

  /* 3. 提供真实证据给 G-core-path + waive 非核心 G-demo-soft -> 放行 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
      "\"gate_evidence\":{\"G-core-path\":\"ctest 13/13 passed exit=0\"},"
      "\"waive\":{\"G-demo-soft\":\"纯文档场景不适用\"}}",
      acTask, stArt.pcData);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
        "DAO-022 genuine evidence for strict gate + waive for soft gate passes");

  dao_sb_free(&stCardPath);
  dao_sb_free(&stArt);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_actor_free(&stDir);
  dao_actor_free(&stPost);
  return;
}

/* DAO-036 #2: 体层剥离业务门禁，三流各自管 strict_no_waive 且互不串流 */
static void dao__test_v021_flow_strict_gate_isolation(void)
{
  char acRepo[1024];
  dao_config_st stCfg;
  dao_error_st stErr;
  dao_sb_st stTmp;
  dao_sb_st stP;
  dao_ctx_st *pstVidCtx = NULL;
  dao_actor_st stPost;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_sb_st stArt;
  char acTask[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  /* 1. 核验真实仓库 ti + code-flow / video-flow / novel-flow 各自 strict_no_waive 精确互不串流 */
  if ((DM_OK == dao_plat_getenv("DAO_TEST_REPO_ROOT", acRepo, sizeof(acRepo))) &&
      (DM_TRUE == dao_plat_path_is_dir(acRepo)))
  {
    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_config_load(acRepo, NULL, &stCfg, &stErr),
          "DAO-036 load ti-only config ok");
    CHECK(0u == stCfg.stGate.stStrictNoWaive.uLen,
          "DAO-036 ti/config.toml strict_no_waive is empty (industry-neutral)");
    dao_config_free(&stCfg);

    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_config_load(acRepo, "code-flow", &stCfg, &stErr),
          "DAO-036 load code-flow config ok");
    CHECK((5u == stCfg.stGate.stStrictNoWaive.uLen) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-no-stub")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-core-path")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-live-seam")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-idle-cpu-1pct")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-doubt-reconciled")) &&
              (DM_FALSE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-vid-no-watermark")) &&
              (DM_FALSE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-novel-timeline-lock")),
          "DAO-036 code-flow has exact 5 code strict gates and zero cross-flow leakage");
    dao_config_free(&stCfg);

    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_config_load(acRepo, "video-flow", &stCfg, &stErr),
          "DAO-036 load video-flow config ok");
    CHECK((7u == stCfg.stGate.stStrictNoWaive.uLen) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-vid-direction-pack")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-vid-no-watermark")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-vid-material-blacklist")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-vid-subtitle-diff")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-vid-loudness-lufs")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-vid-s4s8-gate")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-vid-blind-continuity")) &&
              (DM_FALSE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-no-stub")) &&
              (DM_FALSE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-novel-timeline-lock")),
          "DAO-036 video-flow has exact 7 video strict gates and zero cross-flow leakage");
    dao_config_free(&stCfg);

    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_config_load(acRepo, "novel-flow", &stCfg, &stErr),
          "DAO-036 load novel-flow config ok");
    CHECK((3u == stCfg.stGate.stStrictNoWaive.uLen) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-novel-timeline-lock")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-novel-no-overwrite-human")) &&
              (DM_TRUE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-novel-blind-qc-pass")) &&
              (DM_FALSE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-no-stub")) &&
              (DM_FALSE == dao_sv_contains(&stCfg.stGate.stStrictNoWaive, "G-vid-no-watermark")),
          "DAO-036 novel-flow has exact 3 novel strict gates and zero cross-flow leakage");
    dao_config_free(&stCfg);
  }

  /* 2. 运行时验真: video-demo 仅拦 G-vid-no-watermark，绝不把 code 的 G-core-path 误当本流严门禁 */
  dao_sb_init(&stTmp);
  dao_sb_init(&stP);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao_sb_init(&stArt);
  dao__tmp_dir("dao_flow_iso", &stTmp);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stTmp.pcData);
  dao__write_file(stP.pcData, "[storage]\ngit_commit = false\n[gate]\nstrict_no_waive = []\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/video-demo/config.toml", stTmp.pcData);
  dao__write_file(stP.pcData, "[gate]\nstrict_no_waive = [\"G-vid-no-watermark\"]\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/video-demo/dao/public/dao-vid-iso.md", stTmp.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-vid-iso\nlayer: 道\nmode: 固定\ntitle: 视频隔离开关\nparent: []\n"
                  "gates: [G-vid-no-watermark, G-core-path]\nuse_when: 测串流\nnot_when: 无\n"
                  "problem_types: [测试]\npreconditions: [a, b]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 视频隔离开关\n\n## 执行清单\n- [ ] 检查水印\n");
  (void)dao_sb_appendf(&stArt, "%s/vid_out.txt", stTmp.pcData);
  dao__write_file(stArt.pcData, "video output ok");

  dao__actor(&stPost, DAO_ROLE_POST, "画面·iso", DM_FALSE);
  dao_err_clear(&stErr);
  eRc = dao_ctx_open(stTmp.pcData, "video-demo", &pstVidCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstVidCtx), "DAO-036 open video-demo ctx ok");
  if (NULL != pstVidCtx)
  {
    eRc = dao__call(pstVidCtx, &stPost, "dao_start_task",
                    "{\"episode\":\"v-01\",\"subtask\":\"隔离开关\",\"goal\":\"验严门禁不串流\","
                    "\"kind\":\"固定\"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "DAO-036 start video-demo task ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-vid-iso\",\"task\":\"%s\"}", acTask);
    (void)dao__call(pstVidCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-vid-iso\"}", acTask);
    CHECK(DAO_ERR_OK == dao__call(pstVidCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
          "DAO-036 select dao-vid-iso ok");

    /* POST waive 本流严格门禁 G-vid-no-watermark -> 必须拦截 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
        "\"waive\":{\"G-vid-no-watermark\":\"偷懒跳过\"},\"gate_evidence\":{\"G-core-path\":\"non-video check\"}}",
        acTask, stArt.pcData);
    eRc = dao__call(pstVidCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "STRICT_GATE_WAIVE_FORBIDDEN")),
          "DAO-036 video-demo blocks POST waive of G-vid-no-watermark");

    /* POST 为 G-vid-no-watermark 给真实证据，waive 别流的 G-core-path -> 放行（不串流！） */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],"
        "\"gate_evidence\":{\"G-vid-no-watermark\":\"ffprobe+frame_scan 0 watermarks\"},"
        "\"waive\":{\"G-core-path\":\"视频流不适用研发门禁\"}}",
        acTask, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstVidCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-036 video-demo allows waive of non-video G-core-path when G-vid-no-watermark has evidence");
    dao_ctx_free(pstVidCtx);
  }
  (void)dm_fs_rm_rf(stTmp.pcData);
  dao_actor_free(&stPost);
  dao_sb_free(&stArt);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stP);
  dao_sb_free(&stTmp);
  return;
}

/* DAO-052 锁 3（TC-08 / TC-09 / R-2）：QC 禁自豁免 + 严苛证据 + 矛盾声明硬拦 + 审批人身份核验 + 零脏账 */
static void dao__test_dao052_lock3_hard_gates(void)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stArt;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_actor_st stDir;
  dao_error_st stErr;
  char acTask1[64];
  char acTask2[64];
  char acTask3[64];
  char acJId[64];
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stP);
  dao_sb_init(&stArt);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao__tmp_dir("dao052_l3", &stRoot);

  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData, "[storage]\ngit_commit = false\n[gate]\nstrict_no_waive = []\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/l3-flow/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData, "[gate]\nstrict_no_waive = [\"G-core-path\"]\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/l3-flow/dao/public/dao-l3.md", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-l3\nlayer: 道\nmode: 创新\ntitle: 锁3严门禁卡\nparent: []\n"
                  "gates: [G-core-path]\nuse_when: 严格验真\nnot_when: 无\n"
                  "problem_types: [验真]\npreconditions: [p1, p2]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 锁3严门禁卡\n\n## 执行清单\n- [ ] 跑通主路径\n- [ ] 核对产物\n");
  (void)dao_sb_appendf(&stArt, "%s/l3_out.txt", stRoot.pcData);
  dao__write_file(stArt.pcData, "l3 real output\n");

  dao__actor(&stPost, DAO_ROLE_POST, "实施·l3", DM_FALSE);
  dao__actor(&stQc, DAO_ROLE_QC, "质检·l3", DM_FALSE);
  dao__actor(&stDir, DAO_ROLE_DIRECTOR, "总监·l3", DM_FALSE);

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "l3-flow", &pstCtx, &stErr),
        "DAO-052 L3 open ctx ok");
  if (NULL != pstCtx)
  {
    /* 任务 1（QC 角色）：测试 QC 禁自豁免、弱证据 123456、未看卡、矛盾 exit_code、清单冲突 */
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_start_task",
                                  "{\"episode\":\"e52\",\"subtask\":\"l3qc\",\"goal\":\"锁3测试\","
                                  "\"kind\":\"创新\"}",
                                  &stOut, &stErr),
          "TC-08 start QC task ok");
    dao__get_str(stOut.pcData, "task", acTask1, sizeof(acTask1));

    /* 先不调 dao_view 直接 select */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-l3\",\"preconditions\":[1,2],"
                         "\"reason\":\"test strict\",\"expected\":\"pass\"}",
                         acTask1);
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_select", stArgs.pcData, &stOut, &stErr),
          "TC-08 select dao-l3 without view ok");

    /* TC-08 ①: QC 无审批单方面 waive G-core-path -> STRICT_GATE_WAIVE_FORBIDDEN */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"qc waive\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"waive\":{\"G-core-path\":\"质检略过\"}}",
        acTask1, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstCtx, &stQc, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "STRICT_GATE_WAIVE_FORBIDDEN")),
          "TC-08 #1 QC cannot unilaterally waive strict gate G-core-path");

    /* TC-08 ③: 敷衍纯数字证据 "123456" -> GATE_EVIDENCE_TOO_WEAK */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"weak ev\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"gate_evidence\":{\"G-core-path\":\"123456\"}}",
        acTask1, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstCtx, &stQc, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "GATE_EVIDENCE_TOO_WEAK")),
          "TC-08 #3 strict gate rejects perfunctory numeric evidence '123456'");

    /* TC-08 ②: achieved=达到 & effect=5 & exit_code=1 -> FINISH_CONTRADICTORY_EXIT */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"exit_code\":1,"
        "\"result\":\"contradictory\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"gate_evidence\":{\"G-core-path\":\"ctest 14/14; exit=0\"}}",
        acTask1, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstCtx, &stQc, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "FINISH_CONTRADICTORY_EXIT")),
          "TC-08 #2 achieved=达到 + effect=5 + exit_code=1 blocked with FINISH_CONTRADICTORY_EXIT");

    /* TC-08 ⑥: 未 dao_view 严门禁卡 -> FINISH_STRICT_UNVIEWED_CARD */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"unviewed\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"gate_evidence\":{\"G-core-path\":\"ctest 14/14; exit=0\"}}",
        acTask1, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstCtx, &stQc, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "FINISH_STRICT_UNVIEWED_CARD")),
          "TC-08 #6 unviewed strict-gate card blocked with FINISH_STRICT_UNVIEWED_CARD");

    /* 核验上述全部硬拦前均未污染账本（任务仍 open，无 finished/backfilled） */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask1);
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_status", stArgs.pcData, &stOut, &stErr),
          "TC-08 status query after rejections ok");
    CHECK((NULL == stOut.pcData) || (NULL == strstr(stOut.pcData, "\"已完成\"")),
          "TC-08 rejected finish attempts left zero finished event in ledger");

    /* TC-09 Path 1: 补 dao_view + 真实证据 -> 成功闭环 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-l3\",\"task\":\"%s\"}", acTask1);
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_view", stArgs.pcData, &stOut, &stErr),
          "TC-09 view dao-l3 ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"real pass\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-l3\":[1,2]},"
        "\"gate_evidence\":{\"G-core-path\":\"ctest 14/14; exit=0\"}}",
        acTask1, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stQc, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-09 real evidence + viewed card finishes cleanly");

    /* 任务 2（总监角色）：测试 TC-08 ④ checklist 100% + strict gate waived -> FINISH_STRICT_CHECKLIST_CONFLICT */
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_start_task",
                                  "{\"episode\":\"e52\",\"subtask\":\"l3dir\",\"goal\":\"清单冲突\","
                                  "\"kind\":\"创新\"}",
                                  &stOut, &stErr),
          "TC-08 #4 start dir task ok");
    dao__get_str(stOut.pcData, "task", acTask2, sizeof(acTask2));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-l3\",\"task\":\"%s\"}", acTask2);
    (void)dao__call(pstCtx, &stDir, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-l3\",\"preconditions\":[1,2],"
                         "\"reason\":\"dir test\",\"expected\":\"pass\"}",
                         acTask2);
    (void)dao__call(pstCtx, &stDir, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"conflict\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-l3\":[1,2]},"
        "\"waive\":{\"G-core-path\":\"总监豁免但清单全勾\"}}",
        acTask2, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstCtx, &stDir, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "FINISH_STRICT_CHECKLIST_CONFLICT")),
          "TC-08 #4 checklist 100% + waived strict gate blocked with FINISH_STRICT_CHECKLIST_CONFLICT");

    /* 任务 3（POST 角色）：测试 TC-08 ⑤ 伪造/未裁决 judgment 绕过失败 + TC-09 总监签批放行 */
    {
      /* 向账本追加两条待判断：
       *  - J-L3-01：default=true 但 uResLen=0（验证 R-2 堵死默认值绕过），随后总监正式裁决通过
       *  - J-L3-02：由 POST 角色伪造一条 judged 裁决记录（验证 R-2 校验末条裁决者角色）
       */
      dao_sb_st stRecFile;
      dao_sb_st stLine;
      dao_sb_init(&stRecFile);
      dao_sb_init(&stLine);
      (void)snprintf(acJId, sizeof(acJId), "J-L3-01");
      (void)dao_sb_appendf(
          &stLine,
          "{\"id\":\"E-L3-01\",\"ts\":1700000000000,\"device\":\"TESTL3\","
          "\"kind\":\"judgment_opened\",\"actor\":{\"role\":\"岗位\","
          "\"name\":\"实施·l3\",\"platform\":\"test\"},\"data\":{\"id\":\"%s\","
          "\"kind\":\"门禁豁免\",\"default\":true,\"note\":\"test default bypass\"}}\n"
          "{\"id\":\"E-L3-02\",\"ts\":1700000000001,\"device\":\"TESTL3\","
          "\"kind\":\"judgment_opened\",\"actor\":{\"role\":\"岗位\","
          "\"name\":\"实施·l3\",\"platform\":\"test\"},\"data\":{\"id\":\"J-L3-02\","
          "\"kind\":\"门禁豁免\",\"default\":false,\"note\":\"test forged post judge\"}}\n"
          "{\"id\":\"E-L3-03\",\"ts\":1700000000002,\"device\":\"TESTL3\","
          "\"kind\":\"judged\",\"actor\":{\"role\":\"岗位\","
          "\"name\":\"实施·l3\",\"platform\":\"test\"},\"data\":{\"judgment\":\"J-L3-02\","
          "\"answer\":{\"approved\":true},\"note\":\"forged self approval\"}}\n",
          acJId);
      (void)dao_sb_appendf(&stRecFile, "%s/yong/l3-flow/data/records/TESTL3.jsonl", stRoot.pcData);
      dao__write_file(stRecFile.pcData, stLine.pcData);
      dao_sb_free(&stLine);
      dao_sb_free(&stRecFile);
    }

    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_start_task",
                                  "{\"episode\":\"e52\",\"subtask\":\"l3post\",\"goal\":\"审批绕过\","
                                  "\"kind\":\"创新\"}",
                                  &stOut, &stErr),
          "TC-08 #5 start post task ok");
    dao__get_str(stOut.pcData, "task", acTask3, sizeof(acTask3));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-l3\",\"task\":\"%s\"}", acTask3);
    (void)dao__call(pstCtx, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-l3\",\"preconditions\":[1,2],"
                         "\"reason\":\"post test\",\"expected\":\"pass\"}",
                         acTask3);
    (void)dao__call(pstCtx, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);

    /* TC-08 ⑤a: uResLen == 0（仅 default=true 未裁决）必须拒签 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":4,\"result\":\"default bypass\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-l3\":[1]},"
        "\"waive\":{\"G-core-path\":\"试图用默认值绕过\"},"
        "\"waive_approval\":{\"G-core-path\":\"%s\"}}",
        acTask3, stArt.pcData, stArt.pcData, acJId);
    eRc = dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "STRICT_GATE_WAIVE_FORBIDDEN")),
          "TC-08 #5a unresolved judgment with default=true cannot approve strict gate waive");

    /* TC-08 ⑤b: POST 自建伪造审批（J-L3-02 末条裁决者为 POST）必须拒签 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":4,\"result\":\"forged approval\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-l3\":[1]},"
        "\"waive\":{\"G-core-path\":\"试图用POST自批绕过\"},"
        "\"waive_approval\":{\"G-core-path\":\"J-L3-02\"}}",
        acTask3, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "STRICT_GATE_WAIVE_FORBIDDEN")),
          "TC-08 #5b forged POST-resolved judgment cannot approve strict gate waive");

    /* TC-09 Path 2: 总监正式裁决同意后，POST 凭 waive_approval 放行（清单未全勾避免冲突） */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"judgment\":\"%s\",\"answer\":{\"approved\":true},\"note\":\"总监特批\"}",
                         acJId);
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_judge", stArgs.pcData, &stOut, &stErr),
          "TC-09 director approves waive judgment ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"部分\",\"effect\":4,\"result\":\"approved waive\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-l3\":[1]},"
        "\"waive\":{\"G-core-path\":\"总监已批豁免\"},"
        "\"waive_approval\":{\"G-core-path\":\"%s\"}}",
        acTask3, stArt.pcData, stArt.pcData, acJId);
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-09 director-approved waive_approval finishes cleanly");

    dao_ctx_free(pstCtx);
  }
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_actor_free(&stDir);
  dao_actor_free(&stQc);
  dao_actor_free(&stPost);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_sb_free(&stP);
  dao_sb_free(&stRoot);
  return;
}

/* DAO-054：coverage / tier / doubles 格式校验、三硬拦、R-1/R-2/R-3 与零误杀全覆盖 */
static void dao__test_dao054_finish_coverage_tier_loopback(void)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stArt;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_actor_st stPost;
  dao_actor_st stDir;
  dao_ctx_st *pstPlain = NULL;
  dao_ctx_st *pstStrict = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acTask[64];

  dao_sb_init(&stRoot);
  dao_sb_init(&stP);
  dao_sb_init(&stArt);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao__actor(&stPost, DAO_ROLE_POST, "实施·054", DM_FALSE);
  dao__actor(&stDir, DAO_ROLE_DIRECTOR, "总监·054", DM_FALSE);

  dao__tmp_dir("dao054_gates", &stRoot);

  /* 基础体配置 + 无 strict_no_waive 业务流（plain-flow） + 有 strict_no_waive 业务流（strict-flow） */
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData, "[storage]\ngit_commit = false\n[gate]\nstrict_no_waive = []\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/plain-flow/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "[session]\nmin_text_chars = 1\n"
                  "[gate]\nstrict_no_waive = []\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/plain-flow/dao/public/dao-plain.md", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-plain\nlayer: 道\nmode: 固定\ntitle: 通用道卡\nparent: []\n"
                  "use_when: 通用任务\nnot_when: 无\nproblem_types: [常规]\n"
                  "preconditions: [p1]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 通用道卡\n\n## 执行清单\n- [ ] 项一\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/strict-flow/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "[session]\nmin_text_chars = 1\n"
                  "[gate]\nstrict_no_waive = [\"G-core-path\"]\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/strict-flow/dao/public/dao-strict.md", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-strict\nlayer: 道\nmode: 创新\ntitle: 严门禁道卡\nparent: []\n"
                  "gates: [G-core-path]\nuse_when: 严格验真\nnot_when: 无\n"
                  "problem_types: [验真]\npreconditions: [p1]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 严门禁道卡\n\n## 执行清单\n- [ ] 实机验证\n");

  (void)dao_sb_appendf(&stArt, "%s/out054.txt", stRoot.pcData);
  dao__write_file(stArt.pcData, "artifact 054\n");

  /* ===== A. 非 strict 流：全流 coverage/tier/doubles 格式校验 + FINISH_COVERAGE_INCOMPLETE + R-3 trace_snapshot ===== */
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "plain-flow", &pstPlain, &stErr)) &&
            (NULL != pstPlain),
        "DAO-054 open plain-flow ctx ok");
  if (NULL != pstPlain)
  {
    /* 任务 P1（创新）：coverage/tier/doubles 非法格式 + 6/40 报达到被拦 + 账本 0 污染 + 报部分放行 */
    CHECK(DAO_ERR_OK == dao__call(pstPlain, &stPost, "dao_start_task",
                                  "{\"episode\":\"e54\",\"subtask\":\"cov1\",\"goal\":\"覆盖率门禁\","
                                  "\"kind\":\"创新\"}",
                                  &stOut, &stErr),
          "DAO-054 start plain task 1 ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-plain\",\"preconditions\":[1],"
                         "\"reason\":\"cov test\",\"expected\":\"pass\"}",
                         acTask);
    (void)dao__call(pstPlain, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);

    /* 非法 coverage="100" / "6/0" / "41/40" / "" / 整数 123 -> DAO_ERR_ARGS */
    {
      static const char *const s_apcBadCov[] = {
          "\"100\"", "\"6/0\"", "\"41/40\"", "\"\"", "123", "\"6/40a\""};
      size_t uI = 0u;
      for (uI = 0u; uI < (sizeof(s_apcBadCov) / sizeof(s_apcBadCov[0])); uI++)
      {
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(
            &stArgs,
            "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"bad cov\","
            "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"coverage\":%s}",
            acTask, stArt.pcData, stArt.pcData, s_apcBadCov[uI]);
        eRc = dao__call(pstPlain, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
        CHECK(DAO_ERR_ARGS == eRc, "DAO-054 invalid coverage returns DAO_ERR_ARGS");
      }
    }

    /* 非法 tier / doubles -> DAO_ERR_ARGS */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"bad tier\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"tier\":\"L4\"}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_ARGS == dao__call(pstPlain, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-054 invalid tier L4 returns DAO_ERR_ARGS");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"bad dbl\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"doubles\":\"fake\"}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_ARGS == dao__call(pstPlain, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-054 invalid doubles fake returns DAO_ERR_ARGS");

    /* coverage="6/40" + achieved="达到" -> FINISH_COVERAGE_INCOMPLETE */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":4,\"result\":\"partial claimed full\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"coverage\":\"6/40\"}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstPlain, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "FINISH_COVERAGE_INCOMPLETE")),
          "DAO-054 coverage=6/40 with achieved=达到 blocked with FINISH_COVERAGE_INCOMPLETE");

    /* coverage="6/40" + achieved="部分" + effect=5 -> FINISH_COVERAGE_INCOMPLETE */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"部分\",\"effect\":5,\"result\":\"eff5 partial\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"coverage\":\"6/40\"}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstPlain, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "FINISH_COVERAGE_INCOMPLETE")),
          "DAO-054 coverage=6/40 with effect=5 blocked with FINISH_COVERAGE_INCOMPLETE");

    /* 账本 0 污染验证：多次拦截后任务仍未完成 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask);
    CHECK(DAO_ERR_OK == dao__call(pstPlain, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr),
          "DAO-054 status after coverage blocks ok");
    CHECK((NULL == stOut.pcData) || (NULL == strstr(stOut.pcData, "\"已完成\"")),
          "DAO-054 rejected coverage attempts leave zero finished event in ledger");

    /* coverage="6/40" + achieved="部分" + effect=4 -> 合法放行并留痕 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"部分\",\"effect\":4,\"result\":\"remaining 34 items\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-plain\":[1]},"
        "\"coverage\":\"6/40\",\"tier\":\"l1\",\"doubles\":\"LOOPBACK\"}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstPlain, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-054 coverage=6/40 with achieved=部分 & effect=4 passes cleanly");
    CHECK((NULL != stOut.pcData) && (NULL != strstr(stOut.pcData, "\"coverage\":\"6/40\"")) &&
              (NULL != strstr(stOut.pcData, "\"tier\":\"L1\"")) &&
              (NULL != strstr(stOut.pcData, "\"doubles\":\"loopback\"")),
          "DAO-054 finish output records normalized coverage/tier/doubles");

    /* R-3 专项：dao_trace 返回的 trace_snapshot 显式含 coverage/tier/doubles */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask);
    CHECK(DAO_ERR_OK == dao__call(pstPlain, &stPost, "dao_trace", stArgs.pcData, &stOut, &stErr),
          "DAO-054 dao_trace after finish ok");
    {
      dao_json_st *pstTrDoc = NULL;
      const dao_json_st *pstSnap = NULL;
      const dao_json_st *pstTaskObj = NULL;
      CHECK(DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstTrDoc, &stErr),
            "DAO-054 parse dao_trace JSON ok");
      if (NULL != pstTrDoc)
      {
        const char *pcSnapCov = NULL;
        const char *pcSnapTier = NULL;
        const char *pcSnapDbl = NULL;
        const char *pcTaskCov = NULL;
        pstSnap = dao_json_obj_get(pstTrDoc, "trace_snapshot");
        pstTaskObj = dao_json_obj_get(pstTrDoc, "task");
        pcSnapCov = dao_st_jstr(pstSnap, "coverage");
        pcSnapTier = dao_st_jstr(pstSnap, "tier");
        pcSnapDbl = dao_st_jstr(pstSnap, "doubles");
        pcTaskCov = dao_st_jstr(pstTaskObj, "coverage");
        CHECK((NULL != pstSnap) && (NULL != pcSnapCov) && (0 == strcmp(pcSnapCov, "6/40")) &&
                  (NULL != pcSnapTier) && (0 == strcmp(pcSnapTier, "L1")) && (NULL != pcSnapDbl) &&
                  (0 == strcmp(pcSnapDbl, "loopback")),
              "DAO-054 R-3 dao_trace.trace_snapshot explicitly exposes coverage/tier/doubles");
        CHECK((NULL != pstTaskObj) && (NULL != pcTaskCov) && (0 == strcmp(pcTaskCov, "6/40")),
              "DAO-054 dao_trace.task exposes coverage");
        dao_json_free(pstTrDoc);
      }
    }

    /* 任务 P2（固定流 exit_code=0）：未传 achieved 但 exit_code=0 合成达到 -> coverage=6/40 仍被拦 */
    CHECK(DAO_ERR_OK == dao__call(pstPlain, &stPost, "dao_start_task",
                                  "{\"episode\":\"e54\",\"subtask\":\"covfix\",\"goal\":\"固定流覆盖率\","
                                  "\"kind\":\"固定\"}",
                                  &stOut, &stErr),
          "DAO-054 start fixed plain task ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-plain\",\"preconditions\":[1],"
                         "\"reason\":\"fixed cov\",\"expected\":\"pass\"}",
                         acTask);
    (void)dao__call(pstPlain, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"exit_code\":0,\"outputs\":[\"%s\"],\"coverage\":\"6/40\"}",
        acTask, stArt.pcData);
    eRc = dao__call(pstPlain, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "FINISH_COVERAGE_INCOMPLETE")),
          "DAO-054 fixed-flow exit_code=0 synthesizes full claim and blocks coverage=6/40");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"exit_code\":0,\"outputs\":[\"%s\"],\"coverage\":\"40/40\"}",
        acTask, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstPlain, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-054 fixed-flow exit_code=0 with coverage=40/40 passes cleanly");

    dao_ctx_free(pstPlain);
  }

  /* ===== B. strict_no_waive 流：FINISH_TIER_MISMATCH + FINISH_LOOPBACK_IN_REAL_GATE + R-1 + R-2 + 0 误杀 ===== */
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "strict-flow", &pstStrict, &stErr)) &&
            (NULL != pstStrict),
        "DAO-054 open strict-flow ctx ok");
  if (NULL != pstStrict)
  {
    /* 准备一条可被总监批准的 judgment J-054-01 */
    {
      dao_sb_st stRecFile;
      dao_sb_init(&stRecFile);
      (void)dao_sb_appendf(&stRecFile, "%s/yong/strict-flow/data/records/TEST054.jsonl",
                           stRoot.pcData);
      dao__write_file(
          stRecFile.pcData,
          "{\"id\":\"E-054-01\",\"ts\":1700000000000,\"device\":\"TEST054\","
          "\"kind\":\"judgment_opened\",\"actor\":{\"role\":\"岗位\","
          "\"name\":\"实施·054\",\"platform\":\"test\"},\"data\":{\"id\":\"J-054-01\","
          "\"kind\":\"门禁豁免\",\"default\":false,\"note\":\"allow loopback baseline\"}}\n");
      dao_sb_free(&stRecFile);
    }

    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_start_task",
                                  "{\"episode\":\"e54\",\"subtask\":\"str1\",\"goal\":\"严门禁防回环\","
                                  "\"kind\":\"创新\"}",
                                  &stOut, &stErr),
          "DAO-054 start strict task 1 ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-strict\",\"task\":\"%s\"}", acTask);
    (void)dao__call(pstStrict, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-strict\",\"preconditions\":[1],"
                         "\"reason\":\"strict test\",\"expected\":\"pass\"}",
                         acTask);
    (void)dao__call(pstStrict, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);

    /* 硬拦 2：FINISH_TIER_MISMATCH（tier=L1 / L2 / doubles=loopback / mock / partial） */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"tier L1\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"tier\":\"L1\","
        "\"gate_evidence\":{\"G-core-path\":\"ctest 14/14; exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "FINISH_TIER_MISMATCH")),
          "DAO-054 strict task tier=L1 + achieved=达到 blocked with FINISH_TIER_MISMATCH");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"部分\",\"effect\":5,\"result\":\"doubles loopback\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"doubles\":\"loopback\","
        "\"gate_evidence\":{\"G-core-path\":\"ctest 14/14; exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "FINISH_TIER_MISMATCH")),
          "DAO-054 strict task doubles=loopback + effect=5 blocked with FINISH_TIER_MISMATCH");

    /* DAO-144 A-1/A-6 (§2.2.1 确定性真值表): 127.0.0.1 永不可被自报标签或 tier=L3-live 绕过，仅正式 waive_approval 可豁免 */
    {
      static const char *const s_apcLoopbackEv[] = {
          "127.0.0.1 0.026ms exit=0",
          "HTTP 200 http://127.0.0.1:8080",
          "[DOUBLES_AUDIT=VERIFIED_NONE] 127.0.0.1 0.026ms exit=0",
          "[L3-LIVE=VERIFIED] [DOUBLES_AUDIT=VERIFIED_NONE] 127.0.0.1 exit=0",
          "[L3] real_device usb-c (vs 127.0.0.1 baseline)"};
      size_t uI = 0u;
      for (uI = 0u; uI < (sizeof(s_apcLoopbackEv) / sizeof(s_apcLoopbackEv[0])); uI++)
      {
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(
            &stArgs,
            "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"lb test\","
            "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"tier\":\"L3-live\",\"doubles\":\"none\","
            "\"gate_evidence\":{\"G-core-path\":\"%s\"}}",
            acTask, stArt.pcData, stArt.pcData, s_apcLoopbackEv[uI]);
        eRc = dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
        CHECK((DAO_ERR_GATE == eRc) &&
                  (NULL != strstr(stErr.acMessage, "FINISH_LOOPBACK_IN_REAL_GATE")),
              "DAO-144 A-1 127.0.0.1 blocked even with L3-live / [DOUBLES_AUDIT=VERIFIED_NONE]");
      }
    }

    /* R-1 专项：POST 同时传回环证据 + 无审批 waive -> 必须仍被拦 FINISH_LOOPBACK_IN_REAL_GATE */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"r1 bypass try\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"gate_evidence\":{\"G-core-path\":\"127.0.0.1 0.026ms exit=0\"},"
        "\"waive\":{\"G-core-path\":\"无审批假豁免试图跳过回环检查\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "FINISH_LOOPBACK_IN_REAL_GATE")),
          "DAO-054 R-1 POST loopback evidence + unapproved waive still blocked");

    /* 账本 0 污染确认 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr),
          "DAO-054 status after strict rejections ok");
    CHECK((NULL == stOut.pcData) || (NULL == strstr(stOut.pcData, "\"已完成\"")),
          "DAO-054 rejected strict finish attempts leave zero finished event in ledger");

    /* 0 误杀专项 + 合法放行（无 127.0.0.1 的长句合规描述均零误杀） */
    {
      static const char *const s_apcSafeEv[] = {
          "rg stub 0 hits",
          "rg -i 'stub|mock' src/ -> 0 hits; exit=0",
          "no mock used, real usb exit=0",
          "非回环实测 1.2ms exit=0",
          "stub=0; exit=0",
          "[L3-LIVE=VERIFIED] [DOUBLES_AUDIT=VERIFIED_NONE] real usb-c 1.2ms exit=0"};
      size_t uI = 0u;
      for (uI = 0u; uI < (sizeof(s_apcSafeEv) / sizeof(s_apcSafeEv[0])); uI++)
      {
        char acSafeTask[64];
        if (0u == uI)
        {
          (void)snprintf(acSafeTask, sizeof(acSafeTask), "%s", acTask);
        }
        else
        {
          dao_sb_clear(&stArgs);
          (void)dao_sb_appendf(&stArgs,
                               "{\"episode\":\"e54\",\"subtask\":\"safe%zu\","
                               "\"goal\":\"零误杀测试\",\"kind\":\"创新\"}",
                               uI);
          CHECK(DAO_ERR_OK ==
                    dao__call(pstStrict, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr),
                "DAO-054 start safe task ok");
          dao__get_str(stOut.pcData, "task", acSafeTask, sizeof(acSafeTask));
          dao_sb_clear(&stArgs);
          (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-strict\",\"task\":\"%s\"}", acSafeTask);
          (void)dao__call(pstStrict, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
          dao_sb_clear(&stArgs);
          (void)dao_sb_appendf(&stArgs,
                               "{\"task\":\"%s\",\"card\":\"dao-strict\",\"preconditions\":[1],"
                               "\"reason\":\"safe test\",\"expected\":\"pass\"}",
                               acSafeTask);
          (void)dao__call(pstStrict, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
        }
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(
            &stArgs,
            "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"real pass\","
            "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
            "\"tier\":\"L3\",\"doubles\":\"none\",\"coverage\":\"40/40\","
            "\"gate_evidence\":{\"G-core-path\":\"%s\"}}",
            acSafeTask, stArt.pcData, stArt.pcData, s_apcSafeEv[uI]);
        CHECK(DAO_ERR_OK ==
                  dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
              "DAO-054 zero false-positive evidence passes cleanly");
      }
    }

    /* R-1 正向：总监正式批准 J-054-01 后，凭 waive_approval 放行 */
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stDir, "dao_judge",
                                  "{\"judgment\":\"J-054-01\",\"answer\":{\"approved\":true},"
                                  "\"note\":\"总监批准本次基线豁免\"}",
                                  &stOut, &stErr),
          "DAO-054 director approves J-054-01 ok");
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_start_task",
                                  "{\"episode\":\"e54\",\"subtask\":\"r1ok\",\"goal\":\"审批放行\","
                                  "\"kind\":\"创新\"}",
                                  &stOut, &stErr),
          "DAO-054 start R-1 approved task ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-strict\",\"task\":\"%s\"}", acTask);
    (void)dao__call(pstStrict, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-strict\",\"preconditions\":[1],"
                         "\"reason\":\"r1 ok\",\"expected\":\"pass\"}",
                         acTask);
    (void)dao__call(pstStrict, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"approved baseline\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
        "\"gate_evidence\":{\"G-core-path\":\"127.0.0.1 0.026ms exit=0\"},"
        "\"waive_approval\":{\"G-core-path\":\"J-054-01\"}}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-054 R-1 director-approved waive_approval exempts loopback check");

    /* 合法降级：tier=L1 + doubles=loopback + achieved=部分 + effect=4 -> 放行 */
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_start_task",
                                  "{\"episode\":\"e54\",\"subtask\":\"deg1\",\"goal\":\"降级放行\","
                                  "\"kind\":\"创新\"}",
                                  &stOut, &stErr),
          "DAO-054 start downgrade task ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-strict\",\"task\":\"%s\"}", acTask);
    (void)dao__call(pstStrict, &stPost, "dao_view", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-strict\",\"preconditions\":[1],"
                         "\"reason\":\"deg test\",\"expected\":\"pass\"}",
                         acTask);
    (void)dao__call(pstStrict, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"部分\",\"effect\":4,\"result\":\"BLOCKED_HW\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
        "\"tier\":\"L1\",\"doubles\":\"loopback\","
        "\"gate_evidence\":{\"G-core-path\":\"127.0.0.1 0.026ms exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "DAO-054 strict task tier=L1 + doubles=loopback downgraded to achieved=部分 passes");

    dao_ctx_free(pstStrict);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_actor_free(&stPost);
  dao_actor_free(&stDir);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_sb_free(&stP);
  dao_sb_free(&stRoot);
  return;
}

static void dao__test_dao058_start_strict_task(dm_io dao_ctx_st *pstStrict,
                                               dm_in const dao_actor_st *pstPost,
                                               dm_in const char *pcSubtask, dm_out char *pcTask,
                                               dm_in size_t uTaskSz)
{
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_error_st stErr;

  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  (void)dao_sb_appendf(&stArgs,
                       "{\"episode\":\"e58\",\"subtask\":\"%s\",\"goal\":\"L3细分门禁\","
                       "\"kind\":\"创新\"}",
                       pcSubtask);
  CHECK(DAO_ERR_OK == dao__call(pstStrict, pstPost, "dao_start_task", stArgs.pcData, &stOut, &stErr),
        "DAO-058 start strict task ok");
  dao__get_str(stOut.pcData, "task", pcTask, uTaskSz);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"id\":\"dao-strict\",\"task\":\"%s\"}", pcTask);
  (void)dao__call(pstStrict, pstPost, "dao_view", stArgs.pcData, &stOut, &stErr);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"dao-strict\",\"preconditions\":[1],"
                       "\"reason\":\"dao058 test\",\"expected\":\"pass\"}",
                       pcTask);
  (void)dao__call(pstStrict, pstPost, "dao_select", stArgs.pcData, &stOut, &stErr);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  return;
}

static void dao__test_dao058_verify_trace_tier(dm_io dao_ctx_st *pstCtx,
                                               dm_in const dao_actor_st *pstPost,
                                               dm_in const char *pcTask,
                                               dm_in const char *pcExpectedTier,
                                               dm_in const char *pcMsg)
{
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_json_st *pstTrDoc = NULL;

  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", pcTask);
  CHECK(DAO_ERR_OK == dao__call(pstCtx, pstPost, "dao_trace", stArgs.pcData, &stOut, &stErr),
        "DAO-058 dao_trace ok");
  if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstTrDoc, &stErr))
  {
    const dao_json_st *pstSnap = dao_json_obj_get(pstTrDoc, "trace_snapshot");
    const dao_json_st *pstTier = (NULL != pstSnap) ? dao_json_obj_get(pstSnap, "tier") : NULL;
    CHECK((NULL != pstTier) && (DAO_JSON_STR == pstTier->eType) &&
              (0 == strcmp(pstTier->u.pcStr, pcExpectedTier)),
          pcMsg);
    dao_json_free(pstTrDoc);
  }
  else
  {
    CHECK(DM_FALSE, pcMsg);
  }
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  return;
}

static void dao__test_dao058_l3_script_vs_live(void)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stArt;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_actor_st stPost;
  dao_ctx_st *pstPlain = NULL;
  dao_ctx_st *pstStrict = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acTask[64];

  dao_sb_init(&stRoot);
  dao_sb_init(&stP);
  dao_sb_init(&stArt);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao__actor(&stPost, DAO_ROLE_POST, "实施·058", DM_FALSE);
  dao__tmp_dir("dao058_gates", &stRoot);

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData, "[storage]\ngit_commit = false\n[gate]\nstrict_no_waive = []\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/plain-flow/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData, "[session]\nmin_text_chars = 1\n[gate]\nstrict_no_waive = []\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/plain-flow/dao/public/dao-plain.md", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-plain\nlayer: 道\nmode: 固定\ntitle: 通用道卡\nparent: []\n"
                  "use_when: 通用任务\nnot_when: 无\nproblem_types: [常规]\n"
                  "preconditions: [p1]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 通用道卡\n\n## 执行清单\n- [ ] 项一\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/strict-flow/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "[session]\nmin_text_chars = 1\n[gate]\nstrict_no_waive = [\"G-core-path\"]\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/strict-flow/dao/public/dao-strict.md", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-strict\nlayer: 道\nmode: 创新\ntitle: 严门禁道卡\nparent: []\n"
                  "gates: [G-core-path]\nuse_when: 严格验真\nnot_when: 无\n"
                  "problem_types: [验真]\npreconditions: [p1]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 严门禁道卡\n\n## 执行清单\n- [ ] 实机验证\n");

  (void)dao_sb_appendf(&stArt, "%s/out058.txt", stRoot.pcData);
  dao__write_file(stArt.pcData, "artifact 058\n");

  /* ===== strict-flow: TC-058-01 ~ TC-058-06 ===== */
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "strict-flow", &pstStrict, &stErr)) &&
            (NULL != pstStrict),
        "DAO-058 open strict-flow ctx ok");
  if (NULL != pstStrict)
  {
    /* TC-058-01: strict + tier=L3-script + doubles=none + achieved=达到 -> FINISH_TIER_MISMATCH */
    dao__test_dao058_start_strict_task(pstStrict, &stPost, "tc01", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"script bench\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
        "\"tier\":\"L3-script\",\"doubles\":\"none\","
        "\"gate_evidence\":{\"G-core-path\":\"bench wav; exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "FINISH_TIER_MISMATCH")),
          "TC-058-01 strict tier=L3-script + doubles=none + achieved=达到 blocked");

    /* TC-058-05: invalid tier values -> DAO_ERR_ARGS containing L3-script|L3-live */
    {
      static const char *const s_apcBadTiers[] = {
          "\"L3-fake\"", "\"L4\"", "\"L3-script-very-long-invalid-tier-value\"", "123"};
      size_t uI = 0u;
      for (uI = 0u; uI < (sizeof(s_apcBadTiers) / sizeof(s_apcBadTiers[0])); uI++)
      {
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(
            &stArgs,
            "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"bad tier\","
            "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"tier\":%s,"
            "\"gate_evidence\":{\"G-core-path\":\"real run; exit=0\"}}",
            acTask, stArt.pcData, stArt.pcData, s_apcBadTiers[uI]);
        eRc = dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
        CHECK((DAO_ERR_ARGS == eRc) && (NULL != strstr(stErr.acMessage, "L3-script|L3-live")),
              "TC-058-05 invalid tier returns DAO_ERR_ARGS mentioning L3-script|L3-live");
      }
    }

    /* TC-058-02: strict + tier=L3-script + doubles=none + achieved=部分 + effect=4 -> OK & persist */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"部分\",\"effect\":4,\"result\":\"pending L3-live\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
        "\"tier\":\"L3-script\",\"doubles\":\"none\","
        "\"gate_evidence\":{\"G-core-path\":\"bench wav; exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-058-02 strict tier=L3-script + achieved=部分 + effect=4 passes");
    CHECK((NULL != stOut.pcData) && (NULL != strstr(stOut.pcData, "\"tier\":\"L3-script\"")),
          "TC-058-02 finish output records tier=L3-script");
    dao__test_dao058_verify_trace_tier(pstStrict, &stPost, acTask, "L3-script",
                                       "TC-058-02 trace_snapshot persists tier=L3-script");

    /* TC-058-03: strict + tier=L3-live & l3-LIVE + doubles=none + achieved=达到 -> OK & normalized */
    {
      static const char *const s_apcLiveVariants[] = {"L3-live", "  l3-LIVE \\t"};
      size_t uI = 0u;
      for (uI = 0u; uI < (sizeof(s_apcLiveVariants) / sizeof(s_apcLiveVariants[0])); uI++)
      {
        char acSub[32];
        (void)snprintf(acSub, sizeof(acSub), "tc03_%zu", uI);
        dao__test_dao058_start_strict_task(pstStrict, &stPost, acSub, acTask, sizeof(acTask));
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(
            &stArgs,
            "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"live ok\","
            "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
            "\"tier\":\"%s\",\"doubles\":\"none\","
            "\"gate_evidence\":{\"G-core-path\":\"[L3-live:DEVHOST] real mic; exit=0\"}}",
            acTask, stArt.pcData, stArt.pcData, s_apcLiveVariants[uI]);
        CHECK(DAO_ERR_OK ==
                  dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
              "TC-058-03 strict tier=L3-live (case/space variant) + achieved=达到 passes");
        CHECK((NULL != stOut.pcData) && (NULL != strstr(stOut.pcData, "\"tier\":\"L3-live\"")),
              "TC-058-03 finish output normalizes tier to L3-live");
        dao__test_dao058_verify_trace_tier(pstStrict, &stPost, acTask, "L3-live",
                                           "TC-058-03 trace_snapshot persists normalized L3-live");
      }
    }

    /* TC-058-04: strict + tier=L3 + doubles=none + achieved=达到 (backward compat) -> OK */
    dao__test_dao058_start_strict_task(pstStrict, &stPost, "tc04", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"legacy L3 ok\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
        "\"tier\":\"L3\",\"doubles\":\"none\","
        "\"gate_evidence\":{\"G-core-path\":\"real cli binary; exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-058-04 backward-compat strict tier=L3 + doubles=none + achieved=达到 passes");
    CHECK((NULL != stOut.pcData) && (NULL != strstr(stOut.pcData, "\"tier\":\"L3\"")),
          "TC-058-04 finish output persists tier=L3");
    dao__test_dao058_verify_trace_tier(pstStrict, &stPost, acTask, "L3",
                                       "TC-058-04 trace_snapshot persists tier=L3");

    /* TC-058-06 (DAO-144 A-1/A-6): 127.0.0.1 is ALWAYS blocked without waive_approval; non-127.0.0.1 L3-live passes cleanly */
    {
      static const char *const s_apcBlockedTagEv[] = {
          "[L3-script] 127.0.0.1 baseline; exit=0",
          "[L3-live] 127.0.0.1 baseline; exit=0",
          "[L3-LIVE=VERIFIED] [DOUBLES_AUDIT=VERIFIED_NONE] 127.0.0.1 baseline; exit=0"};
      static const char *const s_apcAllowedTagEv[] = {
          "[L3-LIVE=VERIFIED] real device verified vs baseline; exit=0",
          "[L3-LIVE=VERIFIED] [DOUBLES_AUDIT=VERIFIED_NONE] real USB capture; exit=0",
          "real device usb-hw-01 verified; exit=0"};
      size_t uI = 0u;

      dao__test_dao058_start_strict_task(pstStrict, &stPost, "tc06_blk", acTask, sizeof(acTask));
      for (uI = 0u; uI < (sizeof(s_apcBlockedTagEv) / sizeof(s_apcBlockedTagEv[0])); uI++)
      {
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(
            &stArgs,
            "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"127 block\","
            "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
            "\"tier\":\"L3-live\",\"doubles\":\"none\","
            "\"gate_evidence\":{\"G-core-path\":\"%s\"}}",
            acTask, stArt.pcData, stArt.pcData, s_apcBlockedTagEv[uI]);
        eRc = dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
        CHECK((DAO_ERR_GATE == eRc) &&
                  (NULL != strstr(stErr.acMessage, "FINISH_LOOPBACK_IN_REAL_GATE")),
              "TC-058-06 DAO-144 127.0.0.1 blocked regardless of L3-live/self-audit tags");
      }

      for (uI = 0u; uI < (sizeof(s_apcAllowedTagEv) / sizeof(s_apcAllowedTagEv[0])); uI++)
      {
        char acSub[32];
        if (0u == uI)
        {
          /* reuse tc06_blk which had 0 finished events after rejections */
        }
        else
        {
          (void)snprintf(acSub, sizeof(acSub), "tc06_ok_%zu", uI);
          dao__test_dao058_start_strict_task(pstStrict, &stPost, acSub, acTask, sizeof(acTask));
        }
        dao_sb_clear(&stArgs);
        (void)dao_sb_appendf(
            &stArgs,
            "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"live tag ok\","
            "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
            "\"tier\":\"L3-live\",\"doubles\":\"none\","
            "\"gate_evidence\":{\"G-core-path\":\"%s\"}}",
            acTask, stArt.pcData, stArt.pcData, s_apcAllowedTagEv[uI]);
        CHECK(DAO_ERR_OK ==
                  dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
              "TC-058-06 DAO-144 non-127.0.0.1 L3-live evidence passes cleanly");
      }
    }

    dao_ctx_free(pstStrict);
  }

  /* ===== TC-058-08: non-strict flow with tier=L3-script + achieved=达到 -> passes ===== */
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "plain-flow", &pstPlain, &stErr)) &&
            (NULL != pstPlain),
        "DAO-058 open plain-flow ctx ok");
  if (NULL != pstPlain)
  {
    CHECK(DAO_ERR_OK == dao__call(pstPlain, &stPost, "dao_start_task",
                                  "{\"episode\":\"e58\",\"subtask\":\"tc08\",\"goal\":\"非严格流放行\","
                                  "\"kind\":\"创新\"}",
                                  &stOut, &stErr),
          "TC-058-08 start plain task ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-plain\",\"preconditions\":[1],"
                         "\"reason\":\"plain l3-script\",\"expected\":\"pass\"}",
                         acTask);
    (void)dao__call(pstPlain, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"non-strict script ok\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-plain\":[1]},"
        "\"tier\":\"l3-script\"}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstPlain, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-058-08 non-strict flow tier=L3-script + achieved=达到 passes");
    CHECK((NULL != stOut.pcData) && (NULL != strstr(stOut.pcData, "\"tier\":\"L3-script\"")),
          "TC-058-08 finish output normalizes and persists tier=L3-script");
    dao__test_dao058_verify_trace_tier(pstPlain, &stPost, acTask, "L3-script",
                                       "TC-058-08 trace_snapshot persists tier=L3-script");
    dao_ctx_free(pstPlain);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_actor_free(&stPost);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_sb_free(&stP);
  dao_sb_free(&stRoot);
  return;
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

static bool_t dao__find_cli_bin(dm_in const char *pcSelfBin, dm_out dao_sb_st *pstOut)
{
  char acEnv[1024];
  dao_sb_st stSelf;
  const char *pcRef = pcSelfBin;
  const char *pcSep = NULL;

  dao_sb_clear(pstOut);
  if ((DM_OK == dao_plat_getenv("DAO_TEST_BIN_PATH", acEnv, sizeof(acEnv))) &&
      (DM_TRUE == dao_plat_path_is_file(acEnv)))
  {
    (void)dao_sb_append(pstOut, acEnv);
    return DM_TRUE;
  }
  dao_sb_init(&stSelf);
  if ((DM_TRUE == dao_plat_self_exe_path(&stSelf)) && (stSelf.uLen > 0u))
  {
    pcRef = stSelf.pcData;
  }
  if (NULL != pcRef)
  {
    pcSep = dao_path_last_sep(pcRef);
    if ((NULL != pcSep) && (pcSep > pcRef))
    {
      (void)dao_sb_append_n(pstOut, pcRef, (size_t)(pcSep - pcRef));
      (void)dao_sb_append(pstOut, "/dao.exe");
      if (DM_TRUE == dao_plat_path_is_file(pstOut->pcData))
      {
        dao_sb_free(&stSelf);
        return DM_TRUE;
      }
      dao_sb_clear(pstOut);
      (void)dao_sb_append_n(pstOut, pcRef, (size_t)(pcSep - pcRef));
      (void)dao_sb_append(pstOut, "/dao");
      if (DM_TRUE == dao_plat_path_is_file(pstOut->pcData))
      {
        dao_sb_free(&stSelf);
        return DM_TRUE;
      }
      dao_sb_clear(pstOut);
    }
  }
  dao_sb_free(&stSelf);
  return DM_FALSE;
}

static size_t dao__count_tasks_in_records(dm_in const char *pcRecDir)
{
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stState;
  dao_error_st stErr;
  size_t uTasks = 0u;

  dao_err_clear(&stErr);
  if (DAO_ERR_OK != dao_records_store_init(pcRecDir, "test", &stStore))
  {
    return 0u;
  }
  if (DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr))
  {
    if (DAO_ERR_OK == dao_state_fold(&stEvs, &stState))
    {
      uTasks = stState.uTasksLen;
      dao_state_free(&stState);
    }
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);
  }
  dao_records_store_free(&stStore);
  return uTasks;
}

static bool_t dao__jarr_has_str(dm_in const dao_json_st *pstArr, dm_in const char *pcVal)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType) || (NULL == pcVal))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) &&
        (0 == strcmp(pstIt->u.pcStr, pcVal)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__test_dao059_three_hard_locks(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stWorkDir;
  dao_sb_st stDesFile;
  dao_sb_st stEmptyFile;
  dao_sb_st stOutFile;
  dao_sb_st stRedTr;
  dao_sb_st stRecDir;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_error_st stErr;
  dao_ctx_st *pstCode = NULL;
  dao_ctx_st *pstTi = NULL;
  dao_ctx_st *pstRev = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acTask1[64];
  char acTaskSmall[64];
  char acTaskFin[64];

  dao__unset_probe_env();
  dao_sb_init(&stRoot);
  dao_sb_init(&stP);
  dao_sb_init(&stWorkDir);
  dao_sb_init(&stDesFile);
  dao_sb_init(&stEmptyFile);
  dao_sb_init(&stOutFile);
  dao_sb_init(&stRedTr);
  dao_sb_init(&stRecDir);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);
  dao__actor(&stPost, DAO_ROLE_POST, "研发·d059", DM_FALSE);
  dao__actor(&stQc, DAO_ROLE_QC, "质检·d059", DM_FALSE);

  dao__tmp_dir("dao059_locks", &stRoot);

  /* 验证真实仓库 config.toml 合并结果（体层中立 + code-flow 配做/S4 + block_red_start=true） */
  {
    char acRepo[1024];
    if ((DM_OK == dao_plat_getenv("DAO_TEST_REPO_ROOT", acRepo, sizeof(acRepo))) &&
        (DM_TRUE == dao_plat_path_is_dir(acRepo)))
    {
      dao_config_st stRealTi;
      dao_config_st stRealCode;
      dao_err_clear(&stErr);
      CHECK(DAO_ERR_OK == dao_config_load(acRepo, NULL, &stRealTi, &stErr),
            "DAO-059 real ti/config.toml load ok");
      CHECK((2u == stRealTi.stGate.stRequireArtifactsStages.uLen) &&
                (DM_TRUE == dao_sv_contains(&stRealTi.stGate.stRequireArtifactsStages, "U2")) &&
                (DM_TRUE == dao_sv_contains(&stRealTi.stGate.stRequireArtifactsStages,
                                            "\xe5\x81\x9a")) &&
                (0u == stRealTi.stGate.stRequireReviewStages.uLen) &&
                (DM_TRUE == stRealTi.stCtxHealth.bBlockRedStart),
            "DAO-068 real ti/config.toml sets require_artifacts_stages=[\"U2\",\"做\"] and "
            "block_red_start=true");
      dao_config_free(&stRealTi);

      dao_err_clear(&stErr);
      CHECK(DAO_ERR_OK == dao_config_load(acRepo, "code-flow", &stRealCode, &stErr),
            "DAO-059 real code-flow/config.toml load ok");
      CHECK((2u == stRealCode.stGate.stRequireArtifactsStages.uLen) &&
                (DM_TRUE == dao_sv_contains(&stRealCode.stGate.stRequireArtifactsStages,
                                            "\xe5\x81\x9a")) &&
                (DM_TRUE == dao_sv_contains(&stRealCode.stGate.stRequireArtifactsStages, "S4")) &&
                (DM_TRUE == stRealCode.stCtxHealth.bBlockRedStart),
            "DAO-059 real code-flow/config.toml sets require_artifacts_stages=[\"做\",\"S4\"]");
      dao_config_free(&stRealCode);
    }
  }

  /* 搭建隔离测试仓库：ti（默认中立）、code-flow（require_artifacts_stages=["做","S4"]）、
   * rev-flow（require_review_stages=["S4"]） */
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "[storage]\ngit_commit = false\n\n"
                  "[gate]\nrequire_artifacts_stages = []\nrequire_review_stages = []\n\n"
                  "[context_health]\nyellow_compacts = 3\nred_compacts = 5\n"
                  "block_red_start = true\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/code-flow/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "[gate]\nrequire_artifacts_stages = [\"\xe5\x81\x9a\", \"S4\"]\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/rev-flow/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "[gate]\nrequire_review_stages = [\"S4\"]\n");

  {
    const char *pcCard =
        "---\nid: dao-d059\nlayer: \xe9\x81\x93\ntitle: DAO059\xe6\xb5\x8b\xe8\xaf\x95\xe9\x81\x93\xe5\x8d\xa1\n"
        "parent: []\nuses: []\nuse_when: \xe6\xb5\x8b\xe8\xaf\x95\nnot_when: \xe6\x97\xa0\n"
        "problem_types: [\xe8\xb4\xa8\xe9\x87\x8f]\npreconditions:\n  - \xe6\x9c\x89\xe8\xae\xbe\xe8\xae\xa1\n"
        "  - \xe6\x9c\x89\xe7\x8e\xaf\xe5\xa2\x83\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
        "# DAO059\xe6\xb5\x8b\xe8\xaf\x95\xe9\x81\x93\xe5\x8d\xa1\n\n## \xe5\x8e\x9f\xe5\x88\x99\n\xe5\x85\x88\xe8\xae\xbe\xe8\xae\xa1\xe5\x90\x8e\xe7\xbc\x96\xe7\xa0\x81\xe3\x80\x82\n\n"
        "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. \xe8\xae\xbe\xe8\xae\xa1\xe5\xb7\xb2\xe8\x90\xbd\xe7\x9b\x98\n2. \xe5\xae\x9e\xe6\xb5\x8b\xe9\x80\x9a\xe8\xbf\x87\n3. \xe5\x9b\x9e\xe6\x89\xa7\xe5\xae\x8c\xe6\x95\xb4\n";
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/yong/code-flow/dao/public/dao-d059.md", stRoot.pcData);
    dao__write_file(stP.pcData, pcCard);
    dao_sb_clear(&stP);
    (void)dao_sb_appendf(&stP, "%s/yong/rev-flow/dao/public/dao-d059.md", stRoot.pcData);
    dao__write_file(stP.pcData, pcCard);
  }

  /* 准备真实非空设计文件、work_cwd 子目录、0 字节空文件、产出文件与红区 5 次压缩轨迹 */
  (void)dao_sb_appendf(&stWorkDir, "%s/work_repo", stRoot.pcData);
  (void)dm_fs_mkdir_p(stWorkDir.pcData, 0755);
  (void)dao_sb_appendf(&stDesFile, "%s/design_spec.md", stWorkDir.pcData);
  dao__write_file(stDesFile.pcData, "# Design Spec\nDetailed architecture for DAO-059.\n");
  (void)dao_sb_appendf(&stEmptyFile, "%s/empty_design.md", stWorkDir.pcData);
  dao__write_file(stEmptyFile.pcData, "");
  (void)dao_sb_appendf(&stOutFile, "%s/out_059.txt", stRoot.pcData);
  dao__write_file(stOutFile.pcData, "delivery artifact content\n");
  (void)dao_sb_appendf(&stRedTr, "%s/red_transcript.jsonl", stRoot.pcData);
  dao__write_file(
      stRedTr.pcData,
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"CHECKPOINT\",\"status\":\"DONE\"}\n"
      "{\"type\":\"PLANNER_RESPONSE\",\"model\":\"gemini-4\",\"input_tokens\":10000,\"cache_read_tokens\":5000}\n");
  (void)dao_sb_appendf(&stRecDir, "%s/yong/code-flow/data/records", stRoot.pcData);

  dao_err_clear(&stErr);
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCode, &stErr)) &&
            (NULL != pstCode),
        "DAO-059 open code-flow ctx ok");

  if (NULL != pstCode)
  {
    /* ===== TC-059-01: code-flow 进 做 / S4 未传 design_artifacts -> DAO_ERR_GATE, uTasksLen==0 ===== */
    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"coding\",\"goal\":\"直接写代码跳过设计\","
                    "\"kind\":\"固定\",\"stage\":\"做\"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-01 stage=做 without design_artifacts blocked by DAO_ERR_GATE");
    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"coding\",\"goal\":\"S4无设计写码\","
                    "\"kind\":\"固定\",\"stage\":\"S4\"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-01 stage=S4 without design_artifacts blocked by DAO_ERR_GATE");
    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"S4 编码实现\",\"goal\":\"隐式S4无设计\","
                    "\"kind\":\"固定\"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc,
          "TC-059-01 implicit S4 extracted from subtask without design_artifacts blocked");
    CHECK(0u == dao__count_tasks_in_records(stRecDir.pcData),
          "TC-059-01 rejected start_task leaves uTasksLen == 0");

    /* ===== TC-059-02: 不存在文件 / 目录路径 / 0 字节文件 / 空数组 / 含空串 -> DAO_ERR_GATE ===== */
    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"tc02\",\"goal\":\"不存在的设计文件\","
                    "\"kind\":\"固定\",\"stage\":\"做\",\"design_artifacts\":[\"no_such_spec.md\"]}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-02 non-existent design_artifacts blocked");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"e59\",\"subtask\":\"tc02\",\"goal\":\"目录路径绕过测试\","
        "\"kind\":\"固定\",\"stage\":\"做\",\"design_artifacts\":[\"%s\"]}",
        stWorkDir.pcData);
    eRc = dao__call(pstCode, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-02 directory path in design_artifacts blocked (S_IFREG)");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"e59\",\"subtask\":\"tc02\",\"goal\":\"零字节空文件测试\","
        "\"kind\":\"固定\",\"stage\":\"做\",\"design_artifacts\":[\"%s\"]}",
        stEmptyFile.pcData);
    eRc = dao__call(pstCode, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-02 0-byte empty file in design_artifacts blocked");

    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"tc02\",\"goal\":\"空数组测试\","
                    "\"kind\":\"固定\",\"stage\":\"做\",\"design_artifacts\":[]}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-02 empty design_artifacts array blocked");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"e59\",\"subtask\":\"tc02\",\"goal\":\"数组含空白条目测试\","
        "\"kind\":\"固定\",\"stage\":\"做\",\"design_artifacts\":[\"%s\",\"   \"]}",
        stDesFile.pcData);
    eRc = dao__call(pstCode, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-02 blank entry in design_artifacts array blocked");
    CHECK(0u == dao__count_tasks_in_records(stRecDir.pcData),
          "TC-059-02 all invalid design_artifacts attempts leave uTasksLen == 0");

    /* ===== TC-059-04: scale=small 无设计/空白/过短 -> DAO_ERR_GATE; scale=huge -> DAO_ERR_ARGS ===== */
    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"tc04\",\"goal\":\"小活缺简要设计\","
                    "\"kind\":\"固定\",\"stage\":\"做\",\"scale\":\"small\"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-04 scale=small missing brief_design blocked");

    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"tc04\",\"goal\":\"小活全空白设计\","
                    "\"kind\":\"固定\",\"stage\":\"做\",\"scale\":\"small\","
                    "\"brief_design\":\"    \\t\\n\xe3\x80\x80\xe3\x80\x80    \"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-04 scale=small all-whitespace brief_design blocked");

    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"tc04\",\"goal\":\"小活字数不足\","
                    "\"kind\":\"固定\",\"stage\":\"做\",\"scale\":\"small\","
                    "\"brief_design\":\"   \xe5\x8d\x81\xe4\xb8\x80\xe4\xb8\xaa\xe5\xad\x97\xe4\xb8\x8d\xe5\xa4\x9f\xe9\x95\xbf\xe5\x91\x80\xe5\x93\x88   \"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_GATE == eRc, "TC-059-04 scale=small brief_design < 12 trimmed UTF-8 chars blocked");

    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"tc04\",\"goal\":\"非法scale值\","
                    "\"kind\":\"固定\",\"stage\":\"做\",\"scale\":\"huge\"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_ARGS == eRc, "TC-059-04 invalid scale='huge' returns DAO_ERR_ARGS");

    /* ===== TC-059-06: 红区硬拦（显式>=5 / 探针红区+compact_count=0试图压低 / 负值返ARGS） ===== */
    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"tc06\",\"goal\":\"红区显式满5次拦截\","
                    "\"kind\":\"固定\",\"stage\":\"想\",\"compact_count\":5}",
                    &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "RED_ZONE_HANDOFF_REQUIRED")),
          "TC-059-06 explicit compact_count=5 blocked with RED_ZONE_HANDOFF_REQUIRED");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"e59\",\"subtask\":\"tc06\",\"goal\":\"探针红区试图传0覆盖\","
        "\"kind\":\"固定\",\"stage\":\"想\",\"transcript\":\"%s\",\"compact_count\":0}",
        stRedTr.pcData);
    eRc = dao__call(pstCode, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "RED_ZONE_HANDOFF_REQUIRED")),
          "TC-059-06 probed RED transcript cannot be lowered by compact_count=0");

    eRc = dao__call(pstCode, &stPost, "dao_start_task",
                    "{\"episode\":\"e59\",\"subtask\":\"tc06\",\"goal\":\"负数压缩计数\","
                    "\"kind\":\"固定\",\"stage\":\"想\",\"compact_count\":-1}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_ARGS == eRc, "TC-059-06 negative compact_count returns DAO_ERR_ARGS");

    /* 伪造 rework_of 不能绕过红区拦截，且直接返 NOT_FOUND */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"e59\",\"subtask\":\"tc07\",\"goal\":\"伪造返修单绕过红区\","
        "\"kind\":\"固定\",\"stage\":\"想\",\"transcript\":\"%s\",\"rework_of\":\"T-FAKE-999\"}",
        stRedTr.pcData);
    eRc = dao__call(pstCode, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_NOT_FOUND == eRc, "TC-059-07 forged rework_of rejected before red-zone bypass");

    CHECK(0u == dao__count_tasks_in_records(stRecDir.pcData),
          "TC-059-06/07 all blocked start_task calls leave 0 dirty task_started records");

    /* ===== TC-059-03: 真实非空设计文件（work_cwd 相对路径）放行并折叠记录 design_artifacts ===== */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"e59\",\"subtask\":\"tc03\",\"goal\":\"真实设计文件进做阶段\","
        "\"kind\":\"固定\",\"stage\":\"做\",\"work_cwd\":\"%s\","
        "\"design_artifacts\":[\"design_spec.md\"]}",
        stWorkDir.pcData);
    eRc = dao__call(pstCode, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc,
          "TC-059-03 real non-empty design_artifacts via work_cwd relative path passes");
    dao__get_str(stOut.pcData, "task", acTask1, sizeof(acTask1));
    CHECK('\0' != acTask1[0], "TC-059-03 created task id");

    /* 查 status 验证折叠后的 design_artifacts 与未 finish 时 deliverable=false / not_finished */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask1);
    eRc = dao__call(pstCode, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-059-03/08 status before finish ok");
    {
      dao_json_st *pstDoc = NULL;
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
      {
        const dao_json_st *pstArts = dao_json_obj_get(pstDoc, "design_artifacts");
        const dao_json_st *pstDeliv = dao_json_obj_get(pstDoc, "deliverable");
        const dao_json_st *pstBlk = dao_json_obj_get(pstDoc, "delivery_blockers");
        const char *pcRcpt = dao_st_jstr(pstDoc, "delivery_receipt");
        CHECK(DM_TRUE == dao__jarr_has_str(pstArts, "design_spec.md"),
              "TC-059-03 folded status retains design_artifacts");
        CHECK((NULL != pstDeliv) && (DAO_JSON_BOOL == pstDeliv->eType) &&
                  (DM_FALSE == pstDeliv->u.bVal) &&
                  (DM_TRUE == dao__jarr_has_str(pstBlk, "not_finished")) &&
                  (NULL != pcRcpt) && (NULL != strstr(pcRcpt, "review=none")),
              "TC-059-08 unfinished task has deliverable=false, not_finished, and receipt");
        dao_json_free(pstDoc);
      }
    }

    /* 选卡并一步 finish（bMerged=true, achieved=达到, tier=L3-live）-> 验一步回执非空且准确 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-d059\"}", acTask1);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 select card ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"一步交账验证回执\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-d059\":[1,2,3]},"
        "\"tier\":\"L3-live\",\"doubles\":\"none\"}",
        acTask1, stOutFile.pcData, stOutFile.pcData);
    eRc = dao__call(pstCode, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-059-08 one-step finish ok");
    {
      dao_json_st *pstDoc = NULL;
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
      {
        const char *pcRcpt = dao_st_jstr(pstDoc, "delivery_receipt");
        const dao_json_st *pstDeliv = dao_json_obj_get(pstDoc, "deliverable");
        const dao_json_st *pstBlk = dao_json_obj_get(pstDoc, "delivery_blockers");
        CHECK((NULL != pcRcpt) && (NULL != strstr(pcRcpt, acTask1)) &&
                  (NULL != strstr(pcRcpt, "status=\xe5\xb7\xb2\xe5\xae\x8c\xe6\x88\x90")) &&
                  (NULL != strstr(pcRcpt, "achieved=\xe8\xbe\xbe\xe5\x88\xb0")) &&
                  (NULL != strstr(pcRcpt, "tier=L3-live")) &&
                  (NULL != strstr(pcRcpt, "review=none")),
              "TC-059-08 one-step finish delivery_receipt has fresh achieved/tier/review");
        CHECK((NULL != pstDeliv) && (DAO_JSON_BOOL == pstDeliv->eType) &&
                  (DM_TRUE == pstDeliv->u.bVal) && (NULL != pstBlk) &&
                  (DAO_JSON_ARR == pstBlk->eType) && (0u == pstBlk->u.stArr.uLen),
              "TC-059-08 finished clean task is deliverable=true with 0 blockers");
        dao_json_free(pstDoc);
      }
    }

    /* TC-059-08: review 驳回 -> REJECTED:<R-id> + review_rejected; 再次 review 通过 -> <R-id> + deliverable=true */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"退回\",\"note\":\"需补边界校验\","
        "\"problem\":{\"phenomenon\":\"边界校验遗漏\",\"reason\":\"卡的问题\","
        "\"card\":\"dao-d059\",\"confidence\":0.9,"
        "\"answers\":{\"visible\":\"可复现\",\"scope\":\"局部\",\"bottom_line\":\"无\"}}}",
        acTask1);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 reject review ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask1);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 status after rejected review ok");
    {
      dao_json_st *pstDoc = NULL;
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
      {
        const char *pcRcpt = dao_st_jstr(pstDoc, "delivery_receipt");
        const dao_json_st *pstDeliv = dao_json_obj_get(pstDoc, "deliverable");
        const dao_json_st *pstBlk = dao_json_obj_get(pstDoc, "delivery_blockers");
        CHECK((NULL != pcRcpt) && (NULL != strstr(pcRcpt, "review=REJECTED:R")) &&
                  (NULL != pstDeliv) && (DM_FALSE == pstDeliv->u.bVal) &&
                  (DM_TRUE == dao__jarr_has_str(pstBlk, "review_rejected")),
              "TC-059-08 rejected review updates receipt to REJECTED:<R> and adds review_rejected");
        dao_json_free(pstDoc);
      }
    }

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"复审通过\"}",
                         acTask1);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 pass review ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask1);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 status after pass review ok");
    {
      dao_json_st *pstDoc = NULL;
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
      {
        const char *pcRcpt = dao_st_jstr(pstDoc, "delivery_receipt");
        const dao_json_st *pstDeliv = dao_json_obj_get(pstDoc, "deliverable");
        CHECK((NULL != pcRcpt) && (NULL != strstr(pcRcpt, "review=R")) &&
                  (NULL == strstr(pcRcpt, "REJECTED:")) && (NULL != pstDeliv) &&
                  (DM_TRUE == pstDeliv->u.bVal),
              "TC-059-08 passing review clears review_rejected and sets review=<R-id>");
        dao_json_free(pstDoc);
      }
    }

    /* ===== TC-059-07: 红区合法 rework_of（且继承 design_artifacts）与 handover=true 放行 ===== */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"e59-rw\",\"subtask\":\"tc07-rw\",\"goal\":\"红区合法返修继承设计\","
        "\"kind\":\"固定\",\"stage\":\"做\",\"transcript\":\"%s\",\"rework_of\":\"%s\"}",
        stRedTr.pcData, acTask1);
    eRc = dao__call(pstCode, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc,
          "TC-059-07 valid rework_of passes in red zone and inherits design_artifacts");
    dao__get_str(stOut.pcData, "task", acTaskFin, sizeof(acTaskFin));
    /* 用该返修任务做两步 backfill(部分) + finish(L3-script) 验证两项 blocker */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"部分\",\"effect\":4,\"result\":\"两步回填部分达成\","
        "\"evidence\":[\"%s\"],\"checklist\":{\"dao-d059\":[1,2,3]}}",
        acTaskFin, stOutFile.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_backfill", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 two-step backfill (部分) ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"tier\":\"L3-script\"}",
        acTaskFin, stOutFile.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 two-step finish (L3-script) ok");
    {
      dao_json_st *pstDoc = NULL;
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
      {
        const dao_json_st *pstDeliv = dao_json_obj_get(pstDoc, "deliverable");
        const dao_json_st *pstBlk = dao_json_obj_get(pstDoc, "delivery_blockers");
        CHECK((NULL != pstDeliv) && (DM_FALSE == pstDeliv->u.bVal) &&
                  (DM_TRUE == dao__jarr_has_str(pstBlk, "l3_script_only")) &&
                  (DM_TRUE == dao__jarr_has_str(pstBlk, "incomplete_achieved")),
              "TC-059-08 L3-script + 部分 both appear in delivery_blockers");
        dao_json_free(pstDoc);
      }
    }

    /* ===== TC-059-05 + TC-059-07: scale=SMALL + brief_design>=12 + 红区 handover=true 放行 ===== */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"e59-sm\",\"subtask\":\"tc05-small\",\"goal\":\"小活加交接放行测试\","
        "\"kind\":\"固定\",\"stage\":\"做\",\"scale\":\"SMALL\","
        "\"brief_design\":\"  \xe8\xbf\x99\xe6\x98\xaf\xe4\xb8\x80\xe4\xb8\xaa\xe8\xb6\x85\xe8\xbf\x87\xe5\x8d\x81\xe4\xba\x8c\xe5\xad\x97\xe7\x9a\x84\xe7\xae\x80\xe8\xa6\x81\xe8\xae\xbe\xe8\xae\xa1  \","
        "\"transcript\":\"%s\",\"handover\":true}",
        stRedTr.pcData);
    eRc = dao__call(pstCode, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc,
          "TC-059-05/07 scale=SMALL + >=12-char brief_design + red handover=true passes");
    dao__get_str(stOut.pcData, "task", acTaskSmall, sizeof(acTaskSmall));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTaskSmall);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr),
          "TC-059-05/07 status shows folded scale/brief_design/handover");
    {
      dao_json_st *pstDoc = NULL;
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
      {
        const dao_json_st *pstHo = dao_json_obj_get(pstDoc, "handover");
        const char *pcScale = dao_st_jstr(pstDoc, "scale");
        CHECK((NULL != pcScale) && (0 == strcmp(pcScale, "small")) &&
                  (NULL != dao_st_jstr(pstDoc, "brief_design")) && (NULL != pstHo) &&
                  (DAO_JSON_BOOL == pstHo->eType) && (DM_TRUE == pstHo->u.bVal),
              "TC-059-05/07 folded status preserves scale=small, brief_design, handover=true");
        dao_json_free(pstDoc);
      }
    }
    /* 放弃该任务并验 abandoned blocker */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"验证放弃阻塞标记\"}", acTaskSmall);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_abandon", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 abandon small task ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTaskSmall);
    CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 status after abandon ok");
    {
      dao_json_st *pstDoc = NULL;
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
      {
        const dao_json_st *pstBlk = dao_json_obj_get(pstDoc, "delivery_blockers");
        CHECK(DM_TRUE == dao__jarr_has_str(pstBlk, "abandoned"),
              "TC-059-08 abandoned task carries abandoned blocker");
        dao_json_free(pstDoc);
      }
    }

    /* 验证 pending_judgment blocker（dao_report_gap 触发挂起） */
    {
      char acPendTask[64];
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"episode\":\"e59-pj\",\"subtask\":\"tc08-pj\",\"goal\":\"验证未裁决阻塞标记\","
          "\"kind\":\"固定\",\"stage\":\"想\"}");
      CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr),
            "TC-059-08 start pending_judgment test task ok");
      dao__get_str(stOut.pcData, "task", acPendTask, sizeof(acPendTask));
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"layer\":\"道\",\"goal\":\"缺少道卡触发挂起\"}",
                           acPendTask);
      CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_report_gap", stArgs.pcData, &stOut, &stErr),
            "TC-059-08 report_gap sets pending state ok");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acPendTask);
      CHECK(DAO_ERR_OK == dao__call(pstCode, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr),
            "TC-059-08 status on pending task ok");
      {
        dao_json_st *pstDoc = NULL;
        if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
        {
          const dao_json_st *pstBlk = dao_json_obj_get(pstDoc, "delivery_blockers");
          CHECK(DM_TRUE == dao__jarr_has_str(pstBlk, "pending_judgment"),
                "TC-059-08 pending task carries pending_judgment blocker");
          dao_json_free(pstDoc);
        }
      }
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"清理挂起测试任务\"}", acPendTask);
      (void)dao__call(pstCode, &stPost, "dao_abandon", stArgs.pcData, &stOut, &stErr);
    }

    dao_ctx_free(pstCode);
  }

  /* ===== TC-059-08 (补充): require_review_stages=["S4"] -> missing_review 仅命中时触发 ===== */
  dao_err_clear(&stErr);
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "rev-flow", &pstRev, &stErr)) &&
            (NULL != pstRev),
        "TC-059-08 open rev-flow ctx ok");
  if (NULL != pstRev)
  {
    char acRevTask[64];
    CHECK(DAO_ERR_OK == dao__call(pstRev, &stPost, "dao_start_task",
                                  "{\"episode\":\"e59-rev\",\"subtask\":\"tc08-rev\","
                                  "\"goal\":\"验证必审阶段missing_review\",\"kind\":\"固定\",\"stage\":\"S4\"}",
                                  &stOut, &stErr),
          "TC-059-08 start rev-flow S4 task ok");
    dao__get_str(stOut.pcData, "task", acRevTask, sizeof(acRevTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"dao-d059\"}", acRevTask);
    (void)dao__call(pstRev, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"quick\":true}",
                         acRevTask, stOutFile.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstRev, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 finish rev-flow S4 task ok");
    {
      dao_json_st *pstDoc = NULL;
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
      {
        const dao_json_st *pstDeliv = dao_json_obj_get(pstDoc, "deliverable");
        const dao_json_st *pstBlk = dao_json_obj_get(pstDoc, "delivery_blockers");
        CHECK((NULL != pstDeliv) && (DM_FALSE == pstDeliv->u.bVal) &&
                  (DM_TRUE == dao__jarr_has_str(pstBlk, "missing_review")),
              "TC-059-08 require_review_stages triggers missing_review before review");
        dao_json_free(pstDoc);
      }
    }
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"必审通过\"}",
                         acRevTask);
    CHECK(DAO_ERR_OK == dao__call(pstRev, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 pass review on rev-flow S4 ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acRevTask);
    CHECK(DAO_ERR_OK == dao__call(pstRev, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr),
          "TC-059-08 status after review pass on rev-flow S4 ok");
    {
      dao_json_st *pstDoc = NULL;
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstDoc, &stErr))
      {
        const dao_json_st *pstDeliv = dao_json_obj_get(pstDoc, "deliverable");
        CHECK((NULL != pstDeliv) && (DM_TRUE == pstDeliv->u.bVal),
              "TC-059-08 passing review clears missing_review -> deliverable=true");
        dao_json_free(pstDoc);
      }
    }
    dao_ctx_free(pstRev);
  }

  /* ===== TC-059-09: ti 默认配置（require_artifacts_stages=[]）进 stage="做" 100% 兼容放行 ===== */
  dao_err_clear(&stErr);
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTi, &stErr)) && (NULL != pstTi),
        "TC-059-09 open ti ctx ok");
  if (NULL != pstTi)
  {
    eRc = dao__call(pstTi, &stPost, "dao_start_task",
                    "{\"episode\":\"e59-ti\",\"subtask\":\"tc09-ti\",\"goal\":\"体层跨流中立兼容\","
                    "\"kind\":\"固定\",\"stage\":\"做\"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc,
          "TC-059-09 ti default config allows stage=做 without design_artifacts");
    dao_ctx_free(pstTi);
  }

  /* ===== TC-059-10: CLI --design-artifact 多次追加 + --handover + --scale + --brief-design 解析 ===== */
  {
    dao_sb_st stBin;
    dao_sb_st stDesB;
    dao_sb_st stDesC;
    dao_sb_st stEqC;

    dao_sb_init(&stBin);
    dao_sb_init(&stDesB);
    dao_sb_init(&stDesC);
    dao_sb_init(&stEqC);
    (void)dao_sb_appendf(&stDesB, "%s/design_b.md", stWorkDir.pcData);
    (void)dao_sb_appendf(&stDesC, "%s/design_c.md", stWorkDir.pcData);
    dao__write_file(stDesB.pcData, "# Design B\nNon-empty spec B.\n");
    dao__write_file(stDesC.pcData, "# Design C\nNon-empty spec C.\n");
    (void)dao_sb_appendf(&stEqC, "--design-artifacts=%s", stDesC.pcData);

    CHECK(DM_TRUE == dao__find_cli_bin(pcSelfBin, &stBin), "TC-059-10 locate dao CLI binary ok");
    if (stBin.uLen > 0u)
    {
      dao_spawn_cfg_st stCfg;
      dao_spawn_res_st stSpawn;
      const char *apcCmd[] = {
          stBin.pcData,
          "--root",
          stRoot.pcData,
          "--flow",
          "code-flow",
          "--role",
          "\xe5\xb2\x97\xe4\xbd\x8d",
          "--name",
          "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7" "cli59",
          "start-task",
          "--episode",
          "e59-cli",
          "--subtask",
          "tc10-cli",
          "--goal",
          "CLI\xe5\xa4\x9a\xe5\x8f\x82\xe6\x95\xb0\xe8\xa7\xa3\xe6\x9e\x90\xe9\xaa\x8c\xe8\xaf\x81",
          "--kind",
          "\xe5\x9b\xba\xe5\xae\x9a",
          "--stage",
          "\xe5\x81\x9a",
          "--design-artifact",
          stDesFile.pcData,
          "--design-artifact",
          stDesB.pcData,
          stEqC.pcData,
          "--handover",
          "--scale",
          "small",
          "--brief-design",
          "123456789012",
          "--compact-count",
          "5",
          NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = stBin.pcData;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "TC-059-10 spawn dao CLI ok");
      CHECK(0 == stSpawn.i64ExitCode, "TC-059-10 CLI start-task exits 0");
      if ((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData))
      {
        dao_json_st *pstDoc = NULL;
        dao_err_clear(&stErr);
        CHECK(DAO_ERR_OK == dao_json_parse(stSpawn.stStdout.pcData, &pstDoc, &stErr),
              "TC-059-10 CLI stdout valid JSON");
        if (NULL != pstDoc)
        {
          const dao_json_st *pstArts = dao_json_obj_get(pstDoc, "design_artifacts");
          const dao_json_st *pstHo = dao_json_obj_get(pstDoc, "handover");
          const char *pcCliTask = dao_st_jstr(pstDoc, "task");
          CHECK((NULL != pstArts) && (DAO_JSON_ARR == pstArts->eType) &&
                    (3u == pstArts->u.stArr.uLen) &&
                    (DM_TRUE == dao__jarr_has_str(pstArts, stDesFile.pcData)) &&
                    (DM_TRUE == dao__jarr_has_str(pstArts, stDesB.pcData)) &&
                    (DM_TRUE == dao__jarr_has_str(pstArts, stDesC.pcData)),
                "TC-059-10 CLI appends --design-artifact / --design-artifacts= into 3-item array");
          const char *pcScale = dao_st_jstr(pstDoc, "scale");
          CHECK((NULL != pcScale) && (0 == strcmp(pcScale, "small")) && (NULL != pstHo) &&
                    (DAO_JSON_BOOL == pstHo->eType) && (DM_TRUE == pstHo->u.bVal),
                "TC-059-10 CLI parses --handover bool and --scale small");
          /* 验证 --brief-design 123456789012 走字符串直通（未被误解析成数字） */
          if ((NULL != pcCliTask) && ('\0' != pcCliTask[0]))
          {
            dao_ctx_st *pstChk = NULL;
            if (DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstChk, &stErr))
            {
              dao_sb_clear(&stArgs);
              (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", pcCliTask);
              if (DAO_ERR_OK ==
                  dao__call(pstChk, &stPost, "dao_status", stArgs.pcData, &stOut, &stErr))
              {
                dao_json_st *pstSt = NULL;
                if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstSt, &stErr))
                {
                  CHECK((NULL != dao_st_jstr(pstSt, "brief_design")) &&
                            (0 == strcmp(dao_st_jstr(pstSt, "brief_design"), "123456789012")),
                        "TC-059-10 CLI numeric-like --brief-design preserved as string");
                  dao_json_free(pstSt);
                }
              }
              dao_ctx_free(pstChk);
            }
          }
          dao_json_free(pstDoc);
        }
      }
      dao_spawn_res_free(&stSpawn);

      /* 验证 MCP tools/list: 工具总数守恒且 dao_start_task 含 scale enum 与新增参数 */
      {
        const char *apcMcp[] = {stBin.pcData, "--root", stRoot.pcData, "--flow", "code-flow",
                                "--role",     "总监",   "--name",      "总监·mcp59", "mcp",
                                "--core-tools-only",    NULL};
        const char *pcReq =
            "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\","
            "\"params\":{\"protocolVersion\":\"2024-11-05\",\"capabilities\":{},"
            "\"clientInfo\":{\"name\":\"qa59\",\"version\":\"1\"}}}\n"
            "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}\n";
        memset(&stCfg, 0, sizeof(stCfg));
        stCfg.pcFile = stBin.pcData;
        stCfg.ppcArgv = apcMcp;
        stCfg.pcStdinData = pcReq;
        stCfg.uStdinLen = strlen(pcReq);
        stCfg.u32TimeoutMs = 5000u;
        CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stSpawn), "TC-059-10 spawn dao mcp ok");
        if ((0 == stSpawn.i64ExitCode) && (NULL != stSpawn.stStdout.pcData))
        {
          const char *pcLine2 = strchr(stSpawn.stStdout.pcData, '\n');
          if ((NULL != pcLine2) && ('\0' != pcLine2[1]))
          {
            dao_json_st *pstResp = NULL;
            dao_err_clear(&stErr);
            if (DAO_ERR_OK == dao_json_parse(pcLine2 + 1, &pstResp, &stErr))
            {
              const dao_json_st *pstRes = dao_json_obj_get(pstResp, "result");
              const dao_json_st *pstTools = dao_json_obj_get(pstRes, "tools");
              size_t uTi = 0u;
              bool_t bFoundStart = DM_FALSE;
              CHECK((NULL != pstTools) && (DAO_JSON_ARR == pstTools->eType) &&
                        (24u == pstTools->u.stArr.uLen),
                    "TC-059-10/DAO-088 MCP core tools count is 24 (+report_gap/resolve_gap)");
              if ((NULL != pstTools) && (DAO_JSON_ARR == pstTools->eType))
              {
                for (uTi = 0u; uTi < pstTools->u.stArr.uLen; uTi++)
                {
                  const dao_json_st *pstT = pstTools->u.stArr.ppstItems[uTi];
                  const char *pcTName = (NULL != pstT) ? dao_st_jstr(pstT, "name") : NULL;
                  if ((NULL != pcTName) && (0 == strcmp(pcTName, "dao_start_task")))
                  {
                    const dao_json_st *pstIn = dao_json_obj_get(pstT, "inputSchema");
                    const dao_json_st *pstProps = dao_json_obj_get(pstIn, "properties");
                    const dao_json_st *pstScale = dao_json_obj_get(pstProps, "scale");
                    const dao_json_st *pstEnum = dao_json_obj_get(pstScale, "enum");
                    bFoundStart = DM_TRUE;
                    CHECK((NULL != dao_json_obj_get(pstProps, "design_artifacts")) &&
                              (NULL != dao_json_obj_get(pstProps, "brief_design")) &&
                              (NULL != dao_json_obj_get(pstProps, "handover")) &&
                              (NULL != dao_json_obj_get(pstProps, "compact_count")) &&
                              (NULL != dao_json_obj_get(pstProps, "work_cwd")),
                          "TC-059-10 MCP dao_start_task exposes all 6 new optional params");
                    CHECK((NULL != pstEnum) && (DAO_JSON_ARR == pstEnum->eType) &&
                              (3u == pstEnum->u.stArr.uLen) &&
                              (DM_TRUE == dao__jarr_has_str(pstEnum, "small")) &&
                              (DM_TRUE == dao__jarr_has_str(pstEnum, "medium")) &&
                              (DM_TRUE == dao__jarr_has_str(pstEnum, "large")),
                          "TC-059-10 MCP dao_start_task scale has enum [small,medium,large]");
                    break;
                  }
                }
              }
              CHECK(DM_TRUE == bFoundStart, "TC-059-10 MCP tools/list includes dao_start_task");
              dao_json_free(pstResp);
            }
          }
        }
        dao_spawn_res_free(&stSpawn);
      }
    }
    dao_sb_free(&stEqC);
    dao_sb_free(&stDesC);
    dao_sb_free(&stDesB);
    dao_sb_free(&stBin);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_actor_free(&stPost);
  dao_actor_free(&stQc);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_sb_free(&stRecDir);
  dao_sb_free(&stRedTr);
  dao_sb_free(&stOutFile);
  dao_sb_free(&stEmptyFile);
  dao_sb_free(&stDesFile);
  dao_sb_free(&stWorkDir);
  dao_sb_free(&stP);
  dao_sb_free(&stRoot);
  return;
}

static void dao__test_dao068_ti_design_gate(void)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stDesFile;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_ctx_st *pstTi = NULL;
  dao_actor_st stPost;
  dao_actor_st stPost2;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stP);
  dao_sb_init(&stDesFile);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao__actor(&stPost, DAO_ROLE_POST, "体·开发-068a", DM_FALSE);
  dao__actor(&stPost2, DAO_ROLE_POST, "体·开发-068b", DM_FALSE);
  dao__tmp_dir("dao068_ti_gate", &stRoot);

  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "[storage]\ngit_commit = false\n\n"
                  "[gate]\nrequire_artifacts_stages = [\"U2\", \"\xe5\x81\x9a\"]\n"
                  "require_review_stages = []\n");
  (void)dao_sb_appendf(&stDesFile, "%s/hld_068.md", stRoot.pcData);
  dao__write_file(stDesFile.pcData, "# HLD DAO-068\nComplete architecture spec.\n");

  dao_err_clear(&stErr);
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTi, &stErr)) && (NULL != pstTi),
        "TC-068-01 open ti ctx ok");
  if (NULL != pstTi)
  {
    /* 1. stage=U2 without design_artifacts -> DAO_ERR_GATE */
    eRc = dao__call(pstTi, &stPost, "dao_start_task",
                    "{\"episode\":\"DAO-068\",\"subtask\":\"u2-no-art\",\"goal\":\"无设计直开U2\","
                    "\"kind\":\"固定\",\"stage\":\"U2\"}",
                    &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "design_artifacts")),
          "TC-068-01 stage=U2 without design_artifacts blocked");

    /* 2. scale=small + whitespace-only / full-width spaces / short brief_design -> DAO_ERR_GATE */
    eRc = dao__call(pstTi, &stPost, "dao_start_task",
                    "{\"episode\":\"DAO-068\",\"subtask\":\"u2-small-ws\","
                    "\"goal\":\"纯空格绕过拦截\",\"kind\":\"固定\",\"stage\":\"U2\","
                    "\"scale\":\"small\",\"brief_design\":\"                \"}",
                    &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "brief_design")),
          "TC-068-01 scale=small ASCII whitespace brief_design blocked");

    eRc = dao__call(pstTi, &stPost, "dao_start_task",
                    "{\"episode\":\"DAO-068\",\"subtask\":\"u2-small-fw\","
                    "\"goal\":\"全角空格绕过拦截\",\"kind\":\"固定\",\"stage\":\"U2\","
                    "\"scale\":\"small\",\"brief_design\":\""
                    "\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80"
                    "\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80"
                    "\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80\"}",
                    &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "brief_design")),
          "TC-068-01 scale=small full-width spaces brief_design blocked");

    eRc = dao__call(pstTi, &stPost, "dao_start_task",
                    "{\"episode\":\"DAO-068\",\"subtask\":\"u2-small-short\","
                    "\"goal\":\"短串拦截\",\"kind\":\"固定\",\"stage\":\"U2\","
                    "\"scale\":\"small\",\"brief_design\":\"   短描述   \"}",
                    &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "brief_design")),
          "TC-068-01 scale=small short brief_design blocked");

    /* 3. stage=U2 with non-empty design_artifacts -> DAO_ERR_OK */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"episode\":\"DAO-068\",\"subtask\":\"u2-with-art\","
                         "\"goal\":\"带详设启动U2\",\"kind\":\"固定\",\"stage\":\"U2\","
                         "\"design_artifacts\":[\"%s\"]}",
                         stDesFile.pcData);
    eRc = dao__call(pstTi, &stPost, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-068-01 stage=U2 with non-empty design_artifacts passes");

    /* 4. scale=small + brief_design (>= 12 non-whitespace UTF-8 chars) -> DAO_ERR_OK */
    eRc = dao__call(pstTi, &stPost2, "dao_start_task",
                    "{\"episode\":\"DAO-068-typo\",\"subtask\":\"u2-small-ok\","
                    "\"goal\":\"极小错别字微调放行\",\"kind\":\"固定\",\"stage\":\"U2\","
                    "\"scale\":\"small\","
                    "\"brief_design\":\"改两处错别字并跑全流check确认零告警\"}",
                    &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-068-01 scale=small with valid brief_design passes");

    dao_ctx_free(pstTi);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_actor_free(&stPost2);
  dao_actor_free(&stPost);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stDesFile);
  dao_sb_free(&stP);
  dao_sb_free(&stRoot);
  return;
}

static bool_t dao__make_symlink(dm_in const char *pcTarget, dm_in const char *pcLink)
{
  dm_fs_st stReq;
  int iRc = 0;

  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_symlink(NULL, &stReq, pcTarget, pcLink, 0, NULL);
  dm_fs_req_cleanup(&stReq);
  return (0 == iRc) ? DM_TRUE : DM_FALSE;
}

static void dao__test_dao073_research_digest_disk_gate(void)
{
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stArt;
  dao_sb_st stLedger;
  dao_sb_st stExtFile;
  dao_sb_st stExtDir;
  dao_sb_st stLibDir;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_ctx_st *pstFlow = NULL;
  dao_ctx_st *pstTi = NULL;
  dao_actor_st stPost;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acTask[128];

  dao_sb_init(&stRoot);
  dao_sb_init(&stP);
  dao_sb_init(&stArt);
  dao_sb_init(&stLedger);
  dao_sb_init(&stExtFile);
  dao_sb_init(&stExtDir);
  dao_sb_init(&stLibDir);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao__actor(&stPost, DAO_ROLE_POST, "实施·073", DM_FALSE);
  dao__tmp_dir("dao073_rd_gate", &stRoot);

  /* 1. 准备基础配置与 3 张测试卡（业务流 G-research-digest、业务流 G-source-verified、体层 G-research-digest） */
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "[storage]\ngit_commit = false\n\n"
                  "[session]\nmin_text_chars = 1\n\n"
                  "[gate]\nstrict_no_waive = []\nrequire_artifacts_stages = []\n"
                  "require_review_stages = []\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/demo-flow/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData, "[session]\nmin_text_chars = 1\n[gate]\nstrict_no_waive = []\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/demo-flow/dao/public/dao-rd-flow.md", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-rd-flow\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe8\xb0\x83\xe7\xa0\x94\xe5\xba\x95\xe7\xa8\xbf\xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1\n"
                  "parent: []\ngates: [G-research-digest]\nuse_when: \xe5\xbc\x80\xe6\x96\xb0\xe6\xb5\x81\n"
                  "not_when: \xe6\x97\xa0\nproblem_types: [\xe8\xb0\x83\xe7\xa0\x94]\n"
                  "preconditions: [p1]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
                  "# \xe8\xb0\x83\xe7\xa0\x94\xe5\xba\x95\xe7\xa8\xbf\xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1\n\n"
                  "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n- [ ] \xe8\x90\xbd\xe7\x9b\x98\xe5\xba\x95\xe7\xa8\xbf\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/demo-flow/dao/public/dao-sv-flow.md", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-sv-flow\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe6\xba\x90\xe6\xa0\xb8\xe9\xaa\x8c\xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1\n"
                  "parent: []\ngates: [G-source-verified]\nuse_when: \xe7\x9f\xad\xe6\x96\x87\xe6\xb6\x88\xe5\x8c\x96\n"
                  "not_when: \xe6\x97\xa0\nproblem_types: [\xe6\xb6\x88\xe5\x8c\x96]\n"
                  "preconditions: [p1]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
                  "# \xe6\xba\x90\xe6\xa0\xb8\xe9\xaa\x8c\xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1\n\n"
                  "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n- [ ] \xe6\xa0\xb8\xe9\xaa\x8c\xe6\x9d\xa5\xe6\xba\x90\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/dao/public/dao-rd-ti.md", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-rd-ti\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe4\xbd\x93\xe5\xb1\x82\xe5\xbc\x80\xe6\x96\xb0\xe6\xb5\x81\xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1\n"
                  "parent: []\ngates: [G-research-digest]\nuse_when: \xe4\xbd\x93\xe5\xb1\x82\xe5\xbc\x80\xe6\x96\xb0\xe6\xb5\x81\n"
                  "not_when: \xe6\x97\xa0\nproblem_types: [\xe8\xb0\x83\xe7\xa0\x94]\n"
                  "preconditions: [p1]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
                  "# \xe4\xbd\x93\xe5\xb1\x82\xe5\xbc\x80\xe6\x96\xb0\xe6\xb5\x81\xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1\n\n"
                  "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n- [ ] \xe8\x90\xbd\xe7\x9b\x98\xe5\xba\x95\xe7\xa8\xbf\n");

  /* 产物与无关 README（场景 4 防冒充） */
  (void)dao_sb_appendf(&stArt, "%s/out073.txt", stRoot.pcData);
  dao__write_file(stArt.pcData, "artifact 073\n");
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/README.md", stRoot.pcData);
  dao__write_file(stP.pcData, "# Unrelated README\nNot a research ledger.\n");
  (void)dao_sb_appendf(&stExtFile, "%s/external_secret.md", stRoot.pcData);
  dao__write_file(stExtFile.pcData, "# Outside file\n");
  (void)dao_sb_appendf(&stExtDir, "%s/external_lib_dir", stRoot.pcData);
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/bootstrap-research.md", stExtDir.pcData);
  dao__write_file(stP.pcData, "# Real file inside external dir\n");
  (void)dao_sb_appendf(&stLibDir, "%s/yong/demo-flow/lib", stRoot.pcData);
  (void)dao_sb_appendf(&stLedger, "%s/yong/demo-flow/lib/bootstrap-research.md", stRoot.pcData);

  /* ===== A. 业务流上下文（demo-flow）：场景 1/2/3/4/5/7/8 ===== */
  dao_err_clear(&stErr);
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "demo-flow", &pstFlow, &stErr)) &&
            (NULL != pstFlow),
        "TC-073 open demo-flow ctx ok");
  if (NULL != pstFlow)
  {
    /* 任务 1：选 dao-rd-flow，测场景 1/2/3/4/5 */
    CHECK(DAO_ERR_OK == dao__call(pstFlow, &stPost, "dao_start_task",
                                  "{\"episode\":\"DAO-073\",\"subtask\":\"rd-flow-1\","
                                  "\"goal\":\"\xe9\xaa\x8c\xe8\xaf\x81G-research-digest\xe7\xa3\x81\xe7\x9b\x98\xe9\x97\xa8\xe7\xa6\x81\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &stOut, &stErr),
          "TC-073 start demo-flow task 1 ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-rd-flow\",\"preconditions\":[1],"
                         "\"reason\":\"rd gate test\",\"expected\":\"pass\"}",
                         acTask);
    CHECK(DAO_ERR_OK == dao__call(pstFlow, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
          "TC-073 select dao-rd-flow ok");

    /* 场景 1：缺 bootstrap-research.md -> GATE_RESEARCH_DIGEST_MISSING */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"done\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-rd-flow\":[1]},"
        "\"gate_evidence\":{\"G-research-digest\":\"yong/demo-flow/lib/bootstrap-research.md 10/10\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "GATE_RESEARCH_DIGEST_MISSING")),
          "TC-073-S1 missing bootstrap-research.md blocked with GATE_RESEARCH_DIGEST_MISSING");

    /* 场景 4：gate_evidence 企图拿 README.md 冒充 -> 仍查 yong/demo-flow/lib/bootstrap-research.md 并拦 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"done\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-rd-flow\":[1]},"
        "\"gate_evidence\":{\"G-research-digest\":\"README.md 10/10 verified\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "GATE_RESEARCH_DIGEST_MISSING")),
          "TC-073-S4 spoofing with README.md still blocked by GATE_RESEARCH_DIGEST_MISSING");

    /* 场景 2：0 字节 / 纯空白 / 仅 UTF-8 BOM / BOM+全角空格 -> GATE_RESEARCH_DIGEST_EMPTY */
    dao__write_file(stLedger.pcData, "");
    eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "GATE_RESEARCH_DIGEST_EMPTY")),
          "TC-073-S2a 0-byte bootstrap-research.md blocked with GATE_RESEARCH_DIGEST_EMPTY");

    dao__write_file(stLedger.pcData, "   \t\r\n  \n");
    eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "GATE_RESEARCH_DIGEST_EMPTY")),
          "TC-073-S2b whitespace-only bootstrap-research.md blocked with GATE_RESEARCH_DIGEST_EMPTY");

    dao__write_file(stLedger.pcData, "\xEF\xBB\xBF");
    eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "GATE_RESEARCH_DIGEST_EMPTY")),
          "TC-073-S2c UTF-8 BOM-only bootstrap-research.md blocked with GATE_RESEARCH_DIGEST_EMPTY");

    dao__write_file(stLedger.pcData, "\xEF\xBB\xBF \xe3\x80\x80\n\t ");
    eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) &&
              (NULL != strstr(stErr.acMessage, "GATE_RESEARCH_DIGEST_EMPTY")),
          "TC-073-S2d BOM + full-width spaces blocked with GATE_RESEARCH_DIGEST_EMPTY");

    /* 场景 3：目标文件或 lib/ 为 symlink -> GATE_RESEARCH_DIGEST_SYMLINK */
    (void)dao_plat_remove_file(stLedger.pcData);
    if (DM_TRUE == dao__make_symlink(stExtFile.pcData, stLedger.pcData))
    {
      eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
      CHECK((DAO_ERR_GATE == eRc) &&
                (NULL != strstr(stErr.acMessage, "GATE_RESEARCH_DIGEST_SYMLINK")),
            "TC-073-S3a symlink bootstrap-research.md blocked with GATE_RESEARCH_DIGEST_SYMLINK");
      (void)dao_plat_remove_file(stLedger.pcData);
    }
    (void)dm_fs_rm_rf(stLibDir.pcData);
    if (DM_TRUE == dao__make_symlink(stExtDir.pcData, stLibDir.pcData))
    {
      eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
      CHECK((DAO_ERR_GATE == eRc) &&
                (NULL != strstr(stErr.acMessage, "GATE_RESEARCH_DIGEST_SYMLINK")),
            "TC-073-S3b symlink lib/ directory blocked with GATE_RESEARCH_DIGEST_SYMLINK");
      (void)dao_plat_remove_file(stLibDir.pcData);
    }

    /* 场景 5：真实非空 bootstrap-research.md（含可选 BOM 前缀 + 实质内容）-> DAO_ERR_OK */
    dao__write_file(stLedger.pcData,
                    "\xEF\xBB\xBF# Demo Flow Research Ledger\nCoverage: 10/10 files read.\n");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"done\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-rd-flow\":[1]},"
        "\"gate_evidence\":{\"G-research-digest\":\"yong/demo-flow/lib/bootstrap-research.md 10/10\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc, "TC-073-S5 real non-empty bootstrap-research.md passes");

    /* 场景 7：无磁盘文件时显式 waive.G-research-digest 放行（不误伤） */
    (void)dao_plat_remove_file(stLedger.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstFlow, &stPost, "dao_start_task",
                                  "{\"episode\":\"DAO-073\",\"subtask\":\"rd-flow-waive\","
                                  "\"goal\":\"\xe9\xaa\x8c\xe8\xaf\x81waive\xe4\xb8\x8d\xe8\xaf\xaf\xe4\xbc\xa4\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &stOut, &stErr),
          "TC-073-S7 start waive task ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-rd-flow\",\"preconditions\":[1],"
                         "\"reason\":\"waive test\",\"expected\":\"pass\"}",
                         acTask);
    (void)dao__call(pstFlow, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"waived\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-rd-flow\":[1]},"
        "\"waive\":{\"G-research-digest\":\"user approved waive for bootstrap test\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc,
          "TC-073-S7 explicit waive.G-research-digest passes without disk file");

    /* 场景 8：G-source-verified 无 bootstrap-research.md 照常放行（零触碰） */
    CHECK(DAO_ERR_OK == dao__call(pstFlow, &stPost, "dao_start_task",
                                  "{\"episode\":\"DAO-073\",\"subtask\":\"sv-flow-untouched\","
                                  "\"goal\":\"\xe9\xaa\x8c\xe8\xaf\x81G-source-verified\xe9\x9b\xb6\xe8\xaf\xaf\xe4\xbc\xa4\","
                                  "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &stOut, &stErr),
          "TC-073-S8 start G-source-verified task ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-sv-flow\",\"preconditions\":[1],"
                         "\"reason\":\"sv test\",\"expected\":\"pass\"}",
                         acTask);
    (void)dao__call(pstFlow, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"short article digested\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-sv-flow\":[1]},"
        "\"gate_evidence\":{\"G-source-verified\":\"README.md:1-20 verified 5/5 lines\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstFlow, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc,
          "TC-073-S8 G-source-verified passes without bootstrap-research.md (untouched)");

    dao_ctx_free(pstFlow);
  }

  /* ===== B. 体层上下文（--flow ti）：场景 6 严格路径提取、防越界/粘连、中文全角标点放行 ===== */
  dao__write_file(stLedger.pcData, "# Demo Flow Research Ledger\nCoverage: 12/12 files read.\n");
  dao_err_clear(&stErr);
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "ti", &pstTi, &stErr)) && (NULL != pstTi),
        "TC-073-S6 open ti ctx ok");
  if (NULL != pstTi)
  {
    static const char *const s_apcBadEv[] = {
        "completed all 10/10 research items without path",
        "../yong/demo-flow/lib/bootstrap-research.md 10/10",
        "foo/yong/demo-flow/lib/bootstrap-research.md 10/10",
        "myong/demo-flow/lib/bootstrap-research.md 10/10",
        "yong/ti/lib/bootstrap-research.md 10/10",
        "yong/demo-flow/lib/bootstrap-research.md.bak 10/10",
        "yong/demo-flow/lib/bootstrap-research.md/extra 10/10"
    };
    size_t uBi = 0u;

    CHECK(DAO_ERR_OK == dao__call(pstTi, &stPost, "dao_start_task",
                                  "{\"episode\":\"DAO-073\",\"subtask\":\"rd-ti-1\","
                                  "\"goal\":\"\xe4\xbd\x93\xe5\xb1\x82G-research-digest\xe8\xb7\xaf\xe5\xbe\x84\xe6\xa0\xa1\xe9\xaa\x8c\","
                                  "\"domain\":\"\xe4\xbd\x93\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &stOut, &stErr),
          "TC-073-S6 start ti task 1 ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-rd-ti\",\"preconditions\":[1],"
                         "\"reason\":\"ti rd test\",\"expected\":\"pass\"}",
                         acTask);
    CHECK(DAO_ERR_OK == dao__call(pstTi, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr),
          "TC-073-S6 select dao-rd-ti ok");

    for (uBi = 0u; uBi < (sizeof(s_apcBadEv) / sizeof(s_apcBadEv[0])); uBi++)
    {
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
          "\"result\":\"done\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
          "\"checklist\":{\"dao-rd-ti\":[1]},"
          "\"gate_evidence\":{\"G-research-digest\":\"%s\"}}",
          acTask, stArt.pcData, stArt.pcData, s_apcBadEv[uBi]);
      eRc = dao__call(pstTi, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
      CHECK((DAO_ERR_GATE == eRc) &&
                (NULL != strstr(stErr.acMessage, "GATE_RESEARCH_DIGEST_MISSING")),
            "TC-073-S6 invalid/traversal/glued ti evidence path blocked");
    }

    /* 紧接中文全角括号（全目覆盖）-> 合法提取并放行 */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"done\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-rd-ti\":[1]},"
        "\"gate_evidence\":{\"G-research-digest\":"
        "\"\xe5\xb7\xb2\xe8\x90\xbd\xe7\x9b\x98 yong/demo-flow/lib/bootstrap-research.md"
        "\xef\xbc\x88\xe5\x85\xa8\xe7\x9b\xae\xe8\xa6\x86\xe7\x9b\x96 12/12\xef\xbc\x89\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstTi, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc,
          "TC-073-S6a ti evidence with full-width parens after .md passes");

    /* 任务 2：紧接中文前字与全角逗号（...md，已核）-> 合法提取并放行 */
    CHECK(DAO_ERR_OK == dao__call(pstTi, &stPost, "dao_start_task",
                                  "{\"episode\":\"DAO-073\",\"subtask\":\"rd-ti-2\","
                                  "\"goal\":\"\xe4\xbd\x93\xe5\xb1\x82\xe5\x85\xa8\xe8\xa7\x92\xe9\x80\x97\xe5\x8f\xb7\xe6\xb5\x8b\xe8\xaf\x95\","
                                  "\"domain\":\"\xe4\xbd\x93\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                                  &stOut, &stErr),
          "TC-073-S6b start ti task 2 ok");
    dao__get_str(stOut.pcData, "task", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-rd-ti\",\"preconditions\":[1],"
                         "\"reason\":\"ti rd comma test\",\"expected\":\"pass\"}",
                         acTask);
    (void)dao__call(pstTi, &stPost, "dao_select", stArgs.pcData, &stOut, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"effect\":5,"
        "\"result\":\"done\",\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],"
        "\"checklist\":{\"dao-rd-ti\":[1]},"
        "\"gate_evidence\":{\"G-research-digest\":"
        "\"\xe5\xb7\xb2\xe8\x90\xbd\xe7\x9b\x98yong/demo-flow/lib/bootstrap-research.md"
        "\xef\xbc\x8c\xe5\xb7\xb2\xe6\xa0\xb8 12/12\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstTi, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK(DAO_ERR_OK == eRc,
          "TC-073-S6b ti evidence adjacent to Chinese chars and full-width comma passes");

    dao_ctx_free(pstTi);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_actor_free(&stPost);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stLibDir);
  dao_sb_free(&stExtDir);
  dao_sb_free(&stExtFile);
  dao_sb_free(&stLedger);
  dao_sb_free(&stArt);
  dao_sb_free(&stP);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * DAO-144 V-06: 纯通用 BF-868 Eval Client 回环测试（POST /api/v1/ai/eval + Bearer + 4 通用字段）
 * ========================================================================== */

typedef struct jh__srv
{
  dm_loop_st stLoop;
  dm_tcp_st stListener;
  dm_async_st stStopAsync;
  dm_thread_t tThread;
  dm_mutex_t tMu;
  dm_cond_t tCond;
  uint16 u16Port;
  bool_t bReady;
  bool_t bFailed;
  bool_t bStopReq;
  int iReqCount;
  char acRespJson[1024];
  char acLastReqLine[128];
  char acLastAuth[160];
  char acLastBody[4096];
} jh__srv_st;

typedef struct jh__conn
{
  dm_tcp_st stTcp;
  dm_write_st stWr;
  jh__srv_st *pstSrv;
  dao_sb_st stRx;
  char *pcTx;
  bool_t bClosing;
} jh__conn_st;

static void jh__close_cb(dm_io dm_handle_st *pstH)
{
  jh__conn_st *pstC = (jh__conn_st *)dm_handle_get_data(pstH);
  if (NULL != pstC)
  {
    dao_sb_free(&pstC->stRx);
    dao_mem_free(pstC->pcTx);
    dao_mem_free(pstC);
  }
}

static void jh__conn_close(dm_io jh__conn_st *pstC)
{
  if ((NULL == pstC) || (DM_TRUE == pstC->bClosing))
  {
    return;
  }
  pstC->bClosing = DM_TRUE;
  dm_close((dm_handle_st *)&pstC->stTcp, jh__close_cb);
}

static void jh__write_cb(dm_io dm_write_st *pstW, dm_in int iSt)
{
  jh__conn_st *pstC = (jh__conn_st *)dm_req_get_data((dm_req_st *)pstW);
  (void)iSt;
  jh__conn_close(pstC);
}

static void jh__alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug, dm_out dm_buf_st *pstB)
{
  size_t uSz = (uSug > 4096u) ? 4096u : ((uSug < 512u) ? 512u : uSug);
  (void)pstH;
  pstB->base = (char *)dao_mem_alloc(uSz, DAO_MEM_TAG_UTIL);
  pstB->len = (NULL != pstB->base) ? (unsigned int)uSz : 0u;
}

static void jh__on_read(dm_io dm_stream_st *pstStr, dm_in ssize_t nRead,
                        dm_in const dm_buf_st *pstBuf)
{
  jh__conn_st *pstC = (jh__conn_st *)dm_handle_get_data((dm_handle_st *)pstStr);
  if (nRead > 0)
  {
    const char *pcHdrEnd = NULL;
    (void)dao_sb_append_n(&pstC->stRx, pstBuf->base, (size_t)nRead);
    pcHdrEnd = (NULL != pstC->stRx.pcData) ? strstr(pstC->stRx.pcData, "\r\n\r\n") : NULL;
    if (NULL != pcHdrEnd)
    {
      size_t uHdrLen = (size_t)(pcHdrEnd - pstC->stRx.pcData) + 4u;
      size_t uNeedBody = 0u;
      const char *pcCl = strstr(pstC->stRx.pcData, "Content-Length:");
      if (NULL != pcCl)
      {
        uNeedBody = (size_t)strtoul(pcCl + 15u, NULL, 10);
      }
      if (pstC->stRx.uLen >= (uHdrLen + uNeedBody))
      {
        jh__srv_st *pstS = pstC->pstSrv;
        char acResp[1536];
        char acRespBody[1024];
        const char *pcLineEnd = strstr(pstC->stRx.pcData, "\r\n");
        const char *pcAuth = strstr(pstC->stRx.pcData, "\r\nAuthorization:");
        dm_mutex_lock(&pstS->tMu);
        pstS->iReqCount++;
        pstS->acLastReqLine[0] = '\0';
        pstS->acLastAuth[0] = '\0';
        pstS->acLastBody[0] = '\0';
        if (NULL != pcLineEnd)
        {
          size_t uL = (size_t)(pcLineEnd - pstC->stRx.pcData);
          if (uL >= sizeof(pstS->acLastReqLine))
          {
            uL = sizeof(pstS->acLastReqLine) - 1u;
          }
          memcpy(pstS->acLastReqLine, pstC->stRx.pcData, uL);
          pstS->acLastReqLine[uL] = '\0';
        }
        if (NULL != pcAuth)
        {
          const char *pcV = pcAuth + 16u;
          const char *pcVe = strstr(pcV, "\r\n");
          while (' ' == *pcV)
          {
            pcV++;
          }
          if (NULL != pcVe)
          {
            size_t uAl = (size_t)(pcVe - pcV);
            if (uAl >= sizeof(pstS->acLastAuth))
            {
              uAl = sizeof(pstS->acLastAuth) - 1u;
            }
            memcpy(pstS->acLastAuth, pcV, uAl);
            pstS->acLastAuth[uAl] = '\0';
          }
        }
        {
          size_t uBl = pstC->stRx.uLen - uHdrLen;
          if (uBl >= sizeof(pstS->acLastBody))
          {
            uBl = sizeof(pstS->acLastBody) - 1u;
          }
          memcpy(pstS->acLastBody, pstC->stRx.pcData + uHdrLen, uBl);
          pstS->acLastBody[uBl] = '\0';
        }
        (void)snprintf(acRespBody, sizeof(acRespBody), "%s", pstS->acRespJson);
        dm_mutex_unlock(&pstS->tMu);

        (void)snprintf(
            acResp, sizeof(acResp),
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
            "Content-Length: %zu\r\n\r\n%s",
            strlen(acRespBody), acRespBody);
        pstC->pcTx = dao_strdup(acResp);
        if (NULL != pstC->pcTx)
        {
          dm_buf_st stOut = dm_buf_init(pstC->pcTx, (unsigned int)strlen(pstC->pcTx));
          dm_req_set_data((dm_req_st *)&pstC->stWr, pstC);
          (void)dm_read_stop(pstStr);
          if (0 != dm_write(&pstC->stWr, pstStr, &stOut, 1u, jh__write_cb))
          {
            jh__conn_close(pstC);
          }
        }
        else
        {
          jh__conn_close(pstC);
        }
      }
    }
  }
  else if (nRead < 0)
  {
    jh__conn_close(pstC);
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
}

static void jh__on_conn(dm_io dm_stream_st *pstSrvStream, dm_in int iSt)
{
  jh__srv_st *pstS = (jh__srv_st *)dm_handle_get_data((dm_handle_st *)pstSrvStream);
  jh__conn_st *pstC = NULL;
  if ((iSt < 0) || (DM_TRUE == pstS->bStopReq))
  {
    return;
  }
  pstC = (jh__conn_st *)dao_mem_calloc(1u, sizeof(*pstC), DAO_MEM_TAG_UTIL);
  pstC->pstSrv = pstS;
  dao_sb_init(&pstC->stRx);
  (void)dm_tcp_init(&pstS->stLoop, &pstC->stTcp);
  dm_handle_set_data((dm_handle_st *)&pstC->stTcp, pstC);
  if (0 != dm_accept(pstSrvStream, (dm_stream_st *)&pstC->stTcp))
  {
    jh__conn_close(pstC);
    return;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stTcp, jh__alloc_cb, jh__on_read);
}

static void jh__stop_cb(dm_io dm_async_st *pstAsync)
{
  jh__srv_st *pstS = (jh__srv_st *)dm_handle_get_data((dm_handle_st *)pstAsync);
  pstS->bStopReq = DM_TRUE;
  dm_close((dm_handle_st *)&pstS->stListener, NULL);
  dm_close((dm_handle_st *)&pstS->stStopAsync, NULL);
}

static void jh__thread(dm_io void *pvArg)
{
  jh__srv_st *pstS = (jh__srv_st *)pvArg;
  struct sockaddr_in stAddr;
  struct sockaddr_in stBound;
  int iLen = (int)sizeof(stBound);

  (void)dm_loop_init(&pstS->stLoop);
  (void)dm_async_init(&pstS->stLoop, &pstS->stStopAsync, jh__stop_cb);
  dm_handle_set_data((dm_handle_st *)&pstS->stStopAsync, pstS);
  (void)dm_tcp_init(&pstS->stLoop, &pstS->stListener);
  dm_handle_set_data((dm_handle_st *)&pstS->stListener, pstS);
  (void)dm_ip4_addr("127.0.0.1", 0, &stAddr);
  if ((0 != dm_tcp_bind(&pstS->stListener, (const struct sockaddr *)&stAddr, 0u)) ||
      (0 != dm_tcp_getsockname(&pstS->stListener, (struct sockaddr *)&stBound, &iLen)) ||
      (0 != dm_listen((dm_stream_st *)&pstS->stListener, 16, jh__on_conn)))
  {
    dm_mutex_lock(&pstS->tMu);
    pstS->bFailed = DM_TRUE;
    dm_cond_broadcast(&pstS->tCond);
    dm_mutex_unlock(&pstS->tMu);
    dm_close((dm_handle_st *)&pstS->stListener, NULL);
    dm_close((dm_handle_st *)&pstS->stStopAsync, NULL);
    (void)dm_run(&pstS->stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&pstS->stLoop);
    return;
  }
  dm_mutex_lock(&pstS->tMu);
  pstS->u16Port = (uint16)ntohs(stBound.sin_port);
  pstS->bReady = DM_TRUE;
  dm_cond_broadcast(&pstS->tCond);
  dm_mutex_unlock(&pstS->tMu);
  (void)dm_run(&pstS->stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&pstS->stLoop);
}

static void dao__test_setenv(dm_in const char *pcK, dm_in const char *pcV)
{
#ifdef _WIN32
  (void)_putenv_s(pcK, (NULL != pcV) ? pcV : "");
#else
  if ((NULL == pcV) || ('\0' == pcV[0]))
  {
    (void)unsetenv(pcK);
  }
  else
  {
    (void)setenv(pcK, pcV, 1);
  }
#endif
}

static void dao__test_dao144_bf868_judge_hook(void)
{
  jh__srv_st stSrv;
  dao_config_st stCfg;
  dao_judge_eval_req_st stReq;
  dao_judge_eval_res_st stRes;
  dao_sv_st stNotices;
  dao_error_st stErr;
  dao_json_st *pstIn = NULL;
  char acUrl[128];
  dao_err_code_et eRc = DAO_ERR_OK;

  memset(&stSrv, 0, sizeof(stSrv));
  (void)dm_mutex_init(&stSrv.tMu);
  (void)dm_cond_init(&stSrv.tCond);
  (void)snprintf(
      stSrv.acRespJson, sizeof(stSrv.acRespJson),
      "{\"ok\":true,\"output\":{\"verdict\":\"PASS\",\"reason_code\":\"OK\","
      "\"explanation\":\"verified live\"},\"error\":\"\",\"audit_id\":\"aud-144-1\","
      "\"elapsed_ms\":18}");
  (void)dm_thread_create(&stSrv.tThread, jh__thread, &stSrv);
  dm_mutex_lock(&stSrv.tMu);
  while ((DM_FALSE == stSrv.bReady) && (DM_FALSE == stSrv.bFailed))
  {
    dm_cond_wait(&stSrv.tCond, &stSrv.tMu);
  }
  dm_mutex_unlock(&stSrv.tMu);
  CHECK(DM_TRUE == stSrv.bReady, "V-06 loopback BF-868 eval server started");

  (void)dao_config_default(&stCfg);
  dao_sv_init(&stNotices);
  pstIn = dao_json_new_obj();
  dao_jset_str(pstIn, "evidence", "real usb device exit=0");
  memset(&stReq, 0, sizeof(stReq));
  stReq.pcPrompt = "Verify evidence is real-device.";
  stReq.pstInput = pstIn;

  /* 1. Default enabled=false + no env -> 0 HTTP requests */
  dao__test_setenv("BOTFLOW_EVAL_URL", "");
  dao__test_setenv("BOTFLOW_EVAL_TOKEN", "");
  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (DAO_JUDGE_DISABLED == stRes.eVerdict) && (0 == stSrv.iReqCount),
        "V-06 default enabled=false makes 0 HTTP calls");

  /* 1b. enabled=false + BOTH BOTFLOW_EVAL_URL & BOTFLOW_EVAL_TOKEN -> auto-activates */
  stCfg.stJudgeHook.bEnabled = DM_FALSE;
  stCfg.stJudgeHook.u32TimeoutMs = 2000u;
  stCfg.stJudgeHook.bFailClosed = DM_FALSE;
  (void)snprintf(acUrl, sizeof(acUrl), "http://127.0.0.1:%u", (unsigned)stSrv.u16Port);
  dao__test_setenv("BOTFLOW_EVAL_URL", acUrl);
  dao__test_setenv("BOTFLOW_EVAL_TOKEN", "bf868-secret-token");
  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (DAO_JUDGE_PASS == stRes.eVerdict) && (1 == stSrv.iReqCount) &&
            (0 == strcmp(stSrv.acLastReqLine, "POST /api/v1/ai/eval HTTP/1.1")) &&
            (0 == strcmp(stSrv.acLastAuth, "Bearer bf868-secret-token")),
        "V-06 enabled=false + BOTFLOW_EVAL_URL+BOTFLOW_EVAL_TOKEN auto-activates generic client");

  /* 2. Enabled + BOTFLOW_EVAL_URL + BOTFLOW_EVAL_TOKEN -> POST /api/v1/ai/eval, Bearer, ONLY 4 generic req fields */
  stCfg.stJudgeHook.bEnabled = DM_TRUE;

  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (DAO_JUDGE_PASS == stRes.eVerdict) &&
            (0 == strcmp(stRes.acAuditId, "aud-144-1")) && (18 == stRes.i64ElapsedMs),
        "V-06 PASS response parsed cleanly with audit_id + elapsed_ms");
  CHECK(0 == strcmp(stSrv.acLastReqLine, "POST /api/v1/ai/eval HTTP/1.1"),
        "V-06 uses POST /api/v1/ai/eval");
  CHECK(0 == strcmp(stSrv.acLastAuth, "Bearer bf868-secret-token"),
        "V-06 sends Authorization: Bearer <BOTFLOW_EVAL_TOKEN>");
  {
    dao_json_st *pstCap = NULL;
    dao_error_st stParseErr;
    dao_err_clear(&stParseErr);
    CHECK((DAO_ERR_OK == dao_json_parse(stSrv.acLastBody, &pstCap, &stParseErr)) &&
              (NULL != pstCap) && (DAO_JSON_OBJ == pstCap->eType) &&
              (4u == pstCap->u.stObj.uLen) && (NULL != dao_json_obj_get(pstCap, "prompt")) &&
              (NULL != dao_json_obj_get(pstCap, "input")) &&
              (NULL != dao_json_obj_get(pstCap, "schema")) &&
              (NULL != dao_json_obj_get(pstCap, "timeout_ms")) &&
              (NULL == dao_json_obj_get(pstCap, "checkpoint")) &&
              (NULL == dao_json_obj_get(pstCap, "task_id")) &&
              (NULL == dao_json_obj_get(pstCap, "episode")) &&
              (NULL == dao_json_obj_get(pstCap, "redlines")),
          "V-06 HTTP request body has ONLY 4 generic fields {prompt,input,schema,timeout_ms} and ZERO dao-private fields");
    dao_json_free(pstCap);
  }

  /* 3. FAIL verdict -> DAO_ERR_GATE */
  dm_mutex_lock(&stSrv.tMu);
  (void)snprintf(
      stSrv.acRespJson, sizeof(stSrv.acRespJson),
      "{\"ok\":true,\"output\":{\"verdict\":\"FAIL\",\"reason_code\":\"UNDECLARED_MOCK\","
      "\"explanation\":\"evidence used mock\"},\"error\":\"\",\"audit_id\":\"aud-144-2\","
      "\"elapsed_ms\":22}");
  dm_mutex_unlock(&stSrv.tMu);
  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK((DAO_ERR_GATE == eRc) && (DAO_JUDGE_FAIL == stRes.eVerdict) &&
            (NULL != strstr(stErr.acMessage, "UNDECLARED_MOCK")),
        "V-06 FAIL verdict returns DAO_ERR_GATE with reason_code");

  /* 4. ABSTAIN verdict: fail_closed=false -> fallback + notice; fail_closed=true -> DAO_ERR_GATE */
  dm_mutex_lock(&stSrv.tMu);
  (void)snprintf(
      stSrv.acRespJson, sizeof(stSrv.acRespJson),
      "{\"ok\":true,\"output\":{\"verdict\":\"ABSTAIN\",\"reason_code\":\"UNCLEAR\","
      "\"explanation\":\"need more logs\"},\"error\":\"\",\"audit_id\":\"aud-144-3\","
      "\"elapsed_ms\":11}");
  dm_mutex_unlock(&stSrv.tMu);
  dao_sv_free(&stNotices);
  dao_sv_init(&stNotices);
  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (DAO_JUDGE_FALLBACK == stRes.eVerdict) &&
            (1u == stNotices.uLen) && (NULL != strstr(stNotices.ppcItems[0], "JUDGE_HOOK_FALLBACK")),
        "V-06 ABSTAIN with fail_closed=false falls back gracefully with JUDGE_HOOK_FALLBACK notice");

  stCfg.stJudgeHook.bFailClosed = DM_TRUE;
  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "V-06 ABSTAIN with fail_closed=true blocks with DAO_ERR_GATE");

  /* 5. ok=false error response (string AND object {code,message}) -> fallback when fail_closed=false */
  stCfg.stJudgeHook.bFailClosed = DM_FALSE;
  dm_mutex_lock(&stSrv.tMu);
  (void)snprintf(stSrv.acRespJson, sizeof(stSrv.acRespJson),
                 "{\"ok\":false,\"output\":null,\"error\":\"provider busy\","
                 "\"audit_id\":\"aud-144-4\",\"elapsed_ms\":5}");
  dm_mutex_unlock(&stSrv.tMu);
  dao_sv_free(&stNotices);
  dao_sv_init(&stNotices);
  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (DAO_JUDGE_FALLBACK == stRes.eVerdict) && (1u == stNotices.uLen) &&
            (NULL != strstr(stNotices.ppcItems[0], "provider busy")),
        "V-06 ok=false string error falls back with JUDGE_HOOK_FALLBACK notice");

  dm_mutex_lock(&stSrv.tMu);
  (void)snprintf(stSrv.acRespJson, sizeof(stSrv.acRespJson),
                 "{\"ok\":false,\"output\":null,"
                 "\"error\":{\"code\":\"RATE_LIMITED\",\"message\":\"quota exceeded\"},"
                 "\"audit_id\":\"aud-144-5\",\"elapsed_ms\":6}");
  dm_mutex_unlock(&stSrv.tMu);
  dao_sv_free(&stNotices);
  dao_sv_init(&stNotices);
  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (DAO_JUDGE_FALLBACK == stRes.eVerdict) && (1u == stNotices.uLen) &&
            (NULL != strstr(stNotices.ppcItems[0], "RATE_LIMITED")) &&
            (NULL != strstr(stNotices.ppcItems[0], "quota exceeded")),
        "V-06 ok=false object error {code,message} parsed cleanly into fallback notice");

  /* 6. Unreachable endpoint -> fallback when fail_closed=false, hard block when fail_closed=true */
  if (DM_TRUE == stSrv.bReady)
  {
    (void)dm_async_send(&stSrv.stStopAsync);
  }
  (void)dm_thread_join(&stSrv.tThread);
  dm_cond_destroy(&stSrv.tCond);
  dm_mutex_destroy(&stSrv.tMu);

  dao_sv_free(&stNotices);
  dao_sv_init(&stNotices);
  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (DAO_JUDGE_FALLBACK == stRes.eVerdict) && (1u == stNotices.uLen),
        "V-06 unreachable endpoint falls back deterministically when fail_closed=false");

  stCfg.stJudgeHook.bFailClosed = DM_TRUE;
  dao_err_clear(&stErr);
  eRc = dao_judge_hook_eval(&stCfg, &stReq, &stRes, &stNotices, &stErr);
  CHECK(DAO_ERR_GATE == eRc, "V-06 unreachable endpoint hard blocks when fail_closed=true");

  dao__test_setenv("BOTFLOW_EVAL_URL", "");
  dao__test_setenv("BOTFLOW_EVAL_TOKEN", "");
  dao_json_free(pstIn);
  dao_sv_free(&stNotices);
  dao_config_free(&stCfg);
}

static void dao__test_dao144_p1_1_e2e_caller_auto_enable(void)
{
  jh__srv_st stSrv;
  dao_sb_st stRoot;
  dao_sb_st stP;
  dao_sb_st stArt;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_actor_st stPost;
  dao_actor_st stQc;
  dao_ctx_st *pstStrict = NULL;
  dao_config_st stCfgCheck;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acUrl[128];
  char acTask[64];

  memset(&stSrv, 0, sizeof(stSrv));
  (void)dm_mutex_init(&stSrv.tMu);
  (void)dm_cond_init(&stSrv.tCond);
  (void)snprintf(
      stSrv.acRespJson, sizeof(stSrv.acRespJson),
      "{\"ok\":true,\"output\":{\"verdict\":\"PASS\",\"reason_code\":\"OK\","
      "\"explanation\":\"verified live\"},\"error\":null,\"audit_id\":\"aud-p1-1\","
      "\"elapsed_ms\":12}");
  (void)dm_thread_create(&stSrv.tThread, jh__thread, &stSrv);
  dm_mutex_lock(&stSrv.tMu);
  while ((DM_FALSE == stSrv.bReady) && (DM_FALSE == stSrv.bFailed))
  {
    dm_cond_wait(&stSrv.tCond, &stSrv.tMu);
  }
  dm_mutex_unlock(&stSrv.tMu);
  CHECK(DM_TRUE == stSrv.bReady, "P1-1 E2E loopback BF-868 server started");

  dao_sb_init(&stRoot);
  dao_sb_init(&stP);
  dao_sb_init(&stArt);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao__actor(&stPost, DAO_ROLE_POST, "实施·p11", DM_FALSE);
  dao__actor(&stQc, DAO_ROLE_QC, "质检·p11", DM_FALSE);
  dao__tmp_dir("dao144_p1_1_e2e", &stRoot);

  /* 默认 config.toml 不开启 [judge_hook].enabled（bEnabled == DM_FALSE） */
  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/ti/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData, "[storage]\ngit_commit = false\n[gate]\nstrict_no_waive = []\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/strict-flow/config.toml", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "[session]\nmin_text_chars = 1\n[gate]\nstrict_no_waive = [\"G-core-path\"]\n");

  dao_sb_clear(&stP);
  (void)dao_sb_appendf(&stP, "%s/yong/strict-flow/dao/public/dao-strict.md", stRoot.pcData);
  dao__write_file(stP.pcData,
                  "---\nid: dao-strict\nlayer: 道\nmode: 创新\ntitle: 严门禁道卡\nparent: []\n"
                  "gates: [G-core-path]\nuse_when: 严格验真\nnot_when: 无\n"
                  "problem_types: [验真]\npreconditions: [p1]\nlifecycle: 在用\nversion: 1\n---\n"
                  "# 严门禁道卡\n\n## 执行清单\n- [ ] 实机验证\n");

  (void)dao_sb_appendf(&stArt, "%s/out_p11.txt", stRoot.pcData);
  dao__write_file(stArt.pcData, "artifact p11\n");

  dao_err_clear(&stErr);
  memset(&stCfgCheck, 0, sizeof(stCfgCheck));
  CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "strict-flow", &stCfgCheck, &stErr),
        "P1-1 E2E load strict-flow config ok");
  CHECK((DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "strict-flow", &pstStrict, &stErr)) &&
            (NULL != pstStrict),
        "P1-1 E2E open strict-flow ctx ok");
  if (NULL != pstStrict)
  {
    CHECK(DM_FALSE == stCfgCheck.stJudgeHook.bEnabled,
          "P1-1 E2E config default stJudgeHook.bEnabled is DM_FALSE");

    /* (b1) Both env unset -> finish + review make 0 HTTP calls */
    dao__test_setenv("BOTFLOW_EVAL_URL", "");
    dao__test_setenv("BOTFLOW_EVAL_TOKEN", "");
    CHECK(DM_FALSE == dao_judge_hook_is_active(&stCfgCheck),
          "P1-1 is_active false when enabled=false and both envs unset");
    dao__test_dao058_start_strict_task(pstStrict, &stPost, "p11_unset", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"real device ok\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
        "\"tier\":\"L3-live\",\"doubles\":\"none\","
        "\"gate_evidence\":{\"G-core-path\":\"real usb device exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "P1-1 (b1) finish ok with unset envs");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stQc, "dao_trace", stArgs.pcData, &stOut, &stErr),
          "P1-1 (b1) trace ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"verified 0 leaks\"}",
                         acTask);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "P1-1 (b1) review ok with unset envs");
    CHECK(0 == stSrv.iReqCount, "P1-1 (b1) unset envs -> 0 HTTP calls across finish + review");

    /* (b2) Only BOTFLOW_EVAL_URL set (token unset) -> finish + review make 0 HTTP calls */
    (void)snprintf(acUrl, sizeof(acUrl), "http://127.0.0.1:%u", (unsigned)stSrv.u16Port);
    dao__test_setenv("BOTFLOW_EVAL_URL", acUrl);
    dao__test_setenv("BOTFLOW_EVAL_TOKEN", "");
    CHECK(DM_FALSE == dao_judge_hook_is_active(&stCfgCheck),
          "P1-1 is_active false when only BOTFLOW_EVAL_URL is set");
    dao__test_dao058_start_strict_task(pstStrict, &stPost, "p11_one_env", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"real device ok\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
        "\"tier\":\"L3-live\",\"doubles\":\"none\","
        "\"gate_evidence\":{\"G-core-path\":\"real usb device exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "P1-1 (b2) finish ok with URL-only env");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stQc, "dao_trace", stArgs.pcData, &stOut, &stErr),
          "P1-1 (b2) trace ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"verified 0 leaks\"}",
                         acTask);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "P1-1 (b2) review ok with URL-only env");
    CHECK(0 == stSrv.iReqCount, "P1-1 (b2) URL-only env -> 0 HTTP calls across finish + review");

    /* (a) BOTH BOTFLOW_EVAL_URL & BOTFLOW_EVAL_TOKEN set while bEnabled=false -> real POST hit in BOTH finish & review */
    dao__test_setenv("BOTFLOW_EVAL_URL", acUrl);
    dao__test_setenv("BOTFLOW_EVAL_TOKEN", "bf868-e2e-token");
    CHECK(DM_TRUE == dao_judge_hook_is_active(&stCfgCheck),
          "P1-1 is_active true when enabled=false and both BOTFLOW_EVAL_* envs set");
    dao__test_dao058_start_strict_task(pstStrict, &stPost, "p11_both_env", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"real device ok\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
        "\"tier\":\"L3-live\",\"doubles\":\"none\","
        "\"gate_evidence\":{\"G-core-path\":\"real usb device exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "P1-1 (a) dao_finish PASS with env auto-enable");
    CHECK((1 == stSrv.iReqCount) &&
              (0 == strcmp(stSrv.acLastReqLine, "POST /api/v1/ai/eval HTTP/1.1")) &&
              (0 == strcmp(stSrv.acLastAuth, "Bearer bf868-e2e-token")),
          "P1-1 (a) dao_finish hit real POST /api/v1/ai/eval with bEnabled=false");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stQc, "dao_trace", stArgs.pcData, &stOut, &stErr),
          "P1-1 (a) trace ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"verified 0 leaks\"}",
                         acTask);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr),
          "P1-1 (a) dao_review PASS with env auto-enable");
    CHECK((2 == stSrv.iReqCount) &&
              (0 == strcmp(stSrv.acLastReqLine, "POST /api/v1/ai/eval HTTP/1.1")) &&
              (0 == strcmp(stSrv.acLastAuth, "Bearer bf868-e2e-token")),
          "P1-1 (a) dao_review hit real POST /api/v1/ai/eval with bEnabled=false");

    /* (a2) Verify FAIL verdict from eval server actually blocks BOTH finish and review when bEnabled=false */
    dm_mutex_lock(&stSrv.tMu);
    (void)snprintf(
        stSrv.acRespJson, sizeof(stSrv.acRespJson),
        "{\"ok\":true,\"output\":{\"verdict\":\"FAIL\",\"reason_code\":\"UNDECLARED_MOCK\","
        "\"explanation\":\"mock detected\"},\"error\":null,\"audit_id\":\"aud-p1-1-f\","
        "\"elapsed_ms\":9}");
    dm_mutex_unlock(&stSrv.tMu);
    dao__test_dao058_start_strict_task(pstStrict, &stPost, "p11_fail_gate", acTask, sizeof(acTask));
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"achieved\":\"达到\",\"effect\":5,\"result\":\"real device ok\","
        "\"outputs\":[\"%s\"],\"evidence\":[\"%s\"],\"checklist\":{\"dao-strict\":[1]},"
        "\"tier\":\"L3-live\",\"doubles\":\"none\","
        "\"gate_evidence\":{\"G-core-path\":\"real usb device exit=0\"}}",
        acTask, stArt.pcData, stArt.pcData);
    eRc = dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (3 == stSrv.iReqCount),
          "P1-1 (a2) dao_finish enforces FAIL verdict from env auto-enabled eval server");

    dm_mutex_lock(&stSrv.tMu);
    (void)snprintf(
        stSrv.acRespJson, sizeof(stSrv.acRespJson),
        "{\"ok\":true,\"output\":{\"verdict\":\"PASS\",\"reason_code\":\"OK\","
        "\"explanation\":\"ok\"},\"error\":null,\"audit_id\":\"aud-p1-1-p\",\"elapsed_ms\":8}");
    dm_mutex_unlock(&stSrv.tMu);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stPost, "dao_finish", stArgs.pcData, &stOut, &stErr),
          "P1-1 (a2) dao_finish passes once eval server returns PASS");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acTask);
    CHECK(DAO_ERR_OK == dao__call(pstStrict, &stQc, "dao_trace", stArgs.pcData, &stOut, &stErr),
          "P1-1 (a2) trace ok");
    dm_mutex_lock(&stSrv.tMu);
    (void)snprintf(
        stSrv.acRespJson, sizeof(stSrv.acRespJson),
        "{\"ok\":true,\"output\":{\"verdict\":\"FAIL\",\"reason_code\":\"BOTTOM_LINE_DOWNGRADE\","
        "\"explanation\":\"severity 0 passed\"},\"error\":null,\"audit_id\":\"aud-p1-1-rf\","
        "\"elapsed_ms\":10}");
    dm_mutex_unlock(&stSrv.tMu);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"note\":\"minor crash ok\"}",
                         acTask);
    eRc = dao__call(pstStrict, &stQc, "dao_review", stArgs.pcData, &stOut, &stErr);
    CHECK((DAO_ERR_GATE == eRc) && (5 == stSrv.iReqCount),
          "P1-1 (a2) dao_review enforces FAIL verdict from env auto-enabled eval server");

    dao_ctx_free(pstStrict);
  }

  dao_config_free(&stCfgCheck);
  dao__test_setenv("BOTFLOW_EVAL_URL", "");
  dao__test_setenv("BOTFLOW_EVAL_TOKEN", "");
  if (DM_TRUE == stSrv.bReady)
  {
    (void)dm_async_send(&stSrv.stStopAsync);
  }
  (void)dm_thread_join(&stSrv.tThread);
  dm_cond_destroy(&stSrv.tCond);
  dm_mutex_destroy(&stSrv.tMu);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_actor_free(&stQc);
  dao_actor_free(&stPost);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stArt);
  dao_sb_free(&stP);
  dao_sb_free(&stRoot);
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

int main(int argc, char **argv)
{
  dao_sb_st stRoot;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_mem_init();
  dao__unset_probe_env();
  dao__tmp_dir("dao_attr_gates", &stRoot);
  dao__setup_repo(stRoot.pcData);

  dao__test_attribution_engine(stRoot.pcData);

  eRc = dao_ctx_open(stRoot.pcData, "test-flow", &pstCtx, &stErr);
  CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "open fixture ctx succeeds");
  if (NULL != pstCtx)
  {
    dao__test_grey_zone_and_review_judge(pstCtx, stRoot.pcData);
    dao__test_nocard_four_gates_and_skip_hist(pstCtx, stRoot.pcData);
    dao__test_p1_gates(pstCtx, stRoot.pcData);
    dao__test_v021_strict_no_waive(pstCtx, stRoot.pcData);
    dao_ctx_free(pstCtx);
  }
  dao__test_v021_flow_strict_gate_isolation();
  dao__test_dao052_lock3_hard_gates();
  dao__test_dao054_finish_coverage_tier_loopback();
  dao__test_dao058_l3_script_vs_live();
  dao__test_dao059_three_hard_locks((argc > 0) ? argv[0] : "test_dao_attr_gates");
  dao__test_dao068_ti_design_gate();
  dao__test_dao073_research_digest_disk_gate();
  dao__test_dao144_bf868_judge_hook();
  dao__test_dao144_p1_1_e2e_caller_auto_enable();

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  dao__check_slub_zero_leak();
  (void)printf("test_dao_attr_gates: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
