<!-- ref: 参考文件，非 skill 本体；由同目录 SKILL.md 按需引用。
     拆分自原 SKILL.md §1 前置检查，内容逐字保留。-->

# qsh-test-run §1 前置检查累积陷阱（第 4–23、25–30 条）

> **定位**：承接 qsh-test-run §1 的日期化偶发陷阱（G-*）。SKILL.md §1 保留
> 五步检查、磁盘满规则、最高频三条（GDB attach / 并发重建 build / 外部环境告知）
> 与每条一行判据；**本文件是该编号的完整正文**。
> **第 1–3 条与第 24 条只在 SKILL.md §1 正文**（最高频、每次跑测试都要看）。
> 命中下列词时按编号 Read 本文件：镜像 md5 / A/B 变量未到产物 / 负向证据 /
> 共享树漂移 / 合并 conf / 任务书 vs 磁盘 / 日志模式与级别 / 预处理 #if /
> 构建校验窗口 / 执行介质 XIP vs SRAM / 基线镜像 / 跨核控制通道 / 用例改名或 MISSING /
> 模块目录名 / case 名 vs 磁盘配置（baseline 不等于关 heap）/ 只重建一核或复用现成 bin / 现成 bin 的 sha 是否还在盘上。


## 第 4 条

**A/B 复测前逐核核镜像 md5：变量没改到产物 = 该核本轮无自变量（G-AB-VARIABLE-NOOP）**：
记录 md5 不只是"结论归属"，还要**在开跑前与上一轮逐核比对**——某核 md5 与上轮**逐字节相同**
⇒ 该核的"改动"本轮**没有产生自变量**，其"前后一致/无差异"**无信息量**，结论只能归到 md5 变了的核。
实测：删掉 `&i3c6_scl_pj08`/`&i3c6_sda_pj09` 只含 `drive-push-pull` 的 pad 块是 **no-op**
（板级 `lsqsh_pinctrl_fixed_pinmap.dtsi` 默认即 `input-enable; drive-push-pull`）⇒ cpu1 **重新构建过**
（mtime 10:44:00 → 11:06:57）而 BIN `568fbd83…` 与上轮逐字节相同，只有 cpu2（`d3ea6939…` →
`324dc1c6…`）变了。**别只看"我改了 overlay"就当变量**；
多核工程逐核比，别拿整套镜像变没变代替。取 md5 时**按文件名认核**（`*cpu1*.bin` / `*cpu2*.bin`），
别把 `image_md5.txt` 的**行序**当 cpu1/cpu2 顺序 —— 各轮行序并不一致，按行序取会把 cpu1 的哈希
记成 cpu2 的（本轮复算即踩，`6ac9d06e…` 是 cpu1）。方法 `debug-knowledge` common 域
`ablation-prove-variable-differs-first.md`。
**边界：md5 只对"被观测核的消费路径"成立** —— 某核 md5 与上轮逐字节相同，**不等于**改动没编进去：
改动落在**请求方**路径时，只做响应方的核根本不调用它 ⇒ `--gc-sections` 整段丢弃，obj 确已重编
（obj mtime 晚于源 mtime）而 BIN md5 不变（实测 `itest_peer.c` 的 `req_cb` / 请求函数在 cpu2 的
`nm` 0 命中、cpu1 是 `T`/`t`）。⇒ 判"改动是否到产物"用 **obj mtime + 符号是否被判死**，
md5 判据只用于**该核确实消费该代码**的情形。与 `qsh-test-validate` §2「消费/执行核」条目互为同族。

## 第 5 条

**`Memory region` 表的值会"逐字不变"—— 判"改动是否编进去 / 还剩多少 RAM"读 ELF，别读表（G-ZEPHYR-MEMORY-REGION-TABLE-ROUNDED）**：
链接末尾那张表**按 KB 打**（RAM 一栏），且 cpu2 链接脚本在最后一节 `.last_ram_section` 之后
`ALIGN(4096)` 才定 `_image_ram_end` ⇒ **几十~几百字节的增减在表里看不出来**。实测给 cpu2 新编进
`itest_reset.c`（bin **+584 B**）、两核 bin md5 均已变，表仍打 `RAM: 372 KB / 376 KB 98.94%`、
cpu1 仍 `ROM 286464 B / RAM 308 KB`（与改动前逐字相同）⇒ 曾据此误判"改动没编进去"。
它与上面那条 md5 判据**同族**：都会给出"改动没到产物"的假信号。
**判据**：余量 / 末地址读 ELF —— `riscv64-unknown-elf-size -A <elf>` 取 `.last_ram_section` 的
addr+size，或 `nm` 查符号，或逐核比 bin md5；表里的 KB 只当量级。
（实测 cpu2 真实余量：区 `0x10060000 + 376K = 385024 B`、内容末尾 `0x100BCFF8`、used 380920 B
⇒ **4104 B**；表上"4 KB"只是巧合接近，不可当精确值。）

