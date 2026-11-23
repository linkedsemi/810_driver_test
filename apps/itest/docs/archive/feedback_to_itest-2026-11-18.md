# 关于 driver_test / crypto_test 同步：prot 侧 cpuX_drv_test 的差异说明与长期同步方案

| 项 | 内容 |
|---|---|
| 日期 | 2026-11-18 |
| 对象 | itest（`apps/itest/driver_test`、`apps/itest/crypto_test`）维护方 |
| 来源 | prot 侧 `apps/cpu1_drv_test` / `apps/cpu2_drv_test` 维护方 |
| 上游基线 | 2026-11-13 交付包 + 11-16 回补（当前上游树） |
| 回复方式 | 直接在本文批注；或按 §4 清单改上游，我们下一轮同步后自动收敛 |

## 0. 结论摘要

1. **用例判据基本没动**。两侧 14 个源码文件有差异，其中 13 个属"装配 / 同步 / 文本 / 等价重写"，
   只有 1 处真正改了断言形状（`mbedtls_otbn_proxy::t10_reject_unsupported_curve`），原因见 §2.5：
   上游 `prj.conf` 开了 `CONFIG_MBEDTLS_ECP_ALL_ENABLED=y`，把"用例依赖某条曲线被编入"这个隐含前提
   掩盖了，下游一旦为 ROM 裁剪就必挂。
2. **三处套件模型不一致**，建议上游采纳我们这边已经落地的形态：`i2c` target 24 个套件 → 1 个、
   `i3c` target 34 个套件 → 1 个、`qspi_flash` 4 个套件 → 1 个。用例数一条不少，判据一字不改，
   只是把"一个协议项一个套件"改成"一个套件内多条用例"，dispatcher 用名字拉起。
3. **长期同步建议改成"三层分离 + manifest 契约 + 原子补丁"**（§5）。目标是把同步从
   "人工逐文件 diff 两个仓库"变成"脚本跑一遍 + 集合差校验"，并且能在 CI 里卡住"上游偷偷改了判据"
   和"上游加了用例我们漏装"这两类事故。

---

## 1. 两侧现状对账（口径：ELF，不看申报值）

数字取自构建产物的符号表，不是 `suite.yaml` 申报：

```bash
nm zephyr.elf | grep 'z_ztest_suite_node_stats_'   # 套件
nm zephyr.elf | grep ' z_ztest_unit_test__'        # 用例
```

### 1.1 CPU2（`cpu2_drv_test`，18 套件 / 276 用例）

| 套件 | 用例 | 来源包 | 备注 |
|---|---:|---|---|
| `aaa_rtc_setup` | 1 | `test_rtc` | 本地新增（首尾 RTC 漂移对） |
| `adc_temper` | 10 | `test_adc_temper` | |
| `app_iwdg` | 16 | `test_app_iwdg` | |
| `dma` | 7 | `test_dma` | 共享 ch0/ch1，setup 内 `dma_stop` 清场 |
| `gpio_suite` | 2 | `test_gpio` | 本地新增（两核共用 IO，只在本核测） |
| `i2c` | 24 | `test_i2c_pure_target` | **已合并 24→1** |
| `i2cf` | 19 | `test_i2cf` | |
| `i3c` | 34 | `test_i3c_target` | **已合并 34→1** |
| `iopmp_probe` | 1 | `test_iopmp_probe` | 本地新增，排自跑末位 |
| `mbedtls_otbn_proxy` | 27 | `test_otbn_deleg_client` | |
| `mbox_ctrl` | 3 | `test_mbox_controller` | `[manual]`，由对核事件拉起 |
| `pwm` | 12 | `test_pwm` | |
| `qspi_flash` | 34 | `test_qspi_flash` | **本轮 4 套件合并为 1** |
| `spi_filter_suite` | 5 | `test_spi_filter` | 本地新增 |
| `spi_flash` | 11 | `test_spi_spif`（`spi_flash.c`） | 与 qspi 无关：spif3→spi4→flash4_0 |
| `spif` | 25 | `test_spi_spif`（`spif_test.c`） | |
| `zephyr_crypto_hw` | 44 | `test_crypto_api` | 由 `crypto_test` 迁入 |
| `zzz_rtc_drift` | 1 | `test_rtc` | 带 180 s 窗口守卫 |

合计 **18 / 276**。合并前是 21 / 276（三个被合并的 `qspi_flash_*` 套件节点消失）。

### 1.2 CPU1（`cpu1_drv_test`，17 套件 / 249 用例）

