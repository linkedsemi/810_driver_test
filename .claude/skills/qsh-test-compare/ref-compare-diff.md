<!-- ref: 参考文件，非 skill 本体；由同目录 SKILL.md 按需引用。
     拆分自原 SKILL.md 同名章节，内容逐字保留。-->

# qsh-test-compare §5 回归差异对比（完整方法）

## 5. 回归差异对比

对比两次回归（如探针清理前后、修复前后、`reports/` 下不同日期归档）：
1. 对齐同名测试项，生成差异表：`PASS→FAIL`（回归）/ `FAIL→PASS`（修复生效）/ 双 FAIL
2. **改前改后对比时先确认环境一致**：DebugServer 无连接残留、同 case、**同 `--timeout`**
   （连接残留会让"修复"看起来像没生效，见 qsh-debug §2.3）
3. **timeout 不一致 = 不可对比**（KNOWN_ISSUES #63）：`--timeout` 决定一轮能跑多少项 ——
   短 timeout 把尾部项目按超时截断成 `NOT_RUN`，拉长后**潜伏缺陷浮出水面**产生"新 FAIL"。
   差异表须把"本次/上次 timeout"并列，区分两类：**同 timeout 下 PASS→FAIL = 真回归**；
   **上次 NOT_RUN → 本次 FAIL = 超时掩盖，不算回归**（mbedtls 短 timeout 曾截断 11~17 项，
   `sm4_bad_params` 即拉长后才首次执行到）。
   **同族**：**框架级改动**（日志文法统一 / 单出口 / `LOG_INF` 路径）改的虽是"输出通道"，
   却会改变**跨核 dispatcher 时延分布** ⇒ 时序敏感用例（用固定 `k_sleep` 抢窗口，如
   `broadcast_nack_recovery` 的 `k_sleep(6ms)`）的 **PASS→FAIL 不得直接记成驱动回归**；框架改动后该类
   用例必须重测，驱动改动后同理。判据补强（本轮）：失败**只在首帧**、后续步骤（r2/r3、EVR BUSY）全好
   ⇒ "窗口错过"成立、**恢复路径完好**（KNOWN_ISSUES #98 / #51）。
   **钉到提交级（G-TRI-4）**：`broadcast_nack_recovery` 的 PASS→FAIL 可**精确**对上
   改动窗口 —— 固定 `k_sleep(K_MSEC(6))` 是 09-15 旧代码（`9c808e9`），而 `43b232e`（
   11:12:53）引入单出口时**在该用例计时区间内**插入了 `rlog_relay_drain()`（`ctrl_test_begin`）、
   `k_sleep(K_MSEC(2))`（`ctrl_test_end`）、`rlog_wait_secondary_done(2000)`（`test_main`）三处，
   **与 6~8ms 的抢窗同量级** ⇒ 归因 = **用例自身时序竞态 + 框架改造扰动**（三份会话恒定 `FAIL 10/11`、
   reason 恒 `rstact_whole_should_nack`）。⇒ 处置在**用例侧**（复跑取众数 / 把 6ms 调大 / 改为等
   target 状态信号），**不要动驱动**（KNOWN_ISSUES #98 增补 2）。
   **⚠️ 更正：上面的"用例时序竞态/抢窗"归因已被极端对照证伪** —— `NACK_WINDOW_MS`
   10 → **500**、controller 等待 10 → **250ms**（比 dispatcher 抖动量级大 40 倍、深插窗口内部）
   下结果仍**逐字相同** FAIL ⇒ "**窗口位置/抢窗**"这一**机制**不成立；且整个 broadcast 段
   **无任何驱动错误日志** ⇒ `ls_i3c_do_ccc` 按设计返 0。
   ⚠️ **但"无日志"只证明"同步检查看不到"** —— ~~实测 ANACK 会**晚 ~15ms** 到位，而两处复查
   （`EVR.FCF|ERRF` / `SER.ANACK`）都是同步的 ⇒ 结构性错过~~。**⚠️ 该"实测"已于同日二次更正撤回**：
   `CONFIG_LOG_MODE_DEFERRED=y` ⇒ **行的位置不可信**（原始日志里那条 `<err>` 被劈开插进后一行
   中间 = deferred 线程与 `printk` 抢串口），且该笔 `ret=0` 与通用路径 `return -EIO` 矛盾 ⇒
   日志**来源未定**。⇒ **"硬件锁存能力"与"驱动检查窗口过窄"两侧均无据，回到"未定"**。
   **★ 可复用纪律（同日收紧）：deferred 下"行的位置不可信、自带时间戳 = 生成时刻"** ——
   `LOG_ERR` 宏在**调用线程内**就打包并提交时间戳（`log_msg.h:375 → log_msg.c:51 → log_core.c:690`），
   deferred 只延迟格式化/输出 ⇒ **判硬件时序读该行的时间戳、别看它排第几**（上一版写成"生成时刻
   不可定"，过头了）。
   （KNOWN_ISSUES #98 增补 3 + 二次更正 / `debug-knowledge/common/deferred-log-timestamp-not-generation-time.md`）。
   **仍成立的只有"PASS→FAIL 与该提交相关"这一观测** —— **"处置在用例侧、不要动驱动"随之失效**
   （被证伪的正是唯一指向用例侧的证据）。剩两条独立线索（示波器看 `PJ08/PJ09` 的 ACK 位 /
   用**延迟复查**核本 SoC 广播无人应答是否置 ERRF）见 KNOWN_ISSUES #98 增补 3。**"框架级改动后时序敏感用例
   必须重测"这条通则不变**（它不依赖本例机制）。
   同轮另有一条**与归因无关的用例缺陷**：该 case 的 TGT 列恒 `MISSING` 是 `RSTDAA` 清掉 target
   动态地址后结账命令不可达所致（**既存缺陷**，非采集问题）—— 见 KNOWN_ISSUES #118。
