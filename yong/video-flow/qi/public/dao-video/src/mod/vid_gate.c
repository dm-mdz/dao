/**
 ******************************************************************************
 * @file    vid_gate.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   S4-S8 阶段门禁总控：统一独立复查结论铁律（行级精准匹配防误杀模板）、
 *          流式 WAV 时长、--warn-only + --user-quote 审计留痕、标准 JSON/MD 报告。
 ******************************************************************************
 */

#include "vid_gate_priv.h"

#include <ctype.h>  /* isspace */
#include <math.h>   /* fabs */
#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / strncmp / strstr / strlen / memcpy */

#define DV__GATE_LIST_CAP 15u

static void dv__sb_join_item(dm_io dv_sb_st *pstSb, dm_io size_t *puCnt, dm_in const char *pcItem)
{
  if ((NULL == pstSb) || (NULL == puCnt) || (NULL == pcItem) || ('\0' == pcItem[0]))
  {
    return;
  }
  if (*puCnt < DV__GATE_LIST_CAP)
  {
    if (*puCnt > 0u)
    {
      (void)dv_sb_append(pstSb, ", ");
    }
    (void)dv_sb_append(pstSb, pcItem);
  }
  else if (*puCnt == DV__GATE_LIST_CAP)
  {
    (void)dv_sb_append(pstSb, "...");
  }
  (*puCnt)++;
  return;
}

static bool_t dv__json_truthy(dm_in const dv_json_st *pstNode)
{
  if (NULL == pstNode)
  {
    return DM_FALSE;
  }
  switch (pstNode->eType)
  {
  case DV_JSON_BOOL:
    return pstNode->u.bVal;
  case DV_JSON_INT:
    return (0 != pstNode->u.stNum.i64Val) ? DM_TRUE : DM_FALSE;
  case DV_JSON_FLOAT:
    return (0.0 != pstNode->u.stNum.dVal) ? DM_TRUE : DM_FALSE;
  case DV_JSON_STR:
    return (dv_utf8_trimmed_char_count(pstNode->u.pcStr) > 0u) ? DM_TRUE : DM_FALSE;
  default:
    return DM_FALSE;
  }
}

void dv_gate_row_ex(dm_io dv_gate_ctx_st *pstG, dm_in const dv_gate_row_st *pstRow)
{
  dv_json_st *pstObj = dv_json_new_obj();
  const char *pcItem = (NULL != pstRow->pcItem) ? pstRow->pcItem : "";
  const char *pcExpect = (NULL != pstRow->pcExpect) ? pstRow->pcExpect : "";
  const char *pcActual = (NULL != pstRow->pcActual) ? pstRow->pcActual : "";
  const char *pcVerdict = (NULL != pstRow->pcVerdict) ? pstRow->pcVerdict : "";
  const char *pcNote = (NULL != pstRow->pcNote) ? pstRow->pcNote : "";

  dv_jset_str(pstObj, "item", pcItem);
  dv_jset_str(pstObj, "expect", pcExpect);
  dv_jset_str(pstObj, "actual", pcActual);
  dv_jset_str(pstObj, "verdict", pcVerdict);
  dv_jset_str(pstObj, "note", pcNote);
  (void)dv_json_arr_push(pstG->pstChecks, pstObj);
  if (0 == strcmp(pcVerdict, DV__VERDICT_FAIL))
  {
    dv_json_st *pstF = dv_json_new_obj();
    dv_jset_str(pstF, "code", "GATE_CHECK_FAILED");
    dv_jset_str(pstF, "level", "error");
    dv_jset_str(pstF, "item", pcItem);
    dv_jset_str(pstF, "actual", pcActual);
    (void)dv_json_arr_push(pstG->pstFindings, pstF);
    pstG->uFails++;
  }
  else if (0 == strcmp(pcVerdict, DV__VERDICT_JUDGE))
  {
    pstG->uJudges++;
  }
  else if (0 == strcmp(pcVerdict, DV__VERDICT_PASS))
  {
    pstG->uPasses++;
  }
  else if (0 == strcmp(pcVerdict, DV__VERDICT_INFO))
  {
    pstG->uInfos++;
  }
  return;
}

void dv_gate_row(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcItem, dm_in const char *pcExpect,
                 dm_in const char *pcActual, dm_in const char *pcVerdict)
{
  dv_gate_row_st stRow;

  stRow.pcItem = pcItem;
  stRow.pcExpect = pcExpect;
  stRow.pcActual = pcActual;
  stRow.pcVerdict = pcVerdict;
  stRow.pcNote = "";
  dv_gate_row_ex(pstG, &stRow);
  return;
}

void dv_gate_set_last_note(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcNote)
{
  size_t uLen = 0u;
  dv_json_st *pstLast = NULL;

  if ((NULL == pstG) || (NULL == pstG->pstChecks) || (0u == pstG->pstChecks->u.stArr.uLen))
  {
    return;
  }
  uLen = pstG->pstChecks->u.stArr.uLen;
  pstLast = pstG->pstChecks->u.stArr.ppstItems[uLen - 1u];
  dv_jset_str(pstLast, "note", (NULL != pcNote) ? pcNote : "");
  return;
}

void dv_gate_merge_findings(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstArr)
{
  size_t uI = 0u;

  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType))
  {
    return;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    (void)dv_json_arr_push(pstG->pstFindings, dv_json_clone(pstArr->u.stArr.ppstItems[uI]));
  }
  return;
}

void dv_gate_add_output(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcPath,
                        dm_in const char *pcSha64)
{
  dv_json_st *pstO = dv_json_new_obj();
  char acSha12[13];

  memcpy(acSha12, pcSha64, 12u);
  acSha12[12] = '\0';
  dv_jset_str(pstO, "path", pcPath);
  dv_jset_str(pstO, "sha256", pcSha64);
  dv_jset_str(pstO, "sha12", acSha12);
  (void)dv_json_arr_push(pstG->pstOutputs, pstO);
  return;
}

bool_t dv_gate_has_dotdot(dm_in const char *pcPath)
{
  const char *pcP = pcPath;

  while ((NULL != pcP) && ('\0' != *pcP))
  {
    const char *pcStart = pcP;
    size_t uSeg = 0u;
    while (('\0' != *pcP) && ('/' != *pcP) && ('\\' != *pcP))
    {
      pcP++;
    }
    uSeg = (size_t)(pcP - pcStart);
    if ((2u == uSeg) && ('.' == pcStart[0]) && ('.' == pcStart[1]))
    {
      return DM_TRUE;
    }
    if ('\0' != *pcP)
    {
      pcP++;
    }
  }
  return DM_FALSE;
}

void dv_gate_utf8_trim_tail(dm_io char *pcBuf)
{
  size_t uLen = 0u;
  size_t uPos = 0u;

  if ((NULL == pcBuf) || ('\0' == pcBuf[0]))
  {
    return;
  }
  uLen = strlen(pcBuf);
  while (uPos < uLen)
  {
    unsigned char uc = (unsigned char)pcBuf[uPos];
    size_t uNeed = 1u;
    if (uc < 0x80u)
    {
      uNeed = 1u;
    }
    else if ((uc & 0xE0u) == 0xC0u)
    {
      uNeed = 2u;
    }
    else if ((uc & 0xF0u) == 0xE0u)
    {
      uNeed = 3u;
    }
    else if ((uc & 0xF8u) == 0xF0u)
    {
      uNeed = 4u;
    }
    else
    {
      break;
    }
    if ((uPos + uNeed) > uLen)
    {
      break;
    }
    if (((uNeed >= 2u) && (0x80u != ((unsigned char)pcBuf[uPos + 1u] & 0xC0u))) ||
        ((uNeed >= 3u) && (0x80u != ((unsigned char)pcBuf[uPos + 2u] & 0xC0u))) ||
        ((uNeed >= 4u) && (0x80u != ((unsigned char)pcBuf[uPos + 3u] & 0xC0u))))
    {
      break;
    }
    uPos += uNeed;
  }
  pcBuf[uPos] = '\0';
  return;
}

