---
name: qsh-test-gen
description: QSH 驱动测试代码生成 skill（三大类②自动化测试代码生成）：按 810_driver_test/CLAUDE.md 规范自动生成新的驱动测试工程或 case（目录骨架、协议头、双核固件骨架、公共结果模块注入、test.sh 三模式、dbg_run.py），并指导自行调试验证到可用。新建 <driver>_test 工程或新 case 时调用本 skill；把工程迁成 apps/itest 平铺包（suite.yaml/包边界/装配）时也调用（§1.9）。
---

# QSH 测试工程 / 用例生成

目标：**新 agent 直接按规范生成新测试例程，并自己调试到可用**。
规范依据：`810_driver_test/CLAUDE.md`（命名/固件/协议/Agent 规范全部以它为准）。
样板工程：`810_driver_test/projects/i3c_dualcore_test/`（生成时逐文件对照抄）。

## 1. 生成新驱动测试工程（<driver>_test）

### 1.0 外部环境确认（★ 先做，`SPEC_REFERENCE.md` §6.6.1）

生成前先判断被测外设是否有**芯片外部连接路径**：
- **有**（I3C 对连、UART 环回、GPIO 互连、外接传感器等）→ **必须先问用户
  具体外部环境**（接线、对端设备、电平/上拉/速率），用户告知后才能开始生成；
  环境记录进顶层 README.md「外设接线记录」+ 工程 COVERAGE.md 标注 `外部: ...`
- **无**（纯片内外设：TRNG/加密/存储/看门狗）→ 直接生成，COVERAGE.md 标注"片内"
- **驱动有双核运行态守卫时**（如 `is_app_cpu_running()` = `SYSC_SEC_CPU->APP_CPU_SRST > 0`）：
  生成前**实测核对**该寄存器的回读值，**别只按 SDK 注释推断**。⚠️ **更正（实测）**：
  写 `set {int}0x4002200c = 2` 后**回读 = `0x0`**（GDB + 固件自读一致）⇒ 守卫**不生效**、带守卫的
  API 正常（emmc 用例 SKIP=0）；"写 2 保持复位 ⇒ `>0` ⇒ API 全 `-EBUSY`"的推论**基于 SDK 注释、
  未获实测支持**（写 1 回读 `0x3` 且触发 bootrom 重启）。用例仍按寄存器回读值断言 / `ztest_test_skip`，
  别误判硬件。见 KNOWN_ISSUES #75 更正批注 / qsh-debug §7。
- **外设的引脚落在哪个 GPIO 端口**：lsqsh `dtsi` 里**每个 GPIO 端口默认 `status="disabled"`**，
  公共层 `common/gpio_toggle.dtsi` 只使能 `&gpioa` ⇒ 若被测外设的 `cs-gpios`/中断/复位脚落在
  别的端口（实例：`spi2` 的 CS 在 `gpioj 15`），**overlay 必须显式使能该端口**
  （`&gpioj { status = "okay"; };`），否则驱动 `device_is_ready(cs_gpio->port)` 失败、设备
  **静默 not ready**（无任何日志）。见 KNOWN_ISSUES #81。
- **被测驱动 init 是否引用 `resets`/`clocks`**：显式核对对应 CONFIG 开关与 DT 属性守卫是否**对称**
  ——`pwm_ls.c` 的 config 成员声明带 `IF_ENABLED(CONFIG_RESET, …)` 而实例初始化项没带 ⇒
  `CONFIG_RESET=n` 且 DT 有 `resets` 时编译失败（KNOWN_ISSUES #79）。

### 1.1 目录骨架（★ 工程统一收在 `projects/` 下）
```text
810_driver_test/projects/<driver>_test/
├── cpu<other>_<driver>_<model>/ # 第二核固件（发起方：controller/master）；前缀实测有 cpu0_ / cpu2_ 两种
│   ├── src/main.c + src/<driver>_<model>_test.c
│   ├── prj.conf
│   └── CMakeLists.txt          # 注入 common/cpu2_console_uart5.overlay + cpu2_mem_layout.overlay + test_results.c
├── cpu1_<driver>_<model>/      # cpu1 侧固件（响应方：target/slave）
│   ├── src/main.c + src/<driver>_<model>_test.c(.h)
│   ├── prj.conf
│   └── CMakeLists.txt          # 注入 test_results.c
└── tests/
    ├── include/<driver>_test_protocol.h
    ├── scripts/dbg_run.py      # 从样板复制改名，改 TESTS_DIR/banner（解析走公共 parse_ztest）
    ├── scripts/dump_results.py # 从样板复制（GDB 读内存兜底，`SPEC_REFERENCE.md` §6.2.2，必须带 --json；TEST_NAMES 按链接序对齐 `KNOWN_ISSUES.md` #27）
    ├── run_test.py  # 一键回归**薄壳**：声明 AcquireSpec + `l2_spec()`（采集/处理在公共层，见 §1.6；勿自实现）
    ├── COVERAGE.md             # 覆盖矩阵（`SPEC_REFERENCE.md` §6.5.3 模板，见 §1.6）
    ├── expected/               # 确定性测试的预期数据（NIST 向量等，`SPEC_REFERENCE.md` §6.5.2）
    ├── case_<速记>/test.sh + overlay/conf 差异
    └── *.md                    # 问题总结
```

