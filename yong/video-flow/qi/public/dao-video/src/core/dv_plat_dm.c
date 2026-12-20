/**
 ******************************************************************************
 * @file    dv_plat_dm.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   DM v3.5.3 平台适配层（零 OS 宏泄露到业务层，含 dm_ext_proc 隔离执行、
 *          流式 WAV chunk 头解析、realpath 规范化、flock 锁追加审计、scandir 与 SHA-256）。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <dm.h>
#include <dm/flock.h>
#include <dm/fs_util.h>
#include <dm/proc_ext.h>
#include <dm/sha256.h>

#include <fcntl.h>    /* O_RDONLY */
#include <limits.h>   /* UINT_MAX */
#include <string.h>   /* memset / strlen / memcpy / memcmp */
#include <sys/stat.h> /* S_IFMT / S_IFREG / S_IFDIR（保证 Windows MSVC 可移植性） */

#define DV__FLOCK_TIMEOUT_MS 10000u
#define DV__SPAWN_DEFAULT_MAX_OUT ((size_t)2u * 1024u * 1024u)
#define DV__SPAWN_DEFAULT_TIMEOUT_MS 600000u

/* ==========================================================================
 * 1. 文件读盘、原子写、锁保护行追加与目录操作
 * ========================================================================== */

dv_err_code_et dv_plat_read_file(dm_in const char *pcPath, dm_in size_t uMaxBytes,
                                 dm_out char **ppcOut, dm_out size_t *puLenOut,
                                 dm_out dv_error_st *pstErr)
{
  int iRc = 0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]) || (NULL == ppcOut))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "invalid file path");
  }
  *ppcOut = NULL;
  if (NULL != puLenOut)
  {
    *puLenOut = 0u;
  }
  iRc = dm_fs_read_file(pcPath, uMaxBytes, ppcOut, puLenOut);
  if (DM_OK == iRc)
  {
    return DV_ERR_OK;
  }
  if (DM_NOT_FOUND == iRc)
  {
    return dv_err_set(pstErr, DV_ERR_NOT_FOUND, "file not found: %s", pcPath);
  }
  if (DM_OVERFLOW == iRc)
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "file exceeds size limit (%zu B): %s", uMaxBytes,
                      pcPath);
  }
  return dv_err_set(pstErr, DV_ERR_IO, "failed to read file: %s", pcPath);
}

void dv_plat_free_file_buf(dm_io char *pcBuf)
{
  if (NULL != pcBuf)
  {
    dm_free(pcBuf);
  }
  return;
}

dv_err_code_et dv_plat_mkdir_p(dm_in const char *pcDir)
{
  if ((NULL == pcDir) || ('\0' == pcDir[0]))
  {
    return DV_ERR_ARGS;
  }
  return (DM_OK == dm_fs_mkdir_p(pcDir, 0755)) ? DV_ERR_OK : DV_ERR_IO;
}

dv_err_code_et dv_plat_write_atomic(dm_in const char *pcPath, dm_in const char *pcData,
                                    dm_in size_t uLen, dm_out dv_error_st *pstErr)
{
  dv_sb_st stParent;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "missing write path");
  }
  dv_sb_init(&stParent);
  if ((DV_ERR_OK == dv_plat_path_parent(pcPath, &stParent)) && (stParent.uLen > 0u))
  {
    (void)dm_fs_mkdir_p(stParent.pcData, 0755);
  }
  dv_sb_free(&stParent);
  if (DM_OK != dm_fs_write_atomic(pcPath, (NULL != pcData) ? pcData : "", uLen, 0644))
  {
    return dv_err_set(pstErr, DV_ERR_IO, "atomic write failed: %s", pcPath);
  }
  return DV_ERR_OK;
}

