/**
 ******************************************************************************
 * @file    dao_records.c
 * @author  dao
 * @version 0.2.0
 * @brief   JSONL 只追加账本、DM 跨进程排他锁与单设备单调高水位归并加载。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/adapter.h>
#include <dm/flock.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>    /* isalnum / isspace / tolower */
#include <inttypes.h> /* PRId64 / PRIx64 */
#include <limits.h>   /* INT64_MIN */
#include <stdio.h>    /* snprintf */
#include <stdlib.h>   /* qsort */
#include <string.h>   /* memcmp / memset / strcmp / strlen / strstr */

struct dao_lock_s
{
  dm_flock_t *pstFlock;
  bool_t bInProcLocked;
};

static dm_once_t g_stRecOnce = DM_ONCE_INIT;
static dm_mutex_t g_stInProcLockMutex;
static dm_mutex_t g_stSeqMutex;
static uint64 g_u64GlobalEventSeq = 0u;

static void dao__records_globals_init(void)
{
  (void)dm_mutex_init(&g_stInProcLockMutex);
  (void)dm_mutex_init(&g_stSeqMutex);
  return;
}

static uint64 dao__records_next_seq(void)
{
  uint64 u64Seq = 0u;

  dm_once(&g_stRecOnce, dao__records_globals_init);
  dm_mutex_lock(&g_stSeqMutex);
  u64Seq = g_u64GlobalEventSeq++;
  dm_mutex_unlock(&g_stSeqMutex);
  return u64Seq;
}

/* ==========================================================================
 * 角色与身份辅助
 * ========================================================================== */

const char *dao_role_zh(dm_in dao_role_et eRole)
{
  switch (eRole)
  {
  case DAO_ROLE_POST:
    return "\xe5\xb2\x97\xe4\xbd\x8d";
  case DAO_ROLE_QC:
    return "\xe8\xb4\xa8\xe6\xa3\x80";
  case DAO_ROLE_DIRECTOR:
    return "\xe6\x80\xbb\xe7\x9b\x91";
  case DAO_ROLE_USER:
    return "\xe7\x94\xa8\xe6\x88\xb7";
  case DAO_ROLE_MEASURE:
    return "\xe6\xb5\x8b\xe9\x87\x8f";
  default:
    return "\xe5\xb2\x97\xe4\xbd\x8d";
  }
}

bool_t dao_role_parse(dm_in const char *pcStr, dm_out dao_role_et *peOut)
{
  dao_sb_st stCompact;
  const char *pcCur = NULL;
  bool_t bOk = DM_TRUE;

  if ((NULL == pcStr) || (NULL == peOut))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stCompact);
  for (pcCur = pcStr; '\0' != *pcCur; pcCur++)
  {
    if (0 == isspace((unsigned char)*pcCur))
    {
      (void)dao_sb_append_ch(&stCompact, (char)tolower((unsigned char)*pcCur));
    }
  }
  if ((0 == strcmp(stCompact.pcData, "\xe5\xb2\x97\xe4\xbd\x8d")) ||
      (0 == strcmp(stCompact.pcData, "post")))
  {
    *peOut = DAO_ROLE_POST;
  }
  else if ((0 == strcmp(stCompact.pcData, "\xe8\xb4\xa8\xe6\xa3\x80")) ||
           (0 == strcmp(stCompact.pcData, "\xe7\xba\xa2\xe9\x98\x9f")) ||
           (0 == strcmp(stCompact.pcData, "qa")) || (0 == strcmp(stCompact.pcData, "qc")))
  {
    *peOut = DAO_ROLE_QC;
  }
  else if ((0 == strcmp(stCompact.pcData, "\xe6\x80\xbb\xe7\x9b\x91")) ||
           (0 == strcmp(stCompact.pcData, "\xe6\x80\xbb\xe6\x8e\xa7")) ||
           (0 == strcmp(stCompact.pcData, "\xe4\xb8\xbb\xe6\x8e\xa7")) ||
           (0 == strcmp(stCompact.pcData, "director")))
  {
    *peOut = DAO_ROLE_DIRECTOR;
  }
  else if ((0 == strcmp(stCompact.pcData, "\xe7\x94\xa8\xe6\x88\xb7")) ||
           (0 == strcmp(stCompact.pcData, "\xe4\xbd\xa0")) ||
           (0 == strcmp(stCompact.pcData, "user")))
  {
    *peOut = DAO_ROLE_USER;
  }
  else if ((0 == strcmp(stCompact.pcData, "\xe6\xb5\x8b\xe9\x87\x8f")) ||
           (0 == strcmp(stCompact.pcData, "measure")) || (0 == strcmp(stCompact.pcData, "meas")))
  {
    *peOut = DAO_ROLE_MEASURE;
  }
  else
  {
    bOk = DM_FALSE;
  }
  dao_sb_free(&stCompact);
  return bOk;
}

