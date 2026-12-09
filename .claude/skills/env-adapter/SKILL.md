---
name: env-adapter
description: 环境判定 + 路由入口。当前环境新迁入 / 不确定 / 非当前环境时调用：探测环境与 `.claude/skills` 可见集、判定库体是否接好（index.py / docs/environments.md / lib/）、路由到对应 skill。建骨架/模板由 keeper，生成由 claude_start。
---

# env-adapter —— 环境判定 + 路由 + 通用入口

让 skill 库内容"迁到哪个环境都能直接用"。**skill 在自己被发现前无法自我安装**，所以本 skill
是新环境的第一个落点：只要先有它，就能判定环境、查清库体接没接好、并把后续路由指出去。

## 什么时候调本 skill

- 在**其它环境**（其他 MCU / zephyr / linux 工程）做调试，需要方法学 / 领域知识 / 外部能力目录；
- 当前环境不确定、不知道该调哪个 skill —— 先调本 skill 盘点；
- 新工程刚接上库，想确认**接线是否完整**（skill 是否都可见）。

> **要"从零接一个新环境"**（建 `lib/<env>/` 骨架、归类 skill、跑 index.py --ensure、登记 `docs/environments.md`）
> → 那属于**环境引导**，走 `keeper` 的 Runbook A，不是本 skill。本 skill 负责**判定与路由**。

## §0 判环境（先定主入口）

| 环境信号（按当前目录/工程特征） | 类型 | 主入口 |
|---|---|---|
| 目录含 `projects/*_test` 等工程结构 | 该环境驱动测试 | **<env>-driver-test**（本 skill 不抢） |
| 有 `west.yml` / `zephyr/` | zephyr | `<env>-debug` + `embedded-debug` / `debug-knowledge` |
| 其他嵌入式（MCU/裸机，有厂商 SDK/Keil/IAR 等） | 通用嵌入式 | `embedded-debug` + `debug-knowledge` |
| Linux 内核/驱动工程 | linux | `embedded-debug`（方法）+ `debug-knowledge` linux 域 |

> 判定失败一律按"通用嵌入式"处理，别猜死。

## §1 盘点：可见集与接线状态

**库体怎么认**：一个目录若同时有 `index.py` + `docs/environments.md` + `lib/`，它就是 skill 库
（仓库根即 `<工程>/.claude/` 的内容）。

1. `ls .claude/skills/` —— 当前启动目录**已可见**的 skill。
2. 对照 `docs/environments.md` §启用集，判断这个可见集对不对：
   - 条目数一致、每个 `skills/<名>/SKILL.md` 可读 → **接线完整**，直接进 §3 路由；
   - **缺项 / 断链 / 数目对不上** → 链接层没建或过期 → 进 §2；
   - 目录里出现**真实目录**而非链接 → 有人把内容直接写进了生成物 → 进 §2 并在报告里点出。
3. **本环境在 `docs/environments.md` 里有没有登记**？没有 → 属未引导的新环境 → 走 **keeper Runbook A**。

## §2 接线（链接层由 `index.py` 生成，不要手工建链接）

`skills/` 是**生成物**：真身在 `lib/`，由一个脚本按环境建链接层 ——
**不要手工 `mklink` / 复制 skill 目录**（手工建的链接管不住，且会与脚本产出冲突）。

```bash
# 形态 A：仓库就在 <工程>/.claude/
python .claude/index.py --ensure

# 形态 B：仓库在别处（如 <工程>/<库>/）
python <工程>/<库>/index.py --ensure --target <工程>/.claude

# 个人级：默认 target = ~/.claude；必须显式给组合（否则报错）
python <库>/index.py --ensure --scope personal \
  --project <project> --platform <env> --host windows --toolchain west

# 门面：只写状态，不建链接层 / README / 文档镜像
python <库>/index.py --target <目录> --facade
```

- `index.py` 生成 `skills/`、`agents/`、`.local/` 状态与索引；**不做文档镜像**。
- `--scope` 只决定**默认 target**：`engineering`（默认）= 库根；`personal` = `~/.claude`；
  不改变生成内容，也没有文档镜像 / 防呆。
- 单暴露层是**人工纪律**：门面目标不要放 `skills/` 或 `CLAUDE.md`。

脚本**幂等**：清掉旧链接、按 `docs/environments.md` 启用集重建、报告休眠项、断链即报错。
增删 skill 之后、clone / pull 之后都要跑（否则 skill **静默缺失**）。

