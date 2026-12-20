/**
 ******************************************************************************
 * @file    test_vid_integ.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   M5.2 集成测试套件：TC-VID-10（子进程成功/失败/崩溃/超时防僵尸/安全拦截/
 *          真实 ffmpeg S7 media_probe）、TC-VID-11（脱敏 S4-S8 全链路 + 真实 dao finish
 *          sha12 对齐）、HTTP 端到端与全安全负测 + W5D-01 全 500 槽 SLUB 0 泄漏。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <dm.h>
#include <dm/mem.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DV__TEST_HTTP_PORT 18966u

typedef struct
{
  size_t uTotal;
  size_t uFailed;
  char acBin[1024];
  char acTmpDir[512];
} dv__itest_st;

#define DV_IASSERT(pstT, cond, msg)                                                                \
  do                                                                                               \
  {                                                                                                \
    (pstT)->uTotal++;                                                                              \
    if (!(cond))                                                                                   \
    {                                                                                              \
      (pstT)->uFailed++;                                                                           \
      (void)fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));                      \
    }                                                                                              \
  } while (0)

static bool_t dv__iwrite(dm_in const char *pcPath, dm_in const char *pcText)
{
  dv_error_st stErr;
  dv_err_clear(&stErr);
  return (DV_ERR_OK == dv_plat_write_atomic(pcPath, pcText, strlen(pcText), &stErr)) ? DM_TRUE
                                                                                     : DM_FALSE;
}

static bool_t dv__has_cmd(dm_in const char *pcBin, dm_in const char *pcFlag)
{
  const char *apcArgv[3] = {pcBin, pcFlag, NULL};
  dv_spawn_cfg_st stCfg;
  dv_spawn_res_st stRes;
  dv_err_code_et eRc = DV_ERR_OK;
  bool_t bOk = DM_FALSE;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = pcBin;
  stCfg.ppcArgv = apcArgv;
  stCfg.u32TimeoutMs = 5000u;
  eRc = dv_plat_spawn_sync(&stCfg, &stRes);
  bOk = ((DV_ERR_OK == eRc) && (0 == stRes.i64ExitCode)) ? DM_TRUE : DM_FALSE;
  dv_spawn_res_free(&stRes);
  return bOk;
}

static void dv__put_u16(dm_out unsigned char *puOut, dm_in uint16_t u16V)
{
  puOut[0] = (unsigned char)(u16V & 0xFFu);
  puOut[1] = (unsigned char)((u16V >> 8) & 0xFFu);
  return;
}

static void dv__put_u32(dm_out unsigned char *puOut, dm_in uint32_t u32V)
{
  puOut[0] = (unsigned char)(u32V & 0xFFu);
  puOut[1] = (unsigned char)((u32V >> 8) & 0xFFu);
  puOut[2] = (unsigned char)((u32V >> 16) & 0xFFu);
  puOut[3] = (unsigned char)((u32V >> 24) & 0xFFu);
  return;
}

static bool_t dv__write_wav_2s(dm_in const char *pcPath)
{
  uint32_t u32Data = 48000u * 2u * 2u;
  unsigned char *puBuf = (unsigned char *)dv_mem_calloc(1u, 44u + u32Data, DV_MEM_TAG_UTIL);
  dv_error_st stErr;
  bool_t bOk = DM_FALSE;

  if (NULL == puBuf)
  {
    return DM_FALSE;
  }
  memcpy(puBuf + 0, "RIFF", 4u);
  dv__put_u32(puBuf + 4, 36u + u32Data);
  memcpy(puBuf + 8, "WAVE", 4u);
  memcpy(puBuf + 12, "fmt ", 4u);
  dv__put_u32(puBuf + 16, 16u);
  dv__put_u16(puBuf + 20, 1u);
  dv__put_u16(puBuf + 22, 1u);
  dv__put_u32(puBuf + 24, 48000u);
  dv__put_u32(puBuf + 28, 96000u);
  dv__put_u16(puBuf + 32, 2u);
  dv__put_u16(puBuf + 34, 16u);
  memcpy(puBuf + 36, "data", 4u);
  dv__put_u32(puBuf + 40, u32Data);
  dv_err_clear(&stErr);
  bOk = (DV_ERR_OK == dv_plat_write_atomic(pcPath, (const char *)puBuf, 44u + u32Data, &stErr))
            ? DM_TRUE
            : DM_FALSE;
  dv_mem_free(puBuf);
  return bOk;
}

/* ==========================================================================
 * 1. DM TCP 同步原始 HTTP 客户端（用于 HTTP 安全负测，零原始 OS socket 宏）
 * ========================================================================== */

typedef struct
{
  dm_tcp_st stTcp;
  dm_connect_st stConn;
  dm_write_st stWrite;
  const char *pcReq;
  size_t uReqLen;
  dv_sb_st *pstResp;
  bool_t bOk;
} dv__http_cli_st;

static void dv__cli_alloc(dm_io dm_handle_st *pstH, dm_in size_t uSug, dm_out dm_buf_st *pstBuf)
{
  size_t uSz = (uSug > 8192u) ? 8192u : ((0u == uSug) ? 1024u : uSug);
  char *pcP = (char *)dv_mem_alloc(uSz, DV_MEM_TAG_HTTP);
  (void)pstH;
  *pstBuf = dm_buf_init(pcP, (NULL != pcP) ? (unsigned int)uSz : 0u);
  return;
}

static void dv__cli_read(dm_io dm_stream_st *pstS, dm_in ssize_t iN, dm_in const dm_buf_st *pstBuf)
{
  dv__http_cli_st *pstC = (dv__http_cli_st *)pstS->data;
  if ((iN > 0) && (NULL != pstC) && (NULL != pstBuf->base))
  {
    (void)dv_sb_append_n(pstC->pstResp, pstBuf->base, (size_t)iN);
  }
  dv_mem_free(pstBuf->base);
  if (iN < 0)
  {
    if (0 == dm_is_closing((dm_handle_st *)pstS))
    {
      dm_close((dm_handle_st *)pstS, NULL);
    }
  }
  return;
}

static void dv__cli_write(dm_io dm_write_st *pstW, dm_in int iSt)
{
  dv__http_cli_st *pstC = (dv__http_cli_st *)pstW->data;
  if ((0 != iSt) && (0 == dm_is_closing((dm_handle_st *)&pstC->stTcp)))
  {
    dm_close((dm_handle_st *)&pstC->stTcp, NULL);
  }
  return;
}

static void dv__cli_conn(dm_io dm_connect_st *pstReq, dm_in int iSt)
{
  dv__http_cli_st *pstC = (dv__http_cli_st *)pstReq->data;
  dm_buf_st stBuf;

  if (0 != iSt)
  {
    dm_close((dm_handle_st *)&pstC->stTcp, NULL);
    return;
  }
  pstC->bOk = DM_TRUE;
  (void)dm_read_start((dm_stream_st *)&pstC->stTcp, dv__cli_alloc, dv__cli_read);
  stBuf = dm_buf_init((char *)(uintptr_t)pstC->pcReq, (unsigned int)pstC->uReqLen);
  pstC->stWrite.data = pstC;
  (void)dm_write(&pstC->stWrite, (dm_stream_st *)&pstC->stTcp, &stBuf, 1u, dv__cli_write);
  return;
}

static int dv__http_raw_req_len(dm_in uint16 u16Port, dm_in const char *pcRawReq,
                                dm_in size_t uReqLen, dm_out dv_sb_st *pstResp)
{
  dm_loop_st stLoop;
  dv__http_cli_st stCli;
  struct sockaddr_in stAddr;
  int iStatus = -1;

  dv_sb_clear(pstResp);
  memset(&stCli, 0, sizeof(stCli));
  stCli.pcReq = pcRawReq;
  stCli.uReqLen = uReqLen;
  stCli.pstResp = pstResp;
  if (0 != dm_loop_init(&stLoop))
  {
    return -1;
  }
  (void)dm_tcp_init(&stLoop, &stCli.stTcp);
  stCli.stTcp.data = &stCli;
  stCli.stConn.data = &stCli;
  (void)dm_ip4_addr("127.0.0.1", (int)u16Port, &stAddr);
  (void)dm_tcp_connect(&stCli.stConn, &stCli.stTcp, (const struct sockaddr *)&stAddr, dv__cli_conn);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  if ((NULL != pstResp->pcData) && (0 == strncmp(pstResp->pcData, "HTTP/1.1 ", 9u)))
  {
    iStatus = (int)strtol(pstResp->pcData + 9, NULL, 10);
  }
  return iStatus;
}

