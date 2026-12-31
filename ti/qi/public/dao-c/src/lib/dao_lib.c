/**
 ******************************************************************************
 * @file    dao_lib.c
 * @author  dao
 * @version 0.2.0
 * @brief   v5 卡库目录扫描（dao_plat_scandir）、查卡与 qi/ 等子目录伪卡头探测（Bucket A-8）。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/rbtree.h>

#include <ctype.h>  /* isspace */
#include <string.h> /* memchr / strcmp / strncmp */

#define DAO__LIB_MAX_DEPTH 64u
#define DAO__LIB_RB_BLK_SLOTS 256u

typedef struct dao__lib_rb_node
{
  dm_rb_node_st stRb;
  uint32 u32Idx;
} dao__lib_rb_node_st;

typedef struct dao__lib_rb_blk
{
  struct dao__lib_rb_blk *pstNext;
  size_t uUsed;
  dao__lib_rb_node_st astNodes[DAO__LIB_RB_BLK_SLOTS];
} dao__lib_rb_blk_st;

typedef struct dao__lib_load_ctx
{
  dao_lib_st *pstLib;
  dm_rb_root_st stIdTree;
  dao__lib_rb_blk_st *pstPool;
  bool_t bDegraded;
} dao__lib_load_ctx_st;

static dao__lib_rb_node_st *dao__lib_rb_alloc(dm_io dao__lib_load_ctx_st *pstCtx)
{
  dao__lib_rb_blk_st *pstBlk = pstCtx->pstPool;

  if ((NULL == pstBlk) || (pstBlk->uUsed >= DAO__LIB_RB_BLK_SLOTS))
  {
    pstBlk = (dao__lib_rb_blk_st *)dao_mem_calloc(1u, sizeof(*pstBlk), DAO_MEM_TAG_CARD);
    if (NULL == pstBlk)
    {
      pstCtx->bDegraded = DM_TRUE;
      return NULL;
    }
    pstBlk->pstNext = pstCtx->pstPool;
    pstCtx->pstPool = pstBlk;
  }
  return &pstBlk->astNodes[pstBlk->uUsed++];
}

static void dao__lib_rb_pool_free(dm_io dao__lib_load_ctx_st *pstCtx)
{
  dao__lib_rb_blk_st *pstCur = pstCtx->pstPool;

  while (NULL != pstCur)
  {
    dao__lib_rb_blk_st *pstNext = pstCur->pstNext;
    dao_mem_free(pstCur);
    pstCur = pstNext;
  }
  pstCtx->pstPool = NULL;
  pstCtx->stIdTree.pstNode = NULL;
  return;
}

static const dao_card_st *dao__lib_rb_find(dm_in const dao__lib_load_ctx_st *pstCtx,
                                           dm_in const char *pcId)
{
  dm_rb_node_st *pstCur = pstCtx->stIdTree.pstNode;
  size_t uIdx = 0u;

  if (DM_TRUE == pstCtx->bDegraded)
  {
    for (uIdx = 0u; uIdx < pstCtx->pstLib->uLen; uIdx++)
    {
      if (0 == strcmp(pstCtx->pstLib->pstCards[uIdx].pcId, pcId))
      {
        return &pstCtx->pstLib->pstCards[uIdx];
      }
    }
    return NULL;
  }
  while (NULL != pstCur)
  {
    const dao__lib_rb_node_st *pstN = DM_RB_ENTRY(pstCur, dao__lib_rb_node_st, stRb);
    const dao_card_st *pstC = &pstCtx->pstLib->pstCards[pstN->u32Idx];
    int iCmp = strcmp(pcId, pstC->pcId);
    if (0 == iCmp)
    {
      return pstC;
    }
    pstCur = (iCmp < 0) ? pstCur->pstLeft : pstCur->pstRight;
  }
  return NULL;
}

static void dao__lib_rb_insert(dm_io dao__lib_load_ctx_st *pstCtx, dm_in uint32 u32Idx)
{
  dm_rb_node_st **ppstLink = &pstCtx->stIdTree.pstNode;
  dm_rb_node_st *pstParent = NULL;
  const char *pcKey = pstCtx->pstLib->pstCards[u32Idx].pcId;
  dao__lib_rb_node_st *pstNode = NULL;

  if (DM_TRUE == pstCtx->bDegraded)
  {
    return;
  }
  while (NULL != *ppstLink)
  {
    const dao__lib_rb_node_st *pstCur = DM_RB_ENTRY(*ppstLink, dao__lib_rb_node_st, stRb);
    int iCmp = strcmp(pcKey, pstCtx->pstLib->pstCards[pstCur->u32Idx].pcId);
    pstParent = *ppstLink;
    if (0 == iCmp)
    {
      return;
    }
    ppstLink = (iCmp < 0) ? &pstParent->pstLeft : &pstParent->pstRight;
  }
  pstNode = dao__lib_rb_alloc(pstCtx);
  if (NULL == pstNode)
  {
    pstCtx->bDegraded = DM_TRUE;
    return;
  }
  pstNode->u32Idx = u32Idx;
  dm_rb_link_node(&pstNode->stRb, pstParent, ppstLink);
  dm_rb_insert_color(&pstNode->stRb, &pstCtx->stIdTree);
  return;
}

