<!-- ref: 参考文件，非 skill 本体；由同目录 SKILL.md 按需引用。
     拆分自原 SKILL.md §1.6 第 1–11 条，内容逐字保留。-->

# qsh-test-gen §1.6 覆盖矩阵 / 预期数据 / 回归脚本（完整正文）

> **定位**：承接 SKILL.md §1.6 第 1–11 条。分层现状（L1 acquire / L2 process）与判据三问等完整内容。

> **★ 分层现状（起；写 run_test.py 前先读 `FRAMEWORK_MAP.md` §1）**：采集/处理已从各
> `run_test.py` 提到公共层 —— **L1 `common/acquire.py`**（唯一碰板子；`AcquireSpec` 家族 **5 个采集策略**，
> 「按工程形态选哪个」见 `SPEC_REFERENCE.md` §6.4.10 策略表）+ **L2 `common/process.py`**（纯离线；
> 工程唯一接入点 = 模块级 **`l2_spec()` → `ProcessSpec`**，含 `judge`/`console`/`render_md`/`render_json`/
> `summary` **五钩子**）。**新工程 = 薄壳**：选一个采集策略 + 写 `l2_spec()`，**不再**在工程内自实现
> 采集/解析/渲染（"每份 `run_test.py` 自己实现"的旧世界已结束）。契约与"改哪层验什么"见
> §6.4.8 / §6.4.9 / §6.4.10。

1. **COVERAGE.md**：对着被测驱动源码逐路径列测试项（每个条件分支至少一个
   测试触及），按 `SPEC_REFERENCE.md` §6.5.3 模板填：`测试项 / 驱动路径 / 维度 / 预期数据 / 预期来源 /
   状态`。维度从 `SPEC_REFERENCE.md` §6.5.1 清单选（功能通路/边界长度/异常参数/统计性质/并发/
   中断时序/复位掉电）。**不得拍脑袋**：先读驱动源码（`zephyr/drivers/` 对应
   `.c`），把分支点抄进矩阵再设计用例。
   **边界用例的常量必须有实测来源**：驱动掩码/数据手册，或（两者与实机不符时）
   寄存器**写-回读实测上限**——凭"看起来安全"拍的值会在硬件量程处静默截断
   （debug-knowledge mcu 域"寄存器位域以实测为准"）。
   **缩容 / 缩短超时 / 加兜底钩子 ≠ 修复**：根因未解时大小两个值同因同果，
   兜底钩子在前置条件不满足时还会空转，见 qsh-test-validate §1.9h。
   **预期数据列里的竖线必须转义**：COVERAGE.md 单元格内容出现**裸竖线**（绝对值差式如 `z = |V−2nπ|/…`、"或"写法如 `` `a|b` ``）会让该行**多切出一列**，整张表被撕坏、下游解析把一行撕成两半（实测值跑到期望列）。写成转义形式（反斜杠 + 竖线），或改写为等值表达式（如 `abs(V−2nπ)`）。`judge.coverage_expected()` 已按尾两列锚定回拼容错、报告不受影响，但**源文件仍坏**⇒ 校验侧判 FAIL（qsh-test-validate §1.10t）。
   **已知会污染实机寄存器的驱动入口不得用**：读源码时顺带确认入口安全性——如 pfr_tpm 的
   `spif_add_cmd*` 命中"命令已在固定表"分支会用过期索引**表外野写**，改用 `spif_add_general_cmd`
   并以 `spif_cmd_in_fixed_table()` 显式断言命令不在固定表内；用这类入口，断言成功也**不代表行为正确**，
   反而污染实机寄存器（KNOWN_ISSUES #78）。
   另：读源码时同步确认**器件运行态** —— 裸 `spi_nor_op` 类用例必须适配 `spi-ctrl-caps-mask`
   （**disable 掩码**，bit18 关 4-4-4）+ 容量决定的 4 字节地址，且**必须断言回读内容**
   （只断 `ret == 0` 是假 PASS）。见 KNOWN_ISSUES #84。
   **COVERAGE.md 末尾必带 `## 独立预期（机器可读）` 段（expect 围栏）**：逐项登记
   **不由被测代码算出**的独立断言，无确定预期的项显式 `!none` + 理由。文法 / op 表 / 三档来源标签 /
   两条纪律见 `SPEC_REFERENCE.md` **§6.5.6**；生成后跑 `python common/expect_check.py --case <工程>:<case>`
   （或 `--audit`）自检。**只有能落到单个标量的预期才登记断言**，多判据合取 / 非标量一律 `!none` —— 不得"编预期"。
