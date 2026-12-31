/**
 ******************************************************************************
 * @file    dao_lock.c
 * @author  dao
 * @version 0.2.1
 * @brief   框架加锁模式（共识 #19）：双层 OR 判定（ti/data/dao.lock || [guard].locked）。
 *
 * 安全红线：写锁/解锁仅限本机人类 CLI（dao lock / dao unlock），绝不暴露给 MCP。
 * MCP 仅暴露只读工具 dao_lock_status，加锁时仅拦截写框架（dao_write / dao_init_flow），
 * 100% 放行日常查卡、做任务、交账与 dao_draft 提改卡建议。
 ******************************************************************************
 */

#include "dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <ctype.h>  /* isalnum / isdigit / isspace / isxdigit / tolower */
#include <stdio.h>  /* fputs / printf / snprintf / stdin */
#include <stdlib.h> /* atoi */
#include <string.h> /* memcmp / memset / strcmp / strlen / strncmp / strstr */

void dao_lock_info_free(dm_io dao_lock_info_st *pstInfo)
{
  if (NULL == pstInfo)
  {
    return;
  }
  dao_mem_free(pstInfo->pcSource);
  dao_mem_free(pstInfo->pcBy);
  dao_mem_free(pstInfo->pcReason);
  dao_mem_free(pstInfo->pcAt);
  memset(pstInfo, 0, sizeof(*pstInfo));
  return;
}

static void dao__lock_read_file(dm_in const char *pcRoot, dm_io dao_lock_info_st *pstOut)
{
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dao_json_st *pstJson = NULL;
  dao_error_st stErr;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return;
  }
  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/ti/data/dao.lock", pcRoot);
  if (DM_FALSE == dao_plat_path_is_file(stPath.pcData))
  {
    dao_sb_free(&stPath);
    return;
  }
  if (DM_OK != dm_fs_read_file(stPath.pcData, 0u, &pcRaw, &uLen))
  {
    dao_sb_free(&stPath);
    return;
  }
  dao_sb_free(&stPath);

  dao_err_clear(&stErr);
  if ((DAO_ERR_OK == dao_json_parse(pcRaw, &pstJson, &stErr)) && (NULL != pstJson) &&
      (DAO_JSON_OBJ == pstJson->eType))
  {
    const dao_json_st *pstLk = dao_json_obj_get(pstJson, "locked");
    const dao_json_st *pstBy = dao_json_obj_get(pstJson, "by");
    const dao_json_st *pstRe = dao_json_obj_get(pstJson, "reason");
    const dao_json_st *pstAt = dao_json_obj_get(pstJson, "at");
    bool_t bVal = DM_TRUE;

    if ((NULL != pstLk) && (DAO_JSON_BOOL == pstLk->eType))
    {
      bVal = pstLk->u.bVal;
    }
    if (DM_TRUE == bVal)
    {
      pstOut->bLocalFileLock = DM_TRUE;
      if ((NULL != pstBy) && (DAO_JSON_STR == pstBy->eType))
      {
        pstOut->pcBy = dao_strdup_tag(pstBy->u.pcStr, DAO_MEM_TAG_SERVICE);
      }
      if ((NULL != pstRe) && (DAO_JSON_STR == pstRe->eType))
      {
        pstOut->pcReason = dao_strdup_tag(pstRe->u.pcStr, DAO_MEM_TAG_SERVICE);
      }
      if ((NULL != pstAt) && (DAO_JSON_STR == pstAt->eType))
      {
        pstOut->pcAt = dao_strdup_tag(pstAt->u.pcStr, DAO_MEM_TAG_SERVICE);
      }
    }
    dao_json_free(pstJson);
  }
  else
  {
    /* 锁文件存在但非 JSON（如人工 touch）：按保守原则视为已加锁 */
    pstOut->bLocalFileLock = DM_TRUE;
    pstOut->pcReason = dao_strdup_tag("manual lock file", DAO_MEM_TAG_SERVICE);
  }
  dm_free(pcRaw);
  return;
}

