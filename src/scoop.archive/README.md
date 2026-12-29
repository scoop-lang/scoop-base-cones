# scoop.archive

归档的公共读写接口。输入可以是 `Array<Byte>`、`NativeByteBuffer` 的可读区或同步 `ByteSource`。输出可以是 `NativeByteBuffer` 或 `ByteSink`。整个过程都可以在内存中完成。

| 入口 | 读取选项 | 写入选项 | 读取方式 |
| --- | --- | --- | --- |
| [ZipArchive](../scoop.archive.zip/README.md) | `ZipReadOptions` | `ZipWriteOptions` | 缓存压缩输入并定位中央目录，逐条解压 |
| [TarArchive](../scoop.archive.tar/README.md) | `TarReadOptions` | `TarWriteOptions` | 顺序读取，接受已经解压的流 |
| [TarGzip](../scoop.archive.tar/README.md#压缩流) | `CompressedTarReadOptions` | `TarGzipWriteOptions` | 边解压 gzip 边读取 TAR |
| [TarXz](../scoop.archive.tar/README.md#压缩流) | `CompressedTarReadOptions` | `TarWriteOptions` | 按 LZMA2 数据块解压并读取 TAR |

实现 `ArchiveProvider`、`ArchiveFormat`、`ArchiveReader` 或 `ArchiveWriter` 时，打开、创建、读取和写入操作允许传播异常，效应上界为 `!{Throw<Throwable>}`。需要任务绑定的实现可在构造读写器时保存具体值，或在操作内部提供绑定。

## 跨格式复制

使用默认选项时，`ArchiveProvider` 可在运行时接收任意格式。下面的函数把当前条目的读取器直接交给目标写入器，避免把每个文件都转成数组。调用前在应用的 `Cone.toml` 中声明直接使用的库。

```toml
[dependencies]
"scoop:scoop.archive" = "0.2.0"
"scoop:scoop.archive.tar" = "0.2.0"
"scoop:scoop.archive.zip" = "0.2.0"
"scoop:scoop.platform" = "0.2.0"
```

```scoop
import scoop.archive.*
import scoop.archive.tar.*
import scoop.archive.zip.*
import scoop.platform.io.*

fun convert(source: ByteSource, from: ArchiveProvider, sink: ByteSink, to: ArchiveProvider) {
    from.open(source).use { reader ->
        to.create(sink).use { writer ->
            while (true) {
                val entry = reader.next() ?: break
                if (!to.capabilities.write.supports(entry.kind))
                    throw ArchiveException(ArchiveFailureKind.Unsupported, entry.name)
                writer.add(entry, reader)
            }
            writer.finish()
        }
    }
}

fun main() {
    val input = ArchiveByteSink()
    ZipArchive.create(input, ZipWriteOptions(level = 5)).use { writer ->
        writer.addFile("hello.txt", "你好".toByteArray())
        writer.finish()
    }
    val output = ArchiveByteSink()
    convert(ArchiveByteSource(input.toByteArray()), ZipArchive, output, TarXz)
    TarXz.open(output.toByteArray()).use { reader ->
        println(reader.next()!!.name)
        println(reader.readText())
        reader.next()
    }
}
```

## 读写约定

- `ArchiveByteSource` 只读取构造时指定的数组范围。在 Wasm GC 上分块读取时，每次只把当前块复制到线性内存，临时空间随本次读取的字节数变化。
- `ArchiveEntry` 描述名称、未压缩字节数、类型、链接目标、Unix 模式和修改时间。名称和链接目标按归档中的原值返回。库不访问这些路径。写入文件系统时由调用方决定目录边界和链接策略。
- `ArchiveReader.next()` 选择下一个条目，并跳过上个条目剩下的内容。读取器本身是当前条目的 `ByteSource`。对正数长度的请求返回 0 表示当前条目结束，`next()` 返回 `None` 表示整个归档结束。需要完整校验时读至 `None`。
- `ArchiveWriter.add(entry, source)` 恰好读取 `entry.size` 字节。内存写入还可用 `add(entry, bytes)`、`addFile(name, bytes)` 和 `addDirectory(name)`。调用 `finish()` 写出结束记录并刷新输出。失败时丢弃不完整的输出。
- `open` 和 `create` 借用传入的流和缓冲区。读操作推进读位置，写操作追加到写位置并按需扩容。用 `use` 或 `close()` 释放内部资源，提前关闭不会完成剩余校验或补写结束记录。
- `ArchiveLimits` 默认允许 100000 个条目、单个条目 1 GiB、总计 4 GiB，跳过的条目也计入。格式可以单独限制压缩输入、元数据和整条解压流。归档解析错误使用 `ArchiveException.kind` 区分格式无效、截断、暂不支持、校验失败和超限。底层 I/O 或外层 gzip 编解码异常会传递给调用方。

## 新增格式

实现 `ArchiveFormat<R, W>`，指定自己的读写选项类型、格式名、`capabilities` 以及带选项和使用默认选项的流式入口。接口已提供数组和原生缓冲区适配器，可以像 ZIP 一样覆盖内存入口。新增格式无需修改公共格式清单。

`ArchiveCapabilities.read` 与 `.write` 分开描述是否能增量处理、支持的条目类型、Unix 模式、修改时间、条目压缩和正文校验。外层压缩与条目压缩相互独立。需要按格式设置选项时可使用具体对象，也可持有 `ArchiveFormat<ZipReadOptions, ZipWriteOptions>` 这样的类型。
