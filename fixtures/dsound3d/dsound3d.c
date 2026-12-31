// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/dsound3d: DirectSound's 3D sound as a 32-bit Windows program drives it (tests/run.sh dsound3d): a primary
// buffer made with DSBCAPS_CTRL3D and its listener, mono 3D buffers, their settings at once and deferred, vectors
// that are no numbers, what is refused, the references of each interface, a duplicate of a buffer. Each line it prints is a fact that does
// not depend on the machine's speed. What is heard is in the recording (SW_AUDIO_WAV): a scene plays 150 ms of a tone
// of a frequency of its own (a quarter of full scale, -15.1 dB), then 50 ms of silence, and prints "<Hz> Hz: <the
// scene>". tests/audio/tones.py then lists a scene as one line with the levels of the two speakers, and a silent
// scene as none (fixtures/dsound3d/tones.txt). The two scenes of the references are one sound of 400 ms, heard at two
// pitches.
// Where an answer comes from is said at its part: Microsoft's documentation of DirectSound and, for the reference
// counts, the two refusals of DirectSound 8's device, the limit of the Doppler shift and a position or an orientation
// that is no number, what Wine's tests of dsound.dll expect of Windows. Where neither says and the answer is the
// runtime's own, that is said too. The lines have not been compared with Wine (the machine they were made on had
// none).
// Wine's own dsound.dll is known to answer some of them otherwise, from its source: its 3D setters refuse no value
// but a front and a top that are parallel, any immediate setting applies the object's deferred ones, it pans by
// another law, it plays a source whose place is no number as if at the listener, and an interface released once more
// than it is held says 4294967295.
#define INITGUID
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 48000
#define FRAMES 4800   // a buffer of 100 ms: a tone of a multiple of 10 Hz is whole periods of it, and loops without a step
#define NOW DS3D_IMMEDIATE
#define LATER DS3D_DEFERRED
static float from_bits(unsigned u) { float f; memcpy(&f, &u, 4); return f; }
#define NOT_A_NUMBER from_bits(0x7FC00000u)
#define PLUS_INFINITY from_bits(0x7F800000u)

static IDirectSound8 *ds; static IDirectSoundBuffer *primary; static IDirectSound3DListener *ear;

static HRESULT make(IDirectSound8 *dev, DWORD flags, DWORD bytes, int channels, int bits, IDirectSoundBuffer **out) {
  WAVEFORMATEX f = {WAVE_FORMAT_PCM, (WORD)channels, RATE, (DWORD)(RATE * channels * bits / 8), (WORD)(channels * bits / 8), (WORD)bits, 0};
  DSBUFFERDESC d = {sizeof d, flags, bytes, 0, &f, {0}};
  *out = NULL; return IDirectSound8_CreateSoundBuffer(dev, &d, out, NULL);
}
// a mono 16-bit 3D buffer of FRAMES frames and its 3D interface
static IDirectSoundBuffer *source(DWORD more, IDirectSound3DBuffer **b3) {
  IDirectSoundBuffer *b; HRESULT r = make(ds, DSBCAPS_CTRL3D | DSBCAPS_GETCURRENTPOSITION2 | more, FRAMES * 2, 1, 16, &b);
  if (r) { printf("a 3D buffer: 0x%lx\n", r); exit(1); }
  r = IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSound3DBuffer, (void **)b3);
  if (r) { printf("QueryInterface IDirectSound3DBuffer: 0x%lx\n", r); exit(1); }
  return b;
}
// f Hz at a quarter of full scale into the whole of a mono 16-bit buffer, by a rotation (no libm)
static void tone(IDirectSoundBuffer *b, double f) {
  void *p1, *p2; DWORD n1, n2;
  if (IDirectSoundBuffer_Lock(b, 0, 0, &p1, &n1, &p2, &n2, DSBLOCK_ENTIREBUFFER)) { printf("Lock failed\n"); exit(1); }
  double w = 2 * 3.14159265358979 * f / RATE, w2 = w * w, c = 1, s = 0;
  double cw = 1 - w2 / 2 + w2 * w2 / 24 - w2 * w2 * w2 / 720 + w2 * w2 * w2 * w2 / 40320, sw = w - w * w2 / 6 + w * w2 * w2 / 120 - w * w2 * w2 * w2 / 5040 + w * w2 * w2 * w2 * w2 / 362880;
  short *p = p1;
  for (DWORD i = 0; i < n1 / 2; i++) { p[i] = (short)(s * 8192); double c2 = c * cw - s * sw, s2 = s * cw + c * sw; c = c2; s = s2; }
  IDirectSoundBuffer_Unlock(b, p1, n1, p2, n2);
}
// a scene: 150 ms of a tone of f Hz from `b`, looping, then 50 ms of silence
static void hear(IDirectSoundBuffer *b, unsigned f, const char *what) {
  tone(b, f);
  IDirectSoundBuffer_SetCurrentPosition(b, 0); IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING);
  Sleep(150);
  IDirectSoundBuffer_Stop(b); Sleep(50);
  printf("%u Hz: %s\n", f, what);
}
// What a buffer played once has done by now is looked at, not waited for: a wait that never ends would not end the
// test. On the host's clock the mixer may be late on a busy machine: there up to a second more, said in a line of its
// own, "(late: ...", that tests/audio/dsound3d.sh takes from the host's clock and not from the virtual one.
static int looks;
static int look_again(int not_yet) {   // asked with what is not so yet: look again?
  if (not_yet && looks < 100) { looks++; Sleep(10); return 1; }
  if (looks) printf("(late: %d ms more)\n", looks * 10);
  looks = 0; return 0;
}
static int is_set(HANDLE event) { int set; do set = WaitForSingleObject(event, 0) == WAIT_OBJECT_0; while (look_again(!set)); return set; }
static DWORD ended(IDirectSoundBuffer *b) { DWORD status; do { status = 9; IDirectSoundBuffer_GetStatus(b, &status); } while (look_again(status & DSBSTATUS_PLAYING)); return status; }
// a float as text, one that is no number or infinite by its name (C libraries print those differently); a vector
static const char *num(float v) {
  static char text[8][24]; static int at; char *t = text[at++ & 7];
  if (v != v) return "no number";
  if (v - v != 0) return v > 0 ? "infinite" : "-infinite";
  snprintf(t, sizeof text[0], "%g", v); return t;
}
static const char *vec(D3DVECTOR v) {
  static char text[4][80]; static int at; char *t = text[at++ & 3];
  snprintf(t, sizeof text[0], "(%s, %s, %s)", num(v.x), num(v.y), num(v.z)); return t;
}
static void show_ear(const char *what) {
  DS3DLISTENER l = {sizeof l}; HRESULT r = IDirectSound3DListener_GetAllParameters(ear, &l);
  printf("%s: 0x%lx, at (%g, %g, %g), velocity (%g, %g, %g), front (%g, %g, %g), top (%g, %g, %g), distance factor %g, rolloff %g, Doppler %g\n", what, r,
         l.vPosition.x, l.vPosition.y, l.vPosition.z, l.vVelocity.x, l.vVelocity.y, l.vVelocity.z, l.vOrientFront.x, l.vOrientFront.y, l.vOrientFront.z,
         l.vOrientTop.x, l.vOrientTop.y, l.vOrientTop.z, l.flDistanceFactor, l.flRolloffFactor, l.flDopplerFactor);
}
static void open_device(void) {
  printf("DirectSoundCreate8: 0x%lx\n", DirectSoundCreate8(NULL, &ds, NULL));
  IDirectSound8_SetCooperativeLevel(ds, GetDesktopWindow(), DSSCL_PRIORITY);
  DSBUFFERDESC d = {sizeof d, DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRL3D, 0, 0, NULL, {0}};
  printf("a primary buffer with DSBCAPS_CTRL3D: 0x%lx\n", IDirectSound8_CreateSoundBuffer(ds, &d, &primary, NULL));
  printf("its IDirectSound3DListener: 0x%lx\n", IDirectSoundBuffer_QueryInterface(primary, &IID_IDirectSound3DListener, (void **)&ear));
}

