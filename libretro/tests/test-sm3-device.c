/* The Direct3D 9 shaders seedshaders writes (sm3_*.sm3: d3d/spv-sm3.c's
 * tokens for the seed dictionary's states) to a Direct3D 9 device: each
 * created, and drawn with once so that the driver compiles it. A shader
 * longer than the device says it takes is counted, not a failure; one it
 * refuses within its limits is.
 *
 *   test-sm3-device <directory>
 *
 * Exit 3 where there is no hardware Direct3D 9 device with shader model 3.
 * Windows only. SPDX-License-Identifier: GPL-2.0-or-later
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static DWORD *load(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    DWORD *w;
    long size;

    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    w = (DWORD *)malloc((size_t)size + 4);
    *n = w ? fread(w, 4, (size_t)size / 4, f) : 0;
    fclose(f);
    return w;
}

/* instructions, without the declarations and constants before them */
static unsigned length(const DWORD *w, size_t n)
{
    size_t i = 1;
    unsigned count = 0;

    while (i < n && w[i] != 0xffff) {
        unsigned op = w[i] & 0xffff;

        count += op != 31 && op != 81 && op != 48;
        i += 1 + ((w[i] >> 24) & 15);
    }
    return count;
}

int main(int argc, char **argv)
{
    /* every input a vertex shader may declare, from the one position */
    static D3DVERTEXELEMENT9 el[17];
    static const float tri[12] = { -1, -1, 0.5f, 1, 1, -1, 0.5f, 1,
                                   0, 1, 0.5f, 1 };
    static const D3DVERTEXELEMENT9 end = D3DDECL_END();
    IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
    IDirect3DDevice9 *dev = NULL;
    IDirect3DVertexDeclaration9 *decl = NULL;
    IDirect3DVertexShader9 *vs0 = NULL;
    IDirect3DPixelShader9 *ps0 = NULL;
    D3DPRESENT_PARAMETERS pp;
    D3DCAPS9 caps;
    WIN32_FIND_DATAA fd;
    HANDLE h;
    HWND wnd;
    char pattern[600];
    unsigned made = 0, drawn = 0, refused = 0, too_long = 0, pass, i;

    if (argc < 2) {
        printf("test-sm3-device <directory>\n");
        return 2;
    }
    if (!d3d) {
        printf("no Direct3D 9\n");
        return 3;
    }
    wnd = CreateWindowA("STATIC", "sm3", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64,
                        NULL, NULL, NULL, NULL);
    memset(&pp, 0, sizeof(pp));
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = wnd;
    pp.BackBufferWidth = pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    if (FAILED(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, wnd,
                                       D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                       &pp, &dev)) ||
        FAILED(IDirect3DDevice9_GetDeviceCaps(dev, &caps)) ||
        caps.VertexShaderVersion < D3DVS_VERSION(3, 0) ||
        caps.PixelShaderVersion < D3DPS_VERSION(3, 0)) {
        printf("no hardware device with shader model 3\n");
        return 3;
    }
    printf("the device takes %lu vertex and %lu pixel shader instructions\n",
           (unsigned long)caps.MaxVertexShader30InstructionSlots,
           (unsigned long)caps.MaxPixelShader30InstructionSlots);
    for (i = 0; i < 16; i++) {
        el[i].Type = D3DDECLTYPE_FLOAT4;
        el[i].Usage = D3DDECLUSAGE_TEXCOORD;
        el[i].UsageIndex = (BYTE)i;
    }
    el[16] = end;
    IDirect3DDevice9_CreateVertexDeclaration(dev, el, &decl);
    IDirect3DDevice9_SetVertexDeclaration(dev, decl);
    snprintf(pattern, sizeof(pattern), "%s\\sm3_*.sm3", argv[1]);
    /* first the shortest of each stage, to draw the others with; then all */
    for (pass = 0; pass < 2; pass++) {
        unsigned best_vs = ~0u, best_ps = ~0u;

        h = FindFirstFileA(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) {
            printf("no sm3_*.sm3 in %s\n", argv[1]);
            return 2;
        }
        do {
            IDirect3DVertexShader9 *vs = NULL;
            IDirect3DPixelShader9 *ps = NULL;
            char path[900];
            size_t n;
            DWORD *w;
            unsigned len;
            int vertex;
            HRESULT hr;

            snprintf(path, sizeof(path), "%s\\%s", argv[1], fd.cFileName);
            w = load(path, &n);
            if (!w || n < 2) {
                free(w);
                continue;
            }
            vertex = (w[0] >> 16) == 0xfffe;
            len = length(w, n);
            if (len > (vertex ? caps.MaxVertexShader30InstructionSlots
                              : caps.MaxPixelShader30InstructionSlots)) {
                too_long += pass;
                free(w);
                continue;
            }
            hr = vertex ? IDirect3DDevice9_CreateVertexShader(dev, w, &vs)
                        : IDirect3DDevice9_CreatePixelShader(dev, w, &ps);
            if (FAILED(hr)) {
                if (pass) {
                    refused++;
                    printf("REFUSED %s (%u instructions): %08lx\n",
                           fd.cFileName, len, (unsigned long)hr);
                }
                free(w);
                continue;
            }
            if (!pass) {
                if (vertex && len < best_vs) {
                    if (vs0) {
                        IDirect3DVertexShader9_Release(vs0);
                    }
                    vs0 = vs;
                    vs = NULL;
                    best_vs = len;
                } else if (!vertex && len < best_ps) {
                    if (ps0) {
                        IDirect3DPixelShader9_Release(ps0);
                    }
                    ps0 = ps;
                    ps = NULL;
                    best_ps = len;
                }
            } else if (vs0 && ps0) {
                made++;
                IDirect3DDevice9_BeginScene(dev);
                IDirect3DDevice9_SetVertexShader(dev, vertex ? vs : vs0);
                IDirect3DDevice9_SetPixelShader(dev, vertex ? ps0 : ps);
                hr = IDirect3DDevice9_DrawPrimitiveUP(
                    dev, D3DPT_TRIANGLELIST, 1, tri, 16);
                IDirect3DDevice9_EndScene(dev);
                if (FAILED(hr)) {
                    refused++;
                    printf("NOT DRAWN %s: %08lx\n", fd.cFileName,
                           (unsigned long)hr);
                } else {
                    drawn++;
                }
            }
            if (vs) {
                IDirect3DVertexShader9_Release(vs);
            }
            if (ps) {
                IDirect3DPixelShader9_Release(ps);
            }
            free(w);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    printf("sm3 on the device: %u created, %u drawn, %u refused, %u longer "
           "than it takes\n", made, drawn, refused, too_long);
    return refused || !made ? 1 : 0;
}
