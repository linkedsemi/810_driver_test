---
name: workflow
description: 任务工作流协议（轮次 / AC-TC 验收 / 结构化结果 JSON / 增量补丁 / 收口报告）。当用户要开任务、按流程做、多轮修复、验收交付，或 runner/keeper 需要落 round-N 产物时使用。任务是数据，落在 target 的 work-flow/；本 skill 只定义契约与模板位置。
---

# 任务工作流协议

## 0. 边界（哪一层归哪）

| 内容 | 归属 |
|---|---|
| 轮次模型 / 验收规则 / 结果字段 / 收口要求 | **本 skill**（跨环境） |
| 模板（plan / acceptance / 结果 JSON / final_report） | `tools/templates/`（代码读取，随代码走） |
| 快照 / 补丁 / 校验 / 收口命令 | `tools/workflow_artifacts.py`、`index.py workflow`（后续接入） |
| 角色与交接边界 | `lib/core/agents/*` + `skill-orchestrator` |
| 构建 / 上板 / 测试的具体命令 | `lib/<env>/skills/*`（以环境 skill 为准） |
| 任务产物（rounds / patch / 日志 / 结果） | `<target>/work-flow/tasks/...`（**数据，不入库**） |

> 本 skill 不写任何构建/烧录命令；只规定“什么时候调谁、产物写哪里、怎么判过”。

## 0.1 谁创建任务

- 用户说「创建 / 新建 workflow」→ **当前主会话直接执行** `index.py workflow new`，
  按本 skill 填 `slug / tier / owner / --cwd`；`--cwd` 决定该任务的 env 归属
  （`tasks/<env>/`，由 `projects.yaml` 解析），创建后默认绑定本会话。
- **只有用户明确要求时才允许 `workflow new`。** 主会话不得因为出现新的子任务、
  测量、调试、性能优化或补充测试就擅自新建任务；这是流程错误，不是“多留痕”。
- 同一需求（同一交付物 / 同一验收主线）的后续工作按以下顺序处理：
  1. 仍是同一交付物的下一轮 → `tools/workflow_artifacts.py new-round --task <主任务>`
     （T2/T3 最多 3 轮），不新开任务；
  2. 纯测量、临时工程、一次性对比、抓包/计时/探针 → 放 `tmp_work/<date>-<slug>/`，
     不建 workflow；
  3. 确需正式留痕的一次性工作 → 先做在 `tmp_work/`，再
     `index.py workflow promote --from <tmp_work 任务根>` 提升为任务。
- 判断口径：**换交付物/换验收主线才算新需求**；同一需求下的“再加个测试/再测个时间/
  再查个现象”都不算。
- 如果已经误建了多余任务：收口时说明原因，把非主线任务合并进主任务的说明或
  归档到 `tmp_work/workflow-archive/`，不要留在 `work-flow/tasks/` 里当主线。
- `runner` 也只有在任务书明确要求、或执行中途确实需要独立交付物时才创建；
  同理优先 round / tmp_work。
- **创建前先确认环境就绪**：`python <库>/index.py --target <target> --status`
  （约 0.1s）。非 0 → 先派 `claude_start`，再建任务。
  `workflow new` 默认会拒绝未就绪的 target（仅文档任务可加 `--allow-unready`）。
- **没有专门的 workflow 创建 agent**；`workflow_manager` 已移除。本地 `work-flow/`
  由 `workflow new` 自动 `git init`，远程由用户自理。

## 0.2 产物落点（硬约束）

- 任务期间**所有产物只写** `<target>/work-flow/`（长期记录）或 `<target>/tmp_work/`
  （临时 / 构建 / 日志 / 试错）。
- **不得**在项目其它位置遗留临时 / 构建 / 日志 / 报告文件：这些不在 workflow 管理范围内，
  项目结束后容易变成无人回收的**永久残留**。
