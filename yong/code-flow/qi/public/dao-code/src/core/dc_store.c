/**
 ******************************************************************************
 * @file    dc_store.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   分片 JSONL 只追加存储（dm_flock + dm_fs_append_line）与 256 槽红黑树索引池。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <string.h> /* strcmp / memset / memchr */

/* ==========================================================================
 * 1. 256 槽稳定分块红黑树索引池（O(log N)，节点地址永不漂移）
 * ========================================================================== */

void dc_idx_init(dm_out dc_idx_st *pstIdx)
{
  if (NULL == pstIdx)
  {
    return;
  }
  pstIdx->stRoot.pstNode = NULL;
  pstIdx->ppstChunks = NULL;
  pstIdx->uChunkLen = 0u;
  pstIdx->uChunkCap = 0u;
  pstIdx->uCount = 0u;
  return;
}

void dc_idx_free(dm_io dc_idx_st *pstIdx)
{
  size_t uC = 0u;

  if (NULL == pstIdx)
  {
    return;
  }
  for (uC = 0u; uC < pstIdx->uChunkLen; uC++)
  {
    dc_idx_chunk_st *pstChunk = pstIdx->ppstChunks[uC];
    uint32 u32S = 0u;
    for (u32S = 0u; u32S < pstChunk->u32Used; u32S++)
    {
      dc_mem_free(pstChunk->astSlots[u32S].pcKey);
    }
    dc_mem_free(pstChunk);
  }
  dc_mem_free(pstIdx->ppstChunks);
  dc_idx_init(pstIdx);
  return;
}

static dc_idx_entry_st *dc__idx_alloc_slot(dm_io dc_idx_st *pstIdx)
{
  dc_idx_chunk_st *pstChunk = NULL;

  if ((0u == pstIdx->uChunkLen) ||
      (pstIdx->ppstChunks[pstIdx->uChunkLen - 1u]->u32Used >= DC_IDX_CHUNK_CAP))
  {
    if (pstIdx->uChunkLen >= pstIdx->uChunkCap)
    {
      size_t uCap = (0u == pstIdx->uChunkCap) ? 4u : (pstIdx->uChunkCap * 2u);
      dc_idx_chunk_st **ppstNew = (dc_idx_chunk_st **)dc_mem_realloc(
          pstIdx->ppstChunks, uCap * sizeof(dc_idx_chunk_st *), DC_MEM_TAG_STORE);
      if (NULL == ppstNew)
      {
        return NULL;
      }
      pstIdx->ppstChunks = ppstNew;
      pstIdx->uChunkCap = uCap;
    }
    pstChunk = (dc_idx_chunk_st *)dc_mem_calloc(1u, sizeof(dc_idx_chunk_st), DC_MEM_TAG_STORE);
    if (NULL == pstChunk)
    {
      return NULL;
    }
    pstIdx->ppstChunks[pstIdx->uChunkLen++] = pstChunk;
  }
  pstChunk = pstIdx->ppstChunks[pstIdx->uChunkLen - 1u];
  return &pstChunk->astSlots[pstChunk->u32Used++];
}

bool_t dc_idx_find(dm_in const dc_idx_st *pstIdx, dm_in const char *pcKey,
                   dm_out uint32 *pu32ValOut)
{
  dm_rb_node_st *pstCur = NULL;

  if ((NULL == pstIdx) || (NULL == pcKey))
  {
    return DM_FALSE;
  }
  pstCur = pstIdx->stRoot.pstNode;
  while (NULL != pstCur)
  {
    const dc_idx_entry_st *pstE = DM_RB_ENTRY(pstCur, dc_idx_entry_st, stNode);
    int iCmp = strcmp(pcKey, pstE->pcKey);
    if (0 == iCmp)
    {
      if (NULL != pu32ValOut)
      {
        *pu32ValOut = pstE->u32Val;
      }
      return DM_TRUE;
    }
    pstCur = (iCmp < 0) ? pstCur->pstLeft : pstCur->pstRight;
  }
  return DM_FALSE;
}

