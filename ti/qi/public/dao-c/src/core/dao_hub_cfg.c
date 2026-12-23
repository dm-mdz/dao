/**
 ******************************************************************************
 * @file    dao_hub_cfg.c
 * @author  dao
 * @version 0.2.1
 * @brief   可选 LAN Hub 配置解析（DAO-115）：--no-hub > env > <local_dir>/hub.json。
 *
 * 契约：
 * - 零进程级缓存：每次调用实时读取 <local_dir>/hub.json，使常驻 MCP 零重启热生效；
 * - 安全红线（P2-2）：解析 JSON 后第一步即硬拒任何明文 token / hub_token / propose_token 键
 *   （优先于 enabled:false 校验），绝不允许借禁用开关藏匿明文口令；
 * - 防静默降级：hub.json 存在但语法错、含明文口令或 hub_url 非法时 Fail-Fast 暴露错误；
 * - 口令加载优先级：env DAO_HUB_TOKEN_FILE > env DAO_HUB_TOKEN > hub.json token_file，
 *   全路径 dm_mem_zeroize 擦零且错误文案绝不回显口令内容。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isspace */
#include <math.h>   /* isfinite */
#include <stdio.h>  /* snprintf */
#include <string.h> /* memcpy / memset / strlen */

#define DAO__HUB_CFG_MAX_BYTES ((size_t)16384u)
#define DAO__HUB_MAX_TOKEN_FILE ((size_t)4096u)
#define DAO__HUB_MIN_TIMEOUT_MS 500u
#define DAO__HUB_MAX_TIMEOUT_MS 60000u