> 固件目录 `cpu<N>_<driver>_<model>/` 的 **model** 按 **命名结构规范**选：
> I3C → controller/target；SPI/I2C/UART → master/slave；host/device 模型 →
> host/device；**纯片内单核外设（无总线角色）→ 直接 `cpu1_<driver>`**（如
> `cpu1_trng_test`）。角色名必须来自被测驱动标准术语，不臆造混搭名。
>
> **★ 双核固件目录名必须命中 `_detect_board` 的关键词（G-DUALCORE-ROLE-DIRNAME）**：
> `case_*/test.sh` 走 `build_test()`，板级由 `basename(<src>)` 判（`scripts/test_common.sh::_detect_board`：
> `controller|master|host` → `CONTROLLER_BOARD`，`target|slave|device` → `TARGET_BOARD`）。
> **都不含 ⇒ 在任何编译启动之前就 `ERROR: cannot detect board` + rc=1**（`./test.sh` 直接死，
> `run_test.py` 经 `build_via_test_sh_raise` 同死）。即**角色词必须落在目录名里**，写在注释/README 不算
> （反例 `cpu1_perf_test`/`cpu2_perf_peer` → 正名 `cpu1_target_*`/`cpu2_controller_*`）。
> 单核 `build_single_test` 用 `SINGLE_BOARD`，不受此约束。非常规目录名唯一逃生口 =
> `test.sh` 内逐次 `BOARD_OVERRIDE=<board> build_test …`（§1.5），属兜底、不作默认。
>
> **单核工程不建第二核目录，只有 `cpu1_<driver>/`**（board 走 1os，§1.5）。
>
> **分型判定取广义**：存在 cpu1 之外的固件目录（`cpu0_*` **或** `cpu2_*`）即双核。
> 第二核目录前缀/命名跨工程不统一（实测 `cpu0_i2c_master` / `cpu0_i3c_controller` /
> `cpu2_controller_mbox_test` 三种并存），靠 `controller`/`cpu2` 等关键词猜会漏判
> （`i2c` 第二核叫 `cpu0_i2c_master`，实为双核）。

### 1.2 关键注入（cpu2 侧 CMakeLists.txt，样板照抄；工程在 projects/ 下，common 引用比原来多一级 `../../../`）
```cmake
# 项目特定源文件
target_sources(app PRIVATE
    src/main.c
    src/<role>_test.c)

# 项目特定include目录
target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/include)

# 包含公共源文件（统一入口：test_results.c, ztest_glue.c, gpio_toggle.c）
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../common/common_sources.cmake)

# cpu2侧额外overlay
set(EXTRA_DTC_OVERLAY_FILE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/cpu2_console_uart5.overlay;
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/cpu2_mem_layout.overlay)
```

**注意**：
- `common_sources.cmake` 统一管理公共源文件；GPIO toggle（PA05/PA07）按
  BOARD_QUALIFIERS 自动仅编入 cpu1（cpu2 侧不编入，勿手动加回）
- **复用收敛（SPEC_REFERENCE §6.1.9）**：新工程一律引用公共层，禁止私拷副本：
  - GPIO enable：cpu1 侧（单核工程 + 双核 target 侧）app.overlay 用
    `#include "../../../common/gpio_toggle.dtsi"`（相对层级按工程位置算准），
    cpu2 侧不 include；禁止在 app.overlay 里手写 `&gpioa { status = "okay"; };`
  - C 源：走 `common_sources.cmake`，不单独 target_sources 公共文件
- **反向提示（避免 DT 爆炸）**：需要**运行期**反复改 GPIO 方向/上下拉时**不必造 pinctrl 状态**
  ——lsqsh `gpio_lsqsh.c` 的 `gpio_pin_configure()` 直接写寄存器（方向 + `PU1_PU0`/`PD_PU2`），
  全驱动**无 `pinctrl_apply_state()`**；脚的身份来自实例 reg 基址。限制：该驱动**不会**把被外设
  复用功能占走的脚抢回来（只改方向不改 pinmux）⇒ 前提是**没有外设 pinctrl 占住该脚**
  （扫描类工程做法：一个被测外设都不使能）。端口使能仍是另一回事（默认全 disabled，见 §1.0）。
- prj.conf 需添加 `CONFIG_GPIO=y`
- 特殊工程（如 rtc_ls_test 不使用 ztest_glue）可手动选择包含哪些公共源文件
- **单出口（从核 → 主核 → 单串口，`SPEC_REFERENCE` §6.9.3/§6.11.6）若启用，三条硬约束**：
  ① `RLOG_TEXT_MAX` 必须按**最长行**抬高 —— 默认 54B **装不下 ztest 的逐项 D1 行**
  （` PASS - <name> in 0.001 seconds` = 56B）⇒ `vsnprintf` 静默截断 ⇒ **逐项全判"零证据
  FAIL"且无任何报错**；长行工程 `target_compile_definitions(app PRIVATE RLOG_TEXT_MAX=118)`
  + overlay 通道 width 128，**两核必须同值**（帧结构是双方 ABI）；通道单元取 `&mbox` 子节点的
  **枚举序**（不是通道号），见 §1.8 第 5 条；
  ② **核信封加在"中继侧"**（主核 `rlog_set_relay_envelope`），**不塞进从核帧里**（14B 信封
  挤帧长必截断）；分拣侧 `split_relay_lines(strip=True)` 剥壳才与"从核本来自己打"逐行等价；
  ③ 覆盖头 `tc_util_user_override.h` 必须对**全部 TU** 可见（ztest 自己也用 `PRINT_DATA`）
  ⇒ 只能用 `zephyr_include_directories()`，`target_include_directories(app …)` 会让 ztest
  库编不过；`ZT_BOOT`/`ZT_INFO` 走 `printk` 不经 `PRINT_DATA`，须改用
  `RLOG_ZT_BOOT`/`RLOG_ZT_INFO`。细节与实测见 SPEC §6.11.5/§6.11.6。
  **实例（G-TRI-3）：抬高要逐个工程做，别以为"工程已经单出口了就抬过了"** ——
  仓库里**只有** `i3c_dualcore_test` / `app_iwdg_cpu2_test` 定义了 `RLOG_TEXT_MAX=118`；而
  `i3c_i2c_switch_test` / `i2c_pure_test` **也启用了单出口、却仍跑默认 54B**，实测已出现
  **恰好 54 字节**的 `...` 截断行（switch 的 `TGT:SUMMARY:ITEM:broadcast_nack_recove...`、
  i2c_pure 的 ztest 分隔线 67 个 `=`→51 个 + `...`）。本轮无害（SUMMARY 不参与判定），但同型
  TGT 的 `...:FAIL:<name>:<reason>` 超 54B 会**丢掉判定 ⇒ 假 MISSING**。核"哪些工程漏了"用
  **导出法**：`grep -rl RLOG_TEXT_MAX projects/` 与"启用单出口的工程"取差集（**勿登记枚举**，
  `docs/rules.md` §3.2）。配方见 `SPEC_REFERENCE` §6.11.6 偏离 #2。

