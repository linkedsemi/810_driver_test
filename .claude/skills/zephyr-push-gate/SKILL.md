---
name: zephyr-push-gate
description: zephyr 仓库提交/推送门禁排查与推送（.githooks_linkedsemi.py 的 commit gate，规则 F1–F11）。本地复现 CI 的 commit-rules、按报错定位违规、给出拆分提交命令；提交权限默认关闭、仅在用户明确要求时人工临时打开并在完成后恢复；push 永久禁止，只给命令。当用户要推送 zephyr、push 或 MR 被 commit-rules 拦、准备提交一批改动、问「为什么推不上去」，或提到 FEATURES.zh.md / commit gate / .githooks_linkedsemi.py 时使用。
---

# zephyr 推送门禁排查与推送

## 快速认知

- **何时调用**：zephyr 仓库要提交/推送，或 CI 的 `commit-rules` 失败时。
- **门禁真身**：仓库根 `.githooks_linkedsemi.py`（旧分支可能在 `soc/linkedsemi/git/`）。
- **核心规则**：自由目录之外**每次提交最多 1 个文件**；另有 5 条内容/信息规则。
- **本工作区权限**：`.claude/settings.json` 默认 deny `Bash(git commit *)` 和
  `Bash(git push *)`。提交权限只在用户明确要求时**临时打开**，该批提交完成后
  必须立即恢复为 deny（见 §0.5）。push 权限**永久 deny**：只给命令，不执行。
- **MR 默认目标分支**：`origin/linkedsemi`，不是 `main`。

## 0. 定位

```bash
cd <zephyr 仓库根>
git rev-parse --show-toplevel
ls .githooks_linkedsemi.py .gitlab-ci.yml
```

- 根脚本存在 → 用它，所有入口见 `python .githooks_linkedsemi.py --help`。
- 只有 `soc/linkedsemi/git/pre-commit` → 旧版安装方式，规则相同；同样可跑
  `python soc/linkedsemi/git/pre-commit --check-range BASE..HEAD`。
- 两者都没有 → 按 `references/rules.md` 人工核对，并提示用户该分支没有门禁脚本。

## 0.5 提交权限：默认关闭，用户授权后临时打开

默认配置在**工作区根**：

```text
<工作区根>/.claude/settings.json      # 本工作区：D:/zephyr4_0/.claude/settings.json
```

本 skill §0 的 zephyr 命令通常在 `<工作区根>/zephyr/` 执行，该目录下**没有**
`.claude/settings.json`；§0.5 的命令必须显式使用工作区根路径，或先 `cd`
到工作区根。

```json
"deny": [
  "Bash(git commit *)",
  "Bash(git commit)",
  "Bash(git -C * commit *)",
  "Bash(git -C * commit)",
  "Bash(git push *)",
  "Bash(git push)",
  "Bash(git -C * push *)",
  "Bash(git -C * push)"
]
```

**只有用户明确要求提交时**才走下面的流程；push 不在可打开范围内。

1. **备份并记录哈希**（在工作区根执行）
   ```bash
   cd <工作区根>
   cp .claude/settings.json .claude/.settings.json.commit-bak
   sha256sum .claude/settings.json .claude/.settings.json.commit-bak
   ```
2. **移除 commit deny**：
   - **默认由用户手动编辑**，或通过 `/permissions` 确认；
   - agent **不得**在用户未明确授权时自行剥离 deny；
   - 若用户已在本次对话中明确授权“提交这批”，agent 可代为执行一次
     临时移除，但必须在同一次操作内恢复。
   - 只删四条 `Bash(git commit...)` / `Bash(git -C * commit...)`；
     `git push` 的四条 deny **必须保留**。
3. **校验 JSON**：
   ```bash
   python -m json.tool .claude/settings.json >/dev/null || echo BAD_JSON
   ```
4. **按 F2 逐文件提交**（见 §3），每笔完成后跑 §4 的门禁校验。
5. **立即恢复**：无论成功失败，最后都必须
   ```bash
   cd <工作区根>
   cp .claude/.settings.json.commit-bak .claude/settings.json
   sha256sum .claude/settings.json          # 必须与第 1 步一致
   rm .claude/.settings.json.commit-bak
   ```
   若窗口期内还有其它 settings 改动，不要整文件覆盖；应只反向补回
   四条 commit deny 并重新校验 JSON。
   若中途被打断，下一次先检查 `.commit-bak` 是否存在并执行恢复，再继续。

