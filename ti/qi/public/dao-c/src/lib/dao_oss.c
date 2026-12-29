/**
 ******************************************************************************
 * @file    dao_oss.c
 * @author  dao
 * @version 0.2.0
 * @brief   三档开源白名单校验与导出器（全底层切 DM dm_fs_mkdir_p/dm_fs_rm_rf/dao_plat_copyfile）。
 ******************************************************************************
 */

#include "lib/dao_oss_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <ctype.h>  /* isalnum / isspace */
#include <string.h> /* memchr / memcmp / strcmp / strlen / strncmp / strrchr / strstr */

#define DAO__OSS_MAX_DEPTH 64u

const char *dao_oss_layout_name(dm_in dao_oss_layout_et eLayout)
{
  if (DAO_OSS_LAYOUT_V5 == eLayout)
  {
    return "v5";
  }
  if (DAO_OSS_LAYOUT_GENERIC_DAO == eLayout)
  {
    return "generic-dao";
  }
  return "external";
}

dao_oss_layout_et dao_oss_detect_layout(dm_in const char *pcRoot)
{
  static const char *const s_apcDaoLayers[] = {"dao", "fa", "shu", "qi", "shi"};
  dao_sb_st stPath;
  dao_sb_st stSub;
  size_t uIdx = 0u;
  dao_oss_layout_et eLayout = DAO_OSS_LAYOUT_EXTERNAL;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return DAO_OSS_LAYOUT_EXTERNAL;
  }
  dao_sb_init(&stPath);
  dao_sb_init(&stSub);

  /* V5 严格要求存在非软链 ti/ 目录与常规文件 ti/config.toml（不再认裸 ti/ 或 yong/） */
  if ((DAO_ERR_OK == dao_plat_path_join(&stPath, pcRoot, "ti")) &&
      (DM_TRUE == dao_plat_path_is_dir(stPath.pcData)) &&
      (DM_FALSE == dao_plat_path_is_symlink(stPath.pcData)) &&
      (DAO_ERR_OK == dao_plat_path_join(&stSub, pcRoot, "ti/config.toml")) &&
      (DM_TRUE == dao_plat_path_is_file(stSub.pcData)))
  {
    eLayout = DAO_OSS_LAYOUT_V5;
  }
  else if ((DAO_ERR_OK == dao_plat_path_join(&stPath, pcRoot, "config.toml")) &&
           (DM_TRUE == dao_plat_path_is_file(stPath.pcData)))
  {
    for (uIdx = 0u; uIdx < (sizeof(s_apcDaoLayers) / sizeof(s_apcDaoLayers[0])); uIdx++)
    {
      if ((DAO_ERR_OK == dao_plat_path_join(&stSub, pcRoot, s_apcDaoLayers[uIdx])) &&
          (DM_TRUE == dao_plat_path_is_dir(stSub.pcData)) &&
          (DM_FALSE == dao_plat_path_is_symlink(stSub.pcData)))
      {
        eLayout = DAO_OSS_LAYOUT_GENERIC_DAO;
        break;
      }
    }
  }

  dao_sb_free(&stSub);
  dao_sb_free(&stPath);
  return eLayout;
}

static bool_t dao__oss_is_id_ch(dm_in unsigned char u8Ch)
{
  return ((0 != isalnum((int)u8Ch)) || ('_' == u8Ch) || ('-' == u8Ch)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__oss_sv_contains_ci(dm_in const dao_sv_st *pstSv, dm_in const char *pcStr)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    if (0 == dao_strcasecmp(pstSv->ppcItems[uIdx], pcStr))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

void dao_oss_report_free(dm_io dao_oss_report_st *pstRep)
{
  size_t uIdx = 0u;

  if (NULL == pstRep)
  {
    return;
  }
  dao_mem_free(pstRep->pcRoot);
  dao_sv_free(&pstRep->stIsoPrivate);
  dao_sv_free(&pstRep->stIsoProtected);
  dao_sv_free(&pstRep->stIsoLib);
  dao_sv_free(&pstRep->stIsoRecords);
  dao_sv_free(&pstRep->stIsoProject);
  for (uIdx = 0u; uIdx < pstRep->uFindingsLen; uIdx++)
  {
    dao_mem_free(pstRep->pstFindings[uIdx].pcFile);
    dao_mem_free(pstRep->pstFindings[uIdx].pcCategory);
    dao_mem_free(pstRep->pstFindings[uIdx].pcRule);
    dao_mem_free(pstRep->pstFindings[uIdx].pcSnippet);
  }
  dao_mem_free(pstRep->pstFindings);
  memset(pstRep, 0, sizeof(*pstRep));
  return;
}

typedef struct dao__finding_arg
{
  const char *pcFile;
  size_t uLine;
  const char *pcCat;
  const char *pcRule;
  const char *pcSnip;
} dao__finding_arg_st;

static void dao__oss_add_finding(dm_io dao_oss_report_st *pstRep,
                                 dm_in const dao__finding_arg_st *pstArg)
{
  dao_oss_finding_st *pstF = NULL;

  if (pstRep->uFindingsLen == pstRep->uFindingsCap)
  {
    size_t uNewCap = (0u != pstRep->uFindingsCap) ? (pstRep->uFindingsCap * 2u) : 16u;
    dao_oss_finding_st *pstNew = (dao_oss_finding_st *)dao_mem_realloc(
        pstRep->pstFindings, uNewCap * sizeof(dao_oss_finding_st), DAO_MEM_TAG_CARD);
    if (NULL == pstNew)
    {
      return;
    }
    pstRep->pstFindings = pstNew;
    pstRep->uFindingsCap = uNewCap;
  }
  pstF = &pstRep->pstFindings[pstRep->uFindingsLen++];
  pstF->pcFile = dao_strdup_tag(pstArg->pcFile, DAO_MEM_TAG_CARD);
  pstF->uLine = pstArg->uLine;
  pstF->pcCategory = dao_strdup_tag(pstArg->pcCat, DAO_MEM_TAG_CARD);
  pstF->pcRule = dao_strdup_tag(pstArg->pcRule, DAO_MEM_TAG_CARD);
  pstF->pcSnippet = dao_strdup_tag(pstArg->pcSnip, DAO_MEM_TAG_CARD);
  return;
}

static bool_t dao__oss_is_excluded_seg_ex(dm_in const char *pcSeg, dm_in bool_t bIsExternal)
{
  static const char *const s_apcEx[] = {".git",  ".dao",         ".venv",       "target",
                                        "build", "node_modules", "__pycache__", "dist"};
  static const char *const s_apcExtEx[] = {".dart_tool", ".gradle", ".idea", ".vscode", "out"};
  size_t uIdx = 0u;

  if ((0 == dao_strncasecmp(pcSeg, "_backup", 7u)) || (0 == dao_strncasecmp(pcSeg, "build-", 6u)))
  {
    return DM_TRUE;
  }
  for (uIdx = 0u; uIdx < (sizeof(s_apcEx) / sizeof(s_apcEx[0])); uIdx++)
  {
    if (0 == dao_strcasecmp(pcSeg, s_apcEx[uIdx]))
    {
      return DM_TRUE;
    }
  }
  if (DM_TRUE == bIsExternal)
  {
    for (uIdx = 0u; uIdx < (sizeof(s_apcExtEx) / sizeof(s_apcExtEx[0])); uIdx++)
    {
      if (0 == dao_strcasecmp(pcSeg, s_apcExtEx[uIdx]))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

static bool_t dao__oss_is_excluded_seg(dm_in const char *pcSeg)
{
  return dao__oss_is_excluded_seg_ex(pcSeg, DM_FALSE);
}

static void dao__oss_norm_rel_pattern(dm_in const char *pcIn, dm_out dao_sb_st *pstOut)
{
  const char *pcCur = pcIn;

  dao_sb_clear(pstOut);
  if (NULL == pcCur)
  {
    return;
  }
  while (('\0' != *pcCur) && (('/' == *pcCur) || ('\\' == *pcCur)))
  {
    pcCur++;
  }
  while (('.' == pcCur[0]) && (('/' == pcCur[1]) || ('\\' == pcCur[1])))
  {
    pcCur += 2u;
    while (('/' == *pcCur) || ('\\' == *pcCur))
    {
      pcCur++;
    }
  }
  (void)dao_sb_append(pstOut, pcCur);
  if (NULL == pstOut->pcData)
  {
    return;
  }
  dao_path_norm_slashes(pstOut->pcData);
  while ((pstOut->uLen > 0u) && ('/' == pstOut->pcData[pstOut->uLen - 1u]))
  {
    pstOut->pcData[--pstOut->uLen] = '\0';
  }
  return;
}

static void dao__oss_split_parts(dm_in const char *pcRel, dm_out dao_sv_st *pstParts)
{
  const char *pcCur = pcRel;

  dao_sv_init(pstParts);
  while ('\0' != *pcCur)
  {
    const char *pcS = NULL;
    while (('/' == *pcCur) || ('\\' == *pcCur))
    {
      pcCur++;
    }
    if ('\0' == *pcCur)
    {
      break;
    }
    pcS = pcCur;
    while (('\0' != *pcCur) && ('/' != *pcCur) && ('\\' != *pcCur))
    {
      pcCur++;
    }
    (void)dao_sv_push_n(pstParts, pcS, (size_t)(pcCur - pcS));
  }
  return;
}

static bool_t dao__oss_is_fixtures(dm_in const dao_sv_st *pstParts)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx + 1u < pstParts->uLen; uIdx++)
  {
    if ((0 == dao_strcasecmp(pstParts->ppcItems[uIdx], "tests")) &&
        (0 == dao_strcasecmp(pstParts->ppcItems[uIdx + 1u], "fixtures")))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__oss_matches_custom_excludes(dm_in const char *pcRel,
                                               dm_in const dao_sv_st *pstParts,
                                               dm_in const dao_sv_st *pstExcludes)
{
  dao_sb_st stRelNorm;
  dao_sb_st stPat;
  size_t uIdx = 0u;
  bool_t bHit = DM_FALSE;

  if ((NULL == pstExcludes) || (0u == pstExcludes->uLen))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stRelNorm);
  dao_sb_init(&stPat);
  dao__oss_norm_rel_pattern(pcRel, &stRelNorm);
  for (uIdx = 0u; uIdx < pstExcludes->uLen; uIdx++)
  {
    dao__oss_norm_rel_pattern(pstExcludes->ppcItems[uIdx], &stPat);
    if (0u == stPat.uLen)
    {
      continue;
    }
    if (NULL == strchr(stPat.pcData, '/'))
    {
      if (DM_TRUE == dao__oss_sv_contains_ci(pstParts, stPat.pcData))
      {
        bHit = DM_TRUE;
        break;
      }
    }
    else if ((stRelNorm.uLen >= stPat.uLen) &&
             (0 == dao_strncasecmp(stRelNorm.pcData, stPat.pcData, stPat.uLen)) &&
             (('\0' == stRelNorm.pcData[stPat.uLen]) || ('/' == stRelNorm.pcData[stPat.uLen])))
    {
      bHit = DM_TRUE;
      break;
    }
  }
  dao_sb_free(&stPat);
  dao_sb_free(&stRelNorm);
  return bHit;
}

static bool_t dao__oss_is_excluded_ex(dm_in const char *pcRel, dm_in const dao_sv_st *pstParts,
                                      dm_in bool_t bIsExternal,
                                      dm_in const dao_sv_st *pstExcludes)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstParts->uLen; uIdx++)
  {
    if (DM_TRUE == dao__oss_is_excluded_seg_ex(pstParts->ppcItems[uIdx], bIsExternal))
    {
      return DM_TRUE;
    }
  }
  if (DM_TRUE == dao__oss_is_fixtures(pstParts))
  {
    return DM_TRUE;
  }
  return dao__oss_matches_custom_excludes(pcRel, pstParts, pstExcludes);
}

static bool_t dao__oss_is_excluded(dm_in const dao_sv_st *pstParts)
{
  return dao__oss_is_excluded_ex("", pstParts, DM_FALSE, NULL);
}

static const char *dao__oss_isolated_cat_ex(dm_in const dao_sv_st *pstParts,
                                            dm_in bool_t bIsExternal)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstParts->uLen; uIdx++)
  {
    if (0 == dao_strcasecmp(pstParts->ppcItems[uIdx], "private"))
    {
      return "private/";
    }
    if (0 == dao_strcasecmp(pstParts->ppcItems[uIdx], "protected"))
    {
      return "protected/";
    }
    if ((DM_FALSE == bIsExternal) && (0 == dao_strcasecmp(pstParts->ppcItems[uIdx], "tmp")))
    {
      return "private/";
    }
    if (0 == dao_strcasecmp(pstParts->ppcItems[uIdx], "dao.lock"))
    {
      return "private/";
    }
  }
  if (DM_FALSE == bIsExternal)
  {
    if ((pstParts->uLen >= 1u) && (0 == dao_strcasecmp(pstParts->ppcItems[0], "lib")))
    {
      return "lib/";
    }
    if ((pstParts->uLen >= 1u) && (0 == dao_strcasecmp(pstParts->ppcItems[0], "project")))
    {
      return "project/";
    }
    if ((pstParts->uLen >= 3u) && (0 == dao_strcasecmp(pstParts->ppcItems[0], "yong")))
    {
      if (0 == dao_strcasecmp(pstParts->ppcItems[2], "lib"))
      {
        return "lib/";
      }
      if (0 == dao_strcasecmp(pstParts->ppcItems[2], "project"))
      {
        return "project/";
      }
    }
  }
  for (uIdx = 0u; uIdx + 1u < pstParts->uLen; uIdx++)
  {
    if ((0 == dao_strcasecmp(pstParts->ppcItems[uIdx], "data")) &&
        (0 == dao_strcasecmp(pstParts->ppcItems[uIdx + 1u], "records")))
    {
      return "data/records/";
    }
  }
  return NULL;
}