## 第 6 条

**"改了之后再没复现"≠"修复生效"—— 要写"已修复"必须先证明错误分支被走到（G-FIX-NO-REPRO-NOT-PROOF）**：
22 轮 `itest run i3c_controller` / `run all` / `run safe` 都正常回 shell、cpu1 从未进入
`__soc_handle_all_irqs` 重放，表面上"整核焊死已修好"；但全会话 **0 条**该驱动错误路径的
`LOG_ERR`、也没有错误路径的步骤行 ⇒ **"修复起效"与"本轮根本没触发那个 bug"在证据上无法区分**。
判据：结论只能写"**本轮未复现**"；要写"已修复"必须给出**错误分支真被执行**的信号（该分支日志 /
状态计数增量 / 故障注入命中），否则显式标注"**错误路径未被覆盖**"。
**同一镜像上既有的 flaky 仍在**（16 B 边界 33~34/35）时，别把它读成"修复引入的回归"——
两条各归各的（边界见 §5 i3c 段）。方法论 `embedded-debug` §3.4。

## 第 7 条

**A/B 变量必须到达"真正使用它的 TU"——宏作用域会把它静默限在 app（G-AB-VARIABLE-SCOPE-NOOP）**：
`target_compile_definitions(app PRIVATE <X>=1)` 只作用于 **app 目标**；若被观测行为由**库目标**产出
（如 ztest 的 `START -`/`PASS -` token 由 `zephyr/subsys/testsuite/ztest/src/ztest.c` 打印），
该 TU 的编译命令**从来不含**这个宏 ⇒ 定义/删除它都是**结构性 no-op**（重编后 BIN 逐字节相同）。
判据：在 `<build>/compile_commands.json` 里找**真正消费该宏的源文件**的编译行，确认含 `-D<X>`；
或设一个本应出现的可观测效果（如本地逐项行从 0 变正）作**前提校验**。要让宏覆盖库 TU 就用
`zephyr_compile_definitions()`（全局）或其它能作用于 ztest 目标的方式。
方法见 `debug-knowledge` common 域 `ablation-prove-variable-differs-first.md`。

## 第 8 条

**同一陷阱的第二个面：按"线程名"做排除判据会失效；宏生效可用"三段链"自证（G-AB-VARIABLE-SCOPE-NOOP 增补）**：
`k_thread_create()` 传 `NULL` 名字时 `k_thread_name_get()` 返回 **`""`**（不是入口函数名、也不是创建者名）
⇒ `strcmp(k_thread_name_get(t), "<期望名>") != 0` 对**真正跑套件的线程**恒成立（实测叫 `i3c_target`
的是另一个只做 `k_thread_join` 的线程，跑 35 个套件的是它建的无名 `dispatcher_thread`）——
按线程区分要用 `k_thread_name_set()` 显式命名，或改用上下文标志。
**"宏真的到达库 TU"的三段链（已验证模板）**：预处理 `<lib 源>.i` 含该符号 **28 处** →
`<lib 源>.obj` 对它是 **`U` 引用** → 最终 ELF 为 **`B` 定义**；运行期**该核本地逐项行 0 条**
（上一轮同判据各 35 条）而对端仍收到 **70** 条 START ⇒ 门控生效且中继未断。三段缺一（尤其只看
`.i`）都不能排除"宏只到了 app 目标"。

## 第 9 条

**A/B 变量确已到达被测代码、结果不变 ⇒ 该假设被排除，别重复同一单变量（G-ITEST-I3C-IRQPRIO1-NO-EFFECT）**：
"到达"要分段自证：① 配置进了构建产物 —— 生成 `zephyr.dts` 里确实是新值（当轮 overlay 写
`&i3c6 { interrupts = <I3C6_IRQN 1>; }` ⇒ 生成 dts 为 `interrupts = <0x75 0x1>`；板级默认是 7，
故该值能区分"应用了"与"回落到默认"）；② 消费端
真的读这个值 —— 用它的是被观测路径（实测驱动 `i3c_linkedsemi.c:2979` 的
`DT_INST_IRQ(id, priority)` 接线到 ISR），不是另一条路径的常量。两段都成立而结果只在**噪声范围**
变化（同镜像两轮 27/35、29/35 vs 基线 28/35，失败族相同 —— 同一 16 B 边界族、个别项按轮次轮换；
无 panic/fault，`<err>` 条数与基线逐核相同、均属负路径用例）⇒ **该假设（中断优先级抢占）排除**，
写进报告、别再跑同一单变量。
边界：排除一个假设 ≠ 找到根因；结论只覆盖"这个自变量 + 这个镜像"。下一步换成**另一个可到达的**
单变量（本例建议 cpu2 的 `CONFIG_LOG_MODE_MINIMAL`，它与"日志级别"是两件事，见下一条）。
证据 `integrated/runs/2026-10-28-i3c-irqprio1/`（`image_md5.txt`、`cpu{1,2}_decoded.log`、`events.log`）。

