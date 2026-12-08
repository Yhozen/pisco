// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.media.AudioTrack;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecInfo.CodecProfileLevel;
import java.lang.reflect.Constructor;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayDeque;
import java.util.HashMap;
import java.util.IdentityHashMap;
import java.util.Map;
import java.util.PriorityQueue;

/**
 * Android's media without its media server (docs/android.md): MediaCodec, MediaCodecList and AudioTrack, whose natives
 * the launcher points here (android/launcher/media.c). The codecs: H.264, HEVC and AAC decoders. A video decoder sends
 * each access unit to the host (pisco_host.h), which decodes it; a frame the app renders is drawn under the windows
 * (Windows.composeNow). An AAC decoder sends each frame to the host too and gives back the PCM it decoded (silence of
 * the right length when the host decodes none); an AudioTrack takes PCM at its rate, which keeps the player's clock,
 * and the launcher passes what it took to the host's sound output.
 */
public final class Media {
  private Media() {}

  // the decoders offered: the video ones the host decodes (a player picks HEVC only where it is decoded), and AAC
  static final String[][] CODECS = codecs();
  private static String[][] codecs() {
    int v = Host.videoCodecs();
    java.util.List<String[]> l = new java.util.ArrayList<>();
    if ((v & 1) != 0) l.add(new String[] {"c2.pisco.avc.decoder", "video/avc"});
    if ((v & 2) != 0) l.add(new String[] {"c2.pisco.hevc.decoder", "video/hevc"});
    l.add(new String[] {"c2.pisco.aac.decoder", "audio/mp4a-latm"});
    return l.toArray(new String[0][]);
  }

  // ---- MediaCodecList ----

  static int codecCount() { return CODECS.length; }
  static String codecName(int i) { return CODECS[i][0]; }
  static String[] codecTypes(int i) { return new String[] {CODECS[i][1]}; }
  static int findCodec(String name) {
    for (int i = 0; i < CODECS.length; i++) if (CODECS[i][0].equals(name)) return i;
    return -1;
  }

  static MediaCodecInfo.CodecCapabilities codecCapabilities(int i, String type) {
    try {
      String mime = CODECS[i][1];
      Map<String, Object> defaults = new HashMap<>(), caps = new HashMap<>();
      defaults.put("mime", mime);
      CodecProfileLevel[] levels;
      int[] colors;
      if (mime.startsWith("video/")) {
        caps.put("size-range", "16x16-3840x2160");
        caps.put("alignment", "2x2");
        caps.put("block-size", "16x16");
        caps.put("block-count-range", "1-32640");
        caps.put("blocks-per-second-range", "1-1958400");
        caps.put("frame-rate-range", "1-60");
        caps.put("bitrate-range", "1-120000000");
        caps.put("feature-adaptive-playback", 0);
        colors = new int[] {MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible};
        levels = mime.equals("video/avc")
            ? new CodecProfileLevel[] {
                level(CodecProfileLevel.AVCProfileBaseline, CodecProfileLevel.AVCLevel52),
                level(CodecProfileLevel.AVCProfileConstrainedBaseline, CodecProfileLevel.AVCLevel52),
                level(CodecProfileLevel.AVCProfileMain, CodecProfileLevel.AVCLevel52),
                level(CodecProfileLevel.AVCProfileHigh, CodecProfileLevel.AVCLevel52),
                level(CodecProfileLevel.AVCProfileConstrainedHigh, CodecProfileLevel.AVCLevel52)}
            : new CodecProfileLevel[] {
                level(CodecProfileLevel.HEVCProfileMain, CodecProfileLevel.HEVCMainTierLevel51),
                level(CodecProfileLevel.HEVCProfileMain10, CodecProfileLevel.HEVCMainTierLevel51)};
      } else {
        caps.put("sample-rate-ranges", "7350-48000");
        caps.put("max-channel-count", "8");
        caps.put("bitrate-range", "8000-960000");
        colors = new int[0];
        levels = new CodecProfileLevel[] {
          level(CodecProfileLevel.AACObjectLC, 0), level(CodecProfileLevel.AACObjectHE, 0), level(CodecProfileLevel.AACObjectHE_PS, 0)};
      }
      Constructor<MediaCodecInfo.CodecCapabilities> c = MediaCodecInfo.CodecCapabilities.class.getDeclaredConstructor(
          CodecProfileLevel[].class, int[].class, boolean.class, Map.class, Map.class);
      c.setAccessible(true);
      return c.newInstance(levels, colors, false, defaults, caps);
    } catch (ReflectiveOperationException e) {
      throw new RuntimeException(e);
    }
  }

