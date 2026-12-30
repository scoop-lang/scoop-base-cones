# scoop-base-cones

本仓库维护 47 个 Scoop Cone。每个库的源码、原生胶水、测试和示例位于同一 `src/scoop.*` 目录。根 `Cone.toml` 列出工作区成员。

[基础库文档索引](docs/README.md)按主题列出各库规范、设计、平台移植记录和性能报告。

## 开发

从仓库根运行以下命令。选择与源码配套的已准备 Scoop sysroot，内含系统库、公共 C 头及本目标的原生开发输入。

[scoop.std](src/scoop.std/README.md) 和 [scoop.platform](src/scoop.platform/README.md) 由 registry 分发。单文件只隐式依赖 `scoop.core`，使用集合或文件 API 时分别在文件头写 `//! dep: scoop:scoop.std:0.2.0` 或 `//! dep: scoop:scoop.platform:0.2.0`。

工作区通过根清单的 overrides 使用本地库。首次发布时依次发布 `scoop.std`、`scoop.platform`、`scoop.concurrent`、`scoop.asyncio`。测试还会使用工具链提供的 `scoop.test` 和本地测试辅助库 `scoop.tests:runtime`。

使用发行版工具链检查 `scoop.markdown` 时，`scoop.regex` 由 registry 提供，随包带有匹配的 PCRE2 头文件和静态库。直接测试本地 `scoop.regex` 源码时，请先准备仓库指定版本的 PCRE2。下方的 Linux ARM64 原生验证会在测试工作区内完成准备并使用本地源码。

Scoop 0.1.3 将编解码、命令行参数和数据库行映射的生成器拆为独立工具。在运行使用 `@GenerateWith` 的测试前安装相应的宿主工具。交叉编译时保留宿主 SDK。

```sh
scoop install scoop:scoop-codec-generator:0.2.0
scoop install scoop:scoop-cli-generator:0.2.0
scoop install scoop:scoop-db-generator:0.2.0
scoop pm members
scoop test src/scoop.json --release
scoop test --release -p scoop:scoop.archive -p scoop:scoop.archive.tar -p scoop:scoop.archive.zip -p scoop:scoop.xml
scoop test --release -p scoop:scoop.cbor -p scoop:scoop.semver
scoop test --release -p scoop:scoop.cli -p scoop:scoop.cli.readline
scoop pm package -p scoop:scoop.json --list
```

[归档接口](src/scoop.archive/README.md) 可以从数组、原生字节缓冲区或同步流读取 [ZIP](src/scoop.archive.zip/README.md) 和 [TAR、tar.gz、tar.xz](src/scoop.archive.tar/README.md)。[XML](src/scoop.xml/README.md) 提供 DOM 和流式解析与生成，基础包仅依赖 core 和 std。

库目录包含 [SemVer 2.0.0](src/scoop.semver/README.md)、[CBOR](src/scoop.cbor/README.md)、[TOML 1.1](src/scoop.toml/README.md)、[Handlebars 及 CLI](src/scoop.handlebars/README.md)、[数据库接口](src/scoop.db/README.md)、[SQL 会话](src/scoop.db.sql/README.md)、[SQLite 驱动与示例](src/scoop.db.sqlite/README.md)和[终端模拟器](src/scoop.terminal.emulator/README.md)。[CBOR 性能对比](tools/cbor-bench/README.md)可在本机复现。

[无界面打印](src/scoop.printing/README.md)提供 PDF 预检、打印队列和作业管理。Linux 上编译该库和整工作区前需安装 CUPS 开发包，如 `libcups2-dev`。首次运行 Linux ARM64 离线套件前执行 `scoop test src/scoop.printing --release`，让当前工具链缓存对应目标的 PDF 依赖。

## 第三方输入

`brotli`、`http-tables`、`liburing`、`miniaudio`、`nghttp2`、`num-bigint`、`openssl`、`pcre2`、`publicsuffix`、`text_backend`、`uriparser`、`zlib-ng`、`zstd` 位于 `vendor/`。固定版本、上游源码或数据以及第三方许可随各目录维护。

