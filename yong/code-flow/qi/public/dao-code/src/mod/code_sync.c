/**
 ******************************************************************************
 * @file    code_sync.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   双机权威台账同步（DM dm_link + DM_LINK_PROTO_TLS mTLS，独占 dm_default_loop）。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/link.h>
#include <dm/link_tls.h>
#include <dm/mem.h>

#include <signal.h> /* SIGINT / SIGTERM */
#include <stdio.h>  /* printf / fflush / snprintf */
#include <string.h> /* strcmp / strlen / memcpy / memset */

#define DC__SYNC_FRAME_MAX ((size_t)1024u * 1024u)
#define DC__SYNC_BATCH_MAX_BYTES ((size_t)512u * 1024u)
#define DC__SYNC_PUSH_BUDGET ((size_t)440u * 1024u)
#define DC__SYNC_BATCH_MAX_COUNT 200u
#define DC__SYNC_BLOB_CHUNK_MAX ((size_t)256u * 1024u)
#define DC__SYNC_MAX_BLOB_FILE ((size_t)16u * 1024u * 1024u)
#define DC__SYNC_DEFAULT_TIMEOUT_MS 10000u

/* ==========================================================================
 * 1. RFC 4648 Base64 与归档文件名安全校验
 * ========================================================================== */

static bool_t dc__sync_valid_blob_name(dm_in const char *pcName)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcName) || ('\0' == pcName[0]))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcName);
  if ((uLen > 128u) || (NULL != strstr(pcName, "..")))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char ucCh = (unsigned char)pcName[uIdx];
    bool_t bOk =
        (((ucCh >= 'A') && (ucCh <= 'Z')) || ((ucCh >= 'a') && (ucCh <= 'z')) ||
         ((ucCh >= '0') && (ucCh <= '9')) || ('.' == ucCh) || ('_' == ucCh) || ('-' == ucCh));
    if (DM_FALSE == bOk)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static dc_err_code_et dc__b64_encode(dm_in const uint8 *pu8In, dm_in size_t uLen,
                                     dm_out dc_sb_st *pstOut)
{
  static const char s_acTab[65] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t uIdx = 0u;

  dc_sb_clear(pstOut);
  for (uIdx = 0u; uIdx < uLen; uIdx += 3u)
  {
    uint32 u32A = (uint32)pu8In[uIdx];
    uint32 u32B = ((uIdx + 1u) < uLen) ? (uint32)pu8In[uIdx + 1u] : 0u;
    uint32 u32C = ((uIdx + 2u) < uLen) ? (uint32)pu8In[uIdx + 2u] : 0u;
    uint32 u32T = (u32A << 16u) | (u32B << 8u) | u32C;
    char acQuad[4];

    acQuad[0] = s_acTab[(u32T >> 18u) & 63u];
    acQuad[1] = s_acTab[(u32T >> 12u) & 63u];
    acQuad[2] = ((uIdx + 1u) < uLen) ? s_acTab[(u32T >> 6u) & 63u] : '=';
    acQuad[3] = ((uIdx + 2u) < uLen) ? s_acTab[u32T & 63u] : '=';
    if (DC_ERR_OK != dc_sb_append_n(pstOut, acQuad, 4u))
    {
      return DC_ERR_IO;
    }
  }
  return DC_ERR_OK;
}

static int dc__b64_val(dm_in unsigned char ucCh)
{
  if ((ucCh >= 'A') && (ucCh <= 'Z'))
  {
    return (int)(ucCh - 'A');
  }
  if ((ucCh >= 'a') && (ucCh <= 'z'))
  {
    return (int)(ucCh - 'a' + 26);
  }
  if ((ucCh >= '0') && (ucCh <= '9'))
  {
    return (int)(ucCh - '0' + 52);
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

static dc_err_code_et dc__b64_decode_append(dm_in const char *pcIn, dm_in size_t uLen,
                                            dm_io dc_sb_st *pstOut)
{
  size_t uIdx = 0u;

  if (0u != (uLen % 4u))
  {
    return DC_ERR_ARGS;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx += 4u)
  {
    bool_t bIsLast = ((uIdx + 4u) == uLen) ? DM_TRUE : DM_FALSE;
    int iA = dc__b64_val((unsigned char)pcIn[uIdx]);
    int iB = dc__b64_val((unsigned char)pcIn[uIdx + 1u]);
    int iC = ('=' == pcIn[uIdx + 2u]) ? -2 : dc__b64_val((unsigned char)pcIn[uIdx + 2u]);
    int iD = ('=' == pcIn[uIdx + 3u]) ? -2 : dc__b64_val((unsigned char)pcIn[uIdx + 3u]);
    char acBytes[3];
    size_t uOutLen = 1u;

    if ((iA < 0) || (iB < 0) || (-1 == iC) || (-1 == iD))
    {
      return DC_ERR_ARGS;
    }
    if (((-2 == iC) || (-2 == iD)) && (DM_FALSE == bIsLast))
    {
      return DC_ERR_ARGS;
    }
    if ((-2 == iC) && (-2 != iD))
    {
      return DC_ERR_ARGS;
    }
    acBytes[0] = (char)((iA << 2) | (iB >> 4));
    if (iC >= 0)
    {
      acBytes[1] = (char)(((iB & 15) << 4) | (iC >> 2));
      uOutLen = 2u;
      if (iD >= 0)
      {
        acBytes[2] = (char)(((iC & 3) << 6) | iD);
        uOutLen = 3u;
      }
    }
    if (DC_ERR_OK != dc_sb_append_n(pstOut, acBytes, uOutLen))
    {
      return DC_ERR_IO;
    }
  }
  return DC_ERR_OK;
}

/* ==========================================================================
 * 2. 流路径解析、活跃分期枚举与归档扫描（遵循单锁不嵌套铁律）
 * ========================================================================== */

static const char *dc__sync_stream_filename(dm_in const char *pcStream)
{
  if (0 == strcmp(pcStream, "doc"))
  {
    return "doc.jsonl";
  }
  if (0 == strcmp(pcStream, "tc"))
  {
    return "tc.jsonl";
  }
  if (0 == strcmp(pcStream, "tracker"))
  {
    return "tracker.jsonl";
  }
  return NULL;
}

typedef struct
{
  const char *pcStream;
  const char *pcProject;
  const char *pcStage;
  bool_t bCreateDir;
} dc__stream_ref_st;

static dc_err_code_et dc__sync_stream_paths(dm_in const char *pcDataDir,
                                            dm_in const dc__stream_ref_st *pstRef,
                                            dm_out dc_sb_st *pstFileOut,
                                            dm_out dc_sb_st *pstLockOut)
{
  dc_sb_st stDir;
  const char *pcFile = NULL;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pstRef) || (NULL == pstRef->pcStream))
  {
    return DC_ERR_ARGS;
  }
  if (0 == strcmp(pstRef->pcStream, "registry"))
  {
    eRc = dc_path_registry(pcDataDir, pstFileOut);
    if (DC_ERR_OK == eRc)
    {
      eRc = dc_path_global_lock(pcDataDir, pstLockOut);
    }
    return eRc;
  }
  pcFile = dc__sync_stream_filename(pstRef->pcStream);
  if ((NULL == pcFile) || (DM_FALSE == dc_id_valid_scope(pstRef->pcProject)) ||
      (DM_FALSE == dc_id_valid_scope(pstRef->pcStage)))
  {
    return DC_ERR_ARGS;
  }
  dc_sb_init(&stDir);
  eRc = dc_path_stage_dir(pcDataDir, pstRef->pcProject, pstRef->pcStage, &stDir);
  if (DC_ERR_OK == eRc)
  {
    if (DM_TRUE == pstRef->bCreateDir)
    {
      (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    }
    else if (DM_FALSE == dc_plat_path_is_dir(stDir.pcData))
    {
      dc_sb_free(&stDir);
      return DC_ERR_NOT_FOUND;
    }
    eRc = dc_path_stage_file(stDir.pcData, pcFile, pstFileOut);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_path_stage_file(stDir.pcData, ".lock", pstLockOut);
  }
  dc_sb_free(&stDir);
  return eRc;
}

typedef struct
{
  dc_sb_st stArchDir;
  dc_json_st *pstArr;
} dc__arch_scan_ctx_st;

static int dc__sync_arch_scan_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dc__arch_scan_ctx_st *pstCtx = (dc__arch_scan_ctx_st *)pvUser;
  dc_sb_st stFull;
  char acHex[65];
  uint64 u64Sz = 0u;
  dc_json_st *pstItem = NULL;

  if ((DC_DIRENT_FILE != iType) || (DM_FALSE == dc__sync_valid_blob_name(pcName)))
  {
    return 0;
  }
  dc_sb_init(&stFull);
  if ((DC_ERR_OK == dc_plat_path_join(&stFull, pstCtx->stArchDir.pcData, pcName)) &&
      (DC_ERR_OK == dc_plat_sha256_file_hex(stFull.pcData, acHex)) &&
      (DC_ERR_OK == dc_plat_file_size(stFull.pcData, &u64Sz)))
  {
    pstItem = dc_json_new_obj();
    if (NULL != pstItem)
    {
      const dc_jpack_field_st astF[] = {
          DC_JP_S("name", pcName),
          DC_JP_S("sha256", acHex),
          DC_JP_I("bytes", (int64)u64Sz),
      };
      if ((DC_ERR_OK != dc_jpack(pstItem, astF, sizeof(astF) / sizeof(astF[0]))) ||
          (DC_ERR_OK != dc_json_arr_push(pstCtx->pstArr, pstItem)))
      {
        dc_json_free(pstItem);
      }
    }
  }
  dc_sb_free(&stFull);
  return 0;
}

static uint64 dc__sync_read_seq(dm_in const char *pcPath)
{
  dc_ledger_st stL;
  dc_error_st stIgn;
  uint64 u64Seq = 0u;

  dc_ledger_init(&stL);
  dc_err_clear(&stIgn);
  if (DC_ERR_OK == dc_store_load(pcPath, &stL, &stIgn))
  {
    u64Seq = stL.u64LastSeq;
  }
  dc_ledger_free(&stL);
  return u64Seq;
}

