<!-- ref: 参考文件，非 skill 本体；由同目录 SKILL.md 按需引用。
     拆分自原 SKILL.md §1.4，内容逐字保留。-->

# qsh-test-gen §1.4 固件骨架要点（完整正文）

> **定位**：承接 SKILL.md §1.4。生成/修改固件骨架时按编号查阅；SKILL 保留第 1–11 条一行规则。

1. **test_main() 必须 `k_thread_join(&dispatcher_thread, K_FOREVER)`**，
   不得建线程即返回（否则 LOG_PANIC → 8ms 死窗）
2. ISR 回调内**禁止打日志**，只记账；dispatcher 线程在测试结束时汇总打印
3. target 侧 IBI/HJ 触发命令必须经事件队列交给 dispatcher 线程（ISR 内禁止
   调会拿锁的驱动 API）
4. **ztest 原生化（★ 迁移后模板，样板见 trng/otbn 已迁移工程）**：
   - `test_main()` 三行模板：`zt_init("TGT")`（`common/ztest_glue.c`，
     test_main 第一行，printk `ZT_BOOT <core>` + tr_init）→ 事件循环线程
     （被动驱动型，`k_thread_join(K_FOREVER)`）→ 末尾 `zt_run_all()`
     （ztest_run_all + 套件结束后按 stats 自动记账）
     - **⚠ 命令通道型固件（注册 0 个 `ZTEST`）不要调 `zt_run_all()`**：ztest 的
       `end_report()`（`ztest.c:76-82`）在 `test_status` 恒 0 时**无条件**打 `PROJECT EXECUTION
       SUCCESSFUL` ⇒ 与自裁决行冲突、给全 PASS 的核制造无谓的 `CONFLICTING_MARKERS` 噪声
       （真 FAIL 时靠 R6 fail-closed 兜住）。这类工程要么不调 `ztest_run_all`，要么让自裁决行
       用**异形文案**使 `_EXEC_RE` 不命中（KNOWN_ISSUES #98 前半 / G-HW5-3）。
   - 测试函数回归**纯 ztest**：`ZTEST(suite, name)` 注册 + `zassert_*`
     带值对比断言（`zassert_equal`/`zassert_within`/`zassert_mem_equal` 等），
     **零 token 宏、零 tr_record、零 EXPECT/finish 样板**（记账由 glue 自动做）
   - 数值实测上报用 `ZT_INFO(name, "k=v[,k=v]", ...)` 宏（`SPEC_REFERENCE.md` §6.5.4）——**用 `ZT_INFO` 前该 `.c`
     必须 `#include "ztest_glue.h"`**（glue 按需 include，`common_sources.cmake` 只保证编译进去、
     不保证每个文件 include；漏了报 `implicit declaration of ZT_INFO`，KNOWN_ISSUES #69）。
     **第一参是字符串字面量，不是标识符**：宏体是
     `printk("INFO %s: " fmt "\n", name, ##__VA_ARGS__)` —— `name` 落在 `%s` 的位置参数上，
     属**表达式**而非名字拼接 ⇒ 写 `ZT_INFO(chans_tested, "n=%u", n)` 会被 C 当变量引用，
     报 `'chans_tested' undeclared; did you mean '<suite>_chans_tested'?`。**一律写
     `ZT_INFO("chans_tested", "n=%u", n)`**（实测 12 处同错一次暴露）。同类的 `zassert_*`
     名字参不受影响。
     **第一参必须与报告测试项名逐字相同（G-ZTINFO-KEY-MISMATCH）**：
     `INFO <name>:` 的 `<name>` 按**测试项名**关联到报告「实测(INFO)」列与
     `common/expect_check.py` 的独立校验。**禁止传 `__func__`** —— 在 `ZTEST(suite,name)`
     内它展开为 `<suite>_<name>`（带套件前缀）；也禁止手写带前缀的名字。前缀对不上时
     串口有 INFO 行、报告实测列仍 `-`、`expect_check` 报 **NO_ACTUAL**（提示"缺 INFO 通道"），
     全程不报错、不判 FAIL。写裸字面量测试名（如 `ZT_INFO("t17_sign_bad_d_zero", "rc=%d", rc)`），
     或发送/解析两侧**成套**剥前缀（只改一侧仍 NO_ACTUAL）。实测 `otbn_delegation_test`
     5 项同报 NO_ACTUAL（`当轮归档（未入库）`）。
     **例外：`rtc_ls_test` 是唯一未迁移 glue 的工程**，其新用例走自带的 `rtc_begin/rtc_finish`
     + `enum rtc_test_id` + `rtc_test_names[]` 三处同步，不能用 `ZT_INFO`
   - CMakeLists 注入 `../../../common/ztest_glue.c` + `../../../common/
     test_results.c` + include dir（工程在 projects/ 下）；prj.conf 必带
     **`CONFIG_ZTEST_VERBOSE_OUTPUT=y`**（`KNOWN_ISSUES.md` #26，=n 则逐项输出被抑制）
   - **libc 三件套必配（全工程统一）**：`CONFIG_PICOLIBC=y` +
     `CONFIG_NEWLIB_LIBC=n` + `CONFIG_MINIMAL_LIBC=n`。`NEWLIB_LIBC=y` 与
     Zephyr POSIX types 冲突（`pthread_cond_t` 重定义，构建失败）；缺
     `PICOLIBC=y` 则落到 minimal libc，它不含 `mktime` 等 POSIX 函数，
     驱动/共享层一旦调用即构建失败（KNOWN_ISSUES #58）
   - `dump_results.py` 的 TEST_NAMES 按**链接序**（SORT_BY_NAME，`KNOWN_ISSUES.md` #27）
     与 glue 记账 idx 对齐：`nm --numeric-sort <elf> | grep
     _ztest_unit_test__<suite>__`
