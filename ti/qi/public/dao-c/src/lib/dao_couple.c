/**
 ******************************************************************************
 * @file    dao_couple.c
 * @author  dao
 * @version 0.2.1
 * @brief   关联防漏改检查引擎（DAO-049）：
 *          1. Google 式块级注释 LINT.IfChange / LINT.ThenChange 精确行区间联动校验；
 *          2. 文件级挂钩表 coupled.toml（原生支持 [[couple]] 与 [couple.<id>] 双向/单向组）。
 *          纯 C11 零外部依赖，全底层走 DM v3.4.0 原语与 SLUB 内存标签管理。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <ctype.h>  /* isalnum / isspace */
#include <stdlib.h> /* strtoul */
#include <string.h> /* memchr / memcmp / memset / strchr / strcmp / strlen / strncmp / strrchr */

#define DAO__COUPLE_DIFF_MAX_BYTES ((size_t)16u * 1024u * 1024u)
#define DAO__COUPLE_GIT_TIMEOUT_MS 15000u

/* ==========================================================================
 * 内部数据结构
 * ========================================================================== */

typedef struct dao__line_range
{
  size_t uStart; /* 1-based 起始行（含） */
  size_t uEnd;   /* 1-based 结束行（含） */
} dao__line_range_st;

typedef struct dao__cfile
{
  char *pcPath;                   /* 仓库相对路径（统一 '/' 分隔） */
  bool_t bDeleted;                /* 本次 diff 是否删除了该文件 */
  dao__line_range_st *pstRanges;  /* 新文件变更行区间列表 */
  size_t uRangesLen;
  size_t uRangesCap;
} dao__cfile_st;

typedef struct dao__cfile_list
{
  dao__cfile_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao__cfile_list_st;

typedef struct dao__if_target
{
  char *pcFile;  /* 规范化后的目标相对路径 */
  char *pcBlock; /* 可选目标块名（无则空串） */
} dao__if_target_st;

typedef struct dao__if_block
{
  char *pcName;                 /* 块名（无名则空串） */
  size_t uStartLine;            /* LINT.IfChange 所在 1-based 行号 */
  size_t uEndLine;              /* LINT.ThenChange(...) 结束 1-based 行号 */
  dao__if_target_st *pstTargets;/* 目标列表 */
  size_t uTargetsLen;
  size_t uTargetsCap;
} dao__if_block_st;

typedef struct dao__if_doc
{
  char *pcFile;               /* 仓库相对路径 */
  bool_t bReadable;           /* 文件可读且为文本 */
  dao__if_block_st *pstBlocks;/* 块列表 */
  size_t uBlocksLen;
  size_t uBlocksCap;
} dao__if_doc_st;

typedef struct dao__if_cache
{
  dao__if_doc_st *pstDocs;
  size_t uLen;
  size_t uCap;
} dao__if_cache_st;

/* ==========================================================================
 * 报告释放与发现追加（去重）
 * ========================================================================== */

void dao_couple_report_free(dm_io dao_couple_report_st *pstRep)
{
  size_t uIdx = 0u;

  if (NULL == pstRep)
  {
    return;
  }
  dao_mem_free(pstRep->pcRepo);
  for (uIdx = 0u; uIdx < pstRep->uLen; uIdx++)
  {
    dao_mem_free(pstRep->pstItems[uIdx].pcKind);
    dao_mem_free(pstRep->pstItems[uIdx].pcSourceFile);
    dao_mem_free(pstRep->pstItems[uIdx].pcBlock);
    dao_mem_free(pstRep->pstItems[uIdx].pcTargetFile);
    dao_mem_free(pstRep->pstItems[uIdx].pcTargetBlock);
    dao_mem_free(pstRep->pstItems[uIdx].pcMessage);
  }
  dao_mem_free(pstRep->pstItems);
  for (uIdx = 0u; uIdx < pstRep->uFidelityLen; uIdx++)
  {
    dao_mem_free(pstRep->pstFidelity[uIdx].pcKind);
    dao_mem_free(pstRep->pstFidelity[uIdx].pcFile);
    dao_mem_free(pstRep->pstFidelity[uIdx].pcToken);
    dao_mem_free(pstRep->pstFidelity[uIdx].pcMessage);
  }
  dao_mem_free(pstRep->pstFidelity);
  memset(pstRep, 0, sizeof(*pstRep));
  return;
}

typedef struct dao__cpl_finding_arg
{
  const char *pcKind;
  const char *pcSourceFile;
  const char *pcBlock;
  const char *pcTargetFile;
  const char *pcTargetBlock;
  size_t uLine;
  const char *pcMessage;
} dao__cpl_finding_arg_st;

static void dao__cpl_add_finding(dm_io dao_couple_report_st *pstRep,
                                 dm_in const dao__cpl_finding_arg_st *pstArg)
{
  const char *pcKind = (NULL != pstArg->pcKind) ? pstArg->pcKind : "";
  const char *pcSrc = (NULL != pstArg->pcSourceFile) ? pstArg->pcSourceFile : "";
  const char *pcBlk = (NULL != pstArg->pcBlock) ? pstArg->pcBlock : "";
  const char *pcTgt = (NULL != pstArg->pcTargetFile) ? pstArg->pcTargetFile : "";
  const char *pcTblk = (NULL != pstArg->pcTargetBlock) ? pstArg->pcTargetBlock : "";
  const char *pcMsg = (NULL != pstArg->pcMessage) ? pstArg->pcMessage : "";
  dao_couple_finding_st *pstF = NULL;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstRep->uLen; uIdx++)
  {
    const dao_couple_finding_st *pstCur = &pstRep->pstItems[uIdx];
    if ((0 == strcmp(pstCur->pcKind, pcKind)) && (0 == strcmp(pstCur->pcSourceFile, pcSrc)) &&
        (0 == strcmp(pstCur->pcBlock, pcBlk)) && (0 == strcmp(pstCur->pcTargetFile, pcTgt)) &&
        (0 == strcmp(pstCur->pcTargetBlock, pcTblk)) && (pstCur->uLine == pstArg->uLine))
    {
      return;
    }
  }
  if (pstRep->uLen == pstRep->uCap)
  {
    size_t uNewCap = (0u != pstRep->uCap) ? (pstRep->uCap * 2u) : 16u;
    dao_couple_finding_st *pstNew = (dao_couple_finding_st *)dao_mem_realloc(
        pstRep->pstItems, uNewCap * sizeof(dao_couple_finding_st), DAO_MEM_TAG_UTIL);
    if (NULL == pstNew)
    {
      return;
    }
    pstRep->pstItems = pstNew;
    pstRep->uCap = uNewCap;
  }
  pstF = &pstRep->pstItems[pstRep->uLen++];
  pstF->pcKind = dao_strdup_tag(pcKind, DAO_MEM_TAG_UTIL);
  pstF->pcSourceFile = dao_strdup_tag(pcSrc, DAO_MEM_TAG_UTIL);
  pstF->pcBlock = dao_strdup_tag(pcBlk, DAO_MEM_TAG_UTIL);
  pstF->pcTargetFile = dao_strdup_tag(pcTgt, DAO_MEM_TAG_UTIL);
  pstF->pcTargetBlock = dao_strdup_tag(pcTblk, DAO_MEM_TAG_UTIL);
  pstF->uLine = pstArg->uLine;
  pstF->pcMessage = dao_strdup_tag(pcMsg, DAO_MEM_TAG_UTIL);
  return;
}

/* ==========================================================================
 * 路径规范化与字符串辅助
 * ========================================================================== */

static void dao__cpl_trim_span(dm_in const char *pcStr, dm_in size_t uLen,
                               dm_out const char **ppcOut, dm_out size_t *puOutLen)
{
  while ((uLen > 0u) && (0 != isspace((unsigned char)*pcStr)))
  {
    pcStr++;
    uLen--;
  }
  while ((uLen > 0u) && (0 != isspace((unsigned char)pcStr[uLen - 1u])))
  {
    uLen--;
  }
  *ppcOut = pcStr;
  *puOutLen = uLen;
  return;
}

