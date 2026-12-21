/**
 ******************************************************************************
 * @file    dao_init_flow.c
 * @author  dao
 * @version 0.2.0
 * @brief   确定性业务流脚手架生成器（dao init-flow，基于 DM dm_fs_mkdir_p / dm_fs_write_atomic）。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <string.h> /* memcmp / memset / strcmp / strlen */

#define DAO__FLOW_NAME_MAX 63u

static bool_t dao__is_flow_first_ch(dm_in unsigned char u8Ch)
{
  return (((u8Ch >= (unsigned char)'a') && (u8Ch <= (unsigned char)'z')) ||
          ((u8Ch >= (unsigned char)'0') && (u8Ch <= (unsigned char)'9')))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_flow_body_ch(dm_in unsigned char u8Ch)
{
  return ((DM_TRUE == dao__is_flow_first_ch(u8Ch)) || ((unsigned char)'_' == u8Ch) ||
          ((unsigned char)'-' == u8Ch))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_ascii_space(dm_in unsigned char u8Ch)
{
  return ((' ' == u8Ch) || ('\t' == u8Ch) || ('\r' == u8Ch) || ('\n' == u8Ch)) ? DM_TRUE
                                                                                : DM_FALSE;
}

bool_t dao_init_flow_name_valid(dm_in const char *pcFlow)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcFlow) || ('\0' == pcFlow[0]))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcFlow);
  if ((0u == uLen) || (uLen > DAO__FLOW_NAME_MAX))
  {
    return DM_FALSE;
  }
  if (DM_FALSE == dao__is_flow_first_ch((unsigned char)pcFlow[0]))
  {
    return DM_FALSE;
  }
  for (uIdx = 1u; uIdx < uLen; uIdx++)
  {
    if (DM_FALSE == dao__is_flow_body_ch((unsigned char)pcFlow[uIdx]))
    {
      return DM_FALSE;
    }
  }
  if ((0 == strcmp(pcFlow, "ti")) || (0 == strcmp(pcFlow, "yong")))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

void dao_init_flow_res_free(dm_io dao_init_flow_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  dao_mem_free(pstRes->pcFlow);
  dao_mem_free(pstRes->pcFlowPath);
  dao_sv_free(&pstRes->stDirsCreated);
  dao_sv_free(&pstRes->stFilesWritten);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

/* ==========================================================================
 * 安全转义与角色/标题规范化辅助
 * ========================================================================== */

static dao_err_code_et dao__append_quoted_escaped(dm_io dao_sb_st *pstSb, dm_in const char *pcStr)
{
  const unsigned char *pu8Cur = (const unsigned char *)((NULL != pcStr) ? pcStr : "");
  dao_err_code_et eRc = dao_sb_append_ch(pstSb, '"');

  while ((DAO_ERR_OK == eRc) && (0u != *pu8Cur))
  {
    unsigned char u8Ch = *pu8Cur++;
    switch (u8Ch)
    {
    case '\\':
      eRc = dao_sb_append(pstSb, "\\\\");
      break;
    case '"':
      eRc = dao_sb_append(pstSb, "\\\"");
      break;
    case '\b':
      eRc = dao_sb_append(pstSb, "\\b");
      break;
    case '\f':
      eRc = dao_sb_append(pstSb, "\\f");
      break;
    case '\n':
      eRc = dao_sb_append(pstSb, "\\n");
      break;
    case '\r':
      eRc = dao_sb_append(pstSb, "\\r");
      break;
    case '\t':
      eRc = dao_sb_append(pstSb, "\\t");
      break;
    default:
      if ((u8Ch < 0x20u) || (0x7Fu == u8Ch))
      {
        eRc = dao_sb_appendf(pstSb, "\\u%04x", (unsigned)u8Ch);
      }
      else
      {
        eRc = dao_sb_append_ch(pstSb, (char)u8Ch);
      }
      break;
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_append_ch(pstSb, '"');
  }
  return eRc;
}

static dao_err_code_et dao__append_single_line(dm_io dao_sb_st *pstSb, dm_in const char *pcStr)
{
  const unsigned char *pu8Cur = (const unsigned char *)((NULL != pcStr) ? pcStr : "");
  dao_err_code_et eRc = DAO_ERR_OK;

  while ((DAO_ERR_OK == eRc) && (0u != *pu8Cur))
  {
    unsigned char u8Ch = *pu8Cur++;
    if ((u8Ch < 0x20u) || (0x7Fu == u8Ch))
    {
      eRc = dao_sb_append_ch(pstSb, ' ');
    }
    else
    {
      eRc = dao_sb_append_ch(pstSb, (char)u8Ch);
    }
  }
  return eRc;
}

static dao_err_code_et dao__append_md_cell(dm_io dao_sb_st *pstSb, dm_in const char *pcStr)
{
  const unsigned char *pu8Cur = (const unsigned char *)((NULL != pcStr) ? pcStr : "");
  dao_err_code_et eRc = DAO_ERR_OK;

  while ((DAO_ERR_OK == eRc) && (0u != *pu8Cur))
  {
    unsigned char u8Ch = *pu8Cur++;
    if ((u8Ch < 0x20u) || (0x7Fu == u8Ch))
    {
      eRc = dao_sb_append_ch(pstSb, ' ');
    }
    else if (('|' == u8Ch) || ('\\' == u8Ch) || ('`' == u8Ch))
    {
      eRc = dao_sb_append_ch(pstSb, '\\');
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao_sb_append_ch(pstSb, (char)u8Ch);
      }
    }
    else
    {
      eRc = dao_sb_append_ch(pstSb, (char)u8Ch);
    }
  }
  return eRc;
}

static const char *dao__role_position_hint(dm_in const char *pcRole, dm_in size_t uIdx,
                                           dm_in size_t uWorkCount)
{
  if (NULL == pcRole)
  {
    return "行业微观「做」执行岗（在宏观正本约束内充分微观推演并落地交付）";
  }
  if ((0 == strcmp(pcRole, "总监")) || (NULL != strstr(pcRole, "总监")) ||
      (NULL != strstr(pcRole, "主控")))
  {
    return "体层薄主控 / 总监（宏观「想」段扁平直管拆波、对齐用户与改卡审批 `dao approve`，批写分离不亲调 `dao write`）";
  }
  if (NULL != strstr(pcRole, "工头"))
  {
    return "纵向领域架构师 / 主创（兼容旧别名「工头」：按域直管本域想+做、冻结跨域契约、控水位与直收 QC 第 1 轮闭环）";
  }
  if ((NULL != strstr(pcRole, "质检")) || (NULL != strstr(pcRole, "验收")) ||
      (NULL != strstr(pcRole, "测试")) || (NULL != strstr(pcRole, "审核")) ||
      (NULL != strstr(pcRole, "评审")) || (NULL != strstr(pcRole, "QA")) ||
      (NULL != strstr(pcRole, "qa")))
  {
    return "独立冷盲质检岗（微观「做」段冷盲验真：只审不改、零上下文一手证据复验与 `dao review`）";
  }
  if ((NULL != strstr(pcRole, "规划")) || (NULL != strstr(pcRole, "策划")) ||
      (NULL != strstr(pcRole, "架构")) || (NULL != strstr(pcRole, "设计")) ||
      (NULL != strstr(pcRole, "大纲")) || (NULL != strstr(pcRole, "编导")) ||
      (NULL != strstr(pcRole, "方案")) || (NULL != strstr(pcRole, "导演")))
  {
    return "行业宏观「想」设计岗（深想方向、骨架与边界，允许验证性调研/原型，拍板写穿落盘正本）";
  }
  if ((NULL != strstr(pcRole, "执行")) || (NULL != strstr(pcRole, "执笔")) ||
      (NULL != strstr(pcRole, "开发")) || (NULL != strstr(pcRole, "实现")) ||
      (NULL != strstr(pcRole, "制作")) || (NULL != strstr(pcRole, "核心")) ||
      (NULL != strstr(pcRole, "前端")) || (NULL != strstr(pcRole, "后端")) ||
      (NULL != strstr(pcRole, "画面")) || (NULL != strstr(pcRole, "剪辑")) ||
      (NULL != strstr(pcRole, "声音")))
  {
    return "行业微观「做」执行岗（在宏观正本约束内充分微观推演并落地交付）";
  }
  if ((0u == uIdx) && (uWorkCount >= 2u))
  {
    return "行业宏观「想」设计岗（深想方向、骨架与边界，允许验证性调研/原型，拍板写穿落盘正本）";
  }
  return "行业微观「做」执行岗（在宏观正本约束内充分微观推演并落地交付）";
}

static dao_err_code_et dao__normalize_title(dm_in const char *pcTitle, dm_in const char *pcFallback,
                                            dm_out dao_sb_st *pstOut, dm_out dao_error_st *pstErr)
{
  const char *pcStart = NULL;
  size_t uLen = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  if ((NULL == pcTitle) || ('\0' == pcTitle[0]))
  {
    return dao_sb_append(pstOut, pcFallback);
  }
  uLen = strlen(pcTitle);
  if (DM_FALSE == dao_utf8_valid(pcTitle, uLen))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid UTF-8 in --title");
  }
  pcStart = pcTitle;
  while ((uLen > 0u) && (DM_TRUE == dao__is_ascii_space((unsigned char)*pcStart)))
  {
    pcStart++;
    uLen--;
  }
  while ((uLen > 0u) && (DM_TRUE == dao__is_ascii_space((unsigned char)pcStart[uLen - 1u])))
  {
    uLen--;
  }
  if (0u == uLen)
  {
    return dao_sb_append(pstOut, pcFallback);
  }
  eRc = dao_sb_append_n(pstOut, pcStart, uLen);
  return eRc;
}

