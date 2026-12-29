# scoop.asyncio

异步文件、网络、计时与进程 I/O 库。`EventLoop` 在所属线程上驱动 core 的结构化协程，读写和定时等待会真正挂起。独立宿主可以通过 `scoop.asyncio.host` 接入已有事件循环。

在 `wasm32-unknown-wasmgc` 上提供异步字节流、`useAsync`、`sleep` 和可取消计时器。独立应用通过 `eventLoop().run` 启动一个返回 `Unit` 的根协程，挂起后由宿主回调驱动。应用可以用它运行 [Fetch 客户端](../scoop.http.client/README.md#wasm-gc)。文件、套接字和子进程接口限原生目标。

在 Android ARM64 API 30 及以上版本，`EventLoop.spawnPty` 支持双向传输、调整终端大小、等待和关闭子进程。应用可以选择有执行权限的程序，例如 `/system/bin/sh`。使用 `openTty()` 时需要进程已经关联终端。

## 主要 API

| 需求 | 入口 |
| --- | --- |
| 运行任务 | `eventLoop`、`PlatformEventLoop.run`、`currentEventLoop` |
| 定时等待 | `EventLoop.sleep`、`EventLoop.schedule` |
| 异步字节流 | `AsyncByteSource`、`AsyncByteSink`、`AsyncByteStream` |
| 文件与目录 | `openFile`、异步 metadata、目录迭代与文件传输 |
| 网络 | 异步 DNS、TCP listener／stream、UDP、连接配置与 SOCKS5 |
| 资源与宿主 | `AsyncCloseable`、`useAsync`、`PlatformEventLoop.attach` |

调用 `EventLoop.schedule` 需要当前的 `Context<EventLoop>`，并可能抛出异常。通知回调在事件循环所属线程上延迟执行，效应上界为 `!{Throw<Throwable>}`。它不会继承登记时的动态绑定。如需访问绑定值，请在登记前读取，或在回调里显式安装绑定。

`AsyncCloseable.close`、`AsyncByteSource.readInto`、`AsyncByteSink.writeFrom`、`AsyncByteSink.flush` 以及文件、目录、TCP、UDP、终端和 `EventLoop` 的挂起操作可以要求调用者提供 `Context<EventLoop>`，也可以抛出异常。实现若不需要事件循环，可以声明更小的效应行。

`TcpConnectOptions.onEvent`、`EventLoopHost.watch`、`EventLoopWatch.remove` 和 `EventLoop.attach` 的通知回调上界为 `!{Throw<Throwable>}`。传给 `EventLoopSession.post` 的代码在会话作用域内执行，还能使用 `Context<EventLoop>` 和 `Context<Job>`。这些回调在注册时就会检查效应行。

## 依赖与入门

在应用的 `Cone.toml` 中声明直接使用的库：

```toml
[dependencies]
"scoop:scoop.asyncio" = "0.1.10"
```

以下片段使用公开 API：

```scoop
import scoop.asyncio.*
import scoop.time.Duration

fun main() {
    val loop = eventLoop()
    loop
        .run {
            loop.sleep(Duration.milliseconds(20L))
            println("ready")
        }
}
```

## 配置工作线程

使用 `ThreadAttributes` 时，显式依赖 `"scoop:scoop.platform" = "0.1.8"`。协程 worker 和阻塞池分别配置。

```scoop
import scoop.asyncio.asyncRuntime
import scoop.platform.concurrent.ThreadAttributes

fun main() {
    val runtime = asyncRuntime {
        workers = 2
        threadAttributesByIndex { index -> ThreadAttributes(name = f"net-${index}") }
        blocking {
            threads = 1
            threadAttributes = ThreadAttributes(name = "disk")
        }
    }
    runtime.run { println("ready") }
}
```

工厂保存属性和序号函数的快照，接受 `run` 后才创建线程。`eventLoop` 同样支持 `blocking { … }`，并保留调用 `run` 或 `attach` 的宿主线程设置。借用外部池时在创建该池时设置属性。初始化失败从启动入口抛出，用户根任务不会执行。

## 使用约定

任务由调用方的 `CoroutineScope` 管理，取消与退出会等待实际 I/O 和子任务收尾。异步资源使用 `useAsync` 或明确的 `try`／`finally` 关闭。

读写允许短操作；buffer 的位置表示实际接受或交付的字节数。原生借用不能跨挂起保存，关闭过程须等在途操作归还资源。

`PlatformEventLoop.run` 适合本库拥有主循环的程序。已有 GUI 或移动宿主使用 attach 合同；窗口程序优先使用 `scoop.window.asyncio`，使任务恢复与 UI 更新共享 owner。

## 接入外部事件循环

0.1.7 将主机名重载放回 `EventLoop` 接口并提供默认实现。自定义循环可直接继承它。请使用 Scoop 0.1.8 或更新版本编译跨 Cone 实现类。升级时删掉单独的 `import scoop.asyncio.connectTcp`，通配导入和调用写法不变。

`EventLoop.connectTcp(host, port, options)` 使用当前循环的 `resolve`、`connectTcp(address)` 和 `sleep`。原生循环和自定义循环共用双栈地址竞速、阶段超时和未交付连接清理。IPv4 地址先到时最多等 `resolutionDelay` 让 IPv6 赶上。所有连接尝试从首个候选即将启动时起共用 `connectTimeout`。

在 macOS、Linux 和 Android 上，导入 `scoop.asyncio.host.waitReadable` 后，可在 `PlatformEventLoop.run` 或 `attach` 的任务中用 `@Unsafe { loop.waitReadable(fd) }` 等待外部描述符，例如另一个循环的 kqueue 或 epoll。调用者须保证 fd 有效、支持读就绪通知，且借用期间不关闭或替换它。循环不读取数据、不改变文件标志，也不关闭 fd。

一次返回只提示调用者重新做非阻塞查询。EOF、挂断、错误或已经失效的就绪也可能触发通知，允许查询结果为空。需要继续观察时再次调用。负数 fd 抛出 `IllegalArgumentException`，原生等待失败抛出 `PlatformException`。取消等待后要等挂起调用真正退出才可关闭 fd，例如先取消子任务，再等待 `join()` 完成。

## 示例与参考

- [任务、TCP 与 PTY 示例](examples/README.md)
- [异步 I/O 规范](../../docs/specs/SCOOP-ASYNCIO-SPEC.md)
- [窗口异步桥](https://github.com/scoop-lang/scoop-ui/blob/main/src/scoop.window.asyncio/README.md)
