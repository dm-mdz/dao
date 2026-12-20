/**
 ******************************************************************************
 * @file    test_dao_state.c
 * @author  dao
 * @version 0.2.0
 * @brief   W2 Stage A 单元测试（TC-DAO-28 / TC-DAO-30 / TC-DAO-31 / 贝叶斯评分 / 1909 真仓对拍 /
 * SLUB 0 泄漏）。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <math.h>   /* fabs */
#include <stdio.h>  /* fprintf / printf / snprintf */
#include <stdlib.h> /* atoi */
#include <string.h> /* memset / strcmp / strlen / strstr */

static int g_iPass = 0;
static int g_iFail = 0;

#define DAO_CHECK(cond, msg)                                                                       \
  do                                                                                               \
  {                                                                                                \
    if (cond)                                                                                      \
    {                                                                                              \
      g_iPass++;                                                                                   \
    }                                                                                              \
    else                                                                                           \
    {                                                                                              \
      g_iFail++;                                                                                   \
      fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));                            \
    }                                                                                              \
  } while (0)

static void dao__mk_tmp(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
{
  char acTmp[512];
  size_t uSz = sizeof(acTmp);
  uint32 u32Rand = 0u;

  dao_sb_clear(pstOut);
  if (0 != dm_os_tmpdir(acTmp, &uSz))
  {
    (void)snprintf(acTmp, sizeof(acTmp), "/tmp");
  }
  (void)dm_random(NULL, NULL, &u32Rand, sizeof(u32Rand), 0u, NULL);
  (void)dao_sb_appendf(pstOut, "%s/dao_st_%s_%d_%u", acTmp, pcTag, (int)dm_os_getpid(),
                       (unsigned)u32Rand);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static void dao__write_raw(dm_in const char *pcDir, dm_in const char *pcName,
                           dm_in const char *pcText)
{
  dao_sb_st stPath;

  dao_sb_init(&stPath);
  (void)dao_plat_path_join(&stPath, pcDir, pcName);
  (void)dm_fs_write_atomic(stPath.pcData, pcText, strlen(pcText), 0644);
  dao_sb_free(&stPath);
  return;
}

/* ==========================================================================
 * 并发写子进程入口（供 TC-DAO-30 16 进程并发压测自调）
 * ========================================================================== */

static int dao__run_writer_worker(dm_in const char *pcRoot, dm_in const char *pcRecDir,
                                  dm_in int iWorkerId, dm_in int iCount)
{
  dao_record_store_st stStore;
  dao_actor_st stActor;
  dao_error_st stErr;
  int iIdx = 0;

  dao_mem_init();
  memset(&stActor, 0, sizeof(stActor));
  stActor.eRole = DAO_ROLE_POST;
  stActor.pcName = "worker";
  stActor.pcPlatform = "cli";
  if (DAO_ERR_OK != dao_records_store_init(pcRecDir, "shared_dev", &stStore))
  {
    return 2;
  }
  for (iIdx = 0; iIdx < iCount; iIdx++)
  {
    dao_lock_t *pstLock = NULL;
    dao_json_st *pstData = NULL;
    dao_append_req_st stReq;
    char acTask[32];

    dao_err_clear(&stErr);
    if (DAO_ERR_OK != dao_records_lock_acquire(pcRoot, "stress", 30u, &pstLock, &stErr))
    {
      dao_records_store_free(&stStore);
      return 3;
    }
    pstData = dao_json_new_obj();
    (void)dao_json_obj_set(pstData, "worker", dao_json_new_int(iWorkerId));
    (void)dao_json_obj_set(pstData, "seq", dao_json_new_int(iIdx));
    (void)snprintf(acTask, sizeof(acTask), "T-W%d-%d", iWorkerId, iIdx);
    memset(&stReq, 0, sizeof(stReq));
    stReq.pstActor = &stActor;
    stReq.pcKind = "searched";
    stReq.pcTask = acTask;
    stReq.pstData = pstData;
    if (DAO_ERR_OK != dao_records_append(&stStore, &stReq, NULL, &stErr))
    {
      dao_json_free(pstData);
      dao_records_lock_release(pstLock);
      dao_records_store_free(&stStore);
      return 4;
    }
    dao_json_free(pstData);
    dao_records_lock_release(pstLock);
  }
  dao_records_store_free(&stStore);
  return 0;
}

/* ==========================================================================
 * TC-DAO-28: imported 兼容 + 跨设备乱序补折 + 坏行容错 + 时钟回拨高水位 + 双传感器 + 缓存
 * ========================================================================== */

static void dao__tc_28_fold_and_compat(void)
{
  dao_sb_st stDir;
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stState;
  dao_state_cache_st stCache;
  const dao_state_st *pstCached = NULL;
  const dao_task_st *pstT = NULL;
  const dao_draft_st *pstDr = NULL;
  const dao_settled_st *pstSet = NULL;
  dao_error_st stErr;
  const char *pcDevA =
      "{\"id\":\"a1\",\"ts\":2000,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"core\",\"platform\":\"cli\"},\"kind\":\"task_"
      "started\",\"task\":\"T-1\",\"data\":{\"episode\":\"ep-001\",\"subtask\":\"S4\",\"goal\":"
      "\"g\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"flow\":"
      "\"\xe5\xbe\x80\xe4\xb8\x8a\xe5\xb8\xa6\"}}\n"
      "{\"id\":\"a2\",\"ts\":1500,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"core\",\"platform\":\"cli\"},\"kind\":\"waiting\","
      "\"task\":\"T-1\",\"data\":{\"upstream\":\"api\"}}\n"
      "{\"id\":\"a2b\",\"ts\":2050,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"core\",\"platform\":\"cli\"},\"kind\":\"selected\","
      "\"task\":\"T-1\",\"data\":{\"layer\":\"\xe6\x9c\xaf\",\"how\":\"\xe9\x80\x89\xe5\xae\x9a\","
      "\"card\":\"shu-1\"}}\n"
      "{\"id\":\"a3\",\"ts\":2100,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"core\",\"platform\":\"cli\"},\"kind\":\"usage\","
      "\"task\":\"T-1\",\"data\":{\"add\":true,\"tokens\":1000,\"peak_context\":40000,\"compact_"
      "count\":0,\"turns\":3,\"session_id\":\"s-1\"}}\n"
      "{\"id\":\"a4\",\"ts\":2200,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"core\",\"platform\":\"cli\"},\"kind\":\"usage\","
      "\"task\":\"T-1\",\"data\":{\"add\":true,\"tokens\":2000,\"peak_context\":95000,\"compact_"
      "count\":1,\"turns\":4}}\n"
      "{\"id\":\"a5\",\"ts\":2300,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"core\",\"platform\":\"cli\"},\"kind\":\"usage\","
      "\"task\":\"T-1\",\"data\":{\"add\":true,\"tokens\":500,\"peak_context\":70000,\"compact_"
      "count\":1,\"turns\":2}}\n"
      "{\"id\":\"a6\",\"ts\":2400,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe6\x80\xbb\xe7\x9b\x91\",\"name\":\"\xe6\x80\xbb\xe7\x9b\x91\",\"platform\":\"cli\"},"
      "\"kind\":\"drafted\",\"data\":{\"id\":\"D-1\",\"kind\":\"\xe6\x94\xb9\xe5\x8d\xa1\","
      "\"layer\":\"\xe6\x9c\xaf\",\"card\":\"shu-1\"}}\n"
      "{\"id\":\"a7\",\"ts\":2500,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe7\x94\xa8\xe6\x88\xb7\",\"name\":\"\xe7\x94\xa8\xe6\x88\xb7\",\"platform\":\"cli\"},"
      "\"kind\":\"settled_recorded\",\"data\":{\"id\":\"S-1\",\"content\":\"rule\",\"quote\":"
      "\"ok\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}}\n"
      "{\"id\":\"a8\",\"ts\":2600,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe6\x80\xbb\xe7\x9b\x91\",\"name\":\"\xe6\x80\xbb\xe7\x9b\x91\",\"platform\":\"cli\"},"
      "\"kind\":\"imported\",\"data\":{\"count\":3}}\n"
      "{\"id\":\"a9\",\"ts\":2700,\"device\":\"devA\",\"actor\":{\"role\":"
      "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"core\",\"platform\":\"cli\"},\"kind\":\"task_"
      "started\",\"task\":\"T-2\",\"data\":{\"episode\":\"ep-001\",\"subtask\":\"S5\",\"goal\":"
      "\"g2\"}}\n"
      "{broken_half_line\n";
  /* devB 时钟偏慢：T-2 finished(1800) / approved(1850) / settled_applied(1900) 排在 devA(2000+)
   * 之前 */
  const char *pcDevB = "{\"id\":\"b1\",\"ts\":1800,\"device\":\"devB\",\"actor\":{\"role\":"
                       "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"core\",\"platform\":\"cli\"},"
                       "\"kind\":\"finished\",\"task\":\"T-2\",\"data\":{\"outputs\":[]}}\n"
                       "{\"id\":\"b2\",\"ts\":1850,\"device\":\"devB\",\"actor\":{\"role\":"
                       "\"\xe7\x94\xa8\xe6\x88\xb7\",\"name\":\"\xe7\x94\xa8\xe6\x88\xb7\","
                       "\"platform\":\"cli\"},\"kind\":\"approved\",\"data\":{\"draft\":\"D-1\","
                       "\"decision\":\"\xe6\x89\xb9\xe5\x87\x86\"}}\n"
                       "{\"id\":\"b3\",\"ts\":1900,\"device\":\"devB\",\"actor\":{\"role\":"
                       "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"core\",\"platform\":\"cli\"},"
                       "\"kind\":\"settled_applied\",\"data\":{\"settled\":\"S-1\"}}\n";

  dao_sb_init(&stDir);
  dao__mk_tmp("tc28", &stDir);
  dao__write_raw(stDir.pcData, "devA.jsonl", pcDevA);
  dao__write_raw(stDir.pcData, "devB.jsonl", pcDevB);

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_records_store_init(stDir.pcData, "devA", &stStore),
            "TC28 store init");
  DAO_CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr), "TC28 load ok");
  DAO_CHECK((2u == stRep.uFiles) && (13u == stRep.uEvents) && (1u == stRep.stBadLines.uLen),
            "TC28 2 files, 13 valid events, 1 bad line tolerated");

  /* 验证 devA 单机时钟回拨高水位保序：a2(ts=1500, high=2000) 必排在 a1(ts=2000) 之后 */
  {
    size_t uIdx = 0u;
    size_t uPosA1 = 999u;
    size_t uPosA2 = 999u;
    for (uIdx = 0u; uIdx < stEvs.uLen; uIdx++)
    {
      if (0 == strcmp(stEvs.pstItems[uIdx].pcId, "a1"))
      {
        uPosA1 = uIdx;
      }
      if (0 == strcmp(stEvs.pstItems[uIdx].pcId, "a2"))
      {
        uPosA2 = uIdx;
      }
    }
    DAO_CHECK(uPosA1 < uPosA2, "TC28 monotonic high-water preserves a1 before rollback a2");
  }

  DAO_CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "TC28 fold ok");
  pstT = dao_state_find_task(&stState, "T-1");
  DAO_CHECK((NULL != pstT) && (NULL == pstT->pcWaiting) && (1u == pstT->uHoldsLen) &&
                (DM_TRUE == pstT->pstHolds[0].bClosed),
            "TC28 waiting auto-resumed on subsequent selected");
  DAO_CHECK((95000u == pstT->stUsage.u64PeakContext) && (2u == pstT->stUsage.u32CompactCount) &&
                (9u == pstT->stUsage.u32Turns) && (0 == strcmp(pstT->stUsage.acSessionId, "s-1")) &&
                (fabs(pstT->stUsage.dTokens - 3500.0) < 1e-6),
            "TC28 usage dual sensors max peak_context=95000, compact_count=2");
  pstT = dao_state_find_task(&stState, "T-2");
  DAO_CHECK((NULL != pstT) && (DM_TRUE == pstT->bHasFinish),
            "TC28 deferred out-of-order finished folded onto T-2");
  pstDr = dao_state_find_draft(&stState, "D-1");
  DAO_CHECK((NULL != pstDr) && (1u == pstDr->uAppsLen), "TC28 deferred approved folded onto D-1");
  pstSet = dao_state_find_settled(&stState, "S-1");
  DAO_CHECK((NULL != pstSet) && (1u == pstSet->uAppliedLen),
            "TC28 deferred settled_applied folded onto S-1");
  DAO_CHECK(1u == stState.uImportsLen, "TC28 historical imported event compatible");

  /* mtime 缓存加载 + 二次命中 */
  memset(&stCache, 0, sizeof(stCache));
  DAO_CHECK(DAO_ERR_OK == dao_state_load_cached(&stStore, &stCache, &pstCached, &stErr),
            "TC28 cache miss load ok");
  DAO_CHECK((NULL != pstCached) && (13u == pstCached->uEvents) &&
                (1u == pstCached->stBadLines.uLen),
            "TC28 cached state matches");
  DAO_CHECK(DAO_ERR_OK == dao_state_load_cached(&stStore, &stCache, &pstCached, &stErr),
            "TC28 cache hit load ok");
  dao_state_cache_free(&stCache);

  dao_state_free(&stState);
  dao_event_list_free(&stEvs);
  dao_load_report_free(&stRep);
  dao_records_store_free(&stStore);
  (void)dm_fs_rm_rf(stDir.pcData);
  dao_sb_free(&stDir);
  return;
}

