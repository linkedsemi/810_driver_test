# CLAUDE.md — apps/itest 常驻规则

> 本文件对**进入 `apps/itest` 的任何 Claude 会话自动生效**。它回答四件事：
> 这套工程是什么、哪些测试该进来、新的一版怎么扫增量、以及版本/发布怎么落。
> 本文件是**规则**，不是测试清单——测试清单以构建期 `registration.json` 与
> [COVERAGE.md](COVERAGE.md)（长期权威表）为准。

---

## §1 边界（这是什么，不是什么）

- `apps/itest` 是 **810 侧按 prot 的 itest 平铺包框架整理的整合测试固件**：
  一个 app（`driver_test`）把若干可整目录复制的测试包装配成 cpu1 / cpu2 两个镜像。
- **唯一 app = `driver_test`**（`cpu1/` + `cpu2/`）。不要再建第二个 app；新增测试
  一律是往 `driver_test/cpuN/src/test_<id>/` 加包，并在 `packs.cmake` 加一行。
- **不是全量镜像**：cpu1 RAM / cpu2 代码区都很紧（prot cpu1 RAM 仅 **248 KiB**，板级
  `0x3E000`、口语常称 256K；cpu2 是 896 KiB 窗口内 rodata 376 / rw 384 的切分，见
  [HARDWARE.md](HARDWARE.md) §2）。"`projects/` 里有这个测试"≠"itest 该有它"。
- 工程结构、构建/烧录/运行入口见 [TEST-GUIDE.md](TEST-GUIDE.md)；框架分层与契约见
  [FRAMEWORK.md](FRAMEWORK.md)；新测试纳入要求见 [ITERATION.md](ITERATION.md)；包格式与
  增删规则见 [framework/docs/ADDING-TESTS.md](framework/docs/ADDING-TESTS.md)。

## §2 整合筛选（哪些测试该进来）

对每个 `projects/**` 的测试增量，按下列**顺序**判定；任一关不过即不并入（写明理由）：

1. **覆盖缺口**：itest 现有包是否已覆盖同一契约？已覆盖且有实测 → 不重复并入。
2. **功能性 vs 性能**：功能 / 安全语义优先；纯吞吐（perf）不占整合固件。
3. **资源可容纳**：cpu1 RAM 是硬瓶颈；静态栈 / 大缓冲尤其危险（见 §5 落点）。
   放不下时先**压缩该候选项**，仍超则整项不进并记原因。
4. **外设归属**：硬件引擎（AES/SM4/DMAC/AES-ALT 等）按 prot 归属只在 cpu2 使能；
   cpu1 不开硬件 ALT 的用例不得为"凑覆盖"强行打开。
5. **可移植性**：进包代码不得引入板级硬编码；整目录复制到 prot 仍成立。

**允许的压缩**（每项都必须写进该包 `suite.yaml.adaptations`，并在覆盖矩阵登记
原/新大小、依据、风险、恢复方式）：

- 删被别处覆盖的**重复用例**；
- 降并发线程数 / 线程栈（须有栈高水位或上板等价证据）；
- 缩小缓冲 / 改"整段大缓冲"为**滚动小缓冲分片累计**（判据不变）；
- 向量表留 flash（`static const`，不占 RAM）；
- 套件合并。

**禁止**（一律不许）：

- 改 `zassert` 判据 / 阈值 / 期待字段，或放宽断言；
- 用 `ztest_test_skip` / 改 class 掩盖失败；
- **本核没有的角色/后端用例注册后 SKIP**：必须 `#if` 整条不编译（固件里只允许自动与手动两类，
  `SKIP` 不是允许状态；详见 [ITERATION.md](ITERATION.md) §2.3）；
- 为腾空间删**既有包**的已验用例（压缩只允许发生在本轮并入的候选项自身；
  删既有覆盖必须停下来问用户）；
- 改 `projects/**`、`zephyr/soc/**`、`apps/itest/docs/archive/**`；
- 在测试包 C 代码里写死板级地址 / 引脚 / 分区名（板级信息只在平台层：
  `packs.cmake`、`cpuN/app.overlay`、`cpuN/prj.conf`、`cpuN/src/itest/port/`、`cpuN/src/glue/`）。

## §3 增量扫描流程（可复制执行）

> 在 810 仓库根（即 `apps/itest` 所在仓库的根，含 `projects/` 的那一层）执行。
> 命令不依赖调用者的当前目录：先 `cd` 到 git 顶层。`<last_release_date>` = 上一版交付日期，
> 当前上一版 = **2026-11-18**（版本号见 `VERSION` 与 `CHANGELOG.md`）。

```bash
cd "$(git rev-parse --show-toplevel)"   # 810 仓库根（含 projects/）

# 0) 取基线提交（上一版日期当天或之前的最后一个提交）
BASE=$(git log --until=2026-11-18 --pretty='%h' -1)

# 1) 以上一版发布日期为基线，列出之后的提交
git log --since=2026-11-18 --pretty='%h %ad %s' --date=short

# 2) 只看 projects 下的测试代码改动（逐文件）
git log --since=2026-11-18 --stat -- projects/

# 3) 提取新增用例名（ZTEST）
git diff ${BASE}..HEAD -U0 -- projects/ | grep -E '^\+.*ZTEST\('

# 4) 新工程目录 / 新文件
git log --since=2026-11-18 --diff-filter=A --name-only -- projects/
```

