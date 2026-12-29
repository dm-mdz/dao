#!/usr/bin/env bash
# dao 0.2.1 一键构建（dao + dao-code + dao-video）、技能同步、CTest 门禁与原子安装脚本（macOS / Linux）
# 用法: bash scripts/install.sh [--prefix ~/.local/bin] [--dm-root /path/to/DM] [--prebuilt-bin <path> --prebuilt-sha256 <sha>] [--skip-build] [--skip-tests] [--skip-dao-code] [--skip-dao-code-tests] [--skip-dao-video] [--skip-dao-video-tests] [--no-vars] [--no-doctor]
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
SRC_DIR="${REPO_ROOT}/ti/qi/public/dao-c"
DAO_CODE_SRC_DIR="${REPO_ROOT}/yong/code-flow/qi/public/dao-code"
DAO_VIDEO_SRC_DIR="${REPO_ROOT}/yong/video-flow/qi/public/dao-video"
PREFIX="${HOME}/.local/bin"
DM_ROOT_CLI=""
DM_ROOT_ENV="${DM_ROOT:-}"
DM_GIT_REPO="${DM_GIT_REPO:-https://github.com/dm-mdz/dm.git}"
DM_GIT_TAG="${DM_GIT_TAG:-v3.5.4}"
PREBUILT_BIN=""
PREBUILT_SHA256=""
GEN_VARS=1
SKIP_BUILD=0
SKIP_TESTS=0
SKIP_DAO_CODE=0
SKIP_DAO_CODE_TESTS=0
SKIP_DAO_VIDEO=0
SKIP_DAO_VIDEO_TESTS=0
NO_DOCTOR=0

while [ "$#" -gt 0 ]; do
  case "$1" in
    --prefix)
      if [ "$#" -lt 2 ] || [ -z "${2:-}" ] || [ "${2#-}" != "$2" ]; then
        echo "[dao install] 错误: --prefix 缺少目标目录参数（示例: --prefix ~/.local/bin）" >&2
        exit 1
      fi
      PREFIX="$2"
      shift 2
      ;;
    --dm-root)
      if [ "$#" -lt 2 ] || [ -z "${2:-}" ] || [ "${2#-}" != "$2" ]; then
        echo "[dao install] 错误: --dm-root 缺少路径参数（示例: --dm-root /path/to/DM）" >&2
        exit 1
      fi
      DM_ROOT_CLI="$2"
      shift 2
      ;;
    --prebuilt-bin)
      if [ "$#" -lt 2 ] || [ -z "${2:-}" ] || [ "${2#-}" != "$2" ]; then
        echo "[dao install] 错误: --prebuilt-bin 缺少路径参数（示例: --prebuilt-bin /path/to/dao）" >&2
        exit 1
      fi
      PREBUILT_BIN="$2"
      shift 2
      ;;
    --prebuilt-sha256)
      if [ "$#" -lt 2 ] || [ -z "${2:-}" ] || [ "${2#-}" != "$2" ]; then
        echo "[dao install] 错误: --prebuilt-sha256 缺少校验和参数（12..64 位 hex）" >&2
        exit 1
      fi
      PREBUILT_SHA256="$2"
      shift 2
      ;;
    --skip-build)
      SKIP_BUILD=1
      shift
      ;;
    --skip-tests)
      SKIP_TESTS=1
      shift
      ;;
    --skip-dao-code)
      SKIP_DAO_CODE=1
      shift
      ;;
    --skip-dao-code-tests)
      SKIP_DAO_CODE_TESTS=1
      shift
      ;;
    --skip-dao-video)
      SKIP_DAO_VIDEO=1
      shift
      ;;
    --skip-dao-video-tests)
      SKIP_DAO_VIDEO_TESTS=1
      shift
      ;;
    --no-vars)
      GEN_VARS=0
      shift
      ;;
    --no-doctor)
      NO_DOCTOR=1
      shift
      ;;
    -h|--help)
      echo "用法: bash scripts/install.sh [--prefix <bin_dir>] [--dm-root <dm_path>] [--prebuilt-bin <path> --prebuilt-sha256 <sha>] [--skip-build] [--skip-tests] [--skip-dao-code] [--skip-dao-code-tests] [--skip-dao-video] [--skip-dao-video-tests] [--no-vars] [--no-doctor]"
      echo "底座: 优先探测 --dm-root -> \$DM_ROOT -> ../DM -> ../dm -> ../DM_simple（优先 public/ext/CMakeLists.txt），缺省拉取 DM ${DM_GIT_TAG} (${DM_GIT_REPO})"
      echo "复用: 传入 --prebuilt-bin 与 --prebuilt-sha256（12..64 位 hex）可校验 SHA-256 后跳过重复编译与单测直接原子装机"
      exit 0
      ;;
    *)
      echo "[dao install] 未知参数: $1" >&2
      exit 1
      ;;
  esac
