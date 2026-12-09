---
name: qsh-debug
description: QSH 环境实操：DebugServer/GDB 连接、双核两遍烧录、串口识别采集、常见问题速查。连不上 / 烧不进 / 抓不到时调用；通用调试方法论见 embedded-debug，跑用例见 qsh-test-run。
---

# QSH 驱动 debug 调试（驱动有问题时，QSH 环境实操）

覆盖本环境（LSQSH EVB 双核）的**连得上、烧得进、抓得到**实操。与硬件无关的方法论
（分层定位/断点/探针/坑沉淀）统一在 `embedded-debug`；构建跑用例在 `qsh-test-run`，
工程规范以 `810_driver_test/CLAUDE.md` 为准。

**详细参考（按需读，不必全载）**：[ref-self-heal.md](ref-self-heal.md) 预检+自愈阶梯 ·
[ref-flash-variants.md](ref-flash-variants.md) 单核/flash boot 烧录变体 ·
[ref-gdb-breakpoint.md](ref-gdb-breakpoint.md) 断点模板 ·
[ref-scons-hal-verify.md](ref-scons-hal-verify.md) scons/HAL 验证

## 0. 调试总流程（先走流程，再动手）

```text
1. 确认环境   §1-3：DebugServer 在跑、能烧录、串口有 banner（全 ? 先清连接残留）；
              ★ 环境检查**有界**：烧录成功但串口静默 ⇒ 按固件挂死处理，先抓 CPU
              （embedded-debug §2.1 / debug-knowledge riscv 域），**不循环查串口**
2. 复现抓现象  qsh-test-run §3：dbg_run.py + token/SUMMARY；--raw 看原始日志
3. 分层定位   embedded-debug §1（自上而下应用→驱动→硬件；QSH 补充见 §5 注）
4. 断点抓现场 embedded-debug §2/§2.1 方法 + 本 skill §6 QSH 命令模板
5. 修复 → 验证 → 探针清理（embedded-debug §4 + 本 skill §8）→ 沉淀（embedded-debug §6）
```

## 1. 链路与真相（实测，多次纠正过，勿再写错）

```text
riscv64-unknown-elf-gdb ──TCP 127.0.0.1:1025──► XuanTie DebugServerConsole.exe（PC 进程）
                                                          │ JTAG
                                                          ▼
                                                    LSQSH EVB（cpu1 + cpu2）
```

| 结论 | 说明 |
|---|---|
| 1025 端口由 **PC 进程** 提供 | `C:\uaer_app\debug_server\bin\DebugServerConsole.exe`，端口在 `bin\default.ini` 的 `SOCKETPORT=1025`。**不是 CKLink 固件内置**，DebugServer 不启动就没有 1025 |
| 在线判定 = GDB 连一次 | `riscv64-unknown-elf-gdb -ex "target remote 127.0.0.1:1025" ...` 出现 "Remote debugging" 即通。**不要用 netstat 判离线**（用户明确纠正过）。**★ -batch 模式不打印 "Remote debugging"**：改判 `detached` 或 `Remote target`（`re.search(r"detached|remote target", combined, re.I)`），或判退出码 0 即可（实测） |
| 连接地址写 `127.0.0.1:1025` | 用户指定格式；脚本内 `GDB_HOST, GDB_PORT = "127.0.0.1", "1025"` |

## 2. DebugServer 启动 / 冲突 / 残留

### 2.1 启动
```bash
cd ${DEBUG_SERVER_PATH}/bin && ./DebugServerConsole.exe &
```

### 2.2 启动失败：CKLINK may be used by other program
FlashProgrammer（GUI `CSKYFlashProgrammer.exe` 或 CLI 烧录 `flash_program.py`）
占用了 CKLink。处理：
```bash
tasklist | grep -i -E "cskyflash|debugserver"   # 找占用进程
taskkill //F //PID <pid>       # 杀后重启 DebugServer
```
> 互斥是双向的：烧 flash 前 DebugServer 也必须退出（`--kill-debugserver` 强制杀）。
> **★ flash_program.py 必须 `ConnectType: 1`（硬复位连接）**：DebugServer 会话后
> 芯片处于调试 halt 状态，`ConnectType=0` 无法重连 → 卡死 80s（已改，勿改回）。
> **多 CKLink 设备**：枚举到异常设备会卡死 → 禁用异常设备，或 `--cklink` 指定 serial。

### 2.2a 启动失败：`No XuanTie CKLINK has been connected to PC…` —— **板子物理不在线**（★ 与 §2.2 是两码事）

报错链：`ERROR: No XuanTie CKLINK has been connected to PC or XuanTie CKLINK driver isn't installed
correctly!` → `Cklink connection failed.` → `Input enter to exit...`，TCP 1025 不监听；
随后 `dbg_run.py` 报 `could not connect (error 138)`。

- **区分判据**：§2.2 的 `CKLINK may be used by other program` = 探针在、被别的进程占用；
  本条 = **根本找不到探针** ⇒ 自愈阶梯（[ref-self-heal.md](ref-self-heal.md) §3）第一步即不可达。
- **一条命令判定**：`powershell -c "Get-PnpDevice -PresentOnly"` 只枚举到 JLINK / COM 等、
  **无任何 XuanTie/CKLink 设备**（同轮 cpu1/cpu2 的 CH342/MCP2200 串口也可能已不在枚举中）
  ⇒ **板子物理不在线**（未上电 / 掉线 / 线松），**不是** DebugServer 配置问题、也不是 FlashProgrammer
  抢占（`tasklist` 无 `cskyflash`/`flash_program`/`python` 占用可佐证）。
- **处置**：**直接中止并上报，不要反复重启 DS / 杀进程空转**（空转只会掩盖真正原因）。
- **★ 判"离线"前必须间隔多轮重探（G-ENV-LATE-ENUM）**：板子**恢复在线**时串口枚举**滞后** ——
  实测（otbn 迁移会话本轮）：CKLink + CH342（cpu1）先出现，**MCP2200（cpu2/ctrl）最后才枚举出**；
  中途曾据"只有无关 <port>"判离线，随后 ${QSH_CPU1_PORT}/17、再 ${QSH_AUX_PORT} 逐个出现。⇒ **单次空枚举不构成"离线"证据**：
  判离线前**间隔多轮重探**（`comports()` + `Get-PnpDevice -PresentOnly`），否则会写出**与后续矛盾**的
  "离线"报告。判离线 = **多轮重探后仍无 XuanTie/CKLink**（首段"一条命令判定"的命令不变，加"**多轮**"这一条件）。

### 2.2b 烧录报 `DebugServer Start error, can't connect to target`（1 s 内失败）—— **先看 IDCODE，双向判据**

`flash_program.py` 报此行时，单跑 `DebugServerConsole.exe -debug connect` 分流 —— **看 `Manufid`，不是看"IDCODE 非 0"**：

