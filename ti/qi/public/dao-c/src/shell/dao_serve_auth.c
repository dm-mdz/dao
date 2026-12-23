/**
 ******************************************************************************
 * @file    dao_serve_auth.c
 * @author  dao
 * @version 0.2.0
 * @brief   dao serve 口令鉴权、Host/CORS 防护、URL 解码与离线页面拼装。
 *
 * 契约：
 * - 零平台宏（100% 走 DM v3.5.3：dm_random / dm_sha256 / dm_fs_* / dm_os_tmpdir / dm_json_*）；
 * - 非岗位角色每人 48 位十六进制随机口令，岗位口令为 sha256("dao-post\n<secret>\n<name>")[0..16]；
 * - 口令文件以 0600 原子写入本地私有目录（serve-<port>.json），敏感 JSON 读写与临时秘密自动擦零。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm/adapter.h>
#include <dm/fs_util.h>
#include <dm/json.h>
#include <dm/mem.h>
#include <dm/sha256.h>

#include <ctype.h>  /* isalnum / isdigit / isspace / tolower */
#include <stdio.h>  /* snprintf */
#include <string.h> /* memchr / memcmp / memcpy / memset / strchr / strcmp / strlen / strncmp */

static const char s_acHexLut[16] = {'0', '1', '2', '3', '4', '5', '6', '7',
                                    '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};

static const char s_acFontMarker[] = "/*\xe5\xad\x97\xe4\xbd\x93*/";

static bool_t dao__ct_eq(dm_in const char *pcA, dm_in const char *pcB)
{
  size_t uLa = 0u;
  size_t uLb = 0u;
  size_t uIdx = 0u;
  unsigned char uDiff = 0u;

  if ((NULL == pcA) || (NULL == pcB))
  {
    return DM_FALSE;
  }
  uLa = strlen(pcA);
  uLb = strlen(pcB);
  if (uLa != uLb)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLa; uIdx++)
  {
    uDiff |= (unsigned char)((unsigned char)pcA[uIdx] ^ (unsigned char)pcB[uIdx]);
  }
  return (0u == uDiff) ? DM_TRUE : DM_FALSE;
}

static dao_err_code_et dao__rand_hex48(dm_out char acOut[DAO_SERVE_TOK_HEX_LEN + 1u])
{
  uint8 auBytes[24];
  size_t uIdx = 0u;

  memset(auBytes, 0, sizeof(auBytes));
  if (0 != dm_random(NULL, NULL, auBytes, sizeof(auBytes), 0u, NULL))
  {
    return DAO_ERR_IO;
  }
  for (uIdx = 0u; uIdx < sizeof(auBytes); uIdx++)
  {
    acOut[uIdx * 2u] = s_acHexLut[(auBytes[uIdx] >> 4u) & 0x0Fu];
    acOut[uIdx * 2u + 1u] = s_acHexLut[auBytes[uIdx] & 0x0Fu];
  }
  dm_mem_zeroize(auBytes, sizeof(auBytes));
  acOut[DAO_SERVE_TOK_HEX_LEN] = '\0';
  return DAO_ERR_OK;
}

static void dao__trim_span(dm_in const char *pcIn, dm_out const char **ppcStart,
                           dm_out size_t *puLen)
{
  const char *pcBeg = pcIn;
  size_t uLen = 0u;

  if (NULL == pcIn)
  {
    *ppcStart = "";
    *puLen = 0u;
    return;
  }
  while (('\0' != *pcBeg) && (0 != isspace((unsigned char)*pcBeg)))
  {
    pcBeg++;
  }
  uLen = strlen(pcBeg);
  while ((uLen > 0u) && (0 != isspace((unsigned char)pcBeg[uLen - 1u])))
  {
    uLen--;
  }
  *ppcStart = pcBeg;
  *puLen = uLen;
  return;
}