static dc_err_code_et dc__idx_put(dm_io dc_idx_st *pstIdx, dm_in const char *pcKey,
                                  dm_in uint32 u32Val, dm_in bool_t bOverwrite,
                                  dm_out bool_t *pbInsertedOut)
{
  dm_rb_node_st **ppstLink = NULL;
  dm_rb_node_st *pstParent = NULL;
  dc_idx_entry_st *pstSlot = NULL;
  char *pcCopy = NULL;

  if (NULL != pbInsertedOut)
  {
    *pbInsertedOut = DM_FALSE;
  }
  if ((NULL == pstIdx) || (NULL == pcKey))
  {
    return DC_ERR_ARGS;
  }
  ppstLink = &pstIdx->stRoot.pstNode;
  while (NULL != *ppstLink)
  {
    dc_idx_entry_st *pstE = DM_RB_ENTRY(*ppstLink, dc_idx_entry_st, stNode);
    int iCmp = strcmp(pcKey, pstE->pcKey);
    pstParent = *ppstLink;
    if (0 == iCmp)
    {
      if (DM_TRUE == bOverwrite)
      {
        pstE->u32Val = u32Val;
      }
      return DC_ERR_OK;
    }
    ppstLink = (iCmp < 0) ? &(*ppstLink)->pstLeft : &(*ppstLink)->pstRight;
  }
  pcCopy = dc_strdup(pcKey, DC_MEM_TAG_STORE);
  if (NULL == pcCopy)
  {
    return DC_ERR_IO;
  }
  pstSlot = dc__idx_alloc_slot(pstIdx);
  if (NULL == pstSlot)
  {
    dc_mem_free(pcCopy);
    return DC_ERR_IO;
  }
  pstSlot->pcKey = pcCopy;
  pstSlot->u32Val = u32Val;
  dm_rb_link_node(&pstSlot->stNode, pstParent, ppstLink);
  dm_rb_insert_color(&pstSlot->stNode, &pstIdx->stRoot);
  pstIdx->uCount++;
  if (NULL != pbInsertedOut)
  {
    *pbInsertedOut = DM_TRUE;
  }
  return DC_ERR_OK;
}

dc_err_code_et dc_idx_insert(dm_io dc_idx_st *pstIdx, dm_in const char *pcKey, dm_in uint32 u32Val,
                             dm_out bool_t *pbInsertedOut)
{
  return dc__idx_put(pstIdx, pcKey, u32Val, DM_FALSE, pbInsertedOut);
}

dc_err_code_et dc_idx_upsert(dm_io dc_idx_st *pstIdx, dm_in const char *pcKey, dm_in uint32 u32Val)
{
  return dc__idx_put(pstIdx, pcKey, u32Val, DM_TRUE, NULL);
}

/* ==========================================================================
 * 2. 分片 JSONL 账本加载（去重树）与只追加落盘
 * ========================================================================== */

void dc_ledger_init(dm_out dc_ledger_st *pstL)
{
  if (NULL == pstL)
  {
    return;
  }
  memset(pstL, 0, sizeof(*pstL));
  dc_idx_init(&pstL->stEvDedup);
  return;
}

void dc_ledger_free(dm_io dc_ledger_st *pstL)
{
  size_t uIdx = 0u;

  if (NULL == pstL)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstL->uLen; uIdx++)
  {
    dc_event_st *pstE = &pstL->pstEvents[uIdx];
    dc_mem_free(pstE->pcEvId);
    dc_mem_free(pstE->pcDevice);
    dc_mem_free(pstE->pcActor);
    dc_mem_free(pstE->pcProject);
    dc_mem_free(pstE->pcStageId);
    dc_mem_free(pstE->pcKind);
    dc_json_free(pstE->pstData);
  }
  dc_mem_free(pstL->pstEvents);
  dc_idx_free(&pstL->stEvDedup);
  memset(pstL, 0, sizeof(*pstL));
  return;
}