| `Read IDCODE Gets …` | 含义 | 处置 |
|---|---|---|
| `Manufid is 0x5b7`（如 `0x10000b6f`，后随 `it is XuanTie implementation` / `XUANTIE with ManufactueID 0x5b7 is found`） | **目标侧是通的**，故障在软件 / 会话状态侧 | **直接重烧**（`--kill-debugserver --verify --reset-and-run`），不必再查脚本 / 路径 / DS 残留 |
| `Manufid is 0x7ff`（`0xffffffff`）或 `…, Invalid IDCODE.`（如 `0x80000000`） | TAP 没拿到时钟 / 无响应：目标未上电、JTAG 线松、SoC 处于硬复位 | **停手交人工**（查供电 / 按复位 / 重插排线）；重试 FP/DS（`-setclk 500`、`-prereset`、`-setcdi 5`）只会同形失败 |

- **★ 判据必须认 Manufid**：失败日志里除全 1 外还会先出现**非 0 但无效**的 `0x80000000, Invalid IDCODE` ⇒
  "IDCODE 非 0 即活着"是**错判据**（实测该行就在失败会话里，见下条证据）。只认 `Manufid 0x5b7`。
- **正例（实测）**：同一块板、同一套脚本，重新上电/检查后 `-debug connect` 得到
  `IDCODE 0x10000b6f, Manufid 0x5b7`，正常打出 1025/1026 两个 GDB 端口；紧接
  `flash_program.py --kill-debugserver --verify --reset-and-run` **一次成功**（约 20 s，两核
  `FP_OK`、checksum 校验通过），两核正常启动。⇒ 该判据**双向可用**：`Manufid 0x7ff` 才归目标侧不通，
  别把上一次的失败延续成"板子坏了"的结论。
- **不要用串口反推供电**：串口适配器由 USB 供电，能打开不代表 SoC 有电；串口零字节只是旁证。
- **⚠ `-setcdi cJTAG2` 下"全 1 读数"会被伪装成有效 HID（实测）**：目标不响应时自动探测报
  `Manufid 0x7ff`；强制 `-setcdi cJTAG2` 后同一目标打出 `Read HID get 0xfffffffe (CDI 2, HACR width 16)`
  并被识别为 "HACR width 16 / MARK is CPU"，看似通了，但紧随 `Read HSR get 0xfffffffe` 即
  `Cann't obtain multi-cores …` ⇒ **仍是全 1（无驱动）**。判活仍只认 `Manufid 0x5b7`，`-setcdi` 分支
  不改变结论。证据 `integrated/runs/2026-10-29-final5/ds_connect_cjtag2.log`。
- **自愈阶梯全走完仍是 `Manufid 0x7ff` ⇒ 只能物理上电/按复位**：实测板子在一次 `run all` 中途彻底失去
  响应（两串口永久 0 字节 + JTAG 全 1），已试普通 connect / `-prereset` / `-nrstdelay 1000 -trst` /
  `-setclk 500k,100k` / `-setcdi cJTAG2` / 两串口 DTR-RTS 拨动 / 等 20+ min，全部同形 ⇒ 不是 DS 残留、
  不是串口占用（PnP 里 CKLink + CH342 + MCP2200 均 OK、无 python/DebugServer 进程）。恢复后从断点续跑，
  此前步骤已验证的不必重跑。证据 `integrated/runs/2026-10-29-final5/`（`ds_debug_connect*.log`）。
- 形貌区分：`CKLINK may be used by other program` = 探针被占（§2.2）；
  `No XuanTie CKLINK has been connected` = 探针枚举不到（§2.2a）；本条 = 探针在、IDCODE 需先读。
- 证据 `integrated/runs/2026-10-29-final-nocore/`：失败形态（`Invalid IDCODE` + 全 1）见 `flash.log` + `ds_debug_connect.log`；
  正例见 `ds_debug_connect_retry.log` + `flash_retry.log` + `boot_r2_cpu{1,2}.log`。

### 2.3 gdb 被杀后连接残留（★高频坑）
`continue` 超时被 kill（如 dbg_run.py 的 prime/capture 轮）后，DebugServer 仍
认为有连接。表现：下一次 `target remote` **能连上**、flash 输出正常，但
`reset`/`load` 实际无效 → **固件不跑**：串口 0 行，或只有 `\x00` 复位噪声，
角色 banner 全 `?`。

**处理顺序**（先轻后重）：
```bash
# 1) 干净连接后 detach，清理残留连接；2) 还不行则杀 DebugServer 重启
riscv64-unknown-elf-gdb -ex "target remote 127.0.0.1:1025" -ex "detach" -ex "quit"
taskkill //F //IM DebugServerConsole.exe && cd ${DEBUG_SERVER_PATH}/bin && ./DebugServerConsole.exe &
# 3) 判断固件真的在跑：串口出现 "CPU2 MASTER"/"CPU1 SLAVE" banner，而不是靠 flash 输出
```

> **实测纠正**：detach 不能真正释放连接（任何"连接→detach→退出"的 gdb 都留
> 残留，**探测连接本身也制造残留**）→ 残留深时 detach 无效，唯一可靠 = 重启
> DebugServer 进程。脚本化自愈四步（run_test.py `clean_gdb_residue`）见
> [ref-self-heal.md](ref-self-heal.md) §2。
> **Python subprocess 中 taskkill 优先用双斜杠**（`//F //PID`）：
> 单斜杠在 MSYS subprocess 下不转换（KNOWN_ISSUES #2 经典坑），杀不掉；
> 双斜杠在 Git Bash 和 subprocess 下均正确。若仍杀不掉 → 拔插 CKLink USB。

> **★ 残留的常见来源：脚本里的 `communicate(timeout=)`**：`Popen.communicate()`
> 在 `input=None` 时会 **close stdin 并置 `self.stdin=None`**，此时再 `proc.stdin.write("\x03")`
> 抛 `ValueError` ⇒ 落进 `except: proc.kill()`。`dbg_run.py::flash_once` 的 **prime 轮**曾如此被
> kill（**已修**：23 份 live 模板改为 drain 线程 + `proc.wait()` + 定时写 `\x03`/`detach`）。
> 纪律：**任何"超时后写 `\x03`+detach"的脚本都不得依赖 `communicate(timeout=)` 保留 stdin**
> （KNOWN_ISSUES #101）。

