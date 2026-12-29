/**
 ******************************************************************************
 * @file    dao_doctor.c
 * @author  dao
 * @version 0.2.1
 * @brief   一键确定性环境体检（核心项 + 条件账本巡检，DAO-034：dao doctor），纯 C11 零外部依赖。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isspace */
#include <stdio.h>  /* snprintf */
#include <string.h> /* memcpy / memset / strncmp / strstr */

static int dao__doc_collect_flows_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  if ((DAO_DIRENT_DIR == iType) && ('.' != pcName[0]))
  {
    (void)dao_sv_push((dao_sv_st *)pvUser, pcName);
  }
  return 0;
}

static void dao__doc_push_item(dm_io dao_json_st *pstItems, dm_in const char *pcName,
                               dm_in const char *pcStatus, dm_in const char *pcDetail)
{
  dao_json_st *pstRow = dao_json_new_obj();

  if (NULL == pstRow)
  {
    return;
  }
  (void)dao_json_obj_set(pstRow, "name", dao_json_new_str(pcName));
  (void)dao_json_obj_set(pstRow, "status", dao_json_new_str(pcStatus));
  (void)dao_json_obj_set(pstRow, "detail", dao_json_new_str(pcDetail));
  (void)dao_json_arr_push(pstItems, pstRow);
  return;
}

typedef struct dao__doc_rec_scan
{
  const char *pcRecDir;
  const char *pcFlow;
  const char *pcSelfDev;
  int64 i64NowMs;
  size_t uOtherFiles;
  size_t uStaleFiles;
  dao_sb_st stFirstStaleFlow;
  dao_sb_st stFirstStaleFile;
} dao__doc_rec_scan_st;

static int dao__doc_scan_rec_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao__doc_rec_scan_st *pstS = (dao__doc_rec_scan_st *)pvUser;
  size_t uLen = 0u;
  size_t uStemLen = 0u;
  dao_sb_st stPath;
  int64 i64Mt = 0;
  uint64 u64Sz = 0u;

  if ((DAO_DIRENT_FILE != iType) || (NULL == pcName))
  {
    return 0;
  }
  uLen = strlen(pcName);
  if ((uLen <= 6u) || (0 != strcmp(pcName + uLen - 6u, ".jsonl")))
  {
    return 0;
  }
  uStemLen = uLen - 6u;
  if ((NULL != pstS->pcSelfDev) && ('\0' != pstS->pcSelfDev[0]) &&
      (strlen(pstS->pcSelfDev) == uStemLen) &&
      (0 == strncmp(pcName, pstS->pcSelfDev, uStemLen)))
  {
    return 0;
  }
  pstS->uOtherFiles++;
  dao_sb_init(&stPath);
  if ((DAO_ERR_OK == dao_plat_path_join(&stPath, pstS->pcRecDir, pcName)) &&
      (DM_TRUE == dao_plat_file_mtime_size(stPath.pcData, &i64Mt, &u64Sz)))
  {
    if ((pstS->i64NowMs - i64Mt) > (7LL * 86400LL * 1000LL))
    {
      pstS->uStaleFiles++;
      if (0u == pstS->stFirstStaleFile.uLen)
      {
        (void)dao_sb_append(&pstS->stFirstStaleFlow, pstS->pcFlow);
        (void)dao_sb_append(&pstS->stFirstStaleFile, pcName);
      }
    }
  }
  dao_sb_free(&stPath);
  return 0;
}

static void dao__doc_check_cross_host_records(dm_in const char *pcRoot,
                                              dm_io dao_json_st *pstItems)
{
  dao_sb_st stSelf;
  dao__doc_rec_scan_st stScan;
  dao_sb_st stDir;
  dao_sb_st stMsg;
  dao_sv_st stFlows;
  size_t uIdx = 0u;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]) || (NULL == pstItems))
  {
    return;
  }
  memset(&stScan, 0, sizeof(stScan));
  dao_sb_init(&stSelf);
  (void)dao_records_device_name(&stSelf);
  stScan.pcSelfDev = ((NULL != stSelf.pcData) && (stSelf.uLen > 0u)) ? stSelf.pcData : "";
  stScan.i64NowMs = dao_plat_now_ms();
  dao_sb_init(&stScan.stFirstStaleFlow);
  dao_sb_init(&stScan.stFirstStaleFile);
  dao_sb_init(&stDir);
  dao_sb_init(&stMsg);
  dao_sv_init(&stFlows);

  (void)dao_plat_path_join(&stDir, pcRoot, "ti/data/records");
  if (DM_TRUE == dao_plat_path_is_dir(stDir.pcData))
  {
    stScan.pcRecDir = stDir.pcData;
    stScan.pcFlow = "ti";
    (void)dao_plat_scandir(stDir.pcData, dao__doc_scan_rec_cb, &stScan);
  }
  dao_sb_clear(&stDir);
  (void)dao_plat_path_join(&stDir, pcRoot, "yong");
  if (DM_TRUE == dao_plat_path_is_dir(stDir.pcData))
  {
    (void)dao_plat_scandir(stDir.pcData, dao__doc_collect_flows_cb, &stFlows);
    for (uIdx = 0u; uIdx < stFlows.uLen; uIdx++)
    {
      dao_sb_clear(&stDir);
      (void)dao_sb_appendf(&stDir, "%s/yong/%s/data/records", pcRoot, stFlows.ppcItems[uIdx]);
      if (DM_TRUE == dao_plat_path_is_dir(stDir.pcData))
      {
        stScan.pcRecDir = stDir.pcData;
        stScan.pcFlow = stFlows.ppcItems[uIdx];
        (void)dao_plat_scandir(stDir.pcData, dao__doc_scan_rec_cb, &stScan);
      }
    }
  }

  if (stScan.uStaleFiles > 0u)
  {
    (void)dao_sb_appendf(
        &stMsg,
        "stale_peer_records=%zu (>7d, total_peer=%zu, e.g. %s/%s); run: dao --root %s --flow %s "
        "sync --from <peer_dir>",
        stScan.uStaleFiles, stScan.uOtherFiles, stScan.stFirstStaleFlow.pcData,
        stScan.stFirstStaleFile.pcData, pcRoot, stScan.stFirstStaleFlow.pcData);
    dao__doc_push_item(pstItems, "cross_host_records", "warn", stMsg.pcData);
  }
  else if (stScan.uOtherFiles > 0u)
  {
    (void)dao_sb_appendf(&stMsg, "peer_records=%zu, all fresh (<=7d)", stScan.uOtherFiles);
    dao__doc_push_item(pstItems, "cross_host_records", "ok", stMsg.pcData);
  }
  else
  {
    (void)dao_sb_appendf(
        &stMsg,
        "local_only (0 peer jsonl); multi-host sync: dao --root %s --flow <flow> sync --from "
        "<peer_dir>",
        pcRoot);
    dao__doc_push_item(pstItems, "cross_host_records", "ok", stMsg.pcData);
  }

  dao_sv_free(&stFlows);
  dao_sb_free(&stMsg);
  dao_sb_free(&stDir);
  dao_sb_free(&stScan.stFirstStaleFile);
  dao_sb_free(&stScan.stFirstStaleFlow);
  dao_sb_free(&stSelf);
  return;
}

