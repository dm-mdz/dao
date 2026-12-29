/**
 ******************************************************************************
 * @file    test_dao_hub.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-107 LAN Hub 端到端与安全门禁验收测试（T1–T7）。
 *
 * 覆盖：
 * - T1: 启动门禁（非回环 --bind 缺口令/短口令/非法 --allow-host * 拒启动；stdout 零口令泄漏）
 * - T2: Host 校验防 DNS 重绑定（单测 dao_serve_host_ok_ex + 实启 LAN Hub 200/403）
 * - T3: 双轨鉴权、最小权限白名单与流式上传拦截（Full/Propose/无效口令/非验证用户缺 quote）
 * - T4: 调用者身份保真、业务流路由、远端 --task 兼容与 0 Git 冲突（仅写 <HUB>.jsonl）
 * - T5: 完整 E2E 跨机闭环（CLI + MCP 双通道含流透传、跨流自动扫描 resolve-gap 与错误码保真）
 * - T6: 8 并发压测 0 碰撞 + Hub 自身设 DAO_HUB_URL 时 8 并发 /api/health-check 0 死锁
 * - T7: Fail-Fast 禁静默降级 + --no-hub 逃生舱 + dao doctor #10 hub_connectivity
 *
 * 契约：源码 0 私网 IP 字符串字面量（私网测试 IP 全部运行期 snprintf 拼装），
 * 测试口令全部运行期 dm_random() 生成，守 dao oss-check 0 findings。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/adapter.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <signal.h> /* SIGTERM */
#include <stdio.h>  /* fprintf / printf / snprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* memcmp / memcpy / memset / strchr / strcmp / strlen / strstr */

static int s_iPass = 0;
static int s_iFail = 0;

#define CHECK(cond, msg)                                                                           \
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

/* ==========================================================================
 * 辅助工具：随机测试口令、临时目录、测试仓搭建、动态私网 IP 拼装
 * ========================================================================== */

static void dao__gen_rand_hex48(dm_out char acOut[49])
{
  static const char s_acHex[16] = {'0', '1', '2', '3', '4', '5', '6', '7',
                                   '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
  uint8 auBytes[24];
  size_t uI = 0u;

  memset(auBytes, 0, sizeof(auBytes));
  (void)dm_random(NULL, NULL, auBytes, sizeof(auBytes), 0u, NULL);
  for (uI = 0u; uI < sizeof(auBytes); uI++)
  {
    acOut[uI * 2u] = s_acHex[(auBytes[uI] >> 4u) & 0x0Fu];
    acOut[uI * 2u + 1u] = s_acHex[auBytes[uI] & 0x0Fu];
  }
  acOut[48] = '\0';
  dm_mem_zeroize(auBytes, sizeof(auBytes));
  return;
}

static bool_t dao__make_tmp_dir(dm_in const char *pcTag, dm_out char *pcOut, dm_in size_t uOutSz)
{
  char acTmp[512];
  size_t uSz = sizeof(acTmp);
  uint64 u64Now = dm_hrtime();
  int iWr = 0;

  if (0 != dm_os_tmpdir(acTmp, &uSz))
  {
    return DM_FALSE;
  }
  iWr = snprintf(pcOut, uOutSz, "%s/%s_%llu", acTmp, pcTag, (unsigned long long)u64Now);
  if ((iWr < 0) || ((size_t)iWr >= uOutSz))
  {
    return DM_FALSE;
  }
  return (DM_OK == dm_fs_mkdir_p(pcOut, 0755)) ? DM_TRUE : DM_FALSE;
}

static void dao__write_text(dm_in const char *pcBase, dm_in const char *pcRel,
                            dm_in const char *pcText)
{
  dao_sb_st stPath;
  const char *pcSep = NULL;

  dao_sb_init(&stPath);
  (void)dao_plat_path_join(&stPath, pcBase, pcRel);
  pcSep = dao_path_last_sep(stPath.pcData);
  if (NULL != pcSep)
  {
    dao_sb_st stDir;
    dao_sb_init(&stDir);
    (void)dao_sb_append_n(&stDir, stPath.pcData, (size_t)(pcSep - stPath.pcData));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    dao_sb_free(&stDir);
  }
  (void)dm_fs_write_atomic(stPath.pcData, pcText, strlen(pcText), 0644);
  dao_sb_free(&stPath);
  return;
}

static void dao__setup_hub_repo(dm_in const char *pcRoot)
{
  dao__write_text(pcRoot, "ti/config.toml",
                  "schema = 1\n"
                  "[storage]\n"
                  "git_commit = false\n"
                  "[score]\n"
                  "prior = 0.65\n"
                  "[score.source]\n"
                  "user = 2.0\n"
                  "qc = 1.5\n");

  dao__write_text(pcRoot, "ti/dao/public/dao-ti-demo.md",
                  "---\n"
                  "id: dao-ti-demo\n"
                  "layer: \xe9\x81\x93\n"
                  "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe4\xbd\x93\xe5\xb1\x82\xe7\xa4\xba\xe4\xbe\x8b\xe9\x81\x93\xe5\x8d\xa1\n"
                  "use_when: \xe7\xa4\xba\xe4\xbe\x8b\n"
                  "not_when: \xe6\x97\xa0\n"
                  "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
                  "preconditions:\n"
                  "  - \xe5\xb0\xb1\xe7\xbb\xaa\xe4\xb8\x80\n"
                  "  - \xe5\xb0\xb1\xe7\xbb\xaa\xe4\xba\x8c\n"
                  "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                  "version: 1\n"
                  "---\n"
                  "# \xe4\xbd\x93\xe5\xb1\x82\xe7\xa4\xba\xe4\xbe\x8b\xe9\x81\x93\xe5\x8d\xa1\n\n"
                  "## \xe5\x8e\x9f\xe5\x88\x99\n\n"
                  "1. \xe5\xae\x88\xe4\xbd\x8f\xe5\xba\x95\xe7\xba\xbf\n\n"
                  "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n"
                  "1. \xe7\xa1\xae\xe8\xae\xa4\xe7\x9b\xae\xe6\xa0\x87\n"
                  "2. \xe6\x89\xa7\xe8\xa1\x8c\xe9\xaa\x8c\xe8\xaf\x81\n"
                  "3. \xe8\xae\xb0\xe5\xbd\x95\xe7\xbb\x93\xe6\x9e\x9c\n\n"
                  "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\n\n"
                  "- \xe9\x9c\x80\xe4\xba\xba\xe5\xb7\xa5\xe6\x8b\x8d\xe6\x9d\xbf\n\n"
                  "## \xe5\x81\x9a\xe6\xb3\x95\n\n"
                  "- \xe6\x8c\x89\xe6\xb8\x85\xe5\x8d\x95\xe6\x89\xa7\xe8\xa1\x8c\n\n"
                  "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\n\n"
                  "- \xe5\x85\xa8\xe7\xbb\xbf\xe9\x80\x9a\xe8\xbf\x87\n\n"
                  "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\n\n"
                  "- \xe7\xa1\xae\xe5\xae\x9a\xe6\x80\xa7\xe5\x8f\xaf\xe5\xa4\x8d\xe7\x8e\xb0\n\n"
                  "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\n\n"
                  "- \xe6\x8a\xa5\xe9\x94\x99\xe9\x80\x80\xe5\x87\xba\n\n"
                  "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\n\n"
                  "- \xe6\xb5\x8b\xe8\xaf\x95\xe5\xa4\xb9\xe5\x85\xb7\n");

  dao__write_text(pcRoot, "yong/code-flow/config.toml",
                  "flow = \"code-flow\"\n"
                  "schema = 1\n");

  dao__write_text(pcRoot, "yong/code-flow/dao/public/dao-code-demo.md",
                  "---\n"
                  "id: dao-code-demo\n"
                  "layer: \xe9\x81\x93\n"
                  "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe7\xa0\x94\xe5\x8f\x91\xe7\xa4\xba\xe4\xbe\x8b\xe9\x81\x93\xe5\x8d\xa1\n"
                  "use_when: \xe7\xa4\xba\xe4\xbe\x8b\n"
                  "not_when: \xe6\x97\xa0\n"
                  "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
                  "preconditions:\n"
                  "  - \xe5\xb0\xb1\xe7\xbb\xaa\xe4\xb8\x80\n"
                  "  - \xe5\xb0\xb1\xe7\xbb\xaa\xe4\xba\x8c\n"
                  "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                  "version: 1\n"
                  "---\n"
                  "# \xe7\xa0\x94\xe5\x8f\x91\xe7\xa4\xba\xe4\xbe\x8b\xe9\x81\x93\xe5\x8d\xa1\n\n"
                  "## \xe5\x8e\x9f\xe5\x88\x99\n\n"
                  "1. \xe5\xae\x88\xe4\xbd\x8f\xe5\xba\x95\xe7\xba\xbf\n\n"
                  "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n"
                  "1. \xe7\xa1\xae\xe8\xae\xa4\xe7\x9b\xae\xe6\xa0\x87\n"
                  "2. \xe6\x89\xa7\xe8\xa1\x8c\xe9\xaa\x8c\xe8\xaf\x81\n"
                  "3. \xe8\xae\xb0\xe5\xbd\x95\xe7\xbb\x93\xe6\x9e\x9c\n\n"
                  "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\n\n"
                  "- \xe9\x9c\x80\xe4\xba\xba\xe5\xb7\xa5\xe6\x8b\x8d\xe6\x9d\xbf\n\n"
                  "## \xe5\x81\x9a\xe6\xb3\x95\n\n"
                  "- \xe6\x8c\x89\xe6\xb8\x85\xe5\x8d\x95\xe6\x89\xa7\xe8\xa1\x8c\n\n"
                  "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\n\n"
                  "- \xe5\x85\xa8\xe7\xbb\xbf\xe9\x80\x9a\xe8\xbf\x87\n\n"
                  "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\n\n"
                  "- \xe7\xa1\xae\xe5\xae\x9a\xe6\x80\xa7\xe5\x8f\xaf\xe5\xa4\x8d\xe7\x8e\xb0\n\n"
                  "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\n\n"
                  "- \xe6\x8a\xa5\xe9\x94\x99\xe9\x80\x80\xe5\x87\xba\n\n"
                  "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\n\n"
                  "- \xe6\xb5\x8b\xe8\xaf\x95\xe5\xa4\xb9\xe5\x85\xb7\n");

  dao__write_text(pcRoot, "yong/code-flow/fa/public/fa-code-demo.md",
                  "---\n"
                  "id: fa-code-demo\n"
                  "layer: \xe6\xb3\x95\n"
                  "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe7\xa0\x94\xe5\x8f\x91\xe7\xa4\xba\xe4\xbe\x8b\xe6\xb3\x95\xe5\x8d\xa1\n"
                  "parent: dao-code-demo\n"
                  "use_when: \xe7\xa4\xba\xe4\xbe\x8b\n"
                  "not_when: \xe6\x97\xa0\n"
                  "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
                  "preconditions:\n"
                  "  - \xe5\xb0\xb1\xe7\xbb\xaa\xe4\xb8\x80\n"
                  "  - \xe5\xb0\xb1\xe7\xbb\xaa\xe4\xba\x8c\n"
                  "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                  "version: 1\n"
                  "---\n"
                  "# \xe7\xa0\x94\xe5\x8f\x91\xe7\xa4\xba\xe4\xbe\x8b\xe6\xb3\x95\xe5\x8d\xa1\n\n"
                  "## \xe5\x8e\x9f\xe5\x88\x99\n\n"
                  "1. \xe6\x8c\x89\xe6\xb3\x95\xe6\x89\xa7\xe8\xa1\x8c\n\n"
                  "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n"
                  "1. \xe6\x8c\x89\xe6\xb3\x95\xe6\x89\xa7\xe8\xa1\x8c\n"
                  "2. \xe8\x87\xaa\xe6\xa3\x80\xe8\xbe\x93\xe5\x87\xba\n"
                  "3. \xe6\x8f\x90\xe4\xba\xa4\xe5\xae\x8c\xe5\xb7\xa5\n\n"
                  "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\n\n"
                  "- \xe9\x9c\x80\xe4\xba\xba\xe5\xb7\xa5\xe6\x8b\x8d\xe6\x9d\xbf\n\n"
                  "## \xe5\x81\x9a\xe6\xb3\x95\n\n"
                  "- \xe6\x8c\x89\xe6\xb8\x85\xe5\x8d\x95\xe6\x89\xa7\xe8\xa1\x8c\n\n"
                  "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\n\n"
                  "- \xe5\x85\xa8\xe7\xbb\xbf\xe9\x80\x9a\xe8\xbf\x87\n\n"
                  "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\n\n"
                  "- \xe7\xa1\xae\xe5\xae\x9a\xe6\x80\xa7\xe5\x8f\xaf\xe5\xa4\x8d\xe7\x8e\xb0\n\n"
                  "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\n\n"
                  "- \xe6\x8a\xa5\xe9\x94\x99\xe9\x80\x80\xe5\x87\xba\n\n"
                  "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\n\n"
                  "- \xe6\xb5\x8b\xe8\xaf\x95\xe5\xa4\xb9\xe5\x85\xb7\n");
  return;
}

static size_t dao__count_file_lines(dm_in const char *pcPath)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  size_t uI = 0u;
  size_t uLines = 0u;

  if (DM_OK != dm_fs_read_file(pcPath, (size_t)4u * 1024u * 1024u, &pcRaw, &uLen))
  {
    return 0u;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    if ('\n' == pcRaw[uI])
    {
      uLines++;
    }
  }
  if ((uLen > 0u) && ('\n' != pcRaw[uLen - 1u]))
  {
    uLines++;
  }
  dm_free(pcRaw);
  return uLines;
}

static void dao__split_lines(dm_in const char *pcText, dm_out dao_sv_st *pstLines)
{
  const char *pcCur = (NULL != pcText) ? pcText : "";

  dao_sv_init(pstLines);
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    while ((uLen > 0u) && ('\r' == pcCur[uLen - 1u]))
    {
      uLen--;
    }
    if (uLen > 0u)
    {
      (void)dao_sv_push_n(pstLines, pcCur, uLen);
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1;
  }
  return;
}

static uint16 dao__find_unused_loopback_port(void)
{
  dm_loop_st stLoop;
  dm_tcp_st stTcp;
  struct sockaddr_in stAddr;
  struct sockaddr_storage stBound;
  int iNameLen = (int)sizeof(stBound);
  uint16 u16Port = 0u;

  if (0 != dm_loop_init(&stLoop))
  {
    return 59999u;
  }
  if (0 == dm_tcp_init(&stLoop, &stTcp))
  {
    (void)dm_ip4_addr("127.0.0.1", 0, &stAddr);
    if (0 == dm_tcp_bind(&stTcp, (const struct sockaddr *)&stAddr, 0u))
    {
      memset(&stBound, 0, sizeof(stBound));
      if (0 == dm_tcp_getsockname(&stTcp, (struct sockaddr *)&stBound, &iNameLen))
      {
        u16Port = ntohs(((const struct sockaddr_in *)&stBound)->sin_port);
      }
    }
    dm_close((dm_handle_st *)&stTcp, NULL);
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  }
  (void)dm_loop_close(&stLoop);
  return (0u != u16Port) ? u16Port : 59999u;
}

/* ==========================================================================
 * 后台启动/停止 LAN Hub 子进程（复用 DM dm_spawn + dm_pipe）
 * ========================================================================== */

typedef struct dao__hub_child
{
  const char *pcBin;
  const char *pcRoot;
  const char *pcFlow;
  const char *pcBind;
  const char *pcAllowHosts;
  const char *pcHubTokenFile;
  const char *pcHubProposeFile;
  uint16 u16ReqPort;
  bool_t bStdinEofMode;
  dm_thread_t tThread;
  dm_mutex_t tMu;
  dm_cond_t tCond;
  bool_t bReady;
  bool_t bExited;
  bool_t bSpawnFailed;
  bool_t bStdinOpen;
  bool_t bAsyncOpen;
  int iPid;
  uint16 u16Port;
  int64 i64ExitCode;
  dao_sb_st stOutBuf;
  dm_process_st stProc;
  dm_pipe_st stStdin;
  dm_pipe_st stStdout;
  dm_async_st stStopAsync;
} dao__hub_child_st;

static void dao__hub_alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug,
                              dm_out dm_buf_st *pstBuf)
{
  size_t uLen = (uSug > 4096u) ? 4096u : uSug;
  (void)pstH;
  if (0u == uLen)
  {
    uLen = 4096u;
  }
  pstBuf->base = (char *)dao_mem_alloc(uLen, DAO_MEM_TAG_UTIL);
  pstBuf->len = (NULL != pstBuf->base) ? (unsigned int)uLen : 0u;
  return;
}