// ---- which buffer has which interface, and the settings a new one has ----
static void interfaces(void) {
  void *none = NULL;
  printf("the primary buffer's IDirectSound3DBuffer: 0x%lx\n", IDirectSoundBuffer_QueryInterface(primary, &IID_IDirectSound3DBuffer, &none));
  IDirectSoundBuffer *plain; make(ds, DSBCAPS_CTRLVOLUME, FRAMES * 2, 1, 16, &plain);
  printf("IDirectSound3DBuffer of a buffer made without DSBCAPS_CTRL3D: 0x%lx\n", IDirectSoundBuffer_QueryInterface(plain, &IID_IDirectSound3DBuffer, &none));
  IDirectSoundBuffer_Release(plain);
  IDirectSound3DBuffer *b3; IDirectSoundBuffer *b = source(0, &b3);
  printf("IDirectSound3DListener of a 3D buffer that is not the primary one: 0x%lx\n", IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSound3DListener, &none));
  show_ear("a new listener");
  DS3DBUFFER p = {sizeof p}; HRESULT r = IDirectSound3DBuffer_GetAllParameters(b3, &p);
  printf("a new 3D buffer: 0x%lx, at (%g, %g, %g), velocity (%g, %g, %g), cone %lu and %lu degrees toward (%g, %g, %g), outside volume %ld, distances %.0f to %.0f, mode %lu\n", r,
         p.vPosition.x, p.vPosition.y, p.vPosition.z, p.vVelocity.x, p.vVelocity.y, p.vVelocity.z, p.dwInsideConeAngle, p.dwOutsideConeAngle,
         p.vConeOrientation.x, p.vConeOrientation.y, p.vConeOrientation.z, p.lConeOutsideVolume, p.flMinDistance, p.flMaxDistance, p.dwMode);
  IDirectSound3DBuffer_Release(b3); IDirectSoundBuffer_Release(b);
}

// ---- the references: each interface of a buffer counts its own. Wine's tests of dsound.dll (ds3d.c, dsound8.c)
// expect of Windows: with a primary buffer and its listener held, QueryInterface for IDirectSoundBuffer then Release
// says 1, the listener's Release 0 and then the buffer's 0; AddRef of a 3D interface just obtained says 2.
// The buffer lives as long as one of its interfaces is held (COM's rule): released itself while it plays, it goes on
// playing and its 3D interface still moves it, which the recording shows. The runtime's own, not known of Windows:
// an interface released once more than it is held says 0 and takes nothing from the others ----
static void references(void) {
  IDirectSoundBuffer *t = NULL; ULONG n, m;
  IDirectSoundBuffer_QueryInterface(primary, &IID_IDirectSoundBuffer, (void **)&t); n = IDirectSoundBuffer_Release(t);
  printf("the primary buffer and its listener held. QueryInterface IDirectSoundBuffer: %s, then Release: %lu\n", t == primary ? "the buffer" : "another object", n);
  t = NULL; IDirectSound3DListener_QueryInterface(ear, &IID_IDirectSoundBuffer, (void **)&t); n = IDirectSoundBuffer_Release(t);
  printf("the same asked of the listener: %s, then Release: %lu\n", t == primary ? "the buffer" : "another object", n);
  n = IDirectSound3DListener_AddRef(ear); m = IDirectSound3DListener_Release(ear);
  printf("the listener's AddRef: %lu, Release: %lu\n", n, m);
  IDirectSound3DBuffer *b3; IDirectSoundBuffer *b = source(0, &b3);
  n = IDirectSound3DBuffer_AddRef(b3); m = IDirectSound3DBuffer_Release(b3);
  printf("a 3D buffer and its IDirectSound3DBuffer held. The 3D interface's AddRef: %lu, Release: %lu\n", n, m);
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 1, NOW); tone(b, 3400); IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING);
  Sleep(100);
  printf("Release of the buffer while it plays, a unit ahead: %lu\n", IDirectSoundBuffer_Release(b));
  Sleep(100);
  HRESULT r = IDirectSound3DBuffer_SetPosition(b3, 0, 0, 2, NOW), r2 = IDirectSound3DBuffer_SetVelocity(b3, 0, 0, -171.5f, NOW);
  printf("3400 Hz: it went on playing, its own loudness. Through the 3D interface, still held, SetPosition: 0x%lx, SetVelocity: 0x%lx\n", r, r2);
  Sleep(100);
  printf("Release of the buffer once more, though it is not held: %lu\n", IDirectSoundBuffer_Release(b));
  DWORD mode = 9; r = IDirectSound3DBuffer_GetMode(b3, &mode);
  printf("the 3D interface after it: GetMode 0x%lx, mode %lu\n", r, mode);
  Sleep(100);
  IDirectSoundBuffer *same = NULL; r = IDirectSound3DBuffer_QueryInterface(b3, &IID_IDirectSoundBuffer, (void **)&same);
  printf("6800 Hz: since then 2 ahead and nearing at half the speed of sound: half, heard an octave up\n");
  printf("QueryInterface IDirectSoundBuffer of the 3D interface: 0x%lx, %s\n", r, same == b ? "the buffer" : "another object");
  if (same) IDirectSoundBuffer_Stop(same);
  Sleep(50);
  n = same ? IDirectSoundBuffer_Release(same) : 9; m = IDirectSound3DBuffer_Release(b3);
  printf("Release of the buffer: %lu, then of the 3D interface: %lu\n", n, m);
  IDirectSoundNotify *notify; make(ds, DSBCAPS_CTRLPOSITIONNOTIFY, FRAMES * 2, 1, 16, &b);
  IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSoundNotify, (void **)&notify);
  n = IDirectSoundNotify_AddRef(notify); m = IDirectSoundNotify_Release(notify);
  printf("a buffer and its IDirectSoundNotify held. The notify interface's AddRef: %lu, Release: %lu\n", n, m);
  n = IDirectSoundNotify_Release(notify); m = IDirectSoundBuffer_Release(b);
  printf("Release of the notify interface: %lu, then of the buffer: %lu\n", n, m);
}

