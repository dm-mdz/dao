/**
 ******************************************************************************
 * @file    dao_http_client.c
 * @author  dao
 * @version 0.2.1
 * @brief   纯 DM v3.5.4 HTTP/1.1 同步客户端（供代理、CLI/MCP 转发与 doctor 复用）。
 *
 * 契约：
 * - 零 OS socket 头文件：100% 复用 DM v3.5.4（dm_loop_st / dm_tcp_st / dm_timer_st /
 *   dm_ip4_addr / dm_ip6_addr / dm_getaddrinfo / dm_cancel / dm_mem_zeroize）；
 * - 线程安全：每次调用在调用线程独立初始化事件循环，无全局可变态；
 * - 防走私与内存清零：16 KiB 响应头上限、16 MiB 响应体上限、拒 CL+TE 双设、
 *   超时自动 dm_cancel 在途 DNS 防 UAF、返回前 dm_mem_zeroize 擦零发送缓冲。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm/adapter.h>
#include <dm/mem.h>

#include <ctype.h>  /* isdigit / isxdigit */
#include <errno.h>  /* errno / ERANGE */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtoul */
#include <string.h> /* memchr / memcmp / memcpy / memset / strchr / strcmp / strlen */

#define DAO__HTTP_DEF_TIMEOUT_MS 5000u
#define DAO__HTTP_MAX_TIMEOUT_MS 60000u
#define DAO__HTTP_MAX_HDRS 16u
#define DAO__HTTP_MAX_RESP_HDR ((size_t)16384u)
#define DAO__HTTP_MAX_RESP_BODY ((size_t)16u * 1024u * 1024u)
#define DAO__HTTP_READ_CHUNK 8192u

typedef struct dao__http_cli_state
{
  dm_tcp_st stTcp;
  dm_connect_st stConn;
  dm_write_st stWrite;
  dm_timer_st stTimer;
  dm_getaddrinfo_st stAddrReq;
  const char *pcWire;
  size_t uWireLen;
  dao_sb_st stRaw;
  bool_t bTcpOpen;
  bool_t bTcpClosing;
  bool_t bTimerOpen;
  bool_t bTimerClosing;
  bool_t bAddrReqActive;
  bool_t bConnected;
  bool_t bTimedOut;
  bool_t bTooLarge;
  bool_t bBadResp;
  bool_t bHdrParsed;
  bool_t bHasContentLen;
  bool_t bChunked;
  size_t uScanPos;
  size_t uHdrEnd;
  size_t uContentLen;
} dao__http_cli_state_st;

/* ==========================================================================
 * URL 解析：仅允许可信局域网 plain http://（禁 userinfo / 非根路径 / 控制字符）
 * ========================================================================== */

static bool_t dao__parse_port_str(dm_in const char *pcStr, dm_in size_t uLen,
                                  dm_out uint16 *pu16Out)
{
  size_t uIdx = 0u;
  unsigned long uVal = 0ul;

  if ((0u == uLen) || (uLen > 5u))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcStr[uIdx];
    if (0 == isdigit(uCh))
    {
      return DM_FALSE;
    }
    uVal = uVal * 10ul + (unsigned long)(uCh - '0');
  }
  if ((0ul == uVal) || (uVal > 65535ul))
  {
    return DM_FALSE;
  }
  *pu16Out = (uint16)uVal;
  return DM_TRUE;
}