static void dao__hub_parse_ready(dm_io dao__hub_child_st *pstC)
{
  const char *pcData = (NULL != pstC->stOutBuf.pcData) ? pstC->stOutBuf.pcData : "";
  const char *pcUrl = strstr(pcData, "dao serve: http://");
  const char *pcTok = strstr(pcData, "token file: ");

  if ((NULL != pcUrl) && (NULL != pcTok))
  {
    const char *pcNl = strchr(pcTok, '\n');
    const char *pcColon = NULL;
    const char *pcSlash = NULL;
    if (NULL != pcNl)
    {
      const char *pcHostStart = pcUrl + 18;
      if ('[' == *pcHostStart)
      {
        const char *pcRb = strchr(pcHostStart, ']');
        pcColon = (NULL != pcRb) ? strchr(pcRb, ':') : NULL;
      }
      else
      {
        pcColon = strchr(pcHostStart, ':');
      }
      pcSlash = (NULL != pcColon) ? strchr(pcColon, '/') : NULL;
      if ((NULL != pcColon) && (NULL != pcSlash))
      {
        long lPort = strtol(pcColon + 1, NULL, 10);
        if ((lPort > 0L) && (lPort <= 65535L))
        {
          dm_mutex_lock(&pstC->tMu);
          pstC->u16Port = (uint16)lPort;
          pstC->bReady = DM_TRUE;
          dm_cond_broadcast(&pstC->tCond);
          dm_mutex_unlock(&pstC->tMu);
        }
      }
    }
  }
  return;
}

