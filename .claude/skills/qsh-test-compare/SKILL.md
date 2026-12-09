---
name: qsh-test-compare
description: QSH 测试结果的解析 / 判定 / 报告 / 回归对比：parse_ztest 原生输出、双核双 PASS 判定（i3c 例外）、reports/ 归档、假 PASS/FAIL 识别、串口无输出时 GDB 读内存取结果。分析输出、写报告、对比回归结果时调用。
---

# QSH 测试数据对比与分析

结果解析、判定、报告、回归对比。**串口 ztest 原生输出是唯一可信源**
（`SPEC_REFERENCE.md` §6.2.1），肉眼扫串口不可靠。采集流程见 `qsh-test-run`，连接问题
见 `qsh-debug`。

## 1. ztest 原生输出解析规则

输入：dbg_run.py / run_test.py 采集的原始行。**解析用公共模块
`common/ztest_report.py` 的 `parse_ztest`**（勿自写解析器），返回
`{"boot_seen", "role", "tests": {name: {result, reason}}, "infos", "execution"}`。
正则要点（与解析器一致）：
1. **剥离 ANSI**：`re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")` 先替换掉
   （shell 提示符重绘 `\x1b[8D\x1b[J` 会污染行首）。**⚠ 转义在行中间被截断会吞掉证据首字母**
：主核 `printk` 与 log 线程是**两个独立写入方**（单核 SoC 连
   `CONFIG_PRINTK_SYNC` 都不开）⇒ 转义序列可被另一方的整行插入切开（实测
   `[00:00:00.005,000] \x1b[1;3` + 插入行 + `1m…`）⇒ 上面正则的 `[A-Za-z]` 收尾把 token
   首字母（如 `I3C_I2C_TEST` 的 `I`）当转义末字节吃掉 ⇒ 该行认不出 ⇒ 项降级成 `mem` 证据
   （后果见 §2"批量必须靠 token"）。修在消费者唯一收口 `common/ztest_report.py::strip_line`
   （仅当"原始行有锚、严格剥离后却没了"才退回只剥 SGR，纯增益）；**根因侧建议
   `CONFIG_LOG_BACKEND_SHOW_COLOR=n`**（去转义即去放大器）。见 `SPEC_REFERENCE` §6.11.2。
2. **去行首噪声**：输出行前可能有 `uart:~$ ` 前缀 → 用 `re.search()`，
   不用 `^` 锚点 / `.match()`
3. 匹配的协议行（`SPEC_REFERENCE.md` §6.2.1）：
   `ZT_BOOT (\S+)`、`(PASS|FAIL|SKIP) - (\S+) in [\d.]+ seconds`、
   `INFO (\S+):\s*(.*)`（k=v 逗号切分）、
   `PROJECT EXECUTION (SUCCESSFUL|FAILED)`；
   reason 归因：zassert 的 `Assertion failed at ...` 打印在 FAIL 行**之前**，
   解析器暂存断言行归到该项（`SPEC_REFERENCE.md` §6.5.5）

4. **INFO 约定行**（`SPEC_REFERENCE.md` §6.5.4，数值实测上报）：测试项的 PASS/FAIL 之前
   可能先出 `INFO <name>: <k>=<v>[,<k>=<v>]`（如
   `INFO monobit_8k: ones=32931, percent=50.25`），解析后填入报告"实际"列，
   与 COVERAGE.md 的预期对比。

5. **日志可见性：i3c（`style="d3"`）不回声 `test.sh` 的 stdout（G-O24-3）**：
   `common/acquire.py::_spawn_test_sh` 只有 `style="z"`（`single_cap` 9 工程）**逐行回声**
   `test.sh` 的 stdout；`style="d3"`（i3c 双核）**不回声**（`proc_lines` 只进内存列表，仅在
   `load_fail` 诊断尾部才打印）⇒ i3c 的 `logs/serial_*.log` 里**没有** `Loading images into RAM via GDB...`
   之类加载横幅（新旧日志都没有）。**判据**：要"从日志核 shell 侧加载段的顺序/行为"（如横幅是否在新鲜度
   检查之前），**选 `single_cap` 工程**；核 i3c 加载段只能靠"有没有 20s 静默被判 `load_fail`"间接推断
   （或临时加回声）。执行侧见 `qsh-test-run` §4.2。

6. **`PERF` 行不在 `parse_ztest` 的协议内（核）**：性能工程打
   `PERF <module> | <op> | k=v | ...`（如 `PERF trng | trng0_apb | bytes=4096 | us=8755331`），
   不匹配 `INFO` / `PASS -` 任一条正则 ⇒ 报告「实测(INFO)」列对该工程全为 `-`，
   **数值只能从原始 `serial_*.log` 取**；别把"报告实测列为空"当成用例没上报。
   **取值也不能用行首锚点**：同一串口若有第二个 `printk` 写入方（实例：500 ms 的 GPIO toggle
   线程），`PERF` 行会被**行内切开**（`I: [GPIPERF crypto | sha256 …`、`OPERF …`、
   `] PA05 PERF crypto | …`）⇒ `^PERF ` / `startswith("PERF ")` **静默漏行**（实测 19 条中
   只数到 16）。用宽松匹配 `PERF[^|]*\|[^|]*\|` 并核**条数 == 打印点数**（实例 19 条，含 mbox
   的 `ops/s` 行）。机制见 `debug-knowledge` zephyr 域 `printk-writer-interleave-breaks-prefixed-lines.md`
   （G-PERF-LINE-INTERLEAVE）；执行侧 `qsh-test-run` §5。另：这条与第 7 条的"前缀被切开"同源，
   但**不要**用放宽协议正则的方式处理（会把真缺失一起放过）。

7. **中继/单出口的协议行可能被第二个 printk 写入方逐字符切开 ⇒ 行"消失"不等于对端没打
   （G-PERF-PRINTK-INTERLEAVE）**：消费侧按完整前缀 `find()` / 行首正则认领，
   前缀被切开时该行不被认领 ⇒ 对端项判缺失（实测 `cpu2::boot FAIL`「未收到 ZT_BOOT」，
   而碎片 `TRL:ZT_BOOT CTRL` 就在日志里）。**形貌**：① 前缀碎片紧贴另一写入方的完整行首
   （`PERF_TEE: mbox: …` / `ST:CTRL:FAILE: …` / ` - proxy_reaE: …`）；② 前缀只剩真后缀 +
   另一条协议行 payload（`TRL:ZT_BOOT CTRL`、`L:ZT_BOPERF …`）。
   **判据**：完整前缀行数 < 该核打印点期望（boot + 每项 + 收尾）**且**下列正则命中
   （双向自测：两份正例 log 命中 7 / 2 行，三份对照 log **0**）：
   ```bash
   grep -aEc '^[[:space:]A-Za-z_:-]{2,20}(E: |W: |I: |<inf>|<err>|\[[0-9]{2}:)|^[A-Z_:]{2,8}(ZT_BOOT |PERF |PASS - |FAIL - |PROJECT EXECUTION |Running TESTSUITE )' serial_*.log
   ```
   再核 `.config` 的 `CONFIG_PRINTK_SYNC` 与 `LOG_MODE_*`。**别据此判固件没跑/驱动回归**；
   也别为救活碎片放宽协议正则（会把真缺失一起放过）。机制/修法单一来源 `debug-knowledge`
   zephyr 域 `printk-writer-interleave-breaks-prefixed-lines.md`；生成侧 `qsh-test-gen` §1.6 第 30 条。
   ⚠️ 前缀完好也可能仍不进判定（token 格式不属任何解析家族）—— perf_test 即叠了这种情形，
   见 `OPEN_ITEMS` O-51。

8. **`SUMMARY:` 行数 / `NOT_RUN` 条数不可跨轮直接比 —— 先按 dump 块归一（G-LOG-COUNT-BOOT-COUNT）**：一次套件执行会打**一整块** `SUMMARY: <项>=<结果>`，
   块尾是 `SUMMARY: <pass>/<total> PASS`。**块数 ≠ boot 数**：实测 `itest_all` cpu1 同一份日志
   只有一个 `*** Booting Zephyr OS` 而有两个块（uptime 2.072 s → 4.418 s 连续、`19/20 PASS` 后
   接着 `32/33 PASS`）⇒ 用 "boot banner 切分" 会把两块并成一段；反过来 banner 也可能没采到
   （串口开晚了，见 qsh-debug `ref-flash-variants.md` §2）⇒ 也不能只用 banner 计数。
   **判据**：按**块**统计（每块以 `SUMMARY: n/m PASS` 收尾），跨轮只比**同序号块**（默认比最后一个
   完整块），并在报告里写明比的是第几块。实测跨轮"15 条 vs 2 条 `NOT_RUN`"就是**块1 vs 块2**
   的差别，不是行为变化。裸数 `grep -c 'SUMMARY:'` 得到的是 `块数 × 每块行数`，比它没有意义。

## 2. 判定标准（★ 同名测试项双核双 PASS + 完成标记，i3c 例外见下）

