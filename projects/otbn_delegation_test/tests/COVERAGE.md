# otbn_delegation_test 测试覆盖矩阵

> 证据口径：不引用 `reports/`；结论内联，版本戳 `810_driver_test@<12 位 sha>`（见 `SPEC_REFERENCE` §6.4.7.1）。

**被测对象**：OTBN ECDSA **delegation**（代理）通路 —— cpu2（controller，
uart5）的 `mbedtls_ecdsa_{genkey,sign,verify}` 是**代理桩**，把每次运算经
`otbn_crypto` mbox 通道发给 cpu1（target，uart1）；cpu1 执行**真实** OTBN
ECDSA 并把结果回填。被测/依赖源码：

- `zephyr/soc/linkedsemi/lsqsh/otbn/mbedtls/mbedtls_otbn_crypto_mbox.c`
  （CLIENT 桩；SERVER 消费体；协议 `otbn_delegate_params`）
- `modules/crypto/mbedtls/library/ecdsa_alt.c`（SERVER 侧真实 OTBN ECDSA ALT）
- 曲线白名单 = `SECP256R1 / SECP384R1 / SM2`

**双核拓扑（片内，无外部接线）**：

| 核 | 角色 | 控制台 | mbedtls_ecdsa_* 后端 |
|----|------|--------|----------------------|
| cpu2 | controller = delegation **CLIENT** | uart5 | 代理桩（mbox round-trip 到 cpu1） |
| cpu1 | target = delegation **SERVER** | uart1 | 本地 OTBN ECDSA（同时响应 cpu2 请求） |

**用例模型**：两核编译**同一份**测试体（`tests/src/otbn_delegation_test.c`，
`case_slot` 为独立测试体 `tests/src/otbn_delegation_slot.c`），
差异只在 Kconfig（`case_explicit_api` 另经 `-DOTBN_DELEG_EXPLICIT_API` 在客户端
切换被测接口名为显式 `mbedtls_ls_otbn_ecdsa_*`，见 §1）。同名项双核 PASS 才判 PASS。
`case_slot` 的 `s*` 链接序与默认 `t*` 矩阵互不影响；CPU1 在 `test_main()` 先注册 slot 0..3（P256 两把 / P384 / SM2）。

## 1. case 清单

