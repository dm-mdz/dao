/**
 ******************************************************************************
 * @file    dao_service.c
 * @author  dao
 * @version 0.2.1
 * @brief   dao 统一服务调度入口（dao_call）、44 有效工具表、角色权限矩阵、
 *          严格两阶段锁外预哈希与全引擎共享原语（对齐 service.rs + tools.rs）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/sha256.h>

#include <ctype.h>  /* isalnum / isdigit / islower / isspace / tolower */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtod / strtol */
#include <string.h> /* strcmp / strncmp / strlen / strchr / strstr / memset */

/* ==========================================================================
 * 服务句柄定义与生命周期
 * ========================================================================== */

struct dao_ctx
{
  char *pcRoot;
  char *pcFlow;
  dao_record_store_st stStore;
  dao_state_cache_st stCache;
};

static uint32 dao__role_bit(dm_in dao_role_et eRole)
{
  return (1u << (unsigned)eRole);
}

#define R_P (1u << (unsigned)DAO_ROLE_POST)
#define R_Q (1u << (unsigned)DAO_ROLE_QC)
#define R_D (1u << (unsigned)DAO_ROLE_DIRECTOR)
#define R_U (1u << (unsigned)DAO_ROLE_USER)
#define R_M (1u << (unsigned)DAO_ROLE_MEASURE)
#define R_ALL (R_P | R_Q | R_D | R_U | R_M)
#define R_WORKERS (R_P | R_Q | R_D | R_U)
#define R_NOT_POST (R_Q | R_D | R_U | R_M)

/* ==========================================================================
 * 44 有效工具表 + 1 冻结兼容工具 dao_present（严禁列入 dao_import）
 * ========================================================================== */

static const dao_tool_param_st s_astPStart[] = {
    {"episode", "string", DM_TRUE, "episode"},
    {"subtask", "string", DM_TRUE, "subtask"},
    {"goal", "string", DM_TRUE, "goal"},
    {"kind", "string", DM_TRUE, "固定/创新"},
    {"domain", "string", DM_FALSE, "用/体"},
    {"stage", "string", DM_FALSE, "stage"},
    {"flow", "string", DM_FALSE, "逐层"},
    {"rework_of", "string", DM_FALSE, "rework source task"},
    {"escalation_ref", "string", DM_FALSE,
     "settled decision ID (S-*) authorizing post-escalation rework after max_rework_rounds"},
    {"auto_reuse", "boolean", DM_FALSE, "auto reuse last chain"},
    {"unlock_reason", "string", DM_FALSE, "unlock reason for lock point"},
    {"impact_scope", "string", DM_FALSE, "impact scope for lock point"},
    {"model", "string", DM_FALSE, "optional LLM model name"},
    {"transcript", "string", DM_FALSE, "optional transcript jsonl or probe adapter json path"},
    {"conversation_id", "string", DM_FALSE, "optional conversation/session id for probing"},
    {"host", "string", DM_FALSE, "optional host hint (antigravity/codex/opencode)"},
    {"orchestrator", "string", DM_FALSE, "optional outer orchestrator hint (botflow/none)"},
    {"design_artifacts", "array", DM_FALSE,
     "design artifact file paths (required when stage matches gate.require_artifacts_stages)"},
    {"scale", "string", DM_FALSE, "task scale: small|medium|large (default medium)"},
    {"parent_task", "string", DM_FALSE,
     "optional parent task ID for vertical scale inheritance (DAO-119)"},
    {"expected_scale", "string", DM_FALSE,
     "optional dispatched contract scale: small|medium|large (DAO-119)"},
    {"scale_override_ref", "string", DM_FALSE,
     "optional director/user settled S-* authorizing scale downgrade (DAO-119)"},
    {"lane", "string", DM_FALSE, "execution lane: standard|light (default standard; incompatible with scale=large)"},
    {"design_review_ref", "string", DM_FALSE,
     "passing review ID (R-*) or non-empty review report file path when stage matches gate.require_design_review_stages"},
    {"brief_design", "string", DM_FALSE,
     "brief design note (>= 12 UTF-8 chars after trim, allowed when scale=small)"},
    {"handover", "boolean", DM_FALSE, "true to allow starting a red-zone handover task"},
    {"compact_count", "integer", DM_FALSE,
     "optional explicit cumulative compaction count for red-zone start gate"},
    {"work_class", "string", DM_FALSE,
     "explicit deterministic task class: coding|readonly|closure|rc_cut|p0_hotfix (DAO-144)"},
    {"actor_tier", "string", DM_FALSE,
     "explicit actor hierarchy tier: director|foreman|worker (DAO-144)"},
    {"work_cwd", "string", DM_FALSE,
     "optional working directory for resolving relative design_artifacts"}};

static const dao_tool_param_st s_astPMarkTryNew[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"try_new", "boolean", DM_FALSE, "true to enable, false to cancel"},
    {"note", "string", DM_FALSE, "note"}};

static const dao_tool_param_st s_astPStatus[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"brief", "boolean", DM_FALSE, "return <=3KiB compact recovery brief"},
    {"state_file", "string", DM_FALSE, "optional state file path for brief excerpt"},
    {"roster_file", "string", DM_FALSE, "optional roster file path pointer"},
    {"transcript", "string", DM_FALSE, "optional transcript jsonl or probe adapter json path"},
    {"conversation_id", "string", DM_FALSE, "optional conversation/session id for probing"},
    {"host", "string", DM_FALSE, "optional host hint (antigravity/codex/opencode)"},
    {"orchestrator", "string", DM_FALSE, "optional outer orchestrator hint (botflow/none)"}};

static const dao_tool_param_st s_astPIdReq[] = {{"id", "string", DM_TRUE, "card id"},
                                                {"task", "string", DM_FALSE, "task id"}};

static const dao_tool_param_st s_astPView[] = {
    {"id", "string", DM_TRUE, "card id"},
    {"task", "string", DM_FALSE, "task id"},
    {"sections", "array", DM_FALSE, "extra sections"},
    {"full", "boolean", DM_FALSE,
     "默认剥离 Mermaid 图省 token，传 true 返回含 Mermaid 完整原文"},
    {"expand_must", "boolean", DM_FALSE, "expand must_read cards 1 level (12KB cap)"}};

static const dao_tool_param_st s_astPCompare[] = {{"ids", "array", DM_TRUE, "card ids"},
                                                  {"task", "string", DM_FALSE, "task id"}};

static const dao_tool_param_st s_astPSearch[] = {
    {"query", "string", DM_TRUE, "search query"},
    {"task", "string", DM_FALSE, "task id"},
    {"layer", "string", DM_FALSE, "layer"},
    {"domain", "string", DM_FALSE, "domain"},
    {"order", "string", DM_FALSE, "智能推荐/匹配度优先"},
    {"include_candidates", "boolean", DM_FALSE, "include candidate cards"},
    {"include_weak", "boolean", DM_FALSE, "include weak cards"},
    {"limit", "integer", DM_FALSE, "limit"},
    {"state", "string", DM_FALSE, "grade state filter"},
    {"subtask", "string", DM_FALSE, "subtask name"},
    {"all_roles", "boolean", DM_FALSE, "bypass roles filter (escape hatch)"},
    {"pack", "string", DM_FALSE, "3x3 preference pack id for pin_cards boost"},
    {"anchor", "string", DM_FALSE, "anchor dao card id to restrict descendant tree"}};

static const dao_tool_param_st s_astPSelect[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"card", "string", DM_FALSE, "single card id"},
    {"cards", "array", DM_FALSE, "card id list"},
    {"preconditions", "array", DM_FALSE, "precondition indices"},
    {"reason", "string", DM_FALSE, "reason"},
    {"expected", "string", DM_FALSE, "expected"},
    {"rejected", "object", DM_FALSE, "rejected cards map"},
    {"via", "array", DM_FALSE, "explicit parent chain"}};

static const dao_tool_param_st s_astPSelectChain[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"cards", "array", DM_TRUE, "1..8 card ids in top-down order (道→法→术→器)"},
    {"preconditions", "array", DM_FALSE, "precondition indices"},
    {"reason", "string", DM_FALSE, "reason"},
    {"expected", "string", DM_FALSE, "expected"}};

static const dao_tool_param_st s_astPBatchDraft[] = {
    {"from_git", "string", DM_FALSE, "git ref to collect changed markdown cards (e.g. HEAD~1)"},
    {"files", "array", DM_FALSE, "explicit relative file paths"},
    {"cards", "array", DM_FALSE, "explicit card ids"},
    {"what", "string", DM_TRUE, "batch change summary"},
    {"root_cause", "string", DM_FALSE, "optional batch change root cause"},
    {"episode", "string", DM_FALSE, "optional episode tag"},
    {"change", "string", DM_FALSE, "措辞/实质"},
    {"level", "string", DM_FALSE, "小/中/严重"},
    {"domain", "string", DM_FALSE, "用/体"},
    {"from_task", "string", DM_FALSE, "optional source task id"}};

static const dao_tool_param_st s_astPSkip[] = {{"task", "string", DM_FALSE, "task id"},
                                               {"reason", "string", DM_TRUE, "skip reason"},
                                               {"layer", "string", DM_FALSE, "current layer"}};

static const dao_tool_param_st s_astPBack[] = {{"task", "string", DM_FALSE, "task id"},
                                               {"layer", "string", DM_FALSE, "target layer"},
                                               {"card", "string", DM_FALSE, "single card id"},
                                               {"cards", "array", DM_FALSE, "card ids"},
                                               {"reason", "string", DM_FALSE, "reason"}};

static const dao_tool_param_st s_astPReuse[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"reason", "string", DM_TRUE, "reuse reason"},
    {"from_task", "string", DM_FALSE, "source task id"}};

static const dao_tool_param_st s_astPNocard[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"rejected", "object", DM_TRUE, "rejected top cards"},
    {"layer", "string", DM_FALSE, "layer (术/器)"}};

static const dao_tool_param_st s_astPGap[] = {
    {"kind", "string", DM_FALSE, "缺卡/能力缺口"},
    {"task", "string", DM_FALSE, "task id"},
    {"layer", "string", DM_FALSE, "layer"},
    {"goal", "string", DM_FALSE, "gap goal"},
    {"card", "string", DM_FALSE, "card id"},
    {"step", "string", DM_FALSE, "step"},
    {"note", "string", DM_FALSE, "note"},
    {"source_chat", "string", DM_FALSE, "proposal source chat name or id"},
    {"evidence", "string", DM_FALSE, "first-hand field evidence"},
    {"boundary", "string", DM_FALSE, "non-applicable boundary (anti one-size-fits-all)"},
    {"user_quotes", "string", DM_FALSE,
     "verbatim user quotes (<=1500 UTF-8 chars, [REDACTED]) or N/A for pure technical discovery"},
    {"anti_overfit", "object", DM_FALSE,
     "structured anti-overfit check for new hard gates (problem_class/applicable_slots/invariant_vs_adaptation/false_positive_and_evasion_pair)"},
    {"strict_gate_proposal", "boolean", DM_FALSE,
     "opt-in hard block when anti_overfit fields are missing"}};

static const dao_tool_param_st s_astPResolveGap[] = {
    {"gap", "string", DM_TRUE, "gap id (e.g. G0418-123456-HOST)"},
    {"resolution", "string", DM_TRUE, "已落地|已合并|不采纳|重复"},
    {"reason", "string", DM_TRUE, "closure reason (>= 2 UTF-8 chars)"},
    {"commit", "string", DM_FALSE, "optional commit sha"},
    {"issue", "string", DM_FALSE, "optional issue id (e.g. DAO-065)"},
    {"u4b", "string", DM_FALSE,
     "PASS|SKIP_CLOSED|SKIP_USER (required when source_chat is set and resolution=已落地)"},
    {"u4b_note", "string", DM_FALSE,
     "U4b review summary or user waiver note (>= 2 UTF-8 chars when u4b required)"}};

