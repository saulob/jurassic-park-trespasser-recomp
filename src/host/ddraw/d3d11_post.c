#define COBJMACROS
#include "d3d11_post.h"

#include <stdlib.h>
#include <string.h>

#include "jpt_post.h"
#include "jpt_smaa_data.h"

struct d3d11_post {
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    ID3D11VertexShader* vs_quad;
    ID3D11PixelShader* ps_edge;
    ID3D11PixelShader* ps_weights;
    ID3D11PixelShader* ps_blend;
    ID3D11PixelShader* ps_cas;
    ID3D11Buffer* cb;
    ID3D11SamplerState* sampler;
    ID3D11BlendState* blend;
    ID3D11DepthStencilState* depth;
    ID3D11RasterizerState* raster;
    ID3D11Texture2D* edges;
    ID3D11RenderTargetView* edges_rtv;
    ID3D11ShaderResourceView* edges_srv;
    ID3D11Texture2D* weights;
    ID3D11RenderTargetView* weights_rtv;
    ID3D11ShaderResourceView* weights_srv;
    ID3D11Texture2D* scene_out;
    ID3D11RenderTargetView* scene_out_rtv;
    ID3D11ShaderResourceView* scene_out_srv;
    ID3D11Texture2D* area;
    ID3D11ShaderResourceView* area_srv;
    ID3D11Texture2D* search;
    ID3D11ShaderResourceView* search_srv;
    unsigned width, height;
};

static void release_texture(ID3D11Texture2D** tex) {
    if (*tex) {
        ID3D11Texture2D_Release(*tex);
        *tex = NULL;
    }
}

static void release_view(IUnknown** view) {
    if (*view) {
        IUnknown_Release(*view);
        *view = NULL;
    }
}

static void release_targets(d3d11_post_t* p) {
    release_view((IUnknown**)&p->edges_rtv);
    release_view((IUnknown**)&p->edges_srv);
    release_view((IUnknown**)&p->weights_rtv);
    release_view((IUnknown**)&p->weights_srv);
    release_view((IUnknown**)&p->scene_out_rtv);
    release_view((IUnknown**)&p->scene_out_srv);
    release_texture(&p->edges);
    release_texture(&p->weights);
    release_texture(&p->scene_out);
}

static ID3D11Texture2D* make_target(ID3D11Device* dev, unsigned w, unsigned h, DXGI_FORMAT format) {
    D3D11_TEXTURE2D_DESC d;
    ID3D11Texture2D* tex = NULL;
    memset(&d, 0, sizeof d);
    d.Width = w;
    d.Height = h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &tex))) return NULL;
    return tex;
}

static int make_lookup(ID3D11Device* dev, unsigned w, unsigned h, const uint8_t* rgba, ID3D11Texture2D** out,
                       ID3D11ShaderResourceView** view) {
    D3D11_TEXTURE2D_DESC d;
    D3D11_SUBRESOURCE_DATA data;
    memset(&d, 0, sizeof d);
    d.Width = w;
    d.Height = h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    memset(&data, 0, sizeof data);
    data.pSysMem = rgba;
    data.SysMemPitch = w * 4u;
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, &data, out))) return 0;
    if (FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource*)*out, NULL, view))) {
        release_texture(out);
        return 0;
    }
    return 1;
}

