/*
 * Geforce NV2A PGRAPH Direct3D 9 renderer: the device under the front
 *
 * The Direct3D 9 renderer is the Direct3D 11 renderer's front (../d3d11:
 * surfaces, textures, shader states, draws, the display) compiled a third
 * time over this back, which carries out on a Direct3D 9 device of its
 * own the device calls the front makes. The calls keep their Direct3D 11
 * spelling in the front; here they are functions. For hardware with no
 * Direct3D 11: shader model 3 is what it asks for.
 *
 * What Direct3D 9 does not have the front leaves out where it is compiled
 * for it (PGRAPH_D3D9): no geometry stage, no second colour target, and
 * shaders written as shader model 3 tokens (d3d/spv-sm3.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_D3D9_BACK_H
#define PGRAPH_D3D9_BACK_H

#include <d3d11.h> /* the descriptions and enumerations the front fills */
#include <stddef.h>
#include <stdint.h>

/* A vertex stage that reads TEXCOORD<this> gets the vertex's number there
 * (a point's corner, when points are drawn as instances): shader model 3
 * has no such register, so the back keeps a stream of numbers for it. */
#define X9_INDEX_LOCATION 15

/* adapter: the ordinal + 1, 0 for the default. The device and its context
 * are one object, returned referenced twice. */
void *x9_create(void *adapter, void *shared);
void x9_addref(void *o);
void x9_release(void *o);
HRESULT x9_tex(void *x, const D3D11_TEXTURE2D_DESC *desc, unsigned depth,
               const D3D11_SUBRESOURCE_DATA *init, void **out);
HRESULT x9_tex3d(void *x, const D3D11_TEXTURE3D_DESC *desc,
                 const D3D11_SUBRESOURCE_DATA *init, void **out);
void x9_tex_desc(void *tex, D3D11_TEXTURE2D_DESC *desc);
void *x9_tex_shared(void *tex);
HRESULT x9_buffer(void *x, const D3D11_BUFFER_DESC *desc, void **out);
HRESULT x9_view(void *x, int kind, void *tex, void **out);
HRESULT x9_state(void *x, int kind, const void *desc, size_t size,
                 void **out);
HRESULT x9_layout(void *x, const D3D11_INPUT_ELEMENT_DESC *el, unsigned n,
                  void **out);
HRESULT x9_shader(void *x, int stage, const void *bytes, size_t size,
                  void **out);
HRESULT x9_query(void *x, void **out);
HRESULT x9_map(void *x, void *res, D3D11_MAP how,
               D3D11_MAPPED_SUBRESOURCE *m);
void x9_unmap(void *x, void *res);
void x9_copy(void *x, void *dst, void *src);
void x9_update(void *x, void *tex, const void *data, unsigned pitch);
void x9_set(void *x, int what, unsigned slot, unsigned n, void *const *o);
void x9_viewport(void *x, const D3D11_VIEWPORT *vp);
void x9_scissor(void *x, const D3D11_RECT *rc);
void x9_targets(void *x, unsigned n, void *const *rtv, void *dsv);
void x9_depth_state(void *x, void *state, unsigned ref);
void x9_blend_state(void *x, void *state, const float *factor);
void x9_topology(void *x, unsigned topology);
void x9_vertex_buffer(void *x, unsigned slot, void *buffer, unsigned stride,
                      unsigned offset);
/* What the device does and a Direct3D 11 state has no word for: flat
 * shading, lines or points for triangles (wire 1, 2), the alpha test
 * (func a D3DCMPFUNC, ref 0..255). */
void x9_fixed(void *x, int flat, int wire, int alpha_test, int alpha_func,
              int alpha_ref);
void x9_draw(void *x, unsigned count, unsigned start, int indexed,
             int base);
void x9_draw_instanced(void *x, unsigned count, unsigned instances,
                       unsigned start_instance);
