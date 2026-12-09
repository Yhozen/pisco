// SPDX-License-Identifier: GPL-2.0-or-later
// perf32: what the two 32-bit games spend their lifted code's time on, as six timed workloads (docs/speed.md#perf32).
// Chosen from a `node --cpu-prof` of Narbacular Drop's and Tag's sessions (the lifted functions with the most self
// time, their instructions read in the games' executables); x87 only, as Visual C++ 7.1 compiled them:
//   filter     D3DX's texture filter (the hottest lifted function of Narbacular Drop's session): float pixels averaged,
//              scaled, and stored as bytes with fistp, the control word set to truncate around the loop
//   ftol       the C runtime's _ftol2 (a float to a 64-bit integer: fistp, fild, the difference's sign, adc and sbb),
//              called for every value
//   cull       spheres against a frustum's planes: dot products, fcomp, fnstsw ax, test ah, 0x41 or 5, jnp or jp
//   matrix     D3DX's 4x4 matrix product (the hottest lifted function of Tag's session, 12 % of all its time): a
//              column of one matrix held in four registers, fld st(3) and fmul from memory, fxch and faddp, fstp, and
//              ffree for the four registers at the end of a column instead of popping them
//   transform  D3DX's vector code: points transformed and divided by w, normals normalized (fsqrt)
//   parse      D3DX's table-driven parser (its effect and shader compiler): 16-bit tables read with movsx, a
//              stack of states, branches; and its text measuring: bytes scanned to a zero
// Prints `<name>  <ms> ms  checksum <hex>` for each, as fixtures/bench does. No C runtime, no SSE: build.sh has the
// flags. The checksums are what the lifted code computes; tools/perf/ab.sh asks only that two builds agree.
typedef unsigned int u32; typedef unsigned long long u64; typedef long long s64; typedef short s16; typedef unsigned char u8;
__declspec(dllimport) void *__stdcall GetStdHandle(u32);
__declspec(dllimport) int __stdcall WriteFile(void *, const void *, u32, u32 *, void *);
__declspec(dllimport) void __stdcall ExitProcess(u32);
__declspec(dllimport) int __stdcall QueryPerformanceCounter(s64 *);
__declspec(dllimport) int __stdcall QueryPerformanceFrequency(s64 *);

static char line[128]; static u32 at;
static void out(void) { u32 w; WriteFile(GetStdHandle((u32)-11), line, at, &w, 0); at = 0; }
static void str(const char *s) { while (*s) line[at++] = *s++; }
static void num(u32 v) { char b[12]; int i = 12; do { b[--i] = '0' + v % 10; v /= 10; } while (v); while (i < 12) line[at++] = b[i++]; }
static void hex(u64 v) { for (int i = 15; i >= 0; i--) line[at++] = "0123456789abcdef"[(v >> (4 * i)) & 15]; }
static u32 seed = 12345;
static u32 rnd(void) { seed = seed * 1103515245u + 12345u; return seed >> 8; }
static float frnd(void) { return (float)(int)(rnd() & 0xffff) * (1.0f / 65536.0f); }   // [0, 1)