static void dao__hub_cfg_trim_span(dm_in const char *pcIn, dm_out const char **ppcStart,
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

static bool_t dao__hub_cfg_has_forbidden_token_key(dm_in const dao_json_st *pstDoc)
{
  size_t uIdx = 0u;

  if ((NULL == pstDoc) || (DAO_JSON_OBJ != pstDoc->eType))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstDoc->u.stObj.uLen; uIdx++)
  {
    const char *pcKey = pstDoc->u.stObj.pstItems[uIdx].pcKey;
    if ((NULL != pcKey) && ((0 == dao_strcasecmp(pcKey, "token")) ||
                            (0 == dao_strcasecmp(pcKey, "hub_token")) ||
                            (0 == dao_strcasecmp(pcKey, "propose_token"))))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

dao_err_code_et dao_hub_local_dir(dm_out dao_sb_st *pstOutDir)
{
  char acEnv[1024];
  size_t uSz = sizeof(acEnv);

  if (NULL == pstOutDir)
  {
    return DAO_ERR_ARGS;
  }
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

dao_err_code_et dao_hub_config_resolve(dm_in bool_t bNoHub, dm_out dao_hub_cfg_st *pstOut,
                                       dm_out dao_error_st *pstErr)
{
  char acEnvUrl[512];
  const char *pcTrim = NULL;
  size_t uLen = 0u;
  dao_sb_st stDir;
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  dao_json_st *pstDoc = NULL;
  dao_error_st stParseErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstOut)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid hub config output");
  }
  memset(pstOut, 0, sizeof(*pstOut));
  pstOut->eSource = DAO_HUB_SRC_NONE;

  if (DM_TRUE == bNoHub)
  {
    return DAO_ERR_OK;
  }

  /* 优先级 1：环境变量 DAO_HUB_URL */
  if (DM_OK == dao_plat_getenv("DAO_HUB_URL", acEnvUrl, sizeof(acEnvUrl)))
  {
    dao__hub_cfg_trim_span(acEnvUrl, &pcTrim, &uLen);
    if (uLen > 0u)
    {
      char acHost[256];
      uint16 u16Port = 0u;
      if (uLen >= sizeof(pstOut->acUrl))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL too long");
      }
      memcpy(pstOut->acUrl, pcTrim, uLen);
      pstOut->acUrl[uLen] = '\0';
      eRc = dao_http_parse_url(pstOut->acUrl, acHost, sizeof(acHost), &u16Port, pstErr);
      if (DAO_ERR_OK != eRc)
      {
        pstOut->acUrl[0] = '\0';
        return eRc;
      }
      pstOut->eSource = DAO_HUB_SRC_ENV;
      return DAO_ERR_OK;
    }
  }

  /* 优先级 2：<local_dir>/hub.json（零缓存每次实时读取） */
  dao_sb_init(&stDir);
  dao_sb_init(&stPath);
  if (DAO_ERR_OK != dao_hub_local_dir(&stDir))
  {
    dao_sb_free(&stPath);
    dao_sb_free(&stDir);
    return DAO_ERR_OK;
  }
  (void)dao_plat_path_join(&stPath, stDir.pcData, "hub.json");
  dao_sb_free(&stDir);
  if (DM_FALSE == dao_plat_path_is_file(stPath.pcData))
  {
    dao_sb_free(&stPath);
    return DAO_ERR_OK;
  }
  (void)snprintf(pstOut->acConfigPath, sizeof(pstOut->acConfigPath), "%s", stPath.pcData);

  /* 步骤 ①：读取并解析 JSON */
  if ((DM_OK != dm_fs_read_file(stPath.pcData, DAO__HUB_CFG_MAX_BYTES, &pcRaw, &uRawLen)) ||
      (NULL == pcRaw))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "failed to read hub.json (max %u bytes): %s",
                      (unsigned)DAO__HUB_CFG_MAX_BYTES, stPath.pcData);
    dao_sb_free(&stPath);
    return eRc;
  }
  dao_err_clear(&stParseErr);
  eRc = dao_json_parse(pcRaw, &pstDoc, &stParseErr);
  dm_mem_zeroize(pcRaw, uRawLen);
  dm_free(pcRaw);
  pcRaw = NULL;
  if ((DAO_ERR_OK != eRc) || (NULL == pstDoc) || (DAO_JSON_OBJ != pstDoc->eType))
  {
    dao_json_free(pstDoc);
    eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "invalid hub.json (%s): %s", stPath.pcData,
                      ('\0' != stParseErr.acMessage[0]) ? stParseErr.acMessage
                                                        : "root must be a JSON object");
    dao_sb_free(&stPath);
    return eRc;
  }

  /* 步骤 ②（P2-2 安全红线，优先于 enabled:false）：硬拒明文口令键 */
  if (DM_TRUE == dao__hub_cfg_has_forbidden_token_key(pstDoc))
  {
    dao_json_free(pstDoc);
    dao_sb_free(&stPath);
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "hub.json must not contain plaintext token; store token in a 0600 file and "
                       "reference it via token_file");
  }

  /* 步骤 ③：检查可选 enabled 开关 */
  {
    const dao_json_st *pstEn = dao_json_obj_get(pstDoc, "enabled");
    if (NULL != pstEn)
    {
      if (DAO_JSON_BOOL != pstEn->eType)
      {
        dao_json_free(pstDoc);
        dao_sb_free(&stPath);
        return dao_err_set(pstErr, DAO_ERR_ARGS, "hub.json field 'enabled' must be a boolean");
      }
      if (DM_FALSE == pstEn->u.bVal)
      {
        dao_json_free(pstDoc);
        dao_sb_free(&stPath);
        pstOut->eSource = DAO_HUB_SRC_NONE;
        return DAO_ERR_OK;
      }
    }
  }

  /* 步骤 ④：校验 hub_url、可选 token_file 与可选 timeout_ms */
  {
    const dao_json_st *pstUrl = dao_json_obj_get(pstDoc, "hub_url");
    const dao_json_st *pstTf = dao_json_obj_get(pstDoc, "token_file");
    const dao_json_st *pstTo = dao_json_obj_get(pstDoc, "timeout_ms");
    char acHost[256];
    uint16 u16Port = 0u;

    if ((NULL == pstUrl) || (DAO_JSON_STR != pstUrl->eType))
    {
      dao_json_free(pstDoc);
      dao_sb_free(&stPath);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "hub.json missing string field 'hub_url'");
    }
    dao__hub_cfg_trim_span(pstUrl->u.pcStr, &pcTrim, &uLen);
    if ((0u == uLen) || (uLen >= sizeof(pstOut->acUrl)))
    {
      dao_json_free(pstDoc);
      dao_sb_free(&stPath);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "hub.json 'hub_url' is empty or too long");
    }
    memcpy(pstOut->acUrl, pcTrim, uLen);
    pstOut->acUrl[uLen] = '\0';
    eRc = dao_http_parse_url(pstOut->acUrl, acHost, sizeof(acHost), &u16Port, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      pstOut->acUrl[0] = '\0';
      dao_json_free(pstDoc);
      dao_sb_free(&stPath);
      return eRc;
    }

    if ((NULL != pstTf) && (DAO_JSON_NULL != pstTf->eType))
    {
      if (DAO_JSON_STR != pstTf->eType)
      {
        dao_json_free(pstDoc);
        dao_sb_free(&stPath);
        return dao_err_set(pstErr, DAO_ERR_ARGS, "hub.json field 'token_file' must be a string");
      }
      dao__hub_cfg_trim_span(pstTf->u.pcStr, &pcTrim, &uLen);
      if (uLen >= sizeof(pstOut->acTokenFile))
      {
        dao_json_free(pstDoc);
        dao_sb_free(&stPath);
        return dao_err_set(pstErr, DAO_ERR_ARGS, "hub.json 'token_file' path too long");
      }
      if (uLen > 0u)
      {
        memcpy(pstOut->acTokenFile, pcTrim, uLen);
        pstOut->acTokenFile[uLen] = '\0';
      }
    }

    if ((NULL != pstTo) && (DAO_JSON_NULL != pstTo->eType))
    {
      double dMs = 0.0;
      if (DAO_JSON_INT == pstTo->eType)
      {
        dMs = (double)pstTo->u.i64Val;
      }
      else if (DAO_JSON_NUM == pstTo->eType)
      {
        dMs = pstTo->u.dVal;
      }
      else
      {
        dao_json_free(pstDoc);
        dao_sb_free(&stPath);
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "hub.json field 'timeout_ms' must be a positive number");
      }
      if ((0 == isfinite(dMs)) || (dMs <= 0.0))
      {
        dao_json_free(pstDoc);
        dao_sb_free(&stPath);
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "hub.json field 'timeout_ms' must be a positive number");
      }
      if (dMs < (double)DAO__HUB_MIN_TIMEOUT_MS)
      {
        pstOut->u32TimeoutMs = DAO__HUB_MIN_TIMEOUT_MS;
      }
      else if (dMs > (double)DAO__HUB_MAX_TIMEOUT_MS)
      {
        pstOut->u32TimeoutMs = DAO__HUB_MAX_TIMEOUT_MS;
      }
      else
      {
        pstOut->u32TimeoutMs = (uint32)dMs;
      }
    }
  }

  pstOut->eSource = DAO_HUB_SRC_FILE;
  dao_json_free(pstDoc);
  dao_sb_free(&stPath);
  return DAO_ERR_OK;
}

