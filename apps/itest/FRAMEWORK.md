# FRAMEWORK — 框架分层 / 契约 / 维护入口（itest 权威）

> **权威范围**：`apps/itest/framework/` 的目录分层、控制面/结果面契约、改哪层要验什么、
> 常见维护入口、以及**新增时要先读哪些文件**——目标是**不再靠全量重扫代码**认知框架。
> 包怎么加/停/删见 [framework/docs/ADDING-TESTS.md](framework/docs/ADDING-TESTS.md)；
> 构建/烧录/运行见 [TEST-GUIDE.md](TEST-GUIDE.md)。

---

## 1. 目录分层

```
framework/
├── core/      # 运行期核心：控制面、结果面、运行调度、shell、case 规则
├── common/    # 与 ztest/结果协议共享的公共层（ztest glue、结果协议、聚合）
├── port/      # 平台能力接口 port.h（itest_port_get_caps 等），实现放 app 平台层
├── cmake/     # 构建入口 itest_app.cmake（装配、生成、链接后校验的挂载点）
├── tools/itest_pkg/  # 构建期 Python 工具：catalog 生成、dtsguard、manifest、selftest
├── tests/host/       # 主机回归（不接板，编译固件真源码 + stub 内核面）
└── docs/             # 框架级规范：ADDING-TESTS / PORTING-GUIDE / RELEASE
```

**各目录职责与关键文件**

| 目录 | 关键文件 | 作用 |
|---|---|---|
| `core/` | `itest_peer.{c,h}` | 控制面：通道号、请求/应答 opcode、帧组装；`ITEST_CTRL_CHANNEL_INDEX` 与平台 mbox 子节点成对 |
| | `itest_inventory.{c,h}` | 对核用例清单的运行期协商（请求/合并/裁剪候选行） |
| | `itest_stage.{c,h}` | 阶段推进：READY 后取清单（重试）、状态门 |
| | `itest_run.{c,h}` | `run all` 语义：逐父组串行、只启动 safe/peer 成员、manual/destructive 只提示 |
| | `itest_logic.{c,h}` | 候选行裁剪（`case_active`/`group_active`）、summary 组装、逐组即时结论 |
| | `itest_casecap.{c,h}` | case_id 规则（清单与结果行同源同规则） |
| | `itest_rsync.{c,h}` | 结果面传输（secondary→primary 的结果帧同步/去重/缺片判定） |
| | `itest_pair.h` | 配对身份（`ITEST_ASSEMBLY_DIGEST`/`core_digest`）契约 |
| | `itest_reset.{c,h}` / `itest_gate.{c,h}` / `itest_watchdog.c` / `itest_boot_wdt.c` | 复位仲裁、批次门禁、看门狗 |
| | `itest_shell.c` | 公开 shell：只有 `itest list/run/summary` |
| `common/` | `ztest_glue.{c,h}` | ztest 事件↔结果帧的胶水（secondary 的 `test_main` 停泊也由此配合） |
| | `itest_res_proto.h` | 结果帧协议（帧字段、CRC、`ITEST_RES_CF_OPTIONAL` 候选行缺席不算缺片） |
| | `itest_res_agg.c` | 结果聚合（三帧齐/无缺片/无重复/无未知才算完整） |
| | `test_results.{c,h}` | 结果存储与查询 |
| `port/` | `port.h` | 平台能力接口；实现在 `app/cpuN/src/itest/port/itest_port_<board>.c` |
| `cmake/` | `itest_app.cmake` | 装配入口：调 Python 生成 catalog、挂链接后 `itest_app_verify_elf` |
| `tools/itest_pkg/` | `cli.py` / `generate.py` / `model.py` / `registration.py` | 构建期 catalog/registration 生成与静态检查 |
| | `dtsguard.py` | 构建期拒绝包 overlay 改受保护节点/属性/地址 |
| | `emit_manifest.py` | 从 `registration.json` 导出 `itest-manifest/1`（给下游做集合差） |
| | `selftest.py` / `yamlite.py` | 工具自测、轻量 YAML 解析 |
| `tests/host/` | `group/run.sh`、`host_rt.{c,h}`、`stub/`、`fixtures/` | 主机回归：编译固件真源码，只替换内核面/ztest 注册表/对核会话 |

---

## 2. 契约（改框架前必须知道）

### 2.1 控制面（CPU1 ↔ CPU2）

- **通道**：`ITEST_CTRL_CHANNEL_INDEX=9`（板级 mbox 子节点占 0..4，5..9 是 driver 侧）；
  **32 字节帧、深度 1 停等协议**。通道号与平台 mbox 子节点顺序必须两核逐字一致，错位是
  **静默串道**。深度保持 1（加深会让对核读到上一组残留帧 → `identity=0`/`collected=0`）。
