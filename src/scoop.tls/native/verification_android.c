#include "system.h"
#include <jni.h>
#include <limits.h>
#include <stdbool.h>

static _Atomic(JavaVM *) android_vm;

void scoop_tls_android_set_vm(JavaVM *vm) { atomic_store(&android_vm, vm); }

ScoopTlsStep scoop_tls_system_load(ScoopTlsContext *context) {
  (void)context;
  // The Android trust manager selects the network security policy per peer.
  return (ScoopTlsStep){0};
}

// All temporary references belong to the verification thread's local frame.
// Do not issue any further ordinary JNI calls when Java has raised an
// exception.
#define GET_REF(type, name, expr)                                              \
  type name = (expr);                                                          \
  if ((*env)->ExceptionCheck(env) || !(name))                                  \
  return NULL

static jobject trust_manager(JNIEnv *env) {
  GET_REF(jclass, factory,
          (*env)->FindClass(env, "javax/net/ssl/TrustManagerFactory"));
  GET_REF(jmethodID, algorithm,
          (*env)->GetStaticMethodID(env, factory, "getDefaultAlgorithm",
                                    "()Ljava/lang/String;"));
  GET_REF(jstring, name,
          (*env)->CallStaticObjectMethod(env, factory, algorithm));
  GET_REF(jmethodID, instance,
          (*env)->GetStaticMethodID(
              env, factory, "getInstance",
              "(Ljava/lang/String;)Ljavax/net/ssl/TrustManagerFactory;"));
  GET_REF(jobject, provider,
          (*env)->CallStaticObjectMethod(env, factory, instance, name));
  GET_REF(
      jmethodID, init,
      (*env)->GetMethodID(env, factory, "init", "(Ljava/security/KeyStore;)V"));
  (*env)->CallVoidMethod(env, provider, init, (jobject)NULL);
  if ((*env)->ExceptionCheck(env))
    return NULL;
  GET_REF(jmethodID, managers,
          (*env)->GetMethodID(env, factory, "getTrustManagers",
                              "()[Ljavax/net/ssl/TrustManager;"));
  GET_REF(jobjectArray, array,
          (*env)->CallObjectMethod(env, provider, managers));
  GET_REF(jclass, x509,
          (*env)->FindClass(env, "javax/net/ssl/X509TrustManager"));
  jsize size = (*env)->GetArrayLength(env, array);
  for (jsize index = 0; index < size; ++index) {
    GET_REF(jobject, item, (*env)->GetObjectArrayElement(env, array, index));
    if ((*env)->IsInstanceOf(env, item, x509))
      return item;
    (*env)->DeleteLocalRef(env, item);
  }
  return NULL;
}

static jobject parse_certificate(JNIEnv *env, jobject factory, jmethodID parse,
                                 jclass stream, jmethodID init,
                                 X509 *certificate) {
  unsigned char *der = NULL;
  int length = i2d_X509(certificate, &der);
  if (length <= 0)
    return NULL;
  jbyteArray bytes = (*env)->NewByteArray(env, length);
  if (bytes)
    (*env)->SetByteArrayRegion(env, bytes, 0, length, (const jbyte *)der);
  OPENSSL_free(der);
  if (!bytes || (*env)->ExceptionCheck(env))
    return NULL;
  GET_REF(jobject, input, (*env)->NewObject(env, stream, init, bytes));
  GET_REF(jobject, result,
          (*env)->CallObjectMethod(env, factory, parse, input));
  (*env)->DeleteLocalRef(env, input);
  (*env)->DeleteLocalRef(env, bytes);
  return result;
}

static jobjectArray peer_chain(JNIEnv *env, ScoopTlsVerification *work) {
  GET_REF(jclass, type,
          (*env)->FindClass(env, "java/security/cert/CertificateFactory"));
  GET_REF(jmethodID, instance,
          (*env)->GetStaticMethodID(
              env, type, "getInstance",
              "(Ljava/lang/String;)Ljava/security/cert/CertificateFactory;"));
  GET_REF(jstring, format, (*env)->NewStringUTF(env, "X.509"));
  GET_REF(jobject, factory,
          (*env)->CallStaticObjectMethod(env, type, instance, format));
  GET_REF(jmethodID, parse,
          (*env)->GetMethodID(
              env, type, "generateCertificate",
              "(Ljava/io/InputStream;)Ljava/security/cert/Certificate;"));
  GET_REF(jclass, stream,
          (*env)->FindClass(env, "java/io/ByteArrayInputStream"));
  GET_REF(jmethodID, init, (*env)->GetMethodID(env, stream, "<init>", "([B)V"));
  GET_REF(jclass, x509,
          (*env)->FindClass(env, "java/security/cert/X509Certificate"));
  int count = sk_X509_num(work->chain);
  if (count < 0 || count == INT_MAX)
    return NULL;
  int size = 1;
  for (int i = 0; i < count; ++i)
    if (X509_cmp(sk_X509_value(work->chain, i), work->leaf))
      ++size;
  GET_REF(jobjectArray, result, (*env)->NewObjectArray(env, size, x509, NULL));
  for (int i = -1, j = 0; i < count; ++i) {
    X509 *cert = i < 0 ? work->leaf : sk_X509_value(work->chain, i);
    if (i >= 0 && !X509_cmp(cert, work->leaf))
      continue;
    GET_REF(jobject, value,
            parse_certificate(env, factory, parse, stream, init, cert));
    (*env)->SetObjectArrayElement(env, result, j++, value);
    (*env)->DeleteLocalRef(env, value);
    if ((*env)->ExceptionCheck(env))
      return NULL;
  }
  return result;
}

