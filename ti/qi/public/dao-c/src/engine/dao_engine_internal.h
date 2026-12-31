/**
 ******************************************************************************
 * @file    dao_engine_internal.h
 * @author  dao
 * @version 0.2.0
 * @brief   dao 引擎层内部共享声明（state/problems/session/review/evolve/userops/
 *          settled/wall/report/service 跨模块协作契约）。
 ******************************************************************************
 */
#ifndef DAO_ENGINE_INTERNAL_H
#define DAO_ENGINE_INTERNAL_H

#include "dao_internal.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* ==========================================================================
 * 1. State 拆分共享原语（dao_state.c <-> dao_state_fold.c）
 * ========================================================================== */

const char *dao_st_jstr(dm_in const dao_json_st *pstObj, dm_in const char *pcKey);
bool_t dao_st_jbool(dm_in const dao_json_st *pstObj, dm_in const char *pcKey,
                    dm_in bool_t bDefault);
bool_t dao_st_jnum(dm_in const dao_json_st *pstObj, dm_in const char *pcKey, dm_out double *pdOut);
bool_t dao_st_ju64(dm_in const dao_json_st *pstObj, dm_in const char *pcKey,
                   dm_out uint64 *pu64Out);
char *dao_st_jdup_opt(dm_in const dao_json_st *pstObj, dm_in const char *pcKey);
char *dao_st_jdup_def(dm_in const dao_json_st *pstObj, dm_in const char *pcKey);
dao_json_st *dao_st_jclone_opt(dm_in const dao_json_st *pstSrc);
void dao_st_sv_from_jarr(dm_in const dao_json_st *pstArr, dm_io dao_sv_st *pstOut);
void dao_st_kv_from_jobj(dm_in const dao_json_st *pstObj, dm_io dao_kvlist_st *pstOut);
char *dao_st_extract_stage(dm_in const char *pcText);
bool_t dao_st_grow_array(dm_io void **ppvItems, dm_io size_t *puCap, dm_in size_t uElemSz);
void dao_st_step_free(dm_io dao_step_st *pstS);
void dao_st_pending_clear(dm_io dao_pending_st *pstP);
void dao_st_backfill_free(dm_io dao_backfill_st *pstB);
void dao_st_finish_free(dm_io dao_finish_st *pstF);
void dao_st_task_free(dm_io dao_task_st *pstT);
void dao_st_settled_clear(dm_io dao_settled_st *pstS);
dao_task_st *dao_st_find_task_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId);
dao_task_st *dao_st_task_of_ev(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv);
dao_judgment_st *dao_st_find_judg_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId);
dao_draft_st *dao_st_find_draft_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId);
dao_gap_st *dao_st_find_gap_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId);
dao_settled_st *dao_st_find_settled_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId);
void dao_st_idx_insert_task(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx);
void dao_st_idx_insert_judg(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx);
void dao_st_idx_insert_gap(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx);
void dao_st_idx_insert_draft(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx);
void dao_st_idx_insert_settled(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx);
void dao_st_idx_free(dm_io dao_state_st *pstSt);

/* ==========================================================================
 * 2. 单次调用上下文与共享参数/落账原语（dao_service.c）
 * ========================================================================== */

typedef struct dao_call_ctx
{
  const char *pcRoot;
  const char *pcFlow; /* NULL 表示无 flow */
  const dao_config_st *pstCfg;
  const dao_lib_st *pstLib;
  dao_record_store_st *pstStore;
  const dao_state_st *pstState;
  const dao_actor_st *pstActor;
  const char *pcOriginDevice; /* LAN Hub 转发时的远端来源设备名（本地为 NULL） */
  bool_t bReadOnly;
  bool_t bScoresReady;
  dao_scores_st stScores;
  dao_sv_st stIssuedIds;
  dao_kvlist_st stFingerprints; /* resolved abs path -> 12-hex sha256 */
} dao_call_ctx_st;

/* 懒加载贝叶斯评分表 */
const dao_scores_st *dao_cctx_scores(dm_io dao_call_ctx_st *pstC);

/* 当前毫秒时间戳 */
int64 dao_cctx_now(dm_in const dao_call_ctx_st *pstC);

/* 生成唯一 ID（前缀 + MMDD-HHMMSS + 设备名，冲突加 -2/-3...） */
dao_err_code_et dao_cctx_new_id(dm_io dao_call_ctx_st *pstC, dm_in const char *pcPrefix,
                                dm_out dao_sb_st *pstOutId);

/* 追加 JSONL 事件（接管/消费 pstDataObj 后不释放由调用方决定：此处仅借用只读序列化） */
dao_err_code_et dao_cctx_emit(dm_io dao_call_ctx_st *pstC, dm_in const char *pcKind,
                              dm_in const char *pcTask, dm_in const dao_json_st *pstDataObj,
                              dm_out dao_error_st *pstErr);

/* 解析路径（绝对路径直用，否则优先相对 root，其次 cwd） */
dao_err_code_et dao_cctx_resolve(dm_in const dao_call_ctx_st *pstC, dm_in const char *pcPath,
                                 dm_out dao_sb_st *pstOutAbs);

/* 获取文件 12 位 hex SHA-256 指纹（优先命中锁外预哈希缓存） */
dao_err_code_et dao_cctx_fingerprint(dm_io dao_call_ctx_st *pstC, dm_in const char *pcAbsPath,
                                     dm_out char acHex13[13], dm_out dao_error_st *pstErr);

/* 重新加载最新 State（供 user_edit 同一次调用内多步推进） */
dao_err_code_et dao_cctx_reload_state(dm_io dao_call_ctx_st *pstC, dm_out dao_state_st *pstOutState,
                                      dm_out dao_error_st *pstErr);

/* UTF-8 字符计数（Unicode 码点数，用于 min_text_chars 门禁） */
size_t dao_utf8_char_count(dm_in const char *pcStr);
/* UTF-8 去除首尾空白（含 NBSP U+00A0 与全角空格 U+3000）后的字符数 */
size_t dao_utf8_trimmed_char_count(dm_in const char *pcStr);

/* 共享 JSON 参数读取辅助 */
const char *dao_arg_opt_str(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey);
dao_err_code_et dao_arg_req_str(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey,
                                dm_in const char *pcWhat, dm_out const char **ppcOut,
                                dm_out dao_error_st *pstErr);
