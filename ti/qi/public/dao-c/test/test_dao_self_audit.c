/**
 ******************************************************************************
 * @file    test_dao_self_audit.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-191 L1/L2 unit tests: 8-tripwire dual radar, top-3 principal
 *          contradictions + thinking_router_ptr="shu-ti-thinking-router" +
 *          observable_outcome_target + sparrow_samples, 7d anti-burst long_unused
 *          calibration, modality_slots<=5 (scalar + SA-L2 [a,b] + 0-warn dao_card),
 *          advisory-first anti-overfit + SA-L1 change=措辞 exemption, SLUB=0.
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_iPass = 0;
static int g_iFail = 0;

#define CHECK(cond, msg)                                                                        \
  do                                                                                            \
  {                                                                                             \
    if (cond) { g_iPass++; }                                                                    \
    else { g_iFail++; fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); }       \
  } while (0)

static void sa__mk_tmp(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
{
  const char *pcTmp = getenv("TEMP");
  if ((NULL == pcTmp) || ('\0' == pcTmp[0])) pcTmp = getenv("TMPDIR");
  if ((NULL == pcTmp) || ('\0' == pcTmp[0])) pcTmp = "/tmp";
  dao_sb_clear(pstOut);
  (void)dao_sb_appendf(pstOut, "%s/dao191_%s_%llu", pcTmp, pcTag, (unsigned long long)dao_plat_now_ms());
  (void)dm_fs_rm_rf(pstOut->pcData);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
}

static void sa__write(dm_in const char *pcRoot, dm_in const char *pcRel, dm_in const char *pcBody)
{
  dao_sb_st stFull, stDir;
  const char *pcSl = NULL;
  FILE *pF = NULL;
  dao_sb_init(&stFull); dao_sb_init(&stDir);
  (void)dao_plat_path_join(&stFull, pcRoot, pcRel);
  pcSl = strrchr(stFull.pcData, '/');
  if (NULL == pcSl) pcSl = strrchr(stFull.pcData, '\\');
  if (NULL != pcSl)
  {
    (void)dao_sb_append_n(&stDir, stFull.pcData, (size_t)(pcSl - stFull.pcData));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
  }
  pF = fopen(stFull.pcData, "wb");
  if (NULL != pF)
  {
    (void)fwrite(pcBody, 1u, strlen(pcBody), pF);
    (void)fclose(pF);
  }
  dao_sb_free(&stDir); dao_sb_free(&stFull);
}

static void sa__write_valid_card(dm_in const char *pcRoot, dm_in const char *pcRel,
                                 dm_in const char *pcId, dm_in const char *pcLayer,
                                 dm_in const char *pcExtraFm)
{
  char acBuf[1024];
  (void)snprintf(
      acBuf, sizeof(acBuf),
      "---\nid: %s\nlayer: %s\nmode: \xe5\x9b\xba\xe5\xae\x9a\ntitle: T %s\n"
      "use_when: always\nnot_when: never\nproblem_types: [workflow]\n"
      "preconditions:\n  - p1\n  - p2\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n%s---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\n1. p\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nnone\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\ndo\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nok\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nwhy\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nerr\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nsrc\n",
      pcId, pcLayer, pcId, (NULL != pcExtraFm) ? pcExtraFm : "");
  sa__write(pcRoot, pcRel, acBuf);
}

static dao_card_marks_st *sa__mk_mark(dm_in const char *pcCard, dm_in size_t uItem)
{
  dao_card_marks_st *pM =
      (dao_card_marks_st *)dao_mem_calloc(1u, sizeof(dao_card_marks_st), DAO_MEM_TAG_STATE);
  pM[0].pcCardId = dao_strdup_tag(pcCard, DAO_MEM_TAG_STATE);
  pM[0].uLen = 1u;
  pM[0].puItems = (size_t *)dao_mem_calloc(1u, sizeof(size_t), DAO_MEM_TAG_STATE);
  pM[0].puItems[0] = uItem;
  return pM;
}

static bool_t sa__tw_fired(dm_in const dao_json_st *pstOut, dm_in const char *pcId)
{
  const dao_json_st *pstArr = dao_json_obj_get(pstOut, "tripwires");
  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType)) return DM_FALSE;
  for (size_t uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
    const char *pcName = dao_st_jstr(pstIt, "id");
    if ((NULL != pcName) && (0 == strcmp(pcName, pcId)))
      return dao_st_jbool(pstIt, "fired", DM_FALSE);
  }
  return DM_FALSE;
}

static void tc_v2_8_tripwires_and_sparrows(void)
{
  dao_sb_st stRoot;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_state_st stSt;
  dao_call_ctx_st stCtx;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  int64 i64Now = dao_plat_now_ms();

  dao_sb_init(&stRoot); sa__mk_tmp("v2", &stRoot);
  sa__write(stRoot.pcData, "ti/config.toml",
            "[gate]\nmodality_slots = [\"general\"]\n[evolve]\nna_min_uses = 3\n");
  sa__write(stRoot.pcData, "ti/skill/dao/SKILL.md", "# dao\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-demo.md", "dao-ti-demo", "\xe9\x81\x93", NULL);

  memset(&stCfg, 0, sizeof(stCfg)); memset(&stLib, 0, sizeof(stLib));
  memset(&stSt, 0, sizeof(stSt)); memset(&stCtx, 0, sizeof(stCtx)); dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr), "V2: cfg load");
  CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr), "V2: lib load");
  stCtx.pcRoot = stRoot.pcData; stCtx.pcFlow = "ti"; stCtx.pstCfg = &stCfg; stCtx.pstLib = &stLib; stCtx.pstState = &stSt;

  /* 1. Clean repo -> BALANCED, 0 fired */
  CHECK(DAO_ERR_OK == dao_self_audit_report(&stCtx, NULL, NULL, &pstOut, &stErr), "V2-1: clean ok");
  CHECK(0 == strcmp(dao_st_jstr(dao_json_obj_get(pstOut, "bias_balance"), "diagnosis"), "BALANCED"), "V2-1: BALANCED");
  CHECK(0 == dao_json_obj_get(pstOut, "fired_count")->u.i64Val, "V2-1: 0 fired");
  dao_json_free(pstOut); pstOut = NULL;

  /* 2-10. Populate synthetic telemetry triggering R1, R2, R3, R4, R5, R6, L7, L8 simultaneously -> DUAL_TENSION */
  stSt.uRefusalsLen = 10u;
  stSt.pstRefusals = (dao_refusal_st *)dao_mem_calloc(10u, sizeof(dao_refusal_st), DAO_MEM_TAG_STATE);
  for (size_t uI = 0u; uI < 10u; uI++)
  {
    stSt.pstRefusals[uI].i64At = i64Now - 1000LL;
    stSt.pstRefusals[uI].pcCode = dao_strdup_tag("GATE_EVIDENCE_MISSING", DAO_MEM_TAG_STATE);
    stSt.pstRefusals[uI].pcMessage = dao_strdup_tag("GATE_EVIDENCE_MISSING: G-test", DAO_MEM_TAG_STATE);
    stSt.pstRefusals[uI].stActor.pcName = dao_strdup_tag("dev-1", DAO_MEM_TAG_STATE);
  }
  stSt.uTasksLen = 7u;
  stSt.pstTasks = (dao_task_st *)dao_mem_calloc(7u, sizeof(dao_task_st), DAO_MEM_TAG_STATE);
  for (size_t uI = 0u; uI < 5u; uI++)
  {
    char acId[32]; (void)snprintf(acId, sizeof(acId), "T-FIN-%zu", uI);
    stSt.pstTasks[uI].pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
    stSt.pstTasks[uI].pcWorkClass = dao_strdup_tag("coding", DAO_MEM_TAG_STATE);
    stSt.pstTasks[uI].bHasFinish = DM_TRUE;
    stSt.pstTasks[uI].stFinish.i64At = i64Now - 1000LL;
    stSt.pstTasks[uI].stFinish.pcTier = dao_strdup_tag("unspecified", DAO_MEM_TAG_STATE);
    (void)dao_kv_set(&stSt.pstTasks[uI].stFinish.stGateWaive, "G-overfit", "exempt");
    if (uI == 1u) stSt.pstTasks[uI].pcReworkOf = dao_strdup_tag("T-FIN-0", DAO_MEM_TAG_STATE);
    if (uI == 2u) stSt.pstTasks[uI].pcReworkOf = dao_strdup_tag("T-FIN-1", DAO_MEM_TAG_STATE);
  }
  /* Task 0 marks dao-ti-demo clause 1 N/A with 0 ticked -> L7 */
  /* Tasks 0..2 mark dao-ti-demo clause 1 N/A and clause 2 ticked -> L7 per-clause 100% N/A */
  for (size_t uI = 0u; uI < 3u; uI++)
  {
    stSt.pstTasks[uI].bHasBackfill = DM_TRUE;
    stSt.pstTasks[uI].stBackfill.i64At = i64Now - 1000LL;
    stSt.pstTasks[uI].stBackfill.pcAchieved =
        dao_strdup_tag("\xe8\xbe\xbe\xe5\x88\xb0", DAO_MEM_TAG_STATE);
    stSt.pstTasks[uI].stBackfill.uNotAppLen = 1u;
    stSt.pstTasks[uI].stBackfill.pstNotApp = sa__mk_mark("dao-ti-demo", 1u);
    stSt.pstTasks[uI].stBackfill.uChecklistLen = 1u;
    stSt.pstTasks[uI].stBackfill.pstChecklist = sa__mk_mark("dao-ti-demo", 2u);
  }
  /* Tasks 5,6: open overdue > 25h -> R6 */
  for (size_t uI = 5u; uI < 7u; uI++)
  {
    char acId[32]; (void)snprintf(acId, sizeof(acId), "T-OD-%zu", uI);
    stSt.pstTasks[uI].pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
    stSt.pstTasks[uI].i64Started = i64Now - (30LL * 3600000LL);
  }
  /* Reviews: 2/4 rejected -> R3 */
  stSt.uReviewsLen = 4u;
  stSt.pstReviews = (dao_review_st *)dao_mem_calloc(4u, sizeof(dao_review_st), DAO_MEM_TAG_STATE);
  for (size_t uI = 0u; uI < 4u; uI++)
  {
    stSt.pstReviews[uI].i64At = i64Now - 1000LL;
    stSt.pstReviews[uI].pcId = dao_strdup_tag("R-1", DAO_MEM_TAG_STATE);
    stSt.pstReviews[uI].pcTask = dao_strdup_tag("T-FIN-0", DAO_MEM_TAG_STATE);
    stSt.pstReviews[uI].bPass = (uI < 2u) ? DM_FALSE : DM_TRUE;
  }
  /* Traces: RED zone + MISMATCH -> R4 + R5 */
  stSt.uTracesLen = 1u;
  stSt.pstTraces = (dao_trace_snapshot_st *)dao_mem_calloc(1u, sizeof(dao_trace_snapshot_st), DAO_MEM_TAG_STATE);
  stSt.pstTraces[0].i64At = i64Now - 1000LL;
  stSt.pstTraces[0].pcTask = dao_strdup_tag("T-FIN-0", DAO_MEM_TAG_STATE);
  stSt.pstTraces[0].u32CompactCount = 2u;
  stSt.pstTraces[0].bMismatch = DM_TRUE;
  (void)snprintf(stSt.pstTraces[0].acZone, sizeof(stSt.pstTraces[0].acZone), "RED");

  CHECK(DAO_ERR_OK == dao_self_audit_report(&stCtx, NULL, NULL, &pstOut, &stErr), "V2-all: run ok");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "R1_GATE_COLLISION_SPIKE"), "V2: R1 fired");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "R2_REWORK_AND_MULTI_ROUND"), "V2: R2 fired");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "R3_QA_REJECT_AND_REPEAT_ROOT"), "V2: R3 fired");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "R4_CONTEXT_OVERWEIGHT_AND_COMPACT"), "V2: R4 fired");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "R5_CLAIM_MISMATCH_AND_UNSPEC_PROOF"), "V2: R5 fired");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "R6_OVERDUE_OPEN_TASKS"), "V2: R6 fired");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "L7_DEAD_NA_AND_FALSE_UNUSED"), "V2: L7 fired");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "L8_GATE_OVERFIT_SUSPECT"), "V2: L8 fired");
  CHECK(0 == strcmp(dao_st_jstr(dao_json_obj_get(pstOut, "bias_balance"), "diagnosis"), "DUAL_TENSION"), "V2: DUAL_TENSION");
  {
    const dao_json_st *pstPrin = dao_json_obj_get(pstOut, "principal_contradictions");
    const dao_json_st *pstTop0 = ((NULL != pstPrin) && (pstPrin->u.stArr.uLen > 0u)) ? pstPrin->u.stArr.ppstItems[0] : NULL;
    const char *pcPtr = (NULL != pstTop0) ? dao_st_jstr(pstTop0, "thinking_router_ptr") : NULL;
    const dao_json_st *pstOot = (NULL != pstTop0) ? dao_json_obj_get(pstTop0, "observable_outcome_target") : NULL;
    const dao_json_st *pstSp = (NULL != pstTop0) ? dao_json_obj_get(pstTop0, "sparrow_samples") : NULL;
    CHECK((NULL != pstPrin) && (3u == pstPrin->u.stArr.uLen), "V2: top-3 principal_contradictions");
    CHECK((NULL != pcPtr) && (0 == strncmp(pcPtr, "shu-ti-thinking-router", 22u)), "V2: canonical thinking_router_ptr");
    CHECK((NULL != pstOot) && (NULL != dao_st_jstr(pstOot, "verify_cmd")), "V2: observable_outcome_target present");
    CHECK((NULL != pstSp) && (pstSp->u.stArr.uLen > 0u), "V2: sparrow_samples present");
  }
  dao_json_free(pstOut);
  if (DM_TRUE == stCtx.bScoresReady) dao_scores_free(&stCtx.stScores);
  dao_state_free(&stSt); dao_lib_free(&stLib); dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData); dao_sb_free(&stRoot);
}

