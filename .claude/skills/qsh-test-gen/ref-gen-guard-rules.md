<!-- ref: 参考文件，非 skill 本体；由同目录 SKILL.md 按需引用。
     拆分自原 SKILL.md 同名章节，内容逐字保留。-->

# qsh-test-gen 累积失败族与硬约束（第 12–36 条）

12. **[历史陷阱，两侧均已修 ] 委托 / 本地 ECC 的 `genkey` 曾不像 `mbedtls_ecdsa_genkey`
    那样自行载入曲线**：两条路径都**只用 `gid` 算尺寸、只填 `d`/`Q`、不载入 `ctx->private_grp`** ⇒
    其后 `mbedtls_ecp_check_pubkey()`（要求仿射点、需已载入 group）在**空 group**（`N==0`）上恒 FAIL
    （实测 `t16d` 未预载 ⇒ `explicit entry produced an invalid public key`，**假 FAIL**）。缺口两侧同源
    （同在 `genkey` 少做一次 `ecp_group_load`）。
    - **两侧均已修** ⇒ **三个入口行为一致、调用方不再需要任何预载**：代理侧
      `mbedtls_ls_otbn_ecdsa_genkey`
      （`zephyr/soc/linkedsemi/lsqsh/otbn/mbedtls/mbedtls_otbn_crypto_mbox.c`）与本核 ALT 侧
      `mbedtls_ecdsa_genkey`（`modules/crypto/mbedtls/library/ecdsa_alt.c:350`，白名单检查后、
      session acquire 前补齐）现**都**自身 `mbedtls_ecp_group_load(&ctx->private_grp, gid)`，与
      `mbedtls_ecdsa_genkey()` 契约一致。软件 `ecdsa.c` / 本核 OTBN `ecdsa_alt.c` / 代理 `mbox.c`
      三入口从此都自载曲线。
    - **实测（证伪性验证，上板）**：移除 `otbn_delegation_test` 测试侧全部 `mbedtls_ecp_group_load`
      （`genkey_or_fail()` / `bench` / `soak` / `run_neg_op` ctx2 那处）后，全量
      **7/7 case PASS、双核 `PROJECT EXECUTION SUCCESSFUL`、与基线 0 差异**；服务端 TGT 不再出现
      `private_grp.N==0` 整片 FAIL（`case_default` TGT 24/24 PASS、`INFO genkey: gid=3,nbits=256`，
      零 `Assertion failed`）。证据 `当轮归档（未入库）`。
    - **唯一仍需显式载 group 的路径**：**不经 `genkey` 就直接 sign/verify** 的项（如 `run_neg_op`
      的 `NEG_SIGN_D_ZERO`/`NEG_SIGN_D_N` 分支手工构造 `d` 直调 `DELEG_SIGN`，与 `genkey` 契约
      **无关**）。判据：**凡经 `genkey` 的路径都不需要预载曲线**；只有"绕过 genkey 直取 d 去 sign/
      verify"的路径才需自载 group。别再据旧文给经 `genkey` 的用例加回预载。
    招式入 `debug-knowledge` mcu 域 `vendor-alt-contract-mismatch.md`；条目 `KNOWN_ISSUES` #121。
13. **写跨通道报文（OTBN/delegation 或任何 mbox 报文）时：线格式结构体大小必须 ≤ 通道 MTU（★ G-OTBNDEL-MBOX-MTU）**：
    linkedsemi mbox 的**每通道 MTU = DT 的 `tx/rx_fifo_width`**（共享 SRAM 软件 FIFO，任意字节宽、**无硬件约束**）
    ⇒ 结构体一旦长大超过通道宽度，发送路径直接 `-EMSGSIZE`（如 `otbn_delegate_params` = 48 B 撞板级
    `mboxes = <&mbox 1 32 1 32 1>` 的 32 B 通道 ⇒ 客户端每个代理调用返 `-EIO`、58 项 PASS→FAIL）。
    **改线格式必须同步抬 MTU**（两侧 dts 一致，如 `<&mbox 1 64 1 64 1>`），且**共享同一 fifo 的两核必须同宽、
    同批重建同烧**（`qsh-test-run` §4.1）。**本坑编译期零告警**（纯编译验证抓不到）—— 生成 OTBN/代理类工程时，
    务必核对"报文结构体字节数 vs 通道宽度"。招式见 `debug-knowledge` mcu 域 `mbox-channel-width-dt-fifo.md`；
    条目 `KNOWN_ISSUES` #122。
14. **覆盖矩阵须登记"该镜像到底编了哪些公共源"——未编入的源对该镜像不可覆盖（★ 覆盖盲区）**：
    某镜像**不编译某公共源**时，落在该源内的门控/分支/改动对**该镜像不可见、无 case 能证**（**编译期零告警**）。
    实例：`otbn_delegation_test` 的 **client（cpu2）不编 `otbn_common.c`** —— 其
    `build/controller/zephyr/.config` 里 `CONFIG_LINKEDSEMI_OTBN` **未 set**
    （`otbn/CMakeLists.txt:43` 的 `zephyr_library_sources_ifdef(CONFIG_LINKEDSEMI_OTBN otbn_common.c …)` 于是不编它），
    客户端 ELF 只有 6 个 `ls_otbn*` 符号、**无** `ls_otbn_module_{init,reset,deinit}` / `ls_otbn_session_acquire`
    ⇒ 注入该文件的「OTBN 客户端守卫」**没被链接进去**，810 现有 case 一律证不到它（反向痕迹只会出现在
    **会编 `otbn_common.c` 且 CLIENT=y** 的镜像上，如 wolfssl delegation-client）。
    判据：核 `.config` 的 CONFIG 开关 + `nm <elf>` 的符号集；生成 OTBN/代理类工程时把"哪个核/镜像会编到
    共享源"写进 COVERAGE.md（**未编入的源不得声称有覆盖**）。负向验证的判定侧见 `qsh-test-run` §5。