  private static CodecProfileLevel level(int profile, int level) {
    CodecProfileLevel l = new CodecProfileLevel();
    l.profile = profile;
    l.level = level;
    return l;
  }

  // ---- MediaCodec ----

  static final int NUM_IN = 8, NUM_OUT = 16, REORDER = 4;

  static final class Out {
    final long pts;
    final int size, flags;
    Out(long pts, int size, int flags) { this.pts = pts; this.size = size; this.flags = flags; }
  }

  static final class Codec {
    String name, mime;
    boolean video;
    int width = 1280, height = 720, sampleRate = 48000, channels = 2, maxInput;
    ByteBuffer csd;
    int released;
    ByteBuffer[] in, out;
    boolean[] inBusy = new boolean[NUM_IN], outBusy = new boolean[NUM_OUT];
    long[] outPts = new long[NUM_OUT];
    PriorityQueue<Out> reorder = new PriorityQueue<>((a, b) -> Long.compare(a.pts, b.pts));
    ArrayDeque<Out> ready = new ArrayDeque<>();
    boolean formatSent, eos;
    int host = -1;
    // an audio codec the host decodes: the time of its next output (from the first input's after a flush), and
    // the stream's AudioSpecificConfig
    long audioBase = -1, audioFrames;
    ByteBuffer audioCsd;
  }

  static final Map<MediaCodec, Codec> codecs = new IdentityHashMap<>();
  static Codec shown;        // the video codec whose frames are on the screen
  static long shownPts = -1;

  static synchronized Codec codec(MediaCodec m) {
    Codec c = codecs.get(m);
    if (c == null) throw new IllegalStateException("no codec");
    return c;
  }

  static synchronized void setup(MediaCodec m, String name, boolean nameIsType, boolean encoder, int pid, int uid) {
    if (encoder) throw new IllegalArgumentException("no encoders");
    int i = -1;
    for (int k = 0; k < CODECS.length; k++) if (nameIsType ? CODECS[k][1].equals(name) : CODECS[k][0].equals(name)) i = k;
    if (i < 0) throw new IllegalArgumentException("no codec " + name);
    Codec c = new Codec();
    c.name = CODECS[i][0];
    c.mime = CODECS[i][1];
    c.video = c.mime.startsWith("video/");
    codecs.put(m, c);
    Fake.log("media: " + c.name);
  }

  static void configure(MediaCodec m, String[] keys, Object[] values, android.view.Surface surface, int flags) {
    Codec c = codec(m);
    ByteBuffer csd0 = null, csd1 = null;
    for (int i = 0; keys != null && i < keys.length; i++) {
      Object v = values[i];
      switch (keys[i]) {
        case "width": c.width = (Integer) v; break;
        case "height": c.height = (Integer) v; break;
        case "sample-rate": c.sampleRate = (Integer) v; break;
        case "channel-count": c.channels = (Integer) v; break;
        case "max-input-size": c.maxInput = (Integer) v; break;
        case "csd-0": csd0 = (ByteBuffer) v; break;
        case "csd-1": csd1 = (ByteBuffer) v; break;
        default: break;
      }
    }
    if (!c.video && csd0 != null) {
      c.audioCsd = ByteBuffer.allocateDirect(csd0.remaining());
      c.audioCsd.put(csd0.duplicate());
      c.audioCsd.flip();
    }
    if (c.video && csd0 != null) {
      int n = csd0.remaining() + (csd1 != null ? csd1.remaining() : 0);
      c.csd = ByteBuffer.allocateDirect(n);
      c.csd.put(csd0.duplicate());
      if (csd1 != null) c.csd.put(csd1.duplicate());
      c.csd.flip();
    }
    Fake.log("media: " + c.name + " configured " + (c.video ? c.width + "x" + c.height : c.sampleRate + " Hz, " + c.channels + " channels"));
  }

