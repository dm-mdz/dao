/**
 ******************************************************************************
 * @file    dao_check.c
 * @author  dao
 * @version 0.2.0
 * @brief   v5 卡库结构校验 + Bucket A-2（体积/单主 parent/qi 级联）+ Bucket
 * A-8（公卡防泄/伪卡头）。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <ctype.h>  /* isspace */
#include <string.h> /* memcmp / memcpy / memset / strchr / strcmp / strlen / strncmp / strstr */

#define DAO_MAX_CASCADE_DEPTH 32u
#define DAO_ALWAYS_ON_TI_BUDGET_BYTES ((size_t)32768u)
#define DAO_ALWAYS_ON_FLOW_BUDGET_BYTES ((size_t)32768u)

void dao_check_report_free(dm_io dao_check_report_st *pstRep)
{
  size_t uIdx = 0u;

  if (NULL == pstRep)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstRep->uLen; uIdx++)
  {
    dao_mem_free(pstRep->pstItems[uIdx].pcCardId);
    dao_mem_free(pstRep->pstItems[uIdx].pcPath);
    dao_mem_free(pstRep->pstItems[uIdx].pcMessage);
  }
  dao_mem_free(pstRep->pstItems);
  memset(pstRep, 0, sizeof(*pstRep));
  return;
}

static void dao__push_issue(dm_io dao_check_report_st *pstRep, dm_in dao_level_et eLvl,
                            dm_in const char *pcCid, dm_in const char *pcPath,
                            dm_in const char *pcMsg)
{
  dao_issue_st *pstIt = NULL;

  if (pstRep->uLen == pstRep->uCap)
  {
    size_t uNewCap = (0u != pstRep->uCap) ? (pstRep->uCap * 2u) : 16u;
    dao_issue_st *pstNew = (dao_issue_st *)dao_mem_realloc(
        pstRep->pstItems, uNewCap * sizeof(dao_issue_st), DAO_MEM_TAG_CARD);
    if (NULL == pstNew)
    {
      return;
    }
    pstRep->pstItems = pstNew;
    pstRep->uCap = uNewCap;
  }
  pstIt = &pstRep->pstItems[pstRep->uLen++];
  pstIt->eLevel = eLvl;
  pstIt->pcCardId = dao_strdup_tag((NULL != pcCid) ? pcCid : "", DAO_MEM_TAG_CARD);
  pstIt->pcPath = dao_strdup_tag((NULL != pcPath) ? pcPath : "", DAO_MEM_TAG_CARD);
  pstIt->pcMessage = dao_strdup_tag((NULL != pcMsg) ? pcMsg : "", DAO_MEM_TAG_CARD);
  if (DAO_LVL_ERROR == eLvl)
  {
    pstRep->uErrors++;
  }
  else if (DAO_LVL_WARN == eLvl)
  {
    pstRep->uWarns++;
  }
  else if (DAO_LVL_INFO == eLvl)
  {
    pstRep->uInfos++;
  }
  else
  {
    pstRep->uImports++;
  }
  return;
}