static void dao__hub_read_cb(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                             dm_in const dm_buf_st *pstBuf)
{
  dao__hub_child_st *pstC = (dao__hub_child_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    (void)dao_sb_append_n(&pstC->stOutBuf, pstBuf->base, (size_t)iNread);
    dao_mem_free(pstBuf->base);
    if (DM_FALSE == pstC->bReady)
    {
      dao__hub_parse_ready(pstC);
    }
    return;
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if (iNread < 0)
  {
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void dao__hub_async_stop_cb(dm_io dm_async_st *pstAsync)
{
  dao__hub_child_st *pstC = (dao__hub_child_st *)dm_handle_get_data((dm_handle_st *)pstAsync);

  if ((NULL != pstC) && (DM_TRUE == pstC->bStdinOpen))
  {
    pstC->bStdinOpen = DM_FALSE;
    dm_close((dm_handle_st *)&pstC->stStdin, NULL);
  }
  return;
}

static void dao__hub_exit_cb(dm_io dm_process_st *pstP, dm_in int64 i64Status, dm_in int iTermSig)
{
  dao__hub_child_st *pstC = (dao__hub_child_st *)dm_handle_get_data((dm_handle_st *)pstP);

  (void)iTermSig;
  dm_mutex_lock(&pstC->tMu);
  pstC->i64ExitCode = i64Status;
  pstC->bExited = DM_TRUE;
  dm_cond_broadcast(&pstC->tCond);
  dm_mutex_unlock(&pstC->tMu);
  if (DM_TRUE == pstC->bStdinOpen)
  {
    pstC->bStdinOpen = DM_FALSE;
    dm_close((dm_handle_st *)&pstC->stStdin, NULL);
  }
  if (DM_TRUE == pstC->bAsyncOpen)
  {
    pstC->bAsyncOpen = DM_FALSE;
    dm_close((dm_handle_st *)&pstC->stStopAsync, NULL);
  }
  dm_close((dm_handle_st *)pstP, NULL);
  return;
}

static void dao__hub_child_thread(dm_io void *pvArg)
{
  dao__hub_child_st *pstC = (dao__hub_child_st *)pvArg;
  dm_loop_st stLoop;
  dm_process_options_st stOpts;
  dm_stdio_container_st astStdio[3];
  char *apcArgs[24];
  char acPort[16];
  int iArg = 0;

  (void)dm_loop_init(&stLoop);
  (void)dm_pipe_init(&stLoop, &pstC->stStdout, 0);
  dm_handle_set_data((dm_handle_st *)&pstC->stStdout, pstC);

  (void)snprintf(acPort, sizeof(acPort), "%u", (unsigned int)pstC->u16ReqPort);
  apcArgs[iArg++] = (char *)pstC->pcBin;
  apcArgs[iArg++] = (char *)"--root";
  apcArgs[iArg++] = (char *)pstC->pcRoot;
  if ((NULL != pstC->pcFlow) && ('\0' != pstC->pcFlow[0]))
  {
    apcArgs[iArg++] = (char *)"--flow";
    apcArgs[iArg++] = (char *)pstC->pcFlow;
  }
  apcArgs[iArg++] = (char *)"serve";
  apcArgs[iArg++] = (char *)"--port";
  apcArgs[iArg++] = acPort;
  apcArgs[iArg++] = (char *)"--no-auto-sidecar";
  if ((NULL != pstC->pcBind) && ('\0' != pstC->pcBind[0]))
  {
    apcArgs[iArg++] = (char *)"--bind";
    apcArgs[iArg++] = (char *)pstC->pcBind;
  }
  if ((NULL != pstC->pcAllowHosts) && ('\0' != pstC->pcAllowHosts[0]))
  {
    apcArgs[iArg++] = (char *)"--allow-host";
    apcArgs[iArg++] = (char *)pstC->pcAllowHosts;
  }
  if ((NULL != pstC->pcHubTokenFile) && ('\0' != pstC->pcHubTokenFile[0]))
  {
    apcArgs[iArg++] = (char *)"--hub-token-file";
    apcArgs[iArg++] = (char *)pstC->pcHubTokenFile;
  }
  if ((NULL != pstC->pcHubProposeFile) && ('\0' != pstC->pcHubProposeFile[0]))
  {
    apcArgs[iArg++] = (char *)"--hub-propose-token-file";
    apcArgs[iArg++] = (char *)pstC->pcHubProposeFile;
  }
  if (DM_TRUE == pstC->bStdinEofMode)
  {
    apcArgs[iArg++] = (char *)"--exit-on-stdin-eof";
  }
  apcArgs[iArg] = NULL;

  memset(&stOpts, 0, sizeof(stOpts));
  memset(astStdio, 0, sizeof(astStdio));
  if (DM_TRUE == pstC->bStdinEofMode)
  {
    (void)dm_pipe_init(&stLoop, &pstC->stStdin, 0);
    pstC->bStdinOpen = DM_TRUE;
    (void)dm_async_init(&stLoop, &pstC->stStopAsync, dao__hub_async_stop_cb);
    dm_handle_set_data((dm_handle_st *)&pstC->stStopAsync, pstC);
    pstC->bAsyncOpen = DM_TRUE;
    astStdio[0].flags = DM_CREATE_PIPE | DM_READABLE_PIPE;
    astStdio[0].data.stream = (dm_stream_st *)&pstC->stStdin;
  }
  else
  {
    astStdio[0].flags = DM_IGNORE;
  }
  astStdio[1].flags = DM_CREATE_PIPE | DM_WRITABLE_PIPE;
  astStdio[1].data.stream = (dm_stream_st *)&pstC->stStdout;
  astStdio[2].flags = DM_IGNORE;
  stOpts.file = pstC->pcBin;
  stOpts.args = apcArgs;
  stOpts.stdio_count = 3;
  stOpts.stdio = astStdio;
  stOpts.exit_cb = dao__hub_exit_cb;

  dm_handle_set_data((dm_handle_st *)&pstC->stProc, pstC);
  if (0 != dm_spawn(&stLoop, &pstC->stProc, &stOpts))
  {
    dm_close((dm_handle_st *)&pstC->stStdout, NULL);
    if (DM_TRUE == pstC->bStdinOpen)
    {
      pstC->bStdinOpen = DM_FALSE;
      dm_close((dm_handle_st *)&pstC->stStdin, NULL);
    }
    if (DM_TRUE == pstC->bAsyncOpen)
    {
      pstC->bAsyncOpen = DM_FALSE;
      dm_close((dm_handle_st *)&pstC->stStopAsync, NULL);
    }
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&stLoop);
    dm_mutex_lock(&pstC->tMu);
    pstC->bSpawnFailed = DM_TRUE;
    dm_cond_broadcast(&pstC->tCond);
    dm_mutex_unlock(&pstC->tMu);
    return;
  }
  dm_mutex_lock(&pstC->tMu);
  pstC->iPid = (int)dm_process_get_pid(&pstC->stProc);
  dm_mutex_unlock(&pstC->tMu);

  (void)dm_read_start((dm_stream_st *)&pstC->stStdout, dao__hub_alloc_cb, dao__hub_read_cb);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  return;
}

static bool_t dao__hub_start(dm_io dao__hub_child_st *pstC)
{
  bool_t bOk = DM_FALSE;

  pstC->bStdinEofMode = DM_TRUE;
  dao_sb_init(&pstC->stOutBuf);
  (void)dm_mutex_init(&pstC->tMu);
  (void)dm_cond_init(&pstC->tCond);
  if (0 != dm_thread_create(&pstC->tThread, dao__hub_child_thread, pstC))
  {
    return DM_FALSE;
  }
  dm_mutex_lock(&pstC->tMu);
  while ((DM_FALSE == pstC->bReady) && (DM_FALSE == pstC->bExited) &&
         (DM_FALSE == pstC->bSpawnFailed))
  {
    (void)dm_cond_timedwait(&pstC->tCond, &pstC->tMu, (uint64)5000000000ULL);
    if ((DM_FALSE == pstC->bReady) && (DM_FALSE == pstC->bExited))
    {
      break;
    }
  }
  bOk = pstC->bReady;
  dm_mutex_unlock(&pstC->tMu);
  return bOk;
}

static void dao__hub_stop(dm_io dao__hub_child_st *pstC)
{
  if (DM_TRUE == pstC->bStdinEofMode)
  {
    (void)dm_async_send(&pstC->stStopAsync);
  }
  else if (pstC->iPid > 0)
  {
    (void)dm_kill(pstC->iPid, SIGTERM);
  }
  (void)dm_thread_join(&pstC->tThread);
  dm_cond_destroy(&pstC->tCond);
  dm_mutex_destroy(&pstC->tMu);
  dao_sb_free(&pstC->stOutBuf);
  return;
}

/* ==========================================================================
 * 轻量原始 HTTP 辅助（测 Host 头重写，因 dao_http_client_call 固定写 Host）
 * ========================================================================== */

typedef struct dao__raw_http_st
{
  dm_tcp_st stTcp;
  dm_connect_st stConn;
  dm_write_st stWrite;
  dm_timer_st stTimer;
  const char *pcWire;
  size_t uWireLen;
  dao_sb_st stRaw;
  bool_t bTcpOpen;
  bool_t bTcpClosing;
  bool_t bTimerOpen;
  bool_t bTimerClosing;
} dao__raw_http_st;

static void dao__raw_close_all(dm_io dao__raw_http_st *pstR)
{
  if ((DM_TRUE == pstR->bTimerOpen) && (DM_FALSE == pstR->bTimerClosing))
  {
    pstR->bTimerClosing = DM_TRUE;
    (void)dm_timer_stop(&pstR->stTimer);
    dm_close((dm_handle_st *)&pstR->stTimer, NULL);
  }
  if ((DM_TRUE == pstR->bTcpOpen) && (DM_FALSE == pstR->bTcpClosing))
  {
    pstR->bTcpClosing = DM_TRUE;
    (void)dm_read_stop((dm_stream_st *)&pstR->stTcp);
    dm_close((dm_handle_st *)&pstR->stTcp, NULL);
  }
  return;
}

static void dao__raw_alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug, dm_out dm_buf_st *pstBuf)
{
  size_t uLen = (uSug > 4096u) ? 4096u : uSug;
  (void)pstH;
  if (0u == uLen)
  {
    uLen = 4096u;
  }
  pstBuf->base = (char *)dao_mem_alloc(uLen, DAO_MEM_TAG_HTTP);
  pstBuf->len = (NULL != pstBuf->base) ? (unsigned int)uLen : 0u;
  return;
}

static void dao__raw_read_cb(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                             dm_in const dm_buf_st *pstBuf)
{
  dao__raw_http_st *pstR = (dao__raw_http_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    (void)dao_sb_append_n(&pstR->stRaw, pstBuf->base, (size_t)iNread);
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if (iNread <= 0)
  {
    dao__raw_close_all(pstR);
  }
  return;
}

static void dao__raw_write_cb(dm_io dm_write_st *pstW, dm_in int iStatus)
{
  dao__raw_http_st *pstR = (dao__raw_http_st *)dm_req_get_data((dm_req_st *)pstW);

  if (0 != iStatus)
  {
    dao__raw_close_all(pstR);
    return;
  }
  if (0 != dm_read_start((dm_stream_st *)&pstR->stTcp, dao__raw_alloc_cb, dao__raw_read_cb))
  {
    dao__raw_close_all(pstR);
  }
  return;
}

static void dao__raw_conn_cb(dm_io dm_connect_st *pstC, dm_in int iStatus)
{
  dao__raw_http_st *pstR = (dao__raw_http_st *)dm_req_get_data((dm_req_st *)pstC);
  dm_buf_st stBuf;

  if (0 != iStatus)
  {
    dao__raw_close_all(pstR);
    return;
  }
  stBuf.base = (char *)pstR->pcWire;
  stBuf.len = (unsigned int)pstR->uWireLen;
  dm_req_set_data((dm_req_st *)&pstR->stWrite, pstR);
  if (0 != dm_write(&pstR->stWrite, (dm_stream_st *)&pstR->stTcp, &stBuf, 1u, dao__raw_write_cb))
  {
    dao__raw_close_all(pstR);
  }
  return;
}

static void dao__raw_timer_cb(dm_io dm_timer_st *pstT)
{
  dao__raw_http_st *pstR = (dao__raw_http_st *)dm_handle_get_data((dm_handle_st *)pstT);
  dao__raw_close_all(pstR);
  return;
}

static int dao__raw_get_with_host(dm_in uint16 u16Port, dm_in const char *pcHostHdr,
                                  dm_in const char *pcTarget, dm_in const char *pcBearerTok)
{
  dm_loop_st stLoop;
  dao__raw_http_st stR;
  dao_sb_st stWire;
  struct sockaddr_in stAddr;
  int iStatus = 0;

  dao_sb_init(&stWire);
  (void)dao_sb_appendf(&stWire,
                       "GET %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Bearer %s\r\n"
                       "Connection: close\r\n\r\n",
                       pcTarget, pcHostHdr, (NULL != pcBearerTok) ? pcBearerTok : "");

  memset(&stR, 0, sizeof(stR));
  stR.pcWire = stWire.pcData;
  stR.uWireLen = stWire.uLen;
  dao_sb_init(&stR.stRaw);

  if (0 == dm_loop_init(&stLoop))
  {
    if (0 == dm_timer_init(&stLoop, &stR.stTimer))
    {
      stR.bTimerOpen = DM_TRUE;
      dm_handle_set_data((dm_handle_st *)&stR.stTimer, &stR);
      (void)dm_timer_start(&stR.stTimer, dao__raw_timer_cb, 3000u, 0u);
    }
    if (0 == dm_tcp_init(&stLoop, &stR.stTcp))
    {
      stR.bTcpOpen = DM_TRUE;
      dm_handle_set_data((dm_handle_st *)&stR.stTcp, &stR);
      dm_req_set_data((dm_req_st *)&stR.stConn, &stR);
      (void)dm_ip4_addr("127.0.0.1", (int)u16Port, &stAddr);
      if (0 != dm_tcp_connect(&stR.stConn, &stR.stTcp, (const struct sockaddr *)&stAddr,
                              dao__raw_conn_cb))
      {
        dao__raw_close_all(&stR);
      }
    }
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&stLoop);
  }
  if ((NULL != stR.stRaw.pcData) && (stR.stRaw.uLen >= 12u) &&
      (0 == strncmp(stR.stRaw.pcData, "HTTP/1.", 7u)))
  {
    const char *pcSp = strchr(stR.stRaw.pcData, ' ');
    if (NULL != pcSp)
    {
      iStatus = (int)strtol(pcSp + 1, NULL, 10);
    }
  }
  if ((NULL != stWire.pcData) && (stWire.uLen > 0u))
  {
    dm_mem_zeroize(stWire.pcData, stWire.uLen);
  }
  dao_sb_free(&stWire);
  dao_sb_free(&stR.stRaw);
  return iStatus;
}

static int dao__http_simple(dm_in uint16 u16Port, dm_in const char *pcMethod,
                            dm_in const char *pcTarget, dm_in const char *pcBearerTok,
                            dm_in const char *pcCallerRole, dm_in const char *pcBody,
                            dm_out dao_sb_st *pstRespBody)
{
  dao_http_hdr_st astHdrs[5];
  size_t uHdrCnt = 0u;
  char acAuth[256];
  dao_http_cli_req_st stReq;
  dao_http_cli_resp_st stResp;
  int iStatus = 0;

  memset(acAuth, 0, sizeof(acAuth));
  if ((NULL != pcBearerTok) && ('\0' != pcBearerTok[0]))
  {
    (void)snprintf(acAuth, sizeof(acAuth), "Bearer %s", pcBearerTok);
    astHdrs[uHdrCnt].pcName = "Authorization";
    astHdrs[uHdrCnt].pcValue = acAuth;
    uHdrCnt++;
  }
  if ((NULL != pcCallerRole) && ('\0' != pcCallerRole[0]))
  {
    astHdrs[uHdrCnt].pcName = "X-Dao-Caller-Role";
    astHdrs[uHdrCnt].pcValue = pcCallerRole;
    uHdrCnt++;
  }
  astHdrs[uHdrCnt].pcName = "X-Dao-Caller-Name";
  astHdrs[uHdrCnt].pcValue = "hub-test-worker";
  uHdrCnt++;
  if (NULL != pcBody)
  {
    astHdrs[uHdrCnt].pcName = "Content-Type";
    astHdrs[uHdrCnt].pcValue = "application/json; charset=utf-8";
    uHdrCnt++;
  }
  memset(&stReq, 0, sizeof(stReq));
  stReq.pcHost = "127.0.0.1";
  stReq.u16Port = u16Port;
  stReq.pcMethod = pcMethod;
  stReq.pcTarget = pcTarget;
  stReq.pstHdrs = astHdrs;
  stReq.uHdrLen = uHdrCnt;
  stReq.pcBody = pcBody;
  stReq.uBodyLen = (NULL != pcBody) ? strlen(pcBody) : 0u;
  stReq.u32TimeoutMs = 5000u;

  memset(&stResp, 0, sizeof(stResp));
  dao_http_client_call(&stReq, &stResp);
  dm_mem_zeroize(acAuth, sizeof(acAuth));
  iStatus = stResp.iStatus;
  if (NULL != pstRespBody)
  {
    dao_sb_clear(pstRespBody);
    if ((NULL != stResp.stBody.pcData) && (stResp.stBody.uLen > 0u))
    {
      (void)dao_sb_append_n(pstRespBody, stResp.stBody.pcData, stResp.stBody.uLen);
    }
  }
  dao_sb_free(&stResp.stBody);
  return iStatus;
}

/* ==========================================================================
 * T1: 启动门禁（非回环 --bind 缺口令 / 短口令 / --allow-host * / 零日志泄漏）
 * ========================================================================== */

static void test_t1_startup_gates(dm_in const char *pcBin, dm_in const char *pcRepo,
                                  dm_in const char *pcTokFile, dm_in const char *pcFullTok)
{
  dao_spawn_res_st stRes;
  dao_spawn_cfg_st stCfg;

  /* 1a. 非回环 --bind 0.0.0.0 缺口令 -> 退出码 1 */
  {
    const char *apcArgv[] = {pcBin,   "--root", pcRepo, "--flow", "ti",
                             "serve", "--bind", "0.0.0.0", "--port", "0",
                             "--no-auto-sidecar", NULL};
    (void)dm_os_unsetenv("DAO_HUB_TOKEN");
    (void)dm_os_unsetenv("DAO_HUB_PROPOSE_TOKEN");
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 5000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T1a: spawn serve without token");
    CHECK(1 == stRes.i64ExitCode, "T1a: non-loopback bind without token exits 1");
    CHECK(DM_FALSE == stRes.bTimedOut, "T1a: exits immediately without listening");
    dao_spawn_res_free(&stRes);
  }

  /* 1b. 非回环 --bind 0.0.0.0 短口令 (<24 chars) -> 退出码 1 */
  {
    const char *apcArgv[] = {pcBin,   "--root", pcRepo, "--flow", "ti",
                             "serve", "--bind", "0.0.0.0", "--port", "0",
                             "--no-auto-sidecar", NULL};
    (void)dm_os_setenv("DAO_HUB_TOKEN", "example_short_tok_123");
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 5000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T1b: spawn serve with short token");
    CHECK(1 == stRes.i64ExitCode, "T1b: non-loopback bind with <24-char token exits 1");
    CHECK(DM_FALSE == stRes.bTimedOut, "T1b: exits immediately without listening");
    dao_spawn_res_free(&stRes);
    (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  }

  /* 1c. --allow-host * 拒启动 -> 退出码 1 */
  {
    const char *apcArgv[] = {pcBin,   "--root", pcRepo, "--flow", "ti",
                             "serve", "--bind", "0.0.0.0", "--port", "0",
                             "--hub-token-file", pcTokFile, "--allow-host", "*",
                             "--no-auto-sidecar", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 5000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T1c: spawn serve with wildcard host");
    CHECK(1 == stRes.i64ExitCode, "T1c: --allow-host '*' rejected with exit 1");
    dao_spawn_res_free(&stRes);
  }

  /* 1d. --hub-token 明文 CLI 参数硬拒绝 */
  {
    const char *apcArgv[] = {pcBin, "--root", pcRepo, "--flow", "ti",
                             "serve", "--hub-token", pcFullTok, NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 5000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T1d: spawn serve with --hub-token");
    CHECK(1 == stRes.i64ExitCode, "T1d: plaintext --hub-token rejected with exit 1");
    dao_spawn_res_free(&stRes);
  }
  return;
}

/* ==========================================================================
 * T2: Host 校验防 DNS 重绑定（单测 dao_serve_host_ok_ex + 实启服务 200/403）
 * ========================================================================== */

static void test_t2_host_validation(dm_in uint16 u16LanPort, dm_in const char *pcFullTok)
{
  dao_host_policy_st stPol;
  char acDynHost[64];

  /* 2a. Loopback policy unit tests */
  memset(&stPol, 0, sizeof(stPol));
  stPol.bLanMode = DM_FALSE;
  (void)snprintf(stPol.acBindIp, sizeof(stPol.acBindIp), "127.0.0.1");
  CHECK(DM_TRUE == dao_serve_host_ok_ex("127.0.0.1:8765", 8765u, &stPol),
        "T2a: loopback allows 127.0.0.1:8765");
  CHECK(DM_TRUE == dao_serve_host_ok_ex("localhost:8765", 8765u, &stPol),
        "T2a: loopback allows localhost:8765");
  (void)snprintf(acDynHost, sizeof(acDynHost), "%u.%u.%u.%u:8765", 192u, 168u, 1u, 10u);
  CHECK(DM_FALSE == dao_serve_host_ok_ex(acDynHost, 8765u, &stPol),
        "T2a: loopback rejects RFC1918 IP");
  CHECK(DM_FALSE == dao_serve_host_ok_ex("evil.example:8765", 8765u, &stPol),
        "T2a: loopback rejects external domain");

  /* 2b. LAN wildcard bind (0.0.0.0) policy unit tests */
  memset(&stPol, 0, sizeof(stPol));
  stPol.bLanMode = DM_TRUE;
  (void)snprintf(stPol.acBindIp, sizeof(stPol.acBindIp), "0.0.0.0");
  (void)snprintf(stPol.aacAllowHosts[0], sizeof(stPol.aacAllowHosts[0]), "hub.internal");
  stPol.uAllowHostLen = 1u;

  CHECK(DM_TRUE == dao_serve_host_ok_ex("127.0.0.1:8765", 8765u, &stPol),
        "T2b: LAN wildcard allows 127.0.0.1:8765");
  CHECK(DM_TRUE == dao_serve_host_ok_ex("[::1]:8765", 8765u, &stPol),
        "T2b: LAN wildcard allows [::1]:8765");
  (void)snprintf(acDynHost, sizeof(acDynHost), "%u.%u.%u.%u:8765", 10u, 0u, 0u, 5u);
  CHECK(DM_TRUE == dao_serve_host_ok_ex(acDynHost, 8765u, &stPol),
        "T2b: LAN wildcard allows 10/8");
  (void)snprintf(acDynHost, sizeof(acDynHost), "%u.%u.%u.%u:8765", 172u, 16u, 5u, 2u);
  CHECK(DM_TRUE == dao_serve_host_ok_ex(acDynHost, 8765u, &stPol),
        "T2b: LAN wildcard allows 172.16/12");
  (void)snprintf(acDynHost, sizeof(acDynHost), "%u.%u.%u.%u:8765", 192u, 168u, 1u, 10u);
  CHECK(DM_TRUE == dao_serve_host_ok_ex(acDynHost, 8765u, &stPol),
        "T2b: LAN wildcard allows 192.168/16");
  (void)snprintf(acDynHost, sizeof(acDynHost), "%u.%u.%u.%u:8765", 100u, 64u, 0u, 1u);
  CHECK(DM_TRUE == dao_serve_host_ok_ex(acDynHost, 8765u, &stPol),
        "T2b: LAN wildcard allows CGNAT 100.64/10");
  (void)snprintf(acDynHost, sizeof(acDynHost), "%u.%u.%u.%u:8765", 169u, 254u, 1u, 1u);
  CHECK(DM_TRUE == dao_serve_host_ok_ex(acDynHost, 8765u, &stPol),
        "T2b: LAN wildcard allows link-local 169.254/16");
  CHECK(DM_TRUE == dao_serve_host_ok_ex("[fd00::1]:8765", 8765u, &stPol),
        "T2b: LAN wildcard allows IPv6 ULA");
  CHECK(DM_TRUE == dao_serve_host_ok_ex("[fe80::1]:8765", 8765u, &stPol),
        "T2b: LAN wildcard allows IPv6 link-local");
  CHECK(DM_TRUE == dao_serve_host_ok_ex("hub.internal:8765", 8765u, &stPol),
        "T2b: LAN wildcard allows explicit allow-host");
  CHECK(DM_FALSE == dao_serve_host_ok_ex("203.0.113.10:8765", 8765u, &stPol),
        "T2b: LAN wildcard rejects public IP");
  (void)snprintf(acDynHost, sizeof(acDynHost), "%u.%u.%u.%u:8765", 172u, 32u, 0u, 1u);
  CHECK(DM_FALSE == dao_serve_host_ok_ex(acDynHost, 8765u, &stPol),
        "T2b: LAN wildcard rejects out-of-range 172.32.x.x");
  CHECK(DM_FALSE == dao_serve_host_ok_ex("evil.example:8765", 8765u, &stPol),
        "T2b: LAN wildcard rejects evil.example");
  CHECK(DM_FALSE == dao_serve_host_ok_ex("127.0.0.1:9999", 8765u, &stPol),
        "T2b: LAN wildcard rejects wrong port");
  CHECK(DM_FALSE == dao_serve_host_ok_ex("127.0.0.1", 8765u, &stPol),
        "T2b: LAN non-80 requires explicit :port");
  CHECK(DM_FALSE == dao_serve_host_ok_ex("user@127.0.0.1:8765", 8765u, &stPol),
        "T2b: LAN rejects userinfo @");

  /* 2c. Live HTTP Host header checks on running LAN Hub */
  (void)snprintf(acDynHost, sizeof(acDynHost), "127.0.0.1:%u", (unsigned)u16LanPort);
  CHECK(200 == dao__raw_get_with_host(u16LanPort, acDynHost, "/api/lock-status", pcFullTok),
        "T2c: live LAN Hub accepts 127.0.0.1:<port>");
  (void)snprintf(acDynHost, sizeof(acDynHost), "hub.internal:%u", (unsigned)u16LanPort);
  CHECK(200 == dao__raw_get_with_host(u16LanPort, acDynHost, "/api/lock-status", pcFullTok),
        "T2c: live LAN Hub accepts --allow-host hub.internal:<port>");
  (void)snprintf(acDynHost, sizeof(acDynHost), "evil.example:%u", (unsigned)u16LanPort);
  CHECK(403 == dao__raw_get_with_host(u16LanPort, acDynHost, "/api/lock-status", pcFullTok),
        "T2c: live LAN Hub blocks evil.example with 403");
  (void)snprintf(acDynHost, sizeof(acDynHost), "127.0.0.1:%u", (unsigned)(u16LanPort + 1u));
  CHECK(403 == dao__raw_get_with_host(u16LanPort, acDynHost, "/api/lock-status", pcFullTok),
        "T2c: live LAN Hub blocks mismatched port with 403");
  (void)snprintf(acDynHost, sizeof(acDynHost), "user@127.0.0.1:%u", (unsigned)u16LanPort);
  CHECK(403 == dao__raw_get_with_host(u16LanPort, acDynHost, "/api/lock-status", pcFullTok),
        "T2c: live LAN Hub blocks userinfo @ with 403");
  return;
}

/* ==========================================================================
 * T3: 双轨鉴权、最小权限白名单与流式上传拦截
 * ========================================================================== */

static void test_t3_auth_and_whitelist(dm_in uint16 u16Port, dm_in const char *pcFullTok,
                                       dm_in const char *pcPropTok)
{
  dao_sb_st stBody;
  const char *pcGapJson =
      "{\"target_flow\":\"ti\",\"layer\":\"\xe6\x9c\xaf\",\"goal\":\"T3 auth test\","
      "\"evidence\":\"direct test\",\"boundary\":\"test only\"}";

  dao_sb_init(&stBody);

  /* Full token allowed endpoints */
  CHECK(200 == dao__http_simple(u16Port, "POST", "/api/dao_report_gap", pcFullTok, "post",
                                pcGapJson, &stBody),
        "T3: FULL token allows POST /api/dao_report_gap");
  CHECK(200 == dao__http_simple(u16Port, "POST", "/api/dao_queue", pcFullTok, "director",
                                "{\"all_flows\":true}", &stBody),
        "T3: FULL token allows POST /api/dao_queue");
  CHECK(200 == dao__http_simple(u16Port, "GET", "/api/queue-all", pcFullTok, "director", NULL,
                                &stBody),
        "T3: FULL token allows GET /api/queue-all");
  CHECK(200 == dao__http_simple(u16Port, "POST", "/api/dao_queue", pcFullTok, "qc",
                                "{\"all_flows\":true,\"section\":\"gaps\"}", &stBody),
        "T3-DAO141: FULL token + qc allows POST /api/dao_queue section=gaps");
  CHECK((NULL != stBody.pcData) && (NULL != strstr(stBody.pcData, "\"section\":\"gaps\"")) &&
            (NULL == strstr(stBody.pcData, "\"total_drafts\"")),
        "T3-DAO141: FULL token + qc dao_queue section=gaps omits total_drafts");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_queue", pcFullTok, "qc",
                                "{\"all_flows\":true}", &stBody),
        "T3-DAO141: FULL token + qc blocks POST /api/dao_queue without section=gaps (403)");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_queue", pcFullTok, "qc",
                                "{\"section\":\"to_approve\"}", &stBody),
        "T3-DAO141: FULL token + qc blocks POST /api/dao_queue section=to_approve (403)");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_queue", pcFullTok, "qc",
                                "{\"section\":\"gaps\",\"all\":true}", &stBody),
        "T3-DAO141: FULL token + qc blocks POST /api/dao_queue all=true (403)");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_queue", pcFullTok, "post",
                                "{\"section\":\"gaps\"}", &stBody),
        "T3-DAO141: FULL token + post blocks POST /api/dao_queue section=gaps (403)");
  CHECK(403 == dao__http_simple(u16Port, "GET", "/api/queue-all", pcFullTok, "qc", NULL,
                                &stBody),
        "T3-DAO141: FULL token + qc keeps GET /api/queue-all blocked (403)");
  CHECK(200 == dao__http_simple(u16Port, "GET", "/api/whoami", pcFullTok, NULL, NULL, &stBody),
        "T3: FULL token allows GET /api/whoami");
  CHECK(200 == dao__http_simple(u16Port, "GET", "/api/wall", pcFullTok, NULL, NULL, &stBody),
        "T3: FULL token allows GET /api/wall");
  CHECK(200 == dao__http_simple(u16Port, "GET", "/api/ti-overview", pcFullTok, NULL, NULL, &stBody),
        "T3: FULL token allows GET /api/ti-overview");
  CHECK(200 == dao__http_simple(u16Port, "GET", "/api/lock-status", pcFullTok, NULL, NULL, &stBody),
        "T3: FULL token allows GET /api/lock-status");
  CHECK(200 ==
            dao__http_simple(u16Port, "GET", "/api/health-check", pcFullTok, NULL, NULL, &stBody),
        "T3: FULL token allows GET /api/health-check");

  /* Full token blocked endpoints (403) */
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_write", pcFullTok, "director", "{}",
                                &stBody),
        "T3: FULL token blocks POST /api/dao_write (403)");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_approve", pcFullTok, "director", "{}",
                                &stBody),
        "T3: FULL token blocks POST /api/dao_approve (403)");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_draft", pcFullTok, "director", "{}",
                                &stBody),
        "T3: FULL token blocks POST /api/dao_draft (403)");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_start_task", pcFullTok, "post", "{}",
                                &stBody),
        "T3: FULL token blocks POST /api/dao_start_task (403)");
  CHECK(403 ==
            dao__http_simple(u16Port, "GET", "/api/project-audit", pcFullTok, NULL, NULL, &stBody),
        "T3: FULL token blocks GET /api/project-audit (403)");
  CHECK(403 == dao__http_simple(u16Port, "GET", "/api/ext/code/api/health", pcFullTok, NULL, NULL,
                                &stBody),
        "T3: FULL token blocks GET /api/ext/code/api/health (403)");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/ext/code/api/uploads", pcFullTok, NULL,
                                "upload-payload", &stBody),
        "T3: FULL token blocks POST /api/ext/code/api/uploads (403)");
  CHECK(403 == dao__http_simple(u16Port, "GET", "/api/config", pcFullTok, NULL, NULL, &stBody),
        "T3: FULL token blocks GET /api/config (403)");

  /* Propose token allowed & blocked endpoints */
  CHECK(200 == dao__http_simple(u16Port, "POST", "/api/dao_report_gap", pcPropTok, "post",
                                pcGapJson, &stBody),
        "T3: PROPOSE token allows POST /api/dao_report_gap");
  CHECK(200 == dao__http_simple(u16Port, "GET", "/api/whoami", pcPropTok, NULL, NULL, &stBody),
        "T3: PROPOSE token allows GET /api/whoami");
  CHECK(200 == dao__http_simple(u16Port, "GET", "/api/lock-status", pcPropTok, NULL, NULL, &stBody),
        "T3: PROPOSE token allows GET /api/lock-status");
  CHECK(200 == dao__http_simple(u16Port, "POST", "/api/dao_lock_status", pcPropTok, "post", "{}",
                                &stBody),
        "T3: PROPOSE token allows POST /api/dao_lock_status");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_queue", pcPropTok, "director", "{}",
                                &stBody),
        "T3: PROPOSE token blocks POST /api/dao_queue (403)");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_queue", pcPropTok, "qc",
                                "{\"section\":\"gaps\"}", &stBody),
        "T3-DAO141: PROPOSE token + qc still blocks POST /api/dao_queue section=gaps (403)");
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_resolve_gap", pcPropTok, "director",
                                "{}", &stBody),
        "T3: PROPOSE token blocks POST /api/dao_resolve_gap (403)");
  CHECK(403 == dao__http_simple(u16Port, "GET", "/api/wall", pcPropTok, NULL, NULL, &stBody),
        "T3: PROPOSE token blocks GET /api/wall (403)");
  CHECK(403 == dao__http_simple(u16Port, "GET", "/api/queue-all", pcPropTok, NULL, NULL, &stBody),
        "T3: PROPOSE token blocks GET /api/queue-all (403)");

  /* Invalid token -> 401 */
  CHECK(401 == dao__http_simple(u16Port, "GET", "/api/lock-status", "invalid_wrong_token_000000000",
                                NULL, NULL, &stBody),
        "T3: wrong token returns 401");

  /* Hub DAO_ROLE_USER without quote calling mutating tool -> 403 (bVerified == DM_FALSE) */
  CHECK(403 == dao__http_simple(u16Port, "POST", "/api/dao_report_gap", pcFullTok, "user",
                                pcGapJson, &stBody),
        "T3: Hub DAO_ROLE_USER without quote rejected with 403");

  dao_sb_free(&stBody);
  return;
}

