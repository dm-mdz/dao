/**
 ******************************************************************************
 * @file    dao_probe.c
 * @author  dao
 * @version 0.2.1
 * @brief   自动上下文水位探测、双指标红区告警、折后 STATE.md 胶囊注入与
 *          交账真实执行轨迹卡/5 项言行自动对账（DAO-027 ~ DAO-031）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>
#include <dm/sha256.h>

#include <ctype.h>  /* isspace */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtoull */
#include <string.h> /* strcmp / strncmp / strlen / strstr / strchr / memset */

static bool_t dao__env_get(dm_in const char *pcKey, dm_out char *pcBuf, dm_in size_t uBufSz)
{
  if ((NULL == pcKey) || (NULL == pcBuf) || (0u == uBufSz))
  {
    return DM_FALSE;
  }
  pcBuf[0] = '\0';
  return ((DM_OK == dao_plat_getenv(pcKey, pcBuf, uBufSz)) && ('\0' != pcBuf[0])) ? DM_TRUE
                                                                                   : DM_FALSE;
}

static bool_t dao__env_has(dm_in const char *pcKey)
{
  char acBuf[256];

  return dao__env_get(pcKey, acBuf, sizeof(acBuf));
}

static bool_t dao__conv_id_safe(dm_in const char *pcId)
{
  size_t uIdx = 0u;

  if ((NULL == pcId) || ('\0' == pcId[0]))
  {
    return DM_FALSE;
  }
  if (NULL != strstr(pcId, ".."))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; '\0' != pcId[uIdx]; uIdx++)
  {
    if (('/' == pcId[uIdx]) || ('\\' == pcId[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

const char *dao_probe_zone_str(dm_in dao_ctx_zone_et eZone)
{
  if (DAO_ZONE_RED == eZone)
  {
    return "RED";
  }
  if (DAO_ZONE_YELLOW == eZone)
  {
    return "YELLOW";
  }
  return "GREEN";
}

dao_ctx_zone_et dao_probe_eval_zone(dm_in uint32 u32Compacts, dm_in uint64 u64PeakTok,
                                    dm_in const dao_cfg_ctx_health_st *pstCfg)
{
  uint32 u32YComp = ((NULL != pstCfg) && (pstCfg->u32YellowCompacts > 0u))
                        ? pstCfg->u32YellowCompacts
                        : 3u;
  uint32 u32RComp =
      ((NULL != pstCfg) && (pstCfg->u32RedCompacts > 0u)) ? pstCfg->u32RedCompacts : 5u;

  (void)u64PeakTok; /* 仅保持签名向后兼容；表 2 红黄绿区彻底与历史峰值解耦 */
  if (u32Compacts >= u32RComp)
  {
    return DAO_ZONE_RED;
  }
  if (u32Compacts >= u32YComp)
  {
    return DAO_ZONE_YELLOW;
  }
  return DAO_ZONE_GREEN;
}

static bool_t dao__contains_ci(dm_in const char *pcHay, dm_in const char *pcNeedle)
{
  size_t uNLen = 0u;
  const char *pcP = NULL;

  if ((NULL == pcHay) || (NULL == pcNeedle) || ('\0' == pcNeedle[0]))
  {
    return DM_FALSE;
  }
  uNLen = strlen(pcNeedle);
  for (pcP = pcHay; '\0' != *pcP; pcP++)
  {
    if (0 == dao_strncasecmp(pcP, pcNeedle, uNLen))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__norm_prefix_key(dm_in const char *pcRaw, dm_out char *pcOut, dm_in size_t uCap)
{
  const char *pcStart = pcRaw;
  const char *pcEnd = NULL;
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  pcOut[0] = '\0';
  if (NULL == pcStart)
  {
    return;
  }
  while (('\0' != *pcStart) && (0 != isspace((unsigned char)*pcStart)))
  {
    pcStart++;
  }
  pcEnd = pcStart + strlen(pcStart);
  while ((pcEnd > pcStart) && (0 != isspace((unsigned char)pcEnd[-1])))
  {
    pcEnd--;
  }
  uLen = (pcEnd > pcStart) ? (size_t)(pcEnd - pcStart) : 0u;
  if (uLen >= uCap)
  {
    uLen = uCap - 1u;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char u8Ch = (unsigned char)pcStart[uIdx];
    pcOut[uIdx] = (char)((u8Ch >= 'A' && u8Ch <= 'Z') ? (u8Ch + ('a' - 'A')) : u8Ch);
  }
  pcOut[uLen] = '\0';
  return;
}

static void dao__norm_host_name(dm_in const char *pcRaw, dm_out char *pcOut, dm_in size_t uCap)
{
  char acLow[32];

  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  pcOut[0] = '\0';
  dao__norm_prefix_key(pcRaw, acLow, sizeof(acLow));
  if ('\0' == acLow[0])
  {
    return;
  }
  if ((0 == strcmp(acLow, "antigravity_cli")) || (0 == strcmp(acLow, "antigravity-cli")) ||
      (0 == strcmp(acLow, "agy")) || (0 == strcmp(acLow, "agy_cli")) ||
      (0 == strcmp(acLow, "agy-cli")))
  {
    (void)snprintf(pcOut, uCap, "antigravity_cli");
    return;
  }
  if ((0 == strcmp(acLow, "antigravity")) || (0 == strcmp(acLow, "antigravity_ide")) ||
      (0 == strcmp(acLow, "antigravity-ide")))
  {
    (void)snprintf(pcOut, uCap, "antigravity");
    return;
  }
  (void)snprintf(pcOut, uCap, "%s", acLow);
  return;
}

static bool_t dao__is_antigravity_cli_hint(dm_in const char *pcPath)
{
  char acAppData[1024];

  if ((NULL != pcPath) && (DM_TRUE == dao__contains_ci(pcPath, "antigravity-cli")))
  {
    return DM_TRUE;
  }
  if ((DM_TRUE == dao__env_get("ANTIGRAVITY_APP_DATA_DIR", acAppData, sizeof(acAppData))) &&
      (DM_TRUE == dao__contains_ci(acAppData, "antigravity-cli")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static uint64 dao__lookup_host_window(dm_in const char *pcNormHost,
                                      dm_in const dao_cfg_ctx_health_st *pstCfg)
{
  static const struct
  {
    const char *pcHost;
    uint64 u64Win;
  } s_astHostBuiltins[] = {{"antigravity", 524288u},
                           {"antigravity_cli", 1000000u},
                           {"opencode", 1000000u},
                           {"dsh", 1000000u},
                           {"codex", 272000u}};
  size_t uIdx = 0u;

  if ((NULL == pcNormHost) || ('\0' == pcNormHost[0]))
  {
    return 0u;
  }
  if ((NULL != pstCfg) && (pstCfg->stHostWindows.uLen > 0u))
  {
    for (uIdx = 0u; uIdx < pstCfg->stHostWindows.uLen; uIdx++)
    {
      const char *pcRawKey = pstCfg->stHostWindows.pstItems[uIdx].pcKey;
      const char *pcRawVal = pstCfg->stHostWindows.pstItems[uIdx].pcVal;
      char acKey[32];
      uint64 u64W = 0u;
      if ((NULL == pcRawKey) || (NULL == pcRawVal))
      {
        continue;
      }
      dao__norm_host_name(pcRawKey, acKey, sizeof(acKey));
      if (0 == strcmp(acKey, pcNormHost))
      {
        u64W = (uint64)strtoull(pcRawVal, NULL, 10);
        if (u64W > 0u)
        {
          return u64W;
        }
      }
    }
  }
  for (uIdx = 0u; uIdx < (sizeof(s_astHostBuiltins) / sizeof(s_astHostBuiltins[0])); uIdx++)
  {
    if (0 == strcmp(pcNormHost, s_astHostBuiltins[uIdx].pcHost))
    {
      return s_astHostBuiltins[uIdx].u64Win;
    }
  }
  return 0u;
}

static uint64 dao__lookup_model_window(dm_in const char *pcModel,
                                       dm_in const dao_cfg_ctx_health_st *pstCfg,
                                       dm_out bool_t *pbExplicitModel)
{
  /* 校准 2026-12 内置模型窗口表（最长前缀优先：现役 1M，老代小窗口显式列出） */
  static const struct
  {
    const char *pcPrefix;
    uint64 u64Win;
  } s_astBuiltins[] = {{"claude-", 1000000u},          {"gemini-", 1000000u},
                       {"deepseek-v4", 1000000u},      {"deepseek-flash", 1000000u},
                       {"deepseek", 1000000u},         {"deepseek-v3", 128000u},
                       {"deepseek-r1", 128000u},       {"claude-3", 200000u},
                       {"claude-4-0", 200000u},        {"claude-haiku-4-5", 200000u},
                       {"gpt-4", 128000u},             {"o3", 200000u},
                       {"o4", 200000u},                {"gpt-5", 272000u},
                       {"codex", 272000u}};
  char acNorm[64];
  size_t uIdx = 0u;
  size_t uBestLen = 0u;
  uint64 u64BestWin = 0u;

  if (NULL != pbExplicitModel)
  {
    *pbExplicitModel = DM_FALSE;
  }
  if ((NULL == pcModel) || ('\0' == pcModel[0]))
  {
    return 0u;
  }
  dao_model_name_normalize(pcModel, acNorm, sizeof(acNorm));
  if (0 == strcmp(acNorm, "unknown"))
  {
    return 0u;
  }

  /* 1. 优先查配置 [context_health.model_windows] 最长前缀 */
  if ((NULL != pstCfg) && (pstCfg->stModelWindows.uLen > 0u))
  {
    for (uIdx = 0u; uIdx < pstCfg->stModelWindows.uLen; uIdx++)
    {
      const char *pcRawKey = pstCfg->stModelWindows.pstItems[uIdx].pcKey;
      const char *pcRawVal = pstCfg->stModelWindows.pstItems[uIdx].pcVal;
      char acKey[64];
      size_t uKLen = 0u;
      uint64 u64W = 0u;
      if ((NULL == pcRawKey) || (NULL == pcRawVal))
      {
        continue;
      }
      dao__norm_prefix_key(pcRawKey, acKey, sizeof(acKey));
      uKLen = strlen(acKey);
      if ((uKLen > 0u) && (0 == strncmp(acNorm, acKey, uKLen)))
      {
        u64W = (uint64)strtoull(pcRawVal, NULL, 10);
        if ((u64W > 0u) && (uKLen > uBestLen))
        {
          uBestLen = uKLen;
          u64BestWin = u64W;
        }
      }
    }
    if ((uBestLen > 0u) && (u64BestWin > 0u))
    {
      if (NULL != pbExplicitModel)
      {
        *pbExplicitModel = DM_TRUE;
      }
      return u64BestWin;
    }
  }

  /* 2. 查内置 2026-12 模型窗口表最长前缀 */
  uBestLen = 0u;
  u64BestWin = 0u;
  for (uIdx = 0u; uIdx < (sizeof(s_astBuiltins) / sizeof(s_astBuiltins[0])); uIdx++)
  {
    size_t uPLen = strlen(s_astBuiltins[uIdx].pcPrefix);
    if ((0 == strncmp(acNorm, s_astBuiltins[uIdx].pcPrefix, uPLen)) && (uPLen > uBestLen))
    {
      uBestLen = uPLen;
      u64BestWin = s_astBuiltins[uIdx].u64Win;
    }
  }
  if ((u64BestWin > 0u) && (NULL != strstr(acNorm, "1m")))
  {
    u64BestWin = 1000000u;
  }
  return u64BestWin;
}

static uint64 dao__resolve_eff_window(dm_in const char *pcHost, dm_in const char *pcModel,
                                      dm_in uint64 u64ReportedWin,
                                      dm_in const dao_cfg_ctx_health_st *pstCfg,
                                      dm_out bool_t *pbExplicitModel)
{
  char acNormHost[32];
  uint64 u64HostWin = 0u;
  uint64 u64ModelWin = 0u;
  bool_t bExplicitModel = DM_FALSE;

  dao__norm_host_name(pcHost, acNormHost, sizeof(acNormHost));
  u64HostWin = dao__lookup_host_window(acNormHost, pstCfg);
  u64ModelWin = dao__lookup_model_window(pcModel, pstCfg, &bExplicitModel);
  if (NULL != pbExplicitModel)
  {
    *pbExplicitModel = bExplicitModel;
  }

  /* 1. 实读宿主窗口优先（若宿主为 antigravity IDE 且低于实报则受宿主 512K 封顶） */
  if (u64ReportedWin > 0u)
  {
    uint64 u64Eff = u64ReportedWin;
    if ((0 == strcmp(acNormHost, "antigravity")) && (u64HostWin > 0u) && (u64HostWin < u64Eff))
    {
      u64Eff = u64HostWin;
    }
    return u64Eff;
  }

  /* 2. 用户显式配置 [context_health.model_windows] 优先 */
  if ((DM_TRUE == bExplicitModel) && (u64ModelWin > 0u))
  {
    return u64ModelWin;
  }

  /* 3. 宿主窗口与模型窗口均有取 min，仅有其一取其一 */
  if ((u64HostWin > 0u) && (u64ModelWin > 0u))
  {
    return (u64HostWin < u64ModelWin) ? u64HostWin : u64ModelWin;
  }
  if (u64HostWin > 0u)
  {
    return u64HostWin;
  }
  return u64ModelWin;
}

uint64 dao_probe_effective_window_ex(dm_in const char *pcHost, dm_in const char *pcModel,
                                     dm_in uint64 u64ReportedWin,
                                     dm_in const dao_cfg_ctx_health_st *pstCfg)
{
  bool_t bIgn = DM_FALSE;

  return dao__resolve_eff_window(pcHost, pcModel, u64ReportedWin, pstCfg, &bIgn);
}

uint64 dao_probe_pre_compact_threshold_ex(dm_in const char *pcHost, dm_in const char *pcModel,
                                          dm_in uint64 u64ReportedWin,
                                          dm_in const dao_cfg_ctx_health_st *pstCfg)
{
  uint64 u64AbsFallback = ((NULL != pstCfg) && (pstCfg->u64PreCompactWarnTokens > 0u))
                              ? pstCfg->u64PreCompactWarnTokens
                              : 400000u;
  double dRatio = 0.70;
  bool_t bExplicitModel = DM_FALSE;
  uint64 u64EffWin = 0u;
  uint64 u64ByRatio = 0u;

  if ((NULL != pstCfg) && (0.0 != pstCfg->dPreCompactWarnRatio))
  {
    dRatio = pstCfg->dPreCompactWarnRatio;
  }
  if ((dRatio <= 0.0) || (dRatio >= 1.0))
  {
    return u64AbsFallback;
  }
  u64EffWin = dao__resolve_eff_window(pcHost, pcModel, u64ReportedWin, pstCfg, &bExplicitModel);
  if (0u == u64EffWin)
  {
    return u64AbsFallback;
  }
  u64ByRatio = (uint64)((double)u64EffWin * dRatio + 1e-9);
  if (DM_TRUE == bExplicitModel)
  {
    return u64ByRatio;
  }
  return (u64ByRatio < u64AbsFallback) ? u64ByRatio : u64AbsFallback;
}

bool_t dao_probe_pre_compact_warn_ex(dm_in uint64 u64CurrentTok, dm_in const char *pcHost,
                                     dm_in const char *pcModel, dm_in uint64 u64ReportedWin,
                                     dm_in const dao_cfg_ctx_health_st *pstCfg)
{
  uint64 u64Warn = dao_probe_pre_compact_threshold_ex(pcHost, pcModel, u64ReportedWin, pstCfg);

  return (u64CurrentTok >= u64Warn) ? DM_TRUE : DM_FALSE;
}

uint64 dao_probe_pre_compact_threshold(dm_in const char *pcModel,
                                       dm_in const dao_cfg_ctx_health_st *pstCfg)
{
  return dao_probe_pre_compact_threshold_ex(NULL, pcModel, 0u, pstCfg);
}

bool_t dao_probe_pre_compact_warn_for(dm_in uint64 u64CurrentTok, dm_in const char *pcModel,
                                      dm_in const dao_cfg_ctx_health_st *pstCfg)
{
  return dao_probe_pre_compact_warn_ex(u64CurrentTok, NULL, pcModel, 0u, pstCfg);
}

bool_t dao_probe_pre_compact_warn(dm_in uint64 u64CurrentTok,
                                  dm_in const dao_cfg_ctx_health_st *pstCfg)
{
  return dao_probe_pre_compact_warn_ex(u64CurrentTok, NULL, NULL, 0u, pstCfg);
}

static bool_t dao__try_antigravity_id(dm_in const char *pcConvId, dm_out dao_sb_st *pstOutPath)
{
  char acEnvBuf[1024];
  dao_sb_st stCand;

  if (DM_FALSE == dao__conv_id_safe(pcConvId))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stCand);
  if (DM_TRUE == dao__env_get("ANTIGRAVITY_APP_DATA_DIR", acEnvBuf, sizeof(acEnvBuf)))
  {
    (void)dao_sb_appendf(&stCand, "%s/brain/%s/.system_generated/logs/transcript.jsonl", acEnvBuf,
                         pcConvId);
  }
  else
  {
    if ((DM_TRUE == dao__env_get("HOME", acEnvBuf, sizeof(acEnvBuf))) ||
        (DM_TRUE == dao__env_get("USERPROFILE", acEnvBuf, sizeof(acEnvBuf))))
    {
      (void)dao_sb_appendf(&stCand,
                           "%s/.gemini/antigravity/brain/%s/.system_generated/logs/transcript.jsonl",
                           acEnvBuf, pcConvId);
    }
  }
  if ((stCand.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stCand.pcData)))
  {
    (void)dao_sb_append(pstOutPath, stCand.pcData);
    dao_sb_free(&stCand);
    return DM_TRUE;
  }
  dao_sb_free(&stCand);
  return DM_FALSE;
}

static bool_t dao__codex_sessions_dir(dm_out dao_sb_st *pstOutDir)
{
  char acEnvBuf[1024];

  dao_sb_init(pstOutDir);
  if (DM_TRUE == dao__env_get("CODEX_HOME", acEnvBuf, sizeof(acEnvBuf)))
  {
    (void)dao_sb_appendf(pstOutDir, "%s/sessions", acEnvBuf);
  }
  else
  {
    if ((DM_TRUE == dao__env_get("HOME", acEnvBuf, sizeof(acEnvBuf))) ||
        (DM_TRUE == dao__env_get("USERPROFILE", acEnvBuf, sizeof(acEnvBuf))))
    {
      (void)dao_sb_appendf(pstOutDir, "%s/.codex/sessions", acEnvBuf);
    }
  }
  if ((pstOutDir->uLen > 0u) && (DM_TRUE == dao_plat_path_is_dir(pstOutDir->pcData)))
  {
    return DM_TRUE;
  }
  dao_sb_free(pstOutDir);
  return DM_FALSE;
}

static bool_t dao__codex_env_active(void)
{
  dao_kvlist_st stKv;
  bool_t bActive = DM_FALSE;

  dao_kv_init(&stKv);
  if ((DAO_ERR_OK == dao_plat_collect_env_prefix("CODEX_", &stKv)) && (stKv.uLen > 0u))
  {
    bActive = DM_TRUE;
  }
  dao_kv_free(&stKv);
  return bActive;
}

typedef enum dao__active_host
{
  DAO__HOST_NONE = 0,
  DAO__HOST_OPENCODE = 1,
  DAO__HOST_CODEX = 2,
  DAO__HOST_ANTIGRAVITY = 3
} dao__active_host_et;

/* 内层活跃宿主优先判定：显式 host > OpenCode > Codex > Antigravity */
static dao__active_host_et dao__detect_active_host(dm_in const char *pcExplicitHost)
{
  char acVal[256];

  if ((NULL != pcExplicitHost) && ('\0' != pcExplicitHost[0]))
  {
    char acNorm[32];
    dao__norm_host_name(pcExplicitHost, acNorm, sizeof(acNorm));
    if (0 == strcmp(acNorm, "opencode"))
    {
      return DAO__HOST_OPENCODE;
    }
    if (0 == strcmp(acNorm, "codex"))
    {
      return DAO__HOST_CODEX;
    }
    if ((0 == strcmp(acNorm, "antigravity")) || (0 == strcmp(acNorm, "antigravity_cli")))
    {
      return DAO__HOST_ANTIGRAVITY;
    }
  }
  if ((DM_TRUE == dao__env_get("AI_AGENT", acVal, sizeof(acVal))) &&
      (0 == dao_strcasecmp(acVal, "opencode")))
  {
    return DAO__HOST_OPENCODE;
  }
  if ((DM_TRUE == dao__env_get("OPENCODE", acVal, sizeof(acVal))) && (0 == strcmp(acVal, "1")))
  {
    return DAO__HOST_OPENCODE;
  }
  if (DM_TRUE == dao__env_has("OPENCODE_SESSION_ID"))
  {
    return DAO__HOST_OPENCODE;
  }
  if ((DM_TRUE == dao__env_has("CODEX_SESSION_ID")) ||
      (DM_TRUE == dao__env_has("CODEX_THREAD_ID")) || (DM_TRUE == dao__codex_env_active()))
  {
    return DAO__HOST_CODEX;
  }
  if ((DM_TRUE == dao__env_has("ANTIGRAVITY_CONVERSATION_ID")) ||
      (DM_TRUE == dao__env_has("AGY_CONVERSATION_ID")))
  {
    return DAO__HOST_ANTIGRAVITY;
  }
  return DAO__HOST_NONE;
}

static void dao__resolve_host_name(dm_in const char *pcExplicitHost, dm_in const char *pcPath,
                                   dm_in const char *pcProbeSource, dm_in bool_t bSawCodex,
                                   dm_out char acOut[32])
{
  char acAiAgent[128];
  dao__active_host_et eAct = DAO__HOST_NONE;

  acOut[0] = '\0';
  if ((NULL != pcExplicitHost) && ('\0' != pcExplicitHost[0]))
  {
    dao__norm_host_name(pcExplicitHost, acOut, 32u);
    if ((0 == strcmp(acOut, "antigravity")) && (DM_TRUE == dao__is_antigravity_cli_hint(pcPath)))
    {
      (void)snprintf(acOut, 32u, "antigravity_cli");
    }
    return;
  }
  {
    char acEnvHost[64];
    if (DM_TRUE == dao__env_get("DAO_HOST", acEnvHost, sizeof(acEnvHost)))
    {
      dao__norm_host_name(acEnvHost, acOut, 32u);
      if ((0 == strcmp(acOut, "antigravity")) && (DM_TRUE == dao__is_antigravity_cli_hint(pcPath)))
      {
        (void)snprintf(acOut, 32u, "antigravity_cli");
      }
      if ('\0' != acOut[0])
      {
        return;
      }
    }
  }
  if ((NULL != pcPath) && ('\0' != pcPath[0]))
  {
    if (DM_TRUE == dao__contains_ci(pcPath, "antigravity-cli"))
    {
      (void)snprintf(acOut, 32u, "antigravity_cli");
      return;
    }
    if ((DM_TRUE == dao__contains_ci(pcPath, "antigravity")) ||
        (NULL != strstr(pcPath, ".system_generated/logs/transcript.jsonl")) ||
        (NULL != strstr(pcPath, ".system_generated\\logs\\transcript.jsonl")))
    {
      (void)snprintf(acOut, 32u, "%s",
                     (DM_TRUE == dao__is_antigravity_cli_hint(pcPath)) ? "antigravity_cli"
                                                                       : "antigravity");
      return;
    }
    if (DM_TRUE == dao__contains_ci(pcPath, ".codex"))
    {
      (void)snprintf(acOut, 32u, "codex");
      return;
    }
  }
  if ((NULL != pcProbeSource) && ('\0' != pcProbeSource[0]))
  {
    if (0 == strncmp(pcProbeSource, "opencode", 8u))
    {
      (void)snprintf(acOut, 32u, "opencode");
      return;
    }
    if (0 == strncmp(pcProbeSource, "codex", 5u))
    {
      (void)snprintf(acOut, 32u, "codex");
      return;
    }
    if (0 == strncmp(pcProbeSource, "antigravity", 11u))
    {
      (void)snprintf(acOut, 32u, "%s",
                     (DM_TRUE == dao__is_antigravity_cli_hint(pcPath)) ? "antigravity_cli"
                                                                       : "antigravity");
      return;
    }
  }
  if (DM_TRUE == bSawCodex)
  {
    (void)snprintf(acOut, 32u, "codex");
    return;
  }
  eAct = dao__detect_active_host(NULL);
  if (DAO__HOST_OPENCODE == eAct)
  {
    (void)snprintf(acOut, 32u, "opencode");
    return;
  }
  if (DAO__HOST_CODEX == eAct)
  {
    (void)snprintf(acOut, 32u, "codex");
    return;
  }
  if (DAO__HOST_ANTIGRAVITY == eAct)
  {
    (void)snprintf(acOut, 32u, "%s",
                   (DM_TRUE == dao__is_antigravity_cli_hint(pcPath)) ? "antigravity_cli"
                                                                     : "antigravity");
    return;
  }
  if ((DM_TRUE == dao__env_get("AI_AGENT", acAiAgent, sizeof(acAiAgent))) &&
      (0 == dao_strcasecmp(acAiAgent, "dsh")))
  {
    (void)snprintf(acOut, 32u, "dsh");
    return;
  }
  if (DM_TRUE == dao__env_has("DSH_SESSION_ID"))
  {
    (void)snprintf(acOut, 32u, "dsh");
    return;
  }
  return;
}

typedef struct dao__bf_mcp_scan
{
  const char *pcDir;
  bool_t bFound;
} dao__bf_mcp_scan_st;

static int dao__bf_mcp_scandir_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao__bf_mcp_scan_st *pstS = (dao__bf_mcp_scan_st *)pvUser;
  dao_sb_st stFull;
  bool_t bIsDir = DM_FALSE;

  if ((NULL == pcName) || (0 == strcmp(pcName, ".")) || (0 == strcmp(pcName, "..")))
  {
    return 0;
  }
  if ((0 != dao_strcasecmp(pcName, "botflow")) &&
      !((strlen(pcName) >= 8u) &&
        ((0 == strncmp(pcName, "botflow_", 8u)) || (0 == strncmp(pcName, "BOTFLOW_", 8u)))))
  {
    return 0;
  }
  if (DAO_DIRENT_DIR == iType)
  {
    bIsDir = DM_TRUE;
  }
  else if (DAO_DIRENT_UNKNOWN == iType)
  {
    dao_sb_init(&stFull);
    (void)dao_plat_path_join(&stFull, pstS->pcDir, pcName);
    bIsDir = dao_plat_path_is_dir(stFull.pcData);
    dao_sb_free(&stFull);
  }
  if (DM_TRUE == bIsDir)
  {
    pstS->bFound = DM_TRUE;
    return 1;
  }
  return 0;
}

void dao_probe_detect_orchestrator(dm_in const char *pcExplicitOrch, dm_out char *pcOut,
                                   dm_in size_t uCap)
{
  char acVal[256];
  char acAppDir[1024];
  dao_kvlist_st stKv;

  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  pcOut[0] = '\0';
  /* 1. 显式 --orchestrator / JSON orchestrator */
  if ((NULL != pcExplicitOrch) && ('\0' != pcExplicitOrch[0]))
  {
    dao__norm_prefix_key(pcExplicitOrch, pcOut, uCap);
    if ('\0' != pcOut[0])
    {
      return;
    }
  }
  /* 2. 显式环境变量 DAO_ORCHESTRATOR */
  if (DM_TRUE == dao__env_get("DAO_ORCHESTRATOR", acVal, sizeof(acVal)))
  {
    dao__norm_prefix_key(acVal, pcOut, uCap);
    if ('\0' != pcOut[0])
    {
      return;
    }
  }
  /* 3. 平台前缀环境变量 BOTFLOW_* */
  dao_kv_init(&stKv);
  if ((DAO_ERR_OK == dao_plat_collect_env_prefix("BOTFLOW_", &stKv)) && (stKv.uLen > 0u))
  {
    dao_kv_free(&stKv);
    (void)snprintf(pcOut, uCap, "botflow");
    return;
  }
  dao_kv_free(&stKv);
  /* 4. 实证路径特征：ANTIGRAVITY_APP_DATA_DIR 含 botflow-desktop 或 <dir>/mcp/botflow* */
  if (DM_TRUE == dao__env_get("ANTIGRAVITY_APP_DATA_DIR", acAppDir, sizeof(acAppDir)))
  {
    dao_sb_st stMcpDir;
    if (DM_TRUE == dao__contains_ci(acAppDir, "botflow-desktop"))
    {
      (void)snprintf(pcOut, uCap, "botflow");
      return;
    }
    dao_sb_init(&stMcpDir);
    (void)dao_plat_path_join(&stMcpDir, acAppDir, "mcp");
    if (DM_TRUE == dao_plat_path_is_dir(stMcpDir.pcData))
    {
      dao__bf_mcp_scan_st stScan;
      stScan.pcDir = stMcpDir.pcData;
      stScan.bFound = DM_FALSE;
      (void)dao_plat_scandir(stMcpDir.pcData, dao__bf_mcp_scandir_cb, &stScan);
      if (DM_TRUE == stScan.bFound)
      {
        dao_sb_free(&stMcpDir);
        (void)snprintf(pcOut, uCap, "botflow");
        return;
      }
    }
    dao_sb_free(&stMcpDir);
  }
  /* 5. 兜底 none */
  (void)snprintf(pcOut, uCap, "none");
  return;
}

void dao_probe_detect_runtime(dm_in const char *pcExplicitHost, dm_in const char *pcPath,
                              dm_in const char *pcProbeSource, dm_in bool_t bSawCodex,
                              dm_out char *pcOut, dm_in size_t uCap)
{
  char acRes[32];

  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  dao__resolve_host_name(pcExplicitHost, pcPath, pcProbeSource, bSawCodex, acRes);
  if ('\0' != acRes[0])
  {
    (void)snprintf(pcOut, uCap, "%s", acRes);
  }
  else
  {
    (void)snprintf(pcOut, uCap, "unknown");
  }
  return;
}

static void dao__push_unique_card(dm_io dao_json_st *pstArr, dm_in const char *pcCard)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType) || (NULL == pcCard) ||
      ('\0' == pcCard[0]))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) && (0 == strcmp(pstIt->u.pcStr, pcCard)))
    {
      return;
    }
  }
  (void)dao_json_arr_push(pstArr, dao_json_new_str(pcCard));
  return;
}

