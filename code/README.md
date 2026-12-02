# Lab5 用户进程管理

南开大学 2026 操作系统实验，小组 25：2410878 吕明诺、2410849 张祖浩、2410625 吴宇轩。

仓库根目录只有 `code/` 和 `report/`。本目录包含完整实验代码、原始官方评分脚本和 COW 测试；报告、截图和验证日志位于 [report](../report/README.md)。

在已安装 RISC-V GCC 和 QEMU 的课程环境中，从本目录执行：

```sh
make -j6
make qemu
make grade
python3 tests/verify.py
```

官方评分已实测 130/130；五项 COW 回归通过。测试日志输出到 `../report/evidence/`。使用支持调试的 QEMU 4.1.1、宿主 GDB 和 gdb-multiarch 复现 TCG 调试：

```sh
python3 tools/trace_tcg.py /path/to/qemu-system-riscv64
```

内核 COW 断言由回归脚本通过 `LAB5_COW_TEST` 启用。构建产物 `bin/`、`obj/` 不提交。
