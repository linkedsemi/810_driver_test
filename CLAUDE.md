# CLAUDE.md — 810_driver_test 快速上手指南

> **LSQSH 驱动批量自动化测试工程集**。`i3c_dualcore_test` 为首个样板工程。
>
> **分级路由**：碰硬件/构建 → runner agent；纯文档 → keeper agent；
> 纯代码分析 → 直接派 agent；纯查询不需要 agent。
>
> **强制 Skill 调用**：硬件/调试问题 → 先 Read `qsh-debug/SKILL.md`；测试问题 → `qsh-test-run`；
> 工程生成 → `qsh-test-gen`；调试方法论 → `embedded-debug`。禁止自行摸索。

> **知识文档位置**：本工程的知识文档统一在
> [`810_driver_test/.claude/knowledge/`](.claude/knowledge/)
> （入口 [`.claude/knowledge/index.md`](.claude/knowledge/index.md)），包含
> `KNOWN_ISSUES` / `OPEN_ITEMS` / `SPEC_REFERENCE` / `FRAMEWORK_MAP` / `HARDWARE_SETUP` /
> `DEFECT_ANALYSIS_2026-09-17` / `TRIAGE_*`。
> 从工作区根 `D:\zephyr4_0` 层的会话（非 810 子目录里的 agent）访问时，路径为
> `810_driver_test/.claude/knowledge/`。

## 1. 硬件环境

**板卡**：`lsqsh_evb@2os`（双核 AMP）
- cpu1 = target (uart1), cpu2 = controller (uart5)
- 接线：I3C5 ↔ I3C6 跨核对连；CKLink 连 JTAG

**串口**：非固化，需动态识别（MCP2200=cpu2, CH342=cpu1）。详见 [`HARDWARE_SETUP.md`](.claude/knowledge/HARDWARE_SETUP.md)。

## 2. 测试工程

**都可导出，故不在此登记**（登记 = 漂移源）：

| 信息 | 权威来源 |
|---|---|
| 工程清单 | `ls projects/` |
| 跑哪些工程 | `regression/cases.yaml`（**只列工程**）|
| 某工程跑哪些 case | `projects/<工程>/tests/cases.yaml`（工程自声明；**缺则 run_all 报错**）|
| 单核 / 双核 | `projects/<工程>/` 下 `cpu*` 子目录数 —— **2 = 双核，1 = 单核** |

**新增工程四步**（缺一即不跑）：建骨架 → 写 `tests/run_test.py` → 写 `tests/cases.yaml` 声明 case
→ 在 `regression/cases.yaml` 登记该工程。双核**无需**登记任何表（由目录数自动识别）。
工程说明与外部接线登记见 [`README.md`](README.md) §4；完整规范见 SPEC_REFERENCE §6.4.5。

GPIO toggle 线程在 cpu1 侧自动编入（PA05/PA07，500ms），
配置集中于 `common/common_sources.cmake` + `common/gpio_toggle.c`。

## 3. 调用入口

```bash
# 全量回归
python regression/run_all.py                    # 预检 + 全部启用 case
python regression/run_all.py --no-precheck      # 跳过预检
python regression/run_all.py --dry-run          # 只列 case，不执行

# 单工程 / 单 case
cd 810_driver_test/projects/<driver>_test/tests
python run_test.py                                    # 单工程回归
python scripts/dbg_run.py --case case_<name> --timeout 35  # 单 case 调试
```

**输出归档**：全量回归 `reports/<YYYY-MM-DD>-<idx>/`；单模块测试 `reports/module/<YYYY-MM-DD>-<idx>/`（后者不入库）

**临时内容**：一次性工程 / 脚本 / 日志一律放 `tmp/`（已 gitignore），定期清理或合并回正式代码。⚠️ `tmp/` 可能被**整目录清空（含 README）**，规则以本文与 `SPEC_REFERENCE` 为准

**交付物落点**：`tmp/` 用户不会看且会被定期清理；**需要给用户看的报告/结果必须写进 `reports/<会话>/<工程>_<case>/`**（单模块写 `reports/module/<会话>/...`），不能只放 tmp

