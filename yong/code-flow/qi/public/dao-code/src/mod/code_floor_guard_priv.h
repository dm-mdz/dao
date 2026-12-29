/**
 ******************************************************************************
 * @file    code_floor_guard_priv.h
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 6 私有契约：diff 结构、告警容器与 Cat 6/Cat 7 检测内部接口。
 ******************************************************************************
 */
#ifndef CODE_FLOOR_GUARD_PRIV_H
#define CODE_FLOOR_GUARD_PRIV_H

#include "dc_internal.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef enum
{
  DC__FG_SEV_ERROR = 0,
  DC__FG_SEV_WARN = 1
} dc__fg_sev_et;

typedef struct
{
  uint64 u64Line;
  char *pcText;
  size_t uLen;
} dc__fg_line_st;

typedef struct
{
  dc__fg_line_st *pstItems;
  size_t uLen;
  size_t uCap;
} dc__fg_lines_st;

typedef struct
{
  char *pcPath;
  bool_t bDeleted;
  bool_t bCreated;
  dc__fg_lines_st stAdded;
  dc__fg_lines_st stRemoved;
} dc__fg_file_st;

typedef struct
{
  dc__fg_sev_et eSev;
  const char *pcCategory;
  const char *pcRule;
  char *pcFile;
  uint64 u64Line;
  char acDetail[256];
} dc__fg_finding_st;

typedef struct
{
  dc__fg_finding_st *pstItems;
  size_t uLen;
  size_t uCap;
  int64 i64Errors;
  int64 i64Warns;
} dc__fg_findings_st;

void dc_fg_add_finding(dm_io dc__fg_findings_st *pstFs, dm_in dc__fg_sev_et eSev,
                       dm_in const char *pcCat, dm_in const char *pcRule,
                       dm_in const char *pcFile, dm_in uint64 u64Line,
                       dm_in const char *pcDetail);

bool_t dc_fg_cram_path_eligible(dm_in const char *pcPath);

bool_t dc_fg_is_crammed_line(dm_in const char *pcLine, dm_in size_t uLen,
                             dm_in const char *pcPath);

void dc_fg_check_cat6_crammed(dm_in const dc__fg_file_st *pstFile,
                              dm_io dc__fg_findings_st *pstFs);

bool_t dc_fg_foster_path_eligible(dm_in const char *pcPath);

bool_t dc_fg_is_foster_comment_line(dm_in const char *pcLine, dm_in size_t uLen,
                                    dm_in const char *pcPath);

bool_t dc_fg_is_mechanical_part_filename(dm_in const char *pcPath);

void dc_fg_check_cat7_foster(dm_in const dc__fg_file_st *pstFile,
                             dm_io dc__fg_findings_st *pstFs);

bool_t dc_fg_csec_path_eligible(dm_in const char *pcPath, dm_out bool_t *pbIsCImplOut);

void dc_fg_check_cat8_csec(dm_in const dc__fg_file_st *pstFile,
                           dm_io dc__fg_findings_st *pstFs);

#ifdef __cplusplus
}
#endif

#endif /* CODE_FLOOR_GUARD_PRIV_H */