> **补充· token 拼写两类，别用 ztest 正则核 TGT 证据**：核"分拣是否到位"时按**工程自己的
> 文法**数 —— D1 = ztest 原生 `PASS - <name> in …`；D2 = 自定前缀 `<PREFIX>:<core>:(PASS|FAIL|SKIP):<name>`
> （`I3C_I2C_TEST`/`MBOX_TEST`/`RTC_TEST`，登记在 `common/ztest_report.py::NATIVE_PREFIXES`）。用 ztest 正则
> 数 D2 的 TGT 会得 `zt=0` ⇒ 误判"分拣失败"；先看 `ZT_BOOT <core>` / `<PREFIX>:<core>:BOOT` 是否存在
> （`SPEC_REFERENCE` §6.9.1 / qsh-test-compare §2）。

### 1.3 协议头（tests/include/<driver>_test_protocol.h）
- opcode 用 ASCII 助记符（`'S'/'E'/'W'/'L'/'I'/'H'/'R'`），避免与 direct CCC 命令码混淆
- **只保留跨核命令 opcode/常量（测试机制），reporting token 宏已删除**
  （ztest 原生化，见 §1.4；测试名 = `ZTEST(suite, name)` 注册名，与
  dump_results.py TEST_NAMES 链接序对齐，`KNOWN_ISSUES.md` #27）
- 驱动日志仍按 §1.4 第 6 条 `LOG_INF` 规范（ztest/glue 输出走 printk 直出，两者并存）


### 1.4 固件骨架要点（`SPEC_REFERENCE.md` §6.1 血泪教训 + ztest 原生化）

> 每条只留一句规则；“第 N 条”均指 `ref-gen-firmware.md` 对应编号。
1. `test_main()` 必须 `k_thread_join(&dispatcher_thread, K_FOREVER)`，不得建线程即返回（防 LOG_PANIC 死窗）。第 1 条。
2. ISR 回调只记账不打日志，dispatcher 汇总打印。第 2 条。
3. target 侧 IBI/HJ 触发命令经事件队列交给 dispatcher，ISR 内不调拿锁 API。第 3 条。
4. ztest 原生化：`zt_init("TGT")`→事件循环→`zt_run_all()`；`ZTEST`+`zassert_*`；`ZT_INFO` 第一参=报告项名（禁 `__func__`）；命令通道型不调 `zt_run_all()`；libc 三件套；`ZTEST_VERBOSE_OUTPUT=y`；`TEST_NAMES` 按链接序。第 4 条。
5. 完成标记只用 ztest 原生 `PROJECT EXECUTION ...`，app 不自打。第 5 条。
6. 驱动日志走 `LOG_INF` + deferred 六项；ISR/时序段禁 log；大块报告留间隔。第 6 条。
7. load 后 `LOAD_WINDOW` 无任何 log/ztest 输出 ⇒ 该 case 直接失败。第 7 条。
8. `ZTEST_SUITE` 槽位：`setup/teardown` 套件级、`before/after` 用例级；显式写满 6 参。第 8 条。
9. 测试项/`static` 辅助函数名不得撞驱动导出符号，辅助函数带模块前缀。第 9 条。
10. 扫描类用例必须带还原自检闸：还原+读回、基线门、不变量硬闸。第 10 条。
11. 运行时 pinctrl 切换：无 `PINCTRL_STATE(n)`；第二状态 id = `PINCTRL_STATE_PRIV_START`(2)。第 11 条。

> G-* 索引：G-HW5-3 · G-ITEST-BOOTLOG-DUAL-BACKEND · G-PERF-FLASH-HELPER-NAME-COLLISION · G-PINCTRL-APP-RUNTIME-SWITCH-API · G-ZTINFO-KEY-MISMATCH

### 1.5 构建/加载（scripts/test_common.sh 复用）

> 完整正文/命令见 `ref-gen-build-load.md`；下列“见 §1.5”均指该文件。
- **分型与入口**：单核 1os / `0x10000000` / `build_single_test`，双核 2os / `0x100c0000` / `build_test`；入口不得抄异型样板；cpu2 镜像头 `exe_addr` = ELF 链接基址（G-ITEST-CPU2-HDR-EXEADDR）。见 §1.5。
- **脚本样板残留**：`dbg_run.py` 的 TESTS_DIR/banners、`dump_results.py` 的 TARGET_ROM_START/TEST_NAMES、`run_test.py` 的 BOARD/`date_str` 赋值顺序、`test.sh` 的 TEST_NAME/board 变量。见 §1.5。
- **Popen/编码/gdb**：凡 `Popen(stdout=PIPE)` 必须排空（drain + `proc.wait()`，禁 `communicate(timeout=)`；跑 `scan_pipes.py`）；`dbg_run.py` 设 `reconfigure(utf-8)`；**串口 reader 读异常必须 `close+reopen` 重连并报错，禁静默 `break`**；加载内联 gdb，不委托 `test.sh -r`。见 §1.5。
- **烧录命令按核核产物名**：2os cpu1 = `zephyr_flash_bram_xip_*.bin`、cpu2 = **非 bram** `zephyr_flash_*.bin`；误用 cpu2 `*_bram_xip_*` 会覆盖 cpu1 XIP SRAM（G-ITEST-CPU2-WRONG-ARTIFACT-BRAM-XIP，`qsh-test-run` §8）。见 §1.5。
- **构建开关/Kconfig**：`EXTRA_CMAKE_ARGS`/`BOARD_OVERRIDE`/`CONF_MODE=replace`；可选 overlay/conf 用 `[ -f ]` 判存在；`-D` 会被源内 `#define` 覆盖、`--gc-sections` 会删 TU；删 TU 按符号查引用；`build_single_test` 的 CONF_FILE 是追加；未注册模块在 `find_package` 前 `EXTRA_ZEPHYR_MODULES`；合并 set 接 `KCONFIG_ROOT`。见 §1.5。

> G-* 索引：G-ITEST-MERGED-KCONFIG-NOT-SOURCED · G-ITEST-PERF-DEFINE-GC · G-ITEST-PERF-PROXY-SRC-WITHOUT-DT · G-ITEST-SET-SPLIT-SHARED-SYMBOL · G-TESTSH-REALPATH-OPTIONAL-OVERLAY · G-ITEST-CAPTURE-READER-DIES-MIDRUN · G-ITEST-CPU2-WRONG-ARTIFACT-BRAM-XIP

### 1.6 覆盖矩阵 + 预期数据 + 回归脚本（`SPEC_REFERENCE.md` §6.4/§6.5，★ 必做）