4. 差异项先看 reason 再下结论；单次 FAIL 先重跑排除瞬态
   （GDB 证据与串口日志矛盾时先重跑，排除 debug server 瞬态）
5. 跨会话对比直接读 `reports/<date>-<idx>/<project>_<case>/<driver>_test_report.json`
   （含 INFO 实际值，可对比数值漂移，如吞吐/占比随探针/时钟配置变化）；
   会话目录行粒度=case，`summary.md` 快速对全量差异（`SPEC_REFERENCE.md` §6.4.4）
6. **归因前先确认所引报告项真的跑过**（KNOWN_ISSUES #96）：历史报告里
   "看起来有结果"的项，可能来自**从未注册执行的套件**（有 `ZTEST` 无同名 `ZTEST_SUITE`
   ⇒ 用例被编译但永不运行，报告里却因 `TEST_NAMES` 列着而"像有结果"）。
   ⇒ 用报告项做推断前，先核对它在**该轮报告**真的产生过结果；`nm` 见
   `_ztest_unit_test_list` 符号只证明"链进去了"，**不证明"会跑"**。判据见
   qsh-test-validate §1.10s。
7. **归因必须钉到报告对应的源码版本**：拿历史报告归因前，先比对该工程
   **源码/ELF 的 mtime 与报告生成时间**——报告对应的是**当时**的源码，不是现在的。
   源码其后被改（或 ELF 被重建）而未复测时，要么复测，要么在结论里显式标注
   "归因基于旧版本、当前版本未复测"。与 `--skip-build` 的产物新鲜度同族
   （哨兵符号判据见 KNOWN_ISSUES #88）；本条多发于**跨会话/跨批次**，与并发写域的
   "源文件漂移"同族但窗口更长。
   **深化（G-FAMFILL-1）**：哨兵门**只验"符号存在"、不验"源码新鲜度"** —— ELF 含
   `test_results_valid` 但 build 目录 mtime 早于源码时，`--skip-build` **照旧放行**、烧陈旧镜像
   ⇒ **假 FAIL**（`-fipa-icf` 把函数折叠到有断言的共享体）或**假 PASS**（折叠到无断言的共享体，
   更危险）。实测两边 `.config` md5 逐字节相同 ⇒ **与构建路径/优化级别无关，唯一变量是 ELF 陈旧**。
   判据 = 比对 build 目录 mtime 与相关源 mtime（KNOWN_ISSUES #88 姊妹形态）。
8. **对比 baseline 前先核 baseline 的「列语义」与「配置来源」（★ G-REDRUN-1 同批）**：
   拿报告某一列当某模式的基线前，先确认**该列真的含该模式的数据** —— 实测 `make_comparison.py` 产出里
   `otbn_ram` 列的 AES 数值 ≈ **软件** AES（脚本**特意把 AES 从 otbn 列过滤掉** = "非本模式原生"）
   ⇒ **不可拿 `otbn` 列当硬件 AES 基线**。同理：工作树 `prj.conf` 可能与**产出该 baseline 的那份不是同一份**
   （实测 SHA 由硬件 ALT 改到 OTBN ALT）。⇒ **列语义与配置来源都要先核，别按列名 / 文件名想当然**。
