/**
 ******************************************************************************
 * @file    dao.h
 * @author  dao
 * @version 0.2.0
 * @brief   dao 体层核心引擎公开契约（零 OS 头、零 <uv.h> 泄露、参数 <= 5、C11/C++20 卫生）。
 *
 * 管什么：内存标签、错误模型、容器、JSON/TOML/配置、路径变量、卡库校验、三档开源门禁与检索接口。
 * 不管什么：具体业务流逻辑（研发三件套/制片规则）与底层 OS 句柄细节。
 * 线程约束：除显式说明外，单对象实例非线程安全，调用方须配对调用 *_free() 释放资源。
 ******************************************************************************
 */
#ifndef DAO_H
#define DAO_H

#include <dm/errno.h>
#include <dm/type.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define DAO_VERSION_STR "0.2.1"
#define DAO_MAX_EXPAND_DEPTH 8u
#define DAO_JSON_MAX_DEPTH 64u

/* ==========================================================================
 * DM SLUB 业务内存标签（独占 410..429，在 dao_mem_init 中注册）
 * ========================================================================== */

/* dao 业务内存标签枚举 */
typedef enum dao_mem_tag
{
  DAO_MEM_TAG_UTIL = 410,    /* dao_sb_st / 字符串切片 / 动态数组 */
  DAO_MEM_TAG_JSON = 411,    /* JSON DOM 节点与键串 */
  DAO_MEM_TAG_TOML = 412,    /* TOML 配置表与配置结构 */
  DAO_MEM_TAG_CARD = 413,    /* 卡库与卡片结构体 */
  DAO_MEM_TAG_STATE = 414,   /* JSONL 事件与折叠 State */
  DAO_MEM_TAG_SEARCH = 415,  /* 倒排索引 / bigram / 排序缓冲 */
  DAO_MEM_TAG_SERVICE = 416, /* 单次 dao_call 临时对象与输出 JSON */
  DAO_MEM_TAG_HTTP = 417     /* dao_serve 连接与请求缓冲 */
} dao_mem_tag_et;

/* 注册 dao 全部 SLUB 内存标签名称（幂等，建议进程启动时调用一次） */
void dao_mem_init(void);

/* ==========================================================================
 * 错误码与错误上下文（对齐 Rust DaoError.code，CLI 退 0 / 1 / 2）
 * ========================================================================== */

/* 统一错误码枚举 */
typedef enum dao_err_code
{
  DAO_ERR_OK = 0,         /* 成功 -> CLI 退出码 0 */
  DAO_ERR_ARGS = 1,       /* "args" -> CLI 退出码 1 */
  DAO_ERR_PERMISSION = 2, /* "permission" -> CLI 退出码 1 */
  DAO_ERR_GATE = 3,       /* "gate" -> CLI 退出码 1 */
  DAO_ERR_NOT_FOUND = 4,  /* "not_found" -> CLI 退出码 1 */
  DAO_ERR_CONFLICT = 5,   /* "conflict" -> CLI 退出码 1 */
  DAO_ERR_IO = 6          /* "io" -> CLI 退出码 2 */
} dao_err_code_et;

/* 统一错误对象结构体 */
typedef struct dao_error
{
  dao_err_code_et eCode; /* 机器错误码 */
  char acCode[16];       /* 字符串错误码（"args"/"gate"/"io" 等） */
  char acMessage[512];   /* 人类可读错误详情 */
  char acHint[512];      /* 可选修复提示（空串时 JSON 省略） */
} dao_error_st;

/* 清空错误结构体为 DAO_ERR_OK */
void dao_err_clear(dm_out dao_error_st *pstErr);

/* 设置错误码与格式化消息，返回 eCode */
dao_err_code_et dao_err_set(dm_out dao_error_st *pstErr, dm_in dao_err_code_et eCode,
                            dm_in const char *pcFmt, ...);

/* 为已有错误附加修复建议提示 */
void dao_err_set_hint(dm_io dao_error_st *pstErr, dm_in const char *pcHint);

/* 将错误码转为 CLI 退出码（0=成功，1=业务/参数/门禁，2=IO/系统错） */
int dao_err_exit_code(dm_in dao_err_code_et eCode);

/* ==========================================================================
 * 通用 SLUB 容器（均以 DAO_MEM_TAG_UTIL 分配，须配对 *_free）
 * ========================================================================== */

/* 可增长 NUL 结尾字符串缓冲 */
typedef struct dao_sb
{
  char *pcData; /* 堆字符串指针（可为 NULL） */
  size_t uLen;  /* 当前有效字节长度（不含 NUL） */
  size_t uCap;  /* 已分配容量字节数 */
} dao_sb_st;

/* 动态字符串数组 */
typedef struct dao_sv
{
  char **ppcItems; /* 字符串指针数组 */
  size_t uLen;     /* 当前元素数 */
  size_t uCap;     /* 已分配槽位数 */
} dao_sv_st;

/* 键值对条目 */
typedef struct dao_kv
{
  char *pcKey; /* 键字符串 */
  char *pcVal; /* 值字符串 */
} dao_kv_st;

/* 保序键值对列表 */
typedef struct dao_kvlist
{
  dao_kv_st *pstItems; /* 键值对数组 */
  size_t uLen;         /* 当前条数 */
  size_t uCap;         /* 已分配槽位数 */
} dao_kvlist_st;

/* 字符串缓冲操作 */
void dao_sb_init(dm_out dao_sb_st *pstSb);
void dao_sb_free(dm_io dao_sb_st *pstSb);
void dao_sb_clear(dm_io dao_sb_st *pstSb);
dao_err_code_et dao_sb_reserve(dm_io dao_sb_st *pstSb, dm_in size_t uExtra);
dao_err_code_et dao_sb_append_n(dm_io dao_sb_st *pstSb, dm_in const char *pcStr, dm_in size_t uLen);
dao_err_code_et dao_sb_append(dm_io dao_sb_st *pstSb, dm_in const char *pcStr);
dao_err_code_et dao_sb_append_ch(dm_io dao_sb_st *pstSb, dm_in char cCh);
dao_err_code_et dao_sb_appendf(dm_io dao_sb_st *pstSb, dm_in const char *pcFmt, ...);

/* 字符串数组操作 */
void dao_sv_init(dm_out dao_sv_st *pstSv);
void dao_sv_free(dm_io dao_sv_st *pstSv);
dao_err_code_et dao_sv_push_n(dm_io dao_sv_st *pstSv, dm_in const char *pcStr, dm_in size_t uLen);
dao_err_code_et dao_sv_push(dm_io dao_sv_st *pstSv, dm_in const char *pcStr);
bool_t dao_sv_contains(dm_in const dao_sv_st *pstSv, dm_in const char *pcStr);
void dao_sv_sort(dm_io dao_sv_st *pstSv);

/* 键值对列表操作 */
void dao_kv_init(dm_out dao_kvlist_st *pstKv);
void dao_kv_free(dm_io dao_kvlist_st *pstKv);
const char *dao_kv_get(dm_in const dao_kvlist_st *pstKv, dm_in const char *pcKey);
dao_err_code_et dao_kv_set(dm_io dao_kvlist_st *pstKv, dm_in const char *pcKey,
                           dm_in const char *pcVal);
void dao_kv_sort_by_key(dm_io dao_kvlist_st *pstKv);

/* UTF-8 与大小写无关比较辅助 */
int dao_strcasecmp(dm_in const char *pcA, dm_in const char *pcB);
int dao_strncasecmp(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uLen);
bool_t dao_utf8_valid(dm_in const char *pcData, dm_in size_t uLen);
size_t dao_utf8_decode(dm_in const char *pcStr, dm_in size_t uLen, dm_out uint32 *pu32Cp);
void dao_utf8_trim_tail(dm_io char *pcBuf);
void dao_slugify_id(dm_in const char *pcIn, dm_out dao_sb_st *pstOut);

/* ==========================================================================
 * 平台适配层（dao_plat_dm.c，100% 封装 DM v3.4.0，零 OS 头文件泄露）
 * ========================================================================== */

/* 子进程同步执行配置 */
typedef struct dao_spawn_cfg
{
  const char *pcFile;         /* 可执行程序名或路径（如 "git"） */
  const char *const *ppcArgv; /* NULL 结尾参数数组 */
  const char *pcCwd;          /* 工作目录（NULL 表示当前目录） */
  uint32 u32TimeoutMs;        /* 超时毫秒数（0 不限；超时发 SIGTERM 后强杀） */
  size_t uMaxOutBytes;        /* stdout/stderr 各自截断上限（0 默认 1 MiB） */
  const char *pcStdinData;    /* 可选写入子进程 stdin 的数据（NULL 表示忽略 stdin） */
  size_t uStdinLen;           /* stdin 数据字节数（0 且 pcStdinData 非空时按 strlen） */
} dao_spawn_cfg_st;

/* 子进程同步执行结果 */
typedef struct dao_spawn_res
{
  int64 i64ExitCode;  /* 子进程退出码 */
  int iTermSignal;    /* 终止信号（正常退出为 0） */
  bool_t bTimedOut;   /* 是否因超时被杀 */
  bool_t bTruncated;  /* stdout 或 stderr 是否因超过 uMaxOutBytes 被截断 */
  dao_sb_st stStdout; /* 捕获的标准输出 */
  dao_sb_st stStderr; /* 捕获的标准错误 */
} dao_spawn_res_st;

/* 目录项类型（与 DM_DIRENT_* 解耦，防公开头泄露 uv 宏） */
typedef enum dao_dirent_type
{
  DAO_DIRENT_UNKNOWN = 0, /* 未知类型 */
  DAO_DIRENT_FILE = 1,    /* 普通文件 */
  DAO_DIRENT_DIR = 2,     /* 目录 */
  DAO_DIRENT_LINK = 3     /* 符号链接 */
} dao_dirent_type_et;

/* 目录遍历回调（返回非 0 提前停止遍历） */
typedef int (*dao_scandir_cb)(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser);

/* 同步拉起子进程并捕获输出，调用方须用 dao_spawn_res_free 释放结果缓冲 */
int dao_plat_spawn_sync(dm_in const dao_spawn_cfg_st *pstCfg, dm_out dao_spawn_res_st *pstRes);

/* 释放 dao_spawn_res_st 内部缓冲 */
void dao_spawn_res_free(dm_io dao_spawn_res_st *pstRes);

/* 同步遍历目录条目，内部保证调用 dm_fs_req_cleanup */
int dao_plat_scandir(dm_in const char *pcDir, dm_in dao_scandir_cb pfCb, dm_io void *pvUser);

/* 同步复制文件（基于 dm_fs_copyfile），返回 DM_OK 或 DM_* 错误码 */
int dao_plat_copyfile(dm_in const char *pcSrc, dm_in const char *pcDst);

/* 读取环境变量（基于 dm_os_getenv），存在返回 DM_OK，缺失返回 DM_NOT_FOUND */
int dao_plat_getenv(dm_in const char *pcKey, dm_out char *pcBuf, dm_in size_t uBufSz);

/* 读取当前进程操作系统真实可执行文件规范路径（macOS/Linux/Windows，失败返回 DM_FALSE） */
bool_t dao_plat_self_exe_path(dm_out dao_sb_st *pstOut);

/* ==========================================================================
 * JSON DOM 解析、构造与序列化（DAO_MEM_TAG_JSON，最大深度 64）
 * ========================================================================== */

/* JSON 值类型枚举 */
typedef enum dao_json_type
{
  DAO_JSON_NULL = 0, /* null */
  DAO_JSON_BOOL = 1, /* true / false */
  DAO_JSON_INT = 2,  /* 精确 64 位整数 */
  DAO_JSON_NUM = 3,  /* 双精度浮点数 */
  DAO_JSON_STR = 4,  /* UTF-8 字符串 */
  DAO_JSON_ARR = 5,  /* 数组 */
  DAO_JSON_OBJ = 6   /* 对象 */
} dao_json_type_et;

typedef struct dao_json dao_json_st;

/* JSON 对象成员键值对 */
typedef struct dao_json_member
{
  char *pcKey;         /* 键名 */
  dao_json_st *pstVal; /* 值节点 */
} dao_json_member_st;

/* JSON DOM 节点 */
struct dao_json
{
  dao_json_type_et eType; /* 节点类型 */
  size_t uStrLen;         /* 仅 DAO_JSON_STR 有效：精确字节长度（支持 \u0000） */
  union
  {
    bool_t bVal;  /* 布尔值 */
    int64 i64Val; /* 整数值 */
    double dVal;  /* 浮点值 */
    char *pcStr;  /* 字符串值 */
    struct
    {
      dao_json_st **ppstItems; /* 数组元素指针列表 */
      size_t uLen;             /* 元素数量 */
      size_t uCap;             /* 容量 */
    } stArr;
    struct
    {
      dao_json_member_st *pstItems; /* 对象成员列表 */
      size_t uLen;                  /* 成员数量 */
      size_t uCap;                  /* 容量 */
    } stObj;
  } u;
};

/* 解析 JSON 文本（深度 > 64 返回 DAO_ERR_ARGS），成功时由调用方 dao_json_free 释放 */
dao_err_code_et dao_json_parse(dm_in const char *pcText, dm_out dao_json_st **ppstOut,
                               dm_out dao_error_st *pstErr);

/* 递归释放 JSON DOM 树 */
void dao_json_free(dm_io dao_json_st *pstNode);

/* JSON DOM 节点构造函数（失败返回 NULL） */
dao_json_st *dao_json_new_null(void);
dao_json_st *dao_json_new_bool(dm_in bool_t bVal);
dao_json_st *dao_json_new_int(dm_in int64 i64Val);
dao_json_st *dao_json_new_num(dm_in double dVal);
dao_json_st *dao_json_new_str(dm_in const char *pcStr);
dao_json_st *dao_json_new_arr(void);
dao_json_st *dao_json_new_obj(void);

/* 向数组追加节点（接管 pstItem 所有权，失败时调用方负责释放） */
dao_err_code_et dao_json_arr_push(dm_io dao_json_st *pstArr, dm_in dao_json_st *pstItem);

/* 向对象设置成员（同名覆盖释放旧值，接管 pstVal 所有权） */
dao_err_code_et dao_json_obj_set(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                 dm_in dao_json_st *pstVal);

/* 按键查找对象成员值（未找到返回 NULL） */
const dao_json_st *dao_json_obj_get(dm_in const dao_json_st *pstObj, dm_in const char *pcKey);

/* 将字符串按 RFC 8259 转义并追加双引号到 pstSb */
dao_err_code_et dao_json_append_str(dm_io dao_sb_st *pstSb, dm_in const char *pcStr);

/* 序列化 JSON DOM（bPretty=DM_FALSE 紧凑单行，DM_TRUE 缩进美化） */
dao_err_code_et dao_json_serialize(dm_in const dao_json_st *pstNode, dm_in bool_t bPretty,
                                   dm_out dao_sb_st *pstOut);

