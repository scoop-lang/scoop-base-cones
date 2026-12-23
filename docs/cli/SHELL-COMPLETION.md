# scoop.cli 的 Shell 补全调研

[scoop.cli 0.1.4](../../src/scoop.cli/README.md) 提供补全引擎，[scoop.cli.readline 0.1.0](../../src/scoop.cli.readline/README.md) 是首个接入端。两者在同一进程内工作。外部 Shell 的注册脚本、隐藏入口和传输格式仍是设计建议。

**外部 Shell 建议按需查询。** 安装时生成一份很短的 shell 脚本。按 Tab 时，脚本把光标所在的参数和之前的参数传给应用。应用复用 `CliParser` 的布局与扫描规则，返回可插入的文本或文件补全指令。应用增加字段时沿用原来的参数声明，增加业务候选时只写一个回调，增加 shell 时只写适配脚本。

以 [repeated_options.scoop](../../src/scoop.cli/examples/repeated_options.scoop) 为例，输入 `options --mode=T` 后按 Tab，用户应得到 `options --mode=Thorough`。枚举已经提供了拼写。相比之下，`--include` 和 `--output` 都接受字符串，应用需要分别说明前者补目录、后者补文件。

## 可以复用什么

| 已有代码 | 对补全的意义 |
| --- | --- |
| [CliParser 和 CliEntry](../../src/scoop.cli/src/cli.scoop) · [布局校验](../../src/scoop.cli/src/schema_validation.scoop) | 构造时只读一次 `entries()`，已经检查了字段名、别名、位置顺序和末尾可变长参数。复用内部 `CliLayout`，按字段识别同一选项的所有拼写。 |
| [CliTokens](../../src/scoop.cli/src/tokens.scoop) · [输入与 CliValues](../../src/scoop.cli/src/input.scoop) | 已有选项边界、长短名、各字段的取值顺序和来源。`scan` 记录待取值选项，`target` 识别当前片段。仅在提交完整值后做枚举校验。 |
| [帮助](../../src/scoop.cli/src/help.scoop) · [值解析器](../../src/scoop.cli/src/value_parsers.scoop) | 从 `names`、`negativeNames`、`help`、`Choice`、`Repeated(Choice)` 取候选。共用内建 `-h`、`--help` 的定义。显式 `@CliOption` 的 Boolean 也是 `Text`，不能从 `valueName` 或 `defaultText` 推断类型、路径或合法值。 |
| [宿主生成器](https://github.com/scoop-lang/scoop-generators/blob/bf2bc516eee497571614f59f061746681c9bcd83/cli/src/main.scoop) · [枚举映射](https://github.com/scoop-lang/scoop-generators/blob/bf2bc516eee497571614f59f061746681c9bcd83/cli/src/parsers.scoop) | 生成器已经生成 `entries` 和 `bind`，无载荷枚举的源码名进入 `Choice`。首版沿用这两个方法，生成模型、手写布局、自定义 `shape()` 都能用。 |

[库清单](../../src/scoop.cli/Cone.toml)的生产依赖只有 core 和 std。[语言规范 §12.7](https://github.com/scoop-lang/scoop/blob/b6c903370fb8f48ce384cef891938cd2a18da3c1/docs/specs/SCOOP-SPEC.md#127-独立命令行参数库)规定解析器接收已分词的 argv。补全沿用这个边界。宿主处理引号、转义和文件系统，库返回结构化候选，Wasm 也可以直接调用。

## 为什么选择按需查询

| 方案 | 收益 | 对本库的成本 |
| --- | --- | --- |
| 每个 shell 生成完整静态规则 | 按 Tab 无需启动应用，适合只发布固定命令表的程序 | 需要在每个后端重现短选项组、重复项和排他规则。安装脚本随参数变化而更新，业务候选还要回调应用。 |
| 生成注册脚本，按 Tab 查询应用 | 所有 shell 共享扫描、去重和业务规则，新增字段无需重装同版本协议的脚本 | 每次启动进程，要求应用能在初始化业务前处理请求。 |

[Click](https://click.palletsprojects.com/en/stable/shell-completion/) 把参数回调和 shell 扩展分开。[Cobra](https://github.com/spf13/cobra/blob/main/site/content/completions/_index.md) 提供可单独调试的隐藏查询入口，以及禁止文件回退、目录和空格等指令。[clap_complete](https://docs.rs/clap_complete/latest/clap_complete/aot/index.html) 提供静态生成器，也有[动态入口](https://docs.rs/clap_complete/latest/clap_complete/env/struct.CompleteEnv.html)。建议首版只维护一种查询语义。对于启动慢或要求离线分发完整规则的应用，后续可以让静态生成器直接消费同一布局，明确哪些动态能力需要降级。

## 扫描如何同时服务解析和补全

`CliTokens` 逐词推进，保留选项是否开放、下一个位置索引、待取值字段与来源、各字段已收集的 `CliOccurrence`、是否已经请求帮助。共用 `optionToken`、`findAlias`、长选项的第一个等号、短选项组的逐字处理和重复检查。

1. 正常解析逐词处理到结束或帮助请求，按现有顺序报告缺值、重复、非法 choice 等错误，保留 `CliSource` 的下标与拼写。成功收集参数后照旧调用 `bind`。
2. 补全只提交光标所在词之前的完整参数。如果最后一个选项还在等待取值，就保留这个状态。完整前缀已经遇到帮助或确定的语法错误时返回空候选。尚未填写的必填字段不影响补全。
3. 对当前词只识别角色和可替换片段。先看是否有待取值的选项，再看附着值、选项名和位置参数。只在已提交的词上执行 choice 精确校验。补全不执行 `bind`、`parseValue`、默认值、业务构造器或正常的命令处理。

下表用 `│` 标出光标。例子分别来自[基础测试](../../src/scoop.cli/tests/cli/basic/main.scoop)、重复选项示例和 [Handlebars CLI](../../src/scoop.handlebars/cli/src/main.scoop)。

| 输入片段 | 预期行为 |
| --- | --- |
| `--mo│`、`--mode │`、`--mode=T│` | 依次补选项名、两个枚举值、仅 `Thorough`。最后一种保留 `--mode=`。 |
| `-vqIsr│`、`-I=sr│` | 将短 flag 与带值选项分开，只补 `sr`。重复的 `-I` 和 `--include` 继续可用。 |
| `-v --│` | 同字段的 `--verbose` 和 `--quiet` 均消失。当前的 `--` 仍可补成长选项。 |
| `-- --he│`、`--output=--he│` | 分别属于位置参数和附着值，两者都不触发帮助。 |
| `--port -3│`、`--port --h│` | 负数属于值。后者缺少合法的独立值，不能转成帮助请求。 |
| `--output= --mo│` | 空文本已经作为值提交，仍能补下一个选项。 |
| `--output -│`、`1 x a b │` | 单独的 `-` 可作值。第二例使用测试中的 `Positionals`，末尾的 `rest` 可继续收集位置参数。 |
| `--partial=card=tem│` | 扫描器剥离 `--partial=`，应用识别 `card=`，由 shell 在 `tem` 处补文件名。 |

## 两个独立的扩展点

### 应用提供值候选

`parser.completions()` 返回绑定到该解析器的补全器。`complete(request)` 方法返回结构化结果。下面列出[公开类型](../../src/scoop.cli/src/completion.scoop)的主要字段。

```text
CliCompletionRequest(before, prefix, suffix)
CliCompletionContext(entry, values, prefix, suffix)
CliCompletionItem(text, description)
CliCompletionResult(items, keep, files, appendSpace)
CliValueCompleter = (CliCompletionContext) -> CliCompletionResult?
```

- `before` 是去掉程序名和当前词的已完成参数。当前词按光标分成 `prefix` 和 `suffix`，两者都可为空。尾随空格产生新空词，已提交的空字符串则留在 `before`。适配器负责去掉 shell 语法，核心无需理解各 shell 的光标单位。
- 每个补全器用布局中唯一的 `sourceName` 注册规则。注册时拒绝未知字段、flag 的值回调和重复注册。回调收到字段、已提交的只读 `CliValues` 和**值内**的前后缀。只调用当前字段的回调，按需读取其他字段的原始值。
- 无回调或返回 `None` 时使用布局候选。明确返回空结果表示没有建议。对 `Choice` 和 `Repeated(Choice)` 保留允许的拼写，回调只能筛选或补充说明。普通 `Text` 默认不回退到本地文件。建议只影响补全，原有解析仍决定输入是否合法。
- `keep` 为当前前缀中要保留的原文，必须是该前缀的开头。核心组合选项前缀与回调的值内前缀。`items` 含未转义的完整片段候选，按前缀过滤、按插入文本稳定去重。`files` 可选无、文件或目录。`appendSpace` 表示接受候选后是否结束当前词。
- 光标在词中时，仅保留与光标后文本相容的候选。适配器按宿主替换范围写回，避免重复后缀或误加空格。无法可靠还原范围时跳过该次补全。

下面的伪代码展示三个应用各自需要的配置。

```text
options    = optionsParser.completions().directories("include").files("output")
handlebars = handlebarsParser.completions().files("source").files("data").files("output")
handlebars.onValue("partials") { ctx -> filesAfterFirstEquals(ctx.prefix) }
example    = exampleParser.completions()
example.onValue("file") { ctx -> topicFiles(ctx.values.optional("topic")) }
```

例如 `--partial=card=tem` 的回调收到 `card=tem`，返回保留 `card=` 并请求文件补全。核心最终返回 `keep="--partial=card="`。这里注册的是字段 `partials`，短名 `-p` 自动共用规则。[scoop-example 的 `--file`](https://github.com/scoop-lang/scoop-example/blob/c389f65ed54e8b87c7402bb7add1eba0147be8c0/src/arguments.scoop) 选择的是某个主题里的显示路径，需要从主题索引取候选。这也是不能依靠占位符 `PATH` 猜测本地文件的原因。

### 宿主处理输入与写回

[Readline 适配器](../../src/scoop.cli.readline/src/completer.scoop)与回车提交共用[分词器](../../src/scoop.cli.readline/src/words.scoop)。例如 `--mode=Th│ough` 中，候选 `Thorough` 包含了光标右侧的 `ough`。适配器只用 `Thor` 替换 `Th`。左侧已转义或替换边界落在字素簇内部时，适配器改为在光标处插入缺少的部分。原生目标通过 `FilenameCompleter.matchPaths` 取得未转义路径，最后根据当前引号状态编码一次。

## 外部 Shell 接入提案

应用显式启用补全，在 `parseCommandLine` 和业务初始化前分流。已有程序的参数、`CliResult` 分支和帮助保持兼容。建议由应用选择入口名，启用时检查与既有别名的冲突，并在帮助里说明脚本生成方式。注册用的可执行命令与展示用的 `CliConfig.programName` 分开传入。

只在完整 argv 的第一个参数 `argv[1]` 识别这两个入口，避免误拦截位置参数和 `--` 后的值。接入代码可以采用下面的控制流程。

```text
status = options.handleCommandLine(argv, command = "options", shells = [zsh, bash], writer = stdout)
if status is present then return status
result = optionsParser.parseCommandLine(argv)
```

| 操作 | 建议入口 |
| --- | --- |
| 生成脚本 | `options --completion zsh` 将注册脚本写入 stdout，用户或安装包决定放在哪里。 |
| 请求候选 | `options --_complete v1 pT s w--mode` 表示已提交 `--mode`，当前前缀 `T`，后缀为空。每个字段独立占一个 argv，首字符标识前缀、后缀或已提交的词，避免丢失空参数。 |
| 返回结果 | 版本化的首行携带 `keep`、文件策略与空格策略。后续每行一条候选及说明。无候选与请求文件补全必须可区分。 |

脚本只需实现公开的请求和返回格式。可以用 `CliShellAdapter(name, writeScript)` 让第三方脚本加入应用的显式列表，内建后端也走相同入口。新增 shell 无需改动解析器或穷举一个封闭的 shell 枚举。

建议首版采用带字段标签的制表符分隔文本，保留空字段，避免直接按空白拆分。候选中含无法表示的控制字符时跳过该项，说明中的换行和制表符转为空格。若保留前缀无法表示，放弃本次请求。脚本将输出当数据逐项读入并按宿主规则转义，禁止对命令行或候选执行 `eval`。脚本生成时也要正确引用命令名。

只有普通调用才返回缺失的 `status`。协议版本不匹配、请求格式错误或回调失败时，返回非零状态，脚本丢弃本次结果。正常无匹配时返回成功和空候选。诊断与日志不写入候选流。动态回调优先使用本地索引，耗时查询由应用控制超时或缓存，避免每按一次 Tab 都发起网络请求。

| Shell | 适配职责 |
| --- | --- |
| [Bash](https://man7.org/linux/man-pages/man1/bash.1.html) | `complete -F` 注册，结合 `COMP_WORDS`、`COMP_CWORD`、`COMP_LINE`、`COMP_POINT` 和回调的当前片段处理 `=`、`:`、引号与光标，再写入 `COMPREPLY`。不能把所有相邻数组元素盲目拼回，`--output= --mo` 中的空格有语义。 |
| [Zsh](https://zsh.sourceforge.io/Doc/Release/Completion-Widgets.html) | 通过 [compdef](https://zsh.sourceforge.io/Doc/Release/Completion-System.html) 注册，结合 `words`、`CURRENT`、`PREFIX` 和 `SUFFIX`。用 `IPREFIX` 或 `compset` 保留固定片段，交给 `compadd` 或 `_files`。注意 `COMPLETE_IN_WORD` 对词中光标的影响。 |
| [Fish](https://fishshell.com/docs/current/cmds/complete.html) | 用 [commandline](https://fishshell.com/docs/current/cmds/commandline.html) 分别获取已完成的词和当前片段。通过 `complete` 控制说明与文件回退，用 `complete -C` 做集成测试。 |
| [PowerShell](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/register-argumentcompleter?view=powershell-7.5) | `Register-ArgumentCompleter -Native` 接收当前词、命令 AST 和光标位置。只读语法信息，返回 `CompletionResult`，用 [TabExpansion2](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/tabexpansion2?view=powershell-7.5) 验证实际替换。 |

## 后续扩展

- 先在 Bash 与 Zsh 验证协议和注册脚本。用真实交互 shell 按 Tab 再检查最终 argv，覆盖空格、引号、Unicode、等号、冒号、词中光标和特殊字符。验证版本不匹配、失败和无候选都不会触发业务或污染 stdout。然后用同一组样例加入 Fish 和 PowerShell。
- 若需要声明式文件提示，再同步修改[注解](../../src/scoop.cli/src/annotations.scoop)、生成器的[参数读取](https://github.com/scoop-lang/scoop-generators/blob/bf2bc516eee497571614f59f061746681c9bcd83/cli/src/options.scoop)和布局输出，测试新旧组合。
- 若需要子命令，先定义正常解析和补全共用的路由。现有 `CliRole` 没有子命令，不能假定首个位置参数就是命令名。

[scoop / sco 主驱动](https://github.com/scoop-lang/scoop/blob/b6c903370fb8f48ce384cef891938cd2a18da3c1/compiler/scoop/src/cli/args.rs) 使用 Rust clap。若要补全 `scoop example …`，主驱动还需识别全局选项并把余下请求转给支持协议的外部命令。单独升级 `scoop.cli` 只会给接入它的应用提供能力。

## 设计阶段的 Shell 探针

在 macOS ARM64、Scoop 0.1.8 上用本地 `scoop.cli` 0.1.3 和缓存的 CLI 生成器执行了 release 测试，原有 9 项全部通过。临时探针独立于仓库，检验了以下假设。

| 实验 | 观察 |
| --- | --- |
| 在伪终端输入 `probe --mode=T` 并按 Tab | Bash 5.3.20 的 `COMP_WORDS` 将该参数分成 `--mode`、`=`、`T`。Bash 3.2.57 保留整词，两者回调的当前片段都是 `T`。Zsh 5.9 的 `PREFIX` 为 `--mode=T`。 |
| 临时 Scoop 程序读取示例的 `parser.entries`，筛选 `Choice`，由脚本写回后按回车检查 argv | 三个 shell 版本各跑 5 例，覆盖两种拼写、两个枚举值和之前已有带空格的参数。15 例均通过。 |
| 脚本单独模拟 `--partial NAME=FILE` 的文件补全 | 三个版本各跑 3 例，覆盖分离值、附着值、带空格的文件名和中文文件名。9 例均保留了 `card=` 及正确的 argv 边界。 |
| 直接启动上述 release 程序查询 `--mode T`，预热 10 次后连续测 200 次 | 从 Python 创建子进程到收完输出并退出，中位数 2.94 ms，P95 为 3.47 ms。仅反映本机热缓存下的小程序，未包含 shell 处理、完整扫描、业务初始化和动态数据查询。 |

这些探针只验证了选定场景。通用适配器、完整协议、Fish 和 PowerShell 尚未实测。
