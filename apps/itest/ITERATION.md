# ITERATION — 新测试纳入要求与流程（itest 权威）

> **权威范围**：把 `projects/**` 的测试纳入 itest 的**硬要求与流程**——五条判据、
> 资源准入与预算、跨核资源冲突、允许/禁止的压缩、验收清单。
> 选择与压缩的判定规则源头在 [CLAUDE.md](CLAUDE.md) §2；增量扫描命令在 CLAUDE.md §3；
> 本文是可执行化的展开。资源数字见 [HARDWARE.md](HARDWARE.md)，覆盖登记见
> [COVERAGE.md](COVERAGE.md)。本文对应**阶段 A（并入 gate）**，阶段顺序与
> 契约稳定性要求见 [framework/docs/GATES.md](framework/docs/GATES.md)。

---

## 1. 五条判据（任一不过即不并入，写明理由）

按**顺序**判定：

1. **覆盖缺口**：itest 现有包是否已覆盖同一契约？已覆盖且实测 → 不重复并入。
2. **功能性 vs 性能**：功能/安全语义优先；纯吞吐（perf）不占整合固件。
3. **资源可容纳**：见 §2；cpu1 RAM 是硬瓶颈（prot cpu1 RAM 仅 **248 KiB**，板级 `0x3E000`）。
4. **外设归属**：硬件引擎（AES/SM4/DMAC/AES-ALT 等）按 prot 归属只在 cpu2 使能；
   cpu1 不开硬件 ALT 的用例不得为凑覆盖强行打开（见 [PORTING.md](PORTING.md) §4）。
5. **可移植性**：进包代码不得引入板级硬编码；整目录复制到 prot 仍成立。

> 每个候选必须落在「并入 / 压缩并入 / 不并入」之一，不得有「未处理」项。

---

## 2. 资源准入与预算

### 2.1 目标包络（不是本板余量）

| 核 | prot | 本板（本地验证） | 结论 |
|---|---|---|---|
| cpu1 | XIP；RAM **248 KiB**（板级 `0x3E000`，口语常称 256K） | XIP；`sram` 512 KB | **cpu1 是压缩主战场**；新测试按 248 KiB 设计 |
| cpu2 | RAM 执行；sram 窗口 **896 KiB**，实测约 rodata 376 / rw 384 | `sram_ro` 412 + `sram` 348（760 KiB） | 同类切分、不同分配；目标对齐 prot 376/384 |

- **计数以构建期 `registration.json` 为准**；**占用以 `zephyr.map` 为准**
  （`_image_ram_end` / `__region_ram_data_size` / ROM 段）。数字未知处写「以本轮构建为准」。
- 本板当前锚点（acceptance #5 定稿）：cpu1 **208/512 KiB**、ROM **642,816 B**；cpu2
  **288/348 KiB**、ROM **364/412 KiB**（`_image_ram_end=0x100AF000`）
  （详见 [HARDWARE.md](HARDWARE.md) §2）。

### 2.2 新测试静态 RAM 准入规则（硬）

1. **默认单包静态 RAM ≤ 8 KiB**（`.bss` + `.noinit` + 静态栈）。
2. **> 8 KiB 必须给理由**，并**优先改成滚动缓冲 / 复用已有缓冲 / 分片累计**（判据不变）。
3. **禁止为测试新增长期静态大缓冲（> 16 KiB）**；确需大容量时用滚动/分片，不要一次驻留。
4. **已有大缓冲**按「滚动 / 分片 / 实测栈高水位」压缩，见 §3。
5. 每次新增或压缩，必须同步更新 [COVERAGE.md](COVERAGE.md) §4 的「原→新/收益」与
   [HARDWARE.md](HARDWARE.md) §2.3 的占用表。
6. 静态线程栈 / 大缓冲**不得落进 SHMEM 窗口 `0x100BE000`**（本板地址；prot 为
   `0x100FC000`，见 [HARDWARE.md](HARDWARE.md) §8）：改完用 `zephyr.map` +
   `.config` + 符号地址核对（否则 PMP 会挡住该地址的写，表现为偶发总线错误）。