9. **重尾耗时基准（prime search / keygen）对比口径（★ G-KGBENCH-1）**：这类耗时**单次成本随机、
   调用次数也随机**（几何搜索）⇒ **同一二进制两轮跑也能差 ~19%**（实测 A vs A'，中位差 −19% / 均值差 −18%），
   均值/中位比对噪声极敏感，会被误读成"优化生效 / 跑频漂移"。口径三条：① 给 **q10/median/q90 分位对分位
   比值**，别只给均值比（低分位被固定开销稀释 ⇒ 趋近 1；高分位趋近**调用数比**）；② 用 **"us / 调用数"
   作低方差不变量**区分"调用数变了"还是"单次成本变了"（本例两轮 `us/CHECK_PRIME` 几乎相同
   12673 vs 12795 µs/call ⇒ 差异**全部来自调用数抽样**）；③ **同二进制复跑一次**作散差基线，
   差异 **>10% 时以复跑为基线**判是否真变。**与单次成本无关的量（总墙钟/总调用数）只作辅助描述、不作判据。**
   招式见 `debug-knowledge` common 域 `heavy-tail-latency-benchmark.md`。
10. **ztest 自报耗时对长用例不可信（★ G-ZTEST-DUR-1）**：`PASS - <name> in X.XXX seconds` 由
   zephyr ztest 用 **32 位** `k_cycle_get_32()` 计时长（`tc_util.h::get_test_duration_ms`）⇒ 单用例耗时
   **> 回绕周期（= `2^32 / CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC`，本板 600 MHz → 7.158 s）** 时
   **自报 = 实际 mod 7.158 s**、偏小不可信（实测 `rsa_4096_ok` 真实 26.7 s / 自报 5.285 s；短用例不受影响）。
   ⇒ 耗时判据与跨轮耗时对比一律以**用例内精确计时 / k_uptime / 串口墙钟**为准，别信 ztest 自报；
   毫秒级以下比较用 `k_cycle_get_64()`（`k_uptime` 只有 0.1 ms 台阶，见 `qsh-test-run` §5）。
   **跨仪器互校**：日志同时有 `PERF ... us=`（`k_cycle_get_64` 全区间）时，`PERF_us − n×7.158 s
   ≈ ztest 自报` 即本条回绕（实测 `trng0_apb` 8.755 s→1.603 s、8.168 s→1.016 s，残差 ztest 偏大 5~6 ms）
   ⇒ **以 PERF 值为准**，不得用 ztest 的 seconds 反推该用例吞吐。
   招式见 `debug-knowledge` zephyr 域 `ztest-duration-cycle-wrap.md`。
11. **用"未改动代码"当环境对照前，先核该代码最近提交是否晚于 baseline 取数日（G-THR-SM4CTR-CONTROL-STALE）**：
   A/B 基准里常拿某条路径当"**代码从未改动**"的环境对照（用来证明时钟/环境未漂移）—— 但"未改动"是**任务书断言、须自证**。
   判据：`git log --format=%ci <该文件>` 的**最近提交日**必须**早于**该 baseline 取数日；晚于则这一行**不是对照、含代码变化**，
   必须剔除或换一条真正未改动的路径。实测：任务书把 SM4 **ECB 与 CTR** 并列为"未改动"对照，但 `sm4_alt.c` 的 **SM4-CTR 路径
   于 **（晚于 8-28 baseline）被改（`mbedtls_sm4_ctr_crypto` 对 NULL 返 `HAL_INVALID_PARAM`）⇒ ECB 41.91 与 baseline
   **逐位相同**（真对照，证时钟未漂移）而 CTR 10.54→12.66（+20%）**稳定复现** —— 后者是**其自身代码变化、不是环境漂移**。
   与 §5 第 3 条 / G-REDRUN-1（「任务书前提须标为假设」）同族：**对照行的"未改动"要按提交时间自证，不能直接采信**。