static dao_err_code_et dao__push_role_trimmed(dm_io dao_sv_st *pstRoles, dm_in const char *pcSeg,
                                              dm_in size_t uLen)
{
  dao_sb_st stItem;
  dao_err_code_et eRc = DAO_ERR_OK;

  while ((uLen > 0u) && (DM_TRUE == dao__is_ascii_space((unsigned char)*pcSeg)))
  {
    pcSeg++;
    uLen--;
  }
  while ((uLen > 0u) && (DM_TRUE == dao__is_ascii_space((unsigned char)pcSeg[uLen - 1u])))
  {
    uLen--;
  }
  if (0u == uLen)
  {
    return DAO_ERR_OK;
  }
  dao_sb_init(&stItem);
  eRc = dao_sb_append_n(&stItem, pcSeg, uLen);
  if ((DAO_ERR_OK == eRc) && (DM_FALSE == dao_sv_contains(pstRoles, stItem.pcData)))
  {
    eRc = dao_sv_push(pstRoles, stItem.pcData);
  }
  dao_sb_free(&stItem);
  return eRc;
}

static dao_err_code_et dao__parse_roles(dm_in const char *pcRolesCsv, dm_out dao_sv_st *pstRoles,
                                        dm_out dao_error_st *pstErr)
{
  static const char *const s_apcDefaultRoles[] = {"规划", "执行", "质检"};
  static const char *const s_apcRequiredTail[] = {"总监"};
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  dao_sv_init(pstRoles);
  if ((NULL != pcRolesCsv) && ('\0' != pcRolesCsv[0]))
  {
    size_t uTotal = strlen(pcRolesCsv);
    const char *pcCur = pcRolesCsv;
    const char *pcEnd = pcRolesCsv + uTotal;
    const char *pcSeg = pcCur;

    if (DM_FALSE == dao_utf8_valid(pcRolesCsv, uTotal))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid UTF-8 in --roles");
    }
    while ((pcCur < pcEnd) && (DAO_ERR_OK == eRc))
    {
      if (',' == *pcCur)
      {
        eRc = dao__push_role_trimmed(pstRoles, pcSeg, (size_t)(pcCur - pcSeg));
        pcCur++;
        pcSeg = pcCur;
      }
      else if (((size_t)(pcEnd - pcCur) >= 3u) && (0 == memcmp(pcCur, "\xef\xbc\x8c", 3u)))
      {
        eRc = dao__push_role_trimmed(pstRoles, pcSeg, (size_t)(pcCur - pcSeg));
        pcCur += 3;
        pcSeg = pcCur;
      }
      else
      {
        pcCur++;
      }
    }
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao__push_role_trimmed(pstRoles, pcSeg, (size_t)(pcEnd - pcSeg));
    }
  }
  if ((DAO_ERR_OK == eRc) && (0u == pstRoles->uLen))
  {
    for (uIdx = 0u; (uIdx < (sizeof(s_apcDefaultRoles) / sizeof(s_apcDefaultRoles[0]))) &&
                    (DAO_ERR_OK == eRc);
         uIdx++)
    {
      eRc = dao_sv_push(pstRoles, s_apcDefaultRoles[uIdx]);
    }
  }
  for (uIdx = 0u;
       (uIdx < (sizeof(s_apcRequiredTail) / sizeof(s_apcRequiredTail[0]))) && (DAO_ERR_OK == eRc);
       uIdx++)
  {
    if (DM_FALSE == dao_sv_contains(pstRoles, s_apcRequiredTail[uIdx]))
    {
      eRc = dao_sv_push(pstRoles, s_apcRequiredTail[uIdx]);
    }
  }
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(pstRoles);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory while parsing --roles");
  }
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 目标路径与防符号链接越界校验
 * ========================================================================== */

