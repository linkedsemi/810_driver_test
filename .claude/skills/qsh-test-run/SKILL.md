---
name: qsh-test-run
description: QSH 驱动测试执行 skill（三大类③自动化测试）：dbg_run.py 单次烧录+双串口采集+ztest 原生输出解析、test.sh 三模式、run_test.py 一键回归（批量入口 regression/run_all.py）、ztest 原生输出格式与判定标准。构建/烧录/跑用例按本 skill 操作；连不上/烧不进先查 qsh-debug；结果分析见 qsh-test-compare。
---

# QSH 驱动测试执行

用例的构建、烧录、采集、解析全流程。**连接层问题（DebugServer/串口/连接残留）
先查 `qsh-debug`**；工程规范以 `810_driver_test/CLAUDE.md` 为准。

## 1. 前置检查（每次跑测试前）

```bash
# 1) DebugServer 在跑（在线判定=能连，别用 netstat）
tasklist | grep -i DebugServer
# 2) 无 CSKYFlashProgrammer 占用（RAM load 前；烧 flash 时反过来，见 §8）
tasklist | grep -i csky
# 3) 串口没被占用（持有者不一定在进程表：VS Code 串口页签由 Code.exe 持有，
#    开不了时查 qsh-debug ref-self-heal §1 项 4 的扩展日志判据）
tasklist | grep -i python
# 4) 磁盘有空间（满盘时采集日志/报告/工具写文件会失败）
df -h
# 5) 本任务的构建目录没有被另一会话并发重建（重建会替换磁盘上的被测二进制）
powershell -c "Get-CimInstance Win32_Process -Filter \"Name='python.exe'\" | Select-Object -ExpandProperty CommandLine" | grep "west build"
```
任一异常按 `qsh-debug` §2 处理。**磁盘满**：`Edit`/`Write` 报 ENOSPC 时是**整条不生效**
（无部分写入，重试前先 `grep` 确认）；只删 `tmp/` 下含 `build.ninja` 的旧构建目录，
**勿整目录删 `tmp/`**（混有报告备份）。见 `debug-knowledge` common 域
`disk-full-write-fails-atomically.md`。

**本会话做过任何 GDB attach ⇒ 发命令/采集前先显式恢复核（G-GDB-1025-DETACH-LEAVES-CPU1-HALTED）**：
`target remote` 会 halt 核，且 `detach` ≠ `resume`；先 `gdb -ex "target remote 127.0.0.1:<1025|1026>" -ex "continue&" -ex quit`（或重启 DS）。判据 = 零字节 + **两次采样 PC 逐位相同**。

**并发重建同一构建目录（G-CONCURRENT-SAME-BUILDDIR-MIDRUN，含“收尾重烧恢复”同族）**：
别的会话对本任务 build 目录跑 `west build` 会替换被测 bin。**每次烧录前重算 md5 + 长度**（含中途恢复烧录），结论只对烧录前那一刻的 md5 负责；收尾比较 `bin_md5.txt`(pre) 与 `bin_md5_postrun.txt`。
**bin 已被替换而本轮还要继续跑 ⇒ 板上 flash 里那份才是本轮真正跑过的镜像**：`flash_program.py --dump-out` 按烧录地址/长度回读（2os：cpu1 `0x08000000`、cpu2 `0x08100000`），回读 md5 与烧录前记录逐字节一致后重烧即恢复；**长度只能在烧录时记下**（读回时无别的权威来源）。`--dump-out` 会把板子留在复位态（§8 / `KNOWN_ISSUES` #130）。见 `KNOWN_ISSUES` **#180**。

**其余前置陷阱（第 4–23、25–27 条，按主题分组；完整正文 Read `ref-run-preflight-traps.md`）**：
- **变量/介质（第 4、7–9、18–20 条；G-AB-VARIABLE-NOOP / G-AB-VARIABLE-SCOPE-NOOP / G-ITEST-I3C-IRQPRIO1-NO-EFFECT / G-ITEST-TARGET-XIP-VS-SRAM / G-ITEST-XIP-STANDALONE-CONFIRM / G-CONCURRENT-SOURCE-EDIT-MIDRUN / G-TIMING-VARIABLE-NOT-VARYING）**：某核 md5 与上轮逐字节相同 = 该核无自变量；宏要核消费 TU 与 `.i→.obj→ELF` 三段链；耗时/时序只在同介质内比较；**两组本应差一个已知昂贵项却近乎相同 ⇒ 先核自变量真进了被测调用**（运行期变体，`qsh-test-compare` `ref-compare-diff.md` 第 22 条）；**测量行齐全但某行 `n` 明显小于设计循环次数 ⇒ 样本不足，先核 `n` 再谈 spread（G-TIMING-ROW-PRESENT-BUT-LOW-N，`qsh-test-compare` §2）**。
- **构建窗口/任务书（第 12、15、16 条；G-ITEST-TASKSHEET-CLAIM-VS-DISK / G-CONCURRENT-SOURCE-EDIT-MIDRUN / G-BUILD-VERIFY-SOURCE-CHURN / G-BUILD-VS-CONCURRENT-SOURCE-EDIT）**：任务书“已改/已删”只当意图；期望项数是快照；开建前取 `git status`、前后比源 md5、收尾 `ninja -n`；**改名类**另把修正描述与 `nm` 符号逐名核对（不符且源 mtime 晚于构建开始 ⇒ `-p always` 重编重取 nm）。
- **基线/表（第 5、21、22 条；G-ZEPHYR-MEMORY-REGION-TABLE-ROUNDED / G-ITEST-BASE-IMAGE-STALE / G-SHARED-TREE-DRIFT-MD5）**：余量读 ELF 不读表；基线连 md5+构建 mtime+源 mtime；同源重建 md5 仍变先查共享树漂移。
- **配置/日志 no-op（第 10、11、14、17 条；G-LOG-DEFAULT-LEVEL-OVERRIDDEN / G-KCONFIG-UNION-DELETE-NOOP / G-PREPROC-BALANCE / G-LOGMINIMAL-REWRITES-LOG-TO-PRINTK）**：模块级级别压过全局默认；删 conf ≠ 关开关；改完 `#if` 先做平衡检查；MINIMAL 把 LOG 改写成 printk。
- **假信号（第 6、13 条；G-FIX-NO-REPRO-NOT-PROOF）**：未复现 ≠ 已修复；裸 grep 会命中注释、地址取当轮 ELF、链接成功 ≠ 特性存在。
- **跨核控制通道（第 23 条；G-ITEST-HWRESET-APP-IWDG-POLL-MBOX-DEADLOCK）**：先等对端 READY、每次只发一次、只认目标 ACK；连续 `fifo full, channel: 9` + `rc=-28` ⇒ 死锁，只能重烧。
- **用例改名/删除（第 25 条；G-ITEST-CASE-RENAME-MIDRUN）**：跑批途中另一会话把用例整体改名 ⇒ 固件编进新名而 `run_test.py::TEST_NAMES` 仍旧名，**旧名判 MISSING**（假"证据缺失"，实际 34/35 PASS）。改名/删除用例必须在**同一批**更新 `TEST_NAMES` 与 `COVERAGE.md`；复测前按名核对源与解析表。
- **模块目录（第 26 条；G-MODULE-DIR-NAME-IS-MODULE-NAME）**：`EXTRA_ZEPHYR_MODULES` 指向的目录必须存在且含 `zephyr/module.yml`；**目录名就是模块名**，改名/别名被删后旧路径消失 ⇒ `find_package` 阶段 `is not a valid zephyr module`，整工程 0 项执行（`KNOWN_ISSUES` #183）。
- **长用例 ~32 s 周期复位（第 27 条；G-BOOTROM-SEC-IWDG-32S-RESETS-LONG-CASES）**：串口反复出现 bootrom 头 + 测试列表每次从头 + `SEC_IWDG Open, time : 32` ⇒ bootrom 遗留看门狗在复位整个用例；处置 `CONFIG_WDT_DISABLE_AT_BOOT=y`，喂狗守卫写 `CONFIG_WATCHDOG`（本分叉无 `CONFIG_WDT`，写它静默空编译）。`KNOWN_ISSUES` #206。

> **命中以下词先 Read `ref-run-preflight-traps.md`**：镜像 md5 / 宏作用域 / 执行介质 / 任务书 vs 磁盘 / 基线镜像 / 共享树漂移 / 日志级别或模式 / 合并 conf / 预处理 `#if` / 负向证据 / mbox 控制通道 / 用例改名或 MISSING / 模块目录名 / 两组耗时近乎相同 / 启动看门狗 32 s 复位。

**外部环境告知（★ `SPEC_REFERENCE.md` §6.6.2）**：被测外设存在外部连接路径时，烧录采集前先报告接线/对端/串口/速率，确认后再跑；环境变更后重新回归，不复用旧报告。

## 2. 构建

> **★ 整合/app 构建的输出目录一律放 `<target>/tmp_work/<任务>/build`**（即 `.claude/tmp_work/...`），不要落在工程 `tmp/` 或 `apps/itest/driver_test/build/`。任务结束后整目录可删；落到工程目录会变成无人回收的残留（清理时常见 `810_driver_test/tmp/` 堆积大量构建树，按需清理）。
> `projects/**/tests/*/build` 是各工程 `test.sh` 的自有产物，属工程约定，不在本约束内。

```bash
cd 810_driver_test/projects/i3c_dualcore_test/tests/case_pure_i3c_12m5
./test.sh            # 只编译（SKIP_LOAD=y），打印 launch.json 片段
./test.sh -g         # 编译 + GDB 加载运行
./test.sh -r         # agent 模式；单核模板下是 no-op（见下条），双核模板会实际加载
```
- **单核 `test.sh -r` 是 no-op（G-TESTSH-R-IS-NOOP）**：单核模板在"非 `-g`"时置 `SKIP_LOAD=y`，
  而 `-r` 只置 `AGENT_RUN=y`、不置 `AUTO_GDB` ⇒ 构建分支被 `AGENT_RUN` 跳过、加载被 `SKIP_LOAD=y` 跳过，
  脚本**立即 `exit 0`、零输出**。判据 = 脚本无任何 gdb/串口动作、返回 0、不出现 `I3C_AGENT:RUN_START`。
  **单核 agent 跑用例**改用工程自带 `scripts/dbg_run.py --case <case> --raw --tgt-uart COMxx`
  （不构建、单遍 load + 采集 + ztest 解析），或先 `test.sh -g`。**双核模板**的 `SKIP_LOAD` 条件含
  `AGENT_RUN`，`-r` 会正常加载 —— 别把单核结论套到双核。
- **`-p` 口径分两条路，别混用（G-RUNALL-BUILD-PRISTINE-ALWAYS）**：
  - **手工 / 迭代构建** → `west build -p auto`（`SPEC_REFERENCE.md` §6.1.8）。
  - **脚本构建（`test.sh` / 回归）** → `scripts/test_common.sh::build_test`（双核，`:181`；`-p always` 在 `:222`）
    与 `build_single_test`（单核，`:493`；`:532`）**硬编码 `-p always`**，无 env / 参数可覆盖
    （`EXTRA_CMAKE_ARGS` 只拼 `-D`）⇒ 走 `test.sh` 的入口（`single_cap` / `build_via_test_sh` / `iwdg` / `mbox`）
    每次都 **pristine 重建**。`acquire.west_build` 一侧才用各工程的 `spec.build_progress`
    （默认 `auto`；加密 / OTBN / mbedtls / rtc / trng 类工程显式 `always`）。
    判据 = 构建日志出现 `-- west build: making build dir … pristine`（该行只证明 pristine，**不证明**用了哪个 `-p`：
    `-p auto` 需重生成时也会 pristine）；机制、代价与反例见 `KNOWN_ISSUES` **#169**。
