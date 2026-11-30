# 810 测试迁移到 itest 框架（apps/itest）

> **已归档（历史迁移记录，2026-11-12/13）**：过程记录，非权威；权威事实见顶层
> [HARDWARE.md](../../../HARDWARE.md) / [PORTING.md](../../../PORTING.md)。
>
> **历史记录（2026-11-12/13）**：本文记录 810 侧迁移过程与踩坑。
> 当前的使用/新增测试/移植规则以 [README.md](../../../README.md)、[TEST-GUIDE.md](../../../TEST-GUIDE.md)、
> [ADDING-TESTS.md](../../../framework/docs/ADDING-TESTS.md)、
> [PORTING-GUIDE.md](../../../framework/docs/PORTING-GUIDE.md) 为准。

本目录是 810 侧按 prot 的 itest 框架整理的测试工程。形态与 prot 同构：

```
apps/itest/
├── framework/              # 框架本体（原样拷入 + 少量 LOCAL(810) 补丁）
├── driver_test/            # 驱动测试 app
│   ├── packs.cmake         # 唯一装配清单（三栏：_cpu1 / _cpu2 / _dual）
│   ├── platform.yaml       # 平台常量 + dtsguard 守卫表
│   ├── cpu1/{app.overlay,prj.conf,CMakeLists.txt,src/}
│   └── cpu2/{...}
└── crypto_test/            # 历史（2026-11-18 已删除，仅留痕；当时为加密测试 app）
```

> 历史（2026-11-18 已删除，仅留痕）：`crypto_test` 已删除，当前唯一 app =
> `driver_test`。本文后续涉及 `crypto_test` 的清单/计数均只作迁移背景保留。

`cpuN/src/` 下只有两类东西：

- `itest/` —— 框架装配（core/common/port + 权威表 + ELF 校验），一般不动；
- `test_<id>/` —— 一个测试包，**整目录可复制**到 prot 仓库直接使用。

## 增删一个测试

- **新增（单核）**：把 `test_<id>/` 目录拷进来，在 `packs.cmake` 对应核的栏里
  加一行 `id`。
- **新增（一对跨核）**：两半分别放 `cpu1/src/test_<x>/` 与 `cpu2/src/test_<y>/`，
  两边 `suite.yaml` 写同一个 `selection_id`，然后在 `_dual` 栏加**一行**
  `selection_id`。configure 阶段按 `selection_id` 扫两核目录自动展开到各核列表；
  只命中一侧或同核命中多个直接 FATAL。加/删一对只改这一行。
  现行 `_dual`：driver_test = `i3c` / `i3c_switch` / `i2c` / `iopmp_probe` /
  `mbox`；crypto_test = `perf`；otbn_deleg = `otbn_deleg`。
  **历史（2026-11-18 已删除，仅留痕）**：`crypto_test` 已删除；现行 `_dual`
  与包清单以 `driver_test/packs.cmake` 为准（现为 `i3c` / `i2c` / `mbox` /
  `otbn_deleg`）。
  注意：`_dual` 只做“一行装两半”，不表示两边有 `peer:` 绑定；`peer:` 是另一套
  强绑定的可选声明（`_check_dual`），本树现有包都没用它。
- **删除**：从 `packs.cmake` 删掉那一行（或整栏注释掉），再删目录。
  删掉后该包的源码、conf、overlay、套件全部离开镜像，不影响其它包。

## 包格式（六件套）

```
test_<id>/
├── suite.yaml          # 声明：id/selection_id/core/sources/suites/execution/budget…
├── <sources>.c         # 测试源码（与 projects/ 下同名文件保持一致）
├── <headers>.h         # 私有头，必须平铺在包根
├── conf/<id>.conf      # 包级 Kconfig；在 cpuN/prj.conf 之后加载，同键覆盖（搬包逐条对值）
├── overlay/<id>.overlay# 只允许非受保护节点的 &label 片段
└── CMakeLists.txt      # 一行：itest_pack_sources(${CMAKE_CURRENT_SOURCE_DIR})
```

包目录只允许 `conf/`、`overlay/` 两个子目录（多核模板包才允许 `primary/`、
`secondary/`）。

包 conf 与平台 `prj.conf` 同键冲突时的判据/检查：`qsh-test-gen` §1.9 第 10 条、
`qsh-test-validate` §1.11 第 8 条（包 conf 后加载，冲突键包赢且无告警）。

## 平台层与包的分界

- **平台层（`cpuN/app.overlay`）**：chosen / aliases / flash 分区 / IOPMP 策略 /
  MBOX 消费者 / 模块 dtsi include / 板级公共外设（gpioa、uart5 等）。
- **包 overlay**：只追加被测设备或消费者（`&trng1 { status = "okay"; }`）。
  `dtsguard` 在构建期拒绝：根片段、chosen、受保护节点、`/delete-*`、
  重定义 `reg`/`compatible`、MBOX/共享内存属性。
- 需要 `/delete-property/`（如 i2c2/i2c3 的 `pinctrl-noinit`）时，改平台层，
  不留在包里。

