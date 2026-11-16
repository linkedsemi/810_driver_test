/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 fixture：QSPI 父组（四套件折叠成一个 selection_id）。
 *
 * 形状取自 driver_test cpu1 上真实的 qspi_flash 选择面：**一个父组**
 * （selection_id = "qspi_flash"）里装着四个套件的全部用例 ——
 *
 *   qspi_flash_id     8 条
 *   qspi_flash_rw    10 条
 *   qspi_flash_stg   10 条
 *   qspi_flash_calib  6 条
 *   ---------------------------------
 *   34 条逻辑 case / 34 个执行端（本核单端）
 *
 * 这是“父组 ≠ 套件”的极端形状：四张套件注册表要被折算成**一条**父组行，
 * 分数按 34 条逻辑 case 计（不是按套件数、也不是按端点行数）。用例名与
 * 生成器在真板上写进 catalog 的逐字一致，因此运行期用
 * `<app>/<core>/<suite>/<test>` 算出的 case_id 必须与下面的表逐条相等
 * （run_qspi.c 会真的算一遍做双向核对）。
 *
 * 另配一个 spif 父组（3 条 safe 单端用例）：它让 `run all` 有东西可跑，
 * 于是“批量只跑 safe/peer、manual 父组必须点名”这条规则可以被观测到。
 *
 * selector 用生成器同一套算法算出来（fnv1a32("itest/parent/<selection_id>")
 * & 0xFFFF）：qspi_flash = 0x919c、spif = 0xec06，与真板一致。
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

#define ITEST_CATALOG_GROUP_COUNT 2

/* X(index, label, pack, command, suites, budget_ms, protocol_key) */
#define ITEST_CATALOG_GROUPS(X) \
	X(0u, "qspi_flash", "qspi_flash", "qspi_flash", "qspi_flash_id,qspi_flash_rw,qspi_flash_stg,qspi_flash_calib", 120000u, "") \
	X(1u, "spif", "spif", "spif", "spif", 120000u, "") \

#define ITEST_CATALOG_PARENT_COUNT 2

/* X(selector, group, selection_id, packs, budget_ms, logical_cases,
 *   endpoints, fullmatch) */
#define ITEST_CATALOG_PARENTS(X) \
	X(0x919cu, 0u, "qspi_flash", "qspi_flash", 120000u, 34u, 34u, 1u) \
	X(0xec06u, 1u, "spif", "spif", 120000u, 3u, 3u, 1u) \

#define ITEST_CATALOG_LOGICAL_COUNT 37

/* X(index, group, key, category, endpoints, cases, fullmatch)
 * 四套件的逻辑键都是 `套件/用例`：父组内部没有任何跨套件的合并。 */