/* ==========================================================================
 * TC-DAO-31: 尾残缺半行自愈追加
 * ========================================================================== */

static void dao__tc_31_torn_line_heal(void)
{
  dao_sb_st stDir;
  dao_record_store_st stStore;
  dao_actor_st stActor;
  dao_append_req_st stReq;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_error_st stErr;

  dao_sb_init(&stDir);
  dao__mk_tmp("tc31", &stDir);
  dao__write_raw(stDir.pcData, "torn_dev.jsonl", "{\"id\":\"half\",\"ts\":1");

  memset(&stActor, 0, sizeof(stActor));
  stActor.eRole = DAO_ROLE_POST;
  stActor.pcName = "core";
  stActor.pcPlatform = "cli";
  DAO_CHECK(DAO_ERR_OK == dao_records_store_init(stDir.pcData, "torn_dev", &stStore),
            "TC31 store init");
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstActor = &stActor;
  stReq.pcKind = "searched";
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_records_append(&stStore, &stReq, NULL, &stErr),
            "TC31 append #1 heals torn line");
  DAO_CHECK(DAO_ERR_OK == dao_records_append(&stStore, &stReq, NULL, &stErr), "TC31 append #2 ok");
  DAO_CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr), "TC31 load ok");
  DAO_CHECK((2u == stEvs.uLen) && (1u == stRep.stBadLines.uLen),
            "TC31 2 healed valid lines + 1 reported torn prefix");

  dao_event_list_free(&stEvs);
  dao_load_report_free(&stRep);
  dao_records_store_free(&stStore);
  (void)dm_fs_rm_rf(stDir.pcData);
  dao_sb_free(&stDir);
  return;
}

