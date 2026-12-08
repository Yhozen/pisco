/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * pisco-android: one process with ART, the image's framework, and an app; no system_server, no binder driver.
 *
 *   pisco-android [VM options: -X..., -D..., -verbose:...] MAIN.CLASS [args...]
 *
 * What it does, in order:
 *   1. drops root (PISCO_UID, default 10100) when started as root;
 *   2. makes an android::AndroidRuntime object (its constructor initialises Skia and sets gCurRuntime), creates
 *      the VM through libnativehelper as app_process does, and sets AndroidRuntime::mJavaVM so native threads
 *      can attach;
 *   3. AndroidRuntime::startReg: the framework's JNI natives, as in any app process;
 *   4. replaces the natives that would open /dev/binder (android.os.Binder's calling identity and the like),
 *      and registers pisco.android.Host's natives (the host interface, pisco_host.h);
 *   5. calls MAIN.CLASS.main(args).
 * Platform C++ is reached by dlsym only, with signatures free of std types (the NDK's libc++ is std::__ndk1, the
 * platform's std::__1).
 */
#include <android/bitmap.h>
#include <dlfcn.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <unistd.h>

#include "pisco_host.h"
void pisco_media_register(JNIEnv* env);

static void die(const char* what) {
  fprintf(stderr, "pisco-android: %s: %s\n", what, dlerror());
  exit(1);
}

static void* sym(void* lib, const char* name) {
  void* p = dlsym(lib, name);
  if (!p) die(name);
  return p;
}

/* ---- android.os.Binder without a driver: this process is the only caller there is. ---- */

static int32_t strict_policy;
static int32_t work_source_uid = -1;

/* @CriticalNative: no JNIEnv, no jclass. */
static jint b_getCallingPid(void) { return getpid(); }
static jint b_getCallingUid(void) { return getuid(); }
static jboolean b_isDirectlyHandlingTransaction(void) { return JNI_FALSE; }
static jlong b_clearCallingIdentity(void) { return ((jlong)getuid() << 32) | (uint32_t)getpid(); }
static void b_restoreCallingIdentity(jlong t) { (void)t; }
static void b_setThreadStrictModePolicy(jint p) { strict_policy = p; }
static jint b_getThreadStrictModePolicy(void) { return strict_policy; }
static jlong b_setCallingWorkSourceUid(jint u) {
  jlong old = work_source_uid;
  work_source_uid = u;
  return old;
}
static jint b_getCallingWorkSourceUid(void) { return work_source_uid; }
static jlong b_clearCallingWorkSource(void) { return b_setCallingWorkSourceUid(-1); }
static void b_restoreCallingWorkSource(jlong t) { work_source_uid = (jint)t; }
/* Regular natives. */
static void b_nop_obj(JNIEnv* e, jobject o) {
  (void)e;
  (void)o;
}
static void b_nop_static(JNIEnv* e, jclass c) {
  (void)e;
  (void)c;
}

static const JNINativeMethod binder_methods[] = {
    {"getCallingPid", "()I", (void*)b_getCallingPid},
    {"getCallingUid", "()I", (void*)b_getCallingUid},
    {"isDirectlyHandlingTransaction", "()Z", (void*)b_isDirectlyHandlingTransaction},
    {"clearCallingIdentity", "()J", (void*)b_clearCallingIdentity},
    {"restoreCallingIdentity", "(J)V", (void*)b_restoreCallingIdentity},
    {"setThreadStrictModePolicy", "(I)V", (void*)b_setThreadStrictModePolicy},
    {"getThreadStrictModePolicy", "()I", (void*)b_getThreadStrictModePolicy},
    {"setCallingWorkSourceUid", "(I)J", (void*)b_setCallingWorkSourceUid},
    {"getCallingWorkSourceUid", "()I", (void*)b_getCallingWorkSourceUid},
    {"clearCallingWorkSource", "()J", (void*)b_clearCallingWorkSource},
    {"restoreCallingWorkSource", "(J)V", (void*)b_restoreCallingWorkSource},
    {"markVintfStability", "()V", (void*)b_nop_obj},
    {"forceDowngradeToSystemStability", "()V", (void*)b_nop_obj},
    {"flushPendingCommands", "()V", (void*)b_nop_static},
    {"blockUntilThreadAvailable", "()V", (void*)b_nop_static},
};

/* ---- No SurfaceFlinger: a session with no client behind it; transactions are never sent. ---- */

static jlong ss_create(JNIEnv* e, jclass c) {
  (void)e;
  (void)c;
  return 0;
}
static void ss_destroy(JNIEnv* e, jclass c, jlong p) {
  (void)e;
  (void)c;
  (void)p;
}
static void sc_apply(JNIEnv* e, jclass c, jlong t, jboolean sync) {
  (void)e;
  (void)c;
  (void)t;
  (void)sync;
}

static const JNINativeMethod surface_session_methods[] = {
    {"nativeCreate", "()J", (void*)ss_create},
    {"nativeDestroy", "(J)V", (void*)ss_destroy},
};
static const JNINativeMethod surface_control_methods[] = {
    {"nativeApplyTransaction", "(JZ)V", (void*)sc_apply},
};

/* ---- pisco.android.Host: the host interface for Java. ---- */

static jint h_init(JNIEnv* e, jclass c) {
  (void)e;
  (void)c;
  return pisco_host_init();
}

static jintArray h_screen(JNIEnv* e, jclass c) {
  (void)c;
  jint v[3];
  pisco_host_screen(&v[0], &v[1], &v[2]);
  jintArray a = (*e)->NewIntArray(e, 3);
  (*e)->SetIntArrayRegion(e, a, 0, 3, v);
  return a;
}

static void h_present(JNIEnv* e, jclass c, jobject bitmap) {
  (void)c;
  AndroidBitmapInfo info;
  void* px;
  if (AndroidBitmap_getInfo(e, bitmap, &info) != 0 || info.format != ANDROID_BITMAP_FORMAT_RGBA_8888) return;
  if (AndroidBitmap_lockPixels(e, bitmap, &px) != 0) return;
  pisco_host_present(px, info.width, info.height, info.stride);
  AndroidBitmap_unlockPixels(e, bitmap);
}

/* Returns null, or an event: ints {type, action, keycode, meta}, floats in xy {x, y}; text as the String. */
static jstring h_poll(JNIEnv* e, jclass c, jintArray ints, jfloatArray xy) {
  (void)c;
  struct pisco_event ev;
  if (!pisco_host_poll(&ev)) return NULL;
  jint iv[4] = {ev.type, ev.action, ev.keycode, ev.meta};
  jfloat fv[2] = {ev.x, ev.y};
  (*e)->SetIntArrayRegion(e, ints, 0, 4, iv);
  (*e)->SetFloatArrayRegion(e, xy, 0, 2, fv);
  ev.text[sizeof ev.text - 1] = 0;
  return (*e)->NewStringUTF(e, ev.text);
}

static jint h_eventFd(JNIEnv* e, jclass c) {
  (void)e;
  (void)c;
  return pisco_host_event_fd();
}

static void h_log(JNIEnv* e, jclass c, jint prio, jstring tag, jstring msg) {
  (void)c;
  const char* t = (*e)->GetStringUTFChars(e, tag, NULL);
  const char* m = (*e)->GetStringUTFChars(e, msg, NULL);
  pisco_host_log(prio, t, m);
  (*e)->ReleaseStringUTFChars(e, tag, t);
  (*e)->ReleaseStringUTFChars(e, msg, m);
}

static jlong h_timeNs(JNIEnv* e, jclass c) {
  (void)e;
  (void)c;
  return pisco_host_time_ns();
}

static const JNINativeMethod host_methods[] = {
    {"init", "()I", (void*)h_init},
    {"screen", "()[I", (void*)h_screen},
    {"present", "(Landroid/graphics/Bitmap;)V", (void*)h_present},
    {"poll", "([I[F)Ljava/lang/String;", (void*)h_poll},
    {"eventFd", "()I", (void*)h_eventFd},
    {"log", "(ILjava/lang/String;Ljava/lang/String;)V", (void*)h_log},
    {"timeNs", "()J", (void*)h_timeNs},
};

static void reg(JNIEnv* env, const char* cls, const JNINativeMethod* m, int n) {
  jclass c = (*env)->FindClass(env, cls);
  if (!c || (*env)->RegisterNatives(env, c, m, n) != 0) {
    (*env)->ExceptionDescribe(env);
    fprintf(stderr, "pisco-android: cannot register natives of %s\n", cls);
    exit(1);
  }
  (*env)->DeleteLocalRef(env, c);
}

static void noop_virtual(void* self) { (void)self; }

int main(int argc, char** argv) {
  /* 1. Not root: an app has its own uid. Zygote's limits first: threads may raise their priority (RLIMIT_NICE). */
  if (getuid() == 0) {
    struct rlimit nice = {40, 40};
    setrlimit(RLIMIT_NICE, &nice);
    const char* u = getenv("PISCO_UID");
    int uid = u ? atoi(u) : 10100;
    if (uid != 0 && (setgid(uid) != 0 || setuid(uid) != 0)) {
      perror("pisco-android: setuid");
      return 1;
    }
  }

  JavaVMOption opts[64];
  int nopt = 0, i = 1, have_jit = 0;
  for (; i < argc && nopt < 60; i++) {
    const char* a = argv[i];
    if (strncmp(a, "-X", 2) && strncmp(a, "-D", 2) && strncmp(a, "-verbose", 8)) break;
    if (!strncmp(a, "-Xusejit", 8) || !strcmp(a, "-Xint")) have_jit = 1;
    opts[nopt++].optionString = (char*)a;
  }
  if (i >= argc) {
    fprintf(stderr, "usage: pisco-android [VM options] MAIN.CLASS [args...]\n");
    return 2;
  }
  const char* main_class = argv[i++];
  if (!have_jit) opts[nopt++].optionString = "-Xusejit:false";
  opts[nopt++].optionString = "-Xhidden-api-policy:disabled";
  for (int k = 0; k < nopt; k++) opts[k].extraInfo = NULL;

  /* 2. The runtime object and the VM. */
  void* rt = dlopen("libandroid_runtime.so", RTLD_NOW | RTLD_GLOBAL);
  if (!rt) die("dlopen libandroid_runtime.so");
  void* nh = dlopen("libnativehelper.so", RTLD_NOW | RTLD_GLOBAL);
  if (!nh) die("dlopen libnativehelper.so");

  /* AndroidRuntime(char* argBlockStart, size_t argBlockLength): a few dozen bytes; give it plenty. */
  void** runtime = calloc(1, 4096);
  void (*ctor)(void*, char*, size_t) = sym(rt, "_ZN7android14AndroidRuntimeC2EPcm");
  ctor(runtime, argv[0], strlen(argv[0]));
  /* The base class's vtable has pure virtual slots (onStarted, onZygoteInit): point them at a no-op. */
  {
    void** vt = runtime[0];
    void* pure = dlsym(RTLD_DEFAULT, "__cxa_pure_virtual");
    static void* copy[16];
    for (int k = 0; k < 16; k++) copy[k] = (pure && vt[k] == pure) ? (void*)noop_virtual : vt[k];
    runtime[0] = copy;
  }

  /* libnativehelper finds libart (persist.sys.dalvik.vm.lib.2) as dalvikvm and app_process have it do. */
  void* (*inv_create)(void) = sym(nh, "JniInvocationCreate");
  int (*inv_init)(void*, const char*) = sym(nh, "JniInvocationInit");
  if (!inv_init(inv_create(), NULL)) {
    fprintf(stderr, "pisco-android: JniInvocationInit failed\n");
    return 1;
  }
  jint (*create_vm)(JavaVM**, JNIEnv**, void*) = sym(nh, "JNI_CreateJavaVM");
  JavaVMInitArgs args = {JNI_VERSION_1_6, nopt, opts, JNI_FALSE};
  JavaVM* vm;
  JNIEnv* env;
  if (create_vm(&vm, &env, &args) != JNI_OK) {
    fprintf(stderr, "pisco-android: JNI_CreateJavaVM failed\n");
    return 1;
  }
  *(JavaVM**)sym(rt, "_ZN7android14AndroidRuntime7mJavaVME") = vm;

  /* 3. The framework's natives. */
  int (*start_reg)(JNIEnv*) = sym(rt, "_ZN7android14AndroidRuntime8startRegEP7_JNIEnv");
  if (start_reg(env) < 0) {
    fprintf(stderr, "pisco-android: startReg failed\n");
    return 1;
  }

  /* 4. Ours. */
  reg(env, "android/os/Binder", binder_methods, sizeof binder_methods / sizeof *binder_methods);
  reg(env, "android/view/SurfaceSession", surface_session_methods, 2);
  reg(env, "android/view/SurfaceControl", surface_control_methods, 1);
  if (pisco_host_init() < 0) {
    fprintf(stderr, "pisco-android: host unusable\n");
    return 1;
  }
  char cls[256];
  snprintf(cls, sizeof cls, "%s", main_class);
  for (char* p = cls; *p; p++)
    if (*p == '.') *p = '/';
  jclass mc = (*env)->FindClass(env, cls);
  if (!mc) {
    (*env)->ExceptionDescribe(env);
    return 1;
  }
  jclass hc = (*env)->FindClass(env, "pisco/android/Host");
  if (hc) {
    (*env)->RegisterNatives(env, hc, host_methods, sizeof host_methods / sizeof *host_methods);
  } else {
    (*env)->ExceptionClear(env);
  }
  pisco_media_register(env);   /* MediaCodec, MediaCodecList, AudioTrack: ours (media.c) */

  /* 5. main(String[]). */
  jclass sc = (*env)->FindClass(env, "java/lang/String");
  jobjectArray jargs = (*env)->NewObjectArray(env, argc - i, sc, NULL);
  for (int k = i; k < argc; k++) (*env)->SetObjectArrayElement(env, jargs, k - i, (*env)->NewStringUTF(env, argv[k]));
  jmethodID mm = (*env)->GetStaticMethodID(env, mc, "main", "([Ljava/lang/String;)V");
  if (!mm) {
    (*env)->ExceptionDescribe(env);
    return 1;
  }
  (*env)->CallStaticVoidMethod(env, mc, mm, jargs);
  int status = 0;
  if ((*env)->ExceptionCheck(env)) {
    (*env)->ExceptionDescribe(env);
    status = 1;
  }
  (*vm)->DetachCurrentThread(vm);
  (*vm)->DestroyJavaVM(vm);
  return status;
}
