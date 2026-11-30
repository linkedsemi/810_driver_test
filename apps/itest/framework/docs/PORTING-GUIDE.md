# itest 测试工程移植指南（810 → prot / 其它板）

面向把 `apps/itest` 的测试搬到 **prot（或其它板/芯片）** 的步骤与约束。
工程本身的用法见 [TEST-GUIDE.md](../../TEST-GUIDE.md)，新增测试的规则见
[ADDING-TESTS.md](ADDING-TESTS.md)。

> **权威分层**：稳定的移植事实（三层分离 / 包来源 / t10 / 外设归属 / 交付包口径）见
> app 顶层的 [PORTING.md](../../PORTING.md)；**本文件是逐步操作手册**，物理布局见
> [HARDWARE.md](../../HARDWARE.md)。

**可移植判据**：`<app>/cpuN/src/test_<id>/` 整目录可以原样拷到目标仓库；
**装配与平台差异全部落在 `packs.cmake`、`cpuN/app.overlay`、`cpuN/prj.conf`、
`cpuN/src/itest/port/`、`cpuN/src/glue/` 五处**，测试包内不允许出现板级细节。

> **当前边界**：`apps/itest/` 下唯一 app = `driver_test`（原 `crypto_test` 已于
> 2026-11-18 删除，归档在 `810_driver_test/apps/itest/docs/archive/crypto_test-2026-11-18.tar.gz`）。
> 下文的 `<app>` 均指 `driver_test`；涉及 `crypto_test` 的旧表述仅作历史留痕。

---

## 1. 需要搬哪些东西

```
apps/itest/
├── framework/                     # 原样搬（core/common/port/cmake/tools）
├── <app>/packs.cmake             # 搬，按目标板调整选择面
├── <app>/platform.yaml           # 搬，改 measured/limit/guard
├── <app>/cpuN/{app.overlay,prj.conf,CMakeLists.txt,src/itest/,src/glue/}
└── <app>/cpuN/src/test_<id>/     # 测试包，整目录搬（不改）
```

- `framework/` 里的改动都带 `LOCAL(810)` 注释，移植时按目标平台取舍
  （Windows 路径、`#` 属性名、Kconfig 门控枚举、跨盘 relpath、多核模板浅拷贝）。
- **`suite.yaml` 的 `overlay:` / `conf:` 是包装配的唯一声明源**：即使目标环境把
  设备身份/引脚放在平台层，包内 `overlay/`、`conf/` 也必须在 `suite.yaml` 显式
  声明，不能写成 `overlay: []`。跨环境整文件覆盖 `suite.yaml` 时最容易丢这两栏
  （prot 实测：`overlay: []` → `&i3c6` 无人使能 → `__device_dts_ord_* undeclared`）。
  生成器现在会对“目录里有 conf/overlay 文件但未声明”打 WARN，同步时看一眼日志。
- 不要搬 `tmp/`、`reports/`（旧 `integrated/` 整合套件已于 2026-11-13 删除）。

## 2. 外设归属（prot 的第一约束）

**一个外设只能在一个核使能**。SoC 外设的寄存器与中断线是全局的；两个核的镜像都
初始化同一外设时，先跑到的 ISR 会清掉共享状态、另一个核拿到空状态。DMAC 尤其致命
（完成事件被偷 → 传输永不完成 → 通道停 ACTIVE → 后续 `dma_config` 返回 -EBUSY；
`spi_flash` 的 `DMA RX timeout` 就是这个原因）。

prot 的归属以 `记录文档/prot_cpu1_cpu2模块归属与IOPMP配置-2026-10-28.md` 为准：

| 核 | 归它使用的外设（节选） |
|---|---|
| cpu1（安全核） | uart1(console)、trng1、qspi1(flash 主控)、tpm_spis1/2、sec_iwdg、pmu_iwdg、mbox、iopmp1~5 |
| cpu2（业务核） | uart5、i2c1~6/11、i2cf1~4、i3c11/13、adc1、sha512、**dmac1/dmac2**、**spi3/spi4**、**spif1~4**、qspi1(委托客户端)、**qspi2**、sdhci1、usb、app_iwdg |

→ 因此 `dma`、`spi_spif`、`pwm`、`qspi_flash` 放在 **cpu2**；`spid`、`flash`、`trng`、
`sec_iwdg` 放在 **cpu1**。`spi`（spi1/spi2）与 `spid` 共用 spi1，两者必须同核。

## 3. 平台层（`cpuN/app.overlay` + `cpuN/prj.conf`）必须提供

