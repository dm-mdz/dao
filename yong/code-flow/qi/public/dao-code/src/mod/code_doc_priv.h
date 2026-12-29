/**
 ******************************************************************************
 * @file    code_doc_priv.h
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 2 私有契约：文档状态结构、加载/序列化、目录扫描与 3 级划词重锚。
 ******************************************************************************
 */
#ifndef CODE_DOC_PRIV_H
#define CODE_DOC_PRIV_H

#include "dc_internal.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define DC_DOC_MAX_READ_BYTES ((size_t)4u * 1024u * 1024u)
#define DC_DOC_MAX_CTX_BYTES 128u
#define DC_DOC_MAX_NOTE_BYTES 500u

typedef enum
{
  DC_DL_DRAFT = 0,
  DC_DL_IN_REVIEW = 1,
  DC_DL_APPROVED = 2,
  DC_DL_ARCHIVED = 3
} dc__doc_life_et;

typedef enum
{
  DC_THR_OPEN = 0,
  DC_THR_RESOLVED = 1,
  DC_THR_VERIFIED = 2
} dc__thr_status_et;

typedef struct
{
  char *pcDocId;
  char *pcDocType;
  char *pcRelPath;
  char *pcTitle;
  int64 i64Version;
  dc__doc_life_et eLife;
  uint32 u32OpenThreads;
  uint32 u32ArchiveCount;
  dc_sv_st stReqIds;
  dc_json_st *pstLastChangeImpact;
} dc__doc_st;

typedef struct
{
  char *pcAuthor;
  char *pcComment;
  int64 i64Ts;
} dc__reply_st;

typedef struct
{
  char *pcThreadId;
  char *pcDocId;
  char *pcQuote;
  char *pcPrefix;
  char *pcSuffix;
  int64 i64OccIndex;
  char *pcDocHash;
  char *pcAnchorState;
  int64 i64LineStart;
  int64 i64LineEnd;
  char *pcComment;
  char *pcAuthor;
  dc__thr_status_et eStatus;
  int64 i64ResolvedAt;
  int64 i64VerifiedAt;
  dc__reply_st *pstReplies;
  size_t uReplyLen;
  size_t uReplyCap;
} dc__thread_st;

typedef struct
{
  char *pcArchiveId;
  char *pcDocId;
  int64 i64Version;
  char *pcSha256;
  char *pcSnapName;
  char *pcNote;
  char *pcActor;
  int64 i64Ts;
} dc__archive_st;

typedef struct
{
  dc__doc_st *pstDocs;
  size_t uDocLen;
  size_t uDocCap;
  dc_idx_st stDocIdx;
  dc__thread_st *pstThreads;
  size_t uThrLen;
  size_t uThrCap;
  dc_idx_st stThrIdx;
  dc__archive_st *pstArchives;
  size_t uArcLen;
  size_t uArcCap;
  dc_idx_st stArcIdx;
  uint64 u64LastSeq;
} dc__doc_state_st;

bool_t dc_doc_type_valid(dm_in const char *pcType);
const char *dc__doc_life_str(dm_in dc__doc_life_et eL);
const char *dc__thr_status_str(dm_in dc__thr_status_et eSt);
void dc__doc_state_init(dm_out dc__doc_state_st *pstS);
void dc__doc_state_free(dm_io dc__doc_state_st *pstS);
dc_err_code_et dc__doc_load(dm_in const char *pcStageDir, dm_out dc__doc_state_st *pstOut,
                            dm_out dc_error_st *pstErr);
dc_json_st *dc__doc_to_json(dm_in const dc__doc_st *pstD);
dc_json_st *dc__thread_to_json(dm_in const dc__thread_st *pstT);

dc_err_code_et dc__doc_scan(dm_in const dc_exec_ctx_st *pstExec, dm_in const dc_json_st *pstArgs,
                            dm_in const dc_stage_info_st *pstStInfo, dm_out dc_json_st **ppstOut,
                            dm_out dc_error_st *pstErr);
dc_err_code_et dc__doc_read(dm_in const dc_json_st *pstArgs,
                            dm_in const dc_stage_info_st *pstStInfo, dm_out dc_json_st **ppstOut,
                            dm_out dc_error_st *pstErr);

#ifdef __cplusplus
}
#endif

#endif /* CODE_DOC_PRIV_H */