/* 将相对路径规范化（解析 '.' 与 '..'，统一 '/' 分隔）；若以 ./ 或 ../ 开头且提供 pcBaseFile 则相对其目录解析 */
static void dao__cpl_norm_rel_path(dm_in const char *pcRaw, dm_in const char *pcBaseFile,
                                   dm_out dao_sb_st *pstOut)
{
  dao_sb_st stCombined;
  dao_sv_st stSegs;
  const char *pcCur = NULL;
  size_t uIdx = 0u;

  dao_sb_clear(pstOut);
  if ((NULL == pcRaw) || ('\0' == pcRaw[0]))
  {
    return;
  }
  dao_sb_init(&stCombined);
  if ((NULL != pcBaseFile) && ('\0' != pcBaseFile[0]) &&
      ((0 == strncmp(pcRaw, "./", 2u)) || (0 == strncmp(pcRaw, "../", 3u)) ||
       (0 == strncmp(pcRaw, ".\\", 2u)) || (0 == strncmp(pcRaw, "..\\", 3u))))
  {
    const char *pcLast = strrchr(pcBaseFile, '/');
    if (NULL != pcLast)
    {
      (void)dao_sb_append_n(&stCombined, pcBaseFile, (size_t)(pcLast - pcBaseFile));
      (void)dao_sb_append_ch(&stCombined, '/');
    }
  }
  (void)dao_sb_append(&stCombined, pcRaw);
  if (NULL != stCombined.pcData)
  {
    dao_path_norm_slashes(stCombined.pcData);
  }

  dao_sv_init(&stSegs);
  pcCur = (NULL != stCombined.pcData) ? stCombined.pcData : "";
  while ('\0' != *pcCur)
  {
    const char *pcS = NULL;
    size_t uSegLen = 0u;
    while ('/' == *pcCur)
    {
      pcCur++;
    }
    if ('\0' == *pcCur)
    {
      break;
    }
    pcS = pcCur;
    while (('\0' != *pcCur) && ('/' != *pcCur))
    {
      pcCur++;
    }
    uSegLen = (size_t)(pcCur - pcS);
    if ((1u == uSegLen) && ('.' == pcS[0]))
    {
      continue;
    }
    if ((2u == uSegLen) && ('.' == pcS[0]) && ('.' == pcS[1]))
    {
      if (0u == stSegs.uLen)
      {
        /* 越出仓库根路径，判为非法目标并返回空串 */
        dao_sb_clear(pstOut);
        dao_sv_free(&stSegs);
        dao_sb_free(&stCombined);
        return;
      }
      dao_mem_free(stSegs.ppcItems[stSegs.uLen - 1u]);
      stSegs.uLen--;
      continue;
    }
    (void)dao_sv_push_n(&stSegs, pcS, uSegLen);
  }

  for (uIdx = 0u; uIdx < stSegs.uLen; uIdx++)
  {
    if (uIdx > 0u)
    {
      (void)dao_sb_append_ch(pstOut, '/');
    }
    (void)dao_sb_append(pstOut, stSegs.ppcItems[uIdx]);
  }
  dao_sv_free(&stSegs);
  dao_sb_free(&stCombined);
  return;
}

/* ==========================================================================
 * 变更文件集合管理与 git diff 解析
 * ========================================================================== */

static void dao__cfile_list_free(dm_io dao__cfile_list_st *pstList)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstList->uLen; uIdx++)
  {
    dao_mem_free(pstList->pstItems[uIdx].pcPath);
    dao_mem_free(pstList->pstItems[uIdx].pstRanges);
  }
  dao_mem_free(pstList->pstItems);
  memset(pstList, 0, sizeof(*pstList));
  return;
}

static dao__cfile_st *dao__cfile_find(dm_in const dao__cfile_list_st *pstList,
                                      dm_in const char *pcPath)
{
  size_t uIdx = 0u;

  if ((NULL == pstList) || (NULL == pcPath))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstList->uLen; uIdx++)
  {
    if (0 == strcmp(pstList->pstItems[uIdx].pcPath, pcPath))
    {
      return &pstList->pstItems[uIdx];
    }
  }
  return NULL;
}

static dao__cfile_st *dao__cfile_get_or_add(dm_io dao__cfile_list_st *pstList,
                                            dm_in const char *pcPath)
{
  dao__cfile_st *pstHit = dao__cfile_find(pstList, pcPath);

  if (NULL != pstHit)
  {
    return pstHit;
  }
  if (pstList->uLen == pstList->uCap)
  {
    size_t uNewCap = (0u != pstList->uCap) ? (pstList->uCap * 2u) : 16u;
    dao__cfile_st *pstNew = (dao__cfile_st *)dao_mem_realloc(
        pstList->pstItems, uNewCap * sizeof(dao__cfile_st), DAO_MEM_TAG_UTIL);
    if (NULL == pstNew)
    {
      return NULL;
    }
    pstList->pstItems = pstNew;
    pstList->uCap = uNewCap;
  }
  pstHit = &pstList->pstItems[pstList->uLen++];
  memset(pstHit, 0, sizeof(*pstHit));
  pstHit->pcPath = dao_strdup_tag(pcPath, DAO_MEM_TAG_UTIL);
  return pstHit;
}

static void dao__cfile_add_range(dm_io dao__cfile_st *pstFile, dm_in size_t uStart,
                                 dm_in size_t uEnd)
{
  if (NULL == pstFile)
  {
    return;
  }
  if (uEnd < uStart)
  {
    uEnd = uStart;
  }
  if (pstFile->uRangesLen == pstFile->uRangesCap)
  {
    size_t uNewCap = (0u != pstFile->uRangesCap) ? (pstFile->uRangesCap * 2u) : 8u;
    dao__line_range_st *pstNew = (dao__line_range_st *)dao_mem_realloc(
        pstFile->pstRanges, uNewCap * sizeof(dao__line_range_st), DAO_MEM_TAG_UTIL);
    if (NULL == pstNew)
    {
      return;
    }
    pstFile->pstRanges = pstNew;
    pstFile->uRangesCap = uNewCap;
  }
  pstFile->pstRanges[pstFile->uRangesLen].uStart = uStart;
  pstFile->pstRanges[pstFile->uRangesLen].uEnd = uEnd;
  pstFile->uRangesLen++;
  return;
}