| 套件 | 用例 | 来源包 |
|---|---:|---|
| `aaa_rtc_setup` / `zzz_rtc_drift` | 1 / 1 | `test_rtc` |
| `flash` | 10 | `test_flash` |
| `i2c_pure_ctrl` | 23 | `test_i2c_pure_controller` |
| `i3c` | 33 | `test_i3c_controller` |
| `mbedtls_otbn` | 71 | `test_mbedtls` |
| `mbedtls_selftest` | 13 | `test_mbedtls_selftest` |
| `mbox_target` | 3 | `test_mbox` |
| `rtc_timer` | 15 | `test_rtc_timer` |
| `sec_iwdg` / `sec_iwdg_boundary` | 5 / 19 | `test_sec_iwdg` |
| `spi` / `spid` | 18 / 10 | `test_spid` |
| `trng0` / `trng1` | 9 / 15 | `test_trng` |
| `uart` | 1 | `test_uart` |
| `wdt_suite` | 2 | `test_wdt`（本地新增） |

实板最近一轮：**249 tests / 248 passed / 0 failed / 1 skipped / 213.9 s**，
唯一跳过项是 `zzz_rtc_drift`（原因见 §6.3，属我们这边的窗口守卫，不是用例缺陷）。

---

## 2. 我们对上游代码做了什么

按"性质"分四类，没有第五类。

### 2.1 删减：未搬 / 未编译

| 位置 | 内容 | 理由 |
|---|---|---|
| 两核 `src/itest`、`src/include`、`src/glue` | itest runner / 控制面 / 目录表 | `cpuX_drv_test` 是**平铺单 app 镜像**，不带 runner；由 `main.c` + `drvtest_manual.c` 提供 shell 与自跑编排 |
| cpu1 `arot_cert` / `arot_cpu1_mbx` / `arot_cpu1_update` / `arot_cpu2_boot` / `arot_rot_init` / `arot_rot_slot` / `arot_sap_boot` / `cpu1_boot_stage.c` / `arot_heap.*` | 9 项 arot 启动链 | 启动链由 arot2-app 自己的 arot 提供，镜像里只留测试 |
| cpu1 `test_iopmp`、`test_iopmp_probe` | IOPMP 配置型用例 | 本板 IOPMP 布局由平台 overlay 独占，测试侧只保留 cpu2 的只读探针 `iopmp_probe` |
| cpu1 `test_crypto`、`test_dma`、`test_otbn`；cpu2 `test_crypto` | 目录保留、`add_subdirectory` 注释 | `test_otbn` 与 `test_crypto` 的能力已被 `test_mbedtls` / `test_crypto_api` / `test_otbn_deleg_*` 覆盖；`test_dma` 归 cpu2 |
| crypto_test 侧 `test_perf`、`test_perf_peer` | 未迁 | 性能套件的判据是"耗时阈值"，与 `cpuX_drv_test` 的"功能全绿"目标不同源；需要时单独出镜像 |
| crypto_test 侧 `test_otbn_selftest` / `test_otbn` 原始套件 | 未直接编入 | 等价能力落在 `mbedtls_selftest`（13 条）与 `mbedtls_otbn`（71 条） |

> 说明：`test_mbedtls` 的 `suite.yaml` / `conf/` / `overlay/` 目录我们**保留了**（未被上游
> `itest_pkg` 消费也无害），这样上游若调整 conf 内容，同步时能直接看到差异。

### 2.2 平台适配：改配置，不改用例

| 项 | 我们做的 | 上游若照做会怎样 |
|---|---|---|
| `prj.conf` 曲线裁剪 | cpu2 只开 `SECP256R1` / `SECP384R1` / `SM2`，省 ~384 KB ROM；`ECP_ALL_ENABLED` 关 | 上游开 `ECP_ALL` 时用例看不到这个前提（见 §2.5） |
| cpu2 QSPI 引脚 | overlay 给 `&qspi2` 补 `pinctrl-0`（缺了会整组崩溃） | 上游板不同，属平台事实，不必同步 |
| calc 引擎归属 | cpu1 overlay 把四个 calc 节点保持 `disabled` | 两核同时开 calc 引擎，cpu2 的 21 条 SM4 用例会失败（IRQ 52 被 cpu1 抢） |
| i2cf API 版本差 | 5 参 → 3 bool 的调用**加 `#if 0` 保留上游原样**，改由本包内 compat 层适配 | 上游驱动升级后把 `#if 0` 打开即可，不用重新找差异 |
| spif 四态 pinctrl | 新建 `spif_mode_compat.c` 映射到本板三态；不可表达的组合返回 `-EINVAL` 并 `#if 0` 留原断言 | 同上 |

### 2.3 装配层替代：去 runner 带来的连带改动

去掉 itest runner 后，原来由 runner 提供的三件事要在测试侧自己补：

