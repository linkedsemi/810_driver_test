# i2c 测试覆盖矩阵

**被测对象**：纯 I2C 链路（无 I3C 参与）的功能通路、边界长度、重复起始、
API 复合形态、异常恢复与波形质量。

**拓扑（外部接线）**：
- cpu2 master：i2c5（`i2c@40084000`），I2C5_scl_PJ10 / I2C5_sda_PJ11
- cpu1 slave：i2c6（`i2c@40084400`），I2C6_scl_PJ08 / I2C6_sda_PJ09，地址 **0x58**
- 接线：PJ10↔PJ08、PJ11↔PJ09、共地（与 `i3c_dualcore_test` 同一组物理连线）
- 引脚复用由 i2c5/i2c6 节点 pinctrl-0（board 宏默认生成）在 init 时自动应用

**驱动路径**：`zephyr/drivers/i2c/i2c_ls.c`
- master：`i2c_ls_transfer`（quick command / 多 msg 遍历 / 255B 分块 reload）、
  `i2c_ls_start_or_reload`（START/RELOAD、TX/RX FIFO 填充）、
  `i2c_ls_isr_normal_handle`（TXE/RXNE/TC/TCR/NACK/STOP）、
  `i2c_timing_param_set`（运行时速率档刷写）
- slave：`i2c_target_register` + 逐字节回调
  （write_requested/write_received/read_requested/read_processed/stop）

## 测试项（23 项，双核同名注册）

| 测试项 | 驱动路径(函数+分支) | 维度 | 预期数据 | 预期来源 | 状态 |
|--------|--------------------|------|----------|----------|------|
| write_1 | i2c_ls_transfer 写 + RXNE ISR；target write_requested/write_received | 功能通路 | 从机收 1 帧 / 1 字节，内容 0x80 | 协议约定（pattern） | 待实测 |
| write_8 | 同上；RX FIFO 深度边界（8） | 边界长度 | 1 帧 / 8 字节 0x80..0x87 | 协议约定 | 待实测 |
| write_9 | 同上；RX FIFO 深度+1（RXNE 续取） | 边界长度 | 1 帧 / 9 字节 | 协议约定 | 待实测 |
| write_100 | 同上；跨多轮 FIFO 填充 | 边界长度 | 1 帧 / 100 字节 | 协议约定 | 待实测 |
| write_256 | 同上；`I2C_LS_CNT_MAX=255` 分块边界（255+1） | 边界长度 | 1 帧 / 256 字节 | 驱动源码常量 | 待实测 |
| read_1 | i2c_ls_transfer 读 + TXE ISR；target read_requested | 功能通路 | 主机读回 0xAA；从机供出 1 字节 | 协议约定 | 待实测 |
| read_8 | 同上 | 边界长度 | 读回 0xAA..0xB1；从机供出 8 字节 | 协议约定 | 待实测 |
| read_16 | 同上 | 功能通路 | 读回 16 字节 pattern | 协议约定 | 待实测 |
| read_32 | 同上 | 功能通路 | 读回 32 字节 pattern | 协议约定 | 待实测 |
| read_256 | 同上；TX FIFO 续发 + 255 分块 | 边界长度 | 读回 256 字节 pattern；从机供出 256 字节 | 驱动源码常量 | 待实测 |
| write_read_1 | `i2c_write_read`（2 msg，repeated START） | 功能通路 | 写 1B + 读 1B；从机 write 1 / read 1 | 协议约定 | 待实测 |
| write_read_16 | 同上 | 边界长度 | 写 16B + 读 16B | 协议约定 | 待实测 |
| write_read_32 | 同上 | 边界长度 | 写 32B + 读 32B | 协议约定 | 待实测 |
| write_stop_read_1 | 两笔独立 `i2c_write` + `i2c_read`（中间 STOP） | 功能通路 | 写 1B + 读 1B | 协议约定 | 待实测 |
| write_stop_read_16 | 同上 | 边界长度 | 写 16B + 读 16B | 协议约定 | 待实测 |
| write_stop_read_32 | 同上 | 边界长度 | 写 32B + 读 32B | 协议约定 | 待实测 |
| multi_msg_4 | `i2c_transfer` 4 段（W+R+W+R），TCR 逐段 restart | 功能通路/时序 | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | 协议约定 | 暂时屏蔽（2026-11-13 用户裁定：驱动从机侧不支持 repeated-START 多段，软件适配只支持 2 段读写；缺陷见 `reports/2026-11-13-1/itest_driver_test/i2c_repeated_start_multi_msg-驱动问题单.md`） |
| burst_rw | `i2c_burst_write`（1B 内部地址 + 8B 数据）+ `i2c_burst_read`（1B 内部地址 + 读 8B） | 功能通路 | 从机收 2 个写帧共 10B；读 8B pattern | API 契约（i2c.h） | 待实测 |
| quick_command | `i2c_ls_transfer` 的 `msg->len == 0` 分支（地址 + STOP，无数据） | 功能通路 | 从机 write_requested 被调用且本帧 0 字节 | 驱动源码分支 | 待实测 |
| back_to_back_8x8 | 8 轮无间隔 W8+R8；TC/STOP 背靠背 | 中断/时序 | 从机 8 个写帧 / 64B；8 次读 / 64B | 压力/时序 | 待实测 |
| nack_bad_addr | 访问未注册地址 0x33 → MASTER_NACK_RECEIVED → 恢复写 0x58 | 异常参数/恢复 | 坏地址写返回非 0；恢复写成功且从机收 1B | 驱动源码分支 | 待实测 |
| target_nack_write | 从机 write_received 返回非 0 → 驱动置 CR2 NACK → 主机写失败 → 恢复 | 异常/恢复 | 触发帧被 NACK（主机返回非 0）；恢复写成功 | 驱动源码分支 | 待实测 |
| i2c_wave | i2c_ls_transfer 写读主循环 + 逐字节 slave 回调（20 轮 × 16B） | 功能通路 + 波形观察 | 20 帧写 / 320B、20 次读 / 320B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | 协议约定 | 待实测 |

