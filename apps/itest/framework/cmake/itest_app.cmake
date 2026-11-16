# SPDX-License-Identifier: Apache-2.0
#
# 声明式测试装配的【通用】CMake 入口 —— 这个文件不认识任何一个测试包、
# 也不知道任何一核的地址。应用相关的常量全部来自：
#
#   <app>/selection.json          唯一选择面（每个逻辑测试一行 enabled）
#   <app>/platform.yaml           核角色/容量上限/平台基线/DTS 守卫/破坏性能力
#   <app>/packs/<包>/suite.yaml   包自己（套件、源码、conf、overlay、预算、peer）
#
# 与生成器（tools/itest_pkg）的分工：CMake 只负责"什么时候跑、产物放哪、
# 两阶段怎么接线"，所有校验与清单都在生成器里。
#
# ---------------------------------------------------------------- 两阶段
#
# Zephyr 在 find_package(Zephyr) 那一刻就定下 DTS 与 Kconfig：
# EXTRA_CONF_FILE / EXTRA_DTC_OVERLAY_FILE 必须是最终值。而
# target_sources() / target_compile_definitions() 只有 app target 建好才生效。
# 所以装配必须切两刀：
#
#   阶段 1  itest_app_configure(<app_root> <cpu>)     find_package 之前
#           跑生成器 -> 校验并落盘两核计划 -> 把包声明的 conf/overlay 接到
#           EXTRA_CONF_FILE / EXTRA_DTC_OVERLAY_FILE
#
#   阶段 2  itest_app_attach()                        app target 之后
#           把包声明的源码/include/宏挂到 app 上，并把唯一的权威 catalog
#           与镜像绑定身份表通过宏交给 C 代码
#
# 两个都是 **macro**，不是 function：生成器落盘的变量必须留在调用者作用域里，
# 否则 app target 那一步读到的是空列表（这正是旧版 itest_manifest.cmake 的
# 第一个阻塞点）。同理 EXTRA_CONF_FILE 不需要 PARENT_SCOPE 才能传出去。
#
# ---------------------------------------------------------------- 用法
#
#   get_filename_component(ITEST_APP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
#   get_filename_component(ITEST_TREE_ROOT "${ITEST_APP_ROOT}/.." ABSOLUTE)
#   include(${ITEST_TREE_ROOT}/framework/cmake/itest_app.cmake)
#   itest_app_configure(${ITEST_APP_ROOT} cpu1 ${APP_PACKS})
#   find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
#   project(...)
#   itest_app_attach()          # 在顶层目录调：包源码与 app 在同一个作用域
#   add_subdirectory(src)
#
# 选择面两种写法：
#   * 第三参数给包 id 列表（推荐）：CMake 是唯一清单，不再有 selection.json；
#   * 不给：退回旧行为，读 <app>/selection.json。
#
# 只校验不构建（不需要 Zephyr）：
#   python3 apps/itest/framework/tools/itest_pkg/cli.py --root <app> --check-all -v
#   python3 apps/itest/framework/tools/itest_pkg/cli.py --selftest

