# PORTING — 与 prot 的移植适配（itest 权威）

> **权威范围**：三层分离约定、包来源、唯一判据改动（t10）、外设核归属、交付包
> 结构与命名/版本、已知差异与未决项。
> **逐步操作**见 [framework/docs/PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md)
> （搬哪些文件、平台层清单、验收清单）；物理布局见 [HARDWARE.md](HARDWARE.md)。
> 本文与 PORTING-GUIDE 分工：本文是**稳定事实的单一源**，PORTING-GUIDE 是**操作手册**。

---

## 1. 可移植判据（一句话）

`<app>/cpuN/src/test_<id>/` 整目录可原样拷到目标仓库；**装配与平台差异全部落在五处**：
`packs.cmake`、`cpuN/app.overlay`、`cpuN/prj.conf`、`cpuN/src/itest/port/`、
`cpuN/src/glue/`。测试包内不允许出现板级细节（地址/引脚/分区名）。

> **当前边界**：`apps/itest/` 下唯一 app = `driver_test`（cpu1 + cpu2）。原 `crypto_test`
> 已于 删除，源码归档在
> [docs/archive/crypto_test-2026-11-18.tar.gz](docs/archive/crypto_test-2026-11-18.tar.gz)。

---

## 2. 三层分离（prot 建议的长期同步约定）

| 层 | 内容 | 拥有者 | 同步方式 |
|---|---|---|---|
| **L0 平台层** | `boards/*.overlay`、`prj.conf`、顶层 CMake、Kconfig、分区/IOPMP/MBOX、`port/`、`glue/` | **下游** | 上游只提配置需求；下游按目标板重写 |
| **L1 用例层** | `src/test_*/**.c|.h`、`suite.yaml` | **上游** | 下游整目录覆盖 |
| **L2 补丁层** | 下游 `sync/patches/*.patch`、本地新增包（`src_local/`） | **下游** | 只增不减；上游吸收后删补丁 |

- **manifest 集合差**：上游提供「套件 → 用例名集合」，下游构建后比对 ELF 符号。
  本树实现：`framework/tools/itest_pkg/emit_manifest.py`（从构建期 `registration.json`
  导出 `itest-manifest/1`，形状 `cores.cpuN.<suite>: [case, ...]`，数据源 `source=preproc`，
  已过 Kconfig 门控，不会漂）。
- 两侧**套件模型可以不同**（我方 i2c/i3c target 是一用例一套件，prot 合并成单套件），
  **按用例名做集合运算，不必对齐套件名**：我方多出的 = prot 可裁剪/暂不装；prot 多出
  的 = 我方漏装应补。**交付时不要让我方删用例**。
- 原子补丁元数据：补丁头写 `patch-id / reason / judge-change / applies-to / invalidation`；
  `zassert`/`zassume`/`ztest_test_skip` 有增删但 `judge-change: no` 时脚本拒绝应用。
- **套件名唯一性**：同一被测模块在同一镜像内只注册一个套件；分层用**用例名前缀**表达，
  不用套件名（`platform.yaml` 建议写死这条约定）。

---

## 3. 唯一一处判据改动：t10

`mbedtls_otbn_proxy::t10_reject_unsupported_curve` 原先把「P-521 已编入」当前置；
下游为省 ROM 只开三条曲线时 `mbedtls_ecp_group_load(P-521)` 返回
`MBEDTLS_ERR_ECP_FEATURE_UNAVAILABLE` 并把 `grp->id` 重置成 `NONE`，后续 sign/verify
仍返回同一错误码 → **假 PASS**。

上游已采纳**配置自适应**写法（两份 `otbn_delegation_test.c` 都改），**期望返回码不变**：

```c
#if defined(CONFIG_MBEDTLS_ECP_DP_SECP521R1_ENABLED)
    zassert_equal(mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP521R1), 0, ...);
    zassert_equal(grp.nbits, 521, ...);
#else
    grp.id = MBEDTLS_ECP_DP_SECP521R1;   /* 仍覆盖按 grp->id 取尺寸的路径 */
    grp.nbits = 521;
#endif
```

> 注意：不能只删 `group_load` 断言——失败会把 `grp->id` 重置为 `NONE`，后续调用
> 返回同一错误码，那是假 PASS。client 与 server 两侧均已跟随。

---

## 4. 外设核归属（prot 的第一约束）

**一个外设只能在一个核使能**：SoC 外设寄存器与中断线全局共享，两核都初始化时先跑到的
ISR 清掉共享状态、另一核拿到空。DMAC 尤其致命（完成事件被偷 → 通道停 ACTIVE →
后续 `dma_config` 返回 `-EBUSY`）。物理地址/通道细节见 [HARDWARE.md](HARDWARE.md) §5、§6。

| 核 | 归它使用的外设（节选） |
|---|---|
| **cpu1（安全核）** | uart1/uart3(console)、trng1、qspi1(flash 主控)、tpm_spis1/2、sec_iwdg、pmu_iwdg、mbox、iopmp1~5、OTBN |
| **cpu2（业务核）** | uart5、i2c1~6/11、i2cf1~4、i3c11/13、adc1、sha512/sm4/sha256(calc)、**dmac1/dmac2**、spi3/spi4、spif1~4、qspi2、sdhci1、usb、app_iwdg |