static void dao__lib_emit_sorted_order(dm_io dao__lib_load_ctx_st *pstCtx)
{
  dao_lib_st *pstLib = pstCtx->pstLib;
  dm_rb_node_st *pstCur = NULL;
  size_t uOut = 0u;

  if ((0u == pstLib->uLen) || (DM_TRUE == pstCtx->bDegraded))
  {
    return;
  }
  pstLib->pu32IdOrder = (uint32 *)dao_mem_alloc(pstLib->uLen * sizeof(uint32), DAO_MEM_TAG_CARD);
  if (NULL == pstLib->pu32IdOrder)
  {
    return;
  }
  for (pstCur = dm_rb_first(&pstCtx->stIdTree); NULL != pstCur; pstCur = dm_rb_next(pstCur))
  {
    const dao__lib_rb_node_st *pstN = DM_RB_ENTRY(pstCur, dao__lib_rb_node_st, stRb);
    if (uOut < pstLib->uLen)
    {
      pstLib->pu32IdOrder[uOut++] = pstN->u32Idx;
    }
  }
  if (uOut == pstLib->uLen)
  {
    pstLib->uIdOrderLen = uOut;
  }
  else
  {
    dao_mem_free(pstLib->pu32IdOrder);
    pstLib->pu32IdOrder = NULL;
    pstLib->uIdOrderLen = 0u;
  }
  return;
}

void dao_lib_free(dm_io dao_lib_st *pstLib)
{
  size_t uIdx = 0u;

  if (NULL == pstLib)
  {
    return;
  }
  dao_mem_free(pstLib->pcRoot);
  dao_mem_free(pstLib->pcFlow);
  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    dao_card_free(&pstLib->pstCards[uIdx]);
  }
  dao_mem_free(pstLib->pstCards);
  for (uIdx = 0u; uIdx < pstLib->uSkippedLen; uIdx++)
  {
    dao_mem_free(pstLib->pstSkipped[uIdx].pcPath);
    dao_mem_free(pstLib->pstSkipped[uIdx].pcReason);
  }
  dao_mem_free(pstLib->pstSkipped);
  for (uIdx = 0u; uIdx < pstLib->uDupsLen; uIdx++)
  {
    dao_mem_free(pstLib->pstDups[uIdx].pcId);
    dao_sv_free(&pstLib->pstDups[uIdx].stPaths);
  }
  dao_mem_free(pstLib->pstDups);
  for (uIdx = 0u; uIdx < pstLib->uPseudoLen; uIdx++)
  {
    dao_mem_free(pstLib->pstPseudos[uIdx].pcRelPath);
    dao_mem_free(pstLib->pstPseudos[uIdx].pcFakeId);
  }
  dao_mem_free(pstLib->pstPseudos);
  dao_mem_free(pstLib->pu32IdOrder);
  memset(pstLib, 0, sizeof(*pstLib));
  return;
}

