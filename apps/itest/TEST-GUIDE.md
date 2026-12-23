# itest 测试工程说明（810 / apps/itest）

本文说明 `apps/itest` 这套测试工程**是什么、怎么编、怎么烧、怎么跑**。
文档索引：

| 文档 | 内容 |
|---|---|
| 本文 | 工程结构、构建/烧录/运行、当前测试组、增删测试（速览） |
| [README.md](README.md) | 门面 + 文档地图（先看这个） |
| [COVERAGE.md](COVERAGE.md) | 覆盖与裁剪总表（projects → itest） |
| [HARDWARE.md](HARDWARE.md) | 板级/内存/分区/DTS/占用 |
| [PORTING.md](PORTING.md) | 与 prot 的移植适配（权威事实） |
| [FRAMEWORK.md](FRAMEWORK.md) | 框架分层/控制面·结果面契约 |
| [ITERATION.md](ITERATION.md) | 新测试纳入要求（判据/预算/压缩/验收） |
| [ADDING-TESTS.md](framework/docs/ADDING-TESTS.md) | **新增/停用/删除测试的完整规则**、解耦要求、外设归属与资源坑、自检清单 |
| [PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) | 搬到 prot / 其它板的逐步操作、平台层要求、验收清单 |

---

## 1. 是什么

`apps/itest` 是 810 侧按 prot 的 itest 平铺包框架整理的测试工程集。所有测试都被组织成
**可整目录复制**的“测试包”，两个核的可执行镜像只由一个清单（`packs.cmake`）装配。

```
apps/itest/
├── framework/            # 框架本体（core/common/port/cmake/tools/host）
├── driver_test/          # 唯一 app（cpu1 + cpu2）
├── docs/                 # 记录文档（2026-11-18）
└── TEST-GUIDE.md
```

> 原 `crypto_test` app 已于 **删除**（仅留痕）；当前唯一 app =
> `driver_test`。归档在 `810_driver_test/apps/itest/docs/archive/crypto_test-2026-11-18.tar.gz`。

一个 app 的形态（四件套，其余都由它派生）：

```
<app>/
├── packs.cmake           # 唯一装配清单：_cpu1 / _cpu2 / _dual 三栏
├── platform.yaml         # 平台常量 + dtsguard 守卫（保护哪些 DT 节点/属性）
├── cpu1/{app.overlay,prj.conf,CMakeLists.txt,src/}
└── cpu2/{...}
```

`cpuN/src/` 下只有三类东西：

| 目录 | 作用 |
|---|---|
| `itest/` | 框架装配：port 实现、权威表生成、链接后校验。一般不动 |
| `glue/` | 平台胶水：cpu2 的 `test_main` 停泊、控制面、结果面、READY、可选回环服务 |
| `test_<id>/` | 一个测试包（六件套），**整目录可复制** |

---

## 2. 构建

两核**各自独立构建**，不消费对方的构建产物；先建哪一核都可以：

```bash
west build -p auto -b lsqsh_evb@2os/lsqsh/cpu2            -d <build>/cpu2 apps/itest/driver_test/cpu2
west build -p auto -b lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1   -d <build>/cpu1 apps/itest/driver_test/cpu1
```

- cpu1 用 `2os_cpu1_xip` 板型（代码在 flash，XIP），cpu2 用 `2os` 板型（代码在 RAM）。
- 每核的编译面只由 `packs.cmake` 决定；`suite.yaml/源码/conf/overlay` 就是正常
  Zephyr 工程输入。改 conf/overlay/新增目录后如果增量构建没重新 configure，
  用 `-p always`。
- 构建期会按 `compile_commands.json` 的**真实编译条件**生成
  `itest_gen/<app>/itest_catalog.h` 与 `table.json`；链接后再用 `--verify` 把生成的
  套件/用例表与 ELF 里的 ztest 符号逐名比对，不一致直接 FATAL。

### 对核用例从哪来

- **默认（推荐）**：不读取对核任何构建产物。生成器把 `packs.cmake`/`suite.yaml`
  里选中的对核包**静态枚举成候选行**，cpu1 照常独立构建；两核可以各自编译、顺序随意。
  ⚠️ 对核包的套件**全部**在 `#if CONFIG_*` 内时，静态枚举为空、只合成 `'*'` 候选；运行期公开的
  真实 case_id 与它求交为空 ⇒ 该组从 `itest list` / `run all` 静默消失（不报 NOT ENABLED）。
  遇到这种包改用下面的严格路径。
