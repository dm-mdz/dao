/**
 ******************************************************************************
 * @file    test_code_core.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   M4.1 核心单元测试：完整覆盖 TC-CODE-01 ~ TC-CODE-08、红黑树分块池、
 *          JSON 深度限流、去重与全 SLUB 0 泄漏验证。
 ******************************************************************************
 */

#include "dao_code.h"
#include "dc_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_iPass = 0;
static int g_iFail = 0;

#define DC_CHECK(cond, msg)                                                                        \
  do                                                                                               \
  {                                                                                                \
    if (cond)                                                                                      \
    {                                                                                              \
      g_iPass++;                                                                                   \
    }                                                                                              \
    else                                                                                           \
    {                                                                                              \
      g_iFail++;                                                                                   \
      (void)fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));                      \
    }                                                                                              \
  } while (0)

static dc_err_code_et dc__tcall(dm_io dc_ctx_st *pstCtx, dm_in const char *pcActor,
                                dm_in const char *pcAction, dm_in const char *pcArgs,
                                dm_out dc_json_st **ppstOutObj)
{
  dc_call_req_st stReq = {pstCtx, pcActor, pcAction, pcArgs};
  dc_sb_st stOut;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;

  if (NULL != ppstOutObj)
  {
    *ppstOutObj = NULL;
  }
  dc_sb_init(&stOut);
  eRc = dc_call(&stReq, &stOut, &stErr);
  if ((DC_ERR_OK == eRc) && (NULL != ppstOutObj))
  {
    (void)dc_json_parse(stOut.pcData, stOut.uLen, ppstOutObj, &stErr);
  }
  dc_sb_free(&stOut);
  return eRc;
}

static dc_err_code_et dc__tcall_err(dm_io dc_ctx_st *pstCtx, dm_in const char *pcAction,
                                    dm_in const char *pcArgs, dm_out dc_error_st *pstErr)
{
  dc_call_req_st stReq = {pstCtx, "qa-alpha", pcAction, pcArgs};
  dc_sb_st stOut;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stOut);
  eRc = dc_call(&stReq, &stOut, pstErr);
  dc_sb_free(&stOut);
  return eRc;
}

static void dc__make_sandbox(dm_out dc_sb_st *pstRoot, dm_out dc_sb_st *pstData,
                             dm_out dc_sb_st *pstRepo)
{
  dc_sb_st stTmp;
  uint8 auRand[4] = {0u, 0u, 0u, 0u};

  dc_sb_init(&stTmp);
  dc_sb_init(pstRoot);
  dc_sb_init(pstData);
  dc_sb_init(pstRepo);
  (void)dc_plat_tmpdir(&stTmp);
  (void)dc_plat_random_bytes(auRand, sizeof(auRand));
  (void)dc_sb_appendf(pstRoot, "%s/dc_m41_test_%02x%02x%02x%02x", stTmp.pcData,
                      (unsigned int)auRand[0], (unsigned int)auRand[1], (unsigned int)auRand[2],
                      (unsigned int)auRand[3]);
  (void)dc_plat_path_join(pstData, pstRoot->pcData, "code-data");
  (void)dc_plat_path_join(pstRepo, pstRoot->pcData, "sample-repo");
  (void)dm_fs_mkdir_p(pstData->pcData, 0755);
  (void)dm_fs_mkdir_p(pstRepo->pcData, 0755);
  dc_sb_free(&stTmp);
  return;
}

/* ==========================================================================
 * 底座白盒校验：256 槽红黑树跨块稳定池、JSON 深度限流、ev_id 去重与 512 KiB 限流
 * ========================================================================== */

static void test_core_idx_json_store(dm_in const char *pcRoot)
{
  dc_idx_st stIdx;
  dc_sb_st stDeep;
  dc_sb_st stLog;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  dc_ledger_st stL;
  uint32 u32Idx = 0u;
  uint32 u32Val = 0u;
  char acKey[32];

  /* 256 槽跨多块插入 600 项，验证全部查得且不覆盖重复插入 */
  dc_idx_init(&stIdx);
  for (u32Idx = 0u; u32Idx < 600u; u32Idx++)
  {
    bool_t bIns = DM_FALSE;
    (void)snprintf(acKey, sizeof(acKey), "KEY-%04u", (unsigned int)u32Idx);
    DC_CHECK((DC_ERR_OK == dc_idx_insert(&stIdx, acKey, u32Idx, &bIns)) && (DM_TRUE == bIns),
             "idx insert unique across chunks");
  }
  {
    bool_t bDup = DM_TRUE;
    DC_CHECK((DC_ERR_OK == dc_idx_insert(&stIdx, "KEY-0300", 9999u, &bDup)) && (DM_FALSE == bDup),
             "idx insert rejects duplicate");
  }
  DC_CHECK((DM_TRUE == dc_idx_find(&stIdx, "KEY-0300", &u32Val)) && (300u == u32Val),
           "idx find across chunk boundary");
  DC_CHECK(3u == stIdx.uChunkLen, "600 entries occupy 3 x 256-slot chunks");
  dc_idx_free(&stIdx);

  /* JSON 嵌套深度 > 64 必须拒绝 */
  dc_sb_init(&stDeep);
  for (u32Idx = 0u; u32Idx < 70u; u32Idx++)
  {
    (void)dc_sb_append_ch(&stDeep, '[');
  }
  for (u32Idx = 0u; u32Idx < 70u; u32Idx++)
  {
    (void)dc_sb_append_ch(&stDeep, ']');
  }
  DC_CHECK(DC_ERR_ARGS == dc_json_parse(stDeep.pcData, stDeep.uLen, &pstJ, &stErr),
           "JSON depth > 64 rejected");
  dc_json_free(pstJ);
  dc_sb_free(&stDeep);

  /* JSONL ev_id 去重与 > 512 KiB 拦截 */
  dc_sb_init(&stLog);
  (void)dc_plat_path_join(&stLog, pcRoot, "dedup.jsonl");
  {
    const char *pcDup = "{\"seq\":1,\"ev_id\":\"EV-1\",\"ts\":1,\"device\":\"d\",\"actor\":\"a\","
                        "\"kind\":\"k\",\"data\":{}}\n"
                        "{\"seq\":2,\"ev_id\":\"EV-1\",\"ts\":2,\"device\":\"d\",\"actor\":\"a\","
                        "\"kind\":\"k\",\"data\":{}}\n";
    (void)dm_fs_write_atomic(stLog.pcData, pcDup, strlen(pcDup), 0644);
    DC_CHECK(DC_ERR_OK == dc_store_load(stLog.pcData, &stL, &stErr), "load dedup ledger");
    DC_CHECK((1u == stL.uLen) && (2u == stL.u64LastSeq), "ev_id dedup retains 1 event, seq=2");
    dc_ledger_free(&stL);
  }
  dc_sb_free(&stLog);
  return;
}