## 第 10 条

**`CONFIG_LOG_DEFAULT_LEVEL` 只兜未显式声明级别的模块 —— 想用它"关掉 INFO"多半没到被测路径（G-LOG-DEFAULT-LEVEL-OVERRIDDEN）**：
模块级显式级别优先于全局默认：`LOG_MODULE_REGISTER(x, LOG_LEVEL_INF)` 的常量级别（实测
cpu2 `src/logmod_i3c_target.c:9`），以及子工程 prj 片段带来的模块级 Kconfig（实测
`CONFIG_DMA_LOG_LEVEL=3` 来自 `projects/dma_test/cpu1_dma_test/prj.conf:12` 的
`CONFIG_DMA_LOG_LEVEL_INF=y`），都不受 `CONFIG_LOG_DEFAULT_LEVEL` 影响。实测 cpu2 把它设成
`=1` 后 `.config` 确为 1，而 `i3c_slave_test` 的运行期 INFO **152 条**前后逐条相同，只少了
`spi_nor` 7 + `qspi_ls` 3 共 **10 条开机期** INFO ⇒ "降低日志量"这个自变量只覆盖了那 10 条。
**判据（改完必做）**：按模块数行 `grep -c '<inf> <module>:' <日志>` 前后对比，或
`grep -a '<该模块消息串>' <elf>` 核字符串是否还在；**只看 `.config` 会得出"已关闭"的错误结论**。
级别（level）与模式（`LOG_MODE_MINIMAL` 等）是两件事，换变量时别混。
方法与处置 `debug-knowledge` zephyr 域 `log-level-default-vs-module-override.md`。

## 第 11 条

**合并 conf 是"并集 + 后者覆盖"：从自己的 `prj.conf` 删一行 ≠ 关闭开关（G-KCONFIG-UNION-DELETE-NOOP）**：
合并集把 N 个子工程 `prj.conf` 依次并进 `EXTRA_CONF_FILE`（实测 `integrated/sets/itest_all/cpu2/CMakeLists.txt:29-40`），
自己的 `prj.conf` 排在**末位**（优先级最高）；**删掉自己文件里的一行不会撤销前面文件设过的 `=y`**。
实测 cpu2 删掉 `CONFIG_{AES,SM4,SHA256,SHA512}_CLOCK_RESET=y` 四行后：构建日志
`No change to configuration`、`.config` 仍 `=y`、bin md5 与基线**逐字节相同**（`441446c6…`，归档 6 份
`image_md5.txt` 同一值）、
运行期 `mtval 0x40022014` 的 fault 仍 **11 次** —— 那四行来自
`projects/perf_test/cpu1_perf_test/prj.conf:58-61`。**判据（刚改过 conf 必做）**：
① 构建日志**不该**出现 `No change to configuration`（= 合并结果与既有 `.config` 完全相同；
无改动的重编译出现它是正常的）；② 核 `.config` 的目标状态（要关必须是 `# CONFIG_X is not set`）；
③ 逐核 bin md5 与上轮比。要关就在**最后合并**的那份里写 `# CONFIG_X is not set`，**不是删行**。
机制 / 双向自测 / 修法见 `KNOWN_ISSUES` **#145**（同族 #76「`CONF_FILE` 追加语义」）。

## 第 12 条

**任务书说"已改 / 已删"时先核磁盘与镜像 —— mtime 只证明"写过"（G-ITEST-TASKSHEET-CLAIM-VS-DISK）**：
任务书写的是**意图**，`integrated/` 又由多会话并发编辑 ⇒ 改动可能没落盘、被回退，或只改了**引用**
（哪些文件参与构建）没改**实现**。实测：称 `integrated/core/itest_shell.c` 已加 `lost=`，而 `cmd_peer`
仍是旧 `printk`（`:56`）、`integrated/core/` 无 `rlog_lost` 调用、两版 ELF 均无 `lost=%u` ——
文件 mtime 却与两个 overlay 同批。**三条判据**：① 源 `grep -n` 任务书点名的**实现文本**（不是看文件在不在）；
② 镜像 `grep -a '<特性串>' <实际加载的 ELF>`；③ 配置 `.config`（#142 / #145 同款）。
mtime / md5 只能证明"有改动"，不能证明"改成什么"。另注意 `lost=数字` 在本项目**本来就有**一处
（`[CTRL] secondary relay incomplete: lost=%u`，i3c 控制器）：grep 到它**不能**证明任务书那处新字段已落盘，
必须核**那一条具体格式串**。任务书给的**计数**同样是断言（实测 peer safe 实为 **53** 用例 / 106 行，非 55×2）
⇒ 一律从 `itest list` 与该核组行派生。机制 / 实例见 `KNOWN_ISSUES` **#146**。

