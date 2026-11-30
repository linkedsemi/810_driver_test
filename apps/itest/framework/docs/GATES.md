# itest 两阶段门禁规范（并入 → 交付 → 反馈闭环）

> 本文件只定义**阶段顺序与出口条件**，不重复操作细节：
> 判据/预算见 [ITERATION.md](../../ITERATION.md)，加包步骤见
> [ADDING-TESTS.md](ADDING-TESTS.md)，打包步骤见 [RELEASE.md](RELEASE.md)。

## 0. 三个阶段的边界

| 阶段 | 方向 | 责任人 | 产物 |
|---|---|---|---|
| A 并入 | `projects/<x>_test` → `apps/itest` | 开发 + runner 验证 | 新包/改包、COVERAGE 行、运行证据 |
| B 交付 | `apps/itest` → 下游（prot2 等） | 发布者 | `itest_handoff-v<版本>-<日期>.zip` + `.sha256` |
| C 闭环 | 下游反馈 → 下一版 | 发布者 + 用户裁定 | 反馈回填表、修复项、CHANGELOG 条目 |

---

## 1. 阶段 A：并入 gate

### 1.1 进入条件

- 候选用例**已在 `projects/` 侧上板通过**，附串口日志（不能只凭编译通过）。
- 通过 [ITERATION.md](../../ITERATION.md) §1 的五条判据，并出一张选择卡：
  `用例数 / 静态成本(ROM/RAM/栈) / 覆盖缺口 / 决策(并入|压缩并入|不并入) / 理由`。
- 选择卡经**用户确认**后才动 `apps/itest`。

### 1.2 实现要求

| 项 | 要求 |
|---|---|
| 包结构 | 六件套 + `packs.cmake` 一行 + `suite.yaml`（[ADDING-TESTS.md](ADDING-TESTS.md) §1–§3） |
| 板级事实外置 | 分区 label/窗口基址、焊盘 pinctrl、寄存器整值断言、固定缓冲大小一律留 `#ifndef` 覆盖点；C 代码里不出现板级地址/引脚 |
| 环境相关判据 | 依赖板型/外部源的统计类判据标 `class: manual` 或 `environment_dependent`；**禁止为换绿而放宽阈值** |
| 驱动缺陷暴露 | 暴露真实驱动缺陷的用例保留在 `run all`（破坏性除外），标 `known-driver-issue: <编号>`；FAIL 是有效信号 |
| 元数据 | `status`（`ready` / `blocked` + `blocked_reason` + `unblock_conditions`）、`interface_rev`、`exclusive_engine` |

### 1.3 出口条件（缺一不可）

- [ ] `cli.py --check-all` rc=0、0 ERROR。
- [ ] 两核 `west build -p always` 通过；链接后校验“生成表 == ELF”逐名一致。
- [ ] 计数取 `registration.json`，与 `COVERAGE.md` / `README.md` / `CHANGELOG.md` 一致。
- [ ] 一次干净 boot 的 `itest run all`：**不新增 FAIL**；NOT RUN 集合不扩大（新增 manual 成员必须在 README 说明原因）。
- [ ] 单组 `itest run <id>` 全 PASS；跨核组连续跑两次第二遍仍 PASS；manual 组单跑 PASS。
- [ ] 解耦自检：删掉相邻包后本包仍能编译。
- [ ] 占用取 `zephyr.map`，更新 `HARDWARE.md` §2.3。
- [ ] 两核 `config_report.py`：无 `pack-vs-pack` 冲突；包覆盖平台的项已逐条确认。
- [ ] 生成 `contract.json`，与上一版 `diff`：无 `breaking`，或有用户确认记录（见 §2.6）。
- [ ] 两核跑 `scripts/itest/config_report.py`：`pack-vs-pack` 冲突为 0；包覆盖平台的项逐条确认并在交付说明记录。

### 1.4 证据落点

- 运行日志：`reports/module/<日期>-<序号>/`（不入库）。
- 覆盖记录：`COVERAGE.md`（长期权威）+ `docs/releases/<日期>/`（当轮明细）。
- 新坑：`810_driver_test/KNOWN_ISSUES.md` 或 gotcha 库。

---

## 2. 阶段 B：交付 gate

### 2.1 触发条件

- 阶段 A 的出口条件**全部满足**，计数冻结。
- `VERSION` 与 `CHANGELOG` 首条一致（[RELEASE.md](RELEASE.md) §0–§1）。

### 2.2 包内容契约

| 类别 | 要求 |
|---|---|
| 必须包含 | 源码、`suite.yaml`、`conf/`、`overlay/`、`docs/`、`VERSION`、`CHANGELOG.md`、`HANDOFF-MANIFEST.json`、同名 `.sha256` |
| 必须排除 | `build/`、`itest_gen/`、`__pycache__`、`*.o/.elf/.bin/.map.gz`、`docs/archive/**` |
| 行尾 | 文本文件统一 LF（打包时转换）；仓库侧附 `.gitattributes` |
| 脱敏 | 不得出现本机绝对路径/用户名；打包脚本自检命中即失败 |

### 2.3 manifest 契约

| 字段 | 语义 |
|---|---|
| `version` / `tag` / `created` | 与 `VERSION`、包名一致 |
| `git_commit` / `git_dirty` | 如实记录；取不到写 `null` 并进 `not_verified` |
| `suite_counts` | 每核 `suites` / `cases` + registration 来源与 sha256 |
| `itest_manifest` | `schema: itest-manifest/1`，`cores.<cpuN>.<suite>: [case,...]`，供下游做**用例级**对账（目录级比对会漏掉套件内增删） |
| `not_verified` | 未能核实的字段清单，禁止伪造 |