static void tc_v3_long_unused_calibration(void)
{
  dao_sb_st stRoot;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_state_st stSt;
  dao_scores_st stScores;
  dao_error_st stErr;
  int64 i64Now = dao_plat_now_ms();

  dao_sb_init(&stRoot); sa__mk_tmp("v3", &stRoot);
  sa__write(stRoot.pcData, "ti/config.toml", "[score]\nlong_unused_days = 21\nlong_unused_task_window = 60\n");
  sa__write(stRoot.pcData, "ti/skill/dao/SKILL.md", "# dao\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-c1.md", "dao-ti-c1", "\xe9\x81\x93", NULL);
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-c2.md", "dao-ti-c2", "\xe9\x81\x93", NULL);

  memset(&stCfg, 0, sizeof(stCfg)); memset(&stLib, 0, sizeof(stLib));
  memset(&stSt, 0, sizeof(stSt)); memset(&stScores, 0, sizeof(stScores)); dao_err_clear(&stErr);
  (void)dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr);
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr);

  /* Case 1: c1 used 18h ago + 80 newer finished tasks -> anti-burst 7d floor keeps bLongUnused=FALSE */
  stSt.bHasFirstTs = DM_TRUE; stSt.i64FirstTs = i64Now - (25LL * 86400000LL);
  stSt.bHasLastTs = DM_TRUE; stSt.i64LastTs = i64Now;
  stSt.uTasksLen = 81u;
  stSt.pstTasks = (dao_task_st *)dao_mem_calloc(81u, sizeof(dao_task_st), DAO_MEM_TAG_STATE);
  stSt.pstTasks[0].pcId = dao_strdup_tag("T-USE-0", DAO_MEM_TAG_STATE);
  stSt.pstTasks[0].pcSubtask = dao_strdup_tag("sub", DAO_MEM_TAG_STATE);
  stSt.pstTasks[0].i64Started = i64Now - (19LL * 3600000LL);
  stSt.pstTasks[0].bHasBackfill = DM_TRUE;
  stSt.pstTasks[0].stBackfill.i64At = i64Now - (18LL * 3600000LL);
  stSt.pstTasks[0].stBackfill.u8Effect = 5u;
  stSt.pstTasks[0].stBackfill.pcAchieved = dao_strdup_tag("\xe8\xbe\xbe\xe5\x88\xb0", DAO_MEM_TAG_STATE);
  stSt.pstTasks[0].bHasFinish = DM_TRUE;
  stSt.pstTasks[0].stFinish.i64At = i64Now - (18LL * 3600000LL);
  stSt.pstTasks[0].uStepsLen = 1u;
  stSt.pstTasks[0].pstSteps = (dao_step_st *)dao_mem_calloc(1u, sizeof(dao_step_st), DAO_MEM_TAG_STATE);
  stSt.pstTasks[0].pstSteps[0].pcCard = dao_strdup_tag("dao-ti-c1", DAO_MEM_TAG_STATE);
  stSt.pstTasks[0].pstSteps[0].i64At = i64Now - (18LL * 3600000LL);
  for (size_t uI = 1u; uI < 81u; uI++)
  {
    char acId[32]; (void)snprintf(acId, sizeof(acId), "T-BURST-%zu", uI);
    stSt.pstTasks[uI].pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
    stSt.pstTasks[uI].pcSubtask = dao_strdup_tag("sub", DAO_MEM_TAG_STATE);
    stSt.pstTasks[uI].bHasFinish = DM_TRUE;
    stSt.pstTasks[uI].stFinish.i64At = i64Now - (1000LL * (int64)(81u - uI));
  }
  CHECK(DAO_ERR_OK == dao_score_compute(&stLib, &stSt, &stCfg, &stScores), "V3-1: score compute");
  CHECK(DM_FALSE == dao_scores_find(&stScores, "dao-ti-c1")->bLongUnused,
        "V3-1: 18h elapsed + 80 burst tasks NOT flagged long_unused (7d anti-burst floor)");
  CHECK(DM_TRUE == dao_scores_find(&stScores, "dao-ti-c2")->bLongUnused,
        "V3-4: never-used card across 25d span IS flagged long_unused (V-04 parity)");
  dao_scores_free(&stScores);

  /* Case 2: c1 last used 8d ago + 80 newer finished tasks (>=60 window & >=7d floor) -> TRUE */
  stSt.pstTasks[0].stBackfill.i64At = i64Now - (8LL * 86400000LL);
  stSt.pstTasks[0].stFinish.i64At = i64Now - (8LL * 86400000LL);
  stSt.pstTasks[0].pstSteps[0].i64At = i64Now - (8LL * 86400000LL);
  CHECK(DAO_ERR_OK == dao_score_compute(&stLib, &stSt, &stCfg, &stScores), "V3-2: score compute 8d");
  CHECK(DM_TRUE == dao_scores_find(&stScores, "dao-ti-c1")->bLongUnused,
        "V3-2: 8d elapsed (>=7d floor) + 80 tasks IS flagged long_unused");
  dao_scores_free(&stScores);

  dao_state_free(&stSt); dao_lib_free(&stLib); dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData); dao_sb_free(&stRoot);
}

