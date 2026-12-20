/**
 ******************************************************************************
 * @file    code_scope.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 1：Project -> Stage 两级作用域管理与严格锁序校验。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm/fs_util.h>

#include <string.h> /* strcmp / memset */

typedef struct
{
  char *pcCode;
  char *pcName;
  char *pcRepoRoot;
  uint32 u32StageCount;
} dc__project_st;

typedef struct
{
  char *pcProject;
  char *pcStageId;
  char *pcTitle;
  dc_stage_status_et eStatus;
} dc__stage_st;

typedef struct
{
  dc__project_st *pstProjs;
  size_t uProjLen;
  size_t uProjCap;
  dc_idx_st stProjIdx;
  dc__stage_st *pstStages;
  size_t uStageLen;
  size_t uStageCap;
  dc_idx_st stStageIdx;
  uint64 u64LastSeq;
} dc__scope_state_st;

static const char *dc__stage_status_str(dm_in dc_stage_status_et eSt)
{
  if (DC_STAGE_LOCKED == eSt)
  {
    return "LOCKED";
  }
  if (DC_STAGE_ARCHIVED == eSt)
  {
    return "ARCHIVED";
  }
  return "ACTIVE";
}

static bool_t dc__stage_status_parse(dm_in const char *pcStr, dm_out dc_stage_status_et *peOut)
{
  if (NULL == pcStr)
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pcStr, "ACTIVE"))
  {
    *peOut = DC_STAGE_ACTIVE;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "LOCKED"))
  {
    *peOut = DC_STAGE_LOCKED;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "ARCHIVED"))
  {
    *peOut = DC_STAGE_ARCHIVED;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static void dc__scope_state_init(dm_out dc__scope_state_st *pstS)
{
  memset(pstS, 0, sizeof(*pstS));
  dc_idx_init(&pstS->stProjIdx);
  dc_idx_init(&pstS->stStageIdx);
  return;
}

static void dc__scope_state_free(dm_io dc__scope_state_st *pstS)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstS->uProjLen; uIdx++)
  {
    dc_mem_free(pstS->pstProjs[uIdx].pcCode);
    dc_mem_free(pstS->pstProjs[uIdx].pcName);
    dc_mem_free(pstS->pstProjs[uIdx].pcRepoRoot);
  }
  dc_mem_free(pstS->pstProjs);
  dc_idx_free(&pstS->stProjIdx);
  for (uIdx = 0u; uIdx < pstS->uStageLen; uIdx++)
  {
    dc_mem_free(pstS->pstStages[uIdx].pcProject);
    dc_mem_free(pstS->pstStages[uIdx].pcStageId);
    dc_mem_free(pstS->pstStages[uIdx].pcTitle);
  }
  dc_mem_free(pstS->pstStages);
  dc_idx_free(&pstS->stStageIdx);
  memset(pstS, 0, sizeof(*pstS));
  return;
}

static dc_err_code_et dc__scope_key(dm_in const char *pcProj, dm_in const char *pcStage,
                                    dm_out dc_sb_st *pstOut)
{
  dc_sb_clear(pstOut);
  return dc_sb_appendf(pstOut, "%s/%s", pcProj, pcStage);
}

