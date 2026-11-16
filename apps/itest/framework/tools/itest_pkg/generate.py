# SPDX-License-Identifier: Apache-2.0
"""itest_pkg.generate —— 把双核装配计划落成构建期产物。

产物目录按 (应用, 核) 隔离，另有一份应用级目录：

``<out>/<app>/cpu1/``
    ``plan.cmake``             CMake 变量（两阶段共用）
    ``itest_pair_identity.h``  双核绑定身份与选择哈希（运行期闸门）
    ``manifest.json``          本核实际编译表（可读、可 diff、可归档）
``<out>/<app>/cpu2/``          同上（cpu2 没有测试包时是一份最小服务计划）
``<out>/<app>/itest_catalog.h`` 唯一权威 catalog：group / case / 关闭名
``<out>/<app>/summary.json``   统一装配摘要（两核 + 选择面 + 预算）

写入是**内容稳定**的：内容没变就不碰文件（mtime 不变，ninja 不会以为声明变了
而重编整个应用）。改变内容时是**原子替换**（同目录临时文件 + ``os.replace``）：
这些头/清单同时被编译器、``--verify`` 与对核构建读，半截写入会被当成完整内容。
目录里不允许手改：文件名固定，重建按内容覆盖。
"""

import hashlib
import json
import os
import re
import shutil
import subprocess
import tempfile

from . import registration

# 注意：banner 会写进 C 头文件的块注释，里面绝不能出现 "*/" 这种序列
# （"packs/*/suite.yaml" 就是一次真实的教训：它把注释提前闭合，编译器
# 把后面的中文字节当代码报 stray '\343'）。
HEADER_BANNER = "/* 由 apps/itest/framework/tools/itest_pkg 生成，勿手改" \
                "（改 selection.json / packs/<包>/suite.yaml / platform.yaml）。 */\n"


def fnv1a32(text):
    """FNV-1a 32 位哈希（与 model / C 侧同一算法）。

    两侧镜像各自把同一个字符串算成同一个数，比起把字符串塞进共享内存省事，
    也不会改变 32 字节握手块的大小。
    """
    if text is None or text == "":
        return 0
    h = 0x811C9DC5
    for byte in text.encode("utf-8"):
        h ^= byte
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


# ------------------------------------------------------------ CMake 字面量
#
# 生成器写的是**代码**，而 CMake 的 quoted argument 有自己一套转义：
#
#     \\ -> \      \" -> "      \$ -> $     \; -> ;
#     \n / \r / \t -> 对应控制字符
#
# 不转义有四个真实后果：
#   * 字符串里出现 `"` 直接把 set(...) 拆断（语法错误，甚至注入）；
#   * `;` 在引号里**仍然是列表分隔符** —— 一个含分号的串会变成两个元素，
#     于是 target_sources 去编一个不存在的文件；
#   * `${...}` 会被当成变量引用展开（defines 里的 `$` 尤其危险）；
#   * 反斜杠会被吃掉（Windows 路径、正则转义）。
#
# 这里统一按上表转义，并给出反向解码器 + 真 CMake 双重 round-trip 验证
# （见 roundtrip_problems）：写进 plan.cmake 的字符串必须能原样读回。

_CM_ESCAPES = (
    ("\\", "\\\\"),
    ('"', '\\"'),
    ("$", "\\$"),
    (";", "\\;"),
    ("\n", "\\n"),
    ("\r", "\\r"),
    ("\t", "\\t"),
)

_CM_DECODE = {
    "\\": "\\", '"': '"', "$": "$", ";": ";",
    "n": "\n", "r": "\r", "t": "\t",
}


def cmake_quote(text):
    """把一个任意 Python 字符串写成 CMake quoted argument 的**内容**。"""
    out = str(text if text is not None else "")
    for raw, esc in _CM_ESCAPES:
        out = out.replace(raw, esc)
    return out


def cmake_unquote(text):
    """``cmake_quote`` 的逆：按 CMake quoted argument 的规则解码。

    只接受生成器自己会产出的转义；碰到未知转义直接报错 —— 宁可自测失败，
    也不要静默地把行读成另一个字符串。
    """
    out = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch != "\\":
            out.append(ch)
            i += 1
            continue
        if i + 1 >= n:
            raise ValueError("CMake 字面量以孤立反斜杠结尾：%r" % text)
        nxt = text[i + 1]
        if nxt not in _CM_DECODE:
            raise ValueError("未支持的 CMake 转义 \\%s：%r" % (nxt, text))
        out.append(_CM_DECODE[nxt])
        i += 2
    return "".join(out)


def _cmake_list(name, items):
    """写一个 CMake list 变量（每项一条 quoted argument）。

    **清单项不允许为空串**：CMake 旧策略（CMP0007 未设）下 ``list(LENGTH)``
    会吞掉空元素，而 ``foreach(IN LISTS)`` 不会 —— 两边口径不一致，写进去
    就是个只有到构建期才发疯的坑。声明里的空串本来就是错的，生成期直接报。
    """
    items = ["%s" % item for item in items]
    for item in items:
        if item == "":
            raise ValueError("CMake list %s 里不能有空串项" % name)
    if not items:
        # 空串在 CMake 里就是空 list（LENGTH 0），与“一项空字符串”不同：
        # 后者要写成 set(X "" "")。声明里的空列表就是前者。
        return "set(%s \"\")\n" % name
    body = "".join('    "%s"\n' % cmake_quote(item) for item in items)
    return "set(%s\n%s)\n" % (name, body)


def _cmake_scalar(name, value):
    return 'set(%s "%s")\n' % (name, cmake_quote(value))


def _find_cmake():
    """找一份可用的 cmake：CMAKE 环境变量 > PATH > 已知本地安装。"""
    cands = [os.environ.get("CMAKE"), "cmake", "cmake3",
             "/root/cmake-3.21.1-linux-x86_64/bin/cmake"]
    for cand in cands:
        if not cand:
            continue
        path = cand if os.path.isabs(cand) else shutil.which(cand)
        if path and os.path.isfile(path) and os.access(path, os.X_OK):
            return path
    return None