static dc_err_code_et dc__sync_collect_stages(dm_in const char *pcDataDir,
                                              dm_out dc_sv_st *pstKeysOut,
                                              dm_out uint64 *pu64RegSeqOut,
                                              dm_out dc_error_st *pstErr)
{
  dc_sb_st stRegPath;
  dc_sb_st stLockPath;
  dc_lock_guard_st stGuard;
  dc_ledger_st stL;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  *pu64RegSeqOut = 0u;
  dc_sb_init(&stRegPath);
  dc_sb_init(&stLockPath);
  dc_ledger_init(&stL);
  eRc = dc_path_registry(pcDataDir, &stRegPath);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_path_global_lock(pcDataDir, &stLockPath);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_store_load(stRegPath.pcData, &stL, pstErr);
    dc_lock_release(&stGuard);
  }
  if (DC_ERR_OK == eRc)
  {
    *pu64RegSeqOut = stL.u64LastSeq;
    for (uIdx = 0u; uIdx < stL.uLen; uIdx++)
    {
      const dc_event_st *pstEv = &stL.pstEvents[uIdx];
      const char *pcP = NULL;
      const char *pcS = NULL;
      dc_sb_st stPair;

      if ((NULL == pstEv->pcKind) || (0 != strcmp(pstEv->pcKind, "stage_created")) ||
          (NULL == pstEv->pstData))
      {
        continue;
      }
      pcP = dc_jget_str(pstEv->pstData, "project_code");
      pcS = dc_jget_str(pstEv->pstData, "stage_id");
      if ((DM_FALSE == dc_id_valid_scope(pcP)) || (DM_FALSE == dc_id_valid_scope(pcS)))
      {
        continue;
      }
      dc_sb_init(&stPair);
      (void)dc_sb_appendf(&stPair, "%s/%s", pcP, pcS);
      if (DM_FALSE == dc_sv_contains(pstKeysOut, stPair.pcData))
      {
        (void)dc_sv_push(pstKeysOut, stPair.pcData);
      }
      dc_sb_free(&stPair);
    }
  }
  dc_ledger_free(&stL);
  dc_sb_free(&stLockPath);
  dc_sb_free(&stRegPath);
  return eRc;
}

/* ==========================================================================
 * 3. 服务端 4 操作码处理（运行在 libuv 线程池 pfWork 中，严禁阻塞主循环）
 * ========================================================================== */

static dc_err_code_et dc__srv_op_hello(dm_in const char *pcDataDir, dm_in const char *pcDevice,
                                       dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  dc_sv_st stPairs;
  uint64 u64RegSeq = 0u;
  dc_json_st *pstStreams = NULL;
  dc_json_st *pstOut = NULL;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sv_init(&stPairs);
  eRc = dc__sync_collect_stages(pcDataDir, &stPairs, &u64RegSeq, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_sv_free(&stPairs);
    return eRc;
  }
  pstStreams = dc_json_new_arr();
  if (NULL == pstStreams)
  {
    dc_sv_free(&stPairs);
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating streams");
  }
  for (uIdx = 0u; uIdx < stPairs.uLen; uIdx++)
  {
    const char *pcSlash = strchr(stPairs.ppcItems[uIdx], '/');
    char acProj[64];
    const char *pcStage = NULL;
    size_t uPLen = 0u;
    dc_sb_st stDir;
    dc_sb_st stLockPath;
    dc_sb_st stF;
    dc_lock_guard_st stGuard;
    uint64 u64Doc = 0u;
    uint64 u64Tc = 0u;
    uint64 u64Trk = 0u;
    dc__arch_scan_ctx_st stScan;
    dc_json_st *pstItem = NULL;

    if (NULL == pcSlash)
    {
      continue;
    }
    uPLen = (size_t)(pcSlash - stPairs.ppcItems[uIdx]);
    if ((0u == uPLen) || (uPLen >= sizeof(acProj)))
    {
      continue;
    }
    memcpy(acProj, stPairs.ppcItems[uIdx], uPLen);
    acProj[uPLen] = '\0';
    pcStage = pcSlash + 1;

    dc_sb_init(&stDir);
    dc_sb_init(&stLockPath);
    dc_sb_init(&stF);
    dc_sb_init(&stScan.stArchDir);
    stScan.pstArr = dc_json_new_arr();
    (void)dc_path_stage_dir(pcDataDir, acProj, pcStage, &stDir);
    if (DM_TRUE == dc_plat_path_is_dir(stDir.pcData))
    {
      (void)dc_path_stage_file(stDir.pcData, ".lock", &stLockPath);
      if (DC_ERR_OK == dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr))
      {
        (void)dc_path_stage_file(stDir.pcData, "doc.jsonl", &stF);
        u64Doc = dc__sync_read_seq(stF.pcData);
        (void)dc_path_stage_file(stDir.pcData, "tc.jsonl", &stF);
        u64Tc = dc__sync_read_seq(stF.pcData);
        (void)dc_path_stage_file(stDir.pcData, "tracker.jsonl", &stF);
        u64Trk = dc__sync_read_seq(stF.pcData);
        dc_lock_release(&stGuard);
      }
      (void)dc_path_stage_file(stDir.pcData, "archives", &stScan.stArchDir);
      if ((NULL != stScan.pstArr) && (DM_TRUE == dc_plat_path_is_dir(stScan.stArchDir.pcData)))
      {
        (void)dc_plat_scandir(stScan.stArchDir.pcData, dc__sync_arch_scan_cb, &stScan);
      }
    }
    pstItem = dc_json_new_obj();
    if (NULL != pstItem)
    {
      const dc_jpack_field_st astF[] = {
          DC_JP_S("project", acProj),     DC_JP_S("stage_id", pcStage),
          DC_JP_I("doc_seq", u64Doc),     DC_JP_I("tc_seq", u64Tc),
          DC_JP_I("tracker_seq", u64Trk), DC_JP_J("archives", stScan.pstArr),
      };
      stScan.pstArr = NULL;
      if ((DC_ERR_OK != dc_jpack(pstItem, astF, sizeof(astF) / sizeof(astF[0]))) ||
          (DC_ERR_OK != dc_json_arr_push(pstStreams, pstItem)))
      {
        dc_json_free(pstItem);
      }
    }
    dc_json_free(stScan.pstArr);
    dc_sb_free(&stScan.stArchDir);
    dc_sb_free(&stF);
    dc_sb_free(&stLockPath);
    dc_sb_free(&stDir);
  }
  dc_sv_free(&stPairs);

  pstOut = dc_json_new_obj();
  if (NULL == pstOut)
  {
    dc_json_free(pstStreams);
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating hello response");
  }
  {
    const dc_jpack_field_st astH[] = {
        DC_JP_I("proto_ver", 1),
        DC_JP_S("server_device", pcDevice),
        DC_JP_I("registry_seq", u64RegSeq),
        DC_JP_J("streams", pstStreams),
    };
    eRc = dc_jpack(pstOut, astH, sizeof(astH) / sizeof(astH[0]));
  }
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstOut);
    return eRc;
  }
  *ppstOut = pstOut;
  return DC_ERR_OK;
}

static dc_err_code_et dc__srv_op_pull_events(dm_in const char *pcDataDir,
                                             dm_in const dc_json_st *pstReq,
                                             dm_out dc_json_st **ppstOut,
                                             dm_out dc_error_st *pstErr)
{
  const char *pcStream = dc_jget_str(pstReq, "stream");
  const char *pcProj = dc_jget_str(pstReq, "project");
  const char *pcStage = dc_jget_str(pstReq, "stage_id");
  int64 i64After = dc_jget_int(pstReq, "after_seq", 0);
  int64 i64Limit = dc_jget_int(pstReq, "limit", (int64)DC__SYNC_BATCH_MAX_COUNT);
  int64 i64MaxB = dc_jget_int(pstReq, "max_bytes", (int64)DC__SYNC_BATCH_MAX_BYTES);
  dc_sb_st stFile;
  dc_sb_st stLock;
  dc_lock_guard_st stGuard;
  dc_ledger_st stL;
  dc_json_st *pstArr = NULL;
  dc_json_st *pstOut = NULL;
  uint64 u64After = (i64After > 0) ? (uint64)i64After : 0u;
  uint64 u64LastSeq = u64After;
  size_t uLimit = ((i64Limit > 0) && ((size_t)i64Limit <= DC__SYNC_BATCH_MAX_COUNT))
                      ? (size_t)i64Limit
                      : DC__SYNC_BATCH_MAX_COUNT;
  size_t uMaxB = ((i64MaxB > 0) && ((size_t)i64MaxB <= DC__SYNC_BATCH_MAX_BYTES))
                     ? (size_t)i64MaxB
                     : DC__SYNC_BATCH_MAX_BYTES;
  size_t uUsedB = 64u;
  size_t uCount = 0u;
  bool_t bMore = DM_FALSE;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if (NULL == pcStream)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "stream is required");
  }
  dc_sb_init(&stFile);
  dc_sb_init(&stLock);
  dc_ledger_init(&stL);
  {
    dc__stream_ref_st stRef = {pcStream, pcProj, pcStage, DM_FALSE};
    eRc = dc__sync_stream_paths(pcDataDir, &stRef, &stFile, &stLock);
  }
  if (DC_ERR_NOT_FOUND == eRc)
  {
    eRc = DC_ERR_OK;
  }
  else if (DC_ERR_OK == eRc)
  {
    eRc = dc_lock_acquire(stLock.pcData, &stGuard, pstErr);
    if (DC_ERR_OK == eRc)
    {
      eRc = dc_store_load(stFile.pcData, &stL, pstErr);
      dc_lock_release(&stGuard);
    }
  }
  if (DC_ERR_OK == eRc)
  {
    pstArr = dc_json_new_arr();
    if (NULL == pstArr)
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating events array");
    }
  }
  for (uIdx = 0u; (DC_ERR_OK == eRc) && (uIdx < stL.uLen); uIdx++)
  {
    const dc_event_st *pstEv = &stL.pstEvents[uIdx];
    dc_json_st *pstObj = NULL;
    dc_sb_st stSer;

    if (pstEv->u64Seq <= u64After)
    {
      continue;
    }
    if (uCount >= uLimit)
    {
      bMore = DM_TRUE;
      break;
    }
    pstObj = dc_event_to_json(pstEv);
    if (NULL == pstObj)
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory serializing event");
      break;
    }
    dc_sb_init(&stSer);
    (void)dc_json_serialize(pstObj, DM_FALSE, &stSer);
    if ((uCount > 0u) && ((uUsedB + stSer.uLen + 2u) > uMaxB))
    {
      dc_sb_free(&stSer);
      dc_json_free(pstObj);
      bMore = DM_TRUE;
      break;
    }
    uUsedB += stSer.uLen + 2u;
    dc_sb_free(&stSer);
    if (DC_ERR_OK != dc_json_arr_push(pstArr, pstObj))
    {
      dc_json_free(pstObj);
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory pushing event");
      break;
    }
    u64LastSeq = pstEv->u64Seq;
    uCount++;
  }
  dc_ledger_free(&stL);
  dc_sb_free(&stLock);
  dc_sb_free(&stFile);
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstArr);
    return eRc;
  }
  pstOut = dc_json_new_obj();
  if (NULL == pstOut)
  {
    dc_json_free(pstArr);
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating pull response");
  }
  {
    const dc_jpack_field_st astR[] = {
        DC_JP_J("events", pstArr),
        DC_JP_I("last_seq", u64LastSeq),
        DC_JP_B("has_more", bMore),
    };
    eRc = dc_jpack(pstOut, astR, sizeof(astR) / sizeof(astR[0]));
  }
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstOut);
    return eRc;
  }
  *ppstOut = pstOut;
  return DC_ERR_OK;
}

