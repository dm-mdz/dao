/**
 ******************************************************************************
 * @file    dao_plat_dm.c
 * @author  dao
 * @version 0.2.0
 * @brief   dao 平台适配层（100% 基于 DM v3.5.3 原语与 dm_ext_proc，彻底替代旧手写 OS 胶水）。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/proc_ext.h>

#include <ctype.h>  /* toupper */
#include <fcntl.h>  /* S_IFMT / S_IFDIR / S_IFREG / S_IFLNK */
#include <stdio.h>  /* snprintf */
#include <string.h> /* memset / strlen / memcpy */
#include <time.h>   /* time_t / struct tm / localtime_r / localtime_s */

#if defined(__APPLE__)
#include <mach-o/dyld.h> /* _NSGetExecutablePath */
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h> /* GetModuleFileNameW / WideCharToMultiByte */
#elif defined(__linux__)
#include <unistd.h> /* readlink */
#endif

#define DAO__SPAWN_DEFAULT_MAX_OUT ((size_t)1024u * 1024u)
#define DAO__SPAWN_DEFAULT_TIMEOUT_MS 600000u
#define DAO__ENV_BUF_INIT 512u
#define DAO__PATH_BUF_INIT 1024u

/* ==========================================================================
 * 子进程同步封装（100% 基于 DM v3.5.3 dm_proc_run_isolated_ex + 主循环线程护栏）
 * ========================================================================== */

typedef struct dao__proc_thr_ctx
{
  const dm_proc_run_ex_st *pstEx;
  dm_proc_io_st *pstIo;
  dm_proc_res_st *pstRes;
  int iRc;
} dao__proc_thr_ctx_st;

static void dao__proc_thr_entry(dm_io void *pvArg)
{
  dao__proc_thr_ctx_st *pstC = (dao__proc_thr_ctx_st *)pvArg;

  pstC->iRc = dm_proc_run_isolated_ex(pstC->pstEx, pstC->pstIo, pstC->pstRes);
  return;
}

void dao_spawn_res_free(dm_io dao_spawn_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  dao_sb_free(&pstRes->stStdout);
  dao_sb_free(&pstRes->stStderr);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

int dao_plat_spawn_sync(dm_in const dao_spawn_cfg_st *pstCfg, dm_out dao_spawn_res_st *pstRes)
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
  int iRc = DM_IO;

  if ((NULL == pstCfg) || (NULL == pstRes) || (NULL == pstCfg->pcFile) || (NULL == pstCfg->ppcArgv))
  {
    return DM_INVALID;
  }
  memset(pstRes, 0, sizeof(*pstRes));
  dao_sb_init(&pstRes->stStdout);
  dao_sb_init(&pstRes->stStderr);

  uMaxOut = (pstCfg->uMaxOutBytes > 0u) ? pstCfg->uMaxOutBytes : DAO__SPAWN_DEFAULT_MAX_OUT;
  if (uMaxOut > ((size_t)UINT32_MAX - 1u))
  {
    uMaxOut = (size_t)UINT32_MAX - 1u;
  }
  pcOutBuf = (char *)dao_mem_alloc(uMaxOut + 1u, DAO_MEM_TAG_UTIL);
  pcErrBuf = (char *)dao_mem_alloc(uMaxOut + 1u, DAO_MEM_TAG_UTIL);
  if ((NULL == pcOutBuf) || (NULL == pcErrBuf))
  {
    dao_mem_free(pcErrBuf);
    dao_mem_free(pcOutBuf);
    return DM_IO;
  }

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcExe = pstCfg->pcFile;
  stOpt.ppcArgs = (NULL != pstCfg->ppcArgv[0]) ? (pstCfg->ppcArgv + 1) : NULL;
  stOpt.ppcEnv = NULL;
  stOpt.pcCwd = pstCfg->pcCwd;
  stOpt.u32TimeoutMs =
      (pstCfg->u32TimeoutMs > 0u) ? pstCfg->u32TimeoutMs : DAO__SPAWN_DEFAULT_TIMEOUT_MS;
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
    dm_thread_t tThr;
    dao__proc_thr_ctx_st stThrCtx;
    memset(&stThrCtx, 0, sizeof(stThrCtx));
    stThrCtx.pstEx = &stEx;
    stThrCtx.pstIo = &stIo;
    stThrCtx.pstRes = &stDmRes;
    stThrCtx.iRc = DM_IO;
    if (0 == dm_thread_create(&tThr, dao__proc_thr_entry, &stThrCtx))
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
      (void)dao_sb_append_n(&pstRes->stStdout, pcOutBuf, uOutLen);
    }
    if (uErrLen > 0u)
    {
      (void)dao_sb_append_n(&pstRes->stStderr, pcErrBuf, uErrLen);
    }
    pstRes->i64ExitCode = (int64)stDmRes.iExitCode;
    pstRes->iTermSignal = iTermSig;
    pstRes->bTimedOut = stDmRes.bTimedOut;
    pstRes->bTruncated = stDmRes.bTruncated;
  }
  dao_mem_free(pcErrBuf);
  dao_mem_free(pcOutBuf);
  if (DM_OK == iRc)
  {
    return DM_OK;
  }
  return (DM_NOT_FOUND == iRc) ? DM_NOT_FOUND : DM_IO;
}