7. 每个包的 `budget` 只是预估，**以两核链接结果为准**。
8. **裁剪方向遵循 §3.0**：功能性质测试是核心，必须保障"驱动没问题"；**性能/吞吐/统计类
   额外项优先减少**，其次重复边界用例，功能核心不得在无用户确认下删除。

---

### 2.3 用例注册准则（硬，2026-12-01）

> 固件里只允许**自动**（safe / peer / destructive，进 `run all` 或按 class 单跑）与
> **手动**（manual，需人工触发）两类用例。**`SKIP` 不是一种允许的固件状态。**

1. **本核没有的角色 / 后端 / 能力，不要注册**：用 `#if <角色或后端>` 把整个 `ZTEST` 包起来，
   让它在错误的核上**根本不编译**；**禁止** `#else ztest_test_skip()` 这类"注册后跳过"的写法。
   每条被裁的用例必须在对核镜像上执行，覆盖面无损失。
2. **禁止为跨核记账保留 SKIP**：跨核 verdict 用 `suite.yaml` 的 `core` 期望集表达，
   不让"错核的 SKIP"进入验收汇总。
3. **`ztest_test_skip()` 仅允许两种场合**：故障注入变体的条件跳过（如 `DELEG_GATE()` 宏体），
   以及确实无法自动化的环境依赖——后者必须在该包 `suite.yaml.adaptations` 写明原因与恢复条件。
4. **交付说明必须给出每核预期 SKIP 数**；除人工项（如 i2c/i3c 需人工敲命令）外应为 **0**。
5. 验收时若某核出现非人工 SKIP，视为**未通过**，按缺陷处理而不是"框架记账"。

## 3. 允许 / 禁止的压缩

### 3.0 裁剪优先级（功能核心优先，用户明确）

压缩/裁剪的目的是**保证驱动功能正确性**（"驱动没问题"），**不是**刷性能指标。排序：

1. **性能 / 吞吐 / 统计类冗余**（perf、吞吐矩阵、统计附加项）——**优先减少**；
2. **重复 / 冗余的边界用例**（已被别处等价覆盖）；
3. **功能核心用例**——**不得在无用户确认下删除**（这是驱动功能正确的证据）。

任何删用例都必须写明：**替代覆盖是什么 + 恢复方式**，并登记到该包 `suite.yaml.adaptations`
与 [COVERAGE.md](COVERAGE.md) §4，同时在新测试准入/评审时复核。

**允许**（每项都必须写进该包 `suite.yaml.adaptations`，并在 COVERAGE §4 登记
原/新大小、依据、风险、恢复方式）：

- 删被别处覆盖的**重复用例**；
- 降并发线程数 / 线程栈（须有**栈高水位或上板等价证据**）；
- 缩小缓冲 / 改「整段大缓冲」为**滚动小缓冲分片累计**（判据不变）；
- 向量表留 flash（`static const`，不占 RAM）；
- 套件合并。

**禁止**（一律不许）：

- 改 `zassert` 判据 / 阈值 / 期待字段，或放宽断言；
- 用 `ztest_test_skip` / 改 class 掩盖失败；
- 为腾空间删**既有包**的已验用例（压缩只允许发生在本轮并入的候选项自身；
  删既有覆盖必须停下来问用户）；
- 改 `projects/**`、`zephyr/soc/**`、`apps/itest/docs/archive/**`；
- 在测试包 C 代码里写死板级地址 / 引脚 / 分区名。

### 3.1 压缩状态（本轮）

本轮已完成两轮压缩，**已进入 prot 包络且余量充足**：cpu1 **208/248 KiB**（余 40）、cpu2
`ram_ro` **364/376**、`ram` **288/384**。完整「原→新/收益」清单见 [COVERAGE.md](COVERAGE.md) §4
（cpu1 第一轮：trng 8K 共享、selftest heap 32→16K、otbn_deleg 共享 arena、cipher 3×8K→malloc、
main 栈下调；第二轮 acceptance #5：s12/thread_safety/并发栈降栈、LOG 16→8K、ztest
8→6K、mbedtls heap 16→14K、arena 26→25K、系统堆 4K→0；cpu2：大 rodata→RAM 段 53,732 B、
main 栈下调、`CONFIG_CRYPTO=n`）。