- **可选严格路径**：`-DITEST_USE_PEER_REGISTRATION=ON` 时，cpu1 会读取同一棵
  build 树里的 `itest_peer/cpu2.json` 并校验 `core_digest`（不一致 FATAL），
  生成没有候选标志的精确两核表；两核必须同树先后构建（cpu2 → cpu1）。默认关闭；
  **对核登记缺失时不报错、直接回退静态候选**，顺序做错与未开该 option 形貌相同。
- **运行期协商**：cpu2 启动后把本镜像真实注册的 case 清单从控制通道公布，cpu1
  在 `peer READY` 之后取回一次（串口打印 `[itest] peer inventory: N case(s)`）。
  被清单裁掉的候选行不参与 mask / 期待集 / list。协商失败不阻塞 Shell，候选行
  按“存在”处理（缺片仍由结果流兜底）。
- 清单是直接扫 ztest 注册表得到的，与结果帧的 case_id 同源同规则；包的源码
  不需要额外写任何注册代码。
- cpu1 的 `packs.cmake` 仍是它在 `list` 里能看到哪些组的来源：对核多编、但
  cpu1 选择面里没有的组不会自动出现（跑双核组时 HELLO 的选择摘要也会拒绝两份
  不一致的选择面）。

## 3. 烧录

两核必须**同一次会话**烧录（`--erase 0` 是整片擦除）：

```bash
python scripts/flash_program.py \
  --bin <build>/cpu1/zephyr/zephyr_flash_bram_xip_*.bin@0x08000000 \
  --bin <build>/cpu2/zephyr/zephyr_flash_*.bin@0x08100000 \
  --erase 0 --verify --reset-and-run
```

- cpu1 **必须**用 `zephyr_flash_bram_xip_*.bin`（合并了 header/pad/payload 的镜像）；
  用普通 `zephyr_flash_*.bin` 会“烧录成功但起不来”。
- cpu2 用 **plain** `zephyr_flash_*.bin`（本轮 **476,688 B**）；cpu2 代码/数据在 SRAM 执行，
  不用 bram_xip 变体。
- 烧录会独占 CKLink：GUI 烧录器/DebugServer 必须先关闭。

## 4. 运行

串口：cpu1 控制台在 COM16（uart3），cpu2 原生 shell 在 COM18（uart5，仅调试用）。

```
itest list             # 列出本镜像的选择项（父组 = selection_id）
itest run <selection_id>
itest run all          # 逐组串行跑本核+对核
itest summary          # 本轮/最近一轮的分组与逐 case 结论
```

**list 的合并规则**：一行 = 一个 `selection_id`，不是“一核一行”。同一个组
只要有任何一核注册了（像 i2c 这种双核协调任务，两核各注册一半；或者只有一边
注册），就只出现**一行**，端点列（`cpu1/cpu2`）标出哪几核有它；两核都注册也
仍然是一行。运行期清单确认两边都没有的候选组，整行不出现（`itest run` 回
`NOT ENABLED`，零发送）。

`itest run` 的名字**只接受父组 `selection_id`**（即 `itest list` 列出的行）。组内套件名、包名、
单个 case 名都不是选择项：传了会回 `[itest] <名>: NOT AVAILABLE (not a parent selection_id in this image)`
（被 selection 关掉的回 `NOT ENABLED …`），**一帧都不发**、组内也没有次级入口。要看单个套件的结果，
跑父组再从两核逐项 `START/PASS` 行取。

### `itest run all` 的规则

1. **逐组串行**：每个父组都走一遍与手动 `itest run <id>` 完全相同的路径
   （对核先跑该组并 ACK，再跑本核该组），不做“对核一次跑完所有组”。这样共享引脚
   的逐组切换、结果面会话都与手动运行一致。
2. **按类过滤成员**：`all` 在每个父组里只启动 `safe` / `peer` 成员；`manual` /
   `destructive` / `blocked` 成员不启动，只打一行
   `SKIP <suite> (manual: 'itest run <组>)` 提示。因此混合组（既有 safe 又有
   manual 成员）会得到 **INCOMPLETE（部分覆盖）**，而不是静默 PASS；全部成员都
   不可批量的组整组 NOT RUN。破坏性测试（`sec_iwdg_reset` = 两个看门狗复位、
   `iopmp_probe` = 会让 cpu2 越权触发 IOPMP 错误后被复位的探针）永远不会被 `all`
   触发，只能手动 `itest run <id>`。
3. **IOPMP 寄存器级组已移除**：IOPMP 在 cpu2 启动后由 SoC 驱动固定使能，**不允许
   再改寄存器**，因此 `iopmp`（启动后由 cpu1 改配置的寄存器级用例）早已从装配清单移除；
   **cpu2 主动触发越权错误的探针 `iopmp_probe` 保留**为 manual 组（它会复位 cpu2，
   不进 `run all`）。`run all` 的 iopmp-last 规则保留在代码里，供将来恢复寄存器级组时使用。

