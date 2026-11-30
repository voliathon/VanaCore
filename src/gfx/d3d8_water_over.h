/* d3d8_water_over.h: an include unit of d3d8_water.h (in its scope: water_frames, water_extent, WaterBake, bake_find, bake_row,
 * g_bake, g_bake_v). A water's real surface over a bed of flat tiles: Northern San d'Oria's cathedral moat is a bed of untextured
 * tiles (which water_tile_shape takes for the water) with three sheets 6 yalms over it, the surface - unlit, untextured, blended,
 * unfogged and writing depth, so neither a water model's nor a sheet's (water_sheet) nor a layer's (water_layer asks for fog).
 * The bed was VanaCore's water, and a sheet drawn before the scene's end hid it by its depth: the pass's water came and went as
 * the camera moved away and the particle that ends the scene was no longer drawn (2026-11-30). So such a sheet is baked into
 * the ground's water (it doesn't move), drawn by the pass whenever the game draws it, the game's own left out; the bed is the
 * game's (water_bed). */

#define OVER_LEAST 1.0f /* a surface lies this far over its bed or more (nearer, a layer of the tile's own water), */
#define OVER_MOST 16.0f /* ... and this far at most */
#define OVER_SEED 3     /* WaterBake.seed of a baked surface */
#define OVER_BEDS 256
static float g_water_beds[OVER_BEDS][5]; /* this frame's tiles by their shape: x and z from and to, the height (water_bed) */

/* a surface's box (lo, hi) over a bed's (r: x0, z0, x1, z1, y): the bed's middle within it, OVER_LEAST to OVER_MOST under it
 * (the world's y points down) */
static int over_bed(const float lo[3], const float hi[3], const float r[5])
{
    const float mx = (r[0] + r[2]) * 0.5f, mz = (r[1] + r[3]) * 0.5f, up = r[4] - (lo[1] + hi[1]) * 0.5f;
    return mx >= lo[0] && mx <= hi[0] && mz >= lo[2] && mz <= hi[2] && up >= OVER_LEAST && up <= OVER_MOST;
}

/* a tile (its extent lo, hi), noted for the sheets over it: 1 when a baked one is, the tile its bed, the game's own */
static int water_bed(const float lo[3], const float hi[3])
{
    const float r[5] = { lo[0], lo[2], hi[0], hi[2], (lo[1] + hi[1]) * 0.5f };
    if (g_water_mode != 1 || g_water_set.detect != 2)
        return 0;
    if (g_water_nbeds < OVER_BEDS)
        memcpy(g_water_beds[g_water_nbeds++], r, sizeof r);
    for (uint32_t i = 0; i < g_bake_wet_n; ++i)
    {
        const WaterBake* b = &g_bake[g_bake_wet[i]];
        if (b->n && b->seed == OVER_SEED && over_bed(b->lo, b->hi, r))
            return 1;
    }
    return 0;
}

/* a fixed-function mesh of the zone's that the CPU has, in a static buffer */
static int over_mesh(const GfxDraw* d, uint32_t prim, uint32_t count, uint32_t up_data)
{
    const State* s = &g_dev.cur;
    const GfxElem* e = &d->vs.el[GFX_R_POSITION];
    if (up_data || s->vs != 0x152 || d->vs.rhw || d->vs.prog || d->fs.prog || count > 8192 ||
        (prim != GFX_TRIANGLELIST && prim != GFX_TRIANGLESTRIP) || !e->used || e->type != GFX_FLOAT3 || e->stream >= GFX_NSTREAMS ||
        !d->cpu[e->stream] || (d->indices && d->index_size != 2 && d->index_size != 4))
        return 0;
    const Obj* vb = obj(s->stream[e->stream]);
    return vb && !(vb->usage & USAGE_DYNAMIC);
}

/* a draw as the surface's are drawn, whatever lies under it: unlit, unfogged, untextured, blended over, writing depth */
static int over_draw(const GfxDraw* d)
{
    return g_water_set.pass && !d->vs.lighting && !d->fs.fog && !d->vs.fog_vertex && d->pipe.blend && d->pipe.src == 5 &&
           d->pipe.dst == 6 && d->depth.zenable && d->depth.zwrite && !obj(g_dev.cur.tex[0]);
}