static bool_t dao__valid_card_id(dm_in const char *pcId)
{
  size_t uLen = strlen(pcId);
  size_t uIdx = 0u;

  if ((uLen < 2u) || (uLen > 80u) || (pcId[0] < 'a') || (pcId[0] > 'z') ||
      ('-' == pcId[uLen - 1u]) || (NULL != strstr(pcId, "--")))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    char cCh = pcId[uIdx];
    bool_t bOk = (((cCh >= 'a') && (cCh <= 'z')) || ((cCh >= '0') && (cCh <= '9')) ||
                  ('-' == cCh) || ('_' == cCh))
                     ? DM_TRUE
                     : DM_FALSE;
    if (DM_FALSE == bOk)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__id_has_second_ti(dm_in const char *pcId)
{
  const char *pcDash = strchr(pcId, '-');
  if (NULL == pcDash)
  {
    return DM_FALSE;
  }
  pcDash++;
  return ((0 == strncmp(pcDash, "ti-", 3u)) || (0 == strcmp(pcDash, "ti"))) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__id_has_any_ti_seg(dm_in const char *pcId)
{
  const char *pcDash = strchr(pcId, '-');
  while (NULL != pcDash)
  {
    pcDash++;
    if ((0 == strncmp(pcDash, "ti-", 3u)) || (0 == strcmp(pcDash, "ti")))
    {
      return DM_TRUE;
    }
    pcDash = strchr(pcDash, '-');
  }
  return DM_FALSE;
}

static bool_t dao__dfs_cycle(dm_in const dao_lib_st *pstLib, dm_in const char *pcCur,
                             dm_in const char *pcStart, dm_io dao_sv_st *pstSeen,
                             dm_io dao_sv_st *pstPath)
{
  const dao_card_st *pstCard = dao_lib_get(pstLib, pcCur);
  size_t uIdx = 0u;

  if (NULL == pstCard)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstCard->stParents.uLen; uIdx++)
  {
    const char *pcPar = pstCard->stParents.ppcItems[uIdx];
    if (0 == strcmp(pcPar, pcStart))
    {
      (void)dao_sv_push(pstPath, pcPar);
      return DM_TRUE;
    }
    if (DM_TRUE == dao_sv_contains(pstSeen, pcPar))
    {
      continue;
    }
    (void)dao_sv_push(pstSeen, pcPar);
    (void)dao_sv_push(pstPath, pcPar);
    if (DM_TRUE == dao__dfs_cycle(pstLib, pcPar, pcStart, pstSeen, pstPath))
    {
      return DM_TRUE;
    }
    dao_mem_free(pstPath->ppcItems[--pstPath->uLen]);
  }
  return DM_FALSE;
}

static size_t dao__calc_cascade_dfs(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstCur,
                                    dm_io dao_sv_st *pstPath, dm_in size_t uDepth)
{
  size_t uMaxParent = 0u;
  size_t uIdx = 0u;

  if ((NULL == pstLib) || (NULL == pstCur) || (uDepth >= DAO_MAX_CASCADE_DEPTH))
  {
    return 0u;
  }
  if (DM_TRUE == dao_sv_contains(pstPath, pstCur->pcId))
  {
    return 0u;
  }
  if (DAO_ERR_OK != dao_sv_push(pstPath, pstCur->pcId))
  {
    return pstCur->uFileBytes;
  }

  for (uIdx = 0u; uIdx < pstCur->stParents.uLen; uIdx++)
  {
    const dao_card_st *pstPar = dao_lib_get(pstLib, pstCur->stParents.ppcItems[uIdx]);
    size_t uSub = 0u;
    if ((NULL == pstPar) || (DM_TRUE == dao_sv_contains(pstPath, pstPar->pcId)))
    {
      continue;
    }
    uSub = dao__calc_cascade_dfs(pstLib, pstPar, pstPath, uDepth + 1u);
    if (uSub > uMaxParent)
    {
      uMaxParent = uSub;
    }
  }

  dao_mem_free(pstPath->ppcItems[--pstPath->uLen]);
  return pstCur->uFileBytes + uMaxParent;
}

/* Bucket A-2 / DAO-035: 递归遍历 qi 卡片所有父链，取所有合法单链中的最大总字节数（防环、防栈溢出） */
static size_t dao__calc_cascade_bytes(dm_in const dao_lib_st *pstLib,
                                      dm_in const dao_card_st *pstStart)
{
  dao_sv_st stPath;
  size_t uMax = 0u;

  if ((NULL == pstLib) || (NULL == pstStart))
  {
    return 0u;
  }
  dao_sv_init(&stPath);
  uMax = dao__calc_cascade_dfs(pstLib, pstStart, &stPath, 0u);
  dao_sv_free(&stPath);
  return uMax;
}

/* 检查势层子目录合规性：0=合法新目录，1=旧目录过渡警告，2=违规散卡或未知子目录 */
static int dao__shi_vis_subdir_status(dm_in const char *pcRelPath, dm_in const char *pcVisSeg,
                                      dm_in bool_t bIsTi)
{
  const char *pcCur = pcRelPath;
  size_t uVisLen = (NULL != pcVisSeg) ? strlen(pcVisSeg) : 0u;
  bool_t bPrevShi = DM_FALSE;

  if ((NULL == pcCur) || (0u == uVisLen))
  {
    return 0;
  }
  while ('\0' != *pcCur)
  {
    const char *pcSeg = NULL;
    size_t uLen = 0u;

    while (('/' == *pcCur) || ('\\' == *pcCur))
    {
      pcCur++;
    }
    if ('\0' == *pcCur)
    {
      break;
    }
    pcSeg = pcCur;
    while (('\0' != *pcCur) && ('/' != *pcCur) && ('\\' != *pcCur))
    {
      pcCur++;
    }
    uLen = (size_t)(pcCur - pcSeg);
    if ((DM_TRUE == bPrevShi) && (uVisLen == uLen) && (0 == memcmp(pcSeg, pcVisSeg, uVisLen)))
    {
      const char *pcNext = pcCur;
      const char *pcSub = NULL;
      size_t uSubLen = 0u;
      const char *pcAfterSub = NULL;

      while (('/' == *pcNext) || ('\\' == *pcNext))
      {
        pcNext++;
      }
      if ('\0' == *pcNext)
      {
        return 0;
      }
      pcSub = pcNext;
      while (('\0' != *pcNext) && ('/' != *pcNext) && ('\\' != *pcNext))
      {
        pcNext++;
      }
      uSubLen = (size_t)(pcNext - pcSub);
      pcAfterSub = pcNext;
      while (('/' == *pcAfterSub) || ('\\' == *pcAfterSub))
      {
        pcAfterSub++;
      }
      if ('\0' == *pcAfterSub)
      {
        /* 体层允许薄主控总入口 ti/shi/public/shi-ti-lead.md 放在根目录 */
        if ((DM_TRUE == bIsTi) && (14u == uSubLen) &&
            (0 == memcmp(pcSub, "shi-ti-lead.md", 14u)))
        {
          return 0;
        }
        return 2;
      }
      if (DM_TRUE == bIsTi)
      {
        if (((5u == uSubLen) && (0 == memcmp(pcSub, "entry", 5u))) ||
            ((4u == uSubLen) && (0 == memcmp(pcSub, "base", 4u))) ||
            ((6u == uSubLen) && (0 == memcmp(pcSub, "update", 6u))) ||
            ((4u == uSubLen) && (0 == memcmp(pcSub, "pack", 4u))) ||
            ((7u == uSubLen) && (0 == memcmp(pcSub, "harness", 7u))) ||
            ((3u == uSubLen) && (0 == memcmp(pcSub, "tmp", 3u))))
        {
          return 0;
        }
      }
      else
      {
        if (((8u == uSubLen) && (0 == memcmp(pcSub, "workflow", 8u))) ||
            ((4u == uSubLen) && (0 == memcmp(pcSub, "pack", 4u))) ||
            ((3u == uSubLen) && (0 == memcmp(pcSub, "tmp", 3u))))
        {
          return 0;
        }
      }
      if (((6u == uSubLen) && (0 == memcmp(pcSub, "common", 6u))) ||
          ((3u == uSubLen) && (0 == memcmp(pcSub, "bot", 3u))) ||
          ((5u == uSubLen) && (0 == memcmp(pcSub, "agent", 5u))))
      {
        return 1;
      }
      return 2;
    }
    bPrevShi = ((3u == uLen) && (0 == memcmp(pcSeg, "shi", 3u))) ? DM_TRUE : DM_FALSE;
  }
  return 0;
}

static bool_t dao__is_shi_sub_path(dm_in const char *pcRelPath, dm_in const char *pcSubName,
                                   dm_in size_t uSubLen)
{
  const char *pcCur = pcRelPath;
  bool_t bPrevShi = DM_FALSE;
  bool_t bPrevShiVis = DM_FALSE;

  if (NULL == pcCur)
  {
    return DM_FALSE;
  }
  while ('\0' != *pcCur)
  {
    const char *pcSeg = NULL;
    size_t uLen = 0u;

    while (('/' == *pcCur) || ('\\' == *pcCur))
    {
      pcCur++;
    }
    if ('\0' == *pcCur)
    {
      break;
    }
    pcSeg = pcCur;
    while (('\0' != *pcCur) && ('/' != *pcCur) && ('\\' != *pcCur))
    {
      pcCur++;
    }
    uLen = (size_t)(pcCur - pcSeg);
    if ((DM_TRUE == bPrevShiVis) && (uSubLen == uLen) && (0 == memcmp(pcSeg, pcSubName, uSubLen)))
    {
      const char *pcAfter = pcCur;
      while (('/' == *pcAfter) || ('\\' == *pcAfter))
      {
        pcAfter++;
      }
      if ('\0' != *pcAfter)
      {
        return DM_TRUE;
      }
    }
    bPrevShiVis = ((DM_TRUE == bPrevShi) &&
                   (((6u == uLen) && (0 == memcmp(pcSeg, "public", 6u))) ||
                    ((9u == uLen) && (0 == memcmp(pcSeg, "protected", 9u))) ||
                    ((7u == uLen) && (0 == memcmp(pcSeg, "private", 7u)))))
                      ? DM_TRUE
                      : DM_FALSE;
    bPrevShi = ((3u == uLen) && (0 == memcmp(pcSeg, "shi", 3u))) ? DM_TRUE : DM_FALSE;
  }
  return DM_FALSE;
}

/* 判断相对路径是否属于业务流偏好包目录（shi/{public,protected,private}/pack/） */
static bool_t dao__is_pack_path(dm_in const char *pcRelPath)
{
  return dao__is_shi_sub_path(pcRelPath, "pack", 4u);
}

/* 判断相对路径是否属于体层宿主适配包目录（ti/shi/{public,protected,private}/harness/） */
static bool_t dao__is_harness_path(dm_in const char *pcRelPath)
{
  return dao__is_shi_sub_path(pcRelPath, "harness", 7u);
}

static bool_t dao__is_pack_card(dm_in const dao_card_st *pstC)
{
  return ((NULL != pstC) && (DAO_DOMAIN_YONG == pstC->u8Domain) &&
          (DAO_LAYER_SHI == pstC->eDirLayer) && (DM_TRUE == dao__is_pack_path(pstC->pcRelPath)))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_harness_card(dm_in const dao_card_st *pstC)
{
  return ((NULL != pstC) && (DAO_DOMAIN_TI == pstC->u8Domain) &&
          (DAO_LAYER_SHI == pstC->eDirLayer) && (DM_TRUE == dao__is_harness_path(pstC->pcRelPath)))
             ? DM_TRUE
             : DM_FALSE;
}

void dao_check_card_size_limits(dm_in const dao_card_st *pstCard,
                                dm_in const dao_cfg_cards_st *pstRules,
                                dm_out dao_card_size_limits_st *pstOut)
{
  size_t uFallbackWarn = (NULL != pstRules) ? pstRules->uWarnBytes : 10240u;
  size_t uFallbackSplit = (NULL != pstRules) ? pstRules->uSplitBytes : 12288u;

  memset(pstOut, 0, sizeof(*pstOut));
  pstOut->pcKind = "card";
  pstOut->uWarnBytes = uFallbackWarn;
  pstOut->uSplitBytes = uFallbackSplit;
  pstOut->uProseWarnBytes = 0u;

  if ((NULL == pstCard) || (NULL == pstRules))
  {
    return;
  }

  switch (pstCard->eLayer)
  {
  case DAO_LAYER_DAO:
    pstOut->pcKind = "dao";
    pstOut->uWarnBytes = (pstRules->uDaoWarnBytes > 0u) ? pstRules->uDaoWarnBytes : uFallbackWarn;
    pstOut->uSplitBytes =
        (pstRules->uDaoSplitBytes > 0u) ? pstRules->uDaoSplitBytes : uFallbackSplit;
    break;
  case DAO_LAYER_FA:
    pstOut->pcKind = "fa";
    pstOut->uWarnBytes = (pstRules->uFaWarnBytes > 0u) ? pstRules->uFaWarnBytes : uFallbackWarn;
    pstOut->uSplitBytes =
        (pstRules->uFaSplitBytes > 0u) ? pstRules->uFaSplitBytes : uFallbackSplit;
    break;
  case DAO_LAYER_SHU:
    pstOut->pcKind = "shu";
    pstOut->uWarnBytes = (pstRules->uShuWarnBytes > 0u) ? pstRules->uShuWarnBytes : uFallbackWarn;
    pstOut->uSplitBytes =
        (pstRules->uShuSplitBytes > 0u) ? pstRules->uShuSplitBytes : uFallbackSplit;
    break;
  case DAO_LAYER_QI:
    pstOut->pcKind = "qi";
    pstOut->uWarnBytes = (pstRules->uQiWarnBytes > 0u) ? pstRules->uQiWarnBytes : uFallbackWarn;
    pstOut->uSplitBytes =
        (pstRules->uQiSplitBytes > 0u) ? pstRules->uQiSplitBytes : uFallbackSplit;
    break;
  case DAO_LAYER_SHI:
    if ((DM_TRUE == dao__is_pack_card(pstCard)) || (DM_TRUE == dao__is_harness_card(pstCard)))
    {
      pstOut->pcKind = "shi_pack";
      pstOut->uWarnBytes =
          (pstRules->uShiPackWarnBytes > 0u) ? pstRules->uShiPackWarnBytes : uFallbackWarn;
      pstOut->uSplitBytes =
          (pstRules->uShiPackSplitBytes > 0u) ? pstRules->uShiPackSplitBytes : uFallbackSplit;
    }
    else
    {
      pstOut->pcKind = "shi_flow";
      pstOut->uWarnBytes =
          (pstRules->uShiFlowWarnBytes > 0u) ? pstRules->uShiFlowWarnBytes : uFallbackWarn;
      pstOut->uSplitBytes =
          (pstRules->uShiFlowSplitBytes > 0u) ? pstRules->uShiFlowSplitBytes : uFallbackSplit;
      pstOut->uProseWarnBytes = pstRules->uShiFlowProseWarnBytes;
    }
    break;
  default:
    break;
  }
  return;
}

static bool_t dao__is_closing_fence(dm_in const char *pcTrim, dm_in size_t uTl, dm_in char cFence)
{
  size_t uIdx = 0u;

  if ((uTl < 3u) || (pcTrim[0] != cFence) || (pcTrim[1] != cFence) || (pcTrim[2] != cFence))
  {
    return DM_FALSE;
  }
  uIdx = 3u;
  while ((uIdx < uTl) && (pcTrim[uIdx] == cFence))
  {
    uIdx++;
  }
  while ((uIdx < uTl) && (0 != isspace((unsigned char)pcTrim[uIdx])))
  {
    uIdx++;
  }
  return (uIdx == uTl) ? DM_TRUE : DM_FALSE;
}

size_t dao_check_prose_bytes_excl_mermaid(dm_in const dao_card_st *pstCard)
{
  const char *pcCur = NULL;
  bool_t bInMermaid = DM_FALSE;
  char cOtherFence = '\0';
  size_t uBlockBytes = 0u;
  size_t uMermaidTotal = 0u;

  if (NULL == pstCard)
  {
    return 0u;
  }
  pcCur = (NULL != pstCard->pcBody) ? pstCard->pcBody : "";
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLineWithNl = (NULL != pcNl) ? (size_t)((pcNl - pcCur) + 1) : strlen(pcCur);
    size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : uLineWithNl;
    const char *pcTrim = pcCur;
    size_t uTl = 0u;

    while ((uLl > 0u) && ('\r' == pcCur[uLl - 1u]))
    {
      uLl--;
    }
    uTl = uLl;
    while ((uTl > 0u) && ((' ' == *pcTrim) || ('\t' == *pcTrim)))
    {
      pcTrim++;
      uTl--;
    }

    if (DM_TRUE == bInMermaid)
    {
      uBlockBytes += uLineWithNl;
      if (DM_TRUE == dao__is_closing_fence(pcTrim, uTl, '`'))
      {
        uMermaidTotal += uBlockBytes;
        uBlockBytes = 0u;
        bInMermaid = DM_FALSE;
      }
    }
    else if ('\0' != cOtherFence)
    {
      if (DM_TRUE == dao__is_closing_fence(pcTrim, uTl, cOtherFence))
      {
        cOtherFence = '\0';
      }
    }
    else if ((uTl >= 10u) && (0 == dao_strncasecmp(pcTrim, "```mermaid", 10u)) &&
             ((10u == uTl) || (0 != isspace((unsigned char)pcTrim[10]))))
    {
      bInMermaid = DM_TRUE;
      uBlockBytes = uLineWithNl;
    }
    else if ((uTl >= 3u) && ((('`' == pcTrim[0]) && ('`' == pcTrim[1]) && ('`' == pcTrim[2])) ||
                             (('~' == pcTrim[0]) && ('~' == pcTrim[1]) && ('~' == pcTrim[2]))))
    {
      cOtherFence = pcTrim[0];
    }

    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }

  {
    size_t uBodyBytes = (NULL != pstCard->pcBody) ? strlen(pstCard->pcBody) : 0u;
    return (uBodyBytes > uMermaidTotal) ? (uBodyBytes - uMermaidTotal) : 0u;
  }
}

/* 递归计算偏好包 parent 继承纯跳数（0=L0, 1=L1, 2=L2, >=3 违规 L3）；
 * 仅沿 parent: 链统计同属 pack/ 的祖先跳数，uses: 同层附属引用不计入深度；带路径栈防环。 */
static size_t dao__calc_pack_depth(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstC,
                                   dm_io dao_sv_st *pstPath)
{
  size_t uMax = 0u;
  size_t uIdx = 0u;

  if ((NULL == pstLib) || (NULL == pstC))
  {
    return 0u;
  }
  if (DM_TRUE == dao_sv_contains(pstPath, pstC->pcId))
  {
    return 0u;
  }
  if (DAO_ERR_OK != dao_sv_push(pstPath, pstC->pcId))
  {
    return 0u;
  }

  for (uIdx = 0u; uIdx < pstC->stParents.uLen; uIdx++)
  {
    const dao_card_st *pstPar = dao_lib_get(pstLib, pstC->stParents.ppcItems[uIdx]);
    size_t uCand = 0u;
    if (NULL == pstPar)
    {
      continue;
    }
    if ((DM_TRUE == dao__is_pack_card(pstPar)) &&
        (DM_FALSE == dao_sv_contains(pstPath, pstPar->pcId)))
    {
      uCand = dao__calc_pack_depth(pstLib, pstPar, pstPath) + 1u;
    }
    if (uCand > uMax)
    {
      uMax = uCand;
    }
  }
  dao_mem_free(pstPath->ppcItems[--pstPath->uLen]);
  return uMax;
}

/* 递归计算体层 Harness 适配包 parent 继承纯跳数（0=L0 default, 1=L1 platform, 2=L2 override, >=3 违规 L3） */
static size_t dao__calc_harness_depth(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstC,
                                      dm_io dao_sv_st *pstPath)
{
  size_t uMax = 0u;
  size_t uIdx = 0u;

  if ((NULL == pstLib) || (NULL == pstC))
  {
    return 0u;
  }
  if (DM_TRUE == dao_sv_contains(pstPath, pstC->pcId))
  {
    return 0u;
  }
  if (DAO_ERR_OK != dao_sv_push(pstPath, pstC->pcId))
  {
    return 0u;
  }

  for (uIdx = 0u; uIdx < pstC->stParents.uLen; uIdx++)
  {
    const dao_card_st *pstPar = dao_lib_get(pstLib, pstC->stParents.ppcItems[uIdx]);
    size_t uCand = 0u;
    if (NULL == pstPar)
    {
      continue;
    }
    if ((DM_TRUE == dao__is_harness_card(pstPar)) &&
        (DM_FALSE == dao_sv_contains(pstPath, pstPar->pcId)))
    {
      uCand = dao__calc_harness_depth(pstLib, pstPar, pstPath) + 1u;
    }
    if (uCand > uMax)
    {
      uMax = uCand;
    }
  }
  dao_mem_free(pstPath->ppcItems[--pstPath->uLen]);
  return uMax;
}

static void dao__check_card_header(dm_in const dao_card_st *pstC, dm_io dao_check_report_st *pstOut)
{
  dao_level_et eNewOnly = (DM_TRUE == pstC->bLegacy) ? DAO_LVL_IMPORT : DAO_LVL_ERROR;
  dao_level_et eBase = (DM_TRUE == pstC->bLegacy) ? DAO_LVL_WARN : DAO_LVL_ERROR;
  dao_sb_st stMsg;

  dao_sb_init(&stMsg);
  if (DM_FALSE == dao__valid_card_id(pstC->pcId))
  {
    dao__push_issue(pstOut, eBase, pstC->pcId, pstC->pcRelPath, "invalid card id format");
  }
  if (DAO_LAYER_NONE == pstC->eLayer)
  {
    dao__push_issue(pstOut, eBase, pstC->pcId, pstC->pcRelPath, "missing layer");
  }
  if ((NULL == pstC->pcTitle) || ('\0' == pstC->pcTitle[0]))
  {
    dao__push_issue(pstOut, eBase, pstC->pcId, pstC->pcRelPath, "missing title");
  }
  if ((NULL == pstC->pcUseWhen) || ('\0' == pstC->pcUseWhen[0]))
  {
    dao__push_issue(pstOut, eBase, pstC->pcId, pstC->pcRelPath, "missing use_when");
  }
  if ((NULL == pstC->pcNotWhen) || ('\0' == pstC->pcNotWhen[0]))
  {
    dao__push_issue(pstOut, eBase, pstC->pcId, pstC->pcRelPath, "missing not_when");
  }
  if (0u == pstC->stProblemTypes.uLen)
  {
    dao__push_issue(pstOut, eBase, pstC->pcId, pstC->pcRelPath, "missing problem_types");
  }
  if (DAO_LIFE_NONE == pstC->u32Lifecycle)
  {
    dao__push_issue(pstOut, eNewOnly, pstC->pcId, pstC->pcRelPath, "missing lifecycle");
  }
  if (DM_FALSE == pstC->bHasVersion)
  {
    dao__push_issue(pstOut, eBase, pstC->pcId, pstC->pcRelPath, "missing version");
  }
  if ((DAO_LAYER_NONE != pstC->eLayer) && (DAO_LAYER_NONE != pstC->eDirLayer) &&
      (pstC->eLayer != pstC->eDirLayer))
  {
    (void)dao_sb_appendf(&stMsg, "layer mismatch: header=%s dir=%s", dao_layer_dir(pstC->eLayer),
                         dao_layer_dir(pstC->eDirLayer));
    dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
  }
  if (DAO_LAYER_NONE != pstC->eLayer)
  {
    dao_sb_clear(&stMsg);
    (void)dao_sb_appendf(&stMsg, "%s-", dao_layer_dir(pstC->eLayer));
    if (0 != strncmp(pstC->pcId, stMsg.pcData, stMsg.uLen))
    {
      dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath,
                      "card id prefix does not match layer");
    }
    if ((DAO_DOMAIN_TI == pstC->u8Domain) && (DM_FALSE == dao__id_has_second_ti(pstC->pcId)))
    {
      dao__push_issue(pstOut, eNewOnly, pstC->pcId, pstC->pcRelPath,
                      "ti card id must include -ti-");
    }
    if ((DAO_DOMAIN_YONG == pstC->u8Domain) && (DM_TRUE == dao__id_has_any_ti_seg(pstC->pcId)))
    {
      dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath,
                      "yong card id must not include -ti-");
    }
  }
  if ((DAO_DOMAIN_TI == pstC->u8Domain) && (pstC->stRoles.uLen > 0u))
  {
    dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath,
                    "ti card must not set roles: (breaks cross-flow search visibility)");
  }
  if ((DAO_DOMAIN_YONG == pstC->u8Domain) && (DAO_LAYER_SHI == pstC->eDirLayer))
  {
    const char *pcVis = (2u == pstC->u8Visibility) ? "private"
                        : ((1u == pstC->u8Visibility) ? "protected" : "public");
    int iSub = dao__shi_vis_subdir_status(pstC->pcRelPath, pcVis, DM_FALSE);
    if (2 == iSub)
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg,
                           "business flow shi/%s card must reside under workflow/, pack/ "
                           "(legacy: common/, bot/, agent/; not root)",
                           pcVis);
      dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
    else if (1 == iSub)
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg,
                           "legacy shi/%s subdir (common/bot/agent); migrate to workflow/ or pack/",
                           pcVis);
      dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
  }
  else if ((DAO_DOMAIN_TI == pstC->u8Domain) && (DAO_LAYER_SHI == pstC->eDirLayer))
  {
    const char *pcVis = (2u == pstC->u8Visibility) ? "private"
                        : ((1u == pstC->u8Visibility) ? "protected" : "public");
    int iSub = dao__shi_vis_subdir_status(pstC->pcRelPath, pcVis, DM_TRUE);
    if (2 == iSub)
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg,
                           "ti shi/%s card must reside under entry/, base/, update/, pack/, "
                           "harness/ (or shi-ti-lead.md in public root)",
                           pcVis);
      dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
    else if (1 == iSub)
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg,
                           "legacy ti shi/%s subdir (common/bot/agent); migrate to entry/base/update/",
                           pcVis);
      dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
  }
  if (pstC->stGates.uLen > 0u)
  {
    dao_sv_st stSeenGates;
    size_t uG = 0u;
    dao_sv_init(&stSeenGates);
    for (uG = 0u; uG < pstC->stGates.uLen; uG++)
    {
      const char *pcG = pstC->stGates.ppcItems[uG];
      size_t uGl = (NULL != pcG) ? strlen(pcG) : 0u;
      bool_t bOk = ((uGl >= 1u) && (uGl <= 64u) &&
                    (((pcG[0] >= 'A') && (pcG[0] <= 'Z')) || ((pcG[0] >= 'a') && (pcG[0] <= 'z')) ||
                     ((pcG[0] >= '0') && (pcG[0] <= '9'))))
                       ? DM_TRUE
                       : DM_FALSE;
      size_t uK = 0u;
      for (uK = 1u; (DM_TRUE == bOk) && (uK < uGl); uK++)
      {
        char cCh = pcG[uK];
        if (!(((cCh >= 'A') && (cCh <= 'Z')) || ((cCh >= 'a') && (cCh <= 'z')) ||
              ((cCh >= '0') && (cCh <= '9')) || ('_' == cCh) || ('.' == cCh) || ('-' == cCh)))
        {
          bOk = DM_FALSE;
        }
      }
      if (DM_FALSE == bOk)
      {
        dao_sb_clear(&stMsg);
        (void)dao_sb_appendf(&stMsg, "invalid gate id '%s': must match [A-Za-z0-9][A-Za-z0-9_.-]{0,63}",
                             (NULL != pcG) ? pcG : "");
        dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
      }
      else if (DM_TRUE == dao_sv_contains(&stSeenGates, pcG))
      {
        dao_sb_clear(&stMsg);
        (void)dao_sb_appendf(&stMsg, "duplicate gate id: %s", pcG);
        dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
      }
      else
      {
        (void)dao_sv_push(&stSeenGates, pcG);
      }
    }
    dao_sv_free(&stSeenGates);
  }
  dao_sb_free(&stMsg);
  return;
}