static int dv__http_raw_req(dm_in uint16 u16Port, dm_in const char *pcRawReq,
                            dm_out dv_sb_st *pstResp)
{
  return dv__http_raw_req_len(u16Port, pcRawReq, strlen(pcRawReq), pstResp);
}

/* ==========================================================================
 * 2. TC-VID-10: 受控子进程（成功/非零/信号崩溃/超时防僵尸/安全拦截）+ 真实 ffmpeg
 * ========================================================================== */

static void dv__test_tc10_spawn(dm_io dv__itest_st *pstT)
{
  dv_sb_st stSRoot;
  dv_sb_st stOutDir;
  dv_sb_st stP;
  dv_sb_st stArt;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  char acSha64[65];

  dv_err_clear(&stErr);
  dv_sb_init(&stSRoot);
  dv_sb_init(&stOutDir);
  dv_sb_init(&stP);
  dv_sb_init(&stArt);

  (void)dv_plat_path_join(&stSRoot, pstT->acTmpDir, "scripts_root");
  (void)dv_plat_path_join(&stOutDir, pstT->acTmpDir, "outside_dir");
  (void)dv_plat_path_join(&stArt, pstT->acTmpDir, "ext_out.txt");

  /* 1) 正常脚本 + 输出产物 SHA-256 */
  (void)dv_plat_path_join(&stP, stSRoot.pcData, "ok_gen.py");
  DV_IASSERT(pstT,
             dv__iwrite(stP.pcData,
                        "import sys, pathlib\n"
                        "pathlib.Path(sys.argv[1]).write_text('EXT_OK', encoding='utf-8')\n"
                        "print('hello_ext')\n"),
             "write ok_gen.py");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "tool", "python");
  dv_jset_str(pstArgs, "script", "ok_gen.py");
  dv_jset_str(pstArgs, "scripts_root", stSRoot.pcData);
  {
    dv_json_st *pstA = dv_json_new_arr();
    dv_json_st *pstO = dv_json_new_arr();
    (void)dv_json_arr_push(pstA, dv_json_new_str(stArt.pcData));
    (void)dv_json_arr_push(pstO, dv_json_new_str(stArt.pcData));
    (void)dv_json_obj_set(pstArgs, "args", pstA);
    (void)dv_json_obj_set(pstArgs, "output_files", pstO);
  }
  DV_IASSERT(pstT, DV_ERR_OK == dv_mod_external(pstArgs, &pstOut, &stErr), "ok_gen passes");
  DV_IASSERT(pstT, DV_ERR_OK == dv_plat_sha256_file_hex(stArt.pcData, acSha64), "sha ext_out");
  {
    const dv_json_st *pstOuts = dv_json_obj_get(pstOut, "outputs");
    const char *pcGotSha = ((NULL != pstOuts) && (pstOuts->u.stArr.uLen == 1u))
                               ? dv_jget_str(pstOuts->u.stArr.ppstItems[0], "sha256")
                               : NULL;
    DV_IASSERT(pstT, (NULL != pcGotSha) && (0 == strcmp(pcGotSha, acSha64)),
               "external output sha256 exact match");
  }
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* 2) 非零退出失败 */
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, stSRoot.pcData, "fail_rc.py");
  DV_IASSERT(pstT, dv__iwrite(stP.pcData, "import sys\nsys.exit(7)\n"), "write fail_rc.py");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "script", "fail_rc.py");
  dv_jset_str(pstArgs, "scripts_root", stSRoot.pcData);
  DV_IASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_external(pstArgs, &pstOut, &stErr), "fail_rc fails");
  {
    int64 i64Ec = 0;
    DV_IASSERT(pstT, dv_jget_i64(pstOut, "exit_code", &i64Ec) && (7 == i64Ec), "exit_code==7");
  }
  dv_json_free(pstOut);

  /* 3) 信号崩溃（SIGKILL） */
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, stSRoot.pcData, "crash_sig.py");
  DV_IASSERT(pstT,
             dv__iwrite(stP.pcData, "import os, signal\nos.kill(os.getpid(), signal.SIGKILL)\n"),
             "write crash_sig.py");
  dv_jset_str(pstArgs, "script", "crash_sig.py");
  DV_IASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_external(pstArgs, &pstOut, &stErr), "crash fails");
  {
    int64 i64Sig = 0;
    DV_IASSERT(pstT, dv_jget_i64(pstOut, "term_signal", &i64Sig) && (i64Sig > 0), "term_signal>0");
  }
  dv_json_free(pstOut);

  /* 4) 超时强杀（含孙进程持有管道防挂死与 0 僵尸） */
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, stSRoot.pcData, "hang_timeout.py");
  DV_IASSERT(pstT,
             dv__iwrite(stP.pcData,
                        "import signal, time, subprocess, sys\n"
                        "signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
                        "subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(0.5)'])\n"
                        "time.sleep(10)\n"),
             "write hang_timeout.py");
  dv_jset_str(pstArgs, "script", "hang_timeout.py");
  dv_jset_int(pstArgs, "timeout_ms", 200);
  {
    int64 i64T0 = dv_plat_now_ms();
    int64 i64Dt = 0;
    DV_IASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_external(pstArgs, &pstOut, &stErr),
               "timeout fails");
    i64Dt = dv_plat_now_ms() - i64T0;
    DV_IASSERT(pstT, DM_TRUE == dv_jget_bool(pstOut, "timed_out", DM_FALSE), "timed_out==true");
    DV_IASSERT(pstT, i64Dt < 6000, "timeout finishes without hanging on grandchild pipe");
  }
  /* W5C-08: 派生 sleep 30 孙进程持管道后立刻 exit(0)，必须在 < 2s 内返回不挂死且 0 泄漏 */
  dv_json_free(pstOut);
  pstOut = NULL;
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, stSRoot.pcData, "grandchild_pipe.py");
  DV_IASSERT(pstT,
             dv__iwrite(stP.pcData,
                        "import subprocess, sys\n"
                        "subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'])\n"
                        "print('parent_done', flush=True)\n"
                        "sys.exit(0)\n"),
             "write grandchild_pipe.py");
  dv_jset_str(pstArgs, "script", "grandchild_pipe.py");
  dv_jset_int(pstArgs, "timeout_ms", 5000);
  {
    int64 i64T0 = dv_plat_now_ms();
    int64 i64Dt = 0;
    DV_IASSERT(pstT, DV_ERR_OK == dv_mod_external(pstArgs, &pstOut, &stErr),
               "W5C-08 grandchild pipe parent exit 0 succeeds");
    i64Dt = dv_plat_now_ms() - i64T0;
    DV_IASSERT(pstT, i64Dt < 2000, "W5C-08 returns in < 2s despite sleep-30 grandchild");
    DV_IASSERT(pstT, DM_FALSE == dv_jget_bool(pstOut, "timed_out", DM_TRUE),
               "W5C-08 not marked timed_out");
  }
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  dv_sb_free(&stSRoot);
  dv_sb_free(&stOutDir);
  dv_sb_free(&stP);
  dv_sb_free(&stArt);
  return;
}