/* ==========================================================================
 * TOML 解析、递归表合并与配置加载（DAO_MEM_TAG_TOML）
 * ========================================================================== */

/* 解析 TOML 文本为等效 JSON DOM 树（支持表、点分嵌套数组表 [[a.b]]、标量与数组） */
dao_err_code_et dao_toml_parse(dm_in const char *pcText, dm_out dao_json_st **ppstOut,
                               dm_out dao_error_st *pstErr);

/* 递归表合并：将 pstOverlay 叠加到 pstBase（对象递归合并，非对象直接覆盖） */
dao_err_code_et dao_toml_merge(dm_io dao_json_st *pstBase, dm_in const dao_json_st *pstOverlay);

/* 卡片校验阈值配置（[cards]） */
typedef struct dao_cfg_cards
{
  size_t uPrecondMin;            /* 前提最少条数（默认 2） */
  size_t uPrecondMax;            /* 前提最多条数（默认 6） */
  size_t uChecklistMin;          /* 清单最少条数（默认 3） */
  size_t uChecklistMax;          /* 清单最多条数（默认 8） */
  size_t uChildrenWarn;          /* 下挂提醒阈值（默认 7） */
  size_t uChildrenError;         /* 下挂报错阈值（默认 10） */
  size_t uWarnBytes;             /* 单卡兜底提醒体积字节数（默认 10240，兼容旧配置） */
  size_t uSplitBytes;            /* 单卡兜底拆分告警字节数（默认 12288，兼容旧配置） */
  size_t uDaoWarnBytes;          /* 道层告警线（默认 8192 = 8 KB） */
  size_t uDaoSplitBytes;         /* 道层拆卡线（默认 9728 = 9.5 KB） */
  size_t uFaWarnBytes;           /* 法层告警线（默认 9216 = 9 KB） */
  size_t uFaSplitBytes;          /* 法层拆卡线（默认 11264 = 11 KB） */
  size_t uShuWarnBytes;          /* 术层告警线（默认 11264 = 11 KB） */
  size_t uShuSplitBytes;         /* 术层拆卡线（默认 13312 = 13 KB） */
  size_t uQiWarnBytes;           /* 器层告警线（默认 12288 = 12 KB） */
  size_t uQiSplitBytes;          /* 器层拆卡线（默认 14848 = 14.5 KB） */
  size_t uShiFlowWarnBytes;      /* 势·流程/岗位卡总字节告警线（默认 14336 = 14 KB） */
  size_t uShiFlowSplitBytes;     /* 势·流程/岗位卡总字节拆卡线（默认 18432 = 18 KB） */
  size_t uShiFlowProseWarnBytes; /* 势·流程/岗位卡去 Mermaid 纯正文告警线（默认 10240 = 10 KB） */
  size_t uShiPackWarnBytes;      /* 势·偏好包告警线（默认 8704 = 8.5 KB） */
  size_t uShiPackSplitBytes;     /* 势·偏好包拆卡线（默认 10240 = 10 KB） */
  size_t uCascadeMaxBytes;       /* qi 级联预算硬上限字节数（默认 49152 = 48 KB） */
} dao_cfg_cards_st;

/* 阶段必选卡条目（[gate.required_cards]） */
typedef struct dao_stage_cards
{
  char *pcStage;     /* 阶段名（如 "S6"） */
  dao_sv_st stCards; /* 必选卡 ID 列表 */
} dao_stage_cards_st;

/* 门禁规则配置（[gate]） */
typedef struct dao_cfg_gate
{
  char *pcEpisodePattern;            /* 期次模式（空串不强检） */
  dao_sv_st stLockPoints;            /* 锁定点阶段列表 */
  dao_sv_st stStrictNoWaive;         /* 核心不可单方面豁免关口列表（DAO-022） */
  dao_sv_st stRequireArtifactsStages; /* 进阶段必带设计依据的阶段列表（体层默认空，DAO-059） */
  dao_sv_st stRequireReviewStages;   /* 交付前须经 review 通过的阶段列表（体层默认空，DAO-059） */
  dao_sv_st stRequireDesignReviewStages; /* 进阶段前须经设计过审的阶段列表（默认空，DAO-080） */
  bool_t bRequireStructuredProblemOnFail; /* review pass=false 强检结构化问题（默认关闭，DAO-080/127） */
  bool_t bBlockP2OnlyFail;                /* 禁止纯 P2 小问题退回卡停流水线（默认关闭，DAO-127） */
  uint32 u32MaxReworkRounds;              /* P1 返工上限（C 默认 2，生产 3，DAO-097/127） */
  uint32 u32P0MaxReworkRounds;            /* P0 同根因/无鉴证直报用户上限（默认 2，DAO-127/136） */
  uint32 u32P0HardCeilingRounds;          /* P0 不同根因总轮次硬顶（C 默认 0=关闭，生产 4，DAO-136） */
  uint32 u32DirectorMaxUnlocks;           /* 总监自主 P1 R3 解锁最大次数（C 默认 0，生产 1，DAO-127） */
  uint32 u32DirectorMaxP0NewRootUnlocks;  /* 总监 P0 质检鉴证新根因解锁上限（C 默认 0，生产 2，DAO-136） */
  double dReworkOverlapThreshold;         /* 隐式返工路径重合阈值（默认 0.50，DAO-097） */
  uint32 u32MaxActiveCarriages;           /* Gate 1a：常态活跃施工车厢上限（0=关，code-flow=5，DAO-142） */
  uint32 u32MaxActiveCarriagesSprint;     /* Gate 1a：Boss S-* 冲刺车厢上限（0=关，code-flow=9，DAO-142） */
  uint32 u32MaxWorktrees;                 /* Gate 1b：常态车次节拍工作区上限（1+3+1=5，0=关，DAO-142） */
  uint32 u32MaxWorktreesSprint;           /* Gate 1b：Boss S-* 长任务节拍上限（1+5+1=7，0=关，DAO-142） */
  uint32 u32MaxIntegrationBranches;       /* Gate 1c：未合入本地集成分支上限（0=关，code-flow=1，DAO-142） */
  uint32 u32RcCutTrainLimit;              /* Gate 2：常态满 N 车次过 S5a 须打 RC（0=关，code-flow=3，DAO-142） */
  uint32 u32RcCutTrainLimitSprint;        /* Gate 2：Boss S-* 放宽上限（0=关，code-flow=5，DAO-142） */
  bool_t bTrackerCheckOnStart;            /* Gate 3a：编码/返修开单实时 Tracker 校验（默认关，DAO-142） */
  uint32 u32TrackerTimeoutMs;             /* Gate 3a：Tracker HTTP 超时毫秒数（默认 1500，上限 2000，DAO-142） */
  uint32 u32S5aMergeBacklogLimit;         /* Gate 4a：同 episode S5a 未合积压上限（0=关，code-flow=2，DAO-142） */
  bool_t bVerifyWorktreeCleanupOnFinish;  /* Gate 4b：合入/发版交账硬验 worktree 清理（默认关，DAO-142） */
  dao_stage_cards_st *pstReqList;    /* 阶段必选卡映射表 */
  size_t uReqLen;                    /* 阶段必选卡条数 */
} dao_cfg_gate_st;

/* 上下文健康度两块独立仪表盘配置（[context_health]，DAO-028/030/046/047/050/059） */
typedef struct dao_cfg_ctx_health
{
  uint32 u32YellowCompacts;       /* 表 2：黄区压缩次数阈值（默认 3：0-2 绿，3-4 黄） */
  uint32 u32RedCompacts;          /* 表 2：红区压缩次数阈值（默认 5：>=5 红） */
  bool_t bBlockRedStart;          /* 表 2：红区硬拦新开波次开关（默认 DM_TRUE，DAO-059） */
  uint64 u64PreCompactWarnTokens; /* 表 1：压前整理提醒默认兜底阈值（默认 400000，仅提醒不锁红） */
  double dPreCompactWarnRatio;    /* 表 1：按窗口比例触发压前提醒系数（默认 0.70） */
  dao_kvlist_st stModelWindows;   /* 表 1：可选 [context_health.model_windows] 前缀->窗口大小 */
  dao_kvlist_st stHostWindows;    /* 表 1：可选 [context_health.host_windows] 宿主->窗口大小 */
  uint64 u64YellowPeakTokens;     /* 向后兼容旧配置保留（不用于锁死红区） */
  uint64 u64RedPeakTokens;        /* 向后兼容旧配置保留（不用于锁死红区） */
  size_t uStateCapsuleMaxBytes;   /* 压后状态胶囊字节上限（默认 2048） */
} dao_cfg_ctx_health_st;

/* 模型体检与能力评分配置（[model_eval]，DAO-029/031） */
typedef struct dao_cfg_model_eval
{
  double dPrior;            /* 贝叶斯先验能力分（默认 75.0） */
  uint32 u32MinGreenTasks;  /* 进入模型弱提示最少绿区样本数（默认 3） */
  double dWeakPassRate;     /* 绿区通过率偏低阈值（默认 0.6） */
  double dWeakMismatchRate; /* 言行偏差率偏高阈值（默认 0.35） */
  double dWeakScore;        /* 模型综合能力分告警阈值（默认 55.0） */
} dao_cfg_model_eval_st;

/* 可选通用 AI 语义评估钩子配置（[judge_hook]，默认关闭零外依，DAO-144 / BF-868） */
typedef struct dao_cfg_judge_hook
{
  bool_t bEnabled;     /* 默认 false，0 网络零外部依赖 */
  char *pcEndpoint;    /* 默认 ""；优先读取 env BOTFLOW_EVAL_URL > DAO_JUDGE_HOOK_URL > endpoint */
  uint32 u32TimeoutMs; /* 默认 5000ms，钳制 500..15000ms */
  bool_t bFailClosed;  /* 默认 false：不可达/超时/ABSTAIN 时降级确定性校验并输出 JUDGE_HOOK_FALLBACK */
} dao_cfg_judge_hook_st;

/* 常用卡加权条目（[[search.favorites]]） */
typedef struct dao_cfg_fav
{
  char *pcPost;      /* 岗位名（"*" 通配） */
  char *pcSubtask;   /* 小任务名（"*" 通配） */
  dao_sv_st stCards; /* 常用卡 ID 列表 */
} dao_cfg_fav_st;

/* 检索参数配置（[search] + synonyms） */
typedef struct dao_cfg_search
{
  double dWeightTitle;     /* 标题权重（默认 3.0） */
  double dWeightProblems;  /* 问题类型权重（默认 3.0） */
  double dWeightUseWhen;   /* 何时用权重（默认 2.0） */
  double dWeightId;        /* 编号权重（默认 1.0） */
  double dWeightNotWhen;   /* 何时不用扣分权重（默认 2.0） */
  double dWeightSynonym;   /* 同义词衰减比例（默认 0.5） */
  size_t uLimit;           /* 默认返回条数（默认 10） */
  double dDefaultQuality;  /* 未评卡默认质量分（默认 60.0） */
  bool_t bHideWeak;        /* 是否隐藏已评待淘汰卡（默认 DM_TRUE） */
  double dFavoriteBoost;   /* 常用卡加权比例（默认 0.2） */
  dao_sv_st *pstSynonyms;  /* 同义词分组数组 */
  size_t uSynonymGroups;   /* 同义词分组数 */
  dao_cfg_fav_st *pstFavs; /* 常用卡条目数组 */
  size_t uFavLen;          /* 常用卡条数 */
} dao_cfg_search_st;

/* 评分分维度权重（[score.weights.<layer>]） */
typedef struct dao_cfg_dims
{
  double dEff;  /* 效果权重 */
  double dStab; /* 稳定权重 */
  double dUse;  /* 好用权重 */
  double dCost; /* 成本权重 */
} dao_cfg_dims_st;

/* 贝叶斯评分规则（[score]，与 config.rs ScoreRules 严格对齐） */
typedef struct dao_cfg_score
{
  double dPrior;                 /* 初始分（默认 60.0） */
  double adStrength[5];          /* 各层先验强度：道/法/术/器/势 */
  double dSrcUser;               /* 用户来源权重（3.0） */
  double dSrcMeas;               /* 测量来源权重（2.0） */
  double dSrcQc;                 /* 质检来源权重（1.5） */
  double dSrcDown;               /* 下游来源权重（1.0） */
  double dSrcSelf;               /* 自评来源权重（0.5） */
  double dInflate;               /* 自评虚高衰减系数（0.7） */
  double dSelfMin;               /* 自评权重下限（0.2） */
  double dLvSmall;               /* 小问题扣分（0.5） */
  double dLvMedium;              /* 中问题扣分（1.5） */
  double dLvSevere;              /* 严重问题扣分（3.0） */
  double dClean;                 /* 无问题使用加分（0.5） */
  double dCheck;                 /* 执行清单权重（0.5） */
  double dBack;                  /* 回退扣分（0.3） */
  double dOffscript;             /* 没照卡做扣分（0.5） */
  double dCostCheap;             /* 成本便宜加分（0.5） */
  double dCostFair;              /* 成本合理加分（0.25） */
  double dCostDear;              /* 成本偏贵扣分（0.5） */
  double dCostVeryDear;          /* 成本极贵扣分（1.0） */
  double dCostCheapRatio;        /* 便宜比例阈值（0.8） */
  double dCostFairRatio;         /* 合理比例阈值（1.25） */
  double dCostDearRatio;         /* 偏贵比例阈值（2.0） */
  size_t uCostMinPeers;          /* 成本对比最少同类任务数（2） */
  double dGap;                   /* 卡里没写扣分系数（0.5） */
  double dExplore;               /* 创新类失败扣分系数（0.3） */
  double dRevisePos;             /* 实质改版保留好评比例（0.55） */
  double dReviseNeg;             /* 实质改版保留差评比例（0.5） */
  double dReviseBoost;           /* 改版验证期加权（1.5） */
  uint32 u32ReviseBoostUses;     /* 改版验证期使用次数（3） */
  double dLambda;                /* 每次使用旧证据衰减（0.95） */
  dao_cfg_dims_st astWeights[5]; /* 各层四维权重 */
  double adMinUses[5];           /* 各层离开试行最少次数 */
  double dBandGood;              /* 好用阈值（80.0） */
  double dBandOk;                /* 可用阈值（60.0） */
  double dBandDoubt;             /* 存疑阈值（40.0） */
  double dHyst;                  /* 换档滞后（3.0） */
  uint64 u64LongUnusedDays;         /* 很久没用提醒天数（60） */
  uint8 u8GoodEffect;               /* 好评效果分门槛（4） */
  bool_t bRequireExtForGood;        /* 好用档必须有至少 1 次外评（默认 false 兼容旧测试） */
  double dNaPenaltyBelow;           /* 清单适用度低于该阈值扣 USE 维（默认 0.0 关闭，保创意流） */
  uint32 u32LongUnusedMinFlowTasks; /* 未用告警最少完工任务门槛（默认 0） */
  uint32 u32LongUnusedTaskWindow;   /* 未用告警双时钟任务窗口（默认 0 关闭） */
  bool_t bLongUnusedFlowOwnedOnly;  /* 仅统计当前流所属域卡片未用（默认 false） */
} dao_cfg_score_st;