def roundtrip_problems(samples, workdir):
    """CMake 标量/list 序列化的 round-trip 自测（返回问题列表，空 = 通过）。

    两层证据，缺一不可：
      1. Python 层：``cmake_unquote(cmake_quote(s)) == s`` 逐字节相等；
      2. 真 CMake 层（环境里有 cmake 时）：把同一批串写成一份 ``set(VAR
         "..." ...)``，让 CMake **自己**解析，再用 ``list(GET)`` /
         ``string(HEX)`` 读回来比对。这一层才能证明我们的转义表与 CMake
         的语义一致，而不是两边各自“自己说了算”。

    ``string(HEX)`` 需要 CMake >= 3.18；环境不满足时只跑第一层。

    list 层只接受**非空**样串：CMake 旧策略下 ``list()`` 会吞掉空元素（见
    ``_cmake_list``），空串的往返由标量层 ``set(VAR "")`` 覆盖。
    """
    problems = []
    for s in samples:
        try:
            if cmake_unquote(cmake_quote(s)) != s:
                problems.append("Python 解码与原文不一致：%r" % s)
        except ValueError as exc:
            problems.append("Python 解码失败：%s" % exc)
    samples = [s for s in samples if s != ""]

    cmake = _find_cmake()
    if cmake is None:
        return problems
    script = os.path.join(workdir, "rt.cmake")
    out = os.path.join(workdir, "rt.out").replace("\\", "/")
    body = ["# 由 itest_pkg 自测生成：CMake round-trip 验证。\n",
            "set(ITEST_RT_ITEMS\n"]
    for s in samples:
        body.append('    "%s"\n' % cmake_quote(s))
    body += [")\n",
             "list(LENGTH ITEST_RT_ITEMS __n)\n",
             'file(WRITE "%s" "count=${__n}\\n")\n' % out,
             "foreach(__item IN LISTS ITEST_RT_ITEMS)\n",
             '    string(HEX "${__item}" __hex)\n',
             '    file(APPEND "%s" "${__hex}\\n")\n' % out,
             "endforeach()\n"]
    write_if_changed(script, "".join(body))
    proc = subprocess.run([cmake, "-P", script], capture_output=True,
                          text=True)
    if proc.returncode != 0:
        return problems + ["cmake 解析失败（rc=%d）：%s" % (
            proc.returncode, (proc.stderr or proc.stdout or "").strip()[:400])]
    try:
        with open(out, "r", encoding="utf-8") as fh:
            lines = fh.read().splitlines()
    except OSError as exc:
        return problems + ["cmake round-trip 没有输出：%s" % exc]
    if not lines:
        return problems + ["cmake round-trip 输出为空"]
    if lines[0] != "count=%d" % len(samples):
        problems.append("cmake list 长度不一致：%r != %d"
                        % (lines[0], len(samples)))
    got = []
    for line in lines[1:]:
        try:
            got.append(bytes.fromhex(line.strip()).decode("utf-8"))
        except ValueError as exc:
            problems.append("cmake 输出不是 hex：%r（%s）" % (line, exc))
            return problems
    if got != list(samples):
        for i, (a, b) in enumerate(zip(got, samples)):
            if a != b:
                problems.append("第 %d 项 CMake 读回不一致：%r != %r" % (i, a, b))
        if len(got) != len(samples):
            problems.append("CMake 读回项数 %d != %d"
                            % (len(got), len(samples)))
    return problems


def write_if_changed(path, text):
    """内容不变就不写 —— 保住 mtime，避免无意义的重编/重配置。

    写入本身是**原子**的：先写同目录临时文件，再 ``os.replace``。这些产物的
    读者不只一个：编译器 include 权威 catalog、``--verify`` 读落盘的表、
    对核构建读共享目录里的 registration.json。非原子写入（open('w') 先截断）
    一旦卡在中间被 SIGINT/SIGKILL 打断，就留下一份“看起来完整”的半截表，
    下游会把它当成本次结果继续用。
    """
    try:
        with open(path, "r", encoding="utf-8") as fh:
            if fh.read() == text:
                return False
    except OSError:
        pass
    directory = os.path.dirname(path) or "."
    os.makedirs(directory, exist_ok=True)
    # 临时文件必须与目标同目录（跨盘 rename 不是原子的）。
    handle, tmp = tempfile.mkstemp(prefix=".itest-tmp-", dir=directory)
    try:
        with os.fdopen(handle, "w", encoding="utf-8") as fh:
            fh.write(text)
            fh.flush()
            os.fsync(fh.fileno())
        # mkstemp 建的是 0600；产物要给同一构建树里的其他工具/用户读。
        os.chmod(tmp, 0o644)
        os.replace(tmp, path)
    except BaseException:
        try:
            os.remove(tmp)
        except OSError:
            pass
        raise
    return True


def core_dir(out_root, app_id, cpu):
    return os.path.join(out_root, app_id, cpu)


def app_dir(out_root, app_id):
    return os.path.join(out_root, app_id)


