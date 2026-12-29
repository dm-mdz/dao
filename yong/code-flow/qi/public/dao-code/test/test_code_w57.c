/**
 ******************************************************************************
 * @file    test_code_w57.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   W5.7 五项刚需专项回归与安全负测（doc.scan/read 3 级重锚、tc 5 态、
 *          tracker 附件/跨分期/WONTFIX/commit_sha、bootstrap、HTTP 上传安全与 SLUB 0 泄漏）。
 ******************************************************************************
 */

#include "dao_code.h"
#include "dc_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* printf / fprintf / snprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* strcmp / strstr / strlen / memcpy / memcmp / memset */

static int s_iPass = 0;
static int s_iFail = 0;

#define W57_CHECK(cond, msg)                                                                       \
  do                                                                                               \
  {                                                                                                \
    if (cond)                                                                                      \
    {                                                                                              \
      s_iPass++;                                                                                   \
    }                                                                                              \
    else                                                                                           \
    {                                                                                              \
      s_iFail++;                                                                                   \
      (void)fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));                      \
    }                                                                                              \
  } while (0)

static bool_t w57__make_tmp(dm_in const char *pcTag, dm_out dc_sb_st *pstOut)
{
  dc_sb_st stBase;
  uint8 auRand[4] = {0u, 0u, 0u, 0u};

  dc_sb_init(&stBase);
  if (DC_ERR_OK != dc_plat_tmpdir(&stBase))
  {
    dc_sb_free(&stBase);
    return DM_FALSE;
  }
  (void)dc_plat_random_bytes(auRand, sizeof(auRand));
  dc_sb_clear(pstOut);
  (void)dc_sb_appendf(pstOut, "%s/%s_%02x%02x%02x%02x", stBase.pcData, pcTag,
                      (unsigned int)auRand[0], (unsigned int)auRand[1], (unsigned int)auRand[2],
                      (unsigned int)auRand[3]);
  dc_sb_free(&stBase);
  return (DM_OK == dm_fs_mkdir_p(pstOut->pcData, 0755)) ? DM_TRUE : DM_FALSE;
}

static dc_err_code_et w57__call(dm_io dc_ctx_st *pstCtx, dm_in const char *pcActor,
                                dm_in const char *pcAction, dm_in const char *pcArgs,
                                dm_out dc_json_st **ppstOut)
{
  dc_call_req_st stReq = {pstCtx, pcActor, pcAction, pcArgs};
  dc_sb_st stOut;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;

  if (NULL != ppstOut)
  {
    *ppstOut = NULL;
  }
  dc_sb_init(&stOut);
  dc_err_clear(&stErr);
  eRc = dc_call(&stReq, &stOut, &stErr);
  if ((DC_ERR_OK == eRc) && (NULL != ppstOut))
  {
    (void)dc_json_parse(stOut.pcData, stOut.uLen, ppstOut, &stErr);
  }
  dc_sb_free(&stOut);
  return eRc;
}

static void w57__make_symlink(dm_in const char *pcTarget, dm_in const char *pcLink)
{
  dm_fs_st stReq;

  memset(&stReq, 0, sizeof(stReq));
  (void)dm_fs_symlink(NULL, &stReq, pcTarget, pcLink, 0, NULL);
  dm_fs_req_cleanup(&stReq);
  return;
}

/* ==========================================================================
 * 1. doc.scan / doc.read / 3 级重锚 / 3 态 / 归档备注 + 符号链接逃逸 403
 * ========================================================================== */

static void w57__verify_doc_reanchor(dm_io dc_ctx_st *pstCtx, dm_in const char *pcRepo,
                                     dm_in const char *pcDocx)
{
  dc_sb_st stPath;
  dc_sb_st stArgs;
  dc_json_st *pstJ = NULL;

  dc_sb_init(&stPath);
  dc_sb_init(&stArgs);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "rev1", "doc.thread_open",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-PRD\",\"thread_id\":\"THR-T1\","
                                   "\"quote\":\"TARGET_ONE\",\"prefix\":\"Line2 alpha_pre \","
                                   "\"suffix\":\" alpha_suf\",\"line_start\":2,\"line_end\":2,"
                                   "\"comment\":\"check one\"}",
                                   &pstJ),
            "doc: open THR-T1");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "rev1", "doc.thread_open",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-PRD\",\"thread_id\":\"THR-T2\","
                                   "\"quote\":\"TARGET_TWO\",\"prefix\":\"Line4 beta_pre \","
                                   "\"suffix\":\" beta_suf\",\"line_start\":4,\"line_end\":4,"
                                   "\"comment\":\"check two\"}",
                                   &pstJ),
            "doc: open THR-T2");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "rev1", "doc.thread_open",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-PRD\",\"thread_id\":\"THR-T3\","
                                   "\"quote\":\"TARGET_GONE\",\"prefix\":\"Line5 gamma_pre \","
                                   "\"suffix\":\" gamma_suf\",\"line_start\":5,\"line_end\":5,"
                                   "\"comment\":\"check three\"}",
                                   &pstJ),
            "doc: open THR-T3");
  dc_json_free(pstJ);

  (void)dc_plat_path_join(&stPath, pcDocx, "prd_main.md");
  {
    const char *pcEdited = "\xEF\xBB\xBF# PRD Main\r\n"
                           "Line2 alpha_pre TARGET_ONE alpha_suf\r\n"
                           "Inserted A\r\nInserted B\r\nInserted C\r\n"
                           "Line3 filler\r\n"
                           "Line4 beta_pre TARGET_TWO beta_suf\r\n"
                           "Line8 replaced\r\n";
    (void)dm_fs_write_atomic(stPath.pcData, pcEdited, strlen(pcEdited), 0644);
  }
  (void)dc_sb_appendf(&stArgs,
                      "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                      "\"doc_id\":\"DOC-PRD\",\"project_root\":\"%s\"}",
                      pcRepo);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "rev1", "doc.read", stArgs.pcData, &pstJ),
            "doc.read succeeds after edit");
  if (NULL != pstJ)
  {
    const char *pcContent = dc_jget_str(pstJ, "content");
    const char *pcHash = dc_jget_str(pstJ, "doc_hash");
    const dc_json_st *pstThrs = dc_json_obj_get(pstJ, "threads");
    W57_CHECK((NULL != pcContent) && ('#' == pcContent[0]) && (NULL == strchr(pcContent, '\r')),
              "doc.read strips UTF-8 BOM and normalizes CRLF -> LF");
    W57_CHECK((NULL != pcHash) && (64u == strlen(pcHash)), "doc.read returns 64-hex doc_hash");
    W57_CHECK(3 == dc_jget_int(pstJ, "open_count", -1), "doc.read open_count == 3");
    W57_CHECK(1 == dc_jget_int(pstJ, "orphaned_count", -1), "doc.read orphaned_count == 1");
    if ((NULL != pstThrs) && (DC_JSON_ARR == pstThrs->eType) && (3u == pstThrs->u.stArr.uLen))
    {
      const dc_json_st *pstT1 = pstThrs->u.stArr.ppstItems[0];
      const dc_json_st *pstT2 = pstThrs->u.stArr.ppstItems[1];
      const dc_json_st *pstT3 = pstThrs->u.stArr.ppstItems[2];
      W57_CHECK((1 == dc_jget_int(pstT1, "reanchor_tier", 0)) &&
                    (0 == strcmp(dc_jget_str(pstT1, "anchor_state"), "ATTACHED")) &&
                    (2 == dc_jget_int(pstT1, "line_start", 0)),
                "reanchor Tier 1 exact hit at line 2");
      W57_CHECK((2 == dc_jget_int(pstT2, "reanchor_tier", 0)) &&
                    (0 == strcmp(dc_jget_str(pstT2, "anchor_state"), "ATTACHED")) &&
                    (7 == dc_jget_int(pstT2, "line_start", 0)),
                "reanchor Tier 2 +/-15 window shifted to line 7");
      W57_CHECK((3 == dc_jget_int(pstT3, "reanchor_tier", 0)) &&
                    (0 == strcmp(dc_jget_str(pstT3, "anchor_state"), "ORPHANED")),
                "reanchor Tier 3 deleted quote marked ORPHANED");
    }
    dc_json_free(pstJ);
  }
  dc_sb_free(&stArgs);
  dc_sb_free(&stPath);
  return;
}