> **分层现状**：采集/处理在 L1 `common/acquire.py` + L2 `common/process.py`；新工程 = 薄壳（`l2_spec()` + 五钩子），不在工程内自实现。见 `FRAMEWORK_MAP.md` §1。
> 每条只留一句规则；完整正文见 `ref-gen-coverage.md` 对应编号。
1. COVERAGE.md 逐路径列项（每条件分支至少一项），按 §6.5.3 模板；边界常量须实测；末尾带独立预期段并跑 `expect_check.py`。第 1 条。
2. expected/ 放确定性测试的预期数据，生成脚本随工程保留。第 2 条。
3. run_test.py 是薄壳：`parse_ztest` 解析、§6.2 判定、`report_dir.py` 归档 `.md`+`.json`、summary 行粒度=case、INFO 填实际列、报告头字段须由 `evaluate()` 产出。第 3 条。
4. 判据三问 (a)(b)(c) 答不全不写断言；测量/破坏性/地址/波形追加 (d)(e)(f)(f′)；期望值定来源等级 (g)，错误码 (g′)，读数过四问 (h)。第 4 条。
5. 用例自包含：依赖前项状态的用例必须自身构造该状态；探针/回读不得写回别的项要校验的共享 pattern 缓冲（走专用缓冲）。第 5 条。
6. 按“是否需要外部条件”切 case，不按被测对象切。第 6 条。
7. 白盒观测只断显式赋值字段，注明 file:line，布局漂移应 FAIL 而非假 PASS。第 7 条。
9. 前置外部条件不满足一律 `ztest_test_skip()`，不硬 FAIL。第 9 条。
8. 双核 `dump_results.py` 按读取位置切分，不从输出顶部重复扫。第 8 条。
10. 地址失效类操作后先恢复寻址再结账。第 10 条。
11. 双核任何测试项双核同名注册；结构性不适用用 `skip()` 占位。第 11 条。

> **第 12–37 条触发索引（完整正文在 `ref-gen-guard-rules.md`）**：
> - 代理/线格式/加密契约：12、13、19、20、29、32、36
> - 构建与镜像：14、18、25、31、33、34、35
> - 测量与判定：15、16、17、21、23、26、27、28、30
> - 安全/破坏性/握手：22、24、37
> 命中对应被测对象时 Read 该条目。
> G-* 索引：G-ABL-CONF-DEFAULT-NOOP · G-CPU2-MAIN-STACK · G-DMA-INVALID-CHANNEL-CFG-PANIC · G-DMAC1-BLOCK-TS-MASK · G-ITEST-ADC-VARIANT-FLAKE · G-ITEST-APP-IWDG-RESET-NOINIT-LOST · G-ITEST-CRYPTO-OTBN-UNION · G-ITEST-GROUP-VACUOUS-PASS · G-ITEST-PERF-MBOX-NO-READY · G-ITEST-RTC-DRIFT-RESET · G-ITEST-SAFE-CLASS-PREFIX · G-ITEST-SHMEM-STALE-MAGIC · G-ITEST-ST-HEAP-ORDERS-ROBUSTNESS-FAIL · G-ITEST-WD-ABORT · G-MBOX-4K-BUDGET · G-NEGCTRL-TAMPER-ORDER · G-OTBNDEL-MBOX-MTU · G-OTBNDEL-PROXY-DIFF-IS-ENTROPY-NOT-BUS · G-OTBNDEL-SLOT-12ITEM · G-OTBNDEL-SLOT-S02 · G-PERF-PRINTK-INTERLEAVE · G-PERF-REPORT-EXECUTION-UNKNOWN · G-SHA-HWALT-DMAC2 · G-TRNG-MULTISITE-NAME-COLLISION · G-TRNG0-IS-APB-NOT-DWTRNG

### 1.7 以太网类工程 prj.conf 补充（eth_dwmac 配置耦合，★ 生成时必带）

- 涉及 eth_dwmac/mdio_dwmac/板载 PHY 时，prj.conf 必须带 `CONFIG_NET_TCP=y` 与 `CONFIG_SHELL=y` + `SHELL_BACKEND_SERIAL=n` + `SHELL_BACKEND_DUMMY=y`（驱动侧耦合缺陷，任何 eth1 工程都踩）。
- 网络配置类必须 `CONFIG_NET_CONFIG_INIT_TIMEOUT=0`；ARP 只能用“回包源 IPv4 == 对端地址”等价覆盖；只有以太网类工程开 SHELL。
详见 `ref-gen-board-overlays.md` §1.7。

### 1.8 外设使能类 overlay 模板要点（DTS/驱动耦合的硬约束）

> 完整正文见 `ref-gen-board-overlays.md` §1.8；下列编号即该节条目号。
1. 实例归属看 `compatible`，不看实例号连续性（SPI↔SPIF 配对）。
2. DW SPI 使能必须同时带 `&dmac2 { status="okay"; };` 与 `timing-calibration-disabled`。
3. “配对控制器”必须让渡引脚（`pinctrl-noinit` / `pinctrl-0 = <>`）；上游 master 做成 DT alias。
4. overlay 合并顺序即裁定顺序：某 dtsi 会重定义并置 disabled ⇒ final status overlay 放最后（G-ITEST-PFR-DTS-STATUS-RESET）。
5. `mboxes` 首格 = 该 consumer 在 `&mbox` 下的枚举序号，不是通道号（G-MBOX-CHANNEL-INDEX-SHIFT / G-ITEST-DUAL-RLOG-MBOX-INDEX）。

### 1.9 itest 平铺包（apps/itest）

> 适用：把 `projects/` 工程迁进 `apps/itest/<app>/cpuN/src/test_<id>/`（六件套 + `packs.cmake`）。
> 包格式、平台层/包分界、装配清单以 `apps/itest/810-MIGRATION.md` 为**唯一真源**，
> 这里只列生成期会踩的硬约束。

1. **`suite.yaml` 的 `adaptations:` 列表项必须单行**。yamlite 是受控 YAML 子集（只用标准库），
   不支持列表项跨行 plain scalar 续写。带续行时 `cli.py --check-all` 报
   `suite.yaml 无法读取：<file>:<line>: 多余的内容 …（缩进不一致？）`，**不是字段错误** ——
   排错先看续行，别先怀疑 schema。单行只需把整句写在同一行（可以很长）。