static void tc_v4_modality_slots_and_anti_overfit(void)
{
  dao_sb_st stRoot;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_config_st stCfg;
  dao_state_st stSt;
  dao_call_ctx_st stCtx;
  dao_json_st *pstArgs = NULL, *pstAdv = NULL;
  dao_error_st stErr;

  dao_sb_init(&stRoot); sa__mk_tmp("v4", &stRoot);
  sa__write(stRoot.pcData, "ti/config.toml",
            "[gate]\nmodality_slots = [\"ui_visible\", \"backend_cli\", \"docs_rules\", \"hardware_io\"]\n");
  sa__write(stRoot.pcData, "ti/skill/dao/SKILL.md", "# dao\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-s1.md", "dao-ti-s1", "\xe9\x81\x93",
                       "modality_slot: backend_cli\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-s2.md", "dao-ti-s2", "\xe9\x81\x93",
                       "modality_slot: [ui_visible, backend_cli]\n");

  memset(&stLib, 0, sizeof(stLib)); memset(&stRep, 0, sizeof(stRep)); dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr), "V4-1: load ok");
  CHECK(DAO_ERR_OK == dao_check_library(&stLib, NULL, &stRep), "V4-1: check ok");
  CHECK((0u == stRep.uErrors) && (0u == stRep.uWarns),
        "V4-4: scalar + multi-slot [ui_visible, backend_cli] SA-L2 pass with 0 errors & 0 warns");
  dao_check_report_free(&stRep); dao_lib_free(&stLib);

  /* Overflow > 5 slots -> MODALITY_SLOTS_OVERFLOW error */
  sa__write(stRoot.pcData, "ti/config.toml",
            "[gate]\nmodality_slots = [\"s_a\", \"s_b\", \"s_c\", \"s_d\", \"s_e\", \"s_f\"]\n");
  memset(&stLib, 0, sizeof(stLib)); memset(&stRep, 0, sizeof(stRep));
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr);
  (void)dao_check_library(&stLib, NULL, &stRep);
  CHECK(stRep.uErrors > 0u, "V4-2: 6 modality_slots rejected with MODALITY_SLOTS_OVERFLOW");
  dao_check_report_free(&stRep); dao_lib_free(&stLib);

  /* Unknown card slot -> MODALITY_SLOT_INVALID error */
  sa__write(stRoot.pcData, "ti/config.toml",
            "[gate]\nmodality_slots = [\"ui_visible\", \"backend_cli\"]\n"
            "[evolve]\nna_min_uses = 3\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-bad.md", "dao-ti-bad", "\xe9\x81\x93",
                       "modality_slot: [ui_visible, rogue_x]\n");
  memset(&stLib, 0, sizeof(stLib)); memset(&stRep, 0, sizeof(stRep));
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr);
  (void)dao_check_library(&stLib, NULL, &stRep);
  CHECK(stRep.uErrors > 0u, "V4-5: unknown card modality_slot rogue_x rejected");
  dao_check_report_free(&stRep); dao_lib_free(&stLib);

  /* Advisory-first + Opt-in Strict + SA-L1 change=措辞 exemption */
  memset(&stCfg, 0, sizeof(stCfg)); memset(&stSt, 0, sizeof(stSt)); memset(&stCtx, 0, sizeof(stCtx));
  (void)dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr);
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr);
  stCtx.pcRoot = stRoot.pcData; stCtx.pcFlow = "ti"; stCtx.pstCfg = &stCfg; stCtx.pstLib = &stLib; stCtx.pstState = &stSt;

  pstArgs = dao_json_new_obj();
  CHECK(DAO_ERR_OK == dao_anti_overfit_check_gap(&stCtx, pstArgs, "\xe7\xbc\xba\xe9\x97\xa8\xe7\xa6\x81", &pstAdv, &stErr),
        "V4-6: advisory-first report-gap kind=缺门禁 succeeds");
  CHECK((NULL != pstAdv) && (0 == strcmp(dao_st_jstr(pstAdv, "thinking_router_ptr"), "shu-ti-thinking-router#row3")),
        "V4-6: advisory attaches thinking_router_ptr");
  dao_json_free(pstAdv); pstAdv = NULL;

  dao_jset_bool(pstArgs, "strict_gate_proposal", DM_TRUE);
  CHECK(DAO_ERR_GATE == dao_anti_overfit_check_gap(&stCtx, pstArgs, "\xe7\xbc\xba\xe9\x97\xa8\xe7\xa6\x81", &pstAdv, &stErr),
        "V4-7: opt-in strict blocks missing anti_overfit");

  /* SA-L1: change=措辞 + private + kind=缺卡 exempt */
  dao_json_free(pstArgs); pstArgs = dao_json_new_obj();
  dao_jset_str(pstArgs, "change", "\xe6\x8e\xaa\xe8\xbe\x9e");
  dao_jset_bool(pstArgs, "strict_gate_proposal", DM_TRUE);
  CHECK((DAO_ERR_OK == dao_anti_overfit_check_draft(&stCtx, pstArgs, "\xe6\x94\xb9\xe5\x8d\xa1",
                                                    "dao-ti-s1", "\xe6\xb3\x95", "public", &pstAdv, &stErr)) &&
            (NULL == pstAdv),
        "V4-8 SA-L1: draft change=措辞 exempt with 0 advisory & 0 block");
  CHECK((DAO_ERR_OK == dao_anti_overfit_check_gap(&stCtx, pstArgs, "\xe7\xbc\xba\xe5\x8d\xa1", &pstAdv, &stErr)) &&
            (NULL == pstAdv),
        "V4-8: report-gap kind=缺卡 exempt");
  dao_jset_str(pstArgs, "change", "\xe5\xae\x9e\xe8\xb4\xa8");
  CHECK(DAO_ERR_GATE == dao_anti_overfit_check_draft(&stCtx, pstArgs, "\xe6\x94\xb9\xe5\x8d\xa1",
                                                     "dao-ti-s1", "\xe9\x81\x93", "public", &pstAdv, &stErr),
        "V4-9: opt-in strict draft layer=道 change=实质 missing anti_overfit blocked");
  dao_json_free(pstArgs); dao_lib_free(&stLib); dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData); dao_sb_free(&stRoot);
}

