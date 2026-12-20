/**
 ******************************************************************************
 * @file    dc_plat_dm.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   DM v3.5.3 平台适配层（dm_ext_proc / scandir / env / path / time / dm_ext_crypto / sha256）。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm.h>
#include <dm/crypto.h>
#include <dm/fs_util.h>
#include <dm/proc_ext.h>
#include <dm/sha256.h>

#include <fcntl.h>  /* S_IFMT / S_IFDIR / S_IFREG / S_IFLNK */
#include <string.h> /* memset / strlen / memcpy */

#define DC__SPAWN_DEFAULT_MAX_OUT ((size_t)1024u * 1024u)
#define DC__SPAWN_DEFAULT_TIMEOUT_MS 600000u

/* ==========================================================================
 * 1. 子进程同步执行（DM v3.5.3 dm_proc_run_isolated_ex + 主循环防呆）
 * ========================================================================== */

typedef struct
{
  const dm_proc_run_ex_st *pstEx;
  dm_proc_io_st *pstIo;
  dm_proc_res_st *pstRes;
  int iRc;
} dc__proc_thr_ctx_st;

static void dc__proc_thr_entry(dm_io void *pvArg)
{
  dc__proc_thr_ctx_st *pstC = (dc__proc_thr_ctx_st *)pvArg;

  pstC->iRc = dm_proc_run_isolated_ex(pstC->pstEx, pstC->pstIo, pstC->pstRes);
  return;
}

void dc_spawn_res_free(dm_io dc_spawn_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  dc_sb_free(&pstRes->stStdout);
  dc_sb_free(&pstRes->stStderr);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

int dc_plat_spawn_sync(dm_in const dc_spawn_cfg_st *pstCfg, dm_out dc_spawn_res_st *pstRes)
{
  dm_proc_opt_st stOpt;
  dm_proc_run_ex_st stEx;
  dm_proc_io_st stIo;
  dm_proc_res_st stDmRes;
  size_t uMaxOut = 0u;
  char *pcOutBuf = NULL;
  char *pcErrBuf = NULL;
  size_t uOutLen = 0u;
  size_t uErrLen = 0u;
  int iTermSig = 0;
  int iRc = DM_OK;

  if ((NULL == pstCfg) || (NULL == pstRes) || (NULL == pstCfg->pcFile) || (NULL == pstCfg->ppcArgv))
  {
    return DM_INVALID;
  }
  memset(pstRes, 0, sizeof(*pstRes));
  dc_sb_init(&pstRes->stStdout);
  dc_sb_init(&pstRes->stStderr);

  uMaxOut = (pstCfg->uMaxOutBytes > 0u) ? pstCfg->uMaxOutBytes : DC__SPAWN_DEFAULT_MAX_OUT;
  pcOutBuf = (char *)dc_mem_alloc(uMaxOut + 1u, DC_MEM_TAG_GATE);
  pcErrBuf = (char *)dc_mem_alloc(uMaxOut + 1u, DC_MEM_TAG_GATE);
  if ((NULL == pcOutBuf) || (NULL == pcErrBuf))
  {
    dc_mem_free(pcErrBuf);
    dc_mem_free(pcOutBuf);
    return DM_IO;
  }

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcExe = pstCfg->pcFile;
  stOpt.ppcArgs = (NULL != pstCfg->ppcArgv[0]) ? (pstCfg->ppcArgv + 1) : NULL;
  stOpt.ppcEnv = NULL;
  stOpt.pcCwd = pstCfg->pcCwd;
  stOpt.u32TimeoutMs =
      (pstCfg->u32TimeoutMs > 0u) ? pstCfg->u32TimeoutMs : DC__SPAWN_DEFAULT_TIMEOUT_MS;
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
  if (DM_TRUE == dm_in_loop())
  {
    dc__proc_thr_ctx_st stThrCtx = {&stEx, &stIo, &stDmRes, DM_IO};
    dm_thread_t tThr;
    if (0 == dm_thread_create(&tThr, dc__proc_thr_entry, &stThrCtx))
    {
      (void)dm_thread_join(&tThr);
      iRc = stThrCtx.iRc;
    }
    else
    {
      iRc = DM_IO;
    }
  }
  else
  {
    iRc = dm_proc_run_isolated_ex(&stEx, &stIo, &stDmRes);
  }

  if (DM_OK == iRc)
  {
    if (uOutLen > 0u)
    {
      (void)dc_sb_append_n(&pstRes->stStdout, pcOutBuf, uOutLen);
    }
    if (uErrLen > 0u)
    {
      (void)dc_sb_append_n(&pstRes->stStderr, pcErrBuf, uErrLen);
    }
    pstRes->i64ExitCode = (int64)stDmRes.iExitCode;
    pstRes->iTermSignal = iTermSig;
    pstRes->bTimedOut = stDmRes.bTimedOut;
  }
  dc_mem_free(pcErrBuf);
  dc_mem_free(pcOutBuf);
  if (DM_OK == iRc)
  {
    return DM_OK;
  }
  return (DM_NOT_FOUND == iRc) ? DM_NOT_FOUND : DM_IO;
}

/* ==========================================================================
 * 2. 目录扫描、环境变量、路径、主机名、时间、随机数与 SHA-256
 * ========================================================================== */

int dc_plat_scandir(dm_in const char *pcDir, dm_in dc_scandir_cb pfCb, dm_io void *pvUser)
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
    int iType = DC_DIRENT_UNKNOWN;
    if (DM_DIRENT_FILE == stEnt.type)
    {
      iType = DC_DIRENT_FILE;
    }
    else if (DM_DIRENT_DIR == stEnt.type)
    {
      iType = DC_DIRENT_DIR;
    }
    else if (DM_DIRENT_LINK == stEnt.type)
    {
      iType = DC_DIRENT_LINK;
    }
    if (0 != pfCb(stEnt.name, iType, pvUser))
    {
      break;
    }
  }
  dm_fs_req_cleanup(&stReq);
  return DM_OK;
}