/* ==========================================================================
 * TC-DAO-30: 16 进程并发写同一 .jsonl（每进程 50 行 = 精确 800 行合法 JSON）
 * ========================================================================== */

typedef struct dao__proc_slot
{
  dm_process_st stProc;
  int64_t i64Exit;
  bool_t bDone;
} dao__proc_slot_st;

static void dao__tc30_exit_cb(dm_io dm_process_st *pstP, dm_in int64_t i64St, dm_in int iSig)
{
  dao__proc_slot_st *pstSlot = (dao__proc_slot_st *)pstP->data;

  (void)iSig;
  if (NULL != pstSlot)
  {
    pstSlot->i64Exit = i64St;
    pstSlot->bDone = DM_TRUE;
  }
  dm_close((dm_handle_st *)pstP, NULL);
  return;
}

static void dao__tc_30_concurrent_16_procs(dm_in const char *pcSelfBin)
{
  dao_sb_st stRoot;
  dao_sb_st stRecDir;
  dm_loop_st stLoop;
  dao__proc_slot_st astSlots[16];
  char aacId[16][8];
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_error_st stErr;
  int iIdx = 0;
  int iZeroExits = 0;

  dao_sb_init(&stRoot);
  dao_sb_init(&stRecDir);
  dao__mk_tmp("tc30", &stRoot);
  (void)dao_plat_path_join(&stRecDir, stRoot.pcData, "records");
  (void)dm_fs_mkdir_p(stRecDir.pcData, 0755);

  memset(astSlots, 0, sizeof(astSlots));
  DAO_CHECK(0 == dm_loop_init(&stLoop), "TC30 loop init");
  for (iIdx = 0; iIdx < 16; iIdx++)
  {
    dm_process_options_st stOpt;
    char *apcArgv[7];
    (void)snprintf(aacId[iIdx], sizeof(aacId[iIdx]), "%d", iIdx);
    apcArgv[0] = (char *)(uintptr_t)pcSelfBin;
    apcArgv[1] = "--writer";
    apcArgv[2] = stRoot.pcData;
    apcArgv[3] = stRecDir.pcData;
    apcArgv[4] = aacId[iIdx];
    apcArgv[5] = "50";
    apcArgv[6] = NULL;
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.file = pcSelfBin;
    stOpt.args = apcArgv;
    stOpt.exit_cb = dao__tc30_exit_cb;
    astSlots[iIdx].stProc.data = &astSlots[iIdx];
    DAO_CHECK(0 == dm_spawn(&stLoop, &astSlots[iIdx].stProc, &stOpt), "TC30 spawn worker");
  }
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);

  for (iIdx = 0; iIdx < 16; iIdx++)
  {
    if ((DM_TRUE == astSlots[iIdx].bDone) && (0 == astSlots[iIdx].i64Exit))
    {
      iZeroExits++;
    }
  }
  DAO_CHECK(16 == iZeroExits, "TC30 all 16 concurrent writers exited 0");

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_records_store_init(stRecDir.pcData, "shared_dev", &stStore),
            "TC30 store init");
  DAO_CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr), "TC30 load ok");
  DAO_CHECK((800u == stEvs.uLen) && (0u == stRep.stBadLines.uLen),
            "TC30 exact 800 valid JSONL lines, 0 torn/interleaved");

  dao_event_list_free(&stEvs);
  dao_load_report_free(&stRep);
  dao_records_store_free(&stStore);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRecDir);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * 贝叶斯评分引擎精确数值校验（对齐 score_expected.rs 场景 A-G 与改版）
 * ========================================================================== */

static dao_score_ev_st dao__ev_self(dm_in double dRating)
{
  dao_score_ev_st stE;
  memset(&stE, 0, sizeof(stE));
  stE.bUse = DM_TRUE;
  stE.eSrc = DAO_SRC_SELF;
  stE.dRating = dRating;
  stE.bHasRating = DM_TRUE;
  return stE;
}

static dao_score_ev_st dao__ev_qc(dm_in bool_t bPass)
{
  dao_score_ev_st stE;
  memset(&stE, 0, sizeof(stE));
  stE.eSrc = DAO_SRC_QC;
  stE.bPass = bPass;
  stE.bHasPass = DM_TRUE;
  return stE;
}

