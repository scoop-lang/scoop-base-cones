# Android 基础库

目标为 `aarch64-linux-android`，对应 ARM64 设备和同架构模拟器，最低 Android 11（API 30）。清单按 `os = "android"`、`env = "bionic"` 选入实现。桌面 JNI 与 Android 共用 [scoop.jni](../src/scoop.jni/README.md)。

## 可用范围

工作区的 47 个主包中有 44 个适用于 Android。其余三个包 `scoop.os.ios`、`scoop.os.macos` 和 `scoop.os.windows` 提供各自系统的专用接口。

| 领域 | 包名（省略 `scoop.` 前缀） |
| --- | --- |
| 核心与系统 | std、math、platform、concurrent、asyncio、os.nix、os.linux、jni、audio、printing |
| 文本与标识 | text.backend、charset、regex、idna、url、markdown、handlebars、semver |
| 数据与归档 | json、cbor、toml、xml、archive、archive.tar、archive.zip、compression |
| 网络与加密 | crypto、tls、tls.asyncio、http、http.asyncio、http.client、http.server |
| 数据库 | db、db.sql、db.sqlite |
| 命令与终端 | cli、cli.readline、readline、terminal、terminal.asyncio、terminal.emulator |
| 日志 | log、log.console |

## 平台边界

- `scoop.platform` 返回 `OperatingSystem.Android`，处理 POSIX 文件、线程、内存、时钟、系统熵及网络。主程序路径来自 `/proc/self/exe`，在应用中通常指向 Android 宿主进程。持久数据目录由宿主传入。应用初始化前用 `Os.setenv("TMPDIR", getCacheDir().getAbsolutePath(), true)` 传递缓存目录。缺少 `TMPDIR` 时报告路径不可用。使用网络的 APK 在 Manifest 声明 `android.permission.INTERNET`。
- `scoop.asyncio` 使用 epoll、eventfd、timerfd，和阻塞文件工作线程。宿主可监视通知描述符，定时器与网络收发均沿用同一轮询实现。Bionic 的 pthread 已在 libc 中。
- `scoop.os.nix` 提供文件身份和命名管道。Android 的 SELinux 策略可能拒绝指定目录的 FIFO 创建操作，此时保留原生错误码和路径。`scoop.os.linux` 提供非阻塞 `EventFd`，允许通过借用的描述符与 epoll 对接。
- `Command.spawn` 和 `EventLoop.spawnPty` 启动有权执行的程序，例如 `/system/bin/sh`。子进程沿用宿主的权限，应用应显式选择可访问的工作目录。PTY 支持读写、调整大小和等待退出。已连接 TTY 的进程可以打开同步或异步终端会话并使用 readline。普通 Activity 没有控制终端，可用 PTY 配合终端模拟器。
- [scoop.printing](../src/scoop.printing/README.md) 通过 `scoop.pdf.reader` 0.1.3 及其 Android PDFium 归档加载文档。打印前可检查快照与设置，选择设备和发送作业交给 `scoop.printing.ui` 的系统对话框。
- [scoop.audio](../src/scoop.audio/README.md#android-前台播放) 使用 AAudio。Activity 可用 `openAndroidAudio` 管理焦点和前后台切换。把包内 `ScoopAudio.java` 编入 APK，在主线程创建并关闭会话。命令行或自行管理焦点时仍用 `AudioOutput.open()`。[麦克风录音](../src/scoop.audio/README.md#麦克风录音)需先取得 `RECORD_AUDIO` 授权，再用 `AudioInput.open()` 打开默认输入。
- PCRE2 禁用 JIT。zstd、zlib-ng、Brotli 与 OpenSSL 通过 Scoop LLVM 和目标随附的 Android SDK 输入构建，按原生静态库随相应的包分发。
- `scoop.tls` 的系统验证使用 Android 默认信任管理器和应用网络安全配置。在宿主的 JNI 方法中使用 `@Unsafe { installAndroidSystemTrust(env.getJavaVM()) }` 注册进程 VM，验证线程按需附着。缺少 VM 时系统验证报错，独立命令可显式使用 `TlsTrustSource.Store`。详见 [TLS 文档](../src/scoop.tls/README.md)。

## 编译和验证

从 [开发说明](../README.md#开发) 安装三个宿主生成器。使用 Scoop 0.1.12 或更新版本，准备与当前 Scoop 版本匹配的编译器源码目录，其 `sysroot/libraries/base/vendor` 指向本仓库的 `vendor`。在安装了 Python 3.13、tomli-w、CMake、Ninja、Perl 和 Make 的 Unix 主机上执行以下命令。

```sh
compiler=../scoop
target=aarch64-linux-android
scoopup target add "$target" --skip-docs
work=$(mktemp -d)
CONE_RECIPES='["compression","openssl","pcre2"]' python3 scripts/registry/build_native.py "$compiler" "$work" "$target"
mkdir "$work/$target"
tar xf "$work/$target.tar" -C "$work/$target"
python3 scripts/registry/test_target.py "$target" "$work" "$work/test-base"
```

上述命令与 Linux CI 一样，从 registry 获取 `scoop.pdf.reader` 的 Android PDFium 归档，交叉编译并链接测试程序。可用 adb 在独立工作目录验证设备行为。以 `scoop.platform` 为例，命令结束码为 0 且测试事件完整表示通过。

```sh
pkg=scoop.platform
dir=/data/local/tmp/scoop-android-test-$$
adb shell "mkdir -p $dir/tmp"
adb push "$work/test-base/target/$target/release/scoop/$pkg/tests/$pkg" "$dir/runner"
adb shell "cd $dir && chmod 700 runner && HOME=$dir TMPDIR=$dir/tmp SCOOP_TEST_RUN_DIR=$dir ./runner"
adb pull "$dir/events.jsonl" "$work/platform.jsonl"
adb shell "cd $dir && rm runner events.jsonl *.stderr *.stdout && rmdir tmp && rmdir $dir"
```

[JVM 和 ART 示例](../src/scoop.jni/README.md#运行)会在 Java 中载入同一份 Scoop 代码。ART 在 `app_process` 内运行，不启动窗口。系统 TLS 验证还需在 APK 内测试网络安全配置。可以使用测试证书链，只为 `localhost` 信任测试根，验证 `localhost` 成功、同一证书的 `127.0.0.1` 被策略拒绝、错误域名在身份检查时报错。独立进程的隔离根测试不涵盖 APK 的策略。

## 进程、终端与打印验证

在 ARM64 模拟器的 API 30、API 35（16 KiB 内存页）与 API 36 上，分别运行了 platform、asyncio、os.linux、terminal、terminal.asyncio、readline 和 printing 的 451 项测试。进程和终端测试通过 adb shell 运行。应用沙箱里的交互式会话与系统打印面板由 [UI 打印与终端示例](https://github.com/scoop-lang/scoop-ui/tree/main/examples/android) 另行验证。
