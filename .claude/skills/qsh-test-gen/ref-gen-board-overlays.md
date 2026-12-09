<!-- ref: 参考文件，非 skill 本体；由同目录 SKILL.md 按需引用。
     拆分自原 SKILL.md §1.7（以太网 prj.conf）与 §1.8（外设使能类 overlay），内容逐字保留。-->

# qsh-test-gen §1.7 / §1.8 板级与 overlay（完整正文）

> **定位**：承接 SKILL.md §1.7（以太网 prj.conf）与 §1.8（外设使能类 overlay）。

## §1.7 以太网类工程 prj.conf 补充（eth_dwmac 配置耦合，★ 生成时必带）

被测驱动涉及 `eth_dwmac*.c` / `mdio_dwmac.c` / 板载 PHY 的工程，prj.conf 除 §1.3/§1.4
通用配置外**必须**额外带下列项，否则**必然**编译或链接失败：

```kconfig
# ① eth_dwmac.c:73-75 的 RX refill 线程优先级取 CONFIG_NET_TCP_WORKER_PRIO-1，
#    NET_TCP=n 时该符号未定义 → 编译报 'CONFIG_NET_TCP_WORKER_PRIO' undeclared
CONFIG_NET_TCP=y

# ② eth_dwmac.c:832 在文件末尾**无条件** SHELL_CMD_ARG_REGISTER（无 #if 守卫）。
#    该宏在 CONFIG_SHELL=n 下不是空宏（把 entry 塞进 shell_root_cmds 段、handler 被强引用），
#    handler 调 shell_error()→shell_fprintf_error()，该符号只在 SHELL=y 时编入
#    ⇒ SHELL=n 必然 `undefined reference to 'shell_fprintf_error'`。
#    折中：开 SHELL 拿符号，但关串口 backend、只留 dummy —— shell 线程无传输通道，
#    不产生提示符、不占 uart1 RX，ztest 串口流不受污染。
CONFIG_SHELL=y
CONFIG_SHELL_BACKEND_SERIAL=n
CONFIG_SHELL_BACKEND_DUMMY=y
```

两个都是**驱动侧配置耦合缺陷**，与具体工程无关（任何带 eth1 的工程都会踩），
故不能靠"只改本工程"绕过。另：`mdio1` 的 init 挂在 `CONFIG_NETWORKING_AUTO_INIT` 下，
**网络栈必须打开**，否则 MDIO 事务必然超时。参考实现 = `projects/eth_test/cpu1_eth_test/prj.conf`
（含逐条注释）。已登记 KNOWN_ISSUES #72。

**网络配置类**：ztest 用 `CONFIG_NET_CONFIG_SETTINGS=y` 配静态 IPv4 时**必须同时设
`CONFIG_NET_CONFIG_INIT_TIMEOUT=0`** —— `net_config_init_by_iface()` 在网口未 up 时
`while (count-- > 0) k_sem_take(...)` 等链路（`loop = timeout/10`），**默认 30 ⇒ 最坏阻塞 30 s**，
把 case 超时窗口吃掉（表现为"load 后很久才有输出"或直接判 no_log）；设 0 则等待循环整体跳过、
静态地址仍立即写入。见 KNOWN_ISSUES #89。

**ARP 判据**：Zephyr ≥4.0 **无公开 ARP 表查询 API**（本树无 `net/arp.h`、无 `net_arp_lookup`）
⇒ ARP 用例只能以**回包源 IPv4 == 对端地址**做等价覆盖（ARP 未解析成功则收不到该对端回包）。
见 KNOWN_ISSUES #90。

> 这是 §1.4 第 6 条"810 惯例 `CONFIG_SHELL=n`"的**唯一例外**：只有以太网类工程开 SHELL。

## §1.8 外设使能类 overlay 模板要点（DTS/驱动耦合的硬约束）

写 overlay 使能某个外设实例前，先确认三件事（全部来自实测踩坑，见 KNOWN_ISSUES #81-#83）：

1. **实例归属看 `compatible`，不看实例号连续性**：`spi1/spi2` 是 `linkedsemi,ls-spi`
   （`spi_ls.c`），`spi3/spi4` 是 `snps,designware-spi`（`spi_dw.c`）——同前缀不同驱动。
   SPI↔SPIF 配对：`spif1/2 → spi3`、`spif3 → spi4`（pfr 的 `spi_master_communication`
   走 DW SPI，与 `spi_ls.c` 无关）。
