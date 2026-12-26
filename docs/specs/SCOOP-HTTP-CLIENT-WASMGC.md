# Wasm GC 的 HTTP 客户端

`wasm32-unknown-wasmgc` 与[原生客户端](SCOOP-HTTP-CLIENT-SPEC.md)使用同一坐标 `scoop:scoop.http.client` 和包名 `scoop.http.client`。普通 GET 与 JSON POST 可以共用一份 Scoop 源码。应用在编译时选择实现，运行时由宿主 Fetch 管理连接和协议。

## 依赖版本

`scoop.platform 0.1.9` 在 Web 上提供系统随机数。HTTP 栈首次支持 Wasm GC 的版本为 `scoop.asyncio 0.1.10`、`scoop.http 0.1.6`、`scoop.http.asyncio 0.1.4` 和 `scoop.http.client 0.1.4`。在应用清单中声明直接使用的库。仅使用客户端时，无须引入 `scoop.http.asyncio`。

## 兼容范围

| 用法 | Wasm GC 的行为 |
| --- | --- |
| `HttpClient.open(scope, config)`、`withHttpClient`、`execute`、`withResponse`、`close` | 保持签名和资源所有权。可并发发起独立请求 |
| `httpRequest(url) { … }`、`copy`、`fields`、`options` | 共用原生请求快照和字段校验，支持绝对 HTTP 和 HTTPS URL |
| `RequestBody.Empty`、`fromByteArray`、`fromText`、`fromJson`、`fromForm` | 可重放的内存快照。支持显式 codec 和类型伴生对象，JSON 仍需显式上限。支持 `writeTo` 和 `writeWithTrailersTo`，后者的 trailers 为空 |
| `response.head`、`status`、`fields`、`url`、`requireSuccess()` | 以宿主可见的最终响应为准。非 2xx 可读取，调用 `requireSuccess()` 才抛出 `HttpStatusException` |
| `response.body` | 共用 `HttpResponseBody`。支持 `readInto`、`copyTo`、`readAllBytes`、`bytes`、`text`、两种 `json`、`isComplete` 和 `close` |
| `httpClientConfig`、`httpCallOptions`、`httpTimeoutOptions` 和 `copy` | 保持构造方式。可设置整次请求、响应头和正文读取超时，重定向和凭据采用下述 Fetch 语义 |
| SSE、NDJSON 与 AWS EventStream | 在事件循环中用 `scoop.http.asyncio.SseSource(response.body)`、`NdjsonSource(response.body)` 或 `AwsEventStreamSource(response.body)` 按需读取。需直接依赖 `scoop.http.asyncio` |

原生专有接口在 Wasm GC 下不参与编译。包括套接字、协议版本选择、TLS 与代理配置、连接池、缓存和认证策略、自动重试、流式上传、客户端 multipart 构造器、文件下载与续传、自动重连的事件源、WebSocket，以及依赖原始报文或连接信息的 trailers、跳转历史和指标。

可使用 `scoop.http.MultipartEncoder` 在内存中编码 multipart 请求，再以 `RequestBody.fromByteArray` 发送。

## 发送、读取与取消

客户端在提交前拒绝带非空正文的 GET 和 HEAD、CONNECT、TRACE、TRACK、受宿主管理的部分请求头以及要求 `neverIndex` 的字段。显式 `Content-Length` 必须与快照长度相符，实际发送的长度由宿主生成。宿主还可能规范化方法、合并或过滤字段，并按页面的跨域策略限制请求。

- 默认 `redirect = HttpFetchRedirect.Error`。浏览器不能逐跳检查原生策略中的重定向次数和 HTTPS 降级限制，默认遇到重定向会使请求失败。显式选择 `HttpFetchRedirect.Follow` 后按宿主策略跳转，结果提供 `response.redirected` 和最终 URL。
- 默认使用 `credentials = "omit"` 和 `cache = "no-store"`。请求选项 `useCookies = true` 选择 `"same-origin"`。Cookie 存储由宿主管理。
- 协议版本为 `HttpVersion.Unknown`。`wireContentLength` 仅解析可见的 Content-Length。宿主负责内容解码，遇到内容编码、跨域过滤或无正文响应时，`body.contentLength` 为 `None`。读取上限作用于实际交付的字节。
- 每次请求持有独立的 AbortController。响应头可用时 `execute` 即返回。正文只能顺序消费，桥接层按需调用 ReadableStream 的 reader，最多保留当前分块的未读部分。提前关闭会中止传输，不会为回收连接读完整个响应。
- 调用方或活动 reader 的 Job 取消时保留取消异常。关闭客户端会中止仍在进行的调用。宿主拒绝请求或读取失败时抛出 `HttpFetchException`。JS 回调在恢复协程前核对所属调用，取消后迟到的 Promise 不会恢复另一条请求。

## 超时

`total` 从执行开始覆盖到正文结束或关闭。`responseHeaders` 涵盖提交请求到取得最终响应头的等待，包括宿主处理的重定向。`readIdle` 限制一次正长度读取等待下一批数据的时间，不计调用者两次读取之间的空闲期。三项默认均为 `None`，请求级超时配置整组替换客户端默认值。

超时会中止底层请求。`HttpTimeoutException.responseBodyBytes` 记录已交付的字节数。Fetch 没有可靠的上传及编码前后传输计数，`requestBodyBytes` 和 `encodedResponseBodyBytes` 在该目标固定为零。未继续读取时，首次关闭会报告尚未观察的超时，重复关闭幂等。

## 宿主与验证

独立应用沿用 `eventLoop().run { … }`。Web 入口只接受返回 `Unit` 的协程块，首次挂起后将控制权交回宿主。在协程块内捕获异步异常。已有窗口的应用直接使用自己的活动协程作用域，避免再启动一个应用根。

生成的 Web 目录中，JavaScript 可按如下方式等待程序结束。同步完成时入口返回退出码，异步完成时返回带有 `done` 和 `close()` 的句柄。

```js
import run from "./app.mjs";

const app = await run({ argv: ["example", "https://example.com/"] });
const exitCode = typeof app === "number" ? app : await app.done;
```

[测试应用](../../src/scoop.http.client/test-web/Cone.toml) 通过本地 overrides 引用同一工作区中的实现。可直接按[客户端 README](../../src/scoop.http.client/README.md#wasm-gc) 运行。测试使用本地 HTTP 服务，包含不结束的正文、超时、并发取消及正在等待响应时关闭应用。仓库的 [Wasm GC 测试流程](../../README.md#wasm-gc-验证) 同时覆盖各库单元测试与这个应用。