2. **每个包至少一个可枚举的 `ZTEST_SUITE` + `ZTEST`**。纯服务型包（如 `perf_peer`）不能只搬旧
   `test_main`：semantic 层要为每个套件生成稳定 case_id，会报
   `套件 '<x>' 在源码里没有可枚举的 ZTEST(<x>, <case>)`。入口改为
   `ZTEST(<suite>, <measurement>)` 包装原有 `run_*`（实测 cpu2 `perf_peer` 10 例、
   cpu1 `perf_crypto` 11 例）。宏生成用例（`#define TGT_ZTEST(item) ZTEST(item, item)`）可枚举，合法。
   **可枚举性还决定默认 `--peer-static` 的候选集**：套件全在 `#if` 内时静态枚举为空、只合成 `'*'`，
   运行期真实 inventory 对不上 ⇒ 该组从 `itest list` 静默消失（`KNOWN_ISSUES` **#203**）。
3. **device 指针定义必须跟着源文件走**：包内头文件写 `extern const struct device *x_dev;` 时，
   同核 app 的源码里必须有 `const struct device *x_dev = DEVICE_DT_GET(...)`。平台层只提供基线
   conf/overlay，**不提供各驱动的 device 实例**；丢了定义 = 链接期 `undefined reference`，而
   generate 阶段仍全绿（实例：`rtc_dev` / `trng_dev` / `trng0_dev`）。
   互斥包各自定义同名指针（`test_rtc` / `test_rtc_timer` 的 `rtc_dev`）时，`packs.cmake` 只能启用其一。
4. **Windows 下命令行分词必须保留转义引号**：`-D<宏>=\"D:\...\"` 里的 `\"` 是**字面引号**
   （`#include <宏>` 需要字符串字面量），只有**未转义**的 `"` 才是结构引号。若 generate
   （`--tables`）阶段两核同点报 `#include expects "FILENAME" or <FILENAME>`、app 对象 0，
   先查 `itest_pkg/registration.py::_split_command`，**别按"缺头文件/路径错"排查**。
   该函数已按此规则实现（`LOCAL(810)`），**不得简化回"剔除所有双引号"**。
5. 包目录只允许 `conf/`、`overlay/`；私有头平铺包根（包边界不允许跨包 include）；平台层与包
   overlay 的分界由 `dtsguard` 构建期强制 —— 详见 `810-MIGRATION.md` §包格式 / §平台层与包的分界。
6. **被动收帧的那一半必须 boot 期常驻 + 按 case 锁存**：双核组里框架**先让对核跑完整组**
   （`itest_rsync_start` 等到 START_ACK 才返回），之后才启动本核套件；且套件内用例顺序不保证。
   ⇒ 注册/使能放 `SYS_INIT(…, APPLICATION, <99)`（必须早于 `itest_stage_init` 的 `APPLICATION,99`
   拉起对核），每条 case 由主动核先发 `RESET(case 标记)` 清零、被动核锁存快照，用例只读自己的快照。
   **别等套件开始再注册、别在用例里读"当前累计计数"**（G-ITEST-PEER-BATCH-BEFORE-LOCAL）。
7. **平台通道不是空闲的**：driver_test cpu2 的 glue `echo_peer.c` 无条件编入，注册 cpu2 侧
   `perf_ch5` RX 并把 ≥64 B 帧回环到 `perf_ch6` ⇒ 复用这两个通道会收到"自己 ACK 的回环"；
   且 `mbox_linkedsemi.c` **每通道只存一个 callback**，同通道二次注册静默覆盖。
   新包占用 `perf_ch5`/`perf_ch6` 前先查**对核**有无回环服务（driver_test 在 cpu2 glue，
   crypto_test 在 cpu2 的 `perf_peer` 包；不在本核），并按"握手 ACK 走 perf_ch6 /
   锁存后停止接收" 规避（G-ITEST-PERF-CH-ECHO-OCCUPIED）。

8. **共享引脚（同一对引脚在两组功能间切换，如 i3c5/i3c6 既可作 I3C 也可作 I2C）由各包自理**：
   平台 DTS 在**持有该引脚的节点**上多声明一个状态（`pinctrl-names = "default", "pinmux_i2c";`，
   `pinctrl-0` = 原功能、`pinctrl-1` = 第二功能）；每个包在**自己组开始时**用本核 device 的
   `pinctrl_apply_state()` 切到所需状态，**必须放套件 setup**（不能放"第一个用例"：实测 ztest 按
   后定义先跑，源码顺序不可依赖）。组尾**不恢复**、**不加跨核 MODE_SET 消息**、**不挂框架钩子** ——
   下一组自己重配。跨核先后由框架保证（父组先让对核跑完整组并 ACK，之后才跑 cpu1 本地套件）；
   对核若全是 dispatch 套件（如 i3c），补一个非 dispatch 套件（`i3c_pins`, `class: safe`）在组内切回该侧引脚。
   目标 = 包级解耦：两类包不依赖对方代码与测试历史，唯一共享物是平台 DTS 的那个节点。
   实例：`test_i2c_pure_controller` 的 `ctrl_suite_setup`、`test_i3c_target` 的 `i3c_pins` 套件。

9. **dispatch 套件的失败标志/判词必须与计数一起按 `'E'` 快照，禁止由 ISR 路径复位**。target 以
   `'S'` 复位本项状态时，若复位函数同时清 `<x>_failed` / `<x>_fail_reason`，而它由收帧回调
   （ISR 上下文）调用，就会与 dispatcher 正在运行的套件**抢写**：主核发完 `'E'` 只隔 ~10 ms 就发
   下一项 `'S'`，套件本身要 15~30 ms ⇒ 复位可能落在 `TGT_EXPECT` 的 `snprintf` 与置位之间，
   得到**整套件 FAIL 而判词为空**；落在置位之后则把真失败**静默清成 PASS**。正确做法 = 失败标志/
   判词并入 `'E'` 事件快照（与计数同一份），或复位只由 dispatcher 在运行套件前做、ISR 只清计数。
   **别只快照计数**（G-ITEST-I2C-CPU2-DISPATCH-CASCADE）。