typedef struct dao__doc_orphan_scan
{
  size_t uJsonlFiles;
  dao_sb_st stFirstFile;
} dao__doc_orphan_scan_st;

static int dao__doc_scan_orphan_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao__doc_orphan_scan_st *pstS = (dao__doc_orphan_scan_st *)pvUser;
  size_t uLen = 0u;

  if ((DAO_DIRENT_FILE != iType) || (NULL == pcName))
  {
    return 0;
  }
  uLen = strlen(pcName);
  if ((uLen <= 6u) || (0 != strcmp(pcName + uLen - 6u, ".jsonl")))
  {
    return 0;
  }
  pstS->uJsonlFiles++;
  if (0u == pstS->stFirstFile.uLen)
  {
    (void)dao_sb_append(&pstS->stFirstFile, pcName);
  }
  return 0;
}

static void dao__doc_check_orphan_root_records(dm_in const char *pcRoot,
                                               dm_io dao_json_st *pstItems)
{
  dao_sb_st stTi;
  dao_sb_st stYong;
  dao_sb_st stDir;
  dao_sb_st stMsg;
  dao__doc_orphan_scan_st stScan;
  bool_t bV5 = DM_FALSE;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]) || (NULL == pstItems))
  {
    return;
  }
  dao_sb_init(&stTi);
  dao_sb_init(&stYong);
  (void)dao_plat_path_join(&stTi, pcRoot, "ti");
  (void)dao_plat_path_join(&stYong, pcRoot, "yong");
  bV5 = ((DM_TRUE == dao_plat_path_is_dir(stTi.pcData)) ||
         (DM_TRUE == dao_plat_path_is_dir(stYong.pcData)))
            ? DM_TRUE
            : DM_FALSE;
  dao_sb_free(&stTi);
  dao_sb_free(&stYong);
  if (DM_FALSE == bV5)
  {
    return;
  }

  dao_sb_init(&stDir);
  (void)dao_plat_path_join(&stDir, pcRoot, "data/records");
  if (DM_FALSE == dao_plat_path_is_dir(stDir.pcData))
  {
    dao_sb_free(&stDir);
    return;
  }

  memset(&stScan, 0, sizeof(stScan));
  dao_sb_init(&stScan.stFirstFile);
  (void)dao_plat_scandir(stDir.pcData, dao__doc_scan_orphan_cb, &stScan);
  if (stScan.uJsonlFiles > 0u)
  {
    dao_sb_init(&stMsg);
    (void)dao_sb_appendf(
        &stMsg,
        "orphan_root_records=%zu under %s (e.g. %s); invisible to --flow queries; merge via "
        "dao --root %s --flow <flow> sync --from %s then archive outside repo",
        stScan.uJsonlFiles, stDir.pcData, stScan.stFirstFile.pcData, pcRoot, stDir.pcData);
    dao__doc_push_item(pstItems, "orphan_root_records", "warn", stMsg.pcData);
    dao_sb_free(&stMsg);
  }
  dao_sb_free(&stScan.stFirstFile);
  dao_sb_free(&stDir);
  return;
}