def write_plan_cmake(plan, outdir, artifacts):
    path = os.path.join(outdir, "plan.cmake")
    lines = [
        "# 由 apps/itest/framework/tools/itest_pkg 生成，勿手改。\n",
        # 字符串一律过 cmake_quote：路径/应用名/身份串都可能带 `"` `$` `;`。
        _cmake_scalar("ITEST_GEN_APP", plan["app"]),
        _cmake_scalar("ITEST_GEN_CPU", plan["cpu"]),
        _cmake_scalar("ITEST_GEN_ROLE", plan["role"]),
        _cmake_scalar("ITEST_GEN_IMAGE_ID", plan["image_id"]),
        "set(ITEST_GEN_SELECTION_HASH %du)\n" % plan["selection_hash"],
        "set(ITEST_GEN_ASSEMBLY_DIGEST %du)\n" % (plan.get("assembly_digest") or 0),
        _cmake_scalar("ITEST_GEN_DIR", outdir),
        _cmake_scalar("ITEST_GEN_CATALOG_FILE", artifacts["catalog"]),
        _cmake_scalar("ITEST_GEN_IDENTITY_FILE", artifacts["identity"]),
        _cmake_scalar("ITEST_GEN_MANIFEST", artifacts["manifest"]),
        _cmake_list("ITEST_GEN_CONF", plan["confs"]),
        _cmake_list("ITEST_GEN_OVERLAY", plan["overlays"]),
        _cmake_list("ITEST_GEN_SRCS", plan["srcs"]),
        _cmake_list("ITEST_GEN_INCS", plan["incs"]),
        _cmake_list("ITEST_GEN_DEFS", plan["defs"]),
        _cmake_list("ITEST_GEN_FEATURES", plan["features"]),
        _cmake_list("ITEST_GEN_PACK_IDS", [p["id"] for p in plan["packs"]]),
        _cmake_scalar("ITEST_GEN_DISPATCH_GROUP", plan["dispatch_group"]),
        "set(ITEST_GEN_PEER_EXPECT_COUNT %d)\n" % len(plan["peer_expect"]),
        "set(ITEST_GEN_SUITE_TOTAL %d)\n" % sum(len(p["suites"]) for p in plan["packs"]),
    ]
    # 真实编译输入（两核并集）：CMake 用它挂 CMAKE_CONFIGURE_DEPENDS 与
    # add_custom_command(DEPENDS)。这是“改一核的源码/头也会触发另一核重装配”
    # 的唯一依据 —— 不能再只依赖本核源码与手写头清单。
    lines.append(_cmake_list("ITEST_GEN_INPUTS", plan.get("input_abs") or []))
    pair = plan["pair"] or {}
    peer = plan["peer_pair"] or {}
    lines += [
        _cmake_scalar("ITEST_GEN_PAIR_ID", pair.get("id", "")),
        _cmake_scalar("ITEST_GEN_PAIR_PROTOCOL", pair.get("protocol", "")),
        "set(ITEST_GEN_PAIR_VERSION %d)\n" % int(pair.get("version", 0) or 0),
        _cmake_scalar("ITEST_GEN_PAIR_ROLE", pair.get("role", "")),
        "set(ITEST_GEN_PAIR_ID_HASH %d)\n" % fnv1a32(pair.get("id")),
        _cmake_scalar("ITEST_GEN_PEER_PAIR_ID", peer.get("id", "")),
        "set(ITEST_GEN_PEER_PAIR_VERSION %d)\n" % int(peer.get("version", 0) or 0),
        _cmake_scalar("ITEST_GEN_PEER_PAIR_ROLE", peer.get("role", "")),
    ]
    write_if_changed(path, "".join(lines))
    return path


def write_identity_header(plan, outdir):
    """双核绑定身份：本镜像的，以及对核应该是什么。

    三个 32 位字正好填满 struct itest_peer_shm 里原来的 reserved[3]
    （pair_id / pair_ver / selection_hash），共享内存布局一点没变。
    selection_hash 覆盖整份 selection.json，两侧镜像只要不是同一份选择就会
    被判为不匹配 —— 这取代了原先"插槽名哈希"的作用。
    """
    pair = plan["pair"] or {}
    peer = plan["peer_pair"] or {}
    digest = plan.get("assembly_digest", 0) or 0
    inputs = plan.get("input_abs") or []
    path = os.path.join(outdir, "itest_pair_identity.h")
    lines = [HEADER_BANNER,
             "/* %s\n"
             " *   pair      : %s / %s / v%d (%s)\n"
             " *   peer      : %s / %s / v%d (%s)\n"
             " *   selection : 0x%08x\n"
             " *   assembly  : 0x%08x（%d 个真实编译输入：两核源码 + 包头 +\n"
             " *               被 include 的工程内头 + 框架代码 + 选择/平台/conf/overlay）\n"
             " */\n"
             % (plan["image_id"],
                pair.get("id", "-") or "-", pair.get("protocol", "-") or "-",
                int(pair.get("version", 0) or 0), pair.get("role", "-") or "-",
                peer.get("id", "-") or "-", peer.get("protocol", "-") or "-",
                int(peer.get("version", 0) or 0), peer.get("role", "-") or "-",
                plan["selection_hash"], digest, len(inputs)),
             "#ifndef ITEST_PAIR_IDENTITY_H\n",
             "#define ITEST_PAIR_IDENTITY_H\n\n",
             "/* 本镜像：pair id 为 0 表示本核没有绑定双核测试。 */\n",
             "#define ITEST_PAIR_ID_HASH      %du\n" % fnv1a32(pair.get("id")),
             "#define ITEST_PAIR_PROTO_HASH   %du\n" % fnv1a32(pair.get("protocol")),
             "#define ITEST_PAIR_VERSION      %d\n" % int(pair.get("version", 0) or 0),
             "#define ITEST_PAIR_IS_PRIMARY   %d\n"
             % (1 if pair.get("role") == "primary" else 0),
             "#define ITEST_PAIR_IS_SECONDARY %d\n"
             % (1 if pair.get("role") == "secondary" else 0),
             "\n/* 本镜像由哪一份 selection.json 装配出来（对核必须相同）。 */\n",
             "#define ITEST_SELECTION_HASH    %du\n" % plan["selection_hash"],
             "\n/* 装配摘要：覆盖 selection / 包内容 / 协议版本 / 平台配置输入。\n"
             " * 与 selection_hash 的区别：后者只看“哪几行是 true”，改一行用例源码\n"
             " * 它也看不出来。两侧 HELLO 比对的就是这个数。 */\n",
             "#define ITEST_ASSEMBLY_DIGEST   %du\n" % digest,
             "\n/* 逐 case 结果的身份段（规范串就是 <app>/<core>/<suite>/<test>）。 */\n",
             '#define ITEST_APP_ID_STR        "%s"\n' % plan["app"],
             '#define ITEST_CORE_ID_STR       "%s"\n' % plan["cpu"],
             "\n/* 对核那一侧应该报什么。 */\n",
             "#define ITEST_PEER_PAIR_ID_HASH %du\n" % fnv1a32(peer.get("id")),
             "#define ITEST_PEER_PAIR_VERSION %d\n" % int(peer.get("version", 0) or 0),
             "#define ITEST_PEER_EXPECT_SUITES %d\n" % len(plan["peer_expect"]),
             "\n/* 报错用的可读名字（只进日志，不参与比较）。 */\n",
             '#define ITEST_PAIR_ID_STR       "%s"\n' % (pair.get("id") or ""),
             '#define ITEST_PAIR_PROTO_STR    "%s"\n' % (pair.get("protocol") or ""),
             '#define ITEST_SELECTION_STR     "%s"\n' % plan["app"],
             '#define ITEST_IMAGE_ID_STR      "%s"\n' % plan["image_id"],
             "\n#endif /* ITEST_PAIR_IDENTITY_H */\n"]
    write_if_changed(path, "".join(lines))
    return path