static bool_t dao__skip_card_dir(dm_in const char *pcName)
{
  if (('.' == pcName[0]) || (0 == strncmp(pcName, "_backup", 7u)) ||
      (0 == strncmp(pcName, "build-", 6u)))
  {
    return DM_TRUE;
  }
  if ((0 == strcmp(pcName, "target")) || (0 == strcmp(pcName, "build")) ||
      (0 == strcmp(pcName, "node_modules")) || (0 == strcmp(pcName, "engine")) ||
      (0 == strcmp(pcName, "dist")) || (0 == strcmp(pcName, "fixtures")) ||
      (0 == strcmp(pcName, "tmp")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__is_program_dir(dm_in const char *pcDir)
{
  static const char *const s_apcMarkers[] = {"Cargo.toml", "package.json", "pyproject.toml",
                                             "go.mod",     "Makefile",     "CMakeLists.txt"};
  dao_sb_st stPath;
  size_t uIdx = 0u;
  bool_t bHit = DM_FALSE;

  dao_sb_init(&stPath);
  for (uIdx = 0u; uIdx < (sizeof(s_apcMarkers) / sizeof(s_apcMarkers[0])); uIdx++)
  {
    if ((DAO_ERR_OK == dao_plat_path_join(&stPath, pcDir, s_apcMarkers[uIdx])) &&
        (DM_TRUE == dao_plat_path_is_file(stPath.pcData)))
    {
      bHit = DM_TRUE;
      break;
    }
  }
  dao_sb_free(&stPath);
  return bHit;
}

static bool_t dao__has_md_ext(dm_in const char *pcName)
{
  size_t uLen = strlen(pcName);
  return ((uLen > 3u) && (0 == dao_strcasecmp(pcName + uLen - 3u, ".md"))) ? DM_TRUE : DM_FALSE;
}

static void dao__add_skipped(dm_io dao_lib_st *pstLib, dm_in const char *pcPath,
                             dm_in const char *pcReason, dm_in bool_t bExpected)
{
  if (pstLib->uSkippedLen == pstLib->uSkippedCap)
  {
    size_t uNewCap = (0u != pstLib->uSkippedCap) ? (pstLib->uSkippedCap * 2u) : 16u;
    dao_skipped_st *pstNew = (dao_skipped_st *)dao_mem_realloc(
        pstLib->pstSkipped, uNewCap * sizeof(dao_skipped_st), DAO_MEM_TAG_CARD);
    if (NULL == pstNew)
    {
      return;
    }
    pstLib->pstSkipped = pstNew;
    pstLib->uSkippedCap = uNewCap;
  }
  pstLib->pstSkipped[pstLib->uSkippedLen].pcPath = dao_strdup_tag(pcPath, DAO_MEM_TAG_CARD);
  pstLib->pstSkipped[pstLib->uSkippedLen].pcReason = dao_strdup_tag(pcReason, DAO_MEM_TAG_CARD);
  pstLib->pstSkipped[pstLib->uSkippedLen].bExpected = bExpected;
  pstLib->uSkippedLen++;
  return;
}

static void dao__add_duplicate(dm_io dao_lib_st *pstLib, dm_in const char *pcId,
                               dm_in const char *pcFirst, dm_in const char *pcDup)
{
  size_t uIdx = 0u;
  dao_dup_st *pstDup = NULL;

  for (uIdx = 0u; uIdx < pstLib->uDupsLen; uIdx++)
  {
    if (0 == strcmp(pstLib->pstDups[uIdx].pcId, pcId))
    {
      (void)dao_sv_push(&pstLib->pstDups[uIdx].stPaths, pcDup);
      return;
    }
  }
  if (pstLib->uDupsLen == pstLib->uDupsCap)
  {
    size_t uNewCap = (0u != pstLib->uDupsCap) ? (pstLib->uDupsCap * 2u) : 4u;
    dao_dup_st *pstNew = (dao_dup_st *)dao_mem_realloc(
        pstLib->pstDups, uNewCap * sizeof(dao_dup_st), DAO_MEM_TAG_CARD);
    if (NULL == pstNew)
    {
      return;
    }
    pstLib->pstDups = pstNew;
    pstLib->uDupsCap = uNewCap;
  }
  pstDup = &pstLib->pstDups[pstLib->uDupsLen++];
  pstDup->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_CARD);
  dao_sv_init(&pstDup->stPaths);
  (void)dao_sv_push(&pstDup->stPaths, pcFirst);
  (void)dao_sv_push(&pstDup->stPaths, pcDup);
  return;
}

static void dao__add_pseudo(dm_io dao_lib_st *pstLib, dm_in const char *pcPath,
                            dm_in const char *pcFakeId)
{
  const char *pcRel = pcPath;
  size_t uRlen = (NULL != pstLib->pcRoot) ? strlen(pstLib->pcRoot) : 0u;

  if ((uRlen > 0u) && (0 == strncmp(pcPath, pstLib->pcRoot, uRlen)) &&
      (('/' == pcPath[uRlen]) || ('\\' == pcPath[uRlen])))
  {
    pcRel = pcPath + uRlen + 1u;
  }
  if (pstLib->uPseudoLen == pstLib->uPseudoCap)
  {
    size_t uNewCap = (0u != pstLib->uPseudoCap) ? (pstLib->uPseudoCap * 2u) : 8u;
    dao_pseudo_header_st *pstNew = (dao_pseudo_header_st *)dao_mem_realloc(
        pstLib->pstPseudos, uNewCap * sizeof(dao_pseudo_header_st), DAO_MEM_TAG_CARD);
    if (NULL == pstNew)
    {
      return;
    }
    pstLib->pstPseudos = pstNew;
    pstLib->uPseudoCap = uNewCap;
  }
  pstLib->pstPseudos[pstLib->uPseudoLen].pcRelPath = dao_strdup_tag(pcRel, DAO_MEM_TAG_CARD);
  pstLib->pstPseudos[pstLib->uPseudoLen].pcFakeId = dao_strdup_tag(pcFakeId, DAO_MEM_TAG_CARD);
  pstLib->uPseudoLen++;
  return;
}

static bool_t dao__probe_pseudo_id(dm_in const char *pcBuf, dm_out dao_sb_st *pstFakeId)
{
  const unsigned char *pu8 = (const unsigned char *)pcBuf;
  const char *pcCur = pcBuf;

  dao_sb_clear(pstFakeId);
  if ((0xEFu == pu8[0]) && (0xBBu == pu8[1]) && (0xBFu == pu8[2]))
  {
    pcCur += 3u;
  }
  if ((0 != strncmp(pcCur, "---\n", 4u)) && (0 != strncmp(pcCur, "---\r\n", 5u)))
  {
    return DM_FALSE;
  }
  pcCur = strchr(pcCur, '\n') + 1u;
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    while ((uLl > 0u) && ('\r' == pcCur[uLl - 1u]))
    {
      uLl--;
    }
    if ((3u == uLl) && (0 == memcmp(pcCur, "---", 3u)))
    {
      break;
    }
    if ((uLl > 3u) && (0 == memcmp(pcCur, "id:", 3u)))
    {
      const char *pcV = pcCur + 3u;
      size_t uVl = uLl - 3u;
      while ((uVl > 0u) && (0 != isspace((unsigned char)*pcV)))
      {
        pcV++;
        uVl--;
      }
      while ((uVl > 0u) && (0 != isspace((unsigned char)pcV[uVl - 1u])))
      {
        uVl--;
      }
      if (uVl > 0u)
      {
        (void)dao_sb_append_n(pstFakeId, pcV, uVl);
        return DM_TRUE;
      }
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  return DM_FALSE;
}

typedef struct dao__ent
{
  char *pcName;
  int iType;
} dao__ent_st;

typedef struct dao__entlist
{
  dao__ent_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao__entlist_st;

static int dao__collect_ent_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao__entlist_st *pstList = (dao__entlist_st *)pvUser;

  if (pstList->uLen == pstList->uCap)
  {
    size_t uNewCap = (0u != pstList->uCap) ? (pstList->uCap * 2u) : 16u;
    dao__ent_st *pstNew = (dao__ent_st *)dao_mem_realloc(
        pstList->pstItems, uNewCap * sizeof(dao__ent_st), DAO_MEM_TAG_CARD);
    if (NULL == pstNew)
    {
      return 1;
    }
    pstList->pstItems = pstNew;
    pstList->uCap = uNewCap;
  }
  pstList->pstItems[pstList->uLen].pcName = dao_strdup_tag(pcName, DAO_MEM_TAG_CARD);
  pstList->pstItems[pstList->uLen].iType = iType;
  pstList->uLen++;
  return 0;
}

static void dao__entlist_free(dm_io dao__entlist_st *pstList)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstList->uLen; uIdx++)
  {
    dao_mem_free(pstList->pstItems[uIdx].pcName);
  }
  dao_mem_free(pstList->pstItems);
  memset(pstList, 0, sizeof(*pstList));
  return;
}

static void dao__probe_pseudo_dir(dm_io dao_lib_st *pstLib, dm_in const char *pcDir,
                                  dm_in size_t uDepth)
{
  dao__entlist_st stList;
  dao_sb_st stChild;
  dao_sb_st stFakeId;
  size_t uIdx = 0u;

  if (uDepth >= DAO__LIB_MAX_DEPTH)
  {
    return;
  }
  memset(&stList, 0, sizeof(stList));
  if (DM_OK != dao_plat_scandir(pcDir, dao__collect_ent_cb, &stList))
  {
    dao__entlist_free(&stList);
    return;
  }
  dao_sb_init(&stChild);
  dao_sb_init(&stFakeId);
  for (uIdx = 0u; uIdx < stList.uLen; uIdx++)
  {
    const char *pcName = stList.pstItems[uIdx].pcName;
    int iType = stList.pstItems[uIdx].iType;
    if (DAO_DIRENT_LINK == iType)
    {
      continue;
    }
    (void)dao_plat_path_join(&stChild, pcDir, pcName);
    if (DAO_DIRENT_DIR == iType)
    {
      if (DM_FALSE == dao__skip_card_dir(pcName))
      {
        dao__probe_pseudo_dir(pstLib, stChild.pcData, uDepth + 1u);
      }
    }
    else if ((DAO_DIRENT_FILE == iType) && (DM_TRUE == dao__has_md_ext(pcName)))
    {
      char *pcBuf = NULL;
      size_t uLen = 0u;
      if (DM_OK == dm_fs_read_file(stChild.pcData, 0u, &pcBuf, &uLen))
      {
        if ((NULL == memchr(pcBuf, '\0', uLen)) &&
            (DM_TRUE == dao__probe_pseudo_id(pcBuf, &stFakeId)))
        {
          dao__add_pseudo(pstLib, stChild.pcData, stFakeId.pcData);
        }
        dm_free(pcBuf);
      }
    }
  }
  dao_sb_free(&stFakeId);
  dao_sb_free(&stChild);
  dao__entlist_free(&stList);
  return;
}

static dao_err_code_et dao__load_one_md(dm_io dao__lib_load_ctx_st *pstCtx,
                                        dm_in const char *pcPath, dm_in const char *pcName)
{
  dao_lib_st *pstLib = pstCtx->pstLib;
  char *pcBuf = NULL;
  size_t uLen = 0u;
  dao_card_st stCard;
  dao_error_st stPerr;
  dao_err_code_et ePrc = DAO_ERR_OK;

  pstLib->uFilesScanned++;
  if (DM_OK != dm_fs_read_file(pcPath, 0u, &pcBuf, &uLen))
  {
    dao__add_skipped(pstLib, pcPath, "failed to read file", DM_FALSE);
    return DAO_ERR_OK;
  }
  if ((NULL != memchr(pcBuf, '\0', uLen)) || (DM_FALSE == dao_utf8_valid(pcBuf, uLen)))
  {
    dm_free(pcBuf);
    dao__add_skipped(pstLib, pcPath, "binary or invalid UTF-8", DM_FALSE);
    return DAO_ERR_OK;
  }
  dao_err_clear(&stPerr);
  ePrc = dao_card_parse(pstLib->pcRoot, pcPath, pcBuf, &stCard, &stPerr);
  dm_free(pcBuf);

  if (DAO_ERR_OK == ePrc)
  {
    const dao_card_st *pstEx = NULL;
    if ((DAO_LAYER_NONE == stCard.eLayer) && (DM_FALSE == stCard.bLegacy))
    {
      dao__add_pseudo(pstLib, pcPath, stCard.pcId);
      dao_card_free(&stCard);
      return DAO_ERR_OK;
    }
    pstEx = dao__lib_rb_find(pstCtx, stCard.pcId);
    if (NULL != pstEx)
    {
      dao__add_duplicate(pstLib, stCard.pcId, pstEx->pcRelPath, stCard.pcRelPath);
      dao_card_free(&stCard);
      return DAO_ERR_OK;
    }
    if (pstLib->uLen == pstLib->uCap)
    {
      size_t uNewCap = (0u != pstLib->uCap) ? (pstLib->uCap * 2u) : 64u;
      dao_card_st *pstNew = (dao_card_st *)dao_mem_realloc(
          pstLib->pstCards, uNewCap * sizeof(dao_card_st), DAO_MEM_TAG_CARD);
      if (NULL == pstNew)
      {
        dao_card_free(&stCard);
        return DAO_ERR_IO;
      }
      pstLib->pstCards = pstNew;
      pstLib->uCap = uNewCap;
    }
    pstLib->pstCards[pstLib->uLen] = stCard;
    dao__lib_rb_insert(pstCtx, (uint32)pstLib->uLen);
    pstLib->uLen++;
  }
  else if (DAO_ERR_NOT_FOUND == ePrc)
  {
    bool_t bReadme = (0 == dao_strcasecmp(pcName, "README.md")) ? DM_TRUE : DM_FALSE;
    dao__add_skipped(pstLib, pcPath,
                     (DM_TRUE == bReadme) ? "README file (not a card)"
                                          : "no frontmatter (reference doc)",
                     DM_TRUE);
  }
  else
  {
    dao__add_skipped(pstLib, pcPath, ('\0' != stPerr.acMessage[0]) ? stPerr.acMessage : "bad card",
                     DM_FALSE);
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__walk_cards_dir(dm_io dao__lib_load_ctx_st *pstCtx,
                                           dm_in const char *pcDir, dm_in bool_t bIsQiLayer,
                                           dm_in size_t uDepth)
{
  dao_lib_st *pstLib = pstCtx->pstLib;
  dao__entlist_st stList;
  dao_sb_st stChild;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (uDepth >= DAO__LIB_MAX_DEPTH)
  {
    return DAO_ERR_OK;
  }
  memset(&stList, 0, sizeof(stList));
  if (DM_OK != dao_plat_scandir(pcDir, dao__collect_ent_cb, &stList))
  {
    dao__entlist_free(&stList);
    return DAO_ERR_OK;
  }
  dao_sb_init(&stChild);
  for (uIdx = 0u; (uIdx < stList.uLen) && (DAO_ERR_OK == eRc); uIdx++)
  {
    const char *pcName = stList.pstItems[uIdx].pcName;
    int iType = stList.pstItems[uIdx].iType;
    if (DAO_DIRENT_LINK == iType)
    {
      continue;
    }
    (void)dao_plat_path_join(&stChild, pcDir, pcName);
    if (DAO_DIRENT_DIR == iType)
    {
      if ((DM_TRUE == dao__skip_card_dir(pcName)) ||
          (DM_TRUE == dao__is_program_dir(stChild.pcData)))
      {
        continue;
      }
      /* Bucket A-8: qi/{public,protected,private}/<subdir>
       * 视作文档/工具子目录，只探测伪卡头不入有效卡库 */
      if ((DM_TRUE == bIsQiLayer) && (uDepth >= 1u))
      {
        dao__probe_pseudo_dir(pstLib, stChild.pcData, uDepth + 1u);
        continue;
      }
      eRc = dao__walk_cards_dir(pstCtx, stChild.pcData, bIsQiLayer, uDepth + 1u);
    }
    else if ((DAO_DIRENT_FILE == iType) && (DM_TRUE == dao__has_md_ext(pcName)))
    {
      eRc = dao__load_one_md(pstCtx, stChild.pcData, pcName);
    }
  }
  dao_sb_free(&stChild);
  dao__entlist_free(&stList);
  return eRc;
}

static void dao__push_layer_subdirs(dm_in const char *pcBase, dm_io dao_sv_st *pstDirs)
{
  static const char *const s_apcLayers[5] = {"dao", "fa", "shu", "qi", "shi"};
  dao_sb_st stPath;
  size_t uIdx = 0u;

  dao_sb_init(&stPath);
  for (uIdx = 0u; uIdx < 5u; uIdx++)
  {
    if ((DAO_ERR_OK == dao_plat_path_join(&stPath, pcBase, s_apcLayers[uIdx])) &&
        (DM_TRUE == dao_plat_path_is_dir(stPath.pcData)))
    {
      (void)dao_sv_push(pstDirs, stPath.pcData);
    }
  }
  dao_sb_free(&stPath);
  return;
}

static bool_t dao__dir_is_qi(dm_in const char *pcDir)
{
  const char *pcLast = dao_path_last_sep(pcDir);
  const char *pcSeg = (NULL != pcLast) ? (pcLast + 1u) : pcDir;
  return (0 == strcmp(pcSeg, "qi")) ? DM_TRUE : DM_FALSE;
}

static int dao__collect_flow_dirs_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  if ((DAO_DIRENT_DIR == iType) && (DM_FALSE == dao__skip_card_dir(pcName)) &&
      (DAO_LAYER_NONE == dao_layer_parse(pcName)))
  {
    (void)dao_sv_push((dao_sv_st *)pvUser, pcName);
  }
  return 0;
}

dao_err_code_et dao_lib_load(dm_in const char *pcRoot, dm_in const char *pcFlow,
                             dm_out dao_lib_st *pstOut, dm_out dao_error_st *pstErr)
{
  dao_sb_st stReal;
  dao_sb_st stTmp;
  dao_sv_st stScanDirs;
  bool_t bHasTi = DM_FALSE;
  bool_t bHasYong = DM_FALSE;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  memset(pstOut, 0, sizeof(*pstOut));
  dao_sb_init(&stReal);
  dao_sb_init(&stTmp);
  dao_sv_init(&stScanDirs);

  if ((DAO_ERR_OK != dao_plat_path_realpath(pcRoot, &stReal)) ||
      (DM_FALSE == dao_plat_path_is_dir(stReal.pcData)))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "repo root not found: %s",
                      (NULL != pcRoot) ? pcRoot : "");
    goto done;
  }
  pstOut->pcRoot = dao_strdup_tag(stReal.pcData, DAO_MEM_TAG_CARD);
  if ((NULL != pcFlow) && ('\0' != pcFlow[0]))
  {
    pstOut->pcFlow = dao_strdup_tag(pcFlow, DAO_MEM_TAG_CARD);
  }

  bHasTi = ((DAO_ERR_OK == dao_plat_path_join(&stTmp, stReal.pcData, "ti")) &&
            (DM_TRUE == dao_plat_path_is_dir(stTmp.pcData)))
               ? DM_TRUE
               : DM_FALSE;
  bHasYong = ((DAO_ERR_OK == dao_plat_path_join(&stTmp, stReal.pcData, "yong")) &&
              (DM_TRUE == dao_plat_path_is_dir(stTmp.pcData)))
                 ? DM_TRUE
                 : DM_FALSE;

  if ((DM_TRUE == bHasTi) || (DM_TRUE == bHasYong))
  {
    if (DM_TRUE == bHasTi)
    {
      (void)dao_plat_path_join(&stTmp, stReal.pcData, "ti");
      dao__push_layer_subdirs(stTmp.pcData, &stScanDirs);
    }
    if ((NULL != pcFlow) && ('\0' != pcFlow[0]))
    {
      if ((NULL != strchr(pcFlow, '/')) || (NULL != strchr(pcFlow, '\\')) || ('.' == pcFlow[0]))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "invalid flow name: %s", pcFlow);
        goto done;
      }
      if (0 != strcmp(pcFlow, "ti"))
      {
        dao_sb_clear(&stTmp);
        (void)dao_sb_appendf(&stTmp, "%s/yong/%s", stReal.pcData, pcFlow);
        if (DM_FALSE == dao_plat_path_is_dir(stTmp.pcData))
        {
          eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "flow directory not found: %s", stTmp.pcData);
          goto done;
        }
        dao__push_layer_subdirs(stTmp.pcData, &stScanDirs);
      }
    }
    else if (DM_TRUE == bHasYong)
    {
      dao_sb_st stYong;
      dao_sv_st stFlows;
      dao_sb_init(&stYong);
      dao_sv_init(&stFlows);
      (void)dao_plat_path_join(&stYong, stReal.pcData, "yong");
      dao__push_layer_subdirs(stYong.pcData, &stScanDirs);
      (void)dao_plat_scandir(stYong.pcData, dao__collect_flow_dirs_cb, &stFlows);
      dao_sv_sort(&stFlows);
      for (uIdx = 0u; uIdx < stFlows.uLen; uIdx++)
      {
        (void)dao_plat_path_join(&stTmp, stYong.pcData, stFlows.ppcItems[uIdx]);
        dao__push_layer_subdirs(stTmp.pcData, &stScanDirs);
      }
      dao_sv_free(&stFlows);
      dao_sb_free(&stYong);
    }
  }
  else
  {
    dao__push_layer_subdirs(stReal.pcData, &stScanDirs);
    if (0u == stScanDirs.uLen)
    {
      (void)dao_sv_push(&stScanDirs, stReal.pcData);
    }
  }

  {
    dao__lib_load_ctx_st stLoadCtx;
    memset(&stLoadCtx, 0, sizeof(stLoadCtx));
    stLoadCtx.pstLib = pstOut;
    for (uIdx = 0u; (uIdx < stScanDirs.uLen) && (DAO_ERR_OK == eRc); uIdx++)
    {
      bool_t bQi = dao__dir_is_qi(stScanDirs.ppcItems[uIdx]);
      eRc = dao__walk_cards_dir(&stLoadCtx, stScanDirs.ppcItems[uIdx], bQi, 0u);
    }
    if (DAO_ERR_OK == eRc)
    {
      dao__lib_emit_sorted_order(&stLoadCtx);
    }
    dao__lib_rb_pool_free(&stLoadCtx);
  }