| 情况 | 判定 |
|---|---|
| 单核：全项 `PASS - <name>` + 本核 `PROJECT EXECUTION SUCCESSFUL` | ✅ 通过 |
| 双核（i2c/i3c_i2c_switch）：同名项两核各自 `PASS - <name>` + 两核各自 `PROJECT EXECUTION SUCCESSFUL` | ✅ 通过 |
| 双核（i3c_dualcore）：同名项两核各自 `PASS - <name>` + CTRL 侧 `PROJECT EXECUTION SUCCESSFUL`（TGT 端口无该行属设计，target test_main 不返回） | ✅ 通过 |
| 仅一核 PASS、另一核无输出或 NOT_RUN | ❌ 不算（target 没跑/假 PASS） |
| 任一 FAIL（reason 来自 zassert `Assertion failed at` 行） | ❌ 失败，reason 即根因线索 |
| `PROJECT EXECUTION FAILED`（任一核；i3c 含 TGT 侧意外出现） | ❌ 失败（套件内有断言失败） |
| 无 `START - ` 的 PASS（顺序错乱） | 警惕两轮输出混合，重新采集 |

**i3c_dualcore 双核例外（★ 照 `run_test.py` `evaluate_case` 实码）**：
该工程 target `test_main` 不返回（`SPEC_REFERENCE.md` §6.1.1 dispatcher join）→ TGT 端口
**永远没有** `PROJECT EXECUTION` 行，`tgt_done=None` 是设计（Task 9 D1），
不判 FAIL；完成判定 = **CTRL SUCCESSFUL 且 TGT execution != "FAILED"**，
TGT 失败经逐项 FAIL 行暴露。i2c/i3c_i2c_switch 的 target 正常返回，
仍要求两核各自 SUCCESSFUL。

**假 PASS / 假 FAIL 识别**（实测发生过）：
- **"跑不完 / 永远等不到 `PROJECT EXECUTION`" 先排除 ~32 s 周期复位（G-BOOTROM-SEC-IWDG-32S-RESETS-LONG-CASES）**：
  串口**周期性**出现完整 bootrom 头（OTP dump / `flash reset` / `Xip started`）且每次重启后测试列表
  **从头开始**、启动行有 `SEC_IWDG Open, time : 32` ⇒ bootrom 遗留 `SEC_IWDG` 在复位整个用例，
  **不是固件挂死**、也不是采集窗太短。判据 = 三者同轮出现；处置 `CONFIG_WDT_DISABLE_AT_BOOT=y`。
  反例：单次挂死无重启头（按普通 panic 查）/ 复位周期非 ~32 s（按 `KNOWN_ISSUES` #100 应用装狗查）。
  执行侧 `qsh-test-run` §1 第 27 条；机制 `KNOWN_ISSUES` #206。
- **"MISSING" 先核是不是用例改名/删除，而不是采集丢失（G-ITEST-CASE-RENAME-MIDRUN）**：
  跑批途中另一会话整体改名（`write_delay_read_16/len` → `write_dummy_read_16/len`）⇒ 串口 `SUMMARY`
  是新名，而工程 `run_test.py::TEST_NAMES` 仍旧名 ⇒ 旧名判 **MISSING**，固件其实 **34/35 PASS**。
  **三条判据**：① 被测源 mtime 晚于首轮产物 mtime；② `serial_CTRL.log` 的 `SUMMARY` 名单与
  `TEST_NAMES` 按名取差集非空；③ 固件结果 34/35 却出现 2 项 MISSING ⇒ 先怀疑改名。
  **不要**用"补采集/重跑"处理（名字不对时重跑仍 MISSING）；复测前按名核对源与解析表。
  执行侧 `qsh-test-run` §1 第 25 条；机制 `KNOWN_ISSUES` #167。
- **`itest summary` 判 MISSING 且 raw 中没有该命令的回显 ⇒ 命令没进 shell，不是固件挂死（G-ITEST-CMD-NOT-ECHOED-NOOP）**：
  先排除开机 banner 的 `shell ready: … 'itest summary'` 行——那不是命令 echo。**判据**：命令文本无 echo +
  raw 字节数冻结 ⇒ 在**干净提示符**上重发同一条命令（实测新会话重发立即成功、1551 B），已跑批次结果仍有效。
  **反例**：有 echo 无结果按执行/固件排查；有 `TIMEOUT suite` + `RESET REQUIRED` 先按锁存（`KNOWN_ISSUES` #181）。
  机制未定位，见 `KNOWN_ISSUES` #184；执行侧 `qsh-test-run` §4.1。
- target 只校验 `last_read_len` 而 controller 实际读到 0 → target 假 PASS
  （write_read_×4 场景）。判定时 controller 侧 FAIL 了就不算过，即使 target PASS。
- **窗口内内核 panic 的项不算 PASS**：`START`→`PASS` 之间出现
  `ZEPHYR FATAL ERROR` / `ASSERTION FAIL [` ⇒ 该 `PASS` 是线程被打断前的初值，判 FAIL。
  勿与 `Assertion failed at …`（ztest 断言、正常 FAIL 路径）混淆；口径与归因写法见 §4.1。
  **例外：破坏性探针的 FATAL 是预期路径**（`iopmp_probe`：`not Halting system` + 随后本核
  `reset_reason=9` 重新 boot + 对端 `is back up` + 自身 PASS 行）⇒ 见 §4.1 该条与 `KNOWN_ISSUES` #152。
- **`iopmp_probe` 的组行 `INCOMPLETE 1/2` 只属双核组时代，不是探针失败（G-IOPMP-PROBE-TARGET-MISSING-BY-DESIGN）**：
  双核组时代控制器断言可全 PASS（`MD_CFG before/armed = 0x3`、control 读放行、越权读 `rc=-116`、`cpu2 is back up`），
  但 `iopmp_probe_target` 被拒后必 trap + 看门狗复位，结果赶不上复位前落地 ⇒ 组行
  `INCOMPLETE 1/2 cpu1=pass cpu2=missing`、明细 `reason=cpu2 result transport incomplete`。
  **build106 起 `iopmp_probe` 为 cpu1 单核组**（`itest list` = `1 logical / 1 endpoint(s)`）：实测
  `PASS (1/1)` + `===== 'iopmp_probe' done -> PASS =====`，不再出现 1/2。
  **判读**：判 PASS 看 cpu1 控制器行 + `cpu2 is back up`；cpu2 被复位（`reset_reason=9`）后重新 `peer ready`
  是设计内路径。反例 = 控制器断言失败 / 无 `cpu2 is back up` ⇒ 真失败；若组行仍打 `INCOMPLETE 1/2` ⇒
  该工程仍是双核组形态，按上面双核组口径判。另：打开 `CONFIG_IOPMP_LINKEDSEMI=y` 后启动日志
  **没有 `iopmp:` 行** 不代表未启用（init 只在出错时 `DEV_ERR`）⇒ 用 `MD_CFG before = 0x3` + 实际拒绝判启动使能。
  `KNOWN_ISSUES` #186 / #187；执行侧 `qsh-test-run` `ref-run-traps.md` iopmp 条目。
- **破坏性复位组的 `peer session NOT opened` / `INCOMPLETE reason=cpu2 result transport incomplete` 不是用例失败（G-ITEST-APP-IWDG-RESET-NOINIT-LOST）**：
  cpu2 被本组用例复位后，复位前建立的 HELLO 会话失效（`ready=0 pair=1 hello=0 start=-71/-116`；
  cpu2 侧 `resync START without a verified HELLO session -> NACK`）⇒ 结果面结构上回不来，组行必
  `INCOMPLETE`。**判读**：先看 cpu2 串口有无该组的裁决行；**没有** ⇒ 判据载体本身不成立
  （如把判据存进被复位的 `__noinit`，见 `KNOWN_ISSUES` #150 增补），补采集/重跑都不会变。
  **反例（防误报）**：cpu2 已有裁决行而 cpu1 仍 `INCOMPLETE` ⇒ 才按传输/会话问题查；
  若后续组也成片 `INCOMPLETE` 且 cpu1 刷 `mbox: fifo full, channel: 9` ⇒ 先按 #149 判控制通道已死。
  执行侧 `qsh-test-run` `ref-run-traps.md` 破坏性 WDT 段。
- **可恢复的 fault 打断线程同样造成假 PASS（G-PERF-CRYPTO-EMPTY-PASS）**：11 个
  `perf_crypto` 用例各命中恰好 1 次可恢复 `Store/AMO access fault`（`mtval 0x40022014` ×9 +
  `0x40022010` ×2，全部 `not Halting system`，`Current thread` 正是那些用例名）⇒ 用例在**首个
  crypto 写寄存器处**被打断、从未置 result，而 ztest 对"未置 result 的线程"按 **`TC_PASS`** 收尾
  （`ztest.c:666-750`，`ret` 初值 `TC_PASS`）⇒ 报 `perf_crypto PASS (11/11)`。**判据**：ztest 判 PASS
  而**两侧都没有该用例的 `PERF` 数值行**（如 `sha256 4096 B` 无任何数值）⇒ 空 PASS，先扫
  `Store/AMO access fault` 与 `Current thread`。与上一条同族（panic → 初值 PASS），区别是这里 fault
  **可恢复**、进程继续跑，`PROJECT EXECUTION SUCCESSFUL` 照打。
