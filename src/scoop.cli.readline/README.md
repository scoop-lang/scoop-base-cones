# scoop.cli.readline

在交互式提示符中按 Tab 补全 [scoop.cli](../scoop.cli/README.md) 参数。补全器直接调用同一进程中的参数布局和回调，循环选择、列表、模糊筛选和撤销由 [scoop.readline](../scoop.readline/README.md) 处理。

## 试用

安装主机生成器后，在仓库根运行[交互示例](examples/interactive/src/main.scoop)。

```sh
scoop install scoop:scoop-cli-generator:0.1.0
scoop run src/scoop.cli.readline --example interactive --release
```

在 `options> ` 后直接输入参数，省略程序名。

| 输入 | 操作与结果 |
| --- | --- |
| `--mode=T` | 按 Tab 补成 `--mode=Thorough`，回车显示解析结果。 |
| `-vI` | 按 Tab 从当前目录选择子目录，保留组合短选项。 |
| `--output="my notes.txt"` | 回车后输出路径保留空格。示例不会写文件。 |
| `--help`、`:quit` | 分别查看选项和退出。 |

## 接入已有解析器

在应用的 `Cone.toml` 中声明直接导入的库。

```toml
[dependencies]
"scoop:scoop.cli" = "0.1.4"
"scoop:scoop.readline" = "0.1.5"
"scoop:scoop.cli.readline" = "0.1.0"
```

假设 `parser` 已定义 `include` 和 `output` 两个文本字段。先配置补全器，再开始编辑会话。

```scoop
import scoop.cli.*
import scoop.cli.readline.*
import scoop.readline.*

val editor = Editor()
val engine = parser.completions().directories("include").files("output")
editor.completer = CliReadlineCompleter(engine)
val line = editor.readLine("options> ")
val result = parser.parse(splitCliLine(line))
```

`splitCliLine` 和补全器共用分词规则，输出可直接传给 `parse`。应用负责处理回车后的分词错误、`CliParseException`、帮助和退出。使用手写的 `CliArguments` 时无需生成器。

- 引号外的空白分隔参数，单引号和双引号保留内部空白，`""` 表示空参数。相邻的引号片段与普通文本构成同一词。Unix 风格的反斜线在单引号外转义下一个字符。Windows 保留反斜线，引号内用两个相同引号表示一个字面引号。没有变量替换、命令执行或通配符展开。
- 编辑时允许引号尚未闭合。光标位于转义对中间时不给候选。提交时引号或转义未完成会抛出 `IllegalArgumentException`。
- 光标按 Unicode 标量计数。只替换光标左侧的片段，保留右侧文字。行末确认普通候选时，默认闭合当前引号并追加空格。目录保留末尾分隔符，方便继续输入。回调返回 `appendSpace = false` 时也保持当前词开放。
- 原生目标仅在请求文件或目录时读取本地目录。文件系统错误按 `FilenameCompleter.matchPaths` 的约定传播。Wasm 不遍历本地目录，仍然支持显式候选。无交互终端时可以用 `Editor.start` 和 `EditingSession.execute(Command.Complete)` 驱动补全。