static void tc_v5_p1_1_sparrow_binding(void)
{
  dao_sb_st stRoot;
  dao_sb_st stTiEv;
  dao_sb_st stDemoEv;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_state_st stSt;
  dao_call_ctx_st stCtx;
  dao_json_st *pstArgs = NULL;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  int64 i64Now = dao_plat_now_ms();

  dao_sb_init(&stRoot);
  dao_sb_init(&stTiEv);
  dao_sb_init(&stDemoEv);
  sa__mk_tmp("v5p11", &stRoot);
  sa__write(stRoot.pcData, "ti/config.toml", "[gate]\nmodality_slots = [\"general\"]\n");
  sa__write(stRoot.pcData, "ti/skill/dao/SKILL.md", "# dao\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-a.md", "dao-ti-a", "\xe9\x81\x93", NULL);
  sa__write(stRoot.pcData, "yong/demo-flow/config.toml", "[gate]\nmodality_slots = [\"general\"]\n");
  sa__write_valid_card(stRoot.pcData, "yong/demo-flow/dao/public/dao-demo-a.md", "dao-demo-a",
                       "\xe9\x81\x93", NULL);

  for (int i = 0; i < 12; i++)
  {
    (void)dao_sb_appendf(
        &stTiEv,
        "{\"id\":\"NODEA-%d\",\"ts\":%lld,\"device\":\"NODEA\",\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\","
        "\"name\":\"dev-ti\"},\"kind\":\"refused\",\"task\":\"T1230-0100%02d-NODEA\","
        "\"data\":{\"tool\":\"dao_finish\",\"code\":\"gate\",\"message\":\"GATE_EVIDENCE_MISSING: G-ti\"}}\n",
        i, (long long)(i64Now - 5000LL + i), i);
  }
  for (int i = 0; i < 15; i++)
  {
    (void)dao_sb_appendf(
        &stDemoEv,
        "{\"id\":\"NODEB-%d\",\"ts\":%lld,\"device\":\"NODEB\",\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\","
        "\"name\":\"dev-demo\"},\"kind\":\"refused\",\"task\":\"T1230-0200%02d-NODEB\","
        "\"data\":{\"tool\":\"dao_finish\",\"code\":\"gate\",\"message\":\"backfill requires checklist object\"}}\n",
        i, (long long)(i64Now - 4000LL + i), i);
  }
  sa__write(stRoot.pcData, "ti/data/records/NODEA.jsonl", stTiEv.pcData);
  sa__write(stRoot.pcData, "yong/demo-flow/data/records/NODEB.jsonl", stDemoEv.pcData);

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stLib, 0, sizeof(stLib));
  memset(&stSt, 0, sizeof(stSt));
  memset(&stCtx, 0, sizeof(stCtx));
  dao_err_clear(&stErr);
  (void)dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr);
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr);
  stCtx.pcRoot = stRoot.pcData;
  stCtx.pcFlow = "ti";
  stCtx.pstCfg = &stCfg;
  stCtx.pstLib = &stLib;
  stCtx.pstState = &stSt;
  pstArgs = dao_json_new_obj();
  dao_jset_bool(pstArgs, "all_flows", DM_TRUE);
  CHECK(DAO_ERR_OK == dao_self_audit_report(&stCtx, NULL, pstArgs, &pstOut, &stErr),
        "P1-1: all_flows self-audit ok");
  {
    const dao_json_st *pstPrin = dao_json_obj_get(pstOut, "principal_contradictions");
    const dao_json_st *pstTop =
        ((NULL != pstPrin) && (pstPrin->u.stArr.uLen > 0u)) ? pstPrin->u.stArr.ppstItems[0] : NULL;
    const dao_json_st *pstSp = (NULL != pstTop) ? dao_json_obj_get(pstTop, "sparrow_samples") : NULL;
    bool_t bAllBound = ((NULL != pstSp) && (3u == pstSp->u.stArr.uLen)) ? DM_TRUE : DM_FALSE;
    for (size_t s = 0u; (DM_TRUE == bAllBound) && (s < pstSp->u.stArr.uLen); s++)
    {
      const dao_json_st *pS = pstSp->u.stArr.ppstItems[s];
      const char *pcFl = dao_st_jstr(pS, "flow");
      const char *pcCd = dao_st_jstr(pS, "code_or_reason");
      const char *pcDv = dao_st_jstr(pS, "device");
      const char *pcTk = dao_st_jstr(pS, "task_id");
      if ((0 != strcmp(pcFl, "demo-flow")) || (0 != strcmp(pcCd, "CHECKLIST_MISSING")) ||
          (0 != strcmp(pcDv, "NODEB")) || (0 != strncmp(pcTk, "T1230-0200", 10u)))
      {
        bAllBound = DM_FALSE;
      }
    }
    CHECK(DM_TRUE == bAllBound,
          "P1-1: all 3 sparrows bound strictly to winning demo-flow + CHECKLIST_MISSING + real task_id + NODEB");
  }
  dao_json_free(pstOut);
  dao_json_free(pstArgs);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stDemoEv);
  dao_sb_free(&stTiEv);
  dao_sb_free(&stRoot);
}