## 第 13 条

**同族：三种"看起来命中/生效、其实不成立"的自检（均实测）**：
① **裸 `grep` 命中注释文本** —— 代码语句确已删除，但源里留着含该语句原文的 NOTE 注释
（实测 15 行 NOTE 正文逐字含 `parse_state = TGT_PARSE_IDLE;`，`slave_write_requested_cb` 内裸 grep
**1 命中**而无功能代码；同文件另有 9 处**真语句**命中）⇒ 自检必须**按代码行**判：去注释后 grep，
或看**首个非空白字符**是 `/` / `*`（注释）还是语句。⚠ **别用 `grep -E '^[[:space:]]*[^/*[:space:]]'`
这种写法** —— 本机 Git Bash 的 grep 对它**恒 0 命中**（会把 9 处真语句也漏掉，正反两侧同时失效）；
实测可用的写法是 `awk '/<语句>/ {s=$0; sub(/^[ \t]+/,"",s); print NR": "substr(s,1,12)}'`，
按输出第二列的 `/*` 与 `parse_state` 区分。（该 NOTE 是日期化修复叙事，按 `docs/rules.md` §3.5
本不该留在源码里；本角色不改代码。）
② **地址取自旧镜像** —— `__noinit` 残留符号地址随镜像漂移（任务书给 `0x10108b0c`、当轮 `nm` 实为
`0x1010930c`），旧址实测确为残留 ⇒ 清残留前按**当轮 ELF** `nm | grep <符号>` 取址，
任务书地址只当候选（两处都清）。
③ **链接成功 ≠ 特性存在** —— 把 `itest_reset.c` 加进源列表只解决未定义符号；**无人调用**其
`*_init()` / `print()` 时 `--gc-sections` 把符号丢掉 ⇒ `itest reset` 打 `reset_reason=0`、启动无 boot 行
（另一核根本没编该文件）。判"特性存在"= `nm` 查定义 + 串口见该特性的输出行，别只看 `rc=0`。

## 第 14 条

**"改完后重编"验收先做预处理平衡检查：半改的 `#if` 会把"编不过"伪装成"零告警"（G-PREPROC-BALANCE）**：
改完 `#if`/`#else`/`#endif` 结构后直接重编，源文件可能正处于半改状态 —— 实测
`integrated/core/itest_run.c` 把 `:264` 的外层 `#if` 并进组合条件却保留 `:398` 的收尾 ⇒
预处理直接 `error: #endif without #if`，rc=1 且**一条编译告警都拿不到**（这不是 warning 面）。
同族：`#endif` 若收在函数中段（`:413`），其后引用 `#else` 外局部量的块会让**从核编不过**
（`error: 'has_sec_iwdg' undeclared`），只在 `#if !defined(...)` 内使用的函数也会在从核成
`-Wunused-function` ⇒ `#endif` 必须包住全部引用该局部量的代码。**非侵入验证**（要求"不改源"时）：
复制源到临时目录只补 guard，取 `<build>/compile_commands.json` 里该 TU 的原命令编副本；token 化时
须把 CMake 的 shell 转义 `\"` 还原成 `"`，否则会多出 `<command-line>: missing terminating "` 假告警。
**教训**：改完 `#if` 先做一次预处理平衡检查再交"重编验收"。

## 第 15 条

**"按项数验收"的期望项数是任务书快照，不是当前磁盘（G-CONCURRENT-SOURCE-EDIT-MIDRUN 的构建验证面）**：
实测任务书要求 17 项（sm4_api 5 + hash_api 12），产物 elf 确为 17 项；同一窗口内另一会话
15:36~15:37 改了 `CMakeLists.txt`/`test.sh` 并新增 `src/crypto_err_test.c`（+11 项）⇒ 当前树是 28 项，
而交付产物只是 17 项快照。**判据**：`nm <elf> | grep -c _ztest_unit_test__` + 逐源 `stat` 对比 elf mtime
+ `grep -c <新源名> <build log>`。交付此类结论必须同时报「产物 mtime/md5 + 各源 mtime」并声明
**结论只对该快照有效**，别拿当前 `test.sh` 的新期望当验收口径。

## 第 16 条