- 确需修改项目源码时，必须在收口前提交（或显式告知用户），避免未跟踪文件被误留。
- `tmp_work/` 是纯本地暂存、可整体删除；**需长期留痕的产物不得只放 `tmp_work/`**。
- **人 vs agent 分层**：任务根放 `README.md`（人工入口，只做导航）、`inputs/`
  （外部输入：需求单/参考文档/原始数据）与 `docs/`（本任务产出、给人阅读的指南/
  分析/笔记/检查表）。协议文件（plan/acceptance/report/final_report）与 agent 记录
  （manifest/sessions/round-*/base-refs）保持原位，由 README 的目录表标注归属——
  新增长文档不散落在根目录，输入与产出不混放。

## 1. 任务目录

```text
<target>/work-flow/tasks/[<group>/]<date>-<slug>/
├── README.md               # 人工入口：导航 + 人/agent 目录表（workflow new 自动生成）
├── inputs/                 # 输入：需求单 / 参考文档 / 原始数据（外部给的）
├── docs/                   # 本任务产出、给人阅读：指南 / 分析 / 笔记 / 检查表
├── plan.md                 # 目标 / 范围 / 约束 / 步骤
├── acceptance.md           # AC-xx 判据 + TC-xx 可执行用例
├── base-refs.json          # workflow 起点各仓库 HEAD 快照
├── round-1/
│   ├── base-refs.json      # 本轮起点快照
│   ├── coder_result.json
│   ├── review_notes.md     # 不通过时写；通过可写一行 PASS
│   ├── secure_report.md    # 驱动/安全相关时
│   ├── findings.json       # 扫描/评审型任务
│   ├── build_result.json
│   ├── deploy_result.json
│   ├── test_result.json
│   ├── verdict.json        # verifier 独立判定
│   └── patch/              # git format-patch 增量
├── round-N/                # 结构同 round-1
├── patch/                  # 累积补丁
├── sessions/               # 绑定会话的 transcript（Stop hook 自动）
├── evidence/               # 指针（路径 + sha256）；原始日志/波形在 tmp_work/
└── final_report.md         # 收口
```

- 目录与 `manifest.json` 由 `index.py workflow new` 创建，不要手写字段。
- **默认多环境，任务一律按环境分组**：`tasks/<env>/<date>-<slug>/`。`<env>` 由
  `index/projects.yaml` 里该工程的 `env:` 声明解析（810 / 910 …）；工程未声明时退回
  `platform`（qsh / zynq）。`--cwd` 必须指向任务所在工程根，跨工程建任务时尤其如此，
  否则 env 会落到当前目录的工程。`--group` 只作显式覆盖，正常不用传。
- 同一工程/同一交付物的后续工作仍按 §0.1 用 round 或 tmp_work，不因“多环境”新建任务。
- 轮次只增不改：第 N 轮失败的信息写进第 N+1 轮，不回写旧轮。
- 下一轮用 `python tools/workflow_artifacts.py new-round --task <task>` 创建（自动快照
  `base-refs.json` 并更新 manifest）；**超过 3 轮会拒绝**，此时必须停止并报告。

## 2. 分级与轮次

| Tier | 轮次 | 说明 |
|---|---|---|
| T0 / T1 | 单轮，**不建 round 目录** | 文档 / 离线代码；产物直接放任务根或 `evidence/` |
| T2 / T3 | `round-N`，**最多 3 轮** | 驱动 / 配置 / 硬件 / 交付 |

每轮固定顺序：

```text
snapshot → coder → review(+secure) → build → deploy → test → verdict
```

- 任一环节失败 → 记录失败字段 → 进入下一轮；**3 轮仍不过 → 停止并报告，不静默续跑**。
- 只读/扫描型任务（scan）只跑 coder→review(+secure)→findings，不建 build/deploy/test。