static const char *dao__oss_isolated_cat(dm_in const dao_sv_st *pstParts)
{
  return dao__oss_isolated_cat_ex(pstParts, DM_FALSE);
}

static const char *dao__oss_basename(dm_in const char *pcPath)
{
  const char *pcSlash = NULL;

  if (NULL == pcPath)
  {
    return "";
  }
  pcSlash = dao_path_last_sep(pcPath);
  return (NULL != pcSlash) ? (pcSlash + 1u) : pcPath;
}

static bool_t dao__oss_is_secret_filename(dm_in const char *pcRel)
{
  const char *pcBase = dao__oss_basename(pcRel);
  size_t uLen = strlen(pcBase);

  if (0u == uLen)
  {
    return DM_FALSE;
  }
  if (0 == dao_strcasecmp(pcBase, ".env"))
  {
    return DM_TRUE;
  }
  if (0 == dao_strncasecmp(pcBase, ".env.", 5u))
  {
    if (0 == dao_strcasecmp(pcBase, ".env.example"))
    {
      return DM_FALSE;
    }
    return DM_TRUE;
  }
  if ((0 == dao_strcasecmp(pcBase, "id_rsa")) || (0 == dao_strcasecmp(pcBase, "id_ed25519")))
  {
    return DM_TRUE;
  }
  if (((uLen > 4u) && (0 == dao_strcasecmp(pcBase + uLen - 4u, ".pem"))) ||
      ((uLen > 4u) && (0 == dao_strcasecmp(pcBase + uLen - 4u, ".key"))) ||
      ((uLen > 4u) && (0 == dao_strcasecmp(pcBase + uLen - 4u, ".p12"))))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__oss_is_binary_ext(dm_in const char *pcPath)
{
  static const char *const s_apcExts[] = {
      ".png",  ".jpg",   ".jpeg", ".gif",   ".webp",  ".ico",         ".icns", ".bmp",  ".tiff",
      ".woff", ".woff2", ".ttf",  ".otf",   ".eot",   ".mp3",         ".wav",  ".flac", ".aac",
      ".m4a",  ".ogg",   ".mp4",  ".mov",   ".mkv",   ".avi",         ".webm", ".zip",  ".tar",
      ".gz",   ".bz2",   ".xz",   ".7z",    ".pdf",   ".sqlite",      ".db",   ".exe",  ".dll",
      ".so",   ".dylib", ".bin",  ".pyc",   ".o",     ".a",           ".wasm", ".lib",  ".obj",
      ".pdb",  ".pch",   ".res",  ".jar",   ".class", ".onnx",        ".gguf", ".safetensors"};
  size_t uLen = strlen(pcPath);
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < (sizeof(s_apcExts) / sizeof(s_apcExts[0])); uIdx++)
  {
    size_t uEl = strlen(s_apcExts[uIdx]);
    if ((uLen >= uEl) && (0 == dao_strcasecmp(pcPath + uLen - uEl, s_apcExts[uIdx])))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

typedef struct dao__oss_ent
{
  char *pcName;
  int iType;
} dao__oss_ent_st;

typedef struct dao__oss_ents
{
  dao__oss_ent_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao__oss_ents_st;

static int dao__oss_ent_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao__oss_ents_st *pstE = (dao__oss_ents_st *)pvUser;

  if (pstE->uLen == pstE->uCap)
  {
    size_t uNewCap = (0u != pstE->uCap) ? (pstE->uCap * 2u) : 16u;
    dao__oss_ent_st *pstNew = (dao__oss_ent_st *)dao_mem_realloc(
        pstE->pstItems, uNewCap * sizeof(dao__oss_ent_st), DAO_MEM_TAG_CARD);
    if (NULL == pstNew)
    {
      return 1;
    }
    pstE->pstItems = pstNew;
    pstE->uCap = uNewCap;
  }
  pstE->pstItems[pstE->uLen].pcName = dao_strdup_tag(pcName, DAO_MEM_TAG_CARD);
  pstE->pstItems[pstE->uLen].iType = iType;
  pstE->uLen++;
  return 0;
}

static void dao__oss_ents_free(dm_io dao__oss_ents_st *pstE)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstE->uLen; uIdx++)
  {
    dao_mem_free(pstE->pstItems[uIdx].pcName);
  }
  dao_mem_free(pstE->pstItems);
  memset(pstE, 0, sizeof(*pstE));
  return;
}