static void dao__tc_score_bayesian_parity(void)
{
  dao_config_st stCfg;
  dao_score_engine_st stE;
  double dS = 0.0;
  int iIdx = 0;

  (void)dao_config_default(&stCfg);

  /* Scenario A: good tool (80.8345, 可用) */
  dao_score_engine_init(DAO_LAYER_QI, &stCfg.stScore, &stE);
  for (iIdx = 0; iIdx < 12; iIdx++)
  {
    dao_score_ev_st stU = dao__ev_self((0 != (iIdx % 3)) ? 5.0 : 4.0);
    dao_score_ev_st stQ = dao__ev_qc(DM_TRUE);
    stU.dCheck = 1.0;
    stU.bHasCheck = DM_TRUE;
    stU.dCost = 1.0;
    stU.bHasCost = DM_TRUE;
    (void)dao_score_engine_apply(&stE, &stU, &stCfg.stScore);
    (void)dao_score_engine_apply(&stE, &stQ, &stCfg.stScore);
  }
  {
    dao_score_ev_st stSm = dao__ev_self(4.0);
    stSm.eLevel = DAO_PROB_SMALL;
    stSm.eReason = DAO_REASON_CARD_WRONG;
    dS = dao_score_engine_apply(&stE, &stSm, &stCfg.stScore);
  }
  DAO_CHECK((fabs(dS - 80.8345) < 0.05) && (DAO_GRADE_OK == stE.eState),
            "SCORE Scenario A exact match (80.8345, 可用)");

  /* Scenario B: bragging card (44.6668, 存疑, self_w=0.20) */
  dao_score_engine_init(DAO_LAYER_SHU, &stCfg.stScore, &stE);
  {
    dao_score_ev_st stU5 = dao__ev_self(5.0);
    dao_score_ev_st stQcOk = dao__ev_qc(DM_TRUE);
    dao_score_ev_st stQcNeg;
    dao_score_ev_st stUserBad;
    memset(&stQcNeg, 0, sizeof(stQcNeg));
    stQcNeg.eSrc = DAO_SRC_QC;
    stQcNeg.bPass = DM_FALSE;
    stQcNeg.bHasPass = DM_TRUE;
    stQcNeg.eLevel = DAO_PROB_MEDIUM;
    stQcNeg.eReason = DAO_REASON_CARD_WRONG;
    stQcNeg.bInflate = DM_TRUE;
    memset(&stUserBad, 0, sizeof(stUserBad));
    stUserBad.eSrc = DAO_SRC_USER;
    stUserBad.dRating = 1.0;
    stUserBad.bHasRating = DM_TRUE;
    stUserBad.eLevel = DAO_PROB_MEDIUM;
    stUserBad.eReason = DAO_REASON_CARD_WRONG;
    stUserBad.bInflate = DM_TRUE;
    (void)dao_score_engine_apply(&stE, &stU5, &stCfg.stScore);
    (void)dao_score_engine_apply(&stE, &stQcNeg, &stCfg.stScore);
    (void)dao_score_engine_apply(&stE, &stU5, &stCfg.stScore);
    (void)dao_score_engine_apply(&stE, &stQcOk, &stCfg.stScore);
    (void)dao_score_engine_apply(&stE, &stU5, &stCfg.stScore);
    (void)dao_score_engine_apply(&stE, &stUserBad, &stCfg.stScore);
    (void)dao_score_engine_apply(&stE, &stU5, &stCfg.stScore);
    (void)dao_score_engine_apply(&stE, &stQcNeg, &stCfg.stScore);
    dS = dao_score_engine_apply(&stE, &stU5, &stCfg.stScore);
  }
  DAO_CHECK((fabs(dS - 44.6668) < 0.05) && (DAO_GRADE_DOUBT == stE.eState) &&
                (fabs(stE.dSelfW - 0.2) < 0.01),
            "SCORE Scenario B exact match (44.6668, 存疑, self_w=0.20)");

  /* Revision keeps band: 80.5135 -> 76.9367 (still 好用) */
  dao_score_engine_init(DAO_LAYER_SHU, &stCfg.stScore, &stE);
  for (iIdx = 0; iIdx < 15; iIdx++)
  {
    dao_score_ev_st stU = dao__ev_self(5.0);
    dao_score_ev_st stQ = dao__ev_qc(DM_TRUE);
    stU.dCheck = 1.0;
    stU.bHasCheck = DM_TRUE;
    stU.dCost = 1.0;
    stU.bHasCost = DM_TRUE;
    (void)dao_score_engine_apply(&stE, &stU, &stCfg.stScore);
    (void)dao_score_engine_apply(&stE, &stQ, &stCfg.stScore);
  }
  {
    dao_score_ev_st stBad;
    dao_score_ev_st stRev;
    memset(&stBad, 0, sizeof(stBad));
    stBad.bUse = DM_TRUE;
    stBad.eSrc = DAO_SRC_QC;
    stBad.bPass = DM_FALSE;
    stBad.bHasPass = DM_TRUE;
    stBad.eLevel = DAO_PROB_MEDIUM;
    stBad.eReason = DAO_REASON_CARD_WRONG;
    dS = dao_score_engine_apply(&stE, &stBad, &stCfg.stScore);
    DAO_CHECK((fabs(dS - 80.5135) < 0.05) && (DAO_GRADE_GOOD == stE.eState),
              "SCORE Revision pre-revise exact (80.5135, 好用)");
    memset(&stRev, 0, sizeof(stRev));
    stRev.bRevise = DM_TRUE;
    dS = dao_score_engine_apply(&stE, &stRev, &stCfg.stScore);
    DAO_CHECK((fabs(dS - 76.9367) < 0.05) && (DAO_GRADE_GOOD == stE.eState),
              "SCORE Revision post-revise keeps band (76.9367, 好用)");
  }
  dao_config_free(&stCfg);
  return;
}

/* ==========================================================================
 * 真实 1,909 条历史记录加载 + 折叠 + 评分对拍（仅当 DAO_TEST_REPO_ROOT 存在 records 时执行）
 * ========================================================================== */

static void dao__tc_real_1909_records(void)
{
  char acRepo[1024];
  dao_sb_st stRecDir;
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stState;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_scores_st stScores;
  dao_error_st stErr;
  size_t uIdx = 0u;
  size_t uUsed = 0u;

  if (DM_OK != dao_plat_getenv("DAO_TEST_REPO_ROOT", acRepo, sizeof(acRepo)))
  {
    return;
  }
  dao_sb_init(&stRecDir);
  (void)dao_plat_path_join(&stRecDir, acRepo, "yong/video-flow/data/records");
  if (DM_FALSE == dao_plat_path_is_dir(stRecDir.pcData))
  {
    dao_sb_free(&stRecDir);
    return;
  }

  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_records_store_init(stRecDir.pcData, NULL, &stStore),
            "REAL1909 store init");
  DAO_CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr), "REAL load ok");
  DAO_CHECK((stRep.uFiles > 0u) && (stRep.uEvents > 0u) && (0u == stRep.stBadLines.uLen),
            "REAL records loaded with 0 bad lines");

  DAO_CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "REAL fold ok");
  DAO_CHECK(stState.uTasksLen > 0u, "REAL tasks > 0");
  DAO_CHECK(dao_state_open_task_count(&stState) <= stState.uTasksLen, "REAL open_tasks <= tasks");

  DAO_CHECK(DAO_ERR_OK == dao_config_load(acRepo, "video-flow", &stCfg, &stErr),
            "REAL config load");
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(acRepo, "video-flow", &stLib, &stErr), "REAL lib load");
  DAO_CHECK(DAO_ERR_OK == dao_score_compute(&stLib, &stState, &stCfg, &stScores),
            "REAL score compute ok");
  DAO_CHECK(stScores.uLen == stLib.uLen, "REAL score count matches lib cards");
  for (uIdx = 0u; uIdx < stScores.uLen; uIdx++)
  {
    DAO_CHECK((stScores.pstItems[uIdx].dScore >= 0.0) && (stScores.pstItems[uIdx].dScore <= 100.0),
              "REAL card score in [0, 100]");
    if (stScores.pstItems[uIdx].u32Uses > 0u)
    {
      uUsed++;
    }
  }
  DAO_CHECK(uUsed > 0u, "REAL used cards > 0");

  dao_scores_free(&stScores);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  dao_state_free(&stState);
  dao_event_list_free(&stEvs);
  dao_load_report_free(&stRep);
  dao_records_store_free(&stStore);
  dao_sb_free(&stRecDir);
  return;
}

