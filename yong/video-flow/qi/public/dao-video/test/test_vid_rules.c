/**
 ******************************************************************************
 * @file    test_vid_rules.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   M5.1 单元测试套件：覆盖 TC-VID-01 ~ TC-VID-09 + TC-VID-12、edl_sha 黄金向量、
 *          流式 WAV 头边界、60 分钟合成 EDL+12,000 字字幕性能基准及 W5D-01 全槽 0 泄漏门禁。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <dm.h>
#include <dm/mem.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct
{
  size_t uTotal;
  size_t uFailed;
  char acTmpDir[512];
} dv__test_ctx_st;

#define DV_ASSERT(pstT, cond, msg)                                                                 \
  do                                                                                               \
  {                                                                                                \
    (pstT)->uTotal++;                                                                              \
    if (!(cond))                                                                                   \
    {                                                                                              \
      (pstT)->uFailed++;                                                                           \
      (void)fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));                      \
    }                                                                                              \
  } while (0)

static bool_t dv__write_text(dm_in const char *pcPath, dm_in const char *pcText)
{
  dv_error_st stErr;
  dv_err_clear(&stErr);
  return (DV_ERR_OK == dv_plat_write_atomic(pcPath, pcText, strlen(pcText), &stErr)) ? DM_TRUE
                                                                                     : DM_FALSE;
}

static bool_t dv__write_bytes(dm_in const char *pcPath, dm_in const unsigned char *puData,
                              dm_in size_t uLen)
{
  dv_error_st stErr;
  dv_err_clear(&stErr);
  return (DV_ERR_OK == dv_plat_write_atomic(pcPath, (const char *)puData, uLen, &stErr)) ? DM_TRUE
                                                                                         : DM_FALSE;
}

static void dv__put_u16_le(dm_out unsigned char *puOut, dm_in uint16_t u16V)
{
  puOut[0] = (unsigned char)(u16V & 0xFFu);
  puOut[1] = (unsigned char)((u16V >> 8) & 0xFFu);
  return;
}

static void dv__put_u32_le(dm_out unsigned char *puOut, dm_in uint32_t u32V)
{
  puOut[0] = (unsigned char)(u32V & 0xFFu);
  puOut[1] = (unsigned char)((u32V >> 8) & 0xFFu);
  puOut[2] = (unsigned char)((u32V >> 16) & 0xFFu);
  puOut[3] = (unsigned char)((u32V >> 24) & 0xFFu);
  return;
}

static bool_t dv__write_pcm_wav(dm_in const char *pcPath, dm_in uint32_t u32Rate,
                                dm_in uint16_t u16Align, dm_in uint32_t u32DataBytes,
                                dm_in bool_t bWithOddJunk)
{
  unsigned char aucBuf[256];
  size_t uPos = 0u;
  size_t uJunkLen = (DM_TRUE == bWithOddJunk) ? 5u : 0u;
  size_t uTotal = 0u;

  memset(aucBuf, 0, sizeof(aucBuf));
  memcpy(aucBuf + 0, "RIFF", 4u);
  memcpy(aucBuf + 8, "WAVE", 4u);
  uPos = 12u;
  if (DM_TRUE == bWithOddJunk)
  {
    memcpy(aucBuf + uPos, "JUNK", 4u);
    dv__put_u32_le(aucBuf + uPos + 4u, (uint32_t)uJunkLen);
    uPos += 8u + uJunkLen + 1u; /* 奇数长度 + 1 字节填充 */
  }
  memcpy(aucBuf + uPos, "fmt ", 4u);
  dv__put_u32_le(aucBuf + uPos + 4u, 16u);
  dv__put_u16_le(aucBuf + uPos + 8u, 1u);
  dv__put_u16_le(aucBuf + uPos + 10u, 1u);
  dv__put_u32_le(aucBuf + uPos + 12u, u32Rate);
  dv__put_u32_le(aucBuf + uPos + 16u, u32Rate * (uint32_t)u16Align);
  dv__put_u16_le(aucBuf + uPos + 20u, u16Align);
  dv__put_u16_le(aucBuf + uPos + 22u, 16u);
  uPos += 24u;

  memcpy(aucBuf + uPos, "data", 4u);
  dv__put_u32_le(aucBuf + uPos + 4u, u32DataBytes);
  uPos += 8u;
  uTotal = uPos + ((u32DataBytes < 64u) ? (size_t)u32DataBytes : 64u);
  if (u32DataBytes <= 64u)
  {
    dv__put_u32_le(aucBuf + 4u, (uint32_t)(uTotal - 8u));
    return dv__write_bytes(pcPath, aucBuf, uTotal);
  }
  /* 生成真实大小的短 WAV */
  {
    unsigned char *puBig = (unsigned char *)dv_mem_calloc(1u, uPos + u32DataBytes, DV_MEM_TAG_UTIL);
    bool_t bOk = DM_FALSE;
    memcpy(puBig, aucBuf, uPos);
    dv__put_u32_le(puBig + 4u, (uint32_t)(uPos + u32DataBytes - 8u));
    bOk = dv__write_bytes(pcPath, puBig, uPos + u32DataBytes);
    dv_mem_free(puBig);
    return bOk;
  }
}

static bool_t dv__has_finding_code(dm_in const dv_json_st *pstOut, dm_in const char *pcCode)
{
  const dv_json_st *pstArr = dv_json_obj_get(pstOut, "findings");
  size_t uI = 0u;

  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const char *pcC = dv_jget_str(pstArr->u.stArr.ppstItems[uI], "code");
    if ((NULL != pcC) && (0 == strcmp(pcC, pcCode)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

/* ==========================================================================
 * 1. edl_sha 黄金向量与流式 WAV 头边界测试
 * ========================================================================== */

static void dv__test_edl_sha_and_wav(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stP;
  dv_error_st stErr;
  char acSha[13];
  double dSec = 0.0;
  /* 由 stage_gate.py:edl_sha() 实时算出的双黄金向量 */
  const char *pcEdl1 =
      "{\"END\":12.3456,\"fps\":30,\"segs\":["
      "{\"kind\":\"aroll\",\"p\":\"P01\",\"t0\":0.0,\"t1\":4.2505,\"file\":\"/tmp/a.mp4\","
      "\"src\":\"clip_cut.mp4\",\"src_orig\":\"raw_01.mp4\",\"clip_off\":1.25,\"inn\":2.0,"
      "\"scale\":100,\"note\":\"\xe4\xb8\xad\xe6\x96\x87\xe8\xaf\xb4\xe6\x98\x8e\"},"
      "{\"kind\":\"broll\",\"p\":\"P02\",\"t0\":4.2505,\"t1\":9.1235,\"src\":\"b_01.mp4\","
      "\"st0\":0.5,\"st1\":6.5,\"clip_off\":0.25,\"src_orig\":\"orig_b.mp4\",\"src_len\":5.0}"
      "]}";
  const char *pcEdl2 =
      "{\"END\":10.0,\"fps\":29.97,\"segs\":["
      "{\"kind\":\"aroll\",\"t0\":0.0005,\"t1\":4.0015,\"inn\":2,\"clip_off\":3,"
      "\"src_orig\":\"raw_int.mp4\",\"scale\":130},"
      "{\"kind\":\"broll\",\"t0\":4.0025,\"t1\":8.0035,\"st0\":1,\"st1\":5,\"src\":\"plain.mp4\"}"
      "]}";

  dv_err_clear(&stErr);
  dv_sb_init(&stP);

  (void)dv_plat_path_join(&stP, pstT->acTmpDir, "edl_golden_1.json");
  DV_ASSERT(pstT, dv__write_text(stP.pcData, pcEdl1), "write edl_golden_1");
  DV_ASSERT(pstT, DV_ERR_OK == dv_edl_sha_file(stP.pcData, acSha, &stErr), "edl_sha 1 ok");
  DV_ASSERT(pstT, 0 == strcmp(acSha, "0e20d8f1e8af"), "edl_sha 1 matches stage_gate.py");

  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, pstT->acTmpDir, "edl_golden_2.json");
  DV_ASSERT(pstT, dv__write_text(stP.pcData, pcEdl2), "write edl_golden_2");
  DV_ASSERT(pstT, DV_ERR_OK == dv_edl_sha_file(stP.pcData, acSha, &stErr), "edl_sha 2 ok");
  DV_ASSERT(pstT, 0 == strcmp(acSha, "3ff9a61d57bc"), "edl_sha 2 half-to-even matches");

  /* 流式 WAV：含奇数 JUNK chunk padding */
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, pstT->acTmpDir, "ok_odd.wav");
  DV_ASSERT(pstT, dv__write_pcm_wav(stP.pcData, 48000u, 2u, 48000u * 2u * 2u, DM_TRUE),
            "write ok_odd.wav");
  DV_ASSERT(pstT, DV_ERR_OK == dv_plat_wav_seconds(stP.pcData, &dSec, &stErr), "wav ok_odd");
  DV_ASSERT(pstT, (dSec > 1.999) && (dSec < 2.001), "wav ok_odd == 2.0s");

  /* 畸形 WAV：rate == 0 / align == 0 防除零 */
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, pstT->acTmpDir, "bad_rate.wav");
  DV_ASSERT(pstT, dv__write_pcm_wav(stP.pcData, 0u, 2u, 32u, DM_FALSE), "write bad_rate.wav");
  DV_ASSERT(pstT, DV_ERR_OK != dv_plat_wav_seconds(stP.pcData, &dSec, &stErr), "reject rate==0");

  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, pstT->acTmpDir, "bad_align.wav");
  DV_ASSERT(pstT, dv__write_pcm_wav(stP.pcData, 48000u, 0u, 32u, DM_FALSE), "write bad_align.wav");
  DV_ASSERT(pstT, DV_ERR_OK != dv_plat_wav_seconds(stP.pcData, &dSec, &stErr), "reject align==0");

  /* 截断 WAV：data chunk 声明大于文件实际字节 */
  {
    unsigned char aucTrunc[44];
    memset(aucTrunc, 0, sizeof(aucTrunc));
    memcpy(aucTrunc + 0, "RIFF", 4u);
    dv__put_u32_le(aucTrunc + 4, 1000u);
    memcpy(aucTrunc + 8, "WAVE", 4u);
    memcpy(aucTrunc + 12, "fmt ", 4u);
    dv__put_u32_le(aucTrunc + 16, 16u);
    dv__put_u16_le(aucTrunc + 20, 1u);
    dv__put_u16_le(aucTrunc + 22, 1u);
    dv__put_u32_le(aucTrunc + 24, 48000u);
    dv__put_u16_le(aucTrunc + 32, 2u);
    memcpy(aucTrunc + 36, "data", 4u);
    dv__put_u32_le(aucTrunc + 40, 96000u);
    dv_sb_clear(&stP);
    (void)dv_plat_path_join(&stP, pstT->acTmpDir, "trunc.wav");
    DV_ASSERT(pstT, dv__write_bytes(stP.pcData, aucTrunc, sizeof(aucTrunc)), "write trunc.wav");
    DV_ASSERT(pstT, DV_ERR_OK != dv_plat_wav_seconds(stP.pcData, &dSec, &stErr), "reject trunc");
  }
  /* 流式 WAV：WAVE_FORMAT_EXTENSIBLE (40 字节 fmt chunk, tag 0xFFFE) */
  {
    unsigned char aucExt[84];
    memset(aucExt, 0, sizeof(aucExt));
    memcpy(aucExt + 0, "RIFF", 4u);
    dv__put_u32_le(aucExt + 4, 76u);
    memcpy(aucExt + 8, "WAVE", 4u);
    memcpy(aucExt + 12, "fmt ", 4u);
    dv__put_u32_le(aucExt + 16, 40u);
    dv__put_u16_le(aucExt + 20, 0xFFFEu);
    dv__put_u16_le(aucExt + 22, 2u);
    dv__put_u32_le(aucExt + 24, 48000u);
    dv__put_u32_le(aucExt + 28, 48000u * 6u);
    dv__put_u16_le(aucExt + 32, 6u);
    dv__put_u16_le(aucExt + 34, 24u);
    memcpy(aucExt + 60, "data", 4u);
    dv__put_u32_le(aucExt + 64, 16u);
    dv_sb_clear(&stP);
    (void)dv_plat_path_join(&stP, pstT->acTmpDir, "extensible.wav");
    DV_ASSERT(pstT, dv__write_bytes(stP.pcData, aucExt, sizeof(aucExt)), "write extensible.wav");
    DV_ASSERT(pstT, DV_ERR_OK == dv_plat_wav_seconds(stP.pcData, &dSec, &stErr), "wav extensible");
    DV_ASSERT(pstT, dSec > 0.0, "wav extensible duration > 0");
  }
  dv_sb_free(&stP);
  return;
}

