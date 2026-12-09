# 断点抓现场 QSH 命令模板——参考

> **定位**：承接 qsh-debug §6 的完整内容。方法论（断在"状态被破坏之前"、一轮只抓
> 一个时刻）见 embedded-debug §2；本文件是 QSH 双核固件的裸地址断点命令模板与
> 统一 GDB 接口说明。

## 1. 统一 GDB 接口（★ 优先于手写 .gdb batch 脚本）

`.claude/tools/gdb/gdb_proxy.py`（JSON 输出，agent 易解析），三后端按环境自动降级：

1. **MCP**（agent 工具列表有 `gdb_*` 时最优，需项目根 `.mcp.json` 注册
   `.claude/tools/gdb/gdb_mcp_server.py`）
2. **pygdbmi 交互**（`pip install pygdbmi`，单连接复用，多步会话高效）
3. **batch**（无依赖兜底，每次新进程，等价 §2 裸 gdb 模板）

子命令：`connect --elf` / `load --pc` / `break --addr` / `continue --timeout` /
`read-mem --addr` / `read-reg --name` / `backtrace` / `exec --cmd`（原始命令
万能兜底）/ `status` / `disconnect`；完整用法、JSON 格式与 MCP 注册方式见
`.claude/tools/gdb/README.md`。后端③场景（无 Python 依赖）仍照用 §2 模板。

## 2. QSH 双核固件裸地址断点模板

目标固件无调试信息时用 nm 查符号地址，链接地址 = 加载地址：

```bash
# 找符号地址
riscv64-unknown-elf-nm <build>/target/zephyr/zephyr.elf | grep <symbol>
riscv64-unknown-elf-gdb -q \
  -ex "target remote 127.0.0.1:1025" -ex "file <target>/zephyr/zephyr.elf" \
  -ex "reset" -ex "load" \
  -ex "restore <controller>/zephyr/zephyr.bin binary 0x10000000" \
  -ex "set \$pc=0x100c0000" \
  -ex "break *0x<addr>" -ex "continue" \
  -ex "x/dw 0x<变量地址>" -ex "x/wx 0x<寄存器地址>" \
  -ex "detach" -ex "quit"
```

要点：
- 一轮断点只抓一个时刻；命中后读现场、`detach` 让目标继续跑，避免影响时序
- 变量用 `x/dw`/`x/dh`（有符号），寄存器用 `x/wx`，数组用 `x/Nbx`
- 临时调试脚本（如 probe_*.py）用完必须清理（SKILL.md §8）
- 需要验证"哪个分支被执行"时，直接断在该分支代码处而非回调入口
- **GDB/DS 的 MMIO 读只能取稳定态**（方法见 `debug-knowledge` mcu `gdb-mmio-read-sees-only-stable-state.md`）：
  一次 MMIO 读是 **ms 级**往返，而自主外设（协议引擎、自动 ACK/收发、SIR 状态机）在 CPU 停断点时**仍继续跑**
  ⇒ "在写触发寄存器处下断点 → `si` → 立刻读状态寄存器"读到的是**事务已完成的终态**，瞬态位早被硬件清回 0。
  断点只能判"最终是否到达/清除"；测瞬态握手/时序用示波器或 ns 级探针（`embedded-debug` §3）。
- **`si` 不能写在 gdb 的 `commands` 块里**（会中止命令表）；要单步就用显式
  `continue` / `printf` / `si` / `printf` 序列。`reset` 后再 `hbreak` + `continue` 可确定性重跑一次自测（免重烧）。
