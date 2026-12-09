<!-- ref: 参考文件，非 skill 本体；由同目录 SKILL.md 按需引用。
     拆分自原 SKILL.md §4.2 单工程/单 case 回归，内容逐字保留。-->

# qsh-test-run §4.2 单工程/单 case 回归：边界与陷阱（完整正文）

> **定位**：承接 qsh-test-run §4.2 的采集窗口、新鲜度、归档完整性与判读边界。
> SKILL.md §4.2 保留命令与判据核心，每条给一行结论 + 本条编号。
> 命中下列词时按编号 Read 本文件：单工程回归 / 哨兵 / 源码 mtime / 红跑 /
> 复测覆盖 / 任务书 bin / 采集窗口下界 / 归档完整性 / H1 H2 / 判 BAD /
> 内存兜底 / mem_state / timeout 覆盖度 / 恢复性复位 / 单测项 case /
> case.conf / 聚合报告 / L1 策略 / **提前 done / 尾部 missing / 对端每项完成标记**。


## 第 1 条

  - **⚠ 烧录/启动窗口按"进度"判活，不用绝对秒数（更正）**：`proc_lines`
    仍在长 ⇒ 放行到 `case_timeout` 硬上限；**连续 20s 一点输出都没有**才判 `load_fail`。
    原"spawn 后 20s"是**绝对**窗口 ⇒ 把"烧录正常、只是慢"（CKLink 限速 41 KB/s，最大镜像
    实测 **17~50s**）误判成环境失败并 `abort_on_load_fail` 中止整批。反过来，该进度信号
    **依赖 drain 线程按 `\r`/`\n` 双向切分 + `os.read(fd)`**（gdb 的 `load` 进度是 `\r`
    原地刷新、不产生换行；只按行读则慢烧录期间 `proc_lines` 零增长 ⇒ 判据再准也看不见
    "它还在动"）。见 `SPEC_REFERENCE` §6.11.4 / `common/acquire.py::_LoadWatch`。

## 第 2 条

  - **⚠ 哨兵门仅验"符号存在"、不验"源码新鲜度"**：ELF 含哨兵但 build 目录
    mtime 早于源码 ⇒ **照旧被 `--skip-build` 复用** ⇒ 烧陈旧镜像 ⇒ **假 FAIL / 假 PASS 双向**
    （实测 `i3c_dualcore_test case_mixed_400k_6m25` 假 FAIL、`case_pure_i3c_6m25` 假 PASS）。
    动过固件源码后必须按该 case 自己的 build 目录重构建，**别信"含哨兵即新鲜"**
    （G-FAMFILL-1，`KNOWN_ISSUES.md` #88 姊妹形态）

## 第 3 条

  - **★ "红跑 / A-B 对照 / 修复前后对比"类任务：结论可解读性由「产物 mtime vs 被测源码 mtime」决定，不由任务书的"这是红跑"决定（G-REDRUN-1）**：任务进行中源码可能被**外部改动**、而构建在其后 ⇒ **构建已含修复、红跑证据失效**（实测 `aes_alt.c` 14:38 被改、obj 14:39 / elf 14:39 ⇒ 5 项实测全 PASS，"预期硬件侧失败"的前提被中途证伪）。**判据（可判定勿猜）**：逐 case 比 `build/.../<源文件>.obj` mtime 与源文件 mtime —— obj 早于源 = 修复前（红跑有效）；晚于源 = 修复后（**是修复验证、不是红跑**）。**纪律**：这类任务第一步先固化「产物 mtime vs 源 mtime」表并写进报告；前提被证伪时**如实标注，不得替任务书"解释成通过"**。（与 #88 / G-FAMFILL-1「build 目录 vs 源」同族，本条是**「编译期源码 vs 产物」**，场景 = 红跑前提失效。）

