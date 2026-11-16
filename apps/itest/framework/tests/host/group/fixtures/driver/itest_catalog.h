/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 fixture：唯一一份权威 catalog（生成器 itest_catalog.h 的同形）。
 *
 * 运行时只有三级：**父组 / 逻辑 case / 执行端**，与生成器 write_catalog_header
 * 的列一一对应：
 *   ITEST_CATALOG_GROUPS        父组（唯一可执行单元，label == selection_id）
 *   ITEST_CATALOG_PARENTS       父组契约（稳定 selector / 完整预算 / 计数）
 *   ITEST_CATALOG_LOGICAL_CASES 逻辑 case（组内定位键 key）
 *   ITEST_CATALOG_CASES         执行端（一核一行，group 列 = 父组下标）
 *
 * 形状取自 driver_test cpu1 的真实选择面：i3c 一个父组装 34 条双端协议项
 * （cpu1 controller 行 + cpu2 target 行，共享 protocol_key）、trng 两条单端
 * 逻辑项，以及 adc_temper / dma / spif / app_iwdg / emmc / qspi_flash 六个
 * 单端父组。
 *
 * selector 用生成器同一套算法算出来（fnv1a32("itest/parent/<selection_id>")
 * & 0xFFFF），所以这些数字就是真板上会看到的那些。
 */
#ifndef ITEST_CATALOG_H
#define ITEST_CATALOG_H

#define ITEST_CAT_CPU1      1u
#define ITEST_CAT_CPU2      2u
#define ITEST_CAT_BOTH      3u

#define ITEST_CAT_DISPATCH  0x01u
#define ITEST_CAT_SYNTHETIC 0x02u
#define ITEST_CAT_DRIVE     0x04u
#define ITEST_CAT_FULLMATCH 0x08u

#define ITEST_CATALOG_GROUP_COUNT 8

/* X(index, label, pack, command, suites, budget_ms, protocol_key) */
#define ITEST_CATALOG_GROUPS(X) \
	X(0u, "i3c", "i3c_controller,i3c_target", "i3c", "i3c,t01,t02,t03,t04,t05,t06,t07,t08,t09,t10,t11,t12,t13,t14,t15,t16,t17,t18,t19,t20,t21,t22,t23,t24,t25,t26,t27,t28,t29,t30,t31,t32,t33,t34", 240000u, "pair_i3c") \
	X(1u, "trng", "trng", "trng", "trng0,trng1", 120000u, "") \
	X(2u, "adc_temper", "adc_temper", "adc_temper", "adc_temper", 120000u, "") \
	X(3u, "dma", "dma", "dma", "dma", 120000u, "") \
	X(4u, "spif", "spif", "spif", "spif", 120000u, "") \
	X(5u, "app_iwdg", "app_iwdg", "app_iwdg", "app_iwdg", 120000u, "") \
	X(6u, "emmc", "emmc", "emmc", "emmc_app_cpu_guard,emmc_block_data", 240000u, "") \
	X(7u, "qspi_flash", "qspi_flash", "qspi_flash", "qspi_flash_rw", 120000u, "") \

#define ITEST_CATALOG_PARENT_COUNT 8

/* X(selector, group, selection_id, packs, budget_ms, logical_cases,
 *   endpoints, fullmatch) */
#define ITEST_CATALOG_PARENTS(X) \
	X(0xb903u, 0u, "i3c", "i3c_controller,i3c_target", 240000u, 34u, 68u, 1u) \
	X(0x6e1bu, 1u, "trng", "trng", 120000u, 2u, 2u, 1u) \
	X(0xae3cu, 2u, "adc_temper", "adc_temper", 120000u, 2u, 2u, 1u) \
	X(0x8d48u, 3u, "dma", "dma", 120000u, 2u, 2u, 1u) \
	X(0xec06u, 4u, "spif", "spif", 120000u, 2u, 2u, 1u) \
	X(0xe453u, 5u, "app_iwdg", "app_iwdg", 120000u, 2u, 2u, 1u) \
	X(0x4838u, 6u, "emmc", "emmc", 240000u, 2u, 3u, 1u) \
	X(0x919cu, 7u, "qspi_flash", "qspi_flash", 120000u, 2u, 2u, 1u) \