static void dc__scope_fold_event(dm_io dc__scope_state_st *pstS, dm_in const dc_event_st *pstEv)
{
  const dc_json_st *pstD = pstEv->pstData;

  if (0 == strcmp(pstEv->pcKind, "project_created"))
  {
    const char *pcCode = dc_jget_str(pstD, "project_code");
    uint32 u32Dummy = 0u;
    if ((NULL == pcCode) || (DM_TRUE == dc_idx_find(&pstS->stProjIdx, pcCode, &u32Dummy)))
    {
      return;
    }
    if (pstS->uProjLen >= pstS->uProjCap)
    {
      size_t uCap = (0u == pstS->uProjCap) ? 8u : (pstS->uProjCap * 2u);
      dc__project_st *pstNew = (dc__project_st *)dc_mem_realloc(
          pstS->pstProjs, uCap * sizeof(dc__project_st), DC_MEM_TAG_SCOPE);
      if (NULL == pstNew)
      {
        return;
      }
      pstS->pstProjs = pstNew;
      pstS->uProjCap = uCap;
    }
    {
      uint32 u32Idx = (uint32)pstS->uProjLen++;
      dc__project_st *pstP = &pstS->pstProjs[u32Idx];
      memset(pstP, 0, sizeof(*pstP));
      pstP->pcCode = dc_strdup(pcCode, DC_MEM_TAG_SCOPE);
      pstP->pcName = dc_strdup(dc_jget_str(pstD, "name"), DC_MEM_TAG_SCOPE);
      pstP->pcRepoRoot = dc_strdup(dc_jget_str(pstD, "repo_root"), DC_MEM_TAG_SCOPE);
      (void)dc_idx_upsert(&pstS->stProjIdx, pcCode, u32Idx);
    }
  }
  else if (0 == strcmp(pstEv->pcKind, "stage_created"))
  {
    const char *pcCode = dc_jget_str(pstD, "project_code");
    const char *pcSid = dc_jget_str(pstD, "stage_id");
    dc_sb_st stKey;
    uint32 u32ProjIdx = 0u;
    uint32 u32Dummy = 0u;

    if ((NULL == pcCode) || (NULL == pcSid))
    {
      return;
    }
    dc_sb_init(&stKey);
    (void)dc__scope_key(pcCode, pcSid, &stKey);
    if (DM_FALSE == dc_idx_find(&pstS->stStageIdx, stKey.pcData, &u32Dummy))
    {
      if (pstS->uStageLen >= pstS->uStageCap)
      {
        size_t uCap = (0u == pstS->uStageCap) ? 8u : (pstS->uStageCap * 2u);
        dc__stage_st *pstNew = (dc__stage_st *)dc_mem_realloc(
            pstS->pstStages, uCap * sizeof(dc__stage_st), DC_MEM_TAG_SCOPE);
        if (NULL != pstNew)
        {
          pstS->pstStages = pstNew;
          pstS->uStageCap = uCap;
        }
      }
      if (pstS->uStageLen < pstS->uStageCap)
      {
        uint32 u32Idx = (uint32)pstS->uStageLen++;
        dc__stage_st *pstSt = &pstS->pstStages[u32Idx];
        memset(pstSt, 0, sizeof(*pstSt));
        pstSt->pcProject = dc_strdup(pcCode, DC_MEM_TAG_SCOPE);
        pstSt->pcStageId = dc_strdup(pcSid, DC_MEM_TAG_SCOPE);
        pstSt->pcTitle = dc_strdup(dc_jget_str(pstD, "title"), DC_MEM_TAG_SCOPE);
        pstSt->eStatus = DC_STAGE_ACTIVE;
        (void)dc_idx_upsert(&pstS->stStageIdx, stKey.pcData, u32Idx);
        if (DM_TRUE == dc_idx_find(&pstS->stProjIdx, pcCode, &u32ProjIdx))
        {
          pstS->pstProjs[u32ProjIdx].u32StageCount++;
        }
      }
    }
    dc_sb_free(&stKey);
  }
  else if (0 == strcmp(pstEv->pcKind, "stage_status"))
  {
    const char *pcCode = dc_jget_str(pstD, "project_code");
    const char *pcSid = dc_jget_str(pstD, "stage_id");
    dc_stage_status_et eSt = DC_STAGE_ACTIVE;
    dc_sb_st stKey;
    uint32 u32Idx = 0u;

    if ((NULL == pcCode) || (NULL == pcSid) ||
        (DM_FALSE == dc__stage_status_parse(dc_jget_str(pstD, "status"), &eSt)))
    {
      return;
    }
    dc_sb_init(&stKey);
    (void)dc__scope_key(pcCode, pcSid, &stKey);
    if (DM_TRUE == dc_idx_find(&pstS->stStageIdx, stKey.pcData, &u32Idx))
    {
      pstS->pstStages[u32Idx].eStatus = eSt;
    }
    dc_sb_free(&stKey);
  }
  else if (0 == strcmp(pstEv->pcKind, "stage_renamed"))
  {
    const char *pcCode = dc_jget_str(pstD, "project_code");
    const char *pcSid = dc_jget_str(pstD, "stage_id");
    const char *pcName = dc_jget_str(pstD, "name");
    dc_sb_st stKey;
    uint32 u32Idx = 0u;

    if ((NULL == pcName) || ('\0' == pcName[0]))
    {
      pcName = dc_jget_str(pstD, "title");
    }
    if ((NULL == pcCode) || (NULL == pcSid) || (NULL == pcName) || ('\0' == pcName[0]))
    {
      return;
    }
    dc_sb_init(&stKey);
    (void)dc__scope_key(pcCode, pcSid, &stKey);
    if (DM_TRUE == dc_idx_find(&pstS->stStageIdx, stKey.pcData, &u32Idx))
    {
      dc_mem_free(pstS->pstStages[u32Idx].pcTitle);
      pstS->pstStages[u32Idx].pcTitle = dc_strdup(pcName, DC_MEM_TAG_SCOPE);
    }
    dc_sb_free(&stKey);
  }
  return;
}