**问题记录证据**：不引用 `reports/` 作证据；内联结论 + `810_driver_test@<12 位 sha>`（规范见 `SPEC_REFERENCE` §6.4.7.1）

**模块内容记录**：模块自身的地址/分区、寄存器怪癖、接线、已知缺陷、测试预期写进该工程 `tests/COVERAGE.md`；全局文档只放跨工程规则与索引（`SPEC_REFERENCE` §6.3 / §6.5.3）

## 4. 核心规范速查（必读）

> 完整规范见 [`SPEC_REFERENCE.md`](.claude/knowledge/SPEC_REFERENCE.md)。

### 4.1 固件编写

| 规则 | 说明 |
|------|------|
| **test_main() 不返回** | 必须 `k_thread_join(&dispatcher_thread, K_FOREVER)`，否则 LOG_PANIC → 8ms 死窗 |
| **ISR 禁打日志** | 只记账，dispatcher 线程汇总打印 |
| **统一 LOG_INF** | 走 `LOG_INF`（不用 printk），prj.conf 必带 `CONFIG_LOG_MODE_DEFERRED=y` |
| **公共结果模块** | 统一用 `common/test_results.c`（`tr_init/tr_record`），禁止私有 results |

### 4.2 构建与配置

| 规则 | 说明 |
|------|------|
| **统一 CMake 入口** | `include(${CMAKE_CURRENT_SOURCE_DIR}/../../../common/common_sources.cmake)` |
| **工程分型选 board** | 单核 `@1os/lsqsh/cpu1`、双核 `@2os/lsqsh/cpu{1,2}`；入口走 `TARGET_ROM_START` 不硬编码（SPEC_REFERENCE §6.1.10） |
| **ztest 详细输出** | `CONFIG_ZTEST_VERBOSE_OUTPUT=y`，否则逐项 MISSING |
| **libc 三件套** | `CONFIG_PICOLIBC=y` + `CONFIG_NEWLIB_LIBC=n` + `CONFIG_MINIMAL_LIBC=n`（缺一构建失败，KNOWN_ISSUES #58） |
| **overlay 修改后** | 必须删 build 全量重建 |
| **复用收敛** | 多工程共用内容只改 `common/`（SPEC_REFERENCE §6.1.9） |

### 4.3 测试执行

