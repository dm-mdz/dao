/**
 ******************************************************************************
 * @file    code_http_upload.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   本地 HTTP 附件上传（严格 Base64 + PNG/JPEG/WebP 魔数强检）与 realpath 安全读取。
 ******************************************************************************
 */

#include "code_http_priv.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* tolower */
#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / strncmp / strlen / memcmp / memcpy / strrchr */

void dc_http_resp_init(dm_out dc_http_resp_st *pstResp)
{
  memset(pstResp, 0, sizeof(*pstResp));
  pstResp->iStatus = 200;
  (void)snprintf(pstResp->acContentType, sizeof(pstResp->acContentType),
                 "application/json; charset=utf-8");
  dc_sb_init(&pstResp->stBody);
  return;
}

void dc_http_resp_free(dm_io dc_http_resp_st *pstResp)
{
  dc_sb_free(&pstResp->stBody);
  memset(pstResp, 0, sizeof(*pstResp));
  return;
}

static void dc__up_set_json_err(dm_out dc_http_resp_st *pstResp, dm_in int iStatus,
                                dm_in const char *pcCode, dm_in const char *pcMsg)
{
  dc_json_st *pstObj = dc_json_new_obj();

  pstResp->iStatus = iStatus;
  pstResp->bNoSniff = DM_FALSE;
  (void)snprintf(pstResp->acContentType, sizeof(pstResp->acContentType),
                 "application/json; charset=utf-8");
  dc_sb_clear(&pstResp->stBody);
  if (NULL != pstObj)
  {
    dc_jset_bool(pstObj, "ok", DM_FALSE);
    dc_jset_str(pstObj, "code", pcCode);
    dc_jset_str(pstObj, "message", pcMsg);
    (void)dc_json_serialize(pstObj, DM_FALSE, &pstResp->stBody);
    dc_json_free(pstObj);
  }
  return;
}

/* ==========================================================================
 * 1. 严格 Base64 校验解码与真实图片魔数检测
 * ========================================================================== */

static int dc__b64_val(dm_in unsigned char ucCh)
{
  if ((ucCh >= 'A') && (ucCh <= 'Z'))
  {
    return (int)(ucCh - 'A');
  }
  if ((ucCh >= 'a') && (ucCh <= 'z'))
  {
    return (int)(ucCh - 'a') + 26;
  }
  if ((ucCh >= '0') && (ucCh <= '9'))
  {
    return (int)(ucCh - '0') + 52;
  }
  if ('+' == ucCh)
  {
    return 62;
  }
  if ('/' == ucCh)
  {
    return 63;
  }
  return -1;
}

static const char *dc__strip_data_uri(dm_in const char *pcRaw, dm_out bool_t *pbValid)
{
  static const char *const s_apcPrefixes[] = {
      "data:image/png;base64,",
      "data:image/jpeg;base64,",
      "data:image/jpg;base64,",
      "data:image/webp;base64,",
  };
  size_t uIdx = 0u;

  *pbValid = DM_TRUE;
  if (0 != strncmp(pcRaw, "data:", 5u))
  {
    return pcRaw;
  }
  for (uIdx = 0u; uIdx < (sizeof(s_apcPrefixes) / sizeof(s_apcPrefixes[0])); uIdx++)
  {
    size_t uPLen = strlen(s_apcPrefixes[uIdx]);
    if (0 == strncmp(pcRaw, s_apcPrefixes[uIdx], uPLen))
    {
      return pcRaw + uPLen;
    }
  }
  *pbValid = DM_FALSE;
  return pcRaw;
}

