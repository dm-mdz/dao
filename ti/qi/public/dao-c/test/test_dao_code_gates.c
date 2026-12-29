/**
 ******************************************************************************
 * @file    test_dao_code_gates.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-142 4 项机械硬拦截门禁 + 阴阳防误杀豁免全覆盖单测（离线确定性）。
 *
 * 覆盖：
 * - Gate 1a: 活跃施工车厢上限 (<=5 常态, <=9 须有效未撤回 Boss S-*); P0 热修 WIP<=1
 * - Gate 1b: 真实 git worktree list --porcelain (超 K 拦 + prunable 僵尸拦 + 非 Git 豁免)
 * - Gate 1c: 未合入本地集成分支上限 (proj/<name> / *-int 超过 1 条拦)
 * - Gate 2:  满 3 车次 (Boss S-* 放宽至 5 车次，满 5 仍硬拦) 过 S5a 未打 RC 硬拦新特性车次;
 *            同 episode 加车厢不误拦; S5b/S6 收口后自动复位
 * - Gate 3a: 纯 DM 本地回环 HTTP Tracker 服务 (<=1.5s): 404 假单硬拦、200 放行、
 *            S5a 返修缺单/仍 NEW 硬拦、非 NEW 放行、DAO 账本号跳过、离线默认告警/STRICT 拦
 * - Gate 4a: 同 episode S5a 已过未合积压 >=2 拦再开新支
 * - Gate 4b: 合入/发版/清理 finish 硬验 prunable==0 且 worktree<=K; 普通 finish 仅预警
 * - Yin-Yang: 只读/U1/QA/QC 角色全豁免; 非 code-flow 默认全关
 ******************************************************************************
 */

#include "dao_internal.h"
#include "engine/dao_engine_internal.h"

#include <dm/adapter.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

static int g_iPass = 0;
static int g_iFail = 0;

#define CHECK(cond, msg)                                                           \
  do                                                                               \
  {                                                                                \
    if (cond)                                                                      \
    {                                                                              \
      g_iPass++;                                                                   \
    }                                                                              \
    else                                                                           \
    {                                                                              \
      g_iFail++;                                                                   \
      fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));            \
    }                                                                              \
  } while (0)

static void cg__setenv(dm_in const char *pcKey, dm_in const char *pcVal)
{
#ifdef _WIN32
  (void)_putenv_s(pcKey, (NULL != pcVal) ? pcVal : "");
#else
  if ((NULL == pcVal) || ('\0' == pcVal[0]))
  {
    (void)unsetenv(pcKey);
  }
  else
  {
    (void)setenv(pcKey, pcVal, 1);
  }
#endif
}

static void cg__tmp_dir(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
{
  static unsigned s_uSeq = 0u;
  char acBase[256];
  char acBuf[384];

  s_uSeq++;
  dao_sb_init(pstOut);
  if (DM_OK != dao_plat_getenv("TEMP", acBase, sizeof(acBase)))
  {
    if (DM_OK != dao_plat_getenv("TMPDIR", acBase, sizeof(acBase)))
    {
      (void)snprintf(acBase, sizeof(acBase), "/tmp");
    }
  }
  (void)snprintf(acBuf, sizeof(acBuf), "%s/dao142_cg_%s_%lld_%u", acBase, pcTag,
                 (long long)dao_plat_now_ms(), s_uSeq);
  dao_path_norm_slashes(acBuf);
  (void)dm_fs_mkdir_p(acBuf, 0755);
  (void)dao_sb_append(pstOut, acBuf);
  return;
}

static void cg__write_file(dm_in const char *pcRoot, dm_in const char *pcRel,
                           dm_in const char *pcData)
{
  dao_sb_st stFull;
  char *pcSlash = NULL;

  dao_sb_init(&stFull);
  (void)dao_plat_path_join(&stFull, pcRoot, pcRel);
  dao_path_norm_slashes(stFull.pcData);
  pcSlash = strrchr(stFull.pcData, '/');
  if (NULL != pcSlash)
  {
    *pcSlash = '\0';
    (void)dm_fs_mkdir_p(stFull.pcData, 0755);
    *pcSlash = '/';
  }
  {
    FILE *pf = fopen(stFull.pcData, "wb");
    if (NULL != pf)
    {
      (void)fwrite(pcData, 1u, strlen(pcData), pf);
      (void)fclose(pf);
    }
  }
  dao_sb_free(&stFull);
  return;
}

static bool_t cg__git(dm_in const char *pcDir, dm_in const char *const *ppcArgv)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  int iRc = 0;
  bool_t bOk = DM_FALSE;

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stRes, 0, sizeof(stRes));
  stCfg.pcFile = "git";
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcCwd = pcDir;
  stCfg.u32TimeoutMs = 5000u;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  bOk = ((DM_OK == iRc) && (DM_FALSE == stRes.bTimedOut) && (0 == stRes.i64ExitCode)) ? DM_TRUE
                                                                                       : DM_FALSE;
  dao_spawn_res_free(&stRes);
  return bOk;
}

static void cg__init_git_repo(dm_in const char *pcDir)
{
  const char *aInit[] = {"git", "init", "-b", "main", NULL};
  const char *aUser[] = {"git", "config", "user.name", "dao-test", NULL};
  const char *aEmail[] = {"git", "config", "user.email", "dao-test@local", NULL};
  const char *aCrlf[] = {"git", "config", "core.autocrlf", "false", NULL};
  const char *aAdd[] = {"git", "add", "README.md", NULL};
  const char *aCommit[] = {"git", "commit", "--no-verify", "-m", "init", NULL};

  (void)dm_fs_mkdir_p(pcDir, 0755);
  cg__write_file(pcDir, "README.md", "# test repo\n");
  CHECK(DM_TRUE == cg__git(pcDir, aInit), "git init ok");
  CHECK(DM_TRUE == cg__git(pcDir, aUser), "git config user.name ok");
  CHECK(DM_TRUE == cg__git(pcDir, aEmail), "git config user.email ok");
  CHECK(DM_TRUE == cg__git(pcDir, aCrlf), "git config autocrlf ok");
  CHECK(DM_TRUE == cg__git(pcDir, aAdd), "git add ok");
  CHECK(DM_TRUE == cg__git(pcDir, aCommit), "git initial commit ok");
  return;
}

static void cg__seed_dao_root(dm_in const char *pcRoot, dm_in const char *pcFlowGateToml)
{
  dao_sb_st stCfg;

  cg__write_file(pcRoot, "ti/config.toml",
                 "[storage]\ngit_commit = false\n[cards]\npreconditions_min = 2\n");
  cg__write_file(
      pcRoot, "ti/dao/public/dao-ti-01.md",
      "---\nid: dao-ti-01\nlayer: 道\nmode: 固定\ntitle: 体道\nparent: []\nuses: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [测试]\npreconditions:\n  - a\n  - b\n"
      "lifecycle: 在用\nversion: 1\n---\n# dao-ti-01\n## 原则\n1. a\n## 执行清单\n1. a\n2. b\n"
      "3. c\n## AI 做不到的\na\n## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n"
      "## 什么现象说明它可能错了\na\n## 来源与继承\na\n");

  dao_sb_init(&stCfg);
  (void)dao_sb_append(&stCfg, "[storage]\ngit_commit = false\n[cards]\npreconditions_min = 2\n");
  if (NULL != pcFlowGateToml)
  {
    (void)dao_sb_append(&stCfg, pcFlowGateToml);
  }
  cg__write_file(pcRoot, "yong/code-flow/config.toml", stCfg.pcData);
  dao_sb_free(&stCfg);

  cg__write_file(
      pcRoot, "yong/code-flow/dao/public/dao-code-01.md",
      "---\nid: dao-code-01\nlayer: 道\nmode: 固定\ntitle: 研发道\nparent: []\nuses: []\n"
      "use_when: 通用\nnot_when: 无\nproblem_types: [测试]\npreconditions:\n  - a\n  - b\n"
      "lifecycle: 在用\nversion: 1\n---\n# dao-code-01\n## 原则\n1. a\n## 执行清单\n1. a\n2. b\n"
      "3. c\n## AI 做不到的\na\n## 做法\na\n## 做到什么算好\na\n## 为什么成立\na\n"
      "## 什么现象说明它可能错了\na\n## 来源与继承\na\n");
  return;
}

static dao_err_code_et cg__call(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                                dm_in const char *pcTool, dm_in const char *pcArgsJson,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErrOut)
{
  dao_call_req_st stReq;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL != ppstOut)
  {
    *ppstOut = NULL;
  }
  dao_err_clear(&stErr);
  if (NULL != pstErrOut)
  {
    dao_err_clear(pstErrOut);
  }
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = pstActor;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = pcArgsJson;
  dao_sb_init(&stOut);
  eRc = dao_call(&stReq, &stOut, &stErr);
  if (NULL != pstErrOut)
  {
    *pstErrOut = stErr;
  }
  if ((DAO_ERR_OK == eRc) && (NULL != ppstOut))
  {
    (void)dao_json_parse(stOut.pcData, ppstOut, &stErr);
  }
  dao_sb_free(&stOut);
  return eRc;
}

static const char *cg__jstr(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const dao_json_st *pstV = (NULL != pstObj) ? dao_json_obj_get(pstObj, pcKey) : NULL;
  return ((NULL != pstV) && (DAO_JSON_STR == pstV->eType)) ? pstV->u.pcStr : NULL;
}

static void cg__make_actor(dm_out dao_actor_st *pstA, dm_in dao_role_et eRole,
                           dm_in const char *pcName)
{
  const char *pcRole = "\xe5\xb2\x97\xe4\xbd\x8d";
  dao_error_st stErr;

  if (DAO_ROLE_QC == eRole)
  {
    pcRole = "\xe8\xb4\xa8\xe6\xa3\x80";
  }
  else if (DAO_ROLE_DIRECTOR == eRole)
  {
    pcRole = "\xe6\x80\xbb\xe7\x9b\x91";
  }
  else if (DAO_ROLE_USER == eRole)
  {
    pcRole = "\xe7\x94\xa8\xe6\x88\xb7";
  }
  dao_err_clear(&stErr);
  (void)dao_actor_from(pcRole, pcName, NULL, pstA, &stErr);
  return;
}

static void cg__complete_and_pass(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstPost,
                                  dm_in const dao_actor_st *pstQc, dm_in const char *pcTaskId,
                                  dm_in const char *pcDummyOut)
{
  dao_sb_st stA;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stA);
  (void)dao_sb_appendf(&stA, "{\"task\":\"%s\",\"cards\":[\"dao-code-01\"]}", pcTaskId);
  eRc = cg__call(pstCtx, pstPost, "dao_select_chain", stA.pcData, NULL, NULL);
  CHECK(DAO_ERR_OK == eRc, "helper select_chain ok");

  dao_sb_clear(&stA);
  (void)dao_sb_appendf(
      &stA,
      "{\"task\":\"%s\",\"quick\":true,"
      "\"outputs\":[\"%s\"],\"result\":\"done ok\"}",
      pcTaskId, pcDummyOut);
  eRc = cg__call(pstCtx, pstPost, "dao_finish", stA.pcData, NULL, NULL);
  CHECK(DAO_ERR_OK == eRc, "helper finish ok");

  if (NULL != pstQc)
  {
    dao_sb_clear(&stA);
    (void)dao_sb_appendf(
        &stA, "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"note\":\"s5a pass\"}",
        pcTaskId);
    eRc = cg__call(pstCtx, pstQc, "dao_review", stA.pcData, NULL, NULL);
    CHECK(DAO_ERR_OK == eRc, "helper qc review pass ok");
  }
  dao_sb_free(&stA);
  return;
}

/* ==========================================================================
 * 轻量本地回环 Mock Tracker HTTP 服务器（纯 DM v3.5.4 dm_tcp_bind）
 * ========================================================================== */

typedef struct cg__mock_srv
{
  dm_loop_st stLoop;
  dm_tcp_st stListener;
  dm_async_st stStopAsync;
  dm_thread_t tThread;
  dm_mutex_t tMu;
  dm_cond_t tCond;
  uint16 u16Port;
  bool_t bReady;
  bool_t bFailed;
  bool_t bStopReq;
} cg__mock_srv_st;

typedef struct cg__mock_conn
{
  dm_tcp_st stTcp;
  dm_write_st stWr;
  cg__mock_srv_st *pstSrv;
  dao_sb_st stRx;
  char *pcTx;
  bool_t bClosing;
} cg__mock_conn_st;

static void cg__alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug, dm_out dm_buf_st *pstBuf)
{
  (void)pstH;
  (void)uSug;
  pstBuf->base = (char *)dao_mem_alloc(4096u, DAO_MEM_TAG_UTIL);
  pstBuf->len = (NULL != pstBuf->base) ? 4096u : 0u;
}

static void cg__conn_close_cb(dm_io dm_handle_st *pstH)
{
  cg__mock_conn_st *pstC = (cg__mock_conn_st *)dm_handle_get_data(pstH);
  if (NULL != pstC)
  {
    dao_sb_free(&pstC->stRx);
    dao_mem_free(pstC->pcTx);
    dao_mem_free(pstC);
  }
}