bool_t dv_gate_resolve_deliver(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcDeliver,
                               dm_out dv_sb_st *pstPathOut)
{
  dv_sb_st stDir;
  dv_sb_st stDirCanon;
  dv_sb_st stTgtCanon;
  bool_t bOk = DM_FALSE;

  dv_sb_clear(pstPathOut);
  if ((NULL == pcDeliver) || ('\0' == pcDeliver[0]))
  {
    return DM_FALSE;
  }
  if ((DM_TRUE == dv_gate_has_dotdot(pcDeliver)) || (DM_TRUE == dv_plat_path_is_abs(pcDeliver)))
  {
    pstG->bForbidden = DM_TRUE;
    dv_gate_row(pstG, "deliver path sandbox", "inside <project>/deliver", "path escape rejected",
                DV__VERDICT_FAIL);
    return DM_FALSE;
  }
  dv_sb_init(&stDir);
  dv_sb_init(&stDirCanon);
  dv_sb_init(&stTgtCanon);
  (void)dv_plat_path_join(&stDir, pstG->pcProj, "deliver");
  (void)dv_plat_path_join(pstPathOut, stDir.pcData, pcDeliver);
  if (DM_TRUE == dv_plat_path_exists(pstPathOut->pcData))
  {
    if ((DV_ERR_OK == dv_plat_realpath(stDir.pcData, &stDirCanon)) &&
        (DV_ERR_OK == dv_plat_realpath(pstPathOut->pcData, &stTgtCanon)) &&
        (DM_TRUE == dv_plat_path_inside_dir(stDirCanon.pcData, stTgtCanon.pcData)))
    {
      bOk = DM_TRUE;
    }
    else
    {
      pstG->bForbidden = DM_TRUE;
      dv_sb_clear(pstPathOut);
      dv_gate_row(pstG, "deliver path sandbox", "inside <project>/deliver",
                  "symlink escape rejected", DV__VERDICT_FAIL);
    }
  }
  else
  {
    bOk = DM_TRUE;
  }
  dv_sb_free(&stDir);
  dv_sb_free(&stDirCanon);
  dv_sb_free(&stTgtCanon);
  return bOk;
}

/* ==========================================================================
 * 1. 独立复查结论铁律（精准结论行/字段匹配，绝不误杀模板说明如“结论（通过 / 不通过）”）
 * ========================================================================== */

bool_t dv_gate_md_check_verdict_lines(dm_in const char *pcText, dm_out bool_t *pbFoundPass,
                                      dm_out bool_t *pbFoundFail)
{
  static const char *const pcKey = "\xe7\xbb\x93\xe8\xae\xba"; /* 结论 */
  const char *pcCur = pcText;

  *pbFoundPass = DM_FALSE;
  *pbFoundFail = DM_FALSE;
  while ((NULL != pcCur) && ('\0' != *pcCur))
  {
    const char *pcNl = strchr(pcCur, '\n');
    const char *pcEnd = (NULL != pcNl) ? pcNl : (pcCur + strlen(pcCur));
    const char *pcHit = pcCur;

    while (NULL != (pcHit = strstr(pcHit, pcKey)))
    {
      const char *pcAfter = NULL;
      if (pcHit >= pcEnd)
      {
        break;
      }
      pcAfter = pcHit + strlen(pcKey);
      while ((pcAfter < pcEnd) && ((' ' == *pcAfter) || ('\t' == *pcAfter) || ('*' == *pcAfter)))
      {
        pcAfter++;
      }
      if ((pcAfter < pcEnd) && ((':' == *pcAfter) || (0 == strncmp(pcAfter, "\xef\xbc\x9a", 3u))))
      {
        pcAfter += (':' == *pcAfter) ? 1 : 3;
        while ((pcAfter < pcEnd) &&
               ((' ' == *pcAfter) || ('\t' == *pcAfter) || ('*' == *pcAfter) || ('`' == *pcAfter)))
        {
          pcAfter++;
        }
        if (((size_t)(pcEnd - pcAfter) >= strlen(DV__VERDICT_FAIL)) &&
            (0 == strncmp(pcAfter, DV__VERDICT_FAIL, strlen(DV__VERDICT_FAIL))))
        {
          *pbFoundFail = DM_TRUE;
        }
        else if (((size_t)(pcEnd - pcAfter) >= strlen(DV__VERDICT_PASS)) &&
                 (0 == strncmp(pcAfter, DV__VERDICT_PASS, strlen(DV__VERDICT_PASS))))
        {
          *pbFoundPass = DM_TRUE;
        }
      }
      pcHit += strlen(pcKey);
    }
    pcCur = (NULL != pcNl) ? (pcNl + 1) : pcEnd;
  }
  return ((DM_TRUE == *pbFoundPass) && (DM_FALSE == *pbFoundFail)) ? DM_TRUE : DM_FALSE;
}

void dv_gate_judge_md_file(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcItem,
                           dm_in const char *pcPath, dm_in const char *pcFp1,
                           dm_in const char *pcFp2)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dv_error_st stErr;
  bool_t bHasFp = DM_FALSE;
  bool_t bPass = DM_FALSE;
  bool_t bFail = DM_FALSE;

  dv_err_clear(&stErr);
  if (DV_ERR_OK != dv_plat_read_file(pcPath, DV_MAX_SMALL_BYTES, &pcRaw, &uLen, &stErr))
  {
    dv_gate_row(pstG, pcItem, pcPath, "missing", DV__VERDICT_FAIL);
    return;
  }
  if (((NULL == pcFp1) || ('\0' == pcFp1[0])) && ((NULL == pcFp2) || ('\0' == pcFp2[0])))
  {
    bHasFp = DM_TRUE;
  }
  else
  {
    if ((NULL != pcFp1) && ('\0' != pcFp1[0]) && (NULL != strstr(pcRaw, pcFp1)))
    {
      bHasFp = DM_TRUE;
    }
    if ((NULL != pcFp2) && ('\0' != pcFp2[0]) && (NULL != strstr(pcRaw, pcFp2)))
    {
      bHasFp = DM_TRUE;
    }
  }
  if (DM_FALSE == bHasFp)
  {
    dv_plat_free_file_buf(pcRaw);
    dv_gate_row(pstG, pcItem, (NULL != pcFp1) ? pcFp1 : "", "fingerprint mismatch or missing",
                DV__VERDICT_FAIL);
    return;
  }
  (void)dv_gate_md_check_verdict_lines(pcRaw, &bPass, &bFail);
  dv_plat_free_file_buf(pcRaw);
  if (DM_TRUE == bFail)
  {
    dv_gate_row(pstG, pcItem, DV__VERDICT_PASS, DV__VERDICT_FAIL, DV__VERDICT_FAIL);
    dv_gate_set_last_note(pstG, "fix review findings and re-verify");
  }
  else if (DM_FALSE == bPass)
  {
    dv_gate_row(pstG, pcItem, DV__VERDICT_PASS, "missing explicit pass conclusion",
                DV__VERDICT_FAIL);
  }
  else
  {
    dv_gate_row(pstG, pcItem, DV__VERDICT_PASS, dv_plat_path_basename(pcPath), DV__VERDICT_PASS);
  }
  return;
}

void dv_gate_judge_json_file(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcItem,
                             dm_in const char *pcPath, dm_in const char *pcSha12)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dv_json_st *pstDoc = NULL;
  const char *pcVer = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  if (DV_ERR_OK != dv_plat_read_file(pcPath, DV_MAX_SMALL_BYTES, &pcRaw, &uLen, &stErr))
  {
    dv_gate_row(pstG, pcItem, pcPath, "missing", DV__VERDICT_FAIL);
    return;
  }
  if (DV_ERR_OK != dv_json_parse(pcRaw, &pstDoc, &stErr))
  {
    dv_plat_free_file_buf(pcRaw);
    dv_gate_row(pstG, pcItem, "valid json", "parse error", DV__VERDICT_FAIL);
    return;
  }
  if ((NULL != pcSha12) && ('\0' != pcSha12[0]) && (NULL == strstr(pcRaw, pcSha12)))
  {
    dv_json_free(pstDoc);
    dv_plat_free_file_buf(pcRaw);
    dv_gate_row(pstG, pcItem, pcSha12, "report sha12 not bound", DV__VERDICT_FAIL);
    return;
  }
  pcVer = dv_jget_str(pstDoc, "\xe7\xbb\x93\xe8\xae\xba");
  if ((NULL == pcVer) || (0 != strcmp(pcVer, DV__VERDICT_PASS)))
  {
    dv_gate_row(pstG, pcItem, DV__VERDICT_PASS, (NULL != pcVer) ? pcVer : "missing",
                DV__VERDICT_FAIL);
  }
  else
  {
    dv_gate_row(pstG, pcItem, DV__VERDICT_PASS, dv_plat_path_basename(pcPath), DV__VERDICT_PASS);
  }
  dv_json_free(pstDoc);
  dv_plat_free_file_buf(pcRaw);
  return;
}