static dc_err_code_et dc__srv_op_push_events(dm_in const char *pcDataDir,
                                             dm_in const dc_json_st *pstReq, dm_in size_t uRawBytes,
                                             dm_out dc_json_st **ppstOut,
                                             dm_out dc_error_st *pstErr)
{
  const char *pcStream = dc_jget_str(pstReq, "stream");
  const char *pcProj = dc_jget_str(pstReq, "project");
  const char *pcStage = dc_jget_str(pstReq, "stage_id");
  const dc_json_st *pstEvents = dc_json_obj_get(pstReq, "events");
  dc_sb_st stFile;
  dc_sb_st stLock;
  dc_lock_guard_st stGuard;
  dc_ledger_st stL;
  int64 i64Accepted = 0;
  int64 i64Skipped = 0;
  uint64 u64ServerSeq = 0u;
  size_t uIdx = 0u;
  dc_json_st *pstOut = NULL;
  dc_err_code_et eRc = DC_ERR_OK;

  if (uRawBytes > DC__SYNC_BATCH_MAX_BYTES)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "push batch exceeds 512 KiB limit");
  }
  if ((NULL == pcStream) || (NULL == pstEvents) || (DC_JSON_ARR != pstEvents->eType))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "stream and events[] are required");
  }
  if (pstEvents->u.stArr.uLen > DC__SYNC_BATCH_MAX_COUNT)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "push batch exceeds 200 events limit");
  }
  dc_sb_init(&stFile);
  dc_sb_init(&stLock);
  dc_ledger_init(&stL);
  {
    dc__stream_ref_st stRef = {pcStream, pcProj, pcStage, DM_TRUE};
    eRc = dc__sync_stream_paths(pcDataDir, &stRef, &stFile, &stLock);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_lock_acquire(stLock.pcData, &stGuard, pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_store_load(stFile.pcData, &stL, pstErr);
    for (uIdx = 0u; (DC_ERR_OK == eRc) && (uIdx < pstEvents->u.stArr.uLen); uIdx++)
    {
      bool_t bAcc = DM_FALSE;
      eRc = dc_store_append_inbound(stFile.pcData, pstEvents->u.stArr.ppstItems[uIdx], &stL, &bAcc,
                                    pstErr);
      if (DC_ERR_OK == eRc)
      {
        if (DM_TRUE == bAcc)
        {
          i64Accepted++;
        }
        else
        {
          i64Skipped++;
        }
      }
    }
    u64ServerSeq = stL.u64LastSeq;
    dc_lock_release(&stGuard);
  }
  dc_ledger_free(&stL);
  dc_sb_free(&stLock);
  dc_sb_free(&stFile);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dc_json_new_obj();
  if (NULL == pstOut)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating push response");
  }
  {
    const dc_jpack_field_st astR[] = {
        DC_JP_I("accepted", i64Accepted),
        DC_JP_I("skipped_dup", i64Skipped),
        DC_JP_I("server_seq", u64ServerSeq),
    };
    eRc = dc_jpack(pstOut, astR, sizeof(astR) / sizeof(astR[0]));
  }
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstOut);
    return eRc;
  }
  *ppstOut = pstOut;
  return DC_ERR_OK;
}

static dc_err_code_et dc__srv_op_pull_blob(dm_in const char *pcDataDir,
                                           dm_in const dc_json_st *pstReq,
                                           dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_str(pstReq, "project");
  const char *pcStage = dc_jget_str(pstReq, "stage_id");
  const char *pcName = dc_jget_str(pstReq, "name");
  int64 i64Off = dc_jget_int(pstReq, "offset", 0);
  int64 i64Max = dc_jget_int(pstReq, "max_bytes", (int64)DC__SYNC_BLOB_CHUNK_MAX);
  dc_sb_st stDir;
  dc_sb_st stArch;
  dc_sb_st stFull;
  dc_sb_st stB64;
  char *pcRaw = NULL;
  size_t uTotal = 0u;
  size_t uOff = 0u;
  size_t uTake = 0u;
  char acHex[65];
  bool_t bEof = DM_TRUE;
  dc_json_st *pstOut = NULL;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((DM_FALSE == dc_id_valid_scope(pcProj)) || (DM_FALSE == dc_id_valid_scope(pcStage)) ||
      (DM_FALSE == dc__sync_valid_blob_name(pcName)))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid project, stage_id, or archive blob name");
  }
  if (i64Off < 0)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "negative blob offset");
  }
  dc_sb_init(&stDir);
  dc_sb_init(&stArch);
  dc_sb_init(&stFull);
  dc_sb_init(&stB64);
  (void)dc_path_stage_dir(pcDataDir, pcProj, pcStage, &stDir);
  (void)dc_path_stage_file(stDir.pcData, "archives", &stArch);
  (void)dc_plat_path_join(&stFull, stArch.pcData, pcName);

  if (DM_OK != dm_fs_read_file(stFull.pcData, DC__SYNC_MAX_BLOB_FILE, &pcRaw, &uTotal))
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "archive blob not found: %s", pcName);
  }
  else
  {
    size_t uChunk = ((i64Max > 0) && ((size_t)i64Max <= DC__SYNC_BLOB_CHUNK_MAX))
                        ? (size_t)i64Max
                        : DC__SYNC_BLOB_CHUNK_MAX;
    (void)dc_plat_sha256_buf_hex(pcRaw, uTotal, acHex);
    uOff = ((size_t)i64Off > uTotal) ? uTotal : (size_t)i64Off;
    uTake = ((uTotal - uOff) > uChunk) ? uChunk : (uTotal - uOff);
    bEof = ((uOff + uTake) >= uTotal) ? DM_TRUE : DM_FALSE;
    eRc = dc__b64_encode((const uint8 *)pcRaw + uOff, uTake, &stB64);
    dm_free(pcRaw);
  }
  dc_sb_free(&stFull);
  dc_sb_free(&stArch);
  dc_sb_free(&stDir);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stB64);
    return eRc;
  }
  pstOut = dc_json_new_obj();
  if (NULL == pstOut)
  {
    dc_sb_free(&stB64);
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating blob response");
  }
  {
    const dc_jpack_field_st astR[] = {
        DC_JP_S("data_b64", (NULL != stB64.pcData) ? stB64.pcData : ""),
        DC_JP_I("offset", (int64)uOff),
        DC_JP_I("next_offset", (int64)(uOff + uTake)),
        DC_JP_I("total_bytes", (int64)uTotal),
        DC_JP_B("eof", bEof),
        DC_JP_S("sha256", acHex),
    };
    eRc = dc_jpack(pstOut, astR, sizeof(astR) / sizeof(astR[0]));
  }
  dc_sb_free(&stB64);
  if (DC_ERR_OK != eRc)
  {
    dc_json_free(pstOut);
    return eRc;
  }
  *ppstOut = pstOut;
  return DC_ERR_OK;
}

/* ==========================================================================
 * 4. 服务端三段路由（pfBefore -> dm_link_work_submit -> pfWork -> pfAfter）
 * ========================================================================== */

typedef struct
{
  const char *pcDataDir;
  char acDevice[128];
  dm_signal_st stSigInt;
  dm_signal_st stSigTerm;
  dm_pipe_st stStdinPipe;
  bool_t bWatchStdin;
  bool_t bStopping;
} dc__sync_srv_st;

typedef struct
{
  uint16 u16OpID;
  uint32 u32ReqID;
  dm_conn_id_t u64ConnID;
  char *pcDataDir;
  char acDevice[128];
  char *pcReqBuf;
  size_t uReqLen;
  int32 i32Status;
  dc_sb_st stRespJson;
} dc__sync_job_st;

static void dc__sync_job_free(dm_io dc__sync_job_st *pstJob)
{
  if (NULL == pstJob)
  {
    return;
  }
  dc_mem_free(pstJob->pcDataDir);
  dc_mem_free(pstJob->pcReqBuf);
  dc_sb_free(&pstJob->stRespJson);
  dc_mem_free(pstJob);
  return;
}

static void dc__sync_srv_stop(dm_io dc__sync_srv_st *pstSrv)
{
  if ((NULL == pstSrv) || (DM_TRUE == pstSrv->bStopping))
  {
    return;
  }
  pstSrv->bStopping = DM_TRUE;
  if (0 == dm_is_closing((dm_handle_st *)&pstSrv->stSigInt))
  {
    (void)dm_signal_stop(&pstSrv->stSigInt);
    dm_close((dm_handle_st *)&pstSrv->stSigInt, NULL);
  }
  if (0 == dm_is_closing((dm_handle_st *)&pstSrv->stSigTerm))
  {
    (void)dm_signal_stop(&pstSrv->stSigTerm);
    dm_close((dm_handle_st *)&pstSrv->stSigTerm, NULL);
  }
  if ((DM_TRUE == pstSrv->bWatchStdin) &&
      (0 == dm_is_closing((dm_handle_st *)&pstSrv->stStdinPipe)))
  {
    (void)dm_read_stop((dm_stream_st *)&pstSrv->stStdinPipe);
    dm_close((dm_handle_st *)&pstSrv->stStdinPipe, NULL);
  }
  dm_link_fini();
  return;
}

