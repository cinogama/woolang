# AGENTS.md - Woolang Codebase Guide

## Project Overview

Woolang is the compiler of the Woolang statically typed scripting language: a C++17 front end (lexer, LALR(1) parser, semantic passes) that emits IRv2 through the C API of **WooRT**, the separate runtime project (VM, GC, IR compiler, JIT, debugger). The repository builds `libwoo`, the library behind the public header `include/wo.h`, and the `woolang` command-line driver.

Branches: `dev_1.16` (version 1.16) is where development happens and contains everything on `master`; `master` and `release` are the 1.15.7 line.

```
include/wo.h    public API: a C++ header whose functions have C linkage (WO_API)
src/            libwoo, the compiler
driver/         target woodriver, output woolang(.exe): CLI and REPL
woo/*.wo        Woolang-language library, embedded into libwoo at configure time
test/           test_all.wo, the test_*.wo modules, the test_tool/ harness, pkg/ dependencies
3rd/woodyn      submodule: dynamic-loading glue layer with its own copy of the public header
3rd/byacc       submodule: parser generator (host tool), only needed to regenerate the parser
3rd/woort       WooRT runtime; git-ignored, cloned or synced by CMake at configure time
```

The standard-library packages (`std`, `fsys`, `math`, `worst`, ...) live in separate repositories; tests get them through `baozi` into the git-ignored `test/pkg`.

### Compiler pipeline (`src/`)

Lexer, then parser, then AST, then `LangContext::process()` in `wo_lang.cpp`, then IRv2.

| File | Role |
|---|---|
| `wo_compiler_lexer.*` | lexer, `wo::lex_type`, user-defined macros |
| `woolang.y` | the grammar; byacc generates `woolang.tab.inc` and `woolang.tab.h` (both committed) |
| `woolang.tab.cpp` | hand-written: includes the generated parser inside `wo::parser` and swaps parser state for nested `import` |
| `wo_lang_parser.*`, `wo_lang_ast_builder.*` | parser context and value slots; the `wo::ast::build_*` functions that grammar actions call |
| `wo_lang_ast.*`, `wo_ast_base.*` | AST nodes |
| `wo_lang_pass0.cpp` | scopes and non-local definitions |
| `wo_lang_pass1.cpp` | type marking and constant evaluation |
| `wo_lang_pass_template.cpp` | template instantiation and its diagnostics |
| `wo_lang_passir.cpp`, `wo_ir_compiler.*` | IR generation; `IRCompiler` wraps WooRT's IRv2 API |
| `wo_lang.*`, `wo_lang_type_rule.cpp` | `LangContext`: symbols, scopes, types, the pass driver, type rules |
| `wo_lang_diagnose*.hpp` | typed diagnostics; the messages are Chinese |
| `wo_api_impl.cpp`, `wo_api_lspv2_impl.cpp` | implementation of `wo.h` |
| `wo_repl*` | REPL sessions |

Each pass registers one processer per AST node type (`WO_PASS_PROCESSER_IMPL` and `WO_LANG_REGISTER_PROCESSER` in `wo_lang.hpp`; the node types are listed in `WO_ALL_AST_LIST`). A new node type goes into that list and needs a processer in every pass.

## Build

```bash
git submodule update --init --recursive --force

# Windows (MSVC)
cmake -S . -B cmakebuild -G "Visual Studio 17 2022" -A x64 -DWO_MAKE_OUTPUT_IN_SAME_PATH=ON
cmake --build cmakebuild --config RelWithDebInfo --parallel

# Linux / macOS
cmake -S . -B cmakebuild -DCMAKE_BUILD_TYPE=RELWITHDEBINFO -DBUILD_SHARED_LIBS=ON
cmake --build cmakebuild -j 4
```

