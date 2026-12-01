# 新增 / 管理测试规则（apps/itest）

本文回答四件事：**怎么加一个测试、怎么停/删一个测试、写的时候必须守哪些规则、踩过的资源坑**。
工程用法见 [TEST-GUIDE.md](../../TEST-GUIDE.md)，搬运到其它板见 [PORTING-GUIDE.md](PORTING-GUIDE.md)。

---

## 0. 三条总原则

1. **一个测试 = 一个包目录**，整目录复制即用；板级细节只能出现在平台层
   （`packs.cmake`、`cpuN/app.overlay`、`cpuN/prj.conf`、`cpuN/src/itest/port/`、`cpuN/src/glue/`）。
2. **装配只有一处**：`<app>/packs.cmake` 的一行。增删测试 = 加/删目录 + 改这一行。
3. **包必须自包含**：删掉任何别的包，本包仍能编、能跑。自带自己用到的 DT 使能和 Kconfig。

---

## 1. 包目录结构（六件套）

```
cpuN/src/test_<id>/
├── CMakeLists.txt          # 固定一行：itest_pack_sources(${CMAKE_CURRENT_SOURCE_DIR})
├── suite.yaml              # 元数据 + 套件/用例类（唯一权威）
├── <source>.c / .h         # 源码（头文件平铺在包根，不要建 include/）
├── conf/<id>.conf          # 本包用到的 Kconfig（自包含）
└── overlay/<id>.overlay    # 本包用到的 DT 节点使能/属性（只允许非受保护节点）
```

包目录下**只允许** `conf/` 与 `overlay/` 两个子目录（框架生成器硬约束）。

## 2. `suite.yaml` 字段

| 字段 | 说明 |
|---|---|
| `id` | 包 id = 目录名去掉 `test_` 前缀；同核内唯一 |
| `selection_id` | `itest run <selection_id>` 的写法；**双核对的另一半写同一个值** |
| `name` / `command` | 显示名 / 历史命令名 |
| `core` | `primary`（cpu1）/ `secondary`（cpu2） |
| `sources` | 源文件列表（**不要**用通配） |
| `conf` / `overlay` | 包内路径，如 `conf/x.conf` |
| `suites` | 本包包含的 ztest 套件：`name`、`display`、`class`（safe/peer/manual/destructive/blocked）、`dispatch` |
| `execution.class` | 包级默认类；**manual/destructive/blocked 成员不会被 `itest run all` 启动**（混合组只跑 safe/peer 成员，组结论 INCOMPLETE；全 manual 组 NOT RUN） |
| `execution.dispatch` | `true` = 对核被动等总线/事件触发（I3C/I2C target 这类） |
| `execution.reset` | 复位级别（`none` / `hart` / `chip`），破坏性包必填 |
| `execution.timeout_ms` | 组超时；超时会锁存，只能复位板子解除 |
| `status` + `unblock_conditions` | 迁移状态；写了 `blocked` 就必须写至少一条 unblock 条件 |
| `budget` | ROM/RAM/栈的预估（生成器用于容量告警） |
| `interface_rev`（可选） | `{接口名: revision/口径}`：本包依赖的平台接口版本，下游据此决定能否直接装配（例：`pfr_tpm: "i2cf-relay"`, `mbedtls: "sm4-new-api"`） |
| `exclusive_engine`（可选） | 引擎名列表（如 `[sm4, sha]`）：**同一引擎的驱动层与 ALT 层**不能同时装（不同核用同一层不算冲突）；下游据此在装配期拦冲突 |

**套件名（`suites[].name`）在同一核内必须唯一**：cpu2 上 i3c target 与 i2c target
都用过 `write_8` 这类名字，撞名会在构建期 FATAL；跨核同名的 dispatch 套件建议加前缀
（如 i2c target 用 `i2c_write_8`）。

**用例名 ≠ 套件名**：ztest 的 case token 由源码里的 `ZTEST(suite, case)` 决定；
单用例套件的 token 会被框架归一成 `*`，不必手工登记。

## 3. 新增一个单核测试（步骤）