### 2.4 `suite.yaml` 元数据契约（下游据此装配）

| 字段 | 语义 |
|---|---|
| `status` | `ready` = 适配完成；`blocked` = 未适配完，必须附 `blocked_reason` 与可执行的 `unblock_conditions` |
| `interface_rev` | `{接口名: revision/口径}`，声明依赖的平台接口版本（mbedtls / pfr_tpm 等） |
| `exclusive_engine` | 引擎名列表：**同一引擎的驱动层与 ALT 层**不能同时装；不同核用同一层不算冲突 |
| `suites[].class` | `manual` / `destructive` 不进 `run all`；混合组判 INCOMPLETE 是设计行为 |
| `known-driver-issue` | 用例注释里的标记（如 `B2`）：已知驱动缺陷，统计时单列，不混进失败率 |

### 2.5 交付前校验

- [ ] `--check-all` rc=0；`sha256sum -c` 通过。
- [ ] 解包复核：无构建产物、无 `docs/archive/`、无绝对路径、文本 0 个 CRLF。
- [ ] 用 `itest_manifest` 与下游做一次用例级对账（脚本按 `cores.<cpuN>.<suite>` 取集合差）。
- [ ] README / TEST-GUIDE / CHANGELOG 的套件与用例数字一致。
- [ ] 已知缺陷在 CHANGELOG 单列并注明“保留 FAIL 的理由”。

### 2.6 契约稳定性（机器校验，2026-11-30 起强制）

下游真正依赖的是**契约**，不是文件树。契约固化成 `itest-contract/1` JSON，随每版归档在
`docs/releases/<日期>/contract.json`，用脚本生成与比对：

```bash
python scripts/itest/contract.py generate \
  --registration cpu1=<build>/cpu1/itest_gen/driver_test/cpu1/registration.json \
  --registration cpu2=<build>/cpu2/itest_gen/driver_test/cpu2/registration.json \
  --out apps/itest/docs/releases/<日期>/contract.json

python scripts/itest/contract.py diff --old <上一版>/contract.json --new apps/itest/docs/releases/<日期>/contract.json
```

契约内容：每核的**包集合**、每个包的 `status` / `interface_rev` / `exclusive_engine`、
套件集合与**用例名集合**（取自 `registration.json`）。

| diff 级别 | 触发 | 处置 |
|---|---|---|
| `additive` | 新增包/套件/用例、新增 `interface_rev` 键 | 直接发布，交付说明列出 |
| `breaking` | 删除包/套件/用例、`interface_rev` 变更或删除 | **必须用户确认**，交付说明单列“破坏性变更”，下游据此调整装配 |
| `review` | `status` 变化、`exclusive_engine` 变化 | 人工判断是否影响下游，写进交付说明 |

硬规则：

1. **并入新测试不得静默改变已发布契约**。新包若需要改 `interface_rev` 或删除既有用例，
   在 Gate A 的选择卡里就要写明 `契约影响：breaking`，随选择卡一起给用户确认。
2. Gate B 的 `diff` 返回码为 **2（有 breaking）时不得打包**，除非用户明确接受并在交付说明标注。
3. `contract.json` 与 `HANDOFF-MANIFEST.json` 同源（都取 `registration.json`），数字必须一致。

### 2.7 交付说明（随包一页，必写）

1. 本版**新增 / 删除 / 变更**了什么；
2. **兼容性**：依赖的 `interface_rev`、`exclusive_engine` 约束；
3. **已知问题**：`known-driver-issue` 列表与影响面（不混入失败率）；
4. **复现命令**：解包 → 构建 → 上板。

---

## 3. 阶段 C：反馈闭环

### 3.1 分类

| 类 | 含义 | 处置 |
|---|---|---|
| P | 平台耦合（板级事实写死在测试代码里） | 加 `#ifndef` 覆盖点，下游不改代码 |
| M | 交付元数据（manifest / status / 行尾 / sha256） | 打包侧修正 |
| E | 判据依赖环境/板型 | `manual` / `environment_dependent`，或说明由平台侧处理 |
| C | 需要用户裁定（覆盖取舍、版本策略） | 列开放项，不得自行决定 |

### 3.2 纪律

- 每条反馈必须落「**已修 / 不做 + 理由 / 待用户裁定**」之一，写回反馈文档对应行，**不留“未处理”**。
- **不为通过而通过**：不得为消 FAIL 放宽判据、拆走用例或隐藏已知缺陷；驱动缺陷必须如实暴露并标注。
- 修复项在下一版 `CHANGELOG` 逐条引用反馈编号；同步 `COVERAGE` / `README` / `HARDWARE`。

---

## 4. 单一信息源

| 内容 | 权威文件 |
|---|---|
| 并入判据、资源预算、压缩规则、验收清单 | [ITERATION.md](../../ITERATION.md) |
| 包目录、`suite.yaml` 字段、加/删/停用步骤、外设归属坑 | [ADDING-TESTS.md](ADDING-TESTS.md) |
| 升版本、构建、上板、打包、解包复核 | [RELEASE.md](RELEASE.md) |
| 本文件 | 只定义 A/B/C 三阶段的**顺序与出口条件**；细则以上表为准 |