| case | 目的 | 期望 |
|------|------|------|
| `case_default` | 合并镜像（2026-12-18）：功能通路 + 接口用法变体 + 契约负例 + t16d 显式 API 等价（原 case_explicit_api）+ RSA 族 r01–r04/r90（原 case_rsa_delegation，r90 结束恢复通道）+ 私钥槽 s01–s18（原 case_slot）+ 错误域映射 t91，共 49 项 | **PASS**（复测 24/24，另新增 t91_err_domain 后共 25 项；负例均返回 `MBEDTLS_ERR_ECP_INVALID_KEY` 或 `VERIFY_FAILED`，见 §2 后「契约负例」注） |
| `case_dead_channel` | 客户端通道被 `mbox_set_enabled(false)` 禁用 ⇒ 代理调用无回应 | PASS（实测 2/2；t80 在 1s 超时内返回非零） |
| `case_no_server` | 对端 `..._DELEGATION_SERVER=n`（无 responder）⇒ 代理调用无回应 | PASS（实测 2/2；t80 在 1s 超时内返回非零） |
| `case_throughput` | 吞吐率基准：`-DOTBN_DELEG_BENCH=1` 换成 `tests/src/otbn_delegation_bench.c`（**只跑 b01 一项**） | PASS（测量项：数据在 INFO bench 行） |
| `case_throughput_iso_proxy` | **隔离**吞吐基准（**代理侧**）：同样换 bench 源码，但**只有 cpu2 跑基准（代理路径）**，cpu1 加 `-DOTBN_DELEG_BENCH_HOLD=1` **空转**（只由 boot 期的 delegation 线程应答 cpu2 的 mbox，自己不跑基准）⇒ 消除 `case_throughput` 的跨核争用。配合 `_iso_local` 求代理往返开销 | PASS（cpu2 出 9 组 `INFO bench:`；cpu1 出 `INFO b01_throughput: role=hold`） |
| `case_throughput_iso_local` | **隔离**吞吐基准（**本地侧 = 直接 ALT 基线**）：**只有 cpu1 跑基准**，其 `DELEG_*` = `mbedtls_ecdsa_*` = 本地 OTBN（`ecdsa_alt.c`）；cpu2 加 `-DOTBN_DELEG_BENCH_HOLD=1` **空转**（通道在、但**不发任何请求**）⇒ cpu1 的 OTBN 只被本地基准独占 | PASS（cpu1 出 9 组 `INFO bench:`；cpu2 出 `INFO b01_throughput: role=hold`） |
| `case_throughput_iso_local_hwrng` | 同 `_iso_local`，但基准的 `genkey/sign` 用**硬件熵源**（`-DOTBN_DELEG_BENCH_HWRNG=1`）而非内置 LCG —— 即**代理服务端 handler 实际所用的那个 RNG**（`ecdsa_alt.c` 每次 genkey/sign 取 `curve_size` 字节 `f_rng`，verify 不取）。**代理 − 本 case = 纯总线往返**；代理 − `_iso_local` 才暴露其中多少来自熵源 | PASS（cpu1 出 9 组 `INFO bench:`；cpu2 出 `role=hold`） |
| `case_entropy_iso` | **熵源取数计时**：cpu1 用 `-DOTBN_DELEG_BENCH=1 -DOTBN_DELEG_BENCH_ENTROPY=1` 计时 `DT_CHOSEN(zephyr_entropy)`（= `trng0`，即代理服务端 handler 实际取数用的那个设备）的**两条取数路径** —— 阻塞版 `entropy_get_entropy()`（mutex + pipe，睡等 ISR 喂 2 字节）与 busywait 版 `entropy_get_entropy_isr(..., ENTROPY_BUSYWAIT)`（关中断、寄存器轮询）；cpu2 加 `-DOTBN_DELEG_BENCH_HOLD=1` 空转。矩阵 `{entropy_block, entropy_busy} × {1,16,32,48} B`，每格 N=20、预热 3，**正反两遍**（pass1 block→busy、pass2 busy→block）以暴露顺序偏置。见下方法学注 | PASS（cpu1 出 16 组 `INFO bench:` 计时行；cpu2 出 `INFO b02_entropy: role=hold`） |
| `case_alt_via_proxy` | 普通入口：客户端（cpu2）配成「入口=走代理」（`CONFIG_MBEDTLS_ECDSA_LINKEDSEMI_OTBN_ALT_VIA_DELEGATION=y`，见 controller.conf），测试体按名调用 **普通 `mbedtls_ecdsa_*`** —— 该配置下它们就是 `mbox.c` 的转发桩（共享体 `-DOTBN_DELEG_VIA_PROXY=1`） | 与 `case_default` 同形（同一 mbox 桩，只是经普通名抵达）+ t90 客户端 PASS / 服务端 SKIP |
| `case_proxy_session_timeout` | **代理 session 获取超时 + soak**：cpu1 独立线程持本地 OTBN session（模拟本地长操作占用引擎），cpu2 代理 ECDSA sign 断言在 ≤3 s（预算 1 s）内失败并返回 `MBEDTLS_ERR_PLATFORM_HW_ACCEL_FAILED`；释放后同一请求恢复成功。p03 为 ≥20 轮 soak（每轮 hold 2 s→超时→释放→成功）。**独立源文件** `-DOTBN_DELEG_PROXY_TIMEOUT=1`（`tests/src/otbn_delegation_proxy_timeout.c`） | p01/p02 双核 PASS；cpu2 实测 busy_ms≈1000、恢复 ok_ms≈276；p03 20 轮双核 PASS（无状态残留）；服务端本地 `rc=0` |
| `case_slot_soft_fallback` | **OTBN thread lock + 回调接管/硬件路径**：cpu1 跑 `ls_otbn_thread_lock()` 语义（持锁期间本地多段 OTBN sign 的嵌套 session acquire/release 可执行；其它线程按超时等锁、解锁后拿到；多线程争用互斥）；p03/p05 期间 cpu1 本地持 session，cpu2 slot / ECDSA 请求由 `ls_otbn_deleg_server_ecdsa_*_cb_register(cb)` 注册的回调直接接管并断言 marker 结果（不拿 OTBN 锁）；p06 在 OTBN 空闲且回调已注册时直接 `otbn_deleg_server_dispatch()` 覆盖全部 7 个 ECDSA/slot op，断言全部走回调（marker、回调计数 7），随后全部 `_unregister()` 再覆盖同样 7 op 走硬件（回调计数 0），且注销后持 OTBN 返回默认超时。**独立源文件** `-DOTBN_DELEG_SLOT_SOFT=1`（`tests/src/otbn_delegation_slot_soft.c`） | 本轮（2026-12-29）双核上板 OVERALL PASS：p01/p02/p04/p06 服务端 PASS（客户端 SKIP）；p03/p05 双核 PASS（回调计数达标、bad_args=0；p03 client plain_ms=0/rng_ms=0） |

> **2026-12-18 合并**：`case_explicit_api` / `case_rsa_delegation` / `case_slot` 三个编译期变体已合并进 `case_default`（同一镜像同时编译 otbn_delegation_test.c + otbn_delegation_rsa.c + otbn_delegation_slot.c；配置同 itest 装配，r90 后恢复 mbox 通道）；case 目录已删除，判据/用例全部保留。controller.conf 保留历史 `CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS=10000`（与合并前 case_rsa_delegation 的 r90 10s 超时一致；Kconfig 默认已为 120s）。
>
> `case_dead_channel`/`case_no_server` 的**功能/负例项在客户端 SKIP**（门控
> `client_proxy_ready()`），只跑 t80；服务端不受影响（其项为本地运算）。
>
> **`case_alt_via_proxy` 的独立价值 = t90**：其余项与 `case_default` 到达的是**同一个**
> mbox 桩（默认 case 经显式名、本 case 经普通名），仅"到达路径"不同；正确的转发结果
> 本身**无法**区分"真走代理"与"客户端悄悄退回本地软件"（软件 ECDSA 也会给出合法密钥对）。
> t90 用**屏蔽通道后普通名 genkey 必须超时非零**这一软件不可能有的可观测行为来封口。

