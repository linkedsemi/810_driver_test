# 2026-11-27 — v1.1.0 迭代（历史轮次，构建定稿）

> 本轮在 2026-11-18 基础上并入 `otbn_scheme`/`ecdsa_alt`/`otbn_slot`/`rtc_ls`/`sm4_hw`/
> `mbedtls_hw(hash_hw)` 并扩容 `mbox`，做两轮 RAM/ROM 压缩，修复 B1 等（含 acceptance #2、
> A 最终拆包、cpu1 第二轮压缩）。**构建已定稿**（31/335、71/265）；板级上板（final_acceptance_5，
> 两遍干净 boot 与 acceptance_4 逐项一致）**`pass=20 fail=1 incomplete=1 not run=4`**；交付包 `itest_handoff-v1.1.0-2026-11-27.zip`
> + `.sha256`（sha256 以同名 `.sha256` 为准；包内文档不内嵌包哈希；B2 登记 RISK）。
> **权威事实**见顶层 [COVERAGE.md](../../../COVERAGE.md) / [HARDWARE.md](../../../HARDWARE.md) /
> [ITERATION.md](../../../ITERATION.md)；本目录只留当轮过程记录。

## 本目录文档

| 文档 | 内容 |
|---|---|
| [ITEST覆盖与裁剪-2026-11-27.md](ITEST覆盖与裁剪-2026-11-27.md) | 自 2026-11-18 起逐候选的并入/压缩并入/不并入决策、压缩记录、上板结果与 blocker |

## 当轮结论（构建定稿）

- **cpu1**：**31 套件 / 335 用例**；ROM **642,816 B** / a_sec 960 KB；RAM **208 / 512 KiB（40.63%）**
  （LOG 8K、`MBEDTLS_HEAP` 14K；第二轮压缩后）。
- **cpu2**：**71 套件 / 265 用例**；ROM **364 / 412 KiB（88.35%）**；RAM **288 / 348 KiB**；
  `_image_ram_end=0x100AF000`（`PFR_TPM` `0x100B1000` 下方 4 KiB）。
- **otbn 结构**：cpu1 `otbn_deleg` 30 + `otbn_slot` 17 + `otbn_race` 1(manual)；cpu2
  `otbn_deleg` 30 + `otbn_slot` 17。**对称注册**（`#else ztest_test_skip`）。
- **对 prot 包络余量**：cpu1 248 → **40 KiB**；cpu2 `ram_ro` 376 → **12 KiB**；`ram` 384 → **96 KiB**。
- **上板（final_acceptance_5，两遍干净 boot 与 acceptance_4 逐项一致）**：**`pass=20 fail=1 incomplete=1
  not run=4`**。fail=1 = `trng0/apb_monobit_8k`（ones≈64%，共享树 `3e7f982`/B2）；
  incomplete=1 = `otbn_deleg 34/47`（13 角色 SKIP、0 FAIL，框架记账，无传输丢失）；
  not run=4 = `app_iwdg_reset`/`iopmp_probe`/`sec_iwdg_reset`/`otbn_race`。其余全 PASS
  （flash 10、i2c 47、i3c 67、mbedtls 59、mbox 18、otbn_scheme 36、otbn_selftest 13、
  rtc_timer 24、sec_iwdg 24、spid 28、uart、adc_temper、app_iwdg、dma、i2cf、mbedtls_hw 7、
  pwm、qspi_flash 34、sm4_hw 9、spi_spif 36）。
- **交付包**：`itest_handoff-v1.1.0-2026-11-27.zip` + `.sha256`，sha256 见同名 `.sha256`，
  以 `.sha256` 为准；B2（外部 `trng0`）登记 **RISK**、不阻塞功能口径。

## 本轮最终形态

### 新增
`otbn_scheme`(cpu1,36)、`mbedtls/ecdsa_alt`(cpu1,8)、`otbn_slot`(cpu1 17 / cpu2 17)、
`otbn_race`(cpu1,1,独立 manual 包)、`rtc_ls`(cpu1,`rtc_timer` selection,9)、
`mbox`(cpu1 8 + cpu2 10 = 18)、`sm4_hw`(cpu2,9)、`mbedtls_hw`(cpu2, 套件 `hash_hw`,7)。

### 移除
`crypto_api`(cpu2)：用户决定停测，包目录保留、不装配。

### 暂缓
cpu2 mbedtls `cipher` **29 例**：源码/向量保留、编译期关闭；ROM 下限约 76K，prot `ram_ro` 376K
放不下；恢复条件见 [COVERAGE.md](../../../COVERAGE.md) §5.2。