static void w57__verify_doc_3state_archive(dm_io dc_ctx_st *pstCtx)
{
  dc_json_st *pstJ = NULL;

  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "dev", "doc.thread_status",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"thread_id\":\"THR-T1\",\"status\":\"RESOLVED\"}",
                                   &pstJ),
            "doc.thread_status -> RESOLVED ok");
  W57_CHECK((NULL != pstJ) && (dc_jget_int(pstJ, "resolved_at", 0) > 0),
            "RESOLVED records resolved_at");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa", "doc.thread_status",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"thread_id\":\"THR-T2\",\"status\":\"VERIFIED\"}",
                                   &pstJ),
            "doc.thread_status -> VERIFIED ok");
  W57_CHECK((NULL != pstJ) && (dc_jget_int(pstJ, "verified_at", 0) > 0),
            "VERIFIED records verified_at");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "doc.lifecycle",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-PRD\",\"lifecycle\":\"IN_REVIEW\"}",
                                   &pstJ),
            "doc: IN_REVIEW");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "doc.lifecycle",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-PRD\",\"lifecycle\":\"APPROVED\"}",
                                   &pstJ),
            "doc: APPROVED");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_CONFLICT == w57__call(pstCtx, "arch", "doc.archive",
                                         "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                         "\"doc_id\":\"DOC-PRD\",\"note\":\"blocked\"}",
                                         &pstJ),
            "doc.archive blocked 409 when 1 OPEN thread remains");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa", "doc.thread_status",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"thread_id\":\"THR-T3\",\"status\":\"VERIFIED\"}",
                                   &pstJ),
            "doc: THR-T3 -> VERIFIED clears OPEN");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "doc.archive",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-PRD\",\"note\":\"v1 baseline signoff\"}",
                                   &pstJ),
            "doc.archive succeeds with RESOLVED+VERIFIED threads and note");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "doc.archives",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-PRD\"}",
                                   &pstJ),
            "doc.archives query ok");
  if (NULL != pstJ)
  {
    const dc_json_st *pstA = dc_json_obj_get(pstJ, "archives");
    W57_CHECK(
        (NULL != pstA) && (1u == pstA->u.stArr.uLen) &&
            (0 == strcmp(dc_jget_str(pstA->u.stArr.ppstItems[0], "note"), "v1 baseline signoff")),
        "doc.archives preserves archive note");
    dc_json_free(pstJ);
  }
  return;
}

static void w57__verify_doc_r1_shifts_and_lock(dm_in dc_ctx_st *pstCtx, dm_in const char *pcRepo,
                                               dm_in const char *pcFile,
                                               dm_in const char *pcLongPre)
{
  dc_sb_st stArgs;
  dc_sb_st stDoc;
  dc_json_st *pstJ = NULL;

  dc_sb_init(&stArgs);
  dc_sb_init(&stDoc);
  /* Tier 1 校验 */
  (void)dc_sb_appendf(&stArgs,
                      "{\"project_code\":\"R1\",\"stage_id\":\"P1\","
                      "\"doc_id\":\"DOC-CN\",\"project_root\":\"%s\"}",
                      pcRepo);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "rev", "doc.read", stArgs.pcData, &pstJ),
            "W57-02/03: doc.read Tier 1 with Chinese tail prefix & INT64_MAX ok");
  if (NULL != pstJ)
  {
    const dc_json_st *pstThrs = dc_json_obj_get(pstJ, "threads");
    W57_CHECK(
        (NULL != pstThrs) && (2u == pstThrs->u.stArr.uLen) &&
            (1 == dc_jget_int(pstThrs->u.stArr.ppstItems[0], "reanchor_tier", 0)) &&
            (0 == strcmp(dc_jget_str(pstThrs->u.stArr.ppstItems[0], "anchor_state"), "ATTACHED")),
        "W57-02: >128B Chinese prefix hits Tier 1 ATTACHED");
    dc_json_free(pstJ);
  }

  /* 文档前面插入 4 行，验证超 128B 中文 prefix 仍命中 Tier 2 到第 6 行且 INT64_MAX 0 UBSan */
  (void)dc_sb_appendf(&stDoc, "# CN\nA\nB\nC\nD\n%sCN_QUOTE_TARGET suffix_ok\n", pcLongPre);
  (void)dm_fs_write_atomic(pcFile, stDoc.pcData, stDoc.uLen, 0644);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "rev", "doc.read", stArgs.pcData, &pstJ),
            "W57-02/03: doc.read Tier 2 shifted with Chinese tail prefix ok");
  if (NULL != pstJ)
  {
    const dc_json_st *pstThrs = dc_json_obj_get(pstJ, "threads");
    W57_CHECK((NULL != pstThrs) && (2u == pstThrs->u.stArr.uLen) &&
                  (2 == dc_jget_int(pstThrs->u.stArr.ppstItems[0], "reanchor_tier", 0)) &&
                  (6 == dc_jget_int(pstThrs->u.stArr.ppstItems[0], "line_start", 0)),
              "W57-02: >128B Chinese prefix shifted to line 6 via Tier 2");
    dc_json_free(pstJ);
  }

  /* 锁期后 doc.scan 必须返回 409 DC_ERR_CONFLICT */
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "scope.stage_status",
                                   "{\"project_code\":\"R1\",\"stage_id\":\"P1\","
                                   "\"status\":\"LOCKED\"}",
                                   &pstJ),
            "r1-doc: lock stage P1");
  dc_json_free(pstJ);
  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(
      &stArgs, "{\"project_code\":\"R1\",\"stage_id\":\"P1\",\"project_root\":\"%s\"}", pcRepo);
  W57_CHECK(DC_ERR_CONFLICT == w57__call(pstCtx, "arch", "doc.scan", stArgs.pcData, &pstJ),
            "doc.scan on LOCKED stage rejected with 409 DC_ERR_CONFLICT");
  dc_json_free(pstJ);

  dc_sb_free(&stDoc);
  dc_sb_free(&stArgs);
  return;
}

static void w57__verify_doc_r1_edge_cases(dm_in const char *pcTmp)
{
  dc_sb_st stData;
  dc_sb_st stRepo;
  dc_sb_st stDocx;
  dc_sb_st stFile;
  dc_sb_st stArgs;
  dc_sb_st stLongPre;
  dc_ctx_st *pstCtx = NULL;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;
  size_t uI = 0u;

  dc_sb_init(&stData);
  dc_sb_init(&stRepo);
  dc_sb_init(&stDocx);
  dc_sb_init(&stFile);
  dc_sb_init(&stArgs);
  dc_sb_init(&stLongPre);
  (void)dc_plat_path_join(&stData, pcTmp, "doc_r1_data");
  (void)dc_plat_path_join(&stRepo, pcTmp, "doc_r1_repo");
  (void)dc_plat_path_join(&stDocx, stRepo.pcData, "docx");
  (void)dm_fs_mkdir_p(stDocx.pcData, 0755);
  /* 构造 > 128B 中文 prefix（每个中文 3B，50 个汉字 = 150B），末尾紧贴目标词 */
  for (uI = 0u; uI < 45u; uI++)
  {
    (void)dc_sb_append(&stLongPre, "\xe4\xb8\xad");
  }
  (void)dc_sb_append(&stLongPre, "\xe5\xb0\xbe\xe9\x83\xa8\xe9\x94\x9a\xe7\x82\xb9:");
  (void)dc_plat_path_join(&stFile, stDocx.pcData, "cn_long.md");
  {
    dc_sb_st stDoc;
    dc_sb_init(&stDoc);
    (void)dc_sb_appendf(&stDoc, "# CN\n%sCN_QUOTE_TARGET suffix_ok\n", stLongPre.pcData);
    (void)dm_fs_write_atomic(stFile.pcData, stDoc.pcData, stDoc.uLen, 0644);
    dc_sb_free(&stDoc);
  }

  W57_CHECK(DC_ERR_OK == dc_ctx_open(stData.pcData, &pstCtx, &stErr), "r1-doc: open ctx");
  (void)dc_sb_appendf(&stArgs, "{\"project_code\":\"R1\",\"name\":\"R1\",\"repo_root\":\"%s\"}",
                      stRepo.pcData);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "scope.project_create", stArgs.pcData, &pstJ),
            "r1-doc: create project");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "scope.stage_create",
                                   "{\"project_code\":\"R1\",\"stage_id\":\"P1\",\"title\":\"P1\"}",
                                   &pstJ),
            "r1-doc: create stage");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "doc.register",
                                   "{\"project_code\":\"R1\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-CN\",\"doc_type\":\"PRD\","
                                   "\"rel_path\":\"docx/cn_long.md\",\"title\":\"CN\"}",
                                   &pstJ),
            "r1-doc: register DOC-CN");
  dc_json_free(pstJ);

  /* W57-02: 超 128B 中文 prefix 必须尾部截断且不劈裂 UTF-8，支持 Tier 1 与 Tier 2 重锚 */
  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project_code\":\"R1\",\"stage_id\":\"P1\",\"doc_id\":\"DOC-CN\","
                      "\"thread_id\":\"THR-CN\",\"quote\":\"CN_QUOTE_TARGET\","
                      "\"prefix\":\"%s\",\"suffix\":\" suffix_ok\","
                      "\"line_start\":2,\"line_end\":2,\"comment\":\"cn tail\"}",
                      stLongPre.pcData);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "rev", "doc.thread_open", stArgs.pcData, &pstJ),
            "W57-02: open thread with >128B Chinese prefix");
  if (NULL != pstJ)
  {
    const char *pcSavedPre = dc_jget_str(pstJ, "prefix");
    W57_CHECK((NULL != pcSavedPre) && (strlen(pcSavedPre) <= 128u) &&
                  (0x80u != (((unsigned char)pcSavedPre[0]) & 0xC0u)) &&
                  (NULL != strstr(pcSavedPre, "\xe5\xb0\xbe\xe9\x83\xa8\xe9\x94\x9a\xe7\x82\xb9:")),
              "W57-02: Chinese prefix tail-truncated on UTF-8 boundary keeping right-side anchor");
    dc_json_free(pstJ);
  }
  /* W57-03: line_end = INT64_MAX 负测，不得触发 UBSan 有符号溢出 */
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "rev", "doc.thread_open",
                                   "{\"project_code\":\"R1\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-CN\",\"thread_id\":\"THR-MAX\","
                                   "\"quote\":\"CN_QUOTE_TARGET\",\"prefix\":\"\","
                                   "\"line_start\":1,\"line_end\":9223372036854775807,"
                                   "\"comment\":\"max line_end\"}",
                                   &pstJ),
            "W57-03: open thread with line_end=INT64_MAX");
  dc_json_free(pstJ);

  w57__verify_doc_r1_shifts_and_lock(pstCtx, stRepo.pcData, stFile.pcData, stLongPre.pcData);

  dc_ctx_free(pstCtx);
  dc_sb_free(&stLongPre);
  dc_sb_free(&stArgs);
  dc_sb_free(&stFile);
  dc_sb_free(&stDocx);
  dc_sb_free(&stRepo);
  dc_sb_free(&stData);
  return;
}

