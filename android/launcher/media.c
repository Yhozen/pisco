/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Android's media without its media server (docs/android.md): MediaCodec, MediaCodecList and AudioTrack's natives,
 * which reach the media and audio services through binder, are ours here. Each calls a static method of
 * pisco.android.Media (Java, in pisco.jar) with the same arguments and the object first; the codecs it offers are
 * decoded by the host (pisco_host.h's video calls). A stub libmedia_jni.so satisfies the classes' loadLibrary.
 */
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pisco_host.h"

static jclass media;   /* pisco/android/Media, a global reference */

static jmethodID m(JNIEnv* e, const char* name, const char* sig) {
  jmethodID id = (*e)->GetStaticMethodID(e, media, name, sig);
  if (!id) {
    (*e)->ExceptionDescribe(e);
    fprintf(stderr, "pisco-android: no pisco.android.Media.%s%s\n", name, sig);
    abort();
  }
  return id;
}
/* (each native: its method looked up once) */
#define M(name, sig) static jmethodID id_; if (!id_) id_ = m(e, name, sig)

/* ---- MediaCodec ---- */
#define MC "Landroid/media/MediaCodec;"
static void mc_init(JNIEnv* e, jclass c) { (void)e; (void)c; }
static void mc_setup(JNIEnv* e, jobject o, jstring name, jboolean isType, jboolean enc, jint pid, jint uid) {
  M("setup", "(" MC "Ljava/lang/String;ZZII)V"); (*e)->CallStaticVoidMethod(e, media, id_, o, name, isType, enc, pid, uid);
}
static void mc_configure(JNIEnv* e, jobject o, jobjectArray keys, jobjectArray values, jobject surface, jobject crypto, jobject descrambler, jint flags) {
  M("configure", "(" MC "[Ljava/lang/String;[Ljava/lang/Object;Landroid/view/Surface;I)V");
  (void)crypto; (void)descrambler; (*e)->CallStaticVoidMethod(e, media, id_, o, keys, values, surface, flags);
}
static void mc_start(JNIEnv* e, jobject o) { M("start", "(" MC ")V"); (*e)->CallStaticVoidMethod(e, media, id_, o); }
static void mc_stop(JNIEnv* e, jobject o) { M("stop", "(" MC ")V"); (*e)->CallStaticVoidMethod(e, media, id_, o); }
static void mc_flush(JNIEnv* e, jobject o) { M("flush", "(" MC ")V"); (*e)->CallStaticVoidMethod(e, media, id_, o); }
static void mc_release(JNIEnv* e, jobject o) { M("release", "(" MC ")V"); (*e)->CallStaticVoidMethod(e, media, id_, o); }
static void mc_reset(JNIEnv* e, jobject o) { M("stop", "(" MC ")V"); (*e)->CallStaticVoidMethod(e, media, id_, o); }
static void mc_finalize(JNIEnv* e, jobject o) { (void)e; (void)o; }
static jint mc_dequeueIn(JNIEnv* e, jobject o, jlong timeout) {
  M("dequeueInputBuffer", "(" MC "J)I"); return (*e)->CallStaticIntMethod(e, media, id_, o, timeout);
}
static void mc_queueIn(JNIEnv* e, jobject o, jint index, jint offset, jint size, jlong pts, jint flags) {
  M("queueInputBuffer", "(" MC "IIIJI)V"); (*e)->CallStaticVoidMethod(e, media, id_, o, index, offset, size, pts, flags);
}
static jint mc_dequeueOut(JNIEnv* e, jobject o, jobject info, jlong timeout) {
  M("dequeueOutputBuffer", "(" MC "Landroid/media/MediaCodec$BufferInfo;J)I"); return (*e)->CallStaticIntMethod(e, media, id_, o, info, timeout);
}
static void mc_releaseOut(JNIEnv* e, jobject o, jint index, jboolean render, jboolean updatePts, jlong timeNs) {
  M("releaseOutputBuffer", "(" MC "IZZJ)V"); (*e)->CallStaticVoidMethod(e, media, id_, o, index, render, updatePts, timeNs);
}
static jobjectArray mc_getBuffers(JNIEnv* e, jobject o, jboolean input) {
  M("getBuffers", "(" MC "Z)[Ljava/nio/ByteBuffer;"); return (*e)->CallStaticObjectMethod(e, media, id_, o, input);
}
static jobject mc_getBuffer(JNIEnv* e, jobject o, jboolean input, jint index) {
  M("getBuffer", "(" MC "ZI)Ljava/nio/ByteBuffer;"); return (*e)->CallStaticObjectMethod(e, media, id_, o, input, index);
}
static jobject mc_getFormat(JNIEnv* e, jobject o, jboolean input) {
  M("getFormat", "(" MC "Z)Ljava/util/Map;"); return (*e)->CallStaticObjectMethod(e, media, id_, o, input);
}
static jobject mc_getOutputFormat(JNIEnv* e, jobject o, jint index) {
  M("getFormat", "(" MC "Z)Ljava/util/Map;"); (void)index; return (*e)->CallStaticObjectMethod(e, media, id_, o, JNI_FALSE);
}
static jstring mc_name(JNIEnv* e, jobject o) { M("name", "(" MC ")Ljava/lang/String;"); return (*e)->CallStaticObjectMethod(e, media, id_, o); }
static jobject mc_ownInfo(JNIEnv* e, jobject o) { M("ownInfo", "(" MC ")Landroid/media/MediaCodecInfo;"); return (*e)->CallStaticObjectMethod(e, media, id_, o); }
static void mc_ignore_obj(JNIEnv* e, jobject o, jobject x) { (void)e; (void)o; (void)x; }
static void mc_ignore_int(JNIEnv* e, jobject o, jint x) { (void)e; (void)o; (void)x; }
static void mc_ignore_bool(JNIEnv* e, jobject o, jboolean x) { (void)e; (void)o; (void)x; }
static void mc_setParameters(JNIEnv* e, jobject o, jobjectArray k, jobjectArray v) { (void)e; (void)o; (void)k; (void)v; }
static void mc_signalEos(JNIEnv* e, jobject o) { (void)e; (void)o; }
static jobject mc_metrics(JNIEnv* e, jobject o) {
  (void)o; jclass c = (*e)->FindClass(e, "android/os/PersistableBundle");
  return (*e)->NewObject(e, c, (*e)->GetMethodID(e, c, "<init>", "()V"));
}

static const JNINativeMethod codec_methods[] = {
    {"native_init", "()V", (void*)mc_init},
    {"native_setup", "(Ljava/lang/String;ZZII)V", (void*)mc_setup},
    {"native_configure", "([Ljava/lang/String;[Ljava/lang/Object;Landroid/view/Surface;Landroid/media/MediaCrypto;Landroid/os/IHwBinder;I)V", (void*)mc_configure},
    {"native_start", "()V", (void*)mc_start},
    {"native_stop", "()V", (void*)mc_stop},
    {"native_flush", "()V", (void*)mc_flush},
    {"native_release", "()V", (void*)mc_release},
    {"native_reset", "()V", (void*)mc_reset},
    {"native_finalize", "()V", (void*)mc_finalize},
    {"native_dequeueInputBuffer", "(J)I", (void*)mc_dequeueIn},
    {"native_queueInputBuffer", "(IIIJI)V", (void*)mc_queueIn},
    {"native_dequeueOutputBuffer", "(Landroid/media/MediaCodec$BufferInfo;J)I", (void*)mc_dequeueOut},
    {"releaseOutputBuffer", "(IZZJ)V", (void*)mc_releaseOut},
    {"getBuffers", "(Z)[Ljava/nio/ByteBuffer;", (void*)mc_getBuffers},
    {"getBuffer", "(ZI)Ljava/nio/ByteBuffer;", (void*)mc_getBuffer},
    {"getFormatNative", "(Z)Ljava/util/Map;", (void*)mc_getFormat},
    {"getOutputFormatNative", "(I)Ljava/util/Map;", (void*)mc_getOutputFormat},
    {"getCanonicalName", "()Ljava/lang/String;", (void*)mc_name},
    {"getOwnCodecInfo", "()Landroid/media/MediaCodecInfo;", (void*)mc_ownInfo},
    {"native_setSurface", "(Landroid/view/Surface;)V", (void*)mc_ignore_obj},
    {"native_setCallback", "(Landroid/media/MediaCodec$Callback;)V", (void*)mc_ignore_obj},
    {"setVideoScalingMode", "(I)V", (void*)mc_ignore_int},
    {"native_enableOnFrameRenderedListener", "(Z)V", (void*)mc_ignore_bool},
    {"native_enableOnFirstTunnelFrameReadyListener", "(Z)V", (void*)mc_ignore_bool},
    {"setParameters", "([Ljava/lang/String;[Ljava/lang/Object;)V", (void*)mc_setParameters},
    {"signalEndOfInputStream", "()V", (void*)mc_signalEos},
    {"native_getMetrics", "()Landroid/os/PersistableBundle;", (void*)mc_metrics},
};

/* ---- MediaCodecList ---- */
static void ml_init(JNIEnv* e, jclass c) { (void)e; (void)c; }
static jint ml_count(JNIEnv* e, jclass c) { (void)c; M("codecCount", "()I"); return (*e)->CallStaticIntMethod(e, media, id_); }
static jstring ml_name(JNIEnv* e, jclass c, jint i) { (void)c; M("codecName", "(I)Ljava/lang/String;"); return (*e)->CallStaticObjectMethod(e, media, id_, i); }
static jint ml_attributes(JNIEnv* e, jclass c, jint i) { (void)e; (void)c; (void)i; return 0; }
static jobjectArray ml_types(JNIEnv* e, jclass c, jint i) { (void)c; M("codecTypes", "(I)[Ljava/lang/String;"); return (*e)->CallStaticObjectMethod(e, media, id_, i); }
static jobject ml_caps(JNIEnv* e, jclass c, jint i, jstring type) {
  (void)c; M("codecCapabilities", "(ILjava/lang/String;)Landroid/media/MediaCodecInfo$CodecCapabilities;");
  return (*e)->CallStaticObjectMethod(e, media, id_, i, type);
}
static jobject ml_global(JNIEnv* e, jclass c) {
  (void)c; jclass h = (*e)->FindClass(e, "java/util/HashMap");
  return (*e)->NewObject(e, h, (*e)->GetMethodID(e, h, "<init>", "()V"));
}
static jint ml_find(JNIEnv* e, jclass c, jstring name) { (void)c; M("findCodec", "(Ljava/lang/String;)I"); return (*e)->CallStaticIntMethod(e, media, id_, name); }

static const JNINativeMethod list_methods[] = {
    {"native_init", "()V", (void*)ml_init},
    {"native_getCodecCount", "()I", (void*)ml_count},
    {"getCodecName", "(I)Ljava/lang/String;", (void*)ml_name},
    {"getCanonicalName", "(I)Ljava/lang/String;", (void*)ml_name},
    {"getAttributes", "(I)I", (void*)ml_attributes},
    {"getSupportedTypes", "(I)[Ljava/lang/String;", (void*)ml_types},
    {"getCodecCapabilities", "(ILjava/lang/String;)Landroid/media/MediaCodecInfo$CodecCapabilities;", (void*)ml_caps},
    {"native_getGlobalSettings", "()Ljava/util/Map;", (void*)ml_global},
    {"findCodecByName", "(Ljava/lang/String;)I", (void*)ml_find},
};

/* ---- AudioTrack: a track played by the clock (frames written are taken at the track's rate; the sound itself is not
   played yet) ---- */
#define AT "Landroid/media/AudioTrack;"
static jint at_setup(JNIEnv* e, jobject o, jobject weak, jobject attrs, jintArray rate, jint chMask, jint chIndexMask, jint format,
                     jint bufBytes, jint mode, jintArray session, jlong nativeTrack, jboolean offload, jint encap, jobject tuner, jstring pkg) {
  (void)weak; (void)attrs; (void)chIndexMask; (void)nativeTrack; (void)offload; (void)encap; (void)tuner; (void)pkg; (void)mode;
  M("trackSetup", "(" AT "[IIII[I)I"); return (*e)->CallStaticIntMethod(e, media, id_, o, rate, chMask, format, bufBytes, session);
}
static void at_void(JNIEnv* e, jobject o, const char* what) {
  jmethodID id = m(e, "track", "(" AT "Ljava/lang/String;)I"); jstring s = (*e)->NewStringUTF(e, what);
  (*e)->CallStaticIntMethod(e, media, id, o, s); (*e)->DeleteLocalRef(e, s);
}
static jint at_int(JNIEnv* e, jobject o, const char* what) {
  jmethodID id = m(e, "track", "(" AT "Ljava/lang/String;)I"); jstring s = (*e)->NewStringUTF(e, what);
  jint r = (*e)->CallStaticIntMethod(e, media, id, o, s); (*e)->DeleteLocalRef(e, s); return r;
}
static void at_start(JNIEnv* e, jobject o) { at_void(e, o, "start"); }
static void at_stop(JNIEnv* e, jobject o) { at_void(e, o, "stop"); }
static void at_pause(JNIEnv* e, jobject o) { at_void(e, o, "pause"); }
static void at_flush(JNIEnv* e, jobject o) { at_void(e, o, "flush"); }
static void at_release(JNIEnv* e, jobject o) { at_void(e, o, "release"); }
static jint at_position(JNIEnv* e, jobject o) { return at_int(e, o, "position"); }
static jint at_capacity(JNIEnv* e, jobject o) { return at_int(e, o, "capacity"); }
static jint at_rate(JNIEnv* e, jobject o) { return at_int(e, o, "rate"); }
static jint at_zero(JNIEnv* e, jobject o) { (void)e; (void)o; return 0; }
static jint at_latency(JNIEnv* e, jobject o) { (void)e; (void)o; return 40; }
static jint at_int_arg(JNIEnv* e, jobject o, jint x) { (void)e; (void)o; return x; }
static jint at_zero_arg(JNIEnv* e, jobject o, jint x) { (void)e; (void)o; (void)x; return 0; }
static jint at_zero_3(JNIEnv* e, jobject o, jint a, jint b, jint c) { (void)e; (void)o; (void)a; (void)b; (void)c; return 0; }
static jint at_timestamp(JNIEnv* e, jobject o, jlongArray ts) {
  M("trackTimestamp", "(" AT "[J)I"); return (*e)->CallStaticIntMethod(e, media, id_, o, ts);
}
static jint at_write(JNIEnv* e, jobject o, jint bytes, jboolean blocking) {
  M("trackWrite", "(" AT "IZ)I"); return (*e)->CallStaticIntMethod(e, media, id_, o, bytes, blocking);
}
/* what the track took of a write, to the host's sound output (pisco_host_sound): its rate and channels first (a call
   into Java, which may not happen inside GetPrimitiveArrayCritical) */
static jlong at_format(JNIEnv* e, jobject o) { M("trackFormat", "(" AT ")J"); return (*e)->CallStaticLongMethod(e, media, id_, o); }
static void at_sound(const char* p, jint bytes, jlong f, jint fmt) {
  if (p && bytes > 0 && f) pisco_host_sound(p, bytes, (int32_t)(f & 0xFFFFFFFF), (int32_t)(f >> 32), fmt);
}
static jint at_write_array(JNIEnv* e, jobject o, jarray a, jint off_bytes, jint bytes, jint fmt, jboolean blocking) {
  jint r = at_write(e, o, bytes, blocking);
  if (r > 0) {
    jlong f = at_format(e, o);
    char* p = (*e)->GetPrimitiveArrayCritical(e, a, NULL);
    if (p) { at_sound(p + off_bytes, r, f, fmt); (*e)->ReleasePrimitiveArrayCritical(e, a, p, JNI_ABORT); }
  }
  return r;
}
static jint at_write_byte(JNIEnv* e, jobject o, jbyteArray a, jint off, jint n, jint fmt, jboolean blocking) { return at_write_array(e, o, a, off, n, fmt, blocking); }
static jint at_write_short(JNIEnv* e, jobject o, jshortArray a, jint off, jint n, jint fmt, jboolean blocking) { (void)fmt; jint r = at_write_array(e, o, a, off * 2, n * 2, 2, blocking); return r < 0 ? r : r / 2; }
static jint at_write_float(JNIEnv* e, jobject o, jfloatArray a, jint off, jint n, jint fmt, jboolean blocking) { (void)fmt; jint r = at_write_array(e, o, a, off * 4, n * 4, 4, blocking); return r < 0 ? r : r / 4; }
static jint at_write_buffer(JNIEnv* e, jobject o, jobject b, jint pos, jint n, jint fmt, jboolean blocking) {
  jint r = at_write(e, o, n, blocking);
  if (r > 0) { char* p = (*e)->GetDirectBufferAddress(e, b); if (p) at_sound(p + pos, r, at_format(e, o), fmt); }
  return r;
}
static void at_volume(JNIEnv* e, jobject o, jfloat l, jfloat r) { (void)e; (void)o; (void)l; (void)r; }
static void at_nothing(JNIEnv* e, jobject o) { (void)e; (void)o; }
static void at_nothing_int(JNIEnv* e, jobject o, jint x) { (void)e; (void)o; (void)x; }
static void at_nothing_obj(JNIEnv* e, jobject o, jobject x) { (void)e; (void)o; (void)x; }
static jint at_min_buffer(JNIEnv* e, jclass c, jint rate, jint channels, jint format) { (void)e; (void)c; (void)format; return rate / 10 * channels * 2; }
static jint at_output_rate(JNIEnv* e, jclass c, jint stream) { (void)e; (void)c; (void)stream; return 48000; }
static jobject at_params(JNIEnv* e, jobject o) {
  (void)o; jclass c = (*e)->FindClass(e, "android/media/PlaybackParams");
  return (*e)->NewObject(e, c, (*e)->GetMethodID(e, c, "<init>", "()V"));
}

static const JNINativeMethod track_methods[] = {
    {"native_setup", "(Ljava/lang/Object;Ljava/lang/Object;[IIIIII[IJZILjava/lang/Object;Ljava/lang/String;)I", (void*)at_setup},
    {"native_start", "()V", (void*)at_start},
    {"native_stop", "()V", (void*)at_stop},
    {"native_pause", "()V", (void*)at_pause},
    {"native_flush", "()V", (void*)at_flush},
    {"native_release", "()V", (void*)at_release},
    {"native_finalize", "()V", (void*)at_nothing},
    {"native_get_position", "()I", (void*)at_position},
    {"native_get_timestamp", "([J)I", (void*)at_timestamp},
    {"native_get_latency", "()I", (void*)at_latency},
    {"native_get_buffer_size_frames", "()I", (void*)at_capacity},
    {"native_get_buffer_capacity_frames", "()I", (void*)at_capacity},
    {"native_set_buffer_size_frames", "(I)I", (void*)at_int_arg},
    {"native_get_playback_rate", "()I", (void*)at_rate},
    {"native_set_playback_rate", "(I)I", (void*)at_zero_arg},
    {"native_get_playback_params", "()Landroid/media/PlaybackParams;", (void*)at_params},
    {"native_set_playback_params", "(Landroid/media/PlaybackParams;)V", (void*)at_nothing_obj},
    {"native_get_flags", "()I", (void*)at_zero},
    {"native_get_underrun_count", "()I", (void*)at_zero},
    {"native_get_marker_pos", "()I", (void*)at_zero},
    {"native_set_marker_pos", "(I)I", (void*)at_zero_arg},
    {"native_get_pos_update_period", "()I", (void*)at_zero},
    {"native_set_pos_update_period", "(I)I", (void*)at_zero_arg},
    {"native_set_position", "(I)I", (void*)at_zero_arg},
    {"native_set_loop", "(III)I", (void*)at_zero_3},
    {"native_reload_static", "()I", (void*)at_zero},
    {"native_getRoutedDeviceId", "()I", (void*)at_zero},
    {"native_getPortId", "()I", (void*)at_zero},
    {"native_enableDeviceCallback", "()V", (void*)at_nothing},
    {"native_disableDeviceCallback", "()V", (void*)at_nothing},
    {"native_setVolume", "(FF)V", (void*)at_volume},
    {"native_setPlayerIId", "(I)V", (void*)at_nothing_int},
    {"native_setLogSessionId", "(Ljava/lang/String;)V", (void*)at_nothing_obj},
    {"native_getMetrics", "()Landroid/os/PersistableBundle;", (void*)mc_metrics},
    {"native_write_byte", "([BIIIZ)I", (void*)at_write_byte},
    {"native_write_short", "([SIIIZ)I", (void*)at_write_short},
    {"native_write_float", "([FIIIZ)I", (void*)at_write_float},
    {"native_write_native_bytes", "(Ljava/nio/ByteBuffer;IIIZ)I", (void*)at_write_buffer},
    {"native_get_min_buff_size", "(III)I", (void*)at_min_buffer},
    {"native_get_output_sample_rate", "(I)I", (void*)at_output_rate},
};

/* ---- pisco.android.Host's video calls ---- */
static jint h_videoOpen(JNIEnv* e, jclass c, jstring mime, jint w, jint h) {
  (void)c; const char* s = (*e)->GetStringUTFChars(e, mime, NULL); jint id = pisco_host_video_open(s, w, h);
  (*e)->ReleaseStringUTFChars(e, mime, s); return id;
}
static void h_videoQueue(JNIEnv* e, jclass c, jint id, jobject buf, jint off, jint len, jlong pts) {
  (void)c; const char* p = (*e)->GetDirectBufferAddress(e, buf); if (p) pisco_host_video_queue(id, p + off, len, pts);
}
static jboolean h_videoFrame(JNIEnv* e, jclass c, jint id, jlong pts, jobject buf) {
  (void)c; void* p = (*e)->GetDirectBufferAddress(e, buf); return p && pisco_host_video_frame(id, pts, p) ? JNI_TRUE : JNI_FALSE;
}
static void h_videoFlush(JNIEnv* e, jclass c, jint id) { (void)e; (void)c; pisco_host_video_flush(id); }
static void h_videoClose(JNIEnv* e, jclass c, jint id) { (void)e; (void)c; pisco_host_video_close(id); }
static jint h_adecOpen(JNIEnv* e, jclass c, jint rate, jint ch, jobject csd, jint len) {
  (void)c; const char* p = csd ? (*e)->GetDirectBufferAddress(e, csd) : NULL; return pisco_host_adec_open(rate, ch, p, p ? len : 0);
}
static void h_adecQueue(JNIEnv* e, jclass c, jint id, jobject buf, jint off, jint len, jlong pts) {
  (void)c; const char* p = (*e)->GetDirectBufferAddress(e, buf); if (p) pisco_host_adec_queue(id, p + off, len, pts);
}
static jint h_adecPcm(JNIEnv* e, jclass c, jint id, jobject buf, jint cap) {
  (void)c; void* p = (*e)->GetDirectBufferAddress(e, buf); return p ? pisco_host_adec_pcm(id, p, cap) : 0;
}
static jint h_videoCodecs(JNIEnv* e, jclass c) { (void)e; (void)c; return pisco_host_video_codecs(); }
static void h_adecFlush(JNIEnv* e, jclass c, jint id) { (void)e; (void)c; pisco_host_adec_flush(id); }
static void h_adecClose(JNIEnv* e, jclass c, jint id) { (void)e; (void)c; pisco_host_adec_close(id); }

static const JNINativeMethod video_methods[] = {
    {"videoOpen", "(Ljava/lang/String;II)I", (void*)h_videoOpen},
    {"videoQueue", "(ILjava/nio/ByteBuffer;IIJ)V", (void*)h_videoQueue},
    {"videoFrame", "(IJLjava/nio/ByteBuffer;)Z", (void*)h_videoFrame},
    {"videoFlush", "(I)V", (void*)h_videoFlush},
    {"videoClose", "(I)V", (void*)h_videoClose},
    {"videoCodecs", "()I", (void*)h_videoCodecs},
    {"adecOpen", "(IILjava/nio/ByteBuffer;I)I", (void*)h_adecOpen},
    {"adecQueue", "(ILjava/nio/ByteBuffer;IIJ)V", (void*)h_adecQueue},
    {"adecPcm", "(ILjava/nio/ByteBuffer;I)I", (void*)h_adecPcm},
    {"adecFlush", "(I)V", (void*)h_adecFlush},
    {"adecClose", "(I)V", (void*)h_adecClose},
};

/* ---- EGL14 and GLES20, the little a player's "dummy surface" asks ----
 * A player with no surface from its view (ours give none: Windows.java) makes one of its own: an EGL display, a
 * pbuffer and a texture for a SurfaceTexture. Android's libEGL reaches for the graphics services (binder), so these
 * answer instead: one display, one config, objects with handle 1, texture names counted up. The SurfaceTexture and
 * its Surface are Android's (an in-process buffer queue); our codecs never render into them. */
static jobject egl_obj(JNIEnv* e, const char* cls) {
  jclass c = (*e)->FindClass(e, cls);
  jobject o = (*e)->NewObject(e, c, (*e)->GetMethodID(e, c, "<init>", "(J)V"), (jlong)1);
  (*e)->DeleteLocalRef(e, c);
  return o;
}
static jobject egl_getDisplay(JNIEnv* e, jclass c, jint id) { (void)c; (void)id; return egl_obj(e, "android/opengl/EGLDisplay"); }
static jobject egl_getDisplayL(JNIEnv* e, jclass c, jlong id) { (void)c; (void)id; return egl_obj(e, "android/opengl/EGLDisplay"); }
static void put_int(JNIEnv* e, jintArray a, jint off, jint v) { if (a) (*e)->SetIntArrayRegion(e, a, off, 1, &v); }
static jboolean egl_initialize(JNIEnv* e, jclass c, jobject d, jintArray major, jint mo, jintArray minor, jint no) {
  (void)c; (void)d; put_int(e, major, mo, 1); put_int(e, minor, no, 4); return JNI_TRUE;
}
static jboolean egl_chooseConfig(JNIEnv* e, jclass c, jobject d, jintArray attrs, jint ao, jobjectArray configs, jint co, jint size, jintArray num, jint no) {
  (void)c; (void)d; (void)attrs; (void)ao;
  int n = configs && size > 0 ? 1 : 0;
  if (n) (*e)->SetObjectArrayElement(e, configs, co, egl_obj(e, "android/opengl/EGLConfig"));
  put_int(e, num, no, configs ? n : 1);
  return JNI_TRUE;
}
static jobject egl_createContext(JNIEnv* e, jclass c, jobject d, jobject cfg, jobject share, jintArray attrs, jint o) {
  (void)c; (void)d; (void)cfg; (void)share; (void)attrs; (void)o; return egl_obj(e, "android/opengl/EGLContext");
}
static jobject egl_createPbuffer(JNIEnv* e, jclass c, jobject d, jobject cfg, jintArray attrs, jint o) {
  (void)c; (void)d; (void)cfg; (void)attrs; (void)o; return egl_obj(e, "android/opengl/EGLSurface");
}
static jboolean egl_makeCurrent(JNIEnv* e, jclass c, jobject d, jobject dr, jobject rd, jobject x) {
  (void)e; (void)c; (void)d; (void)dr; (void)rd; (void)x; return JNI_TRUE;
}
static jboolean egl_destroy(JNIEnv* e, jclass c, jobject d, jobject x) { (void)e; (void)c; (void)d; (void)x; return JNI_TRUE; }
static jboolean egl_releaseThread(JNIEnv* e, jclass c) { (void)e; (void)c; return JNI_TRUE; }
static jboolean egl_terminate(JNIEnv* e, jclass c, jobject d) { (void)e; (void)c; (void)d; return JNI_TRUE; }
static jstring egl_queryString(JNIEnv* e, jclass c, jobject d, jint name) { (void)c; (void)d; (void)name; return (*e)->NewStringUTF(e, ""); }
static jint egl_getError(JNIEnv* e, jclass c) { (void)e; (void)c; return 0x3000; /* EGL_SUCCESS */ }
static jint next_texture = 1;
static void gl_genTextures(JNIEnv* e, jclass c, jint n, jintArray a, jint o) {
  (void)c; for (jint i = 0; i < n; i++) put_int(e, a, o + i, __atomic_fetch_add(&next_texture, 1, __ATOMIC_RELAXED));
}
static void gl_deleteTextures(JNIEnv* e, jclass c, jint n, jintArray a, jint o) { (void)e; (void)c; (void)n; (void)a; (void)o; }
static void gl_bindTexture(JNIEnv* e, jclass c, jint t, jint x) { (void)e; (void)c; (void)t; (void)x; }
#define ED "Landroid/opengl/EGLDisplay;"
#define EC "Landroid/opengl/EGLConfig;"
#define EX "Landroid/opengl/EGLContext;"
#define ES "Landroid/opengl/EGLSurface;"
static const JNINativeMethod egl_methods[] = {
    {"eglGetDisplay", "(I)" ED, (void*)egl_getDisplay},
    {"eglGetDisplay", "(J)" ED, (void*)egl_getDisplayL},
    {"eglInitialize", "(" ED "[II[II)Z", (void*)egl_initialize},
    {"eglChooseConfig", "(" ED "[II[" EC "II[II)Z", (void*)egl_chooseConfig},
    {"eglCreateContext", "(" ED EC EX "[II)" EX, (void*)egl_createContext},
    {"eglCreatePbufferSurface", "(" ED EC "[II)" ES, (void*)egl_createPbuffer},
    {"eglMakeCurrent", "(" ED ES ES EX ")Z", (void*)egl_makeCurrent},
    {"eglDestroySurface", "(" ED ES ")Z", (void*)egl_destroy},
    {"eglDestroyContext", "(" ED EX ")Z", (void*)egl_destroy},
    {"eglReleaseThread", "()Z", (void*)egl_releaseThread},
    {"eglTerminate", "(" ED ")Z", (void*)egl_terminate},
    {"eglQueryString", "(" ED "I)Ljava/lang/String;", (void*)egl_queryString},
    {"eglGetError", "()I", (void*)egl_getError},
};
/* A SurfaceView whose window has no surface destroys its own, and the disconnect that goes with it asks the binder
 * IPC state of the caller (BufferQueueThreadState), which opens /dev/hwbinder: there is nothing connected to
 * disconnect here (the surfaces are SurfaceTextures no codec of ours draws into). */
static jint surface_disconnect(JNIEnv* e, jclass c, jlong s) { (void)e; (void)c; (void)s; return 0; }
static const JNINativeMethod surface_methods[] = {
    {"nativeForceScopedDisconnect", "(J)I", (void*)surface_disconnect},
};
static const JNINativeMethod gl_methods[] = {
    {"glGenTextures", "(I[II)V", (void*)gl_genTextures},
    {"glDeleteTextures", "(I[II)V", (void*)gl_deleteTextures},
    {"glBindTexture", "(II)V", (void*)gl_bindTexture},
};

static void reg(JNIEnv* e, const char* cls, const JNINativeMethod* ms, int n) {
  jclass c = (*e)->FindClass(e, cls);
  if (!c) { (*e)->ExceptionDescribe(e); fprintf(stderr, "pisco-android: no class %s\n", cls); exit(1); }
  for (int i = 0; i < n; i++)   /* one at a time: a method this Android's class does not have is left out, said once */
    if ((*e)->RegisterNatives(e, c, &ms[i], 1) != 0) { (*e)->ExceptionClear(e); fprintf(stderr, "pisco-android: %s has no native %s%s\n", cls, ms[i].name, ms[i].signature); }
  (*e)->DeleteLocalRef(e, c);
}

/* Called by the launcher once the framework's natives are registered, before the app's code runs. */
void pisco_media_register(JNIEnv* e) {
  jclass c = (*e)->FindClass(e, "pisco/android/Media");
  if (!c) { (*e)->ExceptionClear(e); fprintf(stderr, "pisco-android: no pisco.android.Media: no media\n"); return; }
  media = (*e)->NewGlobalRef(e, c);
  reg(e, "android/media/MediaCodec", codec_methods, sizeof codec_methods / sizeof *codec_methods);
  reg(e, "android/media/MediaCodecList", list_methods, sizeof list_methods / sizeof *list_methods);
  reg(e, "android/media/AudioTrack", track_methods, sizeof track_methods / sizeof *track_methods);
  reg(e, "pisco/android/Host", video_methods, sizeof video_methods / sizeof *video_methods);
  reg(e, "android/opengl/EGL14", egl_methods, sizeof egl_methods / sizeof *egl_methods);
  reg(e, "android/opengl/GLES20", gl_methods, sizeof gl_methods / sizeof *gl_methods);
  reg(e, "android/view/Surface", surface_methods, sizeof surface_methods / sizeof *surface_methods);
}