12. **基线可比性先核三样：执行介质、生效配置、判据严格度（G-ITEST-TARGET-XIP-VS-SRAM / G-ITEST-MERGED-KCONFIG-NOT-SOURCED）**：
   拿"standalone 通过、合并集不过"这类跨形态对比下结论前，先确认两侧**是同一种比赛**——
    ① **执行介质**：board 全名 + `readelf -h <elf> | grep Entry`。实测合并集 cpu1 =
    `lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1` / 入口 `0x08010100`（SPI flash XIP），standalone target =
    `lsqsh_evb@2os/lsqsh/cpu1` / 入口 `0x100C0000`（SRAM + gdb 加载）。XIP 的取指/cache-miss
    延迟会直接改变时序敏感项（实例：目标侧 I3C TX FIFO 每 16 B 需 ISR 补填，"第 17 字节 `0xff`
    / read actual 17"正对得上）⇒ **耗时/时序项跨介质不可归因于驱动或参数**，跨介质必须重取基线。
    ② **生效配置**：两侧 `<build>/zephyr/.config` 里，被测源码 `#if` 用到的项目自定义符号是否都在。
    符号"整棵缺席"（合并 set 未接项目 Kconfig）会让判据/门限被**静默编译掉**，形貌与"默认关"相同
    （实测合并集 WDR 门限与 NACK 边界判定全被编译掉，见 qsh-test-gen §1.5 / qsh-test-validate §2）。
    ③ **判据严格度**：由上两条推出 —— 严格度不同时，**通过项数（27/35 vs 35/35）不是同一把尺子**，
    既不写成"合并集更严"也不写成"standalone 更宽"。报告里把 medium / 生效符号清单 / 判据版本并列。
    **同源单变量对照已把①从"相关"升为"根因"（G-ITEST-XIP-STANDALONE-CONFIRM）**：
    同一份 `i3c_dualcore_test` 用例、cpu2 不变，**仅**把 cpu1 target 板由 SRAM
    （`lsqsh_evb@2os`，入口 `0x100c0000`）换成 XIP（`lsqsh_evb@2os_cpu1_xip`，入口 `0x08010100`）
    ⇒ CTRL **26/26/25 of 35**（3 次自启动），SRAM 基线 35/35、合并集 27/35；失败族
    `big_256` / `write_read_17` / `write_stop_read_17/32` / `write_delay_read_*` / `multi_msg_4` /
    `read_master_abort`，签名恒为 16 B 边界后 `0xff`；两版 RAM map 相同、无 PSRAM 数据面 ⇒ **取指介质
    本身即根因**。证据 `integrated/build/xip_probe_capture_out/{${QSH_CPU1_PORT},${QSH_AUX_PORT}}.log`、
    `xip_probe_{cpu1,cpu2}_build.log`、`xip_probe_flash.log`。
13. **合并集 `i3c_controller` 的单轮 34/35 不能判回归：失败项逐轮轮换，须多轮取并集（
    G-ITEST-MERGED-I3C-16B-INTERMITTENT）**：同镜像 4 次运行 = 34/35（`big_256`，
    `read 256 byte[17..]=0xff`）/ 34/35（`write_stop_read_32`，`write-stop-read byte[17..]=0xff`）/
    34/35（**冷启动、本轮从未跑过 I2C 切换**，仍 `write_stop_read_32`）/ 35/35。失败项**逐轮轮换**、
    签名恒为 **16 字节边界后全 `0xff`**（target 侧同项 PASS，`read continuation served 16 bytes < 240`）。
    ⇒ ① 归因是既有的 16B FIFO 补填边际问题，**不是**本轮 I2C 改动的副作用（冷启动无 I2C 切换仍复现）；
    ② 判"i3c 未被影响"必须**多次运行取并集**（本轮 4 次覆盖后全项均至少 PASS 一次），
    单轮 34/35 不足以判回归。与第 12 条①的介质因素同源（XIP 取指延迟放大 16B 补填窗口）。
    证据 `tmp/logs/r5_capture_20261027/`、`tmp/logs/r5_freshboot_20261027/`。
