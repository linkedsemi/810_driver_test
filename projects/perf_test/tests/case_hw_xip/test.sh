#!/usr/bin/env bash
# perf_test 0915 matrix: hardware engine, XIP execution, single core.
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TEST_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
source "${TEST_ROOT}/../../scripts/test_common.sh"

TEST_NAME="case_hw_xip"
SRC="${I3C_TEST_ROOT}/cpu1_perf_test"
OVERLAY="$(realpath "${SRC}/app.overlay")"
CONF="$(realpath "${SCRIPT_DIR}/case.conf")"
BUILD="${I3C_TEST_ROOT}/tests/${TEST_NAME}/build"

SINGLE_BOARD="lsqsh_evb@1os_xip/lsqsh/cpu1"
build_single_test "${TEST_NAME}" "${SRC}" "${OVERLAY}" "${CONF}" "${BUILD}"
echo -e "${COLOR_GREEN}Build OK:${COLOR_RESET} ${BUILD}"
