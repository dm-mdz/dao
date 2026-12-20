/**
 ******************************************************************************
 * @file    dao_video.h
 * @author  dao-video
 * @version 0.1.0
 * @brief   dao-video 唯一公开契约头（仅依赖 <dm/type.h>，零 OS/<uv.h> 泄露）。
 ******************************************************************************
 */
#ifndef DAO_VIDEO_H
#define DAO_VIDEO_H

#include <dm/type.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define DV_VERSION_STR "0.1.0"

/* ==========================================================================
 * 1. DM SLUB 业务内存标签（独占 450..459）
 * ========================================================================== */

typedef enum
{
  DV_MEM_TAG_UTIL = 450,      /* dv_sb_st / 切片 / 动态数组 */
  DV_MEM_TAG_JSON = 451,      /* JSON DOM 节点 */
  DV_MEM_TAG_GATE = 452,      /* S4-S8 总控上下文与报告行 */
  DV_MEM_TAG_AROLL = 453,     /* EDL 片段表与动作库索引 */
  DV_MEM_TAG_BLACKLIST = 454, /* <dm/rbtree.h> 禁用源素材节点池 */
  DV_MEM_TAG_SUB = 455,       /* 字幕解析条目、UTF-8 码点缓冲与 Diff 表 */
  DV_MEM_TAG_HANDOFF = 456,   /* 交接单解析与模糊词词表 */
  DV_MEM_TAG_LEDGER = 457,    /* 授权/请求台账与发布包清单 */
  DV_MEM_TAG_SPAWN = 458,     /* 外部脚本 argv / 输出捕获缓冲 */
  DV_MEM_TAG_HTTP = 459       /* 本地 HTTP 连接与请求缓冲 */
} dv_mem_tag_et;

/* ==========================================================================
 * 2. 错误模型
 * ========================================================================== */

typedef enum
{
  DV_ERR_OK = 0,        /* HTTP 200 | CLI exit 0（门禁通过，或带凭证 --warn-only） */
  DV_ERR_ARGS = 1,      /* HTTP 400 | CLI exit 2（参数非法/缺 --user-quote/格式损坏） */
  DV_ERR_AUTH = 2,      /* HTTP 401 | CLI exit 2（HTTP 口令无效） */
  DV_ERR_FORBIDDEN = 3, /* HTTP 403 | CLI exit 2（非法 Host/CORS/路径穿越/脚本越界） */
  DV_ERR_NOT_FOUND = 4, /* HTTP 404 | CLI exit 2（工程目录/文件/外部脚本不存在） */
  DV_ERR_GATE_FAIL = 5, /* HTTP 422 | CLI exit 1（确定性门禁不通过或外部脚本失败） */
  DV_ERR_IO = 6         /* HTTP 500 | CLI exit 2（磁盘/锁超时/子进程启动异常） */
} dv_err_code_et;

typedef struct
{
  dv_err_code_et eCode;
  char acCode[24];
  char acMessage[512];
  char acHint[512];
} dv_error_st;

/* ==========================================================================
 * 3. 变长字符串缓冲区（统一走 DM SLUB DV_MEM_TAG_UTIL）
 * ========================================================================== */

typedef struct
{
  char *pcData;
  size_t uLen;
  size_t uCap;
} dv_sb_st;

void dv_sb_init(dm_out dv_sb_st *pstSb);
void dv_sb_free(dm_io dv_sb_st *pstSb);
void dv_sb_clear(dm_io dv_sb_st *pstSb);
dv_err_code_et dv_sb_append(dm_io dv_sb_st *pstSb, dm_in const char *pcStr);
dv_err_code_et dv_sb_append_n(dm_io dv_sb_st *pstSb, dm_in const char *pcData, dm_in size_t uLen);

/* ==========================================================================
 * 4. 唯一核心调用入口
 * ========================================================================== */

typedef struct
{
  const char *pcAction;   /* gate/aroll/blacklist/sub_diff/handoff/ledger/external/reports */
  const char *pcActorId;  /* 调用者标识（审计留痕） */
  const char *pcArgsJson; /* JSON 对象入参（NULL 或 "" 等价 "{}"） */
} dv_call_req_st;

void dv_mem_init(void);
void dv_err_clear(dm_out dv_error_st *pstErr);
const char *dv_err_code_str(dm_in dv_err_code_et eCode);
int dv_err_exit_code(dm_in dv_err_code_et eCode);

dv_err_code_et dv_call(dm_in const dv_call_req_st *pstReq, dm_out dv_sb_st *pstOutJson,
                       dm_out dv_error_st *pstErr);

#ifdef __cplusplus
}
#endif

#endif /* DAO_VIDEO_H */