14. **peer 相关组（`i3c_controller` / `i3c_i2c_pinmux` / `itest peer otbn`）的失败先对"本 boot 的 peer 执行史"（
    G-ITEST-PEER-OTBN-WEDGES-MODE-THREAD / G-ITEST-ERASE-ONLY-RESET-BREAKS-PEER）**：cpu2 的
    `mode_thread`（`integrated/sets/itest_all/cpu2/src/i2c_mode.c`）**单线程**兼管 pinctrl 模式切换与
    peer OTBN 吞吐，一次没返回的 `perf_peer_otbn_run()` 会让其后的 pinmux 报 `peer refused I2C mode`、
    i3c target 不再应答；**恢复性复位**（`--erase-only --reset-and-run` / GDB `reset`+`continue`，不重烧）
    同样能让 cpu2 起得来却不消费 mbox（0/35 + `fifo full, channel: 9` + `rc=-28`）。⇒ 判"驱动回归"前按顺序
    列出本 boot 做过的：`itest peer otbn` 是否返回过 `rc=0`、是否做过擦除式复位、`iopmp` 是否跑过；
    任一命中即先**重烧两 bin** 重取基线，**不得据该轮判驱动**。执行侧 `qsh-test-run` §5 / §4.2。
15. **`E: mbox: fifo full, channel: N` 本身不判失败，判据是消费侧行数闭环（
    G-MBOX-FIFO-FULL-BACKPRESSURE）**：该行由发送侧**自己的 TX FIFO** 放不下本帧时打出
    （返 `-ENOSPC`，调用方按 200 次重试兜底）⇒ **"出现这行" ≠ 丢帧，"这行无害"也不构成放行**。
    判法：数消费侧是否到齐（suite 行 / SUMMARY / PERF 条数 / `PROJECT EXECUTION SUCCESSFUL`），
    到齐 = 背压、不记失败；没到齐 = 按第 14 条查本 boot 执行史。与 `msg size error … mtu: N`
    （#132，确定性错位）区分。机制 / 实测数据 KNOWN_ISSUES #139。
16. **合并集的失败名单不能按名字汇总，只能按断言路径分核（G-ITEST-I3C-FAIL-ATTRIBUTION-DOUBLE-STREAM）**：
    单出口把 cpu2 target 的逐项 token 中继进 cpu1 同一路串口（机制/形貌见 `qsh-test-run` §5 该条），
    且中继段**滞后落位** ⇒ 同一名字每核各一行、可隔好几行。三条实测后果
    （证据 `integrated/runs/2026-10-28-i3c-rlog-echo/cpu1_console.log`）：
    ① **按名字去重会同时多算与掩盖**：round1 `grep "FAIL - "` 去重 **8** 项、控制器实为 **7**
    （`done: suites=1 pass=28 fail=7`）—— 多出的是 target 的 `write_100`；而 `big_256` / `write_read_17`
    两核都挂却被并成 1 项。**行数才是守恒量**：`grep -c "FAIL - "` − `fail=` = **target 也挂的项数**
    （round1 10−7=3、round2 8−6=2，与 target 断言数逐个相等）。
    ② **按名字折叠会漏核**：`parse_ztest` 对同名项后写覆盖先写（`common/ztest_report.py:295-296`）⇒ 整个文件一片流
    跑出 **7 个 FAIL**（= round2 控制器 6 ∪ target 的 `write_100`），既不是 28/35 那轮也不是 29/35 那轮；
    `write_read_17` 更落成「结果 PASS + reason 是控制器断言」（round1 两核都挂、round2 双 PASS ⇒ 结果被覆写、
    reason 不自动清空，§2 已有「结果 PASS + 失败原因非空」= 同名折叠信号）。
    ③ **`FAIL -` 不能与断言按行邻接配对**：target 的 ` FAIL - write_100`(L1153) 与其断言(L1143) 隔 10 行、
    中间夹着**下一项** `write_8` 的步骤行 —— 按"最近上一行断言"或"最近上一个 `START`"都会错配。
    **正解**：按断言行的源码路径判核（`…/cpu0_i3c_controller/src/i3c_controller_test.c:201: ctrl_test_end`
    = 控制器、`…/cpu1_i3c_target/src/i3c_target_test…` = target），测试名取该行所在块（最近的
    `Running TESTSUITE X` / `START - X`），每核去重后与组行 `fail=F` 对齐；target 断言行被
    `RLOG_TEXT_MAX=118` 截成 `…`（reason/行号丢失）⇒ 判据只能用路径前缀。
    **双向自测**：按路径分核 ⇒ round1 控制器 7（= `fail`）+ target 3、round2 控制器 6（= `fail`）+ target 2；
    同文件后半段全 PASS 段（`i3c_i2c_pinmux` 1/1、`trng` 24/24）**0 条误报**。
    ⚠️ 同轮把 28~29/35 归给「cpu2 本地 echo 拖慢 target」的 A/B 是**空操作**（`RLOG_LOCAL_ECHO` 属
    `target_compile_definitions(app)`、cpu2 `compile_commands.json` **0 命中**，§1 G-AB-VARIABLE-SCOPE-NOOP）
    ⇒ 未回到 35/35 **既不支持也不否证**该假设；残余失败项与第 13 条同族（`byte[16]/[17] 0xff`、
    `read actual 17 != 32`、indexed 读回错位），归因仍指 16 B 边界补填边际（本证据**未做单项隔离**）。