/* ==========================================================================
 * 目录扫描、文件复制、环境变量（严格调用 dm_fs_req_cleanup）
 * ========================================================================== */

static int dao__map_dirent_type(dm_in const char *pcDir, dm_in const dm_dirent_st *pstEnt)
{
  dao_sb_st stFull;
  int iType = DAO_DIRENT_UNKNOWN;

  if (DM_DIRENT_FILE == pstEnt->type)
  {
    return DAO_DIRENT_FILE;
  }
  if (DM_DIRENT_DIR == pstEnt->type)
  {
    return DAO_DIRENT_DIR;
  }
  if (DM_DIRENT_LINK == pstEnt->type)
  {
    return DAO_DIRENT_LINK;
  }
  dao_sb_init(&stFull);
  if (DAO_ERR_OK == dao_plat_path_join(&stFull, pcDir, pstEnt->name))
  {
    if (DM_TRUE == dao_plat_path_is_symlink(stFull.pcData))
    {
      iType = DAO_DIRENT_LINK;
    }
    else if (DM_TRUE == dao_plat_path_is_dir(stFull.pcData))
    {
      iType = DAO_DIRENT_DIR;
    }
    else if (DM_TRUE == dao_plat_path_is_file(stFull.pcData))
    {
      iType = DAO_DIRENT_FILE;
    }
  }
  dao_sb_free(&stFull);
  return iType;
}

int dao_plat_scandir(dm_in const char *pcDir, dm_in dao_scandir_cb pfCb, dm_io void *pvUser)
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
    int iType = dao__map_dirent_type(pcDir, &stEnt);
    if (0 != pfCb(stEnt.name, iType, pvUser))
    {
      break;
    }
  }
  dm_fs_req_cleanup(&stReq);
  return DM_OK;
}

int dao_plat_copyfile(dm_in const char *pcSrc, dm_in const char *pcDst)
{
  dm_fs_st stReq;
  int iRc = 0;

  if ((NULL == pcSrc) || (NULL == pcDst) || ('\0' == pcSrc[0]) || ('\0' == pcDst[0]))
  {
    return DM_INVALID;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_copyfile(NULL, &stReq, pcSrc, pcDst, 0, NULL);
  dm_fs_req_cleanup(&stReq);
  if (0 == iRc)
  {
    return DM_OK;
  }
  if (DM_ENOENT == iRc)
  {
    return DM_NOT_FOUND;
  }
  if ((DM_EACCES == iRc) || (DM_EPERM == iRc))
  {
    return DM_PERM;
  }
  return DM_IO;
}

int dao_plat_getenv(dm_in const char *pcKey, dm_out char *pcBuf, dm_in size_t uBufSz)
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
  if (DM_ENOBUFS == iRc)
  {
    return DM_OVERFLOW;
  }
  return DM_IO;
}

/* ==========================================================================
 * 路径、stat、hostname 与前缀环境变量收集（全走 DM Layer 1）
 * ========================================================================== */

bool_t dao_plat_path_exists(dm_in const char *pcPath)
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

bool_t dao_plat_path_is_symlink(dm_in const char *pcPath)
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
#ifdef S_IFLNK
  return ((0 == iRc) && (S_IFLNK == u32Mode)) ? DM_TRUE : DM_FALSE;
