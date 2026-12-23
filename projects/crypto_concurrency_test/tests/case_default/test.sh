#!/usr/bin/env bash
# Crypto concurrency dual-core test (case_default)
#
# CPU1 (target, uart1): OTBN hash/ECC/RSA/pointops/scheme + hardware AES/SM4
#                       + ECC keygen(TRNG). Items:
#   - otbn_session_concurrent: 3 threads random OTBN operations (session /
#     firmware-switch contention), 15 s.
#   - same_engine_conflict_concurrent: 3 threads execute the SAME random
#     crypto interface with identical inputs under a per-round barrier, 15 s.
# CPU2 (controller, uart5): hardware SHA224/256/384/512 + SM3 ALT. Runs the
#   same_engine_conflict_concurrent item (hardware hash concurrent conflict);
#   otbn_session_concurrent is a structural SKIP on this core (no OTBN).
#
# Normal: both cores PASS both same-name items + PROJECT EXECUTION SUCCESSFUL.
# Abnormal: FAIL - <item> with op/stage, detail (byte index or return code).
#
# Feedback: cpu1 uart1 + cpu2 uart5, banner CPU1/CPU2 CRYPTO CONC.
# Hardware IO: none (on-chip crypto/OTBN; no external wiring).
#
# Usage: ./test.sh | ./test.sh -g | ./test.sh -r

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TEST_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
source "${TEST_ROOT}/../../scripts/test_common.sh"

TEST_NAME="case_default"

AUTO_GDB=""
while [ $# -gt 0 ]; do
    case "$1" in
        -g) AUTO_GDB="y"; shift ;;
        -r) AGENT_RUN="y"; shift ;;
        *) echo "Unknown option: $1"; exit 1 ;;
    esac
done

if [ "${AUTO_GDB}" != "y" ] && [ "${AGENT_RUN}" != "y" ]; then SKIP_LOAD="y"; fi
if [ "${AGENT_RUN}" = "y" ]; then SKIP_LAUNCH_PRINT="y"; RUN_TIMEOUT="0"; fi

CONTROLLER_SRC="${I3C_TEST_ROOT}/cpu2_controller_crypto_concurrency_test"
TARGET_SRC="${I3C_TEST_ROOT}/cpu1_target_crypto_concurrency_test"
CONTROLLER_OVERLAY="$(realpath "${SCRIPT_DIR}/controller.overlay")"
TARGET_OVERLAY="$(realpath "${SCRIPT_DIR}/target.overlay")"
CONTROLLER_CONF="$(realpath "${SCRIPT_DIR}/controller.conf")"
TARGET_CONF="$(realpath "${SCRIPT_DIR}/target.conf")"

TEST_BUILD_DIR="${I3C_TEST_ROOT}/tests/${TEST_NAME}/build"
CONTROLLER_BUILD="${TEST_BUILD_DIR}/controller"
TARGET_BUILD="${TEST_BUILD_DIR}/target"
TARGET_ELF="${TARGET_BUILD}/zephyr/zephyr.elf"
CONTROLLER_ELF="${CONTROLLER_BUILD}/zephyr/zephyr.elf"
CONTROLLER_BIN="${CONTROLLER_BUILD}/zephyr/zephyr.bin"

if [ "${AGENT_RUN}" != "y" ]; then
    build_test "${TEST_NAME}" "${CONTROLLER_SRC}" "${CONTROLLER_OVERLAY}" "${CONTROLLER_CONF}" "${CONTROLLER_BUILD}"
    build_test "${TEST_NAME}" "${TARGET_SRC}" "${TARGET_OVERLAY}" "${TARGET_CONF}" "${TARGET_BUILD}"
    echo "Build OK: ${CONTROLLER_BUILD} / ${TARGET_BUILD}"
    print_launch_json "${TEST_NAME}" "${TARGET_ELF}" "${CONTROLLER_BIN}"
fi

if [ "${SKIP_LOAD}" != "y" ]; then
    echo ""
    load_and_run "${TEST_NAME}" "${TARGET_ELF}" "${CONTROLLER_BIN}"
fi
