/**
 ******************************************************************************
 * @file    dao_internal.h
 * @author  dao
 * @version 0.2.0
 * @brief   dao 内部跨模块私有声明（仅限 dao-c/src 与 test 内部使用）。
 ******************************************************************************
 */
#ifndef DAO_INTERNAL_H
#define DAO_INTERNAL_H

#include "dao.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* ==========================================================================
 * 带标签内存与字符串分配辅助（dao_util.c，配对 dm_free_tag 释放）
 * ========================================================================== */

void *dao_mem_alloc(dm_in size_t uSize, dm_in int iTag);
void *dao_mem_calloc(dm_in size_t uCount, dm_in size_t uSize, dm_in int iTag);
void *dao_mem_realloc(dm_io void *pvPtr, dm_in size_t uSize, dm_in int iTag);
void dao_mem_free(dm_io void *pvPtr);

char *dao_strndup_tag(dm_in const char *pcStr, dm_in size_t uLen, dm_in int iTag);
char *dao_strdup_tag(dm_in const char *pcStr, dm_in int iTag);
char *dao_strdup(dm_in const char *pcStr);
char *dao_strndup(dm_in const char *pcStr, dm_in size_t uLen);

/* ==========================================================================
 * 平台适配层内部辅助（dao_plat_dm.c，100% 走 DM v3.4.0）
 * ========================================================================== */

bool_t dao_plat_path_exists(dm_in const char *pcPath);
bool_t dao_plat_path_is_dir(dm_in const char *pcPath);
bool_t dao_plat_path_is_file(dm_in const char *pcPath);
bool_t dao_plat_path_is_symlink(dm_in const char *pcPath);
dao_err_code_et dao_plat_path_join(dm_out dao_sb_st *pstOut, dm_in const char *pcA,
                                   dm_in const char *pcB);
dao_err_code_et dao_plat_path_realpath(dm_in const char *pcPath, dm_out dao_sb_st *pstOut);
dao_err_code_et dao_plat_path_getcwd(dm_out dao_sb_st *pstOut);
dao_err_code_et dao_plat_hostname_upper(dm_out dao_sb_st *pstOut);
dao_err_code_et dao_plat_hostname_raw(dm_out dao_sb_st *pstOut);
dao_err_code_et dao_plat_collect_env_prefix(dm_in const char *pcPrefix,
                                            dm_io dao_kvlist_st *pstOut);
const char *dao_path_last_sep(dm_in const char *pcPath);
void dao_path_norm_slashes(dm_io char *pcStr);
int dao_plat_path_ncmp(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uLen);
int64 dao_plat_now_ms(void);
bool_t dao_plat_file_mtime_size(dm_in const char *pcPath, dm_out int64 *pi64MtimeMs,
                                dm_out uint64 *pu64Size);
void dao_plat_format_local_time(dm_in int64 i64TsMs, dm_out char *pcOut, dm_in size_t uOutSz);
void dao_plat_format_id_stamp(dm_in int64 i64TsMs, dm_out char *pcOut, dm_in size_t uOutSz);
int dao_plat_remove_file(dm_in const char *pcPath);
int dao_plat_rename_file(dm_in const char *pcOld, dm_in const char *pcNew);
dao_err_code_et dao_plat_write_temp_file(dm_in const char *pcTargetPath, dm_in const char *pcData,
                                         dm_in size_t uLen, dm_out dao_sb_st *pstTmpPath);

/* ==========================================================================
 * 确定性隐私/路径/敏感词扫描器（dao_scan.c）
 * ========================================================================== */

bool_t dao_scan_card_hard_path(dm_in const char *pcLine, dm_out dao_sb_st *pstSnip);
const char *dao_scan_hard_path_rule(dm_in const char *pcLine, dm_out dao_sb_st *pstSnip);
const char *dao_scan_secret(dm_in const char *pcLine, dm_out dao_sb_st *pstSnip);
bool_t dao_scan_private_terms(dm_in const char *pcLine, dm_in const dao_sv_st *pstTerms,
                              dm_out dao_sb_st *pstSnip);

/* 从 yong/<flow>/qi/private/private_terms.toml 加载流级私密词表（文件缺失返回 DAO_ERR_OK） */
dao_err_code_et dao_scan_load_private_terms(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                            dm_io dao_sv_st *pstOutTerms);

/* 汇总仓库内所有流级 private_terms.toml 词条（供 oss-check 全仓扫描） */
dao_err_code_et dao_scan_load_all_private_terms(dm_in const char *pcRoot,
                                                dm_io dao_sv_st *pstOutTerms);