  static void start(MediaCodec m) {
    Codec c = codec(m);
    if (c.in == null) {
      int inSize = Math.max(c.maxInput, c.video ? 2 << 20 : 64 << 10);
      c.in = new ByteBuffer[NUM_IN];
      for (int i = 0; i < NUM_IN; i++) c.in[i] = ByteBuffer.allocateDirect(inSize);
      c.out = new ByteBuffer[NUM_OUT];
      for (int i = 0; i < NUM_OUT; i++) {
        c.out[i] = ByteBuffer.allocateDirect(c.video ? 16 : 4096 * 8).order(ByteOrder.nativeOrder());
        // (the host writes PCM into them: each page written once, see frameBytes)
        for (int k = 0; k < c.out[i].capacity(); k += 4096) c.out[i].put(k, (byte) 0);
      }
    }
    if (!c.video && c.host < 0) {
      c.host = Host.adecOpen(c.sampleRate, c.channels, c.audioCsd, c.audioCsd != null ? c.audioCsd.remaining() : 0);
      Fake.log("media: " + c.name + " decoded by the host: " + (c.host >= 0 ? "decoder " + c.host : "none, silence"));
    }
    if (c.video && c.host < 0) {
      c.host = Host.videoOpen(c.mime, Screen.width, Screen.height);
      Fake.log("media: " + c.name + " decoded by the host: " + (c.host >= 0 ? "decoder " + c.host : "none"));
      if (c.host >= 0 && c.csd != null) Host.videoQueue(c.host, c.csd, 0, c.csd.remaining(), 0);
    }
  }

  static synchronized void stop(MediaCodec m) {
    Codec c = codecs.get(m);
    if (c == null) return;
    if (c.host >= 0) { if (c.video) Host.videoClose(c.host); else Host.adecClose(c.host); }
    c.host = -1;
    if (shown == c) shown = null;
    c.reorder.clear();
    c.ready.clear();
  }

  static synchronized void release(MediaCodec m) {
    stop(m);
    codecs.remove(m);
  }

  static synchronized void flush(MediaCodec m) {
    Codec c = codec(m);
    c.reorder.clear();
    c.ready.clear();
    c.eos = false;
    java.util.Arrays.fill(c.inBusy, false);
    java.util.Arrays.fill(c.outBusy, false);
    if (c.host >= 0 && c.video) {
      Host.videoFlush(c.host);
      if (c.csd != null) Host.videoQueue(c.host, c.csd, 0, c.csd.remaining(), 0);
    }
    if (c.host >= 0 && !c.video) { Host.adecFlush(c.host); c.audioBase = -1; c.audioFrames = 0; }
  }

  static synchronized int dequeueInputBuffer(MediaCodec m, long timeoutUs) {
    Codec c = codec(m);
    for (int i = 0; i < NUM_IN; i++) if (!c.inBusy[i]) { c.inBusy[i] = true; c.in[i].clear(); return i; }
    return -1;   // INFO_TRY_AGAIN_LATER
  }