static bool_t dao__is_reserved_role_name(dm_in const char *pcName, dm_in size_t uLen)
{
  dao_role_et eDummy = DAO_ROLE_POST;
  dao_sb_st stBuf;
  dao_sb_st stPrefix;
  bool_t bReserved = DM_FALSE;
  const char *pcDot = NULL;

  dao_sb_init(&stBuf);
  dao_sb_init(&stPrefix);
  if (DAO_ERR_OK == dao_sb_append_n(&stBuf, pcName, uLen))
  {
    const char *pcFull = (NULL != stBuf.pcData) ? stBuf.pcData : "";
    if (DM_TRUE == dao_role_parse(pcFull, &eDummy))
    {
      bReserved = DM_TRUE;
    }
    if ((DM_FALSE == bReserved) && (DAO_ERR_OK == dao_actor_post(pcFull, &stPrefix)) &&
        (stPrefix.uLen > 0u) && (DM_TRUE == dao_role_parse(stPrefix.pcData, &eDummy)))
    {
      bReserved = DM_TRUE;
    }
    pcDot = strchr(pcFull, '.');
    if ((DM_FALSE == bReserved) && (NULL != pcDot) && (pcDot > pcFull))
    {
      dao_sb_clear(&stPrefix);
      if ((DAO_ERR_OK == dao_sb_append_n(&stPrefix, pcFull, (size_t)(pcDot - pcFull))) &&
          (DM_TRUE == dao_role_parse(stPrefix.pcData, &eDummy)))
      {
        bReserved = DM_TRUE;
      }
    }
  }
  dao_sb_free(&stPrefix);
  dao_sb_free(&stBuf);
  return bReserved;
}

