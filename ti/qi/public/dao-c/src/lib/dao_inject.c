/**
 ******************************************************************************
 * @file    dao_inject.c
 * @author  dao
 * @version 0.2.1
 * @brief   AGENTS.md / CLAUDE.md 声明式托管块幂等注入与检查（共识 #19）。
 *
 * 严格使用 <!-- dao:begin version="0.2.1" --> ... <!-- dao:end --> 标记块，
 * 新建 / 追加 / 幂等原地替换；保留用户块外全部正文零改动；标记不配对直接报错拒写；
 * 同目录临时文件原子替换（dm_fs_write_atomic）。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <stdio.h>  /* snprintf */
#include <string.h> /* memcmp / memset / strcmp / strlen / strstr */

#define DAO_INJECT_BEGIN_PREFIX "<!-- dao:begin"
#define DAO_INJECT_END_MARKER "<!-- dao:end -->"

/* 与 ti/skill/dao/agents_inject_template.md 逐字对齐（无末尾换行，落盘时按场景补齐） */
static const char s_acDaoInjectBlock[] =
    "<!-- dao:begin version=\"0.2.1\" -->\n"
    "## dao 协作与稳态执行约束（由 dao 自动注入，请勿手工改此标记块内文字）\n"
    "\n"
    "1. **冷启先找入口，真实引擎强绑定**\n"
    "   - **按 `dao` 规范/规则执行 === 必启真实 `dao` CLI/MCP 引擎**：凡实质设计、编码、返修、测试或审计，须真实跑通 `dao start-task → select-chain`（或 `search+view+select`）`→ finish`（核 `deliverable=true` 回显 `delivery_receipt`）`→` 独立 `dao trace + review`；仅口头读 `.md` 或自写进度表属无效纸面绕引擎；**纯只读问答与巡检严禁开假任务**。\n"
    "   - 进场先读 `ti/skill/dao/SKILL.md` 与 `ti/shi/public/shi-ti-lead.md`，按 `active_harness` 挂宿主适配包，禁凭记忆猜流程；先辨「改框架」或「干业务」再挂对应流与配置包；复杂需求自动建持久化项目白板去重归位共识。\n"
    "2. **干活守规矩，按体量不乱折腾**\n"
    "   - **阴类规矩**按流程写死的卡号与顺序照做，核心检查关口严禁擅自跳过；**阳类环节**带着具体目的去 `dao` 库查本岗位过滤后的最新高分卡。\n"
    "   - 按小活 / 中型 / 大项目客观体量匹配三档阵型；并发默认 ≤ 5 个（事件看板跨波与弹性分身可至 ≤ 7，单机重构建 ≤ 2，4 类 N=1 串行兜底，详 `fa-ti-orchestrate`）；大项目启用独立串联集成岗把碎片拼成整体。\n"
    "   - **防 0 审计与反乱审铁律**：凡实质代码、规则、设计或内容交付无论大中小活均**严禁 0 审计裸奔**；小活走前置三合一轻量审 + 完工独立审，仅 3 类零行为变更免审；草稿/原型半截/开发中途禁乱审、P2 放行、禁翻盘已拍板方向与审美（详 `shu-ti-blind-review`）。\n"
    "3. **防失忆、禁造假与单 Bot 动态换班**\n"
    "   - 没真跑实测绝不宣称通过、禁编造输出；凡宣称界面或实物状态必直接实证（严禁拿进程/服务/注册表冒充界面可见），涉 GUI/托盘/交互实机测试必含模拟真人操作与看屏/控件树直证，多步批量 GUI 优先走 `cua_batch_runner.py` 批跑串完并拼 Contact Sheet 核验（详 `shi-ti-base-common`）；**交付前主控必亲自实查用户视角可见可用**（详 `shu-ti-handoff`）；高频验收术语与禁私拆二期严守 `shu-ti-handoff`，交账走一步 `dao finish`，刚压缩先核 `STATE.md`。\n"
    "   - **同模型换 0 压缩新会话与 S2 防僵死由薄主控/工头自主动态调度**：两块水位表（实时 `70%` 仅落盘不换人；累计压缩 0–2 绿/3–4 黄/≥5 红，1M 波次收口可轻装热切、**同单返修禁切**）按写权落盘后轮末热切（一线只写交接单禁改 `STATE.md`、原身份不退 `roster.json`；薄主控写穿 `STATE.md`，详 `shu-ti-wave-foreman`/`shu-ti-handoff`）；事件驱动派活休眠、废除高频定时轮询，仅超 `15m`/无人值守保留单次粗保险丝（详 `shi-ti-harness-default`）。\n"
    "   - **停工报用户拍板唯二红线**：① 同卡点连换 ≥ 2 次未攻克（熔断）；② 模型能力不足需换模型（附 `dao model-stats`，**严禁 AI 私自切模型**）。\n"
    "4. **框架加锁保护与权限红线**\n"
    "   - **加锁防乱改**：当框架处于加锁状态（`dao lock` / `locked = true`）时，**不仅禁止调用写卡工具，也严禁使用任何文件编辑工具或命令直接改写框架目录里的规则卡、源码与配置**；日常查卡干活不受影响，加锁期框架/通用缺口统一走 `dao report-gap` 上报（仅项目私有包走 `dao draft`）。\n"
    "   - **先审后批、拍板不写盘**：改卡必须先审后批，涉及框架自身、合并删卡、新建结构或大规矩中重改动必须报用户拍板；拍板后才放行落盘。\n"
    "   - 未经明确授权绝不推送远端仓库、不修改网络设置、不向开源导出泄露任何内部或私有信息。\n"
    "5. **双通道汇报（对人说人话、AI 间电报体）**\n"
    "   - **面向人类**全程中文大白话、结论先行；把具体功能、抓到的真坑和根因讲清楚，绝不堆一大坨长段落、文件路径或加密黑话刷屏；需拍板给 `A（推荐）/ B / C`。**AI 间内部协作**（派单/交卷/交接单）禁英文教学/纠错块与客套，一律用高密度电报体英文（Telegraphic English + `key=val`/`file:line`）。\n"
    "   - **开工双联进度表与防黑盒**：多步任务开工/切阶段抬头必带当前阶段与本步/总剩余预计耗时；`≥ 3` 步开工附**表 A（按本流原生阶段逐行展开、严禁合行、格内用 `1. 2. 3.` 编号写清动作与固定审计位，豁免行原位标「免（原因）」禁删行）**，阶段内含 `≥ 2` 波次或并行切片时紧随附**表 B（波次互斥白名单、依赖与收口审位，格内同样编号）**；仅开工与跨大阶段晒表不刷屏，超原预计耗时或收到中间态时补 1 句最新位置与修正预计，状态用纯中文词零 emoji。\n"
    "<!-- dao:end -->";

