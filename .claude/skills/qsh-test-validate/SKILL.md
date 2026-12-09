---
name: qsh-test-validate
description: 810_driver_test 测试工程合规性验证 skill：检查新建/修改的工程是否符合规范（目录结构、命名、prj.conf、公共模块注入、sys.path、ztest_glue、构建通过；含 apps/itest 平铺包的 suite.yaml / device 指针 / ZTEST 检查）。新建工程后、修改工程后、或回归前预检时调用。
---

# QSH 测试工程合规性验证

目标：**在跑回归之前，先验证工程本身是否合法**——结构对、配置对、编译过。
规范依据：`810_driver_test/CLAUDE.md` + `qsh-test-gen` SKILL.md。
样板对照：`810_driver_test/projects/i3c_dualcore_test/`（双核样板）、`trng_test/`（单核样板）。

## 0. 用法

指定工程名或路径 → 默认全量验证（静态检查 + 逐 case 编译）；也可只做静态检查
（结构/配置/代码模式，跳过编译）。

## 1. 检查维度清单

### 1.1 目录结构（必查）

| 检查项 | 单核工程 | 双核工程 | 判定 |
|--------|---------|---------|------|
| `tests/` 目录存在 | ✅ | ✅ | 必须 |
| `tests/case_*/` 至少一个 | ✅ | ✅ | 必须 |
| `tests/case_*/test.sh` 每 case | ✅ | ✅ | 必须 |
| `tests/scripts/run_test.py` 或 `tests/run_test.py` | ✅ | ✅ | 必须（一键回归入口） |
| `tests/scripts/dump_results.py` | ✅ | ✅ | 必须（GDB 内存兜底） |
| `tests/scripts/dbg_run.py` | ✅ | ✅ | 必须（单次调试） |
| `tests/COVERAGE.md` | ✅ | ✅ | 必须（覆盖矩阵） |
| `cpu1_*/` 固件目录 | ✅ | ✅ | 必须 |
| cpu1 之外的固件目录（`cpu0_*/` 或 `cpu2_*/`） | ❌ | ✅ | 双核必须 |
| `common/test_results.{h,c}` 引用 | ✅ | ✅ | 必须（公共结果模块） |
| `common/ztest_glue.c` 引用 | ✅ | ✅ | 必须（自动记账） |

**检查方法**：遍历 `tests/case_*/` 确认每 case 有 `test.sh`，对照上表逐项确认存在性。

### 1.2 命名规范（必查）

| 检查项 | 规则 | 示例 |
|--------|------|------|
| 工程目录名 | `<driver>_test` | `otbn_test`, `i3c_dualcore_test` |
| case 目录名 | `case_<速记>` | `case_pure_i3c_12m5`, `case_default` |
| I3C 角色术语 | `controller` / `target` | `cpu0_i3c_controller/` |
| I2C/SPI/UART 角色术语 | `master` / `slave` | `cpu0_spi_master/` |
| 纯片内单核 | `cpu1_<driver>` | `cpu1_trng_test/` |
| **双核目录名须能被 `_detect_board` 解析**（必查，FAIL） | 双核工程的每个固件目录 basename 必须命中 `controller\|master\|host` 或 `target\|slave\|device` | 正例 `cpu2_controller_perf_peer` / `cpu1_target_perf_test`；反例 `cpu2_perf_peer` → `ERROR: cannot detect board` |
| **禁用混搭** | 不得 `host_master` / `device_slave` | — |
| **测试项名（ZTEST 第二参）** | `<suite>_<name>` 不得等于任何被测驱动的导出符号名 | `ZTEST(spif, clk_check_config)` 撞驱动 `spif_clk_check_config()` → 编译 `conflicting types` / `too many arguments` |
| **文件作用域标识符（含 `static` 辅助函数）** | 不得复用本 TU `#include` 链上的驱动 API 名（`drivers/<x>.h` 的 `__syscall` 原型 + `syscalls/<x>.h` 的 `static inline` 定义）；`static` 不隔离 | `static void flash_fill(uint8_t)` 撞 `flash.h:340` / `syscalls/flash.h:103` 的 `flash_fill()` → `conflicting types for 'flash_fill'` |

**检查方法**：从工程类型推断期望角色词（I3C=`controller/target`，I2C/SPI/UART=`master/slave`），扫描 `cpu*_` 目录前缀验证。

**测试项名**：ZTEST 实体函数名 = `<suite>_<name>`（注册段名才用裸 name），suite 用驱动短前缀
（`spif`/`i2cf`/`spid`）时最易撞——grep 固件里 `ZTEST(` 拼接出的名字，与被测驱动头文件的导出函数名比对，命中即 FAIL。

**static 辅助函数名（G-PERF-FLASH-HELPER-NAME-COLLISION）**：取每个 TU 的**文件作用域**
`static` 函数/变量名，与该 TU `#include` 链上的驱动 API 名（`zephyr/include/zephyr/drivers/*.h`
的 `__syscall` 原型 + `zephyr/include/generated/zephyr/syscalls/*.h` 的 `static inline` 定义）
做**逐字**比对，命中即 **FAIL**。`static` 只限链接可见性，同 TU 内同名必重定义（类型不同报
`conflicting types`，类型相同报 `redefinition`）。
**前置门（防误报）**：只看文件作用域；函数内局部变量、`static` 局部变量、形参、宏参数**不进判据**
（它们只遮蔽、不冲突）。**匹配必须逐字**——`perf_flash_fill` ≠ `flash_fill`，用子串匹配会误报。
**正反自测（全库扫描）**：反例 `perf_flash.c` 改名前的 `flash_fill`
（`perf_test-build2.log（本地诊断日志，已清理）:2505` 即 `conflicting types`）⇒ 命中；
改名为 `perf_flash_fill` 后不命中；全库 `projects/**/*.c` 的文件作用域 `static` 名与
602 个生成 syscall inline 名、318 个驱动头 API 名求交 ⇒ **交集为空**（既有工程 0 误报）。

**`_detect_board` 可用性（双核必查，FAIL；G-DUALCORE-ROLE-DIRNAME）**：
`case_*/test.sh` 走 `build_test()` 时板级由 `basename(<src>)` 判（`scripts/test_common.sh::_detect_board`），
**判据** = 先确认该 `test.sh` 调的是 `build_test`（不是 `build_single_test`），再取出其
`CONTROLLER_SRC`/`TARGET_SRC` 指向目录的 basename，逐个匹配
`*controller*|*master*|*host*|*target*|*slave*|*device*`；任一不匹配 ⇒ **FAIL**。
**前置门（防误报）**：单核工程 `build_single_test` 用 `SINGLE_BOARD`、`TARGET_SRC` 可以是
任意名（`cpu1_sec_iwdg_test` / `cpu1_mbedtls_test` 均合法）⇒ **不进本项**，判"单核/双核"以
`projects/<工程>/cpu*` 目录数与 `test.sh` 的构建函数为准。
形貌：`./test.sh` 与 `run_test.py`（经 `build_via_test_sh_raise`）都在**任何编译启动之前**打印
`ERROR: cannot detect board for …`、rc=1 —— 表现为"工程根本没编"而不是编译报错。
唯一逃生口 = `test.sh` 内显式 `BOARD_OVERRIDE=<board> build_test …`；**不改名就必须有显式覆盖**。
**正反自测（全库扫描）**：反例 `projects/perf_test` 旧名（`cpu1_perf_test`/`cpu2_perf_peer`；
`perf_test-build.log（本地诊断日志，已清理）` 首四行即命中）⇒ 改名后
`cpu1_target_perf_test`/`cpu2_controller_perf_peer` **不命中**；其余 6 个双核工程
（`i3c_dualcore_test`、`i3c_i2c_switch_test`、`i2c`、`mbox_test`、
`otbn_delegation_test`、`app_iwdg_cpu2_test`）**12 个固件目录全部命中关键词 ⇒ 不误报**；
单核 `cpu1_sec_iwdg_test`/`cpu1_mbedtls_test` 因前置门不进判据（不对它们报 FAIL）。
实际跑一遍的落地判据（全库扫 30 份 `build_test` 路径的 `case_*/test.sh`，FAIL 命中 0）。