get_filename_component(ITEST_SHARED_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(ITEST_PKG_CLI "${ITEST_SHARED_ROOT}/tools/itest_pkg/cli.py")

if(NOT EXISTS "${ITEST_PKG_CLI}")
    message(FATAL_ERROR "itest_app.cmake: 找不到生成器 ${ITEST_PKG_CLI}")
endif()

find_program(ITEST_PYTHON NAMES python3 python REQUIRED
        DOC "itest 装配生成器用的 Python 解释器（只用标准库）")

# 生成器产物根目录：一次 configure 里所有应用共用，内部再按 <app>/<cpu> 隔离。
# 不能用固定名放在 build/ 下：同一份 build 目录会被 cpu1/cpu2 两次构建共用，
# 固定名会互相覆盖，增量重编时悄悄读到另一核的清单。
set(ITEST_GEN_OUT "${CMAKE_BINARY_DIR}/itest_gen")

# 双核真实登记的交换目录：对核构建写 <cpu>.json，本核构建读。
# 放在 build/<app>/ 下（两核 build 目录的公共父目录），所以重建本核不会
# 顺手把它删掉；登记里带 core_digest，过期（源码/选择/conf 改过）会被
# 生成器直接判 FATAL，不会拿旧登记当权威表。
set(ITEST_PEER_REG_DIR "${CMAKE_BINARY_DIR}/../itest_peer" CACHE PATH
        "itest 双核真实登记交换目录（仅在 ITEST_USE_PEER_REGISTRATION=ON 时使用）")

# 默认**不读**对核构建产物：每核独立构建，对核执行端按 packs.cmake +
# suite.yaml 静态枚举成候选行，运行期由对核清单裁剪。需要构建期严格表
# （没有候选行、list/mask 精确）时显式 -DITEST_USE_PEER_REGISTRATION=ON，
# 并保证两核在同一棵树里先后构建。
option(ITEST_USE_PEER_REGISTRATION
        "Read the peer core's registration.json for a strict catalog (opt-in)"
        OFF)

# ------------------------------------------------------------------ helpers

# 把 app_root/cpu 变成产物目录并 include 计划。macro：变量留在调用者作用域。
macro(_itest_app_load_plan _root _cpu)
    get_filename_component(_itest_root "${_root}" ABSOLUTE)
    get_filename_component(ITEST_APP_ID "${_itest_root}" NAME)
    set(ITEST_APP_ROOT "${_itest_root}")
    set(ITEST_CPU "${_cpu}")
    set(ITEST_PLAN_DIR "${ITEST_GEN_OUT}/${ITEST_APP_ID}/${_cpu}")
    set(ITEST_PLAN_FILE "${ITEST_PLAN_DIR}/plan.cmake")
    if(NOT EXISTS "${ITEST_PLAN_FILE}")
        message(FATAL_ERROR
                "itest_app.cmake: 计划文件不存在 ${ITEST_PLAN_FILE}"
                "（先调 itest_app_configure()）")
    endif()
    include("${ITEST_PLAN_FILE}")
    # 生成头文件是 #include 进去的，构建系统看不见这层依赖：改声明源只会重写
    # 头文件，不会重编读它的 .c。这里给出完整清单，交给下面两个宏挂依赖。
    set(ITEST_GEN_TABLE_JSON "${ITEST_GEN_OUT}/${ITEST_APP_ID}/table.json")
    set(ITEST_GEN_HEADERS
            "${ITEST_GEN_CATALOG_FILE}"
            "${ITEST_GEN_IDENTITY_FILE}")
endmacro()

# 声明源变了就该重新 configure（否则要手工删 build 目录）。
# 必须逐个文件登记：CMAKE_CONFIGURE_DEPENDS 认 mtime，file(GLOB CONFIGURE_DEPENDS)
# 只在"目录里多了/少了一个文件"时才触发，改内容不触发。
#
# 所以两个都要：
#   * GLOB：包声明/conf/overlay 这类“可能新增或删除”的文件；
#   * ITEST_GEN_INPUTS：生成器算出的**真实编译输入**（两核源码 + 包头 + 被 include
#     的工程内头 + 框架 core/common/port + 应用自身源码/conf/overlay）。这一份
#     就决定了“改一核的 .c/.h 也会重新 configure、重写两核装配摘要”。
#   GLOB 的结果也是具体文件列表，所以已有的 conf/overlay 一样会被逐文件登记。
macro(_itest_app_watch_sources _root)
    file(GLOB _itest_declared CONFIGURE_DEPENDS
            "${_root}/packs/*/suite.yaml"
            "${_root}/packs/*/conf/*"
            "${_root}/packs/*/conf/*/*"
            "${_root}/packs/*/overlay/*"
            "${_root}/packs/*/overlay/*/*"
            "${_root}/packs/*/src/*"
            "${_root}/packs/*/src/*/*"
            # 平铺形态：源码与 suite.yaml 同级（cpuN/src/test_<id>/），
            # conf/overlay 仍是子目录（可再按核分一层）。
            "${_root}/cpu1/src/test_*/*"
            "${_root}/cpu1/src/test_*/*/*"
            "${_root}/cpu1/src/test_*/*/*/*"
            "${_root}/cpu2/src/test_*/*"
            "${_root}/cpu2/src/test_*/*/*"
            "${_root}/cpu2/src/test_*/*/*/*"
            "${ITEST_SHARED_ROOT}/tools/itest_pkg/*.py"
            "${ITEST_SHARED_ROOT}/cmake/*.cmake")
    list(APPEND _itest_declared "${_root}/platform.yaml")
    # 选择面可能是旧的 selection.json，也可能是 CMake 侧的 packs.cmake。
    foreach(_itest_sel "${_root}/selection.json" "${_root}/packs.cmake")
        if(EXISTS "${_itest_sel}")
            list(APPEND _itest_declared "${_itest_sel}")
        endif()
    endforeach()
    if(DEFINED ITEST_GEN_INPUTS)
        list(APPEND _itest_declared ${ITEST_GEN_INPUTS})
    endif()
    if(_itest_declared)
        list(REMOVE_DUPLICATES _itest_declared)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                ${_itest_declared})
    endif()
    unset(_itest_declared)