d3d11_post_t* d3d11_post_create(const d3d11_post_desc_t* desc) {
    d3d11_post_t* p;
    D3D11_BUFFER_DESC bd;
    D3D11_SAMPLER_DESC sd;
    D3D11_BLEND_DESC bl;
    D3D11_DEPTH_STENCIL_DESC ds;
    D3D11_RASTERIZER_DESC rs;
    uint8_t* area = NULL;
    uint8_t* search = NULL;
    size_t area_bytes = 0, search_bytes = 0;
    if (!desc || !desc->device || !desc->context || !desc->vs_quad || !desc->ps_smaa_edge || !desc->ps_smaa_weights ||
        !desc->ps_smaa_blend || !desc->ps_cas)
        return NULL;
    p = (d3d11_post_t*)calloc(1, sizeof *p);
    if (!p) return NULL;
    p->device = desc->device;
    p->context = desc->context;
    p->vs_quad = desc->vs_quad;
    p->ps_edge = desc->ps_smaa_edge;
    p->ps_weights = desc->ps_smaa_weights;
    p->ps_blend = desc->ps_smaa_blend;
    p->ps_cas = desc->ps_cas;
    ID3D11Device_AddRef(p->device);
    ID3D11DeviceContext_AddRef(p->context);

    memset(&bd, 0, sizeof bd);
    bd.ByteWidth = sizeof(d3d11_pass_constants_t);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    memset(&sd, 0, sizeof sd);
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    memset(&bl, 0, sizeof bl);
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    memset(&ds, 0, sizeof ds);
    memset(&rs, 0, sizeof rs);
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    rs.DepthClipEnable = TRUE;
    if (FAILED(ID3D11Device_CreateBuffer(p->device, &bd, NULL, &p->cb)) ||
        FAILED(ID3D11Device_CreateSamplerState(p->device, &sd, &p->sampler)) ||
        FAILED(ID3D11Device_CreateBlendState(p->device, &bl, &p->blend)) ||
        FAILED(ID3D11Device_CreateDepthStencilState(p->device, &ds, &p->depth)) ||
        FAILED(ID3D11Device_CreateRasterizerState(p->device, &rs, &p->raster)) ||
        !jpt_smaa_lookup_rgba(&area, &area_bytes, &search, &search_bytes) ||
        !make_lookup(p->device, JPT_SMAA_AREA_WIDTH, JPT_SMAA_AREA_HEIGHT, area, &p->area, &p->area_srv) ||
        !make_lookup(p->device, JPT_SMAA_SEARCH_WIDTH, JPT_SMAA_SEARCH_HEIGHT, search, &p->search, &p->search_srv)) {
        free(area);
        free(search);
        d3d11_post_destroy(p);
        return NULL;
    }
    free(area);
    free(search);
    return p;
}

void d3d11_post_destroy(d3d11_post_t* p) {
    if (!p) return;
    release_targets(p);
    release_view((IUnknown**)&p->area_srv);
    release_view((IUnknown**)&p->search_srv);
    release_texture(&p->area);
    release_texture(&p->search);
    release_view((IUnknown**)&p->cb);
    release_view((IUnknown**)&p->sampler);
    release_view((IUnknown**)&p->blend);
    release_view((IUnknown**)&p->depth);
    release_view((IUnknown**)&p->raster);
    if (p->context) ID3D11DeviceContext_Release(p->context);
    if (p->device) ID3D11Device_Release(p->device);
    free(p);
}

int d3d11_post_resize(d3d11_post_t* p, unsigned width, unsigned height) {
    if (!p || !width || !height) return 0;
    if (p->width == width && p->height == height && p->edges && p->weights) return 1;
    release_targets(p);
    p->width = p->height = 0;
    p->edges = make_target(p->device, width, height, DXGI_FORMAT_R8G8B8A8_UNORM);
    p->weights = make_target(p->device, width, height, DXGI_FORMAT_R8G8B8A8_UNORM);
    p->scene_out = make_target(p->device, width, height, DXGI_FORMAT_B8G8R8A8_UNORM);
    if (!p->edges || !p->weights || !p->scene_out ||
        FAILED(ID3D11Device_CreateRenderTargetView(p->device, (ID3D11Resource*)p->edges, NULL, &p->edges_rtv)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(p->device, (ID3D11Resource*)p->edges, NULL, &p->edges_srv)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(p->device, (ID3D11Resource*)p->weights, NULL, &p->weights_rtv)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(p->device, (ID3D11Resource*)p->weights, NULL, &p->weights_srv)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(p->device, (ID3D11Resource*)p->scene_out, NULL, &p->scene_out_rtv)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(p->device, (ID3D11Resource*)p->scene_out, NULL, &p->scene_out_srv))) {
        release_targets(p);
        return 0;
    }
    p->width = width;
    p->height = height;
    return 1;
}