// ---- what CreateSoundBuffer makes. Microsoft, of DirectSound 8's device (IDirectSound8): "DSBCAPS_CTRL3D cannot be
// set on a buffer with a non-mono format, and DSBCAPS_CTRL3D cannot be combined with DSBCAPS_CTRLPAN"; the older
// device (DirectSoundCreate) makes both. DSERR_INVALIDPARAM is what Wine's tests expect of Windows. COM's class
// CLSID_DirectSound8 is the same device as DirectSoundCreate8's ----
static void made(void) {
  IDirectSoundBuffer *b;
  printf("DirectSoundCreate8's device, DSBCAPS_CTRL3D with 2 channels: 0x%lx\n", make(ds, DSBCAPS_CTRL3D, FRAMES * 4, 2, 16, &b));
  if (b) IDirectSoundBuffer_Release(b);
  printf("DirectSoundCreate8's device, DSBCAPS_CTRL3D | DSBCAPS_CTRLPAN: 0x%lx\n", make(ds, DSBCAPS_CTRL3D | DSBCAPS_CTRLPAN, FRAMES * 2, 1, 16, &b));
  if (b) IDirectSoundBuffer_Release(b);
  CoInitialize(NULL);
  IDirectSound8 *com = NULL; HRESULT c = CoCreateInstance(&CLSID_DirectSound8, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectSound8, (void **)&com);
  if (com) {
    IDirectSound8_Initialize(com, NULL); IDirectSound8_SetCooperativeLevel(com, GetDesktopWindow(), DSSCL_PRIORITY);
    printf("CoCreateInstance(CLSID_DirectSound8)'s device, DSBCAPS_CTRL3D with 2 channels: 0x%lx\n", make(com, DSBCAPS_CTRL3D, FRAMES * 4, 2, 16, &b));
    if (b) IDirectSoundBuffer_Release(b);
    printf("CoCreateInstance(CLSID_DirectSound8)'s device, DSBCAPS_CTRL3D | DSBCAPS_CTRLPAN: 0x%lx\n", make(com, DSBCAPS_CTRL3D | DSBCAPS_CTRLPAN, FRAMES * 2, 1, 16, &b));
    if (b) IDirectSoundBuffer_Release(b);
    printf("CoCreateInstance(CLSID_DirectSound8)'s device, DSBCAPS_CTRL3D with 1 channel: 0x%lx\n", make(com, DSBCAPS_CTRL3D, FRAMES * 2, 1, 16, &b));
    if (b) IDirectSoundBuffer_Release(b);
    IDirectSound8_Release(com);
  } else printf("CoCreateInstance(CLSID_DirectSound8): 0x%lx\n", c);
  CoUninitialize();
  // (a second device, made and released while the first is in use: the listener is not the second's to take away)
  IDirectSound3DListener_SetRolloffFactor(ear, 3, NOW);
  IDirectSound *old = NULL; HRESULT r = DirectSoundCreate(NULL, &old, NULL);
  if (r) { printf("DirectSoundCreate: 0x%lx\n", r); return; }
  IDirectSound_SetCooperativeLevel(old, GetDesktopWindow(), DSSCL_PRIORITY);
  printf("DirectSoundCreate's device, DSBCAPS_CTRL3D with 2 channels: 0x%lx\n", make((IDirectSound8 *)old, DSBCAPS_CTRL3D, FRAMES * 4, 2, 16, &b));
  if (b) IDirectSoundBuffer_Release(b);
  printf("DirectSoundCreate's device, DSBCAPS_CTRL3D | DSBCAPS_CTRLPAN: 0x%lx\n", make((IDirectSound8 *)old, DSBCAPS_CTRL3D | DSBCAPS_CTRLPAN, FRAMES * 2, 1, 16, &b));
  if (b) IDirectSoundBuffer_Release(b);
  IDirectSound_Release(old);
  show_ear("the listener, its rolloff factor set to 3 before, after that device's release");
  IDirectSound3DListener_SetRolloffFactor(ear, 1, NOW);
}