> **`case_throughput` 方法学边界**：两核**同时**跑基准且**共用同一 OTBN** ⇒ 各数值
> 含**互相争用**，`med` 主要反映排队的等待；**只有服务端的 `min_us` 接近"无争用本地
> 成本"**。要分离"代理往返开销"，需**一次只让一核跑**（另一核空转）——当前是
> `med` 之差 ≈ 往返量级（verify 便宜，p256 处 ≈ 4 ms），但**不足以做精细拆分**，
> 属**待改进的测量设计**。
>
> **→ 已按上条落地隔离 case**：`case_throughput_iso_proxy`
> （cpu2 跑代理、cpu1 空转）、`case_throughput_iso_local`（cpu1 跑本地、cpu2 空转）、
> `case_throughput_iso_local_hwrng`（同前者但用硬件熵源）。每个 case **只有一核**在碰
> OTBN，另一核通过 `-DOTBN_DELEG_BENCH_HOLD=1`（bench 源码里 `#if OTBN_DELEG_BENCH_HOLD`
> 的 hold 分支）只注册一个**同名** `b01_throughput` 占位项（输出 `role=hold`、平凡 PASS），
> 使双核矩阵同名项齐全。`case_throughput` 保留不动，供"含争用"口径对照。
>
> **★ 代理 vs 本地之差不是单一量（实测）**：`ecdsa_alt.c` 的 `genkey`/`sign`
> 每次从 `f_rng` 取 `curve_size` 字节，**`verify` 不取**（`ecdsa_alt.c` 无 f_rng 调用）。
> 代理路径的服务端 handler 传的是**硬件熵源** `ecdsa_server_get_random()`
> （→`entropy_get_entropy`），而 bench 的本地路径传的是**内置 LCG**（免费）。
> ⇒ 直接相减会把"熵源成本"当成"代理开销"：实测 `genkey`/`sign` 的差值随 `curve_size`
> 线性增长（P256/SM2 32B ≈ 61 ms、P384 48B ≈ 90 ms ≈ 1.9 ms/字节），
> **`verify`（无熵、无回传数据体）差值仅 ≈ 60~85 µs —— 那才是纯往返**。
> 故三列解读：`iso_proxy` = 代理端到端；`iso_local_hwrng` = 同熵源的直接 ALT；
> **两者之差 = 纯总线往返**；`iso_local`（LCG）= 纯 OTBN 计算（无熵、无往返）。
>
> **计时口径**：`k_cycle_get_32()` 差值（600 MHz 硬件周期计数）换算 µs；
> `BENCH_N=20` 实测点、`BENCH_WARMUP=3` 次预热（吸收 OTBN 固件装载/会话初始化）。
> **回绕**：`k_cycle_get_32()` 在 `2^32 / 600 MHz ≈ 7.158 s` 回绕；单次 ECDSA 运算
> 实测为 ms 量级（≪7.158 s），故单点差值不受回绕影响；数组元素为 `uint32` 周期差，
> 若单点逼近 7.158 s 会呈大数并被 max 暴露（本批未见）。
>
> **★ `case_entropy_iso` 计时口径**：只测 `trng0` 的**两条取数 API**，
> 不改任何驱动代码。`trng0`（`trng@400a2000`）的 compatible 是 `linkedsemi,ls-apb-trng`
> ⇒ 实际服务它的是 `zephyr/drivers/entropy/entropy_ls_apb_trng.c`（**不是**
> `entropy_ls_trng.c` —— 那个绑 `trng1: dwtrng` 且 `status="disabled"`）；两条路径
> 结构：阻塞 = mutex + `k_pipe_get` 睡等 ISR 喂 **2 字节/次**；busywait = `irq_lock`
> 关中断 + `trng_poll16` 逐样本轮询。矩阵 `{block, busy} × {1,16,32,48} B`、每格
> N=20、预热 3，**正反两遍**（pass1 block→busy、pass2 busy→block）以暴露顺序偏置
> （busywait 先排空 pipe，轮到第二跑的 API 可能白捡几个残留字节）。回绕同 §计时口径。

## 2. 覆盖矩阵