| 规则 | 说明 |
|------|------|
| **结果判定** | 单核=全项 PASS + SUCCESSFUL；双核=同名项双核 PASS |
| **判定细节** | ⚠️ 各族口径**不完全相同**（23 份 `run_test.py` 分 **7 个**判定家族）。**改判定前先看 [SPEC_REFERENCE §6.2.4 判定规则总表（冻结）](.claude/knowledge/SPEC_REFERENCE.md#624-判定规则总表冻结2026-09-18)** —— 那是唯一真源，含各族规则 + 「明确不做」清单 |
| **改哪一层要验什么** | 框架已分层（L3 编排 / L1 采集 / L0 契约 / L2 处理）。**改前先看 [FRAMEWORK_MAP.md](.claude/knowledge/FRAMEWORK_MAP.md)** —— 它给出"改哪层只需离线重放、改哪层必须上板"的判据 |
| **串口无输出兜底** | `python scripts/dump_results.py --json` GDB 读内存。⚠️ 兜底有**独立性门**：`mem_state==ok` **且** 串口见 `ZT_BOOT`，缺一则 mem 项被剔除（防读到上一轮 RAM 残留） |
| **log 门禁** | load 后几秒内无输出直接判失败 |

## 5. 常见现象速查

| 现象 | 最可能原因 | 处理 |
|------|-----------|------|
| DebugServer 起不来 | FlashProgrammer 占用 | `taskkill` → 重启 DS |
| 串口只有 `\x00` | DS 连接残留 | gdb detach 一次 |
| **load 后串口 0 行** | 崩溃 / `$pc` 设错（单核脚本硬编码 2os 入口）/ cpu2 未 hold / overlay 缺 chosen；**带 eth1 工程**另疑 PHY 复位自旋挂死 | **先抓 CPU 再查配置**（KNOWN_ISSUES #38/#39/#40/#56/#57/#71） |
| load 极慢（~190s） | 写包参数未调大 | `set remote memory-write-packet-size 16384` |
| PASS/FAIL 相反 | ANSI 重绘前缀 | `re.search()` 不锚点 |
| 逐项 MISSING | verbose 输出关了 | `CONFIG_ZTEST_VERBOSE_OUTPUT=y` |
| **合并 set 里 peer 组全塌**：`i3c_*` 0/35、pinmux `peer refused I2C mode`、`peer otbn` `rc=-28`、`fifo full, channel: 9` | ① 会话中做过**恢复性复位**（`--erase-only --reset-and-run` / GDB reset）⇒ cpu2 不消费 mbox；② 本 boot 的 `itest peer otbn` 没返回过 `rc=0`（`mode_thread` 被占）；③ 跑过 `iopmp`（固件要求它独占 boot） | 三条都**重烧两 bin** 再跑（单纯复位不够）；`iopmp` 排最后一组（KNOWN_ISSUES #137 · `qsh-test-run` §4.2/§5） |
| **代理/委派操作（如 flash1 erase）延迟 11~18 s** | ztest 线程默认**协作式 -1 不可抢占**，与 system workqueue 同为 -1；长 CPU 侧计算（OTBN keygen/safegcd）不让出 ⇒ 委派 work 被饿死 | 吞吐/代理类测试设 `CONFIG_ZTEST_THREAD_PRIORITY=5`（可抢占）；可用 cpu1 空闲的 flash-only 用例对照（≈17.8 ms） |

完整清单：[`KNOWN_ISSUES.md`](.claude/knowledge/KNOWN_ISSUES.md)

## 6. 文档索引

| 主题 | 文档 | 何时查阅 |
|------|------|---------|
| **工程集门面** | [`README.md`](README.md) | 工程清单 + 外部接线登记 + 构建/运行命令（人读） |
| **知识包入口** | [`.claude/knowledge/index.md`](.claude/knowledge/index.md) | 技能/文档关联入口（含全部知识文档，根目录已不再放这些文件） |
| **perf 报告规则** | [`apps/perf_test/CLAUDE.md`](apps/perf_test/CLAUDE.md) | 生成/修改 perf 报告前必读（只数据 + 环境，无历史/口径说明） |
| **未决项台账** | [`OPEN_ITEMS.md`](.claude/knowledge/OPEN_ITEMS.md) | **开工前先看**：待拍板/待验证项；每轮回复末尾须附其未决清单 |
| 硬件接线/环境配置 | [`HARDWARE_SETUP.md`](.claude/knowledge/HARDWARE_SETUP.md) | 初次搭建（硬件环境唯一源） |
| **固件规范完整版** | [`SPEC_REFERENCE.md`](.claude/knowledge/SPEC_REFERENCE.md) | **编写/修改固件时必读** |
| 已知坑完整清单 | [`KNOWN_ISSUES.md`](.claude/knowledge/KNOWN_ISSUES.md) | 遇到问题时 |
| **框架分层索引** | [`FRAMEWORK_MAP.md`](.claude/knowledge/FRAMEWORK_MAP.md) | 改框架前查"改哪层要验什么" |
| Supervisor agent | `.claude/agents/runner.md` | 理解路由逻辑 |
| Skill 清单 | `.claude/skills/`（本仓内置 qsh + core 技能） | 需要特定 skill |
| 文档规范 | `.claude/skills/doc-writing/references/writing-spec.md` | 写文档/改文档前必读 |

## 7. 临时产物与目录纪律（用户裁定）

- **构建 / 运行 / 调试的临时产物一律放 `tmp_work/`**（本工程 `.claude/tmp_work/` 或当前
  target 的 `.claude/tmp_work/`）；不得落在工程根、`apps/`、`projects/` 等目录。
- **不允许自动新建目录**（工程根 / 仓库根 / 工作区根）；确需新目录先说明用途并征得用户同意。
- `.claude/skills/`、`.claude/agents/` 是随仓库分发的技能/子代理副本（可入库）；
  `.claude/tmp_work/`、`.claude/work-flow/` 是本机临时区，不入库。
