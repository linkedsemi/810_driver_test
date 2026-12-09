<!-- ref: 参考文件，非 skill 本体；由同目录 SKILL.md 按需引用。
     拆分自原 SKILL.md 同名章节，内容逐字保留。-->

# qsh-test-run 累积陷阱清单（判定 / 测量 / 合并集）

- **负向证据（"某日志消失"）在"镜像没编入产出该日志的源码"时真空成立、不是有效前后对比（★ 覆盖盲区）**：
  核"某驱动/内核日志消失"前，先确认**被测镜像真的编译了产生该日志的源** —— 该源被 CONFIG 门控未编入时，
  该日志**改前改后都不存在**（基线亦无）⇒ "日志消失"两端都真、与改动无关，验证**空转**。
  实例：`otbn_delegation_test` 的 client（cpu2）**未编 `otbn_common.c`**（`CONFIG_LINKEDSEMI_OTBN` 未 set）
  ⇒ 客户端串口**本就没有任何 `ls_otbn` init/deinit 日志** ⇒ "在同一个客户端镜像上核该日志消失"真空成立。
  **纪律**：B 类（负向）验证**必须钉到会编译目标源的镜像**（如会编 `otbn_common.c` 且 CLIENT=y 的
  wolfssl-client 类），或先核 `CONFIG_<X>` 是否 set 再谈"该镜像碰不碰 X"。判据 = 核 `.config` 的开关 +
  `nm <elf>` 的符号集（符号缺席 = 该源没编进来）。与 §4.2「任务书前提须标为假设」同族（G-REDRUN-1 /
  G-DEADFILE-COMPILE-FALSE）；覆盖矩阵侧见 qsh-test-gen §1.6 第 14 条。
- **对比 / 实测类任务的测量口径（G-OTBNDEL-PROXY-DIFF-IS-ENTROPY-NOT-BUS / G-TRNG0-IS-APB-NOT-DWTRNG）**：
  报"两条路 A 比 B 快 / 慢 X"之前，先确认**两侧的外部依赖同源**（随机源 `f_rng`/熵、超时、日志级别、
  预热/缓存、编译开关、输入数据）—— 不同源则差值**不可归因于被测通路**（实测：OTBN 代理 vs 本地的
  ~60 ms 差几乎全是**熵源成本**，非往返；两侧对齐熵源后差值塌到 ~0~2 ms）。**小 N 不可信** ——
  API 内部残留缓存会被下一调用白捡、`min` 出低一个数量级的伪影（实测阻塞 `entropy_get_entropy()`
  N=1 时 `min` 低至 2 µs）；耗时判据只看 **N≥16**、预热轮与判别轮分开。另：查"某 API / 通路慢"前
  **先核任务书点名的实现文件是否真是 enabled 的驱动**（DT chosen/别名 → compatible → Kconfig →
  构建 `.config` 三处对齐；`status="disabled"` 的节点不编进驱动）。招式 `debug-knowledge` common 域
  `align-external-deps-before-comparison.md`、zephyr 域 `task-sheet-file-vs-enabled-driver.md`。
- **耗时的分辨率先对准量程（G-OTBN-EDN-BLOCK）**：`k_uptime_get()` 的台阶 =
  `1/CONFIG_SYS_CLOCK_TICKS_PER_SEC`（本板 10000 Hz ⇒ **0.1 ms**），报 ms 级操作只剩 8/9 的量化值
  （同一 8.912 ms 的 modexp：`k_cycle_get_64()` 报 8912 µs，KAT 的 `k_uptime_get()` 报 `ms=9`）。
  **亚毫秒/毫秒级精确耗时用 `k_cycle_get_64()`**（周期 ÷ `CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC`；
  需 `CONFIG_TIMER_HAS_64BIT_CYCLE_COUNTER=y`，本板 600 MHz 已开），k_uptime/墙钟只作秒级与跨复位口径。
  硬件随机源回调的**计数**同理不可直接当请求数/字节数：一次 EDN 请求连调 **8** 次填 8 words
  （同次实测 RND 9024 words = 1128 请求 = 282×32-word 块、URND 3856 words = 482 请求 = 241×16-word 块）
  —— 换算与"恢复后增量=0"的取证法见 `debug-knowledge` mcu 域 `edn-random-callback-granularity.md`。
- **日志/串口"节拍"类测量：先算物理下限、实测波特率，再谈配置项（G-SHELLQUEUE-TIMEOUT-NOT-PACING / G-LOGFLOOD-CRITERIA-NOT-REPRODUCED）**：
  报"日志多久吐完 / 行距多快"前，先按 `行字节数 × 10 bit ÷ 实际波特率` 算出**物理下限**并核实际
  波特率（115200 下 ~130 B/行 ≈ **11.3 ms**；同尺寸行在 **2400 下 = 542 ms**）。实测节拍始终贴该
  下限走，**与 `CONFIG_SHELL_BACKEND_SERIAL_LOG_MESSAGE_QUEUE_TIMEOUT` / 队列深度无关**
  （TIMEOUT=1 仍 ~11–14 ms/行；2400 下 TIMEOUT=0 仍 ~540 ms/行）⇒ 任何"某配置能压到 X ms"的说法，
  X 小于该下限即**物理不可能**，先怀疑配置项被误解再上板。另：队列溢出/覆盖会**静默丢行**
  （`dropped` 计数可能为 0）⇒ 判"吐出多少条"必须同时核发送端总数。详见 `debug-knowledge` zephyr 域
  `shell-log-pacing-follows-uart-not-queue-timeout.md`。
- **watchdog abort 在 ztest 里是 `PASS`，`summary` 里是隐形（G-ITEST-WD-ABORT）**：
  外部 watchdog 用 `k_thread_abort()` 终止挂死用例，**不走 `ztest_test_fail()`** ⇒ 该项仍打印
  `PASS - <name> in 5.xxx seconds`（耗时 = 被中止前的时长）；suite 行的 FAIL 来自运行器
  注入的超时计数。`itest summary` 只读 ztest per-test 统计 ⇒ 显示 `PASS (2/2)`，
  **单看 summary 看不到这次超时**。判"隔离是否生效"看当轮四项：`TIMEOUT ... aborting test
  thread` 行 + suite FAIL + 命令返回/提示符复现 + 后续 suite 正常跑且 uptime 单调递增。
  要让 summary 反映超时，需把超时计入 `stats->fail_count`（未改）。招式 `debug-knowledge`
  zephyr 域 `watchdog-abort-recorded-as-ztest-pass.md`。
- **系统复位会清零 ztest 统计（G-ITEST-RTC-DRIFT-RESET）**：suite 执行中若发生
  整机复位（日志出现 `flash reset...` / `Flash Boot...`、uptime 回跳），RAM 里的 per-test 统计归零
  ⇒ 批次结束的 `summary` 只统计**复位后**跑过的 suite（实测只剩 rtc/wdt，pass=29），
  **不是**"其余 suite 没跑"。判据：跨复位用**每次 run group 的输出**对账，不用全局 summary；
  需完整台账就补跑被清零的 suite，并在报告里分段标注。
- **suite 行与 group 聚合是「累计值」，不是本轮增量（G-ITEST-CUMULATIVE-STATS）**：
  同一 boot 内重复跑同一 suite（含先单跑再 `itest run safe`）时，ztest 的
  `stats->pass_count/fail_count` **不因再次执行而清零** ⇒ suite 行与组聚合逐次累加
  （实测 iopmp `7/7→14/14→21/21→28/28→35/35`）；`itest run safe` 打印 `pass=181 fail=2`，
  而该次**实际新增 = 143 PASS / 1 FAIL**（差值来自先前轮次的 iopmp/spif）。
  **本轮量**取同命令的 `results: pass=… fail=… not_run=…` 快照，或与上一轮 summary 作差；
  suite 行只当累计台账。同一 FAIL 原因会按执行次数重复打印（`fail_used` 只在 boot 复位），
  去重按 `idx`。两个口径并列**不是数据矛盾**，也不代表用例失败 —— 逐项 `PASS -` / `FAIL -` 才是判据。
  见 `KNOWN_ISSUES` #131。