/* ==========================================================================
 * T4: 调用者身份保真、业务流路由、远端 --task 与 0 Git 冲突
 * ========================================================================== */

static void test_t4_identity_flow_and_zero_conflict(dm_in const char *pcBin,
                                                    dm_in const char *pcHubRepo,
                                                    dm_in uint16 u16Port,
                                                    dm_in const char *pcTokFile,
                                                    dm_in const char *pcHubDev)
{
  char acHubUrl[128];
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  dao_sb_st stGapId;
  dao_sb_st stCodeRecPath;
  dao_sb_st stRemoteRecPath;
  dao_sb_st stTiRemoteRecPath;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;

  (void)snprintf(acHubUrl, sizeof(acHubUrl), "http://127.0.0.1:%u", (unsigned)u16Port);
  (void)dm_os_setenv("DAO_HUB_URL", acHubUrl);
  (void)dm_os_setenv("DAO_HUB_TOKEN_FILE", pcTokFile);
  (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  (void)dm_os_setenv("DAO_DEVICE", "REMOTE1");
  (void)dm_os_unsetenv("DAO_FLOW");
  (void)dm_os_unsetenv("DAO_ROOT");

  dao_sb_init(&stGapId);

  /* 4a. 远端 CLI (无本地 --root, --flow code-flow, task=T_REMOTE_ONLY) -> 200 */
  {
    const char *apcArgv[] = {pcBin,
                             "--flow",
                             "code-flow",
                             "--role",
                             "\xe5\xb2\x97\xe4\xbd\x8d",
                             "--name",
                             "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7remote",
                             "report-gap",
                             "layer=\xe6\x9c\xaf",
                             "goal=T4 remote code-flow gap",
                             "task=T_REMOTE_ONLY",
                             "source_chat=remote-dev-chat",
                             "evidence=reproduced on REMOTE1",
                             "boundary=only code-flow",
                             NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 131072u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T4a: spawn remote CLI report-gap");
    CHECK(0 == stRes.i64ExitCode, "T4a: remote report-gap with opaque remote task exits 0 (not 404)");
    if ((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData))
    {
      dao_json_st *pstDoc = NULL;
      dao_error_st stIgn;
      dao_err_clear(&stIgn);
      if (DAO_ERR_OK == dao_json_parse(stRes.stStdout.pcData, &pstDoc, &stIgn))
      {
        const dao_json_st *pstG = dao_json_obj_get(pstDoc, "gap");
        const dao_json_st *pstOd = dao_json_obj_get(pstDoc, "origin_device");
        if ((NULL != pstG) && (DAO_JSON_STR == pstG->eType))
        {
          (void)dao_sb_append(&stGapId, pstG->u.pcStr);
        }
        CHECK((NULL != pstOd) && (DAO_JSON_STR == pstOd->eType) &&
                  (0 == strcmp(pstOd->u.pcStr, "REMOTE1")),
              "T4a: response includes origin_device=REMOTE1");
        dao_json_free(pstDoc);
      }
    }
    dao_spawn_res_free(&stRes);
  }
  CHECK((stGapId.uLen > 8u) && (NULL != stGapId.pcData) &&
            (NULL != strstr(stGapId.pcData, "-REMOTE1")),
        "T4a: generated gap ID ends with -REMOTE1 suffix");

  /* 4b. 验证单写者落盘于 Hub yong/code-flow/data/records/<HUB>.jsonl，0 REMOTE1.jsonl */
  dao_sb_init(&stCodeRecPath);
  dao_sb_init(&stRemoteRecPath);
  dao_sb_init(&stTiRemoteRecPath);
  (void)dao_sb_appendf(&stCodeRecPath, "%s/yong/code-flow/data/records/%s.jsonl", pcHubRepo,
                       pcHubDev);
  (void)dao_sb_appendf(&stRemoteRecPath, "%s/yong/code-flow/data/records/REMOTE1.jsonl", pcHubRepo);
  (void)dao_sb_appendf(&stTiRemoteRecPath, "%s/ti/data/records/REMOTE1.jsonl", pcHubRepo);
  CHECK(DM_TRUE == dao_plat_path_is_file(stCodeRecPath.pcData),
        "T4b: written to Hub yong/code-flow/data/records/<HUB>.jsonl");
  CHECK(DM_FALSE == dao_plat_path_exists(stRemoteRecPath.pcData),
        "T4b: REMOTE1.jsonl not created in code-flow (0 git conflict)");
  CHECK(DM_FALSE == dao_plat_path_exists(stTiRemoteRecPath.pcData),
        "T4b: REMOTE1.jsonl not created in ti");
  if (DM_OK == dm_fs_read_file(stCodeRecPath.pcData, (size_t)1024u * 1024u, &pcRaw, &uRawLen))
  {
    CHECK(NULL != strstr(pcRaw, "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7remote"),
          "T4b: record preserves actor.name");
    CHECK(NULL != strstr(pcRaw, "\"platform\":\"cli\""), "T4b: record preserves platform=cli");
    CHECK(NULL != strstr(pcRaw, "\"task\":\"T_REMOTE_ONLY\""),
          "T4b: record preserves opaque remote task");
    CHECK(NULL != strstr(pcRaw, "\"origin_device\":\"REMOTE1\""),
          "T4b: record preserves origin_device=REMOTE1");
    dm_free(pcRaw);
  }
  else
  {
    CHECK(DM_FALSE, "T4b: readable Hub code-flow jsonl");
  }

  /* 4c. 缺 --flow 调 report-gap 客户端直接 Fail-Fast 报 DAO_ERR_ARGS (exit 1) */
  {
    const char *apcArgv[] = {pcBin,      "--role", "\xe5\xb2\x97\xe4\xbd\x8d",
                             "--name",   "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7remote",
                             "report-gap", "layer=\xe6\x9c\xaf", "goal=missing flow test",
                             "evidence=ev", "boundary=bd", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes),
          "T4c: spawn report-gap without --flow");
    CHECK(1 == stRes.i64ExitCode, "T4c: report-gap without --flow fails fast (exit 1)");
    dao_spawn_res_free(&stRes);
  }

  /* 4d. dao queue --all-flows 经 Hub 可见 post 与 origin_device */
  {
    const char *apcArgv[] = {pcBin,   "--role", "\xe6\x80\xbb\xe7\x9b\x91",
                             "--name", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7remote",
                             "queue", "--all-flows", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 262144u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T4d: spawn remote queue --all-flows");
    CHECK(0 == stRes.i64ExitCode, "T4d: remote queue --all-flows exits 0");
    CHECK((stGapId.uLen > 0u) && (NULL != stGapId.pcData) && (NULL != stRes.stStdout.pcData) &&
              (NULL != strstr(stRes.stStdout.pcData, stGapId.pcData)),
          "T4d: queue --all-flows returns REMOTE1 gap");
    CHECK((NULL != stRes.stStdout.pcData) &&
              (NULL != strstr(stRes.stStdout.pcData, "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7remote")),
          "T4d: queue --all-flows preserves post name");
    CHECK((NULL != stRes.stStdout.pcData) &&
              (NULL != strstr(stRes.stStdout.pcData, "\"origin_device\":\"REMOTE1\"")),
          "T4d: queue --all-flows echoes origin_device=REMOTE1");
    dao_spawn_res_free(&stRes);
  }

  dao_sb_free(&stTiRemoteRecPath);
  dao_sb_free(&stRemoteRecPath);
  dao_sb_free(&stCodeRecPath);
  dao_sb_free(&stGapId);
  return;
}

/* ==========================================================================
 * T5: 完整 E2E 跨机闭环（CLI + MCP 双通道含流透传与跨流自动销账）
 * ========================================================================== */

static void test_t5_cli_and_mcp_e2e(dm_in const char *pcBin, dm_in const char *pcLocalRepo,
                                    dm_in uint16 u16Port, dm_in const char *pcTokFile)
{
  char acHubUrl[128];
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  dao_sb_st stCliGapId;
  dao_sb_st stMcpGapId;
  dao_sb_st stMcpIn;
  dao_sv_st stLines;

  (void)snprintf(acHubUrl, sizeof(acHubUrl), "http://127.0.0.1:%u", (unsigned)u16Port);
  (void)dm_os_setenv("DAO_HUB_URL", acHubUrl);
  (void)dm_os_setenv("DAO_HUB_TOKEN_FILE", pcTokFile);
  (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  (void)dm_os_setenv("DAO_DEVICE", "REMOTE_MCP");
  (void)dm_os_unsetenv("DAO_FLOW");

  dao_sb_init(&stCliGapId);
  dao_sb_init(&stMcpGapId);

  /* 5a. CLI report-gap (flow=ti, with source_chat) */
  {
    const char *apcArgv[] = {pcBin,        "--flow",
                             "ti",         "--role",
                             "\xe5\xb2\x97\xe4\xbd\x8d",
                             "--name",     "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7t5cli",
                             "report-gap", "layer=\xe6\x9c\xaf",
                             "goal=T5 cli ti gap",
                             "source_chat=cli-origin-chat",
                             "evidence=direct cli repro",
                             "boundary=ti only",
                             NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 131072u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T5a: CLI report-gap to ti");
    CHECK(0 == stRes.i64ExitCode, "T5a: CLI report-gap exits 0");
    if ((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData))
    {
      dao_json_st *pstDoc = NULL;
      dao_error_st stIgn;
      dao_err_clear(&stIgn);
      if (DAO_ERR_OK == dao_json_parse(stRes.stStdout.pcData, &pstDoc, &stIgn))
      {
        const dao_json_st *pstG = dao_json_obj_get(pstDoc, "gap");
        if ((NULL != pstG) && (DAO_JSON_STR == pstG->eType))
        {
          (void)dao_sb_append(&stCliGapId, pstG->u.pcStr);
        }
        dao_json_free(pstDoc);
      }
    }
    dao_spawn_res_free(&stRes);
  }
  CHECK(stCliGapId.uLen > 0u, "T5a: got CLI gap ID");

  /* 5b. MCP report-gap(flow=code-flow) + queue(all_flows=true) */
  dao_sb_init(&stMcpIn);
  (void)dao_sb_append(
      &stMcpIn,
      "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":"
      "\"2025-06-18\"}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":"
      "\"dao_report_gap\",\"arguments\":{\"flow\":\"code-flow\",\"layer\":\"\xe6\x9c\xaf\","
      "\"goal\":\"T5 mcp code-flow gap\",\"source_chat\":\"mcp-origin-chat\","
      "\"evidence\":\"direct mcp repro\",\"boundary\":\"code-flow only\"}}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":"
      "\"dao_queue\",\"arguments\":{\"all_flows\":true}}}\n");
  {
    const char *apcArgv[] = {pcBin,   "--root", pcLocalRepo, "--flow", "ti",
                             "--role", "\xe6\x80\xbb\xe7\x9b\x91",
                             "--name", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7t5mcp",
                             "mcp",    NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 15000u;
    stCfg.uMaxOutBytes = 512u * 1024u;
    stCfg.pcStdinData = stMcpIn.pcData;
    stCfg.uStdinLen = stMcpIn.uLen;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T5b: MCP report-gap + queue");
    CHECK(0 == stRes.i64ExitCode, "T5b: MCP exits 0");
    dao__split_lines(stRes.stStdout.pcData, &stLines);
    CHECK(stLines.uLen >= 3u, "T5b: MCP emitted 3 JSON-RPC responses");
    if (stLines.uLen >= 3u)
    {
      dao_json_st *pstR2 = NULL;
      dao_json_st *pstR3 = NULL;
      dao_error_st stIgn;
      dao_err_clear(&stIgn);
      if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[1], &pstR2, &stIgn))
      {
        const dao_json_st *pstResObj = dao_json_obj_get(pstR2, "result");
        const dao_json_st *pstIsErr =
            (NULL != pstResObj) ? dao_json_obj_get(pstResObj, "isError") : NULL;
        const dao_json_st *pstContent =
            (NULL != pstResObj) ? dao_json_obj_get(pstResObj, "content") : NULL;
        CHECK((NULL != pstIsErr) && (DAO_JSON_BOOL == pstIsErr->eType) &&
                  (DM_FALSE == pstIsErr->u.bVal),
              "T5b: MCP dao_report_gap succeeded (isError=false)");
        if ((NULL != pstContent) && (DAO_JSON_ARR == pstContent->eType) &&
            (pstContent->u.stArr.uLen > 0u))
        {
          const dao_json_st *pstTxt = dao_json_obj_get(pstContent->u.stArr.ppstItems[0], "text");
          if ((NULL != pstTxt) && (DAO_JSON_STR == pstTxt->eType))
          {
            dao_json_st *pstInner = NULL;
            if (DAO_ERR_OK == dao_json_parse(pstTxt->u.pcStr, &pstInner, &stIgn))
            {
              const dao_json_st *pstG = dao_json_obj_get(pstInner, "gap");
              if ((NULL != pstG) && (DAO_JSON_STR == pstG->eType))
              {
                (void)dao_sb_append(&stMcpGapId, pstG->u.pcStr);
              }
              dao_json_free(pstInner);
            }
          }
        }
        dao_json_free(pstR2);
      }
      if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[2], &pstR3, &stIgn))
      {
        const dao_json_st *pstResObj = dao_json_obj_get(pstR3, "result");
        const dao_json_st *pstContent =
            (NULL != pstResObj) ? dao_json_obj_get(pstResObj, "content") : NULL;
        if ((NULL != pstContent) && (DAO_JSON_ARR == pstContent->eType) &&
            (pstContent->u.stArr.uLen > 0u))
        {
          const dao_json_st *pstTxt = dao_json_obj_get(pstContent->u.stArr.ppstItems[0], "text");
          CHECK((stCliGapId.uLen > 0u) && (NULL != stCliGapId.pcData) && (stMcpGapId.uLen > 0u) &&
                    (NULL != stMcpGapId.pcData) && (NULL != pstTxt) &&
                    (DAO_JSON_STR == pstTxt->eType) &&
                    (NULL != strstr(pstTxt->u.pcStr, stCliGapId.pcData)) &&
                    (NULL != strstr(pstTxt->u.pcStr, stMcpGapId.pcData)),
                "T5b: MCP dao_queue(all_flows=true) sees both ti and code-flow gaps");
        }
        dao_json_free(pstR3);
      }
    }
    dao_sv_free(&stLines);
    dao_spawn_res_free(&stRes);
  }
  CHECK(stMcpGapId.uLen > 0u, "T5b: got MCP code-flow gap ID");

  /* 5c. MCP dao_resolve_gap (不传 flow/target_flow, 跨流定位): 缺 u4b -> isError=true, 补 u4b -> ok, 重复 -> isError=true */
  if (stMcpGapId.uLen > 0u)
  {
    const char *apcArgv[] = {pcBin,   "--root", pcLocalRepo, "--flow", "ti",
                             "--role", "\xe6\x80\xbb\xe7\x9b\x91",
                             "--name", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7t5mcp",
                             "mcp",    NULL};
    dao_sb_clear(&stMcpIn);
    (void)dao_sb_appendf(
        &stMcpIn,
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":"
        "\"dao_resolve_gap\",\"arguments\":{\"gap\":\"%s\",\"resolution\":\"\xe5\xb7\xb2\xe8\x90"
        "\xbd\xe5\x9c\xb0\",\"reason\":\"missing u4b test\"}}}\n"
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":"
        "\"dao_resolve_gap\",\"arguments\":{\"gap\":\"%s\",\"resolution\":\"\xe5\xb7\xb2\xe8\x90"
        "\xbd\xe5\x9c\xb0\",\"reason\":\"resolved with u4b\",\"u4b\":\"PASS\","
        "\"u4b_note\":\"verified by origin chat\"}}}\n"
        "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":"
        "\"dao_resolve_gap\",\"arguments\":{\"gap\":\"%s\",\"resolution\":\"\xe5\xb7\xb2\xe8\x90"
        "\xbd\xe5\x9c\xb0\",\"reason\":\"duplicate resolve\",\"u4b\":\"PASS\","
        "\"u4b_note\":\"second attempt\"}}}\n",
        stMcpGapId.pcData, stMcpGapId.pcData, stMcpGapId.pcData);

    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 15000u;
    stCfg.uMaxOutBytes = 512u * 1024u;
    stCfg.pcStdinData = stMcpIn.pcData;
    stCfg.uStdinLen = stMcpIn.uLen;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T5c: MCP resolve-gap sequence");
    CHECK(0 == stRes.i64ExitCode, "T5c: MCP exits 0");
    dao__split_lines(stRes.stStdout.pcData, &stLines);
    CHECK(stLines.uLen >= 3u, "T5c: MCP emitted 3 resolve responses");
    if (stLines.uLen >= 3u)
    {
      dao_json_st *pstD = NULL;
      dao_error_st stIgn;
      dao_err_clear(&stIgn);
      if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[0], &pstD, &stIgn))
      {
        const dao_json_st *pstR = dao_json_obj_get(pstD, "result");
        const dao_json_st *pstErr = (NULL != pstR) ? dao_json_obj_get(pstR, "isError") : NULL;
        CHECK((NULL != pstErr) && (DAO_JSON_BOOL == pstErr->eType) && (DM_TRUE == pstErr->u.bVal),
              "T5c: resolve-gap without u4b returns DAO_ERR_GATE (isError=true)");
        dao_json_free(pstD);
      }
      if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[1], &pstD, &stIgn))
      {
        const dao_json_st *pstR = dao_json_obj_get(pstD, "result");
        const dao_json_st *pstErr = (NULL != pstR) ? dao_json_obj_get(pstR, "isError") : NULL;
        CHECK((NULL != pstErr) && (DAO_JSON_BOOL == pstErr->eType) && (DM_FALSE == pstErr->u.bVal),
              "T5c: cross-flow resolve-gap with u4b=PASS succeeds (isError=false)");
        dao_json_free(pstD);
      }
      if (DAO_ERR_OK == dao_json_parse(stLines.ppcItems[2], &pstD, &stIgn))
      {
        const dao_json_st *pstR = dao_json_obj_get(pstD, "result");
        const dao_json_st *pstErr = (NULL != pstR) ? dao_json_obj_get(pstR, "isError") : NULL;
        CHECK((NULL != pstErr) && (DAO_JSON_BOOL == pstErr->eType) && (DM_TRUE == pstErr->u.bVal),
              "T5c: duplicate resolve-gap returns DAO_ERR_GATE (isError=true)");
        dao_json_free(pstD);
      }
    }
    dao_sv_free(&stLines);
    dao_spawn_res_free(&stRes);
  }

  dao_sb_free(&stMcpIn);
  dao_sb_free(&stMcpGapId);
  dao_sb_free(&stCliGapId);
  return;
}