- **`CMakeCache.txt` 的 `ZEPHYR_BASE` 固化成旧树 ⇒ 改主树后"重测"仍跑旧树、零告警（
  G-BUILD-CACHED-ZEPHYR_BASE-STALE-TREE）**：`-p auto` / `run_test.py` 单核 `build_progress="auto"` 沿用缓存，
  与 shell 环境 / `.west/config` 无关；判据 = `grep ^ZEPHYR_BASE <build>/CMakeCache.txt` + boot banner `g<sha>`
  双证据，复测一律 `-p always`（`KNOWN_ISSUES` #208）。
- **构建产物是“构建开始那一刻源”的快照；验证期间源可能被并发修正（G-BUILD-VS-CONCURRENT-SOURCE-EDIT）**：
  用例/符号改名后，先启动的构建仍产旧符号 ⇒ 收到的修正描述与 `nm <elf>` 不符时，以 `-p always` 重编
  并重取 nm，别据首次符号表收兵（`KNOWN_ISSUES` #200；窗口判据见 §1 第 16 条）。
- **"只重建 X 核"前先确认工作树没夹带其它核的未提交改动（G-CPU1-AUTO-REBUILD-PICKS-UNRELATED-UNCOMMITTED / TASK-PINNED-BIN-LOST）**：
  任务书要求"不重建该核、复用现成 bin"时，`-p auto` 一旦重建该核就把工作树里**该核的其它未提交改动**一起编进去 ⇒
  任务书钉住的 bin sha 变了，且被覆盖的构建目录里可能再无旧 bin 副本（按 sha 全树搜索无命中 = 无法回退）。
  **判据** = 重建前后该核 flash bin sha 变化 + `git status` 出现该核源改动；**纪律** = 开跑前按 sha 核任务书给的
  "现成 bin"的**磁盘存在性与 mtime**，结论只对烧录前记录 md5 的二进制负责。完整正文 `ref-run-preflight-traps.md` 第 30 条。
- **`itest` 双核构建：cpu2 先、cpu1 后；对核包内含"全条件编译"套件时开 `-DITEST_USE_PEER_REGISTRATION=ON`（
  G-ITEST-PEER-REG-OFF-DROPS-CONDITIONAL-GROUP）**：默认 `--peer-static` 把对核包静态枚举成候选；套件全在 `#if CONFIG_*` 内时
  枚举为空、只合成 `'*'`，运行期对核公布真实 case_id 后整组被裁 ⇒ `itest list` 少一整组（`peer inventory: N case(s)` 计数却正常）。
  处置 = cpu2 构建带该 option 写出 `itest_peer/cpu2.json`（`ITEST_PEER_REG_DIR` 默认 `<build>/../itest_peer`），cpu1 用同一 option
  重建、两核同树按 cpu2→cpu1 顺序 —— **缺对核登记时静默回退静态候选**（形貌与没开该 option 一样，`KNOWN_ISSUES` #203 / `ref-run-faq.md`）。
- **链接报 `region 'ROM' overflowed` / `will not fit in region 'ROM'`，紧接着成片 `R_RISCV_GPREL_I truncated` = 布局溢出连锁
  （G-ITEST-CPU2-SRAM_RO-OVERFLOW）**：cpu2 板级 `sram_ro` 只有 384 KiB。并入包前按 `budget.rom_kb` + 旧镜像余量
  核预算；不足时扩 `sram_ro` 并同步收 `sram`（实测 412K/348K、止于 `0x100BE000` 可解）。别按代码/`--no-relax` 方向查（#204）。
- **合并集 `itest_all` cpu1 必须用 XIP 变体 `lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1`**（
  G-ITEST-CPU1-BOARD-VARIANT）：RAM 变体 `lsqsh_evb@2os/lsqsh/cpu1` 在 **DT 生成阶段**直接失败 ——
  `devicetree error: /chosen: undefined node label 'sram_ro'`。机制可复核：cpu1 的
  `EXTRA_DTC_OVERLAY_FILE` 含 `sets/common/reclaim_sram_512k.overlay`（它 `/delete-node/ memory@100c0000`，
  而 `sram_ro` 正是该节点的 label），只有 `2os_cpu1_xip` 变体的 overlay 把
  `&chosen { zephyr,flash = &flash_xip_partition; }` 改指 XIP 分区（`flash_xip_partition` 也只在该 overlay 定义）
  ⇒ RAM 变体残留指向已删节点的 `&sram_ro`。**判据**：`readelf -h zephyr.elf | grep Entry` = `0x8010100`
  （`0x0801_0100`），且产物名含 `bram_xip`（`zephyr_flash_bram_xip_*.bin`）；cpu2 仍用 RAM 变体
  `lsqsh_evb@2os/lsqsh/cpu2`（入口 `0x10000000`）。移植侧清单见 `integrated/PORTING.md` §2.3/§3。
- **★ `lsqsh_evb@2os_xip/lsqsh/cpu2` 变体不定义 `sram_ro` label（G-CPU2-XIP-BOARD-NO-SRAM_RO）**：
  工程 `common/cpu2_mem_layout.overlay`（CMakeLists 注入 `EXTRA_DTC_OVERLAY_FILE`）引用 `&sram_ro` ⇒
  DTC 报 `undefined node label 'sram_ro'`，**指向该 overlay 的 `:16`**。与上一条（cpu1 RAM 变体）
  **同族、方向相反**：那边是 RAM cpu1 缺 label，这边是 **XIP cpu2** 缺 label。判据：文案是
  `undefined node label`（不是 `No such file` / `failed to preprocess`）；同一 overlay 换
  `lsqsh_evb@2os/lsqsh/cpu2`（RAM 变体）能过 ⇒ 锁定**变体**而非 overlay 语法。不改板级/工程源码时的
  临时处置 = 在该 case 的 `controller.overlay`（`DTC_OVERLAY_FILE`，**先于** `EXTRA_DTC_OVERLAY_FILE`
  处理）里加占位节点 `/ { sram_ro: sram-ro@10000000 { }; };`。机制 `KNOWN_ISSUES` **#163**。
- **手搓等价 `west build` 复现 `scripts/test_common.sh::build_test` 时，`-DCONF_FILE` 必须传 Windows 形式路径**
  （G-BUILD-HANDMADE-PATH-FORM）：脚本只对 `-DCONF_FILE` 过 `win_path()`（`:204`；`:206-208`
  拼 `base_conf;conf` 时两段都过，`:514-520` 同款），`-DDTC_OVERLAY_FILE` 原样传 POSIX 路径（`:198`/`:508`）。
  传 `/d/...` 作 `CONF_FILE` ⇒ `kconfig.cmake:326` 报 `File not found: /d/.../prj.conf` —— 这是**命令形态**
  问题，别当工程/源码问题去查。用"等价命令"前逐个参数核对脚本里的 `win_path` 转换点。
- **改过 overlay（SRAM 地址类）或改过工程目录名 / 整树搬迁，必须 `rm -rf build/controller build/target` 全量重建**：
  后者 `-p always` 的 pristine **也救不了** —— 它删的是旧 `CMakeCache.txt` 里记录的 `APPLICATION_BINARY_DIR`，
  旧路径随改名消失 ⇒ 什么都没删，配置阶段报 `CMakeCache.txt directory … is different than … where it was created`
  （机制/判据见 `KNOWN_ISSUES` **#177**；`-p auto` 同形）。
- **产物 / 加载路径由 `AcquireSpec.build_subdir` 决定，别按工程名或任务书猜**：双核
  `build/{controller,target}/zephyr/zephyr.{elf,bin}`；单核默认 `build/target/zephyr/…`，
  `build_subdir=""` 的工程（如 `otbn_test`）是 `build/zephyr/…`（`common/acquire.py:190` 默认
  `target`，`:1855` 由 `capture_case` 取 ELF）。`build/` 与 `build/target/` 是**两份不同产物**。
- **合并 set 补 `set(KCONFIG_ROOT ...)` 不必删 build，但必须核 `.config`**：`KCONFIG_ROOT` 必须在
  `find_package(Zephyr)` **之前**赋值才生效（写在之后是静默 no-op）；`-p auto` 会因
  `CMakeLists.txt` 变更重跑 cmake 并重生成 `zephyr/.config`（实测 mtime 刷新）⇒ 删 build 是多余动作。
  改完直接 `grep -E "CONFIG_<工程前缀>_" <build>/zephyr/.config` 核项目符号已出现 ——
  没接入时构建同样 `rc=0`、零告警（机制与判定见 `KNOWN_ISSUES` **#136** / `qsh-test-validate` §2）。
- **DT 预处理 `fatal error: <x>.dtsi: No such file or directory` = 模块未注册，不是文件缺失**（
  G-PFR-TPM-MODULE-REG-CLAIM）：报错紧跟 `failed to preprocess devicetree files`，发生在**编译之前**；
  overlay 的裸文件名 `#include` 只从 `DTS_ROOT_SYSTEM_INCLUDE_DIRS`（板目录 / `zephyr` / **已注册模块**的
  `include`·`dts`）解析 ⇒ 模块没经 `west.yml` 或 `set(EXTRA_ZEPHYR_MODULES …)` 注册就必失败。
  判据 = `west list -f "{name}|{abspath}" | grep <模块>` **无输出**且模块目录在盘上；
  **CMakeLists 注释里"已在 west.yml 注册"不是证据**（实测 `spif_test` / `spi_test` 两工程如此）。
  不改工程时的临时处置 = `ZEPHYR_EXTRA_MODULES=<abs>`（env 层，`zephyr/cmake/modules/extensions.cmake:3260`）。
  机制 / 三条判据 `KNOWN_ISSUES` **#156**，检查项 `qsh-test-validate` §2。
- **报"编译告警数"必须写口径 + 写"是否全量重建"（G-ITEST-WARN-COUNT-HIDDEN-BY-INCREMENTAL-BUILD + 计数口径）**：
  ① **`-p auto` 增量构建下"0 告警"是假象** —— 未重编的 TU 不产生告警输出，状态文件里的
  `compiler_warnings=0` 只说明本轮没编译到那些文件；`-p always` 全量重建实测 cpu1 **26** 条 /
  cpu2 **3** 条 `file:line:col: warning:`（与既有基线**逐条相同**，不是本次引入）。
  ② **两套口径不可混用**：**编译器告警** = `grep -cE '\.(c|h):[0-9]+:[0-9]+: warning:'`（套件1 基线 **26/3**）；
  **总 `warning:` 数**（套件2 基线 cpu1 **5** / cpu2 **6**）会把 Kconfig
  （`… was assigned the value 'y' but got the value`，如 `drivers/spi/Kconfig.dw:7`）、CMake、
  overlay（`SRAM_RW_SIZE redefined`）提示一起算进去 —— 实测套件1 cpu1 总 **27** 条里 1 条是 Kconfig 提示，
  拿去和 26 比会误报"新增 1 条"；cpu2 7 条 = 3 编译器 + 3 Kconfig + 1 overlay。
  ⇒ 结论必须写成"口径 X 下 N 条（pristine/增量）"，**别只报一个数字**。
  （该正则已在归档日志上正反复核：套件1 **27/26** 与 **7/3**、套件2 总 **5/6** vs 编译器 **3/2**
  ⇒ 两种口径确实不可互换，正则本身不误报也不漏收。）
  ③ **`CMake Warning at … (message):` 块两边正则都不命中**：全量构建实测编译器正则 = 0、
  `grep -c 'warning:'` = 0，而 `grep -ci warning` = **13**（全为 `CMake Warning`：`zstd not found` ×2
  + `No SOURCES given to Zephyr library` ×11）⇒ 报"0 告警"必须限定口径为**编译器告警**，
  并另报 CMake 提示条数。