done

echo "[dao install] 仓库目录: ${REPO_ROOT}"
echo "[dao install] 目标目录: ${PREFIX}"

# 0. 核验默认必装基准研发流 yong/code-flow 存在
CODE_FLOW_DIR="${REPO_ROOT}/yong/code-flow"
if [ ! -d "${CODE_FLOW_DIR}" ] || [ ! -f "${CODE_FLOW_DIR}/config.toml" ] || [ ! -f "${CODE_FLOW_DIR}/skill/code-flow/SKILL.md" ]; then
  echo "[dao install] 错误: 缺少默认必装基准研发流 yong/code-flow（需包含 config.toml 与 skill/code-flow/SKILL.md）" >&2
  exit 1
fi
echo "[dao install] 默认必装基准研发流就绪: ${CODE_FLOW_DIR}"

compute_sha256_file() {
  local fpath="$1"
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "${fpath}" | awk '{print tolower($1)}'
  elif command -v shasum >/dev/null 2>&1; then
    shasum -a 256 "${fpath}" | awk '{print tolower($1)}'
  elif command -v openssl >/dev/null 2>&1; then
    openssl dgst -sha256 "${fpath}" | awk '{print tolower($NF)}'
  else
    echo "[dao install] 错误: 未检测到 sha256sum/shasum/openssl，无法校验 --prebuilt-sha256" >&2
    return 1
  fi
}

# 0b. 可选 Build-Once 预编译二进制 SHA-256 校验复用（同机零重复编译）
if [ -n "${PREBUILT_SHA256}" ] && [ -z "${PREBUILT_BIN}" ]; then
  echo "[dao install] 错误: --prebuilt-sha256 必须与 --prebuilt-bin 同时提供" >&2
  exit 1
fi
if [ -n "${PREBUILT_BIN}" ]; then
  if [ -z "${PREBUILT_SHA256}" ]; then
    echo "[dao install] 错误: --prebuilt-bin 必须同时提供 --prebuilt-sha256（12..64 位 hex）" >&2
    exit 1
  fi
  EXPECTED_SHA="$(printf '%s' "${PREBUILT_SHA256}" | tr '[:upper:]' '[:lower:]')"
  EXPECTED_LEN="${#EXPECTED_SHA}"
  if [ "${EXPECTED_LEN}" -lt 12 ] || [ "${EXPECTED_LEN}" -gt 64 ]; then
    echo "[dao install] 错误: --prebuilt-sha256 长度非法 '${PREBUILT_SHA256}'（需 12..64 位 hex）" >&2
    exit 1
  fi
  case "${EXPECTED_SHA}" in
    *[!0-9a-f]*)
      echo "[dao install] 错误: --prebuilt-sha256 包含非十六进制字符 '${PREBUILT_SHA256}'" >&2
      exit 1
      ;;
  esac
  if [ ! -f "${PREBUILT_BIN}" ]; then
    echo "[dao install] 错误: 未找到预编译二进制文件 ${PREBUILT_BIN}" >&2
    exit 1
  fi
  ACTUAL_SHA="$(compute_sha256_file "${PREBUILT_BIN}")"
  if [ -z "${ACTUAL_SHA}" ]; then
    echo "[dao install] 错误: 计算预编译二进制 SHA-256 失败: ${PREBUILT_BIN}" >&2
    exit 1
  fi
  case "${ACTUAL_SHA}" in
    "${EXPECTED_SHA}"*) ;;
    *)
      echo "[dao install] 错误: 预编译二进制 SHA-256 不匹配: ${PREBUILT_BIN} (expected prefix=${EXPECTED_SHA}, actual=${ACTUAL_SHA})" >&2
      exit 1
      ;;
  esac
  echo "[dao install] 复用已校验预编译 dao 二进制: ${PREBUILT_BIN} (sha256=${ACTUAL_SHA:0:12})"
  SKIP_BUILD=1
  SKIP_TESTS=1