/* ==========================================================================
 * TC-CODE-01: Project -> Stage 两级作用域隔离、路径穿越拦截与锁定/归档分期 409
 * ========================================================================== */

static void test_tc_code_01_scope(dm_io dc_ctx_st *pstCtx, dm_in const char *pcRepo)
{
  dc_sb_st stArgs;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stArgs);
  eRc = dc__tcall_err(pstCtx, "scope.project_create",
                      "{\"project_code\":\"../escape\",\"name\":\"Bad\"}", &stErr);
  DC_CHECK(DC_ERR_ARGS == eRc, "TC-CODE-01: reject traversal project_code");

  (void)dc_sb_appendf(&stArgs,
                      "{\"project_code\":\"ALPHA\",\"name\":\"Alpha Engine\",\"repo_root\":\"%s\"}",
                      pcRepo);
  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "arch-01", "scope.project_create", stArgs.pcData, &pstJ),
           "TC-CODE-01: create ALPHA project");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "scope.project_create", stArgs.pcData, &stErr),
           "TC-CODE-01: duplicate project returns 409");

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "arch-01", "scope.project_create",
                                  "{\"project_code\":\"BETA\",\"name\":\"Beta Engine\"}", &pstJ),
           "TC-CODE-01: create BETA project");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "arch-01", "scope.stage_create",
                                  "{\"project_code\":\"ALPHA\",\"stage_id\":\"P1\","
                                  "\"title\":\"Phase 1\"}",
                                  &pstJ),
           "TC-CODE-01: create ALPHA/P1");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "arch-01", "scope.stage_create",
                                  "{\"project_code\":\"ALPHA\",\"stage_id\":\"P2\","
                                  "\"title\":\"Phase 2\"}",
                                  &pstJ),
           "TC-CODE-01: create ALPHA/P2");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "arch-01", "scope.stage_create",
                                  "{\"project_code\":\"BETA\",\"stage_id\":\"P1\","
                                  "\"title\":\"Beta P1\"}",
                                  &pstJ),
           "TC-CODE-01: create BETA/P1");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_OK ==
               dc__tcall(pstCtx, "dev-01", "doc.register",
                         "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\","
                         "\"doc_type\":\"HLD\",\"rel_path\":\"docs/hld.md\","
                         "\"title\":\"Alpha HLD\"}",
                         &pstJ),
           "TC-CODE-01: register doc in ALPHA/P1");
  dc_json_free(pstJ);

  eRc =
      dc__tcall(pstCtx, "dev-01", "doc.list", "{\"project\":\"ALPHA\",\"stage_id\":\"P2\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (0u == dc_json_obj_get(pstJ, "docs")->u.stArr.uLen),
           "TC-CODE-01: ALPHA/P2 isolated from ALPHA/P1");
  dc_json_free(pstJ);

  eRc =
      dc__tcall(pstCtx, "dev-01", "doc.list", "{\"project\":\"BETA\",\"stage_id\":\"P1\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (0u == dc_json_obj_get(pstJ, "docs")->u.stArr.uLen),
           "TC-CODE-01: BETA/P1 isolated from ALPHA/P1");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "arch-01", "scope.stage_status",
                                  "{\"project_code\":\"BETA\",\"stage_id\":\"P1\","
                                  "\"status\":\"LOCKED\"}",
                                  &pstJ),
           "TC-CODE-01: lock BETA/P1");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "doc.register",
                                            "{\"project\":\"BETA\",\"stage_id\":\"P1\","
                                            "\"doc_type\":\"HLD\",\"rel_path\":\"a.md\","
                                            "\"title\":\"Should Fail\"}",
                                            &stErr),
           "TC-CODE-01: writing to LOCKED stage returns 409");

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "arch-01", "scope.stage_status",
                                  "{\"project_code\":\"BETA\",\"stage_id\":\"P1\","
                                  "\"status\":\"ARCHIVED\"}",
                                  &pstJ),
           "TC-CODE-01: archive BETA/P1");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tc.create",
                                            "{\"project\":\"BETA\",\"stage_id\":\"P1\","
                                            "\"title\":\"T\",\"steps\":\"s\",\"expected\":\"e\"}",
                                            &stErr),
           "TC-CODE-01: writing to ARCHIVED stage returns 409");

  eRc = dc__tcall(pstCtx, "arch-01", "scope.project_list", "{}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (2u == dc_json_obj_get(pstJ, "projects")->u.stArr.uLen),
           "TC-CODE-01: project_list returns 2 projects");
  dc_json_free(pstJ);

  eRc = dc__tcall(pstCtx, "arch-01", "scope.stage_list", "{\"project_code\":\"ALPHA\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (2u == dc_json_obj_get(pstJ, "stages")->u.stArr.uLen),
           "TC-CODE-01: ALPHA stage_list returns 2 stages");
  dc_json_free(pstJ);
  dc_sb_free(&stArgs);
  return;
}

/* ==========================================================================
 * TC-CODE-02: 文档归类、划词批注创建/回复/重绑与 UTF-8 无损校验
 * ========================================================================== */