#define ITEST_CATALOG_LOGICAL_COUNT 48

/* X(index, group, key, category, endpoints, cases, fullmatch) */
#define ITEST_CATALOG_LOGICAL_CASES(X) \
	X(0u, 0u, "t01", "pair", 2u, 2u, 1u) \
	X(1u, 0u, "t02", "pair", 2u, 2u, 1u) \
	X(2u, 0u, "t03", "pair", 2u, 2u, 1u) \
	X(3u, 0u, "t04", "pair", 2u, 2u, 1u) \
	X(4u, 0u, "t05", "pair", 2u, 2u, 1u) \
	X(5u, 0u, "t06", "pair", 2u, 2u, 1u) \
	X(6u, 0u, "t07", "pair", 2u, 2u, 1u) \
	X(7u, 0u, "t08", "pair", 2u, 2u, 1u) \
	X(8u, 0u, "t09", "pair", 2u, 2u, 1u) \
	X(9u, 0u, "t10", "pair", 2u, 2u, 1u) \
	X(10u, 0u, "t11", "pair", 2u, 2u, 1u) \
	X(11u, 0u, "t12", "pair", 2u, 2u, 1u) \
	X(12u, 0u, "t13", "pair", 2u, 2u, 1u) \
	X(13u, 0u, "t14", "pair", 2u, 2u, 1u) \
	X(14u, 0u, "t15", "pair", 2u, 2u, 1u) \
	X(15u, 0u, "t16", "pair", 2u, 2u, 1u) \
	X(16u, 0u, "t17", "pair", 2u, 2u, 1u) \
	X(17u, 0u, "t18", "pair", 2u, 2u, 1u) \
	X(18u, 0u, "t19", "pair", 2u, 2u, 1u) \
	X(19u, 0u, "t20", "pair", 2u, 2u, 1u) \
	X(20u, 0u, "t21", "pair", 2u, 2u, 1u) \
	X(21u, 0u, "t22", "pair", 2u, 2u, 1u) \
	X(22u, 0u, "t23", "pair", 2u, 2u, 1u) \
	X(23u, 0u, "t24", "pair", 2u, 2u, 1u) \
	X(24u, 0u, "t25", "pair", 2u, 2u, 1u) \
	X(25u, 0u, "t26", "pair", 2u, 2u, 1u) \
	X(26u, 0u, "t27", "pair", 2u, 2u, 1u) \
	X(27u, 0u, "t28", "pair", 2u, 2u, 1u) \
	X(28u, 0u, "t29", "pair", 2u, 2u, 1u) \
	X(29u, 0u, "t30", "pair", 2u, 2u, 1u) \
	X(30u, 0u, "t31", "pair", 2u, 2u, 1u) \
	X(31u, 0u, "t32", "pair", 2u, 2u, 1u) \
	X(32u, 0u, "t33", "pair", 2u, 2u, 1u) \
	X(33u, 0u, "t34", "pair", 2u, 2u, 1u) \
	X(34u, 1u, "trng1", "single", 1u, 1u, 1u) \
	X(35u, 1u, "trng0", "single", 1u, 1u, 1u) \
	X(36u, 2u, "adc_temper/test_adc_read_returns_ok", "single", 1u, 1u, 1u) \
	X(37u, 2u, "adc_temper/test_temperature_in_range", "single", 1u, 1u, 1u) \
	X(38u, 3u, "dma/test_dma_dmac2_transfer", "single", 1u, 1u, 1u) \
	X(39u, 3u, "dma/test_dma_invalid_channel", "single", 1u, 1u, 1u) \
	X(40u, 4u, "spif/device_ready", "single", 1u, 1u, 1u) \
	X(41u, 4u, "spif/loopback_jedec", "single", 1u, 1u, 1u) \
	X(42u, 5u, "app_iwdg/test_setup_twice_ebusy", "single", 1u, 1u, 1u) \
	X(43u, 5u, "app_iwdg/test_load_ticks_1000ms", "single", 1u, 1u, 1u) \
	X(44u, 6u, "emmc_block_data", "single", 1u, 2u, 1u) \
	X(45u, 6u, "emmc_app_cpu_guard", "single", 1u, 1u, 1u) \
	X(46u, 7u, "qspi_flash_rw/write_read_len1", "single", 1u, 1u, 1u) \
	X(47u, 7u, "qspi_flash_rw/erase_sector_all_ff", "single", 1u, 1u, 1u) \