1. **自跑编排**：`drvtest_auto_dual_run()` 按固定次序拉起套件，`[manual]` 套件（`i2c` / `i3c` /
   `mbox_ctrl`）用 `z_ztest_run_test_suite()` 显式拉起（该 API 不查 predicate）。
2. **逐项配对同步**：新增 `pair_sync.c`，cpu2 每跑完一项在 mbox ch2 发 `{'M', case_id}`，
   cpu1 的 `mbox_target` 对应项先 `pair_sync_mbox_wait(case_id)` 再读快照。判据没变，
   只是把"runner 保证的先后顺序"换成"测试自己等"。
3. **组结束通告**：新增 `'G'` 帧。原来"整组跑完"是 runner 才知道的事实，现在由主动侧
   （cpu1 的 i2c/i3c controller）显式下发，对核收到后才放行闸门（见 §2.4 B 类）。
4. **列表与单跑**：`drvtest list` / `drvtest run <suite>[:<case>]` 由 `drvtest_manual.c` 提供，
   与 cpu1 同构（扁平字母序 + `[manual]` 后缀 + 少数易混行尾注）。

### 2.4 用例源码改动清单（逐文件）

差异行数用 `diff -u --strip-trailing-cr` 计（必须加 `--strip-trailing-cr`，否则 CRLF/LF
差异会把整文件染红，例如 `spif_test.c` 会从 8 行变成 2066 行）。

**A 类：套件合并（§3 详述）**

| 核 | 文件 | 差异行 | 内容 |
|---|---|---:|---|
| cpu2 | `test_qspi_flash/qspi_flash_test.c` | 174 | 4 套件 → 1 + after 钩子 + 34 条改名 |
| cpu2 | `test_qspi_flash/qspi_flash_test.h` | 4 | 注释里对用例名的引用（`qspi_flash_id.jedec_id_*` → `qspi_flash::id_jedec_id_*`） |
| cpu2 | `test_i2c_pure_target/i2c_pure_target.c` | 178 | 24 套件 → 1 + dispatcher 改 `drvtest_run_case()` + 组结束帧处理 |
| cpu2 | `test_i3c_target/i3c_target_test.c` | 107 | 34 套件 → 1 + 同上 |

**B 类：组结束帧 `'G'`（去掉 runner 后的必要补偿）**

原来"整组跑完了"由 runner 知道；现在没人知道，只能由主动侧显式通告，否则对核会永久卡在闸门上。

| 核 | 文件 | 差异行 | 内容 |
|---|---|---:|---|
| cpu1 | `test_i3c_controller/i3c_controller_test.c` | 27 | 新增装配闸门 + `i3c_ctrl_send_group_end()`（重试 3 次，帧丢了会让对核卡死） |
| cpu1 | `test_i3c_controller/i3c_controller_test.h` | 5 | 接口声明 |
| cpu1 | `test_i2c_pure_controller/i2c_pure_master.c` | 14 | 组结束下发 |
| cpu1 | `test_i2c_pure_controller/i2c_pure_test_protocol.h` | 6 | `CMD_TEST_GROUP_END = 'G'` |
| cpu2 | `test_i2c_pure_target/i2c_pure_test_protocol.h` | 11 | `'G'` 定义 + "不能用某个 case 当哨兵"的说明 |
| cpu2 | `test_i3c_target/i3c_dualcore_test_protocol.h` | 6 | 同上 |

> 为什么不能用"最后一条用例"当哨兵：ztest 的用例执行序由链接段名字序决定，
> 源码里排在最后的 `speed_matrix` 不一定最后执行。这条在上游如果不改，runner 在时看不出来，
> 一旦有人单跑或换链接序就会踩。

**C 类：逐项配对同步（去掉 runner 后的必要补偿）**

| 核 | 文件 | 差异行 | 内容 |
|---|---|---:|---|
| cpu2 | `test_mbox_controller/mbox_controller_test.c` | 40 | 每项跑完发 `{'M', case_id}`（ch2） |
| cpu2 | `test_mbox_controller/mbox_test_protocol.h` | 12 | 配对帧常量 |
| cpu1 | `test_mbox/mbox_target_test.c` | 41 | 对应项先 `pair_sync_mbox_wait(case_id)` 再读快照 |
| cpu1 | `test_mbox/mbox_test_protocol.h` | 12 | 同上 |

**D 类：共享资源清场**

| 核 | 文件 | 差异行 | 内容 |
|---|---|---:|---|
| cpu2 | `test_dma/dma_test.c` | 64 | setup 加 `dma_stop(ch0/ch1)`；回调下标 `id<2` → `id==ch0/ch1`（**等价重写**） |

