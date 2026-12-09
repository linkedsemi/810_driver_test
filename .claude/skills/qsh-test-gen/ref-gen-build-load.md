<!-- ref: 参考文件，非 skill 本体；由同目录 SKILL.md 按需引用。
     拆分自原 SKILL.md §1.5，内容逐字保留。-->

# qsh-test-gen §1.5 构建/加载（完整正文）

> **定位**：承接 SKILL.md §1.5。test_common.sh 复用、board/入口选择、脚本样板残留、Popen 排空、构建注入开关等。

- `test_common.sh` 已通用化：设 `TEST_ROOT` 后 source，`run_test` 一把跑
- case 的 test.sh 三模式：`./test.sh`（只编译）/ `-g`（+GDB 加载运行）/ `-r`（仅加载）
- GDB 地址/串口全走环境变量（`GDB_SERVER_HOST/PORT`、`*_UART`），不硬编码
- **先定工程分型（单核/双核），再选 board 与加载函数**（权威矩阵 SPEC_REFERENCE §6.1.10）：
  - 单核 = 只有 cpu1 侧固件目录 → board `lsqsh_evb@1os/lsqsh/cpu1`、cpu1 入口
    `0x10000000`、test.sh 用 `build_single_test`/`load_and_run_single`（单遍烧录）
  - 双核 = 有 cpu1 之外的固件目录（`cpu0_*` 或 `cpu2_*`）→ board
    `lsqsh_evb@2os/lsqsh/{cpu1,cpu2}`、cpu1 入口 `0x100c0000`、test.sh 用
    `build_test`/`load_and_run`（两遍烧录）
  - **单核固件一律 1os 编译测试**（用户需求 #8）；用错分型 = 板级/入口错 → 固件不启动
- **入口地址不得从异型样板抄用**：单核 Python 脚本一律
  `TARGET_ROM_START = os.environ.get("TARGET_ROM_START", "0x10000000")`
  （`dump_results.py` 用 `int(os.environ.get(...), 0)`；默认值即 1os 入口，无需覆盖），
  双核显式给出 `0x100c0000`。从 2os 样板抄脚本最易漏改此常量 → `$pc` 设错 →
  固件根本没跑 → **串口 0 行**，与"固件/配置问题"同症状，极易误判。
- **★ 双核 cpu2 的镜像头装载地址必须 = ELF 链接基址（实测，G-ITEST-CPU2-HDR-EXEADDR）**：
  cpu2 走 RAM 镜像（cpu1 `boot_cpu2()` 读头 `exe_addr` → 拷贝 → 按该地址释放）时，两者由**不同配置项**决定 ——
  打包脚本按 `CONFIG_FLASH_BASE_ADDRESS` 写头（`header_merge_non_secure.py -a <FLASH_BASE>`），
  而 `CONFIG_XIP=n` 的固件链到 **`CONFIG_SRAM_BASE_ADDRESS`**。本板实测差值 0x60000
  （链到 0x10060000 / 头写 0x10000000）⇒ cpu2 在镜像头载荷区执行本应 0x10060000 的代码，
  全部寻址整体偏移，走不到 announce/ready，形貌 = **cpu2 串口 0 字节 + cpu1 `peer NOT ready (rc=-116)`
  + SHMEM 就绪魔数恒 0**。
  **纪律**：双核 cpu2 每次改 `XIP` / ROM 节点后，核对 `readelf -h <cpu2.elf>` 入口与镜像头
  `exe_addr` **逐值相等**；不等时修地址（XIP=n 让头跟随 SRAM 基址，或 cpu2 恢复 `XIP=y` 落回
  既有 0x10000000 约定），**别从 cpu2 固件/串口/握手层查起**。现场判据：`PC - (链接基址-头地址)`
  能命中 ELF 符号。复验可只改**生成物副本**的头 + 重算校验再烧（不动源码，隔离变量）。
  领域招式见 debug-knowledge zephyr 域 `image-header-load-addr-vs-link-base.md`。
