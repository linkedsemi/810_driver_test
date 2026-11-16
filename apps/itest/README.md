# itest —— 双核驱动/加密测试套件（810 → prot）

这套工程把 810 的全部驱动/加密测试组织成**可整目录复制的测试包**，由一份清单
（`packs.cmake`）装配成两核镜像，运行期用 shell 命令 `itest list/run/summary` 调度。
目标是把同一套测试搬到 prot（或其它板）时，**测试包不改，只改平台层**。

## 目录

```
apps/itest/
├── framework/          # 框架本体：core/common/port/cmake/tools；docs/ 放新增测试/移植/迁移/变更文档
├── driver_test/        # 驱动测试 app（cpu1 主核 + cpu2 业务核）
├── crypto_test/        # 加密测试 app（mbedtls / OTBN / perf / crypto_api / otbn_deleg 均已并入）
└── TEST-GUIDE.md       # 工程用法、构建/烧录/运行、当前测试组
```

一个 app 的形态（其余都由它派生）：

```
<app>/
├── packs.cmake           # 唯一装配清单：_cpu1 / _cpu2 / _dual 三栏
├── platform.yaml         # 平台常量 + dtsguard 守卫（保护哪些 DT 节点/属性）
├── cpu1/{app.overlay,prj.conf,CMakeLists.txt,src/{itest,glue,test_<id>}}
└── cpu2/{...}
```

## 快速开始（810）

```bash
# 服务端/构建机：两核各自独立构建（顺序不限；对核清单在运行期协商）
west build -p auto -b lsqsh_evb@2os/lsqsh/cpu2            -d <build>/cpu2 apps/itest/driver_test/cpu2
west build -p auto -b lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1   -d <build>/cpu1 apps/itest/driver_test/cpu1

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

## 当前验收状态（2026-11-16）

- **框架**：对核用例清单改为运行期协商；两核**构建产物互不依赖**（cpu1 可在没有
  cpu2 的 `registration.json` 时独立构建，对核行按静态候选 + 启动后清单裁剪）。
  `framework/tests/host/group/run.sh` **0 failure**。
- `driver_test`：cpu1 **17 套件/172 用例**、cpu2 **70 套件/195 用例**；
  `itest run all` **pass=17 fail=0 incomplete=0 not run=3**；`i3c` 33/33（连跑 3 次，
  `big_256` 稳定）、`spi_spif` 36/36、`i2c` 47/47；手动组 `iopmp_probe` PASS 1/1、
  `app_iwdg_reset` PASS 1/1。解耦镜像与正常镜像的 `list`/`run all`/`summary` 一致。
- `crypto_test`：cpu1 **20 套件/141 用例**（去掉 uart 骨架包、perf 合并为单 ztest；SM4
  用例按归属裁掉）、cpu2 **8 套件/67 用例**（perf_peer 合并为单 ztest）。
  `perf` 输出统一为 `[cpu1] PERF otbn | ...` / `[cpu2] PERF hw | ...`，只含 OTBN 与
  硬件加速（RSA 模幂 1024/2048/4096）。
  `otbn`（含 `mix_ecdsa_sha256_stream`）、`otbn_selftest`、`mbedtls`、`otbn_deleg`、
  `perf` 均 PASS。`crypto_api` 仍暂不启用（与 mbedtls SHA `HARDWARE_ALT`
  重复注册 IRQ80）。
- 逐项记录见 `reports/2026-11-16-1/itest_driver_test/README.md`（不在交付包里）。

## 交付给 prot 时

1. 解压交付包，把 `framework/` 与目标 app 目录放进 prot 仓库（推荐 `apps/itest/`）。
2. 按 [PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) 重写 `packs.cmake` 的选择面、
   `cpuN/app.overlay`、`cpuN/prj.conf`、`cpuN/src/itest/port/`、`cpuN/src/glue/`。
3. 测试包（`cpuN/src/test_<id>/`）**不改**；需要板级差异时只改平台层。
4. 按 [PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) §8 的验收清单逐项过。

**外设归属是第一约束**：prot 的 cpu1/cpu2 模块归属以
`记录文档/prot_cpu1_cpu2模块归属与IOPMP配置-2026-10-28.md` 为准（一个外设只在一个核
使能；DMAC/SPI/IOPMP 尤其）。新增测试前请先读 [ADDING-TESTS.md](framework/docs/ADDING-TESTS.md) §7。
