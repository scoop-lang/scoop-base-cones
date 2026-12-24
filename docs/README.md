# 基础库文档

各库的 README、示例和测试与源码一起放在 [src](../src/) 下。首次构建请看[开发说明](../README.md#开发)。语言和标准库共用的命名约定见 [Scoop 库 API 风格](https://github.com/scoop-lang/scoop/blob/main/docs/specs/SCOOP-API-STYLE.md)。

## 规范与设计

| 主题 | 规范 | 设计与验证 |
| --- | --- | --- |
| 集合与数值 | [标准基础库](specs/SCOOP-STDLIB-SPEC.md) · [数学](specs/SCOOP-MATH-SPEC.md) | [HashMap 分组探测](program-performance/HASHMAP-SWISS-TABLE.md) · [数学库](math/DESIGN.md) |
| 系统与终端 | [平台库](specs/SCOOP-PLATFORM-SPEC.md) · [操作系统扩展](specs/SCOOP-OS-SPEC.md) · [终端](specs/SCOOP-TERMINAL-SPEC.md) · [Readline](specs/SCOOP-READLINE-SPEC.md) | [操作系统接口](os-libraries/DESIGN.md) · [终端模拟器](../src/scoop.terminal.emulator/README.md) |
| 打印 | [无界面打印](specs/SCOOP-PRINTING-SPEC.md) | [核心设计](printing/DESIGN.md) · [CLI 和平台限制](../src/scoop.printing/README.md) |
| 命令行 | [scoop.cli](../src/scoop.cli/README.md) · [scoop.cli.readline](../src/scoop.cli.readline/README.md) | [补全引擎与 Shell 接入设计](cli/SHELL-COMPLETION.md) |
| 并发与异步 I/O | [并发](specs/SCOOP-CONCURRENT-SPEC.md) · [异步 I/O](specs/SCOOP-ASYNCIO-SPEC.md) | [协程执行器](coroutine-executors/DESIGN.md) · [事件循环后端](asyncio-backends/DESIGN.md) · [性能测量](asyncio-backends/PERFORMANCE.md) |
| 文本处理 | [Unicode](specs/SCOOP-TEXT-BACKEND-SPEC.md) · [字符集](specs/SCOOP-CHARSET-SPEC.md) · [正则表达式](specs/SCOOP-REGEX-SPEC.md) · [Markdown](specs/SCOOP-MARKDOWN-SPEC.md) | [文本后端](text-backend/DESIGN.md) · [正则表达式](regex/INVESTIGATION.md) · [Markdown API](markdown/README.md) |
| 归档 | [公共接口](../src/scoop.archive/README.md) · [ZIP](../src/scoop.archive.zip/README.md) · [TAR、tar.gz 和 tar.xz](../src/scoop.archive.tar/README.md) | [跨格式复制](../src/scoop.archive/README.md#跨格式复制) |
| 数据与存储 | [XML](../src/scoop.xml/README.md) · [JSON](specs/SCOOP-JSON-SPEC.md) · [压缩](specs/SCOOP-COMPRESSION-SPEC.md) · [数据库](../src/scoop.db/docs/specs/SCOOP-DB-SPEC.md) · [TOML](../src/scoop.toml/docs/SPEC.md) | [数据库设计](../src/scoop.db/docs/database/DESIGN.md) · [Handlebars 语义](../src/scoop.handlebars/docs/SEMANTICS.md) |
| 日志和音频 | [日志](specs/SCOOP-LOG-SPEC.md) · [音频](specs/SCOOP-AUDIO-SPEC.md) | [日志设计](log/DESIGN.md) · [音频设计](audio/DESIGN.md) |
| 网络与安全 | [URL](specs/SCOOP-URL-SPEC.md) · [IDNA](specs/SCOOP-IDNA-SPEC.md) · [密码库](specs/SCOOP-CRYPTO-SPEC.md) · [TLS](specs/SCOOP-TLS-SPEC.md) | [TLS 示例](../src/scoop.tls/README.md) · [异步 TLS](../src/scoop.tls.asyncio/README.md) |

## HTTP

- 查询 [HTTP 协议](specs/SCOOP-HTTP-SPEC.md)、[消息工具](specs/SCOOP-HTTP-MESSAGE-SPEC.md)、[客户端](specs/SCOOP-HTTP-CLIENT-SPEC.md)和[服务端](specs/SCOOP-HTTP-SERVER-SPEC.md)的公开接口。
- 处理流式数据时可查 [Multipart](specs/SCOOP-HTTP-MULTIPART-SPEC.md)、[NDJSON](specs/SCOOP-HTTP-NDJSON-SPEC.md)、[AWS EventStream](specs/SCOOP-HTTP-EVENTSTREAM-SPEC.md)、[WebSocket](specs/SCOOP-HTTP-WEBSOCKET-SPEC.md) 和[异步 WebSocket](specs/SCOOP-HTTP-WEBSOCKET-ASYNC-SPEC.md)。
- 实现与测量见[协议后端设计](http-backend/DESIGN.md)、[客户端 API 评审](llm-client/HTTP-CLIENT-REVIEW.md)、[服务端设计](http-server/DESIGN.md)、[迁移性能报告](http-backend/REPORT.md)和[服务端基准](../benchmark/http/README.md)。

## 移动平台

- [Android ARM64 的包与宿主约定](ANDROID.md)和 [JNI 互操作](../src/scoop.jni/README.md)适用于 Android API 30 起的移植。
- [iOS 移植缺口](scoop-ios/LIBRARY-GAPS.md)和[移植计划](scoop-ios/LIBRARY-PORT-PLAN.md)记录设备与模拟器的依赖和验证步骤。
- 鸿蒙平台从[移植调研](harmonyos/LIBRARY-PORT.md)和[基础库接入](harmonyos/BASE-LIBRARIES.md)开始，分项记录见[异步 I/O](harmonyos/ASYNCIO.md)、[终端与 Unix 接口](harmonyos/TERMINAL-OS.md)和 [TLS](harmonyos/TLS.md)。
