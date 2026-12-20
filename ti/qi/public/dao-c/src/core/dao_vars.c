/**
 ******************************************************************************
 * @file    dao_vars.c
 * @author  dao
 * @version 0.2.0
 * @brief   全局单源路径变量展开引擎（DAO_VAR_* > 流级 vars > <HOST>.vars.json，8 层防环）。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <ctype.h>    /* isspace / toupper */
#include <inttypes.h> /* PRId64 */
#include <string.h>   /* strcmp / strlen / strstr */

/* ==========================================================================
 * 词法与仓库根探测
 * ========================================================================== */

static bool_t dao__is_var_start(dm_in char cCh)
{
  return (((cCh >= 'A') && (cCh <= 'Z')) || ((cCh >= 'a') && (cCh <= 'z')) || ('_' == cCh))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_var_char(dm_in char cCh)
{
  return ((DM_TRUE == dao__is_var_start(cCh)) || ((cCh >= '0') && (cCh <= '9'))) ? DM_TRUE
                                                                                 : DM_FALSE;
}

static size_t dao__match_var_token(dm_in const char *pcStr, dm_out const char **ppcNameStart,
                                   dm_out size_t *puNameLen)
{
  size_t uIdx = 3u;

  if (('$' != pcStr[0]) || ('{' != pcStr[1]) || (DM_FALSE == dao__is_var_start(pcStr[2])))
  {
    return 0u;
  }
  while (DM_TRUE == dao__is_var_char(pcStr[uIdx]))
  {
    uIdx++;
  }
  if ('}' != pcStr[uIdx])
  {
    return 0u;
  }
  *ppcNameStart = pcStr + 2u;
  *puNameLen = uIdx - 2u;
  return uIdx + 1u;
}

static bool_t dao__has_var_token(dm_in const char *pcStr)
{
  const char *pcCur = pcStr;

  if (NULL == pcCur)
  {
    return DM_FALSE;
  }
  while ('\0' != *pcCur)
  {
    if (('$' == pcCur[0]) && ('{' == pcCur[1]))
    {
      const char *pcNs = NULL;
      size_t uNl = 0u;
      if (dao__match_var_token(pcCur, &pcNs, &uNl) > 0u)
      {
        return DM_TRUE;
      }
    }
    pcCur++;
  }
  return DM_FALSE;
}

static bool_t dao__is_v5_root(dm_in const char *pcDir)
{
  dao_sb_st stPath;
  bool_t bOk = DM_FALSE;

  dao_sb_init(&stPath);
  if ((DAO_ERR_OK == dao_plat_path_join(&stPath, pcDir, "ti")) &&
      (DM_TRUE == dao_plat_path_is_dir(stPath.pcData)))
  {
    bOk = DM_TRUE;
  }
  if ((DM_FALSE == bOk) && (DAO_ERR_OK == dao_plat_path_join(&stPath, pcDir, "yong")) &&
      (DM_TRUE == dao_plat_path_is_dir(stPath.pcData)))
  {
    bOk = DM_TRUE;
  }
  dao_sb_free(&stPath);
  return bOk;
}

dao_err_code_et dao_find_repo_root(dm_in const char *pcStartDir, dm_out dao_sb_st *pstOutRoot)
{
  dao_sb_st stCur;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stCur);
  eRc = ((NULL != pcStartDir) && ('\0' != pcStartDir[0]))
            ? dao_plat_path_realpath(pcStartDir, &stCur)
            : dao_plat_path_getcwd(&stCur);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stCur);
    return eRc;
  }
  for (;;)
  {
    size_t uLen = 0u;
    size_t uSlash = 0u;

    if (DM_TRUE == dao__is_v5_root(stCur.pcData))
    {
      dao_sb_clear(pstOutRoot);
      eRc = dao_sb_append(pstOutRoot, stCur.pcData);
      dao_sb_free(&stCur);
      return eRc;
    }
    uLen = stCur.uLen;
    while ((uLen > 1u) && (('/' == stCur.pcData[uLen - 1u]) || ('\\' == stCur.pcData[uLen - 1u])))
    {
      uLen--;
    }
    uSlash = uLen;
    while ((uSlash > 0u) && ('/' != stCur.pcData[uSlash - 1u]) &&
           ('\\' != stCur.pcData[uSlash - 1u]))
    {
      uSlash--;
    }
    if ((0u == uSlash) || (uSlash == uLen))
    {
      break;
    }
    if ((1u == uSlash) && (('/' == stCur.pcData[0]) || ('\\' == stCur.pcData[0])))
    {
      stCur.uLen = 1u;
      stCur.pcData[1] = '\0';
      if (DM_TRUE == dao__is_v5_root(stCur.pcData))
      {
        dao_sb_clear(pstOutRoot);
        eRc = dao_sb_append(pstOutRoot, stCur.pcData);
        dao_sb_free(&stCur);
        return eRc;
      }
      break;
    }
    stCur.uLen = uSlash - 1u;
    stCur.pcData[stCur.uLen] = '\0';
  }
  dao_sb_free(&stCur);
  return DAO_ERR_NOT_FOUND;
}