- With `WO_MAKE_OUTPUT_IN_SAME_PATH=ON` (the README and CI setting) the outputs go to `build/` in the source directory: `build/<Config>/woolang.exe`, `libwoo.dll` and `libwoort.dll` with the VS generator, `build/woolang` and `libwoo.so` with Makefiles. 64-bit Debug binaries carry a `_debug` postfix.
- Options: `WO_REGENERATE_PARSER` (OFF; adds the `regenerate_parser` target), `WO_DISABLE_COMPILER` (runtime-only library), `WO_BUILD_FOR_COVERAGE_TEST`, `WO_BUILD_FOR_ASAN_TEST`, `WO_USE_WOORT_DIRECTLY` (ON; OFF reaches the runtime through woodyn).
- Configure has side effects. It force-checks-out `3rd/woort` to `origin/release`, so nothing may be kept in that checkout. It writes `src/wo_commit_sha.hpp` and the embedded copy of `woo/*.wo` (`wo_stdlib_embedded.inc`), which is why `wo_api_impl.cpp` cannot be compiled on its own. A failed woort fetch still prints `WooRT is ready.` and shows up later as missing woort symbols.
- Sources are globbed without `CONFIGURE_DEPENDS`: run configure again after adding or removing a `.cpp` file or a `woo/*.wo` file.
- CI (`.gitlab-ci.yml`): RelWithDebInfo on Windows x64, Ubuntu x86_64 and arm64, macOS arm64; Debug, plus ASan and coverage on x86_64 and valgrind on tags. The Debug jobs run the whole suite with assertions live.

## Test

```bash
cd test
baozi install        # fetches the pkg:: dependencies of baozi.toml into test/pkg
<build>/woolang.exe ./test_all.wo --woort-gc-max-reserved-memory 2560 --woort-halt-panic-vm 1
<build>/woolang.exe ./test_all.wo --list
<build>/woolang.exe ./test_all.wo --filter <substring> --fail-fast
```

- `test/test_all.wo` imports every module by hand: a new `test/test_<name>.wo` is registered by adding its `import` there. Run from `test/`; the suite derives its work path from `__FILE__` so that `pkg::std` resolves.
- The harness is `test/test_tool/` (`namespace test`): `core.wo` (registry, `suite(name)`, counters), `assert.wo` (`expect_*`), `compiler.wo` (`expect_compile_*`, `compile_and_run_all_modes`, the REPL driver), `runner.wo` (command line). Flags: `--list --filter --exclude --tag --exclude-tag --fast --fail-fast --repeat --quiet --verbose --test-help`.
- `--woort-halt-panic-vm 1` is a runtime option that the harness also looks for: `expect_panic*` works only when it is on the command line.
- `--filter` selects which cases run; the whole suite program is still compiled.
- A failing run exits non-zero only through the `std::panic` at the end of `test_all.wo`. Driver exit codes otherwise: `0` success, `-1` runtime failure, `-2` compile errors (also from `--check`), `-3` internal error.
- The assertion counts of the timed loops (`test_gc`, `test_string_u8`, `test_benchmark`) depend on machine load: judge those cases by PASS or FAIL.
- Output is colored and large: redirect it to a file and search that file with `grep -a`.
- Writing test code: a negative compile test passes on any compile error, so assert the message with `expect_compile_error_contains`; a broken fixture otherwise passes for the wrong reason. A union from another package, such as `option<T>`, is constructed with the type mark `x: option<T>`, not with `x as option<T>`. `raw` is a keyword.

The driver: `woolang <script.wo>` runs it, `-o <file>` saves bytecode instead, `--check` compiles only, `--repl` starts the REPL (piped input works). `--help` lists the `--woolang-*` compiler options and the `--woort-*` runtime options.

## Code Style

- C++17, 4-space indentation, Allman braces. `#` stays in column 0 (`#include`); a nested directive is indented after the `#` (`#   define`). Comments are English; diagnostics are Chinese.
- `.cpp` files open with `using namespace std;`, plus `using namespace ast;` inside the compiler. Headers stay qualified. `std::move` and `std::forward` are always qualified, because AppleClang warns about a bare `move`.
- File-local symbols go into an anonymous namespace nested in the owning named namespace (`namespace wo { namespace { ... } }`), never at global scope.
- No in-class member initializers in `src/`: members are initialized in the constructor's mem-init list, in declaration order.
- An absent pointer inside the compiler is `std::optional<T*>`; return `nullopt`, never `nullptr`, which gives an engaged optional holding null. `WO_API` functions keep the `/* OPTIONAL */` comment.
- Members are named `m_name`.
- Fix a compiler warning in the code; never add a `-Wno-` switch to CMake.
- The working tree is CRLF (`core.autocrlf = true`): a tool that writes LF line endings converts the file back. There is no formatter or lint configuration.