static void dao__check_card_graph(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstC,
                                  dm_in const dao_cfg_cards_st *pstRules,
                                  dm_io dao_check_report_st *pstOut)
{
  dao_level_et eNewOnly = (DM_TRUE == pstC->bLegacy) ? DAO_LVL_IMPORT : DAO_LVL_ERROR;
  dao_sb_st stMsg;
  dao_sv_st stSeen;
  dao_sv_st stPath;
  size_t uIdx = 0u;
  size_t uChildren = 0u;

  dao_sb_init(&stMsg);
  if ((DAO_LAYER_DAO == pstC->eLayer) && (pstC->stParents.uLen > 0u) && (DM_FALSE == pstC->bLegacy))
  {
    dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath,
                    "dao layer card must not have parent");
  }
  if ((0u == pstC->stParents.uLen) && (DAO_LAYER_NONE != pstC->eLayer) &&
      (DAO_LAYER_DAO != pstC->eLayer) && (DAO_LAYER_SHI != pstC->eLayer))
  {
    dao__push_issue(pstOut, eNewOnly, pstC->pcId, pstC->pcRelPath, "missing parent");
  }
  if (pstC->stParents.uLen > 1u)
  {
    (void)dao_sb_appendf(&stMsg, "multiple parents (%zu): single primary parent recommended",
                         pstC->stParents.uLen);
    dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
  }
  for (uIdx = 0u; uIdx < pstC->stParents.uLen; uIdx++)
  {
    const dao_card_st *pstPar = dao_lib_get(pstLib, pstC->stParents.ppcItems[uIdx]);
    dao_sb_clear(&stMsg);
    if (NULL == pstPar)
    {
      (void)dao_sb_appendf(&stMsg, "parent not found: %s", pstC->stParents.ppcItems[uIdx]);
      dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
    else
    {
      if ((DAO_LAYER_NONE != pstC->eLayer) && (DAO_LAYER_NONE != pstPar->eLayer) &&
          (DM_FALSE == dao_layer_allowed_parent(pstC->eLayer, pstPar->eLayer)))
      {
        (void)dao_sb_appendf(&stMsg, "invalid parent layer: %s (%s) -> %s (%s)", pstC->pcId,
                             dao_layer_dir(pstC->eLayer), pstPar->pcId,
                             dao_layer_dir(pstPar->eLayer));
        dao__push_issue(pstOut, eNewOnly, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
      }
      if (((DAO_DOMAIN_TI == pstC->u8Domain) && (DAO_DOMAIN_YONG == pstPar->u8Domain)) ||
          ((DAO_DOMAIN_YONG == pstC->u8Domain) && (DAO_DOMAIN_TI == pstPar->u8Domain)))
      {
        dao__push_issue(pstOut, eNewOnly, pstC->pcId, pstC->pcRelPath,
                        "ti and yong cards cannot cross-parent");
      }
    }
  }
  for (uIdx = 0u; uIdx < pstC->stUses.uLen; uIdx++)
  {
    if (NULL == dao_lib_get(pstLib, pstC->stUses.ppcItems[uIdx]))
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg, "uses target not found: %s", pstC->stUses.ppcItems[uIdx]);
      dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
  }
  for (uIdx = 0u; uIdx < pstC->stPinCards.uLen; uIdx++)
  {
    if (NULL == dao_lib_get(pstLib, pstC->stPinCards.ppcItems[uIdx]))
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg, "pin_cards target not found: %s",
                           pstC->stPinCards.ppcItems[uIdx]);
      dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
  }
  for (uIdx = 0u; uIdx < pstC->stMustRead.uLen; uIdx++)
  {
    if (NULL == dao_lib_get(pstLib, pstC->stMustRead.ppcItems[uIdx]))
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg, "must_read target not found: %s",
                           pstC->stMustRead.ppcItems[uIdx]);
      dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
  }

  dao_sv_init(&stSeen);
  dao_sv_init(&stPath);
  (void)dao_sv_push(&stPath, pstC->pcId);
  if (DM_TRUE == dao__dfs_cycle(pstLib, pstC->pcId, pstC->pcId, &stSeen, &stPath))
  {
    dao_sb_clear(&stMsg);
    (void)dao_sb_append(&stMsg, "parent cycle: ");
    for (uIdx = 0u; uIdx < stPath.uLen; uIdx++)
    {
      if (uIdx > 0u)
      {
        (void)dao_sb_append(&stMsg, " -> ");
      }
      (void)dao_sb_append(&stMsg, stPath.ppcItems[uIdx]);
    }
    dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
  }
  dao_sv_free(&stSeen);
  dao_sv_free(&stPath);

  uChildren = dao_lib_children_count(pstLib, pstC->pcId);
  if (uChildren > pstRules->uChildrenError)
  {
    dao_sb_clear(&stMsg);
    (void)dao_sb_appendf(&stMsg, "children count %zu exceeds error limit %zu", uChildren,
                         pstRules->uChildrenError);
    dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
  }
  else if (uChildren > pstRules->uChildrenWarn)
  {
    dao_sb_clear(&stMsg);
    (void)dao_sb_appendf(&stMsg, "children count %zu exceeds warn limit %zu", uChildren,
                         pstRules->uChildrenWarn);
    dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
  }

  /* Bucket A-2 / DAO-035: 按层体积阈值 + size_exempt 特例放行 + qi 级联预算 */
  {
    dao_card_size_limits_st stLim;
    dao_check_card_size_limits(pstC, pstRules, &stLim);
    if ((NULL != pstC->pcSizeExempt) && ('\0' != pstC->pcSizeExempt[0]))
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg, "size_exempt active (%s)", pstC->pcSizeExempt);
      dao__push_issue(pstOut, DAO_LVL_INFO, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
    else
    {
      if (pstC->uFileBytes > stLim.uSplitBytes)
      {
        dao_sb_clear(&stMsg);
        (void)dao_sb_appendf(&stMsg,
                             "card size %zu B exceeds %s split_bytes %zu B (suggest split)",
                             pstC->uFileBytes, stLim.pcKind, stLim.uSplitBytes);
        dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
      }
      else if (pstC->uFileBytes > stLim.uWarnBytes)
      {
        dao_sb_clear(&stMsg);
        (void)dao_sb_appendf(&stMsg, "card size %zu B exceeds %s warn_bytes %zu B",
                             pstC->uFileBytes, stLim.pcKind, stLim.uWarnBytes);
        dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
      }
      if (stLim.uProseWarnBytes > 0u)
      {
        size_t uProseBytes = dao_check_prose_bytes_excl_mermaid(pstC);
        if (uProseBytes > stLim.uProseWarnBytes)
        {
          dao_sb_clear(&stMsg);
          (void)dao_sb_appendf(&stMsg,
                               "card prose bytes (excl. mermaid) %zu B exceeds "
                               "shi_flow_prose_warn_bytes %zu B",
                               uProseBytes, stLim.uProseWarnBytes);
          dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
        }
      }
    }
  }
  if (DAO_LAYER_QI == pstC->eLayer)
  {
    size_t uCascade = dao__calc_cascade_bytes(pstLib, pstC);
    if (uCascade > pstRules->uCascadeMaxBytes)
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg, "qi cascade total %zu B exceeds cascade_max_bytes %zu B",
                           uCascade, pstRules->uCascadeMaxBytes);
      dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
  }
  /* 偏好包继承深度硬门禁：shi/{public,private}/pack/ 严格 <= 2 层（L0 公共默认包 -> L1 -> L2） */
  if (DM_TRUE == dao__is_pack_card(pstC))
  {
    dao_sv_st stPackPath;
    size_t uDepth = 0u;
    dao_sv_init(&stPackPath);
    uDepth = dao__calc_pack_depth(pstLib, pstC, &stPackPath);
    dao_sv_free(&stPackPath);
    if (uDepth > 2u)
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg,
                           "pack inheritance depth %zu exceeds max 2 (L0 public default -> L1 -> L2)",
                           uDepth);
      dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
  }
  /* 体层 Harness 适配包继承深度硬门禁：ti/shi/<vis>/harness/ 严格 <= 2 跳（L0 -> L1 -> L2） */
  if (DM_TRUE == dao__is_harness_card(pstC))
  {
    dao_sv_st stHarPath;
    size_t uDepth = 0u;
    dao_sv_init(&stHarPath);
    uDepth = dao__calc_harness_depth(pstLib, pstC, &stHarPath);
    dao_sv_free(&stHarPath);
    if (uDepth > 2u)
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(
          &stMsg,
          "harness inheritance depth %zu exceeds max 2 (L0 default -> L1 platform -> L2 override)",
          uDepth);
      dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
    }
  }
  dao_sb_free(&stMsg);
  return;
}

