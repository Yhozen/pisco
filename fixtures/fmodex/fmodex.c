// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/fmodex: FMOD Ex's own fmodex.dll (the user's copy, from a game) driven through its C API by a 32-bit
// program of ours, lifted with it (tests/run.sh fmodex). The functions are declared here from FMOD Ex's public
// documentation; no FMOD header or library is used (the import library comes from fmodex.def, names only).
//
// fmodex.exe <output> [<bank> <subsound>]: <output> is auto (what FMOD picks), dsound, winmm, wasapi, nosound or
// wavwriter. It opens FMOD on that output, prints what FMOD says of it, then plays, a second each on the app's
// clock (timeGetTime), polling System::update every 10 ms:
//   1. a 440 Hz sine made here (48,000 16-bit mono frames, 440 whole cycles, looped), 2D, at volume 0.5;
//   2. the same sound as a 3D sound 10 m to the listener's right;
//   3. subsound <subsound> of <bank> (an FSB file), streamed;
//   4. the sine through an SFX reverb added to the system's DSP network: 250 ms of it, then 750 ms of what the
//      reverb leaves.
// Then it closes FMOD. Each line is something that is the same on every run on a virtual clock; tests/audio/fmodex.sh
// reads the recording (SW_AUDIO_WAV) against the times printed here, and FMOD's threads in the runtime's trace.
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef int R;   // FMOD_RESULT: 0 is FMOD_OK
typedef struct { float x, y, z; } Vec;
#define API __stdcall
R API FMOD_System_Create(void **system);
R API FMOD_System_Release(void *system);
R API FMOD_System_SetOutput(void *system, int output);
R API FMOD_System_GetOutput(void *system, int *output);
R API FMOD_System_GetNumDrivers(void *system, int *n);
R API FMOD_System_GetDriverInfo(void *system, int id, char *name, int namelen, void *guid);
R API FMOD_System_GetDriverCaps(void *system, int id, unsigned *caps, int *rate, int *speakermode);
R API FMOD_System_GetVersion(void *system, unsigned *version);
R API FMOD_System_Init(void *system, int maxchannels, unsigned flags, void *extra);
R API FMOD_System_Close(void *system);
R API FMOD_System_Update(void *system);
R API FMOD_System_GetSoftwareFormat(void *system, int *rate, int *format, int *outchannels, int *inchannels, int *resampler, int *bits);
R API FMOD_System_GetDSPBufferSize(void *system, unsigned *length, int *count);
R API FMOD_System_Set3DSettings(void *system, float doppler, float distance, float rolloff);
R API FMOD_System_Set3DListenerAttributes(void *system, int listener, const Vec *pos, const Vec *vel, const Vec *forward, const Vec *up);
R API FMOD_System_CreateSound(void *system, const char *name, unsigned mode, void *exinfo, void **sound);
R API FMOD_System_CreateStream(void *system, const char *name, unsigned mode, void *exinfo, void **sound);
R API FMOD_System_CreateDSPByType(void *system, int type, void **dsp);
R API FMOD_System_AddDSP(void *system, void *dsp, void **connection);
R API FMOD_System_PlaySound(void *system, int index, void *sound, int paused, void **channel);
R API FMOD_System_GetChannelsPlaying(void *system, int *n);
R API FMOD_System_GetCPUUsage(void *system, float *dsp, float *stream, float *geometry, float *update, float *total);
R API FMOD_Sound_Release(void *sound);
R API FMOD_Sound_GetNumSubSounds(void *sound, int *n);
R API FMOD_Sound_GetSubSound(void *sound, int index, void **sub);
R API FMOD_Sound_GetLength(void *sound, unsigned *length, unsigned unit);
R API FMOD_Sound_GetFormat(void *sound, int *type, int *format, int *channels, int *bits);
R API FMOD_Channel_Stop(void *channel);
R API FMOD_Channel_SetPaused(void *channel, int paused);
R API FMOD_Channel_SetVolume(void *channel, float volume);
R API FMOD_Channel_IsPlaying(void *channel, int *playing);
R API FMOD_Channel_GetPosition(void *channel, unsigned *position, unsigned unit);
R API FMOD_Channel_Set3DAttributes(void *channel, const Vec *pos, const Vec *vel);
R API FMOD_Channel_Set3DMinMaxDistance(void *channel, float min, float max);
R API FMOD_DSP_SetParameter(void *dsp, int index, float value);
R API FMOD_DSP_SetBypass(void *dsp, int bypass);
R API FMOD_DSP_Remove(void *dsp);
R API FMOD_DSP_Release(void *dsp);