/* ==========================================================================
 * 全局变量加载与防环递归展开
 * ========================================================================== */

static dao_err_code_et dao__json_val_to_str(dm_in const dao_json_st *pstVal,
                                            dm_out dao_sb_st *pstOut)
{
  dao_sb_clear(pstOut);
  if (NULL == pstVal)
  {
    return DAO_ERR_OK;
  }
  switch (pstVal->eType)
  {
  case DAO_JSON_STR:
    return dao_sb_append(pstOut, pstVal->u.pcStr);
  case DAO_JSON_BOOL:
    return dao_sb_append(pstOut, (DM_TRUE == pstVal->u.bVal) ? "true" : "false");
  case DAO_JSON_INT:
    return dao_sb_appendf(pstOut, "%" PRId64, pstVal->u.i64Val);
  case DAO_JSON_NUM:
    return dao_sb_appendf(pstOut, "%.15g", pstVal->u.dVal);
  default:
    return DAO_ERR_OK;
  }
}

static bool_t dao__valid_machine_name(dm_in const char *pcMachine)
{
  const unsigned char *pu8Cur = NULL;

  if ((NULL == pcMachine) || ('\0' == pcMachine[0]) || (NULL != strstr(pcMachine, "..")))
  {
    return DM_FALSE;
  }
  for (pu8Cur = (const unsigned char *)pcMachine; '\0' != *pu8Cur; pu8Cur++)
  {
    if (('/' == *pu8Cur) || ('\\' == *pu8Cur) || (*pu8Cur < 0x20u) || (0x7Fu == *pu8Cur))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static dao_err_code_et dao__vars_load_global_file(dm_in const dao_vars_opts_st *pstOpts,
                                                  dm_io dao_kvlist_st *pstMerged,
                                                  dm_out dao_error_st *pstErr)
{
  const char *pcMachine = (NULL != pstOpts) ? pstOpts->pcMachine : NULL;
  const char *pcRoot = (NULL != pstOpts) ? pstOpts->pcRepoRoot : NULL;
  bool_t bIgnoreEnv = (NULL != pstOpts) ? pstOpts->bIgnoreEnv : DM_FALSE;
  char acEnvFile[1024];
  bool_t bHasOverride = DM_FALSE;
  dao_sb_st stPath;
  dao_sb_st stHost;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  dao_json_st *pstRootJson = NULL;
  const dao_json_st *pstObj = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL != pcMachine) && ('\0' != pcMachine[0]) &&
      (DM_FALSE == dao__valid_machine_name(pcMachine)))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "[dao_vars] invalid machine name: %s", pcMachine);
  }
  if ((DM_FALSE == bIgnoreEnv) && ((NULL == pcMachine) || ('\0' == pcMachine[0])))
  {
    if (DM_OK == dao_plat_getenv("DAO_VARS_FILE", acEnvFile, sizeof(acEnvFile)))
    {
      bHasOverride = DM_TRUE;
    }
  }

  dao_sb_init(&stPath);
  dao_sb_init(&stHost);
  if (DM_TRUE == bHasOverride)
  {
    (void)dao_sb_append(&stPath, acEnvFile);
  }
  else if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    if ((NULL != pcMachine) && ('\0' != pcMachine[0]))
    {
      const char *pcCur = pcMachine;
      for (; '\0' != *pcCur; pcCur++)
      {
        (void)dao_sb_append_ch(&stHost, (char)toupper((unsigned char)*pcCur));
      }
    }
    else
    {
      (void)dao_plat_hostname_upper(&stHost);
    }
    if (DM_FALSE == dao__valid_machine_name(stHost.pcData))
    {
      dao_sb_free(&stPath);
      dao_sb_free(&stHost);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "[dao_vars] invalid hostname");
    }
    (void)dao_sb_appendf(&stPath, "%s/ti/qi/private/config/%s.vars.json", pcRoot, stHost.pcData);
  }

  if ((0u == stPath.uLen) || (DM_FALSE == dao_plat_path_exists(stPath.pcData)))
  {
    if (DM_TRUE == bHasOverride)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "[dao_vars] global vars file not found: %s",
                        stPath.pcData);
    }
    dao_sb_free(&stPath);
    dao_sb_free(&stHost);
    return eRc;
  }

  if (DM_OK != dm_fs_read_file(stPath.pcData, 0u, &pcRaw, &uRawLen))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "[dao_vars] failed to read %s", stPath.pcData);
    dao_sb_free(&stPath);
    dao_sb_free(&stHost);
    return eRc;
  }
  eRc = dao_json_parse(pcRaw, &pstRootJson, pstErr);
  dm_free(pcRaw);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stPath);
    dao_sb_free(&stHost);
    return eRc;
  }

  pstObj = pstRootJson;
  if (DAO_JSON_OBJ == pstRootJson->eType)
  {
    const dao_json_st *pstSub = dao_json_obj_get(pstRootJson, "vars");
    if (NULL != pstSub)
    {
      pstObj = pstSub;
    }
  }
  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "[dao_vars] global vars must be a JSON object: %s",
                      stPath.pcData);
  }
  else
  {
    dao_sb_st stVal;
    size_t uIdx = 0u;
    dao_sb_init(&stVal);
    for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
    {
      const char *pcKey = pstObj->u.stObj.pstItems[uIdx].pcKey;
      if ('_' == pcKey[0])
      {
        continue;
      }
      eRc = dao__json_val_to_str(pstObj->u.stObj.pstItems[uIdx].pstVal, &stVal);
      if (DAO_ERR_OK == eRc)
      {
        eRc = dao_kv_set(pstMerged, pcKey, (NULL != stVal.pcData) ? stVal.pcData : "");
      }
      if (DAO_ERR_OK != eRc)
      {
        break;
      }
    }
    dao_sb_free(&stVal);
  }

  dao_json_free(pstRootJson);
  dao_sb_free(&stPath);
  dao_sb_free(&stHost);
  return eRc;
}