#define ITEST_CATALOG_LOGICAL_CASES(X) \
	X(0u, 0u, "qspi_flash_id/four_byte_mode_unknown_mfr", "single", 1u, 1u, 1u) \
	X(1u, 0u, "qspi_flash_id/get_parameters", "single", 1u, 1u, 1u) \
	X(2u, 0u, "qspi_flash_id/jedec_id_cached", "single", 1u, 1u, 1u) \
	X(3u, 0u, "qspi_flash_id/jedec_id_match", "single", 1u, 1u, 1u) \
	X(4u, 0u, "qspi_flash_id/jedec_id_null_arg", "single", 1u, 1u, 1u) \
	X(5u, 0u, "qspi_flash_id/line_width_set", "single", 1u, 1u, 1u) \
	X(6u, 0u, "qspi_flash_id/sfdp_header", "single", 1u, 1u, 1u) \
	X(7u, 0u, "qspi_flash_id/size_runtime", "single", 1u, 1u, 1u) \
	X(8u, 0u, "qspi_flash_rw/erase_non_sector_multiple_rejected", "single", 1u, 1u, 1u) \
	X(9u, 0u, "qspi_flash_rw/erase_sector_all_ff", "single", 1u, 1u, 1u) \
	X(10u, 0u, "qspi_flash_rw/erase_unaligned_addr_rejected", "single", 1u, 1u, 1u) \
	X(11u, 0u, "qspi_flash_rw/read_past_end_rejected", "single", 1u, 1u, 1u) \
	X(12u, 0u, "qspi_flash_rw/write_past_end_rejected", "single", 1u, 1u, 1u) \
	X(13u, 0u, "qspi_flash_rw/write_read_len1", "single", 1u, 1u, 1u) \
	X(14u, 0u, "qspi_flash_rw/write_read_len255", "single", 1u, 1u, 1u) \
	X(15u, 0u, "qspi_flash_rw/write_read_len256", "single", 1u, 1u, 1u) \
	X(16u, 0u, "qspi_flash_rw/write_read_len4096", "single", 1u, 1u, 1u) \
	X(17u, 0u, "qspi_flash_rw/write_read_len8192", "single", 1u, 1u, 1u) \
	X(18u, 0u, "qspi_flash_stg/mode_222_rejected", "single", 1u, 1u, 1u) \
	X(19u, 0u, "qspi_flash_stg/raw_read_1_1_1_ok", "single", 1u, 1u, 1u) \
	X(20u, 0u, "qspi_flash_stg/raw_read_1_1_4_ok", "single", 1u, 1u, 1u) \
	X(21u, 0u, "qspi_flash_stg/raw_read_1_4_4_ok", "single", 1u, 1u, 1u) \
	X(22u, 0u, "qspi_flash_stg/spi_transceive_notsup", "single", 1u, 1u, 1u) \
	X(23u, 0u, "qspi_flash_stg/stg_cmd_wren_ok", "single", 1u, 1u, 1u) \
	X(24u, 0u, "qspi_flash_stg/stg_read_chunked_over_4096", "single", 1u, 1u, 1u) \
	X(25u, 0u, "qspi_flash_stg/stg_reg_read_len_4097_rejected", "single", 1u, 1u, 1u) \
	X(26u, 0u, "qspi_flash_stg/stg_write_len_4096_accepted", "single", 1u, 1u, 1u) \
	X(27u, 0u, "qspi_flash_stg/stg_write_len_4097_rejected", "single", 1u, 1u, 1u) \
	X(28u, 0u, "qspi_flash_calib/calib_status_expected", "single", 1u, 1u, 1u) \
	X(29u, 0u, "qspi_flash_calib/calib_status_null", "single", 1u, 1u, 1u) \
	X(30u, 0u, "qspi_flash_calib/set_freq_above_max_rejected", "single", 1u, 1u, 1u) \
	X(31u, 0u, "qspi_flash_calib/set_freq_below_min_rejected", "single", 1u, 1u, 1u) \
	X(32u, 0u, "qspi_flash_calib/set_freq_boundary_6m25_accepted", "single", 1u, 1u, 1u) \
	X(33u, 0u, "qspi_flash_calib/set_freq_zero_silent", "single", 1u, 1u, 1u) \
	X(34u, 1u, "spif/device_ready", "single", 1u, 1u, 1u) \
	X(35u, 1u, "spif/cold_reset_state", "single", 1u, 1u, 1u) \
	X(36u, 1u, "spif/bus_pairing", "single", 1u, 1u, 1u) \

#define ITEST_CATALOG_CASE_COUNT 37