// The values used, from FMOD Ex 4.44's documentation
enum { OUT_AUTODETECT = 0, OUT_NOSOUND = 2, OUT_WAVWRITER = 3, OUT_DSOUND = 6, OUT_WINMM = 7, OUT_WASAPI = 8 };
enum { MODE_LOOP_OFF = 1, MODE_LOOP_NORMAL = 2, MODE_2D = 8, MODE_3D = 0x10, MODE_SOFTWARE = 0x40, MODE_OPENMEMORY = 0x800, MODE_OPENRAW = 0x1000 };
enum { TIMEUNIT_MS = 1, TIMEUNIT_PCM = 2, FORMAT_PCM16 = 2, CHANNEL_FREE = -1 };
enum { DSP_SFXREVERB = 17, REVERB_DRYLEVEL = 0, REVERB_ROOM = 1, REVERB_DECAYTIME = 3, REVERB_REVERBLEVEL = 7 };
// FMOD_CREATESOUNDEXINFO: 34 fields of 4 bytes; those used are the first six
typedef struct { int cbsize; unsigned length, fileoffset; int numchannels, defaultfrequency, format; unsigned rest[28]; } ExInfo;

static void *sys;
static DWORD t0;   // the app's clock when FMOD's output was open (System::init returned)
static int check(const char *what, R r) { printf("%s: %d\n", what, r); fflush(stdout); return r; }
// a call FMOD refuses ends the program (status 1), FMOD released
#define CHECK(what, call) do { if (check(what, call)) { if (sys) FMOD_System_Release(sys); return 1; } } while (0)
static unsigned now(void) { return (unsigned)(timeGetTime() - t0); }
// System::update every 10 ms until the clock is `ms` past t0
static void run_until(unsigned ms) { while (now() < ms) { FMOD_System_Update(sys); Sleep(10); } }
static int output_type(int argc, char **argv) {
  static const struct { const char *name; int type; } outputs[] = {{"auto", OUT_AUTODETECT}, {"nosound", OUT_NOSOUND}, {"wavwriter", OUT_WAVWRITER}, {"dsound", OUT_DSOUND}, {"winmm", OUT_WINMM}, {"wasapi", OUT_WASAPI}};
  int output = -1;
  for (unsigned i = 0; argc > 1 && i < sizeof outputs / sizeof outputs[0]; i++) if (!strcmp(argv[1], outputs[i].name)) output = outputs[i].type;
  return output;
}
static int argc_; static char **argv_;
static DWORD WINAPI program(void *unused) {
  (void)unused;
  int argc = argc_, output = output_type(argc, argv_); char **argv = argv_;
  CHECK("System_Create", FMOD_System_Create(&sys));
  unsigned version; CHECK("GetVersion", FMOD_System_GetVersion(sys, &version)); printf("version %x.%02x.%02x\n", version >> 16, version >> 8 & 0xff, version & 0xff);
  if (output != OUT_AUTODETECT) CHECK("SetOutput", FMOD_System_SetOutput(sys, output));
  int drivers; CHECK("GetNumDrivers", FMOD_System_GetNumDrivers(sys, &drivers)); printf("drivers: %d\n", drivers);
  for (int i = 0; i < drivers; i++) {
    char name[256] = ""; unsigned char guid[16];
    CHECK("GetDriverInfo", FMOD_System_GetDriverInfo(sys, i, name, sizeof name, guid)); printf("driver %d: %s\n", i, name);
    unsigned caps; int rate, speakers;
    if (!check("GetDriverCaps", FMOD_System_GetDriverCaps(sys, i, &caps, &rate, &speakers))) printf("driver %d: caps 0x%x, rate %d, speaker mode %d\n", i, caps, rate, speakers);
  }
  DWORD before = timeGetTime();
  CHECK("Init", FMOD_System_Init(sys, 32, 0, 0));
  t0 = timeGetTime();
  printf("Init took %lu ms of the app's clock\n", (unsigned long)(t0 - before));
  int picked; CHECK("GetOutput", FMOD_System_GetOutput(sys, &picked)); printf("output: %d\n", picked);
  int rate, format, outch, inch, resampler, bits;
  CHECK("GetSoftwareFormat", FMOD_System_GetSoftwareFormat(sys, &rate, &format, &outch, &inch, &resampler, &bits));
  printf("software format: %d Hz, format %d, %d output channels, %d input channels, resampler %d, %d bits\n", rate, format, outch, inch, resampler, bits);
  unsigned length; int count; CHECK("GetDSPBufferSize", FMOD_System_GetDSPBufferSize(sys, &length, &count)); printf("DSP buffers: %u frames x %d\n", length, count);
  CHECK("Set3DSettings", FMOD_System_Set3DSettings(sys, 1.0f, 1.0f, 1.0f));
  Vec origin = {0, 0, 0}, forward = {0, 0, 1}, up = {0, 1, 0}, right = {10, 0, 0};
  CHECK("Set3DListenerAttributes", FMOD_System_Set3DListenerAttributes(sys, 0, &origin, &origin, &forward, &up));

  // the sine: 440 whole cycles in a second at 48 kHz, so that it loops without a seam
  static short pcm[48000];
  for (int i = 0; i < 48000; i++) {   // sin(2 pi 440 i / 48000) by a recurrence started again every cycle: no libm
    double x = (double)(i * 440 % 48000) / 48000.0, s;   // the phase, in cycles
    double y = x < 0.5 ? x : x - 1.0, a = 6.283185307179586 * y, a2 = a * a;   // a in [-pi, pi)
    s = a * (1 - a2 / 6 * (1 - a2 / 20 * (1 - a2 / 42 * (1 - a2 / 72 * (1 - a2 / 110 * (1 - a2 / 156 * (1 - a2 / 210 * (1 - a2 / 272))))))));
    pcm[i] = (short)(s * 16384 + (s < 0 ? -0.5 : 0.5));   // half of full scale
  }
  ExInfo ex; memset(&ex, 0, sizeof ex); ex.cbsize = sizeof ex; ex.length = sizeof pcm; ex.numchannels = 1; ex.defaultfrequency = 48000; ex.format = FORMAT_PCM16;
  void *sine, *sine3d, *ch;
  CHECK("CreateSound (the sine, 2D)", FMOD_System_CreateSound(sys, (const char *)pcm, MODE_OPENMEMORY | MODE_OPENRAW | MODE_2D | MODE_SOFTWARE | MODE_LOOP_NORMAL, &ex, &sine));
  CHECK("CreateSound (the sine, 3D)", FMOD_System_CreateSound(sys, (const char *)pcm, MODE_OPENMEMORY | MODE_OPENRAW | MODE_3D | MODE_SOFTWARE | MODE_LOOP_NORMAL, &ex, &sine3d));

  // 1. the sine, 2D
  run_until(100);
  printf("at %u ms: the sine, 2D\n", now());
  CHECK("PlaySound", FMOD_System_PlaySound(sys, CHANNEL_FREE, sine, 1, &ch));
  CHECK("SetVolume", FMOD_Channel_SetVolume(ch, 0.5f));
  CHECK("SetPaused", FMOD_Channel_SetPaused(ch, 0));
  unsigned start = now();
  run_until(start + 1000);
  unsigned pos; CHECK("GetPosition", FMOD_Channel_GetPosition(ch, &pos, TIMEUNIT_PCM));
  printf("at %u ms: played %u frames of the sine (%u ms after it started)\n", now(), pos, now() - start);
  CHECK("Stop", FMOD_Channel_Stop(ch));

  // 2. the sine, 3D, to the right
  printf("at %u ms: the sine, 3D, 10 m to the right\n", now());
  CHECK("PlaySound", FMOD_System_PlaySound(sys, CHANNEL_FREE, sine3d, 1, &ch));
  CHECK("Set3DMinMaxDistance", FMOD_Channel_Set3DMinMaxDistance(ch, 1.0f, 10000.0f));
  CHECK("Set3DAttributes", FMOD_Channel_Set3DAttributes(ch, &right, &origin));
  CHECK("SetPaused", FMOD_Channel_SetPaused(ch, 0));
  run_until(now() + 1000);
  printf("at %u ms: stop\n", now());
  CHECK("Stop", FMOD_Channel_Stop(ch));

  // 3. a sound of the game's banks, streamed
  if (argc > 3) {
    void *bank, *sub; int n, type, fmt, chans, sbits; unsigned ms;
    printf("at %u ms: open %s\n", now(), argv[2]);
    CHECK("CreateStream", FMOD_System_CreateStream(sys, argv[2], MODE_2D | MODE_SOFTWARE | MODE_LOOP_OFF, 0, &bank));
    CHECK("GetNumSubSounds", FMOD_Sound_GetNumSubSounds(bank, &n)); printf("subsounds: %d\n", n);
    CHECK("GetSubSound", FMOD_Sound_GetSubSound(bank, atoi(argv[3]), &sub));
    CHECK("GetFormat", FMOD_Sound_GetFormat(sub, &type, &fmt, &chans, &sbits));
    CHECK("GetLength", FMOD_Sound_GetLength(sub, &ms, TIMEUNIT_MS));
    printf("subsound %s: type %d, format %d, %d channels, %d bits, %u ms\n", argv[3], type, fmt, chans, sbits, ms);
    printf("at %u ms: play it\n", now());
    CHECK("PlaySound", FMOD_System_PlaySound(sys, CHANNEL_FREE, sub, 0, &ch));
    start = now();
    run_until(start + 1000);
    CHECK("GetPosition", FMOD_Channel_GetPosition(ch, &ms, TIMEUNIT_MS));
    printf("at %u ms: played %u ms of it (%u ms after it started)\n", now(), ms, now() - start);
    CHECK("Stop", FMOD_Channel_Stop(ch));
    CHECK("Sound_Release", FMOD_Sound_Release(bank));
  }

  // 4. the sine through a reverb
  void *reverb;
  CHECK("CreateDSPByType", FMOD_System_CreateDSPByType(sys, DSP_SFXREVERB, &reverb));
  CHECK("SetParameter (room)", FMOD_DSP_SetParameter(reverb, REVERB_ROOM, -1000.0f));
  CHECK("SetParameter (decay time)", FMOD_DSP_SetParameter(reverb, REVERB_DECAYTIME, 1.5f));
  CHECK("SetParameter (reverb level)", FMOD_DSP_SetParameter(reverb, REVERB_REVERBLEVEL, 0.0f));
  CHECK("AddDSP", FMOD_System_AddDSP(sys, reverb, 0));
  CHECK("SetBypass", FMOD_DSP_SetBypass(reverb, 0));
  printf("at %u ms: the sine through a reverb\n", now());
  CHECK("PlaySound", FMOD_System_PlaySound(sys, CHANNEL_FREE, sine, 0, &ch));
  start = now();
  run_until(start + 250);
  printf("at %u ms: stop\n", now());
  CHECK("Stop", FMOD_Channel_Stop(ch));
  run_until(start + 1000);
  int playing; CHECK("GetChannelsPlaying", FMOD_System_GetChannelsPlaying(sys, &playing)); printf("channels playing: %d\n", playing);
  CHECK("DSP_Remove", FMOD_DSP_Remove(reverb));
  CHECK("DSP_Release", FMOD_DSP_Release(reverb));
  printf("at %u ms: close\n", now());
  CHECK("Sound_Release", FMOD_Sound_Release(sine3d));
  CHECK("Sound_Release", FMOD_Sound_Release(sine));
  CHECK("Close", FMOD_System_Close(sys));
  CHECK("Release", FMOD_System_Release(sys));
  printf("at %u ms: the end\n", now());
  return 0;
}
// The program runs on a thread of its own while the first one waits for it: on a virtual clock a sleep on the first
// thread would move the clock at once, ahead of FMOD's threads, and so would the sleeps FMOD makes inside its calls
// while it waits for them (docs/spec/sessions.md, Time); on another thread a sleep waits until every thread waits,
// so each run is the same.
int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  if (output_type(argc, argv) < 0) { printf("usage: fmodex.exe auto|nosound|wavwriter|dsound|winmm|wasapi [<bank.fsb> <subsound>]\n"); return 2; }
  argc_ = argc; argv_ = argv;
  HANDLE t = CreateThread(NULL, 0, program, NULL, 0, NULL); DWORD code = 1;
  WaitForSingleObject(t, INFINITE); GetExitCodeThread(t, &code);
  return (int)code;
}
