#!/usr/bin/env bash
# perf_test 0915 matrix: hardware engine, XIP execution, single core.
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TEST_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
source "${TEST_ROOT}/../../scripts/test_common.sh"

TEST_NAME="case_hw_xip"
SRC="${I3C_TEST_ROOT}/cpu1"
OVERLAY="$(realpath "${SRC}/app.overlay")"
CONF="$(realpath "${SCRIPT_DIR}/case.conf")"
BUILD="${I3C_TEST_ROOT}/tests/${TEST_NAME}/build"

SINGLE_BOARD="ls1028_evb@ram/lsqsh/cpu1"
# LS1028 真 XIP：由本 case 的 xip.overlay 定义 flash_xip_partition(0x8010100)
EXTRA_CMAKE_ARGS="${EXTRA_CMAKE_ARGS:-} -DEXTRA_DTC_OVERLAY_FILE=$(realpath "${SCRIPT_DIR}/xip.overlay")"
build_single_test "${TEST_NAME}" "${SRC}" "${OVERLAY}" "${CONF}" "${BUILD}"
echo -e "${COLOR_GREEN}Build OK:${COLOR_RESET} ${BUILD}"
