/**
 ******************************************************************************
 * @file    vid_blacklist.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   模块 2：DM <dm/rbtree.h> 256 槽块池禁用源素材与动作黑名单（零容忍）。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <ctype.h>  /* isspace */
#include <string.h> /* strcmp / strlen / strchr / strncmp */

/* ==========================================================================
 * 1. 红黑树 256 槽稳态块池（节点指针永不失效，零单节点碎片分配）
 * ========================================================================== */

void dv_bl_init(dm_out dv_blacklist_st *pstBl)
{
  if (NULL != pstBl)
  {
    pstBl->stSrcRoot.pstNode = NULL;
    pstBl->stActRoot.pstNode = NULL;
    pstBl->pstChunks = NULL;
    pstBl->uSrcCount = 0u;
    pstBl->uActCount = 0u;
  }
  return;
}

void dv_bl_free(dm_io dv_blacklist_st *pstBl)
{
  dv_bl_chunk_st *pstCur = NULL;

  if (NULL == pstBl)
  {
    return;
  }
  pstCur = pstBl->pstChunks;
  while (NULL != pstCur)
  {
    dv_bl_chunk_st *pstNext = pstCur->pstNext;
    size_t uI = 0u;
    for (uI = 0u; uI < pstCur->uUsed; uI++)
    {
      dv_mem_free(pstCur->astSlots[uI].pcKey);
    }
    dv_mem_free(pstCur);
    pstCur = pstNext;
  }
  pstBl->stSrcRoot.pstNode = NULL;
  pstBl->stActRoot.pstNode = NULL;
  pstBl->pstChunks = NULL;
  pstBl->uSrcCount = 0u;
  pstBl->uActCount = 0u;
  return;
}

static dv_bl_node_st *dv__bl_alloc_node(dm_io dv_blacklist_st *pstBl, dm_in const char *pcKey)
{
  dv_bl_chunk_st *pstCk = pstBl->pstChunks;
  dv_bl_node_st *pstNode = NULL;

  if ((NULL == pstCk) || (pstCk->uUsed >= 256u))
  {
    pstCk = (dv_bl_chunk_st *)dv_mem_calloc(1u, sizeof(dv_bl_chunk_st), DV_MEM_TAG_BLACKLIST);
    if (NULL == pstCk)
    {
      return NULL;
    }
    pstCk->pstNext = pstBl->pstChunks;
    pstBl->pstChunks = pstCk;
  }
  pstNode = &pstCk->astSlots[pstCk->uUsed];
  pstNode->pcKey = dv_strdup(pcKey, DV_MEM_TAG_BLACKLIST);
  if (NULL == pstNode->pcKey)
  {
    return NULL;
  }
  pstCk->uUsed++;
  DM_RB_CLEAR_NODE(&pstNode->stRb);
  return pstNode;
}

static dv_err_code_et dv__bl_insert(dm_io dv_blacklist_st *pstBl, dm_io dm_rb_root_st *pstRoot,
                                    dm_in const char *pcKey, dm_io size_t *puCount)
{
  dm_rb_node_st **ppstLink = &pstRoot->pstNode;
  dm_rb_node_st *pstParent = NULL;
  dv_bl_node_st *pstNew = NULL;

  if ((NULL == pcKey) || ('\0' == pcKey[0]))
  {
    return DV_ERR_OK;
  }
  while (NULL != *ppstLink)
  {
    const dv_bl_node_st *pstCur = DM_RB_ENTRY(*ppstLink, dv_bl_node_st, stRb);
    int iCmp = strcmp(pcKey, pstCur->pcKey);
    pstParent = *ppstLink;
    if (iCmp < 0)
    {
      ppstLink = &(*ppstLink)->pstLeft;
    }
    else if (iCmp > 0)
    {
      ppstLink = &(*ppstLink)->pstRight;
    }
    else
    {
      return DV_ERR_OK;
    }
  }
  pstNew = dv__bl_alloc_node(pstBl, pcKey);
  if (NULL == pstNew)
  {
    return DV_ERR_IO;
  }
  dm_rb_link_node(&pstNew->stRb, pstParent, ppstLink);
  dm_rb_insert_color(&pstNew->stRb, pstRoot);
  (*puCount)++;
  return DV_ERR_OK;
}