done:
  dao_sv_free(&stScanDirs);
  dao_sb_free(&stTmp);
  dao_sb_free(&stReal);
  if (DAO_ERR_OK != eRc)
  {
    dao_lib_free(pstOut);
  }
  return eRc;
}

const dao_card_st *dao_lib_get(dm_in const dao_lib_st *pstLib, dm_in const char *pcId)
{
  size_t uIdx = 0u;

  if ((NULL == pstLib) || (NULL == pcId) || (0u == pstLib->uLen))
  {
    return NULL;
  }
  if ((NULL != pstLib->pu32IdOrder) && (pstLib->uIdOrderLen == pstLib->uLen))
  {
    size_t uLo = 0u;
    size_t uHi = pstLib->uLen;
    while (uLo < uHi)
    {
      size_t uMid = uLo + ((uHi - uLo) >> 1u);
      const dao_card_st *pstC = &pstLib->pstCards[pstLib->pu32IdOrder[uMid]];
      int iCmp = strcmp(pcId, pstC->pcId);
      if (0 == iCmp)
      {
        return pstC;
      }
      if (iCmp < 0)
      {
        uHi = uMid;
      }
      else
      {
        uLo = uMid + 1u;
      }
    }
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    if (0 == strcmp(pstLib->pstCards[uIdx].pcId, pcId))
    {
      return &pstLib->pstCards[uIdx];
    }
  }
  return NULL;
}