/* ==========================================================================
 * 2. TC-VID-04 (vid_aroll) & TC-VID-05 (vid_blacklist)
 * ========================================================================== */

static void dv__test_aroll_and_blacklist(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stEdlP;
  dv_sb_st stBlP;
  dv_sb_st stActP;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  dv_sb_init(&stEdlP);
  dv_sb_init(&stBlP);
  dv_sb_init(&stActP);

  (void)dv_plat_path_join(&stBlP, pstT->acTmpDir, "blacklist.txt");
  DV_ASSERT(pstT, dv__write_text(stBlP.pcData, "# comment\naction:ACT_BAD\nclip_banned_01\n"),
            "write blacklist");

  (void)dv_plat_path_join(&stActP, pstT->acTmpDir, "action_index.json");
  DV_ASSERT(pstT,
            dv__write_text(stActP.pcData, "{\"ACT_OK\":{\"status\":\"ok\",\"duration\":10.0},"
                                          "\"ACT_SHORT\":{\"status\":\"ok\",\"duration\":2.0}}"),
            "write action_index");

  /* 违规样例：触发全部 5 条硬规则 + AROLL_SRC_TOO_SHORT */
  (void)dv_plat_path_join(&stEdlP, pstT->acTmpDir, "aroll_bad.json");
  DV_ASSERT(pstT,
            dv__write_text(
                stEdlP.pcData,
                "{\"fps\":30,\"segs\":["
                "{\"kind\":\"aroll\",\"t0\":0.0,\"t1\":2.0,\"scale\":100,\"ar\":\"ACT_OK\"},"
                "{\"kind\":\"broll\",\"t0\":2.0,\"t1\":5.0,\"src\":\"clip_banned_01.mp4\"},"
                "{\"kind\":\"aroll\",\"t0\":5.0,\"t1\":9.0,\"scale\":100,\"shot_size\":\"full\","
                "\"ar\":\"ACT_OK\"},"
                "{\"kind\":\"aroll\",\"t0\":9.0,\"t1\":14.0,\"scale\":112,\"shot_size\":\"full\","
                "\"zoom\":true,\"ar\":\"ACT_BAD\",\"inn\":0.0,\"f0\":0,\"f1\":90,\"speed\":1.0},"
                "{\"kind\":\"aroll\",\"t0\":20.0,\"t1\":24.0,\"scale\":100,\"ar\":\"ACT_SHORT\","
                "\"inn\":0.0,\"f0\":0,\"f1\":120,\"speed\":1.0}"
                "]}"),
            "write aroll_bad");

  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "edl", stEdlP.pcData);
  dv_jset_str(pstArgs, "blacklist", stBlP.pcData);
  dv_jset_str(pstArgs, "action_index", stActP.pcData);
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_aroll(pstArgs, &pstOut, &stErr), "aroll bad fails");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "AROLL_DUR_OUT_OF_RANGE"), "dur rule");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "AROLL_SCALE_STEP_SMALL"), "scale step rule");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "AROLL_ZOOM_FORBIDDEN"), "zoom rule");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "AROLL_SAME_SHOT_ADJACENT"), "same shot rule");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "AROLL_ACTION_BLOCKED"), "blocked action rule");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "AROLL_SRC_TOO_SHORT"), "src too short rule");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* 合法样例：跨 B-roll 归位缩放不误报（W5D-06） */
  dv_sb_clear(&stEdlP);
  (void)dv_plat_path_join(&stEdlP, pstT->acTmpDir, "aroll_good.json");
  DV_ASSERT(
      pstT,
      dv__write_text(stEdlP.pcData,
                     "{\"fps\":30,\"segs\":["
                     "{\"kind\":\"aroll\",\"t0\":0.0,\"t1\":3.0,\"scale\":100,\"ar\":\"ACT_OK\"},"
                     "{\"kind\":\"aroll\",\"t0\":3.0,\"t1\":6.0,\"scale\":130,\"ar\":\"ACT_OK\"},"
                     "{\"kind\":\"broll\",\"t0\":6.0,\"t1\":10.0,\"src\":\"safe_broll.mp4\"},"
                     "{\"kind\":\"aroll\",\"t0\":10.0,\"t1\":15.0,\"scale\":112,\"ar\":\"ACT_OK\"}"
                     "]}"),
      "write aroll_good");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "edl", stEdlP.pcData);
  dv_jset_str(pstArgs, "blacklist", stBlP.pcData);
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_aroll(pstArgs, &pstOut, &stErr), "aroll good passes");
  dv_json_free(pstOut);
  dv_jset_bool(pstArgs, "check_cross_block_scale", DM_TRUE);
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_aroll(pstArgs, &pstOut, &stErr),
            "cross block opt flags 130->112");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* TC-VID-05 黑名单独立扫描（命中 vs 0 命中） */
  dv_sb_clear(&stEdlP);
  (void)dv_plat_path_join(&stEdlP, pstT->acTmpDir, "aroll_bad.json");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "blacklist", stBlP.pcData);
  dv_jset_str(pstArgs, "target", stEdlP.pcData);
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_blacklist(pstArgs, &pstOut, &stErr), "bl hit fails");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "BLACKLIST_HIT"), "BLACKLIST_HIT emitted");
  dv_json_free(pstOut);
  dv_sb_clear(&stEdlP);
  (void)dv_plat_path_join(&stEdlP, pstT->acTmpDir, "aroll_good.json");
  dv_jset_str(pstArgs, "target", stEdlP.pcData);
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_blacklist(pstArgs, &pstOut, &stErr), "bl clean passes");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* JSON 黑名单 + clips[] 扫描 */
  {
    dv_sb_st stBlJ;
    dv_sb_st stClipsP;
    dv_sb_init(&stBlJ);
    dv_sb_init(&stClipsP);
    (void)dv_plat_path_join(&stBlJ, pstT->acTmpDir, "bl.json");
    (void)dv_plat_path_join(&stClipsP, pstT->acTmpDir, "clips.json");
    DV_ASSERT(pstT, dv__write_text(stBlJ.pcData, "{\"items\":[{\"id\":\"SRC_999\"}]}"),
              "write bl.json");
    DV_ASSERT(pstT,
              dv__write_text(stClipsP.pcData, "{\"clips\":[{\"source_id\":\"SRC_999.mov\"}]}"),
              "write clips.json");
    pstArgs = dv_json_new_obj();
    dv_jset_str(pstArgs, "blacklist", stBlJ.pcData);
    dv_jset_str(pstArgs, "target", stClipsP.pcData);
    DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_blacklist(pstArgs, &pstOut, &stErr),
              "json bl clips hit");
    DV_ASSERT(pstT, dv__has_finding_code(pstOut, "BLACKLIST_HIT"), "json bl code");
    dv_json_free(pstOut);
    dv_json_free(pstArgs);
    dv_sb_free(&stBlJ);
    dv_sb_free(&stClipsP);
  }

  dv_sb_free(&stEdlP);
  dv_sb_free(&stBlP);
  dv_sb_free(&stActP);
  return;
}

/* ==========================================================================
 * 3. TC-VID-06 & TC-VID-07 (vid_sub_diff: 三方字级 Diff + 全半角 + ASS/SRT + 命名 + 停留时长)
 * ========================================================================== */

static void dv__test_sub_diff(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stScriptP;
  dv_sb_st stTtsP;
  dv_sb_st stSrtP;
  dv_sb_st stAssP;
  dv_sb_st stImgDir;
  dv_sb_st stImgP;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  dv_sb_init(&stScriptP);
  dv_sb_init(&stTtsP);
  dv_sb_init(&stSrtP);
  dv_sb_init(&stAssP);
  dv_sb_init(&stImgDir);
  dv_sb_init(&stImgP);

  (void)dv_plat_path_join(&stScriptP, pstT->acTmpDir, "lock_script.md");
  DV_ASSERT(
      pstT,
      dv__write_text(stScriptP.pcData,
                     "---\ntitle: demo\n---\n# Section\n<!-- comment -->\n"
                     "\xe4\xbd\xa0\xe5\xa5\xbd\xef\xbc\x8c\xe4\xb8\x96\xe7\x95\x8c 123 ABC!\n"),
      "write script");

  /* tts_lines 含全角数字与字母（１２３ａｂｃ）应归一化后 0 报错（W5D-05） */
  (void)dv_plat_path_join(&stTtsP, pstT->acTmpDir, "tts_lines.json");
  DV_ASSERT(pstT,
            dv__write_text(stTtsP.pcData,
                           "[{\"id\":\"P01\",\"script\":\"\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96"
                           "\xe7\x95\x8c\xef\xbc\x91\xef\xbc\x92\xef\xbc\x93\xef\xbc\xa1\xef\xbc"
                           "\xa2\xef\xbc\xa3\xe3\x80\x82\"}]"),
            "write tts_lines");

  /* SRT 含 BOM + CRLF + <i> 标签，停留时长 >= 10/6 + 0.5 = 2.167s */
  (void)dv_plat_path_join(&stSrtP, pstT->acTmpDir, "sub_ok.srt");
  DV_ASSERT(pstT,
            dv__write_text(stSrtP.pcData, "\xef\xbb\xbf"
                                          "1\r\n00:00:00,000 --> 00:00:03,000\r\n"
                                          "<i>\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96\xe7\x95\x8c"
                                          "123abc</i>\r\n"),
            "write sub_ok.srt");

  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "script", stScriptP.pcData);
  dv_jset_str(pstArgs, "tts_lines", stTtsP.pcData);
  dv_jset_str(pstArgs, "subtitle", stSrtP.pcData);
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_sub_diff(pstArgs, &pstOut, &stErr), "sub_ok passes");
  dv_json_free(pstOut);

  /* ASS 解析（Comment 忽略、Dialogue 含逗号与 {\an8}\N、单字错报 SUB_TEXT_MISMATCH + 短停留） */
  (void)dv_plat_path_join(&stAssP, pstT->acTmpDir, "sub_bad.ass");
  DV_ASSERT(pstT,
            dv__write_text(
                stAssP.pcData,
                "[Events]\n"
                "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
                "Comment: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,IGNORED\n"
                "Dialogue: 0,0:00:00.00,0:00:00.80,Default,,0,0,0,,{\\an8}\xe4\xbd\xa0\xe5\xa5\xbd,"
                "\xe4\xb8\x96\xe7\x95\x8c\\N124abc\n"),
            "write sub_bad.ass");
  dv_jset_str(pstArgs, "subtitle", stAssP.pcData);
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_sub_diff(pstArgs, &pstOut, &stErr), "sub_bad fails");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "SUB_TEXT_MISMATCH"), "single digit diff caught");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "SUB_DURATION_TOO_SHORT"), "short duration caught");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* 达芬奇纯数字图片名校验（001.png FAIL vs shot_001.png PASS） */
  (void)dv_plat_path_join(&stImgDir, pstT->acTmpDir, "imgs");
  (void)dv_plat_path_join(&stImgP, stImgDir.pcData, "001.png");
  dv_plat_unlink(stImgP.pcData);
  dv_sb_clear(&stImgP);
  (void)dv_plat_path_join(&stImgP, stImgDir.pcData, "shot_001.png");
  DV_ASSERT(pstT, dv__write_text(stImgP.pcData, "PNG"), "write shot_001.png");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "images_dir", stImgDir.pcData);
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_sub_diff(pstArgs, &pstOut, &stErr), "shot_001 passes");
  dv_json_free(pstOut);

  dv_sb_clear(&stImgP);
  (void)dv_plat_path_join(&stImgP, stImgDir.pcData, "001.png");
  DV_ASSERT(pstT, dv__write_text(stImgP.pcData, "PNG"), "write 001.png");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_sub_diff(pstArgs, &pstOut, &stErr), "001.png fails");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "RESOLVE_NUMERIC_IMAGE_NAME"), "numeric img code");
  dv_plat_unlink(stImgP.pcData);
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  dv_sb_free(&stScriptP);
  dv_sb_free(&stTtsP);
  dv_sb_free(&stSrtP);
  dv_sb_free(&stAssP);
  dv_sb_free(&stImgDir);
  dv_sb_free(&stImgP);
  return;
}

/* ==========================================================================
 * 4. TC-VID-08 (vid_handoff) & TC-VID-09 (vid_ledger + S8 6-piece)
 * ========================================================================== */