> **★ 同族第二种残留：对 cpu2 的 1026 端口做过任何 gdb 访问（含 `detach`）⇒ cpu2 被留在 halted**：
> 此后不重启 DS，后续回归的 **cpu2 侧全部不运行**（CTRL 串口 0 字节、cpu2 停在 `__start`）。
> 判据：cpu2 侧"0 字节 / 值像没跑过"时，先问"本会话有没有碰过 1026"。
> **纪律：凡碰过 1026，下一次批跑前必须重启 DebugServer。** 细节见 §6「cpu2 通道」
> （KNOWN_ISSUES #98 / `qsh-test-run` §4.1）。
>
> **★ 同一动作还会把 CPU0(cpu1) 一并挂停（实测，G-GDB-1026-HALTS-CPU1）**：
> 仅对 1026 做 `target remote` + `detach`，**cpu1 串口此后完全不回显**（形貌与"shell 死 /
> 固件挂死"不可区分）；两次从 1025 采样的 PC **逐位相同**（0x0802e10c）。
> ⇒ **判"shell 死"前先判"核被 halt"**。恢复：对 1025 `target remote` + `continue`，或重启 DS；
> 恢复后挂起期间写入的 shell 输入会被补处理（先回一段帮助），别误判成输入丢失。
> 恢复配方与限制见 §6「cpu2 通道」。
>
> **★ 1025 上的 `detach` 同样会把 cpu1 留在 halted（实测，G-GDB-1025-DETACH-LEAVES-CPU1-HALTED）**：
> 对 **1025** 做数次 `target remote` + `detach` 后，cpu1 串口**零字节（连 shell 回显都没有）**，
> 直到 `-ex "continue&" -ex quit` 显式恢复才处理挂起的输入（采集侧单条 `itest list` 记 **134.4 s**；
> 恢复后同轮其余命令 5.6~7.6 s 返回，rsa 的 107 s 是算法本身耗时）。⇒ **该 DS 版本上 `detach` ≠ `resume`**；
> **碰过 1025 之后要发串口命令，先显式 `continue`（或重启 DS）。**
> 判据：零字节 + **两次采样 PC 逐位相同**（不前进）⇒ 核被 halt；**只有零字节不足以判** ——
> 错过 boot 窗、停在复位态、DS 残留、真挂死都会零字节，要靠 PC 是否前进区分
> （反例 `runs/2026-10-27-verify4/trng_nocpu2`：c2 0 B 而 cpu1 全 PASS）。`KNOWN_ISSUES` #98 增补。
>
> **★ 第三种入口：**DebugServer 的启动本身**就会 halt 核**（实测，G-DS-START-HALTS-CPU1）**：
> 烧录（`--kill-debugserver` + `--reset-and-run`）之后**再启动** `DebugServerConsole.exe`，cpu1 串口
> **零字节（连 shell 提示符都没有）**；此时 `target remote 127.0.0.1:1025` + `continue&` + quit 后**立即恢复**
> （实测 `itest list` 0.2 s 返回；同一条命令此前挂了 22.4 s 才在 attach 后吐出）。
> ⇒ **不是** attach/detach 的锅，**DS 启动那一刻**就要 halt。**正确顺序** = 先起 DS 再烧（烧录会杀 DS）；
> 或烧完起 DS 后**立即 `continue&`**。**判据**：零字节 + PC 停在 `arch_cpu_idle`（不是没启动）+
> DS 日志里 `Get connection from 127.0.0.1 for CPU 0` 的时间点与恢复时间吻合。

> **★ 1025 是单端口、不支持并发 gdb 客户端（实测，G-PCSNAP-1）**：旧 gdb 仍在
> `continue` 时新 gdb 连接 ⇒ 立即报 `Remote communication error. Target disconnected: … No such
> file or directory.` + `No stack.`，**拿不到现场**。⇒ **批量路径不做自动 attach / 抓快照**
> （用户裁定「批量不为单个失败额外花时间与调试风险去定位」，见 `SPEC_REFERENCE`
> §6.4.10）；`common/acquire.py::capture_pc_snapshot()` **已不在批量路径调用**，**仅供人工 /
> 调试按需调用**（怎么人工抓 + 两条约束见 §6）。

### 2.3a 运行时 DebugServer **自杀**（CKLink 瞬时故障）→ **该批次结果作废**（★）

与 §2.2a「板子物理不在线」**相反**：探针**始终被 PnP 枚举到**（`Get-PnpDevice -PresentOnly`
可见 CKLink-Lite），但 DebugServer 在**跑的过程中自己退出**。典型日志（DS 自身输出）：

```text
at 2026-09-21 04:37:33  Get connection from 127.0.0.1 for CPU 0
ERROR: Fail to read from CKLINK2(ret=-7).
CKLINK failed to execute debug operation, please try to reconnect it(USB).
Connection to CPU 0 is lost, at 2026-09-21 04:37:46
DebuggerServer quit
```

- **区分判据**：PnP **仍枚举到 CKLink** ⇒ **不是物理掉线**（§2.2a 是枚举不到探针），
  是 CKLink **瞬时通信故障**（`ret=-7`）触发 DS 自退。批次结束后手动重启 DS **一次即成功**。
- **★ 处置纪律**：任一日志出现 **`error 138`** 或 **`DebuggerServer quit`** ⇒
  **该批次后续 case 的结果整段作废，不得引用** —— DS 一旦死掉，之后每个 case 都只会以
  `could not connect (error 138)` 收场，它们是**同一次单点故障的级联假 FAIL**，
  不是各自的回归。处置：结束本批 → 重启 DS → 整批重跑。
- 批量入口下的识别与放大效应见 `qsh-test-run` §4.1。

### 2.4 环境预检（Supervisor 执行前必做）

逐项清单与命令（六项）见 [ref-self-heal.md](ref-self-heal.md) §1（唯一来源）。
STRATEGY_TEST 启动 run_all.py 前 runner 必须逐项手动验证，不得委托 run_all.py
内置预检（其 erase 可静默成功、precheck 探测本身制造残留）。失败 → 自愈 → 重试 1 次 → 升级。

### 2.5 自愈升级策略（超时升级，用户裁定）

**先穷尽自愈手段，超时后才升级；升级必须带结构化信息。** 自愈阶梯（环境/构建/烧录
三类，按序不跳步）、超时上限（30s/1min/30s）、升级消息模板与直接升级条件见
[ref-self-heal.md](ref-self-heal.md) §3。

## 3. GDB 双核烧录（两遍烧录法）

**为什么两遍**：gdb `reset` 后 I-cache 残留，单遍烧录 continue 会跑旧镜像
（"慢一拍"）。同一镜像烧两遍，第二遍抓取；prime 轮输出丢弃。

```bash
riscv64-unknown-elf-gdb \
  -ex "target remote 127.0.0.1:1025" \
  -ex "set confirm off" -ex "set pagination off" \
  -ex "file <build>/target/zephyr/zephyr.elf" \
  -ex "reset" -ex "load" \
  -ex "restore <build>/controller/zephyr/zephyr.bin binary 0x10000000" \
  -ex "set \$pc=0x100c0000" \
  -ex "continue"
```

- cpu1（target）：`load` ELF，入口 `0x100c0000`（TARGET_ROM_START）
- cpu2（controller）：`restore <bin> binary 0x10000000`（CONTROLLER_LOAD_ADDR）
  + `set $pc=0x100c0000`