static void dao__oss_record_iso(dm_io dao_oss_report_st *pstRep, dm_in const char *pcCat,
                                dm_in const char *pcRel)
{
  if (0 == strcmp(pcCat, "private/"))
  {
    (void)dao_sv_push(&pstRep->stIsoPrivate, pcRel);
  }
  else if (0 == strcmp(pcCat, "protected/"))
  {
    (void)dao_sv_push(&pstRep->stIsoProtected, pcRel);
  }
  else if (0 == strcmp(pcCat, "lib/"))
  {
    (void)dao_sv_push(&pstRep->stIsoLib, pcRel);
  }
  else if (0 == strcmp(pcCat, "data/records/"))
  {
    (void)dao_sv_push(&pstRep->stIsoRecords, pcRel);
  }
  else if (0 == strcmp(pcCat, "project/"))
  {
    (void)dao_sv_push(&pstRep->stIsoProject, pcRel);
  }
  return;
}

static void dao__oss_walk_isolated(dm_in const char *pcRoot, dm_in const char *pcRel,
                                   dm_io dao_oss_report_st *pstRep, dm_in size_t uDepth)
{
  dao_sb_st stFull;
  dao_sb_st stSub;
  dao__oss_ents_st stEnts;
  size_t uIdx = 0u;

  if (uDepth >= DAO__OSS_MAX_DEPTH)
  {
    return;
  }
  dao_sb_init(&stFull);
  (void)dao_plat_path_join(&stFull, pcRoot, pcRel);
  memset(&stEnts, 0, sizeof(stEnts));
  if (DM_OK != dao_plat_scandir(stFull.pcData, dao__oss_ent_cb, &stEnts))
  {
    dao__oss_ents_free(&stEnts);
    dao_sb_free(&stFull);
    return;
  }
  dao_sb_init(&stSub);
  for (uIdx = 0u; uIdx < stEnts.uLen; uIdx++)
  {
    dao_sv_st stParts;
    const char *pcCat = NULL;
    if (DAO_DIRENT_DIR != stEnts.pstItems[uIdx].iType)
    {
      continue;
    }
    (void)dao_plat_path_join(&stSub, pcRel, stEnts.pstItems[uIdx].pcName);
    dao__oss_split_parts(stSub.pcData, &stParts);
    if (DM_TRUE == dao__oss_is_excluded(&stParts))
    {
      dao_sv_free(&stParts);
      continue;
    }
    pcCat = dao__oss_isolated_cat(&stParts);
    dao_sv_free(&stParts);
    if (NULL != pcCat)
    {
      dao__oss_record_iso(pstRep, pcCat, stSub.pcData);
      continue;
    }
    dao__oss_walk_isolated(pcRoot, stSub.pcData, pstRep, uDepth + 1u);
  }
  dao_sb_free(&stSub);
  dao__oss_ents_free(&stEnts);
  dao_sb_free(&stFull);
  return;
}