- **破坏性 WDT 子命令排序：`sec_iwdg`/`pmu_iwdg` 的 PHASE 1 裁决会 `k_sleep(K_FOREVER)` 挂死 shell，必须是最后一步**：
  `itest hwreset <target>` 不是 ztest 用例，走 `__noinit` phase 状态机（`projects/sec_iwdg_cpu1_test/cpu1_sec_iwdg_test/src/{wdt_destructive_test.c,wdt_pmu_reset_test.c}`）。
  一次完整循环 = 装狗（PHASE 0，命令不返回、等复位）→ 复位 → **再调一次**读裁决（PHASE 1，打完
  `PROJECT EXECUTION: …` 后 `k_sleep(K_FOREVER)`）。⇒ 裁决命令**永不返回**、shell 线程被永久占用，
  之后的命令零响应（不是固件挂死，也不是串口坏）。实测：每读一次裁决就**整片重烧**一次
  才能继续（`d2c` → `d2_restore` → `d3a` → `d3c` → `d3_restore` → `d4`）。
  `app_iwdg` 是例外：**单步仲裁**（cpu1 读 baseline → 请 cpu2 装狗 → `k_msleep(4000)` + READY 心跳
  → 读 `reset_reason==9`），一条命令即 PASS、不挂 shell（`KNOWN_ISSUES` #150）。
  phase 存 `__noinit`、**跨重烧存活**：残留 `phase==2` 会打 `PHASE 2: stale noinit state …` 并在
  同一次调用重来；`phase==1` 且本次不是看门狗来源会打 `STALE: …` 清零重来（已实现、归档未触发）。
  判据：K5=6 / K6=4 只认 `PHASE 0: install …` 那一轮，`PHASE 1` 里 `Reset reason` 是烧录/上电原因
  ⇒ 状态残留（`KNOWN_ISSUES` #151）。
- **破坏性用例的判据不能存在被复位的那一核 `__noinit` 里（G-ITEST-APP-IWDG-RESET-NOINIT-LOST）**：
  cpu2 的 APP_IWDT HART 复位**会清 SRAM** ⇒ 装狗前写的 `__noinit` 魔法复位后读回 0。形貌 = cpu2 有
  `app_iwdg armed (1000 ms)` → `reset_reason=9 (…, watchdog)` → `peer ready`，但**没有裁决行**；
  cpu1 恒 `peer session NOT opened … (ready=0 pair=1 hello=0 start=-71/-116)` →
  `===== cpu2 <组>: INCOMPLETE =====`，cpu2 收到重试打 `resync START without a verified HELLO
  session -> NACK`。**判读**：这类 `INCOMPLETE` 先看 cpu2 有没有裁决行；没有 ⇒ 判据载体失效
  （不是通道丢结果，补采集/重跑都不会变）。裁决必须在 cpu1（单步仲裁读 `RESET_INFO`），
  或改为 cpu1 单核组。`KNOWN_ISSUES` #150 / `qsh-test-gen` `ref-gen-guard-rules.md` 第 37 条。
  **若此前跑过 `itest run all`**：失败会话的重试循环会刷 `mbox: fifo full, channel: 9`
  （实测 2105 行 / 146 s）且通道不自行恢复 —— 其后 `run i3c` cpu1 本地 34/34 但
  `done -> INCOMPLETE`。见连续该行先按 #149 判控制通道已死，**重烧**是唯一可靠恢复；
  干净 boot 不先跑 `run all` 无此洪泛（复位后 `run i3c` 组行 `done -> PASS`、summary 69/69 =
  cpu1 本地 34 + cpu2 35）。
- **`itest iopmp_probe` 的 `ZEPHYR FATAL ERROR 0` 是预期破坏性路径，别当 panic**：
  cpu2 撞 IOPMP 拒绝区 ⇒ `mcause: 5, Load access fault` / `mtval: 100c0000` + `not Halting system`
  + `Current thread: … (i2c_mode)`，随后 3 s 探针看门狗复位、cpu1 打 `cpu2 is back up`、最后
  `IOPMP: cpu2 denied, cpu1 allowed -> PASS`。**别按"窗口内扫到 FATAL 就判失败"**（本轮自动健康检查
  记 `panic_lines=1`，天真的扫描会误报成失败）。判据三条缺一才判 FAIL：`not Halting system` +
  本核复位后重新 boot 且对端 `is back up` + 自身裁决行；⚠ 第一条**单独无判别力**（可恢复的
  `Store/AMO access fault` 也有、且不复位），决定性的是后两条
  （`KNOWN_ISSUES` #152 / `qsh-test-compare` §2、§4.1）。
  ** build104 复核补充（同一探针的三条判读）**：
  ① **武装是安全的，前提是规则表已随启动装载**：`CONFIG_IOPMP_LINKEDSEMI=y` + DT 分区表时，
     `iopmp_probe` 前后 `MD_CFG` 均为 `0x3`，cpu2 控制读放行、越权读 `rc=-116` 后 `is back up`。
     反例 = build100：武装前 `MD_CFG=0x0`（空表/未装载）时写 `-> 0x3`，对端心跳当场冻结、串口 0 字节
     ⇒ 规则表为空时武装会按默认拒绝打死对端（机制未定位，见 `KNOWN_ISSUES` #185）。
  ② **启动期没有 `iopmp:` 日志不等于未启用**：init 只在出错时 `DEV_ERR`，成功路径无 `LOG_INF`
     ⇒ 判启动使能看 `MD_CFG before = 0x00000003` + 实际拒绝，别找日志行（`KNOWN_ISSUES` #186）。
  ③ **组行 `INCOMPLETE 1/2` 只属双核组时代**：双核组里 `iopmp_probe_target` 被拒后必 trap + 看门狗复位，
     结果赶不上复位前落地 ⇒ 组行固定 `INCOMPLETE 1/2`（build105 改锚点 `dispatch=false` 仍 1/2）。
     **build106 起 `iopmp_probe` 改 cpu1 单核组**：`itest list` = `1 logical / 1 endpoint(s)`，实测
     `PASS (1/1)` + `===== 'iopmp_probe' done -> PASS =====`。判 PASS 仍看 cpu1 控制器行 +
     `cpu2 is back up`；cpu2 被复位（`reset_reason=9`）后重新 `peer ready` 是设计内路径
     （`KNOWN_ISSUES` #187）。
- **`auto-resume …` / `busy: another run is in progress` 两行不是 run 失败、也不是重入（
  G-ITEST-AUTO-RESUME-RACES-ACTIVE-RUN）**：**更新：续跑功能已整体移除**
  （`itest resume` 命令、auto-resume 线程、`core/itest_resume.c/h` 全部删除），新固件不会再出现
  `auto-resume` 行；以下记录仅作历史。整合固件的续跑线程在 stage init **末尾**创建再
  `k_msleep(1000)`。**仅当** shell 早于 stage init 完成即可用（peer 握手慢时 stage init 可拖到 ~4 s，
  其间提示符已可用）**且**启动后约 5 s 内就下命令时才触发：线程醒来时 `itest_resume_pending()`
  读到的是**当前在途 run** 的记录（实测 `auto-resume group 'safe' from suite 6`），随后被
  `run_busy` 的 CAS 正确拒绝（`busy: another run is in progress`）⇒ **不重入、计数不受影响**
  （实测该次 safe 仍完整 12 suite / 143 PASS / 1 FAIL，`results:` 与逐项 `PASS -` 均与聚合一致；
  该 1 FAIL 是 spif 的既有真实失败，与本两行无关）。
  **不得据此判 run 失败、重入或统计异常，也不要重跑**；判据仍是逐项 `PASS -` + 组行的
  `suites=N` + 同命令的 `results:` 快照（上一行口径）。peer 快速就绪时（run11 未出现该两行）不触发。
  **★ 该标记是 `__noinit`，chip-erase 重烧 + `--reset-and-run` 后仍存活（
  G-ITEST-RESUME-STATE-SURVIVES-REFLASH-RESET）**：擦写只动 flash、复位不掉 RAM
  （`itest_resume.c` 注释即写"survives a warm reset; a power cycle may lose it"）⇒ 下一轮 boot
  仍打 `[itest] auto-resume group '<组>' from suite N` 并**重跑该组后续套件** —— 可能停在
  `ran 0 suites -> NOT COVERED`（实测 `i3c_controller` from suite 7），也可能**真的跑起来**
  （实测 `safe` from suite 10 → `Running TESTSUITE perf_dma` 起连续数套件）。归档 26 份 c1 日志中
  **5 份**带该行（跨多次重烧仍存活）。做**会话状态类实验**（打印时机 / 单组 vs 全量）时命令前先认这一行：
  出现即含上一轮的 run 记录，报告里切段标注、不计入本轮增量（累计口径见上一条）。
  **清标记无 shell 命令**（`itest_resume_clear()` 无调用者）⇒ 断电重上电，或 GDB 把 `resume_state`
  首字段（`magic`）写 0（`nm <elf> | grep resume_state` 取址）。证据
  `integrated/runs/2026-10-27-summary-timing2/retry2/c1.raw.log` 偏移 4258-4472（0 套件形貌）·
  `integrated/runs/2026-10-27-regress1/attempt2/c1.raw.log`（真重跑形貌）。
  行为说明见 `integrated/README.md` §4；证据 `integrated/build/run12/RESULTS.md` §5.4/§6.5。
