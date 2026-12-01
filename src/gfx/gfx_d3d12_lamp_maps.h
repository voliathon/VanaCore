/* gfx_d3d12_lamp_maps.h: an include unit of gfx_d3d12.c (in its scope: g_casters, g_el, SunMap, sun_pipe_key). The characters' shadows
 * in the lamps' and the spells' light: each character near a light drawn again from where the light is, into a square of one depth map,
 * which fx_lamp looks the ground up in (gfx_d3d12_lamp_hlsl.h sl_maps). They were upright capsules, and a character's shadow a blob
 * (2026-12-01); a capsule still stands in for a pair past the map's 16 squares, and for a light within a character's own reach. */
#pragma once

#define LAMP_MAP 2048
#define LAMP_TILE 512 /* (gfx_d3d12_lamp_hlsl.h has these, and LAMP_ROUND, as numbers) */
#define LAMP_TILES 16
#define LAMP_ROUND 4.2f /* the sphere a character is drawn within, in its body's radii round its middle (2.6 radii up) */

typedef struct LampTile
{
    uint32_t light, chr; /* as fx_lamp numbers them */
    float L[3], C[3], R; /* the light, the character's middle and the sphere round it, view space */
    float worth;
} LampTile;

/* whether the characters' draws are kept for it (caster_wanted) */
static int lamp_maps_wanted(void)
{
    return (g_fxs.elight_lamp > 0.0f && g_fxs.elight_lamp_shadow > 0.0f) || (g_fxs.elight_spell > 0.0f && g_fxs.elight_spell_block > 0.0f) ||
           g_fxs.player_light > 0.0f;
}

/* a pair among the n kept in order, the most worth first; how many are kept now */
static unsigned lamp_tile_keep(LampTile* t, unsigned n, const LampTile* p)
{
    unsigned at = n;
    if (n == LAMP_TILES)
    {
        if (t[n - 1].worth >= p->worth)
            return n;
        at = n - 1;
    }
    else
        ++n;
    for (; at > 0 && t[at - 1].worth < p->worth; --at)
        t[at] = t[at - 1];
    t[at] = *p;
    return n;
}

/* the pairs of a light and a character in it worth a square: by how bright the light is on them, and how near the camera they are */
static unsigned lamp_tiles(const FxU* u, LampTile* t)
{
    unsigned n = 0;
    for (uint32_t k = 0; k < GFX_SPELL_LIGHTS + GFX_LAMP_LIGHTS + GFX_ZONE_LIGHTS; ++k)
    {
        const int lamp = k >= GFX_SPELL_LIGHTS, own = k >= GFX_SPELL_LIGHTS + GFX_LAMP_LIGHTS;
        const float* L = lamp ? u->llight[k - GFX_SPELL_LIGHTS] : u->slight[k];
        const float* set = lamp ? u->llc : u->slc;
        const float* col = own ? u->lcol[k - GFX_SPELL_LIGHTS - GFX_LAMP_LIGHTS] : NULL;
        const float reach = col ? col[3] : set[2], lum = col ? fmaxf(col[0], fmaxf(col[1], col[2])) : 1.0f;
        if (!(L[3] > 0.0f) || !(set[0] > 0.0f) || !(set[3] > 0.0f) || !(reach > 0.0f))
            continue;
        for (uint32_t c = 0; c < GFX_LAMP_CHARS; ++c)
        {
            LampTile p = { k, c, { L[0], L[1], L[2] }, { 0, 0, 0 }, u->lchar[c][3] * LAMP_ROUND, 0.0f };
            float dd = 0.0f, cam = 0.0f;
            for (int j = 0; j < 3; ++j)
            {
                p.C[j] = u->lchar[c][j] + u->up[j] * (u->lchar[c][3] * 2.6f);
                dd += (p.C[j] - L[j]) * (p.C[j] - L[j]), cam += p.C[j] * p.C[j];
            }
            const float d = sqrtf(dd), x = (d / reach) * (d / reach), win = fmaxf(1.0f - x * x, 0.0f);
            p.worth = L[3] * lum * win * win / (1.0f + 16.0f * x) / (1.0f + 0.01f * cam);
            if (p.R > 0.0f && d > 1.15f * p.R && win > 0.0f)
                n = lamp_tile_keep(t, n, &p);
        }
    }
    return n;
}

/* view space to a tile's clip space (row vectors): a perspective from the light round the character's sphere, its axes as sl_maps makes
 * them */
static void lamp_tile_matrix(const LampTile* t, const float up[4], float m[16])
{
    float a[3] = { t->C[0] - t->L[0], t->C[1] - t->L[1], t->C[2] - t->L[2] }, ref[3] = { up[0], up[1], up[2] };
    const float d = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    for (int j = 0; j < 3; ++j)
        a[j] /= d;
    if (fabsf(a[0] * up[0] + a[1] * up[1] + a[2] * up[2]) > 0.9f)
        ref[0] = up[1], ref[1] = up[2], ref[2] = up[0];
    float r[3] = { ref[1] * a[2] - ref[2] * a[1], ref[2] * a[0] - ref[0] * a[2], ref[0] * a[1] - ref[1] * a[0] };
    normalize3(r);
    const float v[3] = { a[1] * r[2] - a[2] * r[1], a[2] * r[0] - a[0] * r[2], a[0] * r[1] - a[1] * r[0] };
    const float k = sqrtf(d * d - t->R * t->R) / t->R, n = d - t->R, f = d + t->R, q = f / (f - n);
    const float* L = t->L;
    for (int j = 0; j < 3; ++j)
        m[j * 4] = r[j] * k, m[j * 4 + 1] = v[j] * k, m[j * 4 + 2] = a[j] * q, m[j * 4 + 3] = a[j];
    const float la = L[0] * a[0] + L[1] * a[1] + L[2] * a[2];
    m[12] = -k * (L[0] * r[0] + L[1] * r[1] + L[2] * r[2]), m[13] = -k * (L[0] * v[0] + L[1] * v[1] + L[2] * v[2]);
    m[14] = -q * (la + n), m[15] = -la;
}

