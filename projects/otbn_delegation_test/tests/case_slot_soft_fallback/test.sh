#!/usr/bin/env bash
# OTBN delegation -- thread lock + callback takeover / hardware path
# (case_slot_soft_fallback)
#
# What is tested:
#   - p01_thread_lock_nesting (server): ls_otbn_thread_lock() holds one extra
#     level of the recursive otbn_lock; a multi-acquire local OTBN sign and
#     explicit inner session acquire/release pairs succeed on top of it, and
#     the plain non-reentrant session contract is unchanged after unlock.
#   - p02_thread_lock_waits (server): while the thread lock is held, another
#     thread's ls_otbn_session_acquire() keeps waiting on the mutex with its
#     own timeout (not refused immediately) and acquires after the unlock.
#   - p03_slot_soft_fallback (both): the server registers the shared sign
#     callback. While the server's local thread holds the OTBN, the handler
#     calls the callback directly (no OTBN thread lock wait) with the same
#     mbedtls_ecdsa_sign arguments. cpu2 asserts the callback's marker r/s
#     and immediate reply for both OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT and
#     ..._RNG; cpu1 asserts the callback saw both ops on slot 0.
#   - p04_thread_lock_serializes (server): two threads contending for the
#     thread lock hold it in non-overlapping intervals.
#   - p05_ecdsa_soft_callbacks (both): server registers genkey/sign/verify
#     callbacks while holding OTBN; client asserts marker results for
#     plain/RNG genkey and sign plus verify ok/bad/custom/backend.
#   - p06_callback_takeover_and_hw_path (server): OTBN free with all callbacks
#     registered calls the callbacks for all 7 ECDSA/slot ops (all marker
#     results, 7 callback calls); after unregister the same 7 ops run the
#     hardware path with 0 callback calls, and a held OTBN returns
#     LS_OTBN_ERR_TIMEOUT at the default lock timeout.
#
# CPU2 (controller, uart5): delegation CLIENT -- real mbox round-trips to cpu1.
# CPU1 (target, uart1):     delegation SERVER -- thread lock tests + callbacks.
#
# Normal behavior:
#   p01/p02/p04/p06 PASS on cpu1 (cpu2 SKIP); p03/p05 PASS on BOTH cores; both
#   print PROJECT EXECUTION SUCCESSFUL. Case duration is about 20-25 s after
#   boot.
#
# Hardware IO connections:
#   无外部接线（OTBN 代理走共享 SRAM 的 mbox 通道，片内）。
#
# Build artifacts:
#   - tests/case_slot_soft_fallback/build/controller/
#   - tests/case_slot_soft_fallback/build/target/
#
# Usage:
#   ./test.sh          # build only
#   ./test.sh -g       # build + auto load/run via GDB
#   ./test.sh -r       # load/run only (agent mode, requires prior build)

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TEST_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
source "${TEST_ROOT}/../../scripts/test_common.sh"

TEST_NAME="case_slot_soft_fallback"

AUTO_GDB=""
while [ $# -gt 0 ]; do
    case "$1" in
        -g) AUTO_GDB="y"; shift ;;
        -r) AGENT_RUN="y"; shift ;;
        *)  echo "Unknown option: $1"; exit 1 ;;
    esac
done

if [ "${AUTO_GDB}" != "y" ] && [ "${AGENT_RUN}" != "y" ]; then SKIP_LOAD="y"; fi
if [ "${AGENT_RUN}" = "y" ]; then SKIP_LAUNCH_PRINT="y"; RUN_TIMEOUT="0"; fi

# controller = cpu2 = delegation CLIENT ; target = cpu1 = delegation SERVER
CONTROLLER_SRC="${I3C_TEST_ROOT}/cpu2_controller_otbn_delegation_test"
TARGET_SRC="${I3C_TEST_ROOT}/cpu1_target_otbn_delegation_test"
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
EXTRA_CMAKE_ARGS="-DOTBN_DELEG_SLOT_SOFT=1" build_test "${TEST_NAME}" "${CONTROLLER_SRC}" "${CONTROLLER_OVERLAY}" "${CONTROLLER_CONF}" "${CONTROLLER_BUILD}"
EXTRA_CMAKE_ARGS="-DOTBN_DELEG_SLOT_SOFT=1" build_test "${TEST_NAME}" "${TARGET_SRC}" "${TARGET_OVERLAY}" "${TARGET_CONF}" "${TARGET_BUILD}"

echo -e "${COLOR_GREEN}===== case_slot_soft_fallback built (thread lock + callbacks) =====${COLOR_RESET}"
fi

if [ "${SKIP_LOAD}" != "y" ]; then
    echo ""
    load_and_run "${TEST_NAME}" "${TARGET_ELF}" "${CONTROLLER_BIN}"
fi