→ 因此 `dma`、`spi_spif`、`pwm`、`qspi_flash` 放 **cpu2**；`spid`、`flash`、`trng`、
`sec_iwdg` 放 **cpu1**。`spi`（spi1/spi2）与 `spid` 共用 spi1，两者必须同核。
prot 的正式归属以 `记录文档/prot_cpu1_cpu2模块归属与IOPMP配置-2026-10-28.md` 为准。

> ⚠️ **port caps 地址两板不同**：`peer_shm_addr`/`ctrl_channel_index` 本板为
> `0x100BE000`/9，prot（`ls1028_evb`）为 `0x100FC000`/按 overlay；`MBOX` 本板
> `0x100BF000`、prot `0x100FD000`。移植时 `port/` 与平台 mbox 子节点必须按 prot 改
> （见 [HARDWARE.md](HARDWARE.md) §4/§8、[PORTING-GUIDE §4](framework/docs/PORTING-GUIDE.md)）。

---

## 5. 包来源（我方包 → projects 来源 → prot 去向）

| 我方包 | 来源工程 | prot 去向 | 差集/裁剪 |
|---|---|---|---|
| `test_mbedtls`（cpu1，OTBN ALT） | `projects/mbedtls_test` | cpu1 `mbedtls_otbn` | 6 条硬门控裁剪 + 3 条 SM4 → cpu2 |
| `test_mbedtls_hw`（cpu2，HW ALT，本轮新增） | `projects/mbedtls_test` | cpu2 mbedtls API 层 | hash/cipher；ECC/RSA 无硬件 ALT，不装 |
| `test_crypto_api` | `projects/crypto_api_test` | cpu2 `zephyr_crypto_hw` | **本轮移除**（用户 决定不再测 Zephyr crypto 驱动接口） |
| `test_otbn_scheme`（cpu1，本轮新增） | 原 `projects/otbn_scheme_test`（2026-12-18 合并入 `projects/otbn_test`） | — | itest 包保留原 36 例单线程版本；合并版为 3 线程并发项；ztest 栈降 8192 |
| `test_otbn_selftest` | `projects/otbn_selftest` | cpu1 `mbedtls_selftest` | 平台未编译算法模块被裁 |
| `otbn_deleg` server / client | `projects/otbn_delegation_test` | cpu1 `mbedtls_otbn` / cpu2 `mbedtls_otbn_proxy` | 压力/bench/slot 未迁 |
| `qspi_flash` | `projects/qspi_flash_test` | cpu2 `qspi_flash`（4 套件→1，34 条） | 判据不变 |
| `i3c` / `i2c` | `projects/i3c_dualcore_test` / `projects/i2c` | controller/target 半边 | target 侧一用例一套件（Q3/Q4 待 O-60） |
| `perf` / `perf_peer` / `test_otbn` | `projects/perf_test` / `projects/otbn_test` | 未迁 | 性能/口径排除；源码在 `crypto_test` 归档 |

> 完整 28 工程并入/裁剪总表见 [COVERAGE.md](COVERAGE.md)。

---

## 6. 交付包结构与命名 / 版本

**三层必须都交付**：

| 层 | 内容 | 要求 |
|---|---|---|
| **framework** | `framework/{core,common,port,cmake,tools,tests/host,docs}` | 原样交付；`LOCAL(810)` 注释按目标平台取舍 |
| **app 包** | `cpuN/src/test_<id>/`（六件套） | **整目录原样**，不改 |
| **平台层** | `packs.cmake`、`platform.yaml`、`cpuN/{app.overlay,prj.conf,CMakeLists.txt}`、`cpuN/src/itest/port/`、`cpuN/src/glue/` | 按目标板重写 |

- 命名：`itest_handoff-v<VERSION>-<date>.zip` + `.sha256`，落 `810/apps/`；默认打包
  `framework` + `driver_test` + 顶层文档，**不含** `build/`、`itest_gen/`、`__pycache__`、
  `docs/archive/**`。**sha256 以同名 `.sha256` 为准**（zip 不能内含自身最终哈希）。
- manifest 必须含 `version` / `git_commit` / `git_dirty` / `suite_counts`；
  三处版本（`VERSION` / `CHANGELOG` 首条 / `manifest.version`）不一致即拒收。
- 生成/校验命令与发布检查单见 [framework/docs/RELEASE.md](framework/docs/RELEASE.md)。

### 6.1 本轮平台层要点（移植必带）