static void dc__sync_sig_cb(dm_io dm_signal_st *pstSig, dm_in int iSigNum)
{
  dc__sync_srv_st *pstSrv = (dc__sync_srv_st *)pstSig->data;

  (void)iSigNum;
  dc__sync_srv_stop(pstSrv);
  return;
}

static void dc__sync_stdin_alloc(dm_io dm_handle_st *pstH, dm_in size_t uSug,
                                 dm_out dm_buf_st *pstBuf)
{
  size_t uSz = (uSug > 256u) ? 256u : ((0u == uSug) ? 64u : uSug);
  char *pcP = (char *)dc_mem_alloc(uSz, DC_MEM_TAG_SYNC);

  (void)pstH;
  *pstBuf = dm_buf_init(pcP, (NULL != pcP) ? (unsigned int)uSz : 0u);
  return;
}

static void dc__sync_stdin_read(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                                dm_in const dm_buf_st *pstBuf)
{
  dc__sync_srv_st *pstSrv = (dc__sync_srv_st *)pstS->data;

  dc_mem_free(pstBuf->base);
  if (iNread < 0)
  {
    dc__sync_srv_stop(pstSrv);
  }
  return;
}

static void dc__sync_srv_conn_cb(dm_in dm_link_conn_ev_et eEv, dm_in dm_conn_id_t u64ConnID,
                                 dm_in int iErr, dm_io void *pvUser)
{
  (void)iErr;
  if (DM_LINK_EV_OPEN == eEv)
  {
    (void)dm_link_conn_user_set(u64ConnID, pvUser);
  }
  return;
}

static int dc__sync_on_before(dm_io void *pvArg)
{
  dm_link_msg_st *pstMsg = (dm_link_msg_st *)pvArg;
  dc__sync_srv_st *pstSrv = NULL;
  dc__sync_job_st *pstJob = NULL;
  int iRc = 0;

  if (NULL == pstMsg)
  {
    return DM_LINK_ERR_ARG;
  }
  pstSrv = (dc__sync_srv_st *)dm_link_conn_user_get(pstMsg->u64ConnID);
  if ((NULL == pstSrv) || (pstMsg->u32Len > DC__SYNC_FRAME_MAX))
  {
    (void)dm_link_response(pstMsg->u64ConnID, pstMsg->u32Seq, DM_INVALID, NULL, 0u);
    return DM_INVALID;
  }
  pstJob = (dc__sync_job_st *)dc_mem_calloc(1u, sizeof(dc__sync_job_st), DC_MEM_TAG_SYNC);
  if (NULL == pstJob)
  {
    (void)dm_link_response(pstMsg->u64ConnID, pstMsg->u32Seq, DM_ALLOC, NULL, 0u);
    return DM_ALLOC;
  }
  dc_sb_init(&pstJob->stRespJson);
  pstJob->u16OpID = pstMsg->u16ID;
  pstJob->u32ReqID = pstMsg->u32Seq;
  pstJob->u64ConnID = pstMsg->u64ConnID;
  pstJob->pcDataDir = dc_strdup(pstSrv->pcDataDir, DC_MEM_TAG_SYNC);
  (void)snprintf(pstJob->acDevice, sizeof(pstJob->acDevice), "%s", pstSrv->acDevice);
  if (pstMsg->u32Len > 0u)
  {
    pstJob->pcReqBuf = dc_strndup((const char *)pstMsg->pu8Data, pstMsg->u32Len, DC_MEM_TAG_SYNC);
    pstJob->uReqLen = pstMsg->u32Len;
  }
  else
  {
    pstJob->pcReqBuf = dc_strdup("{}", DC_MEM_TAG_SYNC);
    pstJob->uReqLen = 2u;
  }
  if ((NULL == pstJob->pcDataDir) || (NULL == pstJob->pcReqBuf))
  {
    dc__sync_job_free(pstJob);
    (void)dm_link_response(pstMsg->u64ConnID, pstMsg->u32Seq, DM_ALLOC, NULL, 0u);
    return DM_ALLOC;
  }
  iRc = dm_link_work_submit(pstMsg, pstJob);
  if (DM_SUCCESS != iRc)
  {
    dc__sync_job_free(pstJob);
    (void)dm_link_response(pstMsg->u64ConnID, pstMsg->u32Seq, DM_BUSY, NULL, 0u);
    return iRc;
  }
  return DM_SUCCESS;
}

static void dc__sync_on_work(dm_io void *pvArg)
{
  dc__sync_job_st *pstJob = (dc__sync_job_st *)pvArg;
  dc_json_st *pstReq = NULL;
  dc_json_st *pstOut = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;

  if (NULL == pstJob)
  {
    return;
  }
  dc_err_clear(&stErr);
  eRc = dc_json_parse(pstJob->pcReqBuf, pstJob->uReqLen, &pstReq, &stErr);
  if ((DC_ERR_OK == eRc) && ((NULL == pstReq) || (DC_JSON_OBJ != pstReq->eType)))
  {
    eRc = dc_err_set(&stErr, DC_ERR_ARGS, "sync payload must be a JSON object");
  }
  if (DC_ERR_OK == eRc)
  {
    if (DC_OP_HELLO == pstJob->u16OpID)
    {
      eRc = dc__srv_op_hello(pstJob->pcDataDir, pstJob->acDevice, &pstOut, &stErr);
    }
    else if (DC_OP_PULL_EVENTS == pstJob->u16OpID)
    {
      eRc = dc__srv_op_pull_events(pstJob->pcDataDir, pstReq, &pstOut, &stErr);
    }
    else if (DC_OP_PUSH_EVENTS == pstJob->u16OpID)
    {
      eRc = dc__srv_op_push_events(pstJob->pcDataDir, pstReq, pstJob->uReqLen, &pstOut, &stErr);
    }
    else if (DC_OP_PULL_BLOB == pstJob->u16OpID)
    {
      eRc = dc__srv_op_pull_blob(pstJob->pcDataDir, pstReq, &pstOut, &stErr);
    }
    else
    {
      eRc = dc_err_set(&stErr, DC_ERR_NOT_FOUND, "unknown sync opcode: 0x%04x", pstJob->u16OpID);
    }
  }
  dc_json_free(pstReq);

  if (DC_ERR_OK == eRc)
  {
    pstJob->i32Status = DM_SUCCESS;
    (void)dc_json_serialize(pstOut, DM_FALSE, &pstJob->stRespJson);
  }
  else
  {
    dc_json_st *pstErrObj = dc_json_new_obj();
    pstJob->i32Status = -(int32)eRc;
    if (NULL != pstErrObj)
    {
      dc_jset_str(pstErrObj, "code", stErr.acCode);
      dc_jset_str(pstErrObj, "message", stErr.acMessage);
      (void)dc_json_serialize(pstErrObj, DM_FALSE, &pstJob->stRespJson);
      dc_json_free(pstErrObj);
    }
  }
  dc_json_free(pstOut);
  return;
}

static void dc__sync_on_after(dm_io void *pvArg, dm_in int iStatus)
{
  dc__sync_job_st *pstJob = (dc__sync_job_st *)pvArg;
  int32 i32RespCode = 0;

  if (NULL == pstJob)
  {
    return;
  }
  i32RespCode = (0 == iStatus) ? pstJob->i32Status : DM_FAILD;
  (void)dm_link_response(pstJob->u64ConnID, pstJob->u32ReqID, i32RespCode,
                         pstJob->stRespJson.pcData, (uint32)pstJob->stRespJson.uLen);
  dc__sync_job_free(pstJob);
  return;
}

dc_err_code_et dc_sync_serve_run(dm_in const dc_sync_opt_st *pstOpt, dm_out dc_error_st *pstErr)
{
  dc__sync_srv_st stSrv;
  dm_link_tls_opt_st stTls;
  dm_loop_st *pstLoop = dm_default_loop();
  char acEnvDir[512];
  const char *pcDataDir = NULL;
  const char *pcHost = NULL;
  int iRc = 0;

  dc_err_clear(pstErr);
  if ((NULL == pstOpt) || (0u == pstOpt->u16Port) || (NULL == pstOpt->pcCertPem) ||
      (NULL == pstOpt->pcKeyPem) || (NULL == pstOpt->pcCaPem))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS,
                      "sync-serve requires --port, --cert, --key, --ca, --data-dir");
  }
  pcDataDir = pstOpt->pcDataDir;
  if ((NULL == pcDataDir) || ('\0' == pcDataDir[0]))
  {
    if ((DM_OK == dc_plat_getenv("DAO_CODE_DATA_DIR", acEnvDir, sizeof(acEnvDir))) &&
        ('\0' != acEnvDir[0]))
    {
      pcDataDir = acEnvDir;
    }
    else
    {
      return dc_err_set(pstErr, DC_ERR_ARGS,
                        "sync-serve requires --data-dir (or DAO_CODE_DATA_DIR)");
    }
  }
  if (DM_OK != dm_fs_mkdir_p(pcDataDir, 0755))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to create data_dir: %s", pcDataDir);
  }
  memset(&stSrv, 0, sizeof(stSrv));
  stSrv.pcDataDir = pcDataDir;
  (void)dc_plat_hostname(stSrv.acDevice, sizeof(stSrv.acDevice));

  iRc = dm_link_init();
  if (DM_SUCCESS != iRc)
  {
    return dc_err_set(pstErr, DC_ERR_IO, "dm_link_init failed: %d", iRc);
  }
  memset(&stTls, 0, sizeof(stTls));
  stTls.pcCertPem = pstOpt->pcCertPem;
  stTls.pcKeyPem = pstOpt->pcKeyPem;
  stTls.pcCaPem = pstOpt->pcCaPem;
  stTls.bVerifyPeer = 1u;
  iRc = dm_link_tls_config_set(&stTls);
  if (DM_SUCCESS != iRc)
  {
    dm_link_fini();
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
    return dc_err_set(pstErr, DC_ERR_AUTH, "dm_link_tls_config_set failed: %d", iRc);
  }

  dm_link_conn_cb_set(dc__sync_srv_conn_cb, &stSrv);
  (void)dm_link_request_register(DC_OP_HELLO, dc__sync_on_before, dc__sync_on_work,
                                 dc__sync_on_after);
  (void)dm_link_request_register(DC_OP_PULL_EVENTS, dc__sync_on_before, dc__sync_on_work,
                                 dc__sync_on_after);
  (void)dm_link_request_register(DC_OP_PUSH_EVENTS, dc__sync_on_before, dc__sync_on_work,
                                 dc__sync_on_after);
  (void)dm_link_request_register(DC_OP_PULL_BLOB, dc__sync_on_before, dc__sync_on_work,
                                 dc__sync_on_after);

  pcHost = ((NULL != pstOpt->pcHost) && ('\0' != pstOpt->pcHost[0])) ? pstOpt->pcHost : "127.0.0.1";
  iRc = dm_link_listen(DM_LINK_PROTO_TLS, pcHost, pstOpt->u16Port);
  if (DM_SUCCESS != iRc)
  {
    dm_link_fini();
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
    return dc_err_set(pstErr, DC_ERR_IO, "dm_link_listen TLS failed on %s:%u (%d)", pcHost,
                      (unsigned int)pstOpt->u16Port, iRc);
  }

  (void)dm_signal_init(pstLoop, &stSrv.stSigInt);
  stSrv.stSigInt.data = &stSrv;
  (void)dm_signal_start(&stSrv.stSigInt, dc__sync_sig_cb, SIGINT);
  (void)dm_signal_init(pstLoop, &stSrv.stSigTerm);
  stSrv.stSigTerm.data = &stSrv;
  (void)dm_signal_start(&stSrv.stSigTerm, dc__sync_sig_cb, SIGTERM);
  if (DM_TRUE == pstOpt->bExitOnStdinEof)
  {
    if ((0 == dm_pipe_init(pstLoop, &stSrv.stStdinPipe, 0)) &&
        (0 == dm_pipe_open(&stSrv.stStdinPipe, 0)))
    {
      stSrv.bWatchStdin = DM_TRUE;
      stSrv.stStdinPipe.data = &stSrv;
      (void)dm_read_start((dm_stream_st *)&stSrv.stStdinPipe, dc__sync_stdin_alloc,
                          dc__sync_stdin_read);
    }
  }

  (void)printf("dao-code sync-serve listening on %s:%u\n", pcHost, (unsigned int)pstOpt->u16Port);
  (void)fflush(stdout);
  (void)dm_run(pstLoop, DM_RUN_DEFAULT);
  if (DM_FALSE == stSrv.bStopping)
  {
    dc__sync_srv_stop(&stSrv);
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
  }
  return DC_ERR_OK;
}