static void test_doc_scan_read_reanchor(dm_in const char *pcTmp)
{
  dc_sb_st stData;
  dc_sb_st stRepo;
  dc_sb_st stDocx;
  dc_sb_st stSub;
  dc_sb_st stHid;
  dc_sb_st stOutside;
  dc_sb_st stPath;
  dc_sb_st stArgs;
  dc_ctx_st *pstCtx = NULL;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;

  dc_sb_init(&stData);
  dc_sb_init(&stRepo);
  dc_sb_init(&stDocx);
  dc_sb_init(&stSub);
  dc_sb_init(&stHid);
  dc_sb_init(&stOutside);
  dc_sb_init(&stPath);
  dc_sb_init(&stArgs);
  (void)dc_plat_path_join(&stData, pcTmp, "doc_data");
  (void)dc_plat_path_join(&stRepo, pcTmp, "doc_repo");
  (void)dc_plat_path_join(&stDocx, stRepo.pcData, "docx");
  (void)dc_plat_path_join(&stSub, stDocx.pcData, "arch");
  (void)dc_plat_path_join(&stHid, stDocx.pcData, ".hidden");
  (void)dc_plat_path_join(&stOutside, pcTmp, "secret_outside.md");
  (void)dm_fs_mkdir_p(stSub.pcData, 0755);
  (void)dm_fs_mkdir_p(stHid.pcData, 0755);
  (void)dm_fs_write_atomic(stOutside.pcData, "# SECRET\n", 9u, 0644);

  (void)dc_plat_path_join(&stPath, stDocx.pcData, "01_sow.md");
  (void)dm_fs_write_atomic(stPath.pcData, "# SOW\n", 6u, 0644);
  (void)dc_plat_path_join(&stPath, stDocx.pcData, "prd_main.md");
  {
    const char *pcBomDoc = "\xEF\xBB\xBF# PRD Main\r\n"
                           "Line2 alpha_pre TARGET_ONE alpha_suf\r\n"
                           "Line3 filler\r\n"
                           "Line4 beta_pre TARGET_TWO beta_suf\r\n"
                           "Line5 gamma_pre TARGET_GONE gamma_suf\r\n";
    (void)dm_fs_write_atomic(stPath.pcData, pcBomDoc, strlen(pcBomDoc), 0644);
  }
  (void)dc_plat_path_join(&stPath, stSub.pcData, "hld-overview.md");
  (void)dm_fs_write_atomic(stPath.pcData, "# HLD\n", 6u, 0644);
  (void)dc_plat_path_join(&stPath, stSub.pcData, "dd-01-detail.md");
  (void)dm_fs_write_atomic(stPath.pcData, "# LLD\n", 6u, 0644);
  (void)dc_plat_path_join(&stPath, stDocx.pcData, "misc_notes.md");
  (void)dm_fs_write_atomic(stPath.pcData, "# Notes\n", 8u, 0644);
  (void)dc_plat_path_join(&stPath, stHid.pcData, "ignore.md");
  (void)dm_fs_write_atomic(stPath.pcData, "# Hidden\n", 9u, 0644);
  (void)dc_plat_path_join(&stPath, stDocx.pcData, "escape_link.md");
  w57__make_symlink(stOutside.pcData, stPath.pcData);

  W57_CHECK(DC_ERR_OK == dc_ctx_open(stData.pcData, &pstCtx, &stErr), "doc: open ctx");
  (void)dc_sb_appendf(&stArgs, "{\"project_code\":\"W57\",\"name\":\"W57\",\"repo_root\":\"%s\"}",
                      stRepo.pcData);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "scope.project_create", stArgs.pcData, &pstJ),
            "doc: create project");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK ==
                w57__call(pstCtx, "arch", "scope.stage_create",
                          "{\"project_code\":\"W57\",\"stage_id\":\"P1\",\"title\":\"S1\"}", &pstJ),
            "doc: create stage P1");
  dc_json_free(pstJ);

  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project_code\":\"W57\",\"stage_id\":\"P1\",\"project_root\":\"%s\"}",
                      stRepo.pcData);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "doc.scan", stArgs.pcData, &pstJ),
            "doc.scan first run ok");
  W57_CHECK((NULL != pstJ) && (5 == dc_jget_int(pstJ, "scanned", -1)) &&
                (5 == dc_jget_int(pstJ, "registered", -1)) &&
                (0 == dc_jget_int(pstJ, "skipped", -1)),
            "doc.scan registered 5 docs (hidden & outside symlink ignored)");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "doc.scan", stArgs.pcData, &pstJ),
            "doc.scan second run ok");
  W57_CHECK((NULL != pstJ) && (5 == dc_jget_int(pstJ, "scanned", -1)) &&
                (0 == dc_jget_int(pstJ, "registered", -1)) &&
                (5 == dc_jget_int(pstJ, "skipped", -1)),
            "doc.scan idempotent second run skips all 5");
  dc_json_free(pstJ);

  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "doc.register",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-ESC\",\"doc_type\":\"OTHER\","
                                   "\"rel_path\":\"docx/escape_link.md\",\"title\":\"Esc\"}",
                                   &pstJ),
            "doc: register symlink doc for negative test");
  dc_json_free(pstJ);
  dc_sb_clear(&stArgs);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                      "\"doc_id\":\"DOC-ESC\",\"project_root\":\"%s\"}",
                      stRepo.pcData);
  W57_CHECK(DC_ERR_FORBIDDEN == w57__call(pstCtx, "qa", "doc.read", stArgs.pcData, &pstJ),
            "doc.read symlink escape rejected with 403 DC_ERR_FORBIDDEN");
  dc_json_free(pstJ);

  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "doc.register",
                                   "{\"project_code\":\"W57\",\"stage_id\":\"P1\","
                                   "\"doc_id\":\"DOC-PRD\",\"doc_type\":\"PRD\","
                                   "\"rel_path\":\"docx/prd_main.md\",\"title\":\"PRD Main\"}",
                                   &pstJ),
            "doc: register DOC-PRD");
  dc_json_free(pstJ);

  w57__verify_doc_reanchor(pstCtx, stRepo.pcData, stDocx.pcData);
  w57__verify_doc_3state_archive(pstCtx);

  dc_ctx_free(pstCtx);
  dc_sb_free(&stArgs);
  dc_sb_free(&stPath);
  dc_sb_free(&stOutside);
  dc_sb_free(&stHid);
  dc_sb_free(&stSub);
  dc_sb_free(&stDocx);
  dc_sb_free(&stRepo);
  dc_sb_free(&stData);
  return;
}

/* ==========================================================================
 * 2. TC 实用字段 / tc.get / DEPRECATED / COMMENT / 5 态结果 + Tracker + Bootstrap
 * ========================================================================== */

static void w57__verify_tc_cases(dm_io dc_ctx_st *pstCtx)
{
  dc_json_st *pstJ = NULL;

  W57_CHECK(DC_ERR_ARGS == w57__call(pstCtx, "qa", "tc.create",
                                     "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                     "\"title\":\"BadPrio\",\"priority\":\"P9\","
                                     "\"preconditions\":\"ready\","
                                     "\"steps\":\"1\",\"expected\":\"2\"}",
                                     &pstJ),
            "tc.create rejects invalid priority P9");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_ARGS == w57__call(pstCtx, "qa", "tc.create",
                                     "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                     "\"title\":\"NoPre\",\"priority\":\"P1\","
                                     "\"steps\":\"1\",\"expected\":\"2\"}",
                                     &pstJ),
            "tc.create rejects missing preconditions (400)");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.create",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-1\",\"title\":\"Login\",\"suite\":\"auth\","
                                   "\"target_device\":\"mac\",\"priority\":\"P0\","
                                   "\"preconditions\":\"auth ready\","
                                   "\"author_name\":\"qa1\",\"steps\":\"1\",\"expected\":\"ok\"}",
                                   &pstJ),
            "tc.create TC-1 with extended fields");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.create",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-2\",\"title\":\"Sync\",\"suite\":\"sync\","
                                   "\"target_device\":\"ios\",\"priority\":\"P2\","
                                   "\"preconditions\":\"sync ready\","
                                   "\"steps\":\"1\",\"expected\":\"ok\"}",
                                   &pstJ),
            "tc.create TC-2");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.create",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-3\",\"title\":\"Old\",\"suite\":\"auth\","
                                   "\"target_device\":\"mac\",\"priority\":\"P3\","
                                   "\"preconditions\":\"old ready\","
                                   "\"steps\":\"1\",\"expected\":\"ok\"}",
                                   &pstJ),
            "tc.create TC-3 for DEPRECATED");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.review",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-1\",\"status\":\"IN_REVIEW\"}",
                                   &pstJ),
            "tc.review TC-1 IN_REVIEW");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "lead1", "tc.review",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-1\",\"status\":\"COMMENT\","
                                   "\"review_note\":\"Add edge case\"}",
                                   &pstJ),
            "tc.review TC-1 COMMENT");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "lead1", "tc.review",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-1\",\"status\":\"APPROVED\"}",
                                   &pstJ),
            "tc.review TC-1 APPROVED");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.review",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-2\",\"status\":\"IN_REVIEW\"}",
                                   &pstJ),
            "tc.review TC-2 IN_REVIEW");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "lead1", "tc.review",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-2\",\"status\":\"APPROVED\"}",
                                   &pstJ),
            "tc.review TC-2 APPROVED");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "lead1", "tc.review",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-3\",\"status\":\"DEPRECATED\"}",
                                   &pstJ),
            "tc.review TC-3 DEPRECATED");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.get",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"tc_key\":\"TC-1\"}",
                                   &pstJ),
            "tc.get TC-1 ok");
  if (NULL != pstJ)
  {
    const dc_json_st *pstRevs = dc_json_obj_get(pstJ, "reviews");
    W57_CHECK((NULL != pstRevs) && (3u == pstRevs->u.stArr.uLen) &&
                  (0 == strcmp(dc_jget_str(pstJ, "suite"), "auth")) &&
                  (0 == strcmp(dc_jget_str(pstJ, "priority"), "P0")) &&
                  (0 == strcmp(dc_jget_str(pstJ, "reviewer_name"), "lead1")),
              "tc.get returns full fields + 3 review history entries");
    dc_json_free(pstJ);
  }
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.list",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"suite\":\"auth\",\"target_device\":\"mac\","
                                   "\"priority\":\"P0\"}",
                                   &pstJ),
            "tc.list multi-dim filter ok");
  if (NULL != pstJ)
  {
    const dc_json_st *pstCases = dc_json_obj_get(pstJ, "cases");
    W57_CHECK((NULL != pstCases) && (1u == pstCases->u.stArr.uLen),
              "tc.list multi-dim filter matches exactly 1 case");
    dc_json_free(pstJ);
  }
  return;
}