dao_err_code_et dao_actor_post(dm_in const char *pcName, dm_out dao_sb_st *pstOut)
{
  const char *pcStart = NULL;
  size_t uLen = 0u;
  size_t uCut = 0u;
  size_t uIdx = 0u;

  dao_sb_clear(pstOut);
  if (NULL == pcName)
  {
    return DAO_ERR_OK;
  }
  pcStart = pcName;
  while (0 != isspace((unsigned char)*pcStart))
  {
    pcStart++;
  }
  uLen = strlen(pcStart);
  while ((uLen > 0u) && (0 != isspace((unsigned char)pcStart[uLen - 1u])))
  {
    uLen--;
  }
  uCut = uLen;
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if ('.' == pcStart[uIdx])
    {
      uCut = uIdx;
      break;
    }
    /* U+00B7 (C2 B7) */
    if ((uIdx + 2u <= uLen) && (0 == memcmp(pcStart + uIdx, "\xc2\xb7", 2u)))
    {
      uCut = uIdx;
      break;
    }
    /* U+30FB (E3 83 BB) */
    if ((uIdx + 3u <= uLen) && (0 == memcmp(pcStart + uIdx, "\xe3\x83\xbb", 3u)))
    {
      uCut = uIdx;
      break;
    }
  }
  while ((uCut > 0u) && (0 != isspace((unsigned char)pcStart[uCut - 1u])))
  {
    uCut--;
  }
  return dao_sb_append_n(pstOut, pcStart, (uCut > 0u) ? uCut : uLen);
}

dao_err_code_et dao_actor_label(dm_in const dao_actor_st *pstActor, dm_out dao_sb_st *pstOut)
{
  const char *pcZh = NULL;
  const char *pcName = NULL;

  dao_sb_clear(pstOut);
  if (NULL == pstActor)
  {
    return DAO_ERR_ARGS;
  }
  pcZh = dao_role_zh(pstActor->eRole);
  pcName = (NULL != pstActor->pcName) ? pstActor->pcName : pcZh;
  if ((NULL != pstActor->pcRelay) && ('\0' != pstActor->pcRelay[0]))
  {
    return dao_sb_appendf(
        pstOut, "%s\xef\xbc\x88\xe6\x80\xbb\xe7\x9b\x91\xe8\xbd\xac\xe8\xbe\xbe\xef\xbc\x89", pcZh);
  }
  if (0 == strcmp(pcName, pcZh))
  {
    return dao_sb_append(pstOut, pcName);
  }
  return dao_sb_appendf(pstOut, "%s\xef\xbc\x88%s\xef\xbc\x89", pcName, pcZh);
}

dao_err_code_et dao_actor_copy(dm_in const dao_actor_st *pstSrc, dm_out dao_actor_st *pstDst)
{
  memset(pstDst, 0, sizeof(*pstDst));
  if (NULL == pstSrc)
  {
    return DAO_ERR_ARGS;
  }
  pstDst->eRole = pstSrc->eRole;
  pstDst->bVerified = pstSrc->bVerified;
  pstDst->pcName = dao_strdup_tag(
      (NULL != pstSrc->pcName) ? pstSrc->pcName : dao_role_zh(pstSrc->eRole), DAO_MEM_TAG_STATE);
  pstDst->pcPlatform =
      dao_strdup_tag((NULL != pstSrc->pcPlatform) ? pstSrc->pcPlatform : "cli", DAO_MEM_TAG_STATE);
  if (NULL != pstSrc->pcRelay)
  {
    pstDst->pcRelay = dao_strdup_tag(pstSrc->pcRelay, DAO_MEM_TAG_STATE);
  }
  if (NULL != pstSrc->pcRelayBy)
  {
    pstDst->pcRelayBy = dao_strdup_tag(pstSrc->pcRelayBy, DAO_MEM_TAG_STATE);
  }
  if ((NULL == pstDst->pcName) || (NULL == pstDst->pcPlatform))
  {
    dao_actor_free(pstDst);
    return DAO_ERR_IO;
  }
  return DAO_ERR_OK;
}

void dao_actor_free(dm_io dao_actor_st *pstActor)
{
  if (NULL == pstActor)
  {
    return;
  }
  dao_mem_free(pstActor->pcName);
  dao_mem_free(pstActor->pcPlatform);
  dao_mem_free(pstActor->pcRelay);
  dao_mem_free(pstActor->pcRelayBy);
  memset(pstActor, 0, sizeof(*pstActor));
  return;
}

/* ==========================================================================
 * 本机设备名解析与存储句柄
 * ========================================================================== */

static bool_t dao__env_nonempty(dm_in const char *pcKey, dm_out dao_sb_st *pstOut)
{
  char acBuf[512];
  const char *pcS = NULL;
  size_t uLen = 0u;

  if (DM_OK != dao_plat_getenv(pcKey, acBuf, sizeof(acBuf)))
  {
    return DM_FALSE;
  }
  pcS = acBuf;
  while (0 != isspace((unsigned char)*pcS))
  {
    pcS++;
  }
  uLen = strlen(pcS);
  while ((uLen > 0u) && (0 != isspace((unsigned char)pcS[uLen - 1u])))
  {
    uLen--;
  }
  if (0u == uLen)
  {
    return DM_FALSE;
  }
  dao_sb_clear(pstOut);
  return (DAO_ERR_OK == dao_sb_append_n(pstOut, pcS, uLen)) ? DM_TRUE : DM_FALSE;
}

#define DAO__DEVICE_NAME_MAX 32u
#define DAO__DEVICE_PREFIX_LEN 25u