static bool_t dv__bl_find_exact(dm_in const dm_rb_root_st *pstRoot, dm_in const char *pcKey)
{
  const dm_rb_node_st *pstCur = (NULL != pstRoot) ? pstRoot->pstNode : NULL;

  if ((NULL == pcKey) || ('\0' == pcKey[0]))
  {
    return DM_FALSE;
  }
  while (NULL != pstCur)
  {
    const dv_bl_node_st *pstN = DM_RB_ENTRY(pstCur, dv_bl_node_st, stRb);
    int iCmp = strcmp(pcKey, pstN->pcKey);
    if (iCmp < 0)
    {
      pstCur = pstCur->pstLeft;
    }
    else if (iCmp > 0)
    {
      pstCur = pstCur->pstRight;
    }
    else
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dv__bl_match_tree(dm_in const dm_rb_root_st *pstRoot, dm_in const char *pcVal)
{
  const char *pcBase = NULL;
  const char *pcDot = NULL;

  if ((NULL == pstRoot) || (NULL == pcVal) || ('\0' == pcVal[0]))
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dv__bl_find_exact(pstRoot, pcVal))
  {
    return DM_TRUE;
  }
  pcBase = dv_plat_path_basename(pcVal);
  if ((pcBase != pcVal) && (DM_TRUE == dv__bl_find_exact(pstRoot, pcBase)))
  {
    return DM_TRUE;
  }
  pcDot = strrchr(pcBase, '.');
  if ((NULL != pcDot) && (pcDot > pcBase))
  {
    dv_sb_st stStem;
    bool_t bHit = DM_FALSE;
    dv_sb_init(&stStem);
    (void)dv_sb_append_n(&stStem, pcBase, (size_t)(pcDot - pcBase));
    bHit = dv__bl_find_exact(pstRoot, stStem.pcData);
    dv_sb_free(&stStem);
    if (DM_TRUE == bHit)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

bool_t dv_bl_hit_source(dm_in const dv_blacklist_st *pstBl, dm_in const char *pcVal)
{
  return (NULL != pstBl) ? dv__bl_match_tree(&pstBl->stSrcRoot, pcVal) : DM_FALSE;
}

bool_t dv_bl_hit_action(dm_in const dv_blacklist_st *pstBl, dm_in const char *pcVal)
{
  return (NULL != pstBl) ? dv__bl_match_tree(&pstBl->stActRoot, pcVal) : DM_FALSE;
}

/* ==========================================================================
 * 2. 加载 JSON / 纯文本黑名单文件
 * ========================================================================== */

static dv_err_code_et dv__bl_load_json(dm_io dv_blacklist_st *pstBl, dm_in const dv_json_st *pstDoc,
                                       dm_out dv_error_st *pstErr)
{
  const dv_json_st *pstIds = dv_json_obj_get(pstDoc, "blocked_ids");
  const dv_json_st *pstActs = dv_json_obj_get(pstDoc, "blocked_actions");
  const dv_json_st *pstItems = dv_json_obj_get(pstDoc, "items");
  size_t uI = 0u;

  if (DV_JSON_OBJ != pstDoc->eType)
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "blacklist json must be an object");
  }
  if ((NULL != pstIds) && (DV_JSON_ARR == pstIds->eType))
  {
    for (uI = 0u; uI < pstIds->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstIt = pstIds->u.stArr.ppstItems[uI];
      if ((NULL != pstIt) && (DV_JSON_STR == pstIt->eType))
      {
        (void)dv__bl_insert(pstBl, &pstBl->stSrcRoot, pstIt->u.pcStr, &pstBl->uSrcCount);
      }
    }
  }
  if ((NULL != pstActs) && (DV_JSON_ARR == pstActs->eType))
  {
    for (uI = 0u; uI < pstActs->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstIt = pstActs->u.stArr.ppstItems[uI];
      if ((NULL != pstIt) && (DV_JSON_STR == pstIt->eType))
      {
        (void)dv__bl_insert(pstBl, &pstBl->stActRoot, pstIt->u.pcStr, &pstBl->uActCount);
      }
    }
  }
  if ((NULL != pstItems) && (DV_JSON_ARR == pstItems->eType))
  {
    for (uI = 0u; uI < pstItems->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstIt = pstItems->u.stArr.ppstItems[uI];
      const char *pcId =
          (NULL != pstIt)
              ? ((DV_JSON_STR == pstIt->eType) ? pstIt->u.pcStr : dv_jget_str(pstIt, "id"))
              : NULL;
      if ((NULL != pcId) && ('\0' != pcId[0]))
      {
        (void)dv__bl_insert(pstBl, &pstBl->stSrcRoot, pcId, &pstBl->uSrcCount);
      }
    }
  }
  return DV_ERR_OK;
}

static dv_err_code_et dv__bl_load_text(dm_io dv_blacklist_st *pstBl, dm_in const char *pcText)
{
  const char *pcCur = pcText;

  while ('\0' != *pcCur)
  {
    const char *pcEnd = pcCur;
    const char *pcS = NULL;
    const char *pcE = NULL;
    dv_sb_st stLine;

    while (('\0' != *pcEnd) && ('\n' != *pcEnd))
    {
      pcEnd++;
    }
    pcS = pcCur;
    pcE = pcEnd;
    while ((pcS < pcE) && (0 != isspace((unsigned char)*pcS)))
    {
      pcS++;
    }
    while ((pcE > pcS) && (0 != isspace((unsigned char)*(pcE - 1))))
    {
      pcE--;
    }
    if ((pcS < pcE) && ('#' != *pcS))
    {
      dv_sb_init(&stLine);
      (void)dv_sb_append_n(&stLine, pcS, (size_t)(pcE - pcS));
      if (0 == strncmp(stLine.pcData, "action:", 7u))
      {
        (void)dv__bl_insert(pstBl, &pstBl->stActRoot, stLine.pcData + 7, &pstBl->uActCount);
      }
      else
      {
        (void)dv__bl_insert(pstBl, &pstBl->stSrcRoot, stLine.pcData, &pstBl->uSrcCount);
        (void)dv__bl_insert(pstBl, &pstBl->stActRoot, stLine.pcData, &pstBl->uActCount);
      }
      dv_sb_free(&stLine);
    }
    pcCur = ('\n' == *pcEnd) ? (pcEnd + 1) : pcEnd;
  }
  return DV_ERR_OK;
}

dv_err_code_et dv_bl_load_file(dm_io dv_blacklist_st *pstBl, dm_in const char *pcPath,
                               dm_out dv_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  const char *pcStart = NULL;
  dv_err_code_et eRc = dv_plat_read_file(pcPath, DV_MAX_SMALL_BYTES, &pcRaw, &uLen, pstErr);

  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  pcStart = pcRaw;
  if ((uLen >= 3u) && ('\xef' == pcStart[0]) && ('\xbb' == pcStart[1]) && ('\xbf' == pcStart[2]))
  {
    pcStart += 3;
  }
  while (('\0' != *pcStart) && (0 != isspace((unsigned char)*pcStart)))
  {
    pcStart++;
  }
  if ('{' == *pcStart)
  {
    dv_json_st *pstDoc = NULL;
    eRc = dv_json_parse(pcStart, &pstDoc, pstErr);
    if (DV_ERR_OK == eRc)
    {
      eRc = dv__bl_load_json(pstBl, pstDoc, pstErr);
      dv_json_free(pstDoc);
    }
  }
  else
  {
    eRc = dv__bl_load_text(pstBl, pcStart);
  }
  dv_plat_free_file_buf(pcRaw);
  return eRc;
}

/* ==========================================================================
 * 3. 目标 JSON 扫描（EDL segs[] + 选镜表 clips[] / items[]）
 * ========================================================================== */

static void dv__bl_check_item_fields(dm_in const dv_blacklist_st *pstBl,
                                     dm_in const dv_json_st *pstItem,
                                     dm_in const char *const *ppcFields, dm_in size_t uFields,
                                     dm_io dv_json_st *pstFindings)
{
  const char *pcP = dv_jget_str(pstItem, "p");
  double dT0 = 0.0;
  char acTc[24];
  size_t uF = 0u;

  (void)dv_jget_num(pstItem, "t0", &dT0);
  dv_format_tc(dT0, acTc);
  for (uF = 0u; uF < uFields; uF++)
  {
    const char *pcVal = dv_jget_str(pstItem, ppcFields[uF]);
    bool_t bHit = DM_FALSE;
    if ((NULL == pcVal) || ('\0' == pcVal[0]))
    {
      continue;
    }
    if (0 == strcmp(ppcFields[uF], "ar"))
    {
      bHit = dv_bl_hit_action(pstBl, pcVal);
    }
    else
    {
      bHit = dv_bl_hit_source(pstBl, pcVal);
    }
    if (DM_TRUE == bHit)
    {
      dv_json_st *pstHit = dv_json_new_obj();
      dv_jset_str(pstHit, "code", "BLACKLIST_HIT");
      dv_jset_str(pstHit, "level", "error");
      dv_jset_str(pstHit, "id", pcVal);
      dv_jset_str(pstHit, "field", ppcFields[uF]);
      dv_jset_str(pstHit, "p", (NULL != pcP) ? pcP : "");
      dv_jset_str(pstHit, "tc", acTc);
      (void)dv_json_arr_push(pstFindings, pstHit);
    }
  }
  return;
}

dv_err_code_et dv_bl_scan_json(dm_in const dv_blacklist_st *pstBl, dm_in const dv_json_st *pstDoc,
                               dm_io dv_json_st *pstFindings, dm_out size_t *puHitsOut)
{
  static const char *const s_apcSegFields[5] = {"src", "src_orig", "ref", "ar", "md5"};
  static const char *const s_apcClipFields[4] = {"id", "source_id", "src", "asset_id"};
  const dv_json_st *pstArr = NULL;
  size_t uBefore = pstFindings->u.stArr.uLen;
  size_t uI = 0u;

  if (NULL != puHitsOut)
  {
    *puHitsOut = 0u;
  }
  if ((NULL == pstBl) || (NULL == pstDoc) || (DV_JSON_OBJ != pstDoc->eType))
  {
    return DV_ERR_OK;
  }
  pstArr = dv_json_obj_get(pstDoc, "segs");
  if ((NULL != pstArr) && (DV_JSON_ARR == pstArr->eType))
  {
    for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
      if ((NULL != pstIt) && (DV_JSON_OBJ == pstIt->eType))
      {
        dv__bl_check_item_fields(pstBl, pstIt, s_apcSegFields, 5u, pstFindings);
      }
    }
  }
  pstArr = dv_json_obj_get(pstDoc, "clips");
  if (NULL == pstArr)
  {
    pstArr = dv_json_obj_get(pstDoc, "items");
  }
  if ((NULL != pstArr) && (DV_JSON_ARR == pstArr->eType))
  {
    for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
    {
      const dv_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
      if ((NULL != pstIt) && (DV_JSON_OBJ == pstIt->eType))
      {
        dv__bl_check_item_fields(pstBl, pstIt, s_apcClipFields, 4u, pstFindings);
      }
    }
  }
  if (NULL != puHitsOut)
  {
    *puHitsOut = pstFindings->u.stArr.uLen - uBefore;
  }
  return DV_ERR_OK;
}