typedef struct dao__resolve_ctx
{
  const dao_kvlist_st *pstRaw;
  const char *apcStack[DAO_MAX_EXPAND_DEPTH + 2u];
  dao_error_st *pstErr;
} dao__resolve_ctx_st;

static dao_err_code_et dao__resolve_var_rec(dm_in const char *pcName, dm_in size_t uDepth,
                                            dm_io dao__resolve_ctx_st *pstCtx,
                                            dm_io dao_sb_st *pstOut)
{
  const char *pcVal = dao_kv_get(pstCtx->pstRaw, pcName);
  size_t uIdx = 0u;
  const char *pcCur = NULL;

  if (NULL == pcVal)
  {
    return dao_err_set(pstCtx->pstErr, DAO_ERR_ARGS, "[dao_vars] undefined path variable: ${%s}",
                       pcName);
  }
  for (uIdx = 0u; uIdx < uDepth; uIdx++)
  {
    if (0 == strcmp(pstCtx->apcStack[uIdx], pcName))
    {
      dao_sb_st stChain;
      size_t uJ = 0u;
      dao_sb_init(&stChain);
      for (uJ = 0u; uJ < uDepth; uJ++)
      {
        if (uJ > 0u)
        {
          (void)dao_sb_append(&stChain, " -> ");
        }
        (void)dao_sb_append(&stChain, pstCtx->apcStack[uJ]);
      }
      (void)dao_sb_append(&stChain, " -> ");
      (void)dao_sb_append(&stChain, pcName);
      (void)dao_err_set(pstCtx->pstErr, DAO_ERR_ARGS,
                        "[dao_vars] cyclic path variable reference: %s",
                        (NULL != stChain.pcData) ? stChain.pcData : pcName);
      dao_sb_free(&stChain);
      return DAO_ERR_ARGS;
    }
  }
  if (uDepth >= DAO_MAX_EXPAND_DEPTH)
  {
    return dao_err_set(pstCtx->pstErr, DAO_ERR_ARGS,
                       "[dao_vars] expansion exceeded max depth %u at ${%s}",
                       (unsigned)DAO_MAX_EXPAND_DEPTH, pcName);
  }

  pstCtx->apcStack[uDepth] = pcName;
  pcCur = pcVal;
  while ('\0' != *pcCur)
  {
    if (('$' == pcCur[0]) && ('{' == pcCur[1]))
    {
      const char *pcNs = NULL;
      size_t uNl = 0u;
      size_t uTlen = dao__match_var_token(pcCur, &pcNs, &uNl);
      if (uTlen > 0u)
      {
        char *pcRef = dao_strndup(pcNs, uNl);
        dao_err_code_et eRc = DAO_ERR_OK;
        if (NULL == pcRef)
        {
          return DAO_ERR_IO;
        }
        eRc = dao__resolve_var_rec(pcRef, uDepth + 1u, pstCtx, pstOut);
        dao_mem_free(pcRef);
        if (DAO_ERR_OK != eRc)
        {
          return eRc;
        }
        pcCur += uTlen;
        continue;
      }
    }
    if (DAO_ERR_OK != dao_sb_append_ch(pstOut, *pcCur++))
    {
      return DAO_ERR_IO;
    }
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_vars_load(dm_in const dao_vars_opts_st *pstOpts,
                              dm_out dao_kvlist_st *pstOutVars, dm_out dao_error_st *pstErr)
{
  dao_kvlist_st stMerged;
  dao__resolve_ctx_st stCtx;
  dao_sb_st stValBuf;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_kv_init(pstOutVars);
  dao_kv_init(&stMerged);
  eRc = dao__vars_load_global_file(pstOpts, &stMerged, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_kv_free(&stMerged);
    return eRc;
  }
  if ((NULL != pstOpts) && (NULL != pstOpts->pstLocal))
  {
    for (uIdx = 0u; uIdx < pstOpts->pstLocal->uLen; uIdx++)
    {
      const char *pcKey = pstOpts->pstLocal->pstItems[uIdx].pcKey;
      if ('_' == pcKey[0])
      {
        continue;
      }
      eRc = dao_kv_set(&stMerged, pcKey, pstOpts->pstLocal->pstItems[uIdx].pcVal);
      if (DAO_ERR_OK != eRc)
      {
        dao_kv_free(&stMerged);
        return eRc;
      }
    }
  }
  if ((NULL == pstOpts) || (DM_FALSE == pstOpts->bIgnoreEnv))
  {
    eRc = dao_plat_collect_env_prefix("DAO_VAR_", &stMerged);
    if (DAO_ERR_OK != eRc)
    {
      dao_kv_free(&stMerged);
      return eRc;
    }
  }
  if ((NULL != pstOpts) && (NULL != pstOpts->pcRepoRoot) && ('\0' != pstOpts->pcRepoRoot[0]) &&
      (NULL == dao_kv_get(&stMerged, "DAO_ROOT")))
  {
    eRc = dao_kv_set(&stMerged, "DAO_ROOT", pstOpts->pcRepoRoot);
    if (DAO_ERR_OK != eRc)
    {
      dao_kv_free(&stMerged);
      return eRc;
    }
  }

  memset(&stCtx, 0, sizeof(stCtx));
  stCtx.pstRaw = &stMerged;
  stCtx.pstErr = pstErr;
  dao_sb_init(&stValBuf);
  for (uIdx = 0u; uIdx < stMerged.uLen; uIdx++)
  {
    dao_sb_clear(&stValBuf);
    eRc = dao__resolve_var_rec(stMerged.pstItems[uIdx].pcKey, 0u, &stCtx, &stValBuf);
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_kv_set(pstOutVars, stMerged.pstItems[uIdx].pcKey,
                       (NULL != stValBuf.pcData) ? stValBuf.pcData : "");
    }
    if (DAO_ERR_OK != eRc)
    {
      dao_sb_free(&stValBuf);
      dao_kv_free(&stMerged);
      dao_kv_free(pstOutVars);
      return eRc;
    }
  }
  dao_sb_free(&stValBuf);
  dao_kv_free(&stMerged);
  dao_kv_sort_by_key(pstOutVars);
  return DAO_ERR_OK;
}

typedef struct dao__expand_opt
{
  const dao_kvlist_st *pstVars;
  bool_t bStrict;
  bool_t bChanged;
} dao__expand_opt_st;

static dao_err_code_et dao__expand_one_pass(dm_in const char *pcCur,
                                            dm_io dao__expand_opt_st *pstOpt,
                                            dm_io dao_sb_st *pstNext, dm_out dao_error_st *pstErr)
{
  dao_err_code_et eRc = DAO_ERR_OK;

  pstOpt->bChanged = DM_FALSE;
  dao_sb_clear(pstNext);
  while (('\0' != *pcCur) && (DAO_ERR_OK == eRc))
  {
    const char *pcNs = NULL;
    size_t uNl = 0u;
    size_t uTlen =
        (('$' == pcCur[0]) && ('{' == pcCur[1])) ? dao__match_var_token(pcCur, &pcNs, &uNl) : 0u;
    char *pcName = NULL;
    const char *pcVal = NULL;

    if (0u == uTlen)
    {
      eRc = dao_sb_append_ch(pstNext, *pcCur++);
      continue;
    }
    pcName = dao_strndup(pcNs, uNl);
    if (NULL == pcName)
    {
      return DAO_ERR_IO;
    }
    pcVal = dao_kv_get(pstOpt->pstVars, pcName);
    if (NULL != pcVal)
    {
      eRc = dao_sb_append(pstNext, pcVal);
      pstOpt->bChanged = DM_TRUE;
    }
    else if (DM_TRUE == pstOpt->bStrict)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "[dao_vars] undefined path variable: ${%s}", pcName);
    }
    else
    {
      eRc = dao_sb_append_n(pstNext, pcCur, uTlen);
    }
    dao_mem_free(pcName);
    pcCur += uTlen;
  }
  return eRc;
}

