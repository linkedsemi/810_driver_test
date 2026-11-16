# itest 框架 + driver_test + crypto_test 验收记录（2026-11-16）

本日主线：**对核用例清单改为运行期协商、两核构建解耦**；按 prot 2026-11-16
反馈修正批处理语义/装配声明/一致性检查；driver_test 全量回归并打包；
crypto_test 完成 OTBN 归属修正与单轮功能验证。

## 1. 框架改动

- 新增 `core/itest_inventory.{c,h}`：次核扫 ztest 注册表生成 case 清单，主核在
  `peer READY` 后经控制面 `ITEST_CTRL_INVENTORY=10` 分片取回（4 id/帧，重试 3 次）。
- 主核把清单用于**裁剪编译期静态候选行**：无对核登记时 `candidate` 行只有在对核
  清单里存在才参与 mask/期待/list；清单没取到则保守保留。
- 构建解耦：cpu1 不再需要 cpu2 的 `registration.json`；保留“有则严格校验
  core_digest”的可选路径。
- 运行期一致性（prot 3.1）：清单请求携带 `ITEST_ASSEMBLY_DIGEST`，对核不一致
  返回 `-EPROTO`，主核 `LOG_ERR ... mixed images`。
- 可见性（prot 3.2）：协商失败/超限 `LOG_ERR`；summary 增加
  `peer inventory unavailable; ... not trimmed`。
- 批处理语义（prot 2.1）：`itest run all` = 逐父组执行，组内只启动 `safe/peer`；
  `manual/destructive/blocked` 只打 `SKIP ... (manual: 'itest run <id>')` 提示；
  混合组结论为部分覆盖的 INCOMPLETE，全 manual 组 NOT RUN。
- 生成器（prot 2.2/P3）：目录里有 conf/overlay 文件但 suite.yaml 未声明 → WARN；
  `<APP>_PACKS` 前缀不匹配 → 明确报错（不再静默退回第一个 `*_PACKS`）；
  新增 `--apps` 选择性打包。
- CMake 修复：宏里 `if(ARGC GREATER N)` 恒假 → `--packs` 从未传给生成器，
  应用目录改名会静默丢 `_dual`。改用 `ARGN` 判空（configure/attach/
  generated_depends 三处）。
- 主机回归：`framework/tests/host/group/run.sh` **0 failure**（run_driver 累计期待
  数；qspi/anon/crypto fixtures 对齐新语义；补 mutex 桩、mbox const）。

## 2. driver_test 构建与装配矩阵

| 场景 | cpu1 | cpu2 | 结论 |
|---|---|---|---|
| 全量（含 CHG-001/002） | 17 套件 / 172 用例 | 70 套件 / 195 用例 | rc=0，--verify 逐名一致 |
| 裁剪（去 flash / pwm） | 16 / 162 | 69 / 183 | 18 组 / 345 例；其余组全在 |
| 加回 pwm | 16 / 162 | 70 / 195 | 19 组 / 357 例；pwm 恢复 |
| 解耦（cpu1 无对核产物） | 17 / 172 | — | 对核 195 行全部 0x10 候选；WARN 提示静态枚举 |
| 双核不对称（i2c 只选一半） | 17 / 172 | FATAL | **按设计拒绝**：同一 selection_id 全有或全无 |

## 3. driver_test 上板（COM16，r190d）

- 启动：`normal_mode:1 -secure_mode:0`、Zephyr banner、
  `[itest] peer READY (rc=0)`、`[itest] peer inventory: 195 case(s)`。
- `itest list`：20 个父组，一行一个 selection_id；i3c 67 logical / 67 endpoint
  （33 个 target 用例 + controller 本地 34）。
- `itest run all`：**pass=17 fail=0 incomplete=0 not run=3**，
  `batch done -> PASS`；逐组：flash 10/10、i2c 47/47、i3c 67/67、iopmp 7/7、
  mbox 6/6、rtc_timer 15/15、sec_iwdg 24/24、spid 28/28、trng 24/24、uart 1/1、
  adc_temper 10/10、app_iwdg 16/16、dma 7/7、i2cf 19/19、pwm 12/12、
  qspi_flash 34/34、spi_spif 36/36。
- manual/destructive 组：逐套件 `SKIP ... (manual: 'itest run <id>')` +
  `group ... has only manual/destructive members; run it explicitly`；
  `iopmp_probe` / `sec_iwdg_reset` / `app_iwdg_reset` 均 NOT RUN，未发 START。
  交叉核对：cpu1 本轮 `START -` 共 **168** 条 = 172 用例 − 4 条被挡用例
  （iopmp_probe 1、app_iwdg_reset 1、sec_iwdg_reset 2）；按被挡套件名检索
  `START`/组头结果 0 命中。cpu2 `START -` 195 条 = 全部用例。
