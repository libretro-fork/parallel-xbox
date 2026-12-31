/*
 * Geforce NV2A PGRAPH Direct3D 12 renderer: the device under the front
 *
 * The Direct3D 12 renderer is the Direct3D 11 renderer's front (../d3d11:
 * surfaces, textures, shader states, draws, the display) compiled a second
 * time over this back, which carries out on Direct3D 12 the device calls
 * the front makes: command lists on a queue of its own, pipeline states by
 * the bound state, descriptor tables, upload pages. The calls keep their
 * Direct3D 11 spelling in the front; here they are functions.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_D3D12_BACK_H
#define PGRAPH_D3D12_BACK_H

#ifndef PGRAPH_METAL /* the Metal back's interface too (../metal/back.h) */
#include <d3d11.h> /* the descriptions and enumerations the front fills */
#endif
#include <stddef.h>
#include <stdint.h>
#include "hw/xbox/nv2a/pgraph/spv/reads.h"

/* device: an ID3D12Device. The device and its context are one object,
 * returned referenced twice. */
void *x12_create(void *device, void *shared);
void x12_addref(void *o);
void x12_release(void *o);
HRESULT x12_tex(void *x, const D3D11_TEXTURE2D_DESC *desc, unsigned depth,
                const D3D11_SUBRESOURCE_DATA *init, void **out);
HRESULT x12_tex3d(void *x, const D3D11_TEXTURE3D_DESC *desc,
                  const D3D11_SUBRESOURCE_DATA *init, void **out);
void x12_tex_desc(void *tex, D3D11_TEXTURE2D_DESC *desc);
void *x12_tex_resource(void *tex);
HRESULT x12_buffer(void *x, const D3D11_BUFFER_DESC *desc, void **out);
HRESULT x12_view(void *x, int kind, void *tex, DXGI_FORMAT format,
                 void **out);
HRESULT x12_state(void *x, int kind, const void *desc, size_t size,
                  void **out);
HRESULT x12_layout(void *x, const D3D11_INPUT_ELEMENT_DESC *el, unsigned n,
                   void **out);
HRESULT x12_shader(void *x, int stage, const void *bytes, size_t size,
                   void **out);
HRESULT x12_query(void *x, void **out);
HRESULT x12_map(void *x, void *res, D3D11_MAP how,
                D3D11_MAPPED_SUBRESOURCE *m);
/* A constant buffer's contents are at data, its size of them, until this is
 * called again or they are gone: read at the draws, not copied before. */
void x12_constants(void *x, void *buffer, const void *data);
void x12_constants_gone(void *buffer);
/* what of data counts: the rest is not copied */
void x12_constants_read(void *buffer, const SpvReads *reads);
void x12_copy(void *x, void *dst, void *src);
void x12_update(void *x, void *tex, const void *data, unsigned pitch);
void x12_set(void *x, int what, unsigned slot, unsigned n, void *const *o);
void x12_viewport(void *x, const D3D11_VIEWPORT *vp);
void x12_scissor(void *x, const D3D11_RECT *rc);
void x12_targets(void *x, unsigned n, void *const *rtv, void *dsv);
void x12_depth_state(void *x, void *state, unsigned ref);
void x12_blend_state(void *x, void *state, const float *factor);
void x12_topology(void *x, unsigned topology);
void x12_vertex_buffer(void *x, unsigned slot, void *buffer, unsigned stride,
                       unsigned offset);
void x12_draw(void *x, unsigned count, unsigned start, int indexed,
              int base);
void x12_draw_instanced(void *x, unsigned count, unsigned instances,
                        unsigned start_instance);
void x12_clear_color(void *x, void *rtv, const float *rgba);
void x12_clear_depth(void *x, void *dsv, unsigned flags, float depth,
                     unsigned stencil);
void x12_query_begin(void *x, void *q);
void x12_query_end(void *x, void *q);
HRESULT x12_query_data(void *x, void *q, void *data);
void x12_flush(void *x);
/* What the GPU will read for the draws made so far may still change: it is
 * given nothing until something needs that, and final(arg) is called before,
 * once. NULL: nothing does. */
void x12_hold(void *x, void (*final)(void *), void *arg);
/* the draws made so far, to the GPU */
void x12_give(void *x);
/* The next draws' shaders are not built: build() is asked for them until it
 * returns 1, or -1 for draws that are not to be. Until x12_set() has others.
 * refs: the draws that need it; the back's. */
