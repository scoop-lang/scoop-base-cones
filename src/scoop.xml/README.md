# scoop.xml

用纯 Scoop 解析和生成 XML。小文档可以读成不可变 DOM，大文档可以逐个处理事件。两条路径共用元素栈、命名空间解析和结构检查。生产依赖只有 `scoop.core` 和 `scoop.std`。

```toml
[dependencies]
"scoop:scoop.xml" = "0.2.0"
```

读取字节的 `readInto`、写入片段的 `emit` 和 `XmlDtdValidator.validate` 允许传播异常，效应上界均为 `!{Throw<Throwable>}`。需要任务绑定时，可在创建读写器前取值并捕获，或在回调内用 `handle` 提供绑定。

## 读取和生成 DOM

```scoop
import scoop.xml.*

fun main() {
    val document = Xml.parse("<book xmlns='urn:catalog' id='7'>前言<title>风 &amp; 雪</title></book>")
    val book = document.root
    println(book.namespaceUri!!)                 // urn:catalog
    println(book.attribute("id")!!)              // 7
    println(book.elements()[0L].textContent)     // 风 & 雪
    println(book.textContent)                    // 前言风 & 雪

    val title = XmlElement("title", children = [XmlNode.Text("风 & 雪")])
    val root = XmlElement("book", [XmlAttribute("id", "7")], [XmlNode.Element(title)])
    println(Xml.stringify(XmlDocument(root)))
}
```

`Xml.parse` 接受字符串、`Array<Byte>` 和字节读取回调。`Xml.stringify` 返回字符串，`Xml.write(document) { fragment -> ... }` 可以直接写到目的地。生成文本和属性时传入原值，写入器会转义 XML 特殊字符。

- `XmlDocument` 包含可选的 XML 声明、一个根元素和根前后的节点。根外的排版空白会被忽略。
- `XmlElement.children` 保留文本、元素、CDATA、注释和处理指令的顺序。`elements()` 只返回直接子元素。`textContent` 拼接所有后代文本和 CDATA。
- `XmlTag` 和 `XmlAttribute` 提供原始限定名 `name`、`prefix`、`localName` 和解析出的 `namespaceUri`。前缀缺失时为 `""`，无命名空间时 URI 为 `None`。命名空间声明保留在属性列表中。
- `attribute("p:id")` 按原始限定名读取。`attributeNS(Some("urn:example"), "id")` 按命名空间和局部名读取。普通无前缀属性始终用 `attributeNS(None, "id")`。缺失属性返回 `None`，空值返回 `Some("")`。
- 手工构造带前缀的元素时，在当前元素或祖先显式提供 `XmlAttribute("xmlns:p", "urn:example")`。写入时按上下文解析前缀，并核对显式提供的 URI。

## 流式读写

`XmlReader.next()` 返回 `XmlEvent?`。空元素也产生配对的 `StartElement(tag)` 和 `EndElement(tag)`。下面的例子只去掉注释，其他事件直接转发到写入器。使用 `scoop.platform` 的应用可以像[示例程序](examples/xml-filter/src/main.scoop)一样连接字节流。

```scoop
import scoop.platform.io.*
import scoop.xml.*

fun filter(source: ByteSource, sink: ByteSink) {
    val reader = XmlReader { buffer -> source.readInto(buffer) }
    val writer = XmlWriter { fragment -> sink.writeText(fragment) }
    while (true) {
        val event = reader.next() ?: break
        when (event) {
            case XmlEvent.Comment(_) -> Unit
            else -> writer.write(event)
        }
    }
    writer.finish()
    sink.flush()
}
```

读取回调从缓冲区下标 0 开始写，返回实际字节数，0 表示 EOF。允许短读，包括把单个字符拆到多个缓冲区中。读取器按需请求数据，内部缓冲区为 8192 字节。普通文本每个事件最多 8192 个 Unicode 标量，DOM 会合并相邻文本块。开始标签及其属性、注释、CDATA 和处理指令各自作为完整事件读取。流式读取的内存占用还取决于当前事件大小和未闭合元素的信息。

也可直接生成事件或插入已有子树。

```scoop
val writer = XmlWriter { fragment -> print(fragment) }
writer.declaration()
writer.startElement("list")
writer.startElement("item", [XmlAttribute("id", "1")])
writer.text("A & B")
writer.endElement()
writer.emptyElement("item", [XmlAttribute("id", "2")])
writer.writeElement(XmlElement("footer"))
writer.endElement()
writer.finish()
```

读取至 `None` 才完成整份输入的校验。写完调用 `finish()` 检查根元素和所有结束标签。读写器借用输入和输出，刷新及关闭由调用方负责。回调异常直接向上传递。失败前已发出的片段无法撤回，遇到错误后应丢弃该读写器。

## 范围与错误

- 按 [XML 1.0](https://www.w3.org/TR/xml/) 和 [Namespaces in XML 1.0](https://www.w3.org/TR/xml-names/) 处理名称、文本、字符引用和命名空间。字节输入支持 UTF-8 和带 BOM 的 UTF-16。字符串输入已解码。生成时将显式编码声明统一为 UTF-8。
- 解析时规范化行尾和属性中的字面空白，保留数字字符引用表示的空白。输出可能改变引号、转义写法和空元素写法，不保留原始字节排版。
- 支持五种预定义实体及十进制、十六进制字符引用。`DOCTYPE` 只保存名称和可选的 `SYSTEM` 或 `PUBLIC` 标识，绝不读取标识指向的内容。内部 DTD 子集和自定义实体会报错。可实现 `XmlDtdValidator` 并显式调用 `document.validate(validator)`。库内暂未提供 DTD 验证器。
- XML 结构或内容错误抛出 `XmlException`。读取错误的 `line` 和 `column` 从 1 开始，写入错误两者均为 0。读写最多嵌套 256 层元素。重复属性、未绑定前缀、多个根和不匹配的结束标签都会报错。
- XML 属性、重复子元素和混合文本需要明确的对象映射约定，本版暂未接入 `scoop.codec`。

## 验证

从工作区根执行。流式示例适用于 macOS、Linux 和 Windows。

```sh
scoop test src/scoop.xml --release
printf '%s' '<a>x<!--skip--><b/></a>' | scoop run src/scoop.xml --example xml-filter --release
```
