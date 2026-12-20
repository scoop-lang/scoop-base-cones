# scoop.regex

基于 PCRE2-8 的 UTF-8 正则库，提供可复用模式、编号和命名捕获、惰性搜索、替换与分割。公开位置转换为 Scoop 的 Unicode 标量索引，捕获结果为独立快照。

ARMv7 Linux 与 WASI 使用各自的 PCRE2-8 归档，匹配由解释器执行。两者的 PCRE2 长度和偏移都是 32 位。

在 wasm32 GC 上使用 Emscripten 和随包的 PCRE2-8 静态归档，匹配由解释器执行。用 `Regex(...).use { ... }` 管理编译后的模式，或在 `finally` 中显式调用 `close()`。引擎回收对象时不会释放 C 句柄。

## 主要 API

| 需求 | 入口 |
| --- | --- |
| 完整或局部匹配 | `Regex.matches`、`matchEntire`、`matchAt`、`find` |
| 连续搜索 | `findAll` |
| 捕获 | 编号／具名 `groups` |
| 替换与分割 | `replace`、`replaceTemplate`、`split`、`splitToSequence` |
| 资源与错误 | `Regex.use`、`close`、`RegexSyntaxException`／`RegexReplacementException`／`RegexMatchException` |

## 依赖与入门

在应用的 `Cone.toml` 中声明直接使用的库：

```toml
[dependencies]
"scoop:scoop.regex" = "0.1.4"
```

以下片段使用公开 API：

```scoop
import scoop.regex.*

fun main() {
    Regex("[0-9]+")
        .use { regex ->
            println(regex.matches("123"))
            println(regex.replace("item 12", "#"))
        }
}
```

## 使用约定

匹配位置是 Long 标量索引，范围为 `[start, endExclusive)`。未参与的捕获为 None，参与的空捕获有值；后续搜索或关闭 Regex 不影响已返回的捕获快照。

字符串替换默认是字面文本，模板引用必须使用 `replaceTemplate` 等显式入口。默认 UTF／UCP，禁止 `\C`；高级语法与 Unicode 规则沿 PCRE2，回溯不保证线性时间或可取消的硬超时。

模式可并发查询，使用者协调关闭与在途使用。桌面可使用 JIT，iOS 和 HMOS 构建采用解释器。未匹配是普通 false／None，语法、模板或执行失败则报告对应错误。

## 示例与参考

- [捕获、替换与分割示例](examples/README.md)
- [正则规范](https://github.com/scoop-lang/scoop/blob/73f3aa0515727c6631b0771d4870764ffb766f1b/docs/specs/SCOOP-REGEX-SPEC.md)
- [PCRE2 许可与来源](https://github.com/scoop-lang/scoop-base-cones/blob/main/vendor/pcre2/README.md)
