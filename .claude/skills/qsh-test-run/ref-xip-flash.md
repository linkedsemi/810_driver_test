# XIP 固件固化与启动测试（flash 烧录）

把固件烧进板载 SPI flash 后从 flash 启动测试（`SPEC_REFERENCE.md` §6.7）。与 RAM load
互补：持久化、断电不丢，适合 XIP 启动类测试/固化镜像。

## 烧录命令

```bash
# 单次烧录（读/写/校验都在 scripts/flash_program.py）
python 810_driver_test/scripts/flash_program.py --bin zephyr_flash_xxx.bin@0x08000000 --verify
# 双核 ★必须一次会话（全片擦会擦掉另一核，`KNOWN_ISSUES.md` #14）
python 810_driver_test/scripts/flash_program.py --bin cpu1.bin@0x08000000 --bin cpu2.bin@0x08100000 --verify
# 读回 + 与源比对
python 810_driver_test/scripts/flash_program.py --dump-out rb.bin --dump-addr 0x08000000 --dump-len 0x1000 --compare cpu1.bin
```

> ⚠ **读回后板子不运行**：`--dump-out` 走硬复位连接（`ConnectType=1`）且 `ResetAndRun=false`
> ⇒ 读回完板子停在复位后，随后串口探针静默**不是**固件挂死。恢复 = GDB `reset`+`continue`
> 或重烧带 `--reset-and-run`（KNOWN_ISSUES #130 / qsh-test-run §8）。

> ⚠ **`DebugServer Start error, can't connect to target`（1 s 内失败）≠ 脚本/路径问题**：单跑
> `DebugServerConsole.exe -debug connect`，看 `Read IDCODE` 行的 **`Manufid`** —— `0x7ff` / `Invalid IDCODE`
> = 目标侧不通（停手交人工）；`0x5b7`（如 `0x10000b6f`）= 目标通，直接重烧。判据表见 `qsh-debug` §2.2b。

```bash
# 烧录→启动→采集一键（token 前缀默认 I3C_TEST，按固件用 --prefix 指定）
python tests/scripts/dbg_run.py --xip --bins cpu1.bin@0x08000000,cpu2.bin@0x08100000 --timeout 15
python tests/scripts/dbg_run.py --xip --bins hello.bin@0x08000000 --timeout 10 --prefix HELLO
```

## 烧录前按核核对产物名（★ G-ITEST-CPU2-WRONG-ARTIFACT-BRAM-XIP）

同一 build 目录下并存两类产物，**按核选错即静默覆盖 cpu1 RAM**：

| 核 | 2os 标准 / XIP 组合用哪个 | 地址 |
|---|---|---|
| cpu1 | `zephyr_flash_bram_xip_*.bin`（合并 header/pad/payload） | `0x08000000` |
| cpu2 | **非 bram** 的 `zephyr_flash_*.bin`（RAM 镜像，cpu1 `boot_cpu2` 装载） | `0x08100000` |

- **错用 cpu2 `*_bram_xip_*.bin` 的形貌**：cpu1 出现**两段 BOOTROM 序列**、
  `boot_cpu2: address:` 打印中途截断、第二次启动停在 `[itest] cpu1 image` 之后、无
  `boot_peer`/`peer READY`、cpu2 串口 0 字节。
- **机制**：该产物带装载 stub `exe_addr=0x10124000`，落在 cpu1 XIP 的 SRAM 区
  `0x10100000–0x10140000` 内；`boot_cpu2()` 拷贝时覆盖 cpu1 自己的 RAM。
- **判据 = 区间相交**：读 cpu2 产物 stub 的 `exe_addr`，与 cpu1 XIP 运行区间比对；相交即命中。
  非 bram `zephyr_flash_*_cpu2.bin` 入口 `0x10000000` 在窗口外，同一引导流程正常。
- **纪律**：烧录命令生成后逐核核对**产物名**再执行；两个 bin 仍须一次会话烧录
  （`--erase 0` 全片擦）。同族 `KNOWN_ISSUES` #162/#164。

## 板级 `flash1` 容量误声明 ⇒ `addr4b`（★ G-CPU1-XIP-FLASH1-32MB-4B-ADDR）

- **形貌**：2os cpu1 XIP 启动后 cpu2 串口 0 B；cpu1 `boot_cpu2: test_word fail` / `rc=-22`；
  GDB 直读 XIP 映射 `0x08100000` 的镜像头却正确（`test_word` / `offset` / `exe_addr` 全对）
  ⇒ 不是烧录问题。