static void dv__test_tc10_spawn_security(dm_io dv__itest_st *pstT)
{
  dv_sb_st stSRoot;
  dv_sb_st stOutDir;
  dv_sb_st stP;
  dv_sb_st stArt;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  dv_sb_init(&stSRoot);
  dv_sb_init(&stOutDir);
  dv_sb_init(&stP);
  dv_sb_init(&stArt);
  (void)dv_plat_path_join(&stSRoot, pstT->acTmpDir, "scripts_root");
  (void)dv_plat_path_join(&stOutDir, pstT->acTmpDir, "outside_dir");
  (void)dv_plat_path_join(&stArt, pstT->acTmpDir, "ext_out.txt");

  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "scripts_root", stSRoot.pcData);
  /* 5) 安全负测：-c / .. / 非 .py / 符号链接逃逸 / 非法 ffmpeg 预设 */
  dv_jset_str(pstArgs, "script", "-c");
  DV_IASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_external(pstArgs, &pstOut, &stErr), "-c forbidden");
  dv_jset_str(pstArgs, "script", "../outside.py");
  DV_IASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_external(pstArgs, &pstOut, &stErr), ".. forbidden");
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, stSRoot.pcData, "bad.sh");
  DV_IASSERT(pstT, dv__iwrite(stP.pcData, "echo hi\n"), "write bad.sh");
  dv_jset_str(pstArgs, "script", "bad.sh");
  DV_IASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_external(pstArgs, &pstOut, &stErr), ".sh forbidden");

  /* 符号链接逃逸：scripts_root/link_esc.py -> outside_dir/evil.py */
  {
    dv_sb_st stEvil;
    dv_sb_st stLink;
    dm_fs_st stSym;
    dv_sb_init(&stEvil);
    dv_sb_init(&stLink);
    (void)dv_plat_path_join(&stEvil, stOutDir.pcData, "evil.py");
    (void)dv_plat_path_join(&stLink, stSRoot.pcData, "link_esc.py");
    DV_IASSERT(pstT, dv__iwrite(stEvil.pcData, "print('escaped')\n"), "write evil.py");
    dv_plat_unlink(stLink.pcData);
    memset(&stSym, 0, sizeof(stSym));
    if (0 == dm_fs_symlink(NULL, &stSym, stEvil.pcData, stLink.pcData, 0, NULL))
    {
      dv_jset_str(pstArgs, "script", "link_esc.py");
      DV_IASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_external(pstArgs, &pstOut, &stErr),
                 "symlink escape forbidden");
    }
    dm_fs_req_cleanup(&stSym);
    dv_sb_free(&stEvil);
    dv_sb_free(&stLink);
  }
  dv_json_free(pstArgs);

  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "tool", "ffmpeg");
  dv_jset_str(pstArgs, "preset", "transcode");
  dv_jset_str(pstArgs, "media", stArt.pcData);
  DV_IASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_external(pstArgs, &pstOut, &stErr),
             "arbitrary ffmpeg preset forbidden");
  dv_json_free(pstArgs);

  dv_sb_free(&stSRoot);
  dv_sb_free(&stOutDir);
  dv_sb_free(&stP);
  dv_sb_free(&stArt);
  return;
}

static void dv__test_tc10_real_ffmpeg(dm_io dv__itest_st *pstT)
{
  dv_sb_st stCleanMp4;
  dv_sb_st stBlackMp4;
  dv_media_probe_res_st stRes;
  dv_error_st stErr;

  if (DM_FALSE == dv__has_cmd("ffmpeg", "-version"))
  {
    (void)printf("[SKIP] ffmpeg not found in PATH; skipping real media_probe check\n");
    return;
  }
  dv_err_clear(&stErr);
  dv_sb_init(&stCleanMp4);
  dv_sb_init(&stBlackMp4);
  {
    dv_sb_st stDelDir;
    dv_sb_init(&stDelDir);
    (void)dv_plat_path_join(&stDelDir, pstT->acTmpDir, "s7_ff_proj/deliver");
    (void)dv_plat_mkdir_p(stDelDir.pcData);
    (void)dv_plat_path_join(&stCleanMp4, stDelDir.pcData, "clean_2s.mp4");
    (void)dv_plat_path_join(&stBlackMp4, stDelDir.pcData, "black_splice_2s.mp4");
    dv_sb_free(&stDelDir);
  }

  /* 生成 2 秒 30fps 正常测试成片（蓝屏 + 440Hz -16dB 正弦波） */
  {
    const char *apcArgv[] = {"ffmpeg",
                             "-y",
                             "-f",
                             "lavfi",
                             "-i",
                             "color=c=blue:s=160x90:r=30:d=2",
                             "-f",
                             "lavfi",
                             "-i",
                             "sine=frequency=440:sample_rate=48000:duration=2",
                             "-af",
                             "volume=-16dB",
                             "-c:v",
                             "libx264",
                             "-pix_fmt",
                             "yuv420p",
                             "-c:a",
                             "aac",
                             stCleanMp4.pcData,
                             NULL};
    dv_spawn_cfg_st stCfg;
    dv_spawn_res_st stS;
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = "ffmpeg";
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 30000u;
    DV_IASSERT(pstT, (DV_ERR_OK == dv_plat_spawn_sync(&stCfg, &stS)) && (0 == stS.i64ExitCode),
               "ffmpeg generate clean_2s.mp4");
    dv_spawn_res_free(&stS);
  }
  DV_IASSERT(pstT, DV_ERR_OK == dv_media_probe_run(stCleanMp4.pcData, NULL, &stRes, &stErr),
             "real ffmpeg media_probe clean ok");
  DV_IASSERT(pstT, DM_TRUE == stRes.bHasLufs, "ebur128 measured LUFS");
  DV_IASSERT(pstT, DM_TRUE == stRes.bHasPeak, "ebur128 measured Peak");
  DV_IASSERT(pstT, (DM_TRUE == stRes.bBlackOk) && (0u == stRes.uLoneBlackCount),
             "clean_2s.mp4 has 0 lone blackframes");

  /* 生成第 30 帧（t=1.0s）插 1 帧纯黑的测试视频，实测孤立黑帧必拦 */
  {
    const char *apcArgv[] = {"ffmpeg",
                             "-y",
                             "-f",
                             "lavfi",
                             "-i",
                             "color=c=blue:s=160x90:r=30:d=2",
                             "-f",
                             "lavfi",
                             "-i",
                             "sine=frequency=440:sample_rate=48000:duration=2",
                             "-vf",
                             "drawbox=x=0:y=0:w=iw:h=ih:color=black@1.0:t=fill:enable='eq(n,30)'",
                             "-c:v",
                             "libx264",
                             "-pix_fmt",
                             "yuv420p",
                             "-c:a",
                             "aac",
                             stBlackMp4.pcData,
                             NULL};
    dv_spawn_cfg_st stCfg;
    dv_spawn_res_st stS;
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = "ffmpeg";
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 30000u;
    DV_IASSERT(pstT, (DV_ERR_OK == dv_plat_spawn_sync(&stCfg, &stS)) && (0 == stS.i64ExitCode),
               "ffmpeg generate black_splice_2s.mp4");
    dv_spawn_res_free(&stS);
  }
  DV_IASSERT(pstT, DV_ERR_OK == dv_media_probe_run(stBlackMp4.pcData, NULL, &stRes, &stErr),
             "real ffmpeg media_probe black ok");
  DV_IASSERT(pstT, stRes.uLoneBlackCount >= 1u, "1-frame black splice caught as lone blackframe");

  /* 端到端通过 vid_gate S7（不传 skip_media_probe）验证真实 ffmpeg 接入 S7 门禁（放行与拦截） */
  {
    dv_sb_st stProj;
    dv_sb_st stP;
    dv_json_st *pstArgs = NULL;
    dv_json_st *pstOut = NULL;
    dv_sb_init(&stProj);
    dv_sb_init(&stP);
    (void)dv_plat_path_join(&stProj, pstT->acTmpDir, "s7_ff_proj");
    (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                        stProj.pcData);
    DV_IASSERT(pstT, dv__iwrite(stP.pcData, "{\"deliver\":\"clean_2s.mp4\"}"),
               "write s7_ff clean decision");
    pstArgs = dv_json_new_obj();
    dv_jset_str(pstArgs, "project", stProj.pcData);
    dv_jset_str(pstArgs, "stage", "S7");
    dv_jset_str(pstArgs, "ver", "v1");
    (void)dv_mod_gate(pstArgs, "qa", &pstOut, &stErr);
    {
      dv_sb_st stSer;
      dv_sb_init(&stSer);
      (void)dv_json_serialize(pstOut, &stSer);
      DV_IASSERT(pstT, (NULL != stSer.pcData) && (NULL != strstr(stSer.pcData, "0 lone")),
                 "S7 real media_probe clean_2s reports 0 lone blackframes");
      dv_sb_free(&stSer);
    }
    dv_json_free(pstOut);

    DV_IASSERT(pstT, dv__iwrite(stP.pcData, "{\"deliver\":\"black_splice_2s.mp4\"}"),
               "write s7_ff black decision");
    DV_IASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
               "S7 real media_probe blocks 1-frame black splice");
    {
      dv_sb_st stSer;
      dv_sb_init(&stSer);
      (void)dv_json_serialize(pstOut, &stSer);
      DV_IASSERT(pstT, (NULL != stSer.pcData) && (NULL != strstr(stSer.pcData, "1 lone")),
                 "S7 real media_probe reports 1 lone blackframe");
      dv_sb_free(&stSer);
    }
    dv_json_free(pstOut);
    dv_json_free(pstArgs);
    dv_sb_free(&stProj);
    dv_sb_free(&stP);
  }

  dv_sb_free(&stCleanMp4);
  dv_sb_free(&stBlackMp4);
  return;
}

