# 模板语义与公开接口

兼容基线为 Handlebars.js **4.7.10**。引擎使用普通 Scoop 实现，输入为 Unicode 文本与值树，输出为字符串；编译和渲染不执行 JavaScript，不进行隐式文件 I/O。

## 模板语言

- 普通文本、`{{expression}}`、`{{{expression}}}`、`{{& expression}}`、反斜线转义、短注释和长注释。
- 属性路径支持点号、斜线、`this`、`.`、`./`、`../`、方括号字面量段，数据路径支持 `@root`、`@index`、`@key`、`@first`、`@last` 和 `@../index`。
- helpers 支持位置参数、hash 参数、字符串/布尔/数字/null/undefined 字面量和任意嵌套子表达式。无参数调用中 helper 优先于同名数据，显式 `this` 路径只访问数据。
- blocks 支持正文、inverse、`else if`/`else unless` 链、`^` 反向块及 `as |value key|` 块参数。块参数采用词法作用域；上下文栈仅在上下文改变时推进。
- 内置 `if`、`unless`、`each`、`with`、`lookup`、`log`，以及可覆盖的 `helperMissing`、`blockHelperMissing`。`if` 将空数组视为假、空对象视为真，`includeZero=true` 允许数值零。
- partials 支持静态/动态名称、显式上下文、hash 覆盖、独立行缩进、递归、inline partial、partial block、`@partial-block` 及缺失 layout 的 fallback。inline partial 只在所属渲染作用域内生效。
- raw blocks 将正文按原文交给对应 helper；嵌套模板分隔符不提前求值。
- `~` 控制左右空白；独立行的块标记、注释、partials 自动去掉所在行的结构空白。LF 和 CRLF 都保留实际文本语义。
- decorators 支持 inline partial 声明及自定义渲染包装。

## 值与上下文

`Value` 区分 undefined、null、Boolean、Double、String、安全字符串、数组、对象和上下文函数。对象只包含显式数据字段，没有 JavaScript 原型链。数组和对象工厂保存结构快照，重复对象键采用最后一个值。上下文函数在读取时使用当前上下文调用；helper 参数保持函数值，供 helper 决定是否求值。

`Value.fromJson` 将 `scoop.json.JsonValue` 转为模板值。数字按 Handlebars/JavaScript 的 Double 模型处理。对象迭代先访问规范的非负整数键（升序），再访问其他键（插入顺序）。没有值的插值为空；数组使用逗号拼接，对象显示 `[object Object]`。

默认转义 `& < > " ' \` =`，安全字符串及非转义插值直接输出。HTML 转义只适用于 HTML 文本语境；应用中的 URL、脚本、样式和 HTML 属性选择仍由应用负责。

## 公开 API

- `Handlebars()`：独立的 helpers/partials/decorators 注册表和可替换 logger。
- `compile(source, name, options)`：立即解析完整模板，返回可重复渲染的 `Template`。
- `Template.render(context, options)`：以新的渲染作用域执行，不在模板对象上保存当前上下文。
- `registerHelper` / `unregisterHelper`、`registerPartial` / `unregisterPartial`、`registerDecorator` / `unregisterDecorator`。
- partial 可注册源码、已编译模板或普通 Scoop 回调；回调通过 `PartialOptions` 读取 context/hash/data，并通过 `fn` 调用当前 partial block。
- helper 通过 `HelperOptions` 读取参数、hash、context、data、location，并通过 `fn` / `inverse` 渲染块；这两个入口允许更换上下文、数据和块参数。
- `CompileOptions` 控制 `strict`、`noEscape`、`compat`、`ignoreStandalone`、`preventIndent`、`explicitPartialContext`、`knownHelpersOnly` 和 `knownHelpers`。
- `RenderOptions` 提供当前调用的 helpers、partials 和初始 data，不修改引擎全局注册。
- `precompile` / `template`：将已解析的模板存为带格式版本的 JSON，并在没有源码解析的情况下恢复；该格式属于本库，不是 JavaScript 函数代码或 Handlebars.js 的 VM 字节码。
- `escapeExpression` 可单独使用；`SourcePosition` 和 `TemplateException` 保留模板名、Unicode 标量偏移、行列与明确错误原因。

编译异常包括不闭合标签、错误块配对、非法表达式/路径/参数/块参数；渲染异常包括显式缺失 helper、缺失 partial、strict 缺失路径及内置 helper 参数错误。用户 helper 抛出的异常保留原异常。递归 partial 使用普通调用栈，不增加通用资源配额。

普通 partial 建立独立上下文栈，不把调用方的 `../` 或块参数隐式导入；`compat` 模式传递上下文深度。inline partial 使用定义处的词法环境，partial block 的回调回到调用方的词法环境。数值路径段必须使用 `[0]` 一类括号形式。strict 模式在插值中要求末段存在；helper 参数允许缺失末段，仍拒绝缺失的中间对象。普通未知调用遵守 `helperMissing` 的参数规则，无位置参数时返回 undefined。

partial block 在进入布局和调用正文时分别建立数据帧，`@../index` 与上下文的 `../` 独立推进。数值遵循 JavaScript 的 Double 转换：已通过词法校验的数字超出有限范围时为带符号 Infinity，极小值舍入到零；NaN 在条件判断中为假。

预编译格式头为 `format: "scoop-handlebars"`、`version: 1`，保存模板名、全部编译选项和完整 AST；不保存源码或可执行宿主函数。加载阶段检查必需字段、节点标签、元数和位置的数值范围，直接构造已编译模板。源码编译和预编译恢复共用同一渲染器。

## 兼容边界

Scoop API 使用显式类型、函数和不可变值树，不模拟 JavaScript 的原型、`Function` 构造器、全局对象或对象 getter。JavaScript 特有的生成代码、source map、VM 内部接口、运行时原型白名单和编译器优化选项不是跨语言模板语义。模板输出、作用域和错误条件通过固定版本参考引擎验证。

字符串内容为合法 Unicode 标量，模板中的字符串 `length`/索引和 `Value.size` 使用标量单位；不表示 JavaScript 独立的 UTF-16 代理项。引擎注册表由调用方管理，并行修改与读取需要应用自行协调。

预编译 JSON 仅接受本库输出的 AST 格式；格式版本不匹配或结构非法时报告普通格式错误。自定义 helper、logger、decorator 的函数由消费程序注册，不写入模板产物。
