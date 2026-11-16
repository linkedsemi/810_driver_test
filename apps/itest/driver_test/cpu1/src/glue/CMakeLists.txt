# SPDX-License-Identifier: Apache-2.0
#
# cpu1/src/glue —— 平台胶水：板级公共源（框架公共头由 framework/common 提供）。
# 这里的东西不属于任何测试包，删包不会删它。

# PA05/PA07 翻转线程；SYS_INIT 自带，进入镜像即运行（CONFIG_GPIO 由包 conf 提供）。
zephyr_library_sources(gpio_toggle.c)
