# itest —— 双核驱动/加密测试套件（810 → prot）

`apps/itest` 把 810 的全部驱动/加密测试组织成**可整目录复制的测试包**，由一份装配
清单（`packs.cmake`）编成两核镜像，运行期用 shell 命令 `itest list/run/summary` 调度。
目标是同一套测试搬到 prot（或其它板）时，**测试包不改，只改平台层**。

- **唯一 app = `driver_test`**（`cpu1/` + `cpu2/`）。不要再建第二个 app；新增测试一律是
  往 `driver_test/cpuN/src/test_<id>/` 加包 + 在 `packs.cmake` 加一行。
- 不是 `projects/` 的镜像：cpu1 RAM / cpu2 ROM 都很紧，**选择与压缩有硬要求**（见
  [ITERATION.md](ITERATION.md)）。
- 原 `crypto_test` 已于 **2026-11-18 删除**（源码归档在
  [docs/archive/](docs/archive/)），历史段落中的 `crypto_test` 仅作留痕。

> **文档纪律**：**每个主题只有一份权威文档**（下表「权威性」列）；日期性/过程性记录
> 一律放 `docs/releases/<日期>/`，不进顶层文档，避免两份事实漂移。

---

## 文档地图（想查什么，读哪本）

| 主题 | 文档 | 何时读 | 权威性 |
|---|---|---|---|
| **构建 / 烧录 / 运行 / 当前测试组** | [TEST-GUIDE.md](TEST-GUIDE.md) | 实操前、查命令口径 | 权威（操作） |
| **覆盖与裁剪总表**（projects → itest） | [COVERAGE.md](COVERAGE.md) | 查某工程进了没、为何裁剪 | 权威（覆盖表） |
| **板级 / 内存 / 分区 / DTS / 占用** | [HARDWARE.md](HARDWARE.md) | 改平台层、查地址/占用 | 权威（布局） |
| **与 prot 的移植适配** | [PORTING.md](PORTING.md) | 交付/长期同步前 | 权威（移植事实） |
| **框架分层 / 控制面·结果面契约** | [FRAMEWORK.md](FRAMEWORK.md) | 改框架、读协议、摸清结构 | 权威（框架） |
| **新测试纳入要求**（判据/预算/压缩/验收） | [ITERATION.md](ITERATION.md) | 加测试前 | 权威（迭代要求） |
| 新增 / 停用 / 删除测试（机械步骤） | [framework/docs/ADDING-TESTS.md](framework/docs/ADDING-TESTS.md) | 加包/改包时 | 权威（操作） |
| 移植逐步操作与验收清单 | [framework/docs/PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) | 搬板时 | 权威（操作手册） |
| 发布检查单 | [framework/docs/RELEASE.md](framework/docs/RELEASE.md) | 发版/打包前 | 权威（流程） |
| 常驻规则（边界/筛选/扫描/版本） | [CLAUDE.md](CLAUDE.md) | 自动加载 | 规则 |
| 版本事实源 / 变更 | [VERSION](VERSION) / [CHANGELOG.md](CHANGELOG.md) | 查版本、看本轮改动 | 权威（版本） |
| 当轮过程记录（合并范围、验证、Q&A） | [docs/releases/](docs/releases/) | 回溯某一轮发生了什么 | 历史（非权威） |
| 编译产物快照（dts/config/map/注册表） | [docs/snapshots/](docs/snapshots/) | 核实际生效布局/计数 | 证据 |
| 已删除 app 源码 | [docs/archive/](docs/archive/) | 找回历史覆盖 | 历史 |

---

## 快速开始（810）

```bash
# 两核各自独立构建（顺序不限；对核清单在运行期协商）
west build -p auto -b lsqsh_evb@2os/lsqsh/cpu2           -d <build>/cpu2 apps/itest/driver_test/cpu2
west build -p auto -b lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1  -d <build>/cpu1 apps/itest/driver_test/cpu1

# 两核同一次会话烧录（--erase 0 是整片擦除）
python scripts/flash_program.py \
  --bin <build>/cpu1/zephyr/zephyr_flash_bram_xip_*.bin@0x08000000 \
  --bin <build>/cpu2/zephyr/zephyr_flash_*.bin@0x08100000 \
  --erase 0 --verify --reset-and-run
```

串口：cpu1 控制台 COM16，cpu2 原生日志 COM18。然后：

```
itest list             # 列组；manual/destructive 组带 [..] 标注
itest run <selection_id>
itest run all          # 逐组串行；manual/destructive 成员不启动，只打提示
itest summary          # 本轮/最近一轮的分组与逐 case 结论
```

> 详细口径（对核协商、list 合并、run all 过滤、判定四态、IO 复用、外设归属）见
> [TEST-GUIDE.md](TEST-GUIDE.md) §2–§7。

---

## 交付给 prot