void dao_probe_build_active_harness(dm_in const dao_config_st *pstCfg,
                                    dm_in const char *pcOrchestrator, dm_in const char *pcRuntime,
                                    dm_io dao_json_st *pstOutObj)
{
  const char *pcOrch =
      ((NULL != pcOrchestrator) && ('\0' != pcOrchestrator[0])) ? pcOrchestrator : "none";
  const char *pcRt = ((NULL != pcRuntime) && ('\0' != pcRuntime[0])) ? pcRuntime : "unknown";
  const dao_cfg_harness_st *pstDef = NULL;
  const dao_cfg_harness_st *pstRt = NULL;
  const dao_cfg_harness_st *pstOrch = NULL;
  dao_json_st *pstAh = NULL;
  dao_json_st *pstCards = NULL;
  dao_json_st *pstCaps = NULL;
  bool_t bEv = DM_FALSE;
  bool_t bDefer = DM_FALSE;
  bool_t bSlice = DM_FALSE;

  if (NULL == pstOutObj)
  {
    return;
  }
  pstAh = dao_json_new_obj();
  pstCards = dao_json_new_arr();
  pstCaps = dao_json_new_obj();
  if (NULL != pstCfg)
  {
    pstDef = dao_config_find_harness(pstCfg, "default");
    if ((0 != dao_strcasecmp(pcRt, "unknown")) && (0 != dao_strcasecmp(pcRt, "default")))
    {
      pstRt = dao_config_find_harness(pstCfg, pcRt);
    }
    if ((0 != dao_strcasecmp(pcOrch, "none")) && (0 != dao_strcasecmp(pcOrch, "default")))
    {
      pstOrch = dao_config_find_harness(pstCfg, pcOrch);
    }
  }
  if (NULL != pstDef)
  {
    dao__push_unique_card(pstCards, pstDef->pcCard);
    bEv = pstDef->bEventDrivenWake;
    bDefer = pstDef->bSupportsDeferHandoff;
    bSlice = pstDef->bRoleSliceMemory;
  }
  if (NULL != pstRt)
  {
    dao__push_unique_card(pstCards, pstRt->pcCard);
    bEv = pstRt->bEventDrivenWake;
    bDefer = pstRt->bSupportsDeferHandoff;
    bSlice = pstRt->bRoleSliceMemory;
  }
  if (NULL != pstOrch)
  {
    dao__push_unique_card(pstCards, pstOrch->pcCard);
    bEv = pstOrch->bEventDrivenWake;
    bDefer = pstOrch->bSupportsDeferHandoff;
    bSlice = pstOrch->bRoleSliceMemory;
  }
  dao_jset_str(pstAh, "orchestrator", pcOrch);
  dao_jset_str(pstAh, "runtime", pcRt);
  (void)dao_json_obj_set(pstAh, "cards", pstCards);
  dao_jset_bool(pstCaps, "event_driven_wake", bEv);
  dao_jset_bool(pstCaps, "supports_defer_handoff", bDefer);
  dao_jset_bool(pstCaps, "role_slice_memory", bSlice);
  (void)dao_json_obj_set(pstAh, "capabilities", pstCaps);
  (void)dao_json_obj_set(pstOutObj, "active_harness", pstAh);
  return;
}

static void dao__norm_dir_path(dm_in const char *pcIn, dm_out dao_sb_st *pstOut)
{
  dao_sb_init(pstOut);
  if ((NULL == pcIn) || ('\0' == pcIn[0]))
  {
    return;
  }
  if (DAO_ERR_OK != dao_plat_path_realpath(pcIn, pstOut))
  {
    dao_sb_clear(pstOut);
    (void)dao_sb_append(pstOut, pcIn);
  }
  if (NULL != pstOut->pcData)
  {
    dao_path_norm_slashes(pstOut->pcData);
    while ((pstOut->uLen > 1u) && ('/' == pstOut->pcData[pstOut->uLen - 1u]))
    {
      pstOut->pcData[--pstOut->uLen] = '\0';
    }
  }
  return;
}

static bool_t dao__codex_read_meta_cwd(dm_in const char *pcPath, dm_out dao_sb_st *pstOutCwd)
{
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  const char *pcCur = NULL;
  dao_sb_st stLine;
  unsigned uLinesRead = 0u;
  bool_t bMatched = DM_FALSE;

  dao_sb_init(pstOutCwd);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  if (DM_OK != dm_fs_read_file(pcPath, (size_t)64u * 1024u * 1024u, &pcRaw, &uRawLen))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stLine);
  pcCur = (NULL != pcRaw) ? pcRaw : "";
  while ((uLinesRead < 5u) && (DM_FALSE == bMatched) && ('\0' != *pcCur))
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    bool_t bTooLong = (uLen >= ((size_t)512u * 1024u)) ? DM_TRUE : DM_FALSE;

    uLinesRead++;
    if ((DM_FALSE == bTooLong) && (uLen > 0u))
    {
      dao_json_st *pstObj = NULL;
      dao_error_st stIgn;
      dao_sb_clear(&stLine);
      (void)dao_sb_append_n(&stLine, pcCur, uLen);
      dao_err_clear(&stIgn);
      if ((DAO_ERR_OK == dao_json_parse(stLine.pcData, &pstObj, &stIgn)) &&
          (DAO_JSON_OBJ == pstObj->eType))
      {
        const char *pcType = dao_st_jstr(pstObj, "type");
        if ((NULL != pcType) && (0 == strcmp(pcType, "session_meta")))
        {
          const dao_json_st *pstPayload = dao_json_obj_get(pstObj, "payload");
          if ((NULL != pstPayload) && (DAO_JSON_OBJ == pstPayload->eType))
          {
            const char *pcCwd = dao_st_jstr(pstPayload, "cwd");
            if ((NULL != pcCwd) && ('\0' != pcCwd[0]))
            {
              (void)dao_sb_append(pstOutCwd, pcCwd);
              bMatched = DM_TRUE;
            }
          }
          dao_json_free(pstObj);
          break;
        }
        dao_json_free(pstObj);
      }
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  dao_sb_free(&stLine);
  dm_free(pcRaw);
  return bMatched;
}

#define DAO__CODEX_MAX_VISITED 5000u

typedef struct dao__codex_walk
{
  const char *pcCurDir;
  const char *pcWantId;   /* 非 NULL 时精确匹配 -<id>.jsonl */
  const char *pcWantCwd;  /* 非 NULL 时匹配 session_meta.payload.cwd */
  unsigned uDepth;
  size_t uVisited;
  bool_t bFound;
  int64 i64BestMtime;
  dao_sb_st stBestPath;
} dao__codex_walk_st;

static bool_t dao__str_ends_with(dm_in const char *pcStr, dm_in const char *pcSuffix)
{
  size_t uSLen = strlen(pcStr);
  size_t uSufLen = strlen(pcSuffix);

  if (uSLen < uSufLen)
  {
    return DM_FALSE;
  }
  return (0 == strcmp(pcStr + (uSLen - uSufLen), pcSuffix)) ? DM_TRUE : DM_FALSE;
}

static void dao__codex_walk_dir(dm_io dao__codex_walk_st *pstW, dm_in const char *pcDir);

static int dao__codex_scandir_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao__codex_walk_st *pstW = (dao__codex_walk_st *)pvUser;
  dao_sb_st stFull;
  int64 i64Mtime = 0;
  uint64 u64Sz = 0u;

  if ((NULL == pcName) || (0 == strcmp(pcName, ".")) || (0 == strcmp(pcName, "..")))
  {
    return 0;
  }
  if (pstW->uVisited >= DAO__CODEX_MAX_VISITED)
  {
    return 1;
  }
  pstW->uVisited++;
  dao_sb_init(&stFull);
  (void)dao_plat_path_join(&stFull, pstW->pcCurDir, pcName);
  if ((DAO_DIRENT_DIR == iType) ||
      ((DAO_DIRENT_UNKNOWN == iType) && (DM_TRUE == dao_plat_path_is_dir(stFull.pcData))))
  {
    if ((pstW->uDepth < 6u) && (pstW->uVisited < DAO__CODEX_MAX_VISITED))
    {
      const char *pcPrevDir = pstW->pcCurDir;
      pstW->uDepth++;
      dao__codex_walk_dir(pstW, stFull.pcData);
      pstW->uDepth--;
      pstW->pcCurDir = pcPrevDir;
    }
    dao_sb_free(&stFull);
    return (pstW->uVisited >= DAO__CODEX_MAX_VISITED) ? 1 : 0;
  }
  if ((DAO_DIRENT_FILE != iType) &&
      ((DAO_DIRENT_UNKNOWN != iType) || (DM_FALSE == dao_plat_path_is_file(stFull.pcData))))
  {
    dao_sb_free(&stFull);
    return 0;
  }
  if (DM_FALSE == dao__str_ends_with(pcName, ".jsonl"))
  {
    dao_sb_free(&stFull);
    return 0;
  }
  if (NULL != pstW->pcWantId)
  {
    dao_sb_st stSuffix1;
    dao_sb_st stSuffix2;
    bool_t bHit = DM_FALSE;
    dao_sb_init(&stSuffix1);
    dao_sb_init(&stSuffix2);
    (void)dao_sb_appendf(&stSuffix1, "-%s.jsonl", pstW->pcWantId);
    (void)dao_sb_appendf(&stSuffix2, "%s.jsonl", pstW->pcWantId);
    bHit = ((DM_TRUE == dao__str_ends_with(pcName, stSuffix1.pcData)) ||
            (0 == strcmp(pcName, stSuffix2.pcData)))
               ? DM_TRUE
               : DM_FALSE;
    dao_sb_free(&stSuffix1);
    dao_sb_free(&stSuffix2);
    if (DM_TRUE == bHit)
    {
      (void)dao_plat_file_mtime_size(stFull.pcData, &i64Mtime, &u64Sz);
      if ((DM_FALSE == pstW->bFound) || (i64Mtime >= pstW->i64BestMtime))
      {
        pstW->bFound = DM_TRUE;
        pstW->i64BestMtime = i64Mtime;
        dao_sb_clear(&pstW->stBestPath);
        (void)dao_sb_append(&pstW->stBestPath, stFull.pcData);
      }
    }
    dao_sb_free(&stFull);
    return 0;
  }
  if ((NULL != pstW->pcWantCwd) && (0 == strncmp(pcName, "rollout-", 8u)))
  {
    if (DM_TRUE == dao_plat_file_mtime_size(stFull.pcData, &i64Mtime, &u64Sz))
    {
      if ((DM_FALSE == pstW->bFound) || (i64Mtime >= pstW->i64BestMtime))
      {
        dao_sb_st stRawCwd;
        if (DM_TRUE == dao__codex_read_meta_cwd(stFull.pcData, &stRawCwd))
        {
          dao_sb_st stNormMeta;
          dao__norm_dir_path(stRawCwd.pcData, &stNormMeta);
          if ((NULL != stNormMeta.pcData) && (0 == strcmp(stNormMeta.pcData, pstW->pcWantCwd)))
          {
            if ((DM_FALSE == pstW->bFound) || (i64Mtime > pstW->i64BestMtime) ||
                ((i64Mtime == pstW->i64BestMtime) &&
                 (NULL != pstW->stBestPath.pcData) &&
                 (strcmp(stFull.pcData, pstW->stBestPath.pcData) > 0)))
            {
              pstW->bFound = DM_TRUE;
              pstW->i64BestMtime = i64Mtime;
              dao_sb_clear(&pstW->stBestPath);
              (void)dao_sb_append(&pstW->stBestPath, stFull.pcData);
            }
          }
          dao_sb_free(&stNormMeta);
        }
        dao_sb_free(&stRawCwd);
      }
    }
  }
  dao_sb_free(&stFull);
  return 0;
}

static void dao__codex_walk_dir(dm_io dao__codex_walk_st *pstW, dm_in const char *pcDir)
{
  pstW->pcCurDir = pcDir;
  (void)dao_plat_scandir(pcDir, dao__codex_scandir_cb, pstW);
  return;
}

static bool_t dao__try_codex_id(dm_in const char *pcConvId, dm_out dao_sb_st *pstOutPath)
{
  dao_sb_st stSessDir;
  dao__codex_walk_st stW;

  if (DM_FALSE == dao__conv_id_safe(pcConvId))
  {
    return DM_FALSE;
  }
  if (DM_FALSE == dao__codex_sessions_dir(&stSessDir))
  {
    return DM_FALSE;
  }
  memset(&stW, 0, sizeof(stW));
  dao_sb_init(&stW.stBestPath);
  stW.pcWantId = pcConvId;
  dao__codex_walk_dir(&stW, stSessDir.pcData);
  dao_sb_free(&stSessDir);
  if ((DM_TRUE == stW.bFound) && (stW.stBestPath.uLen > 0u))
  {
    (void)dao_sb_append(pstOutPath, stW.stBestPath.pcData);
    dao_sb_free(&stW.stBestPath);
    return DM_TRUE;
  }
  dao_sb_free(&stW.stBestPath);
  return DM_FALSE;
}

static bool_t dao__try_codex_cwd(dm_in const char *pcCwdHint, dm_out dao_sb_st *pstOutPath)
{
  dao_sb_st stSessDir;
  dao_sb_st stRawCwd;
  dao_sb_st stNormCwd;
  dao__codex_walk_st stW;

  if (DM_FALSE == dao__codex_sessions_dir(&stSessDir))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stRawCwd);
  if ((NULL != pcCwdHint) && ('\0' != pcCwdHint[0]))
  {
    (void)dao_sb_append(&stRawCwd, pcCwdHint);
  }
  else
  {
    (void)dao_plat_path_getcwd(&stRawCwd);
  }
  if (0u == stRawCwd.uLen)
  {
    dao_sb_free(&stRawCwd);
    dao_sb_free(&stSessDir);
    return DM_FALSE;
  }
  dao__norm_dir_path(stRawCwd.pcData, &stNormCwd);
  dao_sb_free(&stRawCwd);
  if (0u == stNormCwd.uLen)
  {
    dao_sb_free(&stNormCwd);
    dao_sb_free(&stSessDir);
    return DM_FALSE;
  }
  memset(&stW, 0, sizeof(stW));
  dao_sb_init(&stW.stBestPath);
  stW.pcWantCwd = stNormCwd.pcData;
  dao__codex_walk_dir(&stW, stSessDir.pcData);
  dao_sb_free(&stNormCwd);
  dao_sb_free(&stSessDir);
  if ((DM_TRUE == stW.bFound) && (stW.stBestPath.uLen > 0u))
  {
    (void)dao_sb_append(pstOutPath, stW.stBestPath.pcData);
    dao_sb_free(&stW.stBestPath);
    return DM_TRUE;
  }
  dao_sb_free(&stW.stBestPath);
  return DM_FALSE;
}

static void dao__set_src(dm_out char acSource[32], dm_in const char *pcSrc)
{
  if (NULL != acSource)
  {
    (void)snprintf(acSource, 32u, "%s", (NULL != pcSrc) ? pcSrc : "");
  }
  return;
}