| 测试项 | 驱动路径 | 维度 | 预期数据 | 预期来源 | 状态 |
|--------|----------|------|----------|----------|------|
| t01_genkey_p256 | 代理桩→mbox op 0x11→server 消费体→本地 OTBN keygen | 功能通路 | rc=0；`0<d<n`；`check_privkey`=0；`check_pubkey`=0；`write_binary` 编码长 `1+2n` 且 `read_binary` 回读 X/Y/Z 一致 | 标准契约 | ✅ PASS 双核 |
| t02_genkey_p384 | 同上 | 功能通路(48B) | 同上 | 标准契约 | ✅ PASS |
| t03_genkey_sm2 | 同上 | 功能通路(SM2) | 同上 | 标准契约 | ✅ PASS |
| t04_sign_p256 | 代理桩 op 0x22 | 功能通路 | rc=0；r,s∈(0,n) | 标准契约 | ✅ PASS |
| t05_sign_p384 | 同上 | 功能通路 | 同上 | 标准契约 | ✅ PASS |
| t06_sign_sm2 | 同上 | 功能通路 | 同上 | 标准契约 | ✅ PASS |
| t07_verify_p256 | 代理桩 op 0x33 | 功能+异常 | 合法=0；篡改 r(`r+1 mod n`)≠0 | 标准契约 | ✅ PASS |
| t08_verify_p384 / t09_verify_sm2 | 同上 | 同上 | 同上 | 标准契约 | ✅ PASS |
| t10_reject_unsupported_curve | 桩白名单分支 / `ecp_group_load` default | 异常参数 | 白名单外曲线 rc≠0 | 标准契约 | ✅ PASS |
| t11_sign_blen_lt_n | `mbedtls_ecdsa_sign` blen=20(<n) | 边界长度 | rc=0；r,s∈(0,n) | 标准契约 | ✅ PASS |
| t12_sign_blen_gt_n | blen=58(>n=48, P384) | 边界长度 | 同上 | 标准契约 | ✅ PASS |
| t13_verify_r_out_of_range | verify 传 r=n | 异常参数 | rc≠0 | 标准契约 | ✅ PASS |
| t14_verify_s_zero | verify 传 s=0 | 异常参数 | rc≠0 | 标准契约 | ✅ PASS |
| t15_concurrent_genkey | 2 线程并发 genkey | 并发 | 两线程均在超时内完成且 rc=0（`client_sem` 串行） | API 契约 | ✅ PASS |
| t16a_sign_blen_zero | sign blen=0 | 边界长度 | rc=0；r,s∈(0,n) | 标准契约 | ✅ PASS |
| t16b_sign_blen_eq_n | sign blen=48(=n, P384) | 边界长度 | rc=0 | 标准契约 | ✅ PASS |
| t16c_repeat_channel_init | 重复 `*_chanels_init()` 后再 genkey | 状态机 | rc=0 | API 契约 | ✅ PASS |
| t16d_mbedtls_and_explicit_agree | 同镜像：`mbedtls_ecdsa_genkey`（转发桩）与 `mbedtls_ls_otbn_ecdsa_genkey`（显式）各跑一次 | 状态机 / 接口 | 两者 rc=0；各自 `check_pubkey`=0 | API 契约 | ⏳ 仅 case_explicit_api：客户端待上板（本轮仅编译）；服务端 SKIP |
| t17_sign_bad_d_zero | sign 传 `d=0` | 异常参数 | **rc≠0（应拒绝）** | 标准契约 | ✅ PASS 双核（复测：串口 INFO 行（`what=sign_d0, rc=-19584`） = `MBEDTLS_ERR_ECP_INVALID_KEY`） |
| t19_verify_bad_q_off_curve | verify 传 Q=`Q.X+1`（非曲线点） | 异常参数 | rc≠0 | 标准契约 | ✅ PASS 双核（复测：串口 INFO 行（`what=verify_q_off, rc=-19968`） = `MBEDTLS_ERR_ECP_VERIFY_FAILED`，无 panic） |
| t21_verify_wrong_keypair | 用另一密钥对的 Q 验签 | 语义通路 | rc≠0 | 标准契约 | ✅ PASS 双核（复测：串口 INFO 行（`what=verify_wrongkey, rc=-19968`），无 panic） |
| t80_proxy_responds_within_timeout | 独立线程发起代理调用 + 超时等待 | 无响应防护 | 3s 内返回（case_default）；否则 FAIL | 契约 | case_default ✅；dead/no_server ✅（超时内返回非零，不再阻塞） |
| t88_sign_bad_d_ge_n | sign 传 `d=n` | 异常参数 | rc≠0 | 标准契约 | ✅ PASS 双核（复测：串口 INFO 行（`what=sign_d_n, rc=-19584`） = `MBEDTLS_ERR_ECP_INVALID_KEY`） |
| t89_verify_bad_q_infinity | verify 传 Q=无穷远点（Z=0） | 异常参数 | rc≠0 | 标准契约 | ✅ PASS 双核（复测：串口 INFO 行（`what=verify_q_inf, rc=-19968`），无 panic） |
| t91_err_domain | 纯函数：`ls_otbn_err_to_mbedtls/from_mbedtls/from_errno/is_custom` 的完整映射 | 契约（错误域） | 驱动码逐个映射；mbedtls 码原样透传；errno→驱动码；BASE 边界 | 标准契约 | 双核 |
| t90_plain_api_mailbox_bound | 屏蔽客户端 otbn_crypto 通道后，调**普通** `mbedtls_ecdsa_genkey`（case_alt_via_proxy 下它=转发桩） | 无响应防护 / 绑定证明 | 3s 内返回且 rc≠0（转发桩在 `DELEGATE_REPLY_TIMEOUT_MS` 后超时；软件会 rc=0 立即返回） ⇒ 证明普通名确绑到 mbox | 契约 | 仅 `case_alt_via_proxy`：客户端 ✅ / 服务端 SKIP |
| r01_rsa_modexp_roundtrip_2048 | 代理桩 op 0x41/0x42 → server `mbedtls_ls_otbn_rsa_modexp`（本地 OTBN RSA） | 功能通路（数值往返） | `c=m^e mod n` rc=0；`m'=c^d mod n` rc=0；**`m'==m` 逐字节** | 标准契约（固定 2048 位向量） | 双核（client 代理 / server 本地） |
| r02_rsa_modexp_roundtrip_4096 | 同上（4096 位） | 功能通路（数值往返） | 同上 | 标准契约（固定 4096 位向量） | 双核 |
| r03_reject_unsupported_modulus | 桩白名单分支 / `mbedtls_ls_otbn_rsa_modexp` 尺寸门 | 异常参数 | 768/1792 位 rc≠0（客户端 `MBEDTLS_ERR_ECP_FEATURE_UNAVAILABLE`，即 `ls_otbn_err_to_mbedtls(LS_OTBN_ERR_NOSUPP)`）。两核共用同一白名单 2048/3072/4096；1024/1536 在**代理路径**同样被拒（`rsa_alt.c` 本地 API 额外接受 128/192 字节，但 delegation handler 不会放行） | 标准契约 | 双核 |
| r04_rsa_size_boundary | 客户端 `mbedtls_ls_otbn_rsa_modexp_encrypt()` 传 768/1024/1536/1792/2047/2049/3071/3073/4095/4097 位 | 边界 / 异常参数 | 全部 rc≠0（1024/1536 被 delegation 白名单拒绝；非整字节尺寸不得截断成合法值） | 标准契约 | 仅 `case_rsa_delegation`：客户端 ✅ / 服务端 SKIP |
| r90_rsa_mailbox_bound | 屏蔽客户端 otbn_crypto 通道后调**显式** `mbedtls_ls_otbn_rsa_modexp_encrypt` | 无响应防护 / 绑定证明 | 返回且 rc≠0，且耗时 ≈ 10s 总线超时（`OTBN_DELEG_TIMEOUT_RSA_MS`）⇒ 证明 RSA 调用确走 mbox（软件会 rc=0 立即返回） | 契约 | 仅 `case_rsa_delegation`：客户端 ✅ / 服务端 SKIP |
| s01_sign_verify | 客户端 `mbedtls_ls_otbn_ecdsa_sign_slot(slot 0)` → mbox op 0x23 → server 槽位查表 → 本地 OTBN sign；服务端直接调 handler | 功能通路 | rc=0；r/s 用已知公钥 verify=0 | 标准契约（固定 P256 向量） | 双核 |
| s02_unregistered | 用永久未注册的 slot 7 签名 | 异常参数 | rc=LS_OTBN_ERR_NOENT | 标准契约 | 双核 |
| s03_curve_mismatch | slot 0 登记为 P256，请求 P384（32B digest，隔离曲线维度） | 异常参数 | rc=LS_OTBN_ERR_CURVE | 标准契约 | 双核 |
| s04_register_validation | 服务端注册表：d=0 / d=n / d=n-1 / 非白名单曲线 / 越界 slot / NULL / 空槽注销 / 注册-签名-注销-再签名 | 异常参数 / 状态机 | d=0、d=n → LS_OTBN_ERR_MBEDTLS（`_ex` 的 `status` 附带 `MBEDTLS_ERR_ECP_INVALID_KEY`）；d=n-1 → rc=0；非白名单 → LS_OTBN_ERR_NOSUPP；越界 → LS_OTBN_ERR_RANGE；NULL → LS_OTBN_ERR_INVAL；空槽注销 → LS_OTBN_ERR_NOENT；注销后签名 → LS_OTBN_ERR_NOENT | 标准契约 | 仅 `case_slot`：服务端 ✅ / 客户端 SKIP |
| s05_curves | slot 1 (P384, SHA-384) / slot 2 (SM2, SHA-256) 签名并各自验签 | 功能通路（曲线维度） | 两个 rc=0；分别用 P384/SM2 公钥 verify=0 | 标准契约（固定向量） | 双核 |
| s06_multi_slot | slot 0 (key A) 与 slot 3 (key B) 同时存在，各自签名；A 的签名用 B 的公钥验签 | 功能通路（槽位索引）/ 语义 | 两个 rc=0；各自 verify=0；交叉 verify=`MBEDTLS_ERR_ECP_VERIFY_FAILED` | 标准契约（固定 P256 向量） | 双核 |
| s07_hash_lengths | 同一 slot 0：31B（<n）/ 64B（>n，截断）/ 0B | 边界长度 | 31B、64B verify=0（64B 按前 32B 验）；0B rc=0 且 r/s∈(0,n) | 标准契约 | 双核 |
| s08_client_args | 客户端 API：NULL grp/r/s/digest、P521 非白名单、越界 slot；`_ex` 的 NULL grp | 异常参数 | LS_OTBN_ERR_INVAL / LS_OTBN_ERR_NOSUPP / LS_OTBN_ERR_RANGE；`_ex` 返回同码且 status=0 | 标准契约 | 仅 `case_slot`：客户端 ✅ / 服务端 SKIP |
| s09_server_args | 服务端 handler：NULL data[0..3]、arg[1]>n、曲线不匹配/非白名单、合法对照 | 异常参数 | 4 项 NULL → LS_OTBN_ERR_PROTO；超长 digest → LS_OTBN_ERR_MSGSIZE；2 项曲线不匹配 → LS_OTBN_ERR_CURVE；合法请求 rc=0 | 标准契约 | 仅 `case_slot`：服务端 ✅ / 客户端 SKIP |
| s10_soak | 客户端连续 100 次 slot 0 签名 | 统计性质 / 稳定性 | 100 次 rc=0；末次 verify=0 | 标准契约 | 仅 `case_slot`：客户端 ✅ / 服务端 SKIP |
| s11_concurrent | 客户端 2 线程各 10 次 slot 0 签名（总线单请求锁） | 并发 | 两线程 rc 均=0，无死锁 | 标准契约 | 仅 `case_slot`：客户端 ✅ / 服务端 SKIP |
| s12_server_race | 服务端线程 50 轮注册/注销 slot 4，同时主线程 20 次 slot 0 签名 | 并发 / 状态机 | 注册/注销与签名 rc 均=0，无 oops | 标准契约 | 仅 `case_slot`：服务端 ✅ / 客户端 SKIP |
| s13_proxy_rng | 客户端用固定 RNG 调显式 `mbedtls_ls_otbn_ecdsa_genkey/sign`（genkey seed / sign nonce）；同一 nonce 签两次 | 随机数来源（client RNG） | genkey rc=0；两次 sign rc=0 且 r/s 完全相同；用生成的 Q verify=0 | 标准契约（固定 seed/nonce） | 仅 `case_slot`：客户端 ✅ / 服务端 SKIP |
| s14_slot_rng | 客户端用固定 RNG 调 `mbedtls_ls_otbn_ecdsa_sign_slot`（nonce 由 client 提供）；同一 nonce 签两次 | 随机数来源（slot client RNG） | 两次 rc=0 且 r/s 完全相同；用已知 Q verify=0 | 标准契约（固定 nonce） | 仅 `case_slot`：客户端 ✅ / 服务端 SKIP |
| s15_p384_fixed_rng | P384 48B + 固定 client nonce；OTBN slot 签名 vs 客户端软件 ECDSA 同 key/hash/nonce | 签名正确性（独立参考） | OTBN r/s 与软件 r/s 逐 MPI 相等；Q verify=0 | 标准契约（固定向量） | 仅 `case_slot`：客户端 ✅ / 服务端 SKIP |
| s16_p384_server_rng | P384 48B + server RNG，客户端单独签 20 次、逐次软件 verify（server 端无本地签名并发） | 随机数来源 / 并发隔离 | 20/20 rc=0 且 verify=0 | 标准契约 | 仅 `case_slot`：客户端 ✅ / 服务端 SKIP |
| s17_p384_32b_server_rng | 同 s16，但 digest 改为 32B（e=256 bit）；唯一变量是 e 位长 | e 位长隔离 | 20/20 rc=0 且 verify=0 | 标准契约 | 仅 `case_slot`：客户端 ✅ / 服务端 SKIP |
| s18_sign_slot_ex_status | 客户端 `_ex`：NULL grp / 空槽 / 曲线不符 / 成功（含 NULL status 指针） | 契约（错误域） | 返回码与 plain 一致；司机原因 `*status=0`；成功 0/0；NULL status 不崩 | 标准契约 | 仅 `case_slot`：客户端 ✅ / 服务端 SKIP |
| p01_session_busy_timeout | 代理桩→`server_handle()` 预算→`ls_otbn_session_acquire()` 用剩余预算等待被本地线程持有的 `otbn_lock` | 超时隔离（服务端本地占用 vs 代理请求） | 客户端：busy 请求 ≤3000 ms 返回 `MBEDTLS_ERR_PLATFORM_HW_ACCEL_FAILED`(=-0x70)；服务端：独立线程持 session 10 s 后 release，rc=0 | 标准契约 + `CONFIG_LS_OTBN_DELEG_SESSION_TIMEOUT_MS=1000` | 双核 ✅（实测客户端 busy_ms=1000） |
| p02_recover_after_release | 同一代理入口，在服务端释放后重试 | 状态可恢复 | 客户端：rc=0 且 ok_ms ≤3000；服务端：本地 sign rc=0 | 标准契约 | 双核 ✅（实测客户端 ok_ms=276） |
| p03_soak | 同日重复 busy→timeout→release→success（客户端 ≥20 轮；服务端 36 个 hold/release 周期，hold 2 s） | 稳定性 / 无状态残留 | 每轮：客户端 busy 返回 rc=-112 且 ≤3000ms、随后 rc=0；服务端每周期 acquire/release 均 rc=0；收尾各一次正常 sign rc=0 | 标准契约 + `CONFIG_LS_OTBN_DELEG_SESSION_TIMEOUT_MS=1000` | 双核 ✅（round-3） |
| p01_thread_lock_nesting | 服务端 `ls_otbn_thread_lock()` 持锁期间跑本地多段 OTBN sign + 显式内层 session acquire/release；解锁后验证普通重入仍拒绝；持 session 时不能再拿 thread lock | 递归锁嵌套 / 契约保持 | 无锁 unlock → -EBUSY；持锁本地 sign rc=0、内层 acquire/release rc=0、再 sign rc=0、unlock rc=0；持 session 时 thread_lock → -EBUSY；解锁后同线程重入 acquire → -EBUSY | `CONFIG_ZTEST_THREAD_PRIORITY=5` | 仅服务端 ✅ / 客户端 SKIP |
| p02_thread_lock_waits | 服务端持 thread lock 时：短超时/非阻塞/线程锁等待/长超时多线程等待与解锁后成功 | 其它线程按超时等待（非立即拒绝）、多等待者 | w0 300 ms 超时 rc=-EBUSY 且 elapsed∈[200,1500] ms；w1 非阻塞 rc=-EBUSY 且 ≤200 ms；w2 解锁后 acquire rc=0 且 ≥250 ms；w3 thread_lock 300 ms 超时 rc=-EBUSY 且 ∈[200,1500] ms；w4 解锁后 thread_lock rc=0 且 ≥250 ms；收尾本地 sign rc=0 | `CONFIG_LS_OTBN_DELEG_SESSION_TIMEOUT_MS=1000` | 仅服务端 ✅ / 客户端 SKIP |
| p03_slot_soft_fallback | 服务端持 session 8 s，客户端 slot sign 双 op 轮询；应用注册通用 sign 回调返回 marker r/s | 注册回调接管（不拿锁） | 客户端 plain 与 RNG 两相均观察到 marker（≤12 s）且单次耗时 < 500 ms；服务端 holder_rc=0、hook_calls≥2、slot=0 | `CONFIG_MBEDTLS_LINKEDSEMI_OTBN_ECDSA_SLOT_MBOX=y` + 默认超时 1000 ms | 双核 ✅（本轮上板：client attempts=3,plain_ms=0,rng_ms=0；server hook_calls=2,slot=0） |
| p04_thread_lock_serializes | 服务端两线程争用 `ls_otbn_thread_lock()`：A 持锁后经 sem 通知主线程再启动 B，B 必须阻塞等待 | 多线程互斥 / 串行化 | 两线程 rc 均=0；B 的等锁耗时 ≥40 ms（确有争用）；B 的持锁区间起点 ≥ A 的终点（区间不重叠） | `CONFIG_ZTEST_THREAD_PRIORITY=5` | 仅服务端 ✅ / 客户端 SKIP |
| p05_ecdsa_soft_callbacks | 服务端注册 genkey/sign/verify 回调（`ls_otbn_deleg_server_ecdsa_{genkey,sign,verify}_cb_register(cb)`）并本地持有 OTBN session；客户端调用 genkey/sign 普通与 RNG 变体、verify 有效/无效及自定义/后端错误 | ECDSA handler 回调接管 / 错误映射 | 客户端 8 项均得到约定结果；服务端各回调计数 ≥1、bad_args=0、hold_rc=0 | `CONFIG_MBEDTLS_LINKEDSEMI_OTBN_ECDSA_MBOX=y` | 双核 ✅（本轮上板：gen_plain=1,gen_rng=1,sign_plain=1,sign_rng=1,verify_ok=1,verify_bad=1,vcustom=1,vbackend=1,bad_args=0） |
| p06_callback_takeover_and_hw_path | OTBN 空闲、回调全部已注册时服务端直接 `otbn_deleg_server_dispatch()` 全部 7 个 ECDSA/slot op：genkey/genkey_rng/sign/sign_rng/verify/sign_slot/sign_slot_rng（断言回调接管+marker+计数）；随后全部 `_unregister()` 再次覆盖同样 7 op（硬件路径）并本地持 OTBN 派发 genkey | 注册即接管底层不跑 OTBN；注销后恢复硬件与默认超时 | 回调阶段 7 op 均 rc=0、marker 正确、回调计数各 1（slot 2）、bad_args=0；硬件阶段 7 op 均 rc=0、无 marker、回调计数 0；注销后持 OTBN genkey 返回 `LS_OTBN_ERR_TIMEOUT` 且耗时 ≥ 默认超时−150 ms | `CONFIG_MBEDTLS_LINKEDSEMI_OTBN_ECDSA_MBOX=y` + slot mbox | 仅服务端 ✅ / 客户端 SKIP（本轮上板：cb_calls=7,hw_cb_calls=0,unreg_rc=-65547,unreg_ms=1000） |