static void tc_v5_p1_2_l7_per_clause(void)
{
  dao_sb_st stRoot;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_state_st stSt;
  dao_call_ctx_st stCtx;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  int64 i64Now = dao_plat_now_ms();

  dao_sb_init(&stRoot);
  sa__mk_tmp("v5p12", &stRoot);
  sa__write(stRoot.pcData, "ti/config.toml", "[evolve]\nna_window = 5\nna_min_uses = 3\n");
  sa__write(stRoot.pcData, "ti/skill/dao/SKILL.md", "# dao\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-c.md", "dao-ti-c", "\xe9\x81\x93", NULL);

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stLib, 0, sizeof(stLib));
  memset(&stSt, 0, sizeof(stSt));
  memset(&stCtx, 0, sizeof(stCtx));
  dao_err_clear(&stErr);
  (void)dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr);
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr);
  stCtx.pcRoot = stRoot.pcData;
  stCtx.pcFlow = "ti";
  stCtx.pstCfg = &stCfg;
  stCtx.pstLib = &stLib;
  stCtx.pstState = &stSt;

  stSt.uTasksLen = 3u;
  stSt.pstTasks = (dao_task_st *)dao_mem_calloc(3u, sizeof(dao_task_st), DAO_MEM_TAG_STATE);
  for (size_t i = 0u; i < 3u; i++)
  {
    char acId[48];
    (void)snprintf(acId, sizeof(acId), "T1230-03000%zu-NODEA", i);
    stSt.pstTasks[i].pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
    stSt.pstTasks[i].bHasBackfill = DM_TRUE;
    stSt.pstTasks[i].stBackfill.i64At = i64Now - 1000LL;
    stSt.pstTasks[i].stBackfill.pcAchieved =
        dao_strdup_tag("\xe8\xbe\xbe\xe5\x88\xb0", DAO_MEM_TAG_STATE);
    stSt.pstTasks[i].stBackfill.uChecklistLen = 1u;
    stSt.pstTasks[i].stBackfill.pstChecklist = sa__mk_mark("dao-ti-c", 1u);
    stSt.pstTasks[i].stBackfill.uNotAppLen = 1u;
    stSt.pstTasks[i].stBackfill.pstNotApp = sa__mk_mark("dao-ti-c", 2u);
  }
  CHECK(DAO_ERR_OK == dao_self_audit_report(&stCtx, NULL, NULL, &pstOut, &stErr),
        "P1-2: per-clause run ok");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "L7_DEAD_NA_AND_FALSE_UNUSED"),
        "P1-2: L7 fires for clause #2 100% N/A even while sibling clause #1 is 3/3 ticked");
  {
    const dao_json_st *pstPrin = dao_json_obj_get(pstOut, "principal_contradictions");
    const dao_json_st *pstTop =
        ((NULL != pstPrin) && (pstPrin->u.stArr.uLen > 0u)) ? pstPrin->u.stArr.ppstItems[0] : NULL;
    const dao_json_st *pstSp = (NULL != pstTop) ? dao_json_obj_get(pstTop, "sparrow_samples") : NULL;
    const dao_json_st *pS0 =
        ((NULL != pstSp) && (pstSp->u.stArr.uLen > 0u)) ? pstSp->u.stArr.ppstItems[0] : NULL;
    CHECK((NULL != pS0) && (0 == strcmp(dao_st_jstr(pS0, "actor_name"), "dao-ti-c#2")) &&
              (0 == strcmp(dao_st_jstr(pS0, "device"), "NODEA")),
          "P1-2: L7 sparrow names exact clause dao-ti-c#2 and device NODEA");
  }
  dao_json_free(pstOut);
  pstOut = NULL;

  /* Negative check: if task 2 ticks clause #2 instead of N/A -> 2/3 N/A != 100% -> L7 NOT fired */
  stSt.pstTasks[2].stBackfill.pstNotApp[0].uLen = 0u;
  stSt.pstTasks[2].stBackfill.pstChecklist[0].puItems[0] = 2u;
  CHECK(DAO_ERR_OK == dao_self_audit_report(&stCtx, NULL, NULL, &pstOut, &stErr),
        "P1-2 neg: run ok");
  CHECK(DM_FALSE == sa__tw_fired(pstOut, "L7_DEAD_NA_AND_FALSE_UNUSED"),
        "P1-2 neg: clause #2 with 2/3 N/A + 1/3 ticked does NOT fire L7");
  dao_json_free(pstOut);
  if (DM_TRUE == stCtx.bScoresReady)
  {
    dao_scores_free(&stCtx.stScores);
  }
  dao_state_free(&stSt);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
}