static void dao__doc_check_local_unpushed_gaps(dm_in const char *pcRoot, dm_in const char *pcHost,
                                               dm_in uint16 u16Port, dm_in const char *pcAuth,
                                               dm_io dao_json_st *pstItems)
{
  static const char s_acQBody[] = "{\"all_flows\":true,\"section\":\"gaps\"}";
  dao_sv_st stLocalIds;
  dao_sv_st stRemoteIds;
  dao_sv_st stOrphans;
  size_t uLocalCnt = 0u;
  char acDetail[384];
  dao_http_hdr_st astHdrs[4];
  dao_http_cli_req_st stReq;
  dao_http_cli_resp_st stResp;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]) || (NULL == pstItems))
  {
    return;
  }
  dao_sv_init(&stLocalIds);
  if ((DAO_ERR_OK != dao_state_scan_local_open_gaps(pcRoot, &uLocalCnt, &stLocalIds, 0u)) ||
      (0u == uLocalCnt))
  {
    dao__doc_push_item(pstItems, "local_unpushed_gaps", "ok", "0 local open gaps");
    dao_sv_free(&stLocalIds);
    return;
  }

  astHdrs[0].pcName = "Authorization";
  astHdrs[0].pcValue = pcAuth;
  astHdrs[1].pcName = "Content-Type";
  astHdrs[1].pcValue = "application/json; charset=utf-8";
  astHdrs[2].pcName = "X-Dao-Caller-Role";
  astHdrs[2].pcValue = "director";
  astHdrs[3].pcName = "X-Dao-Caller-Name";
  astHdrs[3].pcValue = "doctor-probe";

  memset(&stReq, 0, sizeof(stReq));
  stReq.pcHost = pcHost;
  stReq.u16Port = u16Port;
  stReq.pcMethod = "POST";
  stReq.pcTarget = "/api/dao_queue";
  stReq.pstHdrs = astHdrs;
  stReq.uHdrLen = 4u;
  stReq.pcBody = s_acQBody;
  stReq.uBodyLen = sizeof(s_acQBody) - 1u;
  stReq.u32TimeoutMs = 2000u;

  memset(&stResp, 0, sizeof(stResp));
  dao_http_client_call(&stReq, &stResp);

  if ((DM_TRUE == stResp.bConnected) && (DM_FALSE == stResp.bTimedOut) && (200 == stResp.iStatus) &&
      (NULL != stResp.stBody.pcData) && (stResp.stBody.uLen > 0u))
  {
    dao_json_st *pstDoc = NULL;
    dao_error_st stIgn;
    dao_err_clear(&stIgn);
    if ((DAO_ERR_OK == dao_json_parse(stResp.stBody.pcData, &pstDoc, &stIgn)) &&
        (NULL != pstDoc) && (DAO_JSON_OBJ == pstDoc->eType))
    {
      const dao_json_st *pstOk = dao_json_obj_get(pstDoc, "ok");
      const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
      if ((NULL != pstOk) && (DAO_JSON_BOOL == pstOk->eType) && (DM_TRUE == pstOk->u.bVal) &&
          (NULL != pstRes) && (DAO_JSON_OBJ == pstRes->eType))
      {
        const dao_json_st *pstArr = dao_json_obj_get(pstRes, "items");
        size_t uI = 0u;
        dao_sv_init(&stRemoteIds);
        dao_sv_init(&stOrphans);
        if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType))
        {
          for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
          {
            const dao_json_st *pstRow = pstArr->u.stArr.ppstItems[uI];
            const dao_json_st *pstGid =
                ((NULL != pstRow) && (DAO_JSON_OBJ == pstRow->eType))
                    ? dao_json_obj_get(pstRow, "gap")
                    : NULL;
            if ((NULL != pstGid) && (DAO_JSON_STR == pstGid->eType) &&
                ('\0' != pstGid->u.pcStr[0]))
            {
              (void)dao_sv_push(&stRemoteIds, pstGid->u.pcStr);
            }
          }
        }
        for (uI = 0u; uI < stLocalIds.uLen; uI++)
        {
          const char *pcId = stLocalIds.ppcItems[uI];
          if ((DM_FALSE == dao_sv_contains(&stRemoteIds, pcId)) &&
              (DM_FALSE == dao_sv_contains(&stOrphans, pcId)))
          {
            (void)dao_sv_push(&stOrphans, pcId);
          }
        }
        if (0u == stOrphans.uLen)
        {
          (void)snprintf(acDetail, sizeof(acDetail),
                         "0 local unpushed gaps (all %zu local open gap(s) present on hub)",
                         uLocalCnt);
          dao__doc_push_item(pstItems, "local_unpushed_gaps", "ok", acDetail);
        }
        else
        {
          (void)snprintf(acDetail, sizeof(acDetail),
                         "local_unpushed_gaps=%zu (e.g. %s); run 'dao --no-hub queue --all-flows' "
                         "to inspect",
                         stOrphans.uLen, stOrphans.ppcItems[0]);
          dao__doc_push_item(pstItems, "local_unpushed_gaps", "warn", acDetail);
        }
        dao_sv_free(&stOrphans);
        dao_sv_free(&stRemoteIds);
        dao_json_free(pstDoc);
        dao_sb_free(&stResp.stBody);
        dao_sv_free(&stLocalIds);
        return;
      }
    }
    dao_json_free(pstDoc);
  }

  if (403 == stResp.iStatus)
  {
    (void)snprintf(acDetail, sizeof(acDetail),
                   "local_open_gaps=%zu (propose-only token cannot diff hub queue; run 'dao "
                   "--no-hub queue --all-flows' or verify on hub)",
                   uLocalCnt);
    dao__doc_push_item(pstItems, "local_unpushed_gaps", "warn", acDetail);
  }
  else
  {
    (void)snprintf(acDetail, sizeof(acDetail),
                   "local_open_gaps=%zu (hub queue diff unavailable, status=%d)", uLocalCnt,
                   stResp.iStatus);
    dao__doc_push_item(pstItems, "local_unpushed_gaps", "warn", acDetail);
  }
  dao_sb_free(&stResp.stBody);
  dao_sv_free(&stLocalIds);
  return;
}

