# rtc_timer_ls 驱动测试报告

- 工程: rtc_timer_ls_test
- 日期: 2026-12-26 22:32:58
- 板级: ls1028_evb@ram/lsqsh/cpu1
- libc: PICOLIBC
- 环境: tgt_uart=COM31, timeout=90.0s, host=wsl, libc=PICOLIBC

## 测试项结果

| 测试项 | 结果 | 实际(INFO) | 失败原因 | 来源 |
|---|---|---|---|---|
| a_device_ready | PASS |  |  | src=mem |
| a_get_uninitialized | PASS |  |  | src=mem |
| b_get_normalizes_meta | PASS |  |  | src=mem |
| b_set_get_roundtrip | PASS |  |  | src=mem |
| b_time_advances | PASS |  |  | src=mem |
| c_month_bounds | PASS |  |  | src=mem |
| c_year_bounds | PASS |  |  | src=mem |
| d_day_bounds_30day | PASS |  |  | src=mem |
| d_day_bounds_feb_leap | PASS |  |  | src=mem |
| d_day_bounds_feb_nonleap | PASS |  |  | src=mem |
| e_hms_bounds | PASS |  |  | src=mem |
| e_isdst_nsec_bounds | PASS |  |  | src=mem |
| e_wday_bounds | PASS |  |  | src=mem |
| e_yday_bounds | PASS |  |  | src=mem |
| f_day_31_and_rollover_sample | PASS |  |  | src=mem |