- **`__ASSERT` 型 panic（`FATAL 4` / `mcause 11`）同样不采信 PASS 行（crypto hash 套件）**：
  `crypto_query_hwcaps()` 在 `crypto.h:120` 断言驱动 caps 至少含一个 key 位（`CAP_OPAQUE_KEY_HNDL|CAP_RAW_KEY`），
  而 hash-only 驱动 caps 只有 `CAP_SEPARATE_IO_BUFS|CAP_SYNC_OPS`（与上游 `crypto_npcx_sha.c` 同款）
  ⇒ `CONFIG_ASSERT=y` 下必然 panic，**同一轮串口仍打 `TESTSUITE … succeeded` / `PASS`**。
  判据：**扫 `ZEPHYR FATAL ERROR 4` + `mcause 11`**（这种形态 `mtval` 无判别意义，勿套 emmc 例外），
  命中即 FAIL，不得因 PASS 行放行。机制见 `KNOWN_ISSUES` #158。
- **cpu2 上 `mtval==0x4002200c` 的 FATAL 是 emmc 套件的预期路径，不按 panic 判（
  G-ITEST-EMMC-CPU2-SRST-FATAL-EXPECTED）**：`emmc*` 套件（实测 `emmc_app_cpu_guard` / `emmc_block_data` /
  `zz_emmc_block_edge`）在 cpu2 上读 `SYSC_SEC_CPU->APP_CPU_SRST`(0x4002200c) 越权 ⇒ 每个用例打
  `mcause: 5, Load access fault` / `mtval: 4002200c` 转储 + `ZEPHYR FATAL ERROR 0` + `not Halting system`，
  **随后仍是该用例的 `PASS - <name>`**。判据三条同时成立 ⇒ 可恢复、非崩溃：① `mtval == 0x4002200c`
  （其他值如 `0x40022014` / `0x40022010` 不适用）；② 紧跟 `not Halting system`；③ FATAL 之后有同名
  `PASS -`、套件 `succeeded`、整轮无复位（实测 final4 11 条 / final3 8 条，三套件 2/2、7/7、3/3 全 PASS）。
  **与上一条的区别**：这里 fault 后用例线程继续执行并自行收尾（`PASS -` 紧跟在 FATAL 之后），不是被打断后
  留初值；但**覆盖同样受限** —— 该读在 cpu2 拿不到真实寄存器值（守卫走 else 分支），别写成"守卫已验证"。
  **边界**：离线 `judge.py` 的「窗口内 fatal ⇒ FAIL」是**另一口径**，与 on-board PASS 不矛盾、互不顶替；
  `mtval` 不是 `0x4002200c` 或缺 `not Halting system` ⇒ 回到上面"窗口内内核 panic 的项不算 PASS"。
- **判"不透明挂死 / panic"前先核镜像的 `CONFIG_LOG`（G-FATAL-DUMP-LOG-GATED）**：
  `CONFIG_LOG=n` 的镜像里 `z_riscv_fatal_error()` 的 `mcause` / `mtval` / 寄存器 / `call trace` /
  `ZEPHYR FATAL ERROR` 全走 `LOG_ERR`（`zephyr/arch/riscv/core/fatal.c`）⇒ 被整体编译掉，串口只剩
  `ASSERTION FAIL [0] @ sched.c:1393 aborting essential thread`（fault 打断线程后的**下游** abort）
  + 无限 `Attempted to recover from a kernel panic condition`（panic **兜底循环**）。
  **判据**：该形貌下整份日志 `grep -c mcause` / `grep -c "call trace"` / `grep -c "ZEPHYR FATAL"` 全为 0
  ⇒ 先核 `<build>/zephyr/.config` 的 `CONFIG_LOG`，**不得**据此断言"没有 CPU exception"或按驱动缺陷归因；
  那两条 ASSERT 也不是独立缺陷。**取证**：同场景加 `CONFIG_LOG=y` + `CONFIG_LOG_MODE_IMMEDIATE=y` 重建，
  即可拿到首个 fault（实测 `mcause: 7, Store/AMO access fault` / `mtval: 40022010` / `mepc` / call trace；
  证据 `tmp/crypto_clk_scenario_2026-11-03/logs/B_serial.txt` vs `B2_serial.txt`）。
  **报告纪律**：对照镜像只改了日志 conf ⇒ 必须注明该变量，"日志可见"≠"行为变了"（两镜像都进 panic）。
  机制见 `debug-knowledge` zephyr 域 `fatal-dump-silent-without-log.md`。
- **失败点落在"正对照"断言上 ⇒ 先查负路径 helper 的篡改顺序，别查驱动（G-NEGCTRL-TAMPER-ORDER）**：
  负路径项（tag / AAD / 密文篡改后"必须失败"）常与一条正对照（原始输入必须成功）同处一个 helper。
  篡改写在正对照**之前** ⇒ 正对照先被污染、负路径根本没执行；"必须失败"调用仍传原始值 ⇒ `ret_bad==0`
  再挂一次。**判据**：报错行是 `… positive control failed` / 落在 `zassert_equal(<ok>, 0, …)`
  而不是 `zassert_not_equal(<bad>, 0, …)` ⇒ 先读该 helper 的**行序**与**负调用实参**；
  同 helper 另一分支（换一个被篡改对象）若 PASS，基本可定案为写法而非驱动。
  实测 `sm4_gcm_tag_tamper` / `sm4_ccm_tag_tamper` 曾恒挂 `:262 (ret_ok not equal to 0)`，
  同 helper 的 AAD 分支 PASS ⇒ 修写法后两项 PASS（`bad_ret=-14/-1`，见 `当轮归档（未入库）`）。
  检查项 `qsh-test-validate` §1.10ae；机制 `KNOWN_ISSUES` #159。
- **归因前先确认断言真的打印了实际值**：`zassert_equal(a, b, "<静态串>")` 的请求串
  没有 `%d` 时，FAIL 行只有 `(a not equal to b)` + 静态串，**实际返回值不出现**（实例
  `oversized digest length accepted`；同轮另两条写了 `%d`，日志直接给出 `-2` / `-77`）⇒ 该值只能按
  源码分支推，报告须标"推得"而非"实测读到"。拿到负数后**先分域再解读**（自定义码 / errno / 库错误码），
  方法与数值来源见 `debug-knowledge` common 域 `negative-return-code-domain.md`；
  OTBN 代理域实例见 `KNOWN_ISSUES` #160。
- **`itest peer <group>` 的收尾横幅参数错位 —— 那段 `===== cpu2 done: … =====` 不能用来判 PASS/FAIL**：
  格式串 6 个转换却传 7 个实参（多一个 `argv[1]`）⇒ 实测打出
  `rc=269421537 status=0 pass=1 fail=50 lost=5 -> (null)`（真值 rc=0/status=1/pass=50/fail=5/lost=0），
  `app_iwdg` 甚至 `pass=0 fail=16` 而实际 **16/16 PASS**；构建期已有三条 `-Wformat` 点名。
  **判据**：改看 cpu2 **本核**的 `[itest] group '<g>' done: suites=… pass=… fail=…` 与 ztest 行
  （`itest run all` 的 cpu2 横幅在另一处、格式正确，不受影响）。缺陷待修（删掉多余的 `argv[1]` 实参）。
- **`peer_ran` 是跨命令残留的 static：`run all` 之后再跑 `run safe`，summary 会把上一轮 cpu2 的数字算进合计**：
  实测 `[itest] cpu2: pass=66 fail=5 …` + `[itest] BOTH CORES: pass=282 fail=5 -> FAIL`，而同一 boot
  首跑正确为 `cpu2: NOT RUN in this batch` + `BOTH CORES: INCOMPLETE` ⇒ **单核 safe 被算成两核合计**。
  判据：`BOTH CORES` 的 cpu2 分量与 cpu2 本核组行对不上 ⇒ 是残留不是失败
  （与 #131 累计口径同族，但 #131 是同一 run 内累加，本条是**跨命令**残留）。
- **假 FAIL 识别 ×「开机首轮」：第一次 run 里的 target 侧 `FAIL -` / 无收尾套件可能是启动自跑遗留 token（
  G-ITEST-FIRSTRUN-STALE-BOOT-TOKENS）**：target 核镜像是 ztest 的 `main()`（`CONFIG_ZTEST=y`、无 `CONFIG_ZTEST_SHELL`）
  ⇒ 上电即 `ztest_run_all` 自跑全部套件、无总线状态全 FAIL，`PRINT_DATA` 残帧经启动期 RLOG 延迟投递，
  落在**第一次** run 的输出窗口里；形貌 = 自跑输出的一段前缀（首套件可能以 `PASS -` 出现 ⇒ 逐项计数多一条）+
  `Running TESTSUITE` / `START -` / 被截断的 `Assertion failed at …` /
  `FAIL - <name> in 0.0xx seconds` / `TESTSUITE <s> failed.` + 一个只有 `Running TESTSUITE <s>` 无收尾的套件，
  第二次 run 即干净（首条命令推迟到 prompt+5 s 仍复现）。**判读纪律**：首轮出现 target 侧 FAIL 时，
  **先把这两类分开**再归因、再决定是否重跑。判据四条：① 该核就绪 ack `ready IBI sent for test N` 的条数
  = 该 id 实际跑过的轮数（出现多出来的那次 = target 重放，本条不适用）；② 该核全部断言体时间戳早于首条命令
  ⇒ 本轮无 live zassert；③ **中继 FAIL 到达时刻早于该 test_id 的就绪 ack** —— target 的逐项 ztest 体
  只在收到 `E`（TEST_END）之后才跑 ⇒ 真 FAIL 必在 ack 之后，提前到达的不可能是本轮结果
  （实测 id20 `back_to_back_8x8` FAIL 37.950 < ack 38.024、id21 `big_256` 37.992 < 38.087，同名 LIVE 副本在 ack 之后）；
  ④ 控制器判 `PASS (n/n)` 且 `results … pass=n fail=0`。
  **③ 是分水岭**：真 FAIL 在 ack **之后**到达且同刻有 live 断言体；①②④ 单独成立只说明"无重放 + 无 live 断言 +
  控制器判过"，**不能替代 ③**（放松的方向是漏判真失败）。判为遗留时不得写进失败归因、不得据此重跑；
  执行侧判读与修法方向见 `qsh-test-run` §5，证据 `tmp/logs/firstrun_20261027/`。