- **任务书自带的临时诊断把构建打挂的两种形貌（G-DIAG-PRINTK-LITERAL-NEWLINE / G-DIAG-MISSING-FWD-DECL）**：
  ① `printk` 串里的 `\n` 被粘成**真实换行** ⇒ `error: missing terminating " character`；
  ② 新增 `static` 辅助函数定义在后、调用在前，文件头声明区没补 ⇒ `implicit declaration of function`
  + `static declaration … follows non-static declaration`，两核同时编不过。两者都形似"构建环境坏了"。
  **判据**：报错行号/函数名正落在本次新增的诊断块内；在**临时副本**上只补那一处（真实换行改回 `\n` /
  加一行 `static void f(…);`）后用 `compile_commands.json` 里的原命令重编 ⇒ `rc=0`、零告警。
  临时副本须额外补 `-I<源文件所在目录>`，否则 `#include "子目录/头.h"` 会 fatal。
  **处置**：带转义序列的串一律用 Edit 工具写、别走 heredoc；加 `static` 辅助函数后先看文件头声明区
  有没有同类声明可照抄。方法 `debug-knowledge` common `temporary-diagnostic-breaks-build.md`。
- **报错落在共享模块的预处理行、且该文件不在本轮写域（G-SHARED-TREE-EMPTY-DEFINED-PREPROC）**：
  报 `error: operator "defined" requires an identifier` 且该行是 `#if defined( )`（标识符被共享模块仓的
  未提交改动改空）⇒ 凡编译该文件的工程**同点必炸**，与工程 conf 无关。判据 = `grep -nE '^#if defined\(\s*\)'`
  命中 + 该文件在本工程 `compile_commands.json` 内有条目（`git -C <模块仓> diff` 只用来核来源：
  diff 为空也可能是损坏已进 HEAD，别据此判"文件没问题"）。
  处置 = 按 HEAD 原文补回标识符、**不加 Kconfig 开关**：该宏若只有注释掉的 `#define` ⇒ 补回**不改变**
  预处理走向（实测双核构建通过 + `case_default` 34+11 PASS），而 `CONFIG_...=y` 会切 DMA 通道。
  机制 `KNOWN_ISSUES` **#198**，家族纪律（报错在没改的文件里）**#115**，速查行 `ref-run-faq.md`。

## 3. 单次烧录 + 采集 + 解析（调试用）

```bash
cd 810_driver_test/projects/i3c_dualcore_test/tests
python scripts/dbg_run.py --case case_pure_i3c_12m5 --timeout 35
# 要原始串口行（逐行 marker）必须加 --raw 并重定向到文件 —— 不加则只活在内存，见第 12 条
# --ctrl-uart COMxx --tgt-uart COMxx 显式指定串口
```

脚本做什么（理解后便于排查）：
1. 枚举非 CKLink 串口（排除 32bf/cklink），全部打开
2. **两遍烧录法**：prime 轮（20s，输出丢弃）→ capture 轮（35s，串口采集）
3. 解析 **ztest 原生输出**（`common/ztest_report.py` `parse_ztest`：ZT_BOOT /
   `PASS|FAIL|SKIP - <name> in X.XXX seconds` / `INFO <name>: k=v` /
   `PROJECT EXECUTION SUCCESSFUL|FAILED`，ANSI 剥离 + `re.search()`）
4. 按 banner 识别角色（CTRL/TGT），打印 SUMMARY 表
5. **capture 轮必须持续排空 gdb stdout**：`Popen(gdb, stdout=PIPE)` 后整个窗口不读该管道 ⇒
   Windows 管道缓冲写满 ⇒ gdb 阻塞在写 stdout ⇒ DebugServer 会话停摆、目标中途 halt ⇒
   **长用例尾部（`PASS - <name>` / `PROJECT EXECUTION`）永远采不到**（窗口结束才 `communicate()`
   排空管道，gdb 才解阻塞并 detach ⇒ 固件实际跑完、RAM 结果对，只有证据丢了）。
   正解 = drain 线程（`for ln in proc.stdout: gdb_out.append(ln)`）+ `proc.wait()`；
   `i2c` 已修，其余工程的同模板 `dbg_run.py` 待逐个推广（`KNOWN_ISSUES.md` #97，
   新工程模板要求见 qsh-test-gen §1.5）。`run_test.py`（正式回归）自带 drain 线程，不受影响。
6. **prime 轮超时收尾禁用 `communicate(timeout=)`（模板缺陷，已修）**：`flash_once`
   若用 `proc.communicate(timeout=…)` 收尾——`communicate()` 在 `input=None` 时会 close stdin 并置
   `proc.stdin=None` ⇒ 超时分支的 `proc.stdin.write("\x03")` 抛 `ValueError` ⇒ 落进 `except: proc.kill()`
   ⇒ gdb **被 kill（非 interrupt+detach）**、留连接残留（违反 qsh-debug §2.3）。**23 份 live
   `dbg_run.py` 已改为 drain 线程 + `proc.wait()` + 定时写 `\x03`/`detach`**；新脚本照此，别回退
   （`KNOWN_ISSUES.md` #101，qsh-test-gen §1.5 / ref-gen-errors）。
7. **★ 烧录前就开串口、烧录后按 prompt 发命令 ⇒ 必须用「烧录起点锚点」（G-SERIAL-ANCHOR-OLD-BOOT-PROMPT）**：
   采集线程若在**烧录前**打开（为了从字节 0 抓新 boot），缓冲里可能还留着**上一镜像**的 banner 与 prompt；
   此时"一见到 prompt 就发命令"会把命令送进**旧 boot**（板子仍在跑上一轮固件），本轮证据整段作废。
   **正解**：烧录开始时记 `anchor = len(console.text())`，之后只在 `text()[anchor:]` 里先找**新 banner**
   （`*** Booting Zephyr OS`），再在该 banner **之后**找 prompt，命中才发命令；记录
   `prompt_pos = anchor + ppos` 以便事后核对。**只判"烧录已开始"（时间标志）不够** —— 旧 banner 的
   **文本位置**早于烧录，`rfind(banner)` / 全缓冲 `find(prompt)` 仍会命中它（run14 即该写法）。
   【实测】run15 `shell_matrix.py:184` 于 `flash()` 前打锚点、`:162-167` 先 banner 后 prompt，
   `matrix.log:5` 新 boot prompt **延迟 0.000 s** 发出（banner@3587、prompt@4305，均在新 banner 之后）。
   【证据边界】run15 归档 ${QSH_CPU1_PORT} 缓冲**只有 1 个 banner、banner 前无 prompt**（run1~run15 归档同）
   ⇒ "缓冲区已有旧 banner/prompt"这一具体情境**未复现**，属本锚点要防的机制风险，别当成"已观测到误发"的实证。
   **★ 反方向的坑：「reader 就绪」flag 文件必须在启动 flash 之前 touch（G-CAPTURE-FLAG-MUST-PREDATE-RESET）**：
   编排脚本常让采集端先就位、由 flash 端 `touch flash.flag` 放行；采集端是**看到 flag 才取锚点**
   （`anchor = 当前缓冲长度`）。**正确顺序 = 起采集 → touch flag → 起 flash**（采集端启动时会 unlink 旧 flag，
   故 flag 不能早于采集端）。**先 flash、后 touch** ⇒ 锚点落在 banner **之后**，`find(BANNER, anchor)`
   永远 MISS ⇒ 不报错、**静默等到 `--boot-timeout`（默认 600 s）**，期间一条命令都不发，
   形貌酷似"固件不响应 / 采集挂死"。【实测】anchor=4261 = 该轮缓冲总长（banner@2595、prompt@4258 均在其前）。
   **判据（双向自测）**：`anchor > 0` 且 banner 位于 anchor 之前 ⇒ 锚点失效（正例 anchor=4261）；
   19 份归档正常轮 anchor 全为 0 ⇒ 不误报。**"banner MISSING"单独不足** —— `regress2/diag2` 同样 MISSING
   （+5.0 s 即放弃，boot 还没打完）、锚点为 0 ⇒ 那是窗口设短，不是本坑。证据
   `integrated/runs/2026-10-27-summary-timing2/capture_console.log`（失效）vs `retry2/`（flag 先于 flash：
   anchor=0、banner@+21.2 s、prompt@+21.3 s）。

8. **★ 采集脚本等提示符只匹配尾串 `:~$`，别匹配 `uart:~$`（G-PROMPT-SPLIT-BY-LOG-LINES）**：
   对端核日志量大时，提示符回显会被日志行**切在中间**。实测 cpu1 缓冲里是
   `uart[00:00:00.020,000] <inf> soc: boot_cpu2: address: 0x10000000\r\n:~$ `
   —— `uart` 与 `:~$` **相距 74 B**、中间夹着 `<inf>` 行与 ANSI ⇒ `txt.find("uart:~$")` 在**首个
   prompt 处 MISS**（该轮 90 s 超时时缓冲共 3085 B、`uart:~$` **0 命中**），脚本**静默等满 boot
   超时**一条命令都不发，形貌酷似"固件不响应 / 采集挂死"，而 banner 与 prompt 都在、固件其实已就绪。
   注意"缓冲后期出现完整 `uart:~$`"不能证明等待也有效 —— 脚本在首个 prompt 之前就停住了。
   **判据**：banner 已出现，而 `uart` 与 `:~$` 之间夹日志行/ANSI ⇒ 是**匹配串写窄了**，不是固件问题。
   **正解** = 只匹配 `:~$`（或对去日志、去 ANSI 后的近似串做容错）；同一镜像改后
   banner@1337 / prompt@1537、烧录完成后 **+0.2 s** 命中。证据
   `integrated/runs/2026-10-28-i3c-loglevel-ab/`（`attempt1_prompt_mismatch/cpu1_console.log`
   vs 同名 run 的 `events.log`）。
9. **★ 采集脚本的 `mark()` 用字节偏移、却拿它索引解码后的字符串 ⇒ 短输出命令静默等满超时（G-CAPTURE-MARK-UNIT-MISMATCH）**：
   `raw` 是 `bytearray`，`mark()` 返回 `len(raw)`（**字节**）；而等待函数算的是
   `text()[mark:]`，`text()` 做了 **ANSI 剥离 + `decode('utf-8','replace')`** —— 长度可能**短于**字节数
   （ANSI 转义被删、非法字节落成 U+FFFD）。⇒ 偏移逐命令**累积漂移**；某条命令的新输出小于漂移量时
   切片为空，`find(":~$")` **永远 MISS**，**命令其实早已返回、提示符就在缓冲里**，形貌酷似固件不响应。
   实测：同一脚本前几条 6 KB / 26 KB 的命令都正常，`itest peer safe` 这类短输出后卡满 300 s。
   **判据**：脚本判 TIMEOUT，但归档缓冲区在 mark 之后**已有提示符**（`tail` 可见），且该命令的输出量
   明显小于前几条（小输出抵不过已累积的漂移量）。实测该轮 cpu1 缓冲里 `itest peer safe` 之后已打出
   `[itest] peer 'safe': rc=-28 status=0 -> FAIL` 和 `uart:~$`，脚本仍判 **300 s TIMEOUT**
   （`.../cpu1_console.log` 末段 vs `events.log` 停在 `SEND 6/10` 无 RETURN）。
   **正解** = 全程按字节匹配（`bytes(raw[mark:]).find(b":~$")`，脱 ANSI 也在字节层做），或 `mark()`
   改返回**解码后长度**。写新采集脚本时别混用两种单位。同类写法见
   `integrated/runs/2026-10-28-set1-full-attempt1-cpu2crash/session.py:87-113`。