1. 解压交付包，把 `framework/` 与 `driver_test/` 放进 prot 仓库（推荐 `apps/itest/`）。
2. 按 [PORTING.md](PORTING.md) 理解三层分离与外设归属，按
   [framework/docs/PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) 逐步骤重写平台层
   （`packs.cmake` / `cpuN/app.overlay` / `cpuN/prj.conf` / `port/` / `glue/`）。
3. 测试包（`cpuN/src/test_<id>/`）**不改**；需要板级差异时只改平台层。
4. **外设归属是第一约束**：一个外设只在一个核使能（DMAC/SPI/IOPMP 尤其），详见
   [PORTING.md](PORTING.md) §4。
5. 交付包结构与命名/版本见 [PORTING.md](PORTING.md) §6；发版流程见
   [framework/docs/RELEASE.md](framework/docs/RELEASE.md)。

---

## 目录

```
apps/itest/
├── framework/          # 框架本体：core/common/port/cmake/tools/tests；docs/ 放框架级规范
├── driver_test/        # 唯一 app（cpu1 主核 + cpu2 业务核）
├── docs/
│   ├── releases/       # 每轮记录 + 交付清单/sha（按日期子目录；历史，非权威）
│   ├── snapshots/      # dts/config/map/注册表快照
│   └── archive/        # 历史长文与已删 app 源码
├── README.md           # 本文件：门面 + 文档地图
├── CLAUDE.md           # 常驻规则
├── TEST-GUIDE.md       # 构建/烧录/运行（实操）
├── COVERAGE.md         # 覆盖与裁剪总表（权威）
├── HARDWARE.md         # 板级/内存/分区/DTS/占用（权威）
├── PORTING.md          # 与 prot 的移植适配（权威）
├── FRAMEWORK.md        # 框架分层/契约（权威）
├── ITERATION.md        # 新测试纳入要求（权威）
└── VERSION / CHANGELOG.md
```

一个 app 的形态（其余都由它派生）：

```
<app>/
├── packs.cmake           # 唯一装配清单：_cpu1 / _cpu2 / _dual 三栏
├── platform.yaml         # 平台常量 + dtsguard 守卫（保护哪些 DT 节点/属性）
├── cpu1/{app.overlay,prj.conf,CMakeLists.txt,src/{itest,glue,test_<id>}}
└── cpu2/{...}
```

---

## 当前版本与验收

- **版本**：以 [VERSION](VERSION) 为准（`1.1.1`）。交付包
  `itest_handoff-v1.1.1-2026-11-30.zip` + `.sha256`（sha256 以同名 `.sha256` 为准）。
  1.1.1 相对 1.1.0 为**平台耦合修复 + 交付/装配元数据**，并把 s12 并回 `otbn_slot`（`otbn_race` 包删除，用例数守恒），
  详见 [docs/releases/2026-11-30/](docs/releases/2026-11-30/) 与 [CHANGELOG.md](CHANGELOG.md)。
- **构建定稿计数**（`registration.json`）：cpu1 **30 套件 / 324 用例**（RAM **208/512 KiB**）；
  cpu2 **71 套件 / 265 用例**（ROM 364/412 KiB、RAM 288/348 KiB）。对 prot 余量：cpu1 248→**40**、
  cpu2 `ram_ro` 376→12、`ram` 384→96 KiB（cpu1 完成第二轮压缩）。
- **上板 summary（1.1.0 final_acceptance_5，两遍干净 boot 与 acceptance_4 逐项一致）**：**`pass=20 fail=1 incomplete=1
  not run=4`**。fail=1 = `trng0`（B2 共享树）；incomplete=1 = `otbn_deleg 34/47`（13 角色 SKIP、
  0 FAIL）；not run=4 = 破坏性/手动（`app_iwdg_reset`/`iopmp_probe`/`sec_iwdg_reset`）；s12 已并回 `otbn_slot`，不再单独占组。
  `fifo full` 每轮 cpu2 16（含 ch6 2 条 + ch9 14 条）；`hello=-116` 无。
- **1.1.1 上板证据范围**：平台耦合改动（flash/sec_iwdg/pwm）后复测记录为
  `itest run trng`（trng0 **8/9 FAIL** = `apb_monobit_8k` ones≈64%，B2 驱动缺陷；
  trng1 15/15 PASS）。**1.1.1 未随版重跑全量 `run all`**——发布口径引用
  1.1.0 final_acceptance_5，见 [docs/releases/2026-11-30/](docs/releases/2026-11-30/)。
- **计数权威**：两核构建期 `registration.json` 的 `suite_total` / `test_total`；
  README/TEST-GUIDE/COVERAGE 的数字必须与之相同。
- **本轮验证细节与环境 blocker**：见当轮记录
  [docs/releases/2026-11-27/](docs/releases/2026-11-27/)、
  [docs/releases/2026-11-30/](docs/releases/2026-11-30/) 与 CHANGELOG。