// ---- distance: "the volume doubles when the distance is halved", from the least distance on; the rolloff factor ----
static void distance(IDirectSoundBuffer *b, IDirectSound3DBuffer *b3) {
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 1, NOW); hear(b, 400, "a unit ahead, its least distance: its own loudness");
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 2, NOW); hear(b, 500, "2 ahead: half");
  IDirectSound3DListener_SetRolloffFactor(ear, 2, NOW);
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 4, NOW); hear(b, 600, "4 ahead, a rolloff factor of 2: a seventh");
  IDirectSound3DListener_SetRolloffFactor(ear, 1, NOW);
  IDirectSound3DBuffer_SetMinDistance(b3, 2, NOW); hear(b, 700, "4 ahead, a least distance of 2: half");
  IDirectSound3DBuffer_SetMinDistance(b3, 1, NOW);
}
// ---- the greatest distance: "the distance beyond which the volume of the sound no longer decreases", and with
// DSBCAPS_MUTE3DATMAXDISTANCE "The sound is reduced to silence at the maximum distance". The runtime's own, not known
// of Windows (the same page goes on "The buffer will stop playing when the maximum distance is exceeded, so that
// processor time is not wasted"): unheard, the buffer goes on playing, so its notifications are set, played once it
// ends, and it is in place when the source is back in range ----
static void greatest(IDirectSoundBuffer *b, IDirectSound3DBuffer *b3) {
  IDirectSound3DBuffer *m3; IDirectSoundBuffer *m = source(DSBCAPS_MUTE3DATMAXDISTANCE | DSBCAPS_CTRLPOSITIONNOTIFY, &m3);
  DSBCAPS caps = {sizeof caps}; IDirectSoundBuffer_GetCaps(m, &caps);
  printf("a buffer made with DSBCAPS_MUTE3DATMAXDISTANCE: GetCaps %s the flag\n", caps.dwFlags & DSBCAPS_MUTE3DATMAXDISTANCE ? "has" : "has not");
  IDirectSound3DBuffer_SetMaxDistance(m3, 4, NOW);
  IDirectSound3DBuffer_SetPosition(m3, 0, 0, 4, NOW); hear(m, 800, "with the flag, a greatest distance of 4, 4 ahead: a quarter");
  IDirectSound3DBuffer_SetPosition(m3, 0, 0, 5, NOW); hear(m, 900, "with the flag, 5 ahead: silence");
  HANDLE passed = CreateEventA(NULL, FALSE, FALSE, NULL); DSBPOSITIONNOTIFY middle = {FRAMES, passed};   // (byte 4800 of its 9600)
  IDirectSoundNotify *notify = NULL; IDirectSoundBuffer_QueryInterface(m, &IID_IDirectSoundNotify, (void **)&notify);
  HRESULT r = IDirectSoundNotify_SetNotificationPositions(notify, 1, &middle);
  IDirectSoundBuffer_SetCurrentPosition(m, 0); IDirectSoundBuffer_Play(m, 0, 0, 0);
  Sleep(80); int set = is_set(passed);
  printf("there, played once, a notification in its middle: 0x%lx; 80 ms later it is %s\n", r, set ? "set" : "not set");
  Sleep(120);
  DWORD status = ended(m), play = 9; IDirectSoundBuffer_GetCurrentPosition(m, &play, NULL);
  printf("200 ms later its status is %lu, its play position %lu\n", status, play);
  IDirectSoundNotify_Release(notify);
  IDirectSound3DBuffer_SetPosition(m3, 0, 0, 3, NOW); hear(m, 1000, "with the flag, back to 3 ahead: a third");
  IDirectSound3DBuffer_Release(m3); IDirectSoundBuffer_Release(m); CloseHandle(passed);
  IDirectSound3DBuffer_SetMaxDistance(b3, 4, NOW);
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 50, NOW); hear(b, 1100, "without the flag, a greatest distance of 4, 50 ahead: a quarter, as at 4");
  IDirectSound3DBuffer_SetMaxDistance(b3, DS3D_DEFAULTMAXDISTANCE, NOW);
}
// ---- the side. Microsoft, of the default algorithm (DS3DALG_NO_VIRTUALIZATION): "At 90 degrees to the left, the
// sound is coming out of only the left speaker; at 90 degrees to the right, sound is coming out of only the right
// speaker". Between ahead and the side the course is not documented (45 degrees here: the runtime's own) ----
static void side(IDirectSoundBuffer *b, IDirectSound3DBuffer *b3) {
  IDirectSound3DBuffer_SetPosition(b3, 1, 0, 0, NOW); hear(b, 1200, "a unit to the right: the right speaker alone");
  IDirectSound3DBuffer_SetPosition(b3, -1, 0, 0, NOW); hear(b, 1300, "a unit to the left: the left speaker alone");
  IDirectSound3DBuffer_SetPosition(b3, 1, 0, 1, NOW); hear(b, 1400, "ahead and to the right, 45 degrees: more on the right");
  IDirectSound3DListener_SetOrientation(ear, 1, 0, 0, 0, 1, 0, NOW);
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, -1, NOW); hear(b, 1500, "the listener turned to face +x, the source a unit along -z: the right speaker alone");
  IDirectSound3DListener_SetPosition(ear, 5, 5, 5, NOW);
  IDirectSound3DBuffer_SetMode(b3, DS3DMODE_HEADRELATIVE, NOW);
  IDirectSound3DBuffer_SetPosition(b3, -1, 0, 0, NOW); hear(b, 1600, "DS3DMODE_HEADRELATIVE, the listener elsewhere and turned, a unit to its left: the left speaker alone");
  IDirectSound3DBuffer_SetPosition(b3, 300, 0, 0, NOW);
  IDirectSound3DBuffer_SetMode(b3, DS3DMODE_DISABLE, NOW); hear(b, 1700, "DS3DMODE_DISABLE, far to the right: both speakers, its own loudness");
  IDirectSound3DBuffer_SetMode(b3, DS3DMODE_NORMAL, NOW);
  IDirectSound3DListener_SetPosition(ear, 0, 0, 0, NOW); IDirectSound3DListener_SetOrientation(ear, 0, 0, 1, 0, 1, 0, NOW);
}
// ---- the cone: inside the inside angle its own loudness, outside the outside angle quieter by the outside volume ----
static void cone(IDirectSoundBuffer *b, IDirectSound3DBuffer *b3) {
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 1, NOW);
  IDirectSound3DBuffer_SetConeAngles(b3, 90, 180, NOW); IDirectSound3DBuffer_SetConeOutsideVolume(b3, -600, NOW);
  IDirectSound3DBuffer_SetConeOrientation(b3, 0, 0, 1, NOW); hear(b, 1800, "a cone of 90 and 180 degrees turned away, outside volume -600: half");
  IDirectSound3DBuffer_SetConeOrientation(b3, 0, 0, -1, NOW); hear(b, 1900, "the cone toward the listener: its own loudness");
  DWORD in = 0, out = 0; LONG volume = 0; IDirectSound3DBuffer_GetConeAngles(b3, &in, &out); IDirectSound3DBuffer_GetConeOutsideVolume(b3, &volume);
  printf("GetConeAngles: %lu and %lu, GetConeOutsideVolume: %ld\n", in, out, volume);
  IDirectSound3DBuffer_SetConeAngles(b3, 360, 360, NOW); IDirectSound3DBuffer_SetConeOutsideVolume(b3, 0, NOW);
}
// ---- the Doppler effect. A source that nears at 240 units a second is past the limit of the shift, which Wine's
// tests of Windows put at half the speed of sound: an octave up ----
static void doppler(IDirectSoundBuffer *b, IDirectSound3DBuffer *b3) {
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 2, NOW); IDirectSound3DBuffer_SetVelocity(b3, 0, 0, -240, NOW);
  hear(b, 2000, "2 ahead and nearing at 240 a second: half, and heard an octave up, at 4000 Hz");
  IDirectSound3DListener_SetDopplerFactor(ear, 0, NOW); hear(b, 2100, "the same with a Doppler factor of 0: no shift");
  IDirectSound3DListener_SetDopplerFactor(ear, 1, NOW);
  IDirectSound3DBuffer_SetMode(b3, DS3DMODE_DISABLE, NOW); hear(b, 2200, "the same with DS3DMODE_DISABLE: no shift, its own loudness");
  IDirectSound3DBuffer_SetMode(b3, DS3DMODE_NORMAL, NOW); IDirectSound3DBuffer_SetVelocity(b3, 0, 0, 0, NOW);
}
// ---- deferred settings. Microsoft: "Settings are not applied until the application calls the
// CommitDeferredSettings method", and "Deferred settings are overwritten by immediate settings" ----
static void deferred(IDirectSoundBuffer *b, IDirectSound3DBuffer *b3) {
  D3DVECTOR at;
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 1, NOW);
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 4, LATER); hear(b, 2300, "a unit ahead, a position 4 ahead deferred: still its own loudness");
  IDirectSound3DBuffer_GetPosition(b3, &at); printf("GetPosition says the deferred one: (%g, %g, %g)\n", at.x, at.y, at.z);
  IDirectSound3DBuffer_SetConeOutsideVolume(b3, -600, NOW); hear(b, 2400, "after an immediate setting of another of the buffer's values: still its own loudness");
  IDirectSound3DListener_CommitDeferredSettings(ear); hear(b, 2500, "after CommitDeferredSettings: 4 ahead, a quarter");
  IDirectSound3DListener_SetPosition(ear, 0, 0, 2, LATER);
  IDirectSound3DListener_SetDopplerFactor(ear, 1, NOW); hear(b, 2600, "the listener's position 2 nearer deferred, then an immediate setting of another of its values: still a quarter");
  IDirectSound3DListener_CommitDeferredSettings(ear); hear(b, 2700, "after CommitDeferredSettings: 2 away, half");
  IDirectSound3DListener_SetPosition(ear, 0, 0, 3, LATER); IDirectSound3DListener_SetPosition(ear, 0, 0, 0, NOW);
  IDirectSound3DListener_CommitDeferredSettings(ear); hear(b, 2800, "a deferred position of the listener's overwritten by an immediate one, then committed: 4 away, a quarter");
  IDirectSound3DBuffer_SetConeOutsideVolume(b3, 0, NOW);
}