fi

HAS_DAO_CODE=0
if [ "${SKIP_DAO_CODE}" -eq 0 ] && [ -f "${DAO_CODE_SRC_DIR}/CMakeLists.txt" ]; then
  HAS_DAO_CODE=1
fi

HAS_DAO_VIDEO=0
if [ "${SKIP_DAO_VIDEO}" -eq 0 ] && [ -f "${DAO_VIDEO_SRC_DIR}/CMakeLists.txt" ]; then
  HAS_DAO_VIDEO=1
fi

# 1-3. 前置工具检查、DM 底座解析与 Release 构建（可由 --skip-build 跳过）
BUILD_DIR="${SRC_DIR}/build-release"
DAO_CODE_BUILD_DIR="${DAO_CODE_SRC_DIR}/build-release"
DAO_VIDEO_BUILD_DIR="${DAO_VIDEO_SRC_DIR}/build-release"

if [ "${SKIP_BUILD}" -eq 0 ]; then
  if ! command -v cmake >/dev/null 2>&1; then
    echo "[dao install] 错误: 未检测到 cmake。请先安装：" >&2
    echo "  macOS: brew install cmake ninja" >&2
    echo "  Ubuntu/Debian: sudo apt install cmake ninja-build gcc" >&2
    exit 1
  fi

  CC_FOUND=""
  for c in cc clang gcc; do
    if command -v "$c" >/dev/null 2>&1; then
      CC_FOUND="$c"
      break
    fi
  done
  if [ -z "${CC_FOUND}" ]; then
    echo "[dao install] 错误: 未检测到 C11 编译器 (cc/clang/gcc)。" >&2
    exit 1
  fi

  GEN_ARGS=()
  if command -v ninja >/dev/null 2>&1; then
    GEN_ARGS=(-G Ninja)
  else
    GEN_ARGS=(-G "Unix Makefiles")
  fi

  PARENT_DIR="$(cd "${REPO_ROOT}/.." && pwd)"
  DM_CANDIDATES=()
  if [ -n "${DM_ROOT_CLI}" ]; then
    DM_CANDIDATES+=("${DM_ROOT_CLI}")
  fi
  if [ -n "${DM_ROOT_ENV}" ]; then
    DM_CANDIDATES+=("${DM_ROOT_ENV}")
  fi
  DM_CANDIDATES+=("${PARENT_DIR}/DM" "${PARENT_DIR}/dm" "${PARENT_DIR}/DM_simple")

  RESOLVED_DM=""
  for cand in "${DM_CANDIDATES[@]}"; do
    if [ -f "${cand}/public/ext/CMakeLists.txt" ] && [ -f "${cand}/public/CMakeLists.txt" ]; then
      RESOLVED_DM="$(cd "${cand}" && pwd)"
      break
    fi
  done
  if [ -z "${RESOLVED_DM}" ]; then
    for cand in "${DM_CANDIDATES[@]}"; do
      if [ -f "${cand}/public/CMakeLists.txt" ]; then
        RESOLVED_DM="$(cd "${cand}" && pwd)"
        break
      fi
    done
  fi

  CMAKE_DM_ARGS=()
  if [ -n "${RESOLVED_DM}" ]; then
    echo "[dao install] 使用本地 DM_ROOT: ${RESOLVED_DM}"
    CMAKE_DM_ARGS+=("-DDM_ROOT=${RESOLVED_DM}")
  else
    echo "[dao install] 本地未检测到 DM v3.5.4（已探测 ../DM、../dm、../DM_simple），启用 -DDM_FETCH_GIT=ON 自动拉取 ${DM_GIT_REPO} (${DM_GIT_TAG})..."
    CMAKE_DM_ARGS+=("-DDM_FETCH_GIT=ON" "-DDM_GIT_REPO=${DM_GIT_REPO}" "-DDM_GIT_TAG=${DM_GIT_TAG}")
  fi

  BUILD_TESTS_FLAG="ON"
  if [ "${SKIP_TESTS}" -eq 1 ]; then
    BUILD_TESTS_FLAG="OFF"
  fi
  DAO_CODE_TESTS_FLAG="ON"
  if [ "${SKIP_TESTS}" -eq 1 ] || [ "${SKIP_DAO_CODE_TESTS}" -eq 1 ]; then
    DAO_CODE_TESTS_FLAG="OFF"
  fi
  DAO_VIDEO_TESTS_FLAG="ON"
  if [ "${SKIP_TESTS}" -eq 1 ] || [ "${SKIP_DAO_VIDEO_TESTS}" -eq 1 ]; then
    DAO_VIDEO_TESTS_FLAG="OFF"
  fi

  echo "[dao install] 开始 Release 编译 dao (${BUILD_DIR}, tests=${BUILD_TESTS_FLAG})..."
  cmake -S "${SRC_DIR}" -B "${BUILD_DIR}" "${GEN_ARGS[@]}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DDAO_BUILD_TESTS="${BUILD_TESTS_FLAG}" \
    "${CMAKE_DM_ARGS[@]}"
  cmake --build "${BUILD_DIR}" --parallel

  if [ "${HAS_DAO_CODE}" -eq 1 ]; then
    echo "[dao install] 开始 Release 编译 dao-code (${DAO_CODE_BUILD_DIR}, tests=${DAO_CODE_TESTS_FLAG})..."
    cmake -S "${DAO_CODE_SRC_DIR}" -B "${DAO_CODE_BUILD_DIR}" "${GEN_ARGS[@]}" \
      -DCMAKE_BUILD_TYPE=Release \
      -DDC_BUILD_TESTS="${DAO_CODE_TESTS_FLAG}" \
      "${CMAKE_DM_ARGS[@]}"
    cmake --build "${DAO_CODE_BUILD_DIR}" --parallel
  fi

  if [ "${HAS_DAO_VIDEO}" -eq 1 ]; then
    echo "[dao install] 开始 Release 编译 dao-video (${DAO_VIDEO_BUILD_DIR}, tests=${DAO_VIDEO_TESTS_FLAG})..."
    cmake -S "${DAO_VIDEO_SRC_DIR}" -B "${DAO_VIDEO_BUILD_DIR}" "${GEN_ARGS[@]}" \
      -DCMAKE_BUILD_TYPE=Release \
      -DDV_BUILD_TESTS="${DAO_VIDEO_TESTS_FLAG}" \
      "${CMAKE_DM_ARGS[@]}"
    cmake --build "${DAO_VIDEO_BUILD_DIR}" --parallel
  fi
