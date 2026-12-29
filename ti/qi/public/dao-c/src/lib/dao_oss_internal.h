/**
 ******************************************************************************
 * @file    dao_oss_internal.h
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-144 Track B (G1228-021518) 三模式开源扫描内部扩展声明
 *          （隔离于 include/dao.h 之外，保持公共 ABI 零改动）。
 ******************************************************************************
 */

#ifndef DAO_LIB_DAO_OSS_INTERNAL_H
#define DAO_LIB_DAO_OSS_INTERNAL_H

#include "dao_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 三模式开源扫描布局 */
typedef enum dao_oss_layout
{
  DAO_OSS_LAYOUT_V5 = 0,          /* 严格存在 ti/config.toml 常规文件的 dao v5 仓 */
  DAO_OSS_LAYOUT_GENERIC_DAO = 1, /* 存在 config.toml 且存在 dao/fa/shu/qi/shi 任一层目录 */
  DAO_OSS_LAYOUT_EXTERNAL = 2     /* 非 dao 外部源码仓（全树扫描源码，包含 lib/） */
} dao_oss_layout_et;

/* 外部仓默认单文件扫描上限（4 MiB） */
#define DAO_OSS_DEFAULT_EXT_MAX_FILE_BYTES ((size_t)4u * 1024u * 1024u)

/* 扩展开源体检选项 */
typedef struct dao_oss_check_opt
{
  bool_t bIncludeTop;             /* dao 仓顶层治理文件开关（默认 DM_TRUE） */
  const dao_sv_st *pstTermsFiles; /* 可选额外私密词表路径（--terms-file，可重复） */
  const dao_sv_st *pstExcludes;   /* 可选额外排除目录或相对前缀（--exclude，可重复） */
  const dao_sv_st *pstIncludes;   /* 可选限定扫描子路径（--include，可重复） */
  size_t uMaxFileBytes;           /* 单文件最大字节数（0=v5/generic 不限，external 默认 4 MiB） */
} dao_oss_check_opt_st;

/* 扩展开源体检元数据 */
typedef struct dao_oss_ext_meta
{
  dao_oss_layout_et eLayout; /* 识别到的仓库布局模式 */
  size_t uBinarySkipped;     /* 跳过的二进制文件数 */
  size_t uOversizeSkipped;   /* 超出 max-file-bytes 阈值的文件数 */
} dao_oss_ext_meta_st;

/* 布局名字符串："v5" | "generic-dao" | "external" */
const char *dao_oss_layout_name(dm_in dao_oss_layout_et eLayout);

/* 严格判定目标目录布局（不触发扫描） */
dao_oss_layout_et dao_oss_detect_layout(dm_in const char *pcRoot);

/* 扩展三模式开源体检（支持 v5 / generic-dao / external 外部源码仓） */
dao_err_code_et dao_oss_check_ex(dm_in const char *pcRoot,
                                 dm_in const dao_oss_check_opt_st *pstOpt,
                                 dm_out dao_oss_report_st *pstOut,
                                 dm_out dao_oss_ext_meta_st *pstMeta,
                                 dm_out dao_error_st *pstErr);

#ifdef __cplusplus
}
#endif

#endif /* DAO_LIB_DAO_OSS_INTERNAL_H */