dv_err_code_et dv_plat_append_line_locked(dm_in const char *pcFilePath,
                                          dm_in const char *pcLockPath, dm_in const char *pcLine,
                                          dm_in size_t uLen, dm_out dv_error_st *pstErr)
{
  dv_sb_st stParent;
  dm_flock_t *pstLock = NULL;
  int iRc = 0;

  if ((NULL == pcFilePath) || (NULL == pcLockPath) || (NULL == pcLine))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "invalid append arguments");
  }
  dv_sb_init(&stParent);
  if ((DV_ERR_OK == dv_plat_path_parent(pcFilePath, &stParent)) && (stParent.uLen > 0u))
  {
    (void)dm_fs_mkdir_p(stParent.pcData, 0755);
  }
  dv_sb_free(&stParent);
  if (DM_OK != dm_flock_open(pcLockPath, &pstLock))
  {
    return dv_err_set(pstErr, DV_ERR_IO, "failed to open lock: %s", pcLockPath);
  }
  if (DM_OK != dm_flock_lock(pstLock, DM_FLOCK_EXCLUSIVE, DV__FLOCK_TIMEOUT_MS))
  {
    dm_flock_close(pstLock);
    return dv_err_set(pstErr, DV_ERR_IO, "failed to acquire lock: %s", pcLockPath);
  }
  iRc = dm_fs_append_line(pcFilePath, pcLine, uLen);
  (void)dm_flock_unlock(pstLock);
  dm_flock_close(pstLock);
  if (DM_OK != iRc)
  {
    return dv_err_set(pstErr, DV_ERR_IO, "append line failed: %s", pcFilePath);
  }
  return DV_ERR_OK;
}

int dv_plat_scandir(dm_in const char *pcDir, dm_in dv_scandir_cb pfCb, dm_io void *pvUser)
{
  dm_fs_st stReq;
  dm_dirent_st stEnt;
  int iRc = 0;

  if ((NULL == pcDir) || ('\0' == pcDir[0]) || (NULL == pfCb))
  {
    return DM_INVALID;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_scandir(NULL, &stReq, pcDir, 0, NULL);
  if (iRc < 0)
  {
    dm_fs_req_cleanup(&stReq);
    return (DM_ENOENT == iRc) ? DM_NOT_FOUND : DM_IO;
  }
  while (DM_EOF != dm_fs_scandir_next(&stReq, &stEnt))
  {
    int iType = DV_DIRENT_UNKNOWN;
    if (DM_DIRENT_FILE == stEnt.type)
    {
      iType = DV_DIRENT_FILE;
    }
    else if (DM_DIRENT_DIR == stEnt.type)
    {
      iType = DV_DIRENT_DIR;
    }
    else if (DM_DIRENT_LINK == stEnt.type)
    {
      iType = DV_DIRENT_LINK;
    }
    if (0 != pfCb(stEnt.name, iType, pvUser))
    {
      break;
    }
  }
  dm_fs_req_cleanup(&stReq);
  return DM_OK;
}

/* ==========================================================================
 * 2. 路径、属性、realpath 边界校验、SHA-256、时间与环境
 * ========================================================================== */

bool_t dv_plat_path_exists(dm_in const char *pcPath)
{
  dm_fs_st stReq;
  int iRc = 0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_lstat(NULL, &stReq, pcPath, NULL);
  dm_fs_req_cleanup(&stReq);
  return (0 == iRc) ? DM_TRUE : DM_FALSE;
}

bool_t dv_plat_path_is_file(dm_in const char *pcPath)
{
  dm_fs_st stReq;
  int iRc = 0;
  uint32 u32Mode = 0u;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_stat(NULL, &stReq, pcPath, NULL);
  u32Mode = (0 == iRc) ? (uint32)(stReq.statbuf.st_mode & S_IFMT) : 0u;
  dm_fs_req_cleanup(&stReq);
  return ((0 == iRc) && (S_IFREG == u32Mode)) ? DM_TRUE : DM_FALSE;
}

bool_t dv_plat_path_is_dir(dm_in const char *pcPath)
{
  dm_fs_st stReq;
  int iRc = 0;
  uint32 u32Mode = 0u;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_stat(NULL, &stReq, pcPath, NULL);
  u32Mode = (0 == iRc) ? (uint32)(stReq.statbuf.st_mode & S_IFMT) : 0u;
  dm_fs_req_cleanup(&stReq);
  return ((0 == iRc) && (S_IFDIR == u32Mode)) ? DM_TRUE : DM_FALSE;
}

dv_err_code_et dv_plat_file_size(dm_in const char *pcPath, dm_out uint64 *pu64SizeOut)
{
  dm_fs_st stReq;
  int iRc = 0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]) || (NULL == pu64SizeOut))
  {
    return DV_ERR_ARGS;
  }
  *pu64SizeOut = 0u;
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_stat(NULL, &stReq, pcPath, NULL);
  if (0 != iRc)
  {
    dm_fs_req_cleanup(&stReq);
    return DV_ERR_NOT_FOUND;
  }
  *pu64SizeOut = (uint64)stReq.statbuf.st_size;
  dm_fs_req_cleanup(&stReq);
  return DV_ERR_OK;
}