dao_err_code_et dao_http_parse_url(dm_in const char *pcUrl, dm_out char *pcHostOut,
                                   dm_in size_t uHostCap, dm_out uint16 *pu16PortOut,
                                   dm_out dao_error_st *pstErr)
{
  const char *pcAuth = NULL;
  size_t uAuthLen = 0u;
  size_t uIdx = 0u;
  const char *pcHostStart = NULL;
  size_t uHostLen = 0u;
  uint16 u16Port = 80u;

  if ((NULL == pcUrl) || ('\0' == pcUrl[0]) || (NULL == pcHostOut) || (uHostCap < 2u) ||
      (NULL == pu16PortOut))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid hub URL arguments");
  }
  pcHostOut[0] = '\0';
  *pu16PortOut = 0u;

  if (0 == dao_strncasecmp(pcUrl, "https://", 8u))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "DAO_HUB_URL supports plain http:// on trusted LAN only "
                       "(DM_ENABLE_TLS=OFF); use SSH tunnel/VPN for untrusted networks");
  }
  if (0 != dao_strncasecmp(pcUrl, "http://", 7u))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL must start with http://");
  }
  pcAuth = pcUrl + 7u;
  uAuthLen = strlen(pcAuth);
  if (0u == uAuthLen)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL missing host");
  }
  for (uIdx = 0u; uIdx < uAuthLen; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcAuth[uIdx];
    if ((uCh <= 0x20u) || (uCh >= 0x7Fu) || ('@' == uCh) || ('?' == uCh) || ('#' == uCh) ||
        ('\\' == uCh))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "DAO_HUB_URL contains forbidden characters (userinfo/query/whitespace)");
    }
    if ('/' == uCh)
    {
      if (uIdx + 1u != uAuthLen)
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "DAO_HUB_URL must not contain a non-root path");
      }
      uAuthLen--;
      break;
    }
  }
  if (0u == uAuthLen)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL missing host");
  }

  if ('[' == pcAuth[0])
  {
    const char *pcClose = (const char *)memchr(pcAuth + 1u, ']', uAuthLen - 1u);
    size_t uAfter = 0u;
    if ((NULL == pcClose) || (pcClose == pcAuth + 1u))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL has malformed IPv6 bracket");
    }
    pcHostStart = pcAuth + 1u;
    uHostLen = (size_t)(pcClose - pcHostStart);
    for (uIdx = 0u; uIdx < uHostLen; uIdx++)
    {
      if (('[' == pcHostStart[uIdx]) || (']' == pcHostStart[uIdx]))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL has invalid IPv6 host");
      }
    }
    uAfter = (size_t)(pcClose - pcAuth) + 1u;
    if (uAfter < uAuthLen)
    {
      if ((':' != pcAuth[uAfter]) ||
          (DM_FALSE ==
           dao__parse_port_str(pcAuth + uAfter + 1u, uAuthLen - uAfter - 1u, &u16Port)))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL has invalid port");
      }
    }
  }
  else
  {
    const char *pcColon = (const char *)memchr(pcAuth, ':', uAuthLen);
    if (NULL != pcColon)
    {
      size_t uColonPos = (size_t)(pcColon - pcAuth);
      if (NULL != memchr(pcColon + 1u, ':', uAuthLen - uColonPos - 1u))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "DAO_HUB_URL IPv6 literal must be wrapped in brackets");
      }
      pcHostStart = pcAuth;
      uHostLen = uColonPos;
      if (DM_FALSE == dao__parse_port_str(pcColon + 1u, uAuthLen - uColonPos - 1u, &u16Port))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL has invalid port");
      }
    }
    else
    {
      pcHostStart = pcAuth;
      uHostLen = uAuthLen;
    }
    for (uIdx = 0u; uIdx < uHostLen; uIdx++)
    {
      if (('[' == pcHostStart[uIdx]) || (']' == pcHostStart[uIdx]))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL has unexpected bracket in host");
      }
    }
  }

  if (0u == uHostLen)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL missing host");
  }
  if (uHostLen + 1u > uHostCap)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL host too long");
  }
  memcpy(pcHostOut, pcHostStart, uHostLen);
  pcHostOut[uHostLen] = '\0';
  *pu16PortOut = u16Port;
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 请求组装与响应解析辅助
 * ========================================================================== */

static void dao__append_sanitized_hdr_val(dm_io dao_sb_st *pstSb, dm_in const char *pcVal)
{
  size_t uIdx = 0u;

  if (NULL == pcVal)
  {
    return;
  }
  for (uIdx = 0u; '\0' != pcVal[uIdx]; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcVal[uIdx];
    if ((uCh < 0x20u) || (0x7Fu == uCh))
    {
      continue;
    }
    (void)dao_sb_append_ch(pstSb, (char)uCh);
  }
  return;
}

