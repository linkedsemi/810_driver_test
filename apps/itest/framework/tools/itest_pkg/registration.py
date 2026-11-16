# SPDX-License-Identifier: Apache-2.0
"""itest_pkg.registration —— 一套镜像**真正注册**的 suite / test 集合。

为什么不再逐行读源码
--------------------
旧实现按 `#define X 0|1` 做一次"轻量预处理"，只能看懂同包源码里的常量宏。
于是三类东西它必然看错，而且错得静默：

* 宏生成的用例：``#define T(id, name, len) ZTEST(s, name)`` 这种"一个宏长出
  多条用例"的写法，只要形参个数超过两个就枚举不到（driver_test 的
  i3c 套件正好 27/34）；
* 条件编译：真正的判据是最终 Kconfig，不是源码里的 ``#define``
  （crypto_test 的 thread / pointops 套件、AES-XTS 等用例都靠
  ``CONFIG_MBEDTLS_*`` 决定编不编）；
* suite 级开关：``#if defined(A) && defined(B)`` 里的 ``ZTEST_SUITE`` 会被
  当成"条件不明"而保留，运行期却根本没注册。

这里改用两个**真实**来源，二者同一套解析规则：

``from_compile_db()``
    构建期：把计划里每个包的源文件按 ``compile_commands.json`` 里那条
    **原封不动**的编译命令跑一次 ``-E``（同一份 ``autoconf.h``、同一组
    ``-I``/``-D``），再从预处理结果里读 ``struct ztest_unit_test`` /
    ``struct ztest_suite_node`` 的初始化器。预处理输出就是编译器看到的东西，
    所以宏展开、条件编译、跨头文件宏全部自动正确。

``from_elf()``
    链接后：从最终 ELF 的符号表里读 ``z_ztest_unit_test__<suite>__<test>``
    与 ``z_ztest_test_node_<suite>``。这是"镜像里到底有什么"的唯一权威，
    用来对构建期那一步做逐名强校验。

两边都输出同一种结构（``{suite: [test, ...]}``），可以直接逐名比对；
`compare()` 把差集摊成"缺失 / 多余 / 重复"三类，供构建期 FATAL 直接打印。

身份规则（与运行期 itest_casecap 一致）
-------------------------------------
``case_id`` 的规范串是 ``<app>/<core>/<suite>/<test>``，其中 ``<test>`` 在
"该套件只注册一个用例"时统一写 ``*``。这里只负责给出真实注册集合，token
的归一化与 case_id 计算仍在 model.py（两侧同一套判据）。
"""

import json
import os
import re
import shlex
import subprocess

REGISTRATION_SCHEMA = "itest-registration/2"
TABLE_SCHEMA = "itest-case-table/1"

# 预处理输出里，Z_TEST()/ZTEST()/ZTEST_USER()/ZTEST_F()/ZTEST_USER_F() 最终都
# 展开成同一个迭代器结构体初始化：
#   struct ztest_unit_test z_ztest_unit_test__<suite>__<test> __attribute__(...)
#         = { .test_suite_name = "<suite>", .name = "<test>", ... };
# 字段值才是运行期 ztest 读到的名字，所以以字段为准；符号名只用来交叉核对
# （防的是 ztest 宏下一版换了展开形态而我们静默读空）。
_PP_TEST_SYMBOL_RE = re.compile(
    r"\bz_ztest_unit_test__([A-Za-z0-9_]+?)__([A-Za-z0-9_]+)\b")
_PP_TEST_FIELD_RE = re.compile(
    r"\{\s*\.test_suite_name\s*=\s*\"([^\"]+)\"\s*,\s*\.name\s*=\s*\"([^\"]+)\"")
_PP_SUITE_RE = re.compile(
    r"\bz_ztest_test_node_([A-Za-z0-9_]+)\b")
_PP_SUITE_FIELD_RE = re.compile(r"\.name\s*=\s*\"([^\"]+)\"")
_PP_ZTEST_SUITE_STMT_RE = re.compile(r"\bZTEST_SUITE\s*\(")
_PP_ZTEST_CASE_STMT_RE = re.compile(r"(?<![A-Za-z0-9_])ZTEST[A-Z_]*\s*\(")