> dmac1 的 ch0/ch1 在 DT 里归属 spif1/spif2，`spi_filter_suite` 启动的是 cyclic DMA
> （驱动只有 start 没有 stop），通道会永久停在 `DW_DMA_ACTIVE`。不换通道（换到 ch2/ch3 时
> `test_dma_lli_chain` 实测失败），而是在 setup 里回收。

**E 类：断言消息 ASCII 化（仅文本，判据表达式逐字未变）**

| 核 | 文件 | 差异行 |
|---|---|---:|
| cpu1 | `test_spid/spi_test.c` | 128 |
| cpu2 | `test_spi_spif/spi_flash.c` | 44 |
| cpu2 | `test_spi_spif/spif_test.c` | 8 |
| cpu2 | `test_i2cf/i2cf_test.c` | 4 |
| cpu2 | `test_i2cf/i2cf_enum.c` | 4 |
| cpu1 | `test_spid/spid_test.c` | 4 |

> 这一类的 diff 会全部落在 `zassert_*(cond, "消息")` 的**第二/第三个参数**上，`cond` 与
> 期望值不变。§5.4 的"判据护栏"就是为这类情况设计的：`zassert` 行确有增删，
> 但补丁声明 `judge-change: no` 并附逐行核对结论即可放行。


### 2.5 唯一一处判据改动（必须让上游知道）

**现象**：`cpu2_drv_test` 上 `mbedtls_otbn_proxy::t10_reject_unsupported_curve` 恒失败。

**根因**：用例原本把"P-521 已编入"当作前置条件：

```c
zassert_equal(mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP521R1), 0,
              "P-521 group failed to load");
```

而下游为省 ROM 只开了三条曲线，`mbedtls_ecp_group_load()` 落进
`library/ecp_curves.c` 的 `default:` 分支，返回 `MBEDTLS_ERR_ECP_FEATURE_UNAVAILABLE`，
`grp->id` 被重置为 `NONE`。上游 `crypto_test/cpu2/prj.conf` 有
`CONFIG_MBEDTLS_ECP_ALL_ENABLED=y`，所以看不到这个问题。

**我们的处理**：用例改为配置自适应，**期望返回码一个字没改**：

```c
#if defined(CONFIG_MBEDTLS_ECP_DP_SECP521R1_ENABLED)
        zassert_equal(mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP521R1), 0,
                      "P-521 group failed to load");
        zassert_equal(grp.nbits, 521, "P-521 nbits=%u", (unsigned)grp.nbits);
#else
        /* 未编入时合成 group 身份：仍要覆盖"按 grp->id 取曲线尺寸"这条路径 */
        grp.id = MBEDTLS_ECP_DP_SECP521R1;
        grp.nbits = 521;
#endif
        /* 下面 sign / verify 断言 MBEDTLS_ERR_ECP_FEATURE_UNAVAILABLE：原封不动 */
```

**注意**：不能只删掉 `group_load` 断言。失败的 `group_load` 会把 `grp->id` 重置成 `NONE`，
后续 `sign/verify` 依然返回同一个错误码 —— 那是**假 PASS**，根本没验证
"代理桩按 `grp->id` 反查曲线长度、超出 48 字节缓冲就拒"这条真正的缺陷路径。

**建议上游**：把这条用例的写法直接采纳（两分支），这样下游无论开不开 `ECP_ALL` 都成立。

---

## 3. 三处套件模型收敛（我们已落地，建议上游同步）

统一规则：**一个被测模块 = 一个套件；组内用用例名前缀分块，前缀字典序 = 执行序。**
用例名对 dispatcher 仍可直接按协议项名匹配（`drvtest_run_case()` / `z_ztest_run_test_suite()` 的
用例级拉起），所以"合并套件"不影响逐项点名执行。

### 3.1 `qspi_flash`：4 套件 → 1 套件（34 条）

注册从 4 个 `ZTEST_SUITE()` 收敛为 1 个，频率恢复从"每个用例都跑一遍"改成"改过频率才恢复"：

```c
static bool calib_freq_dirty;   /* calib_set_freq_* 在 set_freq 之前置位 */

static void qspi_flash_after(void *fixture)
{
        ARG_UNUSED(fixture);
        if (!calib_freq_dirty) {
                return;      /* 不动频率的用例：不多跑一次 re_init / 时序校准 */
        }
        calib_freq_dirty = false;
        (void)spi_nor_set_freq(flash_dev, QSPI_FLASH_MAX_FREQ);
        (void)spi_nor_re_init(flash_dev);
}

ZTEST_SUITE(qspi_flash, NULL, NULL, NULL, qspi_flash_after, NULL);
```

`ZTEST_SUITE` 第 5 个参数是 **每个用例后**的钩子（`ztest.c` 的 `run_test()` 在
`TEST_PHASE_AFTER` 调 `suite->after(data)`），断言失败也会执行，因此 `calib_*` 跑挂不会把
坏频率留给后面的 `id_*` / `rw_*` / `stg_*`。

