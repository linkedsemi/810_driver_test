# HANDOFF-CHANGES-2026-11-16

> **已归档（2026-11-16 交付包变更记录）**：过程记录，非权威；当前交付口径见
> [PORTING.md](../../../PORTING.md) §6 与 [framework/docs/RELEASE.md](../../../framework/docs/RELEASE.md)。
>
> 相对 `itest_handoff-2026-11-13.zip`，本包（framework + driver_test + crypto_test）
的改动清单与“同步时不能整文件覆盖”的分类标注。按包内路径列；`framework/` 全量
同步时按这里逐类处理。

> 本包取代 `itest_handoff-driver_test-2026-11-16-r2.zip`（仅 driver_test 范围）。

> **历史（2026-11-18 已删除，仅留痕）**：本文中的 `crypto_test` 段落记录的是
> 2026-11-16 交付包的内容；`crypto_test` app 已于 2026-11-18 删除（归档在
> `810_driver_test/apps/itest/docs/archive/crypto_test-2026-11-18.tar.gz`）。当前唯一 app =
> `driver_test`，现行交付面以 `apps/itest/README.md` 为准。

## 1. 变更文件

### 1.1 framework —— 需整批同步

| 文件 | 类别 | 说明 |
|---|---|---|
| `core/itest_inventory.{c,h}` | **新增** | 对核用例清单的运行期协商（扫 ztest 注册表、控制面分片、装配摘要比对） |
| `core/itest_peer.{c,h}` | 框架 | 新增 `ITEST_CTRL_INVENTORY=10`；请求/应答互斥；请求携带 `ITEST_ASSEMBLY_DIGEST` |
| `core/itest_logic.{c,h}` | 框架 | 候选行裁剪（`case_active`/`group_active`）、summary 清单不可用提示、逐组即时结论 |
| `core/itest_run.c` | **语义** | `run all` = 逐父组 + 组内只启动 safe/peer；manual/destructive 只提示；批次门禁/逐组结论修正 |
| `core/itest_stage.c` | 框架 | READY 后取清单（重试 3 次），失败/摘要不符打 `LOG_ERR` |
| `core/itest_casecap.{c,h}` | 框架 | `itest_casecap_inventory_ids()`（与结果行同一 case_id 规则） |
| `common/itest_res_proto.h`、`common/itest_res_agg.c` | 框架 | `ITEST_RES_CF_OPTIONAL`：候选行缺席不算缺片 |
| `tools/itest_pkg/{cli,generate,model}.py` | 构建器 | 无对核登记时静态候选行 + `candidate` 标志；候选标志回归闸；`conf/overlay` 未声明 WARN；`--apps` 选择性打包；`<APP>_PACKS` 前缀不匹配时明确报错（不再静默退回第一个 `*_PACKS`） |
| `cmake/itest_app.cmake` | **构建入口** | 修正 CMake 宏里 `if(ARGC GREATER N)` 不可靠的问题：`--packs` 之前**从未传给生成器**（回退读文本，应用目录改名会静默丢 `_dual`）；同时修正 `itest_app_attach(<target>)` 与 `itest_app_generated_depends()` 的同一问题。另：默认**不读**对核登记（`--peer-static`，不产生 `itest_peer/`），严格路径改为 `-DITEST_USE_PEER_REGISTRATION=ON` 显式开启 |
| `tests/host/group/*`、`tests/host/stub/*`、`tests/host/latch/latch_rt.c` | 主机回归 | 更新到新批处理语义；清单收缩；补 `k_mutex`/`mbox_send const` |

### 1.2 driver_test —— 按类别处理

| 文件 | 类别 | 说明 |
|---|---|---|
| `cpu1/src/test_i3c_controller/i3c_dualcore_test_protocol.h` | 测试宏 | `I3C_TEST_EN_MULTI_MSG_SHORT_READ 1→0`（CHG-001） |
| `cpu2/src/test_i3c_target/i3c_dualcore_test_protocol.h` | 同上 | 同上 |
| `cpu2/src/test_i3c_target/i3c_target_test.c` | 测试代码 | 三处 `#if I3C_TEST_EN_MULTI_MSG_SHORT_READ` |
| `cpu2/src/test_i3c_target/suite.yaml` | **装配声明** | 删除 `multi_msg_short_read` 条目。**不要整文件覆盖**：prot 的 `overlay:` 与 810 不同 |
| `cpu2/src/test_spi_spif/overlay/spi_spif.overlay` | 平台/装配 | CHG-002：`&spif1..4` 补 `index = <0..3>` |
| `cpu1/src/test_i2c_pure_controller/{i2c_pure_master.c,i2c_pure_test_protocol.h,suite.yaml}` | 测试代码 | `I2C_WAVE_ROUNDS 100→20`；多 restart 用例暂时屏蔽 |
| `cpu2/src/test_i2c_pure_target/{i2c_pure_target.c,i2c_pure_test_protocol.h}` | 测试代码 | 同上（target 侧） |
| `cpu1/src/test_app_iwdg_reset/`、`cpu2/src/glue/app_iwdg_reset.c` | 测试包 | cpu1 经控制面让 cpu2 的 app_iwdg 复位并核对 RESET_INFO |
| `packs.cmake`（cpu1） | 装配 | **移除 `iopmp` 组**：IOPMP 在 cpu2 启动后由 SoC 驱动固定使能，不允许再改寄存器；`iopmp_probe`（只做越权访问探针）保留为手动组 |