static dc_err_code_et dc__scope_load(dm_in const char *pcDataDir, dm_out dc__scope_state_st *pstOut,
                                     dm_out dc_error_st *pstErr)
{
  dc_sb_st stRegPath;
  dc_ledger_st stLedger;
  dc_err_code_et eRc = DC_ERR_OK;
  size_t uIdx = 0u;

  dc__scope_state_init(pstOut);
  dc_sb_init(&stRegPath);
  eRc = dc_path_registry(pcDataDir, &stRegPath);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stRegPath);
    return dc_err_set(pstErr, eRc, "failed to build registry path");
  }
  eRc = dc_store_load(stRegPath.pcData, &stLedger, pstErr);
  dc_sb_free(&stRegPath);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut->u64LastSeq = stLedger.u64LastSeq;
  for (uIdx = 0u; uIdx < stLedger.uLen; uIdx++)
  {
    dc__scope_fold_event(pstOut, &stLedger.pstEvents[uIdx]);
  }
  dc_ledger_free(&stLedger);
  return DC_ERR_OK;
}

/* ==========================================================================
 * 内部共享跨模块接口（锁序铁律：短持全局锁后立即释放）
 * ========================================================================== */

void dc_stage_info_init(dm_out dc_stage_info_st *pstInfo)
{
  pstInfo->eStatus = DC_STAGE_ACTIVE;
  dc_sb_init(&pstInfo->stRepoRoot);
  dc_sb_init(&pstInfo->stStageDir);
  return;
}

void dc_stage_info_free(dm_io dc_stage_info_st *pstInfo)
{
  dc_sb_free(&pstInfo->stRepoRoot);
  dc_sb_free(&pstInfo->stStageDir);
  return;
}

dc_err_code_et dc_scope_check_stage(dm_in const dc_ctx_st *pstCtx,
                                    dm_in const dc_stage_ref_st *pstRef,
                                    dm_out dc_stage_info_st *pstOutInfo, dm_out dc_error_st *pstErr)
{
  dc_sb_st stLockPath;
  dc_sb_st stKey;
  dc_lock_guard_st stGuard;
  dc__scope_state_st stState;
  dc_err_code_et eRc = DC_ERR_OK;
  uint32 u32ProjIdx = 0u;
  uint32 u32StIdx = 0u;

  dc_stage_info_init(pstOutInfo);
  if ((NULL == pstRef) || (DM_FALSE == dc_id_valid_scope(pstRef->pcProject)))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid project_code (must match [A-Za-z0-9_-]{1,48})");
  }
  if (DM_FALSE == dc_id_valid_scope(pstRef->pcStageId))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid stage_id (must match [A-Za-z0-9_-]{1,48})");
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stKey);
  (void)dc_path_global_lock(pstCtx->pcDataDir, &stLockPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  dc_sb_free(&stLockPath);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stKey);
    return eRc;
  }
  eRc = dc__scope_load(pstCtx->pcDataDir, &stState, pstErr);
  dc_lock_release(&stGuard);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stKey);
    return eRc;
  }
  if (DM_FALSE == dc_idx_find(&stState.stProjIdx, pstRef->pcProject, &u32ProjIdx))
  {
    dc__scope_state_free(&stState);
    dc_sb_free(&stKey);
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "project not found: %s", pstRef->pcProject);
  }
  (void)dc__scope_key(pstRef->pcProject, pstRef->pcStageId, &stKey);
  if (DM_FALSE == dc_idx_find(&stState.stStageIdx, stKey.pcData, &u32StIdx))
  {
    dc__scope_state_free(&stState);
    dc_sb_free(&stKey);
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "stage not found: %s/%s", pstRef->pcProject,
                      pstRef->pcStageId);
  }
  pstOutInfo->eStatus = stState.pstStages[u32StIdx].eStatus;
  (void)dc_sb_append(&pstOutInfo->stRepoRoot, stState.pstProjs[u32ProjIdx].pcRepoRoot);
  (void)dc_path_stage_dir(pstCtx->pcDataDir, pstRef->pcProject, pstRef->pcStageId,
                          &pstOutInfo->stStageDir);
  dc__scope_state_free(&stState);
  dc_sb_free(&stKey);
  if ((DM_TRUE == pstRef->bRequireActive) && (DC_STAGE_ACTIVE != pstOutInfo->eStatus))
  {
    dc_stage_info_free(pstOutInfo);
    return dc_err_set(pstErr, DC_ERR_CONFLICT, "stage %s/%s is %s (must be ACTIVE for writes)",
                      pstRef->pcProject, pstRef->pcStageId,
                      dc__stage_status_str(pstOutInfo->eStatus));
  }
  return DC_ERR_OK;
}

