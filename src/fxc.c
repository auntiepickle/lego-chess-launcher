/* Compiles sharp.hlsl to shaders.h: fxc sharp.hlsl shaders.h (developer tool). */
#include <windows.h>
#include <d3dcompiler.h>
#include <stdio.h>
int main(int c, char **v) {
    static char src[65536]; FILE *f = fopen(v[1], "rb"), *o; int n = fread(src, 1, sizeof src, f), i; unsigned k;
    HRESULT (WINAPI *comp)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **) =
        (void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile");
    const char *fn[] = { "mod", "decal", "cutmod", "cutdecal", "alpha", "cutalpha" };
    o = fopen(v[2], "w"); fprintf(o, "/* Made from sharp.hlsl by fxc.c */\n");
    for (i = 0; i < 6; i++) {
        ID3DBlob *b = 0, *e = 0; HRESULT r = comp(src, n, v[1], 0, 0, fn[i], "ps_2_a", 1 << 15, 0, &b, &e);
        if (e) printf("%s\n", (char *)e->lpVtbl->GetBufferPointer(e));
        if (FAILED(r)) { printf("%s failed %lx\n", fn[i], r); return 1; }
        unsigned *p = b->lpVtbl->GetBufferPointer(b), z = b->lpVtbl->GetBufferSize(b) / 4;
        fprintf(o, "static const unsigned g_%s[] = {", fn[i]);
        for (k = 0; k < z; k++) fprintf(o, "%s0x%08x,", k % 10 ? "" : "\n    ", p[k]);
        fprintf(o, "\n};\n"); printf("%s: %u words\n", fn[i], z);
    }
    return 0;
}
