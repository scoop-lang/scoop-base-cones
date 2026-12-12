# scoop-toml

用 Scoop 实现的 **TOML v1.1.0 解析与生成库**。包含保留注释的不可变值树，并通过现有 `ValueEncoder` / `ValueDecoder` 协议复用 `scoop.codec` 生成器。

生产依赖只有 Scoop core 与 std。JSON、平台 I/O 和 Go 的 toml-test 只用于测试适配器。

## 添加依赖

在应用的 `Cone.toml` 中声明 registry 依赖。

```toml
[dependencies]
"scoop:scoop.toml" = "0.1.0"
```

源码导入 `scoop.toml.*`。项目 coordinate 为 `scoop:scoop.toml:0.1.0`。

## 复用 codec generator

同一个 codec 可用于 TOML 和 JSON；TOML 无需独立注解或生成器。

```scoop
import scoop.toml.*

struct Config(
    val host: String,
    val port: Long,
    val tags: Array<String>,
    val note: String? = None
) {
    @GenerateWith("scoop.codec", ["ValueEncoder<Config>", "ValueDecoder<Config>"])
    public companion object: ValueEncoder<Config>, ValueDecoder<Config>
}

fun main() {
    val config = Config("localhost", 8080L, ["web", "local"])
    val text = Toml.encodeToString(config)
    val restored = Toml.decodeFromString<Config>(text)
    println(restored.host)
}
```

可显式传入 codec：

```scoop
val text = Toml.encodeToString(config, Config.Companion)
val restored = Toml.decodeFromString(text, Config.Companion)
```

支持已有的 `Serialize` 重命名、必需字段、忽略字段、默认值和 Option 字段省略规则，以及 class、enum、tuple、泛型、递归对象和显式依赖 codec 组合。

| 入口 | 用途 |
| --- | --- |
| `encodeToString` / `decodeFromString` | TOML 文本与业务数据互转 |
| `encodeToDocument` / `decodeFromDocument` | 文档对象与业务数据互转 |
| `encodeToValue` / `decodeFromValue` | 不经过文本的值树转换，可用于任意 TOML 子值 |
| `tableEncoder` / `tableDecoder` | 将 String-key Map 映射为 TOML 表 |

这些入口均提供显式 codec 与 companion 约束重载。文档的根必须是表；标量和数组可通过值树入口处理。普通 std Map 默认 codec 的既有序列表示不变，需要键名表时显式使用 `Toml.tableEncoder` / `tableDecoder`。

## 读取、修改和生成带注释的文档

`Toml.parse` 返回 `TomlDocument`。`root` 是表类型的 `TomlValue`，文档还单独保存 `leadingComments` 和 `trailingComments`，所以文件末尾注释不会丢失。

```scoop
val document = Toml.parse(
    "# service configuration\nport = 80 # HTTP port\n# maintained by operations\n"
)

val oldPort = document.root["port"]!!
val newPort = oldPort.withValue(TomlValue.fromLong(8080L))
val updated = document.withRoot(document.root.withField("port", newPort))
println(Toml.stringify(updated))
```

生成结果：

```toml
# service configuration
port = 8080 # HTTP port
# maintained by operations
```

原 `document` 不受修改影响。`withValue` 保留节点自己的注释，`withComments` 替换注释；`withField` 使用传入的完整节点，`withoutField` 删除字段，`withElement` 替换已有数组元素。

每个节点的 `TomlComments` 包含：

- `leading`：值或表头之前的整行注释；
- `inlineComment`：值或表头结束行的注释；
- `trailing`：数组或内联表闭合符之前的注释。

`TomlComment.text` 是 `#` 后的原文，包含空格，不含 `#` 或换行。比如 `TomlComment(" HTTP port")` 会生成 `# HTTP port`。空文本可以表示单独的 `#`。注释构造器拒绝换行和 TOML 禁止的控制字符。

首个语句之前的注释归文档开头；最后语句之后的注释归文档末尾；只有注释的文件全部归文档开头。其他语句间的注释归后一个值或表头。数组、内联表及表数组的注释同样可访问、修改和重新生成。

本库保留注释内容和值语义，生成规范化的 TOML；**不保证空白、引号、数值进制或表声明顺序的逐字还原**。为确保作用域正确，标准表先输出直接成员，再输出子表和表数组。

## 值树与构造

`TomlValue.kind` 区分 String、Integer、Float、Boolean、四类日期时间、Array、Table。严格访问器包括 `asString()`、`asLong()`、`asDouble()`、`asFloat()`、`asBoolean()` 及四种日期时间访问器。`value["key"]` 返回可选成员，`value[index]` 读取数组元素；`keys()`、`members()`、`elements()` 返回不可变序列。