int dc_plat_getenv(dm_in const char *pcKey, dm_out char *pcBuf, dm_in size_t uBufSz)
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

dc_err_code_et dc_plat_tmpdir(dm_out dc_sb_st *pstOut)
{
  char acBuf[512];
  size_t uSz = sizeof(acBuf);
  size_t uIdx = 0u;

  dc_sb_clear(pstOut);
  if (0 != dm_os_tmpdir(acBuf, &uSz))
  {
    return DC_ERR_IO;
  }
  for (uIdx = 0u; uIdx < uSz; uIdx++)
  {
    if ('\\' == acBuf[uIdx])
    {
      acBuf[uIdx] = '/';
    }
  }
  return dc_sb_append_n(pstOut, acBuf, uSz);
}

bool_t dc_plat_path_exists(dm_in const char *pcPath)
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

bool_t dc_plat_path_is_file(dm_in const char *pcPath)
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

bool_t dc_plat_path_is_dir(dm_in const char *pcPath)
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

bool_t dc_plat_path_is_symlink(dm_in const char *pcPath)
{
  dm_fs_st stReq;
  int iRc = 0;
  uint32 u32Mode = 0u;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_lstat(NULL, &stReq, pcPath, NULL);
  u32Mode = (0 == iRc) ? (uint32)(stReq.statbuf.st_mode & S_IFMT) : 0u;
  dm_fs_req_cleanup(&stReq);
  return ((0 == iRc) && (S_IFLNK == u32Mode)) ? DM_TRUE : DM_FALSE;
}