- 地址变更需同步 4 处：overlay、CONFIG_CPU2_BOOT_ADDR、
  test_common.sh、dbg_run.py/*.gdbcmd
- GDB **无 Python**：别写 python 脚本；`continue &`+`interrupt` 不可靠，
  用同步 continue + 外部超时。
- **`file` 路径只接受正斜杠（`D:/...`）**：Python 拼 `-ex` 时用 `str(Path(...))`
  （Windows 反斜杠 `D:\...`）⇒ gdb 按转义解析、`file` 失败，但后续 `-ex load` 只打
  `No executable file specified. Use the "file" or "exec-file" command.`，**整条 gdb 仍退出 0**
  ⇒ 脚本"成功"却根本没装镜像、CPU 继续跑 RAM 里上一轮的旧固件（形貌可为旧服务端回
  `unknown op`、客户端全 FAIL，极易误判成被测改动有问题）；`restore` 对反斜杠不敏感、
  照常成功，进一步掩盖。⇒ gdb 路径一律 `Path(...).as_posix()`；
  **烧录成功判据必须验 gdb 输出至少出现其一（`Start address` 或 `Transfer rate`），
  不能只看退出码**；`restore` 成功只打 `Restoring binary file … into memory`、不带这两个标记，
  正好把判据锚定到 `load`（qsh-test-run §3）。
- 串口分配与角色识别见 §4.1。
- run_test.py 必须显式传口号：`--ctrl-uart ${QSH_CPU2_PORT} --tgt-uart ${QSH_CPU1_PORT}`
  （传错 target 口（如 ${QSH_SPARE_PORT}）会 token 全失、走 GDB 内存兜底，仍 210/210 但
  报告 source 全 mem——需重跑）

### 3.1 单核工程烧录（otbn_test/otbn_selftest，★ `KNOWN_ISSUES.md` #23/#24）

单核工程用**单遍烧录**（reset 已刷 I-cache，无"慢一拍"），dbg_run.py 已固化；
写包提速默认开（16384，真实口径见下注）；`--no-load` 免烧重跑。**会话内禁止二次 load**
（静默挂死）。命令与完整要点见 [ref-flash-variants.md](ref-flash-variants.md) §1。

> **★ 写包提速的真实口径（实测）**：请求 `memory-write-packet-size`
> 16384 / 2457 / 1024 → gdb **协商** `2493 / 1820 / 875 bytes/write`，**但加载总吞吐恒
> 41 KB/s、墙钟恒 3~4s（与包长无关）** ⇒ **41 KB/s 才是链路瓶颈**。**判据看 gdb 的
> `Transfer rate: N KB/sec`**（真实吞吐），**不得从 `N bytes/write`（协商包长）反推提速
> 倍数**（父会话当天据此误读一次）。双核 `load_and_run` 原注释"不设时慢约 6.7 倍 / 单核
> 41x 提速"**已按实测撤回**（工作区已无 `GDB_WRITE_PKT`）；单核路径的两行 `set` 仍在。

### 3.2 flash boot 破坏性复位测试（bootrom 引导非 XIP）

烧 `zephyr_flash_bram_*.bin`@0x08000000（**不是 zephyr.bin**，无引导头 bootrom 不认），
触发用 `flash_program.py --reset-and-run`（**禁用 GDB reset/detach**，halt 会阻止
bootrom 引导，KNOWN_ISSUES #49）。完整流程见
[ref-flash-variants.md](ref-flash-variants.md) §2 + KNOWN_ISSUES #46-49。

## 4. 串口动态识别与采集

### 4.1 角色识别（不硬编码口号）
- ${QSH_CKLINK_PORT} = CKLink Serial（VID 32BF:B210）—— 调试器自身口，**排除**
- ${QSH_CPU2_PORT} = MCP2200（04D8:00DD）= controller uart5
- ${QSH_CPU1_PORT}/17 = CH342（1A86:55D2）= target uart1 + 备用口
- 口号以设备管理器为准；枚举排除 `32bf`/`cklink` 后按 **banner** 定角色：
  "CPU2 MASTER"/"i3c_master_test" → CTRL；"CPU1 SLAVE"/"i3c_slave_test" → TGT
- **cpu2 控制台在 EVB 上不是板级默认 `uart4`**（G-ITEST-CPU2-CONSOLE-UART5）：
  `lsqsh_evb_cpu2.dts` 的 `zephyr,console = &uart4`，但板上的 cpu2 调试口是
  **uart5（TX=PN14 / RX=PN13 → MCP2200）**。cpu2 工程**必须**注入
  `common/cpu2_console_uart5.overlay`（`qsh-test-gen` §1.2 已设为模板默认），
  否则 cpu2 banner 在串口上**完全不可见**，极易误判为"没启动"。
  判据：核该 build 的 `zephyr.dts` 里 `chosen` 的 console 是否 uart5；别先查握手/镜像。

### 4.2 手动验证串口链路
固件在跑但抓不到数据时，发回车探测：`serial.Serial('${QSH_CPU2_PORT}', 115200, timeout=1)`
→ `write(b'\r\n')` → 等 1s 读 512 字节。
- 有 shell 响应 `uart:~$` → 链路 OK，问题在采集脚本时机
- 只有 `\x00` → 固件没跑（多半是 §2.3 连接残留）
- PermissionError → 端口被占用（`tasklist | grep python` 取 **PID** →
  `taskkill //F //PID <pid>`；**禁 `//IM python.exe`**，见 §7 / KNOWN_ISSUES #62）。
  **进程表里找不到持有者**时别以为口坏了：VS Code 串口页签（`awsxxf.serialterminal`）由 `Code.exe`
  extension host 持有，判据与处置见 `ref-self-heal.md` §1 项 4（关页签，别杀 VSCode）

### 4.3 采集要点（dbg_run.py 已实现，写新脚本时照抄）
- reader 线程逐行读，`\x1b\[[0-9;?]*[A-Za-z]` 正则剥离 ANSI（shell 提示符
  重绘会污染行首）
- token 匹配用 `re.search()` 不用 `^`/`.match()`（行首可能有 `uart:~$ `）
- 串口只在 capture 轮开（prime 轮输出丢弃，否则两轮混排造成测试顺序错乱假象）

## 5. 分层根因定位（方法论 → embedded-debug §1；本段只留 QSH 补充）

QSH/810 语境下的补充线索：

- **驱动层**：I3C target ISR 的分发顺序 = 中断标志位判定顺序（RXPEND → STOP/
  ERRWARN → MATCHED → TXSEND），判定顺序决定事件优先级；"回调里无条件赋值/覆盖"
  类代码常是覆盖 bug 源头（把对侧设置的参数在 stop/end 回调里无条件重置）
- **硬件层寄存器**：基址/偏移查驱动 reg 头文件；关键位域含义查
  `<driver>/ls_<x>/reg_<x>.h`（如 SERRWARN 的 TERM/URUN/URUNNACK 位 → 区分
  "master 提前终止"还是"硬件欠载"）；**位宽/掩码以写-回读实测为准**（头文件可能宽于
  实机，见 debug-knowledge mcu 域）；寄存器读全对但波形异常 → 示波器（embedded-debug §3.3）
- **拓扑层（通路归属 —— 设计"对照实验"前先查）**：本环境存在**"同一物理 pad 在两个角色间切换"**
  的外设族（i2cf 的"滤波器 / 旁路 master"即一例）⇒ **同一个 controller 在 A 模式下在通路上、切到 B 模式就不在了**。
  实测坑：设计 i2cf **master 模式**的对照时用**上游 `i2c2`** 读从设备，得 `-EIO` —— 这是**假阴性**
  （`switch_to_master()` 是把**下游侧 pad（`PE02`）切给旁路 master `i2c4`**，上游 `i2c2` 根本不在该通路上），
  险些据此判"器件不可达"。**纪律**：对照实验的发起方**必须与被测通路同侧**；拿不准时直接用**已封装的正确序列**
  （如 `i2cf_scan_slaves_bypass()` 内置 switch→scan→restore），别自己拼 switch + 直驱。拓扑真源
  （配对控制器 / 引脚互斥 / 各用例走哪条通路）见 `projects/i2cf_test/tests/COVERAGE.md` §1。
- **广播 / 无应答类判据：先在拓扑与寄存器两层各取一次证据，别停在"时序"**：
  `i3c_i2c_switch_test` 的 `broadcast_nack_recovery` 期望广播 RSTACT(whole) 收 NACK，但**极端对照**
  （target 切 I2C 保持 **500ms**、controller 在 **250ms** 深插）下仍判"被 ACK"，且整个广播段
  **无任何驱动错误日志**。**这不是"窗口没抢到"**（"时序"假设已被证伪）⇒ 查两条独立线：
  ① 用例窗口内 `PJ08/PJ09` 的**实际 ACK 位**（示波器；寄存器全对 ≠ 总线没问题，`embedded-debug` §3.3）；
  ② 本 SoC 在**广播地址无人应答**时**是否置 ERRF/`SER.ANACK`**（"是否晚于同步窗口"仍是**未定**项，
  见下）—— 若**始终不置**，则 `r1 != 0` 类判据**本身不可达**（裁定权在驱动侧，**不得擅自放宽**）。
  ⚠️ **"无错误日志"既要防"硬件不报错"、也要防"驱动窗口过窄"（含同日二次更正）：
  先问检查点的"同步窗口"** —— 广播段"无任何驱动错误日志"只证明**同步检查看不到**，**两侧归因都无据**。
  ⚠️ ~~原"实测 ANACK 晚 ~15ms 到位 ⇒ 硬件确实锁存、只是跨时钟域晚同步 ⇒ 驱动检查窗口过窄"~~
  **依据已被推翻**：① 本工程 `cpu0_i3c_controller/prj.conf:2` = `CONFIG_LOG_MODE_DEFERRED=y`
  ⇒ **行的位置不可信**；② 实证原始日志（当轮归档未入库，第 118–119 行）那条 `<err>` **被劈开、插进了后一行中间** = deferred 日志线程与
  `printk` 抢串口的典型形貌（**是打印晚，不是置位晚**）；③ 该笔 **`ret=0`**，而通用路径
  `ls_i3c_request_transfer_flag`（`zephyr/drivers/i3c/i3c_linkedsemi.c:1161` 段）检出错误即
  **`return -EIO`** ⇒ 那条日志**来源**未确定（与"生成时刻"是两回事）。⇒ **该问题回到"未定"，
  不得据此裁定驱动**。
  **★ 可复用纪律（同日收紧）：deferred 下"行的位置不可信、自带时间戳 = 生成时刻"** ——
  `LOG_ERR` 宏在**调用线程内**就打包并提交时间戳（`log_msg.h:375 → log_msg.c:51 →
  log_core.c:690`），deferred 只延迟格式化/输出 ⇒ **判硬件时序读该行的时间戳，别看它在串口里排第几**
  （上一版写成"生成时刻不可定"，**过头了**）。见 `debug-knowledge/common/deferred-log-timestamp-not-generation-time.md`。
  真问题 = 那条日志**由哪个调用点产生**（`:1161` / `:1304` / `:1761` / `:2364` / `:2454`）——
  O-39 断点实验实测：**`SER.ANACK` 零置位、`:1161` 零命中**，当前树里不存在能置 `SER.ANACK` 的操作
  ⇒ 该日志**不可复现**（结构性推断，非观测）。裁定权仍在驱动侧。
  （KNOWN_ISSUES #98 增补 3 + 二次更正 / qsh-test-compare §5 第 3 条 / `OPEN_ITEMS` O-39 /
  完整实验 `当轮归档（未入库）`）
- **I2C 地址阶段无人应答：先用"已通过基线的地址与传输形态"替换做判别实验（
  G-I2C-PINMUX-ADDR-PHASE-NO-ACK）**：新用例 `i2c_transfer(i2c5, 2 msgs, 0x50)` 报 `i2c bus timeout`
  （`-2` = `I2C_BUS_TIMOUT`，无 NACK/STOP），而控制通道、pinctrl（`IO_FUNC` func2 覆盖 PJ08-11、
  `IO_VAL[9].DIN` bit8-11 全高 = 总线 idle）、target 注册（`i2c6 OAR1=0x000080A0`、`IVS` 含 ADDR IRQ、
  两侧各自 CLIC IE 使能）都对 ⇒ 运行期 target **`RIF=0x81`（TXE|TCR，无 ADDR bit3）、`RXDR=0xA0`
  未取走、`STAT=0`（idle）** = 地址阶段从未被应答/匹配。**判别顺序**：① 先查**同总线已长期通过的
  基线**用什么地址与传输形态（本例基线 = slave `0x58` + 分开的 `i2c_write` / `i2c_read`）；
  ② 把新用例**只在这两点上**换成基线取值 ⇒ 实测 `itest run i3c_i2c_pinmux` **PASS 1/1**、
  0.008 s、无 `i2c_ls` 行、无 bus timeout ⇒ 根因 = **0x50 + repeated-START 单次 2-msg `i2c_transfer`**，
  与 pinctrl / target 注册无关。**取证要点**：`IVS` 是**可读的中断使能状态**（`IER` 写-1-set、读恒 0）、
  `RIF` 是原始中断标志；CLIC IE = `0xE0800000 + 0x1000 + irq*4 + 1`（本 build 布局），core-local
  ⇒ **读某核的 IE 必须 attach 该核的 1025/1026**。纪律：两个变量同时改时结论只能归到"二者之一/组合"
  ——能归因，是因为基线那两个取值在同总线已通过工程里分别长期成立。
- 应用层（token reason/记账变量）线索见 `qsh-test-compare`（假 PASS 识别 §2）

## 6. 断点抓现场（QSH 命令模板；方法 → embedded-debug §2）

**断在"状态被破坏之前"、一轮只抓一个时刻**（方法见 embedded-debug §2）。
**★ 统一 GDB 接口（优先于手写 .gdb batch 脚本）**：`.claude/tools/gdb/gdb_proxy.py`
（JSON 输出；三后端自动降级 MCP → pygdbmi → batch），完整用法见
`.claude/tools/gdb/README.md`；无 Python 依赖时用裸 gdb 双核断点模板。
两者均见 [ref-gdb-breakpoint.md](ref-gdb-breakpoint.md)。

- **★ 寄存器被莫名改写 ⇒ 硬件写监视点抓写入者（方法 → embedded-debug §2.0）**：
  `attach` 后 `watch *(unsigned int *)0x<reg>`（读侧 `rwatch`、读写 `awatch`），每次命中打
  `p/x $pc` + `bt 5`；第一次命中通常是预期写入（确认监视点生效），**之后的命中就是破坏者**。
  XuanTie 触发单元对 MMIO 监视点支持有限时，退化为：在"最后一次正确写入"的函数下断点 → 单步跟到被改写，
  或加影子变量（写入前保存、循环比对）。实例：i2c3 的 `IER` 注册写 `0x8`、读回 `0`，
  用监视点直接定位清零者，避免在"注册失败/时钟没开/引脚没切"之间盲猜。

- **★ GDB/DS 的 MMIO 读只能取稳定态，不能观察自主外设瞬态（G-GDB-MMIO-READ-SLOWER-THAN-I2C-HW）**：
  一次 MMIO 读是 **ms 级**往返，而自主外设（协议引擎、自动 ACK/收发、SIR 状态机）在 CPU 停断点时**仍继续跑**
  ⇒ "在写触发寄存器处下断点 → `si` → 立刻读状态寄存器"读到的是**事务已完成的终态**，瞬态位早被硬件清回。
  断点只能判"最终是否到达/清除"；测瞬态握手/时序用示波器或 ns 探针。`si` 不能写在 `commands` 块里。
  方法见 `debug-knowledge` mcu `gdb-mmio-read-sees-only-stable-state.md`，模板见 `ref-gdb-breakpoint.md`。

- **★ 串口静默但末行停在 `CTRL_STEP: IBI ok` ⇒ 先读 PC/mcause + I3C `EVR/IER/SDATACTRL`（G-ITEST-DUMMY-READ-LEN-WELDS-CPU1）**：
  实测 PC 在 `__soc_handle_all_irqs()` 的 `csr_write(mcause, …)`，`mcause` 低字节 `0x74`（=116=i3c5），
  CLIC IP[116] 置位；I3C5 `EVR=0x1023`（RXFNEF+BUSY+TXFEF+CFEF）、`IER` 含 `RXFNEIE`、
  `SDATACTRL=0x80000030`（**RXEMPTY=1 / RXCOUNT=0**），驱动 `msg_state=LS_I3C_MSG_ERR`
  ⇒ 传输错误留下**空 RX FIFO + 置位的 RXFNE 电平中断**，ISR 清不掉 ⇒ IRQ 反复重派、调度/tick/看门狗饿死。
  **别按串口/固件挂死排查**。修复属驱动 error-path（有界排空 + 控制器恢复），机制 `KNOWN_ISSUES` #166；
  方法 `debug-knowledge` mcu `level-irq-empty-fifo-storm.md`。

- **单 gdb 会话只控一核**：会话控 cpu1 时，对侧核（cpu2）**只能读内存**（`x/`、`x/s`），
  **下不了断点** —— 断在 cpu2 地址上永不命中（实测 `BP@0x10000b2a` 75s 未命中）⇒ 抓对侧核
  执行现场须**切到控该核的会话**（见下「cpu2 通道」）。
  - **★ 副作用形貌（实测，静默致命）**：从 1025 对 cpu2 固件下**软件断点**，
    断点**不会被 gdb 上报**，而是**被 cpu2 固件的异常处理接管** —— 串口打出
    `mcause: 3, Breakpoint` + `mepc/mtval` + backtrace + `>>> ZEPHYR FATAL ERROR 0: CPU exception on CPU 0`
    （实测 `break *0x1000a0c4`，栈顶 `ra: 1000b5e6 ← ls_i3c_do_ccc:1762`）。⇒ **该轮被测固件被打成
    FATAL、数据作废**，而 gdb 侧只看到"断点没命中"。**判据在串口（`os:  mcause: 3, Breakpoint`），
    不在 gdb** —— 别按"断点没命中 ⇒ 那个点没执行"去下结论。见
    `当轮归档（未入库）` §2.1。
- **1025 单端口 / 单客户端**：同一时刻只容许一个 gdb 连接。抓 `$pc` 快照或事后 attach 前
  **必须确认旧 gdb 已 kill**（否则新连接立即报 `Remote communication error … No stack.`，
  拿到的是错误串不是现场；单核 `RUN_TIMEOUT=0` 下必现）。约束见 `SPEC_REFERENCE` §6.4.10。
- **批量路径已不自动抓快照**（用户裁定）⇒ 抓 `$pc` 现场**改由人工 / 调试发起**（下条）。

> **人工抓 `$pc` 快照（批量已不自动抓，这是唯一用法）**：`common/acquire.py::
> capture_pc_snapshot()` **已不在批量路径调用**（用户裁定「批量不为单个失败自动定位」，
> `SPEC_REFERENCE` §6.4.10）；0 输出挂死 case 想拿现场时由人工发起：
>
> ```python
> # 在 810_driver_test/common 下执行（cwd 决定 import）
> import acquire
> print(acquire.capture_pc_snapshot(elf=r"<用例 build 的 zephyr.elf>"))
> ```
>
> 两条约束（详见函数 docstring，勿照抄）：① **必须先把加载用的 gdb 杀干净** —— DS 1025
> 不支持并发客户端，否则只拿到 `Remote communication error`；② **碰过之后目标会留在
> halted 态**，后续要跑 case 前**重启 DebugServer**。

#### cpu2 通道 = 第二个 TCP 端口 `1026`（实测，消解 #98「缺手段」）

DebugServer 为 cpu2 另开一个 GDB 端口：启动日志并列打
`GDB connection command for CPUs(CPU0): …:1025` 与 `CPUs(CPU1): …:1026`。
```bash
riscv64-unknown-elf-gdb -ex "target remote 127.0.0.1:1026" -ex "info threads"
# → Thread 2 (CPU#1)，PC 落在 cpu2 地址域
```
⇒ 这是**对 cpu2 下断点 / 看 cpu2 现场**的可用手段。要点：

- **前提：DS 启动时 cpu2 必须已脱离复位**。否则启动日志打
  `ERROR: CPU_1: Fail to enter debug mode … AllUnavail: 1`，且**只监听 1025、不监听 1026**。
  单核路径 `load_and_run_single` 会写 `APP_CPU_SRST=2` 把 cpu2 按住，**紧接的 DS 重启就会命中此形态**；
  处置 = 先 `set {int}0x4002200c = 1` 释放 cpu2，再重启 DS。
- **★ 让 1026 出现的操作配方（用户提供——用户拥有该硬件，硬件域权威；本次未实测复现）**：
  ① **先把 cpu2 跑起来**（cpu2 处于运行态；单核路径写 `APP_CPU_SRST=2` 按住 cpu2 时**没有 1026**）；
  ② **重启 DebugServer**，让调试器**重新枚举核**；③ 之后 **1026 端口才出现**（= cpu2 那个核）。
  **是软件动作、无任何物理操作、可自动化**（框架已有 `restart_debugserver_stable()`），与
  "C 需人工物理操作"相反。
  此式与上条「DS 启动时 cpu2 已脱离复位」是**同一件事的两种说法**：上条说**状态**（已 dereset，否则打
  `AllUnavail`），本条说**怎么做**（跑起来 + 重启 DS 重枚举）——**唯一路径，不存在"二者其一"**；
  上条记的实测失败形态（DS 启动时 cpu2 未脱离复位 ⇒ `AllUnavail: 1`、只监听 1025）与本配方**恰好自洽**：
  都归结为"**DS 重启时 cpu2 必须在运行态**"。
- **硬件写监视可用**：目标信息报 `HWBKPT number is 3, HWWP number is 3` ⇒ gdb `watch`（HWWP）
  能用，实测能停在写者处并给出 backtrace（定位"谁写坏了这块 RAM"）。
- **★ 给 cpu2 下断点的正确顺序：先占 1026 → 再写 RAM → 全程不 reset（实测）**：
  1026 仅在 **DS 启动时 cpu2 已脱离复位**才监听，**且任何 `reset` 之后 1026 会连不上**
  （实测 `error 138` / `Remote communication error. Target disconnected`）。而**软件断点写在 RAM 里**
  ⇒ `restore controller.bin 0x10000000` 会**把断点擦掉**，故断点必须**装 restore 之后** —— 于是
  "**先 `reset`+`restore`、再连 1026 装断点**"这条直觉顺序**走不通**（`restore` 擦掉刚写进 RAM 的断点）。
  可行顺序 = **先占 1026（连上即 halt）→ 另一会话写 RAM（`restore`）→ 全程不 `reset`**；
  两次大块写（`load`/`restore`）须**分属两个 gdb 会话**，否则 DS 卡死。完整配方（Plan E，含
  引导流程让 cpu2 进运行态后重启 DS 使 1026 出现）见 `当轮归档（未入库）` §2.2。
- **★ 凡碰过 1026，下一次批跑前必须重启 DebugServer**：任何对 1026 的 gdb 访问（含 `detach`）
  都把 cpu2 留在 halted —— `detach` 只"恢复连接前状态"，实测 cpu2 停在 `__start`(0x10000000)
  不再前进。此后不重启 DS，**后续回归的 cpu2 侧全部不运行**（CTRL 串口 0 字节；cpu2 `.bss`
  是陈旧值或全 0）。操作对照见 §2.3、速查表 §7；批量侧见 `qsh-test-run` §4.1。
- **★ 1026 的 halt 会波及 CPU0(cpu1)，不只是 cpu2（实测）**：一次
  `target remote 127.0.0.1:1026` + `detach` 之后，**cpu1 串口完全静默**（不回显、不运行），
  从 1025 连采两次 PC **逐位相同** ⇒ 两核都停在同一处。这正是「串口静默」被误判为
  "shell 死 / 固件挂死"的高发入口。
  - 判据：本会话碰过 1026 + 目标不动 + 1025 采样 PC 不前进 ⇒ **核被 halt**，不是被测固件问题。
  - 恢复：`gdb -ex "target remote 127.0.0.1:1025" -ex "continue"`（或重启 DebugServer）。
    恢复后挂起期间投递的 shell 输入会被补处理（先回一段帮助），不要当成"输入丢包"。
  - 纪律不变：碰过 1026 后下一批跑前重启 DS（上条）。
  - 对称事实：对 **1025** 做 `target remote` + `detach` 同样会把 cpu1 留在 halted（实测）；
    细节、判据与恢复配方见 §2.3（单一来源，不在此重复）。
- **★ cpu2 完全无 banner（本核串口 0 字节）时第一动作 = 连 1026 取 PC，别在串口层打转（G-ITEST-CRYPTO-CPU2-PREKERNEL-TRAP-LOOP / G-ITEST-CRYPTO-CPU2-FIRST-TRAP-FOUND）**：
  ```bash
  riscv64-unknown-elf-gdb -ex "target remote 127.0.0.1:1026" \
    -ex "info registers pc mtval mcause" -ex "x/4i $pc" -ex "bt" -ex "detach" -ex "quit"
  ```
  **隔数秒采样两次以上**：PC 恒定不变才说明是循环/停驻，不是恰好路过。**两种形貌**：
  ① 现树（`isr_stacking_mcause` 已有 `zephyr_flash_ram_struct_ready` 门）—— PC 在
  `_Fault`/`bad_stack_pointer`、`mtval=0xa8`、`_kernel` 全 0 ⇒ 首次 trap 是 `arch_kernel_init`
  里的 **PMP 断言 panic**（`__rom_region_size` 未按 `CONFIG_PMP_GRANULARITY` 对齐），随后
  panic/fatal 路径在 `_current==NULL` 下再 fault ⇒ 无限递归。先
  `nm <cpu2.elf> | grep __rom_region_size` 核 `size % CONFIG_PMP_GRANULARITY`（≠0 即命中；
  实测 cpu2 `0x573d8`→88、cpu1 `0x45f00`→0）。机制/处置见 `KNOWN_ISSUES` #138。
  ② 旧形貌（ready 门之前）—— PC 在 `flash_ls_ex_op` 内、`mtval` 为 `dev->data` 之后的小偏移
  （实测 `0x20`）；现树已消失，见到它说明门被去掉或跑了旧镜像。
  **别按 OTBN 卡死 / 栈溢出 / 串口配错排查**。cpu2 串口 0 字节本身不是判据
  （`runs/2026-10-27-verify4/trng_nocpu2` 即 c2=0 B 而 cpu1 全 PASS）。
  `hbreak isr_stacking_mcause` 在 SRST 后**不生效**，抓第一次 trap 只能靠 PC/`mtval` 采样。

> **★ 读 cpu2 RAM 的不变量：先确认 cpu2 本轮真的跑过** —— 在 cpu2 没跑过的会话里读它的
> `.bss`，得到的是**全 0（`.bss` 初值）或上一轮残留**，不是本轮结果。判"某变量被谁清零"
> 之前先核 cpu2 是否运行（CTRL 串口有流量 / PC 不在 `__start`），否则会把"没跑"读成"被抹"
> （`KNOWN_ISSUES.md` #98 后半即此坑；判定侧见 `qsh-test-compare` §3）。

## 7. 常见问题速查

| 现象 | 根因 | 处理 |
|---|---|---|
| `target remote` 报 error 138 / 连不上 | DebugServer 没跑 | 启动 DebugServer（§2.1） |
| DebugServer 报 `No XuanTie CKLINK has been connected to PC…`、1025 不监听 | **板子物理不在线**（与 §2.2"被占用"相反：根本找不到探针） | **多轮**重探确认（`Get-PnpDevice -PresentOnly` 无任何 XuanTie/CKLink，串口枚举有滞后）⇒ 直接中止上报，**别**反复重启 DS/杀进程空转（§2.2a） |
| 跑批途中日志出现 `error 138` / `DebuggerServer quit`，其后 case 整片连 FAIL | CKLink **瞬时故障** → DebugServer 自杀（探针**仍在 PnP 枚举中**，非物理掉线）；DS 死后所有 case 都 `error 138` | **该批次后续 case 结果整段作废**，别逐 case 排查；重启 DS（一次即可）后整批重跑（§2.3a） |
| DebugServer 起不来报 CKLINK used | CSKYFlashProgrammer 占用 | 杀它重启（§2.2） |
| 烧录报 `DebugServer Start error, can't connect to target`（1 s 内失败） | 可能是目标侧不通，也可能只是软件/会话态 | 先 `DebugServerConsole.exe -debug connect` 看 `Manufid`：`0x7ff`/`Invalid IDCODE` ⇒ 停手交人工；`0x5b7` ⇒ 直接重烧（§2.2b） |
| flash 输出正常但串口 0 行 / 只有 \x00 | gdb 被杀后连接残留，reset/load 无效 | detach 清理或重启 DebugServer（§2.3） |
| banner 全 `?` | 固件没跑或口号错 | 先 §2.3 清理；再手动验证串口（§4.2） |
| PermissionError 开串口 | 端口被占用；**持有者可能不在进程表里**（VS Code 串口页签由 `Code.exe` 的 extension host 持有） | 先判持有者：`tasklist \| grep -i python` 有则取 **PID** → `taskkill //F //PID <pid>`；**无 python 仍打不开** ⇒ 查 `%APPDATA%/Code/logs/*/window*/exthost/awsxxf.serialterminal/Serial Terminal.log`（`Serial port is open(true): COMxx` 无后续 `closed`）→ **请用户关页签，别杀 VSCode**（`ref-self-heal.md` §1 项 4）。**禁 `//IM python.exe`**（连坐 west/ninja/脚本本体，KNOWN_ISSUES #62） |
| 单遍烧录行为"慢一拍"（双核） | I-cache 残留 | 两遍烧录法（§3）；单核工程无此问题（reset 已刷 I-cache，§3.1） |
| 目标停死、异常反复 | 调试期 while(1) 陷阱残留 | 清理探针（§8 / `KNOWN_ISSUES.md` #6） |
| 断点抓到的是"测试后"状态 | 断点时机太晚（记账处） | 断在状态被破坏之前（embedded-debug §2） |
| 串口只剩 `aborting essential thread` + 无限 `Attempted to recover from a kernel panic condition`，**0 条** `mcause`/`mtval`/`call trace` | 该镜像 `CONFIG_LOG=n`：`z_riscv_fatal_error()` 的异常转储全走 `LOG_ERR`，被整体编译掉；剩下的是 fault 打断线程后的 abort 断言 + panic 兜底循环 | 先核镜像 `prj.conf`/`<build>/zephyr/.config` 的 `CONFIG_LOG`，别据此断言"没有 CPU exception"；抓 fault 根因用 `CONFIG_LOG=y` + `CONFIG_LOG_MODE_IMMEDIATE=y` 重建同场景（debug-knowledge zephyr 域 `fatal-dump-silent-without-log.md`） |