static size_t dao__first_bad_section(dm_in const dao_sv_st *pstSecs,
                                     dm_in const char *const *ppcReq, dm_out const char **ppcGot)
{
  size_t uExpect = 0u;
  size_t uSidx = 0u;

  *ppcGot = "";
  for (uSidx = 0u; (uSidx < pstSecs->uLen) && (uExpect < 8u); uSidx++)
  {
    const char *pcSec = pstSecs->ppcItems[uSidx];
    size_t uReqIdx = 0u;
    for (uReqIdx = 0u; uReqIdx < 8u; uReqIdx++)
    {
      if (0 != strcmp(pcSec, ppcReq[uReqIdx]))
      {
        continue;
      }
      if (uReqIdx == uExpect)
      {
        uExpect++;
        break;
      }
      *ppcGot = pcSec;
      return uExpect + 1u;
    }
  }
  return (uExpect < 8u) ? (uExpect + 1u) : 1u;
}

static bool_t dao__is_sku_ident_ch(dm_in unsigned char u8Ch)
{
  return (((u8Ch >= 'a') && (u8Ch <= 'z')) || ((u8Ch >= 'A') && (u8Ch <= 'Z')) ||
          ((u8Ch >= '0') && (u8Ch <= '9')) || ('-' == u8Ch) || ('_' == u8Ch))
             ? DM_TRUE
             : DM_FALSE;
}

