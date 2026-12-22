# RTC (rtc_ls) 驱动测试报告

- 工程: rtc_ls_test
- 日期: 2026-12-21 12:05:48
- 板级: ls1028_evb@ram/lsqsh/cpu1
- 环境: tgt_uart=COM31, timeout=180.0s, host=wsl

## 测试项结果

| 测试项 | 结果 | 实际(INFO) | 失败原因 | 来源 |
|---|---|---|---|---|
| set_get_roundtrip | PASS | delta_s=0 |  | src=token |
| time_advances | PASS | delta_s=2 |  | src=token |
| invalid_set_args | PASS |  |  | src=token |
| alarm_set_get | PASS |  |  | src=token |
| alarm_fires | PASS | fire1 |  | src=token |
| alarm_invalid_args | PASS |  |  | src=token |
| calibration_roundtrip | PASS | ppb=100000000 |  | src=token |
| calibration_negative | PASS | calib_reg=0x36007ffe,ctrl=0x0000000f |  | src=token |
| calibration_null_arg | PASS |  |  | src=token |
| calendar_rollover | PASS | feb29_to_mar1_leap28 |  | src=token |