// ---- vectors that are no numbers. Wine's tests of dsound.dll expect of Windows that SetPosition, of a buffer and of
// the listener, takes a position that is no number and that GetPosition gives it back. Microsoft gives no rule: it
// says of a position's and a velocity's coordinates "DirectSound may adjust these values to prevent floating-point
// overflow". The velocities, the cone's direction, infinity and SetAllParameters are taken here by analogy. What is
// then heard is the runtime's own, not known of Windows: nothing of such a vector. The mixer goes on with the last
// one that was numbers, and the rest of a structure is heard (Wine's dsound.dll: the source as if at the listener).
// The source is 2 ahead, its cone turned away (half) and nearing at half the speed of sound (an octave up), so
// that each vector, were it heard, would change the tone ----
static void no_numbers(IDirectSoundBuffer *b, IDirectSound3DBuffer *b3) {
  D3DVECTOR at = {0}; HRESULT r, r2;
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 2, NOW); IDirectSound3DBuffer_SetVelocity(b3, 0, 0, -171.5f, NOW);
  IDirectSound3DBuffer_SetConeAngles(b3, 90, 180, NOW); IDirectSound3DBuffer_SetConeOutsideVolume(b3, -600, NOW); IDirectSound3DBuffer_SetConeOrientation(b3, 0, 0, 1, NOW);
  r = IDirectSound3DBuffer_SetPosition(b3, NOT_A_NUMBER, 0, 0, NOW); IDirectSound3DBuffer_GetPosition(b3, &at);
  printf("SetPosition(not a number, 0, 0): 0x%lx, GetPosition: %s\n", r, vec(at));
  r = IDirectSound3DBuffer_SetVelocity(b3, 0, PLUS_INFINITY, 0, NOW); IDirectSound3DBuffer_GetVelocity(b3, &at);
  printf("SetVelocity(0, infinite, 0): 0x%lx, GetVelocity: %s\n", r, vec(at));
  r = IDirectSound3DBuffer_SetConeOrientation(b3, 0, 0, NOT_A_NUMBER, NOW); IDirectSound3DBuffer_GetConeOrientation(b3, &at);
  printf("SetConeOrientation(0, 0, not a number): 0x%lx, GetConeOrientation: %s\n", r, vec(at));
  r = IDirectSound3DListener_SetPosition(ear, NOT_A_NUMBER, NOT_A_NUMBER, NOT_A_NUMBER, NOW); IDirectSound3DListener_GetPosition(ear, &at);
  printf("the listener's SetPosition(not a number, three times): 0x%lx, GetPosition: %s\n", r, vec(at));
  r = IDirectSound3DListener_SetVelocity(ear, 0, 0, NOT_A_NUMBER, NOW); IDirectSound3DListener_GetVelocity(ear, &at);
  printf("the listener's SetVelocity(0, 0, not a number): 0x%lx, GetVelocity: %s\n", r, vec(at));
  hear(b, 2820, "after the five, as before them: 2 ahead, the cone turned away: a quarter, heard an octave up, at 5640 Hz");
  // (a structure with such vectors is taken, and the rest of it heard)
  DS3DBUFFER p = {sizeof p}; IDirectSound3DBuffer_GetAllParameters(b3, &p);
  p.vPosition.x = p.vPosition.y = 0; p.vPosition.z = 4; r = IDirectSound3DBuffer_SetAllParameters(b3, &p, NOW);
  memset(&p, 0, sizeof p); p.dwSize = sizeof p; IDirectSound3DBuffer_GetAllParameters(b3, &p);
  printf("the buffer's SetAllParameters, 4 ahead, its velocity and its cone's direction as they were set: 0x%lx, GetAllParameters: at %s, velocity %s, cone toward %s\n", r, vec(p.vPosition), vec(p.vVelocity), vec(p.vConeOrientation));
  DS3DLISTENER l = {sizeof l}; IDirectSound3DListener_GetAllParameters(ear, &l);
  l.flRolloffFactor = 2; r = IDirectSound3DListener_SetAllParameters(ear, &l, NOW);
  printf("the listener's SetAllParameters, a rolloff factor of 2, its position and its velocity as they were set: 0x%lx\n", r);
  hear(b, 2840, "after the two: 4 ahead, a rolloff factor of 2, the cone turned away: a fourteenth, an octave up, at 5680 Hz");
  // (and the same of deferred settings when they are committed)
  r = IDirectSound3DBuffer_SetPosition(b3, 0, NOT_A_NUMBER, 0, LATER); r2 = IDirectSound3DListener_SetRolloffFactor(ear, 1, LATER);
  printf("deferred: SetPosition(0, not a number, 0): 0x%lx, the listener's SetRolloffFactor(1): 0x%lx\n", r, r2);
  IDirectSound3DListener_CommitDeferredSettings(ear);
  hear(b, 2860, "after CommitDeferredSettings: 4 ahead, the cone turned away: an eighth, an octave up, at 5720 Hz");
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 2, NOW); IDirectSound3DBuffer_SetVelocity(b3, 0, 0, 0, NOW);
  IDirectSound3DBuffer_SetConeAngles(b3, 360, 360, NOW); IDirectSound3DBuffer_SetConeOutsideVolume(b3, 0, NOW); IDirectSound3DBuffer_SetConeOrientation(b3, 0, 0, 1, NOW);
  IDirectSound3DListener_SetPosition(ear, 0, 0, 0, NOW); IDirectSound3DListener_SetVelocity(ear, 0, 0, 0, NOW);
}