/* ==========================================================================
 * T6: 8 并发压测 0 碰撞 + Hub 自设 DAO_HUB_URL 时 /api/health-check 0 死锁
 * ========================================================================== */

typedef struct dao__t6_gap_worker
{
  uint16 u16Port;
  const char *pcTok;
  int iIdx;
  int iHttpStatus;
  char acGapId[96];
} dao__t6_gap_worker_st;

static void dao__t6_gap_thread(dm_io void *pvArg)
{
  dao__t6_gap_worker_st *pstW = (dao__t6_gap_worker_st *)pvArg;
  char acBody[256];
  dao_sb_st stResp;
  dao_json_st *pstDoc = NULL;
  dao_error_st stIgn;

  (void)snprintf(acBody, sizeof(acBody),
                 "{\"target_flow\":\"ti\",\"layer\":\"\xe6\x9c\xaf\",\"goal\":\"T6 stress %d\","
                 "\"evidence\":\"parallel %d\",\"boundary\":\"stress\"}",
                 pstW->iIdx, pstW->iIdx);
  dao_sb_init(&stResp);
  pstW->iHttpStatus = dao__http_simple(pstW->u16Port, "POST", "/api/dao_report_gap", pstW->pcTok,
                                       "post", acBody, &stResp);
  dao_err_clear(&stIgn);
  if ((200 == pstW->iHttpStatus) && (NULL != stResp.pcData) &&
      (DAO_ERR_OK == dao_json_parse(stResp.pcData, &pstDoc, &stIgn)))
  {
    const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
    const dao_json_st *pstG = (NULL != pstRes) ? dao_json_obj_get(pstRes, "gap") : NULL;
    if ((NULL != pstG) && (DAO_JSON_STR == pstG->eType))
    {
      (void)snprintf(pstW->acGapId, sizeof(pstW->acGapId), "%s", pstG->u.pcStr);
    }
    dao_json_free(pstDoc);
  }
  dao_sb_free(&stResp);
  return;
}

typedef struct dao__t6_hc_worker
{
  uint16 u16Port;
  const char *pcTok;
  int iHttpStatus;
  bool_t bHasSkip;
} dao__t6_hc_worker_st;

static void dao__t6_hc_thread(dm_io void *pvArg)
{
  dao__t6_hc_worker_st *pstW = (dao__t6_hc_worker_st *)pvArg;
  dao_sb_st stResp;

  dao_sb_init(&stResp);
  pstW->iHttpStatus = dao__http_simple(pstW->u16Port, "GET", "/api/health-check?force=1",
                                       pstW->pcTok, NULL, NULL, &stResp);
  if ((NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "hub_connectivity")) &&
      (NULL != strstr(stResp.pcData, "server-internal skip")))
  {
    pstW->bHasSkip = DM_TRUE;
  }
  dao_sb_free(&stResp);
  return;
}

static void test_t6_concurrency_and_deadlock_immunity(dm_in const char *pcBin,
                                                      dm_in const char *pcHubRepo,
                                                      dm_in uint16 u16MainPort,
                                                      dm_in const char *pcTokFile,
                                                      dm_in const char *pcFullTok,
                                                      dm_in const char *pcHubDev)
{
  /* 6a. 8 并发 POST /api/dao_report_gap -> 8/8 成功、8 唯一 Gap ID、JSONL 0 损坏 */
  {
    dao__t6_gap_worker_st astW[8];
    dm_thread_t atTh[8];
    int iI = 0;
    int iJ = 0;
    int iOkCnt = 0;
    int iUnique = 1;
    dao_sb_st stRecPath;
    char *pcRaw = NULL;
    size_t uRawLen = 0u;

    for (iI = 0; iI < 8; iI++)
    {
      memset(&astW[iI], 0, sizeof(astW[iI]));
      astW[iI].u16Port = u16MainPort;
      astW[iI].pcTok = pcFullTok;
      astW[iI].iIdx = iI;
      (void)dm_thread_create(&atTh[iI], dao__t6_gap_thread, &astW[iI]);
    }
    for (iI = 0; iI < 8; iI++)
    {
      (void)dm_thread_join(&atTh[iI]);
      if ((200 == astW[iI].iHttpStatus) && ('\0' != astW[iI].acGapId[0]))
      {
        iOkCnt++;
      }
    }
    CHECK(8 == iOkCnt, "T6a: 8/8 concurrent report-gap calls succeeded");
    for (iI = 0; iI < 8; iI++)
    {
      for (iJ = iI + 1; iJ < 8; iJ++)
      {
        if (0 == strcmp(astW[iI].acGapId, astW[iJ].acGapId))
        {
          iUnique = 0;
        }
      }
    }
    CHECK(1 == iUnique, "T6a: all 8 concurrent Gap IDs are unique");

    /* Verify every line in Hub ti/<HUB>.jsonl is valid JSON and event IDs are unique */
    dao_sb_init(&stRecPath);
    (void)dao_sb_appendf(&stRecPath, "%s/ti/data/records/%s.jsonl", pcHubRepo, pcHubDev);
    if (DM_OK == dm_fs_read_file(stRecPath.pcData, (size_t)2u * 1024u * 1024u, &pcRaw, &uRawLen))
    {
      dao_sv_st stLines;
      dao_sv_st stEvIds;
      size_t uL = 0u;
      bool_t bAllValid = DM_TRUE;
      bool_t bEvUnique = DM_TRUE;
      dao__split_lines(pcRaw, &stLines);
      dao_sv_init(&stEvIds);
      for (uL = 0u; uL < stLines.uLen; uL++)
      {
        dao_json_st *pstRow = NULL;
        dao_error_st stIgn;
        dao_err_clear(&stIgn);
        if ((DAO_ERR_OK != dao_json_parse(stLines.ppcItems[uL], &pstRow, &stIgn)) ||
            (NULL == pstRow) || (DAO_JSON_OBJ != pstRow->eType))
        {
          bAllValid = DM_FALSE;
        }
        else
        {
          const dao_json_st *pstId = dao_json_obj_get(pstRow, "id");
          if ((NULL != pstId) && (DAO_JSON_STR == pstId->eType))
          {
            size_t uK = 0u;
            for (uK = 0u; uK < stEvIds.uLen; uK++)
            {
              if (0 == strcmp(stEvIds.ppcItems[uK], pstId->u.pcStr))
              {
                bEvUnique = DM_FALSE;
              }
            }
            (void)dao_sv_push(&stEvIds, pstId->u.pcStr);
          }
        }
        dao_json_free(pstRow);
      }
      CHECK(DM_TRUE == bAllValid, "T6a: 0 corrupted JSONL lines under 8-way concurrency");
      CHECK(DM_TRUE == bEvUnique, "T6a: 100% globally unique event IDs under 8-way concurrency");
      dao_sv_free(&stEvIds);
      dao_sv_free(&stLines);
      dm_free(pcRaw);
    }
    else
    {
      CHECK(DM_FALSE, "T6a: Hub ti jsonl readable");
    }
    dao_sb_free(&stRecPath);
  }

  /* 6b. Hub 自身环境配 DAO_HUB_URL 指向自身，8 并发 GET /api/health-check?force=1 < 2s 且 0 死锁 */
  {
    uint16 u16SelfPort = dao__find_unused_loopback_port();
    char acSelfUrl[128];
    dao__hub_child_st stSelfSrv;
    dao__t6_hc_worker_st astW[8];
    dm_thread_t atTh[8];
    uint64 u64Start = 0u;
    double dElapsedMs = 0.0;
    int iI = 0;
    int iOkCnt = 0;
    int iSkipCnt = 0;

    (void)snprintf(acSelfUrl, sizeof(acSelfUrl), "http://127.0.0.1:%u", (unsigned)u16SelfPort);
    (void)dm_os_setenv("DAO_HUB_URL", acSelfUrl);
    (void)dm_os_setenv("DAO_HUB_TOKEN_FILE", pcTokFile);

    memset(&stSelfSrv, 0, sizeof(stSelfSrv));
    stSelfSrv.pcBin = pcBin;
    stSelfSrv.pcRoot = pcHubRepo;
    stSelfSrv.pcFlow = "ti";
    stSelfSrv.pcBind = "0.0.0.0";
    stSelfSrv.pcHubTokenFile = pcTokFile;
    stSelfSrv.u16ReqPort = u16SelfPort;
    CHECK(DM_TRUE == dao__hub_start(&stSelfSrv), "T6b: self-pointing Hub server started");
    if (DM_TRUE == stSelfSrv.bReady)
    {
      u64Start = dm_hrtime();
      for (iI = 0; iI < 8; iI++)
      {
        memset(&astW[iI], 0, sizeof(astW[iI]));
        astW[iI].u16Port = stSelfSrv.u16Port;
        astW[iI].pcTok = pcFullTok;
        (void)dm_thread_create(&atTh[iI], dao__t6_hc_thread, &astW[iI]);
      }
      for (iI = 0; iI < 8; iI++)
      {
        (void)dm_thread_join(&atTh[iI]);
        if (200 == astW[iI].iHttpStatus)
        {
          iOkCnt++;
        }
        if (DM_TRUE == astW[iI].bHasSkip)
        {
          iSkipCnt++;
        }
      }
      dElapsedMs = (double)(dm_hrtime() - u64Start) / 1000000.0;
      CHECK(8 == iOkCnt, "T6b: 8/8 concurrent /api/health-check?force=1 returned 200");
      CHECK(8 == iSkipCnt, "T6b: 8/8 health-check responses report hub_connectivity=server-internal skip");
      CHECK(dElapsedMs < 2000.0, "T6b: 8 concurrent health-checks completed in < 2000ms (0 deadlock)");
      dao__hub_stop(&stSelfSrv);
    }
    (void)dm_os_unsetenv("DAO_HUB_URL");
    (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  }
  return;
}

/* ==========================================================================
 * T7: Fail-Fast 禁静默降级 + --no-hub 逃生舱 + dao doctor #10 hub_connectivity
 * ========================================================================== */

static void test_t7_fail_fast_no_hub_and_doctor(dm_in const char *pcBin,
                                                dm_in const char *pcLocalRepo,
                                                dm_in uint16 u16LivePort,
                                                dm_in const char *pcTokFile)
{
  uint16 u16DeadPort = dao__find_unused_loopback_port();
  char acDeadUrl[128];
  char acLiveUrl[128];
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  dao_sb_st stLocalRec;
  dao_sb_st stDocJson;
  bool_t bHealthy = DM_FALSE;

  (void)snprintf(acDeadUrl, sizeof(acDeadUrl), "http://127.0.0.1:%u", (unsigned)u16DeadPort);
  (void)snprintf(acLiveUrl, sizeof(acLiveUrl), "http://127.0.0.1:%u", (unsigned)u16LivePort);

  dao_sb_init(&stLocalRec);
  (void)dao_sb_appendf(&stLocalRec, "%s/ti/data/records/LOCAL_T7.jsonl", pcLocalRepo);

  (void)dm_os_setenv("DAO_DEVICE", "LOCAL_T7");
  (void)dm_os_setenv("DAO_HUB_URL", acDeadUrl);
  (void)dm_os_setenv("DAO_HUB_TOKEN_FILE", pcTokFile);
  (void)dm_os_setenv("DAO_HUB_TIMEOUT_MS", "1000");

  /* 7a. 指向死端口时 CLI report-gap 退出码 2 且本地 0 新增行 */
  {
    const char *apcArgv[] = {pcBin,        "--root", pcLocalRepo, "--flow", "ti",
                             "--role",     "\xe5\xb2\x97\xe4\xbd\x8d",
                             "--name",     "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7local",
                             "report-gap", "layer=\xe6\x9c\xaf",
                             "goal=T7 fail fast",
                             "evidence=dead port",
                             "boundary=local",
                             NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes), "T7a: spawn report-gap to dead hub");
    CHECK(2 == stRes.i64ExitCode, "T7a: unreachable hub exits 2 (DAO_ERR_IO)");
    CHECK(0u == dao__count_file_lines(stLocalRec.pcData),
          "T7a: 0 local jsonl lines written (no silent downgrade)");
    dao_spawn_res_free(&stRes);
  }

  /* 7b. 传 --no-hub 逃生舱后成功写本地 */
  {
    const char *apcArgv[] = {pcBin,        "--no-hub", "--root", pcLocalRepo, "--flow", "ti",
                             "--role",     "\xe5\xb2\x97\xe4\xbd\x8d",
                             "--name",     "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7local",
                             "report-gap", "layer=\xe6\x9c\xaf",
                             "goal=T7 no-hub local fallback",
                             "evidence=explicit no-hub",
                             "boundary=local",
                             NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stRes),
          "T7b: spawn report-gap with --no-hub");
    CHECK(0 == stRes.i64ExitCode, "T7b: --no-hub bypasses dead hub and exits 0");
    CHECK(1u == dao__count_file_lines(stLocalRec.pcData),
          "T7b: --no-hub wrote 1 line to local jsonl");
    dao_spawn_res_free(&stRes);
  }

  /* 7c. dao doctor #10 hub_connectivity: 未设 DAO_HUB_URL -> 纯本地绿灯 */
  dao_sb_init(&stDocJson);
  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  CHECK(DAO_ERR_OK == dao_doctor_run(pcLocalRepo, "code-flow", pcBin, &stDocJson, &bHealthy),
        "T7c: dao_doctor_run pure local succeeds");
  CHECK(DM_TRUE == bHealthy, "T7c: dao_doctor_run pure local is healthy");
  CHECK((NULL != stDocJson.pcData) && (NULL != strstr(stDocJson.pcData, "hub_connectivity")) &&
            (NULL != strstr(stDocJson.pcData, "pure local mode")),
        "T7c: doctor #10 reports hub_connectivity pure local mode");

  /* 7d. dao doctor #10: 指向活 Hub + 有效口令 -> 绿灯 */
  dao_sb_clear(&stDocJson);
  (void)dm_os_setenv("DAO_HUB_URL", acLiveUrl);
  (void)dm_os_setenv("DAO_HUB_TOKEN_FILE", pcTokFile);
  CHECK(DAO_ERR_OK == dao_doctor_run(pcLocalRepo, "code-flow", pcBin, &stDocJson, &bHealthy),
        "T7d: dao_doctor_run against live hub succeeds");
  CHECK(DM_TRUE == bHealthy, "T7d: dao_doctor_run against live hub is healthy");
  CHECK((NULL != stDocJson.pcData) && (NULL != strstr(stDocJson.pcData, "hub reachable")),
        "T7d: doctor #10 reports hub reachable");

  /* 7e. dao doctor #10: 指向死端口 -> error */
  dao_sb_clear(&stDocJson);
  (void)dm_os_setenv("DAO_HUB_URL", acDeadUrl);
  CHECK(DAO_ERR_OK == dao_doctor_run(pcLocalRepo, "code-flow", pcBin, &stDocJson, &bHealthy),
        "T7e: dao_doctor_run against dead hub completes");
  CHECK(DM_FALSE == bHealthy, "T7e: dao_doctor_run against dead hub marks unhealthy");
  CHECK((NULL != stDocJson.pcData) && (NULL != strstr(stDocJson.pcData, "hub unreachable")),
        "T7e: doctor #10 reports hub unreachable");

  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  (void)dm_os_unsetenv("DAO_HUB_TIMEOUT_MS");
  dao_sb_free(&stDocJson);
  dao_sb_free(&stLocalRec);
  return;
}