fi

if [ -n "${PREBUILT_BIN}" ]; then
  BUILT_BIN="${PREBUILT_BIN}"
  if [ ! -f "${BUILT_BIN}" ]; then
    echo "[dao install] 错误: 未找到预编译产物 ${BUILT_BIN}" >&2
    exit 1
  fi
else
  BUILT_BIN="${BUILD_DIR}/dao"
  if [ ! -x "${BUILT_BIN}" ]; then
    echo "[dao install] 错误: 未找到编译产物 ${BUILT_BIN}" >&2
    exit 1
  fi
fi

BUILT_DAO_CODE=""
if [ "${HAS_DAO_CODE}" -eq 1 ]; then
  if [ -x "${DAO_CODE_BUILD_DIR}/dao-code" ]; then
    BUILT_DAO_CODE="${DAO_CODE_BUILD_DIR}/dao-code"
  elif [ "${SKIP_BUILD}" -eq 0 ]; then
    echo "[dao install] 错误: 未找到编译产物 ${DAO_CODE_BUILD_DIR}/dao-code" >&2
    exit 1
  fi
fi

BUILT_DAO_VIDEO=""
if [ "${HAS_DAO_VIDEO}" -eq 1 ]; then
  if [ -x "${DAO_VIDEO_BUILD_DIR}/dao-video" ]; then
    BUILT_DAO_VIDEO="${DAO_VIDEO_BUILD_DIR}/dao-video"
  elif [ "${SKIP_BUILD}" -eq 0 ]; then
    echo "[dao install] 错误: 未找到编译产物 ${DAO_VIDEO_BUILD_DIR}/dao-video" >&2
    exit 1
  fi