15. **消融 / 对照实验：先证"自变量真的不同"，再谈因变量（★ G-ABL-CONF-DEFAULT-NOOP）**：
    做"补上漏掉的配置项"这类消融前，**必须先证明该配置项在两组间真的不同** ——
    **Kconfig 默认值常常就等于客户的值**，此时"补上该行"是**空操作**（自变量根本不存在）。
    实测：客户 `LOG_RUNTIME_FILTERING` / `SHELL_VT100_COLORS` / `LOG_BACKEND_SHOW_COLOR` /
    `SHELL_ECHO_STATUS` / `LOG_TRACE_SHORT_TIMESTAMP` 全 `=y`，而 810 这些符号**默认就是 `y`**；
    `SHELL_PRINTF_BUFF_SIZE` 客户 = 30、**`default 30`**；`LOG_PROCESS_TRIGGER_THRESHOLD` 客户 = 10、
    **`default 10`** ⇒ 四组 conf 加完 `.config` **一行未变**、`zephyr.elf` md5 与基线**逐字节相同**
    （`bbd3d634…`）。此时"耗时与基线一致"**不是"该配置无影响"的证据**，而是"根本没这个自变量"。
    **判据/纪律**：① 逐组 `diff <baseline>.config <group>.config` + `md5sum zephyr.elf`，
    **先判"是不是同一二进制"再谈因变量差**；② "照抄漏掉"类前提**先查 Kconfig 默认值**
    （`grep -A3 '^config <X>$'`）再设计消融，别默认客户值 ≠ 默认值；③ 若某组与基线是同一 ELF，
    该组**只能当基线重放**、不得计入消融表。见 `debug-knowledge` common 域
    `ablation-prove-variable-differs-first.md`。
16. **对比 / 实测类工程：先对齐两侧的外部依赖，再谈差值（★ G-OTBNDEL-PROXY-DIFF-IS-ENTROPY-NOT-BUS）**：
    "A 通路 vs B 通路"耗时对比（代理 vs 本地、API₁ vs API₂）中，**两侧除被测通路外的一切外部输入**
    （**随机源 `f_rng`/熵、超时、日志级别、预热/缓存、编译开关、输入数据**）必须**同源**，否则差值
    **不可归因于被测通路**。实测：OTBN 代理 `genkey/sign` 比本地慢 ~60~95 ms，看似往返开销，实为
    **`mbedtls_ecdsa_{genkey,sign}` 各调一次 `f_rng`** —— 代理 handler 传**硬件熵源**（~1.87 ms/字节）、
    本地基准传**内置 LCG**（免费）⇒ 差值 = 熵源成本；两侧对齐熵源后差值塌到 ~0~2 ms。
    **无随机源的算子（`verify`）才是干净往返探针**。纪律：对比前**列两侧外部依赖清单**逐项对齐；
    对可疑变量做一次消融（设成同值看差值塌不塌）。招式 `debug-knowledge` common 域
    `align-external-deps-before-comparison.md`。
17. **测量类工程：N 要够大，并防"残留缓存 / 热身伪影"（★ G-TRNG0-IS-APB-NOT-DWTRNG）**：
    给 API/驱动"快慢"计时时，**小 N 的读数不可信** —— 上一个调用残留在内部缓冲 / 管道里的数据会被
    下一个调用**白捡**，`min` 出现**低一个数量级**的伪影。实测：阻塞版 `entropy_get_entropy()`
    （`k_pipe` 睡等、ISR 每次喂 2 字节样本）在 **N=1** 时 `min_us` 可低至 **2 µs**（上轮 ISR 多产的残留
    样本），med 在 5 µs~4.1 ms 间跳；**N≥16 后稳定**（两条取数 API 的 med 差 <3%）。**判据**：所有耗时
    判据只看 **N≥16**、预热轮与判别轮分开；报 `min` 前先确认无缓存残留。另：**先核"实际生效的驱动"
    再测** —— 任务书点名的实现文件可能不是 enabled 的那个（DT/Kconfig/`.config` 三处核对，见
    `debug-knowledge` zephyr 域 `task-sheet-file-vs-enabled-driver.md`）。
