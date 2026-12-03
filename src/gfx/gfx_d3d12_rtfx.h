/* gfx_d3d12_rtfx.h: an include unit of gfx_d3d12.c (in its scope: g_dev, g_fxs, g_rt, g_ds, g_serial, draw_encode). The game's
 * effects in the ray-traced reflections ([graphics.effects] refl_rt_fx): a spell, a hike point's glow, a lamp's flare are no
 * surface - blended over the finished picture, no depth, in neither the screen's depth nor the zone's tree - so no ray from the
 * floor finds them. Each effect that adds light (3D, blended ONE + ADD, not the interface: as el_emit takes them), and each unlit
 * model blended over the world (a home point's crystal), is drawn again as it comes, from the scene's own camera, into a layer of
 * its own at half the scene's size each way: its colour (every effect's light added up, no depth test) and where that light is
 * (a second draw of each: its weight times its view z and its weight, added up - GFX_MO_WEIGH, gfx_hlsl.c - so the two sums'
 * quotient is the depth of a pixel's light). fx_zlate, once the game has drawn its last effect, sends each reflecting floor
 * pixel's ray through that layer as the screen-space reflections go through the scene - stepped across the picture, stopping
 * where it passes behind the world - and where it passes an effect's depth, takes the effect's colour there, by the pixel's
 * reflection weight.
 *
 * What the layer holds has to be what a ray can meet (2026-11-28, Whitegate's plaza after dark: the floor's reflection black
 * round the player and across the near floor, stepped at its edge, each lamp's flame a second time in the wrong place):
 * - its alpha is cover, and only a body blended over the world leaves any (mfx_pass_key: GfxPipeKey.over 2, mirror_cover). With
 *   D3D8's one blend for colour and alpha, every effect that adds light left its alpha squared there, and the floor took that
 *   much of the layer's dark for its own picture: black under a lamp's glow, grey under the sky's;
 * - its depth is an effect's where the effect shows, by as much as it shows, not its whole quad. First it was the nearest
 *   effect's where its alpha passed 8 of 255: a glow's clear corners in front of another flame were no longer that flame's depth
 *   for the ray. But an effect that adds light shows by its colour, and many leave their alpha whole across the quad
 *   (2026-11-29, a home point's fountain of streaks: each streak's rectangle stood in the depth in front of the crystal, and the
 *   ray stopped on it - nothing where the quad was clear, the crystal taken at the quad's plane elsewhere, in hard-edged
 *   rectangles). So each draw's depth is weighed by the light it adds there (or a body's cover, four times: it counts for more
 *   than a glow in front of it) and added up, in a float target of its own (g_mfx.w). A nearest depth can't be had from a sum,
 *   and isn't wanted: the colour is every effect's together, and its depth is where most of that light is;
 * - nothing wide (mfx_takes, GfxDraw.fx_wide): the sky's domes and haze round the camera, a zone's sheets of light. A ray
 *   meets such a sheet wherever it goes, and takes whatever effect is drawn at that pixel, at the sheet's depth.
 *
 * Till 2026-11-28 the effects were drawn mirrored about one floor level, then two, picked from the floors the view looked onto: a
 * mirror is true only for floors at its level, and on Whitegate's stairs the walkway and the stairs took both levels and the
 * pool below lost its home point crystal's reflection. A ray through the effects' own depth has no level: every floor shows what
 * its ray meets. */
#pragma once

#define MFX_SCALE 0.5f /* the layer's size, of the scene's each way */

static struct
{
    GfxTex *t, *d;   /* the effects' colour, drawn this frame and read by fx_zlate, and a depth to bind with it (no draw tests it) */
    FxTex w, c;      /* where their light is (weight x view z, weight: GFX_MO_WEIGH), and its coarse map for the trace (mfx_late_in) */
    FxTex r;         /* what the floors' rays met in it, at its size (mfx_half): fx_zlate lays it over the scene (mfx_lay) */
    GfxTex* scene;   /* the scene they're taken from (g_rt then) */
    uint64_t serial; /* the frame they're being drawn in (0 none) */
    uint64_t drawn;  /* the frame they were last begun in */
    float sx, sy;    /* the layer's size over the scene's: a draw's viewport by it (viewport_for) */
    uint32_t n;      /* effects drawn into it */
    float up[4];     /* this frame's up in view space times the effects' strength, for fx_zlate (mfx_refl_in) */
} g_mfx;