34 条改名对照（`旧套件::旧用例 → 新套件::新用例`）：

| # | 旧 | 新 |
|---:|---|---|
| 1 | `qspi_flash_id::jedec_id_match` | `qspi_flash::id_jedec_id_match` |
| 2 | `qspi_flash_id::jedec_id_cached` | `qspi_flash::id_jedec_id_cached` |
| 3 | `qspi_flash_id::jedec_id_null_arg` | `qspi_flash::id_jedec_id_null_arg` |
| 4 | `qspi_flash_id::get_parameters` | `qspi_flash::id_get_parameters` |
| 5 | `qspi_flash_id::sfdp_header` | `qspi_flash::id_sfdp_header` |
| 6 | `qspi_flash_id::size_runtime` | `qspi_flash::id_size_runtime` |
| 7 | `qspi_flash_id::line_width_set` | `qspi_flash::id_line_width_set` |
| 8 | `qspi_flash_id::four_byte_mode_unknown_mfr` | `qspi_flash::id_four_byte_mode_unknown_mfr` |
| 9 | `qspi_flash_rw::erase_sector_all_ff` | `qspi_flash::rw_erase_sector_all_ff` |
| 10 | `qspi_flash_rw::write_read_len1` | `qspi_flash::rw_write_read_len1` |
| 11 | `qspi_flash_rw::write_read_len255` | `qspi_flash::rw_write_read_len255` |
| 12 | `qspi_flash_rw::write_read_len256` | `qspi_flash::rw_write_read_len256` |
| 13 | `qspi_flash_rw::write_read_len4096` | `qspi_flash::rw_write_read_len4096` |
| 14 | `qspi_flash_rw::write_read_len8192` | `qspi_flash::rw_write_read_len8192` |
| 15 | `qspi_flash_rw::erase_unaligned_addr_rejected` | `qspi_flash::rw_erase_unaligned_addr_rejected` |
| 16 | `qspi_flash_rw::erase_non_sector_multiple_rejected` | `qspi_flash::rw_erase_non_sector_multiple_rejected` |
| 17 | `qspi_flash_rw::read_past_end_rejected` | `qspi_flash::rw_read_past_end_rejected` |
| 18 | `qspi_flash_rw::write_past_end_rejected` | `qspi_flash::rw_write_past_end_rejected` |
| 19 | `qspi_flash_stg::stg_cmd_wren_ok` | `qspi_flash::stg_cmd_wren_ok` |
| 20 | `qspi_flash_stg::raw_read_1_1_1_ok` | `qspi_flash::stg_raw_read_1_1_1_ok` |
| 21 | `qspi_flash_stg::raw_read_1_1_4_ok` | `qspi_flash::stg_raw_read_1_1_4_ok` |
| 22 | `qspi_flash_stg::raw_read_1_4_4_ok` | `qspi_flash::stg_raw_read_1_4_4_ok` |
| 23 | `qspi_flash_stg::mode_222_rejected` | `qspi_flash::stg_mode_222_rejected` |
| 24 | `qspi_flash_stg::stg_write_len_4096_accepted` | `qspi_flash::stg_write_len_4096_accepted` |
| 25 | `qspi_flash_stg::stg_write_len_4097_rejected` | `qspi_flash::stg_write_len_4097_rejected` |
| 26 | `qspi_flash_stg::stg_reg_read_len_4097_rejected` | `qspi_flash::stg_reg_read_len_4097_rejected` |
| 27 | `qspi_flash_stg::stg_read_chunked_over_4096` | `qspi_flash::stg_read_chunked_over_4096` |
| 28 | `qspi_flash_stg::spi_transceive_notsup` | `qspi_flash::stg_spi_transceive_notsup` |
| 29 | `qspi_flash_calib::calib_status_null` | `qspi_flash::calib_status_null` |
| 30 | `qspi_flash_calib::calib_status_expected` | `qspi_flash::calib_status_expected` |
| 31 | `qspi_flash_calib::set_freq_above_max_rejected` | `qspi_flash::calib_set_freq_above_max_rejected` |
| 32 | `qspi_flash_calib::set_freq_below_min_rejected` | `qspi_flash::calib_set_freq_below_min_rejected` |
| 33 | `qspi_flash_calib::set_freq_boundary_6m25_accepted` | `qspi_flash::calib_set_freq_boundary_6m25_accepted` |
| 34 | `qspi_flash_calib::set_freq_zero_silent` | `qspi_flash::calib_set_freq_zero_silent` |