/* 按层单卡体积阈值解析与势卡去 Mermaid 正文统计（dao_check.c，供 main.c --prose-audit 复用） */
typedef struct dao_card_size_limits
{
  const char *pcKind;     /* "dao" / "fa" / "shu" / "qi" / "shi_flow" / "shi_pack" / "card" */
  size_t uWarnBytes;      /* 单卡总字节告警线 */
  size_t uSplitBytes;     /* 单卡总字节拆卡线 */
  size_t uProseWarnBytes; /* 仅 shi_flow 有效：剔除 mermaid 后纯正文告警线（其余为 0） */
} dao_card_size_limits_st;

void dao_check_card_size_limits(dm_in const dao_card_st *pstCard,
                                dm_in const dao_cfg_cards_st *pstRules,
                                dm_out dao_card_size_limits_st *pstOut);

size_t dao_check_prose_bytes_excl_mermaid(dm_in const dao_card_st *pstCard);

/* 关联防漏改 diff 路径解析复用与 .md 只读保真风险雷达（dao_couple.c + dao_diff_fidelity.c，DAO-066） */
void dao_couple_parse_diff_path(dm_in const char *pcRaw, dm_in size_t uRawLen,
                                dm_in char cPrefixChar, dm_out dao_sb_st *pstOut);

void dao_diff_fidelity_scan(dm_in const char *pcRepo, dm_in const dao_couple_opt_st *pstOpt,
                            dm_in bool_t bUsedStaged, dm_in const char *pcRawDiff,
                            dm_in size_t uRawDiffLen, dm_io dao_couple_report_st *pstRep);

/* 清洗设备名为 [A-Za-z0-9_-]（<= 32B，超长 FNV-1a 截断；dao_records.c，供 LAN Hub 复用） */
dao_err_code_et dao_records_sanitize_device_name(dm_in const char *pcRaw, dm_in size_t uRawLen,
                                                 dm_out dao_sb_st *pstOut);

/* ==========================================================================
 * 纯 DM v3.5.4 HTTP/1.1 客户端（src/core/dao_http_client.c，DAO-107）
 * ========================================================================== */

typedef struct dao_http_hdr
{
  const char *pcName;
  const char *pcValue;
} dao_http_hdr_st;

typedef struct dao_http_cli_req
{
  const char *pcHost;           /* IPv4 / IPv6 / 局域网主机名 */
  uint16 u16Port;               /* 1..65535 */
  const char *pcMethod;         /* "GET" / "POST" / "PATCH" */
  const char *pcTarget;         /* 以 '/' 开头 */
  const dao_http_hdr_st *pstHdrs;
  size_t uHdrLen;               /* <= 16 */
  const char *pcBody;
  size_t uBodyLen;
  uint32 u32TimeoutMs;          /* 默认 5000ms，上限 60000ms */
} dao_http_cli_req_st;

typedef struct dao_http_cli_resp
{
  bool_t bConnected;
  bool_t bTimedOut;
  bool_t bTooLarge;
  bool_t bBadGateway;
  int iStatus;
  char acContentType[128];
  dao_sb_st stBody;
} dao_http_cli_resp_st;

dao_err_code_et dao_http_parse_url(dm_in const char *pcUrl, dm_out char *pcHostOut,
                                   dm_in size_t uHostCap, dm_out uint16 *pu16PortOut,
                                   dm_out dao_error_st *pstErr);

void dao_http_client_call(dm_in const dao_http_cli_req_st *pstReq,
                          dm_out dao_http_cli_resp_st *pstResp);

/* MCP stdio JSON-RPC 2.0 服务入口（src/shell/dao_mcp.c） */
int dao_mcp_serve(dm_in const char *pcRoot, dm_in const char *pcFlow,
                  dm_in const dao_actor_st *pstActor, dm_in bool_t bDebugLog,
                  dm_in bool_t bAllTools);

/* 本地 HTTP 服务与口令管理（src/shell/dao_serve_auth.c + src/shell/dao_serve.c） */
#define DAO_SERVE_TOK_HEX_LEN 48u
#define DAO_SERVE_POST_TOK_LEN 32u

typedef struct dao_serve_keys
{
  char acDirector[DAO_SERVE_TOK_HEX_LEN + 1u];
  char acQc[DAO_SERVE_TOK_HEX_LEN + 1u];
  char acUser[DAO_SERVE_TOK_HEX_LEN + 1u];
  char acMeasure[DAO_SERVE_TOK_HEX_LEN + 1u];
  char acPostSecret[DAO_SERVE_TOK_HEX_LEN + 1u];
} dao_serve_keys_st;

/* 构建期由 cmake/gen_web_embed.cmake 生成的离线资源字节数组 */
extern const unsigned char g_auDaoWebIndexHtml[];
extern const size_t g_auDaoWebIndexHtmlLen;
extern const unsigned char g_auDaoWebInterCss[];
extern const size_t g_auDaoWebInterCssLen;

