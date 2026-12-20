/**
 ******************************************************************************
 * @file    vid_gate_priv.h
 * @author  dao-video
 * @version 0.1.0
 * @brief   vid_gate 内部共享契约（供 vid_gate.c 与 vid_gate_s67.c 协作使用）。
 ******************************************************************************
 */
#ifndef DV_VID_GATE_PRIV_H
#define DV_VID_GATE_PRIV_H

#include "dv_internal.h"

#define DV__VERDICT_PASS "\xe9\x80\x9a\xe8\xbf\x87"              /* 通过 */
#define DV__VERDICT_FAIL "\xe4\xb8\x8d\xe9\x80\x9a\xe8\xbf\x87"  /* 不通过 */
#define DV__VERDICT_JUDGE "\xe5\xbe\x85\xe5\x88\xa4\xe6\x96\xad" /* 待判断 */
#define DV__VERDICT_INFO "\xe8\xae\xb0\xe5\xbd\x95"              /* 记录 */
#define DV__VERDICT_SKIP "SKIPPED"

typedef struct
{
  const char *pcProj;
  const char *pcStage;
  const char *pcVer;
  const char *pcActor;
  const dv_json_st *pstArgs;
  dv_json_st *pstDec;
  dv_json_st *pstChecks;
  dv_json_st *pstFindings;
  dv_json_st *pstOutputs;
  dv_sv_st stMissingDec;
  size_t uFails;
  size_t uJudges;
  size_t uPasses;
  size_t uInfos;
  bool_t bForbidden;
} dv_gate_ctx_st;

typedef struct
{
  const char *pcItem;
  const char *pcExpect;
  const char *pcActual;
  const char *pcVerdict;
  const char *pcNote;
} dv_gate_row_st;

void dv_gate_row_ex(dm_io dv_gate_ctx_st *pstG, dm_in const dv_gate_row_st *pstRow);
void dv_gate_row(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcItem, dm_in const char *pcExpect,
                 dm_in const char *pcActual, dm_in const char *pcVerdict);
void dv_gate_set_last_note(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcNote);
void dv_gate_merge_findings(dm_io dv_gate_ctx_st *pstG, dm_in const dv_json_st *pstArr);
void dv_gate_add_output(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcPath,
                        dm_in const char *pcSha64);

bool_t dv_gate_has_dotdot(dm_in const char *pcPath);
void dv_gate_utf8_trim_tail(dm_io char *pcBuf);
bool_t dv_gate_md_check_verdict_lines(dm_in const char *pcText, dm_out bool_t *pbFoundPass,
                                      dm_out bool_t *pbFoundFail);
void dv_gate_judge_md_file(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcItem,
                           dm_in const char *pcPath, dm_in const char *pcFp1,
                           dm_in const char *pcFp2);
void dv_gate_judge_json_file(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcItem,
                             dm_in const char *pcPath, dm_in const char *pcSha12);
bool_t dv_gate_resolve_deliver(dm_io dv_gate_ctx_st *pstG, dm_in const char *pcDeliver,
                               dm_out dv_sb_st *pstPathOut);

void dv_gate_run_s6(dm_io dv_gate_ctx_st *pstG);
void dv_gate_run_s7(dm_io dv_gate_ctx_st *pstG);

#endif /* DV_VID_GATE_PRIV_H */