> **一条澄清**：名单里若出现 `spi_flash_calib`，那是 `qspi_flash_calib` 的笔误。
> 本板 `spi_flash`（spif3 → spi4 → flash4_0，走 `DT_ALIAS(spifilter)` / `DT_ALIAS(spiflash)`）
> 与 `qspi2` 是两套硬件，`test_spi_spif/` 目录里没有任何 calib 代码；我们从 11-18 的
> 三个镜像产物里查过，`spi_flash_calib` 套件节点数为 0。

### 3.2 `i2c`：24 个单用例套件 → 1 套件（24 条）

上游形态：`ZTEST_SUITE(i2c_pins ...)`、`ZTEST_SUITE(i2c_burst_rw ...)` … 一个协议项一个套件，
dispatcher 按 `'E'` 事件里的 test_id 调 `z_ztest_run_test_suite()`。

我们的形态：`ZTEST_SUITE(i2c, drvtest_skip_at_boot, ...)`，用例名 == 协议项名
（`i2c_test_names[]` 的字符串值，**必须逐字符一致**，这是 dispatcher 的名字匹配依赖），
dispatcher 改调 `drvtest_run_case(suite, case)` 只拉起一条。
另加 `CMD_TEST_GROUP_END` → `'G'` 帧，把"组结束"排进事件队列尾部（不能就地放行，
否则会插到还没处理的 `'E'` 前面）。

### 3.3 `i3c`：34 个单用例套件 → 1 套件（34 条）

同上。cpu1 侧 `i3c` 已有 33 条（`I3C_TEST_COUNT` 35 条中 2 条由编译开关关闭），两核结构对得上。

### 3.4 建议上游的命名规则（写进 `suite.yaml` 注释即可）

| 组 | 套件名 | 用例名前缀 | 执行序 |
|---|---|---|---|
| QSPI NOR | `qspi_flash` | `calib_` → `id_` → `rw_` → `stg_` | 前缀字典序 |
| I2C target | `i2c` | 无前缀，用例名 == 协议项名 | ztest 名字序，由 dispatcher 逐条拉起 |
| I3C target | `i3c` | 无前缀，用例名 == 协议项名 | 同上 |

---

## 4. 请上游同步的改动（可直接执行，按优先级）

| # | 改动 | 文件 | 影响 |
|---:|---|---|---|
| Q1 | qspi 4 套件合并为 1，34 条按 §3.1 改名 | `cpu2/src/test_qspi_flash/qspi_flash_test.c`、`suite.yaml` 的 `suites:` 段（4 项 → 1 项） | 下游同步时可直接吃；`drvtest list` / itest 目录表由 4 行变 1 行 |
| Q2 | `t10_reject_unsupported_curve` 改配置自适应 | `cpu2/src/test_otbn_deleg_client/otbn_delegation_test.c` | 下游裁剪曲线不再必挂；断言码不变 |
| Q3 | i2c target 24 套件合并为 1 | `cpu2/src/test_i2c_pure_target/i2c_pure_target.c`、`suite.yaml` | 与 cpu1 的 `i2c_pure_ctrl` 对称 |
| Q4 | i3c target 34 套件合并为 1 | `cpu2/src/test_i3c_target/i3c_target_test.c`、`suite.yaml` | 同上 |
| Q5 | 主机契约测试跟随套件名收敛 | `framework/tests/host/group/run_qspi.c`（`suites` 表、`suite_row_is("qspi_flash_id", "PASS (8/8)")` 等约 30 处）、`framework/tools/itest_pkg/selftest.py:1301-1310` | 上游自己的 host 回归会红，需要同步改期望 |
| Q6 | 行尾统一 + `.gitattributes` | 两侧 `src/test_*/**`、新增 `*.c text eol=lf` / `*.h text eol=lf` | 否则下游 `diff` 全红（我们这边目前是 CRLF，上游是 LF，`spif_test.c` 差异从 8 行虚增到 2066 行） |
| Q7 | `suite.yaml` 的 `suites:` 段补 `cases:`（精确到用例名） | 每个包的 `suite.yaml` | 下游可以做"集合差"校验，见 §5.2 |

Q5 的细节（供上游直接改）：`run_qspi.c` 里这些位置绑了旧套件名 ——
`qspi_id_tests/qspi_rw_tests/qspi_stg_tests/qspi_calib_tests` 四张表、
`G(pc->group)->suites` 的四项 `strstr` 断言、`suite_row_is("qspi_flash_id", "PASS (8/8)")`
一类的行内容期望、`host_set_test_fail("qspi_flash_id", "sfdp_header")` 与
`logical_row_is("qspi_flash_id/sfdp_header", ...)`。合并后这些应变成一条
`qspi_flash` 行 + 34 条逻辑用例行。

---

## 5. 长期同步升级方案（核心建议）