FULLMATCH_FLAG = 0x08


def write_catalog_header(app_plan, outdir, cores=None):
    """写唯一一份权威 catalog（应用级，两核共用一份文件）。

    三级结构，两张表一一对应：

      父组      ITEST_CATALOG_GROUPS       一行 = 一个 selection_id，
                                           唯一可执行单元（itest run <id>）
                ITEST_CATALOG_PARENTS      父组契约：稳定数字 selector /
                                           完整执行预算 / 成员包 / fullmatch
      逻辑 case ITEST_CATALOG_LOGICAL_CASES 一行 = 组内一个测试语义单元
                                           （I3C = 一条协议键；其余 = 一条
                                           真实 ZTEST 用例）
      执行端    ITEST_CATALOG_CASES         一行 = 逻辑 case 在某个核的某个
                                           套件上的一次执行（运行期只看它）

    外加 ITEST_CATALOG_OFF：选择面里明确关闭的名字。

    GROUPS / CASES 的宏名与列数**没有变**（runtime 的 ITEST_GROUP_ROW /
    ITEST_CASE_ROW 是硬依赖）：变的是行的语义 —— group 行是父组，不会再出现
    套件短名称或单 case 入口；case 行是执行端，最后一列是它所属逻辑 case 的键。

    端点 mask 仍然由 case 行的 cpu 列聚合（1=cpu1 / 2=cpu2 / 3=双端），没有
    单独的端点表。service / multi_role / boot_state 这类语义留给包内消化。

    没有任何执行端行的父组不进表：它无法被执行、也无法被判定，留在表里
    只会变成一个永远 MISSING 的假端点。
    """
    app = app_plan["app_id"]
    cores = cores or ["cpu1", "cpu2"]
    by_id = {row["case_id"]: row for row in app_plan["case_table"]}
    rows = [c for c in app_plan["logical_cases"] if c["core"] in cores]
    used = {c["parent"] for c in rows}
    parents = [p for p in app_plan["logical"] if p["index"] in used]
    remap = {p["index"]: i for i, p in enumerate(parents)}
    # 只有真的落了执行端的逻辑 case 才进表（与父组的筛选口径一致）。
    seen = {(c["parent"], c["logical"]) for c in rows}
    logical_index = {}
    logical_rows = []
    for p in parents:
        for lg in p["logical"]:
            if (p["index"], lg["index"]) not in seen:
                continue
            logical_index[(p["index"], lg["index"])] = len(logical_rows)
            logical_rows.append((remap[p["index"]], p["index"], lg))
    tests = (app_plan.get("selection") or {}).get("tests") or {}

    path = os.path.join(outdir, "itest_catalog.h")
    lines = [
        HEADER_BANNER,
        "/* %s：唯一一份权威 catalog（list / run / summary 共用）。\n"
        " * 不可手改；没有第二张运行时表。\n"
        " * 三级：父组（唯一可执行单元）/ 逻辑 case / 执行端。\n */\n" % app,
        "#ifndef ITEST_CATALOG_H\n",
        "#define ITEST_CATALOG_H\n\n",
        "/* case 行的 cpu 列：端点 mask 就是这些位的并集。 */\n",
        "#define ITEST_CAT_CPU1      1u\n",
        "#define ITEST_CAT_CPU2      2u\n",
        "#define ITEST_CAT_BOTH      3u\n",
        "\n/* case 行的 flags。 */\n",
        "#define ITEST_CAT_DISPATCH  0x01u\n",
        "#define ITEST_CAT_SYNTHETIC 0x02u\n",
        "#define ITEST_CAT_DRIVE     0x04u\n",
        "#define ITEST_CAT_FULLMATCH 0x08u\n\n",
        "#define ITEST_CATALOG_GROUP_COUNT %d\n" % len(parents),
        "\n/* X(index, label, pack, command, suites, budget_ms, protocol_key)\n"
        " *   第一级：父组。一行 = selection.json 的一个选择项。\n"
        " *   index    = 运行期数组下标（case 行的 group 列就是它）；\n"
        " *   label    = 用户可见名字 = selection_id（唯一执行入口）；\n"
        " *   pack     = 成员包实例，逗号分隔（父组不再绑定单个包）；\n"
        " *   command  = 执行选择器 = selection_id（不产出套件短名/单 case 入口）；\n"
        " *   suites   = 成员套件，逗号分隔（含对核成员）；\n"
        " *   budget_ms= 完整执行预算 = 成员包 execution.timeout_ms 之和；\n"
        " *   protocol_key = 父组的双端协议名（单端为空串）。 */\n",
        "#define ITEST_CATALOG_GROUPS(X) \\\n",
    ]
    for p in parents:
        lines.append('\tX(%du, "%s", "%s", "%s", "%s", %du, "%s") \\\n'
                     % (remap[p["index"]], _cstr(p["label"]),
                        _cstr(",".join(p["packs"])),
                        _cstr(p["selection_id"]),
                        _cstr(",".join(p["suites"])),
                        int(p["budget_ms"]), _cstr(p["protocol"])))

    lines += [
        "\n#define ITEST_CATALOG_PARENT_COUNT %d\n" % len(parents),
        "\n/* X(selector, group, selection_id, packs, budget_ms, logical_cases,\n"
        " *   endpoints, fullmatch)\n"
        " *   父组级契约（下游用它定位/度量一个可执行单元）：\n"
        " *   selector  = 稳定数字选择器（只由 selection_id 决定，重排不变，0=无）；\n"
        " *   group     = 在 ITEST_CATALOG_GROUPS 里的下标；\n"
        " *   budget_ms = 完整执行预算（与 group 行同一值）；\n"
        " *   logical_cases / endpoints = 本父组的逻辑 case 数 / 执行端数；\n"
        " *   fullmatch = 1 表示每个执行端都覆盖了所在套件的全部用例。 */\n",
        "#define ITEST_CATALOG_PARENTS(X) \\\n",
    ]
    for p in parents:
        lines.append('\tX(0x%04xu, %du, "%s", "%s", %du, %du, %du, %du) \\\n'
                     % (p["selector"], remap[p["index"]],
                        _cstr(p["selection_id"]), _cstr(",".join(p["packs"])),
                        int(p["budget_ms"]), len(p["logical"]),
                        sum(1 for c in rows if c["parent"] == p["index"]),
                        1 if p["fullmatch"] else 0))

    lines += [
        "\n#define ITEST_CATALOG_LOGICAL_COUNT %d\n" % len(logical_rows),
        "\n/* X(index, group, key, category, endpoints, cases, fullmatch)\n"
        " *   第二级：逻辑 case。key 是它在组内的定位键：\n"
        " *   显式声明用 protocol_key（I3C 的 test-id），自动聚合用套件/用例。 */\n",
        "#define ITEST_CATALOG_LOGICAL_CASES(X) \\\n",
    ]
    for gidx, pidx, lg in logical_rows:
        lines.append('\tX(%du, %du, "%s", "%s", %du, %du, %du) \\\n'
                     % (logical_index[(pidx, lg["index"])],
                        gidx, _cstr(lg["key"] or lg["id"]),
                        _cstr(lg["category"]), len(lg["endpoints"]),
                        lg["cases"], 1 if lg["fullmatch"] else 0))

    lines += [
        "\n#define ITEST_CATALOG_CASE_COUNT %d\n" % len(rows),
        "\n/* X(case_id, group, cpu, suite, test, klass, flags, key)\n"
        " *   第三级：执行端。一行 = 逻辑 case 在一核一套件上的一次执行；\n"
        " *   group 是父组下标，key 是所属逻辑 case 的键。klass 是 suite.yaml\n"
        " *   的 class 列（safe/peer/manual/destructive/blocked），flags 是上面\n"
        " *   四个位（含 ITEST_CAT_FULLMATCH）。 */\n",
        "#define ITEST_CATALOG_CASES(X) \\\n",
    ]
    for c in rows:
        src = by_id[c["case_id"]]
        flags = ((1 if src["dispatch"] else 0) |
                 (2 if src.get("synthetic") else 0) |
                 (4 if src.get("drive") else 0) |
                 (FULLMATCH_FLAG if c["fullmatch"] else 0) |
                 # 候选标志是 case 行（src）的属性，不是逻辑端点（c）的：
                 # c 是 logical_cases 的展开记录，不携带 registration 来源。
                 # 2026-11-16 实测：从 c 读永远是 False，0x10 一条都没落进
                 # catalog，运行期裁剪随之失效。
                 (0x10 if src.get("candidate") else 0))
        lines.append('\tX(0x%08xu, %du, %du, "%s", "%s", "%s", 0x%02xu, "%s") \\\n'
                     % (c["case_id"], remap[c["parent"]],
                        (1 if c["core"] == "cpu1" else 2),
                        _cstr(c["suite"]), _cstr(c["test"]),
                        src["class"], flags, _cstr(c["key"])))

    # ---- 物理资源表（测试侧共享资源装配基础层）----
    # 两张表都是**只读事实**：谁是 canonical 集合、哪个包声称了哪份资源。
    # 行格式以字符串开头（不是 X(0x…），read_catalog_header 的 case 正则
    # 不会把它当成用例行。
    res = (app_plan.get("resources") or {})
    res_sets = ((res.get("catalog") or {}).get("sets")) or []
    res_rows = res.get("rows") or []
    lines += [
        "\n#define ITEST_CATALOG_RESOURCE_SET_COUNT %d\n" % len(res_sets),
        "\n/* X(id, kind, cores, nodes, pins, mode)\n"
        " *   测试侧共享物理资源集合：一行 = resources.yaml 的一个集合。\n"
        " *   nodes 是**既有** DTS 节点（phandle 引用，不是复制的设备）；\n"
        " *   cores 是这组节点被描述在哪一核的 devicetree 上；\n"
        " *   mode: managed（可被包声称）/ reserved（平台保留，包不得声称）。 */\n",
        "#define ITEST_CATALOG_RESOURCE_SETS(X) \\\n",
    ]
    for st in res_sets:
        lines.append('\tX("%s", "%s", "%s", "%s", "%s", "%s") \\\n'
                     % (_cstr(st["id"]), _cstr(st["kind"]),
                        _cstr(",".join(st.get("cores") or [])),
                        _cstr(",".join(st.get("nodes") or [])),
                        _cstr(",".join(st.get("pins") or [])),
                        _cstr(st["mode"])))
    lines += [
        "\n#define ITEST_CATALOG_RESOURCE_CLAIM_COUNT %d\n" % len(res_rows),
        "\n/* X(pack, core, claim, set, mode, owner)\n"
        " *   一行 = 一个包对一份物理资源的一次声称（已按 canonical 集合归并）：\n"
        " *   claim 是包在 suite.yaml 里写的名字，set 是它归并到的集合；\n"
        " *   owner: \"pack\"（由本包承担互斥）/ \"runtime\"（所有权交给\n"
        " *   运行期 owner，本层不实现仲裁）。运行期只读这两张表。 */\n",
        "#define ITEST_CATALOG_RESOURCE_CLAIMS(X) \\\n",
    ]
    for row in res_rows:
        lines.append('\tX("%s", "%s", "%s", "%s", "%s", "%s") \\\n'
                     % (_cstr(row["pack"]), _cstr(row["core"]),
                        _cstr(row["claim"]), _cstr(row["set"]),
                        _cstr(row["mode"]), _cstr(row["owner"])))

    off = [name for name, on in sorted(tests.items()) if not on]
    lines += [
        "\n#define ITEST_CATALOG_OFF_COUNT %d\n" % len(off),
        "\n/* X(name)：selection.json 里明确关闭的名字（NOT ENABLED）。 */\n",
        "#define ITEST_CATALOG_OFF(X) \\\n",
    ]
    for name in off:
        lines.append('\tX("%s") \\\n' % _cstr(name))
    lines.append("\n#endif /* ITEST_CATALOG_H */\n")
    write_if_changed(path, "".join(lines))
    return path