static const dao_tool_param_st s_astPBackfill[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"achieved", "string", DM_TRUE, "达到/部分/没达到"},
    {"result", "string", DM_TRUE, "result summary"},
    {"evidence", "array", DM_TRUE,
     "existing evidence file paths (use gate_evidence/waive for card gates)"},
    {"gate_evidence", "object", DM_FALSE, "gate id -> evidence text map"},
    {"waive", "object", DM_FALSE, "gate id -> waive reason map"},
    {"waive_approval", "object", DM_FALSE, "strict gate id -> approved judgment id map"},
    {"effect", "integer", DM_TRUE, "effect score 1-5"},
    {"checklist", "object", DM_TRUE, "checked checklist items per card"},
    {"not_applicable", "object", DM_FALSE,
     "explicitly N/A checklist items per card (never hide untested items)"},
    {"problem", "object", DM_FALSE, "required when effect <= 3"},
    {"problems", "array", DM_FALSE, "array of structured problem reports (DAO-080)"},
    {"usage", "object", DM_FALSE, "optional usage object (tokens/cost_usd/seconds/turns)"},
    {"coverage", "string", DM_FALSE, "completed/total scope ratio, e.g. 6/40 or 40/40"},
    {"tier", "string", DM_FALSE, "verification tier: L1|L2|L3|L3-script|L3-live"},
    {"doubles", "string", DM_FALSE, "test doubles used: none|loopback|mock|partial"}};

static const dao_tool_param_st s_astPFinish[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"outputs", "array", DM_FALSE, "output file paths or objects"},
    {"no_output_reason", "string", DM_FALSE, "reason when no file output"},
    {"exit_code", "integer", DM_FALSE, "fixed-flow one-step exit code"},
    {"achieved", "string", DM_FALSE, "one-step backfill achieved"},
    {"result", "string", DM_FALSE, "one-step backfill result"},
    {"effect", "integer", DM_FALSE, "one-step backfill effect 1-5"},
    {"checklist", "object", DM_FALSE, "one-step backfill checklist"},
    {"not_applicable", "object", DM_FALSE,
     "one-step backfill N/A checklist items per card (never hide untested items)"},
    {"evidence", "array", DM_FALSE,
     "one-step backfill evidence file paths (CLI also accepts gate object; MCP use "
     "gate_evidence/waive)"},
    {"gate_evidence", "object", DM_FALSE, "gate id -> evidence text map"},
    {"waive", "object", DM_FALSE, "gate id -> waive reason map"},
    {"waive_approval", "object", DM_FALSE, "strict gate id -> approved judgment id map"},
    {"quick", "boolean", DM_FALSE, "fixed-flow quick finish (auto achieved=达到, effect=5)"},
    {"model", "string", DM_FALSE, "optional LLM model name"},
    {"transcript", "string", DM_FALSE, "optional transcript jsonl or probe adapter json path"},
    {"conversation_id", "string", DM_FALSE, "optional conversation/session id for probing"},
    {"host", "string", DM_FALSE, "optional host hint (antigravity/codex/opencode)"},
    {"orchestrator", "string", DM_FALSE, "optional outer orchestrator hint (botflow/none)"},
    {"work_cwd", "string", DM_FALSE, "optional working repo dir for git diff reconciliation"},
    {"problem", "object", DM_FALSE, "one-step backfill problem"},
    {"problems", "array", DM_FALSE, "one-step backfill array of structured problem reports (DAO-080)"},
    {"usage", "object", DM_FALSE, "optional usage object (tokens/cost_usd/seconds/turns)"},
    {"coverage", "string", DM_FALSE, "completed/total scope ratio, e.g. 6/40 or 40/40"},
    {"tier", "string", DM_FALSE, "verification tier: L1|L2|L3|L3-script|L3-live"},
    {"doubles", "string", DM_FALSE, "test doubles used: none|loopback|mock|partial"},
    {"escalation_ref", "string", DM_FALSE,
     "settled decision ID (S-*) authorizing post-escalation rework after max_rework_rounds"}};

static const dao_tool_param_st s_astPAbandon[] = {{"task", "string", DM_FALSE, "task id"},
                                                  {"reason", "string", DM_TRUE, "abandon reason"}};

static const dao_tool_param_st s_astPWait[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"upstream", "string", DM_TRUE, "upstream dependency"},
    {"note", "string", DM_FALSE, "note"}};

static const dao_tool_param_st s_astPUsage[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"tokens", "number", DM_FALSE, "token usage"},
    {"cost_usd", "number", DM_FALSE, "cost in USD"},
    {"seconds", "number", DM_FALSE, "duration seconds"},
    {"current_context", "integer", DM_FALSE, "current live uncompressed context tokens"},
    {"peak_context", "integer", DM_FALSE, "peak context tokens"},
    {"compact_count", "integer", DM_FALSE, "context compaction count"},
    {"turns", "integer", DM_FALSE, "turn count"},
    {"session_id", "string", DM_FALSE, "session id"},
    {"transcript", "string", DM_FALSE, "optional transcript jsonl or probe adapter json path"},
    {"conversation_id", "string", DM_FALSE, "optional conversation/session id for probing"},
    {"host", "string", DM_FALSE, "optional host hint (antigravity/codex/opencode)"},
    {"orchestrator", "string", DM_FALSE, "optional outer orchestrator hint (botflow/none)"},
    {"add", "boolean", DM_FALSE, "accumulate instead of overwrite"}};

static const dao_tool_param_st s_astPTrace[] = {{"task", "string", DM_FALSE, "task id"},
                                                {"output", "string", DM_FALSE, "output path"},
                                                {"time", "string", DM_FALSE, "timestamp"},
                                                {"episode", "string", DM_FALSE, "episode"}};

static const dao_tool_param_st s_astPReview[] = {
    {"task", "string", DM_FALSE, "task id"},
    {"output", "string", DM_FALSE, "output path"},
    {"verdict", "string", DM_TRUE, "通过/退回/好用/要补/不能用/肯定/问题"},
    {"rating", "integer", DM_FALSE, "1-5 rating"},
    {"severe", "boolean", DM_FALSE, "severe flag"},
    {"bottom_line_hit", "boolean", DM_FALSE,
     "explicit bottom-line violation flag replacing free-text note/phenomenon strstr (DAO-144)"},
    {"prior_p0_closed", "boolean", DM_FALSE,
     "QC-only attestation that all prior-round P0 root causes are closed and current P0s are distinct new root causes (DAO-136)"},
    {"note", "string", DM_FALSE, "note"},
    {"tolerance_ref", "string", DM_FALSE,
     "settled decision ID (S-*) for explicit non-P0 tolerance pass (DAO-127)"},
    {"problem", "object", DM_FALSE,
     "problem report ({phenomenon,reason,level:P0/P1/P2|answers,root_cause_key,card:<card_id>|none}; "
     "use card:\"none\" for pure impl/code bug, 0 card penalty, 0 judgment)"},
    {"problems", "array", DM_FALSE,
     "array of structured problem reports with explicit level/answers, optional root_cause_key & "
     "card:<card_id>|none (\"none\" for pure impl/code bug, 0 card penalty, 0 judgment)"}};

static const dao_tool_param_st s_astPJudgments[] = {
    {"kind", "string", DM_FALSE, "judgment kind filter"},
    {"all", "boolean", DM_FALSE, "include judged items"}};

static const dao_tool_param_st s_astPJudge[] = {
    {"judgment", "string", DM_FALSE, "J-.../P-.../trg:.../G... (mutually exclusive with batch_filter)"},
    {"batch_filter", "string", DM_FALSE,
     "director/user batch close filter: unmatched_attr (alias: no_match)"},
    {"verdict", "string", DM_FALSE,
     "batch shortcut verdict: none/impl_bug/off_script (maps to {reason:没照卡做,card:null})"},
    {"dry_run", "boolean", DM_FALSE, "preview matched items without writing (default true)"},
    {"limit", "integer", DM_FALSE, "optional max items to close in batch mode"},
    {"answer", "object", DM_FALSE, "answer object"},
    {"note", "string", DM_FALSE, "note (required >= 4 chars when batch dry_run=false)"}};

static const dao_tool_param_st s_astPDraft[] = {
    {"kind", "string", DM_TRUE, "新卡/改卡/退役/合并/替换/改配置"},
    {"card", "string", DM_FALSE, "card id"},
    {"cards", "array", DM_FALSE, "cards for merge"},
    {"layer", "string", DM_FALSE, "layer (道/法/术/器/势)"},
    {"level", "string", DM_FALSE, "小/中/严重"},
    {"episode", "string", DM_FALSE, "episode"},
    {"gap", "string", DM_FALSE, "related gap id"},
    {"problems", "array", DM_FALSE, "related problem ids"},
    {"content", "string", DM_FALSE, "card markdown"},
    {"config", "string", DM_FALSE, "config toml"},
    {"change", "string", DM_FALSE, "措辞/实质"},
    {"what", "string", DM_FALSE, "change summary"},
    {"root_cause", "string", DM_FALSE, "root cause analysis"},
    {"observe", "string", DM_FALSE, "observation criteria after change"},
    {"positive", "string", DM_FALSE, "positive signal proving change works"},
    {"negative", "string", DM_FALSE, "negative signal indicating regression"},
    {"guardrail", "string", DM_FALSE, "guardrail / anti-regression boundary"},
    {"from_user_words", "boolean", DM_FALSE, "whether draft comes directly from user words"},
    {"restatement", "object", DM_FALSE,
     "four-column restatement object (bounds/context/judge/number_kind)"},
    {"from_task", "string", DM_FALSE, "optional source task id"},
    {"domain", "string", DM_FALSE, "用/体（加锁期仅放行用域 private）"},
    {"visibility", "string", DM_FALSE, "public/protected/private（加锁期仅放行 private）"},
    {"evidence_moment", "string", DM_FALSE, "本次改卡对应的真实执行轨迹步骤/时刻举证"},
    {"attribution_clarity", "string", DM_FALSE,
     "归因清晰度：isolated（单变量清晰）/ confounded（多变量混杂不可归因，道/法层硬拦截）"},
    {"anti_overfit", "object", DM_FALSE,
     "structured anti-overfit check for dao/fa rules or gate-adding drafts"},
    {"strict_gate_proposal", "boolean", DM_FALSE,
     "opt-in hard block when anti_overfit fields are missing"}};

static const dao_tool_param_st s_astPVoidDraft[] = {{"draft", "string", DM_TRUE, "draft id"},
                                                    {"reason", "string", DM_TRUE, "void reason"}};

static const dao_tool_param_st s_astPDrafts[] = {
    {"draft", "string", DM_FALSE, "draft id"},
    {"all", "boolean", DM_FALSE, "include finished drafts"}};

static const dao_tool_param_st s_astPQueue[] = {
    {"section", "string", DM_FALSE, "queue section"},
    {"page", "integer", DM_FALSE, "page number"},
    {"page_size", "integer", DM_FALSE, "page size"},
    {"include_quiet", "boolean", DM_FALSE, "include quiet trigger items when section=triggers"},
    {"all", "boolean", DM_FALSE, "return full queue"},
    {"all_flows", "boolean", DM_FALSE, "scan ti + all yong/* flows (read-only)"}};

static const dao_tool_param_st s_astPApprove[] = {
    {"draft", "string", DM_TRUE, "draft id"},
    {"decision", "string", DM_TRUE, "批准/驳回/定等级"},
    {"level", "string", DM_FALSE, "小/中/严重"},
    {"review_ref", "string", DM_FALSE, "prior QC review/audit reference (required for substantive/ti/batch)"},
    {"note", "string", DM_FALSE, "note"}};

static const dao_tool_param_st s_astPWrite[] = {
    {"draft", "string", DM_TRUE, "draft id"},
    {"repair", "boolean", DM_FALSE, "repair ledger only"},
    {"sync_only", "boolean", DM_FALSE, "verify disk fingerprints & sync batch draft ledger only"}};