## 第 4 条

  - **★ "已定稿 / 已确认"≠"可编译 / 可测"：接手"定稿"源码先做廉价编译校验，且被测源可能在任务窗口内被并发修改（G-DEADFILE-COMPILE-FALSE）**：任务书称被测源 `modules/crypto/mbedtls/library/aes_alt.c`「已定稿」，但**接手那一刻该文件含 C 语法错误**（`:41` `if (ctx == NUL L)`，`NULL` 误写成 `NUL L`）——**根本编译不过**（`NUL` 未声明 + 相邻两 token 非法）；且会话进行中该文件被**外部再次修改**（`size 24434→24433` = 去掉那个多余空格）改后方才可编。**两条纪律**：① **"已定稿 / 已确认"只声明文件状态、不保证可编译** —— 接手"定稿"源码后**先跑一次廉价编译校验**，别把任务书的"已定稿"当成"能跑"；② **被测源可能在任务窗口内被并发修改** ⇒ 跑批**前后各记一次源 md5**并钉进报告，否则"测的是哪一版"不可追溯（本次 `128396c98b894df14334d13ccec10d40` 前后一致 = 未漂移）。**与 G-REDRUN-1 恰成反方向**：G-REDRUN-1 / #88 防"测到**旧产物**"（产物 vs 源），本条防"**源本身是坏的 / 在动**"（源 vs 任务书前提）—— 二者同属"任务书前提须标为假设"的源码级实例。

## 第 5 条

  - **★ 任务书给的"最终/验收回归镜像"可能早于它自己的源码 ⇒ 镜像不含要求验证的特性（G-ITEST-TASK-BIN-STALE）**：
    实测任务书指定的 `itest_sys_cpu1` 产物是 19:04 构建，而 `core/itest_run.c` 19:34 才加入
    `ran 0 suites -> NOT COVERED`（`itest_shell.c` 19:36）⇒ 直接烧给定 bin 等于验一个**不存在的特性**；
    `grep -a "NOT COVERED" <elf>` 为 **0 命中** 即坐实。**判据不看 md5、也不只看 mtime**：
    ① 比「产物 mtime vs 被测源 mtime」；② 对任务要求验证的**关键特性字符串**直接
    `grep -a` 镜像（源码有、镜像 0 命中 = 不含该特性）。**处置**：用当前源码**同路径重建**
    （不改代码），记录新旧 md5（本次 `8033da0d…`→`6e08c210…`），并在报告注明
    "任务书给定 bin 已作废、结论只对重建后的 md5 负责"。跑"最终/验收回归"前先做这两步；
    证据 `integrated/build/run9/RESULTS.md` §1（原给定 bin 已被同路径重建覆盖，判据记录见该档案；
    重建产物 `6e08c210…` 复验 `grep -a "NOT COVERED"` = 1 命中）。

## 第 6 条

  - **★ 任务书给的产物路径未必是 `run_test.py` 加载的那一份（G-ITEST-TASKBIN-ELF-MD5-DRIFT）**：
    实测（单核 `otbn_test case_default`）任务书给 `build/target/zephyr/zephyr.elf`，而实际加载的是
    `build/zephyr/zephyr.elf`（§2 的 `build_subdir` 规则）⇒ 拿"给定路径那个 ELF 的 md5"与重建后比值会
    对不上：`-p always` 删掉整个 `build/`（含 `target/` 子树）后按 `build/` 布局重编，**BIN 逐字节不变**
    （`52f129e7be…`）、ELF md5 变（`81c7189390…`）、`nm -n` 的 52 个 `z_ztest_unit_test__*` 地址序与
    `TEST_NAMES` 逐项一致。⇒ 任务书的"构建产物 md5 保持不变"只对 **BIN/可加载段**成立；**镜像一致性
    判据 = BIN md5 + 符号表**，ELF md5 不作判据（机制 `debug-knowledge` common 域
    `elf-md5-moved-by-dwarf-lineno.md`，检查项 `qsh-test-validate` §1.10aa）。
    证据 `otbn_test-merged-run-image_md5.txt（本地诊断日志，已清理）`、`当轮归档（未入库）`。

## 第 7 条

  - **⚠ shell 侧新鲜度门 `warn_if_build_stale()` 的"超时跳过"须用 `|| rc=$?` 接住（G-O24-1）**：
    脚本开 `set -e`（各 `test.sh` 顶部 / `scripts/test_common.sh:32`）时，"仅赋值 + 末位命令替换"的简单命令
    **取命令替换的退出码** ⇒ `raw="$(timeout … find …)"` 在 `find` 超时（`timeout` rc=124）时**赋值那一步**
    就终止整条 `test.sh`（实测 rc=124、`[WARN]…已跳过` 打不出、`rc=124` 分支不可达），而非注释声称的"跳过"。
    **判据**：凡 `var=$(外部命令)` 后跟 `$?` 判断的代码，在带 `set -e` 的脚本里都要复核；修法 =
    `if ! raw="$(cmd)"; then …` 或 `raw="$(cmd)" || rc=$?`。通法见 `debug-knowledge` common 域
    `set-e-swallows-command-substitution-rc.md`（`KNOWN_ISSUES.md` #107）。