u32 get_fcw(void); void set_fcw(u32);
u32 ftol_run(const float *a, u32 n, u32 rounds, const float *scale);
u32 cull_run(const float *planes, const float *spheres, u32 n);
__asm__(".intel_syntax noprefix\n.text\n"
  ".globl _get_fcw\n_get_fcw: sub esp, 4\n fnstcw [esp]\n movzx eax, word ptr [esp]\n add esp, 4\n ret\n"
  ".globl _set_fcw\n_set_fcw: fldcw [esp+4]\n ret\n"
  // ftol2: ST0 to a 64-bit integer toward zero in edx:eax, ST0 popped (the C runtime's calling convention): rounded
  // to nearest by fistp, then one less (or more) when the rounding went past the value
  "ftol2: push ebp\n mov ebp, esp\n sub esp, 16\n fst dword ptr [esp+12]\n fld st(0)\n fistp qword ptr [esp]\n fild qword ptr [esp]\n"
  " fsubp st(1), st\n fstp dword ptr [esp+8]\n mov eax, [esp]\n mov edx, [esp+4]\n mov ecx, [esp+8]\n test ecx, 0x7fffffff\n je ftol2_done\n"
  " test dword ptr [esp+12], 0x80000000\n jnz ftol2_neg\n test ecx, ecx\n jns ftol2_done\n sub eax, 1\n sbb edx, 0\n jmp ftol2_done\n"
  "ftol2_neg: test ecx, ecx\n js ftol2_done\n add eax, 1\n adc edx, 0\nftol2_done: leave\n ret\n"
  // ftol_run(a, n, rounds, scale): every a[i] * *scale through ftol2, rounds times; the results summed and mixed
  ".globl _ftol_run\n_ftol_run: push ebx\n push esi\n push edi\n push ebp\n mov ebp, [esp+28]\n xor ebx, ebx\n xor edi, edi\n"
  "ftol_round: mov esi, [esp+20]\n mov ecx, [esp+24]\n"
  "ftol_next: fld dword ptr [esi]\n mov eax, [esp+32]\n fmul dword ptr [eax]\n push ecx\n call ftol2\n pop ecx\n"
  " add ebx, eax\n rol ebx, 3\n xor edi, edx\n add esi, 4\n dec ecx\n jnz ftol_next\n dec ebp\n jnz ftol_round\n"
  " mov eax, ebx\n xor eax, edi\n pop ebp\n pop edi\n pop esi\n pop ebx\n ret\n"
  // cull_run(planes, spheres, n): for each sphere (x, y, z, r), against six planes (a, b, c, d): outside when
  // d + r <= 0 for a plane (test ah, 0x41; jnp), inside when d - r > 0 for all six (test ah, 5; jp). Returns
  // outside * 65536 + inside * 256 + crossing
  ".globl _cull_run\n_cull_run: push ebx\n push esi\n push edi\n push ebp\n mov esi, [esp+24]\n mov ebp, [esp+28]\n xor ebx, ebx\n"
  "cull_sphere: mov edi, [esp+20]\n mov ecx, 6\n xor edx, edx\n"
  "cull_plane: fld dword ptr [edi]\n fmul dword ptr [esi]\n fld dword ptr [edi+4]\n fmul dword ptr [esi+4]\n faddp st(1), st\n"
  " fld dword ptr [edi+8]\n fmul dword ptr [esi+8]\n faddp st(1), st\n fadd dword ptr [edi+12]\n"
  " fld st(0)\n fadd dword ptr [esi+12]\n fcomp dword ptr [zero]\n fnstsw ax\n test ah, 0x41\n jnp cull_out\n"
  " fsub dword ptr [esi+12]\n fcomp dword ptr [zero]\n fnstsw ax\n test ah, 5\n jp cull_in\n inc edx\n"
  "cull_in: add edi, 16\n dec ecx\n jnz cull_plane\n cmp edx, 6\n jne cull_crossing\n add ebx, 256\n jmp cull_next\n"
  "cull_out: fstp st(0)\n add ebx, 65536\n jmp cull_next\n"
  "cull_crossing: inc ebx\n"
  "cull_next: add esi, 16\n dec ebp\n jnz cull_sphere\n mov eax, ebx\n pop ebp\n pop edi\n pop esi\n pop ebx\n ret\n"
  // matmul(out, a, b): out = a * b, 4x4 floats by rows, out apart from a and b. For each column j of b: b[0..3][j]
  // loaded, then each row of a against them, the sum stored into out[i][j]; the four registers freed, not popped
  // (TOP goes round the eight registers, as in D3DX)
  ".globl _matmul\n_matmul: push ebx\n push esi\n push edi\n mov ebx, [esp+16]\n mov ecx, [esp+20]\n mov edx, [esp+24]\n mov edi, -4\n"
  "matmul_column: fld dword ptr [edx+edi*4+0x10]\n fld dword ptr [edx+edi*4+0x20]\n fld dword ptr [edx+edi*4+0x30]\n fld dword ptr [edx+edi*4+0x40]\n mov esi, -16\n"
  "matmul_row: fld st(3)\n fmul dword ptr [ecx+esi*4+0x40]\n fld st(3)\n fmul dword ptr [ecx+esi*4+0x44]\n fld st(3)\n fmul dword ptr [ecx+esi*4+0x48]\n"
  " fld st(3)\n fmul dword ptr [ecx+esi*4+0x4c]\n fxch st(3)\n faddp st(1), st\n fxch st(2)\n faddp st(1), st\n faddp st(1), st\n"
  " fstp dword ptr [ebx+esi*4+0x40]\n add esi, 4\n jne matmul_row\n"
  " ffree st(3)\n ffree st(2)\n ffree st(1)\n ffree st(0)\n lea ebx, [ebx+4]\n inc edi\n jne matmul_column\n"
  " pop edi\n pop esi\n pop ebx\n ret\n"
  ".data\nzero: .long 0\n.text\n"
  );