**流程（强制顺序）**：

1. 跑上面 1)–4)，把结果按工程分组，得到**候选集**。
2. 对每个候选出一张**选择卡**：`用例数 / 静态成本(ROM/RAM) / 覆盖缺口 / 决策
   (并入|压缩并入|不并入) / 理由`。
3. 把选择卡写进当轮记录 `docs/releases/<日期>/`，并把长期结论更新到 [COVERAGE.md](COVERAGE.md)
   （覆盖与裁剪总表）。
4. **交用户确认**后，才在 `apps/itest/driver_test` 落实现（加包 / 改包 / 不动）。
5. 不得有"未处理"项——每个候选必须落在 并入 / 压缩并入 / 不并入 之一。

> 自证：本流程在 2026-11-27 版本上实跑过，产出与
> `docs/releases/2026-11-27/ITEST覆盖与裁剪-2026-11-27.md` 的候选集一致（见该文 §1）。

## §4 版本与发布

- **`VERSION` 是唯一版本事实源**：单行 `<major>.<minor>.<patch>`，不带 `v`。
  升位规则见 [framework/docs/RELEASE.md](framework/docs/RELEASE.md) §0
  （增删包/套件/case = MINOR；纯文档/注释/脚本 = PATCH；不兼容改 = MAJOR）。
- **`CHANGELOG.md`**：首条必须等于 `VERSION`，标题 `## [<version>] - <YYYY-MM-DD>`；
  含 新增 / 变更 / 已知问题（含 O-59）/ 两核套件与用例计数 / 上板 summary /
  交付包 sha256（打包后回填）。
- **发布检查单** [framework/docs/RELEASE.md](framework/docs/RELEASE.md)：
  升版本 → `--check-all` → 两核 `west build -p always` → `--verify` 无差异 →
  一次干净 boot 上板 → 记录计数 → `make_handoff.py` 打包 → 解包复核留证。
- **交付包**：`python scripts/itest/make_handoff.py ...`，默认名
  `itest_handoff-v<VERSION>-<date>.zip`，落 `810/apps/`，附 `.sha256`；
  manifest 必须含 `version` / `git_commit` / `git_dirty` / `suite_counts`。
- 三处版本（`VERSION` / `CHANGELOG` 首条 / manifest.version）不一致即拒收。

## §5 落点（证据与记录放哪）

- **覆盖与裁剪矩阵**：长期权威表是 [COVERAGE.md](COVERAGE.md)（含各包计数、压缩项
  「原→新/收益」）；当轮明细与过程记录放 `docs/releases/<日期>/`。删用例的恢复方式必须
  可执行，并同时登记在 `suite.yaml.adaptations`。
- **计数权威**：两核构建产物 `build/<cpu>/itest_gen/<app>/<cpu>/registration.json`
  的 `suite_total` / `test_total`（`source=preproc`，已过 Kconfig 门控）。
  `README.md` / `TEST-GUIDE.md` / 覆盖矩阵的计数必须与之相同。
- **证据目录**：本轮原始日志 / 镜像 md5 / 上板 `itest summary` 原文放任务级
  `tmp_work/<任务>/`（结构约定见各任务的 `plan.md`）；长期结论写进 `docs/`，
  不放 `tmp_work/`。
- **资源约束**：静态线程栈 / 大缓冲**不得落进 SHMEM 窗口 `0x100BE000`**（本板地址；
  prot `0x100FC000`，见 [HARDWARE.md](HARDWARE.md) §8）；
  改完用 map + `.config` + 符号地址核对（见 `RELEASE.md` §3）。

## §6 指向（详细文档）

| 主题 | 文档 |
|---|---|
| **项目覆盖总表（并入 / 裁剪 / 优化）** | [COVERAGE.md](COVERAGE.md) |
| 板级 / 内存 / 分区 / DTS / 占用 | [HARDWARE.md](HARDWARE.md) |
| 与 prot 的移植适配（三层/归属/交付包） | [PORTING.md](PORTING.md) |
| 框架分层 / 控制面·结果面契约 | [FRAMEWORK.md](FRAMEWORK.md) |
| **两阶段门禁（并入 → 交付 → 反馈闭环）** | [framework/docs/GATES.md](framework/docs/GATES.md) |
| 新测试纳入要求（判据/预算/压缩/验收） | [ITERATION.md](ITERATION.md) |
| 新增/停用/删除测试、解耦要求、外设归属、资源坑 | [framework/docs/ADDING-TESTS.md](framework/docs/ADDING-TESTS.md) |
| 搬到 prot / 其它板的逐步操作 | [framework/docs/PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) |
| 构建 / 烧录 / 运行 / 当前测试组 | [TEST-GUIDE.md](TEST-GUIDE.md) |
| 发布检查单 | [framework/docs/RELEASE.md](framework/docs/RELEASE.md) |
| 当轮过程记录 | [docs/releases/](docs/releases/) |
