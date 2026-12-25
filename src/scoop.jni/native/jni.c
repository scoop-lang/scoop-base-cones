#ifdef __ANDROID__
#include <jni.h>
#else
#include "../vendor/jni.h"
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// JniValue stores one JNI union slot in a 64-bit little-endian word.
_Static_assert(sizeof(jvalue) == sizeof(uint64_t), "JNI argument size");
_Static_assert(_Alignof(jvalue) == _Alignof(uint64_t),
               "JNI argument alignment");
_Static_assert(sizeof(jobject) == sizeof(uint64_t), "JNI reference size");

int32_t scoop_jni_version(JNIEnv *env) { return (*env)->GetVersion(env); }

JavaVM *scoop_jni_vm(JNIEnv *env) {
  JavaVM *vm = NULL;
  return (*env)->GetJavaVM(env, &vm) == JNI_OK ? vm : NULL;
}

int32_t scoop_jni_get_env(JavaVM *vm, JNIEnv **out) {
  return (*vm)->GetEnv(vm, (void **)out, JNI_VERSION_1_6);
}

JNIEnv *scoop_jni_attach(JavaVM *vm) {
  JNIEnv *env = NULL;
  return (*vm)->AttachCurrentThread(vm, &env, NULL) == JNI_OK ? env : NULL;
}

int32_t scoop_jni_detach(JavaVM *vm) { return (*vm)->DetachCurrentThread(vm); }

bool scoop_jni_exception_check(JNIEnv *env) {
  return (*env)->ExceptionCheck(env);
}
jthrowable scoop_jni_exception_occurred(JNIEnv *env) {
  return (*env)->ExceptionOccurred(env);
}
void scoop_jni_exception_clear(JNIEnv *env) { (*env)->ExceptionClear(env); }
int32_t scoop_jni_throw(JNIEnv *env, jthrowable error) {
  return (*env)->Throw(env, error);
}

jobject scoop_jni_global(JNIEnv *env, jobject object) {
  return (*env)->NewGlobalRef(env, object);
}
void scoop_jni_delete_global(JNIEnv *env, jobject object) {
  (*env)->DeleteGlobalRef(env, object);
}
void scoop_jni_delete_local(JNIEnv *env, jobject object) {
  (*env)->DeleteLocalRef(env, object);
}
bool scoop_jni_same(JNIEnv *env, jobject a, jobject b) {
  return (*env)->IsSameObject(env, a, b);
}

jstring scoop_jni_new_string(JNIEnv *env, const jchar *units, int32_t length) {
  static const jchar empty;
  return (*env)->NewString(env, length ? units : &empty, length);
}
int32_t scoop_jni_string_length(JNIEnv *env, jstring string) {
  return (*env)->GetStringLength(env, string);
}
void scoop_jni_read_string(JNIEnv *env, jstring string, jchar *units,
                           int32_t length) {
  if (length)
    (*env)->GetStringRegion(env, string, 0, length, units);
}

jbyteArray scoop_jni_new_bytes(JNIEnv *env, const jbyte *data, int32_t length) {
  jbyteArray result = (*env)->NewByteArray(env, length);
  if (result && length) {
    (*env)->SetByteArrayRegion(env, result, 0, length, data);
    if ((*env)->ExceptionCheck(env)) {
      (*env)->DeleteLocalRef(env, result);
      return NULL;
    }
  }
  return result;
}
int32_t scoop_jni_array_length(JNIEnv *env, jarray array) {
  return (*env)->GetArrayLength(env, array);
}
void scoop_jni_read_bytes(JNIEnv *env, jbyteArray array, jbyte *data,
                          int32_t length) {
  if (length)
    (*env)->GetByteArrayRegion(env, array, 0, length, data);
}

jclass scoop_jni_find_class(JNIEnv *env, const char *name) {
  return (*env)->FindClass(env, name);
}
jclass scoop_jni_class(JNIEnv *env, jobject object) {
  return (*env)->GetObjectClass(env, object);
}
bool scoop_jni_is_instance(JNIEnv *env, jobject object, jclass type) {
  return (*env)->IsInstanceOf(env, object, type);
}

jmethodID scoop_jni_method(JNIEnv *env, jclass type, const char *name,
                           const char *signature, bool is_static) {
  return is_static ? (*env)->GetStaticMethodID(env, type, name, signature)
                   : (*env)->GetMethodID(env, type, name, signature);
}

jobject scoop_jni_create(JNIEnv *env, jclass type, jmethodID constructor,
                         const jvalue *args) {
  return (*env)->NewObjectA(env, type, constructor, args);
}

void scoop_jni_call_void(JNIEnv *env, jobject target, jmethodID method,
                         const jvalue *args, bool is_static) {
  if (is_static)
    (*env)->CallStaticVoidMethodA(env, target, method, args);
  else
    (*env)->CallVoidMethodA(env, target, method, args);
}

#define JNI_CALL(NAME, KIND, TYPE)                                             \
  TYPE scoop_jni_call_##NAME(JNIEnv *env, jobject target, jmethodID method,    \
                             const jvalue *args, bool is_static) {             \
    return is_static                                                           \
               ? (*env)->CallStatic##KIND##MethodA(env, target, method, args)  \
               : (*env)->Call##KIND##MethodA(env, target, method, args);       \
  }

JNI_CALL(object, Object, jobject)
JNI_CALL(boolean, Boolean, bool)
JNI_CALL(byte, Byte, jbyte)
JNI_CALL(char, Char, jchar)
JNI_CALL(short, Short, jshort)
JNI_CALL(int, Int, jint)
JNI_CALL(long, Long, jlong)
JNI_CALL(float, Float, jfloat)
JNI_CALL(double, Double, jdouble)
