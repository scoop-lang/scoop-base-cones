# scoop.printing 无界面打印设计

本文记录核心库的设计取舍。0.1.0 的公开行为以[接口规范](../specs/SCOOP-PRINTING-SPEC.md)和[实现及平台限制](../../src/scoop.printing/README.md)为准。与 [scoop.printing.ui 设计](https://github.com/scoop-lang/scoop-ui/blob/main/docs/printing/UI-DESIGN.md)和[两库实施计划](https://github.com/scoop-lang/scoop-ui/blob/main/docs/printing/PLAN.md)一起阅读。可行性证据见[跨平台调研](https://github.com/scoop-lang/scoop-ui/blob/main/docs/ui/PRINTING-RESEARCH.md)。本文中的打印类型和签名是拟议合同，现有的 PDF、窗口和控件入口另附来源。

## 1. 使用场景与依赖方向

| 使用者 | 依赖 | 一次操作 |
| --- | --- | --- |
| CLI、服务、批量打印程序 | `scoop.printing` | 选择队列，校验文档和参数，提交，按回执查询或撤销 |
| 自绘打印窗口 | `scoop.printing.ui` 与 `scoop.printing` | UI 展示预览和参数，在用户确认后提交已校验的计划 |
| 只需要系统面板的应用 | `scoop.printing.ui`，直接使用核心类型时也声明核心包 | 把文档交给原生面板，由该平台的流程完成提交 |
| 报表或编辑器 | 按需加 `scoop.pdf.writer`、`scoop.pdf.layout` | 按内容宽度排版、分页并冻结一版 PDF。换纸需要重新断行时由应用提供新版本 |

`scoop.printing.ui → scoop.printing` 是两个 Cone 间唯一的依赖方向。系统面板可以自行提交。**一次用户确认只能有一个提交方**。选页、缩放、份数等设置各自指定一个执行方，避免排版、预览和驱动重复应用。

核心包无需创建 Application、窗口、屏幕绘图设备或显示服务器。枚举、预检、提交、查询、撤销均不得打开对话框、读取终端口令、启动查看器或调用 shell。目标要求选文件、交互认证或厂商确认时返回 `InteractionRequired`。Windows 第三方驱动的行为需要实测，不能承诺任意驱动均可用于无人值守服务。

首版打印输入为完整的固定版式 PDF。打印机配置变更、设备安装、任意 RAW 指令和后台常驻队列服务不属于本包。系统队列持有已接受的作业，应用退出后无须由 Scoop 维持虚拟队列。

## 2. 依赖与目标

核心包在 scoop-base-cones 的根 [Cone.toml](../../Cone.toml) 登记 `src/scoop.printing`。公共模型和文档检查覆盖 [scoop.window 的 11 个目标](https://github.com/scoop-lang/scoop-ui/blob/main/src/scoop.window/Cone.toml)。按 `os` 和 `env` 选择原生文件和链接库。平台能导入模型与平台能直打分别验收。

| 位置 | 责任 |
| --- | --- |
| `src/document`、`src/settings` | PDF 快照、权限、页码、设备与单位、校验及打印计划 |
| `src/service`、`src/jobs` | 操作、取消、进度、作业身份、结果与错误 |
| `platform/cups`、`native/cups` | macOS 与 Linux GNU 的 libcups 2.x 适配，macOS 用系统 SDK，Linux 用目标开发头和动态库 |
| `platform/windows`、`native/windows` | Winspool、GDI、Windows 专用的已选打印 DC 入口 |
| `platform/hmos`、`native/hmos` | OH Print 客户端、设备、文件描述符和回调 |
| `platform/ios`、`platform/wasm` | 保留文档和类型，直打按能力返回不支持 |
| `tests`、`tests-cones`、`examples` | 纯模型、替身、无窗口集成、CLI 消费者 |

直接依赖 `scoop.core`、`scoop.std`、`scoop.platform`、`scoop.pdf` 和 `scoop.pdf.reader`。选择 [reader](https://github.com/scoop-lang/scoop-pdf/blob/main/src/scoop.pdf.reader/README.md) 统一取得页数、旋转后的尺寸、裁剪与权限，代价是引入静态 PDFium。CUPS 后端传原 PDF，不逐页光栅化。Windows 复用同一个 reader 的 PDFium 初始化、锁和文档所有权。无反向 UI 依赖，不引入 Skia、GTK、AppKit、UIKit、`scoop.surface`、`scoop.window` 或 `scoop.desktop`。writer 仅用于测试输入或上层应用。

| 目标 | 无 UI 直打 | 查询与取消 |
| --- | --- | --- |
| Darwin arm64、x86-64 和 Linux GNU arm64、x86-64 | 已配置的 CUPS 队列，按格式及属性能力提交 | IPP 作业查询与取消，受账号权限和保留时间限制 |
| Windows x64，MSVC UCRT、LLVM MinGW 两种 CRT | 已安装或已连接的队列，非交互 DEVMODE 和打印机 DC | Winspool 作业查询与删除请求 |
| HarmonyOS arm64 | 在应用进程中经原生服务向已连接设备直打，需能力和授权 | 按 SDK 能力和任务关联结果开放，不能查询或取消时如实报告 |
| iOS arm64 设备及模拟器 | 核心无 UIKit，直打能力关闭。指定 `UIPrinter` 的路径在 UI 包 | 只在 UI 交互中观察系统提供的结果 |
| Wasm GC | 浏览器打印及下载交给 UI 包，核心的设备接口返回 `Unsupported` | 没有浏览器队列句柄 |

## 3. 公共接口与数据所有权

以下用签名摘要约定接口形状，省略构造器重载和缺省参数。原生端所有可能阻塞的操作都交给服务线程。CLI 可以等待，UI 使用完成通知。

| 入口 | 结果 | 行为 |
| --- | --- | --- |
| `openPrintService()` | `PrintService` | 本地创建，不枚举队列或要求默认打印机。实现 `Closeable` |
| `service.capabilities` | `PrintCapabilities` | 当前后端实现了哪些操作。读取不触发设备 I/O |
| `service.load(source, policy)` | `PrintOperation<PrintDocument>` | 创建与具体打印机无关的文档快照。无系统队列时仍可预览。Web 提供 loadScheduled 接受调度回调 |
| `service.printers()` | `PrintOperation<Array<PrinterInfo>>` | 取得当前账号的已配置队列，空数组表示确实没有队列 |
| `service.defaultPrinter()` | `PrintOperation<PrinterInfo?>` | 成功但无默认值时为 None |
| `service.describe(id)` | `PrintOperation<PrinterCapabilities>` | 查指定设备的当前能力、默认值和可用状态 |
| `service.prepare(request)` | `PrintOperation<PrintPlan>` | 解析目标、验证设置和选页、生成预览所需数据，不创建作业 |
| `service.submit(plan)` | `PrintOperation<PrintReceipt>` | 重新检查目标，按计划提交一次。每次显式调用代表一个新任务 |
| `service.query(job)` | `PrintOperation<PrintJobSnapshot>` | 查询指定回执对应的系统作业 |
| `service.cancelJob(job)` | `PrintOperation<CancelDisposition>` | 精确请求撤销该作业，不操作同名任务或整个队列 |
| `service.requestClose()`、`service.close()` | `Unit` | 前者只发起关闭，后者等待资源释放。重复调用安全 |

**最小 CLI 流程**采用 `openPrintService().use`，依次对 `load`、`prepare`、`submit` 调用 `waitForResult()` 并匹配结果。只有上一步成功才继续，得到回执后即可退出。需要后台查询的调用者保存回执，跨进程恢复暂不作为首版能力。默认 CLI 示例只列设备或检查计划，提交由用户显式选择。

### 3.1 文档

- `PrintSource.Bytes(Array<Byte>)` 接收完整不可变字节。原生另有 `PrintSource.File(Path)`，使用 `scoop.platform.fs.Path` 保留原生路径。文件在 load 完成前须保持稳定，读取受字节上限约束，成功后不再依赖源路径。UI 和后端只读同一个快照。
- `PrintDocument` 是不可变、可共享的对象，保存独立的修订身份、源字节、页数、每页有效尺寸和权限。只允许工厂创建。文档页数与索引用 Long。首版采用 [PdfReadLimits](https://github.com/scoop-lang/scoop-pdf/blob/main/src/scoop.pdf.reader/src/models.scoop) 的输入和页数限制，可通过策略收紧。超限、空文档、损坏、需口令分别返回诊断。原生文件快照也受内存限制，不能按文件大小随意分配。
- `PrintPolicy` 包含宿主对提取、复制、辅助访问、打印与外部移交的限制。前四项与 reader 读取的权限取交集。禁止打印的文档可按权限只读预览，两条提交路径都要拒绝。禁止外部移交时不提供查看器和下载入口。首版不接受需要交互解锁的文档。[reader 0.1.1 的权限](https://github.com/scoop-lang/scoop-pdf/blob/main/src/scoop.pdf.reader/src/document.scoop)只公开布尔打印许可。需补足对输出质量限制的判定，无法核实受限输出时拒绝相应请求。
- 原生读取线程打开、提取资料并关闭 reader 文档。快照不携带 `PdfDocument`、字体、Canvas、文件描述符或 UI 对象。后续渲染由所属线程重新打开同一份字节，重新应用原策略。临时文件仅在要求路径或 fd 的后端按需创建，限制在应用私有目录，确认原生端不再访问后清理。
- Web 只接收字节。`load` 的 Web 重载允许注入 `schedule`，类型为 `(() -> Unit) -> Boolean`。宿主接受任务后在后续事件循环执行，核心分批读取页面资料，调度被拒时释放 reader 并结束操作。没有调度器的非 UI 消费者可用普通 `load`，同步检查后返回已完成的操作。一次 PDFium 调用无法抢占。

### 3.2 队列与设置

`PrinterId` 包含后端、服务端和队列的原生标识，不以展示名作为键。CUPS 区分服务器、队列与实例，Windows 保存完整队列名，鸿蒙保存设备 ID。`PrinterInfo` 另带显示名、位置、是否默认及已知状态。状态允许 Unknown，不把“上次可用”当作当前在线。`PrintTarget.Printer(id)` 按标识定向，`PrintTarget.Default` 在 prepare 时固定到某个 ID。提交时即使系统默认值改变也不换机，原队列消失则失败。

`PrintCapabilities` 分别报告 enumerate、defaultPrinter、describe、directSubmit、queryJob、cancelJob。设备能力再按具体队列细分。能力缺失、暂时离线、服务不可达、没有权限和查询结果为空是不同结果。

`PrintRequest` 包含 `document`、`target`、`jobName` 和 `PrintSettings` 类型的 `settings`。任务名须非空且无 NUL。可选设置省略时沿用设备默认，显式值无法生效时返回具体字段和原因。未知能力不能当作支持，后端能用原生预检确认时再接受。

| 设置 | 值与校验 | 计划中记录 |
| --- | --- | --- |
| `pages` | All 或非空 `Array<PrintPageRange>`，内部 0 起、结束不含，拒绝负值、空区间和越界 | 升序合并重复、重叠和相邻范围，不扩展成百万个页号。只处理一次选页 |
| `copies`、`collate` | 份数为正整数，逐份排序为布尔值。检查设备上限和排序组合 | 由驱动或队列执行。首版不靠重复创建作业模拟份数 |
| `media`、`orientation` | 选择该设备报告的纸型 ID、纵向或横向，尺寸为有限正数 | 纸张、方向、可打印矩形和单位，未知边距保留 None |
| `sides`、`color` | 单面、长边翻转、短边翻转，彩色或单色 | 校验组合约束，例如某纸型可能不支持双面 |
| `resolution` | 水平和垂直 DPI 均为正数，保留非对称值 | 驱动或队列确认的分辨率，不能用显示器 DPR 代替 |
| `scale`、`allowClipping` | 设备默认、原尺寸、只缩小、等比适配。允许裁剪默认为 false | 由应用或队列执行，不能两侧都缩放。原尺寸超出可打印区时给出页号与越界量 |

### 3.3 打印计划

`PrintPlan` 是只读对象，绑定创建服务、原文档修订、任务名、目标 ID、规范化设置、选页、执行方和已知的纸张几何。只能由服务创建并交还同一服务提交。`plan.placement(pageIndex)` 按需返回该源页的纸张、可打印区、内容矩形和裁剪量，几何不确定时返回 None。对每项设置区分应用执行、设备执行与沿用默认。只有已知部分才用于预览。任务名、原生句柄和完整文档内容不写入普通日志。

应用负责定位时，统一用左上原点、pt 为单位。先应用 PDF 固有裁剪和旋转，再按纸张方向求可打印区。对文档宽高 `w,h` 和可打印区 `x,y,W,H`，适配比例 `f = min(W/w, H/h)`。实际比例 `s` 在原尺寸模式下取 1，只缩小取 `min(1,f)`，等比适配取 `f`。放置点为 `(x+(W-w*s)/2, y+(H-h*s)/2)`。每页单独计算，最后才转为设备像素。原尺寸发生裁剪需要调用方明确允许，否则 prepare 返回 `ClippingRequired` 和越界详情供 UI 解释。驱动负责缩放且无法预测时，只能标为原稿预览。

例如 6 页文档选择第 2、4 至 5 页，共 2 份。规范化为 `[1,2)`、`[3,5)`。Windows 绘制索引 1、3、4 一遍，并让驱动执行两份。支持范围的 IPP 队列接收 `2,4-5` 和份数 2，文档仍是原始 PDF。两条路径都不能再把字节裁成三页并复用原来的页码。若业务要求未选中的内容不得离开进程，应先提供仅含允许页面的新文档，再对其选全部页。

prepare 与 submit 之间若介质、支持参数、有效方向或可打印区发生影响输出的变化，返回 `PlanChanged`，调用者重新预检。任何校验失败都不得触发实际提交。

## 4. 并发、结果和作业管理

### 4.1 操作生命周期

`PrintOperation<T>` 有进程内唯一的 operationId、只读 phase、可选 progress、可选 result、`onComplete(callback)`、`requestCancel()`。原生端另提供 `waitForResult()`。operationId 用于关联本地事件，不能传给系统作业 API。操作状态在锁内更新，回调在锁外分发。阶段按需经过 Queued、Reading、Checking、Creating、Sending、Finishing、CleaningUp、Done，查询和撤销分别使用 Querying、Cancelling。`onProgress(callback)` 返回可关闭的订阅。终态后的进度一律丢弃。

- 原生端按服务持有一个串行工作队列，接收加载、枚举、预检和提交，按需启动。查询和队列取消使用独立的控制队列及原生连接，避免排在长打印之后。限制待办数量，满时返回 Busy。共享同一个计划不会并发共享 PDFium 文档或原生打印句柄。
- 结果只发布一次。`onComplete` 返回可关闭的订阅，晚注册仍获得已确定结果。完成后注册可能在调用线程直接交付，其余情况由完成操作的线程交付。注销只取消未开始的通知。禁止在服务回调中等待同一服务、关闭并等待自己，UI 回调必须投递到所属线程。
- 进度只描述本地阶段和已处理的字节或逻辑页。缺少总量时保留 None。每次底层写入都检查实际长度。合并高频进度，不丢失完成结果。原生回调只复制数据并唤醒队列，外来线程不直接调用业务代码。
- Web 设备操作立即返回已完成的 Unsupported。UI 侧为 `load` 提供调度回调，核心不引用 Window 或原生线程。Web 不提供阻塞等待。
- `requestClose` 拒绝新工作，取消未开始的请求，正在提交的操作按下表收尾。已交给系统的作业不自动撤回。原生 `close` 等待在途回调、队列和句柄全部释放，可能被驱动阻塞。UI 只发起关闭，在后台完成等待。Wasm 释放本地持有的数据和待派发通知。

### 4.2 结果和取消

`PrintResult<T>` 包含 `Success(T)`、`Cancelled`、`Failed(PrintError)`、`Indeterminate(PrintError, PrintJobRef?)`。后者用于有副作用的请求，表示无法确定系统是否已经接受操作。提交成功交付 `PrintReceipt`，记录后端、目标、提交标识、可选作业引用和可用的后续操作。

| 时点 | 收到取消或失败时的行为 |
| --- | --- |
| 排队中、验证中 | 能证明无提交时返回 Cancelled 或 Failed。不调用创建作业的 API |
| 正在创建系统作业 | 记录取消意图。若返回作业 ID，继续走撤销收尾。若请求可能已送达但应答断开，返回 Indeterminate |
| 已分配作业 ID、还在传输 | 停止继续送页，执行 AbortDoc 或 Cancel-Job，保留原错误和清理结果。确认撤销才可报 Cancelled，无法排除部分输出时保留不确定性 |
| 正在结束传输 | 等待系统结果。结束调用已成功就保留回执，不因本地取消覆盖已提交事实 |
| 已返回回执 | `requestCancel()` 不改写结果。调用者显式调用 `cancelJob`，其结果区分 Requested、AlreadyTerminal 和不可确认的情形 |

取消标记可跨线程设置，检查点在打开文档前、每页或每条带之间、每个传输块和结束操作前。不强行中断正在执行的驱动函数。超时或调用方放弃等待不会自动撤销作业。**系统没有给出明确结果时，不自动重发。**

### 4.3 作业状态和错误

`PrintJobRef` 由核心创建，记录后端、服务端、队列、原生 ID 和平台可提供的创建时间或作业 URI。同一进程内可由访问相同后端与队列的其他服务核验，方便接续系统面板返回的任务。作业 ID 可能复用。查询与撤销都要核对来源和身份，跨服务、已失效或无法核实的旧引用不能触发删除。首版只管理本应用拿到的回执，不向普通调用者开放按任意数字删除作业。

`PrintJobSnapshot` 含最近观察时间、原生状态和原因、已知的完成页数，规范化状态为 Pending、Held、Processing、Stopped、Completed、Canceled、Aborted、Unknown。离线、缺纸等原因与状态并存。作业已从队列清除时返回 JobNotFound，不能推断成功。Completed 只表达系统记录。订阅和自动刷新策略归上层，核心不为空闲作业开轮询线程。

`PrintError` 保存 kind、操作阶段、可选设置字段、页索引、原生域和代码，以及必要的清理错误。错误类型至少区分 Unsupported、Unavailable、InteractionRequired、PermissionDenied、NoDefaultPrinter、PrinterNotFound、JobNotFound、InvalidDocument、PasswordRequired、LimitExceeded、UnsupportedSetting、ClippingRequired、PlanChanged、Busy、Io、Render 和 Backend。非法构造参数、重复使用已关闭对象分别按仓库惯例抛出参数和状态异常。缺少设备、系统拒绝和取消通过操作结果交付。

## 5. 后端实现

### 5.1 macOS 和 Linux GNU 共用 CUPS

采用 libcups 的目标队列 API，限定在系统已配置的队列。macOS 无界面流程不经 AppKit，Linux 无需 GTK 和桌面 session。开发机和部署机分别检查 SDK 与运行库。首版 Linux 直接链接 `libcups.so.2`。包含核心的程序需要运行库，系统队列服务停机时文档加载和预览仍可用。macOS 沙箱应用还需验证 [Printing entitlement](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.print) 与实际队列访问。

1. 用 `cupsGetDests2`、`cupsGetNamedDest` 查队列与默认配置。用 `cupsConnectDest`、`cupsCopyDestInfo` 获取连接和属性，保留队列实例的默认选项。每个 CUPS 工作线程安装拒绝交互的 `cupsSetPasswordCB2` 回调，禁止回退到控制台。关闭时释放连接、目标及信息对象。[CUPS 编程手册](https://www.cups.org/doc/cupspm.html)
2. 检查 `document-format-supported` 对 `application/pdf` 的支持，读取 media、sides、copies、print-color-mode、printer-resolution、page-ranges 与 print-scaling 等属性。组合约束通过 Validate-Job 检查。显式设置需要保真时，在实际创建请求中传 `ipp-attribute-fidelity=true` 并检查返回状态和未支持属性。若快捷 API 无法表达该操作属性，使用 libcups 的 IPP 请求 API。不能依靠单项检查推定组合已生效。[IPP 操作和属性](https://www.rfc-editor.org/rfc/rfc8011.html) · [PWG 实现指南](https://www.pwg.org/ipp/ippguide.html)
3. 以 Create-Job 和 Send-Document 为一次提交。常规路径为 `cupsCreateDestJob → cupsStartDestDocument → cupsWriteRequestData → cupsFinishDestDocument`。单份文档标明最后一份。拿到 job ID 只说明创建成功，发送结束应答成功后才返回回执。中途失败尽力取消，保留两次操作的诊断。
4. 用 Get-Job-Attributes 读取状态、原因和可用计数。撤销用 Cancel-Job 或 `cupsCancelDestJob`。请求使用原队列和用户上下文。服务账号看不到用户队列时给出诊断，不能自动选择另一台打印机。

### 5.2 Windows

1. 用 `EnumPrintersW` 的本机和连接队列标志列举，按需调用 `GetDefaultPrinterW` 和 `OpenPrinterW`。每线程独立句柄。用 `DeviceCapabilitiesW` 与 `DocumentPropertiesW` 读取和校验 DEVMODE，保留驱动私有尾部。只用输入、输出缓冲模式，不传 `DM_IN_PROMPT`。检查驱动回写的实际值和纸型，不修改系统默认值。[枚举](https://learn.microsoft.com/en-us/windows/win32/printdocs/enumprinters) · [句柄线程要求](https://learn.microsoft.com/en-us/windows/win32/printdocs/openprinter) · [能力](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-devicecapabilitiesw) · [驱动设置](https://learn.microsoft.com/en-us/windows/win32/printdocs/documentproperties)
2. 在工作线程用 `CreateDCW` 创建打印机 DC。预检和提交时均查可打印区和两轴 DPI。硬件偏移只在换算整纸坐标时扣除。对需要询问保存位置的虚拟队列和 `FILE:` 端口，首版直打拒绝交互，导出应使用原始 PDF。已知会弹窗的驱动不能标记为已验证的无人值守队列。
3. `StartDocW → (StartPage → 绘制 → EndPage)* → EndDoc`。按升序仅绘制选中页，份数和逐份排序由校验过的 DEVMODE 执行。记录 StartDoc 返回的 ID，EndDoc 成功才算提交。失败时对活跃作业执行 AbortDoc，再释放 DC 和句柄。[GDI 打印](https://learn.microsoft.com/en-us/windows/win32/printdocs/how-to--print-using-the-gdi-print-api) · [设备参数](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdevicecaps)
4. 在 `scoop.pdf.reader` 增加 Windows 专用、受控的打印绘制入口，内部在原锁下调用 `FPDF_RenderPage` 并传 `FPDF_PRINTING`。现版 `renderTile` 仅验证了位图通路。正式条带回退也需要由 reader 支持打印用途，处理可打印批注、表单和透明页面。用 64 位检查像素数及行跨度，按预算在开页前选路径。条带共用全页网格，外扩后只输出核心区域。已部分写入的页面不能重画叠印。禁止加载第二份 PDFium 或无条件 RAW 发送 PDF。[PDFium 入口](https://pdfium.googlesource.com/pdfium/+/refs/heads/main/public/fpdfview.h) · [现有 reader](https://github.com/scoop-lang/scoop-pdf/blob/main/src/scoop.pdf.reader/native/reader.cpp) · [RAW 限制](https://learn.microsoft.com/en-us/windows/win32/printdocs/writeprinter)
5. 查询用 `GetJobW`，撤销用 `SetJobW(JOB_CONTROL_DELETE)`。保留多个同时出现的标志。仅有 `JOB_STATUS_COMPLETE` 时记录已发送到设备，不能断言出纸。[JOB_INFO_2](https://learn.microsoft.com/en-us/windows/win32/printdocs/job-info-2) · [SetJob](https://learn.microsoft.com/en-us/windows/win32/printdocs/setjob)

**系统面板复用点**放在 `scoop.printing.native.windows`。提供只在 Windows 可见的 `@Unsafe` 入口，接收 UI 已验证的文档、队列标识、页范围和独占打印机 HDC。接口明确以成功受理为所有权转移点，拒绝时仍由 UI 删除 DC。复用第 3～5 步，禁止二次 CreateDC 或覆盖用户在面板中设置的私有驱动选项。公共跨平台类型不暴露 HDC、HWND 或 COM 对象。

### 5.3 HarmonyOS

按项目 API 26 基线声明 `ohos.permission.PRINT`，检查系统能力和授权。使用 `OH_Print_Init` 初始化，引入进程内引用计数，最后一个用户释放前先取消本库的发现和监听。用 `OH_Print_QueryPrinterList`、`OH_Print_QueryPrinterInfo` 获取并复制队列与能力，配对释放查询结果。直打只使用已知目标，连接成功后以 PDF 文件描述符和明确选项构造 `Print_PrintJob`。[原生打印指南](https://developer.huawei.com/consumer/cn/doc/HarmonyOS-guides/native-print-file/) · [原生打印接口](https://developer.huawei.com/consumer/en/doc/harmonyos-references/capi-ohprint-h/)

按实际 SDK 选择 `OH_Print_StartPrintJob` 或带状态回调的接口。提交成功但没有可靠作业 ID 时交付不可跟踪的回执。回调只有 jobId、没有用户上下文时，必须先验证并发提交与回调关联，不能按到达顺序猜测。未验证前关闭跟踪能力。验证系统接管 fd 的时点后再确定关闭时机。系统预览、ArkTS 的 `UIAbilityContext` 和前台交互均由 UI 库持有。