void x9_clear_color(void *x, void *rtv, const float *rgba);
void x9_clear_depth(void *x, void *dsv, unsigned flags, float depth,
                    unsigned stencil);
void x9_query_begin(void *x, void *q);
void x9_query_end(void *x, void *q);
HRESULT x9_query_data(void *x, void *q, void *data);
int x9_lost(void *x);
void x9_flush(void *x);
void x9_clear_state(void *x);
struct SpvDxbcResult;
/* shader model 3 tokens with what the back needs to feed them, as the
 * bytes x9_shader takes */
int x9_spv_to_sm3(const uint32_t *words, size_t num_words,
                  struct SpvDxbcResult *out);

enum {
    X9_RTV = 3, X9_DSV, X9_SRV, X9_BLEND, X9_DEPTH, X9_RASTER,
    X9_SAMPLER, X9_LAYOUT, X9_SHADER, X9_QUERY
};
enum {
    X9_SET_VS, X9_SET_GS, X9_SET_PS, X9_SET_VS_CB, X9_SET_PS_CB,
    X9_SET_SRV, X9_SET_SAMPLER, X9_SET_RASTER, X9_SET_LAYOUT,
    X9_SET_INDEX
};

#ifndef X9_BACK
static inline HRESULT x9_qi(void *o, void **out)
{
    x9_addref(o);
    *out = o;
    return S_OK;
}

static inline void x9_set1(void *x, int what, void *o)
{
    x9_set(x, what, 0, 1, &o);
}

/* the front's calls */
#undef ID3D11Device_CreateTexture2D
#define ID3D11Device_CreateTexture2D(x, d, i, o) \
    x9_tex(x, d, 0, i, (void **)(o))
#undef ID3D11Device_CreateTexture3D
#define ID3D11Device_CreateTexture3D(x, d, i, o) \
    x9_tex3d(x, d, i, (void **)(o))
#undef ID3D11Device_CreateBuffer
#define ID3D11Device_CreateBuffer(x, d, i, o) x9_buffer(x, d, (void **)(o))
#undef ID3D11Device_CreateRenderTargetView
#define ID3D11Device_CreateRenderTargetView(x, t, d, o) \
    x9_view(x, X9_RTV, t, (void **)(o))
#undef ID3D11Device_CreateDepthStencilView
#define ID3D11Device_CreateDepthStencilView(x, t, d, o) \
    x9_view(x, X9_DSV, t, (void **)(o))
#undef ID3D11Device_CreateShaderResourceView
#define ID3D11Device_CreateShaderResourceView(x, t, d, o) \
    x9_view(x, X9_SRV, t, (void **)(o))
#undef ID3D11Device_CreateBlendState
#define ID3D11Device_CreateBlendState(x, d, o) \
    x9_state(x, X9_BLEND, d, sizeof(*(d)), (void **)(o))
#undef ID3D11Device_CreateDepthStencilState
#define ID3D11Device_CreateDepthStencilState(x, d, o) \
    x9_state(x, X9_DEPTH, d, sizeof(*(d)), (void **)(o))
#undef ID3D11Device_CreateRasterizerState
#define ID3D11Device_CreateRasterizerState(x, d, o) \
    x9_state(x, X9_RASTER, d, sizeof(*(d)), (void **)(o))
#undef ID3D11Device_CreateSamplerState
#define ID3D11Device_CreateSamplerState(x, d, o) \
    x9_state(x, X9_SAMPLER, d, sizeof(*(d)), (void **)(o))
#undef ID3D11Device_CreateInputLayout
#define ID3D11Device_CreateInputLayout(x, e, n, c, s, o) \
    x9_layout(x, e, n, (void **)(o))
#undef ID3D11Device_CreateVertexShader
#define ID3D11Device_CreateVertexShader(x, b, s, l, o) \
    x9_shader(x, 0, b, s, (void **)(o))