static void w57__verify_tc_runs(dm_io dc_ctx_st *pstCtx, dm_in const char *pcEvFile)
{
  dc_sb_st stArgs;
  dc_json_st *pstJ = NULL;

  dc_sb_init(&stArgs);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.run_create",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"run_id\":\"RUN-AUTO\",\"title\":\"Auto Run\","
                                   "\"env_label\":\"macOS-15\"}",
                                   &pstJ),
            "tc.run_create default APPROVED auto-fill ok");
  W57_CHECK((NULL != pstJ) && (2 == dc_jget_int(pstJ, "total", -1)) &&
                (2 == dc_jget_int(pstJ, "pending", -1)) &&
                (0 == strcmp(dc_jget_str(pstJ, "env_label"), "macOS-15")),
            "tc.run_create returns total=2, pending=2 and env_label");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.result_set",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"run_id\":\"RUN-AUTO\",\"tc_key\":\"TC-1\","
                                   "\"status\":\"BLOCKED\",\"actual_device\":\"mac-mini\"}",
                                   &pstJ),
            "tc.result_set BLOCKED without evidence ok");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.result_set",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"run_id\":\"RUN-AUTO\",\"tc_key\":\"TC-2\","
                                   "\"status\":\"SKIP\",\"actual_device\":\"iphone15\"}",
                                   &pstJ),
            "tc.result_set SKIP without evidence ok");
  dc_json_free(pstJ);
  (void)dc_sb_appendf(&stArgs,
                      "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                      "\"run_id\":\"RUN-AUTO\",\"tc_key\":\"TC-1\",\"status\":\"PASS\","
                      "\"actual_device\":\"mac-mini\",\"evidence_summary\":\"ok\","
                      "\"evidence_paths\":[\"%s\"]}",
                      pcEvFile);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.result_set", stArgs.pcData, &pstJ),
            "tc.result_set PASS with real file ok");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tc.run_get",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"run_id\":\"RUN-AUTO\"}",
                                   &pstJ),
            "tc.run_get ok");
  W57_CHECK((NULL != pstJ) && (2 == dc_jget_int(pstJ, "total", -1)) &&
                (1 == dc_jget_int(pstJ, "pass", -1)) && (1 == dc_jget_int(pstJ, "skip", -1)) &&
                (0 == dc_jget_int(pstJ, "pending", -1)),
            "tc.run_get counts pass=1, skip=1, pending=0");
  dc_json_free(pstJ);
  dc_sb_free(&stArgs);
  return;
}

static void w57__verify_tracker_bootstrap(dm_io dc_ctx_st *pstCtx)
{
  dc_json_st *pstJ = NULL;

  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tracker.create",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"issue_key\":\"ISS-1\",\"title\":\"Bug P1\","
                                   "\"severity\":\"P0\",\"area\":\"core\",\"assignee_id\":\"dev1\","
                                   "\"attachments\":[\"/api/uploads/a.png\"]}",
                                   &pstJ),
            "tracker.create P1 issue with attachments ok");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa2", "tracker.create",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P2\","
                                   "\"issue_key\":\"ISS-2\",\"title\":\"Bug P2\","
                                   "\"severity\":\"P2\",\"area\":\"ui\",\"assignee_id\":\"dev2\"}",
                                   &pstJ),
            "tracker.create P2 issue ok");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_ARGS == w57__call(pstCtx, "dev1", "tracker.transition",
                                     "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                     "\"issue_key\":\"ISS-1\",\"action\":\"submit_dev\","
                                     "\"commit\":\"not-hex!\",\"note\":\"fix\"}",
                                     &pstJ),
            "submit_dev rejects non-hex commit_sha (400)");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_ARGS == w57__call(pstCtx, "dev1", "tracker.transition",
                                     "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                     "\"issue_key\":\"ISS-1\",\"action\":\"submit_dev\","
                                     "\"commit\":\"abc12\",\"note\":\"fix\"}",
                                     &pstJ),
            "submit_dev rejects <7 char commit_sha (400)");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_ARGS == w57__call(pstCtx, "arch", "tracker.transition",
                                     "{\"project_code\":\"APP\",\"stage_id\":\"P2\","
                                     "\"issue_key\":\"ISS-2\",\"action\":\"wontfix\"}",
                                     &pstJ),
            "wontfix rejects empty note (400)");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "tracker.transition",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P2\","
                                   "\"issue_key\":\"ISS-2\",\"action\":\"wontfix\","
                                   "\"note\":\"Deferred to next release\"}",
                                   &pstJ),
            "wontfix transitions OPEN -> WONTFIX");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_CONFLICT == w57__call(pstCtx, "dev2", "tracker.patch",
                                         "{\"project_code\":\"APP\",\"stage_id\":\"P2\","
                                         "\"issue_key\":\"ISS-2\",\"severity\":\"P1\"}",
                                         &pstJ),
            "cannot patch WONTFIX issue (409)");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK ==
                w57__call(pstCtx, "qa1", "tracker.list", "{\"project_code\":\"APP\"}", &pstJ),
            "tracker.list cross-stage ok");
  if (NULL != pstJ)
  {
    const dc_json_st *pstIss = dc_json_obj_get(pstJ, "issues");
    W57_CHECK((NULL != pstIss) && (2u == pstIss->u.stArr.uLen),
              "cross-stage tracker.list returns 2 issues across P1 & P2");
    dc_json_free(pstJ);
  }
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "qa1", "tracker.list",
                                   "{\"project_code\":\"APP\",\"status\":\"WONTFIX\","
                                   "\"severity\":\"P2\",\"assignee_id\":\"dev2\","
                                   "\"reporter_id\":\"qa2\",\"area\":\"ui\"}",
                                   &pstJ),
            "tracker.list cross-stage 5-dim filter ok");
  if (NULL != pstJ)
  {
    const dc_json_st *pstIss = dc_json_obj_get(pstJ, "issues");
    W57_CHECK((NULL != pstIss) && (1u == pstIss->u.stArr.uLen) &&
                  (0 == strcmp(dc_jget_str(pstIss->u.stArr.ppstItems[0], "issue_key"), "ISS-2")),
              "cross-stage 5-dim filter returns only ISS-2");
    dc_json_free(pstJ);
  }
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "scope.bootstrap",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\"}", &pstJ),
            "scope.bootstrap ok");
  if (NULL != pstJ)
  {
    const dc_json_st *pstProjs = dc_json_obj_get(pstJ, "projects");
    const dc_json_st *pstSts = ((NULL != pstProjs) && (1u == pstProjs->u.stArr.uLen))
                                   ? dc_json_obj_get(pstProjs->u.stArr.ppstItems[0], "stages")
                                   : NULL;
    W57_CHECK((NULL != pstSts) && (2u == pstSts->u.stArr.uLen),
              "bootstrap returns project with 2 stages");
    if ((NULL != pstSts) && (2u == pstSts->u.stArr.uLen))
    {
      const dc_json_st *pstS1 = pstSts->u.stArr.ppstItems[0];
      const dc_json_st *pstS2 = pstSts->u.stArr.ppstItems[1];
      W57_CHECK((3 == dc_jget_int(pstS1, "cases_total", -1)) &&
                    (2 == dc_jget_int(pstS1, "cases_approved", -1)) &&
                    (1 == dc_jget_int(pstS1, "issues_open", -1)) &&
                    (0 == dc_jget_int(pstS2, "issues_open", -1)) &&
                    (1 == dc_jget_int(pstS2, "issues_total", -1)),
                "bootstrap stage stats accurate");
    }
    dc_json_free(pstJ);
  }
  return;
}