- **本核有 `SUMMARY:` 不等于本核有逐项证据（G-ITEST-LOCAL-ECHO-NOT-STARTPASS）**：
  逐项 `START -` / ` PASS -` 走 ztest 的 `PRINT_DATA`，可能被工程整体改道到另一核（RLOG 中继）；
  `SUMMARY:` 走 app 自己的 `LOG_INF`（带 `<inf>` 前缀），是**另一条路径**。判"本核某项跑没跑"
  必须按**逐项 token** 计数（本地数本地、中继侧数中继侧），不得用 SUMMARY 顶替，也不得因
  "本地能看到 SUMMARY"就认为本地回显正常。实例：run10c cpu1 本地逐项 0 行 / SUMMARY 72 行，
  中继侧 34 START / 33 PASS / 1 FAIL。执行侧判读见 `qsh-test-run` §3。
- **同一核多 suite：同名项按测试名折叠，后跑的覆盖先跑的（★ G-TRNG-MULTISITE-NAME-COLLISION）**：
  `parse_ztest` 的 `tests` / `infos` 都以**测试名**为键 —— 结果 `tests.setdefault(name, …)` 之后**无条件**写回
  `entry["result"] = st`（`common/ztest_report.py:278-279 / 295-296`），INFO 走 `infos.setdefault(name, {}).update(…)`
  （`:290 / :310`）⇒ 一条串口日志里跑 N 个 suite 时，**同名项只留一个条目，值是最后出现的那次**（INFO 同理）。三条后果：
  ① **报告项数 ≠ 串口证据条数** —— 判据 = 数原始日志的逐项行条数（`grep -cE ' (PASS|FAIL) - '`），与报告项数对照；
  实测 `trng_test`：日志 24 条 `PASS -`（`trng0` 9 项于 L7、`trng` 15 项于 L42），`parse_ztest` 只得 16 个 key，
  报告列 `TEST_NAMES` 的 15 项写 `15/15 PASS`（这一份的实际覆盖 = `trng` 单 suite，`trng0` 的 9 项 0 项进判定）。
  ② **假 PASS 的方向 = 先跑的 FAIL 被后跑的同名 PASS 覆盖** —— 真实日志变异实测：把 `trng0` 的 `basic_16` 改成
  FAIL ⇒ 解析结果仍 PASS；把后跑 `trng` 的同名行改成 FAIL ⇒ FAIL。**不要按"先出现的被保留"推断**：
  `setdefault` 之后的赋值是无条件的，留下的是**最后一次**。
  ③ **被覆盖的 FAIL 会留下 reason 而结果变 PASS**（reason 只在 FAIL 时写、从不主动清空）⇒ 报告里
  "结果 PASS + 失败原因列非空"是同名折叠的强信号；若后跑 suite 不打该项 INFO，该项还会**判定取自后跑 suite、
  数值取自先跑 suite** ⇒ 引用数值/归因一律回 `serial_<core>.log` 按 `Running TESTSUITE` 分段核对。
  生成/维护侧见 `qsh-test-gen` §1.6 第 28 条，校验侧见 `qsh-test-validate` §1.8。
- **报告「实测(INFO)」列为 `-` 但串口确有 `INFO <name>:` ⇒ 先核键名是否等于测试项名（G-ZTINFO-KEY-MISMATCH）**：
  INFO 键按**测试项名**关联到报告的实测列与 `common/expect_check.py` 的独立校验。
  发送侧传 `__func__`（在 `ZTEST(suite,name)` 内展开为 `<suite>_<name>`，带套件前缀）
  或手写带前缀的键 ⇒ 串口行存在、报告列仍 `-`、`expect_check` 判 **NO_ACTUAL**
  （提示"缺 INFO 通道"），**不报错、不判 FAIL**。判据：把串口 `INFO <键>:` 的键与
  报告「测试项」列逐字比，多出前缀即命中。修法成对：发送侧写裸测试项名，或采集/解析侧
  统一剥前缀 —— 只改一侧仍 NO_ACTUAL。实测 `otbn_delegation_test`：键
  `otbn_deleg_t17_sign_bad_d_zero` 对不上项名 `t17_sign_bad_d_zero`，5 项
  （t17/t19/t21/t88/t89）同报 NO_ACTUAL（`当轮归档（未入库）`）。
- **零证据不得判 PASS**：`items`/`tests` 为空（0/0，一个项都没捕到）
  ⇒ FAIL，不是"全过"也不是"跳过"（`all([]) == True` 陷阱）。双核**某一核整体**
  无确定结果（非 PASS 非 FAIL：串口没捕到且内存兜底也无值）⇒ 也不得因另一核完好判 PASS；
  **部分**项缺失仍按各工程原容忍语义（i3c 的 `incomplete`）。
- **批量必须靠 token（用户裁定）**：**整个 case 一条串口逐项 token 都没有**
  （两核皆零，整份证据来自 mem 兜底）⇒ **FAIL** + 理由串「证据弱（仅内存兜底，非串口逐项）」
  （`MEM_ONLY_NOTE`；判定语义以 `SPEC_REFERENCE` §6.2.4 **G9/D6** 为准——本节只是速查）。
  判据必须取**逐核**来源（`evaluate_case` 的 `ev_srcs`），**不得**用报告 `src` 列 —— `src` 是
  **跨核聚合**（任一核用 mem 就把该项标 mem），按聚合列判会误伤 R3 有意保留的合法形态
  「某一核整核丢行 + 另一核 token 完好 + §6.4.3 兜底补回」（`tgt_all_missing_mem_ok`，仍判 PASS）。
  **部分项** mem 兜底不受影响（§6.4.3 仍是正式机制）；**调试路径（`dbg_run.py`）不在守卫内**，
  其 mem 兜底行为逐字不变。
  **例外（G-ITEST-PEER-GROUP-TOKENS-NOT-VISIBLE）**：`itest peer <group>` 这类**组级**跑法
  设计上就没有逐项 token（中继送出后无人排空，机制见 `qsh-test-run` §5）⇒ **不套用本条**；其证据 =
  cpu1 的 `peer '<g>': rc/status` + cpu2 的组汇总行（本 skill §5 第 17 条）。
- **`execution=TRUNCATED_AFTER_ALL_ITEMS`**：窗口到点但**全项都已拿到确定结果** ⇒ PASS
  （窗口到点本身不是失败）；**有项无证据仍是 FAIL**（`mbox_test` 是只认标记的参考口径）。
  **`NOT_RUN` 不算确定结果**（mem 明确读到"该项没跑"）——「前 N 项 PASS + 其余 NOT_RUN +
  无标记」= 套件中途挂死，**不得放宽**；**`SKIP` 是主动跳过 = 确定结果，不受此限**。
  **成因分两类**：① 采集窗口到点；② **该核结构上没有收尾标记** —— `PROJECT EXECUTION …` 由 ztest
  强 `main()` 在 `test_main()` 返回后打印，而 `CLAUDE.md` §4.1 要求 `test_main` 不返回
  （dispatcher join / `K_FOREVER`）⇒ `end_report()` **永不到达**（G-PERF-EXEC-MARKER-UNREACHABLE-BY-DESIGN，
 实测 perf_test cpu2：`TESTSUITE perf_peer succeeded` 后无任何行）。后者**不是故障、
  不是采集丢行**，也不得因"缺标记"判 FAIL；但「双核各自 SUCCESSFUL」的验收口径对该核**不可满足**
  ⇒ 先把该核登记为例外（同 i3c TGT 例外）。判据 = 看该核 `test_main` 是否返回，别查采集/串口链路。
  执行侧 `qsh-test-run` §5「完成标记的可达性前提」。
- **`mem_state` 三态**：`no_sentinel_symbol`（旧构建 ⇒ 要求重建）/ `invalid`（未跑到
  `tr_init` ⇒ 查固件）/ `ok`。报告显示"无效"而不是"没跑"= fail-closed 生效，不是漏测。
- **`mem_state==ok` 时 `note` 在 `.md`/控制台不可见（缺陷）**：
  `common/judge.py:116-121` 的 `mem_state_line()` 在 `ok` 分支**直接丢弃 `note`** ⇒ 而
  "`ok` **但本轮无 `ZT_BOOT`** ⇒ mem 项被门禁拒绝（§6.2.4 E5/E6）"**恰好落在 `ok` 分支**，
  报告只剩"内存兜底: 有效"，读者**看不到"结果被拒绝"**（该串只进 JSON `mem_note`）。
  实测 `eth_test case_mdio` 拔线等效场景：JSON 有 `mem_note=…被拒绝…`，`.md`/控制台
  `grep -c 被拒绝 = 0`。⇒ **核验 mem 是否真被采纳/拒绝，必须以 JSON `mem_note` 为准**，
  不能只看 `.md`（KNOWN_ISSUES #95）。
  **处置**：`common/judge.py:127` 已修（`ok` 且 note 非空照常拼接），`.md`/`.json`
  已可见。**残留**：`projects/eth_test/tests/run_test.py` 的控制台 `print_report()`
  只打印 `mem={mem_state}`、**不经** `mem_state_line()` ⇒ **eth_test 控制台仍看不到被拒诊断**
  （其余 14 个工程已生效）（KNOWN_ISSUES #95 残留缺口）。