static const dao_tool_param_st s_astPUserEdit[] = {
    {"action", "string", DM_TRUE, "绑定/解绑/退役/补写"},
    {"card", "string", DM_FALSE, "card id"},
    {"parent", "string", DM_FALSE, "parent card id"},
    {"note", "string", DM_FALSE, "note"},
    {"preview", "boolean", DM_FALSE, "preview only"}};

static const dao_tool_param_st s_astPRequestCard[] = {
    {"layer", "string", DM_TRUE, "道/法/术/器/势"},   {"title", "string", DM_TRUE, "card title"},
    {"parent", "string", DM_FALSE, "parent card id"}, {"use_when", "string", DM_FALSE, "use_when"},
    {"not_when", "string", DM_FALSE, "not_when"},     {"id", "string", DM_FALSE, "card id"},
    {"domain", "string", DM_FALSE, "用/体"}};

static const dao_tool_param_st s_astPReport[] = {
    {"kind", "string", DM_TRUE,
     "变更/总账/漏填/不再过问/自动处理/体卡统计/交付体征(delivery_brief)/卡库体检(card_health)/自查体检(self_audit)"},
    {"episode", "string", DM_FALSE, "episode"},
    {"window_hours", "integer", DM_FALSE, "self_audit rolling window hours (default 168)"},
    {"all_flows", "boolean", DM_FALSE, "scan ti + all yong/* flows for self_audit"}};

static const dao_tool_param_st s_astPExport[] = {{"episode", "string", DM_TRUE, "episode"},
                                                 {"role", "string", DM_FALSE, "role"},
                                                 {"format", "string", DM_FALSE, "md/html"}};

static const dao_tool_param_st s_astPSettledQ[] = {
    {"query", "string", DM_FALSE, "query"},
    {"task", "string", DM_FALSE, "task id"},
    {"episode", "string", DM_FALSE, "episode"},
    {"all", "boolean", DM_FALSE, "include withdrawn"}};

static const dao_tool_param_st s_astPSettled[] = {
    {"action", "string", DM_TRUE, "记录/自动处理/撤回/收窄"},
    {"settled", "string", DM_FALSE, "settled id"},
    {"content", "string", DM_FALSE, "content"},
    {"scope", "string", DM_FALSE, "本期/栏目/全局"},
    {"scope_value", "string", DM_FALSE, "episode or column"},
    {"what", "string", DM_FALSE, "auto-handled summary"},
    {"episode", "string", DM_FALSE, "episode"},
    {"note", "string", DM_FALSE, "note"}};

static const dao_tool_param_st s_astPCards[] = {{"layer", "string", DM_FALSE, "layer"},
                                                {"domain", "string", DM_FALSE, "domain"},
                                                {"state", "string", DM_FALSE, "grade state"},
                                                {"query", "string", DM_FALSE, "title/id filter"}};

static const dao_tool_param_st s_astPProblems[] = {{"card", "string", DM_FALSE, "card id"},
                                                   {"status", "string", DM_FALSE, "status filter"}};

static const dao_tool_param_st s_astPReplay[] = {
    {"config", "string", DM_TRUE, "config TOML text or file path"}};

static const dao_tool_param_st s_astPCheck[] = {
    {"all", "boolean", DM_FALSE, "include import_todo issues"}};

static const dao_tool_param_st s_astPModelStats[] = {
    {"model", "string", DM_FALSE, "filter by model name"},
    {"role", "string", DM_FALSE, "filter by role/post name"}};

#define DAO_ARR_LEN(a) (sizeof(a) / sizeof((a)[0]))

static const dao_tool_spec_st s_astTools[] = {
    {"dao_start_task",
     "开启新小任务并建立账本会话，返回 task ID 与前置提醒。关键入参：episode/subtask/goal/"
     "kind（固定或创新），可选 stage/model/flow（逐层）。仅做只读查卡或看队列时不要开任务。",
     R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPStart, DAO_ARR_LEN(s_astPStart)},
    {"dao_mark_try_new", "标记试新卡", R_D | R_U, DM_TRUE, DM_FALSE, DM_TRUE, s_astPMarkTryNew,
     DAO_ARR_LEN(s_astPMarkTryNew)},
    {"dao_search",
     "按关键词检索卡片并返回匹配度、历史评分与岗位过滤结果（自动按当前岗位 roles 过滤）。"
     "关键入参：query，可选 layer/task/pack/anchor/all_roles。已知卡 ID 看正文请直接用 "
     "dao_view，阴类固定链直接用 dao_select_chain。",
     R_ALL, DM_FALSE, DM_FALSE, DM_FALSE, s_astPSearch, DAO_ARR_LEN(s_astPSearch)},
    {"dao_view",
     "查看单张卡片内容并在传 task 时记入 viewed 轨迹，默认剥离 Mermaid 图省 token。"
     "关键入参：id，可选 task/sections/full（true 返回含 Mermaid 完整原文）/expand_must。"
     "不知卡 ID 需按关键词找卡时请先用 dao_search。",
     R_ALL, DM_FALSE, DM_FALSE, DM_FALSE, s_astPView, DAO_ARR_LEN(s_astPView)},
    {"dao_compare", "对比卡片", R_ALL, DM_FALSE, DM_FALSE, DM_FALSE, s_astPCompare,
     DAO_ARR_LEN(s_astPCompare)},
    {"dao_preview", "预览下挂", R_ALL, DM_FALSE, DM_FALSE, DM_FALSE, s_astPIdReq,
     DAO_ARR_LEN(s_astPIdReq)},
    {"dao_select",
     "为当前任务逐层选定单张或少量卡片并校验前提条件与父子继承链。关键入参：task、card/cards，"
     "可选 preconditions/reason/expected/rejected。阴类固定多卡优先用 dao_select_chain 一次选齐。",
     R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPSelect, DAO_ARR_LEN(s_astPSelect)},
    {"dao_select_chain",
     "按道→法→术→器自上而下顺序一次原子选齐 1–8 张卡链，自动校验血统与前提条件。"
     "关键入参：task、cards（数组），可选 preconditions/reason/expected。阳类需先探索比较再定卡时，"
     "请先用 dao_search -> dao_view -> dao_select。",
     R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPSelectChain, DAO_ARR_LEN(s_astPSelectChain)},
    {"dao_skip", "跳层", R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPSkip,
     DAO_ARR_LEN(s_astPSkip)},
    {"dao_back", "换卡回退", R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPBack,
     DAO_ARR_LEN(s_astPBack)},
    {"dao_reuse", "沿用上次链", R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPReuse,
     DAO_ARR_LEN(s_astPReuse)},
    {"dao_nocard", "申请无卡执行", R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPNocard,
     DAO_ARR_LEN(s_astPNocard)},
    {"dao_report_gap", "登记缺卡/能力缺口", R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPGap,
     DAO_ARR_LEN(s_astPGap)},
    {"dao_resolve_gap",
     "销账关闭缺卡或能力缺口提案并写入所属流审计记录（不传 target_flow 自动跨流定位）。"
     "关键入参：gap、resolution（已落地/已合并/不采纳/重复）、reason，可选 commit/issue/target_flow；"
     "带 source_chat 且 resolution=已落地时必附 u4b（PASS/SKIP_CLOSED/SKIP_USER）与 u4b_note。",
     R_D | R_U, DM_TRUE, DM_FALSE, DM_TRUE, s_astPResolveGap, DAO_ARR_LEN(s_astPResolveGap)},
    {"dao_backfill",
     "仅兼容旧回填，新任务一律用一步 dao_finish。单独补录实跑效果、清单勾选与门禁证据；"
     "常规新任务请直接用 dao_finish 一次完成回填与交账。",
     R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPBackfill, DAO_ARR_LEN(s_astPBackfill)},
    {"dao_finish",
     "一步收尾交回任务产出，合并回填结果、门禁举证、两块水位采集与 git diff 轨迹对账。"
     "关键入参：task、outputs 或 no_output_reason，可选 quick/achieved/effect/gate_evidence。"
     "等上游请用 dao_wait，中途放弃请用 dao_abandon。",
     R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPFinish, DAO_ARR_LEN(s_astPFinish)},
    {"dao_abandon", "放弃小任务", R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPAbandon,
     DAO_ARR_LEN(s_astPAbandon)},
    {"dao_wait", "等上游挂起", R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPWait,
     DAO_ARR_LEN(s_astPWait)},
    {"dao_usage",
     "回报任务用量并刷新两块上下文水位表（实时对话量 + 累计压缩次数，指导换班）。"
     "关键入参：task，可选 transcript/conversation_id/host 自动探测或手动填水位字段。"
     "收尾交账时 dao_finish 会自动采集，无需重复补报。",
     R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPUsage, DAO_ARR_LEN(s_astPUsage)},
    {"dao_status", "查询任务进度", R_ALL, DM_FALSE, DM_FALSE, DM_FALSE, s_astPStatus,
     DAO_ARR_LEN(s_astPStatus)},
    {"dao_trace",
     "按任务 ID、产出路径、时间点或期次逆向溯源选卡链、卡版本快照与评价记录。"
     "关键入参：task/output/time/episode 任选其一。仅查看进行中任务状态或断点恢复摘要请用 dao_status。",
     R_ALL, DM_FALSE, DM_FALSE, DM_FALSE, s_astPTrace, DAO_ARR_LEN(s_astPTrace)},
    {"dao_review",
     "质检/总监/用户对已完成任务或产出给出验收评价与归因问题单。关键入参：task 或 output、"
     "verdict（通过/退回/好用/要补/不能用），可选 rating/severe/note/problem。"
     "审批改卡草稿请用 dao_approve，不要用 dao_review。",
     R_ALL, DM_TRUE, DM_FALSE, DM_TRUE, s_astPReview, DAO_ARR_LEN(s_astPReview)},
    {"dao_judgments", "待判断队列", R_Q | R_D | R_U, DM_FALSE, DM_FALSE, DM_FALSE, s_astPJudgments,
     DAO_ARR_LEN(s_astPJudgments)},
    {"dao_judge", "处理待判断/触发/缺口", R_Q | R_D | R_U, DM_TRUE, DM_FALSE, DM_TRUE, s_astPJudge,
     DAO_ARR_LEN(s_astPJudge)},
    {"dao_draft",
     "起草改卡或配置草稿进入审批队列（加锁期仅放行项目私有包 visibility=private；框架与公有规则缺口请走 dao_report_gap）。"
     "关键入参：kind、what、card/content/config，可选 domain/visibility/evidence_moment 与 attribution_clarity（混杂样本禁直接改道/法卡）。"
     "批量打包多卡 git 变更请用 dao_batch_draft。",
     R_WORKERS, DM_TRUE, DM_FALSE, DM_TRUE, s_astPDraft, DAO_ARR_LEN(s_astPDraft)},
    {"dao_batch_draft", "打包多卡草稿（支持 git 变更集）", R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE,
     s_astPBatchDraft, DAO_ARR_LEN(s_astPBatchDraft)},
    {"dao_void_draft", "作废草稿", R_WORKERS, DM_TRUE, DM_FALSE, DM_FALSE, s_astPVoidDraft,
     DAO_ARR_LEN(s_astPVoidDraft)},
    {"dao_drafts", "查看草稿", R_NOT_POST, DM_FALSE, DM_FALSE, DM_FALSE, s_astPDrafts,
     DAO_ARR_LEN(s_astPDrafts)},
    {"dao_queue",
     "查看待审批草稿、待判断、进化触发器、缺口与未闭环问题清单（默认返回轻量摘要并附带 1 行 "
     "card_health 体检摘要，<3 项 CLEAN_SKIP；质检仅限只读 section=gaps/缺口）。"
     "关键入参：可选 section/page/page_size/include_quiet/all/all_flows。仅查单任务进度或水位请用 dao_status。",
     R_Q | R_D | R_U, DM_FALSE, DM_FALSE, DM_FALSE, s_astPQueue, DAO_ARR_LEN(s_astPQueue)},
    {"dao_approve",
     "总监或用户审批草稿（批准/驳回/定等级），执行先审后批强门禁。关键入参：draft、decision，"
     "实质/体域/打包草稿须传 review_ref，道/法层须定 level。审批不直接写盘，批准后须另调 dao_write 落盘。",
     R_D | R_U, DM_TRUE, DM_FALSE, DM_TRUE, s_astPApprove, DAO_ARR_LEN(s_astPApprove)},
    {"dao_present", "登记呈递（冻结兼容）", R_D | R_U, DM_TRUE, DM_TRUE, DM_TRUE, NULL, 0u},
    {"dao_write",
     "将已批准草稿做全库预检后原子写卡落盘并记账，加锁期（FRAMEWORK_LOCKED）硬拦截。"
     "关键入参：draft，可选 sync_only/repair。未批准草稿禁止调用，请先走 dao_approve。",
     R_P | R_D, DM_TRUE, DM_FALSE, DM_FALSE, s_astPWrite, DAO_ARR_LEN(s_astPWrite)},
    {"dao_user_edit", "用户亲手改卡", R_U, DM_TRUE, DM_FALSE, DM_FALSE, s_astPUserEdit,
     DAO_ARR_LEN(s_astPUserEdit)},
    {"dao_request_card", "用户登记新卡需求", R_U, DM_TRUE, DM_FALSE, DM_FALSE, s_astPRequestCard,
     DAO_ARR_LEN(s_astPRequestCard)},
    {"dao_report", "生成汇报", R_Q | R_D | R_U, DM_FALSE, DM_FALSE, DM_FALSE, s_astPReport,
     DAO_ARR_LEN(s_astPReport)},
    {"dao_export", "汇出大表", R_ALL, DM_FALSE, DM_FALSE, DM_FALSE, s_astPExport,
     DAO_ARR_LEN(s_astPExport)},
    {"dao_settled_query", "查询既定事项", R_ALL, DM_FALSE, DM_FALSE, DM_FALSE, s_astPSettledQ,
     DAO_ARR_LEN(s_astPSettledQ)},
    {"dao_settled", "登记既定事项", R_ALL, DM_TRUE, DM_FALSE, DM_TRUE, s_astPSettled,
     DAO_ARR_LEN(s_astPSettled)},
    {"dao_cards", "卡片墙", R_NOT_POST, DM_FALSE, DM_FALSE, DM_FALSE, s_astPCards,
     DAO_ARR_LEN(s_astPCards)},
    {"dao_problems", "问题聚类列表", R_Q | R_D | R_U, DM_FALSE, DM_FALSE, DM_FALSE, s_astPProblems,
     DAO_ARR_LEN(s_astPProblems)},
    {"dao_replay", "配置回放重算", R_D | R_U, DM_FALSE, DM_FALSE, DM_FALSE, s_astPReplay,
     DAO_ARR_LEN(s_astPReplay)},
    {"dao_check", "卡库结构体检", R_NOT_POST, DM_FALSE, DM_FALSE, DM_FALSE, s_astPCheck,
     DAO_ARR_LEN(s_astPCheck)},
    {"dao_lock_status", "查询框架加锁状态（只读）", R_ALL, DM_FALSE, DM_FALSE, DM_FALSE, NULL, 0u},
    {"dao_model_stats", "查询模型×岗位能力体检打分表（只上报不自切）", R_ALL, DM_FALSE, DM_FALSE,
     DM_FALSE, s_astPModelStats, DAO_ARR_LEN(s_astPModelStats)},
    {"dao_tools", "列出可用工具", R_NOT_POST, DM_FALSE, DM_FALSE, DM_FALSE, NULL, 0u}};