- 镜像 md5（本轮结论只对这些构建负责）：driver cpu1
  `61e773e2762bb698ced61f77fd0a264d`、cpu2 `58d2fa25d59fcfa9d6578256c2ad6a75`；
  crypto cpu1 `9adeaa57dc2fec35c57bdd9c8f3deddb`、cpu2
  `ccc705446a6cd006f2e528e3b3d06e91`；烧录前后 md5 一致。
- 非阻塞现象：crypto 组结束后 cpu2 出现 11 条 `mbox: fifo full, channel: 10`，
  位置在 `'mbedtls' done` 之后、下一条命令期间，不影响组结论（同族既往已登记）；
  driver 的 `peer inventory: 195` 行被 shell 提示符重绘切开，raw 原文数字仍为 195。
- 同日更早（r190b 系列，语义修改前）：`i3c` 连跑 3 次均 **33/33**，
  `big_256` 3/3 PASS（OPEN-001 未复现）；`spi_spif 36/36`、`spif_device_ready`
  PASS（OPEN-002 在 810 未复现）；`iopmp_probe` PASS 1/1；
  `app_iwdg_reset` PASS 1/1（cpu2 reset_reason=9）。
- 解耦镜像（decouple cpu1 + 正常 cpu2）：inventory 195、`list` 与正常镜像逐行
  一致、`run i2c` PASS、`run all` 同样 17/0/0/3、summary 一致。

## 4. crypto_test（2026-11-16 单轮）

- cpu1 构建 **21 套件 / 155 用例**（比 163 少 8：cpu1 关闭硬件 SM4 ALT 后，
  mbedtls/perf 的 SM4 用例不编译——本树 SM4 只有硬件实现）；cpu2 8 / 76。
- `otbn`：**PASS**；`mix_ecdsa_sha256_stream` 0.009 s（修复前卡 300 s）。
- `otbn_selftest`：PASS 13/13。
- `mbedtls`：**PASS**（cpu1 全过，cpu2 rsa4096_modexp 在 heap 提到 24 KB 后
  PASS 3.039 s）。
- `otbn_deleg`：PASS 25/25（#190 未复现）。
- `perf`：PASS 28/28；`perf_flash` 的 `flash1_erase/read/write` 通过
  （scratch 已挪 0x200000，避免擦到 cpu1 XIP 镜像）。

### crypto 根因记录

1. `otbn_get_random()` 用阻塞式 `entropy_get_entropy(trng1)` → `k_pipe_get(K_FOREVER)`
   永久等待（KNOWN_ISSUES #191）；测试侧改 BUSYWAIT（与 RSA keygen 同路径）。
2. cpu1 由 `test_perf/conf/perf.conf` 全局带入 `MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT=y`，
   与 cpu2 的 mbedtls 组抢同一 SM4 calc 引擎 → `HAL_SM4_KeyExpansion` 轮询
   `INTR_RAW.KEY_END` 卡死；cpu1 三处配置改 `=n`（cpu1 无软件 SM4，SM4 覆盖
   由 cpu2 硬件路径承担）。
3. `perf_flash` 擦除覆盖 crypto cpu1 XIP 镜像尾部（0x88000 > 旧 scratch 0x80000）；
   scratch 挪到 0x200000..0x280000。
4. cpu2 软件 RSA-4096 在 16 KB mbedtls heap 下 `MPI_ALLOC_FAILED`（ret=-17168）；
   heap 提升到 24 KB。

## 5. 已知遗留 / 未覆盖

- **cpu1 SM4 零覆盖**：本树 SM4 只有硬件 ALT，cpu1 按归属关闭后没有软件替代；
  SM4 功能/速率由 cpu2 覆盖。
- 统一 perf 测试（OTBN + 硬件加密 + flash + TRNG 一张表）暂缓，按用户要求后续单独做。
- 顶层 `framework/tests/host/run.sh` 的 prj.conf 守卫仍要求 `LOG_PRINTK=y`
  （现行策略为 n）；latch host 套件依赖 POSIX `sys/mman.h`；devmem/boot_wdt
  有陈旧源码引用。这些与本次改动无关，单独收拾。
- 双核不对称在构建期不可构造（selection_id 全有或全无）；运行期仅可能来自
  混合镜像，现由装配摘要 `-EPROTO` 报出。

## 6. 交付物

- `apps/itest_handoff-driver_test-2026-11-16-r2.zip`（framework + driver_test，
  含 `framework/HANDOFF-CHANGES-2026-11-16.md`）；sha256 见同名 `.sha256`。
- prot 反馈回执：`apps/feedback_to_810_2026-11-16.md` §7。
- 原始日志：本目录 `raw_r190d/`。
