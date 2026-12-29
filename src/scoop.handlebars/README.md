# scoop-handlebars

用 **Scoop** 编写的 Handlebars 模板引擎，编译到原生代码。库坐标为 `scoop:scoop.handlebars:0.1.0`，公开 package 为 `scoop.handlebars`。生产代码只依赖 Scoop 标准库和 JSON 库。

模板语义以 **Handlebars.js 4.7.10** 为参考，提供解析、重复渲染、扩展注册、预编译与命令行工具。详细合同见 [模板语义](docs/SEMANTICS.md)。

## 功能

| 范围 | 支持内容 |
| --- | --- |
| 表达式 | HTML 转义、三重花括号、`{{& value}}`、安全字符串、上下文函数 |
| 路径 | 点号/斜线、方括号字面量段、`this`、`.`、`./`、`../`、`@root` 和父数据帧 |
| helpers | 位置参数、hash、嵌套子表达式、类型化字面量、自定义普通/块 helper |
| 内置 helpers | `if`、`unless`、`each`、`with`、`lookup`、`log`、可覆盖的 missing hooks |
| blocks | 正向/反向块、inverse、`else if`/`else unless` 链、`as \|value key\|` 块参数、raw block |
| partials | 静态/动态名称、显式上下文、hash 覆盖、递归、缩进、inline partial、partial block、fallback、Scoop 回调 |
| 空白 | `~` 左右去空白、独立行处理、LF/CRLF、注释、转义分隔符 |
| 扩展 | 独立引擎注册表、每次 render 的局部注册、decorators、自定义 logger |
| 产物 | 可保存、加载的 JSON AST；保留选项和诊断位置，加载不再解析模板源码 |
| 诊断 | 立即报告编译错误，渲染错误保留模板名、行、列和偏移 |

## 在 Scoop 项目中使用

在应用的 `Cone.toml` 中声明依赖。下文的构建与运行命令以 `src/scoop.handlebars` 为当前目录。

```toml
schema = 1

[cone]
group = "scoop.examples"
name = "render"
version = "0.1.0"
kind = "executable"

[dependencies]
"scoop:scoop.handlebars" = "0.1.0"
"scoop:scoop.json" = "0.1.0"
```

源码：

```scoop
package scoop.examples.handlebars

import scoop.handlebars.*
import scoop.json.Json

fun main() {
    val engine = Handlebars()
    val template = engine.compile("Hello, {{name}}!", "greeting.hbs")
    println(template.render(Json.parse("{\"name\":\"Scoop & Handlebars\"}")))
}
```

输出为 `Hello, Scoop &amp; Handlebars!`。`compile` 立即解析；保存返回的 `Template`，可以反复用不同数据调用 `render`。普通库操作没有隐式文件读取。

仓库附带的 [完整示例](examples/basic/src/main.scoop) 同时演示 helper、partial、JSON 输入和预编译往返：

```sh
scoop run --example basic --release
```

## helpers 与值

`Helper`、`Partial`、`Decorator`、`ProgramRenderer` 和 `Logger` 回调的效应上界为 `!{Throw<Throwable>}`。这些回调可以抛出异常。若渲染需要外部上下文，请在注册前读取所需的值并捕获到闭包中。

```scoop
engine.registerHelper("badge", { options ->
    Value.safe("<strong>" + escapeExpression(options[0L]) + "</strong>")
})

engine.registerHelper("wrap", { options ->
    Value.safe("<section>" + options.fn() + "</section>")
})
```

模板可写为 `{{badge name}}` 和 `{{#wrap}}{{name}}{{/wrap}}`。`HelperOptions` 提供：

- `arguments`、`options[index]`、`hash`：求值后的参数；越过位置参数范围返回 undefined。
- `context`、`data`、`name`、`location`、`isBlock`：调用环境。
- `fn(context, blockParams, data)`、`inverse(context, blockParams, data)`：按需渲染正文或分支。参数都有使用当前环境的默认值。
- `lookupProperty(value, name)`：与引擎一致的显式属性查找。

值工厂包括 `Value.text`、`number`、`boolean`、`safe`、`array`、`objectValue`、`function`、`nullValue`、`undefined` 和 `fromJson`。例如：

```scoop
val context = Value.objectValue([
    ("title", Value.text("Team")),
    ("members", Value.array([Value.text("Ada"), Value.text("Lin")]))
])
```

数组、对象保存输入结构的快照；对象查找使用哈希表，并按 Handlebars/JavaScript 的 own-key 顺序迭代。`Value.function` 接收当前上下文；直接插值和内置条件 helper 会调用它，传给自定义 helper 的参数则保留函数值。

`Value.safe` 用于已经可信或正确转义的 HTML。默认转义作用于 HTML 文本；URL、脚本、样式等语境需要调用方采用对应的编码方式。

## partials 与布局

```scoop
engine.registerPartial("layout", "<main>{{> @partial-block}}</main>")
engine.registerPartial("row", "<li>{{name}}</li>")
```

```handlebars
{{#> layout}}
  {{#each people}}
    {{> row}}
  {{else}}
    No people
  {{/each}}
{{/layout}}
```