/* ==========================================================================
 * 5. 客户端同步状态机（HELLO -> registry -> doc/tc/tracker -> archives -> 水位线）
 * ========================================================================== */

typedef struct
{
  char *pcStream;
  char *pcProject;
  char *pcStage;
  char *pcWatermarkKey;
} dc__cli_stream_st;

typedef struct
{
  char *pcProject;
  char *pcStage;
  char *pcName;
  char *pcSha256;
} dc__cli_blob_st;

typedef enum
{
  DC__CLI_ST_HELLO = 0,
  DC__CLI_ST_PUSH = 1,
  DC__CLI_ST_PULL = 2,
  DC__CLI_ST_BLOB = 3,
  DC__CLI_ST_DONE = 4
} dc__cli_phase_et;

typedef struct
{
  const dc_sync_opt_st *pstOpt;
  char acDevice[128];
  char acServerDevice[128];
  dm_conn_id_t u64ConnID;
  uint32 u32TimeoutMs;
  dc__cli_phase_et ePhase;
  dc_json_st *pstStateDoc;
  dc__cli_stream_st *pstStreams;
  size_t uStreamLen;
  size_t uStreamCap;
  size_t uStreamIdx;
  bool_t bStageListBuilt;
  dc_ledger_st stPushLedger;
  size_t uPushCursor;
  uint64 u64PullAfter;
  dc__cli_blob_st *pstBlobs;
  size_t uBlobLen;
  size_t uBlobCap;
  size_t uBlobIdx;
  size_t uBlobOffset;
  dc_sb_st stBlobBuf;
  int64 i64PushAcc;
  int64 i64PushDup;
  int64 i64PullAcc;
  int64 i64PullDup;
  int64 i64BlobsOk;
  dc_err_code_et eResult;
  dc_error_st stErr;
  bool_t bFinished;
} dc__sync_cli_st;

static void dc__cli_advance(dm_io dc__sync_cli_st *pstCli);

static void dc__cli_finish(dm_io dc__sync_cli_st *pstCli, dm_in dc_err_code_et eRc)
{
  if (DM_TRUE == pstCli->bFinished)
  {
    return;
  }
  pstCli->bFinished = DM_TRUE;
  pstCli->eResult = eRc;
  if (DM_CONN_ID_INVALID != pstCli->u64ConnID)
  {
    (void)dm_link_close(pstCli->u64ConnID);
    pstCli->u64ConnID = DM_CONN_ID_INVALID;
  }
  dm_link_fini();
  return;
}

static dc_err_code_et dc__cli_add_stream(dm_io dc__sync_cli_st *pstCli, dm_in const char *pcStream,
                                         dm_in const char *pcProj, dm_in const char *pcStage)
{
  dc_sb_st stKey;
  size_t uIdx = 0u;

  dc_sb_init(&stKey);
  if (0 == strcmp(pcStream, "registry"))
  {
    (void)dc_sb_append(&stKey, "registry");
  }
  else
  {
    (void)dc_sb_appendf(&stKey, "%s/%s/%s", pcProj, pcStage, pcStream);
  }
  for (uIdx = 0u; uIdx < pstCli->uStreamLen; uIdx++)
  {
    if (0 == strcmp(pstCli->pstStreams[uIdx].pcWatermarkKey, stKey.pcData))
    {
      dc_sb_free(&stKey);
      return DC_ERR_OK;
    }
  }
  if (pstCli->uStreamLen >= pstCli->uStreamCap)
  {
    size_t uCap = (0u == pstCli->uStreamCap) ? 16u : (pstCli->uStreamCap * 2u);
    dc__cli_stream_st *pstNew = (dc__cli_stream_st *)dc_mem_realloc(
        pstCli->pstStreams, uCap * sizeof(dc__cli_stream_st), DC_MEM_TAG_SYNC);
    if (NULL == pstNew)
    {
      dc_sb_free(&stKey);
      return DC_ERR_IO;
    }
    pstCli->pstStreams = pstNew;
    pstCli->uStreamCap = uCap;
  }
  {
    dc__cli_stream_st *pstS = &pstCli->pstStreams[pstCli->uStreamLen++];
    pstS->pcStream = dc_strdup(pcStream, DC_MEM_TAG_SYNC);
    pstS->pcProject = (NULL != pcProj) ? dc_strdup(pcProj, DC_MEM_TAG_SYNC) : NULL;
    pstS->pcStage = (NULL != pcStage) ? dc_strdup(pcStage, DC_MEM_TAG_SYNC) : NULL;
    pstS->pcWatermarkKey = dc_strdup(stKey.pcData, DC_MEM_TAG_SYNC);
  }
  dc_sb_free(&stKey);
  return DC_ERR_OK;
}

static dc_err_code_et dc__cli_add_blob(dm_io dc__sync_cli_st *pstCli, dm_in const char *pcProj,
                                       dm_in const char *pcStage, dm_in const char *pcName,
                                       dm_in const char *pcSha256)
{
  dc_sb_st stDir;
  dc_sb_st stArch;
  dc_sb_st stFull;
  char acLocalHex[65];

  if ((DM_FALSE == dc_id_valid_scope(pcProj)) || (DM_FALSE == dc_id_valid_scope(pcStage)) ||
      (DM_FALSE == dc__sync_valid_blob_name(pcName)) || (NULL == pcSha256))
  {
    return DC_ERR_OK;
  }
  dc_sb_init(&stDir);
  dc_sb_init(&stArch);
  dc_sb_init(&stFull);
  (void)dc_path_stage_dir(pstCli->pstOpt->pcDataDir, pcProj, pcStage, &stDir);
  (void)dc_path_stage_file(stDir.pcData, "archives", &stArch);
  (void)dc_plat_path_join(&stFull, stArch.pcData, pcName);
  if ((DM_TRUE == dc_plat_path_is_file(stFull.pcData)) &&
      (DC_ERR_OK == dc_plat_sha256_file_hex(stFull.pcData, acLocalHex)) &&
      (0 == strcmp(acLocalHex, pcSha256)))
  {
    dc_sb_free(&stFull);
    dc_sb_free(&stArch);
    dc_sb_free(&stDir);
    return DC_ERR_OK;
  }
  dc_sb_free(&stFull);
  dc_sb_free(&stArch);
  dc_sb_free(&stDir);

  if (pstCli->uBlobLen >= pstCli->uBlobCap)
  {
    size_t uCap = (0u == pstCli->uBlobCap) ? 8u : (pstCli->uBlobCap * 2u);
    dc__cli_blob_st *pstNew = (dc__cli_blob_st *)dc_mem_realloc(
        pstCli->pstBlobs, uCap * sizeof(dc__cli_blob_st), DC_MEM_TAG_SYNC);
    if (NULL == pstNew)
    {
      return DC_ERR_IO;
    }
    pstCli->pstBlobs = pstNew;
    pstCli->uBlobCap = uCap;
  }
  {
    dc__cli_blob_st *pstB = &pstCli->pstBlobs[pstCli->uBlobLen++];
    pstB->pcProject = dc_strdup(pcProj, DC_MEM_TAG_SYNC);
    pstB->pcStage = dc_strdup(pcStage, DC_MEM_TAG_SYNC);
    pstB->pcName = dc_strdup(pcName, DC_MEM_TAG_SYNC);
    pstB->pcSha256 = dc_strdup(pcSha256, DC_MEM_TAG_SYNC);
  }
  return DC_ERR_OK;
}

static uint64 dc__cli_watermark_get(dm_in const dc__sync_cli_st *pstCli, dm_in const char *pcKey)
{
  const dc_json_st *pstSrvObj = NULL;

  if (NULL == pstCli->pstStateDoc)
  {
    return 0u;
  }
  pstSrvObj = dc_json_obj_get(pstCli->pstStateDoc, pstCli->acServerDevice);
  if ((NULL == pstSrvObj) || (DC_JSON_OBJ != pstSrvObj->eType))
  {
    return 0u;
  }
  return (uint64)dc_jget_int(pstSrvObj, pcKey, 0);
}

