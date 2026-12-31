# scoop.audio

采集麦克风 PCM，预载短 WAV 音效，并把连续 PCM 流与多个音效共同混音。macOS 和 iOS 使用 Core Audio，Linux GNU 使用 PulseAudio／ALSA，Windows 使用 WASAPI，Android ARM64（API 30 起）使用 AAudio。

Wasm GC 在浏览器中通过 Web Audio 播放和录音。请在用户交互后打开设备，使用 `tryWrite` 写入 PCM。队列已满时让出事件循环，稍后继续写入。如果需要等待浏览器回调，`write` 和 `drain` 会抛出 `AudioException`。

## 主要 API

| 需求 | 入口 |
| --- | --- |
| 获取输入设备 | `AudioInput.devices()` |
| 录音 | `AudioInput.open()`、`read`、`tryRead` |
| 采集队列 | `availableFrames`、`droppedFrames` |
| 默认输出设备 | `AudioOutput.open` |
| Android 前台播放 | `openAndroidAudio`、`AndroidAudio.output` |
| Android 播放意图和状态 | `requestFocus()`、`abandonFocus()`、`state` |
| 预载音效 | `loadWav`、独立的 `AudioPlayback` |
| 持续 PCM | `openStream`、`AudioStream.write`／`tryWrite` |
| 播放控制 | 暂停、恢复、停止、`drain`、`consumedFrames` |

## 依赖与入门

在应用的 `Cone.toml` 中声明直接使用的库：

```toml
[dependencies]
"scoop:scoop.audio" = "0.2.1"
```

以下片段使用公开 API：

```scoop
import scoop.audio.*

fun playAlert(output: AudioOutput, wav: Array<Byte>): AudioPlayback = output
    .loadWav(wav)
    .use { sound -> sound.play(volume = 0.15) }
```

## 麦克风录音

从 0.2.1 起，`AudioInput.open()` 打开默认输入并开始录音。可把 `AudioInput.devices()` 返回的设备传给 `device = Some(selected)`，打开指定输入。设备名称用于展示，`id` 用于在刷新列表后匹配同一输入。更换设备时关闭旧输入，再打开新输入。

采样率固定为 48 kHz。默认单声道，每帧一个 Float。设置 `channels = 2` 可读取左右交错的双声道。以下函数在原生工作线程上读取一秒单声道 PCM，返回的数组可交给编码器或语音识别服务。

```scoop
import scoop.audio.*

fun recordOneSecond(): MutableArray<Float> {
    val samples = MutableArray<Float>(48000L) { _ -> 0.0f }
    AudioInput.open().use { input ->
        var offset = 0L
        while (offset < samples.size)
            offset += input.read(samples, offset)
    }
    return samples
}
```

界面线程和浏览器中使用 `tryRead`，没有可读帧时返回 0，稍后再试。一次读取可能只填充数组的一部分。只处理返回帧数乘以声道数的样本。默认缓冲 48000 帧，容量用完时保留未读数据，丢弃新到的多余帧并累计到 `droppedFrames`。库只提供 PCM，文件封装和持久化由应用负责。

在打开输入的线程上调用 `pause()`、`resume()` 和 `close()`。暂停停止采集，已排队的数据仍可读取，读空后 `read` 返回 0。一次只允许一个读取操作，读取可放在工作线程。关闭会唤醒正在等待的读取并使它抛出 `IllegalStateException`。设备失败抛出 `AudioException`，此时请关闭输入。

### 录音权限与设备选择

在用户主动发起录音后打开设备，停止录音时及时关闭。宿主负责声明并申请平台录音权限。

| 平台 | 应用接入 |
| --- | --- |
| macOS、Windows、Linux | 按系统提供的输入列表选择。macOS 应用填写 `NSMicrophoneUsageDescription`，沙盒应用启用音频输入权限。 |
| iOS | 填写 `NSMicrophoneUsageDescription`，取得授权并激活允许录音的 `AVAudioSession`。设备列表显示当前路由，切换路由由宿主管理。 |
| Android | 声明并动态申请 `android.permission.RECORD_AUDIO`。AAudio 后端报告系统默认输入。由 Activity 在离开录音界面时停止录音，`AndroidAudio` 管理播放焦点。 |
| Web | 在 HTTPS 或 localhost 的用户手势中打开。浏览器等待授权时没有数据，拒绝授权后读取或查询会抛出 `AudioException`。`devices()` 返回上次快照并异步刷新，首次只列默认输入，授权后可再次查询。暂停或关闭会停止媒体轨道，恢复会重新申请输入。 |

离线测试不申请麦克风权限。运行 `scoop test src/scoop.audio --release` 验证缓冲、帧顺序和线程收尾。安装配套 Emscripten 和 Node.js 26 后，在仓库根运行以下命令验证浏览器授权、轨道释放和断开设备。

```sh
scoop test src/scoop.audio --target wasm32-unknown-wasmgc --release
node src/scoop.audio/test-wasm/media.mjs
```

## iOS 真机和模拟器

从 0.1.8 起支持 `aarch64-apple-ios` 和 `aarch64-apple-ios-sim`。将宿主和 Scoop framework 的最低部署版本都设为 iOS 17.4 或以上。播放器用 `AudioOutput.open()` 打开默认输出，沿用上面的 WAV 和 PCM 接口。