static uint32 dao__fnv1a_32(dm_in const char *pcData, dm_in size_t uLen)
{
  uint32 u32H = 2166136261u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    u32H ^= (uint32)(unsigned char)pcData[uIdx];
    u32H *= 16777619u;
  }
  return u32H;
}

dao_err_code_et dao_records_sanitize_device_name(dm_in const char *pcRaw, dm_in size_t uRawLen,
                                                 dm_out dao_sb_st *pstOut)
{
  dao_sb_st stClean;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstOut)
  {
    return DAO_ERR_ARGS;
  }
  dao_sb_clear(pstOut);
  if ((NULL == pcRaw) || (0u == uRawLen))
  {
    return dao_sb_append(pstOut, "local");
  }
  dao_sb_init(&stClean);
  for (uIdx = 0u; uIdx < uRawLen; uIdx++)
  {
    unsigned char uc = (unsigned char)pcRaw[uIdx];
    bool_t bOk = ((('A' <= uc) && (uc <= 'Z')) || (('a' <= uc) && (uc <= 'z')) ||
                  (('0' <= uc) && (uc <= '9')) || ('-' == uc) || ('_' == uc))
                     ? DM_TRUE
                     : DM_FALSE;
    char cClean = (DM_TRUE == bOk) ? (char)uc : '_';
    eRc = dao_sb_append_ch(&stClean, cClean);
    if (DAO_ERR_OK != eRc)
    {
      dao_sb_free(&stClean);
      return eRc;
    }
  }
  if (0u == stClean.uLen)
  {
    dao_sb_free(&stClean);
    return dao_sb_append(pstOut, "local");
  }
  if (stClean.uLen > DAO__DEVICE_NAME_MAX)
  {
    uint32 u32Hash = dao__fnv1a_32(stClean.pcData, stClean.uLen);
    uint32 u32Tag24 = (u32Hash ^ (u32Hash >> 24u)) & 0x00FFFFFFu;
    eRc = dao_sb_append_n(pstOut, stClean.pcData, DAO__DEVICE_PREFIX_LEN);
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_sb_appendf(pstOut, "_%06x", (unsigned)u32Tag24);
    }
  }
  else
  {
    eRc = dao_sb_append_n(pstOut, stClean.pcData, stClean.uLen);
  }
  dao_sb_free(&stClean);
  return eRc;
}

dao_err_code_et dao_records_device_name(dm_out dao_sb_st *pstOut)
{
  dao_sb_st stRaw;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstOut)
  {
    return DAO_ERR_ARGS;
  }
  dao_sb_clear(pstOut);
  dao_sb_init(&stRaw);
  if ((DM_FALSE == dao__env_nonempty("DAO_DEVICE", &stRaw)) &&
      (DAO_ERR_OK != dao_plat_hostname_raw(&stRaw)) &&
      (DM_FALSE == dao__env_nonempty("COMPUTERNAME", &stRaw)) &&
      (DM_FALSE == dao__env_nonempty("HOSTNAME", &stRaw)))
  {
    char *pcEtc = NULL;
    size_t uEtcLen = 0u;
    if (DM_OK == dm_fs_read_file("/etc/hostname", 1024u, &pcEtc, &uEtcLen))
    {
      size_t uEnd = uEtcLen;
      while ((uEnd > 0u) && (0 != isspace((unsigned char)pcEtc[uEnd - 1u])))
      {
        uEnd--;
      }
      if (uEnd > 0u)
      {
        (void)dao_sb_append_n(&stRaw, pcEtc, uEnd);
      }
      dm_free(pcEtc);
    }
  }
  eRc = dao_records_sanitize_device_name(stRaw.pcData, stRaw.uLen, pstOut);
  dao_sb_free(&stRaw);
  return eRc;
}

dao_err_code_et dao_records_store_init(dm_in const char *pcDir, dm_in const char *pcDevice,
                                       dm_out dao_record_store_st *pstStore)
{
  dao_sb_st stDev;

  memset(pstStore, 0, sizeof(*pstStore));
  if ((NULL == pcDir) || ('\0' == pcDir[0]))
  {
    return DAO_ERR_ARGS;
  }
  pstStore->pcDir = dao_strdup_tag(pcDir, DAO_MEM_TAG_STATE);
  dao_sb_init(&stDev);
  if ((NULL != pcDevice) && ('\0' != pcDevice[0]))
  {
    (void)dao_records_sanitize_device_name(pcDevice, strlen(pcDevice), &stDev);
  }
  else
  {
    (void)dao_records_device_name(&stDev);
  }
  pstStore->pcDevice =
      dao_strdup_tag((NULL != stDev.pcData) ? stDev.pcData : "local", DAO_MEM_TAG_STATE);
  dao_sb_free(&stDev);
  if ((NULL == pstStore->pcDir) || (NULL == pstStore->pcDevice))
  {
    dao_records_store_free(pstStore);
    return DAO_ERR_IO;
  }
  return DAO_ERR_OK;
}

void dao_records_store_free(dm_io dao_record_store_st *pstStore)
{
  if (NULL == pstStore)
  {
    return;
  }
  dao_mem_free(pstStore->pcDir);
  dao_mem_free(pstStore->pcDevice);
  memset(pstStore, 0, sizeof(*pstStore));
  return;
}

/* ==========================================================================
 * 跨进程文件排他锁（DM v3.4 dm_flock_t）
 * ========================================================================== */