## 第 8 条

  - **⚠ 验证"某条采集路径"必须按它属于哪个 L1 策略选 case，别按"单核/双核"选（G-O24-2）**：
    shell 侧加载段 `load_and_run` / `load_and_run_single` **只被 `single_cap` 的 9 个工程**
    （`adc_temper / dma / emmc / eth / flash / iopmp / pwm / qspi_flash / wdt`）经 `test.sh -r` 的
    `AGENT_RUN` 分支调用；`trng_test` / `rtc_ls_test`（及 mbedtls/otbn 等）走 `ports_dict`（**Python 直驱
    gdb**）⇒ **根本不经过该路径**，选错对象 = 冒烟跑了寂寞、改坏了也测不出来。另：各 `test.sh` 的
    `SKIP_LOAD` 守卫形态不统一 —— `single_cap` 9 工程与 mbedtls 属 `if [ "${AUTO_GDB}" != "y" ]`
    （**只判 AUTO_GDB**），而 `i2c` / `i3c_dualcore` / `i3c_i2c_switch` 写 `… && [ "${AGENT_RUN}" != "y" ]`；
    前者靠 agent 分支**绕过**守卫（agent 分支独立调 `load_and_run*`、不经 `SKIP_LOAD`）才没出事
    ⇒ **改守卫或 agent 分支时按 L1 策略核，别照抄**。

## 第 9 条

  - **⚠ 想从 run 日志核"shell 侧加载段的行为"，必须选 `single_cap` 工程（G-O24-3）**：
    `common/acquire.py::_spawn_test_sh` 分两式 —— `style="z"`（`single_cap` 9 工程）**逐行回声** `test.sh`
    的 stdout（加载横幅落日志）；`style="d3"`（i3c 双核）**不回声**（`proc_lines` 只进内存列表，仅
    `load_fail` 诊断尾部才打印）⇒ i3c 的 `logs/serial_*.log` 里**看不到** `Loading images into RAM via GDB...`。
    核 i3c 加载段只能靠"有没有 20s 静默被判 `load_fail`"间接推断（详见 qsh-test-compare §1）。

## 第 10 条

  - **批量路径不自动抓 `$pc` 快照（用户裁定，G-PCSNAP-1）**：批量（`run_all.py` /
    `run_test.py`）**不为单个 case 的失败额外花时间与调试风险去自动定位**（见 `SPEC_REFERENCE`
    §6.4.10）；`common/acquire.py::capture_pc_snapshot()` **已不在批量路径调用**（**设计上不做，
    不是修顺序**），函数本体保留供**人工 / 调试**按需调用（实操见 `qsh-debug` §6）。DS 1025
    单端口单客户端（旧 gdb 未退出时新连接即报 `Remote communication error … No stack.`）是
    该裁定的论据之一。

## 第 11 条

  - **★ 编程式复用会话目录要 patch「定义模块」（G-RUN-1）**：`run_all._run_all` 内部写的是
    `from report_dir import allocate_session_dir`（**函数内 import**，调用时按模块属性解析）⇒
    只 patch `run_all.allocate_session_dir` **不生效**、会另建新会话目录（实测落到 `-3`）。
    复用同一会话目录须 patch **`report_dir.allocate_session_dir`**（招式见 `debug-knowledge`
    common 域 `python-from-import-patch-target.md`）。

## 第 12 条

  - **★ 验证 / 对比类任务：先取证、再复测（G-P2V-2）**：`--session-dir` 指向**既有会话**时，
    **同名 case 目录按"复测覆盖"规则被原地替换** ⇒ 若先跑复测再读基线，**"修复前"基线在取证那一刻就被覆盖**
    （实测 emmc / qspi_flash / spif 三例；`reports/` **未纳入 git、覆盖后不可回溯**）。**纪律**：任务的第一步是
    把**基线锚点值读出并抄录**（必要时先把基线目录改名备份），**再**跑复测；否则只能退而引用任务书给定值
    或同目录的 `*rootcause.md`，且报告里**必须注明"before 值非本轮取证"**（诚实标注，别让复用值冒充实测）。