18. **驱动 config 结构体必须显式填全"驱动会断言"的字段 —— 零初始化 ≠ 合理默认值（★ G-DMA-INVALID-CHANNEL-CFG-PANIC）**：
    传给驱动 `*_config()` 的结构体，即使本项只测"参数校验/异常入参"分支，也必须**显式赋值**
    驱动在该函数里 `__ASSERT*` 或早退 `-EINVAL` 检查的字段 —— 驱动侧**无法区分"零初始化"与"故意传 0"**。
    查法：先从驱动 config 入口抄出断言字段（`grep -n "__ASSERT" <drv>.c`），再对测试的**每一个**
    initializer 逐块核；**文件级 grep 会漏**（同文件其它 initializer 填了 ⇒ grep 有命中，
    缺的那一个照样 panic）。本板 `CONFIG_ASSERT=y` ⇒ 断言 = **`k_panic`**：测试线程被打断，
    `ztest_test_fail()` 从未调用 ⇒ 该项停在初值 **`PASS`（假 PASS）**，收尾标记也照打；
    更严重的是**正对照一旦 panic，被测的负向路径根本没执行** ⇒ 该覆盖是假的。
    实测：`dma_test::test_dma_invalid_channel` 的 `struct dma_config` 漏设
    `source_burst_length`/`dest_burst_length` ⇒ `dw_dma_config()` 的
    `__ASSERT_NO_MSG(cfg->source_burst_length > 0)`（`dma_dw_common.c:204`）在正对照
    `dma_config(ch0)` 处 panic（`ZEPHYR FATAL ERROR 4` / `mcause:11`），`dma_config(ch99)`
    的 `-EINVAL` 从未真正验证。**修法**：补 `source_burst_length = 1` / `dest_burst_length = 1`
    （同文件其余 initializer 的写法）。生成期检查项 `qsh-test-validate` §1.10 ab；判定口径 `qsh-test-compare` §4.1。
19. **服务端直调 handler 必须复刻客户 stub 的缓存契约（★ G-OTBNDEL-SLOT-S02）**：
    绕过 IPC 直接调用"本该由客户 stub 调用的 handler"时，输入/输出缓冲必须
    `__attribute__((aligned(32)))` 且调用前 `cache_flush`（输出缓冲按需 `cache_invd`）。
    实测：`slot_id`/`digest` 放在未对齐栈缓冲上 ⇒ `otbn_deleg_cache_invd` 按行失效丢掉
    同一行的脏数据 ⇒ 确定性 kernel oops；对齐 + flush 后告警与 FATAL 同时消失、用例转 PASS。
    **别假设"本地直调就不管 cache"**。判定：窗口内出现 `ZEPHYR FATAL ERROR` 的项不得计 PASS
    （§1.6 第 18 条同口径）。招式 `debug-knowledge` zephyr 域
    `cache-op-alignment-trap-frame-misattribution.md`。
20. **同一算法族的 verify 若也走 vendor ALT，就不是独立 oracle（★ G-OTBNDEL-SLOT-12ITEM）**：
    `CONFIG_MBEDTLS_*_ALT=y` 的核上，`mbedtls_ecdsa_verify()` 与签名是**同一实现**
    （转发同一 OTBN 固件）⇒ common-mode，签/验同错也"通过"。独立判据必须来自**不同实现**
    （纯软件 ECP），并逐核核对 `.config`。**SM2 必须用 SM2 方程验**（GB/T 32918.2：
    `t=(r+s) mod n`、`R=s*G+t*Q`、`(e+R.x) mod n == r`）；`mbedtls_ecdsa_verify` 对 SM2
    走的是 ECDSA 方程，用它当 oracle 会恒 FAIL（实测 `-19968`）。招式 `debug-knowledge`
    zephyr 域 `alt-verify-common-mode-sm2-equation.md`。
21. **模拟量用例的有效性门槛要含"换算后合理性"（★ G-ITEST-ADC-VARIANT-FLAKE）**：
    重试循环只判 `raw > 0` 会放过"raw 为正但换算越界"的首读坏样本（实测
    `raw=3557 → t=-267 °C`，tries=0 直接断言 FAIL；复跑 `raw=2203 → 27 °C` PASS）。
    门槛应以**换算后的物理量在合理区间**为退出条件（有界重试），并同时打印 `raw/tries/换算值`。
    开机首读是独立的 flaky 状态，预热不能替代门槛。招式 `debug-knowledge` mcu 域
    `analog-reading-plausibility-gate.md`。
22. **安全 / 破坏性分组按 suite 身份判，不按名字前缀（★ G-ITEST-SAFE-CLASS-PREFIX）**：
    整合运行器若只按前缀拦 `flash`/`emmc`/`qspi_flash`，名字以 `zz_` 开头的 eMMC 边界用例
    会被误归 **safe**（实测 `zz_emmc_block_edge safe`）⇒ `run safe` 会跑破坏性用例。
    分类表必须按 **suite 身份显式登记**（或把这些 suite 归入 destructive），
    **不得靠名字前缀/字母序推断**；新增 suite 时同步登记并自测 `run safe` 的清单。
23. **整合摘要（summary）的统计口径必须写清"它统计什么"（★ G-ITEST-RTC-DRIFT-RESET /
    G-ITEST-WD-ABORT）**：若 summary 直接读 ztest per-test 统计，则
    ① **整机复位会清零**（只剩复位后 suite，实测 pass=29 vs 补跑后 139）；
    ② **watchdog abort 的挂死用例仍记 PASS**（`k_thread_abort` 不走 `ztest_test_fail`，
    超时只存在于运行器侧）⇒ summary 既可能**少报**也可能**漏报超时**。
    设计上让每个 group 的结果单独落账（含运行器注入的 fail），summary 显式标注数据源与
    "自上次复位"边界；判定超时/隔离看 group 现场，不看 summary。
    招式 `debug-knowledge` zephyr 域 `reset-semantics-shmem-vs-ztest-stats.md` /
    `watchdog-abort-recorded-as-ztest-pass.md`。