dao_err_code_et dao_arg_text(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey,
                             dm_in const char *pcWhat, dm_in size_t uMinChars,
                             dm_out dao_error_st *pstErr);
bool_t dao_arg_bool(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey);
bool_t dao_arg_has(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey);
bool_t dao_arg_f64(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey, dm_out double *pdOut);
void dao_arg_list(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey,
                  dm_io dao_sv_st *pstOut);
void dao_arg_card_map(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey,
                      dm_io dao_kvlist_st *pstOut);

/* 共享 JSON 对象便捷写入辅助 */
void dao_jset_str(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal);
void dao_jset_opt_str(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal);
void dao_jset_int(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in int64 i64Val);
void dao_jset_num(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in double dVal);
void dao_jset_bool(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bVal);
void dao_jset_sv(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in const dao_sv_st *pstSv);
void dao_jset_kv(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                 dm_in const dao_kvlist_st *pstKv);

/* 阶段顺序排名（S1=1..S9=9, 其余 99）与字符串归一化 */
int dao_stage_rank(dm_in const char *pcStage);
void dao_norm_subtask_name(dm_in const char *pcName, dm_out dao_sb_st *pstOut);
bool_t dao_card_is_placeholder(dm_in const char *pcText);
bool_t dao_card_id_valid(dm_in const char *pcId);
bool_t dao_card_is_v5_layout(dm_in const char *pcRoot);
void dao_card_section_text(dm_in const dao_card_st *pstCard, dm_in const char *pcHeading,
                           dm_out dao_sb_st *pstOut);
bool_t dao_card_selectable(dm_in const dao_card_st *pstCard);
bool_t dao_path_inside_dir(dm_in const char *pcBaseDir, dm_in const char *pcTargetPath);
void dao_resolve_records_dir(dm_in const char *pcRoot, dm_in const dao_config_st *pstCfg,
                             dm_in const char *pcFlow, dm_out dao_sb_st *pstOut);
const char *dao_default_domain_for_flow(dm_in const char *pcFlow, dm_in const char *pcDom);

/* ==========================================================================
 * 3. 问题归因与聚类模块（dao_attr.c + dao_problems.c）
 * ========================================================================== */

typedef struct dao_attr_cand
{
  char *pcCard;
  dao_layer_et eLayer;
  char *pcWhere;
  char *pcSnippet;
  dao_reason_et eReason;
  char *pcStep;
  double dRel;
} dao_attr_cand_st;

typedef struct dao_attr_eval_req
{
  const dao_lib_st *pstLib;
  const dao_config_st *pstCfg;
  const dao_task_st *pstTask;
  const dao_problem_report_st *pstRep;
  const char *pcSrc;
  bool_t bSevereFlag;
} dao_attr_eval_req_st;

typedef struct dao_attr_eval_res
{
  char *pcCard;
  dao_reason_et eReason;
  dao_prob_level_et eLevel;
  char *pcStep;
  double dConfidence;
  bool_t bNeedJudgment;
  bool_t bAutoNotWrittenGap;
  char *pcNote;
  dao_attr_cand_st *pstCands;
  size_t uCandLen;
  size_t uCandCap;
} dao_attr_eval_res_st;

typedef struct dao_same_grey
{
  bool_t bFound;
  char *pcProblemId;
  char *pcPhenomenon;
  double dSim;
} dao_same_grey_st;

double dao_attr_sentence_rel(dm_in const char *pcPhen, dm_in const char *pcSent,
                             dm_in const dao_config_st *pstCfg);
void dao_attr_evaluate(dm_in const dao_attr_eval_req_st *pstReq,
                       dm_out dao_attr_eval_res_st *pstOut);
void dao_attr_eval_res_free(dm_io dao_attr_eval_res_st *pstRes);
dao_json_st *dao_attr_cands_json(dm_in const dao_attr_eval_res_st *pstRes);

typedef struct dao_attribution
{
  char *pcSource;
  char *pcTask;
  int64 i64At;
  char *pcPhenomenon;
  char *pcProblemType;
  char *pcCard;
  dao_reason_et eReason;
  dao_prob_level_et eLevel;
  char *pcStep;
  double dConfidence;
  char *pcJudgment;
  char *pcSrc;
} dao_attribution_st;

