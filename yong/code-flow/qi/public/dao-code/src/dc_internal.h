/**
 ******************************************************************************
 * @file    dc_internal.h
 * @author  dao-code
 * @version 0.1.0
 * @brief   dao-code 内部共享数据结构、平台封装、声明式 JSON 辅助与存储/模块契约。
 ******************************************************************************
 */
#ifndef DC_INTERNAL_H
#define DC_INTERNAL_H

#include "dao_code.h"

#include <dm/errno.h>
#include <dm/flock.h>
#include <dm/rbtree.h>

#ifdef __cplusplus
extern "C"
{
#endif

/* ==========================================================================
 * 1. 常量定义
 * ========================================================================== */

#define DC_LOCK_TIMEOUT_MS 30000u
#define DC_MAX_EVENT_BYTES ((size_t)512u * 1024u)
#define DC_JSON_MAX_DEPTH 64u
#define DC_IDX_CHUNK_CAP 256u
#define DC_SHA256_HEX_LEN 64u
#define DC_SHA12_LEN 12u

/* ==========================================================================
 * 2. SLUB 内存与错误/字符串/容器辅助（dc_util.c）
 * ========================================================================== */

void *dc_mem_alloc(dm_in size_t uSize, dm_in int iTag);
void *dc_mem_calloc(dm_in size_t uCount, dm_in size_t uSize, dm_in int iTag);
void *dc_mem_realloc(dm_io void *pvPtr, dm_in size_t uSize, dm_in int iTag);
void dc_mem_free(dm_io void *pvPtr);
char *dc_strdup(dm_in const char *pcStr, dm_in int iTag);
char *dc_strndup(dm_in const char *pcStr, dm_in size_t uLen, dm_in int iTag);

#if defined(__MINGW32__) && !defined(__clang__)
#define DC_PRINTF_FMT(iFmt, iArg) __attribute__((format(gnu_printf, iFmt, iArg)))
#elif defined(__GNUC__) || defined(__clang__)
#define DC_PRINTF_FMT(iFmt, iArg) __attribute__((format(printf, iFmt, iArg)))
#else
#define DC_PRINTF_FMT(iFmt, iArg)
#endif

dc_err_code_et dc_err_set(dm_out dc_error_st *pstErr, dm_in dc_err_code_et eCode,
                          dm_in const char *pcFmt, ...) DC_PRINTF_FMT(3, 4);
void dc_err_hint(dm_io dc_error_st *pstErr, dm_in const char *pcFmt, ...) DC_PRINTF_FMT(2, 3);

dc_err_code_et dc_sb_append_ch(dm_io dc_sb_st *pstSb, dm_in char cCh);
dc_err_code_et dc_sb_appendf(dm_io dc_sb_st *pstSb, dm_in const char *pcFmt, ...)
    DC_PRINTF_FMT(2, 3);

typedef struct
{
  char **ppcItems;
  size_t uLen;
  size_t uCap;
} dc_sv_st;

void dc_sv_init(dm_out dc_sv_st *pstSv);
void dc_sv_free(dm_io dc_sv_st *pstSv);
dc_err_code_et dc_sv_push(dm_io dc_sv_st *pstSv, dm_in const char *pcStr);
dc_err_code_et dc_sv_push_n(dm_io dc_sv_st *pstSv, dm_in const char *pcStr, dm_in size_t uLen);
bool_t dc_sv_contains(dm_in const dc_sv_st *pstSv, dm_in const char *pcStr);

size_t dc_utf8_trimmed_count(dm_in const char *pcStr);
size_t dc_utf8_trunc_len(dm_in const char *pcStr, dm_in size_t uMaxBytes);
char *dc_strdup_utf8_trunc(dm_in const char *pcStr, dm_in size_t uMaxBytes, dm_in int iTag);
char *dc_strdup_utf8_tail_trunc(dm_in const char *pcStr, dm_in size_t uMaxBytes, dm_in int iTag);
bool_t dc_id_valid_scope(dm_in const char *pcId);
bool_t dc_id_valid_entity(dm_in const char *pcId);
bool_t dc_id_valid_relpath(dm_in const char *pcPath);
bool_t dc_id_valid_commit_sha(dm_in const char *pcSha);
bool_t dc_id_valid_upload_name(dm_in const char *pcName);
dc_err_code_et dc_gen_id(dm_in const char *pcPrefix, dm_in const char *pcDevice,
                         dm_out dc_sb_st *pstOut);

/* ==========================================================================
 * 3. DM v3.4.1 平台适配层（dc_plat_dm.c）
 * ========================================================================== */

#define DC_DIRENT_UNKNOWN 0
#define DC_DIRENT_FILE 1
#define DC_DIRENT_DIR 2
#define DC_DIRENT_LINK 3

typedef int (*dc_scandir_cb)(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser);

typedef struct
{
  const char *pcFile;
  const char *const *ppcArgv;
  const char *pcCwd;
  const char *pcStdinData;
  size_t uStdinLen;
  uint32 u32TimeoutMs;
  size_t uMaxOutBytes;
} dc_spawn_cfg_st;

typedef struct
{
  int64 i64ExitCode;
  int iTermSignal;
  bool_t bTimedOut;
  dc_sb_st stStdout;
  dc_sb_st stStderr;
} dc_spawn_res_st;

int dc_plat_spawn_sync(dm_in const dc_spawn_cfg_st *pstCfg, dm_out dc_spawn_res_st *pstRes);
int dc_plat_spawn_shell_sync(dm_in const char *pcCmd, dm_in const char *pcCwd,
                             dm_in uint32 u32TimeoutMs, dm_out dc_spawn_res_st *pstRes);
void dc_spawn_res_free(dm_io dc_spawn_res_st *pstRes);
int dc_plat_scandir(dm_in const char *pcDir, dm_in dc_scandir_cb pfCb, dm_io void *pvUser);
int dc_plat_getenv(dm_in const char *pcKey, dm_out char *pcBuf, dm_in size_t uBufSz);
dc_err_code_et dc_plat_tmpdir(dm_out dc_sb_st *pstOut);
dc_err_code_et dc_plat_local_dir(dm_out dc_sb_st *pstOut);
bool_t dc_plat_path_is_abs(dm_in const char *pcPath);
bool_t dc_plat_path_exists(dm_in const char *pcPath);
bool_t dc_plat_path_is_file(dm_in const char *pcPath);
bool_t dc_plat_path_is_dir(dm_in const char *pcPath);
bool_t dc_plat_path_is_symlink(dm_in const char *pcPath);
dc_err_code_et dc_plat_realpath(dm_in const char *pcPath, dm_out dc_sb_st *pstOut);
bool_t dc_plat_path_within(dm_in const char *pcRealRoot, dm_in const char *pcRealTarget);
dc_err_code_et dc_plat_file_size(dm_in const char *pcPath, dm_out uint64 *pu64SizeOut);
dc_err_code_et dc_plat_path_join(dm_out dc_sb_st *pstOut, dm_in const char *pcA,
                                 dm_in const char *pcB);
dc_err_code_et dc_plat_hostname(dm_out char *pcBuf, dm_in size_t uBufSz);
int64 dc_plat_now_ms(void);
dc_err_code_et dc_plat_random_bytes(dm_out uint8 *pu8Buf, dm_in size_t uLen);
dc_err_code_et dc_plat_sha256_file_hex(dm_in const char *pcPath, dm_out char acHex65[65]);
dc_err_code_et dc_plat_sha256_buf_hex(dm_in const void *pvData, dm_in size_t uLen,
                                      dm_out char acHex65[65]);

/* ==========================================================================
 * 4. RFC 8259 JSON + 声明式表驱动提取/打包助手（dc_json.c）
 * ========================================================================== */

typedef enum
{
  DC_JSON_NULL = 0,
  DC_JSON_BOOL = 1,
  DC_JSON_INT = 2,
  DC_JSON_DOUBLE = 3,
  DC_JSON_STR = 4,
  DC_JSON_ARR = 5,
  DC_JSON_OBJ = 6
} dc_json_type_et;

typedef struct dc_json dc_json_st;

typedef struct
{
  char *pcKey;
  dc_json_st *pstVal;
} dc_json_kv_st;

struct dc_json
{
  dc_json_type_et eType;
  union
  {
    bool_t bVal;
    int64 i64Val;
    double dVal;
    struct
    {
      char *pcData;
      size_t uLen;
    } stStr;
    struct
    {
      dc_json_st **ppstItems;
      size_t uLen;
      size_t uCap;
    } stArr;
    struct
    {
      dc_json_kv_st *pstPairs;
      size_t uLen;
      size_t uCap;
    } stObj;
  } u;
};

dc_json_st *dc_json_new_null(void);
dc_json_st *dc_json_new_bool(dm_in bool_t bVal);
dc_json_st *dc_json_new_int(dm_in int64 i64Val);
dc_json_st *dc_json_new_double(dm_in double dVal);
dc_json_st *dc_json_new_str_n(dm_in const char *pcStr, dm_in size_t uLen);
dc_json_st *dc_json_new_str(dm_in const char *pcStr);
dc_json_st *dc_json_new_arr(void);
dc_json_st *dc_json_new_obj(void);
dc_json_st *dc_json_clone(dm_in const dc_json_st *pstSrc);
void dc_json_free(dm_io dc_json_st *pstVal);

dc_err_code_et dc_json_arr_push(dm_io dc_json_st *pstArr, dm_in dc_json_st *pstItem);
dc_err_code_et dc_json_obj_set(dm_io dc_json_st *pstObj, dm_in const char *pcKey,
                               dm_in dc_json_st *pstVal);
const dc_json_st *dc_json_obj_get(dm_in const dc_json_st *pstObj, dm_in const char *pcKey);

dc_err_code_et dc_json_parse(dm_in const char *pcText, dm_in size_t uLen,
                             dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr);
dc_err_code_et dc_json_serialize(dm_in const dc_json_st *pstVal, dm_in bool_t bPretty,
                                 dm_out dc_sb_st *pstOut);

/* 声明式字段提取表 */
typedef enum
{
  DC_JF_STR = 0,      /* 必填字符串 -> const char ** */
  DC_JF_OPT_STR = 1,  /* 可选字符串 -> const char ** (缺省置 NULL) */
  DC_JF_INT = 2,      /* 必填整数   -> int64 * */
  DC_JF_OPT_INT = 3,  /* 可选整数   -> int64 * (缺省保持原值) */
  DC_JF_BOOL = 4,     /* 必填布尔   -> bool_t * */
  DC_JF_OPT_BOOL = 5, /* 可选布尔   -> bool_t * (缺省保持原值) */
  DC_JF_ARR = 6,      /* 必填数组   -> const dc_json_st ** */
  DC_JF_OPT_ARR = 7,  /* 可选数组   -> const dc_json_st ** (缺省置 NULL) */
  DC_JF_OBJ = 8,      /* 必填对象   -> const dc_json_st ** */
  DC_JF_OPT_OBJ = 9   /* 可选对象   -> const dc_json_st ** (缺省置 NULL) */
} dc_jfield_type_et;

typedef struct
{
  const char *pcKey;
  dc_jfield_type_et eType;
  void *pvOut;
  size_t uMinUtf8; /* 仅对 STR 生效：最小有效 UTF-8 字符数（0 表示仅要求存在即可） */
} dc_jfield_spec_st;

dc_err_code_et dc_jextract(dm_in const dc_json_st *pstObj, dm_in const dc_jfield_spec_st *pstSpecs,
                           dm_in size_t uCount, dm_out dc_error_st *pstErr);

/* 声明式响应打包表 */
typedef enum
{
  DC_JP_STR = 0,     /* const char * (NULL 写 "") */
  DC_JP_OPT_STR = 1, /* const char * (NULL 或 "" 跳过) */
  DC_JP_INT = 2,     /* int64 */
  DC_JP_BOOL = 3,    /* bool_t */
  DC_JP_OBJ = 4      /* dc_json_st * (接管所有权，NULL 跳过) */
} dc_jpack_type_et;

typedef struct
{
  const char *pcKey;
  dc_jpack_type_et eType;
  const char *pcStr;
  int64 i64Val;
  dc_json_st *pstSub;
} dc_jpack_field_st;

#define DC_JP_S(k, v) {(k), DC_JP_STR, (v), 0, NULL}
#define DC_JP_OS(k, v) {(k), DC_JP_OPT_STR, (v), 0, NULL}
#define DC_JP_I(k, v) {(k), DC_JP_INT, NULL, (int64)(v), NULL}
#define DC_JP_B(k, v) {(k), DC_JP_BOOL, NULL, (int64)((v) ? 1 : 0), NULL}
#define DC_JP_J(k, v) {(k), DC_JP_OBJ, NULL, 0, (v)}

dc_err_code_et dc_jpack(dm_io dc_json_st *pstObj, dm_in const dc_jpack_field_st *pstFields,
                        dm_in size_t uCount);
void dc_jset_str(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal);
void dc_jset_opt_str(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal);
void dc_jset_int(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in int64 i64Val);
void dc_jset_bool(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bVal);
void dc_jset_sv(dm_io dc_json_st *pstObj, dm_in const char *pcKey, dm_in const dc_sv_st *pstSv);
const char *dc_jget_str(dm_in const dc_json_st *pstObj, dm_in const char *pcKey);
int64 dc_jget_int(dm_in const dc_json_st *pstObj, dm_in const char *pcKey, dm_in int64 i64Def);
bool_t dc_jget_bool(dm_in const dc_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bDef);
const char *dc_jget_project(dm_in const dc_json_st *pstObj);

/* ==========================================================================
 * 5. 256 槽稳定分块红黑树索引池 & JSONL 账本存储（dc_store.c）
 * ========================================================================== */

typedef struct
{
  dm_rb_node_st stNode;
  char *pcKey;
  uint32 u32Val;
} dc_idx_entry_st;

typedef struct
{
  dc_idx_entry_st astSlots[DC_IDX_CHUNK_CAP];
  uint32 u32Used;
} dc_idx_chunk_st;

typedef struct
{
  dm_rb_root_st stRoot;
  dc_idx_chunk_st **ppstChunks;
  size_t uChunkLen;
  size_t uChunkCap;
  size_t uCount;
} dc_idx_st;

void dc_idx_init(dm_out dc_idx_st *pstIdx);
void dc_idx_free(dm_io dc_idx_st *pstIdx);
bool_t dc_idx_find(dm_in const dc_idx_st *pstIdx, dm_in const char *pcKey,
                   dm_out uint32 *pu32ValOut);
/* 插入新键（区分重复键与 OOM：重复返 DC_ERR_OK 且 *pbInsertedOut=DM_FALSE，OOM 返 DC_ERR_IO） */
dc_err_code_et dc_idx_insert(dm_io dc_idx_st *pstIdx, dm_in const char *pcKey, dm_in uint32 u32Val,
                             dm_out bool_t *pbInsertedOut);
/* 插入或更新键对应槽位 */
dc_err_code_et dc_idx_upsert(dm_io dc_idx_st *pstIdx, dm_in const char *pcKey, dm_in uint32 u32Val);

typedef struct
{
  uint64 u64Seq;
  char *pcEvId;
  int64 i64Ts;
  char *pcDevice;
  char *pcActor;
  char *pcProject;
  char *pcStageId;
  char *pcKind;
  dc_json_st *pstData;
} dc_event_st;

typedef struct
{
  dc_event_st *pstEvents;
  size_t uLen;
  size_t uCap;
  uint64 u64LastSeq;
  dc_idx_st stEvDedup;
} dc_ledger_st;

typedef struct
{
  const char *pcDevice;
  const char *pcActor;
  const char *pcProject;
  const char *pcStageId;
  const char *pcKind;
} dc_ev_meta_st;

typedef struct
{
  dm_flock_t *pstLock;
} dc_lock_guard_st;

void dc_ledger_init(dm_out dc_ledger_st *pstL);
void dc_ledger_free(dm_io dc_ledger_st *pstL);
dc_err_code_et dc_store_load(dm_in const char *pcPath, dm_out dc_ledger_st *pstOut,
                             dm_out dc_error_st *pstErr);
dc_err_code_et dc_store_append(dm_in const char *pcPath, dm_in const dc_ev_meta_st *pstMeta,
                               dm_in const dc_json_st *pstData, dm_io uint64 *pu64LastSeq,
                               dm_out dc_error_st *pstErr);
dc_json_st *dc_event_to_json(dm_in const dc_event_st *pstEv);
dc_err_code_et dc_store_append_inbound(dm_in const char *pcPath, dm_in const dc_json_st *pstEvObj,
                                       dm_io dc_ledger_st *pstLedger, dm_out bool_t *pbAcceptedOut,
                                       dm_out dc_error_st *pstErr);

dc_err_code_et dc_lock_acquire(dm_in const char *pcLockPath, dm_out dc_lock_guard_st *pstGuard,
                               dm_out dc_error_st *pstErr);
void dc_lock_release(dm_io dc_lock_guard_st *pstGuard);

/* 路径构建助手 */
dc_err_code_et dc_path_registry(dm_in const char *pcDataDir, dm_out dc_sb_st *pstOut);
dc_err_code_et dc_path_global_lock(dm_in const char *pcDataDir, dm_out dc_sb_st *pstOut);
dc_err_code_et dc_path_stage_dir(dm_in const char *pcDataDir, dm_in const char *pcProject,
                                 dm_in const char *pcStageId, dm_out dc_sb_st *pstOut);
dc_err_code_et dc_path_stage_file(dm_in const char *pcStageDir, dm_in const char *pcFileName,
                                  dm_out dc_sb_st *pstOut);

/* ==========================================================================
 * 6. 上下文与跨模块内部协作契约
 * ========================================================================== */

struct dc_ctx
{
  char *pcDataDir;
  char acDevice[128];
};

typedef struct
{
  dc_ctx_st *pstCtx;
  const char *pcActor;
} dc_exec_ctx_st;

typedef enum
{
  DC_STAGE_ACTIVE = 0,
  DC_STAGE_LOCKED = 1,
  DC_STAGE_ARCHIVED = 2
} dc_stage_status_et;

typedef struct
{
  dc_stage_status_et eStatus;
  dc_sb_st stRepoRoot;
  dc_sb_st stStageDir;
} dc_stage_info_st;

void dc_stage_info_init(dm_out dc_stage_info_st *pstInfo);
void dc_stage_info_free(dm_io dc_stage_info_st *pstInfo);

typedef struct
{
  const char *pcProject;
  const char *pcStageId;
  bool_t bRequireActive;
} dc_stage_ref_st;

/* 锁序铁律：短持全局 .lock 校验后立即释放，严禁与分期 .lock 嵌套 */
dc_err_code_et dc_scope_check_stage(dm_in const dc_ctx_st *pstCtx,
                                    dm_in const dc_stage_ref_st *pstRef,
                                    dm_out dc_stage_info_st *pstOutInfo,
                                    dm_out dc_error_st *pstErr);
dc_err_code_et dc_scope_list_project_stages(dm_in const dc_ctx_st *pstCtx,
                                            dm_in const char *pcProject, dm_out dc_sv_st *pstOutIds,
                                            dm_out dc_error_st *pstErr);

/* 模块 1：scope（code_scope.c） */
dc_err_code_et dc_mod_scope_dispatch(dm_in const dc_exec_ctx_st *pstExec,
                                     dm_in const char *pcAction, dm_in const dc_json_st *pstArgs,
                                     dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr);

/* 模块 2：doc（code_doc.c + code_doc_anchor.c） */
dc_err_code_et dc_mod_doc_dispatch(dm_in const dc_exec_ctx_st *pstExec, dm_in const char *pcAction,
                                   dm_in const dc_json_st *pstArgs, dm_out dc_json_st **ppstOut,
                                   dm_out dc_error_st *pstErr);
dc_err_code_et dc_doc_stage_stats(dm_in const char *pcStageDir, dm_out uint32 *pu32DocsTotal,
                                  dm_out uint32 *pu32OpenThreads);

/* 模块 3：tc（code_tc.c） */
dc_err_code_et dc_mod_tc_dispatch(dm_in const dc_exec_ctx_st *pstExec, dm_in const char *pcAction,
                                  dm_in const dc_json_st *pstArgs, dm_out dc_json_st **ppstOut,
                                  dm_out dc_error_st *pstErr);
bool_t dc_tc_exists_in_stage_locked(dm_in const char *pcStageDir, dm_in const char *pcTcKey,
                                    dm_out dc_error_st *pstErr);
dc_err_code_et dc_tc_stage_stats(dm_in const char *pcStageDir, dm_out uint32 *pu32CasesTotal,
                                 dm_out uint32 *pu32CasesApproved);

/* 模块 4：tracker（code_tracker.c） */
dc_err_code_et dc_mod_tracker_dispatch(dm_in const dc_exec_ctx_st *pstExec,
                                       dm_in const char *pcAction, dm_in const dc_json_st *pstArgs,
                                       dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr);
bool_t dc_tracker_exists_in_stage_locked(dm_in const char *pcStageDir, dm_in const char *pcIssueKey,
                                         dm_out dc_error_st *pstErr);
dc_err_code_et dc_tracker_stage_stats(dm_in const char *pcStageDir, dm_out uint32 *pu32IssuesOpen,
                                      dm_out uint32 *pu32IssuesTotal);

typedef struct
{
  const char *pcProject;
  const char *pcStageId;
  const char *pcStageDir;
  const char *pcTcKey;
  const char *pcLinkedDocId;
  const char *pcTitle;
  const char *pcSeverity;
  const char *pcArea;
  const char *pcDescription;
} dc_auto_issue_req_st;

dc_err_code_et dc_tracker_auto_file_locked(dm_in const dc_exec_ctx_st *pstExec,
                                           dm_in const dc_auto_issue_req_st *pstReq,
                                           dm_out dc_sb_st *pstOutIssueKey,
                                           dm_out bool_t *pbCreatedOut, dm_out dc_error_st *pstErr);

/* 模块 5：gate（code_gate.c） */
dc_err_code_et dc_mod_gate_dispatch(dm_in const dc_exec_ctx_st *pstExec, dm_in const char *pcAction,
                                    dm_in const dc_json_st *pstArgs, dm_out dc_json_st **ppstOut,
                                    dm_out dc_error_st *pstErr);

/* 模块 6：floor-guard（code_floor_guard.c，纯 C11 diff 级防降标/防作弊检测） */
typedef enum
{
  DC_FG_SRC_REPO = 0,
  DC_FG_SRC_DIFF_FILE = 1,
  DC_FG_SRC_STDIN = 2
} dc_fg_src_et;

typedef struct
{
  dc_fg_src_et eSource;
  const char *pcRepoDir;
  const char *pcBaseRef;
  const char *pcDiffFile;
  bool_t bStrict;
  bool_t bJson;
} dc_fg_opt_st;

typedef struct
{
  bool_t bPass;
  bool_t bNeedsReview;
  int64 i64ErrorCount;
  int64 i64WarnCount;
  int64 i64FilesScanned;
  dc_json_st *pstReport;
  dc_sb_st stTextOut;
} dc_fg_res_st;

void dc_fg_res_init(dm_out dc_fg_res_st *pstRes);
void dc_fg_res_free(dm_io dc_fg_res_st *pstRes);
dc_err_code_et dc_floor_guard_scan_diff(dm_in const char *pcDiff, dm_in size_t uDiffLen,
                                        dm_in bool_t bStrict, dm_out dc_fg_res_st *pstRes,
                                        dm_out dc_error_st *pstErr);
dc_err_code_et dc_floor_guard_run(dm_in const dc_fg_opt_st *pstOpt, dm_out dc_fg_res_st *pstRes,
                                  dm_out dc_error_st *pstErr);

/* 模块 7：audit-check（code_audit_check.c，纯 C11 覆盖账本与三态发现校验） */
typedef struct
{
  const char *pcLedgerPath;
  const char *pcFindingsPath;
  bool_t bStrict;
  bool_t bJson;
} dc_audit_opt_st;

typedef struct
{
  bool_t bPass;
  int64 i64ErrorCount;
  int64 i64LedgerUnits;
  int64 i64FindingsChecked;
  dc_json_st *pstReport;
  dc_sb_st stTextOut;
} dc_audit_res_st;

void dc_audit_res_init(dm_out dc_audit_res_st *pstRes);
void dc_audit_res_free(dm_io dc_audit_res_st *pstRes);
dc_err_code_et dc_audit_check_run(dm_in const dc_audit_opt_st *pstOpt,
                                  dm_out dc_audit_res_st *pstRes, dm_out dc_error_st *pstErr);

/* 模块 8：drift-check（code_drift_check.c，纯 C11 文档-代码漂移巡检） */
typedef struct
{
  const dc_sv_st *pstDocPaths;
  const char *pcRepoDir;
  bool_t bJson;
} dc_drift_opt_st;

typedef struct
{
  bool_t bPass;
  int64 i64DocsScanned;
  int64 i64AnchorsChecked;
  int64 i64DriftCount;
  dc_json_st *pstReport;
  dc_sb_st stTextOut;
} dc_drift_res_st;

void dc_drift_res_init(dm_out dc_drift_res_st *pstRes);
void dc_drift_res_free(dm_io dc_drift_res_st *pstRes);
dc_err_code_et dc_drift_check_run(dm_in const dc_drift_opt_st *pstOpt,
                                  dm_out dc_drift_res_st *pstRes, dm_out dc_error_st *pstErr);

/* 模块 9：prose-audit（code_prose_audit.c，纯 C11 dao 卡片体积/重复段落/用量命中机械盘点） */
#define DC_PROSE_DEFAULT_LARGE_BYTES 4096u

typedef struct
{
  const char *pcDaoRoot;
  const char *pcFlow;
  const char *pcRecordsDir;
  uint64 u64LargeBytes;
  bool_t bJson;
} dc_prose_opt_st;

typedef struct
{
  int64 i64TotalCards;
  int64 i64TiCards;
  int64 i64YongCards;
  int64 i64TotalBytes;
  int64 i64TotalLines;
  int64 i64LargeCount;
  int64 i64ZeroHitCount;
  int64 i64DupRiskCount;
  int64 i64CandidateCount;
  bool_t bRecordsLoaded;
  int64 i64RecordsEvents;
  dc_json_st *pstReport;
  dc_sb_st stTextOut;
} dc_prose_res_st;

void dc_prose_res_init(dm_out dc_prose_res_st *pstRes);
void dc_prose_res_free(dm_io dc_prose_res_st *pstRes);
dc_err_code_et dc_prose_audit_run(dm_in const dc_prose_opt_st *pstOpt,
                                  dm_out dc_prose_res_st *pstRes, dm_out dc_error_st *pstErr);

/* 双机 mTLS 同步（code_sync.c，独占 dm_default_loop()） */
#define DC_OP_HELLO 0x0201u
#define DC_OP_PULL_EVENTS 0x0202u
#define DC_OP_PUSH_EVENTS 0x0203u
#define DC_OP_PULL_BLOB 0x0204u

typedef struct
{
  const char *pcDataDir;
  const char *pcHost;
  uint16 u16Port;
  const char *pcCertPem;
  const char *pcKeyPem;
  const char *pcCaPem;
  const char *pcServerName;
  bool_t bExitOnStdinEof;
  uint32 u32TimeoutMs;
} dc_sync_opt_st;

dc_err_code_et dc_sync_serve_run(dm_in const dc_sync_opt_st *pstOpt, dm_out dc_error_st *pstErr);
dc_err_code_et dc_sync_client_run(dm_in const dc_sync_opt_st *pstOpt, dm_out dc_sb_st *pstOutJson,
                                  dm_out dc_error_st *pstErr);

/* 本地 HTTP 壳（code_http.c，独立局部 dm_loop_st + dm_queue_work） */
typedef struct
{
  const char *pcDataDir;
  uint16 u16Port;
  bool_t bExitOnStdinEof;
} dc_http_opt_st;

dc_err_code_et dc_http_serve_run(dm_in const dc_http_opt_st *pstOpt, dm_out dc_error_st *pstErr);
dc_err_code_et dc_http_token_path(dm_in uint16 u16Port, dm_out dc_sb_st *pstOut);
dc_err_code_et dc_http_token_read(dm_in uint16 u16Port, dm_out dc_sb_st *pstTokOut,
                                  dm_out dc_error_st *pstErr);

#ifdef __cplusplus
}
#endif

#endif /* DC_INTERNAL_H */