static dc_err_code_et dc__ledger_push_line(dm_io dc_ledger_st *pstL, dm_in const char *pcLine,
                                           dm_in size_t uLen, dm_out dc_error_st *pstErr)
{
  dc_json_st *pstObj = NULL;
  const dc_json_st *pstData = NULL;
  const char *pcEvId = NULL;
  const char *pcKind = NULL;
  dc_event_st *pstEv = NULL;
  dc_err_code_et eRc = DC_ERR_OK;

  if (uLen > DC_MAX_EVENT_BYTES)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "ledger event exceeds 512 KiB limit");
  }
  eRc = dc_json_parse(pcLine, uLen, &pstObj, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DC_JSON_OBJ != pstObj->eType)
  {
    dc_json_free(pstObj);
    return dc_err_set(pstErr, DC_ERR_IO, "ledger line is not a JSON object");
  }
  pcEvId = dc_jget_str(pstObj, "ev_id");
  pcKind = dc_jget_str(pstObj, "kind");
  pstData = dc_json_obj_get(pstObj, "data");
  if ((NULL == pcEvId) || (NULL == pcKind) || (NULL == pstData) || (DC_JSON_OBJ != pstData->eType))
  {
    dc_json_free(pstObj);
    return dc_err_set(pstErr, DC_ERR_IO, "ledger event missing required envelope fields");
  }
  {
    uint64 u64Seq = (uint64)dc_jget_int(pstObj, "seq", 0);
    if (u64Seq > pstL->u64LastSeq)
    {
      pstL->u64LastSeq = u64Seq;
    }
    bool_t bInserted = DM_FALSE;
    eRc = dc_idx_insert(&pstL->stEvDedup, pcEvId, (uint32)pstL->uLen, &bInserted);
    if (DC_ERR_OK != eRc)
    {
      dc_json_free(pstObj);
      return dc_err_set(pstErr, DC_ERR_IO, "out of memory indexing ledger event");
    }
    if (DM_FALSE == bInserted)
    {
      dc_json_free(pstObj);
      return DC_ERR_OK;
    }
    if (pstL->uLen >= pstL->uCap)
    {
      size_t uCap = (0u == pstL->uCap) ? 16u : (pstL->uCap * 2u);
      dc_event_st *pstNew = (dc_event_st *)dc_mem_realloc(
          pstL->pstEvents, uCap * sizeof(dc_event_st), DC_MEM_TAG_STORE);
      if (NULL == pstNew)
      {
        dc_json_free(pstObj);
        return dc_err_set(pstErr, DC_ERR_IO, "out of memory loading ledger");
      }
      pstL->pstEvents = pstNew;
      pstL->uCap = uCap;
    }
    pstEv = &pstL->pstEvents[pstL->uLen++];
    memset(pstEv, 0, sizeof(*pstEv));
    pstEv->u64Seq = u64Seq;
    pstEv->pcEvId = dc_strdup(pcEvId, DC_MEM_TAG_STORE);
    pstEv->i64Ts = dc_jget_int(pstObj, "ts", 0);
    pstEv->pcDevice = dc_strdup(dc_jget_str(pstObj, "device"), DC_MEM_TAG_STORE);
    pstEv->pcActor = dc_strdup(dc_jget_str(pstObj, "actor"), DC_MEM_TAG_STORE);
    pstEv->pcProject = dc_strdup(dc_jget_str(pstObj, "project"), DC_MEM_TAG_STORE);
    pstEv->pcStageId = dc_strdup(dc_jget_str(pstObj, "stage_id"), DC_MEM_TAG_STORE);
    pstEv->pcKind = dc_strdup(pcKind, DC_MEM_TAG_STORE);
    pstEv->pstData = dc_json_clone(pstData);
  }
  dc_json_free(pstObj);
  return DC_ERR_OK;
}