static dao_err_code_et dao__check_not_symlink(dm_in const char *pcRoot, dm_in const char *pcRel,
                                              dm_out dao_error_st *pstErr)
{
  dao_sb_st stFull;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stFull);
  eRc = dao_plat_path_join(&stFull, pcRoot, pcRel);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stFull);
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to join path: %s", pcRel);
  }
  if (DM_TRUE == dao_plat_path_is_symlink(stFull.pcData))
  {
    dao_sb_free(&stFull);
    return dao_err_set(pstErr, DAO_ERR_CONFLICT, "refusing to write through symlink path: %s",
                       pcRel);
  }
  dao_sb_free(&stFull);
  return DAO_ERR_OK;
}

static dao_err_code_et dao__collect_scaffold_dirs(dm_in const char *pcFlow,
                                                  dm_out dao_sv_st *pstDirs)
{
  static const char *const s_apcLayers[] = {"dao", "fa", "shu", "qi", "shi"};
  static const char *const s_apcVis[] = {"public", "protected", "private"};
  dao_sb_st stRel;
  size_t uL = 0u;
  size_t uV = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sv_init(pstDirs);
  dao_sb_init(&stRel);
  for (uL = 0u; (uL < 5u) && (DAO_ERR_OK == eRc); uL++)
  {
    for (uV = 0u; (uV < 3u) && (DAO_ERR_OK == eRc); uV++)
    {
      dao_sb_clear(&stRel);
      eRc = dao_sb_appendf(&stRel, "yong/%s/%s/%s", pcFlow, s_apcLayers[uL], s_apcVis[uV]);
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao_sv_push(pstDirs, stRel.pcData);
      }
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    static const char *const s_apcShiSubdirs[] = {
        "shi/public/workflow",
        "shi/public/workflow/roles",
        "shi/public/pack",
        "shi/protected/workflow",
        "shi/protected/workflow/roles",
        "shi/protected/pack",
        "shi/protected/tmp",
        "shi/private/workflow",
        "shi/private/workflow/roles",
        "shi/private/pack",
        "shi/private/tmp",
    };
    size_t uS = 0u;
    for (uS = 0u; (uS < (sizeof(s_apcShiSubdirs) / sizeof(s_apcShiSubdirs[0]))) &&
                  (DAO_ERR_OK == eRc);
         uS++)
    {
      dao_sb_clear(&stRel);
      eRc = dao_sb_appendf(&stRel, "yong/%s/%s", pcFlow, s_apcShiSubdirs[uS]);
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao_sv_push(pstDirs, stRel.pcData);
      }
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    dao_sb_clear(&stRel);
    eRc = dao_sb_appendf(&stRel, "yong/%s/data/records", pcFlow);
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_sv_push(pstDirs, stRel.pcData);
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    dao_sb_clear(&stRel);
    eRc = dao_sb_appendf(&stRel, "yong/%s/skill/%s", pcFlow, pcFlow);
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_sv_push(pstDirs, stRel.pcData);
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    dao_sb_clear(&stRel);
    eRc = dao_sb_appendf(&stRel, "yong/%s/qi/public/config", pcFlow);
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_sv_push(pstDirs, stRel.pcData);
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    dao_sb_clear(&stRel);
    eRc = dao_sb_appendf(&stRel, "yong/%s/qi/private/config", pcFlow);
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_sv_push(pstDirs, stRel.pcData);
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    dao_sb_clear(&stRel);
    eRc = dao_sb_appendf(&stRel, "yong/%s/lib", pcFlow);
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_sv_push(pstDirs, stRel.pcData);
    }
  }
  dao_sb_free(&stRel);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(pstDirs);
  }
  return eRc;
}