## 第 13 条

  - **⚠ 诊断陷阱（G-TRI-2）**：批量报告里的 `内存兜底: 不可用（未执行）` +
    `来源=missing` 是上面这条裁定的**预期形貌**（实测：09-21-1 有 0/50 个 case 标"不可用"，
    09-22-1 / 09-23-1 各 **29/50**），**不是采集故障** —— `missing` 只表示"该核**既无 token 也无 mem**"，
    **勿**当"结果被采集链路弄丢"去查串口/管道。判定中性见 §6.4.10（51-case 重放：取与不取
    PASS/FAIL 相同）。见 KNOWN_ISSUES #114 / qsh-test-compare §3。

## 第 14 条

- **`mem_state` 要读要写**：兜底 payload 带 `mem_state` 三态 ——
  `no_sentinel_symbol` = **旧构建，先重建再跑**（复跑无意义）/ `invalid` = 未跑到
  `tr_init`，内存不可信 / `ok`。非 `ok` 时兜底对该核 fail-closed；状态与原因必须
  进控制台 + `.md` + `.json`（判据见 SPEC_REFERENCE §6.2.2）

## 第 15 条

- **`--timeout` 决定覆盖度**（★ KNOWN_ISSUES #63）：太小会把尾部项目按超时截断成
  `NOT_RUN`（慢速工程 rtc_ls/mbedtls 尤甚）。跨轮对比**必须同一 timeout**，
  否则"上次 PASS 这次 FAIL"可能只是超时掩盖的潜伏项首次执行，**不是回归**
  （判据/差异表规范见 qsh-test-compare §5）

## 第 16 条

- **会话中做过恢复性复位 ⇒ 跑 peer 相关组前必须重烧两 bin（G-ITEST-ERASE-ONLY-RESET-BREAKS-PEER）**：
  `--erase-only --erase 3 --reset-and-run`（或 GDB `reset`+`continue`）能让 cpu1 重新起来，但 cpu2
  只"起了个头"（banner + `i3c target dispatcher started`）而**不消费 mbox** ⇒ `i3c_controller` 0/35
  （`Target 0x32 not found`）、pinmux `peer refused I2C mode` + `fifo full, channel: 9`、
  `itest peer otbn` `rc=-28`；同一镜像**全片擦除 + 重烧两 bin** 后 35/35、1/1、7/7。
  ⇒ 做过任何恢复性复位后，peer 组结果**只作废、不解释**（重烧再跑）；判"这套回归失败"前先排除这条。
  归因侧 `qsh-test-compare` §5 第 14 条；复位命令本身见 `qsh-debug/ref-flash-variants.md` §2。

## 第 17 条

- **多 case 批量运行会误判"单测项 case"——已修复（G-RUNTEST-MULTICASE-ITEMSET）**：
  曾有 `run_test.py`（`otbn_delegation_test`）在 **多 case**（`len(cases)!=1`）时对**所有** case 用默认
  `TEST_NAMES`、**忽略 `TEST_NAMES_BY_CASE`** ⇒ 单测项 case（`case_throughput`/`case_seq_soak` 各 1 项）
  或项数异常 case（25 项）被按 24 项判 ⇒ **假 FAIL**（串口双核各 `PASS` + `PROJECT EXECUTION
  SUCCESSFUL`，报告却逐项 MISSING）。**已修（2026-10-13）**：把"按 case 取表"下沉到 `l2_spec()._judge`
  （`TEST_NAMES_BY_CASE.get(ci.case, TEST_NAMES)`），**单跑与批量走同一路径**，离线重放
  （`regression/replay.py`）同样受益。**验证**：批量（一个 spec 判全部 case）与逐 case 单跑结论逐项一致；
  反例（篡改某一项结果）批量仍 FAIL（未放宽校验）。⇒ **判据**：批量报告里某**项数异常 / 单测项** case
  **全项 MISSING**，若**仍**出现，先核该 `run_test.py` 是否已含此修复（旧版才需逐 case 单跑
  `--case <name>` 兜底）；错误聚合行 `<工程>_all_cases` 仍不得进 summary、须剔除。
  见 KNOWN_ISSUES #60 增补。