dao_err_code_et dao_records_lock_acquire(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                         dm_in uint32 u32WaitSecs, dm_out dao_lock_t **ppstLock,
                                         dm_out dao_error_st *pstErr)
{
  dao_sb_st stDir;
  dao_sb_st stPath;
  dao_lock_t *pstWrap = NULL;
  dm_flock_t *pstFlock = NULL;
  uint32 u32Secs = (0u == u32WaitSecs) ? 30u : u32WaitSecs;
  char acInfo[96];
  int iRc = 0;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]) || (NULL == ppstLock))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid lock parameters");
  }
  *ppstLock = NULL;
  dm_once(&g_stRecOnce, dao__records_globals_init);
  dm_mutex_lock(&g_stInProcLockMutex);

  dao_sb_init(&stDir);
  dao_sb_init(&stPath);
  if ((NULL != pcFlow) && ('\0' != pcFlow[0]))
  {
    (void)dao_sb_appendf(&stDir, "%s/.dao/%s", pcRoot, pcFlow);
  }
  else
  {
    (void)dao_sb_appendf(&stDir, "%s/.dao", pcRoot);
  }
  if (DM_OK != dm_fs_mkdir_p(stDir.pcData, 0755))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to create lock directory");
    goto fail_unlock;
  }
  (void)dao_plat_path_join(&stPath, stDir.pcData, "lock");
  iRc = dm_flock_open(stPath.pcData, &pstFlock);
  if (DM_OK != iRc)
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to open lock file");
    goto fail_unlock;
  }
  iRc = dm_flock_lock(pstFlock, DM_FLOCK_EXCLUSIVE, u32Secs * 1000u);
  if (DM_OK != iRc)
  {
    eRc = dao_err_set(pstErr, (DM_TIMEOUT == iRc) ? DAO_ERR_CONFLICT : DAO_ERR_IO,
                      "failed to acquire lock within %u s", (unsigned)u32Secs);
    goto fail_unlock;
  }
  (void)snprintf(acInfo, sizeof(acInfo), "pid %d time %" PRId64 "\n", (int)dm_os_getpid(),
                 dao_plat_now_ms() / 1000);
  (void)dm_flock_write_info(pstFlock, acInfo);
  pstWrap = (dao_lock_t *)dao_mem_calloc(1u, sizeof(dao_lock_t), DAO_MEM_TAG_STATE);
  if (NULL == pstWrap)
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "out of memory allocating lock handle");
    goto fail_unlock;
  }
  dao_sb_free(&stDir);
  dao_sb_free(&stPath);
  pstWrap->pstFlock = pstFlock;
  pstWrap->bInProcLocked = DM_TRUE;
  *ppstLock = pstWrap;
  return DAO_ERR_OK;

fail_unlock:
  if (NULL != pstFlock)
  {
    dm_flock_close(pstFlock);
  }
  dao_sb_free(&stDir);
  dao_sb_free(&stPath);
  dm_mutex_unlock(&g_stInProcLockMutex);
  return eRc;
}

void dao_records_lock_release(dm_io dao_lock_t *pstLock)
{
  bool_t bUnlock = DM_FALSE;

  if (NULL == pstLock)
  {
    return;
  }
  bUnlock = pstLock->bInProcLocked;
  if (NULL != pstLock->pstFlock)
  {
    dm_flock_close(pstLock->pstFlock);
  }
  dao_mem_free(pstLock);
  if (DM_TRUE == bUnlock)
  {
    dm_mutex_unlock(&g_stInProcLockMutex);
  }
  return;
}

/* ==========================================================================
 * 事件序列化、反序列化与追加落盘
 * ========================================================================== */

static dao_json_st *dao__actor_to_json(dm_in const dao_actor_st *pstActor)
{
  dao_json_st *pstObj = dao_json_new_obj();

  if (NULL == pstObj)
  {
    return NULL;
  }
  (void)dao_json_obj_set(pstObj, "role", dao_json_new_str(dao_role_zh(pstActor->eRole)));
  (void)dao_json_obj_set(pstObj, "name",
                         dao_json_new_str((NULL != pstActor->pcName)
                                              ? pstActor->pcName
                                              : dao_role_zh(pstActor->eRole)));
  (void)dao_json_obj_set(
      pstObj, "platform",
      dao_json_new_str((NULL != pstActor->pcPlatform) ? pstActor->pcPlatform : "cli"));
  if (DM_TRUE == pstActor->bVerified)
  {
    (void)dao_json_obj_set(pstObj, "verified", dao_json_new_bool(DM_TRUE));
  }
  if ((NULL != pstActor->pcRelay) && ('\0' != pstActor->pcRelay[0]))
  {
    (void)dao_json_obj_set(pstObj, "relay", dao_json_new_str(pstActor->pcRelay));
  }
  if ((NULL != pstActor->pcRelayBy) && ('\0' != pstActor->pcRelayBy[0]))
  {
    (void)dao_json_obj_set(pstObj, "relay_by", dao_json_new_str(pstActor->pcRelayBy));
  }
  return pstObj;
}