static unsigned char dao__ascii_lower_ch(dm_in unsigned char u8Ch)
{
  return ((u8Ch >= 'A') && (u8Ch <= 'Z')) ? (unsigned char)(u8Ch + ('a' - 'A')) : u8Ch;
}

static const char *dao__find_model_sku_in_line(dm_in const char *pcLine, dm_in size_t uLen)
{
  static const char *const s_apcModelSkus[] = {
      "claude-3",    "claude-4",     "claude-sonnet", "claude-opus", "claude-haiku",
      "sonnet-4",    "opus-4",       "haiku-4",       "gpt-3.5",     "gpt-4",
      "gpt-5",       "gpt-6",        "o1-mini",       "o1-preview",  "o3-mini",
      "gemini-1.5",  "gemini-2",     "gemini-3",      "gemini-4",    "deepseek-v3",
      "deepseek-r1", "qwen2",        "qwen3",         "llama-3",     "llama-4"};
  size_t uT = 0u;

  for (uT = 0u; uT < (sizeof(s_apcModelSkus) / sizeof(s_apcModelSkus[0])); uT++)
  {
    const char *pcTok = s_apcModelSkus[uT];
    size_t uTokLen = strlen(pcTok);
    size_t uPos = 0u;

    if (uLen < uTokLen)
    {
      continue;
    }
    for (uPos = 0u; (uPos + uTokLen) <= uLen; uPos++)
    {
      size_t uK = 0u;
      bool_t bEq = DM_TRUE;

      if ((uPos > 0u) && (DM_TRUE == dao__is_sku_ident_ch((unsigned char)pcLine[uPos - 1u])))
      {
        continue;
      }
      for (uK = 0u; uK < uTokLen; uK++)
      {
        if (dao__ascii_lower_ch((unsigned char)pcLine[uPos + uK]) != (unsigned char)pcTok[uK])
        {
          bEq = DM_FALSE;
          break;
        }
      }
      if (DM_TRUE == bEq)
      {
        return pcTok;
      }
    }
  }
  return NULL;
}

static void dao__check_ti_model_neutrality(dm_in const dao_card_st *pstC,
                                           dm_io dao_check_report_st *pstOut)
{
  const char *apcHay[3];
  size_t uH = 0u;

  if ((DAO_DOMAIN_TI != pstC->u8Domain) || (0u != pstC->u8Visibility))
  {
    return;
  }
  apcHay[0] = pstC->pcRawFrontmatter;
  apcHay[1] = pstC->pcTitle;
  apcHay[2] = pstC->pcBody;
  for (uH = 0u; uH < 3u; uH++)
  {
    const char *pcCur = apcHay[uH];
    bool_t bTrackFence = (2u == uH) ? DM_TRUE : DM_FALSE;
    bool_t bInFence = DM_FALSE;

    if ((NULL == pcCur) || ('\0' == pcCur[0]))
    {
      continue;
    }
    while ('\0' != *pcCur)
    {
      const char *pcNl = strchr(pcCur, '\n');
      size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);

      if (DM_TRUE == bTrackFence)
      {
        size_t uLead = 0u;
        while ((uLead < uLl) && ((' ' == pcCur[uLead]) || ('\t' == pcCur[uLead])))
        {
          uLead++;
        }
        if (((uLl - uLead) >= 3u) && (0 == memcmp(pcCur + uLead, "```", 3u)))
        {
          bInFence = (DM_TRUE == bInFence) ? DM_FALSE : DM_TRUE;
          if (NULL == pcNl)
          {
            break;
          }
          pcCur = pcNl + 1u;
          continue;
        }
      }
      if (DM_FALSE == bInFence)
      {
        const char *pcHit = dao__find_model_sku_in_line(pcCur, uLl);
        if (NULL != pcHit)
        {
          dao_sb_st stMsg;
          dao_sb_init(&stMsg);
          (void)dao_sb_appendf(&stMsg,
                               "ti public card must stay model/vendor-neutral (found hardcoded "
                               "model SKU %s); select models dynamically by task "
                               "complexity/risk/quota",
                               pcHit);
          dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
          dao_sb_free(&stMsg);
          return;
        }
      }
      if (NULL == pcNl)
      {
        break;
      }
      pcCur = pcNl + 1u;
    }
  }
  return;
}