10. **★ 等"命令完成"按命令自身的收尾行；别从 `runs/` 里的历史脚本复制等待逻辑**：
    `:~$` 可能被中继行切在 `~` 与 `$` 之间（同条 8）⇒ **正解 = 按该命令自己的收尾行判完成**
    （`[itest] peer '<g>': rc=` / `[itest] group '<g>' done:` / `[itest] summary`）+ 短 settle，
    不要依赖提示符。**不要**直接复制 `integrated/runs/<日期>-*/session.py` —— 历史模板带着已登记的缺陷
    （`mark()` 字节/解码单位混用、匹配 `uart:~$`），复制即复发假 TIMEOUT。
    **`itest run all` 的收尾行不唯一**：cpu2 先跑完自己的 batch 会打
    `[itest-cpu2] ===== batch done: … -> FAIL =====`，此时 cpu1 仍在跑 i3c / perf_mbox / rtc / spi 等
    后续套件（实测其后还有 >30 KB 输出），总收尾才是 `[itest] ===== batch done: …`。⇒ 等待串必须带前缀
    `[itest] ===== batch done`（cpu2 那条不含），否则会在 cpu2 收工时提前退出、丢掉 cpu1 后半段，
    形貌像"板子挂了"而实际固件仍在跑。

11. **★ job 超时必须 ≥「退化轮」的真实耗时，否则相邻两个 job 的输出互相串台（G-CAPTURE-JOB-TIMEOUT-OVERRUN）**：
    健康轮 2.8 s，但一旦某项失败，每项要等 3.4 s 超时 ⇒ 整轮可达 **120 s**；若脚本只给 90 s，
    下一条命令会在上一轮还没跑完时发出 ⇒ 上一轮的 summary 落进下一轮窗口，`results.jsonl` 里记的
    `score` 属于**上一轮**。判据：`job_<id>.log` 开头不是命令回显而是半截运行输出，或结尾 summary 的
    fail 数与**本窗口** FAIL 行数对不上。正解：退化轮超时按 **35 × 3.4 s + 余量（≥180 s）** 设，
    或发下一条前先等**串口静默**（`stat raw_cpu1.log` 连续 5 s 不变）。**归因纪律**：串台窗口里的
    逐轮归因不可采信，只有"单独发在空闲提示符上"的那一轮才可用。

12. **★ 要原始串口行当证据就必须带 `--raw`；不带时这些行只活在内存（G-RAW-LINES-IN-MEMORY-ONLY）**：
   采集线程把行追加进 `ports[name]["lines"]`，**只有 `--raw` 分支才打印**它们（`===== RAW <name> =====`
   + `+<相对秒>` 前缀），SUMMARY 只给 ztest 摘要，脚本自己**不落盘**任何串口原件。⇒ 任务书要求
   "逐行粘贴 `<前缀>_*` 标记行"却给的是无 `--raw` 的命令形态时，跑完**一行原件都拿不到**，只能补
   `--raw` 再烧一遍。**纪律**：① 拿到任务书先核命令形态，要求逐行 / 原始行证据就**当场补 `--raw`**
   并重定向到文件（`python scripts/dbg_run.py … --raw > run_<n>_raw.log`）；② 重定向 / 非 tty 通道先
   `PYTHONIOENCODING=utf-8`，否则 reason 含非 ASCII 会先崩在 SUMMARY 循环、其后的 RAW 段整段不打印
   （§4.2 G-R9ENC-1）。
   **同一个 `+X.XXX` 不是固件打印时刻，而是串口 chunk 的到达时刻**：`reader()` 用 `ser.read(256)`
   整块读，块内各行在几十微秒内依次入列 ⇒ `%.3f` 打出来同值；整块时刻又叠加 reader 线程的
   唤醒 / 调度延迟，与固件 `printk` 的真实时刻不是同一个量。
   实测 `tmp/i2cf_relay_probe/run_link_5_raw.log`（322 行带时间戳）：`ZB_SWEEP cmd=0x55/0x5f/0x60/0x7f`
   四行全为 `+9.566`，而每笔之间是 `zb_warmup()` = 3 次 burst read + `k_msleep(5)`（≥15 ms；
   `i2cf_relay_probe.c:990-999` 与 `:1277-1305`）。⇒ **时间戳只保证行序，不能用来对齐示波器波形或
   算事务间隔**；要时间轴用 §9 的 IGNITE 墙钟标记。

13. **★ reader 线程静默死亡 ≠ 板子无输出（G-ITEST-CAPTURE-READER-DIES-MIDRUN）**：
   切片只有回显 + 组横幅、raw 冻结而**新开只读探针能读到后续输出** ⇒ reader 已死（非固件挂死）；
   读异常 `close+reopen` 重连并报错、禁静默 `break`，报告写"该段证据丢失"。判据/反例/与 #97 分界
   见 `ref-run-traps.md`；模板 `qsh-test-gen` §1.5。

14. **★ shell 不回显整条命令 ⇒ 别把"命令文本出现在回显区"当"已被接受"（G-ITEST-SHELL-NO-ECHO-DUP-RUNALL）**：
   itest UART shell 可能**不回显完整输入命令**（回显被紧随其后的日志行截断）。采集脚本若把"回显区出现命令整串"
   当接受判据，会在等待超时后**重发**，制造同一 boot 内的**第二个 `itest run all`** 批跑。
   形貌 = 命令其实已执行（组头 `===== run all: N groups` / `===== batch done` 已出现），而 `b"itest run all"`
   整串在缓冲里 **0 命中**。**判据** = 命令自身输出已出现、echo 整串 0 命中。
   **处置** = 以命令**自身收尾行**为准（组头 / `batch done` / `[itest] this run ->`），不要等 echo；
   确实要重发前先确认目标输出标记未出现。重复批跑两轮 summary 通常逐组一致（无害但浪费一个窗口）。

**单核工程（otbn_test/otbn_selftest）差异**（★ `KNOWN_ISSUES.md` #23/#24）：
- **单遍烧录**：reset → load → set $pc → continue 直接采首轮。会话内
  interrupt 后二次 load 实测两度静默挂死（gdb 无任何输出）；reset 已冲刷
  I-cache，load 后 .data/.bss 天然干净，结果与两遍烧录法逐项一致。
  双核 i3c 工程维持两遍烧录不变（prime 轮确实有用）
- **写包提速默认开**：load 前发 `set remote memory-write-packet-size 16384` +
  `set remotewritesize 16384`，CKLink load 实测 **1KB/s → 41KB/s（41x）**
  （192KB 镜像 ~190s → ~5s）；`--wpacket-size 0` 关闭。stub 不接受时回
  E22 且立即失败，不会静默卡死。**★ 口径（实测）：设了就是 41 KB/s —— 41 KB/s
  才是链路瓶颈，包长请求值再变（16384/2457/1024 → 协商 2493/1820/875 bytes/write）吞吐不变、
  墙钟恒 3~4s；判吞吐看 gdb 的 `Transfer rate: N KB/sec`，别看 `N bytes/write`（qsh-debug §3.1）**
- **交互式流程（★ `KNOWN_ISSUES.md` #25）**：reset+load 后**等 gdb 打出 "Transfer rate"**
  再 set $pc+continue。一次性 `-ex` 链在 load 刚完成的瞬间发 continue，
  DebugServer 状态不佳时会被**静默丢弃**（CPU 停 halt 无 BOOT，detach 才
  跑起来，实测回归 3/3 复现；dbg_run.py 交互式 0 失败）。run_test.py
  已固化交互式 + 90s 无 BOOT 判 no_boot 强制 [RETRY] 自愈
- **免烧重跑 `--no-load`**：镜像已在 RAM（此前 load 过、未断电）时
  attach → sanity 查入口地址 `TARGET_ROM_START`（单核 1os = `0x10000000`，
  2os = `0x100c0000`，见 qsh-test-gen §1.5）→ `set $pc=TARGET_ROM_START` 重跑，
  0 烧录；另有 dump_results.py 内存兜底秒读（qsh-test-compare §3）。**单核脚本
  若把入口硬编码成 2os 的 0x100c0000，`$pc` 就设错、固件不跑、串口 0 行**
  （KNOWN_ISSUES #57）

**输出判读**：
- `UART ROLE DISCOVERY` 全 `?` → 固件没跑，回 `qsh-debug` §2.3 清理连接残留
- 失败项行有 ` FAIL - <name> in X.XXX seconds`，reason 来自 zassert 的
  `Assertion failed at <file>:<line> (<func>): <msg>`（打印在 FAIL 行之前），
  用 `--raw` 看原始日志定位
- **"本地有 SUMMARY" ≠ "本地逐项回显正常"：逐项行与 SUMMARY 走两条路（G-ITEST-LOCAL-ECHO-NOT-STARTPASS）**：
  任务书若要求"本核串口出现 `START -` / ` PASS -`"，先**分开数两类行** ——
  ① 逐项 token（ztest 的 `PRINT_DATA` 发出，工程可把它整体改道 RLOG/另一核）；
  ② 结果 `SUMMARY:`（app 自己的 `LOG_INF`，带 `<inf>` 前缀，**不经** `PRINT_DATA`）。
  实测 run10c：cpu1 本地 `START -` / `PASS -` 各 **0 行**，`SUMMARY:` **72 行**（51 PASS /
  17 NOT_RUN / 2 FAIL + 2 条汇总），而同一批逐项 token 经 RLOG 中继到 cpu2 是
  34 START / 33 PASS / 1 FAIL。**判据**：要求本地逐项行就数本轮日志（0 就是 0，不能用
  SUMMARY 顶替）；要解释"为什么 0"，再核 `PRINT_DATA` 覆盖是否存在本地 `printk` 分支，
  且必须核**本轮镜像对应的源版本**（源 mtime 晚于镜像 ⇒ 读到的是别的版本，见 §1）。
- **烧录是否真的发生 = 验 gdb 输出至少出现其一（`Start address` 或 `Transfer rate`），不看退出码**：
  `file` 路径被 Windows 反斜杠污染（`str(Path(...))`）时 `load` 只打
  `No executable file specified`，而 **gdb 仍退出 0**（`restore` 也照常成功）⇒ 镜像根本没装、
  RAM 里跑的是上一轮旧固件（可表现为被测侧全 FAIL，误判成改动有问题）。
  gdb 路径一律 `Path(...).as_posix()`（qsh-debug §3）
- gdb 输出存 `tests/dbg_gdb_last.log`，flash 失败时看它尾部

## 4. 一键全量回归

### 4.1 批量总控（★ 首选入口：regression/run_all.py）

```bash
cd 810_driver_test
python regression/run_all.py                # 环境预检 + cases.yaml 全部启用 case
python regression/run_all.py --no-precheck  # 跳过预检（调试用）
python regression/run_all.py --no-erase     # 跳过全量前 flash 全片擦除
python regression/run_all.py --dry-run      # 只列启用 case 与映射脚本
```
- **★ 批量路径职责边界（用户裁定）**：批量**稳定优先** —— **不为单个 case 的失败
  额外花时间与调试风险去自动定位**。gdb 在批量里**只负责烧录**，判定证据**只认串口 token**；
  批量**不自动**调内存兜底 / 抓 `$pc` 快照（`acquire.py` 已写死 `mem = None`、移除自动快照调用）。
  批量跑完**就出报告**（§4.3 / `qsh-test-compare`），**定位是独立活动**（走 `qsh-debug`），不混进
  批量路径。保留的失败证据 = 串口原始行归档；保留的稳定性机制 = E-2 前置 DS 预检 + 自愈重试
  （见下条）。原则本体见 `SPEC_REFERENCE` §6.4.10。
- **★ 脚本内调 `test.sh` 不能写裸 `"bash"`（G-SUBPROC-BASH-RESOLVES-WSL）**：Windows 上
  `CreateProcess` **先搜 System32 再搜 PATH** ⇒ `subprocess.run(["bash", …])` 命中 **WSL bash**
  （cwd 成 `/mnt/d/...`、`west: command not found`、`rc=127`），不是 Git Bash ⇒ 脚本**什么都没跑**，
  形貌却像"构建失败"。一律用 `common/acquire.py::find_git_bash("filtered")` 返回的**绝对路径**
  （与烧录/GDB 同一解析点；`fixed` 不过滤 system32，别用它调脚本）。判据：`rc=127` **且** stderr
  含 `west: command not found` **且** `bash -c 'pwd'` 给 `/mnt/d/...`（WSL 形；Git Bash 给 `/d/...`，
  本机两向实测）—— 单看 `command not found` 会与"真缺 west 工具链"混淆；也**别**用"`pwd` 是否 `D:/`"判
  （Git Bash 也是 `/d/...` 形，要 `pwd -W` 才给 `D:/`）。
  机制见 `debug-knowledge` common 域 `subprocess-bash-resolves-wsl.md`，条目 `KNOWN_ISSUES` **#161**。