fi

# 4. 原始字节同步全部技能与 5 处 SG4 宿主 SKILL.md（置于 CTest 之前，根治 SG4 死锁）
CLEANUP_TMP_FILE=""
trap 'if [ -n "${CLEANUP_TMP_FILE:-}" ]; then rm -f "${CLEANUP_TMP_FILE}"; fi' EXIT

sync_file_atomic() {
  local src="$1"
  local dst="$2"
  local mode="$3"
  local do_sign="${4:-0}"
  local dst_dir
  dst_dir="$(dirname "${dst}")"
  mkdir -p "${dst_dir}"
  if [ "${do_sign}" -eq 0 ] && [ -f "${dst}" ] && cmp -s "${src}" "${dst}" 2>/dev/null; then
    return 0
  fi
  local tmp="${dst}.tmp.$$"
  CLEANUP_TMP_FILE="${tmp}"
  cp "${src}" "${tmp}"
  chmod "${mode}" "${tmp}"
  if [ "${do_sign}" -eq 1 ] && [ "$(uname -s)" = "Darwin" ] && command -v codesign >/dev/null 2>&1; then
    if ! codesign --force --sign - "${tmp}" >/dev/null 2>&1; then
      echo "[dao install] WARN: codesign failed for ${tmp}" >&2
    fi
  fi
  mv -f "${tmp}" "${dst}"
  CLEANUP_TMP_FILE=""
}

SKILL_NAMES=("dao" "code-flow" "video-flow" "novel-flow" "theme-flow" "ops-flow")
SKILL_SRCS=(
  "${REPO_ROOT}/ti/skill/dao/SKILL.md"
  "${REPO_ROOT}/yong/code-flow/skill/code-flow/SKILL.md"
  "${REPO_ROOT}/yong/video-flow/skill/video-flow/SKILL.md"
  "${REPO_ROOT}/yong/novel-flow/skill/novel-flow/SKILL.md"
  "${REPO_ROOT}/yong/theme-flow/skill/theme-flow/SKILL.md"
  "${REPO_ROOT}/yong/ops-flow/skill/ops-flow/SKILL.md"
)
PRIMARY_SKILL_ROOTS=(
  "${HOME}/.gemini/config/plugins/dao/skills"
  "${HOME}/.codex/skills"
  "${HOME}/.claude/skills"
)

for root_dir in "${PRIMARY_SKILL_ROOTS[@]}"; do
  for idx in "${!SKILL_NAMES[@]}"; do
    src_f="${SKILL_SRCS[$idx]}"
    if [ -f "${src_f}" ]; then
      sync_file_atomic "${src_f}" "${root_dir}/${SKILL_NAMES[$idx]}/SKILL.md" 0644 0
    fi
  done
done