# ELF 符号表（nm 输出）里的注册符号。
_ELF_TEST_SYM = "z_ztest_unit_test__"
_ELF_SUITE_SYM = "z_ztest_test_node_"


def case_token(tests):
    """套件级用例列表 -> 结果表里的 test token 列表（与运行期同一判据）。

    只有一个用例时统一写 ``"*"``（运行期 itest_casecap 的 ``suite_is_single()``
    同样只看"这个套件注册了几个用例"）；多个用例时逐个用真实用例名；一个
    都没有就是没有行 —— 绝不合成一条。
    """
    tests = list(tests or [])
    if not tests:
        return []
    if len(tests) == 1:
        return ["*"]
    return tests


class Registration(object):
    """一套镜像的注册集合 + 出处。

    ``suites``: ``{suite: [test, ...]}``（已排序、已去重检查）。
    ``meta``:   ``{suite: {class/dispatch/drive/display/pack}}``，对核交换时
                渲染权威表要用到（套件属性只在声明侧有，注册侧只有名字）。
    ``source``: ``"preproc"`` / ``"elf"`` / ``"static"``，只用于日志与摘要。
    """

    def __init__(self, suites=None, source="", origin="", duplicates=None,
                 meta=None):
        self.suites = {}
        for suite, tests in (suites or {}).items():
            self.suites[suite] = sorted(dict.fromkeys(tests))
        self.source = source
        self.origin = origin or ""
        self.duplicates = sorted(duplicates or [])
        self.meta = dict(meta or {})

    # ---- 计数 ----
    @property
    def suite_count(self):
        return len(self.suites)

    @property
    def test_count(self):
        return sum(len(tests) for tests in self.suites.values())

    def tests_of(self, suite):
        return list(self.suites.get(suite) or [])

    def as_dict(self):
        return {suite: list(tests) for suite, tests in sorted(self.suites.items())}

    def empty(self):
        return not self.suites

    # ---- 序列化（对核交换用）----
    def to_doc(self, **extra):
        doc = {
            "schema": REGISTRATION_SCHEMA,
            "source": self.source,
            "origin": self.origin,
            "suites": self.as_dict(),
            "meta": {k: dict(v) for k, v in sorted(self.meta.items())},
            "suite_total": self.suite_count,
            "test_total": self.test_count,
            "duplicates": list(self.duplicates),
        }
        doc.update(extra)
        return doc


def _add(suites, suite, test, duplicates, where):
    got = suites.setdefault(suite, [])
    if test in got:
        duplicates.append("%s/%s (来自 %s)" % (suite, test, where))
        return
    got.append(test)


def parse_preprocessed(text, where=""):
    """从一份预处理输出里读注册集合。

    只认 ``struct ztest_unit_test`` / ``struct ztest_suite_node`` 的初始化行；
    同一文件里重复注册会被记进 ``duplicates``（运行期就是两条同 id 的用例）。
    """
    suites = {}
    duplicates = []
    seen_suites = []
    # LOCAL(810): GCC puts line markers (# 8 "file" 3 4) between a declaration
    # and its initializer, so a symbol and its ".test_suite_name"/".name"
    # fields can land on different lines.  Drop the markers, fold whitespace
    # and work one statement at a time.
    text = re.sub(r"(?m)^\s*#\s*\d+.*$", " ", text)
    text = re.sub(r"\s+", " ", text)
    for line in text.split(";"):
        if _ELF_TEST_SYM in line:
            sym = _PP_TEST_SYMBOL_RE.search(line)
            field = _PP_TEST_FIELD_RE.search(line)
            if field is not None:
                suite, test = field.group(1), field.group(2)
                if sym is not None and (sym.group(1), sym.group(2)) != (suite, test):
                    raise ValueError(
                        "注册解析自相矛盾（%s）：符号 %s__%s 与字段 %s/%s 不一致"
                        % (where, sym.group(1), sym.group(2), suite, test))
            elif sym is not None:
                suite, test = sym.group(1), sym.group(2)
            else:
                continue
            _add(suites, suite, test, duplicates, where)
        elif _ELF_SUITE_SYM in line:
            sym = _PP_SUITE_RE.search(line)
            field = _PP_SUITE_FIELD_RE.search(line)
            if sym is not None:
                name = sym.group(1)
                if field is not None and field.group(1) != name:
                    raise ValueError(
                        "套件注册解析自相矛盾（%s）：符号 %s 与字段 %s 不一致"
                        % (where, name, field.group(1)))
                seen_suites.append(name)
    return {
        "suites": {suite: sorted(set(tests)) for suite, tests in suites.items()},
        "duplicates": duplicates,
        "suite_symbols": sorted(set(seen_suites)),
    }


