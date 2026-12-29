/**
 ******************************************************************************
 * @file    code_doc_anchor.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 2 扩展：docx 目录安全递归扫描、Markdown 归一化读取与 3 级划词自动重锚。
 ******************************************************************************
 */

#include "code_doc_priv.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <ctype.h>  /* tolower */
#include <limits.h> /* INT64_MAX */
#include <math.h>   /* isfinite */
#include <string.h> /* strcmp / strlen / strstr / memcmp / memcpy / memset */

#define DC__ANCHOR_WIN_LINES 15
#define DC__ANCHOR_CAPTURE_CTX 64u
#define DC__ANCHOR_MIN_SCORE 0.75
#define DC__ANCHOR_MIN_MARGIN 0.15
#define DC__SCAN_MAX_DEPTH 16u
#define DC__SCAN_MAX_FILES 2000u
#define DC__SCAN_MAX_DIRS 512u

/* ==========================================================================
 * 1. doc_type 自动推断与标题提取
 * ========================================================================== */

static bool_t dc__is_token_sep(dm_in char cCh)
{
  return (('/' == cCh) || ('\\' == cCh) || ('_' == cCh) || ('-' == cCh) || ('.' == cCh)) ? DM_TRUE
                                                                                         : DM_FALSE;
}

static bool_t dc__has_token_ci(dm_in const char *pcLow, dm_in const char *pcTok)
{
  size_t uTLen = strlen(pcTok);
  const char *pcPos = pcLow;

  while (NULL != (pcPos = strstr(pcPos, pcTok)))
  {
    bool_t bLeft = (pcPos == pcLow) || (DM_TRUE == dc__is_token_sep(pcPos[-1]));
    bool_t bRight = ('\0' == pcPos[uTLen]) || (DM_TRUE == dc__is_token_sep(pcPos[uTLen]));
    if ((DM_TRUE == bLeft) && (DM_TRUE == bRight))
    {
      return DM_TRUE;
    }
    pcPos++;
  }
  return DM_FALSE;
}

static bool_t dc__has_dd_num_ci(dm_in const char *pcLow)
{
  const char *pcPos = pcLow;

  while (NULL != (pcPos = strstr(pcPos, "dd-")))
  {
    bool_t bLeft = (pcPos == pcLow) || (DM_TRUE == dc__is_token_sep(pcPos[-1]));
    if ((DM_TRUE == bLeft) && (pcPos[3] >= '0') && (pcPos[3] <= '9'))
    {
      return DM_TRUE;
    }
    pcPos++;
  }
  return DM_FALSE;
}

static const char *dc__infer_doc_type(dm_in const char *pcRelPath)
{
  dc_sb_st stLow;
  size_t uIdx = 0u;
  const char *pcRes = "OTHER";

  if ((NULL == pcRelPath) || ('\0' == pcRelPath[0]))
  {
    return "OTHER";
  }
  dc_sb_init(&stLow);
  for (uIdx = 0u; '\0' != pcRelPath[uIdx]; uIdx++)
  {
    (void)dc_sb_append_ch(&stLow, (char)tolower((unsigned char)pcRelPath[uIdx]));
  }
  if (NULL != stLow.pcData)
  {
    if ((DM_TRUE == dc__has_token_ci(stLow.pcData, "sow")) ||
        (NULL !=
         strstr(pcRelPath, "\xe5\xb7\xa5\xe4\xbd\x9c\xe8\xaf\xb4\xe6\x98\x8e\xe4\xb9\xa6")) ||
        (NULL != strstr(pcRelPath, "\xe8\x8c\x83\xe5\x9b\xb4\xe8\xaf\xb4\xe6\x98\x8e")))
    {
      pcRes = "SOW";
    }
    else if ((DM_TRUE == dc__has_token_ci(stLow.pcData, "prd")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "req")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "requirement")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "spec")) ||
             (NULL != strstr(pcRelPath, "\xe9\x9c\x80\xe6\xb1\x82\xe6\x96\x87\xe6\xa1\xa3")) ||
             (NULL != strstr(pcRelPath, "\xe9\x9c\x80\xe6\xb1\x82\xe8\xa7\x84\xe6\xa0\xbc")))
    {
      pcRes = "PRD";
    }
    else if ((DM_TRUE == dc__has_token_ci(stLow.pcData, "hld")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "arch")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "architecture")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "overview")) ||
             (NULL != strstr(pcRelPath, "\xe6\xa6\x82\xe8\xa6\x81\xe8\xae\xbe\xe8\xae\xa1")) ||
             (NULL != strstr(pcRelPath, "\xe6\x9e\xb6\xe6\x9e\x84\xe8\xae\xbe\xe8\xae\xa1")))
    {
      pcRes = "HLD";
    }
    else if ((DM_TRUE == dc__has_token_ci(stLow.pcData, "lld")) ||
             (DM_TRUE == dc__has_dd_num_ci(stLow.pcData)) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "detail")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "design")) ||
             (NULL != strstr(pcRelPath, "\xe8\xaf\xa6\xe7\xbb\x86\xe8\xae\xbe\xe8\xae\xa1")))
    {
      pcRes = "LLD";
    }
    else if (DM_TRUE == dc__has_token_ci(stLow.pcData, "icd"))
    {
      pcRes = "ICD";
    }
    else if ((DM_TRUE == dc__has_token_ci(stLow.pcData, "stp")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "test_plan")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "test-plan")))
    {
      pcRes = "STP";
    }
    else if ((DM_TRUE == dc__has_token_ci(stLow.pcData, "str")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "test_report")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "test-report")))
    {
      pcRes = "STR";
    }
    else if ((DM_TRUE == dc__has_token_ci(stLow.pcData, "rn")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "release_notes")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "release-notes")) ||
             (DM_TRUE == dc__has_token_ci(stLow.pcData, "changelog")))
    {
      pcRes = "RN";
    }
  }
  dc_sb_free(&stLow);
  return pcRes;
}