- **跑 perf / 长测量前先核镜像的算法路由（G-ITEST-CRYPTO-OTBN-UNION）**：
  同族算法项已出现 `-EBUSY(-16)` / `-0x4090`(-16528) / `-0x4190`(-16784) 时，说明该镜像可能把
  RSA/ECDSA **路由到了 OTBN**（多个 prj.conf 并集注入所致，见 `qsh-test-gen` §1.6 第 25 条），
  **先修配置再跑 perf**——否则拿不到可信性能数据，还可能整段无输出。
  实测（`itest_crypto_hw` run6）：`itest perf` 发出后**全程无输出、shell 命令线程不再返回**
  （Ctrl-C 不能中断正在执行的 shell 命令；读回 0 字节只证明命令线程仍被占用）。
  perf 的代码顺序是 SHA → AES/SM4 → ECDSA → RSA，同套件 ECDSA/RSA 已返上述错误码，
  **最可能卡在 ECDSA/RSA 段 —— 但未捕获任何 perf 输出，属【假设·未验】，不得当结论引用**。
  同轮另有并发方重建该构建目录并接管板卡（§1「并发重建同一构建目录」）⇒ **"卡在 OTBN 段"
  与"被并发方打断"两种解释都未被区分**，不得只取其一。
  处置：换纯软件路由的新镜像重跑，并在报告里显式作废本次测得的"无输出"。
  证据 `integrated/build/run6/RESULTS.md` §4。
- **同一行日志出现两次 ≠ 被调用两次（G-ITEST-BOOTLOG-DUAL-BACKEND）**：
  同时开 `CONFIG_LOG_BACKEND_UART=y` 与 shell serial log backend 时，每条 `<inf>` 打两遍
  （一份无前缀、一份带 `uart:~$ `），**时间戳完全相同**。数事件按**唯一时间戳**，不按行数：
  同时间戳 + 两种前缀 = 一次调用的重复输出；不同时间戳 = 真的多次。招式 `debug-knowledge`
  zephyr 域 `multi-log-backend-duplicate-lines.md`。
- **单出口上的"缺失项 / `ZT_BOOT` 未收到"可能是行被切开，不是对端没跑（
  G-PERF-PRINTK-INTERLEAVE）**：核本轮原始 log 有没有前缀碎片（`PERF_TEE: …` / `ST:CTRL:FAILE: …` /
  `TRL:ZT_BOOT CTRL` 一类），再核 `.config` 是否 `# CONFIG_PRINTK_SYNC is not set` 且同一 console
  有第二写入方（`LOG_MODE_MINIMAL` 的 LOG_* 也算 printk 写入方）。判据/形貌见 `qsh-test-compare`
  §1 第 7 条，修法见 `qsh-test-gen` §1.6 第 30 条（机制单一来源 `debug-knowledge` zephyr 域
  `printk-writer-interleave-breaks-prefixed-lines.md`）。**不得**据此判固件没跑或驱动回归，
  也不得放宽解析正则。⚠️ perf_test 的同一份报告还叠了独立的 token 格式缺口（`OPEN_ITEMS` O-51），
  只修 PRINTK_SYNC 不会单独转绿。
- **取 `PERF …` 行不能用行首锚点（G-PERF-LINE-INTERLEAVE）**：性能行由用例线程
  `printk`，同 console 还有第二个写入方（实例：500 ms 的 GPIO toggle 线程）⇒ 行会被**行内切开**
  （实测 `I: [GPIPERF crypto | sha256 …` / `OPERF crypto | sm3 …` / `] PA05 PERF crypto | sm4 …`）。
  `^PERF ` / `startswith("PERF ")` 会**静默漏行**（该工程共 19 条 `PERF` 行，严格匹配只得 **16**
  条）。取数用宽松匹配 `PERF[^|]*\|[^|]*\|`，并核**条数 == 打印点数**（实例 19 条，含 mbox 的
  `ops/s` 行）。
  机制与上面「单出口 + 第二写入方」同源（`debug-knowledge` zephyr 域
  `printk-writer-interleave-breaks-prefixed-lines.md`）；**别**为这条放宽协议正则（判读侧
  `qsh-test-compare` §1 第 6/7 条）。证据 `perf_test-run1-serial_TGT.log（本地诊断日志，已清理）`。
- **`E: mbox: fifo full, channel: N` 不是 `K_MSGQ` 深度不够，也不是失败证据（O-50）**：
  该行来自驱动 **TX fifo**（`mbox_linkedsemi.c:187` 的 `general_fifo_put_size()` 失败 ⇒ `-ENOSPC`），
  容量由 DT `mboxes` 的 `tx_fifo_width`/`tx_fifo_depth` 决定；应用层 `K_MSGQ` 深度是**另一套队列**。
  实测 perf_test 两侧 `K_MSGQ` 深 16/8 → 128 后 `proxy_erase/read/write` 全 PASS（47–153 ms），
  而 hw / otbn 仍各有 19 / 18 条该日志；**反证**：还是这些操作 FAIL 的上一轮，该行只有 7 / 3 条
  ⇒ **条数与成败无关，不数行数**。判定看代理操作是否超时 / 是否有 PASS token；发送方对 `-ENOSPC`
  须重试（`proxy_send()` 200 × 1 ms）。机制/定深单一来源 `debug-knowledge` mcu 域
  `mbox-channel-width-dt-fifo.md`。
- **同一镜像内 suite 顺序会改变结果：跨 suite 的全局状态互相污染（G-ITEST-ST-HEAP-ORDERS-ROBUSTNESS-FAIL）**：
  实测 `itest run st` 的 `st_heap` teardown 调 `mbedtls_platform_set_calloc_free(calloc, free)`
  恢复平台分配器 ⇒ `mbedtls_memory_buffer_alloc` 上下文已被 `free` 清零、MBA 不再是活动分配器；
  随后 `robustness/heap_stress_keygen` **首行无条件** `mbedtls_memory_buffer_alloc_verify()`
  ⇒ 必然 `FATAL: verification of first header failed`（`robustness_test.c:476`，0.027 s FAIL）。
  **这不是驱动回归**（run6 同断言同失败、属既有问题）。判据：该 FAIL 之前若**同镜像跑过
  `itest run st`** ⇒ 先按测试顺序兼容性看，别按被测实现排查。处置：heap 用例排到 `st` 之前，
  或在其 `setUp` 里先 `mbedtls_memory_buffer_alloc_init(<buf>, <len>)` 重建 MBA
  （**不得假设别人没动过全局分配器**）。生成侧 `qsh-test-gen` §1.6 第 27 条；
  证据 `integrated/build/run6b/RESULTS.md` §3.2。