def _strip_to_preprocess(command):
    """把一条编译命令改成"同一个 TU 的预处理命令"。

    只摘掉输出与 ``-c``，其余（``-imacros autoconf.h`` / ``-I`` / ``-D`` /
    ``-std`` / ``-march`` …）一个字都不动 —— 这正是"反映实际编译条件"的来源。
    """
    return _rewrite_to_query(command, "-E")


def _strip_to_deps(command):
    """把一条编译命令改成"只输出依赖清单"（``-M``）。

    与 ``_strip_to_preprocess`` 同一套规则：依赖集合必须和真实编译用**同一组**
    ``-I`` / ``-D`` / ``-imacros``，否则拿它做对账就是第二手猜测。
    """
    return _rewrite_to_query(command, "-M")


def _split_command(command):
    r"""Split a compile_commands.json command line.

    LOCAL(810): on Windows CMake writes embedded quotes as \" and paths with
    backslashes.  POSIX backslashes (``C:\x\gcc.exe``)
    and then stripping the outer quotes leaves a dangling escape, so the
    compiler token does not exist and every ``--tables`` run fails.  Unescape
    the quotes first, then split on whitespace outside quotes and keep the
    backslashes intact.
    """
    if os.name == "nt":
        # LOCAL(810): CMake writes a macro value as -DFOO=\"path\".  The
        # escaped quotes are *literal* quotes that must survive into the token
        # (#include FOO needs a string literal); only an unescaped quote is a
        # structural quote and is removed.  Backslashes stay untouched.
        tokens = []
        cur = ""
        in_quote = False
        i = 0
        n = len(command)
        while i < n:
            ch = command[i]
            if ch == "\\" and i + 1 < n and command[i + 1] == '"':
                cur += '"'
                i += 2
                continue
            if ch == '"':
                in_quote = not in_quote
                i += 1
                continue
            if ch.isspace() and not in_quote:
                if cur:
                    tokens.append(cur)
                    cur = ""
                i += 1
                continue
            cur += ch
            i += 1
        if cur:
            tokens.append(cur)
        return tokens
    return shlex.split(command)


def _rewrite_to_query(command, flag):
    """把编译命令改成“只计算不产出”的查询命令（``-E`` 或 ``-M``）。

    ``-M`` 默认把结果写 stdout，但若命令里留着 ``-o <obj>`` 就会覆盖对象文件，
    所以输出开关一律摘掉（含 ``-oFILE`` 连写形式）；``-MF`` 目标同理。
    """
    tokens = _split_command(command)
    out = []
    skip_next = False
    for token in tokens:
        if skip_next:
            skip_next = False
            continue
        if token == "-o":
            skip_next = True
            continue
        if token.startswith("-o") and len(token) > 2:
            continue
        if token in ("-c", "-E", "-M", "-MM", "-MD", "-MMD",
                     "-MT", "-MQ", "-MF"):
            if token in ("-MT", "-MQ", "-MF"):
                skip_next = True
            continue
        out.append(token)
    out.append(flag)
    return out


def _entry_command(entry, src, errors):
    """从 compile_commands 条目里取出原封不动的编译命令文本。"""
    cmd = entry.get("command")
    if cmd:
        return cmd
    # CMake 也可以只给 arguments 列表（compile_commands v2 风格）。
    args = entry.get("arguments") or []
    if not args:
        errors.append("%s: 编译条目里既没有 command 也没有 arguments" % src)
        return None
    return " ".join(shlex.quote(a) for a in args)