| 项 | 说明 |
|---|---|
| `chosen` | `zephyr,console` / `zephyr,shell-uart` / `zephyr,entropy` |
| `aliases` | 测试包在 DT 里用到的别名（spid/spif/spiflash/i2cf*/i3ctarget 等） |
| flash 分区 | 测试 scratch 分区；两核镜像各自占用的分区 |
| IOPMP | **打开 `CONFIG_IOPMP_LINKEDSEMI=y`**，让 SoC 驱动启动时按 DT 编程并使能；分区条目受 8 槽限制；cpu1 仍用 flash 主控时必须显式放行 qspi1(0x40000000+4K)；CPU 口实例与 DMA 主设备实例用不同分区表（DMA 要能访问本核 SRAM） |
| MBOX 消费者 | 两核同一序号；框架控制面/结果面用单独一个 32 B consumer（深度 1，停等协议） |
| 共享内存 | 两核一致的 `struct itest_peer_shm` 地址（READY/心跳/配对身份） |
| 引脚复用 | 共享引脚节点上声明多个 `pinctrl-names` 状态（TEST-GUIDE §7） |
| 看门狗 | 平台 `CONFIG_WDT_DISABLE_AT_BOOT=y`；需要 app 看门狗复位服务的镜像（如 driver_test cpu2）再放开 |
| 日志 | 平台统一 `CONFIG_LOG_PRINTK=n` + `CONFIG_LOG_BUFFER_SIZE=16384`，包不要覆盖 |

> **OTBN / mbedtls-OTBN 包平台前置**（`test_otbn_scheme`、`test_mbedtls` 的 `ecdsa_alt`）：
> 平台 `cpuN/prj.conf` 需提供 `CONFIG_MBEDTLS_LINKEDSEMI_OTBN=y`；`ecdsa_alt` 另需
> `CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT=y`。SoC 侧需提供
> `ls_otbn_ecc_scheme_*` API（本仓在 `zephyr/soc/linkedsemi/lsqsh/otbn/`）。OTBN 无 DT
> 节点，`test_otbn_scheme` 包 overlay 为空；换板时这两条 Kconfig 与 SoC API 是要补的平台前置。

`platform.yaml` 的 `guard` 段要按目标板的**真节点/真属性**改，`dtsguard` 会拒绝测试包
改动受保护节点（chosen/aliases/分区/`reg`/`compatible`/MBOX 属性/根片段）。

## 4. port 层（`cpuN/src/itest/port/itest_port_<board>.c`）

`itest_port_get_caps()` 返回的字段（810 的取值见下表，换板时逐项改）：

| 字段 | 810 值 | 怎么定 |
|---|---|---|
| `cpu1_xip_base` | 0x08010100 | XIP 入口（flash 基址 + 镜像头） |
| `cpu1_image_max` | 384 KB | 板级 `a_sec_image_partition` 大小 |
| `cpu2_slot` | 0x08100000 | 启动时把该地址 flash 内容搬到 cpu2 RAM |
| `peer_image_format` | RAW | 对核镜像格式 |
| `peer_shm_addr` | 0x100BE000 | 两核 SRAM 末尾保留的 4 KB 窗口（**两核必须逐字相同**） |
| `ctrl_channel_index` | driver_test 9（**历史：crypto_test 10 已随该 app 于 2026-11-18 删除，仅留痕**） | 该 consumer 在 `&mbox` 子节点中的**枚举序**，必须与平台 overlay 一致，错位是静默串道 |

port 还负责：`itest_port_boot_peer()`、`itest_port_disable_bl2_wdt()`、
`itest_port_init_stage()`。

## 5. 次核 glue（`cpu2/src/glue/`）——五件事

缺任何一件都会表现为"对核不上报/自己乱跑"：

1. **停泊 ztest 默认入口**：`void test_main(void){ k_sleep(K_FOREVER); }`。
2. **控制面**：`itest_peer_ctrl_init()` + 控制线程，处理
   `MODE_SET / RESET_INFO / HWRESET / IOPMP_PROBE / TARGET_STATS / START`，回 `MODE_ACK`。
3. **结果面**：`itest_rsync_init_secondary()`。
4. **READY + 心跳**：`itest_peer_announce_ready()` + `itest_peer_heartbeat_start()`。
5. **可选常驻服务**：mbox 回环、`app_iwdg_reset_main()`（HWRESET 用）、
   `itest_iopmp_probe_handle()`（cpu2 主动越权探针用）——这些是**平台服务**，放 glue，
   不放测试包。

⚠️ 新增 `glue/CMakeLists.txt` / 新增 glue 源文件后必须重新 configure
（`west build -p auto`；增量构建不会重新判定 `if(EXISTS ...)`）。

## 6. 构建顺序与一致性