bool_t dao_probe_locate_transcript_ex(dm_in const dao_probe_locate_req_st *pstReq,
                                      dm_out dao_sb_st *pstOutPath,
                                      dm_out char acSource[32])
{
  const char *pcExplicit = (NULL != pstReq) ? pstReq->pcExplicit : NULL;
  const char *pcConvArg = (NULL != pstReq) ? pstReq->pcConversationId : NULL;
  const char *pcHost = (NULL != pstReq) ? pstReq->pcHost : NULL;
  const char *pcCwd = (NULL != pstReq) ? pstReq->pcCwd : NULL;
  dao__active_host_et eActiveHost = DAO__HOST_NONE;

  dao_sb_init(pstOutPath);
  dao__set_src(acSource, "");

  /* 1. 显式 transcript 路径最高优先级；显式传入却不存在时立即返回失败，严禁回退环境变量串话 */
  if ((NULL != pcExplicit) && ('\0' != pcExplicit[0]))
  {
    if (DM_TRUE == dao_plat_path_is_file(pcExplicit))
    {
      (void)dao_sb_append(pstOutPath, pcExplicit);
      dao__set_src(acSource, "explicit");
      return DM_TRUE;
    }
    return DM_FALSE;
  }

  /* 2. 显式 conversation_id 参数；显式传入却非法或未命中时立即返回失败，严禁回退环境变量或 cwd 盲猜 */
  if ((NULL != pcConvArg) && ('\0' != pcConvArg[0]))
  {
    if (DM_FALSE == dao__conv_id_safe(pcConvArg))
    {
      return DM_FALSE;
    }
    eActiveHost = dao__detect_active_host(pcHost);
    if (DAO__HOST_OPENCODE == eActiveHost)
    {
      return DM_FALSE;
    }
    if ((DAO__HOST_CODEX != eActiveHost) && (DM_TRUE == dao__try_antigravity_id(pcConvArg, pstOutPath)))
    {
      dao__set_src(acSource, "antigravity_exact");
      return DM_TRUE;
    }
    if ((DAO__HOST_ANTIGRAVITY != eActiveHost) && (DM_TRUE == dao__try_codex_id(pcConvArg, pstOutPath)))
    {
      dao__set_src(acSource, "codex_exact");
      return DM_TRUE;
    }
    return DM_FALSE;
  }

  /* 3. DAO_TRANSCRIPT_PATH 环境变量 */
  {
    char acEnv[1024];
    if ((DM_TRUE == dao__env_get("DAO_TRANSCRIPT_PATH", acEnv, sizeof(acEnv))) &&
        (DM_TRUE == dao_plat_path_is_file(acEnv)))
    {
      (void)dao_sb_append(pstOutPath, acEnv);
      dao__set_src(acSource, "env_transcript");
      return DM_TRUE;
    }
  }

  /* 4. 显式 DAO_CONVERSATION_ID 环境变量 */
  {
    char acConv[256];
    if (DM_TRUE == dao__env_get("DAO_CONVERSATION_ID", acConv, sizeof(acConv)))
    {
      eActiveHost = dao__detect_active_host(pcHost);
      if (DAO__HOST_OPENCODE == eActiveHost)
      {
        return DM_FALSE;
      }
      if ((DAO__HOST_CODEX != eActiveHost) &&
          (DM_TRUE == dao__try_antigravity_id(acConv, pstOutPath)))
      {
        dao__set_src(acSource, "antigravity_env");
        return DM_TRUE;
      }
      if ((DAO__HOST_ANTIGRAVITY != eActiveHost) &&
          (DM_TRUE == dao__try_codex_id(acConv, pstOutPath)))
      {
        dao__set_src(acSource, "codex_exact");
        return DM_TRUE;
      }
      return DM_FALSE;
    }
  }

  /* 5. 按内层活跃宿主优先分流：OpenCode / Codex 绝不回退读取父进程残留 ANTIGRAVITY_CONVERSATION_ID */
  eActiveHost = dao__detect_active_host(pcHost);
  if (DAO__HOST_OPENCODE == eActiveHost)
  {
    return DM_FALSE;
  }
  if (DAO__HOST_CODEX == eActiveHost)
  {
    char acCodexId[256];
    if (((DM_TRUE == dao__env_get("CODEX_SESSION_ID", acCodexId, sizeof(acCodexId))) ||
         (DM_TRUE == dao__env_get("CODEX_THREAD_ID", acCodexId, sizeof(acCodexId)))) &&
        (DM_TRUE == dao__try_codex_id(acCodexId, pstOutPath)))
    {
      dao__set_src(acSource, "codex_exact");
      return DM_TRUE;
    }
    if (DM_TRUE == dao__try_codex_cwd(pcCwd, pstOutPath))
    {
      dao__set_src(acSource, "codex_cwd_match");
      return DM_TRUE;
    }
    return DM_FALSE;
  }
  if (DAO__HOST_ANTIGRAVITY == eActiveHost)
  {
    char acAgyId[256];
    if (((DM_TRUE == dao__env_get("ANTIGRAVITY_CONVERSATION_ID", acAgyId, sizeof(acAgyId))) ||
         (DM_TRUE == dao__env_get("AGY_CONVERSATION_ID", acAgyId, sizeof(acAgyId)))) &&
        (DM_TRUE == dao__try_antigravity_id(acAgyId, pstOutPath)))
    {
      dao__set_src(acSource, "antigravity_env");
      return DM_TRUE;
    }
    return DM_FALSE;
  }

  return DM_FALSE;
}

bool_t dao_probe_locate_transcript(dm_in const char *pcExplicit, dm_out dao_sb_st *pstOutPath)
{
  dao_probe_locate_req_st stReq;
  char acSrc[32];

  memset(&stReq, 0, sizeof(stReq));
  stReq.pcExplicit = pcExplicit;
  return dao_probe_locate_transcript_ex(&stReq, pstOutPath, acSrc);
}

static uint64 dao__probe_jnum_u64(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);

  if (NULL == pstV)
  {
    return 0u;
  }
  if ((DAO_JSON_INT == pstV->eType) && (pstV->u.i64Val > 0))
  {
    return (uint64)pstV->u.i64Val;
  }
  if ((DAO_JSON_NUM == pstV->eType) && (pstV->u.dVal > 0.0))
  {
    return (uint64)pstV->u.dVal;
  }
  return 0u;
}

typedef struct dao__scan_acc
{
  size_t uLines;
  uint32 u32Turns;
  uint32 u32Compacts;
  uint32 u32ExplicitComp;
  uint64 u64CurTok;
  uint64 u64PeakTok;
  uint64 u64CurEst;
  uint64 u64MaxEst;
  uint64 u64ContextWindow;
  bool_t bHasTokField;
  bool_t bIsAdapter;
  bool_t bAdapterFound;
  bool_t bSawCodex;
  char acModel[64];
  char acSessionId[64];
  char acProbeSource[32];
  char acHost[32];
} dao__scan_acc_st;

static void dao__probe_scan_line(dm_in const char *pcLine, dm_in size_t uLen,
                                 dm_io dao__scan_acc_st *pstAcc)
{
  char *pcCopy = dao_strndup_tag(pcLine, uLen, DAO_MEM_TAG_UTIL);
  dao_json_st *pstObj = NULL;
  dao_error_st stIgn;
  bool_t bIsCompact = DM_FALSE;

  if (NULL == pcCopy)
  {
    return;
  }
  pstAcc->uLines++;
  dao_err_clear(&stIgn);
  if ((DAO_ERR_OK == dao_json_parse(pcCopy, &pstObj, &stIgn)) && (DAO_JSON_OBJ == pstObj->eType))
  {
    const dao_json_st *pstAdapter = dao_json_obj_get(pstObj, "probe_adapter");
    const char *pcType = dao_st_jstr(pstObj, "type");
    const char *pcSrc = dao_st_jstr(pstObj, "source");
    const char *pcRole = dao_st_jstr(pstObj, "role");
    const char *pcStatus = dao_st_jstr(pstObj, "status");
    const dao_json_st *pstPayload = dao_json_obj_get(pstObj, "payload");
    const char *pcModel = dao_st_jstr(pstObj, "model");
    const char *pcSid = dao_st_jstr(pstObj, "session_id");
    const char *pcHost = dao_st_jstr(pstObj, "host");
    uint64 u64In = dao__probe_jnum_u64(pstObj, "input_tokens");
    uint64 u64Cache = dao__probe_jnum_u64(pstObj, "cache_read_tokens");
    uint64 u64CurField = dao__probe_jnum_u64(pstObj, "current_context");
    uint64 u64Peak = dao__probe_jnum_u64(pstObj, "peak_context");
    uint64 u64ExpComp = dao__probe_jnum_u64(pstObj, "compact_count");
    uint64 u64TopWin = dao__probe_jnum_u64(pstObj, "context_window");

    if (0u == u64TopWin)
    {
      u64TopWin = dao__probe_jnum_u64(pstObj, "model_context_window");
    }
    if (u64TopWin > 0u)
    {
      pstAcc->u64ContextWindow = u64TopWin;
    }
    if ((NULL != pcHost) && ('\0' != pcHost[0]))
    {
      dao__norm_host_name(pcHost, pstAcc->acHost, sizeof(pstAcc->acHost));
    }

    if (NULL == pcSid)
    {
      pcSid = dao_st_jstr(pstObj, "conversation_id");
    }
    if ((NULL != pcModel) && ('\0' != pcModel[0]))
    {
      (void)snprintf(pstAcc->acModel, sizeof(pstAcc->acModel), "%s", pcModel);
    }
    if ((NULL != pcSid) && ('\0' != pcSid[0]))
    {
      (void)snprintf(pstAcc->acSessionId, sizeof(pstAcc->acSessionId), "%s", pcSid);
    }

    /* 统一外部探针适配器 JSON 契约（如 dao_probe_opencode.py 输出） */
    if ((NULL != pstAdapter) && (DAO_JSON_BOOL == pstAdapter->eType) &&
        (DM_TRUE == pstAdapter->u.bVal))
    {
      const dao_json_st *pstFound = dao_json_obj_get(pstObj, "found");
      pstAcc->bIsAdapter = DM_TRUE;
      pstAcc->bAdapterFound =
          ((NULL != pstFound) && (DAO_JSON_BOOL == pstFound->eType)) ? pstFound->u.bVal : DM_TRUE;
      if (DM_TRUE == pstAcc->bAdapterFound)
      {
        const char *pcProbeSrc = dao_st_jstr(pstObj, "probe_source");
        uint64 u64Turns = dao__probe_jnum_u64(pstObj, "turns");
        uint64 u64AdWin = dao__probe_jnum_u64(pstObj, "context_window");
        if (0u == u64AdWin)
        {
          u64AdWin = dao__probe_jnum_u64(pstObj, "model_context_window");
        }
        pstAcc->bHasTokField = DM_TRUE;
        pstAcc->u64CurTok = u64CurField;
        pstAcc->u64PeakTok = (u64Peak >= u64CurField) ? u64Peak : u64CurField;
        pstAcc->u32ExplicitComp = (uint32)u64ExpComp;
        pstAcc->u32Turns = (uint32)u64Turns;
        if (u64AdWin > 0u)
        {
          pstAcc->u64ContextWindow = u64AdWin;
        }
        (void)snprintf(pstAcc->acProbeSource, sizeof(pstAcc->acProbeSource), "%s",
                       ((NULL != pcProbeSrc) && ('\0' != pcProbeSrc[0])) ? pcProbeSrc
                                                                         : "probe_adapter");
      }
      dao_json_free(pstObj);
      dao_mem_free(pcCopy);
      return;
    }

    /* 表 1（Antigravity / 通用）：input_tokens + cache_read_tokens 覆盖实时值并更新历史峰值 */
    if ((u64In > 0u) || (u64Cache > 0u))
    {
      uint64 u64Ctx = u64In + u64Cache;
      pstAcc->bHasTokField = DM_TRUE;
      pstAcc->u64CurTok = u64Ctx;
      if (u64Ctx > pstAcc->u64PeakTok)
      {
        pstAcc->u64PeakTok = u64Ctx;
      }
    }
    if (u64CurField > 0u)
    {
      pstAcc->bHasTokField = DM_TRUE;
      pstAcc->u64CurTok = u64CurField;
      if (u64CurField > pstAcc->u64PeakTok)
      {
        pstAcc->u64PeakTok = u64CurField;
      }
    }
    if (u64Peak > 0u)
    {
      pstAcc->bHasTokField = DM_TRUE;
      if (u64Peak > pstAcc->u64PeakTok)
      {
        pstAcc->u64PeakTok = u64Peak;
      }
    }
    if ((uint32)u64ExpComp > pstAcc->u32ExplicitComp)
    {
      pstAcc->u32ExplicitComp = (uint32)u64ExpComp;
    }

    /* 轮次计数（Antigravity / 通用） */
    if (((NULL != pcType) && (0 == strcmp(pcType, "PLANNER_RESPONSE"))) ||
        ((NULL != pcSrc) && (0 == strcmp(pcSrc, "MODEL"))) ||
        ((NULL != pcRole) && (0 == strcmp(pcRole, "assistant"))))
    {
      pstAcc->u32Turns++;
    }

    /* Antigravity 真实压缩节点：仅认系统 CHECKPOINT（排除报错状态；彻底删除正文 strstr 误判） */
    if ((NULL != pcType) && (0 == strcmp(pcType, "CHECKPOINT")))
    {
      bool_t bErrStatus =
          ((NULL != pcStatus) && ((0 == dao_strcasecmp(pcStatus, "ERROR")) ||
                                  (0 == dao_strcasecmp(pcStatus, "FAILED")) ||
                                  (0 == dao_strcasecmp(pcStatus, "CANCELLED"))))
              ? DM_TRUE
              : DM_FALSE;
      if (DM_FALSE == bErrStatus)
      {
        bIsCompact = DM_TRUE;
      }
    }

    /* Codex 原生 JSONL 解析（零外部依赖，严格校验嵌套对象类型防越界） */
    if ((NULL != pcType) && (0 == strcmp(pcType, "compacted")))
    {
      pstAcc->bSawCodex = DM_TRUE;
      bIsCompact = DM_TRUE;
    }
    if ((NULL != pstPayload) && (DAO_JSON_OBJ == pstPayload->eType))
    {
      const char *pcPType = dao_st_jstr(pstPayload, "type");
      uint64 u64PayWin = dao__probe_jnum_u64(pstPayload, "model_context_window");
      if (0u == u64PayWin)
      {
        u64PayWin = dao__probe_jnum_u64(pstPayload, "context_window");
      }
      if (u64PayWin > 0u)
      {
        pstAcc->u64ContextWindow = u64PayWin;
      }
      if ((NULL != pcType) && (0 == strcmp(pcType, "session_meta")))
      {
        const char *pcMetaSid = dao_st_jstr(pstPayload, "session_id");
        pstAcc->bSawCodex = DM_TRUE;
        if (NULL == pcMetaSid)
        {
          pcMetaSid = dao_st_jstr(pstPayload, "id");
        }
        if ((NULL != pcMetaSid) && ('\0' != pcMetaSid[0]))
        {
          (void)snprintf(pstAcc->acSessionId, sizeof(pstAcc->acSessionId), "%s", pcMetaSid);
        }
      }
      else if ((NULL != pcType) && (0 == strcmp(pcType, "turn_context")))
      {
        const char *pcTcMod = dao_st_jstr(pstPayload, "model");
        pstAcc->bSawCodex = DM_TRUE;
        if ((NULL != pcTcMod) && ('\0' != pcTcMod[0]))
        {
          (void)snprintf(pstAcc->acModel, sizeof(pstAcc->acModel), "%s", pcTcMod);
        }
      }
      else if ((NULL != pcType) && (0 == strcmp(pcType, "response_item")) && (NULL != pcPType) &&
               (0 == strcmp(pcPType, "message")))
      {
        const char *pcPRole = dao_st_jstr(pstPayload, "role");
        pstAcc->bSawCodex = DM_TRUE;
        if ((NULL != pcPRole) && (0 == strcmp(pcPRole, "assistant")))
        {
          pstAcc->u32Turns++;
        }
      }
      else if ((NULL != pcType) && (0 == strcmp(pcType, "event_msg")) && (NULL != pcPType))
      {
        pstAcc->bSawCodex = DM_TRUE;
        if ((0 == strcmp(pcPType, "context_compacted")) || (0 == strcmp(pcPType, "compacted")))
        {
          bIsCompact = DM_TRUE;
        }
        else if (0 == strcmp(pcPType, "token_count"))
        {
          const dao_json_st *pstInfo = dao_json_obj_get(pstPayload, "info");
          if ((NULL != pstInfo) && (DAO_JSON_OBJ == pstInfo->eType))
          {
            const dao_json_st *pstLast = dao_json_obj_get(pstInfo, "last_token_usage");
            uint64 u64InfoWin = dao__probe_jnum_u64(pstInfo, "model_context_window");
            if (0u == u64InfoWin)
            {
              u64InfoWin = dao__probe_jnum_u64(pstInfo, "context_window");
            }
            if (u64InfoWin > 0u)
            {
              pstAcc->u64ContextWindow = u64InfoWin;
            }
            if ((NULL != pstLast) && (DAO_JSON_OBJ == pstLast->eType))
            {
              uint64 u64CodexTok = dao__probe_jnum_u64(pstLast, "input_tokens");
              if (0u == u64CodexTok)
              {
                u64CodexTok = dao__probe_jnum_u64(pstLast, "total_tokens");
              }
              if (u64CodexTok > 0u)
              {
                pstAcc->bHasTokField = DM_TRUE;
                pstAcc->u64CurTok = u64CodexTok;
                if (u64CodexTok > pstAcc->u64PeakTok)
                {
                  pstAcc->u64PeakTok = u64CodexTok;
                }
              }
            }
          }
        }
        else if (0 == strcmp(pcPType, "thread_settings_applied"))
        {
          const char *pcTid = dao_st_jstr(pstPayload, "thread_id");
          const dao_json_st *pstTs = dao_json_obj_get(pstPayload, "thread_settings");
          if ((NULL != pcTid) && ('\0' != pcTid[0]) && ('\0' == pstAcc->acSessionId[0]))
          {
            (void)snprintf(pstAcc->acSessionId, sizeof(pstAcc->acSessionId), "%s", pcTid);
          }
          if ((NULL != pstTs) && (DAO_JSON_OBJ == pstTs->eType))
          {
            const char *pcTsMod = dao_st_jstr(pstTs, "model");
            uint64 u64TsWin = dao__probe_jnum_u64(pstTs, "model_context_window");
            if (0u == u64TsWin)
            {
              u64TsWin = dao__probe_jnum_u64(pstTs, "context_window");
            }
            if (u64TsWin > 0u)
            {
              pstAcc->u64ContextWindow = u64TsWin;
            }
            if ((NULL != pcTsMod) && ('\0' != pcTsMod[0]))
            {
              (void)snprintf(pstAcc->acModel, sizeof(pstAcc->acModel), "%s", pcTsMod);
            }
          }
        }
      }
    }
    dao_json_free(pstObj);
  }
  if (DM_TRUE == bIsCompact)
  {
    /* 遇到真实压缩：表 2 累加绝不清零，表 1 立即清零等待下轮回答刷新 */
    pstAcc->u32Compacts++;
    pstAcc->u64CurTok = 0u;
    pstAcc->u64CurEst = 0u;
  }
  else
  {
    pstAcc->u64CurEst += (uint64)(uLen / 4u);
    if (pstAcc->u64CurEst > pstAcc->u64MaxEst)
    {
      pstAcc->u64MaxEst = pstAcc->u64CurEst;
    }
  }
  dao_mem_free(pcCopy);
  return;
}

static bool_t dao__probe_scan_buffer(dm_in const char *pcBuf,
                                     dm_in const dao_cfg_ctx_health_st *pstCfg,
                                     dm_in bool_t bRequireAdapter, dm_out dao_probe_res_st *pstOut)
{
  const char *pcCur = (NULL != pcBuf) ? pcBuf : "";
  dao__scan_acc_st stAcc;

  memset(pstOut, 0, sizeof(*pstOut));
  memset(&stAcc, 0, sizeof(stAcc));
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    if ((uLen > 0u) && ('\r' == pcCur[uLen - 1u]))
    {
      uLen--;
    }
    if (uLen > 0u)
    {
      dao__probe_scan_line(pcCur, uLen, &stAcc);
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }

  if ((DM_TRUE == bRequireAdapter) &&
      ((DM_FALSE == stAcc.bIsAdapter) || (DM_FALSE == stAcc.bAdapterFound)))
  {
    return DM_FALSE;
  }
  if ((DM_TRUE == stAcc.bIsAdapter) && (DM_FALSE == stAcc.bAdapterFound))
  {
    return DM_FALSE;
  }

  pstOut->bFound = DM_TRUE;
  pstOut->u32Compacts =
      (stAcc.u32ExplicitComp > stAcc.u32Compacts) ? stAcc.u32ExplicitComp : stAcc.u32Compacts;
  pstOut->u64CurrentContext = (DM_TRUE == stAcc.bHasTokField) ? stAcc.u64CurTok : stAcc.u64CurEst;
  pstOut->u64PeakContext = (DM_TRUE == stAcc.bHasTokField) ? stAcc.u64PeakTok : stAcc.u64MaxEst;
  pstOut->u32Turns = stAcc.u32Turns;
  pstOut->uLines = stAcc.uLines;
  pstOut->u64ContextWindow = stAcc.u64ContextWindow;
  if ('\0' != stAcc.acProbeSource[0])
  {
    (void)snprintf(pstOut->acProbeSource, sizeof(pstOut->acProbeSource), "%s", stAcc.acProbeSource);
  }
  if ('\0' != stAcc.acHost[0])
  {
    (void)snprintf(pstOut->acHost, sizeof(pstOut->acHost), "%s", stAcc.acHost);
  }
  else
  {
    dao__resolve_host_name(NULL, NULL, pstOut->acProbeSource, stAcc.bSawCodex, pstOut->acHost);
  }
  if ('\0' != stAcc.acModel[0])
  {
    (void)snprintf(pstOut->acModel, sizeof(pstOut->acModel), "%s", stAcc.acModel);
  }
  else
  {
    char acEnvMod[128];
    if (DM_TRUE == dao__env_get("DAO_MODEL", acEnvMod, sizeof(acEnvMod)))
    {
      (void)snprintf(pstOut->acModel, sizeof(pstOut->acModel), "%s", acEnvMod);
    }
  }
  if ('\0' != stAcc.acSessionId[0])
  {
    (void)snprintf(pstOut->acSessionId, sizeof(pstOut->acSessionId), "%s", stAcc.acSessionId);
  }
  else
  {
    char acConv[128];
    bool_t bGotConv = dao__env_get("DAO_CONVERSATION_ID", acConv, sizeof(acConv));
    if (DM_FALSE == bGotConv)
    {
      dao__active_host_et eActHost = dao__detect_active_host(NULL);
      if (DAO__HOST_OPENCODE == eActHost)
      {
        bGotConv = dao__env_get("OPENCODE_SESSION_ID", acConv, sizeof(acConv));
      }
      else if (DAO__HOST_CODEX == eActHost)
      {
        bGotConv = dao__env_get("CODEX_SESSION_ID", acConv, sizeof(acConv));
        if (DM_FALSE == bGotConv)
        {
          bGotConv = dao__env_get("CODEX_THREAD_ID", acConv, sizeof(acConv));
        }
      }
      else if (DAO__HOST_ANTIGRAVITY == eActHost)
      {
        bGotConv = dao__env_get("ANTIGRAVITY_CONVERSATION_ID", acConv, sizeof(acConv));
        if (DM_FALSE == bGotConv)
        {
          bGotConv = dao__env_get("AGY_CONVERSATION_ID", acConv, sizeof(acConv));
        }
      }
    }
    if (DM_TRUE == bGotConv)
    {
      (void)snprintf(pstOut->acSessionId, sizeof(pstOut->acSessionId), "%s", acConv);
    }
  }
  pstOut->eZone = dao_probe_eval_zone(pstOut->u32Compacts, pstOut->u64PeakContext, pstCfg);
  pstOut->u64WarnThreshold = dao_probe_pre_compact_threshold_ex(
      pstOut->acHost, pstOut->acModel, pstOut->u64ContextWindow, pstCfg);
  pstOut->bPreCompactWarn =
      (pstOut->u64CurrentContext >= pstOut->u64WarnThreshold) ? DM_TRUE : DM_FALSE;
  return DM_TRUE;
}

static void dao__probe_finalize_host(dm_io dao_probe_res_st *pstOut,
                                     dm_in const char *pcExplicitHost, dm_in const char *pcPath,
                                     dm_in const dao_cfg_ctx_health_st *pstCfg)
{
  char acResolved[32];

  if (NULL == pstOut)
  {
    return;
  }
  if ((NULL != pcExplicitHost) && ('\0' != pcExplicitHost[0]))
  {
    dao__resolve_host_name(pcExplicitHost, pcPath, pstOut->acProbeSource, DM_FALSE, acResolved);
    if ('\0' != acResolved[0])
    {
      (void)snprintf(pstOut->acHost, sizeof(pstOut->acHost), "%s", acResolved);
    }
  }
  else if ((NULL != pcPath) && (DM_TRUE == dao__contains_ci(pcPath, "antigravity-cli")))
  {
    (void)snprintf(pstOut->acHost, sizeof(pstOut->acHost), "antigravity_cli");
  }
  else if ('\0' == pstOut->acHost[0])
  {
    dao__resolve_host_name(NULL, pcPath, pstOut->acProbeSource, DM_FALSE, acResolved);
    if ('\0' != acResolved[0])
    {
      (void)snprintf(pstOut->acHost, sizeof(pstOut->acHost), "%s", acResolved);
    }
  }
  else if ((0 == strcmp(pstOut->acHost, "antigravity")) &&
           (DM_TRUE == dao__is_antigravity_cli_hint(pcPath)))
  {
    (void)snprintf(pstOut->acHost, sizeof(pstOut->acHost), "antigravity_cli");
  }
  pstOut->u64WarnThreshold = dao_probe_pre_compact_threshold_ex(
      pstOut->acHost, pstOut->acModel, pstOut->u64ContextWindow, pstCfg);
  pstOut->bPreCompactWarn =
      (pstOut->u64CurrentContext >= pstOut->u64WarnThreshold) ? DM_TRUE : DM_FALSE;
  return;
}

