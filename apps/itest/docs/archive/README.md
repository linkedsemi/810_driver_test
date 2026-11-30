# archive — 已删除 app 的源码快照

- `crypto_test-2026-11-18.tar.gz`
  - 内容：`apps/itest/crypto_test` 删除前源码（不含 build），147 个条目。
  - 原因：2026-11-18 合并进 `driver_test` 后，按用户决定删除整个 app；
    该 app 里 `test_otbn`（51）、`perf`/`perf_peer`（13+6）、cpu2 mbedtls（41）
    等未迁用例不再进任何镜像，此包仅供以后需要时找回。
  - 校验：`tar -tzf crypto_test-2026-11-18.tar.gz | wc -l`。

- `feedback_to_itest-2026-11-18.md`
  - 内容：prot 反馈原文（逐文件差异 A~E 类、Q1~Q7、长期同步约定、开放项、附录命令）。
  - 留存原因：用户计划删除 `apps/` 下的原件；需要逐文件对账时以此为准。
  - 摘要与对照见 [`../releases/2026-11-18/PROT合并固件参考-2026-11-18.md`](../releases/2026-11-18/PROT合并固件参考-2026-11-18.md)、
    [`../releases/2026-11-18/PROT移植与交付-2026-11-18.md`](../releases/2026-11-18/PROT移植与交付-2026-11-18.md)。