static dao_err_code_et dao__inject_ensure_parent(dm_in const char *pcTarget,
                                                 dm_out dao_error_st *pstErr)
{
  const char *pcSl = dao_path_last_sep(pcTarget);
  dao_sb_st stDir;
  int iRc = DM_OK;

  if ((NULL == pcSl) || (pcSl == pcTarget))
  {
    return DAO_ERR_OK;
  }
  dao_sb_init(&stDir);
  (void)dao_sb_append_n(&stDir, pcTarget, (size_t)(pcSl - pcTarget));
  iRc = dm_fs_mkdir_p(stDir.pcData, 0755);
  dao_sb_free(&stDir);
  if (DM_OK != iRc)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to create parent dir for %s", pcTarget);
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_inject_agents(dm_in const char *pcTargetPath, dm_in bool_t bCheckOnly,
                                  dm_out dao_inject_res_st *pstRes, dm_out dao_error_st *pstErr)
{
  const char *pcTarget =
      ((NULL != pcTargetPath) && ('\0' != pcTargetPath[0])) ? pcTargetPath : "AGENTS.md";
  size_t uBlockLen = sizeof(s_acDaoInjectBlock) - 1u;
  dao_sb_st stOut;
  char *pcOld = NULL;
  size_t uOldLen = 0u;
  const char *pcBegin = NULL;
  const char *pcEnd = NULL;
  const char *pcSecondBegin = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL != pstRes)
  {
    memset(pstRes, 0, sizeof(*pstRes));
    (void)snprintf(pstRes->acTarget, sizeof(pstRes->acTarget), "%s", pcTarget);
  }
  dao_sb_init(&stOut);

  if (DM_FALSE == dao_plat_path_exists(pcTarget))
  {
    if (DM_TRUE == bCheckOnly)
    {
      if (NULL != pstRes)
      {
        (void)snprintf(pstRes->acAction, sizeof(pstRes->acAction), "missing");
        pstRes->bUpToDate = DM_FALSE;
      }
      dao_sb_free(&stOut);
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "target file does not exist: %s", pcTarget);
    }
    eRc = dao__inject_ensure_parent(pcTarget, pstErr);
    if (DAO_ERR_OK == eRc)
    {
      (void)dao_sb_append_n(&stOut, s_acDaoInjectBlock, uBlockLen);
      (void)dao_sb_append_ch(&stOut, '\n');
      if (DM_OK != dm_fs_write_atomic(pcTarget, stOut.pcData, stOut.uLen, 0644))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to write %s", pcTarget);
      }
      else if (NULL != pstRes)
      {
        (void)snprintf(pstRes->acAction, sizeof(pstRes->acAction), "created");
        pstRes->bUpToDate = DM_TRUE;
      }
    }
    dao_sb_free(&stOut);
    return eRc;
  }

  if (DM_OK != dm_fs_read_file(pcTarget, 0u, &pcOld, &uOldLen))
  {
    dao_sb_free(&stOut);
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to read %s", pcTarget);
  }

  pcBegin = strstr(pcOld, DAO_INJECT_BEGIN_PREFIX);
  pcEnd = strstr(pcOld, DAO_INJECT_END_MARKER);

  if ((NULL != pcBegin) != (NULL != pcEnd))
  {
    dm_free(pcOld);
    dao_sb_free(&stOut);
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "unmatched dao marker in %s (must have both dao:begin and dao:end)",
                       pcTarget);
  }
  if (NULL != pcBegin)
  {
    const char *pcBeginClose = strstr(pcBegin, "-->");
    pcSecondBegin = strstr(pcBegin + strlen(DAO_INJECT_BEGIN_PREFIX), DAO_INJECT_BEGIN_PREFIX);
    if ((NULL == pcBeginClose) || (pcEnd < pcBeginClose) || (NULL != pcSecondBegin))
    {
      dm_free(pcOld);
      dao_sb_free(&stOut);
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "malformed or duplicated dao marker block in %s", pcTarget);
    }
    {
      const char *pcAfterEnd = pcEnd + strlen(DAO_INJECT_END_MARKER);
      size_t uSliceLen = (size_t)(pcAfterEnd - pcBegin);
      if ((uSliceLen == uBlockLen) && (0 == memcmp(pcBegin, s_acDaoInjectBlock, uBlockLen)))
      {
        if (NULL != pstRes)
        {
          (void)snprintf(pstRes->acAction, sizeof(pstRes->acAction), "unchanged");
          pstRes->bUpToDate = DM_TRUE;
        }
        dm_free(pcOld);
        dao_sb_free(&stOut);
        return DAO_ERR_OK;
      }
      if (DM_TRUE == bCheckOnly)
      {
        if (NULL != pstRes)
        {
          (void)snprintf(pstRes->acAction, sizeof(pstRes->acAction), "outdated");
          pstRes->bUpToDate = DM_FALSE;
        }
        dm_free(pcOld);
        dao_sb_free(&stOut);
        return dao_err_set(pstErr, DAO_ERR_GATE, "dao marker block in %s is outdated", pcTarget);
      }
      (void)dao_sb_append_n(&stOut, pcOld, (size_t)(pcBegin - pcOld));
      (void)dao_sb_append_n(&stOut, s_acDaoInjectBlock, uBlockLen);
      (void)dao_sb_append_n(&stOut, pcAfterEnd, uOldLen - (size_t)(pcAfterEnd - pcOld));
      if (DM_OK != dm_fs_write_atomic(pcTarget, stOut.pcData, stOut.uLen, 0644))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to update %s", pcTarget);
      }
      else if (NULL != pstRes)
      {
        (void)snprintf(pstRes->acAction, sizeof(pstRes->acAction), "updated");
        pstRes->bUpToDate = DM_TRUE;
      }
    }
  }
  else
  {
    if (DM_TRUE == bCheckOnly)
    {
      if (NULL != pstRes)
      {
        (void)snprintf(pstRes->acAction, sizeof(pstRes->acAction), "outdated");
        pstRes->bUpToDate = DM_FALSE;
      }
      dm_free(pcOld);
      dao_sb_free(&stOut);
      return dao_err_set(pstErr, DAO_ERR_GATE, "dao marker block missing in %s", pcTarget);
    }
    (void)dao_sb_append_n(&stOut, pcOld, uOldLen);
    if (uOldLen > 0u)
    {
      if ('\n' != pcOld[uOldLen - 1u])
      {
        (void)dao_sb_append_ch(&stOut, '\n');
      }
      (void)dao_sb_append_ch(&stOut, '\n');
    }
    (void)dao_sb_append_n(&stOut, s_acDaoInjectBlock, uBlockLen);
    (void)dao_sb_append_ch(&stOut, '\n');
    if (DM_OK != dm_fs_write_atomic(pcTarget, stOut.pcData, stOut.uLen, 0644))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to append %s", pcTarget);
    }
    else if (NULL != pstRes)
    {
      (void)snprintf(pstRes->acAction, sizeof(pstRes->acAction), "appended");
      pstRes->bUpToDate = DM_TRUE;
    }
  }

  dm_free(pcOld);
  dao_sb_free(&stOut);
  return eRc;
}