### 判定口径

- 一个父组的结论 = 本核逐 case 结果 + 对核回传的逐 case 结果（运输层要完整：
  三帧齐、CRC 对、无缺片/重复/未知）。
- `PASS`：全部执行端 PASS；`FAIL`：有断言失败；`INCOMPLETE`：结果没到齐/身份不符/
  超时（不是“通过”，也不是“失败”）。
- 对核运输不完整时整组降级为 `INCOMPLETE`，并在串口打印一行
  `cpu2 results are incomplete (...)` 带运输层数字。
- **组结论不能当逐项证据**：实测两侧套件逐项全 PASS，summary 仍成片
  `INCOMPLETE reason=missing result`（组行 `cpu1=pass cpu2=pass`）——组按 logical catalog 对账，
  逐项 PASS 不保证每一项都落了记录。报告把"逐项行"与"summary"并列写，并注明哪些缺口属聚合侧、
  哪些是真实缺项；根因未定位。

---

## 5. 当前测试组（driver_test / cpu1 侧视角）

> **当前计数（构建定稿，`registration.json` 权威，2026-12-22 含 `crypto_conc` + `otbn_slot` s19..s22）**：cpu1 **32 套件 / 342 用例**
> （ROM 704,256 B，RAM **220/512** KiB；LOG 8K、MBEDTLS_HEAP 14K）；cpu2 **71 套件 / 255 用例**
> （ROM 352/396 KiB，RAM 300/364 KiB）。`crypto_api` 停用；1.1.3 起 AES/SM4 硬件路径在 cpu1：
> cpu1 `mbedtls`（cipher 20 个 AES 走硬件 AES ALT）+ `sm4_hw`(9)；cpu2 = `mbedtls_hw`(套件
> `hash_hw`，7，hash-only)。覆盖登记见 [COVERAGE.md](COVERAGE.md)，当轮明细见
> [docs/releases/2026-12-09/](docs/releases/2026-12-09/)。

| 组（selection_id） | 内容 | 类 |
|---|---|---|
| flash | 内置 NOR 分区读写擦 | safe |
| i2c | i2c5 ↔ i2c6 纯 I2C：23 项功能/边界/异常（write/read 长度矩阵、repeated START、burst、quick command、背靠背、NACK 路径）+ `i2c_wave`（20 轮 16B，轮间 100ms）+ `speed_matrix`（运行时 100K/400K/1M 切档并计时自证）。`multi_msg_4`（repeated-START 多段）按用户裁定暂时屏蔽，驱动缺陷见 `reports/2026-11-13-1/itest_driver_test/i2c_repeated_start_multi_msg-驱动问题单.md` | peer |
| i3c | i3c5 controller ↔ i3c6 target，33 项协议 + `i3c_pins` 引脚用例。`multi_msg_4` / `multi_msg_short_read`（4 段帧、3 次 repeated-START）按“只要求单次 restart”的规格裁定关闭（CHG-001） | peer |
| iopmp_probe | 跨核越权探针：cpu2 主动读 cpu1 SRAM（IOPMP 应拒绝）→ 看门狗复位 cpu2 → cpu1 握手核对（cpu1 单核组，manual） | manual |
| mbox | 双核 mbox 用例（cpu1 8 + cpu2 10 = **18**；`rtc_sync` 经 mbox 向 cpu1 取时） | peer |
| rtc_timer / sec_iwdg / spid / trng / uart | cpu1 单核驱动组（spid 含 spi1/spi2 的 ls-spi 用例，共 28 项；`rtc_timer` selection 内含 `rtc_ls` 9 例） | safe |
| sec_iwdg_reset | 两个看门狗复位（destructive，只手动） | destructive |
| adc_temper / app_iwdg / i2cf / qspi_flash / dma / pwm / spi_spif | cpu2 单核组（按 prot 归属表：dmac1/2、spi3/4、spif1~4、pwm 归 cpu2；spi_spif 含 spif 25 + spi_flash 11） | safe |
| crypto_conc（dual，cpu1 `test_crypto_conc` 2 例 ↔ cpu2 `test_crypto_conc_hw` 1 例） | 双核加密并发：cpu1 OTBN（session 并发 + 同引擎冲突）+ 硬件 AES/SM4；cpu2 硬件 SHA224/256/384/512+SM3 同引擎并发（cpu1 2 线程×5120B 栈两项各 15s；cpu2 3 线程×2048B 栈 30s；静态 RAM：cpu1 ~14 KiB / cpu2 ~11 KiB） | safe |
| mbedtls_hw（cpu2，套件 `hash_hw`，7 例） | cpu2 mbedtls 硬件 ALT（HW SHA）；替换 `crypto_api`。ECC/RSA/robustness 不装（无硬件 ALT / 需软件 RSA+熵源）。**cipher 29 暂缓**（见 [HARDWARE.md](HARDWARE.md) §3.2 / [COVERAGE.md](COVERAGE.md) §5.2） | safe |
| sm4_hw（cpu2，9 例） | SM4 硬件 ALT 覆盖（独立 selection） | safe |
| app_iwdg_reset | cpu1 经控制面让 cpu2 的 app_iwdg 到期复位，再用 RESET_INFO 核对 `reset_reason=9 (APP_IWDT_HART_RESET)`；cpu1 单核组，destructive、只手动 | destructive |
| perf（历史：crypto_test 已删除，仅留痕） | 加密吞吐 + TRNG/DMA/flash/mbox 驱动吞吐；**不再有可构建副本** | safe |
| otbn_scheme | OTBN 软件 ECDSA/SM2 **scheme 层**直接 API：4 曲线×方案 keygen/sign/verify/tamper 24 例 + 12 组独立验签向量（从原 `projects/otbn_scheme_test` 并入；该工程已合并入 `projects/otbn_test`，itest 包保留原 36 例） | safe |
| mbedtls | hash / cipher / ecc / rsa / pointops / mbedtls_thread_safety / robustness + **ecdsa_alt（8 例，并入）**；cpu1 OTBN ALT | safe |
| otbn_selftest | mbedtls 自检（`st` / `st_heap`） | safe |
| otbn_deleg（dual） | cpu1 server（**28**）↔ cpu2 client（**30**）+ `otbn_slot`（cpu1 **13** / cpu2 **15**，按 registration.json；s12 + s19–s22 thread lock/soft dispatch 已并回）；**只编本核角色用例**（起改为整条不编译，不再对称注册、无 SKIP）→ 组判 PASS | peer |
| otbn / otbn_selftest / mbedtls（历史：crypto_test 已删除；`mbedtls`/`otbn_selftest` 现属 driver_test cpu1） | OTBN 与 mbedtls 双核；原 crypto_test 部分仅留痕 | safe/peer |