static void test_tc_tracker_bootstrap(dm_in const char *pcTmp)
{
  dc_sb_st stData;
  dc_sb_st stEvFile;
  dc_ctx_st *pstCtx = NULL;
  dc_json_st *pstJ = NULL;
  dc_error_st stErr;

  dc_sb_init(&stData);
  dc_sb_init(&stEvFile);
  (void)dc_plat_path_join(&stData, pcTmp, "ttb_data");
  (void)dc_plat_path_join(&stEvFile, pcTmp, "ev_pass.log");
  (void)dm_fs_write_atomic(stEvFile.pcData, "pass evidence bytes\n", 20u, 0644);

  W57_CHECK(DC_ERR_OK == dc_ctx_open(stData.pcData, &pstCtx, &stErr), "ttb: open ctx");
  W57_CHECK(DC_ERR_OK ==
                w57__call(pstCtx, "arch", "scope.project_create",
                          "{\"project_code\":\"APP\",\"name\":\"App\",\"repo_root\":\".\"}", &pstJ),
            "ttb: create project APP");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "scope.stage_create",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"title\":\"Old P1\"}",
                                   &pstJ),
            "ttb: create stage P1");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "scope.stage_create",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P2\","
                                   "\"title\":\"P2\"}",
                                   &pstJ),
            "ttb: create stage P2");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK == w57__call(pstCtx, "arch", "scope.stage_rename",
                                   "{\"project_code\":\"APP\",\"stage_id\":\"P1\","
                                   "\"name\":\"Phase 1 Renamed\"}",
                                   &pstJ),
            "scope.stage_rename ok");
  dc_json_free(pstJ);
  W57_CHECK(DC_ERR_OK ==
                w57__call(pstCtx, "arch", "scope.stage_list", "{\"project_code\":\"APP\"}", &pstJ),
            "scope.stage_list ok");
  if (NULL != pstJ)
  {
    const dc_json_st *pstArr = dc_json_obj_get(pstJ, "stages");
    W57_CHECK(
        (NULL != pstArr) && (2u == pstArr->u.stArr.uLen) &&
            (0 == strcmp(dc_jget_str(pstArr->u.stArr.ppstItems[0], "title"), "Phase 1 Renamed")),
        "stage_rename persisted in stage_list");
    dc_json_free(pstJ);
  }
  w57__verify_tc_cases(pstCtx);
  w57__verify_tc_runs(pstCtx, stEvFile.pcData);
  w57__verify_tracker_bootstrap(pstCtx);

  dc_ctx_free(pstCtx);
  dc_sb_free(&stEvFile);
  dc_sb_free(&stData);
  return;
}

/* ==========================================================================
 * 3. HTTP 附件上传/读取安全负测（伪魔数 400 / >10MiB 413 / 路径穿越 403）与新路由实测
 * ========================================================================== */

typedef struct
{
  dm_loop_st stLoop;
  dm_process_st stProc;
  dm_pipe_st stIn;
  dm_pipe_st stOut;
  dm_timer_st stTimer;
  dc_sb_st stOutBuf;
  bool_t bReady;
  bool_t bExited;
  int64 i64ExitCode;
} w57__srv_st;

static void w57__alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug, dm_out dm_buf_st *pstBuf)
{
  size_t uSz = (uSug > 4096u) ? 4096u : ((0u == uSug) ? 256u : uSug);
  char *pcP = (char *)dc_mem_alloc(uSz, DC_MEM_TAG_HTTP);

  (void)pstH;
  *pstBuf = dm_buf_init(pcP, (NULL != pcP) ? (unsigned int)uSz : 0u);
  return;
}

