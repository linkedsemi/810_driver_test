# SPDX-License-Identifier: Apache-2.0
"""itest_pkg.dtsguard —— 测试包 overlay 的静态守卫。

测试 overlay 只允许**追加**被测设备或消费者。正式布局（Flash 分区、SRAM、
IOPMP、MBOX、共享内存、启动签名链用的节点）由 cpu1_app/cpu2_app 的板级
overlay 定义，测试包一个字节都不能改。

这里不做完整的 DTS 解析，只做够用的行扫描 + 花括号栈，规则全部来自
``platform.yaml`` 的 guard 段（平台数据，不写死在代码里）：

* 任何 ``/delete-node/`` ``/delete-property/``              -> 拒绝
* 根片段 ``/ {``                                            -> 拒绝
* ``chosen {`` 块                                            -> 拒绝
* ``&<受保护节点> {`` 片段                                   -> 拒绝
* 片段内 depth-1 的 ``reg`` / ``compatible``                  -> 拒绝（改节点身份/地址）
* depth-1 出现 ``forbidden_props``（mboxes 等）               -> 拒绝（不新增 MBOX 通道）
* 任意 ``reg`` 里的地址落进 ``protected_ranges``              -> 拒绝
* 新定义的同名 label（``mbox: mbox {``）                      -> 拒绝
"""

import re

_NODE_OPEN = re.compile(r"^(?:(?P<label>[A-Za-z_][A-Za-z0-9_]*)\s*:\s*)?"
                        r"(?P<name>&?[A-Za-z0-9_,.\-@\+]+)\s*$")
# LOCAL(810): DTS 属性名允许以 '#' 开头（#address-cells / #size-cells ...），
# 原正则不认这个字符，会把 adc 这类节点的标准属性误判成“无法识别的行”。
_PROP = re.compile(r"^(?P<key>[A-Za-z0-9_#,.\-+]+)\s*=\s*(?P<value>.*)$")
# 裸布尔属性：is-secondary; / pinctrl-noinit;
_BARE_PROP = re.compile(r"^(?P<key>[A-Za-z0-9_#,.\-+]+)\s*;$")
_NUM = re.compile(r"0[xX][0-9a-fA-F]+|\b\d+\b")
_DELETE = re.compile(r"/(delete-node|delete-property)/\s*(?P<arg>[^;]*);")


def load_guard_config(raw, where, diag):
    """从 platform.yaml 顶层抽出守卫配置（缺项按最严格处理）。"""
    def _list(key):
        val = raw.get(key)
        if val is None:
            diag.err(where, "缺少 %s（测试 overlay 的守卫规则必须显式声明）" % key)
            return []
        if not isinstance(val, list):
            diag.err(where, "%s 必须是列表" % key)
            return []
        return [str(x) for x in val]

    ranges = []
    for item in raw.get("protected_ranges") or []:
        if not isinstance(item, list) or len(item) != 2:
            diag.err(where, "protected_ranges 的元素必须是 [lo, hi] 两元列表")
            continue
        try:
            ranges.append((int(str(item[0]), 0), int(str(item[1]), 0)))
        except ValueError:
            diag.err(where, "protected_ranges 里的地址无法解析：%r" % (item,))
    return {
        "protected_nodes": set(_list("protected_nodes")),
        "protected_labels": tuple(_list("protected_labels")),
        "protected_ranges": ranges,
        "forbidden_props": set(_list("forbidden_props")),
    }


def _strip_comments(text):
    out = []
    in_block = False
    for line in text.splitlines():
        buf = ""
        i = 0
        while i < len(line):
            if in_block:
                end = line.find("*/", i)
                if end < 0:
                    i = len(line)
                    break
                in_block = False
                i = end + 2
                continue
            start = line.find("/*", i)
            slashes = line.find("//", i)
            if slashes >= 0 and (start < 0 or slashes < start):
                buf += line[i:slashes]
                i = len(line)
                break
            if start < 0:
                buf += line[i:]
                i = len(line)
                break
            buf += line[i:start]
            in_block = True
            i = start + 2
        out.append(buf)
    return "\n".join(out)


def _is_protected(node, guard):
    if node in guard["protected_nodes"]:
        return "受保护节点 %r" % node
    for prefix in guard["protected_labels"]:
        if node.startswith(prefix):
            return "受保护节点前缀 %r*" % prefix
    return None