// ---- what is refused. The single setters: the ranges on their pages, and an orientation that is no number, which
// Wine's tests expect Windows to refuse. SetAllParameters ("If the method fails, the return value may be
// DSERR_INVALIDPARAM"): the same of its structure, of which nothing is then kept. Microsoft gives no range for the
// two distances and no order for the two angles. A least distance that is no number is refused, as the single setter
// refuses it, and the last line is what the runtime does with the rest: neither is known of Windows ----
static void refused(IDirectSoundBuffer *b, IDirectSound3DBuffer *b3) {
  printf("SetConeAngles(10, 400): 0x%lx\n", IDirectSound3DBuffer_SetConeAngles(b3, 10, 400, NOW));
  printf("SetConeOutsideVolume(1): 0x%lx, (-10001): 0x%lx\n", IDirectSound3DBuffer_SetConeOutsideVolume(b3, 1, NOW), IDirectSound3DBuffer_SetConeOutsideVolume(b3, -10001, NOW));
  printf("SetMode(3): 0x%lx\n", IDirectSound3DBuffer_SetMode(b3, 3, NOW));
  printf("the listener's SetOrientation with a top that is no number: 0x%lx\n", IDirectSound3DListener_SetOrientation(ear, 0, 0, 1, 0, NOT_A_NUMBER, 0, NOW));
  printf("SetDistanceFactor(0): 0x%lx, (infinite): 0x%lx\n", IDirectSound3DListener_SetDistanceFactor(ear, 0, NOW), IDirectSound3DListener_SetDistanceFactor(ear, PLUS_INFINITY, NOW));
  printf("SetRolloffFactor(-1): 0x%lx, (11): 0x%lx\n", IDirectSound3DListener_SetRolloffFactor(ear, -1, NOW), IDirectSound3DListener_SetRolloffFactor(ear, 11, NOW));
  printf("SetDopplerFactor(-1): 0x%lx, (11): 0x%lx\n", IDirectSound3DListener_SetDopplerFactor(ear, -1, NOW), IDirectSound3DListener_SetDopplerFactor(ear, 11, NOW));

  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 2, NOW);
  DS3DBUFFER good = {sizeof good}, p; IDirectSound3DBuffer_GetAllParameters(b3, &good);
  p = good; p.flMinDistance = NOT_A_NUMBER; printf("the buffer's SetAllParameters, a least distance that is no number: 0x%lx\n", IDirectSound3DBuffer_SetAllParameters(b3, &p, NOW));
  p = good; p.dwOutsideConeAngle = 400; printf("an outside angle of 400: 0x%lx\n", IDirectSound3DBuffer_SetAllParameters(b3, &p, NOW));
  p = good; p.dwInsideConeAngle = p.dwOutsideConeAngle = 0; p.lConeOutsideVolume = 2000; printf("an outside volume of +2000: 0x%lx\n", IDirectSound3DBuffer_SetAllParameters(b3, &p, NOW));
  p = good; p.dwMode = 7; printf("a mode of 7: 0x%lx\n", IDirectSound3DBuffer_SetAllParameters(b3, &p, LATER));
  p.dwSize = sizeof p; IDirectSound3DBuffer_GetAllParameters(b3, &p);
  printf("of the four, kept: %s\n", memcmp(&p, &good, sizeof p) ? "something" : "nothing");

  DS3DLISTENER fine = {sizeof fine}, l; IDirectSound3DListener_GetAllParameters(ear, &fine);
  l = fine; l.vOrientTop.y = NOT_A_NUMBER; printf("the listener's SetAllParameters, a top that is no number: 0x%lx\n", IDirectSound3DListener_SetAllParameters(ear, &l, NOW));
  l = fine; l.flDistanceFactor = 0; printf("a distance factor of 0: 0x%lx\n", IDirectSound3DListener_SetAllParameters(ear, &l, NOW));
  l = fine; l.flRolloffFactor = -1; printf("a rolloff factor of -1: 0x%lx\n", IDirectSound3DListener_SetAllParameters(ear, &l, NOW));
  l = fine; l.flDopplerFactor = 11; printf("a Doppler factor of 11: 0x%lx\n", IDirectSound3DListener_SetAllParameters(ear, &l, LATER));
  l.dwSize = sizeof l; IDirectSound3DListener_GetAllParameters(ear, &l);
  printf("of the four, kept: %s\n", memcmp(&l, &fine, sizeof l) ? "something" : "nothing");
  hear(b, 2900, "after them, 2 ahead as it was set: half");

  p = good; p.vPosition.z = 4; printf("the buffer's SetAllParameters, 4 ahead: 0x%lx\n", IDirectSound3DBuffer_SetAllParameters(b3, &p, NOW));
  l = fine; l.flRolloffFactor = 2; printf("the listener's SetAllParameters, a rolloff factor of 2: 0x%lx\n", IDirectSound3DListener_SetAllParameters(ear, &l, NOW));
  hear(b, 3000, "after the two: a seventh");
  IDirectSound3DListener_SetAllParameters(ear, &fine, NOW);
  p = good; p.flMinDistance = 0; p.flMaxDistance = -1; p.dwInsideConeAngle = 300; p.dwOutsideConeAngle = 100;
  printf("distances of 0 and -1 and an inside angle above the outside one (no range documented; taken): 0x%lx\n", IDirectSound3DBuffer_SetAllParameters(b3, &p, NOW));
  IDirectSound3DBuffer_SetAllParameters(b3, &good, NOW);
}
// ---- numbers the setters take whose product is none on the way to the mixer: the sound stays a sound, and a buffer
// played once ends ----
static void overflow(IDirectSoundBuffer *b, IDirectSound3DBuffer *b3) {
  printf("SetPosition(2, -2, 0): 0x%lx, SetVelocity(3e38, 3e38, 0): 0x%lx\n", IDirectSound3DBuffer_SetPosition(b3, 2, -2, 0, NOW), IDirectSound3DBuffer_SetVelocity(b3, 3e38f, 3e38f, 0, NOW));
  tone(b, 3100); IDirectSoundBuffer_SetCurrentPosition(b, 0); IDirectSoundBuffer_Play(b, 0, 0, 0);
  Sleep(150);
  DWORD status = ended(b), play = 9; IDirectSoundBuffer_GetCurrentPosition(b, &play, NULL);
  printf("3100 Hz: with them, played once, 100 ms: to the right; 150 ms later its status is %lu, its play position %lu\n", status, play);
  IDirectSoundBuffer_Stop(b); Sleep(50);
  IDirectSound3DBuffer_SetVelocity(b3, 0, 0, 0, NOW);
  // (the same on the way to the loudness: no rolloff, times a distance that is past the largest number and that no
  // greatest distance ends. No range is documented for the greatest distance; an infinite one is taken)
  HRESULT r1 = IDirectSound3DListener_SetRolloffFactor(ear, 0, NOW), r2 = IDirectSound3DBuffer_SetMaxDistance(b3, PLUS_INFINITY, NOW);
  HRESULT r3 = IDirectSound3DBuffer_SetPosition(b3, 3e38f, 0, 0, NOW), r4 = IDirectSound3DListener_SetPosition(ear, -3e38f, 0, 0, NOW);
  printf("SetRolloffFactor(0): 0x%lx, SetMaxDistance(infinite): 0x%lx, SetPosition(3e38, 0, 0): 0x%lx, the listener's SetPosition(-3e38, 0, 0): 0x%lx\n", r1, r2, r3, r4);
  tone(b, 3150); IDirectSoundBuffer_SetCurrentPosition(b, 0); IDirectSoundBuffer_Play(b, 0, 0, 0);
  Sleep(150);
  status = ended(b); play = 9; IDirectSoundBuffer_GetCurrentPosition(b, &play, NULL);
  printf("3150 Hz: with them, played once: silence; 150 ms later its status is %lu, its play position %lu\n", status, play);
  IDirectSoundBuffer_Stop(b); Sleep(50);
  IDirectSound3DListener_SetRolloffFactor(ear, 1, NOW); IDirectSound3DListener_SetPosition(ear, 0, 0, 0, NOW);
  IDirectSound3DBuffer_SetMaxDistance(b3, DS3D_DEFAULTMAXDISTANCE, NOW); IDirectSound3DBuffer_SetPosition(b3, 0, 0, 1, NOW);
}
// ---- buffers that are not whole frames (any size from DSBSIZE_MIN, 4 bytes, is taken) ----
static void part_frames(IDirectSoundBuffer *b) {
  IDirectSoundBuffer *tiny; HRESULT r = make(ds, DSBCAPS_GETCURRENTPOSITION2, 4, 8, 32, &tiny);
  printf("a buffer of 4 bytes of 8 channels of 32 bits (a frame is 32 bytes): 0x%lx\n", r);
  if (tiny) {
    IDirectSoundBuffer_Play(tiny, 0, 0, DSBPLAY_LOOPING);
    hear(b, 3200, "a unit ahead, while that buffer loops: its own loudness");
    DWORD status = 9, play = 9; IDirectSoundBuffer_GetStatus(tiny, &status); IDirectSoundBuffer_GetCurrentPosition(tiny, &play, NULL);
    printf("that buffer's status: %lu, its play position: %lu\n", status, play);
    IDirectSoundBuffer_Stop(tiny); IDirectSoundBuffer_Release(tiny);
  }
  IDirectSoundBuffer *odd; r = make(ds, DSBCAPS_GETCURRENTPOSITION2, 22, 2, 16, &odd);
  printf("a buffer of 22 bytes of 2 channels of 16 bits (5 frames and a half): 0x%lx\n", r);
  if (odd) {
    DWORD play = 9; r = IDirectSoundBuffer_SetCurrentPosition(odd, 21); IDirectSoundBuffer_GetCurrentPosition(odd, &play, NULL);
    printf("SetCurrentPosition(21): 0x%lx, the play position: %lu\n", r, play);
    IDirectSoundBuffer_Play(odd, 0, 0, 0); Sleep(50); DWORD status = ended(odd);
    printf("played once from there, 50 ms later its status: %lu\n", status);
    // (its last frame is whole, silence where the program has no bytes: a wave of 6 frames, written on the left
    // channel across the 22 bytes, loops as 8000 Hz. Were the half frame left out, 5 frames would loop as 9600 Hz.
    // The runtime's own, not known of Windows)
    static const short wave[6] = {0, 7094, 7094, 0, -7094, -7094};   // a quarter of full scale: 8192 sin(n 60 degrees)
    short frames[11] = {0}; for (int i = 0; i < 6; i++) frames[2 * i] = wave[i];
    void *p1 = NULL, *p2 = NULL; DWORD n1 = 0, n2 = 0; r = IDirectSoundBuffer_Lock(odd, 0, 0, &p1, &n1, &p2, &n2, DSBLOCK_ENTIREBUFFER);
    printf("Lock of the whole of it: 0x%lx, %lu bytes\n", r, n1);
    if (!r) { memcpy(p1, frames, n1 < sizeof frames ? n1 : sizeof frames); IDirectSoundBuffer_Unlock(odd, p1, n1, p2, n2); }
    IDirectSoundBuffer_SetCurrentPosition(odd, 0); IDirectSoundBuffer_Play(odd, 0, 0, DSBPLAY_LOOPING);
    Sleep(150);
    IDirectSoundBuffer_Stop(odd); Sleep(50);
    printf("8000 Hz: a wave of 6 frames on the left, written across the 22 bytes and looped: the left speaker alone\n");
    IDirectSoundBuffer_Release(odd);
  }
}
// ---- DirectSound closed and opened again: the new device's listener is a new one ----
static void again(void) {
  IDirectSound3DListener_SetPosition(ear, 10, 0, 0, NOW); IDirectSound3DListener_SetOrientation(ear, 1, 0, 0, 0, 1, 0, NOW);
  IDirectSound3DListener_SetRolloffFactor(ear, 2, NOW); IDirectSound3DListener_SetVelocity(ear, 0, 0, 5, LATER);
  show_ear("the listener, moved and turned, a velocity deferred");
  ULONG n = IDirectSound3DListener_Release(ear), m = IDirectSoundBuffer_Release(primary);
  printf("Release of the listener: %lu, of the primary buffer: %lu, of the device: %lu\n", n, m, IDirectSound8_Release(ds));
  open_device();
  show_ear("the new device's listener");
  IDirectSound3DBuffer *b3; IDirectSoundBuffer *b = source(0, &b3);
  IDirectSound3DBuffer_SetPosition(b3, 0, 0, 2, NOW); hear(b, 3300, "a new buffer 2 ahead of it: half");
  IDirectSound3DBuffer_Release(b3); IDirectSoundBuffer_Release(b);
  n = IDirectSound3DListener_Release(ear); m = IDirectSoundBuffer_Release(primary);
  printf("Release of the listener: %lu, of the primary buffer: %lu, of the device: %lu\n", n, m, IDirectSound8_Release(ds));
}

