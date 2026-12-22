# sec_iwdg_cpu1_test 测试报告

- 工程: sec_iwdg_cpu1_test
- case: case_non_destructive
- 日期: 2026-12-21 18:04:46
- 板级: ls1028_evb@ram/lsqsh/cpu1
- 执行标记: SUCCESSFUL
- 内存兜底: 不适用（本工程无内存兜底）
- 结果: PASS (5/5)

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| test_wdt_disable | ✅ PASS | token | - | - |  |
| test_wdt_invalid_flags | ✅ PASS | token | - | - |  |
| test_wdt_invalid_timeout_min | ✅ PASS | token | - | - |  |
| test_wdt_setup_then_feed | ✅ PASS | token | - | - |  |
| test_wdt_two_timeouts_not_supported | ✅ PASS | token | - | - |  |

## 汇总

OVERALL: PASS