- 汇总表 `NOT_RUN` 项 = "该项从未执行"、**无确定结果**（区别于 `SKIP` 的主动跳过）：target 没收到对应命令，需整项重测；但 F4 族该情形**本身即判 case FAIL**（§6.2.4 F2/F5），重测只为定位根因。
- **同一核流出现相反完成标记（根因已定论）**：`PROJECT EXECUTION FAILED` 与
  `SUCCESSFUL` **并存**时 `parse_ztest` **取最后一条** ⇒ 可能把 `ctrl_failed=1` 的轮次读成 SUCCESSFUL。
  根因 = **完成标记有双来源**：app 自打 `printk("PROJECT EXECUTION …")` + ztest **强 `main()`**
  （`ztest.c:1458`）的 `end_report()`；固件不调 `ztest_run_all` 时后者不读 stats、**恒打
  SUCCESSFUL（空跑）** —— 实测 `i3c_i2c_switch_test case_switch_core`（KNOWN_ISSUES #98 前半）。
  ⇒ **不得只信标记**，必须交叉 GDB 读 RAM 记账（`ctrl_failed` / 失败槽 / reason）后再判。
  **命令通道型固件（注册 0 个 ztest 测试）**尤其如此：`test_status` 恒 0 ⇒ 第二条**无条件**
  `SUCCESSFUL`（产生点 `ztest.c:76-82` `end_report()`），会给全 PASS 的核也制造无谓矛盾噪声；
  真 FAIL 时靠 **R6 fail-closed** 判 `exec_conflict`（KNOWN_ISSUES #98 前半 / G-HW5-3）。
- **破坏性 / 跨复位 case 的判定不得依赖"窗口内看到重启"**：这类 case 的真相在
  **跨复位 `__noinit` 状态**（如 `test_phase == 2`），复位延迟**远大于**驱动标称超时且不确定
  （sec_iwdg 标称 2s、实测可达 ~34s）⇒ 采集窗内"无输出"**不能**当"没复位"的证据。判定取
  `__noinit` 终态（或窗口 ≥60s），别把窗口到点当失败（与"窗口到点不是失败"同源，KNOWN_ISSUES #100）。
- **token 拼写有两类，核证据时不能只数 ztest 正则**：`SPEC_REFERENCE` §6.9.1 ——
  **D1** = ztest 原生 `PASS - <name> in X.XXX seconds`；**D2** = 自定前缀
  `<PREFIX>:<core>:(PASS|FAIL|SKIP):<name>`（`I3C_I2C_TEST` / `MBOX_TEST` / `RTC_TEST`，登记在
  `common/ztest_report.py::NATIVE_PREFIXES`；ztest 型从核经 RLOG 中继、剥壳后才与 D1 逐行等价）。
  ⇒ 核"分拣是否到位"**必须按该工程自己的文法**数 token：拿 ztest 正则数 D2 工程的 TGT 会得 `zt=0`，
  被**误判成"分拣失败"**（本轮 TGT token 实测完整、险些误判）。判据 = 先看
  `ZT_BOOT <core>` / `<PREFIX>:<core>:BOOT` 是否存在，再分类计数。
- **独立预期交叉校验**：报告判 PASS **≠**判定正确。用 `common/expect_check.py` 把归档
  实测 INFO 值拿去核该工程 `tests/COVERAGE.md` 的「独立预期」断言 —— 出现 **`DISAGREE` + 固件判 `PASS`
  = 假 PASS 风险，必须停下报告**（`--case <工程>:<case>` / `--audit`；文法/判定/两条纪律见 `SPEC_REFERENCE.md` §6.5.6）。
- **传输成功（`ret=0`）≠ 数据有效**：`i2c_read/transfer` 返回 `0` 只说明**本层传输完成**，
  不证明数据来自目标器件 —— **单点 ACK 不证明器件在指定链路上**（应答者可能是**同址邻居**、别的链路
  或中间器件）。判"器件真应答/数据可信"必须核**数据内容**（并与本级锁存寄存器交叉）；只断言 `ret`
  的用例会把"被拦"读成 PASS。
  ⚠️ **更正**：原"被 I2C 滤波器拦截的地址**照常 ACK**（`ret=0`）"及"断言'被拦 ⇒ `ret<0`'
  必然 FAIL"取自**同址冲突**（DUT 与板载器件撞址 `0x50`）的观测 ⇒ **作废、待非撞址复验**
  （换址后被拦地址实测 `-EIO`）；重验前**勿放宽** `ret<0` 类判据（归属待驱动侧裁定）
  —— KNOWN_ISSUES #110/#111（更正段）· debug-knowledge mcu 域 `addr-ack-not-device-evidence.md` /
  `bus-addr-collision-pass-not-attributable.md`。
- **某核原始输出停在项内、收尾标记全无 ⇒ 判「中途挂死」，不是"失败项少"（G-B3-DOUBLEXIP-BIG256-HANG）**：
  形貌 = 该核串口**固定停在一个小行数**（实测双 XIP 2–4 MHz 的 CTRL = 34 行），末行是**项内**行
  （`IBI ok`）而不是套件/完成行。**判据三条同时成立**：① 原始行数明显少于同 case 其它轮次且末行在项内
  （`RAW CTRL (N lines)`，N 是该核串口原始行数）；② `TESTSUITE … succeeded` / `SUMMARY:` /
  `PROJECT EXECUTION` **三种收尾标记全无**；③ 同镜像换频点或换轮次能出齐 ⇒ 排除"结构上无标记"。
  **反例一**：窗口到点但全项已拿到确定结果（`TRUNCATED_AFTER_ALL_ITEMS`）⇒ PASS，不是挂死；
  **反例二**：`test_main` 不返回的核（perf 的 cpu2 类）**设计上永无** `PROJECT EXECUTION`
  ⇒ 缺标记不得当挂死（查该核 `test_main` 是否返回）。
  **反例三（G-I2C-PERITEM-DONE-EARLY）**：双核对端（TGT）若**每项一条完成标记**
  （每项为独立 ztest 套件；i2c 的实例是主核把汇总发送注册在 `ZTEST_SUITE` 的 `after`（每用例）而非
  `teardown` ⇒ 每项发一次汇总、从核 DONE 文本被中继打印成 `PROJECT EXECUTION …`，**不是** `end_report()`），
  采集侧 `run_case_dual._has_completion_marker()` 是**两侧 OR** ⇒ 本核仍在项内、只出现 ≥10 s 间隔时
  窗口就被判 `done`，**尾部各项成 `missing`**
  （实测 i2c `case_pure_i2c_100k`：CTRL 停在 `START - read_32`，其后 14 项 missing；复测跑满 23 项）。
  ⇒ 见"本核停在项内 + 尾部连续 missing"先核**脚本 outcome 是否 `done`（elapsed < case_timeout）**；
  对端 `PROJECT EXECUTION` **多于 1 条**是本类实例的强信号（单条标记也可能在对端先结束后触发，
  仍以 outcome 为准）。命中即"证据被收窗切断"，不是挂死，不得写成"后半段挂死"。
  执行侧 `qsh-test-run` §4.2 第 25 条；机制 `KNOWN_ISSUES` #178。
  **判读纪律**：挂死轮的"失败数少"= **证据没采完**，不得写成"该频点更稳"，也不得把截断日志拿去
  做频率/轮次对比。机制与频率数据 `KNOWN_ISSUES` **#164**，烧录侧 `qsh-test-run` `ref-xip-flash.md` §双 XIP。
- **itest 组判定与逐项行是两个口径，组行不能当逐项证据（G-ITEST-PEER-RESULT-NOT-AGGREGATED）**：
  两侧套件逐项全 PASS 时 `itest summary` 仍可能成片 `INCOMPLETE reason=missing result`
  （实测 `mbedtls` 52/99、`otbn_deleg` 25/50，组行均 `cpu1=pass cpu2=pass`）⇒ 组裁决按 logical catalog
  逐项对账，逐项 PASS 不保证回传表每项都落了记录（根因未定位，疑 catalog→logical / casecap 回传缺口）。
  **判据**：正例 = 两侧都有逐项 PASS、无 FAIL，ratio 明显低于两侧实际项数；**反例** = 任一侧无逐项证据 /
  summary 给具体 reason / `cpu2=missing` ⇒ 真缺项真失败。报告须**并列"逐项行"与"summary"两栏**并标注
  缺口归属；别把已 PASS 的项写成失败，也别把组判 PASS。执行侧 `qsh-test-run` `ref-run-traps.md`；
  机制 `KNOWN_ISSUES` #190。