static dao_json_st *dao__json_clone_val(dm_in const dao_json_st *pstSrc)
{
  dao_sb_st stBuf;
  dao_json_st *pstCopy = NULL;
  dao_error_st stErr;

  if (NULL == pstSrc)
  {
    return dao_json_new_obj();
  }
  dao_sb_init(&stBuf);
  dao_err_clear(&stErr);
  if (DAO_ERR_OK == dao_json_serialize(pstSrc, DM_FALSE, &stBuf))
  {
    (void)dao_json_parse(stBuf.pcData, &pstCopy, &stErr);
  }
  dao_sb_free(&stBuf);
  return pstCopy;
}

static bool_t dao__actor_from_json(dm_in const dao_json_st *pstObj, dm_out dao_actor_st *pstOut)
{
  const dao_json_st *pstF = NULL;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType))
  {
    return DM_FALSE;
  }
  pstF = dao_json_obj_get(pstObj, "role");
  if ((NULL == pstF) || (DAO_JSON_STR != pstF->eType) ||
      (DM_FALSE == dao_role_parse(pstF->u.pcStr, &pstOut->eRole)))
  {
    return DM_FALSE;
  }
  pstF = dao_json_obj_get(pstObj, "name");
  if ((NULL == pstF) || (DAO_JSON_STR != pstF->eType))
  {
    return DM_FALSE;
  }
  pstOut->pcName = dao_strdup_tag(pstF->u.pcStr, DAO_MEM_TAG_STATE);
  pstF = dao_json_obj_get(pstObj, "platform");
  pstOut->pcPlatform = dao_strdup_tag(
      ((NULL != pstF) && (DAO_JSON_STR == pstF->eType)) ? pstF->u.pcStr : "", DAO_MEM_TAG_STATE);
  pstF = dao_json_obj_get(pstObj, "verified");
  if ((NULL != pstF) && (DAO_JSON_BOOL == pstF->eType))
  {
    pstOut->bVerified = pstF->u.bVal;
  }
  pstF = dao_json_obj_get(pstObj, "relay");
  if ((NULL != pstF) && (DAO_JSON_STR == pstF->eType))
  {
    pstOut->pcRelay = dao_strdup_tag(pstF->u.pcStr, DAO_MEM_TAG_STATE);
  }
  pstF = dao_json_obj_get(pstObj, "relay_by");
  if ((NULL != pstF) && (DAO_JSON_STR == pstF->eType))
  {
    pstOut->pcRelayBy = dao_strdup_tag(pstF->u.pcStr, DAO_MEM_TAG_STATE);
  }
  if ((NULL == pstOut->pcName) || (NULL == pstOut->pcPlatform))
  {
    dao_actor_free(pstOut);
    return DM_FALSE;
  }
  return DM_TRUE;
}

static bool_t dao__event_from_json(dm_in const dao_json_st *pstRoot, dm_out dao_event_st *pstOut)
{
  const dao_json_st *pstId = NULL;
  const dao_json_st *pstTs = NULL;
  const dao_json_st *pstDev = NULL;
  const dao_json_st *pstKind = NULL;
  const dao_json_st *pstTask = NULL;
  const dao_json_st *pstData = NULL;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pstRoot) || (DAO_JSON_OBJ != pstRoot->eType))
  {
    return DM_FALSE;
  }
  pstId = dao_json_obj_get(pstRoot, "id");
  pstTs = dao_json_obj_get(pstRoot, "ts");
  pstDev = dao_json_obj_get(pstRoot, "device");
  pstKind = dao_json_obj_get(pstRoot, "kind");
  if ((NULL == pstId) || (DAO_JSON_STR != pstId->eType) || (NULL == pstTs) ||
      ((DAO_JSON_INT != pstTs->eType) && (DAO_JSON_NUM != pstTs->eType)) || (NULL == pstDev) ||
      (DAO_JSON_STR != pstDev->eType) || (NULL == pstKind) || (DAO_JSON_STR != pstKind->eType))
  {
    return DM_FALSE;
  }
  if (DM_FALSE == dao__actor_from_json(dao_json_obj_get(pstRoot, "actor"), &pstOut->stActor))
  {
    return DM_FALSE;
  }
  pstOut->pcId = dao_strdup_tag(pstId->u.pcStr, DAO_MEM_TAG_STATE);
  pstOut->i64Ts = (DAO_JSON_INT == pstTs->eType) ? pstTs->u.i64Val : (int64)pstTs->u.dVal;
  pstOut->pcDevice = dao_strdup_tag(pstDev->u.pcStr, DAO_MEM_TAG_STATE);
  pstOut->pcKind = dao_strdup_tag(pstKind->u.pcStr, DAO_MEM_TAG_STATE);
  pstTask = dao_json_obj_get(pstRoot, "task");
  if ((NULL != pstTask) && (DAO_JSON_STR == pstTask->eType))
  {
    pstOut->pcTask = dao_strdup_tag(pstTask->u.pcStr, DAO_MEM_TAG_STATE);
  }
  pstData = dao_json_obj_get(pstRoot, "data");
  pstOut->pstData = dao__json_clone_val((NULL != pstData) ? pstData : NULL);
  if ((NULL == pstOut->pcId) || (NULL == pstOut->pcDevice) || (NULL == pstOut->pcKind) ||
      (NULL == pstOut->pstData))
  {
    dao_event_free(pstOut);
    return DM_FALSE;
  }
  return DM_TRUE;
}

