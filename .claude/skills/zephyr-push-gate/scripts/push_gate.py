#!/usr/bin/env python3
"""Read-only pre-push checker for the Linkedsemi zephyr commit gate.

Resolves the commit range a push would send, runs the repository's own gate
over that range and over the index, then prints a fix-oriented summary.

It never changes git state: no reset, no add, no commit, no push. --plan-split
only prints the commands that a human can review and run.

Examples:
    python push_gate.py --repo <zephyr repo root>
    python push_gate.py --repo . --base origin/linkedsemi
    python push_gate.py --repo . --plan-split
    python push_gate.py --repo . --json
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shlex
import subprocess
import sys

FREE_DIRS = ("boards/", "samples/", "tests/", "doc/")

# needle in the gate message -> (rule id, repair hint)
ERROR_HINTS = (
    ("chinese characters are not allowed", "F3",
     "rename with git mv; file content may stay Chinese"),
    ("trailing whitespace", "F5",
     "strip trailing spaces/tabs from that added line"),
    ("mixed tabs and spaces", "F4",
     "replace the space-before-tab indentation with tabs"),
    ("file does not end with a newline", "F6",
     "append a trailing newline"),
    ("only one file can be committed outside", "F2",
     "split the commit; free dirs are boards/, samples/, tests/, doc/"),
    ("needs at least", "F7",
     "rewrite the subject to at least three English words"),
)

GATE_CANDIDATES = (
    ".githooks_linkedsemi.py",
    "soc/linkedsemi/git/pre-commit",
)


def configure_streams():
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def run(args, cwd):
    return subprocess.run(
        args, cwd=cwd, capture_output=True, text=True,
        encoding="utf-8", errors="replace")


def git(repo, *args, check=True):
    result = run(["git", *args], repo)
    if check and result.returncode != 0:
        raise SystemExit("git %s failed: %s"
                         % (" ".join(args), result.stderr.strip()))
    return result.stdout.strip()


def find_repo(path):
    path = os.path.abspath(path or os.getcwd())
    result = run(["git", "rev-parse", "--show-toplevel"], path)
    if result.returncode != 0:
        raise SystemExit("not inside a git working tree: %s" % path)
    return result.stdout.strip()


def find_gate(repo):
    for rel in GATE_CANDIDATES:
        candidate = os.path.join(repo, rel)
        if os.path.isfile(candidate):
            return candidate
    return ""


def resolve_base(repo, base, target):
    """Return (base_ref, how). Mirrors what CI would compare against."""
    if base:
        return base, "explicit"
    upstream = git(repo, "rev-parse", "--abbrev-ref",
                   "--symbolic-full-name", "@{u}", check=False)
    if upstream:
        return upstream, "upstream"
    for ref in (target, "origin/linkedsemi", "origin/main"):
        if not ref:
            continue
        if run(["git", "rev-parse", "--verify", "--quiet", ref], repo).returncode != 0:
            continue
        return git(repo, "merge-base", "HEAD", ref), "merge-base with %s" % ref
    raise SystemExit("cannot resolve a base; pass --base <ref> "
                     "(for example origin/linkedsemi)")


def commit_rows(repo, base):
    shas = [line for line in git(
        repo, "rev-list", "--no-merges", "--reverse",
        "%s..HEAD" % base).splitlines() if line]
    rows = []
    for sha in shas:
        info = git(repo, "show", "-s", "--format=%h%x09%ae%x09%s", sha)
        parts = info.split("\t", 2)
        while len(parts) < 3:
            parts.append("")
        short, author, subject = parts
        rows.append({
            "sha": short,
            "author": author,
            "subject": subject,
            "linkedsemi": author.lower().endswith("@linkedsemi.com"),
        })
    return rows


def run_gate(repo, gate, args):
    result = run([sys.executable, gate, *args], repo)
    errors = [line[len("error: "):] for line in result.stderr.splitlines()
              if line.startswith("error: ")]
    return result.returncode, errors, result.stdout.strip()


def classify(message):
    for needle, rule, hint in ERROR_HINTS:
        if needle in message:
            return rule, hint
    return "?", "inspect the message manually"


def parse_name_status(repo, git_args):
    """[(new_path, [paths_to_stage], status)] for the index."""
    fields = run(["git", *git_args], repo).stdout.split("\0")
    changes = []
    index = 0
    while index + 1 < len(fields):
        status = fields[index]
        if not status:
            break
        if status[0] in "RC" and index + 2 < len(fields):
            old, new = fields[index + 1], fields[index + 2]
            changes.append((new, [old, new], status))
            index += 3
        else:
            path = fields[index + 1]
            changes.append((path, [path], status))
            index += 2
    return changes


def commit_message(path):
    """A placeholder subject that already satisfies F7 (>= 3 English words)."""
    base = path.rsplit("/", 1)[-1].lstrip(".")
    scope = path.split("/", 1)[0].lstrip(".") if "/" in path else "repo"
    stem = re.sub(r"[^A-Za-z0-9]+", " ", base).strip() or "file"
    scope = re.sub(r"[^A-Za-z0-9]+", "", scope) or "repo"
    return "%s: update %s" % (scope, stem)


def plan_split(repo):
    changes = parse_name_status(repo, ["diff", "--cached", "--name-status", "-z"])
    if not changes:
        return ["# nothing is staged, nothing to split"]

    free = []
    non_free = []
    for path, stage_paths, _status in changes:
        (non_free if not path.startswith(FREE_DIRS) else free).append(stage_paths)

    def stage_cmd(paths):
        return "git add -A -- " + " ".join(shlex.quote(p) for p in paths)

    lines = [
        "# Review before running. 'git reset' only unstages; the working tree is kept.",
        "# It assumes the index already holds exactly the change set you want to commit.",
        "git reset",
    ]
    for paths in non_free:
        lines.append(stage_cmd(paths))
        lines.append('git commit -m "%s"' % commit_message(paths[-1]))
    if free:
        lines.append(stage_cmd([p for group in free for p in group]))
        lines.append('git commit -m "boards: sync free directory files"')
    return lines


def render_human(data):
    out = []
    out.append("repo   : %s" % data["repo"])
    out.append("gate   : %s" % (data["gate"] or "NOT FOUND"))
    out.append("range  : %s..HEAD (%d non-merge commit(s), %d by @linkedsemi.com)"
               % (data["base"], data["commit_count"], data["checked_count"]))
    out.append("")

    if data["gate_missing"]:
        out.append("[gate] no gate script found; check references/rules.md by hand")
    else:
        if data["staged_checked"]:
            out.extend(_render_section("[index]", data["staged_errors"]))
        else:
            out.append("[index] skipped")
        out.extend(_render_section("[range]", data["range_errors"]))
        if data["range_summary"]:
            out.append("        " + data["range_summary"])

    if data["commits"]:
        out.append("")
        out.append("commits pushed by this range:")
        for row in data["commits"]:
            mark = "checked" if row["linkedsemi"] else "skipped (not @linkedsemi.com)"
            out.append("  %s  %s  %s" % (row["sha"], mark, row["subject"]))

    if data["split_plan"] is not None:
        out.append("")
        out.append("suggested split plan:")
        out.extend("  " + line for line in data["split_plan"])

    if data["ok"]:
        out.append("")
        out.append("result : clean, safe to push")
    elif not data["gate_missing"]:
        out.append("")
        out.append("result : %d violation(s), fix before pushing"
                   % len(data["staged_errors"] + data["range_errors"]))
    return "\n".join(out)


def _render_section(label, errors):
    if not errors:
        return ["%s OK" % label]
    lines = ["%s %d violation(s)" % (label, len(errors))]
    for message in errors:
        rule, hint = classify(message)
        lines.append("  %s  %s" % (rule, message))
        lines.append("        -> %s" % hint)
    return lines


def main(argv=None):
    configure_streams()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--repo", default=".", help="path inside the zephyr repo")
    parser.add_argument("--base", default="", help="base ref/commit; default: upstream or merge-base")
    parser.add_argument("--target", default="origin/linkedsemi",
                        help="merge target for a branch without upstream (default: origin/linkedsemi)")
    parser.add_argument("--no-staged", action="store_true", help="skip the index check")
    parser.add_argument("--plan-split", action="store_true", help="print a commit-splitting plan")
    parser.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    args = parser.parse_args(argv)

    repo = find_repo(args.repo)
    gate = find_gate(repo)
    base, base_how = resolve_base(repo, args.base, args.target)
    commits = commit_rows(repo, base)
    checked = sum(1 for row in commits if row["linkedsemi"])

    data = {
        "repo": repo,
        "gate": gate,
        "gate_missing": not gate,
        "base": base,
        "base_how": base_how,
        "commit_count": len(commits),
        "checked_count": checked,
        "commits": commits,
        "staged_checked": False,
        "staged_errors": [],
        "range_errors": [],
        "range_summary": "",
        "split_plan": None,
    }

    if gate:
        if not args.no_staged:
            data["staged_checked"] = True
            _code, errors, _out = run_gate(repo, gate, ["pre-commit"])
            data["staged_errors"] = errors

        _code, errors, summary = run_gate(
            repo, gate, ["--check-range", "%s..HEAD" % base])
        data["range_errors"] = errors
        data["range_summary"] = summary
    else:
        _code, errors, summary = 2, [], ""

    if args.plan_split:
        data["split_plan"] = plan_split(repo)

    data["ok"] = (bool(gate)
                  and not data["staged_errors"]
                  and not data["range_errors"])

    if args.json:
        print(json.dumps(data, ensure_ascii=False, indent=2))
    else:
        print(render_human(data))

    if data["gate_missing"]:
        return 2
    return 0 if data["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