**同族：并发改源落在构建校验窗口内 ⇒ 任务书清单与先跑产物都会过期（G-BUILD-VERIFY-SOURCE-CHURN，
G-CONCURRENT-SOURCE-EDIT-MIDRUN 的构建校验面）**：编译校验期间源会**边建边改**。实测任务书列 7 个 zephyr
文件，构建途中 `mbedtls_otbn_ecdsa_mbox.c` 在 17:41 / 17:46 两次变动，随后非 slot 改动被回退，收尾
`git status` 只剩 slot 两文件；而 17:40 / 17:42 先跑出的 controller / target 产物相对当时的源码是
**中间态、已作废**。同一棵树的改动集还在变（该条登记时收尾 2 个 `M`，复核时现取 22 个）⇒ 清单只能**每次现取**。
**四条判据（缺一不说"产物与当前源码一致"）**：① 开建前以 **`git status` 实际改动集**为准，任务书清单只当候选；
② 每次构建**前后**对将被编进去的源文件取 md5 比对（实测靠它抓到 17:46 那次 mid-build 改动）；
③ 收尾在构建目录跑 **`ninja -n`，必须 `no work to do.`** —— 否则产物与当前源码不一致，结论只能归到
**已记录 md5 的那次快照**。任一不过 ⇒ 重编后再交付数字。
④ **改名/符号类改动**：把收到的修正描述（如“用例已去前缀为 `stg_*`”）与
`nm <elf> | grep <符号前缀>` 逐名核对 —— 不符且目标源 mtime 晚于构建开始 ⇒ 先启动的构建是旧输入快照，
以 `-p always` 重编并**重取 nm** 再下结论，勿据首次符号表收兵
（G-BUILD-VS-CONCURRENT-SOURCE-EDIT，`KNOWN_ISSUES` #200）。

## 第 17 条

**`CONFIG_LOG_MODE_MINIMAL=y` 把 LOG_* 改写成同步 printk —— 前缀消失 ≠ 调用消失（G-LOGMINIMAL-REWRITES-LOG-TO-PRINTK）**：
`log_core.h` 的 `Z_LOG2()` 在 MINIMAL 下走 `Z_LOG_TO_PRINTK()` →
`z_log_minimal_printk("%c: " fmt)`（同步 printk、单字母级别前缀、无时间戳/模块名）。所以
`grep -c '<inf> <module>:'` = 0 **只证明前缀变了**：实测 cpu2 预处理 TU 15 处 / 目标 `.o` 7 处
`z_log_minimal_printk`、0 处 `log_msg`，运行期仍打 70 条 `I: ready IBI sent for test N`（35/轮×2）。
**证"调用真的没了"只能看编译产物**（有没有 `z_log_minimal_printk`）或 `grep -a '<消息串>' <elf>` 不命中。
反过来说，MINIMAL 是**改变时序的自变量**（去掉 deferred 队列 + 派发线程的延迟），做 A/B 要按"介质/时序"
登记。三层区分见 `debug-knowledge` zephyr 域 `log-mode-minimal-rewrites-to-printk.md`；
证据 `integrated/runs/2026-10-28-i3c-logminimal/`。

## 第 18 条

**耗时/时序类 A/B 前先对齐"执行介质"，且基线要按介质分桶（G-ITEST-TARGET-XIP-VS-SRAM）**：
同一份源码、同一功能，**代码从哪里取指**会直接改变时序敏感用例的结果 —— 实测合并集 cpu1 用
`lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1` ⇒ ELF 入口 **0x08010100（SPI flash XIP）**，而 standalone
target 用 `lsqsh_evb@2os/lsqsh/cpu1` ⇒ 入口 **0x100C0000（SRAM，gdb 加载）**
（`readelf -h zephyr.elf | grep Entry`，两侧 `CMakeCache.txt` 的 `BOARD` 一并记）。
I3C 目标侧 TX FIFO 每 16 B 需 ISR 补填，XIP / cache-miss 的取指延迟正对应
"第 17 字节 `0xff` / `read actual 17`"这一形貌 ⇒ **跨介质比较不能归因于驱动/参数**。
纪律：① 开跑前把 **board 全名 + ELF 入口地址**写进报告头（与 md5 并列）；
② 耗时/时序结论只在**同介质**内做 A/B，要跨介质必须重新取基线、并显式标注"介质不同"；
③ 别用"standalone 通过 / 合并集失败"这种跨介质对比下"合并集更严格"的结论。
判读侧见 `qsh-test-compare` §5 第 12 条。

## 第 19 条