def write_case_table_json(case_table, app_id, core_id, outdir, cores=None,
                          extra=None):
    """构建期校验用的机读清单（--verify 与生成的 case 表 / 最终 ELF 逐名比对）。

    为什么不把行直接从内存交给校验：构建后强校验的输入必须是一份"落盘的
    清单"，这样才能证明被比较的就是真正编进镜像的那份表，而不是重算出来的
    第二份（重算会把"表没写对"这种错自己也弄对）。
    """
    path = os.path.join(outdir, "table.json")
    rows = [e for e in case_table if not cores or e["core"] in cores]
    doc = {
        "schema": registration.TABLE_SCHEMA,
        "app": app_id,
        "core": core_id,
        "source": "itest_catalog.h",
        "rows": [{
            "case_id": entry["case_id"],
            "suite": entry["suite"],
            "core": entry["core"],
            "class": entry["class"],
            "test": entry["test"],
            "synthetic": bool(entry.get("synthetic")),
            "dispatch": bool(entry["dispatch"]),
            "drive": bool(entry.get("drive")),
            "canonical": entry["canonical"],
        } for entry in rows],
        "counts": {"total": len(rows)},
    }
    by_core = {}
    for entry in rows:
        by_core[entry["core"]] = by_core.get(entry["core"], 0) + 1
    doc["counts"].update(by_core)
    doc.update(extra or {})
    text = json.dumps(doc, indent=2, ensure_ascii=False) + "\n"
    write_if_changed(path, text)
    return path