#define DAO__TOOLS_TOTAL DAO_ARR_LEN(s_astTools)

/* ==========================================================================
 * 引擎层公共工具函数（参数、JSON、字符串、路径与卡片辅助）
 * ========================================================================== */

size_t dao_utf8_char_count(dm_in const char *pcStr)
{
  size_t uCnt = 0u;
  size_t uLen = 0u;
  size_t uPos = 0u;

  if (NULL == pcStr)
  {
    return 0u;
  }
  uLen = strlen(pcStr);
  while (uPos < uLen)
  {
    uint32 u32Cp = 0u;
    size_t uStep = dao_utf8_decode(pcStr + uPos, uLen - uPos, &u32Cp);
    uPos += (uStep > 0u) ? uStep : 1u;
    uCnt++;
  }
  return uCnt;
}

static bool_t dao__cp_is_space(dm_in uint32 u32Cp)
{
  return ((' ' == u32Cp) || ('\t' == u32Cp) || ('\r' == u32Cp) || ('\n' == u32Cp) ||
          ('\v' == u32Cp) || ('\f' == u32Cp) || (0x00A0u == u32Cp) || (0x3000u == u32Cp))
             ? DM_TRUE
             : DM_FALSE;
}

size_t dao_utf8_trimmed_char_count(dm_in const char *pcStr)
{
  size_t uLen = 0u;
  size_t uPos = 0u;
  size_t uNonSpaceSeen = 0u;
  size_t uTrimmed = 0u;
  size_t uPendingSpace = 0u;

  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    return 0u;
  }
  uLen = strlen(pcStr);
  while (uPos < uLen)
  {
    uint32 u32Cp = 0u;
    size_t uStep = dao_utf8_decode(pcStr + uPos, uLen - uPos, &u32Cp);
    uPos += (uStep > 0u) ? uStep : 1u;
    if (DM_TRUE == dao__cp_is_space(u32Cp))
    {
      if (uNonSpaceSeen > 0u)
      {
        uPendingSpace++;
      }
    }
    else
    {
      uNonSpaceSeen++;
      uTrimmed += uPendingSpace + 1u;
      uPendingSpace = 0u;
    }
  }
  return uTrimmed;
}

const char *dao_arg_opt_str(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstArgs, pcKey);

  if ((NULL == pstV) || (DAO_JSON_STR != pstV->eType))
  {
    return NULL;
  }
  return ('\0' != pstV->u.pcStr[0]) ? pstV->u.pcStr : NULL;
}

dao_err_code_et dao_arg_req_str(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey,
                                dm_in const char *pcWhat, dm_out const char **ppcOut,
                                dm_out dao_error_st *pstErr)
{
  const char *pcVal = dao_arg_opt_str(pstArgs, pcKey);

  if (NULL == pcVal)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing required argument: %s (%s)", pcKey, pcWhat);
  }
  *ppcOut = pcVal;
  return DAO_ERR_OK;
}

dao_err_code_et dao_arg_text(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey,
                             dm_in const char *pcWhat, dm_in size_t uMinChars,
                             dm_out dao_error_st *pstErr)
{
  const char *pcVal = NULL;
  dao_err_code_et eRc = dao_arg_req_str(pstArgs, pcKey, pcWhat, &pcVal, pstErr);

  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (dao_utf8_trimmed_char_count(pcVal) < uMinChars)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "%s is too short (min %zu chars)", pcWhat, uMinChars);
  }
  return DAO_ERR_OK;
}

bool_t dao_arg_has(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstArgs, pcKey);

  return ((NULL != pstV) && (DAO_JSON_NULL != pstV->eType)) ? DM_TRUE : DM_FALSE;
}

bool_t dao_arg_bool(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstArgs, pcKey);

  if (NULL == pstV)
  {
    return DM_FALSE;
  }
  if (DAO_JSON_BOOL == pstV->eType)
  {
    return pstV->u.bVal;
  }
  if (DAO_JSON_INT == pstV->eType)
  {
    return (1 == pstV->u.i64Val) ? DM_TRUE : DM_FALSE;
  }
  if (DAO_JSON_STR == pstV->eType)
  {
    return ((0 == dao_strcasecmp(pstV->u.pcStr, "true")) ||
            (0 == dao_strcasecmp(pstV->u.pcStr, "yes")) || (0 == strcmp(pstV->u.pcStr, "1")) ||
            (0 == strcmp(pstV->u.pcStr, "\xe6\x98\xaf")))
               ? DM_TRUE
               : DM_FALSE;
  }
  return DM_FALSE;
}

bool_t dao_arg_f64(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey, dm_out double *pdOut)
{
  const dao_json_st *pstV = dao_json_obj_get(pstArgs, pcKey);

  if (NULL == pstV)
  {
    return DM_FALSE;
  }
  if (DAO_JSON_NUM == pstV->eType)
  {
    *pdOut = pstV->u.dVal;
    return DM_TRUE;
  }
  if (DAO_JSON_INT == pstV->eType)
  {
    *pdOut = (double)pstV->u.i64Val;
    return DM_TRUE;
  }
  if (DAO_JSON_STR == pstV->eType)
  {
    char *pcEnd = NULL;
    double dV = strtod(pstV->u.pcStr, &pcEnd);
    if ((pcEnd != pstV->u.pcStr) && ('\0' == *pcEnd))
    {
      *pdOut = dV;
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

void dao_arg_list(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey,
                  dm_io dao_sv_st *pstOut)
{
  const dao_json_st *pstV = dao_json_obj_get(pstArgs, pcKey);
  size_t uIdx = 0u;

  if (NULL == pstV)
  {
    return;
  }
  if (DAO_JSON_ARR == pstV->eType)
  {
    for (uIdx = 0u; uIdx < pstV->u.stArr.uLen; uIdx++)
    {
      const dao_json_st *pstIt = pstV->u.stArr.ppstItems[uIdx];
      if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) && ('\0' != pstIt->u.pcStr[0]))
      {
        (void)dao_sv_push(pstOut, pstIt->u.pcStr);
      }
      else if ((NULL != pstIt) && (DAO_JSON_INT == pstIt->eType))
      {
        char acBuf[32];
        (void)snprintf(acBuf, sizeof(acBuf), "%lld", (long long)pstIt->u.i64Val);
        (void)dao_sv_push(pstOut, acBuf);
      }
    }
    return;
  }
  if ((DAO_JSON_STR == pstV->eType) && ('\0' != pstV->u.pcStr[0]))
  {
    const char *pcCur = pstV->u.pcStr;
    while ('\0' != *pcCur)
    {
      const char *pcSep = strchr(pcCur, ',');
      size_t uLen = (NULL != pcSep) ? (size_t)(pcSep - pcCur) : strlen(pcCur);
      dao_sb_st stTok;
      dao_sb_init(&stTok);
      (void)dao_sb_append_n(&stTok, pcCur, uLen);
      if (stTok.uLen > 0u)
      {
        (void)dao_sv_push(pstOut, stTok.pcData);
      }
      dao_sb_free(&stTok);
      if (NULL == pcSep)
      {
        break;
      }
      pcCur = pcSep + 1;
    }
  }
  return;
}

void dao_arg_card_map(dm_in const dao_json_st *pstArgs, dm_in const char *pcKey,
                      dm_io dao_kvlist_st *pstOut)
{
  const dao_json_st *pstV = dao_json_obj_get(pstArgs, pcKey);

  if ((NULL != pstV) && (DAO_JSON_OBJ == pstV->eType))
  {
    dao_st_kv_from_jobj(pstV, pstOut);
  }
  return;
}

void dao_jset_str(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal)
{
  (void)dao_json_obj_set(pstObj, pcKey, dao_json_new_str((NULL != pcVal) ? pcVal : ""));
  return;
}

void dao_jset_opt_str(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in const char *pcVal)
{
  (void)dao_json_obj_set(pstObj, pcKey,
                         (NULL != pcVal) ? dao_json_new_str(pcVal) : dao_json_new_null());
  return;
}

void dao_jset_int(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in int64 i64Val)
{
  (void)dao_json_obj_set(pstObj, pcKey, dao_json_new_int(i64Val));
  return;
}

void dao_jset_num(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in double dVal)
{
  (void)dao_json_obj_set(pstObj, pcKey, dao_json_new_num(dVal));
  return;
}

void dao_jset_bool(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bVal)
{
  (void)dao_json_obj_set(pstObj, pcKey, dao_json_new_bool(bVal));
  return;
}

void dao_jset_sv(dm_io dao_json_st *pstObj, dm_in const char *pcKey, dm_in const dao_sv_st *pstSv)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  if (NULL != pstSv)
  {
    for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
    {
      (void)dao_json_arr_push(pstArr, dao_json_new_str(pstSv->ppcItems[uIdx]));
    }
  }
  (void)dao_json_obj_set(pstObj, pcKey, pstArr);
  return;
}