| 现象关键词 | 去向 |
|---|---|
| 1026 端口 / 从 1025 给 cpu2 下断点不上报 | `ref-debug-faq.md`（cpu2 双端口节） |
| 碰过 1025 的 `detach` 后 cpu1 串口零字节 | 同上 |
| 2os cpu2 串口 0 字节（banner 也没有） | 同上（PMP 断言 / 早期 trap 节） |
| 跑批中 `error 138` / DebugServer 自杀 | 同上（该批次作废） |
| 构建 `failed recompaction: Permission denied` / 报错在没改的文件 / 共享树破损 | 同上（构建类） |
| load 极慢 / 二次 load 挂死 / `-x` 脚本静默中止 / `file` 路径形式 | 同上（烧录类） |
| 烧录成功 + 串口静默 / load 后 0 行 / eth1 PHY 自旋 / k_malloc NULL | 同上（静默类） |
| 恢复性复位后 peer 组全塌 / 双核一核外设永久不完成 / IOPMP 静默丢弃 / `itest` 全命令 `rc=-28`（控制通道死锁） | 同上（外设与双核类） |
| 归档拼轮 / 并发占板 / 采集中断 / i3c 广播 NACK | 同上（判定与采集类） |
| bootrom 打 `secure_mode:1` / `VerifyFlow error_code:-10` / `Uart Boot...`（cpu1 无 banner） | 同上（引导态 / 板级 boot 状态类） |
| UART-boot 自动波特率探测发 `0xAA` ⇒ 无 ack、115200 只见 `24 FF` / `6C FF` 短帧垃圾 | 同上（引导态 / 板级 boot 状态类；**探测字节须 `0x55`**） |