10. **搬核后逐条核 `conf/`：包 conf 在 `prj.conf` 之后加载，冲突键上包永远赢且不告警**。Zephyr 加载序
    `CONF_FILE`（平台 `prj.conf`）→ `EXTRA_CONF_FILE`（包 `conf/*.conf`），后者覆盖前者
    （`itest_app.cmake` 197-200 行注释）。从旧核搬来的包常带旧核 role 开关：把
    `..._OTBN_DELEGATION_SERVER` / `_CLIENT` 写死 `=n` 会静默关掉目标核 `prj.conf` 的 `=y`，依赖它的
    兄弟键（如 `..._OTBN_RSA_MBOX`，Kconfig 依赖 `LS_OTBN_DELEGATION_CLIENT || SERVER`）在 `.config`
    里**连行都不出现**，构建仍 rc=0。搬包清单：① `suite.yaml` 的 `conf:`/`overlay:` 列表逐文件看；
    ② 包 conf 里每个与目标核 `prj.conf` **同键**的行对值 —— 包 `=n` / prj `=y` 必改；③ 顺带清
    `suite.yaml` 头部注释与 `description` 里的旧核叙述（实例：`test_otbn` 仍写 "crypto_test / cpu2"，
    实际 `core: primary` = cpu1）。数值型覆盖（`CONFIG_ZTEST_STACK_SIZE`）可有意保留。
    （G-ITEST-PACK-CONF-OVERRIDES-PLATFORM）

11. **复制 app 目录改名后，`packs.cmake` 变量前缀必须同步改；`_dual` 行写字面 selection_id**。
    生成器按 `<APP 大写+下划线>_PACKS` 取清单（构建期由 CMake 经 `--packs` 直传；`--check`
    这类人工调用才回退读文本）。前缀不匹配时旧实现会退回"第一个 `*_PACKS`"，而 `_dual`
    仍按新前缀取 ⇒ **静默只剩单核栏**（i2c/i3c/mbox 两半全丢，表现为某包 conf 未进、
    `PINCTRL_DT_DEV_CONFIG_DECLARE` 未定义，configure 不报缺包）。现生成器已改为前缀不匹配
    **明确报错**；复制/改名时仍须同步 `set(<APPID>_PACKS_cpu1/_cpu2/_dual)` 的变量名。
    根因是 CMake **宏**里 `if(ARGC GREATER N)` 不可靠（`${ARGN}` 正常）⇒ 宏内一律用
    `if(NOT "${ARGN}" STREQUAL "")`。机制/隔离判据见 `debug-knowledge` common
    `cmake-macro-argc-unreliable.md`（G-CMAKE-MACRO-ARGC-FALSE /
    G-ITEST-APPID-COUPLING-DROPS-DUAL）。

12. **`selection_id` 是"全有或全无"的逻辑组，双核不对称启用当前不受支持**。同一 selection_id
    下 controller/target 多个包，`tests[selection_id]` 布尔对两核同时生效；`_dual` 展开要求
    恰好命中两核各一个包。把共享 id 的某一半塞进单核栏（另一边不加）⇒ 生成器仍把对核那个包
    装进计划，而该核 CMakeLists 只编本核列表 ⇒ 构建期权威表 FATAL「声明里的源码没有编译条目」。
    要"只在一核跑某半"：保留两半（另一侧 `skip()` 占位），或**整组移出** `_dual` 并为单核测试
    新建独立 `selection_id`/`core`；真不对称需改框架（G-ITEST-SELECTION-ID-ALL-OR-NOTHING）。

13. **包 overlay 不保证在 `EXTRA_DTC_OVERLAY_FILE` 的最后**：平台 `cpuN/CMakeLists.txt` 在
    `itest_app_configure` 追加包 overlay **之后**再 append `app.overlay`，而 `app.overlay` 顶层
    include 的 dtsi 含目标节点**完整定义**（`status="disabled"`）⇒ 包的 `status="okay"` 被冲回，
    只留下 dtsi 未定义的包属性（“改了半个”）。下游 = `DT_HAS_*_ENABLED=n` ⇒ 依赖开关被 Kconfig
    降级（日志有 `was assigned the value 'y' but got the value 'n'`）⇒ 驱动 include 目录不进 ⇒
    头文件预处理失败。判据 = 最终 `zephyr.dts` 节点 disabled 却带包属性；处置 = **优先不把
    `app.overlay` 显式 append 进 `EXTRA_DTC_OVERLAY_FILE`**（Zephyr 自动发现的 `app.overlay` 在
    `DTC_OVERLAY_FILE`、先于包 overlay，driver_test 两核即此），或显式追加后在平台层重述
    `status="okay"`（crypto_test/cpu2 的补偿写法），或把 dtsi 改片段
    （G-ITEST-PACK-OVERLAY-CLOBBERED-BY-APP-OVERLAY；顺序即裁定顺序见 §1.8 第 4 条 / `KNOWN_ISSUES` #199）。

14. **`suite.yaml` 的 `core:` 只写它真正参与编译的核（本核栏里没有它 ⇒ 别声明）**。`core:` 管"生成器在哪些核实例化"，
    `packs.cmake` 的 `_cpuN` 栏管"哪些源真的编进该核镜像"，两处**互不校验**。声明了本核清单没有的核 ⇒
    生成器照样实例化 ⇒ 该核权威表 FATAL「声明里的源码没有编译条目」，且包的 `conf/*.conf` 随之带进那个核
    （实例：cpu2 无 `zephyr,entropy` chosen，包 conf 的 `CONFIG_ENTROPY_GENERATOR=y` 直接编译失败）。
    迁移/合并时两处一起改；只有"同一源码树故意两核各编一份"才声明两个角色。
    （G-ITEST-PACK-CORE-DECLARED-VS-COMPILED；检查项 `qsh-test-validate` §1.11 第 10 条 / `KNOWN_ISSUES` #202）

15. **并包前先核目标核 ROM 预算**：cpu2 的 `sram_ro` 是板级 384 KiB（`0x10000000..0x10060000`），
    并入若干包后链接报 `region 'ROM' overflowed`，紧随的 `R_RISCV_GPREL_I truncated` 只是布局溢出连锁
    （不是代码/`--no-relax` 问题）。按 `budget.rom_kb` + 旧镜像余量先算总账；预算不足时扩展 `sram_ro`
    并同步收 `sram`（实测 `sram_ro` 412K / `sram` 348K、止于 `0x100BE000` 可解）。
    **别用"静态枚举出的用例数"估 text**：全条件编译的套件枚举为空、代码照编。
    （G-ITEST-CPU2-SRAM_RO-OVERFLOW / `KNOWN_ISSUES` #204）