dao_err_code_et dao_lock_check(dm_in const char *pcRoot, dm_in const dao_config_st *pstCfg,
                               dm_out dao_lock_info_st *pstOut)
{
  dao_config_st stTmpCfg;
  bool_t bLoadedTmp = DM_FALSE;

  if (NULL == pstOut)
  {
    return DAO_ERR_ARGS;
  }
  memset(pstOut, 0, sizeof(*pstOut));

  dao__lock_read_file(pcRoot, pstOut);

  if (NULL != pstCfg)
  {
    pstOut->bConfigLock = pstCfg->bGuardLocked;
  }
  else if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    dao_error_st stTmpErr;
    dao_err_clear(&stTmpErr);
    if (DAO_ERR_OK == dao_config_load(pcRoot, NULL, &stTmpCfg, &stTmpErr))
    {
      bLoadedTmp = DM_TRUE;
      pstOut->bConfigLock = stTmpCfg.bGuardLocked;
    }
  }
  if (DM_TRUE == bLoadedTmp)
  {
    dao_config_free(&stTmpCfg);
  }

  pstOut->bLocked =
      ((DM_TRUE == pstOut->bLocalFileLock) || (DM_TRUE == pstOut->bConfigLock)) ? DM_TRUE
                                                                                : DM_FALSE;
  if ((DM_TRUE == pstOut->bLocalFileLock) && (DM_TRUE == pstOut->bConfigLock))
  {
    pstOut->pcSource = dao_strdup_tag("both", DAO_MEM_TAG_SERVICE);
  }
  else if (DM_TRUE == pstOut->bLocalFileLock)
  {
    pstOut->pcSource = dao_strdup_tag("local_file", DAO_MEM_TAG_SERVICE);
  }
  else if (DM_TRUE == pstOut->bConfigLock)
  {
    pstOut->pcSource = dao_strdup_tag("config_toml", DAO_MEM_TAG_SERVICE);
  }
  else
  {
    pstOut->pcSource = dao_strdup_tag("none", DAO_MEM_TAG_SERVICE);
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_lock_set(dm_in const char *pcRoot, dm_in const char *pcBy,
                             dm_in const char *pcReason, dm_out dao_error_st *pstErr)
{
  dao_sb_st stDir;
  dao_sb_st stPath;
  dao_sb_st stJsonText;
  dao_json_st *pstObj = NULL;
  char acTime[64];
  int iRc = 0;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing repository root");
  }
  dao_sb_init(&stDir);
  dao_sb_init(&stPath);
  dao_sb_init(&stJsonText);

  (void)dao_sb_appendf(&stDir, "%s/ti/data", pcRoot);
  if (DM_OK != dm_fs_mkdir_p(stDir.pcData, 0755))
  {
    (void)dao_err_set(pstErr, DAO_ERR_IO, "failed to create %s", stDir.pcData);
    dao_sb_free(&stDir);
    dao_sb_free(&stPath);
    dao_sb_free(&stJsonText);
    return DAO_ERR_IO;
  }
  (void)dao_sb_appendf(&stPath, "%s/dao.lock", stDir.pcData);

  dao_plat_format_local_time(dao_plat_now_ms(), acTime, sizeof(acTime));
  pstObj = dao_json_new_obj();
  if (NULL == pstObj)
  {
    dao_sb_free(&stDir);
    dao_sb_free(&stPath);
    dao_sb_free(&stJsonText);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  dao_jset_bool(pstObj, "locked", DM_TRUE);
  dao_jset_str(pstObj, "by", ((NULL != pcBy) && ('\0' != pcBy[0])) ? pcBy : "user");
  dao_jset_str(pstObj, "reason",
               ((NULL != pcReason) && ('\0' != pcReason[0])) ? pcReason : "framework locked");
  dao_jset_str(pstObj, "at", acTime);

  (void)dao_json_serialize(pstObj, DM_TRUE, &stJsonText);
  (void)dao_sb_append_ch(&stJsonText, '\n');
  dao_json_free(pstObj);

  iRc = dm_fs_write_atomic(stPath.pcData, (NULL != stJsonText.pcData) ? stJsonText.pcData : "{}\n",
                           stJsonText.uLen, 0644);
  dao_sb_free(&stDir);
  dao_sb_free(&stPath);
  dao_sb_free(&stJsonText);
  if (DM_OK != iRc)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to write ti/data/dao.lock");
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_lock_unlock(dm_in const char *pcRoot, dm_in const char *pcBy,
                                dm_in const char *pcReason, dm_out dao_error_st *pstErr)
{
  dao_sb_st stPath;

  (void)pcBy;
  (void)pcReason;
  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing repository root");
  }
  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/ti/data/dao.lock", pcRoot);
  if (DM_TRUE == dao_plat_path_exists(stPath.pcData))
  {
    if (0 != dao_plat_remove_file(stPath.pcData))
    {
      dao_sb_free(&stPath);
      return dao_err_set(pstErr, DAO_ERR_IO, "failed to remove ti/data/dao.lock");
    }
  }
  dao_sb_free(&stPath);
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_lock_status(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao_lock_info_st stInfo;
  dao_json_st *pstOut = NULL;

  (void)pstArgs;
  (void)dao_lock_check(pstC->pcRoot, pstC->pstCfg, &stInfo);
  pstOut = dao_json_new_obj();
  if (NULL == pstOut)
  {
    dao_lock_info_free(&stInfo);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  dao_jset_bool(pstOut, "locked", stInfo.bLocked);
  dao_jset_str(pstOut, "source", (NULL != stInfo.pcSource) ? stInfo.pcSource : "none");
  dao_jset_bool(pstOut, "local_file_lock", stInfo.bLocalFileLock);
  dao_jset_bool(pstOut, "config_lock", stInfo.bConfigLock);
  if (NULL != stInfo.pcBy)
  {
    dao_jset_str(pstOut, "by", stInfo.pcBy);
  }
  if (NULL != stInfo.pcReason)
  {
    dao_jset_str(pstOut, "reason", stInfo.pcReason);
  }
  if (NULL != stInfo.pcAt)
  {
    dao_jset_str(pstOut, "at", stInfo.pcAt);
  }
  if (DM_TRUE == stInfo.bLocked)
  {
    dao_jset_str(
        pstOut, "hint",
        "\xe6\xa1\x86\xe6\x9e\xb6\xe5\xb7\xb2\xe5\x8a\xa0\xe9\x94\x81\xef\xbc\x9a\xe7\xa6\x81"
        "\xe6\xad\xa2\xe5\x86\x99\xe5\x8d\xa1\xe4\xb8\x8e\xe5\x88\x9d\xe5\xa7\x8b\xe5\x8c\x96"
        "\xe6\x96\xb0\xe6\xb5\x81\xef\xbc\x8c\xe6\x97\xa5\xe5\xb8\xb8\xe4\xb8\x9a\xe5\x8a\xa1"
        "\xe4\xb8\x8e dao_draft \xe4\xb8\x8d\xe5\x8f\x97\xe5\xbd\xb1\xe5\x93\x8d\xe3\x80\x82");
  }
  dao_lock_info_free(&stInfo);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

/* DAO-189 Gate 1: Major-Version Main-Line Lock (dao major-gate-check) */

static int dao__mg_branch_major(dm_in const char *pcBr) {
  const char *pcP = pcBr;
  if ((NULL == pcP) || ('\0' == pcP[0])) return 0;
  if (0 == strncmp(pcP, "refs/heads/", 11u)) pcP += 11u;
  else if (0 == strncmp(pcP, "refs/remotes/origin/", 20u)) pcP += 20u;
  else if (0 == strncmp(pcP, "origin/", 7u)) pcP += 7u;
  for (size_t uI = 0u; '\0' != pcP[uI]; uI++) {
    char cPr = (0u == uI) ? '\0' : pcP[uI - 1u];
    if ((('v' == pcP[uI]) || ('V' == pcP[uI])) && (('\0' == cPr) || ('-' == cPr) || ('/' == cPr) || ('.' == cPr) || ('_' == cPr)) &&
        (0 != isdigit((unsigned char)pcP[uI + 1u]))) {
      int iV = 0; size_t uJ = uI + 1u;
      while (0 != isdigit((unsigned char)pcP[uJ])) iV = iV * 10 + (int)(pcP[uJ++] - '0');
      if ((iV > 0) && (('\0' == pcP[uJ]) || ('-' == pcP[uJ]) || ('/' == pcP[uJ]) || ('.' == pcP[uJ]) || ('_' == pcP[uJ]))) return iV;
    }
  }
  return 0;
}
static int dao__mg_config_major(dm_in const char *pcRepo) {
  dao_sb_st stP; char *pcRaw = NULL; size_t uLen = 0u; int iMaj = 0;
  if ((NULL == pcRepo) || ('\0' == pcRepo[0])) return 0;
  dao_sb_init(&stP); (void)dao_plat_path_join(&stP, pcRepo, "ti/config.toml");
  if ((DM_TRUE == dao_plat_path_is_file(stP.pcData)) &&
      (DM_OK == dm_fs_read_file(stP.pcData, 262144u, &pcRaw, &uLen)) && (NULL != pcRaw)) {
    for (const char *pcC = pcRaw; '\0' != *pcC;) {
      const char *pcNl = strchr(pcC, '\n'), *pcS = pcC;
      size_t uLL = (NULL != pcNl) ? (size_t)(pcNl - pcC) : strlen(pcC);
      while ((uLL > 0u) && ((' ' == *pcS) || ('\t' == *pcS))) { pcS++; uLL--; }
      if ((uLL > 0u) && ('#' != *pcS)) {
        const char *pcEq = strchr(pcS, '=');
        if ((NULL != pcEq) && ((size_t)(pcEq - pcS) < uLL)) {
          if (0 == strncmp(pcS, "card_format", 11u)) {
            const char *pcV = pcEq + 1;
            while ((' ' == *pcV) || ('\t' == *pcV) || ('"' == *pcV) || ('\'' == *pcV)) pcV++;
            if ((0 == strncmp(pcV, "json", 4u)) && (iMaj < 6)) iMaj = 6;
          } else if (0 == strncmp(pcS, "major_line", 10u)) { int iN = atoi(pcEq + 1); if (iN > iMaj) iMaj = iN; }
        }
      }
      pcC = (NULL != pcNl) ? (pcNl + 1) : (pcC + strlen(pcC));
    }
    dm_free(pcRaw);
  }
  dao_sb_free(&stP); return iMaj;
}
static bool_t dao__mg_ci_eq(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uN) {
  for (size_t uI = 0u; uI < uN; uI++) if (tolower((unsigned char)pcA[uI]) != tolower((unsigned char)pcB[uI])) return DM_FALSE;
  return DM_TRUE;
}
static int dao__mg_cmake_project_ver(dm_in const char *pcS) {
  for (const char *pcP = pcS; '\0' != *pcP; pcP++) {
    if ('#' == *pcP) { while (('\0' != *pcP) && ('\n' != *pcP)) pcP++; if ('\0' == *pcP) break; continue; }
    if ('"' == *pcP) { pcP++; while (('\0' != *pcP) && ('"' != *pcP)) { if (('\\' == *pcP) && ('\0' != pcP[1])) pcP++; pcP++; } if ('\0' == *pcP) break; continue; }
    if (((pcP == pcS) || ((0 == isalnum((unsigned char)pcP[-1])) && ('_' != pcP[-1]))) && (DM_TRUE == dao__mg_ci_eq(pcP, "project", 7u))) {
      const char *pcQ = pcP + 7; int iDep = 1;
      while ((' ' == *pcQ) || ('\t' == *pcQ) || ('\r' == *pcQ) || ('\n' == *pcQ)) pcQ++;
      if ('(' != *pcQ) continue;
      for (pcQ++; ('\0' != *pcQ) && (iDep > 0); pcQ++) {
        if ('#' == *pcQ) { while (('\0' != *pcQ) && ('\n' != *pcQ)) pcQ++; if ('\0' == *pcQ) break; }
        else if ('"' == *pcQ) { pcQ++; while (('\0' != *pcQ) && ('"' != *pcQ)) { if (('\\' == *pcQ) && ('\0' != pcQ[1])) pcQ++; pcQ++; } if ('\0' == *pcQ) break; }
        else if ('(' == *pcQ) iDep++; else if (')' == *pcQ) iDep--;
        else if (((0 == isalnum((unsigned char)pcQ[-1])) && ('_' != pcQ[-1])) && (DM_TRUE == dao__mg_ci_eq(pcQ, "version", 7u)) &&
                 ((' ' == pcQ[7]) || ('\t' == pcQ[7]) || ('\r' == pcQ[7]) || ('\n' == pcQ[7]))) {
          const char *pcV = pcQ + 7;
          while ((' ' == *pcV) || ('\t' == *pcV) || ('\r' == *pcV) || ('\n' == *pcV)) pcV++;
          if ('"' == *pcV) pcV++;
          if (0 != isdigit((unsigned char)*pcV)) return atoi(pcV);
        }
      }
      pcP = ('\0' != *pcQ) ? (pcQ - 1) : pcQ; if ('\0' == *pcP) break;
    }
  }
  return -1;
}
static int dao__mg_cmake_major(dm_in const char *pcRepo) {
  dao_sb_st stP; char *pcRaw = NULL; size_t uLen = 0u; int iVer = -1;
  if ((NULL == pcRepo) || ('\0' == pcRepo[0])) return -1;
  dao_sb_init(&stP); (void)dao_plat_path_join(&stP, pcRepo, "ti/qi/public/dao-c/CMakeLists.txt");
  if ((DM_TRUE == dao_plat_path_is_file(stP.pcData)) && (DM_OK == dm_fs_read_file(stP.pcData, 262144u, &pcRaw, &uLen)) && (NULL != pcRaw)) {
    iVer = dao__mg_cmake_project_ver(pcRaw); dm_free(pcRaw); pcRaw = NULL;
  }
  if (iVer < 0) {
    dao_sb_clear(&stP); (void)dao_plat_path_join(&stP, pcRepo, "VERSION");
    if ((DM_TRUE == dao_plat_path_is_file(stP.pcData)) && (DM_OK == dm_fs_read_file(stP.pcData, 4096u, &pcRaw, &uLen)) && (NULL != pcRaw)) {
      const char *pcQ = pcRaw;
      while ((' ' == *pcQ) || ('\t' == *pcQ) || ('v' == *pcQ) || ('V' == *pcQ)) pcQ++;
      if (0 != isdigit((unsigned char)*pcQ)) iVer = atoi(pcQ);
      dm_free(pcRaw);
    }
  }
  dao_sb_free(&stP); return iVer;
}
static bool_t dao__mg_ref_ok(dm_in const char *pcRef) {
  if ((NULL == pcRef) || ('S' != pcRef[0]) || (strlen(pcRef) < 12u) || ('-' != pcRef[5])) return DM_FALSE;
  for (size_t uI = 1u; uI <= 11u; uI++) if ((5u != uI) && (0 == isdigit((unsigned char)pcRef[uI]))) return DM_FALSE;
  if ('\0' == pcRef[12]) return DM_TRUE;
  if (('-' != pcRef[12]) || ('\0' == pcRef[13])) return DM_FALSE;
  for (size_t uI = 13u; '\0' != pcRef[uI]; uI++) {
    unsigned char uc = (unsigned char)pcRef[uI];
    if ((0 == isalnum(uc)) && ('_' != uc) && ('.' != uc) && ('-' != uc)) return DM_FALSE;
  }
  return DM_TRUE;
}
static bool_t dao__mg_has_tok(dm_in const char *pcHay, dm_in const char *pcTok) {
  size_t uTL = 0u;
  if ((NULL == pcHay) || (NULL == pcTok) || ('\0' == pcTok[0])) return DM_FALSE;
  uTL = strlen(pcTok);
  for (const char *pcP = strstr(pcHay, pcTok); NULL != pcP; pcP = strstr(pcP + 1, pcTok)) {
    bool_t bL = ((pcP == pcHay) || ((0 == isalnum((unsigned char)pcP[-1])) && ('_' != pcP[-1]))) ? DM_TRUE : DM_FALSE;
    unsigned char ucR = (unsigned char)pcP[uTL];
    if ((DM_TRUE == bL) && (('\0' == ucR) || ((0 == isalnum(ucR)) && ('_' != ucR)))) return DM_TRUE;
  }
  return DM_FALSE;
}
static void dao__mg_verify_approval(dm_in const char *pcPolicy, dm_in const char *pcRef,
                                    dm_in int iTgt, dm_in int iSrc, dm_io dao_major_gate_res_st *pstOut)
{
  dao_sb_st stRec; dao_record_store_st stStore; dao_event_list_st stEvs;
  dao_load_report_st stRep; dao_state_st stState; dao_error_st stErr; char acTok[64];
  (void)snprintf(pstOut->acErrorCode, sizeof(pstOut->acErrorCode), "ERR_MAJOR_PROMOTION_UNAPPROVED");
  (void)snprintf(pstOut->acFixHint, sizeof(pstOut->acFixHint),
                 "Record Boss settled S-ID containing MAJOR_PROMOTE_APPROVAL:v%d->v%d in primary repo and pass --boss-major-approval <S-ID> (or -BinDir <tmp> -SkipHostSync)", iTgt, iSrc);
  if (DM_FALSE == dao__mg_ref_ok(pcRef)) {
    (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "missing or malformed --boss-major-approval S-ID for v%d->v%d", iTgt, iSrc);
    return;
  }
  dao_sb_init(&stRec); (void)dao_plat_path_join(&stRec, pcPolicy, "ti/data/records");
  memset(&stStore, 0, sizeof(stStore)); memset(&stEvs, 0, sizeof(stEvs));
  memset(&stRep, 0, sizeof(stRep)); memset(&stState, 0, sizeof(stState)); dao_err_clear(&stErr);
  if ((DAO_ERR_OK == dao_records_store_init(stRec.pcData, NULL, &stStore)) &&
      (DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr)) && (DAO_ERR_OK == dao_state_fold(&stEvs, &stState))) {
    const dao_settled_st *pstS = dao_state_find_settled(&stState, pcRef);
    (void)snprintf(acTok, sizeof(acTok), "MAJOR_PROMOTE_APPROVAL:v%d->v%d", iTgt, iSrc);
    if (NULL == pstS) (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "approval %s not found in primary policy-root", pcRef);
    else if ((NULL != pstS->pcRevoked) && ('\0' != pstS->pcRevoked[0])) (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "approval %s is revoked", pcRef);
    else if (DM_FALSE == dao_rework_boss_auth_ok(pstS)) (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "approval %s failed Boss auth", pcRef);
    else if (DM_FALSE == dao__mg_has_tok(pstS->pcContent, acTok)) (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "approval %s missing %s", pcRef, acTok);
    else {
      pstOut->bAllowed = DM_TRUE; pstOut->acErrorCode[0] = '\0'; pstOut->acFixHint[0] = '\0';
      (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "verified Boss major promotion %s (%s)", pcRef, acTok);
    }
  } else (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "failed to load primary policy-root records for %s", pcRef);
  dao_state_free(&stState); dao_load_report_free(&stRep); dao_event_list_free(&stEvs);
  dao_records_store_free(&stStore); dao_sb_free(&stRec);
}
dao_err_code_et dao_major_gate_check(dm_in const dao_major_gate_opt_st *pstOpt,
                                     dm_out dao_major_gate_res_st *pstOut, dm_out dao_error_st *pstErr)
{
  const char *pcPolicy = NULL;
  int iTgt = 0, iSrc = 0, iBr = 0, iCfg = 0, iSV = -1, iPV = -1;
  if ((NULL == pstOpt) || (NULL == pstOut)) return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid args");
  memset(pstOut, 0, sizeof(*pstOut));
  pcPolicy = ((NULL != pstOpt->pcPolicyRoot) && ('\0' != pstOpt->pcPolicyRoot[0])) ? pstOpt->pcPolicyRoot : pstOpt->pcRepo;
  if ((NULL == pcPolicy) || ('\0' == pcPolicy[0])) return dao_err_set(pstErr, DAO_ERR_ARGS, "missing --repo");
  iTgt = (pstOpt->iTargetMajorHint > 0) ? pstOpt->iTargetMajorHint : dao__mg_branch_major(pstOpt->pcTargetBranch);
  if (iTgt <= 0) { int iPC = dao__mg_config_major(pcPolicy); iTgt = (iPC > 0) ? iPC : 5; }
  iSrc = pstOpt->iSourceMajorHint;
  iBr = dao__mg_branch_major(pstOpt->pcSourceBranch); if (iBr > iSrc) iSrc = iBr;
  iCfg = dao__mg_config_major(pstOpt->pcRepo); if (iCfg > iSrc) iSrc = iCfg;
  iSV = dao__mg_cmake_major(pstOpt->pcRepo); iPV = dao__mg_cmake_major(pcPolicy);
  if ((iSV >= 0) && (((iPV >= 0) && (iSV > iPV)) || ((iSV > 0) && (iTgt <= 5) && (iPV <= 0)))) { int iBump = (iSV > iTgt) ? iSV : (iTgt + 1); if (iBump > iSrc) iSrc = iBump; }
  if (iSrc <= 0) iSrc = iTgt;
  pstOut->iTargetMajor = iTgt; pstOut->iSourceMajor = iSrc;
  pstOut->bCrossMajor = (iSrc > iTgt) ? DM_TRUE : DM_FALSE;
  if ((DAO_MAJOR_MODE_INSTALL == pstOpt->eMode) && (DM_FALSE == pstOpt->bTouchesHostProd)) { pstOut->bAllowed = DM_TRUE; (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "isolated non-host staging allowed"); return DAO_ERR_OK; }
  if (DM_FALSE == pstOut->bCrossMajor) { pstOut->bAllowed = DM_TRUE; (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "same-major v%d->v%d allowed", iSrc, iTgt); return DAO_ERR_OK; }
  dao__mg_verify_approval(pcPolicy, pstOpt->pcApprovalRef, iTgt, iSrc, pstOut);
  return DAO_ERR_OK;
}
/* DAO-189 Gate 2: Anti-Jargon & Anti-Ambiguity Scanner (dao check-prose) */

void dao_prose_report_free(dm_io dao_prose_report_st *pstRep) {
  if (NULL == pstRep) return;
  dao_mem_free(pstRep->pstItems); memset(pstRep, 0, sizeof(*pstRep));
}
static bool_t dao__pr_bot_wire(dm_in const char *pcT, dm_in size_t uL) {
  static const char *const s_apcP[] = {"status=", "task=", "uid=", "dao_task=", "verdict=",
                                       "delivery_receipt=", "verified=", "artifacts=", "next="};
  size_t uP = 0u, uNE = 0u, uTel = 0u;
  while ((uP < uL) && ((' ' == pcT[uP]) || ('\t' == pcT[uP]) || ('\r' == pcT[uP]) || ('\n' == pcT[uP]))) uP++;
  if ((uL - uP >= 17u) && (0 == memcmp(pcT + uP, "[BOT_TELEGRAPHIC]", 17u))) return DM_TRUE;
  while (uP < uL) {
    size_t uS = uP;
    while ((uP < uL) && ('\n' != pcT[uP])) uP++;
    while ((uS < uP) && ((' ' == pcT[uS]) || ('\t' == pcT[uS]) || ('\r' == pcT[uS]))) uS++;
    if (uS < uP) {
      uNE++;
      for (size_t uK = 0u; uK < (sizeof(s_apcP) / sizeof(s_apcP[0])); uK++) {
        size_t uPL = strlen(s_apcP[uK]);
        if (((uP - uS) >= uPL) && (0 == memcmp(pcT + uS, s_apcP[uK], uPL))) { uTel++; break; }
      }
    }
    if (uP < uL) uP++;
  }
  return ((uNE > 0u) && (uTel * 2u >= uNE)) ? DM_TRUE : DM_FALSE;
}
static bool_t dao__pr_is_path_tok(dm_in const char *pcS, dm_in size_t uLen) {
  static const char *const s_apcExt[] = {".c", ".h", ".js", ".py", ".md", ".json", ".toml", ".sh", ".ps1", ".exe"};
  for (size_t uI = 1u; uI + 1u < uLen; uI++)
    if ((('/' == pcS[uI]) || ('\\' == pcS[uI])) && (0 != isalnum((unsigned char)pcS[uI - 1u])) && (0 != isalnum((unsigned char)pcS[uI + 1u]))) return DM_TRUE;
  for (size_t uK = 0u; uK < (sizeof(s_apcExt) / sizeof(s_apcExt[0])); uK++) {
    size_t uEL = strlen(s_apcExt[uK]);
    if ((uLen > uEL) && (0 == memcmp(pcS + uLen - uEL, s_apcExt[uK], uEL))) return DM_TRUE;
  }
  return DM_FALSE;
}
static void dao__pr_mask_line(dm_io char *pcBuf, dm_in size_t uI, dm_in size_t uEnd) {
  bool_t bTick = DM_FALSE;
  for (size_t uJ = uI; uJ < uEnd; uJ++) {
    if ('`' == pcBuf[uJ]) { bTick = (DM_TRUE == bTick) ? DM_FALSE : DM_TRUE; pcBuf[uJ] = ' '; }
    else if (DM_TRUE == bTick) pcBuf[uJ] = ' ';
  }
  for (size_t uJ = uI; uJ < uEnd; uJ++) {
    if ((((uEnd - uJ) >= 7u) && (0 == memcmp(pcBuf + uJ, "http://", 7u))) ||
        (((uEnd - uJ) >= 8u) && (0 == memcmp(pcBuf + uJ, "https://", 8u))) ||
        (((uEnd - uJ) >= 6u) && (0 == memcmp(pcBuf + uJ, "ssh://", 6u)))) {
      while ((uJ < uEnd) && (' ' != pcBuf[uJ]) && ('\t' != pcBuf[uJ]) && (')' != pcBuf[uJ]) && (']' != pcBuf[uJ]) && ('>' != pcBuf[uJ]) && ('"' != pcBuf[uJ])) pcBuf[uJ++] = ' ';
    } else if ((0 != isalnum((unsigned char)pcBuf[uJ])) && ((uJ == uI) || (' ' == pcBuf[uJ - 1u]) || ('\t' == pcBuf[uJ - 1u]) || ('(' == pcBuf[uJ - 1u]))) {
      size_t uK = uJ; bool_t bHex = DM_TRUE, bD = DM_FALSE, bA = DM_FALSE;
      while ((uK < uEnd) && ((0 != isalnum((unsigned char)pcBuf[uK])) || ('/' == pcBuf[uK]) || ('\\' == pcBuf[uK]) || ('.' == pcBuf[uK]) || ('_' == pcBuf[uK]) || ('-' == pcBuf[uK]))) {
        if (0 == isxdigit((unsigned char)pcBuf[uK])) bHex = DM_FALSE;
        if (0 != isdigit((unsigned char)pcBuf[uK])) bD = DM_TRUE;
        if (0 != isalpha((unsigned char)pcBuf[uK])) bA = DM_TRUE;
        uK++;
      }
      if (((DM_TRUE == bHex) && ((uK - uJ) >= 7u) && ((uK - uJ) <= 40u) && (DM_TRUE == bD) && ((DM_TRUE == bA) || ((uK - uJ) >= 8u))) ||
          (DM_TRUE == dao__pr_is_path_tok(pcBuf + uJ, uK - uJ))) memset(pcBuf + uJ, ' ', uK - uJ);
      uJ = (uK > uJ) ? (uK - 1u) : uJ;
    }
  }
}
static char *dao__pr_mask_buf(dm_in const char *pcT, dm_in size_t uL) {
  char *pcBuf = (char *)dao_mem_alloc(uL + 1u, DAO_MEM_TAG_UTIL);
  bool_t bFence = DM_FALSE; char cFence = '\0';
  if (NULL == pcBuf) return NULL;
  memcpy(pcBuf, pcT, uL); pcBuf[uL] = '\0';
  for (size_t uI = 0u; uI < uL;) {
    size_t uEnd = uI, uS = uI;
    while ((uEnd < uL) && ('\n' != pcBuf[uEnd])) uEnd++;
    while ((uS < uEnd) && ((' ' == pcBuf[uS]) || ('\t' == pcBuf[uS]))) uS++;
    if (((uEnd - uS) >= 3u) && ((0 == memcmp(pcBuf + uS, "```", 3u)) || (0 == memcmp(pcBuf + uS, "~~~", 3u)))) {
      if (DM_FALSE == bFence) { bFence = DM_TRUE; cFence = pcBuf[uS]; } else if (cFence == pcBuf[uS]) bFence = DM_FALSE;
      memset(pcBuf + uI, ' ', uEnd - uI);
    } else if (DM_TRUE == bFence) memset(pcBuf + uI, ' ', uEnd - uI);
    else dao__pr_mask_line(pcBuf, uI, uEnd);
    uI = (uEnd < uL) ? (uEnd + 1u) : uL;
  }
  return pcBuf;
}
static size_t dao__pr_line(dm_in const char *pcB, dm_in size_t uOff) {
  size_t uLn = 1u; for (size_t uI = 0u; uI < uOff; uI++) if ('\n' == pcB[uI]) uLn++;
  return uLn;
}
static bool_t dao__pr_negated(dm_in const char *pcB, dm_in size_t uPos) {
  static const char *const s_apcN[] = {
      "\xe4\xb8\xa5\xe7\xa6\x81", "\xe7\xa6\x81\xe6\xad\xa2", "\xe7\xa6\x81\xe5\x8f\xab", "\xe7\xa6\x81\xe7\xa7\xb0",
      "\xe7\xa6\x81\xe7\x94\xa8", "\xe4\xb8\x8d\xe5\xbe\x97", "\xe4\xb8\x8d\xe8\xa6\x81\xe8\xaf\xb4",
      "\xe5\x88\xab\xe8\xaf\xb4", "\xe5\x8f\x8d\xe4\xbe\x8b", "\xe7\xa6\x81\xe6\x8a\x8a", "\xe9\x9d\x9e\xe6\xad\xa3\xe5\xbc\x8f",
      "\xe7\xa6\x81\xe9\xa2\x84\xe8\xa7\x88", "\xe8\xbf\x94\xe4\xbf\xae\xe7\xa7\xb0", "\xe9\xa2\x84\xe8\xa7\x88\xe7\xa7\xb0", "\xe5\x90\xab\xe9\xbb\x91\xe8\xaf\x9d"};
  size_t uWS = (uPos > 48u) ? (uPos - 48u) : 0u, uWL = 0u; char acW[56];
  for (size_t uI = uPos; uI > uWS;) {
    uI--;
    if (('\n' == pcB[uI]) || (';' == pcB[uI]) || ('!' == pcB[uI])) { uWS = uI + 1u; break; }
    if ((uI + 3u <= uPos) && ((0 == memcmp(pcB + uI, "\xe3\x80\x82", 3u)) || (0 == memcmp(pcB + uI, "\xef\xbc\x9b", 3u)) ||
                              (0 == memcmp(pcB + uI, "\xef\xbc\x81", 3u)))) { uWS = uI + 3u; break; }
  }
  uWL = (uPos - uWS < sizeof(acW)) ? (uPos - uWS) : (sizeof(acW) - 1u);
  memcpy(acW, pcB + uWS, uWL); acW[uWL] = '\0';
  for (size_t uK = 0u; uK < (sizeof(s_apcN) / sizeof(s_apcN[0])); uK++) if (NULL != strstr(acW, s_apcN[uK])) return DM_TRUE;
  return DM_FALSE;
}
static void dao__pr_push(dm_io dao_prose_report_st *pstR, dm_in const char *pcRule, dm_in bool_t bErr,
                         dm_in size_t uLn, dm_in const char *pcTok, dm_in const char *pcHint)
{
  dao_prose_finding_st *pstIt = NULL;
  if (pstR->uLen >= pstR->uCap) {
    size_t uNC = (0u == pstR->uCap) ? 8u : (pstR->uCap * 2u);
    dao_prose_finding_st *pstN = (dao_prose_finding_st *)dao_mem_realloc(pstR->pstItems, uNC * sizeof(*pstN), DAO_MEM_TAG_UTIL);
    if (NULL == pstN) return;
    pstR->pstItems = pstN; pstR->uCap = uNC;
  }
  pstIt = &pstR->pstItems[pstR->uLen++]; memset(pstIt, 0, sizeof(*pstIt));
  (void)snprintf(pstIt->acErrorCode, sizeof(pstIt->acErrorCode), "JARGON_OR_AMBIGUOUS_REPORT");
  (void)snprintf(pstIt->acRuleId, sizeof(pstIt->acRuleId), "%s", pcRule);
  (void)snprintf(pstIt->acSeverity, sizeof(pstIt->acSeverity), "%s", (DM_TRUE == bErr) ? "ERROR" : "WARN");
  pstIt->uLine = uLn; (void)snprintf(pstIt->acToken, sizeof(pstIt->acToken), "%s", pcTok);
  (void)snprintf(pstIt->acFixHint, sizeof(pstIt->acFixHint), "%s", pcHint);
  if (DM_TRUE == bErr) pstR->uErrors++; else pstR->uWarns++;
}
static void dao__pr_scan_toks(dm_in const char *pcM, dm_in const char *const *ppcT, dm_in size_t uC,
                              dm_in const char *pcRule, dm_in bool_t bErr, dm_in const char *pcHint,
                              dm_in bool_t bTplMicro, dm_io dao_prose_report_st *pstR)
{
  for (size_t uK = 0u; uK < uC; uK++) {
    size_t uTL = strlen(ppcT[uK]);
    for (const char *pcP = strstr(pcM, ppcT[uK]); NULL != pcP; pcP = strstr(pcP + uTL, ppcT[uK])) {
      size_t uO = (size_t)(pcP - pcM); bool_t bSk = dao__pr_negated(pcM, uO);
      if ((DM_FALSE == bSk) && (DM_TRUE == bTplMicro) && (0 == strcmp(ppcT[uK], "\xe5\xbe\xae\xe4\xbf\xae")) &&
          (uO >= 6u) && (0 == memcmp(pcM + uO - 6u, "\xe6\x9e\x81\xe5\xb0\x8f", 6u))) bSk = DM_TRUE;
      if ((DM_FALSE == bSk) && (0 == strcmp(ppcT[uK], "\xe4\xb8\x8a\xe7\xba\xbf")) &&
          ((0 == memcmp(pcP + uTL, "\xe5\x89\x8d", 3u)) || ((uO >= 3u) && (0 == memcmp(pcM + uO - 3u, "\xe5\xb7\xb2", 3u))) ||
           ((uO >= 6u) && (0 == memcmp(pcM + uO - 6u, "\xe9\xa2\x84\xe8\xa7\x88", 6u))))) bSk = DM_TRUE;
      if (DM_FALSE == bSk) dao__pr_push(pstR, pcRule, bErr, dao__pr_line(pcM, uO), ppcT[uK], pcHint);
    }
  }
}
static bool_t dao__pr_code_tok(dm_in const char *pcT, dm_in size_t uL) {
  static const char *const s_apcE[] = {"L2a", "L2b", "S5a", "S5b", "SSOT", "WIP", "DAG", "LLD", "HLD", "WBS"};
  for (size_t uI = 0u; uI < (sizeof(s_apcE) / sizeof(s_apcE[0])); uI++)
    if ((strlen(s_apcE[uI]) == uL) && (0 == memcmp(pcT, s_apcE[uI], uL))) return DM_TRUE;
  if ((2u == uL) && ((('U' == pcT[0]) && (pcT[1] >= '0') && (pcT[1] <= '5')) || (('S' == pcT[0]) && (pcT[1] >= '0') && (pcT[1] <= '7')))) return DM_TRUE;
  if ((3u == uL) && ('S' == pcT[0]) && ('G' == pcT[1]) && (pcT[2] >= '1') && (pcT[2] <= '9')) return DM_TRUE;
  if ((5u == uL) && ('-' == pcT[2]) && ('R' == pcT[3]) && (pcT[4] >= '1') && (pcT[4] <= '9') &&
      ((('U' == pcT[0]) && (pcT[1] >= '0') && (pcT[1] <= '5')) || (('P' == pcT[0]) && (pcT[1] >= '0') && (pcT[1] <= '2')))) return DM_TRUE;
  if (((4u == uL) || (5u == uL)) && ('F' == pcT[0]) && ('T' == pcT[1]) && ('-' == pcT[2]) &&
      (pcT[3] >= '1') && (pcT[3] <= '9') && ((4u == uL) || (0 != isdigit((unsigned char)pcT[4])))) return DM_TRUE;
  return DM_FALSE;
}
static void dao__pr_scan_acronyms(dm_in const char *pcM, dm_in size_t uL, dm_in bool_t bStrict, dm_io dao_prose_report_st *pstR) {
  const char *pcH = "Replace internal pipeline codes with plain Chinese status and move IDs to footer/table";
  size_t uTot = 0u, uPara = 0u, uPLn = 1u, uLLn = 1u; char acFirst[32]; bool_t bRep = DM_FALSE;
  acFirst[0] = '\0';
  for (size_t uI = 0u; uI < uL; uI++) {
    if (('\n' == pcM[uI]) && ((uI + 1u < uL) && ('\n' == pcM[uI + 1u]))) { uPara = 0u; bRep = DM_FALSE; continue; }
    if ((0 != isalpha((unsigned char)pcM[uI])) && ((0u == uI) || ((0 == isalnum((unsigned char)pcM[uI - 1u])) && ('-' != pcM[uI - 1u]) && ('/' != pcM[uI - 1u]) && ('_' != pcM[uI - 1u])))) {
      size_t uJ = uI;
      while ((uJ < uL) && ((0 != isalnum((unsigned char)pcM[uJ])) || ('-' == pcM[uJ]))) uJ++;
      if ((uJ - uI <= 6u) && ((uJ == uL) || (('/' != pcM[uJ]) && ('_' != pcM[uJ]))) && (DM_TRUE == dao__pr_code_tok(pcM + uI, uJ - uI))) {
        size_t uG = uJ; while ((uG < uL) && (' ' == pcM[uG])) uG++;
        bool_t bGl = (((uG < uL) && ('(' == pcM[uG])) || ((uG + 3u <= uL) && (0 == memcmp(pcM + uG, "\xef\xbc\x88", 3u)))) ? DM_TRUE : DM_FALSE;
        if ((DM_FALSE == bGl) && (DM_FALSE == dao__pr_negated(pcM, uI))) {
          if (0u == uPara) { uPLn = dao__pr_line(pcM, uI); (void)snprintf(acFirst, sizeof(acFirst), "%.*s", (int)(uJ - uI), pcM + uI); }
          uPara++; uTot++; uLLn = dao__pr_line(pcM, uI);
          if ((uPara >= 2u) && (DM_FALSE == bRep)) { dao__pr_push(pstR, "PROSE_ACRONYM_WALL", bStrict, uPLn, acFirst, pcH); bRep = DM_TRUE; }
        }
      }
      uI = (uJ > uI) ? (uJ - 1u) : uI;
    }
  }
  if ((uTot >= 3u) && (DM_FALSE == bRep) && (0u == pstR->uLen))
    dao__pr_push(pstR, "PROSE_ACRONYM_WALL", bStrict, uLLn, ('\0' != acFirst[0]) ? acFirst : "ACRONYM", pcH);
}
static void dao__pr_scan_batch_terms(dm_in const char *pcM, dm_in size_t uL,
                                     dm_io dao_prose_report_st *pstR)
{
  static const char *const s_pcH =
      "Replace deprecated batch term (\xe6\x89\xb9\xe6\xac\xa1/\xe7\xac\xacX\xe6\x89\xb9) with train/carriage wording (\xe8\xbd\xa6\xe6\xac\xa1/\xe5\x88\x97\xe8\xbd\xa6/\xe8\xbd\xa6\xe5\x8e\xa2)";
  static const char *const s_apcZhNum[] = {
      "\xe4\xb8\x80", "\xe4\xba\x8c", "\xe4\xb8\x89", "\xe5\x9b\x9b", "\xe4\xba\x94",
      "\xe5\x85\xad", "\xe4\xb8\x83", "\xe5\x85\xab", "\xe4\xb9\x9d", "\xe5\x8d\x81",
      "\xe9\x9b\xb6", "\xe4\xb8\xa4", "\xe9\xa6\x96", "\xe6\x9c\xab", "\xe6\x9c\xac",
      "\xe4\xb8\x8b", "\xe4\xb8\x8a"};
  for (const char *pcP = strstr(pcM, "\xe6\x89\xb9\xe6\xac\xa1");
       NULL != pcP;
       pcP = strstr(pcP + 6, "\xe6\x89\xb9\xe6\xac\xa1"))
  {
    size_t uO = (size_t)(pcP - pcM);
    if (DM_FALSE == dao__pr_negated(pcM, uO))
    {
      dao__pr_push(pstR, "PROSE_DEPRECATED_BATCH_TERM", DM_TRUE,
                   dao__pr_line(pcM, uO), "\xe6\x89\xb9\xe6\xac\xa1", s_pcH);
    }
  }
  for (const char *pcP = strstr(pcM, "\xe7\xac\xac");
       NULL != pcP;
       pcP = strstr(pcP + 3, "\xe7\xac\xac"))
  {
    size_t uO = (size_t)(pcP - pcM);
    size_t uQ = uO + 3u;
    size_t uBody = 0u;
    while ((uQ < uL) && (uBody < 12u))
    {
      if ((0 != isalnum((unsigned char)pcM[uQ])) || ('-' == pcM[uQ]))
      {
        uQ++;
        uBody++;
        continue;
      }
      bool_t bZh = DM_FALSE;
      if (uQ + 3u <= uL)
      {
        for (size_t uK = 0u; uK < (sizeof(s_apcZhNum) / sizeof(s_apcZhNum[0])); uK++)
        {
          if (0 == memcmp(pcM + uQ, s_apcZhNum[uK], 3u))
          {
            bZh = DM_TRUE;
            break;
          }
        }
      }
      if (DM_TRUE == bZh)
      {
        uQ += 3u;
        uBody += 3u;
      }
      else
      {
        break;
      }
    }
    if ((uBody > 0u) && (uQ + 3u <= uL) && (0 == memcmp(pcM + uQ, "\xe6\x89\xb9", 3u)) &&
        !((uQ + 6u <= uL) &&
          ((0 == memcmp(pcM + uQ + 3u, "\xe6\xac\xa1", 3u)) ||
           (0 == memcmp(pcM + uQ + 3u, "\xe9\x87\x8f", 3u)))) &&
        (DM_FALSE == dao__pr_negated(pcM, uO)))
    {
      char acTok[32];
      size_t uTL = (uQ + 3u - uO < sizeof(acTok)) ? (uQ + 3u - uO) : (sizeof(acTok) - 1u);
      memcpy(acTok, pcM + uO, uTL);
      acTok[uTL] = '\0';
      dao__pr_push(pstR, "PROSE_DEPRECATED_BATCH_TERM", DM_TRUE,
                   dao__pr_line(pcM, uO), acTok, s_pcH);
    }
  }
}
dao_err_code_et dao_prose_gate_scan(dm_in const char *pcText, dm_in size_t uTextLen,
                                    dm_in const dao_prose_opt_st *pstOpt,
                                    dm_out dao_prose_report_st *pstOut, dm_out dao_error_st *pstErr)
{
  static const char *const s_apcRel[] = {
      "\xe5\xb1\x80\xe5\x9f\x9f\xe7\xbd\x91\xe9\xa2\x84\xe8\xa7\x88\xe4\xb8\x8a\xe7\xba\xbf", "\xe9\xa2\x84\xe8\xa7\x88\xe7\x89\x88\xe5\xb7\xb2\xe4\xb8\x8a\xe7\xba\xbf",
      "\xe5\xb7\xb2\xe4\xb8\x8a\xe7\xba\xbf\xef\xbc\x88\xe6\x9c\xac\xe5\x9c\xb0\xef\xbc\x89", "\xe5\xb7\xb2\xe4\xb8\x8a\xe7\xba\xbf",
      "\xe4\xb8\x8a\xe7\xba\xbf", "\xe6\xad\xa3\xe5\xbc\x8f\xe5\x8f\x91\xe5\xb8\x83", "\xe5\x85\xa8\xe9\x87\x8f\xe5\x8f\x91\xe5\xb8\x83",
      "\xe7\x9b\xb4\xe6\x8e\xa5\xe4\xb8\x8a\xe4\xb8\xbb\xe7\xba\xbf", "\xe6\x8e\xa8\xe4\xb8\x8a\xe7\x94\x9f\xe4\xba\xa7"};
  static const char *const s_apcJar[] = {
      "\xe5\xa2\x9e\xe9\x87\x8f\xe7\x83\xad\xe7\xbc\x93\xe5\xad\x98\xe6\x9b\xb4\xe6\x96\xb0", "\xe7\x83\xad\xe7\xbc\x93\xe5\xad\x98\xe5\xa2\x9e\xe9\x87\x8f\xe7\x9b\xb4\xe6\x9b\xb4",
      "\xe5\xbe\xae\xe4\xbf\xae", "\xe5\xbe\xae\xe6\xb5\x81", "\xe9\x97\xad\xe7\x8e\xaf\xe6\x8b\x89\xe6\xbb\xa1", "\xe5\x85\xa8\xe6\x96\xb9\xe4\xbd\x8d\xe8\xb5\x8b\xe8\x83\xbd"};
  static const char *const s_apcAmbR[] = {
      "\xe5\x9f\xba\xe6\x9c\xac\xe5\xae\x8c\xe6\x88\x90", "\xe5\xa4\xa7\xe6\xa6\x82\xe6\xb2\xa1\xe9\x97\xae\xe9\xa2\x98", "\xe5\xba\x94\xe8\xaf\xa5\xe5\x8f\xaf\xe4\xbb\xa5",
      "\xe7\x90\x86\xe8\xae\xba\xe4\xb8\x8a\xe9\x80\x9a\xe8\xbf\x87", "\xe6\x9a\x82\xe6\x9c\xaa\xe5\xae\x9e\xe6\xb5\x8b\xe4\xbd\x86\xe5\xb7\xb2\xe4\xbf\xae\xe5\xa4\x8d",
      "\xe5\x85\x88\xe8\xbf\x99\xe6\xa0\xb7\xe5\x90\x8e\xe7\xbb\xad\xe5\x86\x8d\xe8\xa1\xa5"};
  static const char *const s_apcAmbT[] = {
      "\xe5\xa4\xa7\xe6\xa6\x82\xe6\xb2\xa1\xe9\x97\xae\xe9\xa2\x98", "\xe7\x90\x86\xe8\xae\xba\xe4\xb8\x8a\xe9\x80\x9a\xe8\xbf\x87",
      "\xe6\x9a\x82\xe6\x9c\xaa\xe5\xae\x9e\xe6\xb5\x8b\xe4\xbd\x86\xe5\xb7\xb2\xe4\xbf\xae\xe5\xa4\x8d", "\xe5\x85\x88\xe8\xbf\x99\xe6\xa0\xb7\xe5\x90\x8e\xe7\xbb\xad\xe5\x86\x8d\xe8\xa1\xa5"};
  dao_prose_opt_st stDef; const dao_prose_opt_st *pstO = (NULL != pstOpt) ? pstOpt : &stDef; char *pcM = NULL;
  memset(&stDef, 0, sizeof(stDef));
  if ((NULL == pcText) || (NULL == pstOut)) return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid args");
  memset(pstOut, 0, sizeof(*pstOut));
  if (DM_TRUE == dao__pr_bot_wire(pcText, uTextLen)) { pstOut->bSkippedBotWire = DM_TRUE; return DAO_ERR_OK; }
  pcM = dao__pr_mask_buf(pcText, uTextLen);
  if (NULL == pcM) return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  if (DAO_PROSE_MODE_REPORT == pstO->eMode) {
    if (DM_FALSE == pstO->bReleaseContext)
      dao__pr_scan_toks(pcM, s_apcRel, sizeof(s_apcRel) / sizeof(s_apcRel[0]), "PROSE_FALSE_RELEASE", DM_TRUE,
                        "Replace with plain status (local preview, not production) or pass --release-context", DM_FALSE, pstOut);
    dao__pr_scan_toks(pcM, s_apcJar, sizeof(s_apcJar) / sizeof(s_apcJar[0]), "PROSE_OPAQUE_JARGON", DM_TRUE,
                      "Replace invented jargon with plain Chinese describing the concrete action", DM_FALSE, pstOut);
    dao__pr_scan_batch_terms(pcM, uTextLen, pstOut);
    dao__pr_scan_acronyms(pcM, uTextLen, pstO->bStrict, pstOut);
    dao__pr_scan_toks(pcM, s_apcAmbR, sizeof(s_apcAmbR) / sizeof(s_apcAmbR[0]), "PROSE_AMBIGUOUS_CLAIM", pstO->bStrict,
                      "State concrete verified facts instead of vague hedges", DM_FALSE, pstOut);
  } else {
    dao__pr_scan_toks(pcM, s_apcJar, sizeof(s_apcJar) / sizeof(s_apcJar[0]), "PROSE_OPAQUE_JARGON", DM_TRUE,
                      "Replace invented jargon in template with plain Chinese", DM_TRUE, pstOut);
    dao__pr_scan_toks(pcM, s_apcAmbT, sizeof(s_apcAmbT) / sizeof(s_apcAmbT[0]), "PROSE_AMBIGUOUS_CLAIM", pstO->bStrict,
                      "Replace ambiguous claim in template with concrete rule", DM_FALSE, pstOut);
  }
  if ((NULL != pstO->pcDictPath) && (DM_TRUE == dao_plat_path_is_file(pstO->pcDictPath))) {
    char *pcRaw = NULL; size_t uDL = 0u; dao_json_st *pstDT = NULL; dao_error_st stDE; dao_err_clear(&stDE);
    if ((DM_OK == dm_fs_read_file(pstO->pcDictPath, 131072u, &pcRaw, &uDL)) && (NULL != pcRaw)) {
      if ((DAO_ERR_OK == dao_toml_parse(pcRaw, &pstDT, &stDE)) && (NULL != pstDT)) {
        dao_sv_st stEx; dao_sv_init(&stEx); dao_arg_list(pstDT, "extra_jargon", &stEx);
        if (stEx.uLen > 0u) dao__pr_scan_toks(pcM, (const char *const *)stEx.ppcItems, stEx.uLen, "PROSE_OPAQUE_JARGON", DM_TRUE, "Replace custom dict jargon with plain Chinese", DM_FALSE, pstOut);
        dao_sv_free(&stEx); dao_json_free(pstDT);
      }
      dm_free(pcRaw);
    }
  }
  dao_mem_free(pcM); return DAO_ERR_OK;
}
/* DAO-189 Poteto Relief: Zero-Write, Zero-Refusal Preflight (dao preflight) */

static bool_t dao__pf_has_neg(dm_in const char *pcT) {
  static const char *const s_apcKw[] = {
      "neg", "invalid", "reject", "fail-closed", "400", "401", "403", "429",
      "tamper", "corrupt", "\xe5\x8f\x8d\xe4\xbe\x8b", "\xe9\x9d\x9e\xe6\xb3\x95", "\xe6\x8b\x92"};
  size_t uTL = (NULL != pcT) ? strlen(pcT) : 0u;
  if (0u == uTL) return DM_FALSE;
  for (size_t uK = 0u; uK < (sizeof(s_apcKw) / sizeof(s_apcKw[0])); uK++) {
    size_t uKL = strlen(s_apcKw[uK]);
    for (size_t uI = 0u; uI + uKL <= uTL; uI++) {
      size_t uJ = 0u;
      while ((uJ < uKL) && (tolower((unsigned char)pcT[uI + uJ]) == tolower((unsigned char)s_apcKw[uK][uJ]))) uJ++;
      if (uJ == uKL) return DM_TRUE;
    }
  }
  return DM_FALSE;
}
static void dao__pf_anc(dm_in const dao_lib_st *pstL, dm_in const char *pcId, dm_io dao_sv_st *pstAll) {
  const dao_card_st *pstC = dao_lib_get(pstL, pcId);
  if ((NULL == pstC) || (DM_TRUE == dao_sv_contains(pstAll, pcId))) return;
  (void)dao_sv_push(pstAll, pcId);
  for (size_t uI = 0u; uI < pstC->stParents.uLen; uI++) dao__pf_anc(pstL, pstC->stParents.ppcItems[uI], pstAll);
}
static dao_err_code_et dao__pf_cards(dm_in const dao_preflight_opt_st *pstO,
                                     dm_out dao_sb_st *pstOut, dm_out bool_t *pbReady, dm_out dao_error_st *pstErr)
{
  dao_lib_st stL; dao_sv_st stIn, stMiss, stAll, stCh; dao_json_st *pstJ = NULL;
  const char *pcP = pstO->pcCardsCsv;
  memset(&stL, 0, sizeof(stL)); dao_sv_init(&stIn); dao_sv_init(&stMiss); dao_sv_init(&stAll); dao_sv_init(&stCh);
  if (DAO_ERR_OK != dao_lib_load(pstO->pcRoot, pstO->pcFlow, &stL, pstErr)) return pstErr->eCode;
  while ((NULL != pcP) && ('\0' != *pcP)) {
    const char *pcS = NULL;
    while (('\0' != *pcP) && ((',' == *pcP) || (' ' == *pcP) || ('[' == *pcP) || (']' == *pcP) || ('"' == *pcP) || ('\'' == *pcP))) pcP++;
    pcS = pcP;
    while (('\0' != *pcP) && (',' != *pcP) && (']' != *pcP) && ('"' != *pcP) && ('\'' != *pcP) && (' ' != *pcP)) pcP++;
    if (pcP > pcS) {
      dao_sb_st stT; dao_sb_init(&stT); (void)dao_sb_append_n(&stT, pcS, (size_t)(pcP - pcS));
      if (DM_FALSE == dao_sv_contains(&stIn, stT.pcData)) (void)dao_sv_push(&stIn, stT.pcData);
      dao_sb_free(&stT);
    }
  }
  for (size_t uI = 0u; uI < stIn.uLen; uI++) {
    const dao_card_st *pstC = dao_lib_get(&stL, stIn.ppcItems[uI]);
    dao__pf_anc(&stL, stIn.ppcItems[uI], &stAll);
    if (NULL == pstC) { (void)dao_sv_push(&stMiss, stIn.ppcItems[uI]); continue; }
    for (size_t uP = 0u; uP < pstC->stParents.uLen; uP++) {
      const char *pcPar = pstC->stParents.ppcItems[uP];
      if ((DM_FALSE == dao_sv_contains(&stIn, pcPar)) && (DM_FALSE == dao_sv_contains(&stMiss, pcPar))) (void)dao_sv_push(&stMiss, pcPar);
    }
  }
  for (int iL = (int)DAO_LAYER_DAO; iL <= (int)DAO_LAYER_SHI; iL++)
    for (size_t uI = 0u; uI < stAll.uLen; uI++) {
      const dao_card_st *pstC = dao_lib_get(&stL, stAll.ppcItems[uI]);
      if ((NULL != pstC) && ((int)pstC->eLayer == iL)) (void)dao_sv_push(&stCh, pstC->pcId);
    }
  *pbReady = (0u == stMiss.uLen) ? DM_TRUE : DM_FALSE;
  pstJ = dao_json_new_obj(); dao_jset_bool(pstJ, "ok", *pbReady);
  dao_jset_sv(pstJ, "missing_parents", &stMiss); dao_jset_sv(pstJ, "suggested_chain", &stCh);
  dao_jset_str(pstJ, "fix_hint", (0u == stMiss.uLen) ? "Card chain complete; ready for dao select-chain" : "Add missing_parents or pass suggested_chain to dao select-chain");
  (void)dao_json_serialize(pstJ, DM_FALSE, pstOut); dao_json_free(pstJ);
  dao_sv_free(&stCh); dao_sv_free(&stAll); dao_sv_free(&stMiss); dao_sv_free(&stIn); dao_lib_free(&stL);
  return DAO_ERR_OK;
}
static bool_t dao__pf_tier_ok(dm_in const dao_task_st *pstT, dm_in const char *pcTier, dm_in const char *pcDbl, dm_in bool_t bGui, dm_in bool_t bStr, dm_in bool_t bFull) {
  bool_t bHi = ((NULL != pstT->pcStage) && ((0 == strcmp(pstT->pcStage, "S5")) || (0 == strcmp(pstT->pcStage, "S5a")) || (0 == strcmp(pstT->pcStage, "S5b")) || (0 == strcmp(pstT->pcStage, "U4")))) ? DM_TRUE : DM_FALSE;
  if ((NULL != pcTier) && ('\0' != pcTier[0])) {
    if ((0 != strcmp(pcTier, "L1")) && (0 != strcmp(pcTier, "L2")) && (0 != strcmp(pcTier, "L3")) && (0 != strcmp(pcTier, "L3-script")) && (0 != strcmp(pcTier, "L3-live"))) return DM_FALSE;
    if ((0 == strcmp(pcTier, "L1")) && ((DM_TRUE == bHi) || (DM_TRUE == bGui))) return DM_FALSE;
    if ((DM_TRUE == bStr) && (DM_TRUE == bFull) && ((0 == strcmp(pcTier, "L1")) || (0 == strcmp(pcTier, "L2")) || (0 == strcmp(pcTier, "L3-script")))) return DM_FALSE;
  }
  if ((NULL != pcDbl) && ('\0' != pcDbl[0])) {
    if ((0 != strcmp(pcDbl, "none")) && (0 != strcmp(pcDbl, "loopback")) && (0 != strcmp(pcDbl, "mock")) && (0 != strcmp(pcDbl, "partial"))) return DM_FALSE;
    if ((DM_TRUE == bStr) && (DM_TRUE == bFull) && (0 != strcmp(pcDbl, "none"))) return DM_FALSE;
    if ((NULL != pcTier) && ((0 == strcmp(pcTier, "L3")) || (0 == strcmp(pcTier, "L3-live"))) && ((0 == strcmp(pcDbl, "mock")) || (0 == strcmp(pcDbl, "loopback")))) return DM_FALSE;
  }
  return DM_TRUE;
}
static void dao__pf_check_steps(dm_in const dao_config_st *pstCfg, dm_in const dao_lib_st *pstL, dm_in const dao_task_st *pstT, dm_in const dao_preflight_opt_st *pstO,
                                dm_in const dao_kvlist_st *pstEv, dm_in const dao_kvlist_st *pstWv, dm_io dao_sv_st *pstMG, dm_io dao_sv_st *pstMC,
                                dm_out bool_t *pbGui, dm_out bool_t *pbStr, dm_out bool_t *pbSWv) {
  const dao_json_st *pstChk = (NULL != pstO->pstArgs) ? dao_json_obj_get(pstO->pstArgs, "checklist") : NULL;
  size_t uN = pstT->uStepsLen + pstT->uSideLen; *pbGui = DM_FALSE; *pbStr = DM_FALSE; *pbSWv = DM_FALSE;
  for (size_t uI = 0u; uI < uN; uI++) {
    const dao_step_st *pstS = (uI < pstT->uStepsLen) ? &pstT->pstSteps[uI] : &pstT->pstSide[uI - pstT->uStepsLen];
    const dao_card_st *pstC = ((DAO_STEP_SELECTED == pstS->eHow) && (NULL != pstS->pcCard)) ? dao_lib_get(pstL, pstS->pcCard) : NULL;
    if (NULL == pstC) continue;
    for (size_t uG = 0u; uG < pstC->stGates.uLen; uG++) {
      const char *pcG = pstC->stGates.ppcItems[uG], *pcE = dao_kv_get(pstEv, pcG), *pcW = dao_kv_get(pstWv, pcG);
      bool_t bSG = ((NULL != pstCfg) && (DM_TRUE == dao_sv_contains(&pstCfg->stGate.stStrictNoWaive, pcG))) ? DM_TRUE : DM_FALSE;
      bool_t bHE = ((NULL != pcE) && (strlen(pcE) >= 6u)) ? DM_TRUE : DM_FALSE, bHW = ((NULL != pcW) && (strlen(pcW) >= 4u)) ? DM_TRUE : DM_FALSE;
      if (0 == strcmp(pcG, "G-l3-real-gui")) *pbGui = DM_TRUE;
      if (DM_TRUE == bSG) *pbStr = DM_TRUE;
      if ((DM_FALSE == bHE) && ((DM_TRUE == bSG) || (DM_FALSE == bHW))) {
        if ((DM_TRUE == bSG) && (DM_TRUE == bHW)) *pbSWv = DM_TRUE;
        if (DM_FALSE == dao_sv_contains(pstMG, pcG)) (void)dao_sv_push(pstMG, pcG);
      }
    }
    if ((DM_FALSE == pstT->bHasBackfill) && (DM_FALSE == pstO->bQuick) && (dao_sess_card_real_items(pstC) > 0u) &&
        ((NULL == pstChk) || (NULL == dao_json_obj_get(pstChk, pstC->pcId))) && (DM_FALSE == dao_sv_contains(pstMC, pstC->pcId))) (void)dao_sv_push(pstMC, pstC->pcId);
  }
}
static bool_t dao__pf_missing_neg(dm_in const dao_task_st *pstT, dm_in const char *pcNP, dm_in const dao_kvlist_st *pstEv) {
  bool_t bRO = ((NULL != pstT->pcWorkClass) && (0 == strcmp(pstT->pcWorkClass, "readonly"))) ? DM_TRUE : DM_FALSE;
  bool_t bCod = (((NULL != pstT->pcWorkClass) && (0 == strcmp(pstT->pcWorkClass, "coding"))) ||
                 ((NULL != pstT->pcStage) && ((0 == strcmp(pstT->pcStage, "S4")) || (0 == strcmp(pstT->pcStage, "U2")) || (0 == strcmp(pstT->pcStage, "\xe5\x81\x9a"))))) ? DM_TRUE : DM_FALSE;
  if ((DM_FALSE == bCod) || (DM_TRUE == bRO) || (DM_TRUE == dao__pf_has_neg(pcNP))) return DM_FALSE;
  for (size_t uI = 0u; uI < pstEv->uLen; uI++) if (DM_TRUE == dao__pf_has_neg(pstEv->pstItems[uI].pcVal)) return DM_FALSE;
  return DM_TRUE;
}
static void dao__pf_trim_item(dm_in const char *pcS, dm_in size_t uMax, dm_io dao_sb_st *pstO) {
  size_t uL = (NULL != pcS) ? strlen(pcS) : 0u;
  dao_sb_clear(pstO);
  if ((0u == uL) || (uL <= uMax) || (uMax < 6u)) { if (uL > 0u) (void)dao_sb_append_n(pstO, pcS, (uL <= uMax) ? uL : uMax); return; }
  const char *pcSl = strrchr(pcS, '/'), *pcBs = strrchr(pcS, '\\');
  const char *pcB = (NULL != pcSl) ? (((NULL != pcBs) && (pcBs > pcSl)) ? pcBs : pcSl) : pcBs;
  if ((NULL != pcB) && ('\0' != pcB[1]) && ((strlen(pcB + 1) + 4u) <= uMax)) { (void)dao_sb_appendf(pstO, ".../%s", pcB + 1); return; }
  size_t uOff = uL - (uMax - 3u);
  while ((uOff < uL) && (0x80u == (((unsigned char)pcS[uOff]) & 0xC0u))) uOff++;
  (void)dao_sb_appendf(pstO, "...%s", pcS + uOff);
}
static void dao__pf_cap_sv(dm_in const dao_sv_st *pstIn, dm_in size_t uCap, dm_in size_t uMaxCh, dm_io dao_sv_st *pstOut) {
  dao_sb_st stT; size_t uLim = (pstIn->uLen < uCap) ? pstIn->uLen : uCap;
  dao_sb_init(&stT);
  for (size_t uI = 0u; uI < uLim; uI++) { dao__pf_trim_item(pstIn->ppcItems[uI], uMaxCh, &stT); (void)dao_sv_push(pstOut, (NULL != stT.pcData) ? stT.pcData : ""); }
  if (pstIn->uLen > uLim) { char acM[32]; (void)snprintf(acM, sizeof(acM), "...+%zu", pstIn->uLen - uLim); (void)dao_sv_push(pstOut, acM); }
  dao_sb_free(&stT);
}
static void dao__pf_emit_budget(dm_in const dao_task_st *pstT, dm_in bool_t bRdy, dm_in bool_t bTier, dm_in bool_t bNeg,
                                dm_in const dao_sv_st *pstMG, dm_in const dao_sv_st *pstMC, dm_in const dao_sv_st *pstMO,
                                dm_in const char *pcH, dm_out dao_sb_st *pstOut) {
  static const size_t s_auP[5][3] = {{999u, 9999u, 9999u}, {4u, 28u, 128u}, {2u, 20u, 80u}, {1u, 16u, 48u}, {0u, 12u, 32u}};
  for (size_t uP = 0u; uP < 5u; uP++) {
    dao_sv_st stG, stC, stO; dao_sb_st stH, stTk; dao_json_st *pstJ = dao_json_new_obj();
    size_t uHL = strlen(pcH), uHC = (uHL < s_auP[uP][2]) ? uHL : s_auP[uP][2];
    dao_sv_init(&stG); dao_sv_init(&stC); dao_sv_init(&stO); dao_sb_init(&stH); dao_sb_init(&stTk);
    dao__pf_cap_sv(pstMG, s_auP[uP][0], s_auP[uP][1], &stG); dao__pf_cap_sv(pstMC, s_auP[uP][0], s_auP[uP][1], &stC); dao__pf_cap_sv(pstMO, s_auP[uP][0], s_auP[uP][1], &stO);
    if (uHC < uHL) { while ((uHC > 0u) && (0x80u == (((unsigned char)pcH[uHC]) & 0xC0u))) uHC--; }
    (void)dao_sb_append_n(&stH, pcH, uHC); dao__pf_trim_item(pstT->pcId, (4u == uP) ? 24u : 96u, &stTk);
    dao_jset_bool(pstJ, "ok", bRdy); dao_jset_str(pstJ, "task", (NULL != stTk.pcData) ? stTk.pcData : ""); dao_jset_bool(pstJ, "ready", bRdy);
    dao_jset_sv(pstJ, "missing_gates", &stG); dao_jset_bool(pstJ, "tier_ok", bTier);
    dao_jset_sv(pstJ, "missing_checklists", &stC); dao_jset_bool(pstJ, "quick_eligible", (DAO_TASK_FIXED == pstT->eKind) ? DM_TRUE : DM_FALSE);
    dao_jset_sv(pstJ, "missing_outputs", &stO); dao_jset_bool(pstJ, "missing_neg_proof", bNeg);
    dao_jset_str(pstJ, "fix_hint", (NULL != stH.pcData) ? stH.pcData : "");
    dao_sb_clear(pstOut); (void)dao_json_serialize(pstJ, DM_FALSE, pstOut);
    dao_json_free(pstJ); dao_sb_free(&stTk); dao_sb_free(&stH); dao_sv_free(&stO); dao_sv_free(&stC); dao_sv_free(&stG);
    if (pstOut->uLen < 600u) break;
  }
}
static dao_json_st *dao__col_build(dm_in const dao_state_st *pstState, dm_in int64 i64Now,
                                   dm_in bool_t bCompact, dm_out bool_t *pbTrig);
dao_err_code_et dao_preflight_eval(dm_in const dao_preflight_opt_st *pstOpt,
                                   dm_out dao_sb_st *pstOutJson, dm_out bool_t *pbReady, dm_out dao_error_st *pstErr)
{
  dao_config_st stCfg; dao_lib_st stLib; dao_sb_st stRec; dao_record_store_st stSt;
  dao_event_list_st stEvs; dao_load_report_st stRep; dao_state_st stState;
  dao_kvlist_st stEv, stWv; dao_sv_st stMG, stMC, stMO, stOuts;
  const dao_task_st *pstT = NULL; bool_t bTier = DM_TRUE, bGui = DM_FALSE, bStr = DM_FALSE, bSWv = DM_FALSE, bFull = DM_TRUE, bNeg = DM_FALSE, bRdy = DM_FALSE;
  if ((NULL == pstOpt) || (NULL == pstOutJson) || (NULL == pbReady) || (NULL == pstOpt->pcRoot)) return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid preflight args");
  if ((NULL != pstOpt->pcCardsCsv) && ('\0' != pstOpt->pcCardsCsv[0])) return dao__pf_cards(pstOpt, pstOutJson, pbReady, pstErr);
  if ((NULL == pstOpt->pcTaskId) || ('\0' == pstOpt->pcTaskId[0])) return dao_err_set(pstErr, DAO_ERR_ARGS, "preflight requires task=<T> or --cards <csv>");
  memset(&stCfg, 0, sizeof(stCfg)); memset(&stLib, 0, sizeof(stLib)); memset(&stSt, 0, sizeof(stSt));
  memset(&stEvs, 0, sizeof(stEvs)); memset(&stRep, 0, sizeof(stRep)); memset(&stState, 0, sizeof(stState));
  dao_sb_init(&stRec); dao_kv_init(&stEv); dao_kv_init(&stWv); dao_sv_init(&stMG); dao_sv_init(&stMC); dao_sv_init(&stMO); dao_sv_init(&stOuts);
  if ((DAO_ERR_OK != dao_config_load(pstOpt->pcRoot, pstOpt->pcFlow, &stCfg, pstErr)) || (DAO_ERR_OK != dao_lib_load(pstOpt->pcRoot, pstOpt->pcFlow, &stLib, pstErr))) goto done;
  {
    const char *pcFl = ((NULL != pstOpt->pcFlow) && ('\0' != pstOpt->pcFlow[0])) ? pstOpt->pcFlow : (DM_TRUE == dao_card_is_v5_layout(pstOpt->pcRoot) ? "ti" : NULL);
    dao_resolve_records_dir(pstOpt->pcRoot, &stCfg, pcFl, &stRec);
  }
  if ((DAO_ERR_OK != dao_records_store_init(stRec.pcData, NULL, &stSt)) || (DAO_ERR_OK != dao_records_load(&stSt, &stEvs, &stRep, pstErr)) || (DAO_ERR_OK != dao_state_fold(&stEvs, &stState))) goto done;
  pstT = dao_state_find_task(&stState, pstOpt->pcTaskId);
  if (NULL == pstT) { (void)dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "task not found: %s", pstOpt->pcTaskId); goto done; }
  for (size_t uI = 0u; uI < pstT->stBackfill.stGateEvidence.uLen; uI++) (void)dao_kv_set(&stEv, pstT->stBackfill.stGateEvidence.pstItems[uI].pcKey, pstT->stBackfill.stGateEvidence.pstItems[uI].pcVal);
  for (size_t uI = 0u; uI < pstT->stBackfill.stGateWaive.uLen; uI++) (void)dao_kv_set(&stWv, pstT->stBackfill.stGateWaive.pstItems[uI].pcKey, pstT->stBackfill.stGateWaive.pstItems[uI].pcVal);
  if (NULL != pstOpt->pstArgs) { dao_gate_extract_kv(pstOpt->pstArgs, &stEv, &stWv); dao_arg_list(pstOpt->pstArgs, "outputs", &stOuts); }
  dao__pf_check_steps(&stCfg, &stLib, pstT, pstOpt, &stEv, &stWv, &stMG, &stMC, &bGui, &bStr, &bSWv);
  if (DM_TRUE == pstT->bHasBackfill) bFull = (((NULL != pstT->stBackfill.pcAchieved) && (0 == strcmp(pstT->stBackfill.pcAchieved, "\xe8\xbe\xbe\xe5\x88\xb0"))) || (pstT->stBackfill.u8Effect >= 5u)) ? DM_TRUE : DM_FALSE;
  else if ((DM_FALSE == pstOpt->bQuick) && (NULL != pstOpt->pstArgs)) { const char *pcA = dao_arg_opt_str(pstOpt->pstArgs, "achieved"); if ((NULL != pcA) && (0 != strcmp(pcA, "\xe8\xbe\xbe\xe5\x88\xb0"))) bFull = DM_FALSE; }
  bTier = dao__pf_tier_ok(pstT, pstOpt->pcTier, pstOpt->pcDoubles, bGui, bStr, bFull);
  for (size_t uI = 0u; uI < stOuts.uLen; uI++) {
    const char *pcP = pstOpt->pcWorkCwd, *pcB = ((NULL != pcP) && ('\0' != pcP[0])) ? pcP : pstOpt->pcRoot, *pcO = stOuts.ppcItems[uI];
    dao_sb_st stP; dao_sb_init(&stP);
    if (('/' == pcO[0]) || ('\\' == pcO[0]) || (('\0' != pcO[0]) && (':' == pcO[1]))) (void)dao_sb_append(&stP, pcO); else (void)dao_plat_path_join(&stP, pcB, pcO);
    if (DM_FALSE == dao_plat_path_exists(stP.pcData)) (void)dao_sv_push(&stMO, pcO);
    dao_sb_free(&stP);
  }
  bNeg = dao__pf_missing_neg(pstT, pstOpt->pcNegProof, &stEv);
  bRdy = ((0u == stMG.uLen) && (DM_TRUE == bTier) && (0u == stMC.uLen) && (0u == stMO.uLen) && (DM_FALSE == bNeg)) ? DM_TRUE : DM_FALSE;
  {
  const char *pcH = (DM_TRUE == bRdy) ? "Ready for dao finish"
      : ((DM_TRUE == bSWv) ? "Strict gate cannot be waived unilaterally; provide real evidence.<gate> or director/user waive_approval.<gate>"
      : ((stMG.uLen > 0u) ? "Provide missing evidence.<gate> and >=1 negative test (--neg-proof)"
      : ((DM_FALSE == bTier) ? ((DM_TRUE == bStr) ? "Strict gate task requires tier=L3/L3-live + doubles=none for full/quick finish (or downgrade achieved=\xe9\x83\xa8\xe5\x88\x86, effect<=4)" : "Fix tier/doubles mismatch (no L1 on S5/U4 or L3 with mock)")
      : ((stMC.uLen > 0u) ? "Pass checklist={card:[1..N]} or quick=true before dao finish"
      : ((stMO.uLen > 0u) ? "Ensure every outputs[] file exists on disk before dao finish" : "Run >=1 negative/bad-input self-test (--neg-proof or evidence.*)")))));
    dao__pf_emit_budget(pstT, bRdy, bTier, bNeg, &stMG, &stMC, &stMO, pcH, pstOutJson);
    {
      bool_t bColTrig = DM_FALSE;
      dao_json_st *pstCol = dao__col_build(&stState, dao_plat_now_ms(), DM_TRUE, &bColTrig);
      if ((NULL != pstCol) && (DM_TRUE == bColTrig) && (pstOutJson->uLen > 0u) &&
          ('}' == pstOutJson->pcData[pstOutJson->uLen - 1u]))
      {
        dao_sb_st stCB;
        dao_sb_init(&stCB);
        if ((DAO_ERR_OK == dao_json_serialize(pstCol, DM_FALSE, &stCB)) && (NULL != stCB.pcData))
        {
          pstOutJson->pcData[--pstOutJson->uLen] = '\0';
          (void)dao_sb_appendf(pstOutJson, ",\"gate_collisions\":%s}", stCB.pcData);
        }
        dao_sb_free(&stCB);
      }
      dao_json_free(pstCol);
    }
  }
  *pbReady = bRdy;
done:
  dao_sv_free(&stOuts); dao_sv_free(&stMO); dao_sv_free(&stMC); dao_sv_free(&stMG);
  dao_kv_free(&stWv); dao_kv_free(&stEv); dao_state_free(&stState); dao_load_report_free(&stRep);
  dao_event_list_free(&stEvs); dao_records_store_free(&stSt); dao_sb_free(&stRec); dao_lib_free(&stLib); dao_config_free(&stCfg);
  return pstErr->eCode;
}
/* DAO-189 Thin CLI Runners (called by main.c) */
static int dao__cli_tpl_cb(dm_in const char *pcN, dm_in int iType, dm_io void *pvU) {
  if ((DAO_DIRENT_DIR == iType) && (NULL != pcN) && ('.' != pcN[0])) (void)dao_sv_push((dao_sv_st *)pvU, pcN);
  return 0;
}
static void dao__cli_scan_templates(dm_in const char *pcDefRoot, dm_in const dao_prose_opt_st *pstO, dm_io dao_prose_report_st *pstRep) {
  dao_sb_st stR, stY; dao_sv_st stF, stFl; dao_error_st stE;
  dao_sb_init(&stR); dao_sb_init(&stY); dao_sv_init(&stF); dao_sv_init(&stFl); dao_err_clear(&stE);
  if ((NULL != pcDefRoot) && ('\0' != pcDefRoot[0])) (void)dao_sb_append(&stR, pcDefRoot); else (void)dao_find_repo_root(NULL, &stR);
  (void)dao_sv_push(&stF, "ti/skill/dao/agents_inject_template.md"); (void)dao_sv_push(&stF, "ti/skill/dao/SKILL.md");
  (void)dao_plat_path_join(&stY, stR.pcData, "yong"); (void)dao_plat_scandir(stY.pcData, dao__cli_tpl_cb, &stFl);
  for (size_t uI = 0u; uI < stFl.uLen; uI++) {
    dao_sb_st stRel; dao_sb_init(&stRel); (void)dao_sb_appendf(&stRel, "yong/%s/skill/%s/SKILL.md", stFl.ppcItems[uI], stFl.ppcItems[uI]);
    (void)dao_sv_push(&stF, stRel.pcData); dao_sb_free(&stRel);
  }
  for (size_t uI = 0u; uI < stF.uLen; uI++) {
    dao_sb_st stP; char *pcRaw = NULL; size_t uRL = 0u; dao_sb_init(&stP); (void)dao_plat_path_join(&stP, stR.pcData, stF.ppcItems[uI]);
    if ((DM_TRUE == dao_plat_path_is_file(stP.pcData)) && (DM_OK == dm_fs_read_file(stP.pcData, 1048576u, &pcRaw, &uRL)) && (NULL != pcRaw)) {
      dao_prose_report_st stSub;
      if (DAO_ERR_OK == dao_prose_gate_scan(pcRaw, uRL, pstO, &stSub, &stE)) {
        for (size_t uK = 0u; uK < stSub.uLen; uK++)
          dao__pr_push(pstRep, stSub.pstItems[uK].acRuleId, (0 == strcmp(stSub.pstItems[uK].acSeverity, "ERROR")) ? DM_TRUE : DM_FALSE,
                       stSub.pstItems[uK].uLine, stSub.pstItems[uK].acToken, stSub.pstItems[uK].acFixHint);
        dao_prose_report_free(&stSub);
      }
      dm_free(pcRaw);
    }
    dao_sb_free(&stP);
  }
  dao_sv_free(&stFl); dao_sv_free(&stF); dao_sb_free(&stY); dao_sb_free(&stR);
}
int dao_lock_cli_check_prose(dm_in const char *pcDefRoot, dm_in bool_t bJson, dm_in int iArgc, dm_in char **ppcArgv) {
  dao_prose_opt_st stO; dao_prose_report_st stR; dao_error_st stE; dao_sb_st stB;
  const char *pcFile = NULL, *pcText = NULL; bool_t bStdin = DM_FALSE, bTpls = DM_FALSE; int iExit = 0;
  memset(&stO, 0, sizeof(stO)); memset(&stR, 0, sizeof(stR)); dao_sb_init(&stB); dao_err_clear(&stE);
  for (int i = 0; i < iArgc; i++) {
    const char *pcA = ppcArgv[i];
    if ((0 == strcmp(pcA, "--file")) && (i + 1 < iArgc)) pcFile = ppcArgv[++i];
    else if ((0 == strcmp(pcA, "--text")) && (i + 1 < iArgc)) pcText = ppcArgv[++i];
    else if (0 == strcmp(pcA, "--stdin")) bStdin = DM_TRUE;
    else if (0 == strcmp(pcA, "--templates")) { bTpls = DM_TRUE; stO.eMode = DAO_PROSE_MODE_TEMPLATE; }
    else if ((0 == strcmp(pcA, "--mode")) && (i + 1 < iArgc)) stO.eMode = (0 == strcmp(ppcArgv[++i], "template")) ? DAO_PROSE_MODE_TEMPLATE : DAO_PROSE_MODE_REPORT;
    else if (0 == strcmp(pcA, "--release-context")) stO.bReleaseContext = DM_TRUE;
    else if (0 == strcmp(pcA, "--strict")) stO.bStrict = DM_TRUE;
    else if ((0 == strcmp(pcA, "--dict")) && (i + 1 < iArgc)) stO.pcDictPath = ppcArgv[++i];
    else if (0 == strcmp(pcA, "--json")) bJson = DM_TRUE;
  }
  if (DM_TRUE == bTpls) dao__cli_scan_templates(pcDefRoot, &stO, &stR);
  else {
    if (NULL != pcText) (void)dao_sb_append(&stB, pcText);
    else if (NULL != pcFile) {
      char *pcRaw = NULL; size_t uRL = 0u;
      if ((DM_OK != dm_fs_read_file(pcFile, 2097152u, &pcRaw, &uRL)) || (NULL == pcRaw)) { fprintf(stderr, "error: read %s\n", pcFile); dao_sb_free(&stB); return 2; }
      (void)dao_sb_append_n(&stB, pcRaw, uRL); dm_free(pcRaw);
    } else if (DM_TRUE == bStdin) {
      char acC[1024]; size_t uN = 0u; while ((uN = fread(acC, 1u, sizeof(acC), stdin)) > 0u) (void)dao_sb_append_n(&stB, acC, uN);
    } else { fprintf(stderr, "usage: dao check-prose [--file|--text|--stdin|--templates]\n"); dao_sb_free(&stB); return 2; }
    (void)dao_prose_gate_scan((NULL != stB.pcData) ? stB.pcData : "", stB.uLen, &stO, &stR, &stE);
  }
  iExit = ((stR.uErrors > 0u) || ((DM_TRUE == stO.bStrict) && (stR.uWarns > 0u))) ? 1 : 0;
  if (DM_TRUE == bJson) {
    dao_json_st *pstJ = dao_json_new_obj(), *pstArr = dao_json_new_arr(); dao_sb_st stJO; dao_sb_init(&stJO);
    dao_jset_bool(pstJ, "ok", (0 == iExit) ? DM_TRUE : DM_FALSE); dao_jset_bool(pstJ, "skipped_bot_wire", stR.bSkippedBotWire);
    dao_jset_int(pstJ, "errors", (int64)stR.uErrors); dao_jset_int(pstJ, "warns", (int64)stR.uWarns);
    for (size_t uI = 0u; uI < stR.uLen; uI++) {
      dao_json_st *pstIt = dao_json_new_obj();
      dao_jset_str(pstIt, "error_code", stR.pstItems[uI].acErrorCode); dao_jset_str(pstIt, "rule_id", stR.pstItems[uI].acRuleId);
      dao_jset_str(pstIt, "severity", stR.pstItems[uI].acSeverity); dao_jset_int(pstIt, "line", (int64)stR.pstItems[uI].uLine);
      dao_jset_str(pstIt, "token", stR.pstItems[uI].acToken); dao_jset_str(pstIt, "fix_hint", stR.pstItems[uI].acFixHint);
      (void)dao_json_arr_push(pstArr, pstIt);
    }
    (void)dao_json_obj_set(pstJ, "findings", pstArr); (void)dao_json_serialize(pstJ, DM_FALSE, &stJO);
    puts((NULL != stJO.pcData) ? stJO.pcData : "{}"); dao_json_free(pstJ); dao_sb_free(&stJO);
  } else if (0 == iExit) printf("OK errors=0 warns=%zu%s\n", stR.uWarns, (DM_TRUE == stR.bSkippedBotWire) ? " (skipped_bot_wire)" : "");
  else for (size_t uI = 0u; uI < stR.uLen; uI++) fprintf(stderr, "%s %s [%s] L%zu token=%s\nfix: %s\n", stR.pstItems[uI].acErrorCode, stR.pstItems[uI].acRuleId, stR.pstItems[uI].acSeverity, stR.pstItems[uI].uLine, stR.pstItems[uI].acToken, stR.pstItems[uI].acFixHint);
  dao_prose_report_free(&stR); dao_sb_free(&stB); return iExit;
}
int dao_lock_cli_preflight(dm_in const char *pcRoot, dm_in const char *pcFlow, dm_in bool_t bJson, dm_in int iArgc, dm_in char **ppcArgv) {
  dao_preflight_opt_st stO; dao_json_st *pstA = dao_json_new_obj(); dao_sb_st stOut; dao_error_st stE; bool_t bRdy = DM_FALSE;
  (void)bJson; memset(&stO, 0, sizeof(stO)); stO.pcRoot = pcRoot; stO.pcFlow = pcFlow; stO.pstArgs = pstA; dao_sb_init(&stOut);
  for (int i = 0; i < iArgc; i++) {
    const char *pcA = ppcArgv[i];
    if ((0 == strcmp(pcA, "--cards")) && (i + 1 < iArgc)) stO.pcCardsCsv = ppcArgv[++i];
    else if ((0 == strcmp(pcA, "--neg-proof")) && (i + 1 < iArgc)) stO.pcNegProof = ppcArgv[++i];
    else if ((0 == strcmp(pcA, "--work-cwd")) && (i + 1 < iArgc)) stO.pcWorkCwd = ppcArgv[++i];
    else if (((0 == strcmp(pcA, "--task")) && (i + 1 < iArgc)) || (0 == strncmp(pcA, "task=", 5u))) stO.pcTaskId = ('-' == pcA[0]) ? ppcArgv[++i] : (pcA + 5u);
    else if (((0 == strcmp(pcA, "--tier")) && (i + 1 < iArgc)) || (0 == strncmp(pcA, "tier=", 5u))) stO.pcTier = ('-' == pcA[0]) ? ppcArgv[++i] : (pcA + 5u);
    else if (((0 == strcmp(pcA, "--doubles")) && (i + 1 < iArgc)) || (0 == strncmp(pcA, "doubles=", 8u))) stO.pcDoubles = ('-' == pcA[0]) ? ppcArgv[++i] : (pcA + 8u);
    else if ((0 == strcmp(pcA, "--quick")) || (0 == strncmp(pcA, "quick=", 6u))) stO.bQuick = (('-' == pcA[0]) || (0 == strcmp(pcA + 6u, "true"))) ? DM_TRUE : DM_FALSE;
    else if (0 == strncmp(pcA, "achieved=", 9u)) dao_jset_str(pstA, "achieved", pcA + 9u);
    else if (0 == strncmp(pcA, "outputs=", 8u)) { dao_json_st *p = NULL; dao_err_clear(&stE); if ((DAO_ERR_OK == dao_json_parse(pcA + 8u, &p, &stE)) && (NULL != p)) (void)dao_json_obj_set(pstA, "outputs", p); else dao_jset_str(pstA, "outputs", pcA + 8u); }
    else if (0 == strncmp(pcA, "checklist=", 10u)) { dao_json_st *p = NULL; dao_err_clear(&stE); if ((DAO_ERR_OK == dao_json_parse(pcA + 10u, &p, &stE)) && (NULL != p)) (void)dao_json_obj_set(pstA, "checklist", p); }
    else if ((0 == strncmp(pcA, "evidence.", 9u)) || (0 == strncmp(pcA, "gate_evidence.", 14u)) || (0 == strncmp(pcA, "waive.", 6u))) {
      const char *pcEq = strchr(pcA, '=');
      if (NULL != pcEq) { dao_sb_st stK; dao_sb_init(&stK); (void)dao_sb_append_n(&stK, pcA, (size_t)(pcEq - pcA)); dao_jset_str(pstA, stK.pcData, pcEq + 1); dao_sb_free(&stK); }
    }
  }
  dao_err_clear(&stE);
  if (DAO_ERR_OK != dao_preflight_eval(&stO, &stOut, &bRdy, &stE)) { fprintf(stderr, "error: %s\n", stE.acMessage); dao_sb_free(&stOut); dao_json_free(pstA); return 2; }
  puts((NULL != stOut.pcData) ? stOut.pcData : "{}"); dao_sb_free(&stOut); dao_json_free(pstA);
  return (DM_TRUE == bRdy) ? 0 : 1;
}

/* ==========================================================================
 * DAO-190: Upfront Indirect-Prompt-Injection (<=500B) & Gate-Collision Alerts
 * ========================================================================== */

static bool_t dao__upf_is_readonly(dm_in const dao_call_ctx_st *pstC, dm_in const char *pcStage,
                                   dm_in const char *pcWorkClass) {
  if ((NULL != pcWorkClass) && (0 == strcmp(pcWorkClass, "readonly"))) return DM_TRUE;
  if ((NULL != pstC) && (NULL != pstC->pstActor) && (NULL != pcStage) &&
      ((0 == strcmp(pcStage, "U0")) || (0 == strcmp(pcStage, "U1")) ||
       (0 == strcmp(pcStage, "L2a")) || (0 == strcmp(pcStage, "U4")))) {
    const char *pcN = (NULL != pstC->pstActor->pcName) ? pstC->pstActor->pcName : "";
    if ((DAO_ROLE_QC == pstC->pstActor->eRole) || (NULL != strstr(pcN, "\xe8\xb4\xa8\xe6\xa3\x80")) ||
        (NULL != strstr(pcN, "\xe5\xae\xa1\xe6\xa0\xb8")) || (NULL != strstr(pcN, "\xe8\xae\xbe\xe8\xae\xa1")))
      return DM_TRUE;
  }
  return DM_FALSE;
}
static dao_json_st *dao__upf_make_obj(dm_in const dao_sv_st *pstRG, dm_in const dao_sv_st *pstSG,
                                      dm_in const dao_sv_st *pstCkC, dm_in const size_t *puCkN,
                                      dm_in size_t uCkL, dm_in bool_t bQuickElig,
                                      dm_in const char *pcTR, dm_in const char *pcRem,
                                      dm_in bool_t bStrCk, dm_in size_t uLim)
{
  dao_json_st *pstH = dao_json_new_obj();
  dao_json_st *pstA1 = dao_json_new_arr();
  dao_json_st *pstA2 = dao_json_new_arr();
  dao_json_st *pstA3 = dao_json_new_arr();
  size_t uRL = (pstRG->uLen < uLim) ? pstRG->uLen : uLim;
  size_t uSLCap = (uLim < 4u) ? uLim : 4u;
  size_t uSL = (pstSG->uLen < uSLCap) ? pstSG->uLen : uSLCap;
  size_t uCL = (uCkL < uLim) ? uCkL : uLim;
  for (size_t uI = 0u; uI < uRL; uI++)
  {
    (void)dao_json_arr_push(pstA1, dao_json_new_str(pstRG->ppcItems[uI]));
  }
  if (pstRG->uLen > uRL)
  {
    char acM[32];
    (void)snprintf(acM, sizeof(acM), "+%zu more", pstRG->uLen - uRL);
    (void)dao_json_arr_push(pstA1, dao_json_new_str(acM));
  }
  for (size_t uI = 0u; uI < uSL; uI++)
  {
    (void)dao_json_arr_push(pstA2, dao_json_new_str(pstSG->ppcItems[uI]));
  }
  if (pstSG->uLen > uSL)
  {
    char acM[32];
    (void)snprintf(acM, sizeof(acM), "+%zu more", pstSG->uLen - uSL);
    (void)dao_json_arr_push(pstA2, dao_json_new_str(acM));
  }
  for (size_t uI = 0u; uI < uCL; uI++)
  {
    if (DM_FALSE == bStrCk)
    {
      dao_json_st *pstE = dao_json_new_obj();
      dao_jset_str(pstE, "card", pstCkC->ppcItems[uI]);
      dao_jset_int(pstE, "items", (int64)puCkN[uI]);
      (void)dao_json_arr_push(pstA3, pstE);
    }
    else
    {
      char acS[96];
      (void)snprintf(acS, sizeof(acS), "%s:%zu", pstCkC->ppcItems[uI], puCkN[uI]);
      (void)dao_json_arr_push(pstA3, dao_json_new_str(acS));
    }
  }
  if (uCkL > uCL)
  {
    char acM[32];
    (void)snprintf(acM, sizeof(acM), "+%zu more", uCkL - uCL);
    (void)dao_json_arr_push(pstA3, dao_json_new_str(acM));
  }
  (void)dao_json_obj_set(pstH, "required_gates", pstA1);
  (void)dao_json_obj_set(pstH, "strict_gates", pstA2);
  (void)dao_json_obj_set(pstH, "required_checklists", pstA3);
  dao_jset_bool(pstH, "quick_eligible", bQuickElig);
  dao_jset_str(pstH, "tier_rule", pcTR);
  dao_jset_str(pstH, "dev_convergence_reminder", pcRem);
  return pstH;
}
static dao_json_st *dao__upf_build_capped(dm_in const dao_call_ctx_st *pstC,
                                          dm_in dao_task_kind_et eKind,
                                          dm_in const dao_sv_st *pstChain,
                                          dm_in const char *pcStage,
                                          dm_in const char *pcWorkClass)
{
  dao_sv_st stRG;
  dao_sv_st stSG;
  dao_sv_st stCkC;
  size_t auCkN[32];
  size_t uCkL = 0u;
  bool_t bHasChain = ((NULL != pstChain) && (pstChain->uLen > 0u)) ? DM_TRUE : DM_FALSE;
  bool_t bQuick = (DAO_TASK_FIXED == eKind) ? DM_TRUE : DM_FALSE;
  bool_t bRO = dao__upf_is_readonly(pstC, pcStage, pcWorkClass);
  dao_json_st *pstBest = NULL;
  dao_sb_st stBuf;
  dao_sv_init(&stRG);
  dao_sv_init(&stSG);
  dao_sv_init(&stCkC);
  dao_sb_init(&stBuf);
  if ((NULL != pstC) && (NULL != pstC->pstLib) && (NULL != pstChain))
  {
    for (size_t uI = 0u; uI < pstChain->uLen; uI++)
    {
      const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, pstChain->ppcItems[uI]);
      if (NULL == pstCard)
      {
        continue;
      }
      for (size_t uG = 0u; uG < pstCard->stGates.uLen; uG++)
      {
        const char *pcG = pstCard->stGates.ppcItems[uG];
        if ((NULL == pcG) || ('\0' == pcG[0]))
        {
          continue;
        }
        if (DM_FALSE == dao_sv_contains(&stRG, pcG))
        {
          (void)dao_sv_push(&stRG, pcG);
        }
        if ((NULL != pstC->pstCfg) &&
            (DM_TRUE == dao_sv_contains(&pstC->pstCfg->stGate.stStrictNoWaive, pcG)) &&
            (DM_FALSE == dao_sv_contains(&stSG, pcG)))
        {
          (void)dao_sv_push(&stSG, pcG);
        }
      }
      if ((DAO_MODE_FIXED == pstCard->eMode) && (uCkL < 32u) &&
          (DM_FALSE == dao_sv_contains(&stCkC, pstCard->pcId)))
      {
        size_t uReal = dao_sess_card_real_items(pstCard);
        if (uReal > 0u)
        {
          (void)dao_sv_push(&stCkC, pstCard->pcId);
          auCkN[uCkL++] = uReal;
        }
      }
    }
  }
  {
    const char *pcTR0 = (stSG.uLen > 0u)
        ? "strict gate: --quick/achieved=\xe8\xbe\xbe\xe5\x88\xb0 requires tier=L3|L3-live + doubles=none; L1/L2 dev pass achieved=\xe9\x83\xa8\xe5\x88\x86 effect<=4"
        : ((DM_TRUE == bHasChain)
               ? "no strict gate: declare real tier (L1/L2/L3) + doubles (none/mock/loopback); --quick ok for fixed task"
               : "run select-chain (or dao preflight --cards) next to lock required_gates, strict_gates, and tier_rule");
    const char *pcRem0 = (DM_TRUE == bRO)
        ? "Read-only audit: verify file:line & negative/edge cases directly, 0 repo edits, run dao preflight before finish"
        : "Self-converge before finish: >=1 neg_proof bad-input test, 1:1 field parity, UI overlap check if UI touched, run dao preflight";
    const char *pcTR2 = (stSG.uLen > 0u)
        ? "strict: \xe8\xbe\xbe\xe5\x88\xb0=>L3/L3-live+none; L1/L2=>\xe9\x83\xa8\xe5\x88\x86+eff<=4"
        : ((DM_TRUE == bHasChain)
               ? "no strict gate: real tier+doubles; --quick ok fixed"
               : "run select-chain or preflight --cards next");
    const char *pcRem2 = (DM_TRUE == bRO)
        ? "Read-only audit: verify file:line & edge cases, 0 edits, run dao preflight"
        : "Self-converge: neg_proof + 1:1 parity + UI overlap + dao preflight";
    static const size_t s_auLim[] = {999u, 999u, 999u, 4u, 2u, 1u, 0u};
    for (size_t uP = 0u; uP < 7u; uP++)
    {
      bool_t bStrCk = (uP >= 1u) ? DM_TRUE : DM_FALSE;
      const char *pcTR = (uP >= 2u) ? pcTR2 : pcTR0;
      const char *pcRem = (uP >= 2u) ? pcRem2 : pcRem0;
      dao_json_st *pstCand = dao__upf_make_obj(&stRG, &stSG, &stCkC, auCkN, uCkL, bQuick,
                                               pcTR, pcRem, bStrCk, s_auLim[uP]);
      dao_sb_clear(&stBuf);
      (void)dao_json_serialize(pstCand, DM_FALSE, &stBuf);
      dao_json_free(pstBest);
      pstBest = pstCand;
      if (stBuf.uLen <= DAO_UPFRONT_MAX_BYTES)
      {
        break;
      }
    }
  }
  dao_sb_free(&stBuf);
  dao_sv_free(&stCkC);
  dao_sv_free(&stSG);
  dao_sv_free(&stRG);
  return pstBest;
}
void dao_upfront_attach_start_hint(dm_in const dao_call_ctx_st *pstC, dm_in dao_task_kind_et eKind,
                                   dm_in const dao_task_st *pstReuseFrom, dm_in const char *pcStage,
                                   dm_in const char *pcWorkClass, dm_io dao_json_st *pstOut)
{
  dao_sv_st stCh;
  dao_json_st *pstHint = NULL;
  if ((NULL == pstC) || (NULL == pstOut))
  {
    return;
  }
  dao_sv_init(&stCh);
  if (NULL != pstReuseFrom)
  {
    size_t uN = pstReuseFrom->uStepsLen + pstReuseFrom->uSideLen;
    for (size_t uI = 0u; uI < uN; uI++)
    {
      const dao_step_st *pstS = (uI < pstReuseFrom->uStepsLen)
          ? &pstReuseFrom->pstSteps[uI]
          : &pstReuseFrom->pstSide[uI - pstReuseFrom->uStepsLen];
      if ((DAO_STEP_SELECTED == pstS->eHow) && (NULL != pstS->pcCard) &&
          (DM_FALSE == dao_sv_contains(&stCh, pstS->pcCard)))
      {
        (void)dao_sv_push(&stCh, pstS->pcCard);
      }
    }
  }
  pstHint = dao__upf_build_capped(pstC, eKind, &stCh, pcStage, pcWorkClass);
  if (NULL != pstHint)
  {
    (void)dao_json_obj_set(pstOut, "upfront_self_check", pstHint);
  }
  dao_sv_free(&stCh);
}
void dao_upfront_attach_select_hint(dm_in const dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT,
                                    dm_in const dao_sv_st *pstSelected, dm_io dao_json_st *pstOut)
{
  dao_sv_st stCh;
  dao_json_st *pstHint = NULL;
  if ((NULL == pstC) || (NULL == pstT) || (NULL == pstOut))
  {
    return;
  }
  dao_sv_init(&stCh);
  {
    size_t uN = pstT->uStepsLen + pstT->uSideLen;
    for (size_t uI = 0u; uI < uN; uI++)
    {
      const dao_step_st *pstS = (uI < pstT->uStepsLen)
          ? &pstT->pstSteps[uI]
          : &pstT->pstSide[uI - pstT->uStepsLen];
      if ((DAO_STEP_SELECTED == pstS->eHow) && (NULL != pstS->pcCard) &&
          (DM_FALSE == dao_sv_contains(&stCh, pstS->pcCard)))
      {
        (void)dao_sv_push(&stCh, pstS->pcCard);
      }
    }
  }
  if (NULL != pstSelected)
  {
    for (size_t uI = 0u; uI < pstSelected->uLen; uI++)
    {
      if (DM_FALSE == dao_sv_contains(&stCh, pstSelected->ppcItems[uI]))
      {
        (void)dao_sv_push(&stCh, pstSelected->ppcItems[uI]);
      }
    }
  }
  pstHint = dao__upf_build_capped(pstC, pstT->eKind, &stCh, pstT->pcStage, pstT->pcWorkClass);
  if (NULL != pstHint)
  {
    (void)dao_json_obj_set(pstOut, "upfront_self_check", pstHint);
  }
  dao_sv_free(&stCh);
}
static const char *dao__refusal_bucket_code(dm_in const dao_refusal_st *pstR)
{
  const char *pcC = (NULL != pstR->pcCode) ? pstR->pcCode : "";
  const char *pcM = (NULL != pstR->pcMessage) ? pstR->pcMessage : "";
  const char *pcTl = (NULL != pstR->pcTool) ? pstR->pcTool : "";
  if ((NULL != strstr(pcC, "GATE_EVIDENCE_MISSING")) ||
      (NULL != strstr(pcM, "GATE_EVIDENCE_MISSING")) || (NULL != strstr(pcM, "evidence.")))
  {
    return "GATE_EVIDENCE_MISSING";
  }
  if ((NULL != strstr(pcC, "FINISH_TIER_MISMATCH")) ||
      (NULL != strstr(pcM, "FINISH_TIER_MISMATCH")))
  {
    return "FINISH_TIER_MISMATCH";
  }
  if ((NULL != strstr(pcC, "CHECKLIST")) || (NULL != strstr(pcM, "checklist")) ||
      (NULL != strstr(pcM, "\xe6\xb8\x85\xe5\x8d\x95")))
  {
    return "CHECKLIST_MISSING";
  }
  if ((NULL != strstr(pcC, "OUTPUT")) || (NULL != strstr(pcM, "output")) ||
      (NULL != strstr(pcM, "\xe4\xba\xa7\xe7\x89\xa9")) || (NULL != strstr(pcM, "does not exist")))
  {
    return "OUTPUT_MISSING";
  }
  if ((0 == strcmp(pcTl, "select_chain")) || (0 == strcmp(pcTl, "select-chain")) ||
      (NULL != strstr(pcM, "\xe7\x88\xb6")) || (NULL != strstr(pcM, "parent")) ||
      (NULL != strstr(pcM, "\xe9\x93\xbe\xe8\xb7\xaf")))
  {
    return "SELECT_CHAIN_PARENT";
  }
  if ((NULL != strstr(pcC, "A-5")) || (NULL != strstr(pcM, "A-5")) ||
      (NULL != strstr(pcM, "\xe8\x87\xaa\xe5\xae\xa1")) || (NULL != strstr(pcM, "same actor")))
  {
    return "A5_SELF_REVIEW";
  }
  return ('\0' != pcC[0]) ? pcC : "OTHER";
}
static const char *dao__col_fix_hint(dm_in const char *pcCode)
{
  if (0 == strcmp(pcCode, "GATE_EVIDENCE_MISSING"))
  {
    return "Gate is sound; inspect upfront_self_check.required_gates at select-chain and run dao preflight before finish";
  }
  if (0 == strcmp(pcCode, "FINISH_TIER_MISMATCH"))
  {
    return "Gate is sound; follow upfront_self_check.tier_rule (do not pass --quick with L1/L2 on strict-gate tasks)";
  }
  if (0 == strcmp(pcCode, "CHECKLIST_MISSING"))
  {
    return "Gate is sound; tick required_checklists from upfront_self_check or run dao preflight before finish";
  }
  if (0 == strcmp(pcCode, "OUTPUT_MISSING"))
  {
    return "Gate is sound; verify every outputs[] path exists on disk via dao preflight before finish";
  }
  if (0 == strcmp(pcCode, "SELECT_CHAIN_PARENT"))
  {
    return "Gate is sound; run dao preflight --cards <csv> to close missing parent cards before select-chain";
  }
  if (0 == strcmp(pcCode, "A5_SELF_REVIEW"))
  {
    return "Gate is sound; dispatch an independent read-only QA actor for dao review (never self-review)";
  }
  return "Gate is sound; diagnose upstream prompt/dispatch/self-check convergence and run dao preflight (NEVER loosen gate)";
}
static dao_json_st *dao__col_build(dm_in const dao_state_st *pstState, dm_in int64 i64Now,
                                   dm_in bool_t bCompact, dm_out bool_t *pbTrig)
{
  struct
  {
    char acCode[64];
    size_t uCnt;
  } astB[32];
  size_t uBLen = 0u;
  size_t uTot = 0u;
  int64 i64Cut = (i64Now > DAO_COLLISION_WINDOW_MS) ? (i64Now - DAO_COLLISION_WINDOW_MS) : 0;
  dao_json_st *pstObj = dao_json_new_obj();
  dao_json_st *pstHs = dao_json_new_arr();
  *pbTrig = DM_FALSE;
  if ((NULL != pstState) && (NULL != pstState->pstRefusals))
  {
    for (size_t uI = 0u; uI < pstState->uRefusalsLen; uI++)
    {
      const dao_refusal_st *pstR = &pstState->pstRefusals[uI];
      const char *pcB = NULL;
      size_t uF = 0u;
      if ((0 != pstR->i64At) && (pstR->i64At < i64Cut))
      {
        continue;
      }
      uTot++;
      pcB = dao__refusal_bucket_code(pstR);
      uF = uBLen;
      for (size_t uJ = 0u; uJ < uBLen; uJ++)
      {
        if (0 == strcmp(astB[uJ].acCode, pcB))
        {
          uF = uJ;
          break;
        }
      }
      if (uF < uBLen)
      {
        astB[uF].uCnt++;
      }
      else if (uBLen < 32u)
      {
        (void)snprintf(astB[uBLen].acCode, sizeof(astB[uBLen].acCode), "%s", pcB);
        astB[uBLen++].uCnt = 1u;
      }
    }
  }
  for (size_t uI = 0u; uI < uBLen; uI++)
  {
    for (size_t uJ = uI + 1u; uJ < uBLen; uJ++)
    {
      if ((astB[uJ].uCnt > astB[uI].uCnt) ||
          ((astB[uJ].uCnt == astB[uI].uCnt) && (strcmp(astB[uJ].acCode, astB[uI].acCode) < 0)))
      {
        char acTmp[64];
        size_t uTmp = astB[uI].uCnt;
        memcpy(acTmp, astB[uI].acCode, sizeof(acTmp));
        memcpy(astB[uI].acCode, astB[uJ].acCode, sizeof(acTmp));
        memcpy(astB[uJ].acCode, acTmp, sizeof(acTmp));
        astB[uI].uCnt = astB[uJ].uCnt;
        astB[uJ].uCnt = uTmp;
      }
    }
  }
  *pbTrig = ((uBLen > 0u) && (astB[0].uCnt >= DAO_COLLISION_ALERT_THRESHOLD)) ? DM_TRUE : DM_FALSE;
  dao_jset_int(pstObj, "threshold", (int64)DAO_COLLISION_ALERT_THRESHOLD);
  dao_jset_int(pstObj, "window_hours", 168);
  dao_jset_bool(pstObj, "triggered", *pbTrig);
  if (DM_TRUE == *pbTrig)
  {
    size_t uShow = (DM_TRUE == bCompact) ? 1u : 5u;
    dao_jset_str(pstObj, "alert", "UPSTREAM_CONVERGENCE_ALERT");
    dao_jset_str(pstObj, "policy",
                 "judge_gate_soundness_first; if_sound_fix_upstream_prompt_dispatch_selfcheck_NEVER_loosen_gate");
    for (size_t uI = 0u; (uI < uBLen) && (uI < uShow); uI++)
    {
      dao_json_st *pstIt = dao_json_new_obj();
      dao_jset_str(pstIt, "code", astB[uI].acCode);
      dao_jset_int(pstIt, "count", (int64)astB[uI].uCnt);
      dao_jset_str(pstIt, "fix_hint", dao__col_fix_hint(astB[uI].acCode));
      (void)dao_json_arr_push(pstHs, pstIt);
    }
  }
  dao_jset_int(pstObj, "total_refusals_in_window", (int64)uTot);
  (void)dao_json_obj_set(pstObj, "hotspots", pstHs);
  return pstObj;
}
void dao_upfront_attach_collision_alerts(dm_in const dao_call_ctx_st *pstC,
                                         dm_io dao_json_st *pstAlertsArrOrNull,
                                         dm_io dao_json_st *pstOut)
{
  bool_t bTrig = DM_FALSE;
  dao_json_st *pstCol = NULL;
  if ((NULL == pstC) || (NULL == pstOut))
  {
    return;
  }
  pstCol = dao__col_build(pstC->pstState, dao_cctx_now(pstC), DM_FALSE, &bTrig);
  if (NULL == pstCol)
  {
    return;
  }
  if ((DM_TRUE == bTrig) && (NULL != pstAlertsArrOrNull))
  {
    (void)dao_json_arr_push(pstAlertsArrOrNull, dao_json_new_str("UPSTREAM_CONVERGENCE_ALERT"));
  }
  (void)dao_json_obj_set(pstOut, "gate_collisions", pstCol);
}