1. 复制一个现有包目录为模板（同类型的优先：普通 ztest 用 `test_flash`，带 dispatch
   用 `test_i3c_target`）。
2. 改 `suite.yaml` 的 `id` / `selection_id` / `name` / `command` / `description` /
   `core` / `sources` / `suites`。
3. 在 `overlay/` 里使能本包用到的 DT 节点；在 `conf/` 里打开本包用到的 Kconfig。
4. 在 `packs.cmake` 对应核的栏里加一行 `id`。
5. 跑 `python framework/tools/itest_pkg/cli.py --root <app> --check-all`。
6. 两核各自重编（顺序不限；`--verify` 每核都必须无差异）。
7. 上板：`itest list` 能列出、`itest run <selection_id>` 全部 PASS。

## 4. 新增一对双核测试

- 两个包分别放 `cpu1/src/test_<x>/` 与 `cpu2/src/test_<y>/`，两边 `suite.yaml` 的
  `selection_id` 写**同一个值**。
- `packs.cmake` 的 `_dual` 栏写**一行** `selection_id`（不要在两核单核栏各写一次）。
  展开时会扫两核目录，要求**恰好命中 2 个包**（命中 1 个或多个同核命中都会 FATAL）。
- 被动半边（target）把 `execution.dispatch` 设为 `true`：它不参加批量直启，由总线/事件
  携带的 test-id 在运行期调 `z_ztest_run_test_suite()`。
- 主动半边（controller）在每组开始的 `setup` 里完成自己的引脚/设备准备；不要跨核
  发引脚切换消息（见 §6）。

## 5. 停用 / 屏蔽 / 删除

| 目的 | 做法 |
|---|---|
| 整包停用 | 从 `packs.cmake` 删掉那一行（目录可保留；未选中的目录会以 `not enabled in this selection` 出现在 `itest list`，确认不要后请把目录删掉） |
| 整包删除 | 删目录 + 删 `packs.cmake` 行 |
| 屏蔽单个用例 | 用 `#if 0` / 删除该 `ZTEST`，并从对核包删掉同名 dispatch 套件与 `suite.yaml` 条目；**注释掉整块**是最常见做法（写明原因与恢复方式） |
| 只手动跑 | 把包的 `execution.class` / 用例 `class` 设为 `manual` 或 `destructive`；`itest run all` 不会启动这些成员（同组 safe 成员照跑，组结论 INCOMPLETE），`itest list` 会打 `[manual]`/`[destructive]` 标注 |
| 暂不可运行 | `class: blocked` + `status: blocked` + 写 `unblock_conditions`（`blocked` 永远不会被 `all` 调度） |

**禁止**用"改断言阈值"掩盖失败：测试失败要么是驱动问题（登记问题单），要么是用例
假设不成立（改假设并写明依据）。

## 5.1 角色 / 后端专属用例：不注册，不要 SKIP（2026-12-01）

一个用例只在本核有对应角色（server/client）或后端时才有意义时：

```c
#if defined(CONFIG_..._DELEGATION_CLIENT)      /* 只在本核编译 */
ZTEST(otbn_slot, s08_client_args)
{
        ...
}
#endif
```

- **不要**写成 `#if 角色 ... #else ztest_test_skip(); #endif`——那样用例会注册进错误核的
  catalog，在验收汇总里以 `SKIP` 出现，把组结论拖成 `INCOMPLETE`。
