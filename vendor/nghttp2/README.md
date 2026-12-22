# nghttp2 1.70.0

固定版本：[v1.70.0](https://github.com/nghttp2/nghttp2/tree/v1.70.0)。`nghttp2-1.70.0.tar.gz` 是该官方 tag 的 [源码归档](https://codeload.github.com/nghttp2/nghttp2/tar.gz/refs/tags/v1.70.0)，保留完整源码；MIT 许可证另复制为 COPYING。

Scoop 的 HTTP/2 与 HPACK 实现使用普通 Scoop。此归档用于生成协议表。旧版互操作测试也曾使用这份归档。

- 在本仓库运行 `python3 scripts/generate_http_tables.py`，从固定版本重新生成 HPACK Huffman 数据。日常编译直接读取已提交的表。
- 复现历史测试时，在[当时的工具链版本](https://github.com/scoop-lang/scoop/blob/4fdfcf3115091b16a1b700de58b6a8cad8075d8e/scripts/build_nghttp2.py)中运行 `python3 scripts/build_nghttp2.py --target <triple>`，为 `http2-consumer` 互操作 fixture 准备独立的 C 对端。该对端使用 `sysroot/lib/<triple>/nghttp2/` 下的 `include/` 和 `lib/libnghttp2.a`。普通应用、target 发行包和 HTTP Cone 的 registry 原生归档都不需要这份库。[互操作 fixture](https://github.com/scoop-lang/scoop/tree/4fdfcf3115091b16a1b700de58b6a8cad8075d8e/tests/fixtures/libraries/http2-consumer)

Windows 使用 Ninja，Microsoft target 使用 x64 SDK／MSVC 开发环境及动态 CRT `/MD`；两个 LLVM-MinGW target 通过 `--cc` 选择各自 CRT prefix 的 Clang。测试对端使用统一的 `libnghttp2.a` 文件名，COFF 内容不变。使用 `--build-dir E:/scoop-work/nghttp2/<target>` 可把源码、对象及临时文件放到另一磁盘；重复准备直接复用未变化的输入和现有结果。