static void dv__test_handoff_and_ledger(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stDir;
  dv_sb_st stArtP;
  dv_sb_st stHoP;
  char acSha64[65];
  char acSha12[13];
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  dv_sb_init(&stDir);
  dv_sb_init(&stArtP);
  dv_sb_init(&stHoP);

  (void)dv_plat_path_join(&stDir, pstT->acTmpDir, "handoff_box");
  (void)dv_plat_path_join(&stArtP, stDir.pcData, "deliver.txt");
  DV_ASSERT(pstT, dv__write_text(stArtP.pcData, "artifact payload v1"), "write artifact");
  DV_ASSERT(pstT, DV_ERR_OK == dv_plat_sha256_file_hex(stArtP.pcData, acSha64), "sha artifact");
  memcpy(acSha12, acSha64, 12u);
  acSha12[12] = '\0';

  /* 正常交接单 */
  (void)dv_plat_path_join(&stHoP, stDir.pcData, "ho_ok.json");
  {
    dv_sb_st stJ;
    dv_sb_init(&stJ);
    (void)dv_sb_appendf(&stJ,
                        "{\"notes\":\"fixed value 16:9\",\"artifacts\":[{\"name\":\"deliver.txt\","
                        "\"path\":\"deliver.txt\",\"sha256\":\"%s\"}]}",
                        acSha12);
    DV_ASSERT(pstT, dv__write_text(stHoP.pcData, stJ.pcData), "write ho_ok");
    dv_sb_free(&stJ);
  }
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "handoff", stHoP.pcData);
  dv_jset_str(pstArgs, "base_dir", stDir.pcData);
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_handoff(pstArgs, &pstOut, &stErr), "ho_ok passes");
  dv_json_free(pstOut);

  /* 越界路径穿越（DV_ERR_FORBIDDEN）+ 模糊词 + 坏名 + sha 失配 */
  dv_sb_clear(&stHoP);
  (void)dv_plat_path_join(&stHoP, stDir.pcData, "ho_bad.json");
  DV_ASSERT(pstT,
            dv__write_text(
                stHoP.pcData,
                "{\"notes\":\"tbd \xe7\x9c\x8b\xe6\x83\x85\xe5\x86\xb5\","
                "\"artifacts\":["
                "{\"name\":\"bad:name\",\"path\":\"../escape.txt\"},"
                "{\"name\":\"deliver.txt\",\"path\":\"deliver.txt\",\"sha256\":\"000000000000\"}"
                "]}"),
            "write ho_bad");
  dv_jset_str(pstArgs, "handoff", stHoP.pcData);
  DV_ASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_handoff(pstArgs, &pstOut, &stErr), "escape forbidden");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "HANDOFF_PATH_ESCAPE"), "path escape");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "HANDOFF_VAGUE_WORD"), "vague word");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "HANDOFF_BAD_NAME"), "bad name");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "HANDOFF_SHA_MISMATCH"), "sha mismatch");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  dv_sb_free(&stDir);
  dv_sb_free(&stArtP);
  dv_sb_free(&stHoP);
  return;
}

static void dv__test_ledger_and_pack(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stLedP;
  dv_sb_st stPackP;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  dv_sb_init(&stLedP);
  dv_sb_init(&stPackP);

  /* TC-VID-09: spend-ledger 精确 130% 边界 + unknown 阻断 + 非法科学计数法 + done 缺 actual 告警 */
  (void)dv_plat_path_join(&stLedP, pstT->acTmpDir, "ledger_ok.json");
  DV_ASSERT(pstT,
            dv__write_text(stLedP.pcData,
                           "{\"schema\":\"spend-ledger/1\",\"authorizations\":[{"
                           "\"id\":\"A1\",\"services\":[\"img\"],\"evidence\":\"ok\","
                           "\"max_requests\":2,\"credit_limit\":{\"amount\":200,\"unit\":\"pts\"}"
                           "}],\"requests\":[{"
                           "\"id\":\"R1\",\"authorization\":\"A1\",\"service\":\"img\","
                           "\"status\":\"done\","
                           "\"quote\":{\"amount\":100,\"unit\":\"pts\"},"
                           "\"actual\":{\"amount\":130,\"unit\":\"pts\"}"
                           "},{\"id\":\"R2\",\"authorization\":\"A1\",\"service\":\"img\","
                           "\"status\":\"done\",\"quote\":{\"amount\":10,\"unit\":\"pts\"}"
                           "}]}"),
            "write ledger_ok");
  DV_ASSERT(pstT, DV_ERR_OK == dv_ledger_check_file(stLedP.pcData, &pstOut, &stErr),
            "ledger exact 130% passes");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "LEDGER_DONE_MISSING_ACTUAL"),
            "done missing actual warns");
  dv_json_free(pstOut);

  dv_sb_clear(&stLedP);
  (void)dv_plat_path_join(&stLedP, pstT->acTmpDir, "ledger_bad.json");
  DV_ASSERT(pstT,
            dv__write_text(stLedP.pcData,
                           "{\"schema\":\"spend-ledger/1\",\"authorizations\":[{"
                           "\"id\":\"A1\",\"services\":[\"img\"],\"evidence\":\"ok\","
                           "\"credit_limit\":{\"amount\":200,\"unit\":\"pts\"}"
                           "}],\"requests\":["
                           "{\"id\":\"R1\",\"authorization\":\"A1\",\"service\":\"img\","
                           "\"status\":\"done\",\"quote\":{\"amount\":100,\"unit\":\"pts\"},"
                           "\"actual\":{\"amount\":130.000001,\"unit\":\"pts\"},"
                           "\"overrun_approved_quote\":\"\xe5\xa5\xbd\xe3\x80\x80\"},"
                           "{\"id\":\"R2\",\"authorization\":\"A1\",\"service\":\"img\","
                           "\"status\":\"unknown\",\"quote\":{\"amount\":1e2,\"unit\":\"usd\"}}"
                           "]}"),
            "write ledger_bad");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_ledger_check_file(stLedP.pcData, &pstOut, &stErr),
            "ledger bad blocked");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "LEDGER_OVERRUN_UNAPPROVED"),
            "130.000001 + 1-char-plus-fullwidth-space quote blocked");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "LEDGER_UNKNOWN_STATUS"), "unknown blocked");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "LEDGER_AMOUNT_INVALID"), "1e2 rejected");
  dv_json_free(pstOut);

  /* 超支带合法 >=2 字用户原话放行 + quote==0 且 actual>0 阻断 + 重复ID/超额/跨币种阻断 */
  dv_sb_clear(&stLedP);
  (void)dv_plat_path_join(&stLedP, pstT->acTmpDir, "ledger_edge.json");
  DV_ASSERT(pstT,
            dv__write_text(stLedP.pcData,
                           "{\"schema\":\"spend-ledger/1\",\"authorizations\":[{"
                           "\"id\":\"A1\",\"services\":[\"img\"],\"evidence\":\"ok\","
                           "\"max_requests\":1,\"credit_limit\":{\"amount\":50,\"unit\":\"pts\"}"
                           "}],\"requests\":["
                           "{\"id\":\"R1\",\"authorization\":\"A1\",\"service\":\"img\","
                           "\"status\":\"done\",\"quote\":{\"amount\":0,\"unit\":\"pts\"},"
                           "\"actual\":{\"amount\":5,\"unit\":\"pts\"}},"
                           "{\"id\":\"R1\",\"authorization\":\"A1\",\"service\":\"img\","
                           "\"status\":\"done\",\"quote\":{\"amount\":1,\"unit\":\"pts\"}},"
                           "{\"id\":\"R2\",\"authorization\":\"A1\",\"service\":\"img\","
                           "\"status\":\"done\",\"quote\":{\"amount\":60,\"unit\":\"usd\"},"
                           "\"actual\":{\"amount\":60,\"unit\":\"pts\"}}"
                           "]}"),
            "write ledger_edge");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_ledger_check_file(stLedP.pcData, &pstOut, &stErr),
            "ledger_edge blocked");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "LEDGER_DUP_REQUEST_ID"), "dup req id");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "LEDGER_UNIT_MISMATCH"), "unit mismatch");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "LEDGER_OVERRUN_UNAPPROVED"), "quote 0 actual>0");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "LEDGER_LIMIT_EXCEEDED"), "limit exceeded");
  dv_json_free(pstOut);

  /* 非法小数精度(7位)与超上限(10000000001)与负数被拒 */
  {
    int64 i64M = 0;
    DV_ASSERT(pstT, DM_FALSE == dv_parse_micro_amount("1.1234567", &i64M), "7 frac digits rej");
    DV_ASSERT(pstT, DM_FALSE == dv_parse_micro_amount("10000000001", &i64M), ">1e10 rej");
    DV_ASSERT(pstT, DM_FALSE == dv_parse_micro_amount("-1", &i64M), "negative rej");
    DV_ASSERT(pstT, DM_TRUE == dv_parse_micro_amount("10000000000", &i64M), "1e10 ok");
  }

  /* S8 发布包 6 件套（全齐 PASS vs 0 字节 FAIL） */
  (void)dv_plat_path_join(&stPackP, pstT->acTmpDir, "release_pack");
  {
    static const char *const s_apcFiles[6] = {"final.mp4", "final.srt", "cover.png",
                                              "copy.md",   "qa.json",   "manifest.json"};
    size_t uI = 0u;
    for (uI = 0u; uI < 6u; uI++)
    {
      dv_sb_st stF;
      dv_sb_init(&stF);
      (void)dv_plat_path_join(&stF, stPackP.pcData, s_apcFiles[uI]);
      DV_ASSERT(pstT, dv__write_text(stF.pcData, "non-empty content"), "write pack slot");
      dv_sb_free(&stF);
    }
    DV_ASSERT(pstT, DV_ERR_OK == dv_release_pack_check(stPackP.pcData, &pstOut, &stErr),
              "6-piece pack passes");
    dv_json_free(pstOut);

    /* 将 cover.png 置为 0 字节应阻断 */
    {
      dv_sb_st stF;
      dv_sb_init(&stF);
      (void)dv_plat_path_join(&stF, stPackP.pcData, "cover.png");
      DV_ASSERT(pstT, dv__write_text(stF.pcData, ""), "write 0-byte cover");
      dv_sb_free(&stF);
    }
    DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_release_pack_check(stPackP.pcData, &pstOut, &stErr),
              "0-byte cover fails");
    DV_ASSERT(pstT, dv__has_finding_code(pstOut, "RELEASE_PACK_INCOMPLETE"), "incomplete code");
    dv_json_free(pstOut);
  }

  dv_sb_free(&stLedP);
  dv_sb_free(&stPackP);
  return;
}

/* ==========================================================================
 * 5. TC-VID-01 ~ TC-VID-03 (vid_gate: S5/S7/S8 + --warn-only + 复查指纹失效 + 模板防误杀)
 * ========================================================================== */

static void dv__setup_s7_fixture(dm_io dv__test_ctx_st *pstT, dm_in const char *pcProj,
                                 dm_in const char *pcDeliverName, dm_in bool_t bWithSubcheck)
{
  dv_sb_st stP;
  char acDeliverSha[65];
  char acDeliverSha12[13];
  char acQaSha[65];
  char acQaSha12[13];
  static const char *const s_apcQa[4] = {"motion", "cadence", "continuity", "levels"};
  size_t uI = 0u;

  dv_sb_init(&stP);
  (void)dv_sb_appendf(&stP, "%s/deliver/%s", pcProj, pcDeliverName);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "VIDEO_BYTES_V1"), "write deliver v1");
  DV_ASSERT(pstT, DV_ERR_OK == dv_plat_sha256_file_hex(stP.pcData, acDeliverSha), "sha deliver");
  memcpy(acDeliverSha12, acDeliverSha, 12u);
  acDeliverSha12[12] = '\0';
  for (uI = 0u; uI < 4u; uI++)
  {
    dv_sb_clear(&stP);
    (void)dv_sb_appendf(&stP, "%s/tmp/qa_v1/%s.json", pcProj, s_apcQa[uI]);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"ok\":true}"), "write qa json");
  }
  DV_ASSERT(pstT, DV_ERR_OK == dv_plat_sha256_file_hex(stP.pcData, acQaSha), "sha qa");
  memcpy(acQaSha12, acQaSha, 12u);
  acQaSha12[12] = '\0';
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
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stJ.pcData), "write qa verdict");
    dv_sb_free(&stJ);
  }
  if (DM_TRUE == bWithSubcheck)
  {
    dv_sb_clear(&stP);
    (void)dv_sb_appendf(&stP, "%s/review/v1/subcheck_v1.json", pcProj);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"ok\":true}"), "write subcheck_v1.json");
  }
  /* 独立复查正文包含模板说明“结论（通过 / 不通过）” + 真实结论行“结论：通过” */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S7_v1.md",
                      pcProj);
  {
    dv_sb_st stMd;
    dv_sb_init(&stMd);
    (void)dv_sb_appendf(&stMd,
                        "# Review\nsha: %s\n\xe8\xaf\xb4\xe6\x98\x8e\xef\xbc\x9a\xe7\xbb\x93\xe8"
                        "\xae\xba\xef\xbc\x88\xe9\x80\x9a\xe8\xbf\x87 / \xe4\xb8\x8d\xe9\x80\x9a"
                        "\xe8\xbf\x87\xef\xbc\x89\n\xe7\xbb\x93\xe8\xae\xba\xef\xbc\x9a\xe9\x80"
                        "\x9a\xe8\xbf\x87\n",
                        acDeliverSha12);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stMd.pcData), "write S7 review");
    dv_sb_free(&stMd);
  }
  dv_sb_free(&stP);
  return;
}