- **cases.yaml**：YAML list（`cases:` 下每行一个 case 目录，相对
  810_driver_test），`#` 注释 = 屏蔽。VS Code YAML 模式下 `Ctrl+/` 可直接
  toggle 注释。
- **`--dry-run` 不触发哨兵审计**：`main()` 在 `args.dry_run` 处
  `return 0`（`run_all.py:425`），而 `audit_stale_elves()` 在 `_run_all()` 内（`:495`，
  **全片擦除之后**）⇒ `--dry-run` **永远看不到哨兵清单**（"只列 case"≠"列旧镜像"）。
  **要核哨兵清单**只能实际跑 run_all（含全片擦除），或直接
  `import run_all; audit_stale_elves(read_cases())`（本批用后者：51 启用 case，
  检出 38 个缺哨兵旧镜像）。相关：§4.2 / KNOWN_ISSUES #88。
- 流程（按 run_all.py 代码实际顺序）：flash 全片擦除一次 → **分配会话目录**
  （`SPEC_REFERENCE.md` §6.4.1）→ 环境预检（`SPEC_REFERENCE.md` §6.4.6，FAIL=exit 2 交 qsh-debug，报告写入该目录）→
  逐 case 调对应工程 run 脚本 → 日志存 session/logs/ →
  **单 case FAIL 不阻断后续**；退出码 0=全 PASS / 1=有 FAIL / 2=预检 FAIL
- **★ 跑批前先核「被测分支」是否含既有修复 —— 分支差异常被误读成驱动回归（G-BRANCH-1）**：
  全量回归的工作树可能停在**不含既有修复**的分支上（实测：工作树 = 分支 `linkedsemi`，而 09-23 的
  dma/emmc/qspi/wdt 修复**全在 `driver_test` 分支**、`linkedsemi` 一条都没有；`当轮归档（未入库）`
  多例 FAIL 即此）⇒ 这些驱动齐刷刷 FAIL 看似"回归"，实为**修复未合入当前分支**。**判据**：
  ① 跑批前 `git -C ../zephyr branch --show-current` 记下被测分支；② 对"上次 PASS 这次 FAIL"的驱动，
  先 `git -C ../zephyr merge-base --is-ancestor <该修复commit> HEAD` —— **返 NO 即分支差异**，
  别按代码回归逐 case 排查。与 `KNOWN_ISSUES` #108 / O-16（未提交改动被 `checkout` 冲掉）**同族、
  方向相反**：本条是改动好好地躺在**别的分支**上。机制与处置见 `SPEC_REFERENCE` §6.8.1。
- **★ 结果作废判据（单点故障 → 级联假 FAIL）**：会话 `logs/` 或 DS 自身日志
  出现 **`error 138`** 或 **`DebuggerServer quit`** ⇒ 这是 CKLink **瞬时故障** 让 DebugServer
  自杀（探针**仍在 PnP 枚举中**，**不是**物理掉线，见 `qsh-debug` §2.3a）。**DS 一死，后续所有
  case 都会以 `error 138` 收场** ⇒ **该批次后续 case 的 FAIL 整段作废、不得引用**（它们是同一次
  单点故障的级联，不是各处回归）。**识别信号**：连续多个**不同工程**的 case 齐刷刷 FAIL 且都带
  同一 `error 138`、而各 case 本体此前 PASS ⇒ 先怀疑 DS 单点，**别逐 case 排查**。处置：重启
  DS 后整批重跑。
- **每 case 前置 DS 存活检查（★ G-E2，已修，24 工程全覆盖）**：判据 =
  `common/acquire.py::ensure_debugserver_alive()` **一处实现、两处调用** —— ①
  `regression/run_all.py` case 循环内逐 case ②**五个 L1 策略入口**（`single_cap` /
  `_ports_dict_one` / `dual_run` / `mbox` / `iwdg`）⇒ 24 工程全覆盖（含不经 run_all 的单跑），
  `run_test.py` 一行未改。阶梯 = 健康（零副作用 netstat）→ 清 gdb 连接残留 → 重启 DS；
  仍不活 ⇒ **fail-closed**（run_all 记 `ENV` + summary `ENV-ABORT`，单跑明确报错中止该 case），
  **绝不放它退化成 `error 138` 假 FAIL**。验收（故障注入 A/B）：DS 掉线场景改动前
  **4/4 假 FAIL** → 改动后 **3/4 通过**（只损失被故障正中的那一个 case）。
- **健康判据不得用 `probe_gdb_alive()`（★ G-E2-1）**：任何 `gdb 连接 → detach → 退出`
  **必留连接残留**（`KNOWN_ISSUES.md` #17）⇒ 用 gdb 探活会**自己制造残留**、把"健康"变成
  "需要重启"（每 case 白多 ~35s）。健康路径只用**无副作用**的 netstat（1025 有 LISTENING
  **且**无 ESTABLISHED）。判据须抗抖动：不靠一次 netstat 下结论 —— **15s 轮询**等 listen 就绪、
  netstat **连续 3 次失败**才认定死（防错杀活实例、白重启）。健康路径实测 **24ms/case**。
- **★ 起后台长任务用绝对路径（G-E2-2）**：`cd X && cmd > log &` 后台化的是**整条链（含 `cd`）**，
  父 shell cwd 不变 ⇒ 按相对路径找日志必扑空 ⇒ **被误读成"没启动"而重复启动** ⇒ 两个
  `run_all.py` 并发抢板子、结果互相污染。纪律：后台命令用**绝对路径**重定向
  （或 `(cd X && cmd) > /abs/log &` 明确分组）；"日志没出现"先查**进程表**再判断死活
  （`debug-knowledge` common 域 `bash-bg-cd-subshell.md`）。
- **★ 碰过 cpu2 调试端口 `1026` ⇒ 下一次批跑前必须重启 DebugServer**：DebugServer
  为 cpu2 另开第二个 GDB 端口 **1026**（`qsh-debug` §6「cpu2 通道」）。**任何对 1026 的 gdb
  访问（含 `detach`）都把 cpu2 留在 halted**（PC 停 `__start`@0x10000000）⇒ 不重启 DS，
  **本批后续 case 的 cpu2 侧全部不运行**：CTRL 串口 0 字节、cpu2 `.bss` 保持上一轮陈旧值或全 0
  （会被误读成"结果为空/被抹"）。识别信号：cpu2 侧 0 字节且 `.bss` 像没跑过 ⇒ 先问"本会话有没有
  碰过 1026"。处置 = 重启 DS 后整批重跑（`KNOWN_ISSUES.md` #98 / `qsh-debug` §2.3 / §6）。
  （要让 1026 **出现**：先跑起 cpu2 → **重启 DebugServer** 让调试器重枚举核（软件动作，可自动化）；配方为用户提供，见 `qsh-debug` §6。）
- **★ 跨核共享外设的 DT 必须两核一致：改了通道宽度 ⇒ 两核同批重建、同烧（G-DUALCORE-MBOX-WIDTH-COUPLING，反例坐实）**：
  跨核 `mbox`（如 `mbox_consumer_otbn_crypto`）**两核共用同一物理 fifo 区** ⇒ 板级 DT 的
  `mboxes = <&mbox 1 <W> 1 <W> 1>` 宽度若**一核新（64）一核旧（32）**，**混烧即复现原始 MTU 故障**：
  **客户端**每次代理发送报 `<err> mbox_linkedsem: mbox: msg size error, channel: 1, msg size: 48, mtu: 32`
  （本轮 24 次）⇒ 客户端 17 FAIL / `PROJECT EXECUTION FAILED`，而**服务端**（64）本地矩阵全 PASS / `SUCCESSFUL`。
  ⇒ **凡改了跨核通道的报文大小/宽度，两核必须同一批重建、同一批烧录** —— **禁止**只重建一核或复用另一核旧产物。
  这是**硬约束**（不是保守习惯）。**可复用反例手法（不改维护者文件）**：临时 overlay `#include` 原 case overlay +
  覆盖 `&<mbox 节点> { mboxes = <&mbox 1 32 1 32 1>; };`，**只对一核** `build_test`、另一核用原产物，混烧对比即复现。
  机制（通道 MTU = DT `fifo width`）见 `KNOWN_ISSUES` #122 · `debug-knowledge` mcu 域 `mbox-channel-width-dt-fifo.md`；
  证据 `当轮归档（未入库）` §5。
- **★ `mboxes` 首格是「DT 子节点枚举序」不是通道号：板级新增 mbox consumer ⇒ 所有自加 consumer 整体后移（G-MBOX-CHANNEL-INDEX-SHIFT）**：
  `mbox_linkedsemi` 按 `DT_INST_FOREACH_CHILD_STATUS_OKAY` 的**遍历序**建 `fifo[]`，`mbox_send()` 把
  `mboxes` 首格**直接当数组下标**（`mbox_linkedsemi.c:178`）⇒ 首格 = 本节点在 `&mbox` 下的**序号**。
  板级新增 `mbox_consumer_pcc1`（序号 4，width=2；`zephyr` `b4cb868041e`）后，各工程追加的
  `rlog_channel` 实际序号变成 **5**，而 overlay 仍写 4 ⇒ 127 B RLOG 帧打进 width=2 的 pcc1：
  `msg size error, channel: 4, msg size: 127, mtu: 2`；`common/rlog.c` 每行重试 200×2 ms≈400 ms
  ⇒ 从核 token 全丢、测试推进被拖慢。**实测形貌**：20 个 case 连锁 FAIL（i3c_dualcore×7 /
  i3c_i2c_switch×2 / i2c_pure×2 / app_iwdg×3 / mbox×6），而**数据面断言一条都没出** ⇒ 极易误判成
  I2C/I3C 驱动或接线回归。**判据**：① `serial_TGT.log` 有该错误行；② 数 `zephyr.dts` 里 `&mbox` 下
  `vnd,mbox-consumer` 子节点序（**别信 overlay 注释「板级已占 0..3」**，它不随板级 DT 更新）；
  ③ 按"序号错位"判，不把 `channel: 4` 当常量（板级还会再增长）。
  **修复**：`mboxes` 首格 4→5（两核同改、同批重建同烧）；`mbox_test` 自有的两个 consumer
  同步 4/5→5/6。机制与全库复核清单见 `KNOWN_ISSUES` #132。
- **识别"放大"的判据（不随修法过期）**：24 份 `run_test.py` 中**只有 6 份**定义
  `DEBUGSERVER_EXE`（`i2c` / `i3c_dualcore` / `i3c_i2c_switch` / `mbedtls` / `otbn_test` /
  `otbn_selftest`，其余 18 份自身无 DS 自愈）⇒ **绕过上面的入口、裸跑**那些
  `run_test.py` / `dbg_run.py` 时 DS 一死仍只能 `error 138`（F1 残留）。判据：连续多个**不同
  工程**的 case 齐刷刷 `error 138`、而各 case 本体此前 PASS ⇒ 先怀疑 DS 单点，**别逐 case 排查**
  （处置见上条 / `qsh-debug` §2.3a）。
