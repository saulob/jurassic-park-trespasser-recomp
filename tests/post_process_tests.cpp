/* Headless checks of the SMAA 1x and FidelityFX CAS path on WARP: the production shaders and lookup
 * tables, comparison images, UI exclusion, real multisample alpha-to-coverage, and the filtering/mipmap
 * decisions behind vegetation. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "d3d11_post.h"
extern "C" {
#include "d3d11_shaders.h"
#include "ddraw/d3d_translate.h"
}
#include "jpt_config.h"
#include "jpt_post.h"
#include "jpt_smaa_data.h"

static int g_checks, g_failures;
static std::string g_dir;

#define CHECK(cond, ...)                                                                                                \
    do {                                                                                                                \
        g_checks++;                                                                                                     \
        if (!(cond)) {                                                                                                  \
            g_failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                 \
            printf(__VA_ARGS__);                                                                                        \
            printf("\n");                                                                                               \
        }                                                                                                               \
    } while (0)

static bool write_bmp(const char* name, const uint8_t* rgba, int w, int h) {
    std::string path = g_dir + "\\" + name;
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    int row = (w * 3 + 3) & ~3, size = 54 + row * h;
    uint8_t header[54] = { 'B', 'M' };
    auto put32 = [](uint8_t* p, int off, uint32_t v) { memcpy(p + off, &v, 4); };
    put32(header, 2, (uint32_t)size);
    put32(header, 10, 54);
    put32(header, 14, 40);
    put32(header, 18, (uint32_t)w);
    put32(header, 22, (uint32_t)h);
    put32(header, 26, 1);
    put32(header, 28, 24);
    put32(header, 34, (uint32_t)(row * h));
    fwrite(header, 1, sizeof header, f);
    std::vector<uint8_t> line((size_t)row, 0);
    for (int y = h - 1; y >= 0; y--) {
        for (int x = 0; x < w; x++) {
            const uint8_t* p = rgba + ((size_t)y * w + x) * 4;
            line[(size_t)x * 3 + 0] = p[2];
            line[(size_t)x * 3 + 1] = p[1];
            line[(size_t)x * 3 + 2] = p[0];
        }
        fwrite(line.data(), 1, line.size(), f);
    }
    fclose(f);
    printf("image %s\n", path.c_str());
    return true;
}

static ID3DBlob* compile(const char* source, const char* entry, const char* profile) {
    ID3DBlob* code = nullptr;
    ID3DBlob* errors = nullptr;
    HRESULT hr = D3DCompile(source, strlen(source), "post_process_tests", nullptr, nullptr, entry, profile,
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    if (FAILED(hr)) {
        printf("shader %s: %s\n", entry, errors ? (const char*)errors->GetBufferPointer() : "no message");
        if (errors) errors->Release();
        return nullptr;
    }
    if (errors) errors->Release();
    return code;
}

static ID3D11PixelShader* pixel_shader(ID3D11Device* dev, const char* source, const char* entry) {
    ID3DBlob* code = compile(source, entry, "ps_4_0");
    ID3D11PixelShader* ps = nullptr;
    if (!code) return nullptr;
    dev->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps);
    code->Release();
    return ps;
}

static ID3D11VertexShader* vertex_shader(ID3D11Device* dev, const char* source, const char* entry) {
    ID3DBlob* code = compile(source, entry, "vs_4_0");
    ID3D11VertexShader* vs = nullptr;
    if (!code) return nullptr;
    dev->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs);
    code->Release();
    return vs;
}

static const char k_scene_hlsl[] =
    "struct Out { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "Out vs(uint id : SV_VertexID) {\n"
    "  Out o; float2 k = float2(id & 1, id >> 1);\n"
    "  o.pos = float4(k * 2.0 - 1.0, 0.0, 1.0); o.uv = float2(k.x, 1.0 - k.y); return o;\n"
    "}\n"
    "float4 scene(Out i) : SV_Target {\n"
    "  float2 uv = i.uv;\n"
    "  float3 c = lerp(float3(0.06, 0.09, 0.14), float3(0.43, 0.61, 0.80), uv.y);\n"
    "  float diagonal = uv.y - (0.18 + 0.64 * uv.x);\n"
    "  c = lerp(c, float3(0.78, 0.74, 0.62), step(0.0, diagonal));\n"
    "  float thin = abs(uv.y - (0.83 - 0.48 * uv.x));\n"
    "  c = lerp(float3(0.85, 0.12, 0.08), c, step(thin, 0.004));\n"
    "  float2 q = frac(uv * float2(22.0, 9.0)) - 0.5;\n"
    "  float leaf = step(dot(q, q), 0.04 * (0.4 + uv.y));\n"
    "  c = lerp(c, float3(0.10, 0.42, 0.12), leaf);\n"
    "  float grid = frac(uv.x * 90.0 / (0.25 + uv.y)) + frac(uv.y * 34.0);\n"
    "  c *= lerp(1.0, 0.88 + 0.20 * step(0.5, frac(grid)), step(0.25, uv.y));\n"
    "  return float4(saturate(c), 1.0);\n"
    "}\n"
    "float4 ui(Out i) : SV_Target { return float4(1.0, 0.0, 0.0, 1.0); }\n"
    "float4 a2c(Out i) : SV_Target { return float4(1.0, 0.2, 0.1, saturate(i.uv.x)); }\n"
    "Texture2D filter_tex; SamplerState filter_samp;\n"
    "float4 filter(Out i) : SV_Target { return filter_tex.Sample(filter_samp, i.uv * 32.0); }\n"
    "float4 copy_ps(Out i) : SV_Target { return float4(i.uv, 0.25, 1.0); }\n";

struct Rt {
    ID3D11Texture2D* tex = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    ID3D11Texture2D* staging = nullptr;
};

static bool make_rt(ID3D11Device* dev, int w, int h, UINT samples, Rt* rt) {
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = (UINT)w;
    d.Height = (UINT)h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = samples;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &rt->tex))) return false;
    if (FAILED(dev->CreateRenderTargetView(rt->tex, nullptr, &rt->rtv))) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.Format = d.Format;
    sv.ViewDimension = samples > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = 1;
    if (FAILED(dev->CreateShaderResourceView(rt->tex, &sv, &rt->srv))) return false;
    D3D11_TEXTURE2D_DESC sd = d;
    sd.SampleDesc.Count = 1;
    sd.BindFlags = 0;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    return SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, &rt->staging));
}

static void free_rt(Rt* rt) {
    if (rt->staging) rt->staging->Release();
    if (rt->srv) rt->srv->Release();
    if (rt->rtv) rt->rtv->Release();
    if (rt->tex) rt->tex->Release();
    memset(rt, 0, sizeof *rt);
}

static bool read_rt(ID3D11DeviceContext* ctx, Rt* rt, int w, int h, std::vector<uint8_t>& out) {
    D3D11_MAPPED_SUBRESOURCE m;
    out.resize((size_t)w * h * 4);
    ctx->CopyResource(rt->staging, rt->tex);
    if (FAILED(ctx->Map(rt->staging, 0, D3D11_MAP_READ, 0, &m))) return false;
    for (int y = 0; y < h; y++) memcpy(out.data() + (size_t)y * w * 4, (BYTE*)m.pData + (size_t)y * m.RowPitch, (size_t)w * 4);
    ctx->Unmap(rt->staging, 0);
    return true;
}

static void draw_fullscreen(ID3D11DeviceContext* ctx, ID3D11VertexShader* vs, ID3D11PixelShader* ps) {
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->VSSetShader(vs, nullptr, 0);
    ctx->PSSetShader(ps, nullptr, 0);
    ctx->Draw(4, 0);
}

static int changed(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int tol) {
    int n = 0;
    for (size_t i = 0; i < a.size(); i += 4)
        n += abs((int)a[i] - (int)b[i]) > tol || abs((int)a[i + 1] - (int)b[i + 1]) > tol ||
             abs((int)a[i + 2] - (int)b[i + 2]) > tol;
    return n;
}

static void test_config() {
    jpt_config_t c;
    jpt_config_defaults(&c);
    CHECK(c.msaa == 4 && !c.smaa && !c.sharpening, "defaults keep MSAA 4x and sharpening off");
    CHECK(jpt_config_apply(&c, JPT_KEY_MSAA, "smaa") && c.smaa && c.msaa == 1, "SMAA is an antialiasing choice");
    CHECK(jpt_config_apply(&c, JPT_KEY_MSAA, "8") && !c.smaa && c.msaa == 8, "a saved MSAA level survives");
    CHECK(!jpt_config_apply(&c, JPT_KEY_MSAA, "3") && c.msaa == 8, "an unsupported level is refused");
    CHECK(jpt_config_apply(&c, JPT_KEY_SHARPENING, "on") && c.sharpening, "sharpening parses on");
    CHECK(jpt_config_apply(&c, JPT_KEY_SHARPENING, "0") && !c.sharpening, "sharpening parses off");
    CHECK(!strcmp(jpt_default_value(JPT_KEY_MSAA), "4") && !strcmp(jpt_default_value(JPT_KEY_SHARPENING), "0"),
          "Reset to Default restores 4x MSAA and sharpening off");
    jpt_post_configure(1, 1);
    jpt_post_clear_override();
    CHECK(jpt_post_smaa_enabled() && jpt_post_cas_enabled(), "saved post-processing settings apply");
    CHECK(jpt_post_cycle() == JPT_POST_ORIGINAL && !jpt_post_smaa_enabled() && !jpt_post_cas_enabled(),
          "comparison starts at Original");
    CHECK(jpt_post_cycle() == JPT_POST_SMAA && jpt_post_smaa_enabled() && !jpt_post_cas_enabled(), "SMAA only");
    CHECK(jpt_post_cycle() == JPT_POST_CAS && !jpt_post_smaa_enabled() && jpt_post_cas_enabled(), "CAS only");
    CHECK(jpt_post_cycle() == JPT_POST_SMAA_CAS && jpt_post_smaa_enabled() && jpt_post_cas_enabled(), "SMAA + CAS");
    jpt_post_clear_override();
}

static void test_filtering() {
    d3dt_sampler_choice_t c = d3dt_choose_sampler(D3DT_FILTER_ANISOTROPIC, 1, 1, 16);
    CHECK(c.filter == 0x55 && c.mips && c.anisotropy == 16, "16x anisotropic reaches a linear-filtered world texture");
    c = d3dt_choose_sampler(D3DT_FILTER_NEAREST, 1, 1, 16);
    CHECK(c.filter == 0 && c.mips && c.anisotropy == 1, "Nearest keeps point sampling for players who chose it");
    c = d3dt_choose_sampler(D3DT_FILTER_TRILINEAR, 1, 1, 16);
    CHECK(c.filter == 0x15 && c.mips, "trilinear filters between mip levels");

    const uint32_t opaque[4] = { 0xFF204060u, 0xFF204060u, 0xFF204060u, 0xFF204060u };
    CHECK(d3dt_alpha_kind(opaque, 4) == D3DT_ALPHA_OPAQUE, "no alpha is opaque");
    const uint32_t keyed[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0x00000000u };
    CHECK(d3dt_alpha_kind(keyed, 4) == D3DT_ALPHA_BINARY, "color-keyed texels are binary alpha");
    const uint32_t blended[4] = { 0xFF204060u, 0x80102030u, 0xFF204060u, 0xFF204060u };
    CHECK(d3dt_alpha_kind(blended, 4) == D3DT_ALPHA_BLENDED, "a soft edge is blended alpha");

    uint32_t mip[4] = { 0 };
    d3dt_mip_downsample(keyed, 2, 2, D3DT_ALPHA_BINARY, mip);
    CHECK((mip[0] >> 24) == 0xFF && (mip[0] & 0x00FFFFFFu) != 0 && (mip[0] & 0x00FFFFFFu) != 0x00FFFFFFu,
          "binary vegetation keeps coverage and averages only covered colour (got %08X)", mip[0]);
    d3dt_mip_downsample(blended, 2, 2, D3DT_ALPHA_BLENDED, mip);
    CHECK((mip[0] >> 24) > 0x40 && (mip[0] >> 24) < 0xFF, "blended alpha is averaged");
}

static void run_images(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    const int W = 480, H = 270;
    Rt scene, out;
    ID3D11VertexShader* test_vs = vertex_shader(dev, k_scene_hlsl, "vs");
    ID3D11PixelShader *scene_ps = pixel_shader(dev, k_scene_hlsl, "scene");
    ID3D11PixelShader *ui_ps = pixel_shader(dev, k_scene_hlsl, "ui");
    d3d11_post_desc_t pdesc;
    d3d11_post_t* post;
    memset(&pdesc, 0, sizeof pdesc);
    pdesc.device = dev;
    pdesc.context = ctx;
    pdesc.ps_smaa_edge = pixel_shader(dev, d3d11_shader_source, "ps_smaa_edge");
    pdesc.ps_smaa_weights = pixel_shader(dev, d3d11_shader_source, "ps_smaa_weights");
    pdesc.ps_smaa_blend = pixel_shader(dev, d3d11_shader_source, "ps_smaa_blend");
    pdesc.ps_cas = pixel_shader(dev, d3d11_shader_source, "ps_cas");
    {
        ID3DBlob* code = compile(d3d11_shader_source, "vs_quad", "vs_4_0");
        CHECK(code != nullptr, "the production quad vertex shader compiles");
        if (code) {
            dev->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &pdesc.vs_quad);
            code->Release();
        }
    }
    CHECK(scene_ps && ui_ps && pdesc.ps_smaa_edge && pdesc.ps_smaa_weights && pdesc.ps_smaa_blend && pdesc.ps_cas &&
              pdesc.vs_quad,
          "the production SMAA and CAS shaders compile");
    CHECK(make_rt(dev, W, H, 1, &scene) && make_rt(dev, W, H, 1, &out), "comparison targets");
    post = d3d11_post_create(&pdesc);
    CHECK(post && d3d11_post_resize(post, W, H), "the production post-processing module starts");

    /* The scene: hard diagonals, a thin line, foliage-like cutouts and an oblique high-frequency grid. */
    if (scene_ps) {
        float clear[4] = { 0, 0, 0, 1 };
        ID3D11RenderTargetView* rtv = scene.rtv;
        D3D11_RASTERIZER_DESC rd = {};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        ID3D11RasterizerState* rs = nullptr;
        dev->CreateRasterizerState(&rd, &rs);
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->ClearRenderTargetView(rtv, clear);
        ctx->RSSetState(rs);
        D3D11_VIEWPORT vp = { 0, 0, (float)W, (float)H, 0, 1 };
        ctx->RSSetViewports(1, &vp);
        draw_fullscreen(ctx, test_vs, scene_ps);
        if (rs) rs->Release();
    }
    std::vector<uint8_t> original;
    read_rt(ctx, &scene, W, H, original);

    const char* names[4] = { "original.bmp", "smaa.bmp", "cas.bmp", "smaa_cas.bmp" };
    std::vector<std::vector<uint8_t>> results(4);
    for (int mode = 0; mode < 4; mode++) {
        ID3D11RenderTargetView* rtv = out.rtv;
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        if (mode == 0) ctx->CopyResource(out.tex, scene.tex);
        else {
            CHECK(d3d11_post_apply(post, ctx, mode == 1 || mode == 3, mode == 2 || mode == 3, scene.srv, out.rtv),
                  "post-processing mode %d runs", mode);
            ctx->OMSetRenderTargets(1, &out.rtv, nullptr);
        }
        /* UI is composed after the effects: its exact pixels must not be filtered or sharpened. */
        if (ui_ps) {
            D3D11_RECT box = { 16, 16, 120, 54 };
            D3D11_VIEWPORT vp = { 16.0f, 16.0f, 104.0f, 38.0f, 0, 1 };
            ctx->RSSetScissorRects(1, &box);
            D3D11_RASTERIZER_DESC rd = {};
            rd.FillMode = D3D11_FILL_SOLID;
            rd.CullMode = D3D11_CULL_NONE;
            rd.ScissorEnable = TRUE;
            ID3D11RasterizerState* rs = nullptr;
            dev->CreateRasterizerState(&rd, &rs);
            ctx->RSSetState(rs);
            ctx->RSSetViewports(1, &vp);
            draw_fullscreen(ctx, test_vs, ui_ps);
            if (rs) rs->Release();
        }
        read_rt(ctx, &out, W, H, results[(size_t)mode]);
        write_bmp(names[mode], results[(size_t)mode].data(), W, H);
    }

    /* Every changed pixel in the effects must be on detail; a flat sky area stays put. */
    CHECK(changed(original, results[1], 1) > 20, "SMAA changes edges (%d pixels)", changed(original, results[1], 1));
    CHECK(changed(original, results[2], 1) > 20, "CAS changes detailed texture (%d pixels)", changed(original, results[2], 1));
    CHECK(changed(results[1], results[3], 1) > 20, "CAS follows SMAA");
    for (int mode = 0; mode < 4; mode++) {
        const uint8_t* ui = results[(size_t)mode].data() + ((size_t)32 * W + 60) * 4;
        CHECK(ui[0] == 0 && ui[1] == 0 && ui[2] == 255, "UI pixel is untouched in mode %d", mode);
    }
    {
        const uint8_t* a = original.data() + ((size_t)4 * W + 400) * 4;
        const uint8_t* b = results[3].data() + ((size_t)4 * W + 400) * 4;
        CHECK(abs((int)a[0] - (int)b[0]) <= 1 && abs((int)a[1] - (int)b[1]) <= 1 &&
                  abs((int)a[2] - (int)b[2]) <= 1,
              "flat sky is not sharpened into a halo");
    }

    if (post) d3d11_post_destroy(post);
    if (pdesc.ps_smaa_edge) pdesc.ps_smaa_edge->Release();
    if (pdesc.ps_smaa_weights) pdesc.ps_smaa_weights->Release();
    if (pdesc.ps_smaa_blend) pdesc.ps_smaa_blend->Release();
    if (pdesc.ps_cas) pdesc.ps_cas->Release();
    if (pdesc.vs_quad) pdesc.vs_quad->Release();
    if (test_vs) test_vs->Release();
    if (scene_ps) scene_ps->Release();
    if (ui_ps) ui_ps->Release();
    free_rt(&scene);
    free_rt(&out);
}