### 1.3 prj.conf 配置（必查）

所有 case 的 `prj.conf`（含 overlay 注入的）必须包含：

```kconfig
# ztest 逐项输出（`KNOWN_ISSUES.md` #26，=n 则 START/PASS/FAIL 行被抑制）
CONFIG_ZTEST_VERBOSE_OUTPUT=y

# log 规范（§6.1.7）
CONFIG_LOG=y
CONFIG_LOG_MODE_DEFERRED=y
CONFIG_LOG_BUFFER_SIZE=16384
CONFIG_LOG_PROCESS_THREAD_SLEEP_MS=10
CONFIG_LOG_BACKEND_UART=y
CONFIG_LOG_PRINTK=n

# ztest 基础
CONFIG_ZTEST=y

# ★ libc 三件套必须显式写全（`KNOWN_ISSUES.md` #35 + #58）：NEWLIB=y 与 Zephyr POSIX
# types 冲突；缺 PICOLIBC=y 落 minimal libc（无 mktime 等）→ 共享层调用即构建失败
CONFIG_PICOLIBC=y
CONFIG_NEWLIB_LIBC=n
CONFIG_MINIMAL_LIBC=n
```

**检查方法**：解析 prj.conf（简单 `key=value` 格式），逐项比对。
注意：部分配置可能在 board defconfig 中，prj.conf 未显式写不算错——只检查**显式写了但值错**的项。
**例外：libc 三件套必须显式写全，缺一即 FAIL**（历史遗漏点——单核工程漏 `PICOLIBC=y` 时，共享层
一旦用到 mktime 等函数即构建失败，KNOWN_ISSUES #58）。

**以太网类工程额外必带（条件必查）**：被测驱动涉及 `eth_dwmac*.c` /
`mdio_dwmac.c` / 板载 PHY 的工程，prj.conf **必须**含 `CONFIG_NET_TCP=y` +
`CONFIG_SHELL=y` + `CONFIG_SHELL_BACKEND_SERIAL=n` + `CONFIG_SHELL_BACKEND_DUMMY=y`，
**缺任一即 FAIL**（原因见 qsh-test-gen §1.7 / KNOWN_ISSUES #72；此条是 §1.4 第 6 条
"统一 `SHELL=n`"的例外）。
**检查方法**：工程引用 `eth_dwmac`/`mdio_dwmac`/PHY 驱动 → 逐项比对上述 4 项。

**网络配置类（WARN）**：出现 `CONFIG_NET_CONFIG_SETTINGS=y` 而无
`CONFIG_NET_CONFIG_INIT_TIMEOUT=0` → **WARN**（网口未 up 时 `net_config_init_by_iface()`
按默认 30 s 等链路，吃掉 case 超时窗口，表现为"load 后很久才有输出"）。
原因见 qsh-test-gen §1.7 / KNOWN_ISSUES #89。

**重型 crypto 工程的主线程栈预算（条件必查，FAIL；G-CPU2-MAIN-STACK）**：
被测项调用 `mbedtls_ls_otbn_rsa_modexp*()` / 本地 OTBN RSA ALT（`rsa_alt.c`）时，ztest 默认在
**main 线程**执行 ⇒ `CONFIG_MAIN_STACK_SIZE` 按 **16384** 配（实测通过值）。
判据分级：**≤4096 ⇒ FAIL**（实测必栈溢出）；4096~16383 ⇒ **WARN**（未实测，须按
`4 × MBEDTLS_MPI_MAX_SIZE(1024) + 内部帧余量` 复核——`rsa_alt.c:456-463` 四个 1 KB 栈数组）。
**边界说明**：8192 未上板验证，不为它下"通过"或"失败"结论。
**不只看主线程**：调用若在自建线程 / 工作队列里执行，改核该线程的栈（`K_THREAD_DEFINE` 第 2 参 /
`CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE`，默认 1024）—— 预算按「实际执行调用的线程」算（#123 先例）。
**检查方法**：`grep -nE "CONFIG_MAIN_STACK_SIZE" <src>/prj.conf` +
`grep -rnE "rsa_modexp|mbedtls_rsa" <src>/src`；构建后以 `build/<role>/zephyr/.config` 的实际值为准。
**正反自测**：反例 = perf_test cpu2 改前 `4096` + `rsa2048_modexp` ⇒ 首次调用
`ZEPHYR FATAL ERROR 2: Stack overflow`（命中）；正例 = 改后 `16384`
（`build/controller/zephyr/.config:29`）⇒ 32/32 PASS、不命中；无重型 crypto 的工程
（`trng_test` 等）不进判据。机制 KNOWN_ISSUES #134 / 生成规则 qsh-test-gen §1.6 第 31 条。

**硬件加密 ALT 的外设 DT 依赖（条件必查，FAIL / WARN；G-SHA-HWALT-DMAC2）**：
某核配置出现 `CONFIG_MBEDTLS_SHA224_SHA256_LINKEDSEMI_HARDWARE_ALT=y` 或
`CONFIG_MBEDTLS_SM3_LINKEDSEMI_HARDWARE_ALT=y`（且 `CONFIG_DMA=y`）时，该核**生效 DT** 的
`dmac2` 必须 `status="okay"`；否则 **FAIL**（编译必报 `__device_dts_ord_<N> undeclared`）。
两核的 `dmac2` 同时 okay 且其中一核用上述 ALT ⇒ **WARN**（两核 DMA 争用；实测 cpu1 sha256
从 ~44 µs 塌到 10,000,116 µs/轮并报 `E: dmac@40042000: status_intr = 0`）。
**检查方法**：`grep -nE "SHA224_SHA256_LINKEDSEMI_HARDWARE_ALT|SM3_LINKEDSEMI_HARDWARE_ALT" <src>/prj.conf`；
`grep -n "dmac2" -A3 <overlay>` 或构建后 `zephyr/zephyr.dts` 的 `dmac@40042000` 段 status。
**正反自测**：正例 = perf_test cpu1（ALT=y + overlay `&dmac2 { status="okay"; }`，
生成 dts `status="okay"`）⇒ 不命中；反例 = 同 ALT 配置放到 cpu2（其 dts dmac2 `disabled`）⇒
构建报 `__device_dts_ord_172 undeclared`、命中；cpu2 现用 OTBN ALT（ALT 未 set）⇒ 前置门不适用、不误报。
机制 KNOWN_ISSUES #135 / 生成规则 qsh-test-gen §1.6 第 32 条。

**硬件 AES/SM4 calc 引擎单核归属（条件必查，FAIL；G-ITEST-DUAL-CORE-SHARED-SM4-HANG）**：
同一个 app 的两个核若**生效配置**同时出现 `CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT=y` 或
`CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI=y` ⇒ **FAIL**。该 calc 引擎是单一物理块、只归 cpu2；
两核同开会抢同一引擎，非 owner 核的 `HAL_SM4_KeyExpansion` 轮询 `INTR_RAW.KEY_END` 永不置位、
整组 600 s 静默卡死（无 FATAL、无超时日志）。
**检查方法**：对每核合并 `cpuN/prj.conf` 与 `suite.yaml` 的 `conf:` 列出的所有 `conf/*.conf`
（包 conf 在 `prj.conf` 之后加载、冲突键包赢）；`grep -nE "SM4_LINKEDSEMI_HARDWARE_ALT|CIPHER_AES_LINKEDSEMI"`，
显式 `=y` 的核数 > 1 即命中；已构建时以 `build/<cpu>/zephyr/.config` 为准。
**正反自测**：正例（不命中）= crypto_test cpu1 `prj.conf` 与 `test_perf/conf/perf.conf`
均 `n`、cpu2 `prj.conf` SM4 `y` ⇒ 仅一核；反例（命中）= 把 cpu1 `prj.conf` 改 `SM4...=y` ⇒ 两核同时 y；
防误报 = cpu1 未显式写该键（走 board 默认）⇒ 不算"两核显式开"，需查构建 `.config` 补核。
机制 KNOWN_ISSUES #194 / 模块归属 `apps/itest/crypto_test/OTBN-DISTRIBUTION.md` §5 第 5 条。

