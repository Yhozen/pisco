// SPDX-License-Identifier: GPL-2.0-or-later
// written by tools/gen-dotnet-natives.mjs from the NATIVE lines of rt/dotnet/*.c
static void thunk_D(void *fn, MonoInterpMethodArguments *a) { RESULT(double) = ((double (*)(void))fn)(); }
static void thunk_DD(void *fn, MonoInterpMethodArguments *a) { RESULT(double) = ((double (*)(double))fn)(ARG_D(0)); }
static void thunk_DDD(void *fn, MonoInterpMethodArguments *a) { RESULT(double) = ((double (*)(double, double))fn)(ARG_D(0), ARG_D(1)); }
static void thunk_DDDD(void *fn, MonoInterpMethodArguments *a) { RESULT(double) = ((double (*)(double, double, double))fn)(ARG_D(0), ARG_D(1), ARG_D(2)); }
static void thunk_DDI(void *fn, MonoInterpMethodArguments *a) { RESULT(double) = ((double (*)(double, int))fn)(ARG_D(0), ARG_I(0)); }
static void thunk_DI(void *fn, MonoInterpMethodArguments *a) { RESULT(double) = ((double (*)(int))fn)(ARG_I(0)); }
static void thunk_FF(void *fn, MonoInterpMethodArguments *a) { RESULT(float) = ((float (*)(float))fn)(ARG_F(0)); }
static void thunk_FFF(void *fn, MonoInterpMethodArguments *a) { RESULT(float) = ((float (*)(float, float))fn)(ARG_F(0), ARG_F(1)); }
static void thunk_FFFF(void *fn, MonoInterpMethodArguments *a) { RESULT(float) = ((float (*)(float, float, float))fn)(ARG_F(0), ARG_F(1), ARG_F(2)); }
static void thunk_FFI(void *fn, MonoInterpMethodArguments *a) { RESULT(float) = ((float (*)(float, int))fn)(ARG_F(0), ARG_I(0)); }
static void thunk_FI(void *fn, MonoInterpMethodArguments *a) { RESULT(float) = ((float (*)(int))fn)(ARG_I(0)); }
static void thunk_I(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(void))fn)(); }
static void thunk_ID(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(double))fn)(ARG_D(0)); }
static void thunk_IF(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(float))fn)(ARG_F(0)); }
static void thunk_II(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int))fn)(ARG_I(0)); }
static void thunk_IIF(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, float))fn)(ARG_I(0), ARG_F(0)); }
static void thunk_III(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int))fn)(ARG_I(0), ARG_I(1)); }
static void thunk_IIII(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2)); }
static void thunk_IIIII(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3)); }
static void thunk_IIIIII(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4)); }
static void thunk_IIIIIII(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4), ARG_I(5)); }
static void thunk_IIIIIIII(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int, int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4), ARG_I(5), ARG_I(6)); }
static void thunk_IIIIIIIII(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int, int, int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4), ARG_I(5), ARG_I(6), ARG_I(7)); }
static void thunk_IIIIIIIIII(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int, int, int, int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4), ARG_I(5), ARG_I(6), ARG_I(7), ARG_I(8)); }
static void thunk_IIIIL(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int, int, s64))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_L(3)); }
static void thunk_IIIL(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, int, s64))fn)(ARG_I(0), ARG_I(1), ARG_L(2)); }
static void thunk_IIL(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, s64))fn)(ARG_I(0), ARG_L(1)); }
static void thunk_IILI(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, s64, int))fn)(ARG_I(0), ARG_L(1), ARG_I(3)); }
static void thunk_IILL(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, s64, s64))fn)(ARG_I(0), ARG_L(1), ARG_L(3)); }
static void thunk_IILLI(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(int, s64, s64, int))fn)(ARG_I(0), ARG_L(1), ARG_L(3), ARG_I(5)); }
static void thunk_IL(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(s64))fn)(ARG_L(0)); }
static void thunk_ILI(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(s64, int))fn)(ARG_L(0), ARG_I(2)); }
static void thunk_ILL(void *fn, MonoInterpMethodArguments *a) { RESULT(int) = ((int (*)(s64, s64))fn)(ARG_L(0), ARG_L(2)); }
static void thunk_L(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(void))fn)(); }
static void thunk_LD(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(double))fn)(ARG_D(0)); }
static void thunk_LI(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(int))fn)(ARG_I(0)); }
static void thunk_LII(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(int, int))fn)(ARG_I(0), ARG_I(1)); }
static void thunk_LIII(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2)); }
static void thunk_LIIIL(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(int, int, int, s64))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_L(3)); }
static void thunk_LIL(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(int, s64))fn)(ARG_I(0), ARG_L(1)); }
static void thunk_LILI(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(int, s64, int))fn)(ARG_I(0), ARG_L(1), ARG_I(3)); }
static void thunk_LILL(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(int, s64, s64))fn)(ARG_I(0), ARG_L(1), ARG_L(3)); }
static void thunk_LL(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(s64))fn)(ARG_L(0)); }
static void thunk_LLL(void *fn, MonoInterpMethodArguments *a) { RESULT(s64) = ((s64 (*)(s64, s64))fn)(ARG_L(0), ARG_L(2)); }
static void thunk_V(void *fn, MonoInterpMethodArguments *a) { (void)a; ((void (*)(void))fn)(); }
static void thunk_VDDDDDD(void *fn, MonoInterpMethodArguments *a) { ((void (*)(double, double, double, double, double, double))fn)(ARG_D(0), ARG_D(1), ARG_D(2), ARG_D(3), ARG_D(4), ARG_D(5)); }
static void thunk_VF(void *fn, MonoInterpMethodArguments *a) { ((void (*)(float))fn)(ARG_F(0)); }
static void thunk_VFFFF(void *fn, MonoInterpMethodArguments *a) { ((void (*)(float, float, float, float))fn)(ARG_F(0), ARG_F(1), ARG_F(2), ARG_F(3)); }
static void thunk_VI(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int))fn)(ARG_I(0)); }
static void thunk_VID(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, double))fn)(ARG_I(0), ARG_D(0)); }
static void thunk_VIF(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, float))fn)(ARG_I(0), ARG_F(0)); }
static void thunk_VIFF(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, float, float))fn)(ARG_I(0), ARG_F(0), ARG_F(1)); }
static void thunk_VII(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, int))fn)(ARG_I(0), ARG_I(1)); }
static void thunk_VIII(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2)); }
static void thunk_VIIII(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3)); }
static void thunk_VIIIII(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4)); }
static void thunk_VIIIIII(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4), ARG_I(5)); }
static void thunk_VIIIIIII(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, int, int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4), ARG_I(5), ARG_I(6)); }
static void thunk_VIIIIIIII(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, int, int, int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4), ARG_I(5), ARG_I(6), ARG_I(7)); }
static void thunk_VIIIIIIIII(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, int, int, int, int, int, int, int, int))fn)(ARG_I(0), ARG_I(1), ARG_I(2), ARG_I(3), ARG_I(4), ARG_I(5), ARG_I(6), ARG_I(7), ARG_I(8)); }
static void thunk_VIIL(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, int, s64))fn)(ARG_I(0), ARG_I(1), ARG_L(2)); }
static void thunk_VIL(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, s64))fn)(ARG_I(0), ARG_L(1)); }
static void thunk_VILI(void *fn, MonoInterpMethodArguments *a) { ((void (*)(int, s64, int))fn)(ARG_I(0), ARG_L(1), ARG_I(3)); }
static void thunk_VL(void *fn, MonoInterpMethodArguments *a) { ((void (*)(s64))fn)(ARG_L(0)); }
static void thunk_VLI(void *fn, MonoInterpMethodArguments *a) { ((void (*)(s64, int))fn)(ARG_L(0), ARG_I(2)); }
static const struct { const char *shape; void *thunk; } native_thunks[] = {
  {"D", thunk_D},
  {"DD", thunk_DD},
  {"DDD", thunk_DDD},
  {"DDDD", thunk_DDDD},
  {"DDI", thunk_DDI},
  {"DI", thunk_DI},
  {"FF", thunk_FF},
  {"FFF", thunk_FFF},
  {"FFFF", thunk_FFFF},
  {"FFI", thunk_FFI},
  {"FI", thunk_FI},
  {"I", thunk_I},
  {"ID", thunk_ID},
  {"IF", thunk_IF},
  {"II", thunk_II},
  {"IIF", thunk_IIF},
  {"III", thunk_III},
  {"IIII", thunk_IIII},
  {"IIIII", thunk_IIIII},
  {"IIIIII", thunk_IIIIII},
  {"IIIIIII", thunk_IIIIIII},
  {"IIIIIIII", thunk_IIIIIIII},
  {"IIIIIIIII", thunk_IIIIIIIII},
  {"IIIIIIIIII", thunk_IIIIIIIIII},
  {"IIIIL", thunk_IIIIL},
  {"IIIL", thunk_IIIL},
  {"IIL", thunk_IIL},
  {"IILI", thunk_IILI},
  {"IILL", thunk_IILL},
  {"IILLI", thunk_IILLI},
  {"IL", thunk_IL},
  {"ILI", thunk_ILI},
  {"ILL", thunk_ILL},
  {"L", thunk_L},
  {"LD", thunk_LD},
  {"LI", thunk_LI},
  {"LII", thunk_LII},
  {"LIII", thunk_LIII},
  {"LIIIL", thunk_LIIIL},
  {"LIL", thunk_LIL},
  {"LILI", thunk_LILI},
  {"LILL", thunk_LILL},
  {"LL", thunk_LL},
  {"LLL", thunk_LLL},
  {"V", thunk_V},
  {"VDDDDDD", thunk_VDDDDDD},
  {"VF", thunk_VF},
  {"VFFFF", thunk_VFFFF},
  {"VI", thunk_VI},
  {"VID", thunk_VID},
  {"VIF", thunk_VIF},
  {"VIFF", thunk_VIFF},
  {"VII", thunk_VII},
  {"VIII", thunk_VIII},
  {"VIIII", thunk_VIIII},
  {"VIIIII", thunk_VIIIII},
  {"VIIIIII", thunk_VIIIIII},
  {"VIIIIIII", thunk_VIIIIIII},
  {"VIIIIIIII", thunk_VIIIIIIII},
  {"VIIIIIIIII", thunk_VIIIIIIIII},
  {"VIIL", thunk_VIIL},
  {"VIL", thunk_VIL},
  {"VILI", thunk_VILI},
  {"VL", thunk_VL},
  {"VLI", thunk_VLI},
};
typedef struct { const char *name; void *fn; } NativeFunction;
typedef struct { const char *name; const NativeFunction *functions; } NativeLibrary;
extern void CryptoNative_EnsureOpenSslInitialized();
extern void CryptoNative_OpenSslVersionNumber();
extern void CryptoNative_GetMaxMdSize();
extern void CryptoNative_ErrClearError();
extern void CryptoNative_ErrPeekLastError();
extern void CryptoNative_GetRandomBytes();
extern void CryptoNative_EvpMd5();
extern void CryptoNative_EvpSha1();
extern void CryptoNative_EvpSha256();
extern void CryptoNative_EvpSha384();
extern void CryptoNative_EvpSha512();
extern void CryptoNative_EvpMdSize();
extern void CryptoNative_EvpMdCtxCreate();
extern void CryptoNative_EvpMdCtxDestroy();
extern void CryptoNative_EvpDigestReset();
extern void CryptoNative_EvpDigestUpdate();
extern void CryptoNative_EvpDigestFinalEx();
extern void CryptoNative_EvpDigestCurrent();
extern void CryptoNative_EvpDigestOneShot();
extern void CryptoNative_HmacCreate();
extern void CryptoNative_HmacDestroy();
extern void CryptoNative_HmacReset();
extern void CryptoNative_HmacUpdate();
extern void CryptoNative_HmacFinal();
extern void CryptoNative_HmacCurrent();
extern void CryptoNative_HmacOneShot();
static const NativeFunction functions_libSystem_Security_Cryptography_Native_OpenSsl[] = {
  {"CryptoNative_EnsureOpenSslInitialized", CryptoNative_EnsureOpenSslInitialized},
  {"CryptoNative_OpenSslVersionNumber", CryptoNative_OpenSslVersionNumber},
  {"CryptoNative_GetMaxMdSize", CryptoNative_GetMaxMdSize},
  {"CryptoNative_ErrClearError", CryptoNative_ErrClearError},
  {"CryptoNative_ErrPeekLastError", CryptoNative_ErrPeekLastError},
  {"CryptoNative_GetRandomBytes", CryptoNative_GetRandomBytes},
  {"CryptoNative_EvpMd5", CryptoNative_EvpMd5},
  {"CryptoNative_EvpSha1", CryptoNative_EvpSha1},
  {"CryptoNative_EvpSha256", CryptoNative_EvpSha256},
  {"CryptoNative_EvpSha384", CryptoNative_EvpSha384},
  {"CryptoNative_EvpSha512", CryptoNative_EvpSha512},
  {"CryptoNative_EvpMdSize", CryptoNative_EvpMdSize},
  {"CryptoNative_EvpMdCtxCreate", CryptoNative_EvpMdCtxCreate},
  {"CryptoNative_EvpMdCtxDestroy", CryptoNative_EvpMdCtxDestroy},
  {"CryptoNative_EvpDigestReset", CryptoNative_EvpDigestReset},
  {"CryptoNative_EvpDigestUpdate", CryptoNative_EvpDigestUpdate},
  {"CryptoNative_EvpDigestFinalEx", CryptoNative_EvpDigestFinalEx},
  {"CryptoNative_EvpDigestCurrent", CryptoNative_EvpDigestCurrent},
  {"CryptoNative_EvpDigestOneShot", CryptoNative_EvpDigestOneShot},
  {"CryptoNative_HmacCreate", CryptoNative_HmacCreate},
  {"CryptoNative_HmacDestroy", CryptoNative_HmacDestroy},
  {"CryptoNative_HmacReset", CryptoNative_HmacReset},
  {"CryptoNative_HmacUpdate", CryptoNative_HmacUpdate},
  {"CryptoNative_HmacFinal", CryptoNative_HmacFinal},
  {"CryptoNative_HmacCurrent", CryptoNative_HmacCurrent},
  {"CryptoNative_HmacOneShot", CryptoNative_HmacOneShot},
  {0, 0},
};
extern void FMOD_System_Create();
extern void FMOD_System_Init();
extern void FMOD_System_Close();
extern void FMOD_System_Release();
extern void FMOD_System_Update();
extern void FMOD_System_GetMasterChannelGroup();
extern void FMOD_System_CreateSound();
extern void FMOD_Sound_GetLength();
extern void FMOD_Sound_Release();
extern void FMOD_System_PlaySound();
extern void FMOD_ChannelGroup_SetVolume();
extern void FMOD_ChannelGroup_SetPitch();
extern void FMOD_ChannelGroup_SetPan();
extern void FMOD_ChannelGroup_SetPaused();
extern void FMOD_ChannelGroup_SetMode();
extern void FMOD_ChannelGroup_GetPaused();
extern void FMOD_ChannelGroup_GetVolume();
extern void FMOD_ChannelGroup_IsPlaying();
extern void FMOD_ChannelGroup_Stop();
extern void FMOD_Channel_SetVolume();
extern void FMOD_Channel_SetPitch();
extern void FMOD_Channel_SetPan();
extern void FMOD_Channel_SetPaused();
extern void FMOD_Channel_SetMode();
extern void FMOD_Channel_GetPaused();
extern void FMOD_Channel_GetVolume();
extern void FMOD_Channel_IsPlaying();
extern void FMOD_Channel_Stop();
extern void FMOD_Channel_GetPosition();
extern void FMOD_Channel_SetPosition();
static const NativeFunction functions_fmod[] = {
  {"FMOD_System_Create", FMOD_System_Create},
  {"FMOD_System_Init", FMOD_System_Init},
  {"FMOD_System_Close", FMOD_System_Close},
  {"FMOD_System_Release", FMOD_System_Release},
  {"FMOD_System_Update", FMOD_System_Update},
  {"FMOD_System_GetMasterChannelGroup", FMOD_System_GetMasterChannelGroup},
  {"FMOD_System_CreateSound", FMOD_System_CreateSound},
  {"FMOD_Sound_GetLength", FMOD_Sound_GetLength},
  {"FMOD_Sound_Release", FMOD_Sound_Release},
  {"FMOD_System_PlaySound", FMOD_System_PlaySound},
  {"FMOD_ChannelGroup_SetVolume", FMOD_ChannelGroup_SetVolume},
  {"FMOD_ChannelGroup_SetPitch", FMOD_ChannelGroup_SetPitch},
  {"FMOD_ChannelGroup_SetPan", FMOD_ChannelGroup_SetPan},
  {"FMOD_ChannelGroup_SetPaused", FMOD_ChannelGroup_SetPaused},
  {"FMOD_ChannelGroup_SetMode", FMOD_ChannelGroup_SetMode},
  {"FMOD_ChannelGroup_GetPaused", FMOD_ChannelGroup_GetPaused},
  {"FMOD_ChannelGroup_GetVolume", FMOD_ChannelGroup_GetVolume},
  {"FMOD_ChannelGroup_IsPlaying", FMOD_ChannelGroup_IsPlaying},
  {"FMOD_ChannelGroup_Stop", FMOD_ChannelGroup_Stop},
  {"FMOD_Channel_SetVolume", FMOD_Channel_SetVolume},
  {"FMOD_Channel_SetPitch", FMOD_Channel_SetPitch},
  {"FMOD_Channel_SetPan", FMOD_Channel_SetPan},
  {"FMOD_Channel_SetPaused", FMOD_Channel_SetPaused},
  {"FMOD_Channel_SetMode", FMOD_Channel_SetMode},
  {"FMOD_Channel_GetPaused", FMOD_Channel_GetPaused},
  {"FMOD_Channel_GetVolume", FMOD_Channel_GetVolume},
  {"FMOD_Channel_IsPlaying", FMOD_Channel_IsPlaying},
  {"FMOD_Channel_Stop", FMOD_Channel_Stop},
  {"FMOD_Channel_GetPosition", FMOD_Channel_GetPosition},
  {"FMOD_Channel_SetPosition", FMOD_Channel_SetPosition},
  {0, 0},
};
extern void glMatrixMode();
extern void glLoadIdentity();
extern void glLoadMatrixf();
extern void glLoadMatrixd();
extern void glMultMatrixf();
extern void glOrtho();
extern void glPushMatrix();
extern void glPopMatrix();
extern void glEnable();
extern void glDisable();
extern void glBlendFunc();
extern void glCullFace();
extern void glLineWidth();
extern void glLineStipple();
extern void glViewport();
extern void glPushAttrib();
extern void glPopAttrib();
extern void glClearColor();
extern void glGetError();
extern void glGetString();
extern void glGenTextures();
extern void glDeleteTextures();
extern void glBindTexture();
extern void glTexParameteri();
extern void glTexImage2D();
extern void glCopyTexImage2D();
extern void glGenFramebuffers();
extern void glDeleteFramebuffers();
extern void glBindFramebuffer();
extern void glFramebufferTexture2D();
extern void glCheckFramebufferStatus();
extern void glDrawBuffer();
extern void glClear();
extern void glCreateShader();
extern void glShaderSource();
extern void glCompileShader();
extern void glGetShaderiv();
extern void glGetShaderInfoLog();
extern void glDeleteShader();
extern void glCreateProgram();
extern void glAttachShader();
extern void glDetachShader();
extern void glLinkProgram();
extern void glGetProgramiv();
extern void glGetProgramInfoLog();
extern void glDeleteProgram();
extern void glUseProgram();
extern void glGetUniformLocation();
extern void glUniform1i();
extern void glUniform1f();
extern void glUniform2f();
extern void glUniform2fv();
extern void glUniform3fv();
extern void glVertexPointer();
extern void glTexCoordPointer();
extern void glNormalPointer();
extern void glColorPointer();
extern void glSecondaryColorPointer();
extern void glEnableClientState();
extern void glDisableClientState();
extern void glDrawArrays();
static const NativeFunction functions_opengl32[] = {
  {"glMatrixMode", glMatrixMode},
  {"glLoadIdentity", glLoadIdentity},
  {"glLoadMatrixf", glLoadMatrixf},
  {"glLoadMatrixd", glLoadMatrixd},
  {"glMultMatrixf", glMultMatrixf},
  {"glOrtho", glOrtho},
  {"glPushMatrix", glPushMatrix},
  {"glPopMatrix", glPopMatrix},
  {"glEnable", glEnable},
  {"glDisable", glDisable},
  {"glBlendFunc", glBlendFunc},
  {"glCullFace", glCullFace},
  {"glLineWidth", glLineWidth},
  {"glLineStipple", glLineStipple},
  {"glViewport", glViewport},
  {"glPushAttrib", glPushAttrib},
  {"glPopAttrib", glPopAttrib},
  {"glClearColor", glClearColor},
  {"glGetError", glGetError},
  {"glGetString", glGetString},
  {"glGenTextures", glGenTextures},
  {"glDeleteTextures", glDeleteTextures},
  {"glBindTexture", glBindTexture},
  {"glTexParameteri", glTexParameteri},
  {"glTexImage2D", glTexImage2D},
  {"glCopyTexImage2D", glCopyTexImage2D},
  {"glGenFramebuffers", glGenFramebuffers},
  {"glDeleteFramebuffers", glDeleteFramebuffers},
  {"glBindFramebuffer", glBindFramebuffer},
  {"glFramebufferTexture2D", glFramebufferTexture2D},
  {"glCheckFramebufferStatus", glCheckFramebufferStatus},
  {"glDrawBuffer", glDrawBuffer},
  {"glClear", glClear},
  {"glCreateShader", glCreateShader},
  {"glShaderSource", glShaderSource},
  {"glCompileShader", glCompileShader},
  {"glGetShaderiv", glGetShaderiv},
  {"glGetShaderInfoLog", glGetShaderInfoLog},
  {"glDeleteShader", glDeleteShader},
  {"glCreateProgram", glCreateProgram},
  {"glAttachShader", glAttachShader},
  {"glDetachShader", glDetachShader},
  {"glLinkProgram", glLinkProgram},
  {"glGetProgramiv", glGetProgramiv},
  {"glGetProgramInfoLog", glGetProgramInfoLog},
  {"glDeleteProgram", glDeleteProgram},
  {"glUseProgram", glUseProgram},
  {"glGetUniformLocation", glGetUniformLocation},
  {"glUniform1i", glUniform1i},
  {"glUniform1f", glUniform1f},
  {"glUniform2f", glUniform2f},
  {"glUniform2fv", glUniform2fv},
  {"glUniform3fv", glUniform3fv},
  {"glVertexPointer", glVertexPointer},
  {"glTexCoordPointer", glTexCoordPointer},
  {"glNormalPointer", glNormalPointer},
  {"glColorPointer", glColorPointer},
  {"glSecondaryColorPointer", glSecondaryColorPointer},
  {"glEnableClientState", glEnableClientState},
  {"glDisableClientState", glDisableClientState},
  {"glDrawArrays", glDrawArrays},
  {0, 0},
};
extern void SDL_PollEvent();
extern void SDL_PumpEvents();
extern void SDL_GetMouseState();
extern void SDL_Init();
extern void SDL_InitSubSystem();
extern void SDL_Quit();
extern void SDL_GetError();
extern void SDL_ClearError();
extern void SDL_GetPlatform();
extern void SDL_CreateWindow();
extern void SDL_DestroyWindow();
extern void SDL_SetWindowSize();
extern void SDL_SetWindowPosition();
extern void SDL_SetWindowBordered();
extern void SDL_SetWindowFullscreen();
extern void SDL_SetWindowIcon();
extern void SDL_DisableScreenSaver();
extern void SDL_EnableScreenSaver();
extern void SDL_SetHint();
extern void SDL_SetHintWithPriority();
extern void SDL_ShowSimpleMessageBox();
extern void SDL_HasClipboardText();
extern void SDL_GetClipboardText();
extern void SDL_free();
extern void SDL_CreateRGBSurfaceFrom();
extern void SDL_FreeSurface();
extern void SDL_CreateColorCursor();
extern void SDL_GetCursor();
extern void SDL_SetCursor();
extern void SDL_FreeCursor();
extern void SDL_ShowCursor();
extern void SDL_GL_SetAttribute();
extern void SDL_GL_CreateContext();
extern void SDL_GL_DeleteContext();
extern void SDL_GL_GetProcAddress();
extern void SDL_GL_GetSwapInterval();
extern void SDL_GL_SetSwapInterval();
extern void SDL_GL_SwapWindow();
extern void SDL_NumJoysticks();
extern void SDL_IsGameController();
extern void SDL_JoystickOpen();
extern void SDL_JoystickClose();
extern void SDL_JoystickNumAxes();
extern void SDL_JoystickNumButtons();
extern void SDL_JoystickGetAxis();
extern void SDL_JoystickGetButton();
extern void SDL_GameControllerOpen();
extern void SDL_GameControllerClose();
extern void SDL_GameControllerGetJoystick();
extern void SDL_GameControllerUpdate();
extern void SDL_GameControllerGetAxis();
extern void SDL_GameControllerGetButton();
static const NativeFunction functions_SDL2[] = {
  {"SDL_PollEvent", SDL_PollEvent},
  {"SDL_PumpEvents", SDL_PumpEvents},
  {"SDL_GetMouseState", SDL_GetMouseState},
  {"SDL_Init", SDL_Init},
  {"SDL_InitSubSystem", SDL_InitSubSystem},
  {"SDL_Quit", SDL_Quit},
  {"SDL_GetError", SDL_GetError},
  {"SDL_ClearError", SDL_ClearError},
  {"SDL_GetPlatform", SDL_GetPlatform},
  {"SDL_CreateWindow", SDL_CreateWindow},
  {"SDL_DestroyWindow", SDL_DestroyWindow},
  {"SDL_SetWindowSize", SDL_SetWindowSize},
  {"SDL_SetWindowPosition", SDL_SetWindowPosition},
  {"SDL_SetWindowBordered", SDL_SetWindowBordered},
  {"SDL_SetWindowFullscreen", SDL_SetWindowFullscreen},
  {"SDL_SetWindowIcon", SDL_SetWindowIcon},
  {"SDL_DisableScreenSaver", SDL_DisableScreenSaver},
  {"SDL_EnableScreenSaver", SDL_EnableScreenSaver},
  {"SDL_SetHint", SDL_SetHint},
  {"SDL_SetHintWithPriority", SDL_SetHintWithPriority},
  {"SDL_ShowSimpleMessageBox", SDL_ShowSimpleMessageBox},
  {"SDL_HasClipboardText", SDL_HasClipboardText},
  {"SDL_GetClipboardText", SDL_GetClipboardText},
  {"SDL_free", SDL_free},
  {"SDL_CreateRGBSurfaceFrom", SDL_CreateRGBSurfaceFrom},
  {"SDL_FreeSurface", SDL_FreeSurface},
  {"SDL_CreateColorCursor", SDL_CreateColorCursor},
  {"SDL_GetCursor", SDL_GetCursor},
  {"SDL_SetCursor", SDL_SetCursor},
  {"SDL_FreeCursor", SDL_FreeCursor},
  {"SDL_ShowCursor", SDL_ShowCursor},
  {"SDL_GL_SetAttribute", SDL_GL_SetAttribute},
  {"SDL_GL_CreateContext", SDL_GL_CreateContext},
  {"SDL_GL_DeleteContext", SDL_GL_DeleteContext},
  {"SDL_GL_GetProcAddress", SDL_GL_GetProcAddress},
  {"SDL_GL_GetSwapInterval", SDL_GL_GetSwapInterval},
  {"SDL_GL_SetSwapInterval", SDL_GL_SetSwapInterval},
  {"SDL_GL_SwapWindow", SDL_GL_SwapWindow},
  {"SDL_NumJoysticks", SDL_NumJoysticks},
  {"SDL_IsGameController", SDL_IsGameController},
  {"SDL_JoystickOpen", SDL_JoystickOpen},
  {"SDL_JoystickClose", SDL_JoystickClose},
  {"SDL_JoystickNumAxes", SDL_JoystickNumAxes},
  {"SDL_JoystickNumButtons", SDL_JoystickNumButtons},
  {"SDL_JoystickGetAxis", SDL_JoystickGetAxis},
  {"SDL_JoystickGetButton", SDL_JoystickGetButton},
  {"SDL_GameControllerOpen", SDL_GameControllerOpen},
  {"SDL_GameControllerClose", SDL_GameControllerClose},
  {"SDL_GameControllerGetJoystick", SDL_GameControllerGetJoystick},
  {"SDL_GameControllerUpdate", SDL_GameControllerUpdate},
  {"SDL_GameControllerGetAxis", SDL_GameControllerGetAxis},
  {"SDL_GameControllerGetButton", SDL_GameControllerGetButton},
  {0, 0},
};
extern void SystemNative_GetErrNo();
extern void SystemNative_SetErrNo();
extern void SystemNative_ConvertErrorPlatformToPal();
extern void SystemNative_ConvertErrorPalToPlatform();
extern void SystemNative_StrErrorR();
extern void SystemNative_Open();
extern void SystemNative_Close();
extern void SystemNative_Read();
extern void SystemNative_Write();
extern void SystemNative_PRead();
extern void SystemNative_PWrite();
extern void SystemNative_PReadV();
extern void SystemNative_PWriteV();
extern void SystemNative_LSeek();
extern void SystemNative_FTruncate();
extern void SystemNative_FAllocate();
extern void SystemNative_FSync();
extern void SystemNative_FLock();
extern void SystemNative_LockFileRegion();
extern void SystemNative_PosixFAdvise();
extern void SystemNative_FChMod();
extern void SystemNative_ChMod();
extern void SystemNative_FUTimens();
extern void SystemNative_UTimensat();
extern void SystemNative_GetFileSystemType();
extern void SystemNative_Stat();
extern void SystemNative_LStat();
extern void SystemNative_FStat();
extern void SystemNative_Access();
extern void SystemNative_ReadLink();
extern void SystemNative_MkDir();
extern void SystemNative_RmDir();
extern void SystemNative_Unlink();
extern void SystemNative_Rename();
extern void SystemNative_CopyFile();
extern void SystemNative_Link();
extern void SystemNative_SymLink();
extern void SystemNative_CanGetHiddenFlag();
extern void SystemNative_LChflagsCanSetHiddenFlag();
extern void SystemNative_GetCwd();
extern void SystemNative_ChDir();
extern void SystemNative_OpenDir();
extern void SystemNative_GetReadDirRBufferSize();
extern void SystemNative_ReadDirR();
extern void SystemNative_CloseDir();
extern void SystemNative_Malloc();
extern void SystemNative_Calloc();
extern void SystemNative_Realloc();
extern void SystemNative_Free();
extern void SystemNative_AlignedAlloc();
extern void SystemNative_AlignedFree();
extern void SystemNative_GetEnv();
extern void SystemNative_GetEnviron();
extern void SystemNative_FreeEnviron();
extern void SystemNative_SysConf();
extern void SystemNative_SchedGetCpu();
extern void SystemNative_GetNonCryptographicallySecureRandomBytes();
extern void SystemNative_Log();
extern void SystemNative_LogError();
extern void SystemNative_SysLog();
extern void SystemNative_GetTimeZoneData();
extern void SystemNative_GetDefaultSearchOrderPseudoHandle();
extern void SystemNative_GetTimestamp();
extern void SystemNative_GetSystemTimeAsTicks();
extern void SystemNative_LowLevelMonitor_Create();
extern void SystemNative_LowLevelMonitor_Destroy();
extern void SystemNative_LowLevelMonitor_Acquire();
extern void SystemNative_LowLevelMonitor_Release();
extern void SystemNative_LowLevelMonitor_Signal_Release();
extern void SystemNative_LowLevelMonitor_Wait();
extern void SystemNative_LowLevelMonitor_TimedWait();
extern void SystemNative_Socket();
extern void SystemNative_Poll();
static const NativeFunction functions_libSystem_Native[] = {
  {"SystemNative_GetErrNo", SystemNative_GetErrNo},
  {"SystemNative_SetErrNo", SystemNative_SetErrNo},
  {"SystemNative_ConvertErrorPlatformToPal", SystemNative_ConvertErrorPlatformToPal},
  {"SystemNative_ConvertErrorPalToPlatform", SystemNative_ConvertErrorPalToPlatform},
  {"SystemNative_StrErrorR", SystemNative_StrErrorR},
  {"SystemNative_Open", SystemNative_Open},
  {"SystemNative_Close", SystemNative_Close},
  {"SystemNative_Read", SystemNative_Read},
  {"SystemNative_Write", SystemNative_Write},
  {"SystemNative_PRead", SystemNative_PRead},
  {"SystemNative_PWrite", SystemNative_PWrite},
  {"SystemNative_PReadV", SystemNative_PReadV},
  {"SystemNative_PWriteV", SystemNative_PWriteV},
  {"SystemNative_LSeek", SystemNative_LSeek},
  {"SystemNative_FTruncate", SystemNative_FTruncate},
  {"SystemNative_FAllocate", SystemNative_FAllocate},
  {"SystemNative_FSync", SystemNative_FSync},
  {"SystemNative_FLock", SystemNative_FLock},
  {"SystemNative_LockFileRegion", SystemNative_LockFileRegion},
  {"SystemNative_PosixFAdvise", SystemNative_PosixFAdvise},
  {"SystemNative_FChMod", SystemNative_FChMod},
  {"SystemNative_ChMod", SystemNative_ChMod},
  {"SystemNative_FUTimens", SystemNative_FUTimens},
  {"SystemNative_UTimensat", SystemNative_UTimensat},
  {"SystemNative_GetFileSystemType", SystemNative_GetFileSystemType},
  {"SystemNative_Stat", SystemNative_Stat},
  {"SystemNative_LStat", SystemNative_LStat},
  {"SystemNative_FStat", SystemNative_FStat},
  {"SystemNative_Access", SystemNative_Access},
  {"SystemNative_ReadLink", SystemNative_ReadLink},
  {"SystemNative_MkDir", SystemNative_MkDir},
  {"SystemNative_RmDir", SystemNative_RmDir},
  {"SystemNative_Unlink", SystemNative_Unlink},
  {"SystemNative_Rename", SystemNative_Rename},
  {"SystemNative_CopyFile", SystemNative_CopyFile},
  {"SystemNative_Link", SystemNative_Link},
  {"SystemNative_SymLink", SystemNative_SymLink},
  {"SystemNative_CanGetHiddenFlag", SystemNative_CanGetHiddenFlag},
  {"SystemNative_LChflagsCanSetHiddenFlag", SystemNative_LChflagsCanSetHiddenFlag},
  {"SystemNative_GetCwd", SystemNative_GetCwd},
  {"SystemNative_ChDir", SystemNative_ChDir},
  {"SystemNative_OpenDir", SystemNative_OpenDir},
  {"SystemNative_GetReadDirRBufferSize", SystemNative_GetReadDirRBufferSize},
  {"SystemNative_ReadDirR", SystemNative_ReadDirR},
  {"SystemNative_CloseDir", SystemNative_CloseDir},
  {"SystemNative_Malloc", SystemNative_Malloc},
  {"SystemNative_Calloc", SystemNative_Calloc},
  {"SystemNative_Realloc", SystemNative_Realloc},
  {"SystemNative_Free", SystemNative_Free},
  {"SystemNative_AlignedAlloc", SystemNative_AlignedAlloc},
  {"SystemNative_AlignedFree", SystemNative_AlignedFree},
  {"SystemNative_GetEnv", SystemNative_GetEnv},
  {"SystemNative_GetEnviron", SystemNative_GetEnviron},
  {"SystemNative_FreeEnviron", SystemNative_FreeEnviron},
  {"SystemNative_SysConf", SystemNative_SysConf},
  {"SystemNative_SchedGetCpu", SystemNative_SchedGetCpu},
  {"SystemNative_GetNonCryptographicallySecureRandomBytes", SystemNative_GetNonCryptographicallySecureRandomBytes},
  {"SystemNative_Log", SystemNative_Log},
  {"SystemNative_LogError", SystemNative_LogError},
  {"SystemNative_SysLog", SystemNative_SysLog},
  {"SystemNative_GetTimeZoneData", SystemNative_GetTimeZoneData},
  {"SystemNative_GetDefaultSearchOrderPseudoHandle", SystemNative_GetDefaultSearchOrderPseudoHandle},
  {"SystemNative_GetTimestamp", SystemNative_GetTimestamp},
  {"SystemNative_GetSystemTimeAsTicks", SystemNative_GetSystemTimeAsTicks},
  {"SystemNative_LowLevelMonitor_Create", SystemNative_LowLevelMonitor_Create},
  {"SystemNative_LowLevelMonitor_Destroy", SystemNative_LowLevelMonitor_Destroy},
  {"SystemNative_LowLevelMonitor_Acquire", SystemNative_LowLevelMonitor_Acquire},
  {"SystemNative_LowLevelMonitor_Release", SystemNative_LowLevelMonitor_Release},
  {"SystemNative_LowLevelMonitor_Signal_Release", SystemNative_LowLevelMonitor_Signal_Release},
  {"SystemNative_LowLevelMonitor_Wait", SystemNative_LowLevelMonitor_Wait},
  {"SystemNative_LowLevelMonitor_TimedWait", SystemNative_LowLevelMonitor_TimedWait},
  {"SystemNative_Socket", SystemNative_Socket},
  {"SystemNative_Poll", SystemNative_Poll},
  {0, 0},
};
static const NativeLibrary native_libraries[] = {
  {"libSystem.Security.Cryptography.Native.OpenSsl", functions_libSystem_Security_Cryptography_Native_OpenSsl},
  {"fmod", functions_fmod},
  {"opengl32", functions_opengl32},
  {"SDL2", functions_SDL2},
  {"libSystem.Native", functions_libSystem_Native},
};