static void w57__srv_read(dm_io dm_stream_st *pstS, dm_in ssize_t iN, dm_in const dm_buf_st *pstB)
{
  w57__srv_st *pstC = (w57__srv_st *)pstS->data;

  if ((iN > 0) && (NULL != pstC) && (NULL != pstB->base))
  {
    (void)dc_sb_append_n(&pstC->stOutBuf, pstB->base, (size_t)iN);
    if ((DM_FALSE == pstC->bReady) && (NULL != strstr(pstC->stOutBuf.pcData, "listening on")))
    {
      pstC->bReady = DM_TRUE;
      (void)dm_timer_stop(&pstC->stTimer);
      dm_stop(&pstC->stLoop);
    }
  }
  dc_mem_free(pstB->base);
  if ((iN < 0) && (0 == dm_is_closing((dm_handle_st *)pstS)))
  {
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void w57__srv_exit(dm_io dm_process_st *pstP, dm_in int64_t i64S, dm_in int iSig)
{
  w57__srv_st *pstC = (w57__srv_st *)pstP->data;

  (void)iSig;
  if (NULL != pstC)
  {
    pstC->bExited = DM_TRUE;
    pstC->i64ExitCode = (int64)i64S;
    if (0 == dm_is_closing((dm_handle_st *)&pstC->stTimer))
    {
      (void)dm_timer_stop(&pstC->stTimer);
      dm_close((dm_handle_st *)&pstC->stTimer, NULL);
    }
    dm_stop(&pstC->stLoop);
  }
  if (0 == dm_is_closing((dm_handle_st *)pstP))
  {
    dm_close((dm_handle_st *)pstP, NULL);
  }
  return;
}

static void w57__srv_timeout(dm_io dm_timer_st *pstT)
{
  w57__srv_st *pstC = (w57__srv_st *)pstT->data;

  if (NULL != pstC)
  {
    dm_stop(&pstC->stLoop);
  }
  return;
}

static void w57__walk_close(dm_io dm_handle_st *pstH, dm_io void *pvArg)
{
  (void)pvArg;
  if (0 == dm_is_closing(pstH))
  {
    dm_close(pstH, NULL);
  }
  return;
}

static bool_t w57__srv_start(dm_out w57__srv_st *pstC, dm_in const char *const *ppcArgv)
{
  dm_process_options_st stOpt;
  dm_stdio_container_st astStdio[3];

  memset(pstC, 0, sizeof(*pstC));
  dc_sb_init(&pstC->stOutBuf);
  if (0 != dm_loop_init(&pstC->stLoop))
  {
    return DM_FALSE;
  }
  (void)dm_pipe_init(&pstC->stLoop, &pstC->stIn, 0);
  (void)dm_pipe_init(&pstC->stLoop, &pstC->stOut, 0);
  (void)dm_timer_init(&pstC->stLoop, &pstC->stTimer);
  pstC->stOut.data = pstC;
  pstC->stProc.data = pstC;
  pstC->stTimer.data = pstC;

  memset(astStdio, 0, sizeof(astStdio));
  astStdio[0].flags = DM_CREATE_PIPE | DM_READABLE_PIPE;
  astStdio[0].data.stream = (dm_stream_st *)&pstC->stIn;
  astStdio[1].flags = DM_CREATE_PIPE | DM_WRITABLE_PIPE;
  astStdio[1].data.stream = (dm_stream_st *)&pstC->stOut;
  astStdio[2].flags = DM_IGNORE;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.file = ppcArgv[0];
  stOpt.args = (char **)(uintptr_t)ppcArgv;
  stOpt.stdio_count = 3;
  stOpt.stdio = astStdio;
  stOpt.exit_cb = w57__srv_exit;

  if (0 != dm_spawn(&pstC->stLoop, &pstC->stProc, &stOpt))
  {
    dm_walk(&pstC->stLoop, w57__walk_close, NULL);
    (void)dm_run(&pstC->stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&pstC->stLoop);
    dc_sb_free(&pstC->stOutBuf);
    return DM_FALSE;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stOut, w57__alloc_cb, w57__srv_read);
  (void)dm_timer_start(&pstC->stTimer, w57__srv_timeout, 5000u, 0u);
  (void)dm_run(&pstC->stLoop, DM_RUN_DEFAULT);
  return pstC->bReady;
}

static int64 w57__srv_stop(dm_io w57__srv_st *pstC)
{
  int64 i64Code = -1;

  if (0 == dm_is_closing((dm_handle_st *)&pstC->stIn))
  {
    dm_close((dm_handle_st *)&pstC->stIn, NULL);
  }
  if ((DM_FALSE == pstC->bExited) && (0 == dm_is_closing((dm_handle_st *)&pstC->stTimer)))
  {
    (void)dm_timer_start(&pstC->stTimer, w57__srv_timeout, 5000u, 0u);
    (void)dm_run(&pstC->stLoop, DM_RUN_DEFAULT);
  }
  i64Code = pstC->i64ExitCode;
  dm_walk(&pstC->stLoop, w57__walk_close, NULL);
  (void)dm_run(&pstC->stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&pstC->stLoop);
  dc_sb_free(&pstC->stOutBuf);
  return i64Code;
}

static uint16 w57__pick_port(void)
{
  dm_loop_st stLoop;
  dm_tcp_st stTcp;
  struct sockaddr_in stAddr;
  struct sockaddr_storage stBound;
  int iNameLen = (int)sizeof(stBound);
  uint16 u16Port = 0u;

  if (0 != dm_loop_init(&stLoop))
  {
    return 0u;
  }
  (void)dm_tcp_init(&stLoop, &stTcp);
  (void)dm_ip4_addr("127.0.0.1", 0, &stAddr);
  if ((0 == dm_tcp_bind(&stTcp, (const struct sockaddr *)&stAddr, 0u)) &&
      (0 == dm_tcp_getsockname(&stTcp, (struct sockaddr *)&stBound, &iNameLen)))
  {
    u16Port = ntohs(((const struct sockaddr_in *)&stBound)->sin_port);
  }
  dm_close((dm_handle_st *)&stTcp, NULL);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  return u16Port;
}

typedef struct
{
  dm_tcp_st stTcp;
  dm_connect_st stConn;
  dm_write_st stWr;
  const char *pcReq;
  size_t uReqLen;
  dc_sb_st stResp;
} w57__hcli_st;

static void w57__hcli_read(dm_io dm_stream_st *pstS, dm_in ssize_t iN, dm_in const dm_buf_st *pstB)
{
  w57__hcli_st *pstC = (w57__hcli_st *)pstS->data;

  if ((iN > 0) && (NULL != pstC) && (NULL != pstB->base))
  {
    (void)dc_sb_append_n(&pstC->stResp, pstB->base, (size_t)iN);
  }
  dc_mem_free(pstB->base);
  if ((iN < 0) && (0 == dm_is_closing((dm_handle_st *)pstS)))
  {
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void w57__hcli_conn(dm_io dm_connect_st *pstReq, dm_in int iSt)
{
  w57__hcli_st *pstC = (w57__hcli_st *)pstReq->data;

  if (0 != iSt)
  {
    dm_close((dm_handle_st *)&pstC->stTcp, NULL);
    return;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stTcp, w57__alloc_cb, w57__hcli_read);
  {
    dm_buf_st stBuf = dm_buf_init((char *)(uintptr_t)pstC->pcReq, (unsigned int)pstC->uReqLen);
    (void)dm_write(&pstC->stWr, (dm_stream_st *)&pstC->stTcp, &stBuf, 1u, NULL);
  }
  return;
}

typedef struct
{
  uint16 u16Port;
  const char *pcMethod;
  const char *pcPath;
  const char *pcTok;
  const dc_sb_st *pstBody;
} w57__hreq_st;

static int w57__http_req(dm_in const w57__hreq_st *pstR, dm_out dc_sb_st *pstResp)
{
  dm_loop_st stLoop;
  w57__hcli_st stCli;
  struct sockaddr_in stAddr;
  dc_sb_st stReq;
  size_t uBLen =
      ((NULL != pstR->pstBody) && (NULL != pstR->pstBody->pcData)) ? pstR->pstBody->uLen : 0u;
  int iCode = 0;

  dc_sb_clear(pstResp);
  dc_sb_init(&stReq);
  (void)dc_sb_appendf(&stReq,
                      "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nContent-Type: application/json\r\n"
                      "Content-Length: %zu\r\nConnection: close\r\n",
                      pstR->pcMethod, pstR->pcPath, (unsigned int)pstR->u16Port, uBLen);
  if ((NULL != pstR->pcTok) && ('\0' != pstR->pcTok[0]))
  {
    (void)dc_sb_appendf(&stReq, "X-Dao-Token: %s\r\n", pstR->pcTok);
  }
  (void)dc_sb_append(&stReq, "\r\n");
  if (uBLen > 0u)
  {
    (void)dc_sb_append_n(&stReq, pstR->pstBody->pcData, uBLen);
  }

  memset(&stCli, 0, sizeof(stCli));
  dc_sb_init(&stCli.stResp);
  stCli.pcReq = stReq.pcData;
  stCli.uReqLen = stReq.uLen;
  if (0 == dm_loop_init(&stLoop))
  {
    (void)dm_tcp_init(&stLoop, &stCli.stTcp);
    stCli.stTcp.data = &stCli;
    stCli.stConn.data = &stCli;
    (void)dm_ip4_addr("127.0.0.1", (int)pstR->u16Port, &stAddr);
    (void)dm_tcp_connect(&stCli.stConn, &stCli.stTcp, (const struct sockaddr *)&stAddr,
                         w57__hcli_conn);
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&stLoop);
  }
  if ((NULL != stCli.stResp.pcData) && (0 == strncmp(stCli.stResp.pcData, "HTTP/1.1 ", 9u)))
  {
    iCode = (int)strtol(stCli.stResp.pcData + 9u, NULL, 10);
    (void)dc_sb_append_n(pstResp, stCli.stResp.pcData, stCli.stResp.uLen);
  }
  dc_sb_free(&stCli.stResp);
  dc_sb_free(&stReq);
  return iCode;
}

static void w57__verify_png_upload(dm_in uint16 u16Port, dm_in const char *pcTok)
{
  static const uint8 s_au8Png[12] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au,
                                     0x1Au, 0x0Au, 0x00u, 0x00u, 0x00u, 0x0Du};
  dc_sb_st stBody;
  dc_sb_st stResp;
  dc_sb_st stGetResp;
  dc_json_st *pstWrap = NULL;
  dc_error_st stErr;
  const char *pcJsonStart = NULL;
  const char *pcUrl = NULL;

  dc_sb_init(&stBody);
  dc_sb_init(&stResp);
  dc_sb_init(&stGetResp);
  (void)dc_sb_append(&stBody, "{\"filename\":\"shot.png\",\"data_base64\":\"iVBORw0KGgoAAAAN\"}");
  {
    w57__hreq_st stReq = {u16Port, "POST", "/api/uploads", pcTok, &stBody};
    W57_CHECK(200 == w57__http_req(&stReq, &stResp), "HTTP-W57: valid PNG upload returns 200");
  }
  pcJsonStart = strstr(stResp.pcData, "\r\n\r\n");
  if ((NULL != pcJsonStart) &&
      (DC_ERR_OK == dc_json_parse(pcJsonStart + 4, strlen(pcJsonStart + 4), &pstWrap, &stErr)))
  {
    const dc_json_st *pstRes = dc_json_obj_get(pstWrap, "result");
    pcUrl = dc_jget_str(pstRes, "url");
    W57_CHECK((NULL != pcUrl) && (0 == strncmp(pcUrl, "/api/uploads/", 13u)) &&
                  (12 == dc_jget_int(pstRes, "size", 0)),
              "HTTP-W57: upload response contains url & size=12");
  }
  if (NULL != pcUrl)
  {
    w57__hreq_st stGet = {u16Port, "GET", pcUrl, pcTok, NULL};
    const char *pcHdrEnd = NULL;
    W57_CHECK(200 == w57__http_req(&stGet, &stGetResp), "HTTP-W57: GET uploaded PNG returns 200");
    W57_CHECK((NULL != strstr(stGetResp.pcData, "Content-Type: image/png")) &&
                  (NULL != strstr(stGetResp.pcData, "X-Content-Type-Options: nosniff")),
              "HTTP-W57: GET PNG sets Content-Type: image/png + nosniff");
    pcHdrEnd = strstr(stGetResp.pcData, "\r\n\r\n");
    W57_CHECK((NULL != pcHdrEnd) &&
                  ((stGetResp.uLen - (size_t)((pcHdrEnd + 4) - stGetResp.pcData)) == 12u) &&
                  (0 == memcmp(pcHdrEnd + 4, s_au8Png, 12u)),
              "HTTP-W57: GET PNG binary payload exact match");
  }
  dc_json_free(pstWrap);
  dc_sb_free(&stGetResp);
  dc_sb_free(&stResp);
  dc_sb_free(&stBody);
  return;
}

static void w57__verify_upload_negatives(dm_in uint16 u16Port, dm_in const char *pcTok,
                                         dm_in const char *pcDataDir)
{
  dc_sb_st stBody;
  dc_sb_st stResp;
  dc_sb_st stUpDir;
  dc_sb_st stTarget;
  dc_sb_st stLink;
  char acChunk[1024];
  size_t uRem = (((size_t)10u * 1024u * 1024u) / 3u + 2u) * 4u;

  dc_sb_init(&stBody);
  dc_sb_init(&stResp);
  dc_sb_init(&stUpDir);
  dc_sb_init(&stTarget);
  dc_sb_init(&stLink);
  /* 缺 X-Dao-Token -> 401 */
  (void)dc_sb_append(&stBody, "{\"filename\":\"shot.png\",\"data_base64\":\"iVBORw0KGgoAAAAN\"}");
  {
    w57__hreq_st stNoTok = {u16Port, "POST", "/api/uploads", NULL, &stBody};
    W57_CHECK(401 == w57__http_req(&stNoTok, &stResp),
              "HTTP-W57: POST /api/uploads without X-Dao-Token returns 401");
  }
  /* 伪造魔数 -> 400 */
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody,
                     "{\"filename\":\"fake.png\",\"data_base64\":\"PGh0bWw+ZmFrZTwvaHRtbD4=\"}");
  {
    w57__hreq_st stReq = {u16Port, "POST", "/api/uploads", pcTok, &stBody};
    W57_CHECK(400 == w57__http_req(&stReq, &stResp), "HTTP-W57: forged image magic rejected 400");
  }
  /* > 10 MiB -> 413 */
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"filename\":\"big.png\",\"data_base64\":\"");
  memset(acChunk, 'A', sizeof(acChunk));
  while (uRem > 0u)
  {
    size_t uTake = (uRem > sizeof(acChunk)) ? sizeof(acChunk) : uRem;
    (void)dc_sb_append_n(&stBody, acChunk, uTake);
    uRem -= uTake;
  }
  (void)dc_sb_append(&stBody, "\"}");
  {
    w57__hreq_st stReq = {u16Port, "POST", "/api/uploads", pcTok, &stBody};
    W57_CHECK(413 == w57__http_req(&stReq, &stResp), "HTTP-W57: decoded >10 MiB rejected 413");
  }
  /* uploads/ 同目录内 symlink -> 403 */
  (void)dc_plat_path_join(&stUpDir, pcDataDir, "uploads");
  (void)dc_plat_path_join(&stTarget, stUpDir.pcData, "inner_real.png");
  (void)dc_plat_path_join(&stLink, stUpDir.pcData, "inner_link.png");
  (void)dm_fs_write_atomic(stTarget.pcData, "\x89PNG\r\n\x1a\n", 8u, 0644);
  w57__make_symlink(stTarget.pcData, stLink.pcData);
  {
    w57__hreq_st stTr1 = {u16Port, "GET", "/api/uploads/../../etc/passwd", pcTok, NULL};
    w57__hreq_st stTr2 = {u16Port, "GET", "/api/uploads/%2e%2e%2fsecret.png", pcTok, NULL};
    w57__hreq_st stTr3 = {u16Port, "GET", "/api/uploads/inner_link.png", pcTok, NULL};
    w57__hreq_st stTr4 = {u16Port, "GET", "/api/uploads/bad%ZZ.png", pcTok, NULL};
    w57__hreq_st stQ0 = {
        u16Port, "GET",
        "/api/docs/DOC-1/content?project_code=WEB1&stage_id=S1&project_root=/tmp%00x", pcTok, NULL};
    w57__hreq_st stQz = {u16Port, "GET",
                         "/api/docs/DOC-1/content?project_code=WEB1&stage_id=S1&project_root=%ZZ",
                         pcTok, NULL};
    /* DM v3.5.3 RFC path-traversal guard rejects with 400 */
    W57_CHECK(400 == w57__http_req(&stTr1, &stResp),
              "HTTP-W57: /api/uploads/../../etc/passwd rejected 400");
    W57_CHECK(400 == w57__http_req(&stTr2, &stResp),
              "HTTP-W57: URL-encoded traversal rejected 400");
    W57_CHECK(403 == w57__http_req(&stTr3, &stResp),
              "W57-04: in-directory symlink in uploads/ rejected 403");
    W57_CHECK(403 == w57__http_req(&stTr4, &stResp),
              "W57-01: malformed %ZZ in /api/uploads rejected 403");
    W57_CHECK(400 == w57__http_req(&stQ0, &stResp), "W57-01: %00 in query string rejected 400");
    W57_CHECK(400 == w57__http_req(&stQz, &stResp),
              "W57-01: malformed %ZZ in query string rejected 400");
  }
  dc_sb_free(&stLink);
  dc_sb_free(&stTarget);
  dc_sb_free(&stUpDir);
  dc_sb_free(&stResp);
  dc_sb_free(&stBody);
  return;
}