#define ITEST_CATALOG_CASE_COUNT 83

/* X(case_id, group, cpu, suite, test, klass, flags, key) */
#define ITEST_CATALOG_CASES(X) \
	X(0xe79be35fu, 0u, 1u, "i3c", "t01", "peer", 0x0cu, "t01") \
	X(0xe89be4f2u, 0u, 1u, "i3c", "t02", "peer", 0x0cu, "t02") \
	X(0xe99be685u, 0u, 1u, "i3c", "t03", "peer", 0x0cu, "t03") \
	X(0xe29bdb80u, 0u, 1u, "i3c", "t04", "peer", 0x0cu, "t04") \
	X(0xe39bdd13u, 0u, 1u, "i3c", "t05", "peer", 0x0cu, "t05") \
	X(0xe49bdea6u, 0u, 1u, "i3c", "t06", "peer", 0x0cu, "t06") \
	X(0xe59be039u, 0u, 1u, "i3c", "t07", "peer", 0x0cu, "t07") \
	X(0xee9bee64u, 0u, 1u, "i3c", "t08", "peer", 0x0cu, "t08") \
	X(0xef9beff7u, 0u, 1u, "i3c", "t09", "peer", 0x0cu, "t09") \
	X(0x6c9ef355u, 0u, 1u, "i3c", "t10", "peer", 0x0cu, "t10") \
	X(0x6b9ef1c2u, 0u, 1u, "i3c", "t11", "peer", 0x0cu, "t11") \
	X(0x6a9ef02fu, 0u, 1u, "i3c", "t12", "peer", 0x0cu, "t12") \
	X(0x699eee9cu, 0u, 1u, "i3c", "t13", "peer", 0x0cu, "t13") \
	X(0x689eed09u, 0u, 1u, "i3c", "t14", "peer", 0x0cu, "t14") \
	X(0x679eeb76u, 0u, 1u, "i3c", "t15", "peer", 0x0cu, "t15") \
	X(0x669ee9e3u, 0u, 1u, "i3c", "t16", "peer", 0x0cu, "t16") \
	X(0x659ee850u, 0u, 1u, "i3c", "t17", "peer", 0x0cu, "t17") \
	X(0x749effedu, 0u, 1u, "i3c", "t18", "peer", 0x0cu, "t18") \
	X(0x739efe5au, 0u, 1u, "i3c", "t19", "peer", 0x0cu, "t19") \
	X(0x72a13b5eu, 0u, 1u, "i3c", "t20", "peer", 0x0cu, "t20") \
	X(0x73a13cf1u, 0u, 1u, "i3c", "t21", "peer", 0x0cu, "t21") \
	X(0x70a13838u, 0u, 1u, "i3c", "t22", "peer", 0x0cu, "t22") \
	X(0x71a139cbu, 0u, 1u, "i3c", "t23", "peer", 0x0cu, "t23") \
	X(0x76a141aau, 0u, 1u, "i3c", "t24", "peer", 0x0cu, "t24") \
	X(0x77a1433du, 0u, 1u, "i3c", "t25", "peer", 0x0cu, "t25") \
	X(0x74a13e84u, 0u, 1u, "i3c", "t26", "peer", 0x0cu, "t26") \
	X(0x75a14017u, 0u, 1u, "i3c", "t27", "peer", 0x0cu, "t27") \
	X(0x6aa12ec6u, 0u, 1u, "i3c", "t28", "peer", 0x0cu, "t28") \
	X(0x6ba13059u, 0u, 1u, "i3c", "t29", "peer", 0x0cu, "t29") \
	X(0x78a38367u, 0u, 1u, "i3c", "t30", "peer", 0x0cu, "t30") \
	X(0x77a381d4u, 0u, 1u, "i3c", "t31", "peer", 0x0cu, "t31") \
	X(0x7aa3868du, 0u, 1u, "i3c", "t32", "peer", 0x0cu, "t32") \
	X(0x79a384fau, 0u, 1u, "i3c", "t33", "peer", 0x0cu, "t33") \
	X(0x74a37d1bu, 0u, 1u, "i3c", "t34", "peer", 0x0cu, "t34") \
	X(0x1af27485u, 0u, 2u, "t01", "*", "peer", 0x0bu, "t01") \
	X(0x777a6aa8u, 0u, 2u, "t02", "*", "peer", 0x0bu, "t02") \
	X(0x8c03e263u, 0u, 2u, "t03", "*", "peer", 0x0bu, "t03") \
	X(0xb08b805eu, 0u, 2u, "t04", "*", "peer", 0x0bu, "t04") \
	X(0xc6522c99u, 0u, 2u, "t05", "*", "peer", 0x0bu, "t05") \
	X(0x9328f1ecu, 0u, 2u, "t06", "*", "peer", 0x0bu, "t06") \
	X(0x48513647u, 0u, 2u, "t07", "*", "peer", 0x0bu, "t07") \
	X(0x8c39a2e2u, 0u, 2u, "t08", "*", "peer", 0x0bu, "t08") \
	X(0x81624bfdu, 0u, 2u, "t09", "*", "peer", 0x0bu, "t09") \
	X(0x133049ffu, 0u, 2u, "t10", "*", "peer", 0x0bu, "t10") \
	X(0xfea6d244u, 0u, 2u, "t11", "*", "peer", 0x0bu, "t11") \
	X(0xb21ef551u, 0u, 2u, "t12", "*", "peer", 0x0bu, "t12") \
	X(0xbc587b76u, 0u, 2u, "t13", "*", "peer", 0x0bu, "t13") \
	X(0xf781c2bbu, 0u, 2u, "t14", "*", "peer", 0x0bu, "t14") \
	X(0x43470100u, 0u, 2u, "t15", "*", "peer", 0x0bu, "t15") \
	X(0x867054ddu, 0u, 2u, "t16", "*", "peer", 0x0bu, "t16") \
	X(0x11487542u, 0u, 2u, "t17", "*", "peer", 0x0bu, "t17") \
	X(0x4c220aa7u, 0u, 2u, "t18", "*", "peer", 0x0bu, "t18") \
	X(0x96f9c64cu, 0u, 2u, "t19", "*", "peer", 0x0bu, "t19") \
	X(0x0c06aaf0u, 0u, 2u, "t20", "*", "peer", 0x0bu, "t20") \
	X(0x817e3c6bu, 0u, 2u, "t21", "*", "peer", 0x0bu, "t21") \
	X(0x1aa654b2u, 0u, 2u, "t22", "*", "peer", 0x0bu, "t22") \
	X(0x4f2ffecdu, 0u, 2u, "t23", "*", "peer", 0x0bu, "t23") \
	X(0xc7667c34u, 0u, 2u, "t24", "*", "peer", 0x0bu, "t24") \
	X(0x5c8e8e2fu, 0u, 2u, "t25", "*", "peer", 0x0bu, "t25") \
	X(0x4654f526u, 0u, 2u, "t26", "*", "peer", 0x0bu, "t26") \
	X(0xfb7d3981u, 0u, 2u, "t27", "*", "peer", 0x0bu, "t27") \
	X(0x85488238u, 0u, 2u, "t28", "*", "peer", 0x0bu, "t28") \
	X(0x1a709433u, 0u, 2u, "t29", "*", "peer", 0x0bu, "t29") \
	X(0xd88ea7bdu, 0u, 2u, "t30", "*", "peer", 0x0bu, "t30") \
	X(0xe365fea2u, 0u, 2u, "t31", "*", "peer", 0x0bu, "t31") \
	X(0xcadc809bu, 0u, 2u, "t32", "*", "peer", 0x0bu, "t32") \
	X(0x956553e0u, 0u, 2u, "t33", "*", "peer", 0x0bu, "t33") \
	X(0x043d4831u, 0u, 2u, "t34", "*", "peer", 0x0bu, "t34") \
	X(0xd666c9e7u, 1u, 1u, "trng1", "*", "safe", 0x0au, "trng1") \
	X(0x213e858cu, 1u, 1u, "trng0", "*", "safe", 0x0au, "trng0") \
	X(0xff96d795u, 2u, 2u, "adc_temper", "test_adc_read_returns_ok", "safe", 0x08u, "adc_temper/test_adc_read_returns_ok") \
	X(0xc54084dbu, 2u, 2u, "adc_temper", "test_temperature_in_range", "safe", 0x08u, "adc_temper/test_temperature_in_range") \
	X(0x6751bdd3u, 3u, 2u, "dma", "test_dma_dmac2_transfer", "safe", 0x08u, "dma/test_dma_dmac2_transfer") \
	X(0xa6b694e7u, 3u, 2u, "dma", "test_dma_invalid_channel", "safe", 0x08u, "dma/test_dma_invalid_channel") \
	X(0x32460c88u, 4u, 2u, "spif", "device_ready", "safe", 0x08u, "spif/device_ready") \
	X(0x032e8b03u, 4u, 2u, "spif", "loopback_jedec", "safe", 0x08u, "spif/loopback_jedec") \
	X(0x6320dd61u, 5u, 2u, "app_iwdg", "test_setup_twice_ebusy", "manual", 0x08u, "app_iwdg/test_setup_twice_ebusy") \
	X(0x7aa0729du, 5u, 2u, "app_iwdg", "test_load_ticks_1000ms", "manual", 0x08u, "app_iwdg/test_load_ticks_1000ms") \
	X(0xb1c7451bu, 6u, 2u, "emmc_block_data", "disk_present_and_init", "manual", 0x08u, "emmc_block_data") \
	X(0x85329c93u, 6u, 2u, "emmc_block_data", "write_read_scratch_single", "manual", 0x08u, "emmc_block_data") \
	X(0xdbaece32u, 6u, 2u, "emmc_app_cpu_guard", "guard_matches_driver_behavior", "manual", 0x08u, "emmc_app_cpu_guard") \
	X(0x6255e53fu, 7u, 2u, "qspi_flash_rw", "write_read_len1", "manual", 0x08u, "qspi_flash_rw/write_read_len1") \
	X(0x450959d2u, 7u, 2u, "qspi_flash_rw", "erase_sector_all_ff", "manual", 0x08u, "qspi_flash_rw/erase_sector_all_ff") \

#define ITEST_CATALOG_OFF_COUNT 9

#define ITEST_CATALOG_OFF(X) \
	X("flash") \
	X("i2cf") \
	X("i3c_i2c_pinmux") \
	X("iopmp") \
	X("perf") \
	X("rtc") \
	X("sec_iwdg") \
	X("spi") \
	X("spid") \

#endif /* ITEST_CATALOG_H */
