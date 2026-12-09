---
name: itest-sync
description: 把 810_driver_test/projects 下的测试代码同步进 integrated/vendor（派生分叉，非镜像），或反向核对两侧是否一致。改了工程测试代码要进整合套件、整合套件基于自身框架改过测试文件、或打包交付前跑门禁时调用。
---

# 整合套件源码同步（vendor 分叉维护）

`integrated/sets/*/cpuN/CMakeLists.txt` 编译的是 **`integrated/vendor/`**，不是
`810_driver_test/projects/`。vendor 是从 projects **派生出来的副本**，允许按套件框架改动
（去 `test_main`、裁用例、换夹具）。所以：

> **同步 = 三方合并，不是覆盖。** 直接 cp 会冲掉套件适配；不同步则套件静默冻结在派生那天。

唯一工具：`integrated/scripts/sync_sources.py`。

## 0. 心智模型

每个被同步的文件有两个基线，都存在 `810_driver_test/.itest-sync/`
（在 `integrated/` **外面**，所以打包整个 integrated 不会带上它）：

| 基线 | 含义 |
|---|---|
| `src_sha` | 上次同步时**源**（projects/common）的哈希 → 判断项目侧有没有动 |
| `vend_sha` | 上次同步时**副本**（vendor）的哈希 → 判断套件侧有没有动 |
| `baseline/<rel>` | 上次同步时的源文件原文 → 三方合并的公共祖先 |

状态（S=源现状，V=副本现状）：

| 状态 | 条件 | 处理 |
|---|---|---|
| `OK` | 两边都没动 | 无事 |
| `SAFE` | 只有源变了 | `pull` 直接搬 |
| `LOCAL` | 只有副本变了 | 套件适配，**保留**；不必 accept（下一次源再动才需要） |
| `CONFLICT` | 两边都变了 | `merge` → 改冲突段 → `accept` |
| `NEW` / `ORPHAN` | 源新增 / 源删了副本还在 | `regen`（`--prune` 删陈旧） |
| `NO-BASELINE` | 两边都有但从没同步过 | `accept` 立基线 |

## 1. 命令

```bash
cd 810_driver_test
python integrated/scripts/sync_sources.py status --cases   # 状态表 + ztest 用例增减
python integrated/scripts/sync_sources.py pull             # 只搬 SAFE
python integrated/scripts/sync_sources.py merge <rel> [--apply]
python integrated/scripts/sync_sources.py accept <rel> | --all-local
python integrated/scripts/sync_sources.py regen [--prune]
python integrated/scripts/sync_sources.py check            # 门禁：非 OK/LOCAL 一律失败
python integrated/scripts/sync_sources.py cases <rel>
```

`<rel>` 用 vendor 相对路径，例如
`projects/trng_test/cpu1_trng_test/src/trng_test.c`。

## 2. 标准流程

### 2.1 项目测试代码迭代了（最常见）

```
1) python integrated/scripts/impact_scan.py --changed projects/<...>/src/<f>.c
      → 看 IN-SET 落在哪些 set/cpu，决定要重测什么
2) sync_sources.py status --cases
      → SAFE 的文件直接 pull；CONFLICT 的看 case 清单决定怎么合
3) pull / merge+accept
4) gen_manifest.py
5) 重建对应 target（改过 CMake/overlay 就 -p always）+ 跑该套件
```

**顺序不能反**：先同步再重建，否则重建的是旧副本（`impact_scan` 结尾也会提醒）。

### 2.2 套件里要给某条用例做框架适配

直接改 `integrated/vendor/...` 里的文件即可。改完 `status` 会显示 `LOCAL` —— 这是预期，
不用 accept。等到上游同一文件也变了，才会升级成 `CONFLICT`，那时再三方合并。

### 2.3 新增测试工程 / 新 CMakeLists 引用

```
1) 改 sets/<套>/cpuN/CMakeLists.txt（target_sources / EXTRA_CONF_FILE / EXTRA_DTC_OVERLAY_FILE）
2) sync_sources.py regen          # 把新引用的文件搬进 vendor
   # 再把模块块加进 sets/<套>/itest_slots.h（见 §2.5）
3) sync_sources.py regen --prune  # 若还想删掉不再引用的陈旧文件
4) impact_scan.py --project projects/<新工程>  → 应为 IN-SET
```

### 2.4 打包交付前

```bash
python integrated/scripts/sync_sources.py check && \
python integrated/scripts/gen_slots.py --check && \
python integrated/scripts/gen_manifest.py && \
python integrated/scripts/make_handoff.py
```

`make_handoff.py` 自己会跑 `check`，**不同步就拒绝出包**（`--skip-sync-check` 只用于复现旧包）。