endmacro()

# ---------------------------------------------------------------- 阶段 1

macro(itest_app_configure _root _cpu)
    get_filename_component(_itest_root "${_root}" ABSOLUTE)
    get_filename_component(_itest_app_id "${_itest_root}" NAME)

    message(STATUS "itest configure [${_itest_app_id}/${_cpu}] "
            "root=${_itest_root}")

    # 第三参数起是启用的包 id（两核并集）。给了就以它为准，不给则退回
    # selection.json。包归属仍由各包 suite.yaml 的 core 字段决定。
    set(ITEST_SELECTED_PACKS "")
    # 注意：宏里的 `if(ARGC GREATER N)` 不可靠（CMake 实测 ARGC 能打印成 5，
    # 但条件判为假）——旧写法导致 --packs 从未传给生成器，生成器回退去读
    # packs.cmake 文本，按 <APPID>_PACKS 前缀找变量。目录一改名就静默只剩
    # 单核栏（_dual 全丢）。这里改用 ARGN 的字符串判空，对“未给选择面”
    # 的旧调用（两个参数）同样成立。
    if(NOT "${ARGN}" STREQUAL "")
        string(REPLACE ";" "," ITEST_SELECTED_PACKS "${ARGN}")
    endif()
    set(_itest_sel_args)
    if(ITEST_SELECTED_PACKS)
        set(_itest_sel_args --packs "${ITEST_SELECTED_PACKS}")
    endif()

    # 一次解析整个应用：生成器同时写出 cpu1 / cpu2 两份计划与应用级 case 表，
    # 所以两核构建看到的一定是同一份选择。
    execute_process(
        COMMAND ${ITEST_PYTHON} "${ITEST_PKG_CLI}"
                --root "${_itest_root}"
                --app "${_itest_app_id}"
                --cpu "${_cpu}"
                --out "${ITEST_GEN_OUT}"
                ${_itest_sel_args}
        RESULT_VARIABLE _itest_rc
        OUTPUT_VARIABLE _itest_out
        ERROR_VARIABLE _itest_err)
    string(STRIP "${_itest_out}" _itest_out)
    string(STRIP "${_itest_err}" _itest_err)

    if(NOT _itest_rc EQUAL 0)
        # 失败立即停止：不落半套清单、不继续找 Zephyr、不产出可签名的镜像。
        message(FATAL_ERROR
                "itest 装配校验失败 [${_itest_app_id}/${_cpu}]（rc=${_itest_rc}）：\n"
                "${_itest_out}\n${_itest_err}\n"
                "  只校验不构建：python3 ${ITEST_PKG_CLI} "
                "--root ${_itest_root} --check-all -v")
    endif()
    if(_itest_err)
        message(WARNING "itest_pkg [${_itest_app_id}/${_cpu}]:\n${_itest_err}")
    endif()
    message(STATUS "${_itest_out}")

    _itest_app_load_plan("${_itest_root}" "${_cpu}")

    # 必须在计划加载**之后**：要登记的逐文件清单就是 ITEST_GEN_INPUTS。
    _itest_app_watch_sources("${_itest_root}")

    # 包 conf 排在 prj.conf（平台基线，CONF_FILE）之后：Zephyr 的加载顺序就是
    # CONF_FILE -> EXTRA_CONF_FILE，后者覆盖前者，于是"平台基线 + 包追加"。
    if(ITEST_GEN_CONF)
        list(APPEND EXTRA_CONF_FILE ${ITEST_GEN_CONF})
        message(STATUS "itest conf    [${ITEST_APP_ID}/${_cpu}]: "
                "${ITEST_GEN_CONF}")
    endif()
    if(ITEST_GEN_OVERLAY)
        # 板级 overlay 由 Zephyr 自动加载（DTS_SOURCE）；包 overlay 走
        # EXTRA_DTC_OVERLAY_FILE，最后加载 => 优先级最高，只能"追加"被测
        # 设备/消费者。正式布局（分区/SRAM/IOPMP/MBOX/SHMEM）由生成器的
        # dtsguard 在构建期逐条拒绝。
        list(APPEND EXTRA_DTC_OVERLAY_FILE ${ITEST_GEN_OVERLAY})
        message(STATUS "itest overlay [${ITEST_APP_ID}/${_cpu}]: "
                "${ITEST_GEN_OVERLAY}")
    endif()