DAO_SKILL_SRC="${REPO_ROOT}/ti/skill/dao/SKILL.md"
if [ -f "${DAO_SKILL_SRC}" ]; then
  OPTIONAL_DAO_ROOTS=(
    "${HOME}/.gemini/antigravity/skills"
    "${HOME}/.config/opencode/skills"
    "${HOME}/.agents/skills"
    "${REPO_ROOT}/.agents/skills"
  )
  for opt_root in "${OPTIONAL_DAO_ROOTS[@]}"; do
    if [ -d "${opt_root}" ] || [ -f "${opt_root}/dao/SKILL.md" ]; then
      sync_file_atomic "${DAO_SKILL_SRC}" "${opt_root}/dao/SKILL.md" 0644 0
    fi
  done
fi
echo "[dao install] 已原始字节同步 SKILL.md 至全部已存在宿主目录。"

run_clean_dao_env() {
  (
    local clean_local_dir
    clean_local_dir="$(mktemp -d "${TMPDIR:-/tmp}/dao_clean_local.XXXXXX")"
    trap 'rm -rf "${clean_local_dir}"' EXIT
    unset ANTIGRAVITY_CONVERSATION_ID ANTIGRAVITY_TRAJECTORY_ID ANTIGRAVITY_APP_DATA_DIR \
      CODEX_THREAD_ID CODEX_SESSION_ID OPENCODE_SESSION_ID \
      DAO_TRANSCRIPT_PATH DAO_FLOW DAO_ROOT DAO_ORCHESTRATOR \
      DAO_HUB_URL DAO_HUB_TOKEN DAO_HUB_TOKEN_FILE DAO_HOME_OVERRIDE
    local v
    for v in "${!BOTFLOW_@}"; do
      unset "${v}"
    done
    DAO_LOCAL_DIR="${clean_local_dir}" "$@"
  )
}

run_clean_dao_env_isolated_home() {
  (
    local clean_local_dir clean_home_dir
    clean_local_dir="$(mktemp -d "${TMPDIR:-/tmp}/dao_clean_local.XXXXXX")"
    clean_home_dir="$(mktemp -d "${TMPDIR:-/tmp}/dao_clean_home.XXXXXX")"
    trap 'rm -rf "${clean_local_dir}" "${clean_home_dir}"' EXIT
    unset ANTIGRAVITY_CONVERSATION_ID ANTIGRAVITY_TRAJECTORY_ID ANTIGRAVITY_APP_DATA_DIR \
      CODEX_THREAD_ID CODEX_SESSION_ID OPENCODE_SESSION_ID \
      DAO_TRANSCRIPT_PATH DAO_FLOW DAO_ROOT DAO_ORCHESTRATOR \
      DAO_HUB_URL DAO_HUB_TOKEN DAO_HUB_TOKEN_FILE
    local v
    for v in "${!BOTFLOW_@}"; do
      unset "${v}"
    done
    DAO_LOCAL_DIR="${clean_local_dir}" DAO_HOME_OVERRIDE="${clean_home_dir}" "$@"
  )
}

# 5. 运行 CTest 门禁（位于技能同步之后、替换已装二进制之前；隔离调用方宿主会话探测、流、BotFlow 与家目录防污染单测）
if [ "${SKIP_BUILD}" -eq 0 ] && [ "${SKIP_TESTS}" -eq 0 ]; then
  echo "[dao install] 运行 dao CTest 套件..."
  run_clean_dao_env_isolated_home ctest --test-dir "${BUILD_DIR}" --output-on-failure
  if [ "${HAS_DAO_CODE}" -eq 1 ] && [ "${SKIP_DAO_CODE_TESTS}" -eq 0 ]; then
    echo "[dao install] 运行 dao-code CTest 套件..."
    run_clean_dao_env_isolated_home ctest --test-dir "${DAO_CODE_BUILD_DIR}" --output-on-failure
  fi
  if [ "${HAS_DAO_VIDEO}" -eq 1 ] && [ "${SKIP_DAO_VIDEO_TESTS}" -eq 0 ]; then
    echo "[dao install] 运行 dao-video CTest 规则套件（test_vid_rules；test_vid_integ 待 dao-video 适配 0.2.1 ti/config.toml 沙箱）..."
    run_clean_dao_env_isolated_home ctest --test-dir "${DAO_VIDEO_BUILD_DIR}" -R "^test_vid_rules$" --output-on-failure
  fi