## 两个 app 的包清单——历史（2026-11-18 已删除 crypto_test，仅留痕）

> **历史快照（2026-11-18 迁移时）**：本表为迁入当时的包清单，**不反映 2026-11-27 最终形态**；
> 现行清单与计数以 [COVERAGE.md](../../../COVERAGE.md) 与 `driver_test/packs.cmake` 为准。
> 与最终形态的差异（本历史表未含）：新增 `otbn_race`/`sm4_hw`/`mbedtls_hw`；`crypto_api`
> 已于 2026-11-27 **停用**（下表仍列，仅留痕）；最终计数 cpu1 **31/335**、cpu2 **71/265**。

### driver_test（驱动）

| 核 | 包 | 套件数 | 来源工程 |
|---|---|---|---|
| cpu1 | rtc_timer | 1 | projects/rtc_timer_test |
| cpu1 | spid | 2 | projects/spid_test |
| cpu1 | trng | 2 | projects/trng_test |
| cpu1 | flash | 1 | projects/flash_test |
| cpu1 | sec_iwdg / sec_iwdg_reset | 2 / 2 | projects/sec_iwdg_cpu1_test |
| cpu1 | iopmp_probe（manual） | 1 | projects/iopmp_test |
| cpu1 | app_iwdg_reset（destructive） | 1 | projects/app_iwdg_cpu2_test |
| cpu1 | uart | 1 | 框架骨架自检包 |
| cpu1 | mbedtls（OTBN ALT，含 `ecdsa_alt`） | 8 | projects/mbedtls_test |
| cpu1 | otbn_selftest | 2 | projects/otbn_selftest |
| cpu1 | **otbn_scheme**（2026-11-27 新增） | 1（36 用例） | projects/otbn_scheme_test |
| cpu1 | i3c_controller（dual） | 1（33 用例） | projects/i3c_dualcore_test（controller 半边） |
| cpu1 | i2c_pure_controller（dual） | 1 | projects/i2c_test |
| cpu1 | mbox_target（dual） | 1 | projects/mbox_test |
| cpu1 | otbn_deleg_server（dual） | 1 | projects/otbn_deleg |
| cpu2 | adc_temper | 1 | projects/adc_temper_test |
| cpu2 | dma | 1 | projects/dma_test |
| cpu2 | i2cf | 1 | projects/i2cf_test |
| cpu2 | qspi_flash | 1 | projects/qspi_flash_test |
| cpu2 | pwm | 1 | projects/pwm_test |
| cpu2 | spi_spif | 2 | projects/spi_spif_test |
| cpu2 | app_iwdg | 1 | projects/app_iwdg_cpu2_test |
| cpu2 | crypto_api（zephyr crypto HW）**（2026-11-27 已停用，仅留痕）** | 5 | projects/crypto_api_test |
| cpu2 | i3c_target（dual，34 dispatch） | 34 | projects/i3c_dualcore_test（target 半边） |
| cpu2 | i2c_pure_target（dual） | 24 | projects/i2c_test |
| cpu2 | mbox_controller（dual） | 1 | projects/mbox_test |
| cpu2 | otbn_deleg_client（dual） | 1 | projects/otbn_deleg |

### crypto_test（加密）——历史（2026-11-18 已删除，仅留痕）

| 核 | 包 | 套件数 | 来源工程 |
|---|---|---|---|
| cpu1 | mbedtls | 6 | projects/mbedtls_test（硬件 ALT） |
| cpu2 | mbedtls | 8 | 同一模板包（OTBN ALT） |
| cpu2 | otbn | 5 | projects/otbn_test + projects/otbn_keygen_test |
| cpu2 | otbn_selftest | 2 | projects/otbn_selftest（**默认不装**：镜像已贴 384 KB 代码区；包目录保留，取消 packs.cmake 注释即可装） |

`mbedtls` 是多核模板包：源码只放 `cpu1/src/test_mbedtls/`，cpu2 侧由
`itest_add_pack()` 回落到 cpu1 目录；`suite.yaml` 的 `core:` 写两核，
只在 OTBN 侧存在的套件用 `cores: [secondary]` 限定。

## 暂未入套件的工程（及原因）

| 工程 | 原因 |
|---|---|
| i3c_dualcore_test | **已迁入**：cpu1 `i3c_controller` + cpu2 `i3c_target`（34 个 dispatch 套件）；rlog/test_results 已换成框架结果面 |
| i2c | 同上；且与 i3c 闭包共用引脚，二选一 |
| i3c_i2c_switch_test / mbox_test / otbn_delegation_test | 依赖旧 peer 控制通道，待 port 层落地 |
| perf_test | 性能套件依赖 perf mbox 通道与代理服务端，待 port 层 |
| crypto_api_test | 每个用例需要独立的驱动 Kconfig（互斥），一镜像装不下 |
| rtc_timer_ls_test | 与 rtc 包的 `&rtc` 状态互斥（它要求 rtc disabled） |
| eth_test | 需要外部网络对端，未纳入批量套件 |
| pwm_test | 已生成包（`tmp/pack_staging`），待合入 |