dao_err_code_et dao_records_append(dm_io dao_record_store_st *pstStore,
                                   dm_in const dao_append_req_st *pstReq,
                                   dm_out dao_event_st *pstOutEv, dm_out dao_error_st *pstErr)
{
  int64 i64Ts = 0;
  uint64 u64Seq = 0u;
  dao_sb_st stId;
  dao_sb_st stLine;
  dao_sb_st stPath;
  dao_json_st *pstEvObj = NULL;
  dao_json_st *pstDataClone = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pstStore) || (NULL == pstReq) || (NULL == pstReq->pstActor) ||
      (NULL == pstReq->pcKind) || ('\0' == pstReq->pcKind[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid append arguments");
  }
  if (DM_TRUE == pstStore->bFakeClock)
  {
    pstStore->i64FakeTs++;
    i64Ts = pstStore->i64FakeTs;
  }
  else
  {
    i64Ts = dao_plat_now_ms();
  }
  u64Seq = dao__records_next_seq();

  dao_sb_init(&stId);
  dao_sb_init(&stLine);
  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stId, "%s-%" PRIx64 "-%x-%" PRIu64, pstStore->pcDevice, (uint64)i64Ts,
                       (unsigned)dm_os_getpid(), u64Seq);
  pstEvObj = dao_json_new_obj();
  pstDataClone = dao__json_clone_val(pstReq->pstData);
  if ((NULL == pstEvObj) || (NULL == pstDataClone))
  {
    dao_json_free(pstEvObj);
    dao_json_free(pstDataClone);
    dao_sb_free(&stId);
    dao_sb_free(&stLine);
    dao_sb_free(&stPath);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory building event JSON");
  }
  (void)dao_json_obj_set(pstEvObj, "id", dao_json_new_str(stId.pcData));
  (void)dao_json_obj_set(pstEvObj, "ts", dao_json_new_int(i64Ts));
  (void)dao_json_obj_set(pstEvObj, "device", dao_json_new_str(pstStore->pcDevice));
  (void)dao_json_obj_set(pstEvObj, "actor", dao__actor_to_json(pstReq->pstActor));
  (void)dao_json_obj_set(pstEvObj, "kind", dao_json_new_str(pstReq->pcKind));
  if ((NULL != pstReq->pcTask) && ('\0' != pstReq->pcTask[0]))
  {
    (void)dao_json_obj_set(pstEvObj, "task", dao_json_new_str(pstReq->pcTask));
  }
  (void)dao_json_obj_set(pstEvObj, "data", pstDataClone);

  eRc = dao_json_serialize(pstEvObj, DM_FALSE, &stLine);
  if (DAO_ERR_OK == eRc)
  {
    if (DM_OK != dm_fs_mkdir_p(pstStore->pcDir, 0755))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to create records dir: %s", pstStore->pcDir);
    }
    else
    {
      (void)dao_sb_appendf(&stPath, "%s/%s.jsonl", pstStore->pcDir, pstStore->pcDevice);
      if (DM_OK != dm_fs_append_line(stPath.pcData, stLine.pcData, stLine.uLen))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to append record line: %s", stPath.pcData);
      }
    }
  }
  if ((DAO_ERR_OK == eRc) && (NULL != pstOutEv))
  {
    (void)dao__event_from_json(pstEvObj, pstOutEv);
  }
  dao_json_free(pstEvObj);
  dao_sb_free(&stId);
  dao_sb_free(&stLine);
  dao_sb_free(&stPath);
  return eRc;
}

/* ==========================================================================
 * 多机 .jsonl 单文件单调高水位归并加载（对齐 records.rs:299-335）
 * ========================================================================== */

typedef struct dao__keyed_ev
{
  int64 i64HighTs;
  size_t uFileIdx;
  size_t uLineIdx;
  dao_event_st stEv;
} dao__keyed_ev_st;

typedef struct dao__keyed_vec
{
  dao__keyed_ev_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao__keyed_vec_st;

static bool_t dao__has_jsonl_ext(dm_in const char *pcName)
{
  size_t uLen = strlen(pcName);
  return ((uLen > 6u) && (0 == dao_strcasecmp(pcName + uLen - 6u, ".jsonl"))) ? DM_TRUE : DM_FALSE;
}

static int dao__collect_jsonl_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  if ((DAO_DIRENT_FILE == iType) && (DM_TRUE == dao__has_jsonl_ext(pcName)))
  {
    (void)dao_sv_push((dao_sv_st *)pvUser, pcName);
  }
  return 0;
}

static dao_err_code_et dao__keyed_push(dm_io dao__keyed_vec_st *pstVec,
                                       dm_in const dao__keyed_ev_st *pstItem)
{
  if (pstVec->uLen == pstVec->uCap)
  {
    size_t uNewCap = 0u;
    dao__keyed_ev_st *pstNew = NULL;
    if (pstVec->uCap > (SIZE_MAX / 2u / sizeof(dao__keyed_ev_st)))
    {
      return DAO_ERR_IO;
    }
    uNewCap = (0u != pstVec->uCap) ? (pstVec->uCap * 2u) : 64u;
    pstNew = (dao__keyed_ev_st *)dao_mem_realloc(
        pstVec->pstItems, uNewCap * sizeof(dao__keyed_ev_st), DAO_MEM_TAG_STATE);
    if (NULL == pstNew)
    {
      return DAO_ERR_IO;
    }
    pstVec->pstItems = pstNew;
    pstVec->uCap = uNewCap;
  }
  pstVec->pstItems[pstVec->uLen++] = *pstItem;
  return DAO_ERR_OK;
}