- **cpu2 的 `mode_thread` 单线程兼管「pinctrl 模式切换」与「peer OTBN 吞吐」：前者会排在后者后面（G-ITEST-PEER-OTBN-WEDGES-MODE-THREAD）**：
  `integrated/sets/itest_all/cpu2/src/i2c_mode.c` 的 `mode_thread` 从同一个 `mode_q` 取消息 ——
  `ITEST_CTRL_MODE_SET`（I2C 模式 / pinctrl）与 `ITEST_CTRL_START`（`perf_peer_otbn_run()`，一轮几十秒）
  **共用该线程**，且 ACK 在动作**完成后**才发。⇒ 只要 `perf_peer_otbn_run()` 不返回，其后所有模式切换
  都不被服务：`i3c_i2c_pinmux` 报 `peer refused I2C mode`（`i2c_pinmux_test.c` 的 `mode_request(1)`）、
  I3C target 不再应答（`i3c_controller` 0/35）、再 `itest peer otbn` 得 `rc=-116`（ETIMEDOUT）。
  旧镜像实测形貌即「同一 boot 先跑 `perf_mbox` 再 `peer otbn` ⇒ rc=-116、mode_thread 卡在
  `perf_peer_otbn_run`；改按 `i3c_controller → pinmux → peer otbn` 顺序则全 PASS」。
  **判据**：i3c / pinmux 塌之前先查**本 boot 内跑过哪些 peer 组**、`itest peer otbn` 是否返回过 `rc=0`；
  未返回则其后 peer 相关组的结果**一律不可用**（**重烧两 bin** 后重跑，单纯复位不够 —— 见 §4.2），
  别归因驱动 / pinctrl。
  **本镜像未复现**（`echo_peer` 纯回环 + `perf_mbox` 用 HELLO 自证后）：同一 boot
  `safe → manual → i3c_controller(34/35) → pinmux(1/1) → peer otbn(rc=0 status=0)`，随后
  `destructive 42/0`、`iopmp 7/7` 全部正常 ⇒ 旧形貌按历史保留，**不当作现网缺陷**。
  归因侧 `qsh-test-compare` §5 第 14 条；证据 `integrated/runs/2026-10-27-set1-final/`（cpu1 md5 `262b1427…`）。
- **`perf_crypto` 的 sha256 每档 ~10 s 超时（`us=10000422`）+ 任何 `status_intr = 0` ⇒ 先疑 dmac2 争用（复测，G-ITEST-DMA-DMAC2-WEDGES-SHA）**：
  `itest run safe` 里 `dma` 排在 `perf_crypto` **之前**。历史形貌：`test_dma_dmac2_transfer` FAIL
  （`dma2_done is false`），随后 sha256 每档 `us=10000422` + `channel 7 must be inactive to reconfigure,
  currently 3`；而同一镜像**不先跑 dma** 时 perf_crypto **11/11**（sha256 470 µs/1 KB）⇒ 归因是两核同开
  `dmac2` 的争用/残留（`KNOWN_ISSUES` #135），**不是** perf_crypto 的算法或超时配置；standalone `dma_test`
  （1os，cpu2 不跑）7/7 也是同一证据链的对照。
  **判据**：sha256 各档**等长** 10 s 超时 + `status_intr = 0` 或 `channel N … currently 3` ⇒ 查该镜像两核 DT
  的 `dmac2` status 与 SHA ALT 路由（§1 镜像核对），别按驱动回归查。
  **修复后两轮复测**：`safe` 内 `dma` 仍排在 `perf_crypto` 前面而两者同时通过（`dma 7/7`、`perf_crypto 11/11`）
  ⇒ 次序效应已消失，不再是现网缺陷；复测数据见 `KNOWN_ISSUES` #135。
- **开机后第一次 run 里 target 侧的 FAIL 可能是开机自跑遗留 token，不是本轮结果（G-ITEST-FIRSTRUN-STALE-BOOT-TOKENS）**：
  target 核镜像是 ztest 的 `main()`（`CONFIG_ZTEST=y`、无 `CONFIG_ZTEST_SHELL`）⇒ 上电即 `ztest_run_all`
  自跑全部套件（无总线状态 ⇒ 断言体成片落空，`tgt_fail_reason` 只在 TEST_START 清、自跑无 TEST_START ⇒ 逐次累加），
  这些 `PRINT_DATA` 帧撞上启动期 RLOG 投递（实例：19 条 `E: mbox: fifo full, channel: 5` 挤在 0.08 s 内、
  对端 4 条 `channel: 5 callback() is NULL, skip`）⇒ 残帧在**第一次** `itest run <peer suite>` 的输出窗口里吐出。
  形貌：从 `ZT_BOOT TGT` 起的一段**自跑输出的前缀** —— 首套件常是 `PASS - <s>` + `TESTSUITE <s> succeeded`
  （自跑本来就过的项 ⇒ 逐项统计会**多出一条**），随后是 `Running TESTSUITE <s>` / `START - <s>` /
  被截断的 `Assertion failed at …` / `FAIL - <s> in 0.0xx seconds` / `TESTSUITE <s> failed.`，
  最后停在**只有 `Running TESTSUITE <s>` 无收尾行**的套件（即自跑输出被截断处）；
  第二次 run 即干净，首条命令推迟到 prompt+5 s 仍逐字复现（⇒ 不是"READY 早于就绪"，也不是采集丢行）。
  **判据四条，缺一不得豁免**：① 该核就绪 ack `ready IBI sent for test N` 的条数 = 该 id 实际跑过的轮数
  （本次 2 轮 ⇒ 每 id 2 次、合计 70；出现"多出来的那次"= target 重放，本节不适用）；
  ② 失败项所在核**本轮无 live zassert 体** —— 该核全部断言体时间戳早于首条命令（本次 36.237–37.592 vs 命令 37.825）；
  ③ **中继的 FAIL 到达时刻早于该 test_id 的就绪 ack** —— target 的逐项 ztest 套件只在 `TGT_EVT_TEST_END`
  （收到 `E`）才跑（dispatcher 里 `raise_ready_ibi()` 在前、`z_ztest_run_test_suite()` 在 `E` 之后），
  故**真 FAIL 必在就绪 ack 与 `E sent` 之后**；本次 id20 `back_to_back_8x8`：FAIL 37.950 < ack 38.024；
  id21 `big_256`：FAIL 37.992 < ack 38.087；同名 LIVE 副本 `Running TESTSUITE` 38.054 / 38.117 在 ack 之后，
  按 ③ 正确分到另一侧；
  ④ 控制器判 `PASS (n/n)` 且 `results … pass=n fail=0`
  （本次 `group 'i3c_controller' done: suites=1 pass=35 fail=0`、`PASS (35/35)`）。
  **③ 是分水岭**：真 FAIL 在 ack **之后**到达且该核同刻有 live 断言体；①②④ 单独成立只说明"无重放 + 无 live 断言 +
  控制器判过"，**不能替代 ③ 给 FAIL 定性**（放松的方向是漏判真失败）。
  判为遗留时不得写进失败归因、不得据此重跑。修法方向（未改代码）：target 核自定 `test_main()` 不调
  `ztest_run_all`，或 run 前清/排空 relay 环。分析侧判读见 `qsh-test-compare` §2；
  证据 `tmp/logs/firstrun_20261027/`（`serial/` 主轮、`diag_serial/` prompt+5 s 对照）。