**MBOX 共享区预算（条件必查，FAIL；G-MBOX-4K-BUDGET）**：
按生效 DT 中 `&mbox` 下 `status="okay"` 的全部 consumer 算
`Σ[(12 + tx_w×tx_d) + (12 + rx_w×rx_d)]`（tx/rx 等宽等深时 = `2×(12+w×d)`），
超过 `mbox_memory` 尺寸（本板 `DT_SIZE_K(4)`）⇒ **FAIL**。
已构建时直接读 `objdump -h <build>/**/mbox_linkedsemi.c.obj` 的 `MBOX` 段 Size。
**两核分别核**（共用同一 DT 消费集，值应相同）；别按 SRAM 总量判断（独立 carve-out）。
**正反自测**：现 perf_test 5 通道（`64×4`×4 + `128×2`）= **2960 B**，
objdump `MBOX` = `0xb90` ⇒ 不命中；历史 4 × `64×8` = **4472 B** > 4096（`overflowed by 376 bytes`）⇒ 命中。
机制 KNOWN_ISSUES #66 / 生成规则 qsh-test-gen §1.6 第 33 条。

### 1.4 CMakeLists.txt 公共模块注入（必查）

每个固件的 `CMakeLists.txt` 必须包含：

```cmake
# 公共结果模块
target_sources(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/test_results.c)
target_include_directories(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../common)
# 或用 ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/ 取决于目录深度

# ztest_glue（自动记账）
target_sources(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/ztest_glue.c)

# 双核 cpu2 侧还需要 overlay 注入：
set(EXTRA_DTC_OVERLAY_FILE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/cpu2_console_uart5.overlay;
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/cpu2_mem_layout.overlay)
```

**检查方法**：grep CMakeLists.txt 中的 `test_results.c`、`ztest_glue.c`、`cpu2_console_uart5.overlay`。

### 1.4a 复用收敛检查（必查，SPEC_REFERENCE §6.1.9）

凡公共层已有等价物的内容，工程不得私拷副本：

| 检查项 | 规则 | 检查方法 |
|---|---|---|
| overlay 公共片段 | app.overlay 不得手写 `&gpioa { status` 使能块；cpu1 侧（单核+双核 target）应 `#include` `common/gpio_toggle.dtsi`，cpu2 侧不得包含。**公共层未覆盖的其它端口**允许使能（如 CS/中断脚落在 `&gpioj`），但须注释说明用途 | `grep -nE "&gpioa\b" <固件>/app.overlay`：cpu1 侧命中=FAIL（应走 dtsi include），cpu2 侧命中=FAIL。**判据收窄到 `&gpioa`**——原 `grep "&gpio"` 会把公共层未覆盖端口的**合法**使能块一并判 FAIL：`common/` 属铁律禁改、不可能把 `gpioj` 加进去，故旧判据必然误报 |
| 公共 C 源 | 不得单独 `target_sources` test_results.c/ztest_glue.c/gpio_toggle.c，必须走 `common_sources.cmake` | grep CMakeLists 直接点名这三个文件=FAIL（common_sources.cmake include 除外） |
| 私有 results 数组 | 禁止固件私有 results 数组（原有检查项，归并到本原则） | grep 源码内 `test_result` 自定义数组 |
| 脚本私拷 | 新增通用脚本必须入公共层/scripts 样板，不得工程内另起等价脚本 | 人工 review |

### 1.5 run_test.py sys.path 设置（必查）

`run_test.py` 必须在顶部（import dump_results 之前）设置：

```python
sys.path.insert(0, str(REPORTS_ROOT.parent / "common"))          # ztest_report, report_dir
sys.path.insert(0, str(Path(__file__).resolve().parent / "scripts"))  # dump_results
```

**检查方法**：读 run_test.py 确认含 `sys.path.insert` 且覆盖 `common/` 与 `scripts/`
（或用 subprocess 调 dump_results.py 则后者可免）。

### 1.6 ztest_glue 集成模式（必查）

固件 `main.c` / `test_main()` 必须遵循：

```c
void test_main(void) {
    zt_init("TGT");           // 第一行：打印 ZT_BOOT + tr_init
    // ... 业务线程（被动驱动型需 k_thread_join）...
    zt_run_all();             // 末尾：ztest_run_all + 自动记账
}
```

**检查方法**：grep 固件 `main.c` / `test_main` 中的 `zt_init` 和 `zt_run_all`。

### 1.7 test.sh 三模式（必查）

每个 case 的 `test.sh` 必须支持三种模式：
- `./test.sh` — 只编译（`SKIP_LOAD=y`），打印 launch.json 片段
- `./test.sh -g` — 编译 + GDB 加载运行
- `./test.sh -r` — 仅加载运行（agent 模式）

**检查方法**：grep test.sh 中的 `-g` / `-r` 参数处理、`SKIP_LOAD` 变量。

**可选 overlay / conf 的"可空"必须真正可空（FAIL；G-TESTSH-REALPATH-OPTIONAL-OVERLAY）**：
`realpath`（无 `-e`）对**末尾不存在的文件**仍打印路径并**退 0** ⇒
`X="$(realpath … 2>/dev/null || echo "")"` 的兜底永不触发，结果把不存在的 overlay 传给
`-DDTC_OVERLAY_FILE`，构建在 DT 预处理阶段报 `fatal error: …/app.overlay: No such file or directory`。
**判据**：`grep -nE 'realpath[^|]*\|\|[[:space:]]*(echo|true)' <case>/test.sh`，且该变量被
`build_test`/`build_single_test` 当 overlay/conf 传入 ⇒ **FAIL**；`realpath`（无 `-e`）赋值给
overlay/conf 又无 `[ -f ]` 守卫 ⇒ **WARN**（人工确认该文件是否可能缺失）。
**前置门（防误报）**：`rel_path()` 这类仅用于显示、做相对路径的
`realpath --relative-to … || echo <abs>` 不属此列（`scripts/test_common.sh:144`）。
**正反自测**：`realpath <不存在的文件>; echo $?` = **0**，`realpath -e` = 1；
当前 `projects/**/case_*/test.sh` 0 命中；`test_common.sh:144` 按前置门排除 ⇒ 不误报；
条目实例（可选 overlay 兜底失效 → DTC `No such file`）命中。推荐写法见 qsh-test-gen §1.5、
同族 KNOWN_ISSUES #107。

### 1.8 TEST_NAMES 双份同步 + 链接序对齐（建议查）

`run_test.py` 与 `dump_results.py` **各自硬编码一份** `TEST_NAMES`，两份都必须按
ztest_unit_test **链接序**（SORT_BY_NAME）排列，与 ztest_glue 记账 idx 对齐。
**增删测试项必须同步两份**（链接序 ≠ protocol.h 枚举序，勿用枚举序填）：新项插在
链接序前部会让未同步的旧列表整体错位一格，mem 兜底结果张冠李戴/假 MISSING
（新增 broadcast_nack_recovery 只同步了 run_test.py、漏 dump_results.py 实例）。

**检查方法**：若已编译，用 `nm --numeric-sort <elf> | grep _ztest_unit_test` 对比两份
TEST_NAMES 顺序一致且都与链接序相符（含注释里的实测序清单）；新工程先核对再回归。

**同一核多个 suite：按 suite 分组核 + 项名不得相交（★ G-TRNG-MULTISITE-NAME-COLLISION）**：
"三方项数一致"在多 suite 时会**假通过** —— 固件一个镜像注册 N 个 suite 时，总数比的是 `ZTEST` 总条数，
而 `TEST_NAMES` 只覆盖其中一个 suite 也能凑出"15 vs 15 vs 15"。判据（两条，都按**单个核的镜像**算，不跨核）：
1. **项名集合并集比对**：`TEST_NAMES` 的集合必须 ⊇ 该镜像**所有** suite 的项名并集（不只比个数）。
2. **跨 suite 项名交集必须为空**：同一镜像两 suite 存在同名项 ⇒ **FAIL**（判定层按名汇总，同名只留最后一次，
   先跑的那项不参与判定、FAIL 还会被后跑的 PASS 掩盖）。双核工程的**跨核**同名（如 `i2c` 的
   `i2c_wave` 在 cpu0/cpu1 各注册一次）**不属此列** —— 各核日志独立解析，且双核同名是第 11 条要求的形态。