// filter: a 256x256 RGBA float picture to 128x128 bytes, each output a 2x2 box with a tent's weights
#define W 256
static float img[W * W * 4]; static u8 small[W / 2 * W / 2 * 4];
static u64 filter(u32 rounds) {
  u64 sum = 0; u32 cw = get_fcw();
  for (u32 r = 0; r < rounds; r++) {
    set_fcw(cw | 0xc00);   // truncate, as the filter does around its loop
    float bias = (float)(int)(r & 7) * 0.0625f;
    for (int y = 0; y < W / 2; y++) for (int x = 0; x < W / 2; x++) {
      const float *p = img + ((2 * y) * W + 2 * x) * 4, *q = p + W * 4;
      u8 *o = small + (y * (W / 2) + x) * 4;
      for (int c = 0; c < 4; c++) {
        float v = ((p[c] + p[4 + c]) * 0.375f + (q[c] + q[4 + c]) * 0.125f) * 255.0f + bias;
        int i; __asm__("fistp dword ptr %0" : "=m"(i) : "t"(v) : "st");
        o[c] = i < 0 ? 0 : i > 255 ? 255 : (u8)i;
      }
    }
    set_fcw(cw);
    for (int i = 0; i < W / 2 * W / 2 * 4; i += 61) sum = sum * 31 + small[i];
  }
  return sum;
}

// ftol: 4,096 values, scaled to about +-1e6
#define N 4096
static float vals[N];
static u64 ftol(u32 rounds) { static const float scale = 1000000.0f; return ftol_run(vals, N, rounds, &scale); }

// cull: 4,096 spheres against six planes, moved a little each round
static float planes[6 * 4], spheres[N * 4];
static u64 cull(u32 rounds) {
  u64 sum = 0;
  for (u32 r = 0; r < rounds; r++) {
    for (int i = 0; i < N; i++) { spheres[4 * i] += 0.001f; spheres[4 * i + 1] -= 0.0005f; }
    sum = sum * 33 + cull_run(planes, spheres, N);
  }
  return sum;
}

// transform: a matrix product, then points through it (divided by w) and normals normalized
typedef struct { float m[4][4]; } M4;
void matmul(M4 *out, const M4 *a, const M4 *b);
static int fist(float v) { int q; __asm__("fistp dword ptr %0" : "=m"(q) : "t"(v) : "st"); return q; }

// matrix: 256 matrices, each multiplied by a rotation (so they stay the size they are) every round, by turns into a
// second array and back
#define MATS 256
static M4 mats[2][MATS];
static u64 matrix(u32 rounds) {
  M4 rot = {{{0.8f, 0.6f, 0, 0}, {-0.6f * 0.6f, 0.8f * 0.6f, 0.8f, 0}, {0.6f * 0.8f, -0.8f * 0.8f, 0.6f, 0}, {0.01f, -0.02f, 0.03f, 1}}};
  u64 sum = 0;
  for (u32 r = 0; r < rounds; r++) {
    M4 *from = mats[r & 1], *to = mats[(r & 1) ^ 1];
    for (int i = 0; i < MATS; i++) matmul(&to[i], &from[i], &rot);
    sum = sum * 31 + (u32)fist(to[r % MATS].m[r % 4][(r / 4) % 4] * 65536.0f);
  }
  return sum;
}