> G-* 索引：G-ITEST-PLATFORM-DEV-DEFS-LOST · G-WIN-SPLIT-ALL-QUOTES-STRIPPED · G-ITEST-FLAT-PACK-YAML-LIST ·
> G-ITEST-PEER-BATCH-BEFORE-LOCAL · G-ITEST-PERF-CH-ECHO-OCCUPIED · G-ITEST-I2C-CPU2-DISPATCH-CASCADE ·
> G-ITEST-PACK-CONF-OVERRIDES-PLATFORM · G-CMAKE-MACRO-ARGC-FALSE ·
> G-ITEST-APPID-COUPLING-DROPS-DUAL · G-ITEST-SELECTION-ID-ALL-OR-NOTHING ·
> G-ITEST-PACK-OVERLAY-CLOBBERED-BY-APP-OVERLAY · G-ITEST-PACK-CORE-DECLARED-VS-COMPILED ·
> G-ITEST-CPU2-SRAM_RO-OVERFLOW · G-ITEST-PEER-REG-OFF-DROPS-CONDITIONAL-GROUP

## 2. 生成新 case（不改 C 代码）

新 case = 新建目录 + 三件套：
```text
tests/case_<速记>/
├── test.sh          # 从样板 case 复制，改 TEST_NAME 和头注释
├── controller.overlay / controller.conf   # 差异（如 I3C 速率）
└── target.overlay / target.conf
```
共享同一份固件源码，case 差异只体现在 overlay/conf/test.sh。

**变体：case 需要既有工程没有的源集时（"只增不改"扩展既有工程）**——不动既有 case/配置/CMake
既有行，给多 case 共享固件的工程加 case：应用目录新增 `Kconfig`（Zephyr 自动把它当
`KCONFIG_ROOT`）+ 工程 `CMakeLists.txt` **尾部追加**
`if(CONFIG_<X>) target_sources(app PRIVATE src/xxx.c) endif()` + 各 case 的 `*.conf` 写
`CONFIG_<X>=<case 号>`，固件按 case 号走运行时 switch。
- `build_test` 第 4 参 `conf` 本就是"追加 conf 文件"的透传口（`scripts/test_common.sh`），无需改公共脚本。
- **落地后必须回归验证 `ID=0` 的既有 case 仍以原样构建**：新增应用目录 `Kconfig` 会改
  `KCONFIG_ROOT`，属潜在爆炸半径（一次即可暴露配置漂移）。
- 比"每个 case 复制一套 app 目录"省数十个文件，也不必改 `common/`。

**变体 2：用 DT boolean 属性做 case 开关（替代 Kconfig 门控，★ G-NBI-1）**：工程 cpuN 无应用
Kconfig 根、不便新增时（新增会改 `KCONFIG_ROOT`，见上「变体」），用**设备树属性**做开关 ——
case 的 overlay 写 `&i3c5 { no-bus-init; };`，固件用 `#if DT_PROP(DT_NODELABEL(i3c5), no_bus_init)` 门控。
- **门控一律用值宏 `DT_PROP`，禁用 `DT_NODE_HAS_PROP`**：boolean 属性一经 binding（yaml）声明为
  `type: boolean`，gen_defines 对**所有实例**恒发 `<node>_P_<prop>_EXISTS 1`（值另发
  `<node>_P_<prop> 0|1`）⇒ `DT_NODE_HAS_PROP` 门控**恒真**、"开关被配置"根本没判。实测
  `is_secondary`（binding `type: boolean`）：未设值的实例也是 `_EXISTS 1` / 值 `0`；`no_bus_init`
  在没写该属性的 case 里同样 `_EXISTS 1`（数据源 = `build/**/devicetree_generated.h`）。后果 =
  **既有别的 case 被静默套上该语义**（强加 A/B 断言并判 FAIL ⇒ 改坏既有回归），且**编译期零告警、
  运行期照跑**。
- **断言同病**：`zassert_true(DT_NODE_HAS_PROP(node, prop), "overlay 没设 prop")` 恒真（实例
  `app_iwdg_cpu2_test` 的 `quick_enable` 前置断言）。判"写了/使能了没有"一律用值宏
  `DT_PROP(<node>, <prop>)`（= 0/1）。
- **改门控后必须核 ELF 反证**：`strings <elf> | grep <门控段专属串>` —— 该串在"未启用"侧的 ELF 里
  **必须不存在**（区分"真编译进来了"与"以为编译进来了"；首次实现即漏了这步、靠事后核 ELF 才逮到）。
  检查项见 qsh-test-validate §1.10y。

**★ 自带差异 conf 的 case：conf 必须命名 `case.conf` + `run_test.py` 按 case 启用 `build_conf`（G-I2CF-CASE-CONF-BUILD-CONF）**：
给工程加"需要专属开关 conf"的 case 时，case 目录下的差异 conf **必须命名 `case.conf`** —— 公共
`common/acquire.py::west_build` 只在 `AcquireSpec.build_conf=True` 时拼
`-DCONF_FILE=<src>/prj.conf;<tests/<case>>/case.conf`（文件名**写死 `case.conf`**、不吃别的名）。
且 `build_conf` 是**工程级开关、不是 per-case**：工程原 `build_conf=False` 时**所有** case 都只按
`prj.conf` 构建 ⇒ 新增 case 的开关 conf 进不了 `.config`、专属用例不编入 ⇒ 走 `run_test.py`/`run_all.py`
时该 case **全项 MISSING 假 FAIL**（而 `test.sh` 手工路径正常，故极易只在"回归时"暴露）。
**修法**：`build_conf` 按 case **是否存在 `case.conf` 动态取** ——
`build_conf=(tests_dir / case / "case.conf").exists()`（实例 `projects/i2cf_test/tests/run_test.py:360`）
⇒ 有 conf 的 case 带上、无 conf 的（如 `case_default`）保持不拼、逐字节不变。
**注意"全 case 有 conf"才可用常量 `True`**（如 `mbedtls_test` 11/11）；**部分 case 有 conf**（i2cf 2/9）
时**必须动态取** —— 否则常量 `True` 会让缺 conf 的 case 引用不存在的 `case.conf`。生成自带 conf 的
case 后**必须跑一次 `run_test.py`（非只跑 `test.sh`）**确认走的是同一构建。检查项 qsh-test-validate §1.10z。