**Auto mode 注意**：Claude Code 的权限分类器会拒绝“脚本自动剥离 deny 再执行
git commit”的写法（属于权限绕过）。因此：
- 临时开关必须由用户在权限提示/人工编辑中确认，或在非 auto mode 下执行；
- **不要**用 wrapper、`python -c`、`git cherry-pick` 等方式在 deny 生效时执行提交；
- 若当前会话仍拒绝 commit，停止并让用户处理开关，不要反复重试。

**边界说明**：这 8 条 deny 是**防误触**，不是安全边界；workspace 的 `allow`
仍包含裸 `Bash`，`git -c ... commit`、`command git commit`、`sh -c "git commit"`
等变体不在规则内。不要把它当权限沙箱依赖。

## 1. 分清两种“待推送内容”

| 内容 | 在哪 | 检查命令 |
|---|---|---|
| 已暂存、未提交 | index | `python .githooks_linkedsemi.py pre-commit` |
| 已提交、未推送 | `BASE..HEAD` | `python .githooks_linkedsemi.py --check-range BASE..HEAD` |

两者都要查：CI 只查提交，但用户通常先卡在本地提交。

**BASE 怎么定**：

- 有 upstream：`git rev-parse --abbrev-ref --symbolic-full-name @{u}` → 用该 ref。
- 新分支 / 无 upstream：`git merge-base HEAD origin/linkedsemi`。
- MR 管道：CI 用 `CI_MERGE_REQUEST_DIFF_BASE_SHA`（与目标分支的 merge-base）。
- 分支管道：CI 用 `CI_COMMIT_BEFORE_SHA`（推送前的分支顶端）。
- 拿不到 base（新分支、force push）：CI 只查 `CI_COMMIT_SHA` 这一条。

**推荐直接用本 skill 的脚本**（自动解析 base、同时查 index 与提交范围、按规则归类报错）：

```bash
python <skill 目录>/scripts/push_gate.py --repo <zephyr 仓库根>
```

需要拆分暂存区时加 `--plan-split`，它会打印 `git reset` + 逐组 `git add`/`git commit` 的命令。
加 `--json` 取结构化结果。脚本只读，不改 git 状态。

## 2. 读报错 → 修复

完整规则表、精确报错文本和修复手法见 `references/rules.md`。速记：

| 报错片段 | 规则 | 修法 |
|---|---|---|
| `only one file can be committed outside free directories` | F2 | 拆提交；自由目录不限文件数 |
| `chinese characters are not allowed in file names` | F3 | `git mv` 改英文名；**正文中文允许** |
| `mixed tabs and spaces in indentation` | F4 | 只报「缩进里空格在前、tab 在后」；tab 后的对齐空格是 zephyr 常规写法，不报 |
| `trailing whitespace` | F5 | 去掉该行行尾空格/tab |
| `file does not end with a newline` | F6 | 文件末尾补换行 |
| `needs at least 3 english words` | F7 | 重写标题；中文不算单词 |

修 F4/F5/F6 时**不要用 Git Bash 的 `sed -i`**：它会把 CRLF 转成 LF，diff 变全文件重写。
优先用 Edit 工具逐行改；必须批量时用 Python 按字节读写、保留原行尾。

## 3. 拆分提交（F2 是最常见的拦法）

自由目录只有四个：`boards/`、`samples/`、`tests/`、`doc/`。其余路径（含根目录的
`.gitignore`、`arch/`、`drivers/`、`soc/`、`kernel/`、`subsys/`、`include/`、`cmake/`、
`scripts/` 等）每个提交最多 1 个。删除和重命名也算文件变更。

规则组合：**每个提交 = 任意多个自由目录文件 + 最多 1 个非自由文件**。

已暂存未提交时，最省事的做法：

