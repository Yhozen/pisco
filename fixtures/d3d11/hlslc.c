// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/hlslc: hlslc.exe <file.hlsl> <target> <out.cso>: the HLSL file's `main` compiled by D3DCompile of the
// d3dcompiler_47.dll beside it (Microsoft's, from the user's copy; run under Wine by build.sh). Writes the DXBC
// container as the compiler returns it.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct Blob Blob;
typedef struct { HRESULT (WINAPI *QueryInterface)(Blob *, const void *, void **); ULONG (WINAPI *AddRef)(Blob *); ULONG (WINAPI *Release)(Blob *);
  void *(WINAPI *GetBufferPointer)(Blob *); SIZE_T (WINAPI *GetBufferSize)(Blob *); } BlobVtbl;
struct Blob { const BlobVtbl *v; };
typedef HRESULT (WINAPI *Compile)(const void *src, SIZE_T size, const char *name, const void *defines, void *include, const char *entry,
  const char *target, UINT flags1, UINT flags2, Blob **code, Blob **errors);

int main(int argc, char **argv) {
  if (argc != 4) { fprintf(stderr, "usage: hlslc <file.hlsl> <target> <out.cso>\n"); return 2; }
  HMODULE m = LoadLibraryA("d3dcompiler_47.dll");
  Compile compile = m ? (Compile)(void *)GetProcAddress(m, "D3DCompile") : 0;
  if (!compile) { fprintf(stderr, "hlslc: no D3DCompile in d3dcompiler_47.dll\n"); return 1; }
  FILE *f = fopen(argv[1], "rb"); if (!f) { fprintf(stderr, "hlslc: cannot read %s\n", argv[1]); return 1; }
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  char *src = malloc((size_t)n); fread(src, 1, (size_t)n, f); fclose(f);
  Blob *code = 0, *errors = 0;
  HRESULT hr = compile(src, (SIZE_T)n, argv[1], 0, 0, "main", argv[2], 0, 0, &code, &errors);
  if (errors) fprintf(stderr, "%.*s", (int)errors->v->GetBufferSize(errors), (const char *)errors->v->GetBufferPointer(errors));
  if (FAILED(hr) || !code) { fprintf(stderr, "hlslc: %s failed: 0x%08lx\n", argv[1], (unsigned long)hr); return 1; }
  FILE *o = fopen(argv[3], "wb"); if (!o) { fprintf(stderr, "hlslc: cannot write %s\n", argv[3]); return 1; }
  fwrite(code->v->GetBufferPointer(code), 1, code->v->GetBufferSize(code), o); fclose(o);
  printf("%s %s: %u bytes\n", argv[1], argv[2], (unsigned)code->v->GetBufferSize(code));
  return 0;
}
