# reports/ 归档与入库规则

## 入库判据

- **入库**：顶层 `reports/<YYYY-MM-DD>-<idx>/`，且是**全量回归**。
- **不入库**：`reports/module/<YYYY-MM-DD>-<idx>/`（已在 `.gitignore`，单模块 / 单 case）。
- **不入库**：任何调试批次目录，例如 `*_fix_only`、`*_dirtyboot`、`*_seq`、`merged_run_all` 这类为排查某个问题临时跑的目录。

## 怎么判定"全量"

1. 目录里有 `summary.txt` / `summary.md`；**所有** suite 都列出，且没有 `NOT RUN` / `INCOMPLETE`。
2. 一次运行覆盖完整回归清单，不是只跑一两个模块。
3. 目录里有多个批次子目录（`final/`、`merged_run_all/`、`xxx_fix_only/`）⇒ 这是排查过程，按模块测试处理。

## 暂存/提交前

- `git add reports/...` 之前先看 summary 和目录结构；拿不准就当模块测试（不入库）。
- 已经入库但发现不是全量：`git restore --staged <dir>`，然后把目录删除或移到 `reports/module/`。
- 单模块报告要给人看时，写到 `reports/module/<会话>/<工程>_<case>/`，不要为了"留档"硬塞进顶层 `reports/`。