24. **双核 ready 握手：共享 SRAM 魔数必须由本核先清零（★ G-ITEST-SHMEM-STALE-MAGIC）**：
    共享 SRAM **不被 SoC 复位清除**，上一轮残留魔数会让 `wait_peer_ready()` **0 ms 假就绪**
    （实测 `cpu2 ready after 0 ms ... hb=0`）。在 `PRE_KERNEL_1` 的 `SYS_INIT` 里先清魔数，
    早于 `soc_late_init_hook()` 在 POST_KERNEL boot cpu2；peer 侧先发布魔数、再推进 heartbeat。
    **判据**：除"就绪"外还要看 heartbeat 递增 / peer banner —— 刚发布的魔数也可能 0 ms/hb=0，
    "0 ms" 本身不能证明残留、也不能证明修复。招式 `debug-knowledge` zephyr 域
    `reset-semantics-shmem-vs-ztest-stats.md`。
25. **多个工程的 `prj.conf` 并集注入时，核"互斥路由开关"有没有被另一方打开（★ G-ITEST-CRYPTO-OTBN-UNION）**：
    `EXTRA_CONF_FILE` 是**追加并集**，不是替换（同 §1.5 / KNOWN_ISSUES #76 的 `CONF_FILE` 语义）。
    整合工程若同时并入 A、B 两套 prj.conf，B 里的 `CONFIG_MBEDTLS_LINKEDSEMI_OTBN=y` /
    `CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT=y` /
    `CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT=y` 会**静默**把 A 的纯软件
    RSA/ECC 路由到 OTBN ⇒ 同族项成片 FAIL，**编译期零告警、suite 名单看起来完全正常**。
    实测（`itest_crypto_hw` run6）：纯软件 `st`（29/29 + `st_heap`）、`hash`（7/7）、
    `pointops`（5/5）全 PASS，而走 OTBN 路由的 `rsa` **0/5**（`-0x4090` = -16528、
    `-0x4190` = -16784）、`ecc` **0/3**（`-16` = -EBUSY）、`thread` **0/1**（-16）、
    `robustness` 3/12（同族 keygen / import）。
    **判据**：上板前核**本套构建产物的 `.config`**（不是各源 prj.conf）里的 OTBN 路由/ALT 开关；
    要纯软件就**本套显式**写（修法在本证据里**未复验**——run6 被测二进制早于该配置修改，
    需换新镜像重跑才算坐实）`CONFIG_MBEDTLS_LINKEDSEMI_OTBN=n` +
    `CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT=n` +
    `CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT=n`。
    **错误码是线索**：`-EBUSY` 与 `-0x4090/-0x4190` 在同一批出现 ⇒ 先疑"路由到硬件"，
    别按"算法实现坏了"排查；纯软件 suite 同时全 PASS 是最强的对照。
    证据 `integrated/build/run6/RESULTS.md` §3。
26. **覆盖矩阵须核"suite 真的注册进镜像了"——`suites=0` 的空 PASS 不是覆盖（★ G-ITEST-GROUP-VACUOUS-PASS）**：
    按名跑组（`itest run <suite>` 类）对**未编译进镜像**的 suite 返回
    `group '<x>' done: suites=0 pass=0 fail=0 -> PASS` —— 壳层命令成功、退出判 PASS，
    看起来"该组无回归"，实则**一项没跑**。实测（`itest_crypto_hw` 关 OTBN 后）：
    `pointops`（`#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN)` 门控）、`thread`（另需 OTBN
    RSA+AES+SM4 组合宏）不再编译 ⇒ 两条命令都"PASS"，覆盖为 0。
    **纪律**：COVERAGE.md 与回归表的每一行都要可追溯到 `itest list` 里的 suite 名
    **且**该轮 `suites=` **> 0**；未注册的组记**未覆盖**，不得计作通过。
    与第 14 条同族：第 14 条看"**源**有没有被编进来"，本条看"**套件**有没有被注册"。
    判定侧 `qsh-test-run` §5；证据 `integrated/build/run6b/RESULTS.md` §3/§5。