/* one of a character's draws into the square bound */
static void lamp_caster(ID3D12GraphicsCommandList* l, Caster* cs)
{
    const int at = alpha_tested(&cs->lib.fs);
    if (!cs->sun_ps)
    {
        PipeKey pk;
        sun_pipe_key(cs, at, 1, &pk);
        cs->sun_ps = pipeline_for(&pk, cs->vs, cs->ps);
    }
    if (!cs->sun_ps)
        return;
    if (at)
    {
        for (int t = 0; t < 8; ++t)
            if (cs->tex[t])
                tex_state(cs->tex[t], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(l, ROOT_BIND, 16, cs->bind, 0);
    }
    set_pso(cs->sun_ps);
    set_topology((D3D12_PRIMITIVE_TOPOLOGY)cs->topo);
    ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(l, ROOT_U, cs->ub);
    for (int j = 0; j <= GFX_NSTREAMS; ++j)
        if (cs->buf[j])
            buf_state(cs->buf[j], BUF_READ);
    for (int st = 0; st < GFX_NSTREAMS; ++st)
        ID3D12GraphicsCommandList_SetGraphicsRootShaderResourceView(l, ROOT_STREAM0 + st, cs->vb[st]);
    DrawNote* dn = dred_draw(l, "a character's shadow in a lamp's light", cs->n);
    if (dn)
        dn->start = cs->ibv.BufferLocation ? 0 : cs->vstart, dn->flags = cs->ibv.BufferLocation ? DN_INDEXED : 0, dn->rw = dn->rh = LAMP_MAP;
    if (cs->ibv.BufferLocation)
    {
        ID3D12GraphicsCommandList_IASetIndexBuffer(l, &cs->ibv);
        ID3D12GraphicsCommandList_DrawIndexedInstanced(l, cs->n, 1, 0, 0, 0);
    }
    else
        ID3D12GraphicsCommandList_DrawInstanced(l, cs->n, 1, cs->vstart, 0);
}

/* how far a character's draw (its first vertex) is from a tile's character, squared, view space; far off where it isn't known */
static float lamp_caster_off(const Caster* cs, const LampTile* t)
{
    float w[4], d2 = 0.0f;
    for (int j = 0; j < 4; ++j)
        w[j] = cs->clip0[0] * g_el.clip_view[j] + cs->clip0[1] * g_el.clip_view[4 + j] + cs->clip0[2] * g_el.clip_view[8 + j] +
               cs->clip0[3] * g_el.clip_view[12 + j];
    if (!(fabsf(w[3]) > 1e-20f))
        return 1e30f;
    for (int j = 0; j < 3; ++j)
        d2 += (w[j] / w[3] - t->C[j]) * (w[j] / w[3] - t->C[j]);
    return isfinite(d2) ? d2 : 1e30f;
}

/* The squares drawn for this frame's lights and characters (u->llight, u->slight, u->lchar), and which each is of for fx_lamp: u->lsm,
 * a square's light * 8 + its character + 1, 0 none. The scene's draws are g_casters' (el_note's gen), or by now the set before */
static void lamp_maps(FxU* u)
{
    memset(u->lsm, 0, sizeof u->lsm);
    Caster* set = !g_el.casters_gen ? NULL : g_set.gen == g_el.casters_gen ? g_casters : g_was.gen == g_el.casters_gen ? g_was.c : NULL;
    const uint32_t ncast = !set ? 0 : set == g_casters ? g_ncasters : g_was.n;
    LampTile t[LAMP_TILES];
    const unsigned n = ncast && u->llc2[2] > 0.0f ? lamp_tiles(u, t) : 0;
    if (!n || !sun_target(&g_fx.lampm, LAMP_MAP))
        return;
    ID3D12GraphicsCommandList* l = list();
    sun_state(&g_fx.lampm, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = heap_cpu(&g_dsv, g_fx.lampm.dsv);
    ID3D12GraphicsCommandList_ClearDepthStencilView(l, dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, NULL);
    ID3D12GraphicsCommandList_OMSetRenderTargets(l, 0, NULL, FALSE, &dsv);
    g_targets_bound = 0;
    drawn_forget();
    for (unsigned i = 0; i < n; ++i)
    {
        const LONG x = (LONG)(i & 3) * LAMP_TILE, y = (LONG)(i >> 2) * LAMP_TILE;
        D3D12_VIEWPORT v = { (float)x, (float)y, LAMP_TILE, LAMP_TILE, 0, 1 };
        D3D12_RECT sc = { x, y, x + LAMP_TILE, y + LAMP_TILE };
        ID3D12GraphicsCommandList_RSSetViewports(l, 1, &v);
        ID3D12GraphicsCommandList_RSSetScissorRects(l, 1, &sc);
        float m[16], M[16];
        lamp_tile_matrix(&t[i], u->up, m);
        mat_mul(M, g_el.clip_view, m);
        ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(l, ROOT_SUN, 16, M, 0);
        for (uint32_t c = 0; c < ncast; ++c)
            if (set[c].chr == 2 && !set[c].dead && lamp_caster_off(&set[c], &t[i]) < 1.7f * t[i].R * t[i].R)
                lamp_caster(l, &set[c]);
        u->lsm[i >> 2][i & 3] = (float)(t[i].light * 8 + t[i].chr + 1);
    }
    g_targets_bound = 0;
    drawn_forget();
    sun_state(&g_fx.lampm, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}