static void cg__conn_close(dm_io cg__mock_conn_st *pstC)
{
  if ((NULL == pstC) || (DM_TRUE == pstC->bClosing))
  {
    return;
  }
  pstC->bClosing = DM_TRUE;
  dm_close((dm_handle_st *)&pstC->stTcp, cg__conn_close_cb);
}

static void cg__write_cb(dm_io dm_write_st *pstReq, dm_in int iStatus)
{
  cg__mock_conn_st *pstC = (cg__mock_conn_st *)dm_req_get_data((dm_req_st *)pstReq);
  (void)iStatus;
  cg__conn_close(pstC);
}

static void cg__on_read(dm_io dm_stream_st *pstStr, dm_in ssize_t nRead,
                        dm_in const dm_buf_st *pstBuf)
{
  cg__mock_conn_st *pstC = (cg__mock_conn_st *)dm_handle_get_data((dm_handle_st *)pstStr);

  if (nRead > 0)
  {
    (void)dao_sb_append_n(&pstC->stRx, pstBuf->base, (size_t)nRead);
    if (NULL != strstr(pstC->stRx.pcData, "\r\n\r\n"))
    {
      const char *pcStatus = "404 Not Found";
      const char *pcBody = "{\"ok\":false,\"error\":\"ISSUE_NOT_FOUND\"}";
      char acResp[512];

      if (NULL != strstr(pstC->stRx.pcData, "GET /api/issues/BF-900 "))
      {
        pcStatus = "200 OK";
        pcBody = "{\"ok\":true,\"data\":{\"issue\":{\"key\":\"BF-900\",\"status\":\"IN_PROG\"}}}";
      }
      else if (NULL != strstr(pstC->stRx.pcData, "GET /api/issues/BF-901 "))
      {
        pcStatus = "200 OK";
        pcBody = "{\"ok\":true,\"data\":{\"issue\":{\"key\":\"BF-901\",\"status\":\"NEW\"}}}";
      }
      (void)snprintf(
          acResp, sizeof(acResp),
          "HTTP/1.1 %s\r\nContent-Type: application/json\r\nConnection: close\r\n"
          "Content-Length: %zu\r\n\r\n%s",
          pcStatus, strlen(pcBody), pcBody);
      pstC->pcTx = dao_strdup(acResp);
      if (NULL != pstC->pcTx)
      {
        dm_buf_st stOut = dm_buf_init(pstC->pcTx, (unsigned int)strlen(pstC->pcTx));
        dm_req_set_data((dm_req_st *)&pstC->stWr, pstC);
        (void)dm_read_stop(pstStr);
        if (0 != dm_write(&pstC->stWr, pstStr, &stOut, 1u, cg__write_cb))
        {
          cg__conn_close(pstC);
        }
      }
      else
      {
        cg__conn_close(pstC);
      }
    }
  }
  else if (nRead < 0)
  {
    cg__conn_close(pstC);
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
}

static void cg__on_conn(dm_io dm_stream_st *pstSrvStream, dm_in int iStatus)
{
  cg__mock_srv_st *pstSrv =
      (cg__mock_srv_st *)dm_handle_get_data((dm_handle_st *)pstSrvStream);
  cg__mock_conn_st *pstC = NULL;

  if ((iStatus < 0) || (DM_TRUE == pstSrv->bStopReq))
  {
    return;
  }
  pstC = (cg__mock_conn_st *)dao_mem_calloc(1u, sizeof(*pstC), DAO_MEM_TAG_UTIL);
  pstC->pstSrv = pstSrv;
  dao_sb_init(&pstC->stRx);
  (void)dm_tcp_init(&pstSrv->stLoop, &pstC->stTcp);
  dm_handle_set_data((dm_handle_st *)&pstC->stTcp, pstC);
  if (0 != dm_accept(pstSrvStream, (dm_stream_st *)&pstC->stTcp))
  {
    cg__conn_close(pstC);
    return;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stTcp, cg__alloc_cb, cg__on_read);
}

static void cg__stop_cb(dm_io dm_async_st *pstAsync)
{
  cg__mock_srv_st *pstSrv = (cg__mock_srv_st *)dm_handle_get_data((dm_handle_st *)pstAsync);
  pstSrv->bStopReq = DM_TRUE;
  dm_close((dm_handle_st *)&pstSrv->stListener, NULL);
  dm_close((dm_handle_st *)&pstSrv->stStopAsync, NULL);
}

static void cg__mock_thread(dm_io void *pvArg)
{
  cg__mock_srv_st *pstSrv = (cg__mock_srv_st *)pvArg;
  struct sockaddr_in stAddr;
  struct sockaddr_in stBound;
  int iLen = (int)sizeof(stBound);

  (void)dm_loop_init(&pstSrv->stLoop);
  (void)dm_async_init(&pstSrv->stLoop, &pstSrv->stStopAsync, cg__stop_cb);
  dm_handle_set_data((dm_handle_st *)&pstSrv->stStopAsync, pstSrv);
  (void)dm_tcp_init(&pstSrv->stLoop, &pstSrv->stListener);
  dm_handle_set_data((dm_handle_st *)&pstSrv->stListener, pstSrv);
  (void)dm_ip4_addr("127.0.0.1", 0, &stAddr);
  if ((0 != dm_tcp_bind(&pstSrv->stListener, (const struct sockaddr *)&stAddr, 0u)) ||
      (0 != dm_tcp_getsockname(&pstSrv->stListener, (struct sockaddr *)&stBound, &iLen)) ||
      (0 != dm_listen((dm_stream_st *)&pstSrv->stListener, 32, cg__on_conn)))
  {
    dm_mutex_lock(&pstSrv->tMu);
    pstSrv->bFailed = DM_TRUE;
    dm_cond_broadcast(&pstSrv->tCond);
    dm_mutex_unlock(&pstSrv->tMu);
    dm_close((dm_handle_st *)&pstSrv->stListener, NULL);
    dm_close((dm_handle_st *)&pstSrv->stStopAsync, NULL);
    (void)dm_run(&pstSrv->stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&pstSrv->stLoop);
    return;
  }
  dm_mutex_lock(&pstSrv->tMu);
  pstSrv->u16Port = (uint16)ntohs(stBound.sin_port);
  pstSrv->bReady = DM_TRUE;
  dm_cond_broadcast(&pstSrv->tCond);
  dm_mutex_unlock(&pstSrv->tMu);

  (void)dm_run(&pstSrv->stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&pstSrv->stLoop);
}

static bool_t cg__mock_start(dm_out cg__mock_srv_st *pstSrv)
{
  memset(pstSrv, 0, sizeof(*pstSrv));
  (void)dm_mutex_init(&pstSrv->tMu);
  (void)dm_cond_init(&pstSrv->tCond);
  (void)dm_thread_create(&pstSrv->tThread, cg__mock_thread, pstSrv);
  dm_mutex_lock(&pstSrv->tMu);
  while ((DM_FALSE == pstSrv->bReady) && (DM_FALSE == pstSrv->bFailed))
  {
    dm_cond_wait(&pstSrv->tCond, &pstSrv->tMu);
  }
  dm_mutex_unlock(&pstSrv->tMu);
  return pstSrv->bReady;
}

static void cg__mock_stop(dm_io cg__mock_srv_st *pstSrv)
{
  if (DM_TRUE == pstSrv->bReady)
  {
    (void)dm_async_send(&pstSrv->stStopAsync);
  }
  (void)dm_thread_join(&pstSrv->tThread);
  dm_cond_destroy(&pstSrv->tCond);
  dm_mutex_destroy(&pstSrv->tMu);
}

/* ==========================================================================
 * 测试 1：Gate 1a (活跃车厢 5 / Boss S-* 9 / P0 WIP<=1) + 只读/合流豁免
 * ========================================================================== */

static void test_gate1a_carriage_cap_and_exemptions(void)
{
  dao_sb_st stRoot;
  dao_sb_st stNonGit;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDir;
  dao_actor_st stQc;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acSettled[64];
  int iI = 0;

  cg__tmp_dir("g1a_root", &stRoot);
  cg__tmp_dir("g1a_nongit", &stNonGit);
  cg__seed_dao_root(
      stRoot.pcData,
      "[gate]\nmax_active_carriages = 2\nmax_active_carriages_sprint = 4\n"
      "max_worktrees = 2\nmax_integration_branches = 1\n");
  cg__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·main");
  cg__make_actor(&stQc, DAO_ROLE_QC, "质检·codex");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "G1a open code-flow ctx ok");

  /* Open 2 coding carriages on non-git work_cwd (non-git skips git checks cleanly) */
  for (iI = 1; iI <= 2; iI++)
  {
    dao_actor_st stDev;
    char acName[32];
    dao_sb_st stArgs;
    (void)snprintf(acName, sizeof(acName), "核心·dev%d", iI);
    cg__make_actor(&stDev, DAO_ROLE_POST, acName);
    dao_sb_init(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-1\",\"subtask\":\"car-%d\",\"goal\":\"implement module %d\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        iI, iI, stNonGit.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "G1a open coding carriage within cap ok");
    dao_sb_free(&stArgs);
    dao_actor_free(&stDev);
  }

  /* 3rd coding carriage blocked by [GATE1_ACTIVE_CARRIAGE_CAP] */
  {
    dao_actor_st stDev3;
    dao_sb_st stArgs;
    cg__make_actor(&stDev3, DAO_ROLE_POST, "核心·dev3");
    dao_sb_init(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-1\",\"subtask\":\"car-3\",\"goal\":\"implement module 3\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        stNonGit.pcData);
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev3, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "G1a 3rd coding carriage blocked");
    CHECK(NULL != strstr(stErr.acMessage, "GATE1_ACTIVE_CARRIAGE_CAP"),
          "G1a error reports GATE1_ACTIVE_CARRIAGE_CAP");

    /* Yin-Yang exemption: read-only U1 / QA / closure S5b still ALLOWED at cap */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-1\",\"subtask\":\"audit-1\",\"goal\":\"read-only design audit\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"U1\",\"work_cwd\":\"%s\"}",
        stNonGit.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stQc, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "G1a Yin-Yang U1/QA read-only exempt at cap");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-1\",\"subtask\":\"merge-close\",\"goal\":\"merge passed branches\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
        stNonGit.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev3, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "G1a Yin-Yang S5b closure task exempt at cap");

    /* Yin-Yang exemption: 1st P0 hotfix allowed, 2nd concurrent P0 blocked */
    {
      dao_actor_st stHot1, stHot2;
      cg__make_actor(&stHot1, DAO_ROLE_POST, "核心·hot1");
      cg__make_actor(&stHot2, DAO_ROLE_POST, "核心·hot2");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"episode\":\"P0-1\",\"subtask\":\"hotfix-crash\",\"goal\":\"fix prod outage\","
          "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_class\":\"p0_hotfix\","
          "\"work_cwd\":\"%s\"}",
          stNonGit.pcData);
      CHECK(DAO_ERR_OK == cg__call(pstCtx, &stHot1, "dao_start_task", stArgs.pcData, NULL, &stErr),
            "G1a 1st P0 hotfix allowed (WIP<=1)");
      CHECK(DAO_ERR_GATE ==
                cg__call(pstCtx, &stHot2, "dao_start_task", stArgs.pcData, NULL, &stErr),
            "G1a 2nd concurrent P0 hotfix blocked");
      CHECK(NULL != strstr(stErr.acMessage, "GATE_P0_WIP_EXCEEDED"),
            "G1a error reports GATE_P0_WIP_EXCEEDED");
      dao_actor_free(&stHot1);
      dao_actor_free(&stHot2);
    }

    /* Boss settled S-* with [SPRINT_AUTH=GRANTED] unlocks Mode B sprint cap (2 -> 4) */
    CHECK(DAO_ERR_OK ==
              cg__call(pstCtx, &stDir, "dao_settled",
                       "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                       "\"content\":\"[SPRINT_AUTH=GRANTED] approve sprint mode\","
                       "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\","
                       "\"quote\":\"boss sprint ok\"}",
                       &pstJ, &stErr),
          "G1a record Boss sprint settled ok");
    (void)snprintf(acSettled, sizeof(acSettled), "%s",
                   (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
    dao_json_free(pstJ);
    pstJ = NULL;

    {
      dao_actor_st stDev4;
      cg__make_actor(&stDev4, DAO_ROLE_POST, "核心·dev4");
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"episode\":\"EP-1\",\"subtask\":\"car-4\",\"goal\":\"sprint carriage 4\","
          "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
          "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
          acSettled, stNonGit.pcData);
      CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev4, "dao_start_task", stArgs.pcData, NULL, &stErr),
            "G1a Boss S-* ref unlocks sprint carriage cap");
      dao_actor_free(&stDev4);
    }
    dao_sb_free(&stArgs);
    dao_actor_free(&stDev3);
  }

  dao_ctx_free(pstCtx);
  dao_actor_free(&stDir);
  dao_actor_free(&stQc);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stNonGit.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stNonGit);
}

/* ==========================================================================
 * 测试 2：Gate 1b/1c (真实 git worktree 配额+僵尸 + 未合集成分支上限) & Gate 4b (finish 清理闭环)
 * ========================================================================== */