> ★ **完整表（现象 / 根因 / 处理 + KNOWN_ISSUES 编号）在 `ref-debug-faq.md`**。上表只做"现象 → 去向"索引，
> 命中任一行**先 Read 该文件**再动手；上面第一张速查表 12 条是最高频的现场问题，保留在正文。

## 8. 探针纪律（方法 → embedded-debug §4；本段留 QSH 实例）

通用纪律（插桩必清、功能修复 vs 调试残留区分）见 **embedded-debug §4**。QSH 实例：

- 被插桩的共享文件用 `git checkout` 恢复（`log_core.c`/`kernel/timeout.c`/`__assert.h`
  等）；驱动/固件手工删除后 `grep` 确认无残留
- **功能修复必须保留**（不是调试残留）：MPIL workaround（soc_isr_stacking_e906.c）、
  pmp.c 的 PMP_W（XIP 区可写）；调试残留一律删（`log_dbg_*`/`to_dbg_*`/GPIO 标记/
  while(1) 陷阱/probe 脚本），用 `git diff` 逐文件甄别
- 注释边界规范（只写本层语义）见 embedded-debug §5 与 `SPEC_REFERENCE.md` §6.1.6
- **探针的位置本身会改变现场**：`k_oops()`/`while(1)` 陷阱若放在**引导核启动早期**，整板（含从核）
  都起不来 ⇒ 现场是"没启动"而非"崩溃现场"；探针须放在**被测要点之后**（双核工程放在从核已起来
  之后），复现失败先自问"是不是探针把整板按死了"（§7 速查表）

## 9. 坑沉淀

- 只沉淀会反复遇到的通用坑 → embedded-debug §6 + `KNOWN_ISSUES.md`/顶层 CLAUDE.md 速查表；
  一次性定位闭环的 bug → 问题总结 .md 存档（`SPEC_REFERENCE.md` §6.3），不进速查

## → 下一步（闭环链）

| 完成状态 | 下一个 skill | 触发条件 |
|---------|------------|---------|
| 问题解决 | 回调用方（qsh-test-run / qsh-test-gen 等） | 恢复执行 |
| 发现环境坑 | KNOWN_ISSUES.md + qsh-debug §7 速查 | 反复踩 |
| 发现领域招式 | debug-knowledge §写入 | 非一次性 |
| 3 轮未闭环 | 升级（结构化报告） | 超时 |

## 附：scons / HAL 示例验证（低频非主环境）

见 [ref-scons-hal-verify.md](ref-scons-hal-verify.md)（uart_capture / `_run.gdb` / dump 判读）。

## 链路
> **相关**→ `embedded-debug` → `debug-knowledge` · **触发**← runner(STRATEGY_DEBUG)