17. **peer 组（`itest peer <group>`）没有逐项 token 是设计，不得据此判失败（
    G-ITEST-PEER-GROUP-TOKENS-NOT-VISIBLE）**：该组在 cpu2 上跑、逐项行送出后**无人排空**
    ⇒ 两核 `START -`/` PASS -` 均为 0 行（机制见 `qsh-test-run` §5 该条）。合法证据只有
    cpu1 `[itest] peer '<g>': rc=0 status=0 -> PASS` + cpu2 `[itest] <g> PASS (n/n)` /
    `done: suites=N pass=P fail=F`；`INFO <name>: …` 是 app printk 的明细、不是逐项回显。
    报告里按「组级证据（无逐项）」标注，**不得**写成逐项 PASS，也**不得**套用 §2「零 token ⇒ FAIL」。
18. **中继丢行会让 `START -` 条数少于结果条数：覆盖 / 项数按「结果行」算（
    G-RLOG-DROP-RING24-NOT-MBOX-DEPTH）**：接收侧 `RLOG_RING=24` 环满时 `rx_cb` 丢**新到**的帧，
    而 drain 每 20 ms 才排 4~5 行 ⇒ 用例突发的**前置行**（`START -` / 分隔线）消失、结果行保留。
    实测同源码同组：`49 START / 53 结果` 与 `48 START / 53 结果`（唯一变量是 overlay `mboxes` 深度，
    加深 FIFO 不改善）。⇒ 数"跑了多少项"用 `grep -cE ' (PASS|FAIL|SKIP) - '`，**不要**用 `START -` 计数，
    也不要把 START 缺读成"漏跑用例/覆盖不全"；与第 16、17 条同属一条中继链路（不同形貌：
    16 = 两路交织、17 = 完全无人排空、本条 = 排空太慢）。机制 `qsh-test-run` §5 / `KNOWN_ISSUES` #147。
19. **跨 boot 浮动 + 同 boot 重复批跑退化：单项增减不能判回归（G-ITEST-REPEAT-BATCH-DEGRADES）**：
    同一镜像两次 fresh boot 实测 `BOTH 277/5` 与 `278/4`（cpu1 130/0；差异项 i3c `write_stop_read_32`，
    同轮另一次 35/35）⇒ 单 boot 的 1 项差属既有 16 B 边界族（第 13 条），**不得归给当天的源更新**；
    反方向 —— 同一 boot 内第 **3** 次 `itest run all` 退化到 `273/9`（多出 i3c 项 +
    `trng0::apb_isr_busywait`、i3c targets 34/1）⇒ **拿来对比的那组数必须是 fresh boot 的第一次批跑**，
    报告里写明该轮是第几次批跑，别用"多跑几次取最好"当结论。执行侧 `qsh-test-run` §4.1。
    证据 `integrated/runs/2026-10-29-vendor-layout/`（`all2_*` vs `all3_*`、`allF_*`）。
20. **任务书基线可能来自更早的镜像：diff 前先钉「基线产物 md5 + 构建 mtime」× 「被测源 mtime」（
    G-ITEST-BASE-IMAGE-STALE）**：实测任务书基线（cpu1 130/0、cpu2 112/5、targets 35/0、BOTH 277/5）
    对应 `final6` 镜像（`ccbe95c6…` / `62bc8e12…`，16:15 构建、17:57 烧录），而 `trng_test.c` **18:16**
    才更新 ⇒ **基线不含最后一次更新**，与该镜像同名指标不是同一变量；用当前源 `-p always` 重建得
    `3d7c5c4a…` / `f92e16c8…`（与当日 20:04 记录逐字节相同 ⇒ 树自那之后未动）。
    **纪律**：差异表头并列 基线镜像 md5 / 构建 mtime 与各被测源 mtime，三者对不上时只写
    "基线陈旧、本轮不与之比较"，**不得**把两版差异写成回归。与前条、第 7/8/12 条同族（归因先钉版本），
    本条专指**基线数字本身**。执行侧 `qsh-test-run` §1；证据 `integrated/runs/2026-10-29-retest-updated/`
    （`src_md5_updated_{before,after}.txt`、`bin_md5_{before,after}_flash.txt`）。