- **B1 修复（2026-11-27，已上板）**：`itest_peer_ctrl_init()` 在 `mbox_register_callback`
  成功后**必须显式** `mbox_set_enabled(peer_mbox, ctrl_channel_index, true)`（`-EALREADY`
  视为成功，**只调一次**，避免 warning 风暴）。否则 mbox 驱动在 `peer working` 时跳过
  fifo init，深度 1 通道残留满槽 → 下一次 boot 永久 `-ENOSPC`（`hello=-116` /
  `mbox: fifo full, channel: 9`），软件重烧不能清，需整板断电。
- **结果面传输（acceptance #2）**：发送重试 `20×1ms → 200×2ms`，修 otbn_deleg 结果回传
  丢失 / INCOMPLETE；`mbox_set_enabled` 只调一次（去 warning 风暴）。见 §2.2。
- **opcode**（`itest_peer.h`）：`MODE_SET / RESET_INFO / HWRESET / IOPMP_PROBE /
  TARGET_STATS / START`，应答 `MODE_ACK`；清单协商 `ITEST_CTRL_INVENTORY`。
- **pair identity**：请求携带 `ITEST_ASSEMBLY_DIGEST`；对核不一致返回 `-EPROTO`，
  cpu1 打 `LOG_ERR ... mixed images -- reflash both cores`。

### 2.2 结果面（CPU2 → CPU1）

- 结果帧协议在 `common/itest_res_proto.h`；聚合在 `common/itest_res_agg.c`。
- 一个父组结论 = 本核逐 case + 对核回传逐 case，**运输层要完整**（三帧齐、CRC 对、
  无缺片/重复/未知）。对核不完整 → 整组降级 `INCOMPLETE`，打印
  `cpu2 results are incomplete (...)` 带 `collected/transport/identity/recv/missing`。
- `ITEST_RES_CF_OPTIONAL`：被清单裁掉的候选行缺席**不算缺片**。
- **组结论不能当逐项证据**：组按 logical catalog 对账，实测出现两侧逐项全 PASS、summary
  仍成片 `INCOMPLETE reason=missing result`——报告要并列写逐项行与 summary。

### 2.3 inventory（运行期清单协商）

- cpu2 启动后公布本镜像**真实注册**的 case 清单；cpu1 在 `peer READY` 后取回一次
  （串口 `[itest] peer inventory: N case(s)`），裁掉不存在的候选行（不进 mask/期待集/list）。
- 清单直接扫 ztest 注册表，与结果帧 case_id **同源同规则**（`itest_casecap`）；包**不需要**
  写任何注册代码。
- ⚠️ **catalog 字符串的落点**：`itest_logic` 的 catalog 字符串在 cpu2 被链接进 **RAM 段**
  （`cpu2/src/cpu2_ram_rodata.ld`，见 [HARDWARE.md](HARDWARE.md) §3.2），这是 cpu2 ROM 收敛的
  关键——改 catalog 布局时不要把它重新放回 ROM。

### 2.4 casecap / ztest glue

- `itest_casecap_inventory_ids()` 与结果行用**同一 case_id 规则**——这是清单与结果能对账
  的前提；改任一侧必须同步另一侧。
- `common/ztest_glue.c` 把 ztest 的 setup/test/teardown 事件转成结果帧；secondary 的
  `test_main` 停泊为 `k_sleep(K_FOREVER)`（由平台 `glue/` 提供入口）。
- **角色专属用例：对称注册 + SKIP 记账**：role-specific 用例在**两核都注册**，错误核走
  `#else ztest_test_skip()`（与 inventory 协商一起工作）。本轮 SKIP 列表：cpu1 `otbn_deleg`
  r04/r90、`otbn_slot` s08/s10/s11/s13–s18；cpu2 `otbn_slot` s04/s09。SKIP 计入组结论 ⇒
  该组判 **INCOMPLETE（0 FAIL）**，属框架记账（已登记），不中断 run all。
- **引擎竞态**：驱动层 `otbn_lock` 跨核竞争曾令 s12 超过看门狗；`CONFIG_ZTEST_THREAD_PRIORITY=5`（测试线程可抢占）+ `CONFIG_LS_OTBN_REQUEST_TIMEOUT_MS=120000`（有界等待）落地后，s12 并回 `otbn_slot`（safe，进 run all）。

### 2.5 框架缺陷登记（同名套件跨组 arm）