void dao_jset_kv(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                 dm_in const dao_kvlist_st *pstKv)
{
  dao_json_st *pstMap = dao_json_new_obj();
  size_t uIdx = 0u;

  if (NULL != pstKv)
  {
    for (uIdx = 0u; uIdx < pstKv->uLen; uIdx++)
    {
      dao_jset_str(pstMap, pstKv->pstItems[uIdx].pcKey, pstKv->pstItems[uIdx].pcVal);
    }
  }
  (void)dao_json_obj_set(pstObj, pcKey, pstMap);
  return;
}

int dao_stage_rank(dm_in const char *pcStage)
{
  if ((NULL == pcStage) || (('S' != pcStage[0]) && ('s' != pcStage[0])) ||
      (0 == isdigit((unsigned char)pcStage[1])))
  {
    return 99;
  }
  return (int)strtol(pcStage + 1, NULL, 10);
}

void dao_norm_subtask_name(dm_in const char *pcName, dm_out dao_sb_st *pstOut)
{
  size_t uIdx = 0u;

  dao_sb_init(pstOut);
  if (NULL == pcName)
  {
    return;
  }
  for (uIdx = 0u; '\0' != pcName[uIdx]; uIdx++)
  {
    char cCh = pcName[uIdx];
    if (('(' == cCh) || ('\xef' == cCh))
    {
      break;
    }
    if (0 == isspace((unsigned char)cCh))
    {
      (void)dao_sb_append_ch(pstOut, (char)tolower((unsigned char)cCh));
    }
  }
  return;
}

bool_t dao_card_is_placeholder(dm_in const char *pcText)
{
  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return DM_TRUE;
  }
  return ((NULL != strstr(pcText, "\xe5\xbe\x85\xe8\xb5\xb7\xe8\x8d\x89")) ||
          (NULL != strstr(pcText, "\xe5\xbe\x85\xe6\x80\xbb\xe7\x9b\x91\xe8\xa1\xa5")))
             ? DM_TRUE
             : DM_FALSE;
}

bool_t dao_card_id_valid(dm_in const char *pcId)
{
  size_t uIdx = 0u;

  if ((NULL == pcId) || (0 == islower((unsigned char)pcId[0])))
  {
    return DM_FALSE;
  }
  for (uIdx = 1u; '\0' != pcId[uIdx]; uIdx++)
  {
    unsigned char uc = (unsigned char)pcId[uIdx];
    if ((0 == islower(uc)) && (0 == isdigit(uc)) && ('-' != uc))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

bool_t dao_card_is_v5_layout(dm_in const char *pcRoot)
{
  dao_sb_st stTi;
  dao_sb_st stYong;
  bool_t bV5 = DM_FALSE;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stTi);
  dao_sb_init(&stYong);
  (void)dao_sb_appendf(&stTi, "%s/ti", pcRoot);
  (void)dao_sb_appendf(&stYong, "%s/yong", pcRoot);
  bV5 = ((DM_TRUE == dao_plat_path_is_dir(stTi.pcData)) ||
         (DM_TRUE == dao_plat_path_is_dir(stYong.pcData)))
            ? DM_TRUE
            : DM_FALSE;
  dao_sb_free(&stTi);
  dao_sb_free(&stYong);
  return bV5;
}

void dao_card_section_text(dm_in const dao_card_st *pstCard, dm_in const char *pcHeading,
                           dm_out dao_sb_st *pstOut)
{
  const char *pcCur = NULL;
  size_t uHLen = 0u;
  bool_t bInSec = DM_FALSE;

  dao_sb_init(pstOut);
  if ((NULL == pstCard) || (NULL == pstCard->pcBody) || (NULL == pcHeading))
  {
    return;
  }
  pcCur = pstCard->pcBody;
  uHLen = strlen(pcHeading);
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    if ((uLen >= 3u) && (0 == strncmp(pcCur, "## ", 3u)))
    {
      const char *pcT = pcCur + 3;
      size_t uTLen = uLen - 3u;
      while ((uTLen > 0u) && (('\r' == pcT[uTLen - 1u]) || (' ' == pcT[uTLen - 1u])))
      {
        uTLen--;
      }
      if (DM_TRUE == bInSec)
      {
        break;
      }
      if ((uTLen == uHLen) && (0 == strncmp(pcT, pcHeading, uHLen)))
      {
        bInSec = DM_TRUE;
      }
    }
    else if (DM_TRUE == bInSec)
    {
      (void)dao_sb_append_n(pstOut, pcCur, uLen);
      (void)dao_sb_append_ch(pstOut, '\n');
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1;
  }
  return;
}

bool_t dao_card_selectable(dm_in const dao_card_st *pstCard)
{
  if (NULL == pstCard)
  {
    return DM_FALSE;
  }
  return ((DAO_LIFE_CANDIDATE != pstCard->u32Lifecycle) &&
          (DAO_LIFE_RETIRED != pstCard->u32Lifecycle))
             ? DM_TRUE
             : DM_FALSE;
}

bool_t dao_path_inside_dir(dm_in const char *pcBaseDir, dm_in const char *pcTargetPath)
{
  size_t uBLen = 0u;

  if ((NULL == pcBaseDir) || (NULL == pcTargetPath) || (NULL != strstr(pcTargetPath, "..")))
  {
    return DM_FALSE;
  }
  uBLen = strlen(pcBaseDir);
  if (0u == uBLen)
  {
    return DM_FALSE;
  }
  if (0 != dao_plat_path_ncmp(pcBaseDir, pcTargetPath, uBLen))
  {
    return DM_FALSE;
  }
  return (('/' == pcTargetPath[uBLen]) || ('\\' == pcTargetPath[uBLen]) ||
          ('\0' == pcTargetPath[uBLen]))
             ? DM_TRUE
             : DM_FALSE;
}

/* ==========================================================================
 * 单次调用上下文原语
 * ========================================================================== */

const dao_scores_st *dao_cctx_scores(dm_io dao_call_ctx_st *pstC)
{
  if (DM_FALSE == pstC->bScoresReady)
  {
    (void)dao_score_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &pstC->stScores);
    pstC->bScoresReady = DM_TRUE;
  }
  return &pstC->stScores;
}

int64 dao_cctx_now(dm_in const dao_call_ctx_st *pstC)
{
  (void)pstC;
  return dao_plat_now_ms();
}

static bool_t dao__id_taken(dm_in const dao_call_ctx_st *pstC, dm_in const char *pcId)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->stIssuedIds.uLen; uIdx++)
  {
    if (0 == strcmp(pstC->stIssuedIds.ppcItems[uIdx], pcId))
    {
      return DM_TRUE;
    }
  }
  if ((NULL != dao_state_find_task(pstC->pstState, pcId)) ||
      (NULL != dao_state_find_judgment(pstC->pstState, pcId)) ||
      (NULL != dao_state_find_draft(pstC->pstState, pcId)) ||
      (NULL != dao_state_find_gap(pstC->pstState, pcId)) ||
      (NULL != dao_state_find_settled(pstC->pstState, pcId)))
  {
    return DM_TRUE;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uReviewsLen; uIdx++)
  {
    if ((NULL != pstC->pstState->pstReviews[uIdx].pcId) &&
        (0 == strcmp(pstC->pstState->pstReviews[uIdx].pcId, pcId)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

dao_err_code_et dao_cctx_new_id(dm_io dao_call_ctx_st *pstC, dm_in const char *pcPrefix,
                                dm_out dao_sb_st *pstOutId)
{
  char acStamp[32];
  dao_sb_st stBase;
  uint32 u32Seq = 2u;
  const char *pcDev = (NULL != pstC->pstStore->pcDevice) ? pstC->pstStore->pcDevice : "local";

  if ((NULL != pstC->pcOriginDevice) && ('\0' != pstC->pcOriginDevice[0]) &&
      (0 == strcmp(pcPrefix, "G")))
  {
    pcDev = pstC->pcOriginDevice;
  }
  dao_plat_format_id_stamp(dao_cctx_now(pstC), acStamp, sizeof(acStamp));
  dao_sb_init(&stBase);
  (void)dao_sb_appendf(&stBase, "%s%s-%s", pcPrefix, acStamp, pcDev);
  dao_sb_clear(pstOutId);
  (void)dao_sb_append(pstOutId, stBase.pcData);
  while (DM_TRUE == dao__id_taken(pstC, pstOutId->pcData))
  {
    dao_sb_clear(pstOutId);
    (void)dao_sb_appendf(pstOutId, "%s-%u", stBase.pcData, (unsigned)u32Seq++);
  }
  dao_sb_free(&stBase);
  return dao_sv_push(&pstC->stIssuedIds, pstOutId->pcData);
}

dao_err_code_et dao_cctx_emit(dm_io dao_call_ctx_st *pstC, dm_in const char *pcKind,
                              dm_in const char *pcTask, dm_in const dao_json_st *pstDataObj,
                              dm_out dao_error_st *pstErr)
{
  dao_append_req_st stReq;
  dao_event_st stEv;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (DM_TRUE == pstC->bReadOnly)
  {
    return DAO_ERR_OK;
  }
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstActor = pstC->pstActor;
  stReq.pcKind = pcKind;
  stReq.pcTask = pcTask;
  stReq.pstData = pstDataObj;
  eRc = dao_records_append(pstC->pstStore, &stReq, &stEv, pstErr);
  if (DAO_ERR_OK == eRc)
  {
    dao_event_free(&stEv);
  }
  return eRc;
}

dao_err_code_et dao_cctx_resolve(dm_in const dao_call_ctx_st *pstC, dm_in const char *pcPath,
                                 dm_out dao_sb_st *pstOutAbs)
{
  dao_sb_st stCand;

  dao_sb_clear(pstOutAbs);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DAO_ERR_ARGS;
  }
  if (('/' == pcPath[0]) || ('\\' == pcPath[0]) || (('\0' != pcPath[1]) && (':' == pcPath[1])))
  {
    return dao_sb_append(pstOutAbs, pcPath);
  }
  dao_sb_init(&stCand);
  (void)dao_plat_path_join(&stCand, pstC->pcRoot, pcPath);
  if (DM_TRUE == dao_plat_path_exists(stCand.pcData))
  {
    (void)dao_sb_append(pstOutAbs, stCand.pcData);
    dao_sb_free(&stCand);
    return DAO_ERR_OK;
  }
  dao_sb_free(&stCand);
  {
    dao_sb_st stCwd;
    dao_sb_init(&stCwd);
    if (DAO_ERR_OK == dao_plat_path_getcwd(&stCwd))
    {
      (void)dao_plat_path_join(pstOutAbs, stCwd.pcData, pcPath);
    }
    else
    {
      (void)dao_plat_path_join(pstOutAbs, pstC->pcRoot, pcPath);
    }
    dao_sb_free(&stCwd);
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_cctx_fingerprint(dm_io dao_call_ctx_st *pstC, dm_in const char *pcAbsPath,
                                     dm_out char acHex13[13], dm_out dao_error_st *pstErr)
{
  const char *pcCached = dao_kv_get(&pstC->stFingerprints, pcAbsPath);
  uint8 auDigest[DM_SHA256_DIGEST_SIZE];
  char acFull65[DM_SHA256_HEX_SIZE];

  if (NULL != pcCached)
  {
    (void)snprintf(acHex13, 13u, "%.12s", pcCached);
    return DAO_ERR_OK;
  }
  if ((DM_OK != dm_sha256_file(pcAbsPath, auDigest)) ||
      (DM_OK != dm_sha256_to_hex(auDigest, acFull65, sizeof(acFull65))))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to sha256 file: %s", pcAbsPath);
  }
  (void)snprintf(acHex13, 13u, "%.12s", acFull65);
  (void)dao_kv_set(&pstC->stFingerprints, pcAbsPath, acHex13);
  return DAO_ERR_OK;
}

dao_err_code_et dao_cctx_reload_state(dm_io dao_call_ctx_st *pstC, dm_out dao_state_st *pstOutState,
                                      dm_out dao_error_st *pstErr)
{
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_err_code_et eRc = dao_records_load(pstC->pstStore, &stEvs, &stRep, pstErr);

  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_state_fold(&stEvs, pstOutState);
  dao_event_list_free(&stEvs);
  dao_load_report_free(&stRep);
  return eRc;
}

/* ==========================================================================
 * 身份规范化、工具表查询与两阶段锁外预哈希
 * ========================================================================== */

dao_err_code_et dao_actor_normalize(dm_in const dao_actor_st *pstIn, dm_out dao_actor_st *pstOut,
                                    dm_out dao_error_st *pstErr)
{
  dao_sb_st stPost;
  dao_role_et ePrefixRole = DAO_ROLE_POST;

  if (NULL == pstIn)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing actor");
  }
  (void)dao_actor_copy(pstIn, pstOut);
  if (DAO_ROLE_POST != pstOut->eRole)
  {
    return DAO_ERR_OK;
  }
  if ((NULL == pstOut->pcName) || ('\0' == pstOut->pcName[0]) ||
      (0 == strcmp(pstOut->pcName, "\xe5\xb2\x97\xe4\xbd\x8d")))
  {
    dao_actor_free(pstOut);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "post role requires valid bot name (e.g. 研发·alpha)");
  }
  dao_sb_init(&stPost);
  (void)dao_actor_post(pstOut->pcName, &stPost);
  if (DM_TRUE == dao_role_parse(stPost.pcData, &ePrefixRole))
  {
    dao_sb_free(&stPost);
    if (DAO_ROLE_QC == ePrefixRole)
    {
      pstOut->eRole = DAO_ROLE_QC;
      return DAO_ERR_OK;
    }
    dao_actor_free(pstOut);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "post name cannot start with reserved role prefix");
  }
  dao_sb_free(&stPost);
  return DAO_ERR_OK;
}