static int dao__cmp_keyed_ev(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao__keyed_ev_st *pstA = (const dao__keyed_ev_st *)pvA;
  const dao__keyed_ev_st *pstB = (const dao__keyed_ev_st *)pvB;

  if (pstA->i64HighTs < pstB->i64HighTs)
  {
    return -1;
  }
  if (pstA->i64HighTs > pstB->i64HighTs)
  {
    return 1;
  }
  if (pstA->uFileIdx < pstB->uFileIdx)
  {
    return -1;
  }
  if (pstA->uFileIdx > pstB->uFileIdx)
  {
    return 1;
  }
  if (pstA->uLineIdx < pstB->uLineIdx)
  {
    return -1;
  }
  return (pstA->uLineIdx > pstB->uLineIdx) ? 1 : 0;
}

static dao_err_code_et dao__load_one_jsonl(dm_in const char *pcDir, dm_in const char *pcFileName,
                                           dm_in size_t uFileIdx, dm_io dao__keyed_vec_st *pstVec,
                                           dm_io dao_load_report_st *pstRep)
{
  dao_sb_st stPath;
  dao_sb_st stLine;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  const char *pcCur = NULL;
  int64 i64High = INT64_MIN;
  size_t uLineIdx = 0u;

  dao_sb_init(&stPath);
  dao_sb_init(&stLine);
  (void)dao_plat_path_join(&stPath, pcDir, pcFileName);
  if (DM_OK != dm_fs_read_file(stPath.pcData, 0u, &pcRaw, &uRawLen))
  {
    dao_sb_free(&stPath);
    dao_sb_free(&stLine);
    return DAO_ERR_IO;
  }
  dao_sb_free(&stPath);

  pcCur = pcRaw;
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    size_t uSp = 0u;
    dao_json_st *pstDoc = NULL;
    dao_error_st stParseErr;
    dao__keyed_ev_st stItem;

    while ((uLen > 0u) &&
           (('\r' == pcCur[uLen - 1u]) || (' ' == pcCur[uLen - 1u]) || ('\t' == pcCur[uLen - 1u])))
    {
      uLen--;
    }
    while ((uSp < uLen) && ((' ' == pcCur[uSp]) || ('\t' == pcCur[uSp])))
    {
      uSp++;
    }
    if (uSp < uLen)
    {
      dao_sb_clear(&stLine);
      (void)dao_sb_append_n(&stLine, pcCur + uSp, uLen - uSp);
      dao_err_clear(&stParseErr);
      memset(&stItem, 0, sizeof(stItem));
      if ((DAO_ERR_OK == dao_json_parse(stLine.pcData, &pstDoc, &stParseErr)) &&
          (DM_TRUE == dao__event_from_json(pstDoc, &stItem.stEv)))
      {
        if (stItem.stEv.i64Ts > i64High)
        {
          i64High = stItem.stEv.i64Ts;
        }
        stItem.i64HighTs = i64High;
        stItem.uFileIdx = uFileIdx;
        stItem.uLineIdx = uLineIdx;
        if (DAO_ERR_OK != dao__keyed_push(pstVec, &stItem))
        {
          dao_event_free(&stItem.stEv);
          dao_json_free(pstDoc);
          dm_free(pcRaw);
          dao_sb_free(&stLine);
          return DAO_ERR_IO;
        }
      }
      else
      {
        dao_sb_st stBad;
        dao_sb_init(&stBad);
        (void)dao_sb_appendf(&stBad, "%s:%zu malformed JSONL line", pcFileName, uLineIdx + 1u);
        (void)dao_sv_push(&pstRep->stBadLines, stBad.pcData);
        dao_sb_free(&stBad);
      }
      dao_json_free(pstDoc);
    }
    uLineIdx++;
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  dm_free(pcRaw);
  dao_sb_free(&stLine);
  return DAO_ERR_OK;
}

