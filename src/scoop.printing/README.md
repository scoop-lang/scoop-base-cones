# scoop.printing

从完整 PDF 创建打印计划、提交给指定队列、查询或请求撤销作业。CLI 和后台服务无需链接 UI、创建窗口或连接显示服务器。需要预览或系统对话框时另见 [scoop.printing.ui](https://github.com/scoop-lang/scoop-ui/tree/main/src/scoop.printing.ui)。

```toml
[dependencies]
"scoop:scoop.printing" = "0.1.1"
```

## 先检查，再提交

从仓库根运行 [CLI](examples/cli/src/main.scoop)。将队列名和文件路径换成本机值。以下命令只检查文档和设备，不创建打印作业。

```sh
scoop run src/scoop.printing --example cli --release -- --prepare 'Office' report.pdf
```

明确需要发送时，把 `--prepare` 换成 `--submit`。退出码 0 表示本次操作成功，1 表示失败或找不到队列，2 表示参数错误或取消，3 表示结果不明。收到 3 时先检查队列，直接重试可能打印两份。

1. 调用 `openPrintService()`，读取 `capabilities` 确认平台具备所需能力。用 `load(PrintSource.Bytes(data))` 或原生端的 `load(PrintSource.File(path))` 检查 PDF 并持有快照。
2. 调用 `printers()`、`defaultPrinter()` 和 `describe(id)` 获取设备及其支持的设置。用返回的 `PrinterId`，保留服务器、队列和实例信息。
3. 调用 `prepare(PrintRequest(document, PrintTarget.Printer(id)))`。只对用户明确选择的项赋值。例如用 `PrintPages.Ranges([PrintPageRange(1L, 2L), PrintPageRange(3L, 5L)])` 选择原稿第 2、4、5 页。
4. 确认后在同一服务上调用一次 `submit(plan)`。有作业引用且后端支持时可用 `query(job)` 和 `cancelJob(job)`。队列接收作业后仍可能暂停、失败或被取消。
5. 每个操作都返回 `PrintOperation<T>`。使用 `onComplete` 处理四种结果，原生 CLI 还可调用 `waitForResult()`。`onComplete` 和 `onProgress` 的回调可在工作线程运行，效应上界为 `!{Throw<Throwable>}`。需要当前绑定时，请在注册前取值并捕获。结束时关闭服务。不要在服务的工作线程上等待另一个操作或同步关闭服务。

## 运行条件

| 系统 | 设备路径与限制 |
| --- | --- |
| macOS、Linux GNU | 使用系统 libcups 2.x 和支持 PDF 的队列。Linux 编译时安装 CUPS 开发包，如 `libcups2-dev`。按 IPP 能力验证显式选项。需要交互认证时交给宿主处理 |
| Windows x64 | Winspool 枚举和跟踪，GDI 打印 DC 逐页绘制。使用已配置且允许无人值守的驱动。拒绝需要选择输出文件的端口，不发送 RAW PDF |
| HarmonyOS | API 26，宿主在 `module.json5` 声明 `ohos.permission.PRINT`。只向已连接且支持所需选项的设备提交。没有可靠作业 ID 时不提供跟踪与撤销 |
| Android ARM64 | API 30 起，通过 PDFium 读取字节或应用可访问的本地文件。可检查文档和页设置，队列和直接提交返回 `Unsupported`。请在 Activity 使用 `scoop.printing.ui` 调用系统打印对话框 |
| iOS、Web | 提供文档与设置模型，系统交互由 UI 库处理。Web 使用字节输入，可用 `loadScheduled(source, policy, schedule)` 把分批处理投递到后续事件循环 |

当前后端不能强制低质量输出。禁止打印或只允许低质量打印的 PDF 可用于受限预览，打印请求会被拒绝。委托设备选页时仍会传送整个 PDF。如果某些页不能发送给设备，应先生成只含允许内容的原稿。

## 验证

```sh
scoop test src/scoop.printing --release
scoop test src/scoop.printing --test-cone cli --release
python3 src/scoop.printing/tests-cones/cups/run.py
```

最后一项适用于 macOS 和 Linux。它临时启动回环 IPP 服务器，限定 CUPS 目标并核对原始请求和 PDF 字节。其他测试使用内存文档和替身。详见[接口规范](https://github.com/scoop-lang/scoop-base-cones/blob/main/docs/specs/SCOOP-PRINTING-SPEC.md)。
