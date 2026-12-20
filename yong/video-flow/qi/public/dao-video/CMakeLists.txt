cmake_minimum_required(VERSION 3.18)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

project(dao_video
  VERSION 0.1.0
  DESCRIPTION "dao-video - C11 deterministic production gate engine built on DM v3.5.4"
  LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
endif()

option(DV_ENABLE_ASAN "Enable AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(DV_BUILD_TESTS "Build dao-video CTest unit test suite" ON)
option(DM_FETCH_GIT "Fetch DM v3.5.4 via FetchContent when local DM_ROOT is absent" OFF)
set(DM_ROOT "" CACHE PATH "Path to DM v3.5.4+ repository root")
set(DM_GIT_REPO "https://github.com/dm-mdz/dm.git" CACHE STRING "DM public repository URL")
set(DM_GIT_TAG "v3.5.4" CACHE STRING "DM git tag for FetchContent")

# ---- Probe DM_ROOT: explicit -DDM_ROOT -> ENV{DM_ROOT} -> ../../../../../../{DM,dm,DM_simple} ----
if(NOT DM_ROOT)
  if(DEFINED ENV{DM_ROOT} AND NOT "$ENV{DM_ROOT}" STREQUAL "")
    set(DM_ROOT "$ENV{DM_ROOT}")
  else()
    foreach(_dv_dm_cand IN ITEMS DM dm DM_simple)
      get_filename_component(_dv_cand_dir
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../../${_dv_dm_cand}" ABSOLUTE)
      if(EXISTS "${_dv_cand_dir}/public/ext/CMakeLists.txt"
         AND EXISTS "${_dv_cand_dir}/public/CMakeLists.txt")
        set(DM_ROOT "${_dv_cand_dir}")
        break()
      endif()
    endforeach()
    if(NOT DM_ROOT)
      foreach(_dv_dm_cand IN ITEMS DM dm DM_simple)
        get_filename_component(_dv_cand_dir
          "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../../${_dv_dm_cand}" ABSOLUTE)
        if(EXISTS "${_dv_cand_dir}/public/CMakeLists.txt")
          set(DM_ROOT "${_dv_cand_dir}")
          break()
        endif()
      endforeach()
    endif()
  endif()
endif()

# ---- Preset DM v3.5.4 switches BEFORE add_subdirectory / FetchContent_MakeAvailable ----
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

if(DV_ENABLE_ASAN AND NOT MSVC)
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

function(dv_apply_strict_flags target_name)
  if(MSVC)
    target_compile_options(${target_name} PRIVATE /W4 /WX /utf-8)
  else()
    target_compile_options(${target_name} PRIVATE
      -Wall -Wextra -Werror -Wstrict-prototypes -Wmissing-prototypes
      -Wshadow -Wformat=2 -Wundef)
  endif()
endfunction()

# ---- Core & Deterministic Gate Library ----
set(DV_CORE_SOURCES
  src/core/dv_plat_dm.c
  src/core/dv_util.c
  src/core/dv_json.c
  src/mod/vid_blacklist.c
  src/mod/vid_aroll.c
  src/mod/vid_sub_diff.c
  src/mod/vid_handoff.c
  src/mod/vid_ledger.c
  src/mod/vid_gate.c
  src/mod/vid_gate_s67.c
  src/shell/vid_service.c
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/mod/vid_spawn.c")
  list(APPEND DV_CORE_SOURCES src/mod/vid_spawn.c)
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/shell/vid_http.c")
  list(APPEND DV_CORE_SOURCES src/shell/vid_http.c)
endif()

add_library(dao_video_core STATIC ${DV_CORE_SOURCES})
target_include_directories(dao_video_core
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(dao_video_core PUBLIC dm_static dm_ext_json dm_ext_proc dm_ext_http)
if(NOT MSVC)
  target_link_libraries(dao_video_core PUBLIC m)
endif()
dv_apply_strict_flags(dao_video_core)

# ---- Standalone CLI Binary (M5.2) ----
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/shell/main.c")
  add_executable(dao-video src/shell/main.c)
  target_link_libraries(dao-video PRIVATE dao_video_core)
  target_include_directories(dao-video PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  dv_apply_strict_flags(dao-video)
endif()

# ---- Unit Tests (CTest) ----
if(DV_BUILD_TESTS)
  enable_testing()
  add_executable(test_vid_rules test/test_vid_rules.c)
  target_link_libraries(test_vid_rules PRIVATE dao_video_core)
  target_include_directories(test_vid_rules PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  dv_apply_strict_flags(test_vid_rules)
  add_test(NAME test_vid_rules COMMAND test_vid_rules)

  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test/test_vid_integ.c" AND TARGET dao-video)
    add_executable(test_vid_integ test/test_vid_integ.c)
    target_link_libraries(test_vid_integ PRIVATE dao_video_core)
    target_include_directories(test_vid_integ PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    dv_apply_strict_flags(test_vid_integ)
    add_test(NAME test_vid_integ COMMAND test_vid_integ)
    set_tests_properties(test_vid_integ PROPERTIES
      ENVIRONMENT "DV_TEST_BIN_PATH=$<TARGET_FILE:dao-video>")
  endif()
endif()