### 1.3 crypto_test ——历史（2026-11-18 已删除，仅留痕）

| 文件 | 类别 | 说明 |
|---|---|---|
| `cpu1/prj.conf`、`cpu1/src/test_perf/conf/perf.conf`、`cpu1/src/test_otbn/conf/otbn_cpu1_otbn_test.conf` | **归属** | cpu1 关闭 `MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT` / `MBEDTLS_CIPHER_AES_LINKEDSEMI`：硬件 SM4/AES 只归 cpu2，双核 mbedtls 同跑会抢同一 calc 引擎（`HAL_SM4_KeyExpansion` 卡死） |
| `cpu2/prj.conf` | 资源 | `MBEDTLS_HEAP_SIZE` 16→24 KB：软件 RSA-4096 modexp 的 MPI 分配需要 |
| `cpu1/src/test_otbn/otbn_test.c` | 测试代码 | `otbn_get_random()` 改用 `entropy_get_entropy_isr(..., ENTROPY_BUSYWAIT)`（trng1 阻塞 pipe，#191） |
| `cpu1/app.overlay` | 平台 | `test_scratch_partition` 移到 `0x200000..0x280000`（旧位置与 0x88000 的 cpu1 XIP 镜像重叠） |
| `cpu1/src/test_perf/{perf_crypto.c,perf_common.h,perf_telemetry.c,perf_flash.c}`、`cpu2/src/test_perf_peer/perf_peer_main.c` | 测试代码 | perf 合并为每个套件一个 ztest；输出加 `[cpu1]`/`[cpu2]` 前缀；只保留 OTBN + 硬件加速；RSA 模幂 1024/2048/4096；代理 op 显式命名 |
| `packs.cmake`、`cpu1/src/test_uart/`（删除） | 装配 | 移除 uart 骨架自检包 |

### 1.4 顶层文档

`TEST-GUIDE.md`、`ADDING-TESTS.md`、`PORTING-GUIDE.md`、`README.md`、
`810-MIGRATION.md` 已同步到新语义。新增本文件。

## 2. 同步时不要整文件覆盖的字段/文件

| 类别 | 文件/字段 | 原因 |
|---|---|---|
| 装配声明 | 各包 `suite.yaml` 的 `overlay:` / `conf:` | 各宿主环境的 DT 分层不同；空声明会静默丢包内 overlay（生成器现在打 WARN） |
| 平台层 | `cpuN/app.overlay`、`cpuN/prj.conf`、`cpuN/CMakeLists.txt`、`src/itest/CMakeLists.txt`、`glue/CMakeLists.txt` | 目标板的节点/引脚/内存/日志策略不同 |
| 选择面 | `packs.cmake`、`platform.yaml` | 目标工程的包集合与资源预算不同 |
| 驱动降级 | `i2cf_test.c`、`i2cf_enum.c`、`spif_mode_compat.c`、`spif_test.c`、`qspi_flash_test.c`、`flash_test.c`、`pwm.overlay` | 驱动 API 版本/引脚状态数不同 |

## 3. 对 prot 2026-11-16 反馈的处理

| 项 | 处理 |
|---|---|
| 2.1 host 测试 3 红 | **新语义确认 = 逐父组 + 组内只跑 safe/peer**（不是“一次 40 条”）。`run_driver.c` 改为累计期待数；qspi/anon/crypto fixtures 与其对齐；`framework/tests/host/group/run.sh` 现在 **0 failure** |
| 2.2 `suite.yaml` 空 overlay | 已采纳：生成器对“目录里有 conf/overlay 文件但未声明”打 WARN；`PORTING-GUIDE.md` 增加硬规则一行 |
| 3.1 运行期一致性 | 清单请求携带 `ITEST_ASSEMBLY_DIGEST`；对核不一致返回 `-EPROTO`，cpu1 打 `LOG_ERR ... mixed images -- reflash both cores` |
| 3.2 失败/超限可见性 | 协商失败改为 `LOG_ERR`；`itest summary` 增加 `peer inventory unavailable; peer candidate rows were not trimmed` 一行；`CHUNK=4` 受 16 字节 `reserved` 上限，后续按帧长/合并另议 |
| P3 变更清单 | 本文件 |