static bool_t dao__cfile_overlaps(dm_in const dao__cfile_st *pstFile, dm_in size_t uStart,
                                  dm_in size_t uEnd)
{
  size_t uIdx = 0u;

  if (NULL == pstFile)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstFile->uRangesLen; uIdx++)
  {
    if ((pstFile->pstRanges[uIdx].uStart <= uEnd) && (pstFile->pstRanges[uIdx].uEnd >= uStart))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

/* 解析 git diff 的 "--- <path>" 或 "+++ <path>"，处理双引号转义与 a/ b/ 前缀 */
void dao_couple_parse_diff_path(dm_in const char *pcRaw, dm_in size_t uRawLen,
                                dm_in char cPrefixChar, dm_out dao_sb_st *pstOut)
{
  dao_sb_st stUnq;
  const char *pcP = pcRaw;
  size_t uLen = uRawLen;
  const char *pcClean = NULL;

  dao_sb_clear(pstOut);
  while ((uLen > 0u) && (('\r' == pcP[uLen - 1u]) || ('\t' == pcP[uLen - 1u])))
  {
    uLen--;
  }
  if ((9u == uLen) && (0 == memcmp(pcP, "/dev/null", 9u)))
  {
    (void)dao_sb_append(pstOut, "/dev/null");
    return;
  }

  dao_sb_init(&stUnq);
  if ((uLen >= 2u) && ('"' == pcP[0]) && ('"' == pcP[uLen - 1u]))
  {
    size_t uI = 1u;
    while (uI + 1u < uLen)
    {
      char cCh = pcP[uI++];
      if (('\\' == cCh) && (uI + 1u < uLen))
      {
        char cEsc = pcP[uI++];
        if ((cEsc >= '0') && (cEsc <= '7') && (uI + 2u <= uLen - 1u) && (pcP[uI] >= '0') &&
            (pcP[uI] <= '7') && (pcP[uI + 1u] >= '0') && (pcP[uI + 1u] <= '7'))
        {
          unsigned int uOct = (unsigned int)((cEsc - '0') * 64 + (pcP[uI] - '0') * 8 +
                                             (pcP[uI + 1u] - '0'));
          uI += 2u;
          (void)dao_sb_append_ch(&stUnq, (char)(uOct & 0xFFu));
        }
        else if ('n' == cEsc)
        {
          (void)dao_sb_append_ch(&stUnq, '\n');
        }
        else if ('r' == cEsc)
        {
          (void)dao_sb_append_ch(&stUnq, '\r');
        }
        else if ('t' == cEsc)
        {
          (void)dao_sb_append_ch(&stUnq, '\t');
        }
        else
        {
          (void)dao_sb_append_ch(&stUnq, cEsc);
        }
      }
      else
      {
        (void)dao_sb_append_ch(&stUnq, cCh);
      }
    }
  }
  else
  {
    /* 若末尾带有制表符时间戳则截断 */
    const char *pcTab = (const char *)memchr(pcP, '\t', uLen);
    if (NULL != pcTab)
    {
      uLen = (size_t)(pcTab - pcP);
    }
    (void)dao_sb_append_n(&stUnq, pcP, uLen);
  }

  pcClean = (NULL != stUnq.pcData) ? stUnq.pcData : "";
  if ((cPrefixChar == pcClean[0]) && ('/' == pcClean[1]))
  {
    pcClean += 2;
  }
  dao__cpl_norm_rel_path(pcClean, NULL, pstOut);
  dao_sb_free(&stUnq);
  return;
}

static bool_t dao__cpl_parse_hunk_new_range(dm_in const char *pcLine, dm_in size_t uLen,
                                            dm_out size_t *puStart, dm_out size_t *puEnd)
{
  const char *pcEnd = pcLine + uLen;
  const char *pcP = pcLine + 3u;
  char *pcAfter = NULL;
  unsigned long ulStart = 0u;
  unsigned long ulCount = 1u;

  while ((pcP + 1 < pcEnd) && !((' ' == pcP[0]) && ('+' == pcP[1])))
  {
    pcP++;
  }
  if ((pcP + 2 >= pcEnd) || (' ' != pcP[0]) || ('+' != pcP[1]))
  {
    return DM_FALSE;
  }
  pcP += 2;
  if ((pcP >= pcEnd) || !((*pcP >= '0') && (*pcP <= '9')))
  {
    return DM_FALSE;
  }
  ulStart = strtoul(pcP, &pcAfter, 10);
  if ((NULL == pcAfter) || (pcAfter > pcEnd))
  {
    return DM_FALSE;
  }
  if ((pcAfter < pcEnd) && (',' == *pcAfter))
  {
    char *pcAfterCnt = NULL;
    ulCount = strtoul(pcAfter + 1, &pcAfterCnt, 10);
    if ((NULL == pcAfterCnt) || (pcAfterCnt == pcAfter + 1))
    {
      return DM_FALSE;
    }
  }
  if (0u == ulCount)
  {
    size_t uAnchor = (ulStart > 0u) ? (size_t)ulStart : 1u;
    *puStart = uAnchor;
    *puEnd = uAnchor;
  }
  else
  {
    *puStart = (size_t)ulStart;
    *puEnd = (size_t)(ulStart + ulCount - 1u);
  }
  return DM_TRUE;
}

static void dao__cpl_parse_diff(dm_in const char *pcDiff, dm_in size_t uDiffLen,
                                dm_io dao__cfile_list_st *pstFiles)
{
  const char *pcCur = pcDiff;
  const char *pcEnd = (NULL != pcDiff) ? (pcDiff + uDiffLen) : NULL;
  dao__cfile_st *pstCurFile = NULL;
  bool_t bInHeader = DM_FALSE;
  dao_sb_st stOldPath;
  dao_sb_st stNewPath;

  if ((NULL == pcDiff) || (0u == uDiffLen))
  {
    return;
  }
  dao_sb_init(&stOldPath);
  dao_sb_init(&stNewPath);

  while (pcCur < pcEnd)
  {
    size_t uRem = (size_t)(pcEnd - pcCur);
    const char *pcNl = (const char *)memchr(pcCur, '\n', uRem);
    size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : uRem;
    while ((uLl > 0u) && ('\r' == pcCur[uLl - 1u]))
    {
      uLl--;
    }

    if ((uLl >= 11u) && (0 == memcmp(pcCur, "diff --git ", 11u)))
    {
      bInHeader = DM_TRUE;
      pstCurFile = NULL;
      dao_sb_clear(&stOldPath);
      dao_sb_clear(&stNewPath);
    }
    else if ((DM_TRUE == bInHeader) && (uLl >= 4u) && (0 == memcmp(pcCur, "--- ", 4u)))
    {
      dao_couple_parse_diff_path(pcCur + 4u, uLl - 4u, 'a', &stOldPath);
    }
    else if ((DM_TRUE == bInHeader) && (uLl >= 4u) && (0 == memcmp(pcCur, "+++ ", 4u)))
    {
      dao_couple_parse_diff_path(pcCur + 4u, uLl - 4u, 'b', &stNewPath);
      if ((NULL != stNewPath.pcData) && (0 == strcmp(stNewPath.pcData, "/dev/null")))
      {
        if ((NULL != stOldPath.pcData) && (stOldPath.uLen > 0u) &&
            (0 != strcmp(stOldPath.pcData, "/dev/null")))
        {
          pstCurFile = dao__cfile_get_or_add(pstFiles, stOldPath.pcData);
          if (NULL != pstCurFile)
          {
            pstCurFile->bDeleted = DM_TRUE;
          }
        }
        else
        {
          pstCurFile = NULL;
        }
      }
      else if ((NULL != stNewPath.pcData) && (stNewPath.uLen > 0u))
      {
        pstCurFile = dao__cfile_get_or_add(pstFiles, stNewPath.pcData);
        if (NULL != pstCurFile)
        {
          pstCurFile->bDeleted = DM_FALSE;
        }
      }
    }
    else if ((NULL != pstCurFile) && (uLl >= 6u) && (0 == memcmp(pcCur, "@@ ", 3u)))
    {
      size_t uS = 0u;
      size_t uE = 0u;
      bInHeader = DM_FALSE;
      if (DM_TRUE == dao__cpl_parse_hunk_new_range(pcCur, uLl, &uS, &uE))
      {
        dao__cfile_add_range(pstCurFile, uS, uE);
      }
    }

    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }

  dao_sb_free(&stNewPath);
  dao_sb_free(&stOldPath);
  return;
}

static dao_err_code_et dao__cpl_run_git(dm_in const char *const *ppcArgv,
                                        dm_out dao_spawn_res_st *pstRes,
                                        dm_out dao_error_st *pstErr)
{
  dao_spawn_cfg_st stCfg;
  int iRc = 0;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = ppcArgv;
  stCfg.u32TimeoutMs = DAO__COUPLE_GIT_TIMEOUT_MS;
  stCfg.uMaxOutBytes = DAO__COUPLE_DIFF_MAX_BYTES;
  iRc = dao_plat_spawn_sync(&stCfg, pstRes);
  if (DM_OK != iRc)
  {
    dao_spawn_res_free(pstRes);
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to invoke git executable");
  }
  if (DM_TRUE == pstRes->bTimedOut)
  {
    dao_spawn_res_free(pstRes);
    return dao_err_set(pstErr, DAO_ERR_IO, "git command timed out");
  }
  if (DM_TRUE == pstRes->bTruncated)
  {
    dao_spawn_res_free(pstRes);
    return dao_err_set(pstErr, DAO_ERR_IO, "git diff output exceeded 16 MiB limit (truncated)");
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__cpl_resolve_git_root(dm_in const char *pcHintDir,
                                                 dm_out dao_sb_st *pstOutRepo,
                                                 dm_out dao_error_st *pstErr)
{
  dao_sb_st stDir;
  dao_spawn_res_st stRes;
  dao_err_code_et eRc = DAO_ERR_OK;
  const char *apcTop[6];
  size_t uLen = 0u;

  dao_sb_init(&stDir);
  if ((NULL != pcHintDir) && ('\0' != pcHintDir[0]))
  {
    if ((DAO_ERR_OK != dao_plat_path_realpath(pcHintDir, &stDir)) ||
        (DM_FALSE == dao_plat_path_is_dir(stDir.pcData)))
    {
      dao_sb_free(&stDir);
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "repo directory not found: %s", pcHintDir);
    }
  }
  else if (DAO_ERR_OK != dao_plat_path_getcwd(&stDir))
  {
    dao_sb_free(&stDir);
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to get current working directory");
  }

  apcTop[0] = "git";
  apcTop[1] = "-C";
  apcTop[2] = stDir.pcData;
  apcTop[3] = "rev-parse";
  apcTop[4] = "--show-toplevel";
  apcTop[5] = NULL;

  eRc = dao__cpl_run_git(apcTop, &stRes, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stDir);
    return eRc;
  }
  if ((0 != stRes.i64ExitCode) || (NULL == stRes.stStdout.pcData) || (0u == stRes.stStdout.uLen))
  {
    dao_spawn_res_free(&stRes);
    dao_sb_free(&stDir);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "not a git repository: %s",
                       (NULL != pcHintDir) ? pcHintDir : ".");
  }
  uLen = stRes.stStdout.uLen;
  while ((uLen > 0u) &&
         (('\n' == stRes.stStdout.pcData[uLen - 1u]) || ('\r' == stRes.stStdout.pcData[uLen - 1u])))
  {
    uLen--;
  }
  stRes.stStdout.pcData[uLen] = '\0';
  stRes.stStdout.uLen = uLen;

  dao_sb_clear(pstOutRepo);
  if (DAO_ERR_OK != dao_plat_path_realpath(stRes.stStdout.pcData, pstOutRepo))
  {
    (void)dao_sb_append(pstOutRepo, stRes.stStdout.pcData);
  }
  dao_spawn_res_free(&stRes);
  dao_sb_free(&stDir);
  return DAO_ERR_OK;
}