- **XIP 自启动窗口 >64 s 会含多轮完整套件：先按 dump 块分块统计（G-XIP-STANDALONE-WDT-REBOOT）**：
  standalone 工程（`prj.conf` 无 `CONFIG_WDT_DISABLE_AT_BOOT=y`）从 XIP flash 自启动时，SEC_IWDG
  约 **63.8 s** 复位一次（实测 boot 时刻 …032485 / …096311 / …160157 / …223975），每个 boot 套件
  约 6 s 跑完 ⇒ 采集窗口 >64 s 会含**多轮完整套件**。判据：按 `*** Booting Zephyr OS` / 块尾
  `SUMMARY: n/m PASS` 分块统计（块判据见 `qsh-test-compare` §1 第 8 条）；复位发生在套件结束**之后**，
  **不影响该项结果**。RAM+GDB 流程看不到该复位（调试器连接会掩盖 IWDG）⇒ 别把"没复位"当对照。
- **合并 XIP 集 `i3c_controller` 单轮 34/35 不能判回归：失败项逐轮轮换，须多轮取并集（G-ITEST-MERGED-I3C-16B-INTERMITTENT）**：
  同镜像 4 次运行实测 34/35（`big_256`，`read 256 byte[17..]=0xff`）/ 34/35（`write_stop_read_32`，
  `write-stop-read byte[17..]=0xff`）/ 34/35（**冷启动且本轮从未跑过 I2C 切换**，仍 `write_stop_read_32`）
  / 35/35。失败项**逐轮轮换**、签名恒为 **16 字节边界后全 `0xff`**（target 侧同项 PASS、
  `read continuation served 16 bytes < 240`）⇒ ① 归因是既有的 16B FIFO 补填边际问题，**不是**本轮
  I2C 改动的副作用（冷启动无 I2C 切换仍复现）；② 判"i3c 未被影响"必须**多次运行取并集**（本轮 4 次
  覆盖后全项均至少 PASS 一次），单轮 34/35 不足以判回归。证据 `tmp/logs/r5_capture_20261027/`、
  `tmp/logs/r5_freshboot_20261027/`。
- **该 16 B 边界失败族有可达自变量：cpu2 `CONFIG_LOG_MODE_MINIMAL=y` ⇒ 两轮 35/35、0 条 `FAIL -`**：
  仅换 cpu2 的日志模式（irq prio 保持 7）后 `i3c_controller` **35/35 ×2**、`FAIL -` **0**；DEFERRED 基线
  **28/35 + 28/35**（每轮 fail=7）；失败族两轮共 8 个名字 —— `big_256` / `multi_msg_4` /
  `read_master_abort` / `write_100`（target 侧）/ `write_delay_read_16` / `write_indexed_read_16` /
  `write_read_17` / `write_read_32` —— MINIMAL 轮**全转绿**。cpu2 bin md5 `07d9e213…`（DEFERRED）
  →`4d3a8845…`（MINIMAL）、cpu1 逐字节不变（`6ac9d06e…` ⇒ 该核无自变量）⇒ 归因只能落 cpu2。
  **机制未定**：同步 printk 消除了 deferred 队列 + 派发线程的延迟，"更快"与"少走一条路径"未区分；
  **别据此改任何 PASS/FAIL 阈值**，它只是归因线索。
  证据 `integrated/runs/2026-10-28-i3c-logminimal/`；现象层 `KNOWN_ISSUES` #143。
- **MINIMAL 镜像上 target 的 `SUMMARY:` 行恒缺 ⇒ 不是 target 没跑（G-ITEST-I3C-LOGMINIMAL-NO-SUMMARY）**：
  实测 cpu1 组行 `PASS (35/35)` ×2、`FAIL -` 0 条、cpu2 70 条 `I: ready IBI sent for test N`，而 cpu2
  本地 `SUMMARY:` **0** 条（pre-MINIMAL 基线 2 轮 × 36 = 72 条）。**队列溢出假设已排除**：`tgt_event_queue`
  4→16 后仍 0 条，且 cpu1 侧两轮各 36 个 `Running TESTSUITE … succeeded`（35 target + 1 controller）
  ⇒ 35 个 `TEST_END` 全部送达处理。**判据**：MINIMAL 镜像判 i3c 结果只认 cpu1 组行 + 双核逐项 token，
  `SUMMARY` 缺失**不构成** FAIL；未闭合部分（`CMD_PRINT_SUMMARY` 是否真发出，返回值被 `(void)` 丢弃）
  见 `KNOWN_ISSUES` #143。
- **重烧后首次 `itest run <组>` 某套件 >3 min 零输出、`Ctrl-C`/`CR` 无回显 ⇒ 先判"轮次作废"，不判驱动回归（G-ITEST-I3C-WDRLEN-ONE-OFF-HANG）**：
  实测合并集重烧后首次 `itest run i3c_controller` 卡在 `write_delay_read_len`：c1 末行
  `CTRL_STEP: IBI ok @1033734` 后**无任何字节**，c2 侧该套件亦无 `TGT_DBG: wdrlen last_len=…` 收尾行；
  **同镜像整片重烧后重跑同一命令 8.2 s 通过**（c2 打出 `wdrlen last_len=64`）。
  **无回显 = 命令线程仍被在跑的 run 占住**（`Ctrl-C` 不能中断正在执行的 shell 命令），不是核被 halt；
  与 summary 打印时机无关。**判据（双向自测）**：静默远超正常耗时（该命令归档 13 次成功运行 **3.0~20.7 s**，
  阈值取 180 s ≈ 8.7× 上限）+ 末行停在某步 + c2 无对应收尾行；**"零输出"单独不足**
  （反例：`trng` 组正常就要 38 s）。处置 = 整片重烧 + 重跑，报告记"轮次作废"；判"真回归"须重烧后仍复现。
  证据 `integrated/runs/2026-10-27-summary-timing2/hang_write_delay_read_len.c{1,2}.log` vs `retry2/`
  （§6 速查表有该症状一行）。
  **升级：已不是"偶发"——同一块板 5 次独立整片重烧 + 重启全复现（G-ITEST-I3C-WDRLEN-NOT-ONE-OFF）**：
  `itest run i3c_controller` 5/5 卡在 `write_delay_read_len`（含 `run all` 内的几轮），而**旧产物对**
  （`artifacts/2026-10-28/{cpu1,cpu2}.bin`）**2.9 s 35/35 PASS**、更早 02:19 构建在同一 `run all` 里也 35/35
  ⇒ **cpu2 BIN 与通过轮逐字节相同，唯一变量是 cpu1**；`-p always` 全量重建成**逐字节相同 BIN**
  ⇒ 排除增量链接产物。两处改动（`itest_shell.c` / `itest_run.c`）对 I3C 路径无语义作用，
  可疑机制是**代码布局/取指时序位移**（同族 `G-ITEST-TARGET-XIP-VS-SRAM`）——**归因未定，别写成驱动回归**。
  ⇒ **"整片重烧后即过"这一旧处置不再成立**；判"该 hang 是否还在"必须以**同镜像多次重烧复现率**计，
  不能靠单次通过。**附带事实**：卡死后 `__noinit` 的 resume 状态跨重烧存活，下次启动打
  `auto-resume group 'all' from suite 10` 并**跳过卡死的那套**（`itest_resume_set_next(idx+1)` 在跑该套前写入）
  ⇒ 别把自动续跑的输出当成本轮命令的结果。
- **合并集（单出口）里一路串口承载两核 token：`FAIL -` 名单不能直接当"本核失败集"（
  G-ITEST-I3C-FAIL-ATTRIBUTION-DOUBLE-STREAM）**：cpu2 target 的逐项行经 RLOG 中继进 cpu1 的同一路串口
  （`PRINT_DATA`→`rlog_emitf`），而 cpu1 **只在 `rlog_relay_drain()` 时打印**，该函数只在 i3c 控制器侧
  （`i3c_controller_test.c:196` / `:1892-1901`、`i3c_i2c_switch_test` 同类）与 `rlog_wait_secondary_done()`
  里调 ⇒ 中继行**成批、滞后**落地，可插进**下一项**的 `CTRL_STEP` 之间。形貌：同名测试**每核各一行**
  `START/PASS/FAIL` —— 两核都挂 ⇒ 两条 `FAIL - X`；一核过一核挂 ⇒ 一行 ` PASS` + 一行 ` FAIL`。
  **判据**：① 失败名单按**断言行源码路径**分核（`…/cpu0_i3c_controller/…` vs `…/cpu1_i3c_target/…`），
  **不按行邻接**配对；② 权威计数取组行 `group '<g>' done: suites=N pass=P fail=F`（`fail` = 控制器失败数）；
  ③ 守恒量是**行数**不是名字去重：`grep -c "FAIL - "` − 组行 `fail=` = **target 也挂的项数**（相等 ⇒ target 全过）。
  实测 round1 行数 10 − 7 = 3、round2 8 − 6 = 2，与 target 断言数逐个相等；而按名字去重得 8 / 7 项，
  既多算（`write_100` 属 target）又掩盖（`big_256` / `write_read_17` 两核撞名被并成 1）。
  归因细则 / `parse_ztest` 折叠 / 双向自测见 `qsh-test-compare` §5 第 16 条。