/* ==========================================================================
 * 2. S4 / S5 / S8 阶段检查实现（S6/S7 在 vid_gate_s67.c）
 * ========================================================================== */

static void dv__gate_s4(dm_io dv_gate_ctx_st *pstG)
{
  const char *pcScript = dv_jget_str(pstG->pstArgs, "script");
  const char *pcTts = dv_jget_str(pstG->pstArgs, "tts_lines");
  const char *pcHandoff = dv_jget_str(pstG->pstArgs, "handoff");
  dv_sb_st stP;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  dv_sb_init(&stP);
  if ((NULL != pcScript) && (NULL != pcTts))
  {
    dv_sb_st stS;
    dv_sb_st stT;
    size_t uBefore = pstG->pstFindings->u.stArr.uLen;
    dv_sb_init(&stS);
    dv_sb_init(&stT);
    if ((DV_ERR_OK == dv_sub_load_script_text(pcScript, &stS, &stErr)) &&
        (DV_ERR_OK == dv_sub_load_tts_text(pcTts, &stT, &stErr)))
    {
      (void)dv_sub_diff_texts(stS.pcData, stT.pcData, "S4_script_vs_tts", pstG->pstFindings);
      dv_gate_row(pstG, "S4 script vs tts_lines", "0 mismatch",
                  (pstG->pstFindings->u.stArr.uLen == uBefore) ? "exact match" : "mismatch",
                  (pstG->pstFindings->u.stArr.uLen == uBefore) ? DV__VERDICT_PASS
                                                               : DV__VERDICT_FAIL);
    }
    else
    {
      dv_gate_row(pstG, "S4 script vs tts_lines", "readable files", stErr.acMessage,
                  DV__VERDICT_FAIL);
    }
    dv_sb_free(&stS);
    dv_sb_free(&stT);
  }
  if (NULL != pcHandoff)
  {
    dv_json_st *pstHArgs = dv_json_new_obj();
    dv_json_st *pstHOut = NULL;
    dv_err_code_et eRc = DV_ERR_OK;
    dv_jset_str(pstHArgs, "handoff", pcHandoff);
    if (NULL != dv_jget_str(pstG->pstArgs, "base_dir"))
    {
      dv_jset_str(pstHArgs, "base_dir", dv_jget_str(pstG->pstArgs, "base_dir"));
    }
    eRc = dv_mod_handoff(pstHArgs, &pstHOut, &stErr);
    if (NULL != pstHOut)
    {
      dv_gate_merge_findings(pstG, dv_json_obj_get(pstHOut, "findings"));
      dv_json_free(pstHOut);
    }
    dv_json_free(pstHArgs);
    dv_gate_row(pstG, "S4 handoff lint", "0 violations", (DV_ERR_OK == eRc) ? "ok" : "failed",
                (DV_ERR_OK == eRc) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }
  (void)dv_plat_path_join(&stP, pstG->pcProj, "production/spend-ledger.json");
  if (DM_TRUE == dv_plat_path_is_file(stP.pcData))
  {
    dv_json_st *pstLOut = NULL;
    dv_err_code_et eRc = dv_ledger_check_file(stP.pcData, &pstLOut, &stErr);
    if (NULL != pstLOut)
    {
      dv_gate_merge_findings(pstG, dv_json_obj_get(pstLOut, "findings"));
      dv_json_free(pstLOut);
    }
    dv_gate_row(pstG, "S4 spend-ledger", "pass", (DV_ERR_OK == eRc) ? "ok" : "blocked",
                (DV_ERR_OK == eRc) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }
  dv_sb_free(&stP);
  return;
}

static bool_t dv__s5_arr_has_str(dm_in const dv_json_st *pstArr, dm_in const char *pcVal)
{
  size_t uI = 0u;

  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType) || (NULL == pcVal))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
    if ((NULL != pstIt) && (DV_JSON_STR == pstIt->eType) && (0 == strcmp(pstIt->u.pcStr, pcVal)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dv__s5_check_keep_all_gaps(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstIds,
                                       dm_in const dv_json_st *pstCfg)
{
  const dv_json_st *pstKeep = dv_json_obj_get(pstCfg, "keep_gap");
  dv_sb_st stLack;
  size_t uLack = 0u;
  size_t uI = 0u;

  dv_sb_init(&stLack);
  for (uI = 0u; uI < pstIds->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstId = pstIds->u.stArr.ppstItems[uI];
    if ((NULL == pstId) || (DV_JSON_STR != pstId->eType))
    {
      continue;
    }
    if (DM_FALSE == dv__s5_arr_has_str(pstKeep, pstId->u.pcStr))
    {
      dv__sb_join_item(&stLack, &uLack, pstId->u.pcStr);
    }
  }
  dv_gate_row(pstG, "S5 narr keep_all_gaps", "keep_gap covers all ids",
              (0u == uLack) ? "all covered" : stLack.pcData,
              (0u == uLack) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  dv_sb_free(&stLack);
  return;
}

static bool_t dv__s5_resolve_hook_cfg(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcCfgName,
                                      dm_out dv_sb_st *pstCanonOut)
{
  dv_sb_st stRevDir;
  dv_sb_st stHookP;
  dv_sb_st stProjCanon;
  dv_sb_st stRevCanon;
  bool_t bOk = DM_FALSE;

  dv_sb_clear(pstCanonOut);
  if ((NULL == pcCfgName) || ('\0' == pcCfgName[0]))
  {
    dv_gate_row(pstG, "S5 narr hook tempo", "valid hook.cfg filename", "missing hook.cfg",
                DV__VERDICT_FAIL);
    return DM_FALSE;
  }
  if ((DM_TRUE == dv_gate_has_dotdot(pcCfgName)) || (DM_TRUE == dv_plat_path_is_abs(pcCfgName)) ||
      (NULL != strchr(pcCfgName, '/')) || (NULL != strchr(pcCfgName, '\\')) ||
      (NULL != strchr(pcCfgName, ':')))
  {
    pstG->bForbidden = DM_TRUE;
    dv_gate_row(pstG, "S5 narr hook tempo", "filename inside <project>/review/v1",
                "path escape rejected", DV__VERDICT_FAIL);
    return DM_FALSE;
  }
  dv_sb_init(&stRevDir);
  dv_sb_init(&stHookP);
  dv_sb_init(&stProjCanon);
  dv_sb_init(&stRevCanon);
  (void)dv_plat_path_join(&stRevDir, pstG->pcProj, "review/v1");
  (void)dv_plat_path_join(&stHookP, stRevDir.pcData, pcCfgName);
  if (DM_FALSE == dv_plat_path_exists(stHookP.pcData))
  {
    dv_gate_row(pstG, "S5 narr hook tempo", pcCfgName, "missing hook cfg", DV__VERDICT_FAIL);
  }
  else if ((DV_ERR_OK == dv_plat_realpath(pstG->pcProj, &stProjCanon)) &&
           (DV_ERR_OK == dv_plat_realpath(stRevDir.pcData, &stRevCanon)) &&
           (DV_ERR_OK == dv_plat_realpath(stHookP.pcData, pstCanonOut)) &&
           (DM_TRUE == dv_plat_path_inside_dir(stProjCanon.pcData, stRevCanon.pcData)) &&
           (DM_TRUE == dv_plat_path_inside_dir(stRevCanon.pcData, pstCanonOut->pcData)))
  {
    bOk = DM_TRUE;
  }
  else
  {
    pstG->bForbidden = DM_TRUE;
    dv_sb_clear(pstCanonOut);
    dv_gate_row(pstG, "S5 narr hook tempo", "inside <project>/review/v1", "symlink escape rejected",
                DV__VERDICT_FAIL);
  }
  dv_sb_free(&stRevDir);
  dv_sb_free(&stHookP);
  dv_sb_free(&stProjCanon);
  dv_sb_free(&stRevCanon);
  return bOk;
}

static void dv__s5_check_hook(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstHook)
{
  const char *pcCfgName = NULL;
  const char *pcTo = NULL;
  const dv_json_st *pstParas = NULL;
  const dv_json_st *pstHT = NULL;
  dv_json_st *pstHDoc = NULL;
  dv_sb_st stHookCanon;
  dv_sb_st stBad;
  dv_error_st stErr;
  size_t uBad = 0u;
  size_t uI = 0u;

  if ((NULL == pstHook) || (DV_JSON_NULL == pstHook->eType))
  {
    return;
  }
  if (DV_JSON_OBJ != pstHook->eType)
  {
    dv_gate_row(pstG, "S5 narr hook tempo", "valid hook object", "invalid hook decision",
                DV__VERDICT_FAIL);
    return;
  }
  pcCfgName = dv_jget_str(pstHook, "cfg");
  pcTo = dv_jget_str(pstHook, "\xe5\x88\xb0");
  pstParas = dv_json_obj_get(pstHook, "paras");
  dv_err_clear(&stErr);
  dv_sb_init(&stHookCanon);
  if (DM_FALSE == dv__s5_resolve_hook_cfg(pstG, pcCfgName, &stHookCanon))
  {
    dv_sb_free(&stHookCanon);
    return;
  }
  if (DV_ERR_OK != dv_json_parse_file(stHookCanon.pcData, DV_MAX_SMALL_BYTES, &pstHDoc, &stErr))
  {
    dv_gate_row(pstG, "S5 narr hook tempo", pcCfgName, "invalid hook cfg json", DV__VERDICT_FAIL);
    dv_sb_free(&stHookCanon);
    return;
  }
  dv_sb_free(&stHookCanon);
  if ((NULL == pstParas) || (DV_JSON_OBJ != pstParas->eType))
  {
    dv_gate_row(pstG, "S5 narr hook tempo", "hook.paras object", "missing hook.paras",
                DV__VERDICT_FAIL);
    dv_json_free(pstHDoc);
    return;
  }
  pstHT = dv_json_obj_get(pstHDoc, "tempo");
  dv_sb_init(&stBad);
  for (uI = 0u; uI < pstParas->u.stObj.uLen; uI++)
  {
    const char *pcK = pstParas->u.stObj.pstItems[uI].pcKey;
    const dv_json_st *pstV = pstParas->u.stObj.pstItems[uI].pstVal;
    double dExp = 0.0;
    double dAct = 0.0;
    bool_t bExpNum =
        (NULL != pstV) && ((DV_JSON_INT == pstV->eType) || (DV_JSON_FLOAT == pstV->eType));
    bool_t bGotAct = dv_jget_num(pstHT, pcK, &dAct);
    if (DM_TRUE == bExpNum)
    {
      dExp = pstV->u.stNum.dVal;
    }
    if ((DM_FALSE == bExpNum) || (DM_FALSE == bGotAct) || (fabs(dAct - dExp) > 1e-6))
    {
      char acBuf[80];
      if (DM_TRUE == bGotAct)
      {
        (void)snprintf(acBuf, sizeof(acBuf), "%s=%.3g(expect %.3g)", pcK, dAct, dExp);
      }
      else
      {
        (void)snprintf(acBuf, sizeof(acBuf), "%s=missing(expect %.3g)", pcK, dExp);
      }
      dv_gate_utf8_trim_tail(acBuf);
      dv__sb_join_item(&stBad, &uBad, acBuf);
    }
  }
  dv_gate_row(pstG, "S5 narr hook tempo", pcCfgName, (0u == uBad) ? "all match" : stBad.pcData,
              (0u == uBad) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  if ((NULL != pcTo) && ('\0' != pcTo[0]))
  {
    dv_gate_set_last_note(pstG, pcTo);
  }
  dv_sb_free(&stBad);
  dv_json_free(pstHDoc);
  return;
}

static void dv__gate_s5_narr_cfg(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstCfg)
{
  const dv_json_st *pstIds = dv_json_obj_get(pstCfg, "ids");
  const dv_json_st *pstTempo = dv_json_obj_get(pstCfg, "tempo");
  const dv_json_st *pstNarr = (NULL != pstG->pstDec) ? dv_json_obj_get(pstG->pstDec, "narr") : NULL;
  const dv_json_st *pstWant = ((NULL != pstNarr) && (DV_JSON_OBJ == pstNarr->eType))
                                  ? dv_json_obj_get(pstNarr, "tempo")
                                  : NULL;
  dv_sb_st stMiss;
  dv_sb_st stBad;
  size_t uMiss = 0u;
  size_t uBad = 0u;
  size_t uI = 0u;

  if ((NULL == pstIds) || (DV_JSON_ARR != pstIds->eType))
  {
    dv_gate_row(pstG, "S5 narr_cfg ids", "non-empty array", "missing", DV__VERDICT_FAIL);
    return;
  }
  dv_sb_init(&stMiss);
  dv_sb_init(&stBad);
  for (uI = 0u; uI < pstIds->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstId = pstIds->u.stArr.ppstItems[uI];
    double dActual = 0.0;
    double dExpect = 0.0;
    if ((NULL == pstId) || (DV_JSON_STR != pstId->eType))
    {
      continue;
    }
    if (DM_FALSE == dv_jget_num(pstTempo, pstId->u.pcStr, &dActual))
    {
      dv__sb_join_item(&stMiss, &uMiss, pstId->u.pcStr);
      continue;
    }
    if (NULL != pstWant)
    {
      bool_t bGot = dv_jget_num(pstWant, pstId->u.pcStr, &dExpect);
      if (DM_FALSE == bGot)
      {
        bGot = dv_jget_num(pstWant, "*", &dExpect);
      }
      if ((DM_TRUE == bGot) && (fabs(dActual - dExpect) > 1e-6))
      {
        char acBuf[80];
        (void)snprintf(acBuf, sizeof(acBuf), "%s=%.3g(expect %.3g)", pstId->u.pcStr, dActual,
                       dExpect);
        dv_gate_utf8_trim_tail(acBuf);
        dv__sb_join_item(&stBad, &uBad, acBuf);
      }
    }
  }
  dv_gate_row(pstG, "S5 narr tempo explicit", "0 missing",
              (0u == uMiss) ? "all set" : stMiss.pcData,
              (0u == uMiss) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  if (NULL != pstWant)
  {
    const char *pcSrc = dv_jget_str(pstNarr, "\xe6\x9d\xa5\xe6\xba\x90");
    dv_gate_row(pstG, "S5 narr tempo matches decision", "0 mismatch",
                (0u == uBad) ? "all match" : stBad.pcData,
                (0u == uBad) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
    if ((NULL != pcSrc) && ('\0' != pcSrc[0]))
    {
      dv_gate_set_last_note(pstG, pcSrc);
    }
  }
  if ((NULL != pstNarr) && (DV_JSON_OBJ == pstNarr->eType) &&
      (DM_TRUE == dv__json_truthy(dv_json_obj_get(pstNarr, "keep_all_gaps"))))
  {
    dv__s5_check_keep_all_gaps(pstG, pstIds, pstCfg);
  }
  if ((NULL != pstNarr) && (DV_JSON_OBJ == pstNarr->eType))
  {
    dv__s5_check_hook(pstG, dv_json_obj_get(pstNarr, "hook"));
  }
  dv_sb_free(&stMiss);
  dv_sb_free(&stBad);
  return;
}

static void dv__s5_check_words_and_events(dm_io dv_gate_ctx_st *pstG,
                                          dm_in const dv_json_st *pstCfg)
{
  dv_sb_st stP1;
  dv_json_st *pstWords = NULL;
  dv_json_st *pstEv = NULL;
  dv_error_st stErr;

  dv_err_clear(&stErr);
  dv_sb_init(&stP1);
  (void)dv_sb_appendf(&stP1, "%s/review/v1/words_%s.json", pstG->pcProj, pstG->pcVer);
  if (DV_ERR_OK == dv_json_parse_file(stP1.pcData, DV_MAX_SUB_BYTES, &pstWords, &stErr))
  {
    const dv_json_st *pstIds = dv_json_obj_get(pstCfg, "ids");
    dv_sb_st stEmpty;
    size_t uEmpty = 0u;
    size_t uI = 0u;
    dv_sb_init(&stEmpty);
    for (uI = 0u; (NULL != pstIds) && (DV_JSON_ARR == pstIds->eType) && (uI < pstIds->u.stArr.uLen);
         uI++)
    {
      const dv_json_st *pstId = pstIds->u.stArr.ppstItems[uI];
      const dv_json_st *pstW = ((NULL != pstId) && (DV_JSON_STR == pstId->eType))
                                   ? dv_json_obj_get(pstWords, pstId->u.pcStr)
                                   : NULL;
      if ((NULL == pstW) || ((DV_JSON_ARR == pstW->eType) && (0u == pstW->u.stArr.uLen)))
      {
        dv__sb_join_item(&stEmpty, &uEmpty,
                         ((NULL != pstId) && (DV_JSON_STR == pstId->eType)) ? pstId->u.pcStr : "?");
      }
    }
    dv_gate_row(pstG, "S5 words coverage", "all segments covered",
                (0u == uEmpty) ? "ok" : stEmpty.pcData,
                (0u == uEmpty) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
    dv_sb_free(&stEmpty);
    dv_json_free(pstWords);
  }
  else
  {
    dv_gate_row(pstG, "S5 words coverage", stP1.pcData, "missing", DV__VERDICT_FAIL);
  }

  dv_sb_clear(&stP1);
  (void)dv_plat_path_join(&stP1, pstG->pcProj, "fx/G_v1/ae/events.json");
  if (DV_ERR_OK == dv_json_parse_file(stP1.pcData, DV_MAX_SMALL_BYTES, &pstEv, &stErr))
  {
    dv_sb_st stBadEv;
    size_t uBad = 0u;
    size_t uI = 0u;
    dv_sb_init(&stBadEv);
    for (uI = 0u; (DV_JSON_OBJ == pstEv->eType) && (uI < pstEv->u.stObj.uLen); uI++)
    {
      const dv_json_st *pstSpan = dv_json_obj_get(pstEv->u.stObj.pstItems[uI].pstVal, "span");
      const dv_json_st *pstS0 =
          ((NULL != pstSpan) && (DV_JSON_ARR == pstSpan->eType) && (pstSpan->u.stArr.uLen >= 2u))
              ? pstSpan->u.stArr.ppstItems[0]
              : NULL;
      const dv_json_st *pstS1 =
          ((NULL != pstSpan) && (DV_JSON_ARR == pstSpan->eType) && (pstSpan->u.stArr.uLen >= 2u))
              ? pstSpan->u.stArr.ppstItems[1]
              : NULL;
      bool_t bNum0 =
          (NULL != pstS0) && ((DV_JSON_INT == pstS0->eType) || (DV_JSON_FLOAT == pstS0->eType));
      bool_t bNum1 =
          (NULL != pstS1) && ((DV_JSON_INT == pstS1->eType) || (DV_JSON_FLOAT == pstS1->eType));
      if ((DM_FALSE == bNum0) || (DM_FALSE == bNum1) ||
          !(pstS1->u.stNum.dVal > pstS0->u.stNum.dVal))
      {
        dv__sb_join_item(&stBadEv, &uBad, pstEv->u.stObj.pstItems[uI].pcKey);
      }
    }
    dv_gate_row(pstG, "S5 events spans", "all span[1] > span[0]",
                (0u == uBad) ? "ok" : stBadEv.pcData,
                (0u == uBad) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
    dv_sb_free(&stBadEv);
    dv_json_free(pstEv);
  }
  dv_sb_free(&stP1);
  return;
}

static void dv__gate_s5(dm_io dv_gate_ctx_st *pstG)
{
  const dv_json_st *pstNarr = (NULL != pstG->pstDec) ? dv_json_obj_get(pstG->pstDec, "narr") : NULL;
  dv_sb_st stP1;
  dv_sb_st stP2;
  dv_json_st *pstCfg = NULL;
  dv_json_st *pstTim = NULL;
  dv_error_st stErr;
  double dWavDur = 0.0;
  double dEnd = 0.0;

  /* L2: 先核查 narr 决定（对齐 stage_gate.py:129），再查 narr_cfg_<ver>.json */
  if ((NULL == pstNarr) || (DV_JSON_OBJ != pstNarr->eType))
  {
    (void)dv_sv_push(&pstG->stMissingDec, "missing decision: narr");
  }
  dv_err_clear(&stErr);
  dv_sb_init(&stP1);
  dv_sb_init(&stP2);
  (void)dv_sb_appendf(&stP1, "%s/review/v1/narr_cfg_%s.json", pstG->pcProj, pstG->pcVer);
  if (DV_ERR_OK != dv_json_parse_file(stP1.pcData, DV_MAX_SMALL_BYTES, &pstCfg, &stErr))
  {
    dv_gate_row(pstG, "S5 narr_cfg", stP1.pcData, "missing", DV__VERDICT_FAIL);
    dv_sb_free(&stP1);
    dv_sb_free(&stP2);
    return;
  }
  dv__gate_s5_narr_cfg(pstG, pstCfg);

  /* 流式 WAV 头时长 vs narr_timing END (<= 0.05s) */
  dv_sb_clear(&stP1);
  (void)dv_sb_appendf(&stP1, "%s/review/v1/narration_%s.wav", pstG->pcProj, pstG->pcVer);
  (void)dv_sb_appendf(&stP2, "%s/review/v1/narr_timing_%s.json", pstG->pcProj, pstG->pcVer);
  if ((DV_ERR_OK == dv_plat_wav_seconds(stP1.pcData, &dWavDur, &stErr)) &&
      (DV_ERR_OK == dv_json_parse_file(stP2.pcData, DV_MAX_SMALL_BYTES, &pstTim, &stErr)) &&
      (DM_TRUE == dv_jget_num(pstTim, "END", &dEnd)))
  {
    char acAct[96];
    char acSha[65];
    char acNote[96];
    (void)snprintf(acAct, sizeof(acAct), "END=%.3fs wav=%.3fs", dEnd, dWavDur);
    dv_gate_row(pstG, "S5 wav duration vs timing END", "diff <= 0.05s", acAct,
                (fabs(dEnd - dWavDur) <= 0.05) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
    if (DV_ERR_OK == dv_plat_sha256_file_hex(stP1.pcData, acSha))
    {
      acSha[12] = '\0';
      (void)snprintf(acNote, sizeof(acNote), "%s %s", dv_plat_path_basename(stP1.pcData), acSha);
      dv_gate_utf8_trim_tail(acNote);
      dv_gate_set_last_note(pstG, acNote);
    }
  }
  else
  {
    dv_gate_row(pstG, "S5 wav duration vs timing END", "valid wav + timing", stErr.acMessage,
                DV__VERDICT_FAIL);
  }
  dv_json_free(pstTim);

  dv__s5_check_words_and_events(pstG, pstCfg);
  dv_json_free(pstCfg);

  if (NULL != dv_jget_str(pstG->pstArgs, "images_dir"))
  {
    size_t uBefore = pstG->pstFindings->u.stArr.uLen;
    (void)dv_sub_check_numeric_images(dv_jget_str(pstG->pstArgs, "images_dir"), NULL,
                                      pstG->pstFindings);
    dv_gate_row(pstG, "S5 resolve numeric image names", "0 hits",
                (pstG->pstFindings->u.stArr.uLen == uBefore) ? "ok" : "numeric image found",
                (pstG->pstFindings->u.stArr.uLen == uBefore) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }

  /* 读音疑点 JUDGE 提醒（不阻断 PASS，对齐 stage_gate.py:170） */
  dv_sb_clear(&stP1);
  (void)dv_plat_path_join(&stP1, pstG->pcProj,
                          "production/S5_\xe8\xaf\xbb\xe9\x9f\xb3\xe7\x96\x91\xe7\x82\xb9.md");
  if (DM_TRUE == dv_plat_path_is_file(stP1.pcData))
  {
    dv_gate_row(pstG, "S5 pronunciation doubts", "deliver doubts list to user",
                "S5_\xe8\xaf\xbb\xe9\x9f\xb3\xe7\x96\x91\xe7\x82\xb9.md", DV__VERDICT_JUDGE);
  }
  else
  {
    dv_gate_row(pstG, "S5 pronunciation doubts", "deliver doubts list to user", "-",
                DV__VERDICT_JUDGE);
  }
  dv_gate_set_last_note(pstG, "\xe7\x9c\x8b production/S5_\xe8\xaf\xbb\xe9\x9f\xb3\xe7\x96\x91"
                              "\xe7\x82\xb9.md \xe5\x92\x8c\xe7\x94\xa8\xe6\x88\xb7\xe5\x9b\x9e\xe5"
                              "\xa4\x8d");

  dv_sb_free(&stP1);
  dv_sb_free(&stP2);
  return;
}

static void dv__gate_s8(dm_io dv_gate_ctx_st *pstG)
{
  const char *pcDeliver = (NULL != pstG->pstDec) ? dv_jget_str(pstG->pstDec, "deliver") : NULL;
  const char *pcLedger = dv_jget_str(pstG->pstArgs, "ledger");
  const char *pcPack = dv_jget_str(pstG->pstArgs, "release_pack");
  dv_sb_st stP;
  dv_error_st stErr;
  char acSha64[65];
  char acSha12[13];

  dv_err_clear(&stErr);
  dv_sb_init(&stP);
  acSha64[0] = '\0';
  acSha12[0] = '\0';
  if ((NULL != pcDeliver) && (DM_TRUE == dv_gate_resolve_deliver(pstG, pcDeliver, &stP)))
  {
    if ((DM_TRUE == dv_plat_path_is_file(stP.pcData)) &&
        (DV_ERR_OK == dv_plat_sha256_file_hex(stP.pcData, acSha64)))
    {
      memcpy(acSha12, acSha64, 12u);
      acSha12[12] = '\0';
      dv_gate_add_output(pstG, stP.pcData, acSha64);
    }
  }
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/S8_CutBuddy\xe6\xa0\xb8"
                      "\xe5\xaf\xb9_%s.md",
                      pstG->pcProj, pstG->pcVer);
  dv_gate_judge_md_file(pstG, "S8 CutBuddy check", stP.pcData,
                        ('\0' != acSha12[0]) ? acSha12 : "MISSING_DELIVERABLE",
                        ('\0' != acSha64[0]) ? acSha64 : NULL);
  dv_sb_clear(&stP);
  (void)dv_sb_appendf(&stP,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe7\x8b\xac\xe7\xab\x8b"
                      "\xe5\xa4\x8d\xe6\x9f\xa5_S8_%s.md",
                      pstG->pcProj, pstG->pcVer);
  dv_gate_judge_md_file(pstG, "S8 independent review", stP.pcData,
                        ('\0' != acSha12[0]) ? acSha12 : "MISSING_DELIVERABLE",
                        ('\0' != acSha64[0]) ? acSha64 : NULL);

  dv_sb_clear(&stP);
  if (NULL != pcLedger)
  {
    (void)dv_sb_append(&stP, pcLedger);
  }
  else
  {
    (void)dv_plat_path_join(&stP, pstG->pcProj, "production/spend-ledger.json");
  }
  if (DM_TRUE == dv_plat_path_is_file(stP.pcData))
  {
    dv_json_st *pstLOut = NULL;
    dv_err_code_et eRc = dv_ledger_check_file(stP.pcData, &pstLOut, &stErr);
    if (NULL != pstLOut)
    {
      dv_gate_merge_findings(pstG, dv_json_obj_get(pstLOut, "findings"));
      dv_json_free(pstLOut);
    }
    dv_gate_row(pstG, "S8 spend-ledger", "pass", (DV_ERR_OK == eRc) ? "ok" : "blocked",
                (DV_ERR_OK == eRc) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }
  if (NULL != pcPack)
  {
    dv_json_st *pstPOut = NULL;
    dv_err_code_et eRc = dv_release_pack_check(pcPack, &pstPOut, &stErr);
    if (NULL != pstPOut)
    {
      dv_gate_merge_findings(pstG, dv_json_obj_get(pstPOut, "findings"));
      dv_json_free(pstPOut);
    }
    dv_gate_row(pstG, "S8 release pack 6-piece", "6 slots",
                (DV_ERR_OK == eRc) ? "ok" : "incomplete",
                (DV_ERR_OK == eRc) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }
  dv_sb_free(&stP);
  return;
}

static void dv__gate_check_board(dm_io dv_gate_ctx_st *pstG)
{
  const char *pcBoard = dv_jget_str(pstG->pstArgs, "board");
  const char *pcTag = dv_jget_str(pstG->pstArgs, "tag");
  dv_json_st *pstB = NULL;
  const dv_json_st *pstItems = NULL;
  dv_error_st stErr;
  size_t uI = 0u;

  if ((NULL == pcBoard) || ('\0' == pcBoard[0]))
  {
    return;
  }
  dv_err_clear(&stErr);
  if (DV_ERR_OK != dv_json_parse_file(pcBoard, DV_MAX_SMALL_BYTES, &pstB, &stErr))
  {
    dv_gate_row(pstG, "board", pcBoard, "cannot parse board json", DV__VERDICT_FAIL);
    return;
  }
  pstItems = dv_json_obj_get(pstB, "items");
  for (uI = 0u;
       (NULL != pstItems) && (DV_JSON_ARR == pstItems->eType) && (uI < pstItems->u.stArr.uLen);
       uI++)
  {
    const dv_json_st *pstIt = pstItems->u.stArr.ppstItems[uI];
    const char *pcSec = dv_jget_str(pstIt, "section");
    const char *pcStg = dv_jget_str(pstIt, "stage");
    const char *pcItem = dv_jget_str(pstIt, "item");
    const char *pcStatus = dv_jget_str(pstIt, "status");
    const char *pcEv = dv_jget_str(pstIt, "evidence");
    bool_t bStOk = DM_FALSE;
    bool_t bThree = DM_FALSE;

    if ((NULL == pcSec) || (0 != strcmp(pcSec, "exec")) || (NULL == pcStg) ||
        (0 != strcmp(pcStg, pstG->pcStage)))
    {
      continue;
    }
    if ((NULL != pcTag) && ('\0' != pcTag[0]) &&
        ((NULL == pcItem) || (NULL == strstr(pcItem, pcTag))))
    {
      continue;
    }
    bStOk =
        (NULL != pcStatus) && ((0 == strcmp(pcStatus, "\xe5\xbe\x85\xe9\xaa\x8c\xe6\x94\xb6")) ||
                               (0 == strcmp(pcStatus, "\xe5\xb7\xb2\xe9\xaa\x8c\xe6\x94\xb6")));
    bThree = (NULL != pcEv) && (NULL != strstr(pcEv, "\xe6\x9c\x9f\xe6\x9c\x9b")) &&
             (NULL != strstr(pcEv, "\xe5\xae\x9e\xe6\xb5\x8b")) &&
             ((NULL != strstr(pcEv, "\xe7\xbb\x93\xe8\xae\xba")) ||
              (NULL != strstr(pcEv, "\xe4\xb8\x80\xe8\x87\xb4")));
    dv_gate_row(pstG, (NULL != pcItem) ? pcItem : "board item", "status + 3-col evidence",
                (DM_TRUE == bStOk && DM_TRUE == bThree) ? "ok" : "incomplete",
                (DM_TRUE == bStOk && DM_TRUE == bThree) ? DV__VERDICT_PASS : DV__VERDICT_FAIL);
  }
  dv_json_free(pstB);
  return;
}

/* ==========================================================================
 * 3. 总控入口：--warn-only 强检 + 报告原子落盘（含缺本期决定与 6 列表） + 审计日志
 * ========================================================================== */

static void dv__md_append_cell(dm_io dv_sb_st *pstMd, dm_in const char *pcVal)
{
  const char *pcP = (NULL != pcVal) ? pcVal : "";

  while ('\0' != *pcP)
  {
    if ('|' == *pcP)
    {
      (void)dv_sb_append(pstMd, "\\|");
    }
    else if (('\r' == *pcP) || ('\n' == *pcP))
    {
      (void)dv_sb_append_ch(pstMd, ' ');
    }
    else
    {
      (void)dv_sb_append_ch(pstMd, *pcP);
    }
    pcP++;
  }
  return;
}

static void dv__gate_write_md(dm_in const dv_gate_ctx_st *pstG, dm_in bool_t bPass,
                              dm_in bool_t bWarnOnly, dm_in const char *pcQuote)
{
  dv_sb_st stMd;
  dv_sb_st stMdPath;
  dv_error_st stIgn;
  size_t uI = 0u;

  dv_err_clear(&stIgn);
  dv_sb_init(&stMd);
  dv_sb_init(&stMdPath);

  (void)dv_sb_appendf(&stMd, "# \xe5\x85\xb3\xe5\x8f\xa3 %s (%s)\n\n", pstG->pcStage, pstG->pcVer);
  (void)dv_sb_appendf(&stMd,
                      "**\xe7\xbb\x93\xe8\xae\xba\xef\xbc\x9a%s\xe3\x80\x82\xe5\x85\xb1 %zu "
                      "\xe9\xa1\xb9\xef\xbc\x9a\xe9\x80\x9a\xe8\xbf\x87 %zu\xef\xbc\x8c\xe4\xb8\x8d"
                      "\xe9\x80\x9a\xe8\xbf\x87 %zu\xef\xbc\x8c\xe5\xbe\x85\xe5\x88\xa4\xe6\x96\xad"
                      " %zu\xef\xbc\x8c\xe8\xae\xb0\xe5\xbd\x95 %zu\xe3\x80\x82**\n\n",
                      (DM_TRUE == bPass) ? DV__VERDICT_PASS : DV__VERDICT_FAIL,
                      pstG->pstChecks->u.stArr.uLen, pstG->uPasses, pstG->uFails, pstG->uJudges,
                      pstG->uInfos);
  if (DM_TRUE == bWarnOnly)
  {
    (void)dv_sb_appendf(&stMd, "> --warn-only | user_quote: %s\n\n",
                        (NULL != pcQuote) ? pcQuote : "");
  }
  if (pstG->stMissingDec.uLen > 0u)
  {
    (void)dv_sb_append(&stMd, "**\xe7\xbc\xba\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a"
                              "\xef\xbc\x88\xe5\x85\x88\xe8\xa1\xa5\xe9\xbd\x90\xe5\x86\x8d\xe8"
                              "\xb7\x91\xef\xbc\x8c\xe4\xb8\x8d\xe5\x81\xb7\xe7\x94\xa8\xe9\xbb"
                              "\x98\xe8\xae\xa4\xef\xbc\x89\xef\xbc\x9a**\n");
    for (uI = 0u; uI < pstG->stMissingDec.uLen; uI++)
    {
      (void)dv_sb_appendf(&stMd, "- %s\n", pstG->stMissingDec.ppcItems[uI]);
    }
    (void)dv_sb_append_ch(&stMd, '\n');
  }
  (void)dv_sb_append(&stMd,
                     "| # | \xe6\xa3\x80\xe6\x9f\xa5\xe9\xa1\xb9 | \xe6\x9c\x9f\xe6\x9c\x9b | "
                     "\xe5\xae\x9e\xe6\xb5\x8b | \xe7\xbb\x93\xe8\xae\xba | \xe8\xaf\xb4\xe6\x98"
                     "\x8e |\n|---|---|---|---|---|---|\n");
  for (uI = 0u; uI < pstG->pstChecks->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstR = pstG->pstChecks->u.stArr.ppstItems[uI];
    (void)dv_sb_appendf(&stMd, "| %zu | ", uI + 1u);
    dv__md_append_cell(&stMd, dv_jget_str(pstR, "item"));
    (void)dv_sb_append(&stMd, " | ");
    dv__md_append_cell(&stMd, dv_jget_str(pstR, "expect"));
    (void)dv_sb_append(&stMd, " | ");
    dv__md_append_cell(&stMd, dv_jget_str(pstR, "actual"));
    (void)dv_sb_append(&stMd, " | ");
    dv__md_append_cell(&stMd, dv_jget_str(pstR, "verdict"));
    (void)dv_sb_append(&stMd, " | ");
    dv__md_append_cell(&stMd, dv_jget_str(pstR, "note"));
    (void)dv_sb_append(&stMd, " |\n");
  }
  (void)dv_sb_appendf(&stMdPath,
                      "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe5\x85\xb3\xe5\x8f\xa3"
                      "_%s_%s.md",
                      pstG->pcProj, pstG->pcStage, pstG->pcVer);
  (void)dv_plat_write_atomic(stMdPath.pcData, stMd.pcData, stMd.uLen, &stIgn);
  dv_sb_free(&stMd);
  dv_sb_free(&stMdPath);
  return;
}

static void dv__gate_write_reports(dm_in const dv_gate_ctx_st *pstG, dm_in bool_t bPass,
                                   dm_in bool_t bWarnOnly, dm_in const char *pcQuote,
                                   dm_in const dv_json_st *pstOutObj)
{
  dv_sb_st stJsonPath;
  dv_sb_st stJsonSer;
  dv_error_st stIgn;
  const char *pcRepOut = dv_jget_str(pstG->pstArgs, "report_out");

  dv_err_clear(&stIgn);
  dv__gate_write_md(pstG, bPass, bWarnOnly, pcQuote);

  dv_sb_init(&stJsonPath);
  dv_sb_init(&stJsonSer);
  if ((NULL != pcRepOut) && ('\0' != pcRepOut[0]))
  {
    (void)dv_sb_append(&stJsonPath, pcRepOut);
  }
  else
  {
    (void)dv_sb_appendf(&stJsonPath,
                        "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/\xe5\x85\xb3\xe5\x8f"
                        "\xa3_%s_%s.json",
                        pstG->pcProj, pstG->pcStage, pstG->pcVer);
  }
  (void)dv_json_serialize(pstOutObj, &stJsonSer);
  (void)dv_plat_write_atomic(stJsonPath.pcData, stJsonSer.pcData, stJsonSer.uLen, &stIgn);

  if (DM_TRUE == bWarnOnly)
  {
    dv_sb_st stAuditP;
    dv_sb_st stLockP;
    dv_sb_st stLine;
    dv_json_st *pstEv = dv_json_new_obj();

    dv_sb_init(&stAuditP);
    dv_sb_init(&stLockP);
    dv_sb_init(&stLine);
    (void)dv_sb_appendf(&stAuditP, "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/.dao-video-audit.jsonl",
                        pstG->pcProj);
    (void)dv_sb_appendf(&stLockP, "%s/production/\xe6\xa0\xb8\xe5\xaf\xb9/.dao-video-audit.lock",
                        pstG->pcProj);
    dv_jset_int(pstEv, "ts_ms", dv_plat_now_ms());
    dv_jset_str(pstEv, "actor", (NULL != pstG->pcActor) ? pstG->pcActor : "");
    dv_jset_str(pstEv, "stage", pstG->pcStage);
    dv_jset_str(pstEv, "version", pstG->pcVer);
    dv_jset_bool(pstEv, "warn_only", DM_TRUE);
    dv_jset_str(pstEv, "user_quote", (NULL != pcQuote) ? pcQuote : "");
    dv_jset_bool(pstEv, "raw_pass", bPass);
    (void)dv_json_serialize(pstEv, &stLine);
    (void)dv_plat_append_line_locked(stAuditP.pcData, stLockP.pcData, stLine.pcData, stLine.uLen,
                                     &stIgn);
    dv_json_free(pstEv);
    dv_sb_free(&stAuditP);
    dv_sb_free(&stLockP);
    dv_sb_free(&stLine);
  }
  dv_sb_free(&stJsonPath);
  dv_sb_free(&stJsonSer);
  return;
}

static bool_t dv__gate_ver_safe(dm_in const char *pcVer)
{
  size_t uLen = 0u;
  size_t uI = 0u;

  if ((NULL == pcVer) || ('\0' == pcVer[0]))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcVer);
  if ((0u == uLen) || (uLen > 64u) || (NULL != strstr(pcVer, "..")))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    unsigned char ucC = (unsigned char)pcVer[uI];
    if ((ucC <= 0x20u) || (0x7Fu == ucC) || ('/' == ucC) || ('\\' == ucC) || (':' == ucC))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static dv_json_st *dv__gate_build_missing_arr(dm_in const dv_sv_st *pstMiss)
{
  dv_json_st *pstArr = dv_json_new_arr();
  size_t uI = 0u;

  for (uI = 0u; (NULL != pstMiss) && (uI < pstMiss->uLen); uI++)
  {
    (void)dv_json_arr_push(pstArr, dv_json_new_str(pstMiss->ppcItems[uI]));
  }
  return pstArr;
}

dv_err_code_et dv_mod_gate(dm_in const dv_json_st *pstArgs, dm_in const char *pcActorId,
                           dm_out dv_json_st **ppstOut, dm_out dv_error_st *pstErr)
{
  const char *pcProj = dv_jget_str(pstArgs, "project");
  const char *pcStage = dv_jget_str(pstArgs, "stage");
  const char *pcVer = dv_jget_str(pstArgs, "ver");
  bool_t bWarnOnly = dv_jget_bool(pstArgs, "warn_only", DM_FALSE);
  const char *pcQuote = dv_jget_str(pstArgs, "user_quote");
  dv_gate_ctx_st stG;
  dv_sb_st stDecP;
  dv_json_st *pstOut = NULL;
  bool_t bRawPass = DM_FALSE;
  dv_err_code_et eRc = DV_ERR_OK;

  if (NULL == pcVer)
  {
    pcVer = dv_jget_str(pstArgs, "version");
  }
  if ((NULL == pcProj) || ('\0' == pcProj[0]) || (NULL == pcStage) || ('\0' == pcStage[0]) ||
      (NULL == pcVer) || ('\0' == pcVer[0]))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "gate requires 'project', 'stage' (S4-S8), and 'ver'");
  }
  if (DM_FALSE == dv__gate_ver_safe(pcVer))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS,
                      "invalid 'ver' (forbidden path/control chars or > 64 bytes): %s", pcVer);
  }
  if ((0 != strcmp(pcStage, "S4")) && (0 != strcmp(pcStage, "S5")) &&
      (0 != strcmp(pcStage, "S6")) && (0 != strcmp(pcStage, "S7")) && (0 != strcmp(pcStage, "S8")))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "stage must be S4, S5, S6, S7, or S8");
  }
  if ((DM_TRUE == bWarnOnly) && ((NULL == pcQuote) || (dv_utf8_trimmed_char_count(pcQuote) < 2u)))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS,
                      "--warn-only requires --user-quote with at least 2 non-space UTF-8 chars");
  }
  if (DM_FALSE == dv_plat_path_is_dir(pcProj))
  {
    return dv_err_set(pstErr, DV_ERR_NOT_FOUND, "project directory not found: %s", pcProj);
  }
  memset(&stG, 0, sizeof(stG));
  stG.pcProj = pcProj;
  stG.pcStage = pcStage;
  stG.pcVer = pcVer;
  stG.pcActor = pcActorId;
  stG.pstArgs = pstArgs;
  stG.pstChecks = dv_json_new_arr();
  stG.pstFindings = dv_json_new_arr();
  stG.pstOutputs = dv_json_new_arr();
  dv_sv_init(&stG.stMissingDec);

  dv_sb_init(&stDecP);
  (void)dv_plat_path_join(&stDecP, pcProj,
                          "production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json");
  if (DV_ERR_OK != dv_json_parse_file(stDecP.pcData, DV_MAX_SMALL_BYTES, &stG.pstDec, pstErr))
  {
    dv_err_clear(pstErr);
    (void)dv_sv_push(&stG.stMissingDec,
                     "production/\xe6\x9c\xac\xe6\x9c\x9f\xe5\x86\xb3\xe5\xae\x9a.json "
                     "missing or invalid");
  }
  dv_sb_free(&stDecP);

  if (0 == strcmp(pcStage, "S4"))
  {
    dv__gate_s4(&stG);
  }
  else if (0 == strcmp(pcStage, "S5"))
  {
    dv__gate_s5(&stG);
  }
  else if (0 == strcmp(pcStage, "S6"))
  {
    dv_gate_run_s6(&stG);
  }
  else if (0 == strcmp(pcStage, "S7"))
  {
    dv_gate_run_s7(&stG);
  }
  else
  {
    dv__gate_s8(&stG);
  }
  dv__gate_check_board(&stG);
  bRawPass = ((0u == stG.uFails) && (0u == stG.stMissingDec.uLen)) ? DM_TRUE : DM_FALSE;

  pstOut = dv_json_new_obj();
  dv_jset_bool(pstOut, "pass", bRawPass);
  dv_jset_str(pstOut, "stage", pcStage);
  dv_jset_str(pstOut, "version", pcVer);
  dv_jset_bool(pstOut, "warn_only", bWarnOnly);
  if (DM_TRUE == bWarnOnly)
  {
    dv_jset_str(pstOut, "user_quote", pcQuote);
  }
  dv_jset_int(pstOut, "exit_code",
              (DM_TRUE == stG.bForbidden)
                  ? 2
                  : (((DM_TRUE == bRawPass) || (DM_TRUE == bWarnOnly)) ? 0 : 1));
  (void)dv_json_obj_set(pstOut, "missing_decisions", dv__gate_build_missing_arr(&stG.stMissingDec));
  (void)dv_json_obj_set(pstOut, "outputs", stG.pstOutputs);
  (void)dv_json_obj_set(pstOut, "checks", stG.pstChecks);
  (void)dv_json_obj_set(pstOut, "findings", stG.pstFindings);

  dv__gate_write_reports(&stG, bRawPass, bWarnOnly, pcQuote, pstOut);
  dv_json_free(stG.pstDec);
  dv_sv_free(&stG.stMissingDec);
  *ppstOut = pstOut;
  if (DM_TRUE == stG.bForbidden)
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "gate path sandbox violation");
  }
  eRc = ((DM_TRUE == bRawPass) || (DM_TRUE == bWarnOnly)) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
  return eRc;
}

typedef struct
{
  const char *pcDir;
  dv_json_st *pstArr;
} dv__rep_scan_st;

static int dv__rep_scan_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dv__rep_scan_st *pstS = (dv__rep_scan_st *)pvUser;

  if ((DV_DIRENT_DIR != iType) && (0 == strncmp(pcName, "\xe5\x85\xb3\xe5\x8f\xa3_", 7u)) &&
      (DM_TRUE == dv_str_ends_with_ci(pcName, ".json")))
  {
    dv_sb_st stP;
    dv_json_st *pstDoc = NULL;
    dv_error_st stIgn;
    dv_sb_init(&stP);
    dv_err_clear(&stIgn);
    (void)dv_plat_path_join(&stP, pstS->pcDir, pcName);
    if (DV_ERR_OK == dv_json_parse_file(stP.pcData, DV_MAX_SMALL_BYTES, &pstDoc, &stIgn))
    {
      dv_json_st *pstRow = dv_json_new_obj();
      dv_jset_str(pstRow, "file", pcName);
      dv_jset_str(pstRow, "stage", dv_jget_str(pstDoc, "stage"));
      dv_jset_str(pstRow, "version", dv_jget_str(pstDoc, "version"));
      dv_jset_bool(pstRow, "pass", dv_jget_bool(pstDoc, "pass", DM_FALSE));
      dv_jset_bool(pstRow, "warn_only", dv_jget_bool(pstDoc, "warn_only", DM_FALSE));
      (void)dv_json_obj_set(pstRow, "outputs", dv_json_clone(dv_json_obj_get(pstDoc, "outputs")));
      (void)dv_json_arr_push(pstS->pstArr, pstRow);
      dv_json_free(pstDoc);
    }
    dv_sb_free(&stP);
  }
  return 0;
}

dv_err_code_et dv_mod_reports(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                              dm_out dv_error_st *pstErr)
{
  const char *pcProj = dv_jget_str(pstArgs, "project");
  dv_sb_st stDir;
  dv__rep_scan_st stScan;
  dv_json_st *pstOut = NULL;

  if ((NULL == pcProj) || ('\0' == pcProj[0]))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "reports requires 'project'");
  }
  dv_sb_init(&stDir);
  (void)dv_plat_path_join(&stDir, pcProj, "production/\xe6\xa0\xb8\xe5\xaf\xb9");
  stScan.pcDir = stDir.pcData;
  stScan.pstArr = dv_json_new_arr();
  if (DM_TRUE == dv_plat_path_is_dir(stDir.pcData))
  {
    (void)dv_plat_scandir(stDir.pcData, dv__rep_scan_cb, &stScan);
  }
  dv_sb_free(&stDir);
  pstOut = dv_json_new_obj();
  dv_jset_int(pstOut, "count", (int64)stScan.pstArr->u.stArr.uLen);
  (void)dv_json_obj_set(pstOut, "reports", stScan.pstArr);
  *ppstOut = pstOut;
  return DV_ERR_OK;
}