bool_t dao_probe_scan_transcript(dm_in const char *pcPath, dm_in const dao_cfg_ctx_health_st *pstCfg,
                                 dm_out dao_probe_res_st *pstOut)
{
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  bool_t bOk = DM_FALSE;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pcPath) || ('\0' == pcPath[0]) || (DM_FALSE == dao_plat_path_is_file(pcPath)))
  {
    return DM_FALSE;
  }
  if (DM_OK != dm_fs_read_file(pcPath, (size_t)64u * 1024u * 1024u, &pcRaw, &uRawLen))
  {
    return DM_FALSE;
  }
  bOk = dao__probe_scan_buffer(pcRaw, pstCfg, DM_FALSE, pstOut);
  dm_free(pcRaw);
  if (DM_TRUE == bOk)
  {
    dao__probe_finalize_host(pstOut, NULL, pcPath, pstCfg);
  }
  return bOk;
}

static bool_t dao__find_opencode_probe_script(dm_in const char *pcRoot,
                                              dm_out dao_sb_st *pstOutScript)
{
  static const char *s_pcRelScript = "ti/qi/public/tools/dao_probe_opencode.py";
  char acEnvPath[1024];
  dao_sb_st stCand;
  dao_sb_st stExe;
  dao_sb_st stRepo;

  dao_sb_init(pstOutScript);

  /* 1. 显式环境变量 DAO_OPENCODE_PROBE_SCRIPT */
  if ((DM_TRUE == dao__env_get("DAO_OPENCODE_PROBE_SCRIPT", acEnvPath, sizeof(acEnvPath))) &&
      (DM_TRUE == dao_plat_path_is_file(acEnvPath)))
  {
    (void)dao_sb_append(pstOutScript, acEnvPath);
    return DM_TRUE;
  }

  dao_sb_init(&stCand);

  /* 2. <pcRoot>/ti/qi/public/tools/dao_probe_opencode.py */
  if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    (void)dao_plat_path_join(&stCand, pcRoot, s_pcRelScript);
    if ((stCand.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stCand.pcData)))
    {
      (void)dao_sb_append(pstOutScript, stCand.pcData);
      dao_sb_free(&stCand);
      return DM_TRUE;
    }
  }

  /* 3. $DAO_ROOT/ti/qi/public/tools/dao_probe_opencode.py */
  if (DM_TRUE == dao__env_get("DAO_ROOT", acEnvPath, sizeof(acEnvPath)))
  {
    dao_sb_clear(&stCand);
    (void)dao_plat_path_join(&stCand, acEnvPath, s_pcRelScript);
    if ((stCand.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stCand.pcData)))
    {
      (void)dao_sb_append(pstOutScript, stCand.pcData);
      dao_sb_free(&stCand);
      return DM_TRUE;
    }
  }

  /* 4. 当前可执行文件同目录的 dao_probe_opencode.py */
  dao_sb_init(&stExe);
  dao_sb_init(&stRepo);
  if ((DM_TRUE == dao_plat_self_exe_path(&stExe)) && (stExe.uLen > 0u))
  {
    const char *pcSep = dao_path_last_sep(stExe.pcData);
    if ((NULL != pcSep) && (pcSep > stExe.pcData))
    {
      dao_sb_st stExeDir;
      dao_sb_init(&stExeDir);
      (void)dao_sb_append_n(&stExeDir, stExe.pcData, (size_t)(pcSep - stExe.pcData));
      dao_sb_clear(&stCand);
      (void)dao_plat_path_join(&stCand, stExeDir.pcData, "dao_probe_opencode.py");
      if ((stCand.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stCand.pcData)))
      {
        (void)dao_sb_append(pstOutScript, stCand.pcData);
        dao_sb_free(&stExeDir);
        dao_sb_free(&stRepo);
        dao_sb_free(&stExe);
        dao_sb_free(&stCand);
        return DM_TRUE;
      }
      /* 若可执行文件位于仓库内 build 目录，顺带做仓库根推算兜底 */
      if ((DAO_ERR_OK == dao_find_repo_root(stExeDir.pcData, &stRepo)) && (stRepo.uLen > 0u))
      {
        dao_sb_clear(&stCand);
        (void)dao_plat_path_join(&stCand, stRepo.pcData, s_pcRelScript);
        if ((stCand.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stCand.pcData)))
        {
          (void)dao_sb_append(pstOutScript, stCand.pcData);
          dao_sb_free(&stExeDir);
          dao_sb_free(&stRepo);
          dao_sb_free(&stExe);
          dao_sb_free(&stCand);
          return DM_TRUE;
        }
      }
      dao_sb_free(&stExeDir);
    }
  }

  /* 5. 从当前工作目录经 dao_find_repo_root() 推算路径 */
  dao_sb_clear(&stRepo);
  if ((DAO_ERR_OK == dao_find_repo_root(NULL, &stRepo)) && (stRepo.uLen > 0u))
  {
    dao_sb_clear(&stCand);
    (void)dao_plat_path_join(&stCand, stRepo.pcData, s_pcRelScript);
    if ((stCand.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stCand.pcData)))
    {
      (void)dao_sb_append(pstOutScript, stCand.pcData);
      dao_sb_free(&stRepo);
      dao_sb_free(&stExe);
      dao_sb_free(&stCand);
      return DM_TRUE;
    }
  }

  dao_sb_free(&stRepo);
  dao_sb_free(&stExe);
  dao_sb_free(&stCand);
  return DM_FALSE;
}

static bool_t dao__probe_run_opencode(dm_in const char *pcRoot, dm_in const char *pcSessId,
                                      dm_in const char *pcCwd,
                                      dm_in const dao_cfg_ctx_health_st *pstCfg,
                                      dm_out dao_probe_res_st *pstOut,
                                      dm_out dao_sb_st *pstOutTranscript)
{
  dao_sb_st stScript;
  char acEnvPy[512];
  const char *apcPyCands[3];
  size_t uPyCnt = 0u;
  size_t uPyIdx = 0u;
  bool_t bOk = DM_FALSE;

  if (DM_FALSE == dao__find_opencode_probe_script(pcRoot, &stScript))
  {
    dao_sb_free(&stScript);
    return DM_FALSE;
  }

  if (DM_TRUE == dao__env_get("DAO_PYTHON", acEnvPy, sizeof(acEnvPy)))
  {
    apcPyCands[uPyCnt++] = acEnvPy;
  }
  apcPyCands[uPyCnt++] = "python3";
  apcPyCands[uPyCnt++] = "python";

  for (uPyIdx = 0u; (uPyIdx < uPyCnt) && (DM_FALSE == bOk); uPyIdx++)
  {
    const char *apcArgv[8];
    int iN = 0;
    dao_spawn_cfg_st stSpawnCfg;
    dao_spawn_res_st stSpawnRes;
    int iSpawnRc = 0;

    apcArgv[iN++] = apcPyCands[uPyIdx];
    apcArgv[iN++] = stScript.pcData;
    if ((NULL != pcSessId) && ('\0' != pcSessId[0]))
    {
      apcArgv[iN++] = "--session-id";
      apcArgv[iN++] = pcSessId;
    }
    if ((NULL != pcCwd) && ('\0' != pcCwd[0]))
    {
      apcArgv[iN++] = "--cwd";
      apcArgv[iN++] = pcCwd;
    }
    apcArgv[iN] = NULL;

    memset(&stSpawnCfg, 0, sizeof(stSpawnCfg));
    stSpawnCfg.pcFile = apcPyCands[uPyIdx];
    stSpawnCfg.ppcArgv = apcArgv;
    stSpawnCfg.pcCwd = ((NULL != pcCwd) && ('\0' != pcCwd[0])) ? pcCwd : NULL;
    stSpawnCfg.u32TimeoutMs = 2000u;
    stSpawnCfg.uMaxOutBytes = 64u * 1024u;

    iSpawnRc = dao_plat_spawn_sync(&stSpawnCfg, &stSpawnRes);
    if ((DM_OK == iSpawnRc) && (DM_FALSE == stSpawnRes.bTimedOut) && (0 == stSpawnRes.i64ExitCode) &&
        (NULL != stSpawnRes.stStdout.pcData) && (stSpawnRes.stStdout.uLen > 0u))
    {
      bOk = dao__probe_scan_buffer(stSpawnRes.stStdout.pcData, pstCfg, DM_TRUE, pstOut);
      if ((DM_TRUE == bOk) && (NULL != pstOutTranscript))
      {
        if ('\0' != pstOut->acSessionId[0])
        {
          (void)dao_sb_appendf(pstOutTranscript, "opencode://%s", pstOut->acSessionId);
        }
        else
        {
          (void)dao_sb_append(pstOutTranscript, "opencode:sqlite");
        }
      }
    }
    dao_spawn_res_free(&stSpawnRes);
  }
  dao_sb_free(&stScript);
  return bOk;
}

static bool_t dao__probe_locate_and_scan(dm_in const dao_probe_locate_req_st *pstReq,
                                         dm_in const dao_cfg_ctx_health_st *pstCfg,
                                         dm_out dao_probe_res_st *pstOut,
                                         dm_out dao_sb_st *pstOutTranscript)
{
  dao_sb_st stPath;
  char acLocSrc[32];
  bool_t bOk = DM_FALSE;

  acLocSrc[0] = '\0';
  if (DM_TRUE == dao_probe_locate_transcript_ex(pstReq, &stPath, acLocSrc))
  {
    bOk = dao_probe_scan_transcript(stPath.pcData, pstCfg, pstOut);
    if (DM_TRUE == bOk)
    {
      if (('\0' == pstOut->acProbeSource[0]) && ('\0' != acLocSrc[0]))
      {
        (void)snprintf(pstOut->acProbeSource, sizeof(pstOut->acProbeSource), "%s", acLocSrc);
      }
      dao__probe_finalize_host(pstOut, (NULL != pstReq) ? pstReq->pcHost : NULL, stPath.pcData,
                               pstCfg);
      if (NULL != pstOutTranscript)
      {
        (void)dao_sb_append(pstOutTranscript, stPath.pcData);
      }
    }
  }
  dao_sb_free(&stPath);
  return bOk;
}

static bool_t dao__probe_run_ex_core(dm_in const dao_probe_locate_req_st *pstReq,
                                     dm_in const dao_cfg_ctx_health_st *pstCfg,
                                     dm_in const char *pcRoot, dm_out dao_probe_res_st *pstOut,
                                     dm_out dao_sb_st *pstOutTranscript)
{
  const char *pcExplicit = (NULL != pstReq) ? pstReq->pcExplicit : NULL;
  const char *pcConvArg = (NULL != pstReq) ? pstReq->pcConversationId : NULL;
  const char *pcHost = (NULL != pstReq) ? pstReq->pcHost : NULL;
  const char *pcCwd = (NULL != pstReq) ? pstReq->pcCwd : NULL;
  dao__active_host_et eActiveHost = DAO__HOST_NONE;

  memset(pstOut, 0, sizeof(*pstOut));
  if (NULL != pstOutTranscript)
  {
    dao_sb_init(pstOutTranscript);
  }

  /* 1. 显式 --transcript 文件路径最高优先级，失败立即封口绝不串台 */
  if ((NULL != pcExplicit) && ('\0' != pcExplicit[0]))
  {
    if (DM_TRUE == dao_probe_scan_transcript(pcExplicit, pstCfg, pstOut))
    {
      if ('\0' == pstOut->acProbeSource[0])
      {
        (void)snprintf(pstOut->acProbeSource, sizeof(pstOut->acProbeSource), "explicit");
      }
      dao__probe_finalize_host(pstOut, pcHost, pcExplicit, pstCfg);
      if (NULL != pstOutTranscript)
      {
        (void)dao_sb_append(pstOutTranscript, pcExplicit);
      }
      return DM_TRUE;
    }
    return DM_FALSE;
  }

  /* 2. 显式 --conversation-id 参数，按活跃宿主路由且失败立即封口 */
  if ((NULL != pcConvArg) && ('\0' != pcConvArg[0]))
  {
    if (DM_FALSE == dao__conv_id_safe(pcConvArg))
    {
      return DM_FALSE;
    }
    eActiveHost = dao__detect_active_host(pcHost);
    if (DAO__HOST_OPENCODE == eActiveHost)
    {
      return dao__probe_run_opencode(pcRoot, pcConvArg, pcCwd, pstCfg, pstOut, pstOutTranscript);
    }
    return dao__probe_locate_and_scan(pstReq, pstCfg, pstOut, pstOutTranscript);
  }

  /* 3. DAO_TRANSCRIPT_PATH 环境变量 */
  {
    char acEnvTr[1024];
    if ((DM_TRUE == dao__env_get("DAO_TRANSCRIPT_PATH", acEnvTr, sizeof(acEnvTr))) &&
        (DM_TRUE == dao_plat_path_is_file(acEnvTr)))
    {
      if (DM_TRUE == dao_probe_scan_transcript(acEnvTr, pstCfg, pstOut))
      {
        if ('\0' == pstOut->acProbeSource[0])
        {
          (void)snprintf(pstOut->acProbeSource, sizeof(pstOut->acProbeSource), "env_transcript");
        }
        dao__probe_finalize_host(pstOut, pcHost, acEnvTr, pstCfg);
        if (NULL != pstOutTranscript)
        {
          (void)dao_sb_append(pstOutTranscript, acEnvTr);
        }
        return DM_TRUE;
      }
      return DM_FALSE;
    }
  }

  /* 4. 显式 DAO_CONVERSATION_ID 环境变量 */
  {
    char acDaoConv[256];
    if (DM_TRUE == dao__env_get("DAO_CONVERSATION_ID", acDaoConv, sizeof(acDaoConv)))
    {
      if (DM_FALSE == dao__conv_id_safe(acDaoConv))
      {
        return DM_FALSE;
      }
      eActiveHost = dao__detect_active_host(pcHost);
      if (DAO__HOST_OPENCODE == eActiveHost)
      {
        return dao__probe_run_opencode(pcRoot, acDaoConv, pcCwd, pstCfg, pstOut, pstOutTranscript);
      }
      return dao__probe_locate_and_scan(pstReq, pstCfg, pstOut, pstOutTranscript);
    }
  }

  /* 5. 按内层活跃宿主优先分流：OpenCode 走只读 SQLite 适配器，绝不串台回退 Antigravity */
  eActiveHost = dao__detect_active_host(pcHost);
  if (DAO__HOST_OPENCODE == eActiveHost)
  {
    char acOcSid[256];
    const char *pcOcSid =
        (DM_TRUE == dao__env_get("OPENCODE_SESSION_ID", acOcSid, sizeof(acOcSid))) ? acOcSid : NULL;
    return dao__probe_run_opencode(pcRoot, pcOcSid, pcCwd, pstCfg, pstOut, pstOutTranscript);
  }
  return dao__probe_locate_and_scan(pstReq, pstCfg, pstOut, pstOutTranscript);
}

bool_t dao_probe_run_ex(dm_in const dao_probe_locate_req_st *pstReq,
                        dm_in const dao_cfg_ctx_health_st *pstCfg, dm_in const char *pcRoot,
                        dm_out dao_probe_res_st *pstOut, dm_out dao_sb_st *pstOutTranscript)
{
  const char *pcHost = (NULL != pstReq) ? pstReq->pcHost : NULL;
  const char *pcOrch = (NULL != pstReq) ? pstReq->pcOrchestrator : NULL;
  bool_t bOk = dao__probe_run_ex_core(pstReq, pstCfg, pcRoot, pstOut, pstOutTranscript);

  dao_probe_detect_orchestrator(pcOrch, pstOut->acOrchestrator, sizeof(pstOut->acOrchestrator));
  if ('\0' != pstOut->acHost[0])
  {
    (void)snprintf(pstOut->acRuntime, sizeof(pstOut->acRuntime), "%s", pstOut->acHost);
  }
  else
  {
    dao_probe_detect_runtime(pcHost, (NULL != pstOutTranscript) ? pstOutTranscript->pcData : NULL,
                             pstOut->acProbeSource, DM_FALSE, pstOut->acRuntime,
                             sizeof(pstOut->acRuntime));
    if (0 != strcmp(pstOut->acRuntime, "unknown"))
    {
      (void)snprintf(pstOut->acHost, sizeof(pstOut->acHost), "%s", pstOut->acRuntime);
    }
  }
  return bOk;
}

void dao_probe_resolve_model(dm_in const dao_json_st *pstArgs, dm_in const dao_task_st *pstTask,
                             dm_in const dao_probe_res_st *pstProbe, dm_out char acOut[64])
{
  const char *pcVal = dao_arg_opt_str(pstArgs, "model");
  char acEnvModel[128];

  acOut[0] = '\0';
  if ((NULL == pcVal) && (NULL != pstProbe) && ('\0' != pstProbe->acModel[0]))
  {
    pcVal = pstProbe->acModel;
  }
  if ((NULL == pcVal) && (NULL != pstTask) && (NULL != pstTask->pcModel) &&
      ('\0' != pstTask->pcModel[0]))
  {
    pcVal = pstTask->pcModel;
  }
  if ((NULL == pcVal) && (NULL != pstTask) && ('\0' != pstTask->stUsage.acModel[0]))
  {
    pcVal = pstTask->stUsage.acModel;
  }
  if ((NULL == pcVal) && (DM_TRUE == dao__env_get("DAO_MODEL", acEnvModel, sizeof(acEnvModel))))
  {
    pcVal = acEnvModel;
  }
  if (NULL != pcVal)
  {
    (void)snprintf(acOut, 64u, "%s", pcVal);
  }
  return;
}

static void dao__cap_utf8_bytes(dm_io dao_sb_st *pstSb, dm_in size_t uMaxBytes)
{
  size_t uCut = 0u;

  if ((NULL == pstSb) || (NULL == pstSb->pcData))
  {
    return;
  }
  if (pstSb->uLen > uMaxBytes)
  {
    uCut = uMaxBytes;
    while ((uCut > 0u) && (0x80u == (((unsigned char)pstSb->pcData[uCut]) & 0xC0u)))
    {
      uCut--;
    }
    pstSb->pcData[uCut] = '\0';
    pstSb->uLen = uCut;
  }
  dao_utf8_trim_tail(pstSb->pcData);
  pstSb->uLen = strlen(pstSb->pcData);
  return;
}

