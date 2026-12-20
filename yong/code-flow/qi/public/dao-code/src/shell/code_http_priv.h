/**
 ******************************************************************************
 * @file    code_http_priv.h
 * @author  dao-code
 * @version 0.1.0
 * @brief   本地 HTTP 壳私有契约：图片附件上传、魔数校验与安全读取响应结构。
 ******************************************************************************
 */
#ifndef CODE_HTTP_PRIV_H
#define CODE_HTTP_PRIV_H

#include "dc_internal.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define DC_HTTP_MAX_UPLOAD_RAW ((size_t)10u * 1024u * 1024u)
#define DC_HTTP_MAX_UPLOAD_BODY ((size_t)15u * 1024u * 1024u)

typedef struct
{
  int iStatus;
  char acContentType[64];
  bool_t bNoSniff;
  dc_sb_st stBody;
} dc_http_resp_st;

void dc_http_resp_init(dm_out dc_http_resp_st *pstResp);
void dc_http_resp_free(dm_io dc_http_resp_st *pstResp);

bool_t dc_http_handle_upload_route(dm_in const char *pcDataDir, dm_in const char *pcMethod,
                                   dm_in const char *pcPath, dm_in const dc_sb_st *pstReqBody,
                                   dm_out dc_http_resp_st *pstResp);

#ifdef __cplusplus
}
#endif

#endif /* CODE_HTTP_PRIV_H */