- **统计/TIMING 行缺失 ≠ 没跑：先看该行是否被 `n>0` 门控（G-ALT-RNG-REJECTS-PADDED-SCALAR-SILENT）**：
  计时程序常"先累加、后 `if (st.n) 打印`"。若被测调用（sign/keygen 这类依赖 RNG 或标量有效性的）在
  计时循环前失败，`n` 停在 0 ⇒ 该行**静默不打印**，不是"函数没执行"。**判据** = 缺失行集合与
  "需要 RNG"的集合**重合**、且日志能查到这些调用先返回 `MBEDTLS_ERR_ECP_RANDOM_FAILED`（旧 plain ALT 拒填充标量）
  或 `MBEDTLS_ERR_ECP_BAD_INPUT_DATA`（本 fork 空 `f_rng` 即拒）；补齐有效 RNG/标量后同项出现。
  **反例** = 缺行与 RNG 无关（例如 verify 也缺）⇒ 回采集/用例层查，不是本机制。
  机制见 `debug-knowledge` zephyr 域 `mbedtls-alt-rng-scalar-validity.md` / `mbedtls-alt-ecp-mul-requires-f-rng.md`。
- **统计/TIMING 行存在但每行 `n` 远小于设计循环次数 ⇒ 样本不足，不能当整轮 spread 用（G-TIMING-ROW-PRESENT-BUT-LOW-N）**：
  "行齐全 = DONE" 是假信号 —— **行数齐不等于每行样本齐**。典型成因：计时循环内每轮重新生成/覆写被验证对象
  （如 sign/verify 循环里逐轮生成密钥并覆写验证上下文里的公钥），而 verify 只累加 `rc==0` 的轮次 ⇒ 只有少数轮
  命中签名者公钥、其余静默丢弃，`n` 停在远小于设计循环次数的值。**判据** = 把结果表每行 `n` 与设计循环次数
  **逐行比对**（不只数行数）；低 `n` 行的 min/avg/max/spread 不可当设计样本量用，结论只能写"样本不足"。
  **反例** = `n` 等于循环次数 ⇒ 无此问题。执行侧 `qsh-test-run` §1 变量/介质条。
- **补丁确已编进镜像、症状却逐项不变 ⇒ 补丁对该假设无效，别重复同一补丁（G-I2CF-TARGET-0X33-ABSENT-PATCH-NOOP）**：
  形貌 = 失败集与补丁前**逐项相同**、失败断言逐条一致，补丁针对的"首笔被吞 / 残留状态"类机制未留下任何差异。
  **判据（双向）**：① 证补丁确已进镜像 —— 目标 `obj` 重编（mtime 晚于源）+ flash bin sha 变化；② 症状面
  （失败项、错误码、预热/重试后的计数）与补丁前**逐项比对完全一致**。两条同时成立 ⇒ 机制假设被排除，不是
  "补丁没编进去"、也不是"还差再多补一次"；错误码指向**目标器件无响应**（如 `-EIO`）而非首笔丢失时，回到
  接线 / 从机使能 / 外部器件侧复测。**反例** = 补丁后症状有任何一项改变（即使未全过）⇒ 机制部分成立，按新证据继续。
  实例 `KNOWN_ISSUES` #211。
- **双核一侧成片 FAIL、另一侧全 PASS ⇒ 先查测试侧共享状态污染，别当驱动回归（G-ITEST-PROBE-CORRUPTS-SHARED-PATTERN）**：
  形貌 = 新增的探针/隔离项本身双核 PASS，但其后所有**依赖同一共享缓冲/pattern**的项在一侧全 FAIL、另一侧全 PASS，
  失败集精确等于"依赖被改写字节"的项集合，且首个失败项紧跟在探针项的**链接/执行序**之后。典型成因 = 探针把
  读回值写回了 pattern 缓冲的首字节（各 read/write_read 项校验的正是该字节）。**判据** = 失败集与"依赖该共享
  字节的项"逐项重合 + 探针项在其之前执行；**处置** = 探针回填改走专用单字节缓冲，禁止复用共享 pattern 缓冲
  作控制/回读通道。生成侧 `qsh-test-gen` §1.6 第 5 条。

- **r90 mailbox bound 的 `no reply within … ms` + `rc=-112` 是设计内预期超时，不是饥饿（G-ITEST-R90-MAILBOX-BOUND-TIMEOUT-BY-DESIGN）**：
  `otbn_deleg/r90_rsa_mailbox_bound`（cpu2 client）**故意屏蔽自身 otbn_crypto 通道**，断言 RSA 调用必须在
  总线超时后放弃 ⇒ cpu2 日志的 `W: delegation: no reply within …` + `rc=-112 elapsed≈timeout` 是**预期行为**。
  做 ztest 优先级 / 饥饿类 A/B 时**不得**把这条、以及同形的 ECDSA t90 计为"饥饿症状"。
  判据 = 组名 + 源码注释"mask our own channel"；处置 = 先排除该期望项再比 A/B。

- **某路 TRNG 的 ones 稳定偏离 50% 是驱动/硬件路径问题，不是用例门限（G-TRNG0-APB-RO-BIASED）**：
  同一镜像另一路 TRNG 正常、该路 monobit 占比稳定偏离 50%（多次复跑一致）⇒ 归到该路驱动/硬件路径
  （如 APB RO 配置改动），**不是**"用例判据太严"。**判据** = 另一路正常 + 该路多次复跑值一致（非噪声）；
  **处置** = 查对应 `drivers/entropy` 改动、别放宽门限。详见 `KNOWN_ISSUES` #212。

- **各族 × 各状态的完整判定（冻结总表）见 `SPEC_REFERENCE` §6.2.4**——本节是分析视角速查，判定语义以总表为准（表外行为视为未定义）。

## 3. 串口不可用时的兜底通道：GDB 读内存取结果（dump_results.py）

> **用户裁定：批量路径已不走本通道** —— `run_all.py` / `run_test.py` 稳定优先、
> 只认串口 token（`SPEC_REFERENCE.md` §6.4.10）。本节保留为**调试 / 人工**手段（`dbg_run.py`
> 与手工读结果）；下文"回归脚本用它做兜底合并"的描述**不再适用于批量**（判定侧 mem 早已不算
> 证据，见 §2「批量必须靠 token」+ R8）。
>
> **⚠ 由此产生的报告形貌（G-TRI-2）**：批量报告里 `内存兜底: 不可用（未执行）`
> 与 `来源=missing` 是**预期形貌**（实测：09-21-1 有 0/50 个 case 标"不可用"，09-22-1 / 09-23-1
> 各 **29/50**），**不是采集故障** —— `missing` 只表示"该核**既无 token 也无 mem**"，
> **不是**"结果被采集链路弄丢"。**勿**据此去查串口/管道；判定中性见 §6.4.10
> （51-case 重放：取与不取 PASS/FAIL 相同）。见 KNOWN_ISSUES #114 / qsh-test-run §4.2。

固件把每项测试结果记账到公共模块 `common/test_results.{h,c}` 的全局数组
（`SPEC_REFERENCE.md` §6.1.5：`int8_t test_results[]` -1/0/1 + `char test_reasons[][96]`），
**链接地址=加载地址**，连 DebugServer 直接读内存即可，不依赖串口。

```bash
python dump_results.py --case case_pure_i3c_12m5               # 只读当前内存
python dump_results.py --case case_pure_i3c_12m5 --json        # JSON 输出（回归兜底用，`SPEC_REFERENCE.md` §6.4.3）
python dump_results.py --case case_pure_i3c_12m5 --run 35      # 先两遍烧录跑 35s 再读
python dump_results.py --case ... --raw                        # 打印 gdb 原始输出
```

要点（脚本已实现，勿手写 gdb 流程）：
- `riscv64-unknown-elf-nm` 解析 `test_results`/`test_reasons` 符号地址
  （两核 elf 各查一次，符号同名按 elf 区分核）
- gdb 会话：`target remote` + `interrupt` + `x/<count>db 0xaddr` → 对 FAIL 项
  `x/s` reason（地址 = 基址 + i*96）→ `detach` 干净退出
- 判定：**串口可用时仍以串口 ztest 输出为准**（§2）；内存结果用于串口被刷掉/
  无串口时的兜底与交叉验证。双核结果对照同 §2 判定标准。
- **`x/s` 读空 ≠ 没写**：`test_reasons` 是**字节数组**，`x/s` 遇首字节 `0` 即停
  ⇒ 读到空串不代表没写过；必须看**原始字节**（`x/<n>db`）再下结论。
- **★ 但"读空"更常见的成因是「读了一个没跑过的核」（更正，KNOWN_ISSUES #98 后半）**：
  在 cpu2 **没跑过**的会话里读它的 `.bss`，读到的就是**全 0（`.bss` 初值）或上一轮残留**。
  `case_switch_core` 的 `test_reasons[10]` 原始字节 `00×8` + `"hole_should_nack"` 一度被判为
  "写出后被部分/整体清零"；拿到 cpu2 调试手段（`qsh-debug` §6「cpu2 通道」）后复测**不可复现** ——
  逐字节 = `rstact_whole_should_nack`、无第三方清零 ⇒ **改判为观测口径可疑（读到了陈旧/未运行的
  cpu2 RAM）**。**纪律：读对侧核（cpu2）RAM 取结果前，先确认该核本轮真的跑过**（CTRL 串口有流量 /
  PC 不在 `__start`），否则"没跑"会被读成"被抹"。**碰过 1026 端口后尤其如此**（该访问本身把
  cpu2 留在 halted，见 `qsh-debug` §2.3 / §6；让 cpu2 真跑起来 / 1026 出现的**配方**（重启 DebugServer，软件动作、非物理操作，可自动化）亦见该 §6）。