static dao_err_code_et dao__check_target_safety(dm_in const char *pcRealRoot,
                                                dm_in const char *pcFlow, dm_in bool_t bForce,
                                                dm_in const dao_sv_st *pstDirs,
                                                dm_out dao_error_st *pstErr)
{
  static const char *const s_apcMidDirs[] = {"dao", "fa",   "shu",   "qi",
                                             "shi", "data", "skill", "lib"};
  dao_sb_st stPath;
  dao_sb_st stRel;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  dao_sb_init(&stPath);
  dao_sb_init(&stRel);

  /* 1. 校验 <root>/yong 不能是符号链接或非目录 */
  (void)dao_plat_path_join(&stPath, pcRealRoot, "yong");
  if (DM_TRUE == dao_plat_path_is_symlink(stPath.pcData))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_CONFLICT, "refusing to write through symlink: yong");
    goto done;
  }
  if ((DM_TRUE == dao_plat_path_exists(stPath.pcData)) &&
      (DM_FALSE == dao_plat_path_is_dir(stPath.pcData)))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_CONFLICT, "yong exists and is not a directory: %s",
                      stPath.pcData);
    goto done;
  }

  /* 2. 校验 <root>/yong/<flow> 本身 */
  dao_sb_clear(&stRel);
  (void)dao_sb_appendf(&stRel, "yong/%s", pcFlow);
  (void)dao_plat_path_join(&stPath, pcRealRoot, stRel.pcData);
  if (DM_TRUE == dao_plat_path_is_symlink(stPath.pcData))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_CONFLICT,
                      "refusing to overwrite symlink flow target (even with --force): %s",
                      stRel.pcData);
    goto done;
  }
  if (DM_TRUE == dao_plat_path_exists(stPath.pcData))
  {
    if (DM_FALSE == bForce)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_CONFLICT,
                        "flow already exists: %s (pass --force to overwrite scaffold files)",
                        stPath.pcData);
      goto done;
    }
    if (DM_FALSE == dao_plat_path_is_dir(stPath.pcData))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_CONFLICT, "flow target exists and is not a directory: %s",
                        stPath.pcData);
      goto done;
    }
  }

  /* 3. 校验中间层目录、目标目录与目标文件均非符号链接（防 --force 内部 symlink 越界写） */
  for (uIdx = 0u; uIdx < (sizeof(s_apcMidDirs) / sizeof(s_apcMidDirs[0])); uIdx++)
  {
    dao_sb_clear(&stRel);
    (void)dao_sb_appendf(&stRel, "yong/%s/%s", pcFlow, s_apcMidDirs[uIdx]);
    eRc = dao__check_not_symlink(pcRealRoot, stRel.pcData, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      goto done;
    }
  }
  for (uIdx = 0u; uIdx < pstDirs->uLen; uIdx++)
  {
    eRc = dao__check_not_symlink(pcRealRoot, pstDirs->ppcItems[uIdx], pstErr);
    if (DAO_ERR_OK != eRc)
    {
      goto done;
    }
  }
  {
    dao_sb_st stFileRel;
    dao_sb_init(&stFileRel);
    dao_sb_clear(&stFileRel);
    (void)dao_sb_appendf(&stFileRel, "yong/%s/config.toml", pcFlow);
    eRc = dao__check_not_symlink(pcRealRoot, stFileRel.pcData, pstErr);
    if (DAO_ERR_OK == eRc)
    {
      dao_sb_clear(&stFileRel);
      (void)dao_sb_appendf(&stFileRel, "yong/%s/qi/public/config/machine.example.json", pcFlow);
      eRc = dao__check_not_symlink(pcRealRoot, stFileRel.pcData, pstErr);
    }
    if (DAO_ERR_OK == eRc)
    {
      dao_sb_clear(&stFileRel);
      (void)dao_sb_appendf(&stFileRel, "yong/%s/skill/%s/SKILL.md", pcFlow, pcFlow);
      eRc = dao__check_not_symlink(pcRealRoot, stFileRel.pcData, pstErr);
    }
    if (DAO_ERR_OK == eRc)
    {
      dao_sb_clear(&stFileRel);
      (void)dao_sb_appendf(&stFileRel, "yong/%s/README.md", pcFlow);
      eRc = dao__check_not_symlink(pcRealRoot, stFileRel.pcData, pstErr);
    }
    if (DAO_ERR_OK == eRc)
    {
      dao_sb_clear(&stFileRel);
      (void)dao_sb_appendf(&stFileRel, "yong/%s/lib/README.md", pcFlow);
      eRc = dao__check_not_symlink(pcRealRoot, stFileRel.pcData, pstErr);
    }
    dao_sb_free(&stFileRel);
  }

done:
  dao_sb_free(&stRel);
  dao_sb_free(&stPath);
  return eRc;
}

/* ==========================================================================
 * 骨架文件内容生成（TOML / JSON / SKILL.md / README.md）
 * ========================================================================== */

static dao_err_code_et dao__render_config_toml(dm_in const char *pcFlow, dm_in const char *pcTitle,
                                               dm_in const dao_sv_st *pstRoles,
                                               dm_out dao_sb_st *pstOut)
{
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  eRc = dao_sb_append(pstOut, "# ");
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__append_single_line(pstOut, pcTitle);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(
        pstOut,
        "（%s）业务流覆盖配置\n"
        "# 与 ti/config.toml 合并生效；按本流需要调整同义词、底线、素材标记与角色排序\n"
        "\n"
        "synonyms = [\n"
        "  [\"规划\", \"方案\", \"设计\"],\n"
        "  [\"执行\", \"产出\", \"实现\"],\n"
        "  [\"质检\", \"验收\", \"复核\"],\n"
        "]\n"
        "\n"
        "[gate]\n"
        "# 在此声明本业务流不可由岗位单方面 waive 的严格门禁 ID\n"
        "strict_no_waive = []\n"
        "# 按需开启必交详设产物的阶段（示例：[\"做\"]）\n"
        "# require_artifacts_stages = [\"做\"]\n"
        "\n"
        "[problems]\n"
        "bottom_line = [\n"
        "  \"事实错误\",\n"
        "  \"凭证或密钥泄漏\",\n"
        "  \"绕过安全门禁\",\n"
        "  \"未验证宣称完工\",\n"
        "]\n"
        "\n"
        "[evolve]\n"
        "material_markers = [\"模板\", \"脚手架\", \"示例\", \"样例\"]\n"
        "\n"
        "[export]\n"
        "role_order = [",
        pcFlow);
  }
  for (uIdx = 0u; (uIdx < pstRoles->uLen) && (DAO_ERR_OK == eRc); uIdx++)
  {
    if (uIdx > 0u)
    {
      eRc = dao_sb_append(pstOut, ", ");
    }
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao__append_quoted_escaped(pstOut, pstRoles->ppcItems[uIdx]);
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_append(pstOut, "]\n");
  }
  return eRc;
}