也可注册已编译的 `Template` 或 `Partial` 回调。回调返回渲染结果字符串；`PartialOptions.fn()` 调用调用方提供的 partial block。

`{{#*inline "row"}}...{{/inline}}` 只影响其词法作用域。普通 partial 的上下文深度与调用方隔离，`@root` 保留根数据；`compat` 模式可传递父上下文。布局块可以提供 inline slots，缺失布局会执行 fallback 正文。所有注册都有对应的 `unregister` 方法。

## 编译选项与局部环境

```scoop
val template = engine.compile(
    "{{name}}",
    name = "strict.hbs",
    options = CompileOptions(strict = true)
)
```

`CompileOptions`：`strict`、`noEscape`、`compat`、`ignoreStandalone`、`preventIndent`、`explicitPartialContext`、`knownHelpersOnly`、`knownHelpers`。

`RenderOptions`：初始 `data`、局部 `helpers` 和源码 `partials`。局部注册只用于当前调用；模板不保存上一次渲染的上下文。库不会为同一实例的注册表变更提供跨线程同步；并行程序应由调用方协调注册与渲染。

`engine.logger` 可替换 `log` helper 的输出。`registerDecorator(name, decorator)` 接收一个渲染函数与 `DecoratorOptions`，返回包装后的渲染函数。

## 预编译

```scoop
val specification = engine.precompile("Hello {{name}}", "hello.hbs")
val template = engine.template(specification)
val output = template.render(context)
```

也可调用 `compiledTemplate.precompile()`。格式为版本化 JSON AST，包含编译选项和源码位置，不包含原始模板、helper 函数或 JavaScript 代码。加载会检查格式；在另一引擎使用时重新注册所需的 helpers/partials 即可。

## 命令行

```sh
mkdir -p target/bin
scoop build cli --release -o target/bin/scoop-handlebars

target/bin/scoop-handlebars examples/basic/team.hbs --data examples/basic/data.json
target/bin/scoop-handlebars examples/basic/team.hbs --precompile -o target/team.hbc.json
target/bin/scoop-handlebars target/team.hbc.json --compiled --data examples/basic/data.json
target/bin/scoop-handlebars --help
```

- `--partial NAME=FILE` / `-p` 可重复注册 partial；文件名允许空格。
- 模板位置或 `--data` 使用 `-` 从 stdin 读取，两者不能同时占用 stdin。
- `--output` / `-o` 写文件，否则 stdout 只输出渲染结果。`log` 和错误进入 stderr。
- `--strict`、`--no-escape`、`--compat` 等控制源码编译；加载预编译文件时使用其保存的选项。
- 退出码：成功和帮助为 `0`，输入/模板/渲染错误为 `1`，命令行用法错误为 `2`。

## 开发与验证

库的 groupId 为 `scoop`，示例的 groupId 为 `scoop.examples`；示例已登记在本目录的 `Cone.toml`。

需要已安装的 Scoop 工具链及匹配的预编译系统库；验证使用 release。2026-12-12 使用 `~/.scoop` 中的 Scoop `0.1.0-alpha.1`（`f8c910eb4a93`）在 macOS AArch64 完成库、CLI 和示例验证。其他目标可由对应 Scoop 工具链构建，本仓库的验收结果不代表已测试所有平台。

```sh
scoop fmt . cli examples/basic
scoop check . --tests --release
scoop test . --release
bash scripts/verify.sh
```

`verify.sh` 检查格式、三个 Cone 的语义、库测试、库产物、CLI 和示例的实际构建运行，并执行 Python 标准库编写的 CLI 进程测试。可用 `SCOOP_HBS_BIN=/path/to/scoop` 指定工具入口。

差异测试数据位于 [conformance/cases.json](conformance/cases.json)，由固定版本的参考引擎产生；正常 `scoop test` 直接消费已提交数据，不需要 Node.js。更新或复核参考数据：

```sh
cd tools/reference
npm ci --ignore-scripts
npm run generate
node generate.mjs --check
```

参考用例同时验证源码编译与预编译恢复，另有独立手写测试覆盖 Scoop 回调、异常传播、局部注册、数据快照和大量迭代。精简验收结果见 [VALIDATION.md](docs/VALIDATION.md)。

## 跨语言边界

这是使用 Scoop 类型和回调的模板引擎。它不模拟 JavaScript 原型、getter、函数源码字符串和 Handlebars.js 私有 VM/生成代码接口。Scoop 字符串使用 Unicode 标量，不表示孤立 UTF-16 代理项；字符串索引和 `Value.size` 遵循 Scoop 的标量单位。预编译 JSON 与 Handlebars.js 的预编译 JavaScript 不能互换。

模板的主要语义通过固定参考语料验证；语料的覆盖范围及输入边界以测试和[语义文档](docs/SEMANTICS.md)为准。

## 许可

[MIT](LICENSE)。Handlebars.js 仅作为开发期参考依赖，保留在其 npm 包中的原有许可；它不参与生产引擎的执行。