def parse_make_deps(text):
    """解析 ``gcc -M`` 的 make 依赖输出，返回依赖的路径列表（保序去重）。

    只处理本工程会遇到的形式：``target: dep1 dep2 \\\n dep3``，路径里的空格
    用 ``\\ `` 转义。目标本身不是依赖，丢掉。
    """
    flat = text.replace("\\\r\n", " ").replace("\\\n", " ")
    deps = []
    for line in flat.splitlines():
        _, sep, body = line.partition(":")
        if not sep:
            continue
        cur = ""
        esc = False
        for ch in body:
            if esc:
                cur += ch
                esc = False
            elif ch == "\\":
                esc = True
            elif ch in " \t\r":
                if cur:
                    deps.append(cur)
                    cur = ""
            else:
                cur += ch
        if cur:
            deps.append(cur)
    return list(dict.fromkeys(deps))


def deps_from_compile_db(compile_db, src_paths):
    """用真实编译命令跑 ``-M``，返回**每个源文件实际读到的文件清单**。

    装配摘要的输入清单必须覆盖这份集合：编译器读了但清单里没有的文件，
    改它不会触发重装配，就是一个静默的增量洞。所以这里不猜 include 关系，
    直接问编译器。

    返回 ``(deps, missing, errors)``：``deps`` 是 ``{realpath(src): [abs…]}``。
    """
    with open(compile_db, "r", encoding="utf-8") as fh:
        entries = json.load(fh)
    by_file = {}
    for entry in entries:
        by_file.setdefault(os.path.realpath(entry.get("file", "")), entry)

    deps = {}
    missing = []
    errors = []
    done = set()
    for src in src_paths:
        real = os.path.realpath(src)
        if real in done:
            continue
        done.add(real)
        entry = by_file.get(real)
        if entry is None:
            missing.append(src)
            continue
        cmd = _entry_command(entry, src, errors)
        if cmd is None:
            continue
        try:
            proc = subprocess.run(_strip_to_deps(cmd),
                                  cwd=entry.get("directory") or None,
                                  capture_output=True, text=True, errors="replace")
        except OSError as exc:
            errors.append("%s: 无法执行编译器（%s）" % (src, exc))
            continue
        if proc.returncode != 0:
            errors.append("%s: 依赖计算失败（rc=%d）：%s"
                          % (src, proc.returncode, proc.stderr.strip()[:600]))
            continue
        files = []
        for item in parse_make_deps(proc.stdout):
            if not os.path.isabs(item):
                item = os.path.join(entry.get("directory") or "", item)
            item = os.path.realpath(item)
            if os.path.isfile(item):
                files.append(item)
        deps[real] = sorted(set(files))
    return deps, missing, errors


def from_compile_db(compile_db, src_paths, diag=None):
    """按真实编译命令预处理每个包源文件，返回 Registration。

    找不到某个源文件的编译条目 = 声明里的源码没有被编进镜像，直接报错，
    绝不退化成"大概没编"。
    """
    with open(compile_db, "r", encoding="utf-8") as fh:
        entries = json.load(fh)
    by_file = {}
    for entry in entries:
        by_file.setdefault(os.path.realpath(entry.get("file", "")), entry)

    suites = {}
    duplicates = []
    missing = []
    errors = []
    done = set()
    for src in src_paths:
        real = os.path.realpath(src)
        if real in done:
            continue
        done.add(real)
        entry = by_file.get(real)
        if entry is None:
            missing.append(src)
            continue
        cmd = _entry_command(entry, src, errors)
        if cmd is None:
            continue
        try:
            proc = subprocess.run(_strip_to_preprocess(cmd),
                                  cwd=entry.get("directory") or None,
                                  capture_output=True, text=True, errors="replace")
        except OSError as exc:
            errors.append("%s: 无法执行编译器（%s）" % (src, exc))
            continue
        if proc.returncode != 0:
            errors.append("%s: 预处理失败（rc=%d）：%s"
                          % (src, proc.returncode, proc.stderr.strip()[:600]))
            continue
        try:
            parsed = parse_preprocessed(proc.stdout, where=os.path.basename(src))
        except ValueError as exc:
            errors.append(str(exc))
            continue
        for suite, tests in parsed["suites"].items():
            for test in tests:
                _add(suites, suite, test, duplicates,
                     os.path.basename(src))
        duplicates.extend(parsed["duplicates"])

    if missing or errors:
        return Registration(suites, "preproc", compile_db, duplicates), missing, errors
    return Registration(suites, "preproc", compile_db, duplicates), [], []


