// SPDX-License-Identifier: GPL-2.0-or-later
// msacm32 for Windows desktop apps: the Audio Compression Manager of a system with no codec installed. FMOD Ex asks
// it to decode a WAV file whose data is compressed (ADPCM, GSM, MP3 in a WAV); here no format can be converted, so
// opening such a file fails as it does where the codec is missing. (A game's sound banks, FSB files, are decoded by
// FMOD itself and never come here.)
#include "../rt.h"

#define MMSYSERR_INVALHANDLE 5u
#define MMSYSERR_INVALPARAM 11u
#define ACMERR_NOTPOSSIBLE 512u
// (driver, source format, destination format, its size, flags)
IMP(msacm32, acmFormatSuggest) {
  if (!ARG(1) || !ARG(2)) { RET(MMSYSERR_INVALPARAM); return; }
  if (rt_trace) rt_log("msacm32: no codec for format 0x%x (%u Hz, %u channels)", M16(ARG(1)), M32(ARG(1) + 4), M16(ARG(1) + 2));
  RET(ACMERR_NOTPOSSIBLE);
}
// (&stream, driver, source format, destination format, filter, callback, instance, flags)
IMP(msacm32, acmStreamOpen) {
  if (ARG(0)) M32(ARG(0)) = 0;
  if (!ARG(2) || !ARG(3)) { RET(MMSYSERR_INVALPARAM); return; }
  if (rt_trace) rt_log("msacm32: no codec from format 0x%x to 0x%x", M16(ARG(2)), M16(ARG(3)));
  RET(ACMERR_NOTPOSSIBLE);
}
// no stream is ever open: every handle is not one
IMP(msacm32, acmStreamClose) { RET(MMSYSERR_INVALHANDLE); }
IMP(msacm32, acmStreamSize) { RET(MMSYSERR_INVALHANDLE); }
IMP(msacm32, acmStreamPrepareHeader) { RET(MMSYSERR_INVALHANDLE); }
IMP(msacm32, acmStreamUnprepareHeader) { RET(MMSYSERR_INVALHANDLE); }
IMP(msacm32, acmStreamConvert) { RET(MMSYSERR_INVALHANDLE); }
IMP(msacm32, acmStreamReset) { RET(MMSYSERR_INVALHANDLE); }