- **现象**：不同组/不同核注册**同名套件**（如 cpu1 `hash` 与 cpu2 `mbedtls_hw` 都用 `hash`）
  会因 ztest 符号按套件名 arm，产生跨组冲突。本轮以 **cpu2 套件改名 `hash_hw`** 规避。
- **约定**：同核内套件名必须唯一；**跨核同名 dispatch/普通套件也应加前缀**。下一步应在
  生成器（`itest_pkg`）层面校验跨核套件名集合，避免靠人工改名。
- 相关：`mbedtls_hw` 套件名即 `hash_hw`（见 [COVERAGE.md](COVERAGE.md) §3）。

### 2.6 资源冲突的协商路径（判定前先查）

判定「资源冲突」前，先查框架是否已有**协商路径**（组内 setup/teardown、控制面 `MODE_SET`、
组级 pinmux 切换、执行类/顺序）；有就按路径实现，没有才登记为硬冲突；**无路径且不可避免时，
取功能重点、明确权衡、不硬塞全部**（规则见 [ITERATION.md](ITERATION.md) §4.1–§4.2）。新增协商路径同样受框架契约约束：**幂等、失败可恢复、
不改变既有判据**（改动入口见 §4 常见维护入口）。

---

## 3. 改哪层要验什么

| 改动层 | 典型文件 | 必须验 |
|---|---|---|
| `core/` 控制面/运行 | `itest_peer`, `itest_run`, `itest_logic`, `itest_stage` | `sh framework/tests/host/group/run.sh`（0 failure）→ 两核 `west build -p always` + `--verify` → 上板跑双核组（i3c/i2c/mbox/otbn_deleg）连续两次 |
| `common/` 结果面 | `itest_res_proto.h`, `itest_res_agg.c`, `ztest_glue.c` | host 回归 + 上板 `itest run all` 与基线逐组比对，不得新增 FAIL |
| `port/` | `port.h` + `app/cpuN/src/itest/port/*.c` | 两核 build；`port` 的 caps（`peer_shm_addr`/`ctrl_channel_index`）两核逐字一致；上板 |
| `cmake/` + `tools/itest_pkg/` | `itest_app.cmake`, `generate.py`, `model.py`, `dtsguard.py` | `cli.py --check-all` rc=0、0 ERROR → `selftest.py` → 两核 build 的 `--verify` 逐名一致 |
| `tests/host/` | `group/run.sh`, fixtures | 回归本身 0 failure；改语义时同步更新期待数 |
| `glue`（平台层，不在 framework） | `app/cpuN/src/glue/` | 新增 glue 源文件后**必须重新 configure**（`-p auto`）；上板 |

---

## 4. 常见维护入口

| 任务 | 去哪 |
|---|---|
| 加一个包 / 一对跨核包 | [framework/docs/ADDING-TESTS.md](framework/docs/ADDING-TESTS.md)；选择与资源判据见 [ITERATION.md](ITERATION.md) |
| 改控制面协议（帧/opcode/通道） | `core/itest_peer.{c,h}` + 平台 `prj.conf`/overlay 的 mbox 子节点；验见 §3 第一行 |
| 改结果面协议 | `common/itest_res_proto.h` + `itest_res_agg.c` + `itest_casecap`（case_id 规则）；验见 §3 第二行 |
| 改 `list/run/summary` 壳 | `core/itest_shell.c` + `itest_run.c` + `itest_logic.c`；host `run_group_shell` |
| 搬包到 prot / 换板 | [PORTING.md](PORTING.md) + [framework/docs/PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) |
| 发版/打包 | [framework/docs/RELEASE.md](framework/docs/RELEASE.md) |

---

## 5. 新增时应先读哪些文件（按顺序，避免全量重扫）

1. 本文 §1–§2（分层 + 契约）。
2. [TEST-GUIDE.md](TEST-GUIDE.md) §2（构建）与 §4（运行/判定口径）。
3. `core/itest_peer.h`——控制面 opcode / 通道号。
4. `core/itest_casecap.h`——case_id 规则（清单/结果对账的根）。
5. `common/itest_res_proto.h`——结果帧字段。
6. `port/port.h`——平台 caps（`peer_shm_addr` / `ctrl_channel_index` / XIP 基址 / 镜像槽）。
7. `core/itest_run.c` + `itest_logic.c`——`run all` 与候选行裁剪语义。
8. `app/cpu2/src/glue/`——secondary 入口、控制面线程、结果面初始化、READY/心跳。

> 只读这 8 处即可形成对框架的完整认知；需要改具体协议时再展开对应 `.c`。