dc_err_code_et dc_plat_realpath(dm_in const char *pcPath, dm_out dc_sb_st *pstOut)
{
  dm_fs_st stReq;
  int iRc = 0;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pcPath) || ('\0' == pcPath[0]) || (NULL == pstOut))
  {
    return DC_ERR_ARGS;
  }
  dc_sb_clear(pstOut);
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_realpath(NULL, &stReq, pcPath, NULL);
  if ((0 != iRc) || (NULL == stReq.ptr))
  {
    dm_fs_req_cleanup(&stReq);
    return (DM_ENOENT == iRc) ? DC_ERR_NOT_FOUND : DC_ERR_IO;
  }
  eRc = dc_sb_append(pstOut, (const char *)stReq.ptr);
  dm_fs_req_cleanup(&stReq);
  return eRc;
}

bool_t dc_plat_path_within(dm_in const char *pcRealRoot, dm_in const char *pcRealTarget)
{
  size_t uRootLen = 0u;
  size_t uTgtLen = 0u;

  if ((NULL == pcRealRoot) || ('\0' == pcRealRoot[0]) || (NULL == pcRealTarget) ||
      ('\0' == pcRealTarget[0]))
  {
    return DM_FALSE;
  }
  uRootLen = strlen(pcRealRoot);
  uTgtLen = strlen(pcRealTarget);
  while ((uRootLen > 1u) &&
         (('/' == pcRealRoot[uRootLen - 1u]) || ('\\' == pcRealRoot[uRootLen - 1u])))
  {
    uRootLen--;
  }
  if (uTgtLen < uRootLen)
  {
    return DM_FALSE;
  }
  if (0 != memcmp(pcRealTarget, pcRealRoot, uRootLen))
  {
    return DM_FALSE;
  }
  if (uTgtLen == uRootLen)
  {
    return DM_TRUE;
  }
  if ((1u == uRootLen) && (('/' == pcRealRoot[0]) || ('\\' == pcRealRoot[0])))
  {
    return DM_TRUE;
  }
  return (('/' == pcRealTarget[uRootLen]) || ('\\' == pcRealTarget[uRootLen])) ? DM_TRUE : DM_FALSE;
}

dc_err_code_et dc_plat_path_join(dm_out dc_sb_st *pstOut, dm_in const char *pcA,
                                 dm_in const char *pcB)
{
  size_t uLenA = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_clear(pstOut);
  if ((NULL == pcA) || ('\0' == pcA[0]))
  {
    return dc_sb_append(pstOut, (NULL != pcB) ? pcB : "");
  }
  if ((NULL == pcB) || ('\0' == pcB[0]))
  {
    return dc_sb_append(pstOut, pcA);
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
  eRc = dc_sb_append_n(pstOut, pcA, uLenA);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (('/' != pcA[uLenA - 1u]) && ('\\' != pcA[uLenA - 1u]))
  {
    eRc = dc_sb_append_ch(pstOut, '/');
    if (DC_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  return dc_sb_append(pstOut, pcB);
}

dc_err_code_et dc_plat_hostname(dm_out char *pcBuf, dm_in size_t uBufSz)
{
  size_t uSz = uBufSz;

  if ((NULL == pcBuf) || (uBufSz < 2u))
  {
    return DC_ERR_ARGS;
  }
  if (0 != dm_os_gethostname(pcBuf, &uSz))
  {
    memcpy(pcBuf, "local", 6u);
    return DC_ERR_OK;
  }
  pcBuf[uBufSz - 1u] = '\0';
  return DC_ERR_OK;
}

int64 dc_plat_now_ms(void)
{
  dm_timeval64_st stTv;

  memset(&stTv, 0, sizeof(stTv));
  if (0 != dm_gettimeofday(&stTv))
  {
    return 0;
  }
  return ((int64)stTv.tv_sec * 1000) + ((int64)stTv.tv_usec / 1000);
}

dc_err_code_et dc_plat_random_bytes(dm_out uint8 *pu8Buf, dm_in size_t uLen)
{
  if ((NULL == pu8Buf) || (0u == uLen))
  {
    return DC_ERR_ARGS;
  }
  if (DM_OK != dm_crypto_random(pu8Buf, uLen))
  {
    return DC_ERR_IO;
  }
  return DC_ERR_OK;
}

dc_err_code_et dc_plat_sha256_file_hex(dm_in const char *pcPath, dm_out char acHex65[65])
{
  uint8 auDigest[DM_SHA256_DIGEST_SIZE];
  int iRc = 0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]) || (NULL == acHex65))
  {
    return DC_ERR_ARGS;
  }
  iRc = dm_sha256_file(pcPath, auDigest);
  if (DM_OK != iRc)
  {
    return (DM_NOT_FOUND == iRc) ? DC_ERR_NOT_FOUND : DC_ERR_IO;
  }
  if (DM_OK != dm_sha256_to_hex(auDigest, acHex65, 65u))
  {
    return DC_ERR_IO;
  }
  return DC_ERR_OK;
}