1. 两核**独立构建**，顺序不限；默认互不读取对方的构建产物。
2. 默认走 `packs.cmake + suite.yaml` 静态候选（没有 `itest_peer/` 目录）。
   需要构建期严格表时显式 `-DITEST_USE_PEER_REGISTRATION=ON`：此时 cpu1 读取
   同一棵 build 树里的 `itest_peer/<peer>.json` 并校验 `core_digest`
   （不一致 FATAL），两核必须同树先后构建。
3. 运行期协商：cpu2 启动后公布本镜像真实注册的 case 清单，cpu1 在 `peer READY`
   后取回一次，`itest list`/期待集按清单裁剪候选行。协商失败不阻塞 Shell。
4. 链接后自动做"生成表 vs ELF 符号"逐名比对，不一致 FATAL。
5. `itest list/run` 的选择全部来自构建期生成的 `itest_gen/<app>/itest_catalog.h`。
6. 改过 pack 列表/conf/overlay/新增目录后都要重新 configure（`-p auto` 即可）。

## 7. RAM/ROM 预算与裁剪

- 810 本地验证镜像把 cpu1 `sram_ro` 关掉、`sram` 扩到 512 KB；**移植时按目标板
  实际容量重建 `cpuN/app.overlay`**，不要沿用。
- 裁剪顺序：大缓冲组（`qspi_flash`、`emmc` 等；原 `perf` 已随 `crypto_test`
  删除）→ 双核 target 缓冲 → 其它；每次只注释 `packs.cmake` 一行，两核重编确认。
- cpu2 紧张时：回收未使用模块的预留 SRAM（历史做法：原 `crypto_test` 回收了
  PFR_TPM 的 52 KB；该 app 已于 2026-11-18 删除，现按 `driver_test` 平台层实况处理）、
  日志降到 MINIMAL、关闭 shell。
- 每个包的 `budget` 是预估；以两核链接结果为准。

## 8. 已知坑（810 实测，prot 同样适用）

| 现象 | 原因 | 处理 |
|---|---|---|
| 两核都初始化同一外设 → 对核丢完成/卡死 | 外设寄存器与中断线全局共享 | 按归属表只让一个核使能（ADDING-TESTS §7.1） |
| 手工置 IOPMP `MD_CFG` 后对核立刻失联 | `CONFIG_IOPMP_LINKEDSEMI` 未开 → 空表生效 | 打开该 Kconfig，由驱动启动时装载并使能 |
| 片内 i2c target 无人应答（-EIO） | 驱动不自注册 | 应用里 `i2c_target_driver_register()`（SYS_INIT） |
| `peer not ready` 但对核活着 | READY 状态字写回不可靠 | 就绪判据取「magic+版本+心跳在动」 |
| 控制面偶发丢帧 | MBOX consumer 深度 1 | 保持深度 1（停等协议） |
| 改 IOPMP 后对核卡死/访问被拒 | IOPMP 在 cpu2 启动后固定使能，不允许改策略 | 寄存器级 `iopmp` 组已移除；`iopmp_probe`（cpu2 主动越权）保留为 manual |
| 非 owner 核仍编入单实例外设驱动（RTC 等） | 驱动 init 里无条件 `IRQ_CONNECT`/`irq_enable`，ISR 会抢先把 owner 核的中断标志清掉（RTC：`rtc_ls_init()` 末尾无条件连 IRQ16，ISR 见 `INTR!=0` 就清标志并清 `ALARM_EN`） | 非 owner 核必须**驱动级关闭**：`CONFIG_RTC=n` + `&rtc status="disabled"`，只删测试套件不够。同类：`sm4`/`aes` calc 引擎 |
| 破坏性复位后 `__noinit` 状态残留/丢失 | 复位不清/会清 SRAM 两种都有 | boot 续跑加 magic 守卫；cpu2 HART 复位会清 SRAM ⇒ 跨复位判据放 cpu1（`RESET_INFO`） |
| 组超时后 shell 无响应 | 组超时锁存 | 只能复位/重烧；每包 `timeout_ms` 留足 |

## 9. 移植后的验收清单

- [ ] 两核 `west build` 通过，`--verify` 无差异
- [ ] 烧录后 cpu2 打印 `[itest-cpu2] peer ready`，cpu1 打印 `[itest] peer READY`
- [ ] `itest list` 组/用例数与目标 `suite.yaml` 一致；manual/destructive 带 `[..]` 标注
- [ ] 单核组逐组 `itest run <id>` 全 PASS
- [ ] 跨核组（i3c / i2c / mbox）逐组 PASS，且**连续跑两次**第二遍仍 PASS
- [ ] `itest run all` 全 PASS，确认 manual/destructive 组为 NOT RUN
- [ ] 手动 `itest run iopmp_probe` / `itest run app_iwdg_reset` / `itest run sec_iwdg_reset`
- [ ] `itest summary` 与本次执行一致
- [ ] 解耦自检：删掉任意一个相邻包后，本包仍能编译运行