/* the models drawn before the scene ends, kept to be drawn into the layer (mfx_rec_new, mfx_replay) */
static struct
{
    Caster* c;
    GfxPipeKey* pipe;
    GfxDepthKey* depth;
    D3D12_GPU_VIRTUAL_ADDRESS* inst; /* a batch's pieces' transforms (gfx_d3d12_batch.h), copied to the ring; 0 a draw of its own */
    uint32_t* ninst;                 /* ... how many, and in which stream (GfxVsKey.inst) in the top byte */
    uint32_t n, cap;
    uint64_t serial; /* the frame they're of */
} g_mfr;

static uint32_t g_mfx_wide; /* the draws too wide for the layer (fx_wide) left out since the log's last line about them */

/* The reflections' strength and wetness (`refl`, u.refl.xy) eased in over REFL_FADE_NS from when they come on after being held
 * back (strength 0 with the setting on: a zone just entered, its floors not read yet) and from a new zone's tree. They came on
 * whole in one frame, the sky suddenly laid over the floors seconds after a zone change (2026-11-30). */
#define REFL_FADE_NS 10000000000ull
static void refl_fade(float* refl)
{
    static uint64_t since;
    static const void* tree;
    const uint64_t now = gfx_now_ns();
    const int held = g_fxs.refl > 0.0f && refl[0] == 0.0f;
    if (held || (const void*)g_rtx.bvh[1] != tree)
        tree = g_rtx.bvh[1], since = 0;
    if (held)
        return;
    if (!since)
        since = now;
    const float t = (float)((double)(now - since) / (double)REFL_FADE_NS);
    const float k = t >= 1.0f ? 1.0f : t * t * (3.0f - 2.0f * t);
    refl[0] *= k, refl[1] *= k;
}

static int mfx_wanted(void)
{
    return g_dev && g_fxs.fx != 0.0f && g_fxs.refl > 0.0f && g_fxs.refl_rt >= 2.0f && g_fxs.refl_rt_fx > 0.0f;
}

static void mfx_release(void)
{
    gfx_tex_destroy(g_mfx.t), gfx_tex_destroy(g_mfx.d);
    const FxTex w = g_mfx.w, c = g_mfx.c, r = g_mfx.r; /* (kept: the effects' targets are let go with the device, gfx_d3d12.c) */
    memset(&g_mfx, 0, sizeof g_mfx);
    g_mfx.w = w, g_mfx.c = c, g_mfx.r = r;
    g_mfr.n = 0, g_mfr.serial = 0; /* (its arrays kept for the next) */
}

/* The models the game draws before the world's scene ends (the effects' compose runs at the first particle): a hike point's
 * crystal, blended over the world without writing depth. Too early for mfx_emit (this frame's layer isn't begun), each is kept as
 * draw_encode keeps a caster - its uniforms, streams, indices and textures, in this frame's ring - with its blend and depth test,
 * and drawn into the layer once it's begun (mfx_replay). Not the zone's decals (D3DRS_ZBIAS: a stain, a patch of other stone
 * blended over a wall): the wall's reflection has them where the screen shows the wall, and laid on their own, over nothing,
 * each came out a bright square on the floor. Only what mfx_takes takes: the zone's own LIT blended pieces (a plaza's stone,
 * the wall's own textures, blended without depth and drawn before the effects) were kept too, and the reflections' ray met them
 * a few yalms up - a big dark shape over the floor, stepped, after dark (2026-11-28) */
static int mfx_takes(const GfxDraw* d);