5. （已删除旧 SUMMARY token 流程——完成标记 = ztest 原生
   `PROJECT EXECUTION SUCCESSFUL|FAILED`）
   **⚠ 不要在 app 里再自打完成标记**：ztest 提供强 `main()`（`ztest.c:1458`）会调 `end_report()`
   打一条 `PROJECT EXECUTION …`；若 app 的 `test_main()` 末尾也 `printk("PROJECT EXECUTION %s", …)`
   ⇒ 同一串口**两条并存**（各占一行、中间夹 `====` 分隔行），且固件不调 `ztest_run_all` 时 ztest
   那条不读 stats、**恒 SUCCESSFUL（空跑）** ⇒ 解析"取最后一条"会把 FAIL 读成 PASS（实测
   `i3c_i2c_switch_test`，KNOWN_ISSUES #98 前半）。完成标记只保留 ztest 原生一条；确需 app 自报
   状态就改走 `ZT_INFO`/`LOG_INF`，**别复用该字面量**。
6. **log 输出规范（用户要求，所有固件必须遵守）**：驱动
   log/token 输出统一走 `LOG_INF`（不用 printk），prj.conf 必带：
   `CONFIG_LOG=y`、`CONFIG_LOG_MODE_DEFERRED=y`（buf 模式）、
   `CONFIG_LOG_BUFFER_SIZE=16384`、`CONFIG_LOG_PROCESS_THREAD_SLEEP_MS=10`、
   `CONFIG_LOG_BACKEND_UART=y`、`CONFIG_LOG_PRINTK=n`。
   **除了必要卡时序的地方**：ISR 内禁 log（`SPEC_REFERENCE.md` §6.1.2）、时序测量段不打
   log（`SPEC_REFERENCE.md` §6.1.3）不变。理由：消息进 log buffer 由 log 线程异步输出，
   测试线程不被 UART 阻塞、消息不丢。
   （ztest/glue 输出走 printk 直出，与 LOG 并存互不干扰）
   ⚠ **同时开 `CONFIG_LOG_BACKEND_UART=y` 与 shell serial log backend 时，每条日志会打两遍**
   （一份无前缀、一份带 `uart:~$ `，时间戳相同）⇒ 事件计数按唯一时间戳，不按行数
   （G-ITEST-BOOTLOG-DUAL-BACKEND；`debug-knowledge` zephyr 域 `multi-log-backend-duplicate-lines.md`）。
   ⚠ **"消息不丢"只对正常速率成立**：deferred 下 ring 由 log 线程异步排空，
   115200 下 150 字节约 13 ms；**循环里连发大块报告**（如 75×75 邻接矩阵 ~20 KB、
   565 行矩阵 + ASYM）会**撑满 ring、超出部分被静默丢弃**（表现为整行丢失、多行被
   合并到同一行、中文成片乱码 —— "最需要证据时报告最像好消息"的同族坑）。
   ⇒ **单次输出 >几 KB 的报告类用例必须逐行给 log 线程留间隔**（`k_msleep(20)` 量级，
   **间隔按段长动态调**：固定 20 ms 对 200+ 行段仍不够）；缓冲放 `.bss`（`static`）
   不放线程栈，并把 `CONFIG_LOG_PROCESS_THREAD_STACK_SIZE` 提到 2048（150 字符行在
   log 线程里格式化，默认 1024 偏紧）。见 KNOWN_ISSUES #85。
7. **log 门禁判定（用户要求）**：等 log 有打印才开始测试；
   load 后规定时间（LOAD_WINDOW）内收不到任何 log/ztest 输出 → **直接判
   该 case 失败**，不深挖根因（正常 load 后几秒内必出 log）。见
   `SPEC_REFERENCE.md` §6.2。
