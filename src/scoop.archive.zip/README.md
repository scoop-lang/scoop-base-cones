# scoop.archive.zip

在内存或同步字节流中读写单卷 ZIP，支持 Stored 和 DEFLATE。归档和条目都通过 [scoop.archive](../scoop.archive/README.md) 的公共接口处理，无需临时文件。

```toml
[dependencies]
"scoop:scoop.core" = "0.1.0"
"scoop:scoop.platform" = "0.1.6"
"scoop:scoop.archive" = "0.1.0"
"scoop:scoop.archive.zip" = "0.1.0"
```

```scoop
import scoop.archive.*
import scoop.archive.zip.*
import scoop.platform.io.*

fun main() {
    val sink = ArchiveByteSink()
    ZipArchive.create(sink, ZipWriteOptions(level = 5)).use { writer ->
        writer.addDirectory("docs")
        writer.addFile("docs/说明.txt", "Hello, ZIP!".toByteArray())
        writer.finish()
    }

    val bytes = sink.toByteArray()
    ZipArchive.open(bytes).use { reader ->
        while (true) {
            val entry = reader.next() ?: break
            if (entry.kind == ArchiveEntryKind.File) {
                println(entry.name)
                println(reader.readText())
            }
        }
    }
}
```

## 输入与校验

`ZipArchive.open` 接受 `Array<Byte>`、`NativeByteBuffer` 或 `ByteSource`。数组可直接复用。缓冲区只消费当前可读区间。流会读至 EOF 并在内存中保留压缩数据，以便从末尾定位中央目录。可通过 `ZipArchive.capabilities.read.streaming` 查询这一限制。

`ZipReadOptions.maxArchiveBytes` 默认限制压缩输入为 256 MiB，含文件头、中央目录和注释。`limits` 接收 `ArchiveLimits`，限制条目数、单个条目和全部条目的未压缩字节数。打开时检查中央目录、本地头、数据描述符、偏移和大小。文件名按 UTF-8 解码。

`reader.next()` 按中央目录顺序选择条目。`reader` 本身就是当前条目的 `ByteSource`，可以用 `reader.copyTo(sink)` 分块输出。读完一项会检查实际长度、DEFLATE 结束位置与 CRC-32。提前调用 `next()` 会读取并校验该项的剩余内容。需要验证完整归档时，请一直调用到返回 `None`。提前关闭只释放资源。

## 输出与兼容范围

`ZipArchive.create` 借用 `ByteSink`，直接向下游写入数据，内存中只保留中央目录和编码缓冲。调用 `writer.add(entry, source)` 时只从来源读取 `entry.size` 个字节。对非空文件写出带签名的数据描述符，无需回写文件头。成功时要调用 `finish()` 写出中央目录并刷新。关闭读写器都不会关闭调用方的流。

- `ZipWriteOptions` 可选 `ZipMethod.Stored` 或 `ZipMethod.Deflate`，默认 DEFLATE 等级 6，可设置为 0 到 9。归档注释以 UTF-8 写出，最长 65535 字节。
- 支持普通文件、目录、Unix 权限和修改时间。优先使用扩展时间戳，DOS 时间按 UTC 解释，精度为两秒。无时间信息时写入 1980 年 1 月 1 日。文件名作为元数据返回，写入文件系统前请自行检查路径。
- 实现范围为 [PKWARE ZIP 格式规范](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT) 中的经典单卷 ZIP。暂不处理 ZIP64、加密、多卷、链接和其他压缩方法。