static void dao__check_card_body_and_hygiene(dm_in const dao_card_st *pstC,
                                             dm_in const dao_cfg_cards_st *pstRules,
                                             dm_in const dao_sv_st *pstPrivTerms,
                                             dm_io dao_check_report_st *pstOut)
{
  static const char *const s_apcReq[8] = {
      "\xe5\x8e\x9f\xe5\x88\x99",
      "\xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95",
      "AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84",
      "\xe5\x81\x9a\xe6\xb3\x95",
      "\xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd",
      "\xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b",
      ("\xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5"
       "\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86"),
      "\xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf"};
  dao_level_et eNewOnly = (DM_TRUE == pstC->bLegacy) ? DAO_LVL_IMPORT : DAO_LVL_ERROR;
  dao_sb_st stMsg;
  dao_sb_st stSnip;
  dao_sb_st stLine;
  size_t uMissing = 0u;
  size_t uIdx = 0u;
  const char *apcParts[3];
  bool_t bWarnPath = DM_FALSE;
  bool_t bErrSecret = DM_FALSE;
  bool_t bErrTerm = DM_FALSE;

  dao_sb_init(&stMsg);
  dao_sb_init(&stSnip);
  dao_sb_init(&stLine);

  if ((pstC->stPreconditions.uLen < pstRules->uPrecondMin) ||
      (pstC->stPreconditions.uLen > pstRules->uPrecondMax))
  {
    (void)dao_sb_appendf(&stMsg, "preconditions count %zu outside %zu-%zu",
                         pstC->stPreconditions.uLen, pstRules->uPrecondMin, pstRules->uPrecondMax);
    dao__push_issue(pstOut, eNewOnly, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
  }
  if ((pstC->stChecklist.uLen < pstRules->uChecklistMin) ||
      (pstC->stChecklist.uLen > pstRules->uChecklistMax))
  {
    dao_sb_clear(&stMsg);
    (void)dao_sb_appendf(&stMsg, "checklist count %zu outside %zu-%zu", pstC->stChecklist.uLen,
                         pstRules->uChecklistMin, pstRules->uChecklistMax);
    dao__push_issue(pstOut, eNewOnly, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
  }

  dao_sb_clear(&stMsg);
  for (uIdx = 0u; uIdx < 8u; uIdx++)
  {
    if (DM_FALSE == dao_sv_contains(&pstC->stSections, s_apcReq[uIdx]))
    {
      if (stMsg.uLen > 0u)
      {
        (void)dao_sb_append(&stMsg, ", ");
      }
      (void)dao_sb_append(&stMsg, s_apcReq[uIdx]);
      uMissing++;
    }
  }
  if (uMissing > 0u)
  {
    dao_sb_st stEm;
    dao_sb_init(&stEm);
    (void)dao_sb_appendf(&stEm, "missing required sections: %s", stMsg.pcData);
    dao__push_issue(pstOut, eNewOnly, pstC->pcId, pstC->pcRelPath, stEm.pcData);
    dao_sb_free(&stEm);
  }
  else if ((DM_FALSE == pstC->bSectionOrderOk) && (DAO_LAYER_QI != pstC->eLayer) &&
           (DAO_LAYER_SHI != pstC->eLayer))
  {
    const char *pcGot = "";
    size_t uBadSec = dao__first_bad_section(&pstC->stSections, s_apcReq, &pcGot);
    dao_sb_clear(&stMsg);
    (void)dao_sb_appendf(
        &stMsg, "required 8 sections out of order at section #%zu (expected '%s', got '%s')",
        uBadSec, s_apcReq[(uBadSec > 0u) ? (uBadSec - 1u) : 0u], pcGot);
    dao__push_issue(pstOut, eNewOnly, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
  }

  if (pstC->stUnknownKeys.uLen > 0u)
  {
    dao_sb_clear(&stMsg);
    (void)dao_sb_append(&stMsg, "unknown frontmatter keys: ");
    for (uIdx = 0u; uIdx < pstC->stUnknownKeys.uLen; uIdx++)
    {
      if (uIdx > 0u)
      {
        (void)dao_sb_append(&stMsg, ", ");
      }
      (void)dao_sb_append(&stMsg, pstC->stUnknownKeys.ppcItems[uIdx]);
    }
    dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
  }

  apcParts[0] = (NULL != pstC->pcRawFrontmatter) ? pstC->pcRawFrontmatter : "";
  apcParts[1] = (NULL != pstC->pcTitle) ? pstC->pcTitle : "";
  apcParts[2] = (NULL != pstC->pcBody) ? pstC->pcBody : "";
  for (uIdx = 0u; uIdx < 3u; uIdx++)
  {
    const char *pcCur = apcParts[uIdx];
    while ('\0' != *pcCur)
    {
      const char *pcNl = strchr(pcCur, '\n');
      size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
      dao_sb_clear(&stLine);
      if (DAO_ERR_OK == dao_sb_append_n(&stLine, pcCur, uLl))
      {
        const char *pcL = (NULL != stLine.pcData) ? stLine.pcData : "";
        if ((DM_FALSE == bWarnPath) && (0u == pstC->u8Visibility) &&
            (NULL != dao_scan_hard_path_rule(pcL, &stSnip)))
        {
          dao_sb_clear(&stMsg);
          (void)dao_sb_appendf(&stMsg, "public hardcoded path/IP detected: %s", stSnip.pcData);
          dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
          bWarnPath = DM_TRUE;
        }
        if ((DM_FALSE == bErrSecret) && (NULL != dao_scan_secret(pcL, &stSnip)))
        {
          dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath,
                          "suspected secret or private key detected");
          bErrSecret = DM_TRUE;
        }
        if ((DM_FALSE == bErrTerm) && (0u == pstC->u8Visibility) &&
            (DM_TRUE == dao_scan_private_terms(pcL, pstPrivTerms, &stSnip)))
        {
          dao_sb_clear(&stMsg);
          (void)dao_sb_appendf(&stMsg, "private term leaked in public card: %s", stSnip.pcData);
          dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
          bErrTerm = DM_TRUE;
        }
      }
      if (NULL == pcNl)
      {
        break;
      }
      pcCur = pcNl + 1u;
    }
  }
  /* 门禁 M2：体层非 harness 卡严禁硬编码具体外层编排平台工具名（botflow_*） */
  if ((DAO_DOMAIN_TI == pstC->u8Domain) && (DM_FALSE == dao__is_harness_card(pstC)))
  {
    static const char *const s_apcBotflowTools[] = {
        "botflow_task_",     "botflow_chat_",      "botflow_bot_",
        "botflow_worker_",   "botflow_sec_",       "botflow_proj_",
        "botflow_browser_",  "botflow_cu_",        "botflow_tool_term_",
        "botflow_request_user_interaction"};
    const char *apcHay[3];
    size_t uH = 0u;
    size_t uT = 0u;
    bool_t bHit = DM_FALSE;

    apcHay[0] = pstC->pcRawFrontmatter;
    apcHay[1] = pstC->pcTitle;
    apcHay[2] = pstC->pcBody;
    for (uH = 0u; (uH < 3u) && (DM_FALSE == bHit); uH++)
    {
      if ((NULL == apcHay[uH]) || ('\0' == apcHay[uH][0]))
      {
        continue;
      }
      for (uT = 0u; uT < (sizeof(s_apcBotflowTools) / sizeof(s_apcBotflowTools[0])); uT++)
      {
        if (NULL != strstr(apcHay[uH], s_apcBotflowTools[uT]))
        {
          dao_sb_clear(&stMsg);
          (void)dao_sb_appendf(&stMsg,
                               "non-harness ti card must stay harness-neutral (found %s); move "
                               "platform bindings to ti/shi/<vis>/harness/",
                               s_apcBotflowTools[uT]);
          dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
          bHit = DM_TRUE;
          break;
        }
      }
    }
  }
  /* 门禁 M3：体层公开卡严禁硬编码具体 LLM 厂商/模型 SKU（跳过围栏代码块） */
  dao__check_ti_model_neutrality(pstC, pstOut);
  dao_sb_free(&stLine);
  dao_sb_free(&stSnip);
  dao_sb_free(&stMsg);
  return;
}

static bool_t dao__is_mermaid_id_ch(dm_in unsigned char u8Ch)
{
  return (((u8Ch >= 'a') && (u8Ch <= 'z')) || ((u8Ch >= '0') && (u8Ch <= '9')) || ('-' == u8Ch) ||
          ('_' == u8Ch))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_mermaid_placeholder(dm_in const char *pcTok)
{
  size_t uLen = strlen(pcTok);

  if ((uLen < 6u) || (NULL != strstr(pcTok, "xxx")) || (NULL != strstr(pcTok, "example")) ||
      (NULL != strstr(pcTok, "placeholder")))
  {
    return DM_TRUE;
  }
  if ((0 == strcmp(pcTok, "dao-card")) || (0 == strcmp(pcTok, "fa-card")) ||
      (0 == strcmp(pcTok, "shu-card")) || (0 == strcmp(pcTok, "qi-card")) ||
      (0 == strcmp(pcTok, "shi-card")) || (0 == strcmp(pcTok, "dao-id")) ||
      (0 == strcmp(pcTok, "fa-id")) || (0 == strcmp(pcTok, "shu-id")) ||
      (0 == strcmp(pcTok, "qi-id")) || (0 == strcmp(pcTok, "shi-id")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static void dao__check_mermaid_card_refs(dm_in const dao_lib_st *pstLib,
                                         dm_in const dao_card_st *pstC,
                                         dm_io dao_check_report_st *pstOut)
{
  static const char *const s_apcPfx[5] = {"dao-", "fa-", "shu-", "qi-", "shi-"};
  const char *pcCur = (NULL != pstC->pcBody) ? pstC->pcBody : "";
  bool_t bInMermaid = DM_FALSE;
  dao_sv_st stChecked;
  dao_sb_st stMsg;

  if ('\0' == pcCur[0])
  {
    return;
  }
  dao_sv_init(&stChecked);
  dao_sb_init(&stMsg);

  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    const char *pcTrim = pcCur;
    size_t uTl = uLl;

    while ((uTl > 0u) && ((' ' == *pcTrim) || ('\t' == *pcTrim)))
    {
      pcTrim++;
      uTl--;
    }
    if ((DM_FALSE == bInMermaid) && (uTl >= 10u) && (0 == memcmp(pcTrim, "```mermaid", 10u)))
    {
      bInMermaid = DM_TRUE;
    }
    else if ((DM_TRUE == bInMermaid) && (uTl >= 3u) && (0 == memcmp(pcTrim, "```", 3u)))
    {
      bInMermaid = DM_FALSE;
    }
    else if (DM_TRUE == bInMermaid)
    {
      size_t uPos = 0u;
      while (uPos < uLl)
      {
        size_t uP = 0u;
        size_t uPfxLen = 0u;
        bool_t bBoundary =
            ((0u == uPos) ||
             ((DM_FALSE == dao__is_mermaid_id_ch((unsigned char)pcCur[uPos - 1u])) &&
              ('<' != pcCur[uPos - 1u]) && ('/' != pcCur[uPos - 1u]) && ('.' != pcCur[uPos - 1u])))
                ? DM_TRUE
                : DM_FALSE;
        if (DM_TRUE == bBoundary)
        {
          for (uP = 0u; uP < 5u; uP++)
          {
            size_t uPl = strlen(s_apcPfx[uP]);
            if ((uPos + uPl < uLl) && (0 == memcmp(pcCur + uPos, s_apcPfx[uP], uPl)))
            {
              uPfxLen = uPl;
              break;
            }
          }
        }
        if (uPfxLen > 0u)
        {
          size_t uEnd = uPos + uPfxLen;
          while ((uEnd < uLl) && (DM_TRUE == dao__is_mermaid_id_ch((unsigned char)pcCur[uEnd])))
          {
            uEnd++;
          }
          while ((uEnd > uPos + uPfxLen) && ('-' == pcCur[uEnd - 1u]))
          {
            uEnd--;
          }
          /* 忽略路径模板如 shi-xxx.md 或后接 < > */
          if (((uEnd < uLl) && (('.' == pcCur[uEnd]) || ('<' == pcCur[uEnd]) ||
                                ('/' == pcCur[uEnd]) || ('*' == pcCur[uEnd]))) ||
              (uEnd <= uPos + uPfxLen))
          {
            uPos = uEnd;
            continue;
          }
          {
            char acTok[96];
            size_t uLen = uEnd - uPos;
            if ((uLen < sizeof(acTok)) && (uLen >= 6u))
            {
              memcpy(acTok, pcCur + uPos, uLen);
              acTok[uLen] = '\0';
              if ((DM_FALSE == dao__is_mermaid_placeholder(acTok)) &&
                  (DM_FALSE == dao_sv_contains(&stChecked, acTok)))
              {
                const dao_card_st *pstRef = dao_lib_get(pstLib, acTok);
                (void)dao_sv_push(&stChecked, acTok);
                if (NULL == pstRef)
                {
                  bool_t bTiOnlySkip =
                      ((NULL != pstLib->pcFlow) && (0 == strcmp(pstLib->pcFlow, "ti")) &&
                       (DM_FALSE == dao__id_has_any_ti_seg(acTok)))
                          ? DM_TRUE
                          : DM_FALSE;
                  if (DM_FALSE == bTiOnlySkip)
                  {
                    dao_sb_clear(&stMsg);
                    (void)dao_sb_appendf(&stMsg, "mermaid references unknown card: %s", acTok);
                    dao__push_issue(pstOut, DAO_LVL_ERROR, pstC->pcId, pstC->pcRelPath,
                                    stMsg.pcData);
                  }
                }
                else if (DAO_LIFE_RETIRED == pstRef->u32Lifecycle)
                {
                  dao_sb_clear(&stMsg);
                  (void)dao_sb_appendf(&stMsg, "mermaid references retired card: %s", acTok);
                  dao__push_issue(pstOut, DAO_LVL_WARN, pstC->pcId, pstC->pcRelPath, stMsg.pcData);
                }
              }
            }
          }
          uPos = uEnd;
          continue;
        }
        uPos++;
      }
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }

  dao_sb_free(&stMsg);
  dao_sv_free(&stChecked);
  return;
}

/* G2: 孤岛/死阳卡告警（全库在用创新非顶层卡未被任何在用卡 uses/parent 引用） */
static void dao__check_orphan_innovative(dm_in const dao_lib_st *pstLib,
                                         dm_io dao_check_report_st *pstOut)
{
  size_t uIdx = 0u;
  size_t uOther = 0u;

  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstC = &pstLib->pstCards[uIdx];
    bool_t bCovered = DM_FALSE;

    if ((DAO_LIFE_ACTIVE != pstC->u32Lifecycle) || (DAO_MODE_INNOVATIVE != pstC->eMode) ||
        (DAO_LAYER_DAO == pstC->eLayer) || (DAO_LAYER_SHI == pstC->eLayer) ||
        (DAO_LAYER_NONE == pstC->eLayer))
    {
      continue;
    }
    for (uOther = 0u; uOther < pstLib->uLen; uOther++)
    {
      const dao_card_st *pstO = &pstLib->pstCards[uOther];
      if ((uOther == uIdx) || (DAO_LIFE_ACTIVE != pstO->u32Lifecycle))
      {
        continue;
      }
      if ((DM_TRUE == dao_sv_contains(&pstO->stUses, pstC->pcId)) ||
          (DM_TRUE == dao_sv_contains(&pstO->stParents, pstC->pcId)))
      {
        bCovered = DM_TRUE;
        break;
      }
    }
    if (DM_FALSE == bCovered)
    {
      dao__push_issue(
          pstOut, DAO_LVL_INFO, pstC->pcId, pstC->pcRelPath,
          "orphan_innovative_card: active innovative card is not referenced by any active card's "
          "uses/parent (verify if dead card or missing entry link)");
    }
  }
  return;
}

static int dao__check_flow_dir_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  if ((DAO_DIRENT_DIR == iType) && (NULL != pcName) && ('.' != pcName[0]) &&
      (DAO_LAYER_NONE == dao_layer_parse(pcName)))
  {
    (void)dao_sv_push((dao_sv_st *)pvUser, pcName);
  }
  return 0;
}

static void dao__check_one_flow_skill_budget(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                             dm_io dao_check_report_st *pstOut)
{
  dao_sb_st stRel;
  dao_sb_st stPath;
  dao_sb_st stMsg;
  int64 i64Mtime = 0;
  uint64 u64FlowSkill = 0u;

  if ((NULL == pcFlow) || ('\0' == pcFlow[0]) || (0 == strcmp(pcFlow, "ti")))
  {
    return;
  }
  dao_sb_init(&stRel);
  dao_sb_init(&stPath);
  dao_sb_init(&stMsg);
  (void)dao_sb_appendf(&stRel, "yong/%s/skill/%s/SKILL.md", pcFlow, pcFlow);
  (void)dao_plat_path_join(&stPath, pcRoot, stRel.pcData);
  if ((DM_TRUE == dao_plat_file_mtime_size(stPath.pcData, &i64Mtime, &u64FlowSkill)) &&
      (u64FlowSkill > (uint64)DAO_ALWAYS_ON_FLOW_BUDGET_BYTES))
  {
    (void)dao_sb_appendf(
        &stMsg,
        "always_on_budget: flow '%s' SKILL.md size %llu B exceeds %zu B (32 KB) budget; please "
        "trim",
        pcFlow, (unsigned long long)u64FlowSkill, DAO_ALWAYS_ON_FLOW_BUDGET_BYTES);
    dao__push_issue(pstOut, DAO_LVL_WARN, "always_on_budget", stRel.pcData, stMsg.pcData);
  }
  dao_sb_free(&stMsg);
  dao_sb_free(&stPath);
  dao_sb_free(&stRel);
  return;
}

/* G2: 冷启常驻入口总字数预算检查（体层 SKILL.md + shi-ti-lead.md <= 32KB；单业务流 SKILL.md <= 32KB） */
static void dao__check_always_on_budget(dm_in const dao_lib_st *pstLib,
                                        dm_io dao_check_report_st *pstOut)
{
  dao_sb_st stPath;
  dao_sb_st stMsg;
  int64 i64Mtime = 0;
  uint64 u64TiSkill = 0u;
  uint64 u64TiLead = 0u;
  uint64 u64TiTotal = 0u;

  if ((NULL == pstLib->pcRoot) || ('\0' == pstLib->pcRoot[0]))
  {
    return;
  }
  dao_sb_init(&stPath);
  dao_sb_init(&stMsg);

  (void)dao_plat_path_join(&stPath, pstLib->pcRoot, "ti/skill/dao/SKILL.md");
  if (DM_FALSE == dao_plat_file_mtime_size(stPath.pcData, &i64Mtime, &u64TiSkill))
  {
    u64TiSkill = 0u;
  }
  dao_sb_clear(&stPath);
  (void)dao_plat_path_join(&stPath, pstLib->pcRoot, "ti/shi/public/shi-ti-lead.md");
  if (DM_FALSE == dao_plat_file_mtime_size(stPath.pcData, &i64Mtime, &u64TiLead))
  {
    u64TiLead = 0u;
  }
  u64TiTotal = u64TiSkill + u64TiLead;
  if (u64TiTotal > (uint64)DAO_ALWAYS_ON_TI_BUDGET_BYTES)
  {
    (void)dao_sb_appendf(
        &stMsg,
        "always_on_budget: ti always-on entry total %llu B (SKILL.md=%llu B + shi-ti-lead.md=%llu "
        "B) exceeds %zu B (32 KB) budget; please trim",
        (unsigned long long)u64TiTotal, (unsigned long long)u64TiSkill,
        (unsigned long long)u64TiLead, DAO_ALWAYS_ON_TI_BUDGET_BYTES);
    dao__push_issue(pstOut, DAO_LVL_WARN, "always_on_budget", "ti/skill/dao/SKILL.md", stMsg.pcData);
  }

  if ((NULL != pstLib->pcFlow) && ('\0' != pstLib->pcFlow[0]))
  {
    dao__check_one_flow_skill_budget(pstLib->pcRoot, pstLib->pcFlow, pstOut);
  }
  else
  {
    dao_sb_st stYong;
    dao_sv_st stFlows;
    size_t uIdx = 0u;
    dao_sb_init(&stYong);
    dao_sv_init(&stFlows);
    (void)dao_plat_path_join(&stYong, pstLib->pcRoot, "yong");
    if (DM_TRUE == dao_plat_path_is_dir(stYong.pcData))
    {
      (void)dao_plat_scandir(stYong.pcData, dao__check_flow_dir_cb, &stFlows);
      dao_sv_sort(&stFlows);
      for (uIdx = 0u; uIdx < stFlows.uLen; uIdx++)
      {
        dao__check_one_flow_skill_budget(pstLib->pcRoot, stFlows.ppcItems[uIdx], pstOut);
      }
    }
    dao_sv_free(&stFlows);
    dao_sb_free(&stYong);
  }

  dao_sb_free(&stMsg);
  dao_sb_free(&stPath);
  return;
}

static void dao__check_git_hooks(dm_in const char *pcRoot, dm_io dao_check_report_st *pstOut)
{
  dao_sb_st stHook;
  dao_sb_st stGit;
  const char *apcArgv[5] = {"git", "config", "--get", "core.hooksPath", NULL};
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return;
  }
  dao_sb_init(&stHook);
  dao_sb_init(&stGit);
  (void)dao_plat_path_join(&stHook, pcRoot, ".githooks/commit-msg");
  (void)dao_plat_path_join(&stGit, pcRoot, ".git");
  if ((DM_FALSE == dao_plat_path_is_file(stHook.pcData)) ||
      (DM_FALSE == dao_plat_path_exists(stGit.pcData)))
  {
    dao_sb_free(&stGit);
    dao_sb_free(&stHook);
    return;
  }
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = apcArgv;
  stCfg.pcCwd = pcRoot;
  stCfg.u32TimeoutMs = 1000u;
  stCfg.uMaxOutBytes = 1024u;
  memset(&stRes, 0, sizeof(stRes));
  if (DM_OK == dao_plat_spawn_sync(&stCfg, &stRes))
  {
    const char *pcVal = (NULL != stRes.stStdout.pcData) ? stRes.stStdout.pcData : "";
    if ((0 != stRes.i64ExitCode) || (NULL == strstr(pcVal, ".githooks")))
    {
      dao__push_issue(
          pstOut, DAO_LVL_WARN, "git-hooks", ".githooks",
          "git core.hooksPath is not '.githooks'; run 'git config core.hooksPath .githooks' or "
          ".githooks/setup_hooks.sh");
    }
    dao_spawn_res_free(&stRes);
  }
  dao_sb_free(&stGit);
  dao_sb_free(&stHook);
  return;
}

dao_err_code_et dao_check_library(dm_in const dao_lib_st *pstLib, dm_in const dao_config_st *pstCfg,
                                  dm_out dao_check_report_st *pstOut)
{
  dao_config_st stDefault;
  const dao_cfg_cards_st *pstRules = NULL;
  dao_sv_st stPrivTerms;
  dao_sb_st stMsg;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  if (NULL == pstLib)
  {
    return DAO_ERR_ARGS;
  }
  if (NULL == pstCfg)
  {
    (void)dao_config_default(&stDefault);
    pstRules = &stDefault.stCards;
  }
  else
  {
    pstRules = &pstCfg->stCards;
  }

  pstOut->uFiles = pstLib->uFilesScanned;
  pstOut->uCards = pstLib->uLen;
  for (uIdx = 0u; uIdx < pstLib->uSkippedLen; uIdx++)
  {
    if (DM_FALSE == pstLib->pstSkipped[uIdx].bExpected)
    {
      pstOut->uMissed++;
    }
  }

  dao_sb_init(&stMsg);
  for (uIdx = 0u; uIdx < pstLib->uDupsLen; uIdx++)
  {
    size_t uJ = 0u;
    dao_sb_clear(&stMsg);
    (void)dao_sb_append(&stMsg, "duplicate card id in: ");
    for (uJ = 0u; uJ < pstLib->pstDups[uIdx].stPaths.uLen; uJ++)
    {
      if (uJ > 0u)
      {
        (void)dao_sb_append(&stMsg, ", ");
      }
      (void)dao_sb_append(&stMsg, pstLib->pstDups[uIdx].stPaths.ppcItems[uJ]);
    }
    dao__push_issue(pstOut, DAO_LVL_ERROR, pstLib->pstDups[uIdx].pcId,
                    pstLib->pstDups[uIdx].stPaths.ppcItems[0], stMsg.pcData);
  }

  /* Bucket A-8: 伪卡头告警（不入有效卡库） */
  for (uIdx = 0u; uIdx < pstLib->uPseudoLen; uIdx++)
  {
    dao_sb_clear(&stMsg);
    (void)dao_sb_appendf(&stMsg, "pseudo-frontmatter detected in non-card doc (id: %s)",
                         pstLib->pstPseudos[uIdx].pcFakeId);
    dao__push_issue(pstOut, DAO_LVL_WARN, pstLib->pstPseudos[uIdx].pcFakeId,
                    pstLib->pstPseudos[uIdx].pcRelPath, stMsg.pcData);
  }
  dao_sb_free(&stMsg);

  dao_sv_init(&stPrivTerms);
  if ((NULL != pstLib->pcFlow) && ('\0' != pstLib->pcFlow[0]))
  {
    (void)dao_scan_load_private_terms(pstLib->pcRoot, pstLib->pcFlow, &stPrivTerms);
  }
  else
  {
    (void)dao_scan_load_all_private_terms(pstLib->pcRoot, &stPrivTerms);
  }

  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstC = &pstLib->pstCards[uIdx];
    if (DM_TRUE == pstC->bLegacy)
    {
      pstOut->uLegacyCards++;
    }
    dao__check_card_header(pstC, pstOut);
    dao__check_card_graph(pstLib, pstC, pstRules, pstOut);
    dao__check_card_body_and_hygiene(pstC, pstRules, &stPrivTerms, pstOut);
    dao__check_mermaid_card_refs(pstLib, pstC, pstOut);
  }
  dao__check_orphan_innovative(pstLib, pstOut);
  /* 门禁 M1：[harness.<id>].card 存在性与 harness/ 目录落位强校验 */
  {
    const dao_config_st *pstEffCfg = (NULL != pstCfg) ? pstCfg : &stDefault;
    size_t uH = 0u;
    dao_sb_st stHMsg;
    dao_sb_init(&stHMsg);
    for (uH = 0u; uH < pstEffCfg->uHarnessLen; uH++)
    {
      const dao_cfg_harness_st *pstH = &pstEffCfg->pstHarnesses[uH];
      const dao_card_st *pstRef = NULL;
      if ((NULL == pstH->pcCard) || ('\0' == pstH->pcCard[0]))
      {
        continue;
      }
      pstRef = dao_lib_get(pstLib, pstH->pcCard);
      if (NULL == pstRef)
      {
        if (DM_FALSE == pstH->bOptional)
        {
          dao_sb_clear(&stHMsg);
          (void)dao_sb_appendf(&stHMsg, "harness.%s references missing card: %s",
                               (NULL != pstH->pcId) ? pstH->pcId : "?", pstH->pcCard);
          dao__push_issue(pstOut, DAO_LVL_ERROR, pstH->pcCard, "ti/config.toml", stHMsg.pcData);
        }
      }
      else if (DM_FALSE == dao__is_harness_card(pstRef))
      {
        dao_sb_clear(&stHMsg);
        (void)dao_sb_appendf(&stHMsg,
                             "harness.%s card %s must reside under ti/shi/<vis>/harness/",
                             (NULL != pstH->pcId) ? pstH->pcId : "?", pstH->pcCard);
        dao__push_issue(pstOut, DAO_LVL_ERROR, pstRef->pcId, pstRef->pcRelPath, stHMsg.pcData);
      }
    }
    dao_sb_free(&stHMsg);
  }
  dao__check_always_on_budget(pstLib, pstOut);
  dao__check_git_hooks(pstLib->pcRoot, pstOut);
  dao_lib_check_modality_slots(pstLib, pstOut);

  dao_sv_free(&stPrivTerms);
  if (NULL == pstCfg)
  {
    dao_config_free(&stDefault);
  }
  return DAO_ERR_OK;
}