dao_err_code_et dao_actor_from(dm_in const char *pcRole, dm_in const char *pcName,
                               dm_in const char *pcPlatform, dm_out dao_actor_st *pstOut,
                               dm_out dao_error_st *pstErr)
{
  char acRoleEnv[64];
  char acNameEnv[128];
  char acPlatEnv[64];
  const char *pcR = pcRole;
  const char *pcN = pcName;
  const char *pcP = pcPlatform;
  dao_actor_st stRaw;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (((NULL == pcR) || ('\0' == pcR[0])) &&
      (DM_OK == dao_plat_getenv("DAO_ROLE", acRoleEnv, sizeof(acRoleEnv))))
  {
    pcR = acRoleEnv;
  }
  if (((NULL == pcN) || ('\0' == pcN[0])) &&
      (DM_OK == dao_plat_getenv("DAO_NAME", acNameEnv, sizeof(acNameEnv))))
  {
    pcN = acNameEnv;
  }
  if (((NULL == pcP) || ('\0' == pcP[0])) &&
      (DM_OK == dao_plat_getenv("DAO_PLATFORM", acPlatEnv, sizeof(acPlatEnv))))
  {
    pcP = acPlatEnv;
  }
  memset(&stRaw, 0, sizeof(stRaw));
  if ((NULL != pcR) && ('\0' != pcR[0]))
  {
    if (DM_FALSE == dao_role_parse(pcR, &stRaw.eRole))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown role: %s", pcR);
    }
  }
  else if ((NULL != pcN) && ('\0' != pcN[0]))
  {
    dao_sb_st stPost;
    dao_role_et ePr = DAO_ROLE_POST;
    dao_sb_init(&stPost);
    (void)dao_actor_post(pcN, &stPost);
    if (DM_TRUE == dao_role_parse(stPost.pcData, &ePr))
    {
      if ((DAO_ROLE_QC == ePr) || (DAO_ROLE_DIRECTOR == ePr))
      {
        stRaw.eRole = ePr;
      }
      else
      {
        dao_sb_free(&stPost);
        return dao_err_set(pstErr, DAO_ERR_ARGS, "role %s must be passed explicitly via --role",
                           pcN);
      }
    }
    else
    {
      stRaw.eRole = DAO_ROLE_POST;
    }
    dao_sb_free(&stPost);
  }
  else
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing actor identity (--name or --role)");
  }
  stRaw.pcName = dao_strdup_tag((NULL != pcN) ? pcN : "", DAO_MEM_TAG_SERVICE);
  stRaw.pcPlatform = dao_strdup_tag((NULL != pcP) ? pcP : "cli", DAO_MEM_TAG_SERVICE);
  eRc = dao_actor_normalize(&stRaw, pstOut, pstErr);
  dao_actor_free(&stRaw);
  return eRc;
}

size_t dao_tools_count(dm_in bool_t bIncludeFrozen)
{
  size_t uCnt = 0u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < DAO__TOOLS_TOTAL; uIdx++)
  {
    if ((DM_TRUE == bIncludeFrozen) || (DM_FALSE == s_astTools[uIdx].bFrozen))
    {
      uCnt++;
    }
  }
  return uCnt;
}

const dao_tool_spec_st *dao_tools_at(dm_in size_t uIdx)
{
  return (uIdx < DAO__TOOLS_TOTAL) ? &s_astTools[uIdx] : NULL;
}

const dao_tool_spec_st *dao_tools_find(dm_in const char *pcName)
{
  dao_sb_st stFull;
  size_t uIdx = 0u;

  if ((NULL == pcName) || ('\0' == pcName[0]))
  {
    return NULL;
  }
  dao_sb_init(&stFull);
  if ((0 != strncmp(pcName, "dao_", 4u)) && (0 != strncmp(pcName, "dao-", 4u)))
  {
    (void)dao_sb_append(&stFull, "dao_");
  }
  for (uIdx = 0u; '\0' != pcName[uIdx]; uIdx++)
  {
    (void)dao_sb_append_ch(&stFull, ('-' == pcName[uIdx]) ? '_' : pcName[uIdx]);
  }
  for (uIdx = 0u; uIdx < DAO__TOOLS_TOTAL; uIdx++)
  {
    if (0 == strcmp(s_astTools[uIdx].pcName, stFull.pcData))
    {
      dao_sb_free(&stFull);
      return &s_astTools[uIdx];
    }
  }
  dao_sb_free(&stFull);
  return NULL;
}

dao_err_code_et dao_tools_list_json(dm_in bool_t bFilterRole, dm_in dao_role_et eRole,
                                    dm_out dao_sb_st *pstOutJson)
{
  dao_json_st *pstRoot = dao_json_new_obj();
  dao_json_st *pstList = dao_json_new_arr();
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  for (uIdx = 0u; uIdx < DAO__TOOLS_TOTAL; uIdx++)
  {
    const dao_tool_spec_st *pstSp = &s_astTools[uIdx];
    dao_json_st *pstRow = NULL;
    if (DM_TRUE == pstSp->bFrozen)
    {
      continue;
    }
    if ((DM_TRUE == bFilterRole) && (0u == (pstSp->u32RoleMask & dao__role_bit(eRole))))
    {
      continue;
    }
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "name", pstSp->pcName);
    dao_jset_str(pstRow, "summary", pstSp->pcSummary);
    dao_jset_bool(pstRow, "read_only", (DM_FALSE == pstSp->bMutating) ? DM_TRUE : DM_FALSE);
    (void)dao_json_arr_push(pstList, pstRow);
  }
  dao_jset_int(pstRoot, "count", (int64)pstList->u.stArr.uLen);
  (void)dao_json_obj_set(pstRoot, "tools", pstList);
  eRc = dao_json_serialize(pstRoot, DM_FALSE, pstOutJson);
  dao_json_free(pstRoot);
  return eRc;
}

static void dao__prehash_one(dm_in const char *pcRoot, dm_in const char *pcRelOrAbs,
                             dm_io dao_kvlist_st *pstOutFps)
{
  dao_sb_st stAbs;
  char acHex65[65];
  char acShort13[13];

  if ((NULL == pcRelOrAbs) || ('\0' == pcRelOrAbs[0]))
  {
    return;
  }
  dao_sb_init(&stAbs);
  if (('/' == pcRelOrAbs[0]) || ('\\' == pcRelOrAbs[0]) ||
      (('\0' != pcRelOrAbs[1]) && (':' == pcRelOrAbs[1])))
  {
    (void)dao_sb_append(&stAbs, pcRelOrAbs);
  }
  else
  {
    (void)dao_plat_path_join(&stAbs, pcRoot, pcRelOrAbs);
    if (DM_FALSE == dao_plat_path_is_file(stAbs.pcData))
    {
      dao_sb_st stCwd;
      dao_sb_init(&stCwd);
      if (DAO_ERR_OK == dao_plat_path_getcwd(&stCwd))
      {
        dao_sb_clear(&stAbs);
        (void)dao_plat_path_join(&stAbs, stCwd.pcData, pcRelOrAbs);
      }
      dao_sb_free(&stCwd);
    }
  }
  if ((DM_TRUE == dao_plat_path_is_file(stAbs.pcData)) &&
      (NULL == dao_kv_get(pstOutFps, stAbs.pcData)))
  {
    uint8 auDigest[DM_SHA256_DIGEST_SIZE];
    if ((DM_OK == dm_sha256_file(stAbs.pcData, auDigest)) &&
        (DM_OK == dm_sha256_to_hex(auDigest, acHex65, sizeof(acHex65))))
    {
      (void)snprintf(acShort13, sizeof(acShort13), "%.12s", acHex65);
      (void)dao_kv_set(pstOutFps, stAbs.pcData, acShort13);
    }
  }
  dao_sb_free(&stAbs);
  return;
}

/* 严格两阶段锁外预哈希：在获取排他写锁前计算大文件 SHA-256 前 12 位 */
static void dao__prehash_before_lock(dm_io dao_ctx_st *pstCtx, dm_in const char *pcTool,
                                     dm_in const dao_json_st *pstArgs,
                                     dm_io dao_kvlist_st *pstOutFps)
{
  dao_sv_st stPaths;
  size_t uIdx = 0u;

  if ((0 != strcmp(pcTool, "dao_finish")) && (0 != strcmp(pcTool, "dao_backfill")) &&
      (0 != strcmp(pcTool, "dao_review")))
  {
    return;
  }
  dao_sv_init(&stPaths);
  dao_arg_list(pstArgs, "evidence", &stPaths);
  {
    const dao_json_st *pstOuts = dao_json_obj_get(pstArgs, "outputs");
    if ((NULL != pstOuts) && (DAO_JSON_ARR == pstOuts->eType))
    {
      for (uIdx = 0u; uIdx < pstOuts->u.stArr.uLen; uIdx++)
      {
        const dao_json_st *pstIt = pstOuts->u.stArr.ppstItems[uIdx];
        if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType))
        {
          (void)dao_sv_push(&stPaths, pstIt->u.pcStr);
        }
        else if ((NULL != pstIt) && (DAO_JSON_OBJ == pstIt->eType) &&
                 (NULL != dao_st_jstr(pstIt, "path")))
        {
          (void)dao_sv_push(&stPaths, dao_st_jstr(pstIt, "path"));
        }
      }
    }
  }
  if (NULL != dao_arg_opt_str(pstArgs, "output"))
  {
    (void)dao_sv_push(&stPaths, dao_arg_opt_str(pstArgs, "output"));
  }
  if (0 == strcmp(pcTool, "dao_review"))
  {
    const dao_state_st *pstCached = NULL;
    dao_error_st stIgn;
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK == dao_state_load_cached(&pstCtx->stStore, &pstCtx->stCache, &pstCached, &stIgn))
    {
      const char *pcTid = dao_arg_opt_str(pstArgs, "task");
      const dao_task_st *pstT = (NULL != pcTid) ? dao_state_find_task(pstCached, pcTid) : NULL;
      if ((NULL != pstT) && (DM_TRUE == pstT->bHasFinish))
      {
        for (uIdx = 0u; uIdx < pstT->stFinish.uOutputsLen; uIdx++)
        {
          (void)dao_sv_push(&stPaths, pstT->stFinish.pstOutputs[uIdx].pcPath);
        }
      }
    }
  }
  for (uIdx = 0u; uIdx < stPaths.uLen; uIdx++)
  {
    dao__prehash_one(pstCtx->pcRoot, stPaths.ppcItems[uIdx], pstOutFps);
  }
  dao_sv_free(&stPaths);
  return;
}