int d3d11_post_ready(const d3d11_post_t* p) { return p && p->width && p->height && p->edges && p->weights; }

static void set_pass(d3d11_post_t* p, ID3D11DeviceContext* ctx, const float rect[4], const float uv[4],
                     const float params[4]) {
    D3D11_MAPPED_SUBRESOURCE m;
    d3d11_pass_constants_t c;
    memset(&c, 0, sizeof c);
    memcpy(c.rect, rect, sizeof c.rect);
    memcpy(c.uv, uv, sizeof c.uv);
    c.color[0] = c.color[1] = c.color[2] = c.color[3] = 1.0f;
    if (params) memcpy(c.params, params, sizeof c.params);
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource*)p->cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy(m.pData, &c, sizeof c);
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource*)p->cb, 0);
    }
}

static void draw_pass(d3d11_post_t* p, ID3D11DeviceContext* ctx, ID3D11PixelShader* ps,
                      ID3D11ShaderResourceView* scene, ID3D11ShaderResourceView* area,
                      ID3D11ShaderResourceView* search, ID3D11ShaderResourceView* edges,
                      ID3D11ShaderResourceView* blend, ID3D11RenderTargetView* out) {
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)p->width, (float)p->height, 0.0f, 1.0f };
    float factor[4] = { 0, 0, 0, 0 };
    ID3D11ShaderResourceView* none0[2] = { NULL, NULL };
    ID3D11ShaderResourceView* none4[4] = { NULL, NULL, NULL, NULL };
    ID3D11ShaderResourceView* maps[4] = { area, search, edges, blend };
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &out, NULL);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(ctx, p->vs_quad, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 2, 1, &p->cb);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 2, 1, &p->cb);
    if (scene) ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &scene);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 30, 4, maps);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &p->sampler);
    ID3D11DeviceContext_RSSetState(ctx, p->raster);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_OMSetBlendState(ctx, p->blend, factor, 0xFFFFFFFFu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, p->depth, 0);
    ID3D11DeviceContext_Draw(ctx, 4, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, none0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 30, 4, none4);
}

int d3d11_post_apply(d3d11_post_t* p, ID3D11DeviceContext* ctx, int smaa, int cas,
                     ID3D11ShaderResourceView* scene, ID3D11RenderTargetView* out) {
    static const float rect[4] = { -1.0f, 1.0f, 1.0f, -1.0f };
    static const float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    float params[4];
    if (!ctx || !d3d11_post_ready(p) || !scene || !out || (!smaa && !cas)) return 0;
    params[0] = 1.0f / (float)p->width;
    params[1] = 1.0f / (float)p->height;
    params[2] = (float)p->width;
    params[3] = (float)p->height;
    if (smaa) {
        set_pass(p, ctx, rect, uv, params);
        draw_pass(p, ctx, p->ps_edge, scene, NULL, NULL, NULL, NULL, p->edges_rtv);
        draw_pass(p, ctx, p->ps_weights, NULL, p->area_srv, p->search_srv, p->edges_srv, NULL, p->weights_rtv);
        if (!cas) {
            draw_pass(p, ctx, p->ps_blend, scene, NULL, NULL, NULL, p->weights_srv, out);
            return 1;
        }
        draw_pass(p, ctx, p->ps_blend, scene, NULL, NULL, NULL, p->weights_srv, p->scene_out_rtv);
        params[0] = jpt_post_cas_peak();
        set_pass(p, ctx, rect, uv, params);
        draw_pass(p, ctx, p->ps_cas, p->scene_out_srv, NULL, NULL, NULL, NULL, out);
        return 1;
    }
    params[0] = jpt_post_cas_peak();
    set_pass(p, ctx, rect, uv, params);
    draw_pass(p, ctx, p->ps_cas, scene, NULL, NULL, NULL, NULL, out);
    return 1;
}