> **契约负例（复测：双核均按契约拒绝，只报不改）**：无效私钥 `d`（=0 / ≥n）
> 返回 `rc=-19584`（`MBEDTLS_ERR_ECP_INVALID_KEY`）；无效公钥（非曲线点 / 无穷远点）、
> 跨密钥对验签返回 `rc=-19968`（`MBEDTLS_ERR_ECP_VERIFY_FAILED`）。双核均 PASS，
> 无 `FATAL` / panic / 断言失败。证据：`otbn_delegation_test_case_default/`（原归档未入库）
> 的 `serial_CTRL.log` / `serial_TGT.log`（5 条 `INFO <item>:` 行 + t17/t19/t21/t88/t89 均 `PASS -`；键名当前带套件前缀，见 INBOX G-ZTINFO-KEY-MISMATCH）。
> **历史背景（之前，已被本轮回测推翻，仅存档）**：早期 vendor OTBN ECDSA ALT
> **不做输入校验** —— 无效私钥 `d`（=0 / ≥n）**被接受并返回成功**；无效公钥（非曲线点 /
> 无穷远点）、跨密钥对验签会**触发内核 panic**（`ZEPHYR FATAL ERROR 4` / `mcause 11 ECALL`）。
> panic 会**中断该核的 ztest 套件**，故其上其后的项（t21/t80/t88/t89）在多数轮次
> **未执行**——这是当时产品缺陷的次生后果，非用例缺陷。
>
> 维度对照 §6.5.1：功能通路（3 接口 × 3 曲线）、边界长度（blen ⟨n / ⟩n / =0 / =n）、
> 异常参数（越界 r/s、无效 d、无效 Q、白名单外曲线）、并发、状态机（重复 init）、
> 无响应防护（t80）。外部路径：**无**（片内 mbox）。