static void tc_v5_p1_3_r3_win_and_l8_dedup(void)
{
  dao_sb_st stRoot;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_state_st stSt;
  dao_call_ctx_st stCtx;
  dao_json_st *pstArgs = NULL;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  int64 i64Now = dao_plat_now_ms();

  dao_sb_init(&stRoot);
  sa__mk_tmp("v5p13", &stRoot);
  sa__write(stRoot.pcData, "ti/config.toml", "[gate]\nmodality_slots = [\"general\"]\n");
  sa__write(stRoot.pcData, "ti/skill/dao/SKILL.md", "# dao\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-r.md", "dao-ti-r", "\xe9\x81\x93", NULL);

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stLib, 0, sizeof(stLib));
  memset(&stSt, 0, sizeof(stSt));
  memset(&stCtx, 0, sizeof(stCtx));
  dao_err_clear(&stErr);
  (void)dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr);
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr);
  stCtx.pcRoot = stRoot.pcData;
  stCtx.pcFlow = "ti";
  stCtx.pstCfg = &stCfg;
  stCtx.pstLib = &stLib;
  stCtx.pstState = &stSt;

  /* 2 tasks with SAME gate G-alpha in BOTH stBackfill & stFinish (2 distinct waivers, NOT 4!) */
  stSt.uTasksLen = 2u;
  stSt.pstTasks = (dao_task_st *)dao_mem_calloc(2u, sizeof(dao_task_st), DAO_MEM_TAG_STATE);
  for (size_t i = 0u; i < 2u; i++)
  {
    char acId[48];
    (void)snprintf(acId, sizeof(acId), "T1230-04000%zu-NODEA", i);
    stSt.pstTasks[i].pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
    stSt.pstTasks[i].bHasBackfill = DM_TRUE;
    stSt.pstTasks[i].stBackfill.i64At = i64Now - 60000LL;
    stSt.pstTasks[i].stBackfill.pcAchieved =
        dao_strdup_tag("\xe8\xbe\xbe\xe5\x88\xb0", DAO_MEM_TAG_STATE);
    stSt.pstTasks[i].bHasFinish = DM_TRUE;
    stSt.pstTasks[i].stFinish.i64At = i64Now - 60000LL;
    stSt.pstTasks[i].stFinish.pcTier = dao_strdup_tag("L1", DAO_MEM_TAG_STATE);
    (void)dao_kv_set(&stSt.pstTasks[i].stBackfill.stGateWaive, "G-alpha", "exempt");
    (void)dao_kv_set(&stSt.pstTasks[i].stFinish.stGateWaive, "G-alpha", "exempt");
  }
  /* 4 old same-root failing reviews (48h ago) + 1 recent failing review (10m ago)
     + 3 unrelated tolerated reviews mentioning G-other (NOT G-alpha!) */
  stSt.uReviewsLen = 8u;
  stSt.pstReviews = (dao_review_st *)dao_mem_calloc(8u, sizeof(dao_review_st), DAO_MEM_TAG_STATE);
  for (size_t i = 0u; i < 5u; i++)
  {
    char acRid[32];
    (void)snprintf(acRid, sizeof(acRid), "R-PROB-%zu", i);
    stSt.pstReviews[i].pcId = dao_strdup_tag(acRid, DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].pcTask = dao_strdup_tag("T1230-040000-NODEA", DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].pcSrc = dao_strdup_tag("qc", DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].bPass = DM_FALSE;
    stSt.pstReviews[i].bHasProblem = DM_TRUE;
    stSt.pstReviews[i].stProblem.pcCard = dao_strdup_tag("dao-ti-r", DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].stProblem.pcPhenomenon =
        dao_strdup_tag("same root bug phenomenon", DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].i64At = (i < 4u) ? (i64Now - (48LL * 3600000LL)) : (i64Now - 600000LL);
  }
  for (size_t i = 5u; i < 8u; i++)
  {
    char acRid[32];
    (void)snprintf(acRid, sizeof(acRid), "R-TOL-%zu", i);
    stSt.pstReviews[i].pcId = dao_strdup_tag(acRid, DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].pcTask = dao_strdup_tag("T1230-040001-NODEA", DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].pcSrc = dao_strdup_tag("user", DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].bPass = DM_TRUE;
    stSt.pstReviews[i].bTolerated = DM_TRUE;
    stSt.pstReviews[i].pcNote = dao_strdup_tag("tolerated unrelated gate G-other", DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].i64At = i64Now - 60000LL;
  }

  pstArgs = dao_json_new_obj();
  dao_jset_int(pstArgs, "window_hours", 1);
  CHECK(DAO_ERR_OK == dao_self_audit_report(&stCtx, NULL, pstArgs, &pstOut, &stErr),
        "P1-3: 1h window run ok");
  CHECK(DM_FALSE == sa__tw_fired(pstOut, "R3_QA_REJECT_AND_REPEAT_ROOT"),
        "P1-3: R3 1h window ignores 48h-old problem reviews (only 1 recent problem)");
  CHECK(DM_FALSE == sa__tw_fired(pstOut, "L8_GATE_OVERFIT_SUSPECT"),
        "P1-3: L8 deduplicates backfill+finish waivers (2<3) & ignores unrelated G-other tolerances");
  dao_json_free(pstOut);
  dao_json_free(pstArgs);
  if (DM_TRUE == stCtx.bScoresReady)
  {
    dao_scores_free(&stCtx.stScores);
  }
  dao_state_free(&stSt);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
}