typedef struct X12Built {
    void *vs, *gs, *ps;
    unsigned input_mask;     /* the attributes the vertex stage reads */
    const void *cb[2];       /* the stages' constants */
    size_t cb_size[2];
} X12Built;
typedef struct X12Front {
    unsigned refs;
    int (*build)(struct X12Front *f, X12Built *out);
} X12Front;
void x12_late_shaders(void *x, X12Front *f);
/* every draw to the GPU and through it, whatever that waits for */
void x12_settle(void *x);
/* a worker of the front's has built something. The waker is taken while the
 * device is sure to be there, before the result is handed over. */
typedef struct X12Waker {
    void (*wake)(void *);
    void *arg;
} X12Waker;
X12Waker x12_waker(void *x);
void x12_made(const X12Waker *w);
void x12_flip(void *x);
/* Whether draws made are still to reach the GPU, for want of a pipeline
 * state. Those that have come since are given to it. */
int x12_behind(void *x);
int x12_flip_ready(void *x);
void x12_flip_hold(void *x);
void x12_flip_waker(void *x, void (*wake)(void *), void *arg);
/* Whether the bound state has its pipeline state. If not it is being made
 * on a worker: a draw now would make it itself, and wait for the driver. */
int x12_pso_ready(void *x);
/* If not and nothing stands in: one much like it for this draw, if there is.
 * Without, the draw makes its own, or is left out (counted). */
int x12_pso_near(void *x);
void x12_left_out(void);
/* work for the threads that make pipeline states ahead */
void x12_ahead(void *x);
/* shaders that are built; alone: nothing stands in for them */
void x12_shaders(void *x, void *vs, void *gs, void *ps, int alone);
void x12_report(void);
/* the game's pipeline states: read when its shader seed is, written when
 * the content goes */
void x12_seed_load(void *x, int title);
void x12_seed_write(void *x);
void x12_clear_state(void *x);
/* a view's format: the texture's, sampled with an alpha of one */
#define X12_SRV_OPAQUE ((DXGI_FORMAT)0x7ffffff1)
struct SpvDxbcResult;
int x12_spv_to_dxil(const uint32_t *words, size_t num_words,
                    struct SpvDxbcResult *out);

enum {
    X12_RTV = 3, X12_DSV, X12_SRV, X12_BLEND, X12_DEPTH, X12_RASTER,
    X12_SAMPLER, X12_LAYOUT, X12_SHADER, X12_QUERY
};
enum {
    X12_SET_VS, X12_SET_GS, X12_SET_PS, X12_SET_VS_CB, X12_SET_PS_CB,
    X12_SET_SRV, X12_SET_SAMPLER, X12_SET_RASTER, X12_SET_LAYOUT,
    X12_SET_INDEX
};

#ifndef X12_BACK
static inline HRESULT x12_qi(void *o, void **out)
{
    x12_addref(o);
    *out = o;
    return S_OK;
}

static inline void x12_set1(void *x, int what, void *o)
{
    x12_set(x, what, 0, 1, &o);
}

/* the front's calls */
#undef ID3D11Device_CreateTexture2D
#define ID3D11Device_CreateTexture2D(x, d, i, o) \
    x12_tex(x, d, 0, i, (void **)(o))
#undef ID3D11Device_CreateTexture3D
#define ID3D11Device_CreateTexture3D(x, d, i, o) \
    x12_tex3d(x, d, i, (void **)(o))
#undef ID3D11Device_CreateBuffer
#define ID3D11Device_CreateBuffer(x, d, i, o) x12_buffer(x, d, (void **)(o))
#undef ID3D11Device_CreateRenderTargetView
#define ID3D11Device_CreateRenderTargetView(x, t, d, o) \
    x12_view(x, X12_RTV, t, DXGI_FORMAT_UNKNOWN, (void **)(o))
#undef ID3D11Device_CreateDepthStencilView
#define ID3D11Device_CreateDepthStencilView(x, t, d, o) \
    x12_view(x, X12_DSV, t, (d)->Format, (void **)(o))
#undef ID3D11Device_CreateShaderResourceView
#define ID3D11Device_CreateShaderResourceView(x, t, d, o) \
    x12_view(x, X12_SRV, t, DXGI_FORMAT_UNKNOWN, (void **)(o))
#undef ID3D11Device_CreateBlendState
#define ID3D11Device_CreateBlendState(x, d, o) \
    x12_state(x, X12_BLEND, d, sizeof(*(d)), (void **)(o))
#undef ID3D11Device_CreateDepthStencilState
#define ID3D11Device_CreateDepthStencilState(x, d, o) \
    x12_state(x, X12_DEPTH, d, sizeof(*(d)), (void **)(o))