**“轮”的准确含义**：同一个任务的一次完整流水线（含失败后的修复重跑），
**不是**子任务数、测量次数或补测条数。一次通过 = 只有 `round-1`；
只有某个门禁（review/build/deploy/test/verdict）失败后，才开 `round-2` 重跑整条流水线。
同一轮内做多次测量、补多条用例、抓多次日志都不消耗轮次。
3 轮上限是“修不好的止损线”：第 3 轮仍失败就停止并报告，不要开第 4 轮。
新交付物/新验收主线仍按 §0.1 处理（用户明确要求才新任务，否则 tmp_work）。

## 3. 验收：AC 与 TC

- **AC-xx**：判据（过/不过的规则，不写操作步骤）。
- **TC-xx**：可执行用例，必须有预期结果与判定方法；`test_result.json` 逐条对应。
- 判据一旦写进 `acceptance.md`，执行中**不得改口**；确需调整 → 在下一轮开头显式记录并说明原因。
- 收口时必须逐条给出 PASS / FAIL / NOT_RUN（NOT_RUN 要写原因）。

模板：`tools/templates/acceptance.md`。

## 4. 结果 JSON（事实与判定分离）

| 文件 | 写者 | 关键字段 |
|---|---|---|
| `coder_result.json` | 开发执行者 | `status: success/failed`、`changed_files[]`、`commits[]` |
| `build_result.json` | 构建执行者 | `status: success/build_failed`、`artifacts[]`（path/sha256/size/mtime）、`duration_seconds` |
| `deploy_result.json` | 上板执行者 | `status: success/failed`、`target`、`image{sha256,mtime}`、`partition`、`method` |
| `test_result.json` | 测试执行者 | `status: all_passed/has_failures`、`summary`、`test_cases[]`（TC id / result / actual_output / error） |
| `findings.json` | reviewer + secure 合并 | `audited[]`、`not_audited[]`、`categories[]`、`findings[]`（P0/P1/P2 + file:line + 根因 + 建议） |
| `verdict.json` | **verifier 独立写** | `verdict: PASS/RISK/FAIL`、依据、未验证项 |

规则：

- `status/verdict` 是判定，**不得混入事实字段**；事实（哈希 / mtime / commit / banner）只写实测值。
- 缺失的事实写 `null` 并在 `not_verified[]` 说明，不猜、不补默认值。
- **原始日志 / 构建产物不进任务目录**：放 `tmp_work/<任务名>/<kind>/`
  （`tools/scratch.py new --kind build|log|probe --task <task_dir>`）；
  **目录名与 workflow 任务目录一致**（`<date>-<slug>`），重复调用复用同一目录。
  任务里只写路径 + sha256 指针；结果 JSON 与 `evidence/` 同理。
- **每个 `round-N` 的结果 JSON 必须是本表的 schema 形状**（含 `status` / `summary` /
  `test_cases[]` 等必填字段），因为 `workflow close` 会校验**最新一轮**并拒绝不合规文件。
  进度类明细（逐次运行、A/B 记录、观察计数）写进 schema 之外的附加键（如 `runs`、
  `ab_priority`），不要用它们替代必填字段；只有任务根目录的结果文件被视为"无轮次"。

模板：`tools/templates/*.json`。

## 5. 基线与补丁

- 任务起点：`base-refs.json`（各仓库 HEAD + 工作区是否 clean）。
- 每轮起点：`round-N/base-refs.json`。
- 每轮结束：本轮 commit → `round-N/patch/`（`git format-patch` + `manifest.json`）。
- 收口：`patch/` 累积补丁。
- 排除项：target 的 `.claude/`、`work-flow/`、构建产物目录不纳入补丁。

### 5.1 命令