fi

# 6. 原子安装到系统盘（macOS 自动 ad-hoc codesign + mv 防止覆盖运行中二进制触发 SIGKILL）
mkdir -p "${PREFIX}"
sync_file_atomic "${BUILT_BIN}" "${PREFIX}/dao" 0755 1
echo "[dao install] 已原子安装: ${PREFIX}/dao"

if [ -n "${BUILT_DAO_CODE}" ]; then
  sync_file_atomic "${BUILT_DAO_CODE}" "${PREFIX}/dao-code" 0755 1
  echo "[dao install] 已原子安装: ${PREFIX}/dao-code"
fi

if [ -n "${BUILT_DAO_VIDEO}" ]; then
  sync_file_atomic "${BUILT_DAO_VIDEO}" "${PREFIX}/dao-video" 0755 1
  echo "[dao install] 已原子安装: ${PREFIX}/dao-video"
fi

PROBE_SCRIPT="${REPO_ROOT}/ti/qi/public/tools/dao_probe_opencode.py"
if [ -f "${PROBE_SCRIPT}" ]; then
  sync_file_atomic "${PROBE_SCRIPT}" "${PREFIX}/dao_probe_opencode.py" 0755 0
  echo "[dao install] 已原子安装: ${PREFIX}/dao_probe_opencode.py"
fi

CUA_BATCH_SCRIPT="${REPO_ROOT}/ti/qi/public/tools/cua_batch_runner.py"
if [ -f "${CUA_BATCH_SCRIPT}" ]; then
  sync_file_atomic "${CUA_BATCH_SCRIPT}" "${PREFIX}/cua_batch_runner.py" 0755 0
  echo "[dao install] 已原子安装: ${PREFIX}/cua_batch_runner.py"
fi

json_escape() {
  local s="$1"
  s="${s//\\/\\\\}"
  s="${s//\"/\\\"}"
  printf '%s' "${s}"
}

# 7. 自动生成本机最小 vars.json（若尚不存在，绝不覆盖已有文件）
if [ "${GEN_VARS}" -eq 1 ]; then
  RAW_HOST="$(hostname -s 2>/dev/null || hostname || echo LOCAL)"
  UPPER_HOST="$(printf '%s' "${RAW_HOST}" | tr '[:lower:]' '[:upper:]' | tr -cs 'A-Z0-9_-' '_' | sed 's/^_*//; s/_*$//')"
  [ -n "${UPPER_HOST}" ] || UPPER_HOST="LOCAL"
  VARS_DIR="${REPO_ROOT}/ti/qi/private/config"
  VARS_FILE="${VARS_DIR}/${UPPER_HOST}.vars.json"
  if [ ! -f "${VARS_FILE}" ]; then
    if [ ! -d "${VARS_DIR}" ]; then
      if ! mkdir -p "${VARS_DIR}" 2>/dev/null; then
        echo "[dao install] WARN: cannot create ${VARS_DIR} (read-only?), skipping vars.json" >&2
      fi
    fi
    if [ -d "${VARS_DIR}" ] && [ -w "${VARS_DIR}" ]; then
      ESC_HOST="$(json_escape "${UPPER_HOST}")"
      ESC_ROOT="$(json_escape "${REPO_ROOT}")"
      ESC_PREFIX="$(json_escape "${PREFIX}")"
      ESC_WORK="$(json_escape "$(dirname "${REPO_ROOT}")")"
      cat > "${VARS_FILE}" <<EOF
{
  "host": "${ESC_HOST}",
  "vars": {
    "DAO_ROOT": "${ESC_ROOT}",
    "BIN_DIR": "${ESC_PREFIX}",
    "WORK_ROOT": "${ESC_WORK}"
  }
}
EOF
      echo "[dao install] 已自动生成本机变量配置: ${VARS_FILE}"
    fi
  else
    echo "[dao install] 已保留既有变量配置: ${VARS_FILE}"
  fi
