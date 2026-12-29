# scoop.concurrent

协程与线程之间的并发工具库，提供 channel、异步锁、多线程执行器和阻塞任务池。它把 core 的结构化任务模型连接到真实工作线程，适合需要并行计算或跨任务通信的程序。

执行器和阻塞任务池会保存 `invokeOnTermination` 和 `threadAttributesByIndex` 登记的回调。它们与工作线程驱动的 `enter()`、`poll()`、`park()`、`wake()`、`close()` 一样，效应上界都是 `!{Throw<Throwable>}`。工作线程可以在登记时的调用栈退出后执行这些操作。如果回调依赖当前绑定，请在登记前读取所需的值，或在回调中显式安装绑定。

Wasm GC 和 WASI 可使用 `Channel`、`AsyncMutex` 和 `AsyncConditionVariable`。多线程执行器与阻塞任务池需要原生线程。

## 主要 API

| 需求 | 入口 |
| --- | --- |
| 任务通信 | `Channel<T>`、`TrySendResult`、`TryReceiveResult<T>` |
| 挂起同步 | `AsyncMutex`、`AsyncMutexGuard`、`AsyncCondition` |
| 多线程调度 | `MultiThreadExecutor`、`multiThreadExecutor`、`ExecutorBuilder` |
| 阻塞计算 | `BlockingTaskPool`、执行器的 `blocking` 配置 |
| 工作线程驱动 | `CoroutineWorkerDriver` |

## 依赖与入门

在应用的 `Cone.toml` 中声明直接使用的库：

```toml
[dependencies]
"scoop:scoop.concurrent" = "0.2.0"
```

以下片段使用公开 API：

```scoop
import scoop.concurrent.Channel

suspend fun reportReady(channel: Channel<String>) {
    channel.send("ready")
}

suspend fun waitForReady(channel: Channel<String>): String = channel.receive()
```

## 工作线程属性

直接使用线程属性时，还需依赖 `"scoop:scoop.platform" = "0.2.0"`。下例给两条协程线程分别命名，阻塞线程使用独立的栈大小。

```scoop
import scoop.concurrent.multiThreadExecutor
import scoop.platform.concurrent.ThreadAttributes

fun main() {
    multiThreadExecutor {
        workers = 2
        threadAttributesByIndex { index -> ThreadAttributes(name = f"cpu-${index}") }
        blocking {
            threads = 1
            threadAttributes = ThreadAttributes(name = "files", stackSize = 2097152L)
        }
    }.use { executor -> println(executor.isShutdown) }
}
```

固定属性和按序号配置可以互相替换，以最后一次选择为准。各组序号独立，从 0 开始。创建者在线程启动前求值一次，`onStart` 在该工作线程上运行。初始化失败会停止并回收先前启动的线程。属性约束原生线程，协程仍可在不同 worker 上恢复。

独立池可以写成 `BlockingTaskPool(2, settings)` 或 `BlockingTaskPool(2) { index -> ThreadAttributes(name = f"io-${index}") }`。用 `blocking(pool)` 借用时，属性和关闭责任都留给原所有者。

## 使用约定

`send`／`receive` 在需要等待时挂起；`trySend`／`tryReceive` 立即返回状态。channel 关闭、取消和缓冲中的剩余元素有各自的明确语义，使用者应处理正常结束与失败。

`AsyncMutex.withLock` 在成功和异常出口归还 guard，适合保护挂起任务共享的数据。多线程执行器会让任务在不同工作线程恢复；应用仍负责共享可变状态的同步。

线程并行与异步 I/O 是不同能力。网络和文件事件循环由 `scoop.asyncio` 提供，UI 状态与原生窗口仍必须回到其 owner 线程操作。

## 示例与参考

- [并发库规范](../../docs/specs/SCOOP-CONCURRENT-SPEC.md)
- [channel 实现与声明](shared/channel.scoop)
- [异步 I/O](https://github.com/scoop-lang/scoop-base-cones/blob/main/src/scoop.asyncio/README.md)
