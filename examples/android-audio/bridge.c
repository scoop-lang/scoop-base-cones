#include "scoop_app.h"
#include <jni.h>

static struct {
  jstring (*invoke)(JNIEnv *, jobject, jstring, void *);
  void *context;
} app;

JNIEXPORT jstring JNICALL Java_org_scooplang_audioprobe_AudioProbe_invoke(
    JNIEnv *env, jclass type, jobject activity, jstring operation) {
  (void)type;
  if (!app.invoke) {
    const int host = 0;
    ScoopAppError error = {0};
    if (scoop_app_init(&host, &app, &error) != SCOOP_APP_INIT_OK) {
      jclass failure =
          (*env)->FindClass(env, "java/lang/IllegalStateException");
      if (failure)
        (*env)->ThrowNew(env, failure, "Cannot initialize Scoop audio");
      return NULL;
    }
  }
  return app.invoke(env, activity, operation, app.context);
}