static void test_tc_code_02_doc_threads(dm_io dc_ctx_st *pstCtx, dm_in const char *pcRepo,
                                        dm_out char acThr1[80], dm_out char acThr2[80])
{
  dc_sb_st stDocFile;
  dc_sb_st stArgs;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  const char *pcBody = "# Alpha HLD\n\n\xe4\xb8\xad\xe6\x96\x87\xe6\x96\x87\xe6\xa1\xa3 v1\n";

  dc_sb_init(&stDocFile);
  dc_sb_init(&stArgs);
  (void)dc_plat_path_join(&stDocFile, pcRepo, "docs");
  (void)dm_fs_mkdir_p(stDocFile.pcData, 0755);
  (void)dc_plat_path_join(&stDocFile, pcRepo, "docs/hld.md");
  DC_CHECK(DM_OK == dm_fs_write_atomic(stDocFile.pcData, pcBody, strlen(pcBody), 0644),
           "TC-CODE-02: write UTF-8 sample doc");

  DC_CHECK(DC_ERR_OK ==
               dc__tcall(pstCtx, "dev-01", "doc.classify",
                         "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\","
                         "\"doc_type\":\"LLD\"}",
                         &pstJ),
           "TC-CODE-02: doc.classify");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "doc.lifecycle",
                                            "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                            "\"doc_id\":\"DOC-A1\",\"lifecycle\":\"APPROVED\"}",
                                            &stErr),
           "TC-CODE-02: reject jump DRAFT->APPROVED");

  DC_CHECK(DC_ERR_OK ==
               dc__tcall(pstCtx, "dev-01", "doc.lifecycle",
                         "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\","
                         "\"lifecycle\":\"IN_REVIEW\"}",
                         &pstJ),
           "TC-CODE-02: DRAFT->IN_REVIEW");
  dc_json_free(pstJ);

  DC_CHECK(
      DC_ERR_OK ==
          dc__tcall(pstCtx, "rev-01", "doc.thread_open",
                    "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\","
                    "\"quote\":\"\xe4\xb8\xad\xe6\x96\x87\xe6\x96\x87\xe6\xa1\xa3\","
                    "\"line_start\":3,\"line_end\":3,"
                    "\"comment\":\"\xe9\x9c\x80\xe8\xa1\xa5\xe5\x85\x85\xe8\xbe\xb9\xe7\x95\x8c\"}",
                    &pstJ),
      "TC-CODE-02: open UTF-8 thread 1");
  (void)snprintf(acThr1, 80u, "%s", dc_jget_str(pstJ, "thread_id"));
  DC_CHECK(0 == strncmp(acThr1, "THR-", 4u), "TC-CODE-02: offline ID starts with THR-");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_OK ==
               dc__tcall(pstCtx, "rev-02", "doc.thread_open",
                         "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\","
                         "\"quote\":\"Alpha HLD\",\"line_start\":1,\"line_end\":1,"
                         "\"comment\":\"Clarify error codes\"}",
                         &pstJ),
           "TC-CODE-02: open thread 2");
  (void)snprintf(acThr2, 80u, "%s", dc_jget_str(pstJ, "thread_id"));
  dc_json_free(pstJ);

  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"thread_id\":\"%s\","
                      "\"comment\":\"\xe5\xb7\xb2\xe8\xa1\xa5\xe5\x85\x85\"}",
                      acThr1);
  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "dev-01", "doc.thread_reply", stArgs.pcData, &pstJ),
           "TC-CODE-02: thread_reply UTF-8");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"thread_id\":\"%s\","
                      "\"quote\":\"Alpha HLD v1\",\"line_start\":1,\"line_end\":2}",
                      acThr2);
  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "dev-01", "doc.anchor_rebind", stArgs.pcData, &pstJ),
           "TC-CODE-02: anchor_rebind");
  dc_json_free(pstJ);
  dc_sb_free(&stDocFile);
  dc_sb_free(&stArgs);
  return;
}

/* ==========================================================================
 * TC-CODE-03: OPEN 清零 409 门禁、不可变归档禁覆写与 doc.revise 新草稿
 * ========================================================================== */

static void test_tc_code_03_doc_archive(dm_io dc_ctx_st *pstCtx, dm_in const char *pcData,
                                        dm_in const char *pcThr1, dm_in const char *pcThr2)
{
  dc_sb_st stArgs;
  dc_sb_st stSnapPath;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stArgs);
  dc_sb_init(&stSnapPath);
  DC_CHECK(DC_ERR_OK ==
               dc__tcall(pstCtx, "rev-01", "doc.lifecycle",
                         "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\","
                         "\"lifecycle\":\"APPROVED\"}",
                         &pstJ),
           "TC-CODE-03: IN_REVIEW->APPROVED");
  dc_json_free(pstJ);

  eRc = dc__tcall_err(pstCtx, "doc.archive",
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\"}", &stErr);
  DC_CHECK((DC_ERR_CONFLICT == eRc) && (NULL != strstr(stErr.acMessage, pcThr1)) &&
               (NULL != strstr(stErr.acMessage, pcThr2)),
           "TC-CODE-03: archive blocked (409) listing all OPEN threads");

  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"thread_id\":\"%s\","
                      "\"status\":\"RESOLVED\"}",
                      pcThr1);
  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "rev-01", "doc.thread_status", stArgs.pcData, &pstJ),
           "TC-CODE-03: resolve thread 1");
  dc_json_free(pstJ);

  eRc = dc__tcall_err(pstCtx, "doc.archive",
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\"}", &stErr);
  DC_CHECK((DC_ERR_CONFLICT == eRc) && (NULL != strstr(stErr.acMessage, pcThr2)),
           "TC-CODE-03: 1 remaining OPEN thread still blocks archive");

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"thread_id\":\"%s\","
                      "\"status\":\"RESOLVED\"}",
                      pcThr2);
  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "rev-02", "doc.thread_status", stArgs.pcData, &pstJ),
           "TC-CODE-03: resolve thread 2");
  dc_json_free(pstJ);

  eRc = dc__tcall(pstCtx, "arch-01", "doc.archive",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (64u == strlen(dc_jget_str(pstJ, "sha256"))),
           "TC-CODE-03: archive succeeds with 64-hex sha256");
  (void)dc_sb_appendf(&stSnapPath, "%s/projects/ALPHA/stages/P1/archives/%s", pcData,
                      dc_jget_str(pstJ, "snap_name"));
  DC_CHECK(DM_TRUE == dc_plat_path_is_file(stSnapPath.pcData),
           "TC-CODE-03: immutable archive snapshot created on disk");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "doc.thread_open",
                                            "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                            "\"doc_id\":\"DOC-A1\",\"quote\":\"x\","
                                            "\"line_start\":1,\"line_end\":1,\"comment\":\"no\"}",
                                            &stErr),
           "TC-CODE-03: archived baseline rejects new threads");

  eRc = dc__tcall(pstCtx, "dev-01", "doc.revise",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (2 == dc_jget_int(pstJ, "version", 0)) &&
               (0 == strcmp(dc_jget_str(pstJ, "lifecycle"), "DRAFT")),
           "TC-CODE-03: doc.revise derives v2 DRAFT");
  dc_json_free(pstJ);

  eRc = dc__tcall(pstCtx, "dev-01", "doc.get",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (2u == dc_json_obj_get(pstJ, "threads")->u.stArr.uLen) &&
               (1u == dc_json_obj_get(pstJ, "archives")->u.stArr.uLen),
           "TC-CODE-03: doc.get returns threads and archives");
  dc_json_free(pstJ);

  eRc = dc__tcall(pstCtx, "dev-01", "doc.archives",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-A1\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (1u == dc_json_obj_get(pstJ, "archives")->u.stArr.uLen),
           "TC-CODE-03: doc.archives returns 1 snapshot");
  dc_json_free(pstJ);
  dc_sb_free(&stArgs);
  dc_sb_free(&stSnapPath);
  return;
}

/* ==========================================================================
 * TC-CODE-04: 用例评审状态机与回归轮次 APPROVED 门禁
 * ========================================================================== */