static void dao__doc_check_hub_connectivity(dm_in bool_t bSkipHubProbe, dm_in const char *pcRoot,
                                            dm_io dao_json_st *pstItems, dm_io bool_t *pbOk)
{
  dao_hub_cfg_st stCfg;
  char acHost[256];
  char acTok[256];
  char acAuth[320];
  char acDetail[384];
  uint16 u16Port = 0u;
  dao_error_st stErr;
  dao_http_hdr_st astHdrs[2];
  dao_http_cli_req_st stReq;
  dao_http_cli_resp_st stResp;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstItems)
  {
    return;
  }
  if (DM_TRUE == bSkipHubProbe)
  {
    dao__doc_push_item(pstItems, "hub_connectivity", "ok", "server-internal skip");
    return;
  }
  dao_err_clear(&stErr);
  eRc = dao_hub_config_resolve(DM_FALSE, &stCfg, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    if (NULL != pbOk)
    {
      *pbOk = DM_FALSE;
    }
    dao__doc_push_item(pstItems, "hub_connectivity", "error", stErr.acMessage);
    return;
  }
  if (DAO_HUB_SRC_NONE == stCfg.eSource)
  {
    dao__doc_push_item(pstItems, "hub_connectivity", "ok", "pure local mode");
    return;
  }
  if (DAO_ERR_OK != dao_http_parse_url(stCfg.acUrl, acHost, sizeof(acHost), &u16Port, &stErr))
  {
    if (NULL != pbOk)
    {
      *pbOk = DM_FALSE;
    }
    dao__doc_push_item(pstItems, "hub_connectivity", "error", stErr.acMessage);
    return;
  }

  memset(acTok, 0, sizeof(acTok));
  memset(acAuth, 0, sizeof(acAuth));
  if (DAO_ERR_OK != dao_hub_load_token_ex(&stCfg, acTok, sizeof(acTok), &stErr))
  {
    if (NULL != pbOk)
    {
      *pbOk = DM_FALSE;
    }
    dao__doc_push_item(pstItems, "hub_connectivity", "error", stErr.acMessage);
    return;
  }

  (void)snprintf(acAuth, sizeof(acAuth), "Bearer %s", acTok);
  dm_mem_zeroize(acTok, sizeof(acTok));
  astHdrs[0].pcName = "Authorization";
  astHdrs[0].pcValue = acAuth;
  astHdrs[1].pcName = "X-Dao-Caller-Name";
  astHdrs[1].pcValue = "doctor-probe";
  memset(&stReq, 0, sizeof(stReq));
  stReq.pcHost = acHost;
  stReq.u16Port = u16Port;
  stReq.pcMethod = "GET";
  stReq.pcTarget = "/api/lock-status";
  stReq.pstHdrs = astHdrs;
  stReq.uHdrLen = 2u;
  stReq.u32TimeoutMs = 2000u;
  memset(&stResp, 0, sizeof(stResp));
  dao_http_client_call(&stReq, &stResp);

  if ((DM_TRUE == stResp.bConnected) && (DM_FALSE == stResp.bTimedOut) && (200 == stResp.iStatus))
  {
    const char *pcSrc = (DAO_HUB_SRC_ENV == stCfg.eSource) ? "env" : "hub.json";
    (void)snprintf(acDetail, sizeof(acDetail), "hub reachable (%s:%u, HTTP 200, source=%s)", acHost,
                   (unsigned)u16Port, pcSrc);
    dao__doc_push_item(pstItems, "hub_connectivity", "ok", acDetail);
    /* 11. 本地孤儿提案远端精确差集预警（DAO-115，仅在 Hub 200 可达且有本地根仓时运行） */
    dao__doc_check_local_unpushed_gaps(pcRoot, acHost, u16Port, acAuth, pstItems);
  }
  else if ((401 == stResp.iStatus) || (403 == stResp.iStatus))
  {
    if (NULL != pbOk)
    {
      *pbOk = DM_FALSE;
    }
    (void)snprintf(acDetail, sizeof(acDetail), "hub auth failed (%s:%u, HTTP %d)", acHost,
                   (unsigned)u16Port, stResp.iStatus);
    dao__doc_push_item(pstItems, "hub_connectivity", "error", acDetail);
  }
  else
  {
    if (NULL != pbOk)
    {
      *pbOk = DM_FALSE;
    }
    (void)snprintf(acDetail, sizeof(acDetail),
                   "hub unreachable (%s:%u, timeout=%s, status=%d)", acHost, (unsigned)u16Port,
                   (DM_TRUE == stResp.bTimedOut) ? "yes" : "no", stResp.iStatus);
    dao__doc_push_item(pstItems, "hub_connectivity", "error", acDetail);
  }
  dm_mem_zeroize(acAuth, sizeof(acAuth));
  dao_sb_free(&stResp.stBody);
  return;
}

dao_err_code_et dao_doctor_run(dm_in const char *pcRoot, dm_in const char *pcFlow,
                               dm_in const char *pcBinPath, dm_out dao_sb_st *pstOutJson,
                               dm_out bool_t *pbHealthy)
{
  dao_doctor_opt_st stOpt;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcRoot = pcRoot;
  stOpt.pcFlow = pcFlow;
  stOpt.pcBinPath = pcBinPath;
  stOpt.bSkipHubProbe = DM_FALSE;
  return dao_doctor_run_ex(&stOpt, pstOutJson, pbHealthy);
}