static Caster* mfx_rec_new(const GfxDraw* d)
{
    if (!mfx_wanted() || g_mfxout || g_mout || g_nout || g_mfx.serial == g_serial || !g_mfx.scene || g_rt != g_mfx.scene || g_rt_face ||
        g_rt_level || d->vs.rhw || d->overlay || d->screen_fx || !d->pipe.blend || !d->depth.zenable || d->depth.zwrite || d->zbias ||
        !mfx_takes(d))
        return NULL;
    if (g_mfr.serial != g_serial)
        g_mfr.n = 0, g_mfr.serial = g_serial;
    if (g_mfr.n == g_mfr.cap)
    {
        const uint32_t cap = g_mfr.cap ? g_mfr.cap * 2 : 64;
        Caster* c = (Caster*)realloc(g_mfr.c, cap * sizeof(Caster));
        if (c)
            g_mfr.c = c;
        GfxPipeKey* p = c ? (GfxPipeKey*)realloc(g_mfr.pipe, cap * sizeof(GfxPipeKey)) : NULL;
        if (p)
            g_mfr.pipe = p;
        GfxDepthKey* z = p ? (GfxDepthKey*)realloc(g_mfr.depth, cap * sizeof(GfxDepthKey)) : NULL;
        if (z)
            g_mfr.depth = z;
        D3D12_GPU_VIRTUAL_ADDRESS* iv = z ? (D3D12_GPU_VIRTUAL_ADDRESS*)realloc(g_mfr.inst, cap * sizeof *iv) : NULL;
        if (iv)
            g_mfr.inst = iv;
        uint32_t* in = iv ? (uint32_t*)realloc(g_mfr.ninst, cap * sizeof *in) : NULL;
        if (!in)
            return NULL;
        g_mfr.ninst = in, g_mfr.cap = cap;
    }
    /* a batch of the zone's blended pieces (a hike point's crystal is one): their transforms, as draw_encode hands them */
    D3D12_GPU_VIRTUAL_ADDRESS iva = 0;
    if (d->ninst)
    {
        Alloc v = ring((size_t)d->ninst * GFX_INST_BYTES, 16);
        if (!v.cpu || !d->vs.inst)
            return NULL;
        memcpy(v.cpu, d->inst, (size_t)d->ninst * GFX_INST_BYTES);
        iva = v.gpu;
    }
    const uint32_t i = g_mfr.n++;
    g_mfr.inst[i] = iva, g_mfr.ninst[i] = d->ninst ? d->ninst | (uint32_t)d->vs.inst << 24 : 0;
    Caster* c = &g_mfr.c[i];
    memset(c, 0, sizeof *c);
    c->lib.vs = d->vs, c->lib.fs = d->fs;
    c->vs = gfx_tokens_kept(d->vs.prog, 0, d->vs_tokens), c->ps = gfx_tokens_kept(d->fs.prog, 1, d->ps_tokens);
    c->cull = d->cull, c->cpu_u = ~0u, c->mfx = 1;
    g_mfr.pipe[i] = d->pipe, g_mfr.depth[i] = d->depth;
    return c;
}

/* An effect's pipeline in the layer, by the pass (g_mfxout), neither with a depth test (every effect adds up, as on the screen,
 * where none writes depth): 2 where its light is - its weight times its view z and its weight (GFX_MO_WEIGH: by the light it
 * adds, or its cover), added into g_mfx.w; 1 its colour, and its alpha its cover (over 2, build_pipeline: mirror_cover - all of
 * its own for one blended over the world, none for one that adds light). The scene's own camera, the draw's own culling */
