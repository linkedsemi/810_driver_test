# SPDX-License-Identifier: Apache-2.0
"""itest_pkg.yamlite —— 受控 YAML 子集解析器（只用 Python 标准库）。

为什么要自己写：构建期要在**任何**主机上跑（CI 容器、Buildroot host、开发者
笔记本），而 PyYAML 不是标准库。所以这里只实现 suite.yaml / platform.yaml /
selection.json 真正
用得到的那一小块语法，超出范围的构造一律**报错**，绝不静默降级成字符串。

受支持语法（其余构造 → YamlError，带文件名与行号）
--------------------------------------------------
* 注释：整行 ``# ...``，或行尾 ``␠# ...``（引号内的 ``#`` 不算注释）
* 块映射：``key: value``；``key:`` 后面换行接更深缩进的子块
* 块序列：``- value``；``- key: value``（序列项内联一个映射，后续键按同缩进续写）
* 缩进：空格，宽度任意但必须一致（推荐 2）；缩进里有 Tab 直接报错
* 标量：``true``/``false``、``null``/``~``、十进制整数、单/双引号字符串、裸字符串
* 流序列：``[a, b]``（元素只能是裸标量或引号字符串）、空 ``[]``、空 ``{}``
* 字面块：``|`` / ``|-``（保留内部换行；``|-`` 去掉结尾换行）

明确不支持：锚点 ``&`` / 别名 ``*``、标签 ``!``、流映射 ``{a: b}``（非空）、
多文档 ``---``、合并键 ``<<``。

对外 API
--------
``loads(text, source)``        文本 -> Python 对象
``load_file(path)``            文件 -> Python 对象
"""

import re

__all__ = ["YamlError", "loads", "load_file", "SUPPORTED_SYNTAX"]

SUPPORTED_SYNTAX = (
    "块映射/块序列/2 空格缩进/行注释/行尾注释/裸标量与单双引号字符串/"
    "true false null ~/十进制整数/流序列 [a, b]/空 [] 空 {}/字面块 | 与 |-"
)

_INT_RE = re.compile(r"^-?(0|[1-9][0-9]*)$")
_UNSUPPORTED = (
    ("&", "锚点 &"),
    ("*", "别名 *"),
    ("!", "标签 !"),
    ("<<", "合并键 <<"),
)


class YamlError(Exception):
    """解析失败。message 里已经带 source:line:。"""

    def __init__(self, message, source="<yaml>", line=0):
        self.source = source
        self.line = line
        super().__init__("%s:%d: %s" % (source, line, message))


def load_file(path):
    with open(path, "r", encoding="utf-8") as fh:
        return loads(fh.read(), source=str(path))


def loads(text, source="<yaml>"):
    """把 YAML 子集文本解析成 dict/list/str/int/bool/None。"""
    tokens = _tokenize(text, source)
    if not tokens:
        return None
    value, idx = _parse_block(tokens, 0, tokens[0][0], source)
    if idx != len(tokens):
        _, content, lineno = tokens[idx]
        raise YamlError("多余的内容 %r（缩进不一致？）" % content, source, lineno)
    return value


# --------------------------------------------------------------- tokenizer

def _strip_inline_comment(line):
    """去掉引号之外的 ``# 注释``。行尾注释要求 '#' 前是空白。"""
    quote = None
    prev = " "
    for i, ch in enumerate(line):
        if quote is not None:
            if ch == quote:
                quote = None
        elif ch in ("'", '"'):
            quote = ch
        elif ch == "#" and prev in (" ", "\t"):
            return line[:i]
        prev = ch
    return line


def _tokenize(text, source):
    out = []
    # 正在读的字面块（``|`` / ``|-``）的缩进。块内的行是**内容**，不是结构：
    # 注释、锚点/别名/标签这些规则只适用于结构行。否则像
    # ``&flash1 { status = "okay"; };`` 这种逐字引用的设备树片段会被当成锚点。
    block_indent = None
    for lineno, raw in enumerate(text.splitlines(), start=1):
        line = raw.rstrip("\r\n")
        if block_indent is not None and line.strip():
            body = line.lstrip(" ")
            indent = len(line) - len(body)
            if indent > block_indent:
                out.append((indent, body, lineno))
                continue
            block_indent = None
        stripped = _strip_inline_comment(line).rstrip()
        if not stripped.strip():
            continue
        body = stripped.lstrip(" ")
        indent = len(stripped) - len(body)
        if body.startswith("\t") or "\t" in stripped[:indent]:
            raise YamlError("缩进里不允许 Tab", source, lineno)
        if body in ("---", "..."):
            raise YamlError("不支持多文档分隔符 %r" % body, source, lineno)
        for marker, name in _UNSUPPORTED:
            if body.startswith(marker):
                raise YamlError("不支持 %s" % name, source, lineno)
        out.append((indent, body, lineno))
        kv = _split_key(body)
        if kv is not None and kv[1] in ("|", "|-"):
            block_indent = indent
    return out


# ----------------------------------------------------------------- parsing

def _is_seq_item(content):
    return content == "-" or content.startswith("- ")


def _split_key(content):
    """把 ``key: value`` 拆成 (key, value)；不是映射行时返回 None。"""
    quote = None
    for i, ch in enumerate(content):
        if quote is not None:
            if ch == quote:
                quote = None
            continue
        if ch in ("'", '"'):
            quote = ch
            continue
        if ch == ":" and (i + 1 == len(content) or content[i + 1] == " "):
            key = content[:i].strip()
            if not key:
                return None
            return key, content[i + 1:].strip()
    return None


