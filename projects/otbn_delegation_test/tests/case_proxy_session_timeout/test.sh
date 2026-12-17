#!/usr/bin/env bash
# OTBN delegation proxy session-timeout test (case_proxy_session_timeout)
#
# What is tested:
#   A proxied OTBN request must fail fast when the serving core's engine is held
#   by a LOCAL long operation, instead of waiting for
#   CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS (120 s). The new
#   CONFIG_LS_OTBN_DELEG_SESSION_TIMEOUT_MS (default 2000 ms; this case pins
#   1000 ms in target.conf) bounds only the delegation server's session acquire;
#   the client's outer reply wait keeps the long dead-peer bound.
#
#   p01 -- cpu1 runs a dedicated holder thread that acquires the local OTBN
#          session and keeps it for P01_HOLD_MS (models a local RSA keygen).
#          cpu2 issues proxied ECDSA signatures and asserts the first busy one
#          fails within BUSY_RETURN_MAX_MS (3000 ms) with
#          MBEDTLS_ERR_PLATFORM_HW_ACCEL_FAILED.
#   p02 -- after cpu1 releases, cpu2 retries the same proxied request and asserts
#          it now succeeds (timeout did not break the channel or the session).
#
# CPU2 (controller, uart5): delegation CLIENT -- real mbox round-trips to cpu1.
# CPU1 (target, uart1):     delegation SERVER -- holds and then releases the
#                           local OTBN session, and verifies a local sign works
#                           after release.
#
# Normal behavior:
#   p01 and p02 PASS on BOTH cores; both cores print PROJECT EXECUTION
#   SUCCESSFUL. The p01 INFO line carries the client's measured return time.
#
# Hardware IO connections:
#   无外部接线（OTBN 代理走共享 SRAM 的 mbox 通道，片内）。
#
# Timing:
#   p01/p02 take ~10-20 s after boot. The p03 soak adds >=20 busy->release rounds
#   (~2-3 s each) with the server cycling for ~85 s, so the whole case is about
#   100-120 s after boot. Use a case timeout >= 150 s (e.g. I3C_CASE_TIMEOUT=180
#   or dbg_run.py --timeout 150) for this case.
#
# Build artifacts:
#   - tests/case_proxy_session_timeout/build/controller/
#   - tests/case_proxy_session_timeout/build/target/
#
# Usage:
#   ./test.sh          # build only
#   ./test.sh -g       # build + auto load/run via GDB
#   ./test.sh -r       # load/run only (agent mode, requires prior build)

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TEST_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
source "${TEST_ROOT}/../../scripts/test_common.sh"

TEST_NAME="case_proxy_session_timeout"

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
# Same proxy-timeout test body on both cores; the role is chosen by Kconfig.
EXTRA_CMAKE_ARGS="-DOTBN_DELEG_PROXY_TIMEOUT=1" build_test "${TEST_NAME}" "${CONTROLLER_SRC}" "${CONTROLLER_OVERLAY}" "${CONTROLLER_CONF}" "${CONTROLLER_BUILD}"
EXTRA_CMAKE_ARGS="-DOTBN_DELEG_PROXY_TIMEOUT=1" build_test "${TEST_NAME}" "${TARGET_SRC}" "${TARGET_OVERLAY}" "${TARGET_CONF}" "${TARGET_BUILD}"

echo -e "${COLOR_GREEN}===== case_proxy_session_timeout built (proxy session budget) =====${COLOR_RESET}"
fi

if [ "${SKIP_LOAD}" != "y" ]; then
    echo ""
    load_and_run "${TEST_NAME}" "${TARGET_ELF}" "${CONTROLLER_BIN}"
fi