**正反自测（全库 `projects/*/*/src`，排除 `build/` `tmp/`）**：同镜像多 suite 组合 12 个，
11 个项名零交集（不误报，含 `mbedtls_test` 8 suite、`qspi_flash_test` 4 suite）；命中 1 个 =
`trng_test/cpu1_trng_test`（`trng` 15 ∩ `trng0` 9 = 8 项）。跨核同名 1 个 = `i2c`，按"单镜像"口径
正确排除 ⇒ 判据既不误报也漏不掉。生成侧 `qsh-test-gen` §1.6 第 28 条，判定侧 `qsh-test-compare` §2。

### 1.9 模板缺陷防漏检查（必查）

以下 10 项源自新工程实机跑测暴露的模板缺陷，**必须逐项检查**
（含检查方法代码）：[ref-template-defects.md](ref-template-defects.md)

| # | 检查项 | 一句话判定 |
|---|--------|-----------|
| a | cpu2 hold 步骤（串口 0 行最高频根因） | dbg_run.py/run_test.py 的 gdb 序列须含 `set {int}0x4002200c = 2`（reset 前） |
| b | overlay chosen 节点 | 单核 overlay 须显式 `chosen { zephyr,console = &uart1; };` |
| c | 测试代码禁用堆分配 | `src/*.c` 不得有 k_malloc/k_calloc/k_realloc（NULL→崩溃→串口 0 行假象） |
| d | 归档成对 | run_test.py 归档必须同时写 `.md`+`.json`（含 write_markdown_report + REPORT_BASE） |
| e | ZTEST_SUITE 槽位 | `setup`/`teardown`（套件级）须同层配对；共享句柄不得落在 `after`（用例级）；第 5 参不得是 `*_teardown` |
| f | 分型与入口地址一致 | 分型按是否有 **cpu1 之外的固件目录（`cpu0_*` 或 `cpu2_*`）** 判（不按 `controller`/`cpu2` 关键词猜，命名跨工程不统一）；单核 = `@1os/lsqsh/cpu1` + 入口 `0x10000000`（`TARGET_ROM_START` 走 env），双核 = `@2os/lsqsh/{cpu1,cpu2}` + 入口 `0x100c0000`；混用 = FAIL（权威矩阵 SPEC_REFERENCE §6.1.10）。**另核 `test.sh` 的 board 与加载函数同源**：单核须走 `SINGLE_BOARD`/`build_single_test`（默认 1os）、双核走 `TARGET_BOARD`，**硬编码 `lsqsh_evb@...` 即 FAIL**（板级与入口常量是错配的两个独立面，须分别核；含未启用 case，KNOWN_ISSUES #57）。注意**分型判**不看关键词，但**判板**（`_detect_board`）**必须**看目录名关键词（§1.2）—— 两个不同判据，别互相套用 |
| g | 样板脚本残留识别常量 | dbg_run.py `TGT_BANNERS`/`CTRL_BANNERS` + dump_results.py `TEST_NAMES` + run_test.py 打印/连接文案 + **docstring/路径注释/文件头自述文字**，出现**其他驱动/工程名**即 FAIL（残留 TEST_NAMES → mem 兜底假 PASS，KNOWN_ISSUES #59）。判据 = 以他工程名标识**本工程/本文件**；标注"从 X 样板改造"的出处引用不算 |
| h | 边界常量来源 + 缩容/兜底改动 | 边界用例常量须可溯源到驱动源码或寄存器**写-回读实测上限**，不得凭猜；`git diff` 出现"参数缩容 / 超时调小 / 加 before 钩子兜底"而**无根因说明**即 FAIL（根因未解时同因同果，钩子在前置条件不满足时还会空转） |
| i | C/H 文件块注释内不得出现 `*/` | `src/**/*.{c,h}` 的**块注释内**匹配到 `*/` 即 FAIL（高频写法：通配路径 `case_*/`、`a*/b`）→ `*/` 提前终止注释 → 编译报 `expected '=', ',', ';' ... before '.' token`，列号指向注释行 |
| j | build_single_test 的 CONF_FILE 语义（复用上游 test/sample） | 复用需**整体替换** conf 的上游 test/sample 时，`test.sh` 须自持 `west build -DCONF_FILE="<上游 conf>;<增量>"`；仅用 `build_single_test`（只拼 `<src>/prj.conf;<conf>`，**追加**语义）即 FAIL（带回上游 prj.conf 的错误分型 → 编译失败，KNOWN_ISSUES #76） |

### 1.10 生成期静态检查补充（新增，含「必然误报」纠正）

> **完整检查表（k–ae 共 21 项，含判定命令与「必然误报」纠正）在 `ref-validate-static.md`。
> 生成 / 修改工程后必读该文件并逐项过一遍。** 索引：
> k `ZT_INFO` 字面量 · l `ZTEST_SUITE` 6 形参 · m 恒真断言 · n 测试项数三方一致 ·
> o `DRIVER_NAME` · p DW SPI 实例使能 · q GPIO 端口使能 · r 扫描类还原自检闸 ·
> s `ZTEST`/`ZTEST_SUITE` 同名 · t COVERAGE 裸竖线 · u `communicate()` 收尾 ·
> v 降级口径统一 · w 分层接入完整 · x 结账可达性 · y `DT_NODE_HAS_PROP` ·
> z case conf 匹配 · aa stripped bin 判据 · ab config 必填字段 · ac 窗口内 panic 不计 PASS ·
> ad 运行时 pinctrl · ae 负路径篡改点顺序 / 实参。
### 1.11 itest 平铺包（apps/itest）静态检查（新增）

> 适用：`apps/itest/<app>/cpuN/src/test_<id>/` 包。包格式与装配以 `apps/itest/810-MIGRATION.md` 为真源。

1. **`extern const struct device *x_dev` 必须有定义（FAIL；G-ITEST-PLATFORM-DEV-DEFS-LOST）**
   对每个包收集 `extern const struct device *<name>;`，在同核 `apps/itest/<app>/cpuN/src/` 全树找
   `const struct device *<name> =`；**0 命中 ⇒ FAIL**（链接期 `undefined reference`，generate 阶段不报）。
   **>1 命中 ⇒ 先判互斥包**（实例：`test_rtc` 与 `test_rtc_timer` 都定义 `rtc_dev`，二者对 `&rtc`
   的状态要求互斥、只能装一个）—— 核 `packs.cmake` 实际启用行，不直接判 FAIL。
   **正反自测**：现树 7 个 extern 全部有定义 ⇒ 0 FAIL（`rtc_dev` 按互斥归 WARN）；
   构造只留 `extern` 的包 ⇒ 命中。
2. **`suite.yaml` 的 `adaptations:` 列表项必须单行（FAIL；G-ITEST-FLAT-PACK-YAML-LIST）**
   判据：进入 `adaptations:` 块后，除空行、`- ` 开头的新项、块结束（顶格键）外，出现任何更深缩进的
   行 ⇒ FAIL。原因：yamlite 不支持列表项续行，报 `suite.yaml 无法读取：<file>:<line>: 多余的内容 …
   （缩进不一致？）`，**不是 schema 字段错误**。
   **正反自测**：全库 `apps/itest/*/*/src/test_*/suite.yaml` **0 命中**；
   人为在 `- ` 项下加续行 ⇒ 命中（`yamlite.loads` 抛 `YamlError`）。