static void dao__push_scale_ev(dm_io dao_event_list_st *pstList, dm_io size_t *puCap,
                               dm_in int64 i64Ts, dm_in const char *pcKind,
                               dm_in const char *pcTask, dm_in const char *pcDataJson)
{
  dao_event_st *pstEv = NULL;
  dao_error_st stErr;
  char acId[48];

  if (pstList->uLen == *puCap)
  {
    size_t uNewCap = (0u != *puCap) ? (*puCap * 2u) : 1024u;
    dao_event_st *pstNew = (dao_event_st *)dao_mem_realloc(
        pstList->pstItems, uNewCap * sizeof(dao_event_st), DAO_MEM_TAG_STATE);
    if (NULL == pstNew)
    {
      return;
    }
    pstList->pstItems = pstNew;
    *puCap = uNewCap;
  }
  pstEv = &pstList->pstItems[pstList->uLen++];
  memset(pstEv, 0, sizeof(*pstEv));
  (void)snprintf(acId, sizeof(acId), "ev-%06zu", pstList->uLen);
  pstEv->pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
  pstEv->i64Ts = i64Ts;
  pstEv->pcDevice = dao_strdup_tag("bench", DAO_MEM_TAG_STATE);
  pstEv->stActor.eRole = DAO_ROLE_POST;
  pstEv->stActor.pcName = dao_strdup_tag("dev-alpha", DAO_MEM_TAG_STATE);
  pstEv->stActor.pcPlatform = dao_strdup_tag("cli", DAO_MEM_TAG_STATE);
  pstEv->pcKind = dao_strdup_tag(pcKind, DAO_MEM_TAG_STATE);
  if (NULL != pcTask)
  {
    pstEv->pcTask = dao_strdup_tag(pcTask, DAO_MEM_TAG_STATE);
  }
  dao_err_clear(&stErr);
  (void)dao_json_parse(pcDataJson, &pstEv->pstData, &stErr);
  return;
}

static void dao__tc_lib_4b_bsearch(void)
{
  char acTmp[512];
  size_t uTmpSz = sizeof(acTmp);
  dao_sb_st stRoot;
  dao_sb_st stCardDir;
  dao_sb_st stPath;
  dao_lib_st stLib;
  dao_error_st stErr;
  size_t uIdx = 0u;
  size_t uHits = 0u;
  bool_t bSorted = DM_TRUE;

  if (0 != dm_os_tmpdir(acTmp, &uTmpSz))
  {
    DAO_CHECK(DM_FALSE, "LIB-BSEARCH dm_os_tmpdir succeeded");
    return;
  }
  dao_sb_init(&stRoot);
  dao_sb_init(&stCardDir);
  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stRoot, "%s/dao_lib_bsearch_%llu", acTmp, (unsigned long long)dm_hrtime());
  (void)dao_plat_path_join(&stCardDir, stRoot.pcData, "ti/dao/public");
  (void)dm_fs_mkdir_p(stCardDir.pcData, 0755);

  for (uIdx = 0u; uIdx < 500u; uIdx++)
  {
    char acFile[64];
    char acBody[256];
    size_t uScrambled = (uIdx * 137u + 41u) % 500u;
    (void)snprintf(acFile, sizeof(acFile), "card-%04zu.md", uScrambled);
    (void)snprintf(acBody, sizeof(acBody),
                   "---\nid: card-%04zu\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
                   "title: card %04zu\nuse_when: test\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                   "version: 1\n---\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. ok\n",
                   uScrambled, uScrambled);
    (void)dao_plat_path_join(&stPath, stCardDir.pcData, acFile);
    (void)dm_fs_write_atomic(stPath.pcData, acBody, strlen(acBody), 0644);
  }
  dao_err_clear(&stErr);
  DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, NULL, &stLib, &stErr),
            "LIB-BSEARCH loaded 500-card synthetic library");
  DAO_CHECK(500u == stLib.uLen, "LIB-BSEARCH card count == 500");
  DAO_CHECK((NULL != stLib.pu32IdOrder) && (500u == stLib.uIdOrderLen),
            "LIB-BSEARCH 4B sorted index built for all 500 cards");
  for (uIdx = 1u; uIdx < stLib.uIdOrderLen; uIdx++)
  {
    const char *pcPrev = stLib.pstCards[stLib.pu32IdOrder[uIdx - 1u]].pcId;
    const char *pcCur = stLib.pstCards[stLib.pu32IdOrder[uIdx]].pcId;
    if (strcmp(pcPrev, pcCur) >= 0)
    {
      bSorted = DM_FALSE;
      break;
    }
  }
  DAO_CHECK(DM_TRUE == bSorted, "LIB-BSEARCH pu32IdOrder strictly lexicographically sorted");
  for (uIdx = 0u; uIdx < 500u; uIdx++)
  {
    char acKey[32];
    const dao_card_st *pstC = NULL;
    (void)snprintf(acKey, sizeof(acKey), "card-%04zu", uIdx);
    pstC = dao_lib_get(&stLib, acKey);
    if ((NULL != pstC) && (0 == strcmp(pstC->pcId, acKey)))
    {
      uHits++;
    }
  }
  DAO_CHECK(500u == uHits, "LIB-BSEARCH all 500 cards found via O(log N) binary search");
  DAO_CHECK(NULL == dao_lib_get(&stLib, "card-9999"), "LIB-BSEARCH missing card returns NULL");

  dao_lib_free(&stLib);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stPath);
  dao_sb_free(&stCardDir);
  dao_sb_free(&stRoot);
  return;
}