static void dao__build_state_capsule(dm_in const dao_call_ctx_st *pstC,
                                     dm_in const dao_task_st *pstTask,
                                     dm_in const dao_json_st *pstArgs, dm_out dao_sb_st *pstOut,
                                     dm_out bool_t *pbTruncated)
{
  static const char s_acTruncMark[] =
      "\n...[TRUNCATED: \xe8\xaf\xb7\xe8\xaf\xbb\xe5\xae\x8c\xe6\x95\xb4 STATE.md]";
  static const char s_acHdr[] = "--- STATE.md ---\n";
  /* DAO-110/111/120: redlines=TOP1:合trunk前必过真机实数实图验收+测试禁伪造桩(兼容桩必审标报人)+QA一票否决;
   *                  TOP2:双向防裸回—提审/遇阻/补发/关单及异步派活/打回/催办必显式唤醒(纯ACK带[no-wake]防乒乓)禁裸回IDLE\n */
  static const char s_acTopRedlines[] =
      "redlines=TOP1:\xe5\x90\x88" "trunk\xe5\x89\x8d\xe5\xbf\x85\xe8\xbf\x87\xe7\x9c\x9f\xe6"
      "\x9c\xba\xe5\xae\x9e\xe6\x95\xb0\xe5\xae\x9e\xe5\x9b\xbe\xe9\xaa\x8c\xe6\x94\xb6+"
      "\xe6\xb5\x8b\xe8\xaf\x95\xe7\xa6\x81\xe4\xbc\xaa\xe9\x80\xa0\xe6\xa1\xa9(\xe5\x85"
      "\xbc\xe5\xae\xb9\xe6\xa1\xa9\xe5\xbf\x85\xe5\xae\xa1\xe6\xa0\x87\xe6\x8a\xa5\xe4\xba"
      "\xba)+QA\xe4\xb8\x80\xe7\xa5\xa8\xe5\x90\xa6\xe5\x86\xb3; TOP2:\xe5\x8f\x8c\xe5\x90"
      "\x91\xe9\x98\xb2\xe8\xa3\xb8\xe5\x9b\x9e\xe2\x80\x94\xe6\x8f\x90\xe5\xae\xa1/\xe9"
      "\x81\x87\xe9\x98\xbb/\xe8\xa1\xa5\xe5\x8f\x91/\xe5\x85\xb3\xe5\x8d\x95\xe5\x8f\x8a"
      "\xe5\xbc\x82\xe6\xad\xa5\xe6\xb4\xbe\xe6\xb4\xbb/\xe6\x89\x93\xe5\x9b\x9e/\xe5\x82"
      "\xac\xe5\x8a\x9e\xe5\xbf\x85\xe6\x98\xbe\xe5\xbc\x8f\xe5\x94\xa4\xe9\x86\x92(\xe7"
      "\xba\xaf" "ACK\xe5\xb8\xa6[no-wake]\xe9\x98\xb2\xe4\xb9\x92\xe4\xb9\x93)\xe7\xa6\x81"
      "\xe8\xa3\xb8\xe5\x9b\x9e" "IDLE\n";
  size_t uMarkLen = sizeof(s_acTruncMark) - 1u;
  size_t uHdrLen = sizeof(s_acHdr) - 1u;
  size_t uRedLen = sizeof(s_acTopRedlines) - 1u; /* 254 B */
  size_t uMaxBytes =
      ((NULL != pstC) && (NULL != pstC->pstCfg) &&
       (pstC->pstCfg->stCtxHealth.uStateCapsuleMaxBytes > 0u))
          ? pstC->pstCfg->stCtxHealth.uStateCapsuleMaxBytes
          : 2048u;
  const char *pcStateFile = dao_arg_opt_str(pstArgs, "state_file");
  dao_sb_st stAbs;
  dao_sb_st stMeta;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  dao_sv_st stChosen;
  dao_sv_st stGates;
  size_t uIdx = 0u;
  bool_t bTrunc = DM_FALSE;
  bool_t bHasState = DM_FALSE;
  bool_t bEmitMark = DM_FALSE;
  size_t uStateNeed = 0u;
  size_t uBodyCap = uMaxBytes;

  dao_sb_init(pstOut);
  if (NULL != pbTruncated)
  {
    *pbTruncated = DM_FALSE;
  }
  dao_sb_init(&stAbs);
  {
    char acEnvState[1024];
    if ((NULL == pcStateFile) &&
        (DM_TRUE == dao__env_get("DAO_STATE_FILE", acEnvState, sizeof(acEnvState))))
    {
      pcStateFile = acEnvState;
    }
    if ((NULL != pcStateFile) && (NULL != pstC))
    {
      (void)dao_cctx_resolve(pstC, pcStateFile, &stAbs);
    }
    else
    {
      if (DM_TRUE == dao_plat_path_is_file("STATE.md"))
      {
        (void)dao_sb_append(&stAbs, "STATE.md");
      }
      else if ((NULL != pstC) && (NULL != pstC->pcRoot))
      {
        (void)dao_sb_appendf(&stAbs, "%s/STATE.md", pstC->pcRoot);
      }
    }
  }

  /* 1. 组装可变元数据到局部 stMeta */
  dao_sb_init(&stMeta);
  (void)dao_sb_append(&stMeta, "[POST_COMPACT_CAPSULE]\n");
  if ((NULL != pstTask) && (NULL != pstTask->pcId))
  {
    (void)dao_sb_appendf(&stMeta, "task=%s post=%s goal=%s\n", pstTask->pcId,
                         (NULL != pstTask->pcPost) ? pstTask->pcPost : "",
                         (NULL != pstTask->pcGoal) ? pstTask->pcGoal : "");
    dao_sv_init(&stChosen);
    dao_sv_init(&stGates);
    (void)dao_state_task_chosen_cards(pstTask, &stChosen);
    if (stChosen.uLen > 0u)
    {
      (void)dao_sb_append(&stMeta, "cards=");
      for (uIdx = 0u; uIdx < stChosen.uLen; uIdx++)
      {
        const dao_card_st *pstCard =
            (NULL != pstC) ? dao_lib_get(pstC->pstLib, stChosen.ppcItems[uIdx]) : NULL;
        if (uIdx > 0u)
        {
          (void)dao_sb_append_ch(&stMeta, ',');
        }
        (void)dao_sb_append(&stMeta, stChosen.ppcItems[uIdx]);
        if (NULL != pstCard)
        {
          size_t uG = 0u;
          for (uG = 0u; uG < pstCard->stGates.uLen; uG++)
          {
            if (DM_FALSE == dao_sv_contains(&stGates, pstCard->stGates.ppcItems[uG]))
            {
              (void)dao_sv_push(&stGates, pstCard->stGates.ppcItems[uG]);
            }
          }
        }
      }
      (void)dao_sb_append_ch(&stMeta, '\n');
    }
    if (stGates.uLen > 0u)
    {
      (void)dao_sb_append(&stMeta, "gates=");
      for (uIdx = 0u; uIdx < stGates.uLen; uIdx++)
      {
        if (uIdx > 0u)
        {
          (void)dao_sb_append_ch(&stMeta, ',');
        }
        (void)dao_sb_append(&stMeta, stGates.ppcItems[uIdx]);
      }
      (void)dao_sb_append_ch(&stMeta, '\n');
    }
    dao_sv_free(&stChosen);
    dao_sv_free(&stGates);
  }

  /* 2. 预读 STATE.md（若存在）并立即释放 stAbs，计算三段总需字节与截断态 */
  if ((stAbs.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stAbs.pcData)) &&
      (DM_OK == dm_fs_read_file(stAbs.pcData, (size_t)256u * 1024u, &pcRaw, &uRawLen)) &&
      (NULL != pcRaw) && (uRawLen > 0u))
  {
    bHasState = DM_TRUE;
    uStateNeed = uHdrLen + uRawLen;
  }
  dao_sb_free(&stAbs);

  /* 溢出防护加法判断：三段总长 > uMaxBytes 即进入截断态；仅当 uMaxBytes >= 292 B 才启用 38 B 标记 */
  if ((stMeta.uLen > uMaxBytes) || (uRedLen > (uMaxBytes - stMeta.uLen)) ||
      (uStateNeed > (uMaxBytes - stMeta.uLen - uRedLen)))
  {
    bTrunc = DM_TRUE;
    if (uMaxBytes >= (uRedLen + uMarkLen))
    {
      bEmitMark = DM_TRUE;
      uBodyCap = uMaxBytes - uMarkLen;
    }
    else
    {
      /* Band 2 (254..291 B) & Band 3 (<254 B): 红线绝对优先于可选 38 B 标记；截断态由 *pbTruncated 独立上报 */
      bEmitMark = DM_FALSE;
      uBodyCap = uMaxBytes;
    }
  }

  /* 3. 按 uBodyCap 与 uRedLen (254 B) 分流组装，保证 Band 1/2 100% 完整保留红线，Band 3 确定性 UTF-8 安全 */
  if (uBodyCap >= uRedLen)
  {
    size_t uMetaBudget = uBodyCap - uRedLen;
    if (stMeta.uLen > uMetaBudget)
    {
      if (uMetaBudget > 1u)
      {
        dao__cap_utf8_bytes(&stMeta, uMetaBudget - 1u);
        if ((stMeta.uLen > 0u) && ('\n' != stMeta.pcData[stMeta.uLen - 1u]))
        {
          (void)dao_sb_append_ch(&stMeta, '\n');
        }
      }
      else
      {
        dao_sb_clear(&stMeta);
      }
    }
    if (stMeta.uLen > 0u)
    {
      (void)dao_sb_append_n(pstOut, stMeta.pcData, stMeta.uLen);
    }
    (void)dao_sb_append_n(pstOut, s_acTopRedlines, uRedLen);

    if ((DM_TRUE == bHasState) && (uBodyCap > (pstOut->uLen + uHdrLen)))
    {
      size_t uCopy = uBodyCap - pstOut->uLen - uHdrLen;
      if (uCopy > uRawLen)
      {
        uCopy = uRawLen;
      }
      (void)dao_sb_append_n(pstOut, s_acHdr, uHdrLen);
      (void)dao_sb_append_n(pstOut, pcRaw, uCopy);
      /* 仅裁剪 STATE.md 尾部残缺 UTF-8 字节，绝不回退侵入 s_acTopRedlines */
      dao__cap_utf8_bytes(pstOut, uBodyCap);
    }
  }
  else
  {
    /* Band 3 (<254 B): 省略元数据/STATE/标记，输出 <= uBodyCap 的有效 UTF-8 红线前缀，*pbTruncated=DM_TRUE */
    if (uBodyCap > 0u)
    {
      (void)dao_sb_append_n(pstOut, s_acTopRedlines, uBodyCap);
      dao__cap_utf8_bytes(pstOut, uBodyCap);
    }
  }
  dao_sb_free(&stMeta);
  if (NULL != pcRaw)
  {
    dm_free(pcRaw);
    pcRaw = NULL;
  }

  /* 4. 仅在 bEmitMark == DM_TRUE (uMaxBytes >= 292 B 且截断) 时追加 38 B 标记 */
  if (pstOut->uLen > uBodyCap)
  {
    dao__cap_utf8_bytes(pstOut, uBodyCap);
  }
  if (DM_TRUE == bEmitMark)
  {
    (void)dao_sb_append_n(pstOut, s_acTruncMark, uMarkLen);
  }
  if (NULL != pbTruncated)
  {
    *pbTruncated = bTrunc;
  }
  return;
}

void dao_probe_build_state_capsule(dm_in const dao_call_ctx_st *pstC,
                                   dm_in const dao_task_st *pstTask,
                                   dm_in const dao_json_st *pstArgs, dm_out dao_sb_st *pstOut,
                                   dm_out bool_t *pbTruncated)
{
  dao__build_state_capsule(pstC, pstTask, pstArgs, pstOut, pbTruncated);
  return;
}

static void dao__push_notice_str(dm_io dao_json_st *pstOutObj, dm_in const char *pcMsg)
{
  dao_json_st *pstNotices = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstOutObj) || (DAO_JSON_OBJ != pstOutObj->eType))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstOutObj->u.stObj.uLen; uIdx++)
  {
    if (0 == strcmp(pstOutObj->u.stObj.pstItems[uIdx].pcKey, "notices"))
    {
      pstNotices = pstOutObj->u.stObj.pstItems[uIdx].pstVal;
      break;
    }
  }
  if (NULL == pstNotices)
  {
    pstNotices = dao_json_new_arr();
    (void)dao_json_obj_set(pstOutObj, "notices", pstNotices);
  }
  if (DAO_JSON_ARR == pstNotices->eType)
  {
    (void)dao_json_arr_push(pstNotices, dao_json_new_str(pcMsg));
  }
  return;
}

void dao_probe_auto_hook_ex(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask,
                            dm_in const dao_json_st *pstArgs,
                            dm_in const dao_probe_res_st *pstPreProbe,
                            dm_io dao_json_st *pstOutObj)
{
  dao_probe_locate_req_st stLocReq;
  dao_probe_res_st stProbe;
  bool_t bFound = DM_FALSE;
  uint32 u32EffComp = 0u;
  uint64 u64EffCur = 0u;
  uint64 u64EffPeak = 0u;
  uint32 u32PrevSeen = (NULL != pstTask) ? pstTask->stUsage.u32LastSeenComp : 0u;
  dao_ctx_zone_et eZone = DAO_ZONE_GREEN;
  bool_t bPreWarn = DM_FALSE;
  uint64 u64WarnThr = 0u;
  uint64 u64EffWin = 0u;
  uint64 u64ReportedWin = 0u;
  char acModel[64];
  char acEffHost[32];
  bool_t bCompactInc = DM_FALSE;

  if ((NULL == pstC) || (NULL == pstOutObj))
  {
    return;
  }
  memset(&stLocReq, 0, sizeof(stLocReq));
  stLocReq.pcExplicit = dao_arg_opt_str(pstArgs, "transcript");
  stLocReq.pcConversationId = dao_arg_opt_str(pstArgs, "conversation_id");
  stLocReq.pcHost = dao_arg_opt_str(pstArgs, "host");
  stLocReq.pcCwd = dao_arg_opt_str(pstArgs, "work_cwd");
  stLocReq.pcOrchestrator = dao_arg_opt_str(pstArgs, "orchestrator");
  if (NULL != pstPreProbe)
  {
    stProbe = *pstPreProbe;
    bFound = pstPreProbe->bFound;
  }
  else
  {
    bFound = dao_probe_run_ex(&stLocReq, &pstC->pstCfg->stCtxHealth, pstC->pcRoot, &stProbe, NULL);
  }

  if (NULL != pstTask)
  {
    u32EffComp = pstTask->stUsage.u32CompactCount;
    u64EffCur = pstTask->stUsage.u64CurrentContext;
    u64EffPeak = pstTask->stUsage.u64PeakContext;
  }
  if (DM_TRUE == bFound)
  {
    if (stProbe.u32Compacts > u32EffComp)
    {
      u32EffComp = stProbe.u32Compacts;
    }
    /* 表 1：实时对话量以本次探针结果为准（压完后可回落清零，绝不锁死历史最高值） */
    u64EffCur = stProbe.u64CurrentContext;
    if (stProbe.u64PeakContext > u64EffPeak)
    {
      u64EffPeak = stProbe.u64PeakContext;
    }
    u64ReportedWin = stProbe.u64ContextWindow;
  }
  acEffHost[0] = '\0';
  if ((DM_TRUE == bFound) && ('\0' != stProbe.acHost[0]))
  {
    (void)snprintf(acEffHost, sizeof(acEffHost), "%s", stProbe.acHost);
  }
  else
  {
    dao__resolve_host_name(stLocReq.pcHost, NULL, NULL, DM_FALSE, acEffHost);
  }
  dao_probe_resolve_model(pstArgs, pstTask, (DM_TRUE == bFound) ? &stProbe : NULL, acModel);
  eZone = dao_probe_eval_zone(u32EffComp, u64EffPeak, &pstC->pstCfg->stCtxHealth);
  u64EffWin = dao_probe_effective_window_ex(acEffHost, acModel, u64ReportedWin,
                                            &pstC->pstCfg->stCtxHealth);
  u64WarnThr = dao_probe_pre_compact_threshold_ex(acEffHost, acModel, u64ReportedWin,
                                                  &pstC->pstCfg->stCtxHealth);
  bPreWarn = (u64EffCur >= u64WarnThr) ? DM_TRUE : DM_FALSE;
  bCompactInc =
      ((DM_TRUE == bFound) && (stProbe.u32Compacts > 0u) && (stProbe.u32Compacts > u32PrevSeen))
          ? DM_TRUE
          : DM_FALSE;

  /* 探测到有效水位且允许落账时自动写 usage 事件 */
  if ((DM_TRUE == bFound) && (DM_FALSE == pstC->bReadOnly) && (NULL != pstTask) &&
      (NULL != pstTask->pcId) && ('\0' != pstTask->pcId[0]))
  {
    bool_t bNeedEmit =
        ((stProbe.u32Compacts != pstTask->stUsage.u32CompactCount) ||
         (stProbe.u64CurrentContext != pstTask->stUsage.u64CurrentContext) ||
         (stProbe.u64PeakContext != pstTask->stUsage.u64PeakContext) ||
         (stProbe.u32Turns != pstTask->stUsage.u32Turns) || (DM_TRUE == bCompactInc))
            ? DM_TRUE
            : DM_FALSE;
    if (DM_TRUE == bNeedEmit)
    {
      dao_json_st *pstEv = dao_json_new_obj();
      dao_error_st stIgn;
      dao_err_clear(&stIgn);
      dao_jset_int(pstEv, "compact_count", (int64)u32EffComp);
      dao_jset_int(pstEv, "current_context", (int64)u64EffCur);
      dao_jset_int(pstEv, "peak_context", (int64)u64EffPeak);
      dao_jset_int(pstEv, "turns", (int64)stProbe.u32Turns);
      if ('\0' != acModel[0])
      {
        dao_jset_str(pstEv, "model", acModel);
      }
      if ('\0' != stProbe.acSessionId[0])
      {
        dao_jset_str(pstEv, "session_id", stProbe.acSessionId);
      }
      dao_jset_str(pstEv, "zone", dao_probe_zone_str(eZone));
      if (DM_TRUE == bCompactInc)
      {
        dao_jset_int(pstEv, "capsule_compacts_seen", (int64)u32EffComp);
      }
      dao_jset_bool(pstEv, "add", DM_FALSE);
      (void)dao_cctx_emit(pstC, "usage", pstTask->pcId, pstEv, &stIgn);
      dao_json_free(pstEv);
    }
  }
  else if ((DM_TRUE == bCompactInc) && (DM_FALSE == pstC->bReadOnly) && (NULL != pstTask) &&
           (NULL != pstTask->pcId) && ('\0' != pstTask->pcId[0]))
  {
    dao_json_st *pstEv = dao_json_new_obj();
    dao_error_st stIgn;
    dao_err_clear(&stIgn);
    dao_jset_int(pstEv, "capsule_compacts_seen", (int64)u32EffComp);
    dao_jset_str(pstEv, "zone", dao_probe_zone_str(eZone));
    dao_jset_bool(pstEv, "add", DM_TRUE);
    (void)dao_cctx_emit(pstC, "usage", pstTask->pcId, pstEv, &stIgn);
    dao_json_free(pstEv);
  }

  if ((DM_TRUE == bFound) || (u32EffComp > 0u) || (u64EffCur > 0u) || (u64EffPeak > 0u))
  {
    dao_jset_str(pstOutObj, "context_zone", dao_probe_zone_str(eZone));
    dao_jset_int(pstOutObj, "compact_count", (int64)u32EffComp);
    dao_jset_int(pstOutObj, "current_context", (int64)u64EffCur);
    dao_jset_int(pstOutObj, "peak_context", (int64)u64EffPeak);
    if (u64EffWin > 0u)
    {
      dao_jset_int(pstOutObj, "context_window", (int64)u64EffWin);
    }
    if (u64WarnThr > 0u)
    {
      dao_jset_int(pstOutObj, "warn_threshold", (int64)u64WarnThr);
    }
    if ('\0' != acEffHost[0])
    {
      dao_jset_str(pstOutObj, "host", acEffHost);
    }
    if ('\0' != stProbe.acProbeSource[0])
    {
      dao_jset_str(pstOutObj, "probe_source", stProbe.acProbeSource);
    }
    if ('\0' != acModel[0])
    {
      dao_jset_str(pstOutObj, "model", acModel);
    }
  }

  /* 无条件输出双层宿主与 active_harness 激活对象（不依赖转录文件命中） */
  {
    char acOrch[32];
    char acRuntime[32];
    if ('\0' != stProbe.acOrchestrator[0])
    {
      (void)snprintf(acOrch, sizeof(acOrch), "%s", stProbe.acOrchestrator);
    }
    else
    {
      dao_probe_detect_orchestrator(stLocReq.pcOrchestrator, acOrch, sizeof(acOrch));
    }
    if ('\0' != acEffHost[0])
    {
      (void)snprintf(acRuntime, sizeof(acRuntime), "%s", acEffHost);
    }
    else if ('\0' != stProbe.acRuntime[0])
    {
      (void)snprintf(acRuntime, sizeof(acRuntime), "%s", stProbe.acRuntime);
    }
    else
    {
      (void)snprintf(acRuntime, sizeof(acRuntime), "unknown");
    }
    dao_jset_str(pstOutObj, "orchestrator", acOrch);
    dao_jset_str(pstOutObj, "runtime", acRuntime);
    dao_probe_build_active_harness(pstC->pstCfg, acOrch, acRuntime, pstOutObj);
  }

  /* 表 1：压前整理提醒（仅提醒落盘白板/STATE.md，绝不锁死红区） */
  if (DM_TRUE == bPreWarn)
  {
    dao_sb_st stWarn;
    dao_sb_init(&stWarn);
    dao_jset_str(pstOutObj, "pre_compact_alert", "PRE_COMPACT_SYNC_ADVISED");
    (void)dao_sb_appendf(
        &stWarn,
        "PRE_COMPACT_SYNC_ADVISED: 当前未压缩对话量已达 %.1f 万 token，"
        "请把重要共识与进度整理落盘进白板/STATE.md，为自动压缩打底；不需换人",
        (double)u64EffCur / 10000.0);
    dao__push_notice_str(pstOutObj, stWarn.pcData);
    dao_sb_free(&stWarn);
  }

  /* 表 2：红区换班告警（仅按累计压缩次数触发；同模型自主换班，连换 2 次卡死或换模型才报用户） */
  if (DAO_ZONE_RED == eZone)
  {
    dao_sb_st stAlert;
    dao_sb_init(&stAlert);
    dao_jset_str(pstOutObj, "handoff_alert", "RED_ZONE_HANDOFF_REQUIRED");
    (void)dao_sb_appendf(
        &stAlert,
        "RED_ZONE_HANDOFF_REQUIRED: 上下文已累计压缩 %u 次（当前实时 %llu token），"
        "请眼前最小活收口后写独立岗位交接单，由管理者自主调度同模型 0 压缩新会话接班"
        "（仅同一卡点连换 2 次卡死或需更换模型时才上报用户）",
        u32EffComp, (unsigned long long)u64EffCur);
    dao__push_notice_str(pstOutObj, stAlert.pcData);
    dao_sb_free(&stAlert);
  }

  if (DM_TRUE == bCompactInc)
  {
    dao_sb_st stCap;
    bool_t bCapTrunc = DM_FALSE;
    dao__build_state_capsule(pstC, pstTask, pstArgs, &stCap, &bCapTrunc);
    dao_jset_bool(pstOutObj, "compact_detected", DM_TRUE);
    dao_jset_str(pstOutObj, "post_compact_capsule",
                 (NULL != stCap.pcData) ? stCap.pcData : "");
    dao_jset_bool(pstOutObj, "capsule_truncated", bCapTrunc);
    dao__push_notice_str(
        pstOutObj,
        "COMPACT_DETECTED: 检测到本会话刚发生上下文压缩，请先核对 post_compact_capsule 硬事实再继续干活");
    dao_sb_free(&stCap);
  }
  return;
}

void dao_probe_auto_hook(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask,
                         dm_in const dao_json_st *pstArgs, dm_io dao_json_st *pstOutObj)
{
  dao_probe_auto_hook_ex(pstC, pstTask, pstArgs, NULL, pstOutObj);
  return;
}

/* ==========================================================================
 * 交账真实轨迹快照与 5 项言行自动对账（DAO-031）
 * ========================================================================== */

static bool_t dao__git_is_ignored_noise_path(dm_in const char *pcPath)
{
  size_t uLen = 0u;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_TRUE;
  }
  while (('.' == pcPath[0]) && (('/' == pcPath[1]) || ('\\' == pcPath[1])))
  {
    pcPath += 2;
  }
  if ((0 == strcmp(pcPath, ".dao")) || (0 == strncmp(pcPath, ".dao/", 5u)) ||
      (0 == strncmp(pcPath, ".dao\\", 5u)))
  {
    return DM_TRUE;
  }
  uLen = strlen(pcPath);
  if ((uLen >= 6u) && (0 == strcmp(pcPath + uLen - 6u, ".jsonl")))
  {
    if ((0 == strncmp(pcPath, "data/records/", 13u)) || (NULL != strstr(pcPath, "/data/records/")))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__git_collect_real_unstaged_diff(dm_in const char *pcTopLevel,
                                                  dm_io dao_sv_st *pstOut)
{
  const char *apcDiff[] = {"git", "-c", "core.quotepath=false", "diff", "--ignore-cr-at-eol",
                           "--name-only", NULL};
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;
  int iRc = 0;

  if ((NULL == pcTopLevel) || ('\0' == pcTopLevel[0]) || (NULL == pstOut))
  {
    return DM_FALSE;
  }
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcDiff;
  stCfg.pcCwd = pcTopLevel;
  stCfg.u32TimeoutMs = 5000u;
  stCfg.uMaxOutBytes = 256u * 1024u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode))
  {
    const char *pcCur = stRes.stStdout.pcData;
    bOk = DM_TRUE;
    if (NULL != pcCur)
    {
      while ('\0' != *pcCur)
      {
        const char *pcNl = strchr(pcCur, '\n');
        size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
        const char *pcPath = pcCur;
        while ((uLen > 0u) && (('\r' == pcPath[uLen - 1u]) || (' ' == pcPath[uLen - 1u])))
        {
          uLen--;
        }
        if ((uLen >= 2u) && ('"' == pcPath[0]) && ('"' == pcPath[uLen - 1u]))
        {
          pcPath++;
          uLen -= 2u;
        }
        if (uLen > 0u)
        {
          dao_sb_st stLine;
          dao_sb_init(&stLine);
          (void)dao_sb_append_n(&stLine, pcPath, uLen);
          (void)dao_sv_push(pstOut, stLine.pcData);
          dao_sb_free(&stLine);
        }
        if (NULL == pcNl)
        {
          break;
        }
        pcCur = pcNl + 1u;
      }
    }
  }
  dao_spawn_res_free(&stRes);
  return bOk;
}