bool_t dao_hub_config_present(dm_in bool_t bNoHub)
{
  char acEnvUrl[512];
  const char *pcTrim = NULL;
  size_t uLen = 0u;
  dao_sb_st stDir;
  dao_sb_st stPath;
  dao_hub_cfg_st stCfg;
  dao_error_st stIgn;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (DM_TRUE == bNoHub)
  {
    return DM_FALSE;
  }
  if (DM_OK == dao_plat_getenv("DAO_HUB_URL", acEnvUrl, sizeof(acEnvUrl)))
  {
    dao__hub_cfg_trim_span(acEnvUrl, &pcTrim, &uLen);
    if (uLen > 0u)
    {
      return DM_TRUE;
    }
  }
  dao_sb_init(&stDir);
  dao_sb_init(&stPath);
  if (DAO_ERR_OK != dao_hub_local_dir(&stDir))
  {
    dao_sb_free(&stPath);
    dao_sb_free(&stDir);
    return DM_FALSE;
  }
  (void)dao_plat_path_join(&stPath, stDir.pcData, "hub.json");
  dao_sb_free(&stDir);
  if (DM_FALSE == dao_plat_path_is_file(stPath.pcData))
  {
    dao_sb_free(&stPath);
    return DM_FALSE;
  }
  dao_sb_free(&stPath);

  /* 存在 hub.json 时：若解析/安全校验失败必须返回 DM_TRUE 触发 Fail-Fast，严禁静默降级！ */
  dao_err_clear(&stIgn);
  eRc = dao_hub_config_resolve(DM_FALSE, &stCfg, &stIgn);
  if (DAO_ERR_OK != eRc)
  {
    return DM_TRUE;
  }
  return (DAO_HUB_SRC_NONE != stCfg.eSource) ? DM_TRUE : DM_FALSE;
}