dv_err_code_et dv_plat_file_mtime_ms(dm_in const char *pcPath, dm_out int64 *pi64MtimeOut)
{
  dm_fs_st stReq;
  int iRc = 0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]) || (NULL == pi64MtimeOut))
  {
    return DV_ERR_ARGS;
  }
  *pi64MtimeOut = 0;
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_stat(NULL, &stReq, pcPath, NULL);
  if (0 != iRc)
  {
    dm_fs_req_cleanup(&stReq);
    return DV_ERR_NOT_FOUND;
  }
  *pi64MtimeOut = ((int64)stReq.statbuf.st_mtim.tv_sec * 1000LL) +
                  ((int64)stReq.statbuf.st_mtim.tv_nsec / 1000000LL);
  dm_fs_req_cleanup(&stReq);
  return DV_ERR_OK;
}

dv_err_code_et dv_plat_realpath(dm_in const char *pcPath, dm_out dv_sb_st *pstOut)
{
  dm_fs_st stReq;
  int iRc = 0;
  dv_err_code_et eRc = DV_ERR_OK;

  dv_sb_clear(pstOut);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DV_ERR_ARGS;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_realpath(NULL, &stReq, pcPath, NULL);
  if ((0 == iRc) && (NULL != stReq.ptr))
  {
    eRc = dv_sb_append(pstOut, (const char *)stReq.ptr);
  }
  else
  {
    eRc = (DM_ENOENT == iRc) ? DV_ERR_NOT_FOUND : DV_ERR_IO;
  }
  dm_fs_req_cleanup(&stReq);
  return eRc;
}

dv_err_code_et dv_plat_readlink(dm_in const char *pcPath, dm_out dv_sb_st *pstOut)
{
  dm_fs_st stReq;
  int iRc = 0;
  dv_err_code_et eRc = DV_ERR_NOT_FOUND;

  dv_sb_clear(pstOut);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DV_ERR_ARGS;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_readlink(NULL, &stReq, pcPath, NULL);
  if ((0 == iRc) && (NULL != stReq.ptr))
  {
    eRc = dv_sb_append(pstOut, (const char *)stReq.ptr);
  }
  dm_fs_req_cleanup(&stReq);
  return eRc;
}