## 第 18 条

- **★ 自带 conf 的 case：工程级 `build_conf` 漏配 ⇒ 该 case 全项 MISSING 假 FAIL（G-I2CF-CASE-CONF-BUILD-CONF）**：
  `run_test.py` 的 `AcquireSpec.build_conf` 是**工程级**开关 —— `True` 时公共 `acquire.py::west_build`
  给**每个** case 拼 `-DCONF_FILE=<src>/prj.conf;<case>/case.conf`（文件名**写死 `case.conf`**）。工程原
  `build_conf=False`、后加了"自带专属 conf"的 case 却**没改这一处** ⇒ 新 case 走 `run_test.py`/`run_all.py`
  时**只按 `prj.conf` 构建**（开关 conf 进不了 `.config`、专属用例不编入）⇒ **全项 MISSING 假 FAIL**
  （`test.sh` 手工路径正常，故只在"回归时"暴露）。**修法**：`build_conf` 按 case **动态取** ——
  `(tests_dir / case / "case.conf").exists()`（实例 `projects/i2cf_test/tests/run_test.py:360`；i2cf 9 case
  中仅 2 个带 conf，故必须动态；**全 case 有 conf** 才可用常量 `True`，如 mbedtls_test 11/11）。
  **判据**：新增带 conf 的 case 后回归出现**全项 MISSING**、且该 case 的 `build/<case>/.config` 里看不到
  该 case 专属开关 ⇒ 先查 `build_conf` 与 conf 命名。生成侧规则 qsh-test-gen §2 / 检查项 qsh-test-validate §1.10z。

## 第 19 条

- **★ `run_test.py` 不带 `--case`（一次跑该工程全部 case）只写聚合报告、不产 per-case 报告（G-RUNTEST-AGGREGATE-ONLY）**：
  此时只写**聚合报告** `reports/<会话>/<工程>_all_cases/`，**不产** `<工程>_<case>/` ⇒ 表现为：跑完整套后
  `summary.md` 里**该工程各行仍是上一轮的旧结论**（本轮实测旧行是"FAIL 3/24… 服务端 panic"），
  **只有聚合行 `_all_cases` 是新的** ⇒ **差点据此误判**。**`run_all.py` 是逐 case 调 `run_test.py --case <name>`**
  才产 per-case 报告与正确的 summary 行。**判据**：`ls -la reports/<会话>/<工程>_<case>/` 里 `*_report.json`
  的 **mtime 早于本轮**（而 `serial_*.log` 是新的）⇒ 报告**没被本轮覆写、别拿它下结论**。
  **修法**：逐 `--case <name>` 重跑一遍（可加 `--skip-build`，前提是刚全量重建过）；并把聚合行
  `<工程>_all_cases` 从 `summary.md` **剔除**（不得进 summary）。实例 `当轮归档（未入库）`（第三轮）。

## 第 20 条

- **★ 采集窗口的"下界"由 `clear()` 与采集线程的竞态决定，不是用例时长（KNOWN_ISSUES #117）**：
  凡走**两遍烧录**（prime 轮 → `cap.clear()` → capture 轮，如 `acquire.iwdg()`）的工程，窗口过短时
  **prime 轮的收尾行会在 `clear()` 之后才到达** ⇒ 混进本轮归档；更糟时本轮 capture **只跑了头几项**
  就结束，报告却拿 **prime 轮的完整残片**拼出 `PASS (n/n)` —— **被判定的是 prime 轮，这是静默假 PASS**。
  实测（`app_iwdg_cpu2_test`）：下界 **11s**（10s 坏、11s 干净，各两轮复现），取 **30s** 留 ~3 倍裕量。
  **★ 关键：判定对退化完全不敏感** —— `--case-timeout` 从 120s 压到 8s，三个 case 的**逐项结果一字
  未变**（全 PASS）⇒ **"与基线逐项一致"抓不到它，唯一手段是查归档完整性**（见下条）。又因它是竞态、
  **贴边界取值不可靠** ⇒ 取"实测下界的数倍"，别取临界值。