dao_err_code_et dao_vars_expand_str(dm_in const char *pcText, dm_in const dao_kvlist_st *pstVars,
                                    dm_in bool_t bStrict, dm_out dao_sb_st *pstOut,
                                    dm_out dao_error_st *pstErr)
{
  dao_sb_st stCur;
  dao_sb_st stNext;
  dao__expand_opt_st stOpt;
  size_t uDepth = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  if (NULL == pcText)
  {
    return DAO_ERR_OK;
  }
  stOpt.pstVars = pstVars;
  stOpt.bStrict = bStrict;
  stOpt.bChanged = DM_FALSE;
  dao_sb_init(&stCur);
  dao_sb_init(&stNext);
  eRc = dao_sb_append(&stCur, pcText);

  for (uDepth = 0u; (DAO_ERR_OK == eRc) && (uDepth < DAO_MAX_EXPAND_DEPTH); uDepth++)
  {
    const char *pcCur = (NULL != stCur.pcData) ? stCur.pcData : "";

    if (NULL == strstr(pcCur, "${"))
    {
      break;
    }
    eRc = dao__expand_one_pass(pcCur, &stOpt, &stNext, pstErr);
    if ((DAO_ERR_OK != eRc) || (DM_FALSE == stOpt.bChanged))
    {
      break;
    }
    dao_sb_clear(&stCur);
    eRc = dao_sb_append_n(&stCur, (NULL != stNext.pcData) ? stNext.pcData : "", stNext.uLen);
  }

  if ((DAO_ERR_OK == eRc) && (DM_TRUE == bStrict) && (DM_TRUE == dao__has_var_token(stCur.pcData)))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_ARGS,
                      "[dao_vars] expansion exceeded %u levels (possible cycle): %s",
                      (unsigned)DAO_MAX_EXPAND_DEPTH, stCur.pcData);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_append_n(pstOut, (NULL != stCur.pcData) ? stCur.pcData : "", stCur.uLen);
  }
  dao_sb_free(&stCur);
  dao_sb_free(&stNext);
  return eRc;
}