static void test_filtering_images(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    const int W = 480, H = 270, N = 64;
    uint32_t texels[64 * 64];
    D3D11_TEXTURE2D_DESC td = {};
    D3D11_SUBRESOURCE_DATA data = {};
    D3D11_SAMPLER_DESC sd = {};
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    ID3D11SamplerState *point = nullptr, *aniso = nullptr;
    ID3D11VertexShader* vs = vertex_shader(dev, k_scene_hlsl, "vs");
    ID3D11PixelShader* ps = pixel_shader(dev, k_scene_hlsl, "filter");
    Rt out = {};
    std::vector<std::vector<uint8_t>> got(2);
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            int k = ((x / 2) ^ (y / 2)) & 1;
            texels[y * N + x] = k ? 0xFFE0B040u : 0xFF103060u;
            if (x % 8 == 0 || y % 8 == 0) texels[y * N + x] = 0xFF40E040u;
        }
    td.Width = td.Height = N;
    td.MipLevels = 7;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    data.pSysMem = texels;
    data.SysMemPitch = N * 4;
    {
        HRESULT h1 = dev->CreateTexture2D(&td, nullptr, &tex);
        if (SUCCEEDED(h1)) ctx->UpdateSubresource(tex, 0, nullptr, texels, N * 4, 0);
        HRESULT h2 = tex ? dev->CreateShaderResourceView(tex, nullptr, &srv) : E_FAIL;
        bool h3 = make_rt(dev, W, H, 1, &out);
        CHECK(SUCCEEDED(h1) && SUCCEEDED(h2) && h3 && vs && ps, "filtering fixture resources");
    }
    if (!tex || !srv || !out.rtv || !vs || !ps) {
        if (tex) tex->Release();
        if (srv) srv->Release();
        if (vs) vs->Release();
        if (ps) ps->Release();
        if (out.rtv) free_rt(&out);
        return;
    }
    ctx->GenerateMips(srv);
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.MaxLOD = 0.0f;
    dev->CreateSamplerState(&sd, &point);
    sd.Filter = D3D11_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = 16;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    dev->CreateSamplerState(&sd, &aniso);
    for (int mode = 0; mode < 2; mode++) {
        ID3D11RenderTargetView* rtv = out.rtv;
        D3D11_VIEWPORT vp = { 0, 0, (float)W, (float)H, 0, 1 };
        D3D11_RASTERIZER_DESC rd = {};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        ID3D11RasterizerState* rs = nullptr;
        dev->CreateRasterizerState(&rd, &rs);
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->RSSetState(rs);
        ctx->RSSetViewports(1, &vp);
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->PSSetSamplers(0, 1, mode ? &aniso : &point);
        draw_fullscreen(ctx, vs, ps);
        read_rt(ctx, &out, W, H, got[(size_t)mode]);
        write_bmp(mode ? "filter_anisotropic.bmp" : "filter_nearest.bmp", got[(size_t)mode].data(), W, H);
        if (rs) rs->Release();
    }
    auto neighbouring = [](const std::vector<uint8_t>& p) {
        long n = 0;
        for (int y = 0; y < 270; y++)
            for (int x = 0; x < 479; x++) {
                const uint8_t* a = p.data() + ((size_t)y * 480 + x) * 4;
                const uint8_t* b = a + 4;
                n += abs((int)a[0] - (int)b[0]) + abs((int)a[1] - (int)b[1]) + abs((int)a[2] - (int)b[2]);
            }
        return n;
    };
    CHECK(changed(got[0], got[1], 1) > 100, "the filtering choices differ (%d pixels)", changed(got[0], got[1], 1));
    CHECK(neighbouring(got[1]) < neighbouring(got[0]), "mipmapped anisotropic minification aliases less (%ld vs %ld)",
          (long)neighbouring(got[1]), (long)neighbouring(got[0]));
    if (point) point->Release();
    if (aniso) aniso->Release();
    srv->Release();
    tex->Release();
    ps->Release();
    vs->Release();
    free_rt(&out);
}