- **`itest peer <group>` 的逐项 token 两核都不出现：判据只有 ACK + 汇总行（
  G-ITEST-PEER-GROUP-TOKENS-NOT-VISIBLE）**：cpu2 跑该组时逐项行照旧经 `PRINT_DATA`→`rlog_emitf`
  **送出**，但 ① cpu2 不本地回显（`RLOG_LOCAL_ECHO` 未定义）；② cpu1 的 `rx_cb` **只入环不打印**、打印只发生在
  `rlog_relay_drain()`，而它只在 i3c 控制器侧被调 ⇒ peer 组期间**无人排空**；环 `RLOG_RING=24` 行，一批 10 项
  就能写满 ⇒ 超出部分**直接丢弃**（`rlog_lost`）。实测同一 boot 内单发复现：cpu1 仅
  `[itest] peer '<g>': rc=0 status=0 -> PASS`，cpu2 仅 `[itest] run group '<g>'` / `INFO <name>: …` /
  `[itest] <g> PASS (n/n)` / `done: suites=1 pass=10 fail=0 -> PASS`，`START -`/` PASS -` 两核均 **0 行**
  （`CONFIG_ZTEST_VERBOSE_OUTPUT=y` 已开，不是被抑制）⇒ 判 peer 组只认 cpu1 的 `rc/status`
  （ACK 在整组跑完才发，`i2c_mode.c:136-147`）+ cpu2 组汇总；**不得**因缺逐项中继判 FAIL，也**不得**把
  `INFO <name>:` 当逐项回显。⚠️ 未排空的旧 token 留在 cpu1 环里、**下一次 i3c 组运行会被一并 drain** ⇒
  后续 i3c 流里可能冒出属于 peer 组的旧名字（机制推论，本证据未跑到该步），按「开机首轮遗留 token」同族处理。
  证据 `integrated/runs/2026-10-28-i3c-rlog-echo/{cpu1,cpu2}_console.log`、`probe_peer_dma_*.log`。
- **中继"START 少、结果全"的丢帧点在接收侧 24 行环，加深 mbox FIFO 无效（
  G-RLOG-DROP-RING24-NOT-MBOX-DEPTH）**：`common/rlog.c` 接收环 `RLOG_RING=24` 行、环满时
  `rx_cb` 丢**刚到的那一帧**并 `rx.lost++`；排空线程每 `k_msleep(20)` 轮询一次，115200 8N1 下单行
  ≈11.5 ms ⇒ **一次唤醒只打得出 4~5 行**。用例以 ~1~8 ms 连发（每项 3 帧）时环在两次 drain 之间填满
  ⇒ 突发期到达的行被丢、突发后的结果行全在。实测同源码（`rlog.c` md5 `11155fc6…`）、唯一变量
  overlay `mboxes` 深度：depth16（`MBOX: 2256 B`）**49 START/53 结果**、depth64（`3024 B`）
  **48 START/53 结果**，丢的 START 名字集合相同（另多丢 1 项属噪声）⇒ **该变量不在丢帧路径上**。
  **判据**：同组 `grep -c 'START - '` 少于 `grep -cE ' (PASS|FAIL|SKIP) - '` 且缺的都是突发期行 ⇒
  先查 `RLOG_RING` 与 drain 周期（按 `行字节×10/波特率` 算单次能打几行），别先加深 mbox；
  覆盖数按**结果行**算。修法方向（未改代码）：加大 `RLOG_RING` 或改 `k_sem_give` 唤醒 drain。
  与上一条同一条环（那条是**完全无人排空**，本条是**排空太慢**）；机制 `KNOWN_ISSUES` #147，
  判读侧 `qsh-test-compare` §5 第 18 条。证据 `integrated/runs/2026-10-28-rlog64/`、
  `.../2026-10-28-peer-relay-ver/`。
- **i3c 一侧失败后"整组 0/35"有三种形貌，判据不同，别混用（G-ITEST-I3C-CASCADE-THREE-FORMS）**：
  ① **命令通道 `-5` 半死**：后续每次 `itest run i3c_controller` 恒 `CMD_TEST_START failed: -5` /
  `CMD_TEST_END failed: -5`，`elapsed` 由 2.8 s 增至 4~11 s，PC 采样在 `arch_cpu_idle` 内
  （`arch_irq_unlock`，**不是**中断风暴）⇒ target 侧 cmd 处理线程在数据不匹配后不再应答（疑似 `-EIO`
  路径跳过状态复位），只能整片重烧。
  ② **就绪 IBI 长度不匹配**：**0 条** `-5`（`ctrl_send_cmd` 全返回 0，写传输成功），但每项
  `ready IBI timeout for test N`（各 3.4 s）；控制器**收到** IBI 而 `payload_len == 4`
  （`IBI received, 4 bytes` = `{BB,01,02,03}`），`ctrl_wait_ready_ibi()` 要求**恰好 2 字节** `{BB,id}`
  ⇒ 永不匹配。健康轮每轮只有 **1** 条 4 字节 IBI（它自己 `ibi` 用例的），坏轮 79 条。
  GDB 停机态：cpu2 `parse_state = TGT_PARSE_IDLE`、`rx_idx = 0` ⇒ **target parser 没卡住**；
  cpu1 I3C5 `IBIDR = 0x00820023`（健康态 `0x000010bb` = `{BB,0x10}` 就绪 IBI）、cpu2 `SDYNADDR`
  坏 `0x165` / 好 `0x265`。可疑点 = 上一轮遗留的 `raise_ibi()` 帧在下一轮被当作就绪 IBI 交付
  （同一 IBI 通道，控制器侧没有按长度/内容丢弃）。
  ③ **改完后再没复现**：不属于故障形貌，是**证据不足**（见 §1 G-FIX-NO-REPRO-NOT-PROOF）。
  **判读顺序**：先 `grep -c 'CMD_* failed: -5'` → 再看 `IBI received, N bytes` 的 N → 最后看
  target `parse_state`。**三种形貌别互相引用**（本条 ① 的措辞只描述一种，已按三形态更正）。
  机制与上板证据 `KNOWN_ISSUES` #153；证据 `integrated/runs/2026-10-29-i3c-parser-resync/`、
  `.../2026-10-29-i3c-rxfne-fix/`。
- **"关掉本核回显"解决的是本核回显，未触及 TX FIFO 欠载 —— 16 B 边界 flaky 仍在（G-ITEST-I3C-FLAKY-SURVIVES-ECHO-GATE）**：
  同一镜像 `itest run i3c_controller` 连跑两遍 = **34/35**（`write_stop_read_32`，
  `byte[17..] 0xff != 0x11…`）与 **33/35**（`big_256` 同形；`ibi_neg_paths` 报
  `CMD_RUN_TGT_NEG failed: -5`）。失败项由 **controller + target 两侧各打一条 ` FAIL -`**（target 侧
  assertion 经 rlog 被 `RLOG_TEXT_MAX` 截断），故"**FAIL 条数 = 用例数 ×2**"是正常形貌，
  勿误读成重跑（分核口径见上条 DOUBLE-STREAM）。⇒ 别把 33~34/35 当成回显门控的回归。