/* ==========================================================================
 * 3. TC-VID-11: 脱敏 S4-S8 CLI 全链路 + 真实 dao finish sha12 对齐
 * ========================================================================== */

static void dv__build_sanitized_project(dm_io dv__itest_st *pstT, dm_in const char *pcProj,
                                        dm_out char acDeliverSha12[13],
                                        dm_out dv_sb_st *pstDeliverPath)
{
  dv_sb_st stP;
  dv_sb_st stEdlP;
  dv_error_st stErr;
  char acSha64[65];
  char acEdlSha[13];
  char acQaSha[65];
  char acQaSha12[13];

  dv_err_clear(&stErr);
  dv_sb_init(&stP);
  dv_sb_init(&stEdlP);
  dv_sb_clear(pstDeliverPath);

  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      pcProj);
  DV_IASSERT(pstT,
             dv__iwrite(stP.pcData,
                        "{\"deliver\":\"ep_clean.mp4\","
                        "\"channel\":{\"lufs\":-14.0,\"lufs_tol\":1.0,\"true_peak_max\":-1.0},"
                        "\"narr\":{\"tempo\":{\"*\":1.0}},\"host_speed\":{\"P01\":1.0}}"),
             "S4-S8 decision");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/plan_v1.json", pcProj);
  DV_IASSERT(pstT, dv__iwrite(stP.pcData, "{\"host\":[{\"a\":[\"P01\"]}]}"), "S4-S8 plan_v1");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_cfg_v1.json", pcProj);
  DV_IASSERT(pstT, dv__iwrite(stP.pcData, "{\"ids\":[\"P01\"],\"tempo\":{\"P01\":1.0}}"),
             "narr_cfg");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_timing_v1.json", pcProj);
  DV_IASSERT(pstT, dv__iwrite(stP.pcData, "{\"END\":2.0}"), "narr_timing");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/words_v1.json", pcProj);
  DV_IASSERT(pstT, dv__iwrite(stP.pcData, "{\"P01\":[{\"w\":\"ok\"}]}"), "words");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narration_v1.wav", pcProj);
  DV_IASSERT(pstT, dv__write_wav_2s(stP.pcData), "narration wav");

  (void)dv_sb_appendf(&stEdlP, "%s/review/v1/edl_v1.json", pcProj);
  DV_IASSERT(pstT,
             dv__iwrite(stEdlP.pcData,
                        "{\"END\":2.0,\"fps\":30,\"segs\":[{\"kind\":\"host\",\"p\":\"P01\","
                        "\"t0\":0.0,\"t1\":4.0,\"scale\":100}]}"),
             "edl_v1");
  DV_IASSERT(pstT, DV_ERR_OK == dv_edl_sha_file(stEdlP.pcData, acEdlSha, &stErr), "edl_sha");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/S6_\xe7\xb2\x97\xe5\x89\xaa\xe8\xa6\x81\xe7\x82\xb9"
                      "\xe8\xa1\xa8_v1.md",
                      pcProj);
  DV_IASSERT(pstT, dv__iwrite(stP.pcData, "# notes v1\n"), "S6 notes");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S6_v1.md",
                      pcProj);
  {
    dv_sb_st stMd;
    dv_sb_init(&stMd);
    (void)dv_sb_appendf(&stMd, "edl_sha: %s\n\xe7\xbb\x93\xe8\xae\xba: \xe9\x80\x9a\xe8\xbf\x87\n",
                        acEdlSha);
    DV_IASSERT(pstT, dv__iwrite(stP.pcData, stMd.pcData), "S6 review");
    dv_sb_free(&stMd);
  }

  (void)dv_sb_appendf(pstDeliverPath, "%s/deliver/ep_clean.mp4", pcProj);
  DV_IASSERT(pstT, dv__iwrite(pstDeliverPath->pcData, "SANITIZED_DELIVERABLE_BYTES_001"),
             "deliverable");
  DV_IASSERT(pstT, DV_ERR_OK == dv_plat_sha256_file_hex(pstDeliverPath->pcData, acSha64),
             "sha deliver");
  memcpy(acDeliverSha12, acSha64, 12u);
  acDeliverSha12[12] = '\0';

  {
    static const char *const s_apcQa[4] = {"motion", "cadence", "continuity", "levels"};
    size_t uI = 0u;
    for (uI = 0u; uI < 4u; uI++)
    {
      dv_sb_clear(&stP);
      (void)dv_sb_appendf(&stP, "%s/tmp/qa_v1/%s.json", pcProj, s_apcQa[uI]);
      DV_IASSERT(pstT, dv__iwrite(stP.pcData, "{\"ok\":true}"), "qa json");
    }
    DV_IASSERT(pstT, DV_ERR_OK == dv_plat_sha256_file_hex(stP.pcData, acQaSha), "qa sha");
    memcpy(acQaSha12, acQaSha, 12u);
    acQaSha12[12] = '\0';
  }
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/S7_qa\xe5\x80\x99\xe9\x80"
                      "\x89\xe7\xbb\x93\xe8\xae\xba_v1.json",
                      pcProj);
  {
    dv_sb_st stJ;
    dv_sb_init(&stJ);
    (void)dv_sb_appendf(&stJ,
                        "{\"sha\":\"%s\",\"\xe7\xbb\x93\xe8\xae\xba\":\"\xe9\x80\x9a\xe8"
                        "\xbf\x87\"}",
                        acQaSha12);
    DV_IASSERT(pstT, dv__iwrite(stP.pcData, stJ.pcData), "qa verdict");
    dv_sb_free(&stJ);
  }
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/subcheck_v1.json", pcProj);
  DV_IASSERT(pstT, dv__iwrite(stP.pcData, "{\"ok\":true}"), "S7 subcheck_v1.json");
  {
    static const char *const s_apcMds[3] = {
        "production/\xe6\xa0\xb8\xe5\xaf\xb9/"
        "\xe7\x8b\xac\xe7\xab\x8b\xe5\xa4\x8d\xe6\x9f\xa5_S7_v1.md",
        "production/\xe6\xa0\xb8\xe5\xaf\xb9/S8_CutBuddy\xe6\xa0\xb8\xe5\xaf\xb9_v1.md",
        "production/\xe6\xa0\xb8\xe5\xaf\xb9/"
        "\xe7\x8b\xac\xe7\xab\x8b\xe5\xa4\x8d\xe6\x9f\xa5_S8_v1.md"};
    size_t uI = 0u;
    dv_sb_st stMd;
    dv_sb_init(&stMd);
    (void)dv_sb_appendf(&stMd,
                        "sha: %s\n\xe7\xbb\x93\xe8\xae\xba\xef\xbc\x9a\xe9\x80\x9a\xe8"
                        "\xbf\x87\n",
                        acDeliverSha12);
    for (uI = 0u; uI < 3u; uI++)
    {
      dv_sb_clear(&stP);
      (void)dv_plat_path_join(&stP, pcProj, s_apcMds[uI]);
      DV_IASSERT(pstT, dv__iwrite(stP.pcData, stMd.pcData), "write S7/S8 review");
    }
    dv_sb_free(&stMd);
  }
  dv_sb_free(&stP);
  dv_sb_free(&stEdlP);
  return;
}

typedef struct
{
  const char *pcDir;
  const char *pcNeedle;
  bool_t bFound;
} dv__jsonl_find_st;

static int dv__jsonl_find_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dv__jsonl_find_st *pstF = (dv__jsonl_find_st *)pvUser;
  dv_sb_st stP;
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dv_error_st stIgn;

  if ((DV_DIRENT_DIR == iType) || (DM_FALSE == dv_str_ends_with_ci(pcName, ".jsonl")))
  {
    return 0;
  }
  dv_sb_init(&stP);
  dv_err_clear(&stIgn);
  (void)dv_plat_path_join(&stP, pstF->pcDir, pcName);
  if (DV_ERR_OK == dv_plat_read_file(stP.pcData, DV_MAX_SMALL_BYTES, &pcRaw, &uLen, &stIgn))
  {
    if ((NULL != strstr(pcRaw, "\"finished\"")) && (NULL != strstr(pcRaw, pstF->pcNeedle)))
    {
      pstF->bFound = DM_TRUE;
    }
    dv_plat_free_file_buf(pcRaw);
  }
  dv_sb_free(&stP);
  return (DM_TRUE == pstF->bFound) ? 1 : 0;
}