dc_err_code_et dc_scope_list_project_stages(dm_in const dc_ctx_st *pstCtx,
                                            dm_in const char *pcProject, dm_out dc_sv_st *pstOutIds,
                                            dm_out dc_error_st *pstErr)
{
  dc_sb_st stLockPath;
  dc_lock_guard_st stGuard;
  dc__scope_state_st stState;
  dc_err_code_et eRc = DC_ERR_OK;
  uint32 u32ProjIdx = 0u;
  size_t uIdx = 0u;

  dc_sv_init(pstOutIds);
  if (DM_FALSE == dc_id_valid_scope(pcProject))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid project_code");
  }
  dc_sb_init(&stLockPath);
  (void)dc_path_global_lock(pstCtx->pcDataDir, &stLockPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  dc_sb_free(&stLockPath);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dc__scope_load(pstCtx->pcDataDir, &stState, pstErr);
  dc_lock_release(&stGuard);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dc_idx_find(&stState.stProjIdx, pcProject, &u32ProjIdx))
  {
    dc__scope_state_free(&stState);
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "project not found: %s", pcProject);
  }
  for (uIdx = 0u; uIdx < stState.uStageLen; uIdx++)
  {
    if (0 == strcmp(stState.pstStages[uIdx].pcProject, pcProject))
    {
      (void)dc_sv_push(pstOutIds, stState.pstStages[uIdx].pcStageId);
    }
  }
  dc__scope_state_free(&stState);
  return DC_ERR_OK;
}

/* ==========================================================================
 * 5 个 scope.* 业务动作实现
 * ========================================================================== */

static dc_err_code_et dc__scope_project_create(dm_in const dc_exec_ctx_st *pstExec,
                                               dm_in const dc_json_st *pstArgs,
                                               dm_out dc_json_st **ppstOut,
                                               dm_out dc_error_st *pstErr)
{
  const char *pcCode = dc_jget_project(pstArgs);
  const char *pcName = NULL;
  const char *pcRepo = NULL;
  const dc_jfield_spec_st astSp[] = {
      {"name", DC_JF_STR, &pcName, 1u},
      {"repo_root", DC_JF_OPT_STR, &pcRepo, 0u},
  };
  dc_sb_st stLockPath;
  dc_sb_st stRegPath;
  dc_sb_st stDir;
  dc_lock_guard_st stGuard;
  dc__scope_state_st stState;
  dc_json_st *pstData = NULL;
  uint32 u32Dummy = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if (DM_FALSE == dc_id_valid_scope(pcCode))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid project_code (must match [A-Za-z0-9_-]{1,48})");
  }
  eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stRegPath);
  dc_sb_init(&stDir);
  (void)dc_path_global_lock(pstExec->pstCtx->pcDataDir, &stLockPath);
  (void)dc_path_registry(pstExec->pstCtx->pcDataDir, &stRegPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK != eRc)
  {
    goto cleanup;
  }
  eRc = dc__scope_load(pstExec->pstCtx->pcDataDir, &stState, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_lock_release(&stGuard);
    goto cleanup;
  }
  if (DM_TRUE == dc_idx_find(&stState.stProjIdx, pcCode, &u32Dummy))
  {
    eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "project already exists: %s", pcCode);
  }
  else
  {
    dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcCode, "",
                            "project_created"};
    const dc_jpack_field_st astD[] = {
        DC_JP_S("project_code", pcCode),
        DC_JP_S("name", pcName),
        DC_JP_S("repo_root", (NULL != pcRepo) ? pcRepo : ""),
    };
    (void)dc_sb_appendf(&stDir, "%s/projects/%s/stages", pstExec->pstCtx->pcDataDir, pcCode);
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    pstData = dc_json_new_obj();
    (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
    eRc = dc_store_append(stRegPath.pcData, &stMeta, pstData, &stState.u64LastSeq, pstErr);
    if (DC_ERR_OK == eRc)
    {
      *ppstOut = pstData;
      pstData = NULL;
    }
    dc_json_free(pstData);
  }
  dc__scope_state_free(&stState);
  dc_lock_release(&stGuard);
cleanup:
  dc_sb_free(&stLockPath);
  dc_sb_free(&stRegPath);
  dc_sb_free(&stDir);
  return eRc;
}

static dc_err_code_et dc__scope_project_list(dm_in const dc_exec_ctx_st *pstExec,
                                             dm_out dc_json_st **ppstOut,
                                             dm_out dc_error_st *pstErr)
{
  dc__scope_state_st stState;
  dc_json_st *pstOut = NULL;
  dc_json_st *pstArr = NULL;
  dc_err_code_et eRc = dc__scope_load(pstExec->pstCtx->pcDataDir, &stState, pstErr);
  size_t uIdx = 0u;

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dc_json_new_obj();
  pstArr = dc_json_new_arr();
  for (uIdx = 0u; uIdx < stState.uProjLen; uIdx++)
  {
    const dc__project_st *pstP = &stState.pstProjs[uIdx];
    dc_json_st *pstRow = dc_json_new_obj();
    const dc_jpack_field_st astR[] = {
        DC_JP_S("project_code", pstP->pcCode),
        DC_JP_S("name", pstP->pcName),
        DC_JP_S("repo_root", pstP->pcRepoRoot),
        DC_JP_I("stage_count", (int64)pstP->u32StageCount),
    };
    (void)dc_jpack(pstRow, astR, sizeof(astR) / sizeof(astR[0]));
    (void)dc_json_arr_push(pstArr, pstRow);
  }
  (void)dc_json_obj_set(pstOut, "projects", pstArr);
  dc__scope_state_free(&stState);
  *ppstOut = pstOut;
  return DC_ERR_OK;
}