/* ==========================================================================
 * 路径解析、句柄开关与统一调度 dao_call
 * ========================================================================== */

const char *dao_default_domain_for_flow(dm_in const char *pcFlow, dm_in const char *pcDom)
{
  if ((NULL != pcDom) && ('\0' != pcDom[0]))
  {
    return pcDom;
  }
  if ((NULL != pcFlow) && (0 == strcmp(pcFlow, "ti")))
  {
    return "\xe4\xbd\x93"; /* "体" */
  }
  return "\xe7\x94\xa8"; /* "用" */
}

static bool_t dao__is_browse_event_tool(dm_in const char *pcName)
{
  if (NULL == pcName)
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(pcName, "dao_view")) || (0 == strcmp(pcName, "dao_search")) ||
          (0 == strcmp(pcName, "dao_compare")) || (0 == strcmp(pcName, "dao_preview")))
             ? DM_TRUE
             : DM_FALSE;
}

void dao_resolve_records_dir(dm_in const char *pcRoot, dm_in const dao_config_st *pstCfg,
                             dm_in const char *pcFlow, dm_out dao_sb_st *pstOut)
{
  dao_sb_init(pstOut);
  if ((DM_TRUE == dao_card_is_v5_layout(pcRoot)) && (NULL != pcFlow) && ('\0' != pcFlow[0]) &&
      (NULL != pstCfg->pcRecordsDir) && (0 == strcmp(pstCfg->pcRecordsDir, "data/records")))
  {
    if (0 == strcmp(pcFlow, "ti"))
    {
      (void)dao_sb_appendf(pstOut, "%s/ti/data/records", pcRoot);
      return;
    }
    (void)dao_sb_appendf(pstOut, "%s/yong/%s/data/records", pcRoot, pcFlow);
    return;
  }
  (void)dao_plat_path_join(pstOut, pcRoot,
                           (NULL != pstCfg->pcRecordsDir) ? pstCfg->pcRecordsDir : "data/records");
  return;
}

dao_err_code_et dao_ctx_open(dm_in const char *pcRoot, dm_in const char *pcFlow,
                             dm_out dao_ctx_st **ppstOutCtx, dm_out dao_error_st *pstErr)
{
  dao_ctx_st *pstCtx = NULL;
  dao_config_st stCfg;
  dao_sb_st stRecDir;
  dao_sb_st stDev;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_st stCanon;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]) || (NULL == ppstOutCtx))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid dao_ctx_open arguments");
  }
  *ppstOutCtx = NULL;
  dao_sb_init(&stCanon);
  if (DAO_ERR_OK == dao_plat_path_realpath(pcRoot, &stCanon))
  {
    pcRoot = stCanon.pcData;
  }
  eRc = dao_config_load(pcRoot, pcFlow, &stCfg, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stCanon);
    return eRc;
  }
  dao_resolve_records_dir(pcRoot, &stCfg, pcFlow, &stRecDir);
  dao_config_free(&stCfg);
  dao_sb_init(&stDev);
  (void)dao_records_device_name(&stDev);

  pstCtx = (dao_ctx_st *)dao_mem_calloc(1u, sizeof(dao_ctx_st), DAO_MEM_TAG_SERVICE);
  if (NULL == pstCtx)
  {
    dao_sb_free(&stCanon);
    dao_sb_free(&stRecDir);
    dao_sb_free(&stDev);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory");
  }
  pstCtx->pcRoot = dao_strdup_tag(pcRoot, DAO_MEM_TAG_SERVICE);
  dao_sb_free(&stCanon);
  pstCtx->pcFlow = ((NULL != pcFlow) && ('\0' != pcFlow[0]))
                       ? dao_strdup_tag(pcFlow, DAO_MEM_TAG_SERVICE)
                       : NULL;
  eRc = dao_records_store_init(stRecDir.pcData, stDev.pcData, &pstCtx->stStore);
  dao_sb_free(&stRecDir);
  dao_sb_free(&stDev);
  if (DAO_ERR_OK != eRc)
  {
    dao_ctx_free(pstCtx);
    return dao_err_set(pstErr, eRc, "failed to init records store");
  }
  *ppstOutCtx = pstCtx;
  return DAO_ERR_OK;
}

void dao_ctx_free(dm_io dao_ctx_st *pstCtx)
{
  if (NULL == pstCtx)
  {
    return;
  }
  dao_state_cache_free(&pstCtx->stCache);
  dao_records_store_free(&pstCtx->stStore);
  dao_mem_free(pstCtx->pcRoot);
  dao_mem_free(pstCtx->pcFlow);
  dao_mem_free(pstCtx);
  return;
}

static void dao__emit_refused(dm_io dao_record_store_st *pstStore, dm_in const dao_actor_st *pstAct,
                              dm_in const char *pcTool, dm_in const dao_error_st *pstErr)
{
  dao_json_st *pstData = dao_json_new_obj();
  dao_append_req_st stReq;
  dao_event_st stEv;
  dao_error_st stIgn;

  dao_err_clear(&stIgn);
  dao_jset_str(pstData, "tool", pcTool);
  dao_jset_str(pstData, "code", pstErr->acCode);
  dao_jset_str(pstData, "message", pstErr->acMessage);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstActor = pstAct;
  stReq.pcKind = "refused";
  stReq.pstData = pstData;
  if (DAO_ERR_OK == dao_records_append(pstStore, &stReq, &stEv, &stIgn))
  {
    dao_event_free(&stEv);
  }
  dao_json_free(pstData);
  return;
}

static void dao__emit_refused_locked(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstAct,
                                     dm_in const char *pcTool, dm_in const dao_error_st *pstErr)
{
  dao_lock_t *pstLock = NULL;
  dao_error_st stIgn;

  /* DAO-083 ISSUE-02: v5 缺 --flow 时静默跳过 refused 落盘，严禁向孤儿 <root>/data/records/ 泄漏 */
  if ((DM_TRUE == dao_card_is_v5_layout(pstCtx->pcRoot)) &&
      ((NULL == pstCtx->pcFlow) || ('\0' == pstCtx->pcFlow[0])))
  {
    return;
  }
  dao_err_clear(&stIgn);
  if (DAO_ERR_OK ==
      dao_records_lock_acquire(pstCtx->pcRoot, pstCtx->pcFlow, 300u, &pstLock, &stIgn))
  {
    dao__emit_refused(&pstCtx->stStore, pstAct, pcTool, pstErr);
    dao_records_lock_release(pstLock);
  }
  return;
}