## 第 21 条

- **★ 归档完整性三判据（每核独立；窗口/拼接类问题的唯一探测器）**：要求归档是
  「**一次、完整、从头到尾**」的运行 —— **H1 头部完整**：第一条 ztest 信号行必须是 `ZT_BOOT`
  （其前若出现 `START/PASS/FAIL/SKIP/INFO` 行 = "尾片段"）；**H2 唯一性**：`ZT_BOOT <CORE>` /
  `Running TESTSUITE` / `PROJECT EXECUTION` 各**恰好 1 次**（>1 = 夹带了上一轮残留）；
  **H3 尾部完整**：最后一条非空行必须是 `PROJECT EXECUTION SUCCESSFUL`（否则窗口到点把收尾截断了）。
  判据脚本 `scripts/check_archive.py`（迁出 `tmp/`；已正反对既有样本自测）。**归档判 BAD ⇒ 该轮证据不可信**
  （可能整段来自上一轮残片），**先修窗口重跑、再判**，勿采信该结果（KNOWN_ISSUES #117）。

## 第 22 条

  - **★ H1/H2 对「多套件 / D2」工程有口径误报，先分清再判（G-ARCH-H2-1 / G-ARCH-H1-1）**：
    **H2 误报** —— 一个核跑**多个不同 suite** 时 `Running TESTSUITE` 本就有多条（实测 mbedtls 6 / otbn 4 /
    qspi 3）；**D2 token 型**工程按自定前缀文法、**没有** `Running TESTSUITE` 行（实测 mbox 0 次）⇒ 两者
    都令 H2「恰 1 次」恒命中、报 `ARCHIVE: BAD`。**H1 误报** —— "头污染"：`clear()` 与采集线程竞态使
    **上一轮 `INFO` 行**漏进归档头部（实测 `otbn_delegation_test case_throughput` 头 3 行是 prime 轮
    `INFO bench:`），其后 capture 轮**完整** ⇒ H1 报"尾片段"但**判定无误、非假 PASS**。**判读顺序**：
    先确认 capture 轮完整（ZT_BOOT→suite→SUCCESSFUL），再决定是否按退化处理；`ARCHIVE: BAD` 前先分成因
    （内容退化 vs 口径误报）。**修法方向**：H2 改「不同 suite 名去重后 ≥1」、D2 工程不按 ztest D1 文法核
    （KNOWN_ISSUES #117 增补 3）。

## 第 23 条

- **★ 判 BAD 先分清两类成因：内容退化 vs 口径误报（G-O35-1）**：应核**几口**由
  **工程核数**决定，不是固定两口 —— `projects/<工程>/` 下 `cpu*` 子目录数 **1 = 单核**（case 目录
  **只有** `serial_TGT.log`；cpu1=target）、**2 = 双核**（两口齐全）。**`scripts/check_archive.py`
  已按工程自动判定**（修）：单核只核 TGT、不再报 BAD；解析不出工程时退回"按实际存在的
  日志枚举"并打 `[NOTE]`；**零日志 fail-closed**（`[ERR]` + rc=2，不再静默判 `COMPLETE`）。**历史坑
  （旧版写死两口 ⇒ 单核恒 `[CTRL] MISSING` / `ARCHIVE: BAD`）已修**；但"**判 BAD 先分成因**"这个
  动作**仍要做** —— **口径误报还有存量**：该脚本按 ztest **原生 D1 文法**核，**D2 token 型工程**
  （自定前缀文法，见 `qsh-test-compare` §1）仍会一律报 BAD（实例 `i3c-b1b2-experiment.md` §6），
  须按本工程文法人工核（KNOWN_ISSUES #117 增补段）。
  **★ 退出码四分（定案；判断"是否真判到 BAD"只看码）**：`0 = COMPLETE` · `1 = BAD` ·
  `2 = 用法 / 零证据`（`[ERR]`）· **`3 = 内部错误`**（stderr 打 `[ERR] 内部错误（非判定结果）`）。
  **3 刻意避开 1** —— 原先脚本崩溃（Python 未捕获异常**默认退 1**）会与"**真判到 BAD**"**同码**，
  仅看退出码不可区分，这是真正会误导人的地方；现由 `__main__` 的 `try/except BaseException` 兜住并退 3。
  **判据：见 `rc=3` 一律视作"没判"**，不得采信、不得当日归档结论用。
  **★ 编码（已修）**：脚本已 `sys.stdout.reconfigure(encoding="utf-8", errors="replace")`
  ⇒ **重定向 / 管道 / 被捕获**（`gbk/cp936` 通道）下不再抛 `UnicodeEncodeError`，**无需**手工设
  `PYTHONIOENCODING`（该坑与 KNOWN_ISSUES **#91** 同族；历史现象留痕于 #117 增补段）。