- **i3c target 多 burst 读被 `ERRWARN` 触发的 `FLUSHTB` 刷掉续填字节（G-I3C-ERRWARN-FLUSH，真缺陷；`KNOWN_ISSUES` #155）**：
  `i3c_linkedsemi.c` target ISR 的 `if (STOP || ERRWARN)` 对**两种来源都**执行 `SDATACTRL |= FLUSHTB`
  + `SINTCLR = TXSEND`；而多 burst 读时 FIFO 中途读空属正常（`TXSEND` 就是为此），硬件置 `ERRWARN`
  （URUN/TERM）时正在续填的字节被刷掉并掐断后续续填。**30 轮对照**（两计数器在 `TGT_PARSE_END_RESULT`
  打印后清零，故每行 = 该笔窗口）：`flush_errwarn` 与失败**完全重合** —— 7 次失败全部 `=1`
  （`wsr32` 5/30、`big_256` 2/30），其余 53 笔 `=0`；`flush_stop` **恒 6**（通过/失败无差别 ⇒ STOP 路径排除）。
  **边界**：计数器只分「STOP vs ERRWARN」来源、未区分 `SERRWARN` 具体位，target 侧 `SERRWARN raw` 打印
  **未出现** ⇒ 具体错误位与"确在读中而非读端 STOP"仍需补测点。证据 `integrated/runs/2026-10-29-i3c-errwarn-flush/`。
- **i3c target 续填的"计数"多半结构性无判别力：`read_proc_cnt` 恒 0（G-I3C-REFILL-COUNT）**：
  `read_proc_cnt` 被 `slave_stop_cb()` 在**每笔 STOP** 清零，而调试打印在 `TGT_PARSE_END_RESULT`
  （END 写的最后一字节）⇒ 读事务的 STOP 早已过，`proc` **恒 0**；`tx_idx` 也被 stop_cb 的
  `target_prefill_tx()` 改回预填量（32 字节读恒 16）⇒ 两字段结构上不可用，只有 `rd_cb_bytes` 存活。
  且 **32 字节读的 16 个续填字节恰好等于一次 `TXSEND` burst** ⇒ 通过轮与失败轮同为 `bytes=16`，
  该测量对 32 字节读**无法区分"续一次"与"续满"**；同族 `big_256` 需 15 次 burst，失败轮才显出
  `bytes=16` vs 通过轮 240（判据要选 len > 16×n）。另：失败率远高于"偶发"印象 —— 交付镜像 30 轮
  `i3c_controller` 中 `write_stop_read_32` 6 次、`big_256` 3 次 FAIL；带调试打印时 31 轮 12 次
  （打印本身扰动时序，比率以交付镜像为准）。证据 `integrated/runs/2026-10-29-i3c-wsr32-diag/`。
- **`itest run manual` 的本地 SKIP 与 `itest summary` 的 cpu2 库存（已修并上板验证）**：
  正确形貌 = `itest run manual` 在**本核**执行并打 `SKIP iopmp (run 'itest run iopmp' alone, then reset the board)`，
  不再出现 `'manual' is not on this core`、cpu2 串口 0 字节；`itest summary` 在同一 boot 内连打两次
  **逐字节相同**（各套件一次、无陈旧 `NOT RUN`）。**判据**：若见重复 INV 行、或真 FAIL 计数被截掉 ⇒
  是库存未 reset（旧缺陷形貌），不是本轮没跑。证据 `integrated/runs/2026-10-29-final3/`
  （`run_manual_cpu1.log`、`summary1/2_cpu1.txt`）。
- **串口静默但末行停在 `CTRL_STEP: IBI ok` = 错误路径留下"空 RX FIFO + 置位 RXFNE 电平中断"，IRQ 反复重派把核焊死（G-ITEST-DUMMY-READ-LEN-WELDS-CPU1；根因已定位 + 修复 + 上板验证）**：
  形貌：`itest run all` **3/3 独立整片重烧**都焊死 cpu1 在 `write_dummy_read_len`（前 22/34 项全 PASS，
  `write_dummy_read_16` PASS 且 `dummy_max_ok=128`），末行 `CTRL_STEP: IBI ok @…`、无断言、无 `E sent`、
  静默 >10 min。GDB：PC 在 `__soc_handle_all_irqs` 的 `csr_write(mcause, …)`，`mcause` 低字节
  `0x74`(=116=i3c5)，CLIC IP[116] 置位；I3C5 `EVR=0x1023`（RXFNEF+BUSY+TXFEF+CFEF）、`IER` 含
  `RXFNEIE`、`SDATACTRL=0x80000030`（**RXEMPTY=1 / RXCOUNT=0**）、`SR=0x01000013`（XDCNT=19），
  驱动 `msg_state=LS_I3C_MSG_ERR` ⇒ ISR 没有数据可读、电平源永不清除。
  **判据**：静默 + 末行停 `IBI ok` ⇒ **先读 PC/mcause + 该外设 EVR/IER/SDATACTRL**，别按串口/固件挂死排查。
  **修复/验证**：驱动 error-path **有界排空**（`LS_I3C_RX_DRAIN_MAX=64`）+ `ls_i3c_recover_rx_stuck()`
  （`MASTER_EN` 清 0 再置 1）；两核 `-p always`（cpu1 `b53a0622…` / cpu2 `1c22ac16…`）后
  fresh boot 单次 `itest run all` **73.2 s 无挂死**，`write_dummy_read_len` 两核 PASS，
  cpu1 129/129、cpu2 119/4（i2cf 4 条与基线同名）、BOTH 282/4。证据 `integrated/runs/2026-11-05-i3c-fix/`。
  **边界**：此前 3/3 必现⇒单次整套通过即判修复生效；要坐实 `recover` 分支确实执行过，需读状态计数/日志
  （仅"不复现"时按 §1 G-FIX-NO-REPRO-NOT-PROOF 写"本轮未复现"）。机制 `KNOWN_ISSUES` #166；
  方法 `debug-knowledge` mcu `level-irq-empty-fifo-storm.md`。
- **命令文本无回显 = 没进 shell，不是固件挂死（G-ITEST-CMD-NOT-ECHOED-NOOP；机制未定位）**：
  形貌：`itest run i3c` 结束后 cpu1 已回 `uart:~$`、静默 5 s，脚本发 `itest summary`；此后 **180 s 内 raw
  0 字节增长**（冻结在 67710 B）判 `summary MISSING`，而 raw 中唯一的 `itest summary` 文本是开机 banner 的
  `shell ready: 'itest list' / 'itest run' / 'itest run all' / 'itest summary'`（`:58`）—— **不是命令 echo**。
  3.5 min 后新会话重发同一命令：立即回显 + 完整 summary（**1551 B**，`summary2_cpu1.log` 首行即命令文本）。
  **判据**：raw 里没有命令文本 echo（排除 banner 行）⇒ 未进 shell；**不判挂死、不重烧**，干净提示符上重发即可，
  已跑的 `run all` / `i3c` 结果仍有效。**反例**：① 有 echo 无结果 ⇒ 已进 shell，按执行/固件排查；
  ② 有 `TIMEOUT suite` + `RESET REQUIRED` ⇒ 先按 #181 锁存处理。机制未定位（疑命令收尾窗口 / 串口 RX 时序）。
  证据 `integrated/runs/2026-11-13-driver-build91/`（`raw_cpu1.log`、`events.log`、`summary2_cpu1.log`）；
  机制 `KNOWN_ISSUES` #184。
- **remote-only 组没有 `===== '<组>' done ->`，本核只有 `===== cpu2 <组>: PASS =====`（
  G-ITEST-REMOTE-ONLY-DONE-TOKEN）**：`itest run i2cf` 后 cpu1 日志只有
  `[itest] ===== cpu2 i2cf: PASS =====`（无 `done ->`），`done ->` 只在对端 cpu2 日志出现。
  采集脚本若按 `done ->` 等完成，会**静默等满超时**（`session.py` 对 i2cf 的超时设为 240 s，
  `session.out` 在发出该命令后没有 RETURN 行），期间该组其实已 PASS。
  **判据**：先确认该组是本地执行还是 remote-only —— 本地的（flash / i2c / i3c / iopmp）会打
  `done ->`，remote-only 的只打 `===== cpu2 <组>: <PASS|FAIL> =====`。完成条件对后者改匹配该横幅
  （或同时接受两种 token）。机制 `KNOWN_ISSUES` #188；证据 `tmp/itest_build/driver/session_build104/`。