static int dc__b64_decode_strict(dm_in const char *pcIn, dm_out uint8 **ppu8Out,
                                 dm_out size_t *puOutLen)
{
  size_t uLen = strlen(pcIn);
  size_t uPad = 0u;
  size_t uOutLen = 0u;
  uint8 *pu8Buf = NULL;
  size_t uInIdx = 0u;
  size_t uOutIdx = 0u;

  *ppu8Out = NULL;
  *puOutLen = 0u;
  if ((0u == uLen) || (0u != (uLen % 4u)))
  {
    return 400;
  }
  if ('=' == pcIn[uLen - 1u])
  {
    uPad++;
    if ('=' == pcIn[uLen - 2u])
    {
      uPad++;
    }
  }
  uOutLen = ((uLen / 4u) * 3u) - uPad;
  if (0u == uOutLen)
  {
    return 400;
  }
  if (uOutLen > DC_HTTP_MAX_UPLOAD_RAW)
  {
    return 413;
  }
  pu8Buf = (uint8 *)dc_mem_alloc(uOutLen, DC_MEM_TAG_HTTP);
  if (NULL == pu8Buf)
  {
    return 500;
  }
  for (uInIdx = 0u; uInIdx < uLen; uInIdx += 4u)
  {
    bool_t bLast = ((uInIdx + 4u) == uLen) ? DM_TRUE : DM_FALSE;
    int iV0 = dc__b64_val((unsigned char)pcIn[uInIdx]);
    int iV1 = dc__b64_val((unsigned char)pcIn[uInIdx + 1u]);
    int iV2 =
        ((DM_TRUE == bLast) && (uPad >= 2u)) ? 0 : dc__b64_val((unsigned char)pcIn[uInIdx + 2u]);
    int iV3 =
        ((DM_TRUE == bLast) && (uPad >= 1u)) ? 0 : dc__b64_val((unsigned char)pcIn[uInIdx + 3u]);
    uint32 u32Trip = 0u;

    if ((iV0 < 0) || (iV1 < 0) || (iV2 < 0) || (iV3 < 0))
    {
      dc_mem_free(pu8Buf);
      return 400;
    }
    if ((DM_TRUE == bLast) && (2u == uPad) && (0 != (iV1 & 0x0F)))
    {
      dc_mem_free(pu8Buf);
      return 400;
    }
    if ((DM_TRUE == bLast) && (1u == uPad) && (0 != (iV2 & 0x03)))
    {
      dc_mem_free(pu8Buf);
      return 400;
    }
    u32Trip = ((uint32)iV0 << 18u) | ((uint32)iV1 << 12u) | ((uint32)iV2 << 6u) | (uint32)iV3;
    pu8Buf[uOutIdx++] = (uint8)((u32Trip >> 16u) & 0xFFu);
    if ((DM_FALSE == bLast) || (uPad < 2u))
    {
      pu8Buf[uOutIdx++] = (uint8)((u32Trip >> 8u) & 0xFFu);
    }
    if ((DM_FALSE == bLast) || (0u == uPad))
    {
      pu8Buf[uOutIdx++] = (uint8)(u32Trip & 0xFFu);
    }
  }
  *ppu8Out = pu8Buf;
  *puOutLen = uOutIdx;
  return 200;
}

static const char *dc__detect_image_ext(dm_in const uint8 *pu8Data, dm_in size_t uLen)
{
  static const uint8 s_au8Png[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};

  if ((uLen >= 8u) && (0 == memcmp(pu8Data, s_au8Png, 8u)))
  {
    return "png";
  }
  if ((uLen >= 3u) && (0xFFu == pu8Data[0]) && (0xD8u == pu8Data[1]) && (0xFFu == pu8Data[2]))
  {
    return "jpg";
  }
  if ((uLen >= 12u) && (0 == memcmp(pu8Data, "RIFF", 4u)) &&
      (0 == memcmp(pu8Data + 8u, "WEBP", 4u)))
  {
    return "webp";
  }
  return NULL;
}

static const char *dc__upload_mime_by_name(dm_in const char *pcName)
{
  const char *pcDot = strrchr(pcName, '.');
  char acExt[12];
  size_t uIdx = 0u;

  if (NULL == pcDot)
  {
    return NULL;
  }
  for (uIdx = 0u; (uIdx + 1u < sizeof(acExt)) && ('\0' != pcDot[uIdx]); uIdx++)
  {
    acExt[uIdx] = (char)tolower((unsigned char)pcDot[uIdx]);
  }
  acExt[uIdx] = '\0';
  if (0 == strcmp(acExt, ".png"))
  {
    return "image/png";
  }
  if ((0 == strcmp(acExt, ".jpg")) || (0 == strcmp(acExt, ".jpeg")))
  {
    return "image/jpeg";
  }
  if (0 == strcmp(acExt, ".webp"))
  {
    return "image/webp";
  }
  return NULL;
}

