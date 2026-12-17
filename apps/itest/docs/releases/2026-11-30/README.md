# itest v1.1.1 交付说明（2026-11-30）

## 1. 本版变更

| 类别 | 内容 |
|---|---|
| 平台耦合修复（prot 反馈 P1/P2/P3） | `flash` 包新增 `FLASH_TEST_PARTITION_LABEL` + `FLASH_TEST_BASE` 覆盖点；`sec_iwdg` 的 disable 断言只检查 `EN`/`RST_EN` 功能位；`pwm` 包不再自带焊盘 pinctrl（移到平台层） |
| 交付元数据（M1~M4） | 23 个包的 `status: blocked` 按实测改为 `ready`；manifest 新增 `itest_manifest`（每核 suite→用例名）；打包统一 LF 并附 `.gitattributes`；包内 `.sha256` |
| 装配元数据（C2 部分） | `suite.yaml` 新增并实际使用 `interface_rev` / `exclusive_engine`（`sm4_hw`、`i2cf`、`spi_spif`） |
| s12 并回 / 已知缺陷 | s12 条件已满足，并回 `otbn_slot`（`otbn_race` 包删除）；SM4-GCM 失败清空问题标 `known-driver-issue: O-59` |
| IOPMP 覆盖说明 | 保留 **cpu2 主动触发越权错误**的 `iopmp_probe`（manual，会复位 cpu2）；不保留的是 cpu1 启动后修改 IOPMP 寄存器的寄存器级组 |

## 2. 兼容性（下游装配前必读）

- `test_sm4_hw`：`interface_rev: {mbedtls: sm4-new-api}`、`exclusive_engine: [sm4]`。
- `test_i2cf`：`interface_rev: {pfr_tpm: i2cf-filter-en-5arg}`。
- `test_spi_spif`：`interface_rev: {pfr_tpm: spif-pinctrl-four-state}`。
- 相对 v1.1.0 **无删包/删用例**（契约 diff 为 additive + 元数据变化）。

## 3. 已知问题（不混入失败率）

- `trng0/apb_monobit_8k`：ones≈64%，共享树 APB TRNG 驱动（`3e7f982` / B2）缺陷，**故意保留 FAIL**。
- ~~`otbn_race`~~：s12 已并回 `otbn_slot`；含修复固件单跑两次 PASS（0.101 s / 0.098 s）。
- `sm4_gcm_tagfail_output_cleared`（O-59）：认证失败后输出未清空，`crypto_api` 已停用，缺陷仍在。

## 4. 计数

- cpu1：**30 套件 / 335 用例**（manual：`iopmp_probe_peer`、`app_iwdg_reset`、`sec_iwdg_reset`）。
- cpu2：**71 套件 / 265 用例**。

## 5. 配置合并检查

`scripts/itest/config_report.py` 对 v1.1.1 两核构建的结果：

- cpu1：**0 处跨文件重复赋值**。
- cpu2：`pack-vs-pack` **0 处**；`包覆盖平台` 4 处，均为预期（`test_mbedtls_hw/conf` 按需把
  `CONFIG_MBEDTLS_{SHA224_SHA256,SHA384_SHA512,SM3,SM4}_LINKEDSEMI_HARDWARE_ALT` 从
  `prj.conf` 的 `n` 改为 `y`）。

## 6. 复现

```bash
west build -p always -b 'lsqsh_evb@2os/lsqsh/cpu2'      -d build/cpu2 apps/itest/driver_test/cpu2
west build -p always -b 'lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1' -d build/cpu1 apps/itest/driver_test/cpu1
python scripts/flash_program.py \
  --bin build/cpu1/zephyr/zephyr_flash_bram_xip_*.bin@0x08000000 \
  --bin build/cpu2/zephyr/zephyr_flash_*.bin@0x08100000 \
  --erase 0 --verify --reset-and-run --kill-debugserver
```

契约快照见同目录 `contract.json`（`itest-contract/1`）。

## 7. 收口补记（2026-11-30 主会话）

- **上板证据范围**：本版仅记录 `itest run trng`（trng0 8/9 FAIL = `apb_monobit_8k`，B2；
  trng1 15/15 PASS）。**未随版重跑全量 `run all`**；发布口径仍引用 1.1.0
  `final_acceptance_5`，不得把 1.1.0 的全量结果记作 1.1.1 的。
- **交付包**：`apps/itest_handoff-v1.1.1-2026-11-30.zip`，sha256 以同名 `.sha256` 为准。
  14:30 的首包（`522059d8…`）内 README 当前版本块仍写 1.1.0，已由收口重打包取代。
- **关联缺陷**：zephyr 适配层 mbedtls 线程初始化顺序缺陷见
  `2026-11-30-mbedtls-thread-init-order-fix`；修复验收后需重建两核并复跑 `run all`。
- **全量基线已补（2026-11-30-5/B）**：最终配置（cpu1 `CONFIG_ZTEST_THREAD_PRIORITY=5`）
  一次干净 boot `itest run all` = `pass=20 fail=1 incomplete=1 not run=4`；唯一 FAIL 为
  B2（`trng0/apb_monobit_8k`），`otbn_deleg` INCOMPLETE 34/47（角色 SKIP，0 FAIL）。
- **OTBN 超时统一（2026-11-30-7）**：代理与 session 请求统一为
  `CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS=120000`；`r90_rsa_mailbox_bound` 实测
  `elapsed_ms=120020` PASS，`otbn_deleg` 组 132.4 s（< 300 s suite timeout）。
  下游若自行改该配置，需同步 `suite.yaml` 的单包 timeout（框架上限 300 s）。
- **全量实测已补（2026-11-30-11，最终镜像）**：在 30 套件形态（s12 已并入 `otbn_slot`）上冷启动跑完整
  `run all` = **pass=20 fail=1 incomplete=1 not run=3**（wall 401.8 s），唯一 FAIL 仍为 B2；
  `otbn_slot/s12_server_race` PASS 0.101 s，`iopmp_probe` 单跑 PASS。
  **FLIP**：本节上面"未随版重跑全量 `run all`"与"发布口径仍引用 1.1.0 `final_acceptance_5`"已被本条取代。
  `rsa_keygen_non_f4_fallback` 本次 126.5 s（纯软件 RSA keygen，耗时长且波动大，属正常），
  是 run all 墙钟从 ~286 s 增至 ~402 s 的主要原因，不是回归。