endmacro()

# ---------------------------------------------------------------- 阶段 2

# 把本核选中的包挂到 app 上。必须在 find_package(Zephyr) 之后调用。
# 支持 itest_app_attach(<target>)：默认挂 app，个别应用可以另起 target。
macro(itest_app_attach)
    if(NOT DEFINED ITEST_APP_ROOT OR NOT DEFINED ITEST_CPU)
        message(FATAL_ERROR "itest_app_attach(): 先调 itest_app_configure()")
    endif()
    # 宏里 ARGC 不可靠（见 itest_app_configure 的说明）；用 ARGN 判空。
    if(NOT "${ARGN}" STREQUAL "")
        set(_itest_target "${ARGV0}")
    else()
        set(_itest_target app)
    endif()
    if(NOT TARGET ${_itest_target})
        message(FATAL_ERROR
                "itest_app_attach(): target ${_itest_target} 还不存在，调用得太早")
    endif()

    if(ITEST_GEN_SRCS)
        target_sources(${_itest_target} PRIVATE ${ITEST_GEN_SRCS})
    endif()
    if(ITEST_GEN_INCS)
        # app 是 INTERFACE 库：私有 include 只能落到它自己的编译属性上，
        # 用 zephyr_include_directories 保证 Zephyr 的编译单元也看得到。
        zephyr_include_directories(${ITEST_GEN_INCS})
    endif()

    # 用例分类（safe/peer/...）与被动派发标记都在 catalog 的 case 行里，
    # 不再单独注入类名清单：分类只有一份真值源。
    target_compile_definitions(${_itest_target} PRIVATE
            ${ITEST_GEN_DEFS}
            # 镜像身份：开机一行 + `itest list` 表头都会打。两侧镜像只要不是
            # 同一份 selection.json，运行期握手就会判为不匹配。
            "ITEST_IMAGE_ID=\"${ITEST_GEN_IMAGE_ID}\""
            # 逐 case 结果的身份段：case_id = FNV-1a("<app>/<core>/<suite>/<test>")。
            # 两核各自从自己的计划里取，不写死任何应用名。
            "ITEST_APP_ID_STR=\"${ITEST_GEN_APP}\""
            "ITEST_CORE_ID_STR=\"${ITEST_GEN_CPU}\""
            # 两张生成的表：权威 catalog（group/case/端点/协议键，list/run/summary
            # 共用这一份）与镜像绑定身份表。
            "ITEST_CATALOG_FILE=\"${ITEST_GEN_CATALOG_FILE}\""
            "ITEST_PAIR_IDENTITY_FILE=\"${ITEST_GEN_IDENTITY_FILE}\"")
            # 注：绑定身份的数字（pair id / 协议版本 / 选择哈希）不在这里再定义
            # 一遍，它们只在 itest_pair_identity.h 里有一份，避免宏重定义。

    message(STATUS "itest attach  [${ITEST_APP_ID}/${ITEST_CPU}]: "
            "${ITEST_GEN_SUITE_TOTAL} 个套件 / image=${ITEST_GEN_IMAGE_ID}")
