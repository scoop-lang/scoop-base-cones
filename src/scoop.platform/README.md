# scoop.platform

跨平台的同步操作系统接口，提供文件、目录、进程、线程、锁、内存、时钟与网络。公共类型保留操作系统返回的错误信息和路径表示；平台特有扩展由 `scoop.os.*` 的独立 Cone 提供。

Android ARM64 API 30 及以上版本支持 `Command.spawn`、管道和 PTY。应用要传入可访问的工作目录，子进程仍受应用权限和 SELinux 策略约束。见 [Android 说明](../../docs/ANDROID.md)。

ARMv7 Linux 的目标查询返回 `Architecture.Armv7` 与 `OperatingSystem.Linux`。传递 pthread 标识和 `size_t` 时按 32 位 C ABI 声明参数。

WASI Preview 1 的目标查询返回 `Architecture.Wasm32` 与 `OperatingSystem.Wasi`。可以使用词法路径、字节缓冲区、同步流、标准输出和错误流、单线程互斥锁，以及系统与单调时钟。缓冲区通过 `use` 或 `close()` 及时释放。

Wasm GC 提供词法路径、`resourceBytes(name)`、原生字节缓冲区、同步字节流与文本流，以及宿主的标准输出和错误流。使用 `--web-resource` 打包要读取的资源。用 `use` 或 `close()` 释放线性内存中的缓冲区。

Wasm GC 的 `SystemRandom` 通过宿主 Web Crypto 填充随机字节，支持 UUID 生成。宿主没有安全随机源时会抛出 `PlatformException`。

Wasm GC 在单线程上运行，`currentThreadId` 在实例内保持稳定，`Mutex` 重入会失败。`SystemClock` 和 `MonotonicTimeSource` 分别读取宿主的实时时钟和单调时钟。目标查询返回 `Architecture.Wasm32` 和 `OperatingSystem.Unknown`。

线程设置可以重复用于多次启动。`ThreadAttributes.onStart` 和 POSIX 的 `withPthreadAttributes` 会保存传入的函数，回调的行上界是 `!{Throw<Throwable>}`。需要使用上下文的值时，在创建设置时读取并捕获该值。

## 主要 API

| 需求 | 入口 |
| --- | --- |
| 文件与目录 | `scoop.platform.fs.Path`、`File`、`OpenOptions`、目录迭代 |
| 同步流和标准流 | `scoop.platform.io`、`ByteSource`、`ByteSink`、`standardOutput` |
| 网络 | `scoop.platform.net` 的地址、DNS、TCP／UDP |
| 线程与同步 | `scoop.platform.concurrent.Thread`、`ThreadAttributes`、`Mutex`、`ConditionVariable` |
| 进程和环境 | `scoop.platform.process`、`scoop.platform.env` |
| 原生内存和系统服务 | `NativeByteBuffer`、`NativeMemory`、系统时钟与随机源 |

## 依赖与入门

在应用的 `Cone.toml` 中声明直接使用的库：

```toml
[dependencies]
"scoop:scoop.platform" = "0.1.10"
```

以下片段使用公开 API：

```scoop
import scoop.platform.fs.Path
import scoop.platform.fs.exists

fun main() {
    val path = Path.fromString(".")
    println(path.exists())
}
```

## 按文件授权保存

先完成序列化，再根据实际授权选择保存方式。两种写入都在调用线程上执行。请在工作线程上处理大文件，并确保写入期间没有其他写入者。

| 授权 | 调用 | 保证 |
| --- | --- | --- |
| 能在目标目录创建、移动和删除文件 | `path.writeAtomically(bytes, replaceExisting = true)` | 排他创建同目录临时文件，写完并同步、关闭后用一次原生移动提交。默认拒绝覆盖重名文件。 |
| 只能读写选择器交付的现有普通文件 | `path.replaceInPlace(bytes, maxBackupBytes = limit)` | 只打开目标一次，备份旧字节，写入并截断到新长度，最后同步。保存失败时尽力恢复旧内容和长度。 |

例如，鸿蒙文档选择器可能已经创建零字节文件。只要有该文件的读写权限，就可以用下面的函数保存。示例中的 128 MiB 限制针对原内容的内存备份，可按应用预算调整。

```scoop
import scoop.platform.fs.*

fun saveSelected(path: Path, bytes: Array<Byte>) {
    path.replaceInPlace(bytes, maxBackupBytes = 128L * 1024L * 1024L)
}
```

