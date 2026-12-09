---
name: memory
description: 历史任务与会话检索 / 记录（claude-mem 优先，work-flow 为 fallback）。当用户问「之前做过吗」「这个改动会影响哪里」「上次怎么做的」，或任务开始需要跨会话上下文时使用。
---

# 记忆与历史检索（memory）

## 分层

| 层 | 内容 | 载体 |
|---|---|---|
| 情节记忆 | 历史会话的观察 / 决策 / 踩坑 | claude-mem MCP |
| 工作流历史 | 任务影响面 / 结论 / 证据 | `work-flow/tasks/**/manifest.json` |
| 语义知识 | 可复用结论 | `knowledge/` |
| 原始会话 | jsonl | `.session-backup/` / `work-flow/sessions/` |

## 命令

```bash
python tools/memory.py search --query dma
python tools/memory.py impact --files zephyr/drivers/dma/dma.c
python tools/memory.py impact --cases case_default
python tools/memory.py record --task work-flow/tasks/<dir> --text "..."
```

- 优先使用 claude-mem MCP（`mcp__plugin_claude-mem_mcp-search__search`）；
  不可用时用上面的 fallback（本轮已出现 `fetch failed`）。
- `impact` 结果用于分级：同文件 / 同 case 有回归史 → 升一级。
- `record` 只写任务 observation；**禁止凭据 / 密钥 / 隐私**，脚本会拒绝
  `password=` / `token=` 等文本。

## 任务契约

- **创建时自动关联**：`python index.py workflow new ... --files ... --cases ... --query ...`
  会检索历史任务与 `knowledge/`，写入 `manifest.json` 的 `related` /
  `related_knowledge`，并在 `plan.md` 追加「自动关联（创建时）」。
  任务有明确产品线归属时加 `--group <line>`（如 `810` / `910`），落到
  `tasks/<group>/<date>-<slug>/`；没有归属就不加，保持扁平布局。
- **会话绑定**：`workflow new` 默认把本会话绑定到新任务，并把此前对话归档到
  `tasks/<task>/sessions/`；之后由 Stop hook 增量归档。查绑定用
  `python tools/session_bind.py --root . status`，手动补档用 `... sync`。
  用户说「创建一个 workflow」就是走这条链，不需要另建目录。
- 开始（T1+）：runner 再按实际改动跑 `impact`，命中任务写入 `plan.md`
  「运行时关联」；同文件 / 同 case 有回归史 → tier 升一级。
- 结束：`record` 一条精简 observation，并链接 `work-flow/tasks/.../report.md`；
  `workflow close --files/--cases` 补齐影响面，供下一次检索。
- keeper 定期把高价值 observation 晋升到 `knowledge/`；旧结论标
  `superseded` / `retracted`。