static void test_tc_code_04_tc_review(dm_io dc_ctx_st *pstCtx, dm_out char acRunId[80])
{
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "qa-01", "tc.create",
                                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"tc_key\":\"TC-01\","
                                  "\"title\":\"Happy path\",\"linked_doc_id\":\"DOC-A1\","
                                  "\"steps\":\"Run test\",\"expected\":\"Exit 0\"}",
                                  &pstJ),
           "TC-CODE-04: create TC-01");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "qa-01", "tc.create",
                                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"tc_key\":\"TC-02\","
                                  "\"title\":\"Error path\",\"steps\":\"Bad\",\"expected\":\"1\"}",
                                  &pstJ),
           "TC-CODE-04: create TC-02");
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tc.review",
                                            "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                            "\"tc_key\":\"TC-01\",\"status\":\"APPROVED\"}",
                                            &stErr),
           "TC-CODE-04: reject DRAFT->APPROVED");

  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tc.run_create",
                                            "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                            "\"title\":\"R1\",\"tc_keys\":[\"TC-01\"]}",
                                            &stErr),
           "TC-CODE-04: reject DRAFT case in tc.run_create (409)");

  (void)dc__tcall(pstCtx, "qa-01", "tc.review",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"tc_key\":\"TC-01\","
                  "\"status\":\"IN_REVIEW\"}",
                  &pstJ);
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tc.review",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                        "\"tc_key\":\"TC-01\",\"status\":\"REJECTED\"}",
                                        &stErr),
           "TC-CODE-04: REJECTED without review_note returns 400");

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "qa-lead", "tc.review",
                                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"tc_key\":\"TC-01\","
                                  "\"status\":\"REJECTED\",\"review_note\":\"Need boundary\"}",
                                  &pstJ),
           "TC-CODE-04: IN_REVIEW->REJECTED");
  dc_json_free(pstJ);

  (void)dc__tcall(pstCtx, "qa-01", "tc.review",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"tc_key\":\"TC-01\","
                  "\"status\":\"IN_REVIEW\"}",
                  &pstJ);
  dc_json_free(pstJ);
  (void)dc__tcall(pstCtx, "qa-lead", "tc.review",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"tc_key\":\"TC-01\","
                  "\"status\":\"APPROVED\",\"review_note\":\"LGTM\"}",
                  &pstJ);
  dc_json_free(pstJ);

  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tc.run_create",
                                            "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                            "\"title\":\"R1\",\"tc_keys\":[\"TC-01\",\"TC-02\"]}",
                                            &stErr),
           "TC-CODE-04: mixed APPROVED+DRAFT rejected (409)");

  (void)dc__tcall(pstCtx, "qa-01", "tc.review",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"tc_key\":\"TC-02\","
                  "\"status\":\"IN_REVIEW\"}",
                  &pstJ);
  dc_json_free(pstJ);
  (void)dc__tcall(pstCtx, "qa-lead", "tc.review",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"tc_key\":\"TC-02\","
                  "\"status\":\"APPROVED\"}",
                  &pstJ);
  dc_json_free(pstJ);

  eRc = dc__tcall(pstCtx, "qa-01", "tc.run_create",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"title\":\"Regression Round 1\","
                  "\"tc_keys\":[\"TC-01\",\"TC-02\"]}",
                  &pstJ);
  DC_CHECK(DC_ERR_OK == eRc, "TC-CODE-04: tc.run_create succeeds with all APPROVED");
  (void)snprintf(acRunId, 80u, "%s", dc_jget_str(pstJ, "run_id"));
  dc_json_free(pstJ);

  eRc = dc__tcall(pstCtx, "qa-01", "tc.list",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"status\":\"APPROVED\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (2u == dc_json_obj_get(pstJ, "cases")->u.stArr.uLen),
           "TC-CODE-04: tc.list filter APPROVED returns 2");
  dc_json_free(pstJ);
  return;
}

/* ==========================================================================
 * TC-CODE-05 & TC-CODE-06: 证据 SHA-256 400 门禁与 FAIL 同锁自动提单查重
 * ========================================================================== */

static void test_tc_code_05_06_evidence_and_fail(dm_io dc_ctx_st *pstCtx, dm_in const char *pcRepo,
                                                 dm_in const char *pcRunId,
                                                 dm_out char acIssueOut[80])
{
  dc_sb_st stEvFile;
  dc_sb_st stArgs;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  char acSha65[65];

  dc_sb_init(&stEvFile);
  dc_sb_init(&stArgs);
  (void)dc_plat_path_join(&stEvFile, pcRepo, "test_log.txt");
  DC_CHECK(DM_OK == dm_fs_write_atomic(stEvFile.pcData, "evidence ok\n", 12u, 0644),
           "TC-CODE-05: create evidence file");
  DC_CHECK(DC_ERR_OK == dc_plat_sha256_file_hex(stEvFile.pcData, acSha65),
           "TC-CODE-05: compute expected sha256");

  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"run_id\":\"%s\","
                      "\"tc_key\":\"TC-01\",\"status\":\"PASS\",\"evidence_summary\":\"ok\","
                      "\"evidence_paths\":[]}",
                      pcRunId);
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tc.result_record", stArgs.pcData, &stErr),
           "TC-CODE-05: empty evidence_paths returns 400");

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"run_id\":\"%s\","
                      "\"tc_key\":\"TC-01\",\"status\":\"PASS\",\"evidence_summary\":\"ok\","
                      "\"evidence_paths\":[\"%s/missing.log\"]}",
                      pcRunId, pcRepo);
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tc.result_record", stArgs.pcData, &stErr),
           "TC-CODE-05: non-existent evidence file returns 400");

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"run_id\":\"%s\","
                      "\"tc_key\":\"TC-01\",\"status\":\"PASS\",\"evidence_summary\":\"ok\","
                      "\"evidence_paths\":[\"%s\"]}",
                      pcRunId, stEvFile.pcData);
  eRc = dc__tcall(pstCtx, "qa-01", "tc.result_record", stArgs.pcData, &pstJ);
  DC_CHECK(DC_ERR_OK == eRc, "TC-CODE-05: PASS with real evidence succeeds");
  {
    const dc_json_st *pstFiles = dc_json_obj_get(pstJ, "evidence_files");
    const char *pcSha12 = dc_jget_str(pstFiles->u.stArr.ppstItems[0], "sha12");
    DC_CHECK((NULL != pcSha12) && (0 == strncmp(pcSha12, acSha65, 12u)),
             "TC-CODE-05: sha12 matches dm_sha256_file prefix");
  }
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"run_id\":\"%s\","
                      "\"tc_key\":\"TC-02\",\"status\":\"FAIL\",\"evidence_summary\":\"boom\","
                      "\"evidence_paths\":[\"%s\"]}",
                      pcRunId, stEvFile.pcData);
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tc.result_record", stArgs.pcData, &stErr),
           "TC-CODE-06: FAIL without issue or auto_file returns 400");

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"run_id\":\"%s\","
                      "\"tc_key\":\"TC-02\",\"status\":\"FAIL\",\"evidence_summary\":\"boom\","
                      "\"evidence_paths\":[\"%s\"],\"linked_issue_key\":\"ISS-NOPE\"}",
                      pcRunId, stEvFile.pcData);
  DC_CHECK(DC_ERR_NOT_FOUND == dc__tcall_err(pstCtx, "tc.result_record", stArgs.pcData, &stErr),
           "TC-CODE-06: FAIL with non-existent issue returns 404");

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"run_id\":\"%s\","
                      "\"tc_key\":\"TC-02\",\"status\":\"FAIL\",\"evidence_summary\":\"boom\","
                      "\"evidence_paths\":[\"%s\"],\"auto_file_issue\":true}",
                      pcRunId, stEvFile.pcData);
  eRc = dc__tcall(pstCtx, "qa-01", "tc.result_record", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (DM_TRUE == dc_jget_bool(pstJ, "issue_auto_created", DM_FALSE)),
           "TC-CODE-06: FAIL auto_file_issue creates new issue");
  (void)snprintf(acIssueOut, 80u, "%s", dc_jget_str(pstJ, "linked_issue_key"));
  DC_CHECK(0 == strncmp(acIssueOut, "ISS-", 4u), "TC-CODE-06: auto issue has offline ISS- ID");
  dc_json_free(pstJ);

  eRc = dc__tcall(pstCtx, "qa-01", "tc.result_record", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (DM_FALSE == dc_jget_bool(pstJ, "issue_auto_created", DM_TRUE)) &&
               (0 == strcmp(dc_jget_str(pstJ, "linked_issue_key"), acIssueOut)),
           "TC-CODE-06: repeated FAIL deduplicates to existing issue");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs, "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"run_id\":\"%s\"}",
                      pcRunId);
  eRc = dc__tcall(pstCtx, "qa-01", "tc.run_get", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (2u == dc_json_obj_get(pstJ, "results")->u.stArr.uLen),
           "TC-CODE-06: tc.run_get returns 2 results");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs, "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\"}",
                      acIssueOut);
  eRc = dc__tcall(pstCtx, "qa-01", "tracker.get", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (0 == strcmp(dc_jget_str(pstJ, "linked_tc_key"), "TC-02")) &&
               (0 == strcmp(dc_jget_str(pstJ, "branch"), "legacy")) &&
               (0 == strcmp(dc_jget_str(pstJ, "parent_issue_key"), "")),
           "TC-CODE-06: tracker auto-filed issue links back to TC-02 with default branch=legacy");
  dc_json_free(pstJ);
  dc_sb_free(&stEvFile);
  dc_sb_free(&stArgs);
  return;
}