dao_err_code_et dao_records_load(dm_in const dao_record_store_st *pstStore,
                                 dm_out dao_event_list_st *pstOutEvents,
                                 dm_out dao_load_report_st *pstReport, dm_out dao_error_st *pstErr)
{
  dao_sv_st stFiles;
  dao__keyed_vec_st stVec;
  size_t uIdx = 0u;

  memset(pstOutEvents, 0, sizeof(*pstOutEvents));
  memset(pstReport, 0, sizeof(*pstReport));
  dao_sv_init(&pstReport->stBadLines);
  if ((NULL == pstStore) || (NULL == pstStore->pcDir))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid record store");
  }
  if (DM_FALSE == dao_plat_path_is_dir(pstStore->pcDir))
  {
    return DAO_ERR_OK;
  }
  dao_sv_init(&stFiles);
  memset(&stVec, 0, sizeof(stVec));
  (void)dao_plat_scandir(pstStore->pcDir, dao__collect_jsonl_cb, &stFiles);
  dao_sv_sort(&stFiles);

  for (uIdx = 0u; uIdx < stFiles.uLen; uIdx++)
  {
    pstReport->uFiles++;
    if (DAO_ERR_OK !=
        dao__load_one_jsonl(pstStore->pcDir, stFiles.ppcItems[uIdx], uIdx, &stVec, pstReport))
    {
      dao_sv_free(&stFiles);
      for (uIdx = 0u; uIdx < stVec.uLen; uIdx++)
      {
        dao_event_free(&stVec.pstItems[uIdx].stEv);
      }
      dao_mem_free(stVec.pstItems);
      return dao_err_set(pstErr, DAO_ERR_IO, "failed to read records in %s", pstStore->pcDir);
    }
  }
  dao_sv_free(&stFiles);

  if (stVec.uLen > 1u)
  {
    qsort(stVec.pstItems, stVec.uLen, sizeof(dao__keyed_ev_st), dao__cmp_keyed_ev);
  }
  if (stVec.uLen > 0u)
  {
    pstOutEvents->pstItems =
        (dao_event_st *)dao_mem_calloc(stVec.uLen, sizeof(dao_event_st), DAO_MEM_TAG_STATE);
    if (NULL == pstOutEvents->pstItems)
    {
      for (uIdx = 0u; uIdx < stVec.uLen; uIdx++)
      {
        dao_event_free(&stVec.pstItems[uIdx].stEv);
      }
      dao_mem_free(stVec.pstItems);
      return dao_err_set(pstErr, DAO_ERR_IO, "out of memory allocating event list");
    }
    pstOutEvents->uLen = stVec.uLen;
    pstOutEvents->uCap = stVec.uLen;
    for (uIdx = 0u; uIdx < stVec.uLen; uIdx++)
    {
      pstOutEvents->pstItems[uIdx] = stVec.pstItems[uIdx].stEv;
    }
  }
  dao_mem_free(stVec.pstItems);
  pstReport->uEvents = pstOutEvents->uLen;
  return DAO_ERR_OK;
}

static uint64 dao__fnv1a_mix(dm_in uint64 u64H, dm_in const void *pvData, dm_in size_t uLen)
{
  const uint8 *pu8P = (const uint8 *)pvData;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    u64H ^= (uint64)pu8P[uIdx];
    u64H *= 1099511628211ULL;
  }
  return u64H;
}

dao_err_code_et dao_records_dir_sig(dm_in const char *pcDir, dm_out uint64 *pu64OutSig)
{
  dao_sv_st stFiles;
  dao_sb_st stPath;
  uint64 u64H = 14695981039346656037ULL;
  size_t uIdx = 0u;

  if (NULL == pu64OutSig)
  {
    return DAO_ERR_ARGS;
  }
  *pu64OutSig = 0u;
  if ((NULL == pcDir) || (DM_FALSE == dao_plat_path_is_dir(pcDir)))
  {
    *pu64OutSig = u64H;
    return DAO_ERR_OK;
  }
  dao_sv_init(&stFiles);
  dao_sb_init(&stPath);
  (void)dao_plat_scandir(pcDir, dao__collect_jsonl_cb, &stFiles);
  dao_sv_sort(&stFiles);
  u64H = dao__fnv1a_mix(u64H, &stFiles.uLen, sizeof(stFiles.uLen));
  for (uIdx = 0u; uIdx < stFiles.uLen; uIdx++)
  {
    int64 i64Mt = 0;
    uint64 u64Sz = 0u;
    (void)dao_plat_path_join(&stPath, pcDir, stFiles.ppcItems[uIdx]);
    (void)dao_plat_file_mtime_size(stPath.pcData, &i64Mt, &u64Sz);
    u64H = dao__fnv1a_mix(u64H, stFiles.ppcItems[uIdx], strlen(stFiles.ppcItems[uIdx]));
    u64H = dao__fnv1a_mix(u64H, &i64Mt, sizeof(i64Mt));
    u64H = dao__fnv1a_mix(u64H, &u64Sz, sizeof(u64Sz));
  }
  dao_sb_free(&stPath);
  dao_sv_free(&stFiles);
  *pu64OutSig = u64H;
  return DAO_ERR_OK;
}

void dao_event_free(dm_io dao_event_st *pstEv)
{
  if (NULL == pstEv)
  {
    return;
  }
  dao_mem_free(pstEv->pcId);
  dao_mem_free(pstEv->pcDevice);
  dao_actor_free(&pstEv->stActor);
  dao_mem_free(pstEv->pcKind);
  dao_mem_free(pstEv->pcTask);
  dao_json_free(pstEv->pstData);
  memset(pstEv, 0, sizeof(*pstEv));
  return;
}

void dao_event_list_free(dm_io dao_event_list_st *pstList)
{
  size_t uIdx = 0u;

  if (NULL == pstList)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstList->uLen; uIdx++)
  {
    dao_event_free(&pstList->pstItems[uIdx]);
  }
  dao_mem_free(pstList->pstItems);
  memset(pstList, 0, sizeof(*pstList));
  return;
}

void dao_load_report_free(dm_io dao_load_report_st *pstRep)
{
  if (NULL == pstRep)
  {
    return;
  }
  dao_sv_free(&pstRep->stBadLines);
  memset(pstRep, 0, sizeof(*pstRep));
  return;
}
