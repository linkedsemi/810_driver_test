#!/usr/bin/env bash
# OTBN ECDSA/SM2 scheme-layer test (cpu1 secure domain, OTBN accelerator)
#
# What is tested:
#   zephyr/soc/linkedsemi/lsqsh/otbn/otbn_ecc_scheme.c on top of
#   otbn_pointops (OTBN firmware) and otbn_bn_mod.c (software big-number):
#   36 ztest items in one suite (`otbn_scheme`):
#     - 4 fixed-nonce signature vectors (P-256/SM2 x ECDSA/SM2), 6 items each:
#       keygen rc / keygen Q / sign rc / sign r,s / roundtrip verify /
#       tampered digest rejected.
#     - 12 NTZ verify vectors: 6 accepted signatures and 6 cross-scheme
#       signatures that must be rejected (3 reference runs x 4 entries).
#
# CPU1 (target role, TGT token):
#   - single-core project; no peer core; main() drives every suite itself.
#
# Normal behavior:
#   36 items START -> PASS, "PROJECT EXECUTION SUCCESSFUL".
#
# Abnormal behavior:
#   A failing item prints FAIL plus the zassert reason (result code, first
#   mismatching byte, or verify verdict).  OTBN hangs show up as
#   ls_otbn_cmd / wait-idle timeouts (LOG_ERR) instead of item results.
#
# Feedback:
#   cpu1 uart1 (COM16/17, CH342); banner 'CPU1 OTBN SCHEME' -> TGT.
#
# Hardware IO connections:
#   None (OTBN is an on-chip coprocessor; no external wiring).
#
# Build artifacts:
#   - tests/case_default/build/zephyr/zephyr.elf
#
# Usage:
#   ./test.sh          # build only, print launch.json snippet
#   ./test.sh -g       # build + auto load/run via GDB
#   ./test.sh -r       # load/run only (agent mode, requires prior build)

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TEST_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
source "${TEST_ROOT}/../../scripts/test_common.sh"

TEST_NAME="case_default"

# Parse options: -g enables automatic GDB load/run.
AUTO_GDB=""
while [ $# -gt 0 ]; do
    case "$1" in
        -g)
            AUTO_GDB="y"
            shift
            ;;
        -r)
            AGENT_RUN="y"
            shift
            ;;
        *)
            echo -e "${COLOR_YELLOW}Unknown option: $1${COLOR_RESET}"
            echo "Usage: $0 [-g] [-r]"
            exit 1
            ;;
    esac
done

if [ "${AUTO_GDB}" != "y" ]; then
    SKIP_LOAD="y"
fi

if [ "${AGENT_RUN}" = "y" ]; then
    SKIP_LAUNCH_PRINT="y"
    # 36 items, each recomputing its own OTBN point operations.
    RUN_TIMEOUT="${RUN_TIMEOUT:-180}"
fi

TARGET_SRC="${I3C_TEST_ROOT}/cpu1_otbn_scheme_test"
TARGET_OVERLAY="$(realpath "${TARGET_SRC}/app.overlay")"

# Same build dir as tests/run_test.py (AcquireSpec.build_subdir="").
TEST_BUILD_DIR="${I3C_TEST_ROOT}/tests/${TEST_NAME}/build"
TARGET_ELF="${TEST_BUILD_DIR}/zephyr/zephyr.elf"

if [ "${AGENT_RUN}" != "y" ]; then
# 1. Build target image first.
build_single_test "${TEST_NAME}" "${TARGET_SRC}" "${TARGET_OVERLAY}" "" "${TEST_BUILD_DIR}"
fi

if [ "${AGENT_RUN}" != "y" ]; then
# 2. Print test summary after build so it is not buried in build logs.
echo ""
echo -e "${COLOR_GREEN}================================================================================${COLOR_RESET}"
echo ""
echo -e "${COLOR_YELLOW}Test: ${TEST_NAME}${COLOR_RESET}"
echo ""
echo -e "${COLOR_YELLOW}What: OTBN scheme 层：4 组签名向量（keygen/sign/verify/tamper）+ 12 条 NTZ 验证向量（6 正例 + 6 跨方案反例），共 36 项。${COLOR_RESET}"
echo ""
echo -e "${COLOR_YELLOW}Normal: 36 项全部 PASS + PROJECT EXECUTION SUCCESSFUL。${COLOR_RESET}"
echo ""
echo -e "${COLOR_YELLOW}Abnormal: FAIL token + zassert reason（rc / 首个不一致字节 / verify verdict）。${COLOR_RESET}"
echo ""
echo -e "${COLOR_YELLOW}Feedback: cpu1 uart1（COM16/17，CH342）；banner 'CPU1 OTBN SCHEME' → TGT。${COLOR_RESET}"
echo ""
echo -e "${COLOR_YELLOW}IO: 无外部接线（片内协处理器）。${COLOR_RESET}"
echo ""
echo -e "${COLOR_GREEN}Build OK:${COLOR_RESET}"
echo "  ${TEST_BUILD_DIR}"
echo ""
echo -e "${COLOR_GREEN}================================================================================${COLOR_RESET}"
echo ""

fi

if [ "${AGENT_RUN}" != "y" ]; then
# 3. Print launch.json snippet for manual copy-paste.
print_launch_json_single "${TEST_NAME}" "${TARGET_ELF}"
fi

# 4. Optionally load into RAM and run.
if [ "${SKIP_LOAD}" != "y" ]; then
    echo ""
    load_and_run_single "${TEST_NAME}" "${TARGET_ELF}"
fi

if [ "${AGENT_RUN}" != "y" ]; then
# 5. Hint when GDB load is skipped.
if [ "${AUTO_GDB}" != "y" ]; then
    echo ""
    echo -e "${COLOR_YELLOW}Hint:${COLOR_RESET} run with ${COLOR_GREEN}-g${COLOR_RESET} to automatically load and run via GDB."
    echo -e "  ${COLOR_CYAN}$0 -g${COLOR_RESET}"
    echo ""
fi
fi