static bool_t dc__ends_with_md(dm_in const char *pcName)
{
  size_t uLen = (NULL != pcName) ? strlen(pcName) : 0u;

  if (uLen < 4u)
  {
    return DM_FALSE;
  }
  return (('.' == pcName[uLen - 3u]) && ('m' == tolower((unsigned char)pcName[uLen - 2u])) &&
          ('d' == tolower((unsigned char)pcName[uLen - 1u])))
             ? DM_TRUE
             : DM_FALSE;
}

static void dc__extract_title_from_rel(dm_in const char *pcRelPath, dm_out dc_sb_st *pstOut)
{
  const char *pcBase = strrchr(pcRelPath, '/');
  size_t uLen = 0u;

  dc_sb_clear(pstOut);
  pcBase = (NULL != pcBase) ? (pcBase + 1) : pcRelPath;
  uLen = strlen(pcBase);
  if ((uLen > 3u) && (DM_TRUE == dc__ends_with_md(pcBase)))
  {
    uLen -= 3u;
  }
  (void)dc_sb_append_n(pstOut, pcBase, uLen);
  return;
}

/* ==========================================================================
 * 2. doc.scan 安全递归扫描（过滤隐藏项、防符号链接越界与环）
 * ========================================================================== */

typedef struct
{
  const char *pcRealRoot;
  dc_sv_st stRelPaths;
  dc_sv_st stVisitedDirs;
  dc_sv_st stSubDirs;
  const char *pcCurAbsDir;
  const char *pcCurRelDir;
} dc__scan_walk_st;

static int dc__scan_dir_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dc__scan_walk_st *pstW = (dc__scan_walk_st *)pvUser;
  dc_sb_st stAbs;
  dc_sb_st stReal;
  dc_sb_st stRel;

  if ((NULL == pcName) || ('\0' == pcName[0]) || ('.' == pcName[0]))
  {
    return 0;
  }
  if (pstW->stRelPaths.uLen >= DC__SCAN_MAX_FILES)
  {
    return 1;
  }
  dc_sb_init(&stAbs);
  dc_sb_init(&stReal);
  dc_sb_init(&stRel);
  (void)dc_plat_path_join(&stAbs, pstW->pcCurAbsDir, pcName);
  if ((DC_ERR_OK == dc_plat_realpath(stAbs.pcData, &stReal)) &&
      (DM_TRUE == dc_plat_path_within(pstW->pcRealRoot, stReal.pcData)))
  {
    (void)dc_sb_appendf(&stRel, "%s/%s", pstW->pcCurRelDir, pcName);
    if ((DC_DIRENT_DIR == iType) || (DM_TRUE == dc_plat_path_is_dir(stReal.pcData)))
    {
      if ((pstW->stVisitedDirs.uLen < DC__SCAN_MAX_DIRS) &&
          (DM_FALSE == dc_sv_contains(&pstW->stVisitedDirs, stReal.pcData)))
      {
        (void)dc_sv_push(&pstW->stVisitedDirs, stReal.pcData);
        (void)dc_sv_push(&pstW->stSubDirs, stRel.pcData);
      }
    }
    else if ((pstW->stRelPaths.uLen < DC__SCAN_MAX_FILES) &&
             (DM_TRUE == dc_plat_path_is_file(stReal.pcData)) &&
             (DM_TRUE == dc__ends_with_md(pcName)) &&
             (DM_TRUE == dc_id_valid_relpath(stRel.pcData)))
    {
      (void)dc_sv_push(&pstW->stRelPaths, stRel.pcData);
    }
  }
  dc_sb_free(&stRel);
  dc_sb_free(&stReal);
  dc_sb_free(&stAbs);
  return 0;
}

static void dc__scan_walk_tree(dm_io dc__scan_walk_st *pstW, dm_in const char *pcAbsDir,
                               dm_in const char *pcRelDir, dm_in uint32 u32Depth)
{
  dc_sv_st stLocalSubs;
  size_t uIdx = 0u;

  if ((u32Depth > DC__SCAN_MAX_DEPTH) || (pstW->stRelPaths.uLen >= DC__SCAN_MAX_FILES))
  {
    return;
  }
  dc_sv_init(&stLocalSubs);
  pstW->pcCurAbsDir = pcAbsDir;
  pstW->pcCurRelDir = pcRelDir;
  pstW->stSubDirs.uLen = 0u;
  (void)dc_plat_scandir(pcAbsDir, dc__scan_dir_cb, pstW);
  for (uIdx = 0u; uIdx < pstW->stSubDirs.uLen; uIdx++)
  {
    (void)dc_sv_push(&stLocalSubs, pstW->stSubDirs.ppcItems[uIdx]);
    dc_mem_free(pstW->stSubDirs.ppcItems[uIdx]);
  }
  pstW->stSubDirs.uLen = 0u;

  for (uIdx = 0u; uIdx < stLocalSubs.uLen; uIdx++)
  {
    dc_sb_st stChildAbs;
    dc_sb_init(&stChildAbs);
    (void)dc_plat_path_join(&stChildAbs, pstW->pcRealRoot, stLocalSubs.ppcItems[uIdx]);
    dc__scan_walk_tree(pstW, stChildAbs.pcData, stLocalSubs.ppcItems[uIdx], u32Depth + 1u);
    dc_sb_free(&stChildAbs);
  }
  dc_sv_free(&stLocalSubs);
  return;
}

