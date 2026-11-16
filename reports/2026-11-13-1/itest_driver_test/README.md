# driver_test（apps/itest）最终上板验收 — 2026-11-13

固件：build106（cpu1 XIP bram_xip @0x08000000 md5 `bbf461b4…`；
cpu2 @0x08100000 md5 `30705ca3…`），同一会话 `--erase 0 --verify --reset-and-run`。

## 1. `itest run all` — 19 组全绿

```
[itest] summary: pass=17 fail=0 incomplete=0 not run=2
[itest] ===== batch done -> PASS =====
```

| 组 | 结果 | 组 | 结果 |
|---|---|---|---|
| flash | PASS 10/10 | spid（spid 10 + spi 18） | PASS 28/28 |
| i2c | PASS 47/47 | trng | PASS 24/24 |
| i3c | PASS 69/69 | uart | PASS 1/1 |
| iopmp | PASS 7/7 | adc_temper | PASS 10/10 |
| iopmp_probe | NOT RUN（manual） | app_iwdg | PASS 16/16 |
| mbox | PASS 6/6 | dma | PASS 7/7 |
| rtc_timer | PASS 15/15 | i2cf | PASS 19/19 |
| sec_iwdg | PASS 24/24 | pwm | PASS 12/12 |
| sec_iwdg_reset | NOT RUN（destructive） | qspi_flash | PASS 34/34 |
| | | spi_spif（spif 25 + spi_flash 11） | PASS 36/36 |

`itest list` 已把 manual/destructive 组标注为 `[manual]` / `[destructive]` 并打印
观测提示（逐个 `itest run <id>`，看串口 PASS/FAIL 与 `itest summary`）。

## 2. 手动组实测

### iopmp_probe（manual，cpu1 单核组，PASS 1/1）

板子行为：cpu2 读 cpu1 SRAM（0x100c0000）被 IOPMP 拒绝 → Load access fault →
app 看门狗 3 s 复位 → cpu2 重新 ready。判定链原文：

```
[itest] iopmp1 MD_CFG before = 0x00000003
[itest] iopmp1 MD_CFG armed  = 0x00000003
[itest] control: cpu2 read 0x10000000 -> 0x00064197 (allowed, as expected)
[itest] cpu2 got no answer (rc=-116), as expected for a denied access
[itest] cpu2 is back up
[itest] iopmp1 MD_CFG after  = 0x00000013 (changed: violation latched)
[itest] cpu1 read of 0x100c0000 -> 0x100e57b7 (unrestricted, as expected)
[itest] IOPMP: cpu2 denied, cpu1 allowed -> PASS
```

cpu2 侧证据：`reset_reason=9 (APP_IWDT_HART_RESET, watchdog)` + `peer ready`。
探针后紧接 `itest run i3c` = **PASS 69/69**（对核已恢复）。

### app_iwdg_reset（destructive，cpu1 单核组，PASS 1/1）

cpu1 经控制面发 `ITEST_CTRL_HWRESET(APP_IWDG)`：cpu2 装 1 s 看门狗后停喂 → 被
APP_IWDT 复位（对请求无应答）。cpu1 等对核重新 READY 后发 `ITEST_CTRL_RESET_INFO`
核对复位原因：

```
[itest] peer did not answer HWRESET (rc=-116), as expected for a hart reset
[itest] cpu2 is back up
[itest] cpu2 reset reason = 9 (APP_IWDT_HART_RESET)
```

cpu2 侧：`[itest-cpu2] app_iwdg armed (1000 ms), this hart will reset` →
`reset_reason=9 (APP_IWDT_HART_RESET, watchdog)` → `peer ready`。
**不复用 `__noinit` 自证**：cpu2 的 HART 复位会清 SRAM（KNOWN_ISSUES #150）。
复位后紧接 `itest run i3c` = PASS 且窗口内 `mbox: fifo full, channel: 9` 为 0 条
（此前"跑完复位组后控制通道死锁"的副作用已消除）。

## 3. 本次定案的关键根因

1. **IOPMP 从未真正启用**：`CONFIG_IOPMP_LINKEDSEMI` 未开 → 分区条目未编程、
   MD_CFG=0。此时手工置位等于"空表生效"，默认拒绝 APP_CPUI/CPUD 全部访问，
   cpu2 立刻失联（rc=-116、心跳冻结、mbox 满）。修复：打开该 Kconfig（启动即按
   DT 编程并**保持使能**）；iopmp2 补 qspi1(0x40000000+4K) 放行槽，移除本镜像
   不用的 calc_sha（硬件只有 8 槽）。**IOPMP 现在全程保持打开。**
2. **dma 失败是测试场景的跨核共用**：DMAC 中断线与状态寄存器是控制器全局的，
   两个核都初始化同一 DMAC 时 ISR 互抢完成。按 prot 归属表把 dma/spi_spif/pwm
   移到 cpu2、cpu1 不使能 DMAC 后，dma 7/7、**spi_flash 11/11**（原先恒 0/11 的
   DMA RX timeout 同因消失）。
3. **i2cf 4 项失败**：移植时丢了 `i2c_target_driver_register()`，片内 `eeprom@33`
   从未注册。补 SYS_INIT 后 19/19。
4. **i2c 组**升级为 23 项 + wave + speed_matrix；`multi_msg_4`（repeated-START）
   按用户裁定暂时屏蔽，问题单见
   `i2c_repeated_start_multi_msg-驱动问题单.md`。
5. **emmc** 按用户裁定从套件删除（app_cpu_srst=0x3，驱动侧未就绪）。

## 4. 框架侧同批改动

- `itest summary` 前后加 `====` 分隔线 + 空行；`itest list` 增加 manual/destructive
  标注与观测提示。
- `iopmp_probe` 由双核组改为 cpu1 单核组（cpu2 的探针响应服务并入 glue），
  避免"对核被复位导致结果永远收不齐"的结构性 INCOMPLETE。
- 解耦约定与必耦合清单：`apps/itest/TEST-GUIDE.md` §7.2。

## 5. 复现实验

```bash
python scripts/flash_program.py \
  --bin tmp/itest_build/driver/build/cpu1/zephyr/zephyr_flash_bram_xip_lsqsh_evb_2os_cpu1_xip_lsqsh_cpu1.bin@0x08000000 \
  --bin tmp/itest_build/driver/build/cpu2/zephyr/zephyr_flash_lsqsh_evb_2os_lsqsh_cpu2.bin@0x08100000 \
  --erase 0 --verify --reset-and-run
# 串口 COM16(cpu1) / COM18(cpu2)
itest run all
itest run iopmp_probe      # manual
itest run sec_iwdg_reset   # destructive（会复位板子）
```