static void w57__verify_http_tracker_061(dm_in uint16 u16Port, dm_in const char *pcTok)
{
  dc_sb_st stBody;
  dc_sb_st stResp;
  dc_json_st *pstWrap = NULL;
  dc_error_st stErr;
  const char *pcJsonStart = NULL;

  dc_sb_init(&stBody);
  dc_sb_init(&stResp);

  /* 创建第二个分期 S2 用于跨分期父单 HTTP 测试 */
  (void)dc_sb_append(&stBody, "{\"stage_id\":\"S2\",\"title\":\"Stage 2\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/projects/WEB1/stages", pcTok, &stBody};
    W57_CHECK(200 == w57__http_req(&stR, &stResp), "TC-061-03 HTTP: create stage S2");
  }

  /* 1. POST /api/issues 缺 branch 默认 legacy 并返 warnings */
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"project_code\":\"WEB1\",\"stage_id\":\"S1\","
                              "\"issue_key\":\"ISS-H1\",\"title\":\"HTTP Root Issue\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/issues", pcTok, &stBody};
    W57_CHECK(200 == w57__http_req(&stR, &stResp), "TC-061-03 HTTP: POST /api/issues omit branch");
    W57_CHECK((NULL != strstr(stResp.pcData, "\"branch\":\"legacy\"")) &&
                  (NULL != strstr(stResp.pcData, "branch omitted, defaulted to 'legacy'")),
              "TC-061-03 HTTP: omitted branch returns legacy & warnings");
  }

  /* 2. POST /api/issues 跨分期父单 + feat/dm-v350 */
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"project_code\":\"WEB1\",\"stage_id\":\"S2\","
                              "\"issue_key\":\"ISS-H2\",\"title\":\"HTTP Child Issue\","
                              "\"branch\":\"feat/dm-v350\",\"parent_issue_key\":\"ISS-H1\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/issues", pcTok, &stBody};
    W57_CHECK(200 == w57__http_req(&stR, &stResp),
              "TC-061-03 HTTP: POST /api/issues with branch & cross-stage parent");
  }

  /* 3. HTTP 负测：非法 branch 400、不存在父单 404 */
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"project_code\":\"WEB1\",\"stage_id\":\"S2\","
                              "\"title\":\"Bad Branch\",\"branch\":\"bad space\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/issues", pcTok, &stBody};
    W57_CHECK(400 == w57__http_req(&stR, &stResp),
              "TC-061-03 HTTP: invalid branch rejected with 400");
  }
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"project_code\":\"WEB1\",\"stage_id\":\"S2\","
                              "\"title\":\"Missing Parent\",\"branch\":\"feat/dm-v350\","
                              "\"parent_issue_key\":\"ISS-NOPE\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/issues", pcTok, &stBody};
    W57_CHECK(404 == w57__http_req(&stR, &stResp),
              "TC-061-04 HTTP: non-existent parent_issue_key rejected with 404");
  }

  /* 4. GET /api/issues?branch=...&parent_issue_key=... 精确过滤（含 URL 编码斜杠） */
  {
    w57__hreq_st stR = {u16Port, "GET",
                        "/api/issues?project_code=WEB1&branch=feat%2Fdm-v350"
                        "&parent_issue_key=ISS-H1",
                        pcTok, NULL};
    W57_CHECK(200 == w57__http_req(&stR, &stResp),
              "TC-061-03 HTTP: GET /api/issues?branch=feat%2Fdm-v350&parent_issue_key=ISS-H1");
    pcJsonStart = strstr(stResp.pcData, "\r\n\r\n");
    if ((NULL != pcJsonStart) &&
        (DC_ERR_OK == dc_json_parse(pcJsonStart + 4, strlen(pcJsonStart + 4), &pstWrap, &stErr)))
    {
      const dc_json_st *pstRes = dc_json_obj_get(pstWrap, "result");
      const dc_json_st *pstArr = dc_json_obj_get(pstRes, "issues");
      W57_CHECK((NULL != pstArr) && (DC_JSON_ARR == pstArr->eType) && (1u == pstArr->u.stArr.uLen) &&
                    (0 == strcmp(dc_jget_str(pstArr->u.stArr.ppstItems[0], "issue_key"), "ISS-H2")),
                "TC-061-03 HTTP: query filter matches exactly ISS-H2");
      dc_json_free(pstWrap);
      pstWrap = NULL;
    }
  }

  /* 5. PATCH /api/issues/ISS-H2 改 branch 并清空 parent_issue_key */
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"project_code\":\"WEB1\",\"stage_id\":\"S2\","
                              "\"branch\":\"main\",\"parent_issue_key\":\"\"}");
  {
    w57__hreq_st stR = {u16Port, "PATCH", "/api/issues/ISS-H2", pcTok, &stBody};
    W57_CHECK(200 == w57__http_req(&stR, &stResp),
              "TC-061-04 HTTP: PATCH /api/issues/ISS-H2 updates branch & clears parent");
  }
  {
    w57__hreq_st stR = {u16Port, "GET", "/api/issues?project_code=WEB1&branch=main", pcTok, NULL};
    W57_CHECK(200 == w57__http_req(&stR, &stResp),
              "TC-061-03 HTTP: GET /api/issues?branch=main returns 200");
    W57_CHECK((NULL != strstr(stResp.pcData, "\"issue_key\":\"ISS-H2\"")) &&
                  (NULL != strstr(stResp.pcData, "\"parent_issue_key\":\"\"")),
              "TC-061-04 HTTP: patched ISS-H2 has branch=main and empty parent_issue_key");
  }

  dc_sb_free(&stResp);
  dc_sb_free(&stBody);
  return;
}