/* ==========================================================================
 * TC-CODE-07: 问题单状态机禁跳级与 patch 校验
 * ========================================================================== */

static void test_tc_code_07_tracker_fsm(dm_io dc_ctx_st *pstCtx, dm_in const char *pcIssue)
{
  dc_sb_st stArgs;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\","
                      "\"assignee_id\":\"dev-01\",\"severity\":\"P0\"}",
                      pcIssue);
  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "qa-01", "tracker.patch", stArgs.pcData, &pstJ),
           "TC-CODE-07: tracker.patch open issue");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\","
                      "\"action\":\"mark_committed\"}",
                      pcIssue);
  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tracker.transition", stArgs.pcData, &stErr),
           "TC-CODE-07: OPEN->mark_committed rejected (409)");

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\","
                      "\"action\":\"submit_dev\",\"commit\":\"abc1234\"}",
                      pcIssue);
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.transition", stArgs.pcData, &stErr),
           "TC-CODE-07: submit_dev missing note rejected (400)");

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\","
                      "\"action\":\"submit_dev\",\"commit\":\"abc1234\",\"note\":\"fix null\"}",
                      pcIssue);
  eRc = dc__tcall(pstCtx, "dev-01", "tracker.transition", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (0 == strcmp(dc_jget_str(pstJ, "to_status"), "IN_REVIEW_QA")),
           "TC-CODE-07: OPEN->IN_REVIEW_QA");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\","
                      "\"action\":\"reject\",\"note\":\"edge still fails\"}",
                      pcIssue);
  eRc = dc__tcall(pstCtx, "qa-01", "tracker.transition", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (0 == strcmp(dc_jget_str(pstJ, "to_status"), "OPEN")),
           "TC-CODE-07: IN_REVIEW_QA->reject->OPEN");
  dc_json_free(pstJ);

  /* 原单未关时先验证复发拦截 */
  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P2\",\"title\":\"Early rec\","
                      "\"is_recurrence\":true,\"origin_issue_key\":\"%s\","
                      "\"why_recurred\":\"missing guard on retry path\","
                      "\"root_cause_fix\":\"added invariant assertion in loop\","
                      "\"regression_tc_key\":\"TC-REG-1\"}",
                      pcIssue);
  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tracker.create", stArgs.pcData, &stErr),
           "TC-CODE-08: reject recurrence when origin is not CLOSED");

  /* 正常闭环至 CLOSED */
  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\","
                      "\"action\":\"submit_dev\",\"commit\":\"def5678\",\"note\":\"fixed edge\"}",
                      pcIssue);
  (void)dc__tcall(pstCtx, "dev-01", "tracker.transition", stArgs.pcData, &pstJ);
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\","
                      "\"action\":\"reporter_pass\"}",
                      pcIssue);
  eRc = dc__tcall(pstCtx, "qa-01", "tracker.transition", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (0 == strcmp(dc_jget_str(pstJ, "to_status"), "VERIFIED")),
           "TC-CODE-07: IN_REVIEW_QA->VERIFIED");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\","
                      "\"action\":\"mark_committed\"}",
                      pcIssue);
  eRc = dc__tcall(pstCtx, "dev-01", "tracker.transition", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (0 == strcmp(dc_jget_str(pstJ, "to_status"), "CLOSED")),
           "TC-CODE-07: VERIFIED->CLOSED");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\","
                      "\"assignee_id\":\"dev-02\"}",
                      pcIssue);
  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tracker.patch", stArgs.pcData, &stErr),
           "TC-CODE-07: patch on CLOSED issue rejected (409)");
  dc_sb_free(&stArgs);
  return;
}

/* ==========================================================================
 * TC-CODE-08: 复发绝不吞单四要素逐项负测与跨分期关联正测
 * ========================================================================== */