## 6. 增删一个测试

- **单核包**：把 `test_<id>/` 拷进 `cpuN/src/`，在 `packs.cmake` 对应栏加一行 `id`。
- **一对跨核包**：两半分别放 `cpu1/src/test_<x>/` 与 `cpu2/src/test_<y>/`，两边
  `suite.yaml` 写同一个 `selection_id`，然后在 `_dual` 栏加**一行** `selection_id`。
- **删除**：从 `packs.cmake` 删掉那一行（或整行注释），再删目录。镜像里该包的源码、
  conf、overlay、套件全部消失。

### 6.1 同步给下游：导出 manifest

下游（prot）按自己的物理约束裁剪测试，需要一份"我们实际编进去了哪些用例"的
权威清单。构建完两核后导出：

```bash
python framework/tools/itest_pkg/emit_manifest.py \
    --app-root apps/itest/driver_test \
    --out driver_test_manifest.yaml
```

- 数据源是 `build/<cpu>/itest_gen/<app>/<cpu>/registration.json`（`source=preproc`，
  已过 Kconfig 门控），**不是** `suite.yaml` 的申报值，不会漂。
- 形状：`itest-manifest/1` 的 `cores.cpuN.<suite>: [case, ...]`；下游拿"自己保留的
  集合"做差即可：缺失 = 我们新增了它没装；多余 = 它有我们没有。
- 两侧**套件模型可以不同**（我们 i2c/i3c target 是一用例一套件，prot 合并成单套件），
  按用例名做集合运算即可，不必对齐套件名。

## 7. IO 复用（同一组引脚两种用途）

例如 i3c5/i3c6 的引脚既可作 I3C 也可作 I2C：

1. 平台 DTS 在**持有引脚的节点**上声明多个状态：
   `pinctrl-names = "default", "pinmux_i2c";`（`pinctrl-0` = I3C，`pinctrl-1` = I2C）。
2. 每个包在**自己组开始时**用本核 device 的原生 `pinctrl_apply_state()` 切到所需状态，
   **放在套件 `setup`**（不要放“第一条用例”：ztest 用例顺序不保证）。