static dao_err_code_et dao__local_dir(dm_out dao_sb_st *pstOutDir)
{
  char acEnv[1024];
  size_t uSz = sizeof(acEnv);

  dao_sb_clear(pstOutDir);
  if ((DM_OK == dao_plat_getenv("DAO_LOCAL_DIR", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dao_sb_append(pstOutDir, acEnv);
  }
  if ((DM_OK == dao_plat_getenv("LOCALAPPDATA", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dao_plat_path_join(pstOutDir, acEnv, "dao");
  }
  if ((DM_OK == dao_plat_getenv("HOME", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dao_plat_path_join(pstOutDir, acEnv, ".dao-local");
  }
  if ((DM_OK == dao_plat_getenv("USERPROFILE", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dao_plat_path_join(pstOutDir, acEnv, ".dao-local");
  }
  if ((0 == dm_os_tmpdir(acEnv, &uSz)) && ('\0' != acEnv[0]))
  {
    return dao_plat_path_join(pstOutDir, acEnv, "dao-local");
  }
  return DAO_ERR_IO;
}

dao_err_code_et dao_serve_token_file(dm_in uint16 u16Port, dm_out dao_sb_st *pstOutPath)
{
  dao_sb_st stDir;
  char acFile[48];
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstOutPath)
  {
    return DAO_ERR_ARGS;
  }
  dao_sb_init(&stDir);
  eRc = dao__local_dir(&stDir);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stDir);
    return eRc;
  }
  (void)snprintf(acFile, sizeof(acFile), "serve-%u.json", (unsigned int)u16Port);
  eRc = dao_plat_path_join(pstOutPath, stDir.pcData, acFile);
  dao_sb_free(&stDir);
  return eRc;
}

dao_err_code_et dao_serve_keys_init(dm_out dao_serve_keys_st *pstKeys)
{
  if (NULL == pstKeys)
  {
    return DAO_ERR_ARGS;
  }
  memset(pstKeys, 0, sizeof(*pstKeys));
  if ((DAO_ERR_OK != dao__rand_hex48(pstKeys->acDirector)) ||
      (DAO_ERR_OK != dao__rand_hex48(pstKeys->acQc)) ||
      (DAO_ERR_OK != dao__rand_hex48(pstKeys->acUser)) ||
      (DAO_ERR_OK != dao__rand_hex48(pstKeys->acMeasure)) ||
      (DAO_ERR_OK != dao__rand_hex48(pstKeys->acPostSecret)))
  {
    return DAO_ERR_IO;
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_serve_post_token(dm_in const char *pcSecret, dm_in const char *pcName,
                                     dm_out char acOutHex[DAO_SERVE_POST_TOK_LEN + 1u])
{
  const char *pcTrim = NULL;
  size_t uTrimLen = 0u;
  dao_sb_st stMsg;
  uint8 auDigest[32];
  char acFullHex[65];

  if ((NULL == pcSecret) || ('\0' == pcSecret[0]) || (NULL == acOutHex))
  {
    return DAO_ERR_ARGS;
  }
  dao__trim_span(pcName, &pcTrim, &uTrimLen);
  if ((0u == uTrimLen) || (DM_TRUE == dao__is_reserved_role_name(pcTrim, uTrimLen)))
  {
    return DAO_ERR_ARGS;
  }
  dao_sb_init(&stMsg);
  if ((DAO_ERR_OK != dao_sb_append(&stMsg, "dao-post\n")) ||
      (DAO_ERR_OK != dao_sb_append(&stMsg, pcSecret)) ||
      (DAO_ERR_OK != dao_sb_append_ch(&stMsg, '\n')) ||
      (DAO_ERR_OK != dao_sb_append_n(&stMsg, pcTrim, uTrimLen)))
  {
    if (NULL != stMsg.pcData)
    {
      dm_mem_zeroize(stMsg.pcData, stMsg.uLen);
    }
    dao_sb_free(&stMsg);
    return DAO_ERR_IO;
  }
  dm_sha256_buf(stMsg.pcData, stMsg.uLen, auDigest);
  if (NULL != stMsg.pcData)
  {
    dm_mem_zeroize(stMsg.pcData, stMsg.uLen);
  }
  dao_sb_free(&stMsg);
  dm_sha256_to_hex(auDigest, acFullHex, sizeof(acFullHex));
  memcpy(acOutHex, acFullHex, DAO_SERVE_POST_TOK_LEN);
  acOutHex[DAO_SERVE_POST_TOK_LEN] = '\0';
  dm_mem_zeroize(auDigest, sizeof(auDigest));
  dm_mem_zeroize(acFullHex, sizeof(acFullHex));
  return DAO_ERR_OK;
}

dao_err_code_et dao_serve_keys_write_file(dm_in const dao_serve_keys_st *pstKeys,
                                          dm_in uint16 u16Port, dm_in const char *pcPath,
                                          dm_out dao_error_st *pstErr)
{
  const char *pcSep = NULL;
  dm_json_mut_doc_t *pstMut = NULL;
  dm_json_mut_val_t *pstRoot = NULL;
  dm_json_mut_val_t *pstRoles = NULL;
  char *pcJson = NULL;
  size_t uJsonLen = 0u;
  int iRc = DM_OK;

  if ((NULL == pstKeys) || (NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid token file arguments");
  }
  pcSep = dao_path_last_sep(pcPath);
  if (NULL != pcSep)
  {
    dao_sb_st stDir;
    dao_sb_init(&stDir);
    (void)dao_sb_append_n(&stDir, pcPath, (size_t)(pcSep - pcPath));
    (void)dm_fs_mkdir_p(stDir.pcData, 0700);
    dao_sb_free(&stDir);
  }
  pstMut = dm_json_mut_new(DM_TRUE);
  if (NULL == pstMut)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory writing serve token file");
  }
  pstRoot = dm_json_mut_obj(pstMut);
  pstRoles = dm_json_mut_obj(pstMut);
  if ((NULL == pstRoot) || (NULL == pstRoles))
  {
    dm_json_mut_free(pstMut);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory building serve token JSON");
  }
  (void)dm_json_mut_obj_add_str(pstMut, pstRoles, dao_role_zh(DAO_ROLE_DIRECTOR),
                                pstKeys->acDirector);
  (void)dm_json_mut_obj_add_str(pstMut, pstRoles, dao_role_zh(DAO_ROLE_QC), pstKeys->acQc);
  (void)dm_json_mut_obj_add_str(pstMut, pstRoles, dao_role_zh(DAO_ROLE_USER), pstKeys->acUser);
  (void)dm_json_mut_obj_add_str(pstMut, pstRoles, dao_role_zh(DAO_ROLE_MEASURE),
                                pstKeys->acMeasure);
  /* 兼写顶层扁平键（对齐旧 serve.rs）与结构化 roles/post_secret 字段，保证新旧宿主兼容 */
  (void)dm_json_mut_obj_add_int(pstMut, pstRoot, "port", (int64)u16Port);
  (void)dm_json_mut_obj_add_str(pstMut, pstRoot, dao_role_zh(DAO_ROLE_DIRECTOR),
                                pstKeys->acDirector);
  (void)dm_json_mut_obj_add_str(pstMut, pstRoot, dao_role_zh(DAO_ROLE_QC), pstKeys->acQc);
  (void)dm_json_mut_obj_add_str(pstMut, pstRoot, dao_role_zh(DAO_ROLE_USER), pstKeys->acUser);
  (void)dm_json_mut_obj_add_str(pstMut, pstRoot, dao_role_zh(DAO_ROLE_MEASURE), pstKeys->acMeasure);
  (void)dm_json_mut_obj_add_str(pstMut, pstRoot, "\xe5\xb2\x97\xe4\xbd\x8d\xe5\xaf\x86\xe9\x92\xa5",
                                pstKeys->acPostSecret);
  (void)dm_json_mut_obj_put(pstMut, pstRoot, "roles", pstRoles);
  (void)dm_json_mut_obj_add_str(pstMut, pstRoot, "post_secret", pstKeys->acPostSecret);
  dm_json_mut_set_root(pstMut, pstRoot);

  pcJson = dm_json_write_sensitive(pstMut, &uJsonLen);
  dm_json_mut_free(pstMut);
  if (NULL == pcJson)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to serialize serve token file: %s", pcPath);
  }
  iRc = dm_fs_write_atomic(pcPath, pcJson, uJsonLen, 0600);
  dm_json_free_sensitive(pcJson);
  if (DM_OK != iRc)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to write serve token file: %s", pcPath);
  }
  return DAO_ERR_OK;
}

bool_t dao_serve_keys_auth(dm_in const dao_serve_keys_st *pstKeys, dm_in const char *pcToken,
                           dm_in const char *pcPost, dm_out dao_role_et *peRole,
                           dm_out dao_sb_st *pstName)
{
  const char *pcTrim = NULL;
  size_t uTrimLen = 0u;
  char acExpected[DAO_SERVE_POST_TOK_LEN + 1u];

  if ((NULL == pstKeys) || (NULL == pcToken) || ('\0' == pcToken[0]) || (NULL == peRole) ||
      (NULL == pstName))
  {
    return DM_FALSE;
  }
  dao_sb_clear(pstName);
  if (DM_TRUE == dao__ct_eq(pcToken, pstKeys->acDirector))
  {
    *peRole = DAO_ROLE_DIRECTOR;
    (void)dao_sb_append(pstName, dao_role_zh(DAO_ROLE_DIRECTOR));
    return DM_TRUE;
  }
  if (DM_TRUE == dao__ct_eq(pcToken, pstKeys->acQc))
  {
    *peRole = DAO_ROLE_QC;
    (void)dao_sb_append(pstName, dao_role_zh(DAO_ROLE_QC));
    return DM_TRUE;
  }
  if (DM_TRUE == dao__ct_eq(pcToken, pstKeys->acUser))
  {
    *peRole = DAO_ROLE_USER;
    (void)dao_sb_append(pstName, dao_role_zh(DAO_ROLE_USER));
    return DM_TRUE;
  }
  if (DM_TRUE == dao__ct_eq(pcToken, pstKeys->acMeasure))
  {
    *peRole = DAO_ROLE_MEASURE;
    (void)dao_sb_append(pstName, dao_role_zh(DAO_ROLE_MEASURE));
    return DM_TRUE;
  }
  dao__trim_span(pcPost, &pcTrim, &uTrimLen);
  if ((uTrimLen > 0u) &&
      (DAO_ERR_OK == dao_serve_post_token(pstKeys->acPostSecret, pcPost, acExpected)))
  {
    bool_t bMatch = dao__ct_eq(pcToken, acExpected);
    dm_mem_zeroize(acExpected, sizeof(acExpected));
    if (DM_TRUE == bMatch)
    {
      *peRole = DAO_ROLE_POST;
      (void)dao_sb_append_n(pstName, pcTrim, uTrimLen);
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static const char *dao__dm_json_str_field(dm_in const dm_json_val_t *pstObj, dm_in const char *pcKey)
{
  const dm_json_val_t *pstV = dm_json_obj_get(pstObj, pcKey);

  return dm_json_val_str(pstV, NULL);
}

dao_err_code_et dao_serve_token_read_for(dm_in uint16 u16Port, dm_in dao_role_et eRole,
                                         dm_in const char *pcName, dm_out dao_sb_st *pstOutTok,
                                         dm_out dao_error_st *pstErr)
{
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  dm_json_doc_t *pstDoc = NULL;
  const dm_json_val_t *pstRoot = NULL;
  int iJsonErr = DM_OK;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstOutTok)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid output buffer");
  }
  dao_sb_clear(pstOutTok);
  dao_sb_init(&stPath);
  eRc = dao_serve_token_file(u16Port, &stPath);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stPath);
    return dao_err_set(pstErr, eRc, "unable to resolve serve token file path");
  }
  if (DM_OK != dm_fs_read_file(stPath.pcData, (size_t)65536u, &pcRaw, &uRawLen))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "serve token file not found: %s", stPath.pcData);
    dao_sb_free(&stPath);
    return eRc;
  }
  dao_sb_free(&stPath);
  pstDoc = dm_json_read_sensitive(pcRaw, uRawLen, (size_t)65536u, &iJsonErr);
  dm_mem_zeroize(pcRaw, uRawLen);
  dm_free(pcRaw);
  if (NULL == pstDoc)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid serve token JSON");
  }
  pstRoot = dm_json_doc_root(pstDoc);
  if (DAO_ROLE_POST == eRole)
  {
    const char *pcSec = dao__dm_json_str_field(pstRoot, "post_secret");
    char acPostTok[DAO_SERVE_POST_TOK_LEN + 1u];
    if (NULL == pcSec)
    {
      pcSec = dao__dm_json_str_field(pstRoot, "\xe5\xb2\x97\xe4\xbd\x8d\xe5\xaf\x86\xe9\x92\xa5");
    }
    if ((NULL == pcName) || ('\0' == pcName[0]))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "post role requires --name");
    }
    else if (DAO_ERR_OK != dao_serve_post_token(pcSec, pcName, acPostTok))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "invalid post name or missing post_secret");
    }
    else
    {
      eRc = dao_sb_append(pstOutTok, acPostTok);
    }
    dm_mem_zeroize(acPostTok, sizeof(acPostTok));
  }
  else
  {
    const dm_json_val_t *pstRoles = dm_json_obj_get(pstRoot, "roles");
    const char *pcTok = dao__dm_json_str_field(pstRoles, dao_role_zh(eRole));
    if (NULL == pcTok)
    {
      pcTok = dao__dm_json_str_field(pstRoot, dao_role_zh(eRole));
    }
    if ((NULL == pcTok) || ('\0' == pcTok[0]))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "role token not found");
    }
    else
    {
      eRc = dao_sb_append(pstOutTok, pcTok);
    }
  }
  dm_json_doc_free(pstDoc);
  return eRc;
}