static void dao__tc_rbtree_scale_2000(void)
{
  dao_event_list_st stEvs;
  size_t uCap = 0u;
  dao_state_st stState;
  size_t uIdx = 0u;
  size_t uTaskHits = 0u;
  size_t uAuxHits = 0u;
  int64 i64Ts = 1700000000000LL;

  memset(&stEvs, 0, sizeof(stEvs));
  for (uIdx = 0u; uIdx < 2000u; uIdx++)
  {
    char acTid[32];
    char acData[160];
    size_t uPerm = (uIdx * 733u + 19u) % 2000u;
    (void)snprintf(acTid, sizeof(acTid), "t-%04zu", uPerm);
    (void)snprintf(acData, sizeof(acData),
                   "{\"episode\":\"EP-S\",\"subtask\":\"sub-%04zu\",\"goal\":\"goal-%04zu\","
                   "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                   uPerm, uPerm);
    dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "task_started", acTid, acData);
    dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "viewed", acTid, "{\"card\":\"card-0001\"}");
    dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "finished", acTid, "{\"no_output_reason\":\"ok\"}");
  }
  for (uIdx = 0u; uIdx < 200u; uIdx++)
  {
    char acData[160];
    size_t uPerm = (uIdx * 73u + 7u) % 200u;
    (void)snprintf(acData, sizeof(acData),
                   "{\"id\":\"dr-%04zu\",\"kind\":\"\xe6\x96\xb0\xe5\x8d\xa1\",\"card\":\"c1\"}",
                   uPerm);
    dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "drafted", NULL, acData);
    (void)snprintf(acData, sizeof(acData),
                   "{\"id\":\"jd-%04zu\",\"kind\":\"\xe6\xb5\x8b\xe8\xaf\x95\"}", uPerm);
    dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "judgment_opened", NULL, acData);
    (void)snprintf(
        acData, sizeof(acData),
        "{\"id\":\"gp-%04zu\",\"layer\":\"\xe6\x9c\xaf\",\"kind\":\"\xe7\xbc\xba\xe5\x8d\xa1\"}",
        uPerm);
    dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "gap_reported", NULL, acData);
    (void)snprintf(
        acData, sizeof(acData),
        "{\"id\":\"st-%04zu\",\"content\":\"rule-%04zu\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}",
        uPerm, uPerm);
    dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "settled_recorded", NULL, acData);
  }
  DAO_CHECK(6800u == stEvs.uLen, "RBTREE-SCALE constructed 6,800 events");
  DAO_CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState),
            "RBTREE-SCALE folded 2,000 tasks + 6,800 events");
  DAO_CHECK(NULL != stState.pstIdx, "RBTREE-SCALE internal DM rbtree index active");
  DAO_CHECK(2000u == stState.uTasksLen, "RBTREE-SCALE tasks == 2000");
  DAO_CHECK(200u == stState.uDraftsLen, "RBTREE-SCALE drafts == 200");
  DAO_CHECK(200u == stState.uJudgsLen, "RBTREE-SCALE judgments == 200");
  DAO_CHECK(200u == stState.uGapsLen, "RBTREE-SCALE gaps == 200");
  DAO_CHECK(200u == stState.uSettledLen, "RBTREE-SCALE settled == 200");

  for (uIdx = 0u; uIdx < 2000u; uIdx++)
  {
    char acTid[32];
    const dao_task_st *pstT = NULL;
    (void)snprintf(acTid, sizeof(acTid), "t-%04zu", uIdx);
    pstT = dao_state_find_task(&stState, acTid);
    if ((NULL != pstT) && (0 == strcmp(pstT->pcId, acTid)) && (1u == pstT->uViewCount) &&
        (DM_TRUE == pstT->bHasFinish))
    {
      uTaskHits++;
    }
  }
  DAO_CHECK(2000u == uTaskHits,
            "RBTREE-SCALE all 2,000 tasks hit via DM rbtree with exact folded state");
  DAO_CHECK(NULL == dao_state_find_task(&stState, "t-9999"),
            "RBTREE-SCALE missing task returns NULL");

  for (uIdx = 0u; uIdx < 200u; uIdx++)
  {
    char acDr[32];
    char acJd[32];
    char acGp[32];
    char acSt[32];
    (void)snprintf(acDr, sizeof(acDr), "dr-%04zu", uIdx);
    (void)snprintf(acJd, sizeof(acJd), "jd-%04zu", uIdx);
    (void)snprintf(acGp, sizeof(acGp), "gp-%04zu", uIdx);
    (void)snprintf(acSt, sizeof(acSt), "st-%04zu", uIdx);
    if ((NULL != dao_state_find_draft(&stState, acDr)) &&
        (NULL != dao_state_find_judgment(&stState, acJd)) &&
        (NULL != dao_state_find_gap(&stState, acGp)) &&
        (NULL != dao_state_find_settled(&stState, acSt)))
    {
      uAuxHits++;
    }
  }
  DAO_CHECK(200u == uAuxHits,
            "RBTREE-SCALE all 200 drafts/judgments/gaps/settled hit via DM rbtree");
  DAO_CHECK(NULL == dao_state_find_draft(&stState, "dr-9999"),
            "RBTREE-SCALE missing draft returns NULL");

  dao_state_free(&stState);
  dao_event_list_free(&stEvs);
  return;
}