static bool_t dao__cpl_valid_git_ref(dm_in const char *pcRef)
{
  const char *pcP = pcRef;

  if ((NULL == pcRef) || ('\0' == pcRef[0]) || ('-' == pcRef[0]))
  {
    return DM_FALSE;
  }
  while ('\0' != *pcP)
  {
    unsigned char u8Ch = (unsigned char)*pcP++;
    if ((u8Ch < 0x20u) || (0x7Fu == u8Ch) || (0 != isspace((int)u8Ch)))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dao__cpl_move_raw_diff(dm_io dao_spawn_res_st *pstRes,
                                   dm_out dao_sb_st *pstRawDiffOut)
{
  if (NULL != pstRawDiffOut)
  {
    dao_sb_free(pstRawDiffOut);
    *pstRawDiffOut = pstRes->stStdout;
    dao_sb_init(&pstRes->stStdout);
  }
  return;
}

static dao_err_code_et dao__cpl_collect_diff(dm_in const char *pcRepo,
                                             dm_in const dao_couple_opt_st *pstOpt,
                                             dm_io dao__cfile_list_st *pstFiles,
                                             dm_out dao_sb_st *pstRawDiffOut,
                                             dm_out bool_t *pbUsedStaged,
                                             dm_out dao_error_st *pstErr)
{
  dao_spawn_res_st stRes;
  dao_err_code_et eRc = DAO_ERR_OK;
  const char *apcCmd[24];
  size_t uN = 0u;

  if (NULL != pbUsedStaged)
  {
    *pbUsedStaged = DM_FALSE;
  }
  if ((NULL != pstOpt->pcBase) && ('\0' != pstOpt->pcBase[0]) &&
      (DM_FALSE == dao__cpl_valid_git_ref(pstOpt->pcBase)))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid git base ref (must not start with '-'): %s",
                       pstOpt->pcBase);
  }

  apcCmd[uN++] = "git";
  apcCmd[uN++] = "-C";
  apcCmd[uN++] = pcRepo;
  apcCmd[uN++] = "-c";
  apcCmd[uN++] = "core.quotepath=false";
  apcCmd[uN++] = "-c";
  apcCmd[uN++] = "diff.mnemonicPrefix=false";
  apcCmd[uN++] = "-c";
  apcCmd[uN++] = "diff.noprefix=false";
  apcCmd[uN++] = "diff";
  apcCmd[uN++] = "--no-ext-diff";
  apcCmd[uN++] = "--unified=0";
  apcCmd[uN++] = "--no-color";

  if (DM_TRUE == pstOpt->bStaged)
  {
    apcCmd[uN++] = "--staged";
    apcCmd[uN++] = "--";
    apcCmd[uN] = NULL;
    eRc = dao__cpl_run_git(apcCmd, &stRes, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    if (0 != stRes.i64ExitCode)
    {
      const char *pcMsg = (NULL != stRes.stStderr.pcData) ? stRes.stStderr.pcData : "";
      dao_err_code_et eErr =
          dao_err_set(pstErr, DAO_ERR_ARGS, "git diff --staged failed: %s", pcMsg);
      dao_spawn_res_free(&stRes);
      return eErr;
    }
    dao__cpl_parse_diff(stRes.stStdout.pcData, stRes.stStdout.uLen, pstFiles);
    if (NULL != pbUsedStaged)
    {
      *pbUsedStaged = DM_TRUE;
    }
    dao__cpl_move_raw_diff(&stRes, pstRawDiffOut);
    dao_spawn_res_free(&stRes);
    return DAO_ERR_OK;
  }

  if ((NULL != pstOpt->pcBase) && ('\0' != pstOpt->pcBase[0]))
  {
    apcCmd[uN++] = pstOpt->pcBase;
    apcCmd[uN++] = "--";
    apcCmd[uN] = NULL;
    eRc = dao__cpl_run_git(apcCmd, &stRes, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    if (0 != stRes.i64ExitCode)
    {
      const char *pcMsg = (NULL != stRes.stStderr.pcData) ? stRes.stStderr.pcData : "";
      dao_err_code_et eErr = dao_err_set(pstErr, DAO_ERR_ARGS, "git diff %s failed: %s",
                                         pstOpt->pcBase, pcMsg);
      dao_spawn_res_free(&stRes);
      return eErr;
    }
    dao__cpl_parse_diff(stRes.stStdout.pcData, stRes.stStdout.uLen, pstFiles);
    dao__cpl_move_raw_diff(&stRes, pstRawDiffOut);
    dao_spawn_res_free(&stRes);
    return DAO_ERR_OK;
  }

  /* 默认：工作区 + 暂存区相对 HEAD；若仓库尚无 HEAD 则回退 --staged */
  apcCmd[uN] = "HEAD";
  apcCmd[uN + 1u] = "--";
  apcCmd[uN + 2u] = NULL;
  eRc = dao__cpl_run_git(apcCmd, &stRes, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == stRes.i64ExitCode)
  {
    dao__cpl_parse_diff(stRes.stStdout.pcData, stRes.stStdout.uLen, pstFiles);
    dao__cpl_move_raw_diff(&stRes, pstRawDiffOut);
    dao_spawn_res_free(&stRes);
    return DAO_ERR_OK;
  }
  dao_spawn_res_free(&stRes);

  apcCmd[uN] = "--staged";
  apcCmd[uN + 1u] = "--";
  apcCmd[uN + 2u] = NULL;
  eRc = dao__cpl_run_git(apcCmd, &stRes, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == stRes.i64ExitCode)
  {
    dao__cpl_parse_diff(stRes.stStdout.pcData, stRes.stStdout.uLen, pstFiles);
    if (NULL != pbUsedStaged)
    {
      *pbUsedStaged = DM_TRUE;
    }
    dao__cpl_move_raw_diff(&stRes, pstRawDiffOut);
  }
  dao_spawn_res_free(&stRes);
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 机制 ①：LINT.IfChange / LINT.ThenChange 解析与精确块级联动校验
 * ========================================================================== */

static void dao__if_block_free(dm_io dao__if_block_st *pstBlk)
{
  size_t uIdx = 0u;

  dao_mem_free(pstBlk->pcName);
  for (uIdx = 0u; uIdx < pstBlk->uTargetsLen; uIdx++)
  {
    dao_mem_free(pstBlk->pstTargets[uIdx].pcFile);
    dao_mem_free(pstBlk->pstTargets[uIdx].pcBlock);
  }
  dao_mem_free(pstBlk->pstTargets);
  memset(pstBlk, 0, sizeof(*pstBlk));
  return;
}

static void dao__if_cache_free(dm_io dao__if_cache_st *pstCache)
{
  size_t uD = 0u;
  size_t uB = 0u;

  for (uD = 0u; uD < pstCache->uLen; uD++)
  {
    dao__if_doc_st *pstDoc = &pstCache->pstDocs[uD];
    dao_mem_free(pstDoc->pcFile);
    for (uB = 0u; uB < pstDoc->uBlocksLen; uB++)
    {
      dao__if_block_free(&pstDoc->pstBlocks[uB]);
    }
    dao_mem_free(pstDoc->pstBlocks);
  }
  dao_mem_free(pstCache->pstDocs);
  memset(pstCache, 0, sizeof(*pstCache));
  return;
}

/* 剥离行首空白 + 最多一个可选注释前缀（HTML/C/Shell/SQL 注释）+ 空白，对齐 Tricorder 行首指令语法 */
static void dao__cpl_directive_head(dm_in const char *pcLine, dm_in size_t uLen,
                                    dm_out const char **ppcOut, dm_out size_t *puOutLen)
{
  const char *pcP = pcLine;
  const char *pcEnd = pcLine + uLen;

  while ((pcP < pcEnd) && ((' ' == *pcP) || ('\t' == *pcP)))
  {
    pcP++;
  }
  if ((pcEnd - pcP >= 4) && (0 == memcmp(pcP, "<!--", 4u)))
  {
    pcP += 4;
  }
  else if ((pcEnd - pcP >= 2) &&
           ((0 == memcmp(pcP, "/*", 2u)) || (0 == memcmp(pcP, "//", 2u)) ||
            (0 == memcmp(pcP, "--", 2u))))
  {
    pcP += 2;
  }
  else if ((pcP < pcEnd) && (('#' == *pcP) || ('*' == *pcP)))
  {
    pcP += 1;
  }
  while ((pcP < pcEnd) && ((' ' == *pcP) || ('\t' == *pcP)))
  {
    pcP++;
  }
  *ppcOut = pcP;
  *puOutLen = (size_t)(pcEnd - pcP);
  return;
}

/* 校验指令尾部仅允许空白 + 可选注释闭合符（--> 或 * /）+ 空白到行尾 */
static bool_t dao__cpl_trail_is_comment_end(dm_in const char *pcCur, dm_in const char *pcEnd)
{
  while ((pcCur < pcEnd) && ((' ' == *pcCur) || ('\t' == *pcCur)))
  {
    pcCur++;
  }
  if (pcCur == pcEnd)
  {
    return DM_TRUE;
  }
  if ((pcEnd - pcCur >= 3) && (0 == memcmp(pcCur, "-->", 3u)))
  {
    pcCur += 3;
  }
  else if ((pcEnd - pcCur >= 2) && (0 == memcmp(pcCur, "*/", 2u)))
  {
    pcCur += 2;
  }
  else
  {
    return DM_FALSE;
  }
  while ((pcCur < pcEnd) && ((' ' == *pcCur) || ('\t' == *pcCur)))
  {
    pcCur++;
  }
  return (pcCur == pcEnd) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__cpl_valid_block_name(dm_in const char *pcNm, dm_in size_t uLen)
{
  size_t uI = 0u;

  if (0u == uLen)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    unsigned char u8Ch = (unsigned char)pcNm[uI];
    if ((0 != isspace((int)u8Ch)) || ('<' == u8Ch) || ('>' == u8Ch) || ('`' == u8Ch) ||
        ('(' == u8Ch) || (')' == u8Ch) || (',' == u8Ch) || ('/' == u8Ch) || ('\\' == u8Ch) ||
        (':' == u8Ch))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dao__cpl_strip_quotes(dm_in const char *pcIn, dm_in size_t uLen,
                                  dm_out const char **ppcOut, dm_out size_t *puOutLen)
{
  dao__cpl_trim_span(pcIn, uLen, &pcIn, &uLen);
  if ((uLen >= 2u) &&
      ((('"' == pcIn[0]) && ('"' == pcIn[uLen - 1u])) ||
       (('\'' == pcIn[0]) && ('\'' == pcIn[uLen - 1u]))))
  {
    pcIn++;
    uLen -= 2u;
    dao__cpl_trim_span(pcIn, uLen, &pcIn, &uLen);
  }
  *ppcOut = pcIn;
  *puOutLen = uLen;
  return;
}

static void dao__if_block_add_target(dm_io dao__if_block_st *pstBlk, dm_in const char *pcSrcFile,
                                     dm_in const char *pcSpec, dm_in size_t uSpecLen)
{
  const char *pcClean = NULL;
  size_t uCleanLen = 0u;
  const char *pcColon = NULL;
  size_t uIdx = 0u;
  dao_sb_st stRawPath;
  dao_sb_st stNormPath;
  dao_sb_st stBlk;

  dao__cpl_strip_quotes(pcSpec, uSpecLen, &pcClean, &uCleanLen);
  if (0u == uCleanLen)
  {
    return;
  }

  /* 定位最后一个 ':'，仅当其后无 '/' 和 '\' 才视为 :block_name */
  for (uIdx = uCleanLen; uIdx > 0u; uIdx--)
  {
    char cCh = pcClean[uIdx - 1u];
    if (':' == cCh)
    {
      pcColon = pcClean + (uIdx - 1u);
      break;
    }
    if (('/' == cCh) || ('\\' == cCh))
    {
      break;
    }
  }

  dao_sb_init(&stRawPath);
  dao_sb_init(&stNormPath);
  dao_sb_init(&stBlk);

  if (NULL != pcColon)
  {
    const char *pcP = NULL;
    size_t uPl = 0u;
    const char *pcB = NULL;
    size_t uBl = 0u;
    dao__cpl_strip_quotes(pcClean, (size_t)(pcColon - pcClean), &pcP, &uPl);
    dao__cpl_strip_quotes(pcColon + 1u, uCleanLen - (size_t)(pcColon - pcClean) - 1u, &pcB, &uBl);
    if (uPl > 0u)
    {
      (void)dao_sb_append_n(&stRawPath, pcP, uPl);
    }
    if (uBl > 0u)
    {
      (void)dao_sb_append_n(&stBlk, pcB, uBl);
    }
  }
  else
  {
    (void)dao_sb_append_n(&stRawPath, pcClean, uCleanLen);
  }

  if (stRawPath.uLen > 0u)
  {
    dao__cpl_norm_rel_path(stRawPath.pcData, pcSrcFile, &stNormPath);
  }
  else if (stBlk.uLen > 0u)
  {
    (void)dao_sb_append(&stNormPath, pcSrcFile);
  }

  if (stNormPath.uLen > 0u)
  {
    if (pstBlk->uTargetsLen == pstBlk->uTargetsCap)
    {
      size_t uNewCap = (0u != pstBlk->uTargetsCap) ? (pstBlk->uTargetsCap * 2u) : 4u;
      dao__if_target_st *pstNew = (dao__if_target_st *)dao_mem_realloc(
          pstBlk->pstTargets, uNewCap * sizeof(dao__if_target_st), DAO_MEM_TAG_UTIL);
      if (NULL == pstNew)
      {
        dao_sb_free(&stBlk);
        dao_sb_free(&stNormPath);
        dao_sb_free(&stRawPath);
        return;
      }
      pstBlk->pstTargets = pstNew;
      pstBlk->uTargetsCap = uNewCap;
    }
    pstBlk->pstTargets[pstBlk->uTargetsLen].pcFile =
        dao_strdup_tag(stNormPath.pcData, DAO_MEM_TAG_UTIL);
    pstBlk->pstTargets[pstBlk->uTargetsLen].pcBlock =
        dao_strdup_tag((NULL != stBlk.pcData) ? stBlk.pcData : "", DAO_MEM_TAG_UTIL);
    pstBlk->uTargetsLen++;
  }

  dao_sb_free(&stBlk);
  dao_sb_free(&stNormPath);
  dao_sb_free(&stRawPath);
  return;
}

/* 清洗跨多行括号内每行可能残留的注释前缀（//、#、*、--、<!--）与后缀（-->、* /） */
static void dao__cpl_strip_comment_decor(dm_in const char *pcIn, dm_in size_t uLen,
                                         dm_out const char **ppcOut, dm_out size_t *puOutLen)
{
  dao__cpl_trim_span(pcIn, uLen, &pcIn, &uLen);
  for (;;)
  {
    if ((uLen >= 4u) && (0 == memcmp(pcIn, "<!--", 4u)))
    {
      pcIn += 4u;
      uLen -= 4u;
    }
    else if ((uLen >= 2u) && ((0 == memcmp(pcIn, "//", 2u)) || (0 == memcmp(pcIn, "/*", 2u)) ||
                              (0 == memcmp(pcIn, "--", 2u))))
    {
      pcIn += 2u;
      uLen -= 2u;
    }
    else if ((uLen >= 1u) && (('#' == pcIn[0]) || ('*' == pcIn[0])))
    {
      pcIn += 1u;
      uLen -= 1u;
    }
    else
    {
      break;
    }
    dao__cpl_trim_span(pcIn, uLen, &pcIn, &uLen);
  }
  for (;;)
  {
    if ((uLen >= 3u) && (0 == memcmp(pcIn + uLen - 3u, "-->", 3u)))
    {
      uLen -= 3u;
    }
    else if ((uLen >= 2u) && (0 == memcmp(pcIn + uLen - 2u, "*/", 2u)))
    {
      uLen -= 2u;
    }
    else
    {
      break;
    }
    dao__cpl_trim_span(pcIn, uLen, &pcIn, &uLen);
  }
  *ppcOut = pcIn;
  *puOutLen = uLen;
  return;
}

static void dao__cpl_parse_target_list(dm_io dao__if_block_st *pstBlk, dm_in const char *pcSrcFile,
                                       dm_in const char *pcInner)
{
  const char *pcCur = (NULL != pcInner) ? pcInner : "";

  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    const char *pcClean = NULL;
    size_t uCl = 0u;
    size_t uSegStart = 0u;
    size_t uI = 0u;
    char cQuote = '\0';

    while ((uLl > 0u) && ('\r' == pcCur[uLl - 1u]))
    {
      uLl--;
    }
    dao__cpl_strip_comment_decor(pcCur, uLl, &pcClean, &uCl);
    for (uI = 0u; uI <= uCl; uI++)
    {
      char cCh = (uI < uCl) ? pcClean[uI] : ',';
      if (('\0' == cQuote) && (('"' == cCh) || ('\'' == cCh)))
      {
        cQuote = cCh;
      }
      else if (('\0' != cQuote) && (cQuote == cCh))
      {
        cQuote = '\0';
      }
      else if ((('\0' == cQuote) && (',' == cCh)) || (uI == uCl))
      {
        if (uI > uSegStart)
        {
          dao__if_block_add_target(pstBlk, pcSrcFile, pcClean + uSegStart, uI - uSegStart);
        }
        uSegStart = uI + 1u;
      }
    }

    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  return;
}

static void dao__if_doc_push_block(dm_io dao__if_doc_st *pstDoc, dm_io dao__if_block_st *pstBlk)
{
  if (pstDoc->uBlocksLen == pstDoc->uBlocksCap)
  {
    size_t uNewCap = (0u != pstDoc->uBlocksCap) ? (pstDoc->uBlocksCap * 2u) : 8u;
    dao__if_block_st *pstNew = (dao__if_block_st *)dao_mem_realloc(
        pstDoc->pstBlocks, uNewCap * sizeof(dao__if_block_st), DAO_MEM_TAG_UTIL);
    if (NULL == pstNew)
    {
      dao__if_block_free(pstBlk);
      return;
    }
    pstDoc->pstBlocks = pstNew;
    pstDoc->uBlocksCap = uNewCap;
  }
  pstDoc->pstBlocks[pstDoc->uBlocksLen++] = *pstBlk;
  memset(pstBlk, 0, sizeof(*pstBlk));
  return;
}

static void dao__cpl_parse_ifchange_text(dm_in const char *pcRelFile, dm_in const char *pcText,
                                         dm_io dao__if_doc_st *pstDoc)
{
  const char *pcCur = pcText;
  size_t uLineno = 0u;
  bool_t bInBlock = DM_FALSE;
  size_t uIfLine = 0u;
  dao_sb_st stIfName;
  bool_t bCollectingThen = DM_FALSE;
  dao_sb_st stThenBuf;

  dao_sb_init(&stIfName);
  dao_sb_init(&stThenBuf);

  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    size_t uRawLen = uLl;

    uLineno++;
    while ((uRawLen > 0u) && ('\r' == pcCur[uRawLen - 1u]))
    {
      uRawLen--;
    }

    if (DM_TRUE == bCollectingThen)
    {
      const char *pcClose = (const char *)memchr(pcCur, ')', uRawLen);
      if ((NULL != pcClose) &&
          (DM_TRUE == dao__cpl_trail_is_comment_end(pcClose + 1u, pcCur + uRawLen)))
      {
        dao__if_block_st stBlk;
        (void)dao_sb_append_ch(&stThenBuf, '\n');
        (void)dao_sb_append_n(&stThenBuf, pcCur, (size_t)(pcClose - pcCur));
        memset(&stBlk, 0, sizeof(stBlk));
        stBlk.pcName =
            dao_strdup_tag((NULL != stIfName.pcData) ? stIfName.pcData : "", DAO_MEM_TAG_UTIL);
        stBlk.uStartLine = uIfLine;
        stBlk.uEndLine = uLineno;
        dao__cpl_parse_target_list(&stBlk, pcRelFile, stThenBuf.pcData);
        if (stBlk.uTargetsLen > 0u)
        {
          dao__if_doc_push_block(pstDoc, &stBlk);
        }
        else
        {
          dao__if_block_free(&stBlk);
        }
        bCollectingThen = DM_FALSE;
        bInBlock = DM_FALSE;
        dao_sb_clear(&stThenBuf);
        dao_sb_clear(&stIfName);
      }
      else
      {
        (void)dao_sb_append_ch(&stThenBuf, '\n');
        (void)dao_sb_append_n(&stThenBuf, pcCur, uRawLen);
      }
    }
    else
    {
      const char *pcDir = NULL;
      size_t uDirLen = 0u;
      const char *pcLineEnd = pcCur + uRawLen;

      dao__cpl_directive_head(pcCur, uRawLen, &pcDir, &uDirLen);
      if ((uDirLen >= 13u) && (0 == memcmp(pcDir, "LINT.IfChange", 13u)))
      {
        const char *pcAfter = pcDir + 13u;
        bool_t bValidIf = DM_FALSE;
        dao_sb_st stCandName;

        dao_sb_init(&stCandName);
        while ((pcAfter < pcLineEnd) && ((' ' == *pcAfter) || ('\t' == *pcAfter)))
        {
          pcAfter++;
        }
        if ((pcAfter < pcLineEnd) && ('(' == *pcAfter))
        {
          const char *pcClose =
              (const char *)memchr(pcAfter + 1u, ')', (size_t)(pcLineEnd - (pcAfter + 1u)));
          if ((NULL != pcClose) &&
              (DM_TRUE == dao__cpl_trail_is_comment_end(pcClose + 1u, pcLineEnd)))
          {
            const char *pcNm = NULL;
            size_t uNmLen = 0u;
            dao__cpl_strip_quotes(pcAfter + 1u, (size_t)(pcClose - (pcAfter + 1u)), &pcNm, &uNmLen);
            if (DM_TRUE == dao__cpl_valid_block_name(pcNm, uNmLen))
            {
              (void)dao_sb_append_n(&stCandName, pcNm, uNmLen);
              bValidIf = DM_TRUE;
            }
          }
        }
        else if (DM_TRUE == dao__cpl_trail_is_comment_end(pcAfter, pcLineEnd))
        {
          bValidIf = DM_TRUE;
        }

        if (DM_TRUE == bValidIf)
        {
          dao_sb_clear(&stIfName);
          if (stCandName.uLen > 0u)
          {
            (void)dao_sb_append_n(&stIfName, stCandName.pcData, stCandName.uLen);
          }
          bInBlock = DM_TRUE;
          uIfLine = uLineno;
        }
        dao_sb_free(&stCandName);
      }
      else if ((DM_TRUE == bInBlock) && (uDirLen >= 15u) &&
               (0 == memcmp(pcDir, "LINT.ThenChange", 15u)))
      {
        const char *pcAfter = pcDir + 15u;
        while ((pcAfter < pcLineEnd) && ((' ' == *pcAfter) || ('\t' == *pcAfter)))
        {
          pcAfter++;
        }
        if ((pcAfter < pcLineEnd) && ('(' == *pcAfter))
        {
          const char *pcArgStart = pcAfter + 1u;
          const char *pcClose =
              (const char *)memchr(pcArgStart, ')', (size_t)(pcLineEnd - pcArgStart));
          if (NULL != pcClose)
          {
            if (DM_TRUE == dao__cpl_trail_is_comment_end(pcClose + 1u, pcLineEnd))
            {
              dao__if_block_st stBlk;
              dao_sb_clear(&stThenBuf);
              (void)dao_sb_append_n(&stThenBuf, pcArgStart, (size_t)(pcClose - pcArgStart));
              memset(&stBlk, 0, sizeof(stBlk));
              stBlk.pcName =
                  dao_strdup_tag((NULL != stIfName.pcData) ? stIfName.pcData : "", DAO_MEM_TAG_UTIL);
              stBlk.uStartLine = uIfLine;
              stBlk.uEndLine = uLineno;
              dao__cpl_parse_target_list(&stBlk, pcRelFile, stThenBuf.pcData);
              if (stBlk.uTargetsLen > 0u)
              {
                dao__if_doc_push_block(pstDoc, &stBlk);
              }
              else
              {
                dao__if_block_free(&stBlk);
              }
              bInBlock = DM_FALSE;
              dao_sb_clear(&stThenBuf);
              dao_sb_clear(&stIfName);
            }
          }
          else
          {
            dao_sb_clear(&stThenBuf);
            (void)dao_sb_append_n(&stThenBuf, pcArgStart, (size_t)(pcLineEnd - pcArgStart));
            bCollectingThen = DM_TRUE;
          }
        }
      }
    }

    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }

  dao_sb_free(&stThenBuf);
  dao_sb_free(&stIfName);
  return;
}

#define DAO__IF_IDX_NONE ((size_t)-1)

static size_t dao__if_cache_get_idx(dm_in const char *pcRepo, dm_io dao__if_cache_st *pstCache,
                                    dm_in const char *pcRelFile)
{
  size_t uIdx = 0u;
  size_t uDocIdx = 0u;
  dao__if_doc_st *pstDoc = NULL;
  dao_sb_st stFull;
  char *pcBuf = NULL;
  size_t uLen = 0u;

  for (uIdx = 0u; uIdx < pstCache->uLen; uIdx++)
  {
    if (0 == strcmp(pstCache->pstDocs[uIdx].pcFile, pcRelFile))
    {
      return uIdx;
    }
  }
  if (pstCache->uLen == pstCache->uCap)
  {
    size_t uNewCap = (0u != pstCache->uCap) ? (pstCache->uCap * 2u) : 16u;
    dao__if_doc_st *pstNew = (dao__if_doc_st *)dao_mem_realloc(
        pstCache->pstDocs, uNewCap * sizeof(dao__if_doc_st), DAO_MEM_TAG_UTIL);
    if (NULL == pstNew)
    {
      return DAO__IF_IDX_NONE;
    }
    pstCache->pstDocs = pstNew;
    pstCache->uCap = uNewCap;
  }
  uDocIdx = pstCache->uLen++;
  pstDoc = &pstCache->pstDocs[uDocIdx];
  memset(pstDoc, 0, sizeof(*pstDoc));
  pstDoc->pcFile = dao_strdup_tag(pcRelFile, DAO_MEM_TAG_UTIL);

  dao_sb_init(&stFull);
  (void)dao_plat_path_join(&stFull, pcRepo, pcRelFile);
  if ((DM_TRUE == dao_plat_path_is_file(stFull.pcData)) &&
      (DM_OK == dm_fs_read_file(stFull.pcData, 0u, &pcBuf, &uLen)))
  {
    if (NULL == memchr(pcBuf, '\0', uLen))
    {
      const char *pcText = pcBuf;
      if ((uLen >= 3u) && (0xEFu == (unsigned char)pcText[0]) &&
          (0xBBu == (unsigned char)pcText[1]) && (0xBFu == (unsigned char)pcText[2]))
      {
        pcText += 3u;
      }
      pstDoc->bReadable = DM_TRUE;
      dao__cpl_parse_ifchange_text(pcRelFile, pcText, pstDoc);
    }
    dm_free(pcBuf);
  }
  dao_sb_free(&stFull);
  return uDocIdx;
}

static void dao__cpl_check_ifchange(dm_in const char *pcRepo,
                                    dm_in const dao__cfile_list_st *pstChanged,
                                    dm_io dao__if_cache_st *pstCache,
                                    dm_io dao_couple_report_st *pstRep)
{
  size_t uF = 0u;
  dao_sb_st stMsg;

  dao_sb_init(&stMsg);
  for (uF = 0u; uF < pstChanged->uLen; uF++)
  {
    const dao__cfile_st *pstSrc = &pstChanged->pstItems[uF];
    size_t uSrcDocIdx = DAO__IF_IDX_NONE;
    size_t uBlocksLen = 0u;
    size_t uB = 0u;

    if ((DM_TRUE == pstSrc->bDeleted) || (0u == pstSrc->uRangesLen))
    {
      continue;
    }
    uSrcDocIdx = dao__if_cache_get_idx(pcRepo, pstCache, pstSrc->pcPath);
    if ((DAO__IF_IDX_NONE == uSrcDocIdx) || (DM_FALSE == pstCache->pstDocs[uSrcDocIdx].bReadable))
    {
      continue;
    }
    uBlocksLen = pstCache->pstDocs[uSrcDocIdx].uBlocksLen;

    /* 严禁跨内层 dao__if_cache_get_idx 持有指向 pstCache->pstDocs 的元素指针（防 realloc UAF） */
    for (uB = 0u; uB < uBlocksLen; uB++)
    {
      size_t uStartLine = pstCache->pstDocs[uSrcDocIdx].pstBlocks[uB].uStartLine;
      size_t uEndLine = pstCache->pstDocs[uSrcDocIdx].pstBlocks[uB].uEndLine;
      size_t uTargetsLen = pstCache->pstDocs[uSrcDocIdx].pstBlocks[uB].uTargetsLen;
      size_t uT = 0u;

      /* 精确触发：仅当源文件的变更行号区间与 [uStartLine, uEndLine] 有交集时才触发 */
      if (DM_FALSE == dao__cfile_overlaps(pstSrc, uStartLine, uEndLine))
      {
        continue;
      }
      pstRep->uCheckedRules++;

      for (uT = 0u; uT < uTargetsLen; uT++)
      {
        const dao__if_block_st *pstBlk = &pstCache->pstDocs[uSrcDocIdx].pstBlocks[uB];
        const dao__if_target_st *pstTgt = &pstBlk->pstTargets[uT];
        const dao__cfile_st *pstTgtChg = dao__cfile_find(pstChanged, pstTgt->pcFile);

        if (NULL == pstTgtChg)
        {
          dao__cpl_finding_arg_st stArg;
          dao_sb_clear(&stMsg);
          if ('\0' != pstTgt->pcBlock[0])
          {
            (void)dao_sb_appendf(
                &stMsg,
                "\xe6\x94\xb9\xe5\x8a\xa8\xe4\xba\x86 %s:%zu\xef\xbc\x8c\xe4\xbd\x86\xe6\x9c\xaa"
                "\xe5\x90\x8c\xe6\xad\xa5\xe4\xbf\xae\xe6\x94\xb9\xe5\x85\xb3\xe8\x81\x94\xe7\x9b"
                "\xae\xe6\xa0\x87 %s:%s",
                pstSrc->pcPath, uStartLine, pstTgt->pcFile, pstTgt->pcBlock);
          }
          else
          {
            (void)dao_sb_appendf(
                &stMsg,
                "\xe6\x94\xb9\xe5\x8a\xa8\xe4\xba\x86 %s:%zu\xef\xbc\x8c\xe4\xbd\x86\xe6\x9c\xaa"
                "\xe5\x90\x8c\xe6\xad\xa5\xe4\xbf\xae\xe6\x94\xb9\xe5\x85\xb3\xe8\x81\x94\xe6\x96"
                "\x87\xe4\xbb\xb6 %s",
                pstSrc->pcPath, uStartLine, pstTgt->pcFile);
          }
          stArg.pcKind = "ifchange";
          stArg.pcSourceFile = pstSrc->pcPath;
          stArg.pcBlock = pstBlk->pcName;
          stArg.pcTargetFile = pstTgt->pcFile;
          stArg.pcTargetBlock = pstTgt->pcBlock;
          stArg.uLine = uStartLine;
          stArg.pcMessage = stMsg.pcData;
          dao__cpl_add_finding(pstRep, &stArg);
          continue;
        }

        if ('\0' != pstTgt->pcBlock[0])
        {
          bool_t bFoundBlock = DM_FALSE;
          bool_t bBlockHit = DM_FALSE;

          if (DM_FALSE == pstTgtChg->bDeleted)
          {
            size_t uTdocIdx = dao__if_cache_get_idx(pcRepo, pstCache, pstTgt->pcFile);
            /* realloc 后立即通过下标重新寻址 pstBlk 与 pstTgt */
            pstBlk = &pstCache->pstDocs[uSrcDocIdx].pstBlocks[uB];
            pstTgt = &pstBlk->pstTargets[uT];
            if ((DAO__IF_IDX_NONE != uTdocIdx) && (DM_TRUE == pstCache->pstDocs[uTdocIdx].bReadable))
            {
              const dao__if_doc_st *pstTdoc = &pstCache->pstDocs[uTdocIdx];
              size_t uTb = 0u;
              for (uTb = 0u; uTb < pstTdoc->uBlocksLen; uTb++)
              {
                const dao__if_block_st *pstTb = &pstTdoc->pstBlocks[uTb];
                if (0 == strcmp(pstTb->pcName, pstTgt->pcBlock))
                {
                  bFoundBlock = DM_TRUE;
                  if (DM_TRUE == dao__cfile_overlaps(pstTgtChg, pstTb->uStartLine, pstTb->uEndLine))
                  {
                    bBlockHit = DM_TRUE;
                    break;
                  }
                }
              }
            }
          }

          if (DM_FALSE == bBlockHit)
          {
            dao__cpl_finding_arg_st stArg;
            pstBlk = &pstCache->pstDocs[uSrcDocIdx].pstBlocks[uB];
            pstTgt = &pstBlk->pstTargets[uT];
            dao_sb_clear(&stMsg);
            if (DM_TRUE == bFoundBlock)
            {
              (void)dao_sb_appendf(
                  &stMsg,
                  "\xe6\x94\xb9\xe5\x8a\xa8\xe4\xba\x86 %s:%zu\xef\xbc\x8c%s \xe8\x99\xbd\xe6\x9c"
                  "\x89\xe5\x8f\x98\xe6\x9b\xb4\xe4\xbd\x86\xe6\x9c\xaa\xe8\xa7\xa6\xe5\x8f\x8a"
                  "\xe5\xaf\xb9\xe5\xba\x94\xe5\x85\xb3\xe8\x81\x94\xe5\x9d\x97 '%s'",
                  pstSrc->pcPath, uStartLine, pstTgt->pcFile, pstTgt->pcBlock);
            }
            else
            {
              (void)dao_sb_appendf(
                  &stMsg,
                  "\xe6\x94\xb9\xe5\x8a\xa8\xe4\xba\x86 %s:%zu\xef\xbc\x8c\xe7\x9b\xae\xe6\xa0\x87"
                  "\xe6\x96\x87\xe4\xbb\xb6 %s \xe4\xb8\xad\xe6\x9c\xaa\xe6\x89\xbe\xe5\x88\xb0"
                  "\xe5\xaf\xb9\xe5\xba\x94\xe5\x9d\x97 LINT.IfChange(%s)",
                  pstSrc->pcPath, uStartLine, pstTgt->pcFile, pstTgt->pcBlock);
            }
            stArg.pcKind = "ifchange";
            stArg.pcSourceFile = pstSrc->pcPath;
            stArg.pcBlock = pstBlk->pcName;
            stArg.pcTargetFile = pstTgt->pcFile;
            stArg.pcTargetBlock = pstTgt->pcBlock;
            stArg.uLine = uStartLine;
            stArg.pcMessage = stMsg.pcData;
            dao__cpl_add_finding(pstRep, &stArg);
          }
        }
      }
    }
  }
  dao_sb_free(&stMsg);
  return;
}

/* ==========================================================================
 * 机制 ②：文件级挂钩表 coupled.toml（支持 [[couple]] 与 [couple.<id>]）
 * ========================================================================== */

static void dao__cpl_extract_path_arr(dm_in const dao_json_st *pstArr, dm_out dao_sv_st *pstOut)
{
  dao_sb_st stNorm;
  size_t uIdx = 0u;

  dao_sv_init(pstOut);
  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    return;
  }
  dao_sb_init(&stNorm);
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) && (NULL != pstIt->u.pcStr) &&
        ('\0' != pstIt->u.pcStr[0]))
    {
      dao__cpl_norm_rel_path(pstIt->u.pcStr, NULL, &stNorm);
      if ((stNorm.uLen > 0u) && (DM_FALSE == dao_sv_contains(pstOut, stNorm.pcData)))
      {
        (void)dao_sv_push(pstOut, stNorm.pcData);
      }
    }
  }
  dao_sb_free(&stNorm);
  return;
}