static dc_err_code_et dc__scope_stage_create(dm_in const dc_exec_ctx_st *pstExec,
                                             dm_in const dc_json_st *pstArgs,
                                             dm_out dc_json_st **ppstOut,
                                             dm_out dc_error_st *pstErr)
{
  const char *pcCode = dc_jget_project(pstArgs);
  const char *pcSid = NULL;
  const char *pcTitle = NULL;
  const dc_jfield_spec_st astSp[] = {
      {"stage_id", DC_JF_STR, &pcSid, 1u},
      {"title", DC_JF_STR, &pcTitle, 1u},
  };
  dc_sb_st stLockPath;
  dc_sb_st stRegPath;
  dc_sb_st stKey;
  dc_sb_st stArcDir;
  dc_lock_guard_st stGuard;
  dc__scope_state_st stState;
  uint32 u32Dummy = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if (DM_FALSE == dc_id_valid_scope(pcCode))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid project_code");
  }
  eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dc_id_valid_scope(pcSid))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid stage_id (must match [A-Za-z0-9_-]{1,48})");
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stRegPath);
  dc_sb_init(&stKey);
  dc_sb_init(&stArcDir);
  (void)dc_path_global_lock(pstExec->pstCtx->pcDataDir, &stLockPath);
  (void)dc_path_registry(pstExec->pstCtx->pcDataDir, &stRegPath);
  (void)dc__scope_key(pcCode, pcSid, &stKey);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__scope_load(pstExec->pstCtx->pcDataDir, &stState, pstErr);
    if (DC_ERR_OK == eRc)
    {
      if (DM_FALSE == dc_idx_find(&stState.stProjIdx, pcCode, &u32Dummy))
      {
        eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "project not found: %s", pcCode);
      }
      else if (DM_TRUE == dc_idx_find(&stState.stStageIdx, stKey.pcData, &u32Dummy))
      {
        eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "stage already exists: %s/%s", pcCode, pcSid);
      }
      else
      {
        dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcCode, pcSid,
                                "stage_created"};
        dc_json_st *pstData = dc_json_new_obj();
        const dc_jpack_field_st astD[] = {
            DC_JP_S("project_code", pcCode),
            DC_JP_S("stage_id", pcSid),
            DC_JP_S("title", pcTitle),
            DC_JP_S("status", "ACTIVE"),
        };
        (void)dc_sb_appendf(&stArcDir, "%s/projects/%s/stages/%s/archives",
                            pstExec->pstCtx->pcDataDir, pcCode, pcSid);
        (void)dm_fs_mkdir_p(stArcDir.pcData, 0755);
        (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
        eRc = dc_store_append(stRegPath.pcData, &stMeta, pstData, &stState.u64LastSeq, pstErr);
        if (DC_ERR_OK == eRc)
        {
          *ppstOut = pstData;
        }
        else
        {
          dc_json_free(pstData);
        }
      }
      dc__scope_state_free(&stState);
    }
    dc_lock_release(&stGuard);
  }
  dc_sb_free(&stLockPath);
  dc_sb_free(&stRegPath);
  dc_sb_free(&stKey);
  dc_sb_free(&stArcDir);
  return eRc;
}

static dc_err_code_et dc__scope_stage_list(dm_in const dc_exec_ctx_st *pstExec,
                                           dm_in const dc_json_st *pstArgs,
                                           dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcCode = dc_jget_project(pstArgs);
  dc__scope_state_st stState;
  dc_json_st *pstOut = NULL;
  dc_json_st *pstArr = NULL;
  uint32 u32Dummy = 0u;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if (DM_FALSE == dc_id_valid_scope(pcCode))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid project_code");
  }
  eRc = dc__scope_load(pstExec->pstCtx->pcDataDir, &stState, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dc_idx_find(&stState.stProjIdx, pcCode, &u32Dummy))
  {
    dc__scope_state_free(&stState);
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "project not found: %s", pcCode);
  }
  pstOut = dc_json_new_obj();
  pstArr = dc_json_new_arr();
  for (uIdx = 0u; uIdx < stState.uStageLen; uIdx++)
  {
    const dc__stage_st *pstSt = &stState.pstStages[uIdx];
    if (0 == strcmp(pstSt->pcProject, pcCode))
    {
      dc_json_st *pstRow = dc_json_new_obj();
      const dc_jpack_field_st astR[] = {
          DC_JP_S("stage_id", pstSt->pcStageId),
          DC_JP_S("title", pstSt->pcTitle),
          DC_JP_S("status", dc__stage_status_str(pstSt->eStatus)),
      };
      (void)dc_jpack(pstRow, astR, sizeof(astR) / sizeof(astR[0]));
      (void)dc_json_arr_push(pstArr, pstRow);
    }
  }
  dc_jset_str(pstOut, "project_code", pcCode);
  (void)dc_json_obj_set(pstOut, "stages", pstArr);
  dc__scope_state_free(&stState);
  *ppstOut = pstOut;
  return DC_ERR_OK;
}