#undef ID3D11Device_CreateRasterizerState
#define ID3D11Device_CreateRasterizerState(x, d, o) \
    x12_state(x, X12_RASTER, d, sizeof(*(d)), (void **)(o))
#undef ID3D11Device_CreateSamplerState
#define ID3D11Device_CreateSamplerState(x, d, o) \
    x12_state(x, X12_SAMPLER, d, sizeof(*(d)), (void **)(o))
#undef ID3D11Device_CreateInputLayout
#define ID3D11Device_CreateInputLayout(x, e, n, c, s, o) \
    x12_layout(x, e, n, (void **)(o))
#undef ID3D11Device_CreateVertexShader
#define ID3D11Device_CreateVertexShader(x, b, s, l, o) \
    x12_shader(x, 0, b, s, (void **)(o))
#undef ID3D11Device_CreateGeometryShader
#define ID3D11Device_CreateGeometryShader(x, b, s, l, o) \
    x12_shader(x, 1, b, s, (void **)(o))
#undef ID3D11Device_CreatePixelShader
#define ID3D11Device_CreatePixelShader(x, b, s, l, o) \
    x12_shader(x, 2, b, s, (void **)(o))
#undef ID3D11Device_CreateQuery
#define ID3D11Device_CreateQuery(x, d, o) \
    ((void)(d), x12_query(x, (void **)(o)))
#undef ID3D11Device_AddRef
#define ID3D11Device_AddRef(x) x12_addref(x)

#undef ID3D11DeviceContext_Map
#define ID3D11DeviceContext_Map(x, r, s, how, f, m) x12_map(x, r, how, m)
#undef ID3D11DeviceContext_Unmap
#define ID3D11DeviceContext_Unmap(x, r, s) ((void)0)
#undef ID3D11DeviceContext_CopyResource
#define ID3D11DeviceContext_CopyResource(x, d, s) x12_copy(x, d, s)
#undef ID3D11DeviceContext_UpdateSubresource
#define ID3D11DeviceContext_UpdateSubresource(x, r, s, b, data, p, sp) \
    x12_update(x, r, data, p)
#undef ID3D11DeviceContext_VSSetShader
#define ID3D11DeviceContext_VSSetShader(x, s, c, n) \
    x12_set1(x, X12_SET_VS, s)
#undef ID3D11DeviceContext_GSSetShader
#define ID3D11DeviceContext_GSSetShader(x, s, c, n) \
    x12_set1(x, X12_SET_GS, s)
#undef ID3D11DeviceContext_PSSetShader
#define ID3D11DeviceContext_PSSetShader(x, s, c, n) \
    x12_set1(x, X12_SET_PS, s)
#undef ID3D11DeviceContext_VSSetConstantBuffers
#define ID3D11DeviceContext_VSSetConstantBuffers(x, s, n, b) \
    x12_set(x, X12_SET_VS_CB, s, n, (void *const *)(b))
#undef ID3D11DeviceContext_PSSetConstantBuffers
#define ID3D11DeviceContext_PSSetConstantBuffers(x, s, n, b) \
    x12_set(x, X12_SET_PS_CB, s, n, (void *const *)(b))
#undef ID3D11DeviceContext_PSSetShaderResources
#define ID3D11DeviceContext_PSSetShaderResources(x, s, n, v) \
    x12_set(x, X12_SET_SRV, s, n, (void *const *)(v))
#undef ID3D11DeviceContext_PSSetSamplers
#define ID3D11DeviceContext_PSSetSamplers(x, s, n, v) \
    x12_set(x, X12_SET_SAMPLER, s, n, (void *const *)(v))
#undef ID3D11DeviceContext_RSSetState
#define ID3D11DeviceContext_RSSetState(x, s) x12_set1(x, X12_SET_RASTER, s)
#undef ID3D11DeviceContext_RSSetViewports
#define ID3D11DeviceContext_RSSetViewports(x, n, v) x12_viewport(x, v)
#undef ID3D11DeviceContext_RSSetScissorRects
#define ID3D11DeviceContext_RSSetScissorRects(x, n, v) x12_scissor(x, v)
#undef ID3D11DeviceContext_OMSetRenderTargets
#define ID3D11DeviceContext_OMSetRenderTargets(x, n, r, d) \
    x12_targets(x, n, (void *const *)(r), d)
#undef ID3D11DeviceContext_OMSetDepthStencilState
#define ID3D11DeviceContext_OMSetDepthStencilState(x, s, r) \
    x12_depth_state(x, s, r)
#undef ID3D11DeviceContext_OMSetBlendState
#define ID3D11DeviceContext_OMSetBlendState(x, s, f, m) \
    x12_blend_state(x, s, f)
