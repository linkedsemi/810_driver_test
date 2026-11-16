/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归：引导看门狗交接的**时钟所有权**（任务 185）。
 *
 * 被编译的是仓库里那份真的 core/itest_boot_wdt.c —— 不是照着它再写一遍。
 * 下面这份模型对应硅上的三件事：
 *
 *   时钟门控   PD_PER_CLKG0.IWDT1 / PD_PER_CLKG2.IWDT2。BL2（或主核给次核装
 *              APP_IWDG 时）先打开；Zephyr 的 wdt_iwdg_ls.c 在 POST_KERNEL
 *              的 iwdt_init() 里用 clock_control_on 认领，此后归设备所有。
 *              门控一旦被清，该实例的 APB 读写全部不落地（读回 0）。
 *   寄存器     reg_iwdg_t 就是仓库里那份真定义（hal_driver/inc/reg_iwdgv2_type.h）：
 *              IWDT_LOAD 偏移 0x0、IWDT_CTRL 偏移 0x4，EN=bit0、RST_EN=bit1、
 *              INTR_CLR=bit2、CNT_CLR=bit3。
 *   驱动语义   wdt_disable() == iwdt_ls_disable()：只写 IWDT_CTRL = 0，不碰时钟；
 *              HAL_IWDG_DeInit() == 清 EN + MSP_DeInit 摘时钟门控（teardown 兜底）。
 *
 * 钉住的四条：
 *   A. 设备已认领时钟时，boot handoff 只停狗、不摘时钟；
 *   B. 交接之后设备的 install/setup/feed/disable 仍然有效（LOAD 回读得到 ticks，
 *      CTRL 的 EN/RST_EN 置得上也清得掉）—— 185 的现场正是这几步全失效；
 *   C. 重复交接（初始化边界）幂等：第二次仍返回 0，时钟仍归设备；
 *   D. 设备不在/未就绪、参数非法、disable 返错三条边界各自走对分支，且
 *      “设备活着”时永远不会去摘时钟。
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "itest_boot_wdt.h"
#include "reg_iwdgv2_type.h"

#define CTRL_EN      (1u << IWDT_EN_POS)
#define CTRL_RST_EN  (1u << IWDT_RST_EN_POS)
#define CTRL_INTR_CLR (1u << IWDT_INTR_CLR_POS)
#define CTRL_CNT_CLR (1u << IWDT_CNT_CLR_POS)

/* 驱动换算：10000 ms * 32768 / 1000（与 wdt 用例同值）。 */
#define TICKS_10000MS 327680u

struct wdt_hw {
        bool clk_on;      /* 时钟门控：true = 设备已认领且可用 */
        reg_iwdg_t reg;   /* 真实寄存器布局 */
};

static struct wdt_hw hw;
/* 设备只需一个非空地址：设备结构体内容与交接口径无关。 */
static char dev_stub_store;
static const struct device *const dev_stub = (const struct device *)&dev_stub_store;

static bool dev_ready;
static int disable_rc;
static unsigned disable_calls;
static unsigned teardown_calls;

static unsigned fails;
static unsigned checks;

/* ------------------------------------------------------------ 断言 */

static void check(bool cond, const char *what, unsigned line)
{
        checks++;
        if (cond) {
                return;
        }
        fails++;
        printf("  FAIL %s:%u: %s\n", __FILE__, line, what);
}

#define CHECK(cond) check((cond), #cond, __LINE__)

/* ------------------------------------------- 模型：APB 访问 / 驱动 / 兜底 */

/* 时钟被摘掉以后，对该实例的读写都不落地（读回 0）—— 这是 185 的观测量。 */
static void apb_store(volatile uint32_t *field, uint32_t val)
{
        if (hw.clk_on) {
                *field = val;
        }
}

static uint32_t apb_load(const volatile uint32_t *field)
{
        return hw.clk_on ? *field : 0u;
}