static void dao__oss_extract_id_fast(dm_in const char *pcPath, dm_out dao_sb_st *pstOutId)
{
  char *pcBuf = NULL;
  size_t uLen = 0u;
  const char *pcCur = NULL;

  dao_sb_clear(pstOutId);
  if (DM_OK != dm_fs_read_file(pcPath, 0u, &pcBuf, &uLen))
  {
    return;
  }
  if ((NULL != memchr(pcBuf, '\0', uLen)) || (DM_FALSE == dao_utf8_valid(pcBuf, uLen)))
  {
    dm_free(pcBuf);
    return;
  }
  pcCur = pcBuf;
  if ((uLen >= 3u) && (0xEFu == (unsigned char)pcCur[0]) && (0xBBu == (unsigned char)pcCur[1]) &&
      (0xBFu == (unsigned char)pcCur[2]))
  {
    pcCur += 3u;
  }
  if ((0 != strncmp(pcCur, "---\n", 4u)) && (0 != strncmp(pcCur, "---\r\n", 5u)))
  {
    dm_free(pcBuf);
    return;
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
      if ((uVl >= 2u) && ((('"' == pcV[0]) && ('"' == pcV[uVl - 1u])) ||
                          (('\'' == pcV[0]) && ('\'' == pcV[uVl - 1u]))))
      {
        pcV++;
        uVl -= 2u;
      }
      if (uVl > 0u)
      {
        (void)dao_sb_append_n(pstOutId, pcV, uVl);
      }
      break;
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  dm_free(pcBuf);
  return;
}

static void dao__oss_walk_nonpub(dm_in const char *pcRoot, dm_in const char *pcRel,
                                 dm_io dao_kvlist_st *pstOut, dm_in size_t uDepth)
{
  dao_sb_st stFull;
  dao_sb_st stSub;
  dao_sb_st stFile;
  dao_sb_st stCid;
  dao_sv_st stCurParts;
  dao__oss_ents_st stEnts;
  bool_t bInNonpub = DM_FALSE;
  size_t uIdx = 0u;

  if (uDepth >= DAO__OSS_MAX_DEPTH)
  {
    return;
  }
  dao_sb_init(&stFull);
  (void)dao_plat_path_join(&stFull, pcRoot, pcRel);
  memset(&stEnts, 0, sizeof(stEnts));
  if (DM_OK != dao_plat_scandir(stFull.pcData, dao__oss_ent_cb, &stEnts))
  {
    dao__oss_ents_free(&stEnts);
    dao_sb_free(&stFull);
    return;
  }
  dao__oss_split_parts(pcRel, &stCurParts);
  bInNonpub = ((DM_TRUE == dao__oss_sv_contains_ci(&stCurParts, "private")) ||
               (DM_TRUE == dao__oss_sv_contains_ci(&stCurParts, "protected")))
                  ? DM_TRUE
                  : DM_FALSE;
  dao_sv_free(&stCurParts);

  dao_sb_init(&stSub);
  dao_sb_init(&stFile);
  dao_sb_init(&stCid);
  for (uIdx = 0u; uIdx < stEnts.uLen; uIdx++)
  {
    dao_sv_st stParts;
    bool_t bExcl = DM_FALSE;
    int iType = stEnts.pstItems[uIdx].iType;
    const char *pcName = stEnts.pstItems[uIdx].pcName;
    if (DAO_DIRENT_LINK == iType)
    {
      continue;
    }
    (void)dao_plat_path_join(&stSub, pcRel, pcName);
    dao__oss_split_parts(stSub.pcData, &stParts);
    bExcl = dao__oss_is_excluded(&stParts);
    dao_sv_free(&stParts);
    if (DM_TRUE == bExcl)
    {
      continue;
    }
    if (DAO_DIRENT_DIR == iType)
    {
      dao__oss_walk_nonpub(pcRoot, stSub.pcData, pstOut, uDepth + 1u);
    }
    else if ((DAO_DIRENT_FILE == iType) && (DM_TRUE == bInNonpub))
    {
      size_t uNl = strlen(pcName);
      if ((uNl > 3u) && (0 == dao_strcasecmp(pcName + uNl - 3u, ".md")))
      {
        (void)dao_plat_path_join(&stFile, pcRoot, stSub.pcData);
        dao__oss_extract_id_fast(stFile.pcData, &stCid);
        if (stCid.uLen > 0u)
        {
          (void)dao_kv_set(pstOut, stCid.pcData, stSub.pcData);
        }
      }
    }
  }
  dao_sb_free(&stCid);
  dao_sb_free(&stFile);
  dao_sb_free(&stSub);
  dao__oss_ents_free(&stEnts);
  dao_sb_free(&stFull);
  return;
}

static void dao__oss_collect_tree_ex(dm_in const char *pcRoot, dm_in const char *pcRel,
                                     dm_in bool_t bRequirePub, dm_in bool_t bIsExternal,
                                     dm_in const dao_sv_st *pstExcludes, dm_io dao_sv_st *pstFiles,
                                     dm_in size_t uDepth)
{
  dao_sb_st stFull;
  dao_sb_st stSub;
  dao_sv_st stCurParts;
  dao__oss_ents_st stEnts;
  bool_t bInPub = DM_FALSE;
  size_t uIdx = 0u;

  if (uDepth >= DAO__OSS_MAX_DEPTH)
  {
    return;
  }
  dao_sb_init(&stFull);
  (void)dao_plat_path_join(&stFull, pcRoot, pcRel);
  memset(&stEnts, 0, sizeof(stEnts));
  if (DM_OK != dao_plat_scandir(stFull.pcData, dao__oss_ent_cb, &stEnts))
  {
    dao__oss_ents_free(&stEnts);
    dao_sb_free(&stFull);
    return;
  }
  dao__oss_split_parts(pcRel, &stCurParts);
  bInPub =
      ((DM_FALSE == bRequirePub) || (DM_TRUE == dao__oss_sv_contains_ci(&stCurParts, "public")))
          ? DM_TRUE
          : DM_FALSE;
  dao_sv_free(&stCurParts);

  dao_sb_init(&stSub);
  for (uIdx = 0u; uIdx < stEnts.uLen; uIdx++)
  {
    dao_sv_st stParts;
    bool_t bExcl = DM_FALSE;
    const char *pcIso = NULL;
    int iType = stEnts.pstItems[uIdx].iType;
    (void)dao_plat_path_join(&stSub, pcRel, stEnts.pstItems[uIdx].pcName);
    dao__oss_split_parts(stSub.pcData, &stParts);
    bExcl = dao__oss_is_excluded_ex(stSub.pcData, &stParts, bIsExternal, pstExcludes);
    pcIso = dao__oss_isolated_cat_ex(&stParts, bIsExternal);
    dao_sv_free(&stParts);
    if (DM_TRUE == bExcl)
    {
      continue;
    }
    if (DAO_DIRENT_LINK == iType)
    {
      if ((DM_TRUE == bInPub) && (DM_FALSE == dao_sv_contains(pstFiles, stSub.pcData)))
      {
        (void)dao_sv_push(pstFiles, stSub.pcData);
      }
      continue;
    }
    if (DAO_DIRENT_DIR == iType)
    {
      if (NULL != pcIso)
      {
        if ((DM_TRUE == bIsExternal) && (DM_FALSE == dao_sv_contains(pstFiles, stSub.pcData)))
        {
          /* 外部仓遇 private/protected/data/records 须硬拦 isolated-leak，不静默放过 */
          (void)dao_sv_push(pstFiles, stSub.pcData);
        }
        continue;
      }
      dao__oss_collect_tree_ex(pcRoot, stSub.pcData, bRequirePub, bIsExternal, pstExcludes,
                               pstFiles, uDepth + 1u);
    }
    else if ((DAO_DIRENT_FILE == iType) && (DM_TRUE == bInPub))
    {
      if (DM_FALSE == dao_sv_contains(pstFiles, stSub.pcData))
      {
        (void)dao_sv_push(pstFiles, stSub.pcData);
      }
    }
  }
  dao_sb_free(&stSub);
  dao__oss_ents_free(&stEnts);
  dao_sb_free(&stFull);
  return;
}

static void dao__oss_collect_tree(dm_in const char *pcRoot, dm_in const char *pcRel,
                                  dm_in bool_t bRequirePub, dm_io dao_sv_st *pstFiles,
                                  dm_in size_t uDepth)
{
  dao__oss_collect_tree_ex(pcRoot, pcRel, bRequirePub, DM_FALSE, NULL, pstFiles, uDepth);
  return;
}

static void dao__oss_collect_external(dm_in const char *pcRoot,
                                      dm_in const dao_oss_check_opt_st *pstOpt,
                                      dm_io dao_sv_st *pstFiles)
{
  const dao_sv_st *pstExcludes = (NULL != pstOpt) ? pstOpt->pstExcludes : NULL;
  const dao_sv_st *pstIncludes = (NULL != pstOpt) ? pstOpt->pstIncludes : NULL;

  if ((NULL == pstIncludes) || (0u == pstIncludes->uLen))
  {
    dao__oss_collect_tree_ex(pcRoot, "", DM_FALSE, DM_TRUE, pstExcludes, pstFiles, 0u);
    return;
  }
  {
    dao_sb_st stRel;
    dao_sb_st stFull;
    size_t uIdx = 0u;

    dao_sb_init(&stRel);
    dao_sb_init(&stFull);
    for (uIdx = 0u; uIdx < pstIncludes->uLen; uIdx++)
    {
      dao_sv_st stParts;
      bool_t bExcl = DM_FALSE;
      const char *pcIso = NULL;

      dao__oss_norm_rel_pattern(pstIncludes->ppcItems[uIdx], &stRel);
      if ((0u == stRel.uLen) || (0 == strcmp(stRel.pcData, ".")))
      {
        dao__oss_collect_tree_ex(pcRoot, "", DM_FALSE, DM_TRUE, pstExcludes, pstFiles, 0u);
        continue;
      }
      (void)dao_plat_path_join(&stFull, pcRoot, stRel.pcData);
      if (DM_TRUE == dao_plat_path_is_symlink(stFull.pcData))
      {
        if (DM_FALSE == dao_sv_contains(pstFiles, stRel.pcData))
        {
          (void)dao_sv_push(pstFiles, stRel.pcData);
        }
        continue;
      }
      dao__oss_split_parts(stRel.pcData, &stParts);
      bExcl = dao__oss_is_excluded_ex(stRel.pcData, &stParts, DM_TRUE, pstExcludes);
      pcIso = dao__oss_isolated_cat_ex(&stParts, DM_TRUE);
      dao_sv_free(&stParts);
      if (DM_TRUE == bExcl)
      {
        continue;
      }
      if (NULL != pcIso)
      {
        if (DM_FALSE == dao_sv_contains(pstFiles, stRel.pcData))
        {
          (void)dao_sv_push(pstFiles, stRel.pcData);
        }
        continue;
      }
      if (DM_TRUE == dao_plat_path_is_dir(stFull.pcData))
      {
        dao__oss_collect_tree_ex(pcRoot, stRel.pcData, DM_FALSE, DM_TRUE, pstExcludes, pstFiles,
                                 0u);
      }
      else if (DM_TRUE == dao_plat_path_is_file(stFull.pcData))
      {
        if (DM_FALSE == dao_sv_contains(pstFiles, stRel.pcData))
        {
          (void)dao_sv_push(pstFiles, stRel.pcData);
        }
      }
    }
    dao_sb_free(&stFull);
    dao_sb_free(&stRel);
  }
  return;
}

static void dao__oss_collect_whitelist(dm_in const char *pcRoot, dm_in bool_t bIsV5,
                                       dm_in bool_t bIncludeTop, dm_io dao_sv_st *pstOut)
{
  dao_sb_st stPath;
  size_t uIdx = 0u;

  dao_sb_init(&stPath);
  if (DM_TRUE == bIncludeTop)
  {
    static const char *const s_apcTops[] = {
        "README.md",
        "README.en.md",
        "LICENSE",
        "THIRD_PARTY_NOTICES.md",
        "CONTRIBUTING.md",
        ".gitignore",
        ".gitattributes",
        "PRIVACY.md",
        "SECURITY.md",
        "scripts/install.sh",
        "scripts/install.ps1",
        ".githooks/commit-msg",
        ".githooks/pre-push",
        ".githooks/setup_hooks.sh",
        ".githooks/pre-commit"};
    for (uIdx = 0u; uIdx < (sizeof(s_apcTops) / sizeof(s_apcTops[0])); uIdx++)
    {
      (void)dao_plat_path_join(&stPath, pcRoot, s_apcTops[uIdx]);
      if (((DM_TRUE == dao_plat_path_is_file(stPath.pcData)) ||
           (DM_TRUE == dao_plat_path_is_symlink(stPath.pcData))) &&
          (DM_FALSE == dao_sv_contains(pstOut, s_apcTops[uIdx])))
      {
        (void)dao_sv_push(pstOut, s_apcTops[uIdx]);
      }
    }
    (void)dao_plat_path_join(&stPath, pcRoot, ".github");
    if ((DM_TRUE == dao_plat_path_is_dir(stPath.pcData)) &&
        (DM_FALSE == dao_plat_path_is_symlink(stPath.pcData)))
    {
      dao__oss_collect_tree(pcRoot, ".github", DM_FALSE, pstOut, 0u);
    }
  }

  (void)dao_plat_path_join(&stPath, pcRoot, "yong");
  if ((DM_TRUE == dao_plat_path_is_dir(stPath.pcData)) &&
      (DM_FALSE == dao_plat_path_is_symlink(stPath.pcData)))
  {
    dao__oss_ents_st stFlows;
    dao_sb_st stRel;
    memset(&stFlows, 0, sizeof(stFlows));
    dao_sb_init(&stRel);
    if (DM_OK == dao_plat_scandir(stPath.pcData, dao__oss_ent_cb, &stFlows))
    {
      for (uIdx = 0u; uIdx < stFlows.uLen; uIdx++)
      {
        const char *pcFn = stFlows.pstItems[uIdx].pcName;
        if ((DAO_DIRENT_DIR != stFlows.pstItems[uIdx].iType) || ('.' == pcFn[0]) ||
            (DM_TRUE == dao__oss_is_excluded_seg(pcFn)))
        {
          continue;
        }
        dao_sb_clear(&stRel);
        (void)dao_sb_appendf(&stRel, "yong/%s/README.md", pcFn);
        (void)dao_plat_path_join(&stPath, pcRoot, stRel.pcData);
        if (((DM_TRUE == dao_plat_path_is_file(stPath.pcData)) ||
             (DM_TRUE == dao_plat_path_is_symlink(stPath.pcData))) &&
            (DM_FALSE == dao_sv_contains(pstOut, stRel.pcData)))
        {
          (void)dao_sv_push(pstOut, stRel.pcData);
        }
        dao_sb_clear(&stRel);
        (void)dao_sb_appendf(&stRel, "yong/%s/config.toml", pcFn);
        (void)dao_plat_path_join(&stPath, pcRoot, stRel.pcData);
        if (((DM_TRUE == dao_plat_path_is_file(stPath.pcData)) ||
             (DM_TRUE == dao_plat_path_is_symlink(stPath.pcData))) &&
            (DM_FALSE == dao_sv_contains(pstOut, stRel.pcData)))
        {
          (void)dao_sv_push(pstOut, stRel.pcData);
        }
        dao_sb_clear(&stRel);
        (void)dao_sb_appendf(&stRel, "yong/%s/skill", pcFn);
        (void)dao_plat_path_join(&stPath, pcRoot, stRel.pcData);
        if (DM_TRUE == dao_plat_path_is_symlink(stPath.pcData))
        {
          (void)dao_sv_push(pstOut, stRel.pcData);
        }
        else if (DM_TRUE == dao_plat_path_is_dir(stPath.pcData))
        {
          dao__oss_collect_tree(pcRoot, stRel.pcData, DM_FALSE, pstOut, 0u);
        }
      }
    }
    dao_sb_free(&stRel);
    dao__oss_ents_free(&stFlows);
  }

  if (DM_TRUE == bIsV5)
  {
    (void)dao_plat_path_join(&stPath, pcRoot, "ti");
    if ((DM_TRUE == dao_plat_path_is_dir(stPath.pcData)) &&
        (DM_FALSE == dao_plat_path_is_symlink(stPath.pcData)))
    {
      (void)dao_plat_path_join(&stPath, pcRoot, "ti/config.toml");
      if (((DM_TRUE == dao_plat_path_is_file(stPath.pcData)) ||
           (DM_TRUE == dao_plat_path_is_symlink(stPath.pcData))) &&
          (DM_FALSE == dao_sv_contains(pstOut, "ti/config.toml")))
      {
        (void)dao_sv_push(pstOut, "ti/config.toml");
      }
      (void)dao_plat_path_join(&stPath, pcRoot, "ti/coupled.toml");
      if (((DM_TRUE == dao_plat_path_is_file(stPath.pcData)) ||
           (DM_TRUE == dao_plat_path_is_symlink(stPath.pcData))) &&
          (DM_FALSE == dao_sv_contains(pstOut, "ti/coupled.toml")))
      {
        (void)dao_sv_push(pstOut, "ti/coupled.toml");
      }
      dao__oss_collect_tree(pcRoot, "ti", DM_TRUE, pstOut, 0u);
      (void)dao_plat_path_join(&stPath, pcRoot, "ti/skill");
      if (DM_TRUE == dao_plat_path_is_symlink(stPath.pcData))
      {
        if (DM_FALSE == dao_sv_contains(pstOut, "ti/skill"))
        {
          (void)dao_sv_push(pstOut, "ti/skill");
        }
      }
      else if (DM_TRUE == dao_plat_path_is_dir(stPath.pcData))
      {
        dao__oss_collect_tree(pcRoot, "ti/skill", DM_FALSE, pstOut, 0u);
      }
    }
    (void)dao_plat_path_join(&stPath, pcRoot, "yong");
    if ((DM_TRUE == dao_plat_path_is_dir(stPath.pcData)) &&
        (DM_FALSE == dao_plat_path_is_symlink(stPath.pcData)))
    {
      dao__oss_collect_tree(pcRoot, "yong", DM_TRUE, pstOut, 0u);
    }
  }
  else
  {
    dao__oss_collect_tree(pcRoot, "", DM_TRUE, pstOut, 0u);
  }
  dao_sb_free(&stPath);
  return;
}

typedef struct dao__scan_ctx
{
  const char *pcRoot;
  const dao_kvlist_st *pstNonpub;
  const dao_sv_st *pstPrivTerms;
  const dao_sv_st *pstSkipTermsPaths;
  dao_oss_report_st *pstRep;
  bool_t bIsExternal;
  size_t uMaxFileBytes;
  size_t uTextFilesScanned;
  size_t uBinarySkipped;
  size_t uOversizeSkipped;
} dao__scan_ctx_st;

static void dao__oss_scan_nonpub_line(dm_in const dao__scan_ctx_st *pstCtx, dm_in const char *pcRel,
                                      dm_in size_t uLineno, dm_in const char *pcL, dm_in size_t uLl)
{
  size_t uK = 0u;
  dao_sb_st stSnip;

  dao_sb_init(&stSnip);
  for (uK = 0u; uK < pstCtx->pstNonpub->uLen; uK++)
  {
    const char *pcCid = pstCtx->pstNonpub->pstItems[uK].pcKey;
    size_t uCl = strlen(pcCid);
    const char *pcHit = strstr(pcL, pcCid);
    while (NULL != pcHit)
    {
      size_t uOff = (size_t)(pcHit - pcL);
      bool_t bLb = ((0u == uOff) || (DM_FALSE == dao__oss_is_id_ch((unsigned char)pcL[uOff - 1u])))
                       ? DM_TRUE
                       : DM_FALSE;
      bool_t bRb =
          ((uOff + uCl == uLl) || (DM_FALSE == dao__oss_is_id_ch((unsigned char)pcL[uOff + uCl])))
              ? DM_TRUE
              : DM_FALSE;
      if ((DM_TRUE == bLb) && (DM_TRUE == bRb))
      {
        dao__finding_arg_st stArg;
        dao_sb_clear(&stSnip);
        (void)dao_sb_appendf(&stSnip, "%s (%s)", pcCid, pstCtx->pstNonpub->pstItems[uK].pcVal);
        stArg.pcFile = pcRel;
        stArg.uLine = uLineno;
        stArg.pcCat = "cross-visibility-ref";
        stArg.pcRule = "public-references-nonpublic-card";
        stArg.pcSnip = stSnip.pcData;
        dao__oss_add_finding(pstCtx->pstRep, &stArg);
        break;
      }
      pcHit = strstr(pcHit + 1u, pcCid);
    }
  }
  dao_sb_free(&stSnip);
  return;
}

static void dao__oss_scan_lines(dm_in const dao__scan_ctx_st *pstCtx, dm_in const char *pcRel,
                                dm_in const char *pcBuf)
{
  bool_t bOssPy = (0 == strcmp(pcRel, "ti/qi/public/oss_gate.py")) ? DM_TRUE : DM_FALSE;
  bool_t bRsChk = (0 == strcmp(pcRel, "ti/qi/public/dao-tool/crates/dao-core/src/check.rs"))
                      ? DM_TRUE
                      : DM_FALSE;
  size_t uRlen = strlen(pcRel);
  bool_t bIsMd =
      ((uRlen > 3u) && (0 == dao_strcasecmp(pcRel + uRlen - 3u, ".md"))) ? DM_TRUE : DM_FALSE;
  bool_t bInSelf = DM_FALSE;
  dao_sb_st stSnip;
  dao_sb_st stLine;
  size_t uLineno = 0u;
  const char *pcCur = pcBuf;

  dao_sb_init(&stSnip);
  dao_sb_init(&stLine);
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    const char *pcL = NULL;
    const char *pcRule = NULL;

    uLineno++;
    while ((uLl > 0u) && ('\r' == pcCur[uLl - 1u]))
    {
      uLl--;
    }
    dao_sb_clear(&stLine);
    if (DAO_ERR_OK != dao_sb_append_n(&stLine, pcCur, uLl))
    {
      break;
    }
    pcL = (NULL != stLine.pcData) ? stLine.pcData : "";

    if (DM_TRUE == bOssPy)
    {
      if (NULL != strstr(pcL, "# OSS_GATE_SELF_RULES_START"))
      {
        bInSelf = DM_TRUE;
        goto next_line;
      }
      if (NULL != strstr(pcL, "# OSS_GATE_SELF_RULES_END"))
      {
        bInSelf = DM_FALSE;
        goto next_line;
      }
      if (DM_TRUE == bInSelf)
      {
        goto next_line;
      }
    }
    if ((DM_TRUE == bRsChk) && (NULL != strstr(pcL, "Regex::new(")))
    {
      goto next_line;
    }

    if ((DM_TRUE == bIsMd) && (NULL != pstCtx->pstNonpub))
    {
      dao__oss_scan_nonpub_line(pstCtx, pcRel, uLineno, pcL, uLl);
    }

    pcRule = dao_scan_hard_path_rule(pcL, &stSnip);
    if (NULL != pcRule)
    {
      dao__finding_arg_st stArg = {pcRel, uLineno, "hardcoded-path", pcRule, stSnip.pcData};
      dao__oss_add_finding(pstCtx->pstRep, &stArg);
    }
    pcRule = dao_scan_secret(pcL, &stSnip);
    if (NULL != pcRule)
    {
      dao__finding_arg_st stArg = {pcRel, uLineno, "secret-leak", pcRule, stSnip.pcData};
      dao__oss_add_finding(pstCtx->pstRep, &stArg);
    }
    if (DM_TRUE == dao_scan_private_terms(pcL, pstCtx->pstPrivTerms, &stSnip))
    {
      dao__finding_arg_st stArg = {pcRel, uLineno, "private-term", "flow-private-term",
                                   stSnip.pcData};
      dao__oss_add_finding(pstCtx->pstRep, &stArg);
    }

  next_line:
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  dao_sb_free(&stLine);
  dao_sb_free(&stSnip);
  return;
}

static dao_err_code_et dao__oss_load_terms_toml(dm_in const char *pcPath, dm_in bool_t bExplicit,
                                                dm_io dao_sv_st *pstOutTerms,
                                                dm_io dao_sv_st *pstLoadedRealpaths,
                                                dm_out dao_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  dao_json_st *pstDoc = NULL;
  const dao_json_st *pstTerms = NULL;
  dao_error_st stParseErr;
  dao_sb_st stReal;
  size_t uIdx = 0u;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DAO_ERR_OK;
  }
  if (DM_FALSE == dao_plat_path_is_file(pcPath))
  {
    if (DM_TRUE == bExplicit)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "terms file not found: %s", pcPath);
    }
    return DAO_ERR_OK;
  }
  if (DM_OK != dm_fs_read_file(pcPath, DAO_OSS_DEFAULT_EXT_MAX_FILE_BYTES, &pcRaw, &uRawLen))
  {
    if (DM_TRUE == bExplicit)
    {
      return dao_err_set(pstErr, DAO_ERR_IO, "failed to read terms file: %s", pcPath);
    }
    return DAO_ERR_OK;
  }
  dao_err_clear(&stParseErr);
  if (DAO_ERR_OK != dao_toml_parse(pcRaw, &pstDoc, &stParseErr))
  {
    dm_free(pcRaw);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "failed to parse terms file %s: %s", pcPath,
                       stParseErr.acMessage);
  }
  dm_free(pcRaw);

  pstTerms = dao_json_obj_get(pstDoc, "terms");
  if ((NULL != pstTerms) && (DAO_JSON_ARR == pstTerms->eType))
  {
    for (uIdx = 0u; uIdx < pstTerms->u.stArr.uLen; uIdx++)
    {
      const dao_json_st *pstIt = pstTerms->u.stArr.ppstItems[uIdx];
      if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) && ('\0' != pstIt->u.pcStr[0]) &&
          (DM_FALSE == dao_sv_contains(pstOutTerms, pstIt->u.pcStr)))
      {
        (void)dao_sv_push(pstOutTerms, pstIt->u.pcStr);
      }
    }
  }
  dao_json_free(pstDoc);

  if (NULL != pstLoadedRealpaths)
  {
    dao_sb_init(&stReal);
    if (DAO_ERR_OK == dao_plat_path_realpath(pcPath, &stReal))
    {
      dao_path_norm_slashes(stReal.pcData);
      if (DM_FALSE == dao_sv_contains(pstLoadedRealpaths, stReal.pcData))
      {
        (void)dao_sv_push(pstLoadedRealpaths, stReal.pcData);
      }
    }
    dao_sb_free(&stReal);
  }
  return DAO_ERR_OK;
}