## 运行

与 prot 一致：

```
itest list
itest run <command>
itest summary
```

## 本地适配补丁

框架里所有改动都带 `LOCAL(810)` 注释，共 5 处（Windows 路径、跨盘路径、
`#` 属性名、Kconfig 门控用例的静态枚举）。详见
`.claude/plans/itest-framework-migration-2026-11-12.md`。

其中「Kconfig 门控用例的静态枚举」是 `itest_pkg/model.py` 的 `collect_ztest_cases`
+ `_eval_cond`：`ZTEST` 全在一层 `#if defined(CONFIG_*)` 里时，静态求值判不出该宏
（只信包内源码/头文件的 `#define X 0|1`）⇒ 该套件枚举为空，`--check-all` 只能按
`*` 合成 1 条/套件并告警。**真实用例数以构建期为准**：`--tables`（预处理）落盘
`itest_gen/<app>/table.json` 的 `counts`，链接后 `itest_app_verify_elf`（`--verify`）
再对 ELF 逐名核对。

## 骨架复制（以已有 app 为模板新建 app）

复制 app 时**按文件树整体拷贝**（`cpuN/{CMakeLists.txt,prj.conf,app.overlay,src/}`
连同 `src/itest/` 与 glue），再改名字。只挑 CMakeLists/overlay 拷会漏掉隐式依赖：

- `cpuN/src/tc_util_user_override.h` 不在任何显式清单里 —— 它靠
  `cpuN/src/CMakeLists.txt` 的 `zephyr_include_directories(.)` 对**整个镜像**生效，
  而 `cpuN/prj.conf` 的 `CONFIG_ZTEST_TC_UTIL_USER_OVERRIDE=y` 一开就必须存在。
  漏拷后 ztest 全库编不过（`tc_util.h` 找不到覆盖头；`target_include_directories(app …)`
  也不成立，因为必须对所有 TU 可见）。
- 判据：`cpuN/prj.conf` 有该 `CONFIG_` 行时，`cpuN/src/tc_util_user_override.h`
  必须存在。**现行只有 `driver_test` 一个 app**；复制骨架时以
  `driver_test` 为模板（历史记录曾含 `crypto_test` / `crypto_api`，二者已不在
  现树：`crypto_test` 于 2026-11-18 删除）。
- 该头文件顶部注释里的 `…/include` 是历史写法，实际包含目录就是 `cpuN/src/` 本身。

## 端口填充值（810，2os：cpu1 XIP + cpu2 RAM）

`cpuN/src/itest/port/itest_port_lsqsh_evb.c`：

| 字段 | 值 | 依据 |
|---|---|---|
| `cpu1_xip_base` | 0x08010100 | 2os_cpu1_xip 板型 XIP 入口（0x08000000 + 0x10100 头） |
| `cpu1_image_max` | 384 KB | 板级 `a_sec_image_partition` |
| `cpu2_slot` | 0x08100000 | `boot_cpu2()` 按绝对地址把 flash 搬到 0x10000000 |
| `peer_image_format` | RAW | 对核镜像是裸 bin |
| `peer_shm_addr` | 0x100BE000 | 两核 sram 末尾的保留 shmem 窗（旧套件已实测） |
| `ctrl_channel_index` | driver_test 9 / crypto_test 10（**历史：crypto_test 已删除，仅留痕；现行只有 driver_test 9**） | 板级 mbox 子节点占 0..4；driver 的 mode_ch 是第 9 个、crypto 新增的 itest_ctrl 是第 10 个 |

`peer_shm_addr` 与 `ctrl_channel_index` 两核必须逐字相同；错位是静默串道。

## 当前编译验证结果（2026-11-12）

| app | cpu1 | cpu2 |
|---|---|---|
| driver_test | 14 套件 / 181 用例，RAM 256/256 KB（100%） | 45 套件 / 132 用例，RAM 112/324 KB |
| crypto_test（历史：2026-11-18 已删除，仅留痕） | 7 套件 / 38 用例 | 13 套件 / 105 用例 |

两核均通过“生成表 vs ELF 符号”链接后强校验。
注意：driver_test cpu1 的 RAM 已 100% 用满——再加包/栈之前必须先减。

### 计数口径（2026-11-12）

上表的套件/用例数取自构建期 `--tables`（预处理）生成的
`itest_gen/<app>/table.json` 的 `counts`。`cli.py --check-all` 的静态枚举在 Kconfig 门控下会少算：`crypto_api` 的 5 个套件
全部把 `ZTEST_SUITE`/`ZTEST` 包在 `#if defined(CONFIG_CRYPTO_*)` 里，`--check-all` 显示
「5 套件 / 5 条 case」（每套件一条 `*` + 一条“全部是条件编译”WARN），而 `table.json`
cpu1 实测 **5 套件 / 44 用例**（hash_api 12、sm4_ext 16、sm4_err 6、sm4_api 5、hash_err 5）。
验收计数一律用 `table.json` / `--verify`，不要用 `--check-all` 的条数。