#undef ID3D11Device_CreateGeometryShader
#define ID3D11Device_CreateGeometryShader(x, b, s, l, o) \
    x9_shader(x, 1, b, s, (void **)(o))
#undef ID3D11Device_CreatePixelShader
#define ID3D11Device_CreatePixelShader(x, b, s, l, o) \
    x9_shader(x, 2, b, s, (void **)(o))
#undef ID3D11Device_CreateQuery
#define ID3D11Device_CreateQuery(x, d, o) \
    ((void)(d), x9_query(x, (void **)(o)))
#undef ID3D11Device_AddRef
#define ID3D11Device_AddRef(x) x9_addref(x)

#undef ID3D11DeviceContext_Map
#define ID3D11DeviceContext_Map(x, r, s, how, f, m) x9_map(x, r, how, m)
#undef ID3D11DeviceContext_Unmap
#define ID3D11DeviceContext_Unmap(x, r, s) x9_unmap(x, r)
#undef ID3D11DeviceContext_CopyResource
#define ID3D11DeviceContext_CopyResource(x, d, s) x9_copy(x, d, s)
#undef ID3D11DeviceContext_UpdateSubresource
#define ID3D11DeviceContext_UpdateSubresource(x, r, s, b, data, p, sp) \
    x9_update(x, r, data, p)
#undef ID3D11DeviceContext_VSSetShader
#define ID3D11DeviceContext_VSSetShader(x, s, c, n) \
    x9_set1(x, X9_SET_VS, s)
#undef ID3D11DeviceContext_GSSetShader
#define ID3D11DeviceContext_GSSetShader(x, s, c, n) \
    x9_set1(x, X9_SET_GS, s)
#undef ID3D11DeviceContext_PSSetShader
#define ID3D11DeviceContext_PSSetShader(x, s, c, n) \
    x9_set1(x, X9_SET_PS, s)
#undef ID3D11DeviceContext_VSSetConstantBuffers
#define ID3D11DeviceContext_VSSetConstantBuffers(x, s, n, b) \
    x9_set(x, X9_SET_VS_CB, s, n, (void *const *)(b))
#undef ID3D11DeviceContext_PSSetConstantBuffers
#define ID3D11DeviceContext_PSSetConstantBuffers(x, s, n, b) \
    x9_set(x, X9_SET_PS_CB, s, n, (void *const *)(b))
#undef ID3D11DeviceContext_PSSetShaderResources
#define ID3D11DeviceContext_PSSetShaderResources(x, s, n, v) \
    x9_set(x, X9_SET_SRV, s, n, (void *const *)(v))
#undef ID3D11DeviceContext_PSSetSamplers
#define ID3D11DeviceContext_PSSetSamplers(x, s, n, v) \
    x9_set(x, X9_SET_SAMPLER, s, n, (void *const *)(v))
#undef ID3D11DeviceContext_RSSetState
#define ID3D11DeviceContext_RSSetState(x, s) x9_set1(x, X9_SET_RASTER, s)
#undef ID3D11DeviceContext_RSSetViewports
#define ID3D11DeviceContext_RSSetViewports(x, n, v) x9_viewport(x, v)
#undef ID3D11DeviceContext_RSSetScissorRects
#define ID3D11DeviceContext_RSSetScissorRects(x, n, v) x9_scissor(x, v)
#undef ID3D11DeviceContext_OMSetRenderTargets
#define ID3D11DeviceContext_OMSetRenderTargets(x, n, r, d) \
    x9_targets(x, n, (void *const *)(r), d)
#undef ID3D11DeviceContext_OMSetDepthStencilState
#define ID3D11DeviceContext_OMSetDepthStencilState(x, s, r) \
    x9_depth_state(x, s, r)
#undef ID3D11DeviceContext_OMSetBlendState
#define ID3D11DeviceContext_OMSetBlendState(x, s, f, m) \
    x9_blend_state(x, s, f)