dao_err_code_et dao_serve_token_file(dm_in uint16 u16Port, dm_out dao_sb_st *pstOutPath);
dao_err_code_et dao_serve_keys_init(dm_out dao_serve_keys_st *pstKeys);
dao_err_code_et dao_serve_post_token(dm_in const char *pcSecret, dm_in const char *pcName,
                                     dm_out char acOutHex[DAO_SERVE_POST_TOK_LEN + 1u]);
dao_err_code_et dao_serve_keys_write_file(dm_in const dao_serve_keys_st *pstKeys,
                                          dm_in uint16 u16Port, dm_in const char *pcPath,
                                          dm_out dao_error_st *pstErr);
bool_t dao_serve_keys_auth(dm_in const dao_serve_keys_st *pstKeys, dm_in const char *pcToken,
                           dm_in const char *pcPost, dm_out dao_role_et *peRole,
                           dm_out dao_sb_st *pstName);
dao_err_code_et dao_serve_token_read_for(dm_in uint16 u16Port, dm_in dao_role_et eRole,
                                         dm_in const char *pcName, dm_out dao_sb_st *pstOutTok,
                                         dm_out dao_error_st *pstErr);
typedef enum dao_auth_tier
{
  DAO_AUTH_NONE = 0,
  DAO_AUTH_LOCAL = 1,
  DAO_AUTH_HUB_FULL = 2,
  DAO_AUTH_HUB_PROPOSE = 3
} dao_auth_tier_et;

typedef struct dao_host_policy
{
  bool_t bLanMode;
  char acBindIp[64];
  char aacAllowHosts[16][128];
  size_t uAllowHostLen;
} dao_host_policy_st;

bool_t dao_serve_host_ok(dm_in const char *pcHost, dm_in uint16 u16Port);
bool_t dao_serve_host_ok_ex(dm_in const char *pcHost, dm_in uint16 u16Port,
                            dm_in const dao_host_policy_st *pstPolicy);
bool_t dao_serve_allowed_origin(dm_in const char *pcOrigin);
void dao_serve_percent_decode(dm_in const char *pcIn, dm_out dao_sb_st *pstOut);
void dao_serve_percent_encode(dm_in const char *pcIn, dm_out dao_sb_st *pstOut);
bool_t dao_serve_query_value(dm_in const char *pcQuery, dm_in const char *pcKey,
                             dm_out dao_sb_st *pstOut);
dao_err_code_et dao_serve_build_page(dm_out dao_sb_st *pstOutHtml);

typedef struct dao_sidecar_mgr dao_sidecar_mgr_st;

typedef struct dao_serve_opt
{
  const char *pcRoot;
  const char *pcFlow;
  const char *pcBind;           /* 可选: NULL/"" -> "127.0.0.1" */
  const char *pcAllowHosts;     /* 可选: --allow-host CSV (或 env DAO_SERVE_ALLOW_HOSTS) */
  const char *pcHubTokenFile;   /* 可选: --hub-token-file (优先于 env DAO_HUB_TOKEN) */
  const char *pcHubProposeFile; /* 可选: --hub-propose-token-file (或 env DAO_HUB_PROPOSE_TOKEN) */
  uint16 u16Port;
  uint16 u16CodePort;
  uint16 u16VideoPort;
  bool_t bExitOnStdinEof;
  bool_t bNoAutoSidecar;
  dao_sidecar_mgr_st *pstSidecarMgr;
} dao_serve_opt_st;

/* 可选 LAN Hub 配置解析（src/core/dao_hub_cfg.c，DAO-115） */
typedef enum dao_hub_cfg_source
{
  DAO_HUB_SRC_NONE = 0,
  DAO_HUB_SRC_ENV = 1,
  DAO_HUB_SRC_FILE = 2
} dao_hub_cfg_source_et;

typedef struct dao_hub_cfg
{
  dao_hub_cfg_source_et eSource;
  char acUrl[512];
  char acTokenFile[1024];
  char acConfigPath[1024];
  uint32 u32TimeoutMs; /* 0 = 未设置，调用方回退默认 5000ms */
} dao_hub_cfg_st;

dao_err_code_et dao_hub_local_dir(dm_out dao_sb_st *pstOutDir);
dao_err_code_et dao_hub_config_resolve(dm_in bool_t bNoHub, dm_out dao_hub_cfg_st *pstOut,
                                       dm_out dao_error_st *pstErr);
bool_t dao_hub_config_present(dm_in bool_t bNoHub);
dao_err_code_et dao_hub_load_token_ex(dm_in const dao_hub_cfg_st *pstCfg, dm_out char *pcTokOut,
                                      dm_in size_t uCap, dm_out dao_error_st *pstErr);