由宿主设置和激活共享的 `AVAudioSession`。例如视频应用可以选择 `.playback` 类别和 `.moviePlayback` 模式。打开输出会保留宿主配置，关闭输出也不会主动停用共享会话。宿主负责处理中断和路由变化，设备已停止时请关闭旧输出，在恢复会话后重新打开。

在 macOS 上从仓库根目录构建并链接两套测试可执行文件。

```sh
scoopup target add aarch64-apple-ios aarch64-apple-ios-sim --skip-docs
for target in aarch64-apple-ios aarch64-apple-ios-sim; do
    scoop test src/scoop.audio --target "$target" --ios-deployment-target 17.4 --release --no-run
done
```

如果已有启动的模拟器，可运行 `xcrun simctl spawn booted "$PWD/target/aarch64-apple-ios-sim/release/scoop/scoop.audio/tests/scoop.audio"` 验证离线混音与 PCM 队列。

## Android 前台播放

从 0.1.7 起，Activity 可以把音频焦点和前后台切换交给 `AndroidAudio`。每个播放会话共用一个输出，音效和 PCM 流在该输出上混音。命令行程序和已经自行处理焦点的应用可继续用 `AudioOutput.open()`，该入口不会请求焦点。

1. 把包内 [ScoopAudio.java](native/android/java/ScoopAudio.java) 与应用的 Java 源码一起编译进 APK。使用 R8 时保留 `-keep class org.scooplang.audio.ScoopAudio { *; }`，JNI 需要按名称访问这个类和成员。
2. 在 Activity 主线程的 JNI 回调中传入当前 `JNIEnv *`、Activity 和当前是否已恢复。也可传入上下文直接为该 Activity 的 View，例如 Scoop UI 的 `ScoopView`。在 `onCreate` 中传 `false`，已进入 `onResume` 后传 `true`。这些引用只需在调用时有效。JNI 桥接由包内代码注册。
3. 在整个播放时段保存会话。用户停止播放时调用 `abandonFocus()`，再次按下播放键时调用 `requestFocus()`。结束使用时在主线程调用 `close()`，即使 Activity 已销毁也要关闭会话。

```scoop
import scoop.audio.*

@Unsafe
fun onCreateAudio(env: Ptr<Unit>, activity: Ptr<Unit>): AndroidAudio =
    openAndroidAudio(env, activity, false)

fun onPlayPressed(session: AndroidAudio) {
    session.requestFocus()
}
```

打开会话即表示准备播放。第一次恢复时自动申请媒体焦点，只有获焦时才启动 AAudio。使用 `session.output` 加载 WAV 或打开 PCM 流。`requestFocus()` 返回 `true` 表示已获焦，返回 `false` 时可读取 `session.state`。

| 状态 | 输出行为 |
| --- | --- |
| `Background` | Activity 暂停时释放设备和焦点，恢复时重新申请 |
| `Waiting` | 系统延迟授权或暂时抢占，包括允许降低音量的请求。保留队列，重新获焦后继续 |
| `Focused` | 允许播放，设备在工作线程启动。手动暂停的流或音效仍保持暂停 |
| `Inactive` | 永久失焦、系统拒绝或主动放弃。下一次进入前台也不会抢回焦点，等用户明确要求播放 |
| `Destroyed` | Activity 已销毁或输出已关闭，需要新建会话 |

这是前台播放接口。目标 API 35 及以上的应用申请焦点时，Android 要求应用位于顶层或正在运行前台服务。参见 [Android 音频焦点](https://developer.android.com/media/optimize/audio-focus)和 [Android 15 的限制](https://developer.android.com/about/versions/15/behavior-changes-15#request-audio-focus)。

设备打开或切换失败时，设备操作或状态查询会抛出 `AudioException`，应关闭会话。

在主线程上用 `tryWrite`，需要等待空间的 `write` 和需要等待消费的 `drain` 会抛出 `AudioException`。可把持续写入放到工作线程。暂停时未消费的帧保留，关闭流或输出会唤醒等待者。

[可运行的 Activity 示例](../../examples/android-audio)包含宿主、Scoop 入口和静音测试。准备 SDK 36、Build Tools 36.0.0、NDK、JDK 与 `aarch64-linux-android` 目标，在仓库根目录运行下列命令。将串号替换成 `adb devices` 中的目标设备。

```sh
bash examples/android-audio/run.sh build
ANDROID_SERIAL=emulator-5554 bash examples/android-audio/run.sh test
```

## 使用约定

WAV 在控制线程预载，重复 play 创建独立播放游标。播放保留实际样本，临时 clip 可在开始后关闭；使用普通输出时用 `AudioOutput.open().use` 包住完整播放时段。返回的 AudioPlayback 可单独暂停、恢复或停止。

PCM 使用 48 kHz float32 双声道交错格式，一帧两个 Float。write 有背压且可能短写，tryWrite 立即返回接受量；返回后可复用提交的块。设备临时缺帧只为该声部补静音。

consumedFrames 表示混音器已取走的帧，不等于设备已出声。`AudioStream.pause()` / `resume()` 在输出的创建线程上暂停或恢复该流，保留已排队 PCM 和消费位置，其他声部继续混音。暂停时仍可写入空余容量，等待消费的操作在恢复或关闭后继续。drain 等待当前队列被消费，之后仍可继续使用流。控制线程关闭流会唤醒等待写入或 drain 的生产者。

## 示例与参考

- [音频规范](../../docs/specs/SCOOP-AUDIO-SPEC.md)
- [双人坦克示例](examples/battle-city/Cone.toml)
- [音乐生产者](examples/battle-city/src/music.scoop)