## Architecture Rules

- **`wo.h` is the public API.** When a function needs a new parameter, add a function whose name spells the parameter out and let the old one forward to it with the default (`wo_load_source_with_debug_level`); no `_ex` suffix. Do not include WooRT's IR headers from `wo.h`: declare a Woolang-owned enum and convert at the boundary (`wo_debug_level`, `to_irv2_debug_level()` in `wo_api_impl.cpp`). A new `wo_*` function is also entered in `s_libwoo_woodyn_funcs` in `wo_woodyn_impl.cpp`. `3rd/woodyn/include/wo/wo.h` is the woodyn project's own copy of the header, which the author syncs: do not edit it unasked, report that it needs syncing.
- **`lex_type` has mirrors.** Renaming or renumbering `wo::lex_type` in `wo_compiler_lexer.hpp` also touches its spelling table in `wo_compiler_lexer.cpp`, the `WO_LSPV2_TOKEN_*` enum in `include/wo.h` (`wo_api_lspv2_impl.cpp` converts with a plain cast) and its uses in `driver/wo_repl_editor.cpp`, `token_type` in `woo/macro.wo`, the `%token T_l_*` values of `woolang.y` (`lex_type + 300`), the generated parser, and the token numbers hard-coded in `test_token_type.wo` and `test_macro.wo`.
- **Grammar.** Never edit `woolang.tab.inc` or `woolang.tab.h` by hand: change `woolang.y` and regenerate with `WO_REGENERATE_PARSER=ON` and the `regenerate_parser` target, or from `src/` with `byacc -l -v -H woolang.tab.h -b woolang -o woolang.tab.inc woolang.y`. The grammar is `%expect 0`. An action goes through `REDUCE`, `PASS`, `KEEP` or `ABSENT` to a `build_*` function and never inspects token kinds itself; an omitted construct is an empty rule that yields an absent slot. A macro hop added to that chain must be variadic (`__VA_ARGS__`), because a build call's arguments contain commas; only Clang's preprocessor rejects the non-variadic form, so check with `cl /Zc:preprocessor`. Nested `import` files are parsed by swapping the parser state between `yyparse` steps (`enter_nested_parse` and `leave_nested_parse`), not by recursing from a reduce action.
- **Limits are compile errors.** A limit that user source can reach is checked in pass1 and reported as a typed diagnostic (`wo::diagnose::lang2` in `wo_lang_diagnose_lang.hpp`); an assert in IR generation is for internal invariants only. The message names exactly what is limited.
- **Debug information never changes or slows generated code.** Do not switch `woort_IRv2_set_debug_variables()` on as a fix or as a default; names go through `woort_IRv2_set_debug_name()`.
- **WooRT is independent.** `3rd/woort` here is a checkout of WooRT's `release` branch. A runtime bug is fixed in the WooRT repository (`C:\Cinogama\woort`, on its `master`), not here. A change that calls a WooRT API which is not on `release` yet turns every CI job red until `release` advances: check that before relying on a new API.
- **Language design.** Keep the syntax minimal and C-like. No constructors or similar new concepts; sugar is acceptable only when the same thing can be written with the base syntax. When a feature is replaced, the old form is removed outright: no compatibility shims and no deprecated aliases.
- **No GPL tooling or dependencies**, build-time tools such as parser generators included (byacc was chosen over bison for this reason). Public domain, BSD, MIT and Apache-2.0 are acceptable.

## Working on this Windows workstation