2. **DW SPI（`spi3`/`spi4`）使能必须同时带两行**（缺一即 `west build` rc=1）：
   ```dts
   &dmac2 { status = "okay"; };          /* spi_dw.c:2221 要求 dmas 控制器已使能，
                                            且 CONFIG_DMA_DW_LLI_POOL_SIZE 只在 DW DMA 编入时有定义 */
   &spi3  { status = "okay"; timing-calibration-disabled; };
                                         /* spi_dw.c:467-469 幅度校准数组由 DT 子节点生成，
                                            无子节点 ⇒ 空数组 ⇒ 越界读 */
   ```
   回环本身走 `spi_dw.c:692-817` 通用 IRQ 通路，不需要 DMA。

   **⚠️ 2os 限定（★ G-DMAC2-ISR-SWALLOWS-PEER-TFR）**：同一块 DMAC **只允许一个核使能**。
   对侧核仅仅因为节点 `okay` 就会在驱动 init 里挂上控制器中断，而 DW DMA 的 ISR 一次读清
   **控制器全局**的 `DW_STATUS_TFR`（read-to-clear）⇒ 抢走 owner 核在途通道的完成位，形貌是
   owner 核的 DMA 传输**恒** `-116` / `DMA RX timeout`（与通道号无关）。生成 2os case 时：不用 dmac2
   的那一核写 `&dmac2 { status = "disabled"; };`；若对侧核确实要编 DW SPI（第 2 条的编译依赖），
   把该用例改放到 owner 核，别在 2os 里两核都开。机制/判据 `KNOWN_ISSUES` #205。

   **⚠️ 2.20A 的通道号即握手接口（★ G-DMA-DW-2.20A-CHANNEL-IS-HANDSHAKE）**：本树
   `CONFIG_DMA_DW_2_20A=y` 时 `dma_dw_common.c` 用**通道号**配握手接口
   （`DW_CFGH_SRC/DST(channel)`），`dmas` 第三格（如 `DMA_SPI4_RX`）被忽略 ⇒ 换到不对应的通道会
   出现"写/擦过、读恒 `-116`"。按参考工程选通道（本板 spi4 → ch6），改前逐源核 `dmas` **第二格**
   （平台 dtsi 0/1、pfr dtsi 6/7、参考工程 6 并不一致）。机制 `KNOWN_ISSUES` #209。
3. **"配对控制器"必须让渡引脚**（不解除**不报错、只静默无波形**）：
   - pfr_tpm 模块给 `i2c1..i2c4` 标了 `pinctrl-noinit`（配对控制器，引脚默认归滤波器）；
     把某个 `i2cN` 挪作上游 master 时，本工程 overlay 须
     `&i2cN { status = "okay"; /delete-property/ pinctrl-noinit; };`（改完删 build 全量重建）。
   - SPIF master 模式用 SPIF 自己的 `pinctrl-2`（master 态引脚），**配对 DW SPI 控制器**
     仍持板级 pinctrl 就是"两个 owner 抢一组 net" ⇒ overlay 对配对控制器显式
     `&spi4 { pinctrl-0 = <>; pinctrl-names = "default"; };`（参考资产 `samples/spi_master_communication`）。
   - 判据分级：**"配对控制器"由 DT 可证**（`i2cfN.i2c = <&i2cN>`，引脚重叠）；
     **"上游 master"只有接线能定**（DT 无任何属性描述）⇒ 上游 master 做成 **DT alias**
     （用例一律 `DEVICE_DT_GET(DT_ALIAS(...))`），接线变更只改 overlay 一行。
     两个角色的引脚关系不同，**不可互相推断**，更不可用后者的假设否定前者。