static dao_err_code_et dao__render_machine_example(dm_in const char *pcFlow,
                                                   dm_in const char *pcTitle,
                                                   dm_out dao_sb_st *pstOut)
{
  dao_sb_st stNote;
  dao_sb_st stFlowName;
  dao_sb_st stTitleLine;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  dao_sb_init(&stNote);
  dao_sb_init(&stFlowName);
  dao_sb_init(&stTitleLine);

  eRc = dao__append_single_line(&stTitleLine, pcTitle);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(
        &stNote,
        "%s（%s）本机配置开源样例。复制到 yong/%s/qi/private/config/<电脑名>.json（电脑名取大写主机名）。"
        "全仓根路径变量统一定义在体层 ti/qi/private/config/<电脑名>.vars.json（样例见 "
        "ti/qi/public/config/machine.vars.example.json），本文件不再重复硬编码根路径，一律以 ${VAR} "
        "派生引用（优先级：DAO_VAR_<NAME> > 本文件局部覆盖 > 全局 .vars.json）。密钥不进本文件。",
        stTitleLine.pcData, pcFlow, pcFlow);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(&stFlowName, "%s 目录", stTitleLine.pcData);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_append(pstOut, "{\n  \"_说明\": ");
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_json_append_str(pstOut, stNote.pcData);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_append(
        pstOut,
        ",\n"
        "  \"_版本\": 1,\n"
        "  \"machine\": \"<COMPUTER_NAME>\",\n"
        "  \"os\": \"<macos|windows|linux>\",\n"
        "  \"vars_ref\": \"ti/qi/private/config/<COMPUTER_NAME>.vars.json\",\n"
        "  \"paths\": {\n"
        "    \"dao_root\": {\n"
        "      \"名\": \"dao 统一仓库根\",\n"
        "      \"必备\": true,\n"
        "      \"用于\": \"DAO_ROOT（包含 ti/ 与 yong/）\",\n"
        "      \"值\": \"${DAO_ROOT}\"\n"
        "    },\n"
        "    \"flow_root\": {\n"
        "      \"名\": ");
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_json_append_str(pstOut, stFlowName.pcData);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(
        pstOut,
        ",\n"
        "      \"必备\": true,\n"
        "      \"用于\": \"yong/%s 卡片与技能目录\",\n"
        "      \"值\": \"${DAO_ROOT}/yong/%s\"\n"
        "    },\n"
        "    \"dao_bin\": {\n"
        "      \"名\": \"dao 引擎可执行文件\",\n"
        "      \"必备\": true,\n"
        "      \"用于\": \"运行 dao check / serve / mcp / export / report\",\n"
        "      \"值\": \"${BIN_DIR}/dao\"\n"
        "    },\n"
        "    \"work_root\": {\n"
        "      \"名\": \"工作目录\",\n"
        "      \"必备\": false,\n"
        "      \"用于\": \"本业务流运行产出与临时工作区\",\n"
        "      \"值\": \"${WORK_ROOT}/%s\"\n"
        "    },\n"
        "    \"secrets_dir\": {\n"
        "      \"名\": \"本机密钥目录（仓库外）\",\n"
        "      \"必备\": false,\n"
        "      \"用于\": \"存放外部令牌与私钥，绝不入 Git\",\n"
        "      \"值\": \"${RUNTIME_ROOT}/secrets\"\n"
        "    }\n"
        "  },\n"
        "  \"services\": {}\n"
        "}\n",
        pcFlow, pcFlow, pcFlow);
  }

  dao_sb_free(&stTitleLine);
  dao_sb_free(&stFlowName);
  dao_sb_free(&stNote);
  return eRc;
}

static dao_err_code_et dao__render_skill_md(dm_in const char *pcFlow, dm_in const char *pcTitle,
                                            dm_out dao_sb_st *pstOut)
{
  dao_sb_st stTitleLine;
  dao_sb_st stDesc;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  dao_sb_init(&stTitleLine);
  dao_sb_init(&stDesc);

  eRc = dao__append_single_line(&stTitleLine, pcTitle);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(
        &stDesc,
        "%s（%s）dao-v5 业务流技能，承接体层 ti/ 通用用卡与治理规矩，"
        "按全员、岗位、质检、工头、总监五大身份切片注入。",
        stTitleLine.pcData, pcFlow);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(pstOut, "---\nname: %s\ndescription: ", pcFlow);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__append_quoted_escaped(pstOut, stDesc.pcData);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(
        pstOut,
        "\n---\n\n"
        "# %s（%s）业务流技能\n\n"
        "> 通用「4 步真实闭环、按粒度分责（想中有做/做中有想）与三档阵型（小/中/大）」统一以体层 `README.md` 与 "
        "`ti/skill/dao/SKILL.md` 为单真相源；本文件仅记录 `yong/%s/` 特有配置与执行规约。\n\n"
        "所有路径一律通过 `${DAO_ROOT}` 与 `ti/qi/private/config/<主机名>.vars.json`、"
        "`yong/%s/qi/private/config/<主机名>.json` 派生，严禁硬编码绝对路径或写入密钥。\n\n"
        "## 全员\n\n"
        "1. **遵循体层单真相源**：遵守体层 `README.md` 与 `ti/skill/dao/SKILL.md`；"
        "所有小任务统一自上而下按 `道 → 法 → 术 → 器` 选卡并留存一手证据。\n"
        "2. **CLI 完整闭环与身份隔离**：调用 `dao` 固定携带 `--root \"$DAO_ROOT\" --flow %s "
        "--role <角色> --name \"<岗位>·<名字>\"`，完整闭环为 "
        "`start-task` → 选卡（阴类 `select-chain` / 阳类 `search`+`view`+`select`）→ 执行 → 一步 `finish`（核 `deliverable=true` 回显 `delivery_receipt`）；"
        "对外发布前必跑 `dao oss-check`（`findings=0`）。\n\n"
        "## 岗位\n\n"
        "1. **宏观约束内充分推演**：按派活白名单与交付边界作业，不越界改动他人目录，不删改或弱化既有验收门禁。\n"
        "2. **一步交回与实证对账**：交付前按本流验收标准自检并留存一手证据，"
        "直接调用一步 `dao finish`（核 `deliverable=true` 回显 `delivery_receipt`），"
        "以简洁三栏（做了什么 / 挂了什么 / 需拍板什么）回报上游。\n"
        "3. **缺卡与 MPSC 加锁分工**：缺卡走 `dao nocard`；加锁期框架/公有规则缺口统一走 `dao report-gap`"
        "（附 `source_chat`/`evidence`/`boundary`），仅本流项目私有包走 `dao draft`。\n\n"
        "## 质检\n\n"
        "1. **只审不改、冷盲核验**：严禁修改被审产出，绝不采信未经复核的自报结论，必须基于一手证据与实跑命令复验。\n"
        "2. **客观评审与归因**：对照选卡链调用 `dao review` 给出通过或退回结论并做跨层归因，严重缺陷或反复退回升级总监。\n\n"
        "## 工头\n\n"
        "1. **仅「做」阶段大活启用**：接已拍板持久化正本做中观拆波、依赖排程、黄金水位控制与门禁收口"
        "（宏观「想」阶段由薄主控扁平直管，不设中间调度层）。\n"
        "2. **收敛汇总与风险升级**：收集各岗位三栏回报并组织独立质检验收；遇宏观阻塞或需决策项整理 `A（推荐）/ B / C` 上报总监。\n\n"
        "## 总监\n\n"
        "1. **薄主控直管与批写分离**：负责宏观对齐、设计拆波直管、待办清零（`dao queue`）与改卡审批（`dao approve`）；"
        "遵循批写分离，由施工岗凭非本人批准凭证调 `dao write` 原子落盘。\n"
        "2. **收官对账与开源体检**：阶段收官核查 `dao check`（`errors=0`）、`dao oss-check`（`findings=0`）"
        "与 `dao export` 汇总台账，确认无误后呈交用户拍板。\n",
        stTitleLine.pcData, pcFlow, pcFlow, pcFlow, pcFlow);
  }

  dao_sb_free(&stDesc);
  dao_sb_free(&stTitleLine);
  return eRc;
}