static bool_t dao__cpl_repo_file_exists(dm_in const char *pcRepo, dm_in const char *pcRel)
{
  dao_sb_st stFull;
  bool_t bOk = DM_FALSE;

  dao_sb_init(&stFull);
  (void)dao_plat_path_join(&stFull, pcRepo, pcRel);
  bOk = dao_plat_path_is_file(stFull.pcData);
  dao_sb_free(&stFull);
  return bOk;
}

static void dao__cpl_eval_group(dm_in const char *pcRepo, dm_in const char *pcFallbackName,
                                dm_in const dao_json_st *pstGrp,
                                dm_in const dao__cfile_list_st *pstChanged,
                                dm_io dao_couple_report_st *pstRep)
{
  const dao_json_st *pstName = NULL;
  const char *pcName = NULL;
  dao_sv_st stFiles;
  dao_sv_st stTrig;
  dao_sv_st stTgts;
  dao_sb_st stMsg;
  size_t uIdx = 0u;

  if ((NULL == pstGrp) || (DAO_JSON_OBJ != pstGrp->eType))
  {
    return;
  }
  pstName = dao_json_obj_get(pstGrp, "name");
  if ((NULL != pstName) && (DAO_JSON_STR == pstName->eType) && (NULL != pstName->u.pcStr) &&
      ('\0' != pstName->u.pcStr[0]))
  {
    pcName = pstName->u.pcStr;
  }
  else if ((NULL != pcFallbackName) && ('\0' != pcFallbackName[0]))
  {
    pcName = pcFallbackName;
  }
  else
  {
    pcName = "unnamed";
  }

  dao_sb_init(&stMsg);

  /* 双向组：files = ["a", "b", "c"] */
  dao__cpl_extract_path_arr(dao_json_obj_get(pstGrp, "files"), &stFiles);
  if (stFiles.uLen >= 2u)
  {
    const char *pcHitSrc = NULL;
    for (uIdx = 0u; uIdx < stFiles.uLen; uIdx++)
    {
      if (NULL != dao__cfile_find(pstChanged, stFiles.ppcItems[uIdx]))
      {
        pcHitSrc = stFiles.ppcItems[uIdx];
        break;
      }
    }
    if (NULL != pcHitSrc)
    {
      pstRep->uCheckedRules++;
      for (uIdx = 0u; uIdx < stFiles.uLen; uIdx++)
      {
        const char *pcPeer = stFiles.ppcItems[uIdx];
        if ((NULL == dao__cfile_find(pstChanged, pcPeer)) &&
            (DM_TRUE == dao__cpl_repo_file_exists(pcRepo, pcPeer)))
        {
          dao__cpl_finding_arg_st stArg;
          dao_sb_clear(&stMsg);
          (void)dao_sb_appendf(
              &stMsg,
              "\xe5\x8f\x8c\xe5\x90\x91\xe5\x85\xb3\xe8\x81\x94\xe7\xbb\x84 [%s]\xef\xbc\x9a\xe6"
              "\x94\xb9\xe5\x8a\xa8\xe4\xba\x86 %s\xef\xbc\x8c\xe4\xbd\x86\xe5\x90\x8c\xe7\xbb\x84"
              "\xe6\x96\x87\xe4\xbb\xb6 %s \xe6\x9c\xaa\xe5\x90\x8c\xe6\xad\xa5\xe4\xbf\xae\xe6"
              "\x94\xb9",
              pcName, pcHitSrc, pcPeer);
          stArg.pcKind = "coupled_bidir";
          stArg.pcSourceFile = pcHitSrc;
          stArg.pcBlock = pcName;
          stArg.pcTargetFile = pcPeer;
          stArg.pcTargetBlock = "";
          stArg.uLine = 0u;
          stArg.pcMessage = stMsg.pcData;
          dao__cpl_add_finding(pstRep, &stArg);
        }
      }
    }
  }
  dao_sv_free(&stFiles);

  /* 单向组：trigger = ["a"] + targets = ["b", "c"] */
  dao__cpl_extract_path_arr(dao_json_obj_get(pstGrp, "trigger"), &stTrig);
  dao__cpl_extract_path_arr(dao_json_obj_get(pstGrp, "targets"), &stTgts);
  if ((stTrig.uLen > 0u) && (stTgts.uLen > 0u))
  {
    const char *pcHitSrc = NULL;
    for (uIdx = 0u; uIdx < stTrig.uLen; uIdx++)
    {
      if (NULL != dao__cfile_find(pstChanged, stTrig.ppcItems[uIdx]))
      {
        pcHitSrc = stTrig.ppcItems[uIdx];
        break;
      }
    }
    if (NULL != pcHitSrc)
    {
      pstRep->uCheckedRules++;
      for (uIdx = 0u; uIdx < stTgts.uLen; uIdx++)
      {
        const char *pcPeer = stTgts.ppcItems[uIdx];
        if ((NULL == dao__cfile_find(pstChanged, pcPeer)) &&
            (DM_TRUE == dao__cpl_repo_file_exists(pcRepo, pcPeer)))
        {
          dao__cpl_finding_arg_st stArg;
          dao_sb_clear(&stMsg);
          (void)dao_sb_appendf(
              &stMsg,
              "\xe5\x8d\x95\xe5\x90\x91\xe5\x85\xb3\xe8\x81\x94\xe7\xbb\x84 [%s]\xef\xbc\x9a\xe6"
              "\x94\xb9\xe5\x8a\xa8\xe4\xba\x86\xe8\xa7\xa6\xe5\x8f\x91\xe6\x96\x87\xe4\xbb\xb6 "
              "%s\xef\xbc\x8c\xe4\xbd\x86\xe7\x9b\xae\xe6\xa0\x87\xe6\x96\x87\xe4\xbb\xb6 %s "
              "\xe6\x9c\xaa\xe5\x90\x8c\xe6\xad\xa5\xe4\xbf\xae\xe6\x94\xb9",
              pcName, pcHitSrc, pcPeer);
          stArg.pcKind = "coupled_unidir";
          stArg.pcSourceFile = pcHitSrc;
          stArg.pcBlock = pcName;
          stArg.pcTargetFile = pcPeer;
          stArg.pcTargetBlock = "";
          stArg.uLine = 0u;
          stArg.pcMessage = stMsg.pcData;
          dao__cpl_add_finding(pstRep, &stArg);
        }
      }
    }
  }
  dao_sv_free(&stTgts);
  dao_sv_free(&stTrig);
  dao_sb_free(&stMsg);
  return;
}