def _numbers(value):
    out = []
    for tok in _NUM.findall(value):
        try:
            out.append(int(tok, 0))
        except ValueError:
            continue
    return out


def check_overlay(path, rel, guard, diag):
    """解析一个测试包 overlay；不合法就往 diag 里记错误。返回违规条数。"""
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            text = _strip_comments(fh.read())
    except OSError as exc:
        diag.err(rel, "无法读取 overlay：%s" % exc)
        return 1

    bad = 0

    def fail(lineno, message):
        nonlocal bad
        bad += 1
        diag.err(rel, "第 %d 行：%s" % (lineno, message))

    # 1) 删除类指令：整份文件里都不允许（包括 /delete-node/ &label;）
    for m in _DELETE.finditer(text):
        fail(text.count("\n", 0, m.start()) + 1,
             "测试包不得使用 /%s/（只能追加，不能删除正式布局）" % m.group(1))

    stack = []          # 每层: {"name":..., "label":..., "line":...}
    pending_key = None
    pending_value = ""
    pending_line = 0

    for lineno, raw_line in enumerate(text.splitlines(), start=1):
        line = raw_line.strip()
        if not line:
            continue

        if pending_key is not None:
            pending_value += " " + line
            if ";" in line:
                _check_prop(pending_key, pending_value, stack, guard, pending_line, fail)
                pending_key = None
                pending_value = ""
            continue

        if line.startswith("/ {"):
            fail(lineno, "测试包不得重开根片段 / {")
            continue

        if line.endswith("{") or "{" in line:
            header = line.split("{", 1)[0].strip()
            m = _NODE_OPEN.match(header)
            if m is None:
                fail(lineno, "无法识别的节点片段 %r" % header)
                stack.append({"name": "?", "label": None, "line": lineno, "depth": len(stack)})
                continue
            name = m.group("name")
            label = m.group("label")
            if name.startswith("&"):
                node = name[1:]
                reason = _is_protected(node, guard)
                if reason is not None:
                    fail(lineno, "不得在测试 overlay 里改 %s 的片段（正式布局归平台）" % reason)
            else:
                node = name.split("@", 1)[0]
                if label:
                    reason = _is_protected(label, guard)
                    if reason is not None:
                        fail(lineno, "不得新定义 %s 的同名 label" % reason)
                if node == "chosen" and not stack:
                    fail(lineno, "测试包不得重定义 chosen")
            stack.append({"name": node, "label": label, "line": lineno})
            continue

        if line.startswith("}"):
            if not stack:
                fail(lineno, "多余的 '}'")
            else:
                stack.pop()
            continue

        m = _PROP.match(line)
        if m is None:
            bare = _BARE_PROP.match(line)
            if bare is not None:
                _check_prop(bare.group("key"), "", stack, guard, lineno, fail)
                continue
            fail(lineno, "无法识别的行 %r" % line)
            continue
        key, value = m.group("key"), m.group("value")
        if ";" in value:
            _check_prop(key, value, stack, guard, lineno, fail)
        else:
            pending_key, pending_value, pending_line = key, value, lineno

    if stack:
        fail(stack[-1]["line"], "花括号没有闭合")
    return bad


def _check_prop(key, value, stack, guard, lineno, fail):
    if not stack:
        return
    frame = stack[-1]
    top = len(stack) == 1
    if key in guard["forbidden_props"]:
        fail(lineno, "测试包不得设置属性 %r（MBOX 通道 / 共享内存 / 分区 / chosen 归平台）" % key)
    if top and key in ("reg", "compatible"):
        fail(lineno, "不得在 &%s 片段顶层重定义 %r（节点的地址/身份归平台）" % (frame["name"], key))
    if key == "reg":
        for addr in _numbers(value):
            for lo, hi in guard["protected_ranges"]:
                if lo <= addr <= hi:
                    fail(lineno, "reg 里的地址 0x%x 落在受保护区 0x%x..0x%x（不得重映射正式内存）"
                         % (addr, lo, hi))
    if key == "status" and stack and len(stack) == 1:
        val = value.split(";", 1)[0].strip().strip('"')
        if val not in ("okay", "disabled"):
            fail(lineno, "status 只能写 \"okay\" 或 \"disabled\"，收到 %r" % val)