static dao_err_code_et dao__render_readme_md(dm_in const char *pcFlow, dm_in const char *pcTitle,
                                             dm_in const dao_sv_st *pstRoles,
                                             dm_out dao_sb_st *pstOut)
{
  dao_sb_st stTitleLine;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;
  size_t uWorkCount = 0u;

  dao_sb_clear(pstOut);
  dao_sb_init(&stTitleLine);
  eRc = dao__append_single_line(&stTitleLine, pcTitle);
  if (NULL != pstRoles)
  {
    for (uIdx = 0u; uIdx < pstRoles->uLen; uIdx++)
    {
      if ((NULL != pstRoles->ppcItems[uIdx]) && (0 != strcmp(pstRoles->ppcItems[uIdx], "总监")))
      {
        uWorkCount++;
      }
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(
        pstOut,
        "# %s（%s）\n\n"
        "`%s` 是 `dao 0.2.1` 下的业务流用层目录；通用「4 步真实闭环、按粒度分责（想中有做/做中有想）与三档阵型」"
        "统一以体层 [README.md](../../README.md) 与 [ti/skill/dao/SKILL.md](../../ti/skill/dao/SKILL.md) 为单真相源。\n\n"
        "技能入口：[skill/%s/SKILL.md](skill/%s/SKILL.md)。\n\n"
        "## 目录结构\n\n"
        "| 路径 | 用途 |\n"
        "| --- | --- |\n"
        "| `dao/{public,protected,private}/` | 道层卡片（顶层原则与底线） |\n"
        "| `fa/{public,protected,private}/` | 法层卡片（阶段方法与治理关口） |\n"
        "| `shu/{public,protected,private}/` | 术层卡片（具体做法与实操技法） |\n"
        "| `qi/{public,protected,private}/` | 器层卡片与本流配置（含 `qi/public/config/machine.example.json` 与 `qi/private/config/`） |\n"
        "| `shi/public/workflow/` | 势层公共正式标准流程卡（内嵌「时序图 → 流程图 → 文字」，禁止散落 `shi/public/` 根目录） |\n"
        "| `shi/public/workflow/roles/` | 势层公共岗位总纲与逐岗分工卡（统一继承体层 `shi-ti-base-roles`） |\n"
        "| `shi/public/pack/` | L0 公共默认偏好包（零外依纯净本机开跑，一次性小活直走公共包） |\n"
        "| `shi/protected/{workflow,workflow/roles,pack,tmp}/` | 团队级受保护流程、偏好包与临时任务单（开源导出自动排除） |\n"
        "| `shi/private/{workflow,workflow/roles,pack,tmp}/` | 个人项目偏好包（L1/L2）与临时一次性任务单（开源导出自动排除，不污染卡库检查） |\n"
        "| `skill/%s/SKILL.md` | 本业务流技能说明（按身份切片注入） |\n"
        "| `config.toml` | 本业务流覆盖配置（叠加在 `ti/config.toml` 之上，含本流 `[gate].strict_no_waive`） |\n"
        "| `lib/` | 外部调研原料、来源锚点与取舍台账（非开源隔离区；开流调研必落盘 `lib/bootstrap-research.md`，开源导出永久排除） |\n"
        "| `data/records/` | 本业务流运行账本（不纳入开源导出） |\n\n"
        "## `shi/` 势层 0.2.1 目录与偏好包规约\n\n"
        "新流卡片统一按 `<layer>-<flow>-<slug>` 命名（例如 `shi-%s-workflow`、`shi-%s-team`、`shi-%s-pack-default`）；"
        "流程势与岗位总纲采用**双根并行**结构，均允许 `parent: []` 独立建根，禁止将卡片直接散落在 `shi/public/`、`shi/protected/` 或 `shi/private/` 根目录。\n\n"
        "| 子目录 | 落位类型 | 挂树与命名规范 |\n"
        "| --- | --- | --- |\n"
        "| `shi/public/workflow/` | 正式标准流程 | 端到端阶段主链与「想 / 做」切分；根卡 `parent: []`，命名如 `shi-%s-workflow` |\n"
        "| `shi/public/workflow/roles/` | 岗位总纲与分工 | 团队总纲独立根（`parent: []`，如 `shi-%s-team`）+ 通用施工基线 + 逐岗任务表，统一继承体层 `shi-ti-base-roles` |\n"
        "| `shi/{public,protected,private}/pack/` | 偏好包（硬锁 ≤ 2 层） | 0 层公共默认偏好包（`shi/public/pack/shi-%s-pack-default`）→ L1（项目/频道/书目）→ L2（系列/子端/分卷）；**L2→L1→公共包就近覆盖**；正式项目建偏好包，一次性小活直走公共包；同层大卡拆分经 `uses:` 挂接不计入继承深度 |\n"
        "| `shi/{protected,private}/tmp/` | 临时一次性任务单 | 存放非长期沉淀的团队/个人临时任务单与草稿，不污染正式卡库检查，开源导出（`dao oss-check` / `oss-export`）自动排除 |\n\n"
        "## 初始岗位编制表\n\n"
        "本流自动继承体层 `ti/` **「薄主控 + 纵向领域架构师/主创」协同骨架**与**甜点区阵型（小/中/大 + 绿基线小修快轨）**："
        "中/大活按域切 1–3 条纵线直管本域想+做并冻结跨域契约（`≥3` 域复杂集成按需启串联岗），监督线（QC/0 压缩 QA）全程独立；"
        "小活直派单岗闭环（CLI 顺序：`start-task --stage <阶段>` → `select-chain` / 选卡 → 执行 → 一步 `finish` 核 `delivery_receipt`）。\n\n"
        "| 岗位角色 | 按粒度分责与三档阵型定位 | `dao` 身份前缀示例 |\n"
        "| --- | --- | --- |\n",
        stTitleLine.pcData, pcFlow, pcFlow, pcFlow, pcFlow, pcFlow, pcFlow, pcFlow, pcFlow, pcFlow,
        pcFlow, pcFlow);
  }
  if ((DAO_ERR_OK == eRc) && (NULL != pstRoles))
  {
    size_t uWorkIdx = 0u;
    for (uIdx = 0u; (uIdx < pstRoles->uLen) && (DAO_ERR_OK == eRc); uIdx++)
    {
      const char *pcRole = pstRoles->ppcItems[uIdx];
      bool_t bIsDirector = ((NULL != pcRole) && (0 == strcmp(pcRole, "总监"))) ? DM_TRUE : DM_FALSE;
      const char *pcCliRole = "岗位";
      const char *pcPos = dao__role_position_hint(pcRole, uWorkIdx, uWorkCount);
      if (DM_TRUE == bIsDirector)
      {
        pcCliRole = "总监";
      }
      else
      {
        uWorkIdx++;
        if ((NULL != pcRole) &&
            ((NULL != strstr(pcRole, "质检")) || (NULL != strstr(pcRole, "验收")) ||
             (NULL != strstr(pcRole, "QA")) || (NULL != strstr(pcRole, "qa"))))
        {
          pcCliRole = "质检";
        }
      }
      eRc = dao_sb_append(pstOut, "| ");
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao__append_md_cell(pstOut, pcRole);
      }
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao_sb_appendf(pstOut, " | %s | `--role %s --name \"", pcPos, pcCliRole);
      }
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao__append_md_cell(pstOut, pcRole);
      }
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao_sb_append(pstOut, "·<名字>\"` |\n");
      }
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(
        pstOut,
        "\n## 快速验证\n\n"
        "1. 复制 `ti/qi/public/config/machine.vars.example.json` 为 "
        "`ti/qi/private/config/<主机名>.vars.json`，再按需复制 "
        "`yong/%s/qi/public/config/machine.example.json` 为 "
        "`yong/%s/qi/private/config/<主机名>.json`（路径统一用 `${VAR}` 派生，零密钥）。\n"
        "2. 运行以下命令校验本流配置、卡库与开源门禁：\n\n"
        "```bash\n"
        "dao --root \"$DAO_ROOT\" --flow %s config\n"
        "dao --root \"$DAO_ROOT\" --flow %s check\n"
        "dao --root \"$DAO_ROOT\" check-vars\n"
        "dao --root \"$DAO_ROOT\" oss-check\n"
        "```\n",
        pcFlow, pcFlow, pcFlow, pcFlow);
  }
  dao_sb_free(&stTitleLine);
  return eRc;
}