#else
  (void)u32Mode;
  return DM_FALSE;
#endif
}

bool_t dao_plat_path_is_dir(dm_in const char *pcPath)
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

bool_t dao_plat_path_is_file(dm_in const char *pcPath)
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

dao_err_code_et dao_plat_path_join(dm_out dao_sb_st *pstOut, dm_in const char *pcA,
                                   dm_in const char *pcB)
{
  size_t uLenA = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  if ((NULL == pcA) || ('\0' == pcA[0]))
  {
    eRc = dao_sb_append(pstOut, (NULL != pcB) ? pcB : "");
    if ((DAO_ERR_OK == eRc) && (NULL != pstOut->pcData))
    {
      dao_path_norm_slashes(pstOut->pcData);
    }
    return eRc;
  }
  if ((NULL == pcB) || ('\0' == pcB[0]))
  {
    eRc = dao_sb_append(pstOut, pcA);
    if ((DAO_ERR_OK == eRc) && (NULL != pstOut->pcData))
    {
      dao_path_norm_slashes(pstOut->pcData);
    }
    return eRc;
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
  eRc = dao_sb_append_n(pstOut, pcA, uLenA);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (('/' != pcA[uLenA - 1u]) && ('\\' != pcA[uLenA - 1u]))
  {
    eRc = dao_sb_append_ch(pstOut, '/');
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  eRc = dao_sb_append(pstOut, pcB);
  if ((DAO_ERR_OK == eRc) && (NULL != pstOut->pcData))
  {
    dao_path_norm_slashes(pstOut->pcData);
  }
  return eRc;
}

dao_err_code_et dao_plat_path_getcwd(dm_out dao_sb_st *pstOut)
{
  char acBuf[DAO__PATH_BUF_INIT];
  size_t uSz = sizeof(acBuf);
  int iRc = 0;
  dao_err_code_et eRes = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  iRc = dm_cwd(acBuf, &uSz);
  if (0 != iRc)
  {
    return DAO_ERR_IO;
  }
  eRes = dao_sb_append_n(pstOut, acBuf, uSz);
  if ((DAO_ERR_OK == eRes) && (NULL != pstOut->pcData))
  {
    dao_path_norm_slashes(pstOut->pcData);
  }
  return eRes;
}

static dao_err_code_et dao__normalize_nonexistent(dm_in const char *pcPath,
                                                  dm_out dao_sb_st *pstOut)
{
  dao_sb_st stAbs;
  dao_sv_st stParts;
  const char *pcCur = NULL;
  char acDrive[3] = {0, 0, 0};
  bool_t bAbsRoot = DM_FALSE;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stAbs);
  dao_sv_init(&stParts);
  if (('/' == pcPath[0]) || ('\\' == pcPath[0]) || (('\0' != pcPath[0]) && (':' == pcPath[1])))
  {
    eRc = dao_sb_append(&stAbs, pcPath);
  }
  else
  {
    dao_sb_st stCwd;
    dao_sb_init(&stCwd);
    eRc = dao_plat_path_getcwd(&stCwd);
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_plat_path_join(&stAbs, stCwd.pcData, pcPath);
    }
    dao_sb_free(&stCwd);
  }
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stAbs);
    dao_sv_free(&stParts);
    return eRc;
  }

  pcCur = stAbs.pcData;
  if ((0 != isalpha((unsigned char)pcCur[0])) && (':' == pcCur[1]))
  {
    acDrive[0] = pcCur[0];
    acDrive[1] = ':';
    acDrive[2] = '\0';
    pcCur += 2;
    if (('/' == pcCur[0]) || ('\\' == pcCur[0]))
    {
      bAbsRoot = DM_TRUE;
      pcCur++;
    }
  }
  else if (('/' == pcCur[0]) || ('\\' == pcCur[0]))
  {
    bAbsRoot = DM_TRUE;
    pcCur++;
  }
  while ('\0' != *pcCur)
  {
    const char *pcStart = NULL;
    size_t uSegLen = 0u;

    while (('/' == *pcCur) || ('\\' == *pcCur))
    {
      pcCur++;
    }
    if ('\0' == *pcCur)
    {
      break;
    }
    pcStart = pcCur;
    while (('\0' != *pcCur) && ('/' != *pcCur) && ('\\' != *pcCur))
    {
      pcCur++;
    }
    uSegLen = (size_t)(pcCur - pcStart);
    if ((1u == uSegLen) && ('.' == pcStart[0]))
    {
      continue;
    }
    if ((2u == uSegLen) && ('.' == pcStart[0]) && ('.' == pcStart[1]))
    {
      if (stParts.uLen > 0u)
      {
        dao_mem_free(stParts.ppcItems[--stParts.uLen]);
      }
      continue;
    }
    eRc = dao_sv_push_n(&stParts, pcStart, uSegLen);
    if (DAO_ERR_OK != eRc)
    {
      dao_sb_free(&stAbs);
      dao_sv_free(&stParts);
      return eRc;
    }
  }

  dao_sb_clear(pstOut);
  if ('\0' != acDrive[0])
  {
    (void)dao_sb_append(pstOut, acDrive);
  }
  if (DM_TRUE == bAbsRoot)
  {
    (void)dao_sb_append_ch(pstOut, '/');
  }
  for (uIdx = 0u; uIdx < stParts.uLen; uIdx++)
  {
    if (uIdx > 0u)
    {
      (void)dao_sb_append_ch(pstOut, '/');
    }
    (void)dao_sb_append(pstOut, stParts.ppcItems[uIdx]);
  }
  dao_sb_free(&stAbs);
  dao_sv_free(&stParts);
  return DAO_ERR_OK;
}