- `cl` is not on PATH in Git Bash (`cmake` and `baozi` are). Use a prompt that ran VS 2022's `vcvars64.bat`, or call `cl.exe` from `VC\Tools\MSVC\<version>\bin\Hostx64\x64\` with `INCLUDE` set to the MSVC `include` directory plus the Windows Kits `Include\<version>\{ucrt,um,shared}`. From Git Bash, put the `vcvars64.bat` call and the build commands in a `.bat` and run it with `cmd.exe //c "C:/path/to/x.bat"`.
- Always pass `-utf-8`: the sources contain Chinese comments and the console code page is GBK. Compiler diagnostics arrive in GBK: write them to a log and read it with `iconv -c -f GBK -t UTF-8`.
- The author's own binaries are in `build/`, and the two configured trees, `build_test_v1.16/` and `.msvc/`, both write there: building in either one overwrites them.
  - Quick check of a change: compile only the touched translation units into `C:\tmp`, with `-std:c++17 -Zc:preprocessor -D_CRT_SECURE_NO_WARNINGS -DWO_SHARED_LIB -DWOORT_SHARED_LIB` and `-I src -I include -I 3rd/woort/include`.
  - Full build and test: make an isolated worktree (`git worktree add --detach C:/tmp/<dir>/src HEAD`), copy `3rd/woort` into it without its `build/`, copy `test/pkg` into its `test/`, then configure and build there. Copy changed sources with plain `cp`, never `cp -p`: a preserved timestamp makes MSBuild skip the file.
  - The configure-time woort sync runs inside that copy. Mask it, in the worktree's `CMakeLists.txt` only, when a WooRT change that is not on `origin/release` has to be tested.
- Run new tests against a Debug build too: CI's Debug jobs keep `wo_assert` live, so an input that breaks a compiler invariant passes in RelWithDebInfo and fails CI. Debug needs a timeout (next point), and the full suite takes several minutes.
- **A Debug build that reaches `abort()`, for example through a failed `wo_assert`, opens a modal CRT dialog on the desktop and blocks.** Run a Debug binary that may assert under a timeout and on a desktop that is not the input desktop: `python -I C:/tmp/wo_launcher/hidden_desktop_launch.py run <timeout-s> <log> <workdir> -- <exe> [args...]` (a scratch script that may be gone). A hung Debug run is usually an assertion waiting in that hidden dialog; the reason is in the log just before the last case banner.
- `sed -i` in this Git Bash drops every CR byte: edit repository files with the Edit tool. The shell's `grep` is ugrep: use `-a` for GBK logs and `-e` before a pattern that starts with `-`.
- `woolang` cannot read a script from stdin.

## Commits

The message rules are those of the WooRT repository's guide (`C:\Cinogama\woort\AGENTS.md`, "Commits").

- The message starts with `* ` and is written in Chinese with full-width punctuation. It is precise, not detailed: the diff already says what changed, so the message carries only what the diff cannot show.
- Its length follows the complexity of the change:
  - A simple change (a rename, a naming cleanup, doc or comment edits) is the subject line alone, naming the scope: `* 补充子模块分支信息，修复 wo_finish 的笔误`. Doc and comment edits are never described; `修正 XXXX 的注释` or `文档同步` is enough.
  - A change with a mechanism to explain (a bug fix) adds a few indented `  - ` lines that explain it conceptually: what goes wrong, under which condition, by what means it is avoided.

    ```
    * 修复一个嵌套 import 过深导致编译器栈溢出的崩溃
      - import 在归约动作内递归进入解析器，Debug 下每层叠加一个约 51 KB 的 yyparse 栈帧，嵌套较深时超出 Windows 的 1 MB 栈
      - 改为在 yyparse 步间迁移语法分析现场，不再递归
    ```

- Never enumerate files, functions or fix steps, and never write a test or verification note: the remote CI runs the suite on the other platforms. Nothing beyond those lines, no trailers.
- A large change may be split into several commits while it is still being worked on, and a single one of them may be incomplete. Mark such a commit with `WIP: ` in front of its message (`WIP: * ...`); it says that the commit is still work in progress.
- Commit only when asked, where the request says (the current branch, or a new `fix/...` branch), and push only when the request says push. Run `git fetch origin` first.
- When asked to commit, do not build or run tests, and do not investigate the history first: review the diff for typos and obvious mistakes, then commit.
- A modified `WO_VERSION` in `include/wo.h` is the maintainer's own change and is never swept into another commit.
- Submodules: commit inside `3rd/woodyn` or `3rd/byacc` first, then record the new pointer in the parent. Push the submodule's branch before the parent, or CI cannot clone it (`upload-pack: not our ref`).

## Documentation to read first

Woolang has no `doc/` directory. For the runtime side read `C:\Cinogama\woort\AGENTS.md` (conventions and IRv2 typing rules). In this repository: the header of `src/woolang.y`, `src/wo_lang_diagnose_lang.hpp` for the shape of a diagnostic, and `test/test_irv2_codegen.wo` for the shape of a current test module.