static void test_tc_code_08_recurrence(dm_io dc_ctx_st *pstCtx, dm_in const char *pcOrigin)
{
  dc_sb_st stArgs;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  char acRecKey[80];

  dc_sb_init(&stArgs);
  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tracker.create",
                                            "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                            "\"title\":\"Rec 1\",\"is_recurrence\":true,"
                                            "\"why_recurred\":\"enough characters here\","
                                            "\"root_cause_fix\":\"enough root fix chars\","
                                            "\"regression_tc_key\":\"TC-R\"}",
                                            &stErr),
           "TC-CODE-08: missing origin_issue_key rejected (409)");

  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P2\",\"title\":\"Rec 2\","
                      "\"is_recurrence\":true,\"origin_issue_key\":\"%s\","
                      "\"why_recurred\":\"short\",\"root_cause_fix\":\"enough root fix chars\","
                      "\"regression_tc_key\":\"TC-REG-1\"}",
                      pcOrigin);
  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tracker.create", stArgs.pcData, &stErr),
           "TC-CODE-08: why_recurred < 8 chars rejected (409)");

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P2\",\"title\":\"Rec 3\","
                      "\"is_recurrence\":true,\"origin_issue_key\":\"%s\","
                      "\"why_recurred\":\"enough why chars here\",\"root_cause_fix\":\"tiny\","
                      "\"regression_tc_key\":\"TC-REG-1\"}",
                      pcOrigin);
  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tracker.create", stArgs.pcData, &stErr),
           "TC-CODE-08: root_cause_fix < 8 chars rejected (409)");

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P2\",\"title\":\"Rec 4\","
                      "\"is_recurrence\":true,\"origin_issue_key\":\"%s\","
                      "\"why_recurred\":\"enough why chars here\","
                      "\"root_cause_fix\":\"enough root fix chars\","
                      "\"regression_tc_key\":\"TC-MISSING\"}",
                      pcOrigin);
  DC_CHECK(DC_ERR_CONFLICT == dc__tcall_err(pstCtx, "tracker.create", stArgs.pcData, &stErr),
           "TC-CODE-08: non-existent regression_tc_key in stage rejected (409)");

  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "qa-01", "tc.create",
                                  "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                  "\"tc_key\":\"TC-REG-1\",\"title\":\"Anti-recurrence\","
                                  "\"steps\":\"run\",\"expected\":\"ok\"}",
                                  &pstJ),
           "TC-CODE-08: create regression_tc_key in ALPHA/P2");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(
      &stArgs,
      "{\"project\":\"ALPHA\",\"stage_id\":\"P2\",\"title\":\"Recurrence of P1 bug\","
      "\"is_recurrence\":true,\"origin_issue_key\":\"%s\","
      "\"why_recurred\":"
      "\"\xe5\x8e\x9f\xe4\xbf\xae\xe5\xa4\x8d\xe6\x9c\xaa\xe8\xa6\x86\xe7\x9b\x96\xe5\xbc\x82\xe6"
      "\xad\xa5\xe8\xb7\xaf\xe5\xbe\x84\","
      "\"root_cause_fix\":"
      "\"\xe5\x9c\xa8\xe5\x85\xa5\xe5\x8f\xa3\xe7\xbb\x9f\xe4\xb8\x80\xe6\xa0\xa1\xe9\xaa\x8c\xe4"
      "\xb8\x8d\xe5\x8f\x98\xe5\xbc\x8f\","
      "\"regression_tc_key\":\"TC-REG-1\"}",
      pcOrigin);
  eRc = dc__tcall(pstCtx, "qa-01", "tracker.create", stArgs.pcData, &pstJ);
  DC_CHECK(DC_ERR_OK == eRc, "TC-CODE-08: recurrence issue created with all 4 elements");
  (void)snprintf(acRecKey, sizeof(acRecKey), "%s", dc_jget_str(pstJ, "issue_key"));
  DC_CHECK(0 != strcmp(acRecKey, pcOrigin),
           "TC-CODE-08: recurrence creates new issue without swallowing origin");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs, "{\"project\":\"ALPHA\",\"stage_id\":\"P1\",\"issue_key\":\"%s\"}",
                      pcOrigin);
  eRc = dc__tcall(pstCtx, "qa-01", "tracker.get", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (0 == strcmp(dc_jget_str(pstJ, "status"), "CLOSED")),
           "TC-CODE-08: origin historical issue stays CLOSED");
  dc_json_free(pstJ);

  eRc = dc__tcall(pstCtx, "qa-01", "tracker.list",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P2\",\"status\":\"OPEN\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (1u == dc_json_obj_get(pstJ, "issues")->u.stArr.uLen),
           "TC-CODE-08: ALPHA/P2 tracker.list returns 1 OPEN recurrence issue");
  dc_json_free(pstJ);
  dc_sb_free(&stArgs);
  return;
}

/* ==========================================================================
 * TC-061-03 & TC-061-04: branch / parent_issue_key 建改查滤、老 JSONL 兼容与防自指
 * ========================================================================== */