/* the sheet's triangles in the world into the pool, the bed deep under each */
static void over_build(WaterBake* b, const GfxDraw* d, uint32_t nverts, const float* W, float deep)
{
    const GfxElem* e = &d->vs.el[GFX_R_POSITION];
    const uint32_t corners = b->count * 3, need = g_bake_nv + corners;
    if (need * BAKE_STRIDE > BAKE_MOST)
        return;
    if (need > g_bake_cap)
    {
        float* v = (float*)realloc(g_bake_v, (size_t)need * BAKE_STRIDE * sizeof(float));
        if (!v)
            return;
        g_bake_v = v, g_bake_cap = need;
    }
    for (uint32_t i = 0; i < corners; ++i)
    {
        const int32_t row = bake_row(d, b->prim == GFX_TRIANGLELIST ? i : i / 3 + i % 3);
        float v[3];
        if (row < 0 || (uint32_t)row >= nverts)
            return;
        memcpy(v, (const uint8_t*)d->cpu[e->stream] + (size_t)row * g_dev.cur.stride[e->stream] + d->u.offset[GFX_R_POSITION], 12);
        float* w = &g_bake_v[(size_t)(g_bake_nv + i) * BAKE_STRIDE];
        for (int j = 0; j < 3; ++j)
            w[j] = v[0] * W[j] + v[1] * W[4 + j] + v[2] * W[8 + j] + W[12 + j];
        w[3] = deep;
    }
    b->at = g_bake_nv, b->n = corners;
    g_bake_nv = need, g_bake_dirty = 1;
    bake_wet(b);
}

/* how far under the sheet (lo, hi) its bed lies; 0: not level, small, or no bed of this frame's tiles under it */
static float over_depth(const float lo[3], const float hi[3])
{
    if (hi[1] - lo[1] > 0.2f || hi[0] - lo[0] < 16.0f || hi[2] - lo[2] < 16.0f)
        return 0.0f;
    for (uint32_t i = 0; i < g_water_nbeds; ++i)
        if (over_bed(lo, hi, g_water_beds[i]))
            return g_water_beds[i][4] - (lo[1] + hi[1]) * 0.5f;
    return 0.0f;
}

/* a mesh baked already, by its mesh alone: for a draw whose place can't be told (water_frames: no scene's view this frame) */
static int over_known(uintptr_t key, uint32_t count, uint32_t prim)
{
    for (uint32_t i = 0; i < g_bake_wet_n; ++i)
    {
        const WaterBake* b = &g_bake[g_bake_wet[i]];
        if (b->n && b->seed == OVER_SEED && b->key == key && b->count == count && b->prim == prim)
            return 1;
    }
    return 0;
}

/* a surface seen at its place the first time: its entry, not baked yet */
static void over_note(uintptr_t key, uint32_t count, uint32_t prim, const float* t, const float lo[3], const float hi[3])
{
    if (g_bake_n >= BAKE_ENTRIES)
        return;
    bake_index(g_bake_n, key, count, prim);
    WaterBake* b = &g_bake[g_bake_n++];
    memset(b, 0, sizeof *b);
    b->key = key, b->count = count, b->prim = prim, b->gen = g_sea.gen, b->seed = OVER_SEED, b->seen = g_scene.frame;
    memcpy(b->lo, lo, sizeof b->lo), memcpy(b->hi, hi, sizeof b->hi), memcpy(b->t, t, sizeof b->t);
}

/* From water_draw_other: 1 for a surface over a bed, baked: the game's left out (the pass draws it). Baked the second frame it's
 * seen at one place, so one placed by a view that isn't its frame's is never kept */
static int water_over(const GfxDraw* d, uint32_t prim, uint32_t count, uint32_t nverts, uint32_t up_data)
{
    float W[16], lo[3], hi[3];
    if (!over_draw(d) || !over_mesh(d, prim, count, up_data))
        return 0;
    const uintptr_t key = (uintptr_t)d->cpu[d->vs.el[GFX_R_POSITION].stream] ^ ((uintptr_t)d->indices << 1);
    water_frames(W);
    if (g_water_folded < 0)
        return over_known(key, count, prim);
    WaterBake* b = bake_find(key, count, prim, &W[12]);
    /* (bake_find past BAKE_PLACES gives another place's) */
    if (b && (b->seed != OVER_SEED || fabsf(b->t[0] - W[12]) + fabsf(b->t[1] - W[13]) + fabsf(b->t[2] - W[14]) > 1.0f))
        return 0;
    if (b && (b->wet || b->seen == g_scene.frame))
        return b->n != 0;
    if (!water_extent(d, nverts, W, lo, hi))
        return 0;
    const float deep = over_depth(lo, hi);
    if (!(deep > 0.0f))
        return 0;
    if (!b)
    {
        over_note(key, count, prim, &W[12], lo, hi);
        return 0;
    }
    over_build(b, d, nverts, W, deep);
    if (g_water_set.log)
        rt_log("[recomp] water: a surface %.1f over its bed: %u triangles, x %.0f..%.0f z %.0f..%.0f at %.2f\n", deep, b->n / 3, lo[0],
            hi[0], lo[2], hi[2], lo[1]);
    return b->n != 0;
}