def _cstr(text):
    """字符串要能直接落进 C 字面量（标签可能来自声明，不能手写拼）。"""
    return str(text or "").replace("\\", "\\\\").replace('"', '\\"')


def _oneline(text):
    """把多行原因/条件压成一行：日志里每条迁移提示只占一行。"""
    return " ".join(str(text or "").split()) or "（未写）"


def _migration_doc(plan):
    """本核的**迁移状态与装配结果**（manifest 用）。

    三件事分开写，不混为“effective 包集”：
      * ``requested`` —— 本核这些包对应的 selection_id（都是 selection 里 true 的）；
      * ``assembled`` —— 本核真正编进去的包实例（编译表里出现的就是它们）；
      * ``status``    —— 逐包的迁移状态 + 原因 + 可执行的解除条件。
    ``status`` 是诊断元数据：一个包出现在 ``assembled`` 里而 ``status`` 是
    blocked，是完全合法的 —— 它被请求了，就该编进来，只是适配还没做完。
    """
    packs = plan["packs"]
    return {
        "requested": sorted({p["selection_id"] for p in packs}),
        "assembled": [p["id"] for p in packs],
        "blocked_assembled": [p["id"] for p in packs
                              if p.get("status") == "blocked"],
        "status": [{
            "pack": p["id"],
            "selection_id": p["selection_id"],
            "status": p.get("status", "ready"),
            "blocked_reason": _oneline(p.get("blocked_reason"))
            if p.get("status") == "blocked" else "",
            "unblock_conditions": list(p.get("unblock_conditions") or []),
        } for p in packs],
    }


def write_manifest(plan, outdir):
    path = os.path.join(outdir, "manifest.json")
    doc = {
        "generator": "apps/itest/framework/tools/itest_pkg",
        "app": plan["app"],
        "image_id": plan["image_id"],
        "cpu": plan["cpu"],
        "role": plan["role"],
        "selection_hash": plan["selection_hash"],
        "packs": plan["packs"],
        "compile": {
            "sources": plan["srcs"],
            "includes": plan["incs"],
            "defines": plan["defs"],
            "features": plan["features"],
            "conf": plan["confs"],
            "overlay": plan["overlays"],
        },
        "suites": {key: plan["classes"][key] for key in
                   ("safe", "peer", "manual", "destructive", "blocked")},
        # 本核**真实注册**的用例清单（构建期从预处理/对核登记得到）。
        # `--verify` 拿它跟最终 ELF 逐名比，不是算数比。
        "cases": {
            "source": plan.get("registration_source", "static"),
            "count": sum(len(v) for v in (plan.get("own_cases") or {}).values()),
            "suites": plan.get("own_cases") or {},
        },
        "dispatch": {"group": plan["dispatch_group"], "suites": plan["dispatch"]},
        "display": {"fold": [{"group": g, "suite": s} for g, s in plan["fold"]]},
        "pair": plan["pair"],
        "peer": {
            "pair": plan["peer_pair"],
            "expected_suites": plan["peer_expect"],
            "expected_count": len(plan["peer_expect"]),
        },
        "budget": {"reserve": plan["budget"], "limit": plan["limits"],
                   "report": plan["budget_report"]},
        # 迁移状态（status/原因/解除条件）与“真编进了什么”都在这里：blocked 不再
        # 阻止装配，所以本核编译表必须能把“编进去了但仍 blocked”这件事说清楚。
        "migration": _migration_doc(plan),
        # 物理资源：本核包对资源的逐条声称（已归并到 canonical 集合）+ 描述在
        # 本核 DTS 上的集合。运行期不重算归属，读这张表。
        "resources": {
            "sets": plan.get("resource_sets") or [],
            "claims": plan.get("resources") or [],
        },
        "warnings": plan.get("warnings", []),
    }
    text = json.dumps(doc, indent=2, ensure_ascii=False) + "\n"
    write_if_changed(path, text)
    return path