size_t dao_lib_children_count(dm_in const dao_lib_st *pstLib, dm_in const char *pcId)
{
  size_t uIdx = 0u;
  size_t uCount = 0u;

  if ((NULL == pstLib) || (NULL == pcId))
  {
    return 0u;
  }
  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    if (DM_TRUE == dao_sv_contains(&pstLib->pstCards[uIdx].stParents, pcId))
    {
      uCount++;
    }
  }
  return uCount;
}

/* ==========================================================================
 * DAO-191: 天然大类槽位（[gate].modality_slots <= 5）与卡头 modality_slot 校验
 * ========================================================================== */

static void dao__ms_push_issue(dm_io dao_check_report_st *pstRep, dm_in const char *pcCid,
                               dm_in const char *pcPath, dm_in const char *pcMsg)
{
  dao_issue_st *pstIt = NULL;
  if (NULL == pstRep) return;
  if (pstRep->uLen == pstRep->uCap)
  {
    size_t uNC = (0u != pstRep->uCap) ? (pstRep->uCap * 2u) : 16u;
    dao_issue_st *pstNew = (dao_issue_st *)dao_mem_realloc(
        pstRep->pstItems, uNC * sizeof(dao_issue_st), DAO_MEM_TAG_CARD);
    if (NULL == pstNew) return;
    pstRep->pstItems = pstNew;
    pstRep->uCap = uNC;
  }
  pstIt = &pstRep->pstItems[pstRep->uLen++];
  pstIt->eLevel = DAO_LVL_ERROR;
  pstIt->pcCardId = dao_strdup_tag((NULL != pcCid) ? pcCid : "", DAO_MEM_TAG_CARD);
  pstIt->pcPath = dao_strdup_tag((NULL != pcPath) ? pcPath : "", DAO_MEM_TAG_CARD);
  pstIt->pcMessage = dao_strdup_tag((NULL != pcMsg) ? pcMsg : "", DAO_MEM_TAG_CARD);
  pstRep->uErrors++;
}