## 3. 硬规则

1. **不要用 cp/覆盖同步**：会静默冲掉套件适配。只用 `pull`/`merge`/`accept`。
2. **不要手工编辑 `.itest-sync/`**：状态与基线快照由工具维护；弄乱了就 `regen` 重建基线
   （相等的文件会自动重建，分叉的会列出来等你 `accept`）。
3. **两条 `main.c` 例外**：`sets/itest_all/cpu1/src/i3c_ctrl_main.c`、
   `sets/itest_crypto/cpu2/src/perf_peer_main.c` 归套件所有，**不参与同步**，
   不要在 CMakeLists 里改回 `${PRJ}/.../main.c`。
4. **目录型引用只收非 `.c`**：include 目录会被整体搬（头文件、测试向量），但 `.c` 只认
   `target_sources` 显式点名 —— 不然会把工程的 `main.c`、未启用变体一起拖进来。
5. **改动了 `sets/` 的 CMakeLists 必须 `regen`**，否则新引用的文件不在 vendor 里，构建直接报缺文件；
   同时把模块块加进 `sets/<套>/itest_slots.h`，否则它的源文件不会被编译。
6. **`sets/<套>/itest_slots.h` 是增删测试的唯一入口**（手维护，`gen_slots.py --gen` 只出初稿）。
   删一个 `ITEST_SLOT` 块 = 该模块从两个核同时退出编译并从 `itest list` 消失；合并两个块 =
   显示成一行。`gen_slots.py --check` / `make_handoff.py` 会校验「已编套件都登记了」。
   ⚠️ `status --cases` 在有 `NEW` 时**会在用例盘点段抛** `ValueError: not enough values to unpack
   (expected 2, got 0)`（状态表本身已打完）：根因 `sync_sources.py:335-337` 的 `ztest_cases()`
   对不存在的文件 `return set()`（应为 `return set(), set()`），`case_diff()` 拿它做二元解包。
   ⇒ 看到状态表里的 `NEW`（`referenced by the sets, missing in vendor/`）就**直接 `regen`**，
   **别把盘点段的崩溃当成工具坏了或状态表不可信**（只登记，未改脚本）。

## 4. 排查

| 现象 | 原因 | 处理 |
|---|---|---|
| 重建后行为没变 | 改了 projects 没同步 | `status` → `pull` → 重建 |
| `check` 报 SAFE | 源动了没搬 | `pull` |
| `check` 报 ORPHAN | CMakeLists 不再引用，vendor 还留着 | `regen --prune` |
| `merge` 报 baseline missing | 该文件从没同步过 | `accept <rel>` 先立基线 |
| 构建报缺 `xxx.h` | 头文件所在目录没被 include/引入 | 检查 CMakeLists 的 include 目录，再 `regen` |
| `status --cases` 的用例数与构建结果不符 | 该段是源码正则（`ZTEST_RE`），不剥注释、不评估 `#if` —— 被注释掉或 `#if 0` / Kconfig 门控的 `ZTEST` 也计入 | 只当**两侧文本增减**的提示；实编数量以构建期产物为准（`apps/itest` 用 `table.json` 的 `counts`，见 `qsh-test-validate` §1.11 计数口径） |
| `status --cases` 打完状态表后抛 `ValueError: not enough values to unpack (expected 2, got 0)` | 本轮存在 `NEW`：被 `target_sources` 引用的文件在 `vendor/` 里不存在，`ztest_cases()` 返回裸 `set()`、`case_diff()` 二元解包失败（`sync_sources.py:335-337`） | 先按状态表里的 `NEW` 跑 `regen`（`copied N`），再重跑 `status --cases`；**不是**工具坏了 |
| 复用 `perf_ch5`/`perf_ch6` 的套件**多收帧**（自己发的 ACK 被当数据收下），或对端回调"没被调用" | 平台 glue 的回环服务占着这两个通道（`cpu2/src/glue/echo_peer.c` 收 perf_ch5 原样发 perf_ch6）；且 mbox 驱动**每通道只存一个 callback**，同通道二次注册静默覆盖 | 查**对核**的 `perf_ch` 回环服务是否与你复用同一通道（driver_test 在 cpu2 glue，crypto 在 cpu2 `perf_peer` 包；看本核会漏）；按「握手 ACK 不走被回环通道 / 锁存后关接收」规避。机制见 `KNOWN_ISSUES` #176 |

## 链路
> **输入**← 改了 `projects/` 被引用文件 / `sets/*/CMakeLists.txt` · **输出**→ `qsh-test-run`（同步后需重建时）· **相关**→ `lib/qsh/docs/orchestrator-qsh.md`「整合套件源码同步」
