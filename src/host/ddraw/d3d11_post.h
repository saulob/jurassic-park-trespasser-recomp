#ifndef TRESPASSER_D3D11_POST_H
#define TRESPASSER_D3D11_POST_H

#include <d3d11.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The rectangle pass constants, shared by the renderer and the post-processing passes. */
typedef struct {
    float rect[4], uv[4], color[4];
    float depth, pad[3];
    float params[4], pad2[4];
} d3d11_pass_constants_t;

typedef struct d3d11_post d3d11_post_t;

typedef struct {
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    ID3D11VertexShader* vs_quad;
    ID3D11PixelShader* ps_smaa_edge;
    ID3D11PixelShader* ps_smaa_weights;
    ID3D11PixelShader* ps_smaa_blend;
    ID3D11PixelShader* ps_cas;
} d3d11_post_desc_t;

d3d11_post_t* d3d11_post_create(const d3d11_post_desc_t* desc);
void d3d11_post_destroy(d3d11_post_t* post);
int d3d11_post_resize(d3d11_post_t* post, unsigned width, unsigned height);
int d3d11_post_ready(const d3d11_post_t* post);

/* scene is the resolved world picture; the result goes to out (the back buffer). */
int d3d11_post_apply(d3d11_post_t* post, ID3D11DeviceContext* context, int smaa, int cas,
                     ID3D11ShaderResourceView* scene, ID3D11RenderTargetView* out);

#ifdef __cplusplus
}
#endif

#endif