3. **每个包至少一个可枚举的 `ZTEST_SUITE` + `ZTEST`（FAIL，纯服务型包重点；G-ITEST-FLAT-PACK-YAML-LIST）**
   包内至少一个 `ZTEST_SUITE(<name>`，且该套件能枚举出用例（字面 `ZTEST(name, …)`，或转发宏如
   `#define TGT_ZTEST(item) ZTEST(item, item)`）。纯服务型包直接搬 `test_main` ⇒ semantic 报
   `套件 '<x>' 在源码里没有可枚举的 ZTEST(<x>, <case>)`；修法 = 入口改 `ZTEST()` 包装。
   **正反自测**：现树 27 个包全部通过（`i3c_target` 的 34 项由宏生成、仍可枚举）；
   构造只有 `test_main` 的包 ⇒ 命中。
4. **新 app 骨架必须整体拷贝 `cpu2/src/tc_util_user_override.h`（FAIL；G-ITEST-APP-COPY-CPU2-OVERRIDE）**
   判据：`<app>/cpu2/prj.conf` 含 `CONFIG_ZTEST_TC_UTIL_USER_OVERRIDE=y` 而
   `cpu2/src/tc_util_user_override.h` 缺失 ⇒ FAIL。该头**不在 conf/CMake 的显式清单里**，
   只靠 `cpu2/src/CMakeLists.txt` 的 `zephyr_include_directories(.)` 生效；漏拷后 ztest
   全库编不过（`tc_util.h` 找不到覆盖头）。修法 = 按文件树整体拷贝骨架，不是补一行 conf。
   **正反自测**：现树 `driver_test` / `crypto_test` / `crypto_api` 三份 app
   均含该头 ⇒ 0 FAIL；移走该头（或只拷 CMakeLists/overlay 构造新 app）⇒ 命中。
5. **包占用了平台已做回环的通道（WARN；G-ITEST-PERF-CH-ECHO-OCCUPIED）**
   判据：包内出现 `DT_NODELABEL(perf_ch5)` / `perf_ch6`，且**对核**有回环服务在这两个通道上
   （driver_test：`cpu2/src/glue/echo_peer.c` 注册 cpu2 侧 perf_ch5、把 ≥64 B 帧回环到 perf_ch6；
   crypto_test：cpu2 的 `test_perf_peer/perf_peer_main.c` 本身就是回环服务）⇒ WARN。
   **服务在对核，只看本核会漏**。必须逐条核对两条规避：握手 ACK 不走被回环的通道、
   锁存快照后关闭接收开关。另注意 `mbox_linkedsemi.c` **每通道只存一个 callback**，
   同通道二次注册静默覆盖前者（无告警、返回 0）。
   **正反自测（真跑现树 36 个包）**：正例 = `test_mbox`（cpu1 用 perf_ch5/6）+
   driver_test 的 `echo_peer.c` ⇒ 命中，且该包已按两条规避实现（`basic_accept` 锁存后关闭、
   fifo 握手 ACK 走 perf_ch6）；反例 = `otbn_deleg` 两包用 `mbox_consumer_otbn_crypto`
   （非 perf_ch，真实存在）⇒ 不命中，其余包 0 命中；`perf_peer` 自己是服务方、不作消费者命中。
   **不加静态门的项**：「被动核必须 boot 期注册」静态判不出来（`suite.yaml` 的 `core:` 只表示
   包在哪个核，不表示谁被动）—— 见 `qsh-test-gen` §1.9 第 6 条，勿再设计该检查。

6. **共享引脚的切换写在用例里、而不在套件 setup（WARN）**
   判据：包涉及共享引脚（DTS 节点带多个 `pinctrl-names`），且 `pinctrl_apply_state()` 出现在
   `ZTEST(...)` 用例体内 ⇒ WARN。原因：ztest 用例执行顺序不保证（实测后定义先跑），"第一个用例"
   未必先跑 ⇒ 首例可能看到总线超时 / 对核未就绪。修法 = 移进 `ZTEST_SUITE(..., setup, ...)`，
   组尾不恢复（`qsh-test-gen` §1.9 第 8 条）。
   **两处豁免**：① 包的被测对象就是引脚切换本身（如 `test_i3c_switch` 的 `sequence`）；
   ② 全 dispatch 组里的补位套件（`i3c_pins` 的单用例只为把引脚切回，属规定形态）。
   **正反自测（静态扫现树 6 处 `pinctrl_apply_state`）**：3 处在套件 setup
   （`i2c_pure_ctrl` cpu1/cpu2、`i3c` cpu1）、3 处属豁免（`i3c_switch` 两半、`i3c_pins`）⇒ 0 WARN；
   裸判据会误报后 3 处；构造把 `i2c_pure_ctrl` setup 那行搬进用例体 ⇒ 命中。

7. **dispatch 包的失败标志/判词在 target 回调（ISR）路径被复位（WARN；G-ITEST-I2C-CPU2-DISPATCH-CASCADE）**
   判据：包内存在清失败状态的函数（同处出现 `<x>_failed = false` 与 `<x>_fail_reason[0] = '\0'`），
   且该函数被 `static int *_cb(` 形式的 target 回调**直接调用** ⇒ WARN。原因：dispatcher 跑套件
   （15~30 ms）与下一项 `'S'` 的复位（`'E'` 后 ~10 ms）并发 ⇒ 可能出现「FAIL 无判词」或「真失败
   被清成 PASS」。修法 = 失败状态并入 `'E'` 快照，或复位只由 dispatcher 在运行套件前做
   （`qsh-test-gen` §1.9 第 9 条 / `KNOWN_ISSUES` #179）。
   **正反自测（真扫现树 cpu2 dispatch 包）**：正例 = `test_i2c_pure_target`
   （`write_received_cb` → `reset_item_state()`，`i2c_pure_target.c:219-221`）、`test_i3c_target`
   （`slave_write_received_cb` → `reset_test_state()`，`i3c_target_test.c:608`）⇒ 2 命中；
   反例 = `test_i3c_switch_target`（`tgt_failed` 只在 dispatcher 的 `tgt_handle_begin()` 里清，
   回调路径不清）、cpu1 控制器包（`ctrl_test_begin` 由 ztest 用例体调用）⇒ 不命中。
   **只作 WARN**：竞争要落在特定并发窗口才触发，静态命中 ≠ 必现；不加 FAIL 门。

8. **包 `conf/` 与目标核 `prj.conf` 同键冲突（FAIL/WARN；G-ITEST-PACK-CONF-OVERRIDES-PLATFORM）**
   判据：对 `suite.yaml` 的 `conf:` 列出的每个文件，解析 `CONFIG_K=V` 与 `# CONFIG_K is not set`（记 `n`），
   与**同核** `cpuN/prj.conf` 的同键比较：
   - 包为 `n` 而 prj 非 `n` ⇒ **FAIL**（平台功能被静默关闭，构建 rc=0，只有 `.config` 看得出）；
   - 其它值不同 ⇒ **WARN**（可能是有意覆盖，如栈大小；也含反向 `n→y`）。
   原因：包 conf 走 `EXTRA_CONF_FILE`，在 `prj.conf`（`CONF_FILE`）之后加载，冲突键包永远赢且无告警；
   搬核后旧核的 role 开关会静默生效。有意反开的键须在 `suite.yaml` `adaptations:` 写明理由。
   **判据边界**：只比对 `prj.conf` 里显式出现的键；包 conf 对 prj 未声明键写 `=n`（关掉 board
   defconfig 的默认 y）本检查看不到 —— 搬包后仍需对照旧工程角色或查构建 `.config` 补核。
   **正反自测（真扫现树）**：现树 **0 FAIL / 1 WARN**（`crypto_test/cpu1 test_crypto_api`
   的 `CONFIG_ZTEST_STACK_SIZE` 8192→16384，属有意覆盖）；把 `test_otbn/conf/otbn_cpu1_otbn_test.conf`
   恢复旧行 `..._DELEGATION_SERVER=n` / `_CLIENT=n`（prj 为 `y`）⇒ **2 FAIL**；`# … is not set` 写法 ⇒
   同样命中；只出现 prj 没有的键 ⇒ 不命中；反向 `n→y` ⇒ WARN 不 FAIL。