static jobject check_trust(JNIEnv *env, ScoopTlsVerification *work,
                           const char *name) {
  GET_REF(jobject, manager, trust_manager(env));
  GET_REF(
      jclass, extension,
      (*env)->FindClass(env, "android/net/http/X509TrustManagerExtensions"));
  GET_REF(jmethodID, init,
          (*env)->GetMethodID(env, extension, "<init>",
                              "(Ljavax/net/ssl/X509TrustManager;)V"));
  GET_REF(jobject, trust, (*env)->NewObject(env, extension, init, manager));
  GET_REF(
      jmethodID, check,
      (*env)->GetMethodID(env, extension, "checkServerTrusted",
                          "([Ljava/security/cert/X509Certificate;Ljava/lang/"
                          "String;Ljava/lang/String;)Ljava/util/List;"));
  GET_REF(jobjectArray, chain, peer_chain(env, work));
  GET_REF(jobject, leaf, (*env)->GetObjectArrayElement(env, chain, 0));
  GET_REF(jclass, cert_class,
          (*env)->FindClass(env, "java/security/cert/Certificate"));
  GET_REF(jmethodID, get_key,
          (*env)->GetMethodID(env, cert_class, "getPublicKey",
                              "()Ljava/security/PublicKey;"));
  GET_REF(jobject, key, (*env)->CallObjectMethod(env, leaf, get_key));
  GET_REF(jclass, key_class, (*env)->FindClass(env, "java/security/Key"));
  GET_REF(jmethodID, get_algorithm,
          (*env)->GetMethodID(env, key_class, "getAlgorithm",
                              "()Ljava/lang/String;"));
  GET_REF(jstring, algorithm,
          (*env)->CallObjectMethod(env, key, get_algorithm));
  // Peer names are already DNS A-labels or numeric IP addresses.
  GET_REF(jstring, host, (*env)->NewStringUTF(env, name));
  GET_REF(jobject, verified,
          (*env)->CallObjectMethod(env, trust, check, chain, algorithm, host));
  return verified;
}
#undef GET_REF

static ScoopTlsStep failed(int code, const char *reason) {
  ERR_clear_error();
  return scoop_tls_work_failure(-3, 0, code, reason);
}

static ScoopTlsStep verify_peer(JavaVM *vm, ScoopTlsVerification *work,
                                const char *name) {
  JNIEnv *env = NULL;
  jint status = (*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6);
  bool detached = status == JNI_EDETACHED;
  if (detached)
    status = (*vm)->AttachCurrentThread(vm, &env, NULL);
  if (status != JNI_OK)
    return failed(X509_V_ERR_INVALID_CALL,
                  "Cannot attach Android TLS verifier");
  bool ok = false;
  if (!(*env)->ExceptionCheck(env)) {
    if ((*env)->PushLocalFrame(env, 48) == JNI_OK) {
      ok = check_trust(env, work, name) != NULL;
      (*env)->PopLocalFrame(env, NULL);
    }
    if ((*env)->ExceptionCheck(env))
      (*env)->ExceptionClear(env);
  }
  if (detached)
    (*vm)->DetachCurrentThread(vm);
  if (!ok)
    return failed(X509_V_ERR_APPLICATION_VERIFICATION,
                  "Android system trust verification failed");
  return (ScoopTlsStep){0};
}

ScoopTlsStep scoop_tls_verify_platform(ScoopTlsVerification *work) {
  JavaVM *vm = atomic_load(&android_vm);
  if (!vm)
    return failed(X509_V_ERR_INVALID_CALL,
                  "Android system trust requires installAndroidSystemTrust");
  const char *dns = X509_VERIFY_PARAM_get0_host(work->parameters, 0);
  char *ip = dns ? NULL : X509_VERIFY_PARAM_get1_ip_asc(work->parameters);
  ScoopTlsStep result;
  if (!dns && !ip)
    result =
        failed(X509_V_ERR_INVALID_CALL, "Missing Android TLS peer identity");
  else if (dns &&
           X509_check_host(work->leaf, dns, 0,
                           X509_VERIFY_PARAM_get_hostflags(work->parameters),
                           NULL) != 1)
    result = failed(X509_V_ERR_HOSTNAME_MISMATCH,
                    "Android TLS peer name does not match");
  else if (ip && X509_check_ip_asc(work->leaf, ip, 0) != 1)
    result = failed(X509_V_ERR_IP_ADDRESS_MISMATCH,
                    "Android TLS peer IP SAN does not match");
  else
    result = verify_peer(vm, work, dns ? dns : ip);
  OPENSSL_free(ip);
  return result;
}
