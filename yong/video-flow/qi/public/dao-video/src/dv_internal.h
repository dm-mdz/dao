/**
 ******************************************************************************
 * @file    dv_internal.h
 * @author  dao-video
 * @version 0.1.0
 * @brief   dao-video 内部跨模块契约（core / 6 确定性模块 / service 共享声明）。
 ******************************************************************************
 */
#ifndef DV_INTERNAL_H
#define DV_INTERNAL_H

#include "dao_video.h"

#include <dm/rbtree.h>

#ifdef __cplusplus
extern "C"
{
#endif

/* 统一文件读盘上限（对齐 LLD §2.2） */
#define DV_MAX_EDL_BYTES ((size_t)16u * 1024u * 1024u)
#define DV_MAX_SUB_BYTES ((size_t)16u * 1024u * 1024u)
#define DV_MAX_LEDGER_BYTES ((size_t)8u * 1024u * 1024u)
#define DV_MAX_SMALL_BYTES ((size_t)4u * 1024u * 1024u)
#define DV_JSON_MAX_DEPTH 64u
#define DV_MICRO_SCALE 1000000LL
#define DV_MAX_AMOUNT_MICRO 10000000000000000LL /* 10^10 * 10^6 */

/* ==========================================================================
 * 1. SLUB 内存、错误辅助、动态数组、UTF-8 与防溢出微单位金额（dv_util.c）
 * ========================================================================== */

void *dv_mem_alloc(dm_in size_t uSize, dm_in int iTag);
void *dv_mem_calloc(dm_in size_t uCount, dm_in size_t uSize, dm_in int iTag);
void *dv_mem_realloc(dm_io void *pvPtr, dm_in size_t uSize, dm_in int iTag);
void dv_mem_free(dm_io void *pvPtr);
char *dv_strndup(dm_in const char *pcStr, dm_in size_t uLen, dm_in int iTag);
char *dv_strdup(dm_in const char *pcStr, dm_in int iTag);

#if defined(__MINGW32__) && !defined(__clang__)
#define DV_FMT_PRINTF(iFmt, iArg) __attribute__((format(gnu_printf, iFmt, iArg)))
#elif defined(__GNUC__) || defined(__clang__)
#define DV_FMT_PRINTF(iFmt, iArg) __attribute__((format(printf, iFmt, iArg)))
#else
#define DV_FMT_PRINTF(iFmt, iArg)
#endif

dv_err_code_et dv_err_set(dm_out dv_error_st *pstErr, dm_in dv_err_code_et eCode,
                          dm_in const char *pcFmt, ...) DV_FMT_PRINTF(3, 4);
void dv_err_set_hint(dm_io dv_error_st *pstErr, dm_in const char *pcHint);

dv_err_code_et dv_sb_append_ch(dm_io dv_sb_st *pstSb, dm_in char cCh);
dv_err_code_et dv_sb_appendf(dm_io dv_sb_st *pstSb, dm_in const char *pcFmt, ...)
    DV_FMT_PRINTF(2, 3);

typedef struct
{
  char **ppcItems;
  size_t uLen;
  size_t uCap;
} dv_sv_st;

void dv_sv_init(dm_out dv_sv_st *pstSv);
void dv_sv_free(dm_io dv_sv_st *pstSv);
dv_err_code_et dv_sv_push(dm_io dv_sv_st *pstSv, dm_in const char *pcStr);
dv_err_code_et dv_sv_push_n(dm_io dv_sv_st *pstSv, dm_in const char *pcStr, dm_in size_t uLen);
bool_t dv_sv_contains(dm_in const dv_sv_st *pstSv, dm_in const char *pcStr);

int dv_strcasecmp(dm_in const char *pcA, dm_in const char *pcB);
bool_t dv_str_ends_with_ci(dm_in const char *pcStr, dm_in const char *pcSuffix);
void dv_format_tc(dm_in double dSec, dm_out char acOut[24]);

/* UTF-8 码点编解码与去标点归一化 */
size_t dv_utf8_decode(dm_in const char *pcStr, dm_in size_t uLen, dm_out uint32 *pu32Cp);
size_t dv_utf8_encode(dm_in uint32 u32Cp, dm_out char acOut[4]);
size_t dv_utf8_char_count(dm_in const char *pcStr);
size_t dv_utf8_trimmed_char_count(dm_in const char *pcStr);

typedef struct
{
  uint32 *pu32Cps;
  size_t *puOrigOff;
  size_t uLen;
  size_t uCap;
} dv_cp_vec_st;

void dv_cp_vec_init(dm_out dv_cp_vec_st *pstVec);
void dv_cp_vec_free(dm_io dv_cp_vec_st *pstVec);
dv_err_code_et dv_utf8_strip_punct(dm_in const char *pcStr, dm_in size_t uLen,
                                   dm_out dv_cp_vec_st *pstOut);
dv_err_code_et dv_cp_vec_to_utf8(dm_in const dv_cp_vec_st *pstVec, dm_in size_t uStart,
                                 dm_in size_t uCount, dm_out dv_sb_st *pstOut);

/* 严格金额词法解析（^\d+(\.\d{1,6})?$, <= 10^10）与防溢出整数运算 */
bool_t dv_parse_micro_amount(dm_in const char *pcRaw, dm_out int64 *pi64MicroOut);
bool_t dv_checked_add_i64(dm_in int64 i64A, dm_in int64 i64B, dm_out int64 *pi64Out);
bool_t dv_overrun_gt_130pct(dm_in int64 i64Actual, dm_in int64 i64Quote);
void dv_format_micro(dm_in int64 i64Micro, dm_out char acBuf[40]);

/* ==========================================================================
 * 2. DM v3.4.1 平台适配层（dv_plat_dm.c，零 OS 宏泄露到业务层）
 * ========================================================================== */

#define DV_DIRENT_UNKNOWN 0
#define DV_DIRENT_FILE 1
#define DV_DIRENT_DIR 2
#define DV_DIRENT_LINK 3

typedef int (*dv_scandir_cb)(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser);

dv_err_code_et dv_plat_read_file(dm_in const char *pcPath, dm_in size_t uMaxBytes,
                                 dm_out char **ppcOut, dm_out size_t *puLenOut,
                                 dm_out dv_error_st *pstErr);
void dv_plat_free_file_buf(dm_io char *pcBuf);
dv_err_code_et dv_plat_write_atomic(dm_in const char *pcPath, dm_in const char *pcData,
                                    dm_in size_t uLen, dm_out dv_error_st *pstErr);
dv_err_code_et dv_plat_append_line_locked(dm_in const char *pcFilePath,
                                          dm_in const char *pcLockPath, dm_in const char *pcLine,
                                          dm_in size_t uLen, dm_out dv_error_st *pstErr);
dv_err_code_et dv_plat_mkdir_p(dm_in const char *pcDir);
int dv_plat_scandir(dm_in const char *pcDir, dm_in dv_scandir_cb pfCb, dm_io void *pvUser);
bool_t dv_plat_path_exists(dm_in const char *pcPath);
bool_t dv_plat_path_is_file(dm_in const char *pcPath);
bool_t dv_plat_path_is_dir(dm_in const char *pcPath);
dv_err_code_et dv_plat_file_size(dm_in const char *pcPath, dm_out uint64 *pu64SizeOut);
dv_err_code_et dv_plat_file_mtime_ms(dm_in const char *pcPath, dm_out int64 *pi64MtimeOut);
dv_err_code_et dv_plat_realpath(dm_in const char *pcPath, dm_out dv_sb_st *pstOut);
dv_err_code_et dv_plat_readlink(dm_in const char *pcPath, dm_out dv_sb_st *pstOut);
dv_err_code_et dv_plat_path_join(dm_out dv_sb_st *pstOut, dm_in const char *pcA,
                                 dm_in const char *pcB);
dv_err_code_et dv_plat_path_parent(dm_in const char *pcPath, dm_out dv_sb_st *pstOut);
bool_t dv_plat_path_is_abs(dm_in const char *pcPath);
bool_t dv_plat_path_inside_dir(dm_in const char *pcBaseCanon, dm_in const char *pcTargetCanon);
const char *dv_plat_path_basename(dm_in const char *pcPath);
dv_err_code_et dv_plat_sha256_file_hex(dm_in const char *pcPath, dm_out char acHex65[65]);
dv_err_code_et dv_plat_sha256_buf_hex(dm_in const void *pvData, dm_in size_t uLen,
                                      dm_out char acHex65[65]);
int64 dv_plat_now_ms(void);
uint64 dv_plat_hrtime_ns(void);
int dv_plat_getenv(dm_in const char *pcKey, dm_out char *pcBuf, dm_in size_t uBufSz);
dv_err_code_et dv_plat_tmpdir(dm_out dv_sb_st *pstOut);
dv_err_code_et dv_plat_local_dir(dm_out dv_sb_st *pstOut);
dv_err_code_et dv_plat_exepath(dm_out dv_sb_st *pstOut);
dv_err_code_et dv_plat_random_bytes(dm_out uint8 *pu8Buf, dm_in size_t uLen);
dv_err_code_et dv_plat_write_secret_0600(dm_in const char *pcPath, dm_in const char *pcData,
                                         dm_in size_t uLen, dm_out dv_error_st *pstErr);
void dv_plat_unlink(dm_in const char *pcPath);
void dv_plat_rm_rf(dm_in const char *pcPath);
bool_t dv_plat_is_windows(void);

/* 同步子进程执行（DM 局部 dm_loop_st + dm_spawn，SIGTERM->2s->SIGKILL + 关管道防僵尸） */
typedef struct
{
  const char *pcFile;
  const char *const *ppcArgv;
  const char *pcCwd;
  const char *pcStdinData;
  size_t uStdinLen;
  uint32 u32TimeoutMs;
  size_t uMaxOutBytes;
} dv_spawn_cfg_st;

typedef struct
{
  int64 i64ExitCode;
  int iTermSignal;
  bool_t bTimedOut;
  dv_sb_st stStdout;
  dv_sb_st stStderr;
} dv_spawn_res_st;

void dv_spawn_res_free(dm_io dv_spawn_res_st *pstRes);
dv_err_code_et dv_plat_spawn_sync(dm_in const dv_spawn_cfg_st *pstCfg,
                                  dm_out dv_spawn_res_st *pstRes);

/* 流式 WAV chunk 头解析（绝不整文件读盘，防除零与截断越界） */
dv_err_code_et dv_plat_wav_seconds(dm_in const char *pcPath, dm_out double *pdSecOut,
                                   dm_out dv_error_st *pstErr);

/* ==========================================================================
 * 3. RFC 8259 JSON DOM（保留 INT/FLOAT 区分 + 原文数字词法 + Python 稳定序列化）
 * ========================================================================== */

typedef enum
{
  DV_JSON_NULL = 0,
  DV_JSON_BOOL = 1,
  DV_JSON_INT = 2,
  DV_JSON_FLOAT = 3,
  DV_JSON_STR = 4,
  DV_JSON_ARR = 5,
  DV_JSON_OBJ = 6
} dv_json_type_et;

typedef struct dv_json dv_json_st;

typedef struct
{
  char *pcKey;
  dv_json_st *pstVal;
} dv_json_kv_st;

struct dv_json
{
  dv_json_type_et eType;
  size_t uStrLen;
  union
  {
    bool_t bVal;
    struct
    {
      int64 i64Val;
      double dVal;
      char acRaw[64]; /* 原始数字词法串，供台账严格正则校验（与解析缓冲 64B 对齐） */
    } stNum;
    char *pcStr;
    struct
    {
      dv_json_st **ppstItems;
      size_t uLen;
      size_t uCap;
    } stArr;
    struct
    {
      dv_json_kv_st *pstItems;
      size_t uLen;
      size_t uCap;
    } stObj;
  } u;
};

dv_json_st *dv_json_new_null(void);
dv_json_st *dv_json_new_bool(dm_in bool_t bVal);
dv_json_st *dv_json_new_int(dm_in int64 i64Val);
dv_json_st *dv_json_new_float(dm_in double dVal);
dv_json_st *dv_json_new_str(dm_in const char *pcStr);
dv_json_st *dv_json_new_str_n(dm_in const char *pcStr, dm_in size_t uLen);
dv_json_st *dv_json_new_arr(void);
dv_json_st *dv_json_new_obj(void);
dv_json_st *dv_json_clone(dm_in const dv_json_st *pstNode);
void dv_json_free(dm_io dv_json_st *pstNode);

dv_err_code_et dv_json_arr_push(dm_io dv_json_st *pstArr, dm_in dv_json_st *pstVal);
dv_err_code_et dv_json_obj_set(dm_io dv_json_st *pstObj, dm_in const char *pcKey,
                               dm_in dv_json_st *pstVal);
bool_t dv_json_obj_del(dm_io dv_json_st *pstObj, dm_in const char *pcKey);
const dv_json_st *dv_json_obj_get(dm_in const dv_json_st *pstObj, dm_in const char *pcKey);
dv_json_st *dv_json_obj_get_mut(dm_io dv_json_st *pstObj, dm_in const char *pcKey);

dv_err_code_et dv_json_parse(dm_in const char *pcText, dm_out dv_json_st **ppstOut,
                             dm_out dv_error_st *pstErr);
dv_err_code_et dv_json_parse_file(dm_in const char *pcPath, dm_in size_t uMaxBytes,
                                  dm_out dv_json_st **ppstOut, dm_out dv_error_st *pstErr);
dv_err_code_et dv_json_serialize(dm_in const dv_json_st *pstNode, dm_out dv_sb_st *pstOut);
dv_err_code_et dv_json_serialize_py(dm_in const dv_json_st *pstNode, dm_in bool_t bRoundSegFloats,
                                    dm_out dv_sb_st *pstOut);

/* 便捷读写助手 */
const char *dv_jget_str(dm_in const dv_json_st *pstObj, dm_in const char *pcKey);
bool_t dv_jget_bool(dm_in const dv_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bDef);
bool_t dv_jget_num(dm_in const dv_json_st *pstObj, dm_in const char *pcKey, dm_out double *pdOut);
bool_t dv_jget_i64(dm_in const dv_json_st *pstObj, dm_in const char *pcKey, dm_out int64 *pi64Out);
void dv_jset_str(dm_io dv_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal);
void dv_jset_int(dm_io dv_json_st *pstObj, dm_in const char *pcKey, dm_in int64 i64Val);
void dv_jset_num(dm_io dv_json_st *pstObj, dm_in const char *pcKey, dm_in double dVal);
void dv_jset_bool(dm_io dv_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bVal);

/* ==========================================================================
 * 4. 6 个内置确定性模块接口
 * ========================================================================== */

/* 模块 2：禁用源素材/动作黑名单（DM <dm/rbtree.h> 256 槽块池，vid_blacklist.c） */
typedef struct dv_bl_node
{
  dm_rb_node_st stRb;
  char *pcKey;
} dv_bl_node_st;

typedef struct dv_bl_chunk
{
  struct dv_bl_chunk *pstNext;
  dv_bl_node_st astSlots[256];
  size_t uUsed;
} dv_bl_chunk_st;

typedef struct
{
  dm_rb_root_st stSrcRoot;
  dm_rb_root_st stActRoot;
  dv_bl_chunk_st *pstChunks;
  size_t uSrcCount;
  size_t uActCount;
} dv_blacklist_st;

void dv_bl_init(dm_out dv_blacklist_st *pstBl);
void dv_bl_free(dm_io dv_blacklist_st *pstBl);
dv_err_code_et dv_bl_load_file(dm_io dv_blacklist_st *pstBl, dm_in const char *pcPath,
                               dm_out dv_error_st *pstErr);
bool_t dv_bl_hit_source(dm_in const dv_blacklist_st *pstBl, dm_in const char *pcVal);
bool_t dv_bl_hit_action(dm_in const dv_blacklist_st *pstBl, dm_in const char *pcVal);
dv_err_code_et dv_bl_scan_json(dm_in const dv_blacklist_st *pstBl, dm_in const dv_json_st *pstDoc,
                               dm_io dv_json_st *pstFindings, dm_out size_t *puHitsOut);
dv_err_code_et dv_mod_blacklist(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                                dm_out dv_error_st *pstErr);

/* 模块 1：A-roll EDL 5 项硬规则 + edl_sha（vid_aroll.c） */
dv_err_code_et dv_edl_sha_from_json(dm_in const dv_json_st *pstEdl, dm_out char acSha13[13],
                                    dm_out dv_error_st *pstErr);
dv_err_code_et dv_edl_sha_file(dm_in const char *pcEdlPath, dm_out char acSha13[13],
                               dm_out dv_error_st *pstErr);
dv_err_code_et dv_aroll_eval_doc(dm_in const dv_json_st *pstEdl, dm_in const dv_blacklist_st *pstBl,
                                 dm_in const dv_json_st *pstActionIdx,
                                 dm_in bool_t bCheckCrossBlock, dm_io dv_json_st *pstFindings);
dv_err_code_et dv_mod_aroll(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                            dm_out dv_error_st *pstErr);

/* 模块 3：字幕解析 + 去标点 Diff + 达芬奇纯数字名 + 停留时长（vid_sub_diff.c） */
dv_err_code_et dv_sub_check_numeric_images(dm_in const char *pcDir, dm_in const dv_sv_st *pstFiles,
                                           dm_io dv_json_st *pstFindings);
dv_err_code_et dv_sub_diff_texts(dm_in const char *pcExpect, dm_in const char *pcActual,
                                 dm_in const char *pcLabel, dm_io dv_json_st *pstFindings);
dv_err_code_et dv_sub_load_script_text(dm_in const char *pcPath, dm_out dv_sb_st *pstOut,
                                       dm_out dv_error_st *pstErr);
dv_err_code_et dv_sub_load_tts_text(dm_in const char *pcPath, dm_out dv_sb_st *pstOut,
                                    dm_out dv_error_st *pstErr);
dv_err_code_et dv_mod_sub_diff(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                               dm_out dv_error_st *pstErr);

/* 模块 4：跨岗交接 Linter（vid_handoff.c） */
dv_err_code_et dv_mod_handoff(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                              dm_out dv_error_st *pstErr);

/* 模块 5：付费生成台账三核对 + S8 发布包 6 件套（vid_ledger.c） */
dv_err_code_et dv_ledger_check_file(dm_in const char *pcPath, dm_out dv_json_st **ppstOut,
                                    dm_out dv_error_st *pstErr);
dv_err_code_et dv_release_pack_check(dm_in const char *pcPath, dm_out dv_json_st **ppstOut,
                                     dm_out dv_error_st *pstErr);
dv_err_code_et dv_mod_ledger(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                             dm_out dv_error_st *pstErr);

/* 模块 7：S4-S8 总控（vid_gate.c） */
dv_err_code_et dv_mod_gate(dm_in const dv_json_st *pstArgs, dm_in const char *pcActorId,
                           dm_out dv_json_st **ppstOut, dm_out dv_error_st *pstErr);
dv_err_code_et dv_mod_reports(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                              dm_out dv_error_st *pstErr);

/* 模块 8：外部重算法受控编排与只读 ffmpeg 探测（vid_spawn.c） */
typedef struct
{
  bool_t bHasLufs;
  double dLufs;
  bool_t bHasPeak;
  double dPeak;
  bool_t bBlackOk;
  size_t uLoneBlackCount;
  size_t uLongBlackCount;
  char acBlackDesc[256];
} dv_media_probe_res_st;

dv_err_code_et dv_media_probe_run(dm_in const char *pcMediaPath, dm_in const char *pcProjectsRoot,
                                  dm_out dv_media_probe_res_st *pstOut, dm_out dv_error_st *pstErr);
dv_err_code_et dv_mod_external(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                               dm_out dv_error_st *pstErr);

/* 本地 HTTP 服务壳（vid_http.c） */
typedef struct
{
  uint16 u16Port;
  const char *pcProjectsRoot;
  const dv_sv_st *pstScriptsRoots;
  bool_t bExitOnStdinEof;
} dv_http_opt_st;

dv_err_code_et dv_http_token_path(dm_in uint16 u16Port, dm_out dv_sb_st *pstOut);
dv_err_code_et dv_http_token_read(dm_in uint16 u16Port, dm_out dv_sb_st *pstTokOut,
                                  dm_out dv_error_st *pstErr);
dv_err_code_et dv_http_serve_run(dm_in const dv_http_opt_st *pstOpt, dm_out dv_error_st *pstErr);

#ifdef __cplusplus
}
#endif

#endif /* DV_INTERNAL_H */