27. **用例不得假设"别人没动过全局状态"——跨 suite 的顺序兼容性（★ G-ITEST-ST-HEAP-ORDERS-ROBUSTNESS-FAIL）**：
    第 5 条防的是"依赖前一项**留下**的状态"，**反向同理**：依赖"全局状态**未被**前一项重置"
    也是顺序耦合，且更难察觉（单独跑必过、整批跑必挂）。实测：`st_heap` 的 teardown 调
    `mbedtls_platform_set_calloc_free(calloc, free)` 恢复平台分配器 ⇒
    `mbedtls_memory_buffer_alloc` 上下文已被 `free` 清零、MBA 不再是活动分配器；随后
    `robustness/heap_stress_keygen` **首行无条件** `mbedtls_memory_buffer_alloc_verify()`
    ⇒ 必然 `FATAL: verification of first header failed`（`robustness_test.c:476`，
    0.027 s 即 FAIL）。run6 同断言同失败 ⇒ **测试顺序兼容性问题，非驱动回归**。
    **纪律**：凡读**进程级全局状态**的用例（分配器、`f_rng` 回调、log 后端 / runtime filter、
    中断挂接、shell 命令表），在 `setUp` 里**自建所需状态**并在 teardown 显式恢复；
    整合工程的 suite 顺序写成"谁依赖谁"的显式约束，**不靠名字排序碰运气**。
    判定侧 `qsh-test-run` §5；证据 `integrated/build/run6b/RESULTS.md` §3.2。
28. **同一核注册多个 suite 时：测试项名不得跨 suite 重名，`TEST_NAMES` 必须覆盖全部 suite（★ G-TRNG-MULTISITE-NAME-COLLISION）**：
    判定层按**测试名**汇总（`parse_ztest` 的 `tests`/`infos` 以 name 为键，同名项只留**最后出现**的一次），
    ⇒ 先跑 suite 的同名项**既不参与判定、还可能被后跑的 PASS 掩盖成假 PASS**，而项数看着"齐全"。
    实测 `trng_test`（同一 cpu1 镜像两套 suite）：`trng0` 9 项 + `trng` 15 项，8 项重名 ⇒ 全被 `trng` 覆盖；
    唯一独有项 `throughput` 又不在 `TEST_NAMES` ⇒ 报告 `15/15` 实为 `trng` 单 suite 的覆盖，24 条证据里 9 条没进判定。
    **生成/维护纪律**：① 新增 suite 前先算它**与既有 suite** 的项名交集，**交集非空就改名**（惯例：suite 名前缀，
    如 `trng0_*`），不要指望判定层区分；② 结构上确需同名（双核同名注册属另一回事，见第 11 条，那是**跨核**
    且各核日志独立解析，不受折叠影响）时，`TEST_NAMES` 按 suite **分表**（参照 `KNOWN_ISSUES` #60 的
    `TEST_NAMES_BY_CASE`）+ 判定按 suite 分段做；③ 新 suite 落地必须同步改 `run_test.py` 与
    `dump_results.py` 两份 `TEST_NAMES`，并重核 `nm --numeric-sort <elf> | grep _ztest_unit_test__<suite>__`（§1.8 同族）。
    判据/取数侧见 `qsh-test-compare` §2，校验侧 `qsh-test-validate` §1.8。
29. **开哈希 `*_LINKEDSEMI_HARDWARE_ALT` 必须同时开 `CONFIG_MBEDTLS_THREADING_LINKEDSEMI_ALT=y`（★ G-DUALCORE-ROLE-DIRNAME 第 2/3 坑）**：
    `sha256_alt.c:29` / `sha512_alt.c:23` 各有一个 `mbedtls_threading_mutex_t doneLock`，而该类型与
    `mbedtls_mutex_init/lock/unlock` 只在 `config-linkedsemi-alt.h:38-40`
    （`#if CONFIG_MBEDTLS_THREADING_LINKEDSEMI_ALT` → `MBEDTLS_THREADING_ALT` + `MBEDTLS_THREADING_C`）下可见
    ⇒ 缺它时构建报 `unknown type name 'mbedtls_threading_mutex_t'` 外加一串
    `implicit declaration of mbedtls_mutex_*`：**一堆错误、真因只一个**，别顺着 secondary error 查。
    **Kconfig 不会替你补**：`MBEDTLS_THREADING_LINKEDSEMI_ALT` 是独立 bool（默认 n，
    `zephyr/soc/linkedsemi/lsqsh/otbn/Kconfig.mbedtls:129`），SHA ALT 不 `select` 它。
    **勾上即可、无需手写初始化**：`zephyr/modules/mbedtls/zephyr_init.c::_mbedtls_init()` 在 `MBEDTLS_THREADING_ALT` 下自动调
    `mbedtls_zephyr_threading_init()`（`threading_alt.c` 把 mbedtls mutex 映射到 `k_mutex`）——
    `sha256_alt.c:153` 那句被注释掉的 `mbedtls_zephyr_threading_init()` 是遗留、别照抄加回来。
    **范围按源文件判、不按 `*_ALT` 一律论**：SHA256/SHA512 ALT 需要 —— SM3 的硬件实现也写在
    `sha256_alt.c` 里，且 `zephyr/modules/mbedtls/CMakeLists.txt:120-127` 在 `SM3_*_ALT` 下同样编入该文件
    ⇒ **只开 SM3 也逃不掉**；SM4（`sm4_alt.c`）与 AES（`aes_alt.c` 用 `K_MUTEX_DEFINE`）不需要。
    样板 `otbn_selftest/cpu1_otbn_selftest/prj.conf:41-58`。
    **配齐后必核链接预算**：这批 ALT 常与 `CONFIG_MBEDTLS_ENABLE_HEAP` + 大缓冲同时出现，而 2os cpu1
    RAM 仅 256 KB（map `RAM 0x40000`）；实测 `_mbedtls_heap` 64 KB + `perf_buf`/`trng_buf` 各 64 KB +
    DMA `nocache` 32 KB×2 + libc `malloc_arena` 32 KB ⇒ `bss will not fit in region RAM`（溢出 106496 B）。
    核法 = 看 `.config` 的 `MBEDTLS_HEAP_SIZE` 与 map 里 `.bss`/`.noinit`/`nocache` 的大户排行，**别只看 prj.conf 写了什么**。
