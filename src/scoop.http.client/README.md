# scoop.http.client

应用层 HTTP/1.x／HTTP/2 客户端，提供请求、响应、连接池、认证、缓存、下载、SSE 和 HTTP/1.1 WebSocket。底层协议、TLS、URL、字符集和压缩由各自的系统库提供。

在 `wasm32-unknown-wasmgc` 上，客户端通过宿主 Fetch 发送请求。下面的 GET 示例以及 [JSON POST](examples/post_json.scoop) 的调用方式保持不变。请求体使用内存快照，响应体按需读取。原生目标的连接池、TLS、代理、文件下载、自动重试和 WebSocket 等接口只在相应目标编译。

## 主要 API

| 需求 | 入口 |
| --- | --- |
| 客户端作用域 | `withHttpClient`、`HttpClient.open` |
| 请求与响应 | `httpRequest`、`RequestBody`、`execute`、`withResponse` |
| 消费正文 | `bytes`、`text`、JSON、`readInto`、`copyTo` |
| 连接和策略 | `httpClientConfig` 的 pool、timeouts、redirects、retries、authentication、proxy |
| 持续或文件传输 | `download`、`resumeDownload`、SSE、WebSocket |
| 观测 | 请求 observer、`response.metrics` |

## 依赖与入门

在应用的 `Cone.toml` 中声明直接使用的库：

```toml
[dependencies]
"scoop:scoop.asyncio" = "0.1.10"
"scoop:scoop.url" = "0.1.1"
"scoop:scoop.http.client" = "0.1.5"
```

以下片段使用公开 API：

```scoop
import scoop.asyncio.*
import scoop.http.client.*
import scoop.url.Url

fun main() {
    eventLoop()
        .run {
            withHttpClient { client ->
                val request = httpRequest(Url.parse("https://example.com/"))
                client
                    .withResponse(request) { response ->
                        response.requireSuccess()
                        println(response.body.text(1_048_576L))
                    }
            }
        }
}
```

## Wasm GC

在独立应用中，`eventLoop().run` 的协程块返回 `Unit`。请求挂起后调用方把控制权交还给宿主。将异步错误处理放在协程块内，JavaScript 等待应用句柄的 `done`。已有窗口的应用可直接在窗口协程中调用 `withHttpClient`。

Fetch 默认拒绝重定向并省略凭据。允许按宿主规则跳转时可设置 `httpClientConfig { redirect = HttpFetchRedirect.Follow }`。`timeouts` 支持 `total`、`responseHeaders` 和 `readIdle`。响应头受宿主过滤，`version` 为 `HttpVersion.Unknown`。详见[兼容性表和宿主接入](../../docs/specs/SCOOP-HTTP-CLIENT-WASMGC.md)。

本仓库的[独立测试应用](test-web/src/main.scoop) 直接引用工作区源码。安装 Wasm GC SDK、Emscripten 和 Node 后，在仓库根目录运行以下命令。

```sh
scoop build src/scoop.http.client/test-web --target wasm32-unknown-wasmgc --release --offline
node src/scoop.http.client/test-web/run.mjs
```

## 原生目标的使用约定

`HttpObserver` 的事件回调和 Bearer 认证的令牌加载、刷新回调使用 `!{Context<EventLoop>, Throw<Throwable>}`。如果回调还需要其他动态绑定，可在注册前取得所需的值并让闭包捕获它。

在长期运行的应用中复用 client，并在所属 CoroutineScope 结束前关闭。`withResponse` 关闭响应；直接 execute 得到的结果由调用者负责。非 2xx 仍是可消费响应，`requireSuccess` 才把它转换为状态异常。

正文只有一个消费位置。缓冲读取显式提供 maxBytes，大正文用流式复制；自动解码支持 gzip、deflate、Brotli、zstd，原响应字段和线上 Content-Length 保留。

HTTPS 默认系统信任，并按 ALPN 选择 H2 或 H1；明文默认 H1，prior knowledge／h2c 显式配置。重试同时检查方法语义和 body 可重放性。取消等待 I/O、来源任务及 finally 完成，H2 单请求失败不终止其他共享流。

URL／IDNA 的 profile 和 Unicode 基线由对应库定义，当前 IDNA 为 Unicode 18。HTTP/3 与 HTTP/2 WebSocket 不在当前客户端范围。

## 示例与参考

- [GET 与类型化 JSON 示例](examples/README.md)
- [客户端规范](../../docs/specs/SCOOP-HTTP-CLIENT-SPEC.md)
- [URL](https://github.com/scoop-lang/scoop-base-cones/blob/main/src/scoop.url/README.md)
- [IDNA](https://github.com/scoop-lang/scoop-base-cones/blob/main/src/scoop.idna/README.md)
- [压缩](https://github.com/scoop-lang/scoop-base-cones/blob/main/src/scoop.compression/README.md)
