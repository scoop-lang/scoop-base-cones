# scoop.jni

Scoop 通过 JNI 1.6 访问桌面 Java 虚拟机和 Android ART。支持 macOS、Linux、Windows 的 64 位目标和 Android ARM64 API 30 起。将 `scoop:scoop.jni:0.1.0` 加入应用的依赖。桌面端随库附带 [AOSP JNI 声明及许可](vendor/README.md)，Android 使用随目标分发的 NDK 头。编译库不要求安装 JDK，运行示例需要 JDK。

## 接口约定

- 宿主加载 native-app，在普通 JNI 方法中调用 `scoop_app_init`。通过 `foreignCallback` 把当前方法的 `JNIEnv *`、对象引用交给 Scoop，返回值在同一次 JNI 调用中交还给 Java。进入 native 方法时 JVM 已附着线程。
- 在 `@Unsafe` 中使用 `JniEnv(rawEnv)`。原始指针、对象、类与方法 ID 由宿主或 JVM 提供，调用者保证它们有效且参数、返回类型和方法签名一致。对象空值以 `Ptr<Unit>?` 表达。类名用斜线分隔。查找类、方法和描述符使用 ASCII，其余 Java 文本用 UTF-16。
- `env.string(jstring)` 严格解码，未配对的代理项引发 `CharacterCodingException`。需要原样保留时用 `env.utf16` 和 `env.newString(units)`。字符串与字节数组使用显式长度，支持零长度数组、内嵌 NUL 和补充平面字符。读写均复制内容。
- 大部分操作遇到 Java 异常会抛出 `JniException` 并保持原异常 pending。Scoop 必须在跨语言返回前捕获异常。此时只能做 JNI 允许的清理，或用 `exceptionOccurred()` 保存局部引用，再 `exceptionClear()` 处理。直接返回到 Java 时保留 pending，Java 会收到原异常。
- `JniEnv` 和局部引用只在当前线程和局部帧中有效。及时用 `deleteLocalRef` 释放临时对象。跨线程只传 `JavaVM` 和 `newGlobalRef` 产生的全局引用，用毕显式 `deleteGlobalRef`。由 Scoop 创建的线程先调用 `vm.getEnv()`，未附着时用 `attachCurrentThread()` 并在退出前配对 `detachCurrentThread()`。不得分离原先由 Java 附着的线程。
- 方法调用采用 `Call…MethodA`。按描述符顺序构造 `Array<JniValue>`，在调用完成前保持其中引用有效。注册 Java 的 native 方法由宿主 JNI 桥完成。

参考 [JNI 函数表](https://docs.oracle.com/en/java/javase/25/docs/specs/jni/functions.html)、[JVM 线程附着](https://docs.oracle.com/en/java/javase/25/docs/specs/jni/invocation.html)和 [Android JNI 指南](https://developer.android.com/ndk/guides/jni-tips)。

## 运行

在仓库根目录用 JDK 17 或更新版本执行 `bash examples/jni/run.sh`。macOS 与 Linux 示例载入两个共享库。Android 另需已安装的 Scoop ARM64 目标、SDK 36、Build Tools 36.0.0、NDK 和已连接的设备。设置 `ANDROID_HOME` 和 `ANDROID_NDK_HOME` 后执行 `bash examples/jni/run.sh android`。同时连接多台设备时设置 `ANDROID_SERIAL`。

[示例](../../examples/jni/src/app.scoop)通过同一份 `JniProbe.java` 在 JVM 或 ART 启动 Scoop，验证跨线程调用、Java 异常回传、空字符串、含 NUL 及补充平面字符的字符串、未配对的代理项、构造器调用和字节数组。成功时显示 `Scoop JNI passed`。每次进入 JNI 时都要检查 Java 空引用，所有 Scoop 异常在返回 Java 之前处理完毕。