static dc_err_code_et dc__resolve_project_root(dm_in const dc_json_st *pstArgs,
                                               dm_in const dc_stage_info_st *pstStInfo,
                                               dm_out dc_sb_st *pstRealRoot,
                                               dm_out dc_error_st *pstErr)
{
  const char *pcRoot = dc_jget_str(pstArgs, "project_root");

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    pcRoot = pstStInfo->stRepoRoot.pcData;
  }
  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "project_root is required");
  }
  if (DC_ERR_OK != dc_plat_realpath(pcRoot, pstRealRoot))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "project_root does not exist: %s", pcRoot);
  }
  if (DM_FALSE == dc_plat_path_is_dir(pstRealRoot->pcData))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "project_root is not a directory: %s", pcRoot);
  }
  return DC_ERR_OK;
}

static bool_t dc__doc_find_by_relpath(dm_in const dc__doc_state_st *pstS, dm_in const char *pcRel,
                                      dm_out uint32 *pu32IdxOut)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstS->uDocLen; uIdx++)
  {
    if ((NULL != pstS->pstDocs[uIdx].pcRelPath) &&
        (0 == strcmp(pstS->pstDocs[uIdx].pcRelPath, pcRel)))
    {
      *pu32IdxOut = (uint32)uIdx;
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

typedef struct
{
  const dc_exec_ctx_st *pstExec;
  const dc_json_st *pstArgs;
  const dc_stage_info_st *pstStInfo;
} dc__scan_req_st;

static dc_err_code_et dc__scan_register_one(dm_in const dc__scan_req_st *pstReq,
                                            dm_in const char *pcLogPath, dm_in const char *pcRel,
                                            dm_io dc__doc_state_st *pstS,
                                            dm_io dc_json_st *pstDocsArr)
{
  const dc_exec_ctx_st *pstExec = pstReq->pstExec;
  const char *pcProj = dc_jget_project(pstReq->pstArgs);
  const char *pcSid = dc_jget_str(pstReq->pstArgs, "stage_id");
  const char *pcType = dc__infer_doc_type(pcRel);
  dc_sb_st stDocId;
  dc_sb_st stTitle;
  dc_json_st *pstData = dc_json_new_obj();
  dc_error_st stIgn;
  dc_err_code_et eRc = DC_ERR_OK;
  dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcProj, pcSid,
                          "doc_registered"};

  dc_err_clear(&stIgn);
  dc_sb_init(&stDocId);
  dc_sb_init(&stTitle);
  (void)dc_gen_id("DOC", pstExec->pstCtx->acDevice, &stDocId);
  dc__extract_title_from_rel(pcRel, &stTitle);
  {
    const dc_jpack_field_st astD[] = {
        DC_JP_S("doc_id", stDocId.pcData),
        DC_JP_S("doc_type", pcType),
        DC_JP_S("rel_path", pcRel),
        DC_JP_S("title", (NULL != stTitle.pcData) ? stTitle.pcData : pcRel),
        DC_JP_I("version", 1),
        DC_JP_S("lifecycle", "DRAFT"),
    };
    (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
  }
  eRc = dc_store_append(pcLogPath, &stMeta, pstData, &pstS->u64LastSeq, &stIgn);
  if (DC_ERR_OK == eRc)
  {
    dc_jset_int(pstData, "open_threads", 0);
    dc_jset_int(pstData, "archives_count", 0);
    (void)dc_json_arr_push(pstDocsArr, pstData);
  }
  else
  {
    dc_json_free(pstData);
  }
  dc_sb_free(&stTitle);
  dc_sb_free(&stDocId);
  return eRc;
}

static dc_err_code_et dc__scan_commit_locked(dm_in const dc__scan_req_st *pstReq,
                                             dm_in const dc_sv_st *pstFound,
                                             dm_out dc_json_st **ppstOut,
                                             dm_out dc_error_st *pstErr)
{
  const dc_stage_info_st *pstStInfo = pstReq->pstStInfo;
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_lock_guard_st stGuard;
  dc__doc_state_st stS;
  dc_json_st *pstDocsArr = NULL;
  dc_json_st *pstOut = NULL;
  int64 i64Reg = 0;
  int64 i64Skip = 0;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, "doc.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stLockPath);
    dc_sb_free(&stLogPath);
    return eRc;
  }
  eRc = dc__doc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_lock_release(&stGuard);
    dc_sb_free(&stLockPath);
    dc_sb_free(&stLogPath);
    return eRc;
  }
  pstDocsArr = dc_json_new_arr();
  for (uIdx = 0u; (DC_ERR_OK == eRc) && (uIdx < pstFound->uLen); uIdx++)
  {
    const char *pcRel = pstFound->ppcItems[uIdx];
    uint32 u32DIdx = 0u;
    if (DM_TRUE == dc__doc_find_by_relpath(&stS, pcRel, &u32DIdx))
    {
      i64Skip++;
      (void)dc_json_arr_push(pstDocsArr, dc__doc_to_json(&stS.pstDocs[u32DIdx]));
    }
    else
    {
      eRc = dc__scan_register_one(pstReq, stLogPath.pcData, pcRel, &stS, pstDocsArr);
      if (DC_ERR_OK == eRc)
      {
        i64Reg++;
      }
      else
      {
        (void)dc_err_set(pstErr, eRc, "failed to append doc_registered for %s", pcRel);
      }
    }
  }
  if (DC_ERR_OK == eRc)
  {
    pstOut = dc_json_new_obj();
    dc_jset_int(pstOut, "scanned", (int64)pstFound->uLen);
    dc_jset_int(pstOut, "registered", i64Reg);
    dc_jset_int(pstOut, "skipped", i64Skip);
    (void)dc_json_obj_set(pstOut, "docs", pstDocsArr);
    pstDocsArr = NULL;
    *ppstOut = pstOut;
  }
  dc_json_free(pstDocsArr);
  dc__doc_state_free(&stS);
  dc_lock_release(&stGuard);
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  return eRc;
}