static void test_a2c(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    const int W = 256, H = 96;
    Rt ms, resolved;
    UINT levels = 0;
    if (FAILED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_B8G8R8A8_UNORM, 4, &levels)) || !levels) {
        printf("WARP has no 4x MSAA colour target: alpha-to-coverage image skipped\n");
        return;
    }
    ID3D11VertexShader* vs = vertex_shader(dev, k_scene_hlsl, "vs");
    ID3D11PixelShader* ps = pixel_shader(dev, k_scene_hlsl, "a2c");
    CHECK(ps != nullptr && vs != nullptr, "alpha-to-coverage fixture shaders");
    if (!make_rt(dev, W, H, 4, &ms) || !make_rt(dev, W, H, 1, &resolved)) {
        CHECK(0, "MSAA targets");
        if (ps) ps->Release();
        if (vs) vs->Release();
        return;
    }
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ID3D11BlendState* off = nullptr;
    bd.AlphaToCoverageEnable = FALSE;
    dev->CreateBlendState(&bd, &off);
    ID3D11BlendState* on = nullptr;
    bd.AlphaToCoverageEnable = TRUE;
    dev->CreateBlendState(&bd, &on);
    D3D11_VIEWPORT vp = { 0, 0, (float)W, (float)H, 0, 1 };
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    ID3D11RasterizerState* raster = nullptr;
    dev->CreateRasterizerState(&rd, &raster);
    float clear[4] = { 0, 0, 0, 1 };
    std::vector<std::vector<uint8_t>> got(2);
    for (int a2c = 0; a2c < 2; a2c++) {
        ID3D11RenderTargetView* rtv = ms.rtv;
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->ClearRenderTargetView(rtv, clear);
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(raster);
        float factor[4] = { 0, 0, 0, 0 };
        ctx->OMSetBlendState(a2c ? on : off, factor, 0xFFFFFFFFu);
        draw_fullscreen(ctx, vs, ps);
        ctx->ResolveSubresource(resolved.tex, 0, ms.tex, 0, DXGI_FORMAT_B8G8R8A8_UNORM);
        read_rt(ctx, &resolved, W, H, got[(size_t)a2c]);
        write_bmp(a2c ? "a2c_on.bmp" : "a2c_off.bmp", got[(size_t)a2c].data(), W, H);
    }
    auto red = [&](int x) { return got[1][((size_t)32 * W + x) * 4 + 2]; };
    auto red_off = [&](int x) { return got[0][((size_t)32 * W + x) * 4 + 2]; };
    CHECK(red_off(W / 4) > 240 && red_off(0) > 240, "without alpha-to-coverage every sample is covered");
    CHECK(red(0) < 20 && red(W / 4) > 50 && red(W / 4) < 120, "alpha-to-coverage gives real per-sample coverage (%d)",
          red(W / 4));
    CHECK(red(W - 1) > 235, "opaque alpha covers every sample");
    if (off) off->Release();
    if (on) on->Release();
    if (raster) raster->Release();
    if (ps) ps->Release();
    if (vs) vs->Release();
    free_rt(&ms);
    free_rt(&resolved);
}

int main(int argc, char** argv) {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (argc > 2 && !strcmp(argv[1], "--dump")) g_dir = argv[2];
    else {
        char temp[MAX_PATH];
        GetTempPathA(MAX_PATH, temp);
        char leaf[64];
        snprintf(leaf, sizeof leaf, "jpt_post_process_%lu", (unsigned long)GetCurrentProcessId());
        g_dir = std::string(temp) + leaf;
    }
    CreateDirectoryA(g_dir.c_str(), nullptr);
    printf("comparison images: %s\n", g_dir.c_str());

    test_config();
    test_filtering();

    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &dev, nullptr,
                                 &ctx))) {
        printf("post_process_tests: 0 checks, 0 failures (no WARP device)\n");
        return 0;
    }
    run_images(dev, ctx);
    test_filtering_images(dev, ctx);
    test_a2c(dev, ctx);
    ctx->Release();
    dev->Release();
    printf("post_process_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