dao_err_code_et dao_plat_path_realpath(dm_in const char *pcPath, dm_out dao_sb_st *pstOut)
{
  dm_fs_st stReq;
  int iRc = 0;
  dao_err_code_et eRes = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DAO_ERR_ARGS;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_realpath(NULL, &stReq, pcPath, NULL);
  if ((0 == iRc) && (NULL != stReq.ptr))
  {
    eRes = dao_sb_append(pstOut, (const char *)stReq.ptr);
    if ((DAO_ERR_OK == eRes) && (NULL != pstOut->pcData))
    {
      dao_path_norm_slashes(pstOut->pcData);
    }
    dm_fs_req_cleanup(&stReq);
    return eRes;
  }
  dm_fs_req_cleanup(&stReq);
  return dao__normalize_nonexistent(pcPath, pstOut);
}

bool_t dao_plat_self_exe_path(dm_out dao_sb_st *pstOut)
{
  if (NULL == pstOut)
  {
    return DM_FALSE;
  }
  dao_sb_clear(pstOut);
#if defined(__APPLE__)
  {
    char acStack[DAO__PATH_BUF_INIT];
    uint32_t u32Sz = (uint32_t)sizeof(acStack);
    char *pcHeap = NULL;
    const char *pcRaw = NULL;
    int iRc = _NSGetExecutablePath(acStack, &u32Sz);

    if (0 == iRc)
    {
      pcRaw = acStack;
    }
    else if (u32Sz > 0u)
    {
      pcHeap = (char *)dao_mem_alloc((size_t)u32Sz + 1u, DAO_MEM_TAG_UTIL);
      if ((NULL != pcHeap) && (0 == _NSGetExecutablePath(pcHeap, &u32Sz)))
      {
        pcRaw = pcHeap;
      }
    }
    if ((NULL != pcRaw) && ('\0' != pcRaw[0]) &&
        (DAO_ERR_OK == dao_plat_path_realpath(pcRaw, pstOut)) && (pstOut->uLen > 0u))
    {
      dao_mem_free(pcHeap);
      return DM_TRUE;
    }
    dao_mem_free(pcHeap);
    dao_sb_clear(pstOut);
    return DM_FALSE;
  }
#elif defined(_WIN32)
  {
    size_t uCap = DAO__PATH_BUF_INIT;
    while (uCap <= 65536u)
    {
      WCHAR *pwBuf = (WCHAR *)dao_mem_alloc(uCap * sizeof(WCHAR), DAO_MEM_TAG_UTIL);
      DWORD dwLen = 0u;
      if (NULL == pwBuf)
      {
        return DM_FALSE;
      }
      dwLen = GetModuleFileNameW(NULL, pwBuf, (DWORD)uCap);
      if (0u == dwLen)
      {
        dao_mem_free(pwBuf);
        return DM_FALSE;
      }
      if ((size_t)dwLen < uCap)
      {
        bool_t bOk = DM_FALSE;
        int iNeed = 0;
        pwBuf[dwLen] = L'\0';
        iNeed = WideCharToMultiByte(CP_UTF8, 0u, pwBuf, -1, NULL, 0, NULL, NULL);
        if (iNeed > 0)
        {
          char *pcUtf8 = (char *)dao_mem_alloc((size_t)iNeed, DAO_MEM_TAG_UTIL);
          if (NULL != pcUtf8)
          {
            int iWritten =
                WideCharToMultiByte(CP_UTF8, 0u, pwBuf, -1, pcUtf8, iNeed, NULL, NULL);
            if ((iWritten > 0) && (DAO_ERR_OK == dao_plat_path_realpath(pcUtf8, pstOut)) &&
                (pstOut->uLen > 0u))
            {
              dao_path_norm_slashes(pstOut->pcData);
              bOk = DM_TRUE;
            }
            else
            {
              dao_sb_clear(pstOut);
            }
            dao_mem_free(pcUtf8);
          }
        }
        dao_mem_free(pwBuf);
        return bOk;
      }
      dao_mem_free(pwBuf);
      uCap *= 2u;
    }
    return DM_FALSE;
  }
#elif defined(__linux__)
  {
    size_t uCap = DAO__PATH_BUF_INIT;
    while (uCap <= 65536u)
    {
      char *pcBuf = (char *)dao_mem_alloc(uCap, DAO_MEM_TAG_UTIL);
      ssize_t iLen = -1;
      if (NULL == pcBuf)
      {
        return DM_FALSE;
      }
      iLen = readlink("/proc/self/exe", pcBuf, uCap - 1u);
      if (iLen < 0)
      {
        dao_mem_free(pcBuf);
        return DM_FALSE;
      }
      if ((size_t)iLen < (uCap - 1u))
      {
        bool_t bOk = DM_FALSE;
        pcBuf[iLen] = '\0';
        if ((DAO_ERR_OK == dao_plat_path_realpath(pcBuf, pstOut)) && (pstOut->uLen > 0u))
        {
          bOk = DM_TRUE;
        }
        else
        {
          dao_sb_clear(pstOut);
        }
        dao_mem_free(pcBuf);
        return bOk;
      }
      dao_mem_free(pcBuf);
      uCap *= 2u;
    }
    return DM_FALSE;
  }
#else
  return DM_FALSE;
#endif
}