> ⚠️ **链接层是双向穿透的**：删和写都会打到真身。
> - 删：只能用 `index.py` 重建，或 `os.unlink`/`rmdir` 单条删。
>   Python 的 `shutil.rmtree`、Windows 的 `del /s`、资源管理器删除都会穿透 junction 删掉真身。
> - 写：`>` 重定向、编辑器保存、`sed -i` 都会**穿过链接改掉 `lib/` 里的源文件**
>   （实测踩过：改一个链接过去的目标，等于改库体，且 `git status` 只会显示库文件被改动）。
>   要动链接层目标处的文件，先 `rm` 掉链接再建真实文件。

**宿主差异**：`agents/` 与 `routing/` 在 Windows 只能整目录 junction（无免权限的文件级
链接方案），POSIX 上走**逐文件**符号链接 —— 符号链接支持只对 `skills/` 有官方承诺，
`agents/` 没有；逐文件也把误删的爆炸半径收窄到单条。脚本按 `os.name` 自动分派。

**没登记的环境**（`docs/environments.md` 里查不到）→ 不要用本 skill 硬接，交给 **keeper Runbook A**：
它会建骨架、归类 skill、跑 index.py --ensure、登记环境表、再调回本 skill 做 §0/§3 的判定与路由。

可选：给当前环境 CLAUDE.md 追加一行入口指引（幂等，已有则不改）：
> skill 入口：调试方法学 `embedded-debug` / 领域知识 `debug-knowledge` / 外部能力 `skill-registry`；环境不明确先 `env-adapter`。

## §3 路由（任务 → skill）

| 任务 | 路由 |
|---|---|
| 驱动/固件/烧录/串口调试（当前环境） | `<env>-debug` |
| 跨硬件方法学（怎么调试） | `embedded-debug` |
| 某领域既往招式查询/沉淀 | `debug-knowledge`（§装载/§写入） |
| 外部插件/MCP 能力启用 | `skill-registry` |
| 该环境驱动测试工程任务 | `<env>-driver-test` |
| 不命中 | `embedded-debug` 方法学 + `debug-knowledge` 查对应域 |

## §4 工程适配（工程特定的硬编码替换）

`lib/<env>/` 里从其它环境带过来的 skill 常含**宿主/平台硬编码**，本节指导替换。

> 只改**本环境要用的**文件；休眠的其它环境文件（如非当前环境的 `<env>-*`）**不删不动**。

### 4.1 需要替换的硬编码清单（**以待填空表存在，随调试逐项补实**）

新环境的调试器路径 / 串口号 / 工具链前缀**不会一次到位，是边调边累积的**。
本表照 `docs/environments.md` §事实来源标注 处理：凡未在本环境实测的，标 **【假设·待验】**。

| 类型 | 模板中的值 | 扫描方式 | 替换为 | 状态 |
|------|-----------|---------|--------|------|
| Board 名 | `<board-id>` | grep 全部 .md | `<new_board>` | ☐ |
| 工程名 | `<project-example>`, `<project>` | grep 全部 .md | `<new_project>` | ☐ |
| 串口号 | `<serial-port>` | grep 全部 .md | `<new_ports>` | ☐ |
| 地址 | `<addr>` | grep 全部 .md | `<new_addrs>`（如架构不变可保留） | ☐ |
| 调试器路径 | `${DEBUG_SERVER_PATH}` | grep <env>-debug | `<debug_server_path>` | ☐ |
| 工具链 | `<toolchain-prefix>` | grep <env>-debug/<env>-test-run | `<toolchain_prefix>` | ☐ |
| tools/gdb 默认值 | `<toolchain-prefix>`、`<debug-server-addr>` | `tools/gdb/gdb_proxy.py` 顶部常量区（GDB/GDB_HOST/GDB_PORT） | `<gdb_prefix>`、`<debug_server_addr>`（README 环境要求节同步改） | ☐ |

**宿主差异**（同一平台换宿主 OS 时）→ 放 skill 内部的 `ref-host-*.md`，**不新开环境**
（见 `docs/environments.md` §宿主带来的差异）。

### 4.2 适配流程