## B1 控制通道修复（已上板验证）

- 改动（`framework/core/itest_peer.c`）：`itest_peer_ctrl_init()` 在 `mbox_register_callback`
  后显式 `mbox_set_enabled(peer_mbox, ctrl_channel_index, true)`（`-EALREADY` 视为成功）。
- 上板（当时镜像 a30ade30）：cpu1 `[itest] peer inventory: 265 case(s)`、`fifo full`=0；
  `itest run all` 由 `pass=8 fail=3 incomplete=10 not run=3` 恢复到
  `pass=19 fail=1 incomplete=0 not run=3`（唯一 FAIL = trng0 B2）。最终定稿 265 用例；
  final_acceptance_5 复测 `pass=20 fail=1 incomplete=1 not run=4`（与 acceptance_4 逐项一致）。

## 本轮压缩（已完成，详见 COVERAGE §4）

- **cpu1（两轮）**：第一轮 trng 8K 共享（−16K）、selftest heap 32→16K、i2c 512→256、otbn_deleg
  共享 arena（server −41.6K / client −23.6K + s12 8K）、cipher 3×8K→malloc（−24K）、main 栈
  10240→2048、malloc arena 32→26K、并发栈下调、otbn 结构（对称注册 + s12 拆 manual `otbn_race`）；
  第二轮（acceptance #5）`otbn_race` 栈 8192→4096、thread_safety ×2 6144→4096、LOG 16384→8192
  （dropped 58/60）、shell 栈 4096→2048、cipher/trng 并发栈 ×4 2048→1024、ztest 栈 8192→6144、
  mbedtls heap 16384→14336、malloc arena 26624→25600、系统堆 4096→0。结果 **RAM 208/512**。
- **cpu2**：大 rodata→RAM 段 53,732 B（`cpu2_ram_rodata.ld`；ROM 392→352，加 sm4 后 364）、
  main 栈 10240→2048、`mbedtls_hw` `CONFIG_CRYPTO=n`。

## 其它修复（含 acceptance #2）

- `otbn_slot` s12/s08；cpu2 SHA 时钟 hook（`soc_clock_hook.c` 强定义
  `soc_peripheral_clock_init_hook`）；`rtc_ls` alarm IRQ 重使能；cpu2 `-Wl,--no-relax-gp`；
  `mbedtls_hw` 套件改名 `hash_hw`（解与 cpu1 `hash` 同名 arm 冲突）。
- **RTC 归属**：cpu2 `test_mbox_controller` 不开 `&rtc`；PMU RTC 归 cpu1 独占（cpu1 `rtc_ls`
  与 `mbox` target 同核共用）；原因：cpu2 RTC ISR（`alarm_cb=NULL`）抢清 IRQ16。
- **otbn 结构（A 最终拆包）**：**对称注册恢复**（`#else ztest_test_skip`），每核 SKIP 角色
  专属用例（cpu1 `otbn_deleg` r04/r90、`otbn_slot` s08/s10/s11/s13–s18；cpu2 `otbn_slot`
  s04/s09）；`otbn_deleg` 组恢复 peer/safe 进 run all（SKIP 使组判 INCOMPLETE、0 FAIL，框架
  记账）；s12 竞态拆**独立 manual 包 `otbn_race`**（`itest run otbn_race` 单跑）；根因驱动层
  `otbn_lock` 跨核引擎竞争。
- **结果面传输**：`itest_peer.c` `mbox_set_enabled` 只调一次（去 warning 风暴）+ 发送重试
  20×1ms→**200×2ms**（修 otbn_deleg 结果回传丢失/INCOMPLETE）。

## 文档卫生待办

- `alt_test.c` 交付态 md5（实测 `c795774…`）与 `suite.yaml` 记述（`68c9832e…`）不一致，待修正。
- 交付包 sha256：以同名 `.sha256` 为准（`docs/releases` 变更后重新打包也以其为准）。
- 上板观察：`messages dropped` 每轮 cpu1 59（较前 ~100 降）；`fifo full ch9` 每轮 cpu2 16；
  `hello=-116` 无；otbn arena 栈峰值 4096/used 2336。镜像 sha256：cpu1 `afbeff97…`、
  cpu2 `110a90f1…`（476,596 B；cpu2 源未变，bin 仅构建 ID 不同）。`otbn_race` 单跑 CRASH
  （s12 `otbn_lock` 跨核竞争，已知）。