**剩余可选**：
- cpu2 mbedtls `cipher` **29 例**：ROM 下限约 76K，prot `ram_ro` 376K 放不下；源码/向量保留、
  编译期关闭，待压缩后再并入（恢复条件见 [COVERAGE.md](COVERAGE.md) §5.2）。
- cpu2 `qspi_flash` rbuf/wbuf 8+8 KiB：用户裁定暂不动。
- 平台级 `_mbedtls_heap`/`malloc_arena`/`PFR_TPM`：**不动**（平台策略）。

---

## 4. 跨核资源冲突（搬包/加测试前逐项查）

### 4.1 先查协商路径，再判硬冲突（强制）

判定「资源冲突」**前**必须先查下列现有协商路径是否存在；**有协商路径就按路径实现**，
没有才登记为硬冲突/未覆盖：

| # | 协商路径 | 机制 / 位置 |
|---|---|---|
| 1 | **组内 setup/teardown 协商** | 如 `test_dma` setup 无条件回收 dmac1/dmac2 通道（spif cyclic DMA 泄漏，`KNOWN_ISSUES #201`）；组间由 `run all` 串行保证 |
| 2 | **控制面 `MODE_SET`** | 共享引脚对在 I3C/I2C 之间切换（`peer_control.c` → `itest_cpu2_mode_set` / `i2c_mode.c`） |
| 3 | **组级 pinmux 切换** | 各包 setup 里 `pinctrl_apply_state`，组间不恢复（约定见 [ADDING-TESTS](framework/docs/ADDING-TESTS.md) §6） |
| 4 | **执行类 / 顺序** | `class`（safe/manual/destructive）、`run all` 逐组串行、`reset` 级别 |

- 新增协商路径必须**幂等、失败可恢复、不改变既有判据**，并在该包 `suite.yaml.adaptations`
  与 [COVERAGE.md](COVERAGE.md) 记录。
- 典型例子：`mbox` ch1 被 OTBN delegation 端到端占用（**真互斥**，跳过）；ch4/ch5 与
  `echo_peer` 冲突（`echo_peer` 只有 start、无 stop → 需补 stop/恢复或登记缺口）；
  I2C/I3C 共用 IO 已有 `MODE_SET` 协商。

### 4.2 无协商路径时：取功能重点，明确权衡

**没有协商路径、冲突不可避免时：取功能上最重要的那一部分，明确权衡，不要硬塞全部。**

- **判据**：该冲突项的**功能重要性**（是否守护关键路径） vs **集成成本**（新镜像/新包/
  平台改动/风险）。
- **只保留重点项**；被舍掉的部分必须写「为什么不是重点 + 替代覆盖（standalone 工程 /
  其它包）+ 恢复条件」。
- **禁止**为了「齐全」引入高成本低价值的新镜像。

已按此判定的实例：

| 冲突项 | 判定 | 理由 / 替代覆盖 |
|---|---|---|
| `app_iwdg` `quick*`（quick 正常 / quick 非法） | **itest 不并入**，保留 standalone | 需两个**互斥的启动期 DT 配置**，无法与 16 例同镜像；重点应是 quick-enable 初始化路径，但为 1–2 例新增独立镜像成本过高 → 由 `projects/app_iwdg_cpu2_test` 覆盖，登记权衡 |
| `i3c_i2c_switch_test` | **不并入** | 与默认镜像硬冲突（同引脚 / 单槽 target / 容量）；用户确认现有 `i3c`/`i2c` 的 IO 切换已覆盖 |
| `mbox` ch1 | **跳过** | 被 OTBN delegation 端到端占用（真互斥）→ 保留 delegation 覆盖 |
| `iopmp` 寄存器级 | **不并入** | cpu2 启动后 IOPMP 锁定，cpu1 不能再改配置，寄存器级用例无意义 |
| `iopmp` 功能探针（`iopmp_probe`） | **保留（manual）** | cpu2 主动读 cpu1 SRAM 触发 IOPMP 拒绝 → 看门狗复位 cpu2 → cpu1 核对；会打断对核，不进 `run all` |