def write_summary(summary, outdir):
    path = os.path.join(outdir, "summary.json")
    text = json.dumps(summary, indent=2, ensure_ascii=False) + "\n"
    write_if_changed(path, text)
    return path


_CATALOG_CASE_RE = re.compile(
    r'X\(0x([0-9a-fA-F]+)u,\s*\d+u,\s*([12])u,\s*"([^"]*)",\s*"([^"]*)",\s*'
    r'"[^"]*",\s*0x[0-9a-fA-F]+u,\s*"[^"]*"\)')


def read_catalog_header(path):
    """读回落盘的 catalog：``({core: {suite: [test token]}}, CASE_COUNT)``。

    构建后强校验必须跟**落盘的那张表**比，不是跟内存里重算的第二张比，
    否则“表写错了”会被重算掩盖掉。cpu 列 1/2 映回 cpu1/cpu2。
    """
    with open(path, "r", encoding="utf-8") as fh:
        text = fh.read()
    rows = {}
    for m in _CATALOG_CASE_RE.finditer(text):
        core = "cpu1" if m.group(2) == "1" else "cpu2"
        rows.setdefault(core, {}).setdefault(m.group(3), []).append(m.group(4))
    total = None
    for line in text.splitlines():
        if line.startswith("#define ITEST_CATALOG_CASE_COUNT"):
            total = int(line.split()[-1])
    return rows, total


def write_compile_inputs(plan, outdir, deps_report=None):
    """把本核的**规范编译输入清单**落盘（构建期产物，与 summary 同级）：

    ``files`` 是装配器认定的输入全集（两核并集 + 框架 + 生成器），带 sha256；
    ``deps`` 是构建期用编译器 ``-M`` 实测到的依赖对账结果。两者一旦不一致
    （编译器看到清单外的工程内文件），构建期已 FATAL，这里只记证据。

    ``deps.generated`` 是**派生**依赖的登记（只登记、不进装配摘要）：
      * ``scope=out``：落在本次 ``--out`` 生成产物根里，``path`` 是
        ``<cpu>/<相对 out 的路径>`` —— 规范化后两个不同 out 绝对路径（两核的
        输出根必然不同）也得同一串，否则证据无法跨核等价比较；
      * ``scope=app-build-tree``：落在应用目录内的构建树里，``path`` 是真实路径。
    """
    path = os.path.join(outdir, "compile_inputs.json")
    labels = plan.get("input_labels") or {}
    files = []
    for item in plan.get("input_abs") or []:
        files.append({
            "path": item,
            "sha256": _sha256(item),
            "group": labels.get(item, "shared"),
        })
    doc = {
        "schema": "itest-compile-inputs/1",
        "app": plan["app"],
        "cpu": plan["cpu"],
        "selection_hash": plan["selection_hash"],
        "assembly_digest": plan.get("assembly_digest", 0) or 0,
        "count": len(files),
        "files": files,
        "deps": deps_report or {"status": "not-checked"},
    }
    write_if_changed(path, json.dumps(doc, indent=2, ensure_ascii=False) + "\n")
    return path


def _sha256(path):
    try:
        with open(path, "rb") as fh:
            return hashlib.sha256(fh.read()).hexdigest()
    except OSError:
        return "-"


# 已废弃的多表产物：运行时合并成唯一的 itest_catalog.h 后不再产出，
# 每次 emit 顺手清掉，避免旧件被当成权威。
_LEGACY_ARTIFACTS = ("itest_cases.h", "itest_logical.h", "itest_fold.h",
                     "itest_commands.h", "itest_expect.h",
                     "itest_peer_expect.h")


def emit(app_plan, out_root, tables=True, table_cores=None):
    """把一次选择的两核计划写满产物目录；返回 {cpu: artifacts}。

    ``tables=False``（构建期 configure 阶段）：**不写** ``itest_catalog.h`` /
    ``table.json``。它们必须由构建期规则生成（要用 compile_commands.json 里的
    真实编译条件），并且把旧件删掉：留着旧件会让 ninja 认为 OUTPUT 已存在而
    跳过规则，静默读旧清单。
    """
    app_id = app_plan["app_id"]
    adir = app_dir(out_root, app_id)
    os.makedirs(adir, exist_ok=True)
    catalog = os.path.join(adir, "itest_catalog.h")
    table_json = os.path.join(adir, "table.json")
    # 旧的多表产物已经没有任何消费者：留在目录里只会让人以为它们仍是权威。
    for stale_name in _LEGACY_ARTIFACTS:
        for base in (adir,):
            stale = os.path.join(base, stale_name)
            if os.path.exists(stale):
                os.remove(stale)
    if tables:
        write_catalog_header(app_plan, adir, cores=table_cores)
        write_case_table_json(app_plan["case_table"], app_id,
                              app_plan["plans"]["cpu1"]["cpu"], adir,
                              cores=table_cores)
    else:
        for stale in (catalog, table_json):
            if os.path.exists(stale):
                os.remove(stale)
    summary = write_summary(app_plan["summary"], adir)

    artifacts = {}
    for cpu, plan in app_plan["plans"].items():
        cdir = core_dir(out_root, app_id, cpu)
        os.makedirs(cdir, exist_ok=True)
        for stale_name in _LEGACY_ARTIFACTS:
            stale = os.path.join(cdir, stale_name)
            if os.path.exists(stale):
                os.remove(stale)
        # 同上：compile_inputs.json 是构建期 --tables 的对账产物，configure 阶段
        # 必须删掉旧件，否则“输入清单已经过期”这件事会被静默地当成已验证。
        stale_inputs = os.path.join(cdir, "compile_inputs.json")
        # 注：registration.json（本核真实注册）只由构建期 --tables 写 ——
        # configure 阶段没有 compile_commands.json，写出来的只能是第二手推测。
        mine = {
            "catalog": catalog,
            "table_json": table_json,
            "summary": summary,
            "identity": write_identity_header(plan, cdir),
        }
        if not tables and os.path.exists(stale_inputs):
            os.remove(stale_inputs)
        mine["manifest"] = write_manifest(plan, cdir)
        mine["plan_cmake"] = write_plan_cmake(plan, cdir, mine)
        artifacts[cpu] = mine
    return artifacts