文本、公共后缀与 HTTP Huffman 表的生成器位于 `scripts/`。HTTP/2 的互操作测试对端和 HPACK 表生成使用 nghttp2。URL 点段处理参考 uriparser 的 BSD 实现。两个上游库都不参与应用链接，HTTP 与 URL 的源码包分别携带采用的 MIT 和 BSD 许可。

跨目标原生库和兼容当前发行布局的构建入口见 [Scoop 构建说明](https://github.com/scoop-lang/scoop/blob/main/scripts/README.md)。

## Linux ARM64 原生验证

在 aarch64 Linux（glibc）上使用匹配工具链的 Scoop 源码目录。下方的 `$compiler/sysroot/libraries/base` 应指向这份工作区，可在独立的编译器源码副本中创建该链接。需要 Python 3.11+、tomli-w、CMake、Ninja、Make、Perl 和 C/C++ 编译工具。运行异步测试的内核和容器策略须允许 `io_uring_setup`、`io_uring_register` 和 `io_uring_enter`。

```sh
compiler=../scoop
target=aarch64-unknown-linux-gnu
work=$(mktemp -d)
CONE_RECIPES='["compression","openssl","pcre2"]' python3 scripts/registry/build_native.py "$compiler" "$work" "$target"
mkdir "$work/$target"
tar xf "$work/$target.tar" -C "$work/$target"
python3 scripts/registry/test_target.py "$target" "$work" "$work/test-base"
```

测试在新目录使用发布脚本组装静态库、头文件和工作区覆盖项，覆盖适用的原生主包及通过测试依赖引入的原生辅助包。仅适用其他系统的包保留原有范围。

## Android 与 Java

Scoop 0.1.11 起可使用 `aarch64-linux-android`，最低 Android 11（API 30）。[Android 开发说明](docs/ANDROID.md)列出了适用的 44 个库、应用目录、系统证书和交叉编译方法。[scoop.jni](src/scoop.jni/README.md) 支持桌面 JVM 与 Android ART。安装 JDK 17 或更新版本后执行 `bash examples/jni/run.sh`，为 Android 配好 SDK、NDK 和调试设备后执行 `bash examples/jni/run.sh android`。

## ARMv7 Linux 与 WASI

从 Scoop 0.1.4 开始可使用下面两个 LLVM 交叉目标。先按[工具链说明](https://github.com/scoop-lang/scoop/blob/v0.1.4/scripts/README.md#显式根帧交叉目标)准备相应的 C sysroot 和 Scoop 系统库，保留宿主生成器。使用与上一节相同的编译器源码和本仓库的 vendor 目录。

| 目标 | 库与使用范围 | 验证 |
| --- | --- | --- |
| `armv7-unknown-linux-gnueabihf` | 42 个适用于 Linux 的库，含平台接口、异步 I/O、SQLite、OpenSSL、HTTP 和音频 | 交叉编译并链接测试程序，在 ARMv7 Linux 上运行。异步 I/O 需要可用的 io_uring |
| `wasm32-wasip1` | [29 个库](scripts/registry/test_target.py)，含同步字节流、时钟、内存缓冲、压缩、正则、SQL 参数和终端协议 | 在 PATH 中提供 Wasmtime，直接执行测试 |

WASI 使用单线程命令模块。文件系统操作、套接字、子进程、系统线程、异步 I/O 和浏览器 Web Audio 不在这组接口中。`--web-resource` 属于浏览器目标。两种 WebAssembly 目标使用各自的 C ABI 和归档。

```sh
compiler=../scoop
cc="$LLVM_SYS_221_PREFIX/bin/clang"
test_cross() {
    target=$1
    work=$(mktemp -d)
    CONE_RECIPES="$3" python3 scripts/registry/build_native.py "$compiler" "$work" "$target"
    mkdir "$work/$target"
    tar xf "$work/$target.tar" -C "$work/$target"
    python3 scripts/registry/test_target.py "$target" "$work" "$work/test-base" \
        --cc "$cc" --native-sysroot "$2"
}
export ARMHF_SYSROOT WASI_SYSROOT
test_cross armv7-unknown-linux-gnueabihf "$ARMHF_SYSROOT" '["compression","pcre2","openssl"]'
test_cross wasm32-wasip1 "$WASI_SYSROOT" '["compression","pcre2"]'
```

CI 使用 Ubuntu 26.04 的 `libc6-dev-armhf-cross` 和 `wasi-libc` 交叉编译静态库，再以 `--package-only` 验证头文件、归档与清单能一起打包。这个步骤不执行目标程序。

## Wasm GC 验证

CI 在 `wasm32-unknown-wasmgc` 上测试 [34 个 Cone](scripts/registry/test_target.py)。复现时准备与上节相同的编译器源码目录，安装对应目标 SDK、Node.js 26、Emscripten 7.0.5、Python 3.13、tomli-w、CMake 和 Ninja。

```sh
compiler=../scoop
target=wasm32-unknown-wasmgc
work=$(mktemp -d)
CONE_RECIPES='["compression","pcre2"]' python3 scripts/registry/build_native.py "$compiler" "$work" "$target"
mkdir "$work/$target"
tar xf "$work/$target.tar" -C "$work/$target"
python3 scripts/registry/test_target.py "$target" "$work" "$work/test-base"
```

测试在独立工作区使用本地依赖和发布用的静态库。浏览器音频输出依赖 Web Audio。`scoop.asyncio` 提供宿主计时器和异步字节流。HTTP 相关测试还会用 Node 启动本地服务，运行 [Fetch 客户端](src/scoop.http.client/README.md#wasm-gc) 的独立应用。套接字、线程池、文件历史、终端设备访问和 `scoop.crypto` 仍限原生目标。

## CI 与 registry 发布

PR 和 `main` 的 CI 在 Linux x86-64 检查整个宿主工作区，运行标准库、归档、XML、JSON、CBOR、SemVer、命令行、TOML、Handlebars 和终端模拟器等通用测试。只有纯 Scoop 包（包括可发布的本地测试依赖）、根 README 或 CI 检查脚本发生变化时，CI 只使用 Linux x86-64，不启动 WebAssembly 或原生归档的交叉构建。纯 Scoop 包没有原生输入、目标限制或平台源码分支。

涉及平台代码或无法确定改动范围时，CI 还会在 Linux ARM64、macOS ARM64 和 Windows x64 上检查平台相关源码，运行平台库、打印、Readline、并发和数据库集成测试。明确仅供非 Apple 平台使用的源码不会申请 macOS。macOS 作业验证 Core Audio，并链接 iOS 真机和模拟器测试程序。Linux x86-64 作业在 HotSpot 上执行 JNI 联调，并交叉编译、链接 Android 测试程序。Linux 作业还核对文本生成器、终端能力表和 HPACK 表、打包所有工作区成员，并走一次 scoop.json 的候选包流程。

在 Windows 上为 OpenSSL 准备原生输入时，MSVC 配方从 `PATH` 中选择自报平台为 `MSWin32` 的 Perl。LLVM-MinGW 配方使用 `MSYS2_ROOT` 指向的 MSYS2 安装中的 Perl、Make 和 shell。未配置时，脚本优先从 `PATH` 中的 `pacman.exe` 定位工具目录，再查找系统盘上的默认安装目录。

每个 Cone 独立发版。先修改并合入对应 `Cone.toml` 的版本，再推送格式为 `<group>/<name>/v<version>` 的标签。下面以 `scoop.json 0.2.0` 为例。

```sh
git tag scoop/scoop.json/v0.2.0
git push origin refs/tags/scoop/scoop.json/v0.2.0
```

标签触发的 Release 会查询同一提交在 `main` 上由 push 触发的 CI。已有成功记录时直接复用，未找到或查询失败时按标签对应的 Cone 运行 CI。纯 Scoop 包只使用 Linux，原生包仍按目标平台构建所需的原生归档。同一提交发布多个包时，可以等 `main` 的 CI 通过后再分别推送标签。

每个标签单独核对清单，按需从该提交的 vendor 源码构建各目标的原生输入，用 Scoop PM 生成源码包、目标包和索引。工作区引用的本地测试辅助 Cone 也可用自己的坐标发版。先发布新依赖，再发布引用它的库。发布时保留当前清单显式声明的 `supported-targets`。纯 Scoop 包默认不设平台限制。只有影响构建的平台依赖才需要限制目标，部分接口按平台选入。自带原生输入的包按源文件的平台条件选择目标。Actions 中手动运行 **Release** 并输入同样格式的坐标，即可从所选 Git ref 生成可下载的 `registry-candidate` 预演产物。

首批支持 Android 的六个含第三方原生输入的包在 [previous_inputs.py](scripts/registry/previous_inputs.py) 中按完整标签指定了旧版本。旧目标的 vendor 源码与构建配方未变化。发布时校验 registry 对应归档的 SHA-256，只取第三方头文件和静态库。所有 Scoop、C 胶水和清单来自对应标签，新增 Android 目标在 Linux 上构建。后续版本默认恢复完整构建。

[原生输入清单](scripts/registry/native_inputs.toml) 记录构建配方产出的静态库、提供这些库的 Cone 坐标、公开头文件和许可证。发布计划和打包使用同一份清单，按目标匹配 `native.libraries` 和 `native.include`。使用公共 `include` 的包只带入所声明静态库的头文件。使用独立目录的包按目录及其子目录匹配。每份静态库只随提供方发布，同组的使用方需要声明对应的生产依赖。发布保留清单里的依赖版本和来源。未指定来源的依赖由 Scoop PM 优先匹配工具链产物，再按默认 registry 规则解析。

在仓库 **Settings → Secrets and variables → Actions** 配置两个 secrets `R2_ACCESS_KEY_ID`、`R2_SECRET_ACCESS_KEY`，以及两个 variables `R2_ENDPOINT_URL`（R2 S3 API endpoint）和 `R2_BUCKET_NAME`（`registry`）。标签发布先写 `archives/` 下的归档和 `metadata/<group>/<name>/<version>.json` 版本详情，再条件更新 `packages/<group>/<name>.json` 并同步 `packages.json` 搜索目录。上传中断可从 Actions 重跑失败作业。上传时若该版本已存在且元数据与归档相同，会跳过归档和单包索引的写入，保留撤回状态并重新同步目录。内容冲突时发布失败，不能覆盖已有版本。

CI 和 Release 每次运行都从[官网发行索引](https://release.scoop-lang.org/latest.toml)读取一次最新版本，包括预发布版。各平台使用同一版 Scoop 工具链。[共享发布工作流](.github/workflows/publish-cone.yml) 从对应的 Scoop 版本标签读取目标清单、原生构建脚本和 registry 发布脚本。

正式站点保留手动部署的 `index.html` 和已有的图标、颜色与分类。首次遇到旧版网站目录，发布工具会从稀疏索引和历史源码归档补齐版本详情，并生成带 `search: 1` 的目录。后续发布只合并当前包，遇到并发更新时重新读取最新目录再合并。

发布后用 `scoop pm search --refresh` 查看目录，用 `scoop pm info scoop:scoop.json --refresh` 检查版本详情。已发布的版本保持不变，修订包介绍和作者时发布新的补丁版本。

带原生输入的库通过 `supported-targets` 显式选择 `wasm32-unknown-wasmgc`。该目标的 PCRE2、zlib-ng、Brotli、zstd 和 Skia 归档在 Linux 上由 Emscripten 7.0.5 构建。发版前，CI 选择的 Scoop 版本需要已提供该目标和相应构建脚本。