### 判定口径

- **双核同名项双 PASS** 才算该项 PASS；两核各自输出 ztest 逐项行
  （CTRL 本地、TGT 经 RLOG 单出口转发回主核）。
- CTRL：`zt_run_all()` 按 ztest stats 记账到 `test_results[]`（链接序）。
- TGT：dispatcher 收到 `'E' <id> <result>` 后按 test_id 运行**同名套件**，
  `tgt_finish()` 按协议枚举序记账。`dump_results.py` 因而分两份列表：
  `CTRL_TEST_NAMES`（链接序）、`TGT_TEST_NAMES`（枚举序，从协议头解析）。
- 从机侧校验项：数据帧数 / 数据字节数 / pattern 逐字节 / 读供出字节数；
  主机侧校验每次 API 返回值与读回 pattern。

### 已知边界与风险（实测前先读）

1. **repeated START 覆盖是首次**：`write_read_*` / `multi_msg_4` / `burst_rw`
   走 `i2c_write_read` / 多 msg transfer（第 2 段带 `I2C_MSG_RESTART`）。
   历史 gotcha（`0x50 + repeated-START 单次 2-msg` 总线超时、
   拆成独立两笔即 PASS）提示该路径在 0x50 上曾失败；本项目用基线地址 0x58。
   若这几项实测 FAIL，属**真实发现**（驱动 multi-msg / restart 分支），
   不是用例写错，应作为驱动缺陷登记。
2. **从机读方向的可观测面**：I2C 的读长度由主机 STOP 决定，从机只能统计
   自己经回调供出的字节数（`read_requested` + `read_processed`）。repeated-START
   读段是否触发地址匹配（`read_requested`）由驱动/硬件决定，故
   `write_read_*` / `multi_msg_4` / `burst_rw` 的从机断言只校验
   **供出字节数**，不校验 read_txns 次数；独立读事务（read_*、
   write_stop_read_*、back_to_back、wave）仍校验 `read_txns == 1/8/100`。
3. **不做 `api_neg_paths`**：`i2c_ls_transfer` 入口无参数校验，传 NULL /
   `num_msgs=0` 会直接解引用崩溃（与 I3C 驱动的显式 `-EINVAL` 不同）。
   异常覆盖只做有明确驱动行为的两项（坏地址 NACK、从机 NACK 写）。
4. **RLOG 长行预算**：本工程两核 `RLOG_TEXT_MAX=118` + mbox width 128
   （此前默认 54B 会截断 ztest 逐项行，最坏把 `:FAIL:<name>` 截成假 MISSING）。