/* ==========================================================================
 * 全仓配置文件变量巡检（dao check-vars）
 * ========================================================================== */

static bool_t dao__is_comment_key(dm_in const char *pcKey)
{
  return (('_' == pcKey[0]) || (0 == strcmp(pcKey, "note")) ||
          (0 == strcmp(pcKey, "\xe8\xaf\xb4\xe6\x98\x8e")))
             ? DM_TRUE
             : DM_FALSE;
}

static dao_err_code_et dao__check_json_expand(dm_in const dao_json_st *pstNode,
                                              dm_in const dao_kvlist_st *pstVars,
                                              dm_in const char *pcRel, dm_out dao_error_st *pstErr)
{
  dao_sb_st stTmp;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  if (NULL == pstNode)
  {
    return DAO_ERR_OK;
  }
  dao_sb_init(&stTmp);
  if (DAO_JSON_STR == pstNode->eType)
  {
    eRc = dao_vars_expand_str(pstNode->u.pcStr, pstVars, DM_TRUE, &stTmp, pstErr);
    if ((DAO_ERR_OK == eRc) && (DM_TRUE == dao__has_var_token(stTmp.pcData)))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "[dao_vars] %s has unexpanded var: %s", pcRel,
                        stTmp.pcData);
    }
  }
  else if (DAO_JSON_ARR == pstNode->eType)
  {
    for (uIdx = 0u; (uIdx < pstNode->u.stArr.uLen) && (DAO_ERR_OK == eRc); uIdx++)
    {
      eRc = dao__check_json_expand(pstNode->u.stArr.ppstItems[uIdx], pstVars, pcRel, pstErr);
    }
  }
  else if (DAO_JSON_OBJ == pstNode->eType)
  {
    for (uIdx = 0u; (uIdx < pstNode->u.stObj.uLen) && (DAO_ERR_OK == eRc); uIdx++)
    {
      const char *pcKey = pstNode->u.stObj.pstItems[uIdx].pcKey;
      if (DM_TRUE == dao__is_comment_key(pcKey))
      {
        continue;
      }
      if (NULL != strstr(pcKey, "${"))
      {
        eRc = dao_vars_expand_str(pcKey, pstVars, DM_TRUE, &stTmp, pstErr);
      }
      if (DAO_ERR_OK == eRc)
      {
        eRc =
            dao__check_json_expand(pstNode->u.stObj.pstItems[uIdx].pstVal, pstVars, pcRel, pstErr);
      }
    }
  }
  dao_sb_free(&stTmp);
  return eRc;
}

