# scoop.cli

类型化命令行参数库，将参数声明、解析结果和帮助文本连接到普通 Scoop 类型。支持位置参数、具名选项、flag、重复选项与自定义值解析，适合 executable Cone 的 `main(args)`。

纯 Scoop 实现，可在包括 Wasm GC 在内的目标上构建。宿主未提供命令行时，应用可以自行构造参数列表并传给解析器。

## 主要 API

| 需求 | 入口 |
| --- | --- |
| 描述参数 | `CliArgument`、`CliOption`、`CliFlag`、`CliArguments<T>` |
| 解析与帮助 | `CliParser<T>`、`CliConfig`、`CliResult<T>` |
| 补全 | `CliParser.completions()`、`CliCompleter`、`CliCompletionRequest`、`CliCompletionResult` |
| 错误处理 | `CliParseException` |
| 扩展值类型 | 值解析协议和参数 schema |

## 依赖与入门

在应用的 `Cone.toml` 中声明直接使用的库：

```toml
[dependencies]
"scoop:scoop.cli" = "0.2.0"
```

以下片段使用公开 API：

```scoop
import scoop.cli.*

struct Options(@CliArgument(position = 0L, help = "Name") val name: String) {
    @GenerateWith("scoop.cli", ["CliArguments<Options>"])
    companion object : CliArguments<Options>
}

fun main(args: Array<String>) {
    val parser = CliParser(CliConfig("greet", "Print a greeting"), Options.Companion)
    when (parser.parseCommandLine(args)) {
        case CliResult.HelpRequested -> print(parser.help())
        case CliResult.Parsed(val options) -> println(f"Hello, ${options.name}")
    }
}
```

## 使用约定

`parseCommandLine` 接受 `main` 的完整参数数组，按其约定处理程序名。帮助请求是正常的 `CliResult` 分支；非法参数抛 `CliParseException`，应用决定消息写到哪个流以及退出码。

参数能力由显式 companion 和 `@GenerateWith` 声明。默认文本、必填规则、枚举或重复选项按参数 schema 校验，不依靠运行时反射猜测字段。

## 参数补全

调用 `parser.completions()` 创建一个独立的补全器。下面使用[补全示例](examples/completion/src/main.scoop)中的参数声明。

```scoop
val engine = parser.completions().directories("include").files("output")
val result = engine.complete(CliCompletionRequest(["-Isrc"], "--mode=T"))
for (item in result.items) println(result.keep + item.text)
```

这个请求输出 `--mode=Thorough`。传入已经分词、去掉引号的参数，省略程序名。光标前的完整参数放在 `before`，当前词拆成光标左侧的 `prefix` 和右侧的 `suffix`。输入 `--mode ` 后，`before` 为 `["--mode"]`，当前前缀为空。

- 自动提供选项、正负别名、帮助和枚举候选。已使用的单值选项及其别名不再出现。已提交的 `--` 关闭选项补全。已提交的语法错误和帮助请求返回空结果。扫描不执行 `bind`、值转换或构造器默认值。
- 用 `onValue("字段名") { ctx -> ... }` 注册回调。通过 `ctx.values.optional("其他字段")` 读取已出现的参数。`ctx.prefix` 不含选项名或分隔符。返回 `None` 使用内建候选，返回 `Some(CliCompletionResult())` 明确不给建议。`CliValueCompleter` 的效应上界为 `!{Throw<Throwable>}`，回调异常向调用方传播。需要当前绑定时，可以在注册前读取并捕获值。
- `items` 按插入文本去重，保留首次出现的说明。选择型字段只能建议布局允许的值。`keep` 在回调中相对于值，在最终结果中相对于整个词，可用来保留 `--partial=card=` 这样的前缀。词中补全时，`item.text` 已包含相容的右侧文本。
- `files`、`directories` 仅给文本字段设置路径提示。宿主根据 `result.files` 查询路径，负责转义，并参考 `appendSpace` 决定是否结束当前词。库本身不读文件系统，也不会注册 shell 脚本。

交互式程序可用 [scoop.cli.readline](../scoop.cli.readline/README.md) 连接行编辑器。读取进程环境、写标准错误或启动子命令时，另外声明 `scoop.platform` 依赖。

## 示例与参考

- [问候、重复选项与补全示例](examples/README.md)
- [命令行参数规范](https://github.com/scoop-lang/scoop/blob/73f3aa0515727c6631b0771d4870764ffb766f1b/docs/specs/SCOOP-SPEC.md#127-独立命令行参数库)