4. **多工程 overlay 合并：某 dtsi 会"重定义节点"并置 `status="disabled"`，后 include 覆盖前值
   （★ G-ITEST-PFR-DTS-STATUS-RESET）**：`modules/lib/pfr_tpm/include/
   lsqsh_pinctrl_pfr_tpm.dtsi` 完整定义 `i2cf1..4 / spif1..4 / tpm_spis1..2` 且
   `status="disabled"`；spid/spif/i2cf 的 overlay 各自 include 它 ⇒ **最后 include 的把先前
   okay 全部冲掉**，形貌是 `DT_HAS_*_ENABLED` 不成立、驱动不开、驱动头找不到。
   **处置**：追加一个只做 status 重述的 overlay（`&label { status = "okay"; };`），放在
   `EXTRA_DTC_OVERLAY_FILE` **最后一项**；overlay 的列出顺序就是裁定顺序。
   招式 `debug-knowledge` zephyr 域 `dtsi-node-status-redefinition-order.md`。
   **⚠️ “最后一项”是相对整条 `EXTRA_DTC_OVERLAY_FILE`**：`apps/itest` 平铺包由
   `itest_app_configure` 追加包 overlay 后，平台 `cpuN/CMakeLists.txt` 还会再 append
   `app.overlay`（其 include 的 dtsi 又是完整节点定义）⇒ 包的 status 被冲回 `disabled`，
   而 dtsi 未定义的属性保留，形成“只改了半个”的假象
   （G-ITEST-PACK-OVERLAY-CLOBBERED-BY-APP-OVERLAY，`qsh-test-gen` §1.9 第 13 条 / `KNOWN_ISSUES` #199）。
5. **自加 `vnd,mbox-consumer` 的 `mboxes` 首格 = 本节点在 `&mbox` 下的枚举序号（★ G-MBOX-CHANNEL-INDEX-SHIFT）**：
   驱动按 `DT_INST_FOREACH_CHILD_STATUS_OKAY` 的**遍历序**建 `fifo[]`，首格被直接当数组下标
   ⇒ 序号取决于**板级已有的 consumer 个数**，不是固定值。板级新增 consumer（如 `mbox_consumer_pcc1`）
   会让所有工程的自加通道整体后移，而 overlay 里的数字不会自动跟着变，形貌是日志/RLOG 帧报
   `msg size error … mtu: 2`、从核 token 全丢（易误判为被测驱动回归）。**生成时**：先数
   `zephyr.dts` 里 `&mbox` 的子节点数定序号（别按注释或"板级已占 0..3"推断）；**维护时**：板级
   `&mbox` 子节点一变，全库 grep `mboxes` 首格复核。诊断/处置见 `qsh-test-run` §4.1 · 条目 `KNOWN_ISSUES` #132。
   **实例（G-ITEST-DUAL-RLOG-MBOX-INDEX）**：工程 overlay 追加的 `rlog_channel` 实际序号是
   **5**（板级 5 个 consumer 已占 0..4），overlay 却写 `4` ⇒ 日志帧落进 `pcc1` 的 **2 B FIFO**，95 s 内
   9003 条 `msg size error … mtu: 2`、每行重试 200×2 ms ⇒ target 的 ztest 行完全不出、dispatcher 被拖住，
   controller 侧全部 `START` 停在 ready-IBI 超时，**没有任何 `read actual N != M` 数据面断言** ⇒ 极易误判成
   I3C 驱动/时序回归。修法 `&rlog_channel { mboxes = <&mbox 5 128 8 128 8>; };`（宽仍 128）。
   ⚠️ 与控制通道共用同一 index 时驱动每通道只存一个回调，要走控制面须另拆通道。
   机制/判据 `debug-knowledge` zephyr 域 `mbox-channel-index-vs-dt-enumeration.md`；证据 `integrated/build/run10b/RESULTS.md` §5。
6. **板级 dts 的 flash 容量与实测器件不符时，工程 overlay 显式覆盖并核 `reg`（★ G-CPU1-XIP-FLASH1-32MB-4B-ADDR）**：
   板级可能把 `flash1` 声明成 32 MB 而板上 NOR 只有 4 MB；>16 MB 会使驱动走 4 字节地址（`addr4b`），
   `boot_cpu2()` 读 cpu2 镜像头会拿到错数据（2os cpu1 XIP 下 cpu2 串口 0 B / `test_word fail`）。
   工程 overlay 末尾追加 `&flash1 { reg = <0x08000000 DT_SIZE_M(4)>; };`，生成时核 `zephyr.dts` 的 `reg`
   与板上 JEDEC 容量。1os flash 用例只断言 `flash_read()==0` ⇒ 误读可静默 PASS，读用例必须比对内容。
   机制 `KNOWN_ISSUES` #207。