// ---- DuplicateSoundBuffer: one more buffer on the same bytes, with settings and a play position of its own (Microsoft's
// page of the method; the primary buffer's refusal is Wine's). The bytes stay while one of the two is held ----
static void twice(void) {
  DirectSoundCreate8(NULL, &ds, NULL); IDirectSound8_SetCooperativeLevel(ds, GetDesktopWindow(), DSSCL_PRIORITY);
  DSBUFFERDESC d = {sizeof d, DSBCAPS_PRIMARYBUFFER, 0, 0, NULL, {0}}; IDirectSoundBuffer *first, *b, *copy = NULL; LONG volume = 1; DWORD status = 9, play = 9;
  IDirectSound8_CreateSoundBuffer(ds, &d, &first, NULL); make(ds, DSBCAPS_CTRLVOLUME | DSBCAPS_GETCURRENTPOSITION2, FRAMES * 2, 1, 16, &b);
  HRESULT r = IDirectSound8_DuplicateSoundBuffer(ds, first, &copy); IDirectSoundBuffer_Release(first);
  printf("DuplicateSoundBuffer of the primary buffer: 0x%lx, of none: 0x%lx\n", r, IDirectSound8_DuplicateSoundBuffer(ds, NULL, &copy));
  IDirectSoundBuffer *fx = NULL; make(ds, DSBCAPS_CTRLFX, FRAMES * 2, 1, 16, &fx); copy = NULL;
  if (fx) { r = IDirectSound8_DuplicateSoundBuffer(ds, fx, &copy); printf("DuplicateSoundBuffer of a buffer with effects: 0x%lx, %s\n", r, copy ? "a buffer" : "none"); IDirectSoundBuffer_Release(fx); }
  IDirectSoundBuffer_SetVolume(b, -600); IDirectSoundBuffer_SetCurrentPosition(b, 100);
  r = IDirectSound8_DuplicateSoundBuffer(ds, b, &copy); if (r || !copy) { printf("DuplicateSoundBuffer: 0x%lx\n", r); return; }
  IDirectSoundBuffer_GetVolume(copy, &volume); IDirectSoundBuffer_GetStatus(copy, &status); IDirectSoundBuffer_GetCurrentPosition(copy, &play, NULL);
  printf("DuplicateSoundBuffer: 0x%lx, its volume %ld, its status %lu, its play position %lu\n", r, volume, status, play);
  IDirectSoundBuffer_SetVolume(copy, 0); IDirectSoundBuffer_GetVolume(b, &volume); tone(b, 3400);
  IDirectSoundBuffer_Play(copy, 0, 0, DSBPLAY_LOOPING); IDirectSoundBuffer_GetStatus(b, &status); Sleep(150); IDirectSoundBuffer_Stop(copy); Sleep(50);
  printf("3400 Hz: the duplicate at full volume, written through the first buffer, whose volume is %ld and status %lu\n", volume, status);
  ULONG n = IDirectSoundBuffer_Release(b); IDirectSoundBuffer_SetVolume(copy, -600); IDirectSoundBuffer_SetCurrentPosition(copy, 0);
  IDirectSoundBuffer_Play(copy, 0, 0, DSBPLAY_LOOPING); Sleep(150); IDirectSoundBuffer_Stop(copy); Sleep(50);
  printf("3400 Hz: the duplicate again, half as loud, the first buffer released: %lu\n", n);
  n = IDirectSoundBuffer_Release(copy); printf("Release of the duplicate: %lu, of the device: %lu\n", n, IDirectSound8_Release(ds));
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  open_device();
  interfaces();
  references();
  made();
  IDirectSound3DBuffer *b3; IDirectSoundBuffer *b = source(0, &b3);
  distance(b, b3);
  greatest(b, b3);
  side(b, b3);
  cone(b, b3);
  doppler(b, b3);
  deferred(b, b3);
  no_numbers(b, b3);
  refused(b, b3);
  overflow(b, b3);
  part_frames(b);
  IDirectSound3DBuffer_Release(b3); IDirectSoundBuffer_Release(b);
  again();
  twice();
  return 0;
}
