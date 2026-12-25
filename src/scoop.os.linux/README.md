# scoop.os.linux

Linux 和 Android ARM64 的 I/O 扩展，提供拥有原生 file descriptor 的非阻塞 eventfd 计数器。Android 11（API 30）起通过 Bionic 调用内核的事件计数器，可与 epoll 等原生通知接口配合使用。

## 主要 API

| 需求 | 入口 |
| --- | --- |
| 创建计数器 | `EventFd.open` |
| 非阻塞读写 | `EventFd.tryAdd`、`EventFd.tryTake` |
| 原生集成 | `EventFd.withFileDescriptor` |
| 释放资源 | `EventFd.close` |

## 依赖与入门

在应用的 `Cone.toml` 中声明直接使用的库：

```toml
[dependencies]
"scoop:scoop.os.linux" = "0.1.4"
```

以下片段使用公开 API：

```scoop
import scoop.os.linux.io.EventFd

fun main() {
    EventFd
        .open()
        .use { counter ->
            counter.tryAdd(1uL)
            val value = counter.tryTake()
        }
}
```

## 使用约定

仅用于 Linux 目标。空计数器的 `tryTake` 返回 `None`；达到内核容量时 `tryAdd` 返回 false。其他原生错误保留操作与系统错误信息。

file descriptor 只能在 `@Unsafe withFileDescriptor` 的借用回调中使用，离开回调前撤下原生 watch。关闭与并发使用由调用者协调，活动借用期间不能关闭计数器。

## 示例与参考

- [Linux 事件计数器规范](../../docs/specs/SCOOP-OS-SPEC.md#linux-事件计数器)