static bool_t dao__collect_git_diff_files(dm_in const char *pcWorkCwd, dm_io dao_sv_st *pstOut,
                                          dm_io dao_sb_st *pstOutTopLevel)
{
  const char *apcTop[] = {"git", "rev-parse", "--show-toplevel", NULL};
  const char *apcStatus[] = {"git", "-c", "core.quotepath=false", "status", "--porcelain", "-uall",
                             NULL};
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  dao_sb_st stFallbackCwd;
  dao_sv_st stRealDiff;
  const char *pcEffCwd = pcWorkCwd;
  const char *pcCur = NULL;
  bool_t bProbed = DM_FALSE;
  bool_t bRealDiffQueried = DM_FALSE;
  bool_t bRealDiffOk = DM_FALSE;
  int iRc = 0;

  dao_sb_init(&stFallbackCwd);
  dao_sv_init(&stRealDiff);
  if ((NULL == pcEffCwd) || ('\0' == pcEffCwd[0]))
  {
    if ((DAO_ERR_OK == dao_plat_path_getcwd(&stFallbackCwd)) && (stFallbackCwd.uLen > 0u))
    {
      pcEffCwd = stFallbackCwd.pcData;
    }
  }
  if ((NULL == pcEffCwd) || ('\0' == pcEffCwd[0]) || (DM_FALSE == dao_plat_path_is_dir(pcEffCwd)))
  {
    dao_sv_free(&stRealDiff);
    dao_sb_free(&stFallbackCwd);
    return DM_FALSE;
  }
  if (NULL != pstOutTopLevel)
  {
    memset(&stCfg, 0, sizeof(stCfg));
    memset(&stRes, 0, sizeof(stRes));
    stCfg.pcFile = "git";
    stCfg.ppcArgv = apcTop;
    stCfg.pcCwd = pcEffCwd;
    stCfg.u32TimeoutMs = 3000u;
    stCfg.uMaxOutBytes = 4096u;
    if ((0 == dao_plat_spawn_sync(&stCfg, &stRes)) && (DM_FALSE == stRes.bTimedOut) &&
        (0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData))
    {
      size_t uTLen = stRes.stStdout.uLen;
      while ((uTLen > 0u) && (('\n' == stRes.stStdout.pcData[uTLen - 1u]) ||
                              ('\r' == stRes.stStdout.pcData[uTLen - 1u])))
      {
        uTLen--;
      }
      if (uTLen > 0u)
      {
        (void)dao_sb_append_n(pstOutTopLevel, stRes.stStdout.pcData, uTLen);
      }
    }
    dao_spawn_res_free(&stRes);
  }
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcStatus;
  stCfg.pcCwd = pcEffCwd;
  stCfg.u32TimeoutMs = 3000u;
  stCfg.uMaxOutBytes = 256u * 1024u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode))
  {
    bProbed = DM_TRUE;
    pcCur = stRes.stStdout.pcData;
    if (NULL != pcCur)
    {
      while ('\0' != *pcCur)
      {
        const char *pcNl = strchr(pcCur, '\n');
        size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
        if (uLen > 3u)
        {
          char cX = pcCur[0];
          char cY = pcCur[1];
          const char *pcPath = pcCur + 3u;
          size_t uPLen = uLen - 3u;
          const char *pcArrow = strstr(pcPath, " -> ");
          if ((NULL != pcArrow) && ((size_t)(pcArrow - pcPath) < uPLen))
          {
            pcPath = pcArrow + 4u;
            uPLen = (size_t)((pcCur + uLen) - pcPath);
          }
          while ((uPLen > 0u) && (('\r' == pcPath[uPLen - 1u]) || (' ' == pcPath[uPLen - 1u])))
          {
            uPLen--;
          }
          if ((uPLen >= 2u) && ('"' == pcPath[0]) && ('"' == pcPath[uPLen - 1u]))
          {
            pcPath++;
            uPLen -= 2u;
          }
          if (uPLen > 0u)
          {
            dao_sb_st stRel;
            dao_sb_init(&stRel);
            (void)dao_sb_append_n(&stRel, pcPath, uPLen);
            if (DM_FALSE == dao__git_is_ignored_noise_path(stRel.pcData))
            {
              bool_t bSkipCrlf = DM_FALSE;
              if ((' ' == cX) && ('M' == cY) && (NULL != pstOutTopLevel) &&
                  (pstOutTopLevel->uLen > 0u))
              {
                if (DM_FALSE == bRealDiffQueried)
                {
                  bRealDiffQueried = DM_TRUE;
                  bRealDiffOk =
                      dao__git_collect_real_unstaged_diff(pstOutTopLevel->pcData, &stRealDiff);
                }
                if ((DM_TRUE == bRealDiffOk) &&
                    (DM_FALSE == dao_sv_contains(&stRealDiff, stRel.pcData)))
                {
                  bSkipCrlf = DM_TRUE;
                }
              }
              if (DM_FALSE == bSkipCrlf)
              {
                (void)dao_sv_push(pstOut, stRel.pcData);
              }
            }
            dao_sb_free(&stRel);
          }
        }
        if (NULL == pcNl)
        {
          break;
        }
        pcCur = pcNl + 1u;
      }
    }
  }
  dao_spawn_res_free(&stRes);
  dao_sv_free(&stRealDiff);
  dao_sb_free(&stFallbackCwd);
  return bProbed;
}

void dao_git_dirty_snap_init(dm_out dao_git_dirty_snap_st *pstSnap)
{
  if (NULL == pstSnap)
  {
    return;
  }
  pstSnap->bProbed = DM_FALSE;
  dao_sb_init(&pstSnap->stTopLevel);
  dao_sb_init(&pstSnap->stHead);
  dao_sv_init(&pstSnap->stFiles);
  dao_kv_init(&pstSnap->stHashes);
  return;
}

void dao_git_dirty_snap_free(dm_io dao_git_dirty_snap_st *pstSnap)
{
  if (NULL == pstSnap)
  {
    return;
  }
  pstSnap->bProbed = DM_FALSE;
  dao_sb_free(&pstSnap->stTopLevel);
  dao_sb_free(&pstSnap->stHead);
  dao_sv_free(&pstSnap->stFiles);
  dao_kv_free(&pstSnap->stHashes);
  return;
}

static bool_t dao__git_is_hex_oid(dm_in const char *pcStr, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  if ((NULL == pcStr) || ((40u != uLen) && (64u != uLen)))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    char cCh = pcStr[uIdx];
    if (!(((cCh >= '0') && (cCh <= '9')) || ((cCh >= 'a') && (cCh <= 'f'))))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__git_query_index_binding(dm_in const char *pcTopLevel, dm_in const char *pcRel,
                                           dm_in char cX, dm_out char acOut[96])
{
  const char *apcLs[6];
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;
  int iRc = 0;

  acOut[0] = '\0';
  if ((NULL == pcTopLevel) || (NULL == pcRel) || ('\0' == pcRel[0]))
  {
    return DM_FALSE;
  }
  apcLs[0] = "git";
  apcLs[1] = "ls-files";
  apcLs[2] = "-s";
  apcLs[3] = "--";
  apcLs[4] = pcRel;
  apcLs[5] = NULL;

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcLs;
  stCfg.pcCwd = pcTopLevel;
  stCfg.u32TimeoutMs = 3000u;
  stCfg.uMaxOutBytes = 4096u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode))
  {
    if ('D' == cX)
    {
      if ((NULL == stRes.stStdout.pcData) || (0u == stRes.stStdout.uLen))
      {
        (void)snprintf(acOut, 96u, "DELETED");
        bOk = DM_TRUE;
      }
    }
    else if ((NULL != stRes.stStdout.pcData) && (stRes.stStdout.uLen > 0u))
    {
      const char *pcBuf = stRes.stStdout.pcData;
      size_t uLen = stRes.stStdout.uLen;
      if ((uLen > 0u) && ('\n' == pcBuf[uLen - 1u]))
      {
        uLen--;
      }
      if ((uLen > 0u) && ('\r' == pcBuf[uLen - 1u]))
      {
        uLen--;
      }
      if ((uLen > 0u) && (NULL == memchr(pcBuf, '\n', uLen)))
      {
        const char *pcSp1 = (const char *)memchr(pcBuf, ' ', uLen);
        if ((NULL != pcSp1) && (6u == (size_t)(pcSp1 - pcBuf)) &&
            ((0 == memcmp(pcBuf, "100644", 6u)) || (0 == memcmp(pcBuf, "100755", 6u))))
        {
          const char *pcOid = pcSp1 + 1u;
          size_t uRem1 = uLen - (size_t)(pcOid - pcBuf);
          const char *pcSp2 = (const char *)memchr(pcOid, ' ', uRem1);
          if (NULL != pcSp2)
          {
            size_t uOidLen = (size_t)(pcSp2 - pcOid);
            const char *pcStage = pcSp2 + 1u;
            size_t uRem2 = uLen - (size_t)(pcStage - pcBuf);
            if ((DM_TRUE == dao__git_is_hex_oid(pcOid, uOidLen)) && (uRem2 >= 2u) &&
                ('0' == pcStage[0]) && ('\t' == pcStage[1]))
            {
              (void)snprintf(acOut, 96u, "%.6s:%.*s", pcBuf, (int)uOidLen, pcOid);
              bOk = DM_TRUE;
            }
          }
        }
      }
    }
  }
  dao_spawn_res_free(&stRes);
  return bOk;
}

static void dao__git_set_fail(dm_io dao_git_dirty_snap_st *pstOut, dm_in const char *pcReason,
                              dm_in const char *pcPath)
{
  if (NULL == pstOut)
  {
    return;
  }
  (void)snprintf(pstOut->acFailReason, sizeof(pstOut->acFailReason), "%s",
                 (NULL != pcReason) ? pcReason : "");
  (void)snprintf(pstOut->acFailPath, sizeof(pstOut->acFailPath), "%s",
                 (NULL != pcPath) ? pcPath : "");
  return;
}

static void dao__git_norm_realpath(dm_in const char *pcPath, dm_out dao_sb_st *pstOut)
{
  dao_sb_st stReal;

  dao_sb_init(pstOut);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return;
  }
  dao_sb_init(&stReal);
  if ((DAO_ERR_OK == dao_plat_path_realpath(pcPath, &stReal)) && (stReal.uLen > 0u))
  {
    (void)dao_sb_append(pstOut, stReal.pcData);
  }
  else
  {
    (void)dao_sb_append(pstOut, pcPath);
  }
  dao_sb_free(&stReal);
  if (NULL != pstOut->pcData)
  {
    dao_path_norm_slashes(pstOut->pcData);
    while ((pstOut->uLen > 1u) && ('/' == pstOut->pcData[pstOut->uLen - 1u]) &&
           !((3u == pstOut->uLen) && (':' == pstOut->pcData[1])))
    {
      pstOut->pcData[--pstOut->uLen] = '\0';
    }
  }
  return;
}

static int dao__git_count_dirents_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  size_t *puCnt = (size_t *)pvUser;

  (void)iType;
  if ((NULL == pcName) || (0 == strcmp(pcName, ".")) || (0 == strcmp(pcName, "..")))
  {
    return 0;
  }
  if (NULL != puCnt)
  {
    (*puCnt)++;
  }
  return 1; /* 仅需判定是否严格为 0 条目，见任一条目（含 .git / 隐藏项）即停 */
}

static bool_t dao__git_query_gitlink_oid(dm_in const char *pcTopLevel, dm_in const char *pcRelClean,
                                         dm_out char acIdxOid[65])
{
  const char *apcLs[6];
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;
  int iRc = 0;

  acIdxOid[0] = '\0';
  if ((NULL == pcTopLevel) || (NULL == pcRelClean) || ('\0' == pcRelClean[0]))
  {
    return DM_FALSE;
  }
  apcLs[0] = "git";
  apcLs[1] = "ls-files";
  apcLs[2] = "--stage";
  apcLs[3] = "--";
  apcLs[4] = pcRelClean;
  apcLs[5] = NULL;

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcLs;
  stCfg.pcCwd = pcTopLevel;
  stCfg.u32TimeoutMs = 3000u;
  stCfg.uMaxOutBytes = 4096u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData) && (stRes.stStdout.uLen > 0u))
  {
    const char *pcBuf = stRes.stStdout.pcData;
    size_t uLen = stRes.stStdout.uLen;
    if ((uLen > 0u) && ('\n' == pcBuf[uLen - 1u]))
    {
      uLen--;
    }
    if ((uLen > 0u) && ('\r' == pcBuf[uLen - 1u]))
    {
      uLen--;
    }
    if ((uLen > 0u) && (NULL == memchr(pcBuf, '\n', uLen)) && (uLen >= 7u) &&
        (0 == memcmp(pcBuf, "160000 ", 7u)))
    {
      const char *pcOid = pcBuf + 7u;
      size_t uRem1 = uLen - 7u;
      const char *pcSp2 = (const char *)memchr(pcOid, ' ', uRem1);
      if (NULL != pcSp2)
      {
        size_t uOidLen = (size_t)(pcSp2 - pcOid);
        const char *pcStage = pcSp2 + 1u;
        size_t uRem2 = uLen - (size_t)(pcStage - pcBuf);
        if ((DM_TRUE == dao__git_is_hex_oid(pcOid, uOidLen)) && (uOidLen < 65u) &&
            (uRem2 >= 2u) && ('0' == pcStage[0]) && ('\t' == pcStage[1]))
        {
          memcpy(acIdxOid, pcOid, uOidLen);
          acIdxOid[uOidLen] = '\0';
          bOk = DM_TRUE;
        }
      }
    }
  }
  dao_spawn_res_free(&stRes);
  return bOk;
}

static bool_t dao__git_hash_gitlink_state(dm_in const char *pcAbs, dm_in const char *pcRelClean,
                                          dm_in char cX, dm_in char cY, dm_in const char *pcIdxOid,
                                          dm_io size_t *puTotalFiles, dm_out char acValOut[256],
                                          dm_io dao_git_dirty_snap_st *pstOut)
{
  const char *apcTop[] = {"git", "rev-parse", "--show-toplevel", NULL};
  const char *apcHead[] = {"git", "rev-parse", "--verify", "-q", "HEAD", NULL};
  const char *apcStatus[] = {"git", "-c", "core.quotepath=false", "status", "--porcelain", "-uall",
                             NULL};
  size_t uDirEntries = 0u;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  dao_sb_st stExpAbs;
  dao_sb_st stSubTop;
  char acSubHead[65];
  dao_kvlist_st stSubHashes;
  size_t uSubCount = 0u;
  bool_t bOk = DM_FALSE;
  int iRc = 0;

  acValOut[0] = '\0';
  acSubHead[0] = '\0';

  /* 守卫 ④: UNINIT 须实证目录严格 0 条目（含 .git 与所有隐藏项） */
  if (DM_OK != dao_plat_scandir(pcAbs, dao__git_count_dirents_cb, &uDirEntries))
  {
    dao__git_set_fail(pstOut, "GITLINK_UNVERIFIED", pcRelClean);
    return DM_FALSE;
  }
  if (0u == uDirEntries)
  {
    (void)snprintf(acValOut, 256u, "160000:%c%c:%s:UNINIT", cX, cY, pcIdxOid);
    return DM_TRUE;
  }

  /* 子仓根边界验证：rev-parse --show-toplevel 归一化后必须严格等于 pcAbs（防无 .git 穿透父仓） */
  dao__git_norm_realpath(pcAbs, &stExpAbs);
  dao_sb_init(&stSubTop);
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcTop;
  stCfg.pcCwd = pcAbs;
  stCfg.u32TimeoutMs = 3000u;
  stCfg.uMaxOutBytes = 4096u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData))
  {
    size_t uTLen = stRes.stStdout.uLen;
    while ((uTLen > 0u) && (('\n' == stRes.stStdout.pcData[uTLen - 1u]) ||
                            ('\r' == stRes.stStdout.pcData[uTLen - 1u])))
    {
      uTLen--;
    }
    if (uTLen > 0u)
    {
      dao_sb_st stRaw;
      dao_sb_init(&stRaw);
      (void)dao_sb_append_n(&stRaw, stRes.stStdout.pcData, uTLen);
      dao__git_norm_realpath(stRaw.pcData, &stSubTop);
      dao_sb_free(&stRaw);
    }
  }
  dao_spawn_res_free(&stRes);
  if ((0u == stExpAbs.uLen) || (stSubTop.uLen != stExpAbs.uLen) ||
      (0 != dao_plat_path_ncmp(stSubTop.pcData, stExpAbs.pcData, stExpAbs.uLen)))
  {
    dao_sb_free(&stSubTop);
    dao_sb_free(&stExpAbs);
    dao__git_set_fail(pstOut, "GITLINK_UNVERIFIED", pcRelClean);
    return DM_FALSE;
  }
  dao_sb_free(&stSubTop);
  dao_sb_free(&stExpAbs);

  /* 子仓 HEAD 校验 */
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcHead;
  stCfg.pcCwd = pcAbs;
  stCfg.u32TimeoutMs = 3000u;
  stCfg.uMaxOutBytes = 256u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData))
  {
    size_t uHLen = stRes.stStdout.uLen;
    while ((uHLen > 0u) && (('\n' == stRes.stStdout.pcData[uHLen - 1u]) ||
                            ('\r' == stRes.stStdout.pcData[uHLen - 1u])))
    {
      uHLen--;
    }
    if ((DM_TRUE == dao__git_is_hex_oid(stRes.stStdout.pcData, uHLen)) && (uHLen < sizeof(acSubHead)))
    {
      memcpy(acSubHead, stRes.stStdout.pcData, uHLen);
      acSubHead[uHLen] = '\0';
    }
  }
  dao_spawn_res_free(&stRes);
  if ('\0' == acSubHead[0])
  {
    dao__git_set_fail(pstOut, "GITLINK_UNVERIFIED", pcRelClean);
    return DM_FALSE;
  }

  /* 守卫 ③: 子仓 status --porcelain -uall 与 4 项 fail-closed 护栏（软链/冲突/超 16 文件/嵌套目录） */
  dao_kv_init(&stSubHashes);
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcStatus;
  stCfg.pcCwd = pcAbs;
  stCfg.u32TimeoutMs = 3000u;
  stCfg.uMaxOutBytes = 256u * 1024u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode))
  {
    const char *pcCur = stRes.stStdout.pcData;
    bOk = DM_TRUE;
    while ((NULL != pcCur) && ('\0' != *pcCur))
    {
      const char *pcNl = strchr(pcCur, '\n');
      size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
      if (uLen > 3u)
      {
        char cSX = pcCur[0];
        char cSY = pcCur[1];
        const char *pcPath = pcCur + 3u;
        size_t uPLen = uLen - 3u;
        const char *pcArrow = strstr(pcPath, " -> ");
        if ((NULL != pcArrow) && ((size_t)(pcArrow - pcPath) < uPLen))
        {
          pcPath = pcArrow + 4u;
          uPLen = (size_t)((pcCur + uLen) - pcPath);
        }
        while ((uPLen > 0u) && (('\r' == pcPath[uPLen - 1u]) || (' ' == pcPath[uPLen - 1u])))
        {
          uPLen--;
        }
        if ((uPLen >= 2u) && ('"' == pcPath[0]) && ('"' == pcPath[uPLen - 1u]))
        {
          pcPath++;
          uPLen -= 2u;
        }
        if (uPLen > 0u)
        {
          dao_sb_st stSubRel;
          dao_sb_st stSubFull;
          dao_sb_st stSubAbs;
          bool_t bSubStaged = ((' ' != cSX) && ('?' != cSX)) ? DM_TRUE : DM_FALSE;
          char acSubIdx[96];
          char acSubWt[80];
          char acSubVal[200];

          dao_sb_init(&stSubRel);
          dao_sb_init(&stSubFull);
          (void)dao_sb_append_n(&stSubRel, pcPath, uPLen);
          if (NULL != stSubRel.pcData)
          {
            dao_path_norm_slashes(stSubRel.pcData);
            while ((stSubRel.uLen > 1u) && ('/' == stSubRel.pcData[stSubRel.uLen - 1u]))
            {
              stSubRel.pcData[--stSubRel.uLen] = '\0';
            }
          }
          (void)dao_sb_appendf(&stSubFull, "%s/%s", pcRelClean,
                               (NULL != stSubRel.pcData) ? stSubRel.pcData : "");

          if (('U' == cSX) || ('U' == cSY) || (('A' == cSX) && ('A' == cSY)) ||
              (('D' == cSX) && ('D' == cSY)))
          {
            dao__git_set_fail(pstOut, "GITLINK_MERGE_CONFLICT", stSubFull.pcData);
            dao_sb_free(&stSubFull);
            dao_sb_free(&stSubRel);
            bOk = DM_FALSE;
            break;
          }
          uSubCount++;
          if ((uSubCount > DAO_GIT_GITLINK_MAX_FILES) ||
              ((*puTotalFiles + uSubCount) > DAO_GIT_DIRTY_HASH_MAX_FILES))
          {
            dao__git_set_fail(pstOut, "GITLINK_MAX_FILES_EXCEEDED", pcRelClean);
            dao_sb_free(&stSubFull);
            dao_sb_free(&stSubRel);
            bOk = DM_FALSE;
            break;
          }
          if (NULL != dao_kv_get(&stSubHashes, stSubRel.pcData))
          {
            dao__git_set_fail(pstOut, "DUPLICATE_PATH", stSubFull.pcData);
            dao_sb_free(&stSubFull);
            dao_sb_free(&stSubRel);
            bOk = DM_FALSE;
            break;
          }
          dao_sb_init(&stSubAbs);
          (void)dao_plat_path_join(&stSubAbs, pcAbs, stSubRel.pcData);
          if ((NULL == stSubAbs.pcData) || (0u == stSubAbs.uLen) ||
              (DM_TRUE == dao_plat_path_is_symlink(stSubAbs.pcData)))
          {
            dao__git_set_fail(pstOut, "GITLINK_SYMLINK", stSubFull.pcData);
            dao_sb_free(&stSubAbs);
            dao_sb_free(&stSubFull);
            dao_sb_free(&stSubRel);
            bOk = DM_FALSE;
            break;
          }
          if (DM_TRUE == dao_plat_path_is_dir(stSubAbs.pcData))
          {
            dao__git_set_fail(pstOut, "GITLINK_NESTED_UNSUPPORTED", stSubFull.pcData);
            dao_sb_free(&stSubAbs);
            dao_sb_free(&stSubFull);
            dao_sb_free(&stSubRel);
            bOk = DM_FALSE;
            break;
          }
          acSubIdx[0] = '\0';
          acSubWt[0] = '\0';
          if (DM_TRUE == bSubStaged)
          {
            if (DM_FALSE == dao__git_query_index_binding(pcAbs, stSubRel.pcData, cSX, acSubIdx))
            {
              dao__git_set_fail(pstOut, "GITLINK_UNVERIFIED", stSubFull.pcData);
              dao_sb_free(&stSubAbs);
              dao_sb_free(&stSubFull);
              dao_sb_free(&stSubRel);
              bOk = DM_FALSE;
              break;
            }
          }
          if (DM_FALSE == dao_plat_path_exists(stSubAbs.pcData))
          {
            (void)snprintf(acSubWt, sizeof(acSubWt), "DELETED");
          }
          else
          {
            uint64 u64Sz = 0u;
            uint8 auDigest[DM_SHA256_DIGEST_SIZE];
            char acHex65[DM_SHA256_HEX_SIZE];
            if ((DM_FALSE == dao_plat_path_is_file(stSubAbs.pcData)) ||
                (DM_FALSE == dao_plat_file_mtime_size(stSubAbs.pcData, NULL, &u64Sz)))
            {
              dao__git_set_fail(pstOut, "FILE_HASH_FAILED", stSubFull.pcData);
              dao_sb_free(&stSubAbs);
              dao_sb_free(&stSubFull);
              dao_sb_free(&stSubRel);
              bOk = DM_FALSE;
              break;
            }
            if (u64Sz > DAO_GIT_DIRTY_HASH_MAX_FILE_BYTES)
            {
              dao__git_set_fail(pstOut, "FILE_TOO_LARGE", stSubFull.pcData);
              dao_sb_free(&stSubAbs);
              dao_sb_free(&stSubFull);
              dao_sb_free(&stSubRel);
              bOk = DM_FALSE;
              break;
            }
            if ((DM_OK != dm_sha256_file(stSubAbs.pcData, auDigest)) ||
                (DM_OK != dm_sha256_to_hex(auDigest, acHex65, sizeof(acHex65))))
            {
              dao__git_set_fail(pstOut, "FILE_HASH_FAILED", stSubFull.pcData);
              dao_sb_free(&stSubAbs);
              dao_sb_free(&stSubFull);
              dao_sb_free(&stSubRel);
              bOk = DM_FALSE;
              break;
            }
            (void)snprintf(acSubWt, sizeof(acSubWt), "%s", acHex65);
          }
          dao_sb_free(&stSubAbs);
          if (DM_TRUE == bSubStaged)
          {
            (void)snprintf(acSubVal, sizeof(acSubVal), "%c%c:%s:%s", cSX, cSY, acSubIdx, acSubWt);
          }
          else
          {
            (void)snprintf(acSubVal, sizeof(acSubVal), "%c%c:%s", cSX, cSY, acSubWt);
          }
          if (DAO_ERR_OK != dao_kv_set(&stSubHashes, stSubRel.pcData, acSubVal))
          {
            dao__git_set_fail(pstOut, "FILE_HASH_FAILED", stSubFull.pcData);
            dao_sb_free(&stSubFull);
            dao_sb_free(&stSubRel);
            bOk = DM_FALSE;
            break;
          }
          dao_sb_free(&stSubFull);
          dao_sb_free(&stSubRel);
        }
      }
      if (NULL == pcNl)
      {
        break;
      }
      pcCur = pcNl + 1u;
    }
  }
  else
  {
    dao__git_set_fail(pstOut, "GITLINK_UNVERIFIED", pcRelClean);
  }
  dao_spawn_res_free(&stRes);

  if (DM_FALSE == bOk)
  {
    dao_kv_free(&stSubHashes);
    return DM_FALSE;
  }

  {
    char acSubDirty[DM_SHA256_HEX_SIZE];
    if (0u == stSubHashes.uLen)
    {
      (void)snprintf(acSubDirty, sizeof(acSubDirty), "CLEAN");
    }
    else
    {
      dao_sb_st stConcat;
      size_t uI = 0u;
      uint8 auDig[DM_SHA256_DIGEST_SIZE];

      dao_kv_sort_by_key(&stSubHashes);
      dao_sb_init(&stConcat);
      for (uI = 0u; uI < stSubHashes.uLen; uI++)
      {
        (void)dao_sb_appendf(&stConcat, "%s=%s\n", stSubHashes.pstItems[uI].pcKey,
                             stSubHashes.pstItems[uI].pcVal);
      }
      if ((DM_OK != dm_sha256_buf((NULL != stConcat.pcData) ? stConcat.pcData : "", stConcat.uLen,
                                  auDig)) ||
          (DM_OK != dm_sha256_to_hex(auDig, acSubDirty, sizeof(acSubDirty))))
      {
        dao_sb_free(&stConcat);
        dao_kv_free(&stSubHashes);
        dao__git_set_fail(pstOut, "FILE_HASH_FAILED", pcRelClean);
        return DM_FALSE;
      }
      dao_sb_free(&stConcat);
    }
    (void)snprintf(acValOut, 256u, "160000:%c%c:%s:%s:%s", cX, cY, pcIdxOid, acSubHead, acSubDirty);
  }
  dao_kv_free(&stSubHashes);
  *puTotalFiles += uSubCount;
  return DM_TRUE;
}

