# scoop.readline

交互式行编辑库，提供 Emacs／Vi 编辑、历史、补全、提示、语法高亮和多行验证。编辑器移植自 rustyline 19，公开接口使用 Scoop 的资源、异常和 Unicode 索引约定。

Wasm GC 和 WASI 默认使用 `MemoryHistory`。使用 `Editor.start` 驱动编辑会话，或通过 `readLineFrom` 提供输入。文件历史和同步读取系统终端需要对应的平台支持。

在 Android ARM64 API 30 及以上版本，连接 TTY 的进程可使用交互编辑和作业控制。普通 Activity 可以提供显式流或通过 `Editor.start` 驱动编辑。

## 主要 API

| 需求 | 入口 |
| --- | --- |
| 读取与编辑 | `Editor.readLine`、`Editor.start`、`EditingSession` |
| 配置 | `readlineConfig`、`EditMode`、`CompletionType` |
| 历史 | `MemoryHistory`、`FileHistory`、`History`、`PersistentHistory` |
| 扩展回调 | `Completer`、`Hinter`、`Highlighter`、`Validator` |
| 并行输出 | `createExternalPrinter` |
| 输入结束 | `ReadlineEofException`、`ReadlineInterruptedException` |

## 依赖与入门

在应用的 `Cone.toml` 中声明直接使用的库：

```toml
[dependencies]
"scoop:scoop.readline" = "0.1.7"
```

以下片段使用公开 API：

```scoop
import scoop.readline.*

fun main() {
    val editor = Editor()
    try {
        println(editor.readLine("> "))
    } catch (end: ReadlineEofException) {
        println("EOF")
    } catch (interrupted: ReadlineInterruptedException) {
        println("Interrupted")
    }
}
```

## 使用约定

公开 cursor 位置按 Unicode 标量计数，移动与删除按完整字素簇执行。文本、分段和终端列宽复用 `scoop.charset` 的固定 Unicode 18 数据。

历史存储和持久化是独立能力：临时历史用 MemoryHistory，文件历史由 FileHistory 显式 load／append／save。文件格式读取 rustyline V1／V2，写出 V2 并保留多行条目。

补全、提示、高亮和验证可独立实现。模糊补全使用同一编辑器；外部 printer 为编辑期间的线程安全输出提供入口。实际交互需要终端，重定向输入使用相应读取合同；终端模式在中断和错误出口恢复。

原生目标上的 `FilenameCompleter.completePath(line, cursor)` 提取并转义文件名。如果应用已经分词，可以调用 `FilenameCompleter().matchPaths(prefix, directoriesOnly = true)` 查询目录。返回的 `FilenameMatch` 包含展示名、未转义路径和目录标记。省略 `directoriesOnly` 时也返回文件。[scoop.cli.readline](../scoop.cli.readline/README.md) 使用这一接口处理选项值中的路径。

## 示例与参考

- [历史、Vi、多行与补全示例](examples/README.md)
- [行编辑规范](../../docs/specs/SCOOP-READLINE-SPEC.md)
- [上游 MIT 许可](LICENSE-rustyline)