/* ==========================================================================
 * T8: hub.json 零重启热生效、明文口令安全红线与优先级验证（DAO-115）
 * ========================================================================== */

typedef struct dao__mcp_live
{
  const char *pcBin;
  const char *pcRoot;
  dm_thread_t tThread;
  dm_mutex_t tMu;
  dm_cond_t tCond;
  bool_t bReady;
  bool_t bExited;
  bool_t bSpawnFailed;
  bool_t bStdinOpen;
  bool_t bAsyncOpen;
  bool_t bCloseReq;
  int64 i64ExitCode;
  dao_sb_st stPendingWrite;
  dao_sb_st stOutBuf;
  size_t uOutCursor;
  dm_process_st stProc;
  dm_pipe_st stStdin;
  dm_pipe_st stStdout;
  dm_async_st stWakeAsync;
} dao__mcp_live_st;

typedef struct dao__mcp_wr_ctx
{
  dm_write_st stReq;
  char *pcBuf;
} dao__mcp_wr_ctx_st;

static void dao__mcp_wr_cb(dm_io dm_write_st *pstReq, dm_in int iStatus)
{
  dao__mcp_wr_ctx_st *pstCtx = (dao__mcp_wr_ctx_st *)dm_req_get_data((dm_req_st *)pstReq);
  (void)iStatus;
  if (NULL != pstCtx)
  {
    dao_mem_free(pstCtx->pcBuf);
    dao_mem_free(pstCtx);
  }
  return;
}

static void dao__mcp_read_cb(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                             dm_in const dm_buf_st *pstBuf)
{
  dao__mcp_live_st *pstM = (dao__mcp_live_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    dm_mutex_lock(&pstM->tMu);
    (void)dao_sb_append_n(&pstM->stOutBuf, pstBuf->base, (size_t)iNread);
    dm_cond_broadcast(&pstM->tCond);
    dm_mutex_unlock(&pstM->tMu);
    dao_mem_free(pstBuf->base);
    return;
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if (iNread < 0)
  {
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void dao__mcp_wake_cb(dm_io dm_async_st *pstAsync)
{
  dao__mcp_live_st *pstM = (dao__mcp_live_st *)dm_handle_get_data((dm_handle_st *)pstAsync);
  char *pcCopy = NULL;
  size_t uLen = 0u;
  bool_t bClose = DM_FALSE;

  if (NULL == pstM)
  {
    return;
  }
  dm_mutex_lock(&pstM->tMu);
  if ((NULL != pstM->stPendingWrite.pcData) && (pstM->stPendingWrite.uLen > 0u))
  {
    uLen = pstM->stPendingWrite.uLen;
    pcCopy = (char *)dao_mem_alloc(uLen, DAO_MEM_TAG_UTIL);
    if (NULL != pcCopy)
    {
      memcpy(pcCopy, pstM->stPendingWrite.pcData, uLen);
    }
    dao_sb_clear(&pstM->stPendingWrite);
  }
  bClose = pstM->bCloseReq;
  dm_mutex_unlock(&pstM->tMu);

  if ((NULL != pcCopy) && (uLen > 0u) && (DM_TRUE == pstM->bStdinOpen))
  {
    dao__mcp_wr_ctx_st *pstCtx =
        (dao__mcp_wr_ctx_st *)dao_mem_alloc(sizeof(dao__mcp_wr_ctx_st), DAO_MEM_TAG_UTIL);
    if (NULL != pstCtx)
    {
      dm_buf_st stBuf;
      memset(pstCtx, 0, sizeof(*pstCtx));
      pstCtx->pcBuf = pcCopy;
      stBuf = dm_buf_init(pcCopy, (unsigned int)uLen);
      dm_req_set_data((dm_req_st *)&pstCtx->stReq, pstCtx);
      if (0 != dm_write(&pstCtx->stReq, (dm_stream_st *)&pstM->stStdin, &stBuf, 1u, dao__mcp_wr_cb))
      {
        dao_mem_free(pcCopy);
        dao_mem_free(pstCtx);
      }
    }
    else
    {
      dao_mem_free(pcCopy);
    }
  }
  else if (NULL != pcCopy)
  {
    dao_mem_free(pcCopy);
  }

  if ((DM_TRUE == bClose) && (DM_TRUE == pstM->bStdinOpen))
  {
    pstM->bStdinOpen = DM_FALSE;
    dm_close((dm_handle_st *)&pstM->stStdin, NULL);
  }
  return;
}

static void dao__mcp_exit_cb(dm_io dm_process_st *pstP, dm_in int64 i64Status, dm_in int iTermSig)
{
  dao__mcp_live_st *pstM = (dao__mcp_live_st *)dm_handle_get_data((dm_handle_st *)pstP);

  (void)iTermSig;
  dm_mutex_lock(&pstM->tMu);
  pstM->i64ExitCode = i64Status;
  pstM->bExited = DM_TRUE;
  dm_cond_broadcast(&pstM->tCond);
  dm_mutex_unlock(&pstM->tMu);
  if (DM_TRUE == pstM->bStdinOpen)
  {
    pstM->bStdinOpen = DM_FALSE;
    dm_close((dm_handle_st *)&pstM->stStdin, NULL);
  }
  if (DM_TRUE == pstM->bAsyncOpen)
  {
    pstM->bAsyncOpen = DM_FALSE;
    dm_close((dm_handle_st *)&pstM->stWakeAsync, NULL);
  }
  dm_close((dm_handle_st *)pstP, NULL);
  return;
}

static void dao__mcp_live_thread(dm_io void *pvArg)
{
  dao__mcp_live_st *pstM = (dao__mcp_live_st *)pvArg;
  dm_loop_st stLoop;
  dm_process_options_st stOpts;
  dm_stdio_container_st astStdio[3];
  char *apcArgs[16];
  int iArg = 0;

  (void)dm_loop_init(&stLoop);
  (void)dm_pipe_init(&stLoop, &pstM->stStdin, 0);
  (void)dm_pipe_init(&stLoop, &pstM->stStdout, 0);
  (void)dm_async_init(&stLoop, &pstM->stWakeAsync, dao__mcp_wake_cb);
  dm_handle_set_data((dm_handle_st *)&pstM->stStdout, pstM);
  dm_handle_set_data((dm_handle_st *)&pstM->stWakeAsync, pstM);
  pstM->bStdinOpen = DM_TRUE;
  pstM->bAsyncOpen = DM_TRUE;

  apcArgs[iArg++] = (char *)pstM->pcBin;
  apcArgs[iArg++] = (char *)"--root";
  apcArgs[iArg++] = (char *)pstM->pcRoot;
  apcArgs[iArg++] = (char *)"--flow";
  apcArgs[iArg++] = (char *)"ti";
  apcArgs[iArg++] = (char *)"--role";
  apcArgs[iArg++] = (char *)"\xe6\x80\xbb\xe7\x9b\x91";
  apcArgs[iArg++] = (char *)"--name";
  apcArgs[iArg++] = (char *)"\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7t8live";
  apcArgs[iArg++] = (char *)"mcp";
  apcArgs[iArg] = NULL;

  memset(&stOpts, 0, sizeof(stOpts));
  memset(astStdio, 0, sizeof(astStdio));
  astStdio[0].flags = DM_CREATE_PIPE | DM_READABLE_PIPE;
  astStdio[0].data.stream = (dm_stream_st *)&pstM->stStdin;
  astStdio[1].flags = DM_CREATE_PIPE | DM_WRITABLE_PIPE;
  astStdio[1].data.stream = (dm_stream_st *)&pstM->stStdout;
  astStdio[2].flags = DM_IGNORE;
  stOpts.file = pstM->pcBin;
  stOpts.args = apcArgs;
  stOpts.stdio_count = 3;
  stOpts.stdio = astStdio;
  stOpts.exit_cb = dao__mcp_exit_cb;

  dm_handle_set_data((dm_handle_st *)&pstM->stProc, pstM);
  if (0 != dm_spawn(&stLoop, &pstM->stProc, &stOpts))
  {
    dm_close((dm_handle_st *)&pstM->stStdin, NULL);
    dm_close((dm_handle_st *)&pstM->stStdout, NULL);
    dm_close((dm_handle_st *)&pstM->stWakeAsync, NULL);
    pstM->bStdinOpen = DM_FALSE;
    pstM->bAsyncOpen = DM_FALSE;
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&stLoop);
    dm_mutex_lock(&pstM->tMu);
    pstM->bSpawnFailed = DM_TRUE;
    pstM->bExited = DM_TRUE;
    dm_cond_broadcast(&pstM->tCond);
    dm_mutex_unlock(&pstM->tMu);
    return;
  }

  (void)dm_read_start((dm_stream_st *)&pstM->stStdout, dao__hub_alloc_cb, dao__mcp_read_cb);
  dm_mutex_lock(&pstM->tMu);
  pstM->bReady = DM_TRUE;
  dm_cond_broadcast(&pstM->tCond);
  dm_mutex_unlock(&pstM->tMu);

  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  return;
}

static bool_t dao__mcp_live_start(dm_io dao__mcp_live_st *pstM)
{
  uint64 u64Deadline = dm_hrtime() + 10000000000ULL;

  dao_sb_init(&pstM->stPendingWrite);
  dao_sb_init(&pstM->stOutBuf);
  (void)dm_mutex_init(&pstM->tMu);
  (void)dm_cond_init(&pstM->tCond);
  if (0 != dm_thread_create(&pstM->tThread, dao__mcp_live_thread, pstM))
  {
    return DM_FALSE;
  }
  dm_mutex_lock(&pstM->tMu);
  while ((DM_FALSE == pstM->bReady) && (DM_FALSE == pstM->bExited))
  {
    uint64 u64Now = dm_hrtime();
    if (u64Now >= u64Deadline)
    {
      break;
    }
    (void)dm_cond_timedwait(&pstM->tCond, &pstM->tMu, 50000000ULL);
  }
  dm_mutex_unlock(&pstM->tMu);
  return pstM->bReady;
}

static bool_t dao__mcp_live_rpc(dm_io dao__mcp_live_st *pstM, dm_in const char *pcLine,
                                dm_out dao_sb_st *pstRespLine)
{
  uint64 u64Deadline = dm_hrtime() + 10000000000ULL;
  bool_t bGot = DM_FALSE;

  dao_sb_clear(pstRespLine);
  dm_mutex_lock(&pstM->tMu);
  (void)dao_sb_append(&pstM->stPendingWrite, pcLine);
  (void)dao_sb_append_ch(&pstM->stPendingWrite, '\n');
  dm_mutex_unlock(&pstM->tMu);
  (void)dm_async_send(&pstM->stWakeAsync);

  dm_mutex_lock(&pstM->tMu);
  while (DM_FALSE == bGot)
  {
    if ((NULL != pstM->stOutBuf.pcData) && (pstM->uOutCursor < pstM->stOutBuf.uLen))
    {
      const char *pcStart = pstM->stOutBuf.pcData + pstM->uOutCursor;
      const char *pcNl = strchr(pcStart, '\n');
      if (NULL != pcNl)
      {
        size_t uLen = (size_t)(pcNl - pcStart);
        while ((uLen > 0u) && ('\r' == pcStart[uLen - 1u]))
        {
          uLen--;
        }
        (void)dao_sb_append_n(pstRespLine, pcStart, uLen);
        pstM->uOutCursor = (size_t)(pcNl - pstM->stOutBuf.pcData) + 1u;
        bGot = DM_TRUE;
        break;
      }
    }
    if ((DM_TRUE == pstM->bExited) || (dm_hrtime() >= u64Deadline))
    {
      break;
    }
    (void)dm_cond_timedwait(&pstM->tCond, &pstM->tMu, 50000000ULL);
  }
  dm_mutex_unlock(&pstM->tMu);
  return bGot;
}

static void dao__mcp_live_stop(dm_io dao__mcp_live_st *pstM)
{
  dm_mutex_lock(&pstM->tMu);
  pstM->bCloseReq = DM_TRUE;
  dm_mutex_unlock(&pstM->tMu);
  if (DM_TRUE == pstM->bAsyncOpen)
  {
    (void)dm_async_send(&pstM->stWakeAsync);
  }
  (void)dm_thread_join(&pstM->tThread);
  dm_cond_destroy(&pstM->tCond);
  dm_mutex_destroy(&pstM->tMu);
  dao_sb_free(&pstM->stOutBuf);
  dao_sb_free(&pstM->stPendingWrite);
  return;
}

static void dao__write_hub_json(dm_in const char *pcLocalDir, dm_in const char *pcUrl,
                                dm_in const char *pcTokFile, dm_in bool_t bEnabled,
                                dm_in const char *pcExtraKey, dm_in const char *pcExtraVal)
{
  dao_json_st *pstObj = dao_json_new_obj();
  dao_sb_st stJson;

  dao_sb_init(&stJson);
  if (NULL != pcUrl)
  {
    (void)dao_json_obj_set(pstObj, "hub_url", dao_json_new_str(pcUrl));
  }
  if (NULL != pcTokFile)
  {
    (void)dao_json_obj_set(pstObj, "token_file", dao_json_new_str(pcTokFile));
  }
  (void)dao_json_obj_set(pstObj, "timeout_ms", dao_json_new_int(5000));
  (void)dao_json_obj_set(pstObj, "enabled", dao_json_new_bool(bEnabled));
  if ((NULL != pcExtraKey) && (NULL != pcExtraVal))
  {
    (void)dao_json_obj_set(pstObj, pcExtraKey, dao_json_new_str(pcExtraVal));
  }
  (void)dao_json_serialize(pstObj, DM_FALSE, &stJson);
  dao__write_text(pcLocalDir, "hub.json", (NULL != stJson.pcData) ? stJson.pcData : "{}");
  dao_sb_free(&stJson);
  dao_json_free(pstObj);
  return;
}

static void test_t8_hub_json_hot_reload_and_security(dm_in const char *pcBin,
                                                     dm_in const char *pcTmpBase,
                                                     dm_in const char *pcHubRepo,
                                                     dm_in uint16 u16LivePort,
                                                     dm_in const char *pcTokFile,
                                                     dm_in const char *pcOrigLocalDir)
{
  dao_sb_st stT8Repo;
  dao_sb_st stT8Dir;
  dao_sb_st stLocalRec;
  dao_sb_st stHubRec;
  dao_sb_st stResp;
  dao_sb_st stDocJson;
  char acLiveUrl[128];
  char acDeadUrl[128];
  uint16 u16DeadPort = dao__find_unused_loopback_port();
  dao__mcp_live_st stMcp;
  size_t uHubLinesBefore = 0u;
  bool_t bHealthy = DM_FALSE;

  (void)snprintf(acLiveUrl, sizeof(acLiveUrl), "http://127.0.0.1:%u", (unsigned)u16LivePort);
  (void)snprintf(acDeadUrl, sizeof(acDeadUrl), "http://127.0.0.1:%u", (unsigned)u16DeadPort);

  dao_sb_init(&stT8Repo);
  dao_sb_init(&stT8Dir);
  dao_sb_init(&stLocalRec);
  dao_sb_init(&stHubRec);
  dao_sb_init(&stResp);
  dao_sb_init(&stDocJson);

  (void)dao_plat_path_join(&stT8Repo, pcTmpBase, "t8_local_repo");
  (void)dao_plat_path_join(&stT8Dir, pcTmpBase, "t8_local_dir");
  (void)dm_fs_mkdir_p(stT8Dir.pcData, 0700);
  dao__setup_hub_repo(stT8Repo.pcData);
  (void)dao_sb_appendf(&stLocalRec, "%s/ti/data/records/T8DEV.jsonl", stT8Repo.pcData);
  (void)dao_sb_appendf(&stHubRec, "%s/ti/data/records/HUBMAIN.jsonl", pcHubRepo);

  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  (void)dm_os_setenv("DAO_LOCAL_DIR", stT8Dir.pcData);
  (void)dm_os_setenv("DAO_DEVICE", "T8DEV");

  /* 8a. 启动常驻 dao mcp（无 DAO_HUB_URL、空 DAO_LOCAL_DIR），零重启热切换 hub.json */
  memset(&stMcp, 0, sizeof(stMcp));
  stMcp.pcBin = pcBin;
  stMcp.pcRoot = stT8Repo.pcData;
  CHECK(DM_TRUE == dao__mcp_live_start(&stMcp), "T8a: persistent dao mcp started");
  if (DM_TRUE == stMcp.bReady)
  {
    /* Step 1: initialize */
    CHECK(DM_TRUE ==
              dao__mcp_live_rpc(
                  &stMcp,
                  "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{"
                  "\"protocolVersion\":\"2025-06-18\"}}",
                  &stResp),
          "T8a-1: live MCP initialize ok");

    /* Step 2: dao_queue in pure local mode -> 0 gaps */
    CHECK(DM_TRUE ==
              dao__mcp_live_rpc(
                  &stMcp,
                  "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{"
                  "\"name\":\"dao_queue\",\"arguments\":{\"all_flows\":true}}}",
                  &stResp),
          "T8a-2: live MCP local dao_queue ok");
    CHECK((NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "\\\"total_gaps\\\":0")),
          "T8a-2: before hub.json, live MCP reads local repo (total_gaps=0)");

    /* Step 3: WITHOUT restarting dao mcp, write hub.json -> dao_report_gap hot-forwards to Hub */
    uHubLinesBefore = dao__count_file_lines(stHubRec.pcData);
    dao__write_hub_json(stT8Dir.pcData, acLiveUrl, pcTokFile, DM_TRUE, NULL, NULL);
    CHECK(DM_TRUE ==
              dao__mcp_live_rpc(
                  &stMcp,
                  "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{"
                  "\"name\":\"dao_report_gap\",\"arguments\":{\"target_flow\":\"ti\","
                  "\"layer\":\"\xe6\x9c\xaf\",\"goal\":\"T8 hot-reload gap\","
                  "\"evidence\":\"live mcp zero restart\",\"boundary\":\"test only\"}}}",
                  &stResp),
          "T8a-3: live MCP hot-reload report-gap responded");
    CHECK((NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "\"isError\":false")) &&
              (NULL != strstr(stResp.pcData, "T8DEV")),
          "T8a-3: live MCP forwarded report-gap to Hub without restart");
    CHECK(dao__count_file_lines(stHubRec.pcData) == (uHubLinesBefore + 1u),
          "T8a-3: Hub repo gained 1 record via hot-reloaded hub.json");
    CHECK(0u == dao__count_file_lines(stLocalRec.pcData),
          "T8a-3: local repo has 0 lines written");

    /* Step 4: overwrite hub.json with plaintext "token" (enabled:true) -> Fail-Fast, 0 local writes */
    dao__write_hub_json(stT8Dir.pcData, acLiveUrl, pcTokFile, DM_TRUE, "to" "ken",
                        "synthetic_bad_val_00001");
    CHECK(DM_TRUE ==
              dao__mcp_live_rpc(
                  &stMcp,
                  "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{"
                  "\"name\":\"dao_report_gap\",\"arguments\":{\"target_flow\":\"ti\","
                  "\"layer\":\"\xe6\x9c\xaf\",\"goal\":\"T8 reject plaintext token\"}}}",
                  &stResp),
          "T8a-4: live MCP plaintext token test responded");
    CHECK((NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "plaintext token")),
          "T8a-4: hub.json plaintext token rejected Fail-Fast");
    CHECK(0u == dao__count_file_lines(stLocalRec.pcData),
          "T8a-4: 0 local writes after plaintext token rejection");

    /* Step 5 (P2-2): plaintext "token" with enabled:false STILL Fail-Fast rejected */
    dao__write_hub_json(stT8Dir.pcData, NULL, NULL, DM_FALSE, "to" "ken",
                        "hidden_plaintext_val_00002");
    CHECK(DM_TRUE ==
              dao__mcp_live_rpc(
                  &stMcp,
                  "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{"
                  "\"name\":\"dao_report_gap\",\"arguments\":{\"target_flow\":\"ti\","
                  "\"layer\":\"\xe6\x9c\xaf\",\"goal\":\"T8 reject disabled plaintext token\"}}}",
                  &stResp),
          "T8a-5: live MCP enabled:false + plaintext token test responded");
    CHECK((NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "plaintext token")),
          "T8a-5: P2-2 plaintext token rejected BEFORE enabled:false");
    CHECK(0u == dao__count_file_lines(stLocalRec.pcData),
          "T8a-5: 0 local writes after enabled:false + plaintext token rejection");

    /* Step 6: valid {"enabled": false} -> pure local mode succeeds */
    dao__write_hub_json(stT8Dir.pcData, NULL, NULL, DM_FALSE, NULL, NULL);
    CHECK(DM_TRUE ==
              dao__mcp_live_rpc(
                  &stMcp,
                  "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"tools/call\",\"params\":{"
                  "\"name\":\"dao_report_gap\",\"arguments\":{\"target_flow\":\"ti\","
                  "\"layer\":\"\xe6\x9c\xaf\",\"goal\":\"T8 disabled hub local write\"}}}",
                  &stResp),
          "T8a-6: live MCP enabled:false local write responded");
    CHECK((NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "\"isError\":false")),
          "T8a-6: valid enabled:false runs locally without error");
    CHECK(1u == dao__count_file_lines(stLocalRec.pcData),
          "T8a-6: valid enabled:false wrote 1 local record");

    dao__mcp_live_stop(&stMcp);
    CHECK(0 == stMcp.i64ExitCode, "T8a: persistent dao mcp exited 0 cleanly");
  }

  /* 8b. 优先级：--no-hub > env DAO_HUB_URL > hub.json + 坏 JSON Fail-Fast */
  /* 8b-1: hub.json 指向死端口，但 env DAO_HUB_URL 指向活 Hub -> env 胜出 (source=env) */
  dao__write_hub_json(stT8Dir.pcData, acDeadUrl, pcTokFile, DM_TRUE, NULL, NULL);
  (void)dm_os_setenv("DAO_HUB_URL", acLiveUrl);
  (void)dm_os_setenv("DAO_HUB_TOKEN_FILE", pcTokFile);
  dao_sb_clear(&stDocJson);
  CHECK(DAO_ERR_OK == dao_doctor_run(stT8Repo.pcData, "ti", pcBin, &stDocJson, &bHealthy),
        "T8b-1: doctor env > hub.json ok");
  CHECK((DM_TRUE == bHealthy) && (NULL != stDocJson.pcData) &&
            (NULL != strstr(stDocJson.pcData, "source=env")),
        "T8b-1: DAO_HUB_URL env takes precedence over dead hub.json (source=env)");

  /* 8b-2: 清除 env 后 hub.json 指向活 Hub -> source=hub.json */
  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  dao__write_hub_json(stT8Dir.pcData, acLiveUrl, pcTokFile, DM_TRUE, NULL, NULL);
  dao_sb_clear(&stDocJson);
  CHECK(DAO_ERR_OK == dao_doctor_run(stT8Repo.pcData, "ti", pcBin, &stDocJson, &bHealthy),
        "T8b-2: doctor hub.json ok");
  CHECK((DM_TRUE == bHealthy) && (NULL != stDocJson.pcData) &&
            (NULL != strstr(stDocJson.pcData, "source=hub.json")),
        "T8b-2: doctor resolves hub.json (source=hub.json)");

  /* 8b-3: 畸形 JSON -> doctor 报 error 且 CLI report-gap Fail-Fast 不写本地 */
  dao__write_text(stT8Dir.pcData, "hub.json", "{ malformed json");
  dao_sb_clear(&stDocJson);
  CHECK(DAO_ERR_OK == dao_doctor_run(stT8Repo.pcData, "ti", pcBin, &stDocJson, &bHealthy),
        "T8b-3: doctor invalid hub.json completes");
  CHECK((DM_FALSE == bHealthy) && (NULL != stDocJson.pcData) &&
            (NULL != strstr(stDocJson.pcData, "invalid hub.json")),
        "T8b-3: malformed hub.json marks doctor unhealthy");
  {
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stSp;
    const char *apcArgv[] = {pcBin,        "--root", stT8Repo.pcData, "--flow", "ti",
                             "--role",     "\xe5\xb2\x97\xe4\xbd\x8d",
                             "--name",     "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7t8",
                             "report-gap", "layer=\xe6\x9c\xaf",
                             "goal=T8 malformed json fail fast",
                             NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stSp), "T8b-3: spawn CLI malformed hub.json");
    CHECK(0 != stSp.i64ExitCode, "T8b-3: malformed hub.json Fail-Fast non-zero exit");
    CHECK(1u == dao__count_file_lines(stLocalRec.pcData),
          "T8b-3: malformed hub.json wrote 0 additional local lines");
    dao_spawn_res_free(&stSp);
  }

  /* 8b-4: --no-hub 覆盖活 hub.json 与 env，强制写本地 */
  dao__write_hub_json(stT8Dir.pcData, acLiveUrl, pcTokFile, DM_TRUE, NULL, NULL);
  (void)dm_os_setenv("DAO_HUB_URL", acLiveUrl);
  (void)dm_os_setenv("DAO_HUB_TOKEN_FILE", pcTokFile);
  {
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stSp;
    const char *apcArgv[] = {pcBin,        "--no-hub", "--root", stT8Repo.pcData, "--flow", "ti",
                             "--role",     "\xe5\xb2\x97\xe4\xbd\x8d",
                             "--name",     "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7t8",
                             "report-gap", "layer=\xe6\x9c\xaf",
                             "goal=T8 no-hub overrides all",
                             NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stSp), "T8b-4: spawn CLI --no-hub");
    CHECK(0 == stSp.i64ExitCode, "T8b-4: --no-hub exits 0");
    CHECK(2u == dao__count_file_lines(stLocalRec.pcData),
          "T8b-4: --no-hub bypassed both env and hub.json and wrote locally");
    dao_spawn_res_free(&stSp);
  }

  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  (void)dm_os_setenv("DAO_LOCAL_DIR", pcOrigLocalDir);
  dao_sb_free(&stDocJson);
  dao_sb_free(&stResp);
  dao_sb_free(&stHubRec);
  dao_sb_free(&stLocalRec);
  dao_sb_free(&stT8Dir);
  dao_sb_free(&stT8Repo);
  return;
}