dc_err_code_et dc_store_load(dm_in const char *pcPath, dm_out dc_ledger_st *pstOut,
                             dm_out dc_error_st *pstErr)
{
  char *pcBuf = NULL;
  size_t uLen = 0u;
  size_t uPos = 0u;
  int iRc = 0;

  dc_ledger_init(pstOut);
  iRc = dm_fs_read_file(pcPath, 0u, &pcBuf, &uLen);
  if (DM_NOT_FOUND == iRc)
  {
    return DC_ERR_OK;
  }
  if (DM_OK != iRc)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to read ledger: %s", pcPath);
  }
  while (uPos < uLen)
  {
    size_t uLineStart = uPos;
    size_t uLineEnd = uPos;
    while ((uLineEnd < uLen) && ('\n' != pcBuf[uLineEnd]))
    {
      uLineEnd++;
    }
    uPos = (uLineEnd < uLen) ? (uLineEnd + 1u) : uLen;
    while ((uLineEnd > uLineStart) && ('\r' == pcBuf[uLineEnd - 1u]))
    {
      uLineEnd--;
    }
    if (uLineEnd > uLineStart)
    {
      dc_err_code_et eRc =
          dc__ledger_push_line(pstOut, pcBuf + uLineStart, uLineEnd - uLineStart, pstErr);
      if (DC_ERR_OK != eRc)
      {
        dm_free(pcBuf);
        dc_ledger_free(pstOut);
        return eRc;
      }
    }
  }
  dm_free(pcBuf);
  return DC_ERR_OK;
}

dc_err_code_et dc_store_append(dm_in const char *pcPath, dm_in const dc_ev_meta_st *pstMeta,
                               dm_in const dc_json_st *pstData, dm_io uint64 *pu64LastSeq,
                               dm_out dc_error_st *pstErr)
{
  dc_json_st *pstEnv = NULL;
  dc_sb_st stEvId;
  dc_sb_st stLine;
  uint64 u64NextSeq = (NULL != pu64LastSeq) ? (*pu64LastSeq + 1u) : 1u;
  dc_err_code_et eRc = DC_ERR_OK;
  int iFsRc = 0;

  dc_sb_init(&stEvId);
  dc_sb_init(&stLine);
  eRc = dc_gen_id("EV", pstMeta->pcDevice, &stEvId);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stEvId);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to generate event id");
  }
  pstEnv = dc_json_new_obj();
  if (NULL == pstEnv)
  {
    dc_sb_free(&stEvId);
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating event");
  }
  {
    const dc_jpack_field_st astEnv[] = {
        DC_JP_I("seq", (int64)u64NextSeq),        DC_JP_S("ev_id", stEvId.pcData),
        DC_JP_I("ts", dc_plat_now_ms()),          DC_JP_S("device", pstMeta->pcDevice),
        DC_JP_S("actor", pstMeta->pcActor),       DC_JP_OS("project", pstMeta->pcProject),
        DC_JP_OS("stage_id", pstMeta->pcStageId), DC_JP_S("kind", pstMeta->pcKind),
        DC_JP_J("data", dc_json_clone(pstData)),
    };
    eRc = dc_jpack(pstEnv, astEnv, sizeof(astEnv) / sizeof(astEnv[0]));
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_json_serialize(pstEnv, DM_FALSE, &stLine);
  }
  dc_json_free(pstEnv);
  dc_sb_free(&stEvId);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stLine);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to serialize event");
  }
  if (stLine.uLen > DC_MAX_EVENT_BYTES)
  {
    dc_sb_free(&stLine);
    return dc_err_set(pstErr, DC_ERR_ARGS, "event payload exceeds 512 KiB limit");
  }
  if ((NULL != memchr(stLine.pcData, '\n', stLine.uLen)) ||
      (NULL != memchr(stLine.pcData, '\r', stLine.uLen)))
  {
    dc_sb_free(&stLine);
    return dc_err_set(pstErr, DC_ERR_IO, "serialized event contains raw newline");
  }
  iFsRc = dm_fs_append_line(pcPath, stLine.pcData, stLine.uLen);
  dc_sb_free(&stLine);
  if (DM_OK != iFsRc)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to append event to %s", pcPath);
  }
  if (NULL != pu64LastSeq)
  {
    *pu64LastSeq = u64NextSeq;
  }
  return DC_ERR_OK;
}