dv_err_code_et dv_plat_path_join(dm_out dv_sb_st *pstOut, dm_in const char *pcA,
                                 dm_in const char *pcB)
{
  size_t uLenA = 0u;
  dv_err_code_et eRc = DV_ERR_OK;

  dv_sb_clear(pstOut);
  if ((NULL == pcA) || ('\0' == pcA[0]))
  {
    return dv_sb_append(pstOut, (NULL != pcB) ? pcB : "");
  }
  if ((NULL == pcB) || ('\0' == pcB[0]))
  {
    return dv_sb_append(pstOut, pcA);
  }
  uLenA = strlen(pcA);
  while ((uLenA > 1u) && (('/' == pcA[uLenA - 1u]) || ('\\' == pcA[uLenA - 1u])))
  {
    uLenA--;
  }
  while (('/' == *pcB) || ('\\' == *pcB))
  {
    pcB++;
  }
  eRc = dv_sb_append_n(pstOut, pcA, uLenA);
  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  if (('/' != pcA[uLenA - 1u]) && ('\\' != pcA[uLenA - 1u]))
  {
    eRc = dv_sb_append_ch(pstOut, '/');
    if (DV_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  return dv_sb_append(pstOut, pcB);
}

dv_err_code_et dv_plat_path_parent(dm_in const char *pcPath, dm_out dv_sb_st *pstOut)
{
  size_t uLen = 0u;

  dv_sb_clear(pstOut);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DV_ERR_ARGS;
  }
  uLen = strlen(pcPath);
  while ((uLen > 1u) && (('/' == pcPath[uLen - 1u]) || ('\\' == pcPath[uLen - 1u])))
  {
    uLen--;
  }
  while ((uLen > 0u) && ('/' != pcPath[uLen - 1u]) && ('\\' != pcPath[uLen - 1u]))
  {
    uLen--;
  }
  if (0u == uLen)
  {
    return dv_sb_append(pstOut, ".");
  }
  while ((uLen > 1u) && (('/' == pcPath[uLen - 1u]) || ('\\' == pcPath[uLen - 1u])))
  {
    uLen--;
  }
  return dv_sb_append_n(pstOut, pcPath, uLen);
}

bool_t dv_plat_path_is_abs(dm_in const char *pcPath)
{
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  if (('/' == pcPath[0]) || ('\\' == pcPath[0]))
  {
    return DM_TRUE;
  }
  if (('\0' != pcPath[1]) && (':' == pcPath[1]) && (('/' == pcPath[2]) || ('\\' == pcPath[2])))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

bool_t dv_plat_path_inside_dir(dm_in const char *pcBaseCanon, dm_in const char *pcTargetCanon)
{
  size_t uBaseLen = 0u;
  size_t uTgtLen = 0u;

  if ((NULL == pcBaseCanon) || ('\0' == pcBaseCanon[0]) || (NULL == pcTargetCanon) ||
      ('\0' == pcTargetCanon[0]))
  {
    return DM_FALSE;
  }
  uBaseLen = strlen(pcBaseCanon);
  while ((uBaseLen > 1u) &&
         (('/' == pcBaseCanon[uBaseLen - 1u]) || ('\\' == pcBaseCanon[uBaseLen - 1u])))
  {
    uBaseLen--;
  }
  uTgtLen = strlen(pcTargetCanon);
  if (uTgtLen < uBaseLen)
  {
    return DM_FALSE;
  }
  if (0 != memcmp(pcBaseCanon, pcTargetCanon, uBaseLen))
  {
    return DM_FALSE;
  }
  if (uTgtLen == uBaseLen)
  {
    return DM_TRUE;
  }
  if ((1u == uBaseLen) && (('/' == pcBaseCanon[0]) || ('\\' == pcBaseCanon[0])))
  {
    return DM_TRUE;
  }
  return (('/' == pcTargetCanon[uBaseLen]) || ('\\' == pcTargetCanon[uBaseLen])) ? DM_TRUE
                                                                                 : DM_FALSE;
}

const char *dv_plat_path_basename(dm_in const char *pcPath)
{
  const char *pcLast = pcPath;
  const char *pcP = pcPath;

  if (NULL == pcPath)
  {
    return "";
  }
  while ('\0' != *pcP)
  {
    if (('/' == *pcP) || ('\\' == *pcP))
    {
      pcLast = pcP + 1;
    }
    pcP++;
  }
  return pcLast;
}

dv_err_code_et dv_plat_sha256_file_hex(dm_in const char *pcPath, dm_out char acHex65[65])
{
  uint8 auDigest[DM_SHA256_DIGEST_SIZE];
  int iRc = 0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]) || (NULL == acHex65))
  {
    return DV_ERR_ARGS;
  }
  iRc = dm_sha256_file(pcPath, auDigest);
  if (DM_OK != iRc)
  {
    return (DM_NOT_FOUND == iRc) ? DV_ERR_NOT_FOUND : DV_ERR_IO;
  }
  return (DM_OK == dm_sha256_to_hex(auDigest, acHex65, 65u)) ? DV_ERR_OK : DV_ERR_IO;
}

dv_err_code_et dv_plat_sha256_buf_hex(dm_in const void *pvData, dm_in size_t uLen,
                                      dm_out char acHex65[65])
{
  uint8 auDigest[DM_SHA256_DIGEST_SIZE];

  if (NULL == acHex65)
  {
    return DV_ERR_ARGS;
  }
  if (DM_OK != dm_sha256_buf((NULL != pvData) ? pvData : "", uLen, auDigest))
  {
    return DV_ERR_IO;
  }
  return (DM_OK == dm_sha256_to_hex(auDigest, acHex65, 65u)) ? DV_ERR_OK : DV_ERR_IO;
}