static void tc_v6_p1_1_r2_max_depth_sparrow(void)
{
  dao_sb_st stRoot;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_state_st stSt;
  dao_call_ctx_st stCtx;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  int64 i64Now = dao_plat_now_ms();

  dao_sb_init(&stRoot);
  sa__mk_tmp("v6p11", &stRoot);
  sa__write(stRoot.pcData, "ti/config.toml", "[gate]\nmodality_slots = [\"general\"]\n");
  sa__write(stRoot.pcData, "ti/skill/dao/SKILL.md", "# dao\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-r2.md", "dao-ti-r2", "\xe9\x81\x93",
                       NULL);

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stLib, 0, sizeof(stLib));
  memset(&stSt, 0, sizeof(stSt));
  memset(&stCtx, 0, sizeof(stCtx));
  dao_err_clear(&stErr);
  (void)dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr);
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr);
  stCtx.pcRoot = stRoot.pcData;
  stCtx.pcFlow = "ti";
  stCtx.pstCfg = &stCfg;
  stCtx.pstLib = &stLib;
  stCtx.pstState = &stSt;

  /* 7-deep chain finished 48h ago + 20 clean tasks + 4 newer depth-2 rework tasks at tail */
  stSt.uTasksLen = 31u;
  stSt.pstTasks = (dao_task_st *)dao_mem_calloc(31u, sizeof(dao_task_st), DAO_MEM_TAG_STATE);
  for (size_t i = 0u; i < 7u; i++)
  {
    char acId[48];
    (void)snprintf(acId, sizeof(acId), "T1226-00511%zu-NODEA", i);
    stSt.pstTasks[i].pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
    stSt.pstTasks[i].bHasFinish = DM_TRUE;
    stSt.pstTasks[i].stFinish.i64At = i64Now - (48LL * 3600000LL) + ((int64)i * 60000LL);
    stSt.pstTasks[i].stFinish.pcTier = dao_strdup_tag("L1", DAO_MEM_TAG_STATE);
    if (i > 0u)
    {
      char acPrev[48];
      (void)snprintf(acPrev, sizeof(acPrev), "T1226-00511%zu-NODEA", i - 1u);
      stSt.pstTasks[i].pcReworkOf = dao_strdup_tag(acPrev, DAO_MEM_TAG_STATE);
    }
  }
  for (size_t i = 7u; i < 27u; i++)
  {
    char acId[48];
    (void)snprintf(acId, sizeof(acId), "T1229-0100%02zu-NODEA", i);
    stSt.pstTasks[i].pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
    stSt.pstTasks[i].bHasFinish = DM_TRUE;
    stSt.pstTasks[i].stFinish.i64At = i64Now - (10LL * 3600000LL) + ((int64)i * 1000LL);
    stSt.pstTasks[i].stFinish.pcTier = dao_strdup_tag("L1", DAO_MEM_TAG_STATE);
  }
  for (size_t i = 27u; i < 31u; i++)
  {
    char acId[48];
    (void)snprintf(acId, sizeof(acId), "T1230-0900%02zu-NODEA", i);
    stSt.pstTasks[i].pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
    stSt.pstTasks[i].bHasFinish = DM_TRUE;
    stSt.pstTasks[i].stFinish.i64At = i64Now - 60000LL + ((int64)(i - 27u) * 1000LL);
    stSt.pstTasks[i].stFinish.pcTier = dao_strdup_tag("L1", DAO_MEM_TAG_STATE);
    stSt.pstTasks[i].pcReworkOf = dao_strdup_tag("T1229-010007-NODEA", DAO_MEM_TAG_STATE);
  }

  CHECK(DAO_ERR_OK == dao_self_audit_report(&stCtx, NULL, NULL, &pstOut, &stErr),
        "U4-R3 P1-1: run ok");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "R2_REWORK_AND_MULTI_ROUND"), "U4-R3 P1-1: R2 fired");
  {
    const dao_json_st *pstPrin = dao_json_obj_get(pstOut, "principal_contradictions");
    const dao_json_st *pstTop =
        ((NULL != pstPrin) && (pstPrin->u.stArr.uLen > 0u)) ? pstPrin->u.stArr.ppstItems[0] : NULL;
    const dao_json_st *pstSp = (NULL != pstTop) ? dao_json_obj_get(pstTop, "sparrow_samples") : NULL;
    const char *pcTk0 =
        ((NULL != pstSp) && (pstSp->u.stArr.uLen >= 3u))
            ? dao_st_jstr(pstSp->u.stArr.ppstItems[0], "task_id")
            : "";
    const char *pcTk1 =
        ((NULL != pstSp) && (pstSp->u.stArr.uLen >= 3u))
            ? dao_st_jstr(pstSp->u.stArr.ppstItems[1], "task_id")
            : "";
    const char *pcTk2 =
        ((NULL != pstSp) && (pstSp->u.stArr.uLen >= 3u))
            ? dao_st_jstr(pstSp->u.stArr.ppstItems[2], "task_id")
            : "";
    CHECK((NULL != pstTop) &&
              (0 == strcmp(dao_st_jstr(pstTop, "id"), "R2_REWORK_AND_MULTI_ROUND")),
          "U4-R3 P1-1: R2 is top principal contradiction");
    CHECK(0 == strcmp(pcTk0, "T1226-005116-NODEA"),
          "U4-R3 P1-1: depth-7 chain selected FIRST ahead of newer depth-2 chains");
    CHECK((0 == strcmp(pcTk1, "T1226-005115-NODEA")) &&
              (0 == strcmp(pcTk2, "T1226-005114-NODEA")),
          "U4-R3 P1-1: sparrows sorted strictly by depth descending (7, 6, 5)");
  }
  dao_json_free(pstOut);
  if (DM_TRUE == stCtx.bScoresReady)
  {
    dao_scores_free(&stCtx.stScores);
  }
  dao_state_free(&stSt);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
}