9. **复制 app 目录改名后，`packs.cmake` 变量前缀必须与应用目录名一致（FAIL；G-CMAKE-MACRO-ARGC-FALSE / G-ITEST-APPID-COUPLING-DROPS-DUAL）**
   判据：`<app>/packs.cmake` 内必须存在 `set(<APP 大写+下划线>_PACKS ...)`（`-` 换 `_`）；
   缺失 ⇒ FAIL。原因：构建期 `--packs` 由 CMake 直传，`--check` 等人工调用回退读文本时按该前缀取；
   旧实现会退回"第一个 `*_PACKS`"，而 `_dual` 仍按新前缀取 ⇒ **静默只剩单核栏**
   （i2c/i3c/mbox 两半全丢），configure 阶段不报缺包。现生成器已改为前缀不匹配时明确报错。
   同时核 `set(<APPID>_PACKS_dual ...)` 每行是**字面** selection_id（文本回读不展开 `${...}`），
   且该 selection_id 在两侧 `suite.yaml` 各命中恰好一个包（packs.cmake 的展开 foreach 会 FATAL 兜底）。
   **正反自测（真扫现树）**：正例 = `driver_test` / `crypto_test` 分别有
   `DRIVER_TEST_PACKS` / `CRYPTO_TEST_PACKS` ⇒ 0 命中；反例 = 把目录名视作
   `driver_test_var_trim` 而文件仍写 `DRIVER_TEST_PACKS` ⇒ 命中。
   根因（CMake macro 的 `ARGC` 不可靠、`${ARGN}` 正常）见 `debug-knowledge` common
   `cmake-macro-argc-unreliable.md`。

10. **`suite.yaml` 的 `core:` 声明必须与 `packs.cmake` 的核栏一致（FAIL；G-ITEST-PACK-CORE-DECLARED-VS-COMPILED）**
    判据：对每个 `<app>/cpuN/src/test_<id>/suite.yaml`，取 `core:`（单值或块列表）：
    - 该目录所在核的角色（cpu1 = `primary`、cpu2 = `secondary`）**必须在声明里**，否则该包编进镜像却不生成 case_id；
    - 声明的每个角色，其对应栏（`_cpu1` / `_cpu2` 字面出现该 id，或该包 `selection_id` 出现在 `_dual`）必须启用它，
      否则生成器会在该核实例化一个本核没编的包 ⇒ 权威表 `itest_pkg ERROR 声明里的源码没有编译条目`。
    原因：`core:`（生成器实例化面）与 `packs.cmake`（编译面）是两套真值源，互不校验；包 `conf/` 也跟着声明走，
    会把目标核没有的 DT 依赖（如 `zephyr,entropy`）带进去。
    **正反自测（现树 + 构造样例）**：现树 `apps/itest/driver_test` 全 27 个包 **0 FAIL**
    （`mbedtls` 的块列表 `core:` 解析正确、cpu1 栏命中）；构造样例三型各命中 —— ① cpu1 包声明 `secondary`
    （栏内只有 primary）⇒ FAIL；② cpu2 包声明 `secondary` 却不在任何栏 ⇒ FAIL；③ `_dual` 包声明
    `[primary, secondary]` 但只落在 cpu1 ⇒ FAIL。正常单核包与 `_dual` 两半均不误报。
    **只作静态门**：不判"两核栏是否该如此分配"（那是设计意图）。

**不加静态门的项（`selection_id` 双核不对称）**：某 selection_id 只在单核编译、另一核缺半
这类"不对称启用"静态判不出——它可能确属单核包，也可能是拆错了共享 selection_id 的某一半；
行为是构建期权威表 FATAL（`KNOWN_ISSUES` #196）。生成侧规则见 `qsh-test-gen` §1.9 第 12 条，
校验只按该 FATAL 报错归因，不另设宽判据门。

**计数口径（`--check-all` 静态枚举会少算，勿当验收数）**：套件的 `ZTEST` 全在
`#if defined(CONFIG_*)` 内时，`model.py` 的 `collect_ztest_cases` 判不出条件 ⇒ 每套件
只合成 1 条 `*`（实例：`crypto_api`，静态枚举 vs 构建期计数的差异明细见
`apps/itest/810-MIGRATION.md` §计数口径）。真实用例数取构建期 `itest_gen/<app>/table.json`
的 `counts`，并由 `itest_app_verify_elf`（`--verify`）对 ELF 逐名核对。生成/校验报告引用条数时按此口径。
**同一静态枚举缺口在运行期还会删掉整组**：默认 `--peer-static` 下这些套件的候选就是 `'*'`，对核运行期
公布的是真实 case_id ⇒ 求交为空 ⇒ 该组从 `itest list` 静默消失（不报 NOT ENABLED）。判据/处置见
`KNOWN_ISSUES` **#203** / `qsh-test-run` §2。

## 2. 编译验证（必做）

对每个 `case_*` 目录执行 `west build`：

```bash
# 单核 1os
west build -p auto -b lsqsh_evb@1os/lsqsh/cpu1 -d <case>/build <src> \
    -DDTC_OVERLAY_FILE=<overlay>
# 双核 cpu1 / cpu2（board 分别为 lsqsh_evb@2os/lsqsh/cpu1、.../cpu2，
# build 目录分别 <case>/build_cpu1、<case>/build_cpu2）
west build -p auto -b <board> -d <build_dir> <src> -DDTC_OVERLAY_FILE=<overlay>
```

**判定**：编译 rc=0 且无 error/warning（或只容忍已知无害 warning）。
**运行时 pinctrl 切换用例另按 §1.10ad 核**（`PINCTRL_STATE(n)` / `PINCTRL_DT_DEV_CONFIG_DECLARE` /
自定义状态 id = `PRIV_START`）—— 前两项错在编译期就炸，第三项（状态 id 写成 1）编译能过、
要到首次 `pinctrl_apply_state` 才返回 `-ENOENT`，只靠编译过不能放行。

**overlay 里 `#include "<x>.dtsi"` 的提供方必须已注册（必查；G-PFR-TPM-MODULE-REG-CLAIM）**：
DT 预处理失败（`app.overlay:17: fatal error: <x>.dtsi: No such file or directory` →
`failed to preprocess devicetree files`）**不是文件缺失**，是提供该 dtsi 的**模块未注册**。
解析链：`zephyr/cmake/modules/pre_dt.cmake:71-84` 对每个 dts_root 只追加 `include` / `include/zephyr` /
`dts/common` / `dts/<arch>` / `dts`；dts_root = 板目录 / `zephyr` / **已注册模块**（`west.yml` 模块清单
或本工程 `set(EXTRA_ZEPHYR_MODULES …)`，必须在 `find_package(Zephyr)` 之前）。
**检查方法**：`grep -ohE '#include "[^"]+\.dtsi"' <overlay>` 逐个判 ——
① 相对形式（`../../../common/x.dtsi`）由 CPP 按 overlay 自身目录解析，**不查**；
② 裸文件名 ⇒ 二选一成立：该文件在**板目录**（`zephyr/boards/linkedsemi/<board>/`）或 `zephyr/dts` 下存在；
否则提供它的模块必须在 `west list -f "{name}|{abspath}" | grep <模块>` 里命中，或该工程 CMakeLists 有注册行；
构建后另可核 `<build>/build_info.yml` 的 `cmake.devicetree.include-dirs` 是否含 `<模块>/include`
（**只证明那次构建注册过**，环境变量临时给也会留下痕迹 ⇒ 不替代①②）。
**正反自测（真实树）**：反例 = `projects/spif_test` / `projects/spi_test` 的 `app.overlay`
引用 `lsqsh_pinctrl_pfr_tpm.dtsi` 而 CMakeLists 无注册行 ⇒ **命中**；
正例 = `projects/i2cf_test` / `projects/spid_test`（同引用 + `set(EXTRA_ZEPHYR_MODULES …)`）与
`integrated/sets/itest_all/cpu{1,2}` ⇒ **不命中**；22 处 `../../../common/gpio_toggle.dtsi` 类相对引用
按①排除、不误报。机制与三条注册判据 `KNOWN_ISSUES` #156。

