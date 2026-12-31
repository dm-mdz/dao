cmake_minimum_required(VERSION 3.18)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

project(dao
  VERSION 0.2.1
  DESCRIPTION "dao - C11 card library, gate engine & CLI built on DM v3.5.4"
  LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
endif()

option(DAO_ENABLE_ASAN "Enable AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(DAO_BUILD_TESTS "Build dao CTest unit test suite" ON)
option(DM_FETCH_GIT "Fetch DM v3.5.4 via FetchContent when local DM_ROOT is absent" OFF)
set(DM_ROOT "" CACHE PATH "Path to DM v3.5.4+ repository root")
set(DM_GIT_REPO "https://github.com/dm-mdz/dm.git" CACHE STRING "DM public repository URL")
set(DM_GIT_TAG "v3.5.4" CACHE STRING "DM git tag for FetchContent")

# ---- Probe DM_ROOT: explicit -DDM_ROOT -> ENV{DM_ROOT} -> sibling DM -> dm -> DM_simple ----
if(NOT DM_ROOT)
  if(DEFINED ENV{DM_ROOT} AND NOT "$ENV{DM_ROOT}" STREQUAL "")
    set(DM_ROOT "$ENV{DM_ROOT}")
  else()
    foreach(_dm_cand_name IN ITEMS DM dm DM_simple)
      get_filename_component(_dao_cand_dm
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../${_dm_cand_name}" ABSOLUTE)
      if(EXISTS "${_dao_cand_dm}/public/CMakeLists.txt"
         AND EXISTS "${_dao_cand_dm}/public/ext/CMakeLists.txt")
        set(DM_ROOT "${_dao_cand_dm}")
        break()
      endif()
    endforeach()
    if(NOT DM_ROOT)
      foreach(_dm_cand_name IN ITEMS DM dm DM_simple)
        get_filename_component(_dao_cand_dm
          "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../${_dm_cand_name}" ABSOLUTE)
        if(EXISTS "${_dao_cand_dm}/public/CMakeLists.txt")
          set(DM_ROOT "${_dao_cand_dm}")
          break()
        endif()
      endforeach()
    endif()
  endif()
endif()

# ---- Preset DM switches BEFORE add_subdirectory / FetchContent_MakeAvailable ----
set(DM_BUILD_MAIN        OFF CACHE BOOL "" FORCE)
set(DM_BUILD_TESTS       OFF CACHE BOOL "" FORCE)
set(DM_BUILD_PLUG        OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_PROTO_TCP  OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_PROTO_UDP  OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_PROTO_IPC  OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_TLS        OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_MOD        OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_SYS_SCENE  OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_GATHER     OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_FS_TOOLS   ON  CACHE BOOL "" FORCE)
set(DM_EXT_JSON          ON  CACHE BOOL "" FORCE)
set(DM_EXT_PROC          ON  CACHE BOOL "" FORCE)
set(DM_EXT_HTTP          ON  CACHE BOOL "" FORCE)
set(DM_EXT_CRYPTO        OFF CACHE BOOL "" FORCE)
set(DM_EXT_SQLITE        OFF CACHE BOOL "" FORCE)

if(DAO_ENABLE_ASAN AND NOT MSVC)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

if(DM_ROOT AND EXISTS "${DM_ROOT}/public/CMakeLists.txt")
  add_subdirectory("${DM_ROOT}/public" "${CMAKE_BINARY_DIR}/dm_build" EXCLUDE_FROM_ALL)
elseif(DM_FETCH_GIT)
  include(FetchContent)
  FetchContent_Declare(dm_ext
    GIT_REPOSITORY "${DM_GIT_REPO}"
    GIT_TAG "${DM_GIT_TAG}"
    GIT_SUBMODULES_RECURSE ON
    SOURCE_SUBDIR public)
  FetchContent_MakeAvailable(dm_ext)
  set(DM_ROOT "${dm_ext_SOURCE_DIR}")
else()
  message(FATAL_ERROR
    "DM v3.5.4+ root not found. Pass -DDM_ROOT=<path>, set DM_ROOT env var, "
    "or enable -DDM_FETCH_GIT=ON.")
endif()

foreach(_req_ext IN ITEMS dm_ext_json dm_ext_proc dm_ext_http)
  if(NOT TARGET ${_req_ext})
    message(FATAL_ERROR
      "DM v3.5.4+ with public/ext/ required (missing target ${_req_ext} in DM_ROOT=${DM_ROOT}). Sync DM to v3.5.4.")
  endif()
endforeach()

function(dao_apply_strict_flags tgt)
  if(MSVC)
    target_compile_options(${tgt} PRIVATE /W4 /WX)
    target_compile_definitions(${tgt} PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(${tgt} PRIVATE -Wall -Wextra -Werror)
  endif()
endfunction()

# ---- Core static library ----
set(DAO_CORE_SOURCES
  src/core/dao_plat_dm.c
  src/core/dao_util.c
  src/core/dao_json.c
  src/core/dao_toml.c
  src/core/dao_config.c
  src/core/dao_vars.c
  src/core/dao_http_client.c
  src/core/dao_hub_cfg.c
  src/lib/dao_card.c
  src/lib/dao_lib.c
  src/lib/dao_scan.c
  src/lib/dao_check.c
  src/lib/dao_oss.c
  src/lib/dao_init_flow.c
  src/lib/dao_inject.c
  src/lib/dao_doctor.c
  src/lib/dao_couple.c
  src/lib/dao_diff_fidelity.c
  src/engine/dao_records.c
  src/engine/dao_state.c
  src/engine/dao_state_fold.c
  src/engine/dao_score.c
  src/engine/dao_search.c
  src/engine/dao_recommend.c
  src/engine/dao_attr.c
  src/engine/dao_problems.c
  src/engine/dao_session.c
  src/engine/dao_session_gates.c
  src/engine/dao_judge_hook.c
  src/engine/dao_code_gates.c
  src/engine/dao_rework_gate.c
  src/engine/dao_session_ops.c
  src/engine/dao_review.c
  src/engine/dao_evolve.c
  src/engine/dao_write.c
  src/engine/dao_userops.c
  src/engine/dao_settled.c
  src/engine/dao_wall.c
  src/engine/dao_report.c
  src/engine/dao_self_audit.c
  src/engine/dao_sync.c
  src/engine/dao_lock.c
  src/engine/dao_probe.c
  src/engine/dao_model_eval.c
  src/engine/dao_service.c
)

add_library(dao_core STATIC ${DAO_CORE_SOURCES})
target_include_directories(dao_core
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(dao_core PUBLIC dm_static dm_ext_json dm_ext_proc dm_ext_http)
if(UNIX)
  target_link_libraries(dao_core PRIVATE m)
endif()
dao_apply_strict_flags(dao_core)

# ---- Build-time offline web asset embedding (pure CMake, zero Python) ----
set(_dao_web_embed_c "${CMAKE_CURRENT_BINARY_DIR}/dao_web_embed.c")
add_custom_command(
  OUTPUT "${_dao_web_embed_c}"
  COMMAND "${CMAKE_COMMAND}"
    "-DWEB_HTML=${CMAKE_CURRENT_SOURCE_DIR}/web/index.html"
    "-DWEB_CSS=${CMAKE_CURRENT_SOURCE_DIR}/web/inter.css"
    "-DOUT_C=${_dao_web_embed_c}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_web_embed.cmake"
  DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html"
    "${CMAKE_CURRENT_SOURCE_DIR}/web/inter.css"
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_web_embed.cmake"
  COMMENT "Embedding offline web/index.html + web/inter.css into dao_web_embed.c"
  VERBATIM
)
add_custom_target(dao_web_embed_gen DEPENDS "${_dao_web_embed_c}")

# ---- CLI executable ----
add_executable(dao
  src/shell/main.c
  src/shell/dao_mcp.c
  src/shell/dao_hub_client.c
  src/shell/dao_serve_auth.c
  src/shell/dao_serve_proxy.c
  src/shell/dao_serve.c
  "${_dao_web_embed_c}"
)
add_dependencies(dao dao_web_embed_gen)
target_include_directories(dao PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(dao PRIVATE dao_core)
if(WIN32)
  target_link_libraries(dao PRIVATE shell32)
endif()
dao_apply_strict_flags(dao)

# ---- Unit tests (CTest) ----
if(DAO_BUILD_TESTS)
  enable_testing()
  get_filename_component(_dao_repo_root "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
  set(_dao_ctest_local_dir "${CMAKE_CURRENT_BINARY_DIR}/.ctest_dao_local")
  file(MAKE_DIRECTORY "${_dao_ctest_local_dir}")
  function(dao_isolate_test_hub_env tgt)
    set_property(TEST ${tgt} APPEND PROPERTY ENVIRONMENT
      "DAO_HUB_URL="
      "DAO_HUB_TOKEN="
      "DAO_HUB_TOKEN_FILE="
      "BOTFLOW_EVAL_URL="
      "BOTFLOW_EVAL_TOKEN="
      "DAO_JUDGE_HOOK_URL="
      "DAO_LOCAL_DIR=${_dao_ctest_local_dir}")
  endfunction()

  add_executable(test_dao_core test/test_dao_core.c)
  target_include_directories(test_dao_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_core PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_core)
  add_test(NAME test_dao_core COMMAND test_dao_core)
  set_tests_properties(test_dao_core PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>")
  dao_isolate_test_hub_env(test_dao_core)

  add_executable(test_dao_state test/test_dao_state.c)
  target_include_directories(test_dao_state PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_state PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_state)
  add_test(NAME test_dao_state COMMAND test_dao_state)
  set_tests_properties(test_dao_state PROPERTIES
    ENVIRONMENT "DAO_TEST_REPO_ROOT=${_dao_repo_root}")
  dao_isolate_test_hub_env(test_dao_state)

  add_executable(test_dao_engine test/test_dao_engine.c)
  target_include_directories(test_dao_engine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_engine PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_engine)
  add_test(NAME test_dao_engine COMMAND test_dao_engine)
  dao_isolate_test_hub_env(test_dao_engine)

  add_executable(test_dao_golden test/test_dao_golden.c)
  target_include_directories(test_dao_golden PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_golden PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_golden)
  add_test(NAME test_dao_golden COMMAND test_dao_golden)
  set_tests_properties(test_dao_golden PROPERTIES
    ENVIRONMENT "DAO_TEST_REPO_ROOT=${_dao_repo_root}")
  dao_isolate_test_hub_env(test_dao_golden)

  add_executable(test_dao_mcp test/test_dao_mcp.c)
  target_include_directories(test_dao_mcp PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_mcp PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_mcp)
  add_test(NAME test_dao_mcp COMMAND test_dao_mcp)
  set_tests_properties(test_dao_mcp PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>")
  dao_isolate_test_hub_env(test_dao_mcp)

  add_executable(test_dao_serve test/test_dao_serve.c)
  target_include_directories(test_dao_serve PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_serve PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_serve)
  add_test(NAME test_dao_serve COMMAND test_dao_serve)
  set_tests_properties(test_dao_serve PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>;DAO_TEST_REPO_ROOT=${_dao_repo_root}")
  dao_isolate_test_hub_env(test_dao_serve)

  add_executable(test_dao_recommend test/test_dao_recommend.c)
  target_include_directories(test_dao_recommend PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_recommend PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_recommend)
  add_test(NAME test_dao_recommend COMMAND test_dao_recommend)
  dao_isolate_test_hub_env(test_dao_recommend)

  add_executable(test_dao_attr_gates test/test_dao_attr_gates.c)
  target_include_directories(test_dao_attr_gates PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_attr_gates PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_attr_gates)
  add_test(NAME test_dao_attr_gates COMMAND test_dao_attr_gates)
  set_tests_properties(test_dao_attr_gates PROPERTIES
    ENVIRONMENT "DAO_TEST_REPO_ROOT=${_dao_repo_root}")
  dao_isolate_test_hub_env(test_dao_attr_gates)

  add_executable(test_dao_evolve_full test/test_dao_evolve_full.c)
  target_include_directories(test_dao_evolve_full PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_evolve_full PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_evolve_full)
  add_test(NAME test_dao_evolve_full COMMAND test_dao_evolve_full)
  dao_isolate_test_hub_env(test_dao_evolve_full)

  add_executable(test_dao_serve_proxy
    test/test_dao_serve_proxy.c
    src/shell/dao_serve_auth.c
    src/shell/dao_serve_proxy.c
    "${_dao_web_embed_c}"
  )
  add_dependencies(test_dao_serve_proxy dao_web_embed_gen)
  target_include_directories(test_dao_serve_proxy PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_serve_proxy PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_serve_proxy)
  add_test(NAME test_dao_serve_proxy COMMAND test_dao_serve_proxy)
  set_tests_properties(test_dao_serve_proxy PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>")
  dao_isolate_test_hub_env(test_dao_serve_proxy)

  add_executable(test_dao_w_evo test/test_dao_w_evo.c)
  target_include_directories(test_dao_w_evo PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_w_evo PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_w_evo)
  add_test(NAME test_dao_w_evo COMMAND test_dao_w_evo)
  set_tests_properties(test_dao_w_evo PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>")
  dao_isolate_test_hub_env(test_dao_w_evo)

  add_executable(test_dao_sync_guard test/test_dao_sync_guard.c)
  target_include_directories(test_dao_sync_guard PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_sync_guard PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_sync_guard)
  add_test(NAME test_dao_sync_guard COMMAND test_dao_sync_guard)
  set_tests_properties(test_dao_sync_guard PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>;DAO_TEST_REPO_ROOT=${_dao_repo_root}")
  dao_isolate_test_hub_env(test_dao_sync_guard)

  add_executable(test_dao_role_drift test/test_dao_role_drift.c)
  target_include_directories(test_dao_role_drift PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_role_drift PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_role_drift)
  add_test(NAME test_dao_role_drift COMMAND test_dao_role_drift)
  dao_isolate_test_hub_env(test_dao_role_drift)

  add_executable(test_dao_size_rules test/test_dao_size_rules.c)
  target_include_directories(test_dao_size_rules PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_size_rules PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_size_rules)
  add_test(NAME test_dao_size_rules COMMAND test_dao_size_rules)
  set_tests_properties(test_dao_size_rules PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>")
  dao_isolate_test_hub_env(test_dao_size_rules)

  add_executable(test_dao_harness test/test_dao_harness.c)
  target_include_directories(test_dao_harness PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_harness PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_harness)
  add_test(NAME test_dao_harness COMMAND test_dao_harness)
  set_tests_properties(test_dao_harness PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>")
  dao_isolate_test_hub_env(test_dao_harness)

  add_executable(test_dao_w3_denoise test/test_dao_w3_denoise.c)
  target_include_directories(test_dao_w3_denoise PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_w3_denoise PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_w3_denoise)
  add_test(NAME test_dao_w3_denoise COMMAND test_dao_w3_denoise)
  set_tests_properties(test_dao_w3_denoise PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>")
  dao_isolate_test_hub_env(test_dao_w3_denoise)

  add_executable(test_dao_rework_bypass test/test_dao_rework_bypass.c)
  target_include_directories(test_dao_rework_bypass PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_rework_bypass PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_rework_bypass)
  add_test(NAME test_dao_rework_bypass COMMAND test_dao_rework_bypass)
  set_tests_properties(test_dao_rework_bypass PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>")
  dao_isolate_test_hub_env(test_dao_rework_bypass)

  add_executable(test_dao_scale_downgrade
    test/test_dao_scale_downgrade.c
    src/shell/dao_serve_auth.c
    "${_dao_web_embed_c}"
  )
  add_dependencies(test_dao_scale_downgrade dao_web_embed_gen)
  target_include_directories(test_dao_scale_downgrade PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_scale_downgrade PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_scale_downgrade)
  add_test(NAME test_dao_scale_downgrade COMMAND test_dao_scale_downgrade)
  set_tests_properties(test_dao_scale_downgrade PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>")
  dao_isolate_test_hub_env(test_dao_scale_downgrade)

  add_executable(test_dao_hub
    test/test_dao_hub.c
    src/shell/dao_serve_auth.c
    src/shell/dao_hub_client.c
    "${_dao_web_embed_c}"
  )
  add_dependencies(test_dao_hub dao_web_embed_gen)
  target_include_directories(test_dao_hub PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_hub PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_hub)
  add_test(NAME test_dao_hub COMMAND test_dao_hub)
  set_tests_properties(test_dao_hub PROPERTIES
    ENVIRONMENT "DAO_TEST_BIN_PATH=$<TARGET_FILE:dao>;DAO_TEST_REPO_ROOT=${_dao_repo_root}")
  dao_isolate_test_hub_env(test_dao_hub)

  add_executable(test_dao_code_gates test/test_dao_code_gates.c)
  target_include_directories(test_dao_code_gates PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_code_gates PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_code_gates)
  add_test(NAME test_dao_code_gates COMMAND test_dao_code_gates)
  set_tests_properties(test_dao_code_gates PROPERTIES
    ENVIRONMENT "DAO_TEST_REPO_ROOT=${_dao_repo_root}")
  dao_isolate_test_hub_env(test_dao_code_gates)

  add_executable(test_dao_self_audit test/test_dao_self_audit.c)
  target_include_directories(test_dao_self_audit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_dao_self_audit PRIVATE dao_core)
  dao_apply_strict_flags(test_dao_self_audit)
  add_test(NAME test_dao_self_audit COMMAND test_dao_self_audit)
  set_tests_properties(test_dao_self_audit PROPERTIES
    ENVIRONMENT "DAO_TEST_REPO_ROOT=${_dao_repo_root}")
  dao_isolate_test_hub_env(test_dao_self_audit)
endif()