```text
1. 把库接到目标工程（clone/submodule 到 .claude/，或 clone 到别处后 index --target）
2. ★ 休眠保留原则：不删除任何源平台 skill
   - 源平台专属 skill（如 <env>-* 系列）在新环境休眠保留：不删、不加载、但留在 lib/ 持续迭代
     （由 index 按 docs/environments.md 启用集决定链不链，不需要人工处理）
   - 新平台按 keeper §1.3.2 命名规范新建自己的 <prefix>-* skill，与休眠的 <env>-* 并存
   - 通用层（embedded-debug / debug-knowledge / skill-registry / env-adapter /
     skill-orchestrator / skill-auditor / keeper）开箱即用
3. 按 §4.1 逐项替换硬编码（只改本环境要用的文件；休眠文件不动），随调试补实
4. runner 路由定制（runner.md 通用框架不动）：
   - 参照 `lib/<env>/routing/runner-<env>-routing.md` 结构，新建同名路由文件，填写：
     §1 环境专属 skill 关联表 / §2 策略→skill 链 / §3 预检清单来源 /
     §4 心跳监控参数 / §5 规范外链
   - 不新建则 runner 启动流程 Step 3.5 会提示按本节生成
5. 注册 GDB MCP Server（可选，装了 pygdbmi+mcp 时）
   检查：python3 -c "import pygdbmi, mcp" 成功 →
   写入/合并项目根 .mcp.json：
   {
     "mcpServers": {
       "gdb": {
         "command": "python3",
         "args": ["<工程根>/.claude/tools/gdb/gdb_mcp_server.py"]
       }
     }
   }
   已有 .mcp.json 时合并 mcpServers 节，不覆盖其他 server。
   未装依赖则跳过（gdb_proxy.py batch 模式兜底仍可用）。
6. 生成新工程 CLAUDE.md（工程级，与 .claude/CLAUDE.md 那张库结构表不同）
7. 调 skill-auditor 验证：§A0 链接层 + 引用完整性 + §E 环境声明一致性
8. 通过 → 本次适配完成；内容缺漏按 docs/environments.md 的积累回路继续补
```

### 4.3 新工程 CLAUDE.md 生成模板

从模板工程 CLAUDE.md 提取以下结构，替换工程特定内容：

```markdown
# <新工程名> 规范

## 工程概述
- SoC: <soc_name>
- Board: <board_name>
- 架构: <arch>（单核/双核）
- 外设: <driver_list>

## 构建命令
west build -p always -b <board> <src>

## 核心规范速查
（从模板 CLAUDE.md §4 提取，保留通用部分，删除平台专属条目）

## Skill 入口
（库的 CLAUDE.md / docs/environments.md 已随接线可见，无需重复）
```

## §5 环境引导清单（checklist）

> 完整流程见 `keeper` §3.5 Runbook A；这里是速查。

```text
库侧（在 <库> 仓库里做）：
  □ 建 lib/<平台名>/skills/ 骨架（空骨架是正常态）
  □ 逐个 skill 判定归 core 还是新平台（判不了的问用户）
  □ 更新 docs/environments.md：环境表（宿主平台 / 目标形态·核 / 状态=引导中）、
    启用集、已知/待发现清单
  □ routing/runner-<env>-routing.md（参照 runner-<env>-routing.md 派生）

工程侧：
  □ 接线：index.py --ensure [--target <工程>/.claude]
      同一工程树内只允许**一层** skills 暴露层；同树内的其它 .claude 只加 --facade
  □ 按 §4.1 的待填空表逐项补实（未实测的标【假设·待验】）
  □ 新工程 CLAUDE.md（工程级）

验证：
  □ skill-auditor（§A0 链接层 / 引用完整性 / §E 环境声明一致性）
  □ 新开会话确认可见集与 docs/environments.md 启用集一致
```

## 验证

新开一个该环境会话 → 让 Claude 列可用 skill，确认与 `docs/environments.md` §启用集一致；
或 `/env-adapter` 走一遍 §0–§3。

## → 下一步（闭环链）

| 完成状态 | 下一个 skill | 触发条件 |
|---------|------------|---------|
| 环境判定完成 | 对应策略 skill（<env>-driver-test / <env>-debug / embedded-debug） | 按 §0 路由 |
| 接线缺失 / 环境未登记 | **keeper（Runbook A 环境引导）** | §1 查不到或可见集不符 |
| 接线完成 | skill-auditor（验证链接层与引用） | §2 跑完 index 后 |
| 工程适配完成 | skill-auditor（迁移后验证） | §4.1 硬编码替换后 |

## 链路
> **相关**→ `skill-orchestrator` · `skill-auditor` · `keeper`（环境引导）· **触发**← 新环境/不确定时
