# itest 发布检查单（RELEASE）

> 适用：`apps/itest` 每次产出交付包前。版本事实源只有 `apps/itest/VERSION`；
> 本文件定义“升版本 → 构建 → 上板 → 记录 → 打包 → 留证”的顺序与放行条件。
> 装配/包格式规则见 [ADDING-TESTS.md](ADDING-TESTS.md)；设备/串口操作见
> `810_driver_test/.claude/skills/qsh-test-run` 与 `qsh-debug`。
> 本文对应**阶段 B（交付 gate）**，阶段顺序与契约 diff 规则见
> [GATES.md](GATES.md) §2。

## 0. 版本口径

| 变更 | 版本位 | 例子 |
|---|---|---|
| 新增/删除测试包、套件或 case | MINOR | 1.0.0 → 1.1.0 |
| 仅文档 / 注释 / 打包脚本 | PATCH | 1.1.0 → 1.1.1 |
| 框架装配格式或平台层不兼容改动 | MAJOR | 1.1.0 → 2.0.0 |

- `VERSION`：单行 `<major>.<minor>.<patch>`，不带 `v` 前缀。
- `CHANGELOG.md`：首条必须与 `VERSION` 完全相同，标题形如
  `## [1.1.0] - YYYY-MM-DD`。
- 交付包 `HANDOFF-MANIFEST.json.version` 取自 `VERSION`；三处不一致即拒收。

## 1. 升版本

1. 改 `apps/itest/VERSION`。
2. 在 `apps/itest/CHANGELOG.md` 顶部加同版本条目：新增 / 变更 / 已知问题 /
   两核套件与用例计数 / 上板 summary / 交付包 sha256（打包后回填）。

## 2. 包合规自检

```bash
cd 810_driver_test
python apps/itest/framework/tools/itest_pkg/cli.py --root apps/itest/driver_test --check-all
```

- 放行条件：`rc=0` 且 0 `ERROR`。WARN 逐条判断是否可接受。
- 计数以构建期 `itest_gen/<app>/table.json` / 链接后 `--verify` 为准，
  不要用 `--check-all` 的静态枚举条数。

## 3. 两核构建

```bash
# cpu2 先，cpu1 后（顺序不限，但两核都必须全新构建）
west build -p always -b 'lsqsh_evb@2os/lsqsh/cpu2'      -d <tmp>/cpu2 apps/itest/driver_test/cpu2
west build -p always -b 'lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1' -d <tmp>/cpu1 apps/itest/driver_test/cpu1
```

- 放行条件：两核 `rc=0`；构建日志的 `itest 链接后校验 ... == ... ELF` 无差异；
  记录 `zephyr.elf` / `zephyr_flash_*.bin` 的 sha256、size、mtime。
- 核对预算（`app.overlay` 实际分区）：cpu1 960 KB / 512 KiB，
  cpu2 412 KB / 348 KiB（以链接输出 `Memory region` 为准）。
- 首包名按核核对：cpu1 = `zephyr_flash_bram_xip_*.bin`@0x08000000，
  cpu2 = 非 bram 的 `zephyr_flash_*.bin`@0x08100000。

### 3.1 配置合并报告（构建后必跑）

```bash
python scripts/itest/config_report.py <tmp>/cpu1 <tmp>/cpu2
```

- 输出每核 conf/overlay 的**应用顺序**与跨文件重复赋值。
- **`pack-vs-pack` 冲突 → 返回码 2，必须处理**；`包覆盖平台`需逐条确认是否预期
  （例：`test_mbedtls_hw/conf` 按需把硬件 ALT 从 `n` 改 `y` 属于预期）。
- 交付前在交付说明记录结论（0 冲突 / N 处预期覆盖）。

## 4. 上板验证（一次干净 boot）

```bash
python scripts/flash_program.py \
  --bin <tmp>/cpu1/zephyr/zephyr_flash_bram_xip_*.bin@0x08000000 \
  --bin <tmp>/cpu2/zephyr/zephyr_flash_*.bin@0x08100000 \
  --erase 0 --verify --reset-and-run --kill-debugserver
```

- `itest list`：新增组可见，`class` 标注正确（manual/destructive 有 `[..]`）。
- 单组：`itest run <selection_id>` 全 PASS，逐 case 与源码 `ZTEST` 名对齐。
- 全量：**新 boot 的第一次批跑** `itest run all`，与上一版基线逐组比对，
  不得新增 FAIL；NOT RUN 集合不得扩大；`itest summary` 存档。
