# dev_1.16 冒烟测试套件

本目录针对 `dev_1.16` 分支相对 `master` 的语法/语义变更提供冒烟测试和回归测试。
`pkg/` 为 dev_1.16 语法编译的预编译依赖（仅 x64）。

## 构建

在仓库根目录单独配置一个构建目录（不要复用已有的 `build/` 配置目录）：

```bash
cmake -S . -B build_test_v1.16 -A x64 -DWO_MAKE_OUTPUT_IN_SAME_PATH=ON
cmake --build build_test_v1.16 --config RelWithDebInfo --parallel
```

`WO_MAKE_OUTPUT_IN_SAME_PATH=ON` 会把 `woolang.exe`、`libwoo.dll`、`libwoort.dll`
统一输出到 `build/RelWithDebInfo/`，与仓库原有的输出布局一致。

## 运行

```bash
cd test_v1.16
../build/RelWithDebInfo/woolang.exe test.wo
```

全部通过时输出 `failed cases: 0` 并以 0 退出；有失败时打印失败用例名并 panic。

## 覆盖范围与文件

| 文件 | 覆盖内容 |
| --- | --- |
| `smoke_v116_tool.wo` | 测试工具（1.16 语法的 `type` / `pub` / `local`） |
| `smoke_v116_basic.wo` | 基础语言冒烟：`type Name: ...`、`alias Name: ...`、struct/enum/union、模板、`match`、`as`、`for`、函数内类型声明、enum 分组自动递增 |
| `smoke_v116_value_alias.wo` | 值别名（`alias Name = <值名字>`）：别名指向函数/变量符号而非实例；泛型目标的推导与显式实参（调用、实参位置、struct 字面量成员值）；全局/局部变量别名写穿；目标可经 `typeof<T>::name` 命名（直接命名，或由模板别名计算名字）；模板别名链、前向别名链与使用点先于声明（含依赖推导的使用）；部分显式泛型实参与其余推导（调用、经别名、struct 类型、作为实参的泛型函数） |
| `smoke_v116_local_a.wo` / `_b.wo` | local 符号局部化（3243a3b1）：不同文件可在同一命名空间/根作用域声明同名 `local`/无修饰符符号，并各自解析 |
| `smoke_v116_internal_a.wo` / `_b.wo` | `internal` 可见性：同命名空间跨文件、子命名空间可访问；`internal` 名字 + `pub` 构造可跨文件构造 |
| `smoke_v116_construct_a.wo` / `_b.wo` | 构造修饰符分离（1ee99df8 / a89146a6 / 3f0ccdf9）：`A type Name: B Base`、`A enum B Name`、`A union B Name`；默认仅声明文件可构造、`internal` 仅类型自身命名空间可构造、`pub` 全局可构造；enum/union item 级修饰符；泛型类型 + 命名空间块 |
| `smoke_v116_negative.wo` | 负向/回归测试（dumpling 内存编译）：旧语法 `using X = ...`、`type X = ...`、`public` 等不再接受；同文件 local 重定义、local 与非 local 冲突；跨文件 local/pub 冲突与两文件同名 local 共存；构造权限矩阵；枚举/联合 item 权限；别名链逐跳访问检查（pub 别名可暴露 local 目标，类型模板重填只检查写出的别名）；值别名规则（RHS 只能是值名字、RHS 与使用处的模板实参按目标判定、递归别名拒绝、值别名不是类型名、使用点可先于声明且可依赖推导）；泛型实参个数在名字被消费处判定（类型与值一致，struct 类型实参过多、未知成员均报错而不崩溃）；部分显式泛型实参与推导（写出实参与实参不符时报类型不匹配，无法确定的参数照常报告）；REPL 失败求值回滚（ec2b3cdc） |
| `smoke_v116_macro.wo` | 宏子系统冒烟（`#macro` 展开 + lexer token 类型与 `wo::lex_type` 的数值对齐） |
| `smoke_v116_repl.wo` | REPL 回显聚合值（经 dumpling 的 REPL 取回回显文本并逐项比对）：标量回显不变；元组（嵌套、经变量、作为数组/向量/字典的元素）；结构体（成员按声明顺序、聚合成员、数组/字典元素、函数返回值）；联合体（无载荷/有载荷/聚合载荷、经变量、数组元素） |

当前共 11 个用例、274 个断言。

## 历史问题（已修复）

测试编写过程中发现 `woo/macro.wo` 未随 dev_1.16 语法迁移（`public`/`using`
残留、`token_type` 与 `lex_type` 顺序不一致），导致所有 `#macro` 无法展开。
该文件已于 2026-11-21 修复，`smoke_v116_macro.wo` 现在校验修复后的
数值契约：`l_import=75`、`l_internal=76`、`l_is=77`、`l_local=80`、
`l_pub=86`、`l_type=92`、`l_unknown_token=103`、`lex_type_COUNT=104`。

2026-12-01 合并 master 的 IRv2 代码生成迁移后，REPL 回显元组或结构体会让
Debug 版 WooRT 断言（`woort_IRv2_get` 不接受装箱后的 `dynamic` 容器，而回显
从一个装箱值开始，从数组/字典读出的非基本类型元素同样是装箱的）。
`generate_ir_displayer` 现在先按静态类型把值取出装箱再读取其成员，
`smoke_v116_repl.wo` 覆盖这条路径。