/* CLI/MCP 远端 Hub 转发器（src/shell/dao_hub_client.c，DAO-107/115） */
typedef struct dao_hub_fwd_req
{
  const char *pcRoot;
  const char *pcTool;
  const char *pcFlow;
  const dao_actor_st *pstActor;
  const char *pcArgsJson;
} dao_hub_fwd_req_st;

bool_t dao_hub_is_forward_tool(dm_in const char *pcTool);
bool_t dao_hub_should_forward(dm_in const char *pcTool, dm_in bool_t bNoHub);
dao_err_code_et dao_hub_forward_call(dm_in const dao_hub_fwd_req_st *pstReq,
                                     dm_out dao_sb_st *pstOutJson, dm_out dao_error_st *pstErr);

typedef enum dao_sidecar_kind
{
  DAO_SIDECAR_CODE = 0,
  DAO_SIDECAR_VIDEO = 1
} dao_sidecar_kind_et;

typedef struct dao_sidecar_info
{
  bool_t bOnline;
  bool_t bAutoStarted;
  uint16 u16Port;
  char acToken[128];
  char acVersion[64];
  char acLaunchErr[128];
} dao_sidecar_info_st;

typedef struct dao_proxy_req
{
  const char *pcMethod;
  const char *pcPath;
  const char *pcQuery;
  const char *pcContentType;
  dao_role_et eRole;
  const char *pcActor;
  const char *pcBody;
  size_t uBodyLen;
} dao_proxy_req_st;

typedef struct dao_proxy_resp
{
  int iStatus;
  char acContentType[128];
  bool_t bNoSniff;
  dao_sb_st stBody;
} dao_proxy_resp_st;

dao_sidecar_mgr_st *dao_serve_sidecar_mgr_init(dm_io void *pvLoop, dm_in const char *pcRoot,
                                               dm_in bool_t bNoAutoSidecar);
void dao_serve_sidecar_shutdown_begin(dm_io dao_sidecar_mgr_st *pstMgr);
void dao_serve_sidecar_close_async(dm_io dao_sidecar_mgr_st *pstMgr);
void dao_serve_sidecar_mgr_destroy(dm_io dao_sidecar_mgr_st *pstMgr);
bool_t dao_serve_ensure_sidecar(dm_in const dao_serve_opt_st *pstOpt,
                                dm_in dao_sidecar_kind_et eKind, dm_in uint16 u16ExplicitPort,
                                dm_out dao_sidecar_info_st *pstOut);
bool_t dao_serve_proxy_validate_path(dm_in const char *pcUpPath, dm_in const char *pcQuery);
bool_t dao_serve_discover_sidecar(dm_in dao_sidecar_kind_et eKind, dm_in uint16 u16ExplicitPort,
                                  dm_out dao_sidecar_info_st *pstOut);
void dao_serve_build_flow_panels(dm_in const dao_serve_opt_st *pstOpt, dm_out dao_sb_st *pstOut);
void dao_serve_proxy_forward(dm_in const dao_serve_opt_st *pstOpt,
                             dm_in const dao_proxy_req_st *pstReq,
                             dm_out dao_proxy_resp_st *pstResp);

int dao_serve_run_opt(dm_in const dao_serve_opt_st *pstOpt);
int dao_serve_run(dm_in const char *pcRoot, dm_in const char *pcFlow, dm_in uint16 u16Port,
                  dm_in bool_t bExitOnStdinEof);

/* ==========================================================================
 * 双层 Harness 探测与激活对象构造（dao_probe.c，供 session/doctor/main 共享）
 * ========================================================================== */

void dao_probe_detect_orchestrator(dm_in const char *pcExplicitOrch, dm_out char *pcOut,
                                   dm_in size_t uCap);
void dao_probe_detect_runtime(dm_in const char *pcExplicitHost, dm_in const char *pcPath,
                              dm_in const char *pcProbeSource, dm_in bool_t bSawCodex,
                              dm_out char *pcOut, dm_in size_t uCap);
void dao_probe_build_active_harness(dm_in const dao_config_st *pstCfg,
                                    dm_in const char *pcOrchestrator, dm_in const char *pcRuntime,
                                    dm_io dao_json_st *pstOutObj);

/* DAO-191: 每流天然大类槽位（[gate].modality_slots <= 5）加载与卡头校验（src/lib/dao_lib.c） */
dao_err_code_et dao_lib_load_modality_slots(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                            dm_out dao_sv_st *pstOutSlots,
                                            dm_out size_t *puOutRawCount,
                                            dm_io dao_check_report_st *pstOutRep);
void dao_lib_check_modality_slots(dm_in const dao_lib_st *pstLib,
                                  dm_io dao_check_report_st *pstOutRep);

#ifdef __cplusplus
}
#endif

#endif /* DAO_INTERNAL_H */
