---
name: skill-orchestrator
description: Skill 库闭环路由 manifest（通用层）。定义任务生命周期、T0–T3 分级、交接白名单与维护窗口；具体环境的 skill 链在 lib/<env>/docs/orchestrator-<env>.md。runner 执行策略前先读本文件，再读当前环境文档。不直接执行任务。
---

# Skill 闭环路由 Manifest

> **定位**：本文件是 skill 库的"总调度图"——不执行任何具体任务，
> 只定义 skill 之间的转换规则。runner 每个策略执行前**必须 Read 本文件**。
>
> **环境范围**：本文件只定义通用环。环境专属策略链在
> `lib/<env>/docs/orchestrator-<env>.md`。

## 1. 任务生命周期（闭环）

```text
用户任务
  │
  ├─ "新建/实现/编写/迁移" ──→ STRATEGY_DEV
  ├─ "调试/失败/不跑/异常" ──→ STRATEGY_DEBUG
  ├─ "回归/全量/批量测试" ──→ STRATEGY_TEST
  ├─ "为什么/分析/根因"   ──→ STRATEGY_ANALYZE
  ├─ "验证/检查/validate" ──→ STRATEGY_VALIDATE
  └─ 混合/不确定          ──→ 拆分后分别路由
```

> **会话 ↔ 任务绑定（用户主导）**：用户说「创建一个 workflow」→ `workflow new`
> 默认绑定本会话并把此前对话归档到 `tasks/<task>/sessions/`；此后每轮由 Stop hook
> 增量归档，`workflow close` 收尾解绑。开工前读 `.local/workflow-bindings/<SID>.json`（`active-workflow.json` 仅指向最新 open 绑定）
> 可知当前活动任务，不要让用户反复报任务号。
> hook 未安装或当前窗口未生效时，收尾手动 `python tools/session_bind.py --root . sync` 兜底。
>
> **工程隔离**：任务归属由当前 target / cwd 的工程声明决定；**不要跨工程**读取另一产品线的
> `projects/`、reports、路由文件或 skill。同机多工程命中多个、或一个都不命中 → 先问用户。
>
> **本地工作区**：不建 workflow 的普通任务、临时构建 / 日志 / 试错输出一律放
> `.claude/tmp_work/`（`python tools/scratch.py new --kind plan|output|build|log`）；
> `plan/` 存非 workflow 任务，`output/` 存给用户的文档。任务结束可删；
> 需长期留痕的结论 / 证据 / 报告不得留在 `tmp_work/`。非 workflow 会话由 Stop hook
> 归档到 `tmp_work/_sessions/`。

## 2. 策略链

通用策略骨架：`STRATEGY_DEV` / `STRATEGY_DEBUG` / `STRATEGY_TEST` /
`STRATEGY_ANALYZE` / `STRATEGY_VALIDATE` / `STRATEGY_MULTI`。

**具体 skill 链是环境专属**，core 不硬编码任何具体 skill 名：

- 当前环境：`lib/<env>/docs/orchestrator-<env>.md`
- runner 启动策略时读当前环境文档；环境文档只写该环境的 skill 名与转换条件。
- 新环境由 `env-adapter` 指导建等价 manifest（链骨架通用，替换 skill 名即可）。

### 坑沉淀入队（所有策略共享）

> **默认延后，不派 keeper。** 坑先写 `gotchas/INBOX.md`；只有维护窗口才运行
> keeper：用户显式要求 / 无紧急任务且空闲 / INBOX 超阈值且用户同意 /
> 交付 checkpoint 明确要求。keeper 在独立 subagent 中运行，主会话只收摘要。

| 坑类型 | 归处 | 执行者 |
|--------|------|--------|
| 领域可复用调试法 | debug-knowledge §写入 | 当前 agent |
| 通用环境/工具链坑 | 写 `.claude/gotchas/INBOX.md` 的 `## 待处理` 表尾 → keeper 延后沉淀到工程已知坑 + 对应环境 skill | 写：当前 agent / 沉淀：keeper（延后） |
| 模板缺陷 | 写 INBOX 待处理表尾 → keeper 延后沉淀到对应环境测试 skill 的模板规则 / 检查项 | 写：当前 agent / 沉淀：keeper（延后） |
| 文档漂移 | keeper 文档一致性维护 | keeper |
| 一次性 bug | 问题总结 .md 存档 | 当前 agent（不入知识库） |

## 3. Supervisor 强制读取规则

runner 启动任何策略前，**必须**：