/* 问题等级四问配置（[problems]） */
typedef struct dao_cfg_problems
{
  dao_sv_st stVisible; /* 观众可见度选项 */
  dao_sv_st stScope;   /* 影响范围选项 */
  uint32 u32MediumAt;  /* 中级门槛（默认 2） */
  uint32 u32SevereAt;  /* 严重门槛（默认 4） */
  double dConfidence;  /* 归因免复核把握度（默认 0.7） */
  double dSameLow;     /* 认同问题待判下限（默认 0.35） */
  double dSameHigh;    /* 认同问题自动合并上限（默认 0.65） */
  double dAttrMatch;   /* 归因最低命中相关度（默认 0.35） */
  double dAttrListMin; /* 归因候选列表下限（默认 0.15） */
  double dAttrMargin;  /* 归因双卡接近差值（默认 0.10） */
} dao_cfg_problems_st;

/* 会话与无卡执行门禁配置（[session] + [nocard]） */
typedef struct dao_cfg_session
{
  size_t uMinTextChars;       /* 理由/结果最少字数（默认 4） */
  uint8 u8EffectProblemMax;   /* <= 此效果分必填问题（默认 3） */
  uint64 u64OverdueHours;     /* 漏填超时小时数（默认 24） */
  size_t uNocardTopN;         /* 无卡执行第一关必看前 N 张（默认 3） */
  size_t uNocardMethodMin;    /* 无卡执行做法最少字数（默认 10） */
  double dNocardApproveMatch; /* 排第一匹配度 >= 此值需审批（默认 0.6） */
  size_t uNocardRevokeAfter;  /* 近期有卡不用 >= 此数需审批（默认 2） */
  uint64 u64NocardWindowDays; /* 有卡不用统计窗口天数（默认 30） */
  double dNocardAfterCheck;   /* 第三关比对疑似阈值（默认 0.55） */
  double dNocardAfterSure;    /* 第三关比对确定阈值（默认 0.80） */
} dao_cfg_session_st;

/* 进化与审批配置（[evolve] + [approval_settings]） */
typedef struct dao_cfg_evolve
{
  size_t uBigChangesPerEp;   /* 每期小问题大改上限（默认 2） */
  size_t uSameProbEscalate;  /* 同问题升级次数（默认 2） */
  size_t uCapRepeat;         /* 能力缺口反复次数（默认 2） */
  size_t uSplitMin;          /* 分裂触发好/坏最少次数（默认 3） */
  size_t uSwayRejects;       /* 摇摆驳回次数（默认 2） */
  size_t uHeaderTop;         /* 卡头不准统计前 N（默认 3） */
  size_t uHeaderListedMin;   /* 卡头不准最少列出次数（默认 10） */
  double dHeaderSelectRate;  /* 卡头不准最低选中率（默认 0.1） */
  size_t uNaWindow;          /* 不适用统计窗口（默认 6） */
  size_t uNaMinUses;         /* 不适用最少使用次数（默认 4） */
  char *pcUserFromLevel;     /* 道/法交用户批起始等级（默认 "中"） */
  dao_sv_st stQuietTriggers; /* 静默提醒种类列表 */
} dao_cfg_evolve_st;

/* 审批规则条目（[[approval]]，与 config.rs ApprovalRule 严格对齐） */
typedef struct dao_cfg_approval
{
  char *pcLayer;         /* 适用层（道、法、术、器、势、配置、*） */
  char *pcDomain;        /* 域（用、体、*） */
  char *pcAction;        /* 动作（新卡、改卡、退役、合并、替换、改配置、*） */
  char *pcApprover;      /* 审批人角色（总监/用户/按等级） */
  uint64 u64AutoMinutes; /* 超时自动代办分钟数（0 = 不代办） */
} dao_cfg_approval_st;

/* 进化档位条目（[[evolve.tiers]]，与 config.rs Tier 严格对齐） */
typedef struct dao_cfg_tier
{
  size_t uMaxDependents; /* 下游依赖卡数上限 */
  size_t uMedium;        /* 中级以上问题触发次数 */
  size_t uGap;           /* 「卡里没写」触发次数 */
  size_t uEpisodes;      /* 要求跨期数 */
} dao_cfg_tier_st;

/* Harness 宿主层级（外层编排 vs 内层执行） */
typedef enum dao_harness_layer
{
  DAO_HARNESS_RUNTIME = 0,
  DAO_HARNESS_ORCHESTRATOR = 1
} dao_harness_layer_et;

/* Harness 适配注册项（[harness.<id>]） */
typedef struct dao_cfg_harness
{
  char *pcId;                   /* 归一化小写 ID，如 "default" / "botflow" / "antigravity_cli" */
  dao_harness_layer_et eLayer;  /* "orchestrator" -> ORCHESTRATOR，其余 -> RUNTIME */
  char *pcCard;                 /* 绑定卡 ID（如 "shi-ti-harness-botflow"），空串表示无独立卡 */
  bool_t bOptional;             /* DM_TRUE 时若卡因非公开导出剥离，M1 放行不报错 */
  bool_t bEventDrivenWake;      /* 外层事件驱动唤醒能力 */
  bool_t bSupportsDeferHandoff; /* 轮末无感延迟热切交接能力 */
  bool_t bRoleSliceMemory;      /* 按岗切片私有记忆能力 */
} dao_cfg_harness_st;

/* 体/流合并后的完整配置对象 */
typedef struct dao_config
{
  dao_cfg_cards_st stCards;          /* [cards] */
  dao_cfg_gate_st stGate;            /* [gate] + [gate.required_cards] */
  dao_cfg_search_st stSearch;        /* [search] + synonyms */
  dao_cfg_score_st stScore;          /* [score] 贝叶斯评分规则 */
  dao_cfg_problems_st stProblems;    /* [problems] 等级四问规则 */
  dao_cfg_session_st stSession;      /* [session] + [nocard] */
  dao_cfg_evolve_st stEvolve;        /* [evolve] + [approval_settings] */
  dao_cfg_ctx_health_st stCtxHealth; /* [context_health] 上下文水位双阈值 */
  dao_cfg_model_eval_st stModelEval; /* [model_eval] 模型体检阈值 */
  dao_cfg_judge_hook_st stJudgeHook; /* [judge_hook] 可选通用语义评估钩子（DAO-144） */
  bool_t bGuardLocked;               /* [guard].locked 团队级框架加锁标记 */
  dao_sv_st stBottomLine;            /* [problems].bottom_line */
  dao_sv_st stRoleOrder;             /* [export].role_order */
  dao_cfg_approval_st *pstApprovals; /* [[approval]] */
  size_t uApprovalLen;               /* 审批规则条数 */
  dao_cfg_tier_st *pstTiers;         /* [[evolve.tiers]] */
  size_t uTierLen;                   /* 进化档位条数 */
  dao_cfg_harness_st *pstHarnesses;  /* [harness.<id>] 注册表 */
  size_t uHarnessLen;                /* Harness 条数 */
  char *pcRecordsDir;                /* [storage].records_dir */
  char *pcWorkDir;                   /* [storage].work_dir */
  uint32 u32LockStaleSecs;           /* [storage].lock_stale_secs */
  bool_t bGitCommit;                 /* [storage].git_commit（默认 true） */
  bool_t bGitPull;                   /* [storage].git_pull（默认 false） */
  dao_json_st *pstMergedTree;        /* 合并后的完整原始配置树（供 dao config 输出） */
} dao_config_st;

/* 初始化默认配置（向后兼容缺省键） */
dao_err_code_et dao_config_default(dm_out dao_config_st *pstCfg);

/* 从单段 TOML 文本解析配置（覆盖在默认值之上，供 dao_replay / 改配置校验使用） */
dao_err_code_et dao_config_parse_text(dm_in const char *pcText, dm_out dao_config_st *pstCfg,
                                      dm_out dao_error_st *pstErr);

/* 加载并合并 ti/config.toml 与 yong/<flow>/config.toml（文件缺失平稳降级默认值） */
dao_err_code_et dao_config_load(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                dm_out dao_config_st *pstCfg, dm_out dao_error_st *pstErr);

/* 释放配置对象全部内存 */
void dao_config_free(dm_io dao_config_st *pstCfg);

/* 按 ID（大小写不敏感）查找 [harness.<id>] 配置项，未命中返回 NULL */
const dao_cfg_harness_st *dao_config_find_harness(dm_in const dao_config_st *pstCfg,
                                                  dm_in const char *pcId);

/* ==========================================================================
 * 全局路径变量展开引擎（dao_vars.c）
 * ========================================================================== */

/* 变量加载选项 */
typedef struct dao_vars_opts
{
  const char *pcRepoRoot;        /* 卡库根目录 */
  const char *pcMachine;         /* 指定主机名（NULL 自动获取） */
  const dao_kvlist_st *pstLocal; /* 可选流级 vars 覆盖表 */
  bool_t bIgnoreEnv;             /* DM_TRUE 时忽略 DAO_VAR_* 与 DAO_VARS_FILE */
} dao_vars_opts_st;

/* 配置变量巡检单项 */
typedef struct dao_var_check_item
{
  char *pcRelPath;  /* 配置文件相对路径 */
  char *pcHost;     /* 机器名 */
  size_t uVarCount; /* 解析变量总数 */
} dao_var_check_item_st;

/* 配置变量巡检报告 */
typedef struct dao_var_check_report
{
  dao_var_check_item_st *pstItems; /* 巡检结果列表 */
  size_t uLen;                     /* 条数 */
  size_t uCap;                     /* 容量 */
} dao_var_check_report_st;

/* 向上查找含 ti/ 或 yong/ 的卡库根目录 */
dao_err_code_et dao_find_repo_root(dm_in const char *pcStartDir, dm_out dao_sb_st *pstOutRoot);

/* 加载并递归展开三层变量（DAO_VAR_* > local vars > <HOST>.vars.json） */
dao_err_code_et dao_vars_load(dm_in const dao_vars_opts_st *pstOpts,
                              dm_out dao_kvlist_st *pstOutVars, dm_out dao_error_st *pstErr);

/* 在字符串中展开 ${VAR}（最多 8 层；bStrict=DM_TRUE 时未定义变量报错） */
dao_err_code_et dao_vars_expand_str(dm_in const char *pcText, dm_in const dao_kvlist_st *pstVars,
                                    dm_in bool_t bStrict, dm_out dao_sb_st *pstOut,
                                    dm_out dao_error_st *pstErr);

/* 校验全仓 yong/<flow>/qi/private/config/<host>.json 无未展开变量 */
dao_err_code_et dao_vars_check_all(dm_in const char *pcRepoRoot,
                                   dm_out dao_var_check_report_st *pstRep,
                                   dm_out dao_error_st *pstErr);

/* 释放变量巡检报告 */
void dao_var_check_report_free(dm_io dao_var_check_report_st *pstRep);

/* ==========================================================================
 * 卡片、卡库、门禁、检索与三档开源导出
 * ========================================================================== */

/* 五层枚举（对齐 LLD 1.4） */
typedef enum dao_layer
{
  DAO_LAYER_DAO = 0, /* 道 */
  DAO_LAYER_FA = 1,  /* 法 */
  DAO_LAYER_SHU = 2, /* 术 */
  DAO_LAYER_QI = 3,  /* 器 */
  DAO_LAYER_SHI = 4, /* 势 */
  DAO_LAYER_NONE = 5 /* 未识别 */
} dao_layer_et;

/* 任务模式枚举（缺省固定；解析兼容"创新"/"创意"） */
typedef enum dao_mode
{
  DAO_MODE_FIXED = 0,     /* "固定" */
  DAO_MODE_INNOVATIVE = 1 /* "创新" */
} dao_mode_et;

/* 势层上下文预算枚举 */
typedef enum dao_budget
{
  DAO_BUDGET_NONE = 0, /* 未声明 */
  DAO_BUDGET_S = 1,    /* S */
  DAO_BUDGET_M = 2,    /* M */
  DAO_BUDGET_L = 3     /* L */
} dao_budget_et;

/* 调用角色枚举 */
typedef enum dao_role
{
  DAO_ROLE_POST = 0,     /* 岗位 */
  DAO_ROLE_QC = 1,       /* 质检 */
  DAO_ROLE_DIRECTOR = 2, /* 总监 */
  DAO_ROLE_USER = 3,     /* 用户 */
  DAO_ROLE_MEASURE = 4   /* 测量 */
} dao_role_et;

/* 卡片生命周期枚举 */
typedef enum dao_lifecycle
{
  DAO_LIFE_NONE = 0,      /* 缺失 */
  DAO_LIFE_CANDIDATE = 1, /* 候选 */
  DAO_LIFE_ACTIVE = 2,    /* 在用 */
  DAO_LIFE_RETIRED = 3    /* 退役 */
} dao_lifecycle_et;

/* 域枚举 */
typedef enum dao_domain
{
  DAO_DOMAIN_TI = 0,    /* 体 */
  DAO_DOMAIN_YONG = 1,  /* 用 */
  DAO_DOMAIN_LEGACY = 2 /* 3.0 兼容 */
} dao_domain_et;

/* 卡片结构体（对齐 LLD 1.4，6+6 卡头 + 8 节校验） */
typedef struct dao_card
{
  char *pcId;                /* 卡片唯一编号 */
  dao_layer_et eLayer;       /* 卡头声明的层 */
  dao_mode_et eMode;         /* 任务模式（缺省 DAO_MODE_FIXED） */
  dao_budget_et eBudget;     /* 势层上下文预算（默认 NONE） */
  char *pcTitle;             /* 标题 */
  dao_sv_st stParents;       /* 上级卡列表（强烈建议 len <= 1） */
  dao_sv_st stUses;          /* 跨阶段弱引用 */
  char *pcUseWhen;           /* 何时用 */
  char *pcNotWhen;           /* 何时不用 */
  dao_sv_st stProblemTypes;  /* 解决的问题类型 */
  dao_sv_st stPreconditions; /* 前提条件列表 */
  dao_sv_st stGates;         /* 可选机器门禁 ID 列表（gates:） */
  dao_sv_st stRoles;         /* 可选适用岗位列表（roles:，空=全岗通用，DAO-018） */
  dao_sv_st stPinCards;      /* 可选偏好包强指定卡列表（pin_cards:，DAO-032） */
  dao_sv_st stMustRead;      /* 可选关联必读卡列表（must_read:，DAO-018） */
  char *pcSizeExempt;        /* 可选单卡体积特例放行理由（size_exempt:，非空生效，DAO-035） */
  uint32 u32Lifecycle;       /* 生命周期（dao_lifecycle_et） */
  uint32 u32Version;         /* 版本号 */
  bool_t bHasVersion;        /* 是否声明版本号 */
  bool_t bLegacy;            /* 是否 3.0 旧格式卡 */
  uint8 u8Domain;            /* 0=ti, 1=yong, 2=legacy */
  uint8 u8Visibility;        /* 0=public, 1=protected, 2=private */
  dao_layer_et eDirLayer;    /* 目录推断的层 */
  char *pcPath;              /* 绝对路径 */
  char *pcRelPath;           /* 相对仓库根路径 */
  size_t uFileBytes;         /* 原始文件字节体积 */
  bool_t bSectionOrderOk;    /* 8 节顺序是否合法 */
  dao_sv_st stSections;      /* 正文 ## 标题列表 */
  dao_sv_st stChecklist;     /* 执行清单条目 */
  dao_sv_st stUnknownKeys;   /* 未知卡头键（已忽略废弃键） */
  char *pcRawFrontmatter;    /* 原始卡头文本 */
  char *pcBody;              /* 正文文本 */
} dao_card_st;