8. **ZTEST_SUITE 槽位纪律（★ 套件级 vs 用例级）**：签名是
   `ZTEST_SUITE(name, predicate, setup, before, after, teardown)`——
   **`setup`/`teardown` 是套件级（整个 suite 各跑一次），`before`/`after`
   是用例级（每例前后都跑）**。凡在 `setup` 里 open/init 的共享资源，必须在
   `teardown` 里 close/deinit，**两者落在同一层级**；用例间共享的句柄
   （flash_area、设备指针等）一律走套件级 setup/teardown，**不要混用 after**。
   落错槽的后果：共享句柄在第一个用例之后被置 NULL，第二个用例拿到 NULL →
   空指针 → load access fault → SoC 异常入口 `while(1)` → **串口从此静默**
   （症状极像配置/烧录问题，实测走了弯路）。
   **套件级动作**（发汇总 / 发完成标记 / 只该做一次的收尾）同样必须放 `teardown`；
   放 `after` 会**每用例发一次** —— 双核中继后表现为 `PROJECT EXECUTION` 每项一条，
   采集侧"任一侧有标记"即提前收窗，尾部项成 `missing`（`KNOWN_ISSUES` #178）。
   注：`before`/`after` 形参是 `void(*)(void*)`、`setup` 是 `void*(*)(void)`，
   类型不通——所以"把 teardown 挪去 before/after"修不通，只能挪进 `teardown` 槽。
   **模板一律显式写满 6 个形参并加注释**标明哪个是 after（用例级）、哪个是 teardown
   （套件级）——按位置读代码极易把两者看反（实测 `sec_iwdg_cpu1_test` 两个套件
   `ZTEST_SUITE(..., NULL, NULL, teardown)` 与 `ZTEST_SUITE(..., NULL, teardown, NULL)`
   隔离性语义**相反**却都能跑通）。
9. **测试项命名不得与驱动导出符号撞型（ZTEST 实体函数名 = `<suite>_<name>`）**：
   `ZTEST(suite, name)` 生成的 C 函数名是 **`<suite>_<name>`**（注册段名才用裸 `name`）
   ⇒ suite 用驱动短前缀（`spif`/`i2cf`/`spid`）时，`ZTEST(spif, clk_check_config)` 会与驱动
   `spif_clk_check_config(...)` **函数名重定义 / 参数不符**（编译报 `conflicting types` /
   `too many arguments`）。约束：**`<suite>_<name>` 不得等于任何被测驱动的导出符号名**
   （改用 `sck_threshold_config` 这类不含 suite 前缀的语义名）。见 ref-gen-errors.md。
   **同族：`static` 辅助函数名同样占用标识符空间（★ G-PERF-FLASH-HELPER-NAME-COLLISION）**：
   只要 TU 包含了某驱动头文件，该头里的 `__syscall` 原型（如 `drivers/flash.h:340`）与它经
   `syscalls/<driver>.h` 生成的 `static inline` 定义（如 `syscalls/flash.h:103`）**就已经占用了这个名字**；
   **`static` 只限链接可见性，挡不住同 TU 重定义**。实测 `perf_flash.c` 的
   `static void flash_fill(uint8_t)` 撞 `static inline int flash_fill(const struct device *, uint8_t, off_t, size_t)`
   ⇒ `error: conflicting types for 'flash_fill'`；改名 `perf_flash_fill` 后编译+链接通过。
   **约束**：TU 内**任何文件作用域标识符**（含 `static` 辅助函数）都不得复用其 `#include` 链上的驱动 API 名；
   辅助函数一律带模块/文件前缀。生成期自查 = 把新辅助函数名在 `zephyr/include/zephyr/drivers/` 与
   `<build>/zephyr/include/generated/zephyr/syscalls/` 里**逐字**搜一遍；报错时第二段会指向
   `generated/zephyr/syscalls/<driver>.h:<行号>`，照该行即可定位被撞的名字。