/* core/itest_boot_wdt.c 的外部符号 1：设备就绪查询。 */
bool device_is_ready(const struct device *dev)
{
        (void)dev;
        return dev_ready;
}

/* core/itest_boot_wdt.c 的外部符号 2：驱动 disable（= iwdt_ls_disable）。 */
int wdt_disable(const struct device *dev)
{
        (void)dev;
        disable_calls++;

        if (disable_rc != 0) {
                return disable_rc;
        }

        /* 只写 IWDT_CTRL = 0：EN 与 RST_EN 一起清，时钟门控一个位都不动。 */
        apb_store(&hw.reg.IWDT_CTRL, 0u);
        return 0;
}

/* 端口层的兜底 = HAL_IWDG_DeInit()：清 EN + MSP_DeInit 摘时钟门控。 */
static void teardown_model(void)
{
        teardown_calls++;

        if (hw.clk_on) {
                hw.reg.IWDT_CTRL &= ~CTRL_EN;
        }
        hw.clk_on = false;
}

/* ------------------------------------------- 模型：设备四条 API 的落地效果 */

static void drv_install_timeout(uint32_t ticks)
{
        /* 真驱动：先 IWDT_CTRL = 0，再写 IWDT_LOAD = ticks。 */
        apb_store(&hw.reg.IWDT_CTRL, 0u);
        apb_store(&hw.reg.IWDT_LOAD, ticks);
}

static void drv_setup(void)
{
        apb_store(&hw.reg.IWDT_CTRL, CTRL_RST_EN | CTRL_EN);
}

static void drv_feed(void)
{
        /* 真驱动：CNT_CLR/INTR_CLR 打一次脉冲再清掉，其余位不动。 */
        uint32_t ctrl = apb_load(&hw.reg.IWDT_CTRL);

        apb_store(&hw.reg.IWDT_CTRL, ctrl | CTRL_INTR_CLR | CTRL_CNT_CLR);
        apb_store(&hw.reg.IWDT_CTRL,
                  ctrl & ~(CTRL_INTR_CLR | CTRL_CNT_CLR));
}

static void drv_disable(void)
{
        apb_store(&hw.reg.IWDT_CTRL, 0u);
}

/* ------------------------------------------------------------ 夹具 */

/* 一次“上电 + BL2 启动 SEC_IWDG + 设备认领时钟”的初态。 */
static void hw_reset(bool device_ready_in)
{
        memset(&hw, 0, sizeof(hw));

        hw.clk_on = true;                  /* BL2 的 HAL_IWDG_Init 打开门控 */
        hw.reg.IWDT_CTRL = CTRL_RST_EN | CTRL_EN;
        hw.reg.IWDT_LOAD = 32u * 32768u;   /* BL2 的 32 s 窗口 */

        dev_ready = device_ready_in;
        disable_rc = 0;
        disable_calls = 0;
        teardown_calls = 0;
}

/* ------------------------------------------------------------ 用例 */

/* A + B：设备认领时钟时，交接只停狗；之后四条 API 仍然落地。 */
static void t_handoff_keeps_clock_and_device_still_works(void)
{
        int rc;

        hw_reset(true);

        rc = itest_boot_wdt_handoff(dev_stub, teardown_model);
        CHECK(rc == 0);
        CHECK(disable_calls == 1);
        CHECK(teardown_calls == 0);

        /* A：狗停了，但时钟还在设备手里（185 的缺陷就是这一条不成立）。 */
        CHECK((apb_load(&hw.reg.IWDT_CTRL) & (CTRL_EN | CTRL_RST_EN)) == 0u);
        CHECK(hw.clk_on);

        /* B：设备随后照常工作——install 写进去的 ticks 必须读得回来。
         * 板上 sec_iwdg_boundary 的 test_load_ticks_* 断言的就是这个读数。 */
        drv_install_timeout(TICKS_10000MS);
        CHECK(apb_load(&hw.reg.IWDT_LOAD) == TICKS_10000MS);

        drv_setup();
        CHECK(apb_load(&hw.reg.IWDT_CTRL) == (CTRL_RST_EN | CTRL_EN));

        drv_feed();
        CHECK(apb_load(&hw.reg.IWDT_CTRL) == (CTRL_RST_EN | CTRL_EN));
        CHECK(hw.clk_on);

        drv_disable();
        CHECK(apb_load(&hw.reg.IWDT_CTRL) == 0u);
        CHECK(hw.clk_on);
}