typedef struct dao_attr_list
{
  dao_attribution_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao_attr_list_st;

typedef struct dao_problem_occ
{
  char *pcSource;
  char *pcTask;
  char *pcEpisode;
  int64 i64At;
  dao_prob_level_et eLevel;
  char *pcPhenomenon;
} dao_problem_occ_st;

typedef struct dao_problem_cluster
{
  char *pcId;
  char *pcCard;
  char *pcPhenomenon;
  char *pcProblemType;
  dao_prob_level_et eLevel;
  dao_reason_et eReason;
  char *pcStatus;
  dao_problem_occ_st *pstOccs;
  size_t uOccLen;
  size_t uOccCap;
  dao_sv_st stEpisodes;
} dao_problem_cluster_st;

typedef struct dao_problem_list
{
  dao_problem_cluster_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao_problem_list_st;

typedef struct dao_marks_stat
{
  size_t uReal;
  size_t uApplicable;
  size_t uTicked;
  size_t uNotApp;
} dao_marks_stat_st;

bool_t dao_reason_deducts(dm_in dao_reason_et eR);
bool_t dao_reason_period_only(dm_in dao_reason_et eR);
dao_err_code_et dao_prob_check_answers(dm_in const dao_answers_st *pstAns,
                                       dm_in const dao_config_st *pstCfg,
                                       dm_out dao_error_st *pstErr);
dao_prob_level_et dao_prob_level_of(dm_in const dao_answers_st *pstAns,
                                    dm_in const dao_config_st *pstCfg);
dao_prob_level_et dao_problem_effective_level(dm_in const dao_problem_report_st *pstRep,
                                              dm_in bool_t bSevereFlag,
                                              dm_in const dao_config_st *pstCfg,
                                              dm_out bool_t *pbExplicit);
const char *dao_prob_ladder(dm_in size_t uTimes);
double dao_text_overlap_sim(dm_in const char *pcA, dm_in const char *pcB);
double dao_method_card_sim(dm_in const char *pcMethod, dm_in const dao_card_st *pstCard);
void dao_prob_marks_stat(dm_in const dao_card_st *pstCard, dm_in const dao_backfill_st *pstBf,
                         dm_out dao_marks_stat_st *pstOut);
void dao_prob_all_attributions(dm_in const dao_lib_st *pstLib, dm_in const dao_state_st *pstState,
                               dm_in const dao_config_st *pstCfg, dm_out dao_attr_list_st *pstOut);
void dao_prob_attr_list_free(dm_io dao_attr_list_st *pstList);
void dao_prob_compute(dm_in const dao_lib_st *pstLib, dm_in const dao_state_st *pstState,
                      dm_in const dao_config_st *pstCfg, dm_out dao_problem_list_st *pstOut);
void dao_prob_list_free(dm_io dao_problem_list_st *pstList);
void dao_prob_collect_repeat_offscript_triggers(dm_in const dao_problem_list_st *pstProbs,
                                                dm_in const dao_state_st *pstState,
                                                dm_io dao_json_st *pstLoudArr);
void dao_prob_find_same_grey(dm_in const dao_lib_st *pstLib, dm_in const dao_state_st *pstState,
                             dm_in const dao_config_st *pstCfg,
                             dm_in const dao_attribution_st *pstProbe,
                             dm_out dao_same_grey_st *pstOut);
void dao_same_grey_free(dm_io dao_same_grey_st *pstG);
bool_t dao_prob_review_is_counted(dm_in const dao_state_st *pstState, dm_in size_t uReviewIdx);
dao_json_st *dao_prob_qc_checklist_json(dm_in const dao_lib_st *pstLib,
                                        dm_in const dao_task_st *pstTask);
dao_err_code_et dao_eng_problems(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                 dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);

/* ==========================================================================
 * 4. 会话与搜索模块（dao_session.c）
 * ========================================================================== */

const char *dao_session_phase_zh(dm_in const dao_call_ctx_st *pstC,
                                 dm_in const dao_task_st *pstTask);
void dao_session_descendants(dm_in const dao_lib_st *pstLib, dm_in const char *pcCardId,
                             dm_io dao_sv_st *pstOut);
dao_json_st *dao_session_card_summary(dm_io dao_call_ctx_st *pstC,
                                      dm_in const dao_card_st *pstCard);
dao_json_st *dao_session_task_json(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask);
size_t dao_session_misuse_count(dm_in const dao_call_ctx_st *pstC, dm_in const char *pcPost);

/* session <-> session_ops 内部复用辅助 */
const dao_task_st *dao_sess_task_of(dm_in const dao_call_ctx_st *pstC,
                                    dm_in const dao_json_st *pstArgs, dm_out dao_error_st *pstErr);
dao_err_code_et dao_sess_check_own_open(dm_in const dao_call_ctx_st *pstC,
                                        dm_in const dao_task_st *pstT, dm_in bool_t bCheckPending,
                                        dm_out dao_error_st *pstErr);
const dao_task_st *dao_sess_last_chain(dm_in const dao_state_st *pstState,
                                       dm_in const char *pcSubtask, dm_in const char *pcPost);
typedef struct dao_copy_chain_req
{
  const char *pcTaskId;
  const dao_task_st *pstFrom;
  const char *pcReason;
  bool_t bRework;
} dao_copy_chain_req_st;

dao_err_code_et dao_sess_validate_copy_chain(dm_in const dao_call_ctx_st *pstC,
                                             dm_in const dao_copy_chain_req_st *pstReq,
                                             dm_out dao_error_st *pstErr);
dao_err_code_et dao_sess_emit_copied_chain(dm_io dao_call_ctx_st *pstC,
                                           dm_in const dao_copy_chain_req_st *pstReq,
                                           dm_out dao_sv_st *pstOutCards,
                                           dm_out dao_error_st *pstErr);
dao_err_code_et dao_sess_emit_auto_skips_after(dm_io dao_call_ctx_st *pstC,
                                               dm_in const dao_task_st *pstT,
                                               dm_in dao_layer_et eAfterLayer,
                                               dm_io dao_sv_st *pstOutAuto,
                                               dm_out dao_error_st *pstErr);
dao_layer_et dao_sess_current_layer(dm_in const dao_task_st *pstT);
bool_t dao_sess_picked(dm_in const dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT);
size_t dao_sess_card_real_items(dm_in const dao_card_st *pstCard);
bool_t dao_sess_domain_ok(dm_in const dao_task_st *pstT, dm_in const dao_card_st *pstCard);
bool_t dao_sess_prev_selected_parents(dm_in const dao_task_st *pstT, dm_in dao_layer_et eLayer,
                                      dm_io dao_sv_st *pstOutParents,
                                      dm_out dao_layer_et *peOutLayer);
bool_t dao_sess_card_under_parents(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstCard,
                                   dm_in const dao_sv_st *pstParents,
                                   dm_in dao_layer_et ePrevLayer);

/* 返工防绕过双关口与熔断模块（dao_rework_gate.c，DAO-097） */
typedef struct dao_rework_start_req
{
  const char *pcEpisode;
  const char *pcEffStage;
  const char *pcWorkCwd;
  const dao_task_st *pstReworkFrom;
  const dao_sv_st *pstDesignArtifacts;
  const char *pcEscalationRef;
} dao_rework_start_req_st;

typedef enum dao_rw_act
{
  DAO_RW_ACT_ALLOW = 0,
  DAO_RW_ACT_DIRECTOR_TRIAGE = 1,
  DAO_RW_ACT_DIRECTOR_P0_UNLOCK = 2,
  DAO_RW_ACT_BOSS_ESCALATE = 3
} dao_rw_act_et;

typedef enum dao_settled_tag
{
  DAO_TAG_NONE = 0,
  DAO_TAG_DIR_UNLOCK = 1,
  DAO_TAG_BOSS_UNLOCK = 2,
  DAO_TAG_DIR_TOLERATE = 3,
  DAO_TAG_BOSS_TOLERATE = 4,
  DAO_TAG_DIR_P0_NEW_ROOT_UNLOCK = 5
} dao_settled_tag_et;

typedef struct dao_rework_eval
{
  bool_t bHasWarning;
  bool_t bCircuitBreakerActive;
  uint32 u32Rounds;
  uint32 u32MaxRounds;
  dao_sv_st stFailedTasks;
  dao_sv_st stLockedOutputs;
  dao_sb_st stMessage;
} dao_rework_eval_st;

typedef enum dao_rw_oom_point
{
  DAO_RW_OOM_NONE = 0,
  DAO_RW_OOM_FAILS_REALLOC = 1,
  DAO_RW_OOM_KEY_INSERT = 2,
  DAO_RW_OOM_PRIOR_MERGE = 3,
  DAO_RW_OOM_FOLD_REVIEW_GROW = 4,
  DAO_RW_OOM_FOLD_EXTRA_PROBS = 5,
  DAO_RW_OOM_OVERLAP_PUSH = 6,
  DAO_RW_OOM_REVIEW_BUILD = 7,
  DAO_RW_OOM_REVIEW_CLONE = 8,
  DAO_RW_OOM_PATH_NORM = 9
} dao_rw_oom_point_et;

void dao_rework_test_set_oom_point(dm_in dao_rw_oom_point_et ePoint);
dao_rw_oom_point_et dao_rework_test_get_oom_point(void);
void dao_rework_eval_free(dm_io dao_rework_eval_st *pstEval);
void dao_rework_parse_settled_tag(dm_in const char *pcContent,
                                  dm_out dao_settled_tag_et *peOutTag,
                                  dm_out size_t *puOutTotalCount);
bool_t dao_rework_boss_auth_ok(dm_in const dao_settled_st *pstS);
void dao_rework_eval_task_action(dm_in const dao_call_ctx_st *pstC,
                                 dm_in const dao_task_st *pstTask,
                                 dm_out dao_rw_act_et *peOutAct,
                                 dm_out uint32 *pu32OutRounds,
                                 dm_out bool_t *pbOutHasUnresetP0);
dao_json_st *dao_rework_collect_tolerated_debts_json(dm_in const dao_state_st *pstState,
                                                     dm_in const char *pcEpisodeOpt,
                                                     dm_in const char *pcTaskOpt);
dao_err_code_et dao_rework_check_start(dm_in const dao_call_ctx_st *pstC,
                                       dm_in const dao_rework_start_req_st *pstReq,
                                       dm_io dao_rework_eval_st *pstEval,
                                       dm_out dao_error_st *pstErr);
void dao_rework_attach_start_warning(dm_in const dao_rework_eval_st *pstEval,
                                     dm_io dao_json_st *pstOut);
dao_err_code_et dao_rework_check_finish(dm_in const dao_call_ctx_st *pstC,
                                        dm_in const dao_task_st *pstTask,
                                        dm_in const dao_sv_st *pstOutPaths,
                                        dm_in const char *pcEscalationRef,
                                        dm_out dao_error_st *pstErr);
void dao_rework_attach_review_breaker(dm_in const dao_call_ctx_st *pstC,
                                      dm_in const dao_task_st *pstTask,
                                      dm_in dao_prob_level_et eCurLv, dm_in bool_t bCurSevere,
                                      dm_in bool_t bCurPriorP0Closed,
                                      dm_in const dao_json_st *pstCurNormProbs,
                                      dm_io dao_json_st *pstOut);

/* 会话核心门禁模块（dao_session_gates.c） */
typedef struct dao_layer_gate_res
{
  double dTopMatch;
  dao_sb_st stTopCard;
  bool_t bHighMatch;
  bool_t bPrevUsed;
  bool_t bMisuseLimit;
} dao_layer_gate_res_st;

dao_err_code_et dao_gate_check_stop_work(dm_in const dao_call_ctx_st *pstC,
                                         dm_in const dao_card_st *pstCard,
                                         dm_out dao_error_st *pstErr);
dao_err_code_et dao_gate_check_nocard_gate1(dm_io dao_call_ctx_st *pstC,
                                            dm_in const dao_task_st *pstT,
                                            dm_in dao_layer_et eLayer,
                                            dm_in const dao_kvlist_st *pstRej,
                                            dm_out dao_error_st *pstErr);
void dao_gate_eval_layer_approval(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT,
                                  dm_in dao_layer_et eLayer, dm_in bool_t bIsNocard,
                                  dm_out dao_layer_gate_res_st *pstOut);
void dao_layer_gate_res_free(dm_io dao_layer_gate_res_st *pstRes);
dao_err_code_et dao_gate_validate_backfill(dm_in const dao_call_ctx_st *pstC,
                                           dm_in const dao_task_st *pstT,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_in bool_t bFixedFast, dm_out dao_error_st *pstErr);
dao_err_code_et dao_gate_parse_marks_bits(dm_in const dao_json_st *pstVal,
                                          dm_in const char *pcField, dm_in const char *pcCardId,
                                          dm_in size_t uMaxItems, dm_out bool_t abBits[64],
                                          dm_out dao_error_st *pstErr);
dao_json_st *dao_gate_normalize_marks_obj(dm_in const dao_json_st *pstMarksObj,
                                          dm_in const dao_lib_st *pstLib);
dao_err_code_et dao_gate_emit_backfill_usage(dm_io dao_call_ctx_st *pstC,
                                             dm_in const dao_task_st *pstT,
                                             dm_in const dao_json_st *pstUsage,
                                             dm_out dao_error_st *pstErr);

typedef struct dao_finish_gates
{
  dao_kvlist_st stEvidence;
  dao_kvlist_st stWaive;
  char acCoverage[48];
  char acTier[16];
  char acDoubles[16];
} dao_finish_gates_st;

void dao_session_attach_delivery(dm_in const dao_call_ctx_st *pstC,
                                 dm_in const dao_state_st *pstState,
                                 dm_in const dao_task_st *pstTask,
                                 dm_in const dao_finish_gates_st *pstGates,
                                 dm_io dao_json_st *pstOutObj);
dao_json_st *dao_session_marks_to_json(dm_in const dao_card_marks_st *pstMarks, dm_in size_t uLen);

void dao_gate_extract_kv(dm_in const dao_json_st *pstArgs, dm_io dao_kvlist_st *pstGateEv,
                         dm_io dao_kvlist_st *pstGateWaive);
bool_t dao_gate_task_has_valid_gate_proof(dm_in const dao_call_ctx_st *pstC,
                                          dm_in const dao_task_st *pstT,
                                          dm_in const dao_kvlist_st *pstGateEv,
                                          dm_in const dao_kvlist_st *pstGateWaive);
dao_err_code_et dao_gate_check_finish_gates(dm_in const dao_call_ctx_st *pstC,
                                            dm_in const dao_task_st *pstT,
                                            dm_in const dao_json_st *pstArgs,
                                            dm_io dao_finish_gates_st *pstOut,
                                            dm_out dao_error_st *pstErr);
dao_err_code_et dao_gate_check_finish_hard_consistency(dm_in const dao_call_ctx_st *pstC,
                                                       dm_in const dao_task_st *pstT,
                                                       dm_in const dao_json_st *pstArgs,
                                                       dm_io dao_finish_gates_st *pstGates,
                                                       dm_in const dao_sv_st *pstOutPaths,
                                                       dm_io dao_sv_st *pstNotices,
                                                       dm_out dao_error_st *pstErr);
void dao_gate_attach_role_drift_start_ex(dm_in const dao_call_ctx_st *pstC,
                                         dm_in const char *pcActorTier,
                                         dm_in const char *pcEpisode,
                                         dm_io dao_json_st *pstOut);
void dao_gate_attach_role_drift_start(dm_in const dao_call_ctx_st *pstC,
                                      dm_in const char *pcActorTier,
                                      dm_io dao_json_st *pstOut);
void dao_gate_attach_role_drift_select(dm_in const dao_call_ctx_st *pstC,
                                       dm_in const dao_task_st *pstT,
                                       dm_in const dao_sv_st *pstSelected,
                                       dm_io dao_json_st *pstOut);

/* 选卡推荐与周边卡提示模块（dao_recommend.c） */
typedef struct dao_rec_select_hint
{
  const dao_task_st *pstTask;   /* 当前任务 */
  const dao_sv_st *pstSelected; /* 本次刚选定的卡 ID 列表 */
  dao_layer_et ePickedLayer;    /* 本次选定卡所在层 */
  dao_layer_et eNextLayer;      /* 下一个待选层（无则 DAO_LAYER_NONE） */
} dao_rec_select_hint_st;

typedef struct dao_rec_start_hint
{
  const char *pcDomain;  /* 域："用" / "体" */
  const char *pcSubtask; /* 小任务名 */
  const char *pcGoal;    /* 任务目标 */
  const char *pcStage;   /* 可选阶段（如 "S4"） */
} dao_rec_start_hint_st;

dao_err_code_et dao_rec_search_task(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask,
                                    dm_in const dao_json_st *pstArgs, dm_out dao_json_st **ppstOut,
                                    dm_out dao_error_st *pstErr);
void dao_rec_attach_select_hints(dm_io dao_call_ctx_st *pstC,
                                 dm_in const dao_rec_select_hint_st *pstHint,
                                 dm_io dao_json_st *pstOut);
void dao_rec_attach_start_hints(dm_io dao_call_ctx_st *pstC,
                                dm_in const dao_rec_start_hint_st *pstHint,
                                dm_io dao_json_st *pstOut);

dao_err_code_et dao_eng_start_task(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                   dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_mark_try_new(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                     dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_search(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_view(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                             dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_compare(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_preview(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_select(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_select_chain(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                     dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_skip(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                             dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_back(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                             dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_reuse(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_nocard(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_report_gap(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                   dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_backfill(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                 dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_finish(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_abandon(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_wait(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                             dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_usage(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_status(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);

/* DAO-144: 纯通用 AI 语义评估钩子客户端（dao_judge_hook.c，BF-868 POST /api/v1/ai/eval） */
typedef enum dao_judge_verdict
{
  DAO_JUDGE_DISABLED = 0,
  DAO_JUDGE_PASS = 1,
  DAO_JUDGE_FAIL = 2,
  DAO_JUDGE_FALLBACK = 3
} dao_judge_verdict_et;

typedef struct dao_judge_eval_req
{
  const char *pcPrompt;         /* 自包含提示词（纯通用字符串，无私有 HTTP 字段） */
  const dao_json_st *pstInput;  /* 通用 JSON 输入对象（可为 NULL -> {}） */
  const dao_json_st *pstSchema; /* 可选 JSON Schema（NULL -> 默认 verdict/reason_code/explanation） */
} dao_judge_eval_req_st;

typedef struct dao_judge_eval_res
{
  dao_judge_verdict_et eVerdict;
  char acReasonCode[64];
  char acExplanation[256];
  char acAuditId[96];
  int64 i64ElapsedMs;
} dao_judge_eval_res_st;

bool_t dao_judge_hook_is_active(dm_in const dao_config_st *pstCfg);
dao_err_code_et dao_judge_hook_eval(dm_in const dao_config_st *pstCfg,
                                    dm_in const dao_judge_eval_req_st *pstReq,
                                    dm_out dao_judge_eval_res_st *pstRes,
                                    dm_io dao_sv_st *pstNotices,
                                    dm_out dao_error_st *pstErr);

/* DAO-142: 4 项机械硬拦截门禁（dao_code_gates.c） */
dao_err_code_et dao_code_gates_check_start(dm_in const dao_call_ctx_st *pstC,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_in const dao_task_st *pstReworkFrom,
                                           dm_io dao_sv_st *pstNotices,
                                           dm_out dao_error_st *pstErr);
dao_err_code_et dao_code_gates_check_finish(dm_in const dao_call_ctx_st *pstC,
                                            dm_in const dao_task_st *pstTask,
                                            dm_in const dao_json_st *pstArgs,
                                            dm_io dao_sv_st *pstNotices,
                                            dm_out dao_error_st *pstErr);
void dao_code_gates_append_notices(dm_in const dao_sv_st *pstNotices,
                                   dm_io dao_json_st *pstOutObj);

/* ==========================================================================
 * 5. 评价、溯源与待判断模块（dao_review.c）
 * ========================================================================== */

typedef struct dao_open_judg_req
{
  const char *pcKind;
  const char *pcTask;
  const dao_json_st *pstSubject;
  const dao_json_st *pstDefault;
  double dConfidence;
  const char *pcNote;
  const char *pcNotBy;
} dao_open_judg_req_st;

dao_err_code_et dao_review_open_judgment(dm_io dao_call_ctx_st *pstC,
                                         dm_in const dao_open_judg_req_st *pstReq,
                                         dm_out dao_sb_st *pstOutId, dm_out dao_error_st *pstErr);
bool_t dao_review_judg_moot(dm_in const dao_state_st *pstState,
                            dm_in const dao_judgment_st *pstJudg);
dao_json_st *dao_review_judgment_json(dm_in const dao_judgment_st *pstJudg);
dao_err_code_et dao_review_after_finish(dm_io dao_call_ctx_st *pstC,
                                        dm_in const dao_task_st *pstTask,
                                        dm_out dao_json_st **ppstFollowArr,
                                        dm_out dao_error_st *pstErr);
const dao_task_st *dao_review_trace_task(dm_io dao_call_ctx_st *pstC,
                                         dm_in const dao_json_st *pstArgs,
                                         dm_out dao_error_st *pstErr);

dao_err_code_et dao_eng_trace(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_review(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_judgments(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                  dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_judge(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_review_try_void_approved_draft(dm_io dao_call_ctx_st *pstC,
                                                   dm_in const dao_draft_st *pstD,
                                                   dm_in const char *pcNote,
                                                   dm_out dao_json_st **ppstOut,
                                                   dm_out dao_error_st *pstErr);

/* ==========================================================================
 * 6. 进化、审批与写卡组事务模块（dao_evolve.c）
 * ========================================================================== */

typedef enum dao_draft_status_kind
{
  DAO_DST_VOIDED = 0,
  DAO_DST_REJECTED = 1,
  DAO_DST_AWAIT_LEVEL = 2,
  DAO_DST_AWAIT_DIRECTOR = 3,
  DAO_DST_AWAIT_USER = 4,
  DAO_DST_APPROVED = 5,
  DAO_DST_WRITTEN = 6
} dao_draft_status_kind_et;

typedef struct dao_draft_status
{
  dao_draft_status_kind_et eKind;
  bool_t bStop;
  bool_t bOnBehalf;
  char acLevel[16];
  char acDetail[128];
} dao_draft_status_st;

const char *dao_draft_status_zh(dm_in dao_draft_status_kind_et eKind);
const dao_cfg_approval_st *dao_evolve_route(dm_in const dao_config_st *pstCfg,
                                            dm_in const dao_draft_st *pstDraft);
void dao_evolve_draft_status(dm_in const dao_call_ctx_st *pstC, dm_in const dao_draft_st *pstDraft,
                             dm_out dao_draft_status_st *pstOut);
void dao_evolve_set_front(dm_in const char *pcContent, dm_in const char *pcKey,
                          dm_in const char *pcValue, dm_out dao_sb_st *pstOut);
typedef struct dao_card_path_req
{
  dao_layer_et eLayer;
  const char *pcDomain;
  const char *pcVis;
  const char *pcId;
} dao_card_path_req_st;

dao_err_code_et dao_evolve_card_path(dm_in const dao_call_ctx_st *pstC,
                                     dm_in const dao_card_path_req_st *pstReq,
                                     dm_out dao_sb_st *pstOutPath, dm_out dao_error_st *pstErr);
dao_err_code_et dao_evolve_validate_card(dm_in const dao_call_ctx_st *pstC,
                                         dm_in const dao_lib_st *pstLib,
                                         dm_in const dao_card_st *pstCard,
                                         dm_io dao_sv_st *pstWarnings, dm_out dao_error_st *pstErr);
bool_t dao_evolve_cards_in_use(dm_in const dao_call_ctx_st *pstC, dm_in const dao_sv_st *pstIds,
                               dm_io dao_sv_st *pstTaskIds);
bool_t dao_evolve_hold_until_wrapup(dm_in const dao_call_ctx_st *pstC,
                                    dm_in const dao_draft_st *pstDraft,
                                    dm_out dao_sb_st *pstOutReason);
typedef struct dao_method_draft_req
{
  const dao_task_st *pstTask;
  dao_layer_et eLayer;
  const char *pcMethod;
  const char *pcJudgId;
} dao_method_draft_req_st;

dao_err_code_et dao_evolve_draft_from_method(dm_io dao_call_ctx_st *pstC,
                                             dm_in const dao_method_draft_req_st *pstReq,
                                             dm_out dao_sb_st *pstOutDraftId,
                                             dm_out dao_error_st *pstErr);
dao_json_st *dao_evolve_missing_json(dm_in const dao_call_ctx_st *pstC);
dao_json_st *dao_evolve_stop_items_json(dm_in const dao_call_ctx_st *pstC);
void dao_evolve_triggers_split(dm_io dao_call_ctx_st *pstC, dm_out dao_json_st **ppstLoudArr,
                               dm_out dao_json_st **ppstQuietObj);

dao_err_code_et dao_eng_draft(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_batch_draft(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_void_draft(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                   dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_drafts(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_queue(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_resolve_gap(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_approve(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_present(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_write(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);

/* ==========================================================================
 * 7. 用户亲手操作 / 既定事项 / 卡片墙 / 汇报与汇出（userops/settled/wall/report）
 * ========================================================================== */

bool_t dao_userops_is_request(dm_in const char *pcGapId);
dao_json_st *dao_userops_pending_json(dm_in const dao_call_ctx_st *pstC);
dao_json_st *dao_userops_requests_json(dm_in const dao_call_ctx_st *pstC);
dao_err_code_et dao_eng_user_edit(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                  dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_request_card(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                     dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);

bool_t dao_settled_covers(dm_in const dao_settled_st *pstItem, dm_in const char *pcEpisode);
dao_err_code_et dao_eng_settled(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_settled_query(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                      dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);

dao_json_st *dao_wall_build_json(dm_io dao_call_ctx_st *pstC);
dao_json_st *dao_sheet_build_json(dm_io dao_call_ctx_st *pstC, dm_in const char *pcEpisode);
dao_err_code_et dao_eng_cards(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);

dao_err_code_et dao_eng_report(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_export(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_replay(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_check(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_lock_status(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);

/* ==========================================================================
 * 8. 自动水位探针、折后胶囊、言行对账与模型体检（dao_probe.c + dao_model_eval.c）
 * ========================================================================== */

typedef enum dao_ctx_zone
{
  DAO_ZONE_GREEN = 0,
  DAO_ZONE_YELLOW = 1,
  DAO_ZONE_RED = 2
} dao_ctx_zone_et;

typedef struct dao_probe_locate_req
{
  const char *pcExplicit;       /* 显式 --transcript / transcript 文件路径 */
  const char *pcConversationId; /* 显式 --conversation-id / conversation_id 参数 */
  const char *pcHost;           /* 可选宿主提示：antigravity / codex / opencode / NULL */
  const char *pcCwd;            /* 可选工作目录（Codex cwd 匹配用，NULL 自动 getcwd） */
  const char *pcOrchestrator;   /* 可选外层编排器提示：botflow / none / NULL */
} dao_probe_locate_req_st;

typedef struct dao_probe_res
{
  bool_t bFound;
  uint32 u32Compacts;
  uint64 u64CurrentContext;
  uint64 u64PeakContext;
  uint32 u32Turns;
  size_t uLines;
  bool_t bPreCompactWarn;
  char acModel[64];
  char acSessionId[64];
  char acProbeSource[32];
  dao_ctx_zone_et eZone;
  uint64 u64ContextWindow; /* 实读宿主窗口（0 表示未由宿主实报） */
  uint64 u64WarnThreshold; /* 生效压前提醒阈值 */
  char acHost[32];         /* 归一化宿主名：antigravity/antigravity_cli/opencode/codex/dsh */
  char acOrchestrator[32]; /* 归一化外层编排器：botflow / none */
  char acRuntime[32];      /* 归一化内层执行器：antigravity_cli/antigravity/codex/opencode/dsh/unknown */
} dao_probe_res_st;

const char *dao_probe_zone_str(dm_in dao_ctx_zone_et eZone);
dao_ctx_zone_et dao_probe_eval_zone(dm_in uint32 u32Compacts, dm_in uint64 u64PeakTok,
                                    dm_in const dao_cfg_ctx_health_st *pstCfg);
void dao_model_name_normalize(dm_in const char *pcRaw, dm_out char *pcOut, dm_in size_t uCap);
uint64 dao_probe_effective_window_ex(dm_in const char *pcHost, dm_in const char *pcModel,
                                     dm_in uint64 u64ReportedWin,
                                     dm_in const dao_cfg_ctx_health_st *pstCfg);
uint64 dao_probe_pre_compact_threshold_ex(dm_in const char *pcHost, dm_in const char *pcModel,
                                          dm_in uint64 u64ReportedWin,
                                          dm_in const dao_cfg_ctx_health_st *pstCfg);
bool_t dao_probe_pre_compact_warn_ex(dm_in uint64 u64CurrentTok, dm_in const char *pcHost,
                                     dm_in const char *pcModel, dm_in uint64 u64ReportedWin,
                                     dm_in const dao_cfg_ctx_health_st *pstCfg);
uint64 dao_probe_pre_compact_threshold(dm_in const char *pcModel,
                                       dm_in const dao_cfg_ctx_health_st *pstCfg);
bool_t dao_probe_pre_compact_warn_for(dm_in uint64 u64CurrentTok, dm_in const char *pcModel,
                                      dm_in const dao_cfg_ctx_health_st *pstCfg);
bool_t dao_probe_pre_compact_warn(dm_in uint64 u64CurrentTok,
                                  dm_in const dao_cfg_ctx_health_st *pstCfg);
void dao_probe_build_state_capsule(dm_in const dao_call_ctx_st *pstC,
                                   dm_in const dao_task_st *pstTask,
                                   dm_in const dao_json_st *pstArgs, dm_out dao_sb_st *pstOut,
                                   dm_out bool_t *pbTruncated);
bool_t dao_probe_locate_transcript_ex(dm_in const dao_probe_locate_req_st *pstReq,
                                      dm_out dao_sb_st *pstOutPath,
                                      dm_out char acSource[32]);
bool_t dao_probe_locate_transcript(dm_in const char *pcExplicit, dm_out dao_sb_st *pstOutPath);
bool_t dao_probe_scan_transcript(dm_in const char *pcPath, dm_in const dao_cfg_ctx_health_st *pstCfg,
                                 dm_out dao_probe_res_st *pstOut);
bool_t dao_probe_run_ex(dm_in const dao_probe_locate_req_st *pstReq,
                        dm_in const dao_cfg_ctx_health_st *pstCfg, dm_in const char *pcRoot,
                        dm_out dao_probe_res_st *pstOut, dm_out dao_sb_st *pstOutTranscript);
void dao_probe_resolve_model(dm_in const dao_json_st *pstArgs, dm_in const dao_task_st *pstTask,
                             dm_in const dao_probe_res_st *pstProbe, dm_out char acOut[64]);
void dao_probe_auto_hook(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask,
                         dm_in const dao_json_st *pstArgs, dm_io dao_json_st *pstOutObj);
void dao_probe_auto_hook_ex(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask,
                            dm_in const dao_json_st *pstArgs,
                            dm_in const dao_probe_res_st *pstPreProbe,
                            dm_io dao_json_st *pstOutObj);
void dao_probe_load_chain_fixed_map(dm_in const dao_record_store_st *pstStore,
                                    dm_in const char *pcTaskId, dm_io dao_kvlist_st *pstOutMap);
#define DAO_GIT_DIRTY_HASH_MAX_FILES 128u
#define DAO_GIT_GITLINK_MAX_FILES 16u
#define DAO_GIT_DIRTY_HASH_MAX_FILE_BYTES ((uint64)32u * 1024u * 1024u)

typedef struct dao_git_dirty_snap
{
  bool_t bProbed;
  dao_sb_st stTopLevel;
  dao_sb_st stHead;
  dao_sv_st stFiles;
  dao_kvlist_st stHashes;
  char acFailReason[64];
  char acFailPath[256];
} dao_git_dirty_snap_st;

void dao_git_dirty_snap_init(dm_out dao_git_dirty_snap_st *pstSnap);
void dao_git_dirty_snap_free(dm_io dao_git_dirty_snap_st *pstSnap);
bool_t dao_probe_collect_git_dirty_hashes(dm_in const char *pcWorkCwd,
                                          dm_out dao_git_dirty_snap_st *pstOut);

void dao_probe_reconcile_finish(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask,
                                dm_in const dao_json_st *pstArgs,
                                dm_in const dao_finish_gates_st *pstGates,
                                dm_io dao_json_st *pstOutObj);
dao_err_code_et dao_brief_attach_obj(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                     dm_in dao_json_st *pstVal);
dao_err_code_et dao_brief_attach_arr(dm_io dao_json_st *pstArr, dm_in dao_json_st *pstItem);
dao_err_code_et dao_brief_set_str(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                  dm_in const char *pcVal);
dao_err_code_et dao_brief_set_opt_str(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                      dm_in const char *pcVal);
dao_err_code_et dao_brief_set_int(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                  dm_in int64 i64Val);
dao_err_code_et dao_brief_set_num(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                  dm_in double dVal);
dao_err_code_et dao_model_stats_build_json(dm_io dao_call_ctx_st *pstC,
                                           dm_in const char *pcFilterModel,
                                           dm_in const char *pcFilterRole,
                                           dm_out dao_json_st **ppstOut,
                                           dm_out dao_error_st *pstErr);
dao_err_code_et dao_eng_model_stats(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);

/* ==========================================================================
 * 9. DAO-189: 重大版本主线门禁、人话反黑话门禁与交卷前零写入预检（dao_lock.c）
 * ========================================================================== */

typedef enum dao_major_gate_mode
{
  DAO_MAJOR_MODE_MERGE = 0,
  DAO_MAJOR_MODE_INSTALL = 1,
  DAO_MAJOR_MODE_PUSH = 2
} dao_major_gate_mode_et;

typedef struct dao_major_gate_opt
{
  const char *pcRepo;
  const char *pcPolicyRoot;
  dao_major_gate_mode_et eMode;
  const char *pcTargetBranch;
  const char *pcSourceBranch;
  int iTargetMajorHint;
  int iSourceMajorHint;
  const char *pcApprovalRef;
  bool_t bTouchesHostProd;
} dao_major_gate_opt_st;

typedef struct dao_major_gate_res
{
  bool_t bAllowed;
  bool_t bCrossMajor;
  int iTargetMajor;
  int iSourceMajor;
  char acErrorCode[64];
  char acDetail[256];
  char acFixHint[256];
} dao_major_gate_res_st;

dao_err_code_et dao_major_gate_check(dm_in const dao_major_gate_opt_st *pstOpt,
                                     dm_out dao_major_gate_res_st *pstOut,
                                     dm_out dao_error_st *pstErr);

typedef enum dao_prose_mode
{
  DAO_PROSE_MODE_REPORT = 0,
  DAO_PROSE_MODE_TEMPLATE = 1
} dao_prose_mode_et;

typedef struct dao_prose_finding
{
  char acErrorCode[32];
  char acRuleId[32];
  char acSeverity[8];
  size_t uLine;
  char acToken[64];
  char acFixHint[192];
} dao_prose_finding_st;

typedef struct dao_prose_opt
{
  dao_prose_mode_et eMode;
  bool_t bReleaseContext;
  bool_t bStrict;
  const char *pcDictPath;
} dao_prose_opt_st;

typedef struct dao_prose_report
{
  bool_t bSkippedBotWire;
  size_t uErrors;
  size_t uWarns;
  dao_prose_finding_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao_prose_report_st;

dao_err_code_et dao_prose_gate_scan(dm_in const char *pcText, dm_in size_t uTextLen,
                                    dm_in const dao_prose_opt_st *pstOpt,
                                    dm_out dao_prose_report_st *pstOut,
                                    dm_out dao_error_st *pstErr);
void dao_prose_report_free(dm_io dao_prose_report_st *pstRep);

typedef struct dao_preflight_opt
{
  const char *pcRoot;
  const char *pcFlow;
  const char *pcWorkCwd;
  const char *pcTaskId;
  const char *pcCardsCsv;
  const char *pcTier;
  const char *pcDoubles;
  const char *pcNegProof;
  bool_t bQuick;
  const dao_json_st *pstArgs;
} dao_preflight_opt_st;

dao_err_code_et dao_preflight_eval(dm_in const dao_preflight_opt_st *pstOpt,
                                   dm_out dao_sb_st *pstOutJson, dm_out bool_t *pbReady,
                                   dm_out dao_error_st *pstErr);

int dao_lock_cli_check_prose(dm_in const char *pcDefRoot, dm_in bool_t bJson, dm_in int iArgc,
                             dm_in char **ppcArgv);
int dao_lock_cli_preflight(dm_in const char *pcRoot, dm_in const char *pcFlow, dm_in bool_t bJson,
                           dm_in int iArgc, dm_in char **ppcArgv);

/* ==========================================================================
 * 10. DAO-190: 开工/选链前置间接提示词注入（<=500B）与门禁撞击上游收敛告警
 * ========================================================================== */

#define DAO_UPFRONT_MAX_BYTES 500u
#define DAO_COLLISION_ALERT_THRESHOLD 10u
#define DAO_COLLISION_WINDOW_MS ((int64)168 * 3600 * 1000)

void dao_upfront_attach_start_hint(dm_in const dao_call_ctx_st *pstC,
                                   dm_in dao_task_kind_et eKind,
                                   dm_in const dao_task_st *pstReuseFrom,
                                   dm_in const char *pcStage,
                                   dm_in const char *pcWorkClass,
                                   dm_io dao_json_st *pstOut);

void dao_upfront_attach_select_hint(dm_in const dao_call_ctx_st *pstC,
                                    dm_in const dao_task_st *pstT,
                                    dm_in const dao_sv_st *pstSelected,
                                    dm_io dao_json_st *pstOut);

void dao_upfront_attach_collision_alerts(dm_in const dao_call_ctx_st *pstC,
                                         dm_io dao_json_st *pstAlertsArrOrNull,
                                         dm_io dao_json_st *pstOut);

/* ==========================================================================
 * 11. DAO-191: 一键自查体检（8 雷达 + 左右偏诊断 + 主矛盾 + 麻雀样本）与反过度拟合闸门
 * ========================================================================== */

dao_err_code_et dao_self_audit_report(dm_io dao_call_ctx_st *pstC, dm_in const char *pcEp,
                                      dm_in const dao_json_st *pstArgs,
                                      dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr);

int dao_self_audit_cli(dm_in const char *pcRoot, dm_in const char *pcFlow,
                       dm_in uint32 u32WindowHours, dm_in bool_t bAllFlows,
                       dm_in bool_t bFailOnP0, dm_in bool_t bJson);

dao_err_code_et dao_anti_overfit_check_gap(dm_in const dao_call_ctx_st *pstC,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_in const char *pcKind,
                                           dm_out dao_json_st **ppstAdvisory,
                                           dm_out dao_error_st *pstErr);

dao_err_code_et dao_anti_overfit_check_draft(dm_in const dao_call_ctx_st *pstC,
                                             dm_in const dao_json_st *pstArgs,
                                             dm_in const char *pcKind, dm_in const char *pcCard,
                                             dm_in const char *pcLayer, dm_in const char *pcVis,
                                             dm_out dao_json_st **ppstAdvisory,
                                             dm_out dao_error_st *pstErr);

#ifdef __cplusplus
}
#endif

#endif /* DAO_ENGINE_INTERNAL_H */