10. **扫描类用例必须带"还原自检"闸（★ 写出矩阵/邻接表类报告前必做）**：
   任何"逐脚设为输出低 → 逐脚读回"的扫描（邻接/连通矩阵），必须先证明**驱动过的脚能还原**
   —— 每脚驱动后还原、再读回自身，必须回到基线电平，否则 `LOG_ERR` + **单独 FAIL 闸**
   （命名如 `pin_restorable`，与被测项并列）。**缺该闸时矩阵不可用于任何接线结论**：
   实测 `io_probe_test` 首跑因还原走了**不生效的路径**（`gpio_pin_configure(GPIO_INPUT|GPIO_PULL_UP)`
   撤不掉输出使能——HAL 撤销写错寄存器半区，见 KNOWN_ISSUES #93）未把脚拉回高电平，
   产出**完美下三角**（第 i 行对全部 j<i 都是 `#`，`links=2862` 已超 75 脚上限 2775）
   —— 只有上三角才是真实信息。三条硬要求：
   - **还原走能真正撤销的路径 + 读回验证**（例：先 `GPIO_DISCONNECTED` 撤销输出使能，再配
     `GPIO_INPUT|GPIO_PULL_UP`）；失败即从"可驱动集"**永久剔除**，统计里视为**无证据**（不是"连通"）。
   - **基线门**：只有"**基线为高、本行读低**"才构成一条连线证据；基线为低的脚**不产生任何证据**
     （不是标个 `?` 就完事），单列 `BASELINE_LOW` 一节。
   - **不变量硬闸必须同时具备**：连通计数 ≤ `N*(N-1)/2`（无向对上限）+ 对称性检查；
     **阳性对照不能替代**不变量自检（实测阳性对照 PASS 而整张矩阵已坏）。
   见 KNOWN_ISSUES #86 / #93 / #94；招式入库 `debug-knowledge` common 域
   `probe-scan-selfcheck-invariants.md`。
11. **运行时切换 pinctrl 的用例：状态 id 与 DECLARE 是硬约束（G-PINCTRL-APP-RUNTIME-SWITCH-API）**：
   应用侧 `pinctrl_apply_state()` 切换复用引脚时三个易错点（两核同时编译失败/运行期 `-ENOENT`）：
   - **`PINCTRL_STATE(n)` 在 Zephyr 里不存在** —— `pinctrl.h` 只有 `PINCTRL_STATE_DEFAULT=0` /
     `PINCTRL_STATE_SLEEP=1` / `PINCTRL_STATE_PRIV_START=2` ⇒ 写 `PINCTRL_STATE(1)` 报
     `implicit declaration of function 'PINCTRL_STATE'`。
   - 引用**驱动生成**的配置必须显式 `PINCTRL_DT_DEV_CONFIG_DECLARE(DT_NODELABEL(<dev>))`，否则
     `__pinctrl_dev_config__device_dts_ord_N undeclared`；需 `CONFIG_PINCTRL_NON_STATIC=y`
     （`CONFIG_PINCTRL_DYNAMIC=y` 会 select 它）。
   - `pinctrl-names = "default","<自定义>"` 的**第二个状态 id = `PINCTRL_STATE_PRIV_START`(2)**，
     **不是 1**（1 是保留的 `SLEEP`）——`i3c_linkedsemi.c` 里
     `#define PINCTRL_STATE_PINMUX_I2C PINCTRL_STATE_PRIV_START` 即此值；传 1 编译能过，但
     `pinctrl_apply_state` 运行期返回 `-ENOENT`。
   参考实现 `projects/i3c_i2c_switch_test/cpu0_i3c_controller/src/i3c_i2c_controller_test.c:70` /
   `cpu1_i3c_target/src/i3c_i2c_target_test.c:68`。**另**：新用例的总线地址/传输形态**默认取同总线
   已通过基线的值**（本例 I3C→I2C 切换基线 = slave `0x58` + 分离 `i2c_write`/`i2c_read`）；
   改了这两点就必须先做判别实验（`qsh-debug` §5 末条），别把"地址阶段无 ACK"当驱动缺陷。
   校验侧 `qsh-test-validate` §1.10ad。
12. **mbedtls ALT 测试：软件参考实现也必须带有效 RNG（G-MBEDTLS-ECP-MUL-REQUIRES-F_RNG / G-ALT-RNG-REJECTS-PADDED-SCALAR）**：
    本 fork 的 `mbedtls_ecp_mul(...)` 入口**无条件**要求非空 `f_rng`（空则返回 `MBEDTLS_ERR_ECP_BAD_INPUT_DATA`，
    `-0x4F80`）；旧 plain ALT 还会拒绝含长串 0 字节的固定标量（`MBEDTLS_ERR_ECP_RANDOM_FAILED`，改为 scheme-backed
    ALT 后只强制 `[1, n-1]`）。
    - 测试内做"软件参考对照"时同样传**确定性 `f_rng`**（如 `fixed_rng_cb` + 状态结构，P-256 需 32 B），别传 `NULL`；
    - P-384 / SM2 的固定向量确认高位非零、无长串 0 字节；
    - **不要**为迁就固定 RNG 去改库；ALT 校验失败优先改向量 / RNG。
    机制见 `debug-knowledge` zephyr 域 `mbedtls-alt-ecp-mul-requires-f-rng.md` / `mbedtls-alt-rng-scalar-validity.md`。