- **`itest run <套件名>` 被拒 `NOT AVAILABLE`，一帧都不发（G-ITEST-SUITE-NAME-NOT-SELECTOR）**：
  `itest run` 的名字只接受**父组 `selection_id`**（`itest list` 列的那几行）。传组内套件名 / 包名 /
  逻辑 case 名一律回 `[itest] <名>: NOT AVAILABLE (not a parent selection_id in this image)`
  （被 selection 关掉的回 `NOT ENABLED …`），随即回提示符，**没有任何 `Running TESTSUITE` / `START -` 行**。
  实测 `ecc` / `rsa` / `mbedtls_thread_safety` 三个名字都是 `mbedtls` 组内的套件，三条全被拒。
  **判据**：命令被拒 = 该名字不在 `itest list` 的父组行里且零套件启动行；这**不是**用例失败、
  也不计入未覆盖。**处置**：跑父组（`itest run mbedtls`），从两核逐项 `START/PASS` 或
  `[itest] <suite> PASS (n/n)` 取该套件结果；任务书按套件名给命令时先核 `itest list`。
  机制 `itest_shell.c:50-88`（源码注释明确不向对核转发、组内无次级入口）；`KNOWN_ISSUES` #189。
- **两侧套件逐项全 PASS，`itest summary` 仍成片 `INCOMPLETE reason=missing result`（
  G-ITEST-PEER-RESULT-NOT-AGGREGATED；根因未定位）**：`itest run mbedtls` 的 cpu1 六套件 19/19、3/3、7/7、
  1/1、12/12、4/4 全 PASS，cpu2 八套件七个 succeeded + `rsa 4/5`，cpu2 打 `resync sent 53 case(s) pass=52 fail=1`，
  而 summary 是 `mbedtls FAIL 52/99 cpu1=pass cpu2=fail`、其后再 46 项 `INCOMPLETE reason=missing result`；
  `otbn_deleg` 两侧各 `PASS (25/25)` + `resync sent 25 pass=25`，summary 仍 `INCOMPLETE 25/50 cpu1=pass cpu2=pass`。
  **判据**：正例 = 两侧都有逐项 PASS 行、无 FAIL，组行写 `cpu1=pass cpu2=pass`，却大面积 missing；
  **反例**：任一侧没有逐项证据 / summary 给 FAIL 或具体 reason / `cpu2=missing`（对端无会话）⇒ 真缺项真失败。
  **判读纪律**：组判定（含比率）**不能当逐项证据**，报告须并列"逐项行"与"summary"两栏并标注缺口归属；
  别因 summary INCOMPLETE 把 PASS 项写成失败，也别因逐项全 PASS 把组判 PASS。
  证据 `tmp/itest_build/crypto/session_merged_20261113/`；`KNOWN_ISSUES` #190。
- **TRNG 用例静默永久阻塞在驱动 `k_pipe_get(K_FOREVER)`，不是 fatal（
  G-ITEST-TRNG1-PIPE-HANG-SILENT）**：`perf_trng::trng1_throughput` 无断言无异常转储，直停到
  240 s `TIMEOUT suite 'perf_trng'` + `RESET REQUIRED`。GDB：`pc=arch_cpu_idle+12`、
  `mcause=0x8000000b`（bit31=M 外部中断，不是异常）、`mtval=0`、current=idle；线程
  `trng1_throughput` `state=0x2`(K_PENDING)、`pended_on=trng_ls_data0+24`（`data->pool` 等待队列），
  栈 `pipe_get_internal+650 → z_sched_wait → z_swap` ⇒ 卡在 `entropy_ls_trng.c:149` 的
  `k_pipe_get(..., K_FOREVER)`，ISR 不再补数据。**判据**：无 FATAL + 线程 K_PENDING + `pended_on` 指向该驱动
  data ⇒ 驱动 pipe；有 FATAL / `mcause` 无 bit31 / state 非 pending ⇒ 按真异常排查。
  **处置**：先 GDB 取线程态再定性，**别把 deadline 调大当解法**（只会更久锁存，见 #181）。
  证据同目录 `run3_perf_cpu1.log` / `gdb_hang_capture2..5.txt`；`KNOWN_ISSUES` #191。
- **采集端 reader 线程读异常 `break` 静默退出 ⇒ 长窗口只采到回显与组横幅，形似"板子无输出"（G-ITEST-CAPTURE-READER-DIES-MIDRUN）**：
  mbedtls 高输出组跑满 600 s 采集窗，切片仅 **54 B**（命令回显 + 组横幅），raw 长度数分钟不增长；
  主线程照常等满超时并把该切片当"本轮全部输出"落盘。**判据（双向）**：正例 = 切片只有回显 +
  组横幅、raw 冻结，而**另开一个只读串口探针**立即读到 `START - <suite>`（板子一直在输出）⇒ reader
  已死、**不是固件挂死**；反例 = 新探针同样 0 字节（再按 `qsh-debug` 查连接/固件），或切片已有
  PASS/FAIL/收尾行只是尾部缺行（先按 #97 查 gdb stdout 管道）。**与 #97 的分界**：那条是 gdb 管道
  写满、RAM 结果仍对、只丢尾部；本条是串口 reader 中途死亡、**切片从断点起整段缺失**。
  **正解** = 读异常 `close + reopen` 重连并打印错误后继续，**禁止静默 `break`**；报告只能写
  "该段证据丢失"，不得写成"板子无输出/固件挂死"。模板要求 `qsh-test-gen` §1.5；`KNOWN_ISSUES` #193。
- **复位后 peer 控制通道（mbox ch9）死锁：`peer inventory unavailable (-28)` + 连续 `mbox: fifo full, channel: 9`，而 cpu2 shell 仍活（G-ITEST-MBOX-CTRL-DEAD-AFTER-RESET）**：
  控制 FIFO 深度 1、位于**跨复位保留**的 MBOX SRAM；init 见 `mbox_initiator_is_peer_working()` 为真即
  **跳过** fifo init、follower init 为空 ⇒ 残留满槽。形貌 = peer READY 走 SHM 已就绪、boot 内很快
  `-28` + `fifo full ch9`、所有 peer/cpu2 组 `peer session NOT opened (hello=-116)`，但 cpu2 串口 shell
  仍可交互（`kernel thread list` 可见 `peer_ctrl`）。**判据 = 三件齐**（boot 内 `-28` + `fifo full ch9`
  + cpu2 shell 活）⇒ 控制通道已死，**不是对端固件/用例失败**。**处置 = 整板断电重启**（重烧只擦 flash、
  不清 SRAM fifo，故重烧无效）。机制见 `KNOWN_ISSUES` #149 同族。
- **串口 0 字节 / 无 `ZT_BOOT` 的启动静默：先读 PMP/PC，再查固件（G-SHMEM-STACK-PMP-COLLISION）**：
  镜像变大后 `z_interrupt_stacks` 可能被链到 DT `share_memory` 基址；PMP 对栈基址配了 locked 保护区，
  启动早期写 SHMEM（如 ADC trim）落进保护区 ⇒ store access fault、控制台未起。**判据** =
  `readelf -sW` 取 `z_interrupt_stacks` 与本次 `<build>/zephyr.dts` 的 `share_memory` 基址比较，相等即命中；
  属**布局缺陷**、不是用例失败。处置（构建/链接侧把 `share_memory` 区从 noinit/栈分配排除）见
  `KNOWN_ISSUES` #213。
- 各族 × 各状态的完整判定（冻结总表）见 `SPEC_REFERENCE` §6.2.4——本节是执行视角速查，判定语义以总表为准
