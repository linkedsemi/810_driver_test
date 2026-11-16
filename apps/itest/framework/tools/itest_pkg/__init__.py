# SPDX-License-Identifier: Apache-2.0
"""itest_pkg —— 声明式测试包装配（构建期，只用标准库）。

三份输入：``selection.json``（唯一选择面）、``platform.yaml``（平台/预算/守卫
数据）、``packs/<包>/suite.yaml``（每个测试包自描述）。一次解析整个应用，按
选择面算出 cpu1 / cpu2 两份计划。

对外只有两个入口：

    python3 tools/itest_pkg/cli.py --root <apps/itest/driver_test> \
        --app driver_test --cpu <cpu1|cpu2> --out <build>/itest_gen

    python3 tools/itest_pkg/cli.py --root <apps/itest/driver_test> [--check-all | --selftest]

模块划分：
    yamlite    受控 YAML 子集（不引入 PyYAML）
    model      selection.json / platform.yaml / suite.yaml 的 schema 与全部校验
    dtsguard   测试 overlay 只能追加，不能改正式布局
    generate   落成 plan.cmake + 生成头（折叠表/命令表/对核期望/身份）+ manifest.json
    selftest   离线自测（不需要 Zephyr）
"""

__all__ = ["yamlite", "model", "dtsguard", "generate", "selftest"]