def from_symbols(text, origin="nm"):
    """从 ``nm`` 输出文本里读注册集合（与 from_elf 同一套规则）。"""
    suites = {}
    duplicates = []
    suite_symbols = []
    for line in text.splitlines():
        parts = line.split()
        if not parts:
            continue
        name = parts[-1]
        if _ELF_TEST_SYM in name:
            rest = name.split(_ELF_TEST_SYM, 1)[1]
            bits = rest.split("__")
            if len(bits) != 2 or not bits[0] or not bits[1]:
                raise ValueError(
                    "ELF 符号 %r 无法拆成 suite__test（标识符里含 '__'？）" % name)
            _add(suites, bits[0], bits[1], duplicates, origin)
        elif _ELF_SUITE_SYM in name:
            suite_symbols.append(name.split(_ELF_SUITE_SYM, 1)[1])
    return Registration(suites, "elf", origin, duplicates), sorted(set(suite_symbols))


def from_elf(elf_path, nm="nm"):
    """从最终 ELF 的符号表读注册集合（权威）。"""
    proc = subprocess.run([nm, "--no-demangle", elf_path],
                          capture_output=True, text=True, errors="replace")
    if proc.returncode != 0:
        raise ValueError("nm 读取 %s 失败：%s" % (elf_path, proc.stderr.strip()[:400]))
    return from_symbols(proc.stdout, origin=elf_path)


def compare(expected, actual, names=("生成表", "ELF")):
    """逐名比对两套注册集合，返回可读的差异列表（空 = 完全一致）。

    比对的是 **token** 而不是裸名字：单用例套件两侧都归一化为 ``"*"``
    （运行期也只靠"这个套件注册了几条"判），否则一个只有一个用例的套件
    会因为名字不同而被误报为不一致。
    """
    problems = []
    exp, act = expected.suites, actual.suites
    for suite in sorted(set(exp) - set(act)):
        problems.append("%s 有套件 %r（%d 条用例），%s 里没有这个套件"
                        % (names[0], suite, len(exp[suite]), names[1]))
    for suite in sorted(set(act) - set(exp)):
        problems.append("%s 注册了套件 %r（%d 条用例），%s 没有它"
                        % (names[1], suite, len(act[suite]), names[0]))
    for suite in sorted(set(exp) & set(act)):
        e_raw, a_raw = list(exp[suite]), list(act[suite])
        e_tok, a_tok = case_token(e_raw), case_token(a_raw)
        if e_tok == a_tok:
            continue
        if len(e_raw) == 1 or len(a_raw) == 1:
            problems.append(
                "套件 %r 的用例条数不符（单用例套件归一化为 '*'）：%s %s vs %s %s"
                % (suite, names[0], e_raw, names[1], a_raw))
            continue
        missing = sorted(set(e_tok) - set(a_tok))
        extra = sorted(set(a_tok) - set(e_tok))
        if missing:
            problems.append("套件 %r 在 %s 里缺少用例 %s"
                            % (suite, names[1], ", ".join(missing)))
        if extra:
            problems.append("套件 %r 在 %s 里多出用例 %s"
                            % (suite, names[1], ", ".join(extra)))
    for dup in expected.duplicates:
        problems.append("%s 里重复注册：%s" % (names[0], dup))
    for dup in actual.duplicates:
        problems.append("%s 里重复注册：%s" % (names[1], dup))
    if expected.suite_count != actual.suite_count \
            or expected.test_count != actual.test_count:
        problems.append("计数不一致：%s %d 套件/%d 用例，%s %d 套件/%d 用例"
                        % (names[0], expected.suite_count, expected.test_count,
                           names[1], actual.suite_count, actual.test_count))
    return problems


def load(path):
    """读对核交换来的 registration.json（缺文件由调用方决定是不是 FATAL）。"""
    with open(path, "r", encoding="utf-8") as fh:
        doc = json.load(fh)
    if doc.get("schema") != REGISTRATION_SCHEMA:
        raise ValueError("%s: schema 不是 %r（收到 %r）"
                         % (path, REGISTRATION_SCHEMA, doc.get("schema")))
    return doc


def to_registration(doc, source=None):
    reg = Registration(doc.get("suites") or {}, source or doc.get("source") or "",
                       doc.get("origin") or "", doc.get("duplicates"),
                       doc.get("meta"))
    return reg