dao_err_code_et dao_plat_hostname_upper(dm_out dao_sb_st *pstOut)
{
  char acBuf[256];
  size_t uSz = sizeof(acBuf);
  size_t uIdx = 0u;
  int iRc = 0;

  dao_sb_clear(pstOut);
  if (DM_OK == dao_plat_getenv("COMPUTERNAME", acBuf, sizeof(acBuf)))
  {
    iRc = 0;
  }
  else
  {
    iRc = dm_os_gethostname(acBuf, &uSz);
  }
  if (0 != iRc)
  {
    return DAO_ERR_IO;
  }
  for (uIdx = 0u; '\0' != acBuf[uIdx]; uIdx++)
  {
    if (' ' != acBuf[uIdx] && '\t' != acBuf[uIdx] && '\r' != acBuf[uIdx] && '\n' != acBuf[uIdx])
    {
      (void)dao_sb_append_ch(pstOut, (char)toupper((unsigned char)acBuf[uIdx]));
    }
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_plat_collect_env_prefix(dm_in const char *pcPrefix, dm_io dao_kvlist_st *pstOut)
{
  dm_env_item_st *pstItems = NULL;
  int iCount = 0;
  int iIdx = 0;
  size_t uPreLen = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pcPrefix) || (NULL == pstOut))
  {
    return DAO_ERR_ARGS;
  }
  uPreLen = strlen(pcPrefix);
  if (0 != dm_os_environ(&pstItems, &iCount))
  {
    return DAO_ERR_IO;
  }
  for (iIdx = 0; iIdx < iCount; iIdx++)
  {
    const char *pcName = pstItems[iIdx].name;
    if ((NULL != pcName) && (0 == strncmp(pcName, pcPrefix, uPreLen)) && ('\0' != pcName[uPreLen]))
    {
      eRc = dao_kv_set(pstOut, pcName + uPreLen, pstItems[iIdx].value);
      if (DAO_ERR_OK != eRc)
      {
        break;
      }
    }
  }
  dm_os_free_environ(pstItems, iCount);
  return eRc;
}