**同源单变量对照已坐实"执行介质"本身即根因（G-ITEST-XIP-STANDALONE-CONFIRM）**：
同一份 `i3c_dualcore_test` 用例、cpu2 controller 不变，仅把 cpu1 target 板从 SRAM
（`lsqsh_evb@2os/lsqsh/cpu1`，入口 `0x100c0000`）换成 XIP（`lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1`，
入口 `0x08010100`）⇒ CTRL **26/26/25 of 35**（3 次自启动），SRAM 基线 35/35、合并集 27/35；
失败族 `big_256`（`read actual 17 != 256`）/ `write_read_17`（`read continuation served 0/16 bytes`）/
`write_stop_read_17/32` / `write_delay_read_*` / `multi_msg_4` / `read_master_abort`。两版 RAM map 相同、
PSRAM=y 但 map 无 PSRAM 数据面 ⇒ **介质（取指来源）本身即根因**，不是跨形态推断。
证据 `integrated/build/xip_probe_capture_out/{${QSH_CPU1_PORT},${QSH_AUX_PORT}}.log`、`xip_probe_{cpu1,cpu2}_build.log`、
`xip_probe_flash.log`（镜像 md5 cpu1 `d4104f1a…` / cpu2 `f08f71e8…`）。

## 第 20 条

**并发改被测源、但不重建（G-CONCURRENT-SOURCE-EDIT-MIDRUN）**：另一会话可能
在**采集窗口内**改本任务共享源而**不重建**（实测 `tc_util_user_override.h` 于 21:15:59 被改，
注释里已写着本轮结果 "run10c: 24/35"；而两核镜像是 21:10:56 / 21:12:23 构建的）⇒
**源码/注释比镜像新**。风险：拿当前源码解释本轮现象时，会把镜像里根本没有的改动当成本轮行为。
纪律：报告同时记 **产物 `mtime` + `md5`** 与 **被测源 `mtime`**；源 mtime 晚于产物 mtime ⇒
该源版本**不能**用于解释本轮。要核"镜像里到底有没有某特性"用 `grep -a "<字符串>" <elf>`
（判据与处置见 §4.2「任务书给定『最终/验收回归镜像』可能早于源码」条），别读当前源。结论只对记录的 md5 负责。
与 G-CONCURRENT-SAME-BUILDDIR-MIDRUN 同族（那条是**重建替换 bin**，本条是**改源不重建**）。

## 第 21 条

**任务书给的"上一版基线"数字要连镜像一起钉住（G-ITEST-BASE-IMAGE-STALE）**：
基线（如 cpu1 130/0、cpu2 112/5、targets 35/0、BOTH 277/5）可能取自**更早的镜像**，与"今天更新过的
源码"不是同一个变量 —— 实测该组基线对应 `final6` 镜像（`ccbe95c6…` / `62bc8e12…`，16:15 构建、
17:57 烧录），而 `trng_test.c` **18:16** 才更新 ⇒ 基线**不含**最后一次更新；用当前源 `-p always`
重建得 `3d7c5c4a…` / `f92e16c8…`（与当日 20:04 的记录**逐字节相同** ⇒ 树自那之后未动）。
**纪律**：报"与基线差异"必须并列 **基线镜像 md5 + 构建 mtime** 与 **被测源 mtime**（判据面沿用
G-REDRUN-1 / G-ITEST-TASK-BIN-STALE），否则会把"基线陈旧"读成回归。另：**同一镜像另一次 boot
实测 278/4（cpu1 130/0）** ⇒ 单项增减本身也不是回归证据（跨 boot 浮动 + 同 boot 重复批跑退化，
见 §4.1 验收口径与 `qsh-test-compare` §5 第 19/20 条）。证据 `integrated/runs/2026-10-29-retest-updated/`
（`src_md5_updated_{before,after}.txt`、`bin_md5_{before,after}_flash.txt`、`run*_all_cpu1.log`）。

## 第 22 条

**同源两次全量重建 md5 仍会变：先查共享 `zephyr/` 树漂移（G-SHARED-TREE-DRIFT-MD5）**：
`-p always` 只清 build 目录，**共享源树照旧参与构建**。实测两次全量重建（中间 integrated 源无改动、
`src_manifest` 180 文件逐字节相同、bin 大小相同 339968 / 262400 B）得到不同 md5 —— 因为另一会话在
`zephyr/` 的 `crypto_clocks` 分支上于 17:03~17:17 改过（HEAD `9218aad5988` + 9 个未提交修改、62 个文件
mtime 晚于上一轮 15:35 构建）。**纪律**：① 建基线/复跑前现取共享树状态（分支、HEAD、`git status --short`）
与 integrated 的 `src_manifest`，与上轮归档比对；② 有漂移 ⇒ md5 变化**不指向任何被测源码**，别写进结论；
③ 基线归档钉「分支 + HEAD + 未提交清单」（式样 `integrated/runs/2026-11-03-prot-baseline/zephyr_tree_state.txt`），
只钉 md5 不够；④ 对比用**用例计数与失败名单**，md5 只用于同一次镜像的烧前=烧后校验。
与 G-ITEST-BASE-IMAGE-STALE 同族（那条 = 基线镜像早于源；本条 = 同源但共享树在动）。
证据同前条目录 `BASELINE.md` §3/§6。