static bool_t dao__ms_slug_ok(dm_in const char *pcSlug)
{
  size_t uL = (NULL != pcSlug) ? strlen(pcSlug) : 0u;
  if ((uL < 2u) || (uL > 24u) || (pcSlug[0] < 'a') || (pcSlug[0] > 'z')) return DM_FALSE;
  for (size_t uI = 1u; uI < uL; uI++)
  {
    char c = pcSlug[uI];
    if (!(((c >= 'a') && (c <= 'z')) || ((c >= '0') && (c <= '9')) || ('_' == c))) return DM_FALSE;
  }
  return DM_TRUE;
}

static bool_t dao__ms_parse_toml_slots(dm_in const char *pcAbsCfg, dm_out dao_sv_st *pstOut)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  bool_t bFound = DM_FALSE;
  bool_t bInGate = DM_FALSE;

  if ((NULL == pcAbsCfg) || (DM_FALSE == dao_plat_path_is_file(pcAbsCfg)) ||
      (DM_OK != dm_fs_read_file(pcAbsCfg, 262144u, &pcRaw, &uLen)) || (NULL == pcRaw))
  {
    return DM_FALSE;
  }
  for (const char *pcC = pcRaw; '\0' != *pcC;)
  {
    const char *pcNl = strchr(pcC, '\n');
    const char *pcS = pcC;
    size_t uLL = (NULL != pcNl) ? (size_t)(pcNl - pcC) : strlen(pcC);

    while ((uLL > 0u) && ((' ' == *pcS) || ('\t' == *pcS) || ('\r' == *pcS)))
    {
      pcS++;
      uLL--;
    }
    if ((uLL > 0u) && ('[' == pcS[0]))
    {
      bInGate = ((uLL >= 6u) && (0 == strncmp(pcS, "[gate]", 6u))) ? DM_TRUE : DM_FALSE;
    }
    else if ((DM_TRUE == bInGate) && (uLL >= 14u) && (0 == strncmp(pcS, "modality_slots", 14u)))
    {
      const char *pcLb = (const char *)memchr(pcS, '[', uLL);
      const char *pcRb =
          (NULL != pcLb) ? (const char *)memchr(pcLb, ']', uLL - (size_t)(pcLb - pcS)) : NULL;
      if ((NULL != pcLb) && (NULL != pcRb))
      {
        const char *pcP = pcLb + 1;
        bFound = DM_TRUE;
        while (pcP < pcRb)
        {
          while ((pcP < pcRb) && ((' ' == *pcP) || ('\t' == *pcP) || (',' == *pcP)))
          {
            pcP++;
          }
          if ((pcP < pcRb) && (('"' == *pcP) || ('\'' == *pcP)))
          {
            char cQ = *pcP++;
            const char *pcSt = pcP;
            char acTmp[64];
            size_t uTL = 0u;
            while ((pcP < pcRb) && (cQ != *pcP))
            {
              pcP++;
            }
            uTL = ((size_t)(pcP - pcSt) < 63u) ? (size_t)(pcP - pcSt) : 63u;
            memcpy(acTmp, pcSt, uTL);
            acTmp[uTL] = '\0';
            (void)dao_sv_push(pstOut, acTmp);
            if (pcP < pcRb)
            {
              pcP++;
            }
          }
          else if (pcP < pcRb)
          {
            pcP++;
          }
        }
        break;
      }
    }
    pcC = (NULL != pcNl) ? (pcNl + 1) : (pcC + strlen(pcC));
  }
  dm_free(pcRaw);
  return bFound;
}