static dao_err_code_et dao__cpl_eval_toml_file(dm_in const char *pcRepo,
                                               dm_in const char *pcTomlPath,
                                               dm_in const dao__cfile_list_st *pstChanged,
                                               dm_io dao_couple_report_st *pstRep,
                                               dm_out dao_error_st *pstErr)
{
  char *pcBuf = NULL;
  size_t uLen = 0u;
  dao_json_st *pstDoc = NULL;
  const dao_json_st *pstCouple = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  if (DM_OK != dm_fs_read_file(pcTomlPath, 0u, &pcBuf, &uLen))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to read coupled config: %s", pcTomlPath);
  }
  eRc = dao_toml_parse(pcBuf, &pstDoc, pstErr);
  dm_free(pcBuf);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }

  pstCouple = dao_json_obj_get(pstDoc, "couple");
  if (NULL != pstCouple)
  {
    if (DAO_JSON_ARR == pstCouple->eType)
    {
      for (uIdx = 0u; uIdx < pstCouple->u.stArr.uLen; uIdx++)
      {
        dao__cpl_eval_group(pcRepo, NULL, pstCouple->u.stArr.ppstItems[uIdx], pstChanged, pstRep);
      }
    }
    else if (DAO_JSON_OBJ == pstCouple->eType)
    {
      for (uIdx = 0u; uIdx < pstCouple->u.stObj.uLen; uIdx++)
      {
        dao__cpl_eval_group(pcRepo, pstCouple->u.stObj.pstItems[uIdx].pcKey,
                            pstCouple->u.stObj.pstItems[uIdx].pstVal, pstChanged, pstRep);
      }
    }
  }
  dao_json_free(pstDoc);
  return DAO_ERR_OK;
}

