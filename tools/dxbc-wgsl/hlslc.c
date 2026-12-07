// SPDX-License-Identifier: GPL-2.0-or-later
// hlslc <d3dcompiler_47.dll> <profile> <entry> <in.hlsl> <out.dxbc>: HLSL to a DXBC container with Microsoft's
// D3DCompile (the DLL an app ships, loaded by its path), for tests/dxbc.sh under Wine. Built with llvm-mingw.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct Blob Blob;
typedef struct {
  HRESULT(WINAPI *QueryInterface)(Blob *, const void *, void **);
  ULONG(WINAPI *AddRef)(Blob *);
  ULONG(WINAPI *Release)(Blob *);
  void *(WINAPI *GetBufferPointer)(Blob *);
  SIZE_T(WINAPI *GetBufferSize)(Blob *);
} BlobVtbl;
struct Blob { const BlobVtbl *v; };
typedef HRESULT(WINAPI *D3DCompileFn)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, Blob **, Blob **);

int main(int argc, char **argv) {
  if (argc != 6) { fprintf(stderr, "usage: hlslc <d3dcompiler_47.dll> <profile> <entry> <in.hlsl> <out.dxbc>\n"); return 2; }
  HMODULE dll = LoadLibraryA(argv[1]);
  D3DCompileFn compile = dll ? (D3DCompileFn)(void *)GetProcAddress(dll, "D3DCompile") : NULL;
  if (!compile) { fprintf(stderr, "hlslc: no D3DCompile in %s\n", argv[1]); return 1; }
  FILE *f = fopen(argv[4], "rb"); if (!f) { perror(argv[4]); return 1; }
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  char *src = malloc(n + 1); if (fread(src, 1, n, f) != (size_t)n) { fclose(f); return 1; } fclose(f);
  Blob *code = NULL, *errors = NULL;
  HRESULT hr = compile(src, n, argv[4], NULL, NULL, argv[3], argv[2], 0, 0, &code, &errors);
  if (errors) { fwrite(errors->v->GetBufferPointer(errors), 1, errors->v->GetBufferSize(errors), stderr); errors->v->Release(errors); }
  if (FAILED(hr) || !code) { fprintf(stderr, "hlslc: %s failed (0x%08lx)\n", argv[4], (unsigned long)hr); return 1; }
  FILE *o = fopen(argv[5], "wb"); if (!o) { perror(argv[5]); return 1; }
  fwrite(code->v->GetBufferPointer(code), 1, code->v->GetBufferSize(code), o); fclose(o);
  code->v->Release(code);
  return 0;
}