### 4.3 逐项查清单（物理资源）

1. **DMA**：`grep -n "dmas" <build>/<cpu>/zephyr/zephyr.dts`，确认控制器+通道+handshake；
   同一控制器同一通道只能一个使用方；复用须 setup 回收 / teardown 释放
   （见 [HARDWARE.md](HARDWARE.md) §5、`KNOWN_ISSUES #201`）。
2. **IRQ**：`grep -n "interrupts" .../zephyr.dts`；确认目标 IRQ 未被另一套驱动注册
   （尤其 SHA512=80、SM4=52、SHA256=51）。
3. **时钟/复位**：外设时钟是否在 `SEC_SYSC_CPU`（cpu2 不可写）⇒ cpu2 驱动必须
   `NO_CLOCK_RESET`，由 cpu1 `ls_crypto_clock_prepare()` 提前开好。
4. **引脚**：是否与 i3c/i2c、spif、pwm 等互斥组共用；查 `platform.yaml` 的 protected 节点。
5. **mbox**：新增消费者/改通道号？`ITEST_CTRL_CHANNEL_INDEX` 是否两核成对。
6. **flash 分区**：是否落在 `a_sec_image` 或 `test_scratch` 内；XIP 镜像增长后是否越界。
7. **RAM/ROM**：看 `summary.txt` 与 `zephyr.map` 的余量；cpu1 按 prot **248 KiB** 评估，
   cpu2 按 prot 切分（896 KiB 窗口内 rodata 376 / rw 384）评估。

---

## 5. 纳入流程（可复制执行）

1. **扫描增量**：按 [CLAUDE.md](CLAUDE.md) §3 的四条 `git` 命令实跑，按工程分组得到
   **候选集**（基线 = 上一版交付日期）。
2. **每候选出一张选择卡**：`用例数 / 静态成本(ROM/RAM) / 覆盖缺口 / 决策(并入|压缩并入|
   不并入) / 理由`。
3. **写覆盖记录**：把选择卡写进当轮记录
   （长期权威表更新到 [COVERAGE.md](COVERAGE.md)；当轮明细放 `docs/releases/<日期>/`）。
4. **交用户确认**后，才在 `apps/itest/driver_test` 落实现（加包 / 改包 / 不动）。
5. 每个候选必须落在「并入 / 压缩并入 / 不并入」之一，无「未处理」。

> 加包的具体机械步骤（目录六件套、`packs.cmake` 一行、`suite.yaml` 字段）见
> [framework/docs/ADDING-TESTS.md](framework/docs/ADDING-TESTS.md) §3–§5。

---

## 6. 验收清单（新包/压缩后必过）

- [ ] `python framework/tools/itest_pkg/cli.py --root apps/itest/driver_test --check-all`
      rc=0、0 ERROR。
- [ ] 两核 `west build -p always` 通过；链接后 `--verify` 逐名一致（生成表 == ELF）。
- [ ] 计数取 `registration.json`，与 COVERAGE/README/CHANGELOG 一致。
- [ ] 占用取 `zephyr.map`，更新 HARDWARE §2.3；新增单包静态 RAM ≤ 8 KiB（或已给理由）。
- [ ] `itest list` 可见，class 标注正确（manual/destructive 带 `[..]`）。
- [ ] 单组 `itest run <id>` 全 PASS；跨核组连续跑两次第二遍仍 PASS。
- [ ] 一次干净 boot 的 `itest run all` 与上一版基线逐组比对：不新增 FAIL、NOT RUN 集合
      不扩大。
- [ ] 解耦自检：删掉任意相邻包后本包仍能编译运行。
- [ ] **包内无板级硬编码**（地址/引脚/分区名只在平台层或 DT，不在 C 代码里）。
- [ ] **无角色 SKIP**：`nm`/`registration.json` 中本核不存在的角色用例计数为 0，且对核仍存在；
      交付说明写明预期 SKIP（除人工项外为 0）。见 §2.3。