30. **单出口 + 多个可并发 printk 写入方 ⇒ 机读行会被逐字符切开，必须 `CONFIG_PRINTK_SYNC=y` 或收敛成单写者（★ G-PERF-PRINTK-INTERLEAVE）**：
    工程把机读数据（`<PREFIX>:<core>:…`、`ZT_BOOT <core>`、`PASS - <name>`、`PERF …`）都从**同一串口**
    输出时，同一 console 上不得有第二个可并发写入方；有两方就必须真正串行化：
    - **`LOG_MODE_MINIMAL` 下 LOG_* 也是 printk 写入方**（`z_log_minimal_printk()` → `vprintk()`）⇒ 与自建线程的
      `printk` 同域，`CONFIG_PRINTK_SYNC=y` 可把整行串起来（`zephyr/lib/os/printk.c` 的锁只在该项为 y 时存在）；
      `=n` 时两个调用可在 `char_out` 层**逐字符**交错。
    - **`LOG_MODE_DEFERRED` + UART backend 的写入方不在 printk 锁内**（backend 直接 `uart_poll_out()`）⇒
      `PRINTK_SYNC=y` **不够**，必须把协议输出收敛到**单写者**或行级缓冲（否则仍是既有切行形貌）。
    生成期自查：`grep -n "printk" <cpu*>/src/*.c` + prj.conf 的 `LOG_MODE_*`；两者都指向同一 console
    且未设 `PRINTK_SYNC` ⇒ 命中（当前 810 的 `projects/**/*.conf` 里 `PRINTK_SYNC` **一处都没有**）。
    形貌/判据/修复顺序见 `debug-knowledge` zephyr 域 `printk-writer-interleave-breaks-prefixed-lines.md`
    （机制单一来源）；判读侧 `qsh-test-compare` §1 第 7 条、`qsh-test-run` §5。
    **实例（perf_test）**：cpu1 `telemetry_thread` 的 `printk("PERF_TEST:CTRL:…")` 与测试线程/ztest 并发
    ⇒ 中继前缀被切碎、`split_ctrl_relay` 丢行、`cpu2::boot` 假 FAIL。⚠️ 同一报告里 cpu2 项缺失还叠加了
    一个**独立的 token 格式缺口**（`OPEN_ITEMS` O-51）⇒ 只修 PRINTK_SYNC 不会单独转绿。
31. **重型 crypto 项先算主线程栈预算（★ G-CPU2-MAIN-STACK）**：
    ztest 用例默认跑在 **main 线程**（`CONFIG_MAIN_STACK_SIZE`）；**预算按「实际执行调用的线程」算** ——
    调用若在自建线程 / 工作队列里，核 `K_THREAD_DEFINE` 第 2 参 / `CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE`
    （默认 **1024**，同族先例 `KNOWN_ISSUES` #123）。OTBN RSA 本地路径
    `mbedtls_ls_otbn_rsa_modexp()` 一帧就有 4 个 `MBEDTLS_MPI_MAX_SIZE` 缓冲
    （`n_le/exp_le/in_le/out_le`，`rsa_alt.c:456-463`；`MBEDTLS_MPI_MAX_SIZE=1024`，
    `mbedtls/bignum.h:73`）⇒ **仅这 4 个数组 = 4096 B**，再加 `rsa_otbn_modexp()` 内部帧，
    4096 B 主栈**首次调用即** `ZEPHYR FATAL ERROR 2: Stack overflow on CPU 0`
    （`Current thread: …(main)`，store fault）⇒ kernel panic、本核后续项全缺。
    **生成纪律**：工程含 OTBN RSA/ECC、mbedtls 互操作等重型 crypto 项 ⇒ 主线程栈按
    **16384** 配（实测值，见下），核算式 `MAIN_STACK_SIZE ≥ Σ(调用链上最大一组栈缓冲) + 余量`，
    **别只看单个 `MBEDTLS_MPI_MAX_SIZE`**；RSA keygen 路径同样有 3~4 KB 级栈数组
    （`rsa_alt.c:314-317`）。**实测（perf_test `case_default`）**：cpu2 `prj.conf` 仅把
    `CONFIG_MAIN_STACK_SIZE` 4096→**16384**、`-p always` 重建后，cpu1 21/21 + cpu2 11/11 PASS、
    两核 `SUCCESSFUL`（32/32），`rsa2048_modexp` PASS 且 `ops/s=15.86`（us=63071），无 panic/复位/超时。
    ⇒ 4096 是唯一必要因，**无需**把函数改独立线程或改静态/堆缓冲。机制/修法 KNOWN_ISSUES #134；
    校验 qsh-test-validate §1.3。
