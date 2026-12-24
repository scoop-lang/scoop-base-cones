#include "scoop_app.h"
#include <jni.h>

static struct {
  jstring (*invoke)(JNIEnv *, jclass, jstring, jbyteArray, void *);
  void *context;
} app;

JNIEXPORT void JNICALL Java_JniProbe_start(JNIEnv *env, jclass type) {
  (void)type;
  const int host = 0;
  ScoopAppError error = {0};
  if (scoop_app_init(&host, &app, &error) != SCOOP_APP_INIT_OK) {
    jclass failure = (*env)->FindClass(env, "java/lang/IllegalStateException");
    if (failure)
      (*env)->ThrowNew(env, failure, "Cannot start Scoop");
  }
}

JNIEXPORT jstring JNICALL Java_JniProbe_roundTrip(JNIEnv *env, jclass type,
                                                  jstring input,
                                                  jbyteArray data) {
  if (!input || !data || !app.invoke)
    return NULL;
  return app.invoke(env, type, input, data, app.context);
}