- **脚本复制后必须改的样板残留**（逐项核对，漏一项即出上面这类假故障）：
  - `dbg_run.py`：`TESTS_DIR` + `TGT_BANNERS`/`CTRL_BANNERS` 文案（残留上一驱动
    banner，如 "CPU1 TRNG" → 角色识别全 `?` 并误报 "no firmware banner seen"）
  - `dump_results.py`：`TARGET_ROM_START`（同入口规则）+ `TEST_NAMES`（必须=
    **本工程自己的 ztest 链接序**；残留他工程名 → mem 兜底读本工程内存槽却按他
    工程名映射 → **假 PASS**，见 KNOWN_ISSUES #59）
  - `run_test.py`：`BOARD`（单核必须 `@1os/lsqsh/cpu1`）+ `TARGET_ROM_START`；
    连接/打印文案不得残留他工程名（如报告头写别的驱动名）；删除样板遗留的死常量
    （残留 2os 常量会误导后续改动）；`date_str` **必须在构造 `DualRunSpec(session=…)` 之前赋值**
    —— 闭包在赋值前捕获它时，**不带 `--session-dir`** 会抛 `NameError: name 'date_str' is not defined`
    （带参则正常，极隐蔽；静态判据 = AST 首次 `Assign` 行号 ≤ 首次 `Load` 行号，见 ref-gen-errors）
  - `test.sh`：`TEST_NAME` + 头注释各字段（§2）；**board 一律走 `SINGLE_BOARD`/`TARGET_BOARD`
    变量（或 `build_single_test`），禁硬编码 `lsqsh_evb@...`**——硬编码 2os 板级却走单核
    `load_and_run_single`（`$pc`=1os 入口）即与入口常量错配的**同族坑**（KNOWN_ISSUES #57）
  范本 = 已迁移单核工程（otbn_test / otbn_selftest / mbedtls_test）。
  - `dbg_run.py` **capture 轮必须持续排空 gdb stdout**（模板硬要求）：
    `Popen(gdb, stdout=subprocess.PIPE)` 后整个采集窗**不读该管道** ⇒ Windows 管道缓冲写满 ⇒
    gdb 阻塞在写 stdout ⇒ DebugServer 会话停摆、目标中途 halt ⇒ **长用例尾部证据永远采不到**
    （串口只剩 boot banner + `START - <name>`，SUMMARY 恒 `ZT_BOOT seen`），而 RAM 里结果其实正确。
    模板固定写 **drain 线程**（`for ln in proc.stdout: gdb_out.append(ln)`）+ **`proc.wait()`**，
    禁用"窗口结束才 `communicate()`"。见 KNOWN_ISSUES #97 / qsh-test-run §3。
  - `dbg_run.py` **prime / 单遍轮收尾也不得用 `communicate(timeout=)`**：
    `Popen.communicate()` 在 `input=None` 时**会 close stdin 并置 `self.stdin=None`** ⇒ 超时分支里
    `proc.stdin.write("\x03")` 抛 `ValueError: I/O operation on closed file` ⇒ 落进 `except: proc.kill()`
    ⇒ **gdb 被 kill（非 interrupt+detach）、留连接残留**（违反 qsh-debug §2.3）。实测
    `dbg_run.py::flash_once` 的 prime 轮曾即此缺陷（**capture 轮用 drain 线程 + 定时写 stdin，是对的**）。
    **模板现状（已修，23 份 live 模板）：prime 轮也走 drain 线程 + `proc.wait(timeout=…)`
    + 定时写 `\x03` + `detach`**；新工程照抄，别回退。见 KNOWN_ISSUES #101 / qsh-debug §2.3 / ref-gen-errors。
  - `dbg_run.py` **输出编码兜底**（★ 实测中断采集）：`--raw` 逐行 `print(ln)` 串口原始行时，
    Windows 控制台默认编码可能是 GBK，固件日志只要含非 GBK 字符（如 `↔` U+2194）即抛
    `UnicodeEncodeError`、**脚本当场退出 rc=1，后续 RAW 输出全丢**（SUMMARY 因先打印而幸存）。
    模板统一在启动时 `sys.stdout.reconfigure(encoding="utf-8", errors="replace")`，或把
    `print` 包在 `try/except UnicodeEncodeError`。见 KNOWN_ISSUES #91。
  - `dbg_run.py` **串口 reader 读异常必须重连，禁 `except Exception: break`**（★ G-ITEST-CAPTURE-READER-DIES-MIDRUN）：
    reader 线程一旦静默退出，主线程只看到 `text()`/`raw` 冻结，会照常等满采集窗并把几十字节
    （命令回显 + 组横幅）当"本轮全部输出"落盘，形貌酷似"板子无输出/固件挂死"。
    **判据**：切片只有回显 + 组横幅、raw 字节数冻结，而另开一个只读探针能读到后续数据 ⇒ reader 已死。
    模板写法 = 读异常时 `close()` 后 `open()` 重连、打印错误、继续循环；报告写"该段证据丢失"。
    与 #97（gdb stdout 未排空、RAM 结果仍在）区分，见 KNOWN_ISSUES #193 / qsh-test-run §3 第 13 条。
  - **烧录命令按核核产物名**（★ G-ITEST-CPU2-WRONG-ARTIFACT-BRAM-XIP）：2os 组合固定为
    cpu1 `zephyr_flash_bram_xip_*.bin@0x08000000` + cpu2 **非 bram** `zephyr_flash_*.bin@0x08100000`；
    cpu2 误用 `*_bram_xip_*` 时其装载 stub `exe_addr` 落在 cpu1 XIP SRAM 内，`boot_cpu2()` 覆盖
    cpu1 RAM（两段 bootrom + `boot_cpu2: address:` 截断 + cpu2 串口 0 字节）。见 `qsh-test-run` §8 /
    `apps/itest/TEST-GUIDE.md` §3。
  - `dbg_run.py` **加载一律内联 gdb，禁委托 `<case>/test.sh -r`**：委托版把
    `TEST_BUILD_DIR` 钉在工程内、`TEST_ROOT` 从 `test.sh` 自身位置反推 ⇒ **构建目录无法隔离**
    ——想"构建到工程外"就得把 `test.sh` 与源目录一起镜像，否则 `bash: test.sh: No such file`
    秒退（0 行、`boot=False`）。`app_iwdg_cpu2_test` 是现存的唯一委托版实例；需隔离构建时把产物
    stage 到镜像，改用**内联 gdb 的通用 `dbg_run.py`** 驱动（cpu1 `0x100c0000` / cpu2 `0x10000000`
    同址）。当前**未**提供 `CASE_SCRIPT` env 覆盖口（与 O-14 构建注入开关同族，待定）；建议把
    该项目脚本对齐本模板。