dc_json_st *dc_event_to_json(dm_in const dc_event_st *pstEv)
{
  dc_json_st *pstObj = NULL;

  if (NULL == pstEv)
  {
    return NULL;
  }
  pstObj = dc_json_new_obj();
  if (NULL == pstObj)
  {
    return NULL;
  }
  {
    const dc_jpack_field_st astF[] = {
        DC_JP_I("seq", (int64)pstEv->u64Seq),
        DC_JP_S("ev_id", pstEv->pcEvId),
        DC_JP_I("ts", pstEv->i64Ts),
        DC_JP_S("device", pstEv->pcDevice),
        DC_JP_S("actor", pstEv->pcActor),
        DC_JP_OS("project", pstEv->pcProject),
        DC_JP_OS("stage_id", pstEv->pcStageId),
        DC_JP_S("kind", pstEv->pcKind),
        DC_JP_J("data", dc_json_clone(pstEv->pstData)),
    };
    if (DC_ERR_OK != dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0])))
    {
      dc_json_free(pstObj);
      return NULL;
    }
  }
  return pstObj;
}

dc_err_code_et dc_store_append_inbound(dm_in const char *pcPath, dm_in const dc_json_st *pstEvObj,
                                       dm_io dc_ledger_st *pstLedger, dm_out bool_t *pbAcceptedOut,
                                       dm_out dc_error_st *pstErr)
{
  const char *pcEvId = NULL;
  const char *pcKind = NULL;
  const char *pcDev = NULL;
  const char *pcActor = NULL;
  const char *pcProj = NULL;
  const char *pcStage = NULL;
  const dc_json_st *pstData = NULL;
  int64 i64Ts = 0;
  dc_json_st *pstEnv = NULL;
  dc_sb_st stLine;
  uint64 u64NextSeq = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if (NULL != pbAcceptedOut)
  {
    *pbAcceptedOut = DM_FALSE;
  }
  if ((NULL == pcPath) || (NULL == pstEvObj) || (DC_JSON_OBJ != pstEvObj->eType) ||
      (NULL == pstLedger))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid inbound event object");
  }
  {
    const dc_jfield_spec_st astSpec[] = {
        {"ev_id", DC_JF_STR, &pcEvId, 1u},       {"kind", DC_JF_STR, &pcKind, 1u},
        {"ts", DC_JF_INT, &i64Ts, 0u},           {"device", DC_JF_STR, &pcDev, 1u},
        {"actor", DC_JF_STR, &pcActor, 1u},      {"data", DC_JF_OBJ, &pstData, 0u},
        {"project", DC_JF_OPT_STR, &pcProj, 0u}, {"stage_id", DC_JF_OPT_STR, &pcStage, 0u},
    };
    eRc = dc_jextract(pstEvObj, astSpec, sizeof(astSpec) / sizeof(astSpec[0]), pstErr);
    if (DC_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  if (DM_TRUE == dc_idx_find(&pstLedger->stEvDedup, pcEvId, NULL))
  {
    return DC_ERR_OK;
  }
  u64NextSeq = pstLedger->u64LastSeq + 1u;
  pstEnv = dc_json_new_obj();
  if (NULL == pstEnv)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating inbound event");
  }
  {
    const dc_jpack_field_st astEnv[] = {
        DC_JP_I("seq", (int64)u64NextSeq),
        DC_JP_S("ev_id", pcEvId),
        DC_JP_I("ts", i64Ts),
        DC_JP_S("device", pcDev),
        DC_JP_S("actor", pcActor),
        DC_JP_OS("project", pcProj),
        DC_JP_OS("stage_id", pcStage),
        DC_JP_S("kind", pcKind),
        DC_JP_J("data", dc_json_clone(pstData)),
    };
    eRc = dc_jpack(pstEnv, astEnv, sizeof(astEnv) / sizeof(astEnv[0]));
  }
  dc_sb_init(&stLine);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_json_serialize(pstEnv, DM_FALSE, &stLine);
  }
  dc_json_free(pstEnv);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stLine);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to serialize inbound event");
  }
  if (stLine.uLen > DC_MAX_EVENT_BYTES)
  {
    dc_sb_free(&stLine);
    return dc_err_set(pstErr, DC_ERR_ARGS, "inbound event exceeds 512 KiB limit");
  }
  if ((NULL != memchr(stLine.pcData, '\n', stLine.uLen)) ||
      (NULL != memchr(stLine.pcData, '\r', stLine.uLen)))
  {
    dc_sb_free(&stLine);
    return dc_err_set(pstErr, DC_ERR_ARGS, "inbound event contains raw newline");
  }
  if (DM_OK != dm_fs_append_line(pcPath, stLine.pcData, stLine.uLen))
  {
    dc_sb_free(&stLine);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to append inbound event to %s", pcPath);
  }
  dc_sb_free(&stLine);
  {
    bool_t bIdxIns = DM_FALSE;
    eRc = dc_idx_insert(&pstLedger->stEvDedup, pcEvId, (uint32)u64NextSeq, &bIdxIns);
    if (DC_ERR_OK != eRc)
    {
      return dc_err_set(pstErr, DC_ERR_IO, "out of memory indexing inbound event");
    }
  }
  pstLedger->u64LastSeq = u64NextSeq;
  if (NULL != pbAcceptedOut)
  {
    *pbAcceptedOut = DM_TRUE;
  }
  return DC_ERR_OK;
}