- **例外：`i2c` 串口窗口内拿不到测试启动后的逐项输出** —— 根因已定位 =
  `dbg_run.py` capture 轮 gdb stdout 管道未排空（**采集工具缺陷**，该工程已修）；**未修的工程**
  仍以内存兜底为准、串口判 PASS/FAIL 不可用（KNOWN_ISSUES #97 / qsh-test-run §3）。
- 记账已自动化（glue 按 ztest stats 批量写入，`SPEC_REFERENCE.md` §6.1.5），**TEST_NAMES 必须按
  ztest_unit_test 链接序**（SORT_BY_NAME，`KNOWN_ISSUES.md` #27）与记账 idx 对齐——
  用 `nm --numeric-sort <elf> | grep _ztest_unit_test__` 核对，勿按源码序/plain
  nm 名字典序（尾下划线坑，数字在 '_' 之前）。
- `--json` 输出结构：`{"CTRL": {"<name>": "PASS|FAIL|NOT_RUN", ...},
  "TGT": {...}, "reasons": {"<name>": "..."}}`（单核工程只有 TGT）。
  回归脚本用它做**兜底合并**：串口缺失的项用内存值补，来源标 `mem`
  （`SPEC_REFERENCE.md` §6.4.3，规则见下）。

## 4. 报告生成（★ 归档到会话目录 reports/，`SPEC_REFERENCE.md` §6.4）

回归报告由 run_test.py 自动生成并归档（批量 = run_all.py，`SPEC_REFERENCE.md` §6.4.5），
agent 手工补报告时按同样规范：

> **实现落点（分层后）**：判定/渲染由公共 **L2 `common/process.py`** 产出，工程唯一接入点 =
> 模块级 `l2_spec()`（`ProcessSpec` 五钩子）；**本节是判定/渲染口径，实现在公共层**。改渲染/判定
> **不必上板** —— `python regression/replay.py --l2-direct` 离线重放即可（`FRAMEWORK_MAP.md` §1-§2 /
> `SPEC_REFERENCE.md` §6.4.8 / §6.4.10）。
>
> **★ 离线重放必加 `--l2-direct`（实测）**：不加则走工程 `main()`（含 DebugServer
> 前置检查）⇒ **不是离线、也不产出报告** —— DS 未起时每 case 白等自愈超时（实测 51.7s），
> 表现为「**跑很久、`tmp/replay/<会话>/` 是空的**」。机制见 `SPEC_REFERENCE.md` §6.4.8。
>
> ⚠️ **另注：加了 `--l2-direct` 也不等于"绝对不碰板子"** —— 隔离网**曾漏收
> `ensure_debugserver_alive`** ⇒ **PORTS_DICT 族（11 工程）**重放**会真探 1025 / 重启 DebugServer**。
> **✅ 已修**：改「枚举 + 自动收编」fail-closed 自检 `_assert_isolation_net()`（import 期即跑）。
> **但 `guard_demo` 自检 PASS 仍不代表无洞**（名单手写 7 条、不含该名）。见 `OPEN_ITEMS` **O-40** · `SPEC_REFERENCE` §6.4.7。

- **归档位置（会话目录）**：
  `810_driver_test/reports/<YYYY-MM-DD>-<idx>/<project>_<case>/<driver>_test_report.{md,json}`
  ——分配/写入一律走公共 `common/report_dir.py`（`allocate_session_dir` /
  `case_dir_for` / `update_summary`），禁止手工/脚本自算路径；一次批量会话
  内全部 case 共用同一会话目录（i3c 7 case 各自独立子文件夹）；单跑 case
  不带 `--session-dir` 自动分配新会话目录
- **Markdown 模板**（`SPEC_REFERENCE.md` §6.4.2）：表头含 `预期 | 实际(INFO) | 结果 | 来源 | reason`；
  **预期**列来自该工程 COVERAGE.md，**实际**列来自 INFO 约定行（`INFO <name>:
  k=v[,k=v]`），**来源**列 `token`（串口 ztest 输出）/`mem`（内存兜底）；
  双核工程的 `src` 是**跨核聚合**（任一核 mem ⇒ 该项 mem），**不得**据此判 case 级证据强度
  （case 级判据取逐核来源，见 §2 的「批量必须靠 token」条）
- **报告头 `执行标记` 可能恒 `UNKNOWN` —— 双核工程以 `核执行标记` 行为准（G-PERF-REPORT-EXECUTION-UNKNOWN）**：
  双核 `run_test.py` 的 `evaluate()` 只产 `ctrl_execution` / `tgt_execution`，不产 `execution`；
  若 `write_markdown_report()` 照单核模板传 `execution=result.get("execution","UNKNOWN")` ⇒ 报告头恒
  `- 执行标记: UNKNOWN`（实测 perf_test / app_iwdg_cpu2_test 共 9 份归档；单核工程该字段正常）。
  **真实完成状态在同报告下一行 `核执行标记: CTRL_EXECUTION=…, TGT_EXECUTION=…`**。
  判据：读双核报告先看该行；**不得**引用 UNKNOWN 断言"执行失败/截断"。渲染缺陷（未修）
  见 `OPEN_ITEMS` O-52；生成侧自查 `qsh-test-gen` §1.6 第 3 条。
- **JSON**：结构建议：
  ```json
  {
    "date": "2026-08-21 10:30", "board": "lsqsh_evb@2os",
    "case": "case_pure_i3c_12m5",
    "tests": [
      {"name": "daa_discovery", "ctrl": "PASS", "tgt": "PASS",
       "info": {"ctrl": "..."}, "src": "token", "reason": ""},
      {"name": "write_read_1", "ctrl": "FAIL", "tgt": "PASS",
       "reason": "rtc_test.c: 85: rtc_set_get_roundtrip: (g.tm_mday not equal to s.tm_mday)"}
    ],
    "execution": "SUCCESSFUL", "passed": 14, "ran": 15
  }
  ```
- 汇总行：`passed/ran` + `execution=SUCCESSFUL|FAILED`
- **summary.md 索引**（`SPEC_REFERENCE.md` §6.4.4）：只在会话目录最外层，**行粒度 = case**
  （key `<project>_<case>`），行格式 `| [<key>](<报告相对路径>) | <PASS|FAIL>
  | <passed>/<total> |`；按 key **替换**自己的行，不重复追加
  - **核"项数"以 `summary.md` 为准，不复数 `report.json`**：`passed/total` 的分母由各
    `run_test.py` 按**工程语义**写（SKIP / observe / guard / `run::timeout` 各有处理）—— 如 `spi_test`
    18/19 = 26 项里 7 项 SKIP 不计分母，直接数 json 会得 18/26；`mbox_invalid` 7/7 = 12 项里 3 项观测项不计、
    `app_iwdg` 18/19 含 1 项 `run::timeout`。`report.json` 只用于取**失败项名与 reason**。

### 4.1 失败归因报告 `failures/`（起**固定动作**）

**每轮回归跑完，凡有 FAIL case，必须在会话目录下产出 `failures/`，一个失败 case 一个文件。**
（用户 裁定；不是可选项。）

- **第一步：跑生成器（零判断、纯机械）**
  ```bash
  python 810_driver_test/common/failures_report.py --session reports/<会话>
  ```
  从 `summary.md` + 各 case 报告抽取已有信息（工程 / case / 执行标记 / 内存兜底 / 结果 /
  失败项名 / 来源 / 期望 / 实际 / 失败原因），生成 `failures/<driver>_<case>.md` 骨架。
  **默认不覆盖已存在文件**（agent 可能已填过），`--force` 才重写。单测：`python common/test_failures_report.py`。
  —— 确定性的活不重复让 LLM 做：骨架机械生成，agent 只做增量，成本降一个量级。
- **命名**：**驱动名打头** —— `dma_test`+`case_default` → `dma_test_default.md`；
  `i3c_dualcore_test`+`case_mixed_1m_6m25` → `i3c_dualcore_test_mixed_1m_6m25.md`。
- **agent 只补 `⚠️` 标记处**，两件事：① 报告里为 `-` 的**实测值**（去 `serial_CTRL.log` /
  `serial_TGT.log` 挖原文）；② **归因段**（驱动 / 用例 / 环境 / **无法判定**）。
- **取数纪律（最重要）**：任何"实际值"必须有 `文件:行号` 证据；**取不到就写「未采集到」，绝不臆造**。
  报告「实测(INFO)」列大量是 `-` —— 这里最容易顺手编数据。
- **两个特别提醒**：
  - `FAIL 0/0` / `未知` 的 case **没有失败项可列** ⇒ 先判"失败发生在 build / load / prime /
    capture 哪一步"，再判环境还是用例。**优先看报告头部的「内存兜底」字段**：写「哨兵未置位 /
    invalid」⇒ 固件没跑到 `tr_init`（挂在早期初始化），这本身就是一条定位线索，别只盯串口 0 行。
  - `执行标记` 不是 `SUCCESSFUL` 时，**可能是采集截断而非真实断言失败**，必须在归因里点明 ——
    否则会把"没测到"写成"测出来是错的"。