static void mfx_pass_key(PipeKey* k, int pass)
{
    k->lib.vs.pixel = 0, k->lib.vs.motion = 0, k->lib.vs.cpos = 0;
    k->lib.fs.nmap = 0, k->lib.fs.wet = 0, k->lib.fs.pool = 0, k->lib.fs.hfog = 0;
    k->depth.stencil = k->depth.sfail = k->depth.szfail = k->depth.spass = k->depth.sfunc = k->depth.sread = k->depth.swrite = 0;
    k->zbias = 0;
    k->depth.zenable = 0, k->depth.zwrite = 0;
    if (pass == 2)
    {
        const int adds = k->pipe.dst == 2;
        k->lib.vs.motion = (uint8_t)(GFX_MO_MASK | GFX_MO_WEIGH | (adds ? GFX_MO_ADD | (k->pipe.src == 5 ? GFX_MO_ALPHA : 0) : GFX_MO_ALPHA));
        k->lib.fs.pom = k->lib.fs.pom_shadow = 0;
        memset(&k->pipe, 0, sizeof k->pipe);
        k->pipe.blend = 1, k->pipe.src = 2 /* ONE */, k->pipe.dst = 2, k->pipe.op = 1 /* ADD */, k->pipe.write_mask = 15;
        k->color = (uint32_t)DXGI_FORMAT_R16G16_FLOAT, k->x8 = 0;
    }
    else
        k->pipe.over = 2;
}

/* the target an effect's pass 2 is drawn into (bind_targets, g_mfxout 2), in place of the layer's colour */
static D3D12_CPU_DESCRIPTOR_HANDLE mfx_wview(void) { return heap_cpu(&g_rtv, g_mfx.w.rtv); }

/* this frame's early models into the layer: all of them where their light is (pass 2, into g_mfx.w), then their colour (pass 1,
 * its target left bound: mfx_pass_key) */