## 第 23 条

**跨核控制通道请求 = 先等对端 READY、每次只发一次、只认目标 ACK —— 轮询重发不是修法（G-ITEST-HWRESET-APP-IWDG-POLL-MBOX-DEADLOCK）**：
控制通道 TX FIFO **深度 1** 时，落在**对端未就绪窗口**的帧没有人再排空；此后 `send()` 都在
`fifo full` 处 `-ENOSPC` 返回、**先于**置对端中断 ⇒ 对端永远收不到通知，**其后**所有
`itest peer / hwreset / reset` 全部 `rc=-28`（触发那一条本身可能只报一次 FAIL 判词），只能**重烧**恢复。**写法**：① 请求前先等对端 READY（共享 SRAM 心跳，如
`itest_peer_wait_ready`），**别在未就绪窗口里发**；② 每次请求**只发一次**、超时即判失败，
"多发几次 / 多轮询几次"不是重试（深度 1 上只会继续 ENOSPC）；③ 回调**只接受目标消息类型**
（如 `ITEST_CTRL_MODE_ACK`），请求前清 ACK 槽 —— 否则迟到的 ACK 会被下一轮 `k_sem_reset` 吞掉，
`reason` 停在初值 0（看起来像对端没复位）。**形貌判据**：cpu1 连续 `mbox: fifo full, channel: 9`
+ 所有命令 `rc=-28` ⇒ 控制通道已死锁，**不是**任务状态机 / 驱动问题。机制、修法与上板证据见
`KNOWN_ISSUES` #149（#139「背压无害」的前提是消费侧会排空，本条是它的例外）。

## 第 25 条

**跑批途中用例被整体改名 ⇒ 解析表仍是旧名，出现"假 MISSING"（G-ITEST-CASE-RENAME-MIDRUN；G-CONCURRENT-SOURCE-EDIT-MIDRUN 姊妹条）**：
另一会话在 round1 与 round2 之间把 `write_delay_read_16/len` 整体改名为 `write_dummy_read_16/len`
（源 mtime `11:20:57`，晚于 round1 产物 `11:17:44`、早于 round2 产物 `11:22:49`）⇒ round2 编入新名，
而工程 `run_test.py::TEST_NAMES` 仍是旧名：串口 `SUMMARY` 有 `write_dummy_read_16`，解析侧却把旧名判成
**MISSING**（假"证据缺失"，固件实际 **34/35 PASS**）。

**三条判据（缺一不足以定案）**：
1. 被测源 `mtime` **晚于**首轮产物 `mtime`（说明两轮不是同一份源）；
2. `serial_CTRL.log` 的 `SUMMARY` 名单与 `TEST_NAMES` **按名取差集**非空；
3. 固件逐项结果明明是 34/35 却出现 2 项 MISSING ⇒ **先怀疑改名/删除，而不是采集丢失**。

**处置**：改名/删除用例的改动必须**同一批**更新 `TEST_NAMES` 与 `COVERAGE.md`；复测前按名核对源与
解析表（`grep -n` 源里的 `ZTEST`/名字表 + `grep "TEST_NAMES" run_test.py`，两边逐名对齐）。
**不要**用"补采集 / 重跑"处理 —— 名字对不上时重跑仍 MISSING。归因侧见 `qsh-test-compare` §2；
机制 `KNOWN_ISSUES` #167。

## 第 26 条

**zephyr 的「模块名」就是目录名：`EXTRA_ZEPHYR_MODULES` 指向的目录不存在 ⇒ 配置阶段
`… is not a valid zephyr module`，整工程 0 项执行（G-MODULE-DIR-NAME-IS-MODULE-NAME）**：
模块未登记进 `zephyr/west.yml` 时，工程在 `find_package(Zephyr)` **之前**用
`set(EXTRA_ZEPHYR_MODULES <dir>)` 就地注册；zephyr 以**目录名**为模块名并校验目录内有
`zephyr/module.yml`。实测 `spi_spif_test` 的路径写 `modules/lib/zephyr_pfr_tpm`、磁盘真身是
`modules/lib/pfr_tpm`（旧名只是指向它的 junction）⇒ 12:20 还能构建、12:38 别名被删后配置必失败，
报 `zephyr_module.cmake:73 … is not a valid zephyr module`，**全部用例一项都没跑**；改回现名即恢复。

**复跑前核一次（廉价）**：`ls -d <EXTRA_ZEPHYR_MODULES 的绝对路径>/zephyr/module.yml`。
无输出 ⇒ 路径失效，别往下跑；有输出 ⇒ 该文案不成立，改查 `west.yml` 登记与 overlay `#include`
的 DT 解析链（#156）。