dc_err_code_et dc__doc_scan(dm_in const dc_exec_ctx_st *pstExec, dm_in const dc_json_st *pstArgs,
                            dm_in const dc_stage_info_st *pstStInfo, dm_out dc_json_st **ppstOut,
                            dm_out dc_error_st *pstErr)
{
  dc_sb_st stRealRoot;
  dc_sb_st stDocxDir;
  dc_sb_st stRealDocx;
  dc__scan_walk_st stWalk;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stRealRoot);
  dc_sb_init(&stDocxDir);
  dc_sb_init(&stRealDocx);
  memset(&stWalk, 0, sizeof(stWalk));
  dc_sv_init(&stWalk.stRelPaths);
  dc_sv_init(&stWalk.stVisitedDirs);
  dc_sv_init(&stWalk.stSubDirs);

  eRc = dc__resolve_project_root(pstArgs, pstStInfo, &stRealRoot, pstErr);
  if (DC_ERR_OK != eRc)
  {
    goto cleanup;
  }
  (void)dc_plat_path_join(&stDocxDir, stRealRoot.pcData, "docx");
  if (DC_ERR_OK == dc_plat_realpath(stDocxDir.pcData, &stRealDocx))
  {
    if (DM_FALSE == dc_plat_path_within(stRealRoot.pcData, stRealDocx.pcData))
    {
      eRc = dc_err_set(pstErr, DC_ERR_FORBIDDEN, "docx symlink escapes project_root");
      goto cleanup;
    }
    if (DM_TRUE == dc_plat_path_is_dir(stRealDocx.pcData))
    {
      stWalk.pcRealRoot = stRealRoot.pcData;
      (void)dc_sv_push(&stWalk.stVisitedDirs, stRealDocx.pcData);
      dc__scan_walk_tree(&stWalk, stRealDocx.pcData, "docx", 0u);
    }
  }
  else if (DM_TRUE == dc_plat_path_is_symlink(stDocxDir.pcData))
  {
    eRc = dc_err_set(pstErr, DC_ERR_FORBIDDEN, "docx broken symlink rejected");
    goto cleanup;
  }
  {
    dc__scan_req_st stReq = {pstExec, pstArgs, pstStInfo};
    eRc = dc__scan_commit_locked(&stReq, &stWalk.stRelPaths, ppstOut, pstErr);
  }

cleanup:
  dc_sv_free(&stWalk.stSubDirs);
  dc_sv_free(&stWalk.stVisitedDirs);
  dc_sv_free(&stWalk.stRelPaths);
  dc_sb_free(&stRealDocx);
  dc_sb_free(&stDocxDir);
  dc_sb_free(&stRealRoot);
  return eRc;
}

/* ==========================================================================
 * 3. Markdown UTF-8 BOM/CRLF 归一化 + 行偏移索引 + 3 级划词重锚
 * ========================================================================== */

typedef struct
{
  dc_sb_st stText;
  char acDocHash[65];
  size_t *puLineStarts;
  size_t uLineCount;
} dc__norm_doc_st;

static void dc__norm_doc_free(dm_io dc__norm_doc_st *pstDoc)
{
  dc_sb_free(&pstDoc->stText);
  dc_mem_free(pstDoc->puLineStarts);
  memset(pstDoc, 0, sizeof(*pstDoc));
  return;
}

static dc_err_code_et dc__normalize_markdown(dm_in const char *pcRaw, dm_in size_t uRawLen,
                                             dm_out dc__norm_doc_st *pstOut)
{
  size_t uStart = 0u;
  size_t uIdx = 0u;
  size_t uLines = 1u;
  size_t uCur = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  memset(pstOut, 0, sizeof(*pstOut));
  dc_sb_init(&pstOut->stText);
  if ((uRawLen >= 3u) && (0xEFu == (unsigned char)pcRaw[0]) && (0xBBu == (unsigned char)pcRaw[1]) &&
      (0xBFu == (unsigned char)pcRaw[2]))
  {
    uStart = 3u;
  }
  for (uIdx = uStart; uIdx < uRawLen; uIdx++)
  {
    if ('\r' == pcRaw[uIdx])
    {
      eRc = dc_sb_append_ch(&pstOut->stText, '\n');
      if (((uIdx + 1u) < uRawLen) && ('\n' == pcRaw[uIdx + 1u]))
      {
        uIdx++;
      }
      uLines++;
    }
    else
    {
      eRc = dc_sb_append_ch(&pstOut->stText, pcRaw[uIdx]);
      if ('\n' == pcRaw[uIdx])
      {
        uLines++;
      }
    }
    if (DC_ERR_OK != eRc)
    {
      dc__norm_doc_free(pstOut);
      return eRc;
    }
  }
  if (NULL == pstOut->stText.pcData)
  {
    (void)dc_sb_append(&pstOut->stText, "");
  }
  eRc = dc_plat_sha256_buf_hex(pstOut->stText.pcData, pstOut->stText.uLen, pstOut->acDocHash);
  if (DC_ERR_OK != eRc)
  {
    dc__norm_doc_free(pstOut);
    return eRc;
  }
  pstOut->puLineStarts = (size_t *)dc_mem_calloc(uLines, sizeof(size_t), DC_MEM_TAG_DOC);
  if (NULL == pstOut->puLineStarts)
  {
    dc__norm_doc_free(pstOut);
    return DC_ERR_IO;
  }
  pstOut->puLineStarts[0] = 0u;
  uCur = 1u;
  for (uIdx = 0u; (uIdx < pstOut->stText.uLen) && (uCur < uLines); uIdx++)
  {
    if ('\n' == pstOut->stText.pcData[uIdx])
    {
      pstOut->puLineStarts[uCur++] = uIdx + 1u;
    }
  }
  pstOut->uLineCount = uCur;
  return DC_ERR_OK;
}