---

## 独立预期（机器可读）

> 格式 / 判定口径见 `common/expect_check.py` 文件头；文法真源 `SPEC_REFERENCE.md` §6.5.6。

```expect
# 测试项 | 断言 | 来源标签:说明
t01_genkey_p256 | !none | contract:合取（d 区间 + check_privkey + check_pubkey + 编解码往返），无单标量
t02_genkey_p384 | !none | contract:同 t01
t03_genkey_sm2 | !none | contract:同 t01
t04_sign_p256 | !none | contract:r,s∈(0,n) 合取
t05_sign_p384 | !none | contract:同 t04
t06_sign_sm2 | !none | contract:同 t04
t07_verify_p256 | !none | contract:合取（合法=0 且 篡改≠0）
t08_verify_p384 | !none | contract:同 t07
t09_verify_sm2 | !none | contract:同 t07
t10_reject_unsupported_curve | !none | contract:断言 rc≠0，无固定标量
t11_sign_blen_lt_n | !none | contract:合取（rc=0 且 r,s∈(0,n)）
t12_sign_blen_gt_n | !none | contract:同 t11
t13_verify_r_out_of_range | !none | contract:断言 rc≠0
t14_verify_s_zero | !none | contract:断言 rc≠0
t15_concurrent_genkey | !none | contract:合取（两线程完成 + rc=0）
t16a_sign_blen_zero | !none | contract:合取（rc=0 且 r,s∈(0,n)）
t16b_sign_blen_eq_n | !none | contract:断言 rc=0
t16c_repeat_channel_init | !none | contract:断言 rc=0
t16d_mbedtls_and_explicit_agree | !none | contract:合取（转发桩 rc=0 + 显式 rc=0 + 各自 check_pubkey=0）
t17_sign_bad_d_zero | rc != 0 | contract:断言 rc≠0（2026-11-02 复测 rc=-19584 = MBEDTLS_ERR_ECP_INVALID_KEY）
t19_verify_bad_q_off_curve | rc != 0 | contract:断言 rc≠0
t21_verify_wrong_keypair | rc != 0 | contract:断言 rc≠0
t80_proxy_responds_within_timeout | !none | contract:断言"超时内返回"
t88_sign_bad_d_ge_n | rc != 0 | contract:断言 rc≠0（2026-11-02 复测 rc=-19584 = MBEDTLS_ERR_ECP_INVALID_KEY）
t89_verify_bad_q_infinity | rc != 0 | contract:断言 rc≠0
t91_err_domain | ok == 1 | contract:错误域映射表逐项断言
t90_plain_api_mailbox_bound | !none | contract:合取（3s 内返回 + rc≠0；软件会 rc=0 立即返回）
r01_rsa_modexp_roundtrip_2048 | !none | contract:合取（enc rc=0 + dec rc=0 + m'==m 逐字节）
r02_rsa_modexp_roundtrip_4096 | !none | contract:同 r01
r03_reject_unsupported_modulus | !none | contract:断言 rc≠0（768 与 1792 位各一；两核白名单交集之外的尺寸）
r04_rsa_size_boundary | rejected == 10 | contract:10 个非法尺寸全部被拒
r90_rsa_mailbox_bound | !none | contract:合取（超时内返回 + rc≠0 + 耗时 ≥ 8s；软件会 rc=0 立即返回）
s01_sign_verify | !none | contract:合取（rc=0 + 已知公钥 verify=0）
s02_unregistered | !none | contract:断言 rc=LS_OTBN_ERR_NOENT
s03_curve_mismatch | !none | contract:断言 rc=LS_OTBN_ERR_CURVE
s04_register_validation | !none | contract:合取（d=0/n → LS_OTBN_ERR_MBEDTLS 且 _ex.status=MBEDTLS_ERR_ECP_INVALID_KEY、n-1 接受、越界 LS_OTBN_ERR_RANGE / NULL LS_OTBN_ERR_INVAL、注销后 LS_OTBN_ERR_NOENT）
s05_curves | !none | contract:合取（P384/SM2 rc=0 + 各自公钥 verify=0）
s06_multi_slot | !none | contract:合取（两槽各自 verify=0 + 交叉 verify 失败）
s07_hash_lengths | !none | contract:合取（<n / >n verify=0 + 0 长度 r/s 范围）
s08_client_args | !none | contract:断言 LS_OTBN_ERR_INVAL / LS_OTBN_ERR_NOSUPP / LS_OTBN_ERR_RANGE；_ex 同码且 status=0
s09_server_args | !none | contract:合取（NULL 4 条 LS_OTBN_ERR_PROTO、超长 LS_OTBN_ERR_MSGSIZE、曲线 2 条 LS_OTBN_ERR_CURVE、合法请求 rc=0）
s10_soak | !none | contract:合取（100 次 rc=0 + 末次 verify=0）
s11_concurrent | !none | contract:断言两线程各 10 次 rc=0
s12_server_race | !none | contract:断言注册/注销 50 轮 + 20 次签名为 0/0
s13_proxy_rng | !none | contract:合取（genkey rc=0 + 两次 sign r/s 相等 + verify=0）
s14_slot_rng | !none | contract:合取（两次 sign r/s 相等 + verify=0）
s15_p384_fixed_rng | !none | contract:合取（OTBN r/s == 软件 r/s + verify=0）
s16_p384_server_rng | !none | contract:断言 20 次 server-RNG 签名均 verify=0
s17_p384_32b_server_rng | !none | contract:断言 20 次 32B-digest server-RNG 签名均 verify=0
s18_sign_slot_ex_status | ok == 1 | contract:slot _ex 返回码与 status 语义
p01_session_busy_timeout | !none | contract:合取（客户端 busy 请求返回 MBEDTLS_ERR_PLATFORM_HW_ACCEL_FAILED 且耗时 ≤3000ms；服务端持 session 后释放 rc=0）
p02_recover_after_release | !none | contract:合取（客户端释放后 rc=0 且耗时 ≤3000ms；服务端本地 sign rc=0）
p03_soak | !none | contract:合取（≥20 轮每轮 busy rc=-112 且 ≤3000ms + 恢复 rc=0；服务端每周期 acquire/release rc=0；收尾正常 sign rc=0）
p01_thread_lock_nesting | !none | contract:合取（无锁 unlock=-EBUSY；持锁 reentrant thread_lock=-EBUSY 且本地 sign/内层 acquire-release/sign 均 rc=0；unlock=0；持 session 时 thread_lock=-EBUSY；解锁后重入 acquire=-EBUSY）
p02_thread_lock_waits | !none | contract:合取（w0/w3 超时等待后 rc=-EBUSY 且等待≥200ms；w1 非阻塞立即 rc=-EBUSY；w2/w4 解锁后 rc=0 且等待≥250ms；收尾 sign rc=0）
p03_slot_soft_fallback | !none | contract:合取（客户端 SIGN_SLOT 与 SIGN_SLOT_RNG 均收到 marker r/s 且单次耗时 < 默认锁超时−200ms；服务端 hook_calls≥2、slot=0）
p04_thread_lock_serializes | !none | contract:合取（两线程 rc=0；B 等锁≥40ms；B 持锁起点 ≥ A 持锁终点）
p05_ecdsa_soft_callbacks | !none | contract:合取（genkey/sign 普通与 RNG、verify 有效/无效/自定义/后端错误均命中服务端回调约定）
p06_callback_takeover_and_hw_path | !none | contract:合取（OTBN 空闲且回调已注册时 7 个 ECDSA/slot op 均 rc=0、marker 正确、回调计数为 7；注销后 7 个 op 走硬件 rc=0、无 marker、回调计数 0；再注销后持 OTBN 派发 genkey 返回 LS_OTBN_ERR_TIMEOUT 且耗时≈默认超时）
```
