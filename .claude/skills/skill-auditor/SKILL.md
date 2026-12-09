---
name: skill-auditor
description: Skill 库完整性自检。clone/pull/迁移/新增 skill/定期体检时调用：先跑 `index.py --check`，再查链接层、agents 副本、knowledge 索引、环境模板与文档一致性。
---

# Skill 库完整性自检

## 0. 第一项：索引器自检

```bash
python index.py --check
```

非零即停。它覆盖：链接缺失 / 孤儿 / 断链、agents 副本与 sha256、状态文件、
活跃 skill/agent 的宿主硬编码。

## 1. 链接层

- `skills/` 条目 == 当前平台模板 `envs/platforms/<platform>.yaml` 的 `skills`
  scope 并集（core + 平台专属）。
- 每条是链接且可解析；无孤儿、无断链。
- 增删 / 改名 skill 后跑 `python index.py --ensure`。

## 2. Agents 副本

- `agents/*.md` == `lib/<scope>/agents/` 的受控副本（仅带 frontmatter 的 agent）。
- `routing/*.md` == `lib/<scope>/routing/` 的受控副本；与 agents 分开，不参与 README。
- 两个目录各有一份 `.manifest.json`，sha256 与源文件一致。
- `agents/README.md` 由 `index.py` 生成，7 个 agent 齐全、无空字段。

## 3. Knowledge

- `knowledge/index.md` 由 `index.py` 生成。
- `knowledge/core/<域>/README.md` 存在；正文不含宿主绝对路径。

## 4. 环境与文档

- `envs/{platforms,hosts,toolchains}` 结构齐全；`envs/hosts/user.local.yaml`
  只放本机值，不复制进受控文件。
- `docs/environments.md`、`docs/tools.md`、`CLAUDE.md` 的启用集 / agent 清单
  与模板一致。
- 被引用的 agent / skill / script / hook 必须存在（`test -e`）。

## 5. 测试

```bash
python -m unittest discover -s tools/indexer/tests -t .
```

## 6. 报告

输出：通过项 / 失败项（file:line + 修复命令）/ 假设。不要直接 commit。