```bash
git reset                      # 只取消暂存，不动工作区（可逆）
git add -A -- soc/foo.c boards/bar.dts     # 1 个非自由 + 任意自由文件
git commit -m "soc: update foo driver"     # 注意标题 ≥3 个英文单词
git add -A -- soc/baz.c
git commit -m "soc: update baz driver"
git add -A -- <剩余自由目录文件>
git commit -m "boards: sync board files"
```

已经提交在 `BASE..HEAD` 里违反 F2 时，只能重写历史：

```bash
git reset --soft <BASE>        # 保留所有改动在暂存区；会重写后续历史
# 再按上面的方式逐组 commit
```

重写后推送必须 `--force-with-lease`，且**先征得用户同意**。

## 4. 重新校验

```bash
python .githooks_linkedsemi.py pre-commit                 # 期望无输出、退出码 0
python .githooks_linkedsemi.py --check-range BASE..HEAD   # 期望 "N of M commit(s) ... no violation"
```

报错被截断成 `error: ... and N more` 时，先修前 10 条再重跑（脚本最多列 10 条）。

提交信息可以先单独验，不必真提交：

```bash
printf 'soc: update otbn driver\n' > /tmp/msg.txt
python .githooks_linkedsemi.py commit-msg /tmp/msg.txt
```

## 5. 推送

**push 权限永久 deny（`Bash(git push *)` 等），agent 不执行 push，也不临时打开。**
确认分支名、范围非空、门禁清零后，把下面的命令交给用户执行：

```bash
git push origin HEAD                  # 常规
git push --force-with-lease origin HEAD   # 只有重写过历史、且用户同意时
```

用户要「推并建 MR」时，可用 GitLab push options（只在远端支持时生效）：

```bash
git push -o merge_request.create -o merge_request.target=linkedsemi \
         -o merge_request.title="<title>" origin HEAD
```

**推送本身被拒**（不是 CI 失败）时，先读原文再判断：

| 报错 | 含义 | 处理 |
|---|---|---|
| `non-fast-forward` / `fetch first` | 远端有新提交 | 先 `git fetch` + `git rebase origin/<branch>`，再推 |
| `protected branch` | 分支受保护 | 改推特性分支，走 MR 到 `linkedsemi` |
| `pre-receive hook declined` | 服务端钩子拒绝 | 按服务端提示；本地门禁管不到它 |

推送后 CI 会跑作业 `commit-rules`（`.gitlab-ci.yml` → `python .githooks_linkedsemi.py --check-ci`）。
要复现 CI 的判定，按 §1 的 BASE 规则用 `--check-range`；或直接喂环境变量：

```bash
CI_COMMIT_SHA=$(git rev-parse HEAD) \
CI_COMMIT_BEFORE_SHA=$(git rev-parse @{u}) \
python .githooks_linkedsemi.py --check-ci
```

MR 目标分支默认 `linkedsemi`。用 `git merge-base HEAD origin/linkedsemi` 确认，
**不要**因为仓库默认分支是 `main` 就选 `main`。

## 6. 不要做

- 不要把 `--no-verify` 当解决方案：CI 的 `--check-ci` 仍会拦，只是把失败推迟到流水线。
- 不要在 deny 生效时用 `git commit` / `git cherry-pick` / wrapper 绕过；临时窗口内只做用户批准的提交与分支同步。
- 不要执行 `git push`（永久 deny）；只把命令交给用户。
- 不要默认 force push；重写历史后也必须先确认。
- 不要用 Git Bash `sed -i` 批量改空白（CRLF 会被剥掉）。
- 不要在本机跑 FEATURES.zh.md 里的验收脚本（`/data/hunter/work/git_hook/acceptance.sh` 是 Linux 路径）。
- 不要把非 `@linkedsemi.com` 作者的提交当成违规——门禁会直接跳过它们。

## 参考

- `references/rules.md` — F1–F11 全表、精确报错、自由目录边界、已知缺口。
- `scripts/push_gate.py` — 自动解析 BASE、跑 index + 范围检查、按规则归类、可选拆分计划。

## 链路
> **输入**← zephyr 仓库的待提交 / 待推送改动 · **输出**→ 门禁结论 + 拆分提交命令（推送由用户确认后执行）· **相关**→ `skill-orchestrator`（作为任务收口环节时）