static bool_t dao__oss_is_loaded_terms_file(dm_in const char *pcFull,
                                            dm_in const dao_sv_st *pstSkipTermsPaths)
{
  dao_sb_st stReal;
  size_t uIdx = 0u;
  bool_t bHit = DM_FALSE;

  if ((NULL == pstSkipTermsPaths) || (0u == pstSkipTermsPaths->uLen))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stReal);
  if (DAO_ERR_OK == dao_plat_path_realpath(pcFull, &stReal))
  {
    dao_path_norm_slashes(stReal.pcData);
    for (uIdx = 0u; uIdx < pstSkipTermsPaths->uLen; uIdx++)
    {
      if (0 == dao_plat_path_ncmp(stReal.pcData, pstSkipTermsPaths->ppcItems[uIdx],
                                  strlen(pstSkipTermsPaths->ppcItems[uIdx]) + 1u))
      {
        bHit = DM_TRUE;
        break;
      }
    }
  }
  dao_sb_free(&stReal);
  return bHit;
}

static void dao__oss_scan_file(dm_io dao__scan_ctx_st *pstCtx, dm_in const char *pcRel)
{
  dao_sv_st stParts;
  const char *pcIso = NULL;
  dao_sb_st stFull;
  char *pcBuf = NULL;
  size_t uLen = 0u;

  dao__oss_split_parts(pcRel, &stParts);
  if (DM_TRUE == dao__oss_is_fixtures(&stParts))
  {
    dao_sv_free(&stParts);
    return;
  }
  pcIso = dao__oss_isolated_cat_ex(&stParts, pstCtx->bIsExternal);
  dao_sv_free(&stParts);
  if (NULL != pcIso)
  {
    dao_sb_st stRule;
    dao__finding_arg_st stArg;
    dao_sb_init(&stRule);
    (void)dao_sb_appendf(&stRule, "nested-%.*s", (int)(strlen(pcIso) - 1u), pcIso);
    stArg.pcFile = pcRel;
    stArg.uLine = 0u;
    stArg.pcCat = "isolated-leak";
    stArg.pcRule = stRule.pcData;
    stArg.pcSnip = pcRel;
    dao__oss_add_finding(pstCtx->pstRep, &stArg);
    dao_sb_free(&stRule);
    return;
  }

  dao_sb_init(&stFull);
  (void)dao_plat_path_join(&stFull, pstCtx->pcRoot, pcRel);
  if (DM_TRUE == dao_plat_path_is_symlink(stFull.pcData))
  {
    dao__finding_arg_st stArg = {pcRel, 0u, "isolated-leak", "symlink-not-allowed", pcRel};
    dao__oss_add_finding(pstCtx->pstRep, &stArg);
    dao_sb_free(&stFull);
    return;
  }
  if (DM_TRUE == pstCtx->bIsExternal)
  {
    if (DM_TRUE == dao__oss_is_secret_filename(pcRel))
    {
      dao__finding_arg_st stArg = {pcRel, 0u, "secret-file", "forbidden-secret-file",
                                   dao__oss_basename(pcRel)};
      dao__oss_add_finding(pstCtx->pstRep, &stArg);
      dao_sb_free(&stFull);
      return;
    }
    if ((0 == dao_strcasecmp(dao__oss_basename(pcRel), ".dao-oss-terms.toml")) ||
        (DM_TRUE == dao__oss_is_loaded_terms_file(stFull.pcData, pstCtx->pstSkipTermsPaths)))
    {
      dao_sb_free(&stFull);
      return;
    }
  }
  if (DM_TRUE == dao__oss_is_binary_ext(stFull.pcData))
  {
    pstCtx->uBinarySkipped++;
    dao_sb_free(&stFull);
    return;
  }
  if (pstCtx->uMaxFileBytes > 0u)
  {
    int64 i64Mt = 0;
    uint64 u64Sz = 0u;
    if ((DM_TRUE == dao_plat_file_mtime_size(stFull.pcData, &i64Mt, &u64Sz)) &&
        (u64Sz > (uint64)pstCtx->uMaxFileBytes))
    {
      dao__finding_arg_st stArg = {pcRel, 0u, "read-error", "file-too-large",
                                   "file exceeds max-file-bytes"};
      dao__oss_add_finding(pstCtx->pstRep, &stArg);
      pstCtx->uOversizeSkipped++;
      dao_sb_free(&stFull);
      return;
    }
  }
  if (DM_OK != dm_fs_read_file(stFull.pcData, pstCtx->uMaxFileBytes, &pcBuf, &uLen))
  {
    dao__finding_arg_st stArg = {pcRel, 0u, "read-error", "io-error", "failed to read file"};
    dao__oss_add_finding(pstCtx->pstRep, &stArg);
    dao_sb_free(&stFull);
    return;
  }
  dao_sb_free(&stFull);
  pstCtx->uTextFilesScanned++;

  if ((NULL != pcBuf) && (uLen > 0u) && (NULL != memchr(pcBuf, '\0', uLen)))
  {
    dao__finding_arg_st stArg = {pcRel, 0u, "encoding-error", "nul-byte-in-text",
                                 "NUL byte detected"};
    dao__oss_add_finding(pstCtx->pstRep, &stArg);
    dm_free(pcBuf);
    return;
  }
  if ((NULL != pcBuf) && (uLen > 0u) && (DM_FALSE == dao_utf8_valid(pcBuf, uLen)))
  {
    dao__finding_arg_st stArg = {pcRel, 0u, "encoding-error", "non-utf8-text", "non UTF-8 text"};
    dao__oss_add_finding(pstCtx->pstRep, &stArg);
    dm_free(pcBuf);
    return;
  }
  if (NULL != pcBuf)
  {
    dao__oss_scan_lines(pstCtx, pcRel, pcBuf);
    dm_free(pcBuf);
  }
  return;
}