## 第 24 条

  - **★ 但 `dbg_run.py` 顶部**无** `reconfigure`（与 `check_archive.py` 不同，G-R9ENC-1）**：
    非 tty（`gbk/cp936`）通道下，只要**参与判定**的项其 reason 含非 ASCII 符号就抛 `UnicodeEncodeError`
    ⇒ **SUMMARY 摘要循环中断、其后的 `--raw` 段整个不打印**（采集到的原始串口行随之丢失）。
    **状态 = 部分修复**：原始触发（R9 理由串全角 `⇒` U+21D2）已改 `=>`、不再复现（离线复算 gbk 下各项仍判
    FAIL、与归档逐字相同，仅箭头变）；**兜底缺口未修**（`dbg_run.py` 仍无 reconfigure ⇒ 非 tty 下凡非 ASCII
    仍会崩）。**处置**：跑前 `PYTHONIOENCODING=utf-8`（或给 23 份 `dbg_run.py` 补 reconfigure —— 模板统一项）。
    **判据**：`dbg_run.py` 顶部只 `import`、无 `reconfigure` ⇒ 遇此崩溃先怀疑通道编码，别当"脚本坏"。见 `OPEN_ITEMS` O-47 · KNOWN_ISSUES #91。

## 第 25 条

  - **★ 双核：对端每项都打完成标记时，"本核项内 ≥10 s 间隔 + 任一侧有标记"会提前判 `done`，尾部各项成 `missing`（G-I2C-PERITEM-DONE-EARLY）**：
    `run_case_dual` 的 `_has_completion_marker()`（`acquire.py:1536-1540`）是 **CTRL/TGT 两侧 OR**，
    静默判据（`:1658-1661`）只要求两侧累计 ≥10 s 无新字节（`IDLE_S`）且该函数为真 ⇒ `outcome="done"`。
    `i2c` 的 TGT 每项是独立 ztest 套件、**每项结束出一条 `PROJECT EXECUTION …`**（完整轮实测 23 条 = 23 项）
    ⇒ 首项之后标记恒真，CTRL 任何一处项内 ≥10 s 间隔都会收窗。
    **标记来源不是 ztest `end_report()`**（该核 `test_main` 不返回、`end_report` 不可达，见 §5）：
    主核把汇总发送注册在 `ZTEST_SUITE` 第 5 参 **`after`（每用例）**而非 `teardown`，
    每项发 `CMD_PRINT_SUMMARY` ⇒ 从核 `rlog_emit_done()` 的 DONE 文本被中继打印成该行；
    verdict 取累计 `any_fail`，首项失败后其余项即使 PASS 也打 `FAILED`（#178 根因段）。
    **实测**：`case_pure_i2c_100k` CTRL 停在 `START - read_32`，其后 14 项判 `missing`；复测跑满 23 项。
    **判据**：报告尾部连续 `missing` 无 reason + CTRL 末条非空行是 `START - <item>` + 脚本 `finished … (done)`
    且 elapsed < `case_timeout` + TGT 的 `PROJECT EXECUTION` 条数 > 1（四条同时成立才命中）。
    **反例**：elapsed≈`case_timeout` 是普通窗口到点（`timeout`）；对端只有 1 条标记时不会从首项恒真，
    但**对端先结束、本核随后仍有 ≥10 s 项内间隔时仍可能被截断** ⇒ 仍以②③为准。
    **判读**：`missing` 尾部 ≠ 固件挂死，是证据被收窗切断；先复测再归因。机制/边界见 `KNOWN_ISSUES` **#178**，
    归因侧 `qsh-test-compare` §2 反例三。