/* 事件调用者身份 */
typedef struct dao_actor
{
  dao_role_et eRole; /* 角色 */
  char *pcName;      /* 岗位·名字 或 角色名 */
  char *pcPlatform;  /* 来源平台（cli/mcp/http/botflow 等） */
  bool_t bVerified;  /* 是否经口令验证 */
  char *pcRelay;     /* 总监转达的用户原话（可 NULL） */
  char *pcRelayBy;   /* 转达的总监名（可 NULL） */
} dao_actor_st;

typedef struct dao_ctx dao_ctx_st;

/* 统一核心调用请求结构体 */
typedef struct dao_call_req
{
  dao_ctx_st *pstCtx;           /* 运行上下文 */
  const dao_actor_st *pstActor; /* 调用者身份 */
  const char *pcTool;           /* 工具名 */
  const char *pcArgsJson;       /* JSON 参数文本 */
  const char *pcOriginDevice;   /* 可选：LAN Hub 转发时的远端来源设备名（本地为 NULL） */
} dao_call_req_st;

/* 非卡跳过记录 */
typedef struct dao_skipped
{
  char *pcPath;     /* 文件路径 */
  char *pcReason;   /* 跳过原因 */
  bool_t bExpected; /* 是否预期非卡文件 */
} dao_skipped_st;

/* 重名卡冲突记录 */
typedef struct dao_dup
{
  char *pcId;        /* 重复卡 ID */
  dao_sv_st stPaths; /* 冲突路径集合 */
} dao_dup_st;

/* 伪卡头告警记录（Bucket A-8：qi/ 等子目录非卡文档残留 ---\nid:） */
typedef struct dao_pseudo_header
{
  char *pcRelPath; /* 相对路径 */
  char *pcFakeId;  /* 探测到的伪 id 值 */
} dao_pseudo_header_st;

/* 卡库结构体 */
typedef struct dao_lib
{
  char *pcRoot;                     /* 仓库规范根路径 */
  char *pcFlow;                     /* 加载的业务流名（可 NULL） */
  dao_card_st *pstCards;            /* 有效卡片数组 */
  size_t uLen;                      /* 卡片数量 */
  size_t uCap;                      /* 容量 */
  size_t uFilesScanned;             /* 扫描的 Markdown 文件数 */
  dao_skipped_st *pstSkipped;       /* 跳过文件列表 */
  size_t uSkippedLen;               /* 跳过数量 */
  size_t uSkippedCap;               /* 容量 */
  dao_dup_st *pstDups;              /* 重名卡列表 */
  size_t uDupsLen;                  /* 重名数量 */
  size_t uDupsCap;                  /* 容量 */
  dao_pseudo_header_st *pstPseudos; /* 伪卡头告警列表 */
  size_t uPseudoLen;                /* 伪卡头数量 */
  size_t uPseudoCap;                /* 容量 */
  uint32 *pu32IdOrder;              /* 按 pcId 字典序排列的 4B 下标数组（O(log N) 二分） */
  size_t uIdOrderLen;               /* 排序下标有效长度（等于 uLen 时命中二分） */
} dao_lib_st;

/* 层/域/模式/生命周期转换辅助 */
const char *dao_layer_zh(dm_in dao_layer_et eLayer);
const char *dao_layer_dir(dm_in dao_layer_et eLayer);
dao_layer_et dao_layer_parse(dm_in const char *pcStr);
bool_t dao_layer_allowed_parent(dm_in dao_layer_et eChild, dm_in dao_layer_et eParent);
const char *dao_mode_zh(dm_in dao_mode_et eMode);
const char *dao_budget_str(dm_in dao_budget_et eBudget);
const char *dao_domain_zh(dm_in uint8 u8Domain);
const char *dao_lifecycle_zh(dm_in uint32 u32Life);

/* 卡片解析、格式化与卡库加载 */
void dao_card_free(dm_io dao_card_st *pstCard);
void dao_lib_free(dm_io dao_lib_st *pstLib);
dao_err_code_et dao_card_parse(dm_in const char *pcRoot, dm_in const char *pcPath,
                               dm_in const char *pcText, dm_out dao_card_st *pstOut,
                               dm_out dao_error_st *pstErr);
dao_err_code_et dao_lib_load(dm_in const char *pcRoot, dm_in const char *pcFlow,
                             dm_out dao_lib_st *pstOut, dm_out dao_error_st *pstErr);
const dao_card_st *dao_lib_get(dm_in const dao_lib_st *pstLib, dm_in const char *pcId);
size_t dao_lib_children_count(dm_in const dao_lib_st *pstLib, dm_in const char *pcId);
dao_err_code_et dao_card_format(dm_in const dao_card_st *pstCard,
                                dm_in const dao_kvlist_st *pstVars, dm_in bool_t bBrief,
                                dm_in bool_t bRaw, dm_out dao_sb_st *pstOut);
dao_err_code_et dao_card_format_sections(dm_in const dao_card_st *pstCard,
                                         dm_in const dao_sv_st *pstWantSections,
                                         dm_out dao_sb_st *pstOutBody,
                                         dm_out dao_sv_st *pstOutOther);

/* ==========================================================================
 * 结构与门禁校验（dao_check.c）+ 三档开源导出（dao_oss.c）
 * ========================================================================== */

/* 校验问题级别 */
typedef enum dao_level
{
  DAO_LVL_IMPORT = 0, /* 导入待补 */
  DAO_LVL_WARN = 1,   /* 提醒/警告 */
  DAO_LVL_ERROR = 2,  /* 阻断错误 */
  DAO_LVL_INFO = 3    /* 透明信息提示（不计入错误/警告，如 size_exempt 放行回显） */
} dao_level_et;

/* 校验问题项 */
typedef struct dao_issue
{
  dao_level_et eLevel; /* 级别 */
  char *pcCardId;      /* 关联卡 ID 或路径标识 */
  char *pcPath;        /* 相对路径 */
  char *pcMessage;     /* 问题描述 */
} dao_issue_st;

/* 卡库校验报告 */
typedef struct dao_check_report
{
  dao_issue_st *pstItems; /* 问题列表 */
  size_t uLen;            /* 问题条数 */
  size_t uCap;            /* 容量 */
  size_t uFiles;          /* 扫描文件数 */
  size_t uCards;          /* 识别卡片数 */
  size_t uLegacyCards;    /* 旧格式卡数 */
  size_t uErrors;         /* 错误数 */
  size_t uWarns;          /* 警告数 */
  size_t uImports;        /* 导入待补数 */
  size_t uInfos;          /* 透明信息提示数 */
  size_t uMissed;         /* 漏读文件数 */
} dao_check_report_st;

/* 校验卡库（pstCfg 可为 NULL 使用默认阈值；自动包含 Bucket A-2 与 A-8） */
dao_err_code_et dao_check_library(dm_in const dao_lib_st *pstLib, dm_in const dao_config_st *pstCfg,
                                  dm_out dao_check_report_st *pstOut);

/* 释放卡库校验报告 */
void dao_check_report_free(dm_io dao_check_report_st *pstRep);

/* 开源门禁单项发现 */
typedef struct dao_oss_finding
{
  char *pcFile;     /* 相对文件路径 */
  size_t uLine;     /* 行号（0 表示文件级） */
  char *pcCategory; /* 类别 */
  char *pcRule;     /* 规则名 */
  char *pcSnippet;  /* 命中片段 */
} dao_oss_finding_st;

/* 开源门禁检查/导出报告 */
typedef struct dao_oss_report
{
  char *pcRoot;                    /* 仓库根路径 */
  bool_t bIsV5;                    /* 是否 v5 布局 */
  size_t uFilesScanned;            /* 扫描白名单文件数 */
  size_t uNonpublicIndexed;        /* 索引的非公开卡数 */
  size_t uPrivateTermsLoaded;      /* 加载的私词条数 */
  dao_sv_st stIsoPrivate;          /* 隔离 private/ 目录列表 */
  dao_sv_st stIsoProtected;        /* 隔离 protected/ 目录列表 */
  dao_sv_st stIsoLib;              /* 隔离 lib/ 目录列表 */
  dao_sv_st stIsoRecords;          /* 隔离 data/records/ 目录列表 */
  dao_sv_st stIsoProject;          /* 隔离 project/ 目录列表 */
  dao_oss_finding_st *pstFindings; /* 发现列表 */
  size_t uFindingsLen;             /* 发现条数 */
  size_t uFindingsCap;             /* 容量 */
  bool_t bAborted;                 /* 是否因预检失败中止导出 */
  size_t uExportedFiles;           /* 导出文件数 */
  size_t uBlockedFiles;            /* 拦截文件数 */
} dao_oss_report_st;

/* 执行三档开源白名单体检（含流级 private_terms.toml 加载与扫描） */
dao_err_code_et dao_oss_check(dm_in const char *pcRoot, dm_in bool_t bIncludeTop,
                              dm_out dao_oss_report_st *pstOut, dm_out dao_error_st *pstErr);

/* 预检通过后白名单导出并做导出树二次校验（非空无标记目录需 bForce=DM_TRUE） */
dao_err_code_et dao_oss_export(dm_in const char *pcRoot, dm_in const char *pcDestDir,
                               dm_in bool_t bForce, dm_out dao_oss_report_st *pstOut,
                               dm_out dao_error_st *pstErr);

/* 释放开源门禁报告 */
void dao_oss_report_free(dm_io dao_oss_report_st *pstRep);

/* ==========================================================================
 * 确定性业务流脚手架初始化（dao_init_flow.c）
 * ========================================================================== */

/* 业务流脚手架初始化选项 */
typedef struct dao_init_flow_opt
{
  const char *pcRoot;  /* 卡库根目录 */
  const char *pcFlow;  /* 业务流名（^[a-z0-9][a-z0-9_-]{0,62}$，拒绝 ti/yong） */
  const char *pcTitle; /* 可选中文显示名（NULL 或空串时默认使用 pcFlow） */
  const char *pcRoles; /* 可选逗号分隔角色列表（NULL 或空串时使用默认角色） */
  bool_t bForce;       /* DM_TRUE 时允许在已存在目录上安全覆写骨架文件（绝不覆盖 symlink） */
} dao_init_flow_opt_st;

/* 业务流脚手架初始化结果 */
typedef struct dao_init_flow_res
{
  char *pcFlow;             /* 业务流名 */
  char *pcFlowPath;         /* 生成目标目录绝对路径 */
  dao_sv_st stDirsCreated;  /* 新创建的标准目录（相对仓库根路径） */
  dao_sv_st stFilesWritten; /* 原子写入的标准骨架文件（相对仓库根路径） */
} dao_init_flow_res_st;

/* 校验业务流名是否合法（^[a-z0-9][a-z0-9_-]{0,62}$，拒绝 ti/yong） */
bool_t dao_init_flow_name_valid(dm_in const char *pcFlow);

/* 确定性生成 v5 标准业务流目录树与初始骨架文件 */
dao_err_code_et dao_init_flow(dm_in const dao_init_flow_opt_st *pstOpt,
                              dm_out dao_init_flow_res_st *pstRes, dm_out dao_error_st *pstErr);

/* 释放业务流脚手架初始化结果 */
void dao_init_flow_res_free(dm_io dao_init_flow_res_st *pstRes);

/* ==========================================================================
 * 检索与岗位挑卡（dao_search.c）
 * ========================================================================== */

struct dao_scores;

/* 检索过滤条件 */
typedef struct dao_search_filter
{
  dao_layer_et eLayer;                /* 按层过滤（DAO_LAYER_NONE 不过滤） */
  uint8 u8Domain;                     /* 域过滤值 */
  bool_t bFilterDomain;               /* 是否启用域过滤 */
  dao_mode_et eMode;                  /* 模式过滤值 */
  bool_t bFilterMode;                 /* 是否启用模式过滤 */
  const char *pcPost;                 /* 可选：当前岗位（用于 roles 过滤与 favorites 加权） */
  const char *pcSubtask;              /* 可选：小任务名（用于 favorites 加权） */
  bool_t bAllRoles;                   /* DM_TRUE 跳过 roles 岗位过滤（DAO-018 逃生开关） */
  const char *pcPackId;               /* 可选：3x3 偏好包 ID（用于 pin_cards 置顶加权） */
  const char *pcAnchorDao;            /* 可选：阳类入口道卡锚点（仅搜其子孙树） */
  size_t uLimit;                      /* 返回条数上限（0 用配置默认） */
  const dao_config_st *pstCfg;        /* 可选：动态配置（同义词/常用卡/权重） */
  const struct dao_scores *pstScores; /* 可选：贝叶斯评分表（NULL 时走静态默认分） */
} dao_search_filter_st;

/* 检索命中条目 */
typedef struct dao_search_hit
{
  const dao_card_st *pstCard; /* 命中卡片指针（借用卡库生命周期） */
  double dMatching;           /* 匹配度 0..1 */
  double dScore;              /* 综合分 */
  char *pcPinnedBy;           /* 命中偏好包置顶来源 pack ID（未命中为 NULL） */
  dao_sv_st stMatched;        /* 命中的词元列表 */
} dao_search_hit_st;

/* 检索结果集 */
typedef struct dao_search_result
{
  dao_search_hit_st *pstItems; /* 命中列表 */
  size_t uLen;                 /* 命中条数 */
  size_t uCap;                 /* 容量 */
} dao_search_result_st;

/* 执行 CJK bigram + ASCII TF-IDF + 动态同义词/常用卡/mode 检索 */
dao_err_code_et dao_search_run(dm_in const dao_lib_st *pstLib, dm_in const char *pcQuery,
                               dm_in const dao_search_filter_st *pstFilter,
                               dm_out dao_search_result_st *pstOut);