- `writeAtomically` 依赖文件系统的重命名语义，失败会尝试删除临时文件，绝不自动改成原地覆盖。新文件使用创建时的权限，目录本身没有同步。
- `replaceInPlace` 无原子性保证。缺少读写权限、目标不存在或旧文件超过备份上限时，写入前即失败。恢复成功时重抛原异常。恢复也失败时，`FileRecoveryException` 的 `writeFailure` 与 `recoveryFailure` 分别保留两次异常，此时应提醒用户检查文件。读者可能看到中间状态，进程崩溃和断电也可能留下部分内容。
- 两个入口都接受可选的末尾回调 `cancelled = { token.isCancelled }`。当回调返回 `true` 时抛出 `CancellationException`，已开始的原地修改仍尝试恢复。目录模式在移动前最后检查一次，原地模式在同步前最后检查一次。提交完成后到达的取消不会撤销保存。

## 配置线程

`Thread.start { … }` 使用系统默认值。需要调整线程时，向 `Thread.start` 传入可复用的 `ThreadAttributes`。以下示例让系统为线程分配至少 2 MiB 的栈，并请求后台调度。

```scoop
import scoop.platform.concurrent.*

fun main() {
    val settings = threadAttributes {
        name = "indexer"
        stackSize = 2097152L
        priority = ThreadPriority.Background
        onStart { println(currentThreadId().value) }
    }
    Thread.start(settings) { println("ready") }.join()
}
```

- `stackSize` 单位为字节，0 沿用默认值。Windows 设置栈预留量。名称按 UTF-8 计算，Apple 最多 63 字节，Linux 最多 15 字节。过长会报错。
- `ThreadPriority.Default` 保留原生设置，`Normal` 显式请求普通优先级。提高优先级可能需要权限。
- `cpuAffinity = CpuSet.of(2, 3)` 将线程限制在指定的逻辑 CPU 上。应从当前环境允许的编号中选择。Windows 的编号为组号 × 64 加组内序号，每个集合只能包含同一组中的 CPU。Apple 不支持精确绑核，显式请求会抛出 `PlatformException`。
- `onStart` 在新线程上、正文之前运行。`start` 等它执行完才返回，因此回调不能等待创建者取得线程句柄。初始化失败会回收线程并从 `start` 抛出原异常，正文异常由 `join` 观察。

### 定制 POSIX 属性

在 POSIX 目标上，`scoop.platform.native.withPthreadAttributes` 返回带配置回调的新值。下面的函数将栈保护区设为 64 KiB。

```scoop
import scoop.platform.concurrent.ThreadAttributes
import scoop.platform.native.withPthreadAttributes

@Extern(name = "pthread_attr_setguardsize")
private fun setGuardSize(attributes: Ptr<Unit>, bytes: ULong): Int

fun guardedThread(): ThreadAttributes {
    @Unsafe {
        return ThreadAttributes().withPthreadAttributes { attributes ->
            @Unsafe {
                return@withPthreadAttributes setGuardSize(attributes, 65536uL)
            }
        }
    }
}
```

每次启动时，创建者应用常规创建属性后才调用回调，回调可覆盖这些值。指针仅在回调中有效。返回 0 表示成功，非零值按 POSIX 错误码处理。禁止保存、复制、销毁或重新初始化属性，禁止设置自有栈地址或 detached 状态。库负责销毁属性并维护 join 句柄。

## 使用约定

这些入口在调用线程上执行，等待文件、网络或进程时可能阻塞。协程中需要真正挂起的 I/O 时使用 `scoop.asyncio`；仅把同步函数放进挂起函数不会改变它的阻塞行为。

`Path` 与 `OsString` 保留平台路径的表示能力。只有确实需要展示文本时才做字符串转换，I/O 错误按原操作报告。文件、socket、线程和原生内存按各自关闭或等待合同使用。

桌面与移动目标的能力存在差异，具体入口以目标条件和声明为准。Unix、Linux、Windows、macOS 和 iOS 的扩展不能用跨平台接口的名称推测。

## 示例与参考

- [文件与线程示例](examples/README.md)
- [平台库规范](../../docs/specs/SCOOP-PLATFORM-SPEC.md)
- [操作系统扩展规范](../../docs/specs/SCOOP-OS-SPEC.md)
- [异步 I/O](https://github.com/scoop-lang/scoop-base-cones/blob/main/src/scoop.asyncio/README.md)