void dao_var_check_report_free(dm_io dao_var_check_report_st *pstRep)
{
  size_t uIdx = 0u;

  if (NULL == pstRep)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstRep->uLen; uIdx++)
  {
    dao_mem_free(pstRep->pstItems[uIdx].pcRelPath);
    dao_mem_free(pstRep->pstItems[uIdx].pcHost);
  }
  dao_mem_free(pstRep->pstItems);
  memset(pstRep, 0, sizeof(*pstRep));
  return;
}

static bool_t dao__ends_with(dm_in const char *pcStr, dm_in const char *pcSuf)
{
  size_t uSl = strlen(pcStr);
  size_t uSufl = strlen(pcSuf);
  return ((uSl >= uSufl) && (0 == strcmp(pcStr + uSl - uSufl, pcSuf))) ? DM_TRUE : DM_FALSE;
}

static int dao__collect_dirs_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  if (DAO_DIRENT_DIR == iType)
  {
    (void)dao_sv_push((dao_sv_st *)pvUser, pcName);
  }
  return 0;
}

static int dao__collect_json_files_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  if ((DAO_DIRENT_FILE == iType) && (DM_TRUE == dao__ends_with(pcName, ".json")) &&
      (DM_FALSE == dao__ends_with(pcName, ".vars.json")))
  {
    (void)dao_sv_push((dao_sv_st *)pvUser, pcName);
  }
  return 0;
}