static dc_err_code_et dc__scope_stage_status(dm_in const dc_exec_ctx_st *pstExec,
                                             dm_in const dc_json_st *pstArgs,
                                             dm_out dc_json_st **ppstOut,
                                             dm_out dc_error_st *pstErr)
{
  const char *pcCode = dc_jget_project(pstArgs);
  const char *pcSid = NULL;
  const char *pcStatus = NULL;
  dc_stage_status_et eNewSt = DC_STAGE_ACTIVE;
  const dc_jfield_spec_st astSp[] = {
      {"stage_id", DC_JF_STR, &pcSid, 1u},
      {"status", DC_JF_STR, &pcStatus, 1u},
  };
  dc_sb_st stLockPath;
  dc_sb_st stRegPath;
  dc_sb_st stKey;
  dc_lock_guard_st stGuard;
  dc__scope_state_st stState;
  uint32 u32Dummy = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if (DM_FALSE == dc_id_valid_scope(pcCode))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid project_code");
  }
  eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((DM_FALSE == dc_id_valid_scope(pcSid)) ||
      (DM_FALSE == dc__stage_status_parse(pcStatus, &eNewSt)))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid stage_id or status (ACTIVE/LOCKED/ARCHIVED)");
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stRegPath);
  dc_sb_init(&stKey);
  (void)dc_path_global_lock(pstExec->pstCtx->pcDataDir, &stLockPath);
  (void)dc_path_registry(pstExec->pstCtx->pcDataDir, &stRegPath);
  (void)dc__scope_key(pcCode, pcSid, &stKey);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__scope_load(pstExec->pstCtx->pcDataDir, &stState, pstErr);
    if (DC_ERR_OK == eRc)
    {
      if (DM_FALSE == dc_idx_find(&stState.stStageIdx, stKey.pcData, &u32Dummy))
      {
        eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "stage not found: %s/%s", pcCode, pcSid);
      }
      else
      {
        dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcCode, pcSid,
                                "stage_status"};
        dc_json_st *pstData = dc_json_new_obj();
        const dc_jpack_field_st astD[] = {
            DC_JP_S("project_code", pcCode),
            DC_JP_S("stage_id", pcSid),
            DC_JP_S("status", dc__stage_status_str(eNewSt)),
        };
        (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
        eRc = dc_store_append(stRegPath.pcData, &stMeta, pstData, &stState.u64LastSeq, pstErr);
        if (DC_ERR_OK == eRc)
        {
          *ppstOut = pstData;
        }
        else
        {
          dc_json_free(pstData);
        }
      }
      dc__scope_state_free(&stState);
    }
    dc_lock_release(&stGuard);
  }
  dc_sb_free(&stLockPath);
  dc_sb_free(&stRegPath);
  dc_sb_free(&stKey);
  return eRc;
}