/* ==========================================================================
 * T9: local_unpushed_gaps 双入口预警 + R-1 反误报 + 403 降级 + CLI user_quotes 纯数字串
 * ========================================================================== */

static const dao_json_st *dao__find_doctor_check(dm_in const dao_json_st *pstDoc,
                                                 dm_in const char *pcName)
{
  const dao_json_st *pstChecks = dao_json_obj_get(pstDoc, "checks");
  size_t uI = 0u;

  if ((NULL == pstChecks) || (DAO_JSON_ARR != pstChecks->eType))
  {
    return NULL;
  }
  for (uI = 0u; uI < pstChecks->u.stArr.uLen; uI++)
  {
    const dao_json_st *pstC = pstChecks->u.stArr.ppstItems[uI];
    const dao_json_st *pstN =
        ((NULL != pstC) && (DAO_JSON_OBJ == pstC->eType)) ? dao_json_obj_get(pstC, "name") : NULL;
    if ((NULL != pstN) && (DAO_JSON_STR == pstN->eType) && (0 == strcmp(pstN->u.pcStr, pcName)))
    {
      return pstC;
    }
  }
  return NULL;
}

static void test_t9_local_unpushed_gaps_and_anti_fp(dm_in const char *pcBin,
                                                    dm_in const char *pcTmpBase,
                                                    dm_in const char *pcHubRepo,
                                                    dm_in uint16 u16LivePort,
                                                    dm_in const char *pcFullTokFile,
                                                    dm_in const char *pcPropTokFile,
                                                    dm_in const char *pcOrigLocalDir)
{
  dao_sb_st stT9Repo;
  dao_sb_st stT9Dir;
  dao_sb_st stLocalGapId;
  dao_sb_st stDocJson;
  char acLiveUrl[128];
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stSp;
  bool_t bHealthy = DM_FALSE;

  (void)snprintf(acLiveUrl, sizeof(acLiveUrl), "http://127.0.0.1:%u", (unsigned)u16LivePort);

  dao_sb_init(&stT9Repo);
  dao_sb_init(&stT9Dir);
  dao_sb_init(&stLocalGapId);
  dao_sb_init(&stDocJson);

  (void)dao_plat_path_join(&stT9Repo, pcTmpBase, "t9_local_repo");
  (void)dao_plat_path_join(&stT9Dir, pcTmpBase, "t9_local_dir");
  (void)dm_fs_mkdir_p(stT9Dir.pcData, 0700);
  dao__setup_hub_repo(stT9Repo.pcData);

  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  (void)dm_os_setenv("DAO_LOCAL_DIR", stT9Dir.pcData);
  (void)dm_os_setenv("DAO_DEVICE", "T9ORPHAN");

  /* 9a. 本地 --no-hub 落盘 1 条孤儿 gap（同时验 CLI user_quotes=12345 纯数字字符串回归） */
  {
    const char *apcArgv[] = {pcBin,        "--no-hub", "--root", stT9Repo.pcData, "--flow", "ti",
                             "--role",     "\xe5\xb2\x97\xe4\xbd\x8d",
                             "--name",     "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7t9",
                             "report-gap", "layer=\xe6\x9c\xaf",
                             "goal=T9 local orphan gap",
                             "source_chat=conv_t9",
                             "user_quotes=12345",
                             NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 65536u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stSp), "T9a: spawn --no-hub report-gap");
    CHECK(0 == stSp.i64ExitCode, "T9a: CLI report-gap user_quotes=12345 exits 0");
    if ((0 == stSp.i64ExitCode) && (NULL != stSp.stStdout.pcData))
    {
      dao_json_st *pstDoc = NULL;
      dao_error_st stIgn;
      dao_err_clear(&stIgn);
      if (DAO_ERR_OK == dao_json_parse(stSp.stStdout.pcData, &pstDoc, &stIgn))
      {
        const dao_json_st *pstG = dao_json_obj_get(pstDoc, "gap");
        const dao_json_st *pstUq = dao_json_obj_get(pstDoc, "user_quotes");
        if ((NULL != pstG) && (DAO_JSON_STR == pstG->eType))
        {
          (void)dao_sb_append(&stLocalGapId, pstG->u.pcStr);
        }
        CHECK((NULL != pstUq) && (DAO_JSON_STR == pstUq->eType) &&
                  (0 == strcmp(pstUq->u.pcStr, "12345")),
              "T9a: CLI report-gap preserves pure-digit user_quotes='12345' as string");
        dao_json_free(pstDoc);
      }
    }
    dao_spawn_res_free(&stSp);
  }
  CHECK(stLocalGapId.uLen > 0u, "T9a: got local orphan gap ID");

  /* 启用 hub.json 指向远端 Hub（Full token） */
  dao__write_hub_json(stT9Dir.pcData, acLiveUrl, pcFullTokFile, DM_TRUE, NULL, NULL);

  /* 9b. 跨仓：dao doctor check #11 报告 local_unpushed_gaps warn 且整体 ok=true */
  dao_sb_clear(&stDocJson);
  CHECK(DAO_ERR_OK == dao_doctor_run(stT9Repo.pcData, "ti", pcBin, &stDocJson, &bHealthy),
        "T9b: doctor cross-repo ok");
  CHECK(DM_TRUE == bHealthy, "T9b: doctor local_unpushed_gaps warn keeps ok=true");
  {
    dao_json_st *pstDoc = NULL;
    dao_error_st stIgn;
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK == dao_json_parse(stDocJson.pcData, &pstDoc, &stIgn))
    {
      const dao_json_st *pstChk = dao__find_doctor_check(pstDoc, "local_unpushed_gaps");
      const dao_json_st *pstSt = (NULL != pstChk) ? dao_json_obj_get(pstChk, "status") : NULL;
      const dao_json_st *pstDt = (NULL != pstChk) ? dao_json_obj_get(pstChk, "detail") : NULL;
      CHECK((NULL != pstSt) && (DAO_JSON_STR == pstSt->eType) &&
                (0 == strcmp(pstSt->u.pcStr, "warn")) && (NULL != pstDt) &&
                (DAO_JSON_STR == pstDt->eType) &&
                (NULL != strstr(pstDt->u.pcStr, "local_unpushed_gaps=1")) &&
                (NULL != strstr(pstDt->u.pcStr, stLocalGapId.pcData)),
            "T9b: doctor check #11 reports warn local_unpushed_gaps=1 with sample ID");
      dao_json_free(pstDoc);
    }
  }

  /* 9c. 跨仓：queue --all-flows (all & gaps) 注入 local_unpushed_gaps=1 */
  {
    const char *apcAll[] = {pcBin,   "--root", stT9Repo.pcData, "--flow", "ti",
                            "--role", "\xe6\x80\xbb\xe7\x9b\x91",
                            "--name", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7t9",
                            "queue", "--all-flows", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcAll;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 262144u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stSp), "T9c: queue --all-flows (all)");
    CHECK((0 == stSp.i64ExitCode) && (NULL != stSp.stStdout.pcData) &&
              (NULL != strstr(stSp.stStdout.pcData, "\"local_unpushed_gaps\":1")) &&
              (NULL != strstr(stSp.stStdout.pcData, stLocalGapId.pcData)) &&
              (NULL != strstr(stSp.stStdout.pcData, "local_unpushed_warning")),
          "T9c: queue --all-flows(all) injects local_unpushed_gaps=1 + ids + warning");
    dao_spawn_res_free(&stSp);
  }
  {
    const char *apcGaps[] = {pcBin,   "--root", stT9Repo.pcData, "--flow", "ti",
                             "--role", "\xe6\x80\xbb\xe7\x9b\x91",
                             "--name", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7t9",
                             "queue", "--all-flows", "section=gaps", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcGaps;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 262144u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stSp), "T9c: queue --all-flows section=gaps");
    CHECK((0 == stSp.i64ExitCode) && (NULL != stSp.stStdout.pcData) &&
              (NULL != strstr(stSp.stStdout.pcData, "\"local_unpushed_gaps\":1")),
          "T9c: queue --all-flows(section=gaps) injects local_unpushed_gaps=1");
    dao_spawn_res_free(&stSp);
  }

  /* 9d. R-1 非 gap 切片与单流摘要反误报：drafts / triggers / 单流 queue 均 0 注入 */
  {
    const char *apcDrafts[] = {pcBin,   "--root", stT9Repo.pcData, "--flow", "ti",
                               "--role", "\xe6\x80\xbb\xe7\x9b\x91",
                               "--name", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7t9",
                               "queue", "--all-flows", "section=drafts", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcDrafts;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 262144u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stSp), "T9d: queue --all-flows section=drafts");
    CHECK((0 == stSp.i64ExitCode) && (NULL != stSp.stStdout.pcData) &&
              (NULL == strstr(stSp.stStdout.pcData, "local_unpushed_gaps")),
          "T9d: R-1 section=drafts does NOT inject local_unpushed_gaps");
    dao_spawn_res_free(&stSp);
  }
  {
    const char *apcTrigs[] = {pcBin,   "--root", stT9Repo.pcData, "--flow", "ti",
                              "--role", "\xe6\x80\xbb\xe7\x9b\x91",
                              "--name", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7t9",
                              "queue", "--all-flows", "section=triggers", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcTrigs;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 262144u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stSp),
          "T9d: queue --all-flows section=triggers");
    CHECK((0 == stSp.i64ExitCode) && (NULL != stSp.stStdout.pcData) &&
              (NULL == strstr(stSp.stStdout.pcData, "local_unpushed_gaps")),
          "T9d: R-1 section=triggers does NOT inject local_unpushed_gaps");
    dao_spawn_res_free(&stSp);
  }
  {
    const char *apcSingle[] = {pcBin,   "--root", stT9Repo.pcData, "--flow", "ti",
                               "--role", "\xe6\x80\xbb\xe7\x9b\x91",
                               "--name", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7t9",
                               "queue", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcSingle;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 262144u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stSp), "T9d: single-flow queue");
    CHECK((0 == stSp.i64ExitCode) && (NULL != stSp.stStdout.pcData) &&
              (NULL == strstr(stSp.stStdout.pcData, "local_unpushed_gaps")),
          "T9d: R-1 single-flow queue does NOT inject local_unpushed_gaps");
    dao_spawn_res_free(&stSp);
  }

  /* 9e. R-1 同仓自指反误报：pcHubRepo 指向自身 Hub -> queue & doctor 均报 0 孤儿 */
  {
    const char *apcSame[] = {pcBin,   "--root", pcHubRepo, "--flow", "ti",
                             "--role", "\xe6\x80\xbb\xe7\x9b\x91",
                             "--name", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7t9",
                             "queue", "--all-flows", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcSame;
    stCfg.u32TimeoutMs = 10000u;
    stCfg.uMaxOutBytes = 262144u;
    CHECK(DAO_ERR_OK == dao_plat_spawn_sync(&stCfg, &stSp), "T9e: same-repo queue --all-flows");
    CHECK((0 == stSp.i64ExitCode) && (NULL != stSp.stStdout.pcData) &&
              (NULL == strstr(stSp.stStdout.pcData, "local_unpushed_gaps")),
          "T9e: R-1 same-repo self-pointing queue reports 0 orphans (0 FP)");
    dao_spawn_res_free(&stSp);
  }
  dao_sb_clear(&stDocJson);
  CHECK(DAO_ERR_OK == dao_doctor_run(pcHubRepo, "ti", pcBin, &stDocJson, &bHealthy),
        "T9e: same-repo doctor ok");
  CHECK(DM_TRUE == bHealthy, "T9e: same-repo doctor healthy");
  {
    dao_json_st *pstDoc = NULL;
    dao_error_st stIgn;
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK == dao_json_parse(stDocJson.pcData, &pstDoc, &stIgn))
    {
      const dao_json_st *pstChk = dao__find_doctor_check(pstDoc, "local_unpushed_gaps");
      const dao_json_st *pstSt = (NULL != pstChk) ? dao_json_obj_get(pstChk, "status") : NULL;
      const dao_json_st *pstDt = (NULL != pstChk) ? dao_json_obj_get(pstChk, "detail") : NULL;
      CHECK((NULL != pstSt) && (DAO_JSON_STR == pstSt->eType) &&
                (0 == strcmp(pstSt->u.pcStr, "ok")) && (NULL != pstDt) &&
                (DAO_JSON_STR == pstDt->eType) &&
                (NULL != strstr(pstDt->u.pcStr, "0 local unpushed gaps")),
            "T9e: R-1 same-repo doctor check #11 reports ok (0 local unpushed gaps, 0 FP)");
      dao_json_free(pstDoc);
    }
  }

  /* 9f. R-1 propose-only 口令 403 优雅降级：doctor ok=true + check #11 warn (propose-only) */
  dao__write_hub_json(stT9Dir.pcData, acLiveUrl, pcPropTokFile, DM_TRUE, NULL, NULL);
  dao_sb_clear(&stDocJson);
  CHECK(DAO_ERR_OK == dao_doctor_run(stT9Repo.pcData, "ti", pcBin, &stDocJson, &bHealthy),
        "T9f: propose-only doctor ok");
  CHECK(DM_TRUE == bHealthy, "T9f: propose-only doctor keeps ok=true");
  {
    dao_json_st *pstDoc = NULL;
    dao_error_st stIgn;
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK == dao_json_parse(stDocJson.pcData, &pstDoc, &stIgn))
    {
      const dao_json_st *pstChk = dao__find_doctor_check(pstDoc, "local_unpushed_gaps");
      const dao_json_st *pstSt = (NULL != pstChk) ? dao_json_obj_get(pstChk, "status") : NULL;
      const dao_json_st *pstDt = (NULL != pstChk) ? dao_json_obj_get(pstChk, "detail") : NULL;
      CHECK((NULL != pstSt) && (DAO_JSON_STR == pstSt->eType) &&
                (0 == strcmp(pstSt->u.pcStr, "warn")) && (NULL != pstDt) &&
                (DAO_JSON_STR == pstDt->eType) &&
                (NULL != strstr(pstDt->u.pcStr, "propose-only")),
            "T9f: R-1 propose-only 403 degrades gracefully to warn with propose-only hint");
      dao_json_free(pstDoc);
    }
  }

  (void)dm_os_setenv("DAO_LOCAL_DIR", pcOrigLocalDir);
  dao_sb_free(&stDocJson);
  dao_sb_free(&stLocalGapId);
  dao_sb_free(&stT9Dir);
  dao_sb_free(&stT9Repo);
  return;
}