def _parse_block(tokens, i, indent, source):
    if i >= len(tokens):
        return None, i
    if _is_seq_item(tokens[i][1]):
        return _parse_seq(tokens, i, indent, source)
    return _parse_map(tokens, i, indent, source)


def _parse_seq(tokens, i, indent, source):
    out = []
    while i < len(tokens) and tokens[i][0] == indent and _is_seq_item(tokens[i][1]):
        _, content, lineno = tokens[i]
        rest = content[1:].lstrip()
        if rest == "":
            if i + 1 < len(tokens) and tokens[i + 1][0] > indent:
                value, i = _parse_block(tokens, i + 1, tokens[i + 1][0], source)
            else:
                value, i = None, i + 1
            out.append(value)
            continue
        if _split_key(rest) is None:
            out.append(_scalar(rest, source, lineno))
            i += 1
            continue
        # ``- key: value``：后续比 '-' 更深的行都属于这一项的映射。
        j = i + 1
        sub = []
        while j < len(tokens) and tokens[j][0] > indent:
            sub.append(tokens[j])
            j += 1
        inner = sub[0][0] if sub else indent + 2
        sublines = [(inner, rest, lineno)] + sub
        value, consumed = _parse_block(sublines, 0, inner, source)
        if consumed != len(sublines):
            _, bad, bad_line = sublines[consumed]
            raise YamlError("序列项里有无法解析的行 %r" % bad, source, bad_line)
        out.append(value)
        i = j
    return out, i


def _parse_map(tokens, i, indent, source):
    out = {}
    while i < len(tokens) and tokens[i][0] == indent and not _is_seq_item(tokens[i][1]):
        _, content, lineno = tokens[i]
        kv = _split_key(content)
        if kv is None:
            raise YamlError("这里应该是 'key: value'，收到 %r" % content, source, lineno)
        key, rest = kv
        if key in out:
            raise YamlError("重复的键 %r" % key, source, lineno)
        if rest == "":
            if i + 1 < len(tokens) and tokens[i + 1][0] > indent:
                value, i = _parse_block(tokens, i + 1, tokens[i + 1][0], source)
            else:
                value, i = None, i + 1
        elif rest in ("|", "|-", ">", ">-"):
            value, i = _block_scalar(tokens, i, indent, rest, source)
        else:
            value = _scalar(rest, source, lineno)
            i += 1
        out[key] = value
    return out, i


def _block_scalar(tokens, i, indent, style, source):
    lineno = tokens[i][2]
    if style.startswith(">"):
        raise YamlError("不支持折叠块标量 '>'，请用 '|'", source, lineno)
    j = i + 1
    body = []
    while j < len(tokens) and tokens[j][0] > indent:
        body.append(tokens[j])
        j += 1
    if not body:
        return "", j
    base = min(t[0] for t in body)
    text = "\n".join(" " * (t[0] - base) + t[1] for t in body)
    if style == "|":
        text += "\n"
    return text, j


def _scalar(text, source, lineno):
    if text == "[]":
        return []
    if text == "{}":
        return {}
    if text.startswith("["):
        if not text.endswith("]"):
            raise YamlError("流序列没有闭合：%r" % text, source, lineno)
        return [_scalar(part.strip(), source, lineno)
                for part in _split_flow(text[1:-1], source, lineno)]
    if text.startswith("{"):
        raise YamlError("不支持非空流映射 %r，请展开成块映射" % text, source, lineno)
    if len(text) >= 2 and text[0] == text[-1] and text[0] in ("'", '"'):
        return _unquote(text, source, lineno)
    if text[0] in ("&", "*", "!"):
        # 裸标量以这三个字符开头就是锚点/别名/标签；不支持也不能当字符串静默吃下去。
        raise YamlError("不支持锚点/别名/标签 %r" % text, source, lineno)
    if text in ("true", "True", "TRUE"):
        return True
    if text in ("false", "False", "FALSE"):
        return False
    if text in ("null", "~", "Null", "NULL"):
        return None
    if _INT_RE.match(text):
        return int(text)
    return text


def _split_flow(body, source, lineno):
    parts = []
    quote = None
    cur = ""
    for ch in body:
        if quote is not None:
            cur += ch
            if ch == quote:
                quote = None
            continue
        if ch in ("'", '"'):
            quote = ch
            cur += ch
            continue
        if ch == ",":
            parts.append(cur)
            cur = ""
            continue
        cur += ch
    if quote is not None:
        raise YamlError("流序列里有未闭合的引号", source, lineno)
    parts.append(cur)
    return [p for p in parts if p.strip() != ""]


def _unquote(text, source, lineno):
    quote = text[0]
    body = text[1:-1]
    if quote == "'":
        return body.replace("''", "'")
    out = []
    i = 0
    while i < len(body):
        ch = body[i]
        if ch == "\\" and i + 1 < len(body):
            nxt = body[i + 1]
            mapping = {"n": "\n", "t": "\t", '"': '"', "\\": "\\", "0": "\0"}
            if nxt not in mapping:
                raise YamlError("不认识的转义 \\%s" % nxt, source, lineno)
            out.append(mapping[nxt])
            i += 2
            continue
        out.append(ch)
        i += 1
    return "".join(out)
