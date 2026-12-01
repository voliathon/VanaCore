/* gfx_d3d12_rt.h: an include unit of gfx_d3d12.c (in its scope: g_dev, g_fxs, list, ring, buf_state, mat_inverse, ROOT_RT).
 * Ray-traced reflections (refl_rt): where the screen-space reflections find nothing (fx_ssr: the ray left the picture or went
 * behind everything), the ray goes on through a bounding-volume tree (rtbvh.c), walked in the pixel shader (bvh_trace). The game is a
 * 32-bit process, where Windows shows the card no DXR (tier 0), so no hardware rays: the tree is a plain buffer, read as a root
 * view (t0, space3), and a small one a frame (t1) with the view's inverse that takes the ray into the world. Two trees can be
 * held: the zone's collision (refl_rt 1, floors.c), and the zone's own meshes (refl_rt 2, zonemesh.c), which also take the rays
 * the screen could answer, so what is reflected no longer follows the camera. */
#pragma once

static struct
{
    GfxBuf* bvh[2];         /* the trees: [0] the collision's, [1] the zone's meshes' (rtbvh.h), or NULL */
    uint32_t node_bytes[2]; /* where each one's triangles start */
    uint32_t attr_at;       /* the meshes' tree: where each triangle's own words start (uv, colours, texture: zonemesh.c), 0 none */
    GfxTex* const* tex;     /* its textures, by the index the triangles hold (owned by zonemesh.c) */
    uint32_t ntex;
} g_rtx;

/* The kept sky (the one colour and the map below) as the zone's fog has it: what is kept was seen some time ago, and the sky it was
 * darkens and brightens with the fog. The fog's colour is eased, as the height fog's (it's set per object, and the one a scene
 * carries differs from frame to frame); each 2% it changes by, the kept sky is taken by the same ratio (in steps: a half float
 * rounds a frame's own change away) */
typedef struct SkyKeep
{
    int fresh;    /* a new zone: nothing is kept */
    int have;     /* fog and ref are set */
    float fog[3]; /* the zone's fog colour, eased */
    float ref[3]; /* ... as of the last step */
} SkyKeep;
static SkyKeep g_skykeep = { 1 };

static int g_rt_sky; /* the sky's colour was worked out this frame, for the reflections (the composite's pass: fx_skycol) */

/* gfx.h: a tree (scene 0 the collision's, 1 the zone's meshes'); NULL or 0: let the last go */
void gfx_scene_rt_geometry(const void* data, uint32_t bytes, uint32_t node_bytes, int scene, uint32_t attr_at, GfxTex* const* tex, uint32_t ntex)
{
    const int k = scene ? 1 : 0;
    if (g_rtx.bvh[k])
        gfx_buf_destroy(g_rtx.bvh[k]), g_rtx.bvh[k] = NULL;
    g_rtx.node_bytes[k] = 0;
    if (k)
        g_rtx.attr_at = 0, g_rtx.tex = NULL, g_rtx.ntex = 0, g_skykeep.fresh = 1; /* (the zone's meshes go and come as it changes) */
    if (!data || !bytes || !g_dev)
        return;
    GfxBuf* b = gfx_buf_create(bytes);
    if (!b)
        return;
    gfx_buf_upload(b, data, bytes);
    g_rtx.bvh[k] = b, g_rtx.node_bytes[k] = node_bytes;
    if (k)
        g_rtx.attr_at = attr_at, g_rtx.tex = tex, g_rtx.ntex = ntex > 1024 ? 1024 : ntex;
    fprintf(stderr, "[recomp] gfx: ray tracing: the zone's %s tree, %u KB (triangles from byte %u)\n", k ? "mesh" : "collision", bytes >> 10,
        node_bytes);
}

/* before fx_ssr: its two root views, the tree (or, with none, the frame's words again, which it never reads) and the frame's
 * words: the view's inverse (16 floats), then 1 (the collision's tree) or 2 (the meshes') and where the triangles start when a
 * tree is bound, else 0. Both are always set while the reflections run, since the pipeline reads them under a branch */
static void rt_bind(ID3D12GraphicsCommandList* l, const GfxScene* s, int sky_ok)
{
    rt_bind_view(l, s->view, s->ambient, sky_ok, g_fxs.refl_rt > 0.0f, g_fxs.refl_rt >= 2.0f);
}