dao_err_code_et dao_oss_check_ex(dm_in const char *pcRoot,
                                 dm_in const dao_oss_check_opt_st *pstOpt,
                                 dm_out dao_oss_report_st *pstOut,
                                 dm_out dao_oss_ext_meta_st *pstMeta,
                                 dm_out dao_error_st *pstErr)
{
  dao_sb_st stReal;
  dao_sb_st stTmp;
  dao_kvlist_st stNonpub;
  dao_sv_st stPrivTerms;
  dao_sv_st stSkipTerms;
  dao_sv_st stFiles;
  dao__scan_ctx_st stCtx;
  dao_oss_layout_et eLayout = DAO_OSS_LAYOUT_EXTERNAL;
  bool_t bIncludeTop = (NULL != pstOpt) ? pstOpt->bIncludeTop : DM_TRUE;
  bool_t bHasTi = DM_FALSE;
  bool_t bHasYong = DM_FALSE;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  if (NULL != pstMeta)
  {
    memset(pstMeta, 0, sizeof(*pstMeta));
  }
  dao_sb_init(&stReal);
  dao_sb_init(&stTmp);
  if ((DAO_ERR_OK != dao_plat_path_realpath(pcRoot, &stReal)) ||
      (DM_FALSE == dao_plat_path_is_dir(stReal.pcData)))
  {
    dao_sb_free(&stReal);
    dao_sb_free(&stTmp);
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "repo root not found: %s",
                       (NULL != pcRoot) ? pcRoot : "");
  }
  pstOut->pcRoot = dao_strdup_tag(stReal.pcData, DAO_MEM_TAG_CARD);
  eLayout = dao_oss_detect_layout(stReal.pcData);
  pstOut->bIsV5 = (DAO_OSS_LAYOUT_V5 == eLayout) ? DM_TRUE : DM_FALSE;

  bHasTi = ((DAO_ERR_OK == dao_plat_path_join(&stTmp, stReal.pcData, "ti")) &&
            (DM_TRUE == dao_plat_path_is_dir(stTmp.pcData)))
               ? DM_TRUE
               : DM_FALSE;
  bHasYong = ((DAO_ERR_OK == dao_plat_path_join(&stTmp, stReal.pcData, "yong")) &&
              (DM_TRUE == dao_plat_path_is_dir(stTmp.pcData)))
                 ? DM_TRUE
                 : DM_FALSE;

  dao_kv_init(&stNonpub);
  dao_sv_init(&stPrivTerms);
  dao_sv_init(&stSkipTerms);
  dao_sv_init(&stFiles);

  if (DAO_OSS_LAYOUT_V5 == eLayout)
  {
    if (DM_TRUE == bHasTi)
    {
      dao__oss_walk_isolated(stReal.pcData, "ti", pstOut, 0u);
      dao__oss_walk_nonpub(stReal.pcData, "ti", &stNonpub, 0u);
    }
    if (DM_TRUE == bHasYong)
    {
      dao__oss_walk_isolated(stReal.pcData, "yong", pstOut, 0u);
      dao__oss_walk_nonpub(stReal.pcData, "yong", &stNonpub, 0u);
    }
    (void)dao_scan_load_all_private_terms(stReal.pcData, &stPrivTerms);
  }
  else if (DAO_OSS_LAYOUT_GENERIC_DAO == eLayout)
  {
    dao__oss_walk_isolated(stReal.pcData, "", pstOut, 0u);
    dao__oss_walk_nonpub(stReal.pcData, "", &stNonpub, 0u);
    (void)dao_scan_load_all_private_terms(stReal.pcData, &stPrivTerms);
  }
  else
  {
    /* EXTERNAL 模式：自动加载目标仓 .dao-oss-terms.toml（若存在） */
    if (DAO_ERR_OK == dao_plat_path_join(&stTmp, stReal.pcData, ".dao-oss-terms.toml"))
    {
      eRc = dao__oss_load_terms_toml(stTmp.pcData, DM_FALSE, &stPrivTerms, &stSkipTerms, pstErr);
      if (DAO_ERR_OK != eRc)
      {
        goto cleanup;
      }
    }
  }

  /* 任意模式均支持显式 --terms-file 叠加加载 */
  if ((NULL != pstOpt) && (NULL != pstOpt->pstTermsFiles))
  {
    for (uIdx = 0u; uIdx < pstOpt->pstTermsFiles->uLen; uIdx++)
    {
      eRc = dao__oss_load_terms_toml(pstOpt->pstTermsFiles->ppcItems[uIdx], DM_TRUE, &stPrivTerms,
                                     &stSkipTerms, pstErr);
      if (DAO_ERR_OK != eRc)
      {
        goto cleanup;
      }
    }
  }

  pstOut->uNonpublicIndexed = stNonpub.uLen;
  pstOut->uPrivateTermsLoaded = stPrivTerms.uLen;

  if (DAO_OSS_LAYOUT_EXTERNAL == eLayout)
  {
    dao__oss_collect_external(stReal.pcData, pstOpt, &stFiles);
  }
  else
  {
    dao__oss_collect_whitelist(stReal.pcData, pstOut->bIsV5, bIncludeTop, &stFiles);
  }

  memset(&stCtx, 0, sizeof(stCtx));
  stCtx.pcRoot = stReal.pcData;
  stCtx.pstNonpub = (DAO_OSS_LAYOUT_EXTERNAL == eLayout) ? NULL : &stNonpub;
  stCtx.pstPrivTerms = &stPrivTerms;
  stCtx.pstSkipTermsPaths = &stSkipTerms;
  stCtx.pstRep = pstOut;
  stCtx.bIsExternal = (DAO_OSS_LAYOUT_EXTERNAL == eLayout) ? DM_TRUE : DM_FALSE;
  if ((NULL != pstOpt) && (pstOpt->uMaxFileBytes > 0u))
  {
    stCtx.uMaxFileBytes = pstOpt->uMaxFileBytes;
  }
  else if (DAO_OSS_LAYOUT_EXTERNAL == eLayout)
  {
    stCtx.uMaxFileBytes = DAO_OSS_DEFAULT_EXT_MAX_FILE_BYTES;
  }

  for (uIdx = 0u; uIdx < stFiles.uLen; uIdx++)
  {
    dao__oss_scan_file(&stCtx, stFiles.ppcItems[uIdx]);
  }

  if (DAO_OSS_LAYOUT_EXTERNAL == eLayout)
  {
    pstOut->uFilesScanned = stCtx.uTextFilesScanned;
    if (0u == pstOut->uFilesScanned)
    {
      dao__finding_arg_st stArg = {".", 0u, "empty-scan-tree", "empty-scan-tree",
                                   "0 scannable text files found in target directory"};
      dao__oss_add_finding(pstOut, &stArg);
    }
  }
  else
  {
    pstOut->uFilesScanned = stFiles.uLen;
  }

  if (NULL != pstMeta)
  {
    pstMeta->eLayout = eLayout;
    pstMeta->uBinarySkipped = stCtx.uBinarySkipped;
    pstMeta->uOversizeSkipped = stCtx.uOversizeSkipped;
  }