```scoop
val root = tomlTable {
    add("name", TomlValue.fromString("demo"))
    add("ports", tomlArray {
        add(TomlValue.fromLong(8080L))
        add(TomlValue.fromLong(9090L))
    })
    add("database", tomlTable {
        add("enabled", TomlValue.fromBoolean(true))
    })
}
val text = Toml.stringify(root)
```

`tomlTable(inlineTable = true)` 选择内联表。`tomlArray(tables = true)` 选择非空表数组。`TomlValue.fromTable` / `fromArray` 接受已有列表并保存快照。公开的 `TomlTableBuilder`、`TomlArrayBuilder` 可以反复 `build()`；后续添加不会修改已经发布的值。重复表字段会报错。

`Toml.parseValue("[1, 'two', true]")` 与 `Toml.stringifyValue(value)` 处理单个值片段；完整 `key = value` 文档应使用 `parse` / `stringify`。业务记录可以直接包含 `TomlValue` 字段，生成器会使用其手写 companion 保留该子树和注释。

## 数值与日期时间

- 整数完整支持有符号 64 位范围；十进制、十六进制、八进制、二进制均精确解析。超过该范围的输入和 `ULong` 编码会报错。
- 浮点保留合法 token，支持 `inf`、`nan`、正负零与任意合法指数。按 Float 或 Double 的目标精度直接读取；超出目标范围报错，合法下溢保留零的符号。生成有限 Float／Double 保证往返位型。
- 日期使用 `scoop.datetime.LocalDate`，范围为 0000..9999 年。
- `TomlTime(hour, minute, second = 0, fraction = "")` 保存任意长度的小数秒数字串，支持秒值 60。
- `TomlLocalDateTime(date, time)` 不推断时区。
- `TomlOffsetDateTime(dateTime, TomlOffset(minutes, unknown = false))` 保存偏移；`TomlOffset(0, true)` 对应 `-00:00`。偏移范围为 ±23:59。

TOML 日期时间类型的 companion 使用原生 TOML 表示，能够直接用于生成的记录 codec。std 日期的默认字符串 codec 继续有效；要使用 TOML 日期类型，显式传入 `TomlCodecs.localDate`：

```scoop
import scoop.datetime.LocalDate

val value = Toml.encodeToValue(LocalDate(2024, 2, 29), TomlCodecs.localDate)
val date = Toml.decodeFromValue(value, TomlCodecs.localDate)
```

支持 TOML 1.1.0 新增的 `\e`、`\xHH`、省略秒的时间，以及内联表中的换行、注释和尾随逗号。解析时校验重复 key、表定义冲突、禁止扩展的内联表、Unicode scalar、控制字符与完整输入。

## 格式限制与错误

TOML 没有 null。生成器可省略的 None 字段按原规则省略；Unit、根 None、数组中的 None、`required` / `emitNull` 要求写出的 None，以及不能省略的泛型字段，都会在实际写入 null 时抛 `EncodingException`。不会改写成空字符串或删除数组元素。

`TomlParseException` 提供 `path`、从 1 开始的 `line` / `column`、从 0 开始的 Unicode 标量 `offset`。类型、缺失和范围错误使用 `DecodingException`，编码错误使用 `EncodingException`；路径采用 JSON Pointer 分段转义。用户 codec、默认值和构造器异常照常传播。

Decoder 可以复读，每次数组容器请求有独立游标。Encoder 遵守 core 容器的 `end`、pending 子值、恰好一次标量写入和提交规则。`TomlValue` 与原生日期时间 codec 只接受本库后端；跨格式转换需应用显式决定表示。

## 本地验证

库的 groupId 为 `scoop`，示例为 `scoop.examples`，一致性测试适配器为 `scoop.tests`；示例已登记在本目录的 `Cone.toml`。

在 `src/scoop.toml` 目录使用已安装的 Scoop 运行以下命令。

```sh
scoop fmt .
scoop check . --tests --release
scoop test . --release
scoop build . --release
scoop build --examples --release
scoop run --example configuration --release
python3 scripts/conformance.py
```

最后一项需要 Go，固定使用官方 **toml-test v2.2.0**，明确选择 **TOML 1.1**。脚本构建真实 Scoop 适配器，分别验证解析、生成及解析→生成→重新解析；不跳过任何用例。`--scoop` 和 `--go` 可指定工具路径。

测试范围和本地结果见 [验收记录](docs/VALIDATION.md)，详细行为见 [库规范](docs/SPEC.md)。本库采用 MIT / Apache-2.0 双许可。