**改名纪律**：目录名改动会同时改由模块名派生的 `ZEPHYR_<MODULE>_MODULE_DIR` /
`CONFIG_<MODULE>_MODULE`，且**所有引用该路径的 CMakeLists 必须同批改**（本树实测 7 处）；
**不建兼容别名** —— 别名被谁删掉不会有任何构建日志，只在下一轮配置时炸。机制与判据
`KNOWN_ISSUES` #183。

## 第 27 条

**长用例每 ~32 s 周期性复位 = bootrom 遗留 `SEC_IWDG`，不是固件挂死（G-BOOTROM-SEC-IWDG-32S-RESETS-LONG-CASES）**

- 形貌：采集窗内永远等不到 `PROJECT EXECUTION`；串口**周期性**出现完整 bootrom 头 + 测试列表从头 +
  启动行 `SEC_IWDG Open, time : 32`（三者同轮）。
- 处置：`CONFIG_WDT_DISABLE_AT_BOOT=y`；需保留狗时 cpu1 `k_timer` 1 s 喂狗。**喂狗守卫写
  `CONFIG_WATCHDOG`** —— 本分叉没有 `CONFIG_WDT` 符号，写它会静默空编译。
- 反例：单次挂死无重启头 ⇒ 按普通 panic/挂死查；复位周期不是 ~32 s ⇒ 按 `KNOWN_ISSUES` #100 查。
  机制/实测见 `KNOWN_ISSUES` #206。

## 第 28 条

**任务书/plan 的 case 名不能反推配置 —— 先读该 case 的 `build/zephyr/.config`（G-TASK-PREMISE-CASE-SW-BASELINE-NOT-HEAP-OFF）**：
case 名里的 "baseline" / "纯软" 只描述**预期路由**，不保证关 heap / 关硬件。基座 `prj.conf` 常被**所有 case 共用**
（`case.conf` 只覆盖其中一部分键）⇒ 名为 baseline 的 case 仍可能 `CONFIG_MBEDTLS_ENABLE_HEAP=y`、
`CONFIG_*_THREADING_LINKEDSEMI_ALT=y`。**判据** = 读该 case **构建目录的 `.config`**（不按 case 名/任务书推断）；
构建 `rc=0` 不能证明某个"空宏/关路径"被走到。要用特定配置（如 heap-off）验某宏路径，另建**显式**
`-DEXTRA_CONF_FILE=<tmp>/xxx.conf` 并核 `.config`；若测试源码还无条件引用该配置（如 `CONFIG_MBEDTLS_HEAP_SIZE`），
那是测试工程质量问题，不在适配层修复范围。落点 `projects/mbedtls_test/tests/COVERAGE.md`（case 名与配置的真实关系）。

## 第 30 条

**"只重建 X 核"或"复用现成 bin"前，先确认工作树没夹带其它未提交改动、现成 bin 真的在盘上（G-CPU1-AUTO-REBUILD-PICKS-UNRELATED-UNCOMMITTED / TASK-PINNED-BIN-LOST）**

- **形貌**：任务书要求"不重建 cpu1、复用现成 bin `<sha>`"，但工作树里另有**该核**的未提交改动（例如另一套用例/服务端源码）。
  `-p auto` 一旦重建该核，就把这些无关改动一起编进去 ⇒ 该核 flash bin 由任务书钉住的 `<sha>` 变成新值；
  被覆盖的构建目录里**可能再无旧 bin 副本**（按 sha 全树搜索无命中、无备份）⇒ 无法回退到任务书给定镜像。
  与 `G-ITEST-TASK-BIN-STALE`（给定 bin 早于源）/ `G-CONCURRENT-SOURCE-EDIT-MIDRUN`（窗口内改源不重建）同族，
  区别是这里**重建本身**把无关改动卷进来。
- **判据（双向）**：
  - ① 重建前后该核 flash bin sha 变化，且 `git status` 显示该核源有未提交改动 ⇒ 命中；
  - ② 该核源干净、重建前后 sha 不变 ⇒ 未命中（可以放心复用/重建）。
- **纪律**：
  - 开跑前按 **sha** 核任务书给的"现成 bin"的**磁盘存在性与 mtime**（不只看任务书写了路径）；
  - "只重建 X 核"前先确认工作树没夹带其它核的未提交改动，否则接受"结论只对任务书钉住的 `<sha>` 负责"这一边界，或先提交/暂存无关改动；
  - 构建产物/加载路径由 `AcquireSpec.build_subdir` 决定（§2），被覆盖的 `build/` 子树要显式备份才谈得上复用。
  机制与证据口径 `qsh-test-run` §2；姊妹条见本文件第 15、16 条。
