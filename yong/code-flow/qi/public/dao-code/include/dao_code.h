/**
 ******************************************************************************
 * @file    dao_code.h
 * @author  dao-code
 * @version 0.1.0
 * @brief   dao-code 唯一公开契约头（零 OS 头、零 <uv.h>、零 mbedtls 头、参数 <= 5）。
 ******************************************************************************
 */
#ifndef DAO_CODE_H
#define DAO_CODE_H

#include <dm/type.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define DC_VERSION_STR "0.1.0"

/* ==========================================================================
 * 1. DM SLUB 业务内存标签（独占 430..439）
 * ========================================================================== */

typedef enum
{
  DC_MEM_TAG_UTIL = 430,    /* dc_sb_st / 切片 / 动态数组 */
  DC_MEM_TAG_JSON = 431,    /* JSON DOM 节点 */
  DC_MEM_TAG_STORE = 432,   /* JSONL 事件缓冲与 256 槽红黑树索引池 */
  DC_MEM_TAG_SCOPE = 433,   /* Project / Stage 作用域表 */
  DC_MEM_TAG_DOC = 434,     /* 文档 / 批注 / 归档快照状态 */
  DC_MEM_TAG_TC = 435,      /* 测试用例 / 回归轮次 / 实测结果 */
  DC_MEM_TAG_TRACKER = 436, /* 问题单与状态流转审计 */
  DC_MEM_TAG_GATE = 437,    /* 外部命令执行与证据汇总 */
  DC_MEM_TAG_SYNC = 438,    /* dm_link mTLS 同步会话与帧缓冲 */
  DC_MEM_TAG_HTTP = 439     /* 本地 HTTP 服务连接与请求缓冲 */
} dc_mem_tag_et;

/* ==========================================================================
 * 2. 错误模型
 * ========================================================================== */

typedef enum
{
  DC_ERR_OK = 0,        /* HTTP 200 | CLI exit 0 */
  DC_ERR_ARGS = 1,      /* HTTP 400 | CLI exit 1（参数非法/空证据/FAIL 缺挂单） */
  DC_ERR_AUTH = 2,      /* HTTP 401 | CLI exit 1（口令无效） */
  DC_ERR_FORBIDDEN = 3, /* HTTP 403 | CLI exit 1（越权/非法 Host/CORS） */
  DC_ERR_NOT_FOUND = 4, /* HTTP 404 | CLI exit 1（项目/分期/实体不存在） */
  DC_ERR_CONFLICT = 5,  /* HTTP 409 | CLI exit 1（OPEN 批注/未 APPROVED/锁期/跳级/复发缺项） */
  DC_ERR_IO = 6         /* HTTP 500 | CLI exit 2（磁盘/锁超时/子进程/网络错） */
} dc_err_code_et;

typedef struct
{
  dc_err_code_et eCode;
  char acCode[24];
  char acMessage[512];
  char acHint[512];
} dc_error_st;

/* ==========================================================================
 * 3. 变长字符串缓冲区（所有输出统一走 DM SLUB DC_MEM_TAG_UTIL）
 * ========================================================================== */

typedef struct
{
  char *pcData;
  size_t uLen;
  size_t uCap;
} dc_sb_st;

void dc_sb_init(dm_out dc_sb_st *pstSb);
void dc_sb_free(dm_io dc_sb_st *pstSb);
void dc_sb_clear(dm_io dc_sb_st *pstSb);
dc_err_code_et dc_sb_append(dm_io dc_sb_st *pstSb, dm_in const char *pcStr);
dc_err_code_et dc_sb_append_n(dm_io dc_sb_st *pstSb, dm_in const char *pcData, dm_in size_t uLen);

/* ==========================================================================
 * 4. 统一上下文与唯一核心调用入口
 * ========================================================================== */

typedef struct dc_ctx dc_ctx_st;

typedef struct
{
  dc_ctx_st *pstCtx;
  const char *pcActorId;  /* 操作者身份（如 "dev·alpha" / "qa·beta" / "user"） */
  const char *pcAction;   /* 统一操作名（如 "doc.archive" / "tc.result_record"） */
  const char *pcArgsJson; /* JSON 对象入参（NULL 或 "" 等价 "{}"） */
} dc_call_req_st;

void dc_mem_init(void);
void dc_err_clear(dm_out dc_error_st *pstErr);
const char *dc_err_code_str(dm_in dc_err_code_et eCode);

dc_err_code_et dc_ctx_open(dm_in const char *pcDataDir, dm_out dc_ctx_st **ppstOut,
                           dm_out dc_error_st *pstErr);
void dc_ctx_free(dm_io dc_ctx_st *pstCtx);

dc_err_code_et dc_call(dm_in const dc_call_req_st *pstReq, dm_out dc_sb_st *pstOutJson,
                       dm_out dc_error_st *pstErr);

#ifdef __cplusplus
}
#endif

#endif /* DAO_CODE_H */
