# I2C 从机 repeated-START 多段传输问题（驱动侧）

> 发现于 2026-11-13 itest `driver_test` 的 `i2c` 组（build81 两轮一致）。
> 该组 49 个执行端里 48 个 PASS，唯一失败项就是本文场景。
> 复现工程：`apps/itest/driver_test`（`itest run i2c`），同一物理接线在
> `projects/i2c` 也复现（4 个 case 全 FAIL 的同一根因）。

## 场景

- 总线：i2c5（master，cpu1）↔ i2c6（slave，地址 0x58，cpu2）
- 一次 `i2c_transfer()` 发 4 段，**段间用 RESTART，STOP 只在最后**：

  | 段 | 方向 | 长度 | 内容 |
  |---|---|---|---|
  | 0 | W | 1 B | 0x80 |
  | 1 | R (RESTART) | 1 B | 主机期望 0xAA |
  | 2 | W (RESTART) | 1 B | 0x80 |
  | 3 | R (RESTART) | 16 B | 主机期望 0xAA..0xB9 |

- 驱动路径：`zephyr/drivers/i2c/i2c_ls.c`
  - 主机：`i2c_ls_transfer` 多 msg 遍历 + `i2c_ls_start_or_reload`
  - 从机：地址匹配分支（`read_requested` / `write_requested`，约 690–725 行）、
    TXE/RXNE 中断分支（约 565–640 行）

## 预期

1. 从机侧：收到 2 个写帧、各 1 字节；共供出 17 个读字节（1 + 16）。
2. 主机侧：第 1 读段得到 0xAA；第 3 段得到 0xAA, 0xAB, …, 0xB9。

## 实际现象

1. **主机读段整体前移 1 字节**：
   `rd[0]=0xAB`（应为 0xAA），随后 `0xAA, 0xAB, 0xAC, …` —— 第 3 段的首字节是
   上一读段遗留的 TX FIFO 残留字节。
2. **从机只识别到 1 个写帧**（`frames=1`），且写 pattern 校验失败
   （`mism=1`）：第 2 个写段的地址匹配/`write_requested` 没有上报，解析状态机
   把它的 0x80 当作上一帧的续传。
3. 同一镜像里**所有单笔写/读、背靠背、burst、quick command、NACK 路径都 PASS**
   —— 说明问题只在「同一 transfer 内 RESTART 分段」这条路径上。

## 证据（append 到报告后）

- `[cpu2] tgt_fail: frames=1 wlen=2 rbytes=16 rtxns=2 mism=1 quick=0 nack=0`
- cpu1：`Assertion failed ... i2c_pure_master.c:125: ctrl_test_end: (ctrl_failed is true)`
  → `multi_msg_4 rd[0] 0xab != 0xaa; rd[1] 0xaa != 0xab; … rd[7] 0xb0 != 0xb1;`
- 串口原始日志：
  `tmp/itest_build/serial/build81/run81_A_153617_clean.txt`（cpu1）、
  `.../run81_B_153617_clean.txt`（cpu2）

## 与驱动实现相关的两个事实（读码所得，未改动驱动）

1. TXE 分支对每次 TXE 都调一次 `read_processed` 并写 `TXDR`
   （`i2c_ls_isr_normal_handle`，约 590–596 行）。实测主机读 N 字节时回调
   **N 或 N+1 次**（末字节 TXE 在 NACK/STOP 前抢跑），多出的字节留在 TX FIFO。
   单笔读因随后有 STOP 不受影响；**RESTART 分段时残留字节会被下一读段取走**，
   即上文现象 1。
2. RXNE 分支里有现成注释与 workaround：
   `workaround begin: slave mode cannot trigger address match interrupt under restart condition`
   → 只在**写**方向调用 `i2c_slave_addr_reenable()`。这与现象 2（第 2 写段未被
   识别）一致：读方向的 RESTART 没有对应处理。

## 建议排查方向（供驱动 owner 判断）

1. RESTART 后读方向：在下一读段的地址阶段重置/判空 TX FIFO，避免上一段的预取
   字节领跑（对应现象 1）。
2. RESTART 后写方向：让第 2 写段重新走一次地址匹配/`write_requested`
   （对应现象 2），而不是只在 RXNE 里 re-enable。
3. 对照实验：把同样的 4 段拆成「W1+STOP、W1+STOP、R1+STOP、R16」独立事务，
   若全部通过即可确认缺陷边界就是「RESTART 不产生 STOP」。

## 影响面

- 只影响从机侧、同一 transfer 内多次 RESTART 的多段场景（多 msg / burst 组合）。
- 单笔读写、背靠背独立事务、NACK 恢复、quick command 均正常（48 项实测 PASS）。