/* ==========================================================================
 * 2. POST /api/uploads 与 GET /api/uploads/:file 处理实现
 * ========================================================================== */

static void dc__handle_upload_post(dm_in const char *pcDataDir, dm_in const dc_sb_st *pstReqBody,
                                   dm_out dc_http_resp_st *pstResp)
{
  dc_json_st *pstJson = NULL;
  dc_error_st stErr;
  const char *pcB64Raw = NULL;
  const char *pcPayload = NULL;
  bool_t bPrefixOk = DM_TRUE;
  uint8 *pu8Raw = NULL;
  size_t uRawLen = 0u;
  int iDecRc = 0;
  const char *pcExt = NULL;
  uint8 au8Rand[4] = {0u, 0u, 0u, 0u};
  char acName[64];
  char acUrl[96];
  char acSha65[65];
  dc_sb_st stUpDir;
  dc_sb_st stFilePath;

  dc_err_clear(&stErr);
  if ((NULL == pstReqBody) || (NULL == pstReqBody->pcData) || (0u == pstReqBody->uLen))
  {
    dc__up_set_json_err(pstResp, 400, "args", "request body is required");
    return;
  }
  if (DC_ERR_OK != dc_json_parse(pstReqBody->pcData, pstReqBody->uLen, &pstJson, &stErr))
  {
    dc__up_set_json_err(pstResp, 400, "args", "invalid JSON body");
    return;
  }
  if ((NULL == pstJson) || (DC_JSON_OBJ != pstJson->eType))
  {
    dc_json_free(pstJson);
    dc__up_set_json_err(pstResp, 400, "args", "request body must be JSON object");
    return;
  }
  pcB64Raw = dc_jget_str(pstJson, "data_base64");
  if ((NULL == pcB64Raw) || ('\0' == pcB64Raw[0]))
  {
    dc_json_free(pstJson);
    dc__up_set_json_err(pstResp, 400, "args", "data_base64 is required");
    return;
  }
  pcPayload = dc__strip_data_uri(pcB64Raw, &bPrefixOk);
  if (DM_FALSE == bPrefixOk)
  {
    dc_json_free(pstJson);
    dc__up_set_json_err(pstResp, 400, "args", "unsupported data URI image prefix");
    return;
  }
  iDecRc = dc__b64_decode_strict(pcPayload, &pu8Raw, &uRawLen);
  dc_json_free(pstJson);
  if (200 != iDecRc)
  {
    dc__up_set_json_err(pstResp, iDecRc, (413 == iDecRc) ? "payload_too_large" : "args",
                        (413 == iDecRc) ? "decoded image exceeds 10 MiB limit"
                                        : "invalid base64 payload");
    return;
  }
  pcExt = dc__detect_image_ext(pu8Raw, uRawLen);
  if (NULL == pcExt)
  {
    dc_mem_free(pu8Raw);
    dc__up_set_json_err(pstResp, 400, "args", "unsupported image magic (only PNG/JPEG/WebP)");
    return;
  }
  if ((DC_ERR_OK != dc_plat_sha256_buf_hex(pu8Raw, uRawLen, acSha65)) ||
      (DC_ERR_OK != dc_plat_random_bytes(au8Rand, sizeof(au8Rand))))
  {
    dc_mem_free(pu8Raw);
    dc__up_set_json_err(pstResp, 500, "io", "failed to hash or generate upload filename");
    return;
  }
  (void)snprintf(acName, sizeof(acName), "%lld-%02x%02x%02x%02x.%s", (long long)dc_plat_now_ms(),
                 (unsigned int)au8Rand[0], (unsigned int)au8Rand[1], (unsigned int)au8Rand[2],
                 (unsigned int)au8Rand[3], pcExt);
  (void)snprintf(acUrl, sizeof(acUrl), "/api/uploads/%s", acName);

  dc_sb_init(&stUpDir);
  dc_sb_init(&stFilePath);
  if ((DC_ERR_OK != dc_plat_path_join(&stUpDir, pcDataDir, "uploads")) ||
      (DM_OK != dm_fs_mkdir_p(stUpDir.pcData, 0755)) ||
      (DC_ERR_OK != dc_plat_path_join(&stFilePath, stUpDir.pcData, acName)) ||
      (DM_OK != dm_fs_write_atomic(stFilePath.pcData, pu8Raw, uRawLen, 0644)))
  {
    dc_sb_free(&stFilePath);
    dc_sb_free(&stUpDir);
    dc_mem_free(pu8Raw);
    dc__up_set_json_err(pstResp, 500, "io", "failed to persist uploaded image");
    return;
  }
  dc_sb_free(&stFilePath);
  dc_sb_free(&stUpDir);
  dc_mem_free(pu8Raw);

  {
    dc_json_st *pstWrap = dc_json_new_obj();
    dc_json_st *pstRes = dc_json_new_obj();
    const dc_jpack_field_st astR[] = {
        DC_JP_S("url", acUrl),
        DC_JP_S("file", acName),
        DC_JP_I("size", (int64)uRawLen),
        DC_JP_S("sha256", acSha65),
    };
    (void)dc_jpack(pstRes, astR, sizeof(astR) / sizeof(astR[0]));
    dc_jset_bool(pstWrap, "ok", DM_TRUE);
    (void)dc_json_obj_set(pstWrap, "result", pstRes);
    pstResp->iStatus = 200;
    pstResp->bNoSniff = DM_FALSE;
    dc_sb_clear(&pstResp->stBody);
    (void)dc_json_serialize(pstWrap, DM_FALSE, &pstResp->stBody);
    dc_json_free(pstWrap);
  }
  return;
}