dao_err_code_et dao_doctor_run_ex(dm_in const dao_doctor_opt_st *pstOpt,
                                  dm_out dao_sb_st *pstOutJson, dm_out bool_t *pbHealthy)
{
  const char *pcRoot = (NULL != pstOpt) ? pstOpt->pcRoot : NULL;
  const char *pcFlow = (NULL != pstOpt) ? pstOpt->pcFlow : NULL;
  const char *pcBinPath = (NULL != pstOpt) ? pstOpt->pcBinPath : NULL;
  bool_t bSkipHubProbe = (NULL != pstOpt) ? pstOpt->bSkipHubProbe : DM_FALSE;
  dao_json_st *pstRootObj = dao_json_new_obj();
  dao_json_st *pstItems = dao_json_new_arr();
  bool_t bOk = DM_TRUE;
  dao_sb_st stTmp;
  dao_sb_st stMsg;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pstRootObj) || (NULL == pstItems))
  {
    dao_json_free(pstRootObj);
    dao_json_free(pstItems);
    return DAO_ERR_IO;
  }
  dao_sb_init(&stTmp);
  dao_sb_init(&stMsg);

  /* 1. 仓库根目录与业务流探测（含默认必装基准研发流 yong/code-flow 检查） */
  {
    dao_sv_st stFlows;
    bool_t bHasCfg = DM_FALSE;
    bool_t bHasCodeFlow = DM_FALSE;
    dao_sv_init(&stFlows);
    if (NULL != pcRoot)
    {
      (void)dao_plat_path_join(&stTmp, pcRoot, "ti/config.toml");
      bHasCfg = dao_plat_path_is_file(stTmp.pcData);
      (void)dao_plat_path_join(&stTmp, pcRoot, "yong/code-flow");
      bHasCodeFlow = dao_plat_path_is_dir(stTmp.pcData);
      (void)dao_plat_path_join(&stTmp, pcRoot, "yong");
      if (DM_TRUE == dao_plat_path_is_dir(stTmp.pcData))
      {
        (void)dao_plat_scandir(stTmp.pcData, dao__doc_collect_flows_cb, &stFlows);
        dao_sv_sort(&stFlows);
      }
    }
    dao_sb_clear(&stMsg);
    if (DM_TRUE == bHasCfg)
    {
      if (DM_TRUE == bHasCodeFlow)
      {
        (void)dao_sb_appendf(&stMsg, "root=%s, flows=%zu, code_flow=yes",
                             (NULL != pcRoot) ? pcRoot : "", stFlows.uLen);
        dao__doc_push_item(pstItems, "repo_root", "ok", stMsg.pcData);
      }
      else
      {
        (void)dao_sb_appendf(
            &stMsg,
            "root=%s, flows=%zu, code_flow=no (default required flow yong/code-flow missing)",
            (NULL != pcRoot) ? pcRoot : "", stFlows.uLen);
        dao__doc_push_item(pstItems, "repo_root", "warn", stMsg.pcData);
      }
    }
    else
    {
      bOk = DM_FALSE;
      (void)dao_sb_appendf(&stMsg, "missing ti/config.toml under %s",
                           (NULL != pcRoot) ? pcRoot : "(null)");
      dao__doc_push_item(pstItems, "repo_root", "error", stMsg.pcData);
    }
    {
      dao_json_st *pstFArr = dao_json_new_arr();
      size_t uF = 0u;
      for (uF = 0u; uF < stFlows.uLen; uF++)
      {
        (void)dao_json_arr_push(pstFArr, dao_json_new_str(stFlows.ppcItems[uF]));
      }
      (void)dao_json_obj_set(pstRootObj, "flows", pstFArr);
    }
    dao_sv_free(&stFlows);
  }

  /* 2. 二进制版本与系统盘常驻检查（优先读操作系统真实可执行路径，失败才回退 argv[0]） */
  {
    dao_sb_st stRealBin;
    const char *pcCheckBin = pcBinPath;
    bool_t bExtDisk = DM_FALSE;

    dao_sb_init(&stRealBin);
    if ((DM_TRUE == dao_plat_self_exe_path(&stRealBin)) && (stRealBin.uLen > 0u))
    {
      pcCheckBin = stRealBin.pcData;
    }
    else if ((NULL != pcBinPath) && ('\0' != pcBinPath[0]) &&
             (DAO_ERR_OK == dao_plat_path_realpath(pcBinPath, &stRealBin)) && (stRealBin.uLen > 0u))
    {
      pcCheckBin = stRealBin.pcData;
    }
    bExtDisk =
        ((NULL != pcCheckBin) && (0 == strncmp(pcCheckBin, "/Volumes/", 9u))) ? DM_TRUE : DM_FALSE;
    dao_sb_clear(&stMsg);
    if (DM_TRUE == bExtDisk)
    {
      (void)dao_sb_appendf(&stMsg,
                           "version=%s, binary on external disk (%s); recommend ~/.local/bin/dao",
                           DAO_VERSION_STR, pcCheckBin);
      dao__doc_push_item(pstItems, "binary_and_disk", "warn", stMsg.pcData);
    }
    else
    {
      (void)dao_sb_appendf(&stMsg, "version=%s, binary=%s", DAO_VERSION_STR,
                           (NULL != pcCheckBin) ? pcCheckBin : "dao");
      dao__doc_push_item(pstItems, "binary_and_disk", "ok", stMsg.pcData);
    }
    dao_sb_free(&stRealBin);
  }

  /* 3. 路径变量与主机配置检查 */
  {
    dao_vars_opts_st stVopt;
    dao_kvlist_st stVars;
    memset(&stVopt, 0, sizeof(stVopt));
    stVopt.pcRepoRoot = pcRoot;
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_vars_load(&stVopt, &stVars, &stErr))
    {
      dao_sb_clear(&stMsg);
      (void)dao_sb_appendf(&stMsg, "resolved %zu path variable(s) (DAO_ROOT=%s)", stVars.uLen,
                           (NULL != dao_kv_get(&stVars, "DAO_ROOT")) ? dao_kv_get(&stVars, "DAO_ROOT")
                                                                     : "-");
      dao__doc_push_item(pstItems, "vars_and_env", "ok", stMsg.pcData);
      dao_kv_free(&stVars);
    }
    else
    {
      bOk = DM_FALSE;
      dao__doc_push_item(pstItems, "vars_and_env", "error", stErr.acMessage);
    }
  }

  /* 4. 卡库快速体检 */
  dao_config_st stCfg;
  bool_t bHasCfg = DM_FALSE;
  memset(&stCfg, 0, sizeof(stCfg));
  {
    dao_lib_st stLib;
    dao_check_report_st stRep;
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_config_load(pcRoot, pcFlow, &stCfg, &stErr))
    {
      bHasCfg = DM_TRUE;
      if (DAO_ERR_OK == dao_lib_load(pcRoot, pcFlow, &stLib, &stErr))
      {
        (void)dao_check_library(&stLib, &stCfg, &stRep);
        dao_sb_clear(&stMsg);
        (void)dao_sb_appendf(&stMsg, "cards=%zu, errors=%zu, warns=%zu", stRep.uCards,
                             stRep.uErrors, stRep.uWarns);
        if (stRep.uErrors > 0u)
        {
          bOk = DM_FALSE;
          dao__doc_push_item(pstItems, "card_library", "error", stMsg.pcData);
        }
        else if (stRep.uWarns > 0u)
        {
          dao__doc_push_item(pstItems, "card_library", "warn", stMsg.pcData);
        }
        else
        {
          dao__doc_push_item(pstItems, "card_library", "ok", stMsg.pcData);
        }
        dao_check_report_free(&stRep);
        dao_lib_free(&stLib);
      }
      else
      {
        bOk = DM_FALSE;
        dao__doc_push_item(pstItems, "card_library", "error", stErr.acMessage);
      }
    }
    else
    {
      bOk = DM_FALSE;
      dao__doc_push_item(pstItems, "card_library", "error", stErr.acMessage);
    }
  }

  /* 5. AI 宿主集成只读探测（多宿主插件/技能目录 / AGENTS.md 标记块 / 框架锁状态） */
  {
    char acHome[512];
    bool_t bHasHome = DM_FALSE;
    bool_t bPluginDir = DM_FALSE;
    bool_t bAgentsMarked = DM_FALSE;
    dao_sv_st stHosts;
    dao_sb_st stHostList;
    dao_lock_info_st stLock;

    dao_sv_init(&stHosts);
    dao_sb_init(&stHostList);
    if ((DM_OK == dao_plat_getenv("HOME", acHome, sizeof(acHome))) && ('\0' != acHome[0]))
    {
      bHasHome = DM_TRUE;
    }
    else if ((DM_OK == dao_plat_getenv("USERPROFILE", acHome, sizeof(acHome))) &&
             ('\0' != acHome[0]))
    {
      bHasHome = DM_TRUE;
    }
    if (DM_TRUE == bHasHome)
    {
      static const struct
      {
        const char *pcRel;
        const char *pcHost;
      } s_astHomeDirs[] = {{".gemini/config/plugins/dao", "antigravity"},
                           {".codex/skills/dao", "codex"},
                           {".claude/skills/dao", "claude"},
                           {".config/opencode/skills/dao", "opencode"},
                           {".agents/skills/dao", "agents"}};
      size_t uH = 0u;
      for (uH = 0u; uH < (sizeof(s_astHomeDirs) / sizeof(s_astHomeDirs[0])); uH++)
      {
        dao_sb_clear(&stTmp);
        (void)dao_plat_path_join(&stTmp, acHome, s_astHomeDirs[uH].pcRel);
        if (DM_TRUE == dao_plat_path_is_dir(stTmp.pcData))
        {
          (void)dao_sv_push(&stHosts, s_astHomeDirs[uH].pcHost);
        }
      }
    }
    if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
    {
      dao_sb_clear(&stTmp);
      (void)dao_plat_path_join(&stTmp, pcRoot, ".agents/skills/dao");
      if (DM_TRUE == dao_plat_path_is_dir(stTmp.pcData))
      {
        (void)dao_sv_push(&stHosts, "project-agents");
      }
    }
    if (stHosts.uLen > 0u)
    {
      size_t uH = 0u;
      bPluginDir = DM_TRUE;
      for (uH = 0u; uH < stHosts.uLen; uH++)
      {
        if (uH > 0u)
        {
          (void)dao_sb_append_ch(&stHostList, '+');
        }
        (void)dao_sb_append(&stHostList, stHosts.ppcItems[uH]);
      }
    }
    if (NULL != pcRoot)
    {
      dao_inject_res_st stInj;
      dao_error_st stInjErr;
      (void)dao_plat_path_join(&stTmp, pcRoot, "AGENTS.md");
      dao_err_clear(&stInjErr);
      if (DAO_ERR_OK == dao_inject_agents(stTmp.pcData, DM_TRUE, &stInj, &stInjErr))
      {
        bAgentsMarked = stInj.bUpToDate;
      }
    }
    (void)dao_lock_check(pcRoot, NULL, &stLock);
    dao_sb_clear(&stMsg);
    if (stHostList.uLen > 0u)
    {
      (void)dao_sb_appendf(&stMsg,
                           "plugin_dir=%s (hosts=%s), agents_injected=%s, framework_locked=%s",
                           (DM_TRUE == bPluginDir) ? "yes" : "no", stHostList.pcData,
                           (DM_TRUE == bAgentsMarked) ? "yes" : "no",
                           (DM_TRUE == stLock.bLocked) ? "yes" : "no");
    }
    else
    {
      (void)dao_sb_appendf(&stMsg, "plugin_dir=%s, agents_injected=%s, framework_locked=%s",
                           (DM_TRUE == bPluginDir) ? "yes" : "no",
                           (DM_TRUE == bAgentsMarked) ? "yes" : "no",
                           (DM_TRUE == stLock.bLocked) ? "yes" : "no");
    }
    dao__doc_push_item(pstItems, "ai_host_integration", "ok", stMsg.pcData);
    {
      dao_inject_host_audit_st stHostAudit;
      dao_sb_st stAuditDetail;
      dao_error_st stAuditErr;
      dao_err_code_et eAuditRc = DAO_ERR_OK;
      dao_json_st *pstRow = NULL;
      const char *pcBlk = NULL;
      const char *pcOut = NULL;

      memset(&stHostAudit, 0, sizeof(stHostAudit));
      dao_sb_init(&stAuditDetail);
      dao_err_clear(&stAuditErr);
      eAuditRc = dao_inject_host_audit(NULL, DM_FALSE, &stHostAudit, &stAuditDetail, &stAuditErr);
      pcBlk = ('\0' != stHostAudit.acBlockSha12[0]) ? stHostAudit.acBlockSha12 : "";
      pcOut = ('\0' != stHostAudit.acOutsideSha12[0]) ? stHostAudit.acOutsideSha12 : "";
      dao_sb_clear(&stMsg);
      if (DAO_ERR_OK != eAuditRc)
      {
        bOk = DM_FALSE;
        (void)dao_sb_appendf(&stMsg, "%s, block_sha12=%s, outside_sha12=%s", stAuditErr.acMessage,
                             ('\0' != pcBlk[0]) ? pcBlk : "-", ('\0' != pcOut[0]) ? pcOut : "-");
      }
      else
      {
        (void)dao_sb_appendf(&stMsg,
                             "hosts=%u, managed=%u, conflicts=0, parity=ok, block_sha12=%s, "
                             "outside_sha12=%s",
                             (unsigned)stHostAudit.u32HostsFound,
                             (unsigned)stHostAudit.u32ManagedHosts,
                             ('\0' != pcBlk[0]) ? pcBlk : "-", ('\0' != pcOut[0]) ? pcOut : "-");
      }
      pstRow = dao_json_new_obj();
      if (NULL != pstRow)
      {
        (void)dao_json_obj_set(pstRow, "name", dao_json_new_str("agents_host_parity"));
        (void)dao_json_obj_set(pstRow, "status",
                               dao_json_new_str((DAO_ERR_OK == eAuditRc) ? "ok" : "error"));
        (void)dao_json_obj_set(pstRow, "detail", dao_json_new_str(stMsg.pcData));
        (void)dao_json_obj_set(pstRow, "block_sha12", dao_json_new_str(pcBlk));
        (void)dao_json_obj_set(pstRow, "outside_sha12", dao_json_new_str(pcOut));
        if (DAO_ERR_OK != dao_json_arr_push(pstItems, pstRow))
        {
          dao_json_free(pstRow);
        }
      }
      dao_sb_free(&stAuditDetail);
    }
    dao_lock_info_free(&stLock);
    dao_sb_free(&stHostList);
    dao_sv_free(&stHosts);
  }

  /* 6. 纯净本机模式确认 */
  {
    char acHub[256];
    bool_t bHasHub = (DM_OK == dao_plat_getenv("TRACKER_HUB_URL", acHub, sizeof(acHub))) ? DM_TRUE
                                                                                         : DM_FALSE;
    dao__doc_push_item(
        pstItems, "pure_local_mode", "ok",
        (DM_TRUE == bHasHub)
            ? "remote tracker hub configured (TRACKER_HUB_URL)"
            : "pure local mode active (no external tracker/network required)");
  }

  /* 7. 双层 Harness 适配层探测与消费闭环 */
  {
    char acOrch[32];
    char acRt[32];
    const dao_json_st *pstAh = NULL;
    const dao_json_st *pstCards = NULL;
    const dao_json_st *pstCaps = NULL;
    dao_sb_st stCardList;
    size_t uC = 0u;
    bool_t bEv = DM_FALSE;
    bool_t bDefer = DM_FALSE;
    bool_t bSlice = DM_FALSE;

    dao_probe_detect_orchestrator(NULL, acOrch, sizeof(acOrch));
    dao_probe_detect_runtime(NULL, NULL, NULL, DM_FALSE, acRt, sizeof(acRt));
    dao_probe_build_active_harness((DM_TRUE == bHasCfg) ? &stCfg : NULL, acOrch, acRt, pstRootObj);
    pstAh = dao_json_obj_get(pstRootObj, "active_harness");
    pstCards = (NULL != pstAh) ? dao_json_obj_get(pstAh, "cards") : NULL;
    pstCaps = (NULL != pstAh) ? dao_json_obj_get(pstAh, "capabilities") : NULL;
    dao_sb_init(&stCardList);
    if ((NULL != pstCards) && (DAO_JSON_ARR == pstCards->eType))
    {
      for (uC = 0u; uC < pstCards->u.stArr.uLen; uC++)
      {
        const dao_json_st *pstIt = pstCards->u.stArr.ppstItems[uC];
        if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType))
        {
          if (stCardList.uLen > 0u)
          {
            (void)dao_sb_append_ch(&stCardList, '+');
          }
          (void)dao_sb_append(&stCardList, pstIt->u.pcStr);
        }
      }
    }
    if ((NULL != pstCaps) && (DAO_JSON_OBJ == pstCaps->eType))
    {
      const dao_json_st *pstB = dao_json_obj_get(pstCaps, "event_driven_wake");
      if ((NULL != pstB) && (DAO_JSON_BOOL == pstB->eType))
      {
        bEv = pstB->u.bVal;
      }
      pstB = dao_json_obj_get(pstCaps, "supports_defer_handoff");
      if ((NULL != pstB) && (DAO_JSON_BOOL == pstB->eType))
      {
        bDefer = pstB->u.bVal;
      }
      pstB = dao_json_obj_get(pstCaps, "role_slice_memory");
      if ((NULL != pstB) && (DAO_JSON_BOOL == pstB->eType))
      {
        bSlice = pstB->u.bVal;
      }
    }
    dao_sb_clear(&stMsg);
    (void)dao_sb_appendf(&stMsg,
                         "orchestrator=%s, runtime=%s, cards=%s, wake=%s, defer_handoff=%s, "
                         "role_slice=%s",
                         acOrch, acRt, (stCardList.uLen > 0u) ? stCardList.pcData : "none",
                         (DM_TRUE == bEv) ? "yes" : "no", (DM_TRUE == bDefer) ? "yes" : "no",
                         (DM_TRUE == bSlice) ? "yes" : "no");
    dao__doc_push_item(pstItems, "active_harness", "ok", stMsg.pcData);
    dao_sb_free(&stCardList);
  }
  /* 8. 跨机账本回流只读体检（DAO-080 M3.4：纯本地只读，0 网络，禁 git push） */
  dao__doc_check_cross_host_records(pcRoot, pstItems);
  /* 9. v5 孤儿根账本只读体检（DAO-083 ISSUE-02：仅 v5 存在 <root>/data/records/ 下 jsonl 时告警） */
  dao__doc_check_orphan_root_records(pcRoot, pstItems);
  /* 10-11. 可选 LAN Hub 连通性及本地孤儿提案差集预警（DAO-107/115：未配置或服务端内部跳过时 0 网络） */
  dao__doc_check_hub_connectivity(bSkipHubProbe, pcRoot, pstItems, &bOk);

  /* 12. 卡库只读体检挂载（DAO-147 / S1228-183507：纯本地只读，仅 ok/warn 永不阻断 bOk） */
  if (DM_FALSE == bHasCfg)
  {
    dao__doc_push_item(pstItems, "card_health", "ok", "skipped (config unavailable)");
  }
  else
  {
    dao_sv_st stHFlows;
    dao_sb_st stHDetail;
    const char *pcFirstWarnFlow = NULL;
    size_t uWarnCnt = 0u;
    size_t uFi = 0u;

    dao_sv_init(&stHFlows);
    dao_sb_init(&stHDetail);
    if ((NULL != pcFlow) && ('\0' != pcFlow[0]))
    {
      (void)dao_sv_push(&stHFlows, pcFlow);
    }
    else if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
    {
      dao_sb_st stDir;
      dao_sb_init(&stDir);
      (void)dao_sb_appendf(&stDir, "%s/ti/config.toml", pcRoot);
      if (DM_TRUE == dao_plat_path_is_file(stDir.pcData))
      {
        (void)dao_sv_push(&stHFlows, "ti");
      }
      dao_sb_clear(&stDir);
      (void)dao_sb_appendf(&stDir, "%s/yong", pcRoot);
      if (DM_TRUE == dao_plat_path_is_dir(stDir.pcData))
      {
        dao_sv_st stYong;
        dao_sv_init(&stYong);
        (void)dao_plat_scandir(stDir.pcData, dao__doc_collect_flows_cb, &stYong);
        dao_sv_sort(&stYong);
        for (uFi = 0u; uFi < stYong.uLen; uFi++)
        {
          dao_sb_st stCfgP;
          dao_sb_st stRecP;
          dao_sb_init(&stCfgP);
          dao_sb_init(&stRecP);
          (void)dao_sb_appendf(&stCfgP, "%s/yong/%s/config.toml", pcRoot, stYong.ppcItems[uFi]);
          (void)dao_sb_appendf(&stRecP, "%s/yong/%s/data/records", pcRoot, stYong.ppcItems[uFi]);
          if ((DM_TRUE == dao_plat_path_is_file(stCfgP.pcData)) ||
              (DM_TRUE == dao_plat_path_is_dir(stRecP.pcData)))
          {
            (void)dao_sv_push(&stHFlows, stYong.ppcItems[uFi]);
          }
          dao_sb_free(&stCfgP);
          dao_sb_free(&stRecP);
        }
        dao_sv_free(&stYong);
      }
      dao_sb_free(&stDir);
    }

    for (uFi = 0u; uFi < stHFlows.uLen; uFi++)
    {
      dao_card_health_summary_st stSum;
      dao_error_st stHErr;
      dao_err_clear(&stHErr);
      if (DAO_ERR_OK == dao_card_health_probe(pcRoot, stHFlows.ppcItems[uFi], &stSum, &stHErr))
      {
        if (stSum.uActionableTotal >= 3u)
        {
          if (uWarnCnt > 0u)
          {
            (void)dao_sb_append(&stHDetail, ", ");
          }
          else
          {
            pcFirstWarnFlow = stHFlows.ppcItems[uFi];
          }
          (void)dao_sb_appendf(&stHDetail, "%s=%zu(weak=%zu,na=%zu,unused=%zu,trial=%zu,judg=%zu)",
                               stHFlows.ppcItems[uFi], stSum.uActionableTotal,
                               stSum.uWeakOrDeclining, stSum.uHighNaClauses, stSum.uUnusedActive,
                               stSum.uTrialReady, stSum.uStaleJudgments);
          uWarnCnt++;
        }
      }
    }
    if (0u == uWarnCnt)
    {
      dao__doc_push_item(pstItems, "card_health", "ok",
                         "CLEAN_SKIP (all flows < 3 actionable items)");
    }
    else
    {
      (void)dao_sb_appendf(&stHDetail,
                           "; run: dao --flow %s --role \xe6\x80\xbb\xe7\x9b\x91 report "
                           "kind=\xe5\x8d\xa1\xe5\xba\x93\xe4\xbd\x93\xe6\xa3\x80",
                           (NULL != pcFirstWarnFlow) ? pcFirstWarnFlow : "ti");
      dao__doc_push_item(pstItems, "card_health", "warn", stHDetail.pcData);
    }
    dao_sb_free(&stHDetail);
    dao_sv_free(&stHFlows);
  }

  if (DM_TRUE == bHasCfg)
  {
    dao_config_free(&stCfg);
  }

  (void)dao_json_obj_set(pstRootObj, "ok", dao_json_new_bool(bOk));
  (void)dao_json_obj_set(pstRootObj, "version", dao_json_new_str(DAO_VERSION_STR));
  (void)dao_json_obj_set(pstRootObj, "checks", pstItems);
  (void)dao_json_obj_set(
      pstRootObj, "starter_prompt",
      dao_json_new_str("\xe8\xaf\xb7\xe5\x85\x88\xe9\x98\x85\xe8\xaf\xbb ti/skill/dao/SKILL.md "
                       "\xe4\xb8\x8e ti/shi/public/shi-ti-lead.md\xef\xbc\x8c\xe6\x8c\x89 dao "
                       "0.2.1 \xe6\xb5\x81\xe7\xa8\x8b\xe5\x90\xaf\xe5\x8a\xa8\xe5\x8d\x8f\xe4\xbd"
                       "\x9c\xe3\x80\x82"));

  eRc = dao_json_serialize(pstRootObj, DM_TRUE, pstOutJson);
  if (NULL != pbHealthy)
  {
    *pbHealthy = bOk;
  }

  dao_sb_free(&stMsg);
  dao_sb_free(&stTmp);
  dao_json_free(pstRootObj);
  return eRc;
}