int64 dv_plat_now_ms(void)
{
  dm_timeval64_st stTv;

  memset(&stTv, 0, sizeof(stTv));
  if (0 != dm_gettimeofday(&stTv))
  {
    return 0;
  }
  return ((int64)stTv.tv_sec * 1000LL) + ((int64)stTv.tv_usec / 1000LL);
}

uint64 dv_plat_hrtime_ns(void)
{
  return (uint64)dm_hrtime();
}

int dv_plat_getenv(dm_in const char *pcKey, dm_out char *pcBuf, dm_in size_t uBufSz)
{
  size_t uSz = uBufSz;
  int iRc = 0;

  if ((NULL == pcKey) || ('\0' == pcKey[0]) || (NULL == pcBuf) || (0u == uBufSz))
  {
    return DM_INVALID;
  }
  iRc = dm_os_getenv(pcKey, pcBuf, &uSz);
  if (0 == iRc)
  {
    return ('\0' == pcBuf[0]) ? DM_NOT_FOUND : DM_OK;
  }
  if (DM_ENOENT == iRc)
  {
    return DM_NOT_FOUND;
  }
  return (DM_ENOBUFS == iRc) ? DM_OVERFLOW : DM_IO;
}

dv_err_code_et dv_plat_tmpdir(dm_out dv_sb_st *pstOut)
{
  char acBuf[512];
  size_t uSz = sizeof(acBuf);
  size_t uIdx = 0u;

  dv_sb_clear(pstOut);
  if (0 != dm_os_tmpdir(acBuf, &uSz))
  {
    return DV_ERR_IO;
  }
  for (uIdx = 0u; uIdx < uSz; uIdx++)
  {
    if ('\\' == acBuf[uIdx])
    {
      acBuf[uIdx] = '/';
    }
  }
  return dv_sb_append_n(pstOut, acBuf, uSz);
}

