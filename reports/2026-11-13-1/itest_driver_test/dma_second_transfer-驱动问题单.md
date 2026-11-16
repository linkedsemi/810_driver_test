# DMA（dmac1）同通道连续第二次传输丢失完成事件 —— 已定性为**测试场景跨核共用**（驱动不改）

> 发现于 2026-11-13 itest `driver_test` 的 `dma` 组（build84）。
> 4 次运行（2 次独立 fresh boot，其中 1 次只跑 dma 组）全部 FAIL。
>
> **结论（2026-11-13 定案）**：不是驱动缺陷。DMAC 的中断线与状态寄存器是控制器全局的，
> 当时 cpu1 的 `spi3/4`、`spif1~4` 的 `dmas` 也让 cpu1 初始化了 dmac1/dmac2，两核 ISR 互抢完成状态。
> 按 prot 模块归属表把 `dma`、`spi_spif`、`pwm` 移到 cpu2（cpu1 不使能任何 DMAC）后，
> build91 实测 `dma PASS 7/7`、`spi_flash 11/11`，全批 pass=17 fail=1（仅 i2cf 既有 4 项）。
> **驱动未改一行**；本文保留为跨核共用的证据与排查记录。

## 场景

- 被测：`dmac1`（`dma@40041000`），固定通道 0，`MEMORY_TO_MEMORY`，256 B，
  `complete_callback_en=1`，`CONFIG_DMA_DW_HW_LLI=y`、`CONFIG_DMA_DW_LLI_POOL_SIZE=2`。
- 用例都是「同一通道上连续两次 config+start」：
  - `test_dma_channel_config_stop`：第一次传输 → `dma_stop` → 再次 config+start
  - `test_dma_transfer_ones_zeros`：zeros 传输 → ones 传输
- 首次传输永远成功；**第二次传输**完成回调不触发。

## 预期

第二次传输同样在毫秒级完成，回调置 `dma_done`，数据一致；通道回到可重新配置状态。

## 实际现象

- 第二次传输 130~250 ms 后超时：`dma_done` 仍为 false。
- 超时前必然出现一行驱动日志：
  `E: dmac@40041000: status_intr = 0`
  （`dw_dma_isr()` 进入时读 `DW_INTR_STATUS == 0` 的伪中断）
- 通道软件状态停在 `DW_DMA_ACTIVE`（日志里的 `currently 3`）；此后同组所有用例的
  `dma_config()` 返回 `-EBUSY(-16)`，形成级联：

  ```
  E: dmac@40041000: channel 0 must be inactive to reconfigure, currently 3
  ```

- 实测两次 fresh boot 的**首次运行都失败**，但先挂的用例不同（一次是第 7 项
  `transfer_ones_zeros`，一次是第 1 项 `channel_config_stop`）⇒ 底层是时序相关的
  偶发条件，不是某条用例写法问题。
- 只有 `test_dma_dmac2_transfer`（不同控制器 dmac2）始终 PASS。

## 证据

- `tmp/itest_build/serial/dma_flaky/console_B_163237.log`
  - 首次失败（6/7）：`START - test_dma_transfer_ones_zeros` → `status_intr = 0` →
    `timeout (ones)`
  - fresh boot 单跑（1/7）：`START - test_dma_channel_config_stop` → `status_intr = 0` →
    `post-stop transfer did not complete`
- 归档：`reports/2026-11-13-1/itest_driver_test/raw_dma_flaky/`
- 对照：build81 的同一条 `dma` 组曾 7/7 PASS 且日志中零条 `status_intr = 0`
  （`raw_build81_all/run81all_B_154129.log`）。两版 `dma_test.c` 完全相同 ⇒ 是潜在时序
  问题，随构建/布局变化而暴露。

## 驱动侧可疑点（读码所得）

`zephyr/drivers/dma/dma_dw_common.c`：

1. `dw_dma_start()` 开头：
   ```c
   if (dw_dma_is_enabled(dev, channel)) {
           goto out;      /* 返回 0，但什么也没做 */
   }
   ```
   若上一次传输后通道使能位未清，第二次 start 会**静默成功但不启动**——与"没有新的完成
   中断、软件状态却已是 ACTIVE"吻合。建议先在此处加日志/断言，确认 `CHAN_EN` 的实际值。
2. `dw_dma_stop()` 的早退分支（`!dw_dma_is_enabled`）不会走
   `CONFIG_DMA_DW_HW_LLI` 的 LLI `DONE` 位清理；而 `dw_dma_config()` 会 `memset` LLI，
   理论上覆盖，但两处状态机对 `CHAN_EN` 的假设需要一次寄存器级核对。
3. `dw_dma_isr()` 在 `DW_INTR_STATUS == 0` 时只打印错误，不返回也不重新确认中断源；
   若这次"伪中断"实际是上一次传输的迟到中断，则第二次传输的完成中断可能与之合并或丢失。

## 建议下一步

1. 在 `dw_dma_start()` 的早退分支与 `dw_dma_isr()` 入口打印
   `CHAN_EN / DW_INTR_STATUS / STATUS_TFR / CTL_HI(DONE)`，一次复现即可定位。
2. 若确认第二次 start 走了早退分支，修 `dma_stop`/完成路径确保 `CHAN_EN` 清零
   （或在 start 前显式写 `DW_DMA_CHAN_EN = DW_CHAN_MASK(channel)` 清位）。
3. 用例侧（非根因，可减少级联噪声）：超时路径补 `dma_stop()`，避免通道留在 ACTIVE
   把后续 6 项带挂。