endmacro()

# 框架源码直接 #include 生成头：在"加源码的那个目录"里挂 OBJECT_DEPENDS。
# 注意：OBJECT_DEPENDS **只有 Makefile 生成器生效**，Ninja 会忽略它（Zephyr
# 默认就是 Ninja）。所以真正的先后顺序由 itest_app_truth_tables() 里的
# add_dependencies(app itest_truth_tables) 保证；这里保留 OBJECT_DEPENDS
# 是为了换回 Makefile 生成器时不丢依赖。
macro(itest_app_generated_depends)
    if(NOT DEFINED ITEST_GEN_HEADERS)
        message(FATAL_ERROR "itest_app_generated_depends(): 先调 itest_app_configure()")
    endif()
    # 宏里 ARGC 不可靠（见 itest_app_configure 的说明）；用 ARGN 判空。
    if(NOT "${ARGN}" STREQUAL "")
        # 注意：必须是一整个分号串，不能拆成多个参数 —— 拆开就是
        # "set_source_files_properties called with incorrect number of arguments"。
        set_source_files_properties(${ARGN} PROPERTIES
                OBJECT_DEPENDS "${ITEST_GEN_HEADERS}")
    endif()
endmacro()

# ------------------------------------------------------------ 构建期权威表
#
# 权威 catalog（itest_catalog.h / table.json）**不在 configure 阶段写**：
# 它们必须反映实际编译条件（Kconfig / 宏 / 条件编译），而唯一可靠的来源是
# 真实的编译命令。所以规则挂在构建期：把 compile_commands.json 里那条
# 命令原样跑一次 -E，从预处理结果读注册结构体。
#
# 主核的权威表还要包含对核的**真实登记**（对核构建写进 ITEST_PEER_REG_DIR
# 的 registration.json，带 core_digest 戳），所以 app_build.sh 按
# cpu2 -> cpu1 顺序编。对核没包时不需要对核登记。
#
# 必须在“消费生成头的 TU 所在目录”（src/itest）调：`app` target 在那里
# 已经存在（它前面的顶层 CMakeLists 里创建）。
macro(itest_app_truth_tables)
    if(NOT DEFINED ITEST_GEN_CATALOG_FILE OR NOT DEFINED ITEST_CPU)
        message(FATAL_ERROR "itest_app_truth_tables(): 先调 itest_app_configure()")
    endif()
    if(ITEST_CPU STREQUAL "cpu1")
        set(_itest_peer_cpu "cpu2")
    else()
        set(_itest_peer_cpu "cpu1")
    endif()
    set(_itest_peer_reg "${ITEST_PEER_REG_DIR}/${_itest_peer_cpu}.json")
    set(_itest_own_reg "${ITEST_PEER_REG_DIR}/${ITEST_CPU}.json")
    set(_itest_reg_file "${ITEST_GEN_OUT}/${ITEST_APP_ID}/${ITEST_CPU}/registration.json")
    set(_itest_inputs_file
            "${ITEST_GEN_OUT}/${ITEST_APP_ID}/${ITEST_CPU}/compile_inputs.json")
    # 选择面要与 configure 阶段完全一致：README 的两种写法在 --tables 也必须
    # 得到同一份选择，否则权威表会按旧选择重算。
    set(_itest_sel_args)
    if(ITEST_SELECTED_PACKS)
        set(_itest_sel_args --packs "${ITEST_SELECTED_PACKS}")
    endif()
    set(_itest_sel_dep)
    if(EXISTS "${ITEST_APP_ROOT}/selection.json")
        set(_itest_sel_dep "${ITEST_APP_ROOT}/selection.json")
    elseif(EXISTS "${ITEST_APP_ROOT}/packs.cmake")
        set(_itest_sel_dep "${ITEST_APP_ROOT}/packs.cmake")
    endif()
    # 默认静态候选：不创建/不读取交换目录，也不写本核登记。
    set(_itest_peer_args --peer-static)
    if(ITEST_USE_PEER_REGISTRATION)
        file(MAKE_DIRECTORY "${ITEST_PEER_REG_DIR}")
        set(_itest_peer_args
                --peer-registration "${_itest_peer_reg}"
                --registration-out "${_itest_own_reg}")
    endif()
    file(GLOB _itest_truth_deps
            "${ITEST_APP_ROOT}/packs/*/suite.yaml"
            "${ITEST_APP_ROOT}/packs/*/conf/*"
            "${ITEST_APP_ROOT}/packs/*/conf/*/*"
            "${ITEST_APP_ROOT}/packs/*/overlay/*"
            "${ITEST_APP_ROOT}/packs/*/overlay/*/*"
            "${ITEST_APP_ROOT}/cpu1/src/test_*/*"
            "${ITEST_APP_ROOT}/cpu1/src/test_*/*/*"
            "${ITEST_APP_ROOT}/cpu1/src/test_*/*/*/*"
            "${ITEST_APP_ROOT}/cpu2/src/test_*/*"
            "${ITEST_APP_ROOT}/cpu2/src/test_*/*/*"
            "${ITEST_APP_ROOT}/cpu2/src/test_*/*/*/*")

    # 对核登记是**另一份构建**的产物，但它同样是本核权威表的输入（主核的 case 表
    # 要对核那一半的真实登记）。它一变本核就必须重算，否则会拿旧登记当权威表。
    # 只在“已经建过”时登记依赖：干净构建时它还不存在，交给 cli 给出
    # “先建对核”的可读错误，而不是让 ninja 报 "no known rule to make it"。
    set(_itest_peer_dep)
    if(ITEST_USE_PEER_REGISTRATION AND EXISTS "${_itest_peer_reg}")
        set(_itest_peer_dep "${_itest_peer_reg}")
    endif()

    # 共享登记（<cpu>.json）由本规则写、对核读：显式声明成副产物，
    # 增量构建与干净构建的依赖图才一致。Makefile 生成器不支持 build 目录外的
    # BYPRODUCTS，Zephyr 默认 Ninja，所以那里才声明。
    set(_itest_byproducts)
    if(ITEST_USE_PEER_REGISTRATION AND NOT CMAKE_GENERATOR MATCHES "Makefile")
        set(_itest_byproducts "${_itest_own_reg}")
    endif()

    add_custom_command(
            OUTPUT "${ITEST_GEN_CATALOG_FILE}"
                   "${ITEST_GEN_TABLE_JSON}"
                   "${_itest_reg_file}"
                   "${_itest_inputs_file}"
            BYPRODUCTS ${_itest_byproducts}
            COMMAND ${ITEST_PYTHON} "${ITEST_PKG_CLI}"
                    --root "${ITEST_APP_ROOT}"
                    --app "${ITEST_APP_ID}"
                    --cpu "${ITEST_CPU}"
                    --out "${ITEST_GEN_OUT}"
                    ${_itest_sel_args}
                    --tables
                    --compile-db "${CMAKE_BINARY_DIR}/compile_commands.json"
                    ${_itest_peer_args}
            # 预处理需要生成好的头（offsets/version/syscalls），否则 -E 会
            # 在缺头上失败；compile_commands.json 是“同一条命令”的来源。
            #
            # ITEST_GEN_INPUTS = 两核**全部**真实编译输入（含对核的源码/头、
            # 包头、被 include 的公共协议头、框架与应用自身源码）。任一侧的编译
            # 输入变了，两核的装配摘要与权威表都要重算 —— 否则“改了却不重建”
            # 会让两份 ELF 带着不同的内容却报同一个摘要。
            DEPENDS zephyr_generated_headers
                    "${CMAKE_BINARY_DIR}/compile_commands.json"
                    ${_itest_sel_dep}
                    "${ITEST_APP_ROOT}/platform.yaml"
                    "${ITEST_PKG_CLI}"
                    ${ITEST_GEN_INPUTS}
                    ${_itest_truth_deps}
                    ${_itest_peer_dep}
            COMMENT "itest 权威表 [${ITEST_APP_ID}/${ITEST_CPU}]：按真实编译条件重算 catalog"
            VERBATIM)

    # 就算没有 TU 直接消费（次核不 include catalog），也要保证规则在 ALL 里跑。
    add_custom_target(itest_truth_tables ALL
            DEPENDS "${ITEST_GEN_CATALOG_FILE}"
                    "${ITEST_GEN_TABLE_JSON}" "${_itest_reg_file}"
                    "${_itest_inputs_file}")
    # 头文件是 #include 进去的，构建系统看不见这层依赖；OBJECT_DEPENDS 在
    # Ninja 下不生效，所以必须给 `app` 挂 target 级顺序依赖：app 的每个 obj
    # 都会先等这份权威表落盘。不挂就是“编译跑在生成前面”的随机失败。
    if(TARGET app)
        add_dependencies(app itest_truth_tables)
    endif()
    unset(_itest_sel_args)
    unset(_itest_sel_dep)
    unset(_itest_peer_cpu)
    unset(_itest_peer_reg)
    unset(_itest_own_reg)
    unset(_itest_reg_file)
    unset(_itest_inputs_file)
    unset(_itest_truth_deps)
    unset(_itest_peer_dep)
    unset(_itest_byproducts)