static uint32_t mfx_replay(ID3D12GraphicsCommandList* l, D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv)
{
    uint32_t drawn = 0;
    D3D12_INDEX_BUFFER_VIEW bound_ib;
    memset(&bound_ib, 0, sizeof bound_ib);
    for (int pass = 2; pass >= 1; --pass)
    {
        const D3D12_CPU_DESCRIPTOR_HANDLE to = pass == 2 ? mfx_wview() : rtv;
        ID3D12GraphicsCommandList_OMSetRenderTargets(l, 1, &to, FALSE, &dsv);
        for (uint32_t i = 0; g_mfr.serial == g_serial && i < g_mfr.n; ++i)
        {
            Caster* cs = &g_mfr.c[i];
            if (cs->dead || !cs->n)
                continue;
            const uint32_t pieces = g_mfr.ninst[i] & 0xFFFFFF, islot = g_mfr.ninst[i] >> 24;
            PipeKey pk;
            memset(&pk, 0, sizeof pk);
            pk.lib = cs->lib;
            pk.lib.vs.inst = (uint8_t)(pieces ? islot : 0);
            pk.color = (uint32_t)g_mfx.t->dxfmt, pk.dsv = (uint32_t)g_mfx.d->dxfmt;
            pk.pipe = g_mfr.pipe[i], pk.depth = g_mfr.depth[i];
            mfx_pass_key(&pk, pass);
            pk.cull = (uint8_t)(cs->cull ? cs->cull : 1), pk.fill = 3;
            pk.topo = (uint8_t)(cs->topo == D3D_PRIMITIVE_TOPOLOGY_POINTLIST ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT
                : cs->topo == D3D_PRIMITIVE_TOPOLOGY_LINELIST || cs->topo == D3D_PRIMITIVE_TOPOLOGY_LINESTRIP
                ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE
                : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
            ID3D12PipelineState* ps = pipeline_for(&pk, cs->vs, cs->ps);
            if (!ps)
                continue; /* building: next frame */
            for (int t = 0; t < 8; ++t)
                if (cs->tex[t])
                    tex_state(cs->tex[t], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(l, ROOT_BIND, 16, cs->bind, 0);
            set_pso(ps);
            set_topology((D3D12_PRIMITIVE_TOPOLOGY)cs->topo);
            ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(l, ROOT_U, cs->ub);
            for (int j = 0; j <= GFX_NSTREAMS; ++j)
                if (cs->buf[j])
                    buf_state(cs->buf[j], BUF_READ);
            for (int st = 0; st < GFX_NSTREAMS; ++st)
            {
                const D3D12_GPU_VIRTUAL_ADDRESS va = pieces && st == (int)islot - 1 ? g_mfr.inst[i] : cs->vb[st];
                if (va)
                    ID3D12GraphicsCommandList_SetGraphicsRootShaderResourceView(l, ROOT_STREAM0 + st, va);
            }
            if (cs->ibv.BufferLocation)
            {
                if (memcmp(&cs->ibv, &bound_ib, sizeof bound_ib))
                    ID3D12GraphicsCommandList_IASetIndexBuffer(l, &cs->ibv), bound_ib = cs->ibv;
                ID3D12GraphicsCommandList_DrawIndexedInstanced(l, cs->n, pieces ? pieces : 1, 0, 0, 0);
            }
            else
                ID3D12GraphicsCommandList_DrawInstanced(l, cs->n, pieces ? pieces : 1, cs->vstart, 0);
            drawn += pass == 1;
        }
    }
    return drawn;
}

/* fx_zlate's inputs (gfx_d3d12.c zl_run, once the game has drawn its last effect): 4 the reflections' layer (its alpha each
 * pixel's weight) and 7 what the floors' rays met in the effects' layer; u->rtx (this pass's own) this frame's up times the
 * effects' strength, 0 with none. Two passes of fx_zlate's own shader make input 7 here, now every effect is in (each with a
 * copy of the uniforms): the coarse map, a texel for 8 x 8 of the layer's, 1 where any effect is (RT_FX_FUNCS_HLSL
 * mfx_coarse, u.rtx.w 1, by fx_zlate's pipeline: the scene's format, so no pipeline of its own), so the trace reads the layer
 * only where there is something; then the trace (mfx_half, u.rtx.w 2; its inputs 2 the scene's depth, as zl_run has it, 3 the
 * effects' colour, 4, 5 where the effects' light is, 6 its coarse map), at the layer's size and by a pipeline that writes
 * its alpha (g_fx.pso[FX_ZLATE]), which fx_zlate's doesn't */
static void mfx_late_in(int32_t* in, FxU* u)
{
    memset(u->rtx, 0, sizeof u->rtx);
    if (!mfx_wanted() || !g_mfx.t || g_mfx.t->srv < 0 || !g_mfx.w.res || g_mfx.w.srv < 0 || g_mfx.serial != g_serial || !g_mfx.n ||
        !g_fx.rl.res || g_fx.rl.srv < 0 || !g_zl.color || !g_fx.by_fmt[g_zl.fmt].zlate || !g_fx.pso[FX_ZLATE] || in[2] < 0)
        return;
    const uint32_t cw = (g_mfx.w.w + 7) / 8, ch = (g_mfx.w.h + 7) / 8;
    if (!fx_tex(&g_mfx.c, (DXGI_FORMAT)g_zl.color->dxfmt, cw, ch) ||
        !fx_tex(&g_mfx.r, DXGI_FORMAT_R16G16B16A16_FLOAT, g_mfx.w.w, g_mfx.w.h))
        return;
    fx_state(&g_mfx.w, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    fx_state(&g_mfx.c, D3D12_RESOURCE_STATE_RENDER_TARGET);
    {
        FxU cu = *u;
        cu.rtx[3] = 1.0f;
        const float cvp[4] = { 0, 0, (float)cw, (float)ch };
        const int32_t cin[6] = { -1, -1, -1, -1, -1, g_mfx.w.srv };
        fx_draw(heap_cpu(&g_rtv, g_mfx.c.rtv), cw, ch, g_fx.by_fmt[g_zl.fmt].zlate, cvp, &cu, cin, 6, 0, 0);
    }
    fx_state(&g_mfx.c, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    tex_state(g_mfx.t, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    fx_state(&g_fx.rl, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    {
        FxU hu = *u;
        memcpy(hu.rtx, g_mfx.up, sizeof hu.rtx);
        hu.rtx[3] = 2.0f;
        const int32_t hin[7] = { -1, -1, in[2], g_mfx.t->srv, g_fx.rl.srv, g_mfx.w.srv, g_mfx.c.srv };
        fx_pass(&g_mfx.r, FX_ZLATE, &hu, hin, 7, 0, 0);
    }
    in[4] = g_fx.rl.srv, in[7] = g_mfx.r.srv;
    memcpy(u->rtx, g_mfx.up, sizeof u->rtx);
}

static int mfx_targets(uint32_t w, uint32_t h, uint32_t depth_fmt)
{
    if (!g_mfx.t || g_mfx.t->w != w || g_mfx.t->h != h)
    {
        gfx_tex_destroy(g_mfx.t);
        g_mfx.t = gfx_tex_create(GFX_TEX_2D, 21 /* D3DFMT_A8R8G8B8 */, w, h, 1, GFX_USE_RT);
    }
    if (!g_mfx.d || g_mfx.d->w != w || g_mfx.d->h != h || g_mfx.d->fmt != depth_fmt)
    {
        gfx_tex_destroy(g_mfx.d);
        g_mfx.d = gfx_tex_create(GFX_TEX_2D, depth_fmt, w, h, 1, GFX_USE_DEPTH);
    }
    return g_mfx.t && g_mfx.d && g_mfx.t->srv >= 0 && g_mfx.d->srv >= 0 && fx_tex(&g_mfx.w, DXGI_FORMAT_R16G16_FLOAT, w, h);
}

/* After they're laid: this frame's layer begun - its colour and where its light is cleared to none, and the models drawn before
 * the scene ended drawn into it */
static void mfx_begin(GfxTex* color, const GfxScene* s)
{
    g_mfx.serial = 0;
    if (!mfx_wanted())
    {
        if (g_mfx.t)
            mfx_release();
        return;
    }
    const uint32_t w = (uint32_t)((float)color->w * MFX_SCALE + 0.5f), h = (uint32_t)((float)color->h * MFX_SCALE + 0.5f);
    const GfxTex* sd = color->depth_seen;
    if (!s || w < 16 || h < 16 || !mfx_targets(w, h, sd && sd->use == GFX_USE_DEPTH ? sd->fmt : F_D24S8))
        return;
    BATCH_SETTLE(); /* the zone's draws kept: their casters with them */
    const int part_was = gpu_part_cur();
    gpu_part(GP_SSR);
    ID3D12GraphicsCommandList* l = list();
    tex_state(g_mfx.t, D3D12_RESOURCE_STATE_RENDER_TARGET);
    tex_state(g_mfx.d, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    fx_state(&g_mfx.w, D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = target_view(g_mfx.t, 0, 0), dsv = target_view(g_mfx.d, 0, 0);
    static const float none[4] = { 0, 0, 0, 0 };
    ID3D12GraphicsCommandList_ClearRenderTargetView(l, rtv, none, 0, NULL);
    ID3D12GraphicsCommandList_ClearRenderTargetView(l, mfx_wview(), none, 0, NULL);
    D3D12_VIEWPORT v = { 0, 0, (float)w, (float)h, 0, 1 };
    D3D12_RECT sc = { 0, 0, (LONG)w, (LONG)h };
    ID3D12GraphicsCommandList_RSSetViewports(l, 1, &v);
    ID3D12GraphicsCommandList_RSSetScissorRects(l, 1, &sc);
    g_targets_bound = 0;
    drawn_forget();
    const uint32_t early = mfx_replay(l, rtv, dsv); /* the models drawn before the scene ended (the hike point's crystal) */
    g_targets_bound = 0; /* the game's next draw binds its own again */
    drawn_forget();
    gpu_part(part_was);
    g_mfx.sx = (float)w / (float)color->w, g_mfx.sy = (float)h / (float)color->h;
    if (g_serial % 1200 == 0) /* (the log's, every 20 s or so) */
    {
        fprintf(stderr, "[recomp] gfx: reflections' effects: %u models drawn before the scene ended (of %u kept), %u effects the frame before, "
            "%u times a draw too wide for them left out since the last\n", early, g_mfr.serial == g_serial ? g_mfr.n : 0, g_mfx.n, g_mfx_wide);
        g_mfx_wide = 0;
    }
    g_mfx.scene = color, g_mfx.serial = g_mfx.drawn = g_serial, g_mfx.n = early;
}

/* After a draw (gfx_draw): one of the game's effects that adds light into this frame's scene, drawn again into the layer. And an
 * effect's model blended over the world, SRCALPHA onto INVSRCALPHA, unlit, no depth written: a home point's crystal is one the
 * game draws after its scene's effects, and with the adding ones alone its glow and rings were in the reflection and the crystal
 * wasn't. Not the zone's own blended parts (lit, a decal's by its D3DRS_ZBIAS) nor VanaCore's water. And nothing wide
 * (GfxDraw.fx_wide, d3d8.c): the sky's domes and haze, whose reflection is the sky map's, and any sheet a ray can't meet whole;
 * one that lays cover is held to less than one that adds light, since its cover is what darkens the floor */
static int mfx_takes(const GfxDraw* d)
{
    /* (not the rain while refl_no_rain, on by default: its drops rose up through the floor's reflection, Josh 2026-11-28 - true, and
     * odd to look at) */
    if (!d->pipe.blend || d->pipe.op != 1 || (d->rain_fx && g_fxs.refl_no_rain != 0.0f))
        return 0;
    const int adds = d->pipe.dst == 2;
    if (!adds && !(d->pipe.src == 5 && d->pipe.dst == 6 && !d->vs.lighting && !d->fs.water && !d->zbias && !d->depth.zwrite))
        return 0;
    if (d->fx_wide > adds)
        return g_mfx_wide++, 0;
    return 1;
}

/* ... where its light is (into g_mfx.w: bind_targets, mfx_wview), then its colour (mfx_pass_key) */
static void mfx_emit(const GfxDraw* d)
{
    if (g_mfx.serial != g_serial || !g_mfx.t || g_rt != g_mfx.scene || g_rt_face || g_rt_level || d->vs.rhw || d->overlay ||
        d->screen_fx || !mfx_takes(d))
        return;
    GfxTex *rt = g_rt, *ds = g_ds, *seen = g_mfx.t->depth_seen;
    fx_state(&g_mfx.w, D3D12_RESOURCE_STATE_RENDER_TARGET); /* (an effect drawn after fx_zlate read it: into it all the same) */
    for (int pass = 2; pass >= 1; --pass)
    {
        g_rt = g_mfx.t, g_ds = g_mfx.d, g_targets_bound = 0, g_mfxout = pass;
        draw_encode(d);
        g_mfxout = 0, g_rt = rt, g_ds = ds, g_targets_bound = 0;
        drawn_forget(); /* (the viewport was the layer's) */
    }
    g_mfx.t->depth_seen = seen;
    g_mfx.n++;
}

/* A draw's viewport drawn again into the layer (viewport_for, g_mfxout): the scene's made the layer's size */
static void mfx_viewport(float* x, float* y, float* w, float* h)
{
    *x *= g_mfx.sx, *w *= g_mfx.sx, *y *= g_mfx.sy, *h *= g_mfx.sy;
}

/* fx_zlate's u.rtx for the effects (mfx_late_in): this frame's up in view space (the view's own, as rt_bind's: u->up is eased and
 * trails a camera that pitches), as long as the effects' strength, the floor the rays leave taken as level (the reflections keep to
 * floors that face up) */
static void mfx_refl_in(int ssr, int32_t* refl_in, int* refl_n, const FxU* u, const GfxScene* s)
{
    (void)refl_in;
    (void)refl_n;
    (void)u;
    const float st = ssr && mfx_wanted() ? fminf(g_fxs.refl_rt_fx, 1.0f) : 0.0f;
    const float sign = s->view[5] < 0.0f ? -1.0f : 1.0f;
    const float up[3] = { s->view[4] * sign, s->view[5] * sign, s->view[6] * sign };
    const float l = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    for (int k = 0; k < 3; ++k)
        g_mfx.up[k] = l > 1e-6f ? up[k] / l * st : 0.0f;
    g_mfx.up[3] = 0.0f;
}

/* the pipeline an effect is drawn again with (pipeline, g_mfxout: the pass) */
static void mfx_key(PipeKey* k, const GfxDraw* d)
{
    (void)d;
    mfx_pass_key(k, g_mfxout);
}