static dc_err_code_et dc__scope_stage_rename(dm_in const dc_exec_ctx_st *pstExec,
                                             dm_in const dc_json_st *pstArgs,
                                             dm_out dc_json_st **ppstOut,
                                             dm_out dc_error_st *pstErr)
{
  const char *pcCode = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  const char *pcName = dc_jget_str(pstArgs, "name");
  dc_sb_st stLockPath;
  dc_sb_st stRegPath;
  dc_sb_st stKey;
  dc_lock_guard_st stGuard;
  dc__scope_state_st stState;
  uint32 u32Dummy = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pcName) || ('\0' == pcName[0]))
  {
    pcName = dc_jget_str(pstArgs, "title");
  }
  if ((DM_FALSE == dc_id_valid_scope(pcCode)) || (DM_FALSE == dc_id_valid_scope(pcSid)))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid project_code or stage_id");
  }
  if ((NULL == pcName) || (0u == dc_utf8_trimmed_count(pcName)))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "stage name is required");
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stRegPath);
  dc_sb_init(&stKey);
  (void)dc_path_global_lock(pstExec->pstCtx->pcDataDir, &stLockPath);
  (void)dc_path_registry(pstExec->pstCtx->pcDataDir, &stRegPath);
  (void)dc__scope_key(pcCode, pcSid, &stKey);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__scope_load(pstExec->pstCtx->pcDataDir, &stState, pstErr);
    if (DC_ERR_OK == eRc)
    {
      if (DM_FALSE == dc_idx_find(&stState.stStageIdx, stKey.pcData, &u32Dummy))
      {
        eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "stage not found: %s/%s", pcCode, pcSid);
      }
      else
      {
        dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcCode, pcSid,
                                "stage_renamed"};
        dc_json_st *pstData = dc_json_new_obj();
        char *pcSafeName = dc_strdup_utf8_trunc(pcName, 128u, DC_MEM_TAG_SCOPE);
        const dc_jpack_field_st astD[] = {
            DC_JP_S("project_code", pcCode),
            DC_JP_S("stage_id", pcSid),
            DC_JP_S("name", (NULL != pcSafeName) ? pcSafeName : ""),
            DC_JP_S("title", (NULL != pcSafeName) ? pcSafeName : ""),
        };
        (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
        dc_mem_free(pcSafeName);
        eRc = dc_store_append(stRegPath.pcData, &stMeta, pstData, &stState.u64LastSeq, pstErr);
        if (DC_ERR_OK == eRc)
        {
          *ppstOut = pstData;
        }
        else
        {
          dc_json_free(pstData);
        }
      }
      dc__scope_state_free(&stState);
    }
    dc_lock_release(&stGuard);
  }
  dc_sb_free(&stLockPath);
  dc_sb_free(&stRegPath);
  dc_sb_free(&stKey);
  return eRc;
}

static dc_json_st *dc__scope_build_stage_stat(dm_in const dc_ctx_st *pstCtx,
                                              dm_in const dc__stage_st *pstSt)
{
  dc_sb_st stDir;
  dc_json_st *pstRow = dc_json_new_obj();
  uint32 u32Docs = 0u;
  uint32 u32OpenThr = 0u;
  uint32 u32Cases = 0u;
  uint32 u32CasesApp = 0u;
  uint32 u32IssOpen = 0u;
  uint32 u32IssTot = 0u;

  dc_sb_init(&stDir);
  (void)dc_path_stage_dir(pstCtx->pcDataDir, pstSt->pcProject, pstSt->pcStageId, &stDir);
  (void)dc_doc_stage_stats(stDir.pcData, &u32Docs, &u32OpenThr);
  (void)dc_tc_stage_stats(stDir.pcData, &u32Cases, &u32CasesApp);
  (void)dc_tracker_stage_stats(stDir.pcData, &u32IssOpen, &u32IssTot);
  dc_sb_free(&stDir);

  {
    const dc_jpack_field_st astF[] = {
        DC_JP_S("stage_id", pstSt->pcStageId),
        DC_JP_S("title", pstSt->pcTitle),
        DC_JP_S("name", pstSt->pcTitle),
        DC_JP_S("status", dc__stage_status_str(pstSt->eStatus)),
        DC_JP_I("docs_total", (int64)u32Docs),
        DC_JP_I("open_threads", (int64)u32OpenThr),
        DC_JP_I("cases_total", (int64)u32Cases),
        DC_JP_I("cases_approved", (int64)u32CasesApp),
        DC_JP_I("issues_open", (int64)u32IssOpen),
        DC_JP_I("issues_total", (int64)u32IssTot),
    };
    (void)dc_jpack(pstRow, astF, sizeof(astF) / sizeof(astF[0]));
  }
  return pstRow;
}

static void dc__scope_attach_summary_field(dm_io dc_json_st *pstOut, dm_in const char *pcField,
                                           dm_io dc_json_st *pstSubResp)
{
  const dc_json_st *pstArr = (NULL != pstSubResp) ? dc_json_obj_get(pstSubResp, pcField) : NULL;

  (void)dc_json_obj_set(pstOut, pcField,
                        (NULL != pstArr) ? dc_json_clone(pstArr) : dc_json_new_arr());
  dc_json_free(pstSubResp);
  return;
}

