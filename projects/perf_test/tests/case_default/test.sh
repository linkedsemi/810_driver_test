#!/usr/bin/env bash
# perf_test — single case, split by engine:
#   cpu1 runs the OTBN crypto suites (mbedtls OTBN ALT: SHA256/SHA512/SM3 +
#        RSA modexp) and the TRNG throughput items.
#   cpu2 runs the hardware crypto engines (AES/SM4/SHA/SM3) and the DMA and
#        flash (qspi1/qspi2/spif) throughput suites.
# Each core prints its own ztest stream on its own UART (cpu1 = TGT,
# cpu2 = CTRL); the mbox relay/proxy group is gone.
#
# Normal behavior:
#   cpu1: 11/11 PASS + PROJECT EXECUTION SUCCESSFUL（OTBN + TRNG）
#   cpu2: 31/31 PASS + PROJECT EXECUTION SUCCESSFUL（硬件加密 + DMA + flash）
#
# Hardware IO connections:
#   None (all engines/peripherals on-chip).
#
# Usage:
#   ./test.sh          # build only (both cores)
#   ./test.sh -g       # build + auto load/run via GDB
#   ./test.sh -r       # load/run only (agent mode)

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TEST_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

# Set before sourcing test_common.sh: that file applies its own
# ${TARGET_BOARD:-default} fallback, which would otherwise win.
TARGET_BOARD="${TARGET_BOARD:-lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1}"
CONTROLLER_BOARD="${CONTROLLER_BOARD:-lsqsh_evb@2os/lsqsh/cpu2}"

source "${TEST_ROOT}/../../scripts/test_common.sh"

TEST_NAME="case_default"

AUTO_GDB=""
while [ $# -gt 0 ]; do
    case "$1" in
        -g) AUTO_GDB="y"; shift ;;
        -r) AGENT_RUN="y"; shift ;;
        *)  echo "Unknown option: $1"; exit 1 ;;
    esac
done

if [ "${AUTO_GDB}" != "y" ]; then SKIP_LOAD="y"; fi
if [ "${AGENT_RUN}" = "y" ]; then SKIP_LAUNCH_PRINT="y"; RUN_TIMEOUT="0"; fi

TARGET_SRC="${I3C_TEST_ROOT}/cpu1_perf_test"
CONTROLLER_SRC="${I3C_TEST_ROOT}/cpu2_perf_peer"
# cpu1 must not arm dmac2: the DW DMA ISR clears the shared per-channel
# status, which would steal the completion of cpu2's spi4 RX transfer.
TARGET_OVERLAY="$(realpath "${SCRIPT_DIR}/cpu1.overlay")"
CONTROLLER_OVERLAY="$(realpath "${CONTROLLER_SRC}/app.overlay")"

# 0915 matrix case_default: cpu1 executes from XIP flash (real XIP revision),
# cpu2 stays on the standard RAM image.  Per-core Kconfig selects the matrix
# suites (OTBN on cpu1, hardware on cpu2) via the case conf files.
TARGET_CONF="$(realpath "${SCRIPT_DIR}/case.cpu1.conf")"
CONTROLLER_CONF="$(realpath "${SCRIPT_DIR}/case.cpu2.conf")"

TEST_BUILD_DIR="${I3C_TEST_ROOT}/tests/${TEST_NAME}/build"
TARGET_BUILD="${TEST_BUILD_DIR}/target"
CONTROLLER_BUILD="${TEST_BUILD_DIR}/controller"
TARGET_ELF="${TARGET_BUILD}/zephyr/zephyr.elf"
CONTROLLER_BIN="${CONTROLLER_BUILD}/zephyr/zephyr.bin"

# Directory names use cpu1_/cpu2_ rather than the I3C-era target/controller
# vocabulary, so _detect_board cannot infer the role from the name; pass the
# board explicitly (BOARD_OVERRIDE is the documented escape hatch, KNOWN_ISSUES #70).
if [ "${AGENT_RUN}" != "y" ]; then
BOARD_OVERRIDE="${CONTROLLER_BOARD}" build_test "${TEST_NAME}" "${CONTROLLER_SRC}" "${CONTROLLER_OVERLAY}" "${CONTROLLER_CONF}" "${CONTROLLER_BUILD}"
BOARD_OVERRIDE="${TARGET_BOARD}" build_test "${TEST_NAME}" "${TARGET_SRC}" "${TARGET_OVERLAY}" "${TARGET_CONF}" "${TARGET_BUILD}"
echo -e "${COLOR_GREEN}Build OK (both cores):${COLOR_RESET} ${TEST_BUILD_DIR}"
else
if [ ! -f "${TARGET_ELF}" ]; then
BOARD_OVERRIDE="${TARGET_BOARD}" build_test "${TEST_NAME}" "${TARGET_SRC}" "${TARGET_OVERLAY}" "${TARGET_CONF}" "${TARGET_BUILD}"
fi
if [ ! -f "${CONTROLLER_BIN}" ]; then
BOARD_OVERRIDE="${CONTROLLER_BOARD}" build_test "${TEST_NAME}" "${CONTROLLER_SRC}" "${CONTROLLER_OVERLAY}" "${CONTROLLER_CONF}" "${CONTROLLER_BUILD}"
fi
load_and_run "${TEST_NAME}" "${TARGET_ELF}" "${CONTROLLER_BIN}"
fi