/* X(case_id, group, cpu, suite, test, klass, flags, key) */
#define ITEST_CATALOG_CASES(X) \
	X(0x8724be37u, 0u, 1u, "qspi_flash_id", "four_byte_mode_unknown_mfr", "manual", 0x08u, "qspi_flash_id/four_byte_mode_unknown_mfr") \
	X(0x288136f4u, 0u, 1u, "qspi_flash_id", "get_parameters", "manual", 0x08u, "qspi_flash_id/get_parameters") \
	X(0x15f1ad7bu, 0u, 1u, "qspi_flash_id", "jedec_id_cached", "manual", 0x08u, "qspi_flash_id/jedec_id_cached") \
	X(0x3e28b69eu, 0u, 1u, "qspi_flash_id", "jedec_id_match", "manual", 0x08u, "qspi_flash_id/jedec_id_match") \
	X(0x08d8f57bu, 0u, 1u, "qspi_flash_id", "jedec_id_null_arg", "manual", 0x08u, "qspi_flash_id/jedec_id_null_arg") \
	X(0xc27a04afu, 0u, 1u, "qspi_flash_id", "line_width_set", "manual", 0x08u, "qspi_flash_id/line_width_set") \
	X(0x60f02568u, 0u, 1u, "qspi_flash_id", "sfdp_header", "manual", 0x08u, "qspi_flash_id/sfdp_header") \
	X(0x4eef1c57u, 0u, 1u, "qspi_flash_id", "size_runtime", "manual", 0x08u, "qspi_flash_id/size_runtime") \
	X(0xcbfaffbau, 0u, 1u, "qspi_flash_rw", "erase_non_sector_multiple_rejected", "manual", 0x08u, "qspi_flash_rw/erase_non_sector_multiple_rejected") \
	X(0xc15b7a07u, 0u, 1u, "qspi_flash_rw", "erase_sector_all_ff", "manual", 0x08u, "qspi_flash_rw/erase_sector_all_ff") \
	X(0x4a905870u, 0u, 1u, "qspi_flash_rw", "erase_unaligned_addr_rejected", "manual", 0x08u, "qspi_flash_rw/erase_unaligned_addr_rejected") \
	X(0x7c5b8f99u, 0u, 1u, "qspi_flash_rw", "read_past_end_rejected", "manual", 0x08u, "qspi_flash_rw/read_past_end_rejected") \
	X(0xec5a6dc4u, 0u, 1u, "qspi_flash_rw", "write_past_end_rejected", "manual", 0x08u, "qspi_flash_rw/write_past_end_rejected") \
	X(0x938018cau, 0u, 1u, "qspi_flash_rw", "write_read_len1", "manual", 0x08u, "qspi_flash_rw/write_read_len1") \
	X(0x888445e9u, 0u, 1u, "qspi_flash_rw", "write_read_len255", "manual", 0x08u, "qspi_flash_rw/write_read_len255") \
	X(0x85844130u, 0u, 1u, "qspi_flash_rw", "write_read_len256", "manual", 0x08u, "qspi_flash_rw/write_read_len256") \
	X(0xaad908d8u, 0u, 1u, "qspi_flash_rw", "write_read_len4096", "manual", 0x08u, "qspi_flash_rw/write_read_len4096") \
	X(0x7893b177u, 0u, 1u, "qspi_flash_rw", "write_read_len8192", "manual", 0x08u, "qspi_flash_rw/write_read_len8192") \
	X(0x11dffd51u, 0u, 1u, "qspi_flash_stg", "mode_222_rejected", "manual", 0x08u, "qspi_flash_stg/mode_222_rejected") \
	X(0xf4a8e8deu, 0u, 1u, "qspi_flash_stg", "raw_read_1_1_1_ok", "manual", 0x08u, "qspi_flash_stg/raw_read_1_1_1_ok") \
	X(0x515f16ebu, 0u, 1u, "qspi_flash_stg", "raw_read_1_1_4_ok", "manual", 0x08u, "qspi_flash_stg/raw_read_1_1_4_ok") \
	X(0x44cffdd6u, 0u, 1u, "qspi_flash_stg", "raw_read_1_4_4_ok", "manual", 0x08u, "qspi_flash_stg/raw_read_1_4_4_ok") \
	X(0x1eb7566bu, 0u, 1u, "qspi_flash_stg", "spi_transceive_notsup", "manual", 0x08u, "qspi_flash_stg/spi_transceive_notsup") \
	X(0x777ab605u, 0u, 1u, "qspi_flash_stg", "stg_cmd_wren_ok", "manual", 0x08u, "qspi_flash_stg/stg_cmd_wren_ok") \
	X(0xefb43c35u, 0u, 1u, "qspi_flash_stg", "stg_read_chunked_over_4096", "manual", 0x08u, "qspi_flash_stg/stg_read_chunked_over_4096") \
	X(0x89d911ceu, 0u, 1u, "qspi_flash_stg", "stg_reg_read_len_4097_rejected", "manual", 0x08u, "qspi_flash_stg/stg_reg_read_len_4097_rejected") \
	X(0x3f7c185au, 0u, 1u, "qspi_flash_stg", "stg_write_len_4096_accepted", "manual", 0x08u, "qspi_flash_stg/stg_write_len_4096_accepted") \
	X(0x5bae6f74u, 0u, 1u, "qspi_flash_stg", "stg_write_len_4097_rejected", "manual", 0x08u, "qspi_flash_stg/stg_write_len_4097_rejected") \
	X(0x879d2720u, 0u, 1u, "qspi_flash_calib", "calib_status_expected", "manual", 0x08u, "qspi_flash_calib/calib_status_expected") \
	X(0x49695dedu, 0u, 1u, "qspi_flash_calib", "calib_status_null", "manual", 0x08u, "qspi_flash_calib/calib_status_null") \
	X(0xb3b36c58u, 0u, 1u, "qspi_flash_calib", "set_freq_above_max_rejected", "manual", 0x08u, "qspi_flash_calib/set_freq_above_max_rejected") \
	X(0x70060262u, 0u, 1u, "qspi_flash_calib", "set_freq_below_min_rejected", "manual", 0x08u, "qspi_flash_calib/set_freq_below_min_rejected") \
	X(0x77d34eb6u, 0u, 1u, "qspi_flash_calib", "set_freq_boundary_6m25_accepted", "manual", 0x08u, "qspi_flash_calib/set_freq_boundary_6m25_accepted") \
	X(0x2256f2f7u, 0u, 1u, "qspi_flash_calib", "set_freq_zero_silent", "manual", 0x08u, "qspi_flash_calib/set_freq_zero_silent") \
	X(0x7337c0b5u, 1u, 1u, "spif", "device_ready", "safe", 0x08u, "spif/device_ready") \
	X(0x49a6a74bu, 1u, 1u, "spif", "cold_reset_state", "safe", 0x08u, "spif/cold_reset_state") \
	X(0xafd99a6cu, 1u, 1u, "spif", "bus_pairing", "safe", 0x08u, "spif/bus_pairing") \

#define ITEST_CATALOG_OFF_COUNT 5

#define ITEST_CATALOG_OFF(X) \
	X("flash") \
	X("i2cf") \
	X("iopmp") \
	X("rtc") \
	X("spid") \

#endif /* ITEST_CATALOG_H */