32. **开硬件加密 ALT 先核它 `DEVICE_DT_GET` 的外设节点是否 okay；两核共用同一控制器时要算争用（★ G-SHA-HWALT-DMAC2）**：
    `sha256_alt.c:824-846` 在 `(SHA224_SHA256_..._HARDWARE_ALT || SM3_..._HARDWARE_ALT) && CONFIG_DMA`
    下无条件 `DEVICE_DT_GET(DT_NODELABEL(dmac2))`（`CONFIG_SHA224_SHA256_SM3_DMA1` 默认未定义 ⇒ 恒选 dmac2），
    而 `lsqsh.dtsi:163-177` 的 `dmac2` 与 cpu2 板级默认都是 `disabled` ⇒ 编译报
    `__device_dts_ord_<N> undeclared`（**节点有 DT ordinal、没有 device**），不是头文件/驱动缺失。
    修法 = 该核 overlay 加 `&dmac2 { status = "okay"; };`（与 #82 的 DW SPI 同一依赖；cpu1 侧
    perf_test 已如此）。
    **但这不是无代价的直连**：给 cpu2 开 dmac2 后两核同用同一 DMA 控制器，实测 cpu1 的 sha256 perf
    从 ~44 µs 塌到 **10,000,116 µs/轮**（每轮 10 s 超时）并报 `E: dmac@40042000: status_intr = 0`；
    cpu2 侧换回 OTBN ALT（不碰 dmac2）后 cpu1 恢复 23~70 MB/s。⇒ cpu2 硬件 SHA 方案必须把两核
    DMA 争用计入。形貌是"只改 cpu2 配置，cpu1 既有项突然超时" ⇒ **先疑 DMA 争用，别按 cpu1 驱动
    回归排查**。机制/实测 KNOWN_ISSUES #135；校验 qsh-test-validate §1.3（WARN）。
33. **MBOX 共享区是固定 4 KiB carve-out，按 DT 全部 consumer 的 TX+RX 容量静态分配 —— 加通道前先算预算（★ G-MBOX-4K-BUDGET）**：
    `mbox_linkedsemi.c:311-327` 对**每个** `status="okay"` 的 `&mbox` 子节点生成 TX+RX 两个 region，
    各占 `sizeof(struct fifo_env)(=12) + width×depth` 字节 ⇒ 单个 consumer 预算
    `(12 + tx_w×tx_d) + (12 + rx_w×rx_d)`（tx/rx 等宽等深时 = `2×(12+w×d)`）。
    板级现有 5 个 consumer 共 **280 B**（24×1 / 32×1 / 8×1 / 8×1 / 2×4），
    `mbox_memory` = `DT_SIZE_K(4)`（`lsqsh_evb_cpu{1,2}.dts`）。自加通道只能从剩余空间扣，
    且**两核共用同一份 DT 消费集**（不是各算一份）。实测 perf_test 曾用 4 个 `64×8` 通道
    （+4192 B，合计 4472 B）⇒ 两核都报 `region 'MBOX' overflowed by 376 bytes`；降到
    `64×4`×4 + `128×2` 后 5 通道合计 2960 B（`objdump -h` 的 `MBOX` 段 `0xb90`）通过。
    **判据** = `objdump -h <build>/**/mbox_linkedsemi.c.obj` 的 `MBOX` 段 Size vs 4 KiB；
    **别按 RAM/SRAM 总量排查** —— 这是独立 carve-out，与 `RAM` 区无关；也别只看一核。
    同族 KNOWN_ISSUES #66 / #122 / #132；overlay 生成规则 `§1.8 第 5 条`；校验 qsh-test-validate §1.3。
34. **DMA 用例的单 block 字节数受板级 DT `ctlh-block-ts-mask` 限制（★ G-DMAC1-BLOCK-TS-MASK）**：
    本板 `dmac1`/`dmac2` 的 `ctlh-block-ts-mask = <0x7ff>`（`zephyr/dts/riscv/linkedsemi/lsqsh.dtsi`）
    ⇒ 单 block transfer-size 上限 **2047 B**；`dma_config()` 在 `block_cfg->block_size > block_ts_mask`
    时 `LOG_ERR "… block size too big <n>"` 并返 `-EINVAL`（`dma_dw_common.c` 的 `dma_dw_config()`），
    **不是驱动缺陷、也不是配置漏项**。实测 perf_test `mem2mem`：`dma_config size=4096` 被拒，
    而同一项此前已有完成的 `PERF dma | mem2mem | bytes=10240 | us=463 | MB/s=22.12`
    （`PERF` 报总量，不能反推单 block）⇒ 通道可用、问题在 sizing。生成 DMA 类用例**先读该实例
    DT 属性**，按 `block_count` 拆块或自限 ≤ mask 值；别把"驱动配置失败"记成驱动缺陷。
    机制/判定 `debug-knowledge` zephyr 域 `dw-dma-block-size-cap-from-dt.md`；
    证据 `perf_test-run1-serial_TGT.log（本地诊断日志，已清理）`。