dao_err_code_et dao_lib_load_modality_slots(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                            dm_out dao_sv_st *pstOutSlots,
                                            dm_out size_t *puOutRawCount,
                                            dm_io dao_check_report_st *pstOutRep)
{
  dao_sv_st stRaw;
  dao_sb_st stCfg;
  dao_sb_st stRel;
  dao_sb_st stMsg;
  bool_t bFound = DM_FALSE;

  if ((NULL == pcRoot) || (NULL == pstOutSlots))
  {
    return DAO_ERR_ARGS;
  }
  dao_sv_init(&stRaw);
  dao_sb_init(&stCfg);
  dao_sb_init(&stRel);
  dao_sb_init(&stMsg);
  if ((NULL != pcFlow) && ('\0' != pcFlow[0]) && (0 != strcmp(pcFlow, "ti")))
  {
    (void)dao_sb_appendf(&stRel, "yong/%s/config.toml", pcFlow);
    (void)dao_plat_path_join(&stCfg, pcRoot, stRel.pcData);
    bFound = dao__ms_parse_toml_slots(stCfg.pcData, &stRaw);
  }
  if (DM_FALSE == bFound)
  {
    dao_sb_clear(&stRel);
    dao_sb_clear(&stCfg);
    (void)dao_sb_append(&stRel, "ti/config.toml");
    (void)dao_plat_path_join(&stCfg, pcRoot, "ti/config.toml");
    bFound = dao__ms_parse_toml_slots(stCfg.pcData, &stRaw);
  }
  if (NULL != puOutRawCount)
  {
    *puOutRawCount = stRaw.uLen;
  }
  if (DM_FALSE == bFound)
  {
    (void)dao_sv_push(pstOutSlots, "general");
  }
  else
  {
    if (stRaw.uLen > 5u)
    {
      (void)dao_sb_appendf(
          &stMsg, "MODALITY_SLOTS_OVERFLOW: [gate].modality_slots count %zu exceeds max 5",
          stRaw.uLen);
      dao__ms_push_issue(pstOutRep, "modality_slots", stRel.pcData, stMsg.pcData);
    }
    for (size_t uI = 0u; uI < stRaw.uLen; uI++)
    {
      const char *pcSl = stRaw.ppcItems[uI];
      if ((DM_FALSE == dao__ms_slug_ok(pcSl)) || (DM_TRUE == dao_sv_contains(pstOutSlots, pcSl)))
      {
        dao_sb_clear(&stMsg);
        (void)dao_sb_appendf(&stMsg, "MODALITY_SLOT_INVALID: invalid or duplicate slot '%s'", pcSl);
        dao__ms_push_issue(pstOutRep, "modality_slots", stRel.pcData, stMsg.pcData);
      }
      else
      {
        (void)dao_sv_push(pstOutSlots, pcSl);
      }
    }
  }
  dao_sb_free(&stMsg);
  dao_sb_free(&stRel);
  dao_sb_free(&stCfg);
  dao_sv_free(&stRaw);
  return DAO_ERR_OK;
}