def core_summary_line(plan):
    """一句话摘要，构建日志里一眼能看出这一核到底装了什么。"""
    parts = ["%s(%d)" % (p["id"], len(p["suites"])) for p in plan["packs"]]
    body = " ".join(parts) if parts else "<none: 最小服务镜像>"
    pair = plan["pair"]
    pair_txt = ""
    if pair:
        pair_txt = " pair=%s/%s/v%d(%s)" % (pair["id"], pair["protocol"],
                                            pair["version"], pair["role"])
    expect = ""
    if plan["peer_expect"]:
        expect = " peer_expect=%d" % len(plan["peer_expect"])
    return "itest plan [%s/%s]: %s = %d 个包 / %d 个套件%s%s" % (
        plan["app"], plan["cpu"], body, len(plan["packs"]),
        sum(len(p["suites"]) for p in plan["packs"]), pair_txt, expect)


def summary_lines(summary):
    lines = ["itest selection: %s (%d 项登记, %d 项启用, selection_hash=0x%08x)" % (
        summary["app"], summary["selection"]["logical_total"],
        len(summary["selection"]["enabled"]), summary["selection_hash"])]

    # 请求 / 迁移状态 / 装配结果：三件分开说。blocked 不阻止装配，所以“blocked
    # 但已编入”必须能在这里一眼看到，而不是被当成错误或者被默默裁掉。
    pk = summary.get("packs") or {}
    migration = pk.get("migration") or []
    assembled = pk.get("assembled") or {}
    if pk:
        blocked_packs = [m for m in migration if m["status"] == "blocked"]
        blocked_in = [m for m in blocked_packs if m["assembled"]]
        lines.append(
            "  packages: 请求 %d 项 → 装配 %d 个包（cpu1 %d / cpu2 %d）；"
            "迁移状态 blocked %d 个（其中 %d 个已按请求编入）" % (
                len(pk.get("requested") or []),
                sum(len(v) for v in assembled.values()),
                len(assembled.get("cpu1") or []),
                len(assembled.get("cpu2") or []),
                len(blocked_packs), len(blocked_in)))
        for item in blocked_in:
            lines.append(
                "    blocked 编入 %s (%s)：%s；解除：%s" % (
                    ", ".join(item["assembled"]), item["selection_id"],
                    _oneline(item.get("blocked_reason")),
                    " / ".join(item.get("unblock_conditions") or [])
                    or "（未写解除条件）"))
        idle = [m["pack"] for m in blocked_packs if not m["assembled"]]
        if idle:
            lines.append("    blocked 未请求（selection=false）：%s"
                         % ", ".join(sorted(idle)))

    inv = summary.get("inventory") or {}
    mapping = inv.get("packs") or {}
    blocked = inv.get("blocked") or []
    if mapping:
        dirs = sorted({pid for ids in mapping.values() for pid in ids})
        lines.append("  inventory: %d/%d 行映射到包（共 %d 个包目录），blocked %d 个%s" % (
            len(mapping), summary["selection"]["logical_total"], len(dirs),
            len(blocked),
            "（%s）" % ", ".join(sorted(b["pack"] for b in blocked))
            if blocked else ""))
    layers = inv.get("layers") or {}
    if layers:
        basic = layers.get("basic") or []
        semantic = layers.get("semantic") or []
        skipped = sorted(set(basic) - set(semantic))
        lines.append("  schema: basic %d/%d 个包（含 false）；semantic %d 个启用包%s" % (
            len(basic), len(dirs) if mapping else len(basic), len(semantic),
            "；未做语义层 %d 个（%s）" % (len(skipped), ", ".join(skipped))
            if skipped else ""))
    for cpu in ("cpu1", "cpu2"):
        info = summary["cores"][cpu]
        lines.append("  %s: %d 个包 / %d 个套件 / %d 条 case%s%s" % (
            cpu, len(info["packs"]), info["suites"], info["cases"],
            " / dispatch=%d" % len(info["dispatch"]) if info["dispatch"] else "",
            " / " + info["budget"] if info["budget"] else ""))
    if summary["dual"]:
        d = summary["dual"]
        lines.append("  dual: %s (%s<->%s, protocol=%s v%d)" % (
            d["selection_id"], d["primary_pack"], d["secondary_pack"],
            d["protocol"], d["version"]))
    lg = summary.get("logical") or {}
    if lg:
        lines.append(
            "  catalog: %d 个父组（唯一执行单元）/ %d 条逻辑 case / %d 个执行端"
            "（fullmatch %d，显式声明 %d）" % (
                lg.get("parents", 0), lg.get("logical_cases", 0),
                lg.get("endpoints", 0), lg.get("fullmatch", 0),
                lg.get("declared", 0)))
        sels = lg.get("selectors") or {}
        if sels:
            names = sorted(sels)
            shown = " ".join("%s=%s" % (n, sels[n]) for n in names[:8])
            if len(names) > 8:
                shown += " …(+%d)" % (len(names) - 8)
            lines.append("  selectors: %s" % shown)
    inputs = summary.get("inputs") or {}
    if inputs:
        lines.append(
            "  inputs: %d 个真实编译输入（其中 %d 个两核共用）→ assembly_digest="
            "0x%08x（两核必须相同）" % (inputs["count"], inputs["shared"],
                                     summary["assembly_digest"]))
    return lines