```
Step 1: Read 本文件（skill-orchestrator/SKILL.md）
Step 2: 从环境文档（`lib/<env>/docs/orchestrator-<env>.md`）查当前策略的 skill 链
Step 3: Read 链中每个 skill 的 SKILL.md（subagent 无 Skill 工具，用 Read 文件路径）
Step 4: 按链顺序执行，每完成一步查本文件决定下一步
Step 5: 不得跳过链中 ★ 标记的环节
```

## 4. 跳过条件（允许不走完整链的情况）

| 条件 | 可跳过的环节 |
|------|------------|
| 用户明确说"只生成不验证" | 环境测试校验 skill（但需记录跳过） |
| 调试任务不涉及代码修改 | 坑沉淀（确认无新坑即可结束） |
| 纯查询（"这个函数在哪"） | 所有策略，直接回答 |

## 4.5 任务分级 T0–T3（最小充分链）

> 数据分层仍用 L0–L3（FRAMEWORK_MAP）；这里 **T = Task Tier**。两套编号正交。

| 级别 | 触发 | 必做 | 禁止 |
|---|---|---|---|
| T0 | 仅 docs / 注释 / 非行为配置 | 语法 / 链接检查 → 暂存 | 构建、烧录、全回归 |
| T1 | 代码改动，离线可验证 | 静态 review + 离线重放 / 单测 | 全回归、无谓硬件 |
| T2 | 驱动 / 配置 / 行为改动 | 定向 case + review | 全量回归（需 `--full`，自动升 T3） |
| T3 | 交付 / 发布 / 高风险 | 全链 + secure | —— |

判定：`python tools/tier.py --files <a,b> [--hardware] [--full]`；结果写入
`plan.md`。默认保守：不确定升级一级；同文件 / 同 case 有回归史再升一级。

调用图：

```text
triage
  ├─ T0 → 无测试 → stage + 摘要 → done
  ├─ T1 → reviewer → (verifier) → stage → done
  ├─ T2 → runner（定向 case）→ reviewer → verifier → stage → done
  └─ T3 → runner → reviewer → secure → verifier → 报告 → stage → done
```

白名单交接边：`runner → reviewer/verifier`、`reviewer → verifier`、
`reviewer → secure`、`secure → verifier`、`claude_start → keeper`、
`keeper → claude_start`。最多 6 跳，visited 防环。
不在白名单的边（硬件 / 破坏性 / 高成本）不自动调用，只输出「建议调用 X」。

### 开发闭环（T2/T3，≤3 轮）

T2/T3 的“修 → 验”循环以 workflow 的 `round-N` 为单位，**最多 3 轮**：

```text
round-N: snapshot → coder(执行者) → review(+secure) → build → deploy → test → verdict
  ├─ PASS → 收口（final_report）
  └─ FAIL / 部分未过 → round-(N+1)，把失败项带过去
3 轮仍不过 → 停止并报告，不得静默续跑
```

- 角色：执行者 = `runner`（构建/上板/测试命令来自环境 skill）；审查 = `reviewer`；
  安全 = `secure`；最终判定 = `verifier`（独立写 `verdict.json`，执行者不自判）。
- 每轮产物契约见 `workflow` skill；工具 `tools/workflow_artifacts.py`
  （`new-round` / `export-patch` / `validate` / `finalize`）。
- 进度写回任务目录（`round-N/*`、`report.md`），聊天记录只归档，不作进度源。

> **首次接入引导**：`claude_start` 被调用后先引导用户提供工程信息（project / platform /
> host / toolchain / board），并登记本机 `index/projects.yaml`（如缺失）；
> 本地 `work-flow/` 由 `workflow new` 自动 `git init`，远程仓可选、同步由用户自理。
>
> **任务创建**：用户说「创建 workflow」→ 主会话或 `runner` 直接跑
> `index.py workflow new`（协议见 `workflow` skill），不需要专门 agent。

成本守卫：每级有时间 / token 预算；默认不全量回归（需 `--full`）；
一行非行为改动的默认路径是 `triage → T0/T1 → stage`，不进入硬件。

反模式：文档/注释改动触发构建或全回归；单 case 改动跑全量；A→B→A 循环；
用“流程完整”当理由不做分级。

## 5. 闭环完整性自检

当怀疑链路断裂时，调 `skill-auditor` 做完整性检查。

## 链路
> **路由**→ 所有 skill（定义完整链路 manifest） · **被读**← runner · keeper
