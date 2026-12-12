# scoop.toml 规范

本库是独立的普通 Scoop Cone，完整实现 [TOML v1.1.0](https://toml.io/en/v1.1.0) 的解析与生成。只依赖现有 core 与 std；不扩展语言、编译器或 runtime。

## 1. 格式与表示

- 接受合法 UTF-8 字符串；换行接受 LF 和 CRLF，字符串中的 CRLF 统一为 LF。不接受孤立 CR、BOM、非法控制字符、非法 Unicode escape、未消费的尾随输入。
- 四类字符串、quoted/bare/dotted key、所有进制整数、浮点、布尔、四类日期时间、异构数组、普通表、内联表与表数组遵守 TOML 1.1.0。支持 `\e`、`\xHH`、时间省略秒以及内联表中的换行、注释、尾随逗号。
- 整数支持完整有符号 64 位范围，超范围报错。浮点支持 binary64、正负零、`inf`、`nan`；保留合法浮点 token，按请求的 Float/Double 精度读取，不通过另一种浮点精度中转。有限 token 读取溢出时报告错误；下溢允许带符号零。
- 日期使用 std 的 `LocalDate`，限制为四位年份 0000..9999。`TomlTime` 保存时、分、秒及任意长度的小数秒数字串，保留超出纳秒的精度；秒可为 60。`TomlLocalDateTime` 组合日期与时间；`TomlOffsetDateTime` 另有 `TomlOffset`，支持 23:59 以内偏移及 `-00:00` 的未知偏移。省略秒规范化为 00，不为无偏移日期时间推断时区。
- 重复 key、重复表、dotted-key 与显式表重定义、内联表外部扩展、普通数组追加为表数组等非法组合在解析时拒绝，包括业务 codec 未访问的部分。

## 2. 值与注释

`TomlValue` 是不可变值树节点，具有 `kind` 和 `comments`；类型访问严格，不把日期、布尔或数字强制转换为 String。数组顺序、表插入顺序及注释内容保留。工厂接受只读列表并保存独立快照；成员和元素查询不暴露内部可变状态。`withField`、`withoutField`、`withElement`、`withComments` 返回新节点并共享未修改子树。

`withValue` 替换节点数据并保留原节点自己的注释，适合配置项编辑；`withField` 则使用调用者提供的完整新节点（包含其注释）。

`TomlComment.text` 保存 `#` 后的完整文本（包括空格），不含 `#` 或换行；构造检查 TOML 注释的字符约束。`TomlComments` 包含：

- `leading`：值或表头之前的整行注释；
- `inlineComment`：值结束行或表头结束行的注释；
- `trailing`：容器最后一个元素之后、闭合符之前的注释。

`TomlDocument` 包含 table 类型的 `root`，以及不依附于值的 `leadingComments`、`trailingComments`。首个语句之前的注释归文档开头，最后语句之后的注释归文档末尾；只有注释的文档全部归开头。其他语句间的整行注释归后一个值或表头。数组/内联表分隔符两侧的同一行注释归前一个元素，其余归后一个元素或容器尾部。

生成保留每条注释的完整文本及顺序语义，不承诺空白、引号风格、进制或任意交错的表声明的逐字还原。标准表的标量成员先于子表输出，以保证 TOML 作用域正确；解析所得内联表和表数组保留对应结构风格。公开工厂允许显式选择内联表或表数组。注释不会影响 key/value 语义。

## 3. 入口

- `Toml.parse(text): TomlDocument` 与 `Toml.stringify(document): String` 处理完整文档。
- `Toml.stringify(root: TomlValue): String` 要求根为表。
- `Toml.parseValue(text): TomlValue` 与 `Toml.stringifyValue(value): String` 处理独立值片段；表片段使用内联表。
- `Toml.encodeToString` / `decodeFromString`、`encodeToValue` / `decodeFromValue`、`encodeToDocument` / `decodeFromDocument` 均有显式 codec 与 companion 约束重载。值树入口允许任何 TOML 值；文档入口要求根为表。
- `Toml.tableEncoder` / `tableDecoder` 将 String-key Map 映射为 TOML 表。普通 std Map 的默认 codec 继续使用其既定序列表示。
- `tomlTable { add(name, value) }`、`tomlArray { add(value) }` 发布不可变快照，重复表字段报错。修改旧 builder 不影响既有结果。

`TomlValue` companion 用普通手写 codec 保留子树与注释；只接受本库的 TOML encoder/decoder。原生日期时间 codec 同样属于本库，`TomlCodecs.localDate` 提供 std LocalDate 的 TOML 日期表示，其余 TOML 日期时间类型提供 companion。std 日期时间的原有字符串 codec 不改变。

## 4. 序列化合同

格式后端实现已有 keyed/unkeyed/single-value 协议，完全复用 `scoop.codec` 生成正文和 `Serialize` 注解。struct、class、enum、tuple、数组、递归与泛型 codec 均按原协议处理。保存的 decoder 可复读，每次 unkeyed 请求有独立游标。编码容器共享状态，pending 子值、end、重复字段与提交规则遵守 Scoop 语言规范 11.13.2。

TOML 无 null：生成器原规则可省略的 None 字段仍被省略；实际调用 `writeNull`（包括 Unit、根 None、数组中的 None、要求显式写出的 None）抛 `EncodingException`，不伪造 TOML 值或默默丢弃元素。无符号值必须落在 0..Long.MAX_VALUE。整数 decoder 不接受浮点 token，浮点 decoder 可读整数或浮点；字符串 decoder 不接受日期时间。缺失、类型不匹配、范围错误使用现有 `DecodingException`，编码失败使用 `EncodingException`，path 沿用 JSON Pointer。

语法错误使用 `TomlParseException`，公开 `path`、从 1 开始的 `line` / `column` 与从 0 开始的 Unicode 标量 `offset`。用户 codec、default、constructor 的异常照常传播。已验证不可变节点不在生成时重新解析；没有全局 registry 或格式专用生成器。

## 5. 验证

所属 Cone 测试覆盖规范规则、注释读取/修改/重新生成、builder 快照、日期时间精度、数值边界、codec 生成与容器协议。另用固定版本官方 toml-test 的 TOML 1.1 模式验证 decoder 与 encoder，使用真实 Scoop 可执行适配器。测试只在本地 release 模式运行，不改变编译器或底层资源。