5. **TGT 每项结束都出一条 `PROJECT EXECUTION …`**：TGT 每项为独立 ztest 套件（实测完整轮 23 条 = 23 项）。
   根因：`cpu0_i2c_master/src/i2c_master_test.c` 把汇总发送函数 `i2c_ctrl_after()` 注册为
   `ZTEST_SUITE` 第 5 参 **`after`（每用例执行）**，本意是"整轮结束"（应放第 6 参 `teardown`）
   ⇒ 每项发一次 `CMD_PRINT_SUMMARY`，从核 `rlog_emit_done()` 的 DONE 文本被中继打印成该行
   （verdict 取累计 `any_fail`）。**处置方向（未改代码）**：移到 `teardown`。
   采集侧 `run_case_dual._has_completion_marker()` 是 CTRL/TGT **两侧 OR** ⇒ TGT 首条标记之后，
   CTRL 某项内 ≥10 s 间隔就会被判 `done` 提前收窗，尾部项成 `missing`
   （`case_pure_i2c_100k` 实测：停在 `START - read_32`、14 项 missing；复测跑满 23 项）。
   判读见 `KNOWN_ISSUES` #178 / `qsh-test-run` §4.2 第 25 条。

### case 与环境

| case | 总线速率 | 说明 |
|------|----------|------|
| `case_pure_i2c_100k` | 100K | 标准模式 |
| `case_pure_i2c_400k` | 400K | 快速模式（基线） |
| `case_pure_i2c_1m` | 1M | FAST+（驱动 `I2C_SPEED_FAST_PLUS` 分支） |
| `case_pure_i2c_alt_100k_400k` | 100K/400K | 仅 `i2c_wave` 逐轮交替，并硬断言 100K/400K 传输耗时比值 ∈ [2.5, 6] |

全部 case 跑全部 23 项；`i2c_wave` 约 10.3s，其余项毫秒级，
`I2C_CASE_TIMEOUT` 默认 90s（原 60s）留余量。

---

## 独立预期（机器可读）

> 格式 / 判定口径 / 伪独立识别规则见 `common/expect_check.py` 文件头。
> 文法真源：`SPEC_REFERENCE.md` §6.5.6（`expect` 块文法 / op 表 / 三档标签 / 两条纪律）。
> 只登记**不由被测代码算出**的预期；没有确定预期的项显式写 `!none`。
> 来源标签：`handcalc`(手算) `spec`(外部规范/寄存器或 DT 定义) `golden`(黄金向量)
> `crosscheck`(跨来源交叉) `contract`(API 契约值) `driversrc`(转录自被测驱动实现，
> **只证"没变"不证"仍对"**) `samecode`(同源复算，**非独立**) `!none`(无确定预期)。

```expect
# 测试项 | 断言 | 来源标签:说明
write_1 | !none | !none:帧数/字节数/pattern 的合取，无单一标量
write_8 | !none | !none:同上
write_9 | !none | !none:同上
write_100 | !none | !none:同上
write_256 | !none | !none:同上
read_1 | !none | !none:读回 pattern + 从机供出字节数的合取
read_8 | !none | !none:同上
read_16 | !none | !none:同上
read_32 | !none | !none:同上
read_256 | !none | !none:同上
write_read_1 | !none | !none:写段与读段断言的合取
write_read_16 | !none | !none:同上
write_read_32 | !none | !none:同上
write_stop_read_1 | !none | !none:同上
write_stop_read_16 | !none | !none:同上
write_stop_read_32 | !none | !none:同上
multi_msg_4 | !none | !none:2 个写段 + 2 个读段的合取
burst_rw | !none | !none:burst write/read 的合取
quick_command | !none | !none:从机 quick_seen 布尔，非标量上报
back_to_back_8x8 | !none | !none:8 轮计数与 pattern 的合取
nack_bad_addr | !none | !none:"坏地址必须失败 + 恢复成功"是禁止性质
target_nack_write | !none | !none:同上（NACK 触发 + 恢复成功）
i2c_wave | !none | !none:20 轮写读 pattern 的合取；alt case 的 ratio 由固件内硬断言覆盖（同一 expect 块对四个 case 共用，登记它会令非 alt case 误报 NO_ACTUAL）
```