static dao_err_code_et dao__cpl_check_configs(dm_in const char *pcRepo,
                                              dm_in const dao_couple_opt_st *pstOpt,
                                              dm_in const dao__cfile_list_st *pstChanged,
                                              dm_io dao_couple_report_st *pstRep,
                                              dm_out dao_error_st *pstErr)
{
  dao_sb_st stPath;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stPath);
  if ((NULL != pstOpt->pcConfig) && ('\0' != pstOpt->pcConfig[0]))
  {
    if (DM_TRUE == dao_plat_path_is_file(pstOpt->pcConfig))
    {
      eRc = dao__cpl_eval_toml_file(pcRepo, pstOpt->pcConfig, pstChanged, pstRep, pstErr);
    }
    else
    {
      (void)dao_plat_path_join(&stPath, pcRepo, pstOpt->pcConfig);
      if (DM_TRUE == dao_plat_path_is_file(stPath.pcData))
      {
        eRc = dao__cpl_eval_toml_file(pcRepo, stPath.pcData, pstChanged, pstRep, pstErr);
      }
      else
      {
        eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "coupled config not found: %s",
                          pstOpt->pcConfig);
      }
    }
    dao_sb_free(&stPath);
    return eRc;
  }

  /* 默认依次探测 <repo>/ti/coupled.toml 与 <repo>/.dao/coupled.toml */
  (void)dao_plat_path_join(&stPath, pcRepo, "ti/coupled.toml");
  if (DM_TRUE == dao_plat_path_is_file(stPath.pcData))
  {
    eRc = dao__cpl_eval_toml_file(pcRepo, stPath.pcData, pstChanged, pstRep, pstErr);
  }
  if (DAO_ERR_OK == eRc)
  {
    (void)dao_plat_path_join(&stPath, pcRepo, ".dao/coupled.toml");
    if (DM_TRUE == dao_plat_path_is_file(stPath.pcData))
    {
      eRc = dao__cpl_eval_toml_file(pcRepo, stPath.pcData, pstChanged, pstRep, pstErr);
    }
  }
  dao_sb_free(&stPath);
  return eRc;
}