static bool_t dao__valid_port_suffix(dm_in const char *pcColon, dm_in uint16 u16ExpectPort)
{
  unsigned long ulVal = 0u;
  size_t uDigits = 0u;
  const char *pcCur = pcColon;

  if ((NULL == pcCur) || ('\0' == *pcCur))
  {
    return DM_TRUE;
  }
  if (':' != *pcCur)
  {
    return DM_FALSE;
  }
  pcCur++;
  if ('\0' == *pcCur)
  {
    return DM_FALSE;
  }
  while ('\0' != *pcCur)
  {
    if ((0 == isdigit((unsigned char)*pcCur)) || (uDigits >= 5u))
    {
      return DM_FALSE;
    }
    ulVal = ulVal * 10u + (unsigned long)(*pcCur - '0');
    uDigits++;
    pcCur++;
  }
  if ((0u == ulVal) || (ulVal > 65535u))
  {
    return DM_FALSE;
  }
  if ((0u != u16ExpectPort) && ((uint16)ulVal != u16ExpectPort))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

static bool_t dao__parse_ipv4_octets(dm_in const char *pcHost, dm_out uint8 auOut[4])
{
  const char *pcCur = pcHost;
  size_t uPart = 0u;

  if ((NULL == pcHost) || ('\0' == pcHost[0]))
  {
    return DM_FALSE;
  }
  for (uPart = 0u; uPart < 4u; uPart++)
  {
    unsigned int uVal = 0u;
    size_t uDigits = 0u;
    if (('0' == *pcCur) && (0 != isdigit((unsigned char)pcCur[1])))
    {
      return DM_FALSE;
    }
    while ((0 != isdigit((unsigned char)*pcCur)) && (uDigits < 3u))
    {
      uVal = uVal * 10u + (unsigned int)(*pcCur - '0');
      pcCur++;
      uDigits++;
    }
    if ((0u == uDigits) || (uVal > 255u))
    {
      return DM_FALSE;
    }
    auOut[uPart] = (uint8)uVal;
    if (uPart < 3u)
    {
      if ('.' != *pcCur)
      {
        return DM_FALSE;
      }
      pcCur++;
    }
  }
  return ('\0' == *pcCur) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__is_private_ipv4(dm_in const char *pcHost)
{
  uint8 auOct[4];

  if (DM_FALSE == dao__parse_ipv4_octets(pcHost, auOct))
  {
    return DM_FALSE;
  }
  if ((127u == auOct[0]) || (10u == auOct[0]))
  {
    return DM_TRUE;
  }
  if ((172u == auOct[0]) && (auOct[1] >= 16u) && (auOct[1] <= 31u))
  {
    return DM_TRUE;
  }
  if ((192u == auOct[0]) && (168u == auOct[1]))
  {
    return DM_TRUE;
  }
  if ((100u == auOct[0]) && (auOct[1] >= 64u) && (auOct[1] <= 127u))
  {
    return DM_TRUE;
  }
  if ((169u == auOct[0]) && (254u == auOct[1]))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__is_private_ipv6(dm_in const char *pcHost)
{
  struct sockaddr_in6 stAddr6;
  const uint8 *puBytes = NULL;
  size_t uIdx = 0u;
  bool_t bLoopback = DM_TRUE;

  if ((NULL == pcHost) || (0 != dm_ip6_addr(pcHost, 0, &stAddr6)))
  {
    return DM_FALSE;
  }
  puBytes = (const uint8 *)&stAddr6.sin6_addr;
  for (uIdx = 0u; uIdx < 15u; uIdx++)
  {
    if (0u != puBytes[uIdx])
    {
      bLoopback = DM_FALSE;
      break;
    }
  }
  if ((DM_TRUE == bLoopback) && (1u == puBytes[15]))
  {
    return DM_TRUE;
  }
  /* RFC4193 ULA (fc00::/7) */
  if (0xFCu == (puBytes[0] & 0xFEu))
  {
    return DM_TRUE;
  }
  /* RFC4291 Link-Local (fe80::/10) */
  if ((0xFEu == puBytes[0]) && (0x80u == (puBytes[1] & 0xC0u)))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__host_split_port(dm_in const char *pcRaw, dm_out char acHost[160],
                                   dm_out bool_t *pbBracketedV6, dm_out const char **ppcPortColon)
{
  size_t uLen = strlen(pcRaw);
  size_t uIdx = 0u;
  size_t uHostLen = 0u;

  *pbBracketedV6 = DM_FALSE;
  *ppcPortColon = "";
  acHost[0] = '\0';
  if ((0u == uLen) || (uLen >= 160u))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcRaw[uIdx];
    if ((uCh <= 0x20u) || (uCh >= 0x7Fu) || ('@' == uCh))
    {
      return DM_FALSE;
    }
  }
  if ('[' == pcRaw[0])
  {
    const char *pcClose = strchr(pcRaw + 1, ']');
    if ((NULL == pcClose) || (pcClose == pcRaw + 1))
    {
      return DM_FALSE;
    }
    uHostLen = (size_t)(pcClose - (pcRaw + 1));
    if (uHostLen >= 160u)
    {
      return DM_FALSE;
    }
    for (uIdx = 0u; uIdx < uHostLen; uIdx++)
    {
      acHost[uIdx] = (char)tolower((unsigned char)pcRaw[1u + uIdx]);
    }
    acHost[uHostLen] = '\0';
    *pbBracketedV6 = DM_TRUE;
    *ppcPortColon = pcClose + 1;
    return DM_TRUE;
  }
  {
    const char *pcColon = strchr(pcRaw, ':');
    if (NULL != pcColon)
    {
      if (NULL != strchr(pcColon + 1, ':'))
      {
        return DM_FALSE;
      }
      uHostLen = (size_t)(pcColon - pcRaw);
      *ppcPortColon = pcColon;
    }
    else
    {
      uHostLen = uLen;
    }
    if ((0u == uHostLen) || (uHostLen >= 160u))
    {
      return DM_FALSE;
    }
    for (uIdx = 0u; uIdx < uHostLen; uIdx++)
    {
      acHost[uIdx] = (char)tolower((unsigned char)pcRaw[uIdx]);
    }
    acHost[uHostLen] = '\0';
  }
  return DM_TRUE;
}

bool_t dao_serve_host_ok_ex(dm_in const char *pcHost, dm_in uint16 u16Port,
                            dm_in const dao_host_policy_st *pstPolicy)
{
  char acHost[160];
  bool_t bBracketedV6 = DM_FALSE;
  const char *pcColon = "";
  bool_t bLan = ((NULL != pstPolicy) && (DM_TRUE == pstPolicy->bLanMode)) ? DM_TRUE : DM_FALSE;
  size_t uIdx = 0u;

  if ((NULL == pcHost) || ('\0' == pcHost[0]))
  {
    return DM_FALSE;
  }
  if (DM_FALSE == dao__host_split_port(pcHost, acHost, &bBracketedV6, &pcColon))
  {
    return DM_FALSE;
  }
  if ('\0' != pcColon[0])
  {
    if (DM_FALSE == dao__valid_port_suffix(pcColon, u16Port))
    {
      return DM_FALSE;
    }
  }
  else if ((DM_TRUE == bLan) && (0u != u16Port) && (80u != u16Port))
  {
    return DM_FALSE;
  }

  if (DM_FALSE == bLan)
  {
    if (DM_TRUE == bBracketedV6)
    {
      return DM_FALSE;
    }
    return ((0 == strcmp(acHost, "127.0.0.1")) || (0 == strcmp(acHost, "localhost"))) ? DM_TRUE
                                                                                       : DM_FALSE;
  }

  /* LAN 模式：放行回环 + 精确绑定 IP（或通配绑定下的私网字面量）+ 显式 allow_hosts */
  if ((DM_FALSE == bBracketedV6) &&
      ((0 == strcmp(acHost, "127.0.0.1")) || (0 == strcmp(acHost, "localhost"))))
  {
    return DM_TRUE;
  }
  if ((DM_TRUE == bBracketedV6) && (0 == strcmp(acHost, "::1")))
  {
    return DM_TRUE;
  }
  if (NULL != pstPolicy)
  {
    bool_t bWildcard = ((0 == strcmp(pstPolicy->acBindIp, "0.0.0.0")) ||
                        (0 == strcmp(pstPolicy->acBindIp, "::")))
                           ? DM_TRUE
                           : DM_FALSE;
    if (DM_FALSE == bWildcard)
    {
      bool_t bBindV6 = (NULL != strchr(pstPolicy->acBindIp, ':')) ? DM_TRUE : DM_FALSE;
      if ((bBindV6 == bBracketedV6) && (0 == dao_strcasecmp(acHost, pstPolicy->acBindIp)))
      {
        return DM_TRUE;
      }
    }
    else
    {
      if ((DM_FALSE == bBracketedV6) && (DM_TRUE == dao__is_private_ipv4(acHost)))
      {
        return DM_TRUE;
      }
      if ((DM_TRUE == bBracketedV6) && (DM_TRUE == dao__is_private_ipv6(acHost)))
      {
        return DM_TRUE;
      }
    }
    for (uIdx = 0u; uIdx < pstPolicy->uAllowHostLen; uIdx++)
    {
      const char *pcAllow = pstPolicy->aacAllowHosts[uIdx];
      if (('\0' == pcAllow[0]) || (NULL != strchr(pcAllow, '*')))
      {
        continue;
      }
      if (0 == dao_strcasecmp(acHost, pcAllow))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

bool_t dao_serve_host_ok(dm_in const char *pcHost, dm_in uint16 u16Port)
{
  const char *pcTrim = NULL;
  size_t uLen = 0u;
  char acBuf[128];
  size_t uIdx = 0u;

  dao__trim_span(pcHost, &pcTrim, &uLen);
  if ((0u == uLen) || (uLen >= sizeof(acBuf)))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    acBuf[uIdx] = (char)tolower((unsigned char)pcTrim[uIdx]);
  }
  acBuf[uLen] = '\0';
  if (0 == strncmp(acBuf, "127.0.0.1", 9u))
  {
    return dao__valid_port_suffix(acBuf + 9, u16Port);
  }
  if (0 == strncmp(acBuf, "localhost", 9u))
  {
    return dao__valid_port_suffix(acBuf + 9, u16Port);
  }
  return DM_FALSE;
}

bool_t dao_serve_allowed_origin(dm_in const char *pcOrigin)
{
  static const char *const s_apcPrefixes[] = {
      "http://localhost",       "http://127.0.0.1",        "tauri://localhost",
      "http://tauri.localhost", "https://tauri.localhost",
  };
  const char *pcTrim = NULL;
  size_t uLen = 0u;
  char acBuf[256];
  size_t uIdx = 0u;

  dao__trim_span(pcOrigin, &pcTrim, &uLen);
  if ((0u == uLen) || (uLen >= sizeof(acBuf)))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    acBuf[uIdx] = (char)tolower((unsigned char)pcTrim[uIdx]);
  }
  acBuf[uLen] = '\0';
  for (uIdx = 0u; uIdx < sizeof(s_apcPrefixes) / sizeof(s_apcPrefixes[0]); uIdx++)
  {
    size_t uPLen = strlen(s_apcPrefixes[uIdx]);
    if (0 == strncmp(acBuf, s_apcPrefixes[uIdx], uPLen))
    {
      return dao__valid_port_suffix(acBuf + uPLen, 0u);
    }
  }
  return DM_FALSE;
}

static int dao__hex_val(dm_in char cCh)
{
  if ((cCh >= '0') && (cCh <= '9'))
  {
    return cCh - '0';
  }
  if ((cCh >= 'a') && (cCh <= 'f'))
  {
    return 10 + (cCh - 'a');
  }
  if ((cCh >= 'A') && (cCh <= 'F'))
  {
    return 10 + (cCh - 'A');
  }
  return -1;
}

void dao_serve_percent_decode(dm_in const char *pcIn, dm_out dao_sb_st *pstOut)
{
  size_t uIdx = 0u;
  size_t uLen = 0u;

  if (NULL == pstOut)
  {
    return;
  }
  dao_sb_clear(pstOut);
  if (NULL == pcIn)
  {
    return;
  }
  uLen = strlen(pcIn);
  while (uIdx < uLen)
  {
    if (('%' == pcIn[uIdx]) && (uIdx + 2u < uLen))
    {
      int iHi = dao__hex_val(pcIn[uIdx + 1u]);
      int iLo = dao__hex_val(pcIn[uIdx + 2u]);
      if ((iHi >= 0) && (iLo >= 0))
      {
        (void)dao_sb_append_ch(pstOut, (char)((iHi << 4) | iLo));
        uIdx += 3u;
        continue;
      }
    }
    (void)dao_sb_append_ch(pstOut, pcIn[uIdx]);
    uIdx++;
  }
  return;
}

void dao_serve_percent_encode(dm_in const char *pcIn, dm_out dao_sb_st *pstOut)
{
  static const char s_acUpperHex[16] = {'0', '1', '2', '3', '4', '5', '6', '7',
                                        '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};
  size_t uIdx = 0u;

  if (NULL == pstOut)
  {
    return;
  }
  dao_sb_clear(pstOut);
  if (NULL == pcIn)
  {
    return;
  }
  for (uIdx = 0u; '\0' != pcIn[uIdx]; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcIn[uIdx];
    bool_t bUnreserved = ((0 != isalnum(uCh)) || ('-' == uCh) || ('_' == uCh) || ('.' == uCh) ||
                          ('~' == uCh))
                             ? DM_TRUE
                             : DM_FALSE;
    if (DM_TRUE == bUnreserved)
    {
      (void)dao_sb_append_ch(pstOut, (char)uCh);
    }
    else
    {
      char acEsc[4];
      acEsc[0] = '%';
      acEsc[1] = s_acUpperHex[(uCh >> 4u) & 0x0Fu];
      acEsc[2] = s_acUpperHex[uCh & 0x0Fu];
      acEsc[3] = '\0';
      (void)dao_sb_append_n(pstOut, acEsc, 3u);
    }
  }
  return;
}

bool_t dao_serve_query_value(dm_in const char *pcQuery, dm_in const char *pcKey,
                             dm_out dao_sb_st *pstOut)
{
  const char *pcCur = pcQuery;
  size_t uKeyLen = 0u;

  if ((NULL == pcQuery) || (NULL == pcKey) || (NULL == pstOut))
  {
    return DM_FALSE;
  }
  uKeyLen = strlen(pcKey);
  dao_sb_clear(pstOut);
  while ('\0' != *pcCur)
  {
    const char *pcAmp = strchr(pcCur, '&');
    size_t uSegLen = (NULL != pcAmp) ? (size_t)(pcAmp - pcCur) : strlen(pcCur);
    if ((uSegLen > uKeyLen) && (0 == strncmp(pcCur, pcKey, uKeyLen)) && ('=' == pcCur[uKeyLen]))
    {
      dao_sb_st stRaw;
      dao_sb_init(&stRaw);
      (void)dao_sb_append_n(&stRaw, pcCur + uKeyLen + 1u, uSegLen - uKeyLen - 1u);
      dao_serve_percent_decode((NULL != stRaw.pcData) ? stRaw.pcData : "", pstOut);
      dao_sb_free(&stRaw);
      return DM_TRUE;
    }
    if (NULL == pcAmp)
    {
      break;
    }
    pcCur = pcAmp + 1;
  }
  return DM_FALSE;
}

dao_err_code_et dao_serve_build_page(dm_out dao_sb_st *pstOutHtml)
{
  const char *pcHtml = (const char *)g_auDaoWebIndexHtml;
  size_t uHtmlLen = g_auDaoWebIndexHtmlLen;
  size_t uMarkLen = strlen(s_acFontMarker);
  size_t uIdx = 0u;

  if (NULL == pstOutHtml)
  {
    return DAO_ERR_ARGS;
  }
  dao_sb_clear(pstOutHtml);
  for (uIdx = 0u; uIdx + uMarkLen <= uHtmlLen; uIdx++)
  {
    if (0 == memcmp(pcHtml + uIdx, s_acFontMarker, uMarkLen))
    {
      if ((DAO_ERR_OK != dao_sb_append_n(pstOutHtml, pcHtml, uIdx)) ||
          (DAO_ERR_OK !=
           dao_sb_append_n(pstOutHtml, (const char *)g_auDaoWebInterCss, g_auDaoWebInterCssLen)) ||
          (DAO_ERR_OK !=
           dao_sb_append_n(pstOutHtml, pcHtml + uIdx + uMarkLen, uHtmlLen - uIdx - uMarkLen)))
      {
        return DAO_ERR_IO;
      }
      return DAO_ERR_OK;
    }
  }
  return dao_sb_append_n(pstOutHtml, pcHtml, uHtmlLen);
}