**平铺包的 `status="okay"` 被平台 `app.overlay` 冲回（必查；G-ITEST-PACK-OVERLAY-CLOBBERED-BY-APP-OVERLAY）**：
itest 包的 overlay 由 `itest_app_configure` 追加，平台 `cpuN/CMakeLists.txt` 随后才 append
`app.overlay`（其 include 的 dtsi 是完整节点定义）⇒ 包的 status 不是最后裁定。
**判据**：构建后核 `<build>/zephyr/zephyr.dts` 的目标节点 —— `status="disabled"` 而带**只在包
overlay 里出现**的属性 ⇒ 半覆盖命中；构建日志同时应有
`… was assigned the value 'y' but got the value 'n'`（DT 派生开关被 Kconfig 降级）。
**反例** = 节点 `status="okay"` 且属性齐全（现树 `crypto_test/cpu2` spif3/spif4 已显式重开、
`.config` `CONFIG_SPI_FILTER_LINKEDSEMI=y`）⇒ 不命中。处置见 `qsh-test-gen` §1.9 第 13 条，
机制 `KNOWN_ISSUES` #199。

**itest 生成期的 `#include expects "FILENAME" or <FILENAME>`（G-WIN-SPLIT-ALL-QUOTES-STRIPPED）**：
两核在 generate/`--tables` 阶段同点失败、app 对象 0，且报错行是 `#include <宏>`（宏值来自
`-D<宏>=\"D:\...\"`）⇒ **不是缺头文件**，是 Windows 命令行分词把 `\"` 当结构引号剔除、宏值丢了
字符串字面量。查 `itest_pkg/registration.py::_split_command`（现实现已保留 `\"` 为字面引号，
不得改回"剔除所有双引号"）。**反例（防误报）**：真正的头文件缺失报
`fatal error: <x.h>: No such file or directory`，与本条文案不同。

**集合（`integrated/sets/<set>/cpu*/CMakeLists.txt`）增删 `.c` 后的额外验证**：`rc=0` 是**唯一**能发现
"被移走文件仍为保留 TU 定义全局符号"的环节 —— 构建期无任何告警，只有链接期 `undefined reference`。
`rc≠0` 时先核是不是这类符号缺失（`nm -u <保留 TU 的 .obj>` 与被移走 TU 的 `nm` 中 `T/D/B/R` 类定义求交集，非空即漏搬），
**不要**据此改驱动或无关配置；未构建时也可用这两条 `nm` 直接判。生成侧规则 qsh-test-gen §1.5（G-ITEST-SET-SPLIT-SHARED-SYMBOL）。

**移走 TU 的原因若是"本 set overlay 未声明它需要的 DT 节点"**（如 `MBOX_DT_SPEC_GET(DT_NODELABEL(...))`，
补节点会撑爆 carve-out），删 `.c` 前先 `grep -rn "<该 TU 的导出符号>" integrated/sets/<set>/cpu*/`
（**含 `src/`**；源在 `projects/` 时 set 内只有引用、无定义 ⇒ 命中即引用点；源在 set 自己的 `src/` 时
先排除定义那一处）：命中即表示有保留 TU 在引用它（典型是 `extern` + `SYS_INIT` 注册钩子）⇒
**要么保留该 TU（改 overlay），要么删 TU 并同批清引用点**，只做一半必在链接期炸。
实测 `itest_all/cpu1` 的 `perf_proxy.c` / `perf_proxy_server_init`（G-ITEST-PERF-PROXY-SRC-WITHOUT-DT）：
只删源文件时链接报 `undefined reference`；同一判据在现有树上 `perf_telemetry_init` 命中但其 TU 在 set 内
（不误报）、`perf_proxy_server_init` 0 命中（不漏报，已处置完）。
**编译期报错消失不等于处理完 —— 仍以 `rc=0`（链接期）为唯一放行判据。**

**合并 set 的"生效配置"核对（必查；G-ITEST-MERGED-KCONFIG-NOT-SOURCED）**：`rc=0` **不证明**
项目自定义 Kconfig 开关生效 —— Zephyr 只 source `<APPLICATION_CONFIG_DIR>/Kconfig`，合并 set
（`integrated/sets/<set>/cpu*`）默认没有该文件 ⇒ 项目符号整棵缺席 ⇒ `#if CONFIG_<APP_SYM>` 取 0、
判据/门限被**静默编译掉**，构建全程无 error/warning。
**判据**：取本集合编入的应用源里 `#if/#ifdef` 用到的 `CONFIG_<工程前缀>_*` 符号集合，逐个到
`<build>/zephyr/.config`（布尔类另核 `autoconf.h`）里找；**任一枚举出的符号缺席 ⇒ FAIL**
（"缺席"与"默认 0"是两回事：前者代表整棵 Kconfig 没接上，后者才是设计值）。
**同集合与 standalone 结果不可直接比严格度**：实测 `itest_all/cpu2` 缺
`I3C_TEST_WDR_{MIN,MAX}_CRITICAL_NS` / `_NACK_BOUNDARY_CHECK`（standalone 为 `0/0/y`）⇒
WDR 窗口门限与 NACK 边界判定被编译掉，合并集 27/35 与 standalone 35/35 不同判据。
**正反自测（实测）**：反例 = `itest_all/cpu{1,2}` 的 `.config` 对 `I3C_TEST_WDR`
0 命中且该源确在 `target_sources`（命中，不误报）；正例 = `projects/i3c_dualcore_test` 的
`build/controller/zephyr/.config` 三符号齐全（不命中）。接入方式与成因 qsh-test-gen §1.5。

**新增/改动的 CONFIG 开关必须回查 `.config` 里"有这一行"，不是"构建通过"（G-KCONFIG-SYMBOL-NAME-MISMATCH）**：
符号名写错（本树不存在该名字）时 kconfiglib 只对"有赋值落到未定义符号"打 warning、不阻断 ⇒
`rc=0`、镜像照出，而源码 `#if CONFIG_<错名>` 取 0、被门控的源文件**根本没编进镜像** ⇒
"已启用 X"是假的。实测 `CONFIG_IOPMP=y` 在本树不存在，正确符号是 `CONFIG_IOPMP_LINKEDSEMI`
（`zephyr/soc/linkedsemi/lsqsh/Kconfig.defconfig:151`）。
**判据（两条都要）**：① `grep -nE '^CONFIG_<符号>=' <build>/zephyr/.config` **命中该符号行**
（布尔关闭形态另核 `^# CONFIG_<符号> is not set`；**缺席 ≠ 默认 0**）。
**必须锚定行首、不能写成裸 `grep "CONFIG_IOPMP"`** —— 实测裸 grep 在该 `.config` 上命中 **10 条**、
全部来自 `CONFIG_IOPMP_LINKEDSEMI` / `CONFIG_IOPMP_GRANULARITY` / `CONFIG_IOPMP_WHITELIST_*`，
会把"符号不存在"误判成"已配置"。② 需要该驱动/功能实际存在时再
`nm <build>/zephyr/zephyr.elf | grep <该驱动导出符号>` 命中。
与上一条 #136（整棵 Kconfig 没接上）互补：那条防"树没 source"，本条防"名字写错"。
**注意 `target_compile_definitions(app PRIVATE …)` 只覆盖 app 目标** —— 消费该宏的 TU 不在
app 目标里时宏到不了它，判据要看 `compile_commands.json` 里**该 TU 的编译行**。