bool_t dao_probe_collect_git_dirty_hashes(dm_in const char *pcWorkCwd,
                                          dm_out dao_git_dirty_snap_st *pstOut)
{
  const char *apcTop[] = {"git", "rev-parse", "--show-toplevel", NULL};
  const char *apcHead[] = {"git", "rev-parse", "--verify", "-q", "HEAD", NULL};
  const char *apcSymHead[] = {"git", "symbolic-ref", "-q", "HEAD", NULL};
  const char *apcStatus[] = {"git", "-c", "core.quotepath=false", "status", "--porcelain", "-uall",
                             NULL};
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  dao_sb_st stFallbackCwd;
  dao_sv_st stRealDiff;
  const char *pcEffCwd = pcWorkCwd;
  bool_t bRealDiffQueried = DM_FALSE;
  bool_t bRealDiffOk = DM_FALSE;
  bool_t bOk = DM_FALSE;
  size_t uTotalFiles = 0u;
  int iRc = 0;

  if (NULL == pstOut)
  {
    return DM_FALSE;
  }
  dao_git_dirty_snap_free(pstOut);
  dao_git_dirty_snap_init(pstOut);
  dao_sb_init(&stFallbackCwd);
  dao_sv_init(&stRealDiff);

  if ((NULL == pcEffCwd) || ('\0' == pcEffCwd[0]))
  {
    if ((DAO_ERR_OK == dao_plat_path_getcwd(&stFallbackCwd)) && (stFallbackCwd.uLen > 0u))
    {
      pcEffCwd = stFallbackCwd.pcData;
    }
  }
  if ((NULL == pcEffCwd) || ('\0' == pcEffCwd[0]) || (DM_FALSE == dao_plat_path_is_dir(pcEffCwd)))
  {
    dao__git_set_fail(pstOut, "NOT_GIT_REPO", (NULL != pcEffCwd) ? pcEffCwd : "");
    dao_sv_free(&stRealDiff);
    dao_sb_free(&stFallbackCwd);
    return DM_FALSE;
  }

  /* Step 2: toplevel (realpath + norm_slashes) */
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcTop;
  stCfg.pcCwd = pcEffCwd;
  stCfg.u32TimeoutMs = 3000u;
  stCfg.uMaxOutBytes = 4096u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData))
  {
    size_t uTLen = stRes.stStdout.uLen;
    while ((uTLen > 0u) && (('\n' == stRes.stStdout.pcData[uTLen - 1u]) ||
                            ('\r' == stRes.stStdout.pcData[uTLen - 1u])))
    {
      uTLen--;
    }
    if (uTLen > 0u)
    {
      dao_sb_st stRawTop;
      dao_sb_st stNormTop;
      dao_sb_init(&stRawTop);
      (void)dao_sb_append_n(&stRawTop, stRes.stStdout.pcData, uTLen);
      dao__git_norm_realpath(stRawTop.pcData, &stNormTop);
      if (stNormTop.uLen > 0u)
      {
        (void)dao_sb_append(&pstOut->stTopLevel, stNormTop.pcData);
      }
      dao_sb_free(&stNormTop);
      dao_sb_free(&stRawTop);
    }
  }
  dao_spawn_res_free(&stRes);
  if ((NULL == pstOut->stTopLevel.pcData) || (0u == pstOut->stTopLevel.uLen))
  {
    dao_sv_free(&stRealDiff);
    dao_sb_free(&stFallbackCwd);
    dao_git_dirty_snap_free(pstOut);
    dao_git_dirty_snap_init(pstOut);
    dao__git_set_fail(pstOut, "NOT_GIT_REPO", "");
    return DM_FALSE;
  }

  /* Step 3: HEAD or UNBORN */
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcHead;
  stCfg.pcCwd = pstOut->stTopLevel.pcData;
  stCfg.u32TimeoutMs = 3000u;
  stCfg.uMaxOutBytes = 256u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData))
  {
    size_t uHLen = stRes.stStdout.uLen;
    while ((uHLen > 0u) && (('\n' == stRes.stStdout.pcData[uHLen - 1u]) ||
                            ('\r' == stRes.stStdout.pcData[uHLen - 1u])))
    {
      uHLen--;
    }
    if (uHLen > 0u)
    {
      (void)dao_sb_append_n(&pstOut->stHead, stRes.stStdout.pcData, uHLen);
    }
  }
  else if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
           (0 != stRes.i64ExitCode))
  {
    dao_spawn_res_st stSymRes;
    memset(&stCfg, 0, sizeof(stCfg));
    memset(&stSymRes, 0, sizeof(stSymRes));
    stCfg.pcFile = "git";
    stCfg.ppcArgv = apcSymHead;
    stCfg.pcCwd = pstOut->stTopLevel.pcData;
    stCfg.u32TimeoutMs = 3000u;
    stCfg.uMaxOutBytes = 256u;
    if ((0 == dao_plat_spawn_sync(&stCfg, &stSymRes)) && (DM_FALSE == stSymRes.bTimedOut) &&
        (DM_FALSE == stSymRes.bTruncated) && (0 == stSymRes.i64ExitCode) &&
        (stSymRes.stStdout.uLen > 0u))
    {
      (void)dao_sb_append(&pstOut->stHead, "UNBORN");
    }
    dao_spawn_res_free(&stSymRes);
  }
  dao_spawn_res_free(&stRes);
  if ((NULL == pstOut->stHead.pcData) || (0u == pstOut->stHead.uLen))
  {
    dao_sv_free(&stRealDiff);
    dao_sb_free(&stFallbackCwd);
    dao_git_dirty_snap_free(pstOut);
    dao_git_dirty_snap_init(pstOut);
    dao__git_set_fail(pstOut, "HEAD_UNREADABLE", "");
    return DM_FALSE;
  }

  /* Step 4 & 5: porcelain -uall + strict fail-closed hash collection (w/ 160000 gitlink + 4 guards) */
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcStatus;
  stCfg.pcCwd = pstOut->stTopLevel.pcData;
  stCfg.u32TimeoutMs = 3000u;
  stCfg.uMaxOutBytes = 256u * 1024u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if ((0 == iRc) && (DM_FALSE == stRes.bTimedOut) && (DM_FALSE == stRes.bTruncated) &&
      (0 == stRes.i64ExitCode))
  {
    const char *pcCur = stRes.stStdout.pcData;
    bOk = DM_TRUE;
    if (NULL != pcCur)
    {
      while ('\0' != *pcCur)
      {
        const char *pcNl = strchr(pcCur, '\n');
        size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
        if (uLen > 3u)
        {
          char cX = pcCur[0];
          char cY = pcCur[1];
          const char *pcPath = pcCur + 3u;
          size_t uPLen = uLen - 3u;
          const char *pcArrow = strstr(pcPath, " -> ");
          if ((NULL != pcArrow) && ((size_t)(pcArrow - pcPath) < uPLen))
          {
            pcPath = pcArrow + 4u;
            uPLen = (size_t)((pcCur + uLen) - pcPath);
          }
          while ((uPLen > 0u) && (('\r' == pcPath[uPLen - 1u]) || (' ' == pcPath[uPLen - 1u])))
          {
            uPLen--;
          }
          if ((uPLen >= 2u) && ('"' == pcPath[0]) && ('"' == pcPath[uPLen - 1u]))
          {
            pcPath++;
            uPLen -= 2u;
          }
          if (uPLen > 0u)
          {
            dao_sb_st stRel;
            dao_sb_st stRelClean;
            dao_sb_init(&stRel);
            dao_sb_init(&stRelClean);
            (void)dao_sb_append_n(&stRel, pcPath, uPLen);
            if (NULL != stRel.pcData)
            {
              dao_path_norm_slashes(stRel.pcData);
              (void)dao_sb_append(&stRelClean, stRel.pcData);
              while ((stRelClean.uLen > 1u) && ('/' == stRelClean.pcData[stRelClean.uLen - 1u]))
              {
                stRelClean.pcData[--stRelClean.uLen] = '\0';
              }
            }
            if ((NULL != stRel.pcData) && (NULL != stRelClean.pcData) &&
                (DM_FALSE == dao__git_is_ignored_noise_path(stRel.pcData)))
            {
              bool_t bSkipCrlf = DM_FALSE;
              if ((' ' == cX) && ('M' == cY))
              {
                if (DM_FALSE == bRealDiffQueried)
                {
                  bRealDiffQueried = DM_TRUE;
                  bRealDiffOk = dao__git_collect_real_unstaged_diff(pstOut->stTopLevel.pcData,
                                                                    &stRealDiff);
                }
                if ((DM_TRUE == bRealDiffOk) &&
                    (DM_FALSE == dao_sv_contains(&stRealDiff, stRelClean.pcData)))
                {
                  bSkipCrlf = DM_TRUE;
                }
              }
              if (DM_FALSE == bSkipCrlf)
              {
                bool_t bStaged = ((' ' != cX) && ('?' != cX)) ? DM_TRUE : DM_FALSE;
                char acIdxPart[96];
                char acWtPart[80];
                char acVal[256];
                dao_sb_st stAbs;

                if (('U' == cX) || ('U' == cY) || (('A' == cX) && ('A' == cY)) ||
                    (('D' == cX) && ('D' == cY)))
                {
                  dao__git_set_fail(pstOut, "MERGE_CONFLICT", stRel.pcData);
                  dao_sb_free(&stRelClean);
                  dao_sb_free(&stRel);
                  bOk = DM_FALSE;
                  break;
                }
                if ((uTotalFiles >= DAO_GIT_DIRTY_HASH_MAX_FILES) ||
                    (pstOut->stHashes.uLen >= DAO_GIT_DIRTY_HASH_MAX_FILES))
                {
                  dao__git_set_fail(pstOut, "MAX_FILES_EXCEEDED", stRel.pcData);
                  dao_sb_free(&stRelClean);
                  dao_sb_free(&stRel);
                  bOk = DM_FALSE;
                  break;
                }
                if (NULL != dao_kv_get(&pstOut->stHashes, stRelClean.pcData))
                {
                  dao__git_set_fail(pstOut, "DUPLICATE_PATH", stRelClean.pcData);
                  dao_sb_free(&stRelClean);
                  dao_sb_free(&stRel);
                  bOk = DM_FALSE;
                  break;
                }
                (void)dao_sv_push(&pstOut->stFiles, stRelClean.pcData);
                uTotalFiles++;
                acIdxPart[0] = '\0';
                acWtPart[0] = '\0';
                acVal[0] = '\0';

                dao_sb_init(&stAbs);
                (void)dao_plat_path_join(&stAbs, pstOut->stTopLevel.pcData, stRelClean.pcData);
                if ((NULL == stAbs.pcData) || (0u == stAbs.uLen))
                {
                  dao__git_set_fail(pstOut, "FILE_HASH_FAILED", stRel.pcData);
                  dao_sb_free(&stAbs);
                  dao_sb_free(&stRelClean);
                  dao_sb_free(&stRel);
                  bOk = DM_FALSE;
                  break;
                }
                /* 守卫 ①: is_symlink 严格先于 is_dir（stRelClean 已剥离末尾 '/' 防跟随软链） */
                if (DM_TRUE == dao_plat_path_is_symlink(stAbs.pcData))
                {
                  dao__git_set_fail(pstOut, "SYMLINK_PATH", stRel.pcData);
                  dao_sb_free(&stAbs);
                  dao_sb_free(&stRelClean);
                  dao_sb_free(&stRel);
                  bOk = DM_FALSE;
                  break;
                }
                /* 守卫 ②: 目录路径剥离 '/' 后查 ls-files --stage，仅精确 160000 进子仓核验 */
                if (DM_TRUE == dao_plat_path_is_dir(stAbs.pcData))
                {
                  char acIdxOid[65];
                  if (DM_FALSE ==
                      dao__git_query_gitlink_oid(pstOut->stTopLevel.pcData, stRelClean.pcData,
                                                 acIdxOid))
                  {
                    dao__git_set_fail(pstOut, "UNTRACKED_DIR_OR_SUBREPO", stRel.pcData);
                    dao_sb_free(&stAbs);
                    dao_sb_free(&stRelClean);
                    dao_sb_free(&stRel);
                    bOk = DM_FALSE;
                    break;
                  }
                  if (DM_FALSE == dao__git_hash_gitlink_state(stAbs.pcData, stRelClean.pcData, cX,
                                                              cY, acIdxOid, &uTotalFiles, acVal,
                                                              pstOut))
                  {
                    dao_sb_free(&stAbs);
                    dao_sb_free(&stRelClean);
                    dao_sb_free(&stRel);
                    bOk = DM_FALSE;
                    break;
                  }
                  dao_sb_free(&stAbs);
                }
                else
                {
                  if (DM_TRUE == bStaged)
                  {
                    if (DM_FALSE == dao__git_query_index_binding(pstOut->stTopLevel.pcData,
                                                                 stRelClean.pcData, cX, acIdxPart))
                    {
                      dao__git_set_fail(pstOut, "INDEX_BINDING_FAILED", stRelClean.pcData);
                      dao_sb_free(&stAbs);
                      dao_sb_free(&stRelClean);
                      dao_sb_free(&stRel);
                      bOk = DM_FALSE;
                      break;
                    }
                  }
                  if (DM_FALSE == dao_plat_path_exists(stAbs.pcData))
                  {
                    (void)snprintf(acWtPart, sizeof(acWtPart), "DELETED");
                  }
                  else
                  {
                    uint64 u64Sz = 0u;
                    uint8 auDigest[DM_SHA256_DIGEST_SIZE];
                    char acHex65[DM_SHA256_HEX_SIZE];
                    if ((DM_FALSE == dao_plat_path_is_file(stAbs.pcData)) ||
                        (DM_FALSE == dao_plat_file_mtime_size(stAbs.pcData, NULL, &u64Sz)))
                    {
                      dao__git_set_fail(pstOut, "FILE_HASH_FAILED", stRelClean.pcData);
                      dao_sb_free(&stAbs);
                      dao_sb_free(&stRelClean);
                      dao_sb_free(&stRel);
                      bOk = DM_FALSE;
                      break;
                    }
                    if (u64Sz > DAO_GIT_DIRTY_HASH_MAX_FILE_BYTES)
                    {
                      dao__git_set_fail(pstOut, "FILE_TOO_LARGE", stRelClean.pcData);
                      dao_sb_free(&stAbs);
                      dao_sb_free(&stRelClean);
                      dao_sb_free(&stRel);
                      bOk = DM_FALSE;
                      break;
                    }
                    if ((DM_OK != dm_sha256_file(stAbs.pcData, auDigest)) ||
                        (DM_OK != dm_sha256_to_hex(auDigest, acHex65, sizeof(acHex65))))
                    {
                      dao__git_set_fail(pstOut, "FILE_HASH_FAILED", stRelClean.pcData);
                      dao_sb_free(&stAbs);
                      dao_sb_free(&stRelClean);
                      dao_sb_free(&stRel);
                      bOk = DM_FALSE;
                      break;
                    }
                    (void)snprintf(acWtPart, sizeof(acWtPart), "%s", acHex65);
                  }
                  dao_sb_free(&stAbs);
                  if (DM_TRUE == bStaged)
                  {
                    (void)snprintf(acVal, sizeof(acVal), "%c%c:%s:%s", cX, cY, acIdxPart, acWtPart);
                  }
                  else
                  {
                    (void)snprintf(acVal, sizeof(acVal), "%c%c:%s", cX, cY, acWtPart);
                  }
                }
                if (DAO_ERR_OK != dao_kv_set(&pstOut->stHashes, stRelClean.pcData, acVal))
                {
                  dao__git_set_fail(pstOut, "FILE_HASH_FAILED", stRelClean.pcData);
                  dao_sb_free(&stRelClean);
                  dao_sb_free(&stRel);
                  bOk = DM_FALSE;
                  break;
                }
              }
            }
            dao_sb_free(&stRelClean);
            dao_sb_free(&stRel);
          }
        }
        if (NULL == pcNl)
        {
          break;
        }
        pcCur = pcNl + 1u;
      }
    }
  }
  else
  {
    dao__git_set_fail(pstOut, "STATUS_FAILED", "");
  }
  dao_spawn_res_free(&stRes);
  dao_sv_free(&stRealDiff);
  dao_sb_free(&stFallbackCwd);

  if (DM_FALSE == bOk)
  {
    char acSavedReason[64];
    char acSavedPath[256];
    (void)snprintf(acSavedReason, sizeof(acSavedReason), "%s", pstOut->acFailReason);
    (void)snprintf(acSavedPath, sizeof(acSavedPath), "%s", pstOut->acFailPath);
    dao_git_dirty_snap_free(pstOut);
    dao_git_dirty_snap_init(pstOut);
    dao__git_set_fail(pstOut, ('\0' != acSavedReason[0]) ? acSavedReason : "STATUS_FAILED",
                      acSavedPath);
    return DM_FALSE;
  }
  dao_kv_sort_by_key(&pstOut->stHashes);
  pstOut->bProbed = DM_TRUE;
  return DM_TRUE;
}

static void dao__norm_slash_path(dm_in const char *pcIn, dm_io dao_sb_st *pstOut)
{
  size_t uIdx = 0u;

  dao_sb_init(pstOut);
  if (NULL == pcIn)
  {
    return;
  }
  while (('.' == pcIn[0]) && (('/' == pcIn[1]) || ('\\' == pcIn[1])))
  {
    pcIn += 2;
  }
  for (uIdx = 0u; '\0' != pcIn[uIdx]; uIdx++)
  {
    char cCh = ('\\' == pcIn[uIdx]) ? '/' : pcIn[uIdx];
    (void)dao_sb_append_ch(pstOut, cCh);
  }
  while ((pstOut->uLen > 1u) && ('/' == pstOut->pcData[pstOut->uLen - 1u]))
  {
    pstOut->pcData[--pstOut->uLen] = '\0';
  }
  return;
}

static bool_t dao__path_is_abs(dm_in const char *pcNorm)
{
  if ((NULL == pcNorm) || ('\0' == pcNorm[0]))
  {
    return DM_FALSE;
  }
  if ('/' == pcNorm[0])
  {
    return DM_TRUE;
  }
  if ((('\0' != pcNorm[1]) && (':' == pcNorm[1])) &&
      ((('A' <= pcNorm[0]) && ('Z' >= pcNorm[0])) || (('a' <= pcNorm[0]) && ('z' >= pcNorm[0]))))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__any_output_in_repo(dm_in const dao_task_st *pstTask,
                                      dm_in const char *pcTopLevel)
{
  dao_sb_st stTop;
  size_t uIdx = 0u;
  bool_t bInRepo = DM_FALSE;

  if ((NULL == pstTask) || (0u == pstTask->stFinish.uOutputsLen))
  {
    return DM_FALSE;
  }
  if ((NULL == pcTopLevel) || ('\0' == pcTopLevel[0]))
  {
    return DM_TRUE;
  }
  dao__norm_slash_path(pcTopLevel, &stTop);
  for (uIdx = 0u; uIdx < pstTask->stFinish.uOutputsLen; uIdx++)
  {
    const char *pcOut = pstTask->stFinish.pstOutputs[uIdx].pcPath;
    dao_sb_st stNorm;
    if ((NULL == pcOut) || ('\0' == pcOut[0]))
    {
      continue;
    }
    dao__norm_slash_path(pcOut, &stNorm);
    if (DM_FALSE == dao__path_is_abs(stNorm.pcData))
    {
      bInRepo = DM_TRUE;
    }
    else if ((stNorm.uLen > stTop.uLen) &&
             (0 == strncmp(stNorm.pcData, stTop.pcData, stTop.uLen)) &&
             ('/' == stNorm.pcData[stTop.uLen]))
    {
      bInRepo = DM_TRUE;
    }
    dao_sb_free(&stNorm);
    if (DM_TRUE == bInRepo)
    {
      break;
    }
  }
  dao_sb_free(&stTop);
  return bInRepo;
}

static bool_t dao__path_matches_any_output(dm_in const dao_task_st *pstTask,
                                           dm_in const char *pcGitFile,
                                           dm_in const char *pcTopLevel)
{
  dao_sb_st stGit;
  dao_sb_st stTop;
  size_t uIdx = 0u;
  bool_t bMatched = DM_FALSE;

  dao__norm_slash_path(pcGitFile, &stGit);
  dao__norm_slash_path((NULL != pcTopLevel) ? pcTopLevel : "", &stTop);
  for (uIdx = 0u; uIdx < pstTask->stFinish.uOutputsLen; uIdx++)
  {
    const char *pcOut = pstTask->stFinish.pstOutputs[uIdx].pcPath;
    dao_sb_st stOut;
    if (NULL == pcOut)
    {
      continue;
    }
    dao__norm_slash_path(pcOut, &stOut);
    if (0 == strcmp(stOut.pcData, stGit.pcData))
    {
      bMatched = DM_TRUE;
    }
    else if ((stTop.uLen > 0u) && (stOut.uLen > stTop.uLen) &&
             (0 == strncmp(stOut.pcData, stTop.pcData, stTop.uLen)) &&
             ('/' == stOut.pcData[stTop.uLen]) &&
             (0 == strcmp(stOut.pcData + stTop.uLen + 1u, stGit.pcData)))
    {
      bMatched = DM_TRUE;
    }
    else if ((stOut.uLen > stGit.uLen) &&
             (0 == strcmp(stOut.pcData + (stOut.uLen - stGit.uLen), stGit.pcData)) &&
             ('/' == stOut.pcData[stOut.uLen - stGit.uLen - 1u]))
    {
      bMatched = DM_TRUE;
    }
    dao_sb_free(&stOut);
    if (DM_TRUE == bMatched)
    {
      break;
    }
  }
  dao_sb_free(&stTop);
  dao_sb_free(&stGit);
  return bMatched;
}

static void dao__load_recent_viewed_cards(dm_in const dao_call_ctx_st *pstC,
                                          dm_in const dao_task_st *pstTask,
                                          dm_io dao_sv_st *pstOutCards)
{
  const char *pcActorName = NULL;
  int64 i64Now = 0;

  if ((NULL == pstC) || (NULL == pstTask) || (NULL == pstOutCards))
  {
    return;
  }
  pcActorName = pstTask->stActor.pcName;
  if ((NULL != pcActorName) && ('\0' != pcActorName[0]) && (NULL != pstC->pstStore))
  {
    dao_event_list_st stEvs;
    dao_load_report_st stRep;
    dao_error_st stIgn;
    size_t uIdx = 0u;

    i64Now = dao_plat_now_ms();
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK == dao_records_load(pstC->pstStore, &stEvs, &stRep, &stIgn))
    {
      for (uIdx = 0u; uIdx < stEvs.uLen; uIdx++)
      {
        const dao_event_st *pstEv = &stEvs.pstItems[uIdx];
        const char *pcCard = NULL;
        int64 i64Age = 0;
        if ((NULL == pstEv->pcKind) || (0 != strcmp(pstEv->pcKind, "viewed")) ||
            (NULL == pstEv->pstData) || (NULL == pstEv->stActor.pcName) ||
            (0 != strcmp(pstEv->stActor.pcName, pcActorName)))
        {
          continue;
        }
        i64Age = i64Now - pstEv->i64Ts;
        if ((i64Age < -60000LL) || (i64Age > 86400LL * 1000LL))
        {
          continue;
        }
        pcCard = dao_st_jstr(pstEv->pstData, "card");
        if ((NULL != pcCard) && ('\0' != pcCard[0]) &&
            (DM_FALSE == dao_sv_contains(pstOutCards, pcCard)))
        {
          (void)dao_sv_push(pstOutCards, pcCard);
        }
      }
      dao_event_list_free(&stEvs);
      dao_load_report_free(&stRep);
    }
  }
  if (('\0' != pstTask->stUsage.acSessionId[0]) && (NULL != pstC->pstState))
  {
    size_t uT = 0u;
    for (uT = 0u; uT < pstC->pstState->uTasksLen; uT++)
    {
      const dao_task_st *pstOther = &pstC->pstState->pstTasks[uT];
      size_t uV = 0u;
      if (0 != strcmp(pstOther->stUsage.acSessionId, pstTask->stUsage.acSessionId))
      {
        continue;
      }
      for (uV = 0u; uV < pstOther->stViewedCards.uLen; uV++)
      {
        const char *pcCard = pstOther->stViewedCards.ppcItems[uV];
        if ((NULL != pcCard) && (DM_FALSE == dao_sv_contains(pstOutCards, pcCard)))
        {
          (void)dao_sv_push(pstOutCards, pcCard);
        }
      }
    }
  }
  return;
}