**★ 单测项 case 与「多 case 批量」的判定取表（G-RUNTEST-MULTICASE-ITEMSET，**框架已修 **）**：
生成**项数远少于同工程其它 case** 的 case（尤其**只有 1 项**，如 `case_throughput`/`case_seq_soak`）是**允许**的。
曾有框架缺陷：`run_test.py` 在**多 case 批量**（`len(cases)!=1`）时对**所有** case 用工程默认 `TEST_NAMES`、
**忽略** `TEST_NAMES_BY_CASE` ⇒ 这类 case **全项 MISSING 假 FAIL**（而其串口其实双核 `PASS` +
`PROJECT EXECUTION SUCCESSFUL`）。**现已修**：把"按 case 取表"下沉到 `l2_spec()._judge`
（`TEST_NAMES_BY_CASE.get(ci.case, TEST_NAMES)`），**单跑与批量走同一路径**。⇒ 生成项数异常的 case 后
**批量跑即可**（不必再强制逐 case 单跑）；仅当遇到**未含此修复的旧 `run_test.py`** 时，才用 `--case <name>`
单跑兜底。机制与判据见 `qsh-test-run` §4.2 / `KNOWN_ISSUES` #60 增补。

## 3. 生成后自检 + 调试验证（必须做）

> **迭代期构建用 `-p auto`，不要每个 case 都走 `test.sh`**：`test.sh` 内部
> （`build_single_test`/`build_test`）固定 `-p always`（全量重建，单工程约 3.5 分钟、mbedtls
> 单 case 更久），而"验证能否编过"用 `west build -p auto -d <既有 build 目录>` 是秒级复用。
> 多 case 共享同一份源码时，先在**一个** build 目录把编译错误全部消掉，再逐 case 跑一次
> `test.sh` 做最终合规构建（`-p auto` 也会检测 `CONF_FILE`/`OVERLAY` 依赖变化自动重配，无需手动
> 删 build；SRAM 地址类 overlay 变更仍按 KNOWN_ISSUES #9 全量重建）。

1. `./test.sh` 双核编译通过（零失败）
2. 确认 DebugServer 在跑（qsh-debug §2），跑 `dbg_run.py --case <新case>`
   - load 后几秒内必须出 log/ztest 输出（无输出 → 直接判失败，见 §1.4 第 7 条）
   - banner 角色识别正确（CTRL/TGT 无 `?`）
   - 每项测试 `PASS - <name>`，双核同名项两核都 PASS
3. 单 PASS 不算：target 侧也必须出 `PASS - <name>`；双核都要
   `PROJECT EXECUTION SUCCESSFUL`（例外：i3c_dualcore 类 target test_main
   不返回的工程，TGT 无该行属设计，判 CTRL SUCCESSFUL 即可，`SPEC_REFERENCE.md` §6.2）
4. 失败时按 zassert reason 定位：`--raw` 看原始日志（`Assertion failed at
   <file>:<line> (<func>): <msg>`）→ 必要时 GDB 断点抓现场（qsh-debug §6）
5. 串口无输出/被刷掉时：`python scripts/dump_results.py --case <case> --json`
   读内存兜底取结果（`SPEC_REFERENCE.md` §6.2.2 / §6.4.3；TEST_NAMES 按链接序对齐 `KNOWN_ISSUES.md` #27）
6. 调通后：更新顶层 README.md 接线登记表、写问题总结存档、
   把新坑写进 `.claude/gotchas/INBOX.md`（沉淀归 keeper（延后））
7. 跑一次 `run_test.py` 一键回归，确认：
   - 报告落在 `reports/<日期>-<idx>/<project>_<case>/<driver>_test_report.{md,json}`
     （会话目录），内容含预期/实际列
   - 会话目录最外层 summary.md 有本 case 行（`SPEC_REFERENCE.md` §6.4.4，key `<project>_<case>`）
   - COVERAGE.md 所有测试项最终状态为 ✅（回归后对表）
8. **注册与同步（★ 生成收尾，清单见 SPEC_REFERENCE §6.4.5）**：新工程/case 的启用
   条目写入 `regression/cases.yaml`（唯一权威源），并同步 `CLAUDE.md` §2 清单与
   `(N)`（= cases.yaml 中该工程已启用的 case 数）、`README.md` §4 工程表 +
   §「外部接线记录」。漏同步 → 回归跑不到该 case / 清单与实际不符。
   工程 → run 脚本、单/双核**都由 `run_all.py` 派生，不需要登记**：脚本按目录约定取
   `projects/<proj>/tests/run_test.py`，双核由 `projects/<proj>/` 下 `cpu*` 子目录数判定
   （`_is_dual_core`，双核自动补 `--ctrl-uart/--tgt-uart`）。
   `PROJECT_SCRIPT` 只是**空覆盖表** —— 仅当某工程要用非默认脚本名时才加一行。
   （勿再按旧文档"改两张硬编码表"操作：表已被派生取代，见 `docs/rules.md` §3.2。）

## 4. 常见生成错误

生成后编译/烧录/运行出错时查 [ref-gen-errors.md](ref-gen-errors.md)（错误现象→根因→修法速查表）。

## 5. 坑沉淀要求

生成/调试过程遇到的新问题，往 `.claude/gotchas/INBOX.md` 追加一条；沉淀到对应 skill 速查表 + KNOWN_ISSUES 归 keeper。

## → 下一步（闭环链）

| 完成状态 | 下一个 skill | 触发条件 |
|---------|------------|---------|
| 工程/case 生成完成 | ★ qsh-test-validate | 自动转，不可跳过 |
| qsh-test-validate FAIL | 回本 skill 修模板 | FAIL 项存在 |
| qsh-test-validate PASS | qsh-test-run（首次验证） | 全部 PASS |
| 生成过程发现模板缺陷 | keeper（模板补漏） | 模板规则需改进 |

## 链路
> **输出**→ `qsh-test-validate` · **前置**← runner(STRATEGY_DEV) · **相关**→ skill-orchestrator