3. 组尾**不恢复**，也**不加跨核消息/框架钩子**；下一组自己重配。
4. 跨核先后由框架保证：跑父组时对核把整组跑完并 ACK 之后，本核才跑。
   对核若全是 dispatch 套件（如 i3c 的 33 项），在包内补一个非 dispatch 套件
   （`i3c_pins`, `class: safe`）负责把引脚切回。

## 7.1 外设归属（DMAC 这类控制器全局资源）

DMAC 的状态寄存器与中断线是**控制器全局**的：两个核的镜像只要都初始化了同一个
DMAC（DT `status = "okay"` + 驱动 `irq_enable`），完成事件就会被先跑到的那个
ISR 清走，另一个核永远等不到回调（实测：cpu1 的 dmac1 ISR 偷走 cpu2 的
DST_TRAN，cpu2 的 dma 组必挂）。

约定：**一个 DMAC 实例只在一个核上使能**。本工程 `dmac1`/`dmac2` 归 **cpu2**
（`dma`、`spi_spif`、`pwm`、`qspi_flash` 在 cpu2；`spif1~4`/`spi3/4` 的 `dmas` 都在
cpu2 侧使能）。cpu1 侧不使能 dmac1/dmac2 中断——`test_mbedtls`/`test_otbn_selftest`
的 overlay 把 `&dmac2` 置为 `disabled`。新增使用 DMA 的测试包时，先确认目标实例由哪个
核独占，再决定包放哪一核（物理通道见 [HARDWARE.md](HARDWARE.md) §5）。

## 7.2 解耦约定（裁剪测试时必须知道）

目标：**屏蔽任何一个测试包，不得让其它包失败或占用其资源**（prot 环境资源紧张，
要分多批裁剪烧录）。落地规则：

1. 每个包的 `overlay/` 使能自己用到的 DT 节点，`conf/` 打开自己用到的 Kconfig；
   不依赖别的包顺带使能。平台层只放框架必需（console、entropy、mbox、flash 分区、
   双核引脚）与跨包共享的系统节点。
2. 新加包先自问：删掉同名/相邻包后我还剩什么没使能？能补进本包就补进本包。

**仍然存在、且必须知道的耦合**（非双核类）：

| 组合 | 耦合点 | 现状 |
|---|---|---|
| `spi` ↔ `spid` | 物理共用 spi1（spid 拿 spi1 作回环 master） | 两个包各自使能 `&spi1`，屏蔽任一不影响另一；但必须在**同一核**（cpu1） |
| `iopmp` ↔ `iopmp_probe` | 同一组 IOPMP 实例 | 寄存器级组已移除（cpu2 启动后策略锁定）；`iopmp_probe`（cpu2 主动触发越权）保留为 manual，会复位 cpu2 |
| `rtc` ↔ `rtc_timer` | 同一 RTC 硬件 | 默认只装 `rtc_timer`，`rtc` 不启用 |
| `sec_iwdg` ↔ `sec_iwdg_reset` | 同一看门狗/复位源 | 后者 destructive，`run all` 不调度 |

**双核测试**（`packs.cmake` 的 `_dual` 栏：i3c / i2c / mbox / otbn_deleg）在代码与
协议层面已经强制成对，不在此列。

## 8. 常见问题

| 现象 | 原因/处理 |
|---|---|
| `对核登记与当前源码不是同一批（core_digest ...）` | 只在 build 树里还留着对核的 `itest_peer/<peer>.json` 时发生；删掉该产物（或清 build 树）即可按静态候选构建，或重编对核 |
| `[itest] peer inventory: unavailable ...` | 启动后没取到对核清单（对核没 READY / 控制通道不通）；候选行按存在处理，不影响本核测试 |
| `itest list` 里某个对核组消失了 | 对核镜像确实没编它（静态候选被清单裁掉）；不是本核选择问题 |
| `cpu2: 0 case expected ... no peer session` | 该组没有对核执行端，正常 |
| `cpu2 results are incomplete (...)` | 看括号里 `collected/transport/identity/recv/missing`：常见是丢帧（通道满）、身份不符、或结果没到齐 |
| 所有 cpu2 组 `missing`、cpu2 心跳冻结 | 对核卡死。检查是否有人改过 IOPMP 策略（cpu2 启动后策略固定，不允许改） |
| `peer not ready after 1000 ms` | 对核没起来/没报 READY。看 cpu2 串口是否有 `[itest-cpu2] peer ready` |
| 烧录成功但起不来 | cpu1 用了普通 bin；必须 `bram_xip` 合并镜像 |
| 启动后约 2 s 周期性复位 | 遗留已武装的看门狗。平台层 `CONFIG_WDT_DISABLE_AT_BOOT=y`，包不要覆盖成 n |