endmacro()

# ------------------------------------------------------------ 链接后强校验
#
# 每核：落盘的生成表（itest_catalog.h + table.json + registration.json）与
# 最终 ELF 的 z_ztest_unit_test__* / z_ztest_test_node_* 符号**逐名**比对。
# 缺失 / 多余 / 重复 / 条件不符 / case_id 碰撞都是 FATAL —— 构建在这里
# 停下，app_build.sh 的 `|| exit 1` 因此不会走到签名。
macro(itest_app_verify_elf)
    if(NOT DEFINED ITEST_GEN_CATALOG_FILE)
        message(FATAL_ERROR "itest_app_verify_elf(): 先调 itest_app_configure()")
    endif()
    if(DEFINED BYPRODUCT_KERNEL_ELF_NAME AND NOT "${BYPRODUCT_KERNEL_ELF_NAME}" STREQUAL "")
        set(_itest_elf "${BYPRODUCT_KERNEL_ELF_NAME}")
    else()
        set(_itest_elf "${CMAKE_BINARY_DIR}/zephyr/zephyr.elf")
    endif()
    if(DEFINED ZEPHYR_FINAL_EXECUTABLE)
        set(_itest_final "${ZEPHYR_FINAL_EXECUTABLE}")
    else()
        set(_itest_final "zephyr_final")
    endif()
    set(_itest_nm "nm")
    if(CMAKE_NM)
        set(_itest_nm "${CMAKE_NM}")
    endif()
    set(_itest_reg_file "${ITEST_GEN_OUT}/${ITEST_APP_ID}/${ITEST_CPU}/registration.json")

    add_custom_target(itest_verify_elf ALL
            COMMAND ${ITEST_PYTHON} "${ITEST_PKG_CLI}"
                    --verify
                    --app "${ITEST_APP_ID}"
                    --cpu "${ITEST_CPU}"
                    --out "${ITEST_GEN_OUT}"
                    --elf "${_itest_elf}"
                    --nm "${_itest_nm}"
            DEPENDS "${ITEST_GEN_CATALOG_FILE}" "${ITEST_GEN_TABLE_JSON}"
                    "${_itest_reg_file}"
            COMMENT "itest 链接后校验 [${ITEST_APP_ID}/${ITEST_CPU}]：生成表 vs ELF 符号"
            VERBATIM)
    if(TARGET ${_itest_final})
        add_dependencies(itest_verify_elf ${_itest_final})
    endif()
    set(ITEST_VERIFY_ELF "${_itest_elf}")
    unset(_itest_elf)
    unset(_itest_final)
    unset(_itest_nm)
    unset(_itest_reg_file)