/* 释放检索结果集 */
void dao_search_result_free(dm_io dao_search_result_st *pstRes);

/* 岗位挑卡单行任务 */
typedef struct dao_pick_row
{
  char *pcStage;       /* 阶段 */
  char *pcSubtask;     /* 小任务 */
  char *pcDeliverable; /* 产出 */
  char *pcAcceptance;  /* 验收标准 */
  dao_sv_st stCardIds; /* 命中的卡 ID 列表 */
  double dScore;       /* 匹配得分 */
} dao_pick_row_st;

/* 岗位挑卡请求 */
typedef struct dao_pick_req
{
  const char *pcRepoRoot;      /* 仓库根目录 */
  const char *pcPost;          /* 岗位名 */
  const char *pcGoal;          /* 目标描述 */
  const char *pcStage;         /* 可选阶段过滤 */
  const char *pcMachine;       /* 可选主机名 */
  size_t uLimit;               /* 推荐卡上限 */
  const dao_config_st *pstCfg; /* 可选动态配置 */
} dao_pick_req_st;

/* 岗位挑卡结果 */
typedef struct dao_pick_result
{
  dao_kvlist_st stEnvVars;        /* 解析出的环境变量表 */
  const dao_card_st *pstPostCard; /* 命中的岗位任务表卡 */
  dao_pick_row_st *pstRows;       /* 命中的任务行列表 */
  size_t uRowsLen;                /* 行数 */
  size_t uRowsCap;                /* 容量 */
  const dao_card_st **ppstRecs;   /* 推荐卡片列表 */
  size_t uRecLen;                 /* 推荐卡数 */
  size_t uRecCap;                 /* 容量 */
} dao_pick_result_st;

/* 根据岗位任务表与目标推荐卡片 */
dao_err_code_et dao_pick_run(dm_in const dao_lib_st *pstLib, dm_in const dao_pick_req_st *pstReq,
                             dm_out dao_pick_result_st *pstOut, dm_out dao_error_st *pstErr);

/* 释放岗位挑卡结果 */
void dao_pick_result_free(dm_io dao_pick_result_st *pstRes);

/* ==========================================================================
 * JSONL 只追加账本与跨进程排他锁（dao_records.c）
 * ========================================================================== */

/* 不透明跨进程文件锁句柄（内部封装 dm_flock_t） */
typedef struct dao_lock_s dao_lock_t;

/* 角色中文名与解析 */
const char *dao_role_zh(dm_in dao_role_et eRole);
bool_t dao_role_parse(dm_in const char *pcStr, dm_out dao_role_et *peOut);

/* 身份辅助（提取岗位段、展示标签、深拷贝与释放） */
dao_err_code_et dao_actor_post(dm_in const char *pcName, dm_out dao_sb_st *pstOut);
dao_err_code_et dao_actor_label(dm_in const dao_actor_st *pstActor, dm_out dao_sb_st *pstOut);
dao_err_code_et dao_actor_copy(dm_in const dao_actor_st *pstSrc, dm_out dao_actor_st *pstDst);
void dao_actor_free(dm_io dao_actor_st *pstActor);

/* 单条 JSONL 事件 */
typedef struct dao_event
{
  char *pcId;           /* 事件唯一编号 */
  int64 i64Ts;          /* 毫秒时间戳 */
  char *pcDevice;       /* 设备名 */
  dao_actor_st stActor; /* 调用者身份 */
  char *pcKind;         /* 30 种事件 kind 之一 */
  char *pcTask;         /* 关联小任务 ID（可 NULL） */
  dao_json_st *pstData; /* 事件负载 JSON 对象 */
} dao_event_st;

/* 事件列表 */
typedef struct dao_event_list
{
  dao_event_st *pstItems; /* 事件数组 */
  size_t uLen;            /* 条数 */
  size_t uCap;            /* 容量 */
} dao_event_list_st;

/* 记录加载报告 */
typedef struct dao_load_report
{
  size_t uFiles;        /* 扫描到的 .jsonl 文件数 */
  size_t uEvents;       /* 成功加载的事件总数 */
  dao_sv_st stBadLines; /* 坏行摘要列表（截断/损坏行不阻断加载） */
} dao_load_report_st;

/* 只追加账本存储句柄 */
typedef struct dao_record_store
{
  char *pcDir;       /* records 目录路径 */
  char *pcDevice;    /* 本机规范化设备名 */
  uint64 u64Counter; /* 进程内单调递增序号 */
  bool_t bFakeClock; /* 测试用假时钟开关 */
  int64 i64FakeTs;   /* 测试用假时钟当前值（ms） */
} dao_record_store_st;

/* 事件追加请求（保持参数 <= 4） */
typedef struct dao_append_req
{
  const dao_actor_st *pstActor; /* 调用者 */
  const char *pcKind;           /* 事件 kind */
  const char *pcTask;           /* 可选任务 ID */
  const dao_json_st *pstData;   /* 可选负载（NULL 写 {}） */
} dao_append_req_st;

/* 解析并规范化本机设备名（DAO_DEVICE -> hostname -> COMPUTERNAME/HOSTNAME -> local） */
dao_err_code_et dao_records_device_name(dm_out dao_sb_st *pstOut);

/* 打开/释放账本存储句柄（pcDevice 为 NULL 时自动解析本机设备名） */
dao_err_code_et dao_records_store_init(dm_in const char *pcDir, dm_in const char *pcDevice,
                                       dm_out dao_record_store_st *pstStore);
void dao_records_store_free(dm_io dao_record_store_st *pstStore);

/* 获取/释放排他写锁（<root>/.dao/<flow>/lock，超时单位秒，0 使用默认 30s） */
dao_err_code_et dao_records_lock_acquire(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                         dm_in uint32 u32WaitSecs, dm_out dao_lock_t **ppstLock,
                                         dm_out dao_error_st *pstErr);
void dao_records_lock_release(dm_io dao_lock_t *pstLock);

/* 追加写入单条事件（经 dm_fs_append_line 落盘，自动修复半行断尾） */
dao_err_code_et dao_records_append(dm_io dao_record_store_st *pstStore,
                                   dm_in const dao_append_req_st *pstReq,
                                   dm_out dao_event_st *pstOutEv, dm_out dao_error_st *pstErr);

/* 加载并按单文件单调高水位 (high_ts, file_idx, line_idx) 归并全部 .jsonl 事件 */
dao_err_code_et dao_records_load(dm_in const dao_record_store_st *pstStore,
                                 dm_out dao_event_list_st *pstOutEvents,
                                 dm_out dao_load_report_st *pstReport, dm_out dao_error_st *pstErr);

/* 计算 records 目录中所有 .jsonl 文件的 mtime+size 轻量签名（供状态缓存判定） */
dao_err_code_et dao_records_dir_sig(dm_in const char *pcDir, dm_out uint64 *pu64OutSig);

/* 释放事件、事件列表与加载报告 */
void dao_event_free(dm_io dao_event_st *pstEv);
void dao_event_list_free(dm_io dao_event_list_st *pstList);
void dao_load_report_free(dm_io dao_load_report_st *pstRep);

/* ==========================================================================
 * 30 种事件两遍折叠状态引擎（dao_state.c）
 * ========================================================================== */

/* 小任务类型 */
typedef enum dao_task_kind
{
  DAO_TASK_FIXED = 0,     /* 固定 */
  DAO_TASK_INNOVATIVE = 1 /* 创新 */
} dao_task_kind_et;

/* 选卡路径 */
typedef enum dao_flow_mode
{
  DAO_FLOW_TOP_DOWN = 0, /* 逐层 */
  DAO_FLOW_BOTTOM_UP = 1 /* 往上带 */
} dao_flow_mode_et;

/* 选卡步动作 */
typedef enum dao_step_how
{
  DAO_STEP_SELECTED = 0, /* 选定 */
  DAO_STEP_SKIPPED = 1,  /* 跳过 */
  DAO_STEP_NOCARD = 2    /* 无卡执行 */
} dao_step_how_et;

/* 挂起类型 */
typedef enum dao_pending_kind
{
  DAO_PEND_NONE = 0,
  DAO_PEND_GAP = 1,    /* 缺卡挂起 */
  DAO_PEND_NOCARD = 2, /* 等无卡执行同意 */
  DAO_PEND_SKIP = 3    /* 等跳层同意 */
} dao_pending_kind_et;

/* 选卡链单步 */
typedef struct dao_step
{
  dao_layer_et eLayer;  /* 所属层 */
  int64 i64At;          /* 时间戳 */
  dao_step_how_et eHow; /* 选定 / 跳过 / 无卡执行 */
  char *pcCard;         /* 选定卡 ID（可 NULL） */
  uint32 u32Version;    /* 选定版本 */
  bool_t bHasVersion;   /* 是否有版本 */
  char *pcReason;       /* 选定/跳过理由 */
  char *pcExpected;     /* 预期效果 */
  char *pcReusedFrom;   /* 沿用来源任务 ID */
  char *pcAutoBy;       /* 自动带出来源卡 ID（非 NULL 表示自动带出） */
  char *pcApproval;     /* 关联待判断 ID */
  bool_t bAutoSkip;     /* 是否程序自动跳过 */
  size_t uItems;        /* 选定时执行清单条数 */
  bool_t bHasItems;     /* 是否记录条数 */
  dao_sv_st stPreconds; /* 前提勾选 */
  dao_sv_st stUps;      /* 自动带出的上级链 */
} dao_step_st;

/* 挂起区间 */
typedef struct dao_hold
{
  int64 i64From;  /* 开始时间 */
  int64 i64To;    /* 结束时间 */
  bool_t bClosed; /* 是否已结束 */
} dao_hold_st;

/* 等级四问 */
typedef struct dao_answers
{
  char *pcVisible;    /* 观众可见度 */
  char *pcScope;      /* 影响范围 */
  char *pcBottomLine; /* 底线命中项 */
  bool_t bCardItself; /* 是否卡本身问题 */
} dao_answers_st;

/* 问题报告 */
typedef struct dao_problem_report
{
  char *pcPhenomenon;    /* 现象 */
  char *pcReason;        /* 原因 */
  char *pcCard;          /* 归因卡 ID */
  char *pcStep;          /* AI 做不到的步骤 */
  char *pcProblemType;   /* 问题类型 */
  char *pcLevel;         /* 显式分级（小/中/严重，DAO-127） */
  char *pcRootCauseKey;  /* 可选规范根因键（DAO-136，供 P0 不同根因鉴证） */
  double dConfidence;    /* 把握度 */
  bool_t bHasConfidence; /* 是否有把握度 */
  dao_answers_st stAns;  /* 等级四问 */
  bool_t bHasAnswers;    /* 是否有四问 */
} dao_problem_report_st;

/* 单卡执行清单勾选序号表 */
typedef struct dao_card_marks
{
  char *pcCardId;  /* 卡 ID */
  size_t *puItems; /* 序号数组（从 1 开始） */
  size_t uLen;     /* 条数 */
} dao_card_marks_st;

/* 产出/证据条目 */
typedef struct dao_file_ref
{
  char *pcPath; /* 文件路径 */
  char *pcSha;  /* 摘要 */
} dao_file_ref_st;

/* 回填记录 */
typedef struct dao_backfill
{
  int64 i64At;                          /* 回填时间 */
  char *pcAchieved;                     /* 达到 / 部分 / 没达到 */
  char *pcResult;                       /* 结果描述 */
  uint8 u8Effect;                       /* 效果分 1..5 */
  dao_file_ref_st *pstEvidence;         /* 证据列表 */
  size_t uEvidenceLen;                  /* 证据条数 */
  dao_card_marks_st *pstChecklist;      /* 勾选清单 */
  size_t uChecklistLen;                 /* 勾选卡数 */
  dao_card_marks_st *pstNotApp;         /* 不适用清单 */
  size_t uNotAppLen;                    /* 不适用卡数 */
  dao_kvlist_st stItemsCount;           /* 选定时清单条数映射 card -> n */
  dao_kvlist_st stUpper;                /* 自动带出上级反馈 card -> text */
  dao_kvlist_st stMethods;              /* 无卡执行做法 layer -> method */
  dao_kvlist_st stGateEvidence;         /* 门禁证据 gate_id -> text */
  dao_kvlist_st stGateWaive;            /* 门禁豁免 gate_id -> reason */
  dao_problem_report_st stProblem;      /* 主问题报告（兼容旧单条字段） */
  bool_t bHasProblem;                   /* 是否含问题 */
  dao_problem_report_st *pstExtraProbs; /* problems[1..] 附加问题列表 */
  size_t uExtraProbsLen;                /* 附加问题条数 */
} dao_backfill_st;

/* 交回记录 */
typedef struct dao_finish
{
  int64 i64At;                 /* 交回时间 */
  dao_file_ref_st *pstOutputs;  /* 产出列表 */
  size_t uOutputsLen;           /* 产出数 */
  char *pcNoOutputReason;       /* 无产出理由 */
  dao_kvlist_st stGateEvidence; /* 门禁证据 gate_id -> text */
  dao_kvlist_st stGateWaive;    /* 门禁豁免 gate_id -> reason */
  char *pcCoverage;             /* 覆盖率留痕 "<done>/<total>" */
  char *pcTier;                 /* 验证层级留痕 "L1" / "L2" / "L3" / "L3-script" / "L3-live" */
  char *pcDoubles;              /* 替身声明留痕 "none" / "loopback" / "mock" / "partial" */
} dao_finish_st;

/* 任务用量与上下文双传感器遥测（Bucket A-3） */
typedef struct dao_usage
{
  double dTokens;         /* token 用量 */
  bool_t bHasTokens;      /* 是否有 token */
  double dSeconds;        /* 耗时秒数 */
  bool_t bHasSeconds;     /* 是否有耗时 */
  double dCostUsd;        /* 花费美元 */
  bool_t bHasCostUsd;     /* 是否有花费 */
  uint64 u64CurrentContext; /* 表 1：当前实时未压缩上下文 tokens（遇压缩归零待下轮刷新） */
  uint64 u64PeakContext;    /* 历史观测最高上下文 tokens（取 max，不锁红） */
  uint32 u32CompactCount;   /* 表 2：累计压缩次数（只加不减，>=1 标 OVERWEIGHT） */
  uint32 u32Turns;        /* 工具轮数（累加） */
  char acSessionId[64];   /* 常驻会话 ID */
  char acModel[64];       /* 探测或显式指定的 LLM 模型名（DAO-027/029） */
  char acZone[16];        /* 上下文健康区："GREEN" / "YELLOW" / "RED" */
  uint32 u32LastSeenComp; /* 上次已提示胶囊的折叠次数（用于增量触发胶囊） */
} dao_usage_st;

/* 挂起状态 */
typedef struct dao_pending
{
  dao_pending_kind_et eKind; /* 挂起种类 */
  char *pcRefId;             /* gap ID 或 judgment ID */
  char *pcLayer;             /* 所属层 */
} dao_pending_st;