static void dv__test_gate_matrix(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stProj;
  dv_sb_st stP;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  dv_sb_init(&stProj);
  dv_sb_init(&stP);
  (void)dv_plat_path_join(&stProj, pstT->acTmpDir, "ep_demo");

  /* 公共：production/本期决定.json + plan_v1.json（W5C-05 S6 强检） */
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData,
                           "{\"deliver\":\"final_v1.mp4\","
                           "\"channel\":{\"lufs\":-14.0,\"lufs_tol\":1.0,\"true_peak_max\":-1.0},"
                           "\"narr\":{\"tempo\":{\"*\":1.0}},\"host_speed\":{\"P01\":1.0}}"),
            "write decision");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/plan_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"host\":[{\"a\":[\"P01\"]}]}"), "write plan_v1");

  /* S5 资产 */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_cfg_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"ids\":[\"P01\"],\"tempo\":{\"P01\":1.0}}"),
            "write narr_cfg");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_timing_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"END\":2.0}"), "write narr_timing");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/words_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"P01\":[{\"w\":\"hi\"}]}"), "write words");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narration_v1.wav", stProj.pcData);
  DV_ASSERT(pstT, dv__write_pcm_wav(stP.pcData, 48000u, 2u, 48000u * 2u * 2u, DM_FALSE),
            "write narration wav");

  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S5");
  dv_jset_str(pstArgs, "ver", "v1");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr), "S5 passes");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  dv__setup_s7_fixture(pstT, stProj.pcData, "final_v1.mp4", DM_TRUE);

  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S7");
  dv_jset_str(pstArgs, "ver", "v1");
  dv_jset_bool(pstArgs, "skip_media_probe", DM_TRUE);
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr),
            "S7 passes with template hint");
  dv_json_free(pstOut);

  /* TC-VID-03: 替换成片后，旧独立复查立即失效 */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/deliver/final_v1.mp4", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "VIDEO_BYTES_V2_REPLACED"), "replace deliverable");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr),
            "TC-VID-03 stale review rejected");
  dv_json_free(pstOut);

  /* TC-VID-02: --warn-only 缺用户原话 -> DV_ERR_ARGS 拒执行；填足 >=2 字原话 -> 放行并写审计日志 */
  dv_jset_bool(pstArgs, "warn_only", DM_TRUE);
  DV_ASSERT(pstT, DV_ERR_ARGS == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr),
            "warn_only without quote -> ARGS");
  dv_jset_str(pstArgs, "user_quote", " \xe5\xa5\xbd ");
  DV_ASSERT(pstT, DV_ERR_ARGS == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr),
            "warn_only 1-char quote -> ARGS");
  dv_jset_str(pstArgs, "user_quote", "\xe5\x85\x88\xe6\x94\xbe\xe8\xa1\x8c");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr),
            "warn_only valid quote -> OK");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/.dao-video-audit.jsonl",
                      stProj.pcData);
  DV_ASSERT(pstT, dv_plat_path_is_file(stP.pcData), "audit jsonl written");

  dv_sb_free(&stProj);
  dv_sb_free(&stP);
  return;
}

static void dv__test_gate_s8_s4_reports(dm_io dv__test_ctx_st *pstT, dm_in const char *pcProj,
                                        dm_in const char *pcDeliverSha12)
{
  dv_sb_st stP;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  dv_sb_init(&stP);

  /* S8 CutBuddy + 独立复查 + S8 门禁 + S4 门禁 + reports */
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/S8_CutBuddy\xe6\xa0\xb8"
                      "\xe5\xaf\xb9_v1.md",
                      pcProj);
  {
    dv_sb_st stMd;
    dv_sb_init(&stMd);
    (void)dv_sb_appendf(&stMd,
                        "sha: %s\n\xe7\xbb\x93\xe8\xae\xba\xef\xbc\x9a\xe9\x80\x9a\xe8"
                        "\xbf\x87\n",
                        pcDeliverSha12);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stMd.pcData), "write S8 CutBuddy");
    dv_sb_clear(&stP);
    (void)dv_sb_appendf(&stP,
                        "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                        "\xe5\xa4\x8d\xe6\x9f\xa5_S8_v1.md",
                        pcProj);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stMd.pcData), "write S8 review");
    dv_sb_free(&stMd);
  }
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", pcProj);
  dv_jset_str(pstArgs, "stage", "S8");
  dv_jset_str(pstArgs, "ver", "v1");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr), "S8 passes");
  dv_json_free(pstOut);
  dv_jset_str(pstArgs, "stage", "S4");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr), "S4 passes");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  {
    dv_call_req_st stReq;
    dv_sb_st stArgsJson;
    dv_sb_st stOutJson;
    dv_sb_init(&stArgsJson);
    dv_sb_init(&stOutJson);
    (void)dv_sb_appendf(&stArgsJson, "{\"project\":\"%s\"}", pcProj);
    memset(&stReq, 0, sizeof(stReq));
    stReq.pcAction = "reports";
    stReq.pcArgsJson = stArgsJson.pcData;
    stReq.pcActorId = "tester";
    DV_ASSERT(pstT, DV_ERR_OK == dv_call(&stReq, &stOutJson, &stErr), "dv_call reports ok");
    DV_ASSERT(pstT, (NULL != stOutJson.pcData) && (NULL != strstr(stOutJson.pcData, "\"S7\"")),
              "reports lists S7");
    dv_sb_free(&stArgsJson);
    dv_sb_free(&stOutJson);
  }
  dv_sb_free(&stP);
  return;
}

static void dv__test_gate_s4_s6_s8(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stProj;
  dv_sb_st stP;
  dv_sb_st stEdlP;
  dv_sb_st stBoardP;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  char acDeliverSha[65];
  char acDeliverSha12[13];
  char acEdlSha[13];

  dv_err_clear(&stErr);
  dv_sb_init(&stProj);
  dv_sb_init(&stP);
  dv_sb_init(&stEdlP);
  dv_sb_init(&stBoardP);
  (void)dv_plat_path_join(&stProj, pstT->acTmpDir, "ep_demo");
  (void)dv_sb_appendf(&stP, "%s/deliver/final_v1.mp4", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "VIDEO_BYTES_V1"), "restore deliver v1");
  DV_ASSERT(pstT, DV_ERR_OK == dv_plat_sha256_file_hex(stP.pcData, acDeliverSha), "sha deliver");
  memcpy(acDeliverSha12, acDeliverSha, 12u);
  acDeliverSha12[12] = '\0';

  /* 独立复查空白草稿（仅含指纹无“结论：通过”）与明确“结论：不通过”均必须拦截（W5D-07） */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S7_v1.md",
                      stProj.pcData);
  {
    dv_sb_st stDraft;
    dv_sb_init(&stDraft);
    (void)dv_sb_appendf(&stDraft, "# Draft\nsha: %s\n", acDeliverSha12);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stDraft.pcData), "write draft review");
    dv_sb_free(&stDraft);
  }
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S7");
  dv_jset_str(pstArgs, "ver", "v1");
  dv_jset_bool(pstArgs, "skip_media_probe", DM_TRUE);
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr),
            "blank draft review fails");
  dv_json_free(pstOut);
  {
    dv_sb_st stFailMd;
    dv_sb_init(&stFailMd);
    (void)dv_sb_appendf(&stFailMd,
                        "# Review\nsha: %s\n\xe7\xbb\x93\xe8\xae\xba\xef\xbc\x9a"
                        "\xe4\xb8\x8d\xe9\x80\x9a\xe8\xbf\x87\n",
                        acDeliverSha12);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stFailMd.pcData), "write fail review");
    dv_sb_free(&stFailMd);
  }
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr),
            "explicit fail review fails");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* S6 EDL + 要点表 + 独立复查 + board */
  (void)dv_sb_appendf(&stEdlP, "%s/review/v1/edl_v1.json", stProj.pcData);
  DV_ASSERT(
      pstT,
      dv__write_text(stEdlP.pcData,
                     "{\"END\":2.0,\"fps\":30,\"segs\":["
                     "{\"kind\":\"host\",\"p\":\"P01\",\"t0\":0.0,\"t1\":4.0,\"scale\":100}]}"),
      "write S6 edl");
  DV_ASSERT(pstT, DV_ERR_OK == dv_edl_sha_file(stEdlP.pcData, acEdlSha, &stErr), "S6 edl_sha");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/S6_\xe7\xb2\x97\xe5\x89\xaa\xe8\xa6\x81\xe7\x82\xb9"
                      "\xe8\xa1\xa8_v1.md",
                      stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "# notes v1\n"), "write S6 notes");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S6_v1.md",
                      stProj.pcData);
  {
    dv_sb_st stMd;
    dv_sb_init(&stMd);
    (void)dv_sb_appendf(&stMd, "edl_sha: %s\n\xe7\xbb\x93\xe8\xae\xba: \xe9\x80\x9a\xe8\xbf\x87\n",
                        acEdlSha);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stMd.pcData), "write S6 review");
    dv_sb_free(&stMd);
  }
  (void)dv_plat_path_join(&stBoardP, pstT->acTmpDir, "board.json");
  DV_ASSERT(
      pstT,
      dv__write_text(stBoardP.pcData,
                     "{\"items\":[{\"section\":\"exec\",\"stage\":\"S6\",\"item\":\"[T1] rough\","
                     "\"status\":\"\xe5\xb7\xb2\xe9\xaa\x8c\xe6\x94\xb6\","
                     "\"evidence\":\"\xe6\x9c\x9f\xe6\x9c\x9b ok \xe5\xae\x9e\xe6\xb5\x8b ok "
                     "\xe7\xbb\x93\xe8\xae\xba \xe4\xb8\x80\xe8\x87\xb4\"}]}"),
      "write board");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S6");
  dv_jset_str(pstArgs, "ver", "v1");
  dv_jset_str(pstArgs, "board", stBoardP.pcData);
  dv_jset_str(pstArgs, "tag", "[T1]");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "tester", &pstOut, &stErr),
            "S6 + board passes");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  dv__test_gate_s8_s4_reports(pstT, stProj.pcData, acDeliverSha12);

  dv_sb_free(&stEdlP);
  dv_sb_free(&stBoardP);
  dv_sb_free(&stProj);
  dv_sb_free(&stP);
  return;
}

/* ==========================================================================
 * 6. TC-VID-12: 60 分钟合成 EDL (~1,500 镜) + 12,000 字字幕全扫 < 50 ms 性能基准
 * ========================================================================== */

