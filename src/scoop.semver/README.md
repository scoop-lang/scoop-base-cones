# scoop.semver

按 [SemVer 2.0.0](https://semver.org/lang/zh-CN/) 解析、格式化、比较和递增版本号。运行时只依赖 `scoop.core`。

```toml
[dependencies]
"scoop:scoop.semver" = "0.1.0"
```

将以下示例放在应用源码的 `package` 声明之后。

```scoop
import scoop.semver.SemVer

fun main() {
    val rc = SemVer.parse("2.10.0-rc.2+arm64")
    val release = SemVer.parse("2.10.0")
    println(rc < release)
    println(rc.preRelease ?: "")
    println(release.nextMinor().toString())
}
```

## 解析与比较

- `parse` 要求完整版本号，错误时抛出 `IllegalArgumentException`。`parseOrNone` 对非法输入返回 `None`，`isValid` 返回布尔值。解析器不去除空白或 Git 标签前缀 `v`。
- `major`、`minor`、`patch` 用十进制字符串保存，可以超过机器整数范围。`preRelease` 和 `buildMetadata` 为可选字符串，保留各段之间的点，省略开头的 `-` 或 `+`。
- `compareTo` 和关系运算符按第 11 条比较优先级。数字段按数值比较，非数字预发布标识符按 ASCII 顺序比较，构建元数据不参与排序。判断优先级相同用 `a.compareTo(b) == 0L`。
- `==` 和 `hash()` 使用完整版本号。因此 `1.0.0+a` 与 `1.0.0+b` 的优先级相同，但可作为不同的哈希表键。
- `nextMajor()`、`nextMinor()` 和 `nextPatch()` 递增指定段，将其右侧数字归零并移除两个后缀，原版本保持不变。
- `SemVer` 的 companion 实现 `ValueEncoder` 和 `ValueDecoder`，用完整字符串与 JSON、CBOR 等格式交换版本号。非法版本会在字段路径上报告 `DecodingException`。

仅支持标准版本号。依赖范围、通配符和版本约束表达式由调用方处理。
