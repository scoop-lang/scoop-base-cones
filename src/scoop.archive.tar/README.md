# scoop.archive.tar

按顺序读写 TAR 归档。输入可以是 `Array<Byte>`、`NativeByteBuffer` 的可读区或任意同步 `ByteSource`，输出使用 `ByteSink`。无需查找、回退或创建临时文件。

## 内存读写

在应用清单中声明直接使用的包。

```toml
[dependencies]
"scoop:scoop.archive" = "0.1.0"
"scoop:scoop.archive.tar" = "0.1.0"
"scoop:scoop.platform" = "0.1.6"
```

```scoop
import scoop.archive.*
import scoop.archive.tar.*
import scoop.platform.io.readAllBytes

fun main() {
    val output = ArchiveByteSink()
    TarArchive.create(output).use { writer ->
        writer.addDirectory("notes")
        writer.addFile("notes/hello.txt", "你好".toByteArray())
        writer.finish()
    }

    TarArchive.open(output.toByteArray()).use { reader ->
        while (true) {
            val entry = reader.next() ?: break
            if (entry.kind == ArchiveEntryKind.File)
                println(entry.name + " " + String.fromUtf8(reader.readAllBytes()))
        }
    }
}
```

## 流和选项

- `reader` 本身是当前条目的 `ByteSource`。大文件可用 `reader.copyTo(sink)` 分块复制。再调 `next()` 时自动跳过未读内容和填充。普通 TAR 读到两块全零结束标记后返回 `None`，保留其后的字节。
- `writer.add(entry, source)` 从当前位置读取恰好 `entry.size` 字节。调用 `finish()` 写出结束块并刷新。读写器都借用调用者提供的流和缓冲区，`close()` 仅释放内部资源。
- `TarReadOptions` 使用 [ArchiveLimits](../scoop.archive/README.md) 限制条目数量、单个条目和累计大小，跳过的条目也计入。每个条目前的扩展头数据合计默认最多 1 MiB，可通过 `maxMetadataBytes` 调整。
- `TarWriteOptions()` 在 Ustar 无法表示路径、链接目标、大小或修改时间时自动写入 PAX 记录。`TarWriteOptions(TarFormat.Ustar)` 遇到这些字段会在输出该条目前拒绝写入。
- 支持普通文件、目录、符号链接、硬链接、Unix 模式和秒级修改时间。读取时还兼容 GNU 长名称、长链接和二进制数字。名称按 UTF-8 处理。设备和稀疏文件不受支持。仅返回路径和链接原值，不执行文件系统操作。
- `TarArchive.capabilities` 分别描述读写能力。TAR 校验每个头的校验和，条目正文自身没有校验和。

## 压缩流

`TarGzip.open(input)` 读取 tar.gz，`TarGzip.create(sink)` 写入 tar.gz。可以用 `TarGzipWriteOptions` 同时指定 TAR 和 gzip 参数。`CompressedTarReadOptions.maxOutputBytes` 默认限制解压后总大小为 8 GiB，包含头、填充和结束块。读到 `next()` 返回 `None` 时，快捷入口会读完外层流并验证尾部。提前关闭会跳过剩余校验。

已有解压流（例如 `scoop.compression.DecompressionSource`）可直接传给 `TarArchive.open(source)`。外层解压器的剩余读取、校验和关闭由调用者负责。

`TarXz.open(input)` 和 `TarXz.create(sink)` 读写 tar.xz。读取选项同 tar.gz，写入时使用 `TarWriteOptions`。两个快捷入口都支持数组、原生缓冲区和字节流输入，输出可直接传入原生缓冲区。

```scoop
import scoop.archive.*
import scoop.archive.tar.*
import scoop.platform.memory.NativeByteBuffer

fun main() {
    NativeByteBuffer.allocate().use { buffer ->
        TarXz.create(buffer).use { writer ->
            writer.addFile("readme", "hello".toByteArray())
            writer.finish()
        }
        TarXz.open(buffer).use { reader ->
            while (true) {
                val entry = reader.next() ?: break
                println(entry.name)
            }
        }
    }
}
```

XZ 使用纯 Scoop 实现，无需安装系统命令。读取支持 [XZ 格式](https://tukaani.org/xz/xz-file-format.txt) 的单个 LZMA2 过滤器、多块、串联流、无校验、CRC32 和 CRC64。每个流最多 1048576 个块，字典上限为 64 MiB，解码时每次最多产生 2 MiB。遇到其他过滤器、过滤器链和 SHA-256 校验会明确报错。写入使用独立的 64 KiB LZMA2 数据块及 CRC32，压缩后没有变小的数据块直接存储。