- **可选 overlay / conf 的"可空"必须靠存在性判定，不能靠 `realpath` 的退出码**（★ G-TESTSH-REALPATH-OPTIONAL-OVERLAY）：
  GNU `realpath`（**无 `-e`**）对**末尾不存在的文件**仍打印该路径并**退 0** ⇒
  `X="$(realpath … 2>/dev/null || echo "")"` 里的兜底**永不触发**，空期望变成把不存在的
  `app.overlay` 传给 `-DDTC_OVERLAY_FILE` ⇒ 构建在设备树预处理阶段报
  `fatal error: …/app.overlay: No such file or directory`（形似源码/DT 缺失，实际是脚本兜底失效）。
  模板写法：`if [ -f "<path>" ]; then X="$(realpath "<path>")"; else X=""; fi`
  （`build_test`/`build_single_test` 对**空** overlay/conf 不追加 `-D`，见 `test_common.sh:197/507`），
  或直接用 `realpath -e`。判据：`realpath <不存在的文件>; echo $?` 退 **0**（`-e` 退 1）。
  同族 KNOWN_ISSUES #107；校验项 `qsh-test-validate` §1.7。
- **凡 `Popen(stdout=PIPE)` 都必须持续排空（判据见 `SPEC_REFERENCE` §6.11.1）**：
  不止 `dbg_run.py` —— `common/**` / `regression/**` / 各 `tests/scripts/**` 全在范围内。
  同一函数内 `Popen(stdout=PIPE)` 后整段窗口不读该管道 ⇒ 缓冲写满 ⇒ 子进程写 stdout 阻塞
  （gdb 卡住即 DebugServer 会话停摆）；收尾用 `proc.wait()`，**禁用 `communicate()` 驱动**
  （它会 close stdin，见 qsh-debug §2.3）。**新增任何 `Popen` 后跑一次防线脚本
  `scripts/scan_pipes.py`**（扫 LIVE 调用点，非零退出即缺陷；**已迁入 `scripts/`**，
  原先在 `tmp/` ⇒ 被清理即静默失去防线）。
- **`test_common.sh` 的三个构建注入开关（起可用，**勿再自建 `west build`**）**：
  `build_test`/`build_single_test` 新增 **`EXTRA_CMAKE_ARGS`**（任意 `-D` 透传）、
  **`BOARD_OVERRIDE`**（跳过 `_detect_board` 的目录名判板）、**`CONF_MODE=replace`**（只用第 4 参
  conf、不拼 `<src>/prj.conf`）三个 env 开关（默认全空 ⇒ 既有调用路径逐字节不变）。
  #70「无 `-D` 透传口」与 #76「无法整体替换上游 conf」两个痛点已解 ⇒ **新工程直接用开关**，
  不要每 case 自建 `west build` 片段（历史上的自建函数是开关出现前的权宜做法，且极易照抄
  硬编码 `-b lsqsh_evb@...`，正是 §1.5 禁的）。