现状痛点很具体：我们这 14 个差异文件是"人工逐个 diff + 手改"出来的，每轮上游一改，
就要重新判断哪些差异还在、哪些已经没意义。目标是把这件事变成流水线。

### 5.1 三层分离：谁拥有哪一层，写死

| 层 | 内容 | 归属 | 同步方向 |
|---|---|---|---|
| **L0 平台层** | `boards/*.overlay`、`prj.conf`、顶层 `CMakeLists.txt`、`Kconfig`、分区/IOPMP/MBOX 布局 | 下游（我们） | **上游禁止覆盖**；上游只提"需要什么配置"，由我们决定怎么落 |
| **L1 用例层** | `src/test_*/**.c`、`**.h`、`suite.yaml` | 上游 | 上游 → 下游，**整目录覆盖** |
| **L2 适配层** | `sync/patches/*.patch`（每处差异一个原子补丁）、下游新增包放在 `src_local/` | 下游 | 只增不减；上游把这些差异吃掉之后，对应 patch 删除 |

关键点：**下游新增的包（`test_rtc` / `test_gpio` / `test_spi_filter` / `test_iopmp_probe` /
`mbox_fallback` / `pair_sync`）放在 `src_local/`**，同步脚本不碰这个目录，
所以 `rsync --delete` 不会把它们删掉。这一条能解决"每次同步都要人工点名保护哪些目录"的问题。

### 5.2 manifest 契约：让"漏装"和"多装"当场暴露

请上游提供一份**只含名字集合**的清单（不要数量，数量会漂）：

```yaml
# driver_test_manifest.yaml   schema: itest-manifest/1
app: driver_test
cores:
  cpu2:
    qspi_flash:        [calib_status_null, calib_status_expected, ..., stg_spi_transceive_notsup]
    i2c:               [i2c_pins, i2c_burst_rw, ...]
  cpu1:
    i2c_pure_ctrl:     [...]
```

我们侧加一个 `verify_image.py`，构建完直接做集合运算：

```bash
# 伪代码
elf_suites = nm(elf, 'quoted z_ztest_suite_node_stats_*')
elf_cases  = nm(elf, ' z_ztest_unit_test__*')          # suite__case
for core in manifest.cores:
    assert elf_suites == set(manifest[core])           # 套件集合完全一致
    for suite, cases in manifest[core].items():
        miss = cases - elf_cases[suite]                # 上游加了用例我们没编？
        extra = elf_cases[suite] - cases               # 本地私货？
        fail_if(miss or extra)
```

好处：以后上游加一条用例，我们这边构建完 `verify_image` 直接报
`qspi_flash: missing stg_xyz`，不用再人工数 `nm`。这轮我们就是靠 `nm` 手数出来的
（276 / 34 / 0x17dc→0x1788），可以固化成脚本。

### 5.3 同步脚本：一条命令跑完，冲突即停

```bash
# tools/sync_from_itest.sh  （下游侧，L1 覆盖 + L2 重放 + 构建 + 校验）
set -euo pipefail
UPSTREAM=arot2-app-project/apps/itest/driver_test
DST=cpu2_drv_test/src

# 1) 拉取 + 行尾规范化（Q6 落地前必须 strip，否则 diff 不可读）
rsync -a --delete --exclude 'itest/' --exclude 'include/' --exclude 'glue/' \
      --exclude 'suite.yaml' --exclude 'conf/' --exclude 'overlay/' \
      "$UPSTREAM/cpu2/src/" "$DST/"

# 2) 重放 L2 补丁：先 dry-run，失败就停，打印冲突文件
for p in sync/patches/cpu2/*.patch; do
        patch -p1 -d "$DST" --dry-run --fuzz=3 <"$p" || { echo "CONFLICT: $p"; exit 2; }
done
for p in sync/patches/cpu2/*.patch; do patch -p1 -d "$DST" --fuzz=3 <"$p"; done

# 3) 构建（两核顺序有约束：先对核，后本核）
./app_build.sh cpu2_drv_test 1.0.0
./app_build.sh cpu1_drv_test 1.0.0

# 4) 契约校验 + 报告
python3 tools/verify_image.py --manifest driver_test_manifest.yaml --report sync-report.md
```

`sync-report.md` 固定输出四类计数，便于评审时一眼看出"这轮上游动了什么"：

```
added:   3 suites / 7 cases
removed: 0
renamed: 2 (qspi_flash_rw::x -> qspi_flash::rw_x)
assert_touched: 0        # 断言行有增删时这里非 0，必须人工签字
```

### 5.4 判据护栏：断言行的增删必须显式声明

这是最容易被忽略、后果最大的一类改动。规则：

- 补丁文件头必须带元数据，缺了脚本拒绝应用：