#undef ID3D11DeviceContext_IASetInputLayout
#define ID3D11DeviceContext_IASetInputLayout(x, l) \
    x12_set1(x, X12_SET_LAYOUT, l)
#undef ID3D11DeviceContext_IASetPrimitiveTopology
#define ID3D11DeviceContext_IASetPrimitiveTopology(x, t) x12_topology(x, t)
#undef ID3D11DeviceContext_IASetVertexBuffers
#define ID3D11DeviceContext_IASetVertexBuffers(x, s, n, b, st, of) \
    x12_vertex_buffer(x, s, *(b), *(st), *(of))
#undef ID3D11DeviceContext_IASetIndexBuffer
#define ID3D11DeviceContext_IASetIndexBuffer(x, b, f, o) \
    x12_set1(x, X12_SET_INDEX, b)
#undef ID3D11DeviceContext_Draw
#define ID3D11DeviceContext_Draw(x, n, s) x12_draw(x, n, s, 0, 0)
#undef ID3D11DeviceContext_DrawInstanced
#define ID3D11DeviceContext_DrawInstanced(x, n, i, s, si) \
    x12_draw_instanced(x, n, i, si)
#undef ID3D11DeviceContext_DrawIndexed
#define ID3D11DeviceContext_DrawIndexed(x, n, s, b) x12_draw(x, n, s, 1, b)
#undef ID3D11DeviceContext_ClearRenderTargetView
#define ID3D11DeviceContext_ClearRenderTargetView(x, v, c) \
    x12_clear_color(x, v, c)
#undef ID3D11DeviceContext_ClearDepthStencilView
#define ID3D11DeviceContext_ClearDepthStencilView(x, v, f, d, s) \
    x12_clear_depth(x, v, f, d, s)
#undef ID3D11DeviceContext_Begin
#define ID3D11DeviceContext_Begin(x, q) x12_query_begin(x, q)
#undef ID3D11DeviceContext_End
#define ID3D11DeviceContext_End(x, q) x12_query_end(x, q)
#undef ID3D11DeviceContext_GetData
#define ID3D11DeviceContext_GetData(x, q, d, s, f) x12_query_data(x, q, d)
#undef ID3D11DeviceContext_Flush
#define ID3D11DeviceContext_Flush(x) x12_flush(x)
#undef ID3D11DeviceContext_ClearState
#define ID3D11DeviceContext_ClearState(x) x12_clear_state(x)

#undef ID3D11Texture2D_GetDesc
#define ID3D11Texture2D_GetDesc(t, d) x12_tex_desc(t, d)
#undef ID3D11Texture2D_QueryInterface
#define ID3D11Texture2D_QueryInterface(t, iid, o) x12_qi(t, (void **)(o))
/* a frame texture's handle for the front: the ID3D12Resource itself */
#undef IDXGIResource_GetSharedHandle
#define IDXGIResource_GetSharedHandle(r, h) \
    (*(h) = (HANDLE)x12_tex_resource(r))

#undef ID3D11Device_Release
#undef ID3D11DeviceContext_Release
#undef ID3D11Texture2D_Release
#undef ID3D11Resource_Release
#undef ID3D11Buffer_Release
#undef ID3D11RenderTargetView_Release
#undef ID3D11DepthStencilView_Release
#undef ID3D11ShaderResourceView_Release
#undef ID3D11InputLayout_Release
#undef ID3D11VertexShader_Release
#undef ID3D11GeometryShader_Release
#undef ID3D11PixelShader_Release
#undef IDXGIResource_Release
#undef IUnknown_Release
#define ID3D11Device_Release(o) x12_release(o)
#define ID3D11DeviceContext_Release(o) x12_release(o)
#define ID3D11Texture2D_Release(o) x12_release(o)
#define ID3D11Resource_Release(o) x12_release(o)
#define ID3D11Buffer_Release(o) x12_release(o)
#define ID3D11RenderTargetView_Release(o) x12_release(o)
#define ID3D11DepthStencilView_Release(o) x12_release(o)
#define ID3D11ShaderResourceView_Release(o) x12_release(o)
#define ID3D11InputLayout_Release(o) x12_release(o)
#define ID3D11VertexShader_Release(o) x12_release(o)
#define ID3D11GeometryShader_Release(o) x12_release(o)
#define ID3D11PixelShader_Release(o) x12_release(o)
#define IDXGIResource_Release(o) x12_release(o)
#define IUnknown_Release(o) x12_release(o)

#define spv_to_dxbc x12_spv_to_dxil
#endif /* X12_BACK */

#endif