  static synchronized void queueInputBuffer(MediaCodec m, int index, int offset, int size, long pts, int flags) {
    Codec c = codec(m);
    c.inBusy[index] = false;
    boolean eos = (flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0;
    if ((flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
      if (c.video && c.host >= 0 && size > 0) Host.videoQueue(c.host, c.in[index], offset, size, pts);
      return;
    }
    if (size > 0) {
      if (c.video) {
        stats(pts, size);
        if (c.host >= 0) Host.videoQueue(c.host, c.in[index], offset, size, pts);
        c.reorder.add(new Out(pts, 0, 0));
      } else if (c.host >= 0) {
        statAudioPts = pts;
        if (c.audioBase < 0) c.audioBase = pts;
        Host.adecQueue(c.host, c.in[index], offset, size, pts);
      } else {
        statAudioPts = pts;
        c.ready.add(new Out(pts, 1024 * c.channels * 2, 0));   // (an AAC frame: 1024 samples, as silence)
      }
    }
    if (eos) c.eos = true;
    while (c.reorder.size() > REORDER || (c.eos && !c.reorder.isEmpty())) c.ready.add(c.reorder.poll());
    if (eos) c.ready.add(new Out(pts, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM));
  }

  static synchronized int dequeueOutputBuffer(MediaCodec m, MediaCodec.BufferInfo info, long timeoutUs) {
    Codec c = codec(m);
    if (!c.formatSent) { c.formatSent = true; return MediaCodec.INFO_OUTPUT_FORMAT_CHANGED; }
    if (!c.video && c.host >= 0) return audioOutput(c, info);
    if (c.ready.isEmpty()) return MediaCodec.INFO_TRY_AGAIN_LATER;
    for (int i = 0; i < NUM_OUT; i++) {
      if (c.outBusy[i]) continue;
      Out o = c.ready.poll();
      c.outBusy[i] = true;
      c.outPts[i] = o.pts;
      ByteBuffer b = accessible(c.out[i]);   // (MediaCodec made it inaccessible when it was released)
      b.clear();
      for (int k = 0; k < o.size && k < b.capacity(); k++) b.put(k, (byte) 0);
      info.set(0, Math.min(o.size, b.capacity()), o.pts, o.flags);
      return i;
    }
    return MediaCodec.INFO_TRY_AGAIN_LATER;
  }

  /** An output of PCM the host decoded, timed from the first input on at the stream's rate. */
  private static int audioOutput(Codec c, MediaCodec.BufferInfo info) {
    for (int i = 0; i < NUM_OUT; i++) {
      if (c.outBusy[i]) continue;
      ByteBuffer b = accessible(c.out[i]);
      b.clear();
      int n = Host.adecPcm(c.host, b, b.capacity());
      audioStats(n);
      if (n <= 0) {
        if (c.eos && c.ready.isEmpty()) { c.eos = false; info.set(0, 0, c.audioBase, MediaCodec.BUFFER_FLAG_END_OF_STREAM); c.outBusy[i] = true; c.outPts[i] = info.presentationTimeUs; return i; }
        return MediaCodec.INFO_TRY_AGAIN_LATER;
      }
      long pts = c.audioBase + c.audioFrames * 1_000_000L / c.sampleRate;
      c.audioFrames += n / (2 * c.channels);
      c.outBusy[i] = true;
      c.outPts[i] = pts;
      info.set(0, n, pts, 0);
      if (audioFirst++ == 0) Fake.log("media: " + c.name + " first PCM from the host, " + n + " bytes at " + pts + " µs");
      return i;
    }
    return MediaCodec.INFO_TRY_AGAIN_LATER;
  }
  private static int audioFirst;
  // what the player asked of the AAC decoder, every 10 s in the log
  private static long audioStatStart, audioAsked, audioEmpty, audioBytes;
  private static void audioStats(int n) {
    long now = System.nanoTime();
    if (audioStatStart == 0) audioStatStart = now;
    audioAsked++;
    if (n <= 0) audioEmpty++; else audioBytes += n;
    if (now - audioStatStart < 10_000_000_000L) return;
    Fake.log("media: audio in 10 s: " + audioAsked + " outputs asked, " + audioEmpty + " found none, " + audioBytes / 1024
        + " KB of PCM given, " + tracks.size() + " tracks, played " + playedUs() / 1000 + " ms");
    audioStatStart = now; audioAsked = 0; audioEmpty = 0; audioBytes = 0;
  }

  static void releaseOutputBuffer(MediaCodec m, int index, boolean render, boolean updatePts, long timeNs) {
    boolean compose = false;
    synchronized (Media.class) {
      Codec c = codec(m);
      c.outBusy[index] = false;
      if (c.video && render && c.host >= 0) { shown = c; shownPts = c.outPts[index]; tries = 0; compose = true; }
      if (c.video) { if (render) statRendered++; else statDropped++; statOutPts = c.outPts[index]; }
      if (c.video && c.released++ == 0) Fake.log("media: " + c.name + " first output " + (render ? "rendered" : "dropped") + ", at " + c.outPts[index] + " µs");
    }
    if (compose) Windows.compose();
  }

  static ByteBuffer[] getBuffers(MediaCodec m, boolean input) {
    Codec c = codec(m);
    ByteBuffer[] bs = input ? c.in : c.out;
    for (ByteBuffer b : bs) accessible(b);
    return bs;
  }

  static ByteBuffer getBuffer(MediaCodec m, boolean input, int index) {
    Codec c = codec(m);
    if (input) { ByteBuffer b = c.in[index]; b.clear(); return accessible(b); }
    return accessible(c.out[index]);
  }

  // MediaCodec marks a buffer it has handed back inaccessible (ByteBuffer.setAccessible, Android's own, not in the
  // class files we compile against); Android's native gives a new buffer each time, ours are kept, so made usable again.
  private static java.lang.reflect.Method setAccessible;
  private static ByteBuffer accessible(ByteBuffer b) {
    try {
      if (setAccessible == null) setAccessible = ByteBuffer.class.getMethod("setAccessible", boolean.class);
      setAccessible.invoke(b, true);
    } catch (ReflectiveOperationException e) {
      throw new RuntimeException(e);
    }
    return b;
  }

  static Map<String, Object> getFormat(MediaCodec m, boolean input) {
    Codec c = codec(m);
    Map<String, Object> f = new HashMap<>();
    if (input) {
      f.put("mime", c.mime);
    } else if (c.video) {
      f.put("mime", "video/raw");
      f.put("width", c.width);
      f.put("height", c.height);
      f.put("color-format", MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible);
    } else {
      f.put("mime", "audio/raw");
      f.put("sample-rate", c.sampleRate);
      f.put("channel-count", c.channels);
      f.put("pcm-encoding", 2);
    }
    return f;
  }

  static String name(MediaCodec m) { return codec(m).name; }

  static MediaCodecInfo ownInfo(MediaCodec m) {
    String name = codec(m).name;
    for (MediaCodecInfo i : new android.media.MediaCodecList(android.media.MediaCodecList.ALL_CODECS).getCodecInfos()) {
      if (i.getName().equals(name)) return i;
    }
    return null;
  }

  // ---- the frames on the screen ----

  private static Bitmap frame;
  private static int framesDrawn, tries;
  private static long drawnFor = Long.MIN_VALUE;
  private static ByteBuffer frameBytes;
  private static final Paint FILTER = new Paint(Paint.FILTER_BITMAP_FLAG);

  /** The shown video's frame for the time the app rendered, under the windows (on the main thread). */
  static void drawVideo(Canvas canvas) {
    int id;
    long pts;
    synchronized (Media.class) {
      if (shown == null || shown.host < 0) return;
      id = shown.host;
      pts = shownPts;
    }
    if (frame == null) {
      frame = Bitmap.createBitmap(Screen.width, Screen.height, Bitmap.Config.ARGB_8888);
      frameBytes = ByteBuffer.allocateDirect(Screen.width * Screen.height * 4);
      // (written once, each page: the host writes the frames into it, and a page never written is the kernel's
      // read-only zero page, which it cannot)
      for (int i = 0; i < frameBytes.capacity(); i += 4096) frameBytes.put(i, (byte) 0);
    }
    frameBytes.clear();
    long t0 = System.nanoTime();
    boolean got = Host.videoFrame(id, pts, frameBytes);
    statDrawNs += System.nanoTime() - t0;
    if (got) {
      statDrawn++;
      if (framesDrawn++ == 0) Fake.log("media: the first video frame drawn, for " + pts + " µs");
      frameBytes.rewind();
      frame.copyPixelsFromBuffer(frameBytes);
      drawnFor = pts;
      tries = 0;
    } else if (drawnFor != pts && tries++ < 50) {
      // (the host has not decoded it yet: the screen is composed again in a while, up to 2 s for one frame)
      Main.handler().postDelayed(Windows::compose, 40);
    }
    long t1 = System.nanoTime();
    canvas.drawBitmap(frame, null, new Rect(0, 0, canvas.getWidth(), canvas.getHeight()), FILTER);
    statDrawNs += System.nanoTime() - t1;
    statDraws++;
  }

  // ---- what the video does, every 10 s in the log ----
  private static long statStart, statFirstPts = -1, statLastPts, statBytes, statDrawNs;
  private static int statUnits, statRendered, statDropped, statDrawn, statDraws;

  private static long statComposeNs, statOutPts, statAudioPts, prevOutPts, prevAudioPts, prevPlayedUs;
  private static long playedUs() {
    long us = 0;
    for (Track t : tracks.values()) us = Math.max(us, t.played() * 1_000_000L / t.rate);
    return us;
  }
  private static int statComposes;
  static synchronized void composed(long ns) { statComposeNs += ns; statComposes++; }

  private static synchronized void stats(long pts, int size) {
    long now = System.nanoTime();
    if (statStart == 0) statStart = now;
    if (statFirstPts < 0) statFirstPts = pts;
    statLastPts = pts; statUnits++; statBytes += size;
    if (now - statStart < 10_000_000_000L) return;
    Fake.log("media: in 10 s: " + statUnits + " access units (" + statBytes / 1024 + " KB, " + (statLastPts - statFirstPts) / 1000
        + " ms of video), " + statRendered + " rendered, " + statDropped + " dropped, " + statDrawn + " new frames drawn in "
        + statDraws + " compositions (video " + (statDraws > 0 ? statDrawNs / 1_000_000 / statDraws : 0) + " ms, all "
        + (statComposes > 0 ? statComposeNs / 1_000_000 / statComposes : 0) + " ms each); advanced: video out "
        + (statOutPts - prevOutPts) / 1000 + " ms, audio in " + (statAudioPts - prevAudioPts) / 1000 + " ms, audio played "
        + (playedUs() - prevPlayedUs) / 1000 + " ms");
    prevOutPts = statOutPts; prevAudioPts = statAudioPts; prevPlayedUs = playedUs();
    statStart = now; statFirstPts = -1; statBytes = 0; statUnits = 0; statRendered = 0; statDropped = 0; statDrawn = 0;
    statDraws = 0; statDrawNs = 0; statComposes = 0; statComposeNs = 0;
  }

  // ---- AudioTrack ----

  static final class Track {
    int rate, channels, frameBytes, capacity;
    long written, playedBase, startNs;
    boolean playing;

    long played() {
      if (!playing) return playedBase;
      long p = playedBase + (System.nanoTime() - startNs) * rate / 1_000_000_000L;
      return Math.min(p, written);
    }
  }

  static final Map<AudioTrack, Track> tracks = new IdentityHashMap<>();

  static synchronized int trackSetup(AudioTrack a, int[] rate, int channelMask, int format, int bufferBytes, int[] session) {
    Track t = new Track();
    if (rate[0] == 0) rate[0] = 48000;
    t.rate = rate[0];
    int channels = Math.max(1, Integer.bitCount(channelMask));
    t.channels = channels;
    t.frameBytes = channels * (format == 3 ? 1 : format == 4 ? 4 : 2);
    t.capacity = Math.max(bufferBytes / t.frameBytes, t.rate / 10);
    if (session[0] == 0) session[0] = 1;
    tracks.put(a, t);
    return 0;
  }

  static synchronized Track track(AudioTrack a) {
    Track t = tracks.get(a);
    if (t == null) throw new IllegalStateException("no track");
    return t;
  }

  static synchronized int track(AudioTrack a, String what) {
    Track t = tracks.get(a);
    if (t == null) return 0;
    switch (what) {
      case "start":
        if (!t.playing) { t.playing = true; t.startNs = System.nanoTime(); }
        return 0;
      case "pause":
      case "stop":
        t.playedBase = t.played();
        t.playing = false;
        return 0;
      case "flush":
        t.written = t.playedBase = t.played();
        return 0;
      case "release":
        tracks.remove(a);
        return 0;
      case "position": return (int) t.played();
      case "capacity": return t.capacity;
      case "rate": return t.rate;
      default: return 0;
    }
  }

  static int trackWrite(AudioTrack a, int bytes, boolean blocking) {
    int frames = bytes / track(a).frameBytes;
    for (;;) {
      Track t;
      long room;
      synchronized (Media.class) {
        t = track(a);
        room = t.capacity - (t.written - t.played());
        if (room >= frames || !blocking || !t.playing) {
          long take = Math.max(0, Math.min(frames, room));
          t.written += take;
          return (int) take * t.frameBytes;
        }
      }
      try {
        Thread.sleep(Math.max(1, (frames - room) * 1000 / t.rate));
      } catch (InterruptedException e) {
        return 0;
      }
    }
  }

  /** The track's rate | channels << 32, for its PCM to the host (media.c). */
  static synchronized long trackFormat(AudioTrack a) {
    Track t = tracks.get(a);
    return t == null ? 0 : t.rate | (long) t.channels << 32;
  }

  static synchronized int trackTimestamp(AudioTrack a, long[] ts) {
    Track t = tracks.get(a);
    if (t == null || !t.playing) return -1;   // (ERROR: no timestamp yet)
    ts[0] = t.played();
    ts[1] = System.nanoTime();
    return 0;
  }
}