/* 小任务状态 */
typedef struct dao_task
{
  char *pcId;                      /* 任务 ID */
  char *pcEpisode;                 /* 期次 */
  char *pcSubtask;                 /* 小任务名 */
  char *pcGoal;                    /* 目标 */
  char *pcStage;                   /* 阶段（S4/S5 等） */
  char *pcWorkClass;               /* 确定性任务分类：coding|readonly|closure|rc_cut|p0_hotfix（DAO-144） */
  char *pcActorTier;               /* 确定性岗位层级：director|foreman|worker（DAO-144） */
  dao_task_kind_et eKind;          /* 固定 / 创新 */
  dao_flow_mode_et eFlow;          /* 逐层 / 往上带 */
  char *pcDomain;                  /* 用 / 体 */
  char *pcPost;                    /* 岗位/执行者名 */
  dao_actor_st stActor;            /* 开单调用者 */
  char *pcPlatformTask;            /* 外部平台任务 ID */
  bool_t bTryNew;                  /* 试新卡标记 */
  char *pcTryNewBy;                /* 标记人 */
  int64 i64Started;                /* 开单时间 */
  int64 i64Ended;                  /* 结束时间 */
  bool_t bHasEnded;                /* 是否已结束 */
  dao_step_st *pstSteps;           /* 主链步列表 */
  size_t uStepsLen;                /* 主链步数 */
  size_t uStepsCap;                /* 主链容量 */
  dao_step_st *pstSide;            /* 势层步列表 */
  size_t uSideLen;                 /* 势层步数 */
  size_t uSideCap;                 /* 势层容量 */
  dao_step_st *pstVoided;          /* 作废步列表 */
  size_t uVoidedLen;               /* 作废步数 */
  size_t uVoidedCap;               /* 作废容量 */
  dao_hold_st *pstHolds;           /* 挂起区间列表 */
  size_t uHoldsLen;                /* 挂起区间数 */
  size_t uHoldsCap;                /* 挂起容量 */
  dao_pending_st stPending;        /* 当前挂起状态 */
  dao_backfill_st stBackfill;      /* 回填记录 */
  bool_t bHasBackfill;             /* 是否已回填 */
  dao_finish_st stFinish;          /* 交回记录 */
  bool_t bHasFinish;               /* 是否已交回 */
  char *pcAbandoned;               /* 放弃理由 */
  char *pcAbandonedBy;             /* 放弃人 */
  char *pcWaiting;                 /* 等待上游说明 */
  char *pcReworkOf;                /* 返工来源任务 ID */
  char *pcEscalationRef;           /* 熔断升级后合法放行凭证 S-*（DAO-097） */
  uint64 u64StartSeq;              /* 状态折叠期单调事件序号（DAO-097） */
  char *pcScale;                   /* 任务规模：small / medium / large（DAO-059） */
  char *pcParentTask;              /* 父任务 ID（纵向体量继承锚点，DAO-119） */
  char *pcExpectedScale;           /* 派单契约锁定体量：small/medium/large（DAO-119） */
  char *pcScaleOverrideRef;        /* 总监/用户签发的合法降档凭证 S-*（DAO-119） */
  bool_t bScaleDowngrade;          /* 是否发生经授权体量降档（DAO-119） */
  char *pcScaleDowngradeFrom;      /* 降档前基准体量：medium/large（DAO-119） */
  char *pcScaleDowngradeSource;    /* 降档来源：expected_scale/parent_task/rework_of/episode_history */
  char *pcLane;                    /* 执行车道：standard / light（DAO-080） */
  char *pcDesignReviewRef;         /* 设计过审依据 R-* 或审阅报告路径（DAO-080） */
  char *pcBriefDesign;             /* 小活简要设计说明（DAO-059） */
  dao_sv_st stDesignArtifacts;     /* 设计依据文件路径列表（DAO-059） */
  bool_t bHandover;                /* 是否红区交接放行任务（DAO-059） */
  char *pcModel;                   /* 本任务模型名（--model / DAO_MODEL / transcript，DAO-029） */
  dao_usage_st stUsage;            /* 用量与双传感器 */
  dao_sv_st stNotices;             /* 改版通知 */
  dao_sv_st stViewedCards;         /* 本任务本人/总监/用户已看过的卡 ID */
  dao_sv_st stSearchedLayers;      /* 本任务检索过的层列表 */
  dao_kvlist_st stSearchedQueries; /* 本任务各层最近搜索词 layer -> query */
  int64 i64LastActivity;           /* 最近一次动静时间戳 */
  size_t uViewCount;                   /* 查看记录次数 */
  size_t uSearchCount;                 /* 检索记录次数 */
  bool_t bStartGitProbeAttempted;      /* QC 开单时是否执行过起点 git 哈希探针（DAO-121） */
  bool_t bStartGitProbed;              /* QC 开单时是否成功采集完整起点 git 脏文件哈希基线（DAO-121） */
  bool_t bStartGitExplicitCwd;         /* QC 开单时是否显式传入 work_cwd（DAO-121） */
  char *pcStartGitTop;                 /* 规范化起点 git toplevel 路径（防跨仓冒充，DAO-121） */
  char *pcStartGitHead;                /* 起点 HEAD commit sha 或 "UNBORN"（防 commit 隐匿改动，DAO-121） */
  char *pcStartGitProbeError;          /* 起点探针失败原因码（G1227-220726 / DAO-144） */
  char *pcStartGitProbePath;           /* 起点探针失败精确相对路径（G1227-220726 / DAO-144） */
  dao_kvlist_st stStartGitDirtyHashes; /* path -> "<XY>[:<mode>:<idx_oid>]:<wt_sha256|DELETED>" */
} dao_task_st;

/* 外部评价记录 */
typedef struct dao_review
{
  char *pcId;                      /* 评价 ID */
  int64 i64At;                     /* 评价时间 */
  uint64 u64ReviewSeq;             /* 状态折叠期单调事件序号（DAO-097） */
  dao_actor_st stActor;            /* 评价者 */
  bool_t bHasActor;                /* 是否有评价者 */
  char *pcSrc;                     /* user / meas / qc / down */
  char *pcTask;                    /* 任务 ID */
  char *pcOutput;                  /* 产出路径 */
  double dTime;                    /* 视频时间点 */
  bool_t bHasTime;                 /* 是否有时间点 */
  char *pcEpisode;                 /* 期次 */
  bool_t bPass;                    /* 是否通过 */
  uint8 u8Rating;                  /* 可选评分 1..5 */
  bool_t bHasRating;               /* 是否有评分 */
  bool_t bSevere;                  /* 是否严重 */
  bool_t bPriorP0Closed;           /* 质检鉴证：前序 P0 已闭环且当前为新根因（DAO-136） */
  bool_t bTolerated;               /* 是否显式容忍下行放行（DAO-127） */
  char *pcToleranceRef;            /* 容忍凭证 S-*（DAO-127） */
  char *pcToleratedOrigReview;     /* 被容忍覆盖的原失败评价 R-*（DAO-127） */
  dao_problem_report_st stProblem;         /* 可选主问题 */
  bool_t bHasProblem;                      /* 是否含主问题 */
  dao_problem_report_st *pstExtraProblems; /* 额外结构化问题列表（problems[1..N]，DAO-080） */
  size_t uExtraProblemsLen;                /* 额外结构化问题条数 */
  bool_t bExtraProblemsTruncated;          /* 折叠额外问题列表时 OOM 截断（DAO-136） */
  char *pcNote;                            /* 备注 */
} dao_review_st;

/* 待判断裁决条目 */
typedef struct dao_resolution
{
  int64 i64At;            /* 裁决时间 */
  dao_actor_st stActor;   /* 裁决者 */
  bool_t bHasActor;       /* 是否有裁决者 */
  dao_json_st *pstAnswer; /* 裁决答案 JSON */
  char *pcNote;           /* 备注 */
} dao_resolution_st;

/* 待判断记录 */
typedef struct dao_judgment
{
  char *pcId;                    /* 判断 ID */
  int64 i64At;                   /* 打开时间 */
  char *pcKind;                  /* 判断种类 */
  char *pcTask;                  /* 关联任务 */
  dao_json_st *pstSubject;       /* 主题对象 */
  dao_json_st *pstDefault;       /* 默认答案 */
  double dConfidence;            /* 把握度 */
  char *pcNote;                  /* 说明 */
  char *pcNotBy;                 /* 禁止裁决者 */
  dao_resolution_st *pstResList; /* 裁决历史 */
  size_t uResLen;                /* 裁决条数 */
  size_t uResCap;                /* 容量 */
} dao_judgment_st;

/* 缺卡/能力缺口记录 */
typedef struct dao_gap
{
  char *pcId;            /* 缺口 ID */
  int64 i64At;           /* 上报时间 */
  char *pcTask;          /* 任务 ID */
  char *pcLayer;         /* 层 */
  char *pcKind;          /* 缺卡 / 能力缺口 */
  char *pcGoal;          /* 目标 */
  char *pcCard;          /* 卡 ID */
  char *pcStep;          /* 步骤 */
  char *pcNote;          /* 说明 */
  char *pcPost;          /* 上报岗位 */
  char *pcSourceChat;    /* 提案来源对话名/ID（可选） */
  char *pcEvidence;      /* 一手现场证据（可选） */
  char *pcBoundary;      /* 反一刀切边界：不适用场景（可选） */
  char *pcUserQuotes;    /* 用户原始对话摘录（<=1500 UTF-8字符，脱敏；可选） */
  char *pcOriginDevice;  /* 跨机 Hub 转发时的远端来源设备（可选） */
  char *pcResolved;      /* 解决方式 */
  int64 i64ResolvedAt;   /* 解决时间 */
  bool_t bHasResolvedAt; /* 是否有解决时间 */
} dao_gap_st;

/* 审批动作记录 */
typedef struct dao_approval_rec
{
  int64 i64At;          /* 审批时间 */
  dao_actor_st stActor; /* 审批者 */
  bool_t bHasActor;     /* 是否有审批者 */
  char *pcDecision;     /* 批准 / 驳回 / 定等级 */
  char *pcNote;         /* 备注 */
  char *pcReviewRef;    /* 先审后批审核依据（质检报告/单号/审阅记录，共识 #7） */
  char *pcLevel;        /* 等级 */
  bool_t bOnBehalf;     /* 是否代办 */
} dao_approval_rec_st;

/* 写卡落盘记录 */
typedef struct dao_written
{
  int64 i64At;            /* 写入时间 */
  dao_actor_st stActor;   /* 写入者 */
  bool_t bHasActor;       /* 是否有写入者 */
  char *pcDraft;          /* 草稿 ID */
  char *pcCard;           /* 卡 ID */
  char *pcPath;           /* 卡路径 */
  uint32 u32FromVer;      /* 旧版本 */
  bool_t bHasFromVer;     /* 是否有旧版本 */
  uint32 u32ToVer;        /* 新版本 */
  char *pcChange;         /* 新卡 / 措辞 / 实质 / 退役 / 合并 / 替换 / 改配置 */
  char *pcCommit;         /* git commit hash */
  char *pcWrittenBy;      /* 落盘执行者双签名（共识 #8） */
  char *pcApprovedBy;     /* 审批拍板者双签名（共识 #8） */
  bool_t bSevere;         /* 是否严重当场改卡 */
  dao_sv_st stNotify;     /* 通知任务 ID 列表 */
  dao_sv_st stDownstream; /* 下游待复核卡列表 */
  dao_sv_st stRetired;    /* 伴随退役卡列表 */
} dao_written_st;

/* 改卡草稿记录 */
typedef struct dao_draft
{
  char *pcId;                   /* 草稿 ID */
  int64 i64At;                  /* 起草时间 */
  dao_actor_st stActor;         /* 起草人 */
  bool_t bHasActor;             /* 是否有起草人 */
  char *pcKind;                 /* 草稿种类 */
  char *pcCard;                 /* 卡 ID */
  dao_sv_st stCards;            /* 合并卡列表 */
  char *pcLayer;                /* 层 */
  char *pcDomain;               /* 域 */
  char *pcChange;               /* 措辞 / 实质 */
  char *pcContent;              /* 卡片全文 */
  char *pcConfig;               /* 配置全文 */
  char *pcVisibility;           /* public / private / protected */
  char *pcGap;                  /* 关联缺口 ID */
  char *pcFromTask;             /* 来源任务 ID */
  dao_sv_st stProblems;         /* 关联问题 ID 列表 */
  uint32 u32BaseVer;            /* 起草时原卡版本 */
  bool_t bHasBaseVer;           /* 是否有原卡版本 */
  dao_kvlist_st stFields;       /* 扩展字段（what/root_cause/episode/source/...） */
  bool_t bFromUserWords;        /* 是否来自用户原话 */
  dao_kvlist_st stRestatement;  /* 四栏复述 */
  char *pcVoided;               /* 作废原因 */
  char *pcVoidedWas;            /* 作废前状态 */
  dao_actor_st stVoidedBy;      /* 作废者 */
  bool_t bHasVoidedBy;          /* 是否有作废者 */
  int64 i64VoidedAt;            /* 作废时间 */
  bool_t bHasVoidedAt;          /* 是否有作废时间 */
  int64 i64PresentedAt;         /* 呈递时间 */
  bool_t bHasPresentedAt;       /* 是否已呈递 */
  char *pcPresentedVia;         /* 呈递方式 */
  bool_t bSevere;               /* 严重标记 */
  char *pcLevel;                /* 问题等级 */
  dao_approval_rec_st *pstApps; /* 审批记录列表 */
  size_t uAppsLen;              /* 审批条数 */
  size_t uAppsCap;              /* 容量 */
  bool_t bWritten;              /* 是否已落盘 */
  bool_t bIsBatch;              /* 是否打包批量草稿（B...，DAO-025） */
  dao_sv_st stBatchFiles;       /* 批量草稿文件相对路径列表 */
  uint32 u32WrittenVer;         /* 落盘版本 */
  char *pcWrittenCommit;        /* 落盘 commit */
  int64 i64WrittenAt;           /* 落盘时间 */
} dao_draft_st;

/* 既定事项自动处理落账项 */
typedef struct dao_settled_apply
{
  int64 i64At;     /* 处理时间 */
  char *pcWhat;    /* 处理内容 */
  char *pcEpisode; /* 期次 */
  char *pcTime;    /* 时间点 */
  char *pcBy;      /* 处理人 */
  char *pcTask;    /* 任务 ID */
} dao_settled_apply_st;