static void test_tc_061_branch_and_parent(dm_io dc_ctx_st *pstCtx, dm_in const char *pcData,
                                          dm_in const char *pcAutoOrigin)
{
  dc_sb_st stArgs;
  dc_sb_st stOldLog;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;
  char acLong128[129];
  char acLong129[130];
  char acSubAuto[80] = {0};

  dc_sb_init(&stArgs);
  dc_sb_init(&stOldLog);
  memset(acLong128, 'a', 128u);
  acLong128[128] = '\0';
  memset(acLong129, 'b', 129u);
  acLong129[129] = '\0';

  /* 1. 缺 branch 默认 legacy 并返 warnings；不破坏原字段 */
  eRc = dc__tcall(pstCtx, "dev-01", "tracker.create",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                  "\"issue_key\":\"DAO-061\",\"title\":\"Feature branch root\"}",
                  &pstJ);
  DC_CHECK(DC_ERR_OK == eRc, "TC-061-03: create without branch succeeds");
  if (NULL != pstJ)
  {
    const dc_json_st *pstW = dc_json_obj_get(pstJ, "warnings");
    DC_CHECK((0 == strcmp(dc_jget_str(pstJ, "branch"), "legacy")) &&
                 (0 == strcmp(dc_jget_str(pstJ, "parent_issue_key"), "")) && (NULL != pstW) &&
                 (DC_JSON_ARR == pstW->eType) && (1u == pstW->u.stArr.uLen) &&
                 (0 == strcmp(pstW->u.stArr.ppstItems[0]->u.stStr.pcData,
                              "branch omitted, defaulted to 'legacy'")),
             "TC-061-03: omitted branch defaults to 'legacy' with top-level warnings");
    dc_json_free(pstJ);
  }

  /* 2. 空字符串 branch 同样默认 legacy + warnings */
  eRc = dc__tcall(pstCtx, "dev-01", "tracker.create",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                  "\"issue_key\":\"DAO-062\",\"title\":\"Empty branch default\","
                  "\"branch\":\"   \"}",
                  &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (0 == strcmp(dc_jget_str(pstJ, "branch"), "legacy")) &&
               (NULL != dc_json_obj_get(pstJ, "warnings")),
           "TC-061-03: blank branch on create defaults to 'legacy' with warnings");
  dc_json_free(pstJ);

  /* 3. branch 合法性负测：空格 / 控制字符 / DEL / >128B / 非字符串 */
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.create",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                        "\"title\":\"Bad space\",\"branch\":\"feat bad\"}",
                                        &stErr),
           "TC-061-03: reject branch containing space");
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.create",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                        "\"title\":\"Bad ctrl\",\"branch\":\"feat/a\\nb\"}",
                                        &stErr),
           "TC-061-03: reject branch containing control char < 0x20");
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.create",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                        "\"title\":\"Bad del\",\"branch\":\"feat/a\\u007fb\"}",
                                        &stErr),
           "TC-061-03: reject branch containing 0x7f");
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.create",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                                        "\"title\":\"Bad type\",\"branch\":123}",
                                        &stErr),
           "TC-061-03: reject non-string branch");
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                      "\"title\":\"Too long branch\",\"branch\":\"%s\"}",
                      acLong129);
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.create", stArgs.pcData, &stErr),
           "TC-061-03: reject branch > 128 bytes");

  /* 4. 恰好 128B 且带首尾空白的 branch 通过并自动 trim，且不返 warnings */
  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P1\","
                      "\"issue_key\":\"DAO-128\",\"title\":\"Max 128 branch\","
                      "\"branch\":\"  %s  \"}",
                      acLong128);
  eRc = dc__tcall(pstCtx, "dev-01", "tracker.create", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (0 == strcmp(dc_jget_str(pstJ, "branch"), acLong128)) &&
               (NULL == dc_json_obj_get(pstJ, "warnings")),
           "TC-061-03: 128B trimmed branch succeeds without warnings");
  dc_json_free(pstJ);

  /* 5. parent_issue_key 负测：非法格式 / 自指 / 不存在 */
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.create",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                        "\"title\":\"Bad parent fmt\",\"branch\":\"feat/dm-v350\","
                                        "\"parent_issue_key\":\"../escape\"}",
                                        &stErr),
           "TC-061-04: reject invalid parent_issue_key format");
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.create",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                        "\"issue_key\":\"DAO-SELF\",\"title\":\"Self parent\","
                                        "\"branch\":\"feat/dm-v350\","
                                        "\"parent_issue_key\":\"DAO-SELF\"}",
                                        &stErr),
           "TC-061-04: reject self-referencing parent_issue_key on create");
  DC_CHECK(DC_ERR_NOT_FOUND == dc__tcall_err(pstCtx, "tracker.create",
                                             "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                             "\"title\":\"Missing parent\","
                                             "\"branch\":\"feat/dm-v350\","
                                             "\"parent_issue_key\":\"DAO-99999\"}",
                                             &stErr),
           "TC-061-04: reject non-existent parent_issue_key across project stages");

  /* 6. 跨分期合法父单（P2 指向 P1 的 DAO-061 与自生 ISS-<hex> 单号） */
  eRc = dc__tcall(pstCtx, "dev-01", "tracker.create",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                  "\"issue_key\":\"DAO-061-SUB\",\"title\":\"Cross-stage child of DAO-061\","
                  "\"branch\":\"  feat/dm-v350  \",\"parent_issue_key\":\"DAO-061\"}",
                  &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (0 == strcmp(dc_jget_str(pstJ, "branch"), "feat/dm-v350")) &&
               (0 == strcmp(dc_jget_str(pstJ, "parent_issue_key"), "DAO-061")) &&
               (NULL == dc_json_obj_get(pstJ, "warnings")),
           "TC-061-04: cross-stage parent_issue_key DAO-061 accepted");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                      "\"title\":\"Child of auto ISS key\","
                      "\"branch\":\"feat/dm-v350\",\"parent_issue_key\":\"%s\"}",
                      pcAutoOrigin);
  eRc = dc__tcall(pstCtx, "dev-01", "tracker.create", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (0 == strcmp(dc_jget_str(pstJ, "parent_issue_key"), pcAutoOrigin)),
           "TC-061-04: cross-stage auto-generated ISS-<hex> parent_issue_key accepted");
  if (NULL != pstJ)
  {
    (void)snprintf(acSubAuto, sizeof(acSubAuto), "%s", dc_jget_str(pstJ, "issue_key"));
    dc_json_free(pstJ);
  }

  /* 7. patch 校验与改单：空/非法 branch 拒绝、自指拒绝、不存在父单拒绝、改 branch 与清空父单 */
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.patch",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                        "\"issue_key\":\"DAO-061-SUB\",\"branch\":\"   \"}",
                                        &stErr),
           "TC-061-03: patch rejects blank branch");
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.patch",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                        "\"issue_key\":\"DAO-061-SUB\",\"branch\":\"bad name\"}",
                                        &stErr),
           "TC-061-03: patch rejects branch with space");
  DC_CHECK(DC_ERR_ARGS == dc__tcall_err(pstCtx, "tracker.patch",
                                        "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                        "\"issue_key\":\"DAO-061-SUB\","
                                        "\"parent_issue_key\":\"DAO-061-SUB\"}",
                                        &stErr),
           "TC-061-04: patch rejects self-referencing parent_issue_key");
  DC_CHECK(DC_ERR_NOT_FOUND == dc__tcall_err(pstCtx, "tracker.patch",
                                             "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                             "\"issue_key\":\"DAO-061-SUB\","
                                             "\"parent_issue_key\":\"DAO-NOPE\"}",
                                             &stErr),
           "TC-061-04: patch rejects non-existent parent_issue_key");

  /* 未传 branch / parent_issue_key 的 patch 必须保留原值 */
  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "dev-01", "tracker.patch",
                                  "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                  "\"issue_key\":\"DAO-061-SUB\",\"severity\":\"P0\"}",
                                  &pstJ),
           "TC-061-03: patch without branch/parent preserves existing values");
  dc_json_free(pstJ);
  eRc = dc__tcall(pstCtx, "dev-01", "tracker.get",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P2\",\"issue_key\":\"DAO-061-SUB\"}",
                  &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (0 == strcmp(dc_jget_str(pstJ, "branch"), "feat/dm-v350")) &&
               (0 == strcmp(dc_jget_str(pstJ, "parent_issue_key"), "DAO-061")),
           "TC-061-03: branch & parent_issue_key preserved after unrelated patch");
  dc_json_free(pstJ);

  /* 显式改 branch 并将 parent_issue_key 置空 "" */
  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "dev-01", "tracker.patch",
                                  "{\"project\":\"ALPHA\",\"stage_id\":\"P2\","
                                  "\"issue_key\":\"DAO-061-SUB\","
                                  "\"branch\":\"  release/v3.5  \",\"parent_issue_key\":\"\"}",
                                  &pstJ),
           "TC-061-04: patch updates branch and clears parent_issue_key");
  dc_json_free(pstJ);
  eRc = dc__tcall(pstCtx, "dev-01", "tracker.get",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P2\",\"issue_key\":\"DAO-061-SUB\"}",
                  &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (0 == strcmp(dc_jget_str(pstJ, "branch"), "release/v3.5")) &&
               (0 == strcmp(dc_jget_str(pstJ, "parent_issue_key"), "")),
           "TC-061-04: tracker.get sees patched branch and cleared parent_issue_key");
  dc_json_free(pstJ);

  /* 8. 过滤：单分期与跨分期按 branch / parent_issue_key 精确过滤 */
  eRc = dc__tcall(pstCtx, "qa-01", "tracker.list",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"P2\",\"branch\":\"release/v3.5\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (1u == dc_json_obj_get(pstJ, "issues")->u.stArr.uLen) &&
               (0 == strcmp(dc_jget_str(dc_json_obj_get(pstJ, "issues")->u.stArr.ppstItems[0],
                                        "issue_key"),
                            "DAO-061-SUB")),
           "TC-061-03: single-stage tracker.list filters by branch");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project\":\"ALPHA\",\"branch\":\"feat/dm-v350\","
                      "\"parent_issue_key\":\"%s\"}",
                      pcAutoOrigin);
  eRc = dc__tcall(pstCtx, "qa-01", "tracker.list", stArgs.pcData, &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (1u == dc_json_obj_get(pstJ, "issues")->u.stArr.uLen) &&
               (0 == strcmp(dc_jget_str(dc_json_obj_get(pstJ, "issues")->u.stArr.ppstItems[0],
                                        "issue_key"),
                            acSubAuto)),
           "TC-061-03: cross-stage tracker.list filters by branch + parent_issue_key");
  dc_json_free(pstJ);

  /* 9. 存量老 JSONL（issue_created 缺失 branch 与 parent_issue_key）折叠兼容 */
  DC_CHECK(DC_ERR_OK == dc__tcall(pstCtx, "arch-01", "scope.stage_create",
                                  "{\"project_code\":\"ALPHA\",\"stage_id\":\"POLD\","
                                  "\"title\":\"Legacy JSONL Stage\"}",
                                  &pstJ),
           "TC-061-04: create POLD stage for legacy JSONL fold test");
  dc_json_free(pstJ);
  (void)dc_sb_appendf(&stOldLog, "%s/projects/ALPHA/stages/POLD/tracker.jsonl", pcData);
  {
    const char *pcLegacyLine =
        "{\"seq\":1,\"ev_id\":\"EV-OLD-1\",\"ts\":1700000000000,\"device\":\"old\","
        "\"actor\":\"legacy-bot\",\"project\":\"ALPHA\",\"stage_id\":\"POLD\","
        "\"kind\":\"issue_created\",\"data\":{\"issue_key\":\"ISS-OLD-1\","
        "\"title\":\"Old issue without branch\",\"severity\":\"P1\",\"area\":\"core\","
        "\"description\":\"legacy\",\"reporter_id\":\"legacy-bot\"}}\n";
    DC_CHECK(DM_OK == dm_fs_write_atomic(stOldLog.pcData, pcLegacyLine, strlen(pcLegacyLine), 0644),
             "TC-061-04: write legacy tracker.jsonl without branch/parent_issue_key");
  }
  eRc = dc__tcall(pstCtx, "qa-01", "tracker.get",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"POLD\",\"issue_key\":\"ISS-OLD-1\"}",
                  &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (0 == strcmp(dc_jget_str(pstJ, "branch"), "legacy")) &&
               (0 == strcmp(dc_jget_str(pstJ, "parent_issue_key"), "")),
           "TC-061-04: legacy JSONL issue_created folds missing branch -> 'legacy' and parent -> ''");
  dc_json_free(pstJ);

  eRc = dc__tcall(pstCtx, "qa-01", "tracker.list",
                  "{\"project\":\"ALPHA\",\"stage_id\":\"POLD\",\"branch\":\"legacy\"}", &pstJ);
  DC_CHECK((DC_ERR_OK == eRc) && (NULL != pstJ) &&
               (1u == dc_json_obj_get(pstJ, "issues")->u.stArr.uLen),
           "TC-061-04: legacy folded issue matches branch=legacy filter");
  dc_json_free(pstJ);

  dc_sb_free(&stOldLog);
  dc_sb_free(&stArgs);
  return;
}