- **机制**：板级 dts（ed217 树）把 `flash1` 声明成 32 MB（>16 MB）⇒ LS flash 驱动 `addr4b=true`、间接读发
  4 字节地址；`boot_cpu2()` 用 `flash_read(offset = cpu2_boot_addr - CACHE1_ADDR)` 读镜像头时得错数据。
  RAM overlay 往往已补 4 MB 覆盖，**XIP overlay 容易漏**。
- **处置**：工程 overlay 最后一项追加 `&flash1 { reg = <0x08000000 DT_SIZE_M(4)>; };`。
- **盲区**：1os flash 用例只断言 `flash_read()==0`、不校验内容 ⇒ 误读可静默 PASS。
- 详见 `KNOWN_ISSUES` #207。

## 要点（实测，`SPEC_REFERENCE.md` §6.7 / `KNOWN_ISSUES.md`）

- **默认测试（单核/双核）= 全 RAM**（现有流程，不烧 flash）
- **XIP 标准组合 = cpu1 XIP + cpu2 RAM**（★ 默认 XIP 场景）：
  - cpu1 用 `lsqsh_evb@2os_xip/lsqsh/cpu1` 构建（XIP 执行 + boot 引导）→ 烧 `0x08000000`
  - cpu2 用**标准 2os** `lsqsh_evb@2os/lsqsh/cpu2` 构建（RAM 固件）→ 产物
    `zephyr_flash_*.bin` 也烧进 flash `0x08100000`，由 cpu1 XIP boot 搬运启动
  - 两个 bin **一次会话**烧录（全片擦会擦掉另一核）；`--reset-and-run` 复位启动
- **CKLink 互斥**：烧 flash 时 DebugServer 必须退出（flash_program.py 检测并警告，
  `--kill-debugserver` 强制杀）；烧完要 GDB 再启 DebugServer。**无两遍烧录法、无 GDB load**
- 地址约定：cpu1@0x08000000、cpu2@0x08100000（**地址在 test_common.sh 环境变量
  `CPU1_XIP_ADDR`/`CPU2_XIP_ADDR` 集中掌握，test.sh 引用，不散落硬编码**）
- 启动方式：`--reset-and-run`（烧完自动复位从 flash 启动）；无效时
  `--no-reset-run --gdb-reset`（烧完后 DebugServer 已空闲，reset 启动）
- 结果判定：`FP_OK: <name>@<addr>` + 退出码 0；失败看 `Bins\flash-programer.log` 尾部
- 环境变量：`FP_EXE`/`FP_ALGO`/`FP_LOG` 可覆盖工具路径；**默认已用工程内
  打包副本**（`tools/flash_program/`，自包含），外部 `C:\user_file\...` 仅回退

## 双 XIP（cpu1 + cpu2 都 flash 就地执行）

标准组合是 cpu1 XIP + cpu2 RAM（见上）。要两核都就地 XIP 时，**cpu2 不能用工程默认的
`zephyr_flash_bram_xip_*.bin`**：

- 该产物带 image header，装载 stub 的 `exe_addr = 0x10124000`，**落在 cpu1 XIP 的 SRAM 区
  `0x10100000–0x10140000` 之内**；cpu1 `boot_cpu2()` 拷 stub 时**覆盖自己的 RAM**。
- 形貌：`RAW CTRL (0 lines)`（控制器一行都没有）+ TGT 只有 ~55 行 bootrom 前缀 +
  cpu1 `$pc` 停在 `_Fault`（`0x080183ce`）。**这三个是同一原因**，不是三个故障。
- 正解（不改源码）：cpu2 烧**裸 `zephyr.bin` 到 `0x08100000`** 就地 XIP；cpu1 关
  `CONFIG_CPU2_IMAGE_HEADER`、设 `CPU2_BOOT_ADDR=0x8100000`。改后 cpu1 打
  `boot_cpu2: address: 0x8100000`、cpu2 正常出 token。
- **判据**：拿 cpu2 产物的 stub `exe_addr` 与本核 XIP 运行区间做**区间相交**检查 —— 相交即命中。
  反例：`lsqsh_evb@2os/lsqsh/cpu2`（入口 `0x10000000`）在窗口之外，同一引导流程正常。

**双 XIP 下 2–4 MHz 有未定位的挂死（G-B3-DOUBLEXIP-BIG256-HANG）**：CTRL 固定停在 34 行
（末行是 `big_256` 的 `IBI ok`，无 `PASS -` / `TESTSUITE … succeeded` / `SUMMARY:` /
`PROJECT EXECUTION`）；3M 3/3、4M 2/3、2M 2/3，同镜像 500k–100k 不挂。判读见
`qsh-test-compare` §2，细节 `KNOWN_ISSUES` **#164**。**少行不等于少失败**，别拿截断日志做频率对比。