dc_err_code_et dc_plat_sha256_buf_hex(dm_in const void *pvData, dm_in size_t uLen,
                                      dm_out char acHex65[65])
{
  uint8 auDigest[DM_SHA256_DIGEST_SIZE];

  if (NULL == acHex65)
  {
    return DC_ERR_ARGS;
  }
  if (DM_OK != dm_sha256_buf(pvData, uLen, auDigest))
  {
    return DC_ERR_IO;
  }
  if (DM_OK != dm_sha256_to_hex(auDigest, acHex65, 65u))
  {
    return DC_ERR_IO;
  }
  return DC_ERR_OK;
}

int dc_plat_spawn_shell_sync(dm_in const char *pcCmd, dm_in const char *pcCwd,
                             dm_in uint32 u32TimeoutMs, dm_out dc_spawn_res_st *pstRes)
{
  dc_spawn_cfg_st stCfg;
#ifdef _WIN32
  const char *apcArgv[4];
  apcArgv[0] = "cmd.exe";
  apcArgv[1] = "/c";
  apcArgv[2] = pcCmd;
  apcArgv[3] = NULL;
#else
  const char *apcArgv[4];
  apcArgv[0] = "/bin/sh";
  apcArgv[1] = "-c";
  apcArgv[2] = pcCmd;
  apcArgv[3] = NULL;
#endif

  if ((NULL == pcCmd) || ('\0' == pcCmd[0]) || (NULL == pstRes))
  {
    return DM_INVALID;
  }
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = apcArgv[0];
  stCfg.ppcArgv = apcArgv;
  stCfg.pcCwd = pcCwd;
  stCfg.u32TimeoutMs = u32TimeoutMs;
  stCfg.uMaxOutBytes = 65536u;
  return dc_plat_spawn_sync(&stCfg, pstRes);
}

bool_t dc_plat_path_is_abs(dm_in const char *pcPath)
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

dc_err_code_et dc_plat_file_size(dm_in const char *pcPath, dm_out uint64 *pu64SizeOut)
{
  dm_fs_st stReq;
  int iRc = 0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]) || (NULL == pu64SizeOut))
  {
    return DC_ERR_ARGS;
  }
  *pu64SizeOut = 0u;
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_stat(NULL, &stReq, pcPath, NULL);
  if (0 != iRc)
  {
    dm_fs_req_cleanup(&stReq);
    return DC_ERR_NOT_FOUND;
  }
  *pu64SizeOut = (uint64)stReq.statbuf.st_size;
  dm_fs_req_cleanup(&stReq);
  return DC_ERR_OK;
}

dc_err_code_et dc_plat_local_dir(dm_out dc_sb_st *pstOut)
{
  char acEnv[512];

  if (NULL == pstOut)
  {
    return DC_ERR_ARGS;
  }
  dc_sb_clear(pstOut);
  if ((DM_OK == dc_plat_getenv("DAO_LOCAL_DIR", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dc_sb_append(pstOut, acEnv);
  }
  if ((DM_OK == dc_plat_getenv("LOCALAPPDATA", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dc_plat_path_join(pstOut, acEnv, "dao");
  }
  if ((DM_OK == dc_plat_getenv("HOME", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    return dc_plat_path_join(pstOut, acEnv, ".dao-local");
  }
  return dc_plat_tmpdir(pstOut);
}