/* ==========================================================================
 * 公开入口：dao_couple_check
 * ========================================================================== */

dao_err_code_et dao_couple_check(dm_in const dao_couple_opt_st *pstOpt,
                                 dm_out dao_couple_report_st *pstOut,
                                 dm_out dao_error_st *pstErr)
{
  dao_couple_opt_st stDefOpt;
  const dao_couple_opt_st *pstUse = pstOpt;
  dao_sb_st stRepo;
  dao_sb_st stRawDiff;
  dao__cfile_list_st stChanged;
  dao__if_cache_st stCache;
  bool_t bUsedStaged = DM_FALSE;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstOut)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "output report pointer is NULL");
  }
  memset(pstOut, 0, sizeof(*pstOut));
  if (NULL == pstUse)
  {
    memset(&stDefOpt, 0, sizeof(stDefOpt));
    pstUse = &stDefOpt;
  }

  dao_sb_init(&stRepo);
  dao_sb_init(&stRawDiff);
  memset(&stChanged, 0, sizeof(stChanged));
  memset(&stCache, 0, sizeof(stCache));

  eRc = dao__cpl_resolve_git_root(pstUse->pcRepo, &stRepo, pstErr);
  if (DAO_ERR_OK == eRc)
  {
    pstOut->pcRepo = dao_strdup_tag(stRepo.pcData, DAO_MEM_TAG_UTIL);
    eRc = dao__cpl_collect_diff(stRepo.pcData, pstUse, &stChanged,
                                (DM_TRUE == pstUse->bDiffFidelity) ? &stRawDiff : NULL,
                                &bUsedStaged, pstErr);
  }
  if (DAO_ERR_OK == eRc)
  {
    pstOut->uChangedFiles = stChanged.uLen;
    if (stChanged.uLen > 0u)
    {
      dao__cpl_check_ifchange(stRepo.pcData, &stChanged, &stCache, pstOut);
    }
    eRc = dao__cpl_check_configs(stRepo.pcData, pstUse, &stChanged, pstOut, pstErr);
  }
  if ((DAO_ERR_OK == eRc) && (DM_TRUE == pstUse->bDiffFidelity) && (NULL != stRawDiff.pcData) &&
      (stRawDiff.uLen > 0u))
  {
    dao_diff_fidelity_scan(stRepo.pcData, pstUse, bUsedStaged, stRawDiff.pcData, stRawDiff.uLen,
                           pstOut);
  }

  dao__if_cache_free(&stCache);
  dao__cfile_list_free(&stChanged);
  dao_sb_free(&stRawDiff);
  dao_sb_free(&stRepo);
  if (DAO_ERR_OK != eRc)
  {
    dao_couple_report_free(pstOut);
  }
  return eRc;
}