- **双核 UART 由 run_all.py 显式注入**（${QSH_CPU2_PORT}/${QSH_CPU1_PORT}，`--ctrl-uart/--tgt-uart`）
  ——双核 run 脚本**必须显式 UART，不支持自动发现**（实测；
  单核脚本可自动发现）
  - **★ `--no-precheck` 且无 `port_mapping.json` 时角色靠"猜"（G-RUN-1）**：此时 `run_all.py`
    按**串口枚举顺序**取头两个口当 CTRL/TGT（`CTRL,TGT = _ports[0], _ports[1]`）——**顺序与物理
    角色无关**。实测猜成 `CTRL=${QSH_SPARE_PORT}`（应为 ${QSH_AUX_PORT}/MCP2200）⇒ 双核逐项 token **全丢**（角色错 ⇒
    采集端口对不上）。跳过预检复跑**必须显式指定** `PRE_CTRL_UART`/`PRE_TGT_UART`（run_all 的
    env 入口；`--ctrl-uart/--tgt-uart` 只往下游 run 脚本传），**别信默认推断**，也别因"它自己打了
    一行猜的日志"就以为猜对了。
  - **★ 预检"自动发现"分支要求「全部非 CKLink 口都能打开」（G-ENV-<port>）**：此模式下一个
    **无关口**（桌面新插入、被别的进程占用的 CP210x 等）打不开（`PermissionError`）就能让**整个预检
    FAIL、批量直接中止** —— **不是**被测板串口坏。**判据**：`precheck_report.md` 写 `不可开: ['<port>']`
    而其余口正常 ⇒ 无关口在拖后腿（**先确认被占的不是本板 CTRL/TGT 口**；是则属真缺串口，另按缺串口处置）。
    **处置**：显式指定 `PRE_CTRL_UART`/`PRE_TGT_UART`（显式分支**只校验这两个口**、不再要求全体可开，
    也是 `run_all.py` 注释推荐的模式）。**运行期不受影响**：`common/acquire.py::discover_ports()`
    对打不开的口只 `log WARNING` 继续（不中止），单核对侧 `find_tgt_uart()`（显式 CH342）亦然
    ⇒ **只有预检这一关是严格的**。
- **清理进程纪律（★ KNOWN_ISSUES #62）**：回归中要清残留时**只 `TaskStop` runner 的父任务**；
  清 gdb 用 `netstat -ano | grep :1025` 取对端 PID、清 west/ninja 用
  `tasklist | grep -E "west|ninja"` 取 PID，**一律按精确 PID**。
  **禁 `taskkill //F //IM python.exe`** —— west/ninja/run_test.py 本体全是 python 进程，
  按名字杀 = 连坐自杀，症状 = 每个 case **秒级整齐** `BUILD FAILED`（极易误判成代码回归）
- **长时回归的启动方式 + 可续跑兜底（★ KNOWN_ISSUES #64）**：长时（>1h）后台批量任务**可能**被外部中止，
  **用 Bash 工具的 background 任务跑更易被中止**（实测两次都在 ~66 分钟、第 21 case 处被 kill：
  整棵 python 树消失、DebugServer 独活、**无** `BUILD FAILED`）。**想真正一次连续跑完 → 用
  `nohup python -u regression/run_all.py > <log> 2>&1 &` 从 Bash 启动（脱离工具任务进程组）
  + 自主轮询日志**（实测一次连续 98 分钟 30 case 跑完无中止）。**日志重定向一律用绝对路径** ——
  `cd X && cmd > log &` 会连 `cd` 一起后台化、父 shell cwd 不变（G-E2-2，见下条）。同时仍**默认按"可续跑"设计**兜底：
  `run_all.py` 跑头部 + **幂等 resume 脚本**（写 done 标记、重跑自动跳过已完成 case）补齐尾部；
  **中断点与续跑情况必须写进报告**，禁止拼成"一次跑完"。心跳里见"整棵 python 树消失"
  = **外部中止**（非崩溃、非硬件、非上面 #62 的自杀）→ **直接续跑，勿重复排查环境**。
- **★ 验收口径 = fresh boot 单次批跑；同一 boot 内反复跑 `itest run all` 会累积退化（G-ITEST-REPEAT-BATCH-DEGRADES）**：
  实测同一 boot 第 1/2 次批跑 `BOTH pass=277 fail=5`（i2cf 15/19 + i3c `write_stop_read_32`），
  第 **3** 次降到 `pass=273 fail=9`（i3c 多 1 项 + `trng0::apb_isr_busywait`，i3c targets 34/1）；
  另一次 fresh boot（先跑 pf/man）为 `pass=278 fail=4`（cpu1 130/0，spif 18/18）。⇒ ① 结论只取
  **fresh boot 的第一次批跑**；② **禁止**"同一 boot 多跑几次 / 取最好一轮"当验收；③ 报"回归"前
  先说明该轮是本 boot 的第几次批跑（判读侧 `qsh-test-compare` §5 第 19 条）。
  证据 `integrated/runs/2026-10-29-vendor-layout/`（`all2_*` vs `all3_*`、`allF_*`）。
- **★ `itest` 套件 deadline 超时 = 锁存，不是可继续的普通失败（G-ITEST-DEADLINE-LATCH-NO-SHELL）**：
  串口见 `TIMEOUT suite '<s>' exceeded <N> ms (runner has not returned)` + `RESET REQUIRED: a suite timed out`
  之后，① 后续 `itest run` 全被拒（`REFUSING …: RESET the board`）；② **cpu1 shell 也不再处理输入** ——
  实测 `kernel uptime` / `kernel reboot cold` 均无回显，只剩每 ~30 s 一条 `still latched` ⇒ **软件复位不可用**，
  只能 flash 工具硬复位（重烧或 `--reset-and-run`）后 fresh boot 重跑；别再发 `kernel reboot`。
  ③ `itest run all` 的两轮结构里 **`iopmp` 是整批最后一个组**（`itest_run.c::run_all_groups` 的 pass 1 只跑
  iopmp），中途锁存则它只会"跑到被拒"、**永不执行** —— 报告里缺它**不是漏跑 bug**。锁存之后的组
  **从未执行**，不得按 FAIL / 缺失归因；已跑部分只覆盖到锁存点之前。机制与判据 `KNOWN_ISSUES` **#181**。
- **★ 命令文本没被回显 = 命令根本没进 shell，不是固件挂死（G-ITEST-CMD-NOT-ECHOED-NOOP）**：
  在**干净提示符**上发出 `itest summary` 却无任何回显、raw 字节数冻结（实测：`itest run i3c` 后 cpu1 已回
  `uart:~$`、静默 5 s 发出，180 s 内 0 字节增长，判 `summary MISSING`）；3.5 min 后新会话在原位重发
  **同一条命令**立即成功（1551 B）。**判据**：raw 日志里**没有该命令文本的 echo**（先排除开机 banner 的
  `shell ready: … 'itest summary'` 行）⇒ 命令未进 shell，**别判固件挂死、别重烧**；在干净提示符上重发即可，
  已跑结果不作废。**反例**：有 echo 无结果 ⇒ 已进 shell，按执行/固件排查；若见过 `TIMEOUT suite` +
  `RESET REQUIRED` 则先按上一条 **#181** 锁存处理。机制**未定位**（疑命令收尾窗口 / 串口 RX 时序），
  只作判读与处置。机制与证据 `KNOWN_ISSUES` **#184**。

### 4.2 单工程/单 case 回归（run_test.py）

```bash
cd 810_driver_test/projects/i3c_dualcore_test/tests
export I3C_CTRL_UART=${QSH_CPU2_PORT} I3C_TGT_UART=${QSH_CPU1_PORT}   # ★ 双核必须显式（无自动发现）
python run_test.py [--case case_pure_i3c_12m5] [--session-dir <dir>]
```
回归行为（`SPEC_REFERENCE.md` §6.4/§6.2，所有 run_test.py 一致）：
- **判据核心（★ §6.2）**：两遍烧录（prime 判“任何 ztest 输出”、pass-2 判 ZT_BOOT）；**连续 20s 零输出** = 环境问题中止；BOOT 后 10s 无新字节且已见完成标记 = 套件结束提前杀（**双核标记取两侧 OR**：对端每项打标记时可能提前收窗，见第 25 条）；串口实时采集；`re.search()` 不锚点；每 case 前后 DS 按需自愈；回归前全量构建（哨兵守卫 + `audit_stale_elves()`）。

**边界与陷阱（按主题分组；完整正文 Read `ref-run-single-regression.md`）**：
- **采集窗口/归档完整性（第 1、2、13、20–23、25 条；G-TRI-2 / G-FAMFILL-1 / G-ARCH-H1-1 / G-ARCH-H2-1 / G-O35-1 / G-I2C-PERITEM-DONE-EARLY）**：窗口按进度判活；哨兵只验符号不验新鲜度；`内存兜底: 不可用` + `来源=missing` 是预期形貌；窗口下界看 `clear()` 竞态；判 BAD 先分成因、退出码 `3` 视作“没判”；**双核对端每项打完成标记 ⇒ 可能提前 `done`、尾部 `missing`（第 25 条）**；H1/H2/H3 与多套件/D2 误报见 ref。
- **新鲜度/任务书镜像（第 3–7 条；G-REDRUN-1 / G-DEADFILE-COMPILE-FALSE / G-ITEST-TASK-BIN-STALE / G-ITEST-TASKBIN-ELF-MD5-DRIFT / G-O24-1）**：红跑结论由“产物 mtime vs 源 mtime”决定；“已定稿”≠可编译；任务书镜像/产物路径可能早于源码或不是实际加载那份；shell 新鲜度门超时要 `|| rc=$?` 接住。
- **采集路径选择（第 8–10 条；G-O24-2 / G-O24-3 / G-PCSNAP-1）**：按 L1 策略选 case；核 shell 加载段选 `single_cap`（`style="z"` 才回声）；批量不自动抓 `$pc` 快照。
- **会话目录/复测（第 11–12、19 条；G-RUN-1 / G-P2V-2 / G-RUNTEST-AGGREGATE-ONLY）**：patch `report_dir.allocate_session_dir`；先取证再复测；不带 `--case` 只写聚合报告，`_all_cases` 不进 summary。
- **判定字段/覆盖度（第 14–18 条；G-ITEST-ERASE-ONLY-RESET-BREAKS-PEER / G-RUNTEST-MULTICASE-ITEMSET / G-I2CF-CASE-CONF-BUILD-CONF）**：`mem_state` 非 ok 则 fail-closed；`--timeout` 跨轮必须同值；恢复性复位后 peer 组只作废；单测项 case 框架已修；`build_conf` 按 `case.conf` 存在性动态取。

- **报告归档（会话目录）**：Markdown + JSON 写到
  `810_driver_test/reports/<YYYY-MM-DD>-<idx>/<project>_<case>/`（`common/
  report_dir.py` 统一分配，禁止自算路径）；`summary.md` 只在会话目录最外层，
  **行粒度 = case**（key `<project>_<case>`）；不带 `--session-dir` 自动分配
  新会话目录

- **INFO 约定行解析**：`INFO <test_name>: k=v[,k=v]` 数值型实测（吞吐/占比等）
  进报告“实际”列（`SPEC_REFERENCE.md` §6.5.4）

- **内存兜底合并**（**批量路径已不调用**，见 §4.1 / `SPEC_REFERENCE.md` §6.4.10；
  机制保留，仅供 `dbg_run.py` / 人工按需）：**批量**不再于 case 跑完后调
  `dump_results.py --case <case> --json`（`acquire.py` 已写死 `mem=None`）。机制细节仍适用：
  串口缺项用内存值补、来源标 `mem`；数组全 -1 的项算 NOT_RUN 且 case 判 FAIL；GDB 读不到内存
  标记 `mem-unavailable` 不阻断（`SPEC_REFERENCE.md` §6.4.3）。

> **第 24 条 · G-R9ENC-1**：`dbg_run.py` 无 `reconfigure`，非 tty 下非 ASCII 会崩 ⇒ 跑前 `PYTHONIOENCODING=utf-8`。
> **命中以下词先 Read `ref-run-single-regression.md`**：单工程回归 / 哨兵 / 源码 mtime / 红跑 / 复测覆盖 / 任务书 bin / 采集窗口下界 / 归档完整性 / H1 H2 / 判 BAD / 内存兜底 / mem_state / timeout / 恢复性复位 / 单测项 case / case.conf / 聚合报告 / L1 策略 / 提前 done / 尾部 missing。

