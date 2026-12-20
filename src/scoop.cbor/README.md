# scoop.cbor

按照 [CBOR](https://cbor.io/) 的 [RFC 8949](https://www.rfc-editor.org/rfc/rfc8949.html) 读写二进制数据。提供不可变值树、构造器和基于 `ValueEncoder<T>`／`ValueDecoder<T>` 的类型编解码。

```toml
[dependencies]
"scoop:scoop.cbor" = "0.1.0"
```

## 读写值树

以下两个示例分别运行，放在应用源码的 `package` 声明之后。

```scoop
import scoop.cbor.*

fun main() {
    val item = cborMap {
        add("id", CborValue.fromLong(42L))
        add("data", CborValue.fromBytes([1.toByte(), 2.toByte()]))
        add(CborValue.fromLong(0L), cborArray { add(CborValue.nullValue()) })
    }
    val bytes = Cbor.encode(item, deterministic = true)
    val decoded = Cbor.parse(bytes)
    println(decoded["id"]!!.asLong())
    println(decoded["data"]!!.asBytes().size)
}
```

`Cbor.parse` 读取恰好一个数据项。支持所有主类型、定长和不定长字符串、数组和映射。文本分块分别验证 UTF-8。非法编码、尾随输入和重复键会触发 `DecodingException`，消息包含字节位置。读写时根节点的深度为 0，每层容器或标签增加 1，最大深度为 128。

- 映射键可以是任意 `CborValue`，包括字节串和复合键。下标 `value["name"]` 与 `value[key]` 返回可选值，缺少键为 `None`。显式 null 和 undefined 分别对应 `CborValueKind.Null` 和 `Undefined`。`Long` 下标用于数组，整数键用 `CborValue.fromLong`。
- `elements()` 和 `entries()` 保留元素顺序和键值对顺序。键等价遵循 [RFC 8949 §5.6.1](https://www.rfc-editor.org/rfc/rfc8949.html#section-5.6.1)，映射比较忽略条目顺序。整数与浮点数属于不同类型。
- 正整数用 `asULong()` 读取，负整数的完整范围用 `negativeArgument()` 和 `fromNegativeArgument(n)` 表达，实际值为 `-1 - n`。`asLong()` 检查有符号范围。浮点数支持 binary16、binary32 和 binary64，包括负零、无穷和 NaN。
- `CborValue.tagged`、`tagNumber` 和 `taggedValue` 原样保留标签号及内容。日期、大整数等标签的语义校验由应用负责。`fromSimple` 支持 0 到 23 及 32 到 255。
- `Cbor.encode` 输出定长项，整数、长度、标签号和浮点数选用能保留值的最短宽度。默认保留映射顺序。用 `deterministic = true` 启用 [§4.2.1](https://www.rfc-editor.org/rfc/rfc8949.html#section-4.2.1) 的递归字节序排序。重新编码可能改变原始长度形式和分块方式。

## 类型编解码

Scoop 0.1.3 使用独立生成器。运行以下示例和本库测试前，先执行 `scoop install scoop:scoop-codec-generator:0.1.0`。手写 codec 或只操作值树时无需生成器。

```scoop
import scoop.cbor.*

struct Reading(val id: Long, val samples: Array<Int>) {
    @GenerateWith("scoop.codec", ["ValueEncoder<Reading>", "ValueDecoder<Reading>"])
    public companion object : ValueEncoder<Reading>, ValueDecoder<Reading> {}
}

fun main() {
    val reading = Reading(42L, [1, -2, 3])
    val bytes = Cbor.encodeToBytes(reading)
    println(Cbor.decodeFromBytes<Reading>(bytes).id)

    val buffer = MutableArray<Byte>(128L) { _ -> 0 }
    val written = Cbor.encodeInto(reading, buffer)
    println(written)
}
```

`encodeToBytes` 直接把标量和嵌套容器写入同一缓冲区。编码器按嵌套深度复用临时空间，并缓存同层记录重复出现的短字段名。`encodeInto` 从调用方缓冲区的开头写入，返回有效字节数，适合重复编码。容量不足会抛出 `EncodingException`，此时缓冲区可能已经部分写入。

`decodeFromBytes` 直接从输入读取类型化数据。按编码顺序读取字段时只需一次遍历。乱序访问和重复读取使用字段名及字节偏移量定位。显式请求 `CborValue` 时只为相应子树构建值。跳过未知字段时仍会检查 UTF-8、长度、嵌套深度和重复键，必要时解析映射键以判断等价性。类型不匹配时异常的 `path` 提供字段或数组下标。

自定义 codec 可能在整份输入验证完成之前被调用。若解码结果会触发外部操作，请等 `decodeFromBytes` 成功返回后再执行。长期保留子 `Decoder` 会同时保留原始输入。

顶层 `Array<Int>`、`Array<Long>`、`Array<UInt>`、`Array<ULong>`、`Array<Float>` 和 `Array<Double>` 使用内置 companion 时会批量编码。解码定长数组时直接填充结果数组。不定长数组和自定义 codec 仍走通用接口。

`encodeToValue` 和 `decodeFromValue` 直接在对象和值树间转换。编码或解码函数都可在最后一个参数传入显式 codec。

| 需求 | 选择 |
| --- | --- |
| 将 `Array<Byte>` 作为二进制字节串传输 | `Cbor.encodeToBytes(bytes, CborByteString)` 和 `Cbor.decodeFromBytes(wire, CborByteString)` |
| 在记录中嵌入标签、字节串或任意键的映射 | 字段类型用 `CborValue` |
| 将字符串键的集合映射编码为 CBOR map | `Cbor.mapEncoder<V>()` 和 `Cbor.mapDecoder<V>()` |
| 为类型化数据确定映射顺序 | `Cbor.encode(Cbor.encodeToValue(data), deterministic = true)` |

通用数组 codec 按元素写入，通用哈希表 codec 写入键值对数组。
