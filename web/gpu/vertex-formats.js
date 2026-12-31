// SPDX-License-Identifier: GPL-2.0-or-later
// The DXGI formats a vertex input may have, as WebGPU names them, and the bytes of each
export const VERTEX_FORMATS = { 2: 'float32x4', 3: 'uint32x4', 4: 'sint32x4', 6: 'float32x3', 7: 'uint32x3', 8: 'sint32x3', 10: 'float16x4', 11: 'unorm16x4', 12: 'uint16x4', 13: 'snorm16x4', 14: 'sint16x4',
  16: 'float32x2', 17: 'uint32x2', 18: 'sint32x2', 24: 'unorm10-10-10-2', 28: 'unorm8x4', 30: 'uint8x4', 31: 'snorm8x4', 32: 'sint8x4', 34: 'float16x2', 35: 'unorm16x2', 36: 'uint16x2', 37: 'snorm16x2', 38: 'sint16x2',
  41: 'float32', 42: 'uint32', 43: 'sint32', 87: 'unorm8x4-bgra',
  49: 'unorm8x2', 50: 'uint8x2', 51: 'snorm8x2', 52: 'sint8x2', 54: 'float16', 56: 'unorm16', 57: 'uint16', 58: 'snorm16', 59: 'sint16', 61: 'unorm8', 62: 'uint8', 63: 'snorm8', 64: 'sint8' };
export const VERTEX_SIZE = { float32x4: 16, uint32x4: 16, sint32x4: 16, float32x3: 12, uint32x3: 12, sint32x3: 12, float32x2: 8, uint32x2: 8, sint32x2: 8, float16x4: 8, unorm16x4: 8, uint16x4: 8, snorm16x4: 8, sint16x4: 8,
  unorm8x2: 2, uint8x2: 2, snorm8x2: 2, sint8x2: 2, float16: 2, unorm16: 2, uint16: 2, snorm16: 2, sint16: 2, unorm8: 1, uint8: 1, snorm8: 1, sint8: 1 };   // (4: any other)