/* 既定事项记录 */
typedef struct dao_settled
{
  char *pcId;                       /* 编号 */
  int64 i64At;                      /* 记录时间 */
  uint64 u64RecordedSeq;            /* 状态折叠期单调事件序号（DAO-097） */
  dao_actor_st stActor;             /* 记录者 */
  bool_t bHasActor;                 /* 是否有记录者 */
  char *pcContent;                  /* 内容 */
  char *pcQuote;                    /* 用户原话 */
  char *pcScope;                    /* 本期 / 栏目 / 全局 */
  char *pcScopeValue;               /* 范围值 */
  char *pcDate;                     /* 日期 */
  char *pcRevoked;                  /* 撤回说明 */
  size_t uHistoryLen;               /* 变更次数 */
  dao_sv_st stHistory;              /* 变更说明列表 */
  dao_settled_apply_st *pstApplied; /* 落地明细 */
  size_t uAppliedLen;               /* 落地次数 */
  size_t uAppliedCap;               /* 容量 */
} dao_settled_st;

/* 门禁拒绝记录 */
typedef struct dao_refusal
{
  int64 i64At;          /* 拒绝时间 */
  dao_actor_st stActor; /* 调用者 */
  char *pcTool;         /* 工具名 */
  char *pcCode;         /* 错误码 */
  char *pcMessage;      /* 拒绝原因 */
} dao_refusal_st;

/* 内部 DM 侵入式红黑树状态索引（不透明指针，定义于 dao_state.c） */
struct dao_state_idx;

/* 真实轨迹快照与言行对账记录（DAO-031） */
typedef struct dao_trace_snapshot
{
  int64 i64At;               /* 采集时间 */
  char *pcTask;              /* 关联任务 ID */
  char *pcModel;             /* 模型名 */
  char *pcRole;              /* 岗位/角色名 */
  char *pcClaimVsActual;     /* "MATCH" / "MISMATCH" */
  bool_t bMismatch;          /* 是否存在言行偏差 */
  dao_sv_st stDiscrepancies; /* 偏差条目列表 */
  bool_t bHasGitDiffFiles;   /* trace_snapshot 事件是否显式携带 git_diff_files 数组 */
  bool_t bGitDiffProbed;     /* git status --porcelain 是否在真实 git 仓成功执行且未截断 */
  dao_sv_st stGitDiffFiles;  /* 交账时业务仓 git_diff_files 快照（DAO-072 A-5 只读核验） */
  uint32 u32CompactCount;    /* 交账时累计压缩次数 */
  uint64 u64CurrentContext;  /* 交账时当前实时未压缩上下文 tokens */
  uint64 u64PeakContext;     /* 交账时历史峰值上下文 tokens */
  char acZone[16];           /* "GREEN" / "YELLOW" / "RED" */
  char acCoverage[48];       /* 覆盖率快照 "<done>/<total>"（DAO-054） */
  char acTier[16];           /* 验证层级快照 "L1" / "L2" / "L3" / "L3-script" / "L3-live"（DAO-054/058） */
  char acDoubles[16];        /* 替身声明快照 "none" / "loopback" / "mock" / "partial"（DAO-054） */
  char acScale[16];          /* 任务体量快照：small/medium/large（DAO-119） */
  bool_t bScaleDowngrade;    /* 是否发生体量降档（DAO-119） */
  char acScaleDowngradeFrom[16];  /* 降档前基准体量（DAO-119） */
  char acScaleOverrideRef[64];    /* 降档授权 S-* 编号（DAO-119） */
  bool_t bGitDirtyHashesProbed;   /* 交账时是否成功采集完整 git 脏文件哈希基线（DAO-121） */
  bool_t bGitExplicitCwd;         /* 交账时是否显式传入 work_cwd（DAO-121） */
  char *pcGitTop;                 /* 交账时规范化 git toplevel 路径（DAO-121） */
  char *pcGitHead;                /* 交账时 HEAD commit sha 或 "UNBORN"（DAO-121） */
  char *pcGitDirtyProbeError;     /* 交账时探针失败原因码（G1227-220726 / DAO-144） */
  char *pcGitDirtyProbePath;      /* 交账时探针失败精确相对路径（G1227-220726 / DAO-144） */
  dao_kvlist_st stGitDirtyHashes; /* 交账时 path -> "<XY>[:<mode>:<idx_oid>]:<wt_sha256|DELETED>" */
} dao_trace_snapshot_st;

/* 折叠后的完整派生状态 */
typedef struct dao_state
{
  dao_task_st *pstTasks;        /* 任务数组（按开始先后） */
  size_t uTasksLen;             /* 任务总数 */
  size_t uTasksCap;             /* 容量 */
  dao_review_st *pstReviews;    /* 评价列表 */
  size_t uReviewsLen;           /* 评价总数 */
  size_t uReviewsCap;           /* 容量 */
  dao_judgment_st *pstJudgs;    /* 待判断列表 */
  size_t uJudgsLen;             /* 待判断总数 */
  size_t uJudgsCap;             /* 容量 */
  dao_gap_st *pstGaps;          /* 缺口列表 */
  size_t uGapsLen;              /* 缺口总数 */
  size_t uGapsCap;              /* 容量 */
  dao_draft_st *pstDrafts;      /* 草稿列表 */
  size_t uDraftsLen;            /* 草稿总数 */
  size_t uDraftsCap;            /* 容量 */
  dao_written_st *pstWrites;    /* 写卡记录列表 */
  size_t uWritesLen;            /* 写卡总数 */
  size_t uWritesCap;            /* 容量 */
  dao_settled_st *pstSettled;   /* 既定事项列表 */
  size_t uSettledLen;           /* 既定事项总数 */
  size_t uSettledCap;           /* 容量 */
  dao_kvlist_st stClosedTrigs;  /* 已关闭触发 key -> note */
  dao_kvlist_st stClosedTrigTs; /* 已关闭触发 key -> ts_ms */
  dao_refusal_st *pstRefusals;  /* 拒绝记录列表 */
  size_t uRefusalsLen;          /* 拒绝总数 */
  size_t uRefusalsCap;          /* 容量 */
  dao_trace_snapshot_st *pstTraces; /* 真实轨迹对账快照列表（DAO-031） */
  size_t uTracesLen;            /* 快照条数 */
  size_t uTracesCap;            /* 容量 */
  size_t uSearchesLen;          /* 搜索事件计数 */
  size_t uImportsLen;           /* 历史 imported 事件计数 */
  int64 i64FirstTs;             /* 首事件时间戳 */
  bool_t bHasFirstTs;           /* 是否有首事件 */
  int64 i64LastTs;              /* 末事件时间戳 */
  bool_t bHasLastTs;            /* 是否有末事件 */
  size_t uEvents;               /* 折叠事件总数 */
  bool_t bReviewFoldTruncated;  /* 折叠评价或额外问题列表时 OOM 截断（DAO-136） */
  dao_sv_st stBadLines;         /* 加载阶段跳过坏行 */
  struct dao_state_idx *pstIdx; /* DM 侵入式红黑树索引（tasks/judgs/gaps/drafts/settled） */
} dao_state_st;

/* 带 mtime 签名缓存的状态句柄 */
typedef struct dao_state_cache
{
  bool_t bValid;        /* 是否已命中缓存 */
  uint64 u64DirSig;     /* 目录 mtime+size 签名 */
  dao_state_st stState; /* 缓存状态 */
} dao_state_cache_st;

/* 两遍折叠事件列表为 State（处理跨机 target_missing 乱序） */
dao_err_code_et dao_state_fold(dm_in const dao_event_list_st *pstEvents,
                               dm_out dao_state_st *pstOut);

/* 带目录 mtime 缓存加载 State */
dao_err_code_et dao_state_load_cached(dm_in const dao_record_store_st *pstStore,
                                      dm_io dao_state_cache_st *pstCache,
                                      dm_out const dao_state_st **ppstOutState,
                                      dm_out dao_error_st *pstErr);

/* 只读查询辅助 */
const dao_task_st *dao_state_find_task(dm_in const dao_state_st *pstState, dm_in const char *pcId);
bool_t dao_state_task_is_open(dm_in const dao_task_st *pstTask);
int64 dao_state_task_suspended_ms(dm_in const dao_task_st *pstTask, dm_in int64 i64Until);
dao_err_code_et dao_state_task_chosen_cards(dm_in const dao_task_st *pstTask,
                                            dm_out dao_sv_st *pstOut);
const dao_judgment_st *dao_state_find_judgment(dm_in const dao_state_st *pstState,
                                               dm_in const char *pcId);
const dao_json_st *dao_judgment_answer(dm_in const dao_judgment_st *pstJudg);
const dao_draft_st *dao_state_find_draft(dm_in const dao_state_st *pstState,
                                         dm_in const char *pcId);
const dao_gap_st *dao_state_find_gap(dm_in const dao_state_st *pstState, dm_in const char *pcId);
const dao_settled_st *dao_state_find_settled(dm_in const dao_state_st *pstState,
                                             dm_in const char *pcId);
size_t dao_state_open_task_count(dm_in const dao_state_st *pstState);

/* 只读扫描本地仓全部流未关闭 open_gaps 总数及前 N 条样本 ID（0 网络，DAO-115） */
dao_err_code_et dao_state_scan_local_open_gaps(dm_in const char *pcRoot,
                                               dm_out size_t *puTotal,
                                               dm_io dao_sv_st *pstSampleIds,
                                               dm_in size_t uMaxSamples);

/* 释放 State 与缓存 */
void dao_state_free(dm_io dao_state_st *pstState);
void dao_state_cache_free(dm_io dao_state_cache_st *pstCache);

/* ==========================================================================
 * 贝叶斯综合评分引擎（dao_score.c）
 * ========================================================================== */

/* 卡片评级档位 */
typedef enum dao_card_grade
{
  DAO_GRADE_WEAK = 0,  /* 待淘汰 */
  DAO_GRADE_DOUBT = 1, /* 存疑 */
  DAO_GRADE_OK = 2,    /* 可用 */
  DAO_GRADE_GOOD = 3,  /* 好用 */
  DAO_GRADE_TRIAL = 4  /* 试行 */
} dao_card_grade_et;

/* 评价来源 */
typedef enum dao_score_src
{
  DAO_SRC_NONE = 0,
  DAO_SRC_USER = 1,
  DAO_SRC_MEAS = 2,
  DAO_SRC_QC = 3,
  DAO_SRC_DOWN = 4,
  DAO_SRC_SELF = 5
} dao_score_src_et;

/* 低分原因（10 类） */
typedef enum dao_reason
{
  DAO_REASON_NONE = 0,
  DAO_REASON_CARD_WRONG = 1,
  DAO_REASON_NOT_WRITTEN = 2,
  DAO_REASON_OFF_SCRIPT = 3,
  DAO_REASON_NOT_FIT = 4,
  DAO_REASON_HEADER_MISLED = 5,
  DAO_REASON_AI_CANNOT = 6,
  DAO_REASON_STYLE = 7,
  DAO_REASON_TASTE = 8,
  DAO_REASON_TOLERATE = 9,
  DAO_REASON_UNKNOWN = 10
} dao_reason_et;

/* 问题等级 */
typedef enum dao_prob_level
{
  DAO_PROB_NONE = 0,
  DAO_PROB_SMALL = 1,
  DAO_PROB_MEDIUM = 2,
  DAO_PROB_SEVERE = 3
} dao_prob_level_et;

/* 枚举与中文互转 */
const char *dao_card_grade_zh(dm_in dao_card_grade_et eGrade);
dao_score_src_et dao_score_src_parse(dm_in const char *pcStr);
const char *dao_reason_zh(dm_in dao_reason_et eReason);
dao_reason_et dao_reason_parse(dm_in const char *pcStr);
const char *dao_prob_level_zh(dm_in dao_prob_level_et eLv);
dao_prob_level_et dao_prob_level_parse(dm_in const char *pcStr);

/* 单条打分输入事件（与 score.rs Ev 严格对齐） */
typedef struct dao_score_ev
{
  bool_t bUse;
  dao_score_src_et eSrc;
  double dRating;
  bool_t bHasRating;
  bool_t bPass;
  bool_t bHasPass;
  dao_prob_level_et eLevel;
  dao_reason_et eReason;
  double dCheck;
  bool_t bHasCheck;
  bool_t bBack;
  double dCost;
  bool_t bHasCost;
  bool_t bExplore;
  bool_t bFix;
  bool_t bRevise;
  bool_t bInflate;
  bool_t bHasNaPenalty;
  double dNaPenalty;
} dao_score_ev_st;

/* 单卡贝叶斯评分引擎状态 */
typedef struct dao_score_engine
{
  dao_layer_et eLayer;
  double aadEv[4][2]; /* [EFF/STAB/USE/COST][pos/neg] */
  uint32 u32Uses;
  dao_card_grade_et eState;
  bool_t bSevere;
  bool_t bWasSevere;
  double dSelfW;
  uint32 u32Boost;
  dao_card_grade_et eKeep;
  bool_t bHasKeep;
  uint32 u32Gaps;
  uint32 u32Revs;
  uint32 u32Ext;
} dao_score_engine_st;

/* 单卡评分结果 */
typedef struct dao_card_score
{
  char *pcId;
  dao_layer_et eLayer;
  double dScore;
  dao_card_grade_et eState;
  uint32 u32Uses;
  double adDims[4]; /* 效果/稳定/好用/成本 */
  bool_t bSevere;
  uint32 u32Gaps;
  double dSelfWeight;
  uint32 u32Boost;
  bool_t bRated;
  uint32 u32Revisions;
  int64 i64LastUsed;
  bool_t bHasLastUsed;
  bool_t bLongUnused;
} dao_card_score_st;