- 跨核 verdict 用 `suite.yaml` 的 `core` 期望集表达；每条被裁的用例必须在对核镜像上执行。
- 交付说明给出每核**预期 SKIP 数**；除人工项外应为 0。
- 完整规则见 [ITERATION.md §2.3](../../ITERATION.md#23-用例注册准则硬2026-12-01)。

## 6. 解耦规则（裁剪测试的前提）

prot 环境资源紧张，需要分批裁剪烧录，因此**屏蔽任何包都不得让其它包失败**。

1. **DT 使能放包内**：包用到的 `&node { status = "okay"; }` 写进本包 overlay；
   平台层只放框架必需（console、entropy、mbox、flash 分区、双核共享引脚）与
   多包共享的系统节点。
2. **Kconfig 放包内**：`CONFIG_SPI=y`、`CONFIG_DMA=y` 这类写在包自己的 conf；
   不要依赖另一个包的 conf 顺带打开。
3. **不共享运行期状态**：包之间不通过全局变量/共享内存传数据；跨核交互一律走框架
   控制面/结果面。
4. **平台层不替某个包使能外设**（例如 cpu2 的 dmac1/dmac2 由 dma / spi_spif 包各自声明）。
5. **两核构建互不依赖**：没拿到对核真实登记时，cpu1 把对核包按 `packs.cmake +
   suite.yaml` 静态枚举成候选行；对核启动后公布本镜像真实注册的 case 清单，
   cpu1 取回后裁掉不存在的候选。包**不需要**写任何注册代码（清单是扫 ztest
   注册表得到的）。两边选择面不一致时会由 HELLO 的装配/选择摘要拒绝。

**仍然存在、必须知道的耦合**（非双核类）：

| 组合 | 耦合点 | 现状 |
|---|---|---|
| `spi` ↔ `spid` | 物理共用 spi1（spid 用 spi1 作回环 master） | 每包各自使能 `&spi1`；屏蔽任一不影响另一；两者必须同核 |
| `iopmp` ↔ `iopmp_probe` | 同一组 IOPMP 实例 | 寄存器级组已移除（cpu2 启动后策略锁定）；`iopmp_probe` 保留为 manual（cpu2 主动触发越权 → 复位） |
| `rtc` ↔ `rtc_timer` | 同一 RTC 硬件 | 只保留 `rtc_timer`（硬件 rtc 包已删） |
| `sec_iwdg` ↔ `sec_iwdg_reset` | 同一看门狗/复位源 | 后者 destructive，`run all` 不调度 |

双核测试（`_dual` 栏的 i3c / i2c / mbox / otbn_deleg）在代码与
协议层已经强制成对，不在此列。

## 7. 外设归属与资源坑（最重要的一节）

### 7.1 一个外设只能由一个核使能

SoC 外设（SPI/I2C/I3C/DMAC/TRNG/看门狗…）的寄存器与中断线是**全局**的。两个核的镜像
都初始化同一外设时，先跑到的 ISR 会把共享状态清掉，另一个核拿到的是空状态。

- **DMAC 尤其明显**：完成状态在控制器级；两核都开中断时会互相"偷"完成事件，
  表现为"传输永远不完成 / 通道停在 ACTIVE / 后续 `dma_config` 返回 -EBUSY"。
- 实测：cpu1 的 `spi3/4`、`spif1~4` 的 `dmas` 让 cpu1 也初始化了 dmac1/dmac2，
  cpu2 的 dma 组就会随机失败；把 `dma`/`spi_spif`/`pwm` 移到 cpu2、cpu1 不使能 DMAC 后
  一切正常，`spi_flash` 的 `DMA RX timeout` 也随之消失。
- 规则：**按 prot 的模块归属表分配**（见 PORTING-GUIDE §2）；一个包要用某个外设时，
  先确认该外设由哪个核独占。

### 7.2 IOPMP 必须由驱动装载并保持使能

- `CONFIG_IOPMP_LINKEDSEMI` 不打开时，分区条目从未被编程、`MD_CFG=0`；
  此时**手工置 `MD_CFG` 等于让空表生效**，默认拒绝业务核全部访问 → 对核立刻失联。
- 正确做法：平台 `prj.conf` 打开该 Kconfig，让 SoC 驱动启动时按 DT 编程并使能；
  需要保护的镜像全程保持打开。
- 分区条目数受硬件槽位限制（本 SoC 8 槽）；新增放行规则时必须同时删掉一条不再需要的。
- cpu1 仍初始化 flash 主控（qspi1）时，iopmp2 要显式放行 `qspi1(0x40000000+4K)`。

### 7.3 I2C target 设备需要应用显式注册

`compatible = "zephyr,i2c-target-eeprom"` 的驱动 init **不自注册**。片内 target
必须在应用里调 `i2c_target_driver_register()`（SYS_INIT，晚于 I2C 驱动 init），
否则总线上无人应答，表现为"旁路写 -EIO / 读回失败"，很容易误判成接线问题。

### 7.4 IO 复用（同一组引脚两种用途）

见 TEST-GUIDE §7：平台 DTS 声明多个 `pinctrl-names` 状态，各包在**自己组的 setup**
里用原生 `pinctrl_apply_state()` 切换；组间不恢复、不做跨核开关。

### 7.5 其他高频坑

| 坑 | 说明 |
|---|---|
| 新增文件/改 conf/overlay/packs 后增量构建不生效 | 必须重新 configure（`west build -p auto`/`-p always`）；新增 `glue/CMakeLists.txt` 尤其如此 |
| 两核编译顺序 | 顺序不限。若 build 树里还留着对核的 `itest_peer/<peer>.json`，cpu1 会校验它的 `core_digest`，只重编一核会 FATAL；删掉该产物即按静态候选构建，运行期由对核清单确认 |
| 日志策略 | 平台统一 `CONFIG_LOG_PRINTK=n` + `LOG_BUFFER_SIZE=16384`；包不要再覆盖，否则 `itest list`/长行会乱序截断 |
| `__noinit` 跨复位 | cpu2 的 APP_IWDT **HART 复位会清 SRAM**，`__noinit` 存不住；跨复位判据放 cpu1（控制面 `RESET_INFO`） |
| dispatch 套件的判定时机 | 对核校验必须用 `'E'` 事件到达瞬间的**快照**，不能读实时计数（主核 10 ms 后就会发下一项） |
| 多核同名套件 | 同一核内的套件名必须唯一；跨核 dispatch 套件加前缀 |
| 组超时 | 组超时会锁存（`RESET REQUIRED`），只能复位板子；每包 `timeout_ms` 要留足 |

## 8. 手动 / 破坏性测试

- 类：`manual`（需要人工观察/特殊接线）或 `destructive`（会复位板子/改保护策略）。
- 两类都**不会被 `itest run all` 启动**（同组 safe/peer 成员仍会跑，组结论为部分覆盖的 INCOMPLETE）；`itest list` 会打 `[manual]`/`[destructive]`
  标注并提示"单独跑 `itest run <id>`，看本串口 PASS/FAIL 与 summary"。
- **结果必须可观测**：
  - 普通手动用例：串口上的 `PASS/FAIL` 行 + `itest summary`；
  - 会让对核复位的用例：由**不被复位的那个核**仲裁（cpu1 发控制请求 → 等对核
    READY → 用 `RESET_INFO` 读复位原因）。参考 `app_iwdg_reset` / `iopmp_probe`。
- 禁止把破坏性用例的判据放在会被复位的核的 `__noinit` 里。

## 9. 资源预算与裁剪

- 每个包的 `budget` 只是预估；实际以两核链接结果为准。
- 裁剪顺序：大缓冲组（如 `qspi_flash`）→ 双核 target 缓冲 → 其它；
  每次只注释一行，两核重编确认。
- cpu1 的本地验证镜像把 RAM 扩到 512 KB；**移植时按目标板实际容量重建 `app.overlay`**，
  不要沿用。

## 10. 新增包自检清单

- [ ] `--check-all` 通过（YAML/字段/路径/预算/同名检查）
- [ ] 两核 `west build` 通过，链接后 `--verify` 无差异
- [ ] `itest list` 可见，类标注正确（manual/destructive 有 `[..]`）
- [ ] `itest run <id>` 全 PASS；跨核组连续跑两次第二遍仍 PASS
- [ ] `itest run all` 不受新包影响（manual/destructive 组为 NOT RUN）
- [ ] 删掉任意一个相邻包后本包仍能编译运行（解耦自检）
- [ ] 包内没有板级硬编码（地址/引脚/分区名出现在平台层或 DT，而不是 C 代码里）