- 注意：同一 boot 反复跑 `run all` 会累积退化，不要拿“第二次更好”当结论；
  `kernel reboot cold` 在本框架上会让控制通道 mbox 死锁，换 boot 用 flash
  工具复位，不要用它。
- 串口无输出先按 `qsh-debug` attach GDB 读 PC，不猜。

## 5. 记录计数

- 两核 `registration.json` 的 `suite_total` / `test_total` 是唯一权威计数。
- 更新 `README.md`、`TEST-GUIDE.md` 的套件/用例数字，必须与构建期一致。

## 6. 打包

```bash
python scripts/itest/make_handoff.py \
  --registration cpu1=<tmp>/cpu1/itest_gen/driver_test/cpu1/registration.json \
  --registration cpu2=<tmp>/cpu2/itest_gen/driver_test/cpu2/registration.json
```

- 默认包名 `itest_handoff-v<VERSION>-<date>.zip`，输出到 `810/apps/`；
  `--tag` 可覆盖 tag（例如只交一个 app）。
- 清单必须含 `version` / `git_commit` / `git_dirty` / `suite_counts`；
  取不到的字段写 `null` 并记进 `not_verified`，不得伪造。
- 交付包不得含 `build/`、`itest_gen/`、`__pycache__`、`*.o/.elf/.bin`。

### 6.1 契约快照与 diff（2026-11-30 起强制）

打包前生成 `itest-contract/1` 快照并与上一版比对（工具：`scripts/itest/contract.py`）：

```bash
python scripts/itest/contract.py generate \
  --registration cpu1=<tmp>/cpu1/itest_gen/driver_test/cpu1/registration.json \
  --registration cpu2=<tmp>/cpu2/itest_gen/driver_test/cpu2/registration.json \
  --out apps/itest/docs/releases/<date>/contract.json
python scripts/itest/contract.py diff --old <上一版>/contract.json \
  --new apps/itest/docs/releases/<date>/contract.json
```

- 返回码 **2 = 有 breaking**（删包/删用例/`interface_rev` 变更）：**不得直接打包**，
  交用户确认后在交付说明单列。
- `additive` 可直接发布；`review` 由发布者判断是否影响下游。
- 规则与分类见 [GATES.md](GATES.md) §2.6。

## 7. 解包复核与留证

- `sha256sum -c <zip>.sha256` 通过。
- 解包检查含新增包目录（如 `driver_test/cpu1/src/test_otbn_scheme/`），
  不含构建产物（`build/`、`itest_gen/`、`__pycache__`、`*.map.gz`）。
- **强制卫生检查（2026-11-27 起，`make_handoff.py` 已内置自检）**：
  - **绝对路径 / 用户名扫描**：交付包内不得出现本机仓库绝对路径、本机用户目录
    或本机用户名；`make_handoff.py` 打包时对文本文件脱敏（→ `<repo>` / `<user>`），
    并在写盘后扫描 zip，命中即报错退出。
    资源快照 `docs/snapshots/resource-snapshot-*/cpuN/config.txt` 与 `registration.json`
    的路径**已在仓库内脱敏**（本机绝对路径 → `<repo>`），打包自检同样覆盖。
  - **历史归档**：`docs/archive/**` **不进交付包**（内含成员头带本机用户名的 tar），
    仅在仓库内保留；用 `unzip -l` 确认无 `docs/archive/` 条目。
  - **tar 元数据**：交付包不含任何 `.tar.gz`（归档已排除）；如将来要收 tar，
    先 `--owner=0 --group=0 --numeric-owner` 重建以去掉用户名/uid。
- 归档：本轮日志、镜像 sha256、`itest summary` 原文、交付包 sha256
  写进对应任务目录 / `docs/` 记录文档。
- 工作区不代管 git 提交：清单里的 `git_dirty` 如实记录，提交由用户裁决。

> **sha256 的自指约束**：zip 无法包含它**自身**的最终 sha256；权威值只放
> 同名 `.sha256` 文件（zip 之外）。`CHANGELOG` 记录的是“以 `.sha256` 为准”，
> 不内嵌具体值，避免“回填即改变 zip”的循环。