static void test_gate1bc_and_gate4b_real_git(void)
{
  dao_sb_st stRoot, stRepo, stWt1, stWt2, stOutFile, stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acTaskId[64];

  cg__tmp_dir("g1bc_root", &stRoot);
  cg__tmp_dir("g1bc_repo", &stRepo);
  cg__tmp_dir("g1bc_wt1", &stWt1);
  cg__tmp_dir("g1bc_wt2", &stWt2);
  (void)dm_fs_rm_rf(stWt1.pcData);
  (void)dm_fs_rm_rf(stWt2.pcData);

  cg__init_git_repo(stRepo.pcData);
  cg__seed_dao_root(
      stRoot.pcData,
      "[gate]\nmax_worktrees = 2\nmax_integration_branches = 1\n"
      "verify_worktree_cleanup_on_finish = true\n");
  cg__make_actor(&stDev, DAO_ROLE_POST, "核心·git1");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "G1bc open ctx ok");

  /* Create 2 extra worktrees -> total non_bare=3 > max_worktrees=2 -> BLOCK */
  {
    const char *aW1[] = {"git", "worktree", "add", "-b", "feat/a1", stWt1.pcData, NULL};
    const char *aW2[] = {"git", "worktree", "add", "-b", "feat/a2", stWt2.pcData, NULL};
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aW1), "G1b add wt1 ok");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aW2), "G1b add wt2 ok");
  }
  dao_sb_init(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"EP-GIT\",\"subtask\":\"coding-1\",\"goal\":\"code with too many wt\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G1b blocks when non_bare worktrees (3) > K (2)");
  CHECK(NULL != strstr(stErr.acMessage, "GATE1_WORKTREE_QUOTA"),
        "G1b error reports GATE1_WORKTREE_QUOTA");

  /* Remove wt2 directory without prune -> prunable zombie (1) -> still blocked even with non_bare=2 */
  (void)dm_fs_rm_rf(stWt2.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G1b blocks on prunable zombie worktree");

  /* Open closure task S5b (allowed even with zombie wt!), try to finish BEFORE prune -> Gate 4b BLOCKS */
  dao_sb_init(&stOutFile);
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "out.txt");
  cg__write_file(stRoot.pcData, "out.txt", "ok\n");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"EP-GIT\",\"subtask\":\"merge-clean\",\"goal\":\"merge and clean wt\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
      stRepo.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "G4b closure S5b task allowed to start");
  (void)snprintf(acTaskId, sizeof(acTaskId), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-code-01\"]}", acTaskId);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, NULL, &stErr),
        "G4b select_chain ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"quick\":true,"
      "\"outputs\":[\"%s\"],\"result\":\"merged\",\"work_cwd\":\"%s\"}",
      acTaskId, stOutFile.pcData, stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, NULL, &stErr),
        "G4b blocks closure finish while prunable worktree remains");
  CHECK(NULL != strstr(stErr.acMessage, "GATE4_WORKTREE_CLEANUP_INCOMPLETE"),
        "G4b error reports GATE4_WORKTREE_CLEANUP_INCOMPLETE");

  /* Prune zombie worktree -> non_bare=2 <= 2 & prunable=0 -> closure finish PASSES */
  {
    const char *aPrune[] = {"git", "worktree", "prune", NULL};
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aPrune), "G4b git worktree prune ok");
  }
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, NULL, &stErr),
        "G4b closure finish succeeds after git worktree prune");

  /* Gate 1c: create 2 unmerged integration branches (proj/demo + t3-fe-int) ahead of main -> BLOCK */
  {
    const char *aB1[] = {"git", "checkout", "-b", "proj/demo", NULL};
    const char *aA1[] = {"git", "add", "b1.txt", NULL};
    const char *aC1[] = {"git", "commit", "--no-verify", "-m", "proj commit", NULL};
    const char *aM[] = {"git", "checkout", "main", NULL};
    const char *aB2[] = {"git", "checkout", "-b", "t3-fe-int", NULL};
    const char *aA2[] = {"git", "add", "b2.txt", NULL};
    const char *aC2[] = {"git", "commit", "--no-verify", "-m", "int commit", NULL};
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aB1), "G1c checkout proj/demo ok");
    cg__write_file(stRepo.pcData, "b1.txt", "1\n");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aA1), "G1c add b1 ok");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aC1), "G1c commit b1 ok");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aM), "G1c back to main ok");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aB2), "G1c checkout t3-fe-int ok");
    cg__write_file(stRepo.pcData, "b2.txt", "2\n");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aA2), "G1c add b2 ok");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aC2), "G1c commit b2 ok");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aM), "G1c back to main 2 ok");
  }
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"EP-GIT2\",\"subtask\":\"coding-2\",\"goal\":\"code with 2 int branches\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G1c blocks when 2 unmerged integration branches > cap=1");
  CHECK(NULL != strstr(stErr.acMessage, "GATE1_INTEGRATION_BRANCH_CAP"),
        "G1c error reports GATE1_INTEGRATION_BRANCH_CAP");

  /* Delete extra t3-fe-int branch -> only 1 integration branch -> PASS */
  {
    const char *aDel[] = {"git", "branch", "-D", "t3-fe-int", NULL};
    const char *aRmW1[] = {"git", "worktree", "remove", "--force", stWt1.pcData, NULL};
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aDel), "G1c delete extra int branch ok");
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "G1c passes with single integration branch");
    (void)cg__git(stRepo.pcData, aRmW1);
  }

  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stRepo.pcData);
  (void)dm_fs_rm_rf(stWt1.pcData);
  (void)dm_fs_rm_rf(stWt2.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stRepo);
  dao_sb_free(&stWt1);
  dao_sb_free(&stWt2);
}

/* ==========================================================================
 * 测试 3：Gate 2 (满 3/5 车次 RC 水位闸 + S5b 复位) + Gate 4a (同 episode S5a 积压)
 * ========================================================================== */

static void test_gate2_rc_watergate_and_gate4a_backlog(void)
{
  dao_sb_st stRoot, stNonGit, stOutFile, stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev, stQc, stDir;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acTid[64];
  char acSettled[64];
  int iI = 0;

  cg__tmp_dir("g2_root", &stRoot);
  cg__tmp_dir("g2_nongit", &stNonGit);
  cg__seed_dao_root(
      stRoot.pcData,
      "[gate]\nrc_cut_train_limit = 3\nrc_cut_train_limit_sprint = 5\n"
      "s5a_merge_backlog_limit = 2\n");
  cg__make_actor(&stDev, DAO_ROLE_POST, "核心·train");
  cg__make_actor(&stQc, DAO_ROLE_QC, "质检·qa");
  cg__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·main");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr), "G2 open ctx ok");

  dao_sb_init(&stOutFile);
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "art.txt");
  cg__write_file(stRoot.pcData, "art.txt", "ok\n");
  dao_sb_init(&stArgs);

  /* Complete & S5a-pass 3 distinct train episodes: TR-1, TR-2, TR-3 */
  for (iI = 1; iI <= 3; iI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"TR-%d\",\"subtask\":\"car-a\",\"goal\":\"train %d implementation\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        iI, iI, stNonGit.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "G2 start train task ok");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);
  }

  /* Starting NEW 4th train TR-4 without S5b/S6 RC cut -> BLOCKED [GATE2_RC_CUT_WATERGATE] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"TR-4\",\"subtask\":\"car-a\",\"goal\":\"train 4 blocked\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G2 blocks 4th train when 3 S5a-passed trains unreleased");
  CHECK(NULL != strstr(stErr.acMessage, "GATE2_RC_CUT_WATERGATE"),
        "G2 error reports GATE2_RC_CUT_WATERGATE");

  /* Adding carriage B to existing episode TR-3 still ALLOWED (1 unmerged < backlog limit 2) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"TR-3\",\"subtask\":\"car-b\",\"goal\":\"train 3 second carriage\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "G2 allows carriage B on existing TR-3");
  (void)snprintf(acTid, sizeof(acTid), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;
  cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);

  /* Now TR-3 has 2 unmerged S5a-passed carriages -> Gate 4a BLOCKS carriage C on TR-3 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"TR-3\",\"subtask\":\"car-c\",\"goal\":\"train 3 third carriage\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G4a blocks 3rd carriage on TR-3 with 2 unmerged S5a-passed carriages");
  CHECK(NULL != strstr(stErr.acMessage, "GATE4_S5A_MERGE_BACKLOG"),
        "G4a error reports GATE4_S5A_MERGE_BACKLOG");

  /* Boss settled S-* with [SPRINT_AUTH=GRANTED] relaxes Gate 2 cap from 3 -> 5 */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"[SPRINT_AUTH=GRANTED] boss 5-train sprint\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\","
                     "\"quote\":\"allow 5 trains\"}",
                     &pstJ, &stErr),
        "G2 record Boss 5-train settled ok");
  (void)snprintf(acSettled, sizeof(acSettled), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  for (iI = 4; iI <= 5; iI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"TR-%d\",\"subtask\":\"car-a\",\"goal\":\"train %d under 5-cap\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        iI, iI, acSettled, stNonGit.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "G2 Boss S-* unlocks train 4/5");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);
  }

  /* Train 6 STILL blocked even with Boss S-* ref (5-train ceiling enforced) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"TR-6\",\"subtask\":\"car-a\",\"goal\":\"train 6 over 5-cap\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acSettled, stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G2 still blocks 6th train at 5-train sprint ceiling");

  /* Execute S5b RC cut -> resets counter -> TR-6 NOW ALLOWED */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"RC-1\",\"subtask\":\"cut-rc\",\"goal\":\"package rc.1 release\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "G2 S5b RC cut task starts cleanly");
  (void)snprintf(acTid, sizeof(acTid), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;
  cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"TR-6\",\"subtask\":\"car-a\",\"goal\":\"train 6 after RC cut\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G2 TR-6 allowed after S5b RC cut resets counter");

  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stNonGit.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stNonGit);
}

/* ==========================================================================
 * 测试 4：Gate 3a 实时 Tracker HTTP 校验（404 假单 / 200 / S5a 返修 NEW 拦截 / 离线告警）
 * ========================================================================== */

static void test_gate3a_live_tracker_http(void)
{
  cg__mock_srv_st stSrv;
  dao_sb_st stRoot, stNonGit, stOutFile, stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev, stQc;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acUrl[64];
  char acOrigTask[64];

  CHECK(DM_TRUE == cg__mock_start(&stSrv), "G3a start local loopback mock tracker ok");
  (void)snprintf(acUrl, sizeof(acUrl), "http://127.0.0.1:%u", (unsigned)stSrv.u16Port);

  cg__tmp_dir("g3a_root", &stRoot);
  cg__tmp_dir("g3a_nongit", &stNonGit);
  cg__seed_dao_root(stRoot.pcData,
                    "[gate]\ntracker_check_on_start = true\ntracker_timeout_ms = 1500\n");
  cg__make_actor(&stDev, DAO_ROLE_POST, "核心·trk");
  cg__make_actor(&stQc, DAO_ROLE_QC, "质检·trk");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "G3a open ctx ok");

  dao_sb_init(&stOutFile);
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "t3.txt");
  cg__write_file(stRoot.pcData, "t3.txt", "ok\n");
  dao_sb_init(&stArgs);

  cg__setenv("TRACKER_HUB_URL", acUrl);
  cg__setenv("DAO_STRICT_TRACKER", "");

  /* 1) Phantom 404 key BF-851 blocked BEFORE line 1 of code */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"BF-851\",\"subtask\":\"feat\",\"goal\":\"phantom ticket coding\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G3a blocks 404 phantom key BF-851");
  CHECK(NULL != strstr(stErr.acMessage, "GATE3_TRACKER_ISSUE_NOT_FOUND"),
        "G3a error reports GATE3_TRACKER_ISSUE_NOT_FOUND");

  /* 2) Valid 200 IN_PROG key BF-900 passes */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"BF-900\",\"subtask\":\"feat\",\"goal\":\"real ticket coding\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "G3a passes real 200 key BF-900");
  (void)snprintf(acOrigTask, sizeof(acOrigTask), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* Finish BF-900 and fail it in QA review so it becomes an S5a failed task */
  cg__complete_and_pass(pstCtx, &stDev, NULL, acOrigTask, stOutFile.pcData);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"note\":\"s5a bug found\"}",
      acOrigTask);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stQc, "dao_review", stArgs.pcData, NULL, &stErr),
        "G3a record failing QA review ok");

  /* 3) S5a failed rework with non-tracker episode -> BLOCKED [GATE3_REWORK_MISSING_TRACKER_KEY] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"misc-untracked\",\"subtask\":\"fix\",\"goal\":\"rework without ticket\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"rework_of\":\"%s\",\"work_cwd\":\"%s\"}",
      acOrigTask, stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G3a blocks S5a rework missing valid tracker key");
  CHECK(NULL != strstr(stErr.acMessage, "GATE3_REWORK_MISSING_TRACKER_KEY"),
        "G3a error reports GATE3_REWORK_MISSING_TRACKER_KEY");

  /* 4) S5a failed rework on BF-901 whose status is still NEW -> BLOCKED [GATE3_TRACKER_STATUS_STILL_NEW] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"BF-901\",\"subtask\":\"fix\",\"goal\":\"rework still NEW\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"rework_of\":\"%s\",\"work_cwd\":\"%s\"}",
      acOrigTask, stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G3a blocks S5a rework when ticket status is still NEW");
  CHECK(NULL != strstr(stErr.acMessage, "GATE3_TRACKER_STATUS_STILL_NEW"),
        "G3a error reports GATE3_TRACKER_STATUS_STILL_NEW");

  /* 5) S5a failed rework on BF-900 (status=IN_PROG) -> PASSES */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"BF-900\",\"subtask\":\"fix\",\"goal\":\"rework triaged ticket\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"rework_of\":\"%s\",\"work_cwd\":\"%s\"}",
      acOrigTask, stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "G3a allows S5a rework when ticket moved out of NEW");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 6) Offline unreachable tracker: default allows w/ notice; DAO_STRICT_TRACKER=1 blocks */
  cg__mock_stop(&stSrv);
  {
    dao_actor_st stDevOff;
    cg__make_actor(&stDevOff, DAO_ROLE_POST, "核心·off");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"BF-900\",\"subtask\":\"off\",\"goal\":\"offline coding work\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        stNonGit.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDevOff, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "G3a offline tracker allowed by default with notice");
    if (NULL != pstJ)
    {
      const dao_json_st *pstN = dao_json_obj_get(pstJ, "notices");
      CHECK((NULL != pstN) && (DAO_JSON_ARR == pstN->eType) && (pstN->u.stArr.uLen >= 1u),
            "G3a offline notice attached to start-task output");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    cg__setenv("DAO_STRICT_TRACKER", "1");
    {
      dao_actor_st stDevOff2;
      cg__make_actor(&stDevOff2, DAO_ROLE_POST, "核心·off2");
      CHECK(DAO_ERR_GATE ==
                cg__call(pstCtx, &stDevOff2, "dao_start_task", stArgs.pcData, NULL, &stErr),
            "G3a DAO_STRICT_TRACKER=1 blocks unreachable tracker");
      CHECK(NULL != strstr(stErr.acMessage, "GATE3_TRACKER_UNREACHABLE"),
            "G3a error reports GATE3_TRACKER_UNREACHABLE");
      dao_actor_free(&stDevOff2);
    }
    dao_actor_free(&stDevOff);
  }

  cg__setenv("TRACKER_HUB_URL", "");
  cg__setenv("DAO_STRICT_TRACKER", "");
  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  dao_actor_free(&stQc);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stNonGit.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stNonGit);
}