static void dv__test_perf_60min(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stEdlP;
  dv_sb_st stSubA;
  dv_sb_st stSubB;
  dv_sb_st stEdlJson;
  dv_json_st *pstEdlDoc = NULL;
  dv_json_st *pstFindings = NULL;
  dv_blacklist_st stBl;
  dv_error_st stErr;
  int64 i64Start = 0;
  int64 i64Elapsed = 0;
  size_t uI = 0u;
  size_t uHits = 0u;

  dv_err_clear(&stErr);
  dv_sb_init(&stEdlP);
  dv_sb_init(&stSubA);
  dv_sb_init(&stSubB);
  dv_sb_init(&stEdlJson);

  /* 构造 1,500 镜（覆盖 3,600s = 60 分钟）合法交替 A-roll / B-roll EDL */
  (void)dv_sb_append(&stEdlJson, "{\"END\":3600.0,\"fps\":30,\"segs\":[");
  for (uI = 0u; uI < 1500u; uI++)
  {
    double dT0 = (double)uI * 2.4;
    double dT1 = dT0 + 2.4;
    if (uI > 0u)
    {
      (void)dv_sb_append_ch(&stEdlJson, ',');
    }
    if ((uI % 3u) < 2u)
    {
      (void)dv_sb_appendf(
          &stEdlJson, "{\"kind\":\"aroll\",\"t0\":%.3f,\"t1\":%.3f,\"scale\":%d,\"ar\":\"A%zu\"}",
          dT0, dT1, (0u == (uI % 3u)) ? 100 : 130, uI % 20u);
    }
    else
    {
      (void)dv_sb_appendf(&stEdlJson,
                          "{\"kind\":\"broll\",\"t0\":%.3f,\"t1\":%.3f,\"src\":\"clip_%zu.mp4\"}",
                          dT0, dT1, uI);
    }
  }
  (void)dv_sb_append(&stEdlJson, "]}");

  /* 构造 12,000 字中文双文本（4,000 个 3 字短语，末段故意插入 1 字差异触发 Myers Diff） */
  for (uI = 0u; uI < 4000u; uI++)
  {
    (void)dv_sb_append(&stSubA, "\xe6\xb5\x8b\xe8\xaf\x95\xe5\xad\x97");
    if (3995u == uI)
    {
      (void)dv_sb_append(&stSubB, "\xe6\xb5\x8b\xe8\xaf\x95\xe6\x94\xb9");
    }
    else
    {
      (void)dv_sb_append(&stSubB, "\xe6\xb5\x8b\xe8\xaf\x95\xe5\xad\x97");
    }
  }

  dv_bl_init(&stBl);
  pstFindings = dv_json_new_arr();
  i64Start = dv_plat_now_ms();
  DV_ASSERT(pstT, DV_ERR_OK == dv_json_parse(stEdlJson.pcData, &pstEdlDoc, &stErr), "parse 1500");
  (void)dv_aroll_eval_doc(pstEdlDoc, &stBl, NULL, DM_FALSE, pstFindings);
  (void)dv_bl_scan_json(&stBl, pstEdlDoc, pstFindings, &uHits);
  (void)dv_sub_diff_texts(stSubA.pcData, stSubB.pcData, "perf_12k", pstFindings);
  i64Elapsed = dv_plat_now_ms() - i64Start;

  (void)printf("[PERF] 60min EDL (1500 segs) + 12,000-char diff: %lld ms (budget < 50 ms)\n",
               (long long)i64Elapsed);
  DV_ASSERT(pstT, i64Elapsed < 50, "TC-VID-12 60min scan < 50ms");
  DV_ASSERT(pstT, 1u == pstFindings->u.stArr.uLen, "exact 1 diff finding in 12,000 chars");

  dv_json_free(pstEdlDoc);
  dv_json_free(pstFindings);
  dv_bl_free(&stBl);
  dv_sb_free(&stEdlP);
  dv_sb_free(&stSubA);
  dv_sb_free(&stSubB);
  dv_sb_free(&stEdlJson);
  return;
}

/* ==========================================================================
 * 7. Round 1 冷盲审全量定向回归（W5C-02/03/05/06/07/09/11）
 * ========================================================================== */

static void dv__test_r1_security_and_ub(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stP;
  dv_sb_st stProj;
  dv_json_st *pstDoc = NULL;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  char acSha[13];

  dv_err_clear(&stErr);
  dv_sb_init(&stP);
  dv_sb_init(&stProj);

  /* W5C-03(a) + W5C-09: 大浮点与超 int64 整数解析 0 UB（ASan/UBSan 实测） */
  DV_ASSERT(pstT,
            DV_ERR_OK == dv_json_parse("{\"x\":1e30,\"y\":-1e30,\"big\":999999999999999999999999}",
                                       &pstDoc, &stErr),
            "W5C-03 parse 1e30/-1e30/huge int 0 UB");
  DV_ASSERT(pstT, (NULL != pstDoc) && (DV_JSON_FLOAT == dv_json_obj_get(pstDoc, "big")->eType),
            "W5C-09 ERANGE int falls back to float");
  dv_json_free(pstDoc);

  /* W5C-09: clip_off=0.0 不提升 int 为 float（对齐 stage_gate.py:54） */
  (void)dv_plat_path_join(&stP, pstT->acTmpDir, "edl_clip0.json");
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData,
                           "{\"END\":5.0,\"fps\":30,\"segs\":[{\"kind\":\"host\",\"p\":\"P01\","
                           "\"inn\":2,\"clip_off\":0.0,\"src_orig\":\"raw.mp4\"}]}"),
            "write edl_clip0");
  DV_ASSERT(pstT, DV_ERR_OK == dv_edl_sha_file(stP.pcData, acSha, &stErr), "edl_sha clip0 ok");
  DV_ASSERT(pstT, 0 == strcmp(acSha, "b3c153d56524"), "W5C-09 clip_off=0.0 matches stage_gate.py");

  /* W5C-02(b): 恶意 ver 路径穿越返 DV_ERR_ARGS */
  (void)dv_plat_path_join(&stProj, pstT->acTmpDir, "ep_demo");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S4");
  dv_jset_str(pstArgs, "ver", "../../../../tmp/pwned");
  DV_ASSERT(pstT, DV_ERR_ARGS == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "W5C-02(b) malicious ver rejected with ARGS");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* W5C-02(d): 恶意 deliver "../escape.mp4" 返 DV_ERR_FORBIDDEN */
  dv_sb_clear(&stProj);
  (void)dv_plat_path_join(&stProj, pstT->acTmpDir, "ep_bad_deliver");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"deliver\":\"../escape.mp4\"}"),
            "write bad deliver");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S7");
  dv_jset_str(pstArgs, "ver", "v1");
  dv_jset_bool(pstArgs, "skip_media_probe", DM_TRUE);
  DV_ASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "W5C-02(d) deliver ../ rejected with FORBIDDEN");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* W5C-02(d): 恶意 manifest.json "../escape.mp4" 返 DV_ERR_FORBIDDEN */
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, pstT->acTmpDir, "bad_pack/manifest.json");
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"files\":{\"video\":\"../escape.mp4\"}}"),
            "write bad manifest");
  DV_ASSERT(pstT, DV_ERR_FORBIDDEN == dv_release_pack_check(stP.pcData, &pstOut, &stErr),
            "W5C-02(d) manifest ../ rejected with FORBIDDEN");
  dv_json_free(pstOut);

  /* W5C-03(c): S5 events.json 畸形 span: ["1", null] 报错不崩 */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/fx/G_v1/ae/events.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"E1\":{\"span\":[\"1\",null]}}"),
            "write bad events.json");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_cfg_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"ids\":[\"P01\"],\"tempo\":{\"P01\":1.0}}"),
            "write narr_cfg");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S5");
  dv_jset_str(pstArgs, "ver", "v1");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "W5C-03(c) non-numeric span fails cleanly");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* W5C-09 + W5C-11: 中文模糊词上下文不劈裂 UTF-8 & sub_diff 空串不误报 */
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, pstT->acTmpDir, "ho_utf8.json");
  DV_ASSERT(pstT,
            dv__write_text(
                stP.pcData,
                "{\"notes\":\"\xe4\xb8\x80\xe4\xba\x8c\xe4\xb8\x89\xe5\x9b\x9b\xe4\xba\x94\xe5"
                "\x85\xad\xe4\xb8\x83\xe7\x9c\x8b\xe6\x83\x85\xe5\x86\xb5\xe5\x85\xab\xe4\xb9\x9d"
                "\xe5\x8d\x81\",\"artifacts\":[]}"),
            "write ho_utf8");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "handoff", stP.pcData);
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_handoff(pstArgs, &pstOut, &stErr),
            "W5C-09 chinese vague hit");
  {
    const dv_json_st *pstFs = dv_json_obj_get(pstOut, "findings");
    const char *pcCtx =
        (pstFs->u.stArr.uLen > 0u) ? dv_jget_str(pstFs->u.stArr.ppstItems[0], "context") : NULL;
    DV_ASSERT(pstT, (NULL != pcCtx) && (0x80u != ((unsigned char)pcCtx[0] & 0xC0u)),
              "W5C-09 UTF-8 context starts on valid lead byte");
  }
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "script", "");
  dv_jset_str(pstArgs, "tts_lines", "");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_sub_diff(pstArgs, &pstOut, &stErr),
            "W5C-11 empty script/tts strings do not trigger bogus diff");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* DAO-090: dv_format_tc 边界（0/-0/负/NaN/±inf/正常/超大防 UB 夹紧） */
  {
    char acTc[24];
    dv_format_tc(0.0, acTc);
    DV_ASSERT(pstT, 0 == strcmp(acTc, "00:00:00.000"), "dv_format_tc(0.0)");
    dv_format_tc(-0.0, acTc);
    DV_ASSERT(pstT, 0 == strcmp(acTc, "00:00:00.000"), "dv_format_tc(-0.0)");
    dv_format_tc(-5.0, acTc);
    DV_ASSERT(pstT, 0 == strcmp(acTc, "00:00:00.000"), "dv_format_tc(-5.0)");
    dv_format_tc((double)NAN, acTc);
    DV_ASSERT(pstT, 0 == strcmp(acTc, "00:00:00.000"), "dv_format_tc(NAN)");
    dv_format_tc((double)INFINITY, acTc);
    DV_ASSERT(pstT, 0 == strcmp(acTc, "00:00:00.000"), "dv_format_tc(+INF)");
    dv_format_tc(-(double)INFINITY, acTc);
    DV_ASSERT(pstT, 0 == strcmp(acTc, "00:00:00.000"), "dv_format_tc(-INF)");
    dv_format_tc(3661.25, acTc);
    DV_ASSERT(pstT, 0 == strcmp(acTc, "01:01:01.250"), "dv_format_tc(3661.25)");
    dv_format_tc(1e30, acTc);
    DV_ASSERT(pstT, 0 == strcmp(acTc, "99999:59:59.999"), "dv_format_tc(1e30)");
  }

  dv_sb_free(&stP);
  dv_sb_free(&stProj);
  return;
}

static void dv__test_r1_s6_s7_semantics(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stProj;
  dv_sb_st stP;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  char acEdlSha[13];

  dv_err_clear(&stErr);
  dv_sb_init(&stProj);
  dv_sb_init(&stP);
  (void)dv_plat_path_join(&stProj, pstT->acTmpDir, "ep_r1_sem");

  /* W5C-05: 字典型 host_speed + 数组型 host_speed_例外 + W5C-07 fail-open 消除 */
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(
                stP.pcData,
                "{\"deliver\":\"ok.mp4\",\"host_speed\":{\"P01\":1.0,\"P05\":1.2},"
                "\"host_speed_\xe4\xbe\x8b\xe5\xa4\x96\":[{\"p\":\"P01\",\"ar\":\"A1\",\"f0\":0,"
                "\"f1\":119,\"speed\":1.15,\"\xe6\x9d\xa5\xe6\xba\x90\":\"user\"}]}"),
            "write r1 decision");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/plan_v1.json", stProj.pcData);
  DV_ASSERT(
      pstT,
      dv__write_text(stP.pcData,
                     "{\"host\":[{\"a\":[\"P01\"]},{\"a\":[\"P05\"]}],"
                     "\"bkw\":[[\"P01\",\"\xe8\xbf\x99\xe6\x98\xaf\xe5\xae\x8c\xe6\x95\xb4\"]]}"),
      "write r1 plan_v1");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/edl_v1.json", stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData,
                           "{\"END\":12.0,\"fps\":30,\"segs\":["
                           "{\"kind\":\"host\",\"p\":\"P01\",\"ar\":\"A1\",\"t0\":0.0,\"t1\":4.0,"
                           "\"f0\":0,\"f1\":120,\"speed\":1.15,\"scale\":100},"
                           "{\"kind\":\"host\",\"p\":\"P05\",\"ar\":\"A2\",\"t0\":6.0,\"t1\":10.0,"
                           "\"f0\":180,\"f1\":300,\"speed\":1.2,\"scale\":100}]}"),
            "write r1 edl");
  DV_ASSERT(pstT, DV_ERR_OK == dv_edl_sha_file(stP.pcData, acEdlSha, &stErr), "r1 edl_sha");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/S6_\xe7\xb2\x97\xe5\x89\xaa\xe8\xa6\x81\xe7\x82\xb9"
                      "\xe8\xa1\xa8_v1.md",
                      stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "v1"), "r1 notes");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S6_v1.md",
                      stProj.pcData);
  {
    dv_sb_st stMd;
    dv_sb_init(&stMd);
    (void)dv_sb_appendf(&stMd, "sha: %s\n\xe7\xbb\x93\xe8\xae\xba: \xe9\x80\x9a\xe8\xbf\x87\n",
                        acEdlSha);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stMd.pcData), "r1 S6 review");
    dv_sb_free(&stMd);
  }
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S6");
  dv_jset_str(pstArgs, "ver", "v1");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "W5C-05 dict host_speed + array host_speed_例外 passes");
  dv_json_free(pstOut);

  /* W5C-07: 传入不存在的 blacklist -> 必须显式 FAIL，禁止 fail-open */
  dv_jset_str(pstArgs, "blacklist", "/tmp/nonexistent_bl_w5c07.txt");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "W5C-07 missing blacklist fails instead of fail-open");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  /* W5C-06: 对象型 tts_lines {"lines":[...]} 半句提醒 JUDGE + QA candidates/8条同理由 JUDGE */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/drafts/\xe8\xaf\xbb\xe9\x9f\xb3/tts_lines.json", stProj.pcData);
  DV_ASSERT(
      pstT,
      dv__write_text(stP.pcData,
                     "{\"lines\":[{\"id\":\"P01\",\"script\":\"\xe8\xbf\x99\xe6\x98\xaf\xe5\xae\x8c"
                     "\xe6\x95\xb4\xe7\x9a\x84\xe5\x8f\xa5\xe5\xad\x90\xe3\x80\x82\"}]}"),
      "write object tts_lines");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/tmp/qa_v1/continuity.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"candidates\":[1,2,3,4,5,6,7,8]}"),
            "write continuity with 8 candidates");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/S7_qa\xe5\x80\x99\xe9\x80"
                      "\x89\xe7\xbb\x93\xe8\xae\xba_v1.json",
                      stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData,
                           "{\"\xe7\xbb\x93\xe8\xae\xba\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"items\":["
                           "{\"src\":\"continuity\",\"\xe7\x90\x86\xe7\x94\xb1\":\"ok\"},"
                           "{\"src\":\"continuity\",\"\xe7\x90\x86\xe7\x94\xb1\":\"ok\"},"
                           "{\"src\":\"continuity\",\"\xe7\x90\x86\xe7\x94\xb1\":\"ok\"},"
                           "{\"src\":\"continuity\",\"\xe7\x90\x86\xe7\x94\xb1\":\"ok\"},"
                           "{\"src\":\"continuity\",\"\xe7\x90\x86\xe7\x94\xb1\":\"ok\"},"
                           "{\"src\":\"continuity\",\"\xe7\x90\x86\xe7\x94\xb1\":\"ok\"},"
                           "{\"src\":\"continuity\",\"\xe7\x90\x86\xe7\x94\xb1\":\"ok\"},"
                           "{\"src\":\"continuity\",\"\xe7\x90\x86\xe7\x94\xb1\":\"ok\"}]}"),
            "write 8 identical reasons");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S7");
  dv_jset_str(pstArgs, "ver", "v1");
  dv_jset_bool(pstArgs, "skip_media_probe", DM_TRUE);
  (void)dv_mod_gate(pstArgs, "qa", &pstOut, &stErr);
  {
    dv_sb_st stSer;
    dv_sb_init(&stSer);
    (void)dv_json_serialize(pstOut, &stSer);
    DV_ASSERT(pstT, (NULL != stSer.pcData) && (NULL != strstr(stSer.pcData, "half-sentence")),
              "W5C-06 bkw half-sentence emits JUDGE");
    DV_ASSERT(pstT, (NULL != stSer.pcData) && (NULL != strstr(stSer.pcData, "same reason >= 8")),
              "W5C-06 8 identical QA reasons emits JUDGE");
    dv_sb_free(&stSer);
  }
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  dv_sb_free(&stProj);
  dv_sb_free(&stP);
  return;
}

