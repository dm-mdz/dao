/**
 ******************************************************************************
 * @file    code_prose_audit.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 9：纯 C11 dao 卡片体积、行数、重复段落风险与用量命中机械盘点。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isdigit / isspace / tolower */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* qsort */
#include <string.h> /* memcmp / memset / strchr / strcmp / strlen / strncmp / strrchr */

#define DC__PA_MAX_CARD_BYTES ((size_t)4u * 1024u * 1024u)
#define DC__PA_MAX_REC_BYTES ((size_t)64u * 1024u * 1024u)
#define DC__PA_MIN_PARA_BYTES 40u
#define DC__PA_PREVIEW_BYTES 72u

typedef struct
{
  char *pcId;
  const char *pcDomain;
  const char *pcLayer;
  char *pcRelPath;
  uint64 u64Bytes;
  uint64 u64Lines;
  uint64 u64SelectedHits;
  uint64 u64ViewedHits;
  uint64 u64DupParas;
  bool_t bLarge;
  bool_t bZeroHit;
  bool_t bDupRisk;
  bool_t bCandidate;
} dc__pa_card_st;

typedef struct
{
  uint64 u64Hash;
  uint32 u32FirstCard;
  uint32 u32Count;
  char *pcPreview;
  uint32 *pu32Cards;
  size_t uCardsLen;
  size_t uCardsCap;
} dc__pa_para_st;

typedef struct
{
  dc__pa_card_st *pstCards;
  size_t uCardsLen;
  size_t uCardsCap;
  dc__pa_para_st *pstParas;
  size_t uParasLen;
  size_t uParasCap;
  dc_idx_st stParaIdx;
  dc_err_code_et eFatal;
} dc__pa_ctx_st;

typedef struct
{
  dc__pa_ctx_st *pstCtx;
  const char *pcRoot;
  const char *pcDir;
  const char *pcDomain;
  const char *pcLayer;
} dc__pa_walk_st;

typedef struct
{
  const char *pcDir;
  dc_sv_st *pstFiles;
  dc_err_code_et eRc;
} dc__pa_rec_walk_st;

/* ==========================================================================
 * 1. 字符串、哈希与 Markdown 卡片 frontmatter 解析辅助
 * ========================================================================== */