```bash
# T2/T3 建任务时自动建 round-1/ 并写 base-refs.json（工程根下 git 仓库 HEAD 快照）
python <库>/index.py workflow --root <库> --target <target> new ...

# 每轮：开新一轮 → 导出本轮补丁；收口导出累积补丁
python tools/workflow_artifacts.py new-round --task <task>
python tools/workflow_artifacts.py snapshot --project-root <工程根> --out <task>/round-N/base-refs.json
python tools/workflow_artifacts.py export-patch --task <task> --round N
python tools/workflow_artifacts.py export-patch --task <task> --cumulative

# 校验结果 JSON / AC-TC 一致性，生成 final_report
python tools/workflow_artifacts.py validate --task <task> [--round N]
python tools/workflow_artifacts.py finalize --task <task>
```

`workflow close` 在任务存在 `round-*` 时先跑一次 `validate`；失败则拒绝关闭。

## 6. 收口

`final_report.md` 必须包含：需求摘要、基线、执行角色、轮次结果、合并后问题（去重 / 严重级别）、
验收逐条结论、未验证项、判定（PASS/RISK/FAIL）。

`index.py workflow close` 时校验：
- `acceptance.md` 的 AC/TC 与 `test_result.json` 能对上；
- 未验证项已显式列出；
- `verdict.json` 由 verifier 写，不由执行者自判。

模板：`tools/templates/final_report.md`。

## 7. 与现有机制的关系

- **会话归档**：`tools/session_bind.py` 把 transcript 写 `tasks/<task>/sessions/`；分轮不改绑定。 work-flow 仓库只入库压缩版 `*.jsonl.gz`（pre-commit 自动压缩，raw 留本地供增量 sync）， 单文件 >10 MB 阻止提交（`scripts/compact_sessions.py`，`core.hooksPath=.githooks`）。
  绑定按 SID 分文件（`.local/workflow-bindings/<SID>.json`），同一 target 多会话互不覆盖。
  **进度以任务目录内文件为准**（`plan.md` / `round-N/*` / `report.md`），聊天记录只归档、不作进度源；
  绑定到 open 任务后，每轮结束必须把进展写回任务目录。
- **新会话接手**：SessionStart 检测到另一会话的 open 任务时会提示；用户说「继续这个任务」→
  `python <库>/tools/session_bind.py --root <target> bind --task <task>`（绑定当前 SID），
  之后继续自动归档；临时产物在 `tmp_work/<任务名>/` 直接复用。
- **hook 生效**：新会话生效；当前窗口需重开窗口或在 `/hooks` 批准一次（`install-hook` 输出里有 note）。
- **历史检索**：`manifest.related` / `related_knowledge` 由 `workflow new` 自动生成。
- **角色管线**：交接白名单与 T0–T3 见 `skill-orchestrator`；本 skill 只定义每轮的产物契约。
- **环境差异**：构建/部署/测试命令查 `lib/<env>/skills/`，本 skill 不复制。
- **work-flow 仓**：本地优先（`workflow new` 自动 `git init`）；远程可选，
  `workflow init --remote` 由用户执行，同步由用户自理，无专门 agent 代管。
- **tmp_work 轻量任务**：`tmp_work/<date>-<slug>/plan/notes.md` 是不进 workflow 的任务记录；
  需要正式留痕时 `index.py workflow promote --from <tmp_work 任务根>`：建同名任务、复制 notes 与会话、
  绑定当前会话；原目录标记 `promoted_to`，`scratch clean` 默认跳过。
- **临时产物清理**：`workflow close` 自动删该任务的 `build/log/probe/scratch`（保留 plan/output；
  `--keep-tmp` 可保）；SessionStart 会报告 >14 天的纯临时目录，
  用 `scratch clean --older-than 14 --transient-only` 清理。

## 8. 反模式

- 把 round 产物写进库（`lib/` 或仓库根）——产物只在 target 的 `work-flow/`。
- 跳过 review/secure 直接上板。
- 3 轮失败后继续重试而不报告。
- 把 `verdict` 写进 facts，或执行者自己给自己判 PASS。
- 把原始 build / log / 波形文件塞进 `work-flow/`（应放 `tmp_work/`，任务里只留指针）。
- 改了 `acceptance.md` 却不记录，事后“按新标准算通过”。