/* ==========================================================================
 * 测试 5：Gate 1b/4b 节拍耦合 5|7 工作区硬上限（1 主仓 + 3|5 车次 + 1 复用 QC）
 * ========================================================================== */

static void test_gate1b_cadence_coupled_5_7_cap(void)
{
  dao_sb_st stRoot, stRepo, stOutFile, stArgs;
  dao_sb_st astWts[7];
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev, stDev2, stDir;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acSettled[64];
  char acTaskId[64];
  int iI = 0;

  cg__tmp_dir("g57_root", &stRoot);
  cg__tmp_dir("g57_repo", &stRepo);
  cg__init_git_repo(stRepo.pcData);
  cg__seed_dao_root(
      stRoot.pcData,
      "[gate]\nmax_worktrees = 5\nmax_worktrees_sprint = 7\n"
      "rc_cut_train_limit = 3\nrc_cut_train_limit_sprint = 5\n"
      "verify_worktree_cleanup_on_finish = true\n");
  cg__make_actor(&stDev, DAO_ROLE_POST, "核心·c57a");
  cg__make_actor(&stDev2, DAO_ROLE_POST, "核心·c57b");
  cg__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·main");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "G57 open ctx ok");

  dao_sb_init(&stOutFile);
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "c57.txt");
  cg__write_file(stRoot.pcData, "c57.txt", "ok\n");
  dao_sb_init(&stArgs);

  /* Record valid Boss S-* settled ref with [SPRINT_AUTH=GRANTED] authorizing 5-train long run */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"[SPRINT_AUTH=GRANTED] approve boss 5-train long run\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\","
                     "\"quote\":\"allow 5 trains cap 7 worktrees\"}",
                     &pstJ, &stErr),
        "G57 record Boss S-* settled ok");
  (void)snprintf(acSettled, sizeof(acSettled), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* Add 5 extra worktrees -> total non_bare = 6 (1 main + 5) */
  for (iI = 0; iI < 7; iI++)
  {
    char acTag[16];
    (void)snprintf(acTag, sizeof(acTag), "g57_w%d", iI);
    cg__tmp_dir(acTag, &astWts[iI]);
    (void)dm_fs_rm_rf(astWts[iI].pcData);
  }
  for (iI = 0; iI < 5; iI++)
  {
    char acBr[32];
    const char *aAdd[7];
    (void)snprintf(acBr, sizeof(acBr), "train/t%d", iI + 1);
    aAdd[0] = "git";
    aAdd[1] = "worktree";
    aAdd[2] = "add";
    aAdd[3] = "-b";
    aAdd[4] = acBr;
    aAdd[5] = astWts[iI].pcData;
    aAdd[6] = NULL;
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aAdd), "G57 add worktree 1..5 ok");
  }

  /* non_bare=6 > normal cap=5 -> BLOCKED without Boss S-* */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"C57-1\",\"subtask\":\"train-run\",\"goal\":\"exceed normal 5 cap\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G57 blocks non_bare=6 under normal cap=5");
  CHECK(NULL != strstr(stErr.acMessage, "GATE1_WORKTREE_QUOTA"),
        "G57 normal cap=5 error reports GATE1_WORKTREE_QUOTA");

  /* non_bare=6 <= sprint cap=7 WITH valid Boss S-* -> ALLOWED */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"C57-2\",\"subtask\":\"train-run\",\"goal\":\"long run under cap 7\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acSettled, stRepo.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G57 Boss S-* unlocks cap=7 so non_bare=6 passes");

  /* Gate 4b closure finish at non_bare=6 honors Boss S-* (cap=7) and passes */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"C57-3\",\"subtask\":\"rc-cut\",\"goal\":\"cut rc at 6 wt\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acSettled, stRepo.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev2, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "G57 start S5b closure task with Boss S-* ok");
  (void)snprintf(acTaskId, sizeof(acTaskId), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-code-01\"]}", acTaskId);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev2, "dao_select_chain", stArgs.pcData, NULL, &stErr),
        "G57 select_chain ok");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"result\":\"rc ok\","
      "\"work_cwd\":\"%s\"}",
      acTaskId, stOutFile.pcData, stRepo.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev2, "dao_finish", stArgs.pcData, NULL, &stErr),
        "G57 Gate 4b closure finish inherits task Boss S-* cap=7 and passes at non_bare=6");

  /* Add 2 more worktrees -> non_bare=8 > sprint cap=7 -> STILL BLOCKED even with Boss S-* */
  for (iI = 5; iI < 7; iI++)
  {
    char acBr[32];
    const char *aAdd[7];
    (void)snprintf(acBr, sizeof(acBr), "train/t%d", iI + 1);
    aAdd[0] = "git";
    aAdd[1] = "worktree";
    aAdd[2] = "add";
    aAdd[3] = "-b";
    aAdd[4] = acBr;
    aAdd[5] = astWts[iI].pcData;
    aAdd[6] = NULL;
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aAdd), "G57 add worktree 6..7 ok");
  }
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"C57-4\",\"subtask\":\"train-run\",\"goal\":\"exceed cap 7\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acSettled, stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev2, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "G57 still blocks non_bare=8 even with Boss S-* cap=7");

  /* Cleanup temp worktrees */
  for (iI = 0; iI < 7; iI++)
  {
    const char *aRm[] = {"git", "worktree", "remove", "--force", astWts[iI].pcData, NULL};
    (void)cg__git(stRepo.pcData, aRm);
    (void)dm_fs_rm_rf(astWts[iI].pcData);
    dao_sb_free(&astWts[iI]);
  }
  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  dao_actor_free(&stDev2);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stRepo.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stRepo);
}

/* ==========================================================================
 * 测试 6：R2 回归 (B-2 S2/S3 QA 不误计; B-3 unborn git init 零崩溃; B-4 显式 S4 优先于 subtask)
 * ========================================================================== */