static bool_t dv__has_check_verdict(dm_in const dv_json_st *pstOut, dm_in const char *pcItemSub,
                                    dm_in const char *pcVerdict)
{
  const dv_json_st *pstArr = dv_json_obj_get(pstOut, "checks");
  size_t uI = 0u;

  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const char *pcItem = dv_jget_str(pstArr->u.stArr.ppstItems[uI], "item");
    const char *pcV = dv_jget_str(pstArr->u.stArr.ppstItems[uI], "verdict");
    if ((NULL != pcItem) && (NULL != strstr(pcItem, pcItemSub)) && (NULL != pcV) &&
        (0 == strcmp(pcV, pcVerdict)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dv__test_w56_s5_and_reports(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stProj;
  dv_sb_st stP;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  char *pcMd = NULL;
  size_t uMdLen = 0u;

  dv_err_clear(&stErr);
  dv_sb_init(&stProj);
  dv_sb_init(&stP);
  (void)dv_plat_path_join(&stProj, pstT->acTmpDir, "ep_w56_s5");

  /* S5: keep_all_gaps + narr.hook + S5_读音疑点.md */
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData, "{\"narr\":{\"tempo\":{\"*\":1.0},\"keep_all_gaps\":true,"
                                       "\"hook\":{\"cfg\":\"hook_v1.json\",\"paras\":{\"P01\":1.1},"
                                       "\"\xe5\x88\xb0\":\"P01\"}}}"),
            "write w56 s5 decision");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_cfg_v1.json", stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData,
                           "{\"ids\":[\"P01\",\"P02\"],\"tempo\":{\"P01\":1.0,\"P02\":1.0},"
                           "\"keep_gap\":[\"P01\"]}"),
            "write narr_cfg missing P02 in keep_gap");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_timing_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"END\":2.0}"), "write s5 timing");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/words_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"P01\":[{\"w\":\"a\"}],\"P02\":[{\"w\":\"b\"}]}"),
            "write s5 words");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narration_v1.wav", stProj.pcData);
  DV_ASSERT(pstT, dv__write_pcm_wav(stP.pcData, 48000u, 2u, 48000u * 2u * 2u, DM_FALSE),
            "write s5 wav");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/S5_\xe8\xaf\xbb\xe9\x9f\xb3\xe7\x96\x91\xe7\x82\xb9.md",
                      stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "# doubts\n- word1\n"), "write s5 doubts");

  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S5");
  dv_jset_str(pstArgs, "ver", "v1");
  /* 缺 keep_gap P02 且缺 hook_v1.json -> FAIL */
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S5 fails when keep_gap lacks P02 and hook cfg missing");
  DV_ASSERT(pstT,
            dv__has_check_verdict(pstOut, "keep_all_gaps", "\xe4\xb8\x8d\xe9\x80\x9a\xe8\xbf\x87"),
            "S5 keep_all_gaps FAIL");
  DV_ASSERT(pstT,
            dv__has_check_verdict(pstOut, "hook tempo", "\xe4\xb8\x8d\xe9\x80\x9a\xe8\xbf\x87"),
            "S5 hook cfg missing FAIL");
  dv_json_free(pstOut);

  /* 补齐 keep_gap，但 hook_v1.json 倍率不一致 -> 仍 FAIL */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_cfg_v1.json", stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData,
                           "{\"ids\":[\"P01\",\"P02\"],\"tempo\":{\"P01\":1.0,\"P02\":1.0},"
                           "\"keep_gap\":[\"P01\",\"P02\"]}"),
            "write complete keep_gap");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/hook_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"tempo\":{\"P01\":1.05}}"),
            "write mismatched hook");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S5 fails when hook tempo mismatches");
  dv_json_free(pstOut);

  /* 修正 hook_v1.json 倍率 -> PASS，且读音疑点 JUDGE 不阻断 PASS */
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"tempo\":{\"P01\":1.1}}"), "write matching hook");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S5 passes with keep_all_gaps + hook + doubts JUDGE");
  DV_ASSERT(
      pstT,
      dv__has_check_verdict(pstOut, "pronunciation doubts", "\xe5\xbe\x85\xe5\x88\xa4\xe6\x96\xad"),
      "S5 doubts row is JUDGE");
  {
    dv_sb_st stSer;
    dv_sb_init(&stSer);
    (void)dv_json_serialize(pstOut, &stSer);
    DV_ASSERT(pstT,
              (NULL != stSer.pcData) &&
                  (NULL != strstr(stSer.pcData, "S5_\xe8\xaf\xbb\xe9\x9f\xb3\xe7\x96\x91"
                                                "\xe7\x82\xb9.md")),
              "S5 doubts row cites filename");
    dv_sb_free(&stSer);
  }
  dv_json_free(pstOut);

  /* 验证 MD 报告 6 列表头「说明」 */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe5\x85\xb3\xe5\x8f\xa3_S5_v1.md",
                      stProj.pcData);
  DV_ASSERT(pstT,
            DV_ERR_OK == dv_plat_read_file(stP.pcData, DV_MAX_SMALL_BYTES, &pcMd, &uMdLen, &stErr),
            "read S5 md report");
  DV_ASSERT(pstT,
            (NULL != pcMd) &&
                (NULL != strstr(pcMd, "| # | \xe6\xa3\x80\xe6\x9f\xa5\xe9\xa1\xb9 | "
                                      "\xe6\x9c\x9f\xe6\x9c\x9b | \xe5\xae\x9e\xe6\xb5\x8b | "
                                      "\xe7\xbb\x93\xe8\xae\xba | \xe8\xaf\xb4\xe6\x98\x8e |")),
            "MD report has 6-col table header with note");
  dv_plat_free_file_buf(pcMd);
  dv_json_free(pstArgs);
  dv_sb_free(&stProj);
  dv_sb_free(&stP);
  return;
}

static void dv__test_w56_s6_parity(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stRoot;
  dv_sb_st stProj;
  dv_sb_st stP;
  dv_sb_st stEdlP;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  char acEdlSha[13];

  dv_err_clear(&stErr);
  dv_sb_init(&stRoot);
  dv_sb_init(&stProj);
  dv_sb_init(&stP);
  dv_sb_init(&stEdlP);
  (void)dv_plat_path_join(&stRoot, pstT->acTmpDir, "w56_s6_root");
  (void)dv_plat_path_join(&stProj, stRoot.pcData, "series/ep_s6");

  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"host_speed\":{\"P01\":1.0}}"), "write s6 dec");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/plan_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"host\":[{\"a\":[\"P01\"]}]}"), "write s6 plan");

  /* EDL 含字符串 back、放慢 <0.9x、超长图形 >12s、暂代镜头、补位镜头 */
  (void)dv_sb_appendf(&stEdlP, "%s/review/v1/edl_v1.json", stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(
                stEdlP.pcData,
                "{\"END\":25.0,\"fps\":30,\"segs\":["
                "{\"kind\":\"host\",\"p\":\"P01\",\"ar\":\"ACT_OK\",\"t0\":0.0,\"t1\":4.0,"
                "\"f0\":0,\"f1\":120,\"inn\":0.0,\"speed\":1.0,\"scale\":100},"
                "{\"kind\":\"broll\",\"p\":\"P02\",\"t0\":4.0,\"t1\":7.0,\"md5\":\"m1\",\"idx\":1,"
                "\"ref\":\"R1\",\"speed\":0.75,\"note\":"
                "\"\xe6\x9a\x82\xe4\xbb\xa3\xe7\x94\xbb\xe9\x9d\xa2\"},"
                "{\"kind\":\"broll\",\"p\":\"P03\",\"t0\":7.0,\"t1\":10.0,\"md5\":\"m1\",\"idx\":1,"
                "\"ref\":\"R1\",\"speed\":1.0,\"back\":"
                "\"\xe5\x9b\x9e\xe5\x88\x87\xe5\x91\xbc\xe5\xba\x94\","
                "\"note\":\"\xe8\xa1\xa5\xe4\xbd\x8d\xe9\x95\x9c\xe5\xa4\xb4\"},"
                "{\"kind\":\"gfx\",\"p\":\"P04\",\"gfx\":\"G_CARD\",\"f0\":300,\"f1\":750}"
                "]}"),
            "write w56 s6 edl");
  DV_ASSERT(pstT, DV_ERR_OK == dv_edl_sha_file(stEdlP.pcData, acEdlSha, &stErr), "s6 edl_sha");

  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S6_v1.md",
                      stProj.pcData);
  {
    dv_sb_st stMd;
    dv_sb_init(&stMd);
    (void)dv_sb_appendf(&stMd, "edl_sha: %s\n\xe7\xbb\x93\xe8\xae\xba: \xe9\x80\x9a\xe8\xbf\x87\n",
                        acEdlSha);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stMd.pcData), "write s6 review");
    dv_sb_free(&stMd);
  }
  /* 要点表含“结论：不通过”必须拦截 */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/S6_\xe7\xb2\x97\xe5\x89\xaa\xe8\xa6\x81\xe7\x82\xb9"
                      "\xe8\xa1\xa8_v1.md",
                      stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData, "v1\n\xe7\xbb\x93\xe8\xae\xba\xef\xbc\x9a"
                                       "\xe4\xb8\x8d\xe9\x80\x9a\xe8\xbf\x87\n"),
            "write failing roughcut notes");
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S6");
  dv_jset_str(pstArgs, "ver", "v1");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S6 blocks roughcut notes with 结论：不通过");
  dv_json_free(pstOut);

  /* 修复要点表后，字符串 back + 5 项提醒均输出且不阻断 PASS */
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "# notes v1\n"), "write ok roughcut notes");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S6 passes with string back + 5 JUDGE/INFO reminders");
  DV_ASSERT(
      pstT,
      dv__has_check_verdict(pstOut, "duplicate broll back reason", "\xe9\x80\x9a\xe8\xbf\x87"),
      "string back accepted as valid back reason");
  DV_ASSERT(
      pstT,
      dv__has_check_verdict(pstOut, "broll back list", "\xe5\xbe\x85\xe5\x88\xa4\xe6\x96\xad"),
      "S6 back list JUDGE");
  DV_ASSERT(pstT,
            dv__has_check_verdict(pstOut, "broll slow", "\xe5\xbe\x85\xe5\x88\xa4\xe6\x96\xad"),
            "S6 slow broll JUDGE");
  DV_ASSERT(pstT, dv__has_check_verdict(pstOut, "gfx duration", "\xe8\xae\xb0\xe5\xbd\x95"),
            "S6 gfx duration INFO");
  DV_ASSERT(pstT, dv__has_check_verdict(pstOut, "long gfx", "\xe5\xbe\x85\xe5\x88\xa4\xe6\x96\xad"),
            "S6 long gfx >12s JUDGE");
  DV_ASSERT(
      pstT,
      dv__has_check_verdict(pstOut, "placeholder broll", "\xe5\xbe\x85\xe5\x88\xa4\xe6\x96\xad"),
      "S6 placeholder broll JUDGE");
  DV_ASSERT(
      pstT,
      dv__has_check_verdict(pstOut, "fallback fill broll", "\xe5\xbe\x85\xe5\x88\xa4\xe6\x96\xad"),
      "S6 fallback fill broll JUDGE");
  dv_json_free(pstOut);

  /* 自动探测 <proj>/../../共用素材/A-roll动作库/动作索引.json 拦住源长不足 */
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, stRoot.pcData,
                          "\xe5\x85\xb1\xe7\x94\xa8\xe7\xb4\xa0\xe6\x9d\x90/"
                          "A-roll\xe5\x8a\xa8\xe4\xbd\x9c\xe5\xba\x93/"
                          "\xe5\x8a\xa8\xe4\xbd\x9c\xe7\xb4\xa2\xe5\xbc\x95.json");
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"items\":[{\"id\":\"ACT_OK\",\"duration\":1.5}]}"),
            "write auto-probed action index");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S6 auto-probed action index catches AROLL_SRC_TOO_SHORT");
  DV_ASSERT(pstT, dv__has_finding_code(pstOut, "AROLL_SRC_TOO_SHORT"),
            "AROLL_SRC_TOO_SHORT emitted via auto-probe");
  dv_json_free(pstOut);

  /* 显式传入不存在的 --action-index 仍严格 FAIL（不 fail-open），且空白 back 必拦 */
  dv_plat_unlink(stP.pcData);
  DV_ASSERT(pstT,
            dv__write_text(
                stEdlP.pcData,
                "{\"END\":10.0,\"fps\":30,\"segs\":["
                "{\"kind\":\"host\",\"p\":\"P01\",\"ar\":\"ACT_OK\",\"t0\":0.0,\"t1\":4.0,"
                "\"f0\":0,\"f1\":120,\"inn\":0.0,\"speed\":1.0,\"scale\":100},"
                "{\"kind\":\"broll\",\"p\":\"P02\",\"t0\":4.0,\"t1\":7.0,\"md5\":\"m1\",\"idx\":1},"
                "{\"kind\":\"broll\",\"p\":\"P03\",\"t0\":7.0,\"t1\":10.0,\"md5\":\"m1\",\"idx\":1,"
                "\"back\":\"   \"}]}"),
            "write edl with blank back");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S6 rejects whitespace-only back");
  dv_json_free(pstOut);
  dv_jset_str(pstArgs, "action_index", "/tmp/nonexistent_action_index_w56.json");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "explicit missing action_index strictly fails");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  dv_sb_free(&stRoot);
  dv_sb_free(&stProj);
  dv_sb_free(&stP);
  dv_sb_free(&stEdlP);
  return;
}