static void w57__verify_cli_tracker_061(dm_in const char *pcBin, dm_in const char *pcDataDir)
{
  dc_spawn_res_st stRes;
  const char *apcCreate[] = {pcBin,
                             "--data-dir",
                             pcDataDir,
                             "tracker",
                             "create",
                             "project_code=WEB1",
                             "stage_id=S2",
                             "issue_key=ISS-CLI1",
                             "title=CLI Branch Issue",
                             "branch=feat/cli-061",
                             "parent_issue_key=ISS-H1",
                             NULL};
  const char *apcPatch[] = {pcBin,
                            "--data-dir",
                            pcDataDir,
                            "tracker",
                            "patch",
                            "project_code=WEB1",
                            "stage_id=S2",
                            "issue_key=ISS-CLI1",
                            "parent_issue_key=",
                            NULL};
  const char *apcList[] = {pcBin,
                           "--data-dir",
                           pcDataDir,
                           "tracker",
                           "list",
                           "project_code=WEB1",
                           "branch=feat/cli-061",
                           NULL};
  dc_spawn_cfg_st stCfg;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = pcBin;
  stCfg.u32TimeoutMs = 10000u;
  stCfg.uMaxOutBytes = 65536u;

  stCfg.ppcArgv = apcCreate;
  W57_CHECK((DM_OK == dc_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode) &&
                (NULL != stRes.stStdout.pcData) &&
                (NULL != strstr(stRes.stStdout.pcData, "\"branch\":\"feat/cli-061\"")) &&
                (NULL != strstr(stRes.stStdout.pcData, "\"parent_issue_key\":\"ISS-H1\"")),
            "TC-061-03 CLI: tracker create key=value persists branch & parent_issue_key");
  dc_spawn_res_free(&stRes);

  stCfg.ppcArgv = apcPatch;
  W57_CHECK((DM_OK == dc_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
            "TC-061-04 CLI: tracker patch parent_issue_key= clears parent");
  dc_spawn_res_free(&stRes);

  stCfg.ppcArgv = apcList;
  W57_CHECK((DM_OK == dc_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode) &&
                (NULL != stRes.stStdout.pcData) &&
                (NULL != strstr(stRes.stStdout.pcData, "\"issue_key\":\"ISS-CLI1\"")) &&
                (NULL != strstr(stRes.stStdout.pcData, "\"parent_issue_key\":\"\"")),
            "TC-061-03 CLI: tracker list branch=feat/cli-061 matches cleared child");
  dc_spawn_res_free(&stRes);
  return;
}

static void test_http_uploads_and_routes(dm_in const char *pcBin, dm_in const char *pcTmp)
{
  dc_sb_st stData;
  dc_sb_st stTokDir;
  dc_sb_st stTok;
  dc_sb_st stBody;
  dc_sb_st stResp;
  w57__srv_st stSrv;
  dc_error_st stErr;
  char acPort[16];
  uint16 u16Port = w57__pick_port();

  dc_sb_init(&stData);
  dc_sb_init(&stTokDir);
  dc_sb_init(&stTok);
  dc_sb_init(&stBody);
  dc_sb_init(&stResp);
  (void)dc_plat_path_join(&stData, pcTmp, "http_w57_data");
  (void)dc_plat_path_join(&stTokDir, pcTmp, "http_w57_tok");
  (void)dm_fs_mkdir_p(stTokDir.pcData, 0700);
  (void)dm_os_setenv("DAO_LOCAL_DIR", stTokDir.pcData);
  (void)snprintf(acPort, sizeof(acPort), "%u", (unsigned int)u16Port);

  {
    const char *apcServe[] = {pcBin,    "--data-dir", stData.pcData,         "serve",
                              "--port", acPort,       "--exit-on-stdin-eof", NULL};
    W57_CHECK(DM_TRUE == w57__srv_start(&stSrv, apcServe), "HTTP-W57: serve started");
  }
  W57_CHECK(DC_ERR_OK == dc_http_token_read(u16Port, &stTok, &stErr), "HTTP-W57: token read ok");

  w57__verify_png_upload(u16Port, stTok.pcData);
  w57__verify_upload_negatives(u16Port, stTok.pcData, stData.pcData);

  (void)dc_sb_append(&stBody, "{\"project_code\":\"WEB1\",\"name\":\"Web\",\"repo_root\":\".\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/projects", stTok.pcData, &stBody};
    W57_CHECK(200 == w57__http_req(&stR, &stResp), "HTTP-W57: POST /api/projects");
  }
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"stage_id\":\"S1\",\"title\":\"Init\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/projects/WEB1/stages", stTok.pcData, &stBody};
    W57_CHECK(200 == w57__http_req(&stR, &stResp), "HTTP-W57: POST /api/projects/WEB1/stages");
  }
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"name\":\"Renamed Via PATCH\"}");
  {
    w57__hreq_st stR = {u16Port, "PATCH", "/api/projects/WEB1/stages/S1", stTok.pcData, &stBody};
    W57_CHECK(200 == w57__http_req(&stR, &stResp),
              "HTTP-W57: PATCH /api/projects/WEB1/stages/S1 returns 200");
  }
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"project_code\":\"WEB1\",\"stage_id\":\"S1\",\"tc_key\":\"TC-W0\","
                              "\"title\":\"Missing Fields\",\"steps\":\"1\",\"expected\":\"2\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/cases", stTok.pcData, &stBody};
    W57_CHECK(400 == w57__http_req(&stR, &stResp),
              "HTTP-W57: POST /api/cases without priority/preconditions returns 400");
  }
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody,
                     "{\"project_code\":\"WEB1\",\"stage_id\":\"S1\",\"tc_key\":\"TC-W1\","
                     "\"title\":\"Case 1\",\"priority\":\"P1\",\"preconditions\":\"web ready\","
                     "\"test_kind\":\"negative\",\"steps\":\"1\",\"expected\":\"2\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/cases", stTok.pcData, &stBody};
    W57_CHECK(200 == w57__http_req(&stR, &stResp), "HTTP-W57: POST /api/cases");
  }
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"project_code\":\"WEB1\",\"stage_id\":\"S1\",\"kind\":\"cr\","
                              "\"title\":\"CR bad\",\"capability_scope\":\"shared\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/issues", stTok.pcData, &stBody};
    W57_CHECK(400 == w57__http_req(&stR, &stResp),
              "HTTP-W57: POST /api/issues kind=cr missing compat_impact returns 400");
  }
  dc_sb_clear(&stBody);
  (void)dc_sb_append(&stBody, "{\"project_code\":\"WEB1\",\"stage_id\":\"S1\","
                              "\"issue_key\":\"ISS-WCR1\",\"kind\":\"cr\","
                              "\"title\":\"CR greenfield\",\"capability_scope\":\"shared\","
                              "\"compat_impact\":\"N/A\"}");
  {
    w57__hreq_st stR = {u16Port, "POST", "/api/issues", stTok.pcData, &stBody};
    W57_CHECK(200 == w57__http_req(&stR, &stResp),
              "HTTP-W57: POST /api/issues kind=cr with compat_impact=N/A returns 200");
  }
  {
    w57__hreq_st stR = {u16Port, "GET", "/api/cases/TC-W1?project_code=WEB1&stage_id=S1",
                        stTok.pcData, NULL};
    W57_CHECK(200 == w57__http_req(&stR, &stResp), "HTTP-W57: GET /api/cases/:tc_key returns 200");
    W57_CHECK(NULL != strstr(stResp.pcData, "\"reviews\":[]"),
              "HTTP-W57: GET /api/cases/:tc_key contains reviews[]");
  }
  {
    w57__hreq_st stR = {u16Port, "GET", "/api/bootstrap?project_code=WEB1&stage_id=S1",
                        stTok.pcData, NULL};
    W57_CHECK(200 == w57__http_req(&stR, &stResp), "HTTP-W57: GET /api/bootstrap returns 200");
    W57_CHECK((NULL != strstr(stResp.pcData, "Renamed Via PATCH")) &&
                  (NULL != strstr(stResp.pcData, "\"cases_total\":1")),
              "HTTP-W57: GET /api/bootstrap includes renamed stage & live stats");
  }

  w57__verify_http_tracker_061(u16Port, stTok.pcData);

  W57_CHECK(0 == w57__srv_stop(&stSrv), "HTTP-W57: serve exited cleanly");

  w57__verify_cli_tracker_061(pcBin, stData.pcData);

  dc_sb_free(&stResp);
  dc_sb_free(&stBody);
  dc_sb_free(&stTok);
  dc_sb_free(&stTokDir);
  dc_sb_free(&stData);
  return;
}

static void check_slub_zero_leaks(void)
{
  size_t uTags = dm_mem_tag_count();
  size_t uIdx = 0u;
  uint64 u64Blocks = 0u;
  uint64 u64Bytes = 0u;

  for (uIdx = 0u; uIdx < uTags; uIdx++)
  {
    dm_mem_tag_stat_st stS;
    memset(&stS, 0, sizeof(stS));
    dm_mem_tag_stat((int)uIdx, &stS);
    if ((stS.u64LiveBlocks > 0u) || (stS.u64LiveBytes > 0u))
    {
      (void)fprintf(stderr, "  [LEAK] tag=%zu blocks=%llu bytes=%llu\n", uIdx,
                    (unsigned long long)stS.u64LiveBlocks, (unsigned long long)stS.u64LiveBytes);
    }
    u64Blocks += stS.u64LiveBlocks;
    u64Bytes += stS.u64LiveBytes;
  }
  W57_CHECK(0u == u64Blocks, "SLUB: u64LiveBlocks == 0 across all tags");
  W57_CHECK(0u == u64Bytes, "SLUB: u64LiveBytes == 0 across all tags");
  W57_CHECK(0u == dm_mem_bad_free_count(), "SLUB: dm_mem_bad_free_count() == 0");
  return;
}

int main(void)
{
  char acBin[512];
  dc_sb_st stTmp;

  dc_mem_init();
  dc_sb_init(&stTmp);
  W57_CHECK(DM_TRUE == w57__make_tmp("dc_w57_test", &stTmp), "created temp w57 test dir");
  if (stTmp.uLen > 0u)
  {
    test_doc_scan_read_reanchor(stTmp.pcData);
    w57__verify_doc_r1_edge_cases(stTmp.pcData);
    test_tc_tracker_bootstrap(stTmp.pcData);
    if ((DM_OK == dc_plat_getenv("DC_TEST_BIN_PATH", acBin, sizeof(acBin))) && ('\0' != acBin[0]))
    {
      test_http_uploads_and_routes(acBin, stTmp.pcData);
    }
    (void)dm_fs_rm_rf(stTmp.pcData);
  }
  dc_sb_free(&stTmp);
  check_slub_zero_leaks();
  (void)printf("test_code_w57: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