static dao_err_code_et dao__check_one_cfg(dm_in const char *pcRoot, dm_in const char *pcRel,
                                          dm_in const char *pcFile,
                                          dm_io dao_var_check_report_st *pstRep,
                                          dm_out dao_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dao_json_st *pstJson = NULL;
  dao_sb_st stHost;
  dao_kvlist_st stLocal;
  dao_kvlist_st stResolved;
  dao_vars_opts_st stOpts;
  dao_err_code_et eRc = DAO_ERR_OK;
  const dao_json_st *pstJm = NULL;
  const dao_json_st *pstJv = NULL;

  if (DM_OK != dm_fs_read_file(pcFile, 0u, &pcRaw, &uLen))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "[dao_vars] failed to read %s", pcRel);
  }
  eRc = dao_json_parse(pcRaw, &pstJson, pstErr);
  dm_free(pcRaw);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((DAO_JSON_OBJ != pstJson->eType) || ((NULL == dao_json_obj_get(pstJson, "paths")) &&
                                           (NULL == dao_json_obj_get(pstJson, "machine"))))
  {
    dao_json_free(pstJson);
    return DAO_ERR_OK;
  }

  dao_sb_init(&stHost);
  pstJm = dao_json_obj_get(pstJson, "machine");
  if ((NULL != pstJm) && (DAO_JSON_STR == pstJm->eType) && ('\0' != pstJm->u.pcStr[0]))
  {
    const char *pcCur = pstJm->u.pcStr;
    for (; '\0' != *pcCur; pcCur++)
    {
      if (0 == isspace((unsigned char)*pcCur))
      {
        (void)dao_sb_append_ch(&stHost, (char)toupper((unsigned char)*pcCur));
      }
    }
  }
  else
  {
    const char *pcBase = dao_path_last_sep(pcRel);
    const char *pcFn = (NULL != pcBase) ? (pcBase + 1u) : pcRel;
    size_t uStem = strlen(pcFn) - 5u;
    size_t uC = 0u;
    for (uC = 0u; uC < uStem; uC++)
    {
      (void)dao_sb_append_ch(&stHost, (char)toupper((unsigned char)pcFn[uC]));
    }
  }

  dao_kv_init(&stLocal);
  pstJv = dao_json_obj_get(pstJson, "vars");
  if ((NULL != pstJv) && (DAO_JSON_OBJ == pstJv->eType))
  {
    dao_sb_st stVb;
    size_t uK = 0u;
    dao_sb_init(&stVb);
    for (uK = 0u; uK < pstJv->u.stObj.uLen; uK++)
    {
      if ('_' != pstJv->u.stObj.pstItems[uK].pcKey[0])
      {
        (void)dao__json_val_to_str(pstJv->u.stObj.pstItems[uK].pstVal, &stVb);
        (void)dao_kv_set(&stLocal, pstJv->u.stObj.pstItems[uK].pcKey,
                         (NULL != stVb.pcData) ? stVb.pcData : "");
      }
    }
    dao_sb_free(&stVb);
  }

  memset(&stOpts, 0, sizeof(stOpts));
  stOpts.pcRepoRoot = pcRoot;
  stOpts.pcMachine = stHost.pcData;
  stOpts.pstLocal = &stLocal;
  stOpts.bIgnoreEnv = DM_TRUE;
  eRc = dao_vars_load(&stOpts, &stResolved, pstErr);
  dao_kv_free(&stLocal);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__check_json_expand(pstJson, &stResolved, pcRel, pstErr);
  }
  if (DAO_ERR_OK == eRc)
  {
    if (pstRep->uLen == pstRep->uCap)
    {
      size_t uNewCap = (0u != pstRep->uCap) ? (pstRep->uCap * 2u) : 8u;
      dao_var_check_item_st *pstNew = (dao_var_check_item_st *)dao_mem_realloc(
          pstRep->pstItems, uNewCap * sizeof(dao_var_check_item_st), DAO_MEM_TAG_UTIL);
      if (NULL == pstNew)
      {
        eRc = DAO_ERR_IO;
      }
      else
      {
        pstRep->pstItems = pstNew;
        pstRep->uCap = uNewCap;
      }
    }
    if (DAO_ERR_OK == eRc)
    {
      pstRep->pstItems[pstRep->uLen].pcRelPath = dao_strdup(pcRel);
      pstRep->pstItems[pstRep->uLen].pcHost = dao_strdup(stHost.pcData);
      pstRep->pstItems[pstRep->uLen].uVarCount = stResolved.uLen;
      pstRep->uLen++;
    }
  }
  dao_kv_free(&stResolved);
  dao_sb_free(&stHost);
  dao_json_free(pstJson);
  return eRc;
}