static void dc__cli_watermark_set(dm_io dc__sync_cli_st *pstCli, dm_in const char *pcKey,
                                  dm_in uint64 u64Seq)
{
  dc_json_st *pstSrvObj = NULL;

  if (NULL == pstCli->pstStateDoc)
  {
    pstCli->pstStateDoc = dc_json_new_obj();
  }
  if (NULL == pstCli->pstStateDoc)
  {
    return;
  }
  pstSrvObj = (dc_json_st *)dc_json_obj_get(pstCli->pstStateDoc, pstCli->acServerDevice);
  if ((NULL == pstSrvObj) || (DC_JSON_OBJ != pstSrvObj->eType))
  {
    pstSrvObj = dc_json_new_obj();
    if (NULL != pstSrvObj)
    {
      (void)dc_json_obj_set(pstCli->pstStateDoc, pstCli->acServerDevice, pstSrvObj);
    }
  }
  if (NULL != pstSrvObj)
  {
    dc_jset_int(pstSrvObj, pcKey, (int64)u64Seq);
  }
  return;
}

static void dc__cli_load_state(dm_io dc__sync_cli_st *pstCli)
{
  dc_sb_st stPath;
  char *pcBuf = NULL;
  size_t uLen = 0u;
  dc_error_st stIgn;

  dc_sb_init(&stPath);
  (void)dc_plat_path_join(&stPath, pstCli->pstOpt->pcDataDir, ".sync_state.json");
  if (DM_OK == dm_fs_read_file(stPath.pcData, DC__SYNC_BATCH_MAX_BYTES, &pcBuf, &uLen))
  {
    dc_err_clear(&stIgn);
    if ((DC_ERR_OK != dc_json_parse(pcBuf, uLen, &pstCli->pstStateDoc, &stIgn)) ||
        (NULL == pstCli->pstStateDoc) || (DC_JSON_OBJ != pstCli->pstStateDoc->eType))
    {
      dc_json_free(pstCli->pstStateDoc);
      pstCli->pstStateDoc = dc_json_new_obj();
    }
    dm_free(pcBuf);
  }
  else
  {
    pstCli->pstStateDoc = dc_json_new_obj();
  }
  dc_sb_free(&stPath);
  return;
}

static void dc__cli_save_state(dm_in const dc__sync_cli_st *pstCli)
{
  dc_sb_st stPath;
  dc_sb_st stOut;

  if (NULL == pstCli->pstStateDoc)
  {
    return;
  }
  dc_sb_init(&stPath);
  dc_sb_init(&stOut);
  (void)dc_plat_path_join(&stPath, pstCli->pstOpt->pcDataDir, ".sync_state.json");
  if (DC_ERR_OK == dc_json_serialize(pstCli->pstStateDoc, DM_FALSE, &stOut))
  {
    (void)dm_fs_write_atomic(stPath.pcData, stOut.pcData, stOut.uLen, 0644);
  }
  dc_sb_free(&stOut);
  dc_sb_free(&stPath);
  return;
}

static void dc__cli_add_local_stages(dm_io dc__sync_cli_st *pstCli)
{
  static const char *const s_apcKind[3] = {"doc", "tc", "tracker"};
  dc_sv_st stPairs;
  uint64 u64RegSeq = 0u;
  dc_error_st stIgn;
  size_t uIdx = 0u;

  dc_sv_init(&stPairs);
  dc_err_clear(&stIgn);
  if (DC_ERR_OK == dc__sync_collect_stages(pstCli->pstOpt->pcDataDir, &stPairs, &u64RegSeq, &stIgn))
  {
    for (uIdx = 0u; uIdx < stPairs.uLen; uIdx++)
    {
      const char *pcSlash = strchr(stPairs.ppcItems[uIdx], '/');
      char acProj[64];
      size_t uPLen = 0u;
      size_t uK = 0u;
      if (NULL == pcSlash)
      {
        continue;
      }
      uPLen = (size_t)(pcSlash - stPairs.ppcItems[uIdx]);
      if ((0u == uPLen) || (uPLen >= sizeof(acProj)))
      {
        continue;
      }
      memcpy(acProj, stPairs.ppcItems[uIdx], uPLen);
      acProj[uPLen] = '\0';
      for (uK = 0u; uK < 3u; uK++)
      {
        (void)dc__cli_add_stream(pstCli, s_apcKind[uK], acProj, pcSlash + 1);
      }
    }
  }
  dc_sv_free(&stPairs);
  return;
}

static void dc__cli_on_resp(dm_in const dm_link_resp_st *pstResp, dm_io void *pvUser);

static void dc__cli_send_json(dm_io dc__sync_cli_st *pstCli, dm_in uint16 u16OpID,
                              dm_in const dc_json_st *pstPayload)
{
  dc_sb_st stBuf;
  dm_link_req_opt_st stReq;
  int iRc = 0;

  dc_sb_init(&stBuf);
  if (DC_ERR_OK != dc_json_serialize(pstPayload, DM_FALSE, &stBuf))
  {
    dc_sb_free(&stBuf);
    (void)dc_err_set(&pstCli->stErr, DC_ERR_IO, "failed to serialize sync request");
    dc__cli_finish(pstCli, DC_ERR_IO);
    return;
  }
  memset(&stReq, 0, sizeof(stReq));
  stReq.u64ConnID = pstCli->u64ConnID;
  stReq.u16OpID = u16OpID;
  stReq.u32TimeoutMs = pstCli->u32TimeoutMs;
  stReq.pvData = stBuf.pcData;
  stReq.u32Len = (uint32)stBuf.uLen;
  stReq.pfOnResp = dc__cli_on_resp;
  stReq.pvUser = pstCli;
  iRc = dm_link_request(&stReq);
  dc_sb_free(&stBuf);
  if (DM_SUCCESS != iRc)
  {
    (void)dc_err_set(&pstCli->stErr, DC_ERR_IO, "dm_link_request failed: %d", iRc);
    dc__cli_finish(pstCli, DC_ERR_IO);
  }
  return;
}

static void dc__cli_handle_hello(dm_io dc__sync_cli_st *pstCli, dm_in const dc_json_st *pstDoc)
{
  const char *pcSrvDev = dc_jget_str(pstDoc, "server_device");
  const dc_json_st *pstStreams = dc_json_obj_get(pstDoc, "streams");
  size_t uIdx = 0u;

  (void)snprintf(pstCli->acServerDevice, sizeof(pstCli->acServerDevice), "%s",
                 ((NULL != pcSrvDev) && ('\0' != pcSrvDev[0])) ? pcSrvDev : "server");
  (void)dc__cli_add_stream(pstCli, "registry", NULL, NULL);
  if ((NULL != pstStreams) && (DC_JSON_ARR == pstStreams->eType))
  {
    for (uIdx = 0u; uIdx < pstStreams->u.stArr.uLen; uIdx++)
    {
      const dc_json_st *pstS = pstStreams->u.stArr.ppstItems[uIdx];
      const char *pcP = dc_jget_str(pstS, "project");
      const char *pcSt = dc_jget_str(pstS, "stage_id");
      const dc_json_st *pstArchs = dc_json_obj_get(pstS, "archives");
      if ((NULL != pstArchs) && (DC_JSON_ARR == pstArchs->eType))
      {
        size_t uA = 0u;
        for (uA = 0u; uA < pstArchs->u.stArr.uLen; uA++)
        {
          const dc_json_st *pstA = pstArchs->u.stArr.ppstItems[uA];
          (void)dc__cli_add_blob(pstCli, pcP, pcSt, dc_jget_str(pstA, "name"),
                                 dc_jget_str(pstA, "sha256"));
        }
      }
    }
  }
  pstCli->ePhase = DC__CLI_ST_PUSH;
  pstCli->uStreamIdx = 0u;
  pstCli->uPushCursor = 0u;
  dc_ledger_free(&pstCli->stPushLedger);
  dc__cli_advance(pstCli);
  return;
}

static void dc__cli_handle_pull_resp(dm_io dc__sync_cli_st *pstCli, dm_in const dc_json_st *pstDoc)
{
  const dc__cli_stream_st *pstCur = &pstCli->pstStreams[pstCli->uStreamIdx];
  const dc_json_st *pstEvents = dc_json_obj_get(pstDoc, "events");
  int64 i64Last = dc_jget_int(pstDoc, "last_seq", (int64)pstCli->u64PullAfter);
  bool_t bMore = dc_jget_bool(pstDoc, "has_more", DM_FALSE);
  dc_sb_st stFile;
  dc_sb_st stLock;
  dc_lock_guard_st stGuard;
  dc_ledger_st stL;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stFile);
  dc_sb_init(&stLock);
  dc_ledger_init(&stL);
  {
    dc__stream_ref_st stRef = {pstCur->pcStream, pstCur->pcProject, pstCur->pcStage, DM_TRUE};
    eRc = dc__sync_stream_paths(pstCli->pstOpt->pcDataDir, &stRef, &stFile, &stLock);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_lock_acquire(stLock.pcData, &stGuard, &pstCli->stErr);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_store_load(stFile.pcData, &stL, &pstCli->stErr);
    if ((DC_ERR_OK == eRc) && (NULL != pstEvents) && (DC_JSON_ARR == pstEvents->eType))
    {
      for (uIdx = 0u; uIdx < pstEvents->u.stArr.uLen; uIdx++)
      {
        bool_t bAcc = DM_FALSE;
        eRc = dc_store_append_inbound(stFile.pcData, pstEvents->u.stArr.ppstItems[uIdx], &stL,
                                      &bAcc, &pstCli->stErr);
        if (DC_ERR_OK != eRc)
        {
          break;
        }
        if (DM_TRUE == bAcc)
        {
          pstCli->i64PullAcc++;
        }
        else
        {
          pstCli->i64PullDup++;
        }
      }
    }
    dc_lock_release(&stGuard);
  }
  dc_ledger_free(&stL);
  dc_sb_free(&stLock);
  dc_sb_free(&stFile);
  if (DC_ERR_OK != eRc)
  {
    dc__cli_finish(pstCli, eRc);
    return;
  }
  if (i64Last > (int64)pstCli->u64PullAfter)
  {
    pstCli->u64PullAfter = (uint64)i64Last;
    dc__cli_watermark_set(pstCli, pstCur->pcWatermarkKey, pstCli->u64PullAfter);
  }
  if (DM_TRUE == bMore)
  {
    dc__cli_advance(pstCli);
    return;
  }
  if ((0u == pstCli->uStreamIdx) && (DM_FALSE == pstCli->bStageListBuilt))
  {
    pstCli->bStageListBuilt = DM_TRUE;
    dc__cli_add_local_stages(pstCli);
  }
  pstCli->uStreamIdx++;
  pstCli->ePhase = DC__CLI_ST_PUSH;
  pstCli->uPushCursor = 0u;
  dc_ledger_free(&pstCli->stPushLedger);
  dc__cli_advance(pstCli);
  return;
}

