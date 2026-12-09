---
name: session-sync
description: 会话历史备份 / 恢复 / 跨机迁移（Claude Code 项目缓存）。当用户说「同步 session」「备份会话」「恢复会话」「拉取 session」「换机保留上下文」，或需要把某个 jsonl 会话归档到 work-flow 时使用。
---

# 会话历史同步（session-sync）

把 home 端的 Claude Code 项目缓存（可选 qodercli）镜像到独立备份目录，
供多 checkout / 换机器 / 任务归档使用。

## 安全模型

| 操作 | 方向 | 覆盖策略 |
|---|---|---|
| `backup` | home → backup | 备份侧覆盖（home 是源）；**不改 home** |
| `restore` | backup → home | **默认不覆盖**；`--force` 才覆盖，且先快照 |
| `sync` | backup 然后 restore | restore 默认不覆盖 |

- 脚本**不删除任何文件**。
- `--force` 的快照写到 `<backup>/.pre-restore/<时间戳>/`。
- 所有命令支持 `--dry-run`。

## 配置

| 变量 | 默认 | 说明 |
|---|---|---|
| `SESSION_BACKUP_ROOT` | `${PROJECT_ROOT:-$HOME}/.session-backup` | 备份根 |
| `SESSION_PROJECT_FILTER` | `zephyr4-0` | 只同步项目目录名含该子串的会话 |
| `CLAUDE_HOME` | `$HOME/.claude/projects` | Claude Code 缓存 |
| `QODER_HOME` | `$HOME/.qoder/projects` | qodercli 缓存（缺失自动跳过） |

**任务归档**：把本次任务相关会话写进 work-flow：

```bash
SESSION_BACKUP_ROOT="<target>/work-flow/sessions" \
  bash .claude/skills/session-sync/scripts/backup.sh --session <SID>
```

> **优先用 `tools/session_bind.py`**：创建 workflow 时自动绑定并归档到
> `tasks/<task>/sessions/`，之后由 Stop hook 每轮增量归档，不需要手动找 SID。
> 本 skill 的 `backup.sh` 用于**非任务**场景（全量备份 / 跨机迁移 / 手工指定 SID）。

全量备份仍用外部 `.session-backup/`，避免仓库变胖。

## 命令

```bash
S=.claude/skills/session-sync/scripts
bash $S/backup.sh --dry-run
bash $S/backup.sh --session <SID>
bash $S/restore.sh --dry-run
bash $S/sync.sh
```

`<SID>` = jsonl 文件名（不含 `.jsonl`）。

## 退出码

0 成功（含良性空操作）；1 `--session` 的 SID 找不到；2 参数错误 / 不安全备份根。

## 边界

- 只做文件级复制，不解析 / 合并分叉会话。
- 同一 SID 两侧都有时，restore 默认保留本机；`--force` 以备份为准。
- 与 `memory` 的分工：本 skill 搬原始 jsonl；`memory` 做任务级检索/记录。