| 项 | 内容 | 原因 |
|---|---|---|
| **cpu2 大 rodata → RAM 段** | `cpu2/src/cpu2_ram_rodata.ld`（`zephyr_linker_sources(ROM_SECTIONS ...)` + `GROUP_LINK_IN(RAM)`）：ecp_curves / catalog / spif / i2cf 共 53,732 B | cpu2 在 RAM 执行，需把只读大块移出 ROM 区；见 [HARDWARE.md](HARDWARE.md) §3.2 |
| **cpu2 `--no-relax-gp`** | `zephyr_link_libraries(-Wl,--no-relax-gp)` | 规避 gp 松弛导致的链接/运行问题 |
| **cpu2 SHA 时钟 hook** | `cpu1/src/glue/soc_clock_hook.c` 强定义 `soc_peripheral_clock_init_hook` | 跨核时钟归属（cpu1 准备时钟、cpu2 用 `NO_CLOCK_RESET`） |
| **bin 变体** | cpu1 `zephyr_flash_bram_xip_*.bin`@0x08000000；cpu2 **plain** `zephyr_flash_*.bin`@0x08100000（本轮 cpu2 476,688 B） | cpu1 XIP、cpu2 RAM 执行，镜像形态不同 |
| **SHMEM/MBOX 地址** | 本板 `0x100BE000`/`0x100BF000`，prot `0x100FC000`/`0x100FD000` | 移植须改 `peer_shm_addr` 与 mbox 子节点（见 §4） |
| **PMU RTC 归属** | cpu1 独占（cpu1 `rtc_ls` 与 `mbox` target 同核共用）；cpu2 不开 `&rtc` | cpu2 RTC ISR（`alarm_cb=NULL`）会抢清 IRQ16 |
| **OTBN 角色注册** | 对称注册（`#else ztest_test_skip`），SKIP 计入组结论（`otbn_deleg` 判 INCOMPLETE、0 FAIL，框架记账）；s12 已并回 `otbn_slot`（safe，进 run all） | 角色 case 两核注册、错误核 skip；`otbn_lock` 跨核竞争测试侧不可串行化 |
| **结果面传输重试** | `itest_peer.c` 发送重试 20×1ms→**200×2ms**，`mbox_set_enabled` 只调一次 | 防 otbn_deleg 结果回传丢失/INCOMPLETE |

---

## 7. 已知差异与未决项

### 7.1 已知坑（810 实测，prot 同样适用）

| 编号 | 现象 | 处理 |
|---|---|---|
| **#199** | 平台 `app.overlay` 在包 overlay 之后应用，把包内 `status="okay"` 冲回 `disabled`，连锁 Kconfig 降级 + 驱动头路径缺失 | 不要把 `app.overlay` 显式 append 进 `EXTRA_DTC_OVERLAY_FILE`（让 Zephyr 自动发现，包 overlay 后处理胜出）；或平台 include 之后重述 `status="okay"`。判据：最终 `zephyr.dts` 目标节点 disabled 且带只在包 overlay 出现的属性 |
| **#200** | 构建窗口内并发改源 ⇒ 先启动的构建产出旧符号 | 以 `-p always` 重编并**重取 `nm`** 再下结论 |
| **#201** | `spif1/2` cyclic DMA 只有 start 没有 stop ⇒ `dma` 失败 | `dma` 组 setup 无条件 `dma_stop` dmac1/dmac2 ch0/ch1；不换 ch2/ch3 |

### 7.2 未决项

| 编号 | 内容 | 状态 |
|---|---|---|
| **O-59** | SM4-GCM 解密认证失败后未清空调用方输出缓冲（`out_buf` 留未认证明文）；CCM/AES256-GCM 同族 | 已知驱动缺陷，**不是测试缺陷**；`crypto_api` 的唯一 FAIL，性质待拍板 |
| **O-60** | cpu2 i2c target（Q3，24→1）/ i3c target（Q4，34→1）套件合并受阻 | 阻塞原因：target dispatcher 按 `'E'` 事件调 `z_ztest_run_test_suite(<用例名>)`，依赖「一用例一套件」；本树 ztest 只有套件级运行 API，需先补 **case 级 runner**（`drvtest_run_case` 等价物）才能收敛 |

### 7.3 prot 侧未决项与我方对应

| prot 项 | 我方 |
|---|---|
| t10 修复后上板复验 | 合并固件已跑 `otbn_deleg` 25/25 |
| qspi 合并后上板复验 | 已跑 34/34（含同 boot 重复） |
| RTC 漂移窗口守卫 | 我方无 `zzz` 类套件 |
| mbedtls SM4 3 条补齐 | cpu1 mbedtls 无 SM4 ALT；cpu2 由 `mbedtls_hw` 覆盖 |
| calc 引擎归属写死 | 已写入 `driver_test/platform.yaml` 与平台注释：硬件引擎归 cpu2，cpu1 四节点 disabled，cpu1 只准备时钟 |

---

## 8. 交付前检查（摘要）

1. 两核 `west build` 通过，`--verify` 无差异。
2. `sh framework/tests/host/group/run.sh` 0 failure。
3. `emit_manifest.py` 能导出两核 manifest（缺核会报错）。
4. `make_handoff.py` 产出的 zip/sha256 与 `HANDOFF-MANIFEST.json` 一致。
5. 文档口径与现值一致（例如 `crypto_api 暂不启用` 是 历史说法，本轮已移除）。

> 逐步操作与验收清单（两核构建、烧录、`itest list/run/summary`）见
> [framework/docs/PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md)。