dao_err_code_et dao_vars_check_all(dm_in const char *pcRepoRoot,
                                   dm_out dao_var_check_report_st *pstRep,
                                   dm_out dao_error_st *pstErr)
{
  dao_sb_st stYong;
  dao_sb_st stCfgDir;
  dao_sb_st stFile;
  dao_sb_st stRel;
  dao_sv_st stFlows;
  size_t uF = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  memset(pstRep, 0, sizeof(*pstRep));
  dao_sb_init(&stYong);
  dao_sb_init(&stCfgDir);
  dao_sb_init(&stFile);
  dao_sb_init(&stRel);
  dao_sv_init(&stFlows);

  if ((DAO_ERR_OK == dao_plat_path_join(&stYong, pcRepoRoot, "yong")) &&
      (DM_TRUE == dao_plat_path_is_dir(stYong.pcData)))
  {
    (void)dao_plat_scandir(stYong.pcData, dao__collect_dirs_cb, &stFlows);
    dao_sv_sort(&stFlows);
    for (uF = 0u; (uF < stFlows.uLen) && (DAO_ERR_OK == eRc); uF++)
    {
      dao_sv_st stFiles;
      size_t uI = 0u;
      dao_sb_clear(&stCfgDir);
      (void)dao_sb_appendf(&stCfgDir, "%s/%s/qi/private/config", stYong.pcData,
                           stFlows.ppcItems[uF]);
      if (DM_FALSE == dao_plat_path_is_dir(stCfgDir.pcData))
      {
        continue;
      }
      dao_sv_init(&stFiles);
      (void)dao_plat_scandir(stCfgDir.pcData, dao__collect_json_files_cb, &stFiles);
      dao_sv_sort(&stFiles);
      for (uI = 0u; (uI < stFiles.uLen) && (DAO_ERR_OK == eRc); uI++)
      {
        (void)dao_plat_path_join(&stFile, stCfgDir.pcData, stFiles.ppcItems[uI]);
        dao_sb_clear(&stRel);
        (void)dao_sb_appendf(&stRel, "yong/%s/qi/private/config/%s", stFlows.ppcItems[uF],
                             stFiles.ppcItems[uI]);
        eRc = dao__check_one_cfg(pcRepoRoot, stRel.pcData, stFile.pcData, pstRep, pstErr);
      }
      dao_sv_free(&stFiles);
    }
  }
  dao_sv_free(&stFlows);
  dao_sb_free(&stYong);
  dao_sb_free(&stCfgDir);
  dao_sb_free(&stFile);
  dao_sb_free(&stRel);
  return eRc;
}