cleanup:
  if (DAO_ERR_OK != eRc)
  {
    dao_oss_report_free(pstOut);
  }
  dao_sv_free(&stFiles);
  dao_sv_free(&stSkipTerms);
  dao_sv_free(&stPrivTerms);
  dao_kv_free(&stNonpub);
  dao_sb_free(&stTmp);
  dao_sb_free(&stReal);
  return eRc;
}

dao_err_code_et dao_oss_check(dm_in const char *pcRoot, dm_in bool_t bIncludeTop,
                              dm_out dao_oss_report_st *pstOut, dm_out dao_error_st *pstErr)
{
  dao_oss_check_opt_st stOpt;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.bIncludeTop = bIncludeTop;
  return dao_oss_check_ex(pcRoot, &stOpt, pstOut, NULL, pstErr);
}

static void dao__norm_path_for_cmp(dm_in const char *pcIn, dm_out dao_sb_st *pstOut)
{
  dao_sb_clear(pstOut);
  if (NULL == pcIn)
  {
    return;
  }
  (void)dao_sb_append(pstOut, pcIn);
  if (NULL == pstOut->pcData)
  {
    return;
  }
  dao_path_norm_slashes(pstOut->pcData);
  while ((pstOut->uLen > 1u) && ('/' == pstOut->pcData[pstOut->uLen - 1u]))
  {
    if ((3u == pstOut->uLen) && (':' == pstOut->pcData[1]))
    {
      break;
    }
    pstOut->pcData[--pstOut->uLen] = '\0';
  }
  return;
}

static bool_t dao__is_same_or_under(dm_in const char *pcChild, dm_in const char *pcParent)
{
  dao_sb_st stC;
  dao_sb_st stP;
  bool_t bRes = DM_FALSE;

  dao_sb_init(&stC);
  dao_sb_init(&stP);
  dao__norm_path_for_cmp(pcChild, &stC);
  dao__norm_path_for_cmp(pcParent, &stP);
  if ((stP.uLen > 0u) && (stC.uLen >= stP.uLen) &&
      (0 == dao_plat_path_ncmp(stC.pcData, stP.pcData, stP.uLen)))
  {
    if ((stC.uLen == stP.uLen) || ('/' == stP.pcData[stP.uLen - 1u]) ||
        ('/' == stC.pcData[stP.uLen]))
    {
      bRes = DM_TRUE;
    }
  }
  dao_sb_free(&stP);
  dao_sb_free(&stC);
  return bRes;
}