static void dv__test_tc11_dao_finish_bridge(dm_io dv__itest_st *pstT, dm_in const char *pcDeliver,
                                            dm_in const char *pcSha12)
{
  char acDaoEnv[512];
  const char *pcDaoBin = "dao";
  dv_sb_st stDaoRoot;
  dv_sb_st stRecDir;
  dv_sb_st stP;
  dv_sb_st stArg;
  dv_spawn_cfg_st stCfg;
  dv_spawn_res_st stRes;
  dv_json_st *pstDoc = NULL;
  dv_error_st stErr;
  const char *pcTaskId = NULL;

  if ((0 == dv_plat_getenv("DAO_BIN", acDaoEnv, sizeof(acDaoEnv))) && ('\0' != acDaoEnv[0]))
  {
    pcDaoBin = acDaoEnv;
  }
  if (DM_FALSE == dv__has_cmd(pcDaoBin, "-V"))
  {
    (void)printf("[SKIP] dao CLI not found in PATH or DAO_BIN; skipping dao_finish bridge\n");
    return;
  }
  dv_err_clear(&stErr);
  dv_sb_init(&stDaoRoot);
  dv_sb_init(&stRecDir);
  dv_sb_init(&stP);
  dv_sb_init(&stArg);
  (void)dv_plat_path_join(&stDaoRoot, pstT->acTmpDir, "dao_sandbox");
  (void)dv_plat_path_join(&stRecDir, stDaoRoot.pcData, "yong/video-flow/data/records");
  (void)dv_plat_path_join(&stP, stDaoRoot.pcData, "yong/video-flow/dao/public/dao-vid-demo.md");
  DV_IASSERT(
      pstT,
      dv__iwrite(stP.pcData,
                 "---\nid: dao-vid-demo\nname: Demo Vid Dao\nlayer: \xe9\x81\x93\n"
                 "scope: [\xe5\x85\xa8\xe5\x91\x98]\nwhen: test\nstatus: \xe6\xad\xa3\xe5"
                 "\xbc\x8f\nparent: \"\"\n---\n"
                 "## \xe5\x8e\x9f\xe5\x88\x99\n1. ok\n"
                 "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. check deliverable\n"
                 "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\n- none\n"
                 "## \xe7\xa4\xba\xe4\xbe\x8b\n- ok\n"
                 "## \xe4\xb8\x8d\xe9\x80\x82\xe7\x94\xa8\n- none\n"
                 "## \xe8\xbe\x93\xe5\x85\xa5\xe4\xb8\x8e\xe4\xba\xa4\xe4\xbb\x98\n- mp4\n"
                 "## \xe4\xbf\xae\xe8\xae\xa2\xe5\x8e\x86\xe5\x8f\xb2\n- v1\n"
                 "## \xe5\xbd\xb1\xe5\x93\x8d\xe9\x9d\xa2\n- test\n"),
      "write minimal dao card");
  (void)dv_plat_mkdir_p(stRecDir.pcData);

  {
    const char *apcStart[] = {pcDaoBin,
                              "--root",
                              stDaoRoot.pcData,
                              "--flow",
                              "video-flow",
                              "--name",
                              "qa",
                              "dao_start_task",
                              "--args",
                              "{\"episode\":\"EP00\",\"subtask\":\"S7-check\",\"stage\":\"S7\","
                              "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"goal\":\"verify sha12\"}",
                              NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcDaoBin;
    stCfg.ppcArgv = apcStart;
    stCfg.u32TimeoutMs = 10000u;
    DV_IASSERT(pstT, (DV_ERR_OK == dv_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
               "dao_start_task ok");
    if ((NULL != stRes.stStdout.pcData) &&
        (DV_ERR_OK == dv_json_parse(stRes.stStdout.pcData, &pstDoc, &stErr)))
    {
      pcTaskId = dv_jget_str(pstDoc, "task");
    }
    dv_spawn_res_free(&stRes);
  }
  DV_IASSERT(pstT, (NULL != pcTaskId) && ('\0' != pcTaskId[0]), "dao_start_task returned task id");
  if ((NULL != pcTaskId) && ('\0' != pcTaskId[0]))
  {
    dv_sb_clear(&stArg);
    (void)dv_sb_appendf(&stArg, "{\"task\":\"%s\",\"card\":\"dao-vid-demo\"}", pcTaskId);
    {
      const char *apcSel[] = {pcDaoBin, "--root", stDaoRoot.pcData, "--flow", "video-flow",
                              "--name", "qa",     "dao_select",     "--args", stArg.pcData,
                              NULL};
      stCfg.ppcArgv = apcSel;
      DV_IASSERT(pstT,
                 (DV_ERR_OK == dv_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
                 "dao_select ok");
      dv_spawn_res_free(&stRes);
    }
    dv_sb_clear(&stArg);
    (void)dv_sb_appendf(&stArg,
                        "{\"task\":\"%s\",\"exit_code\":0,\"evidence\":[\"%s\"],"
                        "\"checklist\":{\"dao-vid-demo\":[1]}}",
                        pcTaskId, pcDeliver);
    {
      const char *apcBf[] = {pcDaoBin, "--root", stDaoRoot.pcData, "--flow", "video-flow",
                             "--name", "qa",     "dao_backfill",   "--args", stArg.pcData,
                             NULL};
      stCfg.ppcArgv = apcBf;
      DV_IASSERT(pstT,
                 (DV_ERR_OK == dv_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
                 "dao_backfill ok");
      dv_spawn_res_free(&stRes);
    }
    dv_sb_clear(&stArg);
    (void)dv_sb_appendf(
        &stArg, "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"checklist\":{\"dao-vid-demo\":[1]}}",
        pcTaskId, pcDeliver);
    {
      const char *apcFin[] = {pcDaoBin, "--root", stDaoRoot.pcData, "--flow", "video-flow",
                              "--name", "qa",     "dao_finish",     "--args", stArg.pcData,
                              NULL};
      dv__jsonl_find_st stFind;
      stCfg.ppcArgv = apcFin;
      DV_IASSERT(pstT,
                 (DV_ERR_OK == dv_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
                 "dao_finish ok");
      dv_spawn_res_free(&stRes);
      stFind.pcDir = stRecDir.pcData;
      stFind.pcNeedle = pcSha12;
      stFind.bFound = DM_FALSE;
      (void)dv_plat_scandir(stRecDir.pcData, dv__jsonl_find_cb, &stFind);
      DV_IASSERT(pstT, DM_TRUE == stFind.bFound,
                 "TC-VID-11 dao_finish JSONL sha12 matches dao-video outputs[].sha12");
    }
  }
  dv_json_free(pstDoc);
  dv_sb_free(&stDaoRoot);
  dv_sb_free(&stRecDir);
  dv_sb_free(&stP);
  dv_sb_free(&stArg);
  return;
}

static void dv__test_tc11_cli_and_dao_finish(dm_io dv__itest_st *pstT, dm_in const char *pcProj)
{
  static const char *const s_apcStages[5] = {"S4", "S5", "S6", "S7", "S8"};
  char acDeliverSha12[13];
  dv_sb_st stDeliverP;
  size_t uI = 0u;

  dv_sb_init(&stDeliverP);
  dv__build_sanitized_project(pstT, pcProj, acDeliverSha12, &stDeliverP);

  /* 逐阶段调用真实 dao-video CLI 跑通 S4-S8 */
  for (uI = 0u; uI < 5u; uI++)
  {
    const char *apcArgv[12] = {
        pstT->acBin, "gate", "--project",          pcProj,   "--stage", s_apcStages[uI],
        "--ver",     "v1",   "--skip-media-probe", "--json", NULL,      NULL};
    dv_spawn_cfg_st stCfg;
    dv_spawn_res_st stRes;
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pstT->acBin;
    stCfg.ppcArgv = apcArgv;
    stCfg.u32TimeoutMs = 10000u;
    DV_IASSERT(pstT, (DV_ERR_OK == dv_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
               "CLI gate S4-S8 exit 0");
    if (3u == uI)
    {
      DV_IASSERT(pstT,
                 (NULL != stRes.stStdout.pcData) &&
                     (NULL != strstr(stRes.stStdout.pcData, acDeliverSha12)),
                 "CLI S7 outputs[] contains exact sha12");
    }
    dv_spawn_res_free(&stRes);
  }

  /* W5C-11: CLI sub-diff --check-duration false --slack 0.25 参数透传 */
  {
    const char *apcSub[] = {pstT->acBin, "sub-diff", "--check-duration", "false",
                            "--slack",   "0.25",     "--json",           NULL};
    dv_spawn_cfg_st stCfg;
    dv_spawn_res_st stRes;
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pstT->acBin;
    stCfg.ppcArgv = apcSub;
    stCfg.u32TimeoutMs = 5000u;
    DV_IASSERT(pstT, (DV_ERR_OK == dv_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
               "W5C-11 CLI sub-diff --check-duration false --slack 0.25 exit 0");
    dv_spawn_res_free(&stRes);
  }

  /* W5C-09: vid_handoff 悬空符号链接指向 base_dir 外 -> DV_ERR_FORBIDDEN */
  {
    dv_sb_st stHDir;
    dv_sb_st stSym;
    dv_sb_st stHo;
    dm_fs_st stFs;
    dv_json_st *pstArgs = NULL;
    dv_json_st *pstOut = NULL;
    dv_error_st stErr;
    dv_err_clear(&stErr);
    dv_sb_init(&stHDir);
    dv_sb_init(&stSym);
    dv_sb_init(&stHo);
    (void)dv_plat_path_join(&stHDir, pstT->acTmpDir, "ho_dangling_box");
    (void)dv_plat_mkdir_p(stHDir.pcData);
    (void)dv_plat_path_join(&stSym, stHDir.pcData, "dangling_out.bin");
    dv_plat_unlink(stSym.pcData);
    memset(&stFs, 0, sizeof(stFs));
    (void)dm_fs_symlink(NULL, &stFs, "/tmp/nonexistent_outside_w5c09_target", stSym.pcData, 0,
                        NULL);
    dm_fs_req_cleanup(&stFs);
    (void)dv_plat_path_join(&stHo, stHDir.pcData, "ho_dangling.json");
    DV_IASSERT(pstT,
               dv__iwrite(stHo.pcData, "{\"artifacts\":[{\"name\":\"dangling_out.bin\","
                                       "\"path\":\"dangling_out.bin\"}]}"),
               "write dangling handoff");
    pstArgs = dv_json_new_obj();
    dv_jset_str(pstArgs, "handoff", stHo.pcData);
    dv_jset_str(pstArgs, "base_dir", stHDir.pcData);
    DV_IASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_handoff(pstArgs, &pstOut, &stErr),
               "W5C-09 dangling symlink outside base_dir -> FORBIDDEN");
    dv_json_free(pstOut);
    dv_json_free(pstArgs);
    dv_plat_unlink(stSym.pcData);
    dv_sb_free(&stHDir);
    dv_sb_free(&stSym);
    dv_sb_free(&stHo);
  }

  dv__test_tc11_dao_finish_bridge(pstT, stDeliverP.pcData, acDeliverSha12);
  dv_sb_free(&stDeliverP);
  return;
}

/* ==========================================================================
 * 4. HTTP 端到端与全安全负测（401 / 403 Host/CORS/路径穿越/符号链接 / 400 %/%00 / 200 / 0 UAF）
 * ========================================================================== */

static void dv__run_http_proto_checks(dm_io dv__itest_st *pstT, dm_in const char *pcTok)
{
  dv_sb_st stReq;
  dv_sb_st stResp;

  dv_sb_init(&stReq);
  dv_sb_init(&stResp);

  /* 1. GET /api/health 免鉴权 200 */
  DV_IASSERT(pstT,
             200 == dv__http_raw_req(DV__TEST_HTTP_PORT,
                                     "GET /api/health HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n\r\n",
                                     &stResp),
             "HTTP health 200");
  DV_IASSERT(pstT, (NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "\"dao-video\"")),
             "HTTP health service name");

  /* 2. 缺/错 Token -> 401 */
  DV_IASSERT(
      pstT,
      401 == dv__http_raw_req(
                 DV__TEST_HTTP_PORT,
                 "POST /api/gate HTTP/1.1\r\nHost: 127.0.0.1:18966\r\nContent-Length: 2\r\n\r\n{}",
                 &stResp),
      "HTTP missing token 401");
  DV_IASSERT(
      pstT,
      401 == dv__http_raw_req(DV__TEST_HTTP_PORT,
                              "POST /api/gate HTTP/1.1\r\nHost: 127.0.0.1:18966\r\nX-Dao-Token: "
                              "wrong\r\nContent-Length: 2\r\n\r\n{}",
                              &stResp),
      "HTTP wrong token 401");

  /* 3. 恶意 Host -> 403 */
  DV_IASSERT(pstT,
             403 == dv__http_raw_req(DV__TEST_HTTP_PORT,
                                     "GET /api/health HTTP/1.1\r\nHost: evil.com:18966\r\n\r\n",
                                     &stResp),
             "HTTP evil host 403");
  DV_IASSERT(pstT,
             403 == dv__http_raw_req(DV__TEST_HTTP_PORT,
                                     "GET /api/health HTTP/1.1\r\nHost: 127.0.0.1@evil.com\r\n\r\n",
                                     &stResp),
             "HTTP @ host 403");

  /* 4. 重复 Content-Length / 非法 Header 名 / W5C-04 头部内嵌 NUL -> 400 */
  DV_IASSERT(
      pstT,
      400 == dv__http_raw_req(DV__TEST_HTTP_PORT,
                              "POST /api/gate HTTP/1.1\r\nHost: 127.0.0.1:18966\r\nContent-Length: "
                              "2\r\nContent-Length: 2\r\n\r\n{}",
                              &stResp),
      "HTTP dup content-length 400");
  DV_IASSERT(pstT,
             400 ==
                 dv__http_raw_req(
                     DV__TEST_HTTP_PORT,
                     "GET /api/health HTTP/1.1\r\nHost: 127.0.0.1:18966\r\nBad Header: x\r\n\r\n",
                     &stResp),
             "HTTP invalid header name 400");
  {
    static const char s_acNulReq[] =
        "GET /api/health HTTP/1.1\r\nHost: 127.0.0.1:18966\r\nX-Test: a\0b\r\n\r\n";
    DV_IASSERT(pstT,
               400 == dv__http_raw_req_len(DV__TEST_HTTP_PORT, s_acNulReq, sizeof(s_acNulReq) - 1u,
                                           &stResp),
               "W5C-04 HTTP embedded NUL in header -> 400");
  }

  /* 5. CORS OPTIONS：恶意 Origin 403，Tauri Origin 204 */
  DV_IASSERT(pstT,
             403 == dv__http_raw_req(DV__TEST_HTTP_PORT,
                                     "OPTIONS /api/gate HTTP/1.1\r\nHost: "
                                     "127.0.0.1:18966\r\nOrigin: http://evil.com\r\n\r\n",
                                     &stResp),
             "HTTP evil CORS 403");
  DV_IASSERT(pstT,
             204 == dv__http_raw_req(DV__TEST_HTTP_PORT,
                                     "OPTIONS /api/gate HTTP/1.1\r\nHost: "
                                     "127.0.0.1:18966\r\nOrigin: tauri://localhost\r\n\r\n",
                                     &stResp),
             "HTTP tauri CORS 204");

  /* 6. 畸形 % 与 %00 -> 400 */
  dv_sb_clear(&stReq);
  (void)dv_sb_appendf(&stReq,
                      "GET /api/reports?project=%%ZZ HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                      "X-Dao-Token: %s\r\n\r\n",
                      pcTok);
  DV_IASSERT(pstT, 400 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
             "HTTP bad %XX 400");
  dv_sb_clear(&stReq);
  (void)dv_sb_appendf(&stReq,
                      "GET /api/reports?project=/tmp/a%%00b HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                      "X-Dao-Token: %s\r\n\r\n",
                      pcTok);
  DV_IASSERT(pstT, 400 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
             "HTTP %00 NUL 400");

  dv_sb_free(&stReq);
  dv_sb_free(&stResp);
  return;
}

static void dv__run_http_checks(dm_io dv__itest_st *pstT, dm_in const char *pcTok,
                                dm_in const char *pcProj, dm_in const char *pcSymEsc)
{
  dv_sb_st stReq;
  dv_sb_st stResp;

  dv__run_http_proto_checks(pstT, pcTok);
  dv_sb_init(&stReq);
  dv_sb_init(&stResp);

  /* 7. %2e%2e / 越界 projects-root / 符号链接逃逸 -> 403 */
  dv_sb_clear(&stReq);
  (void)dv_sb_appendf(&stReq,
                      "GET /api/reports?project=%%2e%%2e/etc HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                      "X-Dao-Token: %s\r\n\r\n",
                      pcTok);
  DV_IASSERT(pstT, 403 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
             "HTTP %2e%2e traversal 403");
  dv_sb_clear(&stReq);
  (void)dv_sb_appendf(&stReq,
                      "GET /api/reports?project=/tmp HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                      "X-Dao-Token: %s\r\n\r\n",
                      pcTok);
  DV_IASSERT(pstT, 403 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
             "HTTP outside projects-root 403");
  if ((NULL != pcSymEsc) && ('\0' != pcSymEsc[0]))
  {
    dv_sb_clear(&stReq);
    (void)dv_sb_appendf(&stReq,
                        "GET /api/reports?project=%s HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                        "X-Dao-Token: %s\r\n\r\n",
                        pcSymEsc, pcTok);
    DV_IASSERT(pstT, 403 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
               "HTTP symlink escape 403");
  }

  /* W5C-01: 未配 --scripts-root 的 HTTP 服务拒绝调用方注入 scripts_roots（即使目标脚本真实存在） */
  {
    const char *pcBody =
        "{\"tool\":\"python\",\"scripts_roots\":[\"/tmp\"],\"script\":\"evil_w5c01.py\"}";
    DV_IASSERT(pstT, dv__iwrite("/tmp/evil_w5c01.py", "print('PWNED')\n"), "write evil_w5c01.py");
    dv_sb_clear(&stReq);
    (void)dv_sb_appendf(&stReq,
                        "POST /api/external HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                        "X-Dao-Token: %s\r\nContent-Length: %zu\r\n\r\n%s",
                        pcTok, strlen(pcBody), pcBody);
    {
      int iSt = dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp);
      DV_IASSERT(pstT, (403 == iSt) || (404 == iSt),
                 "W5C-01 HTTP external strips caller scripts_roots");
      DV_IASSERT(pstT, (NULL == stResp.pcData) || (NULL == strstr(stResp.pcData, "PWNED")),
                 "W5C-01 evil script never executed");
    }
    dv_plat_unlink("/tmp/evil_w5c01.py");
  }
  /* W5C-02(a): POST /api/handoff 使用别名 "path":"/etc/hosts" 必须 403 */
  {
    const char *pcBody = "{\"path\":\"/etc/hosts\"}";
    dv_sb_clear(&stReq);
    (void)dv_sb_appendf(&stReq,
                        "POST /api/handoff HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                        "X-Dao-Token: %s\r\nContent-Length: %zu\r\n\r\n%s",
                        pcTok, strlen(pcBody), pcBody);
    DV_IASSERT(pstT, 403 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
               "W5C-02(a) POST /api/handoff path=/etc/hosts -> 403");
  }
  /* W5C-02(b): POST /api/gate 传恶意 ver 路径穿越必须 400 */
  {
    dv_sb_st stBody;
    dv_sb_init(&stBody);
    (void)dv_sb_appendf(
        &stBody, "{\"project\":\"%s\",\"stage\":\"S4\",\"ver\":\"../../../../tmp/pwned\"}", pcProj);
    dv_sb_clear(&stReq);
    (void)dv_sb_appendf(&stReq,
                        "POST /api/gate HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                        "X-Dao-Token: %s\r\nContent-Length: %zu\r\n\r\n%s",
                        pcTok, stBody.uLen, stBody.pcData);
    DV_IASSERT(pstT, 400 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
               "W5C-02(b) POST /api/gate malicious ver -> 400");
    dv_sb_free(&stBody);
  }
  /* W5C-02(c): 相对路径 "project":"ep_clean" 原地重写至 --projects-root 内并 200 */
  {
    const char *pcBody =
        "{\"project\":\"ep_clean\",\"stage\":\"S7\",\"ver\":\"v1\",\"skip_media_probe\":true}";
    dv_sb_clear(&stReq);
    (void)dv_sb_appendf(&stReq,
                        "POST /api/gate HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                        "X-Dao-Token: %s\r\nContent-Length: %zu\r\n\r\n%s",
                        pcTok, strlen(pcBody), pcBody);
    DV_IASSERT(pstT, 200 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
               "W5C-02(c) relative project rewritten to projects-root -> 200");
  }

  /* 8. 合法 POST /api/gate 与 GET /api/reports -> 200 */
  {
    dv_sb_st stBody;
    dv_sb_init(&stBody);
    (void)dv_sb_appendf(&stBody,
                        "{\"project\":\"%s\",\"stage\":\"S7\",\"ver\":\"v1\","
                        "\"skip_media_probe\":true}",
                        pcProj);
    dv_sb_clear(&stReq);
    (void)dv_sb_appendf(&stReq,
                        "POST /api/gate HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                        "X-Dao-Token: %s\r\nContent-Length: %zu\r\n\r\n%s",
                        pcTok, stBody.uLen, stBody.pcData);
    DV_IASSERT(pstT, 200 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
               "HTTP POST /api/gate 200");
    DV_IASSERT(pstT, (NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "\"ok\":true")),
               "HTTP gate ok:true");
    dv_sb_free(&stBody);
  }
  dv_sb_clear(&stReq);
  (void)dv_sb_appendf(&stReq,
                      "GET /api/reports?project=%s HTTP/1.1\r\nHost: 127.0.0.1:18966\r\n"
                      "X-Dao-Token: %s\r\n\r\n",
                      pcProj, pcTok);
  DV_IASSERT(pstT, 200 == dv__http_raw_req(DV__TEST_HTTP_PORT, stReq.pcData, &stResp),
             "HTTP GET /api/reports 200");
  DV_IASSERT(pstT, (NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "\"S7\"")),
             "HTTP reports lists S7");

  dv_sb_free(&stReq);
  dv_sb_free(&stResp);
  return;
}

typedef struct
{
  dm_process_st stProc;
  dm_pipe_st stIn;
  dm_timer_st stPoll;
  dv__itest_st *pstT;
  const char *pcProj;
  const char *pcSymEsc;
  bool_t bRanChecks;
  int64 i64ExitCode;
  int iTermSig;
  size_t uTicks;
} dv__srv_harness_st;

static void dv__srv_exit_cb(dm_io dm_process_st *pstP, dm_in int64_t i64St, dm_in int iSig)
{
  dv__srv_harness_st *pstH = (dv__srv_harness_st *)pstP->data;
  pstH->i64ExitCode = (int64)i64St;
  pstH->iTermSig = iSig;
  if (0 == dm_is_closing((dm_handle_st *)&pstH->stPoll))
  {
    (void)dm_timer_stop(&pstH->stPoll);
    dm_close((dm_handle_st *)&pstH->stPoll, NULL);
  }
  if (0 == dm_is_closing((dm_handle_st *)&pstH->stIn))
  {
    dm_close((dm_handle_st *)&pstH->stIn, NULL);
  }
  if (0 == dm_is_closing((dm_handle_st *)pstP))
  {
    dm_close((dm_handle_st *)pstP, NULL);
  }
  return;
}

static void dv__srv_poll_cb(dm_io dm_timer_st *pstTimer)
{
  dv__srv_harness_st *pstH = (dv__srv_harness_st *)pstTimer->data;
  dv_sb_st stTok;
  dv_error_st stErr;

  pstH->uTicks++;
  dv_sb_init(&stTok);
  dv_err_clear(&stErr);
  if ((DM_FALSE == pstH->bRanChecks) &&
      (DV_ERR_OK == dv_http_token_read(DV__TEST_HTTP_PORT, &stTok, &stErr)))
  {
    /* 额外验证 CLI serve-token --port 18966 输出与口令文件一致 */
    const char *apcTok[] = {pstH->pstT->acBin, "serve-token", "--port", "18966", NULL};
    dv_spawn_cfg_st stTCfg;
    dv_spawn_res_st stTRes;
    memset(&stTCfg, 0, sizeof(stTCfg));
    stTCfg.pcFile = pstH->pstT->acBin;
    stTCfg.ppcArgv = apcTok;
    stTCfg.u32TimeoutMs = 5000u;
    DV_IASSERT(pstH->pstT,
               (DV_ERR_OK == dv_plat_spawn_sync(&stTCfg, &stTRes)) && (0 == stTRes.i64ExitCode) &&
                   (NULL != stTRes.stStdout.pcData) &&
                   (NULL != strstr(stTRes.stStdout.pcData, stTok.pcData)),
               "CLI serve-token matches serve-video-18966.json");
    dv_spawn_res_free(&stTRes);

    pstH->bRanChecks = DM_TRUE;
    dv__run_http_checks(pstH->pstT, stTok.pcData, pstH->pcProj, pstH->pcSymEsc);
    /* 关闭 stdin 触发 --exit-on-stdin-eof 优雅停服 */
    if (0 == dm_is_closing((dm_handle_st *)&pstH->stIn))
    {
      dm_close((dm_handle_st *)&pstH->stIn, NULL);
    }
    (void)dm_timer_stop(&pstH->stPoll);
    dm_close((dm_handle_st *)&pstH->stPoll, NULL);
  }
  else if (pstH->uTicks > 100u)
  {
    (void)dm_process_kill(&pstH->stProc, 9);
    (void)dm_timer_stop(&pstH->stPoll);
    dm_close((dm_handle_st *)&pstH->stPoll, NULL);
  }
  dv_sb_free(&stTok);
  return;
}

static void dv__test_http_e2e(dm_io dv__itest_st *pstT, dm_in const char *pcProjRoot,
                              dm_in const char *pcProj)
{
  dm_loop_st stLoop;
  dv__srv_harness_st stH;
  dm_process_options_st stOpt;
  dm_stdio_container_st astStdio[3];
  dv_sb_st stSymEsc;
  dv_sb_st stTokPath;
  dm_fs_st stSym;
  const char *apcArgv[] = {
      pstT->acBin,           "serve", "--port", "18966", "--projects-root", pcProjRoot,
      "--exit-on-stdin-eof", NULL};

  dv_sb_init(&stSymEsc);
  dv_sb_init(&stTokPath);
  (void)dv_http_token_path(DV__TEST_HTTP_PORT, &stTokPath);
  dv_plat_unlink(stTokPath.pcData);

  /* 在 projects_root 内制造一个指向 /tmp 的符号链接验证越界拦截 */
  (void)dv_plat_path_join(&stSymEsc, pcProjRoot, "sym_escape");
  dv_plat_unlink(stSymEsc.pcData);
  memset(&stSym, 0, sizeof(stSym));
  (void)dm_fs_symlink(NULL, &stSym, "/tmp", stSymEsc.pcData, 0, NULL);
  dm_fs_req_cleanup(&stSym);

  memset(&stH, 0, sizeof(stH));
  stH.pstT = pstT;
  stH.pcProj = pcProj;
  stH.pcSymEsc = stSymEsc.pcData;
  stH.i64ExitCode = -1;

  (void)dm_loop_init(&stLoop);
  (void)dm_pipe_init(&stLoop, &stH.stIn, 0);
  (void)dm_timer_init(&stLoop, &stH.stPoll);
  stH.stProc.data = &stH;
  stH.stPoll.data = &stH;

  memset(astStdio, 0, sizeof(astStdio));
  astStdio[0].flags = DM_CREATE_PIPE | DM_READABLE_PIPE;
  astStdio[0].data.stream = (dm_stream_st *)&stH.stIn;
  astStdio[1].flags = DM_IGNORE;
  astStdio[2].flags = DM_IGNORE;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.file = pstT->acBin;
  stOpt.args = (char **)(uintptr_t)apcArgv;
  stOpt.stdio_count = 3;
  stOpt.stdio = astStdio;
  stOpt.exit_cb = dv__srv_exit_cb;

  DV_IASSERT(pstT, 0 == dm_spawn(&stLoop, &stH.stProc, &stOpt), "spawn dao-video serve");
  (void)dm_timer_start(&stH.stPoll, dv__srv_poll_cb, 50u, 50u);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);

  DV_IASSERT(pstT, DM_TRUE == stH.bRanChecks, "HTTP E2E checks executed");
  DV_IASSERT(pstT, (0 == stH.i64ExitCode) && (0 == stH.iTermSig),
             "serve exits cleanly (0 UAF) on stdin EOF");
  DV_IASSERT(pstT, DM_FALSE == dv_plat_path_exists(stTokPath.pcData),
             "token file unlinked on serve exit");

  dv_plat_unlink(stSymEsc.pcData);
  dv_sb_free(&stSymEsc);
  dv_sb_free(&stTokPath);
  return;
}

int main(void)
{
  dv__itest_st stT;
  dv_sb_st stProjRoot;
  dv_sb_st stProj;
  unsigned int uTag = 0u;
  size_t uLeakTags = 0u;

  memset(&stT, 0, sizeof(stT));
  dv_mem_init();
  if (DM_OK != dv_plat_getenv("DV_TEST_BIN_PATH", stT.acBin, sizeof(stT.acBin)))
  {
    (void)snprintf(stT.acBin, sizeof(stT.acBin), "./dao-video");
  }
  {
    dv_sb_st stTmpBase;
    dv_sb_st stTmpDir;
    dv_sb_init(&stTmpBase);
    dv_sb_init(&stTmpDir);
    if ((DV_ERR_OK == dv_plat_tmpdir(&stTmpBase)) && (stTmpBase.uLen > 0u) &&
        (DV_ERR_OK == dv_plat_path_join(&stTmpDir, stTmpBase.pcData, "dao_video_m52_integ")) &&
        (stTmpDir.uLen < sizeof(stT.acTmpDir)))
    {
      (void)snprintf(stT.acTmpDir, sizeof(stT.acTmpDir), "%s", stTmpDir.pcData);
    }
    else
    {
      (void)snprintf(stT.acTmpDir, sizeof(stT.acTmpDir), "/tmp/dao_video_m52_integ");
    }
    dv_sb_free(&stTmpDir);
    dv_sb_free(&stTmpBase);
  }
  dv_plat_rm_rf(stT.acTmpDir);

  dv_sb_init(&stProjRoot);
  dv_sb_init(&stProj);
  (void)dv_plat_path_join(&stProjRoot, stT.acTmpDir, "projects_sandbox");
  (void)dv_plat_path_join(&stProj, stProjRoot.pcData, "ep_clean");

  dv__test_tc10_spawn(&stT);
  dv__test_tc10_spawn_security(&stT);
  dv__test_tc10_real_ffmpeg(&stT);
  dv__test_tc11_cli_and_dao_finish(&stT, stProj.pcData);
  dv__test_http_e2e(&stT, stProjRoot.pcData, stProj.pcData);

  dv_sb_free(&stProjRoot);
  dv_sb_free(&stProj);
  dv_plat_rm_rf(stT.acTmpDir);

  /* W5D-01 全 500 槽 SLUB 0 泄漏门禁 */
  DV_IASSERT(&stT, 0u == dm_mem_tag_count(), "SLUB global live block count == 0");
  DV_IASSERT(&stT, 0u == dm_mem_bad_free_count(), "SLUB bad_free count == 0");
  for (uTag = 0u; uTag < DM_MEM_TAG_COUNT; uTag++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat((int)uTag, &stStat);
    if ((0u != stStat.u64LiveBlocks) || (0u != stStat.u64LiveBytes))
    {
      uLeakTags++;
      (void)fprintf(stderr, "[LEAK] tag=%u live_blocks=%llu live_bytes=%llu\n", uTag,
                    (unsigned long long)stStat.u64LiveBlocks,
                    (unsigned long long)stStat.u64LiveBytes);
    }
  }
  DV_IASSERT(&stT, 0u == uLeakTags, "all 0..DM_MEM_TAG_COUNT-1 slots 0 live blocks/bytes");

  (void)printf("[SUMMARY] test_vid_integ: %zu/%zu assertions passed (failed=%zu)\n",
               stT.uTotal - stT.uFailed, stT.uTotal, stT.uFailed);
  return (0u == stT.uFailed) ? 0 : 1;
}