static void test_r2_b2_b3_b4_regressions(void)
{
  dao_sb_st stRoot, stUnborn, stOutFile, stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev, stDev2, stQc;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acTid[64];
  int iI = 0;

  cg__tmp_dir("r2_root", &stRoot);
  cg__tmp_dir("r2_unborn", &stUnborn);
  cg__seed_dao_root(
      stRoot.pcData,
      "[gate]\nmax_active_carriages = 2\nmax_worktrees = 5\nmax_integration_branches = 1\n"
      "rc_cut_train_limit = 3\ns5a_merge_backlog_limit = 2\n"
      "verify_worktree_cleanup_on_finish = true\n");
  cg__make_actor(&stDev, DAO_ROLE_POST, "核心·r2a");
  cg__make_actor(&stDev2, DAO_ROLE_POST, "核心·r2b");
  cg__make_actor(&stQc, DAO_ROLE_QC, "质检·r2qa");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "R2 open ctx ok");

  dao_sb_init(&stOutFile);
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "r2.txt");
  cg__write_file(stRoot.pcData, "r2.txt", "ok\n");
  dao_sb_init(&stArgs);

  /* B-3: Fresh git init with unborn HEAD (0 commits, empty git for-each-ref stdout) -> NO SEGFAULT */
  {
    const char *aInit[] = {"git", "init", "-b", "main", NULL};
    CHECK(DM_TRUE == cg__git(stUnborn.pcData, aInit), "R2-B3 unborn git init ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-UNBORN\",\"subtask\":\"first-code\",\"goal\":\"code in unborn repo\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        stUnborn.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "R2-B3 S4 start-task in unborn git repo passes with zero NULL deref");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev, NULL, acTid, stOutFile.pcData);
  }

  /* B-2a: Pass QA reviews on S2 (design) + S3 (testcases) for EP-PRE -> S4 on EP-PRE MUST PASS (not Gate 4a) */
  {
    static const char *const apcPreStages[2] = {"S2", "S3"};
    for (iI = 0; iI < 2; iI++)
    {
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"episode\":\"EP-PRE\",\"subtask\":\"pre-%d\",\"goal\":\"pre-coding %s doc\","
          "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"%s\",\"work_cwd\":\"%s\"}",
          iI, apcPreStages[iI], apcPreStages[iI], stUnborn.pcData);
      CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
            "R2-B2a start S2/S3 task ok");
      (void)snprintf(acTid, sizeof(acTid), "%s",
                     (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
      dao_json_free(pstJ);
      pstJ = NULL;
      cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);
    }
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-PRE\",\"subtask\":\"impl-1\",\"goal\":\"first S4 after S2+S3 QA\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        stUnborn.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "R2-B2a S4 start-task on EP-PRE NOT deadlocked by S2+S3 QA passes");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev, NULL, acTid, stOutFile.pcData);
  }

  /* B-2b: Pass S2 QA on 3 distinct episodes -> MUST NOT trip Gate 2 RC watergate on 4th episode */
  for (iI = 1; iI <= 3; iI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-DES-%d\",\"subtask\":\"design\",\"goal\":\"design only %d\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"work_cwd\":\"%s\"}",
        iI, iI, stUnborn.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "R2-B2b start S2-only episode ok");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);
  }
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"EP-DES-4\",\"subtask\":\"impl\",\"goal\":\"coding after 3 S2 designs\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stUnborn.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "R2-B2b 3 S2-only QA episodes do NOT trip Gate 2");
  (void)snprintf(acTid, sizeof(acTid), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;
  cg__complete_and_pass(pstCtx, &stDev, NULL, acTid, stOutFile.pcData);

  /* B-4: Explicit stage="S4" authoritative over subtask="fix-docs-rc-cleanup" */
  /* Fill 2 active coding carriages (cap=2) */
  for (iI = 1; iI <= 2; iI++)
  {
    dao_actor_st stD;
    char acNm[32];
    (void)snprintf(acNm, sizeof(acNm), "核心·b4_%d", iI);
    cg__make_actor(&stD, DAO_ROLE_POST, acNm);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"EP-B4\",\"subtask\":\"mod-%d\",\"goal\":\"occupy cap slot %d\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        iI, iI, stUnborn.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stD, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "R2-B4 occupy carriage cap ok");
    dao_actor_free(&stD);
  }
  /* Attempt bypass via stage="S4", subtask="fix-docs-rc-cleanup" -> MUST STILL BE BLOCKED by Gate 1a */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"EP-B4\",\"subtask\":\"fix-docs-rc-cleanup\",\"goal\":\"s4 w/ keyword sub\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stUnborn.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev2, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "R2-B4 explicit stage=S4 NOT bypassed by subtask keywords docs/rc/cleanup");
  CHECK(NULL != strstr(stErr.acMessage, "GATE1_ACTIVE_CARRIAGE_CAP"),
        "R2-B4 error reports GATE1_ACTIVE_CARRIAGE_CAP");

  /* B-4b: Explicit stage="S4", subtask="rc-parser-cleanup" NOT treated as RC cut or Gate 4b closure */
  {
    dao_sb_st stRoot2, stOut2;
    dao_ctx_st *pstCtx2 = NULL;
    cg__tmp_dir("r2_b4b_root", &stRoot2);
    cg__seed_dao_root(stRoot2.pcData, "[gate]\nrc_cut_train_limit = 3\n");
    CHECK(DAO_ERR_OK == dao_ctx_open(stRoot2.pcData, "code-flow", &pstCtx2, &stErr),
          "R2-B4b open ctx ok");
    dao_sb_init(&stOut2);
    (void)dao_plat_path_join(&stOut2, stRoot2.pcData, "b4b.txt");
    cg__write_file(stRoot2.pcData, "b4b.txt", "ok\n");
    for (iI = 1; iI <= 3; iI++)
    {
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"episode\":\"B4T-%d\",\"subtask\":\"rc-parser-%d\",\"goal\":\"s4 rc parser\","
          "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
          iI, iI, stUnborn.pcData);
      CHECK(DAO_ERR_OK == cg__call(pstCtx2, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
            "R2-B4b start S4 rc-parser train ok");
      (void)snprintf(acTid, sizeof(acTid), "%s",
                     (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
      dao_json_free(pstJ);
      pstJ = NULL;
      cg__complete_and_pass(pstCtx2, &stDev, &stQc, acTid, stOut2.pcData);
    }
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"B4T-4\",\"subtask\":\"feat\",\"goal\":\"4th train must still block\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        stUnborn.pcData);
    CHECK(DAO_ERR_GATE == cg__call(pstCtx2, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "R2-B4b S4 subtask=rc-parser did NOT silently reset Gate 2 RC watergate");
    CHECK(NULL != strstr(stErr.acMessage, "GATE2_RC_CUT_WATERGATE"),
          "R2-B4b error reports GATE2_RC_CUT_WATERGATE");
    dao_sb_free(&stOut2);
    dao_ctx_free(pstCtx2);
    (void)dm_fs_rm_rf(stRoot2.pcData);
    dao_sb_free(&stRoot2);
  }

  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  dao_actor_free(&stDev2);
  dao_actor_free(&stQc);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stUnborn.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stUnborn);
}

/* ==========================================================================
 * 测试 7：P1[2] Gate 2 RC 复位须正向终审通过（0评审待审/未达成/拒绝/PASS后拒绝均不复位）
 * ========================================================================== */

static void test_p1_2_gate2_positive_terminal_pass_review(void)
{
  dao_sb_st stRoot, stNonGit, stOutFile, stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev, stQc;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acTid[64];
  int iI = 0;

  cg__tmp_dir("p12_root", &stRoot);
  cg__tmp_dir("p12_nongit", &stNonGit);
  cg__seed_dao_root(stRoot.pcData, "[gate]\nrc_cut_train_limit = 3\n");
  cg__make_actor(&stDev, DAO_ROLE_POST, "核心·p12");
  cg__make_actor(&stQc, DAO_ROLE_QC, "质检·p12qa");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "P1[2] open ctx ok");

  dao_sb_init(&stOutFile);
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "p12.txt");
  cg__write_file(stRoot.pcData, "p12.txt", "ok\n");
  dao_sb_init(&stArgs);

  /* Complete & S5a-pass 3 distinct trains so Gate 2 is tripped */
  for (iI = 1; iI <= 3; iI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"P12T-%d\",\"subtask\":\"car-a\",\"goal\":\"p12 train %d\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        iI, iI, stNonGit.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "P1[2] start train ok");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);
  }

  /* Case 1: S5b RC-cut finished with 0 reviews (pending) -> MUST NOT reset Gate 2 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"RC-PEND\",\"subtask\":\"cut-rc\",\"goal\":\"rc cut pending review\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "P1[2] start pending S5b ok");
  (void)snprintf(acTid, sizeof(acTid), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;
  cg__complete_and_pass(pstCtx, &stDev, NULL, acTid, stOutFile.pcData);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P12T-4\",\"subtask\":\"car-a\",\"goal\":\"blocked after 0-review RC\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[2] 0-review pending S5b does NOT reset Gate 2");
  CHECK(NULL != strstr(stErr.acMessage, "GATE2_RC_CUT_WATERGATE"),
        "P1[2] pending RC error reports GATE2_RC_CUT_WATERGATE");

  /* Case 2: S5b RC-cut finished with achieved=没达到 + PASS -> MUST NOT reset Gate 2 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"RC-UNACH\",\"subtask\":\"cut-rc\",\"goal\":\"rc cut unachieved\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "P1[2] start unachieved S5b ok");
  (void)snprintf(acTid, sizeof(acTid), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-code-01\"]}", acTid);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, NULL, &stErr),
        "P1[2] unachieved select_chain ok");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"achieved\":\"\xe9\x83\xa8\xe5\x88\x86\",\"effect\":4,"
      "\"checklist\":{\"dao-code-01\":[1,2,3]},\"outputs\":[\"%s\"],\"result\":\"partial rc\"}",
      acTid, stOutFile.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, NULL, &stErr),
        "P1[2] unachieved finish ok");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"note\":\"pass unachieved\"}",
      acTid);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stQc, "dao_review", stArgs.pcData, NULL, &stErr),
        "P1[2] review unachieved ok");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P12T-4\",\"subtask\":\"car-a\",\"goal\":\"blocked after unachieved RC\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[2] unachieved S5b does NOT reset Gate 2");

  /* Case 3: S5b RC-cut rejected by QA -> MUST NOT reset Gate 2 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"RC-REJ\",\"subtask\":\"cut-rc\",\"goal\":\"rc cut rejected\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "P1[2] start rejected S5b ok");
  (void)snprintf(acTid, sizeof(acTid), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;
  cg__complete_and_pass(pstCtx, &stDev, NULL, acTid, stOutFile.pcData);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"note\":\"rc rejected\"}",
      acTid);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stQc, "dao_review", stArgs.pcData, NULL, &stErr),
        "P1[2] record rejected review ok");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P12T-4\",\"subtask\":\"car-a\",\"goal\":\"blocked after rejected RC\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[2] rejected S5b does NOT reset Gate 2");

  /* Case 4: S5b RC-cut PASS then rejected -> MUST NOT reset Gate 2 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"RC-FLIP\",\"subtask\":\"cut-rc\",\"goal\":\"rc pass then rejected\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "P1[2] start pass-then-rejected S5b ok");
  (void)snprintf(acTid, sizeof(acTid), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;
  cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"note\":\"late regression\"}",
      acTid);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stQc, "dao_review", stArgs.pcData, NULL, &stErr),
        "P1[2] record subsequent rejection ok");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P12T-4\",\"subtask\":\"car-a\",\"goal\":\"blocked after pass-then-rej\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[2] PASS-then-rejected S5b does NOT reset Gate 2");

  /* Case 5: S5b RC-cut achieved=达到 + positive terminal PASS (0 failed reviews) -> RESETS Gate 2 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"RC-PASS\",\"subtask\":\"cut-rc\",\"goal\":\"rc terminal pass\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "P1[2] start positive PASS S5b ok");
  (void)snprintf(acTid, sizeof(acTid), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;
  cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P12T-4\",\"subtask\":\"car-a\",\"goal\":\"allowed after terminal PASS\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[2] positive terminal PASS S5b resets Gate 2 and allows P12T-4");

  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  dao_actor_free(&stQc);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stNonGit.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stNonGit);
}

/* ==========================================================================
 * 测试 8：P1[3] 既定事项范围/语义校验 + DAO_MAX_WORKTREES / git config 5|7 上限夹紧
 * ========================================================================== */

static void test_p1_3_scoped_sprint_auth_and_worktree_clamping(void)
{
  dao_sb_st stRoot, stRepo, stOutFile, stArgs;
  dao_sb_st astWts[7];
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev, stQc, stDir;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acUnrelatedS[64];
  char acWrongEpS[64];
  char acScopedS[64];
  char acTid[64];
  int iI = 0;

  cg__tmp_dir("p13_root", &stRoot);
  cg__tmp_dir("p13_repo", &stRepo);
  cg__init_git_repo(stRepo.pcData);
  cg__seed_dao_root(
      stRoot.pcData,
      "[gate]\nmax_active_carriages = 2\nmax_active_carriages_sprint = 4\n"
      "max_worktrees = 5\nmax_worktrees_sprint = 7\n"
      "rc_cut_train_limit = 3\nrc_cut_train_limit_sprint = 5\n"
      "verify_worktree_cleanup_on_finish = true\n");
  cg__make_actor(&stDev, DAO_ROLE_POST, "核心·p13");
  cg__make_actor(&stQc, DAO_ROLE_QC, "质检·p13qa");
  cg__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·p13dir");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "P1[3] open ctx ok");

  dao_sb_init(&stOutFile);
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "p13.txt");
  cg__write_file(stRoot.pcData, "p13.txt", "ok\n");
  dao_sb_init(&stArgs);

  /* Record (1) active global UNRELATED S-*, (2) wrong-episode sprint S-*, (3) valid scoped sprint S-* */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"use two-space indentation in C files\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\","
                     "\"quote\":\"keep formatting consistent\"}",
                     &pstJ, &stErr),
        "P1[3] record unrelated global S-* ok");
  (void)snprintf(acUnrelatedS, sizeof(acUnrelatedS), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"[SPRINT_AUTH=GRANTED] approve 5-train sprint and 7-worktree cap\","
                     "\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"OTHER-EP\","
                     "\"quote\":\"allow 7 worktrees for OTHER-EP only\"}",
                     &pstJ, &stErr),
        "P1[3] record wrong-episode S-* ok");
  (void)snprintf(acWrongEpS, sizeof(acWrongEpS), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"[SPRINT_AUTH=GRANTED] boss approved 5-train long-run sprint (7-worktree / 9-carriage)\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\","
                     "\"quote\":\"\xe6\x98\x8e\xe6\x89\xb9\xe8\xb6\x85\xe9\x95\xbf\xe4\xbb\xbb\xe5\x8a\xa1 5\xe8\xbd\xa6\xe6\xac\xa1\"}",
                     &pstJ, &stErr),
        "P1[3] record scoped global sprint S-* ok");
  (void)snprintf(acScopedS, sizeof(acScopedS), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* Prepare 7 temp worktree paths */
  for (iI = 0; iI < 7; iI++)
  {
    char acTag[16];
    (void)snprintf(acTag, sizeof(acTag), "p13_w%d", iI);
    cg__tmp_dir(acTag, &astWts[iI]);
    (void)dm_fs_rm_rf(astWts[iI].pcData);
  }

  /* Add 3 worktrees -> non_bare=4 <= 5 */
  for (iI = 0; iI < 3; iI++)
  {
    char acBr[32];
    const char *aAdd[7];
    (void)snprintf(acBr, sizeof(acBr), "p13/t%d", iI + 1);
    aAdd[0] = "git";
    aAdd[1] = "worktree";
    aAdd[2] = "add";
    aAdd[3] = "-b";
    aAdd[4] = acBr;
    aAdd[5] = astWts[iI].pcData;
    aAdd[6] = NULL;
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aAdd), "P1[3] add worktree 1..3 ok");
  }

  /* Tightening <= ceiling: DAO_MAX_WORKTREES=3 & git config=3 block at non_bare=4 */
  cg__setenv("DAO_MAX_WORKTREES", "3");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P13-T\",\"subtask\":\"tight-env\",\"goal\":\"env tighten=3\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] DAO_MAX_WORKTREES=3 tightens cap below 5 and blocks non_bare=4");
  /* Even with scoped sprint S-*, tightening=3 still tightens below 7 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P13-T\",\"subtask\":\"tight-sprint\",\"goal\":\"env tighten=3 sprint\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acScopedS, stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] DAO_MAX_WORKTREES=3 tightens cap below 7 even with scoped S-*");
  cg__setenv("DAO_MAX_WORKTREES", "");

  {
    const char *aCfg3[] = {"git", "config", "dao.maxWorktrees", "3", NULL};
    const char *aUnset[] = {"git", "config", "--unset", "dao.maxWorktrees", NULL};
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aCfg3), "P1[3] git config dao.maxWorktrees=3 ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"P13-T\",\"subtask\":\"tight-cfg\",\"goal\":\"cfg tighten=3\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        stRepo.pcData);
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "P1[3] git config dao.maxWorktrees=3 tightens cap and blocks non_bare=4");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aUnset), "P1[3] unset dao.maxWorktrees ok");
  }

  /* Add 2 more worktrees -> non_bare=6 (> 5 normal, <= 7 sprint) */
  for (iI = 3; iI < 5; iI++)
  {
    char acBr[32];
    const char *aAdd[7];
    (void)snprintf(acBr, sizeof(acBr), "p13/t%d", iI + 1);
    aAdd[0] = "git";
    aAdd[1] = "worktree";
    aAdd[2] = "add";
    aAdd[3] = "-b";
    aAdd[4] = acBr;
    aAdd[5] = astWts[iI].pcData;
    aAdd[6] = NULL;
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aAdd), "P1[3] add worktree 4..5 ok");
  }

  /* Unrelated active S-* MUST NOT unlock cap 5 -> 7 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P13-UNREL\",\"subtask\":\"run\",\"goal\":\"unrelated S-* rejected\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acUnrelatedS, stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] unrelated active S-* rejected for worktree cap=7");

  /* Wrong-episode scoped sprint S-* MUST NOT unlock cap 5 -> 7 for P13-UNREL */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P13-UNREL\",\"subtask\":\"run\",\"goal\":\"wrong-ep S-* rejected\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acWrongEpS, stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] wrong-episode sprint S-* rejected for P13-UNREL");

  /* Clamping WITHOUT scoped S-*: env=99, env=1024, git config=99, git config=1024 all clamp to 5 */
  cg__setenv("DAO_MAX_WORKTREES", "99");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P13-CL\",\"subtask\":\"env99\",\"goal\":\"env 99 clamped to 5\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] DAO_MAX_WORKTREES=99 clamped to normal cap=5 (blocks non_bare=6)");

  cg__setenv("DAO_MAX_WORKTREES", "1024");
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] DAO_MAX_WORKTREES=1024 clamped to normal cap=5 (blocks non_bare=6)");
  cg__setenv("DAO_MAX_WORKTREES", "");

  {
    const char *aCfg99[] = {"git", "config", "dao.maxWorktrees", "99", NULL};
    const char *aCfg1024[] = {"git", "config", "dao.maxWorktrees", "1024", NULL};
    const char *aUnset[] = {"git", "config", "--unset", "dao.maxWorktrees", NULL};
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aCfg99), "P1[3] set dao.maxWorktrees=99 ok");
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "P1[3] git config dao.maxWorktrees=99 clamped to normal cap=5");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aCfg1024), "P1[3] set dao.maxWorktrees=1024 ok");
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "P1[3] git config dao.maxWorktrees=1024 clamped to normal cap=5");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aUnset), "P1[3] unset dao.maxWorktrees ok");
  }

  /* Add 2 more worktrees -> non_bare=8 (> 7 sprint ceiling) */
  for (iI = 5; iI < 7; iI++)
  {
    char acBr[32];
    const char *aAdd[7];
    (void)snprintf(acBr, sizeof(acBr), "p13/t%d", iI + 1);
    aAdd[0] = "git";
    aAdd[1] = "worktree";
    aAdd[2] = "add";
    aAdd[3] = "-b";
    aAdd[4] = acBr;
    aAdd[5] = astWts[iI].pcData;
    aAdd[6] = NULL;
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aAdd), "P1[3] add worktree 6..7 ok");
  }

  /* Clamping WITH scoped sprint S-*: env=99, env=1024, git config=1024 all clamp to 7 (block 8) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P13-CL7\",\"subtask\":\"env99-s\",\"goal\":\"env 99 clamped to 7\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acScopedS, stRepo.pcData);
  cg__setenv("DAO_MAX_WORKTREES", "99");
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] DAO_MAX_WORKTREES=99 w/ scoped S-* clamped to cap=7 (blocks non_bare=8)");
  cg__setenv("DAO_MAX_WORKTREES", "1024");
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] DAO_MAX_WORKTREES=1024 w/ scoped S-* clamped to cap=7 (blocks non_bare=8)");
  cg__setenv("DAO_MAX_WORKTREES", "");
  {
    const char *aCfg1024[] = {"git", "config", "dao.maxWorktrees", "1024", NULL};
    const char *aUnset[] = {"git", "config", "--unset", "dao.maxWorktrees", NULL};
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aCfg1024), "P1[3] set dao.maxWorktrees=1024 ok");
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "P1[3] git config dao.maxWorktrees=1024 w/ scoped S-* clamped to cap=7");
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aUnset), "P1[3] unset dao.maxWorktrees ok");
  }

  /* Cleanup worktrees before Gate 1a & Gate 2 unrelated-S-* checks */
  for (iI = 0; iI < 7; iI++)
  {
    const char *aRm[] = {"git", "worktree", "remove", "--force", astWts[iI].pcData, NULL};
    (void)cg__git(stRepo.pcData, aRm);
    (void)dm_fs_rm_rf(astWts[iI].pcData);
    dao_sb_free(&astWts[iI]);
  }

  /* Verify unrelated S-* also rejected by Gate 2 (3-train limit stays 3) */
  for (iI = 1; iI <= 3; iI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"P13TR-%d\",\"subtask\":\"c\",\"goal\":\"train %d\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        iI, iI, stRepo.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "P1[3] start train ok");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);
  }
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P13TR-4\",\"subtask\":\"c\",\"goal\":\"4th train w/ unrelated S-*\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acUnrelatedS, stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] unrelated active S-* rejected by Gate 2 (4th train stays blocked)");
  CHECK(NULL != strstr(stErr.acMessage, "GATE2_RC_CUT_WATERGATE"),
        "P1[3] Gate 2 unrelated S-* error reports GATE2_RC_CUT_WATERGATE");

  /* Verify unrelated S-* also rejected by Gate 1a (2-carriage limit stays 2) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P13-G1A\",\"subtask\":\"c1\",\"goal\":\"slot 1\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
      "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
      acScopedS, stRepo.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[3] Gate 1a slot 1 ok");
  {
    dao_actor_st stDev2, stDev3;
    cg__make_actor(&stDev2, DAO_ROLE_POST, "核心·p13b");
    cg__make_actor(&stDev3, DAO_ROLE_POST, "核心·p13c");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"P13-G1A\",\"subtask\":\"c2\",\"goal\":\"slot 2\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        acScopedS, stRepo.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev2, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "P1[3] Gate 1a slot 2 ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"P13-G1A\",\"subtask\":\"c3\",\"goal\":\"slot 3 w/ unrelated S-*\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        acUnrelatedS, stRepo.pcData);
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev3, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "P1[3] unrelated active S-* rejected by Gate 1a carriage cap");
    CHECK(NULL != strstr(stErr.acMessage, "GATE1_ACTIVE_CARRIAGE_CAP"),
          "P1[3] Gate 1a unrelated S-* error reports GATE1_ACTIVE_CARRIAGE_CAP");
    dao_actor_free(&stDev2);
    dao_actor_free(&stDev3);
  }

  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stRepo.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stRepo);
}

/* ==========================================================================
 * 测试 9：P1[4] 已识别 Git 仓 worktree 探针失败 Fail-Closed（0 生产代码测试钩子）
 * ========================================================================== */