static dao_err_code_et dao__render_lib_readme_md(dm_in const char *pcFlow,
                                                 dm_in const char *pcTitle,
                                                 dm_out dao_sb_st *pstOut)
{
  dao_sb_st stTitleLine;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  dao_sb_init(&stTitleLine);
  eRc = dao__append_single_line(&stTitleLine, pcTitle);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_appendf(
        pstOut,
        "# %s（%s）调研原料与取舍台账库（`lib/`）\n\n"
        "> **非开源隔离区**：本目录（`yong/%s/lib/`）受 `dao oss-check` / `dao oss-export` "
        "永久隔离，绝不纳入开源白名单，避免外部版权原文与内部摘录外泄；严禁在此存放明文密钥或凭据。\n\n"
        "## 目录用途\n\n"
        "1. **开流调研物证（必落盘）**：新领域开流（`fa-ti-flow-bootstrap`）必须将外部三梯队调研与"
        "自有实战沉淀的交叉取舍落盘至 `yong/%s/lib/bootstrap-research.md`，"
        "**先晒《调研来源与取舍单》，再建种子卡**。\n"
        "2. **来源精确锚点与证据身份**：每条来源必须记录 URL / 书目 / 章节精确锚点，并逐条标明证据身份"
        "（`实读原文` / `二级摘要` / `[未核实]`），覆盖本领域核心维度并与自有经验做交叉取舍表。\n"
        "3. **持续参考原料**：后续演进中采纳的外部一手资料摘录、对标复盘与验证记录统一沉淀于此，"
        "公开卡片仅提炼中性方法论，不直接搬运带版权原文或反引 `lib/` 内私有路径。\n",
        stTitleLine.pcData, pcFlow, pcFlow, pcFlow);
  }
  dao_sb_free(&stTitleLine);
  return eRc;
}

static dao_err_code_et dao__write_scaffold_file(dm_in const char *pcRealRoot,
                                                dm_in const char *pcRel,
                                                dm_in const dao_sb_st *pstContent,
                                                dm_io dao_sv_st *pstWritten,
                                                dm_out dao_error_st *pstErr)
{
  dao_sb_st stFull;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iRc = 0;

  dao_sb_init(&stFull);
  eRc = dao_plat_path_join(&stFull, pcRealRoot, pcRel);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stFull);
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to resolve target file path: %s", pcRel);
  }
  iRc = dm_fs_write_atomic(stFull.pcData, (NULL != pstContent->pcData) ? pstContent->pcData : "",
                           pstContent->uLen, 0644);
  dao_sb_free(&stFull);
  if (DM_OK != iRc)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to write scaffold file: %s", pcRel);
  }
  if (DAO_ERR_OK != dao_sv_push(pstWritten, pcRel))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory recording written file: %s", pcRel);
  }
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 公开入口：dao_init_flow
 * ========================================================================== */

