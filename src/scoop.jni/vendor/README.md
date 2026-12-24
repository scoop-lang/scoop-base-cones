# JNI C declarations

`jni.h` is the unmodified [Android Open Source Project JNI header](https://android.googlesource.com/platform/libnativehelper/+/refs/heads/main/include_jni/jni.h) from Android NDK r30 (30.0.16248370), under the [Apache License 2.0](LICENSE). This private copy allows desktop builds to use the standard JNI 1.6 C interface table without requiring a JDK installation or linking libjvm. Android builds include their own sysroot header.