dv_err_code_et dv_plat_local_dir(dm_out dv_sb_st *pstOut)
{
  char acEnv[512];

  if (NULL == pstOut)
  {
    return DV_ERR_ARGS;
  }
  dv_sb_clear(pstOut);
  if ((DM_OK == dv_plat_getenv("DAO_LOCAL_DIR", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dv_sb_append(pstOut, acEnv);
  }
  if ((DM_OK == dv_plat_getenv("LOCALAPPDATA", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dv_plat_path_join(pstOut, acEnv, "dao");
  }
  if ((DM_OK == dv_plat_getenv("HOME", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dv_plat_path_join(pstOut, acEnv, ".dao-local");
  }
  return dv_plat_tmpdir(pstOut);
}

dv_err_code_et dv_plat_exepath(dm_out dv_sb_st *pstOut)
{
  char acBuf[1024];
  size_t uSz = sizeof(acBuf);

  if (NULL == pstOut)
  {
    return DV_ERR_ARGS;
  }
  dv_sb_clear(pstOut);
  if (0 != dm_exepath(acBuf, &uSz))
  {
    return DV_ERR_IO;
  }
  return dv_sb_append_n(pstOut, acBuf, uSz);
}

dv_err_code_et dv_plat_random_bytes(dm_out uint8 *pu8Buf, dm_in size_t uLen)
{
  if ((NULL == pu8Buf) || (0u == uLen))
  {
    return DV_ERR_ARGS;
  }
  if (0 != dm_random(NULL, NULL, pu8Buf, uLen, 0u, NULL))
  {
    return DV_ERR_IO;
  }
  return DV_ERR_OK;
}

dv_err_code_et dv_plat_write_secret_0600(dm_in const char *pcPath, dm_in const char *pcData,
                                         dm_in size_t uLen, dm_out dv_error_st *pstErr)
{
  dv_sb_st stParent;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "missing secret file path");
  }
  dv_sb_init(&stParent);
  if ((DV_ERR_OK == dv_plat_path_parent(pcPath, &stParent)) && (stParent.uLen > 0u))
  {
    (void)dm_fs_mkdir_p(stParent.pcData, 0700);
  }
  dv_sb_free(&stParent);
  if (DM_OK != dm_fs_write_atomic(pcPath, (NULL != pcData) ? pcData : "", uLen, 0600))
  {
    return dv_err_set(pstErr, DV_ERR_IO, "atomic secret write failed: %s", pcPath);
  }
  return DV_ERR_OK;
}

void dv_plat_unlink(dm_in const char *pcPath)
{
  dm_fs_st stUnl;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return;
  }
  memset(&stUnl, 0, sizeof(stUnl));
  (void)dm_fs_unlink(NULL, &stUnl, pcPath, NULL);
  dm_fs_req_cleanup(&stUnl);
  return;
}

void dv_plat_rm_rf(dm_in const char *pcPath)
{
  if ((NULL != pcPath) && ('\0' != pcPath[0]))
  {
    (void)dm_fs_rm_rf(pcPath);
  }
  return;
}

bool_t dv_plat_is_windows(void)
{
#ifdef _WIN32
  return DM_TRUE;
#else
  return DM_FALSE;
#endif
}

/* ==========================================================================
 * 2.5 子进程同步执行（DM v3.5.3 dm_proc_run_isolated_ex，整树隔离强杀 + 0 僵尸）
 * ========================================================================== */

typedef struct
{
  const dm_proc_run_ex_st *pstEx;
  dm_proc_io_st *pstIo;
  dm_proc_res_st *pstRes;
  int iRc;
} dv__proc_thr_ctx_st;

static void dv__proc_thr_entry(dm_io void *pvArg)
{
  dv__proc_thr_ctx_st *pstC = (dv__proc_thr_ctx_st *)pvArg;

  if (NULL != pstC)
  {
    pstC->iRc = dm_proc_run_isolated_ex(pstC->pstEx, pstC->pstIo, pstC->pstRes);
  }
  return;
}

void dv_spawn_res_free(dm_io dv_spawn_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  dv_sb_free(&pstRes->stStdout);
  dv_sb_free(&pstRes->stStderr);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

dv_err_code_et dv_plat_spawn_sync(dm_in const dv_spawn_cfg_st *pstCfg,
                                  dm_out dv_spawn_res_st *pstRes)
{
  dm_proc_opt_st stOpt;
  dm_proc_run_ex_st stEx;
  dm_proc_io_st stIo;
  dm_proc_res_st stDmRes;
  size_t uMaxOut = 0u;
  size_t uOutLen = 0u;
  size_t uErrLen = 0u;
  char *pcOutBuf = NULL;
  char *pcErrBuf = NULL;
  int iTermSig = 0;
  int iRc = DM_IO;

  if ((NULL == pstCfg) || (NULL == pstRes) || (NULL == pstCfg->pcFile) || (NULL == pstCfg->ppcArgv))
  {
    return DV_ERR_ARGS;
  }
  memset(pstRes, 0, sizeof(*pstRes));
  dv_sb_init(&pstRes->stStdout);
  dv_sb_init(&pstRes->stStderr);

  uMaxOut = (pstCfg->uMaxOutBytes > 0u) ? pstCfg->uMaxOutBytes : DV__SPAWN_DEFAULT_MAX_OUT;
  if (uMaxOut > ((size_t)UINT_MAX - 1u))
  {
    uMaxOut = (size_t)UINT_MAX - 1u;
  }
  pcOutBuf = (char *)dv_mem_alloc(uMaxOut + 1u, DV_MEM_TAG_SPAWN);
  pcErrBuf = (char *)dv_mem_alloc(uMaxOut + 1u, DV_MEM_TAG_SPAWN);
  if ((NULL == pcOutBuf) || (NULL == pcErrBuf))
  {
    dv_mem_free(pcOutBuf);
    dv_mem_free(pcErrBuf);
    return DV_ERR_IO;
  }

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcExe = pstCfg->pcFile;
  stOpt.ppcArgs = (NULL != pstCfg->ppcArgv[0]) ? (pstCfg->ppcArgv + 1) : NULL;
  stOpt.ppcEnv = NULL;
  stOpt.pcCwd = pstCfg->pcCwd;
  stOpt.u32TimeoutMs =
      (pstCfg->u32TimeoutMs > 0u) ? pstCfg->u32TimeoutMs : DV__SPAWN_DEFAULT_TIMEOUT_MS;
  stOpt.u32MaxOutBytes = (uint32)uMaxOut;
  stOpt.bHideWindow = DM_TRUE;
  stOpt.bMergeStderr = DM_FALSE;

  memset(&stEx, 0, sizeof(stEx));
  stEx.pstOpt = &stOpt;
  stEx.bSearchPath = DM_TRUE;
  stEx.bInheritEnv = DM_TRUE;
  stEx.pvStdin = pstCfg->pcStdinData;
  stEx.uStdinLen = (NULL != pstCfg->pcStdinData)
                       ? ((pstCfg->uStdinLen > 0u) ? pstCfg->uStdinLen : strlen(pstCfg->pcStdinData))
                       : 0u;

  memset(&stIo, 0, sizeof(stIo));
  stIo.pcOut = pcOutBuf;
  stIo.uOutCap = uMaxOut + 1u;
  stIo.puOutLen = &uOutLen;
  stIo.pcErr = pcErrBuf;
  stIo.uErrCap = uMaxOut + 1u;
  stIo.puErrLen = &uErrLen;
  stIo.piTermSignal = &iTermSig;

  memset(&stDmRes, 0, sizeof(stDmRes));
  if (DM_FALSE == dm_in_loop())
  {
    iRc = dm_proc_run_isolated_ex(&stEx, &stIo, &stDmRes);
  }
  else
  {
    dm_thread_t tThr;
    dv__proc_thr_ctx_st stThrCtx;
    stThrCtx.pstEx = &stEx;
    stThrCtx.pstIo = &stIo;
    stThrCtx.pstRes = &stDmRes;
    stThrCtx.iRc = DM_IO;
    if (0 == dm_thread_create(&tThr, dv__proc_thr_entry, &stThrCtx))
    {
      (void)dm_thread_join(&tThr);
      iRc = stThrCtx.iRc;
    }
    else
    {
      iRc = DM_IO;
    }
  }

  if (DM_OK == iRc)
  {
    if (uOutLen > 0u)
    {
      (void)dv_sb_append_n(&pstRes->stStdout, pcOutBuf, uOutLen);
    }
    if (uErrLen > 0u)
    {
      (void)dv_sb_append_n(&pstRes->stStderr, pcErrBuf, uErrLen);
    }
    pstRes->i64ExitCode = (int64)stDmRes.iExitCode;
    pstRes->iTermSignal = iTermSig;
    pstRes->bTimedOut = stDmRes.bTimedOut;
  }

  dv_mem_free(pcOutBuf);
  dv_mem_free(pcErrBuf);

  if (DM_NOT_FOUND == iRc)
  {
    return DV_ERR_NOT_FOUND;
  }
  return (DM_OK == iRc) ? DV_ERR_OK : DV_ERR_IO;
}

/* ==========================================================================
 * 3. 流式 WAV chunk 头解析（闭环 W5D-02：64 位偏移逐块 seek，绝不整文件读盘）
 * ========================================================================== */

static uint32 dv__le32(dm_in const uint8 *puB)
{
  return ((uint32)puB[0]) | (((uint32)puB[1]) << 8) | (((uint32)puB[2]) << 16) |
         (((uint32)puB[3]) << 24);
}

static uint16 dv__le16(dm_in const uint8 *puB)
{
  return (uint16)(((uint16)puB[0]) | (((uint16)puB[1]) << 8));
}

static bool_t dv__fs_read_exact(dm_in dm_file hFile, dm_in int64 i64Off, dm_out uint8 *puDst,
                                dm_in size_t uNeed)
{
  size_t uGot = 0u;

  while (uGot < uNeed)
  {
    dm_fs_st stReq;
    dm_buf_st stBuf;
    int iRc = 0;

    memset(&stReq, 0, sizeof(stReq));
    stBuf = dm_buf_init((char *)(puDst + uGot), (unsigned int)(uNeed - uGot));
    iRc = dm_fs_read(NULL, &stReq, hFile, &stBuf, 1u, (int64_t)(i64Off + (int64)uGot), NULL);
    dm_fs_req_cleanup(&stReq);
    if (iRc <= 0)
    {
      return DM_FALSE;
    }
    uGot += (size_t)iRc;
  }
  return DM_TRUE;
}

static dv_err_code_et dv__wav_parse_fd(dm_in dm_file hFile, dm_in const char *pcPath,
                                       dm_out double *pdSecOut, dm_out dv_error_st *pstErr)
{
  dm_fs_st stStat;
  int64 i64FileSz = 0;
  int64 i64Off = 12;
  uint8 auHdr[12];
  uint32 u32Rate = 0u;
  uint16 u16Align = 0u;
  bool_t bHasFmt = DM_FALSE;

  memset(&stStat, 0, sizeof(stStat));
  if (0 != dm_fs_fstat(NULL, &stStat, hFile, NULL))
  {
    dm_fs_req_cleanup(&stStat);
    return dv_err_set(pstErr, DV_ERR_IO, "fstat wav failed: %s", pcPath);
  }
  i64FileSz = (int64)stStat.statbuf.st_size;
  dm_fs_req_cleanup(&stStat);
  if ((i64FileSz < 20) || (DM_FALSE == dv__fs_read_exact(hFile, 0, auHdr, 12u)) ||
      (0 != memcmp(auHdr, "RIFF", 4u)) || (0 != memcmp(auHdr + 8, "WAVE", 4u)))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "invalid RIFF/WAVE header: %s", pcPath);
  }
  while ((i64Off + 8) <= i64FileSz)
  {
    uint8 auCk[8];
    uint32 u32Sz = 0u;
    int64 i64Step = 0;

    if (DM_FALSE == dv__fs_read_exact(hFile, i64Off, auCk, 8u))
    {
      break;
    }
    u32Sz = dv__le32(auCk + 4);
    if ((int64)u32Sz > (i64FileSz - (i64Off + 8)))
    {
      return dv_err_set(pstErr, DV_ERR_ARGS, "truncated wav chunk: %s", pcPath);
    }
    if (0 == memcmp(auCk, "fmt ", 4u))
    {
      uint8 auFmt[16];
      if ((u32Sz < 16u) || (DM_FALSE == dv__fs_read_exact(hFile, i64Off + 8, auFmt, 16u)))
      {
        return dv_err_set(pstErr, DV_ERR_ARGS, "invalid wav fmt chunk: %s", pcPath);
      }
      u32Rate = dv__le32(auFmt + 4);
      u16Align = dv__le16(auFmt + 12);
      if ((0u == u32Rate) || (0u == u16Align))
      {
        return dv_err_set(pstErr, DV_ERR_ARGS, "malformed wav fmt (rate=%u align=%u): %s", u32Rate,
                          (unsigned)u16Align, pcPath);
      }
      bHasFmt = DM_TRUE;
    }
    else if (0 == memcmp(auCk, "data", 4u))
    {
      if ((DM_FALSE == bHasFmt) || (0u == u32Rate) || (0u == u16Align))
      {
        return dv_err_set(pstErr, DV_ERR_ARGS, "wav data chunk before valid fmt: %s", pcPath);
      }
      *pdSecOut = ((double)u32Sz / (double)u16Align) / (double)u32Rate;
      return DV_ERR_OK;
    }
    i64Step = 8 + (int64)u32Sz + (int64)(u32Sz & 1u);
    if (i64Step <= 0)
    {
      break;
    }
    i64Off += i64Step;
  }
  return dv_err_set(pstErr, DV_ERR_ARGS, "wav missing data chunk: %s", pcPath);
}

dv_err_code_et dv_plat_wav_seconds(dm_in const char *pcPath, dm_out double *pdSecOut,
                                   dm_out dv_error_st *pstErr)
{
  dm_fs_st stOpen;
  dm_fs_st stClose;
  dm_file hFile = -1;
  dv_err_code_et eRc = DV_ERR_ARGS;

  if ((NULL == pcPath) || ('\0' == pcPath[0]) || (NULL == pdSecOut))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "invalid wav path");
  }
  *pdSecOut = 0.0;
  memset(&stOpen, 0, sizeof(stOpen));
  hFile = (dm_file)dm_fs_open(NULL, &stOpen, pcPath, O_RDONLY, 0, NULL);
  dm_fs_req_cleanup(&stOpen);
  if (hFile < 0)
  {
    return dv_err_set(pstErr, DV_ERR_NOT_FOUND, "cannot open wav: %s", pcPath);
  }
  eRc = dv__wav_parse_fd(hFile, pcPath, pdSecOut, pstErr);
  memset(&stClose, 0, sizeof(stClose));
  (void)dm_fs_close(NULL, &stClose, hFile, NULL);
  dm_fs_req_cleanup(&stClose);
  return eRc;
}