dao_err_code_et dao_init_flow(dm_in const dao_init_flow_opt_st *pstOpt,
                              dm_out dao_init_flow_res_st *pstRes, dm_out dao_error_st *pstErr)
{
  dao_sb_st stRealRoot;
  dao_sb_st stFlowDir;
  dao_sb_st stTitle;
  dao_sb_st stFull;
  dao_sb_st stRel;
  dao_sb_st stBody;
  dao_sv_st stRoles;
  dao_sv_st stDirs;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  if ((NULL == pstOpt) || (NULL == pstRes))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid NULL argument to dao_init_flow");
  }
  memset(pstRes, 0, sizeof(*pstRes));
  dao_sv_init(&pstRes->stDirsCreated);
  dao_sv_init(&pstRes->stFilesWritten);

  if ((NULL == pstOpt->pcFlow) || ('\0' == pstOpt->pcFlow[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing flow name");
  }
  if ((0 == strcmp(pstOpt->pcFlow, "ti")) || (0 == strcmp(pstOpt->pcFlow, "yong")))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "reserved flow name: '%s' (cannot be 'ti' or 'yong')", pstOpt->pcFlow);
  }
  if (DM_FALSE == dao_init_flow_name_valid(pstOpt->pcFlow))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "invalid flow name '%s': must match ^[a-z0-9][a-z0-9_-]{0,62}$ and "
                       "cannot be 'ti' or 'yong'",
                       pstOpt->pcFlow);
  }

  dao_sb_init(&stRealRoot);
  dao_sb_init(&stFlowDir);
  dao_sb_init(&stTitle);
  dao_sb_init(&stFull);
  dao_sb_init(&stRel);
  dao_sb_init(&stBody);
  dao_sv_init(&stRoles);
  dao_sv_init(&stDirs);

  if ((NULL == pstOpt->pcRoot) || ('\0' == pstOpt->pcRoot[0]) ||
      (DAO_ERR_OK != dao_plat_path_realpath(pstOpt->pcRoot, &stRealRoot)) ||
      (DM_FALSE == dao_plat_path_is_dir(stRealRoot.pcData)))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "repo root not found: %s",
                      (NULL != pstOpt->pcRoot) ? pstOpt->pcRoot : "");
    goto fail;
  }
  {
    dao_lock_info_st stLock;
    (void)dao_lock_check(stRealRoot.pcData, NULL, &stLock);
    if (DM_TRUE == stLock.bLocked)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_GATE, "FRAMEWORK_LOCKED: framework is locked (%s: %s)",
                        (NULL != stLock.pcSource) ? stLock.pcSource : "lock",
                        (NULL != stLock.pcReason) ? stLock.pcReason : "locked");
      dao_err_set_hint(pstErr, "run 'dao unlock' in terminal or set [guard].locked=false");
      dao_lock_info_free(&stLock);
      goto fail;
    }
    dao_lock_info_free(&stLock);
  }

  eRc = dao__normalize_title(pstOpt->pcTitle, pstOpt->pcFlow, &stTitle, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }
  eRc = dao__parse_roles(pstOpt->pcRoles, &stRoles, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }
  eRc = dao__collect_scaffold_dirs(pstOpt->pcFlow, &stDirs);
  if (DAO_ERR_OK != eRc)
  {
    (void)dao_err_set(pstErr, DAO_ERR_IO, "out of memory building scaffold dir list");
    goto fail;
  }
  eRc = dao__check_target_safety(stRealRoot.pcData, pstOpt->pcFlow, pstOpt->bForce, &stDirs,
                                 pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }

  /* 创建标准目录树（仅将新创建的目录记录至 stDirsCreated） */
  for (uIdx = 0u; uIdx < stDirs.uLen; uIdx++)
  {
    bool_t bExisted = DM_FALSE;
    eRc = dao_plat_path_join(&stFull, stRealRoot.pcData, stDirs.ppcItems[uIdx]);
    if (DAO_ERR_OK != eRc)
    {
      (void)dao_err_set(pstErr, DAO_ERR_IO, "failed to join dir path: %s", stDirs.ppcItems[uIdx]);
      goto fail;
    }
    bExisted = dao_plat_path_is_dir(stFull.pcData);
    if (DM_OK != dm_fs_mkdir_p(stFull.pcData, 0755))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to create dir: %s", stDirs.ppcItems[uIdx]);
      goto fail;
    }
    if (DM_FALSE == bExisted)
    {
      if (DAO_ERR_OK != dao_sv_push(&pstRes->stDirsCreated, stDirs.ppcItems[uIdx]))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_IO, "out of memory recording created dir");
        goto fail;
      }
    }
  }

  /* 原子写入 5 个标准骨架文件 */
  dao_sb_clear(&stRel);
  (void)dao_sb_appendf(&stRel, "yong/%s/config.toml", pstOpt->pcFlow);
  eRc = dao__render_config_toml(pstOpt->pcFlow, stTitle.pcData, &stRoles, &stBody);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__write_scaffold_file(stRealRoot.pcData, stRel.pcData, &stBody,
                                   &pstRes->stFilesWritten, pstErr);
  }
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }

  dao_sb_clear(&stRel);
  (void)dao_sb_appendf(&stRel, "yong/%s/qi/public/config/machine.example.json", pstOpt->pcFlow);
  eRc = dao__render_machine_example(pstOpt->pcFlow, stTitle.pcData, &stBody);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__write_scaffold_file(stRealRoot.pcData, stRel.pcData, &stBody,
                                   &pstRes->stFilesWritten, pstErr);
  }
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }

  dao_sb_clear(&stRel);
  (void)dao_sb_appendf(&stRel, "yong/%s/skill/%s/SKILL.md", pstOpt->pcFlow, pstOpt->pcFlow);
  eRc = dao__render_skill_md(pstOpt->pcFlow, stTitle.pcData, &stBody);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__write_scaffold_file(stRealRoot.pcData, stRel.pcData, &stBody,
                                   &pstRes->stFilesWritten, pstErr);
  }
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }

  dao_sb_clear(&stRel);
  (void)dao_sb_appendf(&stRel, "yong/%s/README.md", pstOpt->pcFlow);
  eRc = dao__render_readme_md(pstOpt->pcFlow, stTitle.pcData, &stRoles, &stBody);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__write_scaffold_file(stRealRoot.pcData, stRel.pcData, &stBody,
                                   &pstRes->stFilesWritten, pstErr);
  }
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }

  dao_sb_clear(&stRel);
  (void)dao_sb_appendf(&stRel, "yong/%s/lib/README.md", pstOpt->pcFlow);
  eRc = dao__render_lib_readme_md(pstOpt->pcFlow, stTitle.pcData, &stBody);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__write_scaffold_file(stRealRoot.pcData, stRel.pcData, &stBody,
                                   &pstRes->stFilesWritten, pstErr);
  }
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }

  dao_sb_clear(&stRel);
  (void)dao_sb_appendf(&stRel, "yong/%s", pstOpt->pcFlow);
  (void)dao_plat_path_join(&stFlowDir, stRealRoot.pcData, stRel.pcData);
  pstRes->pcFlow = dao_strdup(pstOpt->pcFlow);
  pstRes->pcFlowPath = dao_strdup(stFlowDir.pcData);
  if ((NULL == pstRes->pcFlow) || (NULL == pstRes->pcFlowPath))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "out of memory populating init-flow result");
    goto fail;
  }

  dao_sv_free(&stDirs);
  dao_sv_free(&stRoles);
  dao_sb_free(&stBody);
  dao_sb_free(&stRel);
  dao_sb_free(&stFull);
  dao_sb_free(&stTitle);
  dao_sb_free(&stFlowDir);
  dao_sb_free(&stRealRoot);
  return DAO_ERR_OK;

fail:
  dao_init_flow_res_free(pstRes);
  dao_sv_free(&stDirs);
  dao_sv_free(&stRoles);
  dao_sb_free(&stBody);
  dao_sb_free(&stRel);
  dao_sb_free(&stFull);
  dao_sb_free(&stTitle);
  dao_sb_free(&stFlowDir);
  dao_sb_free(&stRealRoot);
  return eRc;
}