static void dv__test_w56_s7_parity(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stProj;
  dv_sb_st stP;
  dv_sb_st stSubP;
  dv_sb_st stScriptP;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  char *pcMd = NULL;
  size_t uMdLen = 0u;

  dv_err_clear(&stErr);
  dv_sb_init(&stProj);
  dv_sb_init(&stP);
  dv_sb_init(&stSubP);
  dv_sb_init(&stScriptP);
  (void)dv_plat_path_join(&stProj, pstT->acTmpDir, "ep_w56_s7");
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"deliver\":\"final.mp4\"}"),
            "write s7 dec without channel");
  dv__setup_s7_fixture(pstT, stProj.pcData, "final.mp4", DM_FALSE);

  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S7");
  dv_jset_str(pstArgs, "ver", "v1");
  dv_jset_bool(pstArgs, "skip_media_probe", DM_TRUE);
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S7 blocks when channel missing and subcheck missing");
  {
    const dv_json_st *pstMiss = dv_json_obj_get(pstOut, "missing_decisions");
    DV_ASSERT(pstT,
              (NULL != pstMiss) && (DV_JSON_ARR == pstMiss->eType) && (pstMiss->u.stArr.uLen > 0u),
              "JSON output contains missing_decisions array");
  }
  DV_ASSERT(
      pstT,
      dv__has_check_verdict(pstOut, "subtitle subcheck", "\xe4\xb8\x8d\xe9\x80\x9a\xe8\xbf\x87"),
      "S7 missing subcheck_v1.json fails");
  dv_json_free(pstOut);

  /* 核验 MD 报告显式写出“缺本期决定”小节 */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe5\x85\xb3\xe5\x8f\xa3_S7_v1.md",
                      stProj.pcData);
  DV_ASSERT(pstT,
            DV_ERR_OK == dv_plat_read_file(stP.pcData, DV_MAX_SMALL_BYTES, &pcMd, &uMdLen, &stErr),
            "read S7 md");
  DV_ASSERT(
      pstT,
      (NULL != pcMd) &&
          (NULL != strstr(pcMd, "\xe7\xbc\xba\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a")) &&
          (NULL != strstr(pcMd, "missing decision: channel")),
      "S7 md contains missing_decisions section");
  dv_plat_free_file_buf(pcMd);

  /* channel 缺 true_peak_max -> FAIL；补齐后校验 subcheck_v1.json 损坏/不通过/通过 */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData, "{\"deliver\":\"final.mp4\",\"channel\":{\"lufs\":-14}}"),
            "write channel missing peak");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S7 blocks channel missing true_peak_max");
  dv_json_free(pstOut);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData, "{\"deliver\":\"final.mp4\","
                                       "\"channel\":{\"lufs\":-14.0,\"true_peak_max\":-1.0}}"),
            "write s7 dec with channel");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/subcheck_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "[broken_json]"), "write broken subcheck");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S7 blocks broken subcheck_v1.json");
  dv_json_free(pstOut);
  DV_ASSERT(
      pstT,
      dv__write_text(stP.pcData,
                     "{\"\xe7\xbb\x93\xe8\xae\xba\":\"\xe4\xb8\x8d\xe9\x80\x9a\xe8\xbf\x87\"}"),
      "write failing subcheck_v1.json");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S7 blocks failing subcheck_v1.json");
  dv_json_free(pstOut);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"ok\":true}"), "write ok subcheck_v1.json");
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S7 passes with channel + ok subcheck_v1.json");
  dv_json_free(pstOut);

  /* 删除 subcheck_v1.json，改传显式 --subtitle + --script -> 优先走内置 Myers diff 通过 */
  dv_plat_unlink(stP.pcData);
  (void)dv_plat_path_join(&stScriptP, stProj.pcData, "script.md");
  (void)dv_plat_path_join(&stSubP, stProj.pcData, "sub.srt");
  DV_ASSERT(pstT,
            dv__write_text(stScriptP.pcData, "\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96\xe7\x95\x8c\n"),
            "write s7 script");
  DV_ASSERT(pstT,
            dv__write_text(stSubP.pcData, "1\n00:00:00,000 --> 00:00:03,000\n"
                                          "\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96\xe7\x95\x8c\n"),
            "write s7 srt");
  dv_jset_str(pstArgs, "script", stScriptP.pcData);
  dv_jset_str(pstArgs, "subtitle", stSubP.pcData);
  DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "S7 with explicit --subtitle uses built-in diff instead of subcheck json");
  dv_json_free(pstOut);
  dv_json_free(pstArgs);

  dv_sb_free(&stProj);
  dv_sb_free(&stP);
  dv_sb_free(&stSubP);
  dv_sb_free(&stScriptP);
  return;
}

static bool_t dv__is_valid_utf8(dm_in const char *pcStr)
{
  size_t uLen = (NULL != pcStr) ? strlen(pcStr) : 0u;
  size_t uPos = 0u;

  while (uPos < uLen)
  {
    unsigned char uc = (unsigned char)pcStr[uPos];
    size_t uNeed =
        (uc < 0x80u) ? 1u
                     : (((uc & 0xE0u) == 0xC0u)
                            ? 2u
                            : (((uc & 0xF0u) == 0xE0u) ? 3u : (((uc & 0xF8u) == 0xF0u) ? 4u : 0u)));
    size_t uK = 1u;
    if ((0u == uNeed) || ((uPos + uNeed) > uLen))
    {
      return DM_FALSE;
    }
    for (uK = 1u; uK < uNeed; uK++)
    {
      if (0x80u != ((unsigned char)pcStr[uPos + uK] & 0xC0u))
      {
        return DM_FALSE;
      }
    }
    uPos += uNeed;
  }
  return DM_TRUE;
}

static bool_t dv__all_checks_valid_utf8(dm_in const dv_json_st *pstOut)
{
  const dv_json_st *pstArr = dv_json_obj_get(pstOut, "checks");
  size_t uI = 0u;

  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const char *pcAct = dv_jget_str(pstArr->u.stArr.ppstItems[uI], "actual");
    if ((NULL != pcAct) && (DM_FALSE == dv__is_valid_utf8(pcAct)))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dv__test_w56_r2_s5_sandbox(dm_io dv__test_ctx_st *pstT, dm_in const char *pcProj,
                                       dm_in const char *pcOutFile)
{
  dv_sb_st stP;
  dv_json_st *pstArgs = dv_json_new_obj();
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  dm_fs_st stSym;

  dv_err_clear(&stErr);
  dv_sb_init(&stP);
  /* L2: S5 缺 narr 且缺 narr_cfg -> missing_decisions 必含 narr */
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      pcProj);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{}"), "write empty dec");
  dv_jset_str(pstArgs, "project", pcProj);
  dv_jset_str(pstArgs, "stage", "S5");
  dv_jset_str(pstArgs, "ver", "v1");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr), "L2 S5 fail");
  {
    dv_sb_st stSer;
    dv_sb_init(&stSer);
    (void)dv_json_serialize(dv_json_obj_get(pstOut, "missing_decisions"), &stSer);
    DV_ASSERT(pstT, (NULL != stSer.pcData) && (NULL != strstr(stSer.pcData, "narr")),
              "L2 S5 missing_decisions includes narr even without narr_cfg");
    dv_sb_free(&stSer);
  }
  dv_json_free(pstOut);

  /* H1a: S5 hook.cfg 路径穿越（带 --warn-only 仍返 DV_ERR_FORBIDDEN） */
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData,
                           "{\"narr\":{\"tempo\":{\"*\":1.0},"
                           "\"hook\":{\"cfg\":\"../../etc/passwd\",\"paras\":{\"P01\":1.0}}}}"),
            "write hook traversal dec");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/narr_cfg_v1.json", pcProj);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"ids\":[\"P01\"],\"tempo\":{\"P01\":1.0}}"),
            "write r2 narr_cfg");
  dv_jset_bool(pstArgs, "warn_only", DM_TRUE);
  dv_jset_str(pstArgs, "user_quote", "\xe5\x85\x88\xe6\x94\xbe\xe8\xa1\x8c");
  DV_ASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "H1a hook.cfg traversal -> FORBIDDEN despite warn_only");
  dv_json_free(pstOut);

  /* H1b: review/v1/hook_v1.json 符号链接逃逸 -> FORBIDDEN */
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      pcProj);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData,
                           "{\"narr\":{\"tempo\":{\"*\":1.0},"
                           "\"hook\":{\"cfg\":\"hook_v1.json\",\"paras\":{\"P01\":1.0}}}}"),
            "write hook symlink dec");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/hook_v1.json", pcProj);
  dv_plat_unlink(stP.pcData);
  memset(&stSym, 0, sizeof(stSym));
  if (0 == dm_fs_symlink(NULL, &stSym, pcOutFile, stP.pcData, 0, NULL))
  {
    DV_ASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
              "H1b hook symlink escape -> FORBIDDEN");
    dv_json_free(pstOut);
  }
  dm_fs_req_cleanup(&stSym);
  dv_plat_unlink(stP.pcData);
  dv_json_free(pstArgs);
  dv_sb_free(&stP);
  return;
}

