# scoop.terminal.emulator

`scoop.terminal.emulator` 是纯 Scoop 的 VT 核心。`Terminal.feed()` 接收输出字节并更新屏幕和历史，`encodeInput()` 根据当前模式编码文本、按键、鼠标和粘贴。回包、标题和响铃以值返回，可以在无窗口环境回放测试。

应用在 `Cone.toml` 中使用 `"scoop:scoop.terminal.emulator" = "0.1.0"`。带窗口和 PTY 的会话见 [scoop.ui.terminal](https://github.com/scoop-lang/scoop-ui/tree/main/src/scoop.ui.terminal)。

组件提供 [scoop-terminal terminfo](terminfo/README.md)，与 XTGETTCAP 使用同一份能力表。核心也支持 DECRQM、DECRQSS 和字符/设备像素尺寸查询；无窗口使用者通过 `resize(..., pixels = ...)` 提供已接受的像素尺寸，未提供时像素查询报告 0。

`TerminalLine.cells` 是不可变 `List<TerminalCell>`，索引与 `size` 仍描述完整物理网格，尾部空单元按需表示。需要具体数组的调用者使用 `.toArray()`；历史和快照共享冻结内容，编辑时复制受影响行。

从本目录运行核心测试并检查能力表与 terminfo。

```sh
scoop test --release .
python3 tools/generate_capabilities.py --check
```
