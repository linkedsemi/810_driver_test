# Linkedsemi zephyr 提交门禁规则（F1–F11）

> **权威源**：仓库根 `.githooks_linkedsemi.py`。
> `临时文件/FEATURES.zh.md` 是同一套规则的功能/验收说明，对应分支 `linkedsemi_git_v4`
> 的 `soc/linkedsemi/git/` 实现。两者冲突时以脚本为准（安装方式、沙盒命名、入口参数
> 在后续版本有变化）。

## 0. 作用对象

- 只检查**作者邮箱以 `@linkedsemi.com` 结尾**的提交（小写比较）。
- 上游作者、`--author=` 指定的上游作者一律放行；门禁不会报错，只是跳过。
- `git merge`、`git revert`、`merge --squash`、rebase 内部回放不拦。
- 唯一逃生口是 git 自带的 `--no-verify`；CI 侧的 `--check-ci` 才是最终权威。

## 1. 规则全表

| 编号 | 规则 | 精确报错（`error: ` 之后） | 修复 |
|---|---|---|---|
| F1 | 只约束内部作者 | 无（不满足则静默跳过） | 无需处理；确认 `git config user.email` |
| F2 | 自由目录之外每次提交最多 1 个文件 | `only one file can be committed outside free directories, N found: <paths>` | 拆提交（见 §3） |
| F3 | 新增/改名路径禁止中日韩字符 | `chinese characters are not allowed in file names: <paths>` | `git mv` 改英文名；**文件正文中文允许** |
| F4 | 新增行缩进不得「空格在前、tab 在后」 | `<path>:<line>: mixed tabs and spaces in indentation` | 删掉 tab 前的空格（纯 tab 或纯空格都行）；tab 后的对齐空格（如 `\t  foo(a, b);`）与行内空格合法 |
| F5 | 新增行不得以 tab 或 space 结尾 | `<path>:<line>: trailing whitespace` | 去掉行尾空白 |
| F6 | 新增文件/改动末行必须以换行结尾 | `<path>: file does not end with a newline` | 文件末尾补换行；旧文件原本无换行且末行未改动则放行 |
| F7 | 提交标题至少 3 个英文单词 | `the commit message needs at least 3 english words, got N: <subject>` | 重写 subject；中文不算单词；空标题直接拦 |
| F8 | 明确放行 | — | revert / merge / squash / rebase 内部提交不拦 |
| F9 | 唯一逃生口 | — | 仅 `--no-verify`；不支持自定义环境变量 |
| F10 | 安装机制 | — | 当前：`bash .githooks_linkedsemi.py --install`；旧版：`soc/linkedsemi/git/CMakeLists.txt` |
| F11 | 报错形态 | — | 全部 `error: ` 前缀、全小写、一次列全、行号是改动后行号；最多 10 条，超出显示 `... and N more` |

### 行号与范围

- F3 只看路径（改名后的新路径也算），删除的路径不查。
- F4–F6 只看**新增行**（diff 的 `+` 行）；上下文行和删除行不查。
- F6 的判定：新增行之后紧跟 `\ No newline at end of file`。
- F2 统计该提交的**全部文件变更**：新增、修改、删除、重命名都算，重命名按新路径计。

## 2. 自由目录边界

```text
boards/  samples/  tests/  doc/
```

**只认这四个前缀**（大小写敏感，必须是仓库根开始的相对路径）。以下都算非自由：

- 根目录文件：`.gitignore`、`CMakeLists.txt`、`west.yml` 等
- `arch/`、`drivers/`、`soc/`、`kernel/`、`subsys/`、`include/`、`lib/`、`cmake/`、`scripts/`
- `dts/`、`modules/`、`share/`、`boards_extra/`（注意：`boards_extra/` 不以 `boards/` 开头）

FEATURES.zh.md 把自由目录叫“沙盒目录”，指的是同一组前缀，不是额外目录。

## 3. 提交拆分

规则：**每个提交 = 任意多个自由目录文件 + 最多 1 个非自由文件。**

拆法（暂存区，可逆）：

```bash
git reset                                  # 只取消暂存
git add -A -- soc/foo.c boards/bar.dts     # 1 个非自由 + 任意自由
git commit -m "soc: update foo driver"
git add -A -- soc/baz.c
git commit -m "soc: update baz driver"
git add -A -- <剩余自由目录文件>
git commit -m "boards: sync board files"
```

已提交的违规（`BASE..HEAD`）需要重写历史：

```bash
git reset --soft <BASE>     # 改动全部回到暂存区；后续历史被重写
# 再按上面的方式逐组 commit
git push --force-with-lease origin HEAD    # 先确认
```

注意：

- `git reset --soft` / `git reset` 是可逆的（`git reflog` 可找回）；仍应先说明再执行。
- 本工作区默认 deny `git commit` 与 `git push`；commit 只能在用户明确授权后按
  SKILL §0.5 临时打开并恢复，push 永久只给命令。
- 不要在 deny 生效时用 `git cherry-pick` / wrapper 变相建提交——那是绕过用户权限决定。

## 4. 提交信息（F7）

判据是 `WORD_PATTERN = [A-Za-z][A-Za-z0-9_.'-]*`，只在**首行非空且未被注释**的 subject 上找。

| subject | 英文单词数 | 结果 |
|---|---|---|
| `fix bug` | 2 | 拦 |
| `fix: bug` | 2 | 拦 |
| `soc: update otbn driver` | 4 | 过 |
| `ci: fix bug` | 3（`ci` 也算） | 过 |
| `修复驱动问题` | 0 | 拦 |
| 空 | 0 | 拦 |

`-m` / `-F` 提交时 cleanup 模式是 whitespace，`#` 开头的标题是真实内容，不会被当注释掉。

## 5. 已知缺口（FEATURES.zh.md §四）

| 缺口 | 后果 | 对策 |
|---|---|---|
| `git rebase -i` 的 squash/fixup | 任何 hook 都否决不了，可把两个单文件提交压成双文件提交 | CI 侧 `commit-rules` 兜底 |
| `git am` | 不跑 commit-msg / prepare-commit-msg，F7 不生效 | review 或 CI |
| `git cherry-pick` / `git am` | 没有 `--no-verify` | 等价写法：`-n` / `apply --index` + `git commit --no-verify` |
| 纯客户端机制 | 未构建的克隆、`--no-verify` 都能绕过 | CI / pre-receive 才是最终权威 |

## 6. CI 侧如何选范围

`.gitlab-ci.yml` 只有一个作业：

```yaml
commit-rules:
  stage: gate
  variables:
    GIT_DEPTH: "0"
  script:
    - python .githooks_linkedsemi.py --check-ci
```

`--check-ci` 的选范围顺序：

1. 必须有 `CI_COMMIT_SHA`（没有则报 `--check-ci needs CI_COMMIT_SHA`）。
2. `CI_MERGE_REQUEST_DIFF_BASE_SHA`（MR 管道）→ 查 `base..HEAD`。
3. 否则 `CI_COMMIT_BEFORE_SHA`（分支管道），且不是全 0、不等于 head → 查 `before..head`。
4. 都没有 → 只查 `head` 这一条。

`--check-range` 内部用 `git rev-list --no-merges --reverse BASE..HEAD`，合并提交天然跳过。

## 7. 验收脚本

FEATURES.zh.md §三 的 `bash /data/hunter/work/git_hook/acceptance.sh`（目标 `pass=101 fail=0`）
是 Linux 环境路径，**不要在本机（Windows）尝试运行**；本机校验用仓库脚本本身。