static bool_t dc__pa_ends_with_ci(dm_in const char *pcStr, dm_in const char *pcSuf)
{
  size_t uLen = strlen(pcStr);
  size_t uSuf = strlen(pcSuf);
  size_t uI = 0u;

  if (uLen < uSuf)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uSuf; uI++)
  {
    if (tolower((unsigned char)pcStr[uLen - uSuf + uI]) != tolower((unsigned char)pcSuf[uI]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static uint64 dc__pa_fnv1a(dm_in const char *pcData, dm_in size_t uLen)
{
  uint64 u64H = 14695981039346656037ULL;
  size_t uI = 0u;

  for (uI = 0u; uI < uLen; uI++)
  {
    u64H ^= (uint64)(unsigned char)pcData[uI];
    u64H *= 1099511628211ULL;
  }
  return u64H;
}

static uint64 dc__pa_count_lines(dm_in const char *pcBuf, dm_in size_t uLen)
{
  size_t uI = 0u;
  uint64 u64Lines = 0u;

  if (0u == uLen)
  {
    return 0u;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    if ('\n' == pcBuf[uI])
    {
      u64Lines++;
    }
  }
  if ('\n' != pcBuf[uLen - 1u])
  {
    u64Lines++;
  }
  return u64Lines;
}

static bool_t dc__pa_parse_frontmatter(dm_in const char *pcBuf, dm_in size_t uLen,
                                       dm_out char **ppcIdOut, dm_out size_t *puBodyOffOut)
{
  size_t uPos = 0u;
  bool_t bFoundClose = DM_FALSE;
  char *pcFoundId = NULL;

  *ppcIdOut = NULL;
  *puBodyOffOut = 0u;
  if ((uLen < 4u) || (0 != memcmp(pcBuf, "---", 3u)))
  {
    return DM_FALSE;
  }
  uPos = 3u;
  if ((uPos < uLen) && ('\r' == pcBuf[uPos]))
  {
    uPos++;
  }
  if ((uPos >= uLen) || ('\n' != pcBuf[uPos]))
  {
    return DM_FALSE;
  }
  uPos++;

  while (uPos < uLen)
  {
    size_t uEnd = uPos;
    size_t uNext = 0u;
    size_t uLineLen = 0u;
    const char *pcLine = pcBuf + uPos;

    while ((uEnd < uLen) && ('\n' != pcBuf[uEnd]))
    {
      uEnd++;
    }
    uNext = (uEnd < uLen) ? (uEnd + 1u) : uLen;
    if ((uEnd > uPos) && ('\r' == pcBuf[uEnd - 1u]))
    {
      uEnd--;
    }
    uLineLen = uEnd - uPos;
    if ((3u == uLineLen) && (0 == memcmp(pcLine, "---", 3u)))
    {
      bFoundClose = DM_TRUE;
      *puBodyOffOut = uNext;
      break;
    }
    if ((NULL == pcFoundId) && (uLineLen > 3u) && (0 == memcmp(pcLine, "id:", 3u)))
    {
      const char *pcS = pcLine + 3u;
      const char *pcE = pcLine + uLineLen;
      while ((pcS < pcE) && (0 != isspace((unsigned char)*pcS)))
      {
        pcS++;
      }
      while ((pcE > pcS) && (0 != isspace((unsigned char)pcE[-1])))
      {
        pcE--;
      }
      if ((pcE >= (pcS + 2u)) &&
          ((('"' == pcS[0]) && ('"' == pcE[-1])) || (('\'' == pcS[0]) && ('\'' == pcE[-1]))))
      {
        pcS++;
        pcE--;
      }
      if (pcE > pcS)
      {
        pcFoundId = dc_strndup(pcS, (size_t)(pcE - pcS), DC_MEM_TAG_GATE);
      }
    }
    uPos = uNext;
  }

  if ((DM_FALSE == bFoundClose) || (NULL == pcFoundId))
  {
    dc_mem_free(pcFoundId);
    return DM_FALSE;
  }
  *ppcIdOut = pcFoundId;
  return DM_TRUE;
}

/* ==========================================================================
 * 2. 段落规范化与重复段落风险追踪
 * ========================================================================== */

static bool_t dc__pa_is_table_sep(dm_in const char *pcLine, dm_in size_t uLen)
{
  size_t uI = 0u;
  bool_t bHasDash = DM_FALSE;

  for (uI = 0u; uI < uLen; uI++)
  {
    char cCh = pcLine[uI];
    if ('-' == cCh)
    {
      bHasDash = DM_TRUE;
    }
    else if (('|' != cCh) && (':' != cCh) && (' ' != cCh) && ('\t' != cCh))
    {
      return DM_FALSE;
    }
  }
  return bHasDash;
}

static bool_t dc__pa_is_fence(dm_in const char *pcLine, dm_in size_t uLen)
{
  size_t uI = 0u;
  char cCh = '\0';
  size_t uCnt = 0u;

  while ((uI < uLen) && (uI < 3u) && (' ' == pcLine[uI]))
  {
    uI++;
  }
  if (uI >= uLen)
  {
    return DM_FALSE;
  }
  cCh = pcLine[uI];
  if (('`' != cCh) && ('~' != cCh))
  {
    return DM_FALSE;
  }
  while ((uI < uLen) && (pcLine[uI] == cCh))
  {
    uCnt++;
    uI++;
  }
  return (uCnt >= 3u) ? DM_TRUE : DM_FALSE;
}

static void dc__pa_normalize_segment(dm_in const char *pcIn, dm_in size_t uLen,
                                     dm_out dc_sb_st *pstOut)
{
  size_t uI = 0u;
  bool_t bNeedSpace = DM_FALSE;

  dc_sb_clear(pstOut);
  while ((uI < uLen) && (0 != isspace((unsigned char)pcIn[uI])))
  {
    uI++;
  }
  if ((uI < uLen) && (('>' == pcIn[uI]) || ('-' == pcIn[uI]) || ('*' == pcIn[uI])))
  {
    uI++;
    while ((uI < uLen) && (' ' == pcIn[uI]))
    {
      uI++;
    }
  }
  else
  {
    size_t uD = uI;
    while ((uD < uLen) && (0 != isdigit((unsigned char)pcIn[uD])))
    {
      uD++;
    }
    if ((uD > uI) && (uD < uLen) && (('.' == pcIn[uD]) || (')' == pcIn[uD])))
    {
      uI = uD + 1u;
      while ((uI < uLen) && (' ' == pcIn[uI]))
      {
        uI++;
      }
    }
  }

  for (; uI < uLen; uI++)
  {
    char cCh = pcIn[uI];
    if (('*' == cCh) || ('`' == cCh))
    {
      continue;
    }
    if (0 != isspace((unsigned char)cCh))
    {
      if (pstOut->uLen > 0u)
      {
        bNeedSpace = DM_TRUE;
      }
      continue;
    }
    if (DM_TRUE == bNeedSpace)
    {
      (void)dc_sb_append_ch(pstOut, ' ');
      bNeedSpace = DM_FALSE;
    }
    (void)dc_sb_append_ch(pstOut, cCh);
  }
  return;
}

static void dc__pa_record_para(dm_io dc__pa_ctx_st *pstCtx, dm_in uint32 u32CardIdx,
                               dm_in const char *pcNorm, dm_in size_t uLen)
{
  char acKey[24];
  uint64 u64H = 0u;
  uint32 u32Slot = 0u;
  dc__pa_para_st *pstP = NULL;

  if ((DC_ERR_OK != pstCtx->eFatal) || (uLen < DC__PA_MIN_PARA_BYTES))
  {
    return;
  }
  u64H = dc__pa_fnv1a(pcNorm, uLen);
  (void)snprintf(acKey, sizeof(acKey), "%016llx", (unsigned long long)u64H);

  if (DM_FALSE == dc_idx_find(&pstCtx->stParaIdx, acKey, &u32Slot))
  {
    bool_t bInserted = DM_FALSE;
    if (pstCtx->uParasLen >= pstCtx->uParasCap)
    {
      size_t uNewCap = (0u == pstCtx->uParasCap) ? 256u : (pstCtx->uParasCap * 2u);
      dc__pa_para_st *pstNew = (dc__pa_para_st *)dc_mem_realloc(
          pstCtx->pstParas, uNewCap * sizeof(dc__pa_para_st), DC_MEM_TAG_GATE);
      if (NULL == pstNew)
      {
        pstCtx->eFatal = DC_ERR_IO;
        return;
      }
      pstCtx->pstParas = pstNew;
      pstCtx->uParasCap = uNewCap;
    }
    u32Slot = (uint32)pstCtx->uParasLen++;
    pstP = &pstCtx->pstParas[u32Slot];
    memset(pstP, 0, sizeof(*pstP));
    pstP->u64Hash = u64H;
    pstP->u32FirstCard = u32CardIdx;
    pstP->u32Count = 1u;
    pstP->pcPreview = dc_strdup_utf8_trunc(pcNorm, DC__PA_PREVIEW_BYTES, DC_MEM_TAG_GATE);
    pstP->pu32Cards = (uint32 *)dc_mem_calloc(4u, sizeof(uint32), DC_MEM_TAG_GATE);
    if ((NULL == pstP->pcPreview) || (NULL == pstP->pu32Cards))
    {
      pstCtx->eFatal = DC_ERR_IO;
      return;
    }
    pstP->uCardsCap = 4u;
    pstP->pu32Cards[0] = u32CardIdx;
    pstP->uCardsLen = 1u;
    if (DC_ERR_OK != dc_idx_insert(&pstCtx->stParaIdx, acKey, u32Slot, &bInserted))
    {
      pstCtx->eFatal = DC_ERR_IO;
      return;
    }
    return;
  }

  pstP = &pstCtx->pstParas[u32Slot];
  pstP->u32Count++;
  if (pstP->uCardsLen >= pstP->uCardsCap)
  {
    size_t uNewCap = pstP->uCardsCap * 2u;
    uint32 *pu32New =
        (uint32 *)dc_mem_realloc(pstP->pu32Cards, uNewCap * sizeof(uint32), DC_MEM_TAG_GATE);
    if (NULL == pu32New)
    {
      pstCtx->eFatal = DC_ERR_IO;
      return;
    }
    pstP->pu32Cards = pu32New;
    pstP->uCardsCap = uNewCap;
  }
  pstP->pu32Cards[pstP->uCardsLen++] = u32CardIdx;
  return;
}

static void dc__pa_scan_paragraphs(dm_io dc__pa_ctx_st *pstCtx, dm_in uint32 u32CardIdx,
                                   dm_in const char *pcBody, dm_in size_t uBodyLen)
{
  size_t uPos = 0u;
  bool_t bInFence = DM_FALSE;
  dc_sb_st stAccum;
  dc_sb_st stNorm;

  dc_sb_init(&stAccum);
  dc_sb_init(&stNorm);

  while ((DC_ERR_OK == pstCtx->eFatal) && (uPos < uBodyLen))
  {
    size_t uEnd = uPos;
    size_t uNext = 0u;
    const char *pcLine = NULL;
    size_t uLineLen = 0u;
    size_t uTrimS = 0u;
    bool_t bIsBlank = DM_FALSE;
    bool_t bIsHeading = DM_FALSE;
    bool_t bIsBlockItem = DM_FALSE;

    while ((uEnd < uBodyLen) && ('\n' != pcBody[uEnd]))
    {
      uEnd++;
    }
    uNext = (uEnd < uBodyLen) ? (uEnd + 1u) : uBodyLen;
    if ((uEnd > uPos) && ('\r' == pcBody[uEnd - 1u]))
    {
      uEnd--;
    }
    pcLine = pcBody + uPos;
    uLineLen = uEnd - uPos;

    if (DM_TRUE == dc__pa_is_fence(pcLine, uLineLen))
    {
      if (stAccum.uLen > 0u)
      {
        dc__pa_normalize_segment(stAccum.pcData, stAccum.uLen, &stNorm);
        dc__pa_record_para(pstCtx, u32CardIdx, stNorm.pcData, stNorm.uLen);
        dc_sb_clear(&stAccum);
      }
      bInFence = (DM_TRUE == bInFence) ? DM_FALSE : DM_TRUE;
      uPos = uNext;
      continue;
    }
    if (DM_TRUE == bInFence)
    {
      uPos = uNext;
      continue;
    }

    while ((uTrimS < uLineLen) && (0 != isspace((unsigned char)pcLine[uTrimS])))
    {
      uTrimS++;
    }
    bIsBlank = (uTrimS >= uLineLen) ? DM_TRUE : DM_FALSE;
    bIsHeading = ((DM_FALSE == bIsBlank) && ('#' == pcLine[uTrimS])) ? DM_TRUE : DM_FALSE;

    if ((DM_TRUE == bIsBlank) || (DM_TRUE == bIsHeading) ||
        (DM_TRUE == dc__pa_is_table_sep(pcLine, uLineLen)))
    {
      if (stAccum.uLen > 0u)
      {
        dc__pa_normalize_segment(stAccum.pcData, stAccum.uLen, &stNorm);
        dc__pa_record_para(pstCtx, u32CardIdx, stNorm.pcData, stNorm.uLen);
        dc_sb_clear(&stAccum);
      }
      uPos = uNext;
      continue;
    }

    if (('|' == pcLine[uTrimS]) || ('-' == pcLine[uTrimS]) || ('*' == pcLine[uTrimS]) ||
        ('>' == pcLine[uTrimS]) || (0 != isdigit((unsigned char)pcLine[uTrimS])))
    {
      bIsBlockItem = DM_TRUE;
    }

    if (DM_TRUE == bIsBlockItem)
    {
      if (stAccum.uLen > 0u)
      {
        dc__pa_normalize_segment(stAccum.pcData, stAccum.uLen, &stNorm);
        dc__pa_record_para(pstCtx, u32CardIdx, stNorm.pcData, stNorm.uLen);
        dc_sb_clear(&stAccum);
      }
      dc__pa_normalize_segment(pcLine + uTrimS, uLineLen - uTrimS, &stNorm);
      dc__pa_record_para(pstCtx, u32CardIdx, stNorm.pcData, stNorm.uLen);
    }
    else
    {
      if (stAccum.uLen > 0u)
      {
        (void)dc_sb_append_ch(&stAccum, ' ');
      }
      (void)dc_sb_append_n(&stAccum, pcLine + uTrimS, uLineLen - uTrimS);
    }
    uPos = uNext;
  }

  if ((DC_ERR_OK == pstCtx->eFatal) && (stAccum.uLen > 0u))
  {
    dc__pa_normalize_segment(stAccum.pcData, stAccum.uLen, &stNorm);
    dc__pa_record_para(pstCtx, u32CardIdx, stNorm.pcData, stNorm.uLen);
  }
  dc_sb_free(&stNorm);
  dc_sb_free(&stAccum);
  return;
}

/* ==========================================================================
 * 3. 卡片目录递归收集
 * ========================================================================== */

static bool_t dc__pa_skip_dir(dm_in const char *pcName)
{
  static const char *const s_apcSkips[] = {"build",    "node_modules", "dao-c",   "dao-code",
                                           "config",   "tools",        "data",    "lib",
                                           "project",  "skill",        "_backup"};
  size_t uI = 0u;

  if ('.' == pcName[0])
  {
    return DM_TRUE;
  }
  for (uI = 0u; uI < (sizeof(s_apcSkips) / sizeof(s_apcSkips[0])); uI++)
  {
    if (0 == strcmp(pcName, s_apcSkips[uI]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static dc_err_code_et dc__pa_ingest_card(dm_io dc__pa_ctx_st *pstCtx, dm_in const char *pcRoot,
                                         dm_in const char *pcFullPath, dm_in const char *pcDomain,
                                         dm_in const char *pcLayer)
{
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  char *pcId = NULL;
  size_t uBodyOff = 0u;
  size_t uRootLen = strlen(pcRoot);
  const char *pcRel = pcFullPath;
  uint32 u32CardIdx = 0u;
  dc__pa_card_st *pstC = NULL;

  if (DM_OK != dm_fs_read_file(pcFullPath, DC__PA_MAX_CARD_BYTES, &pcRaw, &uRawLen))
  {
    return DC_ERR_IO;
  }
  if (DM_FALSE == dc__pa_parse_frontmatter(pcRaw, uRawLen, &pcId, &uBodyOff))
  {
    dm_free(pcRaw);
    return DC_ERR_OK;
  }
  if (pstCtx->uCardsLen >= pstCtx->uCardsCap)
  {
    size_t uNewCap = (0u == pstCtx->uCardsCap) ? 64u : (pstCtx->uCardsCap * 2u);
    dc__pa_card_st *pstNew = (dc__pa_card_st *)dc_mem_realloc(
        pstCtx->pstCards, uNewCap * sizeof(dc__pa_card_st), DC_MEM_TAG_GATE);
    if (NULL == pstNew)
    {
      dc_mem_free(pcId);
      dm_free(pcRaw);
      return DC_ERR_IO;
    }
    pstCtx->pstCards = pstNew;
    pstCtx->uCardsCap = uNewCap;
  }
  if ((0 == strncmp(pcFullPath, pcRoot, uRootLen)) && ('/' == pcFullPath[uRootLen]))
  {
    pcRel = pcFullPath + uRootLen + 1u;
  }
  u32CardIdx = (uint32)pstCtx->uCardsLen++;
  pstC = &pstCtx->pstCards[u32CardIdx];
  memset(pstC, 0, sizeof(*pstC));
  pstC->pcId = pcId;
  pstC->pcDomain = pcDomain;
  pstC->pcLayer = pcLayer;
  pstC->pcRelPath = dc_strdup(pcRel, DC_MEM_TAG_GATE);
  pstC->u64Bytes = (uint64)uRawLen;
  pstC->u64Lines = dc__pa_count_lines(pcRaw, uRawLen);
  if (NULL == pstC->pcRelPath)
  {
    dm_free(pcRaw);
    return DC_ERR_IO;
  }
  if (uBodyOff < uRawLen)
  {
    dc__pa_scan_paragraphs(pstCtx, u32CardIdx, pcRaw + uBodyOff, uRawLen - uBodyOff);
  }
  dm_free(pcRaw);
  return pstCtx->eFatal;
}

static dc_err_code_et dc__pa_walk_dir(dm_io dc__pa_ctx_st *pstCtx, dm_in const char *pcRoot,
                                      dm_in const char *pcDir, dm_in const char *pcDomain,
                                      dm_in const char *pcLayer);

static int dc__pa_walk_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dc__pa_walk_st *pstW = (dc__pa_walk_st *)pvUser;
  dc_sb_st stFull;

  if (DM_TRUE == dc__pa_skip_dir(pcName))
  {
    return 0;
  }
  dc_sb_init(&stFull);
  if (DC_ERR_OK != dc_plat_path_join(&stFull, pstW->pcDir, pcName))
  {
    pstW->pstCtx->eFatal = DC_ERR_IO;
    dc_sb_free(&stFull);
    return 1;
  }
  if (DC_DIRENT_DIR == iType)
  {
    pstW->pstCtx->eFatal =
        dc__pa_walk_dir(pstW->pstCtx, pstW->pcRoot, stFull.pcData, pstW->pcDomain, pstW->pcLayer);
  }
  else if ((DC_DIRENT_FILE == iType) && (DM_TRUE == dc__pa_ends_with_ci(pcName, ".md")))
  {
    pstW->pstCtx->eFatal =
        dc__pa_ingest_card(pstW->pstCtx, pstW->pcRoot, stFull.pcData, pstW->pcDomain, pstW->pcLayer);
  }
  dc_sb_free(&stFull);
  return (DC_ERR_OK == pstW->pstCtx->eFatal) ? 0 : 1;
}

static dc_err_code_et dc__pa_walk_dir(dm_io dc__pa_ctx_st *pstCtx, dm_in const char *pcRoot,
                                      dm_in const char *pcDir, dm_in const char *pcDomain,
                                      dm_in const char *pcLayer)
{
  dc__pa_walk_st stW;

  if (DM_FALSE == dc_plat_path_is_dir(pcDir))
  {
    return DC_ERR_OK;
  }
  stW.pstCtx = pstCtx;
  stW.pcRoot = pcRoot;
  stW.pcDir = pcDir;
  stW.pcDomain = pcDomain;
  stW.pcLayer = pcLayer;
  if (DM_OK != dc_plat_scandir(pcDir, dc__pa_walk_cb, &stW))
  {
    return DC_ERR_IO;
  }
  return pstCtx->eFatal;
}

/* ==========================================================================
 * 4. 用量日志（records JSONL）命中统计
 * ========================================================================== */

static int dc__pa_rec_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dc__pa_rec_walk_st *pstW = (dc__pa_rec_walk_st *)pvUser;

  if ((DC_DIRENT_FILE == iType) && (DM_TRUE == dc__pa_ends_with_ci(pcName, ".jsonl")))
  {
    dc_sb_st stFull;
    dc_sb_init(&stFull);
    if (DC_ERR_OK == dc_plat_path_join(&stFull, pstW->pcDir, pcName))
    {
      pstW->eRc = dc_sv_push(pstW->pstFiles, stFull.pcData);
    }
    else
    {
      pstW->eRc = DC_ERR_IO;
    }
    dc_sb_free(&stFull);
  }
  return (DC_ERR_OK == pstW->eRc) ? 0 : 1;
}

static void dc__pa_bump_hit(dm_io dc__pa_ctx_st *pstCtx, dm_in const dc_idx_st *pstCardIdx,
                            dm_in const char *pcCardId, dm_in bool_t bIsViewed)
{
  uint32 u32Idx = 0u;

  if ((NULL == pcCardId) || ('\0' == pcCardId[0]))
  {
    return;
  }
  if (DM_TRUE == dc_idx_find(pstCardIdx, pcCardId, &u32Idx))
  {
    if (DM_TRUE == bIsViewed)
    {
      pstCtx->pstCards[u32Idx].u64ViewedHits++;
    }
    else
    {
      pstCtx->pstCards[u32Idx].u64SelectedHits++;
    }
  }
  return;
}

static void dc__pa_scan_records_dir(dm_io dc__pa_ctx_st *pstCtx, dm_in const dc_idx_st *pstCardIdx,
                                    dm_in const char *pcRecDir, dm_out bool_t *pbLoadedOut,
                                    dm_out int64 *pi64EventsOut)
{
  dc_sv_st stFiles;
  dc__pa_rec_walk_st stW;
  size_t uI = 0u;

  *pbLoadedOut = DM_FALSE;
  *pi64EventsOut = 0;
  if ((NULL == pcRecDir) || (DM_FALSE == dc_plat_path_is_dir(pcRecDir)))
  {
    return;
  }
  dc_sv_init(&stFiles);
  stW.pcDir = pcRecDir;
  stW.pstFiles = &stFiles;
  stW.eRc = DC_ERR_OK;
  if ((DM_OK != dc_plat_scandir(pcRecDir, dc__pa_rec_cb, &stW)) || (0u == stFiles.uLen))
  {
    dc_sv_free(&stFiles);
    return;
  }

  *pbLoadedOut = DM_TRUE;
  for (uI = 0u; uI < stFiles.uLen; uI++)
  {
    char *pcRaw = NULL;
    size_t uRawLen = 0u;
    size_t uPos = 0u;

    if (DM_OK != dm_fs_read_file(stFiles.ppcItems[uI], DC__PA_MAX_REC_BYTES, &pcRaw, &uRawLen))
    {
      continue;
    }
    while (uPos < uRawLen)
    {
      size_t uEnd = uPos;
      size_t uNext = 0u;
      dc_json_st *pstEv = NULL;
      dc_error_st stIgn;

      while ((uEnd < uRawLen) && ('\n' != pcRaw[uEnd]))
      {
        uEnd++;
      }
      uNext = (uEnd < uRawLen) ? (uEnd + 1u) : uRawLen;
      if ((uEnd > uPos) && ('\r' == pcRaw[uEnd - 1u]))
      {
        uEnd--;
      }
      if (uEnd > uPos)
      {
        dc_err_clear(&stIgn);
        if (DC_ERR_OK == dc_json_parse(pcRaw + uPos, uEnd - uPos, &pstEv, &stIgn))
        {
          const char *pcKind = dc_jget_str(pstEv, "kind");
          const dc_json_st *pstData = dc_json_obj_get(pstEv, "data");
          (*pi64EventsOut)++;
          if ((NULL != pcKind) && (NULL != pstData) && (DC_JSON_OBJ == pstData->eType))
          {
            if (0 == strcmp(pcKind, "selected"))
            {
              dc__pa_bump_hit(pstCtx, pstCardIdx, dc_jget_str(pstData, "card"), DM_FALSE);
            }
            else if (0 == strcmp(pcKind, "viewed"))
            {
              dc__pa_bump_hit(pstCtx, pstCardIdx, dc_jget_str(pstData, "card"), DM_TRUE);
            }
            else if (0 == strcmp(pcKind, "reused"))
            {
              const dc_json_st *pstSteps = dc_json_obj_get(pstData, "steps");
              if ((NULL != pstSteps) && (DC_JSON_ARR == pstSteps->eType))
              {
                size_t uS = 0u;
                for (uS = 0u; uS < pstSteps->u.stArr.uLen; uS++)
                {
                  dc__pa_bump_hit(pstCtx, pstCardIdx,
                                  dc_jget_str(pstSteps->u.stArr.ppstItems[uS], "card"), DM_FALSE);
                }
              }
            }
          }
          dc_json_free(pstEv);
        }
      }
      uPos = uNext;
    }
    dm_free(pcRaw);
  }
  dc_sv_free(&stFiles);
  return;
}

/* ==========================================================================
 * 5. 排序、汇总报表构建与公开入口
 * ========================================================================== */

static int dc__pa_cmp_card_desc(dm_in const void *pvA, dm_in const void *pvB)
{
  const dc__pa_card_st *pstA = (const dc__pa_card_st *)pvA;
  const dc__pa_card_st *pstB = (const dc__pa_card_st *)pvB;

  if (pstA->u64Bytes != pstB->u64Bytes)
  {
    return (pstA->u64Bytes < pstB->u64Bytes) ? 1 : -1;
  }
  return strcmp(pstA->pcId, pstB->pcId);
}

static void dc__pa_ctx_free(dm_io dc__pa_ctx_st *pstCtx)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstCtx->uCardsLen; uI++)
  {
    dc_mem_free(pstCtx->pstCards[uI].pcId);
    dc_mem_free(pstCtx->pstCards[uI].pcRelPath);
  }
  dc_mem_free(pstCtx->pstCards);
  for (uI = 0u; uI < pstCtx->uParasLen; uI++)
  {
    dc_mem_free(pstCtx->pstParas[uI].pcPreview);
    dc_mem_free(pstCtx->pstParas[uI].pu32Cards);
  }
  dc_mem_free(pstCtx->pstParas);
  dc_idx_free(&pstCtx->stParaIdx);
  memset(pstCtx, 0, sizeof(*pstCtx));
  return;
}

void dc_prose_res_init(dm_out dc_prose_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  memset(pstRes, 0, sizeof(*pstRes));
  dc_sb_init(&pstRes->stTextOut);
  return;
}

void dc_prose_res_free(dm_io dc_prose_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  dc_json_free(pstRes->pstReport);
  dc_sb_free(&pstRes->stTextOut);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

dc_err_code_et dc_prose_audit_run(dm_in const dc_prose_opt_st *pstOpt,
                                  dm_out dc_prose_res_st *pstRes, dm_out dc_error_st *pstErr)
{
  static const char *const s_apcLayers[] = {"dao", "fa", "shu", "qi", "shi"};
  const char *pcRoot = NULL;
  uint64 u64LargeThr = DC_PROSE_DEFAULT_LARGE_BYTES;
  dc_sb_st stFlowDir;
  dc_sb_st stRecDir;
  dc__pa_ctx_st stCtx;
  dc_idx_st stCardIdx;
  dc_json_st *pstReport = NULL;
  dc_json_st *pstCardsArr = NULL;
  dc_json_st *pstDupsArr = NULL;
  size_t uI = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pstOpt) || (NULL == pstRes) || (NULL == pstOpt->pcDaoRoot) ||
      ('\0' == pstOpt->pcDaoRoot[0]) || (NULL == pstOpt->pcFlow) || ('\0' == pstOpt->pcFlow[0]))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS,
                      "prose-audit requires --root <dao-root> and --flow <flow>");
  }
  dc_prose_res_init(pstRes);
  pcRoot = pstOpt->pcDaoRoot;
  if (pstOpt->u64LargeBytes > 0u)
  {
    u64LargeThr = pstOpt->u64LargeBytes;
  }
  if (DM_FALSE == dc_plat_path_is_dir(pcRoot))
  {
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "prose-audit --root directory not found: %s",
                      pcRoot);
  }

  dc_sb_init(&stFlowDir);
  dc_sb_init(&stRecDir);
  memset(&stCtx, 0, sizeof(stCtx));
  dc_idx_init(&stCtx.stParaIdx);
  dc_idx_init(&stCardIdx);

  (void)dc_sb_appendf(&stFlowDir, "%s/yong/%s", pcRoot, pstOpt->pcFlow);
  if (DM_FALSE == dc_plat_path_is_dir(stFlowDir.pcData))
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "prose-audit flow directory not found: %s",
                     stFlowDir.pcData);
  }

  for (uI = 0u; (DC_ERR_OK == eRc) && (uI < (sizeof(s_apcLayers) / sizeof(s_apcLayers[0]))); uI++)
  {
    dc_sb_st stTiLayer;
    dc_sb_st stYongLayer;
    dc_sb_init(&stTiLayer);
    dc_sb_init(&stYongLayer);
    (void)dc_sb_appendf(&stTiLayer, "%s/ti/%s", pcRoot, s_apcLayers[uI]);
    (void)dc_sb_appendf(&stYongLayer, "%s/%s", stFlowDir.pcData, s_apcLayers[uI]);
    eRc = dc__pa_walk_dir(&stCtx, pcRoot, stTiLayer.pcData, "ti", s_apcLayers[uI]);
    if (DC_ERR_OK == eRc)
    {
      eRc = dc__pa_walk_dir(&stCtx, pcRoot, stYongLayer.pcData, "yong", s_apcLayers[uI]);
    }
    dc_sb_free(&stYongLayer);
    dc_sb_free(&stTiLayer);
  }

  /* 将重复段落计数回填至涉及卡片，并收集重复段落组（在卡片排序前完成，索引稳定） */
  if (DC_ERR_OK == eRc)
  {
    pstDupsArr = dc_json_new_arr();
    if (NULL == pstDupsArr)
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating duplicate_groups");
    }
  }
  for (uI = 0u; (DC_ERR_OK == eRc) && (uI < stCtx.uParasLen); uI++)
  {
    const dc__pa_para_st *pstP = &stCtx.pstParas[uI];
    if (pstP->u32Count > 1u)
    {
      size_t uJ = 0u;
      dc_json_st *pstGrp = dc_json_new_obj();
      dc_json_st *pstIdArr = dc_json_new_arr();
      char acHash[24];
      if ((NULL == pstGrp) || (NULL == pstIdArr))
      {
        dc_json_free(pstGrp);
        dc_json_free(pstIdArr);
        eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating duplicate group");
        break;
      }
      for (uJ = 0u; uJ < pstP->uCardsLen; uJ++)
      {
        uint32 u32Ci = pstP->pu32Cards[uJ];
        stCtx.pstCards[u32Ci].u64DupParas++;
        (void)dc_json_arr_push(pstIdArr, dc_json_new_str(stCtx.pstCards[u32Ci].pcId));
      }
      (void)snprintf(acHash, sizeof(acHash), "%016llx", (unsigned long long)pstP->u64Hash);
      dc_jset_str(pstGrp, "hash", acHash);
      dc_jset_int(pstGrp, "count", (int64)pstP->u32Count);
      dc_jset_str(pstGrp, "preview", pstP->pcPreview);
      (void)dc_json_obj_set(pstGrp, "cards", pstIdArr);
      (void)dc_json_arr_push(pstDupsArr, pstGrp);
    }
  }

  /* 按字节数降序排序卡片 */
  if ((DC_ERR_OK == eRc) && (stCtx.uCardsLen > 1u))
  {
    qsort(stCtx.pstCards, stCtx.uCardsLen, sizeof(dc__pa_card_st), dc__pa_cmp_card_desc);
  }

  /* 构建排序后的 card_id -> index 红黑树并扫描用量日志 */
  for (uI = 0u; (DC_ERR_OK == eRc) && (uI < stCtx.uCardsLen); uI++)
  {
    (void)dc_idx_upsert(&stCardIdx, stCtx.pstCards[uI].pcId, (uint32)uI);
  }
  if (DC_ERR_OK == eRc)
  {
    if ((NULL != pstOpt->pcRecordsDir) && ('\0' != pstOpt->pcRecordsDir[0]))
    {
      (void)dc_sb_append(&stRecDir, pstOpt->pcRecordsDir);
    }
    else
    {
      (void)dc_sb_appendf(&stRecDir, "%s/data/records", stFlowDir.pcData);
    }
    dc__pa_scan_records_dir(&stCtx, &stCardIdx, stRecDir.pcData, &pstRes->bRecordsLoaded,
                            &pstRes->i64RecordsEvents);
  }

  /* 汇总统计并组装 JSON + 文本表格 */
  if (DC_ERR_OK == eRc)
  {
    pstReport = dc_json_new_obj();
    pstCardsArr = dc_json_new_arr();
    if ((NULL == pstReport) || (NULL == pstCardsArr))
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating prose-audit report");
    }
  }

  for (uI = 0u; (DC_ERR_OK == eRc) && (uI < stCtx.uCardsLen); uI++)
  {
    dc__pa_card_st *pstC = &stCtx.pstCards[uI];
    uint64 u64Hits = pstC->u64SelectedHits + pstC->u64ViewedHits;
    dc_json_st *pstItem = dc_json_new_obj();
    dc_json_st *pstFlags = dc_json_new_arr();
    if ((NULL == pstItem) || (NULL == pstFlags))
    {
      dc_json_free(pstItem);
      dc_json_free(pstFlags);
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory building card entry");
      break;
    }

    pstC->bLarge = (pstC->u64Bytes > u64LargeThr) ? DM_TRUE : DM_FALSE;
    pstC->bZeroHit =
        ((DM_TRUE == pstRes->bRecordsLoaded) && (0u == u64Hits)) ? DM_TRUE : DM_FALSE;
    pstC->bDupRisk = (pstC->u64DupParas > 0u) ? DM_TRUE : DM_FALSE;
    pstC->bCandidate = ((DM_TRUE == pstC->bLarge) || (DM_TRUE == pstC->bZeroHit) ||
                        (DM_TRUE == pstC->bDupRisk))
                           ? DM_TRUE
                           : DM_FALSE;

    pstRes->i64TotalCards++;
    if (0 == strcmp(pstC->pcDomain, "ti"))
    {
      pstRes->i64TiCards++;
    }
    else
    {
      pstRes->i64YongCards++;
    }
    pstRes->i64TotalBytes += (int64)pstC->u64Bytes;
    pstRes->i64TotalLines += (int64)pstC->u64Lines;
    if (DM_TRUE == pstC->bLarge)
    {
      pstRes->i64LargeCount++;
      (void)dc_json_arr_push(pstFlags, dc_json_new_str("large"));
    }
    if (DM_TRUE == pstC->bZeroHit)
    {
      pstRes->i64ZeroHitCount++;
      (void)dc_json_arr_push(pstFlags, dc_json_new_str("zero_hit"));
    }
    if (DM_TRUE == pstC->bDupRisk)
    {
      pstRes->i64DupRiskCount++;
      (void)dc_json_arr_push(pstFlags, dc_json_new_str("dup_risk"));
    }
    if (DM_TRUE == pstC->bCandidate)
    {
      pstRes->i64CandidateCount++;
      (void)dc_json_arr_push(pstFlags, dc_json_new_str("candidate"));
    }

    {
      const dc_jpack_field_st astF[] = {
          DC_JP_S("id", pstC->pcId),
          DC_JP_S("domain", pstC->pcDomain),
          DC_JP_S("layer", pstC->pcLayer),
          DC_JP_S("rel_path", pstC->pcRelPath),
          DC_JP_I("bytes", (int64)pstC->u64Bytes),
          DC_JP_I("lines", (int64)pstC->u64Lines),
          DC_JP_I("hits", (int64)u64Hits),
          DC_JP_I("selected_hits", (int64)pstC->u64SelectedHits),
          DC_JP_I("viewed_hits", (int64)pstC->u64ViewedHits),
          DC_JP_I("dup_paragraphs", (int64)pstC->u64DupParas),
          DC_JP_B("candidate", pstC->bCandidate),
          DC_JP_J("flags", pstFlags),
      };
      eRc = dc_jpack(pstItem, astF, sizeof(astF) / sizeof(astF[0]));
      if (DC_ERR_OK != eRc)
      {
        dc_json_free(pstItem);
        break;
      }
    }
    (void)dc_json_arr_push(pstCardsArr, pstItem);
  }

  if (DC_ERR_OK == eRc)
  {
    const dc_jpack_field_st astRoot[] = {
        DC_JP_B("ok", DM_TRUE),
        DC_JP_S("flow", pstOpt->pcFlow),
        DC_JP_S("root", pcRoot),
        DC_JP_I("large_threshold_bytes", (int64)u64LargeThr),
        DC_JP_B("records_loaded", pstRes->bRecordsLoaded),
        DC_JP_I("records_events", pstRes->i64RecordsEvents),
        DC_JP_I("total_cards", pstRes->i64TotalCards),
        DC_JP_I("ti_cards", pstRes->i64TiCards),
        DC_JP_I("yong_cards", pstRes->i64YongCards),
        DC_JP_I("total_bytes", pstRes->i64TotalBytes),
        DC_JP_I("total_lines", pstRes->i64TotalLines),
        DC_JP_I("large_count", pstRes->i64LargeCount),
        DC_JP_I("zero_hit_count", pstRes->i64ZeroHitCount),
        DC_JP_I("dup_risk_count", pstRes->i64DupRiskCount),
        DC_JP_I("candidate_count", pstRes->i64CandidateCount),
        DC_JP_J("cards", pstCardsArr),
        DC_JP_J("duplicate_groups", pstDupsArr),
    };
    pstCardsArr = NULL;
    pstDupsArr = NULL;
    eRc = dc_jpack(pstReport, astRoot, sizeof(astRoot) / sizeof(astRoot[0]));
  }

  if (DC_ERR_OK == eRc)
  {
    pstRes->pstReport = pstReport;
    pstReport = NULL;

    (void)dc_sb_appendf(
        &pstRes->stTextOut,
        "prose-audit: flow=%s cards=%lld (ti=%lld yong=%lld) bytes=%lld lines=%lld "
        "large(>%lluB)=%lld zero_hit=%lld dup_risk=%lld candidates=%lld records=%s(%lld)\n",
        pstOpt->pcFlow, (long long)pstRes->i64TotalCards, (long long)pstRes->i64TiCards,
        (long long)pstRes->i64YongCards, (long long)pstRes->i64TotalBytes,
        (long long)pstRes->i64TotalLines, (unsigned long long)u64LargeThr,
        (long long)pstRes->i64LargeCount, (long long)pstRes->i64ZeroHitCount,
        (long long)pstRes->i64DupRiskCount, (long long)pstRes->i64CandidateCount,
        (DM_TRUE == pstRes->bRecordsLoaded) ? "loaded" : "none",
        (long long)pstRes->i64RecordsEvents);
    (void)dc_sb_append(&pstRes->stTextOut,
                       "ID                                 DOM  LYR  BYTES  LINES  HITS  DUP  FLAGS\n"
                       "---------------------------------  ---  ---  -----  -----  ----  ---  -----\n");
    for (uI = 0u; uI < stCtx.uCardsLen; uI++)
    {
      const dc__pa_card_st *pstC = &stCtx.pstCards[uI];
      uint64 u64Hits = pstC->u64SelectedHits + pstC->u64ViewedHits;
      dc_sb_st stFlagStr;
      dc_sb_init(&stFlagStr);
      if (DM_TRUE == pstC->bLarge)
      {
        (void)dc_sb_append(&stFlagStr, "large");
      }
      if (DM_TRUE == pstC->bZeroHit)
      {
        if (stFlagStr.uLen > 0u)
        {
          (void)dc_sb_append_ch(&stFlagStr, ',');
        }
        (void)dc_sb_append(&stFlagStr, "zero_hit");
      }
      if (DM_TRUE == pstC->bDupRisk)
      {
        if (stFlagStr.uLen > 0u)
        {
          (void)dc_sb_append_ch(&stFlagStr, ',');
        }
        (void)dc_sb_append(&stFlagStr, "dup_risk");
      }
      (void)dc_sb_appendf(&pstRes->stTextOut, "%-33s  %-4s %-3s  %5llu  %5llu  %4llu  %3llu  %s\n",
                          pstC->pcId, pstC->pcDomain, pstC->pcLayer,
                          (unsigned long long)pstC->u64Bytes, (unsigned long long)pstC->u64Lines,
                          (unsigned long long)u64Hits, (unsigned long long)pstC->u64DupParas,
                          (stFlagStr.uLen > 0u) ? stFlagStr.pcData : "-");
      dc_sb_free(&stFlagStr);
    }
    {
      const dc_json_st *pstDg = dc_json_obj_get(pstRes->pstReport, "duplicate_groups");
      if ((NULL != pstDg) && (DC_JSON_ARR == pstDg->eType) && (pstDg->u.stArr.uLen > 0u))
      {
        size_t uG = 0u;
        (void)dc_sb_appendf(&pstRes->stTextOut, "\nDuplicate paragraph groups (%zu):\n",
                            pstDg->u.stArr.uLen);
        for (uG = 0u; uG < pstDg->u.stArr.uLen; uG++)
        {
          const dc_json_st *pstIt = pstDg->u.stArr.ppstItems[uG];
          const dc_json_st *pstIds = dc_json_obj_get(pstIt, "cards");
          size_t uK = 0u;
          (void)dc_sb_appendf(&pstRes->stTextOut, "  [%lldx] \"%s\" -> ",
                              (long long)dc_jget_int(pstIt, "count", 0),
                              dc_jget_str(pstIt, "preview"));
          if ((NULL != pstIds) && (DC_JSON_ARR == pstIds->eType))
          {
            for (uK = 0u; uK < pstIds->u.stArr.uLen; uK++)
            {
              const dc_json_st *pstCid = pstIds->u.stArr.ppstItems[uK];
              if ((NULL != pstCid) && (DC_JSON_STR == pstCid->eType))
              {
                (void)dc_sb_appendf(&pstRes->stTextOut, "%s%s", (uK > 0u) ? ", " : "",
                                    pstCid->u.stStr.pcData);
              }
            }
          }
          (void)dc_sb_append_ch(&pstRes->stTextOut, '\n');
        }
      }
    }
  }

  dc_json_free(pstDupsArr);
  dc_json_free(pstCardsArr);
  dc_json_free(pstReport);
  dc_idx_free(&stCardIdx);
  dc__pa_ctx_free(&stCtx);
  dc_sb_free(&stRecDir);
  dc_sb_free(&stFlowDir);
  if (DC_ERR_OK != eRc)
  {
    dc_prose_res_free(pstRes);
  }
  return eRc;
}