static int64 dc__offset_to_line(dm_in const dc__norm_doc_st *pstDoc, dm_in size_t uOff)
{
  size_t uLo = 0u;
  size_t uHi = pstDoc->uLineCount;

  while (uLo < uHi)
  {
    size_t uMid = uLo + ((uHi - uLo) / 2u);
    if (pstDoc->puLineStarts[uMid] <= uOff)
    {
      uLo = uMid + 1u;
    }
    else
    {
      uHi = uMid;
    }
  }
  return (uLo > 0u) ? (int64)uLo : 1;
}

static void dc__line_range_bounds(dm_in const dc__norm_doc_st *pstDoc, dm_in int64 i64Start,
                                  dm_in int64 i64End, dm_out size_t *puOffStart,
                                  dm_out size_t *puOffEnd)
{
  int64 i64MaxL = (int64)pstDoc->uLineCount;
  int64 i64S = (i64Start < 1) ? 1 : ((i64Start > i64MaxL) ? i64MaxL : i64Start);
  int64 i64E = (i64End < i64S) ? i64S : ((i64End > i64MaxL) ? i64MaxL : i64End);

  *puOffStart = pstDoc->puLineStarts[(size_t)(i64S - 1)];
  if ((size_t)i64E < pstDoc->uLineCount)
  {
    size_t uNext = pstDoc->puLineStarts[(size_t)i64E];
    *puOffEnd = (uNext > 0u) ? (uNext - 1u) : 0u;
  }
  else
  {
    *puOffEnd = pstDoc->stText.uLen;
  }
  return;
}

static int64 dc__count_occ_before(dm_in const char *pcText, dm_in const char *pcQuote,
                                  dm_in size_t uQLen, dm_in size_t uLimitOff)
{
  int64 i64Count = 0;
  size_t uPos = 0u;

  if (0u == uQLen)
  {
    return 0;
  }
  while (uPos < uLimitOff)
  {
    const char *pcFound = strstr(pcText + uPos, pcQuote);
    size_t uIdx = 0u;
    if (NULL == pcFound)
    {
      break;
    }
    uIdx = (size_t)(pcFound - pcText);
    if (uIdx >= uLimitOff)
    {
      break;
    }
    i64Count++;
    uPos = uIdx + 1u;
  }
  return i64Count;
}

static double dc__suffix_sim(dm_in const char *pcA, dm_in size_t uALen, dm_in const char *pcB,
                             dm_in size_t uBLen)
{
  size_t uTarget = 0u;
  size_t uMax = 0u;
  size_t uMatch = 0u;
  size_t uI = 0u;

  if (0u == uALen)
  {
    return (0u == uBLen) ? 1.0 : 0.5;
  }
  if (0u == uBLen)
  {
    return 0.0;
  }
  uTarget = (uALen > DC__ANCHOR_CAPTURE_CTX) ? DC__ANCHOR_CAPTURE_CTX : uALen;
  uMax = (uTarget < uBLen) ? uTarget : uBLen;
  for (uI = 1u; uI <= uMax; uI++)
  {
    if (pcA[uALen - uI] == pcB[uBLen - uI])
    {
      uMatch++;
    }
    else
    {
      break;
    }
  }
  return (uTarget > 0u) ? ((double)uMatch / (double)uTarget) : 1.0;
}

static double dc__prefix_sim(dm_in const char *pcA, dm_in size_t uALen, dm_in const char *pcB,
                             dm_in size_t uBLen)
{
  size_t uTarget = 0u;
  size_t uMax = 0u;
  size_t uMatch = 0u;
  size_t uI = 0u;

  if (0u == uALen)
  {
    return (0u == uBLen) ? 1.0 : 0.5;
  }
  if (0u == uBLen)
  {
    return 0.0;
  }
  uTarget = (uALen > DC__ANCHOR_CAPTURE_CTX) ? DC__ANCHOR_CAPTURE_CTX : uALen;
  uMax = (uTarget < uBLen) ? uTarget : uBLen;
  for (uI = 0u; uI < uMax; uI++)
  {
    if (pcA[uI] == pcB[uI])
    {
      uMatch++;
    }
    else
    {
      break;
    }
  }
  return (uTarget > 0u) ? ((double)uMatch / (double)uTarget) : 1.0;
}

typedef struct
{
  bool_t bAttached;
  int64 i64LineStart;
  int64 i64LineEnd;
  int64 i64OccIndex;
  int iTier;
  double dScore;
} dc__reanchor_res_st;