- **`-D` 不是万能的：源内无条件 `#define` 会覆盖它；`--gc-sections` 会删掉无人引用的 TU**
  （★ G-ITEST-PERF-DEFINE-GC）：复用外部 sample 时若源码里有
  `#define X KB(256)`（无 `#ifndef` 守卫），命令行 `-DX=...` 只是先注入、随后被源内定义覆盖
  ⇒ 值仍取源码默认。整合副本先加 `#ifndef` 守卫。另：没人调用的 TU 会被
  `-ffunction-sections` + `--gc-sections` **整块回收**，链接打印的 text/BSS **不含它**
  ⇒ 需 `__attribute__((used, retain))` anchor 或在命令表里引用；判"代码是否真的进镜像"用
  `nm <elf>` / map，别用编译成功推断。招式 `debug-knowledge` common 域
  `compiler-define-override-and-gc-sections.md`。
- **集合拆/合后，被移走的 `.c` 可能仍为保留文件定义着全局符号（★ G-ITEST-SET-SPLIT-SHARED-SYMBOL）**：
  从整合集合（`integrated/sets/<set>/cpu*/CMakeLists.txt` 的 `target_sources`）里拿掉一个源文件时，删的是**文件**，
  而它可能正定义着**保留 TU** 使用的全局数据/符号（缓冲区数组、配置结构等，头文件里往往只有不完整声明）
  ⇒ **构建期零告警，只有链接期一条 `undefined reference to '<sym>'`**。归属**按符号判，不按主题判**
  （"加密/非加密"这类目录分类 ≠ 符号归属，不能据此逐文件搬）。判据（二选一，链接更权威）：
  ① 拆/合后**真链接一次**，`rc=0` 才算过；② 对**保留 TU 的 `.obj`** 批量 `nm -u` 取未定义符号，与
  被移走 TU 的 `nm`（定义类 `T/D/B/R`）求交集，非空即漏搬。**正反自测（实测 obj）**：
  `perf_trng.c.obj` / `perf_flash.c.obj` 均 `U perf_buf`、`perf_buf.c.obj` 为 `B perf_buf` ⇒ 交集命中（不漏）；
  `trng_test.c.obj` 无 `perf_buf` ⇒ 不误报。真实案例：`itest_all/cpu1` 去掉加密侧后
  `undefined reference to 'perf_buf'`（定义在 `perf_test/cpu1_perf_test/src/perf_buf.c`），补回该源文件后 `rc=0`。
  校验项 `qsh-test-validate` §2。
  **同一判据的另一形貌：被移走的 TU 是"函数提供方"，保留 TU 用 `extern` + `SYS_INIT` 注册它
  （★ G-ITEST-PERF-PROXY-SRC-WITHOUT-DT）**：`itest_all/cpu1` 的 `perf_proxy.c` 因本 set
  overlay **有意不声明** `perf_ch7`/`perf_ch8`（其 `MBOX_DT_SPEC_GET` 编译期即失败；补上会把 4 KB
  MBOX carve-out 从 3960 B 撑到 5032 B）必须移出 `target_sources` —— 此时**只删源文件不够**：
  `src/itest_stage.c` 的 `SYS_INIT(perf_services_init, 60)` 仍 `extern int perf_proxy_server_init(void);`
  并调用它 ⇒ 链接报 `undefined reference to 'perf_proxy_server_init'`。**纪律**：删 TU 前
  `grep -rn "<该 TU 的导出符号>" <set>/`（含 `src/`）。源在 `projects/` 的 TU 在本 set 内**只有引用**、
  无定义（`main.c` 不编入）⇒ 命中即引用点；源在 set 自己的 `src/` 时先排除定义那一处再判。
  命中后**二选一，不许只做一半**：① 保留该 TU（改 overlay 补它要的 DT 节点，先核预算）；
  ② 删 TU 并**同批**清掉引用点（`extern` + 调用/注册）。判据仍是"重建后**链接期**通过"：
  **编译期报错消失 ≠ 处理完**。实测：`itest_all/cpu1` 现有 `perf_telemetry_init` 被
  `src/itest_stage.c` 引用且其 TU 在 set 内（命中但无需处置）；`perf_proxy_server_init` 0 命中
  （TU 与引用点都已移除）⇒ 判据不误报。