```patch
# patch-id: cpu2/qspi-merge
# reason: 四套件合并为单套件，用例数不变
# judge-change: no            <-- yes 时必须附 diff 证据与评审记录
# applies-to: >= 2026-11-13   <-- 上游基线，低于此版本可能不适用
# invalidation: 上游已合并 qspi 四套件（Q1 落地）后本补丁作废
--- a/test_qspi_flash/qspi_flash_test.c
+++ b/test_qspi_flash/qspi_flash_test.c
```

- 脚本单独扫一遍 L1 相对上游的差异，**只要 `zassert` / `zassume` / `ztest_test_skip`
  行有增删而 `judge-change: no`，就中止并打印这些行**。
- 好处：这次 t10 那处改动会在一开始就被标成 `judge-change: yes`，不会像现在这样
  需要事后逐个文件解释"我没改判据"。

### 5.5 迁移三步（不推倒重来）

| 步 | 做什么 | 谁能独立完成 | 风险 |
|---|---|---|---|
| 1 | 上游补 `driver_test_manifest.yaml`（纯新增）；我们加 `verify_image.py` + 行尾 strip | 各自独立 | 零（不动现有代码） |
| 2 | 我们把现有 14 个差异文件冻成 L2 补丁（一次性），此后只改 `sync/patches/`，不再手改 `src/test_*` | 我们 | 低（补丁逐条验证能重放） |
| 3 | 上游落地 Q1~Q4，我们删掉对应补丁，L2 差异自然收敛到 0 | 上游 | 中（Q5 的 host 回归要一起改） |

第 3 步完成后，同步成本从"读 14 个 diff 判断语义"降到"跑脚本 + 看 `sync-report.md`"。

### 5.6 一条必须提前定的约定：套件名唯一性

`drvtest list` / itest 目录表都按套件名做键。现在两侧已经出现三种同一模块多套件的情况
（qspi 4 个、i2c 24 个、i3c 34 个）。建议写进 `platform.yaml`：

> 同一被测模块在同一镜像内只注册一个套件；需要分层时用**用例名前缀**表达，不用套件名。

否则 `list` 的行数永远和模块数对不上，跨版本对比时全是噪音。

---

## 6. 开放项（状态与我们这边的动作）

| # | 项 | 状态 | 需要谁 |
|---:|---|---|---|
| 6.1 | `t10` 修复后上板复验 | 已改完并重建（cpu2 276 用例、ROM 352/384 KB、RAM 288/376 KB 不变），待上板 | 我们 |
| 6.2 | qspi 合并后上板复验 | 已重建 `20261118_115256`，待上板（上轮基线 36.4 s） | 我们 |
| 6.3 | RTC 漂移窗口守卫 | `RTC_DRIFT_MAX_WINDOW_S = 180`；cpu1 全跑已 213.9 s，`zzz_rtc_drift` **每轮必 skip**。两条路：抬到 300 s（4300 ppm → 300 s ≈ 1.29 s < ±2 s，断言不动），或 overlay 覆盖 `&rtc { cyc-1hz }` 根治 | 我们裁定 |
| 6.4 | `mbedtls_sm4_hw` 3 条补齐 | 未做（上游 `crypto_test` 侧有 mbedtls SM4 API 层用例，我们迁入的是 Zephyr crypto API 层 44 条） | 我们 |
| 6.5 | 两核 calc 引擎归属 | 已确认：cpu2 用硬件引擎，cpu1 overlay 四节点保持 `disabled`；否则 cpu2 SM4 21 条失败（IRQ 52 争用）。建议上游在 `platform.yaml` 明确写死这条归属 | 上游确认 |

---

## 附录 A：复现与自检命令

```bash
# 构建（两核共用 build/，脚本内部会清）
./app_build.sh cpu2_drv_test 1.0.0
./app_build.sh cpu1_drv_test 1.0.0

# 套件 / 用例（权威口径）
cd output/cpu2_drv_test/<stamp>
nm zephyr.elf | grep 'z_ztest_suite_node_stats_' | sed 's/.*stats_//' | sort | nl
nm zephyr.elf | grep -c ' z_ztest_unit_test__'

# 单套件用例清单
nm zephyr.elf | grep ' z_ztest_unit_test__qspi_flash__' | sed 's/.*qspi_flash__//' | sort | nl

# 注册段大小（少一个 suite node = -28 B）
readelf -S zephyr.elf | grep -w ztest

# 源码差异（必须 strip CR，否则不可读）
diff -u --strip-trailing-cr <upstream>/cpu2/src/test_qspi_flash/qspi_flash_test.c \
        apps/cpu2_drv_test/src/test_qspi_flash/qspi_flash_test.c | head -40
```