static bool_t cg__copy_binary(dm_in const char *pcSrc, dm_in const char *pcDst)
{
  FILE *pfIn = fopen(pcSrc, "rb");
  FILE *pfOut = NULL;
  unsigned char auBuf[8192];
  size_t uN = 0u;
  bool_t bOk = DM_TRUE;

  if (NULL == pfIn)
  {
    return DM_FALSE;
  }
  pfOut = fopen(pcDst, "wb");
  if (NULL == pfOut)
  {
    (void)fclose(pfIn);
    return DM_FALSE;
  }
  while ((uN = fread(auBuf, 1u, sizeof(auBuf), pfIn)) > 0u)
  {
    if (fwrite(auBuf, 1u, uN, pfOut) != uN)
    {
      bOk = DM_FALSE;
      break;
    }
  }
  (void)fclose(pfIn);
  if (0 != fclose(pfOut))
  {
    bOk = DM_FALSE;
  }
#ifndef _WIN32
  if (DM_TRUE == bOk)
  {
    (void)chmod(pcDst, 0755);
  }
#endif
  return bOk;
}

static void test_p1_4_worktree_probe_fail_closed(dm_in const char *pcSelfArg0)
{
  dao_sb_st stRoot, stRepo, stShimDir, stShimExe, stOutFile, stArgs, stNewPath;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acSelf[1024];
  char acOldPath[16384];
  char acTaskId[64];
  bool_t bHasOldPath = DM_FALSE;

  acSelf[0] = '\0';
#ifdef _WIN32
  if (0u == GetModuleFileNameA(NULL, acSelf, (DWORD)sizeof(acSelf)))
  {
    (void)snprintf(acSelf, sizeof(acSelf), "%s", (NULL != pcSelfArg0) ? pcSelfArg0 : "");
  }
#else
  (void)snprintf(acSelf, sizeof(acSelf), "%s", (NULL != pcSelfArg0) ? pcSelfArg0 : "");
#endif

  cg__tmp_dir("p14_root", &stRoot);
  cg__tmp_dir("p14_repo", &stRepo);
  cg__tmp_dir("p14_shim", &stShimDir);
  cg__seed_dao_root(
      stRoot.pcData,
      "[gate]\nmax_worktrees = 5\nverify_worktree_cleanup_on_finish = true\n");
  cg__make_actor(&stDev, DAO_ROLE_POST, "核心·p14");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "P1[4] open ctx ok");

  dao_sb_init(&stOutFile);
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "p14.txt");
  cg__write_file(stRoot.pcData, "p14.txt", "ok\n");
  dao_sb_init(&stArgs);

  dao_sb_init(&stShimExe);
#ifdef _WIN32
  (void)dao_plat_path_join(&stShimExe, stShimDir.pcData, "git.exe");
#else
  (void)dao_plat_path_join(&stShimExe, stShimDir.pcData, "git");
#endif
  CHECK(DM_TRUE == cg__copy_binary(acSelf, stShimExe.pcData),
        "P1[4] stage self-exe git shim in temp dir ok");

  acOldPath[0] = '\0';
  bHasOldPath = (DM_OK == dao_plat_getenv("PATH", acOldPath, sizeof(acOldPath))) ? DM_TRUE : DM_FALSE;
  dao_sb_init(&stNewPath);
#ifdef _WIN32
  (void)dao_sb_appendf(&stNewPath, "%s;%s", stShimDir.pcData, (DM_TRUE == bHasOldPath) ? acOldPath : "");
#else
  (void)dao_sb_appendf(&stNewPath, "%s:%s", stShimDir.pcData, (DM_TRUE == bHasOldPath) ? acOldPath : "");
#endif

  /* Enable deterministic test-only PATH git shim (zero hooks in production dao_code_gates.c) */
  cg__setenv("PATH", stNewPath.pcData);
  cg__setenv("DAO_CG_SHIM_GIT", "1");

  /* 1) Start S4 coding task: bIsGit==TRUE, worktree list fails -> BLOCKED [GATE1_WORKTREE_PROBE_FAILED] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P14-1\",\"subtask\":\"code-1\",\"goal\":\"probe fails on start\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "P1[4] Gate 1b blocks start-task fail-closed when git worktree list fails");
  CHECK(NULL != strstr(stErr.acMessage, "GATE1_WORKTREE_PROBE_FAILED"),
        "P1[4] start error reports GATE1_WORKTREE_PROBE_FAILED");

  /* 2) Start S5b closure task (exempt from Gate 1b), then finish -> BLOCKED [GATE4_WORKTREE_PROBE_FAILED] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"P14-2\",\"subtask\":\"rc-close\",\"goal\":\"probe fails on closure finish\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
      stRepo.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "P1[4] S5b closure start allowed even during worktree probe failure");
  (void)snprintf(acTaskId, sizeof(acTaskId), "%s",
                 (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"cards\":[\"dao-code-01\"]}", acTaskId);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_select_chain", stArgs.pcData, NULL, &stErr),
        "P1[4] select_chain ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"result\":\"done\","
      "\"work_cwd\":\"%s\"}",
      acTaskId, stOutFile.pcData, stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, NULL, &stErr),
        "P1[4] Gate 4b blocks finish fail-closed when git worktree list fails");
  CHECK(NULL != strstr(stErr.acMessage, "GATE4_WORKTREE_PROBE_FAILED"),
        "P1[4] finish error reports GATE4_WORKTREE_PROBE_FAILED");

  /* Restore original PATH & unset shim env; verify non-git dir exemption still holds */
  cg__setenv("DAO_CG_SHIM_GIT", "");
  cg__setenv("PATH", (DM_TRUE == bHasOldPath) ? acOldPath : "");
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, NULL, &stErr),
        "P1[4] non-git directory remains exempt after restoring real git");

  dao_sb_free(&stNewPath);
  dao_sb_free(&stShimExe);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stRepo.pcData);
  (void)dm_fs_rm_rf(stShimDir.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stRepo);
  dao_sb_free(&stShimDir);
}

/* ==========================================================================
 * 测试 10：S5b R4 确定性机器令牌 [SPRINT_AUTH=GRANTED]（零自然语言猜测 + 4 门禁 AI 提示）
 * ========================================================================== */