**合并 set 的 DT 属性依赖（必查；G-ITEST-MERGED-DT-PROP-GAP）**：standalone 工程的
**per-case overlay 提供的 DT 属性不会自动进入**合并 set —— set 只有一份 overlay，
`status="okay"` 只让设备就绪，**不代表**用例需要的那条属性存在。**判据**：对每个已编入的 suite，
找出"前提来自 DT 属性"的项 —— 显式 `DT_PROP*` / `DT_NODE_HAS_PROP`，或**隐式**（预期值由驱动在
init 里读属性算出，用例只断言寄存器/设备状态），逐个到 set 的 overlay 与 `<build>/zephyr.dts`
对应节点上核；**缺失 ⇒ 要么给 overlay 补属性、要么不并入该 suite**。
**互斥取值**（同一条属性被要求 60000 与 0 两个值）⇒ 单镜像结构上不可能同时通过，只能二选一或
留在 standalone 的 per-case 工程，**不得**把两套同时编进一个镜像。
**Kconfig 的 `*_DISABLE_AT_BOOT=n` 不等于装狗/开启**（只决定 init 时是否调 `${drv}_disable()`），
别拿它替代属性核对。
**正反自测**：反例 = 合并 overlay 仅 `&app_iwdg { status="okay"; }` 而 quick 两套
编入 ⇒ 实测 `app_iwdg_quick FAIL 0/1`（`IWDT_LOAD=0`，`expected 1966080`）、
`app_iwdg_quick_invalid FAIL 0/1`（`ready is true`）**命中**；正例 = 两个 standalone case 的
`controller.overlay` 各自带 `quick-enable` + `quick-timeout-ms`（60000 / 0）⇒ 属性齐全、**不误报**；
主套件 `app_iwdg` 只 `DEVICE_DT_GET`、不读该属性 ⇒ **不进本判据**（16/16 不被误判）。
机制与处置 `KNOWN_ISSUES` #148；集合侧 `integrated/sets/itest_all/COVERAGE.md` §未并入。

**符号存在性自检项必须点名"消费/执行核"（G-ITEST-BOTH-IMAGES-SYMBOL）**：任务书 /
报告里"两个镜像的 `nm` 都有 `<symbol>`"这类自检，在**只有一核执行该代码**时**结构上不可满足** ——
不引用该符号的核会被 `--gc-sections` 丢进 map 的 *Discarded input sections*，最终 ELF `nm`
**0 命中**，看起来像"改动没生效"。**判据写法**：**消费 / 执行该符号的那一核** ELF 有定义
（`nm` 为 `T/D/B`），另一核只判**调用路径**（控制通道消息类型 / 命令串）；同一口径也用于 A/B
生效性（md5 只该变消费核）。
**检查方法**：`nm <cpu*-elf> | grep <symbol>` 逐核；调用侧 `strings <elf> | grep "<命令串>"`
或 `nm | grep ITEST_CTRL_`。**正反自测**：按"两核都有"写 ⇒ cpu1 对
`app_iwdg_reset_main` **0 命中**而 cpu2 是 `T 0x1000e1f4`，自检恒假（反例，命中）；按"消费核有定义 +
另一核有 `itest hwreset` 命令串"写 ⇒ 两核判据各自成立（正例，不误报）。同族：
`rlog_local_echo_off`（纯接收侧核无定义）、`rlog.c::tx_send`（"两核 md5 都应变"）、
`itest_peer.c` 的 `req_cb` / `itest_peer_request_*`（请求方路径，响应核不调用 ⇒ gc-sections 丢弃、
bin md5 不变；判据用 obj mtime + `nm`，见 `qsh-test-run` §1 的 G-AB-VARIABLE-NOOP 边界）。

**集合 CMakeLists 的手改 / 半迁移缺陷（必查；CMake 解析阶段 1 s 内 rc=1，别归因工具链）**：
两核的 `cpu*/CMakeLists.txt` 是**成对手改**的 —— 改完必须**各自**全新 `rc=0`（只编一核会漏掉兄弟文件里的
伴生损坏）。解析期的两种典型形态都指向**文本本身**，不看构建环境：
① `${VAR}` 参与 `target_sources` / `include_directories` 但**本文件从未 `set(VAR …)`**（从 standalone
复制过来时漏 set，只有缓存变量能让 `${VAR}` 解析出值）⇒ 路径前缀被解析成空，报
`Cannot find source file: /<相对名>/src/main.c`；
② 变量名里被插入空格（`${CMAKE_CURRENT_SOURCE_DI R}`）⇒ `unterminated variable reference` ——
**判据 = CMake 错误精确指向该变量名**，与同名行比对即可（另一核同名行通常没有空格）。
放行标准仍是**两核各自全新构建 `rc=0`**；命令行补 `-DVAR=<abs>` 只能验证、不算修复。

**★ 直连 `west build` 不经过 `_detect_board`**：本节的 board 是**显式给**的，所以"这里编译通过"
**不等于** `./test.sh` / `run_test.py` 能跑 —— 双核板级判板只发生在 `build_test()` 里。
双核工程必须**另外**过一遍 §1.2 的 `_detect_board` 判据（或直接跑一次 `./test.sh` 看是否
`ERROR: cannot detect board`），否则"编译全绿、回归在 build 阶段就 ERROR rc=1"（G-DUALCORE-ROLE-DIRNAME）。

**并发构建检查（★ 同一 workspace 可能被别的会话同时构建）**：编译验证类任务**开工与收尾各跑一次**
进程检查 —— `tasklist | grep -iE "ninja|cmake|west"`，必要时
`wmic process where "name like '%cmake%'" get CommandLine,CreationDate` 看发起命令与时间。
发现并发（出现"刚验证过的 ELF 消失"即信号）⇒ **收尾重新验证一遍 ELF**
（新断言串 + `nm --numeric-sort` 链接序）再下结论，**不要沿用最早的证据**。
构建目录本应串行化（分级路由），并发属越界，应在报告中显式提出。
**第二种是并发改源（不只并发构建）**：编译验证期间源文件可能被另一会话修正，先启动的构建产物是
**旧输入快照**。判据 = 收到的修正描述（如用例改名）与 `nm <elf> | grep <符号前缀>` 不符，且目标源
mtime 晚于构建开始 ⇒ 以 `-p always` 重编并**重取 nm** 再下结论，勿据首次构建的符号表收兵
（G-BUILD-VS-CONCURRENT-SOURCE-EDIT，`KNOWN_ISSUES` #200；完整窗口判据见 `qsh-test-run` §1 第 16 条）。

**并发的第二种来源：自己上一轮的残留**。`nohup west build … &` 起后台构建后误判它已死，
又起前台构建到**同一** `-d` 目录 ⇒ `ninja: error: failed recompaction: Permission denied`
（两者互抢，后台那次其实还活着）。判据/处理：怀疑"后台构建死了"时**先查进程树再重跑**
（`Get-CimInstance Win32_Process` 可见 `nohup→west→python→cmake` 链）；确认残留后**按 PID**
`taskkill //PID <pid> //T` 杀**自己那条链**，**禁 `//IM python.exe`**（连坐，KNOWN_ISSUES #62）。
见 qsh-test-run §6。

## 3. cases.yaml 集成检查（建议查）

若工程应加入全量回归，确认 `regression/cases.yaml` 含每个 `case_*` 的条目
（路径形如 `projects/<project>/tests/<case>`，正/反斜杠任一）。

## 4. 验证输出格式

结构化报告模板（静态检查表 + 编译验证表 + 总结）见
[ref-report-template.md](ref-report-template.md) §1。

## 5. 修复建议模板

对每个 FAIL 项自动给出修复建议（缺文件复制样板、缺配置补配置等对照表）见
[ref-report-template.md](ref-report-template.md) §2。

## 6. 典型验证场景

| 场景 | 调用方式 | 检查范围 |
|------|---------|---------|
| 新工程生成后自检 | 全量（静态+编译） | 所有维度 |
| 修改 prj.conf/overlay 后 | 静态+编译受影响 case | prj.conf + 编译 |
| 回归前预检 | 静态快速扫 | 目录+配置+sys.path |
| 排查回归失败 | 针对 FAIL case | 编译+配置+glue 集成 |

## → 下一步（闭环链）

| 完成状态 | 下一个 skill | 触发条件 |
|---------|------------|---------|
| 全部 PASS | ★ qsh-test-run（首次验证） | 自动转 |
| 存在 FAIL 项 | 回 qsh-test-gen 修 | FAIL 标注具体修复项 |
| 存在 WARN 项 | 记录后继续 | 非阻塞 |

## 链路
> **输入**← `qsh-test-gen` · **输出**→ runner(STRATEGY_TEST) · **相关**→ skill-orchestrator