21. **同一份被测源码、两次全量重建 md5 不同：先查共享 `zephyr/` 树漂移，md5 不参与跨次对比（
    G-SHARED-TREE-DRIFT-MD5）**：`-p always` 只清 build 目录，**共享源树照旧参与构建**；"integrated 源码
    不变"只约束 `integrated/` 自己（`src_manifest` 180 文件逐字节相同、bin 大小相同 339968 / 262400 B）。
    实测 15:33 与 18:00 两次全量构建 md5 不同，原因是 17:03~17:17 另一会话在 `zephyr/` 的 `crypto_clocks`
    分支上改过（HEAD `9218aad5988` + 9 个未提交修改、62 个文件 mtime 晚于上一轮 15:35 构建）。
    **纪律**：① 移植/回归对比用**用例计数 + 失败名单**，md5 变了不指向任何被测源码，不得写进结论；
    ② md5 只用于**同一次镜像的烧前=烧后**（及 A/B 同镜像）一致性校验；③ 要拿 md5 当身份，先钉
    **分支 + HEAD + 未提交清单**（归档式样 `zephyr_tree_state.txt`）；树不动时 `-p always` 可复现同一 md5
    （G-ITEST-BASE-IMAGE-STALE 的 `3d7c5c4a…` / `f92e16c8…` 与当日 20:04 记录逐字节相同）。
    与第 20 条是姐妹条（那条 = 基线镜像早于源；本条 = 同源但共享树在动）。执行侧 `qsh-test-run` §1；
    证据 `integrated/runs/2026-11-03-prot-baseline/`（`BASELINE.md` §3/§6、`zephyr_tree_state.txt`）。
22. **多方案耗时对比：先证自变量真的进了被测调用（G-TIMING-VARIABLE-NOT-VARYING）**：
    ECDSA vs SM2 的 verify 给出 3,964,230 / 3,964,321 cycles（差 **0.002%**），而按公式两者应差
    1 次模逆 + 2 次模乘（实测 ~1.905 ms）。原因 = 计时函数读的是 `v->scheme`（结构体里恒为 ECDSA），
    "SM2" 那一行只改了名字，自变量**根本没传进被测调用**。修法 = 把 scheme 提成显式入参；
    修后差值 **1,904.9 µs vs 预测 1,906.0 µs（误差 0.06%）**。
    **判据**：实测两组之差 ÷ 公式预测的差 **< 1%** ⇒ 先查自变量是否真到了被测调用；
    没有定量预测时，**"本应相差一个已知昂贵项、两组差值却占均值 <0.1%"** 同样触发。
    **不得**解释成"算法等价 / 优化已生效"。修后用**绝对差与预测同量级**验收，别用相对差
    （预测差只占总量几 % 时，修好后的相对差也远小于 1%）。
    与第 21 条/`§1` 的构建期空消融同族，区别在**运行期**：ELF 可以不同（含不同名字/分支），代码路径却相同。
    招式见 `debug-knowledge` common `ablation-prove-variable-differs-first.md` 的**运行时自变量**小节。
23. **A/B 判回归归属：把已知 PASS 的旧镜像同方法烧回仍复现 ⇒ 排除被测源码回归（G-I2CF-0X33-UNREACHABLE-REPRO-ON-OLD-IMAGE）**：
    怀疑某项 FAIL 是当前源码引入时，先把**已知 PASS 的旧镜像**（按核核 md5 前核一致）烧回、用**相同方法**
    （同一命令、同一 run-context）复跑。若新旧镜像**逐项相同的 FAIL**，而旧镜像那次的 PASS 出自**不同上下文**
    （如 `run all` 顺序 vs 单跑），则该项**不是当前源码回归**，属板子/接线/环境或 run-context。
    **判据** = 同方法下新旧镜像行为一致；**反例** = 旧镜像同方法 PASS、新镜像 FAIL ⇒ 才按代码回归查。
    处置 = 先做这个 A/B 再怀疑源码；机制/实例 `KNOWN_ISSUES` #211。