#undef ID3D11DeviceContext_IASetInputLayout
#define ID3D11DeviceContext_IASetInputLayout(x, l) \
    x9_set1(x, X9_SET_LAYOUT, l)
#undef ID3D11DeviceContext_IASetPrimitiveTopology
#define ID3D11DeviceContext_IASetPrimitiveTopology(x, t) x9_topology(x, t)
#undef ID3D11DeviceContext_IASetVertexBuffers
#define ID3D11DeviceContext_IASetVertexBuffers(x, s, n, b, st, of) \
    x9_vertex_buffer(x, s, *(b), *(st), *(of))
#undef ID3D11DeviceContext_IASetIndexBuffer
#define ID3D11DeviceContext_IASetIndexBuffer(x, b, f, o) \
    x9_set1(x, X9_SET_INDEX, b)
#undef ID3D11DeviceContext_Draw
#define ID3D11DeviceContext_Draw(x, n, s) x9_draw(x, n, s, 0, 0)
#undef ID3D11DeviceContext_DrawInstanced
#define ID3D11DeviceContext_DrawInstanced(x, n, i, s, si) \
    x9_draw_instanced(x, n, i, si)
#undef ID3D11DeviceContext_DrawIndexed
#define ID3D11DeviceContext_DrawIndexed(x, n, s, b) x9_draw(x, n, s, 1, b)
#undef ID3D11DeviceContext_ClearRenderTargetView
#define ID3D11DeviceContext_ClearRenderTargetView(x, v, c) \
    x9_clear_color(x, v, c)
#undef ID3D11DeviceContext_ClearDepthStencilView
#define ID3D11DeviceContext_ClearDepthStencilView(x, v, f, d, s) \
    x9_clear_depth(x, v, f, d, s)
#undef ID3D11DeviceContext_Begin
#define ID3D11DeviceContext_Begin(x, q) x9_query_begin(x, q)
#undef ID3D11DeviceContext_End
#define ID3D11DeviceContext_End(x, q) x9_query_end(x, q)
#undef ID3D11DeviceContext_GetData
#define ID3D11DeviceContext_GetData(x, q, d, s, f) x9_query_data(x, q, d)
#undef ID3D11DeviceContext_Flush
#define ID3D11DeviceContext_Flush(x) x9_flush(x)
#undef ID3D11DeviceContext_ClearState
#define ID3D11DeviceContext_ClearState(x) x9_clear_state(x)

#undef ID3D11Texture2D_GetDesc
#define ID3D11Texture2D_GetDesc(t, d) x9_tex_desc(t, d)
#undef ID3D11Texture2D_QueryInterface
#define ID3D11Texture2D_QueryInterface(t, iid, o) x9_qi(t, (void **)(o))
/* a frame texture's shared handle, NULL on a device without Ex */
#undef IDXGIResource_GetSharedHandle
#define IDXGIResource_GetSharedHandle(r, h) \
    (*(h) = (HANDLE)x9_tex_shared(r))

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
#define ID3D11Device_Release(o) x9_release(o)
#define ID3D11DeviceContext_Release(o) x9_release(o)
#define ID3D11Texture2D_Release(o) x9_release(o)
#define ID3D11Resource_Release(o) x9_release(o)
#define ID3D11Buffer_Release(o) x9_release(o)
#define ID3D11RenderTargetView_Release(o) x9_release(o)
#define ID3D11DepthStencilView_Release(o) x9_release(o)
#define ID3D11ShaderResourceView_Release(o) x9_release(o)
#define ID3D11InputLayout_Release(o) x9_release(o)
#define ID3D11VertexShader_Release(o) x9_release(o)
#define ID3D11GeometryShader_Release(o) x9_release(o)
#define ID3D11PixelShader_Release(o) x9_release(o)
#define IDXGIResource_Release(o) x9_release(o)
#define IUnknown_Release(o) x9_release(o)

#define spv_to_dxbc x9_spv_to_sm3
#endif /* X9_BACK */

#endif