dv_err_code_et dv_mod_blacklist(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                                dm_out dv_error_st *pstErr)
{
  const char *pcBlPath = dv_jget_str(pstArgs, "blacklist");
  const char *pcTarget = dv_jget_str(pstArgs, "target");
  dv_blacklist_st stBl;
  dv_json_st *pstDoc = NULL;
  dv_json_st *pstFindings = NULL;
  dv_json_st *pstOut = NULL;
  size_t uHits = 0u;
  dv_err_code_et eRc = DV_ERR_OK;

  if (NULL == pcTarget)
  {
    pcTarget = dv_jget_str(pstArgs, "edl");
  }
  if ((NULL == pcBlPath) || ('\0' == pcBlPath[0]) || (NULL == pcTarget) || ('\0' == pcTarget[0]))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS,
                      "blacklist requires 'blacklist' and 'target' (or 'edl')");
  }
  dv_bl_init(&stBl);
  eRc = dv_bl_load_file(&stBl, pcBlPath, pstErr);
  if (DV_ERR_OK != eRc)
  {
    dv_bl_free(&stBl);
    return eRc;
  }
  eRc = dv_json_parse_file(pcTarget, DV_MAX_EDL_BYTES, &pstDoc, pstErr);
  if (DV_ERR_OK != eRc)
  {
    dv_bl_free(&stBl);
    return eRc;
  }
  pstFindings = dv_json_new_arr();
  (void)dv_bl_scan_json(&stBl, pstDoc, pstFindings, &uHits);
  dv_json_free(pstDoc);
  pstOut = dv_json_new_obj();
  dv_jset_bool(pstOut, "pass", (0u == uHits) ? DM_TRUE : DM_FALSE);
  dv_jset_int(pstOut, "hits", (int64)uHits);
  dv_jset_int(pstOut, "loaded_sources", (int64)stBl.uSrcCount);
  dv_jset_int(pstOut, "loaded_actions", (int64)stBl.uActCount);
  (void)dv_json_obj_set(pstOut, "findings", pstFindings);
  dv_bl_free(&stBl);
  *ppstOut = pstOut;
  return (0u == uHits) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
}