- **`build_single_test` 的 `CONF_FILE` 是"追加"语义，不能表达"整体替换"**（复用上游 test/sample 时必看）：
  它在 `<src>/prj.conf` 存在时拼 `-DCONF_FILE=<src>/prj.conf;<conf>`。**复用上游 test/sample**
  且需 `-DCONF_FILE=<上游非 prj.conf>;<增量>`（整体替换，上游 `testcase.yaml` 的语义）时**不能用它**——
  否则带回上游 `prj.conf` 的错误分型 → 编译失败。改用本工程 `case_*/test.sh` 直接调
  `west build -b "${SINGLE_BOARD}" <src> -DCONF_FILE="<上游 conf>;<810 增量 conf>"`（仍走
  `${SINGLE_BOARD}` 与 `print_launch_json_single`/`load_and_run_single`，不硬编码板级）。
  见 qsh-test-validate §1.9j / KNOWN_ISSUES #76。
- **未注册模块就地注册（免 CLI 参数）**：模块未进 `zephyr/west.yml` 时，在应用 `CMakeLists.txt` 的
  `cmake_minimum_required` 之后、`find_package(Zephyr)` **之前** `set(EXTRA_ZEPHYR_MODULES "<绝对路径>")`
  （`zephyr_module.cmake:39` 此刻读该变量；**放之后无效**）——`test.sh`/`run_test.py`/手工编译三路径
  免传参、自动一致。见 KNOWN_ISSUES #77。
- **合并 set（`integrated/sets/<set>/cpu*/`）必须自己接住项目 Kconfig，否则项目符号是"不存在"而不是"取默认值"（★ G-ITEST-MERGED-KCONFIG-NOT-SOURCED）**：
  Zephyr 只 source `<APPLICATION_CONFIG_DIR>/Kconfig`（`zephyr/cmake/modules/kconfig.cmake:65-76`，
  显式 `-DKCONFIG_ROOT=<file>` 优先）。set 目录没有 `Kconfig` ⇒ **应用整棵符号树缺席** ⇒
  源码里 `#if CONFIG_<APP_SYM>` 预处理取 **0**（`-Wundef` 未必开，不报警），判据/门限被**静默编译掉** ——
  形貌与"该开关本来就默认 off"完全一样：`rc=0`、无 error、无 warning。
  实测 `itest_all/cpu2`（`CMakeCache` 的 `APPLICATION_CONFIG_DIR` = set 目录）编入了
  `i3c_controller_test.c`，而 `CONFIG_I3C_TEST_WDR_{MIN,MAX}_CRITICAL_NS` /
  `..._NACK_BOUNDARY_CHECK` 在生效 `.config` 与 `autoconf.h` 里 **0 命中**（同一源码的 standalone
  工程为 `0/0/y`）⇒ **WDR 窗口门限与 NACK 边界判定被编译掉**，合并集 27/35 与 standalone 35/35
  的**严格度不同，不能当同一判据比较**。
  接法：set 目录放一个 `Kconfig`，**只** `source "<工程>/<cpu>/Kconfig"`（那份本身已
  `source "$(ZEPHYR_BASE)/Kconfig.zephyr"`，别再自行 source 一次），或构建时传
  `-- -DKCONFIG_ROOT=<工程>/<cpu>/Kconfig`（该变量优先级最高）。**只把项目 `prj.conf` 加进 `EXTRA_CONF_FILE` 不够** ——
  那只是给"已存在的符号"赋值；符号树缺席时该赋值落到未定义符号（kconfiglib 只在**有赋值**时才告警，
  像本例这样"只是没被 source、也没人赋值"的，**构建日志一片干净**）。
  **`set(...)` 的位置有强约束**：`KCONFIG_ROOT` 必须在 `find_package(Zephyr)` **之前**赋值才生效
  （该变量由 `find_package` 内部读取，写在之后是**静默 no-op**）；改完 `CMakeLists.txt` 直接
  `-p auto` 重建即可 —— CMakeLists 变更会触发重跑 cmake 并重生成 `zephyr/.config`（实测 mtime 刷新），
  **无需删 build**。但必须核 `.config`/`autoconf.h` 里项目符号已出现（见下"核对"），
  否则"改了"与"没改"在构建日志上无差别（已修 + 上板验证，见 `KNOWN_ISSUES` **#136**）。
  核对：构建后 `grep -E "CONFIG_<工程前缀>_" <build>/zephyr/.config`，缺失即未接入；
  校验侧 `qsh-test-validate` §2。