static void dao__tc_idx_edges_and_overwrite(void)
{
  char acTmp[512];
  size_t uTmpSz = sizeof(acTmp);
  dao_sb_st stRoot;
  dao_sb_st stCardDir;
  dao_sb_st stPath;
  dao_lib_st stLib;
  dao_error_st stErr;
  dao_event_list_st stEvs;
  size_t uCap = 0u;
  dao_state_st stState;
  const dao_task_st *pstT = NULL;
  const dao_draft_st *pstDr = NULL;
  const dao_settled_st *pstS = NULL;
  int64 i64Ts = 1710000000000LL;

  /* 1. 空卡库（0 卡）与单卡（1 卡）二分查找边界 */
  if (0 == dm_os_tmpdir(acTmp, &uTmpSz))
  {
    dao_sb_init(&stRoot);
    dao_sb_init(&stCardDir);
    dao_sb_init(&stPath);
    (void)dao_sb_appendf(&stRoot, "%s/dao_lib_edge_%llu", acTmp, (unsigned long long)dm_hrtime());
    (void)dao_plat_path_join(&stCardDir, stRoot.pcData, "ti/dao/public");
    (void)dm_fs_mkdir_p(stCardDir.pcData, 0755);

    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, NULL, &stLib, &stErr),
              "IDX-EDGE empty 0-card repo loads cleanly");
    DAO_CHECK(0u == stLib.uLen, "IDX-EDGE 0-card len == 0");
    DAO_CHECK(NULL == dao_lib_get(&stLib, "any"), "IDX-EDGE 0-card lookup returns NULL");
    dao_lib_free(&stLib);

    (void)dao_plat_path_join(&stPath, stCardDir.pcData, "solo-card.md");
    {
      const char *pcSolo =
          "---\nid: solo-card\nlayer: \xe9\x81\x93\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
          "title: solo\nuse_when: test\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
          "version: 1\n---\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. ok\n";
      (void)dm_fs_write_atomic(stPath.pcData, pcSolo, strlen(pcSolo), 0644);
    }
    dao_err_clear(&stErr);
    DAO_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, NULL, &stLib, &stErr),
              "IDX-EDGE 1-card repo loads cleanly");
    DAO_CHECK((1u == stLib.uLen) && (NULL != stLib.pu32IdOrder) && (1u == stLib.uIdOrderLen),
              "IDX-EDGE 1-card 4B index ready");
    DAO_CHECK(NULL != dao_lib_get(&stLib, "solo-card"), "IDX-EDGE 1-card hit");
    DAO_CHECK(NULL == dao_lib_get(&stLib, "aaa"), "IDX-EDGE 1-card miss < solo");
    DAO_CHECK(NULL == dao_lib_get(&stLib, "zzz"), "IDX-EDGE 1-card miss > solo");
    dao_lib_free(&stLib);

    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stPath);
    dao_sb_free(&stCardDir);
    dao_sb_free(&stRoot);
  }

  /* 2. 空状态（0 实体）与单实体红黑树边界 */
  memset(&stEvs, 0, sizeof(stEvs));
  DAO_CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "IDX-EDGE empty 0-event fold ok");
  DAO_CHECK(NULL == dao_state_find_task(&stState, "t-1"), "IDX-EDGE 0-task find returns NULL");
  DAO_CHECK(NULL == dao_state_find_settled(&stState, "s-1"),
            "IDX-EDGE 0-settled find returns NULL");
  dao_state_free(&stState);

  dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "task_started", "t-solo",
                     "{\"episode\":\"EP-1\",\"subtask\":\"s1\",\"goal\":\"goal1\","
                     "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}");
  DAO_CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "IDX-EDGE 1-task fold ok");
  DAO_CHECK(NULL != dao_state_find_task(&stState, "t-solo"), "IDX-EDGE 1-task hit");
  DAO_CHECK(NULL == dao_state_find_task(&stState, "t-aaa"), "IDX-EDGE 1-task miss");
  dao_state_free(&stState);

  /* 3. IDX-01: 同名 task_started / drafted / settled_recorded（先 changed + applied）原地覆写零泄漏
   */
  dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "task_started", "t-solo",
                     "{\"episode\":\"EP-2\",\"subtask\":\"s2\",\"goal\":\"goal-overwrite\","
                     "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}");
  dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "drafted", NULL,
                     "{\"id\":\"dr-dup\",\"kind\":\"\xe6\x96\xb0\xe5\x8d\xa1\",\"card\":\"c1\"}");
  dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "drafted", NULL,
                     "{\"id\":\"dr-dup\",\"kind\":\"\xe6\x96\xb0\xe5\x8d\xa1\",\"card\":\"c2\"}");
  dao__push_scale_ev(
      &stEvs, &uCap, i64Ts++, "settled_recorded", NULL,
      "{\"id\":\"st-dup\",\"content\":\"v1\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}");
  dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "settled_changed", NULL,
                     "{\"settled\":\"st-dup\",\"action\":\"\xe6\x92\xa4\xe5\x9b\x9e\","
                     "\"content\":\"v1b\",\"note\":\"hist-entry\"}");
  dao__push_scale_ev(&stEvs, &uCap, i64Ts++, "settled_applied", NULL,
                     "{\"settled\":\"st-dup\",\"what\":\"applied-item\",\"episode\":\"EP-2\","
                     "\"time\":\"00:10\",\"task\":\"t-solo\"}");
  dao__push_scale_ev(
      &stEvs, &uCap, i64Ts++, "settled_recorded", NULL,
      "{\"id\":\"st-dup\",\"content\":\"v2-overwritten\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}");

  DAO_CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "IDX-01 overwrite fold succeeded");
  DAO_CHECK(1u == stState.uTasksLen, "IDX-01 duplicate task_started kept 1 task slot");
  DAO_CHECK(1u == stState.uDraftsLen, "IDX-01 duplicate drafted kept 1 draft slot");
  DAO_CHECK(1u == stState.uSettledLen, "IDX-01 duplicate settled_recorded kept 1 settled slot");
  pstT = dao_state_find_task(&stState, "t-solo");
  pstDr = dao_state_find_draft(&stState, "dr-dup");
  pstS = dao_state_find_settled(&stState, "st-dup");
  DAO_CHECK((NULL != pstT) && (0 == strcmp(pstT->pcGoal, "goal-overwrite")),
            "IDX-01 rbtree returns overwritten task");
  DAO_CHECK((NULL != pstDr) && (0 == strcmp(pstDr->pcCard, "c2")),
            "IDX-01 rbtree returns overwritten draft");
  DAO_CHECK((NULL != pstS) && (0 == strcmp(pstS->pcContent, "v2-overwritten")) &&
                (0u == pstS->stHistory.uLen) && (0u == pstS->uAppliedLen),
            "IDX-01 rbtree returns cleanly reset overwritten settled (0 history/applied leak)");

  dao_state_free(&stState);
  dao_event_list_free(&stEvs);
  return;
}