static float fsqrt(float x) { float r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
static float pts[N * 3], outp[N * 3], nrm[N * 3];
static u64 transform(u32 rounds) {
  M4 world, view, wv; u64 sum = 0;
  for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { world.m[i][j] = i == j ? 1.0f : frnd() * 0.25f; view.m[i][j] = i == j ? 0.5f : frnd() * 0.125f; }
  view.m[3][3] = 1.0f;
  for (u32 r = 0; r < rounds; r++) {
    world.m[3][0] += 0.01f; matmul(&wv, &world, &view);
    for (int i = 0; i < N; i++) {
      float x = pts[3 * i], y = pts[3 * i + 1], z = pts[3 * i + 2];
      float w = x * wv.m[0][3] + y * wv.m[1][3] + z * wv.m[2][3] + wv.m[3][3];
      float iw = 1.0f / w;
      outp[3 * i] = (x * wv.m[0][0] + y * wv.m[1][0] + z * wv.m[2][0] + wv.m[3][0]) * iw;
      outp[3 * i + 1] = (x * wv.m[0][1] + y * wv.m[1][1] + z * wv.m[2][1] + wv.m[3][1]) * iw;
      outp[3 * i + 2] = (x * wv.m[0][2] + y * wv.m[1][2] + z * wv.m[2][2] + wv.m[3][2]) * iw;
      float nx = outp[3 * i] - x, ny = outp[3 * i + 1] - y, nz = outp[3 * i + 2] - z;
      float l = fsqrt(nx * nx + ny * ny + nz * nz);
      if (l > 0.0f) { float k = 1.0f / l; nrm[3 * i] = nx * k; nrm[3 * i + 1] = ny * k; nrm[3 * i + 2] = nz * k; }
    }
    sum = sum * 31 + (u32)fist((outp[(r * 97) % (N * 3)] + nrm[(r * 89) % (N * 3)]) * 4096.0f);
  }
  return sum;
}

// parse: a token stream through a table-driven automaton (shift or reduce, a stack of states), then strings measured
#define STATES 200
#define TOKENS 40
#define RULES 60
static s16 action[STATES * TOKENS], go[STATES * 16]; static u8 rlen[RULES], rlhs[RULES];
static u8 toks[N * 4]; static char text[N * 4];
static u64 parse(u32 rounds) {
  u64 sum = 0; static s16 stack[256];
  for (u32 r = 0; r < rounds; r++) {
    int sp = 0, s = (int)(r % STATES); u32 shifts = 0, reduces = 0;
    for (int i = 0; i < N * 4; i++) {
      int t = toks[i], a = action[s * TOKENS + t];
      if (a < 0) {                        // reduce: pop the rule's length, go to the state for its left side
        int k = -a - 1, n = rlen[k];
        sp = sp > n ? sp - n : 0;
        s = go[(sp ? stack[sp - 1] : 0) * 16 + rlhs[k]];
        reduces++;
        a = action[s * TOKENS + t]; if (a < 0) a = (-a) % STATES;
      }
      if (sp < 255) stack[sp++] = (s16)s;  // shift
      s = a; shifts++;
    }
    u32 len = 0;                          // the text, measured line by line
    for (const char *p = text; p < text + N * 4; ) { const char *b = p; while (*p) p++; len = len * 7 + (u32)(p - b); p++; }
    sum = sum * 31 + shifts * 3 + reduces + (u32)s + len;
  }
  return sum;
}

static s64 freq;
// a quarter of the rounds first, not timed: the engine compiles the hot code again with its optimizing compiler
// while it runs (V8's tiers), and the timed rounds then run that code
static void run(const char *name, u64 (*f)(u32), u32 rounds) {
  f(rounds / 4);
  s64 t0, t1; QueryPerformanceCounter(&t0); u64 r = f(rounds); QueryPerformanceCounter(&t1);
  str(name); str("  "); num((u32)((t1 - t0) * 1000 / freq)); str(" ms  checksum "); hex(r); str("\n"); out();
}

void start(void) {
  QueryPerformanceFrequency(&freq);
  for (int i = 0; i < W * W * 4; i++) img[i] = frnd();
  for (int i = 0; i < N; i++) vals[i] = frnd() * 2.0f - 1.0f;
  for (int p = 0; p < 6; p++) { float a = frnd() - 0.5f, b = frnd() - 0.5f, c = frnd() - 0.5f, l = fsqrt(a * a + b * b + c * c);
    planes[4 * p] = a / l; planes[4 * p + 1] = b / l; planes[4 * p + 2] = c / l; planes[4 * p + 3] = frnd() * 4.0f; }
  for (int i = 0; i < N; i++) { spheres[4 * i] = frnd() * 16.0f - 8.0f; spheres[4 * i + 1] = frnd() * 16.0f - 8.0f; spheres[4 * i + 2] = frnd() * 16.0f - 8.0f; spheres[4 * i + 3] = frnd(); }
  for (int i = 0; i < N * 3; i++) pts[i] = frnd() * 10.0f - 5.0f;
  for (int i = 0; i < MATS; i++) for (int j = 0; j < 4; j++) for (int k = 0; k < 4; k++) mats[0][i].m[j][k] = k == 3 ? (j == 3 ? 1.0f : 0.0f) : frnd() * 2.0f - 1.0f;
  for (int i = 0; i < STATES * TOKENS; i++) { u32 x = rnd(); action[i] = (s16)(x % 4 == 0 ? -(int)(x / 4 % RULES) - 1 : (int)(x / 4 % STATES)); }
  for (int i = 0; i < STATES * 16; i++) go[i] = (s16)(rnd() % STATES);
  for (int i = 0; i < RULES; i++) { rlen[i] = (u8)(1 + rnd() % 4); rlhs[i] = (u8)(rnd() % 16); }
  for (int i = 0; i < N * 4; i++) { toks[i] = (u8)(rnd() % TOKENS); text[i] = rnd() % 23 == 0 ? 0 : (char)('a' + rnd() % 26); }
  text[N * 4 - 1] = 0;
  run("filter", filter, 320);
  run("ftol", ftol, 3000);
  run("cull", cull, 2000);
  run("matrix", matrix, 6000);
  run("transform", transform, 1200);
  run("parse", parse, 2800);
  ExitProcess(0);
}