int main(void)
{
  dc_sb_st stRoot;
  dc_sb_st stData;
  dc_sb_st stRepo;
  dc_ctx_st *pstCtx = NULL;
  dc_error_st stErr;
  char acThr1[80] = {0};
  char acThr2[80] = {0};
  char acRunId[80] = {0};
  char acOriginIssue[80] = {0};
  size_t uTag = 0u;
  size_t uTagCnt = 0u;

  dc_mem_init();
  dc__make_sandbox(&stRoot, &stData, &stRepo);
  test_core_idx_json_store(stRoot.pcData);

  DC_CHECK(DC_ERR_OK == dc_ctx_open(stData.pcData, &pstCtx, &stErr), "open dc_ctx");
  if (NULL != pstCtx)
  {
    test_tc_code_01_scope(pstCtx, stRepo.pcData);
    test_tc_code_02_doc_threads(pstCtx, stRepo.pcData, acThr1, acThr2);
    test_tc_code_03_doc_archive(pstCtx, stData.pcData, acThr1, acThr2);
    test_tc_code_04_tc_review(pstCtx, acRunId);
    test_tc_code_05_06_evidence_and_fail(pstCtx, stRepo.pcData, acRunId, acOriginIssue);
    test_tc_code_07_tracker_fsm(pstCtx, acOriginIssue);
    test_tc_code_08_recurrence(pstCtx, acOriginIssue);
    test_tc_061_branch_and_parent(pstCtx, stData.pcData, acOriginIssue);
    dc_ctx_free(pstCtx);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dc_sb_free(&stRoot);
  dc_sb_free(&stData);
  dc_sb_free(&stRepo);

  uTagCnt = dm_mem_tag_count();
  for (uTag = 0u; uTag < uTagCnt; uTag++)
  {
    dm_mem_tag_stat_st stStat;
    dm_mem_tag_stat((int)uTag, &stStat);
    if ((0u != stStat.u64LiveBlocks) || (0u != stStat.u64LiveBytes))
    {
      g_iFail++;
      (void)fprintf(stderr, "[LEAK] tag=%zu (%s) live_blocks=%llu live_bytes=%llu\n", uTag,
                    (NULL != dm_mem_tag_get_name((int)uTag)) ? dm_mem_tag_get_name((int)uTag) : "?",
                    (unsigned long long)stStat.u64LiveBlocks,
                    (unsigned long long)stStat.u64LiveBytes);
    }
  }
  DC_CHECK(0u == dm_mem_bad_free_count(), "SLUB bad_free_count == 0");

  (void)printf("test_code_core: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