static void test_r4_deterministic_sprint_auth_token(void)
{
  dao_sb_st stRoot, stRepo, stOutFile, stArgs;
  dao_sb_st astWts[7];
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev, stQc, stDir, stUser;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  char acC344[64], acFreeEn[64], acFreeCn[64], acDenyCn[64], acPolEn[64];
  char acLower[64], acDeniedTag[64], acQuoteOnly[64], acRevoked[64], acWrongEp[64];
  char acGranted[64];
  char acTid[64];
  int iI = 0;

  cg__tmp_dir("r4tok_root", &stRoot);
  cg__tmp_dir("r4tok_repo", &stRepo);
  cg__init_git_repo(stRepo.pcData);
  cg__seed_dao_root(
      stRoot.pcData,
      "[gate]\nmax_active_carriages = 5\nmax_active_carriages_sprint = 9\n"
      "max_worktrees = 5\nmax_worktrees_sprint = 7\n"
      "rc_cut_train_limit = 3\nrc_cut_train_limit_sprint = 5\n"
      "verify_worktree_cleanup_on_finish = true\n");
  cg__make_actor(&stDev, DAO_ROLE_POST, "核心·r4");
  cg__make_actor(&stQc, DAO_ROLE_QC, "质检·r4qa");
  cg__make_actor(&stDir, DAO_ROLE_DIRECTOR, "总监·r4dir");
  cg__make_actor(&stUser, DAO_ROLE_USER, "老板");
  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "R4 open ctx ok");

  dao_sb_init(&stOutFile);
  (void)dao_plat_path_join(&stOutFile, stRoot.pcData, "r4.txt");
  cg__write_file(stRoot.pcData, "r4.txt", "ok\n");
  dao_sb_init(&stArgs);

  /* 1) #344 counterexample (untagged CN policy/cadence text) -> MUST REJECT */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"\xe5\xb8\xb8\xe6\x80\x81\xe6\xbb\xa1" "3\xe8\xbd\xa6\xe6\xac\xa1\xe5\x87\xba" "1\xe7\x89\x88\xef\xbc\x8c\xe8\x80\x81\xe6\x9d\xbf\xe6\x98\x8e\xe6\x89\xb9\xe8\xb6\x85\xe9\x95\xbf\xe4\xbb\xbb\xe5\x8a\xa1\xe6\xbb\xa1" "5\xe8\xbd\xa6\xe6\xac\xa1\xe5\x87\xba" "1\xe7\x89\x88\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\","
                     "\"quote\":\"\xe5\xb8\xb8\xe6\x80\x81\xe6\xbb\xa1" "3\xe8\xbd\xa6\xe6\xac\xa1\xe5\x87\xba" "1\xe7\x89\x88\"}",
                     &pstJ, &stErr),
        "R4 record #344 counterexample S-* ok");
  (void)snprintf(acC344, sizeof(acC344), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 2) Untagged free-text EN/CN & denied/policy-only -> MUST ALL REJECT */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"Boss approved sprint long-run cap=7\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"quote\":\"approved 5-train sprint\"}",
                     &pstJ, &stErr),
        "R4 record untagged EN free-text ok");
  (void)snprintf(acFreeEn, sizeof(acFreeEn), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"\xe6\x89\xb9\xe5\x87\x86\xe6\x9c\xac\xe8\xbd\xae\xe8\xb6\x85\xe9\x95\xbf\xe4\xbb\xbb\xe5\x8a\xa1\xe6\x94\xbe\xe5\xae\xbd\xe8\x87\xb3\xe6\xbb\xa1" "5\xe8\xbd\xa6\xe6\xac\xa1/7\xe5\xb7\xa5\xe4\xbd\x9c\xe5\x8c\xba\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"quote\":\"\xe6\x89\xb9\xe5\x87\x86\"}",
                     &pstJ, &stErr),
        "R4 record untagged CN free-text ok");
  (void)snprintf(acFreeCn, sizeof(acFreeCn), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"\xe6\x9c\xac\xe8\xbd\xae\xe4\xb8\x8d\xe6\x89\xb9\xe5\x87\x86\xe9\x95\xbf\xe4\xbb\xbb\xe5\x8a\xa1\xef\xbc\x8c\xe7\xbb\xb4\xe6\x8c\x81\xe5\xb8\xb8\xe6\x80\x81\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"quote\":\"\xe4\xb8\x8d\xe6\x94\xbe\xe5\xae\xbd\"}",
                     &pstJ, &stErr),
        "R4 record untagged denied ok");
  (void)snprintf(acDenyCn, sizeof(acDenyCn), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"policy: 7-worktree requires approval\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"quote\":\"policy only\"}",
                     &pstJ, &stErr),
        "R4 record untagged policy-only ok");
  (void)snprintf(acPolEn, sizeof(acPolEn), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 3) Case-sensitive / value mismatch tags -> MUST REJECT */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"[sprint_auth=granted] lowercase must fail\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"quote\":\"lowercase\"}",
                     &pstJ, &stErr),
        "R4 record lowercase tag ok");
  (void)snprintf(acLower, sizeof(acLower), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"[SPRINT_AUTH=DENIED] boss denied sprint\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"quote\":\"denied\"}",
                     &pstJ, &stErr),
        "R4 record DENIED tag ok");
  (void)snprintf(acDeniedTag, sizeof(acDeniedTag), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 4) Tag ONLY in quote (NOT in pcContent) -> MUST REJECT */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"boss sprint note without content tag\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\","
                     "\"quote\":\"[SPRINT_AUTH=GRANTED] quoted text only\"}",
                     &pstJ, &stErr),
        "R4 record quote-only tag ok");
  (void)snprintf(acQuoteOnly, sizeof(acQuoteOnly), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 5) Valid tag in content, then REVOKED -> MUST REJECT */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"[SPRINT_AUTH=GRANTED] temporary sprint\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"quote\":\"temp sprint\"}",
                     &pstJ, &stErr),
        "R4 record to-be-revoked S-* ok");
  (void)snprintf(acRevoked, sizeof(acRevoked), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"action\":\"\xe6\x92\xa4\xe5\x9b\x9e\",\"settled\":\"%s\","
                       "\"note\":\"sprint ended\",\"as_user\":true,\"quote\":\"sprint ended\"}",
                       acRevoked);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, NULL, &stErr),
        "R4 user revokes S-* ok");

  /* 6) Valid tag in content for WRONG episode -> MUST REJECT */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"[SPRINT_AUTH=GRANTED] only for OTHER-EP\","
                     "\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"OTHER-EP\","
                     "\"quote\":\"only OTHER-EP\"}",
                     &pstJ, &stErr),
        "R4 record wrong-episode S-* ok");
  (void)snprintf(acWrongEp, sizeof(acWrongEp), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 7) Valid unrevoked [SPRINT_AUTH=GRANTED] in content covering episode -> GRANTED */
  CHECK(DAO_ERR_OK ==
            cg__call(pstCtx, &stDir, "dao_settled",
                     "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                     "\"content\":\"[SPRINT_AUTH=GRANTED] Boss approved 5-train/7-wt/9-car run\","
                     "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\","
                     "\"quote\":\"\xe6\x9c\xac\xe8\xbd\xae\xe6\x89\xb9\xe5\x87\x86\xe8\xb6\x85\xe9\x95\xbf\xe4\xbb\xbb\xe5\x8a\xa1\"}",
                     &pstJ, &stErr),
        "R4 record valid [SPRINT_AUTH=GRANTED] S-* ok");
  (void)snprintf(acGranted, sizeof(acGranted), "%s",
                 (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* Complete 3 S5a-passed trains so Gate 2 (limit=3) is active */
  for (iI = 1; iI <= 3; iI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"R4TR-%d\",\"subtask\":\"c\",\"goal\":\"train %d\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
        iI, iI, stRepo.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "R4 start train 1..3 ok");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);
  }

  /* Verify Gate 2 error hint includes [SPRINT_AUTH=GRANTED] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"R4TR-4\",\"subtask\":\"c\",\"goal\":\"check Gate 2 hint\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_cwd\":\"%s\"}",
      stRepo.pcData);
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "R4 Gate 2 blocks 4th train without token");
  CHECK(NULL != strstr(stErr.acMessage, "GATE2_RC_CUT_WATERGATE"),
        "R4 Gate 2 message matches GATE2_RC_CUT_WATERGATE");
  CHECK(NULL != strstr(stErr.acHint, "[SPRINT_AUTH=GRANTED]"),
        "R4 Gate 2 hint prompts AI with [SPRINT_AUTH=GRANTED]");

  /* Add 5 extra worktrees -> non_bare=6 (> normal 5, <= sprint 7) */
  for (iI = 0; iI < 7; iI++)
  {
    char acTag[16];
    (void)snprintf(acTag, sizeof(acTag), "r4_w%d", iI);
    cg__tmp_dir(acTag, &astWts[iI]);
    (void)dm_fs_rm_rf(astWts[iI].pcData);
  }
  for (iI = 0; iI < 5; iI++)
  {
    char acBr[32];
    const char *aAdd[7];
    (void)snprintf(acBr, sizeof(acBr), "r4/t%d", iI + 1);
    aAdd[0] = "git";
    aAdd[1] = "worktree";
    aAdd[2] = "add";
    aAdd[3] = "-b";
    aAdd[4] = acBr;
    aAdd[5] = astWts[iI].pcData;
    aAdd[6] = NULL;
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aAdd), "R4 add worktree 1..5 ok");
  }

  /* Verify Gate 1b error hint includes [SPRINT_AUTH=GRANTED] */
  CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "R4 Gate 1b blocks non_bare=6 without token");
  CHECK(NULL != strstr(stErr.acMessage, "GATE1_WORKTREE_QUOTA"),
        "R4 Gate 1b message matches GATE1_WORKTREE_QUOTA");
  CHECK(NULL != strstr(stErr.acHint, "[SPRINT_AUTH=GRANTED]"),
        "R4 Gate 1b hint prompts AI with [SPRINT_AUTH=GRANTED]");

  /* Verify Gate 4b error hint includes [SPRINT_AUTH=GRANTED] on closure finish at non_bare=6 */
  {
    dao_sb_st stClArgs;
    char acClTid[64];
    dao_sb_init(&stClArgs);
    (void)dao_sb_appendf(
        &stClArgs,
        "{\"episode\":\"R4CL\",\"subtask\":\"rc-close\",\"goal\":\"check Gate 4b hint\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S5b\",\"work_cwd\":\"%s\"}",
        stRepo.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stClArgs.pcData, &pstJ, &stErr),
          "R4 start S5b closure for Gate 4b hint ok");
    (void)snprintf(acClTid, sizeof(acClTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    dao_sb_clear(&stClArgs);
    (void)dao_sb_appendf(&stClArgs, "{\"task\":\"%s\",\"cards\":[\"dao-code-01\"]}", acClTid);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_select_chain", stClArgs.pcData, NULL, &stErr),
          "R4 Gate 4b select_chain ok");
    dao_sb_clear(&stClArgs);
    (void)dao_sb_appendf(
        &stClArgs,
        "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"result\":\"done\","
        "\"work_cwd\":\"%s\"}",
        acClTid, stOutFile.pcData, stRepo.pcData);
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_finish", stClArgs.pcData, NULL, &stErr),
          "R4 Gate 4b blocks closure finish at non_bare=6 without token");
    CHECK(NULL != strstr(stErr.acMessage, "GATE4_WORKTREE_CLEANUP_INCOMPLETE"),
          "R4 Gate 4b message matches GATE4_WORKTREE_CLEANUP_INCOMPLETE");
    CHECK(NULL != strstr(stErr.acHint, "[SPRINT_AUTH=GRANTED]"),
          "R4 Gate 4b hint prompts AI with [SPRINT_AUTH=GRANTED]");
    /* Finish closure with valid [SPRINT_AUTH=GRANTED] so no dangling open task remains */
    dao_sb_clear(&stClArgs);
    (void)dao_sb_appendf(
        &stClArgs,
        "{\"task\":\"%s\",\"quick\":true,\"outputs\":[\"%s\"],\"result\":\"done\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        acClTid, stOutFile.pcData, acGranted, stRepo.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_finish", stClArgs.pcData, NULL, &stErr),
          "R4 Gate 4b closure finish succeeds with valid [SPRINT_AUTH=GRANTED]");
    dao_sb_free(&stClArgs);
  }

  /* Verify ALL 10 negative S-* refs are REJECTED (both Gate 1b cap=5 AND Gate 2 limit=3) */
  {
    const char *apcNeg[10];
    const char *apcLbl[10] = {
        "R4 #344 counterexample rejected",
        "R4 untagged EN free-text rejected",
        "R4 untagged CN free-text rejected",
        "R4 untagged CN denied rejected",
        "R4 untagged EN policy-only rejected",
        "R4 lowercase [sprint_auth=granted] rejected",
        "R4 [SPRINT_AUTH=DENIED] rejected",
        "R4 quote-only tag rejected",
        "R4 revoked [SPRINT_AUTH=GRANTED] rejected",
        "R4 wrong-episode [SPRINT_AUTH=GRANTED] rejected",
    };
    apcNeg[0] = acC344;
    apcNeg[1] = acFreeEn;
    apcNeg[2] = acFreeCn;
    apcNeg[3] = acDenyCn;
    apcNeg[4] = acPolEn;
    apcNeg[5] = acLower;
    apcNeg[6] = acDeniedTag;
    apcNeg[7] = acQuoteOnly;
    apcNeg[8] = acRevoked;
    apcNeg[9] = acWrongEp;
    for (iI = 0; iI < 10; iI++)
    {
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"episode\":\"R4TR-4\",\"subtask\":\"c\",\"goal\":\"negative token must fail\","
          "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
          "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
          apcNeg[iI], stRepo.pcData);
      CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
            apcLbl[iI]);
    }
  }

  /* Valid [SPRINT_AUTH=GRANTED] in pcContent unlocks cap=7 (non_bare=6 passes) AND RC=5 (TR-4 & TR-5) */
  for (iI = 4; iI <= 5; iI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"R4TR-%d\",\"subtask\":\"c\",\"goal\":\"valid token train %d\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        iI, iI, acGranted, stRepo.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "R4 valid [SPRINT_AUTH=GRANTED] unlocks cap=7 & RC=5");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev, &stQc, acTid, stOutFile.pcData);
  }

  /* Verify carriage cap=9 with [SPRINT_AUTH=GRANTED] AND Gate 1a hint on carriage 6 without token */
  for (iI = 1; iI <= 5; iI++)
  {
    dao_actor_st stC;
    char acNm[32];
    (void)snprintf(acNm, sizeof(acNm), "核心·r4c%d", iI);
    cg__make_actor(&stC, DAO_ROLE_POST, acNm);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"R4TR-5\",\"subtask\":\"car-%d\",\"goal\":\"carriage %d\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        iI, iI, acGranted, stRepo.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stC, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "R4 open carriage 1..5 ok");
    dao_actor_free(&stC);
  }
  /* Carriage 6 without token -> BLOCKED [GATE1_ACTIVE_CARRIAGE_CAP] with [SPRINT_AUTH=GRANTED] hint */
  {
    dao_actor_st stC6;
    cg__make_actor(&stC6, DAO_ROLE_POST, "核心·r4c6_no");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"R4TR-5\",\"subtask\":\"car-6\",\"goal\":\"carriage 6 untagged\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        acC344, stRepo.pcData);
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stC6, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "R4 carriage 6 blocked with untagged #344 S-*");
    CHECK(NULL != strstr(stErr.acMessage, "GATE1_ACTIVE_CARRIAGE_CAP"),
          "R4 Gate 1a message matches GATE1_ACTIVE_CARRIAGE_CAP");
    CHECK(NULL != strstr(stErr.acHint, "[SPRINT_AUTH=GRANTED]"),
          "R4 Gate 1a hint prompts AI with [SPRINT_AUTH=GRANTED]");
    dao_actor_free(&stC6);
  }
  /* Carriages 6..9 ALLOWED with [SPRINT_AUTH=GRANTED]; carriage 10 BLOCKED */
  for (iI = 6; iI <= 9; iI++)
  {
    dao_actor_st stC;
    char acNm[32];
    (void)snprintf(acNm, sizeof(acNm), "核心·r4c%d", iI);
    cg__make_actor(&stC, DAO_ROLE_POST, acNm);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"R4TR-5\",\"subtask\":\"car-%d\",\"goal\":\"carriage %d sprint\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        iI, iI, acGranted, stRepo.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stC, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "R4 valid [SPRINT_AUTH=GRANTED] allows carriages 6..9");
    dao_actor_free(&stC);
  }
  {
    dao_actor_st stC10;
    cg__make_actor(&stC10, DAO_ROLE_POST, "核心·r4c10");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"R4TR-5\",\"subtask\":\"car-10\",\"goal\":\"carriage 10 over 9\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        acGranted, stRepo.pcData);
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stC10, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "R4 carriage 10 still blocked at sprint cap=9");
    dao_actor_free(&stC10);
  }

  /* Verify 99 / 1024 clamping STILL enforces ceiling=7 with valid [SPRINT_AUTH=GRANTED] */
  for (iI = 5; iI < 7; iI++)
  {
    char acBr[32];
    const char *aAdd[7];
    (void)snprintf(acBr, sizeof(acBr), "r4/t%d", iI + 1);
    aAdd[0] = "git";
    aAdd[1] = "worktree";
    aAdd[2] = "add";
    aAdd[3] = "-b";
    aAdd[4] = acBr;
    aAdd[5] = astWts[iI].pcData;
    aAdd[6] = NULL;
    CHECK(DM_TRUE == cg__git(stRepo.pcData, aAdd), "R4 add worktree 6..7 ok");
  }
  {
    dao_sb_st stRoot2;
    dao_ctx_st *pstCtx2 = NULL;
    char acG2[64];
    cg__tmp_dir("r4cl_root", &stRoot2);
    cg__seed_dao_root(stRoot2.pcData, "[gate]\nmax_worktrees = 5\nmax_worktrees_sprint = 7\n");
    CHECK(DAO_ERR_OK == dao_ctx_open(stRoot2.pcData, "code-flow", &pstCtx2, &stErr),
          "R4 clamp ctx ok");
    CHECK(DAO_ERR_OK ==
              cg__call(pstCtx2, &stDir, "dao_settled",
                       "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"as_user\":true,"
                       "\"content\":\"[SPRINT_AUTH=GRANTED] clamp verify\","
                       "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"quote\":\"clamp ok\"}",
                       &pstJ, &stErr),
          "R4 record clamp S-* ok");
    (void)snprintf(acG2, sizeof(acG2), "%s",
                   (NULL != cg__jstr(pstJ, "settled")) ? cg__jstr(pstJ, "settled") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"R4CL\",\"subtask\":\"cl\",\"goal\":\"99/1024 clamped to 7\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\","
        "\"escalation_ref\":\"%s\",\"work_cwd\":\"%s\"}",
        acG2, stRepo.pcData);
    cg__setenv("DAO_MAX_WORKTREES", "99");
    CHECK(DAO_ERR_GATE == cg__call(pstCtx2, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "R4 DAO_MAX_WORKTREES=99 clamped to 7 w/ [SPRINT_AUTH=GRANTED]");
    cg__setenv("DAO_MAX_WORKTREES", "1024");
    CHECK(DAO_ERR_GATE == cg__call(pstCtx2, &stDev, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "R4 DAO_MAX_WORKTREES=1024 clamped to 7 w/ [SPRINT_AUTH=GRANTED]");
    cg__setenv("DAO_MAX_WORKTREES", "");
    dao_ctx_free(pstCtx2);
    (void)dm_fs_rm_rf(stRoot2.pcData);
    dao_sb_free(&stRoot2);
  }

  for (iI = 0; iI < 7; iI++)
  {
    const char *aRm[] = {"git", "worktree", "remove", "--force", astWts[iI].pcData, NULL};
    (void)cg__git(stRepo.pcData, aRm);
    (void)dm_fs_rm_rf(astWts[iI].pcData);
    dao_sb_free(&astWts[iI]);
  }
  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev);
  dao_actor_free(&stQc);
  dao_actor_free(&stDir);
  dao_actor_free(&stUser);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stRepo.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stRepo);
}