static void tc_v6_p1_2_l8_used_exempt_sets(void)
{
  dao_sb_st stRoot;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_state_st stSt;
  dao_call_ctx_st stCtx;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  int64 i64Now = dao_plat_now_ms();

  dao_sb_init(&stRoot);
  sa__mk_tmp("v6p12", &stRoot);
  sa__write(stRoot.pcData, "ti/config.toml", "[gate]\nmodality_slots = [\"general\"]\n");
  sa__write(stRoot.pcData, "ti/skill/dao/SKILL.md", "# dao\n");
  sa__write_valid_card(stRoot.pcData, "ti/dao/public/dao-ti-l8.md", "dao-ti-l8", "\xe9\x81\x93",
                       NULL);

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stLib, 0, sizeof(stLib));
  memset(&stSt, 0, sizeof(stSt));
  memset(&stCtx, 0, sizeof(stCtx));
  dao_err_clear(&stErr);
  (void)dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr);
  (void)dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr);
  stCtx.pcRoot = stRoot.pcData;
  stCtx.pcFlow = "ti";
  stCtx.pstCfg = &stCfg;
  stCtx.pstLib = &stLib;
  stCtx.pstState = &stSt;

  /* 5 tasks with gate_evidence for G-real + 2 overlapping tolerated reviews (plus 1 dup) => 2/5 */
  stSt.uTasksLen = 5u;
  stSt.pstTasks = (dao_task_st *)dao_mem_calloc(5u, sizeof(dao_task_st), DAO_MEM_TAG_STATE);
  for (size_t i = 0u; i < 5u; i++)
  {
    char acId[48];
    (void)snprintf(acId, sizeof(acId), "T1230-05000%zu-NODEA", i);
    stSt.pstTasks[i].pcId = dao_strdup_tag(acId, DAO_MEM_TAG_STATE);
    stSt.pstTasks[i].bHasFinish = DM_TRUE;
    stSt.pstTasks[i].stFinish.i64At = i64Now - 60000LL;
    stSt.pstTasks[i].stFinish.pcTier = dao_strdup_tag("L1", DAO_MEM_TAG_STATE);
    (void)dao_kv_set(&stSt.pstTasks[i].stFinish.stGateEvidence, "G-real", "verified");
  }
  stSt.uReviewsLen = 3u;
  stSt.pstReviews = (dao_review_st *)dao_mem_calloc(3u, sizeof(dao_review_st), DAO_MEM_TAG_STATE);
  for (size_t i = 0u; i < 3u; i++)
  {
    char acRid[32];
    const char *pcTk = (1u == i) ? "T1230-050001-NODEA" : "T1230-050000-NODEA";
    (void)snprintf(acRid, sizeof(acRid), "R-TOL-OV-%zu", i);
    stSt.pstReviews[i].pcId = dao_strdup_tag(acRid, DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].pcTask = dao_strdup_tag(pcTk, DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].pcSrc = dao_strdup_tag("user", DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].bPass = DM_TRUE;
    stSt.pstReviews[i].bTolerated = DM_TRUE;
    stSt.pstReviews[i].pcNote = dao_strdup_tag("tolerated gate G-real once", DAO_MEM_TAG_STATE);
    stSt.pstReviews[i].i64At = i64Now - 30000LL;
  }

  CHECK(DAO_ERR_OK == dao_self_audit_report(&stCtx, NULL, NULL, &pstOut, &stErr),
        "U4-R3 P1-2: run ok");
  CHECK(DM_TRUE == sa__tw_fired(pstOut, "L8_GATE_OVERFIT_SUSPECT"),
        "U4-R3 P1-2: 5 evidence + 2 overlapping tolerances fires L8 at 2/5 (0.40 >= 0.30)");
  {
    const dao_json_st *pstPrin = dao_json_obj_get(pstOut, "principal_contradictions");
    const dao_json_st *pstTop =
        ((NULL != pstPrin) && (pstPrin->u.stArr.uLen > 0u)) ? pstPrin->u.stArr.ppstItems[0] : NULL;
    const char *pcDetail = (NULL != pstTop) ? dao_st_jstr(pstTop, "detail") : "";
    const dao_json_st *pstSp = (NULL != pstTop) ? dao_json_obj_get(pstTop, "sparrow_samples") : NULL;
    CHECK(NULL != strstr(pcDetail, "waive+tolerate=2/5 (0.40)"),
          "U4-R3 P1-2: exact denominator 2/5 (0.40), NEVER 2/7");
    CHECK((NULL != pstSp) && (2u == pstSp->u.stArr.uLen),
          "U4-R3 P1-2: 2 deduplicated tolerance sparrows recorded");
  }
  dao_json_free(pstOut);
  pstOut = NULL;

  /* Negative check: 2 non-overlapping tolerances on T5/T6 -> 2/7 (0.29 < 0.30) -> NOT fired */
  dao_mem_free(stSt.pstReviews[0].pcTask);
  dao_mem_free(stSt.pstReviews[1].pcTask);
  dao_mem_free(stSt.pstReviews[2].pcTask);
  stSt.pstReviews[0].pcTask = dao_strdup_tag("T1230-050005-NODEA", DAO_MEM_TAG_STATE);
  stSt.pstReviews[1].pcTask = dao_strdup_tag("T1230-050006-NODEA", DAO_MEM_TAG_STATE);
  stSt.pstReviews[2].pcTask = dao_strdup_tag("T1230-050005-NODEA", DAO_MEM_TAG_STATE);
  CHECK(DAO_ERR_OK == dao_self_audit_report(&stCtx, NULL, NULL, &pstOut, &stErr),
        "U4-R3 P1-2 neg: run ok");
  CHECK(DM_FALSE == sa__tw_fired(pstOut, "L8_GATE_OVERFIT_SUSPECT"),
        "U4-R3 P1-2 neg: 5 evidence + 2 disjoint task tolerances => 2/7 (<0.30) does NOT fire L8");
  dao_json_free(pstOut);
  if (DM_TRUE == stCtx.bScoresReady)
  {
    dao_scores_free(&stCtx.stScores);
  }
  dao_state_free(&stSt);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
}

int main(void)
{
  dao_mem_init();
  tc_v2_8_tripwires_and_sparrows();
  tc_v3_long_unused_calibration();
  tc_v4_modality_slots_and_anti_overfit();
  tc_v5_p1_1_sparrow_binding();
  tc_v5_p1_2_l7_per_clause();
  tc_v5_p1_3_r3_win_and_l8_dedup();
  tc_v6_p1_1_r2_max_depth_sparrow();
  tc_v6_p1_2_l8_used_exempt_sets();

  {
    int iCnt = dm_mem_tag_count(), iIdx = 0;
    uint64 u64Live = 0u, u64Bad = dm_mem_bad_free_count();
    for (iIdx = 0; iIdx < iCnt; iIdx++)
    {
      dm_mem_tag_stat_st stS; memset(&stS, 0, sizeof(stS));
      dm_mem_tag_stat(iIdx, &stS);
      u64Live += stS.u64LiveBytes;
    }
    CHECK(0u == u64Bad, "SLUB: 0 bad frees");
    CHECK(0u == u64Live, "SLUB: 0 leaked bytes");
  }
  printf("test_dao_self_audit: pass=%d fail=%d\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