static void dao__ms_push_trimmed(dm_in const char *pcStr, dm_in size_t uLen,
                                 dm_io dao_sv_st *pstOut)
{
  char acBuf[64];
  size_t uN = (uLen < 63u) ? uLen : 63u;

  if (0u == uN)
  {
    return;
  }
  memcpy(acBuf, pcStr, uN);
  acBuf[uN] = '\0';
  (void)dao_sv_push(pstOut, acBuf);
}

static void dao__ms_extract_card_slots(dm_in const char *pcFm, dm_io dao_sv_st *pstOut)
{
  bool_t bInList = DM_FALSE;

  if ((NULL == pcFm) || ('\0' == pcFm[0]))
  {
    return;
  }
  for (const char *pcC = pcFm; '\0' != *pcC;)
  {
    const char *pcNl = strchr(pcC, '\n');
    const char *pcS = pcC;
    size_t uLL = (NULL != pcNl) ? (size_t)(pcNl - pcC) : strlen(pcC);

    while ((uLL > 0u) &&
           (('\r' == pcS[uLL - 1u]) || (' ' == pcS[uLL - 1u]) || ('\t' == pcS[uLL - 1u])))
    {
      uLL--;
    }
    if (DM_TRUE == bInList)
    {
      const char *pcT = pcS;
      size_t uTL = uLL;
      while ((uTL > 0u) && ((' ' == *pcT) || ('\t' == *pcT)))
      {
        pcT++;
        uTL--;
      }
      if ((uTL >= 2u) && ('-' == pcT[0]) && (' ' == pcT[1]))
      {
        pcT += 2;
        uTL -= 2u;
        while ((uTL > 0u) && ((' ' == *pcT) || ('"' == *pcT) || ('\'' == *pcT)))
        {
          pcT++;
          uTL--;
        }
        while ((uTL > 0u) &&
               ((' ' == pcT[uTL - 1u]) || ('"' == pcT[uTL - 1u]) || ('\'' == pcT[uTL - 1u])))
        {
          uTL--;
        }
        dao__ms_push_trimmed(pcT, uTL, pstOut);
      }
      else
      {
        bInList = DM_FALSE;
      }
    }
    if ((DM_FALSE == bInList) && (uLL >= 14u) && (0 == strncmp(pcS, "modality_slot:", 14u)))
    {
      const char *pcV = pcS + 14;
      size_t uVL = uLL - 14u;
      while ((uVL > 0u) && ((' ' == *pcV) || ('\t' == *pcV)))
      {
        pcV++;
        uVL--;
      }
      if (0u == uVL)
      {
        bInList = DM_TRUE;
      }
      else if (('[' == pcV[0]) && (uVL >= 2u) && (']' == pcV[uVL - 1u]))
      {
        const char *pcP = pcV + 1;
        const char *pcE = pcV + uVL - 1;
        while (pcP < pcE)
        {
          const char *pcSt = NULL;
          size_t uN = 0u;
          while ((pcP < pcE) &&
                 ((' ' == *pcP) || (',' == *pcP) || ('"' == *pcP) || ('\'' == *pcP)))
          {
            pcP++;
          }
          pcSt = pcP;
          while ((pcP < pcE) && (',' != *pcP) && ('"' != *pcP) && ('\'' != *pcP))
          {
            pcP++;
          }
          uN = (size_t)(pcP - pcSt);
          while ((uN > 0u) && (' ' == pcSt[uN - 1u]))
          {
            uN--;
          }
          dao__ms_push_trimmed(pcSt, uN, pstOut);
          if (pcP < pcE)
          {
            pcP++;
          }
        }
      }
      else
      {
        while ((uVL > 0u) && (('"' == *pcV) || ('\'' == *pcV)))
        {
          pcV++;
          uVL--;
        }
        while ((uVL > 0u) && (('"' == pcV[uVL - 1u]) || ('\'' == pcV[uVL - 1u])))
        {
          uVL--;
        }
        dao__ms_push_trimmed(pcV, uVL, pstOut);
      }
    }
    pcC = (NULL != pcNl) ? (pcNl + 1) : (pcC + strlen(pcC));
  }
}

void dao_lib_check_modality_slots(dm_in const dao_lib_st *pstLib,
                                  dm_io dao_check_report_st *pstOutRep)
{
  dao_sv_st stSlots;
  dao_sv_st stCardSlots;
  dao_sb_st stMsg;
  size_t uRaw = 0u;

  if ((NULL == pstLib) || (NULL == pstLib->pcRoot) || (NULL == pstOutRep))
  {
    return;
  }
  dao_sv_init(&stSlots);
  dao_sv_init(&stCardSlots);
  dao_sb_init(&stMsg);
  (void)dao_lib_load_modality_slots(pstLib->pcRoot, pstLib->pcFlow, &stSlots, &uRaw, pstOutRep);
  for (size_t uI = 0u; uI < pstLib->uLen; uI++)
  {
    const dao_card_st *pstC = &pstLib->pstCards[uI];
    dao_sv_free(&stCardSlots);
    dao_sv_init(&stCardSlots);
    dao__ms_extract_card_slots(pstC->pcRawFrontmatter, &stCardSlots);
    for (size_t uK = 0u; uK < stCardSlots.uLen; uK++)
    {
      const char *pcSl = stCardSlots.ppcItems[uK];
      if ((0 != strcmp(pcSl, "all")) && (DM_FALSE == dao_sv_contains(&stSlots, pcSl)))
      {
        dao_sb_clear(&stMsg);
        (void)dao_sb_appendf(
            &stMsg,
            "MODALITY_SLOT_INVALID: card modality_slot '%s' not in declared [gate].modality_slots",
            pcSl);
        dao__ms_push_issue(pstOutRep, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
      }
    }
  }
  dao_sb_free(&stMsg);
  dao_sv_free(&stCardSlots);
  dao_sv_free(&stSlots);
}