/* ... for a view (the lamp lights' shadows, lamp_layer): traced or not, by the meshes' tree where there is one. 0: not bound */
static int rt_bind_view(ID3D12GraphicsCommandList* l, const float view[16], const float ambient[3], int sky_ok, int traced, int meshes)
{
    const uint32_t nslot = g_rtx.tex ? g_rtx.ntex : 0;
    Alloc a = ring(96 + 4 * nslot, 16);
    if (!a.cpu)
        return 0;
    memset(a.cpu, 0, 96 + 4 * nslot);
    float inv[16];
    const int k = meshes && g_rtx.bvh[1] ? 1 : 0;
    const int on = traced && g_rtx.bvh[k] && mat_inverse(inv, view);
    if (on)
    {
        memcpy(a.cpu, inv, 64);
        /* this frame's world up in view space (words 20 to 22; as the effects' u.up, but not eased over frames: that one lags a
         * camera that pitches, and a reflection taken along it swung after it) */
        {
            const float sign = inv[5] < 0.0f ? -1.0f : 1.0f;
            const float up[3] = { inv[1] * sign, inv[5] * sign, inv[9] * sign };
            const float len = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
            float unit[3];
            for (int j = 0; j < 3; ++j)
                unit[j] = len > 1e-6f ? up[j] / len : 0.0f;
            memcpy(a.cpu + 80, unit, 12);
        }
        /* the scene's ambient light (word 23: 10 bits a channel, 0 to 2), for the light on what a ray finds as the game has it */
        {
            uint32_t w = 0;
            for (int j = 0; j < 3; ++j)
                w |= (uint32_t)(fminf(fmaxf(ambient[j], 0.0f), 2.0f) * 511.0f + 0.5f) << (10 * j);
            ((uint32_t*)a.cpu)[23] = w;
        }
        ((uint32_t*)a.cpu)[16] = 1u + (uint32_t)k, ((uint32_t*)a.cpu)[17] = g_rtx.node_bytes[k], ((uint32_t*)a.cpu)[19] = sky_ok ? 1u : 0u;
        if (k)
        {
            /* the meshes' textures: their heap slots, read by index (word 24 on), each in the state a pixel shader reads it in */
            ((uint32_t*)a.cpu)[18] = g_rtx.attr_at;
            for (uint32_t i = 0; i < nslot; ++i)
            {
                GfxTex* t = g_rtx.tex[i];
                if (t && t->srv >= 0)
                    tex_state(t, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE), ((uint32_t*)a.cpu)[24 + i] = (uint32_t)t->srv;
            }
        }
        /* (read by a pixel shader: its state beside the vertex reads' the buffers have) */
        buf_state(g_rtx.bvh[k], BUF_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    ID3D12GraphicsCommandList_SetGraphicsRootShaderResourceView(l, ROOT_RT, on ? g_rtx.bvh[k]->gpu : a.gpu);
    ID3D12GraphicsCommandList_SetGraphicsRootShaderResourceView(l, ROOT_RTV, a.gpu);
    return 1;
}

/* The sky map (gfx_d3d12_rt_hlsl.h SKY_MAP_HLSL), two kept in turn (this frame's, read by the reflections, and the last): made by
 * sky_map_pass, read by fx_ssr as input 11 while g_skymap_ok (u.rtx.z) */
static FxTex g_skymap[2];
static int g_skymap_i, g_skymap_ok;

/* the kept sky's part of the sky passes' uniforms (a copy of the frame's: refl and refl2 are fx_ssr's): refl the ratio kept colours
 * are taken by and w 1 in a new zone, refl2 the fog's colour and w how far the map's seen texels ease toward the one colour */
static void sky_keep(FxU* u, const GfxScene* s)
{
    SkyKeep* k = &g_skykeep;
    const int fogged = s && s->fog[2] != 0.0f;
    if (k->fresh)
    {
        /* (whatever the scene carries till it draws something fogged: not the last zone's) */
        if (s)
            memcpy(k->fog, s->fogcolor, 12), memcpy(k->ref, s->fogcolor, 12);
        k->have = 0;
    }
    if (fogged && !k->have)
        memcpy(k->fog, s->fogcolor, 12), memcpy(k->ref, s->fogcolor, 12), k->have = 1;
    int step = 0;
    for (int j = 0; j < 3; ++j)
    {
        if (fogged)
            k->fog[j] += (s->fogcolor[j] - k->fog[j]) * 0.04f;
        u->refl[j] = (k->fog[j] + 0.02f) / (k->ref[j] + 0.02f);
        step |= fabsf(u->refl[j] - 1.0f) > 0.02f;
        u->refl2[j] = k->fog[j];
    }
    if (step)
        memcpy(k->ref, k->fog, 12);
    else
        u->refl[0] = u->refl[1] = u->refl[2] = 1.0f;
    u->refl[3] = k->fresh ? 1.0f : 0.0f;
    u->refl2[3] = (g_serial & 63) == 0 ? 0.032f : 0.0f;
    k->fresh = 0;
}

/* this frame's sky map from the last and the scene (inputs: the scene, its depth, the last map, this frame's one sky colour, as
 * fx_skycol's), by fx_skycol's pipeline with u.rtx.w 1 and the world's directions taken to the view's by the view's rotation in
 * u.rtx, u.rbf and u.bloom (a copy of the frame's uniforms: those are the pass's own) */
static void sky_map_pass(const FxU* u, int32_t depth_srv, const FxTex* sky, const GfxScene* s)
{
    if (!s || !fx_tex(&g_skymap[0], DXGI_FORMAT_R16G16B16A16_FLOAT, SKYMAP_W + 1, SKYMAP_H) ||
        !fx_tex(&g_skymap[1], DXGI_FORMAT_R16G16B16A16_FLOAT, SKYMAP_W + 1, SKYMAP_H))
        return;
    FxTex* last = &g_skymap[g_skymap_i];
    FxTex* map = &g_skymap[g_skymap_i ^ 1];
    g_skymap_i ^= 1;
    fx_state(last, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    fx_state(map, D3D12_RESOURCE_STATE_RENDER_TARGET);
    FxU mu = *u;
    const float* v = s->view;
    mu.rtx[0] = v[0], mu.rtx[1] = v[4], mu.rtx[2] = v[8], mu.rtx[3] = 1.0f;
    mu.rbf[0] = v[1], mu.rbf[1] = v[5], mu.rbf[2] = v[9], mu.rbf[3] = 0.0f;
    mu.bloom[0] = v[2], mu.bloom[1] = v[6], mu.bloom[2] = v[10], mu.bloom[3] = 0.0f;
    const float vp[4] = { 0, 0, (float)(SKYMAP_W + 1), (float)SKYMAP_H };
    const int32_t in[4] = { g_fx.src.srv, depth_srv, last->srv, sky->srv };
    fx_draw(heap_cpu(&g_rtv, map->rtv), SKYMAP_W + 1, SKYMAP_H, g_fx.skycol_pso, vp, &mu, in, 4, 0, 0);
    fx_state(map, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    g_skymap_ok = 1;
}

/* The sky's colour, one texel from this frame's scene (and the last frame's, to ease from), for the height fog (fog_color=sky: the
 * composite's eighth input) and the ray-traced reflections' sky (fx_ssr's input 11, rt_sky_input); with them, the sky map too */
static void sky_colour_pass(FxU* u, int32_t depth_srv, int32_t* comp_in, const GfxScene* s)
{
    const int fogsky = g_fxs.fog_mode == 1.0f && g_fxs.fog > 0.0f;
    const int rtsky = g_fxs.refl_rt >= 2.0f && g_fxs.refl > 0.0f;
    g_rt_sky = 0, g_skymap_ok = 0, u->rtx[2] = 0.0f;
    if (!(fogsky || rtsky) || !g_fx.skycol_pso || !fx_tex(&g_fx.sky[0], DXGI_FORMAT_R16G16B16A16_FLOAT, 1, 1) || !fx_tex(&g_fx.sky[1], DXGI_FORMAT_R16G16B16A16_FLOAT, 1, 1))
        return;
    FxTex* last_sky = &g_fx.sky[g_fx.sky_i];
    FxTex* sky = &g_fx.sky[g_fx.sky_i ^ 1];
    g_fx.sky_i ^= 1;
    fx_state(last_sky, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    fx_state(sky, D3D12_RESOURCE_STATE_RENDER_TARGET);
    float vp1[4] = { 0, 0, 1, 1 };
    const int32_t sky_in[3] = { g_fx.src.srv, depth_srv, last_sky->srv };
    FxU ku = *u;
    sky_keep(&ku, s);
    ku.rtx[3] = 0.0f;
    gpu_part(GP_SKY);
    fx_draw(heap_cpu(&g_rtv, sky->rtv), 1, 1, g_fx.skycol_pso, vp1, &ku, sky_in, 3, 0, 0);
    gpu_part(GP_REST);
    fx_state(sky, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    if (fogsky)
        comp_in[7] = sky->srv, u->grade2[3] = 1.0f;
    g_rt_sky = rtsky;
    if (rtsky)
    {
        sky_map_pass(&ku, depth_srv, sky, s);
        u->rtx[2] = g_skymap_ok ? 1.0f : 0.0f;
    }
}

/* fx_ssr's input 11: the sky's colour, where the ray-traced reflections want it and sky_colour_pass made it this frame (1); its
 * input 10 the same when the characters' mask isn't there (a placeholder: an input past the last given must be one) */
static int rt_sky_input(int32_t* ssr_in, int* ssr_n)
{
    if (!g_rt_sky || g_fxs.refl_rt < 2.0f)
        return 0;
    FxTex* sky = &g_fx.sky[g_fx.sky_i];
    fx_state(sky, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    if (ssr_in[10] < 0)
        ssr_in[10] = sky->srv;
    ssr_in[11] = g_skymap_ok ? g_skymap[g_skymap_i].srv : sky->srv, *ssr_n = 12; /* (the sky map, its one colour at x SKYMAP_W) */
    return 1;
}

/* The reflections' layer's size: with the ray tracing on, 25 to 100% of the scene's each way (refl_rt_res; half by default: a ray in
 * each pixel through the zone's tree was 8 ms a frame at 3440x1440, 2026-11-26, and what they show is soft). The composite reads it
 * by the nearest depth of its texels (lay_at), against the depth level nearest its size: that level's index */
static int rt_layer_size(uint32_t aw, uint32_t ah, uint32_t* w, uint32_t* h)
{
    const float res = g_fxs.refl_rt >= 2.0f ? fminf(fmaxf(g_fxs.refl_rt_res, 0.25f), 1.0f) : 1.0f;
    *w = (uint32_t)ceilf((float)aw * res), *h = (uint32_t)ceilf((float)ah * res);
    return res < 0.4f ? 2 : res < 0.6f ? 1 : 0;
}