static int dao__oss_nonempty_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  bool_t *pbNonEmpty = (bool_t *)pvUser;

  (void)pcName;
  (void)iType;
  *pbNonEmpty = DM_TRUE;
  return 1;
}

static dao_err_code_et dao__oss_check_dest_safe(dm_in const char *pcDst, dm_in bool_t bForce,
                                                dm_out dao_error_st *pstErr)
{
  bool_t bNonEmpty = DM_FALSE;
  dao_sb_st stMarker;
  bool_t bHasMarker = DM_FALSE;

  if (DM_FALSE == dao_plat_path_exists(pcDst))
  {
    return DAO_ERR_OK;
  }
  if (DM_FALSE == dao_plat_path_is_dir(pcDst))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "export dest exists and is not a directory: %s",
                       pcDst);
  }
  if (DM_TRUE == bForce)
  {
    return DAO_ERR_OK;
  }
  (void)dao_plat_scandir(pcDst, dao__oss_nonempty_cb, &bNonEmpty);
  if (DM_FALSE == bNonEmpty)
  {
    return DAO_ERR_OK;
  }
  dao_sb_init(&stMarker);
  (void)dao_plat_path_join(&stMarker, pcDst, ".dao-oss-export");
  bHasMarker = dao_plat_path_is_file(stMarker.pcData);
  dao_sb_free(&stMarker);
  if (DM_TRUE == bHasMarker)
  {
    return DAO_ERR_OK;
  }
  return dao_err_set(
      pstErr, DAO_ERR_ARGS,
      "refusing to overwrite non-empty dir without .dao-oss-export marker (pass --force): %s",
      pcDst);
}

static dao_err_code_et dao__oss_write_marker(dm_in const char *pcDst, dm_out dao_error_st *pstErr)
{
  dao_sb_st stMarker;
  const char *pcBody = "dao-oss-export\n";
  int iRc = 0;

  dao_sb_init(&stMarker);
  (void)dao_plat_path_join(&stMarker, pcDst, ".dao-oss-export");
  iRc = dm_fs_write_atomic(stMarker.pcData, pcBody, strlen(pcBody), 0644);
  dao_sb_free(&stMarker);
  if (DM_OK != iRc)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to write .dao-oss-export marker in %s", pcDst);
  }
  return DAO_ERR_OK;
}

typedef struct dao__oss_copy_req
{
  const char *pcSrc;
  const char *pcDst;
  bool_t bIsV5;
  size_t uExported;
  size_t uBlocked;
} dao__oss_copy_req_st;

static dao_err_code_et dao__oss_copy_whitelist(dm_io dao__oss_copy_req_st *pstReq,
                                               dm_out dao_error_st *pstErr)
{
  dao_sv_st stFiles;
  dao_sb_st stSpath;
  dao_sb_st stDpath;
  dao_sb_st stParent;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  dao_sv_init(&stFiles);
  dao__oss_collect_whitelist(pstReq->pcSrc, pstReq->bIsV5, DM_TRUE, &stFiles);
  dao_sb_init(&stSpath);
  dao_sb_init(&stDpath);
  dao_sb_init(&stParent);

  for (uIdx = 0u; uIdx < stFiles.uLen; uIdx++)
  {
    dao_sv_st stParts;
    bool_t bSkip = DM_FALSE;
    const char *pcLastSl = NULL;

    dao__oss_split_parts(stFiles.ppcItems[uIdx], &stParts);
    bSkip =
        ((DM_TRUE == dao__oss_is_excluded(&stParts)) || (NULL != dao__oss_isolated_cat(&stParts)))
            ? DM_TRUE
            : DM_FALSE;
    dao_sv_free(&stParts);
    if (DM_TRUE == bSkip)
    {
      pstReq->uBlocked++;
      continue;
    }
    (void)dao_plat_path_join(&stSpath, pstReq->pcSrc, stFiles.ppcItems[uIdx]);
    if (DM_TRUE == dao_plat_path_is_symlink(stSpath.pcData))
    {
      pstReq->uBlocked++;
      continue;
    }
    (void)dao_plat_path_join(&stDpath, pstReq->pcDst, stFiles.ppcItems[uIdx]);
    pcLastSl = dao_path_last_sep(stDpath.pcData);
    if ((NULL != pcLastSl) && (pcLastSl > stDpath.pcData))
    {
      dao_sb_clear(&stParent);
      (void)dao_sb_append_n(&stParent, stDpath.pcData, (size_t)(pcLastSl - stDpath.pcData));
      (void)dm_fs_mkdir_p(stParent.pcData, 0755);
    }
    if (DM_OK != dao_plat_copyfile(stSpath.pcData, stDpath.pcData))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to copy %s", stFiles.ppcItems[uIdx]);
      break;
    }
    pstReq->uExported++;
  }
  dao_sb_free(&stParent);
  dao_sb_free(&stDpath);
  dao_sb_free(&stSpath);
  dao_sv_free(&stFiles);
  return eRc;
}

dao_err_code_et dao_oss_export(dm_in const char *pcRoot, dm_in const char *pcDestDir,
                               dm_in bool_t bForce, dm_out dao_oss_report_st *pstOut,
                               dm_out dao_error_st *pstErr)
{
  dao_sb_st stSrc;
  dao_sb_st stDst;
  dao__oss_copy_req_st stCopy;
  dao_oss_report_st stVerify;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  memset(&stCopy, 0, sizeof(stCopy));
  dao_sb_init(&stSrc);
  dao_sb_init(&stDst);

  if ((DAO_ERR_OK != dao_plat_path_realpath(pcRoot, &stSrc)) ||
      (DM_FALSE == dao_plat_path_is_dir(stSrc.pcData)))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "source root not found: %s",
                      (NULL != pcRoot) ? pcRoot : "");
    goto fail;
  }
  if (DAO_OSS_LAYOUT_EXTERNAL == dao_oss_detect_layout(stSrc.pcData))
  {
    eRc = dao_err_set(
        pstErr, DAO_ERR_ARGS,
        "oss-export only supports dao repos (v5/generic-dao); refusing external repo: %s",
        stSrc.pcData);
    goto fail;
  }
  if ((DAO_ERR_OK != dao_plat_path_realpath(pcDestDir, &stDst)) || (0u == stDst.uLen))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "invalid export destination: %s",
                      (NULL != pcDestDir) ? pcDestDir : "");
    goto fail;
  }
  if ((DM_TRUE == dao__is_same_or_under(stDst.pcData, stSrc.pcData)) ||
      (DM_TRUE == dao__is_same_or_under(stSrc.pcData, stDst.pcData)))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_ARGS, "export dest overlaps source repo: %s", stDst.pcData);
    goto fail;
  }
  eRc = dao__oss_check_dest_safe(stDst.pcData, bForce, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }

  eRc = dao_oss_check(stSrc.pcData, DM_TRUE, pstOut, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }
  if (pstOut->uFindingsLen > 0u)
  {
    pstOut->bAborted = DM_TRUE;
    dao_sb_free(&stSrc);
    dao_sb_free(&stDst);
    return DAO_ERR_OK;
  }

  if (DM_OK != dm_fs_rm_rf(stDst.pcData))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to clean dest dir: %s", stDst.pcData);
    goto fail;
  }
  if (DM_OK != dm_fs_mkdir_p(stDst.pcData, 0755))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to create dest dir: %s", stDst.pcData);
    goto fail;
  }

  stCopy.pcSrc = stSrc.pcData;
  stCopy.pcDst = stDst.pcData;
  stCopy.bIsV5 = pstOut->bIsV5;
  eRc = dao__oss_copy_whitelist(&stCopy, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }
  eRc = dao__oss_write_marker(stDst.pcData, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto fail;
  }

  eRc = dao_oss_check(stDst.pcData, DM_TRUE, &stVerify, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_oss_report_free(&stVerify);
    goto fail;
  }
  {
    dao_sv_st *apstIsos[5] = {&stVerify.stIsoPrivate, &stVerify.stIsoProtected, &stVerify.stIsoLib,
                              &stVerify.stIsoRecords, &stVerify.stIsoProject};
    size_t uK = 0u;
    for (uK = 0u; uK < 5u; uK++)
    {
      for (uIdx = 0u; uIdx < apstIsos[uK]->uLen; uIdx++)
      {
        dao__finding_arg_st stArg = {apstIsos[uK]->ppcItems[uIdx], 0u, "isolated-leak",
                                     "exported-isolated-dir", apstIsos[uK]->ppcItems[uIdx]};
        dao__oss_add_finding(&stVerify, &stArg);
      }
    }
  }
  stVerify.uExportedFiles = stCopy.uExported;
  stVerify.uBlockedFiles = stCopy.uBlocked;
  stVerify.uPrivateTermsLoaded = pstOut->uPrivateTermsLoaded;
  dao_oss_report_free(pstOut);
  *pstOut = stVerify;
  dao_sb_free(&stSrc);
  dao_sb_free(&stDst);
  return DAO_ERR_OK;

fail:
  dao_oss_report_free(pstOut);
  dao_sb_free(&stSrc);
  dao_sb_free(&stDst);
  return eRc;
}