static void dc__cli_handle_blob_resp(dm_io dc__sync_cli_st *pstCli, dm_in const dc_json_st *pstDoc)
{
  const dc__cli_blob_st *pstB = &pstCli->pstBlobs[pstCli->uBlobIdx];
  const char *pcB64 = dc_jget_str(pstDoc, "data_b64");
  const char *pcSha = dc_jget_str(pstDoc, "sha256");
  int64 i64Next = dc_jget_int(pstDoc, "next_offset", 0);
  bool_t bEof = dc_jget_bool(pstDoc, "eof", DM_TRUE);

  if (NULL != pcB64)
  {
    if (DC_ERR_OK != dc__b64_decode_append(pcB64, strlen(pcB64), &pstCli->stBlobBuf))
    {
      (void)dc_err_set(&pstCli->stErr, DC_ERR_IO, "invalid base64 in blob %s", pstB->pcName);
      dc__cli_finish(pstCli, DC_ERR_IO);
      return;
    }
  }
  if (pstCli->stBlobBuf.uLen > DC__SYNC_MAX_BLOB_FILE)
  {
    (void)dc_err_set(&pstCli->stErr, DC_ERR_IO, "blob %s exceeds 16 MiB limit", pstB->pcName);
    dc__cli_finish(pstCli, DC_ERR_IO);
    return;
  }
  if (DM_FALSE == bEof)
  {
    if ((i64Next <= (int64)pstCli->uBlobOffset) || ((size_t)i64Next > DC__SYNC_MAX_BLOB_FILE))
    {
      (void)dc_err_set(&pstCli->stErr, DC_ERR_IO, "invalid non-advancing blob offset for %s",
                       pstB->pcName);
      dc__cli_finish(pstCli, DC_ERR_IO);
      return;
    }
    pstCli->uBlobOffset = (size_t)i64Next;
    dc__cli_advance(pstCli);
    return;
  }
  pstCli->uBlobOffset = (i64Next > 0) ? (size_t)i64Next : pstCli->stBlobBuf.uLen;
  {
    char acActual[65];
    dc_sb_st stDir;
    dc_sb_st stArch;
    dc_sb_st stFull;

    (void)dc_plat_sha256_buf_hex((NULL != pstCli->stBlobBuf.pcData) ? pstCli->stBlobBuf.pcData : "",
                                 pstCli->stBlobBuf.uLen, acActual);
    if ((0 != strcmp(acActual, pstB->pcSha256)) ||
        ((NULL != pcSha) && (0 != strcmp(acActual, pcSha))))
    {
      (void)dc_err_set(&pstCli->stErr, DC_ERR_IO, "blob sha256 mismatch for %s", pstB->pcName);
      dc__cli_finish(pstCli, DC_ERR_IO);
      return;
    }
    dc_sb_init(&stDir);
    dc_sb_init(&stArch);
    dc_sb_init(&stFull);
    (void)dc_path_stage_dir(pstCli->pstOpt->pcDataDir, pstB->pcProject, pstB->pcStage, &stDir);
    (void)dc_path_stage_file(stDir.pcData, "archives", &stArch);
    (void)dm_fs_mkdir_p(stArch.pcData, 0755);
    (void)dc_plat_path_join(&stFull, stArch.pcData, pstB->pcName);
    if (DM_OK !=
        dm_fs_write_atomic(stFull.pcData,
                           (NULL != pstCli->stBlobBuf.pcData) ? pstCli->stBlobBuf.pcData : "",
                           pstCli->stBlobBuf.uLen, 0644))
    {
      dc_sb_free(&stFull);
      dc_sb_free(&stArch);
      dc_sb_free(&stDir);
      (void)dc_err_set(&pstCli->stErr, DC_ERR_IO, "failed to write synced blob %s", pstB->pcName);
      dc__cli_finish(pstCli, DC_ERR_IO);
      return;
    }
    dc_sb_free(&stFull);
    dc_sb_free(&stArch);
    dc_sb_free(&stDir);
    pstCli->i64BlobsOk++;
  }
  dc_sb_clear(&pstCli->stBlobBuf);
  pstCli->uBlobOffset = 0u;
  pstCli->uBlobIdx++;
  dc__cli_advance(pstCli);
  return;
}

static void dc__cli_on_resp(dm_in const dm_link_resp_st *pstResp, dm_io void *pvUser)
{
  dc__sync_cli_st *pstCli = (dc__sync_cli_st *)pvUser;
  dc_json_st *pstDoc = NULL;
  dc_error_st stParseErr;

  if ((NULL == pstCli) || (DM_TRUE == pstCli->bFinished))
  {
    return;
  }
  if ((NULL == pstResp) || (DM_SUCCESS != pstResp->i32Status))
  {
    (void)dc_err_set(&pstCli->stErr, DC_ERR_IO, "sync RPC failed (status=%d)",
                     (NULL != pstResp) ? (int)pstResp->i32Status : -1);
    dc__cli_finish(pstCli, DC_ERR_IO);
    return;
  }
  dc_err_clear(&stParseErr);
  if ((NULL == pstResp->pu8Data) || (0u == pstResp->u32Len) ||
      (DC_ERR_OK !=
       dc_json_parse((const char *)pstResp->pu8Data, pstResp->u32Len, &pstDoc, &stParseErr)) ||
      (DC_JSON_OBJ != pstDoc->eType))
  {
    dc_json_free(pstDoc);
    (void)dc_err_set(&pstCli->stErr, DC_ERR_IO, "invalid sync response JSON");
    dc__cli_finish(pstCli, DC_ERR_IO);
    return;
  }
  if (DC__CLI_ST_HELLO == pstCli->ePhase)
  {
    dc__cli_handle_hello(pstCli, pstDoc);
  }
  else if (DC__CLI_ST_PUSH == pstCli->ePhase)
  {
    pstCli->i64PushAcc += dc_jget_int(pstDoc, "accepted", 0);
    pstCli->i64PushDup += dc_jget_int(pstDoc, "skipped_dup", 0);
    dc__cli_advance(pstCli);
  }
  else if (DC__CLI_ST_PULL == pstCli->ePhase)
  {
    dc__cli_handle_pull_resp(pstCli, pstDoc);
  }
  else if (DC__CLI_ST_BLOB == pstCli->ePhase)
  {
    dc__cli_handle_blob_resp(pstCli, pstDoc);
  }
  dc_json_free(pstDoc);
  return;
}

static void dc__cli_send_push_batch(dm_io dc__sync_cli_st *pstCli)
{
  const dc__cli_stream_st *pstCur = &pstCli->pstStreams[pstCli->uStreamIdx];
  dc_json_st *pstArr = dc_json_new_arr();
  dc_json_st *pstReq = dc_json_new_obj();
  size_t uUsedB = 128u;
  size_t uCount = 0u;

  while ((pstCli->uPushCursor < pstCli->stPushLedger.uLen) && (uCount < DC__SYNC_BATCH_MAX_COUNT))
  {
    dc_json_st *pstEv = dc_event_to_json(&pstCli->stPushLedger.pstEvents[pstCli->uPushCursor]);
    dc_sb_st stSer;

    if (NULL == pstEv)
    {
      break;
    }
    dc_sb_init(&stSer);
    (void)dc_json_serialize(pstEv, DM_FALSE, &stSer);
    if ((uCount > 0u) && ((uUsedB + stSer.uLen + 2u) > DC__SYNC_PUSH_BUDGET))
    {
      dc_sb_free(&stSer);
      dc_json_free(pstEv);
      break;
    }
    uUsedB += stSer.uLen + 2u;
    dc_sb_free(&stSer);
    (void)dc_json_arr_push(pstArr, pstEv);
    pstCli->uPushCursor++;
    uCount++;
  }
  dc_jset_str(pstReq, "stream", pstCur->pcStream);
  dc_jset_opt_str(pstReq, "project", pstCur->pcProject);
  dc_jset_opt_str(pstReq, "stage_id", pstCur->pcStage);
  (void)dc_json_obj_set(pstReq, "events", pstArr);
  dc__cli_send_json(pstCli, DC_OP_PUSH_EVENTS, pstReq);
  dc_json_free(pstReq);
  return;
}