35. **合并 set 的伴测核契约：主动核不得用一次性 READY 判活（★ G-ITEST-PERF-MBOX-NO-READY，修 + 实测）**：
    合并 set 常给某个 suite 配**极简伴测**（本套 `itest_all/cpu2/src/echo_peer.c` 收到帧**原样回环**），
    而原 standalone 伴测（`perf_test/cpu2_perf_peer/src/main.c`）启动时发一帧 `PERF_READY_MAGIC`，
    该发送又被 `ITEST_PEER_NO_MAIN` 编译掉 ⇒ 主动核 `zassert_true(peer_ready, "peer did not report READY")`
    **结构性必挂**：每次全新启动都 FAIL，与耗时/时序/环境无关。
    **纪律**：判"对端在不在"用**回环自证** —— 发 N 帧 `HELLO` 魔法字，收到任一帧回显即视为存活（带超时重发）；
    `READY` 只作**兜底**（standalone 伴测仍会发）。伴测核**不要**为迎合而加心跳/READY 广播：
    mbox 通道是**单向定容 FIFO**，心跳会把 `fifo full, channel: N` 刷屏（本套实测 260~798 条/轮）。
    **判据**：suite 若**每次**全新启动都挂在同一句"等对端就绪"上，先
    `grep -n "READY\|HELLO" <伴测源> <suite 源>` 判握手是单向还是双向，**别去调超时**。
    实测（修后）：`itest run safe` 内 `perf_mbox PASS (1/1)`、`ops=500 / 23325 µs / 21436 ops/s`，
    cpu2 `channel: 7` **0 条**。本套契约另记在 `integrated/sets/itest_all/COVERAGE.md`。
36. **负路径用例：篡改必须发生在正对照之后，且"必须失败"那次调用要真的吃到被篡改的值（★ G-NEGCTRL-TAMPER-ORDER）**：
    一个 helper 同时承担"正对照（原始输入必须成功）"与"负路径（篡改后必须失败）"时，篡改语句
    写在正对照之前 ⇒ 正对照先被污染、**负路径根本没走到**；若"必须失败"的调用又仍传**未篡改的原始值**，
    即使前一条放行也会因 `ret_bad==0` 再挂一次。两种写法都是**必 FAIL**（不会变成假 PASS）——
    所以现场形貌是"负路径项永远挂在**正对照**断言上"，最容易被误读成被测驱动坏了。
    实测（`crypto_api_test` 的 `sm4_ext_test.c::ext_auth_fail()`）：`tamper_tag` 分支把
    `ext_tag2[0] ^= 0x01` 放在正对照解密之前、`ret_bad` 仍传原始 `ext_tag` ⇒
    `sm4_gcm_tag_tamper` / `sm4_ccm_tag_tamper` 恒停在 `:262 (ret_ok not equal to 0)`；
    同 helper 的 `tamper_aad` 分支把篡改放在正对照**之后** ⇒ 两项正常 PASS（`bad_ret` ccm=-1 / gcm=-14）。
    **同一 helper 两个分支一正一反 ⇒ 可直接定位为写法问题，不必怀疑驱动**。
    **生成纪律**：① 顺序 = 正对照 → 篡改（只作用于负路径那次调用）→ "必须失败"调用；
    ② 负路径调用取**篡改后的副本**（`tamper_x ? buf2 : buf`），不得回退到原始值；
    ③ 正对照失败给独立判词（`"… positive control failed"`），别与负路径断言混成一条。
    检查项 `qsh-test-validate` §1.10 ae；判读侧 `qsh-test-compare` §2；条目 `KNOWN_ISSUES` #159。
37. **cpu2 的破坏性复位用例不得用 `__noinit` 承载跨复位判据（★ G-ITEST-APP-IWDG-RESET-NOINIT-LOST）**：
    cpu2 的 APP_IWDT（`WDT_FLAG_RESET_CPU_CORE` → `APP_IWDT_HART_RESET`）复位**会清 SRAM**：装狗前写下的
    `__noinit` 魔法/phase 复位后读回 **0**（真实案例：某 cpu2 破坏性用例的 `__noinit` 魔法地址
    `0x10088e80` 复位后读回 `0x00000000`，固件确实先存了 `0x41505744`，反汇编已核；已排除 Zephyr bss
    清零与镜像重拷，见 `KNOWN_ISSUES` #150）。
    用「装狗 → `k_sleep(K_FOREVER)` → 复位后 `SYS_INIT` 读回魔法就判 PASS」的用例会**静默不出裁决行**
    （串口只有 `armed` → `reset_reason=9` → `peer ready`，永远等不到 PASS/FAIL）；且会话在复位时失效
    ⇒ cpu1 侧恒 `peer session NOT opened … start=-71/-116` + `===== cpu2 <组>: INCOMPLETE =====`，
    cpu2 收到重试打 `resync START without a verified HELLO session -> NACK`。这两个形貌容易被读成
    "结果丢失/通道坏"，实为**判据载体失效**。
    **正确形态**：裁决放**复位不到的那一核**（cpu1：读 baseline → 请 cpu2 装狗 → `k_msleep` + READY
    心跳 → 读 `RESET_INFO` 的 `reset_reason`，即 `KNOWN_ISSUES` #150 的单步仲裁），或改用复位后能重放的
    载体（如 cpu1 单核组）。**生成自检**：判据若依赖"对核复位后 RAM 里的值"，先问那个段会不会被复位清掉；
    别用"补采集/重跑/加长窗口"处理。`qsh-test-run` `ref-run-traps.md` 破坏性 WDT 段；判读侧
    `qsh-test-compare` §2。