endmacro()

# 本核是否选了某个平台特征（例如 i3c）。应用 glue 用它决定编不编：
#   itest_app_has_feature(i3c)  ->  ITEST_HAS_FEATURE_I3C
macro(itest_app_has_feature _name)
    string(TOUPPER "${_name}" _itest_upper)
    list(FIND ITEST_GEN_FEATURES "${_name}" _itest_idx)
    if(_itest_idx EQUAL -1)
        set(ITEST_HAS_FEATURE_${_itest_upper} FALSE)
    else()
        set(ITEST_HAS_FEATURE_${_itest_upper} TRUE)
    endif()
    unset(_itest_upper)
    unset(_itest_idx)
endmacro()

# ------------------------------------------------------------ 平铺包挂载
#
# itest_pack_sources(<包目录>)
#
# 把平铺形态的包目录（cpuN/src/test_<id>/，源码与 suite.yaml 同级）挂进 app：
#   * <包目录>/*.c                    两核共享
#   * <包目录>/primary/*.c            只编进 primary 核（ITEST_GEN_ROLE）
#   * <包目录>/secondary/*.c          只编进 secondary 核
#   * include 目录 = 包目录 + 本核的按核子目录
#
# 源码清单**不在这里手写**：目录就是清单，suite.yaml 的 sources 负责在生成期
# 校验“目录里每个 .c 都被声明”。两份手写清单（CMake 一份、suite.yaml 一份）
# 一旦不同步，就会出现“声明过但没编进去”的静默漏项 —— 那正是旧集中登记表
# （driver_pack.cmake）要解决的问题，而目录 + glob 把它变成了不可能态。
function(itest_pack_sources _dir)
    if(NOT DEFINED ITEST_GEN_ROLE)
        message(FATAL_ERROR
                "itest_pack_sources(${_dir}): ITEST_GEN_ROLE 未定义，"
                "请先调 itest_app_configure()")
    endif()
    get_filename_component(_itest_pack_dir "${_dir}" ABSOLUTE)
    set(_itest_pack_srcs)
    file(GLOB _itest_pack_shared CONFIGURE_DEPENDS "${_itest_pack_dir}/*.c")
    list(APPEND _itest_pack_srcs ${_itest_pack_shared})
    if(EXISTS "${_itest_pack_dir}/${ITEST_GEN_ROLE}")
        file(GLOB _itest_pack_scoped CONFIGURE_DEPENDS
                "${_itest_pack_dir}/${ITEST_GEN_ROLE}/*.c")
        list(APPEND _itest_pack_srcs ${_itest_pack_scoped})
        zephyr_include_directories("${_itest_pack_dir}/${ITEST_GEN_ROLE}")
    endif()
    if(NOT _itest_pack_srcs)
        message(FATAL_ERROR "itest_pack_sources(${_itest_pack_dir}): 包目录下没有 .c")
    endif()
    target_sources(app PRIVATE ${_itest_pack_srcs})
    zephyr_include_directories("${_itest_pack_dir}")
    message(STATUS "itest pack    [${ITEST_APP_ID}/${ITEST_CPU}]: ${_itest_pack_dir}")
    unset(_itest_pack_dir)
    unset(_itest_pack_srcs)
    unset(_itest_pack_shared)
    unset(_itest_pack_scoped)