static dao_err_code_et dao__hub_read_token_file(dm_in const char *pcPath, dm_in const char *pcLabel,
                                                dm_out char *pcTokOut, dm_in size_t uCap,
                                                dm_out dao_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  const char *pcTokStart = NULL;
  size_t uTokLen = 0u;

  if ((DM_OK != dm_fs_read_file(pcPath, DAO__HUB_MAX_TOKEN_FILE, &pcRaw, &uRawLen)) ||
      (NULL == pcRaw))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "failed to read %s: %s", pcLabel, pcPath);
  }
  dao__hub_cfg_trim_span(pcRaw, &pcTokStart, &uTokLen);
  if ((0u == uTokLen) || (uTokLen >= uCap))
  {
    dm_mem_zeroize(pcRaw, uRawLen);
    dm_free(pcRaw);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "%s is empty or token too long", pcLabel);
  }
  memcpy(pcTokOut, pcTokStart, uTokLen);
  pcTokOut[uTokLen] = '\0';
  dm_mem_zeroize(pcRaw, uRawLen);
  dm_free(pcRaw);
  return DAO_ERR_OK;
}

dao_err_code_et dao_hub_load_token_ex(dm_in const dao_hub_cfg_st *pstCfg, dm_out char *pcTokOut,
                                      dm_in size_t uCap, dm_out dao_error_st *pstErr)
{
  char acPath[1024];
  char acEnv[256];
  const char *pcTrim = NULL;
  size_t uLen = 0u;

  if ((NULL == pcTokOut) || (uCap < 2u))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid hub token buffer");
  }
  pcTokOut[0] = '\0';

  /* 优先级 1：env DAO_HUB_TOKEN_FILE */
  if (DM_OK == dao_plat_getenv("DAO_HUB_TOKEN_FILE", acPath, sizeof(acPath)))
  {
    dao__hub_cfg_trim_span(acPath, &pcTrim, &uLen);
    if (uLen > 0u)
    {
      char acCleanPath[1024];
      if (uLen >= sizeof(acCleanPath))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_TOKEN_FILE path too long");
      }
      memcpy(acCleanPath, pcTrim, uLen);
      acCleanPath[uLen] = '\0';
      return dao__hub_read_token_file(acCleanPath, "DAO_HUB_TOKEN_FILE", pcTokOut, uCap, pstErr);
    }
  }

  /* 优先级 2：env DAO_HUB_TOKEN */
  if (DM_OK == dao_plat_getenv("DAO_HUB_TOKEN", acEnv, sizeof(acEnv)))
  {
    dao__hub_cfg_trim_span(acEnv, &pcTrim, &uLen);
    if ((uLen > 0u) && (uLen < uCap))
    {
      memcpy(pcTokOut, pcTrim, uLen);
      pcTokOut[uLen] = '\0';
      dm_mem_zeroize(acEnv, sizeof(acEnv));
      return DAO_ERR_OK;
    }
    dm_mem_zeroize(acEnv, sizeof(acEnv));
    if (uLen >= uCap)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_TOKEN too long");
    }
  }

  /* 优先级 3：hub.json token_file */
  if ((NULL != pstCfg) && ('\0' != pstCfg->acTokenFile[0]))
  {
    return dao__hub_read_token_file(pstCfg->acTokenFile, "hub.json token_file", pcTokOut, uCap,
                                    pstErr);
  }

  return dao_err_set(
      pstErr, DAO_ERR_ARGS,
      "hub token missing: set DAO_HUB_TOKEN_FILE / DAO_HUB_TOKEN or configure token_file in "
      "hub.json");
}