static bool_t dc__reanchor_tier1(dm_in const dc__thread_st *pstT,
                                 dm_in const dc__norm_doc_st *pstDoc, dm_in const char *pcQuote,
                                 dm_in size_t uQLen, dm_out dc__reanchor_res_st *pstOut)
{
  size_t uOffS = 0u;
  size_t uOffE = 0u;
  const char *pcFound = NULL;
  size_t uAbsOff = 0u;
  size_t uPreLen = (NULL != pstT->pcPrefix) ? strlen(pstT->pcPrefix) : 0u;
  size_t uSufLen = (NULL != pstT->pcSuffix) ? strlen(pstT->pcSuffix) : 0u;
  size_t uChkPre = (uPreLen < 16u) ? uPreLen : 16u;
  size_t uChkSuf = (uSufLen < 16u) ? uSufLen : 16u;
  bool_t bLeftOk = DM_TRUE;
  bool_t bRightOk = DM_TRUE;

  dc__line_range_bounds(pstDoc, pstT->i64LineStart, pstT->i64LineEnd, &uOffS, &uOffE);
  if ((uOffE < uOffS) || ((uOffE - uOffS) < uQLen))
  {
    return DM_FALSE;
  }
  pcFound = strstr(pstDoc->stText.pcData + uOffS, pcQuote);
  if (NULL == pcFound)
  {
    return DM_FALSE;
  }
  uAbsOff = (size_t)(pcFound - pstDoc->stText.pcData);
  if ((uAbsOff + uQLen) > uOffE)
  {
    return DM_FALSE;
  }
  if (uChkPre > 0u)
  {
    bLeftOk = (uAbsOff >= uChkPre) && (0 == memcmp(pstDoc->stText.pcData + (uAbsOff - uChkPre),
                                                   pstT->pcPrefix + (uPreLen - uChkPre), uChkPre));
  }
  if (uChkSuf > 0u)
  {
    bRightOk = ((uAbsOff + uQLen + uChkSuf) <= pstDoc->stText.uLen) &&
               (0 == memcmp(pstDoc->stText.pcData + uAbsOff + uQLen, pstT->pcSuffix, uChkSuf));
  }
  if ((DM_FALSE == bLeftOk) || (DM_FALSE == bRightOk))
  {
    return DM_FALSE;
  }
  pstOut->bAttached = DM_TRUE;
  pstOut->i64LineStart = dc__offset_to_line(pstDoc, uAbsOff);
  pstOut->i64LineEnd = dc__offset_to_line(pstDoc, (uQLen > 0u) ? (uAbsOff + uQLen - 1u) : uAbsOff);
  pstOut->i64OccIndex = dc__count_occ_before(pstDoc->stText.pcData, pcQuote, uQLen, uAbsOff);
  pstOut->iTier = 1;
  pstOut->dScore = 1.0;
  return DM_TRUE;
}

static void dc__reanchor_tier2(dm_in const dc__thread_st *pstT, dm_in const dc__norm_doc_st *pstDoc,
                               dm_in const char *pcQuote, dm_in size_t uQLen,
                               dm_out dc__reanchor_res_st *pstOut)
{
  size_t uWinS = 0u;
  size_t uWinE = 0u;
  size_t uScan = 0u;
  size_t uPreLen = (NULL != pstT->pcPrefix) ? strlen(pstT->pcPrefix) : 0u;
  size_t uSufLen = (NULL != pstT->pcSuffix) ? strlen(pstT->pcSuffix) : 0u;
  bool_t bHasBest = DM_FALSE;
  bool_t bHasSecond = DM_FALSE;
  double dBestScore = -1.0;
  double dSecondScore = -1.0;
  int64 i64BestLs = pstT->i64LineStart;
  int64 i64BestLe = pstT->i64LineEnd;
  int64 i64BestOcc = pstT->i64OccIndex;

  int64 i64AnchorStart = (pstT->i64LineStart < 1) ? 1 : pstT->i64LineStart;
  int64 i64AnchorEnd = (pstT->i64LineEnd < i64AnchorStart) ? i64AnchorStart : pstT->i64LineEnd;
  int64 i64WinStart =
      (i64AnchorStart <= (1 + DC__ANCHOR_WIN_LINES)) ? 1 : (i64AnchorStart - DC__ANCHOR_WIN_LINES);
  int64 i64WinEnd = (i64AnchorEnd >= (INT64_MAX - DC__ANCHOR_WIN_LINES))
                        ? (int64)pstDoc->uLineCount
                        : (i64AnchorEnd + DC__ANCHOR_WIN_LINES);

  dc__line_range_bounds(pstDoc, i64WinStart, i64WinEnd, &uWinS, &uWinE);
  uScan = uWinS;
  while (uScan <= uWinE)
  {
    const char *pcFound = strstr(pstDoc->stText.pcData + uScan, pcQuote);
    size_t uOff = 0u;
    size_t uLStart = 0u;
    size_t uREnd = 0u;
    int64 i64Ls = 0;
    int64 i64Le = 0;
    int64 i64Occ = 0;
    int64 i64Dist = 0;
    double dDistTerm = 0.0;
    double dScore = 0.0;

    if (NULL == pcFound)
    {
      break;
    }
    uOff = (size_t)(pcFound - pstDoc->stText.pcData);
    if (uOff > uWinE)
    {
      break;
    }
    i64Ls = dc__offset_to_line(pstDoc, uOff);
    i64Le = dc__offset_to_line(pstDoc, (uQLen > 0u) ? (uOff + uQLen - 1u) : uOff);
    uLStart = (uOff > DC__ANCHOR_CAPTURE_CTX) ? (uOff - DC__ANCHOR_CAPTURE_CTX) : 0u;
    uREnd = uOff + uQLen + DC__ANCHOR_CAPTURE_CTX;
    if (uREnd > pstDoc->stText.uLen)
    {
      uREnd = pstDoc->stText.uLen;
    }
    i64Occ = dc__count_occ_before(pstDoc->stText.pcData, pcQuote, uQLen, uOff);
    i64Dist = (i64Ls >= i64AnchorStart) ? (i64Ls - i64AnchorStart) : (i64AnchorStart - i64Ls);
    if (i64Dist > DC__ANCHOR_WIN_LINES)
    {
      i64Dist = DC__ANCHOR_WIN_LINES;
    }
    dDistTerm = 1.0 - ((double)i64Dist / (double)DC__ANCHOR_WIN_LINES);
    if ((0 == isfinite(dDistTerm)) || (dDistTerm < 0.0))
    {
      dDistTerm = 0.0;
    }
    dScore = (0.45 * dc__suffix_sim((NULL != pstT->pcPrefix) ? pstT->pcPrefix : "", uPreLen,
                                    pstDoc->stText.pcData + uLStart, uOff - uLStart)) +
             (0.45 * dc__prefix_sim((NULL != pstT->pcSuffix) ? pstT->pcSuffix : "", uSufLen,
                                    pstDoc->stText.pcData + uOff + uQLen, uREnd - (uOff + uQLen))) +
             (0.05 * ((i64Occ == pstT->i64OccIndex) ? 1.0 : 0.0)) + (0.05 * dDistTerm);
    if (0 == isfinite(dScore))
    {
      dScore = 0.0;
    }
    if ((DM_FALSE == bHasBest) || (dScore > dBestScore))
    {
      if (DM_TRUE == bHasBest)
      {
        dSecondScore = dBestScore;
        bHasSecond = DM_TRUE;
      }
      dBestScore = dScore;
      i64BestLs = i64Ls;
      i64BestLe = i64Le;
      i64BestOcc = i64Occ;
      bHasBest = DM_TRUE;
    }
    else if ((DM_FALSE == bHasSecond) || (dScore > dSecondScore))
    {
      dSecondScore = dScore;
      bHasSecond = DM_TRUE;
    }
    uScan = uOff + 1u;
  }

  if ((DM_TRUE == bHasBest) && (dBestScore >= DC__ANCHOR_MIN_SCORE) &&
      ((DM_FALSE == bHasSecond) || ((dBestScore - dSecondScore) >= DC__ANCHOR_MIN_MARGIN)))
  {
    pstOut->bAttached = DM_TRUE;
    pstOut->i64LineStart = i64BestLs;
    pstOut->i64LineEnd = i64BestLe;
    pstOut->i64OccIndex = i64BestOcc;
    pstOut->iTier = 2;
    pstOut->dScore = dBestScore;
    return;
  }
  pstOut->bAttached = DM_FALSE;
  pstOut->i64LineStart = pstT->i64LineStart;
  pstOut->i64LineEnd = pstT->i64LineEnd;
  pstOut->i64OccIndex = pstT->i64OccIndex;
  pstOut->iTier = 3;
  pstOut->dScore = (DM_TRUE == bHasBest) ? dBestScore : 0.0;
  return;
}