/* ==========================================================================
 * 3. 进程级文件排他锁与分片路径构造
 * ========================================================================== */

dc_err_code_et dc_lock_acquire(dm_in const char *pcLockPath, dm_out dc_lock_guard_st *pstGuard,
                               dm_out dc_error_st *pstErr)
{
  int iRc = 0;

  pstGuard->pstLock = NULL;
  iRc = dm_flock_open(pcLockPath, &pstGuard->pstLock);
  if (DM_OK != iRc)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to open lock file: %s", pcLockPath);
  }
  iRc = dm_flock_lock(pstGuard->pstLock, DM_FLOCK_EXCLUSIVE, DC_LOCK_TIMEOUT_MS);
  if (DM_OK != iRc)
  {
    dm_flock_close(pstGuard->pstLock);
    pstGuard->pstLock = NULL;
    return dc_err_set(pstErr, DC_ERR_IO, "lock timeout or error on: %s", pcLockPath);
  }
  return DC_ERR_OK;
}

void dc_lock_release(dm_io dc_lock_guard_st *pstGuard)
{
  if ((NULL == pstGuard) || (NULL == pstGuard->pstLock))
  {
    return;
  }
  (void)dm_flock_unlock(pstGuard->pstLock);
  dm_flock_close(pstGuard->pstLock);
  pstGuard->pstLock = NULL;
  return;
}

dc_err_code_et dc_path_registry(dm_in const char *pcDataDir, dm_out dc_sb_st *pstOut)
{
  return dc_plat_path_join(pstOut, pcDataDir, "registry.jsonl");
}

dc_err_code_et dc_path_global_lock(dm_in const char *pcDataDir, dm_out dc_sb_st *pstOut)
{
  return dc_plat_path_join(pstOut, pcDataDir, ".lock");
}

dc_err_code_et dc_path_stage_dir(dm_in const char *pcDataDir, dm_in const char *pcProject,
                                 dm_in const char *pcStageId, dm_out dc_sb_st *pstOut)
{
  dc_sb_st stRel;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stRel);
  eRc = dc_sb_appendf(&stRel, "projects/%s/stages/%s", pcProject, pcStageId);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_plat_path_join(pstOut, pcDataDir, stRel.pcData);
  }
  dc_sb_free(&stRel);
  return eRc;
}

dc_err_code_et dc_path_stage_file(dm_in const char *pcStageDir, dm_in const char *pcFileName,
                                  dm_out dc_sb_st *pstOut)
{
  return dc_plat_path_join(pstOut, pcStageDir, pcFileName);
}