static dao_err_code_et dao__dispatch_tool(dm_io dao_call_ctx_st *pstC, dm_in const char *pcName,
                                          dm_in const dao_json_st *pstArgs,
                                          dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  if (0 == strcmp(pcName, "dao_start_task"))
  {
    return dao_eng_start_task(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_mark_try_new"))
  {
    return dao_eng_mark_try_new(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_search"))
  {
    return dao_eng_search(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_view"))
  {
    return dao_eng_view(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_compare"))
  {
    return dao_eng_compare(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_preview"))
  {
    return dao_eng_preview(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_select"))
  {
    return dao_eng_select(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_select_chain"))
  {
    return dao_eng_select_chain(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_skip"))
  {
    return dao_eng_skip(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_back"))
  {
    return dao_eng_back(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_reuse"))
  {
    return dao_eng_reuse(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_nocard"))
  {
    return dao_eng_nocard(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_report_gap"))
  {
    return dao_eng_report_gap(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_resolve_gap"))
  {
    return dao_eng_resolve_gap(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_backfill"))
  {
    return dao_eng_backfill(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_finish"))
  {
    return dao_eng_finish(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_abandon"))
  {
    return dao_eng_abandon(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_wait"))
  {
    return dao_eng_wait(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_usage"))
  {
    return dao_eng_usage(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_status"))
  {
    return dao_eng_status(pstC, pstArgs, ppstOut, pstErr);
  }
  return DAO_ERR_NOT_FOUND;
}

static dao_err_code_et dao__dispatch_tool2(dm_io dao_call_ctx_st *pstC, dm_in const char *pcName,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_out dao_json_st **ppstOut,
                                           dm_out dao_error_st *pstErr)
{
  if (0 == strcmp(pcName, "dao_trace"))
  {
    return dao_eng_trace(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_review"))
  {
    return dao_eng_review(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_judgments"))
  {
    return dao_eng_judgments(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_judge"))
  {
    return dao_eng_judge(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_draft"))
  {
    return dao_eng_draft(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_batch_draft"))
  {
    return dao_eng_batch_draft(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_void_draft"))
  {
    return dao_eng_void_draft(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_drafts"))
  {
    return dao_eng_drafts(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_queue"))
  {
    return dao_eng_queue(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_approve"))
  {
    return dao_eng_approve(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_present"))
  {
    return dao_eng_present(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_write"))
  {
    return dao_eng_write(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_user_edit"))
  {
    return dao_eng_user_edit(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_request_card"))
  {
    return dao_eng_request_card(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_report"))
  {
    return dao_eng_report(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_export"))
  {
    return dao_eng_export(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_settled_query"))
  {
    return dao_eng_settled_query(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_settled"))
  {
    return dao_eng_settled(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_cards"))
  {
    return dao_eng_cards(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_problems"))
  {
    return dao_eng_problems(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_replay"))
  {
    return dao_eng_replay(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_check"))
  {
    return dao_eng_check(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_lock_status"))
  {
    return dao_eng_lock_status(pstC, pstArgs, ppstOut, pstErr);
  }
  if (0 == strcmp(pcName, "dao_model_stats"))
  {
    return dao_eng_model_stats(pstC, pstArgs, ppstOut, pstErr);
  }
  return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "unhandled tool: %s", pcName);
}

static dao_err_code_et dao__auth_actor(dm_in const dao_call_req_st *pstReq,
                                       dm_in const dao_tool_spec_st *pstSp,
                                       dm_in const dao_json_st *pstArgs,
                                       dm_out dao_actor_st *pstOutAct, dm_out dao_error_st *pstErr)
{
  dao_ctx_st *pstCtx = pstReq->pstCtx;
  dao_err_code_et eRc = dao_actor_normalize(pstReq->pstActor, pstOutAct, pstErr);

  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_TRUE == dao_arg_bool(pstArgs, "as_user"))
  {
    char *pcBy = NULL;
    if (DAO_ROLE_DIRECTOR != pstOutAct->eRole)
    {
      dao_actor_free(pstOutAct);
      return dao_err_set(pstErr, DAO_ERR_PERMISSION, "only director can use as_user");
    }
    pcBy = dao_strdup_tag((NULL != pstOutAct->pcName) ? pstOutAct->pcName : "", DAO_MEM_TAG_STATE);
    dao_mem_free(pstOutAct->pcName);
    pstOutAct->pcName = dao_strdup_tag("", DAO_MEM_TAG_STATE);
    pstOutAct->eRole = DAO_ROLE_USER;
    pstOutAct->bVerified = DM_FALSE;
    dao_mem_free(pstOutAct->pcRelayBy);
    pstOutAct->pcRelayBy = pcBy;
  }
  if (0u == (pstSp->u32RoleMask & dao__role_bit(pstOutAct->eRole)))
  {
    (void)dao_err_set(pstErr, DAO_ERR_PERMISSION, "role %s cannot call %s",
                      dao_role_zh(pstOutAct->eRole), pstSp->pcName);
    if (DM_TRUE == pstSp->bMutating)
    {
      dao__emit_refused_locked(pstCtx, pstOutAct, pstSp->pcName, pstErr);
    }
    dao_actor_free(pstOutAct);
    return DAO_ERR_PERMISSION;
  }
  if ((DAO_ROLE_USER == pstOutAct->eRole) && (DM_FALSE == pstOutAct->bVerified) &&
      (DM_TRUE == pstSp->bMutating))
  {
    const char *pcQuote = dao_arg_opt_str(pstArgs, "quote");
    if ((NULL == pcQuote) || (dao_utf8_trimmed_char_count(pcQuote) < 2u))
    {
      (void)dao_err_set(pstErr, DAO_ERR_PERMISSION,
                        "%s as unverified user (director relay) requires quote (>= 2 chars)",
                        pstSp->pcName);
      dao__emit_refused_locked(pstCtx, pstOutAct, pstSp->pcName, pstErr);
      dao_actor_free(pstOutAct);
      return DAO_ERR_PERMISSION;
    }
    dao_mem_free(pstOutAct->pcRelay);
    pstOutAct->pcRelay = dao_strdup_tag(pcQuote, DAO_MEM_TAG_STATE);
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_call(dm_in const dao_call_req_st *pstReq, dm_out dao_sb_st *pstOutJson,
                         dm_out dao_error_st *pstErr)
{
  const dao_tool_spec_st *pstSp = NULL;
  dao_json_st *pstArgs = NULL;
  dao_actor_st stAct;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_state_st stFreshState;
  const dao_state_st *pstStateRef = NULL;
  dao_lock_t *pstLock = NULL;
  bool_t bDeferLock = DM_FALSE;
  dao_call_ctx_st stC;
  dao_json_st *pstResObj = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_err_clear(pstErr);
  if ((NULL == pstReq) || (NULL == pstReq->pstCtx) || (NULL == pstReq->pstActor) ||
      (NULL == pstReq->pcTool) || (NULL == pstOutJson))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid dao_call arguments");
  }
  pstSp = dao_tools_find(pstReq->pcTool);
  if (NULL == pstSp)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "unknown tool: %s", pstReq->pcTool);
  }
  if ((NULL != pstReq->pcArgsJson) && ('\0' != pstReq->pcArgsJson[0]))
  {
    eRc = dao_json_parse(pstReq->pcArgsJson, &pstArgs, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    if (DAO_JSON_OBJ != pstArgs->eType)
    {
      dao_json_free(pstArgs);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "args json must be an object");
    }
  }
  else
  {
    pstArgs = dao_json_new_obj();
  }
  /* DAO-083 ISSUE-02: v5 多流仓缺 --flow 时，拦截所有写工具（除跨流 dao_resolve_gap）及带 task 的 4 浏览工具 */
  if ((DM_TRUE == dao_card_is_v5_layout(pstReq->pstCtx->pcRoot)) &&
      ((NULL == pstReq->pstCtx->pcFlow) || ('\0' == pstReq->pstCtx->pcFlow[0])))
  {
    bool_t bNeedsFlow = DM_FALSE;
    if ((DM_TRUE == pstSp->bMutating) && (0 != strcmp(pstSp->pcName, "dao_resolve_gap")))
    {
      bNeedsFlow = DM_TRUE;
    }
    else if (DM_TRUE == dao__is_browse_event_tool(pstSp->pcName))
    {
      const char *pcTaskArg = dao_arg_opt_str(pstArgs, "task");
      if ((NULL != pcTaskArg) && ('\0' != pcTaskArg[0]))
      {
        bNeedsFlow = DM_TRUE;
      }
    }
    if (DM_TRUE == bNeedsFlow)
    {
      dao_json_free(pstArgs);
      return dao_err_set(
          pstErr, DAO_ERR_ARGS,
          "v5 multi-flow repo requires --flow <ti|flow> (or DAO_FLOW) for mutating/task-scoped "
          "tool '%s'; refusing to write orphan <root>/data/records/",
          pstSp->pcName);
    }
  }
  eRc = dao__auth_actor(pstReq, pstSp, pstArgs, &stAct, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstArgs);
    return eRc;
  }
  if (0 == strcmp(pstSp->pcName, "dao_tools"))
  {
    eRc = dao_tools_list_json(DM_TRUE, stAct.eRole, pstOutJson);
    dao_actor_free(&stAct);
    dao_json_free(pstArgs);
    return eRc;
  }
  memset(&stC, 0, sizeof(stC));
  dao_sv_init(&stC.stIssuedIds);
  dao_kv_init(&stC.stFingerprints);
  /* 阶段 1: 锁外预哈希大文件 */
  dao__prehash_before_lock(pstReq->pstCtx, pstSp->pcName, pstArgs, &stC.stFingerprints);

  eRc = dao_config_load(pstReq->pstCtx->pcRoot, pstReq->pstCtx->pcFlow, &stCfg, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto cleanup_pre;
  }
  /* 阶段 2: 仅写操作获取排他文件锁（dao_resolve_gap 延迟到目标归属流再持单锁，防 AB-BA 死锁） */
  bDeferLock = (0 == strcmp(pstSp->pcName, "dao_resolve_gap")) ? DM_TRUE : DM_FALSE;
  if ((DM_TRUE == pstSp->bMutating) && (DM_FALSE == bDeferLock))
  {
    eRc = dao_records_lock_acquire(pstReq->pstCtx->pcRoot, pstReq->pstCtx->pcFlow,
                                   stCfg.u32LockStaleSecs, &pstLock, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      goto cleanup_cfg;
    }
  }
  eRc = dao_lib_load(pstReq->pstCtx->pcRoot, pstReq->pstCtx->pcFlow, &stLib, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto cleanup_lock;
  }
  memset(&stFreshState, 0, sizeof(stFreshState));
  if (DM_TRUE == pstSp->bMutating)
  {
    dao_event_list_st stEvs;
    dao_load_report_st stRep;
    eRc = dao_records_load(&pstReq->pstCtx->stStore, &stEvs, &stRep, pstErr);
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_state_fold(&stEvs, &stFreshState);
      if ((DAO_ERR_OK != eRc) && (NULL != pstErr) && ('\0' == pstErr->acMessage[0]))
      {
        (void)dao_err_set(pstErr, eRc, "failed to fold task records state");
      }
      dao_event_list_free(&stEvs);
      dao_load_report_free(&stRep);
      pstStateRef = &stFreshState;
    }
  }
  else
  {
    eRc = dao_state_load_cached(&pstReq->pstCtx->stStore, &pstReq->pstCtx->stCache, &pstStateRef,
                                pstErr);
  }
  if (DAO_ERR_OK != eRc)
  {
    goto cleanup_lib;
  }
  stC.pcRoot = pstReq->pstCtx->pcRoot;
  stC.pcFlow = pstReq->pstCtx->pcFlow;
  stC.pstCfg = &stCfg;
  stC.pstLib = &stLib;
  stC.pstStore = &pstReq->pstCtx->stStore;
  stC.pstState = pstStateRef;
  stC.pstActor = &stAct;
  stC.pcOriginDevice = pstReq->pcOriginDevice;
  /* 只读工具（排除需记录任务浏览轨迹的搜/看/对比/预览）一律强制 bReadOnly，严禁探针污染账本 */
  if ((DM_FALSE == pstSp->bMutating) && (0 != strcmp(pstSp->pcName, "dao_search")) &&
      (0 != strcmp(pstSp->pcName, "dao_view")) && (0 != strcmp(pstSp->pcName, "dao_compare")) &&
      (0 != strcmp(pstSp->pcName, "dao_preview")))
  {
    stC.bReadOnly = DM_TRUE;
  }

  eRc = dao__dispatch_tool(&stC, pstSp->pcName, pstArgs, &pstResObj, pstErr);
  if ((DAO_ERR_NOT_FOUND == eRc) && (DAO_ERR_OK == pstErr->eCode))
  {
    eRc = dao__dispatch_tool2(&stC, pstSp->pcName, pstArgs, &pstResObj, pstErr);
  }
  if ((DAO_ERR_OK != eRc) && (DM_TRUE == pstSp->bMutating) &&
      ((DAO_ERR_GATE == eRc) || (DAO_ERR_PERMISSION == eRc)))
  {
    if (DM_TRUE == bDeferLock)
    {
      dao__emit_refused_locked(pstReq->pstCtx, &stAct, pstSp->pcName, pstErr);
    }
    else
    {
      dao__emit_refused(&pstReq->pstCtx->stStore, &stAct, pstSp->pcName, pstErr);
    }
  }
  if ((DAO_ERR_OK == eRc) && (NULL != pstResObj))
  {
    eRc = dao_json_serialize(pstResObj, DM_FALSE, pstOutJson);
  }
  dao_json_free(pstResObj);
  if (DM_TRUE == stC.bScoresReady)
  {
    dao_scores_free(&stC.stScores);
  }
  if (DM_TRUE == pstSp->bMutating)
  {
    dao_state_free(&stFreshState);
  }
cleanup_lib:
  dao_lib_free(&stLib);
cleanup_lock:
  dao_records_lock_release(pstLock);
cleanup_cfg:
  dao_config_free(&stCfg);
cleanup_pre:
  dao_sv_free(&stC.stIssuedIds);
  dao_kv_free(&stC.stFingerprints);
  dao_actor_free(&stAct);
  dao_json_free(pstArgs);
  return eRc;
}

/* ==========================================================================
 * W3 HTTP /api/wall 与 /api/sheet 复用只读入口
 * ========================================================================== */

static dao_err_code_et dao__read_view_common(dm_io dao_ctx_st *pstCtx,
                                             dm_in const dao_actor_st *pstActor,
                                             dm_in const char *pcEpisode,
                                             dm_out dao_sb_st *pstOutJson,
                                             dm_out dao_error_st *pstErr)
{
  dao_actor_st stAct;
  dao_config_st stCfg;
  dao_lib_st stLib;
  const dao_state_st *pstState = NULL;
  dao_call_ctx_st stC;
  dao_json_st *pstObj = NULL;
  dao_err_code_et eRc = dao_actor_normalize(pstActor, &stAct, pstErr);

  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_config_load(pstCtx->pcRoot, pstCtx->pcFlow, &stCfg, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_actor_free(&stAct);
    return eRc;
  }
  eRc = dao_lib_load(pstCtx->pcRoot, pstCtx->pcFlow, &stLib, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_config_free(&stCfg);
    dao_actor_free(&stAct);
    return eRc;
  }
  eRc = dao_state_load_cached(&pstCtx->stStore, &pstCtx->stCache, &pstState, pstErr);
  if (DAO_ERR_OK == eRc)
  {
    memset(&stC, 0, sizeof(stC));
    stC.pcRoot = pstCtx->pcRoot;
    stC.pcFlow = pstCtx->pcFlow;
    stC.pstCfg = &stCfg;
    stC.pstLib = &stLib;
    stC.pstStore = &pstCtx->stStore;
    stC.pstState = pstState;
    stC.pstActor = &stAct;
    stC.bReadOnly = DM_TRUE;
    pstObj =
        (NULL != pcEpisode) ? dao_sheet_build_json(&stC, pcEpisode) : dao_wall_build_json(&stC);
    eRc = dao_json_serialize(pstObj, DM_FALSE, pstOutJson);
    dao_json_free(pstObj);
    if (DM_TRUE == stC.bScoresReady)
    {
      dao_scores_free(&stC.stScores);
    }
  }
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  dao_actor_free(&stAct);
  return eRc;
}

dao_err_code_et dao_wall_read(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                              dm_out dao_sb_st *pstOutJson, dm_out dao_error_st *pstErr)
{
  return dao__read_view_common(pstCtx, pstActor, NULL, pstOutJson, pstErr);
}

dao_err_code_et dao_sheet_read(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                               dm_in const char *pcEpisode, dm_out dao_sb_st *pstOutJson,
                               dm_out dao_error_st *pstErr)
{
  if ((NULL == pcEpisode) || ('\0' == pcEpisode[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing episode for sheet");
  }
  return dao__read_view_common(pstCtx, pstActor, pcEpisode, pstOutJson, pstErr);
}