- **panic ≠ 断言失败；窗口内 panic 的项其 `PASS` 是假 PASS（★ G-DMA-INVALID-CHANNEL-CFG-PANIC）**：
  - **两种"断言"必须分开写**：`Assertion failed at <file>:<line> (<func>): <msg>` 是 **ztest 的
    `zassert`** = 测试判定结果（正常 FAIL 路径，可直接引用为 reason）；`ASSERTION FAIL [<expr>] @ <file>:<line>`
    是**内核 `__ASSERT`** = 固件/前置条件缺陷，`CONFIG_ASSERT=y` 下直接 `k_panic`。把后者写成
    "断言失败"会把"测试判错"与"整机被打断"混为一谈，修错方向（去改断言而没补 cfg/驱动前置条件）。
  - **`PASS` 不是结论**：panic 终止测试线程，`ztest_test_fail()` 从未被调用 ⇒ 逐项结果停在
    **初值 `PASS`**；panic 后 ztest 继续跑其余项、`PROJECT EXECUTION SUCCESSFUL` 照打。
    故**先扫窗口内有无 `ZEPHYR FATAL ERROR` / `ASSERTION FAIL [` / `mcause:`，再采信 `PASS`**。
  - **例外：破坏性探针的 FATAL 是预期路径，别当 panic 判 FAIL（`iopmp_probe`）**：
    cpu2 撞 IOPMP 拒绝区会打 `ZEPHYR FATAL ERROR 0: CPU exception` + `mcause: 5, Load access fault`
    + `not Halting system`，随后被探针自带的 3 s 看门狗复位。**只按"有 FATAL"扫会误报失败**。
    判据要三条同时成立：`not Halting system` + 其后本核新 boot（`reset_reason=9`）且对端打
    `… is back up` + 命令自身的裁决行（`IOPMP: cpu2 denied, cpu1 allowed -> PASS`）。
    ⚠ 第一条**单独没有判别力**（可恢复的 `Store/AMO access fault` 也打 `not Halting system`、
    且不复位），决定性的是后两条。缺任一条才按上一条规则判 FAIL。机制/正反例见
    `KNOWN_ISSUES` #152。同步健康检查脚本要把它白名单化，否则 `panic_lines=1` 会一直挂在那里。
    **双核组时代的组行 `INCOMPLETE 1/2` 同样按设计豁免**（target 被拒后 trap + WDT 复位、结果赶不上
    落地）：仍只看 cpu1 控制器行 + `cpu2 is back up` 判 PASS。**build106 起该组已改 cpu1 单核组**，
    实测 `PASS (1/1)` + `done -> PASS`；若日志仍打 1/2 ⇒ 该工程还是双核组形态（`KNOWN_ISSUES` #187）。
    **同族第二例**：cpu2 emmc 套件的 `mtval 0x4002200c` 可恢复 FATAL 亦属预期（判据见 §2 该条）。
  - **必须写覆盖损失**：panic 之前的步骤（尤其**正对照**）一旦中止，该项**本该验证的路径没执行**
    （实测：`dma_config(ch0)` 正对照即 panic ⇒ `ch99` 的通道越界守卫本轮根本没测）。报告不得写成
    "该项已测且通过"，也不得据此反推"该守卫没回归"。
  - **定级与归因**：用 `Current thread: 0x… (<name>)` 锁定被打断的项；再分 用例 / 驱动 / 环境 ——
    **历史轮次判 PASS、今天判 FAIL 时，先比判定口径（是否新收紧"窗口内 panic 判 FAIL"），再谈驱动回归**；
    另核该断言是否 HEAD 祖先（`git log -S '<assert expr>'`），避免把既有缺陷算进本轮提交。
  - **一核 panic 会让另一核的依赖项超时/缺项 —— 归因先扫对方串口**：
    某核 `ZEPHYR FATAL ERROR` / stack overflow 后不再应答 ⇒ **另一核**依赖它的项先暴露失败
    （实测 perf_test cpu2 主栈溢出 ⇒ cpu1 `roundtrip` 报 `echo timeout at seq 0`，1.018 s 超时）。
    "他核 FAIL + panic 核项全缺"这类形貌**不得按失败项所在核的驱动/回环排查**：先在**两核**日志里
    `grep -nE "ZEPHYR FATAL ERROR|Stack overflow|Kernel panic"`，命中的那一核才是根因侧；
    缺 token 的项是"从未执行"，不是"断言失败"。机制/实测 `KNOWN_ISSUES` #134。
  - **DMA 组 `1/7` 这类"首项挂 + 后续齐挂"先分成因，别记成 6 个回归（★ G-DMA-CHANNEL-CASCADE）**：
    一个用例失败会把通道留在非 IDLE 态 ⇒ 其后每一项都在 `dma_config` 的
    `channel N must be inactive to reconfigure, currently 3` 守卫处 `-EBUSY`
    （`dma_dw_common.c:191-197`；`3 = DW_DMA_ACTIVE`）。**只按首项定因**（如
    `status_intr = 0` + `post-stop transfer did not complete`），其余同通道项的失败算级联；
    `N/7` 的 FAIL 数不是回归项数。**反例**：各失败项 reason 互不相同、各自落在数据/参数断言 ⇒ 独立失败。
    定性只能靠 fresh boot 单独 `itest run <组>` 复测（实测同板另轮 `dma PASS (7/7)`、另一镜像 fresh boot
    单跑 3/3 PASS ⇒ 不逐次必现，未复现即 flaky 候选，不写"驱动回归"）。机制与判据 `KNOWN_ISSUES` #182。
  - **i3c 时序扫描字段（`critical_delay_ns` / `first_short_step`）先判单调性，再谈数值
    （★ G-ITEST-WDR-NONMONOTONIC）**：`critical_delay_ns` 是"**最后一个读满**
    档 × 50 ns"的 **max 折叠**（`i3c_controller_test.c` 的 `write_delay_read_16`：每次读满就覆盖
    `g_wdr16_critical_step`），不是"窗口下沿"；只有欠载集中在临界档之后的连续尾段时，两者才等价。
    **归因前先数分布**（欠载档数 / 首短档 / 末个读满档 / 扫描前半段是否欠载 / 孤立短档）：
    实测合并集 itest_all 两轮各 256 档中欠载 183 / 186 档，首短档 1 / 2，末读满档 253 / 255，前半段
    85、92 档 ⇒ **散布整段 = 间歇性欠载（总线/续发放），不是窗口平移**；此时 `critical` 的跨轮差
    （12750→12650 = 2 档、短档 186→183）属噪声，**不得写进 A/B 结论**。独立集 7 个基线 case 的
    两档间隔为 **4~19 档**、前半段欠载 0~12 档 ⇒ 那才是"窗口 + 抖动带"。机制/判据 `debug-knowledge` zephyr 域
    `scan-critical-value-is-max-fold-not-boundary.md`。

## 5. 回归差异对比

> **完整方法在 `ref-compare-diff.md`**（差异表生成 / 环境一致性前置 / 逐项归因 / 合并 XIP 集
> 逐轮轮换与多轮并集 / 归档拼轮与假 PASS 判据 / 多方案耗时对比）。**做「改前改后对比」「回归差异表」
> 「某 case 上轮 PASS 本轮 FAIL 的归因」「性能方案 A vs B」时必读。**
> 其它 skill 引用的「§5 第 N 条」编号**原样保留在该 ref 内**（按序号查）。
>
> 速记：先对齐环境（同 case、同 `--timeout`、无 DebugServer 残留）→ 再对齐归档窗口
> （H1/H2/H3）→ 才谈差异。失败项逐轮轮换的合并集**不能按单轮判回归**，须多轮取并集。
> **多方案耗时的解读另有前置**：本应相差一个已知昂贵项、两组却近乎相同（实测差 ÷ 预测差 < 1%）
> ⇒ 先证自变量进了被测调用（第 22 条），别解释成"算法等价"。
## 6. 问题定位辅助（token 之外的信号）

dbg_run.py SUMMARY 里过滤的关键行（驱动/固件汇总）：
- `SERRWARN` / `URUN` → 硬件 NACK/欠载，总线上没应答
- `write_len 0` → target 没收到写数据（协议/时序问题）
- `read actual N != 32` → controller 读长度不符
- `ready IBI timeout` → 就绪握手超时；**先看 `IBI received, N bytes` 的 N**（2 = 正常，收到的是
  `{BB,id}`；**4 = payload 长度不匹配**、与 target 侧状态无关），再决定往哪查（`KNOWN_ISSUES` #153
  三种形貌）。**别一律归成"target 中断/状态未就绪"**
- 测试 ~6.5s 停摆无 SUMMARY/DONE → 目标侧死窗或停摆，查 8ms 死窗文档
  （`tests/ZTEST_PANIC_LOG_8MS_DEADWINDOW.md`）

## 7. 坑沉淀要求

对比分析中发现的新模式（如新假 PASS 形式），往 `.claude/gotchas/INBOX.md`
追加一条；沉淀到 §2 + KNOWN_ISSUES 归 keeper。

## → 下一步（闭环链）

| 完成状态 | 下一个 skill | 触发条件 |
|---------|------------|---------|
| 分析完成 | ★ 坑沉淀入队 | 自动转（见 core `skill-orchestrator`「坑沉淀入队」） |
| 发现假 PASS 新模式 | qsh-test-compare §2 + KNOWN_ISSUES | 新模式 |
| 发现领域可复用调试法 | debug-knowledge §写入 | 非一次性、非纯环境坑 |

## 链路
> **输入**← `qsh-test-run` · **相关**→ `embedded-debug` · skill-orchestrator