static void dc__reanchor_thread(dm_in const dc__thread_st *pstT,
                                dm_in const dc__norm_doc_st *pstDoc,
                                dm_out dc__reanchor_res_st *pstOut)
{
  const char *pcQuote = (NULL != pstT->pcQuote) ? pstT->pcQuote : "";
  size_t uQLen = strlen(pcQuote);

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL != pstT->pcDocHash) && ('\0' != pstT->pcDocHash[0]) &&
      (0 == strcmp(pstT->pcDocHash, pstDoc->acDocHash)) && (NULL != pstT->pcAnchorState) &&
      (0 == strcmp(pstT->pcAnchorState, "ATTACHED")))
  {
    pstOut->bAttached = DM_TRUE;
    pstOut->i64LineStart = pstT->i64LineStart;
    pstOut->i64LineEnd = pstT->i64LineEnd;
    pstOut->i64OccIndex = pstT->i64OccIndex;
    pstOut->iTier = 1;
    pstOut->dScore = 1.0;
    return;
  }
  if (0u == uQLen)
  {
    pstOut->bAttached = DM_FALSE;
    pstOut->i64LineStart = pstT->i64LineStart;
    pstOut->i64LineEnd = pstT->i64LineEnd;
    pstOut->i64OccIndex = pstT->i64OccIndex;
    pstOut->iTier = 3;
    pstOut->dScore = 0.0;
    return;
  }
  if (DM_TRUE == dc__reanchor_tier1(pstT, pstDoc, pcQuote, uQLen, pstOut))
  {
    return;
  }
  dc__reanchor_tier2(pstT, pstDoc, pcQuote, uQLen, pstOut);
  return;
}

/* ==========================================================================
 * 4. doc.read 入口（realpath 强检防越界 403 + 归一化 + 3 级重锚返回）
 * ========================================================================== */