const char *dao_path_last_sep(dm_in const char *pcPath)
{
  const char *pcSlash = NULL;
  const char *pcBack = NULL;

  if (NULL == pcPath)
  {
    return NULL;
  }
  pcSlash = strrchr(pcPath, '/');
  pcBack = strrchr(pcPath, '\\');
  if (NULL == pcSlash)
  {
    return pcBack;
  }
  if (NULL == pcBack)
  {
    return pcSlash;
  }
  return (pcBack > pcSlash) ? pcBack : pcSlash;
}

dao_err_code_et dao_plat_hostname_raw(dm_out dao_sb_st *pstOut)
{
  char acBuf[256];
  size_t uSz = sizeof(acBuf);
  int iRc = 0;
  size_t uStart = 0u;
  size_t uEnd = 0u;

  dao_sb_clear(pstOut);
  iRc = dm_os_gethostname(acBuf, &uSz);
  if (0 != iRc)
  {
    return DAO_ERR_IO;
  }
  acBuf[sizeof(acBuf) - 1u] = '\0';
  uEnd = strlen(acBuf);
  while ((uStart < uEnd) && (0 != isspace((unsigned char)acBuf[uStart])))
  {
    uStart++;
  }
  while ((uEnd > uStart) && (0 != isspace((unsigned char)acBuf[uEnd - 1u])))
  {
    uEnd--;
  }
  if (uEnd <= uStart)
  {
    return DAO_ERR_NOT_FOUND;
  }
  return dao_sb_append_n(pstOut, acBuf + uStart, uEnd - uStart);
}

int dao_plat_path_ncmp(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uLen)
{
#ifdef _WIN32
  return dao_strncasecmp(pcA, pcB, uLen);
#else
  return strncmp(pcA, pcB, uLen);
#endif
}

int64 dao_plat_now_ms(void)
{
  dm_timeval64_st stTv;

  memset(&stTv, 0, sizeof(stTv));
  if (0 != dm_gettimeofday(&stTv))
  {
    return 0;
  }
  return ((int64)stTv.tv_sec * 1000) + (int64)(stTv.tv_usec / 1000);
}

bool_t dao_plat_file_mtime_size(dm_in const char *pcPath, dm_out int64 *pi64MtimeMs,
                                dm_out uint64 *pu64Size)
{
  dm_fs_st stReq;
  int iRc = 0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_FALSE;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_stat(NULL, &stReq, pcPath, NULL);
  if (0 != iRc)
  {
    dm_fs_req_cleanup(&stReq);
    return DM_FALSE;
  }
  if (NULL != pi64MtimeMs)
  {
    *pi64MtimeMs = ((int64)stReq.statbuf.st_mtim.tv_sec * 1000) +
                   (int64)(stReq.statbuf.st_mtim.tv_nsec / 1000000);
  }
  if (NULL != pu64Size)
  {
    *pu64Size = (uint64)stReq.statbuf.st_size;
  }
  dm_fs_req_cleanup(&stReq);
  return DM_TRUE;
}

void dao_path_norm_slashes(dm_io char *pcStr)
{
  if (NULL == pcStr)
  {
    return;
  }
  for (; '\0' != *pcStr; pcStr++)
  {
    if ('\\' == *pcStr)
    {
      *pcStr = '/';
    }
  }
  return;
}

static bool_t dao__localtime_safe(dm_in int64 i64TsMs, dm_out struct tm *pstTm)
{
  time_t tSec = (time_t)(i64TsMs / 1000);

  memset(pstTm, 0, sizeof(*pstTm));
#ifdef _WIN32
  return (0 == localtime_s(pstTm, &tSec)) ? DM_TRUE : DM_FALSE;
#else
  return (NULL != localtime_r(&tSec, pstTm)) ? DM_TRUE : DM_FALSE;
#endif
}