fi

# 8. 配置 git core.hooksPath = .githooks
if [ -e "${REPO_ROOT}/.git" ] && command -v git >/dev/null 2>&1; then
  if ! git -C "${REPO_ROOT}" config core.hooksPath .githooks; then
    echo "[dao install] WARN: git config core.hooksPath failed" >&2
  fi
  for hf in commit-msg pre-commit pre-push setup_hooks.sh; do
    if [ -f "${REPO_ROOT}/.githooks/${hf}" ]; then
      if ! chmod +x "${REPO_ROOT}/.githooks/${hf}"; then
        echo "[dao install] WARN: chmod +x failed for ${hf}" >&2
      fi
    fi
  done
  echo "[dao install] 已配置 git core.hooksPath = .githooks"
fi

# 9. 全流卡库检查、同机宿主规则同步/审计与环境体检
echo ""
run_clean_dao_env "${PREFIX}/dao" --root "${REPO_ROOT}" check --all-flows
SYNC_JSON_OUT="$(run_clean_dao_env "${PREFIX}/dao" inject-agents --sync-hosts --json)" || {
  rc=$?
  echo "${SYNC_JSON_OUT}" >&2
  echo "[dao install] 错误: dao inject-agents --sync-hosts 失败 (exit=${rc})" >&2
  exit "${rc}"
}
SYNC_UPDATED="$(printf '%s' "${SYNC_JSON_OUT}" | sed -n 's/.*"updated"[[:space:]]*:[[:space:]]*\([0-9][0-9]*\).*/\1/p' | head -n 1)"
SYNC_BLK_SHA="$(printf '%s' "${SYNC_JSON_OUT}" | sed -n 's/.*"block_sha12"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)"
SYNC_OUT_SHA="$(printf '%s' "${SYNC_JSON_OUT}" | sed -n 's/.*"outside_sha12"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)"
SYNC_DETAIL="$(printf '%s' "${SYNC_JSON_OUT}" | sed -n 's/.*"detail"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)"
[ -n "${SYNC_UPDATED}" ] || SYNC_UPDATED=0
echo "OK  sync-hosts (${SYNC_DETAIL:-ok}, block_sha12=${SYNC_BLK_SHA}, outside_sha12=${SYNC_OUT_SHA})"
if [ "${SYNC_UPDATED}" -gt 0 ] && [ -n "${SYNC_OUT_SHA}" ] && [ "${SYNC_OUT_SHA}" != "e3b0c44298fc" ]; then
  echo "========================================================================"
  echo "[ACTION_REQUIRED: AGENTS_RECONCILE]"
  echo "Host AGENTS.md managed dao block updated (updated=${SYNC_UPDATED}, block_sha12=${SYNC_BLK_SHA}, outside_sha12=${SYNC_OUT_SHA})."
  echo "User custom rules exist outside the dao block; never silently delete them,"
  echo "and do not leave duplicate or conflicting instructions across the boundary."
  echo "Next step: ask your AI agent to reconcile & merge outside-block user rules"
  echo "with the updated dao block, and confirm any ambiguous conflicts with the user."
  echo "========================================================================"
fi
run_clean_dao_env "${PREFIX}/dao" inject-agents --host-audit

if [ "${NO_DOCTOR}" -eq 0 ]; then
  echo ""
  if ! "${PREFIX}/dao" --root "${REPO_ROOT}" --flow code-flow doctor; then
    echo "[dao install] WARN: doctor exited non-zero" >&2
  fi
fi

echo ""
case ":${PATH}:" in
  *":${PREFIX}:"*) ;;
  *)
    echo "[dao install] 提示: ${PREFIX} 尚未加入 PATH，可执行："
    echo "  export PATH=\"${PREFIX}:\$PATH\""
    ;;
esac
echo "[dao install] 安装完成！可在 AI 对话里直接说：帮我用 dao 看下当前环境状态。"