- Windows 下超时用 Python `subprocess.run(timeout=...)`，**不用 bash `timeout`**

### 4.3 离线重放（不碰板子；只改了脚本时首选）

- 判定 / 渲染 / JSON / summary / `common/process.py` 等**纯数据处理**改动**不需要上板** ——
  用归档的原始串口行重放即可（"什么改动可离线证"的判据见 `SPEC_REFERENCE.md` §6.4.9）。
```bash
cd 810_driver_test
python regression/replay.py --session reports/<date>-<idx> --list    # 列可重放 case
python regression/replay.py --session reports/<date>-<idx> --case <proj>_<case> --l2-direct★
python regression/replay.py --session reports/<date>-<idx> --project <p> --l2-direct --freeze-time
```
- **★ `--l2-direct` 必加**（仅 `--list` / `--render-from-json` 可不加）：不加即走工程 `main()`
  ⇒ **非离线、且不产出报告**（表现为「**跑很久、`tmp/replay/` 是空的**」）。判据与机制真源：
  `qsh-test-compare` §4 / `FRAMEWORK_MAP.md` §3。
- 输出默认落 `tmp/replay/<会话>/`，**绝不覆盖 `reports/`**；`--render-from-json` 用于校验渲染接线。
- **⚠️ "离线"≠ 一定不碰板子**：隔离网的屏蔽名单**曾漏收 `ensure_debugserver_alive`**，
  而它是 **11 个 PORTS_DICT 族工程的每 case 前置** ⇒ 对这些工程重放**会真探 1025 / 重启 DebugServer**
  （一票否决的真身，当时未搬的 `after` 子树即为证）。**✅ 已修**：改成「枚举 `acquire.__all__`
  + 自动收编」的 fail-closed 自检 `_assert_isolation_net()`（**import 期即跑**；名单漏项 / 幽灵项 /
  未分类入口任一即 `RuntimeError`）。**★ 但仍别把 `guard_demo` 自检 PASS 当成"补丁打严了"** ——
  它的 `FORBIDDEN` 是**手写 7 条**、不含该名，**"自检 PASS"从来不构成"隔离网无洞"的证据**。
  范围与实现见 `OPEN_ITEMS` **O-40** · `SPEC_REFERENCE` §6.4.7。
- **不可重放**（必须上板）：L1 采集段（时序）、mem 兜底（内存未归档）、固件 `.c/.h`。
- 分层全景 + 「改哪层要验什么」速查：`FRAMEWORK_MAP.md`。

## 5. ztest 原生输出格式与判定标准

```text
ZT_BOOT <core>                            # glue printk，test_main 第一行（BOOT 判据）
Running TESTSUITE <suite>                 # ztest 原生，套件开始
START - <name>                            # ztest 原生，逐项开始
 PASS - <name> in X.XXX seconds           # ztest 原生，逐项判定
 FAIL - <name> in X.XXX seconds
 SKIP - <name> in X.XXX seconds
INFO <name>: <k>=<v>[,<k>=<v>]            # ZT_INFO 宏，实测数值（`SPEC_REFERENCE.md` §6.5.4）
Assertion failed at <file>:<line> (<func>): <msg>  # zassert 原生，FAIL reason（`SPEC_REFERENCE.md` §6.5.5）
PROJECT EXECUTION SUCCESSFUL|FAILED       # ztest 原生，本核套件完成标记
```
判定标准（`SPEC_REFERENCE.md` §6.2）：
- 单核：该核全项 `PASS - <name>` + 本核 `PROJECT EXECUTION SUCCESSFUL`；
  双核：同名测试项**两核各自 `PASS - <name>`** + 两核各自 `PROJECT EXECUTION
  SUCCESSFUL` 才算过；单核假 PASS（如 target 只校验部分）不算
- **窗口到点不是失败（`execution=TRUNCATED_AFTER_ALL_ITEMS`）**：
  全项**都已拿到确定结果**（token/mem，无 MISSING）且全 PASS、只缺收尾标记 ⇒ 判 PASS
  并标注；**有项无证据 ⇒ 仍 FAIL**（红线）。**零证据（0/0）也不得判 PASS**
  （`all([]) == True` 陷阱）；双核**某一核整体**无确定结果 ⇒ 不得因另一核完好判 PASS
- **组/套件侧的"0 项 PASS"同样是零证据（G-ITEST-GROUP-VACUOUS-PASS）**：
  按名跑组（`itest run <suite>` 类）对**没编译进镜像的 suite** 返回
  `group '<x>' done: suites=0 pass=0 fail=0 -> PASS` —— 命令本身成功、退出判 PASS，但**零覆盖**。
  实测（`itest_crypto_hw` 关 OTBN 后）：`pointops` / `thread` 不再编译
  （`#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN)` 门控；`thread` 另需 OTBN RSA+AES+SM4 组合宏）
  ⇒ 两条命令都"PASS"却一项未跑。**判据两步**：① 先核 `itest list` 里**有没有**该 suite；
  ② 再看该行 `suites=` 是否 **> 0**。`suites=0` 一律记作**未覆盖**，不得写进"通过"列；
  报告里出现"某 suite PASS"必须附 `suites=N` 与 `itest list` 证据。
  生成侧 `qsh-test-gen` §1.6 第 26 条；证据 `integrated/build/run6b/RESULTS.md` §3/§5。
- **双核例外（i3c_dualcore_test）**：target `test_main` 不返回（`SPEC_REFERENCE.md` §6.1.1）
  → TGT 端口**没有** `PROJECT EXECUTION` 行，属设计；该工程完成判定 =
  CTRL 侧 SUCCESSFUL 且 TGT execution != "FAILED"（样板 `run_test.py`
  `evaluate_case`）。i2c/i3c_i2c_switch 仍按两核各自 SUCCESSFUL 判
- 以机器输出为准，肉眼扫串口不可靠；逐项输出依赖
  `CONFIG_ZTEST_VERBOSE_OUTPUT=y`（`KNOWN_ISSUES.md` #26，=n 则 START/PASS 行被抑制全 MISSING）
- ztest/glue 输出 printk 直出 UART（无 LOG 前缀）；解析用 `common/ztest_report.py`
  `parse_ztest`（ANSI 剥离 + `re.search()`），勿自写解析器
- **token 拼写两类，核"TGT 有没有证据/分拣到没到位"时别只数 ztest 正则**：
  **D1** = ztest 原生 `PASS - <name> in …`；**D2** = 自定前缀
  `<PREFIX>:<core>:(PASS|FAIL|SKIP):<name>`（`NATIVE_PREFIXES` 白名单）。拿 ztest 正则数 D2 工程的
  TGT 会得 `zt=0` ⇒ 误判"分拣失败"；判据 = 先看 `ZT_BOOT <core>` / `<PREFIX>:<core>:BOOT` 是否存在，
  再**按该工程自己的文法**分类计数（`SPEC_REFERENCE` §6.9.1 / qsh-test-compare §2）
- **完成标记可能不止一条**：app 若自打 `printk("PROJECT EXECUTION …")`，会与 ztest 强 `main()`
  的 `end_report()` 并存（固件不调 `ztest_run_all` 时后者不读 stats、**恒打 SUCCESSFUL**，是空跑）
  ⇒ 同一核流出现相反标记时**不得取最后一条**，须交叉 GDB 读 RAM 记账后再判
  （`KNOWN_ISSUES.md` #98、qsh-test-compare §2；新工程固件不应再自打，qsh-test-gen §1.4 第 5 条）。
  另一来源：**app 经 RLOG 中继的 DONE 文本**也会被打印成 `PROJECT EXECUTION …` 行，若按用例发（`after`
  钩子）就会每项一条 ⇒ 双核收窗被提前触发，见 §4.2 第 25 条 / `KNOWN_ISSUES` #178
- **完成标记的可达性前提：`test_main()` 必须返回（G-PERF-EXEC-MARKER-UNREACHABLE-BY-DESIGN）**：
  `PROJECT EXECUTION …` 由 ztest 强 `main()` 在 `test_main()` **返回之后**调 `end_report()` 打印；
  而 `CLAUDE.md` §4.1 要求 `test_main` **不得返回**（dispatcher `k_thread_join(K_FOREVER)` /
  `k_sleep(K_FOREVER)`）⇒ 这类核**结构上永远打不出收尾标记**（i3c target 是既有实例；perf_test cpu2
 实测：`TESTSUITE perf_peer succeeded` 之后无任何行、串口 374 B 止）。**判据** = 先看该核
  `test_main` 是否返回（源码有没有 join / 无限等待），**别按采集/串口链路排查，也别判"对端没跑"**。
  采集器记 `TRUNCATED_AFTER_ALL_ITEMS`（全项已有确定结果 ⇒ 判 PASS 并标注，见上文判定标准该条）；但
  「双核各自 `PROJECT EXECUTION SUCCESSFUL`」的验收口径对该核**不可满足** ⇒ 先把该核登记为例外
  （同上文判定标准里的 i3c 例外），不得据此判 FAIL。归因侧 `qsh-test-compare` §2。
- **FATAL 不一定是崩溃：cpu2 emmc 套件 `mtval==0x4002200c` 的可恢复 Load fault 是预期路径（G-ITEST-EMMC-CPU2-SRST-FATAL-EXPECTED）**：
  `itest run all` 的 cpu2 日志里 `emmc_app_cpu_guard` / `emmc_block_data` / `zz_emmc_block_edge` 的用例
  会先打完整异常转储（`mcause: 5, Load access fault` + `mtval: 4002200c` + `mepc` + `call trace`），
  再接 `ZEPHYR FATAL ERROR 0: CPU exception on CPU 0` + `Current thread: … (<该用例名>)` + `not Halting system`
  —— 来源 = 用例在 cpu2 上读 `SYSC_SEC_CPU->APP_CPU_SRST`(0x4002200c) 越权。**三条同时成立即判「预期可恢复」，
  不是 panic、不是复位**：① `mtval == 0x4002200c`（其他值如 `0x40022014` / `0x40022010` 不适用本判据）；
  ② 紧跟 `not Halting system`；③ FATAL 之后仍是同名 `PASS - <name>`、`TESTSUITE <s> succeeded`、整轮无复位
  （实测 final4：11 条，三套件 2/2、7/7、3/3 全 PASS、cpu2 正常收尾；final3：8 条同形貌）。
  ⇒ 见 FATAL 先核 `mtval` 与 `not Halting system`，别按 panic / 复位 / 串口链路排查。**两条边界**：
  ① 离线 `judge.py` 的「窗口内出现 fatal ⇒ 该项 FAIL」是**另一口径**（批量判定严格化），与 on-board 的 PASS
  不矛盾，**不得互相顶替**；② 该读在 cpu2 上**取不到真实寄存器值**（守卫判定走 else 分支仍 PASS）
  ⇒ 只用它判"不是崩溃"，别据此断言该守卫逻辑已覆盖。归因侧 `qsh-test-compare` §2。