2. **expected/**：确定性测试（通信数据/状态字/加密向量）生成预期数据文件，
   固件 include 后逐字节比对：
   - 加密类 → 抽 NIST/官方测试向量生成 `expected/nist_vectors.h`
   - 通信类 → 固定 pattern + 状态字（预期字节序列/寄存器值）放 expected/
   - 生成脚本随工程保留（如 `tests/scripts/gen_vectors.py`），保证可复现
3. **run_test.py** 必须实现（**薄壳**：采集走 `acquire.py`、处理走 `process.py`，下面列的是它必须满足的输出契约；样板见任一已迁移工程）：
   - **解析层用公共 `common/ztest_report.py` `parse_ztest`**（勿自写解析器），
     判定按 `SPEC_REFERENCE.md` §6.2：单核 = 全项 `PASS - <name>` + `PROJECT EXECUTION
     SUCCESSFUL`；双核 = 同名项双核 PASS + 两核 SUCCESSFUL
     （例外：i3c 工程 TGT 侧无 PROJECT EXECUTION，判定 = CTRL SUCCESSFUL
     且 TGT≠FAILED，见 `SPEC_REFERENCE.md` §6.2 双核例外）
   - **`SPEC_REFERENCE.md` §6.2.3 批量回归判据**：两遍烧录（prime 判"任何 ztest 输出"、pass-2 判
     ZT_BOOT）、20s 无 ZT_BOOT=环境问题中止、BOOT 后 10s 静默 + 完成标记
     （任一核 `PROJECT EXECUTION ...`）= 结束提前杀、串口实时采集、
     行解析 `re.search()` 不锚点、每 case 前后 DebugServer 自愈（`KNOWN_ISSUES.md` #17）、
     构建全量 case 后回归（`KNOWN_ISSUES.md` #18）
   - **归档用公共 `common/report_dir.py`**（`allocate_session_dir` /
     `case_dir_for` / `update_summary`，禁止自算路径）：报告写到会话目录
     `reports/<YYYY-MM-DD>-<idx>/<project>_<case>/<driver>_test_report.{md,json}`
   - **归档必须同时写 `.md` + `.json`**（样板 = 已迁移工程的
     `write_markdown_report()` + json writer；`.md` 用 items[] 渲染、
     `.json` 为机器可读源）；**漏写 .md 属模板缺陷**，summary.md 会把
     该 case 链到 .json、偏离 §6.4.1
   - summary.md 只在会话目录最外层，**行粒度 = case**（key
     `<project>_<case>`，`SPEC_REFERENCE.md` §6.4.4）
   - 解析 `INFO <name>: k=v[,k=v]` 约定行填报告"实际"列（`SPEC_REFERENCE.md` §6.5.4）
   - **报告头的"接线/器件"描述行必须与实测配置一致**（换址/换接线/换从设备后同步更新）——
     实测：换址后报告头仍写"外接 EEPROM@0x50"，与实测（片内 target `eeprom@33`）不符，报告**误导归因**；
     已生成的旧报告即**陈旧产物**，归因前先核新鲜度（`KNOWN_ISSUES.md` #88）。
   - **报告头传的每个字段都必须由 `evaluate()` 真的产出（★ G-PERF-REPORT-EXECUTION-UNKNOWN）**：
     双核 `evaluate()` 产 `ctrl_execution` / `tgt_execution`，**不产** `execution`；照单核模板写
     `execution=result.get("execution", "UNKNOWN")` ⇒ 报告头恒 `执行标记: UNKNOWN`（实测 perf_test /
     app_iwdg_cpu2_test，共 9 份归档；单核工程正常）。双核应传合成串（`CTRL=…, TGT=…`）或省略该参。
     **生成后自查**：`grep -n 'result.get("execution"' <工程>/tests/run_test.py` 命中的，核 `evaluate()`
     返回字典里有没有 `"execution"` 键 —— 没有即命中。同族要求见 `qsh-test-compare` §4；待修登记 `OPEN_ITEMS` O-52。
   - 串口缺项用 `dump_results.py --json` 内存兜底合并（`SPEC_REFERENCE.md` §6.4.3；TEST_NAMES
     按链接序对齐 `KNOWN_ISSUES.md` #27）
4. **判据有效性 ——"判据三问"（★ 写任何断言前自问）**：(a) 驱动**正确**时这条一定过吗？
   (b) 驱动**典型失效**时这条一定**不过**吗？(c) 这条会不会因别的用例跑过/没跑过而改变结果？
   **三问答不全的断言不允许写入**。典型反例（实测族）：驱动 API **无条件 `return 0`**
   （如 `i2c_filter.c:69-80`/`:263-290`、`spid_linkedsemi.c:66-77`/`:148-156`）时
   `zassert_ok(该返回值)` **恒过**；纯零断言（只有 `ARG_UNUSED(ret)`）；"自洽式假断言"
   （断言之物由构造方式保证）。**判据必须独立于驱动自身的返回值** —— 从**可观测副作用**取：
   寄存器回读、`dev->data` 内部字段、`IO_FUNC` 复用位、中断使能位等。**确实无判别力时如实标注
   并降级为 `ZT_INFO`**（宁缺勿假）。
   **测量类用例（扫描/邻接/连通矩阵）额外追加一问**：(d) 这条断言依赖的**状态改写是否已读回
   验证**？建立在"以为生效、其实没生效"的状态上时，整组结果无效且**被级联污染成假阳性**——
   阳性对照 PASS 也救不了（见 §1.4 第 10 条 / KNOWN_ISSUES #93；招式见 `debug-knowledge`
   common 域 `probe-scan-selfcheck-invariants.md`）。
   **破坏性/跨复位 case 再追加一问**：(e) 判据是否依赖"采集窗口内看到现象"？窗口若按**标称超时**
   设（如 WDT 2s），延迟远大于标称的真事件会被误判成"没发生"（sec_iwdg 标称 2s、实测可达 ~34s）
   ⇒ 判据取**跨复位 `__noinit` 终态**（如 `test_phase==2`），或窗口 ≥60s（KNOWN_ISSUES #100）。
   **地址类用例（总线寻址/扫描/回环/EEPROM）再追加一问**：(f) 被测地址上**是否只有 DUT 一个应答者**？
   器件与板上既有器件**同址**时读写由"并联体"应答 ⇒ **任何 PASS/FAIL 都不可归因**（PASS 也可能来自邻居）。
   选地址**主动避开该总线的惯例地址段**（I2C EEPROM `0x50`~`0x57`），并在改址前**实测确认该地址无人应答**；
   怀疑撞址时把 DUT **挪到"改址前扫描不到"的地址再复测**（重扫看 `count`/`addrs` 两个量，辅助证据 =
   DUT 自身地址寄存器，如 target `OAR1`）。招式见 `debug-knowledge` mcu 域
   `bus-addr-collision-pass-not-attributable.md`；实例 KNOWN_ISSUES #110/#111。
   **波形类固件（给示波器抓的一轮总线事务）再追加一问**：(f′) 事务**目标地址上是否有器件应答**？
   要观测的是"滤波器/控制器对一笔**无人应答**的事务做了什么"时，目标地址**必须选总线上实测无应答者**
   的值 —— 否则示波器上的 ACK/数据来自那个器件、**盖掉**本该看到的 NACK/浮空形态（观测被污染）。
   地址取"实测应答清单之外"的值，**判据来源 = `slave_addr_scan` 的 `addrs=` 字段**，**别用惯例地址**
   （如 I2C `0x50` 板上常有实体器件）。实例：任务书给的 `0x50` 在 810 板上有实体器件
   （实测应答清单 = `33 50`：0x33=片内 target、0x50=板载器件），改用 `0x2A`（不在清单内）后两相位
   `ret=-5`(-EIO 无人应答) 一致、A 相位 `isr=1` / B 相位 `isr=0`（改前 `0x50` 两相位都 `ret=0`，
   被同址器件应答污染）。见 KNOWN_ISSUES #110/#111、`qsh-test-run` §9（波形类任务纪律）。
   **任何断言都要给"期望"定来源等级**：(g) 这条断言的**期望值/期望行为**是从哪一级来的？三级 ——
   **① 本 HW 实测**（寄存器回读 / 串口日志 / 示波器）> **② 厂商样例**（`modules/lib/pfr_tpm/samples/**`，
   且须核"样例是否真走了这条路径"）> **③ 软件位映射推断**（从位域定义 / 三元式 / 字段名"读"出的行为）。
   **②③ 级不得当作驱动行为的"事实"**，只能记为**待验假设**。典型③级反例：厂商样例
   `i2c_filter_loopback/src/main.c` 只在 `fill_bitmap` 前后**临时关开**滤波器、**从不"关着做一次读"**
   ⇒ 对"关断态是否转发"**零证据**，而用例却把"关掉滤波器后同址应可达"当成事实。**该期望确实不可满足，
   但不满足的原因不是"关滤波器 ≠ 直通"** —— 后者曾由一个判别实验"证实"，后复核发现**该实验两条读数都不能
   作证据**（判读样本用**裸读**、且**紧跟在一次失败事务之后**；"旁路对照"发波方与引脚所有权对不上 ⇒ 恒 `-5`）
   ⇒ **判据撤回，③级推断既未证实也未否定**。⇒ **教训不是"推断被证伪"，而是"证据不足以支撑结论、却被当成
   结论用了"**（"改用例/改驱动"都不能凭源码推断预先拍定；处置见 `OPEN_ITEMS` O-30；实例 KNOWN_ISSUES
   #112 / #116）。招式同见 `debug-knowledge` mcu 域 `peripheral-capability-evidence.md`。
   **错误码类期望值单独定规（g′）**：负路径用例的**期望错误码逐个从被测驱动实码取** ——
   `grep -n "return -E" <drv>.c` 后按 **API 层级**分组（session 建立 vs 单包属性），
   **不得按"生态惯例 / 多数厂商 / 别的工程写法"套**。同一驱动不同层级可以不同：linkedsemi crypto 的
   session 级参数（algo/keylen/flags/mode）返 `-ENOTSUP`、pkt 级（CCM nonce/tag/AD/NULL buf）返 `-EINVAL`
   ⇒ 按 `-EINVAL` 硬写必 7 项 FAIL（实例 `KNOWN_ISSUES` #157；驱动侧裁量 `OPEN_ITEMS` O-55）。
   **同一套件的用例也不要共用"一个错误码常量"**。
   **判据的"读数"本身也要过四问**：(h) 用来给断言/假设定性的**每一次测量**，先自问 ——
   ① **量具可靠吗**？（同配置裸 `i2c_read` 可 3 次得 `0,-5,-5`，而 `i2c_burst_read` 非紧接位置 8/8 为 0）
   ② **这一步落在可测位置吗**？（紧接在"刚被 NACK 的事务"之后 → 该位置实测 10 次 9 次 `-EIO`，
   冷复位也无效；隔一笔后 5/5 正常）
   ③ **对照真构成对照吗**？（发波方与引脚所有权是否对得上；阳性对照不能替代不变量自检）
   ④ **采样点真的落在目标状态窗口内吗**？（窄窗口/瞬时态实验：单点落探针会给出**方向相反**
   的错觉结论 —— 实测一次探测落在窗口之外却读到"正常态"，据此一度判反；须扫时间轴或由对端自报窗口）
   **四条任一不成立 ⇒ 读数无判别力 ⇒ 不得用来给假设定性 / 给断言定来源等级**，只能标"未定"。
   纪律化：**断言不要放在"刚被拒的事务"紧邻之后**（先热身一笔，或与失败笔隔开）；**取证优先 `i2c_burst_read`**；
   **瞬时/窄窗口事件须扫时间轴（跨整个窗口多次采样）或由对端自报窗口边界**，不得单点探测后定性；
   **凡"返回值即证据"的判据先做"无器件负对照"**（读/写一个确定不存在的地址）—— 负对照返回**相同**的值
   即证明该返回值无判别力，此时**只有回读数据**（哨兵字节是否被覆盖）有判别力。
   依据 KNOWN_ISSUES #112 / #116；同族招式 `debug-knowledge` common 域 `probe-scan-selfcheck-invariants.md`、
   **`window-probe-placement-and-negative-control.md`**（实例 `当轮归档（未入库）`）。
   **依赖对端 / 服务端可用的 case，"负向用例"要防"对端死即假 PASS"**：断言 `rc≠0`（期望失败）的项，
   在**服务端 / 对端已死**时也会满足（死路返回 `-EIO` 也 `≠0`）⇒ 该 PASS 是**假 PASS**、归因不得采信。
   判据：负向项的 PASS 只在"**正向项也在 PASS**（对端仍在正常应答）"的同批前提下才算数（实例 `KNOWN_ISSUES` #123）。
5. **用例自包含（硬规则）**：任何依赖"前一项留下的状态"的用例，必须改为**在自身内部构造该状态**
   （反例：`emmc` 的 `request_mutex_not_leaked` 靠前一项已泄漏锁才会阻塞 ⇒ 单独跑即假 PASS）。
   **共享数据不变量（同一条的反向面）**：任何项都**不得改写**别的项要校验的共享 pattern / 缓冲。新增探针、
   隔离项或"热身"逻辑若需要一个回读/控制通道，必须用**专用缓冲**，禁止把读回值写回共享 pattern 的首字节
   或其它被下游项断言的字节 —— 否则探针项自身 PASS，却让其后的 read/verify 类项成片 FAIL，形似驱动回归
   （G-ITEST-PROBE-CORRUPTS-SHARED-PATTERN；判读侧 `qsh-test-compare` §2）。
6. **分组准则：按"是否需要外部条件"切 case，不是按被测对象切**：case 是**屏蔽/启用的最小粒度**
   （`cases.yaml` 行粒度 = case），一个 case 内只要有一项需要外部条件，**整 case 就被屏蔽**
   ⇒ 同 case 内无外部条件的项（含**弱判据**，如"只读 PHY 状态、无对端也能确定判定"）连带
   失去默认覆盖。⇒ 无外部条件的项归入默认启用的 A 组；需外部条件的项**单独成 case 并屏蔽**。
7. **白盒观测：允许复刻驱动私有结构体做只读视图，但有三条纪律**：(i) 注明对应驱动结构体的
   file:line；(ii) **只断显式赋值过的字段** —— 寄存器结构体常是
   `union { uint32_t value; struct { … } }` 且**未清零**（如 `spif_cmd_t`，`spi_filter.c:881-883`），
   比整字会把栈垃圾读成差异 → **假 FAIL**；(iii) 注释说明"**布局漂移会 FAIL 而非假 PASS**"
   （这正是它比黑盒断言强的地方）。
9. **"前置外部条件未满足"的降级口径必须统一**：依赖**外部接线/对端**的项，前置条件
   不满足时**一律 `ztest_test_skip()` 并在 COVERAGE 标注**，**不得硬 FAIL** —— 同一工程内对同一物理
   前置条件两种口径会造成分母/结果自相矛盾。反例（实测）：`spi_test` 的 7 个 roundtrip 项走
   `ztest_test_skip()`（不计分母），而同工程 `link_probe` 对同一"SPI1↔SPI3 跳线不通"**硬断言 FAIL**
   （`zassert_equal(lb_link_state, LB_LINK_OK, …)`）；正例：`i2cf_test` 探测不到对端一律 `ztest_test_skip()`
   （"扫描不到就 skip，不算失败"）。确需保留硬判据时，按第 6 条把强弱判据切成**不同 case**（无外部条件的
   项入默认启用组）。检查项见 qsh-test-validate §1.10v。
8. **双核 `dump_results.py` 的内存解析必须按「位置」切分**：`parse_x_bytes(out, N)` 每次都从
   gdb 输出**顶部**扫 ⇒ 对 CTRL/TGT 各调一次会**返回同一段**（TGT 的值实际是 CTRL 的，
   两核恰好一致时才看不出来）。必须按读取顺序位置切分（并容纳新增的哨兵字节）。
10. **地址失效类操作之后必须先恢复寻址再结账（用例设计纪律）**：会让**从机丢失
   自身地址**的测试项（`RSTDAA` / 复位类）之后，**不得直接"结账"** —— 结账命令（`'E'` 之类）
   本身**要走总线**，地址已被清掉时它打到空地址上、对端收不到 ⇒ 对端该项**恒无记账**
   （报告列 `MISSING`），该 case **结构上不可能双核 PASS**。结账前必须**恢复寻址**：
   重跑 DAA（`i3c_do_daa()`，与收尾处同一套动作、幂等），或让从机经 **HJ 重连 / SETNEWDA**
   重新获址。实测：`broadcast_nack_recovery` 的第三帧 `RSTDAA` 清掉 target 的硬件动态地址
   `0x32`，而 controller 侧 `desc->dynamic_addr` **不同步清** ⇒ TGT 侧该项恒 `MISSING`
   （历史归档该行 `来源=missing` 即此形貌，**既存缺陷、非本轮引入**）。检查项见
   qsh-test-validate §1.10x；证据 `当轮归档（未入库）` §4.2 /
   KNOWN_ISSUES #118。
11. **双核工程：任何测试项必须"双核同名注册"（★ 双核注册纪律）**：判定层逐名在**两核**查找 ——
    `run_test.py::evaluate_case` 里 `t = per_core[core]["tests"].get(name); st = t["result"] if t else "MISSING"`，
    某名在**任一核缺席**（无 mem 兜底时）即判 **FAIL** ⇒ **整 case FAIL**；且 `TEST_NAMES_BY_CASE[case]`
    是**单一列表、同时喂两核** ⇒ 判据体系**结构上不允许"单核独有项"**。⇒ 新增项**一律双核同名注册**
    （编译开关**两核都传**，`#ifdef` 分核注册同名项）；**某核结构性不适用的项用 `ztest_test_skip()`
    占位**、**不得只在单核注册** —— `SKIP` 是**确定结果、不计分母、不判死 case**（G3 三态；
    先例：本工程 `case_dead_channel` / `case_no_server` 的客户端功能项）。⚠️ 让"不适用核"也能编过的
    guard 要**同时含该核的 `CONFIG_..._CLIENT` 类条件**，否则该核会去引用它没有的显式符号 → 编译失败。
    证据 `当轮归档（未入库）` §2.2/§3。
