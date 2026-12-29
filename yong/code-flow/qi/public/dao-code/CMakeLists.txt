cmake_minimum_required(VERSION 3.18)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

project(dao_code
  VERSION 0.1.0
  DESCRIPTION "dao-code - C11 engineering gate and three-ledger engine built on DM v3.5.4"
  LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
endif()

option(DC_ENABLE_ASAN "Enable AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(DC_BUILD_TESTS "Build dao-code CTest unit test suite" ON)
option(DM_FETCH_GIT "Fetch DM v3.5.4 via FetchContent when local DM_ROOT is absent" OFF)
set(DM_ROOT "" CACHE PATH "Path to DM v3.5.4+ repository root")
set(DM_GIT_REPO "https://github.com/dm-mdz/dm.git" CACHE STRING "DM public repository URL")
set(DM_GIT_TAG "v3.5.4" CACHE STRING "DM git tag for FetchContent")

# ---- Probe DM_ROOT: explicit -DDM_ROOT -> ENV{DM_ROOT} -> ../../../../../../{DM,dm,DM_simple} ----
if(NOT DM_ROOT)
  if(DEFINED ENV{DM_ROOT} AND NOT "$ENV{DM_ROOT}" STREQUAL "")
    set(DM_ROOT "$ENV{DM_ROOT}")
  else()
    foreach(_dc_dm_name IN ITEMS DM dm DM_simple)
      get_filename_component(_dc_cand
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../../${_dc_dm_name}" ABSOLUTE)
      if(EXISTS "${_dc_cand}/public/CMakeLists.txt" AND
         EXISTS "${_dc_cand}/public/ext/CMakeLists.txt")
        set(DM_ROOT "${_dc_cand}")
        break()
      endif()
    endforeach()
  endif()
endif()

# ---- Preset DM switches BEFORE add_subdirectory / FetchContent_MakeAvailable ----
set(DM_BUILD_MAIN       OFF CACHE BOOL "" FORCE)
set(DM_BUILD_TESTS      OFF CACHE BOOL "" FORCE)
set(DM_BUILD_PLUG       OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_PROTO_TCP OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_PROTO_UDP OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_PROTO_IPC OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_TLS       ON  CACHE BOOL "" FORCE)
set(DM_ENABLE_MOD       OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_SYS_SCENE OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_GATHER    OFF CACHE BOOL "" FORCE)
set(DM_ENABLE_FS_TOOLS  ON  CACHE BOOL "" FORCE)
set(DM_EXT_JSON         ON  CACHE BOOL "" FORCE)
set(DM_EXT_PROC         ON  CACHE BOOL "" FORCE)
set(DM_EXT_HTTP         ON  CACHE BOOL "" FORCE)
set(DM_EXT_CRYPTO       ON  CACHE BOOL "" FORCE)
set(DM_EXT_SQLITE       OFF CACHE BOOL "" FORCE)

if(DC_ENABLE_ASAN AND NOT MSVC)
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

foreach(_req_ext IN ITEMS dm_ext_json dm_ext_proc dm_ext_http dm_ext_crypto)
  if(NOT TARGET ${_req_ext})
    message(FATAL_ERROR
      "DM v3.5.4+ with public/ext/ required (missing target ${_req_ext} in DM_ROOT=${DM_ROOT}). "
      "Sync DM to v3.5.4.")
  endif()
endforeach()

function(dc_apply_strict_flags target_name)
  if(MSVC)
    target_compile_options(${target_name} PRIVATE /W4 /WX /utf-8)
  else()
    target_compile_options(${target_name} PRIVATE
      -Wall -Wextra -Werror -Wstrict-prototypes -Wmissing-prototypes
      -Wshadow -Wformat=2 -Wundef)
  endif()
endfunction()

# ---- Core & Business Library ----
set(DC_CORE_SOURCES
  src/core/dc_plat_dm.c
  src/core/dc_util.c
  src/core/dc_json.c
  src/core/dc_store.c
  src/mod/code_scope.c
  src/mod/code_doc.c
  src/mod/code_doc_anchor.c
  src/mod/code_tc.c
  src/mod/code_tracker.c
  src/mod/code_gate.c
  src/mod/code_floor_guard.c
  src/mod/code_floor_guard_cram.c
  src/mod/code_floor_guard_foster.c
  src/mod/code_floor_guard_csec.c
  src/mod/code_audit_check.c
  src/mod/code_drift_check.c
  src/mod/code_prose_audit.c
  src/mod/code_sync.c
  src/shell/code_service.c
  src/shell/code_http.c
  src/shell/code_http_upload.c
)

add_library(dao_code_core STATIC ${DC_CORE_SOURCES})
target_include_directories(dao_code_core
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(dao_code_core PUBLIC
  dm_static
  dm_ext_json
  dm_ext_proc
  dm_ext_http
  dm_ext_crypto)
dc_apply_strict_flags(dao_code_core)

# ---- Standalone CLI & Daemon Binary ----
add_executable(dao-code src/shell/main.c)
target_link_libraries(dao-code PRIVATE dao_code_core)
target_include_directories(dao-code PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
dc_apply_strict_flags(dao-code)

# ---- Unit Tests (CTest) ----
if(DC_BUILD_TESTS)
  enable_testing()
  add_executable(test_code_core test/test_code_core.c)
  target_link_libraries(test_code_core PRIVATE dao_code_core)
  target_include_directories(test_code_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  dc_apply_strict_flags(test_code_core)
  add_test(NAME test_code_core COMMAND test_code_core)

  find_program(DAO_BIN_EXE
    NAMES dao
    HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../ti/qi/public/dao-c/build")

  add_executable(test_code_gate test/test_code_gate.c)
  target_link_libraries(test_code_gate PRIVATE dao_code_core)
  target_include_directories(test_code_gate PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  dc_apply_strict_flags(test_code_gate)
  add_test(NAME test_code_gate COMMAND test_code_gate)
  if(DAO_BIN_EXE)
    set_tests_properties(test_code_gate PROPERTIES
      ENVIRONMENT "DC_TEST_BIN_PATH=$<TARGET_FILE:dao-code>;DC_TEST_DAO_BIN=${DAO_BIN_EXE}")
  else()
    set_tests_properties(test_code_gate PROPERTIES
      ENVIRONMENT "DC_TEST_BIN_PATH=$<TARGET_FILE:dao-code>")
  endif()

  add_executable(test_code_sync test/test_code_sync.c)
  target_link_libraries(test_code_sync PRIVATE dao_code_core)
  target_include_directories(test_code_sync PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  dc_apply_strict_flags(test_code_sync)
  add_test(NAME test_code_sync COMMAND test_code_sync)
  set_tests_properties(test_code_sync PROPERTIES
    ENVIRONMENT "DC_TEST_BIN_PATH=$<TARGET_FILE:dao-code>")

  add_executable(test_code_w57 test/test_code_w57.c)
  target_link_libraries(test_code_w57 PRIVATE dao_code_core)
  target_include_directories(test_code_w57 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  dc_apply_strict_flags(test_code_w57)
  add_test(NAME test_code_w57 COMMAND test_code_w57)
  set_tests_properties(test_code_w57 PROPERTIES
    ENVIRONMENT "DC_TEST_BIN_PATH=$<TARGET_FILE:dao-code>")

  add_executable(test_code_floor_guard test/test_code_floor_guard.c)
  target_link_libraries(test_code_floor_guard PRIVATE dao_code_core)
  target_include_directories(test_code_floor_guard PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  dc_apply_strict_flags(test_code_floor_guard)
  add_test(NAME test_code_floor_guard COMMAND test_code_floor_guard)
  set_tests_properties(test_code_floor_guard PROPERTIES
    ENVIRONMENT "DC_TEST_BIN_PATH=$<TARGET_FILE:dao-code>")

  add_executable(test_code_audit_drift test/test_code_audit_drift.c)
  target_link_libraries(test_code_audit_drift PRIVATE dao_code_core)
  target_include_directories(test_code_audit_drift PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  dc_apply_strict_flags(test_code_audit_drift)
  add_test(NAME test_code_audit_drift COMMAND test_code_audit_drift)
  set_tests_properties(test_code_audit_drift PROPERTIES
    ENVIRONMENT "DC_TEST_BIN_PATH=$<TARGET_FILE:dao-code>")

  add_executable(test_code_prose_audit test/test_code_prose_audit.c)
  target_link_libraries(test_code_prose_audit PRIVATE dao_code_core)
  target_include_directories(test_code_prose_audit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  dc_apply_strict_flags(test_code_prose_audit)
  add_test(NAME test_code_prose_audit COMMAND test_code_prose_audit)
  set_tests_properties(test_code_prose_audit PROPERTIES
    ENVIRONMENT "DC_TEST_BIN_PATH=$<TARGET_FILE:dao-code>")
endif()