/* ==========================================================================
 * 测试 11 (DAO-144 A-2 / V-02): work_class 强枚举持久化折叠 + 未识别 stage 默认 coding 防漏
 * ========================================================================== */

static void test_dao144_a2_work_class_and_fail_closed(void)
{
  dao_sb_st stRoot;
  dao_sb_st stNonGit;
  dao_sb_st stOutFile;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDev1, stDev2, stQc;
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;
  char acTid[64];

  cg__tmp_dir("a2_root", &stRoot);
  cg__tmp_dir("a2_nongit", &stNonGit);
  cg__seed_dao_root(
      stRoot.pcData,
      "[gate]\nmax_active_carriages = 1\nrc_cut_train_limit = 1\ns5a_merge_backlog_limit = 1\n");
  cg__make_actor(&stDev1, DAO_ROLE_POST, "核心·a2dev1");
  cg__make_actor(&stDev2, DAO_ROLE_POST, "核心·a2dev2");
  cg__make_actor(&stQc, DAO_ROLE_QC, "体·质检");
  dao_sb_init(&stOutFile);
  (void)dao_sb_appendf(&stOutFile, "%s/a2_out.txt", stRoot.pcData);
  cg__write_file(stRoot.pcData, "a2_out.txt", "a2 artifact\n");
  dao_sb_init(&stArgs);

  CHECK(DAO_ERR_OK == dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr),
        "A-2 open ctx ok");

  /* 1. Invalid work_class enum -> DAO_ERR_ARGS hard block */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"A2-1\",\"subtask\":\"bad-wc\",\"goal\":\"invalid work_class\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S4\",\"work_class\":\"magic_bypass\","
      "\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_ARGS == cg__call(pstCtx, &stDev1, "dao_start_task", stArgs.pcData, NULL, &stErr),
        "A-2 invalid work_class rejected with DAO_ERR_ARGS");

  /* 2. work_class=readonly persisted & folded: does NOT consume coding carriage cap (cap=1) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"A2-1\",\"subtask\":\"ro-custom\",\"goal\":\"explicit readonly\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"custom-freeform\","
      "\"work_class\":\"readonly\",\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev1, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "A-2 work_class=readonly starts ok even with custom stage");
  CHECK((NULL != cg__jstr(pstJ, "work_class")) &&
            (0 == strcmp(cg__jstr(pstJ, "work_class"), "readonly")),
        "A-2 work_class=readonly echoed in start-task output");
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 3. Unrecognized Chinese stage WITHOUT work_class -> defaults to coding + emits UNRECOGNIZED_STAGE_DEFAULTED_CODING */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"A2-1\",\"subtask\":\"unrec-cn\",\"goal\":\"unrecognized stage defaults coding\","
      "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"\xe5\x8f\xaa\xe8\xaf\xbb\xe8\xb0\x83\xe7\xa0\x94\","
      "\"work_cwd\":\"%s\"}",
      stNonGit.pcData);
  CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev2, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
        "A-2 unrecognized Chinese stage allowed when cap=1 free (readonly task didn't consume cap)");
  {
    const dao_json_st *pstNotices = (NULL != pstJ) ? dao_json_obj_get(pstJ, "notices") : NULL;
    bool_t bHasNotice = DM_FALSE;
    if ((NULL != pstNotices) && (DAO_JSON_ARR == pstNotices->eType))
    {
      size_t uN = 0u;
      for (uN = 0u; uN < pstNotices->u.stArr.uLen; uN++)
      {
        const dao_json_st *pstItem = pstNotices->u.stArr.ppstItems[uN];
        if ((NULL != pstItem) && (DAO_JSON_STR == pstItem->eType) &&
            (NULL != strstr(pstItem->u.pcStr, "UNRECOGNIZED_STAGE_DEFAULTED_CODING")))
        {
          bHasNotice = DM_TRUE;
        }
      }
    }
    CHECK(DM_TRUE == bHasNotice,
          "A-2 unrecognized Chinese stage emits UNRECOGNIZED_STAGE_DEFAULTED_CODING notice");
  }
  dao_json_free(pstJ);
  pstJ = NULL;

  /* 4. Now cap=1 is FULL because unrecognized stage defaulted to coding (never fail-open to readonly!) */
  {
    dao_actor_st stDev3;
    cg__make_actor(&stDev3, DAO_ROLE_POST, "核心·a2dev3");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"A2-1\",\"subtask\":\"try-bypass\",\"goal\":\"cannot bypass cap via cn text\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"\xe8\xae\xbe\xe8\xae\xa1\xe8\xaf\x84\xe5\xae\xa1\","
        "\"work_cwd\":\"%s\"}",
        stNonGit.pcData);
    CHECK(DAO_ERR_GATE == cg__call(pstCtx, &stDev3, "dao_start_task", stArgs.pcData, NULL, &stErr),
          "A-2 unrecognized Chinese stage NEVER fail-opens to readonly (blocked at coding cap=1)");

    /* 5. Explicit work_class=rc_cut exempt at cap and resets Gate 2 when completed + passed */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"A2-RC\",\"subtask\":\"rc-custom\",\"goal\":\"explicit rc_cut\","
        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"custom-rc\","
        "\"work_class\":\"rc_cut\",\"work_cwd\":\"%s\"}",
        stNonGit.pcData);
    CHECK(DAO_ERR_OK == cg__call(pstCtx, &stDev3, "dao_start_task", stArgs.pcData, &pstJ, &stErr),
          "A-2 explicit work_class=rc_cut exempt at coding cap=1");
    (void)snprintf(acTid, sizeof(acTid), "%s",
                   (NULL != cg__jstr(pstJ, "task")) ? cg__jstr(pstJ, "task") : "");
    dao_json_free(pstJ);
    pstJ = NULL;
    cg__complete_and_pass(pstCtx, &stDev3, &stQc, acTid, stOutFile.pcData);
    dao_actor_free(&stDev3);
  }

  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_ctx_free(pstCtx);
  dao_actor_free(&stDev1);
  dao_actor_free(&stDev2);
  dao_actor_free(&stQc);
  (void)dm_fs_rm_rf(stRoot.pcData);
  (void)dm_fs_rm_rf(stNonGit.pcData);
  dao_sb_free(&stRoot);
  dao_sb_free(&stNonGit);
}

int main(int argc, char **argv)
{
  char acShim[16];

  if ((DM_OK == dao_plat_getenv("DAO_CG_SHIM_GIT", acShim, sizeof(acShim))) &&
      (0 == strcmp(acShim, "1")))
  {
    if ((argc >= 3) && (0 == strcmp(argv[1], "rev-parse")) &&
        (0 == strcmp(argv[2], "--is-inside-work-tree")))
    {
      printf("true\n");
      return 0;
    }
    if ((argc >= 2) && (0 == strcmp(argv[1], "worktree")))
    {
      fprintf(stderr, "fatal: simulated git worktree list failure\n");
      return 128;
    }
    return 1;
  }

  test_gate1a_carriage_cap_and_exemptions();
  test_gate1bc_and_gate4b_real_git();
  test_gate2_rc_watergate_and_gate4a_backlog();
  test_gate3a_live_tracker_http();
  test_gate1b_cadence_coupled_5_7_cap();
  test_r2_b2_b3_b4_regressions();
  test_p1_2_gate2_positive_terminal_pass_review();
  test_p1_3_scoped_sprint_auth_and_worktree_clamping();
  test_p1_4_worktree_probe_fail_closed((argc > 0) ? argv[0] : NULL);
  test_r4_deterministic_sprint_auth_token();
  test_dao144_a2_work_class_and_fail_closed();

  printf("test_dao_code_gates: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