static void dao__tc_device_name_cap(void)
{
  char acOrig[256];
  bool_t bHadOrig = DM_FALSE;
  dao_sb_st stA;
  dao_sb_st stA2;
  dao_sb_st stB;
  dao_sb_st stDirty;
  dao_sb_st stTmp;
  dao_record_store_st stStore;
  const char *pcLongA = "macos-26-arm64-maccloud-runner-0123456789abcde-host-alpha001";
  const char *pcLongB = "macos-26-arm64-maccloud-runner-0123456789abcde-host-beta0002";
  const char *pcExact32 = "dev_0123456789_0123456789_abcdef";
  const char *pcDirty60 = "macos.26 arm64/maccloud\\runner:0123456789abcde.host alpha001";
  size_t uIdx = 0u;
  bool_t bHexOk = DM_TRUE;
  bool_t bCharsOk = DM_TRUE;

  memset(acOrig, 0, sizeof(acOrig));
  if (DM_OK == dao_plat_getenv("DAO_DEVICE", acOrig, sizeof(acOrig)))
  {
    bHadOrig = DM_TRUE;
  }

  dao_sb_init(&stA);
  dao_sb_init(&stA2);
  dao_sb_init(&stB);
  dao_sb_init(&stDirty);
  dao_sb_init(&stTmp);

  /* T1: short device name unchanged */
  (void)dm_os_setenv("DAO_DEVICE", "DEVBOX");
  DAO_CHECK((DAO_ERR_OK == dao_records_device_name(&stA)) && (6u == stA.uLen) &&
                (0 == strcmp(stA.pcData, "DEVBOX")),
            "DEV-01 short device name unchanged");

  /* T2: exact 32-char boundary unchanged */
  (void)dm_os_setenv("DAO_DEVICE", pcExact32);
  DAO_CHECK((DAO_ERR_OK == dao_records_device_name(&stA)) && (32u == stA.uLen) &&
                (0 == strcmp(stA.pcData, pcExact32)),
            "DEV-02 exact 32-char device name unchanged verbatim");

  /* T3: 60-char capped to exact 32 chars (25 prefix + '_' + 6 lowercase hex) & deterministic */
  (void)dm_os_setenv("DAO_DEVICE", pcLongA);
  DAO_CHECK(DAO_ERR_OK == dao_records_device_name(&stA), "DEV-03 60-char device name #1 ok");
  DAO_CHECK(DAO_ERR_OK == dao_records_device_name(&stA2), "DEV-03 60-char device name #2 ok");
  if ((NULL != stA.pcData) && (32u == stA.uLen))
  {
    for (uIdx = 26u; uIdx < 32u; uIdx++)
    {
      char c = stA.pcData[uIdx];
      if (!((('0' <= c) && (c <= '9')) || (('a' <= c) && (c <= 'f'))))
      {
        bHexOk = DM_FALSE;
      }
    }
  }
  else
  {
    bHexOk = DM_FALSE;
  }
  DAO_CHECK((32u == stA.uLen) && (NULL != stA.pcData) && (NULL != stA2.pcData) &&
                (0 == strcmp(stA.pcData, stA2.pcData)) &&
                (0 == memcmp(stA.pcData, "macos-26-arm64-maccloud-r", 25u)) &&
                ('_' == stA.pcData[25]) && (DM_TRUE == bHexOk),
            "DEV-03 60-char capped==32 deterministic 25+_+6hex");

  /* T4: two 60-char hosts sharing 45-char prefix yield distinct 6-hex hashes */
  (void)dm_os_setenv("DAO_DEVICE", pcLongB);
  DAO_CHECK((DAO_ERR_OK == dao_records_device_name(&stB)) && (32u == stB.uLen) &&
                (0 == memcmp(stB.pcData, "macos-26-arm64-maccloud-r", 25u)) &&
                (0 != strcmp(stA.pcData, stB.pcData)),
            "DEV-04 distinct 60-char hosts with identical 45-char prefix produce distinct hashes");

  /* T5: dot/space/slash sanitization before cap/hash */
  (void)dm_os_setenv("DAO_DEVICE", pcDirty60);
  DAO_CHECK((DAO_ERR_OK == dao_records_device_name(&stDirty)) && (32u == stDirty.uLen),
            "DEV-05 dirty 60-char hostname capped to 32");
  if (NULL != stDirty.pcData)
  {
    for (uIdx = 0u; uIdx < stDirty.uLen; uIdx++)
    {
      unsigned char uc = (unsigned char)stDirty.pcData[uIdx];
      if (!((('A' <= uc) && (uc <= 'Z')) || (('a' <= uc) && (uc <= 'z')) ||
            (('0' <= uc) && (uc <= '9')) || ('-' == uc) || ('_' == uc)))
      {
        bCharsOk = DM_FALSE;
      }
    }
  }
  else
  {
    bCharsOk = DM_FALSE;
  }
  DAO_CHECK(DM_TRUE == bCharsOk, "DEV-05 sanitized output strictly matches ASCII [A-Za-z0-9_-]");

  /* T6: dao_records_store_init direct pcDevice > 32 chars also capped & matches */
  dao__mk_tmp("devcap", &stTmp);
  DAO_CHECK(DAO_ERR_OK == dao_records_store_init(stTmp.pcData, pcLongA, &stStore),
            "DEV-06 dao_records_store_init with 60-char direct pcDevice succeeds");
  DAO_CHECK((NULL != stStore.pcDevice) && (32u == strlen(stStore.pcDevice)) &&
                (0 == strcmp(stStore.pcDevice, stA.pcData)),
            "DEV-06 direct pcDevice capped==32 and matches dao_records_device_name");
  dao_records_store_free(&stStore);

  if (DM_TRUE == bHadOrig)
  {
    (void)dm_os_setenv("DAO_DEVICE", acOrig);
  }
  else
  {
    (void)dm_os_unsetenv("DAO_DEVICE");
  }

  dao_sb_free(&stTmp);
  dao_sb_free(&stDirty);
  dao_sb_free(&stB);
  dao_sb_free(&stA2);
  dao_sb_free(&stA);
  return;
}

static void dao__tc_slub_zero_leak(void)
{
  size_t uTagCount = dm_mem_tag_count();
  size_t uTag = 0u;
  uint64 u64Leaks = 0u;

  for (uTag = 0u; uTag < uTagCount; uTag++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat((int)uTag, &stStat);
    if ((0u != stStat.u64LiveBlocks) || (0u != stStat.u64LiveBytes))
    {
      const char *pcName = dm_mem_tag_get_name((int)uTag);
      fprintf(stderr, "LEAK tag=%zu (%s): blocks=%llu bytes=%llu\n", uTag,
              (NULL != pcName) ? pcName : "?", (unsigned long long)stStat.u64LiveBlocks,
              (unsigned long long)stStat.u64LiveBytes);
      u64Leaks++;
    }
  }
  DAO_CHECK(0u == u64Leaks, "SLUB all tags live blocks==0 && live bytes==0");
  DAO_CHECK(0u == dm_mem_bad_free_count(), "SLUB dm_mem_bad_free_count()==0");
  return;
}

int main(int argc, char **argv)
{
  if ((6 == argc) && (0 == strcmp(argv[1], "--writer")))
  {
    return dao__run_writer_worker(argv[2], argv[3], atoi(argv[4]), atoi(argv[5]));
  }

  dao_mem_init();
  dao__tc_28_fold_and_compat();
  dao__tc_31_torn_line_heal();
  dao__tc_30_concurrent_16_procs((argc > 0) ? argv[0] : "test_dao_state");
  dao__tc_score_bayesian_parity();
  dao__tc_real_1909_records();
  dao__tc_lib_4b_bsearch();
  dao__tc_rbtree_scale_2000();
  dao__tc_idx_edges_and_overwrite();
  dao__tc_device_name_cap();
  dao__tc_slub_zero_leak();

  printf("test_dao_state: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
