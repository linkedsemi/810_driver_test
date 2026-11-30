# 810_driver_test 已知坑清单（完整版）

> 本文档记录所有实测沉淀的问题，含一次性/已修复的条目。
> `CLAUDE.md` §5「常见现象速查」只保留最高频几条（精简版），完整清单在本文档。
> 新坑先加这里，高频的再精简进 CLAUDE.md。
>
> ⚠️ **证据口径（2026-11-04）**：`reports/` 是**可删除的临时归档**，不作为本文证据。
> 本文条目只保留**结论与判据**；需要版本时写 `810_driver_test@<12 位 sha>`（工作区有未提交
> 修改时加 `+dirty`）。命令示例统一用 `reports/<会话>` 占位；历史条目里的具体报告路径已清理，
> **不要重建或推测已清理报告的内容**。本轮清理基线：`810_driver_test@a076f0b6c891+dirty`。
> 规范见 `SPEC_REFERENCE` §6.4.7.1「**问题记录的证据口径**」。

---

## 连接与 DebugServer

**1. gdb 被杀后 DebugServer 连接残留**（高频）
`continue` 超时被杀后 DebugServer 仍认为连接中；下次 `target remote` 能连上但 `reset`/`load` 可能无效 → 固件不跑，串口 0 行或只有 `\x00`。
处理：`gdb -ex "target remote ..." -ex "detach" -ex "quit"` 做干净连接；不行重启 DebugServer。

**2. DebugServer 起不来：CKLINK may be used by other program**
FlashProgrammer 占用 CKLink。互斥是双向的：烧 flash 时 DebugServer 也必须退出。
处理：`tasklist | grep -i -E "cskyflash|debugserver"` 找占用进程 → taskkill。
迭代补充（2026-09-05）：DebugServerConsole.exe 卡死占用 port 1025，Python subprocess `taskkill /F /PID` 无法杀死（MSYS 单斜杠不转换经典坑），新 DebugServer 启动报同样错误。最终在 bash 层面直接执行 `taskkill //F //PID` 成功（双斜杠在 MSYS bash 中被正确转换为单斜杠）。
杀进程顺序：先杀残留 gdb → 再杀 DebugServerConsole（按 PID） → 确认 port 1025 释放（`netstat -ano | grep :1025`） → 再重启。
极端情况：`taskkill //F` 仍杀不掉 → 拔插 CKLink USB 物理释放。

**3. 不要用 netstat 判离线**（用户纠正）
1025 由 PC 进程 DebugServer 提供（非固件内置），判断在线 = GDB 连一次看 "Remote debugging"。

**17. DebugServer 连接残留的脚本化自愈**
detach 不能真正释放连接；唯一可靠 = 重启 DebugServer 进程。四步：① netstat 杀 gdb ② taskkill /F /IM DebugServerConsole ③ netstat 精确杀 1025 LISTENING ④ Popen 重启 + 轮询 `DebuggerServer$` 判就绪。
Python subprocess 里 taskkill 用单斜杠 `/F /PID`（#16）；若杀不掉，fallback = bash 层 `taskkill //F //PID`（见 #2）。

**20. DebugServer 重启后"不稳定期"**
新实例立即连跑 → 间歇性 load_fail/断连/WDR 异常。实例稳定 ~5s 后正常。
处理：run_test.py 自动重试 1 次（含 5s 稳定期）。

**33. ConnectType=0 在 DebugServer 会话后卡死**（2026-09-02）
flash_program.py 用 `ConnectType=0` 会卡死 80s。已改为 `ConnectType: 1`（硬复位）。
仍卡死 → 检查 Device Manager 是否有多个 CKLink（含 Unknown），禁用异常设备。

**34. 回归结束后 DebugServer 残留**（2026-09-02）
run_all.py 加 `cleanup_cklink()`（try/finally），任何退出路径都释放 CKLink。

**36. GDB -batch 不打印 "Remote debugging"**（2026-09-02）
探测脚本改判 `returncode==0 and ("detached" in output)`，或直接判退出码 0。

---

## 烧录与 I-cache

**4. 两遍烧录法**
单遍烧录 + continue 因 I-cache 残留跑旧镜像（"慢一拍"）。同一镜像烧两遍，第二遍抓取。
单核工程已改单遍烧录（reset 冲刷 I-cache，#24）。

**23. GDB 写包提速 41x**
load 前发 `set remote memory-write-packet-size 16384` + `set remotewritesize 16384`。
192KB 镜像 ~190s → ~5s。已固化进单核 dbg_run.py/run_test.py。
> **★ 实测口径更正（2026-09-21，N-3）**：请求 `memory-write-packet-size` 16384 / 2457 / 1024 →
> gdb **协商** `2493 / 1820 / 875 bytes/write`，**但加载总吞吐恒 41 KB/s、墙钟恒 3~4s（与包长无关）**
> ⇒ **41 KB/s 才是链路瓶颈**，包长在实测区间内不改变加载耗时。**判据看 gdb 的
> `Transfer rate: N KB/sec`**（真实吞吐），**不得从 `N bytes/write`（协商包长）反推提速倍数**。
> 双核 `load_and_run` 原注释"不设时慢约 6.7 倍 / 单核 41x 提速"**已按实测撤回**
> （工作区已无 `GDB_WRITE_PKT`）；单核路径两行 `set` 仍在。见 `qsh-debug` §3.1。

**24. 单会话内二次 load 静默挂死**
第一次 load 后 interrupt 再发 load → gdb 无输出。改单遍烧录；免烧用 `--no-load`。

**25. 一次性 -ex 链 continue 竞态**
-ex 链的 continue 在 load 刚完成瞬间发出 → 静默丢弃。改交互式：等 "Transfer rate" 再 continue。
例外：trng/rtc 保留 -ex 链（已裁定存量）。

**13. XIP 烧录会话日志**
CLI 烧录追加写 `flash-programer.log`，排障看尾部关键字。

**14. 双核固化必须一次会话**
全片擦会擦掉另一核。用 `--bin a@addr1 --bin b@addr2` 一次烧。

---

## 固件与构建

**7. ISR 内禁 LOG**
LOG_ERR 走 shell 后端阻塞 10ms+/条 → 中断饿死。ISR 只记账。

**8. test_main() 不得返回**
返回即 LOG_PANIC → 同步日志死窗。用 `k_thread_join(K_FOREVER)`。

**9. 改 overlay 删 build 全量重建**
`-p auto` 不检测 Kconfig 缓存。

**55. `-p always` 后台重建 + gdb load 竞态：gdb 加载了旧二进制**（2026-09-15）
脚本用 `west build -p always ... &`（后台）立即起 gdb `load`，但构建尚未完成 →
gdb load 的是 build 目录里的旧 .bin → 固件行为与源码不一致，极难定位。
`-p always` 会先清 build 目录再重建，清完瞬间 .bin 不存在或残留旧版 → gdb load
可能拿到旧文件或报 file not found。
处理：**构建必须同步完成**（不加 `&`），或显式 `wait`/轮询构建进程退出后再起 gdb。
已知安全模式：`west build ... && python dbg_run.py ...`（串行，构建完才跑脚本）。

**26. CONFIG_ZTEST_VERBOSE_OUTPUT 门控**（迁移必查）
=n 则 START/PASS/FAIL 行被抑制 → 全 MISSING 假失败。prj.conf 必须 =y。

**35. CONFIG_NEWLIB_LIBC=y 与 Zephyr POSIX types 冲突**（2026-09-02）
`pthread_cond_t` 类型重定义。全工程统一 =n。

**6. 调试探针必须清理**
`log_dbg_*`/`to_dbg_*`/probe/while(1) 陷阱一律删。功能修复（MPIL workaround/PMP_W）保留。

**38. 新工程脚本漏"按住 cpu2"——cpu2 自启劫持串口**（2026-09-07，模板缺陷）
6 个新工程的 dbg_run.py/run_test.py 全部没有 `set {int}0x4002200c = 2`
（APP_CPU_SRST 保持 cpu2 复位），老 4 个单核工程全都有此步骤。
后果：cpu2 从 flash 自启跑旧固件，可能经 vuart 代理劫持 uart1 输出，
导致单核工程串口 0 行（看似"无输出"实际是 cpu2 抢了串口）。
根因：qsh-test-gen 模板生成脚本时未注入 cpu2 hold 步骤。
修复：dbg_run.py / run_test.py 的 gdb 命令序列在 `reset` 前加
`set {int}0x4002200c = 2`（APP_CPU_SRST 寄存器，bit1=cpu2 srst）。
★ 该写入的**副作用**：`is_app_cpu_running()`（= `APP_CPU_SRST > 0`）会返回 true，使带双核运行态
守卫的驱动 API 全部 `-EBUSY`（eMMC/sdhci 即此）——见 #75。
⚠️ **2026-09-18 更正**：写 2 后实测**回读 = `0x0`**（GDB + 固件自读一致，见 #75 更正批注），
该副作用**未复现**；emmc 用例 SKIP=0、API 正常。本条 cpu2 hold 步骤本身仍是模板必需项
（防 cpu2 自启劫持 uart1），仅"副作用"论断待裁定。
已固化为 qsh-test-gen 模板约束（见 qsh-test-gen §4）。

**39. chosen 节点丢失导致串口无输出**（2026-09-07，模板缺陷）
新工程 overlay 未显式声明 `chosen { zephyr,console = &uart1; };`，
DT_CHOSEN(zephyr_console) 编译时为 NULL → uart_console_init 跳过 → printk 无输出。
根因：qsh-test-gen 模板 overlay 不含 chosen 块。
修复：所有单核工程 overlay 必须显式声明 chosen 节点。
已固化为 qsh-test-gen 模板约束（见 qsh-test-gen §4）。

**40. k_malloc 依赖堆导致崩溃——表现为串口 0 行极具迷惑性**（2026-09-07，模板缺陷）
adc_temper 测试代码 `k_malloc(80)` 返回 NULL → `memset(NULL, ...)` →
store fault → 系统挂死 → log 线程拿不到调度 → 串口 0 行。
迷惑性：表现为"串口无输出"，诊断时一直追 console/log 配置，
实际根因是堆内存不足的崩溃。
根因：测试代码用堆内存而非静态数组；prj.conf 缺 `CONFIG_HEAP_MEM_POOL_SIZE`。
修复：测试代码禁用 k_malloc，改用静态数组；qsh-test-gen 模板约束测试代码
不得依赖堆分配。排查串口无输出时应**先查崩溃（fault/hardfault 日志）再查配置**。
已固化为 qsh-test-gen 模板约束（见 qsh-test-gen §4）。

**56. ZTEST_SUITE 回调落错槽 → 用例间共享句柄 NULL → 空指针崩溃挂死**（2026-09-16，模板缺陷）
`ZTEST_SUITE(name, predicate, setup, before, after, teardown)` 中
**`setup`/`teardown` 是套件级（整个 suite 各跑一次）、`before`/`after` 是用例级（每例前后都跑）**。
flash_test 写成 `(..., setup, NULL, teardown, NULL)`——setup 正确落套件级只开一次 flash_area，
teardown 却落进 `after` → 第一个用例后即把 `fa` 置 NULL → 第二个用例 `flash_area_erase(NULL,...)`
读地址 0x8 → load access fault → SoC 异常入口 `while(1)` → 串口从此静默（症状极像配置/烧录问题）。
修法：teardown 挪进 `teardown` 槽——**不能挪进 `before`/`after`**（形参类型不同，`void(*)(void*)`
vs `void*(*)(void)`；当初"看着能编译过"正因错槽类型不同也不报错）。
已固化为 qsh-test-gen 模板约束（§1.4 第 8 条）+ qsh-test-validate 检查项 §1.9e；现场重建过程（CSR
判读 + 断点打印入参定位 NULL 来源）见 `.claude/skills/debug-knowledge/knowledge/riscv/trap-hang-csr-scene.md`。

**58. 单核工程 prj.conf 缺 libc 三件套 → 共享层用到 mktime 等函数即构建失败**（2026-09-16，模板缺陷）
单核工程 prj.conf 必须**显式**含 libc 三件套：`CONFIG_PICOLIBC=y` + `CONFIG_NEWLIB_LIBC=n`
+ `CONFIG_MINIMAL_LIBC=n`。缺 `PICOLIBC=y` 时落到 Zephyr **minimal libc**，它不含 `mktime`/
`localtime` 等 POSIX 函数——驱动/共享层（如 HAL `platform.c` 的 `rtc_timer_set_time()`）一旦新增
此类调用，**构建直接失败**（`implicit declaration of function 'mktime'`）。
迷惑点：报错落在**共享树**（`modules/hal/...`），不在工程里，极易误判成共享树被改坏。
判据：同一份共享源码在**别的工程**构建通过 → 是工程配置差异，不是共享树问题，**不要盲目改共享
HAL**；`-DCONFIG_PICOLIBC=y` 命令行覆盖可非侵入验证假设。`NEWLIB_LIBC=y` 的冲突见 #35。
防再犯：qsh-test-validate §1.3 已加"单核工程 prj.conf 必须显式含三件套"检查项。

**68. mbedtls 堆统计 API 全被 `MBEDTLS_MEMORY_DEBUG` 门控**（2026-09-17）
`mbedtls_memory_buffer_alloc_cur_get()` / `max_get()` / `status()` / `count_get()` 及其计数字段
（`total_used`/`maximum_used`/`header_count`）**全部在 `MBEDTLS_MEMORY_DEBUG` 下**
（`memory_buffer_alloc.c` 与 `memory_buffer_alloc.h:73-114` 同一 `#if`）⇒ 写 mbedtls 堆相关用例前
必须 `CONFIG_MBEDTLS_MEMORY_DEBUG=y`（`zephyr/modules/mbedtls/configs/config-tls-generic.h:363-365`
把它映射到该宏）；否则编译报 `implicit declaration`。
- 迷惑点：`CONFIG_MBEDTLS_ENABLE_HEAP=y` **只建堆**（`zephyr_init.c` 的 `init_heap()`），**不含任何
  用量可读接口**；不开 `MEMORY_DEBUG` 时唯一可用的是 `mbedtls_memory_buffer_alloc_verify()`
  （头链完整性，**不是占用**）——容易误以为 `verify()==0` 就是"没泄漏"。
- 该宏只加计数、不改分配行为（`MBEDTLS_SELF_TEST` 未开时 `check_all_free()` 也不会激活），属安全开关。

**69. 用 `ZT_INFO` 前确认该 `.c` 已 include `ztest_glue.h`；`rtc_ls_test` 是唯一未迁移工程**（2026-09-17）
- `ZT_INFO` 来自 `common/ztest_glue.h`，而 glue 是**按需 include** 的（`common_sources.cmake` 只保证
  编译进去，不保证每个 `.c` 都 include）⇒ 新写 `ZT_INFO` 的 `.c` 必须先补 `#include "ztest_glue.h"`，
  否则 `implicit declaration of ZT_INFO` 编译失败（实测漏在 adc_temper_test / iopmp_test）。
  判据：文件里能 grep 到 `zt_init`/`zt_run_all`/`ztest_glue.h` 才是 glue 工程。
- **`rtc_ls_test` 是唯一未迁移到 ztest 原生 glue 的工程**（自带 `tr_record` + 自定义 token +
  自写 `rtc_test_run()`）⇒ 它的新用例必须沿用它那套 `rtc_begin/rtc_finish` + `enum rtc_test_id`
  + `rtc_test_names[]` 三处同步，**不能用 `ZT_INFO`**。

**71. 以太网 PHY 复位 `do{read}while` 无超时自旋 → PHY 不应答时 POST_KERNEL 永久挂死（串口 0 行新根因）**（2026-09-17）
`zephyr/drivers/ethernet/phy/phy_realtek_rtl8211f.c:166-174`（`phy_rt_rtl8211f_reset()` 尾段）是
`do { phy_rt_rtl8211f_read(dev, MII_PHYID1R, &reg_val); } while (reg_val != REALTEK_OUI_MSB);`
（`REALTEK_OUI_MSB = 0x1CU`，见同文件 L29）—— **无超时自旋**：read 本身不报错、只是返回值
始终不是 `0x1C`（复位失败 / MDIO 不通 / 器件异常）时，在 **POST_KERNEL** 阶段**永久挂死**，
固件不启动、**串口 0 行**。
- **与 #38/#39/#40/#56/#57 同症状但根因完全不同**：那组是"固件没跑 / 崩溃 / 配置"，
  带 eth1 的工程走它们会**白查一轮**。
- 判据：**带 eth1 的工程** load 后串口 0 行 → **优先怀疑 PHY 复位自旋挂死**：gdb attach
  读 PC，栈落在 `phy_rt_rtl8211f_reset` 的自旋循环内即确认。
- 驱动侧修法（属改上游，需裁定）：给该自旋加超时（`k_timepoint` 超时后返回 `-ETIMEDOUT`）。
- 领域招式（跨工程复用）见 `debug-knowledge` zephyr 域 `knowledge/zephyr/init-unbounded-spin-hang.md`；
  同族 P0（丢弃 PHY 复位返回值致误归因）见 #73。

**72. 以太网 / MDIO 工程 prj.conf 必须显式带 `CONFIG_NET_TCP=y` + `CONFIG_SHELL=y`（驱动侧配置耦合）**（2026-09-17）
`eth_dwmac.c` 把工程配置耦合进驱动，与具体工程无关（**任何带 eth1 的工程都会踩**）：
- `eth_dwmac.c:73-75`：RX refill 线程优先级取 `CONFIG_NET_TCP_WORKER_PRIO-1` ⇒ `NET_TCP=n` 时
  该符号未定义 → 编译报 `'CONFIG_NET_TCP_WORKER_PRIO' undeclared`。
- `eth_dwmac.c:832` 文件末尾**无条件** `SHELL_CMD_ARG_REGISTER`（无 `#if` 守卫）：该宏在
  `SHELL=n` 下**不是空宏**（把 entry 塞进 `shell_root_cmds` 段、handler 被强引用），handler 调
  `shell_error()→shell_fprintf_error()`，该符号只在 `SHELL=y` 时编入 ⇒ 链接报
  `undefined reference to 'shell_fprintf_error'`。
修法：prj.conf 显式带 `CONFIG_NET_TCP=y` + `CONFIG_SHELL=y` + `CONFIG_SHELL_BACKEND_SERIAL=n`
+ `CONFIG_SHELL_BACKEND_DUMMY=y`（开 SHELL 拿符号、关串口 backend 只留 dummy：不产生提示符、
不占 uart1 RX，ztest 串口流不受污染）—— 这是 qsh-test-gen §1.4 第 6 条"810 惯例 `CONFIG_SHELL=n`"
的**唯一例外**。另 `mdio1` 的 init 挂在 `CONFIG_NETWORKING_AUTO_INIT` 下 ⇒ 网络栈必须打开，
否则 MDIO 事务必然超时。已固化为 qsh-test-gen §1.7 + qsh-test-validate §1.3 + ref-gen-errors 速查；
参考实现 `projects/eth_test/cpu1_eth_test/prj.conf`（含逐条注释）。

**73. `mdio_dwmac.c` 丢弃 PHY 复位返回值 → PHY 失效被误归因为 "PHY ID 不符"（P0，未修）**（2026-09-17）
`mdio_dwmac.c:274-276` 的 `mdio_dwmac_ethphy_reset(dev);` **返回值被丢弃**（qsh-driver-review
§1.5「硬件控制类返回值丢弃 → P0」）。后果：PHY 复位失败被静默忽略 → MDIO 读回垃圾值 → 测试报成
**"PHY ID 不符"** 这种**误导性归因**，而不是 "复位失败"。
- 调试判据：eth/MDIO 用例报 PHY ID / BCR 不符时，**先确认复位是否真的成功**（单独驱动复位
  GPIO / 读复位前后寄存器复现），再怀疑 PHY 型号或 MDIO 时序。
- 状态：**未修**（`zephyr/` 下上游文件禁改）；是否上报上游 / 测试侧加防护待裁定（OPEN_ITEMS O-16）。

**119. 非 810 工程（采样工程 `samples/mbedtls_throughput`）在当前工作树不可构建 —— 两处互相独立的既有破损，`-p auto` 必现**（2026-09-29 / 2026-10-09 两度实测）
现象：`west build -p auto -b lsqsh_evb@1os/lsqsh/cpu1 linkedsemi_zephyr_project/samples/mbedtls_throughput`
失败，且两处原因**都与本次改动无关**（`-p auto` 触发 pristine ⇒ 必现；非 pristine 增量可能因缓存 `.obj` "假通过"）：
- ① **源树自身悬挂引用（未提交改动孤儿）**：`src/main.c`（未提交的改动）调
  `ls_otbn_rng_timing_{reset,cycles,isrs,words}()`，该组符号**全树无实现**（`HEAD:main.c` 不含）⇒
  调用方成孤儿。属 **#108** 家族（未提交的工作区改动被静默冲掉、调用方成孤儿）。
- ② **共享树在别处配置下的既有限制**：`modules/hal/linkedsemi/soc/rv32/qsh/platform.c:350` 的
  `rtc_timer_set_time()` 调 `mktime()`，而该工程 `CONFIG_MINIMAL_LIBC` 的 `time.h` **不给原型**
  ⇒ GCC 14.1.1 把隐式声明判 **error**（与 **#58** 同源同报错，只是本工程配置不在 810 手上、
  "libc 三件套"修法不适用）。
- **诊断迷惑点**：报错落在**共享树**（`modules/hal/...`），不在你改的模块里 ⇒ **别按"自己改坏了
  共享树"排查**（#58 / #115）。
- **绕法（不改任何他人文件，两度实测有效）**：`west build ... -- -DEXTRA_CFLAGS="-Wno-error=implicit-function-declaration"`
  （把 `mktime` 隐式声明降级；`rtc_timer_set_time` 无调用者 ⇒ `--gc-sections` 丢弃、链接无未定义）。
  09-29 曾用垫片绕法（`-include <tmp>/rng_timing_shim.h`：给孤儿符号 no-op `static inline` 存根 +
  `mktime` 原型），实测垫片对 `aes_alt.c` 编译产物逐位无影响。**修根**：删 `src/main.c` 孤儿调用 +
  `platform.c` 补 `mktime` 原型。
- **★ 2026-10-14 复测更正：09-29 的 `-include` 垫片绕法**已失效且有害**，勿再复用** —— 样例 10-12 重写后
  `main.c` 不再调 `ls_otbn_rng_timing_*`、`mktime` 也不再是构建错误（净构建 **1296/1296 通过**、**不需要垫片**）；
  而垫片本身在样例改用 **PICOLIBC** 后**直接破坏构建**：强制 `-include <stdint.h>` 使 picolibc `sys/features.h`
  在 `fnmatch.c` 的 `#define _GNU_SOURCE` **之前**被处理 ⇒ `__GNU_VISIBLE` 未置 ⇒ `FNM_LEADING_DIR` /
  `FNM_CASEFOLD undeclared`。**通用纪律**：凡"上轮有效的外部 `-include` 垫片"复用前先**净构建一次**核实仍需否；
  `-include` 任何系统头会污染后续 TU 的 feature-macro 处理顺序（**强制包含 ≠ 无害**）。落点 `qsh-test-run` §6。
- 关联：**#58**（mktime / MINIMAL_LIBC）· **#108 / #115**（未提交改动 / 游离损坏）· `qsh-test-run` §6。

**136. 合并 set 不 source 项目 Kconfig ⇒ 项目符号整棵缺席，判据/门限被静默编译掉**（2026-10-27 登记；同日修复 + 上板验证）
- **成因**：`integrated/sets/<set>/cpu*/` 没有 `Kconfig`，而 `CMakeCache.txt` 的
  `APPLICATION_CONFIG_DIR` 就是该 set 目录 ⇒ Zephyr 只 source `<APPLICATION_CONFIG_DIR>/Kconfig`
  （`zephyr/cmake/modules/kconfig.cmake:65-76`，显式 `KCONFIG_ROOT` 优先）⇒ **应用整棵符号树缺席** ⇒
  源码 `#if CONFIG_<APP_SYM>` 取 **0**（`-Wundef` 未必开，不报警）。
- **为什么查不出来**：`rc=0`、零 error、零 warning —— kconfiglib 只在**有赋值落到未定义符号**时才告警
  （`kconfiglib.py:1371-1376`），"没被 source 也没人赋值"时构建日志一片干净；形貌与
  "该开关本来就默认 off"完全一样。
- **实测（修前）**：`itest_all/cpu2` 编入了 `i3c_controller_test.c`，而
  `CONFIG_I3C_TEST_WDR_{MIN,MAX}_CRITICAL_NS` / `..._NACK_BOUNDARY_CHECK` 在生效 `.config` 与
  `autoconf.h` 里 **0 命中**（同一源码的 standalone 工程为 `0/0/y`）⇒ WDR 窗口门限与 NACK 边界判定
  被编译掉，合并集 27/35 与 standalone 35/35 **严格度不同，不能当同一判据比较**。
- **修法**：在 set 的 `CMakeLists.txt` 里、`find_package(Zephyr)` **之前**
  `set(KCONFIG_ROOT <工程>/<cpu>/Kconfig)` —— 该变量由 `find_package` 内部读取，**写在之后是静默 no-op**；
  或构建命令行传 `-- -DKCONFIG_ROOT=<file>`。**只把项目 `prj.conf` 加进 `EXTRA_CONF_FILE` 不够** ——
  那只是给"已存在的符号"赋值。
- **验证（已修 + 上板验证，2026-10-27）**：`itest_all/cpu1` 的 `.config:2101-2103` = `0 / 0 / y`、
  `autoconf.h:728-730` 同；`zephyr.elf` 内 `grep -a "early NACK"` = **1 命中** ⇒
  `#if CONFIG_I3C_TEST_WDR_NACK_BOUNDARY_CHECK` 分支已编入。`-p auto` 下 `CMakeLists.txt` 变更会重跑
  cmake 并重生成 `.config`（实测 mtime 刷新），**无需删 build**。上板 3× `itest run i3c_controller`
  全 **35/35**、`stop_step = critical+1`（104/103、106/105、110/109）⇒ 边界断言实际执行且通过；
  `i3c_i2c_pinmux` 1/1。
- **范围提醒**：本集合当前只在 **cpu1** 编入 `i3c_controller_test.c`（cpu2 编入的是 target 侧
  `i3c_target_test.c`），故 `KCONFIG_ROOT` 只加在 cpu1 即可；**哪个核再编入 app-config 门控的源，
  哪个核就要同样接上**，否则同一缺陷在该核静默复现。
- **证据**：`integrated/runs/2026-10-27-kconfig-wdr/`（`build_cpu1.log` / `build_cpu2.log` /
  `flash.log` / `capture/`）。
- 落点：生成侧 `qsh-test-gen` §1.5 · 校验侧 `qsh-test-validate` §2 · 执行侧 `qsh-test-run` §2。

**140. `-DBOARD_ROOT` 指到含同名板的目录 ⇒ 构建必失败；指错一层只告警并静默回落到 zephyr 板**（G-BOARD-ROOT-DUPLICATE-INTEGRATED，2026-10-27 实测）
- **机制**：`zephyr/cmake/modules/boards.cmake:66` 在非 unittest 时无条件
  `list(APPEND BOARD_ROOT ${ZEPHYR_BASE})` —— 用户传的 BOARD_ROOT 只**追加**额外 root，
  不会替换内置 root；板发现由 `zephyr/scripts/list_boards.py:344` 汇总**全部** root 的
  `board.yml`，遇到**跨 root 同名板**直接 `sys.exit('ERROR: Board(s): {...}, defined multiple times')`。
  这里没有"优先级覆盖"语义。`-DBOARD_DIR` 绕不过（发现流程仍扫全部 BOARD_ROOT）。
- **形貌**：`find_package(Zephyr)` 阶段 `cmake/modules/boards.cmake:196 (message)` → rc=1，
  与两块内容是否相同无关（当时的 `integrated/boards/` 快照与 zephyr 板 16 个文件里
  14 个 md5 全同，照样致命）。
- **更危险的相邻形态**：把 BOARD_ROOT 指成**板目录本身**（多一层，如 `<root>/boards`）时，
  `boards.cmake:136` 只打一条 `WARNING: BOARD_ROOT element without a 'boards' subdirectory`，
  然后**静默使用 `zephyr/boards/` 下的同名板**。构建 rc=0、镜像可用 ⇒
  **"构建成功"不能证明所指定的板被用上**；历史四套镜像就是这样产生的。
  即：路径写对 = 致命报错，写错一层 = 静默失效，**两种都不会给出"你没用上目标板"的明确提示**。
- **判据（两条都要，缺一会误判）**：
  - 失败侧：配置日志出现 `defined multiple times` ⇒ 板被定义了两次，构建**没有**使用所指定的 root。
  - 使用侧：只有 `-- Found BOARD.dts: <path>` 里的路径前缀命中你的 root 才算用上；
    rc=0 与警告有无都不够（正确配置下也可能不出现 warning）。
- **处置**：树里已有同名板（如本工作区 `zephyr/boards/linkedsemi/lsqsh_evb`）⇒ **省略**
  `-DBOARD_ROOT`，用 zephyr 自带板 + 补丁。只有 prot 用**自有板名**且放在 `zephyr/boards/`
  之外时，BOARD_ROOT 才用得上（那种树不撞名）。
  （本轮结论落地后 `integrated/boards/` 快照已删除；删除前逐文件核过：16 个文件里 14 个与
  zephyr 板 md5 全同，实质差异仅 `revision.cmake` 收窄为 `2os` + `2os_cpu1_xip`、
  新增 `lsqsh_evb_cpu1_2os_cpu1_xip.yaml`（只影响 `west boards` 列表）。）
- **双向自测（铁律 #10）**：正例 = 新值四套（itest_all / itest_crypto × cpu1 / cpu2）
  **4/4 rc=1**（`logs/build_itest_all_cpu1_20261027.log`）；反例 = 省略 BOARD_ROOT 后四套
  **4/4 跑到生成 bin**（`logs/build_*_fallback.log`），且 `-- Found BOARD.dts:` 指向
  `zephyr/boards/...`（`integrated/runs/2026-10-27-set1-final/build_cpu1.log:29`）⇒ 判据不误报。
- 落点：`integrated/README.md` §2 · `integrated/PORTING.md` §2.3 / §3 · `integrated/REVISIONS.md`
  （命令旁限制；本条件为机制单一来源，其余三处只引用本节，不复述机制）。

**142. CONFIG 符号名写错（本树不存在）⇒ 构建 rc=0、镜像照出，开关却根本没生效（G-KCONFIG-SYMBOL-NAME-MISMATCH，2026-10-28）**
- **机制**：kconfiglib 只在**有赋值落到未定义符号**时打一条 warning，不阻断构建；`zephyr/.config`
  里不会出现该行，源码 `#if CONFIG_<错名>` 取 0、被门控的源文件**根本没编进镜像**。
  没有"符号不存在"的硬错误，也没有"配置被忽略"的明确提示 ⇒ 开关看起来"设了"。
- **实例**：`CONFIG_IOPMP=y` 在本树不存在 —— 驱动开关是 `CONFIG_IOPMP_LINKEDSEMI`
  （`zephyr/soc/linkedsemi/lsqsh/Kconfig.defconfig:151`）；写错后 `iopmp.c` 不编译、
  "已启用 IOPMP"为假，而构建、烧录、启动全正常。同族但成因不同：**#136**（合并 set 没 source
  项目 Kconfig，整棵符号树缺席）—— 两条都用同一套核验，别互相替代。
- **判据（两条都要）**：① `grep -nE '^CONFIG_<符号>=' <build>/zephyr/.config` **命中该符号行**
  （布尔关闭形态另核 `^# CONFIG_<符号> is not set`；**缺席 ≠ 默认 0**）。**必须锚定行首** ——
  裸 `grep "CONFIG_IOPMP"` 在本 `.config` 实测命中 **10 条**（全是
  `CONFIG_IOPMP_LINKEDSEMI` / `_GRANULARITY` / `_WHITELIST_*`），会把"符号不存在"误判为"已配置"；
  ② 需要该驱动/功能实际存在时 `nm <build>/zephyr/zephyr.elf | grep <该驱动导出符号>` 命中。
  **"构建通过"不能作为开关生效的证据。**
- **同族（宏层面的同一陷阱）**：`target_compile_definitions(app PRIVATE …)` 只覆盖 app 目标；
  消费该宏的 TU 不在 app 目标里时宏到不了它 ⇒ 判据看 `compile_commands.json` 里
  **该 TU 的编译行**（实例见 **MBOX 域 #141**，方法见 `debug-knowledge` common 域
  `ablation-prove-variable-differs-first.md`）。
- 校验侧 `qsh-test-validate` §2；证据 `integrated/build/itest_all_cpu1/zephyr/.config:126`
  （`CONFIG_IOPMP_LINKEDSEMI=y`）。

**145. 合并 conf 是"并集 + 后者覆盖"：从自己的 `prj.conf` 删一行 ≠ 关闭开关**（G-KCONFIG-UNION-DELETE-NOOP，2026-10-28 实测；与 #76「`CONF_FILE` 追加语义」同族，本条是**删行不生效**的一侧）
- **机制**：`zephyr/cmake/modules/kconfig.cmake:298-308` 的合并列表 =
  `BOARD_DEFCONFIG → CONF_FILE（应用 prj.conf）→ shield → EXTRA_CONF_FILE（按列出顺序）→ …`，
  逐份 `load_config(replace=False)`（`zephyr/scripts/kconfig/kconfig.py:61-64`）⇒ **并集、后者覆盖前者**。
  合并集把 N 个子工程 `prj.conf` 依次塞进 `EXTRA_CONF_FILE`，自己的 `prj.conf` 排**末位**（优先级最高）。
  **删掉自己文件里的一行不会撤销前面文件设过的 `=y`**；要覆盖必须显式写 `# CONFIG_X is not set`
  （kconfiglib 按 `=n` 赋值：`kconfiglib.py:1156-1157`），且必须写在**最后合并**的那份里。
- **实例**（`integrated/sets/itest_all` cpu2 业务核）：`cpu2/CMakeLists.txt:29-40` 依次合并 8 份子工程
  `prj.conf`（adc/dma/spif/i2cf/qspi_flash/emmc/perf/i3c_target），自己的 `prj.conf` 排末位；
  其中 `projects/perf_test/cpu1_perf_test/prj.conf:58-61` 带
  `CONFIG_{SM4,AES,SHA512,SHA256}_CLOCK_RESET=y`。从 `cpu2/prj.conf` 删掉同名四行后：
  构建日志 `No change to configuration`（`build_cpu2.log:91`，该文件在 `:81` 作 CONF_FILE、
  `:90` 作末位 EXTRA_CONF_FILE 各出现一次）、`zephyr/.config:160-163` 仍 `=y`、
  cpu2 bin md5 与基线**逐字节相同**（`441446c6…`，归档 6 份 `image_md5.txt` 同一值，含基线）、运行期
  `mtval 0x40022014` 的 Store/AMO fault 仍 **11 次**（条数与基线逐条相同）。
  该地址 = `SYSC_SEC_CPU->PD_CPU_CLKG[1]`，由 `modules/crypto/mbedtls/library/aes_alt.c:29-33`
  的 `#if CONFIG_AES_CLOCK_RESET` 门控（SM4 同 `sm4_alt.c:25,39`）⇒ **开关是真的，只是没关掉**，
  而 cpu2 对该时钟控制器无 IOPMP 权限。cpu1 侧同四项 `.config:169-172` 为 `is not set` ——
  cpu1 根本没有合并 perf conf（`cpu1/CMakeLists.txt:26-41`），**不是**"显式关闭"，别拿这组差异当证据。
- **判据（刚改过 conf 必做三条）**：① 构建日志**不该**出现 `No change to configuration`
  （该行 = 合并结果与既有 `.config` 完全相同；**无改动**的重编译出现它是正常的，**刚改过 conf** 时出现
  就是"改动没进合并结果"）；② `grep -nE '^CONFIG_X=|^# CONFIG_X is not set' <build>/zephyr/.config`
  核目标状态（要关必须看到 `# … is not set` 形态）；③ **逐核** bin md5 与上一轮比 ——
  相同 ⇒ 该核本轮无自变量。三条任一不满足，不得把"已关/已改"写进结论或注释。
- **双向自测（铁律 #10）**：正例 = 本次删行（"No change" + `.config` y + md5 相同 + 11 次 fault 全对）；
  反例 = 确有配置改动的轮次该行**不出现**、cpu2 bin md5 逐轮不同
  （`2026-10-28-i3c-logminimal` `4d3a8845…`、`-i3c-loglevel-ab` `07d9e213…`、`-i3c-irqprio1` `c94b0c30…`、
  `-i3c-rlog-echo` `65cc8472…`、`-set1-full` `9f1a1701…`）⇒ md5 判据不误报。
  该行也出现在**未改 conf** 的重编译里（归档另有 5 份 `build_*.log` 各出现 1 次，例如
  `2026-10-28-i3c-irqprio1` 那轮改的是 `cpu2/app.overlay`、conf 未动）⇒ **判据只在"刚改过 conf"
  的语境使用**，别把它当通用失败信号。
- **修法**：在**最后合并**的那份 conf（本例 `integrated/sets/itest_all/cpu2/prj.conf`）写
  `# CONFIG_AES_CLOCK_RESET is not set` 等四行，**不是删行**，改完按上面三条复核。
  附带：`cpu2/prj.conf:64-67` 现有注释照"本文件没有这几个开关"来写，与镜像实际状态相反
  （镜像里它们仍是 `=y`、fault 照旧）⇒ 修法落地时一并改注释（本轮纯文档，未动 `integrated/`）。
- 落点 `qsh-test-run` §1（A/B 变量到达性：conf 档）· 方法 `debug-knowledge` common 域
  `ablation-prove-variable-differs-first.md` · 同族 #76 · 证据
  `integrated/runs/2026-10-28-set1-spi3-cryptoclk/`（`build_cpu2.log`、`cpu2_decoded.log`、`image_md5.txt`）。
- **2026-10-29 增补：按本条修法实测 —— 开关确实生效，但该 unset 不能直接交付**：
  显式写 `# CONFIG_{AES,SM4,SHA256,SHA512}_CLOCK_RESET is not set` 后上板（741.6 s 采集）：
  `.config` 四项确为 `is not set`、cpu2 md5 `f5ffdbcf…`（基线 `441446c6…`）、
  **`Store/AMO fault@0x40022014` 归零**（基线 11 次）⇒ 修法本身有效。
  **但 `perf_crypto` 挂死在 `sha256 4096 B`**：`us=10000050`（= 10 s 超时）→
  `dmac@40042000: channel 7 must be inactive…currently 3` → cpu2 从此无输出；
  判别轮（启动后延迟 120 s、单跑 `itest peer perf_crypto`）逐微秒复现 ⇒ **非启动时序**，是配置本身。
  AES 反而快约 2×（cbc 13.5~13.9 vs 5.4~6.6 MB/s）。连带 `itest peer safe` `rc=-116`、`i3c_controller` 0/35。
  ⇒ **需驱动侧解释"去掉 clock reset 后 SHA256 4 KB 不再完成"**，在此之前不得交付该 unset。
- **2026-10-29 增补 2（另一面）：`CLOCK_RESET=y`（当前交付配置）下 `perf_crypto` 是"空 PASS"**：
  `itest peer safe` 报 `perf_crypto PASS (11/11)`，而 cpu1/cpu2 **两侧 0 条 `PERF crypto` 行**
  （`sha256 4096 B` 无任何数值）；11 个用例各命中恰好 1 次**可恢复** `Store/AMO access fault`、
  `Current thread` 正是这些用例名 ⇒ ztest 对"未置 result 的线程"按初值 `TC_PASS` 收尾。
  ⇒ 验收判据"`perf_crypto` 11/11 **且** SHA256 4096 有数值"在该配置下**不可同时满足**；
  空 PASS 机制见 `qsh-test-compare` §2（G-PERF-CRYPTO-EMPTY-PASS）。
  证据 `integrated/runs/2026-10-28-set1-cryptoclk-unset/`、`…-confirm/`、`2026-10-28-mbox-pointer/`。
- **附带（`integrated/` 注释，留给碰代码的任务）**：`cpu2/app.overlay:41-42` 的注释写 `27/29 vs 28/28`，
  已过期 —— 归档实为 **27/35 与 29/35 vs 28/35**（分母 35 = 该组用例数，不是 28）；结论「优先级无差别」
  不变，只改数字。证据 `2026-10-28-i3c-irqprio1` / `-i3c-loglevel-ab` 的 `cpu1_decoded.log`。

**146. 任务书说"已改 / 已删"≠ 磁盘与镜像已改 —— mtime 只证明"写过"，不证明"写成什么"**（G-ITEST-TASKSHEET-CLAIM-VS-DISK，2026-10-28 实测）
- **为什么反复踩**：任务书描述的是**意图**；`integrated/` 由多会话并发编辑（#141 的修复文本就是并发会话写的），
  写入可能未落盘、被回退，或只改了**引用**（哪些文件参与构建）没改**实现文件**。
  文件 mtime 只说明"有写入发生"，不说明写进了什么。
- **实例（"已改"，本条的实测点）**：任务书称 `integrated/core/itest_shell.c` 的 `itest peer` 结果行
  已加 `lost=<增量>`。磁盘实况：`cmd_peer` 仍是
  `printk("[itest] peer '%s': rc=%d status=%d -> %s\n", …)`（`integrated/core/itest_shell.c:56`）、
  `integrated/core/` 全目录无 `rlog_lost` 调用、前后两版 ELF 均无 `lost=%u` 串；而该文件 mtime
  与两个 overlay **同批** ⇒ 看上去像改了。后果：依赖 `lost=` 增量的 A/B 无从核对，
  只能退回按逐项行数判定（丢行机制见 MBOX 域 #147）。
- **判据（三条，缺一不可）**：① **源**：`grep -n '<任务书点名的实现文本>'` **命中**
  （不是"文件在不在"、不是 mtime）；② **镜像**：`grep -a '<该特性字符串>' <实际加载的 ELF>`
  不命中 = 特性不在镜像里；③ **配置**：`grep -nE '^CONFIG_X=|^# CONFIG_X is not set'
  <build>/zephyr/.config`（同 #142 / #145）。mtime / md5 变化只证明"有改动"，不能证明"改成什么"。
- **别把既有同类输出当成"新字段已落盘"**：本项目本来就有
  `[CTRL] secondary relay incomplete: lost=%u`
  （`projects/i3c_dualcore_test/cpu0_i3c_controller/src/i3c_controller_test.c:1906-1908`）——
  日志里 grep 到 `lost=数字` **不能**证明任务书说的 `itest peer … lost=` 字段存在，
  必须核**那一条具体格式串**（本例 = `cmd_peer` 的 printf 文本）。
- **任务书给的计数同样是断言**：本轮"55 用例 ×2 ≈ 110 行"，实测 `itest peer safe` = **53** 用例
  （adc 10 + dma 7 + i2cf 17 + perf_dma 1 + spif 18）⇒ **106** 行；
  `perf_crypto` 已于 16:59 移出该组。用例数一律从 `itest list` / 该核组行派生，**不抄任务书**。
- **定性**：这类"任务书声明与磁盘不符"是**重复出现**的（不是一次性事故），故按可复用判据沉淀
  （`DOC_EDIT_RULES` §3.4）。
- 同族但方向不同：`qsh-test-run` §4.2 的 G-ITEST-TASK-BIN-STALE / G-DEADFILE-COMPILE-FALSE 是
  **产物 / 源码本身**与任务书不符；本条是**改动到底有没有落进源与镜像**没核。都属"任务书前提须标为假设"。
- 落点 `qsh-test-run` §1 · §6 · 证据 `integrated/runs/2026-10-28-rlog64/`（`source_md5_pre.txt`、
  `command_results.txt`）、`.../2026-10-28-peer-relay-ver/`、`integrated/build/itest_all_cpu{1,2}`。

**156. 注释声称"模块已在 west.yml 注册"≠ 已注册 —— 删掉 `set(EXTRA_ZEPHYR_MODULES …)` 让 DT 预处理直接失败**（G-PFR-TPM-MODULE-REG-CLAIM，2026-10-29 实测；**同日已修复 + 复测**，见本条末段）
- **形貌**：`app.overlay:17: fatal error: lsqsh_pinctrl_pfr_tpm.dtsi: No such file or directory` →
  `failed to preprocess devicetree files`。**看起来像 dtsi 文件缺失，实际是提供它的模块未注册** ⇒
  该模块的 `<root>/include` 没进 `DTS_ROOT_SYSTEM_INCLUDE_DIRS`。
- **解析链**（为什么注册与否决定能不能 include）：`zephyr/cmake/modules/pre_dt.cmake:71-84` 对**每个
  dts_root** 只追加 `include` / `include/zephyr` / `dts/common` / `dts/<arch>` / `dts` 这几层（存在才加）；
  dts_root 的来源 = 板目录 / `zephyr` / **已注册模块**（`module.yml` 的 `settings: dts_root`）。
  本例 dtsi 在 `modules/lib/pfr_tpm/include/`，模块的 `dts_root: .` 据此才映射到 `include/`。
- **实例**：`projects/spif_test` 删掉了 `set(EXTRA_ZEPHYR_MODULES "…/modules/lib/pfr_tpm")`，注释改写为
  "zephyr_pfr_tpm 已在 `zephyr/west.yml` 注册（path: `modules/lib/zephyr_pfr_tpm`），无需 …"；
  `projects/spi_test` 的 `app.overlay` 新加了同一 `#include`，而 CMakeLists **从来没有**该行 ⇒ 两个工程都编不过。
- **三条判据（①是决定性问题，②③用于核注释给出的历史/路径主张）**：
  ① `west list -f "{name}|{abspath}" | grep <模块>` 命中才算**当前已注册**；**实测无 pfr 项**；
  ② `git -C zephyr log -S <模块名> -- west.yml` 有提交才算**曾登记进 manifest**；**实测为空**；
  ③ 注释点名的路径存在；**实测 `modules/lib/zephyr_pfr_tpm` 不存在**，真身是 `modules/lib/pfr_tpm`。
- **`build_info.yml` 只证明"那次构建注册过"，不证明工程源码带注册**：实测 `projects/spif_test/tests/case_default/
  build/target/build_info.yml`（2026-10-29 18:31）的 `cmake.devicetree.include-dirs` 仍含
  `modules/lib/pfr_tpm/include` 与 `/dts` —— 而该工程 CMakeLists 已无注册行、manifest 也没有 ⇒
  那次构建的注册来源只能是 env / CLI（`ZEPHYR_EXTRA_MODULES`）。判据只能看
  `west list` / CMakeLists / **本次**构建的 `build_info.yml` 三者是否自洽。
- **不改工程源码的临时处置**：`ZEPHYR_EXTRA_MODULES=<abs>/modules/lib/pfr_tpm`（`zephyr_get()` 的搜索链
  含 ENV 层，`zephyr/cmake/modules/extensions.cmake:3260` 附近）。
- **与 #77 的关系**：#77 是"未注册模块在应用 CMakeLists 就地注册"的正向做法；本条是它的**反向失效** ——
  删那一行时依据的"已注册"只是注释里的一句断言。
- 落点 `qsh-test-validate` §2（overlay include 解析检查，含真实树正反自测）· `qsh-test-run` §2（DT 预处理失败归因）。
- **✅ 2026-10-29 已修复 + 复测**：`projects/spi_test/cpu1_spi_test/CMakeLists.txt` 与
  `projects/spif_test/cpu1_spif_test/CMakeLists.txt` 均在 `find_package(Zephyr)` **之前**补回
  `get_filename_component(PFR_TPM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../modules/lib/pfr_tpm" ABSOLUTE)`
  + `set(EXTRA_ZEPHYR_MODULES ${PFR_TPM_DIR})` —— 相对路径推算，替代原先写死的 `d:/zephyr4_0/…`；
  `spif_test` 里"已在 west.yml 注册"的错误注释一并更正。
  **判据（三条全过才认修好）**：① 显式 `env -u ZEPHYR_EXTRA_MODULES -u EXTRA_ZEPHYR_MODULES` + `-p always`
  下两工程**干净构建通过**（注册不来自 env / CLI 层）；② 本次 `CMakeCache.txt` **无** `EXTRA_ZEPHYR_MODULES`
  缓存项，且 `zephyr_modules.txt` 含 `pfr_tpm`（注册来自 CMakeLists）；③ ELF md5 与修复前**逐字节相同**
  （spi `35f37eef2ef66413f2cada69d6d64d73`、spif `68873d75fa1476f9e25ee25f8e046a44`）⇒ 只修构建接线、固件未变。
  证据 `logs/2026-10-29-3proj/verify_cmake_reg/{spi,spif}_build.log`。

---

## 串口与解析

**5. token 行污染**
shell 提示符 ANSI 重绘混入行首。解析用 ANSI 剥离 + `re.search()`，不用 `^` 锚点。

**10. COM 口被占用**
`tasklist | grep python` → `taskkill //F //PID <pid>`。

**12. prime/capture 输出混合**
两轮烧录输出混排 → 只采 capture 轮。

**27. ztest_unit_test 链接序 = 字典序**
TEST_NAMES 按 `nm --numeric-sort <elf>` 链接序对齐，勿用 plain nm 名字典序。
坑中坑：尾下划线使 `'_'(0x5F)` 排在数字之后，裸名排序与真实链接序可能相反。

**31. ztest duration = CPU 活跃时间**
`PASS - in X.XXX seconds` 是 cycle-counter 时间，非墙钟。

**114. 批量报告里 `内存兜底: 不可用` + `来源=missing` 是 2026-09-22 裁定的预期形貌，不是采集故障**（2026-09-23 登记）
`common/acquire.py:507-517` 载明用户裁定（"全量测试 gdb 只负责烧录、不自动取结果"）：批量路径
**三个取数点一律写死 `mem = None`** ⇒ 报告头部渲染 `内存兜底: 不可用（未执行）`、来源列落 `missing`。
- **语义**：`missing` = "该核**既无 token 也无 mem**"，**不是**"结果被采集链路弄丢"。
- **群体现象（实测）**：当轮实测 **0/50** 个 case 标"不可用"（裁定生效前）；
  `2026-09-22-1` / `2026-09-23-1` 各 **29/50**（裁定生效后**全体**如此，**非**某 case 特有异常）。
- **误判形态（已发生）**：排查时把 `missing` 当"采集故障"、去查串口/管道 —— 属诊断陷阱，不是缺陷。
- **判定中性**：取与不取 mem 的 PASS/FAIL **完全相同**（`SPEC_REFERENCE` §6.4.10 的 51-case 重放：
  一致 51 / 不一致 0 / 缺失 0）。
- 真源：`SPEC_REFERENCE` §6.4.10（机制）/ §6.4.2（渲染词表）· `qsh-test-run` §4.2 · `qsh-test-compare` §3。

---

## 脚本与工具链

**11. GDB 无 Python**
验证逻辑全用 `-ex` 命令链；`continue &` + `interrupt` 不可靠。

**15. 调试临时物统一放 tests/tmp/**
一次性产物 → `tests/tmp/`（gitignore）；通用脚本 → `tests/scripts/`。

**16. Python subprocess 调 Windows 命令用单斜杠**
MSYS `//F` 只对 Git Bash 有效，subprocess 无转换层 → "无效参数"。一律 `/F /PID`。

**18. 回归前必须构建全部 case**
勿 `--skip-build` 混旧镜像（无 BOOT → 假 load_fail）。

**19. subprocess 里裸 bash 被 WSL 抢解析**
显式解析 Git Bash 完整路径（`_find_git_bash()`），不要 `subprocess.run(["bash", ...])`。

**21. dbg_run.py 不判定 PASS/FAIL**
退出码恒 0，是调试工具不能当判定。判定走 run_test.py。

**28. gdb `file` 用 MSYS 路径（`/d/...`）静默失败 → `load` 不报错但保留上一次驻留的旧镜像**（2026-09-17）
Windows 版 gdb 不认 MSYS 风格 `/d/...`：`-ex "file /d/.../zephyr.elf"` 只回一行
`...: No such file or directory.`，随后 `reset`/`load` **照常打印 "Start address / Transfer rate" 不报错**
——因无可加载段而静默不做任何事，**RAM 里仍是上一次会话的旧固件**。断点按裸地址设恰好命中旧镜像
同地址的指令 → "看起来一切正常"却读到完全错误的数据（实测：`0x10000d00` 本应 `lw ra,28(sp)`，
实读 `addi a1,sp,4`）。比 #61（`-x` 遇错中止）更隐蔽：**连"报错"都没有**。
处理：`file` 一律用 **Windows 路径**（`D:/zephyr4_0/...`，`cygpath -m` 亦可）。
防再犯：下断点后先 `x/3i $pc` 与 `objdump -d` 对照，地址/指令对不上 = 镜像不对（先别怀疑固件）。

**29. test.sh -g 退出码 124 是设计行为**
timeout 杀 continue 收场，判成败看日志不看退出码。

**50. run_test.py 与 dump_results.py 的 TEST_NAMES 双份硬编码，增删测试项漏同步 → mem 兜底错位/假 MISSING**（2026-09-09）
新增 broadcast_nack_recovery（第 11 项）时只同步了 run_test.py，漏了 dump_results.py（仍是旧 10 项）
→ broadcast 读回 MISSING 假 FAIL；且新项插在链接序**前部**，旧列表整体错位一格，把真实结果张冠李戴。
修法/防再犯：两份 TEST_NAMES 都是 **ztest 链接序**（不是 protocol.h 枚举序，两者不一致）；增删测试项后
两份同改，构建后 `nm --numeric-sort <elf> | grep z_ztest_unit_test` 复核全序，并同步更新各自注释里的实测序清单。
（本项漏同步实例的代码修复 = runner 跟进：dump_results.py TEST_NAMES 补 broadcast 到表头 + 更新其头部注释实测序。）

**57. 单核工程脚本硬编码 2os（入口 `0x100c0000` 或 test.sh `-b` 板级）→ 固件不跑、串口 0 行**（2026-09-16，模板缺陷）
单核 1os 构建 cpu1 入口 = `0x10000000`，2os = `0x100c0000`（readelf 实测，用户需求#8：单核一律 1os）。
模板从 2os 样板抄脚本时把 2os 值抄了进来，**两处同族错配**，症状相同（固件根本没跑 → 串口 0 行，
**极易被误判成"固件/配置问题"**，0/0 报告即此症状）：
- **Python 入口常量**：`TARGET_ROM_START = "0x100c0000"` → `dbg_run.py` 把 `$pc` 设到 0x100c0000。
- **test.sh 板级硬编码**：`test.sh` 直接 `west build -b lsqsh_evb@2os/lsqsh/cpu1`（不经 `SINGLE_BOARD`），
  但加载路径 `load_and_run_single` 用 `$pc = SINGLE_ROM_START = 0x10000000`（1os）
  → 构建入口 0x100c0000 与 `$pc` 错配。**入口常量对≠板级对，两者须分别核**。
修法/防再犯：① 入口一律 `os.environ.get("TARGET_ROM_START", "0x10000000")`（`dump_results.py` 用
`int(..., 0)`），2os 工程显式覆盖；② `test.sh` 的 board 一律走 `SINGLE_BOARD`/`TARGET_BOARD` 变量
（或 `build_single_test`），**禁硬编码 `lsqsh_evb@...`**。已固化为 qsh-test-gen 模板约束（§1.5）
+ qsh-test-validate 检查项 §1.9f。
**扫描范围**：本类残留必须**全工程扫，含未启用 case**——未进 `cases.yaml` 的 case 不会被回归带出，
但同样会被后续启用，漏扫即留下定时炸弹（`dma_test/case_destructive` 即因此漏网）。
**已修（2026-09-16 runner 完成并验证）**：入口硬编码 3 处（`dbg_run.py` / `dump_results.py` /
`run_test.py`）全部改走 `TARGET_ROM_START` 环境变量；`run_test.py` 的 `BOARD` 同步为
`@1os/lsqsh/cpu1`；样板遗留死常量删除；`dma_test/tests/case_destructive/test.sh` 的 `-b` 改走
`${SINGLE_BOARD}`（readelf 入口实测 0x10000000）。同时修复 `rtc_ls_test/prj.conf` 缺 libc 三件套
（见 #58）。涉及工程：adc_temper_test / dma_test / iopmp_test / rtc_ls_test / trng_test /
wdt_test / flash_test（**含未启用的 dma_test/case_destructive**）。回归验证：flash 7/7、rtc_ls 10/10、
trng 9/9、adc 6/6、dma 4/4、iopmp 5/5、wdt 5/5。范本 = otbn_test / otbn_selftest / mbedtls_test
（1os board + env 入口）；双核工程用 2os 入口，不需改。

**59. 样板脚本残留他工程识别常量 → 角色识别 `?` + mem 兜底假 PASS**（2026-09-16，模板缺陷）
从样板工程整体拷贝 `tests/scripts/` 后，他工程专属字符串未改成自身值（四类）：
- `dbg_run.py` 的 `TGT_BANNERS`/`CTRL_BANNERS` 残留他工程 banner（如 trng 的 `("CPU1 TRNG",...)`）
  → UART 角色识别对该端口显示 `?`，靠 ztest token 才能解析出结果（看似固件没跑）。
- `dump_results.py` 的 `TEST_NAMES` 残留他工程测试名（如 trng 的 `basic_16/distinct_32/...`）
  → mem 兜底读的是**本工程**内存槽，却按**他工程名**映射 → 输出**假 PASS**（实测 adc 如此），
  **比无输出更危险**。
- `run_test.py` 的打印/连接文案残留他工程名（如 flash 报告头写 "--- ADC temper test results ---"）。
- **docstring / 路径注释 / 文件头自述文字**残留他工程名（如 `dump_results.py` 头部自称
  "TRNG 单核工程版"、`dbg_run.py` 路径注释写 `trng_test/tests`、角色说明行仍写 `"CPU1 TRNG"`）。
  不影响运行，但误导 review 与后续复制。
判据：脚本中以**他工程名标识本工程/本文件**（识别常量、自述文字）即残留；单纯标注"从 X 样板改造"
的出处引用不算。残留只在串口不可用走 mem 兜底时才暴露，故须在生成阶段就核掉，勿等兜底。
防再犯：qsh-test-gen §1.5（复制后必须改的残留清单）+ qsh-test-validate §1.9g（含他工程名即 FAIL）。

**已修（runner 完成并验证）**：四类残留全部清除 —— `dump_results.py` `TEST_NAMES`
（adc_temper_test / dma_test / iopmp_test / wdt_test / flash_test）改为各自 ELF 的 ztest 链接序
（取值 `nm --numeric-sort <elf> | grep z_ztest_unit_test__<suite>__`）；`dbg_run.py` `TGT_BANNERS`
（adc / dma / iopmp / wdt）改为各自固件 banner，角色识别由 `?` 恢复 `TGT`；`flash_test` 报告头改
"--- Flash test results ---"；docstring/路径注释/文件头自述（5~6 工程）一并改净。trng_test 为合法源
（其值即 trng 自身）。判据实测：兜底通路修后 ≡ 串口直采（同名同 verdict，5/5）；串口路径无回归
（flash 7/7、adc 6/6、dma 4/4、iopmp 5/5、wdt 5/5）。

**60. 一个工程一份 `TEST_NAMES`，多 case 套件名/测试项不同 → 启用新 case 即 mem 兜底错位**（dma_test 已修）
`dump_results.py` 的 `TEST_NAMES` 按**工程**硬编码一份，但同工程的不同 case 可有不同套件名与测试项：
`dma_test` 的 `case_destructive` 套件名为 `dma_destructive`、6 项与 `case_default` 的 4 项全不同。
**一旦把该 case 加进 `cases.yaml` 启用**，mem 兜底会拿 `case_default` 的表去映射该 case 的内存槽
→ 全部错位/张冠李戴假结果（与 #50 同类假象，且更隐蔽：工程整体 PASS 却被错名）。
防再犯：启用一个工程的新 case 前，先比对该 case ELF 的套件名/项数与该工程现有 `TEST_NAMES`；
不符即按该 case ELF 的 ztest 链接序补一份对应表（脚本注释已标注此限制，见 `dma_test`）。
**已修（2026-09-16 runner 完成并验证）**：`dma_test/tests/scripts/dump_results.py` 改为
`TEST_NAMES_BY_CASE{case_default: 4, case_destructive: 6}` + `test_names_for(case)`，按 case 选表；
两表取值均与各自 ELF 的 `nm --numeric-sort` ztest 链接序一致。其余工程仍按上面防再犯流程比对。
**增补（2026-10-13，G-RUNTEST-MULTICASE-ITEMSET）：`run_test.py` 的「多 case 批量」路径**曾**踩这个坑 ——
它在 `len(cases)!=1` 时对**所有** case 用默认 `TEST_NAMES`、**忽略 `TEST_NAMES_BY_CASE`** ⇒ 单测项 /
项数异常的 case 被按"默认项数"判 ⇒ **假 FAIL**（实测 `otbn_delegation_test`：`case_throughput`/
`case_seq_soak` 各 1 项、`case_explicit_api` 25 项，批量按 24 项判 ⇒ 全项 MISSING；而其串口双核实为
`PASS` + `PROJECT EXECUTION SUCCESSFUL`）。**已修（2026-10-13）**：把「按 case 取表」下沉到
`l2_spec()._judge`（`TEST_NAMES_BY_CASE.get(ci.case, TEST_NAMES)`），**单跑与批量同一路径**，离线重放
同样受益。**验证**：批量（一个 spec 判全部 case）与逐 case 单跑结论逐项一致；反例（篡改某项结果）
批量仍 FAIL（未放宽校验）；真机上板 7/7 case PASS（单测项 case 不再假 FAIL）。⇒ **判据**：批量报告里
单测项 / 项数异常的 case **全项 MISSING**，若**仍**出现，先核该 `run_test.py` 是否已含此修复
（旧版才需逐 case 单跑 `--case <name>` 兜底），**别当真 FAIL**。操作面见 `qsh-test-run` §4.2。

**61. `.gdbcmd` 用无效命令名 → `-x` 模式整脚本中止（误判为烧录失败）**
`riscv64-unknown-elf-gdb -x xxx.gdbcmd` 里某命令无效 → 报 `Error in sourced command file: ...`
后**中止整个脚本**，后续 `load`/`set $pc`/`continue` 全不执行 → 表现像"烧录失败/固件不跑"。
典型无效命令 `set memory-write-packet-size`（本机 gdb 无此名）→ 正确写法
`set remote memory-write-packet-size 16384`（或 `set remotewritesize 16384`）。
根因：`-x` 源文件模式遇错即 abort；`-ex` 链逐条执行、遇错**只跳过该条**继续——
dbg_run.py / run_test.py / test_common.sh 用 `-ex`，故该无效行被静默跳过、错误被掩盖
（41x 提速实际由 `set remotewritesize` 提供）。
处理：手写 `.gdbcmd` 用正确命令名；排障优先 `-ex` 链或逐条确认命令名不会被静默丢弃。
跟进：各工程脚本里的 `set memory-write-packet-size` 无效行建议一并改 `set remote ...`（runner 跟进，纯清理）。
- **增补（2026-09-24，G-O39-4）：破坏面比"报错"更值得记 —— 整段静默、只留一行误导串。**
  实测：B 段脚本里写了无效的 `set memory-write-packet-size`，导致该段的 `reset` / `restore`
  **一条都没跑**，而输出里**只留一行 `No symbol table is loaded`**（并没有 `Error in sourced
  command file:`）⇒ **极易误判成"环境/连接问题"**，白查一轮。**纪律：每段 gdb 脚本收尾都要"断言
  关键动作真的发生"**（如断言出现 `Restoring binary file` / `Loading section`，否则中止），
  **不能只看"有没有报错"** —— 静默什么都没做比报错更危险。配比见
  `o39-nack-log-origin.md`（原归档未入库） §2.2；速查见 qsh-debug §7。

**62. 按名字杀 python.exe = 自杀：连坐 west/ninja/run_test.py 本体 → 全量回归每个 case 秒级 `BUILD FAILED`**（2026-09-16，极具迷惑性）
- 场景：回归中途想清残留构建进程，执行 `taskkill //F //IM python.exe`（连带 `west.exe`/`ninja.exe`）。
- 根因：`run_test.py`/`run_all.py`、`west`、`ninja` 本体**全是 python 进程** → 按名字杀把
  正在跑的构建/采集链路一起打死。
- 迷惑点：每个 case 在 1~60s 内**秒级整齐** `BUILD FAILED` / `rc=1`，看起来像代码回归或
  环境崩溃，**实际是自己杀出来的**。区分点：报错快而整齐（不像散点 FAIL），且时间点与"清进程"操作对齐。
- 正确做法：① 优先只 `TaskStop` 掉 runner 的父任务；② 清 gdb 残留：`netstat -ano | grep :1025`
  取对端 PID，只杀那一个；③ 清 west/ninja：`tasklist | grep -E "west|ninja"` 取 PID 后逐个
  `//F //PID` 杀。**永远不要 `//IM python.exe`**。
- 关联：#106 旧修复写法 `wmic ... name='python.exe' delete` 同属按名字杀，已一并纠正。
- 反向：**外部**中止（整棵 python 树消失、**无** `BUILD FAILED`）与本条相反，处置是直接续跑 → 见 #64。

**63. 对比两次回归前先确认 timeout 一致，否则"新 FAIL"不是回归而是超时掩盖的潜伏缺陷**（2026-09-16）
- 现象：把 mbedtls 用例"上次 PASS、这次 FAIL"当作回归判据。
- 根因：`run_test.py --timeout` 默认值决定一轮能跑多少项。短 timeout（如 300s）下 mbedtls
  各 case 有 11~17 项被超时截断成 `NOT_RUN`；拉长到 600s 后全部执行完，把**一直存在、
  只是从没跑到过**的 `sm4_bad_params` 暴露出来。
- 判据：两次 timeout 不一致 → **不可对比**。这类"新 FAIL"性质 = 超时掩盖的潜伏缺陷浮出水面，
  **不是回归**；报告必须与真回归（同 timeout 下 PASS→FAIL）分开标注，勿误判成共享层改动引入。
- 防再犯：跨轮对比先核两次会话报告头部的 `timeout=` 值（报告含"环境: ... timeout=Ns"）；
  差异表把"本次/上次 timeout"一并列出。慢速工程按 COVERAGE.md 实测耗时设 timeout
  （如 rtc_ls 全项 90~120s → 默认 150s）。
- 实例（2026-09-16 全量回归）：`sm4_bad_params` 在 4 个 mbedtls case 同时 FAIL，终判 =
  **驱动真缺陷**（`modules/crypto/mbedtls/library/sm4_alt.c` 的 `mbedtls_sm4_ctr_crypto()`
  丢弃 `HAL_SM4_CTR_Crypt()` 返回值恒返回 0，吞掉 NULL 参数错误），修复后定向复跑 4/4 PASS。
  但**性质上不是本轮改动引入的回归**——缺陷一直存在，只是短 timeout 从未执行到该用例。

**64. 长时全量回归后台任务可能被外部中止（整棵 python 树消失、DebugServer 独活）→ 全量回归按"可续跑"设计**（2026-09-17）
- 现象 A（被中止）：全量回归后台任务被 kill（任务状态 `killed`，output 尾部 `[killed]`），**整棵 python
  进程树同时消失、DebugServer 单独存活**；两次都在第 21 个 case（mbedtls `case_otbn_sha256_hw_sm3`）、
  约 66 分钟处中止。特征是**无** `BUILD FAILED`、时间点与清进程操作无关。
- 现象 B（不中止，反例）：同环境、同入口 `run_all.py`，改用 `nohup python -u regression/run_all.py
  > <log> 2>&1 &` 从 Bash 启动并自主轮询日志，**一次连续跑完 98 分钟（30 case 全执行到）无中止**。
- 根因：长时（>1h）批量任务**可能**被外部中止，**不是必然**。被中止的两轮都是 **Bash 工具的
  background 任务**——驻留在工具的任务进程组内，长时易被 harness 清理；`nohup ... &` **脱离工具
  任务进程组**可规避（现象 B 实测）。故"单次连续跑完"不是保证可达，但**用对启动方式可以达成**。
- 判据（**与 #62 相反，勿混淆**）：本条 = 进程树**整体**消失、**无** `BUILD FAILED`、时间点与清进程操作无关；
  #62 = **自己** `//IM python.exe` 按名字杀，症状是每 case **秒级整齐** `BUILD FAILED`（时间点与清进程操作对齐）。
  处置相反：本条直接续跑；#62 要先改清理方式（只按精确 PID / `TaskStop`）。
- 处理：① **想一次连续跑完 → 用 `nohup ... &` 从 Bash 启动（脱离工具任务进程组）+ 自主轮询日志**，
  不要用 Bash 工具的 background 任务；② 仍**默认按"可续跑"设计**兜底——`run_all.py` 跑头部 +
  **幂等 resume 脚本**（写 done 标记、重跑自动跳过已完成 case）补齐尾部；**中断点与续跑情况必须写进报告**，
  禁止拼成"一次跑完"；③ 监控心跳见"整棵 python 树消失"即判**外部中止**，**直接走续跑，勿重复排查环境**。

**70. `build_test`/`build_single_test` 无任意 CMake 变量的透传口；`_detect_board` 按目录名关键词判板**（2026-09-17）
- `test_common.sh` 的构建函数只透传 `overlay` 与 `conf`（第 4 参 = **追加一个 `.conf` 文件**，
  走 `-DCONF_FILE=...`），**没有传 `-D<任意变量>` 的口**。case 需要额外 CMake 变量
  （如 `-DWDT_BOUNDARY_TEST=y`）时只能绕过 `test_common.sh` 直接 `west build`——此时**极易照抄样板
  硬编码 `-b lsqsh_evb@...`**（正是 #57 / qsh-test-validate §1.9f 禁的），必须改走
  `${SINGLE_BOARD}` / `${TARGET_BOARD}`。
- `_detect_board`（`test_common.sh:142`）按**目录名关键词**判板：含 `controller`/`master`/`host` →
  `CONTROLLER_BOARD`，含 `target`/`slave`/`device` → `TARGET_BOARD`，**都不含即
  `ERROR: cannot detect board`**（如 `cpu1_wdt_test`）→ 该类 case 不能用 `build_test`。
- 新实例（2026-10-26，`perf_test`）：双核目录用非角色名 `cpu1_perf_test`/`cpu2_perf_peer` ⇒
  `./test.sh` 在**任何编译之前**即 fail-loud、`run_test.py`（`build_via_test_sh_raise`）同步 rc=1；
  规约 = `qsh-test-gen` §1.1（双核目录名必须带角色词）+ `qsh-test-validate` §1.2（生成后核
  `_detect_board` 对该目录名可用）。**脚本判据未改**，本条改进诉求仍开放。
- 改进诉求（是否改脚本待用户裁定）：给构建函数加额外 CMake 变量透传口；`_detect_board` 加
  1os/2os 或调用方显式传 board 的兜底。见 `OPEN_ITEMS.md` O-14。
- 残留：`wdt_test/tests/case_destructive_reset/test.sh:47` 仍硬编码 `-b lsqsh_evb@2os/lsqsh/cpu1`
  （该 case 为 flash boot 破坏性测试，2os 值本身正确，但写法属 #57 同类，应改 `${TARGET_BOARD}`）。**runner 跟进**。

**76. `build_single_test()` 的 `CONF_FILE` 是"追加"语义，无法表达"复用上游 test 时整体替换其 `prj.conf`"**（2026-09-17，模板缺陷）
`scripts/test_common.sh` 的 `build_single_test()`（`:344-372`）在 `<src>/prj.conf` 存在时拼
`-DCONF_FILE=<src>/prj.conf;<conf>`（**追加**，与 #70 的"第 4 参 = 追加一个 conf"同源）。这对
"810 自建固件 + case 差异化 conf"成立，**复用上游 test/sample 时不成立**：上游
`zephyr/tests/subsys/fs/fat_fs_api` 需要 `CONF_FILE="prj_mmc.conf"`（**整体替换**，其 `testcase.yaml`
的 `filesystem.fat.api.mmc` 即如此），用 `build_single_test` 会带回上游 `prj.conf` 的
`CONFIG_DISK_DRIVER_FLASH=y` → `test_fat.h` 选中 FLASH 分型（`DISK_NAME=DT_NODELABEL(test_disk)`）
→ 本板无该节点 → **编译失败**。`-DCONF_FILE` 没有"只替换不追加"的写法，`-DEXTRA_CONF_FILE` 只能追加。
- 处理：复用一个需要整体替换 conf 的上游 test 时，**本工程 `case_*/test.sh` 直接调
  `west build -b "${SINGLE_BOARD}" <src> -DCONF_FILE="<上游 conf>;<810 增量 conf>"`**，仍走
  `${SINGLE_BOARD}` 与 `print_launch_json_single`/`load_and_run_single`（不硬编码板级、不碰公共脚本）。
- "给 `build_single_test` 加 conf 覆盖开关"属公共脚本改造，**需裁定**（同 #70 的改进诉求）。
- 已固化为 qsh-test-gen §1.5 + qsh-test-validate §1.9j。

**77. 未进 `west.yml` 的模块可在应用 `CMakeLists.txt` 就地注册（`set(EXTRA_ZEPHYR_MODULES ...)`，免 CLI 参数）**（2026-09-17）
未注册模块（如 `modules/lib/pfr_tpm`）若只能经 `west build -- -DEXTRA_ZEPHYR_MODULES=...` 传，
则 `test.sh` / `run_test.py` / 手工编译三个调用点都要重复传参、易漏（正是 #70"无透传口"那类痛点）。
改为在应用 `CMakeLists.txt` 的 `cmake_minimum_required` 之后、`find_package(Zephyr)` **之前**
`set(EXTRA_ZEPHYR_MODULES "<绝对路径>")` —— `zephyr/cmake/modules/zephyr_module.cmake:39` 的
`zephyr_get()` 此刻读该 CMake 变量（**放 `find_package` 之后无效**，模块处理已跑完）。实测 1os/2os
均通过，`zephyr_modules.txt` 与 `zephyr_settings.txt`（`DTS_ROOT`）正确登记，**无需任何 CLI 参数**。
"注册"跟着工程源码走，三路径自动一致。`ZEPHYR_EXTRA_MODULES` 是 Zephyr 3.4 前废弃名（本树仍兼容读取）。
已固化为 qsh-test-gen §1.5。

**101. `dbg_run.py` 的 `flash_once` 超时若用 `communicate(timeout=)` 收尾，会落到 `kill` 而非 `interrupt+detach` ⇒ 连接残留**（2026-09-20 记录 / **2026-09-20 已修**）
原 `projects/*/tests/scripts/dbg_run.py::flash_once`：`proc.communicate(timeout=run_secs)` → `TimeoutExpired`
→ 原意 `proc.stdin.write("\x03")` + `detach`，实际落进 `except: proc.kill()`。
- 根因：CPython `Popen.communicate()` 在 `input=None` 时**会 close stdin 并置 `self.stdin = None`**
  （实测抛 `ValueError: I/O operation on closed file`）⇒ **prime 轮**那条 gdb 是**被 kill 的**，
  违反 qsh-debug §2.3（kill 留连接残留：下次 `target remote` 能连但 `reset`/`load` 失效 ⇒
  "flash 输出正常但串口 0 行 / 只有 `\x00`"）。
- **影响面**：只有 prime 轮这条路径 —— capture 轮本就走 drain 线程 + 定时写 stdin，是对的。
- **修法（已落地，2026-09-20）**：prime 轮改为 **drain 线程持续排空 stdout + `proc.wait(timeout=…)`**，
  超时分支再 `stdin.write("\x03")` + `detach\nquit`（stdin 全程可写，`\x03` 才真发得出去）；
  23 份 live `dbg_run.py` 均已改并加注释"不能用 communicate()"。**残留**：非 live 的
  `projects/i3c_i2c_switch_test/tmp/backup_*/tests/scripts/dbg_run.py` 仍是旧写法（备份，非模板）。
- 纪律：**任何"超时后写 `\x03`+detach"的脚本都不得依赖 `communicate(timeout=)` 保留 stdin**。
- 关联：qsh-debug §2.3 · qsh-test-gen §1.5（模板硬要求）· ref-gen-errors。

**103. `Path.write_text()` 在 Windows 把整份文件的 LF 翻成 CRLF —— diff 从几行炸到几百行**（2026-09-20 登记）
归档/报告落盘若用 `Path.write_text()`（默认 `newline=None`），Python 会把文件中**所有** `\n`
翻成 `\r\n`（不只本次新写的那几行）⇒ 一个只改两行的脚本改动，`git diff` 显示整份文件全变。
**修法**：写文本一律 `open(..., "w", newline="")`（或 `write_bytes()`）。已落地于
`common/serial_archive.py`（`SPEC_REFERENCE.md` §6.4.7 硬约束 ④）。
**当场识别法**：diff 行数远大于改动行数 ⇒ 先疑行尾翻转，别急着逐行看。
- 详版（含实测与失败样例）：`debug-knowledge` 知识库 `common/write-text-newline-flip.md`。
- 关联：`SPEC_REFERENCE.md` §6.4.7。

**107. `set -e` 下"命令替换 + 事后查 `$?`"是死写法 —— 赋值那一步就终止脚本**（2026-09-21 登记；本体属 O-24 工作区改动，**未提交**，勿当已结案）
- 现象：`scripts/test_common.sh::warn_if_build_stale()` 的外层 `timeout ${STALE_SCAN_TIMEOUT_S}` 触发时，
  脚本不是"打印 `[WARN] …已跳过` + continue"，而是**整条 `test.sh` 当场退出 rc=124**；WARN 一行打不出来、
  `if [ "$rc" = "124" ]` 分支**不可达**。
- 根因：`set -e` 在各 `test.sh` 顶部（行号随工程不同）与 `scripts/test_common.sh:32` 都开着。bash 对"**仅赋值、末位是命令替换**"
  的简单命令**取命令替换的退出码**为整条命令的退出码 ⇒ `raw="$(timeout … find …)"` 在 find 超时
  （`timeout` rc=124）时自身即"失败命令" ⇒ `set -e` 在**赋值处**终止脚本，后面的 `rc=$?` 轮不到执行。
- 实测（真实脚本，非合成）：`cd projects/iopmp_test/tests/case_default && STALE_SCAN_TIMEOUT_S=0.001 bash test.sh -r`
  → 只输出 2 行加载横幅后 **rc=124**、无 WARN；同函数加 `set +e` 唯一变量对照 → 正常打印 WARN 并 continue。
  ⇒ "离线已验证超时分支正确跳过"**只在未开 `set -e` 时成立**。
- 判据：任何 `var=$(外部命令)` 后跟 `$?` 判断的代码，在带 `set -e` 的脚本里都要复核；修法 =
  `if ! raw="$(cmd)"; then …` 或 `raw="$(cmd)" || rc=$?`（本文件 `test_common.sh:328` 注释即此约定）。
- **同族第二种：`realpath`（无 `-e`）对不存在的末尾路径退 0 ⇒ `|| echo ""` 兜底永不触发**（G-TESTSH-REALPATH-OPTIONAL-OVERLAY，2026-10-26 实测）：GNU `realpath <不存在的文件>` **打印该路径并退 0**
  （`realpath -e` 才退 1）⇒ `X="$(realpath … 2>/dev/null || echo "")"` 的"文件不存在则给空值"是死写法，
  空期望变成把不存在的 `app.overlay` 传给 `-DDTC_OVERLAY_FILE`，构建在 DT 预处理阶段报
  `fatal error: …/app.overlay: No such file or directory`（形似源码/DT 缺失）。判据 =
  `realpath <不存在的文件>; echo $?` 退 0；修法 = `[ -f ]` 判定后赋值（空值时 `build_test`/
  `build_single_test` 不追加 `-D`），或 `realpath -e`。生成/校验规则 `qsh-test-gen` §1.5 /
  `qsh-test-validate` §1.7。
- 通法（跨硬件）：`debug-knowledge` common 域 `set-e-swallows-command-substitution-rc.md`；
  执行侧指针 `qsh-test-run` §4.2。
- 状态：本体属 **O-24 工作区改动（未提交）**；`set -e` 死代码的同批处置属 **O-25（已修 2026-09-21，忠实探针 A/B 验证：修前无 WARN 无标记行 rc=124 → 修后 WARN + 标记行 + rc=0）**。**代码未提交**。两处 `find` 现已改为 `raw="$(…)" || rc=$?`。
  本条**只沉淀判据，不代表已修 / 已验证结案**。

**108. "文档记已修" ≠ 代码里有 —— 未提交的工作区改动会被 `checkout`/`reset`/`west update` 静默冲掉，文档不跟着变**（2026-09-21 登记）
- 实例一：`projects/eth_test/tests/COVERAGE.md:200` 记 `phy_realtek_rtl8211f.c` 两处自旋已于
  2026-09-18 加 `k_timepoint` 超时（`PHY_RT_RTL8211F_RESET_TIMEOUT_MS = 1000`）。**2026-09-21 复核：
  该修复不在工作区、也不在任何提交里** —— 复核 `phy_realtek_rtl8211f.c:162/:174` 仍是原来的
  **无超时 `do…while`**；符号 `PHY_RT_RTL8211F_RESET_TIMEOUT_MS` 在全仓**只出现在文档里**
  （本条目 + `COVERAGE.md` + `DEFECT_ANALYSIS_2026-09-17.md` + `OPEN_ITEMS.md`），**任何 `.c/.h` 里都没有**。
  （注：任务书原话"全仓只存在于该 COVERAGE 文档中"**不准确** —— 另两份文档也有该符号，但不改变
  "源码里没有"这一结论。）
- 实例二：`OPEN_ITEMS O-16` 记的 `mdio_dwmac.c` 返回值修复同样不在树里。
- 根因：这些改动当时只在工作区、未提交 ⇒ 后续 `git checkout`/`reset`/`west update` **静默丢弃**；
  而文档（COVERAGE / OPEN_ITEMS）不跟着回退 ⇒ 看文档的人完全无从察觉，误当"已修"。
- **通法（引用任何"已修"结论前必做两步）**：① `git status --porcelain <file>`；② 在源码里
  **搜该修复的符号**（如上面那个宏名）—— 符号不存在 = 修复不存在。
- 现状参考：`zephyr` 仓库当前 `git status` 只有 7 处未提交改动，**驱动相关仅 `wdt_iwdg_ls.c`**
  （唯一幸存的一处）。
- 关联：**#88**（`--skip-build` 产物新鲜度）同族 —— 都是"看着像最新的东西其实不是"。

**109. 多工程同进程加载器只隔离了"工程脚本"、没隔离"工程辅助模块" ⇒ 裸名 import 跨工程串味，全量离线重放在半路整批断掉，却看起来像跑完了**（2026-09-22 实测）
- 现象：`python regression/replay.py --session reports/<会话> --l2-direct --freeze-time` 全量重放时
  **半路抛一个 `ImportError` 整批中止**，但**看起来像跑完了** —— 前面各 case 的 `[等价]` / `[差异]`
  行都正常打印，只有一条 Traceback；后半程 case **完全没被验证**（无任何"未跑"标记）。实测
  `51 个 case 只重放到第 38 个就断`（第 39 个起完全没跑）。
- 报错：`ImportError: cannot import name 'TEST_NAMES' from 'dump_results'
  (…/projects/mbedtls_test/tests/scripts/dump_results.py)`。
- 根因：重放在**同一进程**里依次加载多个工程；工程脚本用**裸名** import 自己的辅助模块
  （`from dump_results import TEST_NAMES`）。`load_project_module` 已用唯一模块名
  （`_replay_<project>`）隔离工程脚本**本身**，但**没隔离工程的辅助模块** ⇒ 首个 import 过
  `dump_results` 的工程（`mbedtls_test`，其模块只有 `unit_test_names`）把它缓存进 `sys.modules`，
  后到的工程（`otbn_selftest` / `otbn_test`）再 import 同名模块就**拿到上一个人的** ⇒ ImportError。
  与 `import` 补丁目标同族（G-RUN-1：`from X import Y` 绑定的是定义模块的属性，不是调用模块的）。
- **教训（可复用通法）**：**多工程同进程加载器必须隔离"工程本地模块"，不只隔离工程脚本本身** ——
  凡是模块 `__file__` 落在本仓 `projects/` 之下的，加载下一个工程前都要从 `sys.modules` 清掉；
  `common/` 下的**共享模块不动**（本就全局共享、无同名冲突）。判据按 `__file__` 归属，不按模块名。
- 已修（2026-09-22）：新增 `regression/replay.py::_drop_project_local_modules()`，在
  `load_project_module()` 开头调用（清 `sys.modules` 中 `__file__` 位于 `<repo>/projects/` 之下的条目）。
  **修前后全文重放对比**：修前 `重放 38（半路崩）` → 修后 `完成：重放 51 / 与归档逐字节相同 12 / 跳过 0`。
- 关联：全量重放的判定中性证据见 `SPEC_REFERENCE.md` §6.4.10；重放入口/用法见 `qsh-test-compare` §4。

**161. 脚本里 `subprocess.run(["bash", …])` 在 Windows 上解析到 WSL bash ⇒ `west: command not found`、`rc=127`，脚本"什么都没跑"**（G-SUBPROC-BASH-RESOLVES-WSL，2026-11-05 实测）
- **现象**：Python 编排脚本用裸名 `"bash"` 调 `test.sh`，立即 `rc=127`，stderr 只有
  `west: command not found`；看起来像"工程构建失败"，实则**命令被送进了另一个解释器**。
- **根因**：Windows 上 `CreateProcess` **先搜 System32 再搜 PATH** ⇒ 裸 `"bash"` 命中
  `C:\Windows\System32\bash.exe`（WSL），cwd 被映射成 `/mnt/d/...`，WSL 里没有 west 工具链。
  `common/acquire.py::find_git_bash()` 的 docstring 已写明该机制，三种实现（`fixed` / `filtered` /
  `env_first`）只有后两者过滤 `system32` / `windowsapps`。
- **判据（双向）**：① `rc=127` **且** stderr 含 `west: command not found` ⇒ 命中；
  ② 让该解释器自报 cwd（`bash -c 'pwd'`）：**WSL 给 `/mnt/d/...`，Git Bash 给 `/d/...`**
  （本机实测：裸 `bash` → `/mnt/d/zephyr4_0`，`find_git_bash("filtered")` → `/d/zephyr4_0`）
  ⇒ 看 `/mnt/` 前缀即定性。**反例（防误报）**：rc 正常且 cwd 是 `/d/...`；
  `west: command not found` **单独**不足 —— 工具链真缺 west 也是同一句，必须配 `/mnt/` 形路径一起判。
  注意别拿"`pwd` 是不是 `D:/...`"当判据：Git Bash 的 `pwd` 本身也是 `/d/...` 形（要 `pwd -W` 才给 `D:/`）。
- **修法**：脚本内调 `test.sh` 一律用 `common/acquire.py::find_git_bash("filtered")` 返回的**绝对路径**
  （与烧录/GDB 同一解析点）；不要写裸 `"bash"`，也不要脚本各自 `shutil.which("bash")`
  （同样会把 System32 的 WSL 排前面）。存量 `run_test.py` 已是 `filtered`（i2c_pure / i3c_dualcore /
  i3c_i2c_switch / otbn_delegation / perf_test），新脚本照抄。
- **落点**：`qsh-test-run` §4.1 · `debug-knowledge` common 域 `subprocess-bash-resolves-wsl.md`。

---

## 环境与并发

**30. 共享树被其他会话修改**
构建失败先查是否共享源 API 变更；他人工作流正在动的共享源不碰。
硬件串扰：完成标记只认本固件 ZT_BOOT 已见的端口。
- **采集窗口内改源但不重建**（2026-10-23，G-CONCURRENT-SOURCE-EDIT-MIDRUN）：源 mtime 晚于镜像
  ⇒ **源码/注释比镜像新**，读源码解释本轮现象会把镜像里没有的改动当成行为。报告同记
  「产物 mtime + md5」与「被测源 mtime」；关键特性用 `grep -a "<字符串>" <elf>` 核镜像；
  结论只对记录的 md5 负责。详见 `qsh-test-run` §1 / `runner-qsh-routing.md` §3.1。
- **同源重建 md5 变 = 共享树漂移，不是被测源变/回归**（2026-11-03，G-SHARED-TREE-DRIFT-MD5）：
  `-p always` 只清 build 目录、共享源树照旧参与构建。两次全量重建（integrated `src_manifest` 180 文件
  逐字节相同、bin 大小相同 339968 / 262400 B）md5 不同，因 `zephyr/` 在 `crypto_clocks` 分支上被并发改
  （HEAD `9218aad5988` + 9 个未提交修改、62 文件 mtime 晚于上轮构建）。判据/纪律见 `qsh-test-run` §1、
  `qsh-test-compare` §5 第 21 条；证据 `integrated/runs/2026-11-03-prot-baseline/`。
- **用例改名/删除未同步解析表 ⇒ 假 MISSING**（2026-11-05，G-ITEST-CASE-RENAME-MIDRUN）：跑批途中另一
  会话把 `write_delay_read_16/len` 整体改名 `write_dummy_read_16/len`（源 mtime 11:20:57，晚于 round1
  产物 11:17:44、早于 round2 产物 11:22:49）⇒ round2 编入新名，而 `run_test.py::TEST_NAMES` 仍旧名，
  旧名判 **MISSING**、固件实际 **34/35 PASS**。三条判据 = 源 mtime 晚于首轮产物 + `SUMMARY` 名单与
  `TEST_NAMES` 按名取差集非空 + "34/35 却出现 2 项 MISSING"；处置 = 改名/删除必须在**同一批**更新
  `TEST_NAMES` 与 `COVERAGE.md`，复测前按名核对。详见 **#167**、`qsh-test-run` §1 第 25 条、
  `qsh-test-compare` §2。

**32. i3c WDR 时序项间歇性 critical 异常**
约 1 case/轮，复跑即恢复。基线容忍 ≤1 case；驱动侧 `scl-overhead-ns` 工作流跟进。
- **2026-10-27 增补（读数值口径，非新缺陷）**：`critical_delay_ns` 是"**最后一个读满档 × 50 ns**"
  的 max 折叠，**不是**窗口下沿。欠载散布整段时它会贴近扫描上限（合并集 itest_all 两轮各 256 档：
  欠载 183 / 186 档、首短档 1 / 2、末读满档 253 / 255 ⇒ 两档相距 252 / 253）。判"是否本项"先数
  欠载档**分布**——独立集 7 个基线的两档间隔 4~19 档、前半段欠载 0~12 档、孤立短档 0~5；
  跨轮 critical 差 2 档、短档差 3 个都属噪声，不得当趋势。机制/判据
  `debug-knowledge` zephyr 域 `scan-critical-value-is-max-fold-not-boundary.md`；归因口径
  `qsh-test-compare` §4.1。**本条不改变**上句对独立集 i3c 跑批的容忍政策。
- **2026-10-27 另一形貌（整段卡死，非数值异常）**：重烧后首次 `itest run i3c_controller` 在
  `write_delay_read_len` **>3 min 零字节、`Ctrl-C`/`CR` 无回显**，同镜像整片重烧后重跑 **8.2 s 通过**
  ⇒ 同属"偶发、该轮作废、不判回归"；形貌/判据/证据见 `qsh-test-run` §5
  （G-ITEST-I3C-WDRLEN-ONE-OFF-HANG）。
- **2026-10-29 增补（该 hang 已不是偶发；且"修复后不复现"未证明修复生效）**：
  ① **非偶发**：同一块板、同一 i3c 用例源，`itest run i3c_controller` **5/5 卡在 `write_delay_read_len`**
  （含 `run all` 内几轮），而旧产物对（`artifacts/2026-10-28/{cpu1,cpu2}.bin`）**2.9 s 35/35 PASS**、
  更早 02:19 构建在同一 `run all` 里也 35/35 ⇒ **cpu2 BIN 与通过轮逐字节相同，唯一变量是 cpu1**；
  `-p always` 全量重建成逐字节相同 BIN ⇒ 排除增量链接产物。两处改动（`itest_shell.c`/`itest_run.c`）
  对 I3C 路径无语义作用，可疑机制是**代码布局/取指时序位移**（同族 G-ITEST-TARGET-XIP-VS-SRAM）
  ⇒ **归因未定**，别写成驱动回归；"整片重烧后即过"这条旧处置**不再成立**。详见 `qsh-test-run`
  `ref-run-traps.md`（G-ITEST-I3C-WDRLEN-NOT-ONE-OFF）。
  ② **RXFNEF 泄漏修复的验证边界**：驱动两处改动（`ls_i3c_isr()` RX 分支在 `msg_state != LS_I3C_MSG`
  时循环读 RDR 排空；`ls_i3c_xfer_reset()` 4 个 while 加超时）已确认在**两个**镜像里（cpu1
  `0x8030f2e..0x8030f46`、cpu2 `0x1001d398..0x1001d3b0`）；22 轮 `itest run i3c_controller` + `run all`
  + `run safe`：cpu1 **从未**进入 `__soc_handle_all_irqs` 重放、最长 11.1 s、崩溃点采样均为
  `arch_cpu_idle` ⇒ 整核焊死不再复现。**但全会话 0 条 `ls_i3c_log_err_type()` 的 `LOG_ERR`、也无
  `CTRL_STEP: WDR_LEN … ret=` 行 ⇒ `LS_I3C_MSG_ERR` 分支没有被证明走到**，
  因此"修复起效"与"本轮没触发该 bug"在证据上**无法区分** ⇒ 结论只能写"**本轮未复现**"
  （判据见 `qsh-test-run` §1 G-FIX-NO-REPRO-NOT-PROOF）。要证明错误分支被覆盖，需驱动侧提供
  可在不改代码前提下观测的信号（该日志之外的状态计数）。同一镜像上 16 B 边界 flaky 仍在
  （`write_stop_read_32` / `big_256`），与本修复无关。
  ③ **2026-11-05 更新：整核焊死的根因已定位并修复（见 #166）** —— 错误后留下"RX FIFO 空 + `RXFNE`
  电平中断仍置位"，ISR 无法清源 ⇒ IRQ 反复重派饿死调度/tick/看门狗。修复 = 有界排空
  `LS_I3C_RX_DRAIN_MAX=64` + `ls_i3c_recover_rx_stuck()`；修复后 fresh boot 单次 `itest run all`
  73.2 s 无挂死。**上文②的"只能写本轮未复现"仍是判据纪律**，本次验证边界见 #166。

**37. 共享树 dtsi 节点 label 改名 + 构建缓存掩盖**（2026-09-04）
共享树 SoC dtsi 节点 label 改名（如 lsqsh GPIO `gpio0`→`gpioa`）后，810 全部引用旧 label 的
overlay 报 `undefined node label`；但 `-p auto` 的旧 build 缓存不触发重配 → 部分 case 用陈旧固件
"假通过"，部分报构建错，失败模式割裂难定位。
处理：① 全量构建失败先 diff 共享树 dtsi label（`grep -n "gpio" zephyr/dts/riscv/linkedsemi/*.dtsi`）；
② 适配一律改公共层（复用收敛 §6.1.9），GPIO 使能块唯一来源 `common/gpio_toggle.dtsi`；
③ 固件类 overlay 适配后删全部 build 目录再回归，不信缓存。
同类迁移断裂信号：双核 case 串口全静默但 mem 兜底全 PASS → 查 cpu2 `zephyr,console` 是否被
`cpu2_console_uart5.overlay` 注入（`build/controller/zephyr/zephyr.dts` 应见 `console = &uart5`）。

**104. run_test.py allocate_session_dir 缺 date_str 参数**（2026-09-07）
- 现象：`TypeError: allocate_session_dir() missing 1 required positional argument: 'date_str'`
- 根因：新工程 run_test.py 生成时漏传 date_str
- 修复：`date_str = datetime.now().strftime("%Y-%m-%d"); session = allocate_session_dir(REPORTS_ROOT, date_str)`
- ⚠️ **2026-09-21 改号**：原为 `#38`，与"固件与构建"组的 `#38`（新工程脚本漏按住 cpu2）**撞号**；该组有 7 处外部引用，故不动，本条续编为 **#104**。

**105. DebugServer/CKLink 被残留 GDB 进程占用**（2026-09-07）
- 现象：`ERROR: Your CKLINK may be used by other program`
- 根因：测试中断后 GDB 进程未退出，持有 CKLink 连接
- 修复：`wmic process where "name='riscv64-unknown-elf-gdb.exe'" delete`
- ⚠️ **2026-09-21 改号**：原为 `#39`（撞号），续编为 **#105**。

**106. 串口被残留 Python 进程占用**（2026-09-07）
- 现象：`PermissionError(13, '拒绝访问')`
- 根因：测试中断后 Python 进程未退出，占用串口
- 修复：先按精确 **PID** 杀使用该串口的那个进程（`tasklist | grep python` 取 PID →
  `taskkill //F //PID <pid>`）。**禁用 `//IM python.exe` / `wmic ... name='python.exe' delete`
  之类按名字杀**——west/ninja/run_test.py 本体都是 python 进程，会连坐自杀（详见 #62）。
- **2026-10-27 增补：持有者不一定在进程表里**（G-SERIAL-HELD-BY-VSCODE-TERMINAL）。VS Code 串口页签
  （扩展 `awsxxf.serialterminal`）由 `Code.exe` 的 extension host 持有，`tasklist` 看不到 python/串口工具。
  判据与处置（扩展日志路径、悬空 open 边界、关页签而非杀 VSCode）见 `qsh-debug`
  `ref-self-heal.md` §1 项 4；速查 `qsh-debug` §7。`Get-CimInstance Win32_SerialPort` 在占用期间
  可能**漏列**该口 ⇒ 不得据枚举判"该口不存在"。
- ⚠️ **2026-09-21 改号**：原为 `#40`（撞号），续编为 **#106**。

**41. 新工程固件加载成功但串口无输出**（2026-09-07，待解决）
- 现象：固件加载正常（Transfer rate: 41 KB/sec），GDB 断点可达 zt_init/test_main，但串口 COM10 无任何输出
- 影响：adc/dma/flash/wdt/iopmp 等新工程均受影响
- 排查方向：uart1 初始化、时钟配置、overlay 配置

**42. 双核 run_test.py 串口捕获用 readline() 阻塞**（2026-09-07）
- 现象：mbox 测试固件加载成功但串口捕获 0 行（readline 等待 \n 超时）
- 根因：shell prompt `uart:~$ ` 与固件输出交错，readline() 无法完成单行读取
- 修复：SerialCapture._run() 用 `read(4096)` 替代 `readline()`（原始字节流不依赖行结构）

**43. 双核 test.sh 用 build_single_test 选错板**（2026-09-07）
- 现象：mbox cpu1 target 固件 entry=0x10000000（1os cpu1）而不是 0x100c0000（2os cpu1）
- 根因：`build_single_test` 硬编码 `SINGLE_BOARD=lsqsh_evb@1os/lsqsh/cpu1`，双核工程应用 `build_test`
- 修复：mbox test.sh 改用 `build_test`（_detect_board 自动识别 2os cpu1/cpu2）

**44. mbox overlay 用旧格式（3 cell + tx/rx names）**（2026-09-07）
- 现象：mbox 驱动报错 `msg size error, msg size: 64, mtu: 16`
- 根因：驱动改版后 mboxes 用 5 cell `<&mbox ch tx_w tx_d rx_w rx_d>` + `mbox-names="mbox"`，但测试 overlay 还是旧的 3 cell 格式
- 修复：改 overlay 为新格式，width 16/8 → 64（容纳64字节测试消息）

**45. mbox firmware 用 MBOX_DT_SPEC_GET(node, rx/tx) 分 tx/rx spec**（2026-09-07）
- 现象：新驱动改版后 mboxes 单 phandle，不再分 tx/rx
- 修复：固件改用单一 `MBOX_DT_SPEC_GET(node, mbox)`，同一 spec 用于 send 和 receive

**46. sec_iwdg 复位类型是 HART 复位（SEC_IWDT_HART_RESET=6）不是 FULL RESET（2026-09-07）**
- 现象：WDT 破坏性测试期望 reset_reason==SYS_IWDT_FULL_RESET(4)，实际得到 SEC_IWDT_HART_RESET(6)
- 根因：sec_iwdg 配 `WDT_FLAG_RESET_CPU_CORE`（=1，唯一被 sec_iwdg 匹配的 flag）→ 触发 HART 复位（只复位 cpu core），不是 full system reset
- soc_reset.h 枚举：SYS_IWDT_FULL_RESET=4（sys_iwdg full）、SEC_IWDT_HART_RESET=6（sec_iwdg hart）
- 修复：破坏性测试期望值用 SEC_IWDT_HART_RESET

**47. WDT flash boot 测试的完整软件流程（2026-09-07）**
```
1. 构建（普通 2os 固件，非 XIP）：west build -b lsqsh_evb@2os/lsqsh/cpu1 -DWDT_DESTRUCTIVE_RESET=y
2. 烧录含 bootram 头的 bin：zephyr_flash_bram_xip_*@0x08000000（非 zephyr.bin！zephyr.bin 无引导头 bootrom 不认）
3. 启动 DebugServer → GDB 清 noinit（test_phase 等）→ 杀 DebugServer
4. flash_program --reset-and-run 触发（固件已在 flash，重烧一次触发复位）
5. 全程无外部干预，WDT 自动复位 → PHASE 1 读 reset_reason
```
- 关键：烧录 flash 需独占 CKLink（先杀 DebugServer/CSKYFlashProgramer）；GDB 连接会 halt CPU，WDT_OPT_PAUSE_HALTED_BY_DBG 使 WDT 在 halt 时暂停，所以复位触发必须用 flash_program 硬复位（ConnectType=1 不 halt）

**48. flash 引导测试要烧 zephyr_flash_bram_*.bin 不是 zephyr.bin（2026-09-07）**
- 现象：烧 zephyr.bin 到 0x08000000 后 bootrom 不引导（PC 停在 0x1000000 bootrom，无固件输出）
- 根因：zephyr.bin 是裸应用，无 bootrom 引导头；zephyr_flash_bram_*.bin 含 0x0 引导头 + 应用（bootrom 按头信息加载）
- 修复：flash boot 烧 zephyr_flash_bram_xip_lsqsh_evb_2os_lsqsh_cpu1.bin@0x08000000

**49. GDB reset/detach 会 halt CPU 阻止 bootrom 从 flash 引导（2026-09-07）**
- 现象：GDB `reset` + `detach` 后 PC 停在 0x1000000（bootrom），固件不启动
- 根因：GDB 连接 halt CPU，detach 不清除 halt；bootrom 无法继续执行
- 修复：需要 flash_program 硬复位（--reset-and-run）触发，不 halt CPU；或用户断电重启

**75. 单核加载流程写 `APP_CPU_SRST=2`（保持 cpu2 复位）⇒ `is_app_cpu_running()` 返回 true ⇒ 带该守卫的驱动 API 全部 `-EBUSY`**（2026-09-17）
> ⚠️ **更正批注（2026-09-18 硬件验证批次 2 实测；证据来源：`tmp/hw2/` 日志）——本条前提未获实测支持**
> **证据可得性（2026-09-24）**：`tmp/hw2/`（含 `emmc_fresh_raw.log`）**已随 2026-09-24 的 `tmp/` 清理移除**，
> 外部不可回溯；下文数值均已**内联**，结论以**本批注正文**为准。被引作反证的三份历史报告
> **亦不在本仓**（从未提交、无法从 git 恢复）⇒ 引用本条时**不得再向外指路**。
> - **寄存器实测（GDB 与固件自读，两路一致）**：`reset` 后 `x/1xw 0x4002200c` = `0x0`；
>   `set {int}0x4002200c = 2` 之后**回读 = `0x0`**（**并非 `>0`**）；写 `1` 后回读 = `0x3`，
>   **且写 1 会触发 bootrom 级重启**（写 1 = **释放**，释放后核从 bootrom 起 ⇒ 该输出属正常，见下方措辞更正）。
> - **固件侧**：emmc `case_block_driver` 用当前源码重新构建后，10 项带 `EMMC_SKIP_IF_GUARDED`
>   的用例 **SKIP 计数 = 0**，`disk_access_init=0`、读写 PASS ⇒ `is_app_cpu_running()` 为假
>   ⇒ **守卫未生效**。（原始日志 `tmp/hw2/emmc_fresh_raw.log`（**已随 2026-09-24 `tmp/` 清理移除**）：`[emmc_block_data] pass=7
>   fail=0 skip=0 total=7`、`[zz_emmc_block_edge] skip=0`，两套件 `skip` 均为 0。）
> - ⇒ 下文"写 2 ⇒ `>0` ⇒ 守卫误判 ⇒ API 全 `-EBUSY`"的因果链**基于 SDK 注释（`app_cpu_reset`
>   语义），未获实测支持**；此前"10 项 SKIP"的观测**未留下任何日志证据**（全树 grep 无
>   `app_cpu_srst=0x` 记录）。
> - **历史报告反证（2026-09-19 复核归档）**：三份
>   `emmc_test_case_block_driver/emmc_test_report.md` 均记为
>   **`FAIL (8/10)`** —— 10 项**全部有结果**、8 PASS 2 FAIL、**`grep -c SKIP` = 0**（零 SKIP）。
>   两项 FAIL 分别是 `request_mutex_not_leaked`（修复前的 mutex 泄漏，`:441 jret is non-zero`）
>   与 `set_io_clock_out_of_range_not_silent`（那个**预期就该 FAIL** 的未修缺陷）。
>   ⇒ **eMMC 读写通路当时确实被跑到并被真正判定**。"`emmc_test` 12 项里 10 项 SKIP、默认回归下
>   eMMC 通路没被测"的说法**从未被观测到**（该项数 10 系 `emmc_app_cpu_guard` 套件缺
>   `ZTEST_SUITE` 声明所致，另见 #96，与守卫无关）。
> - **本条目保留**（登记的机制疑点仍有价值），但读者**不得当作已证事实**引用。**本更正不反推
>   "反之如何"**——写 1 触发 bootrom 重启这一事实照实登记。
> - ⚠️ **措辞更正（2026-09-19）**：上句原文曾写"其语义与 SDK 注释的'释放'**指向相反**"，
>   **该解释错误**。`platform.h:126-129`（写 2 = reset）/ `:152-156`（写 1 = release）——
>   **写 1 = 释放复位**；释放后核从 **bootrom 起**（正常启动路径）⇒ 串口打 OTP dump / `Flash Boot...`，
>   与注释『写 1 = 释放』**一致，不矛盾**。写 1 回读 `0x3`（`>0`）与"释放 ⇒ 在跑"亦自洽；
>   bootrom 输出落在 COM16 可由 #38 的 vuart 代理解释。**实测现象照实保留，解释以本条为准。**
> - **未决项（待父会话裁定）**：写 2 究竟是"保持复位"还是"释放"？**勿据本条改 `scripts/` 加载脚本**。
810 的单核加载流程在 `reset` 前写 `set {int}0x4002200c = 2`（`scripts/test_common.sh` + 各工程
`dbg_run.py`/`run_test.py`，见 #38）——本意是"按住 cpu2 防其自启劫持 uart1"。但该寄存器
`APP_CPU_SRST`（0x4002200c）**按 SDK 注释**是 **W1S 语义**：**写 2 = 保持复位、写 1 = 释放、写 0 无效**
（⚠️ **2026-09-18 实测未复现**：写 2 回读 `0x0`、写 1 回读 `0x3` 且触发 bootrom 重启——见上方更正批注）；
而驱动侧运行态守卫的判据是 `is_app_cpu_running() = (SYSC_SEC_CPU->APP_CPU_SRST > 0)`
（`modules/hal/linkedsemi/soc/rv32/qsh/include/platform.h:180-183`）——**"CPU 被按住"也满足 `>0`** ⇒ 返回 **true**。
- 后果：凡带该守卫的驱动（`zephyr/drivers/sdhc/sdhci-of-linkedsemi.c` 的 6 处 API 入口
  :189-194 / :219-224 / :304-309 / :319-324 / :415-420 / :886-891；其他 AMP 外设同型），
  **在默认单核加载环境下 API 全部早退 `-EBUSY`** → 通路整条静默不可用（eMMC 表现为 `sd_init`
  第一步 `sdhc_get_host_props` 即失败）。**⚠️ 此后果按上述推论；2026-09-18 emmc 实测未观察到**
  （SKIP=0、`disk_access_init=0`、读写 PASS），见上方更正批注。
- 迷惑性：用例全 FAIL / 串口无有效输出，**极易被误判成硬件或固件问题**。
- 做测试前先确认：被测驱动**是否有 `is_app_cpu_running()`/双核运行态守卫**；有则先核 `APP_CPU_SRST`
  的**实测回读值**（**语义待裁定**：SDK 注释称写 2 保持复位，2026-09-18 实测写 2 回读 `0x0`、
  写 1 回读 `0x3` 且触发 bootrom 重启，见上方更正批注）。用例可裸读 `SYSC_SEC_CPU->APP_CPU_SRST`
  （`#include <reg_sysc_sec_cpu.h>`）断言"`>0` ⇒ API 应 `-EBUSY`；`==0` ⇒ API 应成功"
  （**该判据建立在未证的因果链上，属待裁定项**，勿据此判"API 坏"），
  其余功能用例在 `>0` 时 `ztest_test_skip()` 并把原因打进 INFO。
- **若要在 1os 下真正跑通，需加载脚本写 1（释放）**——与"按住 cpu2 防串扰"冲突，属**需裁定**项
  （勿自行改 `scripts/`）。**⚠️ 2026-09-18 实测补充**：写 1 后回读 = `0x3` 且**触发 bootrom 级
  重启**（OTP dump + `Flash Boot...`）。⚠️ **解释更正（2026-09-19）**：这**不是**"与释放语义相反"——
  写 1 = **释放复位**（`platform.h:152-156`），释放后核从 **bootrom 起**属正常启动路径，故见 bootrom
  输出，**与注释一致**。该修法与"按住 cpu2 防串扰"的冲突仍在（释放正是用户需求#7 要防的串扰源），
  但"语义指向相反"**不成立**，勿再据此论证。
- 已固化为 qsh-debug §7 速查 + qsh-test-gen §1.0。

**115. 构建 FAILED 报在"你没改过"的文件里 ⇒ 先查工作区是否有 HEAD 之外的游离损坏，别按"自己的改动引发回归"排查**（2026-09-23 实测）

- 现象：改了某模块（本轮 = DMA）后构建 **BUILD FAILED**，但报错出现在**另一个模块**的文件——
  本轮是 `zephyr/include/zephyr/drivers/i3c/target_device.h` 报
  `error: expected expression before 'return'`（它被 i3c 驱动链引入 ⇒ 任何含 i3c 的固件都编不过）。
- 根因：该头文件在**工作区**被意外编辑（`if (...) {++`，一个游离的 `++` 紧随 `{`），
  与 HEAD 的**唯一**差异就是这一处（**未提交**，mtime 为当天）⇒ 表现为"改 A 却在 B 报错"。
- ⚠️ **报错行未必是损坏行**：本轮报错在 `:259`，真正的损坏在 `:258`。别只盯着报错那行找原因。
- **判据 / 纪律**：构建失败落在**你没碰过**的文件里 ⇒ **先 `git -C <该文件所属仓库> diff -- <file>`
  核对是不是 HEAD 之外的游离改动**（含别的会话的残留、误编辑、上游未合入的冲突残留），
  **不要先按"自己的改动引发回归"排查**。本仓库是多模块（`zephyr/` 等各自独立 git）+ 多会话共享树、
  工作区长期含大量**未提交**改动 ⇒ 这个排查面必然存在，不是偶发。
- **处置（按破坏性从低到高，逐级尝试，**先试低的**）**：
  1. **能局部修就局部修** —— 若漂移是**小而明确**的损坏（本轮 = 一个游离的 `++`），
     直接删掉那一处即可解除阻塞。**这是唯一不丢任何内容的做法，应作为首选。**
  2. **必须整体还原时，先保全再还原** —— `git checkout -- <file>` **不可恢复**
     （内容若从未 `git add` 过就再也找不回来）。在**多会话共享树**里，"来源不明的漂移"
     完全可能是**别的会话正在进行的编辑**。故还原前先把原文件**另存一份**，
     或用 `git stash push -- <file>`（可恢复），再还原。
  3. **拿不准就问** —— 该文件不属于你的写域、或你不清楚它为何漂移时，
     **报告并询问**比直接还原安全。**本项记录的事故形态本身就是"未经确认即还原"。**
- ⚠️ **不要照搬探针清理纪律（qsh-debug §8）**：那边清的是**你自己**产生的探针产物，
  这里动的是**来源不明**的漂移 —— **动作相同，风险不同**。
- 关联：**#30**（共享树被其他会话修改；构建失败先查共享源）同族；**#108** 是其镜像方向
  （**自己的**未提交改动被 `checkout`/`reset`/`west update` 静默**冲掉**）。
  ⚠️ **本项与 #108 合起来才是完整教训**：在共享树里 `git checkout --` / `reset` **两个方向都会伤人** ——
  既会冲掉自己的未提交改动（#108），也会冲掉别人的（本项）。
  **凡"还原到 HEAD"的动作，先问一句：被丢弃的内容有备份吗？** 已固化 qsh-test-run §6。

---

## i3c 切换 / CCC 恢复域（i3c_i2c_switch_test，2026-09-09）

**51. 广播 CCC NACK 后 controller 错误残留 → 后续 CCC 卡死（已修，有常驻回归项）**
广播 RSTACT whole 遇 target 切 I2C（不响应广播）会 NACK；此前 controller 错误残留（EVR BUSY/FCF/ERRF 等）
使后续 CCC 卡死/失败。修复集中在 `zephyr/drivers/i3c/i3c_linkedsemi.c`：
- `ls_i3c_xfer_reset` 加固 = 统一清理口：等 BUSY 清（超时软复位 master）→ while 清 FCF/ERRF/RXTGTEND 残留
  （带超时）→ flush RX/TX/Control FIFO → Status FIFO flush 移最后；
- `ls_i3c_do_ccc`：RequestTransfer(TSFSET) 后等 CFNFF 再填 CR 控制字（超时报错）；
- `ls_i3c_do_daa` 收尾 / `out_ccc_stop`：精简显式清标志（统一交 xfer_reset）。
EVR bit12=BUSY 定义（`I3C_EVR_BUSY_MASK/POS` / `I3C_EVR_BUSY` / `LL_I3C_IsActiveFlag_BUSY`）同步进
zephyr 与 HAL 两份寄存器头。
**回归保护** = i3c_i2c_switch_test 第 11 项 `broadcast_nack_recovery`：'N' 让 target 临时切 I2C → 首帧
RSTACT whole 预期 NACK → 切回后 RSTACT peripheral / RSTDAA 应正常 → 帧末 EVR BUSY=0。改动该恢复路径必跑。

**52. switch 二次 DAA 回归未解（I2C→I3C 切回后 re-DAA 失败；首轮 i3c_baseline DAA 正常）**
- 2026-09-09 两次回归复现：switch_i2c_to_i3c / switch_stress 仍 FAIL；仅 I2C→I3C 切换后的二次 DAA 场景失败，
  i3c_baseline 首轮 DAA 一直 PASS。
- **已排除**：do_daa 收尾精简非根因（回退显式清标志后仍 FAIL）。
- 排查方向：target 侧 I2C6 占用期间 TX FIFO 残留（切回 I3C 时 flush TX + prefill 是否到位）、
  控制器侧切换后总线/中断残留；TGT broadcast NOT_RUN（'B'/'E' 是否到达 target）待查。
- **判据注意**：end-of-run 立即 mem 兜底读数可能抓到未稳定状态（曾误报 TGT 全 FAIL），数分钟后稳定 RAM
  快照才一致；本域判据以 CTRL（DAA/读回发起方）稳定槽为准，读数冲突复读确认。

**53. mem 兜底 reason 槽真空：写入(枚举序 legacy 手动记账) vs 读取(链接序 glue 自动记账) 可能错位（根因待证）**
- 现象：FAIL 时 `ctrl_fail_reason`（vsnprintk，kernel API）有值，但 dump_results 按链接序 x/s 读
  `test_reasons[id]`（char[96]）全空，dump reasons 永远空串。
- 代码事实：i3c_i2c_switch 控制器仍 **legacy 手动记账**（`ctrl_test_end` 显式 `tr_record(枚举 id,...)`），与
  §6.1.5/glue 的**链接序自动记账**是两套下标约定并存 → dump(链接序) 与写入(枚举序) 槽位可能对不上；
  不是所有 FAIL 都进得了 dump 读的那个槽。
- 两个待证假设：① 写/读槽位错位（枚举序≠链接序，最可能）；② `tr_record` 内 libc `vsnprintf`
  （test_results.c）在 minimal libc 下空实现（CONFIG_NEWLIB_LIBC=n）。
- 验证：gdb 同时读 `test_reasons[枚举id]` 与 `[链接id]` 两位置对比；确认前别先入为主怪 vsnprintf。
  判 FAIL 的 reason 以串口 zassert printk / 探针为准，勿依赖 mem reason。

**54. pinmux 双状态切换：I3C 引脚缺 `drive-push-pull` → 切回后开漏位残留，read 失效（2026-09-14，根因已定）**
- 现象：I2C→I3C 切回后私有 read `ret=0 n=0`、GETBCR NACK；写正常；拔掉总线让 I3C5 独自切 pinmux 仍失败
  （纯寄存器残留，与总线毛刺无关）；切不相干的 i3c6 pinmux 不影响（排除系统性副作用）。
- 根因：I3C 引脚节点（`i3c5_scl_pj10`/`i3c5_sda_pj11`）**缺 `drive-push-pull`**。`pinctrl_configure_pin`
  里 `if(drive_open_drain) io_cfg_opendrain()` / `if(drive_push_pull) io_cfg_pushpull()` 是互斥分支；
  切 I2C 时 I2C5 引脚带 `drive-open-drain` 置了 `PMUJ_OD`（`IO_CFG[9].OD_FIR`，0x4006f2b8）的 bit(16+10)/bit(16+11)，
  切回 I3C 时 i3c5 引脚无 `drive-push-pull` → 分支不执行 → 开漏位不清理，SCL/SDA 卡在开漏。
- 实测：`PMUJ_OD` pre=`0x03000000`（PJ10/11 推挽）→ post=`0x0f000000`（PJ10/11 开漏残留）。
- 为什么"只有整板 load 能恢复、模块 CRG 复位救不活"：`OD_FIR` 在 **PMU 电源域**（reg_map 注释
  "power 域！模块复位不触碰"），I3C 模块 SRST3 复位不动它；只有全芯片复位把 PMU 一起复位回默认推挽。
  此前据此误判为"硅级 erratum"，实为配置遗漏。
- 复位默认 = 推挽（OD_FIR bit 清零），所以上电首次 I3C 正常；只有切换后泄漏。
- 修复：i3c5 引脚节点补 `drive-push-pull;`（sim 工程 `cpu0_i3c_controller/app.overlay`）。
  **target 侧同样隐患**：i3c_i2c_switch_test 的 i3c6（PJ08/09）也缺 `drive-push-pull`，回归时须同步补。
- 防再犯：pinctrl 双状态（尤其外设复用同一组线 I3C/I2C 切换）时，**每个状态都必须显式声明完整电气
  属性**（`drive-push-pull`/`drive-open-drain`/上下拉），否则上一次 apply 的电平配置会泄漏到下一次；
  且 PMU 域 pad 配置模块复位清不掉，只有全芯片复位才还原——排查"切回后失效"优先扫 PMU 域寄存器。

**98. `i3c_i2c_switch_test` 的 CTRL 串口同一轮出现 `PROJECT EXECUTION FAILED` 与 `SUCCESSFUL`（前半已定论）；RAM 侧 `ctrl_failed=1` 而 `ctrl_fail_reason` 为空（后半：2026-09-21 拿到 cpu2 手段后**不可复现**，改判"观测口径可疑"）**（2026-09-19）
`case_switch_core` 的 COM18 原始行里两个相反的完成标记**并存**（`parse_ztest` 取最后一条 ⇒ 报告显示 SUCCESSFUL）；
同轮 GDB 读 RAM：`ctrl_failed = 1`、`ctrl_fail_reason = ""`（空）、`test_results[10] = TR_FAIL`
（`broadcast_nack_recovery`），TGT 同槽 = `TR_NOT_RUN`。r1/r2/r3 **三次复现**。

**前半 —— 双标记来源已定论（2026-09-19）**：Zephyr ztest 提供**强 `main()`**
（`zephyr/subsys/testsuite/ztest/src/ztest.c:1458`）：`z_init_mock(); test_main(); end_report();
flush_log(); LOG_PANIC();`，其中 `end_report()` → `TC_END_REPORT` → `PRINT_LINE`（67 个 `=`）+
`PROJECT EXECUTION SUCCESSFUL`。而 app 的 `test_main()` 末尾**也**自打一条标记
（ctrl `i3c_i2c_controller_test.c:663` 依 `ctrl_failed`；tgt `main.c:49` 依 `any_fail`）。
switch 固件**从不调 `ztest_run_all`** ⇒ ztest `test_status` 恒 0 ⇒ `end_report()` **恒打 SUCCESSFUL（空跑）**。
⇒ CTRL = app(FAILED) + ztest(SUCCESSFUL)；TGT = app(SUCCESSFUL) + ztest(SUCCESSFUL)，与原始行逐条吻合
（两标记各占一行、中间隔 `====…` 分隔行 ⇒ 是两段并列输出，不是同一行的 ANSI 重复）。
- **危害**：解析器若"见到 `SUCCESSFUL` 即判 PASS"（或 `parse_ztest` last-wins）⇒ **CTRL 假 PASS**。
- **纪律**：同一核流出现相反完成标记 ⇒ **不得只取最后一条**，必须交叉 GDB 读 RAM 记账后再判
  （已入 qsh-test-compare §2）；新工程固件**不应再自打**完成标记（qsh-test-gen §1.4 第 5 条）。
- **同族增补（2026-09-20，G-HW5-3）**：第二条恒 `SUCCESSFUL` 的**产生点**锁定为 `ztest.c:76-82` 的
  `end_report()` → `TC_END_REPORT(TC_PASS)`（`tc_util.h:56-60` 的 `PRINT_LINE` + `:227`）。
  **只要工程"注册 0 个 ztest 测试"**（命令通道型固件：无 `ZTEST()`），`zt_run_all()` 的 `test_status`
  恒 0 ⇒ **无条件打 SUCCESSFUL**。后果两层：a) 真 FAIL 时 `parse_ztest` 的 **R6 fail-closed** 判
  `exec_conflict`（`ctrl_done=CONFLICTING_MARKERS`）—— 此例结论恰好正确；b) 但该固定字面量是
  **同族"假 SUCCESS 标记"**，会给**全 PASS 的核**也制造无谓的相反标记矛盾噪声（把本可干净的核
  染成 CONFLICTING）。⇒ 二选一：让命令通道工程的自裁决行**不被 `_EXEC_RE` 命中**（异形文案），
  或 **glue 在无注册测试时不调 `ztest_run_all`**（qsh-test-gen §1.4 第 4 条）。

**后半 —— "reason 被抹" 2026-09-21 用 cpu2 手段复测：不可复现，改判"观测口径可疑"**：
拿到 cpu2 调试/写监视手段后（见本节末「cpu2 通道」）复测，**未复现任何清零**：
- 控制器 ELF 地址：`ctrl_fail_reason`@`0x100665f0` / `test_reasons`@`0x10066658` / slot10@`0x10066a18`。
- 硬件写监视（`HWWP=3`）只抓到两个写者：`ctrl_set_fail`→`vsnprintk`、`tr_record`→`vsnprintf`，
  **都写入完整正确串**；4 次不同配置（带/不带 1026 客户端、带断点/带写监视、干净 DS）均无清零。
- 真实 harness（`run_test.py --case case_switch_core`）跑完后读 cpu2：`ctrl_fail_reason` 与
  `test_reasons[10]` **逐字节 = `rstact_whole_should_nack`**（`0x72 0x73 0x74 0x61 0x63 0x74 0x5f 0x77 …`），
  `test_results[10] = 0x01 = TR_FAIL`。
- ⇒ 原"有确定性痕迹 / 写过又被部分清零"**改判为观测口径可疑**：最可能的成因是按下面
  「cpu2 通道」的访问纪律读到了**未运行 / 陈旧**的 cpu2 RAM（cpu2 没跑过的会话里其 `.bss`
  读作全 0 初值或上一轮残留），**不是真被谁清零**。**"缺手段"卡点就此消解**。
- **不得据此推翻前半与 `broadcast_nack_recovery` 的 FAIL**：双 `PROJECT EXECUTION` 标记（前半，
  已定论）与 `broadcast_nack_recovery` 的 FAIL **真实且稳定复现**，是固定 `k_sleep(6ms)` 抢窗的
  **时序脆弱项**，与"reason 被抹"是两件事。
  ⚠️ **2026-09-24 更正**：此处"固定 `k_sleep(6ms)` 抢窗 ⇒ 时序脆弱项"的**归因**已被「增补 3」的
  极端对照证伪（"FAIL 真实且稳定复现"仍成立，"是抢窗造成"不成立）。见下方「增补 3」。

**cpu2 通道（2026-09-21 实测；本项据此消解"缺手段"）**：
- DebugServer 为 **cpu2 开第二个 TCP 端口 `1026`**（启动日志 `GDB connection command for CPUs(CPU0): …:1025`
  与 `CPUs(CPU1): …:1026` 并列）；`target remote 127.0.0.1:1026` 后 `info threads` 显示
  `Thread 2 (CPU#1)`、PC 落在 cpu2 地址域 ⇒ **这是对 cpu2 下断点 / 看 cpu2 现场的手段**。
  **前提：DS 启动时 cpu2 必须已脱离复位**，否则日志打 `ERROR: CPU_1: Fail to enter debug mode … AllUnavail: 1`
  且**只监听 1025、不监听 1026**（单核路径 `load_and_run_single` 会写 `APP_CPU_SRST=2` 按住 cpu2，
  紧接的 DS 重启就会命中此形态）；处置 = 先 `set {int}0x4002200c = 1` 释放 cpu2，再重启 DS。
- **★ 让 1026 出现的操作配方（2026-09-22，用户提供——用户拥有该硬件，硬件域权威；本次未实测复现）**：
  ① **先把 cpu2 跑起来**（运行态；单核路径写 `APP_CPU_SRST=2` 按住 cpu2 时**没有 1026**）；② **重启
  DebugServer**，让调试器**重新枚举核**；③ 之后 **1026 才出现**（= cpu2 那个核）。**软件动作、无物理
  操作、可自动化**（框架已有 `restart_debugserver_stable()`）。与上条「DS 启动时 cpu2 必须已脱离复位」
  是**同一件事的两种说法**（一个说状态、一个说怎么做）——**唯一路径，不存在"二者其一"**；与上面记的
  **实测失败形态恰好自洽**（都归结为"DS 重启时 cpu2 必须在运行态"）。配方细节与判据的单一来源见
  `qsh-debug` §6「cpu2 通道」。
- 目标信息报 `HWBKPT number is 3, HWWP number is 3` ⇒ **硬件写监视（gdb `watch`）可用**，
  实测能停在写者处并给出 backtrace。
- **★ 凡碰过 1026，下一次批跑前必须重启 DebugServer**：任何对 1026 的 gdb 访问（含 `detach`）
  都把 cpu2 留在 halted —— `detach` 只"恢复连接前状态"，实测 cpu2 停在 `__start`(0x10000000)
  不再前进 ⇒ 此后**不重启 DS，后续回归的 cpu2 侧全部不运行**（CTRL 串口 0 字节、cpu2 `.bss`
  保持陈旧值或全 0）。实测对照：同一条加载流程，DS 重启前 = CTRL 0 字节 / cpu2 PC 停 `__start`；
  DS 重启后 = CTRL 4954 字节 / 完整 token 流 / cpu2 PC 在 `arch_cpu_idle`。操作侧见 `qsh-debug` §2.3 / §6 / §7。
- **★ 1025 上的 `detach` 也会把 cpu1 留在 halted（2026-10-27 实测，G-GDB-1025-DETACH-LEAVES-CPU1-HALTED；此前只登记了 1026）**：
  为诊断对 **1025** 做数次 `target remote` + `detach` 后，cpu1 串口**零字节（连 shell 回显都没有）**，
  直到 `gdb -ex "target remote 127.0.0.1:1025" -ex "continue&" -ex quit` 显式恢复才处理挂起的输入
  （采集侧单条 `itest list` 记 **134.4 s**；恢复后其余命令 5.6~7.6 s 返回，rsa 的 107 s 是算法本身耗时；
  挂起期间投递的输入会被补处理，
  不要误判成丢包）。⇒ **该 DS 版本上 `detach` ≠ `resume`**：它只"恢复连接时状态"，若此前已被留在 halted
  就一直是 halted。**判据**：零字节 + **两次 1025 采样 PC 逐位相同**（不前进）；只有"零字节"不够 ——
  错过 boot 窗、停在复位态（#130）、DS 残留都会这样，反例 `integrated/runs/2026-10-27-verify4/trng_nocpu2`
  就是 c2 0 B 而 cpu1 全 PASS。操作侧 `qsh-debug` §2.3 / §6 / §7 · `qsh-test-run` §1。
- **勿据此判驱动**。关联：#53（mem reason 写入/读取下标口径不一致，同属待证）· #51/#52（本工程恢复域）·
  `COVERAGE.md` 已把 `broadcast_nack_recovery` 记为脆弱项（固定 `k_sleep(6ms)` 抢窗口）。
- **增补（2026-09-21，归因隔离）**：该脆弱项 2026-09-17 批次 PASS、本轮 FAIL，而同期**框架改造**
  （日志文法统一 / 单出口 / `LOG_INF` 路径）**改变了采集与日志落地路径**、可能改变跨核 dispatcher 时延
  ⇒ **框架级改动后时序敏感用例必须重测**，其 PASS→FAIL **不得直接记成驱动回归**（驱动改动后同理）。
  判据补强（本轮）：失败**只在首帧**、后续步骤（r2/r3、EVR BUSY）全好 ⇒ "窗口错过"成立、**恢复路径完好**。
  ⚠️ **2026-09-24 更正：此"窗口错过"判据已被极端对照证伪**（见下方「增补 3」）—— 后续步骤全好
  只说明**恢复路径完好**，**不**说明失败源于"窗口错过"。
  归因纪律见 qsh-test-compare §5 第 3 条 / `SPEC_REFERENCE` §6.2.4 归因纪律注。
- **增补 2（2026-09-23，改动窗口已精确钉到提交级）** ⚠️ **其归因已被 2026-09-24 的「增补 3」证伪，见下**：该脆弱项在本轮三份会话
  （`2026-09-21-1` / `2026-09-22-1` / `2026-09-23-1`）**恒定 `FAIL 10/11`**、reason 恒为
  `rstact_whole_should_nack`（**首帧被 ACK**，`i3c_i2c_controller_test.c:566-572`）。
  抢窗用的**固定 `k_sleep(K_MSEC(6))` 是 09-15 的旧代码**（`9c808e9`）；但 `43b232e`
  （**2026-09-21 11:12:53**）给本工程引入单出口时，**恰好在该用例的计时区间内**又插入三处：
  `ctrl_test_begin` 的 `rlog_relay_drain()`、`ctrl_test_end` 末尾的 `k_sleep(K_MSEC(2))`、
  `test_main` 的 `rlog_wait_secondary_done(2000)` —— **与 target 侧 6~8ms 的 NACK 窗口同量级**
  ⇒ **归因 = 用例自身时序竞态 + 框架改造扰动，不是驱动回归**（唯一失配 = "首帧到达时 target
  已不在 I2C 窗口"；对照 `2026-09-21-1` 执行于 `43b232e` 之后 2 小时）。
  ⇒ 处置在**用例侧**（复跑取众数 / 把 6ms 调大 / 改为等 target 状态信号），
  **不要在驱动侧改 `i3c_linkedsemi.c`**。见 qsh-test-compare §5 第 3 条。
  ⚠️ **（2026-09-24 更正，勿静默并存）本段"抢窗"归因与其处置口径已被「增补 3」的极端对照证伪**
  —— 仍成立的只有"PASS→FAIL 与 `43b232e` 相关"这一**观测**；"窗口位置/抢窗"这一**机制**不成立。

- **增补 3（2026-09-24，极端对照证伪了"抢窗"归因）**：`broadcast_nack_recovery` 的 FAIL
  **不是** target 侧 NACK 窗口位置问题。做了一次**极端**对照（非"抢窗"式微调）：
  `NACK_WINDOW_MS` 10 → **500**（target 切 I2C 保持 500ms）、controller 等待 10 → **250ms**
  （深插窗口内部，比任何 dispatcher 抖动量级大 **40 倍**）、窗口后等待 12 → 600ms
  ⇒ 结果**逐字相同**的 FAIL（`CTRL:rstact_whole_should_nack`、10/11），两次复测一致
  （**2/2 确定性，非偶发**）⇒ **"到得太早/太晚"的时序推演被证伪** —— 在 500ms 宽窗口内、250ms
  时刻深插，该帧**仍被判"被 ACK"**。
- **关键否定证据（同轮）**：整个 broadcast 段 CTRL 串口**无任何驱动错误日志** —— 既无
  `No response to broadcast address`，也无 `CCC[0x%02x] broadcast error, SER=0x%X`
  （`zephyr/drivers/i3c/i3c_linkedsemi.c` 的广播分支**只在 `EVR & ERRF` 时才置 `-EIO`**）
  ⇒ `ls_i3c_do_ccc` 按设计返回 0，**不是"驱动把 NACK 吞了"**。后续三帧
  （RSTACT peripheral / RSTDAA / EVR.BUSY 清零）**全部 PASS** ⇒ 总线本身工作正常。
  ⚠️ **2026-09-24 推论边界更正（G-B1B2-3，勿把"无日志"读成"硬件不置位"）**：上面"无任何驱动
  错误日志"只证明**同步检查看不到**，**不**证明"控制器硬件不锁存"。同一轮实测：一次窗口内
  **直接地址**读失败后**约 15 ms** 才出现 `<err> i3c: … Address NACK`，而该笔的 **API 返回值早已是 0**
  ⇒ **硬件确实锁存了 ANACK，只是跨时钟域晚同步**；`ls_i3c_do_ccc` 只看 `EVR.FCF|ERRF`、
  `ls_i3c_request_transfer_flag` 复查 `SER.ANACK`，**两者都是"同步"复查** ⇒ **结构性错过**。
  ⇒ 本条**不能**据"无日志"断言"控制器硬件判该帧正常收尾"；正确表述是**"同步检查窗口内看不到"**。
  ⚠️⚠️ **2026-09-24 二次更正 —— 上面这条边界批注自己的依据已被推翻（勿静默并存）**：
  "实测 ANACK **晚 ~15 ms** 到位 ⇒ 硬件确实锁存、只是跨时钟域晚同步"**不成立**：
  ① **日志模式**：本工程 `projects/i3c_i2c_switch_test/cpu0_i3c_controller/prj.conf:2` =
  `CONFIG_LOG_MODE_DEFERRED=y` ⇒ **日志行的位置/先后不可信**（deferred 只延迟格式化与输出；
  **但自带时间戳仍 = 生成时刻**，见下「纪律收紧」）；
  ② **实证**：`i3c-b1b2-probe-run6.log`（同 `-run7.log`；原归档未入库）第 118–119 行那条 `<err>`
  **被劈开、插进了后一行 `B1B2PROBE:S t=28ms …` 的中间** —— deferred 日志线程与 `printk` 抢串口的
  典型形貌 ⇒ 它是**打印晚了**，不是"错误位晚置位"（**位置不可信**）；
  ③ **更硬的矛盾**：通用路径 `ls_i3c_request_transfer_flag()`（`zephyr/drivers/i3c/i3c_linkedsemi.c:1161` 段）
  检出错误会 `msg_state = LS_I3C_MSG_ERR` 并 **`return -EIO`**，而该笔实测 **`ret = 0`** ⇒ 那条日志
  **不是从通用路径来的**，其**来源未确定**。
  ⇒ **"ANACK 晚到"不成立**；**"驱动检查窗口过窄"与"硬件无锁存能力"两侧均无据** —— 该问题**回到"未定"**，
  **不得据此裁定驱动**。
- **★ 2026-09-24 纪律收紧（勿把"位置不可信"读成"时刻不可定"）**：deferred **只延迟格式化与输出**，
  **不延迟时间戳采集** —— `LOG_ERR()` 宏**在调用线程内**就完成打包并提交（`zephyr/include/zephyr/logging/log_msg.h:375`
  `z_log_msg_finalize` → `zephyr/subsys/logging/log_msg.c:51 z_log_msg_commit(msg)` →
  `zephyr/subsys/logging/log_core.c:690 msg->hdr.timestamp = timestamp_func();`），时间戳在这一刻写入。
  ⇒ 正确表述是 **"串口行的位置不可信、自带时间戳 = 生成时刻"**，**不是**"生成时刻未定"（上一版写过头了）。
  可复用纪律：**判硬件时序读该行的时间戳、别看它在串口里排第几**；"位置 / 时间戳 / 来源"是**三件独立的事**
  （见 `debug-knowledge/common/deferred-log-timestamp-not-generation-time.md`）。
- **真问题（重新界定，2026-09-24 已部分回答）**：窗口内那笔直接读 `ret = 0`，却留有一条 `Address NACK`
  日志 —— **它由哪个调用点产生、生成于何时？** O-39 断点定位实验（GDB 软断点打在 `ls_i3c_log_err_type`
  五个候选调用点，两次独立跑共 **40 次命中**）实测：**`SER.ANACK` 从未置位**、**通用路径 `:1161` 零命中**；
  命中只落在 `:2364`（37 次，均 `SER = 0`，每个用例项起始的 ISR ERR）与 `:1761`（3 次，启动期
  `i3c_ccc_do_getmrl` 收 `SER.PERR`）⇒ **当前（B2 修复后）树里不存在能置 `SER.ANACK` 的操作**，
  那条日志**不可复现**（**结构性推断**：属当时存在、现已不在树中的一次操作 —— **非观测**，本实验未
  直接观测到那次 ANACK）。见 `o39-nack-log-origin.md`（原归档未入库）。全文与处置见 `OPEN_ITEMS.md` O-39。
- **剩下两条独立线索（未决，裁定权在驱动侧）**：① target 切 I2C 引脚复用后，I3C 广播在总线上
  **是否真的无应答** —— 需示波器看窗口内 `PJ08/PJ09` 的 **ACK 位**（`embedded-debug` §3.3：
  寄存器全对 ≠ 总线没问题）；② 本 SoC 控制器在**广播地址无人应答**时**是否在某个（同步窗口之后
  的）时刻置位 ERRF/`SER.ANACK`** —— **不能由"同步检查无日志"推断**（~~晚同步已实测~~，
  **该"已实测"已按上游二次更正撤回 —— 回到未定**）；须用**延迟复查**（读标志前先等足够量级，
  或由 ISR 侧异步复查）取证，但**"等 ≥15 ms"这一具体量级同样来自已被推翻的观测，不得当依据**。若确认该位
  **永不置位**，则 `r1 != 0` 判据在此硬件上**本身不可达**（属**判据**问题，**不得擅自放宽**，
  须驱动侧裁定；**驱动侧是否改成异步复查 `SER/ERRF` 属未决**，若改，应把本用例判据**收紧回
  `r1 != 0`** —— 用例已用 `INFO … win_broadcast_ret=` 保留现场）。
- 证据：`board-2026-09-24.md`（原归档未入库）「事项 ①」（探针已完整回退、镜像已重建）；
  边界更正与晚同步实测见 `i3c-b1b2-experiment.md`（原归档未入库） §2.4 / §3.2 / §8、
  `i3c-erff-experiment.md` §5（推论已收紧）。
  ⚠️ 其中"晚同步实测"一节**已于同日二次更正撤回**（依据不成立）—— 见上述二次更正批注，各落点均已挂批注。
- **★ 与「增补」/「增补 2」的更正关系（不得静默并存）**：增补 2 的归因
  "**用例自身时序竞态 + 框架改造扰动**"（连同增补里"'窗口错过'成立"的判据）**因本轮极端对照而被
  证伪** ⇒ 其**处置口径（"处置在用例侧、不要在驱动侧改"）随之失效** —— 被证伪的正是**唯一指向用例侧
  的证据**。**仍成立的只有**"PASS→FAIL 与 `43b232e` 相关"这一**观测**；**"窗口位置/抢窗"这一
  *机制* 不成立**。**"框架级改动后时序敏感用例必须重测"这条通则不变**（它不依赖本例机制）。

**118. `broadcast_nack_recovery` 的结账命令 `'E'` 在 `RSTDAA` 之后不可达 ⇒ 对端该项恒 `MISSING`、case 结构上不可能双核 PASS**（2026-09-24 实测）
- 现象：按 B2 改完判据后上板，**CTRL 侧判 PASS，整 case 仍 FAIL** —— TGT 列恒 `MISSING`；
  target 自己的 `SUMMARY:END` = `10/11`、`DONE:FAIL`，且 TGT 日志里**只有
  `START:broadcast_nack_recovery`、没有对应 `PASS/FAIL`**。
- 根因：第三帧 `RSTDAA` 清掉 target 的**硬件动态地址 `0x32`**，而 controller 侧 dev list 的
  `desc->dynamic_addr` **不同步清** ⇒ 紧随其后的结账命令 `'E'` 被打到**已不存在的地址**上、
  target 收不到 ⇒ TGT 侧该项**恒无记账** ⇒ 该 case **结构上不可能双核 11/11**。
  **历史归档该行 `来源=missing` 就是这个形貌 —— 既存缺陷，与本轮判据改动无关**。
- 处置（已落地）：结账前先 `i3c_do_daa()` 恢复 `0x32`（与 `test_main` 收尾处**本来就要做的同一套
  动作**，仅提前到 `'E'` 之前；**幂等、不新增被测行为、判据一字未改**）。回退该条只影响
  `broadcast_nack_recovery` 的 TGT 记账可达性，回退后退回"CTRL 11/11 但整体 FAIL(TGT MISSING)"旧形貌。
- **可复用纪律**：**会让从机丢失自身地址的测试项（`RSTDAA` / 复位类）之后不得直接结账** ——
  结账命令本身要走总线，必须先恢复寻址（重跑 DAA / HJ 重连 / SETNEWDA）。生成期规则见
  qsh-test-gen §1.6 第 10 条；检查项见 qsh-test-validate §1.10x。
- 关联：#51 / #52（本工程恢复域）· #98（同一实验场，本项即该实验 §4.2 定位）·
  `projects/i3c_i2c_switch_test/tests/COVERAGE.md`「已知基线」B-2。
- 证据：`i3c-b1b2-experiment.md`（原归档未入库） §4.2 / §4.3（修复后 `case_switch_core`
  双核 11/11 PASS，连跑两次一致）。

---

## IOPMP 域（2026-09-17）

**65. IOPMP 是"静默拦截器"，不能当作总线错误源 → DMA/外设 ERR 分支不可注入**（2026-09-17）
- 场景：为覆盖 DW DMAC 的 ERR 中断分支，用 IOPMP3（`0x40001800`，守 DMAC1/ETH1/EMMC1）配拒绝规则
  + allow-all 兜底。规则**确实生效**（被拒页的写未落地，写-回读确认 `addr0=0x40201ff, cfg0=0x18`），
  但 DMA 仍 `status=1`（`DMA_STATUS_BLOCK`）报"完成"、`err_cb` 恒 0、`DW_RAW_ERR` 恒 `0x0`
  ——**即使拒绝整个 1MB SRAM（含描述符池）**。
- 根因：该 SoC 互联对被拒/未解码访问**一律回 OKAY**（不产生 HRESP/BRESP error），IOPMP 只丢弃不回错误
  ⇒ 依赖"总线错误响应"的驱动错误路径**在本平台不可注入**。非法传输配置（非对齐/尺寸非整倍数/burst 失配/
  读外设区）亦无 ERR——或被驱动 `dma_config()` 在软件阶段拒绝（与硬件错误路径无关）。
- 处理：要测得 ERR 路径需**能返回 ERROR 响应的从设备**（对端/FPGA/仿真模型）或芯片级错误注入寄存器
  （本仓库未见）；在此之前用**代理实验 + 不变量论证**（`embedded-debug` §3.4）+ 与 TFR 分支的对称性
  论证替代动态注入，**不得记为"已实测"**。现场记录：`projects/dma_test/tests/notes/DMA_DW_ERR_PATH_INJECTION_ATTEMPT.md`；
  未决台账 `OPEN_ITEMS.md` O-8。可复用调试法已入库 `debug-knowledge/mcu/bus-error-response-not-injectable.md`。
- **IOPMP 配置附带事实**（配 IOPMP 时直接用，避免重新试错）：
  ① `IOPMP_EN`（bit1）**单独即可使能过滤**；`MD_EN`（bit0）单独不使能。`MD_CFG` bit4 是"曾违例"粘滞位，
  写 `INTR_CLR(0x34)` 清不掉（不影响功能，写回 `MD_CFG=0` 即恢复）。
  ② `iopmp.h` 的 `iopmp_config_enable(dev, enable)` **忽略 `enable` 参数**（恒写 `IOPMP_EN=1|MD_EN=1`）
  ⇒ HAL 无法关闭 IOPMP，只能直接写 `MD_CFG=0`。
  ③ `linkedsemi_zephyr_project/samples/iopmp/src/main.c` 调用的 `iopmp_config_region_napot4()` **全仓库不存在**，
  该样例未编译验证过、**不可作参考**（正确 API 是 `iopmp_config_region_napot`）。
  ④ **CFG 是打包寄存器**：`PMPCFG_STRIDE = 4` 字节/寄存器，一个 32 位 CFGx 含 **4 个条目**（每条目 1 字节）。
  `iopmp_set_pmpxcfg(base, idx, val)` 写的是 **`idx` 所落的整个 CFGx 寄存器** → 会连带改写同寄存器另外 3 条
  （`iopmp_set_pmpxcfg(base, 0, 0)` 把条目 0~3 全清零）。要按**单条目**改须用 `iopmp_set_pmpxcfg_by_idx()`
  （内部 `ROUND_DOWN(idx, PMPCFG_STRIDE)` 读改写）。**写 IOPMP 用例/驱动时按"整寄存器"保存与恢复**才正确
  （可复用陷阱模式见 `debug-knowledge/mcu/packed-register-setter-scope.md`）。

**137. `itest run iopmp` 改的是保护配置：必须在单独 boot 里跑、跑完复位；之后 peer 依赖组不可信（非 peer 组仍可用）**（2026-10-27 实测）
- 固件自己已经声明这条：`itest run safe` 里打 `SKIP iopmp (manual: 'itest run manual')`，
  `itest run manual` 里打 `SKIP iopmp (run 'itest run iopmp' alone, then reset the board)` ——
  **它是固件明确要求独占 boot 的组**，文档侧此前没记，别等踩到才发现。
- **实测（合并集 `itest_all`，同一 boot，cpu1 md5 `262b1427…`）**：序列 `safe` → `manual`(wdt) →
  `i3c_controller`(34/35) → `i3c_i2c_pinmux`(**PASS 1/1**) → `itest peer otbn`(**rc=0 status=0**) →
  `destructive`(42/0) → **`itest run iopmp`（PASS 7/7）** → 探针 `itest run perf_dma`（**PASS**）→
  探针 `itest run i3c_i2c_pinmux`（**FAIL 0/1**，`peer refused I2C mode`）→ `itest peer otbn`（**rc=-28**），
  同时 cpu1 出现 `<err> mbox: fifo full, channel: 9`。
- **判读要点（比旧说法更精确）**：跑过 iopmp 之后**不是"整板/整批不可用"** ——
  **非 peer 组照常可跑**（探针 `perf_dma` PASS）；降级的是**依赖 cpu2 伴测/模式切换的组**
  （`i3c_*`、`itest peer otbn`）。形貌（pinmux 报 `peer refused I2C mode`、peer otbn `rc=-28`、
  `fifo full, channel: 9`）与"恢复性复位后 cpu2 不消费 mbox"同族，判读规则见 `qsh-test-compare` §5 第 14 条。
- **因果边界（诚实标注）**：失败**首次出现**在 iopmp 之后，但同一 boot 里 `destructive` 也在其前，
  **未做单项隔离 A/B**（没有"iopmp → 复位 → pinmux"的对照）⇒ 机制层面只能说"与 iopmp 改保护配置一致、
  与固件的独占提示一致"，不写成"已证明仅由 iopmp 引起"。
- **纪律**：`iopmp` 排在整个会话**最后一组**；跑完要继续**必须重烧两 bin**（单纯复位不够 —— 实测恢复性
  复位本身就会让 cpu2 不消费 mbox，见 `qsh-test-run` §4.2）。若已混跑，该轮其后的 peer 组结果只作废、
  不解释。证据 `integrated/runs/2026-10-27-set1-final/postprobe.log`、`postprobe2.log`。

**152. `itest iopmp_probe` 的 cpu2 拒绝读会打一条 `ZEPHYR FATAL ERROR 0: CPU exception` + `not Halting system`，随后被 3 s 探针看门狗复位 ⇒ **预期破坏性路径**，"窗口内扫 FATAL 判 FAIL"会误报**（2026-10-28 set-1 实测 PASS）

- **形貌（cpu2 串口，一条命令内）**：`iopmp probe: arming 3000 ms watchdog, then reading 0x100c0000` →
  `E: mcause: 5, Load access fault` / `mtval: 100c0000`（带 call trace）→
  `E: >>> ZEPHYR FATAL ERROR 0: CPU exception on CPU 0` / `Current thread: 0x10074200 (i2c_mode)` /
  **`E: not Halting system`** → 3 s 看门狗复位 → 新 boot `[itest] cpu2 boot: reset_reason=9
  (APP_IWDT_HART_RESET, watchdog)` → cpu1 侧 `cpu2 got no answer (rc=-116), as expected for a denied
  access`、`[itest] cpu2 is back up`、`iopmp1 MD_CFG after = 0x00000013 (changed: violation latched)`、
  `[itest] IOPMP: cpu2 denied, cpu1 allowed -> PASS`（整条命令 10.3 s）。
  证据 `integrated/runs/2026-10-28-set1-full-regression/d1_iopmp_probe_cpu{1,2}.log`、
  `command_results.txt`（`D1_verdict` / `D1_recovery`）。
- **机制**：IOPMP 的拒绝在目标核上表现为 load access fault；探针**故意**让 cpu2 带着 3 s 看门狗去撞
  `b_cpu1_sram`，`not Halting system` 让它继续跑到看门狗复位 —— 复位后重新 READY 是 PASS 条件的一部分，
  不是"panic 后靠运气恢复"。
- **判据（三条同时成立才算预期路径）**：① fault 现场有 `not Halting system`；② 其后 cpu2 有新 boot
  行（`reset_reason=9`）且 cpu1 打 `cpu2 is back up`；③ 最终
  `IOPMP: cpu2 denied, cpu1 allowed -> PASS`。缺任一条，才按 `qsh-test-compare` 的
  "窗口内 FATAL ⇒ FAIL"规则判失败。
  ⚠ **①单独没有判别力**：可恢复的 `Store/AMO access fault`（如 crypto `0x40022014` 那族）同样打
  `not Halting system` 且**不**复位 —— 决定性的 ②（本核真的重启并重新握手）与 ③（子命令自己的裁决行）。
- **双向自测（2026-10-28）**：正例 `d1_iopmp_probe` 三条全中 ⇒ 判预期；反例
  `runs/2026-10-28-mbox-pointer/cpu2_decoded.log:195-227`、`runs/2026-10-28-set1-spi1-owner/cpu2_decoded.log:146-201`
  （连续 `Store/AMO access fault`，有 ①、无 ②③）⇒ 判 FAIL；`runs/2026-10-28-set1-full-attempt1-cpu2crash/cpu2_console.log:37`
  （`FATAL ERROR 0` 后无 `not Halting system`、无重启）⇒ 判 FAIL。三例均不误判。
- **误报实例（本轮）**：健康检查把它计成 `panic_lines=1` 并在事件日志里单独标
  `HEALTH panic: cpu2: E: >>> ZEPHYR FATAL ERROR 0`（`events.log:93`）⇒ 天真的 panic/fatal 扫描会报
  "R10 失败"。处置：扫描侧把 `iopmp_probe` 窗口按上面三条白名单化（或直接以 `D1_verdict` 行判），
  报告里写明"该 FATAL 属预期破坏性路径"。
- **与 #123 / #125 / #134 的边界**：那些 FATAL 发生在 ztest 用例线程或内核路径上、会终止测试线程
  （`PASS` 是初值假 PASS）或让整机不再应答；本条发生在**独立子命令**（非 ztest）里，且自带复位 +
  重新握手 + 明确裁决行，**不产生假 PASS 风险**。
- 关联：`integrated/sets/itest_all/COVERAGE.md` §破坏性 IOPMP · `qsh-test-compare` §2（panic 判读的
  白名单例外）· `qsh-test-run` `ref-run-traps.md`。

---

## MBOX 域（2026-09-17）

**66. MBOX 三条板级/驱动约束：共享区仅 4 KiB、ch0 被 flash delegation 占用、`mbox_mtu_get()` 恒 `-ENOSYS`**（2026-09-17）
动 mbox 用例前先知道（换人读源码也未必得出）：
- **共享 MBOX 区只有 4 KiB**：`lsqsh_evb_cpu1.dts:65-69` 的 `memory@100bf000`，上界被 cpu1 入口区卡死
  （`0x100bffff` 以上即 cpu1 入口区）。驱动为每个 consumer **同时**分配 TX+RX 两个 region ⇒
  **单帧 4 KB 物理上不可能**，大块数据只能分片（`case_mbox_big_crc` 用 79 片 × 64 B 帧 + 端到端 CRC32）。
  容量上界要顺着 `zephyr,memory-region = "MBOX"` 反查 SRAM 布局。
- **逐 consumer 预算 = TX region + RX region 各 `12 + width×depth` 字节（G-MBOX-4K-BUDGET，2026-10-26 实测补算）**：
  `mbox_linkedsemi.c:311-327` 对每个 `status="okay"` 子节点生成 TX+RX 两个 region，各
  `sizeof(struct fifo_env)(=12) + tx/rx_fifo_width × depth`（tx/rx 等宽等深时 = `2×(12+w×d)`）。
  板级现有 5 个 consumer 共 **280 B**（24×1 / 32×1 / 8×1 / 8×1 / 2×4），
  工程自加通道只能从剩余 ~3.8 KB 里扣，且**两核共用同一
  份 DT 消费集**。实测 perf_test 曾加到 4 个 `64×8` 通道（+4192 B，合计 **4472 B**）⇒ 两核
  `zephyr_pre0.elf` 均报 `region 'MBOX' overflowed by 376 bytes`；降到 `64×4`×4 + `128×2`
  后 5 通道合计 **2960 B**（`objdump -h …/mbox_linkedsemi.c.obj` 的 `MBOX` 段 `0xb90`）通过。
  **判据** = 该段 Size vs DT `mbox_memory` 的 `DT_SIZE_K(4)`；**别按 RAM/SRAM 总量排查**
  （独立 carve-out），也别只核一核。生成/校验规则 `qsh-test-gen` §1.6 第 33 条 /
  `qsh-test-validate` §1.3。
- **板级 ch0 = `mbox_consumer_qspi1`，在双核构建里是 flash delegation 专线**：cpu1 `soc_flash_ls.c:506`、
  cpu2 `soc_flash_ls_client.c:84` 都注册了回调，往 ch0 打测试流量会被 delegation 协议互相解析 ⇒
  consumer 覆盖只能在板级未占用的序号里选（本条写定时为 **ch1..ch5**；板级 consumer 集合会增长——
  2026-10-14 起 0..4 已全部占用，含 `mbox_consumer_pcc1`，见 #132）⇒ **可用号段以 `zephyr.dts` 的
  枚举序为准，不按本条固定数字**。判断某通道是否已被占用 = 把 `mbox` phandle 的引用者全 grep 一遍。
- **`mbox_mtu_get()` 是 per-device 接口（签名只有 `dev`，没有 `channel`）**，驱动里存在的
  `mbox_linkedsemi_tx_mtu_get/rx_mtu_get(dev, channel)` 是**未挂进 `api.mtu_get` 的死代码** ⇒
  该接口统一返回 `-ENOSYS`（`case_mbox_invalid` 已把它固化成断言项，驱动补齐后该项要改判）。
  照驱动里的 `*_mtu_get` 签名去写会直接编译报错（"too many arguments"）。
工程内逐项登记与未覆盖率见 `projects/mbox_test/tests/COVERAGE.md` §4。

**132. `mboxes` 首格是「DT 子节点枚举序」而非通道号 —— 板级新增 consumer 会让所有工程的自加通道整体后移（G-MBOX-CHANNEL-INDEX-SHIFT，2026-10-24 登记，2026-10-26 已修；跨仓 DT–overlay 耦合）**
- **机制（源码逐行核对）**：`mbox_linkedsemi_probe()` 遍历 `DT_INST_FOREACH_CHILD_STATUS_OKAY`，按**位置序号**
  填 `config->fifo[TX/RX][i].width/env`；`mbox_linkedsemi_send()` 用 `dev_config->fifo[TX][channel].width`
  判 MTU（`zephyr/drivers/mbox/mbox_linkedsemi.c:178`）⇒ `mboxes` 首格**就是一个数组下标**，必须等于本节点
  在 `&mbox` 下的序号。DT 里没有脱离子节点序的"通道号"。
- **触发**：`b4cb868041e`（2026-10-14，add espi lpc post code）在 `lsqsh_evb_cpu{1,2}.dts` 的 `&mbox` 下新增
  `mbox_consumer_pcc1`（`mboxes = <&mbox 4 2 4 2 4>`，`struct pcc_data` 仅 2 B）⇒ 枚举序变为
  `qspi=0 / otbn=1 / espi=2 / vuart=3 / pcc1=4`，工程追加节点从 4 后移到 5。
- **现象**：各工程 `app.overlay` 的 `rlog_channel` 仍写 `<&mbox 4 128 8 128 8>` ⇒ 127 B RLOG 帧进 pcc1 的
  2 B FIFO ⇒ `<err> mbox_linkedsem: mbox: msg size error, channel: 4, msg size: 127, mtu: 2`；
  `common/rlog.c` 每行重试 `RLOG_RETRY_MAX=200 × RLOG_RETRY_MS=2` ⇒ 从核 token 不中继、主核读到
  MISSING/超时。实测 `app_iwdg_cpu2_test case_non_destructive` 的 `serial_TGT.log` **1557** 行；
  基线 当轮实测 同 case **0** 行且 PASS。
- **影响面（20 case，同一根因）**：`i3c_dualcore_test`×7、`i3c_i2c_switch_test`×2、`i2c_pure_test`×2、
  `app_iwdg_cpu2_test`×3、`mbox_test`×6。前四者的 `rlog_channel` overlay 首格 4→5；
  `mbox_test` 自带两个 consumer（`mbox_test_ch4`/`mbox_test_ch5`，均 width 64）应改为 5/6 —— 其中 4 正落到
  pcc1，故 `basic_ch4_frames` 全败、写 5 的项部分通过。**不能**只按"未出现的通道号"选号。
- **判据**：形貌是**多个不同工程齐 FAIL 且数据面断言未见**；先看从核串口有无该错误行，再**数
  `zephyr.dts` 的 `&mbox` 子节点**（别按 overlay 注释或"板级已占 0..3"推断）。错误行的 `channel: 4`
  是本次落值，不是判据常量。
- **复核清单**：板级 `&mbox` 子节点增删后，全库 grep `mboxes` 的显式首格（rlog、测试自有 consumer、
  sample 一并算），对齐 `zephyr.dts` 的枚举序；改完两核同批重建同烧（见 `qsh-test-run` §4.1
  G-DUALCORE-MBOX-WIDTH-COUPLING）。
- **同机制另一实例**：integrated 固件的 i3c overlay 也把 `rlog_channel` 写死 4（证据
  `integrated/build/run10b/RESULTS.md` §5），修法相同。
- **状态（2026-10-26 已修）**：10 份 overlay 首格改到位 —— 4 个双核工程 × 两核的 `rlog_channel`
  **4→5**；`mbox_test` 自有 consumer **4/5→5/6**。另在 `common/rlog.c` 加
  `BUILD_ASSERT(首格 == DT_NODE_CHILD_IDX(rlog_channel))` ⇒ 同类错位以后在**构建期**失败，
  不再静默跑坏。复测 当轮实测：清单 21 case **全 PASS**（含 mbox_test 6 个 FAIL→PASS），
  全批 `channel: 4 … mtu: 2` 0 行；`mbox_test case_mbox_invalid` 仍有 3 条 `msg size error`
  属用例**故意触发**的负向项（65>64 / 空数据 / 9>8，7/7 PASS），不是复发。
- **落点**：`qsh-test-run` §4.1（诊断与处置）· `qsh-test-gen` §1.8 第 5 条（overlay 生成规则）·
  证据：修复前/后两轮实测（归档未入库）。

**133. 驱动能力扩展后，旧用例的「必须拒绝」断言会过期 —— 先查驱动白名单，别当驱动回归（G-TEST-EXPECTATION-STALE，2026-10-26）**
- **形貌**：`otbn_delegation_test case_rsa_delegation` 的 `r03_reject_unsupported_modulus`
  **单核一侧 FAIL、另一侧 PASS**：TGT（本地后端）`rc_1024=0, rc_1536=0`（用例期望非 0），
  CTRL（代理客户端）仍 `rc=-22`（-EINVAL）符合期望。同 case 的 r01/r02 全 PASS ⇒ 通路本身没坏。
- **根因**：`modules/crypto/mbedtls` `1313114b3`（2026-10-22，*rsa: allow 128/192-byte moduli in
  the OTBN modexp*）**有意**让本地 OTBN 后端支持 1024/1536 位 —— RSA-2048/3072 keygen 的
  Miller-Rabin 素数候选就走这两档（`rsa_otbn_select_mode()` 同时新增两档）。而客户端
  `rsa_modulus_supported()` 仍是 2048/3072/4096 ⇒ **两核白名单已分叉**，1024/1536 不再是
  "两边都不支持"的合法拒绝样本。
- **处置（2026-10-26）**：r03 改用**两核白名单交集之外**的 **768/1792 位**（仍断言 `rc≠0`，
  **没有放宽校验**）；COVERAGE.md 同步。实测 CTRL `-22`（-EINVAL）/ TGT `-134`（-ENOTSUP）。
  若产品决定让 delegation 也支持 1024/1536，则应改的是客户端白名单 + 增加正向用例，而不是回退本条。
- **判据**：失败项形貌是"期望拒绝、实际接受"，且**只有本地侧失败、代理侧仍按期望拒绝** ⇒
  先 `git log -S <白名单函数/尺寸常量>` 查驱动能力是否被有意扩展；**别按驱动回归排查**。
  改拒绝样本时选**两侧白名单交集之外**的尺寸，并在注释里写清两侧各自放行什么。
- **落点**：`projects/otbn_delegation_test/tests/src/otbn_delegation_rsa.c` · 同工程 `COVERAGE.md` ·
  证据 `otbn_delegation_test_case_rsa_delegation/`（3/3 PASS，r90 SKIP 属设计；原归档未入库）。

**139. `E: mbox: fifo full, channel: N` 是发送侧背压重试日志，不是丢帧/失败证据 —— 判据是消费侧的行是否到齐（G-MBOX-FIFO-FULL-BACKPRESSURE，2026-10-27 实测）**
- **这句在哪儿打的**：`mbox_linkedsemi_send()` 把自己这一核的 **TX FIFO 区** 塞不下本帧时打这行
  （`general_fifo_put_size()` 返 false → `DEV_ERR("fifo full …")` → 返 `-ENOSPC`，
  `zephyr/drivers/mbox/mbox_linkedsemi.c:185-189`）。它只说明**这一次没塞进去**：既不是"对端没收"，
  也不说明最终有没有送达 —— 送达由**调用方重试** + 消费侧处理决定，计数在调用方而不在驱动。
- **重试链（决定"会不会真丢"）**：rlog `RLOG_RETRY_MAX=200 × RLOG_RETRY_MS=2`（`common/rlog.c:25,134`）；
  遥测 `tele_send()` 200 × 1 ms（`projects/perf_test/cpu2_perf_peer/src/main.c:129`）；
  flash proxy 客户端 200 × 1 ms（同文件 `:186`）。**只有重试耗尽才计丢失**（`rlog_stat_tx_lost`）。
- **实测（`integrated/runs/2026-10-27-set2-crypto-r4/`，itest_crypto 两核）**：cpu2 `c2.raw.log` 两阵 ——
  行 3-147（**60×ch7 + 13×ch9**，banner 之后、cpu1 尚未消费的启动初期）与行 801-833
  （**17×ch9**，最后一个 suite 结束、结果行集中中继时）。ch7 = flash proxy 请求（`perf_ch7`，64×4）、
  ch9 = 结果行中继（`perf_ch9`，128×2，见 `integrated/sets/itest_crypto/cpu2/app.overlay:47-63`）。
- **判据 = 数消费侧的行是否闭环，不看这行本身**：同轮 cpu1 侧收到 cpu2 的全部中继 ——
  15 条 `ITEST_PEER_SUITE`、**28** 条 `PERF`（24 crypto + 1 rsa2048_modexp + 3 flash_proxy，均出自
  cpu2 的 `tele_perf`）、`ITEST_PEER_SUMMARY suites=15 pass=119 fail=0`、2 条 `PROJECT EXECUTION
  SUCCESSFUL`、`ZT_BOOT` ⇒ 两阵都是背压重试、**无丢帧**，不记失败。3 条 `flash_proxy` PERF（含
  4 KiB 写的真实 µs）同时证明 ch7 端到端跑通，启动期那 60 条 ch7 也一样是背压。
- **反向（不放过真失败，双向自测）**：同一行也会伴随真降级 —— `integrated/runs/2026-10-27-set1-final/`
  `postprobe2.log:52` 有 `fifo full, channel: 9`，同轮 `peer otbn: rc=-28`、`i3c_i2c_pinmux FAIL`；
  该轮消费侧行**没到齐** ⇒ 判据仍判失败（见 #137 与 `qsh-test-compare` §5 第 14 条）。
  **"出现这行"不等于失败，"这行无害"也不构成放行条件。**
- **与本域其他错误行区分**：`msg size error … mtu: N` 是 MTU / 枚举序错位（#132），**确定性**、每次
  必错、要改配置；`fifo full` 是**时序性背压**，同一镜像可通过、条数随启动/中继时序变化
  （同族实测：perf_mbox 修前的心跳版 260~798 条/轮、修后 0 条，两态都判 PASS，
  见 G-ITEST-PERF-MBOX-NO-READY）。先看消费侧，再决定是否值得查。
- **证据**：`integrated/runs/2026-10-27-set2-crypto-r4/{c2.raw.log,c1.raw.log}`（上文行号即该目录）·
  反向 `integrated/runs/2026-10-27-set1-final/postprobe2.log`。
- **2026-10-29 增补：判"无 `fifo full`"这类验收项前，先取基线计数**：`itest_crypto` cpu2 本轮
  **92** 次（62×ch7 启动期 + 30×ch9 = 13 启动 + 17 于 `z_keygen` 之后），10-27 r4 基线 **90** 次
  （60+30）；两轮 15 条 `ITEST_PEER_SUITE` + `ITEST_PEER_SUMMARY suites=15 pass=119 fail=0 -> PASS`
  + `PROJECT EXECUTION SUCCESSFUL` 均完整到达 cpu1；cpu1 侧 `mbox: channel: 6 callback() is NULL, skip`
  **65** 次（r4 为 64 次），同为既有噪声。⇒ **"既有形貌"不能当本轮破损**，条数跨轮会小幅漂移
  （时序性背压，见上条），验收判据应写"**不新增失败**"而非"**计数为 0**"。

**141. 双核 peer 控制通道索引只在单核定义 ⇒ 另一核静默落回硬编码默认 5，MODE_SET/START 帧被丢弃（G-ITEST-PEER-CTRL-CHANNEL-INDEX-SKEW，2026-10-28）**
- **机制**：`ITEST_CTRL_CHANNEL_INDEX` 是**每核各自**的编译期宏，port 层以
  `#ifndef` + `#define … 5` 兜底（`integrated/port/port_evb_cpu2.c:27-28`、
  `port_lsqsh_evb.c:47-48`）⇒ 某核的 `target_compile_definitions(app PRIVATE …)` 里漏了这一项，
  该核就按 **5** 收发，而 peer 控制通道在 overlay 里占的是别的槽位（实测两侧 `mode_ch`
  都在 mbox 槽 **9**）。**`#ifndef` 兜底生效时源码上看不出问题、构建也零告警。**
- **形貌**：`itest run i3c_i2c_pinmux` 断言 `mode_request(1) is non-zero`（2.0 s 超时）、
  cpu1 打 `peer refused I2C mode`；cpu2 串口只有
  `mbox_linkedsem: mbox: channel: 9 callback() is NULL, skip`（**无 fault、无其它错误**）。
  **空启动（不跑 iopmp）同样复现** ⇒ 与保护配置无关。即便请求送达，ACK 也会发回默认槽 5 ⇒
  双向断，两侧都只能看到"对端拒绝/超时"。
- **判据**：核**两侧** `compile_commands.json` 里 port 层 TU 的编译行是否都含
  `-DITEST_CTRL_CHANNEL_INDEX=<同一值>`（`#ifndef` 默认值生效时源码 grep 看不出来），再对照
  overlay 里控制通道的实际槽位。**"命令超时 + 对端 `callback() is NULL`"这一对形貌**出现时，
  不要按 I2C / pinmux 驱动排查。
- **状态（2026-10-28）**：两核 CMakeLists 现均显式 `ITEST_CTRL_CHANNEL_INDEX=9`
  （`integrated/sets/itest_all/cpu{1,2}/CMakeLists.txt:131/:144`），`port_evb_cpu2.c` 的编译行
  已实测含该宏（变量到达 TU）；**尚未上板复验**（A/B 窗口内未改 `integrated/sets/`）。
  同轮另一条观察（`cmd_peer` 只白名单 `otbn`、`itest peer adc_temper|dma` 报 `unknown peer job`）
  在现树上**已不成立**：`cmd_peer` 把 `argv[1]` 原样交给 `itest_peer_request_run`
  （`integrated/core/itest_shell.c:54`），cpu2 侧 `mode_thread` 按组名转发
  （`i2c_mode.c:133-147`），不再有白名单。
- **证据**：`integrated/runs/2026-10-28-iopmp-prot8-smoke/{cpu1,cpu2}_decoded.log`、
  `.../diag_pinmux_first/{events.log,cpu1_decoded.log,cpu2_decoded.log}`、
  `integrated/build/itest_all_cpu2/compile_commands.json`。
- 关联招式 `debug-knowledge` zephyr 域 `mbox-channel-index-vs-dt-enumeration.md`（「同一链路两端
  编译期索引必须一致」一节）· 同域 #132（枚举序错位）、#139（`fifo full` 背压）。

**147. 中继批量丢行的缓冲是接收侧 24 行环，不是 mbox FIFO 深度 —— 加深 `mboxes` 无效**（G-RLOG-DROP-RING24-NOT-MBOX-DEPTH，2026-10-28 实测）
- **机制**（`common/rlog.c`，md5 `11155fc6…`）：主核接收环 `RLOG_RING=24` 行（`:30`，定容注释依据是
  "SUMMARY 段一次 ~14 帧"）；`rx_cb` 逐帧**追加**入环（`:344-347`），环满（`nh == rx.tail`）时
  `rx.lost++` 并**丢弃刚落的那一帧**（`:338-343`，源码注释 "环形缓冲满：主核 drain 太慢"）。
  排空有两条路：i3c 控制器在用例末调 `rlog_relay_drain()`；integrated 镜像另有 `RLOG_DRAIN_THREAD`
  后台线程**每 `k_msleep(20)` 轮询一次**（`:370-382`）。115200 8N1 下 1 行 ≈ 11.5 ms
  （`行字节×10/波特率`，见 `debug-knowledge` zephyr 域 `shell-log-pacing-follows-uart-not-queue-timeout.md`）
  ⇒ **一次唤醒最多打出 4~5 行**。i2cf 组前几项以 ~1~8 ms 间隔连发（每项 3 帧：START / 结果 / 分隔行）时，
  环在两次 drain 之间被填满 ⇒ 突发期间到达的行被丢、突发之后（58 ms 的 `enum_matrix` 之后）的
  结果行全部落地。**形貌 = 同组内 `START -` 行数 < 结果行数、结果行齐全**（不是整组消失、不是漏跑用例）。
- **为什么加深 mbox 无效**：`mboxes = <&mbox 5 128 <depth> 128 <depth>>` 只改**发送侧** FIFO 容量
  （预算 #66 / 索引 #132）；丢帧点在**接收侧环**，两者之间还隔着 mbox 传输与 drain 节拍。
- **实测（同源码，唯一变量是 overlay 深度）**：`integrated/runs/2026-10-28-peer-relay-ver/`
  （depth16，构建日志 `MBOX: 2256 B`）`itest peer safe` 段 **49 START / 53 结果**；
  `.../2026-10-28-rlog64/`（depth64，`MBOX: 3024 B`）**48 START / 53 结果**。
  53 = adc 10 + dma 7 + i2cf 17 + perf_dma 1 + spif 18（两轮一致）；丢的 START 名字集合也相同
  （`concurrent_fill` / `duplicate_addr_rejected` / `enable_channel_boundary` / `enum_matrix`），
  depth64 另多丢 `cold_reset_state`（噪声范围）。`common/rlog.c` 未动
  （`2026-10-28-rlog64/source_md5_pre.txt` = `11155fc6…`，与当前磁盘同值）⇒ **该变量不在丢帧路径上**。
- **判据**：① 同组 `grep -c 'START - '` **少于** `grep -cE ' (PASS|FAIL|SKIP) - '`，且缺的都是突发期到达的行
  ⇒ 先怀疑接收环；**覆盖数/项数按结果行算**，别把 START 缺当成"漏跑"（判读侧 `qsh-test-compare` §5 第 18 条）；
  ② 读该核 `RLOG_RING` 与 drain 周期，按 `行字节×10/波特率` 算单次能打几行；③ 已有埋点
  `rlog_stat_rx_hwm`（接收环峰值占用行数，`:99,349-355`）可直判环是否顶满；④ 改过 `mboxes` 深度而
  丢行集合不变 ⇒ 换自变量（本项即此结论）。
- **`rlog_lost()` 是混合计数器**：发送侧重试耗尽、接收跳号 / 帧非法、环满**都计进去**（`common/rlog.h:24-28`
  自述；`common/rlog.c:243,272,293,300,320,329,333,341`），而 `rlog_secondary_ok()` 要求 `lost == 0`
  （`:447-450`）、`i2c_pure_test`（`cpu0_i2c_master/src/main.c:193`）与 `app_iwdg_cpu2_test`
  （`cpu2_controller_app_iwdg_test/src/main.c:47`）把 `rlog_lost() != 0` 直接并入失败判据
  ⇒ **环满不只是"少打几行"**：按代码路径这些工程会把 case 判 FAIL（本条未构造该场景实测，属代码读出的推论）。
  单看一个累计数定位不了丢在哪一级，要配合上面的**行形貌**判。
- **修法方向（未改代码）**：加大 `RLOG_RING`（按突发帧数定容，不按 SUMMARY 段），或把 20 ms 轮询改成
  `rx_cb` 里 `k_sem_give` 唤醒 drain（ISR 驱动）；**继续加深 mbox FIFO 无用**。
- 同族：#139（`fifo full` 是发送侧背压，消费侧到齐即无害）；peer 组逐项 token 完全不可见是同一环
  **完全无人排空**的极端形貌（`qsh-test-run` §5）。
- **2026-10-29 增补：`lost` 当前是假计数（`tx.seq` 每帧自增两次）—— 不能用作丢行判据**：
  `common/rlog.c:162` 无条件 `f.seq = tx.seq++;`，而 `#if RLOG_POINTER_TRANSPORT` 分支 `:188`
  又 `pf.seq = tx.seq++;` ⇒ 接收侧 `:347` 的 `(last_seq+1) != seq` 对**每一帧**成立、`rx.lost++`。
  实测：`itest peer safe` cpu1 中继 185 行 ↔ `lost=185`；`itest peer i2cf` 再加 62 行 ↔ 增量 64；
  而 START/结果行 55/55、19/19 全齐（cpu2 本核组行 50+5 / 15+4 逐项吻合）⇒ **无真实丢行**。
  修法 = 同一 seq 只增一次（把 `:162` 移进 `#else`，或先算 `seq = tx.seq++` 再同时赋给 `f` 与 `pf`）。
  影响面：`rlog_secondary_ok()`（要求 `lost==0`）、`[CTRL] secondary relay incomplete`、
  `cmd_peer` 的 `lost=` 判据 ⇒ **任何指针化镜像都会假报**。
- **2026-10-29 增补 2：`itest peer` 不调用也不打印 `rlog_lost()` ⇒ 串口侧没有任何丢行提示**：
  实测 `itest peer safe` 的 **i2cf 一段丢了 6 条 START + 2 条结果**（`concurrent_fill` /
  `duplicate_addr_rejected` / `enable_channel_boundary` / `enum_matrix` 无 START 行；19 条结果只到 17），
  同一轮 dma / adc / perf_dma / spif 完整 ⇒ 只有**逐项行数比对**才发现，`rx.lost` 只存在于
  `common/rlog.c` 的静态计数。修法方向（未改代码）：`itest peer` 收尾加 `rlog_lost()` 判据
  （丢了就报 relay-incomplete），或把环加大 / 加背压。另：`...` 截断（`RLOG_TEXT_MAX=119`）
  只出现在长 Assertion 行，属**设计行为**。
  证据 `integrated/runs/2026-10-28-peer-relay-ver/`。
- 落点 `qsh-test-run` §5 / §6 · `qsh-test-compare` §5 第 18 条。

**149. 跨核控制通道 TX FIFO 深度 1：对端未就绪窗口写入的帧无人排空 ⇒ 后续 `send()` 恒 `-ENOSPC`、命令全 `rc=-28`，只能重烧恢复**（G-ITEST-HWRESET-APP-IWDG-POLL-MBOX-DEADLOCK，2026-10-28 实测；修法已上板验证）

- **机制**：peer 控制通道配置为 `<&mbox 9 32 1 32 1>`（每方向**深度 1 项**）。
  `mbox_linkedsemi_send()` 在 TX fifo 满时 `general_fifo_put_size()` 返 false ⇒ `return -ENOSPC`，
  这一步**先于** `mbox_linkedsemi_peer_intr_set()`（`zephyr/drivers/mbox/mbox_linkedsemi.c:180-196`）。
  一帧落在**对端未就绪**窗口（cpu2 正在复位/启动）时，它占住唯一槽位而那次通知已丢失 ⇒
  **没有任何人再排空它**；此后每次发送都在 ENOSPC 处返回、**也不会**再置对端中断 ⇒ 通道**永久**不可用。
- **形貌**：cpu1 串口连续 `E: mbox: fifo full, channel: 9`；其后所有 `itest peer / hwreset / reset`
  均 `rc=-28`（ENOSPC），持续数分钟不自行恢复。1025 dump 控制通道 TX env 为
  `buf=0x100bfbb0 rd=1 wr=0 len=1 item=32`，`sw_fifo_full = abs(wr-rd)==len`
  （`modules/hal/linkedsemi/module/static_buffer/fifo.c:17`）⇒ 满。
- **与 #139 的边界（重要）**：#139「`fifo full` 是背压、消费侧到齐即无害」的前提是**消费侧会排空**。
  深度 1 控制通道在"对端未就绪"窗口写入的帧**没有排空者**，调用方重试**不能自救** ——
  重试同样卡在 ENOSPC，且不再发通知。⇒ 见到该行先看消费侧是否还活着：
  `itest` 全命令 `rc=-28` 而 cpu1 仍可交互 ⇒ 判本条，不是 #139 的背压。
- **修法（已上板验证，2026-10-28）**：`cmd_hwreset <x>` 改为
  ① 发完请求**不再碰 mbox** → `k_msleep(4000)`（覆盖复位/启动窗口）→ `itest_peer_wait_ready(10000)`
  （READY 走**共享 SRAM 心跳**，不经 mbox）；
  ② READY 命中后**只发一次** `ITEST_CTRL_RESET_INFO`（超时 3000）；
  ③ `req_cb` **只接受** `ITEST_CTRL_MODE_ACK`（校验 `type`），每次请求前 `memset(&req_ack)`。
  **"增加轮询次数 / 重发次数"不是修法** —— 深度 1 上重发只增 ENOSPC、且不解决存量帧；
  必须靠 READY 门**在发之前**确认对端能消费。
- **上板验证**：整条命令 **4.1 s** 返回（含 4 s 睡；`wait_ready` 即时命中而非超时）；
  `cpu2 reset_reason=9 (APP_IWDT_HART_RESET, watchdog) -> PASS`；第二次调用走
  `already reports app_iwdg reset; power-cycle…`（不重复发）；随后 `itest reset` 两核原因齐全
  （cpu1=3 / cpu2=9）、`itest peer app_iwdg` **16/16**；**4 份串口日志 `fifo full` 0 次**。
  判据 = 命令耗时 ≈4 s（不是 ~14 s 超时路径）+ 无 `fifo full` + 事后通道健康。
- **副现象 `reason=0`**：改前迟到的 ACK 在请求超时后才到，下一轮 `k_sem_reset` 把它丢弃 ⇒
  判词里的 `reason` 停在初值 0，**不是**对端没复位（对端自己的 boot 行是 9）。
  `req_cb` 不校验类型时任何 MODE_ACK 都能满足请求（潜在误匹配），本条修法一并收紧。
- **恢复**：通道无重置 API，**重烧两核**是唯一可靠手段。与 `qsh-debug/ref-debug-faq.md` 的
  "恢复性复位后 peer 组全塌"形貌近似（同样 `fifo full, channel: 9` + `rc=-28` + 重烧可救），
  但触发不同：本条由 `itest hwreset` 在窗口内发帧引起，那条由会话外的恢复性复位引起。
- 证据 `integrated/runs/2026-10-28-app-iwdg-ready-gate/`（`d4_hwreset_cpu{1,2}.log`、
  `d7_second_cpu1.log`、`d8_itest_reset_cpu1.log`、`command_results.txt`、`image_md5.txt`）；
  修复前 `integrated/runs/2026-10-28-app-iwdg-cpu1-arbitration/`（`c4_arb1_cpu1.log`、
  `mbox_dump.bin`、`events.log`）。落点 `qsh-test-run` §1 · `qsh-debug/ref-debug-faq.md`。

---

## Flash 分区与容量（2026-09-17）

**67. boot flash 物理只有 4 MiB，分区表是陈旧信息；唯一可写的 `rwfs` 落在 15 MiB（超芯片）**（2026-09-17）
- **容量证据只有 `flash1` 节点的 `reg = <0x8000000 DT_SIZE_M(4)>`**（4 MiB，用户裁定 S-5）。
  **分区表的 offset/size 不能当容量证据**——现分区表是从另一颗大容量 flash 抄来的（排到 32 MiB）。
- 4 MiB 内的 4 个分区（`sbl` / `sbl_env` / `a_sec_image` / `a_app_image`）**全是固件镜像区、
  无空闲可写段**；唯一带 `PMP_R|PMP_W` 的 `rwfs` 在 `0xf00000`（15 MiB）、**超出芯片**
  （既有 7 项 flash 读写用例正是"在超芯片地址上读写"）。
- ⇒ 今后任何 flash **写/擦**用例：要么承认走 15 MiB（现状），要么先与用户确认可牺牲的区段；
  **只读用例没有这个限制**。

---

## WDT 域（2026-09-17）

**74. `iwdt_calculate_load()` 两个 uint32_t 相乘先回绕 → 饱和判据恒假（死分支）**（2026-09-17 记录 / **2026-09-18 已修 + 用例改判**）
`zephyr/drivers/watchdog/wdt_iwdg_ls.c:43-48`（原）：`uint64_t ticks = timeout_ms * frequency / 1000;`
—— `timeout_ms` 与 `frequency` **都是 `uint32_t`**，乘法/除法都在 32 位内完成、结果才赋给
`uint64_t` ⇒ 饱和判据 `ticks > UINT32_MAX` **恒假（死分支）**。sec_iwdg/pmu_iwdg 的
`clock-frequency = 32768`（`lsqsh.dtsi`），回绕起点 = `131072 * 32768 == 2^32`。
- 修前实际语义（host 侧同式复现）：131071999 ms → **4294934**（64 位算式为 4294967263）；
  131072000 ms → **0**（64 位算式设想"溢出饱和到 0xFFFFFFFF"）；0xFFFFFFFF ms → **4294934**。
- **修复（2026-09-18）**：`wdt_iwdg_ls.c:43-51` 现为
  ```c
  uint64_t ticks = (uint64_t)timeout_ms * frequency / 1000;
  return (ticks > UINT32_MAX) ? UINT32_MAX : (uint32_t)ticks;
  ```
  显式 64 位提升 ⇒ 饱和判据 `ticks > UINT32_MAX` **可达**，超限即钳到 `0xFFFFFFFF`。
  修后语义：131071999 ms → **4294967263**；131072000 ms → **0xFFFFFFFF**；
  0xFFFFFFFF ms → **0xFFFFFFFF**。**饱和阈值 = 131072000 ms（≈ 36.4 h）**
  ⚠ **不是** 131072 ms —— 后者是旧的"32 位回绕起点"，两者**差 1000 倍**
  （档案 `DEFECT_ANALYSIS_2026-09-17.md §1.6` 已就地更正过这个错误）。
- **用例同步（已改判）**：`wdt_test/case_boundary` 的 3 项
  （`test_load_ticks_just_below_saturation` / `_saturation_boundary` / `_uint32_max_timeout`）
  及常量组（`wdt_boundary_test.c:50-55`）已改为 64 位语义、预期 PASS；
  `wdt_test/tests/COVERAGE.md` §2.2 脚注与 §3 饱和分支条目同步更新
  （原"死代码 / 未修 / 回绕周期 131072 ms"表述已作废）。
- **判据风险（保留提醒）**：这 3 项断言的是**当前驱动行为**；若日后有人把
  `(uint64_t)` 提升去掉，它们会 FAIL —— 这正是它们该有的判别力，不是假 FAIL。
- 状态：**已修**（驱动 + 用例双改判）。原 OPEN_ITEMS O-15 可收口。
- 可复用教训：拿"数学期望"当预期值前，先按 **C 整型提升/溢出语义**核算，或把式子抽到 host
  用相同类型复现（qsh-test-gen §1.6「边界常量必须有实测来源」的延伸）。

**100. 破坏性复位 case 的采集窗口按"标称超时"设 ⇒ 误判"没复位"（判据须取跨复位 `__noinit` 终态，或窗口 ≥60s）**（2026-09-20）
`wdt_test case_destructive_reset`（sec_iwdg）按 `run_destructive.sh` 的 18s（另两次 20s / 25s）采集，
串口在 `PHASE 0 complete, waiting for watchdog reset...` 之后**再无输出** ⇒ 初判"sec_iwdg 没复位"。
- **实际复位发生了**：GDB 读回 `__noinit test_phase` **终态 = 2**（只有 Phase 1 跑过才会写 2）；
  把窗口拉到 **90s** 才看到真正的重启在 PHASE 0 之后 **33.9s**（另一样例 4.1s ⇒ 延迟不确定）。
- 根因：`WDT_TIMEOUT_MS 2000` 是驱动给的**标称**值，sec_iwdg 的实际复位延迟受 IWDT 时钟/复位域影响
  可达 ~34s；**"窗口内没看到"≠"没发生"**。
- **判据（跨复位状态机通用）**：
  a. **首选 `__noinit` 终态**（`test_phase == 2` 等），不依赖在窗口内捕捉到重启；
  b. 只能看串口时，采集窗取**远大于标称超时**的值（≥60s），且**不得**按标称 2s 反推"是否发生"。
- 同类（"标称 2s、实际未知"的跨复位状态机）：`app_iwdg_cpu2_test case_reset`、`case_pmu_iwdg_full_reset`。
- 关联：#46/#47（sec_iwdg = HART 复位 / WDT flash boot 流程）· qsh-test-run §6 · qsh-test-compare §2 ·
  qsh-debug `ref-flash-variants.md` §2。

**102. `app_iwdg_cpu2_test case_reset` 的 flash 固化流不启动 cpu2（COM18 全静默）—— 2os 板上 bootrom 只引导 cpu1**（2026-09-20）
按 `run_reset.sh` 一次会话烧 cpu1@0x08000000 + cpu2@0x08100000、`--reset-and-run`，采 COM18（cpu2 uart5）
25s / 90s 均 **0 行**；COM16（cpu1）正常（`boot_cpu2: address: 0x10000000` + cpu1 supervisor + 2 项 ztest PASS）。
- 根因：cpu1 build `CONFIG_CPU2_BOOT_ADDR=0x10000000` 且 `# CONFIG_CPU2_IMAGE_HEADER is not set`
  ⇒ `boot_cpu2()` 只 `app_cpu_dereset_by_addr(0x10000000)`、**不搬运镜像**；启动日志只有一条
  `flash_image --exe_addr:0x10124000`（cpu1）。GDB 读 `0x10000000` = ELF magic、`e_entry=0x10000800`，
  **不是**本次构建的 cpu2 镜像 ⇒ **该 flash 流从未校准**（与 `run_reset.sh` 文件头自述的未校准项
  #1/#4"若 bootrom 不引导则按 §6.7.4 换 CPU1 构建变体"完全对上）。
- 事实：**这台 2os 板上 bootrom 只引导 cpu1**；cpu2 的镜像需**先 staging 进 RAM**（GDB `restore`
  或 cpu1 的 boot 搬运代码），**烧进 flash `0x08100000` ≠ 会自动起**。
- 判别顺序（cpu2 串口全静默时）：先 GDB 读 `0x10000000` 是否为**本次构建**的 cpu2 镜像
  （ELF magic + `e_entry` 对照该 case 的 `objdump`）→ 是 ⇒ 查固件；否 ⇒ 镜像从未被搬运上电。
- 关联：#47-#49（flash boot 流程 / 引导头 / GDB halt 阻止 bootrom）· SPEC_REFERENCE §6.7.3/§6.7.4 ·
  qsh-debug `ref-flash-variants.md` §2 · qsh-test-run §8。

**117. `acquire.iwdg()` 的采集窗口下界 = `clear()` 与采集线程的竞态；窗口过短 ⇒ 混入上一轮残片 / 静默假 PASS（判定对退化完全不敏感，只有归档完整性抓得到）**（2026-09-24）

`common/acquire.py::iwdg()` 两遍烧录法：prime 轮 → `ctrl_cap.clear()` → capture 轮。
**下界由 `clear()` 与采集线程之间的竞态决定，与判定逻辑无关**：窗口过短时，prime 轮的**收尾行**
会在 `clear()` **之后**才到达采集缓冲 ⇒ 混进本轮归档。
- **实测下界 = 11s**（两侧各复现 2 次）：**10s 两轮复现 BAD**（归档第 1 行 = 孤立的
  `PROJECT EXECUTION SUCCESSFUL`（prime 轮尾巴），第 3 行才是本轮 boot banner）；**11s 两轮干净**。
- **8s 更严重 = 静默假 PASS**：归档 = `[prime 轮完整残片 64 行] + [本轮：boot banner / ZT_BOOT /
  1 行 START]`，**本轮 capture 只跑到第 1 项**（末行 = `START - test_feed_within_window_no_reset`）；
  报告却按 **prime 轮残片**判 `PASS (18/18)`、两核 `SUCCESSFUL`。**被判定的是 prime 轮，capture 轮
  根本没跑。**
- **★ 本项真正的教训 = "判定对退化完全不敏感"**：`--case-timeout` 从 120s 一路压到 8s，**三个 case
  的 PASS/NOTE/MISSING 逐项结果一字未变**（全 PASS）⇒ **"逐项与基线一致"这条判据抓不到任何东西**；
  **只有归档完整性**能暴露退化。
- **归档完整性三判据**（每核独立，要求归档是「**一次、完整、从头到尾**」的运行）：**H1 头部完整** ——
  第一条 ztest 信号行必须是 `ZT_BOOT`（其前若出现 `START/PASS/FAIL/SKIP/INFO` 行 = "尾片段"）；
  **H2 唯一性** —— `ZT_BOOT <CORE>` / `Running TESTSUITE` / `PROJECT EXECUTION` 各**恰好 1 次**
  （>1 = 夹带了上一轮残留）；**H3 尾部完整** —— 最后一条非空行必须是 `PROJECT EXECUTION SUCCESSFUL`
  （否则窗口到点把收尾截断了）。判据脚本 `scripts/check_archive.py`（2026-09-24 迁出 `tmp/`；已**正反自测**：对既有
  `baseline120`(COMPLETE) 与 `probe8`/`probe10`(BAD) 的判定与人工读串口一致）。
- **增补（2026-09-24，单核适用性 · G-O35-1）**：`ARCHIVE: BAD` 有**两类**成因，引用前须先分清 ——
  ① **内容退化**（H1/H2/H3 真出问题，本项要抓的）；② **脚本口径误报**（**旧版** `tmp/check_archive.py`，
  **已于 2026-09-24 修复**）：**写死 `("CTRL","TGT")` 两口**、并把"`serial_<CORE>.log` 不存在"一律计 BAD，而**单核工程**的 case
  目录**本就只有** `serial_TGT.log`（`projects/<工程>/` 下 `cpu*` 子目录数 **1 = 单核**，cpu1=target；
  **2 = 双核**才有 `serial_CTRL.log`(cpu2)）⇒ **单核恒报 `[CTRL] MISSING` / `ARCHIVE: BAD`**，
  与归档是否干净无关。**判据**：应核几口由**工程核数**决定（**脚本现已自动判定**，见末句），**单核只核
  TGT**（H1/H2/H3 本身不因单核失效）；**"判 BAD 先分成因"仍是要做的动作**。实测 `i2cf_test_case_default`（原归档未入库） = `[CTRL] MISSING` + `[TGT] OK
  lines=86` ⇒ 整体 BAD；基线快照 `tmp/o35_base/i2cf_test_case_default` **同形貌** ⇒ 属 ② 非 ①。
  **危害**：24 个工程中 **19 个是单核** ⇒ 会把其正常归档**一律误判为坏归档**，进而诱使放弃在这些
  工程上做归档核验 —— 而那是本项**唯一**的退化探测器。**已修（2026-09-24）**：脚本迁至
  `scripts/check_archive.py`，**核集合由工程决定**（1 = 单核只核 TGT）、解析不出工程时退回按实际
  日志枚举并打 `[NOTE]`、**零日志 fail-closed**（`[ERR]`/rc=2，不再静默判 `COMPLETE`）；**上述误报
  现象留痕不删**。**仍存的口径边界**：按 ztest **原生 D1 文法**核 ⇒ **D2 token 型**工程仍会一律报
  BAD，须按工程文法人工核。操作面见 `qsh-test-run` §4.2。来源：`o35-hw-discriminator.md`（原归档未入库） §4.2。
  **增补 2（2026-09-24，崩溃与 BAD 同码 —— 已修）**：迁移后曾暴露两条缺陷，**均已修**（现象留痕不删）：
  ① **编码**：非 UTF-8 输出通道（重定向 / 管道 / 被捕获 ⇒ `sys.stdout.encoding` = `gbk/cp936`）下打印
  含 `⇒` 的 `[工程] …` 行抛 `UnicodeEncodeError`、**无判定输出**（无参数打印 `__doc__` 亦崩）；现存以
  `sys.stdout.reconfigure(encoding="utf-8", errors="replace")` 一处覆盖两条路径（同 **#91** 家族）。
  ② **★ 更要紧的：退出码语义**。原脚本 **rc=1 = `BAD`**，而 Python 未捕获异常**默认退 1** ⇒
  **崩溃与"真判到 BAD"同码、不可区分**（现由 `try/except BaseException` 兜住）。**定案四分**：
  `0 = COMPLETE` / `1 = BAD` / `2 = 用法·零证据` / **`3 = 内部错误`**（`[ERR] 内部错误（非判定结果）`
  走 stderr）。**判据：见 `rc=3` 即"没判"**，不得采信、不得当日归档结论用。
  **增补 3（2026-10-12，H2/H1 对多套件·D2 工程的口径误报 —— 待修）**：全量回归时对全部 PASS case 跑归档核验，
  多套件 / D2 工程**一律**报 `ARCHIVE: BAD`，属**口径误报而非内容退化**，引用前须与本项要抓的退化区分开：
  ① **H2「Running TESTSUITE 恰 1 次」对多套件工程误报**（G-ARCH-H2-1）：一个核跑**多个不同 suite**
     时该行本就有多条（实测 mbedtls **6** 次〔cipher/ecc/hash/thread_safety/robustness/rsa〕、otbn **4** 次、
     qspi **3** 次、otbn_selftest **2** 次）⇒ `n_suite != 1` 恒命中。**修法方向**：H2 改「**不同** suite 名
     **去重后 ≥1**」（按 suite 名集合计数，不按行数）。
  ② **H2 对 D2 token 型工程误报**（同一处待修，承上文「仍存的口径边界」）：D2 工程按自定前缀文法输出、
     **没有** `Running TESTSUITE` 行 ⇒ `n_suite = 0` 报 BAD（实测 mbox **0** 次）。**修法方向**：按工程文法
     分派（D2 工程不按 ztest D1 文法核）。
  **危害**：把**正常归档**误判成坏归档 ⇒ 诱使放弃在这些工程上做归档核验 —— 而那是本项**唯一**的退化探测器
  （"判定对退化完全不敏感"）。**操作面**：`qsh-test-run` §4.2。**证据**：当轮实测（本轮归档核验普查）。
  **增补 3b（2026-10-12，「头污染」sub-mode —— 判定无误，但会误触 H1）**（G-ARCH-H1-1）：`otbn_delegation_test
  case_throughput`（PASS 1/1）归档**头 3 行**是上一轮 `INFO bench:`，其后才是 `*** Booting` → `ZT_BOOT` →
  **完整 capture 轮** → `SUCCESSFUL` ⇒ H1 报"尾片段"。**定性**：capture 轮**完整**（ZT_BOOT→suite→SUCCESSFUL）
  ⇒ **判定无误**、非假 PASS；属 `acquire` 的 `clear()` 与采集线程**竞态残留**（本项家族，方向是**"头污染"**
  不是"尾片段/假 PASS"）。**与增补 3 ① 的区分**：多套件是"`Running TESTSUITE` 多于 1 次"，头污染是"`ZT_BOOT`
  之前已有测试项行"。判读时先确认 capture 轮本身完整，再决定是否按退化处理。来源 当轮实测。
- **处置（本轮，只本工程）**：`projects/app_iwdg_cpu2_test/tests/run_test.py` 的 `--case-timeout`
  `default` **120 → 30**（= 实测下界 11s 的 ~3 倍，留裕量）；回归耗时 **12.3 → 3.1 min**。
  **`common/` 未改**（按既定口径"只调本工程默认值，不动公共层"）。
- **待评估（本项的核心悬置项）**：走"**两遍烧录 + `clear()`**"的**其它工程同样有该竞态** —— 只是
  它们的采集窗远大于自身用例时长、**尚未暴露**。**建议另立事项评估公共层 `clear()` 是否要加
  "清空后确认无残留"**（治本），而非逐个工程调默认值。
- **可复用教训**：窗口取值**贴边界不可靠**（它是竞态，11s 只是"本次两轮都干净"）⇒ 取实测下界的
  数倍；且**跨轮对比前先核归档完整性**（H1/H2/H3），别只看"逐项结果一致"。
- 关联：#100/#102（本工程"采集窗按标称值设"的同族）· #88（产物/证据新鲜度同族）· `qsh-test-run` §4.2 ·
  `board-2026-09-24.md`（原归档未入库）「事项 ②」。

**148. `app_iwdg` 的 quick 两套依赖互斥的 DT 属性 ⇒ 单镜像不能同时满足；`CONFIG_WDT_DISABLE_AT_BOOT=n` 不等于装狗**（G-ITEST-MERGED-DT-PROP-GAP，2026-10-28 实测）

- **实测**（合并集 `itest peer app_iwdg`，cpu2）：`app_iwdg PASS 16/16`；`app_iwdg_quick FAIL 0/1`
  （`IWDT_LOAD=0 after quick-enable(60000ms), expected 1966080`，`app_iwdg_quick_test.c:56`）；
  `app_iwdg_quick_invalid FAIL 0/1`（`ready is true`，期望设备未就绪，`:41`）。同一镜像内**稳定复现**，
  与总线/时序无关。
- **根因**：quick 两套的前提是同一条 DT 属性的**互斥取值** —— `quick-enable;` +
  `quick-timeout-ms = <60000>`（正常分支：`IWDT_LOAD = 60000×32768/1000 = 1966080`）vs
  `quick-enable;` + `quick-timeout-ms = <0>`（`iwdt_init()` 打 `quick-timeout-ms must be > 0`
  并返回 `-EINVAL`，设备保持 unready）。standalone 工程**按 case 各带一份 overlay**
  （`tests/case_quick_enable/controller.overlay` / `tests/case_quick_invalid/controller.overlay`）；
  合并镜像只有一份 overlay，**结构上不可能同时满足**。
- 合并 overlay 只有 `&app_iwdg { status = "okay"; }` ⇒ `device_is_ready()` 为真、主套件 16 项全过，
  但 `cfg->quick_enable` 为假 ⇒ `iwdt_init()` 不开狗，`IWDT_LOAD` 保持 0。
- **`CONFIG_WDT_DISABLE_AT_BOOT=n` 不是"装狗"**：它只决定 `iwdt_init()` 是否调 `iwdt_ls_disable()`
  （`wdt_iwdg_ls.c:177`）。武装只有两条路：DT `quick-enable` 分支（`:180-195`，写 `IWDT_LOAD` +
  `IWDT_CTRL = RST_EN|EN`）或运行期 `wdt_install_timeout()` + `wdt_setup()`。
  **判据**：`<build>/zephyr.dts` 的 `app_iwdg` 节点有无 `quick-enable` / `quick-timeout-ms`，再看
  `.config`；只看 `DISABLE_AT_BOOT` 会把"没装狗"读成"已开"。
- **处置**：quick 两套**不进合并集**（`integrated/sets/itest_all/cpu2/CMakeLists.txt` 只编
  `app_iwdg_test.c` + `app_iwdg_reset_test.c`），覆盖留在 standalone 的 per-case overlay；
  主套件 `app_iwdg`（16 项）与破坏性状态机 `app_iwdg_reset_main()` 已并入，后者经
  `itest hwreset app_iwdg` **单步仲裁**驱动（cpu2 侧只装狗；裁决在 cpu1，见 #150）。**判读纪律**：若 quick 两套又被编进某一镜像，其 FAIL 是
  结构性的、**不是回归**。
- **正反自测（2026-10-28）**：反例 = 仅 `status="okay"` 的 overlay + quick 两套编入 ⇒ 两套 FAIL
  （命中）；正例 = 两个 standalone case 的 overlay 各自带所需属性 ⇒ 判据在其工程下成立（不误报）；
  主套件不读 quick 属性（只 `DEVICE_DT_GET`）⇒ 不进判据、16/16 不被误判。
- 关联：`qsh-test-validate` §2（合并 set 的 DT 属性依赖 · 必查）· `integrated/sets/itest_all/COVERAGE.md`
  §未并入 / §破坏性复位 · 证据 `integrated/runs/2026-10-28-t4b-app-iwdg/a4_peer_app_iwdg_cpu{1,2}.log`。

**150. `itest hwreset app_iwdg` 是 cpu1 单步仲裁：cpu2 的 `__noinit` phase 在 APP_IWDT 复位后读回 0 ⇒ 两步协议取不到 PHASE 1，勿再按两步调用**（G-ITEST-APP-IWDG-SINGLE-STEP-ARBITER，2026-10-28 一条命令实测 PASS）

- **现实现（交付路径）**：`integrated/core/itest_shell.c` 的 `cmd_hwreset app_iwdg`（`ITEST_HAS_PEER_CTRL`
  分支）分四步，**一次调用拿裁决**：
  ① `ITEST_CTRL_RESET_INFO`（超时 2 s）读 cpu2 baseline；若已是 `9` ⇒ 打
  `cpu2 already reports app_iwdg reset; power-cycle the board…` 并返 `-EBUSY`（否则分不清新旧复位）；
  ② 发 `ITEST_CTRL_HWRESET`（`arg0=ITEST_HWRESET_APP_IWDG`）请 cpu2 装狗（cpu2 侧 `i2c_mode.c` →
  `app_iwdg_reset_main()`：`PHASE 0: install 2000 ms timeout, will NOT feed, expecting HART reset` →
  `PHASE 0 complete, waiting for app_iwdg reset...`）；
  ③ `k_msleep(4000)` + `itest_peer_wait_ready(10000)` —— READY 走**共享 SRAM 心跳，不经 mbox**
  （深度 1 的控制通道在复位窗口写帧会永久占槽，见 #149）；
  ④ READY 后再发**一次** `ITEST_CTRL_RESET_INFO`（3 s），`reason==9` ⇒
  `[itest] app_iwdg reset: cpu2 reset_reason=9 (APP_IWDT_HART_RESET, watchdog) -> PASS`。
- **实测（2026-10-28 23:50，set-1 全量回归）**：baseline `cpu2 was reason=3`，一条命令 **≈4 s**
  直接 PASS；cpu2 侧序列 = `Reset reason: 3 / test_phase: 0` → PHASE 0 装狗 →
  `PHASE 0 complete, waiting for app_iwdg reset...` → 新 boot `[itest] cpu2 boot: reset_reason=9`
  → **无 `PHASE 1`**（cpu2 不做裁决）。证据
  `integrated/runs/2026-10-28-set1-full-regression/d4{a_baseline,b_verdict}_cpu{1,2}.log`、
  `destructive_cpu2_decoded.log:45-53`、`command_results.txt`（`D4b_verdict hit=True`）。
- **机制背景（保留，勿按它再设计两步调用）**：cpu2 的 APP_IWDT 是 **HART 复位**，会清掉 SRAM 里
  `__noinit` 段的 phase ⇒ 第一步写下的 phase 复位后读回 0，第二步仍走 PHASE 0、再复位一次，
  **永远到不了 PHASE 1**（2026-10-28 `t4b-destructive` 实测：第二次调用 `Reset reason: 9` 但
  `test_phase: 0, phase0_passed: 0`，全程无 `PHASE 1:` / `APP_IWDG_RESET_PASS`）。
  已排除两条解释：Zephyr 自身 bss 清零（`noinit` 起 `0x10080b80`，在 `__bss_end 0x10080b54` 之外）、
  镜像重拷（cpu2 image header `length=0x3F000`，`test_phase@0x100921a8` 不在其中）。
  对照：cpu1 的 `sec_iwdg` 同类状态机复位后读到 `test_phase: 1` 并 PASS ⇒ 是 cpu2/app_iwdg 路径特有。
- **2026-11-13 增补（新用例复用了同一无效前提 + 失败会话的通道形貌，G-ITEST-APP-IWDG-RESET-NOINIT-LOST）**：
  - **新用例**：`apps/itest/driver_test/cpu2/src/test_app_iwdg_reset/app_iwdg_reset_test.c` 又按
    「装狗前写 `__noinit` magic `0x41505744` → 复位后 `SYS_INIT(APPLICATION,95)` 读回 magic 相等就判
    PASS」设计（Phase 0 装 1000 ms 后 `k_sleep(K_FOREVER)`，永不给 ztest 收尾机会）。
    上板实测两轮（先跑 `run all` 后一轮 / 干净 boot 一轮）：cpu2 串口有
    `app_iwdg armed (1000 ms)` → 复位后 `reset_reason=9 (APP_IWDT_HART_RESET, watchdog)` →
    `peer ready`，但**始终没有** `[itest] APP_IWDG_RESET: PASS/FAIL` 行。复位后 GDB 读
    `app_wdt_magic@0x10088e80` = **`0x00000000`**（固件在装狗前确实存了 `0x41505744`，反汇编已核）
    ⇒ **cpu2 的 APP_IWDT HART 复位清 SRAM `__noinit`**，与本节上半段同一机制（该段已排除 Zephyr 自身
    bss 清零与镜像重拷）。**该用例的 Phase 1 前提在 cpu2 上不成立**。
  - **规则（生成期）**：cpu2 的破坏性复位用例**不得**用 `__noinit` 承载跨复位判据。裁决只能放在
    **复位不到的那一核**（cpu1，经 READY 后的 `ITEST_CTRL_RESET_INFO` 读 `reset_reason`，即本节上面的
    单步仲裁），或换复位后能重放的载体（cpu1 单核组）。生成侧登记在
    `qsh-test-gen` `ref-gen-guard-rules.md` 第 37 条。
  - **会话形貌（同样是设计内结果，不是用例失败）**：cpu1 侧恒
    `peer session NOT opened for 'app_iwdg_reset' (ready=0 pair=1 hello=0 start=-71)`（干净 boot）/
    `start=-116`（`run all` 之后）→ `cpu2 results are incomplete …` →
    `===== cpu2 app_iwdg_reset: INCOMPLETE =====`；cpu2 复位后重新 `peer ready`，再收到重试的 resync 时
    打 `resync START without a verified HELLO session -> NACK`。原因 = HELLO 会话建立在复位前，hart 一复位
    会话即失效 ⇒ 破坏性复位组在 cpu1 侧**结构性**拿不到 cpu2 的 PASS 裁决。**判读**：这条 `INCOMPLETE`
    先看 cpu2 有没有裁决行；**没有** ⇒ 判据载体不成立（上一条），不是"结果丢失"，补采集/重跑都不会变。
  - **通道形貌（#149 同族，触发者不同）**：若前面跑过 `itest run all`，失败会话的重试循环持续往
    深度 1 的控制通道写帧 ⇒ cpu1 刷 `mbox: fifo full, channel: 9`（实测 **2105 行 / 146 s**）且
    **不自行恢复**；其后 `itest run i3c` cpu1 本地 34/34 但组行 `done -> INCOMPLETE`、
    summary `incomplete=2`。**干净 boot 不先跑 `run all`** 时无洪泛，复位后 `itest run i3c` 组行
    `done -> PASS`、summary `PASS 69/69`（cpu1 本地 34 + cpu2 35）。
    ⇒ 见连续 `fifo full, channel: 9` 先按 #149 判控制通道已死，**重烧**是唯一可靠恢复；
    这里的 `done -> INCOMPLETE` 是通道产物，不是被测组失败。
- **判据 / 纪律**：① 交付路径只认上面那条单步 PASS 行；② cpu2 侧出现 `PHASE 1: after reset`
  或需要"再调一次"的是**旧两步协议 / standalone `app_iwdg_cpu2_test`**，不是本套；
  ③ 返回 `-EBUSY` 不是失败，先断电再测；④ 不要照搬 cpu1 `sec_iwdg` 的两步流程到 cpu2 目标；
  ⑤ **新写 cpu2 破坏性用例前先问"判据存在哪个 RAM 里"** —— 存 cpu2 的 `__noinit`/`.bss` 都会被
  APP_IWDT 复位清掉（见上面增补）。
- 关联：`integrated/sets/itest_all/COVERAGE.md` §破坏性复位 · `qsh-test-run` `ref-run-traps.md`
  （破坏性 WDT 段）· `qsh-test-gen` `ref-gen-guard-rules.md` 第 37 条 · `qsh-test-compare` §2 ·
  #148（同套件的 quick 两套不入集）/ #149（深度 1 控制通道被一帧占死）。

**151. `sec_iwdg`/`pmu_iwdg` 的跨复位状态机：phase 存在 `__noinit`（跨重烧存活），且 PHASE 1 裁决后 `k_sleep(K_FOREVER)` 永久占用 shell 线程 ⇒ 裁决必须是该破坏性目标的最后一步，之后重烧**（2026-10-28 实测）

- **状态机位置**：`projects/wdt_test/cpu1_wdt_test/src/{wdt_destructive_test.c,wdt_pmu_reset_test.c}`，
  phase 存 `__noinit`。烧录器只写 flash、不写 NOLOAD 段，**复位也不清 RAM** ⇒ 上一次会话留下的
  `phase=1`（已装狗、未复验）或 `phase=2`（已裁决）会跨"重烧 + 复位"存活。
- **两种残留形貌（现树都已有处置，但只能用输出识别）**：
  - `phase == 2` ⇒ 下次调用打 `PHASE 2: stale noinit state (test_phase=2), no test ran this boot;
    clearing and restarting from PHASE 0`，**同一次调用**落回 PHASE 0 装狗（两处实测：
    `integrated/runs/2026-10-28-verify-reset-echo/phase6{a,b}_clean_attempt1_arm_cpu1.log:9`、
    `…/2026-10-28-set1-full-regression/{d2a_arm,d3a_arm}_cpu1.log`）。
  - `phase == 1` 且本次 `reset_reason` **不是**看门狗来源 ⇒ 打 `STALE: phase==1 but reset_reason=… is
    not a watchdog reset; …restarting from PHASE 0`，清零后重来、**不打裁决**
    （`wdt_destructive_test.c` 的 phase==1 分支）。该分支是 2026-10-28 加的；归档里**尚未见实测触发**
    （只观测到 PHASE 2 路径）⇒ 引用时按"已实现、待触发验证"。
  - 历史形貌（该检查加入前）：重烧后首次调用直接进 PHASE 1，拿烧录复位原因 `3 (CPU_FULL_RESET)`
    比对期望 `6/4` ⇒ 假 `FAIL` + `k_sleep(K_FOREVER)`，此后 `itest` 累计 120 s 零字节。
- **PHASE 1 裁决必然挂住 shell**：裁决函数无论 PASS/FAIL 都 `test_phase = 2` 后
  `k_sleep(K_FOREVER)`（`wdt_destructive_test.c` 裁决尾部；pmu 同构）。命令**不返回**，
  shell 线程被永久占用 ⇒ 这一条破坏性目标到此为止。
- **实测顺序（2026-10-28 set-1）**：`d2c` sec_iwdg 裁决 PASS → **整片重烧** `d2_restore` →
  `d3a` pmu_iwdg 装狗 → `d3c` 裁决 PASS → **再整片重烧** `d3_restore` → 才跑 `d4` app_iwdg。
  （`integrated/runs/2026-10-28-set1-full-regression/events.log:65-95`）⇒ **一条 sec/pmu 裁决 = 一次
  "装狗 → 复位 → 裁决 → 重烧"完整循环**，两个目标不能在同一镜像生命周期里连做。
- **纪律**：① `app_iwdg`（单步、不挂 shell，见 #150）可排在 destructive 阶段前面；
  ② `sec_iwdg` / `pmu_iwdg` 的**装狗与裁决成对**执行，裁决放最后，之后立即重烧；
  ③ **别假设"上一次会话应该清过"**：2026-10-28 set-1 轮 `d2a` / `d3a` 开头都先打
  `PHASE 2: stale noinit state (…)` 才落回 PHASE 0（残留确实存在、清理分支有效）；
  `STALE:` 分支（phase==1 + 非看门狗来源）本轮**未触发**。
- **判据**：看到 `PHASE 1: after reset` 而 `Reset reason` 是烧录/上电原因 ⇒ 状态残留，不是硬件结论；
  K5/K6 以 `PHASE 0: install …` 那一轮为准。采不到裁决时先怀疑"shell 已被上一次裁决占死"，
  再怀疑固件。
- **双向自测（2026-10-28）**：正例（残留误判形态）`integrated/runs/2026-10-28-verify-reset-echo/cpu1_console.log:1591-1595`
  = `Reset reason: 3` + `test_phase: 1` + `PHASE 1` + `FAIL: reset_reason == 3`；反例（合法裁决）
  同目录 `p6_cpu1_decoded.log:93-96` = `Reset reason: 6` + `test_phase: 1` + `PASS` ⇒ 判据只命中前者。
- 关联：`qsh-test-run` `ref-run-traps.md`（破坏性 WDT 段）· `integrated/sets/itest_all/COVERAGE.md`
  §破坏性复位（stale 保护段）· #46/#47（sec_iwdg = HART 复位 / WDT flash boot 流程）· #100（采集窗
  按标称值设）· 证据 `integrated/runs/2026-10-28-set1-full-regression/`（`command_results.txt`
  D2b/D2c/D3b/D3c、`events.log`）、`…/2026-10-28-verify-reset-echo/`。

---

## SPI filter / pfr_tpm 域（2026-09-17）

**78. `spif_add_cmd()` 表外野写：命中"命令已在固定表"分支时用过期索引算写地址（P0，2026-09-18 已修；数值已更正）**（2026-09-17 记录 / 2026-09-18 更正数值并修复）
`modules/lib/pfr_tpm` 的 `spif_add_cmd()` 在"命令已存在于固定表"分支用**过期 `idx`**计算写地址
`table_base + idx * 4`（`spi_filter.c:884`；`spif_add_cmd_with_dummy` 同型在 `:938`）。
**数值更正（2026-09-18）**：过期 `idx` = `-ENOSR` = **-63**（本项目 picolibc；**`-28` 是 `ENOSPC`，旧记录有误**）
⇒ 偏移 **-252 字节（-0xFC）**，写到 `SPIF_CMD_BASE - 252` 的**表外寄存器**；spif1 落点 =
**`0x4006FF30`**（落在 RTC 块 `0x4006FC00..0x4006FFFF`），**不是旧记录的 `0x4006ff90` / `-112`**。
- 触发条件：任何"传一个 DT 默认命令值"的自然写法都会命中该分支（**负向模式：断言成功 ≠ 行为正确**，
  反而污染实机寄存器）。
- 写 spif 测试时：改用 `spif_add_general_cmd()`（无该分支），并在用例内以 `spif_cmd_in_fixed_table()`
  **显式断言所选命令不在固定表内**，从源头规避。
- **修复（2026-09-18）**：两处写址改用固定表循环变量 **`off`**（即 `table_base + off * 4`，`off ∈ [0,30)`）。
  原 `idx` 是第一个扫描循环失败后残留的 `-ENOSR`，而固定表槽位号的唯一正确来由是 `off`。
  **已加回归护栏（2026-09-18 F1 波）**：`spif_test` 的 `cmd_table_add_remove` 末尾新增"固定表分支"段
  —— 用 `spif_set_cmd_by_idx()` 只改 HW、不动 SW 镜像 `fixed_cmd_tab[]` 制造 HW/SW 不一致，再调
  `spif_add_cmd(0x03)`，断言目标槽 `CMD` 回写且 **`EN==1`**（修复前 EN 保持 0 ⇒ 该段必 FAIL）。
  详见 `spif_test/tests/COVERAGE.md`「跳过项」首行 + `cmd_table_add_remove` 行。
  ⚠ 该段**只断言 `CMD`/`EN` 两个字段**（`spif_cmd_t` union 未清零，见缺陷 #20）。
- 可复用形态（**过期索引/变量作写地址**）已登记 qsh-driver-review §1.8 P0 清单 + qsh-test-gen §1.6。

---

## 驱动 / 硬件 / 工具 / 用例（2026-09-18 登记）

**79. `pwm_ls.c` 的 `resets` 成员声明与实例初始化项守卫不对称 → `CONFIG_RESET=n` 时编译失败**（2026-09-18）
`zephyr/drivers/pwm/pwm_ls.c` 的 `ls_pwm_config` **成员声明**带
`IF_ENABLED(CONFIG_RESET, (struct reset_dt_spec reset;))`（`:44`），而实例初始化项
`IF_ENABLED(DT_INST_NODE_HAS_PROP(n, resets), (.reset = RESET_DT_SPEC_INST_GET(n), ))`（`:158`）
**没有同样的守卫** ⇒ `CONFIG_RESET=n` 且 DT 节点有 `resets` 属性时，为不存在的成员做指定初始化
→ 编译失败。本板 `CONFIG_RESET` 默认 `y`（`dma_test` 未显式写也是 `y`）⇒ 当前**潜伏**，
一旦有人在 prj.conf 关掉 RESET 才暴露。
- 判据（跨驱动通用）：**带 `resets`/`clocks` 的 DT 节点，其驱动的 config 成员声明与实例初始化项
  守卫必须对称**；写新工程 prj.conf 前显式核对被测驱动 init 引用的 CONFIG 开关与 DT 属性守卫。
- 本工程处置：prj.conf 显式 `CONFIG_RESET=y` 规避；**未改上游**（纪律"发现缺陷只登记不修"）。
  细节见 `projects/pwm_test/tests/COVERAGE.md` §6。

**80. `spi_ls.c` 缺陷簇：P0 空指针解引用 / 同指针重配静默改频 / 分频循环越界 / 同步路径重复 complete**（2026-09-18 记录，只登记不修改）
`zephyr/drivers/spi/spi_ls.c` 四处独立缺陷（写 SPI 用例前必读）：
1. **P0 空指针解引用**：`spi_ls_configure()` 的 `-ENOTSUP`（半双工 `:72-75`、TI 模式 `:77-80`）与
   `-EINVAL`（超频 `:118-121`）都在 `ctx->config = config`（`:140`）**之前**返回；
   `spi_ls_transceive()` 走 `goto done` → `spi_context_release(ctx, err)`，在 `CONFIG_SPI_ASYNC=n`
   下执行 `ctx->config->operation`，而**首次调用** `ctx->config == NULL`（dev_data 零初始化、
   `spi_context_lock` 只写 `owner`）⇒ **load access fault**，固件进异常入口、串口静默、整轮套件中断。
   ⇒ 错误路径用例必须**先成功配置一次**建立 `ctx->config` 再触发错误分支。
2. **同指针重配静默改频**：`spi_ls_configure()` `:64-70` 在 `spi_context_configured()`（**指针比较**）
   早退之前就无条件 `SPE=0` + `BR ← scaler[0]`（=/8）⇒ 用**同一个 `spi_config` 指针**第二次
   `spi_transceive`，实际波特率被静默改成 `clock/8`（本板 9.375 MHz），无任何日志。
3. **分频循环越界**：`spi_ls.c:123` 循环上界写成 `i <= ARRAY_SIZE(scaler)`（数组长 6）⇒
   `frequency < clock>>8`（本板 < 292968 Hz）时越界读 `scaler[6]` 并写入不可预测的 BR。
   ⇒ 分频表下界取 `292968`。
4. **同步路径重复 complete（P0）**：`spi_ls_transceive()` 先 `spi_context_wait_for_completion()`
   （`:359`）、紧接着又 `spi_ls_complete()`（`:360`），后者 `:274` 调 `spi_context_complete()` ——
   非 ASYNC 下**无条件 `k_sem_give(&ctx->sync)`**（`spi_context.h:209-212`）⇒ 每完成一次传输
   `ctx->sync` 残留 1 个令牌。主设备侧因 ISR 把线程饿死到传输结束而**表象正常**，只有从设备侧暴露
   （返回后 `spi_ls_complete()` 立刻 `SPE=0`，等不到主机时钟）。对照 `spi_gd32.c:400-406`
   （同为 STM32-like SPI）：同步模式**不再** complete。
- 本工程处置（`spi_test`）：错误路径用例先 `spi_arm_instance()`；分频下界取 `292968`；第 2 条做成
  `reconfigure_same_cfg_prescaler` **刻意固化**；从设备侧加带运行时自检的
  `lb_drain_stray_sync()` 清残留令牌（**驱动修好后应整体删除**）。
- 共 11 条观察记在 `projects/spi_test/tests/COVERAGE.md`；**未改上游**。
- 可复用教训：**"配置失败的返回值检查必须早于任何已落地副作用"**；判据 = "返回值语义
  （`0` vs 有界超时 `-115`）反推对端是否真在等"（`debug-knowledge` mcu 域）。

**81. lsqsh 所有 GPIO 端口默认 `status = "disabled"` → CS/中断脚在非 GPIOA 端口时设备静默不就绪**（2026-09-18）
`lsqsh.dtsi` 里每个 GPIO 端口节点都带 `status = "disabled"`（`:183` gpioa、`:264` gpioj …）。
`spi_ls_init()` → `spi_context_cs_configure_all()`（`spi_ls.c:462` / `spi_context.h:220-236`）对每个
`cs-gpios` 条目做 `if (!device_is_ready(cs_gpio->port)) return -ENODEV;` ⇒ **CS 所在端口未使能时
`spi_ls_init` 直接失败，设备静默 "not ready"（无任何日志）**。
- 实例：`spi_test` 的 `spi2` → CS 在 `gpioj 15`，板级 `cs-gpios` 给出但 overlay 未使能 `&gpioj`
  ⇒ `spi2` 不可用；补 `&gpioj { status = "okay"; }` 后恢复。
- 防再犯：新工程 overlay 前先查外设的 `cs-gpios`/中断/复位引脚落在哪个端口，**该端口须显式
  `status="okay"`**（公共层 `common/gpio_toggle.dtsi` 只使能 `&gpioa`）。判据见 qsh-test-gen §1.0。

**82. `spi1/spi2` 与 `spi3/spi4` 是两个不同驱动（`spi_ls.c` vs `spi_dw.c`）；启用 DW SPI 实例须同时带 `&dmac2` + `timing-calibration-disabled`**（2026-09-18）
- **归属看 compatible，不看实例号连续性**：`lsqsh.dtsi:1179-1234` —— `spi1@4008a000` / `spi2@4008a400`
  是 `linkedsemi,ls-spi`（`spi_ls.c`，`DT_DRV_COMPAT linkedsemi_ls_spi`）；`spi3@4006e000` /
  `spi4@4006e400` 是 **`snps,designware-spi`（`spi_dw.c`）**。SPIF 通路：`spif3.spi = <&spi4>`
  （`modules/lib/pfr_tpm/include/lsqsh_pinctrl_pfr_tpm.dtsi:1063`）、`spif1/2 → spi3` ⇒ pfr 的
  `spi_master_communication` 走 **DW SPI**，与 `spi_ls.c` 无关。
- **使能 `spi3`/`spi4` 的两条硬依赖**（缺一即 `west build` rc=1）：
  ① `spi_dw.c:2221` 的 `DEVICE_DT_GET(DT_INST_DMAS_CTLR_BY_NAME(inst, rx))` 要求 `dmas = <&dmac2 …>`
  的控制器**已使能**，且 `CONFIG_DMA_DW_LLI_POOL_SIZE`（`drivers/dma/Kconfig.dw_common:11`）只在
  DW DMA 编入时才有定义 ⇒ overlay 加 **`&dmac2 { status = "okay"; };`**（回环本身不走 DMA，
  走 `spi_dw.c:692-817` 通用 IRQ 通路）。
  ② `spi_dw.c:467-469` 在 master 且未禁用幅度校准时下标访问
  `info->timing_calibration_delay_arr[config->slave]`，该数组由 `DT_INST_FOREACH_CHILD_STATUS_OKAY`
  （`:2161-2163`）生成 —— **无子节点 ⇒ 空数组 ⇒ 越界读** ⇒ overlay 加
  **`timing-calibration-disabled;`**（binding `snps,designware-spi.yaml` 有此布尔属性）。
- **NSS/片选复用宏的命名变体**：该 SoC 片选叫 **`CSN`**（`SPI3_CSN0_FUNC2_PG13_PINMUX` /
  `SPI3_CSN1_FUNC2_PG12_PINMUX`，`lsqsh-pinctrl_func_2_3_4.h:119-120`），与板级
  `&spi3 cs-gpios = <&gpiog 13>, <&gpiog 12>` 逐脚对应 ⇒ **spi3 有片选复用**。判定某外设
  "有/没有某类复用"必须按**关键字全集**检索（`NSS|CSN|CS|SS|FSS|片选`），勿只搜 `NSS`。
- 主从方向：`spi_dw.c:407-411` 要求 DT `serial-target` 才允许从模式，而全树 `.dts/.dtsi/.overlay`
  里该属性**出现 0 次**（spi3/spi4 在所有用例中都是 master）⇒ 唯一有证据支持的回环方向 =
  **`spi3`(DW)=master / `spi1`(LS)=slave**；`spi3` 可当从设备属"未证伪"（证据强度降权）。

**83. "配对控制器"让渡引脚：pfr_tpm 的 `pinctrl-noinit` 与 SPIF master 的配对 SPI `pinctrl-0` 是同一坑的两个实例**（2026-09-18）
pfr_tpm 模块把若干控制器标为某滤波器的**配对控制器**，其引脚默认归滤波器所有；一旦把该控制器
**挪作他用（上游 master）**，这层假设不再成立，必须显式解除。**不解除不报错、不编译失败，只会静默无波形**。
- **I2C 侧（`pinctrl-noinit`）**：模块 dtsi（`lsqsh_pinctrl_pfr_tpm.dtsi:899-902`）给 `i2c1..i2c4`
  一律标 `pinctrl-noinit`，而 `i2c_ls.c:901` 是 `if (!dev_config->pinctrl_noinit) { i2c_ls_pinctrl(...); }`
  ⇒ 该实例 SCL/SDA 停在上电默认态（GPIO/模拟），控制器根本没有引脚。症状伪装成"接线错 / 从设备不在位"。
  修法：本工程 overlay `&i2cN { status = "okay"; /delete-property/ pinctrl-noinit; };`
  （属性在 `dts/bindings/i2c/linkedsemi,ls-i2c.yaml:48` 有绑定声明，删除合法），**改完须删 build 全量重建**。
- **SPI 侧（配对 DW SPI 的 `pinctrl-0`）**：`spif_switch_to_master(spifX)` 用 SPIF 自己的 `pinctrl-2`
  （master 态引脚），但**配对控制器**（`spif3.spi = <&spi4>`）默认仍持有板级 pinctrl ⇒ 两个 owner
  抢同一 net。修法：overlay 对配对控制器显式 `&spi4 { pinctrl-0 = <>; pinctrl-names = "default"; };`
  （参考资产 `samples/spi_master_communication` 即如此）。
- 另：**"配对控制器（O 侧）"与"上游 master"是两个不同角色**——前者 `i2cfN.i2c = <&i2cN>` 由 DT 可证
  （引脚重叠），后者是外接跳线到 `i2cfN.SCLI/SDAI` 的**任意**实例，**DT 里没有任何属性描述**。
  两个角色的引脚关系不同、不能互相推断；更不可用后者的假设去否定前者。上游 master 建议做成
  **DT alias**（用例一律 `DEVICE_DT_GET(DT_ALIAS(...))`），接线变更只改 overlay 一行。
- **与 i2cf 上板另两条独立坑的区别**（本节现象 = **总线无波形/设备静默不就绪**）：#110（单点 ACK 不能定位器件）
  与 #111（i2cf4 "零流量"真因是**接线错**）现象是 **有 ACK、也有数据段（`0xFF`）**，**不属引脚让渡问题**，勿混为一谈。

**84. 裸 `spi_nor_op` 用例必须适配器件运行态；`spi-ctrl-caps-mask` 是 disable 掩码（更正 INBOX G-C1C2-2 的"上电即进 QPI 4-4-4"）**（2026-09-18）
- **属性语义**：binding `dts/bindings/spi/linkedsemi,ls-qspi.yaml` 的位表全部写作 **"bit N : disable …"**
  （bit18 = disable 4-4-4）；驱动 `spi_nor_multi_dev.c:2490` 做
  `data->cap_mask = ~(cfg->spi_ctrl_caps_mask | cfg->spi_nor_caps_mask)` 之后才判
  `cap_mask & SPI_NOR_MODE_4_4_4_CAP`（`:2498` / `:2644` 的 `enter_qpi_mode`）。
  本工程编译产物实测 `.spi_ctrl_caps_mask = 262144`（= 0x40000）⇒ **关掉** 4-4-4，
  `spi_nor_enter_qpi_mode()` 不会被调用。
- **真实运行态**：**SPI 单线 + 4 字节地址**（`flash_size` 32 MiB > 16 MiB ⇒ `:2676` 使能 4B 地址、
  `:1380` 用 `addr_len=4`）。故 `qspi_flash_test` 两个 raw case 的修法是 `addr_len` 3 → 4，
  **不是**改 `MODE_444`、也不是"先退出 QPI"。
- **raw 用例必须断言内容**：只断言 `ret == 0` 会得到假 PASS（驱动只按参数发波、内容错位也返回 0）；
  `raw_read_1_1_4_ok` / `raw_read_1_4_4_ok` 即如此。
- 防再犯（读 DT 属性纪律）：**先看 binding 位表的措辞（enable 还是 disable），别按属性名想当然**。
  完整分析见 `810_driver_test/TRIAGE_QSPI_SPIF_2026-09-18.md` §1/§4。

**85. `LOG_MODE_DEFERRED` 下批量直吐大块输出会丢消息/合并行/中文乱码，必须给 log 线程留间隔**（2026-09-18）
deferred 模式下消息进 ring、由 log 线程异步排空。115200 下 150 字节约 13 ms 才能送完；
循环里不睡就一秒塞进 20 KB，**ring 直接被撑满，超出部分被静默丢弃**。
- 实例：`io_probe_test` 的矩阵 + ASYM 共 565 行逐行 `LOG_INF` 连发 ⇒ 观察到的现象是
  `IOPROBE total measured links (undirected) = N` 行**整条丢失**、若干行被**合并到同一行**、
  中文成片乱码；串口侧只有 ASCII 数字/脚名可可靠解析。同族于
  `spi_test` 的 75×75 邻接矩阵（每行 ~150 字符，共约 20 KB）。
- 处理：逐行打印必须 `k_msleep(20)` 让 log 线程排空（`IO_PROBE_LINE_GAP_MS`），**分块间隔须按段长动态调**
  （固定 20 ms 对 200+ 行段仍不够）；缓冲一律放 `.bss`（`static`）不放线程栈，并把
  `CONFIG_LOG_PROCESS_THREAD_STACK_SIZE` 提到 2048（150 字符行在 log 线程里格式化，默认 1024 偏紧）。
- ⚠ 这是"**最需要证据的时候报告最像好消息**"的同族坑（与内存兜底假 PASS —— INBOX G-P6-1 / G-D1，已由哨兵门修复 —— 同源）：
  报告缺行不会报错，只会静默少内容。
- ⚠ **衍生纪律（2026-09-24，同日收紧）：deferred 下"行的位置不可信、自带时间戳 = 生成时刻"** ——
  日志被 log 线程延迟排出、甚至**跨行插入**（同族但独立于"丢消息"：本例消息没丢，是**位置/顺序**不可信）。
  **区分两件事**：① **行的物理位置/先后** ⇒ 不可信，**禁止**用"日志出现的先后"推硬件事件次序；
  ② **该行自带的时间戳** ⇒ **= 生成时刻，可用**（`LOG_ERR` 宏在调用线程内打包并提交，deferred 只延迟
  格式化/输出；源码路径见 `log_msg.h:375 → log_msg.c:51 → log_core.c:690`）。⇒ **判硬件时序读时间戳、
  别看行排第几**。此前"打印时刻 ≠ 生成时刻 ⇒ 生成时刻不可定"的写法**过头了**，已更正 —— 见
  `debug-knowledge/common/deferred-log-timestamp-not-generation-time.md`。

**86. `io_probe_test` 首跑矩阵是下三角 artifact —— 驱动过的脚没还原，整张矩阵不可信**（2026-09-18）
- 实测：`links=2862 / asym=2624`（75 脚无向对数上限 2775，links 已超上限）。逐行统计 block1 的 `#`
  数 = `0,1,2,3,4,5,7,9,10,11,12,14,…` **严格递增**，`row49(PG13)` block1 = 36 个 `#`（占满 cols0..35）
  —— 即第 i 行对全部 j<i 都是 `#`，**完美下三角**。
- 根因：某脚被 `GPIO_OUTPUT_LOW` 驱动后，`pin_to_input_pullup()`
  （`gpio_pin_configure(dev,pin,GPIO_INPUT|GPIO_PULL_UP)`，`io_probe_test.c:239-242`）**没把它拉回高电平**
  ⇒ 之后所有行都把它读成低 ⇒ 误判"连通"。⇒ **只有上三角（i<j，`dump_links()` 的口径）才是真实信息**；
  下三角 + 全部 `asym` 都是 artifact。设计自带的 `positive_control_i3c_link` 仍 PASS
  （PJ10↔PJ08、PJ11↔PJ09 都是上三角）⇒ 检测通路没问题，坏的是**驱动后还原**。
  还原失败的真因见 **#93**（HAL `io_cfg_input()` 清错 `OE_DIN` 半区，撤销静默无效）。
- 附带：`pin_controllable` 实测 FAIL（PH12 `spif4.SCKI`、PG07 `spif4.IO3_IN` 不受控，
  PF12 `spif4.IO2_IN` 基线为低）—— spif4 三根脚行为异常，详见 **#94**。
- 防再犯：**扫描类工程必须加"还原自检"**——每脚驱动后还原、再读回自身，必须回到基线电平，
  否则 `LOG_ERR` + 单独 FAIL 闸（命名如 `pin_restorable`，与现有 a/b 闸并列）。
  **加闸前该矩阵不可用于任何接线结论**。见 qsh-test-gen §1.4 第 10 条。

**87. `i3c_dualcore_test case_mixed_400k_6m25` 实测有 flaky（约 1/4 复现）**（2026-09-18）
- 数据：改前基线（2026-09-17-1）PASS 35/35；某轮基线（2026-09-17-3）FAIL 22/35
  （尾部 `write_*` 13 项 `src=mem` 全 NOT_RUN，串口在 `write_delay_read_len` 后长时间静默、
  始终未见 `PROJECT EXECUTION`）；随后定向复跑 2 次均 PASS 35/35。4 次采样 3 PASS / 1 FAIL
  ⇒ **真 flaky**，不是框架回归、也不是稳定缺陷。
- 失效形态 = **套件中后段停摆**（不是单项断言失败）。
- 处置：跨轮对比时必须**同 timeout**；该 case 的"新 FAIL"不可直接当回归；后续如需闭环，
  按 qsh-debug 分层定位在停摆点断点抓现场。
- **补注（2026-09-21）：同族第二种 sub-mode —— 「prime 首轮零输出」**。原形态是**套件中后段停摆**
  （上条：尾部 `write_*` 全 NOT_RUN、长时间静默）；本轮实测到的是 **prime 轮 20s 内完全没有固件
  输出**（首轮就出不来）。二者**同族、不同 sub-mode**：一个是"跑起来后停摆"，一个是"根本没进首轮"。
  - 新形态实测（各 3 次）：`case_mixed_1m_12m5` = **FAIL / FAIL / PASS**；
    `case_pure_i3c_6m25` = **FAIL / PASS / PASS**。
  - **失败从不落在断言层**：全部 FAIL 都是 **`prime 20s 内无固件输出`**，且**都伴随
    `[ENV] restarting DebugServer`**；复跑时**同样的 prime 失败在 DS 重启后重试即成功**
    ⇒ 与用例断言无关，是**环境（DebugServer / 连接）层**的间歇失败。
  - **判据**：这两个 case 的**单次结果不可判**，必须**多次取众数**（多数 PASS 才判 PASS），
    并把 prime 失败 + DS 重启记进报告。与本次 G-E1/G-E2（DS 单点故障级联）同层，见 qsh-test-run §4.1。
- **补注 2（2026-09-21 晚）：第三种 sub-mode —— 「prime 首轮零输出，且 harness 重启 DS 重试后仍零输出」**。
  定向复测中 `case_pure_i3c_6m25`：首轮 `pass-1 (prime)` **20s 零输出 → `load_fail`**，harness
  重启 DS 重试**仍**零输出；随后 DS 重启后单跑复测 **PASS 35/35、零 RETRY**。同批其余 3 个 i3c case
  （`case_mixed_1m_12m5` / `case_mixed_400k_1m` / `case_pure_i3c_12m5`）一轮即过。
  原始日志：`810_driver_test/tmp/ethpc/flake_evidence/round1_FAIL_pure_i3c_6m25.log`。
- **⚠ 与 `OPEN_ITEMS O-24` 是两个独立问题、症状完全同形**：O-24 = `warn_if_build_stale`
  未剪枝导致 121s 吃掉判活窗口（已修）；**#87 是与它无关的既有 flaky**。
  **排查时不得互相引用为同一事**（2026-09-21 当天已因此误导过一次父会话）。
- **补注 3（2026-10-27）—— #87 的判据是「静默停摆 / 首轮零输出」，不是「34/35」**：本条的两种形貌是
  ①**套件中后段静默**（尾部 `write_*` 全 `NOT_RUN`、串口长时间无字节、始终不见 `PROJECT EXECUTION`）；
  ②**prime 轮 20s 零输出**（根本没进首轮）。**单项 FAIL + 其余项全跑完、套件正常收尾**属另一类问题，
  不得记成 #87：本轮实测合并集 `itest run i3c_controller` = **34/35**，失败项 `write_stop_read_32`
  （`write-stop-read byte[17] 0xff != 0x11`，即 16 B 边界后全 `0xff`），整轮 8.2 s 跑完、无静默
  ⇒ 归合并集 16 B FIFO 补填的边际问题（`qsh-test-compare` §5 第 13 条 / 本套 `COVERAGE.md` 已知限制 1）。
  同轮内 #87 的两形貌**均未复现**。**判读顺序**：先看是否有"停摆/零输出"，没有则按"单项轮换"处理。

**88. per-case 构建粒度：`--skip-build` 复用前必须按该 case 自己的产物校验新鲜度**（2026-09-18）
- 事实：**每个 case 有自己独立的 `tests/<case>/build/` 目录**，同一工程"首个 case 已构建"**不覆盖**
  后续 case 的目录 ⇒ `--skip-build` 复用到的可能是**上一次会话**留下的 ELF。
  （`SPEC_REFERENCE.md:293` 早在 2026-08-31 就有勘误写明"首个 case 只构建它自己"——**文档是对的，
  只有 `run_all.py` 的代码注释没同步、且说反了**。）
- 放大效应：哨兵 `test_results_valid`（2026-09-18 加入）之后，旧 ELF 无该符号 ⇒
  `dump_results.py` fail-closed 成 `no_sentinel_symbol` ⇒ 内存兜底整体失效 ⇒ case 集体翻成
  看起来像"内核挂死"的 FAIL。实测：`cases.yaml` 启用 51 个 case、现存 56 个 ELF，其中 **41 个
  缺哨兵符号（73%）**。
- 已修（2026-09-18）：`--skip-build` 改为**哨兵感知**（仅当该 case **自己的** ELF 含
  `test_results_valid` 才加，否则强制重建 + `WARN`），并在 case 循环前新增
  `audit_stale_elves()` 显式列出全部缺哨兵旧镜像。
- 通用原则：**任何 `--skip-build` / 产物复用前，必须按该 case 自己的产物校验新鲜度；
  哨兵/版本标记类符号可作新鲜度判据**（qsh-test-run §4.2 已同步）。
- **姊妹形态：哨兵门只验"符号存在"、不验"源码新鲜度" ⇒ 烧陈旧 ELF 产生假 FAIL / 假 PASS**（2026-09-20，G-FAMFILL-1）——
  `--skip-build` 的 `_elf_has_sentinel()` 门（`run_all.py:513-518`）**只**检查 ELF 内是否含
  `test_results_valid` 符号（保证内存兜底可用）。**"含哨兵"≠"源码最新"**：fix 之后源码已改、
  但 build 目录仍是 fix 前的旧 ELF 时，哨兵符号在、门放行 ⇒ `run_test.py:1088` 构建段被跳过、
  `test.sh`（`AGENT_RUN=y`）也跳过构建 ⇒ **烧旧镜像**。实测 `i3c_dualcore_test` 的
  `case_mixed_400k_6m25`（build 目录 2026-09-18 21:40，早于 F5 修复）与 `case_pure_i3c_6m25`
  （09-18 18:18）两边 `.config` **md5 逐字节相同**、CMakeCache 参数一致 ⇒ 与构建路径 / Kconfig /
  优化级别 / 时序**无关**，**唯一变量是 ELF 陈旧**。
  后果**双向**：旧 ELF 里 `validate_read_underrun_16_32` 被 GCC `-fipa-icf` 折叠到别处 ⇒ **假 FAIL**
  （`write_len 2 != 1`）；`case_pure_i3c_6m25` 那份更老源码折叠到**没有断言的共享体** ⇒ **假 PASS**
  （更危险）。三重锁定：反汇编 + DWARF 行号 + 失败串格式。
  ⇒ 修法方向（**未改代码，`run_all.py` 在写域外**）：`audit_stale_elves()` 增加"build mtime < 相关源
  mtime 即强制重建"，或去掉该快路径。**通用**：哨兵 / 版本标记只证明"当时编过、格式对"，
  **不证明"对应当前源码"**；产物新鲜度必须比对 mtime（或内容哈希），与 G-CLEAN-2 / qsh-test-compare §5 同族。
- **姊妹形态：任务书给定的"最终/验收镜像"本身可能早于其源码**（2026-10-23，G-ITEST-TASK-BIN-STALE）——
  实测给定 `itest_sys_cpu1` 产物 19:04 构建，而 `core/itest_run.c` 19:34 才加入任务要求验证的特性
  （`itest_shell.c` 19:36）⇒ `grep -a "NOT COVERED" <elf>` = **0 命中**，直接烧它等于验一个不存在的特性。
  **判据** = 产物 vs 源 mtime + 对关键特性字符串直接 `grep -a` 镜像（md5/构建成功都不够）。
  **处置** = 用当前源码同路径重建（不改代码），记录新旧 md5 并在报告注明。详见 `qsh-test-run` §4.2。

**89. 以太网/网络类工程：`CONFIG_NET_CONFIG_INIT_TIMEOUT` 默认 30 s —— 网线未插时 ztest 开机阻塞**（2026-09-18）
`subsys/net/lib/config/init.c` 的 `net_config_init_by_iface()` 在 `check_interface()` 为假（网口未 up）时
`while (count-- > 0) k_sem_take(&waiter, K_MSEC(loop))` 等链路，`loop = CONFIG_NET_CONFIG_INIT_TIMEOUT / 10`，
**默认 timeout=30 ⇒ 最坏阻塞 30 s**。网线未插 / 对端未激活正是"网口 up 不了"的场景 ⇒ 开机白等 30 s，
把 case 超时窗口吃掉，表现为"load 后很久才有输出"或直接判 no_log。
- 修法：凡 ztest 用 `CONFIG_NET_CONFIG_SETTINGS` 的工程**必须同时设 `CONFIG_NET_CONFIG_INIT_TIMEOUT=0`**
  （`count=0` ⇒ 等待循环整体跳过，**静态地址仍立即写入**）。
- 已固化为 qsh-test-gen §1.7 + qsh-test-validate §1.3（WARN 级）。

**90. Zephyr 4.0 已移除 `net/arp.h` —— ARP 判据只能间接做**（2026-09-18）
本树 `zephyr/include/zephyr/net/arp.h` **不存在**，全树 grep 无 `net_arp_lookup`/`net_arp_query`
公开声明（ARP 表在 `subsys/net/l2/ethernet/arp.c` 内部，无导出查询 API）
⇒ 只能以**回包源 IPv4 == 对端地址**做等价覆盖（ARP 未解析成功则收不到该对端回包）。
- 已写入 `eth_test/tests/COVERAGE.md` 跳过项 16；生成网络类工程时按此设计判据。

**91. `dbg_run.py` 直接 `print()` 串口原始行 → GBK 控制台遇非 GBK 字符抛 `UnicodeEncodeError`，采集半途中断**（2026-09-18）
`python scripts/dbg_run.py --case case_default --raw` 时，`dbg_run.py:245` 的裸 `print(ln)`
在 Windows 控制台默认 GBK 编码下，遇到固件日志里的 `↔`（U+2194，`spi_loopback.c` 的调试打印）
即抛 `UnicodeEncodeError: 'gbk' codec can't encode character '↔'` ⇒ **脚本当场退出 rc=1**，
后续 RAW 输出全丢（SUMMARY 因先打印而幸存）。
- 影响面：任何固件日志含非 GBK 字符（箭头/数学符号/生僻汉字）的工程。
- **同族复发（2026-09-24，脚本侧）**：已修 `scripts/check_archive.py`（见 #117 增补 2）；**待修**：
  `scripts/dump.py`（`--all` 的 `⇒`）、`scripts/normgroup.py`（`»`）、`tmp/a2/hw_cmp.py`（`✓`/`✘`）。
  三者**同形**：输出被重定向 / 管道（`sys.stdout.encoding` = `gbk/cp936`）即抛 `UnicodeEncodeError`
  —— `check_archive` 还叠了"**崩溃 rc=1 与它自己的 `BAD` 同码**"的加倍风险。
  **纪律**：脚本输出避开非 GBK 字符，或统一起手 `sys.stdout.reconfigure(encoding="utf-8")`。
- **同族复发（2026-09-29，`dbg_run.py`）**：`dbg_run.py` 顶部**无** `reconfigure`（与 `check_archive.py`
  不同）⇒ 非 tty（重定向 / 管道，`sys.stdout.encoding` = `gbk/cp936`）通道下打印 **R9** 的 FAIL reason
  时，reason 串里的全角 `⇒`(U+21D2) 即触发 `UnicodeEncodeError` ⇒ **SUMMARY 摘要循环中断、其后的 `--raw`
  段整个不打印**（原始串口行随之丢失）。**状态 = 部分修复（2026-09-29）**：R9 理由串的 `⇒` 改 `=>`
  （它是该串里**唯一**编不进 gbk 的字符）⇒ 原触发消失、离线复算 gbk 下各项仍判 FAIL 且与归档逐字相同
  （仅箭头变）；**兜底缺口未修** —— `dbg_run.py` 仍无 reconfigure ⇒ 非 tty 下凡非 ASCII 仍会崩。
  **处置**：跑前 `PYTHONIOENCODING=utf-8`（或给 23 份 `dbg_run.py` 补 reconfigure）。见 `OPEN_ITEMS` O-47 · `qsh-test-run` §4.2。
- 修法（模板统一，全 23 份 `dbg_run.py`）：启动时
  `sys.stdout.reconfigure(encoding="utf-8", errors="replace")`，或把 `print` 包在
  `try/except UnicodeEncodeError`。已固化 qsh-test-gen §1.5 + ref-gen-errors。

**92. `wdt_iwdg_ls.c:73` 守卫用整寄存器非零判定，被 `IWDT_CNT_CLR`(bit3) 误触发**（2026-09-18）
`test_setup_twice_ebusy` 两项失败方向与预期相反（该返回 0 的返回 `-EBUSY`）。
- 根因：该守卫判"整寄存器非零"，而 `feed` 后硬件留存的 `IWDT_CNT_CLR`(bit3) 使寄存器非零
  ⇒ 误判为"已在使用"。**不是** `install_timeout:119` 清 CTRL 绕过 EBUSY 守卫（P1-3）那条路径：
  两项 `setup` 之间无 `install_timeout`，**勿再按 P1-3 归因这两项**。
- 完整定位见 `TRIAGE_MISC_2026-09-18.md` §1。

**93. HAL `io_cfg_input()` 清错 `OE_DIN` 半区 —— OUTPUT→INPUT 撤不掉输出使能，pad 一直保持旧值**（2026-09-18 记录；**2026-09-20 已修**）
`modules/hal/linkedsemi/soc/rv32/qsh/ls_soc_gpio.c` 的四个函数对 **同一个 `OE_DIN` 寄存器**各写一半：

| 函数 | 动作 | 半区 |
|---|---|---|
| `io_cfg_output()` | 置 `1<<pin<<16` | 高半区 = 输出使能 |
| `io_is_output_enabled()` | 读 `1<<pin<<16` | 高半区 |
| `io_cfg_disable_output()` | 清 `1<<pin<<16` | 高半区（**正确**） |
| `io_cfg_input()` | 清 `1<<pin` | **低半区 = DIN 回读位** |
⇒ `gpio_pin_configure(dev, pin, GPIO_INPUT|GPIO_PULL_UP)` **从不撤销输出使能**（清的是只读回读位，
是个空动作），pad 保持驱动在上一次写入的值；而驱动读回
`zephyr/drivers/gpio/gpio_lsqsh.c::gpio_ls_port_get_raw()` = `OE_DIN & 0xffff`（读的正是 pad 值）
⇒ **一根脚一旦被驱动过，此后永远读到那个值**，且**任何调用都返回成功、无日志**。
- 实例：`io_probe_test` 逐脚驱动 LOW 后想还原成高阻输入 → 整张矩阵"完美下三角"、
  `links=2862` 超 75 脚无向对上限 2775（首跑）。见 #86。
- **绕过（不改 HAL）**：还原走 `gpio_pin_configure(dev, pin, GPIO_DISCONNECTED)`
  （内部 `io_cfg_disable()` → `io_cfg_disable_output()`，清的是高半区）再配
  `GPIO_INPUT|GPIO_PULL_UP`，**并且必须读回验证**（见 #86 的还原自检闸）。
- **影响面**：任何"先输出、再改回输入"的 lsqsh GPIO 用法，不限于单工程。
- 可复用检查维度（已入 qsh-driver-review §1.10）：**enable/disable 成对函数的"撤销位"必须
  与"使能位"同掩码同半区**；撤销落到只读回读位 ⇒ 撤销静默失败、状态残留污染后续所有观测。
- **已修（2026-09-20，用户裁定"O-17，修复"）**：`ls_soc_gpio.c::io_cfg_input()` 第一句改为
  清 **OE 高半区** `OE_DIN &= ~(1<<pin<<16)`（原 `&= ~(1<<pin)` 清的是 DIN 回读位）。
  **语义依据（权威头文件，非对称性推测）**：`reg_app_pmu_rg.h` 的 `IOE_DIN_OE` 字段定义
  `GPIOE_DIN_MASK=0xffff @0` / `GPIOE_OE_MASK=0xffff0000 @16`；同库 leo 版
  `soc/rv32/leo/ls_soc_gpio.c::io_cfg_input()` 只清 OE、从不写 DIN。
  **硬件实验**（独立最小工程，除这一行外无其它改动）：对 DIN 低位**置 1 与清 0 均无任何可观测效果**
  （方向不变、回读不变）⇒ 原低半区写确为空动作，**没有**"另行用途"需要保留。
  **修复前后对比**（同一工程同一序列 `GPIO_OUTPUT_LOW → GPIO_INPUT|GPIO_PULL_UP`）：
  修复前 `OE_DIN=0x00100000`（OE 位仍 1、`port_get_raw=0`，缺陷）；修复后
  `OE_DIN=0x00000010`（OE=0、DIN=1、`port_get_raw=1`）。四根脚（PB04/PB01/PB15/PE02）一致。
  **回归**：`io_probe_test` 复跑 `links=22 / asym=0 / not_restored=0`（与既有基线一致）；
  `trng_test` 15/15 PASS；`spi_test` 18 PASS + 1 FAIL(`link_probe`，既有缺陷) + 7 SKIP，与基线一致。
  影响面清单：`OE_DIN` 低半区在**全仓仅此一处**被写（`ls_soc_gpio.c` 其余引用全是高半区读写）；
  `io_cfg_input()` 调用方中的 `pinctrl_lsqsh.c` 走的是 `io_cfg_input_pure()`（不受影响），
  `psram.c` 的 PSRAM 数据脚调用点上一步 OE 本就为 0（行为等价）。**代码未提交**。
- ⚠️ **未由此修复解释的**：`io_probe_test` 的 `PH12`/`PG07` not-controlled **复跑后依旧存在**
  （见 #94）—— 与 `OE_DIN` 无关；疑为 `CONFIG_PSRAM=y` 的 `psram_pin_init()`
  把 `PH12`(PSRAM_DAT3)/`PG07`(PSRAM_CSN0)/`PF12`(PSRAM_CLK) 设成 Func3，待单独定论。

**94. `spif4` 输入侧三根脚行为异常：`PH12`/`PG07` 不受 GPIO 控制、`PF12` 基线即低（2026-09-18，待查）**
`io_probe_test` 实测（首跑 + 修复轮共 3 次复现，稳定现象）：
- `PH12`（`spif4.SCKI`）、`PG07`（`spif4.IO3_IN`）：`gpio_pin_configure(GPIO_OUTPUT_LOW)` 后读回
  仍为**高**，按"轮询到 5ms 上限"排除 settle 太短 ⇒ `pin_controllable` FAIL，两脚被排除出证据集。
- `PF12`（`spif4.IO2_IN`）：全输入 + 内部上拉时读回**低** ⇒ 被外部压住，无法归因
  ⇒ 按基线门不产生任何连线证据，单列 `BASELINE_LOW`。
- 已排除：生成 `zephyr.dts` 中无任何启用的 pinmux 占用这两脚。**真因未定**（疑默认 pinmux 非
  GPIO / 焊盘特性 / 外部驱动）。同分组 3/5 输入脚异常（`SI=PH10`、`IO1_IN=PH08` 正常）⇒ 指向
  spif4 那几根焊盘/跳线的外部条件，值得后续单独查（超出 `io_probe_test` 写域）。
- 数据：`projects/io_probe_test/tests/COVERAGE.md` §7.2 / `README.md` §8。

**95. `common/judge.py::mem_state_line()` 在 `mem_state==ok` 时丢弃 `note` ⇒ "mem 结果被门禁拒绝"这一诊断串在 `.md`/控制台不可见**（2026-09-18）
`common/judge.py:116-121`：`if state == MEM_OK: return f"{prefix}: {label}"` —— **直接丢 `note`**。
而"`mem_state==ok` **但本轮无 `ZT_BOOT`** ⇒ mem 项被门禁拒绝（E5/E6）"**恰好落在 `state==MEM_OK`
分支** ⇒ 报告只剩"内存兜底: 有效"，读者**看不到"结果被拒绝"**；该 `mem_note` 只存在于 JSON。
- 实测：`eth_test case_mdio` 拔线等效场景，JSON 有
  `mem_note="内存兜底结果被拒绝（无 ZT_BOOT 佐证…）：5 项降级为无证据"`，而
  `.md`/控制台 `grep -c 被拒绝 = 0`。
- 影响：**最需要证据的时候报告最像好消息**（同族于零证据假 PASS / deferred 丢行）。核验 E6 是否
  触发**必须以 JSON `mem_note` 为准**，不能只看 `.md`。
- 修法：`mem_state_line()` 在 `ok` 且 `note` 非空时也应输出 note（与其余分支同形）。
- **✅ 已修（2026-09-19）**：`common/judge.py:116-129` 的 `mem_state_line()` 改为
  `if state == MEM_OK and not note:`（`:127`）才走裸标签 —— `ok` **且 note 非空**时照常拼接。
  向后兼容（`ok` 且无 note 的常规路径输出**逐字不变**）已离线验证：
  四种输入（`ok+note` / `ok 无 note` / `invalid` / `no_sentinel_symbol`）渲染控制台 / `.md` / `.json`，
  仅 `ok+note` 变化，其余三种 `new == old`；脚本 `scripts/verify_mem_state_line.py`（2026-09-24 由 `tmp/emmcfix/` 迁入）。
  ⚠ **残留缺口**：`projects/eth_test/tests/run_test.py` 的**控制台** `print_report()`（:360-373）
  只打印 `mem={mem_state}`，**不经** `mem_state_line()` ⇒ 该工程控制台仍看不到 note
  （`.md`（:393）/ `.json` 已可见）。H12② 的症状恰来自 eth_test；补齐需改该工程（不在本轮写域）。
- 关联：SPEC_REFERENCE §6.2.4 E6 诊断可见性注 · qsh-test-compare §2。

**96. 有 `ZTEST(<suite>,…)` 但缺同名 `ZTEST_SUITE(<suite>,…)` ⇒ 该套件全部用例从未注册执行**（2026-09-18）
Zephyr ztest 里**只有 `ZTEST_SUITE` 才会把套件登记进 `ztest_unit_test` 链接段**；只有 `ZTEST()`
而无同名 `ZTEST_SUITE()` 时，**用例函数被编译但永不运行，也无任何构建期/运行期报错**。
- 实例：`projects/emmc_test/cpu1_emmc_block_test/src/emmc_block_test.c` 有
  `ZTEST(emmc_app_cpu_guard, …)` 两处（`:137`/`:166`），全文件却**只有**
  `ZTEST_SUITE(emmc_block_data,…)`（`:209`）与 `ZTEST_SUITE(zz_emmc_block_edge,…)`（`:358`）
  ⇒ 套件 `emmc_app_cpu_guard` 2 项**从未执行**（报告项数 10 而非 12）。
- **第二实例（2026-09-18 keeper 静态扫描新发现，待 runner 核验）**：
  `projects/qspi_flash_test/cpu1_qspi_flash_test/src/qspi_flash_test.c` 有 8 处
  `ZTEST(qspi_flash_id, …)`（`:127-229`），而该文件**只有** `ZTEST_SUITE(qspi_flash_rw/…_stg/…_calib)`
  三处 ⇒ 套件 `qspi_flash_id` 8 项**从未注册**。该 8 项却在
  `tests/scripts/dump_results.py` 的 `TEST_NAMES` 里（`jedec_id_match`/`jedec_id_cached`/
  `jedec_id_null_arg`/`line_width_set`/`sfdp_header`/`size_is_32mib`/`get_parameters`/
  `four_byte_mode_unknown_mfr`）⇒ 宣称项与实际运行项不一致，**同时命中 §1.10n 检查项**。
  修法方向（未改码，属 runner 写域）：补 `ZTEST_SUITE(qspi_flash_id, NULL, NULL, NULL, NULL, NULL);`
  并重核 `TEST_NAMES` 链接序（§1.10n）。
- 后果层级：本该打印 `app_cpu_srst=0x%x` 的守卫探针从未跑过 ⇒ 寄存器态失去**直接观测点**
  （正是 #75 争议中本可一锤定音的那条证据）。
- 防再犯（已入 qsh-test-validate §1.10s）：机器判据 = `grep -nE '\bZTEST\(' <file>` 取套件集合
  必须 ⊆ `grep -nE '\bZTEST_SUITE\(' <file>` 取套件集合；差集非空即 FAIL。同类于 #92/TEST_NAMES
  同步（"人记同步清单必漏，机器判据才拦得住"）。
- **归因陷阱（2026-09-19，G-CLEAN-1）**：报告里"看起来有结果"≠该项真跑过。8 项 `qspi_flash_id`
  从未注册，但仍列在 `tests/scripts/dump_results.py` 的 `TEST_NAMES` 里 ⇒
  `TRIAGE_QSPI_SPIF_2026-09-18.md` 曾据该套件的 "`size_is_32mib` PASS" 反推 `flash_size`
  上界 —— **该 PASS 在 batch-1 报告里根本不存在，推断不成立**。纪律：**任何跨报告归因，
  先确认所引报告项对应的套件在本轮确实注册执行过**；`nm` 见 `_ztest_unit_test_list`
  符号只证明"链进去了"，**不证明"会跑"**，唯一判据是 `ZTEST_SUITE`/`ZTEST` 集合差
  （§1.10s）。报告分析侧的同类纪律见 qsh-test-compare §5。
- **姊妹形态：token 宏 no-op ⇒ 批量里只能靠 mem（2026-09-20，G-R7-2 / O-13）**：与 #96 同一根因家族
  —— **"固件侧声明了逐项输出、实际一条不产"**。`i3c_i2c_switch_test` 协议头把 `I3C_I2C_*` token
  宏定义为 `do {} while (0)`、两个固件无 `ZTEST()` ⇒ 该 case 11 项在批量里**零串口逐项 token**、
  整份证据来自 GDB 内存兜底 ⇒ 命中批量判定 **G9/D6**（`SPEC_REFERENCE` §6.2.4）判 FAIL（弱证据）。
  **已根治**：token 宏恢复真 `printk` + `common/ztest_report.py::parse_ztest` 认领其原生 token 形态
  `I3C_I2C_TEST:<CTRL|TGT>:(PASS|FAIL|SKIP):<name>[:reason]`（**未实机验证**，见 OPEN_ITEMS O-13）。
  **通用教训**：「批量必须靠 token」的前提是**两条腿都通** —— a) 固件真的产 token；b) 判定链真的
  消费它。缺任一条，该套件在批量里就只剩弱证据（mem）。同类残留（**只报不改**）：`emmc_test` 的
  `emmc_app_cpu_guard`、`qspi_flash_test` 的 `qspi_flash_id` 空套件（即本 #96 本体）。

---

## i2c_pure_test 域（2026-09-19 登记）

**97. `i2c_pure_test` 串口采集窗口内拿不到"测试启动后"的逐项输出 —— 根因已定位：`dbg_run.py` capture 轮 gdb stdout 管道未排空**（2026-09-19）
`projects/i2c_pure_test/tests/scripts/dbg_run.py --case case_pure_i2c_400k` 在 **40 / 60 / 90 / 150s**
四档采集窗下，两核都只采到「boot banner + `START - i2c_wave` + 启动 LOG」，**无任何 `PASS/FAIL/INFO` 行**，
SUMMARY 恒为 `ZT_BOOT seen`。同轮 GDB 读 RAM：`test_results[0] = TR_PASS`（两核）、
`test_results_valid = 0x5A`、TGT 计数 `tgt_write_cnt=100 / tgt_write_bytes=1600`、
**PC = `arch_cpu_idle`（测试已结束）** ⇒ **用例确实跑完了，只是证据没采到**（该 case 并不慢，见 #99）。
- **根因（2026-09-19 定位）**：capture 轮 `Popen(gdb, stdout=subprocess.PIPE)` 之后**整个采集窗内不读该管道**。
  Windows 匿名管道缓冲写满 ⇒ gdb 阻塞在写 stdout ⇒ DebugServer 会话停摆 ⇒ 目标被中途 halt ⇒
  长用例尾部的 `PASS - i2c_wave` / `PROJECT EXECUTION` 永远采不到。窗口结束调 `communicate()` 排空管道后
  gdb 才解阻塞并处理 `\x03`+detach，detach 恢复目标 ⇒ 固件跑完、RAM 结果正确，**只有证据丢了**。
  **本质 = 采集工具缺陷，不是固件/驱动问题**。
- **隔离实验（确定性）**：复刻该结构（`stdout=PIPE` 不读）⇒ gdb 进程挂死（`stdin write failed`）、
  串口 **0 行**（`tmp/hw4/cap_ts2.txt` + `cap_ts2_run.log`）；改 `stdout=DEVNULL` 的采集脚本一次拿到
  完整输出（`tmp/hw4/cap_ts_r1.txt`，两核 PASS）。
- **修法（已落地 `i2c_pure_test`）**：capture 轮补 drain 线程（`for ln in proc.stdout: gdb_out.append(ln)`），
  用 `proc.wait()` 替代 `communicate()` 取回文本。修后重跑两核 PASS + 完整串口输出
  （`tmp/hw4/i2c_fix_r1.log` 插桩版 / `i2c_final_r1.log` 无插桩最终复验）。
- **残留（待 runner 推广）**：其余工程多由同一模板复制、**同缺陷**；`run_test.py`（正式回归）自带
  stdout drain 线程、**不受影响**。未修的工程仍以 `dump_results.py --json` 内存兜底为准
  （qsh-test-compare §3），修好串口判读前勿据此判驱动挂死。
- **证据文件说明（2026-09-24）**：本条引用的 `tmp/hw4/`（`cap_ts2.txt` / `cap_ts2_run.log` /
  `cap_ts_r1.txt` / `i2c_fix_r1.log` / `i2c_final_r1.log`）**已随 2026-09-24 的 `tmp/` 清理移除**；
  关键数值已**内联于正文**，结论以正文为准。
- 关联：qsh-test-run §3/§6 · qsh-debug §7 · qsh-test-compare §3 · qsh-test-gen §1.5（模板须带 drain）。

**99. `i2c_pure_test` 的 `i2c_wave` 整轮实测 ≈ 10.28s —— 源码注释正确（原"≥40s"结论已撤回）**（2026-09-19，**2026-09-19 更正**）
插桩 `k_uptime_get_32()` 逐轮毫秒 + 墙钟时间戳对照：单轮 **102.76 ms**（100ms 延迟 + ~2.8ms 传输）
⇒ 100 轮 = **10.276 s**；固件时钟与墙钟 **1:1**（HB0..99 = 10.175s 固件 / 10.14s 墙钟）；
gdb `load` 仅 **4s**（写包提速已生效）。
- **更正**：原"实测整轮 **≥40s**、40s 窗只跑到 85/100 轮"**撤回** —— 那是**采集窗口从 gdb 启动起算**
  造成的测量假象（窗口被 `load` 占用），**不是固件变慢**。源码注释 `~10s` / `≈10.1s` **正确，不改**。
- 处置：`--timeout` 不必因"变慢"加大，但**采集窗须留够 = 用例时长 + `load`（~4s）**；
  该 case 拿不到尾部证据的真因是 #97 的管道缺陷（与耗时正交），修 `dbg_run.py` 后串口可正常判读。
- 证据：`tmp/hw4/cap_ts_r1.txt`（逐轮时间戳）· `tmp/hw4/load_timing_nopkt.log`（load 4s）。（**均已随
  2026-09-24 的 `tmp/` 清理移除**；数值已内联于正文。）
- 关联：qsh-test-run §6 · KNOWN_ISSUES #97。

---

## i2cf_test 域（2026-09-22 登记）

**110. 单点 ACK 不能定位器件 —— 地址选择性对照能排除"驱动幻影"，但不能区分"真器件"与"滤波器拦截"（两者都 ACK）**（2026-09-22 实测；**当日两轮实验推翻了早期推论**；⚠️ **本条"拦截也 ACK"的核心推论已作废·待非撞址复验 —— 见文末更正段**）
- **早期推论（同日早些时候，已推翻）**：i2cf_test 上游用例以 `i2c_read(up, &v, 1, 0x50)` 的返回判"被拦"；
  首轮实测 `ret=0`（未拦）而滤波器寄存器全零（`INTR_RAW=0 / SMBF_NONWHITELIST=0 / SMF_FSM=0`），
  曾据"相邻地址扫描（`0x50→ret=0`、`0x51/0x08→-EIO`）"推出 **"0x50 是真器件"**。
- **推翻（同日稍晚实测）**：接线更正后，同一 `i2c_transfer` 调用点只改地址做对照 ——
  读 **`0x33`（无器件）→ `ret=-5(-EIO)`**；读 **`0x50`（被滤波器拦截）→ `ret=0` + 数据 `0xFF`**。
  ⇒ **被拦下的地址照样 ACK**（但不转发 ⇒ 数据段浮空 `0xFF`）⇒ **地址选择性对照也不能区分二者**
  —— 两者都表现为"该地址 `ret=0`、邻址 `-EIO`"这同一形态。
- **判定（要区分"真器件"与"被拦截"，须再取本级证据）**：读本级锁存寄存器 —— `INTR_RAW` 非零且
  `SMBF_NONWHITELIST` 锁存了该违规地址 ⇒ 是**被拦截**，不是真器件应答；或核**数据段内容**
  （浮空 `0xFF`/与真实内容不符 = 未转发）。
- **来源**：`ret` 对照与寄存器值 = **实测**；"接线接错"= **用户更正**（其现象为实测）。
- 可复用招式（含"地址选择性对照仍不充分"这一层）已入 `debug-knowledge/mcu/addr-ack-not-device-evidence.md`。
- **与 #83 / #78 的区别（勿混为一谈）**：#83 = 引脚让渡（`pinctrl-noinit`），现象是**总线无波形 / 设备静默不就绪**；
  本例现象是**有 ACK、也有数据段（`0xFF`）**，是完全不同的根因。#78 = `pfr_tpm` 的 `spif_add_cmd()` 表外野写
  （另一个模块的 P0 缺陷）。
- **⚠️ 更正（2026-09-22 本轮实测；上述"拦截也 ACK"的核心推论作废、待非撞址复验）**：本条核心观测
  "被拦地址 `0x50` → `ret=0` + 数据 `0xFF`"是在**片内 target 与板载器件同址（二者都是 `0x50`）**的
  配置下取得的 ⇒ **同一地址上有两个应答者，观测不可归因**。把片内 target 改到 `0x33`（避开 EEPROM
  惯例地址、改址前两侧实测空闲）后复测：**被拦地址 `0x33` 返回 `ret=-5`(NACK)**（`SMBF_NONWHITELIST`
  锁存 `nw_addr=0x33`、ISR 触发 1 次）⇒ 旧的 `ret=0` 极可能是**主机自己总线上的 `0x50` 器件先应答**，
  **不是滤波器行为**。⇒ 本条"地址选择性对照也不能区分真器件与拦截（两者都 ACK）"**作废、待非撞址复验**；
  重验完成前**不得**据此写"被拦 ⇒ ACK + `0xFF`"的断言，或据此改 `ret<0` 类判据。
  **仍然成立（与撞址无关）**：单点 ACK 不足以证明器件在**指定的那条链路**上 —— 本轮正是它的实例
  （同址邻居替 DUT 应答，骗过了基于单点 ACK 的归因）。判别法已入
  `debug-knowledge/mcu/bus-addr-collision-pass-not-attributable.md`。
  **连带纠正**：早期推论"`0x50` 上有真器件"**方向是对的**（板上确有器件）—— 被否掉的只是它的**归因理由**
  （把它当成片内 target / 或当成滤波器假 ACK）；而"推翻段"里"`0x50` 是被滤波器拦截"的**归因**才是撞址产物。
- **来源标注**：`ret` / 寄存器值 / 扫描值 = **实测**；"板上确实挂了 `0x50`/`0x51` 器件（EEPROM 惯例地址）"
  = **用户告知**（其导致的现象为实测）。

**111. i2cf4 "滤波器零流量"的真因是接线接错（非"上游 master 实例选错"）；滤波器拦非白名单地址时主机看到 ACK(`ret=0`)+数据 `0xFF`，不是 NACK**（2026-09-22 实测；"接线错"为用户更正；⚠️ **后半"被拦 = ACK"已作废·待非撞址复验 —— 见文末更正段；前半"接线错"仍成立**）
- **纠偏（四要素）**：上一轮把 `i2cf4` 寄存器全零（`INTR_RAW=0`）归因为"**上游 master 实例选错**
  （`i2c2`/`i2c5` 都不是接在 i2cf4 SCLI/SDAI 上的那个）"，准备改 overlay 的 `i2cfupstream` alias ——
  **用户更正："刚 IO 接错了"**，链路本就是 `i2c2(主机)→i2cf4 输入(SCLI/SDAI)→i2cf4→i2c3(从机)`，
  **配置一行都不改，只改物理接线**；overlay alias 保持 `i2cfupstream = &i2c2`。
- **实测（接线更正后）**：GDB 读 `i2cf4@0x40091800` ISR 进入前 `INTR_RAW=0x2`(ADDRESS_BEYOND_WHITELIST)、
  `SMBF_NONWHITELIST=0x5000`(锁存地址 0x50)、`SMBUS_FILTER_SET=0x0` ⇒ **流量确实进了滤波器**；
  串口新出现 `i2c_pfr_filter: ... address beyond whitelist: i2c@0x50` ⇒ "上游实例错"归因**被证伪**，
  **"接线错"才是正解**。结果 `FAIL 14/18` → **`15/18`**（`master_eeprom_rw` FAIL→PASS）。
- **新技术事实**：滤波器拦下非白名单地址时，上游 `i2c_read` 返回 **`ret=0`（成功）**但数据字节 `0xFF`
  （无器件驱动），**不是 NACK** ⇒ `filter_blocks_nonwhitelist` / `isr_addr_beyond_whitelist` 的
  `ret_blocked < 0`（"被拦必须 NACK"）判据在本 HW 上**不成立**（详见 #110）。
  **⚠️ 2026-09-22 更正：以上"新技术事实"与由其推出的判据结论均已作废、待非撞址复验**（见文末更正段）。
- **残项（交驱动侧裁定，勿擅自放宽判据）**：① 上述 A 类判据归属；② `filter_passthrough_whitelist`
  授权 0x50 透传读回**尾部 2 字节错**（pattern `5a..5f 60 61`，实读 `5a..5f 40 40`），而**旁路同址
  16B 读回完全正确** ⇒ 指向**滤波器数据通路**（非从设备/非总线）。完整交接单 `tmp/i2cf_final/CONCLUSION.md`，
  跟踪项 `OPEN_ITEMS.md` O-30。
- 关联：#110 · `debug-knowledge/mcu/addr-ack-not-device-evidence.md` · qsh-debug §7 · qsh-test-compare §2。
- **⚠️ 更正（2026-09-22 本轮实测；后半作废、待非撞址复验）**：上条"新技术事实"（被拦 ⇒ `ret=0` + `0xFF`、
  不是 NACK）取自**同址（`0x50`）**配置 ⇒ **该技术事实作废**；换址（`0x33`）后实测**被拦地址 `ret=-5`(NACK)**
  （见 #110 更正段）⇒ 由它推出的"`ret_blocked < 0` 判据在本 HW 上不成立"亦**待重验**。重验前
  **不得放宽** `ret_blocked` / `ret_free` 类断言（两种可能处置相反，**裁定权在驱动侧**，跟踪项 `OPEN_ITEMS` O-30）。
  **本条前半不受影响、仍成立**：`i2cf4` "滤波器零流量"的真因是**接线接错**（非"上游实例选错"），
  `SMBF_NONWHITELIST=0x5000` 锁存证明流量确实进了滤波器。
- 关联（新增）：`debug-knowledge/mcu/bus-addr-collision-pass-not-attributable.md`（同址判别法）。

**112. `i2cf_test` 的 `filter_blocks_nonwhitelist` 自证步稳定 FAIL（**归因未定；2026-09-23 曾据判别实验判为 H1，该判据已撤回**）**（09-22 登记；09-23 定性 → 同日撤回）
- **现象（两轮复现，非 flake）**：`filter off` 后上游读 `0x33` 仍 `ret=-5`；而 **filter on + 白名单授权
  `0x33`** 时同一条上游读**成功**（即 `filter_passthrough_whitelist` PASS）。
- **两条假设（**归因未定**）**：① 违规事务后滤波器停在 blocking/stuck 态，直到 `INTR_CLR`
  （`isr_addr_beyond_whitelist` 每笔事务前都清，故该用例过）或 `cold_reset`（`i2c_filter.c` 走
  `reset_line_toggle` 硬复位）才恢复 —— 本用例的自证步**不清中断**；② 本 HW 的 `en(false,false,·)`
  （monitor 态）本身就不转发。**2026-09-23 曾据判别实验判②成立、①证伪，该判据已撤回 ⇒ 两假设重新并列**
  （理由见文末"★ 判据撤回"段）。
- **纪律**：**`ret_free` / `ret_blocked` 类断言不得放宽**（放宽会掩盖**其它**问题）；**处置方向（改用例）
  已由 `OPEN_ITEMS` O-30 结案 —— 该案依据已换成 #116 规律 1（位置不可测），不是本条的 H1/H2**。
- 关联：#110 更正段 · `filter_passthrough_whitelist`（同 case 内 PASS）· `projects/i2cf_test/tests/COVERAGE.md`。
- **增补（2026-09-23，期望的来源等级核查 —— 只查"判据来源"，不改变"结论待定"）**：该自证步
  "关滤波器后同址应可达"的期望，全仓**查不到**硬件/厂商级依据 —— `reg_i2c_filter.h:39-49` 只给
  字段名/位域、**无行为语义**；厂商样例 `modules/lib/pfr_tpm/samples/i2c_filter_loopback/src/main.c:160-205`
  只在 `fill_bitmap` 前后**临时关开**、**从不"关着做一次读"**；全仓其它 `filter_en(...)` 调用点
  （含本工程自身）**没有第二处**在关断态下发起上游读 ⇒ 该期望**仅由驱动源码的负逻辑三元式
  （`i2c_filter.c:231-236`）推断**，且**在本次之前从未被独立验证**。⇒ 按"期望来源分级"
  （`qsh-test-gen` §1.6 第 4 条 (g)），它属**③级 = 软件位映射推断 = 待验假设**：**不得当作驱动行为的事实**、
  **更不得据此判驱动缺陷**。⇒ **H1/H2 两条假设仍并列、归因未定**，判别实验见
  `i2c_failure_triage.md`（原归档未入库） §3.4。
  （**入 skill 的只是这条通用纪律（来源分级），不是本条的结论**。⚠ 2026-09-23 曾一度把"H1 已实测定性"
  写入 `qsh-test-gen` §1.6 第 4 条 (g) 与 `qsh-driver-review` §1.11 —— **该判据已撤回**，两处已改为
  "**证据不足却当结论用**"的角度，见 (g)/(h) 与 §1.11。）
- **增补来源**：三份会话（09-21-1 / 09-22-1 / 09-23-1）的源码与归档核查，未上板。
- **★ 判据撤回（2026-09-23 同日）—— 判别实验的两条读数都不能作证据 ⇒ H1 既未证实、也未否定**：
  按 `i2c_failure_triage.md` §3.4 试验 1 上板（序列 `reset_all → switch_to_filter → filter_off → 读 0x33`，
  **前置无任何 `filter_on`、无违规拦截**）得 `fresh_off_ret=-5`，曾据此判"H1 成立、H2 证伪"。**该判据不成立**：
  1. **判读样本用裸 `i2c_read`** —— 裸读在本通路上本身不可靠（#116 规律 2：同配置 3 次得 `0,-5,-5`），
     且该步**紧跟在一次失败事务之后**，按 #116 规律 1 该位置本来就多半失败 ⇒ **单点 `-5` 不构成 H1 的证据**。
  2. **"旁路对照"步构造有误** —— 用上游 `i2c2` 发波、却把 SCLO/SDAO 交给 `i2c4`（`switch_to_master`），
     输出侧不在 i2cf4 手上 ⇒ 该步**恒 `-5`**，不构成"链路可达"的对照（`qsh-debug` §5「拓扑层」）。
  3. **同轮 `filter_passthrough_whitelist` PASS 也不能当 H1/H2 的对照** —— 它走的是 **filter on + 已授权**，
     只能证明"路径与从设备正常"，**不能区分"关滤波不转发"与"残留态"**。
  ⇒ **读数各自无效，判据整体作废**；"关滤波器 ≠ 直通"**不是已证结论**。
  - **通用教训（入 skill 的是这条，不是本条的 H1/H2）**：**"实验读数"本身也是判据，也要过"判据三问"** ——
    量具是否可靠（裸读 vs burst）？这一步是否落在可测位置（紧接被拒事务之后）？对照是否真构成对照
    （发波方/引脚所有权是否对得上）？**三条任一不成立 ⇒ 读数无判别力，不得用来给假设定性**，
    哪怕结论方向"看起来对"（改用例确实对，但依据不是 H1，而是"位置不可测"）。
    落点：`qsh-test-gen` §1.6 第 4 条 (g)/(h)、`qsh-driver-review` §1.11；同族招式见 `debug-knowledge`
    common 域 `probe-scan-selfcheck-invariants.md`。
  - 完整复核：`i2c_failure_triage.md`（原归档未入库） §9.4。实验码为**一次性诊断**
    （Kconfig `I2CF_FILTEROFF_PROBE` + `#ifdef` 块 + `tests/case_filteroff_probe/`），**未登记、不影响回归**，保留供复现。

**116. 被滤波器拦下（NACK）的一笔之后，紧接的下一笔在同通路上多半会丢；裸 `i2c_read` 不如 `i2c_burst_read` 可靠**（2026-09-23 实测）
- **规律 1（①级实测，可作结论）**：**一笔被滤波器拦下的事务之后，紧接的下一笔事务在本通路上多半会失败。**
  实测该位置 **10 次里 9 次 `-EIO`**（`post_plain`/`d_plain`/`e_plain`/`a_plain`/`p_plain`×2 + 实现 ①②⑤⑥ 的判据读），
  **中间隔一次冷复位也一样**；唯一成功的是单轮 k=0。而**再下一笔**（隔开一笔后）实测 **5/5 正常**
  （`post_burst`/`e_burst`/`q_burst`×3 全为 0）。
  - **机制未定**（滤波器 FSM / 下游从机 resync / 上游控制器，三者皆可能）——未取寄存器证据，
    **不得当结论引用**；若要定性，最小实验 = 拦截后对**同一笔读**做重试并观察寄存器/总线状态。
- **规律 2（①级实测）**：**取证/断言优先 `i2c_burst_read`，不要用裸 `i2c_read`。** 同一配置
  （冷复位 + 只授权该地址 + filter on）重复 3 轮：裸读 `0, -5, -5`；burst 在"非紧接位置" **8/8 为 0**。
  旁证：既有的 `filter_passthrough_whitelist`（PASS）用的正是 burst 形态。
- **用例设计纪律（本条的沉淀价值）**：
  1. **断言不得放在"刚被拒的事务"紧邻之后** —— 要么与失败笔**隔开**，要么**先热身一笔**（结果丢弃、不进判据）。
     原自证步"怎么写都过不了"的**真正原因**就是它恰好落在这个位置上（**不是判据写错**，见 #112）。
  2. **取证 API 选 burst 形态**（规律 2）。
  3. 该位置**也是 #112 那条③级期望判别实验的坑**：`fresh_off_ret` 与 `bypass_ret` 两条读数都落在无效位置/
     无效构造上 ⇒ 判据作废（见 #112「★ 判据撤回」）。
- 关联：#112 · `qsh-test-gen` §1.6 第 4 条 (g)/(h) · `debug-knowledge` common 域
  `probe-scan-selfcheck-invariants.md`（读数/对照必须先自证有效）。
- 证据：`i2c_failure_triage.md`（原归档未入库） §9.2 上板记录 / §9.3 规律。

**换址后的陈旧文案（残留清查，2026-09-22）**：脚本侧**已同步**（`run_test.py:151` / `test.sh:19,94` /
`i2cf_test.c:969` 均已改为"零外部器件 + 片内 target `eeprom@33`"，本次核实）；**已生成的报告未修** ——
两轮历史报告的 `i2cf_test_report.md` 头部"接线: 外接 EEPROM@0x50…"
及 `serial_*.log` 内 `0x50` 断言文案仍是旧配置 ⇒ **归因前先核产物新鲜度**（#88 / G-CLEAN-2），
旧报告**不得**用于归因。
- 关联：`qsh-test-gen` §1.6（报告头"接线"行须与实测配置一致）· KNOWN_ISSUES #88。

---

## i3c_dualcore_test 域（2026-09-22 登记）

**113. `i3c_dualcore_test case_mixed_1m_12m5` 的 `multi_msg_4` 瞬态 FAIL（flaky 观测，非驱动回归）**（2026-09-22 实测）
- 现象：全量回归（当轮实测）中该 case 的 **`multi_msg_4` 首次观测 FAIL**，
  reason = `msg3 num_xfer 0 != 8`（`i3c_controller_test.c:201`）。
- **瞬态证据（四条）**：① 同批次其余 **6 个 i3c case 的同名项 `multi_msg_4` 全 PASS**；
  ② 基线（当轮实测）该 case **PASS 35/35**；③ `reports/` 全库历史**无此前
  `FAIL - multi_msg_4`**；④ **单 case 复跑 = PASS 35/35**。⇒ 记 **flaky 观测**，**不是**驱动回归
  （本轮改动 `acquire.py` / `test_common.sh` / `run_test.py` 均不碰 i3c 固件）。
- 失效形态 = **用例内部单项瞬态数据错**（`num_xfer` 读到 0）。
- **⚠ 与 #87 是不同项，不得互相引用为同一事**：#87 = 该工程 `case_mixed_400k_6m25` / `case_pure_i3c_6m25`
  的 **prime 首轮零输出 / 套件中后段停摆**（环境 / DebugServer 层）；本条 = **用例内部单项瞬态数据错**
  （断言层）。同工程、**症状不同源**，排查时**不得并案**。
- 处置：单次 FAIL 先**重跑排除瞬态**（`qsh-test-compare` §5 第 4 条）；跨轮对比须**同 timeout**（#63）。

---

**143. `LOG_MODE_MINIMAL` 镜像上 target 的 `SUMMARY:` 行恒缺 —— 不是 target 没跑，也不是事件队列溢出**（G-ITEST-I3C-LOGMINIMAL-NO-SUMMARY，2026-10-28 实测；**未闭合**）

- **现象**：cpu2（i3c target）本轮全绿 —— cpu1 组行 `PASS (35/35)` ×2、`FAIL -` **0 条**、
  cpu2 **70** 条 `I: ready IBI sent for test N`（35/轮 × 2）—— 但 cpu2 本地 `SUMMARY:` 行 **0 条**；
  pre-MINIMAL 基线为 2 轮 × 36 = **72 条**。
- **已排除的解释**：
  - **事件队列溢出**：`tgt_event_queue` 4→16（`K_MSGQ_DEFINE(..., 16, 1)`；
    `_k_fifo_buf_tgt_event_queue` = **48 B = 16×3**，确证深度生效）重烧后**仍 0 条**。且 cpu1 侧两轮
    各 **36** 个 `Running TESTSUITE … succeeded`（35 个 target + 1 个 controller）= 35 个 `TEST_END`
    事件**全部送达并处理**；若 16 深度还会溢出，这些事件也会丢。
  - **代码没编进来**：`strings` 命中 `SUMMARY: %d/%d PASS` 等 4 条格式串 + `TGT_EVT_PRINT_SUMMARY`；
    dispatcher 的 `TGT_EVT_PRINT_SUMMARY → tgt_print_summary()` 路径在源码里。
  - **不是"日志抑制"**：MINIMAL 只改输出形态（见 `debug-knowledge` zephyr 域
    `log-mode-minimal-rewrites-to-printk.md`），其他 `I:` 行照常出。
- **当前状态（未闭合）**：丢的是 `zt_run_all()` 之后那一条 1 字节 `CMD_PRINT_SUMMARY`
  （`i3c_controller_test.c:1881` 发，target 端 `CMD_PRINT_SUMMARY → TGT_EVT_PRINT_SUMMARY`）。
  **发送侧 `(void)ctrl_send_cmd(...)` 把返回值丢弃** ⇒ "没发出去"与"发出去了但没处理"在归档里
  **无法区分**。下一步须加探针：① `ctrl_send_cmd` 返回值；② target 收到 `P` 时的 `parse_state`
  （若被前序状态机吞掉，事件根本不入队）。**改代码，未做。**
- **判读纪律**：MINIMAL 镜像上"没有 SUMMARY"**不等于 target 没跑**；判定只认 cpu1 组行 +
  双核逐项 token。target 的 `SUMMARY` 本来也不是验收口径。
- **注意（源码注释与证据冲突，本轮不改代码）**：`projects/i3c_dualcore_test/cpu1_i3c_target/src/i3c_target_test.c:236-239`
  把 4→16 写成"MINIMAL 下丢 SUMMARY 已修"的依据；证据不支持（深度 16 仍 0 条，且 TEST_END 全送达）。
- **同镜像上的正面结论（A/B，两轮）**：`CONFIG_LOG_MODE_MINIMAL=y`（irq prio 7）下
  `i3c_controller` **35/35 ×2、0 条 `FAIL -`**，而 DEFERRED 基线为 28/35 + 28/35（每轮 fail=7）；
  16 B 边界失败族两轮共 8 个名字（`big_256` / `multi_msg_4` / `read_master_abort` / `write_100`（target 侧）/
  `write_delay_read_16` / `write_indexed_read_16` / `write_read_17` / `write_read_32`）**全转绿**。
  cpu2 bin md5 `07d9e213…`（DEFERRED 基线）→ `4d3a8845…`（MINIMAL），
  cpu1 逐字节不变（`6ac9d06e…`，本轮无自变量）⇒ **日志子系统开销（DEFERRED 派发延迟）是该失败族的
  可达自变量**（中间一轮 `c94b0c30…` 是 irqprio1 镜像，不参与本次比较）；
  "更快"与"少走一条路径"未区分，机制未定。判读细则见 `qsh-test-run` §5。
- 证据 `integrated/runs/2026-10-28-i3c-logminimal/`（cpu1 `6ac9d06e…` / cpu2 `4d3a8845…`）、
  `2026-10-28-set1-i3c-recheck/`（cpu2 `9f1a1701…`，队列 16）、`2026-10-28-i3c-loglevel-ab/`
  （DEFERRED 基线）。落点 `qsh-test-run` §5。

---

**153. i3c 一侧失败后"整组 0/35"有三种形貌：命令通道 `-5` / 就绪 IBI 长度不匹配 / 之前从未触发**（G-ITEST-I3C-CASCADE-THREE-FORMS，2026-10-29 两轮实测；**判据不同，勿混用**）

- **形貌 A —— 命令通道"半死"（`-5`）**：出现 1 个数据不匹配失败（34/35，shell 正常返回）后，
  r10~r12 仍 35/35，r13 起 18/35，r14 起**恒 0/35**；此后每次 `itest run i3c_controller` 都
  `CMD_TEST_START failed: -5` / `CMD_TEST_END failed: -5`，`elapsed` 由 2.8 s 增至 4~11 s。
  两核都活着（PC 在 `arch_cpu_idle` 内的 `arch_irq_unlock`，**不是**中断风暴），只有整片重烧恢复。
  失败页显示 `CTRL_STEP: E retry`（cpu1 侧重试确有执行）⇒ **target 侧 cmd 处理线程在数据不匹配后
  不再应答**（可疑：`-EIO` 路径跳过了状态复位）——**与"cpu1 焊死"是两种不同故障**。
- **形貌 B —— 就绪 IBI 的 payload 长度不匹配**：101 轮全绿（98×35/35 + 3×34/35，三个单点失败
  r63/r70/r74 后面紧接一轮均 35/35）后第 102 轮**自发崩**：首个坏项 `hot_join`
  （`post-HJ read actual 0 != 32`），此后**每一项**都 `ready IBI timeout for test N`（各 3.4 s）
  ⇒ 6/35 → 0/35 → 0/35；静默 8 s 后单跑仍 0/35、`itest run all` 也 0/35，只有整片重烧恢复。
  与 A 的区别：**0 条** `CMD_* failed: -5`（`ctrl_send_cmd` 全返回 0，写传输成功）；控制器**收到了 IBI**
  但 `payload_len == 4`（`IBI received, 4 bytes` = `{BB,01,02,03}`），而 `ctrl_wait_ready_ibi()`
  要求**恰好 2 字节** `{BB,id}` ⇒ 永不匹配。健康轮每轮只有 **1** 条 4 字节 IBI（它自己 `ibi` 用例的），
  坏轮 **79** 条。
- **形貌 B 的现场（GDB 停机态，排除"parser 卡住"）**：cpu2 `parse_state = 0 (TGT_PARSE_IDLE)`、
  `rx_idx = 0`、`rx_buf = 45 10 01`（最后一帧是 `CMD_TEST_END` test16 result=FAIL）⇒ **target parser
  没卡住，根因不在 `parse_state`**。cpu1 I3C5 `SER = 0x0`、`SERRWARN = 0x0`、**`IBIDR = 0x00820023`**
  （同镜像健康态 `0x000010bb` = `{BB,0x10}` 就绪 IBI）；cpu2 I3C6 `SDYNADDR` 坏 `0x165` / 好 `0x265`，
  两态 `EVR = 0x103`、`SER = 0x0` 相同。可疑机制 = **上一轮遗留的 4 字节 IBI 在下一轮被当作就绪 IBI
  交付**（`raise_ibi()` 与 `raise_ready_ibi()` 走同一 IBI 通道，控制器侧没有按长度/内容丢弃），
  以及 `hot_join` 失败后 IBI 通道如何失步——**待 i3c 维护方确认**。
- **形貌 C —— "改完后再没复现"**：不是故障形貌，是**证据不足**（`qsh-test-run` §1
  G-FIX-NO-REPRO-NOT-PROOF）。不得与 A/B 并列为"修复"证据。
- **判读顺序（三步）**：① `grep -c 'CMD_.* failed: -5'` → ② 看 `IBI received, N bytes` 的 N（2 = 正常，
  4 = 形貌 B）→ ③ GDB 读 target `parse_state`（0 = parser 未卡）。**三种形貌不得互相引用**：
  早期"失败后恒 `CMD_TEST_START failed: -5`"的说法**只描述形貌 A**。
- **处置纪律（批量脚本）**：单次失败后应**重烧再判**，别把后续 0/35 当新回归；
  级联期间 `elapsed` 从 2.8 s 增至 4~11 s 本身就是形貌 A 的信号。
- 证据 `integrated/runs/2026-10-29-i3c-parser-resync/`（`round_table.txt`、`job_i3c_r102..r105_clean.log`、
  `dump_cpu1_regs{,_healthy}.log`、`dump_cpu2{,_healthy}.log`）、`.../2026-10-29-i3c-rxfne-fix/`
  （`job_i3c_r*.log`、`gdb_cpu2_state.txt`）。落点 `qsh-test-run` §5 `ref-run-traps.md`
  （G-ITEST-I3C-CASCADE-THREE-FORMS）· 归因侧 `qsh-test-compare` §5。

---

## mbedtls 配置互斥（2026-10-10 登记）

**120. `MBEDTLS_ECP_RESTARTABLE` 与 Linkedsemi ECC ALT 硬冲突，构建必失败**（2026-10-10，客户报障）
> **⚠️ 2026-10-13 修订**：本节「易错点」「处置」里"只要还用 `DELEGATION_CLIENT` 就照样触发"的结论**已过期** —— 二者已解耦（见文末「2026-10-13 修订」）。冲突本身（`RESTARTABLE` × ECC ALT 不可共存）**仍成立**。
客户在自己侧 `#define MBEDTLS_ECP_RESTARTABLE` 后，构建报：
`check_config.h:195: #error "MBEDTLS_ECP_RESTARTABLE defined, but it cannot coexist with an alternative ECP implementation"`。
- **冲突两边**：`zephyr/modules/mbedtls/configs/config-linkedsemi-alt.h:9-11` 在
  `CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT` **或**
  `CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT` 为 y 时定义
  `MBEDTLS_ECDSA_{SIGN,VERIFY,GENKEY}_ALT`；而 `check_config.h:187-195` 禁止它与 `ECP_RESTARTABLE` 共存。
- **不可调和，不是 bug**：`RESTARTABLE` 要求 ECP 实现**可中断/可恢复**；Linkedsemi 的 OTBN 硬件路径
  与代理路径**都是阻塞式**（本地直接等 OTBN；代理 `k_sem_take(..., K_FOREVER)`）。
- ⚠ **易错点（已实测五组组合；**2026-10-13 起此条已不成立，`||DELEGATION_CLIENT` 已从源码删除**）**：原 `config-linkedsemi-alt.h` 里的 `||DELEGATION_CLIENT` ⇒
  **只关 `..._OTBN_ALT` 不够**，只要还在用代理客户端就照样触发，且报错点一样，容易误判成"我已经关了加速"。
  - 实测：`RESTARTABLE`+`DELEGATION_CLIENT` → 报错；`RESTARTABLE`+`..._OTBN_ALT` → 报错；
    `RESTARTABLE` 单独 → 不报错；`DELEGATION_CLIENT` 单独 → 不报错；`DELEGATION_SERVER` 单独 → 不报错。
  - `DELEGATION_SERVER` 本身不触发，但 server 的板级 conf 通常**同时**开了 `..._OTBN_ALT=y`
    （见 `samples/crypto/otbn/delegation/mbedtls_server/boards/lsqsh_evb_cpu1.conf`）⇒ server 侧也会撞。
- **处置（二选一，无第三条路）**：去掉客户自己的 `MBEDTLS_ECP_RESTARTABLE`；或关掉 `..._OTBN_ALT`（2026-10-13 之前还需同时关 `DELEGATION_CLIENT`，现已不需要）
  走纯软件 ECP（**失去 OTBN 加速**，ECDSA 性能大幅下降）。
- **已加提前拦截**：`config-linkedsemi-tls.h` 末（`MBEDTLS_CONFIG_FILE` 链末端）新增 `#error`，
  会**指名冲突开关**，比 mbedtls 的通用报错好定位；触发范围见上五组实测。
  ⚠ 局限：`MBEDTLS_USER_CONFIG_FILE` 在本文件**之后**才处理（`build_info.h:115/130/192`），
  放在那里的定义只会被 `check_config.h` 拦下 —— 两种放置**最终都会被拦，不会漏过**。
- 备份：`tmp/config-linkedsemi-tls.h.orig-2026-10-10`、`tmp/config-linkedsemi-alt.h.orig-2026-10-10`。

### 2026-10-13 修订：`DELEGATION_CLIENT` 不再强制定义 ALT（解耦）

改动三处（规范与组合表见 `zephyr/soc/linkedsemi/lsqsh/otbn/doc/OTBN适配和使用说明.md` §6.1.3 / §9）：
- `config-linkedsemi-alt.h:16` 去掉 `|| defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT)`
  ⇒ `MBEDTLS_ECDSA_{SIGN,VERIFY,GENKEY}_ALT` **只由 `..._OTBN_ALT` 定义**
- **新增** `CONFIG_MBEDTLS_ECDSA_LINKEDSEMI_OTBN_ALT_VIA_DELEGATION`（X）：A 与 D 同时开时选择
  `mbedtls_ecdsa_*` 由**代理桩**提供（X=1）还是由**本地 `ecdsa_alt.c`** 提供（X=0，默认）
- `ecdsa_alt.c` 文件级排除条件由 `!D_CLIENT` 改为 `!(D_CLIENT && X)`（避免与代理桩重复符号；
  另有 `zephyr/modules/mbedtls/CMakeLists.txt:137` 的 `if(A)` 作第一道闸）

**实测（2026-10-13，810 工程客户端镜像，编译级）**：`-DMBEDTLS_ECP_RESTARTABLE` 经 `-DEXTRA_CFLAGS` 注入，
并已核对 `compile_commands.json` 确认进入编译命令（排除"注入失效的假通过"）。

| # | 组合 | 旧语义 | **新语义** |
|---|---|---|---|
| R1 | `RESTARTABLE` + `DELEGATION_CLIENT`（ALT 关） | ❌ 失败 | ✅ **通过** |
| R2 | `RESTARTABLE` + `..._OTBN_ALT` | ❌ 失败 | ❌ 失败（报新文案，`config-linkedsemi-tls.h:76`） |
| R3 | `RESTARTABLE` 单独 | ✅ 通过 | ✅ 通过 |
| R4 | `DELEGATION_CLIENT` 单独 | ✅ 通过 | ✅ 通过 |
| R1b | R1 上**强制**定义 ALT 宏（复原旧语义作对照） | — | ❌ 失败 |

⇒ **只有"开了 `..._OTBN_ALT`"这一种仍会撞**；代理客户端现在可与 `RESTARTABLE` 共存
（该组合下 mbedtls 走**纯软件** ECP，代理接口 `mbedtls_ls_otbn_ecdsa_*` 仍可显式调用）。

**未验证**：R1–R4 均为**编译级**证据，**未上板运行**。

**迁移提醒（解耦的副作用，仅报告未改样例）**：解耦后，既有「只开
`CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT=y`、无 ALT 项」的 conf 里，普通
`mbedtls_ecdsa_*` 会**静默退回软件**（旧语义下 CLIENT 单独即定义 ALT 宏）。实例：样例
`samples/crypto/otbn/delegation/mbedtls_client/boards/lsqsh_evb_cpu2.conf`（实测 `.config`：
`..._OTBN_ALT_NONE=y`；`nm`：`ecdsa.c.obj` 供普通名、`mbox.c.obj` 只供显式名），其 `src/ecdsa_test.c`
按**普通名**调用 ⇒ "代理"语义已失效。**修法**：加
`CONFIG_MBEDTLS_ECDSA_LINKEDSEMI_OTBN_ALT_VIA_DELEGATION=y`（或改调显式名
`mbedtls_ls_otbn_ecdsa_*`）。全仓扫描「`..._DELEGATION_CLIENT=y` 且无 ALT 项」的 conf **仅此一处**
（810 工程已按角色迁移）。另：该样例记录的 board `lsqsh_evb@1os/lsqsh/cpu{1,2}` **本就编不过**
（**先于本轮**、同 G-LSQSH-BOARD-1 族；`@2os` 方可编）。证据 `…`（原归档未入库） §5②。

---

## mbedtls ECC ALT 契约缺口（2026-10-13 登记，同日两侧修复）

**121. 委托 / 本地 ECC 的 `genkey` 曾不像标准 `mbedtls_ecdsa_genkey` 那样自行载入曲线 ⇒ 空 group（`N==0`）上 `check_pubkey` 恒 FAIL（假 FAIL）**（2026-10-13 实测；**两侧均已修**）
- **现象**：vendor / 委托 ECC 的 `genkey` 后紧接 `mbedtls_ecp_check_pubkey()` 恒 FAIL，报
  `explicit entry produced an invalid public key`；换软件实现即正常。**极易误判成"测试断言写错"**（实为产品契约缺口）。
- **根因**：`mbedtls_ecdsa_genkey` 契约含"载入曲线"这一副作用；代理桩 `mbedtls_ls_otbn_ecdsa_genkey`
  （`zephyr/soc/linkedsemi/lsqsh/otbn/mbedtls/mbedtls_otbn_crypto_mbox.c`）与本核 ALT
  `mbedtls_ecdsa_genkey`（`modules/crypto/mbedtls/library/ecdsa_alt.c:350`）**都只用 `gid` 算尺寸、
  只填 `d`/`Q`、不载入 `ctx->private_grp`** ⇒ 空 group（`N==0`）上 `check_pubkey`（要求仿射点、需已载入 group）恒 FAIL。
- **修复（2026-10-13，两侧）**：两处都自身补 `mbedtls_ecp_group_load(&ctx->private_grp, gid)`
  （本核 ALT 在白名单检查后、session acquire 前补；失败即 return，此时未持 session）⇒ 与
  `mbedtls_ecdsa_genkey()` 契约一致。**三个入口（软件 `ecdsa.c` / 本核 OTBN `ecdsa_alt.c` / 代理 `mbox.c`）
  从此行为一致，调用方不再需要任何预载。**
- **证伪性验证（上板）**：移除 `otbn_delegation_test` 测试侧全部 `mbedtls_ecp_group_load`
  （`genkey_or_fail()` / `bench` / `soak` / `run_neg_op` ctx2 那处）后，全量 **7/7 case PASS、
  双核 `PROJECT EXECUTION SUCCESSFUL`、与基线 0 差异**；服务端 TGT 不再出现 `private_grp.N==0` 整片
  FAIL（`case_default` TGT 24/24 原生 PASS、`INFO genkey: gid=3,nbits=256`、零 `Assertion failed`）。
  证据 `otbn_delegation_test_case_*/`（原归档未入库）。
- **⚠ 唯一仍需显式载 group 的路径**：**不经 `genkey` 就直接 sign/verify** 的项（如 `run_neg_op` 的
  `NEG_SIGN_D_ZERO`/`NEG_SIGN_D_N` 分支手工构造 `d` 直调 `DELEG_SIGN`，与 `genkey` 契约**无关**）。
  判据：**凡经 `genkey` 的路径都不需要预载曲线**；别据旧文给经 `genkey` 的用例加回预载。
- **招式入库**：`debug-knowledge` mcu 域 `vendor-alt-contract-mismatch.md`（方法学）；操作规则
  `qsh-test-gen` §1.6 第 12 条。
- **⚠ 代码注释引用待更正（属"勿改"文件，仅报告）**：`ecdsa_alt.c` 该段新注释引用了
  `810_driver_test/KNOWN_ISSUES.md #120`，但 **#120 是 `MBEDTLS_ECP_RESTARTABLE` × ECC ALT 冲突**，
  非本契约缺口 ⇒ 应改指 **#121**（本条）。

---

## OTBN 代理（delegation）域（2026-10-13 登记）

**122. OTBN 代理线格式放大后未同步抬 mbox 通道宽度 ⇒ 客户端全部 `-EMSGSIZE`；且两核 DT 宽度必须一致**（2026-10-13，真机实测坐实；修复 = 两侧 fifo width 32→64）
- **现象**：代理「总线化」重构后，真机**客户端每个代理调用都返回 `rc=-5`（`-EIO`）**，串口每条一现：
  `<err> mbox_linkedsem: mbox: msg size error, channel: 1, msg size: 48, mtu: 32` +
  `<wrn> mbedtls_otbn_mbox: delegation: mbox send failed`。影响本批 58 个客户端项 PASS→FAIL
  （`case_default` 17/24、`alt_via_proxy` 17/25、`explicit_api` 18/25、`seq_soak` 1/1、`throughput` 1/1、
  新 `case_rsa_delegation` 3/4），**服务端本地矩阵全 PASS**。
- **根因**：新 `struct otbn_delegate_params`（`otbn_delegation.h:45`）=
  `status(4)+op(1)+seq(1)+reserved(2)+arg[5](20)+data[5](20)` = **48 B**，而 `otbn_crypto` mbox 通道
  MTU 仍是 **32 B**（板级 dts `mboxes = <&mbox 1 32 1 32 1>`，`lsqsh_evb_cpu{1,2}.dts`）⇒
  `mbox_linkedsemi.c:180` 判 `msg->size > width` → `-EMSGSIZE` ⇒ `otbn_delegation.c:102` → 返 `-EIO`。
- **领域知识**：linkedsemi mbox 的**每通道 MTU = DT 的 `tx/rx_fifo_width`**（共享 SRAM 软件 FIFO，
  **任意字节宽、无硬件约束**）⇒ **改线格式必须同步抬 MTU，且两侧 dts 一致**。**编译期零告警**（纯编译验证抓不到）。
- **判据**：客户端"**发送失败**"=`mbox_send_dt()!=0`（如 `-EMSGSIZE`，区别于"**无应答**"= 超时 `-ETIMEDOUT`）。
- **修法**：两侧 dts `mboxes = <&mbox 1 64 1 64 1>`（或把线格式压回 ≤32 B）。
- **★ 两核 DT 宽度必须一致（反例坐实）**：跨核共享的 mbox 两核**共用同一物理 fifo 区** ⇒
  **一核 64 一核 32 混烧立即复现**上述故障（客户端 17 FAIL / `PROJECT EXECUTION FAILED`，服务端全 PASS）
  ⇒ **两核必须同批重建、同烧**（硬约束）。反例模板与操作规则见 `qsh-test-run` §4.1。
- **招式/规则入库**：`debug-knowledge` mcu 域 `mbox-channel-width-dt-fifo.md`（通道宽度是 DT/软 FIFO 属性）；
  生成规则 `qsh-test-gen` §1.6 第 13 条；证据 `otbn_delegation_test_mtu-rootcause-2026-10-13.md`（原归档未入库）。

**123. 服务端在「被代理的 ECDSA sign」上内核 panic（`_sched_spinlock` / `sys_work_q` 损坏）**（2026-10-13 实测坐实；**同日已修并上板复测通过** —— 见文末「2026-10-13 修订」；"根因未定位/只报不改"的初版状态**已过期**）
- **现象**：MTU 修复（#122，fifo 32→64）后复测，**发送路径已通**（`t01–t03` genkey 经代理 PASS、
  RSA `r01/r02` 逐字节往返 PASS），但**服务端(cpu1)处理「被代理的 ECDSA sign」时内核 panic** ⇒
  该请求及其后所有客户端代理项 FAIL（`rc=-5`/`-116`）、服务端无收尾标记（`tgt_done=None`）。
- **证据**（`serial_TGT.log`，`case_default` t04）：`ASSERTION FAIL [z_spin_lock_valid(l)] @ spinlock.h:136
  Invalid spinlock 0x1010c44c` + `mcause:7 Store/AMO access fault  mtval:1012d874` +
  `>>> ZEPHYR FATAL ERROR 4: Kernel panic on CPU 0` + `Current thread: (sysworkq)`。
- **符号解析**（target elf）：`0x1010c44c=_sched_spinlock`、`0x1012d874=sys_work_q_stack+0x2f4`、
  `0x10108410=k_sys_work_q` ⇒ **内核内存损坏，线程 = 系统工作队列**。
- **定位**：传输层没问题（genkey/RSA 代理往返成立）⇒ 缺陷在服务端 sign 路径 `otbn_deleg_ecdsa_sign`
  （`mbedtls_otbn_crypto_mbox.c:357`，跑在 `sysworkq`）。**关键区分**：服务端**本地** sign
  （`case_dead_channel`/`case_no_server` 的 TGT，不经代理）24 项全 PASS ⇒ **只在跨核代理这一跳崩**。
- **嫌疑机制（未验证）**：`sysworkq` 栈仅 `CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE=1024`、帧内含大结构
  `mbedtls_ecdsa_context` + sign 深调用链（含模逆）⇒ 栈溢出/越界。
- **判据纪律**：①「发送成功」≠「调用成功」—— 修好 MTU 只是**暴露出下一层缺陷**（与 #122 **互补**，非矛盾）；
  ② 负向用例（期望 `rc≠0`）在**服务端死后"PASS"是假 PASS**（死服务器返回 `-EIO` 也满足），归因/判定不得采信；
  ③ 内核 panic 现场应做**符号解析**（`Invalid spinlock X` / `mtval` / `Current thread` 三者）再下结论，别停在 `mcause`。
- **招式入库**：`debug-knowledge` zephyr 域 `kernel-panic-scene-symbol-resolution.md`；负向判据
  `qsh-test-gen` §1.6 第 4 条；证据 `otbn_delegation_test_mtu-rootcause-2026-10-13.md`（原归档未入库） §2–§5。

### 2026-10-13 修订：已修（服务端迁出 system workqueue）

**修法**：服务端 worker 从 `sysworkq`（`CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE=1024`）迁到**独立线程**
`K_THREAD_DEFINE(otbn_deleg_thread, 8192, server_thread, …, 优先级 2, …)`（`zephyr/soc/linkedsemi/lsqsh/otbn/otbn_delegation.c`）；
请求队列改 `K_MSGQ_DEFINE` 静态初始化（线程可在 `otbn_deleg_server_init()` 之前就阻塞其上）。
顺带解决一个设计毛病：475 ms 的 RSA modexp 原先跑在系统工作队列上，会把其它系统 work 堵死。
该文件原就有一句注释掉的 `// K_THREAD_DEFINE(consumer_thread_id, 1024, …)` —— 本就是这个意图，只是栈给得太小。

**复测（第三轮上板，两核同批 pristine 重建后同烧）**：
- `otbn_delegation_test` **8/8 case 双核 PASS**（`PROJECT EXECUTION SUCCESSFUL`）；
- 原有 7 个 case 与重构前基线**逐项 0 差异（124 项）**；上一轮自 `t04_sign_p256` 起的 67 项 DIFF 全部消失；
- 同时保持：`t01–t03` genkey 经代理 PASS、RSA `r01/r02` 逐字节往返 PASS、`r90` 屏蔽通道后超时非零。

**⚠️ 边界（不得据本条下强结论）**：
- "栈溢出"是**归因**，与本轮"迁到 8 KB 独立线程后 panic 消失"**一致但未被独立测量**
  （panic 已消失 ⇒ 无现场可抓，未插桩测线程栈水位）。若将来在别处复现同类 panic，仍应按上面的符号解析三步走。
- 本节上面那条"负向用例在服务端死后假 PASS"的**判据纪律仍然有效**，与是否已修无关。

---

**124. 库无关的 OTBN 代理总线源被"单库开关"门控 ⇒ wolfssl-only 镜像不编总线源、链接期 `undefined reference to 'ls_otbn_delegation_server_init'`**（2026-10-14 发现并修复）
- **现象**：`zephyr/soc/linkedsemi/lsqsh/otbn/CMakeLists.txt` 里代理总线源 `otbn_delegation.c` 的挂载
  `zephyr_library_sources_ifdef(...)` 曾放在 **`if(CONFIG_MBEDTLS)` 块内部** ⇒ **wolfssl-only 构建**
  （`CONFIG_MBEDTLS=n`、`CONFIG_WOLFSSL_LINKEDSEMI_OTBN_DELEGATION_SERVER=y`）**根本不编这个源** ⇒
  链接期 `soc.c(...): undefined reference to 'ls_otbn_delegation_server_init'`。
- **形貌（判据）**：改名 / 搬迁总线 init 后，**只在 wolfssl 侧链不过、mbedtls 侧全好** ——
  构建/链接失败**只出现在一侧库**（**非对称**），另一侧"全好"。
- **根因**：代理总线 `otbn_delegation.c` **是库无关的公共源**（mbedtls 与 wolfssl 的委托端都用它），
  却被挂在**单库开关**（`CONFIG_MBEDTLS`）之下 ⇒ 不选该库的镜像被**静默剔除**该源（编译期零告警）。
- **修法（已修）**：把总线源**提到 `if(CONFIG_MBEDTLS)` 之外**，只按**两侧共同 select 的通用符号**
  `CONFIG_LS_OTBN_DELEGATION` 门控（mbedtls / wolfssl 两侧都 `select` 它）。
- **通用坑（可复用）**：把一个"库无关"的公共源放进某个库的 `if()` 里 ⇒ 只有那个库开的镜像才编得到它；
  **跨库共用源要按通用开关门控**。招式入库 `debug-knowledge` common 域 `shared-build-unit-wrong-gate.md`；
  诊断行 `qsh-test-run` §6；证据 当轮实测。

---

**125. 用例的驱动 config 结构体漏填"驱动会断言"的字段 ⇒ `CONFIG_ASSERT=y` 下正对照 `k_panic`，该项串口仍打 `PASS`（假 PASS）且被测守卫根本未被覆盖**（2026-10-22 实测；历史两轮同形貌；**源码已补、跑侧未复验**）
- **现象**：`dma_test::test_dma_invalid_channel` 判 `FAIL (6/7)`，但串口该项打 `PASS`。
  `serial_TGT.log:21` = `ASSERTION FAIL [cfg->source_burst_length > 0] @ dma_dw_common.c:204`；
  `:52` `ZEPHYR FATAL ERROR 4: Kernel panic on CPU 0`；`:53` `Current thread: … (test_dma_invalid_channel)`；
  `:55` 仍 `PASS`；`:73` `PROJECT EXECUTION SUCCESSFUL`。
- **根因**：用例 `cfg`（`dma_test.c:228`）只设了 `dma_slot / channel_direction / source,dest_data_size /
  block_count / head_block`，**未设 `source_burst_length` / `dest_burst_length`**（零初始化）；
  `dw_dma_config()` 的 `__ASSERT_NO_MSG(cfg->source_burst_length > 0)`（`dma_dw_common.c:204`）
  在**正对照 `dma_config(ch0)`** 处 panic ⇒ `dma_config(ch99)` 的通道越界守卫（`-EINVAL`）**从未执行**。
- **假 PASS 机制**：内核 `__ASSERT` panic **终止测试线程**，`ztest_test_fail()` 未被调用 ⇒ 逐项结果
  停在**初值 `PASS`**；panic 后 ztest 继续跑后续项、收尾标记照打。与 #123「服务端死后负向用例假 PASS」
  同族（都是"没跑到"被记成"过了"）。
- **不是驱动回归**：该断言由 `dc7238fbab53` 引入，是 HEAD 祖先，不在本轮三个 DMA 提交
  （`e69b5d184c3` / `501e782e48f` / `6090210eaef`）内；同形貌 panic（当时断言行 `dma_dw_common.c:206`）
  已存在于 当轮实测 与 当轮实测，那两轮判 `PASS (7/7)` ⇒ 差异来自
  **判定口径收紧**（现按"窗口内出现 `ZEPHYR FATAL ERROR`"判 FAIL）。
- **状态（2026-10-22）**：`projects/dma_test/cpu1_dma_test/src/dma_test.c` 已见补入
  `source_burst_length = 1` / `dest_burst_length = 1`（文件 mtime **18:10**），但归档 ELF / object 为
  **18:00**、归档串口日志 **18:08** ⇒ **修复晚于本次运行，尚未重建验证**。下轮必须**重建**后复跑，
  勿用 `--skip-build` 复用旧 ELF（G-FAMFILL-1 / #88）。
- **判据纪律**：① 窗口内出现 `ZEPHYR FATAL ERROR` / `ASSERTION FAIL [` 的项**不得计 PASS**；
  ② `ASSERTION FAIL [...] @`（内核 `__ASSERT`）≠ `Assertion failed at <file>:<line>`（ztest `zassert`，
  正常 FAIL 路径）—— 归因不得写成"断言失败"；③ 正对照 panic ⇒ 被测负向路径的覆盖是**假的**，
  报告必须写覆盖损失，且不得据此反推"该守卫没回归"。
- 生成期规则 `qsh-test-gen` §1.6 第 18 条；校验项 `qsh-test-validate` §1.10 **ab / ac**；
  归因口径 `qsh-test-compare` §2 + §4.1；证据 `failures/dma_test_default.md`（原归档未入库）。

---

**126. `spif::cmd_idx_accessors` 固定槽 5 的 DUMMY_CYCLE[12:8] 写不进/回读为 0 —— 确定性 FAIL（驱动侧待复核）**（2026-10-23 登记）
- **现象**：整合 `itest run spif` 两轮一致 `FAIL 17/18`，仅 `cmd_idx_accessors` 失败：
  `INFO cmd_idx_accessors: slot5_raw=0x77,cmd=0x77,raw_dummy=0,get_dummy=0`；
  `spif_test.c:341: (dummy not equal to 9)`。同项两轮（`run2` 与 `repeat`）逐值相同。
- **判读**：`cmd` 字段读回正常（0x77）而 `dummy` 字段恒 0 ⇒ 按用例自带诊断口径 =
  **固定槽 5 的 DUMMY_CYCLE[12:8] 写路径未生效**，不是总线流量/跳线问题。
- **状态**：**未改代码**，待驱动侧复核 `spi_filter.c` 的 `set_dummy_by_idx` 写路径
  （或确认该字段在固定槽是否为只读/保留）。
- **判据**：`slot5_raw` 正常而 `raw_dummy/get_dummy` 恒 0 ⇒ 先把范围缩到该字段写路径。
- 证据：`integrated/build/run2/shell_spif.txt`、`shell_spi.txt`、`repeat/shell2_spi.txt`。

---

**127. `reg_i2c_filter.h` 孤立反引号 ⇒ `stray` backtick 编译错误，任何包含它的编译必失败（整合曾因此排除 i2cf）**（2026-10-23 登记；同日核验已修）
- **现象**：`modules/lib/pfr_tpm/drivers/pfr/i2c/reg_i2c_filter.h:56` 有一行孤立反引号，
  `projects/i2cf_test` 编译报 `error: stray '…' in program`。**原始工程同样失败**（非整合引入）。
- **关键点**：`#include "reg_i2c_filter.h"` 先搜包含者所在目录，**临时 `-I` 无法遮蔽**同目录的坏头
  ⇒ 修好前只能把 i2cf 从整合集排除。
- **状态（2026-10-23 核验）**：该文件已无孤立反引号（grep 整行仅一个反引号的行无命中）⇒ 视为已修；
  重新并入整合后 `run4` 的 `itest run i2cf` **PASS 19/19**（见 #128）。
- **教训**：编译报错落在第三方头时，先用**原工程复现**区分"整合引入"与"既有缺陷"；
  招式 `debug-knowledge` common 域 `quoted-include-source-dir-first.md`。
- 证据：`tmp/m0_integrated/logs/i2cf_orig_check.log`。

---

**128. i2cf 旁路读写的 `addr=0x33` 是片内 target：未注册时 4 项恒 FAIL（`wr/rd=-5`、读回全 0），注册后全转 PASS**（2026-10-23 登记；测试侧已修并复验）
- **现象（未修时）**：整合 `itest run i2cf` 两轮一致 4 项 FAIL：
  `EM_P0 addr=0x33 pat=a55a1122 wr=-5 rd=-5 chk=00000000`（旁路写/读片内 target 均 -EIO）、
  `filter_passthrough_whitelist` 读回全 `00`、`filter_blocks_nonwhitelist` 未阻断、
  `master_eeprom_rw` 备份读 -EIO；而 `slave_addr_scan` 只扫到 `0x50`（板载器件）。
- **根因**：用例以 `0x33` 为片内 target，但该 target **没有注册** ⇒ 总线上无人应答（-EIO），
  滤波器旁路自然也无数据；不是外部跳线问题。
- **修法（测试侧，未改驱动）**：启动阶段注册片内 i2c target（`eeprom@33 @0x33`），
  `run4` 启动日志出现 `on-chip i2c target registered: eeprom@33 @0x33` 后
  `itest run i2cf` **PASS 19/19**（`EM_P0 ... wr=0 rd=0 chk=a55a1122`；
  非白名单地址 `0x2a` 仍正确 `ret=-5`）。
- **判据**：片内 target 类用例先确认 target 已注册并有地址；`slave_addr_scan` 只看到
  板载器件（`0x50`）而看不到目标地址 ⇒ 先查注册，别按接线查。
- 证据：`integrated/build/run2/shell_i2cf.txt`、`repeat/shell2_i2cf.txt`（修前）；
  `integrated/build/run4/shell_i2cf.txt`、`normal_serial.log`、`RESULTS.md`（修后）。

---

**129. `itest run rtc` 首轮在 `drift_measure` 内触发整机复位（原因未定位），复位清零 ztest 统计致 summary 缩水**（2026-10-23 登记）
- **现象**：`drift_measure` 执行中串口出现 bootrom 标记 `flash reset...` / `Flash Boot...`
  （约 57 s uptime），复位后重发命令 `drift_ms=0`、`5/5 PASS`。
  批次结束的 `itest summary` 只剩复位后跑过的 rtc/wdt/wdt_boundary（`pass=29`），
  补跑其余 suite 后恢复 `pass=139 fail=5`。
- **已排除**：复位后连续运行 >4 min 无再复位 ⇒ 不是"未喂的 32 s IWDG"周期复位。
- **未定位**：固件不打印 `reset_reason`，复位源未知；本轮**未改代码**。
- **判据**：`summary` 只统计复位后跑过的 suite ⇒ **不是**"其余 suite 没跑"；
  跨复位的完整台账要按每轮 `run group` 输出或补跑后对账。
- 招式 `debug-knowledge` zephyr 域 `reset-semantics-shmem-vs-ztest-stats.md`；
  证据 `integrated/build/run2/shell_rtc.txt`、`shell_summary.txt`、`shell_summary_final.txt`。

---

**130. `flash_program.py --dump-out`（读回校验）会硬复位板子且**不运行** ⇒ 之后串口 shell 探针无回应，形貌酷似固件挂死**（2026-10-23 登记；工具行为类环境坑，非驱动缺陷）
- **现象**：读回完成后串口探针（发 `\r\n` 等窗口）零回应，banner 不回、也无 `uart:~$`；
  与"固件挂死 / 串口坏 / 口号错"的形貌一致，极易往固件侧排查。
- **根因（源码逐行核对）**：`scripts/flash_program.py::_do_dump()` 调
  `_build_config(..., reset_and_run=False, ...)` **写死**；而 `_build_config()` 对所有会话固定
  `ConnectType: 1`（硬复位连接）⇒ 读回时板子**先被硬复位**，`ResetAndRun: false` ⇒
  **复位后 CPU 不运行**。`--dump-out` 与 `--bin` 互斥，这条路径没有"顺带重烧并启动"的副作用。
  推断（同一源码路径、未单独实测）：`--bin` 烧录不带 `--reset-and-run` 时同理。
- **判据（先验廉价可逆假设）**：最近一次动作是 `--dump-out`（含带 `--compare` 的读回）且串口静默
  ⇒ **先按"板子被 dump 复位且未运行"处理**——一步 GDB 即可证伪，不动固件、不换口号、不拆接线；
  恢复不了再按 `qsh-debug` §2.3（连接残留）/ §4.2（串口链路）继续查。
- **恢复**：GDB `target remote 127.0.0.1:1025` → `reset` → `continue`（恢复后 `uart:~$` 立即回）；
  或重新烧录带 `--reset-and-run`（`dbg_run.py --xip` 默认带）。
- **预防**：读回校验排在**一轮 shell 会话之前**（或整轮测试收尾），别夹在"固件已跑起来、还要继续用
  shell"的中间；读回后要继续走 shell，显式 `reset` + `continue` 收尾。
- **证据**（`integrated/build/run8/`）：`readback_cpu1_0x6a000.bin` 19:55 生成 → `debugserver.log`
  19:56:25 GDB 连入 / 19:57:05 断开 → `shell_probe_a.txt`（19:58）`uart:~$` 恢复；
  另有 `flash_run8_a.txt`、`RESULTS.md` §0（独立读回校验段）/ §2.1。
- 落点：`qsh-test-run` §8 · `qsh-debug` `ref-flash-variants.md` §3 · `qsh-debug` §7 速查行 ·
  `qsh-test-run` `ref-xip-flash.md`（命令旁警示）· `SPEC_REFERENCE` §6.7.5。

---

**131. `itest` 的 suite 行 / `summary` 是「累计口径」（`G-ITEST-CUMULATIVE-STATS`），`results:` 行才是本轮快照 —— 同一 boot 内重复跑会累加，`fail_used` 不重置致同一 FAIL 重复打印**（2026-10-23 登记；框架计数语义，非用例失败；未改代码）
- **现象**：同一上电周期内重复 `itest run <suite>`（含先单跑再 `itest run safe`）时，suite 行逐次变大：
  iopmp `7/7 → 14/14 → 21/21 → 28/28 → 35/35`，spif `17/18` → `34/36`；`itest run safe` 打印
  `group 'safe' done: suites=12 pass=181 fail=2`，而**该次实际新增 143 PASS / 1 FAIL**
  （= 143 + iopmp 先前 3 轮 21 + spif 先前 1 轮 17；fail 1+1）。同一条 `itest summary` 又并列打出
  `summary: pass=188 fail=2` 与 `results: pass=143 fail=1 not_run=368`。
- **根因**：`itest_run.c::suite_totals()` 累加 `z_ztest_unit_test::stats->pass_count/fail_count`，
  而 ztest 的 `stats` 在同一 boot 内**不因再次 `z_ztest_run_test_suite()` 而清零** ⇒ suite 行/组聚合 = 累计。
  两个口径来源不同：`summary:`/suite 行来自 ztest stats（**累计**）；`results:` 来自 `itest_results[]`
  槽位快照（**去重后的当前状态**，144 个 safe 用例 = 143 PASS + 1 FAIL，其余 368 NOT_RUN）。
- **FAIL 重复打印**：`itest_results_capture()` 每次调用都把 FAIL 追加进 `itest_fail_*` 槽，而 `fail_used`
  只在 boot 的 `itest_results_init()` 复位 ⇒ 同一 `idx=145 reason=spif::cmd_idx_accessors` 打印两行
  （`fail_count=1` 与 `fail_count=2`）。
- **判据**：**本轮量** = `results:` 快照，或与上一轮 summary 作差；suite 行/`summary:` 只当累计台账。
  两个口径并列**不是数据矛盾**；逐项 `PASS -` / `FAIL -` 才是用例判据 —— 不得据此把
  `pass=181 fail=2` 读成"12 个 suite 全失败"或"新增失败"。
- **状态**：未改代码。框架侧建议（未实施）：suite 行读"本轮增量"或显式标注 `cumulative`，
  并与 `results` 统一口径；`itest summary` 前重置 `fail_used`（或按 idx 去重覆盖）。
- 落点 `qsh-test-run` §5；证据 `integrated/build/run11/RESULTS.md` §5.1–§5.3、§6。

---

**134. 主线程栈 4096 B 装不下 `mbedtls_ls_otbn_rsa_modexp()` 的 4 个 `MBEDTLS_MPI_MAX_SIZE` 缓冲 ⇒ 首次调用即 `ZEPHYR FATAL ERROR 2: Stack overflow`（G-CPU2-MAIN-STACK，2026-10-26 实测；16384 复测通过）**
- **机制（源码逐行）**：`modules/crypto/mbedtls/library/rsa_alt.c:456-463` 在栈上声明
  `n_le/exp_le/in_le/out_le[MBEDTLS_MPI_MAX_SIZE]`；`MBEDTLS_MPI_MAX_SIZE = 1024`
  （`mbedtls/bignum.h:73`）⇒ **仅这 4 个数组 = 4096 B**，再加 `rsa_otbn_modexp()` 内部帧。
  同一事实在 `zephyr/soc/linkedsemi/lsqsh/otbn/otbn_delegation.c:150-161` 的注释里已记录
  （服务端因此用 8 KB 独立线程）。RSA keygen 也是同量级：`rsa_alt.c:314-317` 含
  `p_le/q_le[512]` + `n_le/d_le[1024]` ≈ 3 KB。
- **形貌/判据**：`ZEPHYR FATAL ERROR 2: Stack overflow on CPU 0`、
  `Current thread: … (main)`、store fault（`sp`/`mtval` 落在低地址）；崩溃点**恰在
  重型 crypto 项**，本核其后各项无结果行。**同批另一核依赖它的项会超时/缺 token**
  （实测 cpu1 `roundtrip` → `echo timeout at seq 0`，1.018 s）—— 归因先扫两核日志，
  别按失败项所在核的驱动/回环排查（判读见 `qsh-test-compare` §4.1）。核算 = `build/<role>/zephyr/.config` 的
  `CONFIG_MAIN_STACK_SIZE` 与 `bignum.h` 的 `MBEDTLS_MPI_MAX_SIZE`（ztest 默认在 main 线程跑）。
- **实测（perf_test `case_default`）**：cpu2 `prj.conf` 仅把 `CONFIG_MAIN_STACK_SIZE`
  4096→**16384**、`-p always` 重建（`.config` 读到 16384）后，cpu1 **21/21** + cpu2 **11/11**
  PASS、两核 `SUCCESSFUL`（**32/32**）；`rsa2048_modexp` PASS 且 `ops/s=15.86`（us=63071）；
  无 panic/复位/超时。⇒ **4096 是唯一必要因**，无需改函数为独立线程或静态/堆缓冲。
- **修法**：重型 crypto 工程的 main 栈按 **16384** 配（实测通过值；4096 实测必崩）。
  通用核算式 `MAIN_STACK_SIZE ≥ Σ(调用链上最大一组栈缓冲) + 余量`，别只看单个上限宏。
- 落点 `qsh-test-gen` §1.6 第 31 条 · 校验 `qsh-test-validate` §1.3 · 同族 #123（独立线程栈）。

---

**135. cpu2 开 SHA/SM3 硬件 ALT 依赖 `&dmac2`（板级默认 disabled），而两核同用 dmac2 会让 cpu1 的 SHA 性能塌到超时（G-SHA-HWALT-DMAC2，2026-10-26 实测）**
- **编译期依赖**：`sha256_alt.c:824-846` 在
  `(CONFIG_MBEDTLS_SHA224_SHA256_LINKEDSEMI_HARDWARE_ALT || CONFIG_MBEDTLS_SM3_LINKEDSEMI_HARDWARE_ALT) && CONFIG_DMA`
  下无条件 `DEVICE_DT_GET(DT_NODELABEL(dmac2))`（`CONFIG_SHA224_SHA256_SM3_DMA1` 默认未定义 ⇒ 恒选 dmac2）。
  而 `zephyr/dts/riscv/linkedsemi/lsqsh.dtsi:163-177` 的 `dmac2` 与 cpu2 板级均默认 `disabled`
  ⇒ 编译报 `__device_dts_ord_<N> undeclared`（**节点有 DT ordinal、没有 device**），
  不是头文件/驱动缺失。修法 = 该核 overlay 加 `&dmac2 { status = "okay"; };`
  （与 #82 的 DW SPI 同一依赖；perf_test cpu1 已如此）。
- **运行期代价（实测）**：给 cpu2 也打开 dmac2 后两核同用同一控制器，cpu1 的 sha256 perf
  从 ~44 µs 塌到 **10,000,116 µs/轮**（每轮 10 s 超时）并报
  `E: dmac@40042000: status_intr = 0`；cpu2 侧换回 OTBN ALT（不碰 dmac2）后 cpu1 恢复
  **23~70 MB/s**。⇒ cpu2 硬件加密引擎方案必须计入两核 DMA 争用。
- **判据**：只改 cpu2 配置、cpu1 既有项突然超时 ⇒ **先疑 DMA 争用**，别按 cpu1 驱动回归排查；
  编译报 `__device_dts_ord_*` 落在 SHA ALT ⇒ 先核该核 DT 的 `dmac2` status。
- **2026-10-27 复测：修复生效（cpu2 换回 OTBN ALT、dmac2 只归 cpu1）**。两轮独立回归（`regress2`
  17:30–17:57、`set1-final` 18:41 起，均为全新构建 + 重烧两 bin）结果一致：
  `itest run safe` 内 **`dma 7/7`**（含 `test_dma_dmac2_transfer` PASS，`INFO bytes=256,status=1`，0.005 s）
  且 **`perf_crypto 11/11`**、`PASS - sha256 in 0.029 seconds`（四档 459/456/821/3258 µs），
  **没有** `status_intr = 0` / 每档 10 s 超时。两点值得记住：
  ① `dma` suite 在 `safe` 里**排在 `perf_crypto` 之前**，即"曾经置坏的次序"如今同轮通过 ⇒ 次序效应
  随争用消除而消失，不是被超时掩盖；② "perf_crypto 卡死"从来不是它自身问题，**归因入口是 dmac2 争用**。
  执行侧判据 `qsh-test-run` §5（等长 10 s 超时 + `status_intr = 0` ⇒ 先查两核 `dmac2` status）。
  证据 `integrated/runs/2026-10-27-set1-final/`（`c1.raw.log`、`bin_md5.txt`：cpu1 `262b1427…` /
  cpu2 `8930f6d2…`）。
- 落点 `qsh-test-gen` §1.6 第 32 条 · 校验 `qsh-test-validate` §1.3（WARN）。

## 内核初始化 / 异常钩子（2026-10-27 登记）

**138. 2os cpu2 镜像在 PRE_KERNEL_1 之前的 trap 会进入无限 fault 循环**（G-ITEST-CRYPTO-CPU2-PREKERNEL-TRAP-LOOP / G-ITEST-CRYPTO-CPU2-FIRST-TRAP-FOUND，2026-10-27 两轮实测；**首次 trap 已于 `set2-crypto-r3` 定位 = PMP 断言 panic**，死循环机制由源码 + 内存转储坐实）

- **现象**：cpu2 串口 **0 字节（连 banner 都没有）**；cpu1 侧 `[itest] boot_peer rc=0` 后
  `[itest] peer NOT ready (rc=-116)`。cpu2 的 15 个 suite / keygen / 中继行全部无数据；
  同一轮 cpu1 侧 **44/44 PASS**（hash 7 / cipher 19 / ecc 3 / rsa 4 / perf_crypto 11，0 条 `FAIL -`）
  ⇒ 故障只在 cpu2 的启动路径。
- **首次 trap 已定位（`set2-crypto-r3`）**：
  `z_cstart` → `arch_kernel_init`（`zephyr/kernel/init.c:758`）→ `z_riscv_pmp_init`
  （`zephyr/arch/riscv/core/pmp.c:349`）→ `set_pmp_entry`（`pmp.c:356-360`，
  `__rom_region_start=0x10000000`、`__rom_region_size=0x573d8`）→
  `__ASSERT((size & (CONFIG_PMP_GRANULARITY - 1)) == 0, "misaligned size")`（`pmp.c:165`）失败
  —— `0x573d8 & 127 = 88`，`CONFIG_PMP_GRANULARITY=128`
  （`zephyr/soc/linkedsemi/lsqsh/Kconfig.defconfig:308`）→ `assert_post_action`
  （`assert.c:44`：`li a0,4; li t0,0; ecall`）→ k_panic。
  原始 ESF（cpu2 IRQ 栈 `0x100b2d20`，归档 `irqstack.bin`）逐字段吻合：`ra=0x10011dee`
  （= `set_pmp_entry` 里 `jal assert_post_action` 的下一条，addr2line `pmp.c:165`）、
  `mepc=0x1000e4dc`（= `ecall+4`，addr2line `assert.c:44`）、`a0=4`、`a1=165`（断言行号）、
  `mstatus=0x80007800`。⇒ **首个异常是 PMP 参数断言，不是 SoC 故障钩子**。
- **为什么会无限循环**：断言走 `k_panic` 进入 fatal 路径，而此刻 kernel 尚未初始化 ——
  `_kernel @0x1009ac28` 全 0（归档 `kernel.bin`）⇒ `_current == NULL` ⇒ `_Fault` →
  `bad_stack_pointer`（`zephyr/arch/riscv/core/fatal.c:175`）读 `_current->stack_info.start`
  （`struct k_thread` 内偏移 `0xa8`；`_current==NULL` ⇒ 访问地址 `0xa8`）再 fault。
  采样序列先落在 ecall 处理路径（`is_kernel_syscall`，`isr.S:409`，2 次），其后 **7 次恒为
  `0x10011c94`**（`bad_stack_pointer`，`fatal.c:175`），`mcause=0x30000005`
  （load access fault）、`mtval=0xa8` ⇒ 同一 fault 反复触发，控制台永远到不了。
- **链接侧原因（为什么 cpu2 的 size 不对齐）**：`zephyr/soc/linkedsemi/common/linker.ld:449-465`
  的 `.last_section` 里，内容（`LONG(ID)` + `MPU_MIN_SIZE_ALIGN` = `ALIGN(CONFIG_NOCACHE_GRANULARITY)`）
  整段被 `#ifdef CONFIG_LINKER_LAST_SECTION_ID` 包着；cpu2 生效 `.config` 为
  `# CONFIG_LINKER_LAST_SECTION_ID is not set` ⇒ 该 section 为空（ELF 里无 `.last_section`）⇒
  `__rom_region_end = LOADADDR(.last_section) + 0` 直接取 `.rodata` 末尾 `0x100573d8`，
  **没有任何按 `CONFIG_PMP_GRANULARITY` 的对齐**。cpu1 同配置为 `y`（有 `.last_section`，
  0x08056000 收尾）⇒ `__rom_region_size=0x45f00` 对齐、正常启动。
- **判据（cpu2 0 字节时）**：`nm <cpu2.elf> | grep __rom_region_size`，算
  `size % CONFIG_PMP_GRANULARITY`；**`≠ 0` ⇒ 判本缺陷**（实测 cpu2 `0x573d8` → 88；
  cpu1 `0x45f00` → 0；`itest_all/cpu2` `0x1d000` → 0，故该镜像能启动）。
  再叠加交叉确认："PC 在 `_Fault`/`bad_stack_pointer` + `mtval=0xa8` + `_kernel` 全 0"。
  **"0 字节"本身绝不是判据**：反例 `integrated/runs/2026-10-27-verify4/trng_nocpu2` 的 c2 = 0 B
  而 cpu1 全 PASS（该轮 cpu2 不参与）；cpu2 控制台配错（`uart4`/`uart5`）同样 0 字节。
  也别按"OTBN 卡死 / 栈溢出 / 串口配置"排查。`hbreak isr_stacking_mcause` 在 SRST 后**不生效**，
  抓第一次 trap 只能靠 PC/`mtval` 采样。
- **处置方向（分析结论；三选一；本文档不改源码）**：
  注（并发状态）：`linker.ld` 已在 **19:55:33** 被**另一会话**按 ① 改动
  （`MPU_MIN_SIZE_ALIGN` 移出 `CONFIG_LINKER_LAST_SECTION_ID` 的 `#ifdef`）；本条证据全部对应
  **改动前**（19:27 构建）的镜像，该改动**尚未重建 / 上板复验**，交付状态仍为「未交付」。
  ① **根因侧**：`.last_section` 无条件按 `CONFIG_PMP_GRANULARITY` 对齐（当前只有
  `LINKER_LAST_SECTION_ID=y` 时的 `ALIGN(4096)`；128 | 4096，二者兼容）；
  ② **启用既有开关**：`CONFIG_LINKER_LAST_SECTION_ID=y`（cpu1 即如此）让 `LINKER_LAST_SECTION_ID`
  的填充字 + `ALIGN(4096)` 生效；
  ③ **改 PMP 粒度**：调 `CONFIG_PMP_GRANULARITY` 到能整除该核 `__rom_region_size` —— 只是绕开，
  且受硬件支持粒度限制，不推荐。选 ①/② 后必须复核 `__rom_region_size % CONFIG_PMP_GRANULARITY == 0`。
- **上一轮形貌（ready 门之前；已修）**：`isr_stacking_mcause()`
  （`zephyr/soc/linkedsemi/common/e906/soc_isr_stacking_e906.c:27-38`）曾对**任何 trap** 先
  `flash_ls_ex_op(&zephyr_flash_controller_ram_struct, SUSPEND, …)`，而该结构由同文件 `:19-25` 的
  **PRE_KERNEL_1** SYS_INIT 才填充 ⇒ 在该时点之前 trap 时 `dev->data == NULL`，
  `soc_flash_ls_client.c:481` 首句 `priv = dev->data` → 读 `0x20` load access fault，嵌套 trap
  再次进同一函数（`irq_nested_level` 永不增）⇒ 循环。**该路径现由 `zephyr_flash_ram_struct_ready`
  门（同文件 `:15/:23/:41`）挡住且实测有效**：本轮同一镜像 `flash_ls_ex_op` / `mtval=0x20` 形貌
  **已消失**，trap 得以被上报到 PMP 断言。⇒ 若日后去掉该门，旧形貌会复发
  （判据：PC 在 `flash_ls_ex_op` 内 + `mtval` 为 `0x20` 一类小偏移）。
  另：delegation client 是**板级 DT 默认**（`zephyr/boards/linkedsemi/lsqsh_evb/lsqsh_evb_cpu2.dts:93-94`
  的 `qspi1` + `zephyr/drivers/flash/Kconfig.ls:39-41` default y）⇒ 对全部 2os cpu2 镜像成立，
  与工程配置无关。
- 证据 `integrated/runs/2026-10-27-set2-crypto-r3/`（`c2.raw.log` 0 B、`c1.raw.log:65-70`、
  `pc_sample*.log`、`irqstack.bin`、`kernel.bin`、`bin_md5.txt`）；上一轮 `2026-10-27-set2-crypto/`
  （cpu2 `b11e02ce…`）。落点 `qsh-debug` §6 / §7 · `qsh-test-run` §1 ·
  `integrated/sets/itest_crypto/COVERAGE.md`。

---

## 双核共享外设 / 跨核 ISR（2026-10-28 登记）

**144. 非 owner 核实例化了共享外设的 ISR ⇒ 对端一用该外设，本核在 idle 上下文 load fault**（G-ITEST-CROSS-CORE-SPI1-ISR-CRASH / G-ITEST-CROSS-CORE-SPI3-ISR-CRASH，2026-10-28 两实例实测）

- **同族两实例**（机制、判据、处置相同，只有节点不同）：

  | 实例 | 共享外设 | 非 owner 核为什么打开了它 | 崩溃帧 |
  |---|---|---|---|
  | spi1 | `spi1@0x4008a000`（`linkedsemi,ls-spi` → `spi_ls.c`），IRQ `0x8a` | 合并集早期把 `spi_test` 编进 cpu2，而 cpu1 的 `spid` 套件用 `DT_ALIAS(spidmaster)=&spi1` 驱动同一物理 SPI1 | cpu2 `mcause 5` / `mtval 4` / `mepc 0x1002173e` / `Current thread: idle`（PC 归因 `spi_ls.c:260 spi_ls_complete`，取自当轮会话；该 ELF 已被后续重建覆盖） |
  | spi3 | `spi3@0x4006e000`（`snps,designware-spi` → `spi_dw.c`），IRQ `0x43` | cpu1 的 `spi_test/app.overlay` 为**未参与编译**的 `spi_loopback.c` 使能 `&spi3`，该 overlay 被合并集引入；cpu2 的 `spif` 在 spi3 上跑 master | cpu1 `mcause 5` / `mtval 4` / `mepc 0x08034ade` / `a1=0x4006e000` / `Current thread: idle`（addr2line 于**修复前** ELF：`spi_dw.c:295 completed()` → `spi_context.h:86 spi_context_is_slave()`） |

- **机制**：物理外设只有一个块，但**中断线会投到非 owner 核**；只要该核 DT 节点 `okay` 且驱动
  编进镜像，`DEVICE_DT_INST_DEFINE` 就把 ISR 挂上了。该核**没有在途事务** ⇒
  `spi_context.config == NULL` ⇒ 完成路径读 `ctx->config->operation` ⇒ 访问地址 `0x4`（= `mtval`）。
  与本项同族但形貌不同的另一种是"静默卡住不完成"（`debug-knowledge` mcu 域
  `cross-core-shared-peripheral-single-owner.md` 第一种形貌，实例 #135 的 DMA 版）；
  **本条是立即 fault、且落在 idle 上下文**，最容易被误判成"内核坏了"。
- **判据**：① `Current thread` 是 idle、PC 在**该外设驱动的 ISR/完成路径**、`mtval` 是 `0x4` 一类小偏移；
  ② 崩溃核**生成**的 `zephyr.dts` 里该节点 `okay`（审合并后的 dts，不是自己的 overlay）；
  ③ **隔离复现（决定性）**：只让 owner 核跑用该外设的套件 —— `itest peer spif` ⇒ cpu1 **~1.4 s 内**
  同一签名崩溃；两轮 `itest peer safe`（内部跑到 spif）同样崩；对照组 `itest peer i2cf`
  （只碰 i2cf）⇒ cpu1 **存活**、正常返回（`rc=0 status=1` 是该组自身 15/19 的断言结果）。
  归档共 **spif 触发 3 次 / i2cf 对照不触发 1 次**。
- **处置（spi3：修复文本已落，未重建、未上板复验）**：在**最后加载**的 overlay
  `integrated/sets/itest_all/cpu1/pfr_status_final.overlay` 里 `&spi3 { status = "disabled"; };`
  （cpu1 的 `spi4` 本就 `disabled`；`tpm_spis1/2` 是独立节点 `linkedsemi,spid`，不受影响）。
  该块由**并发会话**于 **14:09:05** 写入，而本条**全部证据对应写入前**的镜像
  （cpu1 `5c309191…`，生成 dts 里 cpu1 `spi3` 仍 `okay`）⇒ 修复**未构建、未上板复验**，
  不得按"已修"引用。
- **spi1：改动已施加，4 轮不复现**：`spi_test` 已从 cpu2 移到 cpu1
  （`integrated/sets/itest_all/cpu1/CMakeLists.txt:87-97`，只编 `spi_test.c`，不编 `spi_loopback.c`；
  cpu2 不再编该套件），生成 dts 中 cpu2 `spi1` = `disabled`。同一镜像实测 `itest run spi`
  （**36/36**）、`itest run spid`（**30/30**）、`itest run all` 全程两核存活；`i3c_controller` 单轮
  **34/35**（`FAIL idx=44 write_stop_read_32`，16 B 边界族单轮轮换，见 `qsh-test-run` §5；同镜像
  `...-i3c-recheck/` 三次为 34/35 → 35/35 → 35/35，与该族"逐轮轮换"一致）。
  **未做单变量隔离**（两核 bin 都变了），归因为该移动；同轮 `spid::master_send_tpm_frame`
  由上轮的 `ret=-116`（`spi_ls: Timeout waiting for transfer complete`）转 PASS ⇒ 上轮那次超时
  更像 spi1 双 owner 的副产物，**不是**缺跳线（同样只有前后对比、无隔离实验）。
- **纪律**：核"某节点本核没用"时，**中断也算消费者** —— 节点 `okay` + 驱动编进来，ISR 就挂上了；
  合并集必须审 `/build/<core>/zephyr/zephyr.dts`，且"打开后要关掉"只能由**最后加载**的 overlay 做。
- 证据 `integrated/runs/2026-10-28-set1-full/`（spi1 形貌，cpu2 `mepc 0x1002173e`）、
  `...-attempt1-cpu2crash/`、`2026-10-28-set1-spi1-owner/`（`itest peer safe` 后 cpu1 崩、
  cpu2 跑完 spif 17/18）、`...-repro/`、`...-peerprobe-spif/`（完整 fault 帧）、
  `...-peerprobe/`（i2cf 对照）。落点 `qsh-debug` §7 · `debug-knowledge` mcu 域
  `cross-core-shared-peripheral-single-owner.md`（第二种形貌）。

---

**154. 整合镜像里 `perf_flash` 的 qspi1（delegated）用例必然挂死：客户端等 `op_return` 到 200 s，服务端不回；6 条用例拖垮 `run all`**（2026-10-29 实测）
- **形貌**：cpu2 跑 `itest run perf_flash`，`START - flash1_erase` 后 120 s 打
  `[itest] TIMEOUT perf_flash::flash1_erase ... aborting test thread`，随后
  `PASS - flash1_erase in 5.574 seconds` —— **5.574 s 是假时长**：ztest 的 32 位 cycle
  差值在 ~150 MHz 下每 28.6 s 回绕，120 s 回绕 4 次后正好剩 ~5.6 s。真实耗时 = 看门狗 120 s。
  6 条用例 × 120 s > peer 批量预算 300 s ⇒ `cpu2 done rc=-116`，cpu1 的 `i3c` 因对端不在线
  连带 34/35 FAIL，`run all` 判 INCOMPLETE；之后 mbox 卡死（`rc=-28`/`fifo full`），必须重烧。
- **机制**：cpu2 侧 `soc_flash_ls_client.c` 的 erase/write/read 在
  `k_sem_take(op_return_sem, K_MSEC(CONFIG_FLASH_DELEGATION_SYNC_TIMEOUT))`
  （配置 = **200000 ms**）等 cpu1 服务端的返回帧；实测服务端从未返回，故每条都在 120 s
  看门狗处被 abort，而不是 5.5 s。
- **处置（当前）**：整合 cpu2 用 `PERF_FLASH_SKIP_DELEGATED=1`
  （`integrated/sets/itest_all/cpu2/CMakeLists.txt`）只编 flash2 本地用例，`perf_flash` 因此
  可进 `run all`；delegated 的 qspi1 吞吐用例仍由 standalone `perf_test`（cpu1 本地访问）覆盖。
- **未修 / 待办**：根因在 delegation 服务端不应答，需在 `soc_flash_ls.c` 服务端与
  `soc_flash_ls_client.c` 客户端加标记定位（HOLD/`hold_ack` 握手、`client_xip_active`、
  mbox 通道 0 是否真在 cpu1 上注册并启用了 worker）。修好前，delegated 用例不得进整合批量。
- **补充判据**：干净重烧后**单跑** `itest run perf_flash` 同样在 300 s 超时（与是否 `run all` 无关、
  可复现）；同一批里 `emmc_app_cpu_guard 2/2`、`emmc_block_data 7/7`、`zz_emmc_block_edge 3/3`、
  `qspi_flash_* 34/34` **全 PASS 且秒级** ⇒ 不能 batch 的只有 `perf_flash`。被 abort 的确是 ztest
  线程本体（其余线程照常、`lost=0`、rlog 重试上限仅 400 ms）⇒ 不是 mbox 背压。
- **⚠ 归因边界**：另一轮观测把"停在最后一条断言之后"归到 `flash_area_close()` /
  `perf_bytes()` 之间 —— 该判断来自 **5.574 s 假时长**，而假时长已被上面的 cycle 回绕解释
  （真实 120 s），所以它**不能用来定位行号**。可用的正证据只有两条：① 120 s 看门狗 abort 说明
  卡在测试体内；② `PERF` 行一次都没打印，说明没走到 `perf_bytes()`。结合客户端
  `op_return` 200 s 超时，当前最受支持的归因是 **delegated erase/read 在等返回**；但"等在哪一行"
  仍需加 printk 分界点或用 GDB 取栈确认，落地修法前不要把两条观测当成同一结论。
- 证据 `integrated/runs/2026-10-29-final3/`（`perf1_164809_c2.ts.log`、
  `run_all_cpu1.rawlog`）。

**155. i3c target 多 burst 读途中 `ERRWARN` 触发的 `FLUSHTB` 会抹掉续填字节 —— 读失败的强相关因子**（G-I3C-ERRWARN-FLUSH，2026-10-29 30 轮实测；**真缺陷，非测试问题**；具体错误位未定）
- **机制**：`zephyr/drivers/i3c/i3c_linkedsemi.c` target ISR 的 `if (STOP || ERRWARN)` 分支对
  **两种来源都**执行 `SDATACTRL |= FLUSHTB` + `SINTCLR = TXSEND`。而多 burst 读时 TX FIFO 中途读空
  属正常（`TXSEND` 机制就是为续填而设），硬件在续填窗口可能置 `ERRWARN`（URUN/TERM）⇒ 读进行中
  把刚续填的字节刷掉、并掐断后续续填 ⇒ controller 读到 `0xff` / 长度不足。
- **实测（30 轮对照）**：两计数器在 `TGT_PARSE_END_RESULT` 打印后清零，故每行 = 该笔测试窗口。
  `flush_errwarn` 与失败**完全重合**：7 次失败全部 `=1`（`write_stop_read_32` 5/30、`big_256` 2/30），
  其余 53 笔全部 `=0`；`flush_stop` **恒 6**（通过/失败无差别 ⇒ STOP 路径排除）；`bytes` 在 32 B 读
  失败/通过同为 16（无判别力），`big_256` 失败轮 16 vs 通过轮 240；0 超时、无 0/35 退化。
- **判据**：i3c 读失败先看 `flush_errwarn` 是否 >0；`flush_stop` 不参与归因。
- **边界（未闭合）**：计数器只分「STOP vs ERRWARN」来源，未区分 `SERRWARN` 具体位（URUN/TERM/ORUN），
  且 target 侧 `SERRWARN raw` 的工作队列打印**未出现** ⇒ "具体错误位 + 是否确在读中而非读端 STOP"
  仍需补测点（记 `SERRWARN` 值 / 事务序列号）。
- **修法方向（未改代码）**：`ERRWARN` 来源不应执行 `FLUSHTB` / 清 `TXSEND`；至少把两种来源分支拆开，
  只在 STOP 路径刷 FIFO。
- 落点 `qsh-test-run` `ref-run-traps.md`（G-I3C-ERRWARN-FLUSH）· 证据
  `integrated/runs/2026-10-29-i3c-errwarn-flush/`（`analysis.json`、`provenance.txt`、
  `r{03,04,10,14,20,21,24}_cpu2.log`）。

- **⚠️ 2026-11-03 更正：本条的「URUN/FLUSHTB 抹续填」根因模型已被实测推翻，上面的「修法方向」无效。**
  - **v4 判别实验**：在 target ISR 里给每个 ERRWARN 入口做寄存器快照（ISR 内只存不打印），
    138 个事件实测：**`STREQRD` 恒为 0**（含失败读）；失败事件 = `SERRWARN=0x100 (SPAR)`、
    `state=RD`、`STOP=0`、`STNOTSTOP=1`、`TXCOUNT=16`；通过的读事件为 `TERM(0x8)` / `URUNNACK(0x4)`。
    ⇒ 原「URUN」假设与「按 STREQRD 判读中」的判据都不成立。
  - **跳过 flush 仍失败**：v4 在**失败事件本身**命中「不 flush / 不 teardown」分支
    （4 个 `rd=1/fl=0` 事件，全部对应失败读），读仍从第 17 字节起 0xff ⇒ **FLUSHTB 不是根因**。
  - **强行续填有害**：v5 用 `state==RD` 旁路 `STREQRD` 强制续填 ⇒ `multi_msg_4` 数据错位、
    随后 target 挂死（r04 起 0/35）。已回退，不采用。
  - **物理层单变量**：integrated controller `i3c5` 引脚 `drive-strength` 1→2、双核重建，
    同介质 20 轮仍有 `write_stop_read_32` + `big_256` 各 1 次同族失败（2/20）⇒ 驱动强度不足不是充分解释
    （该轮另有 cpu1 重建件/命令集变化两处混杂，未做受控 A/B）。
  - **失败形貌**：与 target ISR 的 FLUSHTB/续填判据无关；固定为「prefill 16 B 送完后，
    第 17 字节起 0xff / 短读」，对应 12.5 MHz SDR 读在 16 B FIFO 边界处的 **SPAR（SDR 数据奇偶错）**，
    硬件随之中止该笔读。6.25 MHz 用例稳定通过。
  - **✅ 最终定位（2026-11-03 晚）**：根因是 **commit `683abf494e2` 的「25 MHz 版」时钟改动**，
    不是驱动读/续填逻辑。该 commit 同时做了：
    ① `lsqsh.dtsi`：`I3C_CLOCK` 50 → 25；
    ② `soc.c`：`SYSC_APP_AWO_CLK_SEL_I3C` 0x2（dpll 50 MHz）→ 0x1（hsi 25 MHz）；
    ③ `i3c_linkedsemi.c`：`TIMINGR1.SDA_HD` 由无条件 1 改为条件式（25 MHz 下算出 0）。
    **恢复 50 MHz 完整版（三处一起改回）后，同介质 30 轮 36/36 全 PASS，全局零 `FAIL -`**
    （基线为 7/30）。只改 DTS 属性不改 soc.c 无效；`SDA_HD=0` 是读方向 T-bit 采样余量不足的直接相关项。
  - **附带观察（不需要保留）**：在 25 MHz 版上把 `CFGR.TXTHRES` 1→0 可把失败率从 ~19% 压到 ~3%
    （1/30），属部分缓解，说明该失败对 FIFO 触发时序敏感；50 MHz 版不需要此改动。
  - 证据：实验报告目录（`integrated_rounds/`、`integrated_ewprobe/`、`integrated_v4/`、
    `integrated_v5/`、`integrated_ds2/`、`integrated_txthres0/`、`integrated_txthres1_ab/`、
    `integrated_clk50_full/`）已随 2026-11-04 的报告清理删除，原始日志不再保留；结论以本条正文为准。
  - **✅ 2026-11-04 终局（用户裁定，已固化 50 MHz）**
    - **最终配置**：`lsqsh.dtsi` `I3C_CLOCK = DT_FREQ_M(50)`、`soc.c`
      `SYSC_APP_AWO_CLK_SEL_I3C = 0x2`（DPLL 50 MHz，驱动内部计数时钟 = 2× = 100 MHz）、
      驱动 `SDA_HD` 条件式（`config->clock_frequency >= 100000000` 即 DT ≥ 50 MHz 时置 1，否则 0）。
      25 MHz HSI 版（commit `683abf494e2`）**废弃**，不再使用。
    - **SDA_HD 规则（用户给定，不再排查）**：该字段单位是 **0.5 个内部计数时钟**；
      ≥50 MHz 必须置 1，<50 MHz 必须置 0。25 MHz 下置 1 会直接破坏波形（DAA 全挂）。
    - **25 MHz 版协议违例（示波器）**：SCLL/SCLH 会从 40 ns 突跳到 20 ns，属协议违例 ⇒ 该时钟源不可用。
    - **失败机制更正**：**不是 target read timeout**。控制器 RX FIFO 满且软件不取时，是**控制器自己拉低 SCL**
      （控制器侧 stall，从机不驱动 SCL）；用户示波器实测 50 MHz 下该 stall 上限约 **101 µs**，之后控制器
      自行终止该笔读。GDB 冻结态佐证：RX ISR 冻结约 50 s 后读 I3C5@0x40094000 得
      `SDATACTRL=0x80000030`（RXCOUNT=0、RXEMPTY=1）、`SERRWARN=0` ⇒ 不是永久保持、也没有 target 侧 SPAR。
      印证此前结论：控制器侧注入（关 RX 中断/ms 级延时/引脚级拉低）造不出 target read timeout。
    - **25 MHz 失败根因归到边界时序**：失败形貌固定在 16 字节 FIFO 边界（第 17 字节起 0xff/短读），
      示波器上伴随约 70 µs 的 SCL 低停（正常 25/58 µs）；此前 <5 µs 的 ISR 注入即可扰动失败率 ⇒
      该边界余量在 25 MHz 下不足。50 MHz 下余量足够，读不再出现该失败。
    - **实测基线**：50 MHz 完整版 30 轮 36/36（2026-11-03）；2026-11-04 恢复 50 MHz 后
      fresh boot sanity 1 轮 36/36，同日完成 RX-full 场景对照（相关报告目录已清理）。
    - **已撤除的临时探针**：驱动内 `probe_hold_en/at/hits` + RX ISR `while(1)`、`probe_stall/arm/at/hits`、
      `probe_rxoff`、target ISR 的 PA05 SPAR/开机脉冲、controller 测试的对应 shell 命令 —— 全部已从源码移除；
      最终 binary 中 `grep -a probe_hold` 应为空。

---

## crypto 驱动契约（2026-10-29 登记）

**157. 同一颗驱动两套错误码约定：session 级参数 `-ENOTSUP`、pkt 级参数 `-EINVAL` —— 负路径用例按 `-EINVAL` 硬写必整片 FAIL**（2026-10-29 实测；**同日已修复 + 复测**，见本条末段）
- **现状（linkedsemi crypto）**：`*_begin_session()` 的 **session 级**参数（algo / keylen / flags / mode）一律
  `return -ENOTSUP`，且每条都带 `LOG_ERR("Unsupported …")` —— `crypto_linkedsemi_sm4.c` 5 处、
  `crypto_linkedsemi_sha256.c` / `_sha512.c` 各 2 处、`crypto_linkedsemi_aes256.c` 6 处（2026-10-29 复核计数一致）；
  而 **pkt 级**参数（CCM nonce/tag/AD/NULL buf）返回 `-EINVAL`（`sm4_ccm_params` 7 个分支实测全 `-22`，该组 PASS）。
  ⇒ **判"参数非法"的调用方不能统一按一个码判**。
- **后果**：`crypto_api_test` 的 `crypto_err_test.c` 按**生态惯例**（多数厂商 `-EINVAL`）断言 ⇒
  `sm4_bad_{algo,keylen,flags,mode}` + `hash_bad_algo_sha{256,512}` + `hash_bad_flags` 共 7 项 FAIL，
  实测返回 `-134`（`-ENOTSUP`）。该文件头注释已记录这条分歧与处置入口，但期望值仍是 `-EINVAL` ⇒ 判 FAIL。
- **可复用纪律**：负路径用例的**期望错误码逐个从被测驱动实码取** ——
  `grep -n "return -E" <drv>.c` 后按 **API 层级**分组（session 建立 vs 单包属性），
  **不得按"生态惯例 / 多数厂商 / 别的工程写法"套**。同一驱动不同层级可以不同（本条即实例）。
- **归因与裁量在驱动 / 维护方**（统一改 `-EINVAL`，或维持 `-ENOTSUP` 并把 7 条期望改回）：
  `OPEN_ITEMS` **O-55**（待拍板，含 7 条用例名、其他厂商分布与全树计数）—— **本条不重复那里的厂商调研**。
- 落点 `qsh-test-gen` §1.6（期望值来源等级，新增错误码分级一条）。
- **✅ 2026-10-29 已修复 + 复测**（用户裁定"哪个标准合适就按哪个"，定为**保留驱动语义、改测试期望**）：
  `projects/crypto_api_test/cpu1_crypto_api_test/src/crypto_err_test.c` 的 7 项 session 级负路径
  （`sm4_bad_{algo,keylen,flags,mode}` / `hash_bad_algo_sha{256,512}` / `hash_bad_flags`）改为**精确断言
  `-ENOTSUP`**；CCM 的 7 项 pkt 级 `-EINVAL` **未动**。理由已写进该文件头：session 级参数的枚举值本身合法、
  只是不支持，`-ENOTSUP` 语义更贴切；**刻意与本树多数惯例（EINVAL 184 : ENOTSUP 23）不一致**，并写明回退条件
  「若驱动将来统一成 `-EINVAL`，本组期望值需同步改回」。
  **复测**：`crypto_api_test_case_default/`（原归档未入库） **28/28 PASS**，7 项实测 `ret=-134`，
  且每条都命中驱动自己的 `LOG_ERR("Unsupported …")` 分支（非空跑、非初值造成的假 PASS）。
  本条在**测试侧已闭环**（裁定已落地，不再有 7 项 FAIL）；`OPEN_ITEMS` **O-55** 的台账状态仍由用户关闭
  （决策台账不代关），其厂商调研仅在"驱动统一错误码"时重新触发。

**158. `crypto_query_hwcaps()` 对 hash-only 驱动必然 `__ASSERT`：`CONFIG_ASSERT=y` 下直接 Kernel panic，而同一轮仍打 `PASS`**（2026-10-29 实测；**同日已修复 + 复测**，见本条末段）
- **机制**：`zephyr/include/zephyr/crypto/crypto.h:120`
  `__ASSERT((tmp & (CAP_OPAQUE_KEY_HNDL | CAP_RAW_KEY)) != 0, "Driver should support at least one key type: RAW/Opaque");`
  而 hash-only 驱动的 caps = `CAP_SEPARATE_IO_BUFS | CAP_SYNC_OPS`（`crypto_linkedsemi_sha256.h:17` /
  `_sha512.h:17`；**上游 `crypto_npcx_sha.c:18` 同款**）⇒ 无 key 位，断言必触发。
- **形貌**：`ZEPHYR FATAL ERROR 4`（`__ASSERT` → `k_panic`）/ `mcause 11`（M-mode ecall），
  **同一轮串口仍出现 `TESTSUITE … succeeded` / `PASS`** ⇒ 只看 PASS 行会漏判。
  "panic 后为何仍有 PASS" 未单独坐实（与 ztest 线程未置 result 时按 `TC_PASS` 收尾的假 PASS 家族同形）。
- **判据**：调用 `crypto_query_hwcaps()` 的用例（hash 套件）**不看 PASS 行**，扫
  `ZEPHYR FATAL ERROR 4` + `mcause 11` 命中即判 FAIL（口径同"窗口内 panic 的项不算 PASS"，
  `qsh-test-compare` §2；该形态 `mtval` 无判别意义，与 #152 的 `mtval==0x4002200c` 例外无关）。
- **处置方向**：调用侧跳过该查询（直接读驱动 caps 宏），或由维护方在驱动侧补 key 位语义；
  **不要改 `crypto.h`**（上游公共头，改了会与上游分叉）。
- 落点 `qsh-test-compare` §2（assert 型 panic 的假 PASS 形貌）。
- **✅ 2026-10-29 已修复 + 复测**：`zephyr/drivers/crypto/crypto_linkedsemi_sha256.h` 与
  `crypto_linkedsemi_sha512.h` 的 caps 均补 `CAP_RAW_KEY`（附英文注释：hash 会话不取 key，但
  `crypto_query_hwcaps()` 的 wrapper 断言必须声明至少一种 key 类型）；**测试侧加固** ——
  `hash_caps_sha256/sha512` 新增 `raw_key` **显式断言**，防止将来有人把该位删回去（回归护栏，
  防"修好后又被下一轮重构抹掉"）。
  **复测判据**：整份日志 `ASSERTION FAIL` **0** 条、`ZEPHYR FATAL` **0** 条；
  `hash_caps_sha256/sha512` 均 `caps=0x32, raw_key=1, sync=1, sep_io=1`（不再 panic）。证据
  `crypto_api_test_case_default/`（原归档未入库）。
  **影响面**：`CAP_RAW_KEY` 是**加法位**，`hash_begin_session` 不检查 key 位，树内无其它消费者对这两颗
  hash 的 caps 做断言。⚠️ **`mbedtls_test` 本轮未重跑** —— 该消费者的回归未覆盖，下次跑 mbedtls 时按本条
  判据（扫 `ZEPHYR FATAL ERROR 4` + `mcause 11`、不看 PASS 行）复核，不要据本轮结果宣称其无影响。
- **⚠️ 2026-11-05 复发：该修复在 11-04 的 git 分支操作中再次丢失**（与 `uncommitted-fixes-lost-on-branch-ops`
  同一机制）。`zephyr` reflog：11-04 20:02 切到 `i3c_clock_source`、21:25 `reset HEAD~` ⇒ 工作区未提交的
  `CAP_RAW_KEY` 改动被丢弃 ⇒ 11-04 21:59 / 11-05 04:49 两次全量回归重编后 `hash_caps_sha256/sha512`
  均 `ASSERTION FAIL @ crypto.h:120` → `ZEPHYR FATAL ERROR 4`（报告判 FAIL，非断言失败）。
  **2026-11-05 16:40 在分支 `crypto_hash` 重新贴上该改动**（仍未提交），16:43 复测
  `crypto_api_test_case_default` **44/44 PASS**、`caps=0x32`、日志 `ASSERTION FAIL` 0 / `ZEPHYR FATAL` 0；
  结果已覆盖 `reports/2026-11-05-1/crypto_api_test_case_default/`，summary 由 68/69 转 **69/69 PASS**。
  **未根治**：改动仍只存在于工作区，任何 `checkout`/`reset`/分支切换都可能第三次丢失 —— 要么提交，
  要么在 `810_driver_test` 侧加一条"驱动 caps 缺失"的回归护栏（当前 `raw_key` 显式断言已能在重跑时抓到）。

---

## 用例结构 / 负路径写法（2026-10-29 登记）

**159. 负路径 helper 把"篡改"写在正对照之前：负路径永远测不到，只以"正对照失败"收场**（2026-10-29 实测；**同日已修复 + 上板复测**，见本条末段）
- **形貌**：`projects/crypto_api_test/cpu1_crypto_api_test/src/sm4_ext_test.c::ext_auth_fail(mode, tamper_tag, tamper_aad)`
  一个 helper 兼做两件事 —— 「正对照（原始 tag 解密必须成功）」与「负路径（篡改后必须失败）」。
  修复前：`ext_tag2[0] ^= 0x01` 在正对照解密**之前**执行、正对照用的正是被篡改的 `ext_tag2`；
  而真正的负路径调用 `ret_bad = ext_aead_op(…, ext_tag, …)` 传的仍是**原始 tag** ⇒
  `sm4_gcm_tag_tamper` / `sm4_ccm_tag_tamper` **恒停在** `:262 (ret_ok not equal to 0)`；
  即使前一条放行，`zassert_not_equal(ret_bad, 0)` 也会因 `ret_bad == 0` 再挂一次。
- **判别捷径**：同 helper 的 `tamper_aad` 分支把篡改放在正对照**之后** ⇒ 两项 PASS
  （`bad_ret` ccm=-1 / gcm=-14）。**同一 helper 两个分支一正一反 ⇒ 写法问题，不是驱动**。
- **判据**：负路径项的报错点落在"正对照"断言（`… positive control failed` /
  `zassert_equal(ret_ok, 0, …)`）而不是"必须失败"断言 ⇒ 先看篡改语句在正对照之前还是之后，
  再看负调用实参是否吃到篡改值。
- **修法（已落地）**：顺序 = 正对照 → 篡改（`memcpy` 出副本后 `^=`）→ 负调用取
  `tamper_tag ? ext_tag2 : ext_tag`；正对照失败给独立判词。
- 落点 `qsh-test-gen` §1.6 第 36 条 · 检查项 `qsh-test-validate` §1.10ae · 判读 `qsh-test-compare` §2。
- **✅ 2026-10-29 已修复 + 复测**：现源码 `sm4_ext_test.c:258` 正对照在 `:262-267` 篡改之前、
  `:271` 传 `tamper_tag ? ext_tag2 : ext_tag`；`crypto_api_test_case_default/`（原归档未入库）
  两项均 PASS（`mode=gcm/ccm, tamper=tag, control_ret=0, bad_ret=-14/-1`）。本条保留为**回归护栏**：
  把篡改挪回正对照之前，两项会重新以"正对照失败"收场（不会变成假 PASS，但会掩盖负路径覆盖为 0）。

## OTBN 代理错误码域（2026-10-30 登记）

**160. OTBN 代理层"统一错误码域"改造漏改 `err = -Exxx; goto out` 分支 ⇒ 双核都收到 errno，用例断言 `LS_OTBN_ERR_*` 全 FAIL**（2026-10-30 实测；**同日已修复 + 双核复测**，保留为**易复发检查项**）
- **形貌**：`otbn_delegation_test case_slot` 4 项 FAIL（两核均 `PROJECT EXECUTION FAILED`），
  断言 `(err not equal to LS_OTBN_ERR_NOENT / CURVE / MSGSIZE)`；实际值 `-2`(`-ENOENT`)、`-77`(`-EBADMSG`)、
  `-122`(`-EMSGSIZE`) 全在 errno 域（`> -0x10000`）而非自定义域。其中 s09 的请求串无 `%d`，实际值未打印
  （按源码分支推得），判读方法见 `debug-knowledge` common 域 `negative-return-code-domain.md`。
- **根因**：代理 handler 里 `return LS_OTBN_ERR_*` 的分支已统一，但**走统一出口的分支仍用
  `err = -Exxx; goto out`** —— 每个 handler 4 处、两个 handler 共 8 处漏改。传播链：
  `server_handle()` 把 handler 返回值交给 `server_reply()`，后者**原样**写入 `reply.status`；
  客户端读回后直接 `return rpy->status` ⇒ 经 mbox 的 CTRL 与直调的 TGT **都**拿到 errno。
- **判据 / 检查项（易复发）**：统一错误码域改动的完成判据不是"显式 `return` 都改了"，而是：
  ① 扫全文件所有错误来源（`return -E…` 与 `err = -E…` 两类，含 `err |=` / 宏展开）；
  ② 沿请求-响应链核两端（服务端上行前、客户端返回前）的转换点；
  ③ 转换函数须**幂等**（自定义码原样通过），否则重复转换会把库码再映射错。
  检查项落在 `qsh-driver-review` §1.6。
- **✅ 2026-10-30 19:23 已修复**：`zephyr/soc/linkedsemi/lsqsh/otbn/mbedtls/mbedtls_otbn_ecdsa_slot_mbox.c`
  8 处转换（`ENOENT→NOENT`、`EPROTO→PROTO`、`EBADMSG→CURVE`、`EMSGSIZE→MSGSIZE`）；
  `ls_otbn_err_from_errno()` 幂等（自定义码原样返回）。修复前证据 当轮实测
  （case_slot 4/17）；修复后双核复跑 当轮实测：OVERALL PASS、0 FAIL
  （CTRL 14 PASS/3 SKIP、TGT 9 PASS/8 SKIP；按双核同名折叠 6 PASS/11 SKIP —— SKIP 是各角色
  不跑自己那一侧的设计项，不是缺证据）。双核须同批重建同烧（与 #122 同一跨核耦合）。
- **落点**：`qsh-driver-review` §1.6 · `qsh-test-compare` §2 · `debug-knowledge` common 域
  `negative-return-code-domain.md`。

## 双核 XIP 启动 / 运行（2026-11-05 登记）

**162. 两核都 XIP 时不能拿 cpu2 的 `*_bram_xip_*.bin` 当从核镜像 —— 装载 stub 的 `exe_addr` 落在 cpu1 的 XIP SRAM 窗口内，会把 cpu1 自己的 RAM 覆盖掉**（G-I3C-DUALXIP-BRAM-STUB-SRAM-CLASH，2026-11-05 实测）
- **形貌**：cpu2 用带 image header 的产物（`zephyr_flash_bram_xip_*.bin`，stub `exe_addr = 0x10124000`）
  时，**TGT 只打出 55 行 bootrom 输出、`RAW CTRL (0 lines)`**（控制器一行都没有），cpu1 的 PC 停在
  `_Fault(0x080183ce)`。
- **根因**：cpu1 的 `boot_cpu2()` 把 stub **拷到 `exe_addr`**；`0x10124000` 落在 cpu1 XIP 的 SRAM 区
  （`0x10100000–0x10140000`）**之内** ⇒ 拷进去的瞬间覆盖 cpu1 自己的代码/数据 ⇒ 控制器崩、
  从核根本没有被引导起来。所以"TGT 只有 bootrom"和"CTRL 全静默"是**同一个原因的两面**，不是两个故障。
- **判据（双向）**：① `RAW CTRL (0 lines)` + TGT 只有 bootrom 前缀 + cpu1 `$pc` 落在 `_Fault`
  ⇒ 命中；② 读 cpu2 产物的 image header（stub `exe_addr`）与 cpu1 XIP 的 SRAM 地址区间做**区间相交**检查：
  相交即命中（正例 `0x10124000 ∈ [0x10100000, 0x10140000]`）。**反例（防误报）**：SRAM 变体
  （`lsqsh_evb@2os/lsqsh/cpu2`，入口 `0x10000000`）同一套引导流程正常 —— 该地址在 cpu1 XIP 窗口之外。
- **修法（不改源码）**：cpu2 改用**裸 `zephyr.bin`** 烧到 `0x08100000` **就地 XIP**（不走 image header
  装载），cpu1 侧关 `CONFIG_CPU2_IMAGE_HEADER` 并把 `CPU2_BOOT_ADDR` 设成 `0x8100000`。
  改后 cpu1 打 `boot_cpu2: address: 0x8100000`、cpu2 正常出 token。
- **通法**：任何"从核镜像 + 装载头（`exe_addr`）"的组合，先核**该地址是否与本核的运行区间相交**；
  相交就不是配置错，而是**自伤**（loader 写自己）。烧录侧入口见 `qsh-test-run`
  `ref-xip-flash.md` §双 XIP。

**163. `lsqsh_evb@2os_xip/lsqsh/cpu2` 变体不定义 `sram_ro` label ⇒ 工程 `cpu2_mem_layout.overlay` 的 `&sram_ro` 在 DTC 阶段报错**（G-CPU2-XIP-BOARD-NO-SRAM_RO，2026-11-05 实测）
- **现象**：构建在 **DT 生成阶段**失败，报 `undefined node label 'sram_ro'`，**指向
  `common/cpu2_mem_layout.overlay:16`** —— 不是 overlay 文件缺失，也不是语法错。
- **根因**：该 overlay 由工程 `CMakeLists.txt` 注入 `EXTRA_DTC_OVERLAY_FILE`，里面引用 `&sram_ro`；
  `2os_xip` 的 **cpu2** 变体没有定义这个 label（与 `qsh-test-run` §2 里 cpu1 RAM 变体缺 label 是**同族、方向相反**的
  两个组合：那边是 RAM cpu1，这边是 XIP cpu2）。
- **判据（双向）**：① 报错文案是 `undefined node label '<label>'` 且**指向 overlay 行号**
  ⇒ 板级/变体缺 label；对照另一形态：`No such file or directory`（模块未注册，见 #156）与
  `failed to preprocess devicetree files` 是**不同**故障，别混判。② 同一条 overlay 换成
  `lsqsh_evb@2os/lsqsh/cpu2`（RAM 变体）能构建通过 ⇒ 排除 overlay 自身语法问题，锁定变体。
- **【实测】双向核验（板级源码直读）**：`lsqsh_evb_cpu2_2os.overlay:19` **有**
  `sram_ro: memory@10000000 { … }`；`lsqsh_evb_cpu2_2os_xip.overlay` 全文**无** `sram_ro` 也**无**
  `memory@` ⇒ 同一 overlay 在 RAM 变体过、在 XIP 变体挂，判据两侧都成立。
- **临时处置（不改工程/板级源码）**：在该 case 的 `controller.overlay`（`DTC_OVERLAY_FILE`，
  **先于** `EXTRA_DTC_OVERLAY_FILE` 处理）里加占位节点 `/ { sram_ro: sram-ro@10000000 { }; };`
  （地址与 RAM 变体的 `memory@10000000` 一致），让后续 overlay 的 `&sram_ro` 有处可指。
- **落点**：`qsh-test-run` §2（构建期 DTC 归因）。

**164. 双 XIP（cpu1+cpu2 都 flash 就地执行）在 2–4 MHz 高概率在 `big_256` 中途挂死 —— 形貌是 CTRL 日志固定停在 34 行**（G-B3-DOUBLEXIP-BIG256-HANG，2026-11-05 实测；**根因未定位**）
- **现象**：CTRL 串口**固定停在 34 行**（最后一条是 `big_256` 的 `IBI ok`，其后无 `PASS -` /
  无 `TESTSUITE … succeeded` / 无 `SUMMARY:` / 无 `PROJECT EXECUTION`）。频率相关性：3M **3/3**、
  4M 2/3、2M 2/3 挂；同镜像 500k–100k 不挂（通过 31–32/35）。
- **判据（双向）**：① 原始行数**明显少于同 case 的其它轮次**且末行停在**项内**
  （`RAW CTRL (34 lines)`，不是结尾套件行）；② 三种收尾标记（`TESTSUITE … succeeded` /
  `SUMMARY:` / `PROJECT EXECUTION`）**全无**；③ 同镜像换频点/换轮次能出齐 ⇒ 非"结构上无标记"。
  三条同时成立 ⇒ 判**中途挂死**。**反例一（防误报）**：窗口到点但全项都已拿到确定结果
  （`TRUNCATED_AFTER_ALL_ITEMS`）是 PASS，不是挂死；**反例二**：`test_main` 不返回的核
  （如 perf 的 cpu2）**设计上永无** `PROJECT EXECUTION`，缺标记不得当挂死。
- **判读纪律**：少行 **≠** 少失败 —— 挂死轮的"失败项少"是**证据没采完**，不能写成"该频点较稳定"；
  同理不得把 34 行的截断日志当"失败集合变小"去做频率对比。见 `qsh-test-compare` §2。
- **状态**：**根因未定位**（不是频率"不稳"：同形貌在 3 个频点可重复）。已排除的解释不要重复花时间：
  两地镜像都能正常启动（raw 方式）、低频同镜像不挂。定位方向：挂死时读 cpu1/cpu2 的 `$pc`
  与 `big_256` 等待点（**与 #153 形貌 B 的 IBI 长度失步不是同一现象，勿并案**）。
- **落点**：`qsh-test-compare` §2（挂死形貌判据）· 烧录/启动侧 `qsh-test-run` `ref-xip-flash.md`。

**165. `i3c_dualcore_test` 的 `multi_msg_4`（4 段 repeated-START）偶发 ANACK —— 多次 restart 暂不在覆盖范围，测试已屏蔽**（2026-11-05 定位；`I3C_TEST_EN_MULTI_MSG_4=0`）
- **形貌**：控制器 `ret=-EIO`、`n=[1,8,1,0]`（前 3 段 W1→R8→W1 完成，第 4 段第二次读的**地址相位**被 NACK）；清标志前的 ISR 快照 `SER=0x100 (ANACK)`，DNACK/PERR/COVR/DOVR 全 0。
- **target 侧**：两段写都收到（写匹配计数 3 = 启动帧 + 2 段写），TX FIFO 在写匹配前后均为满（16/16），target 自身套件判 PASS
  ⇒ **不是数据 NACK、不是 FIFO 空**，是目标来不及应答读地址相位。
- **机制**：多段帧里第 3 段只有 1 字节写，到第 4 段 repeated START 仅隔约 0.6µs；target 的写匹配 ISR（回调 + 预填调用 + 状态切换 + 排空）未完成时新读地址已到达，
  目标硬件不应答该地址 → 控制器 ANACK。对写匹配路径的延迟极度敏感（仅增两次 MMIO 读，失败率 43%→91%）。
- **单点改动无法消除**（同插桩压力基线 91%）：提前清 MATCHED 65%、FIFO 满跳过预填 70%、
  新请求到达时不清 MATCHED 60%（p=0.028 显著但仍偶发，且引入 DOVR）、去掉 100µs 首字节等待 85%；
  只有“整段跳过写分支”到 8%（代价：RX 字节滞留 → DOVR）。⇒ 当前框架下没有零成本小修。
- **处置（用户裁定，2026-11-05）**：多次 restart 不在测试覆盖范围 → 屏蔽 `multi_msg_4`：
  `I3C_TEST_EN_MULTI_MSG_4=0`，target 侧 `ZTEST_SUITE`/`validate`/`TGT_ZTEST` 同步守卫，
  `TEST_NAMES` 34 项，`COVERAGE.md` 标“已屏蔽”。**单次 restart（write → restart → read）由
  `write_read_*` / `write_stop_read_*` 覆盖**，已验证稳定通过（34/34）。
- **恢复条件**：需要覆盖 4 段帧时改回宏=1，并优先按“方向由 STREQRD/STREQWR 判定、
  TXSEND 只做续发、MATCHED 不清状态只关中断”的模型重构 target ISR（评估为中改动，需 34 项 × 20 轮回归）。

---

**166. i3c 传输错误后留下"空 RX FIFO + 置位 RXFNE 电平中断"⇒ ISR 清不掉、IRQ 反复重派把整核焊死；已用 error-path 有界排空 + 控制器恢复修复并上板验证**（G-ITEST-DUMMY-READ-LEN-WELDS-CPU1，2026-11-05 定位/修复/验证）

- **形貌**：整合镜像（上游 i3c 改名合并进 `itest_all` 后，cpu1 `05b800b0…` / cpu2 `b1446f7a…`）上
  `itest run all` **3/3 独立整片重烧**都焊死 cpu1 在 `write_dummy_read_len`：末行
  `CTRL_STEP: IBI ok @…`，无断言、无 `E sent`、静默 >10 min；前 22/34 项全 PASS，
  `write_dummy_read_16` PASS 且 `dummy_max_ok=128`。同代码在 standalone `projects/i3c_dualcore_test`
  34/34 PASS ⇒ 触发与整合镜像的 cpu1 XIP 布局/时序相关。
- **现场（GDB，原取证）**：PC = `__soc_handle_all_irqs` 的 `csr_write(mcause, …)`；`mcause` 低字节
  **0x74=116=i3c5**（DTS `interrupts=<0x74 6>`），CLIC IP[116] 置位。I3C5 寄存器：
  `EVR=0x1023`（**RXFNEF**+BUSY+TXFEF+CFEF）、`IER=0x00088e3c`（`RXFNEIE`）、
  `SDATACTRL=0x80000030`（**RXEMPTY=1 / RXCOUNT=0**）、`SR=0x01000013`（XDCNT=19）；
  驱动 `ls_i3c_data_0.msg_state=LS_I3C_MSG_ERR`、`curr_msg.xfer_msg_idx=1 cur_num_xfer=0`
  ⇒ 传输错误后留下**空的 RX FIFO + 置位的 RXFNE 电平中断**，ISR 没有数据可读、清不掉源，
  `__soc_handle_all_irqs` 每次返回就再次派发 IRQ116（每次调用间关中断）⇒ 调度/tick/看门狗全部饿死。
- **判据**：串口静默且末行停在 `IBI ok`（或任意"项内进度行"）⇒ **第一动作读 PC/mcause + 该外设
  EVR/IER/SDATACTRL**；`mcause` 是中断号、标志置位、FIFO 计数 0 三件齐 ⇒ 本类，别按串口/固件挂死排查。
  反例：PC 在 `arch_cpu_idle` 且能前进 ⇒ 不是中断风暴（#153 形貌 A）；`mcause` bit31=0 ⇒ 按异常查。
- **根因/修复（驱动 `zephyr/drivers/i3c/i3c_linkedsemi.c`）**：所有 RXFNE 排空循环加上界
  `LS_I3C_RX_DRAIN_MAX=64`；排空后标志仍置位 ⇒ `ls_i3c_recover_rx_stuck()` 清 `MASTER_EN` 再置 1
  （与 `xfer_reset()` 在 BUSY 不清时的恢复方式一致）。错误/无主态（`LS_I3C_MSG_ERR`/IDLE/INVAL）也走
  同一有界排空 + 恢复；**恢复路径不打日志**（日志/串口正是被饿死的路径）。
- **上板验证（2026-11-05 18:06–18:14，两核 `-p always`）**：cpu1
  `b53a0622f15b5815edef307291dfd531` / cpu2 `1c22ac16ee532b427c3ac5accf76ab7e`
  （335872 / 258304 B，烧前=烧后逐字节相同）；fresh boot 单次 `itest run all` **73.2 s 无挂死**：
  `write_dummy_read_16` PASS（`dummy_max_ok=128`）、`write_dummy_read_len` PASS（cpu1 + cpu2，
  `max_len_ok=64`）、i3c 34/34、cpu1 **129/0**、cpu2 **119/4**（i2cf 4 条与基线同名）、
  BOTH CORES **282 pass / 4 fail**。证据 `integrated/runs/2026-11-05-i3c-fix/`
  （`all_events.log` 记 73.2 s、`all_summary_cpu1.log`、`all_{run_all,raw}_cpu{1,2}.log`、
  `all_bin_md5_{pre,post}flash.txt`）。
- **边界**：修复前该形貌 **3/3 必现**，修复后单次整套通过 ⇒ 判为修复生效；若要坐实
  `ls_i3c_recover_rx_stuck()` 分支**确实执行过**，需读状态计数/新增日志（本次证据未给出该计数）
  —— 只有"不复现"时一律按 `qsh-test-run` §1 G-FIX-NO-REPRO-NOT-PROOF 写"本轮未复现"。
- **落点**：`qsh-test-run` §5 `ref-run-traps.md` · `qsh-debug` §6（现场读法）·
  `qsh-driver-review` §1.3（电平中断源可清除性检查）· `debug-knowledge` mcu `level-irq-empty-fifo-storm.md`。

**167. 用例整体改名/删除后解析表未同步 ⇒ 固件实际 34/35 却报 2 项 MISSING（假"证据缺失"）**（G-ITEST-CASE-RENAME-MIDRUN，2026-11-05 实测）

- **形貌**：跑批途中另一会话把 `write_delay_read_16/len` → `write_dummy_read_16/len` 整体重写
  （源 mtime 11:20:57，晚于 round1 产物 11:17:44、早于 round2 产物 11:22:49）⇒ round2 编入新名，
  而工程 `run_test.py::TEST_NAMES` 仍是旧名：串口 `SUMMARY` 有新名，解析侧把旧名判 **MISSING**
  （固件实际 **34/35 PASS**）。
- **判据**（三条）：① 被测源 mtime 晚于首轮产物 mtime；② `serial_CTRL.log` 的 `SUMMARY` 名单与
  `TEST_NAMES` **按名取差集**非空；③ 固件结果 34/35 却出现 2 项 MISSING ⇒ **先怀疑改名，不是采集丢失**。
- **处置**：改名/删除用例必须**同一批**更新 `TEST_NAMES` 与 `COVERAGE.md`；复测前按名核对源与解析表。
  补采集/重跑对名字不对的情况无效（仍 MISSING）。
- **落点**：`qsh-test-run` §1 第 25 条（G-CONCURRENT-SOURCE-EDIT-MIDRUN 姊妹条）·
  `qsh-test-compare` §2 · `KNOWN_ISSUES` #30（并发改源同族）。

**168. i3c 错误/中断注入的两条负结果：外壳关中断被驱动每笔 transfer 重开；ISR 内长 busy-wait 不触发 target 读超时**（G-I3C-RXOFF-INJECTION / G-I3C-ISR-WAIT-NO-TARGET-TIMEOUT，2026-11-04 实测；**探针现已从源码移除，勿重复跑**）

- **RXOFF 注入**：驱动每笔 transfer 都会重开 RXFNE ⇒ 纯 shell "关中断"无效；须在 `ls_i3c_transfer`
  两处按 `probe_rxoff_en` 门控。实测 `probe_rxoff 1` ⇒ `read_32_direct` **确定性 FAIL（3/3，`ret=-5`、
  `actual=0`，suite 35→25 PASS）**，`0` ⇒ PASS。**但控制器约 6 ms/次就中止**（疑似 RX 溢出/ERR），
  target 侧无 timeout/SPAR 日志，PA05 是否真实脉冲需示波器 ⇒ 注入本身改变了被测机制，不能用它证
  "正常路径对 RXOFF 无风险"。
- **ISR 长等待**：50 MHz、`probe_at=16`（FIFO 满边界）RX ISR 内 busy-wait 5..120 µs：
  `read_32_direct` **25/25 PASS**、`hits=1`（注入确已命中），未触发 target 读超时；`probe_at=20`
  同结论。加测 **2 ms / 5 ms 仍 PASS**，且 ztest 时长 **0.032→0.037 s** 证明 5 ms 等待确实发生
  ⇒ 至少到 5 ms，"ISR 内等待"不是 target 读超时的触发因子。
- **旁证/边界**：`multi_msg_short_read` / `multi_msg_4` 在 N=0 也 flaky，与本扫描无关（勿并案）；
  N=80 连续 5–7 轮后**整组崩**（`ready IBI timeout`，pass=1/fail=35），`kernel reboot cold` 恢复
  ⇒ 注入压力本身会破坏共享控制器状态，重复轮数要有上界并另取基线。
- **落点**：`debug-knowledge` mcu `isr-probe-injection-ownership-and-negative-proof.md`（判据模板）·
  方法 `embedded-debug` §3.1/§3.4/§4。

## 回归构建口径（2026-11-06 登记）

**169. 回归构建的 `-p` 分两条路：`test.sh` 入口硬编码 `-p always`（pristine），`acquire.west_build` 才用 `build_progress`（默认 `auto`）—— 不要把「优先 `-p auto`」当成回归行为**（G-RUNALL-BUILD-PRISTINE-ALWAYS，2026-11-06 源码 + 真实日志核对；**只做口径维护，未改代码**）

- **机制**：`regression/run_all.py` 只按 `cases.yaml` 路由工程，构建由各 `projects/<p>/tests/run_test.py` 决定，两条路：
  ① `acquire.single_cap()` / `build_via_test_sh_raise()` / `acquire.iwdg()` / `acquire.mbox()` → `test.sh`
  → `scripts/test_common.sh::build_test`（双核，`:181`；`west build -p always` 在 `:222`）/
  `build_single_test`（单核，`:493`；`:532`）。**`-p always` 写死**，无 env / 参数可覆盖
  （`EXTRA_CMAKE_ARGS` 与第 6 参只拼 `-D<var>=<val>`）。
  ② `acquire.ports_dict_case()` → `acquire.west_build()`（`common/acquire.py:690`）→ `-p <spec.build_progress>`，
  默认 `auto`（`acquire.py:191`），工程可显式设 `always`（crypto / mbedtls / otbn* / rtc* / trng 一类即为 `always`），
  i2cf / spi / spid / spif 为 `auto`。
- **后果**：一轮全量回归（当前登记 69 case）里**走①的每次都 pristine 重建**，是长耗时（约 3h30m）的主因之一；
  ②中显式 `always` 的同样 pristine，只有显式/默认 `auto` 的少数 case 是增量。
  ⇒ 报「本轮耗时 / 告警数 / 是否全量重建」必须写明该 case 走哪条路，不能一概写成「用 `-p auto`」。
- **判据**：构建日志（`<case>/build*.log`、`build_cpu*.log`）出现
  `-- west build: making build dir … pristine` ⇒ 该轮该 case 确实 pristine 重建。
  该行**只证明 pristine、不证明用了哪个 `-p`**（`-p auto` 在需要重生成时也会 pristine）——
  要判断走哪条路，看工程 `run_test.py` 调的是 `build_via_test_sh*`/`single_cap`/`iwdg`/`mbox` 还是 `ports_dict_case`。
  **反例（防误报）**：**没有**该行不等于「一定是增量」—— `--skip-build` 复用现成 ELF 时根本没有构建输出；
  要先看该 case 是否在 `run_all.py::can_skip_build()` 放行集内。
- **处置**：本轮**不改 `test_common.sh`**。要真增量需给 `build_test` / `build_single_test` 增加 `-p` 开关
  （env 或新参数）并让既有调用默认 `always` —— 属框架改动，待裁定。
- **落点**：`qsh-test-run` §2（构建口径拆分 + 判据）· `SPEC_REFERENCE` §6.1.8（例外一句）·
  `qsh-test-gen` §3（「`test.sh` 固定 `-p always`、迭代用 `-p auto`」为同一事实，机制以本条为准）。

## 引导 / 板级状态（2026-11-12 登记）

**170. 板级 bootrom 走安全引导分支时软件侧无解：`BOOT -flow:0/1 -normal_mode:0 -secure_mode:1` + `VerifyFlow error_code:-10` ×4 ⇒ `Uart Boot...`，cpu1 无 banner**（G-BOOTROM-SECURE-MODE-REJECT，2026-11-12 实测；**与镜像/骨架 app 无关**）
- **形貌**：烧录后串口只有 bootrom 段：`BOOT -flow:0/1 -normal_mode:0 -secure_mode:1`，随后
  `VerifyFlow error_code:-10` 连续 4 次，然后 `Uart Boot...`；cpu1 无 Zephyr banner、shell 不可用。
  同板 2026-11-05 及以前所有归档均为 `normal_mode:1 -secure_mode:0`。
- **归因（已排除镜像侧）**：换 2026-10-23 已知可启动 artifacts、plain / bram_xip 两种 cpu1 镜像、
  soft reset / hard reset / reset-only 全部同形 ⇒ 属**板级 boot 状态**（疑上电 / strap / ROM 状态），
  不是固件、不是烧录流程。OTP `CFG_DATA` 与 2026-11-03 基线逐字节相同（`secure_disable` 位仍 = 1）
  ⇒ 不是 OTP 被改写。
- **判据（双向）**：① 串口 bootrom 首段出现 `secure_mode:1`（基线是 `normal_mode:1 -secure_mode:0`）
  且其后有 `VerifyFlow error_code:-10` ⇒ 命中；② GDB 间隔采样两次 `pc` 恒 `0x0100870c`（ROM）、
  `mcause=0x8800001e`、`mtval=0` ⇒ 停在 ROM UART-boot 等待环，**不是固件异常**（固件异常不会在
  bootrom 段后没有 banner）。**反例（防误报）**：正常上电同镜像 bootrom 打 `normal_mode:1` 且随后出
  Zephyr banner ⇒ 不命中。
- **处置**：软件自愈已试尽（重烧、换镜像、soft reset、reset-only 均无效）⇒ **物理断电重上电 /
  查 boot-mode 脚**；恢复前不要继续跑用例，也不要把结果归因到被测驱动。
- **落点**：`qsh-debug` §7 现象关键词索引 + `ref-debug-faq.md` 完整行。

**174. bootrom UART-boot 的自动波特率探测字节必须发 `0x55`（纯交替位型）；发 `0xAA` 时硬件测出错误波特率，ack 以错误速率发出，上位机侧只剩分帧垃圾字节**（G-BOOTROM-AUTOBAUD-PROBE-0x55，2026-11-12 上板实测 ×2）
- **形貌**：对 boot UART 按 115200 连发 `0xAA` 作探测字节后，**收不到 `0xAA` ack**，只见 `24 FF` / `6C FF`
  一类短帧垃圾，像"板子没响应"；同一路径改发 `0x55` 后握手完整。
- **判据（位型）**：`0x55` 的 UART 帧（起始位 + 数据 LSB 先出 + 停止位）为 `0 1 0 1 0 1 0 1 0 1`，
  **整帧等宽交替、边沿间隔恒 1 bit**；`0xAA` 的帧为 `0 0 1 0 1 0 1 0 1 1`，**两端各有一对相邻同位**
  ⇒ 自动测速得到的位宽偏离，ack 以错误波特率发出。上位机按本端波特率解码该 ack 就是短帧/分帧垃圾
  （`24 FF` / `6C FF`）。具体测速算法以 ROM 实现为准，**结论只取实测：`0x55` 通、`0xAA` 不通**。
- **正常握手序列（0x55 路径实测）**：`0x55` → ack `AA` → magic `3C 3C A5 A5` → 回 `C3 C3 5A 5A` →
  `0x0F` 回 `0F 00`；`0x10` 回 `10 00 85 60 16`（JEDEC `85 60 16`）。
- **排错边界（防误归因）**：「发得晚」**不是失败原因** —— `goto_uart()` 是
  `while (uart_stage != COMMAND_PROCESS);` **死等、无握手超时**，探测字节何时到达都会被处理。
  **反例（防误报）**：连错端口时该口**全程 0 字节**（本板 boot UART = COM16 / CH342 B 口，同刻 COM17
  全程 0 B）——"全静默"与"有垃圾但无 ack"是两种签名，前者查端口/链路，后者先查探测字节位型与波特率设定。
- **源码位置**：`bootroom/secureboot-rom/uart_boot_parser.c`、`boot.c:343-386`
  （`boot_uart_buaddetect_cb` / tx / rx cb）、`rv32/qsh/bsp.c:502-549`（`boot_uart_init` + HAL 回调）。
- **落点**：`qsh-debug` §7 现象关键词索引 + `ref-debug-faq.md`（引导态行）·
  `debug-knowledge` mcu `autobaud-probe-alternating-bit-byte.md`。

## itest 平铺包平台（apps/itest，2026-11-12 登记）

**171. itest 平铺包只写 `extern const struct device *x_dev` 而没有定义 ⇒ cpu1 链接期 `undefined reference`（rtc_dev 5 / trng_dev 25 / trng0_dev 13 处），同条命令 cpu2 rc=0**（G-ITEST-PLATFORM-DEV-DEFS-LOST，2026-11-12 实测）
- **形貌**：新 itest 平台层重写后，`apps/itest/driver_test/cpu1/src/test_rtc/rtc_test.c`、
  `test_trng/trng_test.c` 只保留 `extern const struct device *rtc_dev / trng_dev / trng0_dev`
  声明（当时 `rtc_test.c:43`、`trng_test.c:32-33` 处就是 `extern`；`log_dynamic_trng_test` 另有
  9 次引用无定义），全树 grep 无任何定义 ⇒ `zephyr_pre0.elf` 链接失败。**generate 阶段
  （`--tables` / 权威表 [1232/1274]）通过，失败阶段 = link**；同一命令 cpu2 rc=0
  （11 套件 / 98 用例），cpu1 rc=1。
- **根因**：device 指针定义原本跟着测试源文件；平台层重写把它当"平台公共物"剥走了，只留下包内
  头文件里的 `extern`。平台层只提供基线 conf/overlay，**不提供各驱动的 device 实例**。
- **判据（双向）**：对每个包收集 `extern const struct device *<name>;`，在同核
  `apps/itest/<app>/cpuN/src/` 全树找 `const struct device *<name> =`；**0 命中 ⇒ FAIL**。
  **>1 命中 ⇒ 先判互斥包**（实例：`test_rtc` 与 `test_rtc_timer` 都定义 `rtc_dev`，二者对
  `&rtc` 的状态要求互斥，`packs.cmake` 只能启用其一）—— 不等于缺陷，但要核实际启用行。
- **状态**：**已修**（同一位置现在已是 `const struct device *… = DEVICE_DT_GET(...)` 定义；
  `log_dynamic_trng_test` 已无引用）；保留为生成期检查项。
- **落点**：`qsh-test-gen` §1.9 第 3 条 · `qsh-test-validate` §1.11 第 1 条。

**172. Windows 上 itest 的编译命令行分词把所有双引号都当结构引号剔除 —— `-D<宏>=\"D:\...\"` 变成裸路径，`#include <宏>` 报 `#include expects "FILENAME" or <FILENAME>`，两核在 generate（`--tables`）阶段同点失败**（G-WIN-SPLIT-ALL-QUOTES-STRIPPED，2026-11-12 实测）
- **形貌**：`#include ITEST_CATALOG_FILE` / `#include ITEST_PAIR_IDENTITY_FILE` 报
  `#include expects "FILENAME" or <FILENAME>`，两核在 generate 阶段同点失败、app 对象 0。
  命令来自 `compile_commands.json` 的 `-DITEST_CATALOG_FILE=\"D:\...\itest_catalog.h\"`。
- **根因**：`itest_pkg/registration.py::_split_command` 的 Windows 分支先把 `\"` 还原成 `"`，
  又把**所有**双引号当结构引号剔除 ⇒ 宏值失去字符串字面量。正确规则：`\"` 是**字面引号**，
  必须保留进 token（等价于 POSIX `shlex.split` 对 `\"` 的处理）；只有**未转义**的 `"` 才切分/剔除。
  反斜杠（Windows 路径）全程不改。
- **判据（双向）**：报错是 `#include expects "FILENAME" or <FILENAME>` 且失败点在 generate/`--tables`、
  两核同点、app 对象 0 ⇒ 取该条 `compile_commands.json` 记录用 `_split_command` 分词，宏值不再带
  引号即命中。**反例（防误报）**：真正的头文件缺失报 `fatal error: <x.h>: No such file or directory`，
  与本条文案不同。
- **状态**：**已修**（现 Windows 分支把 `\"` 还原为字面 `"` 并保留，只有未转义 `"` 才是结构引号，
  `LOCAL(810)` 注释已写明）；**不得简化回"剔除所有双引号"**。
- **落点**：`qsh-test-gen` §1.9 第 4 条 · `qsh-test-validate` §2（生成期报错归因）。

**173. itest 平铺包的两条声明/语义硬约束：`suite.yaml` 的 `adaptations:` 列表项必须单行（yamlite 不支持续行）；纯服务型包必须提供可枚举的 `ZTEST_SUITE` + `ZTEST`**（G-ITEST-FLAT-PACK-YAML-LIST，2026-11-12 实测）
- **① YAML 续行**：`adaptations:` 列表项写成多行（plain scalar 续写）时，`cli.py --check-all`
  报 `suite.yaml 无法读取：<file>:<line>: 多余的内容 …（缩进不一致？）`。这是**解析器限制**，
  不是 schema 字段错误 —— 排错别先怀疑字段名/取值。yamlite 是受控子集（只用标准库），
  明确不支持列表项跨行续写。
- **② 可枚举用例**：新框架的 semantic 层要求每个声明套件都有编入的 `ZTEST_SUITE`，且每个套件
  都能枚举出用例（逐 case 生成稳定 case_id）。纯服务型包（如 `perf_peer`）若直接搬旧的
  `test_main` 会报 `套件 '<x>' 在源码里没有可枚举的 ZTEST(<x>, <case>)`；入口须改成
  `ZTEST(<suite>, <measurement>)` 包装原有 `run_*`。宏生成用例（`#define TGT_ZTEST(item) ZTEST(item, item)`）
  可枚举，不算违规。实测：cpu2 `perf_peer` 10 例、cpu1 `perf_crypto` 11 例。
- **判据（双向，已自测）**：① `adaptations:` 块内除空行、`- ` 新项、顶格键外的更深缩进行 ⇒ 命中；
  全库 `apps/itest/*/*/src/test_*/suite.yaml` **0 命中**；人为加续行 ⇒ `yamlite.loads` 抛 `YamlError`。
  ② 包内 `ZTEST_SUITE(` 计数 = 0，或（`ZTEST(` 计数 = 0 且无转发宏）⇒ 命中；现树 27 个包全部通过
  （`i3c_target` 的 34 项由 `TGT_ZTEST` 宏生成，仍能枚举）。
- **落点**：`qsh-test-gen` §1.9 第 1–2 条 · `qsh-test-validate` §1.11 第 2–3 条。

**175. itest 双核组是「对核整组跑完 → 本核套件才启动」，且套件内用例顺序不保证 ⇒ 充当 target 的包必须 boot 期常驻收帧并「按 case 锁存快照」，否则开头整段帧丢失、跨 case 串账**（G-ITEST-PEER-BATCH-BEFORE-LOCAL，2026-11-12 适配实测）
- **机制**：`apps/itest/framework/core/itest_run.c` 的 `run_group_impl()` 先走对核派发
  （`itest_peer_wait_ready` → `itest_rsync_hello` → `itest_rsync_start(selector, flags, wait_ms, …)`），
  **START_ACK 是整组跑完之后才回**（`itest_rsync.h` 明写「对核要先把整组跑完才回 START_ACK」，
  等待上限取 catalog 里该父组的 `budget_ms`）；该调用返回**之后**才进入本核的套件循环。
  ⇒ 对核开始发帧时，本核的 ztest 套件**还没启动**。
- **另一条独立约束**：ztest 不保证同一套件内用例的执行顺序；多条用例共用同一组物理通道时谁先跑不定，
  所以状态不能是「当前累计计数」，必须按 case 隔离。
- **正确结构**（实例：`apps/itest/driver_test/cpu1/src/test_mbox/mbox_target_resident.c`）：
  ① 回调注册 + `set_enabled` 放 `SYS_INIT(<init>, APPLICATION, 90)` —— 必须早于框架拉起对核的
  `SYS_INIT(itest_stage_init, APPLICATION, 99)`（`framework/core/itest_stage.c`；`framework/port/port.h`
  记 `prio 99 = itest_port_boot_peer()`）。
  ② 常驻线程只做三件事：屏蔽/恢复序列、case 完成瞬间锁存快照、回 ACK；ztest 只读自己 case 的快照。
  ③ 每条 case 由 controller 先发一帧 `V2 RESET(seq=<case 标记>)`（`mbox_test_protocol.h` 的
  `MBOX_V2_OP_RESET` / `MBOX_V2_CASE_*`），target 收到即清零上轮工作计数与快照 ⇒ 与执行顺序无关。
- **形貌判据（归因用，双向）**：① target 侧「**开头**若干帧全丢、之后正常」或「本核用例读到上一轮的计数」
  ⇒ 先查注册点是不是在套件开始之后（`grep -n "SYS_INIT\|register_callback" <target 包>`）。
  **反例（防误判）**：帧**一条都不来**、对核也没有输出 ⇒ 是通道/装配/连接问题（`callback() is NULL`、
  枚举序错位），与本条无关；**先跑的那一半**在用例内注册是正常写法，不适用本条。
- **不做静态门的原因**：`suite.yaml` 的 `core:` 只表示「包在哪个核」（cpu1=primary / cpu2=secondary），
  **不表示谁是被动接收方**；「被动」取决于本轮从哪个核发命令，静态判不出来 ⇒ 该项只作生成期约束 + 归因，
  不给 `qsh-test-validate` 加检查（避免把正常写法判成 FAIL）。
- **残余风险（未消除）**：对核离线、controller 根本没跑时，target 可能保留上一轮快照、本核用例读成 PASS；
  父组会因「对核结果缺失」判 INCOMPLETE（不是 PASS），但单条逻辑 case 的显示可能误导。
  彻底消除需把框架的 `run_id` 传进包内，**当前没有该接口**。
- **落点**：`qsh-test-gen` §1.9 第 6 条。

**176. `apps/itest/driver_test` 的 cpu2 glue `echo_peer.c` 占用了 perf_ch5/perf_ch6：复用这两个通道的包会撞隐藏回环，且 mbox 驱动每通道只存一个 callback（二次注册静默覆盖）**（G-ITEST-PERF-CH-ECHO-OCCUPIED，2026-11-12 适配实测）
- **占用事实**：`apps/itest/driver_test/cpu2/src/glue/echo_peer.c` 由同目录 `CMakeLists.txt` **无条件编入**
  （每个 driver_test cpu2 镜像都有）；`glue/peer_ready.c` 的 `peer_ready_early`（`SYS_INIT(APPLICATION,10)`）
  调 `echo_peer_start()` ⇒ 注册 **cpu2 侧 perf_ch5 的 RX 回调**，把收到的帧原样发到 **cpu2 侧 perf_ch6**。
  回环只对 `size >= ECHO_FRAME_SIZE (64)` 的帧生效（更短的帧直接 return）。
- **隐藏回环**：① controller（cpu2）发往 perf_ch5 的帧走 TX，**不触发** cpu2 自己的 RX 回调，对端收到原帧；
  ② **target 在 perf_ch5 上回的 ACK 会被回环到 perf_ch6**，再由 target 的 perf_ch6 回调收下 ⇒
  形似「对端又发来一帧」，计入数据契约就是多一帧。
  **注意服务在「对核」而不是同核**：实例里 target 包在 cpu1、回环服务在 cpu2 glue；查占用时要看对核的
  `glue/`，只看本核会漏。
- **驱动面**：`zephyr/drivers/mbox/mbox_linkedsemi.c` 的 `dev_data->cb[MBOX_NCHANNELS]` / `user_data[...]`
  是**每通道一个**槽，`mbox_linkedsemi_register_callback()` 无条件写 `cb[channel]` 并返回 0
  ⇒ 同通道二次注册**静默抢走**前一个回调，无告警、无返回码。
- **规避**（实例 `apps/itest/driver_test/cpu1/src/test_mbox/`）：
  ① target 锁存快照后把接收开关（`basic_accept`）关掉，迟到回环帧不再计入任何判据，下次 RESET 重新置位；
  ② 需要握手的 ACK 放 **perf_ch6**（`echo_peer` 只回环 perf_ch5，不经过它）；
  ③ 填充帧只发 perf_ch5，target 在屏蔽窗口内不处理、恢复后一次性排空。
- **判据（双向）**：包内出现 `DT_NODELABEL(perf_ch5)` / `perf_ch6` ⇒ 先 `grep -n "perf_ch" <对核 glue>`
  看有没有回环服务注册同名通道（**服务也可能是一个包**：crypto_test 的回环在
  `cpu2/src/test_perf_peer/perf_peer_main.c`），有 ⇒ 必须逐条核对上面三条规避。
  **正例**：`test_mbox`（cpu1，perf_ch5/6）× `echo_peer.c`（cpu2 注册 perf_ch5）—— 已按三条规避实现。
  **反例（现树真实存在）**：`otbn_deleg` 两包用 `mbox_consumer_otbn_crypto`、其余包不引用
  `perf_ch*` ⇒ 0 误报。
- **残余风险**：echo 服务改向/关闭，或别的包在同一通道再注册 ⇒ 上述假设失效，且第二次注册是**静默**覆盖。
- **落点**：`qsh-test-gen` §1.9 第 7 条 · `qsh-test-validate` §1.11 第 5 条 · `itest-sync` §4。

## 构建缓存 / 工程目录改名（2026-11-13 登记）

**177. 工程目录改名后各 case 的 `CMakeCache.txt` 仍记录旧绝对路径；`west build -p always` 的 pristine 删的是缓存里记录的旧 `APPLICATION_BINARY_DIR`，旧路径随改名消失 ⇒ 什么都没删，配置阶段报 `CMakeCache.txt directory … is different than … where it was created` / `source … does not match`**（G-BUILD-STALE-CACHE-AFTER-RENAME，2026-11-13 实测）
- **形貌**：工程目录整体改名（实例 `projects/i2c_pure_test` → `projects/i2c`）后，`tests/case_*/build/{controller,target}` 随父目录一起搬走；`west build -p always` 在**配置阶段**失败，报
  `CMakeCache.txt directory <新路径> is different than <旧路径> where CMakeCache.txt was created` 与
  `source <新路径> does not match <旧路径>`。期望 `-p always` 视作全新构建，实际没有。
- **机制**（`zephyr/scripts/west_commands/build.py::_run_pristine()` + `zephyr/cmake/pristine.cmake`）：
  pristine 先读**旧 `CMakeCache.txt`** 的 `APPLICATION_BINARY_DIR` / `APPLICATION_SOURCE_DIR`，再用
  `file(GLOB ${BINARY_DIR}/*)` 逐个 `REMOVE_RECURSE`（`pristine.cmake:35-40`）。改名后旧绝对路径不存在
  ⇒ glob 无匹配 ⇒ **`CMakeCache.txt` 原样保留**；随后 CMake 用 `-B <新路径>` 配置，发现缓存内
  `CMAKE_CACHEFILE_DIR` 仍是旧路径 ⇒ 报上列错误。**`-p auto` 不是免疫**：脚本总以位置参数传 `<src_dir>`，
  与缓存 `APP_DIR` 不一致时 `auto` 同样调用 `_run_pristine()`（`build.py:585-586`），一样清不掉。
- **判据（双向）**：报错同时含 `CMakeCache.txt directory` 与 `where it was created` / `source … does not match`；
  `grep -rl '<旧工程名>' projects/<p>/tests/case_*/build/*/CMakeCache.txt` 有命中 ⇒ 命中。
  **反例（防误报）**：正常的 `-p always` 会把 build 目录内容删光、不产生该文案；`No such file or directory` /
  `failed to preprocess` 属源码/overlay 问题，与本条无关。
- **处置**：删该 case 的 `build/`（或 `build/controller` + `build/target`）后重建。
  `scripts/test_common.sh::build_test`（`-p always` 在 `:222`）/ `build_single_test`（`:532`）
  **救不了这条** —— 不要指望重跑 `test.sh` 自愈。
- **预防**：改工程目录名 / 整树搬迁后，先
  `find projects/<p>/tests -path '*/build/*' -name CMakeCache.txt` 核对旧路径（或直接删全部
  `tests/case_*/build/`）再构建。
- **落点**：`qsh-test-run` §2（构建口径一行）· `ref-run-faq.md`（构建缓存旧地址行）。

## 回归采集窗口 / 完成标记（2026-11-13 登记）

**178. 双核采集的完成标记是「CTRL/TGT 两侧 OR」；对端每项都出一条 `PROJECT EXECUTION …` 时，本核在项内出现 ≥10 s 间隔就会被判 `done` 提前收窗，尾部各项成 `missing`**（G-I2C-PERITEM-DONE-EARLY，2026-11-13 实测）
- **形貌**：双核 case（实例 `i2c case_pure_i2c_100k`）报告尾部连续 14 项 `来源=missing`、无失败原因；
  `serial_CTRL.log` 末条非空行停在 `START - read_32`（项内）；脚本输出 `finished … (done)` 且耗时远小于
  `case_timeout=90`。同 case 复测跑满 23 项、未复现。
- **机制**：`common/acquire.py::run_case_dual` 的 `_has_completion_marker()`（`:1536-1540`）是
  **两侧 OR**：`(ctrl.boot_seen and ctrl.execution) or (tgt.boot_seen and tgt.execution)`。
  静默判据（`:1658-1661`）只要两侧累计 ≥10 s 无新字节（`IDLE_S`）且该函数为真就 `outcome="done"`。
  `i2c` 的 TGT 每项为独立 ztest 套件，**每项结束都出一条 `PROJECT EXECUTION …`**
  （完整轮实测 23 条与 23 项一一对应；故障轮在 `read_32` 之前已出 9 条）⇒ 首项之后标记恒真，
  此后 CTRL 任何一处 ≥10 s 的项内间隔都会提前收窗。
- **根因（模块侧，实测代码）**：主核把"发汇总"函数 `i2c_ctrl_after()` 注册在
  `ZTEST_SUITE(i2c, …, i2c_ctrl_after, …)` 的第 5 参 **`after`**（**每用例**执行一次），
  本意是"全部项跑完后"（应放第 6 参 `teardown`）⇒ 每项都发一次 `CMD_PRINT_SUMMARY`；
  从核 `rlog_emit_done()` 的 DONE 文本经 RLOG 中继，被主核打印成 `PROJECT EXECUTION …` 行。
  标记 verdict 取**累计** `any_fail`，故首项失败后其余项即使 PASS 也打 `FAILED`。
  注意：这些标记**不是** ztest `end_report()` 打的（该核 `test_main` 不返回，`end_report` 不可达，
  与 `qsh-test-run` §5「可达性前提」不冲突）。
- **判据（双向）**：① 报告尾部连续 `missing` 无 reason；② `serial_CTRL.log` 末条非空行是 `START - <item>`；
  ③ 脚本 `finished … (done)` 且 `elapsed < case_timeout`；④ `serial_TGT.log` 的 `PROJECT EXECUTION` 条数 > 1。
  四条同时成立即命中。**反例（防误报）**：`outcome=timeout` 且 `elapsed≈case_timeout` 是普通窗口到点；
  对端只有 1 条标记时不会从首项就恒真，但**对端先结束、本核随后仍有 ≥10 s 项内间隔时仍可能被截断**
  ⇒ 判据仍以②③为准。
- **判读**：这类 `missing` 尾部项 = **证据被收窗切断**，不等于固件整轮挂死，不得写成"后半段挂死 / 更不稳"；
  最直接的区分是复测（跑满全部项）。与 **#164**（末行在项内、三种收尾标记全无 ⇒ 中途挂死）的区别：
  #164 是窗口**未被提前关闭**的截断；本条是**对端标记**让采集器提前判完成。
- **处置（本轮只登记，未改代码）**：模块侧把汇总发送从 `after` 移到 `teardown`（单次），
  见 `projects/i2c/tests/COVERAGE.md`；脚本侧可加"本核末行是 `START -` ⇒ 继续等"，
  或要求完成标记来自"收尾核 / 最后一项之后"。改动前按上面四条人工识别。
- **落点**：`qsh-test-run` §4.2 第 25 条（执行侧判据）· `qsh-test-compare` §2 反例三（归因侧）·
  `projects/i2c/tests/COVERAGE.md` §已知边界与风险（模块侧）。

## itest dispatch 套件状态隔离（2026-11-13 登记）

**179. itest dispatch 套件的计数已按 `'E'` 快照，但失败标志/判词仍是 ISR 与 dispatcher 共享的全局量：下一项 `'S'` 的复位会与正在跑的套件抢写 ⇒ 整套件 FAIL 而判词为空，或旧判词串到后项**（G-ITEST-I2C-CPU2-DISPATCH-CASCADE，2026-11-13 实测）
- **形貌（build78，修复前）**：`itest run i2c` fresh boot 首轮，cpu1 本地 **23/24**（仅 `multi_msg_4`
  FAIL）；cpu2 `i2c_pins` PASS，24 个 dispatch 套件 **11 PASS / 13 FAIL**，其中 12 项对应的 cpu1
  用例为 PASS。首个异常 = `i2c_speed_matrix` FAIL 且 **reason 为空**；其后各套件 reason **逐项累积**
  （`write_stop_read_32` 行携带 `write_read_32` / `write_stop_read_16` / `write_stop_read_1` 的文本）。
  `itest summary`: i2c **FAIL 35/49** cpu1=fail cpu2=fail。全程无 `cpu2 results are incomplete` /
  `peer not ready`。
- **形貌（build79，复测）**：同一 boot 连跑两次 `itest run i2c`，**两次结果一致**：cpu1
  `i2c_pure_ctrl` **23/24**（仅 `multi_msg_4` FAIL）；cpu2 `i2c_pins` PASS（1/1），dispatch 组
  `resync sent 25 case(s) pass=23 fail=2 notrun=0`（25 = `i2c_pins` + 24 个 dispatch 套件；FAIL =
  `i2c_multi_msg_4` + `i2c_speed_matrix`）；`itest summary`: i2c **FAIL 46/49** cpu1=fail cpu2=fail。
  **级联已消：13 FAIL → 2 FAIL，reason 不再逐项累积** —— `i2c_multi_msg_4` 只带自己的
  `frames 1 != 2; write pattern mismatch; read_bytes 16 != 17;`，后续套件无残留文本。
- **机制（已核对源码，`apps/itest/driver_test/cpu2/src/test_i2c_pure_target/i2c_pure_target.c`）**：
  ① 计数在 ISR 收到完整 `'E' <id> <result>` 的瞬间打包进事件，dispatcher 只校验快照
  （`:70-77` 注释、`:229-244` 打包、`:691` `tgt_snap = evt.snap`）⇒ 迟到的校验不会读到下一项
  已清零的计数。
  ② **但** `tgt_failed` / `tgt_fail_reason` 仍是共享全局量：dispatcher 在跑套件前置空
  （`:692-693`）后调 `z_ztest_run_test_suite()`（`:698`）；而 ISR 收到**下一项** `'S'` 时调
  `reset_item_state()`（`:219-221` → `:140-141`）把两者一起清掉。
  ③ 主核发完 `'E'` 只等 ~10 ms 就发下一项 `'S'`，一个套件要 15~30 ms（`:72-76`）⇒ 复位可以落在
  套件校验中途：若落在 `TGT_EXPECT` 的 `snprintf` 追加与 `tgt_failed = true` 之间（`:114-125`），
  结果就是**FAIL 但判词为空**；若落在置位之后，真失败会被**静默清成 PASS**（同源、方向相反、更危险）。
  ④ `speed_matrix` 不是执行序最后一项：实测它之后紧接着 `[cpu2] i2c_target_nack_write`，ztest 顺序
  不按 enum 序 ⇒ 它的下一项 `'S'` 确实存在。`tgt_failed` 还是非 `volatile` 的 `bool`、跨上下文读写，
  编译器也可把置位重排到 `snprintf` 之前。
- **残留异常（未结案）**：`i2c_speed_matrix` FAIL 且 reason 为空（build79 两轮相同、build78 亦同），
  cpu1 对应项 `speed_matrix` PASS。**建议机制（假设，未验证）**：即 ③ 的复位/置位竞争落在本项；
  静态阅读无法证实，须加探针、或把失败状态并入事件快照后复测。**不得写成已证实结论**。
- **判据（双向）**：正例 = dispatch 侧某套件 FAIL，原始串口行是
  `Assertion failed at ...: tgt_finish: (tgt_failed is true)` **且 `)` 之后无文本**；或某套件 reason
  里出现**别的套件**的上下文前缀（如 `write_stop_read_32` 行带 `write_read_32`）；同一现象里
  cpu1 对应用例 PASS。**反例（防误报）**：真实校验失败自带上下文前缀
  （`multi_msg_4 frames 1 != 2; write pattern mismatch; …`），不是空判词；套件**没有**下一项 `'S'`
  时（执行序末尾）不能按本条归因。
- **处置（本轮只登记，未改代码）**：把失败标志/判词并入 `'E'` 事件快照（与计数同一份），或复位只由
  dispatcher 在运行套件前做、ISR 只清计数；`tgt_failed` 至少应为 `volatile` 且不与 ISR 共享。
  复测判据 = 同一 boot 两轮结果一致，且 `speed_matrix` 不再出现空判词。
- **落点**：`qsh-test-gen` §1.9 第 9 条（生成期结构约束）· `qsh-test-validate` §1.11 第 7 条
  （WARN，已正反自测）· `qsh-test-run` `ref-run-faq.md`（dispatch FAIL 无判词行）。

## 并发重建替换被测 bin（2026-11-13 登记）

**180. 并发会话重建同一 build 目录后磁盘上的被测 bin 已被替换 —— 板上 flash 里那份才是本轮真正跑过的镜像，可用 `flash_program.py --dump-out` 回读重建（回读 md5 与烧录前记录逐字节一致后重烧即恢复）**（G-CONCURRENT-SAME-BUILDDIR-MIDRUN 的恢复补充，2026-11-13 实测）
- **形貌**：跑批中途另一会话回退 `zephyr/drivers/dma/dma_dw_common.c` 并**对同一** build 目录跑
  `west build -p always` ⇒ 磁盘上 cpu2 bin `254208 → 241920 B`、cpu1 `479232 → 487424 B`；
  本轮烧进去的镜像只存在于板上 flash（此后未再烧写）。
- **为什么 flash 里仍是对的**：`west build` / ninja **就地覆盖** build 目录产物，测试会话不复制镜像；
  而 flash 内容只在**烧录那一刻**被写，之后不随磁盘变化 ⇒ 只要没再烧，板上仍是本轮那一份。
- **处置（重建；本轮回读 rc=0）**：
  ```bash
  python 810_driver_test/scripts/flash_program.py --dump-out cpu1_flashd.bin \
      --dump-addr 0x08000000 --dump-len 479232     # cpu2 同理：0x08100000 / 254208
  md5sum cpu1_flashd.bin    # 与烧录前逐核 bin_md5 比对，一致后再重烧
  ```
  `--dump-addr` 取**该核烧录地址**（2os：cpu1 `0x08000000` / cpu2 `0x08100000`）；
  `--dump-len` 只能取**烧录时记下的 bin 长度** —— 读回时没有别的权威来源，所以长度必须与 md5 同时记录。
- **判据（双向）**：正例 = 磁盘 bin 大小/md5 与本轮 `bin_md5` 记录不一致（或文件已被删），而板上仍运行该轮固件
  ⇒ 读回应逐字节还原记录值（实测 cpu1 `b7cc68b2…` / 479232 B、cpu2 `75d541d4…` / 254208 B，
  与烧录前 `image_md5_pre.txt` 完全相同）。**反例（防误报）**：① 磁盘 md5 与记录一致 ⇒ 未被替换，不必读回；
  ② 替换之后**任一核又烧录过** ⇒ flash 已不是本轮镜像，读回救不回来，只能重建源码后重跑并声明本轮作废。
- **纪律**：每轮烧录前记录**逐核** bin md5 + 长度（按文件名认核，别按行序）；`--dump-out` 走硬复位连接，
  读回后板子**停在复位态不运行**（**#130**）—— 继续跑测试前先重烧或 GDB `reset`+`continue`。
- **落点**：`qsh-test-run` §1（并发重建条）· §8（`--dump-out` 条）。

## itest deadline 锁存（2026-11-13 登记）

**181. `itest` 套件 deadline 超时后进入锁存：后续 `itest run` 全被拒，且 cpu1 shell 也不再处理输入（`kernel uptime` / `kernel reboot cold` 无回显，只剩周期性 `still latched`）⇒ 软件复位不可用，只能硬复位；`itest run all` 又把 `iopmp` 放在整批最后，中途锁存则 iopmp 不会执行**
- **形貌**：`[itest] TIMEOUT suite '<s>' exceeded <N> ms (runner has not returned)` +
  `the stuck case cannot be terminated safely; this group stops here` +
  `[itest] RESET REQUIRED: a suite timed out`；随后任何 `itest run` 只打
  `REFUSING …: RESET the board, then run tests again`；串口每 ~30 s 一条
  `still latched: reset the board before running another group`。此时写 `kernel reboot cold`，
  **无 banner、无 `kernel uptime` 回显**。
- **机制（已核对源码）**：`apps/itest/framework/core/itest_watchdog.c` 的监督线程
  （`ITEST_WD_POLL_MS=100`，`:24`）越界即打 TIMEOUT 并调 `itest_gate_latch()`；`itest_gate.c` 的 latch
  **没有解锁路径**（文件头注释明写），`itest_gate_check()` 恒 `-EBUSY` 并重述原因；
  提醒节拍 `ITEST_WD_LATCH_REMIND_MS=30000`（`:94`）。**shell 静默的机制未定位**（假设：超时套件线程
  无法被终止、仍占着测试线程/核）—— 但可确定**不是 `reboot` 失效**：`kernel reboot cold` 是 shell 命令，
  shell 不处理输入时它根本没被执行。
- **`iopmp` 为什么没跑**：`apps/itest/framework/core/itest_run.c::run_all_groups()`（`:703-745`）分两轮 ——
  pass 0 跑除 iopmp 外的全部组，pass 1 只跑 iopmp（`:732-735`）⇒ 它是整批**最后一个组**；
  循环对 `ITEST_RUN_INCOMPLETE` **不 `break`**，后续每组照常进入、被 gate 拒绝 ⇒ 报告里除已跑组外
  全缺、iopmp 也"跑"到被拒，是**设计顺序 + 锁存**的结果，不是漏跑 bug。
- **判据（双向）**：正例 = 串口出现过 `TIMEOUT suite '…'` **且**其后有 `RESET REQUIRED`，且新命令无回显、
  只剩 `still latched`。**反例（防误报）**：① 普通窗口到点（`outcome=timeout`、`elapsed≈case_timeout`、
  **无** `RESET REQUIRED`）板子照常响应；② `busy: another run` 是另一组在跑，仍会回显，不是锁存。
- **处置**：用 flash 工具硬复位（重烧，或带 `--reset-and-run`）后 **fresh boot 重跑**；别再试 `kernel reboot`。
  已跑部分的结论只覆盖到锁存点之前；锁存之后的组**从未执行**，不得按 FAIL / 缺失归因。
- **落点**：`qsh-test-run` §4.1（批量总控）· `ref-run-faq.md`（锁存后 shell 静默行）。

## DMA 通道级联失败（2026-11-13 登记）

**182. 一个 DMA 用例失败会留下非 IDLE 的通道 ⇒ 其后每一项都在 `dma_config` 的 "must be inactive" 守卫处失败；组行 `1/7` 读作「1 个真因 + 5 个级联」，不是 6 个独立回归**（G-DMA-CHANNEL-CASCADE，2026-11-13 实测）
- **形貌**：`itest run all` 的 `dma` 组打 `FAIL 1/7 cpu2=fail`（1 PASS / 7），6 项 FAIL 的 itest reason
  全是 `assertion failed suite=dma`；原始串口里**首项** `test_dma_channel_config_stop` 报
  `E: dmac@<addr>: status_intr = 0` + `post-stop transfer did not complete`，其后 5 项报
  `channel 0 must be inactive to reconfigure, currently 3`。
- **机制**：`dma_dw_common.c:44` 在 `DW_INTR_STATUS` 为 0 时打 `status_intr = %d`；
  `:191-197` 的守卫要求 `chan_data->state` 为 `DW_DMA_IDLE` 或 `DW_DMA_PREPARED`，否则 `-EBUSY`；
  `dma_dw_common.h:263-266` 枚举 `IDLE=0 / PREPARED=1 / SUSPENDED=2 / ACTIVE=3`
  ⇒ `currently 3` = 通道停在 **ACTIVE**。用例侧 `projects/dma_test/cpu1_dma_test/src/dma_test.c:215`
  用 `zassert_true(dma_done, "post-stop transfer did not complete")` 判 stop 后重配传输
  ⇒ 该传输没完成即说明通道没回到可配置态，后续每一项都会撞同一守卫。
- **判据（双向）**：正例 = **首项**报传输未完成 / `status_intr = 0`，其余失败项 reason 是**同一通道号**的
  `must be inactive … currently <3>`。**反例（防误报）**：各失败项 reason 互不相同、各自落在数据比对或
  参数断言 ⇒ 独立失败，不按级联归因；本条也不解释"多个通道各有不同失败"。
- **归因边界**：`1/7` 里的 6 项只能算**1 个待定因**。build84 该轮 6 FAIL，而同板 build81 为
  `dma PASS (7/7)`、另一镜像 fresh boot 单跑 `itest run dma` **3/3 PASS**（`progress.jsonl` 三轮
  `verdict=PASS`）⇒ **不是逐次必现**，不得写成"dma 驱动回归"。定性只能靠 fresh boot 单独
  `itest run dma` 复测；未复现即登记 flaky 候选，并保留本轮串口原始行。
- **2026-11-13 补充实测（build91）**：fresh boot（cpu1 `941f6877…` / 393216 B、cpu2 `c97e5d14…` / 323840 B）
  整套 `itest run all` 里 `dma PASS (7/7)`（`run_all_cpu1.log:970` / `summary2_cpu1.log:18`）。
  ⇒ 又多一次不复现的 fresh boot，**但仍不据此关闭 flaky 定性**：build84 的真因（首项
  `status_intr = 0` 后通道停在 ACTIVE）机制未定位，本条维持"未定性 / flaky 候选"。
- **2026-11-13 真因定位（build85 寄存器诊断 + build91 修复验证）**：DMAC 的中断线与状态寄存器是
  **控制器全局**的；两个核的镜像只要都初始化了同一 DMAC（DT `status=okay` + 驱动 `irq_enable`），
  完成事件就会被先跑到的那个核的 ISR 清走，另一个核永远等不到回调 —— 实测 cpu2 的 `dma` 超时同一刻，
  cpu1 打出 `status_intr = 0 (en=0x1 … dst=0x1)`（cpu1 的 dmac1 ch0 从未配置过，state=IDLE）。
  build84 之前 cpu1 的 `spi3/4`、`spif1~4` 的 `dmas` 让 cpu1 也初始化了 dmac1/dmac2，两核 ISR 互抢 ⇒
  首项完成丢失、通道停 ACTIVE、后续全部级联。
  **处置（不改驱动）**：按 `记录文档/prot_cpu1_cpu2模块归属与IOPMP配置-2026-10-28.md` 重排测试组——
  `dma`、`spi_spif`（spi3/4 + spif1~4 + dmac）、`pwm` 移到 **cpu2**；cpu1 不使能任何 DMAC/spi3-4/spif；
  spi1/2 的 ls-spi 套件拆成 `spi` 包留在 cpu1（`spid` 用 spi1 作回环 master）。
  build91 实测：`dma PASS 7/7`、`spi_flash 11/11`（原先恒 0/11 的 DMA RX timeout 同因消失）、
  全批 pass=17 fail=1（仅 i2cf 4 项既有失败）⇒ **本条的"flaky"定性关闭，根因是测试场景的跨核共用**。
- **落点**：`qsh-test-compare` §4.1（级联归因一行）；`apps/itest/TEST-GUIDE.md` §7.1「外设归属」。

## zephyr 模块目录名（2026-11-13 登记）

**183. zephyr 模块的「模块名」就是目录名；`EXTRA_ZEPHYR_MODULES` 指向磁盘上不存在的目录时，`find_package(Zephyr)` 在配置阶段即报 `… is not a valid zephyr module`，整工程一项都跑不到**（G-MODULE-DIR-NAME-IS-MODULE-NAME，2026-11-13 实测）
- **形貌**：`spi_spif_test` 独立工程在 CMake 配置阶段必失败，报
  `zephyr_module.cmake:73 … is not a valid zephyr module`（`find_package` 在
  `cpu1_spi_spif_test/CMakeLists.txt:16`）；同文件当天 12:20 还能构建成功（`DTS_ROOT` 当时记
  `zephyr_pfr_tpm`）。磁盘真身是 `modules/lib/pfr_tpm`，`modules/lib/zephyr_pfr_tpm` **不存在**
  ⇒ `run_test.py` 无法构建，全部用例一项都未执行。
- **机制**：工程在 `find_package(Zephyr)` **之前**用 `set(EXTRA_ZEPHYR_MODULES <dir>)` 就地注册模块
  （该模块未登记进 `zephyr/west.yml`）；zephyr 用**目录名**作模块名，并校验目录内有 `zephyr/module.yml`。
  路径失效（改名 / 指向旧名的 junction 被删）⇒ 配置阶段失败、不进构建。当前真身
  `modules/lib/pfr_tpm/zephyr/module.yml` 存在（`build.cmake` / `kconfig` / `settings.dts_root`）。
  **删除别名这个动作本身不产生任何构建日志**，只在下一轮配置时炸。
- **判据（双向）**：正例 = 报错含 `is not a valid zephyr module`，且报错路径 `ls -d <dir>` 不存在
  （或 `ls <dir>/zephyr/module.yml` 无输出）。**反例（防误报）**：目录与 `zephyr/module.yml` 都在
  ⇒ 该文案不成立，改查 `west.yml` 登记与 `#include` 的 DT 解析链（**#156**）。
- **改名待办的口径**：若把目录改成 `zephyr_pfr_tpm`（对齐 upstream 仓库名），**7 处 CMakeLists 与由
  目录名派生的模块 / CONFIG 名必须同批改**（`ZEPHYR_<MODULE>_MODULE_DIR` / `CONFIG_<MODULE>_MODULE`），
  **不建兼容别名** —— 旧名别名正是本条坑源。
- **落点**：`qsh-test-run` §1 第 26 条（`ref-run-preflight-traps.md`）· `ref-run-faq.md`
  （配置阶段失败行）· `projects/spi_spif_test/tests/COVERAGE.md`（本工程构建前提）。

## itest 命令未进 shell（2026-11-13 登记）

**184. 在干净提示符上发出 `itest summary` 却无命令文本回显、raw 字节数冻结 ⇒ 命令根本没进 shell（不是固件挂死、不需要重烧）；在干净提示符上重发同一条命令即可**（G-ITEST-CMD-NOT-ECHOED-NOOP，机制未定位）
- **形貌**：build91 `itest run all` → `itest run i3c` 之后，cpu1 最后一条串口输出在 17:38:01
  （末段为两个 `uart:~$` 提示符），脚本在**静默 5 s 后**（17:38:06）发 `itest summary`；
  此后 **180 s 内 raw 0 字节增长**（`raw_cpu1.log` 冻结在 67710 B），判 `summary MISSING`。
  raw 日志里**唯一**的 `itest summary` 文本是开机 banner 的
  `shell ready: 'itest list' / 'itest run' / 'itest run all' / 'itest summary'`（`:58`）——
  **不是命令 echo**。3.5 min 后新会话在原位重发**同一条命令**：立即回显并返回完整 summary
  **1551 B**（`summary2_cpu1.log` 首行即 `itest summary`）。
- **判据（双向）**：
  - **正例（本条）**：raw 日志中**没有该命令文本的 echo**（先排除开机 banner 的 `shell ready: …` 行），
    且 raw 字节数冻结、后续静默 ⇒ 命令未进 shell。**不要**判固件挂死、**不要**重烧、**不要**作废已跑结果。
  - **反例（防误报）**：① 命令文本**有** echo 而无结果 ⇒ 命令已进 shell，按普通执行/固件路径排查；
    ② 出现过 `TIMEOUT suite '<s>'` + `RESET REQUIRED` ⇒ 先按 **#181** deadline 锁存处理（那种形态
    shell 也不回显，但有明确锁存文本）；③ 命令**从未发出**（发送前已静默但日志里也没有该命令）不属本条。
- **处置**：在**干净提示符**上重发同一条命令（新会话亦可）。重发成功即数据补齐，已跑的
  `run all` / `i3c` 结果仍然有效；若重发仍无 echo，再核串口端口/会话（`qsh-debug`），仍不应先动固件。
- **归因边界**：**机制未定位**。发前已静默 5 s，排除"单纯 relay 未排空"；疑与命令收尾窗口 / 串口
  RX 时序有关，但无证据。本条只沉淀**判据与处置**，不写成已定位根因。
- **落点**：`qsh-test-run` §4.1（判读条）+ `ref-run-traps.md` + `ref-run-faq.md`（速查行）·
  `qsh-test-compare` §2（假 MISSING 判读）。证据
  `integrated/runs/2026-11-13-driver-build91/`（`raw_cpu1.log`、`events.log`、`summary2_cpu1.log`）。

## IOPMP 启用与探针（2026-11-13 登记）

**185. IOPMP 在规则表为空/未装载时被武装（`MD_CFG` 0x0→0x3）⇒ 对端 cpu2 被默认拒绝、控制通道失联，整批后续组全部 FAIL；规则表随启动装载时 `MD_CFG` 启动即为 0x3 且对端正常**（G-ITEST-IOPMP-ARM-KILLS-PEER，build100 实测 / build104 复核）
- **形貌（build100，故障轮）**：`itest run iopmp_probe` 在 control 阶段前写
  `IOPMP1 MD_CFG 0x00000000 -> 0x00000003`，随即 cpu2 失联：cpu2 控制读自身 RAM `rc=-116`、
  `peer not ready (hb=86 冻结, saw_ready=1)`（心跳 100 ms/次，86 ≈ 8.6 s，恰在武装时刻停住）、
  mbox ch9 `fifo full` ×1223、cpu2 串口 0 字节（发 CR 无回显）、无新 banner；随后 i3c/i2c 全部 FAIL
  （i3c 0/69、i2c 0/47，`peer session NOT opened`）。未尝试修复，原样保留现场。
- **形貌（build104，复核轮；`CONFIG_IOPMP_LINKEDSEMI=y` + DT 分区表：新增 qspi1 放行、移除 calc_sha）**：
  同一镜像 fresh boot，cpu2 正常 banner / `peer ready`；`itest summary` 为 flash 10/10、i2c 47/47、
  i3c 69/69、i2cf 19/19、iopmp 7/7 全部 PASS；`iopmp_probe` 武装前后 `MD_CFG = 0x3`，
  cpu2 控制读 `0x10000000` 放行（`0x00064197`），越权读 `0x100c0000` 被拒（`rc=-116`），
  随后 `cpu2 is back up`、`MD_CFG after = 0x13`（violation latched）。
- **判据（双向）**：正例 = 武装时刻 `MD_CFG 0x0 -> 0x3` + 对端心跳在此刻冻结 + 对端串口 0 字节 +
  后续所有依赖对端的组 `peer session NOT opened`。**反例（防误报）**：`MD_CFG` 在**启动时已是 0x3**
  （build104）而对端正常 ⇒ 不是"武装即死"；本条只在"武装时规则表为空/未装载、硬件按默认拒绝"时成立。
- **归因边界**：build100 的机制**未定位**（现场保留、未修复）；build104 只证明"规则表已装载时武装是安全的"，
  与"空表武装 ⇒ 默认拒绝"一致，但不足以断言唯一根因（也可能同时切断了共享控制通道）。不得写成"已在驱动层修复"。
- **落点**：`qsh-test-run` §5 `ref-run-traps.md`（`iopmp_probe` 预期 FATAL 条目旁）·
  证据 `tmp/itest_build/build100_verify/`、`tmp/itest_build/driver/session_build104/`。

**186. 打开 `CONFIG_IOPMP_LINKEDSEMI=y` 后启动日志没有任何 `iopmp:` 行；判"启动即使能"要用 `iopmp_probe` 的 `MD_CFG before = 0x00000003` + 实际拒绝**（G-IOPMP-INIT-NO-BOOTLOG，2026-11-13 实测）
- **形貌**：build104 的 cpu1 启动日志（`cpu1_phaseA.log`）无任何 `iopmp:` 行；同轮 6 份会话日志同样 0 命中。
- **机制**（只读核对）：`soc/linkedsemi/lsqsh/iopmp.c` 的 init 路径只在出错时 `DEV_ERR`，成功路径无 `LOG_INF`；
  `CONFIG_IOPMP_DEBUG_INIT_DUMP` 未开启 ⇒ 启动期不打印配置转储。
- **判据（双向）**：正例 = `grep -a "iopmp:" <boot log>` 无命中，且 `itest run iopmp_probe` 显示
  `iopmp1 MD_CFG before = 0x00000003`、越权读被拒 ⇒ 已启用。**反例**：出现 `DEV_ERR` 行 ⇒ 初始化出错，
  按错误处理；把"无日志"当"未启用"是误判。
- **处置**：不要为找启动证据改日志级别（会改变被测镜像）；用探针的 `MD_CFG before` + 实际拒绝作为启动使能的证据。
- **落点**：`qsh-test-run` `ref-run-traps.md` iopmp 条目 · `ref-run-faq.md`。

**187. `itest run iopmp_probe` 的组裁决口径分代：双核组时代控制器断言全 PASS 但组行固定 `INCOMPLETE 1/2`（peer target 被拒后 trap + 看门狗复位，回报不了结果）；build106 起改为 cpu1 单核组，实测 `PASS 1/1`**（G-IOPMP-PROBE-TARGET-MISSING-BY-DESIGN / 单核组化，2026-11-13 实测）
- **形貌（双核组时代，build104）**：cpu1 控制器行全 PASS（`MD_CFG before/armed = 0x00000003`、control 读放行、
  `cpu2 got no answer (rc=-116)`、`cpu2 is back up`、`IOPMP: cpu2 denied, cpu1 allowed -> PASS`、
  `TESTSUITE iopmp_probe_peer succeeded`），但组行 `[itest] ===== 'iopmp_probe' done -> INCOMPLETE =====`，
  `itest summary` 为 `iopmp_probe INCOMPLETE 1/2 cpu1=pass cpu2=missing`，明细
  `iopmp_probe_target INCOMPLETE reason=cpu2 result transport incomplete`。
- **build105 尝试（`dispatch=false` 仍 1/2）**：cpu2 的 `iopmp_probe_target::service_anchor` 确在组内跑过并
  `PASS (1/1)`（cpu2 串口可见），但结果表 `res_tbl` 是 cpu2 的普通 `.bss`，只在 cpu1 本地套件结束后由
  `itest_rsync_finish` 拉取；本地套件含越权读 ⇒ cpu2 看门狗复位、`.bss` 清零，cpu1 打印
  `cpu2 results are incomplete (collected=0 transport=0 identity=1 recv=0/0 unknown=0 dup=0 missing=1 reason=0)`
  ⇒ `done -> INCOMPLETE`。
  ⇒ 单改锚点调度方式不足以让双核组 PASS。
- **机制（双核组为何回不来）**：`iopmp_probe_target` 是 peer dispatch 钩子，触发一次被 IOPMP 拒绝的读
  ⇒ hart 必 trap + 看门狗复位，没有机会在复位前把结果落地；组裁决要求对端有完整结果 ⇒ 该组形态下恒 `INCOMPLETE 1/2`。
- **2026-11-13 build106 更新（口径变更）**：`iopmp_probe` 已改为 **cpu1 单核组**（cpu2 侧探针服务并入
  `cpu2/src/glue/iopmp_probe.c`，原 `test_iopmp_probe_target` 包删除）。实测：
  `itest list` = `iopmp_probe  cpu1  1 logical / 1 endpoint(s)  [manual]`（不再是 2/2）；
  `itest run iopmp_probe` = `PASS (1/1)` + `===== 'iopmp_probe' done -> PASS =====`（不再是 `INCOMPLETE 1/2`）。
  探测行完整：`MD_CFG before = 0x00000003`、control `cpu2 read 0x10000000 -> 0x00064197 (allowed, as expected)`、
  `cpu2 got no answer (rc=-116)`、`cpu2 is back up`、`MD_CFG after  = 0x00000013`（violation latched）、
  `IOPMP: cpu2 denied, cpu1 allowed -> PASS`。cpu2 行为不变（设计）：`Load access fault mtval=100c0000` +
  `not Halting system` → `reset_reason=9 (APP_IWDT_HART_RESET, watchdog)` → 重新 `[itest-cpu2] peer ready`；
  随后 `itest run i3c` 34+35=69/69，`itest summary` = `pass=18 fail=0 incomplete=0 not run=1` -> PASS。
- **判据（双向，现形貌 = 单核组）**：正例 = `itest list` 为 `iopmp_probe cpu1 1 logical / 1 endpoint(s)`，
  cpu1 控制器行全 PASS + `cpu2 is back up`，组行 `done -> PASS`。
  **反例（防误报）**：控制器断言失败 / 无 `cpu2 is back up` ⇒ 真失败，不套本条；若组行仍打
  `INCOMPLETE 1/2` ⇒ 该工程仍是双核组形态，按上面双核组口径判（不单独当探针失败），但**不要**据此
  认定当前基线"固定 1/2"；其它组的 `INCOMPLETE` 通常有真实缺项，不按设计豁免。
- **判读**：判 PASS 看 cpu1 控制器行 + `cpu2 is back up`；cpu2 被复位 + `reset_reason=9` + 重新 `peer ready`
  是设计内路径，不是故障。**不要**把它当"探针失败"，也不要为双核组补 target 回报。
- **落点**：`qsh-test-run` `ref-run-traps.md`（`iopmp_probe` 条目）+ `ref-run-faq.md` · `qsh-test-compare` §2 / §4.1 iopmp 判读。

## itest remote-only 组完成标记（2026-11-13 登记）

**188. remote-only 组（如 `i2cf`）在 cpu1 只打 `[itest] ===== cpu2 <组>: PASS =====`，不会打 `===== '<组>' done ->`；采集脚本若等后者会静默等满超时**（G-ITEST-REMOTE-ONLY-DONE-TOKEN，2026-11-13 实测）
- **形貌**（build104）：`itest run i2cf` 后 cpu1 日志只有 `[itest] ===== cpu2 i2cf: PASS =====`
  （`cpu1_phaseA.log:577`），没有 `===== 'i2cf' done ->`；cpu2 侧才有
  `[itest-cpu2] ===== 'i2cf' done -> PASS =====`（`cpu2_phaseA.log:628`）。采集脚本按 `done ->`
  等待（`session.py` 对 i2cf 的超时设为 240 s），`session.out` 在发出该命令后**没有 RETURN 行**
  ⇒ 等待未解决，期间该组其实已 PASS。
- **机制**：remote-only 组整组在对端执行，本核只在中继后打印最终裁决横幅
  （`===== cpu2 <组>: PASS =====`）；`done ->` 是**本地执行组**的收尾标记，remote-only 组不在本核产生。
- **判据（双向）**：正例 = 本核有 `===== cpu2 <组>: <PASS|FAIL> =====` 且无 `===== '<组>' done ->`，
  对端日志有 `[itest-cpu2] ... done ->`。**反例（防误报）**：本地执行组（flash / i2c / i3c / iopmp）
  **会**打 `done ->`，缺它才是异常。
- **处置**：采集脚本的完成条件对 remote-only 组改为匹配 `===== cpu2 <组>: (PASS|FAIL) =====`
  （或同时接受两种 token）；判完成前先确认该组是本地还是 remote-only。
- **落点**：`qsh-test-run` `ref-run-traps.md` + `ref-run-faq.md` 完成判据条目旁。

## itest 组选择与结果聚合（2026-11-13 登记）

**189. `itest run <名>` 只接受父组 `selection_id`；传套件名 / 包名 / 逻辑 case 名一律 `NOT AVAILABLE`、一帧都不发**（G-ITEST-SUITE-NAME-NOT-SELECTOR，2026-11-13 实测）
- **形貌**：同一镜像上 `itest run ecc` / `itest run rsa` / `itest run mbedtls_thread_safety` 均只回
  `[itest] <名>: NOT AVAILABLE (not a parent selection_id in this image)`，随即回提示符，
  **没有任何 `Running TESTSUITE` / `START -` 行**（零帧发送）。这三个名字恰是 `mbedtls` 组内的套件，
  但 `itest list` 的 selection_id 只有 `mbedtls` / `otbn_deleg` / `perf` / `uart` / `otbn` /
  `otbn_selftest`（另有 `not enabled in this image: crypto_api`）。
- **机制**：`apps/itest/framework/core/itest_shell.c:50-88` 的 `cmd_run`：无参 = 本核整批、`all` = 双核整批，
  其余名字走 `itest_logic_group_by_name()` **精确**匹配父组；未命中按 `itest_logic_name_state()` 打
  `NOT ENABLED` / `NOT AVAILABLE` 并 `return -ENOENT`。源码注释明写不向对核转发任何尝试，
  且组内**没有**"只跑某一个套件"的次级入口 —— 命中即整组一起跑。
- **判据（双向）**：正例 = 回 `NOT AVAILABLE (not a parent selection_id in this image)`（或 `NOT ENABLED`），
  该名字**不在** `itest list` 的父组行里，且串口无任何套件启动行。**反例（防误报）**：名字在 `itest list`
  里且确实开跑 ⇒ 不是本条；`group '<x>' done: suites=0 pass=0 fail=0 -> PASS` 是"名在但没编进镜像"的
  **零覆盖假 PASS**（G-ITEST-GROUP-VACUOUS-PASS / `qsh-test-run` §5），也不是本条。
- **处置**：要验证组内某套件，跑父组（如 `itest run mbedtls`），再从两核的逐项 `START -` /
  `PASS -` / `[itest] <suite> PASS (n/n)` 行取该套件结果；任务书按套件名给命令时，先按 `itest list`
  核 selection_id 清单。**`NOT AVAILABLE` 是命令被拒，不是用例失败**，不得计入 fail 或"未覆盖"。
- **落点**：`qsh-test-run` `ref-run-traps.md` + `ref-run-faq.md` · `apps/itest/TEST-GUIDE.md` §4。

**190. 双核组两侧套件逐项全 PASS，cpu1 `itest summary` 仍把大量 logical 标 `INCOMPLETE reason=missing result`（`cpu1=pass cpu2=pass`）；组判定不可当逐项证据**（G-ITEST-PEER-RESULT-NOT-AGGREGATED，2026-11-13 实测，根因未定位）
- **形貌**（`itest run mbedtls`）：cpu1 六个套件全 PASS（`cipher 19/19`、`ecc 3/3`、`hash 7/7`、
  `mbedtls_thread_safety 1/1`、`robustness 12/12`、`rsa 4/4`）；cpu2 八个套件中七个 succeeded、
  `rsa` 4/5（`rsa4096_modexp` FAIL），收尾 `resync sent 53 case(s) pass=52 fail=1`。
  随后 `itest summary` = `mbedtls FAIL 52/99 cpu1=pass cpu2=fail`：除 `rsa/rsa4096_modexp` 判 FAIL
  （assertion failed）外，**其余 46 项全 `INCOMPLETE reason=missing result`**（含 `hash` / `cipher` /
  `ecc` / `robustness` 与 `mbedtls_thread_safety`），只有 52 项落了结果。
  `itest run otbn_deleg` 同形：两核各 `PASS (25/25)`、cpu2 `resync sent 25 case(s) pass=25`，
  summary 仍是 `INCOMPLETE 25/50 cpu1=pass cpu2=pass`，25 项 missing。
- **机制（未定位）**：组裁决按 logical catalog 逐项对账，`missing result` 表示本地 casecap / 结果表里
  **没有该 logical 的记录**。两侧套件逐项全 PASS 只证明 ztest 层跑了并通过，**不证明回传表的每一项都落了记录**。
  可疑点是 catalog→logical 映射或 cpu2 casecap 只回传了部分项（未证实），登记为 itest 框架侧待查，**不是驱动问题**。
- **判据（双向）**：正例 = 同一组**两侧**都有逐项 `START/PASS`（或 `[itest] <suite> PASS (n/n)`）且无 FAIL，
  而 summary 出现成片的 `INCOMPLETE reason=missing result`，组比率明显低于两侧实际项数（52/99、25/50），
  组行写 `cpu1=pass cpu2=pass`。**反例（防误报）**：缺项在**任一侧**没有逐项证据 ⇒ 真缺结果；
  summary 给的是 FAIL 或具体 reason ⇒ 真失败；`cpu2=missing` / `peer session NOT opened` ⇒ 对端无会话
  （**#188** / **#150**），都不按本条归因。
- **判读纪律**：组判定（FAIL / INCOMPLETE 及比率）**不能当逐项证据**。报告必须**同时**给"逐项行"与
  "summary"两栏，并逐条标注哪些 INCOMPLETE 属聚合缺口、哪些是真实缺项。不得因 summary INCOMPLETE
  把已 PASS 的项写成失败，也不得因两侧逐项全 PASS 把组判成 PASS —— 两个口径并列，不互相顶替。
- **落点**：`qsh-test-run` `ref-run-traps.md` + `ref-run-faq.md` · `qsh-test-compare` §2 ·
  `apps/itest/TEST-GUIDE.md` §4「判定口径」。证据 `tmp/itest_build/crypto/session_merged_20261113/`
  （`run3_mbedtls_cpu*.log`、`run3_summary_after_mbedtls.log`、`run3_otbn_deleg_cpu*.log`、
  `run3_summary_after_otbn_deleg.log`）。

## TRNG 熵源 pipe 阻塞（2026-11-13 登记）

**191. `perf_trng::trng1_throughput` 静默永久阻塞在 `k_pipe_get(..., K_FOREVER)`（不是 fatal）⇒ 240 s 套件 deadline 锁存**（G-ITEST-TRNG1-PIPE-HANG-SILENT，2026-11-13 实测）
- **形貌**：`itest run perf` 跑到 `perf_trng` 的 `trng1_throughput` 后**无断言、无异常转储**，
  240 s 后打 `TIMEOUT suite 'perf_trng' exceeded 240000 ms` + `RESET REQUIRED`（锁存处置见 **#181**）。
  GDB 停机态：`pc = arch_cpu_idle+12`、`mcause = 0x8000000b`（bit31=1 = **M 外部中断，不是异常**）、
  `mtval = 0`、current = `idle`；线程 `trng1_throughput` `state=0x2`（K_PENDING）、
  `pended_on = trng_ls_data0+24`（即 `data->pool` 的 pipe 等待队列），栈回溯
  `pipe_get_internal+650 → z_sched_wait+12 → z_swap`。上一轮同 case 的 `z_riscv_fatal_error_csf` 本轮**未复现**。
- **机制（只读核对）**：`zephyr/drivers/entropy/entropy_ls_trng.c:149` 的 `ls_trng_get_entropy()`
  在 `while (copied < len)` 里 `k_pipe_get(&data->pool, ..., 1, K_FOREVER)`（配套 `trng_irq_enable()`）；
  ISR 只在产生数据时补 pipe。pipe 无新数据且 ISR 不再补充 ⇒ 线程永久 pending、不 panic。
- **判据（双向）**：正例 = 无 FATAL / 无断言、cpu1 静默，GDB 显示 PC 在 idle 路径、目标线程 K_PENDING、
  `pended_on` 指向该驱动 data 偏移、栈回溯落在 `pipe_get_internal`。**反例（防误报）**：有
  `ZEPHYR FATAL ERROR` / `mcause` 无 bit31（真异常）/ 线程 state 非 pending ⇒ 按真异常排查，不套本条。
  另与 **#181** 区分：`TIMEOUT suite` + `RESET REQUIRED` 是 deadline 锁存**该怎么处置**；本条解释的是
  **为什么会等满 240 s** —— 阻塞点在驱动 pipe，不在 itest 监督线程。
- **处置**：本轮只登记、不改驱动。复现时先 GDB 取 `pended_on` + 栈再定性；**不要把 deadline 调大当解法**
  （只会更久锁存）。判"TRNG 挂了"看线程态，不要看串口最后一条 perf 数值。
- **落点**：`qsh-test-run` `ref-run-traps.md` + `ref-run-faq.md` · `projects/perf_test/tests/COVERAGE.md`
  （驱动/模块细节）。证据 `tmp/itest_build/crypto/session_merged_20261113/`
  （`run3_perf_cpu1.log`、`gdb_hang_capture2..5.txt`）。

## 平铺包 conf 覆盖平台配置（2026-11-16 登记）

**192. 搬核后的平铺包 `conf/` 在 `prj.conf` 之后加载：包内遗留的 `..._OTBN_DELEGATION_SERVER=n` / `_CLIENT=n` 静默关掉平台 `=y`，依赖它的 `..._OTBN_RSA_MBOX` 在 `.config` 里连行都不出现**（G-ITEST-PACK-CONF-OVERRIDES-PLATFORM，2026-11-16 审计）
- **形貌**：`apps/itest/crypto_test/cpu1/src/test_otbn/conf/otbn_cpu1_otbn_test.conf` 从旧单核工程原样搬入，
  仍写死 `CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_SERVER=n` 与 `_CLIENT=n`；同核 `prj.conf` 在 OTBN
  归属调整后写 `..._DELEGATION_SERVER=y`（2026-11-16：OTBN 归 cpu1、cpu2 走代理）。构建 rc=0、无该符号
  相关告警，但生成的 `.config` 里该键为 `n`；`CONFIG_MBEDTLS_LINKEDSEMI_OTBN_RSA_MBOX`
  （`zephyr/soc/linkedsemi/lsqsh/otbn/Kconfig.mbedtls:141` 依赖
  `LS_OTBN_DELEGATION_CLIENT || LS_OTBN_DELEGATION_SERVER`）**整行不出现**。后果：delegation 的
  RSA/ECDSA 通路静默不编入，只有上板跑 crypto/otbn_deleg 才暴露。
- **机制**：`apps/itest/framework/cmake/itest_app.cmake` 把包声明的 conf 接到 `EXTRA_CONF_FILE`，平台
  `prj.conf` 是 `CONF_FILE`；Zephyr 加载序 `CONF_FILE → EXTRA_CONF_FILE`，冲突键**后者覆盖前者**
  （该文件 197-200 行注释即写明"平台基线 + 包追加"），且把已定义 bool 从 y 改 n **不产生告警**。
  搬包时只审源码/overlay、不审 `conf/`，旧核的 role 设定就被带进新核。
- **判据（双向）**：正例 = 同一个 `CONFIG_*` 同时出现在包 `conf/*.conf` 与**目标核** `cpuN/prj.conf`，
  包值 `n`（含 `# CONFIG_X is not set`）、prj 值 `y` ⇒ `.config` 为 n。**反例（防误报）**：包 conf 只给
  prj 未声明的键赋值（通常为追加；若值是 `=n`，本条静态判据看不到，需另查构建 `.config`）、或两处
  不同键 ⇒ 不是本条；数值型覆盖（如 `CONFIG_ZTEST_STACK_SIZE` 8192→16384）属有意覆盖，只作复核提示、
  不判 FAIL。
- **处置**：2026-11-16 已删除该包的两条 role 开关，改由目标核 `prj.conf` 决定。同批核 `suite.yaml`
  头部与 `description` 的旧核叙述（`# otbn（crypto_test / cpu2）`、"全部使用都在 cpu2"，与实际
  `core: primary` = cpu1 不符）。**搬核 checklist**：`suite.yaml` 的 `conf:`/`overlay:` 逐文件看 +
  包 conf 里每个与目标核 `prj.conf` **同键**的行逐条对值。
- **落点**：`qsh-test-gen` §1.9 第 10 条 · `qsh-test-validate` §1.11 第 8 条（正反自测：现树 0 FAIL /
  1 WARN；恢复旧行 ⇒ 2 FAIL，`# ... is not set` 写法同样命中）。

## 采集端 reader 中断（2026-11-16 登记）

**193. 采集脚本的 reader 线程在读异常时 `break` 静默退出 ⇒ 长窗口只采到命令回显与组横幅，形似"板子无输出"，实际固件仍在跑**（G-ITEST-CAPTURE-READER-DIES-MIDRUN，2026-11-16）
- **形貌**：mbedtls 高输出组跑满 600 s 采集窗，切片仅 **54 B**（命令回显 + 组横幅），raw 长度
  数分钟不增长，主线程照常等满超时并把 54 B 当"本轮全部输出"落盘；而**另开一个只读串口探针**
  立即读到 `START - sm4_ecb` ⇒ 板子一直在输出。
- **机制**：reader 循环以 `except Exception: break` 收尾，任一瞬态读异常（USB 重新枚举、
  驱动 overrun）都让线程**无声退出**；主线程只看到 `text()`/`raw` 冻结，没有错误信号。
  与 **#97**（gdb stdout 未排空）的区别：那条是 gdb 管道被写满、RAM 结果仍对、只丢尾部；
  本条是串口 reader 中途死亡、**切片从断点起整段缺失**，且新开探针能读到后续数据。
- **判据（双向）**：正例 = 切片只有回显 + 组横幅、raw 字节数冻结，但新开的只读探针能读到
  **更多**字节 ⇒ reader 已死。反例 = 新探针同样 0 字节（再按 `qsh-debug` 查固件/连接）；
  或切片里已有 PASS/FAIL/收尾行、只是尾部缺几行 ⇒ 先按 #97 查 gdb 管道。
- **处置**：reader 读异常必须 `close + reopen` 重连并**打印错误**后继续，禁止静默 `break`；
  报告只能写"该段证据丢失"，不得写成"板子无输出/固件挂死"。模板要求见 `qsh-test-gen` §1.5。
- **现状（2026-11-18，O-58 已结）**：24 份 `dbg_run.py` + `common/acquire.py` 模块级
  `reader()`（`run_test.py` 实际采集路径）与 `SerialCapture` 4 种 mode + `vrfy_run.py` +
  `run_precheck.py` + `app_iwdg_cpu2_test` 自带 `Capture` 均已改为「打印 + `close()` +
  `ser.open()` 原参数重连 + 0.5s 起退避（上限 5s）重试到 stop」；离线假串口仿真 5 分支 +
  上板单 case 冒烟通过。新增采集脚本请沿用该写法。
- **落点**：`qsh-test-run` §3 第 13 条 + `ref-run-traps.md` + `ref-run-faq.md` · `qsh-test-gen` §1.5
  （`ref-gen-build-load.md`）。

## 双核共享加密计算引擎（2026-11-16 登记）

**194. 两核同时开 mbedtls 硬件 SM4/AES ALT ⇒ 抢同一个 calc 引擎，一核 `HAL_SM4_KeyExpansion` 轮询 `INTR_RAW.KEY_END` 永不置位，整组 600 s 静默卡死**（G-ITEST-DUAL-CORE-SHARED-SM4-HANG，2026-11-16）
- **形貌**：crypto_test 双核 `mbedtls` 组同跑，cpu1 侧由 `test_perf/conf/perf.conf`（包 conf 全局生效）
  也带入了 `CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT=y`；卡死现场 GDB `PC=HAL_SM4_KeyExpansion+18`、
  `mcause=0x88000007`，无 FATAL、无超时日志。
- **机制**：AES/SM4 calc 引擎是**单一物理块**，硬件归属 = cpu2；两核同时使能硬件 ALT 时，
  非 owner 核的 key expansion 等不到完成位而永久轮询（硬件不上报"被另一核占用"）。
  属 `debug-knowledge` mcu `cross-core-shared-peripheral-single-owner.md` 的第三种形貌
  （DT 节点可以两核都 okay，开关是 mbedtls ALT，不是 DT `status`）。
- **判据（双向）**：正例 = 同一 app 两个核的生效配置里 `MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT`
  或 `MBEDTLS_CIPHER_AES_LINKEDSEMI` 同时为 `y`，且卡在有硬件 SM4/AES 的组。反例 = 仅
  owner 核（cpu2）为 `y`、另一核为 `n`（现树 cpu1 `prj.conf` 与 `perf.conf` 均 `n`）⇒ 不命中；
  纯软件 AES/SM4 组卡死不是本条。
- **处置**：硬件 AES/SM4 只归 cpu2；cpu1 侧所有会加载的 conf（`prj.conf`、`test_perf/conf/perf.conf`、
  `test_otbn/conf/otbn_*_test.conf`）都不得出现 `=y`（包 `conf/` 在平台 `prj.conf` 之后加载）。
  现状：cpu1 `prj.conf` 两键 `n`、`perf.conf` 两键 `n`、`otbn_cpu1_otbn_test.conf` 的 AES `=n`
  （SM4 未显式写 ⇒ 继承平台的 `n`）。静态检查见 `qsh-test-validate` §1.3。
- **落点**：`qsh-test-validate` §1.3（硬件引擎单核归属）· `apps/itest/crypto_test/OTBN-DISTRIBUTION.md`
  §5 第 5 条（本模块归属/数据）· `debug-knowledge` mcu `cross-core-shared-peripheral-single-owner.md`。

## CMake 宏的 ARGC（2026-11-16 登记）

**195. CMake **宏**内 `if(ARGC GREATER N)` 不可靠 ⇒ 旧写法下 `itest_app.cmake` 的 `--packs` 从未被传入，生成器回退读 `packs.cmake` 文本；应用目录一改名就静默丢 `_dual` 栏**（G-CMAKE-MACRO-ARGC-FALSE + G-ITEST-APPID-COUPLING-DROPS-DUAL，2026-11-16 合并登记）
- **形貌**：把 `driver_test` 复制成别名目录（如 `_var_trim`）后构建/`--check`，`_dual` 栏里的
  i2c / i3c / mbox 两半全丢；表现为某包 conf 未进、`PINCTRL_DT_DEV_CONFIG_DECLARE` 未定义等到
  编译错误，但 configure 阶段不报缺包。
- **机制**：`itest_app_configure` 等三处是 **CMake macro**，其 `if(ARGC GREATER 2)` 在宏内
  不成立（`message("${ARGC}")` 打印 5，同一宏内条件判假；`${ARGN}` 正常）。⇒ 旧写法下
  `--packs` 从未传给生成器；`_packs_from_cmake()` 回退按 `<APPID>_PACKS` 前缀读文本，别名目录下
  前缀不存在，旧实现退回"第一个 `*_PACKS`"，而 `_dual` 是按 `want+"_dual"` 取的 ⇒ 静默只剩单核栏。
  **现状态**：三处已改 `${ARGN}` 判空、生成器前缀不匹配即明确报错；搬迁/复制时勿回退到 `ARGC`
  或"退回第一个 `*_PACKS`"。
- **判据（双向）**：正例 = 同一函数体分别写成 function / macro，在 `configure` 里传 3 个参数，
  function 判真、macro 判假（隔离实测）；或 `message("${ARGC}")` 打印值 > N 而条件为假。
  反例 = 真的未给参数（`${ARGN}` 为空）⇒ 两者都判假，属正常。修后复验 = 生成计划里
  `_dual` 的 selection_id 两半都在（`--check`/table 可见），不再靠"编译报错才暴露"。
- **处置**：宏内一律用 `if(NOT "${ARGN}" STREQUAL "")`，禁用 `ARGC`；生成器在前缀不匹配时
  **明确报错**，不退回其它 `*_PACKS`；复制 app 目录改名时 `packs.cmake` 的变量前缀必须同步改
  （`<APP 大写+下划线>_PACKS`），`_dual` 行写**字面** selection_id（文本回读不展开 `${...}`）。
- **落点**：`debug-knowledge` common `cmake-macro-argc-unreliable.md`（通用招式）·
  `qsh-test-gen` §1.9 第 11 条 · `qsh-test-validate` §1.11 第 9 条。

## itest 选择面语义（2026-11-16 登记）

**196. `selection_id` 是"全有或全无"的逻辑组：把共享该 id 的包拆到两核单核栏 ⇒ 构建期权威表 FATAL；双核不对称启用当前不受支持**（G-ITEST-SELECTION-ID-ALL-OR-NOTHING，2026-11-16）
- **形貌**：把 `i2c` 从 `_dual` 删掉、只在 cpu1 单核栏加 `i2c_pure_controller`（cpu2 不加），
  生成器仍按 selection_id 把 `i2c_pure_target` 装进 cpu2 计划（`tests[i2c]=true`），而 cpu2 的
  CMakeLists 只编本核列表 ⇒ 构建期权威表 FATAL「声明里的源码没有编译条目：
  `.../test_i2c_pure_target/i2c_pure_target.c`（它没有真正参与编译，权威表不能凭声明生成）」。
  只建 cpu1 时，对核 i2c 的 24 行又按候选（0x10）静态枚举进 cpu1 catalog。
- **机制**：`tests` 的键是 **selection_id**（逻辑测试），一个 selection_id 由 controller/target/
  helper 多个包组成、布尔值对两核同时生效；`_dual` 展开要求"恰好命中 cpu1/cpu2 各一个包"。
  单核栏的包本是另一类语义，混入共享 id 的某一半即破坏该不变量。
- **判据（双向）**：正例 = 同一 selection_id 的包两侧 `suite.yaml` 都有、但只有一侧进了该核
  编译清单 ⇒ 构建/权威表 FATAL。反例 = 一个只在本核存在、且有自己的 selection_id 的包
  （如 `uart`、`iopmp_probe`）⇒ 不命中；`_dual` 行两半齐全 ⇒ 不命中。
- **处置**：要"只在一核跑某半"，不要拆 `_dual`：要么保留两半（另一侧 `skip()` 占位），
  要么**整组移出** `_dual` 并为单核测试新建独立 `selection_id`/`core`。真不对称需改框架。
- **落点**：`qsh-test-gen` §1.9 第 12 条 · `qsh-test-validate` §1.11（注明静态门不覆盖此项）。

## 烧录产物按核选择（2026-11-16 登记）

**197. 2os 烧录 cpu2 误用 `zephyr_flash_bram_xip_*_cpu2.bin` ⇒ 装载 stub 落在 cpu1 XIP SRAM 内，覆盖 cpu1 RAM，表现为两段 bootrom 序列 + `boot_cpu2: address:` 打印中途截断 + cpu2 串口 0 字节**（G-ITEST-CPU2-WRONG-ARTIFACT-BRAM-XIP，2026-11-16 人制止并纠正）
- **形貌**：cpu1 控制台出现**两段 BOOTROM 序列**，`boot_cpu2: address:` 在打印中途被截断，
  第二次启动停在 `[itest] cpu1 image` 之后，无 `boot_peer` / `peer READY`，cpu2 串口 **0 字节**。
- **机制**：同目录下并存 `zephyr_flash_*.bin` 与 `zephyr_flash_bram_xip_*.bin`；后者带装载 stub，
  `exe_addr = 0x10124000`，落在 cpu1 XIP 的 SRAM 区 `0x10100000–0x10140000` 内；
  `boot_cpu2()` 拷贝 cpu2 镜像时**覆盖 cpu1 自己的 RAM**。属 #162/#164 同族，
  但根因不是构建选项而是**按产物名选镜像**这一步没进烧录前检查。
- **判据（双向）**：正例 = cpu2 产物为 `*_bram_xip_*`、读出的 stub `exe_addr` 与
  `0x10100000–0x10140000` **相交** ⇒ 命中；反例 = 非 bram 的 `zephyr_flash_*_cpu2.bin`
  （入口 `0x10000000`）在窗口外 ⇒ 同一引导流程正常。**区间相交**是判据，文件名只是线索。
- **处置**：**2os 标准/XIP 组合** = cpu1 用 `zephyr_flash_bram_xip_*.bin@0x08000000`、
  cpu2 用**非 bram** `zephyr_flash_*.bin@0x08100000`，两 bin **一次会话**擦/写/校验/复位启动
  （`apps/itest/TEST-GUIDE.md` §3 为权威）。烧录前逐核核对产物名；修复轮 = erase 0 +
  verify + reset-and-run，实测启动一次通过（banner + peer READY + inventory 76）。
- **落点**：`qsh-test-run` §8 + `ref-xip-flash.md` + `ref-run-faq.md` · `qsh-test-gen` §1.5
  （烧录命令按核核对产物名）。

## 共享模块树里的预处理损坏（2026-11-17 登记）

**198. 共享模块里被改空的 `#if defined( )` 让所有编译该文件的工程在同一行失败，报 `operator "defined" requires an identifier`；补回原标识符不改变预处理走向**（G-SHARED-TREE-EMPTY-DEFINED-PREPROC，2026-11-17 实测）
- **形貌**：`perf_test` 构建失败，报错落在 `modules/crypto/mbedtls/library/sha256_alt.c:842`
  （`error: operator "defined" requires an identifier`），而该行源码是 `#if defined( )`；
  本轮并未改过这个文件，形似"本次新增的文件编不过"。
- **机制**：`defined` 之后必须跟标识符，空括号在**预处理阶段**即报错，**与该宏是否定义无关**
  ⇒ 只要该 TU 被编译就必炸。故凡开硬件 SHA/SM3 ALT（编译 `sha256_alt.c`）的工程**同点必现**，
  与具体工程的 conf 无关。损坏来自共享模块仓里的**未提交改动**
  （`modules/crypto/mbedtls` HEAD `466d21264` 该行正确，`git -C … diff` 可见）。
- **修复的语义**：该宏在本树内**只有文件上方一处被注释掉的 `#define`**
  （`// #define CONFIG_SHA224_SHA256_SM3_DMA1`），Kconfig 与其它源码/conf 均无该符号
  ⇒ `defined(...)` 恒为 0、`#else` 分支（`dmac2`）本来就在生效。**补回标识符 = 语义不变**；
  反过来"为了消掉报错而把该宏定义成 `y`"会把 DMA 通道切到 `dmac1`，属行为变更。
- **判据（双向）**：正例 = 构建日志出现上述文案 + `grep -nE '^#if defined\(\s*\)' <报错文件>` 命中
  + 该文件在**本工程的 `compile_commands.json` 里有条目**（证明是本工程编到它才炸）。
  反例 = 报错行括号内标识符完整（不命中本形态，按 #115 继续查）；或该文件根本不在本工程编译清单里
  （报错另有来源）。**来源核对不算判据**：`git -C <模块仓> diff -- <文件>` 显示该行 = 未提交改动；
  diff 为空而该行仍为空括号 ⇒ 损坏已进 HEAD（`git log -S'defined( )'` 定位），修法相同、勿当成"文件没问题"。
- **处置**：按 HEAD 原文补回标识符即可（`git show HEAD:<path> | sed -n '<行>p'` 取原样，或
  `git checkout -- <file>`），**不做其它改动、不加 Kconfig 开关**。实测恢复后双核构建通过、
  `case_default` 34 + 11 全 PASS。**报错文件不在本轮写域**时一律先按 **#115** 核对
  `git -C <模块仓> diff`，别按"自己的改动引发回归"排查。
- **落点**：`qsh-test-run` §2（构建失败条目）+ `ref-run-faq.md` · 通用纪律见 KNOWN_ISSUES **#115**。

## 平铺包 overlay 被平台 overlay 冲回 disabled（2026-11-18 登记）

**199. 平铺包的 `status="okay"` 被后加载的平台 `app.overlay` 冲回 `disabled`；残留的包属性造成“只改了半个”的错觉，下游连锁到 Kconfig 降级 + 驱动头路径缺失**（G-ITEST-PACK-OVERLAY-CLOBBERED-BY-APP-OVERLAY，2026-11-18 实测）
- **形貌**：包 overlay 设 `&spif3 { cmd-* …; status="okay"; }`，最终 `<build>/zephyr/zephyr.dts` 里
  该节点是 `status="disabled"`，却带着包 overlay 的 `cmd-*` 属性；随后 `DT_HAS_..._ENABLED=n`、
  `CONFIG_SPI_FILTER_LINKEDSEMI` 从 `=y` 被降成 `n`（Kconfig warning 明示）、pfr 的
  `drivers/pfr/spi/` include 目录没进、`#include <spi_filter.h>` 在 generate 预处理阶段失败。
- **机制**：`cpuN/CMakeLists.txt` 在 `itest_app_configure` 追加包 overlay **之后**再
  `list(APPEND EXTRA_DTC_OVERLAY_FILE …/app.overlay)`；`app.overlay` 顶层 include 的 pfr dtsi
  是目标节点的**完整定义**（`status="disabled"`）⇒ 整体覆盖 status，而 dtsi 未定义 `cmd-*`
  ⇒ 那些属性保留。与 G-ITEST-PFR-DTS-STATUS-RESET 同族（顺序即裁定顺序），区别是
  **包 overlay 并不在整条 `EXTRA_DTC_OVERLAY_FILE` 的最后**。
- **判据（双向）**：正例 = 最终 `zephyr.dts` 目标节点 `status="disabled"` 且带只在包 overlay
  出现的属性（`cmd-*` / `spi` / `cs-gpios` / `pinctrl-*`）；构建日志有
  `… was assigned the value 'y' but got the value 'n'` 指向该 DT 派生开关。
  反例 = 节点 `status="okay"` 且属性齐全（实测现树 `crypto_test/cpu2` 已显式重开 spif3/spif4：
  `zephyr.dts` okay、`.config` `CONFIG_SPI_FILTER_LINKEDSEMI=y`）⇒ 不命中。
- **处置**（三选一，优先第一条）：① **不要把 `app.overlay` 显式 append 进 `EXTRA_DTC_OVERLAY_FILE`** ——
  Zephyr 会自动发现应用目录下的 `app.overlay` 并放入 `DTC_OVERLAY_FILE`，它先于
  `EXTRA_DTC_OVERLAY_FILE`（包 overlay）处理 ⇒ 包 overlay 的 status 胜出（driver_test 两核即此写法）；
  ② 若必须显式追加，就在平台层 include 之后重述 `&node { status="okay"; };`（crypto_test/cpu2 的补偿写法）；
  ③ 把 dtsi 的完整节点定义改成片段（只留属性，status 由项目定）。
  **别只核“包 overlay 排在本包若干 overlay 的最后”** —— 平台追加的还在后面。
- **落点**：`qsh-test-gen` §1.9 第 13 条 · `qsh-test-gen` `ref-gen-board-overlays.md` §1.8 第 4 条 ·
  `qsh-test-validate` §2（构建后核 `zephyr.dts` + Kconfig warning）· 同族 #81-#83。

## 构建校验窗口内的并发改源（2026-11-18 登记）

**200. 只做构建验证期间源码可被并发修正 ⇒ 先启动的构建产出旧符号；判据 = 收到的修正描述与 `nm` 实际符号不符**（G-BUILD-VS-CONCURRENT-SOURCE-EDIT，2026-11-18 实测）
- **形貌**：任务只要求“构建验证”，构建启动后另一会话把 qspi 用例名去掉双前缀
  （`stg_stg_*` → `stg_*`、`calib_calib_*` → `calib_*`，共 34 条）；先启动的构建 ELF 里仍是旧名，
  `nm` 与收到的修正描述对不上，容易误判成“改名没生效”或“任务书描述有误”。
- **机制**：与 G-BUILD-VERIFY-SOURCE-CHURN / G-CONCURRENT-SOURCE-EDIT-MIDRUN 同族 ——
  构建开始即固定输入快照，构建期间改源不改已产出物。区别是本条用**符号表**（而非 md5 / 文件清单）
  暴露出来。
- **判据（双向）**：正例 = 修正描述（如“用例已去前缀为 `stg_*`”）与
  `nm <elf> | grep <前缀>` 不符，且目标源 mtime 晚于构建启动时间。反例 = 描述与 `nm` 逐名一致
  （实测现树源 `grep stg_stg_` 0 命中、现有 ELF `nm | grep -c stg_stg_` = 0 且符号为
  `qspi_flash_{stg,calib}_*`）⇒ 不命中；源 mtime 早于构建开始 ⇒ 差异另有来源。
- **处置**：以 `-p always` 重编并**重取 nm** 再下结论，勿据首次构建的符号表收兵，也勿把
  “符号没变”当成改名失败。构建窗口的完整判据（开建前 `git status` / 前后源 md5 / 收尾
  `ninja -n` = `no work to do.`）见 `qsh-test-run` §1 第 16 条。
- **落点**：`qsh-test-validate` §2「并发构建检查」补源改动面 · `qsh-test-run` §1 第 16 条 +
  `ref-run-preflight-traps.md` + §2（构建产物是快照）。

## spif 的 cyclic DMA 占住 dmac1 通道（2026-11-18 登记）

**201. `spif1/spif2` 的 cyclic DMA 只有 start 没有 stop ⇒ 跑过 `spi_spif` 后 `dmac1 ch0/ch1` 永久停在 `DW_DMA_ACTIVE`，再跑 `dma` 组失败**（G-DMA-CHANNEL-LEAKED-BY-SPIF，prot feedback §2.4 D，2026-11-18 实板上报）
- **形貌**：先跑 `spi_spif`（或任何把 spif 切到 master/cyclic 的用例），再跑 `dma`；`dma_config`/`dma_start` 失败或完成回调不来。反过来先 dma 后 spi 则不复现 —— `itest run all` 的组顺序恰好掩盖了它。
- **机制**：`dmac1` 的 ch0/ch1 在 DT 里归 `spif1/spif2`；`spi_filter` 的 cyclic DMA 退出路径没有 `dma_stop`，通道保持 active；后续测试再配置同一通道即失败。
- **判据（双向）**：正例 = 组顺序 `spi_spif → dma` 必失败、`dma → spi_spif → dma` 的第二次 dma 失败；反例 = 单跑 `dma` 通过；或换 ch2/ch3 后 `test_dma_lli_chain` 失败（说明不是通道号问题，而是通道占用）。
- **处置**：`dma_test` 的 suite setup 里**无条件** `dma_stop(dma_dev, 0)` / `dma_stop(dma_dev, 1)` 回收（空闲通道是 no-op）；不要为绕开而换通道（ch2/ch3 会让 LLI 链用例失败）。回调只认 `id==0 || id==1`。
- **落点**：`apps/itest/driver_test/cpu2/src/test_dma/dma_test.c`（setup + 回调）· prot feedback §2.4 D。

## 平铺包的核声明与编译栏是两套真值源（2026-11-19 登记）

**202. `suite.yaml` 的 `core:` 与 `packs.cmake` 的本核栏各管一段、互不校验 ⇒ 包声明了本核清单里没有的核时，生成器仍按声明实例化，构建期权威表 FATAL「声明里的源码没有编译条目」，包 conf 也一并被带进那个核**（G-ITEST-PACK-CORE-DECLARED-VS-COMPILED，2026-11-18 实测）

- **形貌**：`test_mbedtls/suite.yaml` 声明 `core: [primary, secondary]`，而 `DRIVER_TEST_PACKS_cpu2` 未列该包；cpu1 正常、cpu2 先挂 —— 权威表按 9 个源文件在 cpu2 `compile_commands.json` 找不到编译条目 → FATAL。
  同一实例化还把包 `conf/mbedtls.conf` 的 `CONFIG_ENTROPY_GENERATOR=y` 带进 cpu2，而 cpu2 的 DT chosen 没有 `zephyr,entropy`（只有 cpu1 `app.overlay` 有）⇒ `random_entropy_device.c:13` 编译失败。
- **机制**：生成器（`model.py` 的 `core:` → `_instantiate`）按声明把包实例化到**每个声明核**；编译端只按 `<app>/packs.cmake` 的本核栏编源（`cpuN/src/CMakeLists.txt` 只遍历本核清单）。
  两处真值源没有交叉校验 ⇒ "在哪个核跑"与"在哪个核编"可以互相矛盾，且报错形貌像源码/配置问题。
- **判据（双向）**：正例 = 包 `core:` 含某角色，而该角色对应栏（`_cpuN` 字面或 `_dual` 展开）不含该包 id ⇒
  构建期 `itest_pkg ERROR 声明里的源码没有编译条目：<path>`（`itest_pkg/cli.py` / `registration.py::from_compile_db`），并常伴包 conf 里依赖本核 DT 的键在目标核报错。
  反例 = 声明核与编译栏一致（现树 27 个包逐包核对**全部一致 ⇒ 0 命中**，checker 见 `qsh-test-validate` §1.11 第 10 条）。
- **处置**：`core:` 只写它真正参与编译的核；迁移/合并时两处一起改。只有"同一源码树故意在两核各编一份"的多核模板才声明两个角色，且两核栏都要列出。
- **落点**：`qsh-test-gen` §1.9 第 14 条 · `qsh-test-validate` §1.11 第 10 条 · `qsh-test-run` `ref-run-faq.md`。

## 对核静态候选在"全条件编译"套件上坍缩成 `'*'`（2026-11-19 登记）

**203. 默认 `--peer-static` 只把对核包静态枚举成候选；对核包若有用例全在 `#if CONFIG_*` 内，静态枚举为空 ⇒ 只合成 `'*'` 候选，运行期真实 inventory 与它对不上 ⇒ `case_active=false`，整组从 `itest list` / `run all` 静默消失**（G-ITEST-PEER-REG-OFF-DROPS-CONDITIONAL-GROUP，2026-11-18 实测）

- **形貌**：cpu1 默认 `ITEST_USE_PEER_REGISTRATION=OFF`（`itest_app.cmake` 传 `--peer-static`）。`itest list` 22 组、cpu2 `peer inventory: 265 case(s)` 都正常，唯独 `crypto_api` 组不存在 —— 不报 `NOT ENABLED`，只是整组没了（cpu2 运行期该包是 45 条真实 case_id，构建期候选是 5 条 `'*'`）。
- **机制**：构建期候选 ID 与运行期真实 ID 是两条生成路径，在"条件编译用例"上分叉。运行期协商按 case_id 求交，合成 `'*'` 不是任何真实 id ⇒ 该组全部被裁掉。
- **判据（双向）**：正例 = 期望的组在 `itest list` 缺失，而同轮 `peer inventory: N case(s)` 数量正常、cpu2 侧该组自身可跑；静态枚举时该包套件下无可判定的 `ZTEST`（全被 `#if` 包围）。
  反例 = 组在 `itest list` 里且 `run all` 有该组横幅（改走严格路径后 catalog 出现 45 条真实行）。
- **处置（不改源码）**：cpu2 先构建并开 `-DITEST_USE_PEER_REGISTRATION=ON` 写出 `itest_peer/cpu2.json`，cpu1 用同一 option 重建（`ITEST_PEER_REG_DIR` 默认 `<build>/../itest_peer`，两核必须同树、cpu2→cpu1 顺序）；
  或把 cpu2 已有的 `itest_gen/<app>/cpu2/registration.json` 复制为 `itest_peer/cpu2.json` 后重建 cpu1。
  **缺对核登记不会报错、只会回退静态候选**（`cli.py` `_run_tables`：文件不存在 ⇒ `peer_why` 走候选路径）⇒ 顺序做错时形貌与未开该 option 完全相同，别以为"开了 option 就有效"。
- **落点**：`qsh-test-run` §2（构建入口）+ `ref-run-faq.md` · `qsh-test-validate` §1.11「计数口径」· `qsh-test-gen` §1.9 第 2 条旁注。

## 平铺包并核后的 cpu2 ROM 预算（2026-11-19 登记）

**204. 把 crypto_api / otbn_deleg 并入 cpu2 后镜像超板级 `sram_ro` 384 KiB ⇒ 链接报 `region 'ROM' overflowed`，随后成片的 `R_RISCV_GPREL_I truncated` 只是布局溢出连锁，不是代码/重定位问题**（G-ITEST-CPU2-SRAM_RO-OVERFLOW，2026-11-18 实测，当日已解）

- **形貌**：`zephyr_pre0.elf` 链接报 `section 'rodata' will not fit in region 'ROM'` + `region 'ROM' overflowed by 16384 bytes`；紧接着 i2cf 一批 `R_RISCV_GPREL_I truncated`。
- **机制**：cpu2 板级 `SRAM_RO_SIZE=384K`（`0x10000000..0x10060000`，不是 SRAM 上界 `0x100be000`）；旧 cpu2 bin 323840 B≈316 KiB、余量约 68 KiB，并入 6 个套件后超出。
  `crypto_api` 的 5 个套件全部条件编译、静态枚举为空，但代码/text 照编 —— 预算不能按"枚举出的用例数"估。
- **判据（双向）**：正例 = 链接期 `region 'ROM' overflowed` / `will not fit in region 'ROM'` **与**紧随其后的 `R_RISCV_GPREL_I truncated` 同轮出现（成片、集中于大段取址）；
  反例 = 无 ROM 溢出却单独出现 GPREL 报错 ⇒ 按普通重定位（或 `--no-relax`）方向查，不是本条。
- **处置**：cpu2 `app.overlay` 把 `sram_ro` 调到 412K、`sram` 348K（止于 `0x100BE000`），实测 rc=0、`rom_end=0x10064000`（余 12K）、`ram_end=0x100B1000`（余 52K），无需 `--no-relax`。
  **并入包前先按 `budget.rom_kb` + 旧镜像余量核预算**，别等链接期。
- **落点**：`qsh-test-gen` §1.9 第 15 条 · `qsh-test-run` `ref-run-faq.md`（构建失败行）· 预算数值随 cpu2 `app.overlay` 演进。

## 跨核 DMAC 完成位被对核 ISR 清走（2026-11-24 登记）

**205. 2os 下对侧核只是把 `dmac2` 设成 `okay`（哪怕该核一笔 DMA 都没有）就会挂上控制器中断；DW DMA 的 ISR 一次读清「控制器全局」的 `DW_STATUS_TFR`，把 owner 核在途通道的完成位一并吃掉 ⇒ owner 核的 DMA 传输永远等不到回调，报 `-116` / `DMA RX timeout`**（G-DMAC2-ISR-SWALLOWS-PEER-TFR，2026-11-24 实测，同日已修）

- **形貌**：2os（cpu1 XIP + cpu2 RAM 同时运行）下 cpu2 的 spif3→spi4 DW-SPI flash 读**一律**失败：
  `spi_dw.c` 打 `DMA RX timeout`（`K_MSEC` 10 s）⇒ 上层 `-116`。同轮的 cpu2 硬件 sha256/sm3 ALT
  连带报 `dmac@40042000: channel 7 must be inactive to reconfigure, currently 3`（上一笔未完成的传输
  把 ch7 留在 ACTIVE）。**同一套 spif 代码在单核 cpu1 工程里完全正常**；修复后整轮 84/84 PASS。
  形貌与 #182 的"通道停在 ACTIVE 后级联"相似，但本条**首项就是稳定的读超时**、不是偶发。
- **机制**（两步，缺一不成立）：
  1. `zephyr/drivers/dma/dma_linkedsemi.c`：`DEVICE_DT_INST_DEFINE` 的 init 里只要 dmac 节点
     `status = "okay"` 就无条件 `IRQ_CONNECT(DMAC2_IRQN)` + `irq_enable()`，**不看本核有没有在途 DMA**。
     即"节点 okay + 驱动编进镜像"本身就使该核成为这块 DMAC 完成事件的消费者。
  2. `zephyr/drivers/dma/dma_dw_common.c`：ISR 用 `dw_read(DW_STATUS_TFR)` **一次读清整块控制器**的
     完成位（read-to-clear），再按通道分发回调 ⇒ 谁先读走谁清。两块核的 ISR 指向同一块状态寄存器。
  - 于是 cpu1 的 ISR 清掉 cpu2 ch6（spi4 RX）的 TFR 位，cpu2 的 `k_sem_take(..., 10 s)` 永远不满足。
  - cpu1 打开 dmac2 的动机是 **1os** HW 矩阵的 SHA ALT（`cpu1_perf_test/app.overlay` 里 `&dmac2 { status = "okay"; };`）；
    2os 下它没有任何 DMA 在途，却仍在抢完成位。
  - SHA256/SM3 ALT 的通道是 `#define CONFIG_SHA224_SHA256_SM3_DMA_CHANNEL 7`，**dmac2 硬编码、不经设备树**
    ⇒ 通道号改不了，只能保证对核不开 dmac2。
- **判据（双向）**：
  - 正例 = 报 `-116` / DMA 超时的**同一批构建**里，**对侧核**（不是该 DMA 负载 owner 的那一核）的
    `zephyr.map` 含 `dma_linkedsemi.c.obj`，且它的 `zephyr.dts` 里该 dmac 节点 `status = "okay"`。
    两条同时成立即可定性，不必再等下一次复现。
  - 反例 ①（防误报）= owner 核自己的 map/dts 命中**不算** —— 它本来就该开；同理 cpu2 的 map 含该对象
    是正常态。
  - 反例 ②（防"两核都有 DMA 就是双 owner"）= 两核各用**不同** DMAC 时正常：实测 2os 下 cpu2 的
    `PERF dma | mem2mem` 通过（走 dmac1，cpu1 未实例化 dmac1）；qspi2 用例也不用 DMA。
    ⇒ 判据要按"**同一块 DMAC**"比，不是"两核都编了 dma 驱动"。
  - 处置后复核 = cpu1 map 中该对象 0 命中、`zephyr.dts` 里 `dmac2` `status = "disabled"`。
  - **别只调 `dmas` 通道号 / 换控制器 / 事后 `dma_stop`**：读清语义与通道号无关，通道选对了照样被抢。
- **处置（不改驱动）**：case 级 cpu1 overlay 追加 `&dmac2 { status = "disabled"; };`
  （`projects/perf_test/tests/case_default/cpu1.overlay`，该 case 的 `test.sh` 用 `TARGET_OVERLAY` 指向它）；
  **1os 单核 case 仍走 `cpu1_perf_test/app.overlay`**（dmac2 okay，SHA ALT 需要）。纪律：**2os 下 dmac2
  同一时刻只允许一个核使能**；对侧核若确实要编 DW SPI（编译依赖），把该用例改放到 owner 核。
- **同族**：#182（同一机制在 itest 全量回归里的第一个实例，及 `dma` 组 `1/7` 的级联口径）·
  #135（更早的"同 DMAC 两核同时启用 ⇒ 性能塌成 10 s 级超时"）· #201（spif cyclic DMA 不 stop 造成的
  通道占用，形貌相近但根因在通道状态而非 ISR）· #144（跨核 ISR 的 fault 形态）。
- **落点**：`debug-knowledge` mcu 域 `cross-core-shared-peripheral-single-owner.md` 第四种形貌 ·
  `qsh-test-run` `ref-run-faq.md` + §6 触发词 · `qsh-test-gen` `ref-gen-board-overlays.md` §1.8 第 2 条
  （2os 限定）· `projects/perf_test/tests/COVERAGE.md` §判定与限制。

## 启动看门狗 / 长用例周期复位（2026-11-24 登记）

**206. bootrom 在 Zephyr 启动前已使能 `SEC_IWDG`（32 s）；长用例每 ~32 s 被静默复位、套件从头重跑，看起来像"跑不完 / 卡死"**（G-BOOTROM-SEC-IWDG-32S-RESETS-LONG-CASES，2026-11-23 实测，当日已修）

- **形貌**：较长用例（实测 `case_otbn_xip` / `case_default`）在 900 s 采集窗内**永远等不到** `PROJECT EXECUTION`；串口周期性出现 bootrom 头（OTP dump / `flash reset` / `Xip started`）与 `SEC_IWDG Open, time : 32`，每次重启后测试列表**从头开始**。极易被读成"固件中途挂死"或"采集窗太短"。
- **机制**：复位来自 **bootrom**，不是 Zephyr 驱动 —— bootrom 在跳转应用前打开 `SEC_IWDG`，Zephyr 侧不喂狗 ⇒ 约 32 s 后整芯片复位。与 #100 的"标称 2 s、实际 ~34 s"是**两个不同来源**：那条是应用主动装狗后的复位延迟，本条是 bootrom 遗留的看门狗在复位**整个用例**。
- **处置**：
  1. 镜像侧 `CONFIG_WDT_DISABLE_AT_BOOT=y`（`wdt_iwdg_ls.c` init 写 `IWDT_CTRL=0`），关掉 bootrom 遗留的狗；
  2. 需要保留看门狗的产品镜像另加 cpu1 `k_timer` 1 s 喂狗。
  3. **喂狗代码的守卫必须写 `CONFIG_WATCHDOG`**：本分叉**没有** `CONFIG_WDT` 符号，写 `CONFIG_WDT` 会静默空编译（构建 rc=0、行为不变）。
- **判据（双向）**：正例 = 串口周期性出现完整 bootrom 头 + 每次重启后测试列表从头 + 启动行 `SEC_IWDG Open, time : 32`（三者同轮出现）。反例 = 单次挂死、没有重启头 ⇒ 按普通 panic/挂死或采集窗口问题查；有复位但周期不是 ~32 s ⇒ 按 #100 的应用装狗路径查。
- **实测**：修复后 `case_otbn_xip` 32/32、`case_default` cpu1 32/32 一次跑完。
- **落点**：`qsh-test-run` §1 第 27 条 + `ref-run-faq.md` · `qsh-test-compare` §2（"周期性重启"归因）· `projects/perf_test/tests/COVERAGE.md`。

## XIP flash 容量误声明 / addr4b（2026-11-24 登记）

**207. 板级 dts 把 `flash1` 声明成 32 MB（>16 MB）⇒ 驱动启用 4 字节地址，`boot_cpu2()` 用间接读拿到的镜像头是错的 ⇒ 2os cpu1 XIP 下 cpu2 不启动；GDB 直读 XIP 映射却能读到正确 header**（G-CPU1-XIP-FLASH1-32MB-4B-ADDR，2026-11-23 实测，当日已修）

- **形貌**：2os（cpu1 XIP + cpu2 RAM）启动后 cpu2 串口 0 B；cpu1 打 `boot_cpu2: test_word fail` / `rc=-22`。用 GDB 直接读 XIP 映射 `0x08100000` 能看到正确的 `test_word` / `offset` / `exe_addr` ⇒ **不是烧录问题**。
- **机制**：`ed217` 树 `lsqsh_evb_cpu1.dts` 的 `flash1` 是 `reg = <0x8000000 DT_SIZE_M(32)>`（板上 NOR 实际 4 MB）。容量 >16 MB 使 LS flash 驱动走 `addr4b=true`，间接读改为发 4 字节地址（`0xEC`）；`boot_cpu2()` 通过 `flash_read(offset = cpu2_boot_addr - CACHE1_ADDR)` 读 `0x08100000` 的镜像头时拿到错误数据。2os **RAM** overlay 已显式 `&flash1 { reg = <0x08000000 DT_SIZE_M(4)>; };`，**XIP** overlay 容易漏 ⇒ 只有 XIP 组合中招。
- **判据（双向）**：正例 = 2os cpu1 XIP + `boot_cpu2` `test_word fail`/`rc=-22` + GDB 直读 XIP 映射的 header 正确 + 该构建 `zephyr.dts` 的 `flash1` reg > `DT_SIZE_M(16)`（或与板上 JEDEC 容量不符）。反例 = GDB 直读也错 / 烧录 verify 失败 ⇒ 按烧录/介质问题查；单核 RAM 用例不经过 `boot_cpu2`，不会出现该形貌。
- **处置**：工程 overlay 覆盖 `&flash1 { reg = <0x08000000 DT_SIZE_M(4)>; };`（放在 `EXTRA_DTC_OVERLAY_FILE` 最后一项），已合入 `projects/perf_test/cpu1_perf_test/app.overlay`。主树 `flash1` 已是 4 MB（`lsqsh_evb_cpu1_1os_xip.overlay` 里的 `DT_SIZE_M(32)` 是 XIP 的 `flash` 节点，不是 `flash1`，别混）；只有指向 ed217 的构建需要该覆盖。
- **判据盲区**：1os flash 用例只断言 `flash_read() == 0`、**不校验回读内容** ⇒ 4 字节地址误读可**静默 PASS**。flash 读用例必须逐字节比对回读内容。
- **同族/关联**：#67（容量证据只有 `flash1` reg，4 MiB；分区表不能当容量证据）· #162/#164（`boot_cpu2` / 双 XIP 形貌）· `qsh-test-run` §8。
- **落点**：`qsh-test-run` `ref-xip-flash.md` + `ref-run-faq.md` · `qsh-test-gen` `ref-gen-board-overlays.md` §1.8 · `projects/perf_test/tests/COVERAGE.md`。

## 构建树缓存 / `ZEPHYR_BASE`（2026-11-24 登记）

**208. `CMakeCache.txt` 把 `ZEPHYR_BASE` 固化成旧树：改了主树驱动再"重新测"，`-p auto` 增量构建仍编旧树，产出与改动前逐字节相同且零告警**（G-BUILD-CACHED-ZEPHYR_BASE-STALE-TREE，2026-11-24 实测）

- **形貌**：在主树改了驱动/配置后重测，性能数值与改动前**逐字节相同**、构建零告警 ⇒ 极易被读成"改动无效"。
- **实测**：`projects/perf_test/tests/case_hw_ram/build/CMakeCache.txt` 原为 `ZEPHYR_BASE:PATH=D:/zephyr4_0/.zephyr_ed217`（12:40 的旧构建）。本次 shell **未设** `ZEPHYR_BASE`，west 工作区 `.west/config` 的 `[zephyr] base = zephyr`（主树），但 `run_test.py` 单核路径的 `build_progress="auto"` 沿用缓存里的旧树。只有 `west build -p always` pristine 重建才把该行改回 `D:/zephyr4_0/zephyr`。
- **机制**：`ZEPHYR_BASE` 是 **CMake 缓存变量**；`-p auto` 在不需要重配置时不会重新探测，构建系统直接按缓存路径编源。shell 环境变量与 `.west/config` 只影响**新配置**，不改已存在的缓存。
- **判据（双向）**：
  - ① 构建后 `grep ^ZEPHYR_BASE <build>/CMakeCache.txt` 与预期树不符 ⇒ 命中；
  - ② 串口 boot banner 的 `*** Booting Zephyr OS build <tag>-g<sha> ***` 的 `g<sha>` 与预期树 HEAD 不符 ⇒ 命中。
  - 两处都与预期一致 ⇒ 未命中。**双证据**用于避免只核一处（缓存改了但烧的是旧 bin 等）。
- **处置/纪律**：跨树 / 跨提交复测**一律 `-p always`**；报告里写明 `CMakeCache` 的 `ZEPHYR_BASE` + boot banner 的 `g<sha>`。`build_progress` 为 `auto` 的单核工程（如 `perf_test` 的 `case_hw_ram`）尤其要核。
- **与 #177 的区别**：#177 是**工程目录改名**后 pristine 删不到旧路径、配置阶段**报错**；本条**不报错**，静默复用旧树。与 #169 的 `-p` 语义相关。
- **落点**：`qsh-test-run` §2 + `ref-run-faq.md`。

## DW DMA 2.20A：通道号即握手接口（2026-11-24 登记）

**209. `CONFIG_DMA_DW_2_20A=y` 时 DW DMA 用通道号当硬件握手接口号，DTS `dmas` 第三格被忽略；换一个不对应的通道后"写/擦正常、读恒超时"**（G-DMA-DW-2.20A-CHANNEL-IS-HANDSHAKE，2026-11-24 实测）

- **形貌**：spi4 的 DMA 通道从 6 改到 5 后，写/擦 PASS，读 1 KB 以上稳定 `E: DMA RX timeout` / `spi_nor_op_exec op ebh ret=-116`；换回 6（参考 `spi_spif_test` 配置）后写正常。失败后通道留在 ACTIVE，下一项报 `-16`，并级联 `dmac2 ch7`（SHA）`channel 7 must be inactive`。
- **机制**：本树 `dmac2` compatible 为 `snps,designware-dma-2.20a` 且 `CONFIG_DMA_DW_2_20A=y`；`dma_dw_common.c` 的 2.20A 分支用 `DW_CFGH_SRC(channel)` / `DW_CFGH_DST(channel)`（实测 `:379-381`、`:409-411`）⇒ **硬件握手接口号 = DMA 通道号**。DTS `dmas` 第三格（`DMA_SPI4_RX/TX` = 165/166）只在**非** 2.20A 分支作为 `cfg->dma_slot` 使用（`:387` / `:417`）⇒ 2.20A 下**被忽略**。
- **判据（双向）**：正例 = 同一外设换通道后"写/擦过、读恒超时" + 该构建 `.config` 有 `CONFIG_DMA_DW_2_20A=y` + dtsi compatible 为 `...-2.20a`；反例 = 非 2.20A 配置下第三格生效（换通道不应改变读写结果）；若换回参考通道仍恒超时 ⇒ 查 #205 的跨核 ISR 抢完成位，而不是握手接口。
- **处置**：按参考工程选通道（本板 spi4 → ch6），**不要按 `dmas` 第三格调**；DT 里同一外设的第二格在不同 dtsi 并不一致（平台 `lsqsh.dtsi` 0/1、`pfr_tpm` dtsi 6/7、参考工程 6）⇒ 改前逐源核对**第二格**。失败后先 `dma_stop()` 回收通道（perf 的 `spif_dma_reclaim()` 即此），否则下一项 `-16`。
- **同族**：#205（同一块 dmac2 的跨核 ISR 读清，形貌也是读 `-116`，但根因不同）· #182（通道停在 ACTIVE 后级联）· #201（spif cyclic DMA 不 `stop` 占住通道）。
- **落点**：`debug-knowledge` common `dma-channel-number-doubles-as-handshake.md` · `qsh-test-run` `ref-run-faq.md` + §6 触发词 · `qsh-test-gen` `ref-gen-board-overlays.md` §1.8 · `projects/perf_test/tests/COVERAGE.md`。

## 测试工程时钟 hook（2026-11-30 登记）

**210. zephyr `35475a9` 后外设时钟改由弱函数 `soc_peripheral_clock_init_hook()` 负责；测试工程没提供强覆盖时，crypto HW ALT 会 busy-wait 死等**（G-TEST-APP-MISSING-CLOCKS-HOOK，2026-11-30 实测）

- **形貌**：`projects/mbedtls_test` 的 `case_all_on_max` 裸跑 `run_test.py --skip-build` 卡在 `START - aes128_cbc`，300s 无 token 触发 early stop，报告 0/73（实为**串口逐项证据缺失**，不是测试失败）。GDB 现场：PC 在 `modules/crypto/mbedtls/library/aes_alt.c:249` 的 `while (REG_FIELD_RD(LSCRYPT->SR, CRYPT_AESRIF) == 0);`。
- **判据（双向）**：正例 = `PD_CPU_CLKG1 (0x40022014)` 的 CRYPT bit4 = 0（实测 `0xc00000c0`）+ LSCRYPT `CR/SR/ICFR` 读回 0；反例 = 同一 ELF 在 `continue` 前补齐时钟后串口 73/73 PASS。注意现场 `mcause=0x88000007` 是残留 timer IRQ、**不是 fault**，别按 store access fault 误判。
- **机制**：zephyr commit `35475a9`（2026-11-25）把 SHA256/SHA512/SM4/AES256 时钟准备从 `soc/linkedsemi/lsqsh/soc.c` 移到弱函数 `soc_peripheral_clock_init_hook()`；`apps/itest` 与 `perf_test` 已有 `soc_clock_hook.c` 强覆盖，`mbedtls_test` 没有。**这是测试工程侧没做好，不是 zephyr 代码缺口**；同类 hook 早已存在，但没同步到跨会话记录，导致裸跑才暴露。
- **处置/决定（2026-11-30 用户裁定）**：该 mbedtls 测试非长期留存（TPM 场景验证），**不修**测试工程、不新增 hook，只做记录。复跑时可在 `continue` 前注入与 itest glue 相同的寄存器序列（CRYPT/CALC_SHA/CALC_SM4/SHA512/TRNG，时钟 off→reset 翻转→on），被测 ELF sha256 不变；现成脚本见 workflow 任务 `2026-11-30-mbedtls-thread-init-order-fix` 的 `tmp_work/.../log/tc04_run_with_clock.py`。
- **若转长期回归**：照抄 `apps/itest/driver_test/cpu1/src/glue/soc_clock_hook.c` 给 `cpu1_mbedtls_test` 补强覆盖；之后 `run_test.py` 裸跑可正常通过。同类工程（任何 1os、用 crypto HW 的自建 app）也应先核这一点。
- **落点**：本任务 `round-2/notes.md`；`projects/mbedtls_test/tests/COVERAGE.md` 待补（本次不修测试工程，仅登记）。