static bool_t dc__url_decode_upload_seg(dm_in const char *pcRaw, dm_out dc_sb_st *pstOut)
{
  size_t uIdx = 0u;
  size_t uLen = strlen(pcRaw);

  dc_sb_clear(pstOut);
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if ('%' == pcRaw[uIdx])
    {
      char cH = '\0';
      char cL = '\0';
      int iH = -1;
      int iL = -1;
      int iByte = 0;
      if ((uIdx + 2u) >= uLen)
      {
        return DM_FALSE;
      }
      cH = pcRaw[uIdx + 1u];
      cL = pcRaw[uIdx + 2u];
      iH = ((cH >= '0') && (cH <= '9'))
               ? (cH - '0')
               : (((cH >= 'a') && (cH <= 'f'))
                      ? (cH - 'a' + 10)
                      : (((cH >= 'A') && (cH <= 'F')) ? (cH - 'A' + 10) : -1));
      iL = ((cL >= '0') && (cL <= '9'))
               ? (cL - '0')
               : (((cL >= 'a') && (cL <= 'f'))
                      ? (cL - 'a' + 10)
                      : (((cL >= 'A') && (cL <= 'F')) ? (cL - 'A' + 10) : -1));
      if ((iH < 0) || (iL < 0))
      {
        return DM_FALSE;
      }
      iByte = (iH << 4) | iL;
      if ((0 == iByte) || (DC_ERR_OK != dc_sb_append_ch(pstOut, (char)iByte)))
      {
        return DM_FALSE;
      }
      uIdx += 2u;
      continue;
    }
    if (DC_ERR_OK != dc_sb_append_ch(pstOut, pcRaw[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dc__handle_upload_get(dm_in const char *pcDataDir, dm_in const char *pcRawSuffix,
                                  dm_out dc_http_resp_st *pstResp)
{
  dc_sb_st stName;
  dc_sb_st stUpDir;
  dc_sb_st stRealUp;
  dc_sb_st stJoin;
  dc_sb_st stRealFile;
  const char *pcMime = NULL;
  char *pcBuf = NULL;
  size_t uLen = 0u;

  dc_sb_init(&stName);
  if ((DM_FALSE == dc__url_decode_upload_seg(pcRawSuffix, &stName)) || (NULL == stName.pcData) ||
      (DM_FALSE == dc_id_valid_upload_name(stName.pcData)))
  {
    dc_sb_free(&stName);
    dc__up_set_json_err(pstResp, 403, "forbidden", "invalid upload filename");
    return;
  }
  pcMime = dc__upload_mime_by_name(stName.pcData);
  if (NULL == pcMime)
  {
    dc_sb_free(&stName);
    dc__up_set_json_err(pstResp, 403, "forbidden", "disallowed upload file extension");
    return;
  }
  dc_sb_init(&stUpDir);
  dc_sb_init(&stRealUp);
  dc_sb_init(&stJoin);
  dc_sb_init(&stRealFile);
  if (DC_ERR_OK != dc_plat_path_join(&stUpDir, pcDataDir, "uploads"))
  {
    dc__up_set_json_err(pstResp, 500, "io", "out of memory building upload path");
    goto cleanup;
  }
  if (DC_ERR_OK != dc_plat_realpath(stUpDir.pcData, &stRealUp))
  {
    dc__up_set_json_err(pstResp, 404, "not_found", "upload file not found");
    goto cleanup;
  }
  if (DC_ERR_OK != dc_plat_path_join(&stJoin, stRealUp.pcData, stName.pcData))
  {
    dc__up_set_json_err(pstResp, 500, "io", "out of memory building upload file path");
    goto cleanup;
  }
  if (DM_TRUE == dc_plat_path_is_symlink(stJoin.pcData))
  {
    dc__up_set_json_err(pstResp, 403, "forbidden", "upload symlink rejected");
    goto cleanup;
  }
  if (DC_ERR_OK != dc_plat_realpath(stJoin.pcData, &stRealFile))
  {
    dc__up_set_json_err(pstResp, 404, "not_found", "upload file not found");
    goto cleanup;
  }
  if (DM_FALSE == dc_plat_path_within(stRealUp.pcData, stRealFile.pcData))
  {
    dc__up_set_json_err(pstResp, 403, "forbidden", "upload path escapes sandbox");
    goto cleanup;
  }
  if (DM_FALSE == dc_plat_path_is_file(stRealFile.pcData))
  {
    dc__up_set_json_err(pstResp, 404, "not_found", "upload file not found");
    goto cleanup;
  }
  if (DM_OK != dm_fs_read_file(stRealFile.pcData, DC_HTTP_MAX_UPLOAD_RAW, &pcBuf, &uLen))
  {
    dc__up_set_json_err(pstResp, 500, "io", "failed to read upload file");
    goto cleanup;
  }
  dc_sb_clear(&pstResp->stBody);
  if (DC_ERR_OK != dc_sb_append_n(&pstResp->stBody, pcBuf, uLen))
  {
    dm_free(pcBuf);
    dc__up_set_json_err(pstResp, 500, "io", "out of memory buffering upload response");
    goto cleanup;
  }
  dm_free(pcBuf);
  pstResp->iStatus = 200;
  pstResp->bNoSniff = DM_TRUE;
  (void)snprintf(pstResp->acContentType, sizeof(pstResp->acContentType), "%s", pcMime);

cleanup:
  dc_sb_free(&stRealFile);
  dc_sb_free(&stJoin);
  dc_sb_free(&stRealUp);
  dc_sb_free(&stUpDir);
  dc_sb_free(&stName);
  return;
}

bool_t dc_http_handle_upload_route(dm_in const char *pcDataDir, dm_in const char *pcMethod,
                                   dm_in const char *pcPath, dm_in const dc_sb_st *pstReqBody,
                                   dm_out dc_http_resp_st *pstResp)
{
  if ((0 == strcmp(pcMethod, "POST")) && (0 == strcmp(pcPath, "/api/uploads")))
  {
    dc__handle_upload_post(pcDataDir, pstReqBody, pstResp);
    return DM_TRUE;
  }
  if ((0 == strcmp(pcMethod, "GET")) && (0 == strncmp(pcPath, "/api/uploads/", 13u)))
  {
    dc__handle_upload_get(pcDataDir, pcPath + 13u, pstResp);
    return DM_TRUE;
  }
  return DM_FALSE;
}