/* 全卡库评分结果集 */
typedef struct dao_scores
{
  dao_card_score_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao_scores_st;

/* 贝叶斯单卡引擎原语 */
void dao_score_engine_init(dm_in dao_layer_et eLayer, dm_in const dao_cfg_score_st *pstCfg,
                           dm_out dao_score_engine_st *pstEng);
double dao_score_engine_dim(dm_in const dao_score_engine_st *pstEng, dm_in size_t uDim,
                            dm_in const dao_cfg_score_st *pstCfg);
double dao_score_engine_total(dm_in const dao_score_engine_st *pstEng,
                              dm_in const dao_cfg_score_st *pstCfg);
double dao_score_engine_apply(dm_io dao_score_engine_st *pstEng, dm_in const dao_score_ev_st *pstEv,
                              dm_in const dao_cfg_score_st *pstCfg);

/* 基于卡库、折叠状态与配置计算全量卡片评分 */
dao_err_code_et dao_score_compute(dm_in const dao_lib_st *pstLib,
                                  dm_in const dao_state_st *pstState,
                                  dm_in const dao_config_st *pstCfg, dm_out dao_scores_st *pstOut);
const dao_card_score_st *dao_scores_find(dm_in const dao_scores_st *pstScores,
                                         dm_in const char *pcCardId);
void dao_scores_free(dm_io dao_scores_st *pstScores);

/* 确定性判定 problem.card 是否显式声明「无卡责任」（none/impl/impl_bug/no_card/无卡责任/无） */
bool_t dao_attr_is_explicit_none(dm_in const char *pcCard);

/* ==========================================================================
 * 统一核心服务调度（dao_service.c）— CLI / MCP / HTTP 唯一入口
 * ========================================================================== */

/* 工具参数元数据（供 dao_tools 与 MCP tools/list 共用） */
typedef struct dao_tool_param
{
  const char *pcName; /* 参数名 */
  const char *pcType; /* string / integer / number / boolean / array / object */
  bool_t bRequired;   /* 是否必填 */
  const char *pcDesc; /* 中文描述 */
} dao_tool_param_st;

/* 工具规格元数据 */
typedef struct dao_tool_spec
{
  const char *pcName;                 /* 工具全名（如 "dao_start_task"） */
  const char *pcSummary;              /* 一句话说明 */
  uint32 u32RoleMask;                 /* 允许角色位掩码 (1u << dao_role_et) */
  bool_t bMutating;                   /* 写操作（持排他锁 + 拒绝审计） */
  bool_t bFrozen;                     /* 冻结工具（不出现在工具清单，命令行兼容） */
  bool_t bRelayCapable;               /* 审批类工具（总监可见 as_user + quote） */
  const dao_tool_param_st *pstParams; /* 参数表 */
  size_t uParamLen;                   /* 参数个数 */
} dao_tool_spec_st;

/* 打开 dao 服务句柄（v5 布局写/服务场景须指定 pcFlow） */
dao_err_code_et dao_ctx_open(dm_in const char *pcRoot, dm_in const char *pcFlow,
                             dm_out dao_ctx_st **ppstOutCtx, dm_out dao_error_st *pstErr);

/* 释放 dao 服务句柄 */
void dao_ctx_free(dm_io dao_ctx_st *pstCtx);

/* 从参数或环境变量解析身份（DAO_ROLE / DAO_NAME / DAO_PLATFORM） */
dao_err_code_et dao_actor_from(dm_in const char *pcRole, dm_in const char *pcName,
                               dm_in const char *pcPlatform, dm_out dao_actor_st *pstOut,
                               dm_out dao_error_st *pstErr);

/* 规范化调用者身份（按「·」前缀归岗位/质检，拒非法前缀） */
dao_err_code_et dao_actor_normalize(dm_in const dao_actor_st *pstIn, dm_out dao_actor_st *pstOut,
                                    dm_out dao_error_st *pstErr);

/* 唯一核心入口：全 39 有效工具 + 权限校验 + 两阶段锁外预哈希 + 拒绝审计 */
dao_err_code_et dao_call(dm_in const dao_call_req_st *pstReq, dm_out dao_sb_st *pstOutJson,
                         dm_out dao_error_st *pstErr);

/* 查询工具表元数据（按角色过滤，不含 FROZEN；bFilterRole=DM_FALSE 返回全部 39 有效工具） */
size_t dao_tools_count(dm_in bool_t bIncludeFrozen);
const dao_tool_spec_st *dao_tools_at(dm_in size_t uIdx);
const dao_tool_spec_st *dao_tools_find(dm_in const char *pcName);
dao_err_code_et dao_tools_list_json(dm_in bool_t bFilterRole, dm_in dao_role_et eRole,
                                    dm_out dao_sb_st *pstOutJson);

/* 页面聚合数据只读入口（供 W3 HTTP /api/wall 与 /api/sheet 复用） */
dao_err_code_et dao_wall_read(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                              dm_out dao_sb_st *pstOutJson, dm_out dao_error_st *pstErr);
dao_err_code_et dao_sheet_read(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                               dm_in const char *pcEpisode, dm_out dao_sb_st *pstOutJson,
                               dm_out dao_error_st *pstErr);

/* 校验 dao export --out 目标文件是否安全可覆盖（防写入卡库敏感目录与误覆非 dao 汇出文件） */
dao_err_code_et dao_export_check_out_path(dm_in const char *pcRoot, dm_in const char *pcOutPath,
                                          dm_out dao_error_st *pstErr);

/* ==========================================================================
 * 跨机账本单调合并（dao_sync.c）
 * ========================================================================== */

/* 跨机同步汇总报告 */
typedef struct dao_sync_report
{
  size_t uFilesScanned;  /* 扫描源 .jsonl 文件数 */
  size_t uFilesUpdated;  /* 发生新增写入的文件数 */
  size_t uEventsAdded;   /* 本次新合并事件条数 */
  size_t uEventsSkipped; /* 已存在跳过事件条数 */
  dao_sv_st stDetails;   /* 逐文件明细描述 */
} dao_sync_report_st;

/* 跨机单调水位线合并（支持源目录或单文件；持排他写锁 + 事件 ID 去重幂等） */
dao_err_code_et dao_sync_from(dm_in const char *pcRoot, dm_in const char *pcFlow,
                              dm_in const char *pcFromPath, dm_out dao_sync_report_st *pstOut,
                              dm_out dao_error_st *pstErr);

/* 释放同步报告 */
void dao_sync_report_free(dm_io dao_sync_report_st *pstRep);

/* ==========================================================================
 * 框架加锁模式（dao_lock.c，共识 #19）与 AGENTS.md 声明式注入（dao_inject.c）
 * ========================================================================== */

/* 框架加锁状态结构体 */
typedef struct dao_lock_info
{
  bool_t bLocked;        /* 是否处于加锁状态（任一层生效即为 DM_TRUE） */
  bool_t bLocalFileLock; /* 是否存在 ti/data/dao.lock 且 locked=true */
  bool_t bConfigLock;    /* 是否 ti/config.toml [guard].locked=true */
  char *pcSource;        /* "none" / "local_file" / "config_toml" / "both" */
  char *pcBy;            /* 加锁人 */
  char *pcReason;        /* 加锁理由 */
  char *pcAt;            /* 加锁时间（ISO-8601） */
} dao_lock_info_st;

/* 查询框架加锁状态（双层 OR 判定：ti/data/dao.lock || [guard].locked） */
dao_err_code_et dao_lock_check(dm_in const char *pcRoot, dm_in const dao_config_st *pstCfg,
                               dm_out dao_lock_info_st *pstOut);

/* 开启本机框架加锁（CLI 专属写 ti/data/dao.lock，不暴露给 MCP） */
dao_err_code_et dao_lock_set(dm_in const char *pcRoot, dm_in const char *pcBy,
                             dm_in const char *pcReason, dm_out dao_error_st *pstErr);

/* 解除本机框架加锁（CLI 专属移除 ti/data/dao.lock，不暴露给 MCP） */
dao_err_code_et dao_lock_unlock(dm_in const char *pcRoot, dm_in const char *pcBy,
                                dm_in const char *pcReason, dm_out dao_error_st *pstErr);

/* 释放框架加锁状态结构体 */
void dao_lock_info_free(dm_io dao_lock_info_st *pstInfo);

/* AGENTS.md 注入模式结果 */
typedef struct dao_inject_res
{
  char acAction[32];    /* "created" / "appended" / "updated" / "unchanged" / "outdated" */
  char acTarget[1024];  /* 目标文件路径 */
  bool_t bUpToDate;     /* 当前版本标记块是否已就绪 */
} dao_inject_res_st;

/* 幂等注入/更新/检查目标文件内的 dao 约束标记块（<!-- dao:begin version="0.2.1" -->） */
dao_err_code_et dao_inject_agents(dm_in const char *pcTargetPath, dm_in bool_t bCheckOnly,
                                  dm_out dao_inject_res_st *pstRes, dm_out dao_error_st *pstErr);

/* 同机多宿主全局规则审计与无损同步结果（DAO-145 S1228-061314） */
typedef struct dao_inject_host_audit
{
  uint32 u32HostsFound;    /* 同机实际存在的宿主全局规则文件数（.gemini/.claude/.codex） */
  uint32 u32ManagedHosts;  /* 其中已含合法配对 dao:begin..end 托管块的文件数 */
  uint32 u32Updated;       /* sync-hosts 实际原地刷新托管块的文件数 */
  uint32 u32Conflicts;     /* 检出的残留冲突规则文件数 */
  bool_t bParityOk;        /* 多端块外个人规则整文件逐字节一致性是否通过 */
  bool_t bBlocksUpToDate;  /* 已含托管块是否全部为最新正本 */
  char acBlockSha12[13];   /* 规范 15127B 托管块 SHA-256 前 12 位（未托管或过期时为空串） */
  char acOutsideSha12[13]; /* 一致块外个人规则 SHA-256 前 12 位（漂移或无宿主时为空串） */
} dao_inject_host_audit_st;

/* 宿主机级冲突扫描 + 同机三端块外整文件一致性硬检 + 可选托管块新鲜度校验 */
dao_err_code_et dao_inject_host_audit(dm_in const char *pcHomeOverride,
                                      dm_in bool_t bCheckManagedBlocks,
                                      dm_out dao_inject_host_audit_st *pstRes,
                                      dm_out dao_sb_st *pstDetailOut,
                                      dm_out dao_error_st *pstErr);

/* 无损升级同机已含合法 dao 托管块的宿主全局规则文件（冲突/漂移前置 fail-closed 零写入） */
dao_err_code_et dao_inject_sync_hosts(dm_in const char *pcHomeOverride,
                                      dm_out dao_inject_host_audit_st *pstRes,
                                      dm_out dao_sb_st *pstDetailOut,
                                      dm_out dao_error_st *pstErr);

/* 一键确定性体检（dao doctor，返回 JSON 字符串缓冲，由调用方 dao_sb_free） */
dao_err_code_et dao_doctor_run(dm_in const char *pcRoot, dm_in const char *pcFlow,
                               dm_in const char *pcBinPath, dm_out dao_sb_st *pstOutJson,
                               dm_out bool_t *pbHealthy);

/* dao doctor 扩展选项（DAO-107：支持服务端内部跳过 hub_connectivity 自探活防死锁） */
typedef struct dao_doctor_opt
{
  const char *pcRoot;
  const char *pcFlow;
  const char *pcBinPath;
  bool_t bSkipHubProbe;
} dao_doctor_opt_st;

dao_err_code_et dao_doctor_run_ex(dm_in const dao_doctor_opt_st *pstOpt,
                                  dm_out dao_sb_st *pstOutJson, dm_out bool_t *pbHealthy);

/* 卡库只读体检轻量摘要（DAO-147：dao report kind=卡库体检 / dao queue / dao doctor 单点复用） */
typedef struct dao_card_health_summary
{
  size_t uWeakOrDeclining;
  size_t uHighNaClauses;
  size_t uUnusedActive;
  size_t uTrialReady;
  size_t uStaleJudgments;
  size_t uActionableTotal;
  bool_t bEarlyExit;
  char acVerdict[16];
  char acOneLiner[256];
} dao_card_health_summary_st;

/* 零重复磁盘 I/O：从已加载状态与评分计算单流卡库体检摘要 */
void dao_card_health_summary_from_state(dm_in const dao_lib_st *pstLib,
                                        dm_in const dao_state_st *pstState,
                                        dm_in const dao_config_st *pstCfg,
                                        dm_in const dao_scores_st *pstScores,
                                        dm_in const char *pcFlow,
                                        dm_out dao_card_health_summary_st *pstOut);

/* 本地只读探测指定流的卡库体检摘要（0 写盘、0 网络，供 dao doctor 复用） */
dao_err_code_et dao_card_health_probe(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                      dm_out dao_card_health_summary_st *pstOut,
                                      dm_out dao_error_st *pstErr);

/* ==========================================================================
 * 关联防漏改检查引擎（dao_couple.c，DAO-049：LINT.IfChange + coupled.toml）
 * ========================================================================== */

/* 关联防漏改检查选项 */
typedef struct dao_couple_opt
{
  const char *pcRepo;   /* Git 仓库根目录（NULL 时取当前目录） */
  const char *pcBase;   /* 可选对比基准 ref 或范围 A..B（NULL 时按 staged 或工作区+暂存区对比 HEAD） */
  const char *pcConfig; /* 可选显式 coupled.toml 路径（NULL 时自动探测 ti/coupled.toml 与 .dao/coupled.toml） */
  bool_t bStaged;       /* DM_TRUE 时仅检查 git diff --staged */
  bool_t bStrict;       /* DM_TRUE 时由 CLI 将发现项视为阻断退出码 1 */
  bool_t bDiffFidelity; /* DM_TRUE 时启用 .md 变更只读风险雷达（绝不影响退出码或 ok 判定） */
} dao_couple_opt_st;

/* 关联防漏改单条发现 */
typedef struct dao_couple_finding
{
  char *pcKind;        /* "ifchange" / "coupled_bidir" / "coupled_unidir" */
  char *pcSourceFile;  /* 触发变更的源相对路径（统一 '/' 分隔） */
  char *pcBlock;       /* 块名（IfChange 块名或 coupled 组名，无名时为空串） */
  char *pcTargetFile;  /* 漏改的目标相对路径 */
  char *pcTargetBlock; /* 目标块名（仅 path:block 时非空，否则空串） */
  size_t uLine;        /* 源文件起始行号（coupled.toml 为 0） */
  char *pcMessage;     /* 人类可读中文提醒 */
} dao_couple_finding_st;

/* 只读 Diff 语义保真风险信号（DAO-066，仅线索提示、永不阻断） */
typedef struct dao_fidelity_signal
{
  char *pcKind;    /* "DIFF_SYM" / "DIFF_NUM" / "DIFF_SHRINK" */
  char *pcFile;    /* 变更的 .md 相对路径（统一 '/' 分隔） */
  char *pcToken;   /* 触发线索（消失的符号/阈值片段或缩水摘要） */
  char *pcMessage; /* 人类可读中文只读线索说明 */
} dao_fidelity_signal_st;

/* 关联防漏改检查报告 */
typedef struct dao_couple_report
{
  char *pcRepo;                        /* 规范化 Git 仓库根路径 */
  size_t uChangedFiles;                /* 本次 diff 变更文件数 */
  size_t uCheckedRules;                /* 本次核验的规则条数 */
  dao_couple_finding_st *pstItems;     /* 发现列表 */
  size_t uLen;                         /* 发现条数 */
  size_t uCap;                         /* 容量 */
  dao_fidelity_signal_st *pstFidelity; /* 只读 Diff 保真线索列表（仅 bDiffFidelity 时填充） */
  size_t uFidelityLen;                 /* 保真线索条数 */
  size_t uFidelityCap;                 /* 保真线索容量 */
} dao_couple_report_st;

/* 执行关联防漏改检查（LINT.IfChange/ThenChange + coupled.toml） */
dao_err_code_et dao_couple_check(dm_in const dao_couple_opt_st *pstOpt,
                                 dm_out dao_couple_report_st *pstOut,
                                 dm_out dao_error_st *pstErr);

/* 释放关联防漏改检查报告全部内存 */
void dao_couple_report_free(dm_io dao_couple_report_st *pstRep);

#ifdef __cplusplus
}
#endif

#endif /* DAO_H */