static dc_err_code_et dc__scope_bootstrap_selected(dm_in const dc_exec_ctx_st *pstExec,
                                                   dm_in const char *pcProj,
                                                   dm_in const char *pcSid,
                                                   dm_io dc_json_st *pstOut,
                                                   dm_out dc_error_st *pstErr)
{
  dc_json_st *pstSubArgs = dc_json_new_obj();
  dc_json_st *pstResp = NULL;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_jset_str(pstSubArgs, "project_code", pcProj);
  dc_jset_str(pstSubArgs, "stage_id", pcSid);

  eRc = dc_mod_doc_dispatch(pstExec, "doc.list", pstSubArgs, &pstResp, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstSubArgs);
    return eRc;
  }
  dc__scope_attach_summary_field(pstOut, "docs", pstResp);
  pstResp = NULL;

  eRc = dc_mod_tc_dispatch(pstExec, "tc.list", pstSubArgs, &pstResp, pstErr);
  if (DC_ERR_OK == eRc)
  {
    dc__scope_attach_summary_field(pstOut, "cases", pstResp);
    pstResp = NULL;
    eRc = dc_mod_tc_dispatch(pstExec, "tc.run_list", pstSubArgs, &pstResp, pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    dc__scope_attach_summary_field(pstOut, "runs", pstResp);
    pstResp = NULL;
    eRc = dc_mod_tracker_dispatch(pstExec, "tracker.list", pstSubArgs, &pstResp, pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    dc__scope_attach_summary_field(pstOut, "issues", pstResp);
    dc_jset_str(pstOut, "project_code", pcProj);
    dc_jset_str(pstOut, "stage_id", pcSid);
  }
  dc_json_free(pstSubArgs);
  return eRc;
}

static dc_err_code_et dc__scope_bootstrap(dm_in const dc_exec_ctx_st *pstExec,
                                          dm_in const dc_json_st *pstArgs,
                                          dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  dc_sb_st stLockPath;
  dc_lock_guard_st stGuard;
  dc__scope_state_st stState;
  dc_json_st *pstOut = NULL;
  dc_json_st *pstProjs = NULL;
  size_t uP = 0u;
  size_t uS = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stLockPath);
  (void)dc_path_global_lock(pstExec->pstCtx->pcDataDir, &stLockPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  dc_sb_free(&stLockPath);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dc__scope_load(pstExec->pstCtx->pcDataDir, &stState, pstErr);
  dc_lock_release(&stGuard);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dc_json_new_obj();
  pstProjs = dc_json_new_arr();
  for (uP = 0u; uP < stState.uProjLen; uP++)
  {
    const dc__project_st *pstP = &stState.pstProjs[uP];
    dc_json_st *pstPRow = dc_json_new_obj();
    dc_json_st *pstStages = dc_json_new_arr();
    for (uS = 0u; uS < stState.uStageLen; uS++)
    {
      if (0 == strcmp(stState.pstStages[uS].pcProject, pstP->pcCode))
      {
        (void)dc_json_arr_push(pstStages,
                               dc__scope_build_stage_stat(pstExec->pstCtx, &stState.pstStages[uS]));
      }
    }
    {
      const dc_jpack_field_st astF[] = {
          DC_JP_S("project_code", pstP->pcCode),
          DC_JP_S("name", pstP->pcName),
          DC_JP_S("repo_root", pstP->pcRepoRoot),
          DC_JP_I("stage_count", (int64)pstP->u32StageCount),
          DC_JP_J("stages", pstStages),
      };
      (void)dc_jpack(pstPRow, astF, sizeof(astF) / sizeof(astF[0]));
    }
    (void)dc_json_arr_push(pstProjs, pstPRow);
  }
  (void)dc_json_obj_set(pstOut, "projects", pstProjs);
  dc__scope_state_free(&stState);

  if ((NULL != pcProj) && ('\0' != pcProj[0]) && (NULL != pcSid) && ('\0' != pcSid[0]))
  {
    eRc = dc__scope_bootstrap_selected(pstExec, pcProj, pcSid, pstOut, pstErr);
    if (DC_ERR_OK != eRc)
    {
      dc_json_free(pstOut);
      return eRc;
    }
  }
  *ppstOut = pstOut;
  return DC_ERR_OK;
}

dc_err_code_et dc_mod_scope_dispatch(dm_in const dc_exec_ctx_st *pstExec,
                                     dm_in const char *pcAction, dm_in const dc_json_st *pstArgs,
                                     dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  if (0 == strcmp(pcAction, "scope.project_create"))
  {
    return dc__scope_project_create(pstExec, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcAction, "scope.project_list"))
  {
    return dc__scope_project_list(pstExec, ppstOut, pstErr);
  }
  if (0 == strcmp(pcAction, "scope.stage_create"))
  {
    return dc__scope_stage_create(pstExec, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcAction, "scope.stage_list"))
  {
    return dc__scope_stage_list(pstExec, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcAction, "scope.stage_status"))
  {
    return dc__scope_stage_status(pstExec, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcAction, "scope.stage_rename"))
  {
    return dc__scope_stage_rename(pstExec, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcAction, "scope.bootstrap"))
  {
    return dc__scope_bootstrap(pstExec, pstArgs, ppstOut, pstErr);
  }
  return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "unknown scope action: %s", pcAction);
}