static bool_t dao__hdr_name_valid(dm_in const char *pcName)
{
  size_t uIdx = 0u;

  if ((NULL == pcName) || ('\0' == pcName[0]))
  {
    return DM_FALSE;
  }
  if ((0 == dao_strcasecmp(pcName, "Host")) || (0 == dao_strcasecmp(pcName, "Connection")) ||
      (0 == dao_strcasecmp(pcName, "Content-Length")) ||
      (0 == dao_strcasecmp(pcName, "Transfer-Encoding")))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; '\0' != pcName[uIdx]; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcName[uIdx];
    if ((uCh <= 0x20u) || (uCh >= 0x7Fu) || (':' == uCh))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__parse_strict_cl(dm_in const char *pcVal, dm_in size_t uLen, dm_out size_t *puOut)
{
  size_t uBeg = 0u;
  size_t uEnd = uLen;
  size_t uVal = 0u;
  size_t uDigits = 0u;

  while ((uBeg < uEnd) && ((' ' == pcVal[uBeg]) || ('\t' == pcVal[uBeg])))
  {
    uBeg++;
  }
  while ((uEnd > uBeg) && ((' ' == pcVal[uEnd - 1u]) || ('\t' == pcVal[uEnd - 1u])))
  {
    uEnd--;
  }
  if (uBeg >= uEnd)
  {
    return DM_FALSE;
  }
  while (uBeg < uEnd)
  {
    unsigned char uCh = (unsigned char)pcVal[uBeg++];
    if ((0 == isdigit(uCh)) || (uDigits >= 12u))
    {
      return DM_FALSE;
    }
    uVal = uVal * 10u + (size_t)(uCh - '0');
    uDigits++;
  }
  *puOut = uVal;
  return DM_TRUE;
}

static bool_t dao__val_has_chunked(dm_in const char *pcVal, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx + 7u <= uLen; uIdx++)
  {
    if (0 == dao_strncasecmp(pcVal + uIdx, "chunked", 7u))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__parse_chunk_size(dm_in const char *pcLine, dm_in const char *pcCr,
                                    dm_out size_t *puOutLen, dm_out bool_t *pbTooLarge)
{
  char *pcEnd = NULL;
  unsigned long uVal = 0ul;

  if ((pcLine >= pcCr) || (0 == isxdigit((unsigned char)*pcLine)))
  {
    return DM_FALSE;
  }
  errno = 0;
  uVal = strtoul(pcLine, &pcEnd, 16);
  if ((pcEnd <= pcLine) || (pcEnd > pcCr))
  {
    return DM_FALSE;
  }
  if ((pcEnd < pcCr) && (';' != *pcEnd))
  {
    return DM_FALSE;
  }
  if ((ERANGE == errno) || (uVal > (unsigned long)DAO__HTTP_MAX_RESP_BODY))
  {
    *pbTooLarge = DM_TRUE;
    return DM_FALSE;
  }
  *puOutLen = (size_t)uVal;
  return DM_TRUE;
}

static bool_t dao__decode_chunked(dm_in const char *pcSrc, dm_in size_t uLen,
                                  dm_out dao_sb_st *pstOut, dm_out bool_t *pbTooLarge)
{
  size_t uPos = 0u;

  *pbTooLarge = DM_FALSE;
  while (uPos < uLen)
  {
    const char *pcCr = (const char *)memchr(pcSrc + uPos, '\r', uLen - uPos);
    size_t uChunkLen = 0u;
    size_t uBodyPos = 0u;

    if ((NULL == pcCr) || ((size_t)(pcCr - pcSrc) + 1u >= uLen) || ('\n' != pcCr[1]))
    {
      return DM_FALSE;
    }
    if (DM_FALSE == dao__parse_chunk_size(pcSrc + uPos, pcCr, &uChunkLen, pbTooLarge))
    {
      return DM_FALSE;
    }
    uBodyPos = (size_t)(pcCr - pcSrc) + 2u;
    if (0u == uChunkLen)
    {
      return ((uLen - uBodyPos >= 2u) && ('\r' == pcSrc[uBodyPos]) &&
              ('\n' == pcSrc[uBodyPos + 1u]))
                 ? DM_TRUE
                 : DM_FALSE;
    }
    if ((uLen - uBodyPos < 2u) || (uChunkLen > uLen - uBodyPos - 2u))
    {
      return DM_FALSE;
    }
    if (('\r' != pcSrc[uBodyPos + uChunkLen]) || ('\n' != pcSrc[uBodyPos + uChunkLen + 1u]))
    {
      return DM_FALSE;
    }
    if (uChunkLen > DAO__HTTP_MAX_RESP_BODY - pstOut->uLen)
    {
      *pbTooLarge = DM_TRUE;
      return DM_FALSE;
    }
    if (DAO_ERR_OK != dao_sb_append_n(pstOut, pcSrc + uBodyPos, uChunkLen))
    {
      return DM_FALSE;
    }
    uPos = uBodyPos + uChunkLen + 2u;
  }
  return DM_FALSE;
}

static void dao__http_inspect_hdrs(dm_io dao__http_cli_state_st *pstCli)
{
  const char *pcData = pstCli->stRaw.pcData;
  size_t uPos = pstCli->uScanPos;
  size_t uEnd = 0u;
  bool_t bFound = DM_FALSE;

  if ((DM_TRUE == pstCli->bHdrParsed) || (NULL == pcData) || (pstCli->stRaw.uLen < 4u))
  {
    return;
  }
  while (uPos + 3u < pstCli->stRaw.uLen)
  {
    if (0 == memcmp(pcData + uPos, "\r\n\r\n", 4u))
    {
      uEnd = uPos + 4u;
      bFound = DM_TRUE;
      break;
    }
    uPos++;
  }
  if (DM_FALSE == bFound)
  {
    pstCli->uScanPos = (pstCli->stRaw.uLen > 3u) ? (pstCli->stRaw.uLen - 3u) : 0u;
    if (pstCli->stRaw.uLen > DAO__HTTP_MAX_RESP_HDR)
    {
      pstCli->bBadResp = DM_TRUE;
    }
    return;
  }
  if (uEnd > DAO__HTTP_MAX_RESP_HDR)
  {
    pstCli->bBadResp = DM_TRUE;
    return;
  }
  pstCli->bHdrParsed = DM_TRUE;
  pstCli->uHdrEnd = uEnd;
  uPos = 0u;
  while (uPos + 2u < uEnd)
  {
    const char *pcCr = (const char *)memchr(pcData + uPos, '\r', uEnd - uPos);
    size_t uLLen = 0u;
    if (NULL == pcCr)
    {
      break;
    }
    uLLen = (size_t)(pcCr - (pcData + uPos));
    if ((uLLen > 15u) && (0 == dao_strncasecmp(pcData + uPos, "Content-Length:", 15u)))
    {
      size_t uParsed = 0u;
      if ((DM_TRUE == pstCli->bHasContentLen) ||
          (DM_FALSE == dao__parse_strict_cl(pcData + uPos + 15u, uLLen - 15u, &uParsed)))
      {
        pstCli->bBadResp = DM_TRUE;
        return;
      }
      pstCli->bHasContentLen = DM_TRUE;
      pstCli->uContentLen = uParsed;
    }
    else if ((uLLen > 18u) && (0 == dao_strncasecmp(pcData + uPos, "Transfer-Encoding:", 18u)))
    {
      if (DM_TRUE == dao__val_has_chunked(pcData + uPos + 18u, uLLen - 18u))
      {
        pstCli->bChunked = DM_TRUE;
      }
    }
    uPos = (size_t)(pcCr - pcData) + 2u;
  }
  if ((DM_TRUE == pstCli->bHasContentLen) && (DM_TRUE == pstCli->bChunked))
  {
    pstCli->bBadResp = DM_TRUE;
  }
  return;
}

static void dao__http_parse_resp(dm_in const dao__http_cli_state_st *pstCli,
                                 dm_out dao_http_cli_resp_st *pstOut)
{
  const char *pcRaw = (NULL != pstCli->stRaw.pcData) ? pstCli->stRaw.pcData : "";
  size_t uRawLen = pstCli->stRaw.uLen;
  size_t uHdrEnd = 0u;
  size_t uPos = 0u;
  size_t uBodyLen = 0u;
  int iStatus = 0;

  if (DM_TRUE == pstCli->bBadResp)
  {
    pstOut->bBadGateway = DM_TRUE;
    return;
  }
  if ((DM_FALSE == pstCli->bHdrParsed) || (uRawLen < 12u) || (0 != memcmp(pcRaw, "HTTP/1.", 7u)) ||
      (('0' != pcRaw[7]) && ('1' != pcRaw[7])) || (' ' != pcRaw[8]) ||
      (0 == isdigit((unsigned char)pcRaw[9])) || (0 == isdigit((unsigned char)pcRaw[10])) ||
      (0 == isdigit((unsigned char)pcRaw[11])))
  {
    if (DM_TRUE == pstCli->bConnected)
    {
      pstOut->bBadGateway = DM_TRUE;
    }
    return;
  }
  iStatus = (pcRaw[9] - '0') * 100 + (pcRaw[10] - '0') * 10 + (pcRaw[11] - '0');
  if ((iStatus < 100) || (iStatus > 599))
  {
    pstOut->bBadGateway = DM_TRUE;
    return;
  }
  pstOut->iStatus = iStatus;
  uHdrEnd = pstCli->uHdrEnd;
  uPos = 0u;
  while (uPos + 2u < uHdrEnd)
  {
    const char *pcCr = (const char *)memchr(pcRaw + uPos, '\r', uHdrEnd - uPos);
    size_t uLLen = 0u;
    if (NULL == pcCr)
    {
      break;
    }
    uLLen = (size_t)(pcCr - (pcRaw + uPos));
    if ((uLLen > 13u) && (0 == dao_strncasecmp(pcRaw + uPos, "Content-Type:", 13u)))
    {
      const char *pcV = pcRaw + uPos + 13u;
      size_t uOutIdx = 0u;
      while ((pcV < pcCr) && ((' ' == *pcV) || ('\t' == *pcV)))
      {
        pcV++;
      }
      while ((pcV < pcCr) && (uOutIdx + 1u < sizeof(pstOut->acContentType)))
      {
        unsigned char uCh = (unsigned char)*pcV++;
        if ((uCh >= 0x20u) && (uCh < 0x7Fu))
        {
          pstOut->acContentType[uOutIdx++] = (char)uCh;
        }
      }
      pstOut->acContentType[uOutIdx] = '\0';
    }
    uPos = (size_t)(pcCr - pcRaw) + 2u;
  }
  uBodyLen = (uRawLen > uHdrEnd) ? (uRawLen - uHdrEnd) : 0u;
  if (DM_TRUE == pstCli->bChunked)
  {
    if ((0u == uBodyLen) || (DM_FALSE == dao__decode_chunked(pcRaw + uHdrEnd, uBodyLen,
                                                             &pstOut->stBody, &pstOut->bTooLarge)))
    {
      pstOut->bBadGateway = DM_TRUE;
    }
    return;
  }
  if ((DM_TRUE == pstCli->bHasContentLen) && (uBodyLen < pstCli->uContentLen))
  {
    pstOut->bBadGateway = DM_TRUE;
    return;
  }
  if ((DM_TRUE == pstCli->bHasContentLen) && (pstCli->uContentLen < uBodyLen))
  {
    uBodyLen = pstCli->uContentLen;
  }
  if (uBodyLen > DAO__HTTP_MAX_RESP_BODY)
  {
    pstOut->bTooLarge = DM_TRUE;
    return;
  }
  if ((uBodyLen > 0u) &&
      (DAO_ERR_OK != dao_sb_append_n(&pstOut->stBody, pcRaw + uHdrEnd, uBodyLen)))
  {
    pstOut->bBadGateway = DM_TRUE;
  }
  return;
}

/* ==========================================================================
 * DM 事件循环回调（含在途 DNS 取消防 UAF）
 * ========================================================================== */

static void dao__http_close_all(dm_io dao__http_cli_state_st *pstCli)
{
  if (DM_TRUE == pstCli->bAddrReqActive)
  {
    (void)dm_cancel((dm_req_st *)&pstCli->stAddrReq);
  }
  if ((DM_TRUE == pstCli->bTimerOpen) && (DM_FALSE == pstCli->bTimerClosing))
  {
    pstCli->bTimerClosing = DM_TRUE;
    (void)dm_timer_stop(&pstCli->stTimer);
    dm_close((dm_handle_st *)&pstCli->stTimer, NULL);
  }
  if ((DM_TRUE == pstCli->bTcpOpen) && (DM_FALSE == pstCli->bTcpClosing))
  {
    pstCli->bTcpClosing = DM_TRUE;
    (void)dm_read_stop((dm_stream_st *)&pstCli->stTcp);
    dm_close((dm_handle_st *)&pstCli->stTcp, NULL);
  }
  return;
}

static void dao__http_alloc_cb(dm_io dm_handle_st *pstHandle, dm_in size_t uSug,
                               dm_out dm_buf_st *pstBuf)
{
  size_t uLen = (uSug > DAO__HTTP_READ_CHUNK) ? DAO__HTTP_READ_CHUNK : uSug;

  (void)pstHandle;
  if (0u == uLen)
  {
    uLen = DAO__HTTP_READ_CHUNK;
  }
  pstBuf->base = (char *)dao_mem_alloc(uLen, DAO_MEM_TAG_HTTP);
  pstBuf->len = (NULL != pstBuf->base) ? (unsigned int)uLen : 0u;
  return;
}

static void dao__http_read_cb(dm_io dm_stream_st *pstStream, dm_in ssize_t iNread,
                              dm_in const dm_buf_st *pstBuf)
{
  dao__http_cli_state_st *pstCli =
      (dao__http_cli_state_st *)dm_handle_get_data((dm_handle_st *)pstStream);

  if (iNread > 0)
  {
    size_t uMaxTotal = DAO__HTTP_MAX_RESP_HDR + DAO__HTTP_MAX_RESP_BODY;
    if (pstCli->stRaw.uLen + (size_t)iNread > uMaxTotal)
    {
      dao_mem_free(pstBuf->base);
      pstCli->bTooLarge = DM_TRUE;
      dao__http_close_all(pstCli);
      return;
    }
    if (DAO_ERR_OK != dao_sb_append_n(&pstCli->stRaw, pstBuf->base, (size_t)iNread))
    {
      dao_mem_free(pstBuf->base);
      pstCli->bBadResp = DM_TRUE;
      dao__http_close_all(pstCli);
      return;
    }
    dao_mem_free(pstBuf->base);
    dao__http_inspect_hdrs(pstCli);
    if (DM_TRUE == pstCli->bBadResp)
    {
      dao__http_close_all(pstCli);
      return;
    }
    if ((DM_TRUE == pstCli->bHdrParsed) && (DM_FALSE == pstCli->bChunked) &&
        (DM_TRUE == pstCli->bHasContentLen))
    {
      if (pstCli->uContentLen > DAO__HTTP_MAX_RESP_BODY)
      {
        pstCli->bTooLarge = DM_TRUE;
        dao__http_close_all(pstCli);
        return;
      }
      if (pstCli->stRaw.uLen >= pstCli->uHdrEnd + pstCli->uContentLen)
      {
        dao__http_close_all(pstCli);
      }
    }
    return;
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if (iNread < 0)
  {
    dao__http_close_all(pstCli);
  }
  return;
}

static void dao__http_write_cb(dm_io dm_write_st *pstW, dm_in int iStatus)
{
  (void)pstW;
  (void)iStatus;
  /* 不在写出错时提前关读端，由 read_cb 读尽上游错误响应直至 EOF */
  return;
}

static void dao__http_connect_cb(dm_io dm_connect_st *pstConn, dm_in int iStatus)
{
  dao__http_cli_state_st *pstCli = (dao__http_cli_state_st *)dm_req_get_data((dm_req_st *)pstConn);
  dm_buf_st stBuf;

  if ((DM_TRUE == pstCli->bTimedOut) || (DM_TRUE == pstCli->bTcpClosing))
  {
    return;
  }
  if (0 != iStatus)
  {
    dao__http_close_all(pstCli);
    return;
  }
  pstCli->bConnected = DM_TRUE;
  if (0 != dm_read_start((dm_stream_st *)&pstCli->stTcp, dao__http_alloc_cb, dao__http_read_cb))
  {
    dao__http_close_all(pstCli);
    return;
  }
  stBuf = dm_buf_init((char *)pstCli->pcWire, (unsigned int)pstCli->uWireLen);
  dm_req_set_data((dm_req_st *)&pstCli->stWrite, pstCli);
  if (0 !=
      dm_write(&pstCli->stWrite, (dm_stream_st *)&pstCli->stTcp, &stBuf, 1u, dao__http_write_cb))
  {
    dao__http_close_all(pstCli);
  }
  return;
}

static void dao__http_getaddrinfo_cb(dm_io dm_getaddrinfo_st *pstReq, dm_in int iStatus,
                                     dm_in struct addrinfo *pstRes)
{
  dao__http_cli_state_st *pstCli = (dao__http_cli_state_st *)dm_req_get_data((dm_req_st *)pstReq);
  const struct addrinfo *pstPick = NULL;
  const struct addrinfo *pstCur = NULL;
  struct sockaddr_storage stSs;

  pstCli->bAddrReqActive = DM_FALSE;
  if ((0 != iStatus) || (NULL == pstRes) || (DM_TRUE == pstCli->bTimedOut) ||
      (DM_TRUE == pstCli->bTcpClosing))
  {
    if (NULL != pstRes)
    {
      dm_freeaddrinfo(pstRes);
    }
    dao__http_close_all(pstCli);
    return;
  }
  for (pstCur = pstRes; NULL != pstCur; pstCur = pstCur->ai_next)
  {
    if ((NULL != pstCur->ai_addr) && (AF_INET == pstCur->ai_family) &&
        ((size_t)pstCur->ai_addrlen <= sizeof(stSs)))
    {
      pstPick = pstCur;
      break;
    }
    if ((NULL == pstPick) && (NULL != pstCur->ai_addr) && (AF_INET6 == pstCur->ai_family) &&
        ((size_t)pstCur->ai_addrlen <= sizeof(stSs)))
    {
      pstPick = pstCur;
    }
  }
  if (NULL == pstPick)
  {
    dm_freeaddrinfo(pstRes);
    dao__http_close_all(pstCli);
    return;
  }
  memset(&stSs, 0, sizeof(stSs));
  memcpy(&stSs, pstPick->ai_addr, (size_t)pstPick->ai_addrlen);
  dm_freeaddrinfo(pstRes);
  if (0 != dm_tcp_connect(&pstCli->stConn, &pstCli->stTcp, (const struct sockaddr *)&stSs,
                          dao__http_connect_cb))
  {
    dao__http_close_all(pstCli);
  }
  return;
}

static void dao__http_timer_cb(dm_io dm_timer_st *pstTimer)
{
  dao__http_cli_state_st *pstCli =
      (dao__http_cli_state_st *)dm_handle_get_data((dm_handle_st *)pstTimer);

  pstCli->bTimedOut = DM_TRUE;
  dao__http_close_all(pstCli);
  return;
}

static bool_t dao__build_wire(dm_in const dao_http_cli_req_st *pstReq, dm_out dao_sb_st *pstWire)
{
  char acLine[256];
  size_t uIdx = 0u;
  size_t uHdrCnt = (pstReq->uHdrLen > DAO__HTTP_MAX_HDRS) ? DAO__HTTP_MAX_HDRS : pstReq->uHdrLen;

  dao_sb_init(pstWire);
  if ((DAO_ERR_OK != dao_sb_append(pstWire, pstReq->pcMethod)) ||
      (DAO_ERR_OK != dao_sb_append_ch(pstWire, ' ')) ||
      (DAO_ERR_OK != dao_sb_append(pstWire, pstReq->pcTarget)) ||
      (DAO_ERR_OK != dao_sb_append(pstWire, " HTTP/1.1\r\n")))
  {
    return DM_FALSE;
  }
  if (NULL != strchr(pstReq->pcHost, ':'))
  {
    (void)snprintf(acLine, sizeof(acLine), "Host: [%s]:%u\r\nConnection: close\r\n", pstReq->pcHost,
                   (unsigned int)pstReq->u16Port);
  }
  else
  {
    (void)snprintf(acLine, sizeof(acLine), "Host: %s:%u\r\nConnection: close\r\n", pstReq->pcHost,
                   (unsigned int)pstReq->u16Port);
  }
  if (DAO_ERR_OK != dao_sb_append(pstWire, acLine))
  {
    return DM_FALSE;
  }
  if (NULL != pstReq->pstHdrs)
  {
    for (uIdx = 0u; uIdx < uHdrCnt; uIdx++)
    {
      const dao_http_hdr_st *pstH = &pstReq->pstHdrs[uIdx];
      if ((DM_FALSE == dao__hdr_name_valid(pstH->pcName)) || (NULL == pstH->pcValue))
      {
        continue;
      }
      if ((DAO_ERR_OK != dao_sb_append(pstWire, pstH->pcName)) ||
          (DAO_ERR_OK != dao_sb_append(pstWire, ": ")))
      {
        return DM_FALSE;
      }
      dao__append_sanitized_hdr_val(pstWire, pstH->pcValue);
      if (DAO_ERR_OK != dao_sb_append(pstWire, "\r\n"))
      {
        return DM_FALSE;
      }
    }
  }
  if ((pstReq->uBodyLen > 0u) || (0 == strcmp(pstReq->pcMethod, "POST")) ||
      (0 == strcmp(pstReq->pcMethod, "PATCH")) || (0 == strcmp(pstReq->pcMethod, "PUT")))
  {
    (void)snprintf(acLine, sizeof(acLine), "Content-Length: %zu\r\n", pstReq->uBodyLen);
    if (DAO_ERR_OK != dao_sb_append(pstWire, acLine))
    {
      return DM_FALSE;
    }
  }
  if (DAO_ERR_OK != dao_sb_append(pstWire, "\r\n"))
  {
    return DM_FALSE;
  }
  if ((pstReq->uBodyLen > 0u) && (NULL != pstReq->pcBody))
  {
    if (DAO_ERR_OK != dao_sb_append_n(pstWire, pstReq->pcBody, pstReq->uBodyLen))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dao__start_connect(dm_io dm_loop_st *pstLoop, dm_io dao__http_cli_state_st *pstCli,
                               dm_in const dao_http_cli_req_st *pstReq)
{
  struct sockaddr_in stAddr4;
  struct sockaddr_in6 stAddr6;

  if (0 == dm_ip4_addr(pstReq->pcHost, (int)pstReq->u16Port, &stAddr4))
  {
    if (0 != dm_tcp_connect(&pstCli->stConn, &pstCli->stTcp, (const struct sockaddr *)&stAddr4,
                            dao__http_connect_cb))
    {
      dao__http_close_all(pstCli);
    }
    return;
  }
  if (0 == dm_ip6_addr(pstReq->pcHost, (int)pstReq->u16Port, &stAddr6))
  {
    if (0 != dm_tcp_connect(&pstCli->stConn, &pstCli->stTcp, (const struct sockaddr *)&stAddr6,
                            dao__http_connect_cb))
    {
      dao__http_close_all(pstCli);
    }
    return;
  }
  {
    struct addrinfo stHints;
    char acPort[16];
    memset(&stHints, 0, sizeof(stHints));
    stHints.ai_family = AF_UNSPEC;
    stHints.ai_socktype = SOCK_STREAM;
    (void)snprintf(acPort, sizeof(acPort), "%u", (unsigned int)pstReq->u16Port);
    pstCli->bAddrReqActive = DM_TRUE;
    dm_req_set_data((dm_req_st *)&pstCli->stAddrReq, pstCli);
    if (0 != dm_getaddrinfo(pstLoop, &pstCli->stAddrReq, dao__http_getaddrinfo_cb, pstReq->pcHost,
                            acPort, &stHints))
    {
      pstCli->bAddrReqActive = DM_FALSE;
      dao__http_close_all(pstCli);
    }
  }
  return;
}

void dao_http_client_call(dm_in const dao_http_cli_req_st *pstReq,
                          dm_out dao_http_cli_resp_st *pstResp)
{
  dm_loop_st stLoop;
  dao__http_cli_state_st stCli;
  dao_sb_st stWire;
  uint32 u32Timeout = DAO__HTTP_DEF_TIMEOUT_MS;

  if (NULL == pstResp)
  {
    return;
  }
  memset(pstResp, 0, sizeof(*pstResp));
  dao_sb_init(&pstResp->stBody);
  if ((NULL == pstReq) || (NULL == pstReq->pcHost) || ('\0' == pstReq->pcHost[0]) ||
      (0u == pstReq->u16Port) || (NULL == pstReq->pcMethod) || ('\0' == pstReq->pcMethod[0]) ||
      (NULL == pstReq->pcTarget) || ('/' != pstReq->pcTarget[0]))
  {
    return;
  }
  if (pstReq->u32TimeoutMs > 0u)
  {
    u32Timeout = (pstReq->u32TimeoutMs > DAO__HTTP_MAX_TIMEOUT_MS) ? DAO__HTTP_MAX_TIMEOUT_MS
                                                                   : pstReq->u32TimeoutMs;
  }
  if (DM_FALSE == dao__build_wire(pstReq, &stWire))
  {
    if ((NULL != stWire.pcData) && (stWire.uLen > 0u))
    {
      dm_mem_zeroize(stWire.pcData, stWire.uLen);
    }
    dao_sb_free(&stWire);
    return;
  }

  memset(&stCli, 0, sizeof(stCli));
  stCli.pcWire = stWire.pcData;
  stCli.uWireLen = stWire.uLen;
  dao_sb_init(&stCli.stRaw);

  if (0 != dm_loop_init(&stLoop))
  {
    if ((NULL != stWire.pcData) && (stWire.uLen > 0u))
    {
      dm_mem_zeroize(stWire.pcData, stWire.uLen);
    }
    dao_sb_free(&stWire);
    return;
  }
  if (0 == dm_timer_init(&stLoop, &stCli.stTimer))
  {
    stCli.bTimerOpen = DM_TRUE;
    dm_handle_set_data((dm_handle_st *)&stCli.stTimer, &stCli);
    (void)dm_timer_start(&stCli.stTimer, dao__http_timer_cb, (uint64)u32Timeout, 0u);
  }
  if (0 == dm_tcp_init(&stLoop, &stCli.stTcp))
  {
    stCli.bTcpOpen = DM_TRUE;
    dm_handle_set_data((dm_handle_st *)&stCli.stTcp, &stCli);
    dm_req_set_data((dm_req_st *)&stCli.stConn, &stCli);
    dao__start_connect(&stLoop, &stCli, pstReq);
  }
  else
  {
    dao__http_close_all(&stCli);
  }
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);

  pstResp->bConnected = stCli.bConnected;
  pstResp->bTimedOut = stCli.bTimedOut;
  pstResp->bTooLarge = stCli.bTooLarge;
  if ((DM_FALSE == stCli.bTimedOut) && (DM_FALSE == stCli.bTooLarge))
  {
    dao__http_parse_resp(&stCli, pstResp);
  }
  dao_sb_free(&stCli.stRaw);
  if ((NULL != stWire.pcData) && (stWire.uLen > 0u))
  {
    dm_mem_zeroize(stWire.pcData, stWire.uLen);
  }
  dao_sb_free(&stWire);
  return;
}