static dc_err_code_et dc__doc_read_safe_file(dm_in const char *pcRealRoot,
                                             dm_in const char *pcRelPath,
                                             dm_out dc__norm_doc_st *pstNorm,
                                             dm_out dc_error_st *pstErr)
{
  dc_sb_st stJoin;
  dc_sb_st stRealFile;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  int iReadRc = 0;
  dc_err_code_et eRc = DC_ERR_OK;

  if (DM_FALSE == dc_id_valid_relpath(pcRelPath))
  {
    return dc_err_set(pstErr, DC_ERR_FORBIDDEN, "rel_path forbidden (traversal or absolute path)");
  }
  dc_sb_init(&stJoin);
  dc_sb_init(&stRealFile);
  (void)dc_plat_path_join(&stJoin, pcRealRoot, pcRelPath);
  eRc = dc_plat_realpath(stJoin.pcData, &stRealFile);
  if (DC_ERR_OK != eRc)
  {
    if (DM_TRUE == dc_plat_path_is_symlink(stJoin.pcData))
    {
      eRc = dc_err_set(pstErr, DC_ERR_FORBIDDEN, "doc symlink target outside project_root");
    }
    else
    {
      eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "doc file not found: %s", pcRelPath);
    }
    goto done;
  }
  if (DM_FALSE == dc_plat_path_within(pcRealRoot, stRealFile.pcData))
  {
    eRc = dc_err_set(pstErr, DC_ERR_FORBIDDEN, "doc path escapes project_root: %s", pcRelPath);
    goto done;
  }
  if (DM_FALSE == dc_plat_path_is_file(stRealFile.pcData))
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "doc target is not a regular file: %s", pcRelPath);
    goto done;
  }
  iReadRc = dm_fs_read_file(stRealFile.pcData, DC_DOC_MAX_READ_BYTES, &pcRaw, &uRawLen);
  if (DM_RANGE == iReadRc)
  {
    eRc = dc_err_set(pstErr, DC_ERR_ARGS, "doc file exceeds 4 MiB limit");
    goto done;
  }
  if (DM_OK != iReadRc)
  {
    eRc = dc_err_set(pstErr, DC_ERR_IO, "failed to read doc file: %s", pcRelPath);
    goto done;
  }
  eRc = dc__normalize_markdown((NULL != pcRaw) ? pcRaw : "", uRawLen, pstNorm);
  dm_free(pcRaw);
  if (DC_ERR_OK != eRc)
  {
    eRc = dc_err_set(pstErr, DC_ERR_IO, "failed to normalize markdown");
  }
done:
  dc_sb_free(&stRealFile);
  dc_sb_free(&stJoin);
  return eRc;
}

dc_err_code_et dc__doc_read(dm_in const dc_json_st *pstArgs,
                            dm_in const dc_stage_info_st *pstStInfo, dm_out dc_json_st **ppstOut,
                            dm_out dc_error_st *pstErr)
{
  const char *pcDocId = dc_jget_str(pstArgs, "doc_id");
  dc_sb_st stRealRoot;
  dc__doc_state_st stS;
  dc__norm_doc_st stNorm;
  uint32 u32DIdx = 0u;
  size_t uIdx = 0u;
  int64 i64Open = 0;
  int64 i64Orphan = 0;
  dc_json_st *pstOut = NULL;
  dc_json_st *pstThrs = NULL;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pcDocId) || ('\0' == pcDocId[0]))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "missing doc_id");
  }
  dc_sb_init(&stRealRoot);
  eRc = dc__resolve_project_root(pstArgs, pstStInfo, &stRealRoot, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stRealRoot);
    return eRc;
  }
  eRc = dc__doc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stRealRoot);
    return eRc;
  }
  if (DM_FALSE == dc_idx_find(&stS.stDocIdx, pcDocId, &u32DIdx))
  {
    dc__doc_state_free(&stS);
    dc_sb_free(&stRealRoot);
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "doc not found: %s", pcDocId);
  }
  eRc = dc__doc_read_safe_file(stRealRoot.pcData, stS.pstDocs[u32DIdx].pcRelPath, &stNorm, pstErr);
  dc_sb_free(&stRealRoot);
  if (DC_ERR_OK != eRc)
  {
    dc__doc_state_free(&stS);
    return eRc;
  }

  pstOut = dc__doc_to_json(&stS.pstDocs[u32DIdx]);
  pstThrs = dc_json_new_arr();
  for (uIdx = 0u; uIdx < stS.uThrLen; uIdx++)
  {
    const dc__thread_st *pstT = &stS.pstThreads[uIdx];
    dc__reanchor_res_st stRes;
    dc_json_st *pstRow = NULL;
    if (0 != strcmp(pstT->pcDocId, pcDocId))
    {
      continue;
    }
    dc__reanchor_thread(pstT, &stNorm, &stRes);
    pstRow = dc__thread_to_json(pstT);
    dc_jset_int(pstRow, "line_start", stRes.i64LineStart);
    dc_jset_int(pstRow, "line_end", stRes.i64LineEnd);
    dc_jset_int(pstRow, "occurrence_index", stRes.i64OccIndex);
    dc_jset_str(pstRow, "anchor_state", (DM_TRUE == stRes.bAttached) ? "ATTACHED" : "ORPHANED");
    dc_jset_str(pstRow, "doc_hash",
                (DM_TRUE == stRes.bAttached) ? stNorm.acDocHash
                                             : ((NULL != pstT->pcDocHash) ? pstT->pcDocHash : ""));
    dc_jset_int(pstRow, "reanchor_tier", (int64)stRes.iTier);
    (void)dc_json_arr_push(pstThrs, pstRow);
    if (DC_THR_OPEN == pstT->eStatus)
    {
      i64Open++;
    }
    if (DM_FALSE == stRes.bAttached)
    {
      i64Orphan++;
    }
  }
  dc_jset_str(pstOut, "content", stNorm.stText.pcData);
  dc_jset_str(pstOut, "doc_hash", stNorm.acDocHash);
  (void)dc_json_obj_set(pstOut, "threads", pstThrs);
  dc_jset_int(pstOut, "open_count", i64Open);
  dc_jset_int(pstOut, "orphaned_count", i64Orphan);
  *ppstOut = pstOut;

  dc__norm_doc_free(&stNorm);
  dc__doc_state_free(&stS);
  return DC_ERR_OK;
}