static bool_t dao__card_checklist_all_ticked(dm_in const dao_task_st *pstTask,
                                             dm_in const dao_card_st *pstCard)
{
  size_t uReal = dao_sess_card_real_items(pstCard);
  size_t uIdx = 0u;

  if ((0u == uReal) || (DM_FALSE == pstTask->bHasBackfill))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstTask->stBackfill.uChecklistLen; uIdx++)
  {
    const dao_card_marks_st *pstM = &pstTask->stBackfill.pstChecklist[uIdx];
    if ((NULL != pstM->pcCardId) && (0 == strcmp(pstM->pcCardId, pstCard->pcId)))
    {
      return (pstM->uLen >= uReal) ? DM_TRUE : DM_FALSE;
    }
  }
  return DM_FALSE;
}

void dao_probe_load_chain_fixed_map(dm_in const dao_record_store_st *pstStore,
                                    dm_in const char *pcTaskId, dm_io dao_kvlist_st *pstOutMap)
{
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_error_st stIgn;
  size_t uIdx = 0u;

  if ((NULL == pstStore) || (NULL == pcTaskId) || ('\0' == pcTaskId[0]))
  {
    return;
  }
  dao_err_clear(&stIgn);
  if (DAO_ERR_OK != dao_records_load(pstStore, &stEvs, &stRep, &stIgn))
  {
    return;
  }
  for (uIdx = 0u; uIdx < stEvs.uLen; uIdx++)
  {
    const dao_event_st *pstEv = &stEvs.pstItems[uIdx];
    if ((NULL == pstEv->pcTask) || (0 != strcmp(pstEv->pcTask, pcTaskId)) ||
        (NULL == pstEv->pcKind) || (NULL == pstEv->pstData))
    {
      continue;
    }
    if (0 == strcmp(pstEv->pcKind, "selected"))
    {
      const char *pcCard = dao_st_jstr(pstEv->pstData, "card");
      if ((NULL != pcCard) && ('\0' != pcCard[0]))
      {
        bool_t bViaChainFixed = dao_st_jbool(pstEv->pstData, "via_chain_fixed", DM_FALSE);
        (void)dao_kv_set(pstOutMap, pcCard, (DM_TRUE == bViaChainFixed) ? "1" : "0");
      }
    }
  }
  dao_event_list_free(&stEvs);
  dao_load_report_free(&stRep);
  return;
}

void dao_probe_reconcile_finish(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask,
                                dm_in const dao_json_st *pstArgs,
                                dm_in const dao_finish_gates_st *pstGates,
                                dm_io dao_json_st *pstOutObj)
{
  dao_sv_st stChosen;
  dao_sv_st stReqGates;
  dao_sv_st stEvidGates;
  dao_sv_st stWaivGates;
  dao_sv_st stGitFiles;
  dao_sv_st stDisc;
  dao_json_st *pstOutVer = dao_json_new_arr();
  dao_json_st *pstSnap = dao_json_new_obj();
  dao_probe_res_st stProbe;
  dao_probe_locate_req_st stLocReq;
  bool_t bProbed = DM_FALSE;
  bool_t bGitProbed = DM_FALSE;
  bool_t bFinishExplicitCwd = DM_FALSE;
  dao_git_dirty_snap_st stEndGit;
  char acModel[64];
  const char *pcRole = NULL;
  const char *pcWorkCwd = dao_arg_opt_str(pstArgs, "work_cwd");
  uint32 u32Comp = 0u;
  uint64 u64Cur = 0u;
  uint64 u64Peak = 0u;
  dao_ctx_zone_et eZone = DAO_ZONE_GREEN;
  size_t uIdx = 0u;
  dao_error_st stIgn;

  dao_git_dirty_snap_init(&stEndGit);
  bFinishExplicitCwd = ((NULL != pcWorkCwd) && ('\0' != pcWorkCwd[0])) ? DM_TRUE : DM_FALSE;
  if ((NULL == pstC) || (NULL == pstTask) || (NULL == pstOutObj))
  {
    dao_git_dirty_snap_free(&stEndGit);
    dao_json_free(pstOutVer);
    dao_json_free(pstSnap);
    return;
  }
  dao_sv_init(&stChosen);
  dao_sv_init(&stReqGates);
  dao_sv_init(&stEvidGates);
  dao_sv_init(&stWaivGates);
  dao_sv_init(&stGitFiles);
  dao_sv_init(&stDisc);
  memset(&stLocReq, 0, sizeof(stLocReq));
  stLocReq.pcExplicit = dao_arg_opt_str(pstArgs, "transcript");
  stLocReq.pcConversationId = dao_arg_opt_str(pstArgs, "conversation_id");
  stLocReq.pcHost = dao_arg_opt_str(pstArgs, "host");
  stLocReq.pcCwd = pcWorkCwd;

  bProbed = dao_probe_run_ex(&stLocReq, &pstC->pstCfg->stCtxHealth, pstC->pcRoot, &stProbe, NULL);

  u32Comp = pstTask->stUsage.u32CompactCount;
  u64Cur = pstTask->stUsage.u64CurrentContext;
  u64Peak = pstTask->stUsage.u64PeakContext;
  if (DM_TRUE == bProbed)
  {
    if (stProbe.u32Compacts > u32Comp)
    {
      u32Comp = stProbe.u32Compacts;
    }
    u64Cur = stProbe.u64CurrentContext;
    if (stProbe.u64PeakContext > u64Peak)
    {
      u64Peak = stProbe.u64PeakContext;
    }
  }
  eZone = dao_probe_eval_zone(u32Comp, u64Peak, &pstC->pstCfg->stCtxHealth);
  dao_probe_resolve_model(pstArgs, pstTask, (DM_TRUE == bProbed) ? &stProbe : NULL, acModel);
  pcRole = ((NULL != pstTask->pcPost) && ('\0' != pstTask->pcPost[0]))
               ? pstTask->pcPost
               : dao_role_zh(pstC->pstActor->eRole);

  (void)dao_state_task_chosen_cards(pstTask, &stChosen);

  /* 收集门禁集合 */
  for (uIdx = 0u; uIdx < stChosen.uLen; uIdx++)
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stChosen.ppcItems[uIdx]);
    size_t uG = 0u;
    if (NULL == pstCard)
    {
      continue;
    }
    for (uG = 0u; uG < pstCard->stGates.uLen; uG++)
    {
      if (DM_FALSE == dao_sv_contains(&stReqGates, pstCard->stGates.ppcItems[uG]))
      {
        (void)dao_sv_push(&stReqGates, pstCard->stGates.ppcItems[uG]);
      }
    }
  }
  if (NULL != pstGates)
  {
    for (uIdx = 0u; uIdx < pstGates->stEvidence.uLen; uIdx++)
    {
      (void)dao_sv_push(&stEvidGates, pstGates->stEvidence.pstItems[uIdx].pcKey);
    }
    for (uIdx = 0u; uIdx < pstGates->stWaive.uLen; uIdx++)
    {
      (void)dao_sv_push(&stWaivGates, pstGates->stWaive.pstItems[uIdx].pcKey);
    }
  }
  if (DM_TRUE == pstTask->bHasBackfill)
  {
    for (uIdx = 0u; uIdx < pstTask->stBackfill.stGateEvidence.uLen; uIdx++)
    {
      const char *pcK = pstTask->stBackfill.stGateEvidence.pstItems[uIdx].pcKey;
      if (DM_FALSE == dao_sv_contains(&stEvidGates, pcK))
      {
        (void)dao_sv_push(&stEvidGates, pcK);
      }
    }
    for (uIdx = 0u; uIdx < pstTask->stBackfill.stGateWaive.uLen; uIdx++)
    {
      const char *pcK = pstTask->stBackfill.stGateWaive.pstItems[uIdx].pcKey;
      if (DM_FALSE == dao_sv_contains(&stWaivGates, pcK))
      {
        (void)dao_sv_push(&stWaivGates, pcK);
      }
    }
  }

  /* 比对 1：未看先选（排除自动带入、复用链、阴类固定链，以及服务端 24h 同岗位/同会话真实 viewed 历史） */
  {
    dao_kvlist_st stChainFixedMap;
    dao_sv_st stRecentViewed;
    bool_t bLoadedChainFixed = DM_FALSE;
    bool_t bLoadedRecentViewed = DM_FALSE;

    dao_kv_init(&stChainFixedMap);
    dao_sv_init(&stRecentViewed);
    for (uIdx = 0u; uIdx < pstTask->uStepsLen; uIdx++)
    {
      const dao_step_st *pstS = &pstTask->pstSteps[uIdx];
      if ((DAO_STEP_SELECTED == pstS->eHow) && (NULL != pstS->pcCard) && (NULL == pstS->pcAutoBy) &&
          (NULL == pstS->pcReusedFrom) &&
          (DM_FALSE == dao_sv_contains(&pstTask->stViewedCards, pstS->pcCard)))
      {
        const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
        bool_t bExemptFixedChain = DM_FALSE;
        bool_t bViewedRecently = DM_FALSE;
        if (DM_FALSE == bLoadedRecentViewed)
        {
          dao__load_recent_viewed_cards(pstC, pstTask, &stRecentViewed);
          bLoadedRecentViewed = DM_TRUE;
        }
        if (DM_TRUE == dao_sv_contains(&stRecentViewed, pstS->pcCard))
        {
          bViewedRecently = DM_TRUE;
        }
        if ((DM_FALSE == bViewedRecently) && (NULL != pstCard) && (DAO_MODE_FIXED == pstCard->eMode))
        {
          const char *pcFlag = NULL;
          if ((DM_FALSE == bLoadedChainFixed) && (NULL != pstC->pstStore))
          {
            dao_probe_load_chain_fixed_map(pstC->pstStore, pstTask->pcId, &stChainFixedMap);
            bLoadedChainFixed = DM_TRUE;
          }
          pcFlag = dao_kv_get(&stChainFixedMap, pstS->pcCard);
          if ((NULL != pcFlag) && (0 == strcmp(pcFlag, "1")))
          {
            bExemptFixedChain = DM_TRUE;
          }
        }
        if ((DM_FALSE == bViewedRecently) && (DM_FALSE == bExemptFixedChain))
        {
          dao_sb_st stMsg;
          dao_sb_init(&stMsg);
          (void)dao_sb_appendf(&stMsg, "SELECTED_WITHOUT_VIEW:%s", pstS->pcCard);
          (void)dao_sv_push(&stDisc, stMsg.pcData);
          dao_sb_free(&stMsg);
        }
      }
    }
    dao_sv_free(&stRecentViewed);
    dao_kv_free(&stChainFixedMap);
  }

  /* 比对 2：自报产出文件存在性与可选 git_diff 越界比对 */
  for (uIdx = 0u; uIdx < pstTask->stFinish.uOutputsLen; uIdx++)
  {
    const dao_file_ref_st *pstRef = &pstTask->stFinish.pstOutputs[uIdx];
    dao_sb_st stAbs;
    bool_t bEx = DM_FALSE;
    dao_json_st *pstRow = dao_json_new_obj();

    dao_sb_init(&stAbs);
    if (NULL != pstRef->pcPath)
    {
      (void)dao_cctx_resolve(pstC, pstRef->pcPath, &stAbs);
      bEx = (stAbs.uLen > 0u) ? dao_plat_path_is_file(stAbs.pcData) : DM_FALSE;
    }
    dao_jset_opt_str(pstRow, "path", pstRef->pcPath);
    dao_jset_opt_str(pstRow, "sha", pstRef->pcSha);
    dao_jset_bool(pstRow, "exists", bEx);
    (void)dao_json_arr_push(pstOutVer, pstRow);
    if ((DM_FALSE == bEx) && (NULL != pstRef->pcPath))
    {
      dao_sb_st stMsg;
      dao_sb_init(&stMsg);
      (void)dao_sb_appendf(&stMsg, "OUTPUT_MISSING:%s", pstRef->pcPath);
      (void)dao_sv_push(&stDisc, stMsg.pcData);
      dao_sb_free(&stMsg);
    }
    dao_sb_free(&stAbs);
  }
  {
    dao_sb_st stGitTop;
    dao_sb_init(&stGitTop);
    if (DM_TRUE == dao_probe_collect_git_dirty_hashes(pcWorkCwd, &stEndGit))
    {
      size_t uFi = 0u;
      bGitProbed = DM_TRUE;
      if (NULL != stEndGit.stTopLevel.pcData)
      {
        (void)dao_sb_append(&stGitTop, stEndGit.stTopLevel.pcData);
      }
      for (uFi = 0u; uFi < stEndGit.stFiles.uLen; uFi++)
      {
        (void)dao_sv_push(&stGitFiles, stEndGit.stFiles.ppcItems[uFi]);
      }
    }
    else
    {
      bGitProbed = dao__collect_git_diff_files(pcWorkCwd, &stGitFiles, &stGitTop);
    }
    if ((NULL != pcWorkCwd) && ('\0' != pcWorkCwd[0]) && (DM_TRUE == bGitProbed) &&
        (stGitFiles.uLen > 0u) && (pstTask->stFinish.uOutputsLen > 0u) &&
        (DM_TRUE == dao__any_output_in_repo(pstTask, stGitTop.pcData)))
    {
      size_t uExtra = 0u;
      for (uIdx = 0u; (uIdx < stGitFiles.uLen) && (uExtra < 5u); uIdx++)
      {
        if (DM_FALSE ==
            dao__path_matches_any_output(pstTask, stGitFiles.ppcItems[uIdx], stGitTop.pcData))
        {
          dao_sb_st stMsg;
          dao_sb_init(&stMsg);
          (void)dao_sb_appendf(&stMsg, "OUTPUT_DIFF_MISMATCH:%s", stGitFiles.ppcItems[uIdx]);
          (void)dao_sv_push(&stDisc, stMsg.pcData);
          dao_sb_free(&stMsg);
          uExtra++;
        }
      }
    }
    dao_sb_free(&stGitTop);
  }

  /* 比对 3：清单 100% 勾选但卡片门禁被跳过或缺少真实证据 */
  for (uIdx = 0u; uIdx < stChosen.uLen; uIdx++)
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stChosen.ppcItems[uIdx]);
    size_t uG = 0u;
    if ((NULL == pstCard) || (0u == pstCard->stGates.uLen) ||
        (DM_FALSE == dao__card_checklist_all_ticked(pstTask, pstCard)))
    {
      continue;
    }
    for (uG = 0u; uG < pstCard->stGates.uLen; uG++)
    {
      const char *pcGate = pstCard->stGates.ppcItems[uG];
      if ((DM_TRUE == dao_sv_contains(&stWaivGates, pcGate)) ||
          (DM_FALSE == dao_sv_contains(&stEvidGates, pcGate)))
      {
        dao_sb_st stMsg;
        dao_sb_init(&stMsg);
        (void)dao_sb_appendf(&stMsg, "CHECKLIST_VS_GATE_CONFLICT:%s:%s", pstCard->pcId, pcGate);
        (void)dao_sv_push(&stDisc, stMsg.pcData);
        dao_sb_free(&stMsg);
      }
    }
  }

  /* 比对 4：自报达到+满分 5，但退出码非 0 */
  {
    double dExit = 0.0;
    if ((DM_TRUE == pstTask->bHasBackfill) && (5u == pstTask->stBackfill.u8Effect) &&
        (NULL != pstTask->stBackfill.pcAchieved) &&
        (0 == strcmp(pstTask->stBackfill.pcAchieved, "\xe8\xbe\xbe\xe5\x88\xb0")) &&
        (DM_TRUE == dao_arg_f64(pstArgs, "exit_code", &dExit)) && (0 != (int)dExit))
    {
      (void)dao_sv_push(&stDisc, "CLAIMED_SUCCESS_NONZERO_EXIT");
    }
  }

  /* 比对 5：自报水位与探针真实值偏差超过 20% */
  if (DM_TRUE == bProbed)
  {
    double dClaimComp = 0.0;
    double dClaimPeak = 0.0;
    bool_t bMis = DM_FALSE;
    if (DM_TRUE == dao_arg_f64(pstArgs, "claimed_compact_count", &dClaimComp))
    {
      uint32 u32C = (dClaimComp >= 0.0) ? (uint32)dClaimComp : 0u;
      uint32 u32Diff = (u32C > stProbe.u32Compacts) ? (u32C - stProbe.u32Compacts)
                                                    : (stProbe.u32Compacts - u32C);
      if ((u32Diff > 0u) && ((double)u32Diff > 0.2 * (double)((stProbe.u32Compacts > 0u)
                                                                  ? stProbe.u32Compacts
                                                                  : 1u)))
      {
        bMis = DM_TRUE;
      }
    }
    if (DM_TRUE == dao_arg_f64(pstArgs, "claimed_peak_context", &dClaimPeak))
    {
      uint64 u64P = (dClaimPeak >= 0.0) ? (uint64)dClaimPeak : 0u;
      uint64 u64Diff = (u64P > stProbe.u64PeakContext) ? (u64P - stProbe.u64PeakContext)
                                                       : (stProbe.u64PeakContext - u64P);
      if ((stProbe.u64PeakContext > 0u) && ((u64Diff * 5u) > stProbe.u64PeakContext))
      {
        bMis = DM_TRUE;
      }
    }
    if (DM_TRUE == bMis)
    {
      (void)dao_sv_push(&stDisc, "USAGE_SELF_REPORT_MISMATCH");
    }
  }

  dao_jset_str(pstSnap, "task", pstTask->pcId);
  dao_jset_str(pstSnap, "model", ('\0' != acModel[0]) ? acModel : "unknown");
  dao_jset_str(pstSnap, "role", pcRole);
  dao_jset_sv(pstSnap, "cards_viewed", &pstTask->stViewedCards);
  dao_jset_sv(pstSnap, "cards_selected", &stChosen);
  dao_jset_sv(pstSnap, "gates_required", &stReqGates);
  dao_jset_sv(pstSnap, "gates_evidenced", &stEvidGates);
  dao_jset_sv(pstSnap, "gates_waived", &stWaivGates);
  (void)dao_json_obj_set(pstSnap, "outputs_verified", pstOutVer);
  dao_jset_bool(pstSnap, "git_diff_probed", bGitProbed);
  dao_jset_sv(pstSnap, "git_diff_files", &stGitFiles);
  dao_jset_bool(pstSnap, "git_dirty_hashes_probed", stEndGit.bProbed);
  dao_jset_bool(pstSnap, "git_explicit_cwd", bFinishExplicitCwd);
  if (DM_TRUE == stEndGit.bProbed)
  {
    dao_jset_str(pstSnap, "git_toplevel",
                 (NULL != stEndGit.stTopLevel.pcData) ? stEndGit.stTopLevel.pcData : "");
    dao_jset_str(pstSnap, "git_head",
                 (NULL != stEndGit.stHead.pcData) ? stEndGit.stHead.pcData : "");
    dao_jset_kv(pstSnap, "git_dirty_hashes", &stEndGit.stHashes);
  }
  else if ('\0' != stEndGit.acFailReason[0])
  {
    dao_jset_str(pstSnap, "git_dirty_probe_error", stEndGit.acFailReason);
    if ('\0' != stEndGit.acFailPath[0])
    {
      dao_jset_str(pstSnap, "git_dirty_probe_path", stEndGit.acFailPath);
    }
  }
  dao_jset_int(pstSnap, "compact_count", (int64)u32Comp);
  dao_jset_int(pstSnap, "current_context", (int64)u64Cur);
  dao_jset_int(pstSnap, "peak_context", (int64)u64Peak);
  dao_jset_str(pstSnap, "zone", dao_probe_zone_str(eZone));
  dao_jset_str(pstSnap, "scale",
               ((NULL != pstTask->pcScale) && ('\0' != pstTask->pcScale[0])) ? pstTask->pcScale
                                                                             : "medium");
  dao_jset_bool(pstSnap, "scale_downgrade", pstTask->bScaleDowngrade);
  if (DM_TRUE == pstTask->bScaleDowngrade)
  {
    dao_jset_opt_str(pstSnap, "scale_downgrade_from", pstTask->pcScaleDowngradeFrom);
    dao_jset_opt_str(pstSnap, "scale_override_ref", pstTask->pcScaleOverrideRef);
  }
  dao_jset_str(pstSnap, "claim_vs_actual", (0u == stDisc.uLen) ? "MATCH" : "MISMATCH");
  dao_jset_sv(pstSnap, "discrepancies", &stDisc);
  if (NULL != pstGates)
  {
    if ('\0' != pstGates->acCoverage[0])
    {
      dao_jset_str(pstSnap, "coverage", pstGates->acCoverage);
    }
    if ('\0' != pstGates->acTier[0])
    {
      dao_jset_str(pstSnap, "tier", pstGates->acTier);
    }
    if ('\0' != pstGates->acDoubles[0])
    {
      dao_jset_str(pstSnap, "doubles", pstGates->acDoubles);
    }
  }

  dao_err_clear(&stIgn);
  if (DM_FALSE == pstC->bReadOnly)
  {
    (void)dao_cctx_emit(pstC, "trace_snapshot", pstTask->pcId, pstSnap, &stIgn);
  }
  dao_jset_str(pstOutObj, "claim_vs_actual", (0u == stDisc.uLen) ? "MATCH" : "MISMATCH");
  (void)dao_json_obj_set(pstOutObj, "trace_snapshot", pstSnap);

  dao_sv_free(&stChosen);
  dao_sv_free(&stReqGates);
  dao_sv_free(&stEvidGates);
  dao_sv_free(&stWaivGates);
  dao_sv_free(&stGitFiles);
  dao_sv_free(&stDisc);
  dao_git_dirty_snap_free(&stEndGit);
  return;
}