/* C：重复初始化边界 —— 钩子被调两次（或复位后重跑）仍然幂等。 */
static void t_handoff_is_idempotent(void)
{
        int rc;

        hw_reset(true);

        rc = itest_boot_wdt_handoff(dev_stub, teardown_model);
        CHECK(rc == 0);
        rc = itest_boot_wdt_handoff(dev_stub, teardown_model);
        CHECK(rc == 0);

        CHECK(disable_calls == 2);
        CHECK(teardown_calls == 0);
        CHECK(apb_load(&hw.reg.IWDT_CTRL) == 0u);
        CHECK(hw.clk_on);

        /* 第二次交接之后设备依然可用（与“钩子跑在驱动 init 之后”一致）。 */
        drv_install_timeout(TICKS_10000MS);
        CHECK(apb_load(&hw.reg.IWDT_LOAD) == TICKS_10000MS);
}

/* D1：设备不在/未就绪 —— 没有谁认领时钟，走拆除兜底，狗必须停掉。 */
static void t_no_device_falls_back_to_teardown(void)
{
        int rc;

        hw_reset(false);

        rc = itest_boot_wdt_handoff(dev_stub, teardown_model);
        CHECK(rc == -ENODEV);
        CHECK(disable_calls == 0);
        CHECK(teardown_calls == 1);
        /* 降级路径：狗停了，外设被拆（此时没有设备可被拆坏）。 */
        CHECK((hw.reg.IWDT_CTRL & CTRL_EN) == 0u);
        CHECK(!hw.clk_on);
}

/* D2：参数非法 —— 什么都不做。 */
static void t_null_device_touches_nothing(void)
{
        int rc;

        hw_reset(true);

        rc = itest_boot_wdt_handoff(NULL, teardown_model);
        CHECK(rc == -EINVAL);
        CHECK(disable_calls == 0);
        CHECK(teardown_calls == 0);
        CHECK(hw.reg.IWDT_CTRL == (CTRL_RST_EN | CTRL_EN));
        CHECK(hw.clk_on);
}

/* D3：设备活着但 disable 返错 —— 原样上报，绝不回退去摘时钟。 */
static void t_disable_error_keeps_clock(void)
{
        int rc;

        hw_reset(true);
        disable_rc = -EBUSY;

        rc = itest_boot_wdt_handoff(dev_stub, teardown_model);
        CHECK(rc == -EBUSY);
        CHECK(disable_calls == 1);
        CHECK(teardown_calls == 0);
        CHECK(hw.clk_on);
        CHECK(hw.reg.IWDT_CTRL == (CTRL_RST_EN | CTRL_EN));
}

int main(void)
{
        /* 不缓冲：卡住时最后一行就是位置。 */
        setvbuf(stdout, NULL, _IONBF, 0);

        printf("A/B. device owns the clock: handoff only stops the counter\n");
        t_handoff_keeps_clock_and_device_still_works();

        printf("C. repeated handoff (init boundary) is idempotent\n");
        t_handoff_is_idempotent();

        printf("D1. no WDT device: teardown fallback stops the boot dog\n");
        t_no_device_falls_back_to_teardown();

        printf("D2. null device: nothing is touched\n");
        t_null_device_touches_nothing();

        printf("D3. disable error: reported as-is, clock untouched\n");
        t_disable_error_keeps_clock();

        if (fails != 0u) {
                printf("boot wdt handoff host: %u/%u assertion(s) failed\n",
                       fails, checks);
                return 1;
        }
        printf("boot wdt handoff host: %u assertion(s) ok\n", checks);
        return 0;
}