static void dv__test_w56_r2_sandbox(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stRoot;
  dv_sb_st stProj;
  dv_sb_st stP;
  dv_sb_st stOutFile;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  dm_fs_st stSym;
  char acEdlSha[13];

  dv_err_clear(&stErr);
  dv_sb_init(&stRoot);
  dv_sb_init(&stProj);
  dv_sb_init(&stP);
  dv_sb_init(&stOutFile);
  (void)dv_plat_path_join(&stRoot, pstT->acTmpDir, "w56_r2_box");
  (void)dv_plat_path_join(&stProj, stRoot.pcData, "series/ep_sec");
  (void)dv_plat_path_join(&stOutFile, pstT->acTmpDir, "r2_outside.json");
  DV_ASSERT(pstT, dv__write_text(stOutFile.pcData, "{\"tempo\":{\"P01\":1.0}}"), "write outside");

  dv__test_w56_r2_s5_sandbox(pstT, stProj.pcData, stOutFile.pcData);

  /* H2a/H2b: S6 动作索引 symlink 逃逸 FORBIDDEN + projects_root 守卫不越界爬出 */
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"host_speed\":{\"P01\":1.0}}"), "write H2 dec");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/plan_v1.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"host\":[{\"a\":[\"P01\"]}]}"), "write H2 plan");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/edl_v1.json", stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData,
                           "{\"END\":4.0,\"fps\":30,\"segs\":[{\"kind\":\"host\",\"p\":\"P01\","
                           "\"ar\":\"A1\",\"t0\":0.0,\"t1\":4.0,\"f0\":0,\"f1\":120,\"inn\":0.0,"
                           "\"speed\":1.0,\"scale\":100}]}"),
            "write H2 edl");
  DV_ASSERT(pstT, DV_ERR_OK == dv_edl_sha_file(stP.pcData, acEdlSha, &stErr), "H2 edl_sha");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/S6_\xe7\xb2\x97\xe5\x89\xaa\xe8\xa6\x81\xe7\x82\xb9"
                      "\xe8\xa1\xa8_v1.md",
                      stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "v1\n"), "write H2 notes");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S6_v1.md",
                      stProj.pcData);
  {
    dv_sb_st stMd;
    dv_sb_init(&stMd);
    (void)dv_sb_appendf(&stMd, "sha: %s\n\xe7\xbb\x93\xe8\xae\xba: \xe9\x80\x9a\xe8\xbf\x87\n",
                        acEdlSha);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stMd.pcData), "write H2 review");
    dv_sb_free(&stMd);
  }
  dv_sb_clear(&stP);
  (void)dv_plat_path_join(&stP, stRoot.pcData,
                          "\xe5\x85\xb1\xe7\x94\xa8\xe7\xb4\xa0\xe6\x9d\x90/"
                          "A-roll\xe5\x8a\xa8\xe4\xbd\x9c\xe5\xba\x93");
  (void)dv_plat_mkdir_p(stP.pcData);
  (void)dv_sb_append(&stP, "/\xe5\x8a\xa8\xe4\xbd\x9c\xe7\xb4\xa2\xe5\xbc\x95.json");
  dv_plat_unlink(stP.pcData);
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S6");
  dv_jset_str(pstArgs, "ver", "v1");
  memset(&stSym, 0, sizeof(stSym));
  if (0 == dm_fs_symlink(NULL, &stSym, stOutFile.pcData, stP.pcData, 0, NULL))
  {
    DV_ASSERT(pstT, DV_ERR_FORBIDDEN == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
              "H2a action_index symlink escape -> FORBIDDEN");
    dv_json_free(pstOut);
  }
  dm_fs_req_cleanup(&stSym);
  dv_plat_unlink(stP.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"items\":[{\"id\":\"A1\",\"duration\":1.0}]}"),
            "write short action_index outside series root");
  {
    dv_sb_st stSeriesRoot;
    dv_sb_init(&stSeriesRoot);
    (void)dv_plat_path_join(&stSeriesRoot, stRoot.pcData, "series");
    dv_jset_str(pstArgs, "projects_root", stSeriesRoot.pcData);
    DV_ASSERT(pstT, DV_ERR_OK == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
              "H2b projects_root blocks auto-probe climbing above sandbox");
    dv_json_free(pstOut);
    dv_sb_free(&stSeriesRoot);
  }
  dv_json_free(pstArgs);
  dv_sb_free(&stRoot);
  dv_sb_free(&stProj);
  dv_sb_free(&stP);
  dv_sb_free(&stOutFile);
  return;
}

static void dv__test_w56_r2_utf8_and_types(dm_io dv__test_ctx_st *pstT)
{
  dv_sb_st stProj;
  dv_sb_st stP;
  dv_sb_st stLongZh;
  dv_json_st *pstArgs = NULL;
  dv_json_st *pstOut = NULL;
  dv_error_st stErr;
  size_t uI = 0u;

  dv_err_clear(&stErr);
  dv_sb_init(&stProj);
  dv_sb_init(&stP);
  dv_sb_init(&stLongZh);
  (void)dv_plat_path_join(&stProj, pstT->acTmpDir, "ep_w56_r2_t");
  for (uI = 0u; uI < 60u; uI++)
  {
    (void)dv_sb_append(&stLongZh, "\xe4\xb8\xad\xe6\x96\x87"); /* 360B 中文 */
  }

  /* L3: host_speed: null 必拦且写入 missing_decisions；M1: 超长中文 back/note 截断后 UTF-8 合法 */
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "{\"deliver\":\"final.mp4\",\"host_speed\":null}"),
            "write host_speed null dec");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/plan_v1.json", stProj.pcData);
  {
    dv_sb_st stPl;
    dv_sb_init(&stPl);
    (void)dv_sb_appendf(&stPl, "{\"host\":[{\"a\":[\"P01\"]}],\"bkw\":[[\"P01\",\"%s\"]]}",
                        stLongZh.pcData);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stPl.pcData), "write long bkw plan");
    dv_sb_free(&stPl);
  }
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/edl_v1.json", stProj.pcData);
  {
    dv_sb_st stEdl;
    dv_sb_init(&stEdl);
    (void)dv_sb_appendf(
        &stEdl,
        "{\"END\":6.0,\"fps\":30,\"segs\":[{\"kind\":\"broll\",\"p\":\"P01\",\"t0\":0.0,"
        "\"t1\":3.0,\"back\":\"%s\",\"note\":\"\xe6\x9a\x82\xe4\xbb\xa3%s\"}]}",
        stLongZh.pcData, stLongZh.pcData);
    DV_ASSERT(pstT, dv__write_text(stP.pcData, stEdl.pcData), "write long zh edl");
    dv_sb_free(&stEdl);
  }
  pstArgs = dv_json_new_obj();
  dv_jset_str(pstArgs, "project", stProj.pcData);
  dv_jset_str(pstArgs, "stage", "S6");
  dv_jset_str(pstArgs, "ver", "v1");
  DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
            "L3 host_speed null fails");
  DV_ASSERT(pstT, dv__all_checks_valid_utf8(pstOut), "M1 S6 long zh truncated to valid UTF-8");
  {
    dv_sb_st stSer;
    dv_sb_init(&stSer);
    (void)dv_json_serialize(dv_json_obj_get(pstOut, "missing_decisions"), &stSer);
    DV_ASSERT(pstT, (NULL != stSer.pcData) && (NULL != strstr(stSer.pcData, "host_speed")),
              "L3 host_speed null recorded in missing_decisions");
    dv_sb_free(&stSer);
  }
  dv_json_free(pstOut);

  /* M1 (bkw) + M2 (subcheck null / [] / 带全角空格与 NBSP 的“不通过”全部必拦) */
  dv__setup_s7_fixture(pstT, stProj.pcData, "final.mp4", DM_FALSE);
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json",
                      stProj.pcData);
  DV_ASSERT(pstT,
            dv__write_text(stP.pcData, "{\"deliver\":\"final.mp4\","
                                       "\"channel\":{\"lufs\":-14.0,\"true_peak_max\":-1.0}}"),
            "write S7 dec for M2");
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/drafts/\xe8\xaf\xbb\xe9\x9f\xb3/tts_lines.json", stProj.pcData);
  DV_ASSERT(pstT, dv__write_text(stP.pcData, "[{\"id\":\"P01\",\"script\":\"ok\"}]"),
            "write short tts");
  dv_jset_str(pstArgs, "stage", "S7");
  dv_jset_bool(pstArgs, "skip_media_probe", DM_TRUE);
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP, "%s/review/v1/subcheck_v1.json", stProj.pcData);
  {
    const char *pcSpFail = "{\"\xe7\xbb\x93\xe8\xae\xba\":\" \xe3\x80\x80\xe4\xb8\x8d\xe9\x80"
                           "\x9a\xe8\xbf\x87\xc2\xa0 \"}";
    const char *apcBadSub[3];
    apcBadSub[0] = "null";
    apcBadSub[1] = "[]";
    apcBadSub[2] = pcSpFail;
    for (uI = 0u; uI < 3u; uI++)
    {
      DV_ASSERT(pstT, dv__write_text(stP.pcData, apcBadSub[uI]), "write bad subcheck");
      DV_ASSERT(pstT, DV_ERR_GATE_FAIL == dv_mod_gate(pstArgs, "qa", &pstOut, &stErr),
                "M2 bad subcheck rejected");
      DV_ASSERT(pstT, dv__all_checks_valid_utf8(pstOut), "M1 S7 long bkw valid UTF-8");
      dv_json_free(pstOut);
    }
  }
  dv_json_free(pstArgs);
  dv_sb_free(&stProj);
  dv_sb_free(&stP);
  dv_sb_free(&stLongZh);
  return;
}

int main(void)
{
  dv__test_ctx_st stT;
  unsigned int uTag = 0u;
  size_t uLeakTags = 0u;
  int iRc = 0;

  memset(&stT, 0, sizeof(stT));
  dv_mem_init();
  {
    dv_sb_st stTmpBase;
    dv_sb_st stTmpDir;
    dv_sb_init(&stTmpBase);
    dv_sb_init(&stTmpDir);
    if ((DV_ERR_OK == dv_plat_tmpdir(&stTmpBase)) && (stTmpBase.uLen > 0u) &&
        (DV_ERR_OK == dv_plat_path_join(&stTmpDir, stTmpBase.pcData, "dao_video_m51_test")) &&
        (stTmpDir.uLen < sizeof(stT.acTmpDir)))
    {
      (void)snprintf(stT.acTmpDir, sizeof(stT.acTmpDir), "%s", stTmpDir.pcData);
    }
    else
    {
      (void)snprintf(stT.acTmpDir, sizeof(stT.acTmpDir), "/tmp/dao_video_m51_test");
    }
    dv_sb_free(&stTmpDir);
    dv_sb_free(&stTmpBase);
  }
  dv_plat_rm_rf(stT.acTmpDir);

  dv__test_edl_sha_and_wav(&stT);
  dv__test_aroll_and_blacklist(&stT);
  dv__test_sub_diff(&stT);
  dv__test_handoff_and_ledger(&stT);
  dv__test_ledger_and_pack(&stT);
  dv__test_gate_matrix(&stT);
  dv__test_gate_s4_s6_s8(&stT);
  dv__test_perf_60min(&stT);
  dv__test_r1_security_and_ub(&stT);
  dv__test_r1_s6_s7_semantics(&stT);
  dv__test_w56_s5_and_reports(&stT);
  dv__test_w56_s6_parity(&stT);
  dv__test_w56_s7_parity(&stT);
  dv__test_w56_r2_sandbox(&stT);
  dv__test_w56_r2_utf8_and_types(&stT);
  dv_plat_rm_rf(stT.acTmpDir);

  /* W5D-01 全槽 0 泄漏门禁：不仅查全局计数，还逐槽遍历 0..DM_MEM_TAG_COUNT-1 */
  DV_ASSERT(&stT, 0u == dm_mem_tag_count(), "SLUB global live block count == 0");
  DV_ASSERT(&stT, 0u == dm_mem_bad_free_count(), "SLUB bad_free count == 0");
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
  DV_ASSERT(&stT, 0u == uLeakTags, "all 0..DM_MEM_TAG_COUNT-1 slots 0 live blocks/bytes");

  (void)printf("[SUMMARY] test_vid_rules: %zu/%zu assertions passed (failed=%zu)\n",
               stT.uTotal - stT.uFailed, stT.uTotal, stT.uFailed);
  iRc = (0u == stT.uFailed) ? 0 : 1;
  return iRc;
}