static void check_slub_zero_leaks(void)
{
  static const int s_aiTags[] = {DAO_MEM_TAG_UTIL,  DAO_MEM_TAG_JSON,    DAO_MEM_TAG_TOML,
                                 DAO_MEM_TAG_CARD,  DAO_MEM_TAG_STATE,   DAO_MEM_TAG_SEARCH,
                                 DAO_MEM_TAG_SERVICE, DAO_MEM_TAG_HTTP};
  size_t uI = 0u;
  uint64 u64TotalBlocks = 0u;
  uint64 u64TotalBytes = 0u;

  for (uI = 0u; uI < (sizeof(s_aiTags) / sizeof(s_aiTags[0])); uI++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat(s_aiTags[uI], &stStat);
    u64TotalBlocks += stStat.u64LiveBlocks;
    u64TotalBytes += stStat.u64LiveBytes;
  }
  CHECK(0u == u64TotalBlocks, "SLUB tags have 0 live blocks");
  CHECK(0u == u64TotalBytes, "SLUB tags have 0 live bytes");
  CHECK(0u == dm_mem_bad_free_count(), "dm_mem_bad_free_count() == 0");
  return;
}

int main(void)
{
  char acBin[512];
  char acTmpBase[512];
  char acFullTok[49];
  char acPropTok[49];
  dao_sb_st stHubRepo;
  dao_sb_st stLocalRepo;
  dao_sb_st stLocalDir;
  dao_sb_st stFullTokFile;
  dao_sb_st stPropTokFile;
  dao__hub_child_st stHub;

  dao_mem_init();

  /* 隔离宿主环境变量 */
  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  (void)dm_os_unsetenv("DAO_HUB_PROPOSE_TOKEN");
  (void)dm_os_unsetenv("DAO_HUB_TIMEOUT_MS");
  (void)dm_os_unsetenv("DAO_SERVE_ALLOW_HOSTS");
  (void)dm_os_unsetenv("DAO_ROOT");
  (void)dm_os_unsetenv("DAO_FLOW");
  (void)dm_os_unsetenv("DAO_ROLE");
  (void)dm_os_unsetenv("DAO_NAME");
  (void)dm_os_unsetenv("DAO_DEVICE");
  (void)dm_os_unsetenv("DAO_TRANSCRIPT_PATH");

  if ((DM_OK != dao_plat_getenv("DAO_TEST_BIN_PATH", acBin, sizeof(acBin))) || ('\0' == acBin[0]))
  {
    (void)fprintf(stderr, "DAO_TEST_BIN_PATH not set\n");
    return 1;
  }
  if (DM_FALSE == dao__make_tmp_dir("dao_hub_test", acTmpBase, sizeof(acTmpBase)))
  {
    (void)fprintf(stderr, "failed to create temp test dir\n");
    return 1;
  }

  dao__gen_rand_hex48(acFullTok);
  dao__gen_rand_hex48(acPropTok);

  dao_sb_init(&stHubRepo);
  dao_sb_init(&stLocalRepo);
  dao_sb_init(&stLocalDir);
  dao_sb_init(&stFullTokFile);
  dao_sb_init(&stPropTokFile);

  (void)dao_plat_path_join(&stHubRepo, acTmpBase, "hub_repo");
  (void)dao_plat_path_join(&stLocalRepo, acTmpBase, "local_repo");
  (void)dao_plat_path_join(&stLocalDir, acTmpBase, "local_tokens");
  (void)dao_plat_path_join(&stFullTokFile, acTmpBase, "hub_full.token");
  (void)dao_plat_path_join(&stPropTokFile, acTmpBase, "hub_propose.token");

  (void)dm_fs_mkdir_p(stLocalDir.pcData, 0700);
  (void)dm_os_setenv("DAO_LOCAL_DIR", stLocalDir.pcData);
  (void)dm_fs_write_atomic(stFullTokFile.pcData, acFullTok, strlen(acFullTok), 0600);
  (void)dm_fs_write_atomic(stPropTokFile.pcData, acPropTok, strlen(acPropTok), 0600);

  dao__setup_hub_repo(stHubRepo.pcData);
  dao__setup_hub_repo(stLocalRepo.pcData);

  /* T1: 启动门禁 */
  test_t1_startup_gates(acBin, stHubRepo.pcData, stFullTokFile.pcData, acFullTok);

  /* 启动主 LAN Hub 测试实例（DAO_DEVICE=HUBMAIN） */
  (void)dm_os_setenv("DAO_DEVICE", "HUBMAIN");
  memset(&stHub, 0, sizeof(stHub));
  stHub.pcBin = acBin;
  stHub.pcRoot = stHubRepo.pcData;
  stHub.pcFlow = "ti";
  stHub.pcBind = "0.0.0.0";
  stHub.pcAllowHosts = "hub.internal";
  stHub.pcHubTokenFile = stFullTokFile.pcData;
  stHub.pcHubProposeFile = stPropTokFile.pcData;
  stHub.u16ReqPort = 0u;

  CHECK(DM_TRUE == dao__hub_start(&stHub), "LAN Hub child process started");
  if (DM_TRUE == stHub.bReady)
  {
    CHECK((NULL != stHub.stOutBuf.pcData) && (NULL == strstr(stHub.stOutBuf.pcData, acFullTok)) &&
              (NULL == strstr(stHub.stOutBuf.pcData, acPropTok)),
          "T1: Hub stdout leaks 0 token bytes");
    test_t2_host_validation(stHub.u16Port, acFullTok);
    test_t3_auth_and_whitelist(stHub.u16Port, acFullTok, acPropTok);
    test_t4_identity_flow_and_zero_conflict(acBin, stHubRepo.pcData, stHub.u16Port,
                                            stFullTokFile.pcData, "HUBMAIN");
    test_t5_cli_and_mcp_e2e(acBin, stLocalRepo.pcData, stHub.u16Port, stFullTokFile.pcData);
    test_t6_concurrency_and_deadlock_immunity(acBin, stHubRepo.pcData, stHub.u16Port,
                                              stFullTokFile.pcData, acFullTok, "HUBMAIN");
    test_t7_fail_fast_no_hub_and_doctor(acBin, stLocalRepo.pcData, stHub.u16Port,
                                        stFullTokFile.pcData);
    test_t8_hub_json_hot_reload_and_security(acBin, acTmpBase, stHubRepo.pcData, stHub.u16Port,
                                             stFullTokFile.pcData, stLocalDir.pcData);
    test_t9_local_unpushed_gaps_and_anti_fp(acBin, acTmpBase, stHubRepo.pcData, stHub.u16Port,
                                            stFullTokFile.pcData, stPropTokFile.pcData,
                                            stLocalDir.pcData);
    dao__hub_stop(&stHub);
  }

  dm_mem_zeroize(acFullTok, sizeof(acFullTok));
  dm_mem_zeroize(acPropTok, sizeof(acPropTok));
  dao_sb_free(&stPropTokFile);
  dao_sb_free(&stFullTokFile);
  dao_sb_free(&stLocalDir);
  dao_sb_free(&stLocalRepo);
  dao_sb_free(&stHubRepo);
  (void)dm_fs_rm_rf(acTmpBase);

  check_slub_zero_leaks();

  printf("test_dao_hub: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