static void dc__cli_advance(dm_io dc__sync_cli_st *pstCli)
{
  if (DC__CLI_ST_PUSH == pstCli->ePhase)
  {
    if (pstCli->uStreamIdx >= pstCli->uStreamLen)
    {
      pstCli->ePhase = DC__CLI_ST_BLOB;
      pstCli->uBlobIdx = 0u;
      pstCli->uBlobOffset = 0u;
      dc_sb_clear(&pstCli->stBlobBuf);
    }
    else
    {
      const dc__cli_stream_st *pstCur = &pstCli->pstStreams[pstCli->uStreamIdx];
      if ((0u == pstCli->uPushCursor) && (0u == pstCli->stPushLedger.uLen))
      {
        dc_sb_st stFile;
        dc_sb_st stLock;
        dc_lock_guard_st stGuard;
        dc_error_st stIgn;
        dc__stream_ref_st stRef = {pstCur->pcStream, pstCur->pcProject, pstCur->pcStage, DM_FALSE};
        dc_sb_init(&stFile);
        dc_sb_init(&stLock);
        dc_err_clear(&stIgn);
        if ((DC_ERR_OK ==
             dc__sync_stream_paths(pstCli->pstOpt->pcDataDir, &stRef, &stFile, &stLock)) &&
            (DC_ERR_OK == dc_lock_acquire(stLock.pcData, &stGuard, &stIgn)))
        {
          (void)dc_store_load(stFile.pcData, &pstCli->stPushLedger, &stIgn);
          dc_lock_release(&stGuard);
        }
        dc_sb_free(&stLock);
        dc_sb_free(&stFile);
      }
      if (pstCli->uPushCursor < pstCli->stPushLedger.uLen)
      {
        dc__cli_send_push_batch(pstCli);
        return;
      }
      dc_ledger_free(&pstCli->stPushLedger);
      pstCli->uPushCursor = 0u;
      pstCli->ePhase = DC__CLI_ST_PULL;
      pstCli->u64PullAfter = dc__cli_watermark_get(pstCli, pstCur->pcWatermarkKey);
    }
  }
  if (DC__CLI_ST_PULL == pstCli->ePhase)
  {
    const dc__cli_stream_st *pstCur = &pstCli->pstStreams[pstCli->uStreamIdx];
    dc_json_st *pstReq = dc_json_new_obj();
    dc_jset_str(pstReq, "stream", pstCur->pcStream);
    dc_jset_opt_str(pstReq, "project", pstCur->pcProject);
    dc_jset_opt_str(pstReq, "stage_id", pstCur->pcStage);
    dc_jset_int(pstReq, "after_seq", (int64)pstCli->u64PullAfter);
    dc_jset_int(pstReq, "limit", (int64)DC__SYNC_BATCH_MAX_COUNT);
    dc_jset_int(pstReq, "max_bytes", (int64)DC__SYNC_BATCH_MAX_BYTES);
    dc__cli_send_json(pstCli, DC_OP_PULL_EVENTS, pstReq);
    dc_json_free(pstReq);
    return;
  }
  if (DC__CLI_ST_BLOB == pstCli->ePhase)
  {
    if (pstCli->uBlobIdx < pstCli->uBlobLen)
    {
      const dc__cli_blob_st *pstB = &pstCli->pstBlobs[pstCli->uBlobIdx];
      dc_json_st *pstReq = dc_json_new_obj();
      dc_jset_str(pstReq, "project", pstB->pcProject);
      dc_jset_str(pstReq, "stage_id", pstB->pcStage);
      dc_jset_str(pstReq, "name", pstB->pcName);
      dc_jset_int(pstReq, "offset", (int64)pstCli->uBlobOffset);
      dc_jset_int(pstReq, "max_bytes", (int64)DC__SYNC_BLOB_CHUNK_MAX);
      dc__cli_send_json(pstCli, DC_OP_PULL_BLOB, pstReq);
      dc_json_free(pstReq);
      return;
    }
    dc__cli_save_state(pstCli);
    pstCli->ePhase = DC__CLI_ST_DONE;
    dc__cli_finish(pstCli, DC_ERR_OK);
  }
  return;
}

static void dc__cli_conn_cb(dm_in dm_link_conn_ev_et eEv, dm_in dm_conn_id_t u64ConnID,
                            dm_in int iErr, dm_io void *pvUser)
{
  dc__sync_cli_st *pstCli = (dc__sync_cli_st *)pvUser;

  if ((NULL == pstCli) || (DM_TRUE == pstCli->bFinished))
  {
    return;
  }
  if (DM_LINK_EV_OPEN == eEv)
  {
    dc_json_st *pstReq = dc_json_new_obj();
    pstCli->u64ConnID = u64ConnID;
    pstCli->ePhase = DC__CLI_ST_HELLO;
    dc_jset_int(pstReq, "proto_ver", 1);
    dc_jset_str(pstReq, "device", pstCli->acDevice);
    dc__cli_send_json(pstCli, DC_OP_HELLO, pstReq);
    dc_json_free(pstReq);
  }
  else if (DM_LINK_EV_OPEN_FAIL == eEv)
  {
    (void)dc_err_set(&pstCli->stErr, DC_ERR_AUTH, "mTLS dial/handshake failed (err=%d)", iErr);
    dc__cli_finish(pstCli, DC_ERR_AUTH);
  }
  else if (DM_LINK_EV_CLOSE == eEv)
  {
    pstCli->u64ConnID = DM_CONN_ID_INVALID;
    if (DC__CLI_ST_DONE != pstCli->ePhase)
    {
      (void)dc_err_set(&pstCli->stErr, DC_ERR_AUTH,
                       "mTLS peer closed connection unexpectedly (err=%d)", iErr);
      dc__cli_finish(pstCli, DC_ERR_AUTH);
    }
  }
  return;
}

static void dc__cli_cleanup(dm_io dc__sync_cli_st *pstCli)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstCli->uStreamLen; uIdx++)
  {
    dc_mem_free(pstCli->pstStreams[uIdx].pcStream);
    dc_mem_free(pstCli->pstStreams[uIdx].pcProject);
    dc_mem_free(pstCli->pstStreams[uIdx].pcStage);
    dc_mem_free(pstCli->pstStreams[uIdx].pcWatermarkKey);
  }
  dc_mem_free(pstCli->pstStreams);
  for (uIdx = 0u; uIdx < pstCli->uBlobLen; uIdx++)
  {
    dc_mem_free(pstCli->pstBlobs[uIdx].pcProject);
    dc_mem_free(pstCli->pstBlobs[uIdx].pcStage);
    dc_mem_free(pstCli->pstBlobs[uIdx].pcName);
    dc_mem_free(pstCli->pstBlobs[uIdx].pcSha256);
  }
  dc_mem_free(pstCli->pstBlobs);
  dc_ledger_free(&pstCli->stPushLedger);
  dc_sb_free(&pstCli->stBlobBuf);
  dc_json_free(pstCli->pstStateDoc);
  return;
}

dc_err_code_et dc_sync_client_run(dm_in const dc_sync_opt_st *pstOpt, dm_out dc_sb_st *pstOutJson,
                                  dm_out dc_error_st *pstErr)
{
  dc__sync_cli_st stCli;
  dc_sync_opt_st stResolvedOpt;
  dm_link_tls_opt_st stTls;
  dm_loop_st *pstLoop = dm_default_loop();
  char acEnvDir[512];
  const char *pcHost = NULL;
  int iRc = 0;

  dc_err_clear(pstErr);
  if (NULL != pstOutJson)
  {
    dc_sb_clear(pstOutJson);
  }
  if ((NULL == pstOpt) || (0u == pstOpt->u16Port) || (NULL == pstOpt->pcCertPem) ||
      (NULL == pstOpt->pcKeyPem) || (NULL == pstOpt->pcCaPem) || (NULL == pstOutJson))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS,
                      "sync requires --data-dir, --host, --port, --cert, --key, --ca");
  }
  stResolvedOpt = *pstOpt;
  if ((NULL == stResolvedOpt.pcDataDir) || ('\0' == stResolvedOpt.pcDataDir[0]))
  {
    if ((DM_OK == dc_plat_getenv("DAO_CODE_DATA_DIR", acEnvDir, sizeof(acEnvDir))) &&
        ('\0' != acEnvDir[0]))
    {
      stResolvedOpt.pcDataDir = acEnvDir;
    }
    else
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "sync requires --data-dir (or DAO_CODE_DATA_DIR)");
    }
  }
  if (DM_OK != dm_fs_mkdir_p(stResolvedOpt.pcDataDir, 0755))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to create data_dir: %s", stResolvedOpt.pcDataDir);
  }
  memset(&stCli, 0, sizeof(stCli));
  stCli.pstOpt = &stResolvedOpt;
  stCli.u32TimeoutMs =
      (pstOpt->u32TimeoutMs > 0u) ? pstOpt->u32TimeoutMs : DC__SYNC_DEFAULT_TIMEOUT_MS;
  (void)dc_plat_hostname(stCli.acDevice, sizeof(stCli.acDevice));
  dc_ledger_init(&stCli.stPushLedger);
  dc_sb_init(&stCli.stBlobBuf);
  dc_err_clear(&stCli.stErr);
  dc__cli_load_state(&stCli);

  iRc = dm_link_init();
  if (DM_SUCCESS != iRc)
  {
    dc__cli_cleanup(&stCli);
    return dc_err_set(pstErr, DC_ERR_IO, "dm_link_init failed: %d", iRc);
  }
  memset(&stTls, 0, sizeof(stTls));
  stTls.pcCertPem = pstOpt->pcCertPem;
  stTls.pcKeyPem = pstOpt->pcKeyPem;
  stTls.pcCaPem = pstOpt->pcCaPem;
  stTls.pcServerName = pstOpt->pcServerName;
  stTls.bVerifyPeer = 1u;
  iRc = dm_link_tls_config_set(&stTls);
  if (DM_SUCCESS != iRc)
  {
    dm_link_fini();
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
    dc__cli_cleanup(&stCli);
    return dc_err_set(pstErr, DC_ERR_AUTH, "dm_link_tls_config_set failed: %d", iRc);
  }

  dm_link_conn_cb_set(dc__cli_conn_cb, &stCli);
  pcHost = ((NULL != pstOpt->pcHost) && ('\0' != pstOpt->pcHost[0])) ? pstOpt->pcHost : "127.0.0.1";
  iRc = dm_link_dial(DM_LINK_PROTO_TLS, pcHost, pstOpt->u16Port, &stCli);
  if (DM_SUCCESS != iRc)
  {
    dm_link_fini();
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
    dc__cli_cleanup(&stCli);
    return dc_err_set(pstErr, DC_ERR_IO, "dm_link_dial TLS failed: %d", iRc);
  }

  (void)dm_run(pstLoop, DM_RUN_DEFAULT);
  if (DM_FALSE == stCli.bFinished)
  {
    dc__cli_finish(&stCli, DC_ERR_IO);
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
  }
  else
  {
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
  }

  if (DC_ERR_OK == stCli.eResult)
  {
    dc_json_st *pstRes = dc_json_new_obj();
    if (NULL != pstRes)
    {
      const dc_jpack_field_st astR[] = {
          DC_JP_B("ok", DM_TRUE),
          DC_JP_S("server_device", stCli.acServerDevice),
          DC_JP_I("pushed_accepted", stCli.i64PushAcc),
          DC_JP_I("pushed_skipped_dup", stCli.i64PushDup),
          DC_JP_I("pulled_accepted", stCli.i64PullAcc),
          DC_JP_I("pulled_skipped_dup", stCli.i64PullDup),
          DC_JP_I("blobs_downloaded", stCli.i64BlobsOk),
          DC_JP_I("streams_synced", (int64)stCli.uStreamLen),
      };
      (void)dc_jpack(pstRes, astR, sizeof(astR) / sizeof(astR[0]));
      (void)dc_json_serialize(pstRes, DM_FALSE, pstOutJson);
      dc_json_free(pstRes);
    }
  }
  else if (NULL != pstErr)
  {
    *pstErr = stCli.stErr;
    if (DC_ERR_OK == pstErr->eCode)
    {
      (void)dc_err_set(pstErr, stCli.eResult, "sync failed");
    }
  }
  dc__cli_cleanup(&stCli);
  return stCli.eResult;
}