> **★ 累积陷阱清单（约 35 条实测 G-*，→）在 `ref-run-traps.md`。**
> **凡涉及以下任一词，先 Read 该文件**：负向证据真空成立 · 测量口径/量程 · 日志节拍 ·
> watchdog abort · 系统复位清零统计 · 累计值 vs 增量 · `busy: another run` · perf 算法路由 ·
> 同一日志出现两次 · 单出口行被切开 · `PERF` 行锚点 · `mbox fifo full` · suite 顺序污染 ·
> `mode_thread` 排队 · sha256 超时 · 首轮遗留 token · XIP 多轮套件 · 合并集 34/35 ·
> `LOG_MODE_MINIMAL` · `SUMMARY:` 恒缺 · `itest run` 零输出 · `FAIL -` 名单归属 ·
> `itest peer` 无逐项 token · 24 行环丢帧 · `itest hwreset`/破坏性 WDT 排序（PHASE 1 挂 shell）·
> `STALE:`/`PHASE 2` 残留 · `iopmp_probe` 的预期 FATAL / 组行 `INCOMPLETE 1/2`（双核组时代，现单核组 PASS 1/1）/ 无 `iopmp:` 启动日志 ·
> **remote-only 组无 `done ->`（等满超时）** ·
> **i3c 一侧失败后整组 0/35（三种形貌：`CMD_* failed: -5` / 就绪 IBI 长度不匹配 / 之前从未触发）** ·
> **静默 >10 min 且末行停 `CTRL_STEP: IBI ok`（电平中断重派焊死整核）** ·
> `wdrlen` 卡死从"偶发"升级为"必现" · **i3c target 多 burst 读续填（`ERRWARN`/`FLUSHTB`）与
> 续填计数口径（`read_proc_cnt` 恒 0）** · **`itest run manual` 的本地 SKIP 与 `itest summary` 库存重复**。
> 上文的**格式与判定标准**不依赖该文件，核心口径仍在本节前半部分。

## 6. 常见问题速查

> 完整「现象 / 原因 / 处理」表在 `ref-run-faq.md`。**出现下列任一现象先 Read 该文件**：
> flash OK 但 0 行 / banner 全 `?` · 全 MISSING · 测试顺序错乱 · ~6.5s 停摆 ·
> 重烧后首次 `itest run` 零输出 · 构建缓存旧地址 · `DT_CHOSEN_zephyr_flash` undeclared ·
> DT 报 `undefined node label 'sram_ro'` · 手搓构建报 kconfig `File not found` ·
> `failed recompaction` · 报错落在没改的文件 · **共享模块 `#if defined( )` 空标识符
> （`operator "defined" requires an identifier`）** · 非 810 工程构建失败 · `-include` 垫片失效 ·
> 单侧库 `undefined reference` · `is not a valid zephyr module` · load 极慢 · 二次 load 挂死 ·
> 共享引脚组二次运行失败 / 首例总线超时 · **itest 锁存后 shell 静默 / 只剩 `still latched`** ·
> **命令无回显 / 未进 shell（`itest summary` 判 MISSING 但 raw 无命令 echo）** ·
> dispatch 套件 FAIL 无判词 / 判词串到后项 ·
> **`itest run <套件名>` 被拒 `NOT AVAILABLE`** · **summary 成片 `INCOMPLETE`（逐项却全 PASS）** ·
> **TRNG 静默阻塞（无 FATAL，240 s 后锁存）** ·
> **采集切片只有回显/组横幅、但新探针能读到** · **2os 烧录后两段 bootrom / cpu2 串口 0 字节** ·
> **cpu2 链接 `region 'ROM' overflowed` + `R_RISCV_GPREL_I truncated`** ·
> **2os 下 DMA 传输恒 `-116`（对侧核把同一 dmac 设了 `okay`，ISR 读走完成位）** ·
> **`itest list` 少一整组（期望的组不存在，`peer inventory` 计数正常）** ·
> **长用例每 ~32 s 周期性复位（串口反复 bootrom 头、测试列表从头，`SEC_IWDG Open, time : 32`）** ·
> **`CMakeCache.txt` 的 `ZEPHYR_BASE` 指向旧树（改主树后性能/行为与改动前相同、零告警）** ·
> **DW DMA 换通道后"写/擦过、读恒 `-116`"（`CONFIG_DMA_DW_2_20A=y`，第三格被忽略）**。
> （连接 / 烧录类现象见 `qsh-debug` §7 与 `qsh-debug/ref-debug-faq.md`。）
## 7. 坑沉淀要求

跑测试遇到的新问题，往 `.claude/gotchas/INBOX.md` 追加一条（现象/根因/处理）；
沉淀到 §6 + 工程已知坑；keeper 延后处理（见 core `skill-orchestrator`「坑沉淀入队」）。

## 8. XIP 固件固化与启动测试（flash 烧录）

详细流程（烧录命令/双核一次会话/CKLink 互斥/地址约定/结果判定）见
[ref-xip-flash.md](ref-xip-flash.md)。要点：XIP 标准组合 = cpu1 XIP + cpu2 RAM；
烧 flash 时 DebugServer 必须退出；默认测试 = 全 RAM 不烧 flash。

**⚠ ★ 烧录前按核核对产物名（G-ITEST-CPU2-WRONG-ARTIFACT-BRAM-XIP）**：
2os 固定 **cpu1 = `zephyr_flash_bram_xip_*.bin`@0x08000000、cpu2 = 非 bram 的
`zephyr_flash_*.bin`@0x08100000**（`apps/itest/TEST-GUIDE.md` §3 权威），不能按"同目录"取。
cpu2 误用 `*_bram_xip_*` ⇒ 装载 stub `exe_addr=0x10124000` 落在 cpu1 XIP SRAM
（`0x10100000–0x10140000`）内、覆盖 cpu1 RAM（两段 bootrom + `boot_cpu2: address:` 截断 +
cpu2 串口 0 字节）。判据 = stub 区间相交；同族 #162/#164；细节 `ref-xip-flash.md`。

**⚠ 2os 固化后 cpu2 串口全静默**：**本板 bootrom 只引导 cpu1**，cpu2 镜像需
**先 staging 进 RAM**（GDB `restore` 或 cpu1 的 boot 搬运代码）——把 cpu2 烧进 flash `0x08100000`
**不等于**会自动起（`boot_cpu2()` 在 `# CONFIG_CPU2_IMAGE_HEADER is not set` 时只 dereset、
不搬运）。判别：GDB 读 `0x10000000` 是否为本 case 构建的 cpu2 镜像（ELF magic + `e_entry`）；
`app_iwdg_cpu2_test case_reset` 的 flash 流即此坑（KNOWN_ISSUES #102 / SPEC_REFERENCE §6.7.3）。

**⚠ 双 XIP（两核都 flash 就地执行）不能用 cpu2 的 `*_bram_xip_*.bin`（G-I3C-DUALXIP-BRAM-STUB-SRAM-CLASH）**：
带 image header 的产物其装载 stub `exe_addr = 0x10124000` **落在 cpu1 XIP 的 SRAM 区**
（`0x10100000–0x10140000`）内，`boot_cpu2()` 拷贝时**覆盖 cpu1 自己的 RAM** ⇒ 形貌是
`RAW CTRL (0 lines)` + TGT 只有 bootrom 前缀 + cpu1 `$pc` 在 `_Fault`。正解 = cpu2 烧**裸 `zephyr.bin`
到 `0x08100000` 就地 XIP** + cpu1 关 `CONFIG_CPU2_IMAGE_HEADER`、`CPU2_BOOT_ADDR=0x8100000`
（改后 cpu1 打 `boot_cpu2: address: 0x8100000`）。判据/区间相交检查与同频点挂死形貌见
[ref-xip-flash.md](ref-xip-flash.md) §双 XIP · `KNOWN_ISSUES` **#162** / **#164**。

**⚠ `--dump-out` 读回后板子不运行（G-FLASH-DUMP-LEAVES-HALTED）**：
读回会话固定 `ConnectType=1`（硬复位）+ `ResetAndRun=false` ⇒ 读回时板子被硬复位、**复位后不回跑**；
随后串口 shell 探针静默**不是**固件挂死/串口坏（run8 实测：19:55 读回 → 探针超时 →
GDB `reset`+`continue` → `uart:~$` 立即恢复）。判据：最近做过 `--dump-out` 且串口静默 ⇒
**先做这一步**（廉价可逆，恢复不了再按 §6 查固件/串口）；恢复 = GDB `reset`+`continue`，
或重烧带 `--reset-and-run`。预防：读回排在 shell 会话之前或收尾时做（KNOWN_ISSUES #130）。

## 9. 波形式抓取任务（示波器 / 逻辑分析仪）

用户守外部仪器抓一轮总线波形、agent 用 `test.sh -r` **单轮点火**的任务。两个要点：**时间常量**与**点火协议**。

**实测时间常量**（6 轮全一致：CTRL `PROJECT EXECUTION SUCCESSFUL` + 双核各 35/35 PASS；
`i3c_dualcore_test/tests/case_pure_i3c_12m5`）：
- **IGNITE（启动 `test.sh -r`）→ 总线活动 ≈ 9.7~11.4 s（均值 ~10.3 s）** = target ELF `load` ~3.2 s
  + controller `restore` ~3.0 s + 会话切换 ~1.5 s ⇒ **装载很快**（41 KB/s 链路瓶颈，见 §3）。
- **一轮突发 ≈ 4.8 s**（总线首行 → 末行）。
- ⚠ **两个错误预期被实测推翻**："一轮 ≈ 几十秒"、"装载可能要几分钟"。**排窗口按 t0+10 s 起、
  持续 ~5 s 预估**，别按几十秒/几分钟预留。
- 该常量随工程各异（本工程含两个 `load`/`restore` 步），**别当全库普适值**；新工程现测现用。

**点火协议（解决"仪器触发点不可预知"）**：**点火前先发一条 IGNITE 墙钟标记**，仪器/事后据此对齐
时间轴 —— 否则无法从波形反推"哪一段属于本轮"。

**别把 `dbg_run.py --raw` 的 `+X.XXX` 当波形时间轴**：它是串口 chunk 到达时刻（同一 chunk 多行同值），
只保证行序；对齐一律用上面的 IGNITE 墙钟标记（§3 第 12 条）。

**轮间必做 ops（否则下一轮静默无效）**：`test.sh -r` 的会话B gdb 带 `continue` 且 `RUN_TIMEOUT=0`
⇒ **进程永不退出**（§4.2 / §6 `run::timeout` 行）⇒ 每轮之间**必须**：
1. 杀 gdb：`taskkill //F //IM riscv64-unknown-elf-gdb.exe`；**禁** `//IM python.exe`（连坐，§4.1 / KNOWN_ISSUES #62）。
2. **重启 DebugServer**：否则 1025 单客户端残留 ⇒ 下一轮 `load` **静默无效**（串口 0 行 / banner 全 `?`），
   极易误判"固件挂死"（机制与处置见 `qsh-debug` §2.3）。

**★ 波形类固件的交付纪律（G-WAVEGEN-PRIORITY-INVERT）**：agent **没有示波器**，
物理实现的完整度与经济性**不得由 agent 自行加码**。三条：
- **优先级倒过来 = 先出"最小可用波形"，再说优化**：一笔读 + 一笔写、空白名单、filter on 即够交付；
  标记 GPIO / 多相位 / 配套接线长文等**降为可选**（顺带实现便宜才留，且**明说可选**）。交付压成**一页**
  （引脚名 + 烧录命令 + 一句话），别给长篇设计说明。
- **禁止"波形已就绪"这类超能力声明**：agent 验证不了波形存在性 ⇒ 不得写"波形已捕获/已就绪"，
  只如实报"**已烧录并运行，波形存在性未自验，由用户判读**"。
- **唯一自验底线 = 固件确实在跑**（串口见**事务循环计数**即算交付）—— 其余交给用户用仪器判读。
  物理实现的完整度（标记极性/相位/接线）不自行加码。

## → 下一步（闭环链）

| 完成状态 | 下一个 skill | 触发条件 |
|---------|------------|---------|
| 采集完成 | ★ qsh-test-compare | 自动转，结果分析 |
| 连接/烧录失败 | qsh-debug（环境修复） | 环境问题 |
| 发现环境坑 | KNOWN_ISSUES.md | 反复踩的坑 |

## 链路
> **输出**→ `qsh-test-compare` · **前置**← runner(STRATEGY_TEST) · **相关**→ skill-orchestrator