endfunction()

# itest_add_pack(<包 id>)
#
# 平铺布局的包装载入口（在 cpuN/src/CMakeLists.txt 里 foreach 调用）：
#   * 本核 src/test_<id>/ 存在     → add_subdirectory（单核包）；
#   * 本核没有、cpu1/src 下有     → 从 cpu1 侧直接挂（双核模板包：core 写了
#     primary + secondary，一份源码两核各编一次）。
#
# 只要看目录，不需要第三份“哪些包是双核”的清单 —— 目录就是归属。两份拷贝
# 才能解决的问题（源码漂移）在这里根本不会出现。
function(itest_add_pack _pack)
    if(NOT DEFINED ITEST_APP_ROOT)
        message(FATAL_ERROR "itest_add_pack(${_pack}): ITEST_APP_ROOT 未定义")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_${_pack}/suite.yaml")
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/test_${_pack}")
    elseif(EXISTS "${ITEST_APP_ROOT}/cpu1/src/test_${_pack}/suite.yaml")
        itest_pack_sources("${ITEST_APP_ROOT}/cpu1/src/test_${_pack}")
    else()
        message(FATAL_ERROR
                "itest_add_pack(${_pack}): 本核 src 与 cpu1/src 下都没有 "
                "test_${_pack}/suite.yaml")
    endif()
endfunction()