void dao_plat_format_local_time(dm_in int64 i64TsMs, dm_out char *pcOut, dm_in size_t uOutSz)
{
  struct tm stTm;

  if ((NULL == pcOut) || (0u == uOutSz))
  {
    return;
  }
  if ((i64TsMs <= 0) || (DM_FALSE == dao__localtime_safe(i64TsMs, &stTm)))
  {
    (void)snprintf(pcOut, uOutSz, "1970-01-01 00:00:00");
    return;
  }
  (void)snprintf(pcOut, uOutSz, "%04d-%02d-%02d %02d:%02d:%02d", stTm.tm_year + 1900,
                 stTm.tm_mon + 1, stTm.tm_mday, stTm.tm_hour, stTm.tm_min, stTm.tm_sec);
  return;
}

void dao_plat_format_id_stamp(dm_in int64 i64TsMs, dm_out char *pcOut, dm_in size_t uOutSz)
{
  struct tm stTm;

  if ((NULL == pcOut) || (0u == uOutSz))
  {
    return;
  }
  if (DM_FALSE == dao__localtime_safe(i64TsMs, &stTm))
  {
    (void)snprintf(pcOut, uOutSz, "%lld", (long long)i64TsMs);
    return;
  }
  (void)snprintf(pcOut, uOutSz, "%02d%02d-%02d%02d%02d", stTm.tm_mon + 1, stTm.tm_mday,
                 stTm.tm_hour, stTm.tm_min, stTm.tm_sec);
  return;
}

int dao_plat_remove_file(dm_in const char *pcPath)
{
  dm_fs_st stReq;
  int iRc = 0;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_INVALID;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_unlink(NULL, &stReq, pcPath, NULL);
  dm_fs_req_cleanup(&stReq);
  return (0 == iRc) ? DM_OK : iRc;
}

int dao_plat_rename_file(dm_in const char *pcOld, dm_in const char *pcNew)
{
  dm_fs_st stReq;
  int iRc = 0;

  if ((NULL == pcOld) || (NULL == pcNew) || ('\0' == pcOld[0]) || ('\0' == pcNew[0]))
  {
    return DM_INVALID;
  }
  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_rename(NULL, &stReq, pcOld, pcNew, NULL);
  dm_fs_req_cleanup(&stReq);
  return (0 == iRc) ? DM_OK : iRc;
}

dao_err_code_et dao_plat_write_temp_file(dm_in const char *pcTargetPath, dm_in const char *pcData,
                                         dm_in size_t uLen, dm_out dao_sb_st *pstTmpPath)
{
  const char *pcSep = NULL;
  const char *pcName = NULL;
  dao_sb_st stDir;
  int iRc = 0;

  if ((NULL == pcTargetPath) || (NULL == pstTmpPath))
  {
    return DAO_ERR_ARGS;
  }
  dao_sb_init(pstTmpPath);
  pcSep = dao_path_last_sep(pcTargetPath);
  dao_sb_init(&stDir);
  if (NULL != pcSep)
  {
    (void)dao_sb_append_n(&stDir, pcTargetPath, (size_t)(pcSep - pcTargetPath));
    pcName = pcSep + 1;
  }
  else
  {
    (void)dao_sb_append(&stDir, ".");
    pcName = pcTargetPath;
  }
  if ((DM_TRUE == dao_plat_path_exists(stDir.pcData)) &&
      (DM_FALSE == dao_plat_path_is_dir(stDir.pcData)))
  {
    dao_sb_free(&stDir);
    return DAO_ERR_IO;
  }
  if (DM_OK != dm_fs_mkdir_p(stDir.pcData, 0755))
  {
    dao_sb_free(&stDir);
    return DAO_ERR_IO;
  }
  (void)dao_sb_appendf(pstTmpPath, "%s/.%s.dao-tmp", stDir.pcData,
                       ('\0' != pcName[0]) ? pcName : "card.md");
  dao_sb_free(&stDir);
  if (DM_TRUE == dao_plat_path_is_dir(pstTmpPath->pcData))
  {
    dao_sb_free(pstTmpPath);
    return DAO_ERR_IO;
  }
  iRc = dm_fs_write_atomic(pstTmpPath->pcData, (NULL != pcData) ? pcData : "", uLen, 0644);
  if (DM_OK != iRc)
  {
    dao_sb_free(pstTmpPath);
    return DAO_ERR_IO;
  }
  return DAO_ERR_OK;
}
