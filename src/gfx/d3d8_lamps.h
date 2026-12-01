/* The zone's own light sources found among the game's draws, for VanaCore's lamp lights ([graphics.effects] elight_lamp:
 * gfx_shared.h gfx_lamp_light_add, lit by the back end's fx_elc), and where an effect's draw is in the world (effect_world),
 * which the characters' effects are found by too (d3d8.c character_effect).
 * d3d8.c includes this before character_effect, after g_dev, g_scene, obj and surface_gpu, whose names it uses. It is no file of
 * its own. */
#pragma once

/* Where an effect's draw is in the world: the middle of its vertices (up to 32 of them, spread over the draw) through its world
 * and view matrices, then back out of the scene's view - an effect drawn round the camera, as FFXI draws its effects, has an
 * identity view and its world matrix places it in view space (-z ahead of the camera, -y below it). `radius`, when asked: how
 * far the farthest of those vertices is from that middle, in the world. 0: not known (no vertices to read and no place of its
 * own, or no scene's view yet). */
static int effect_world(const GfxDraw* d, uint32_t nverts, float p[3], float* radius)
{
    const float* W = g_dev.cur.xf[24];
    const float* V = g_dev.cur.xf[2];
    float m[3] = { 0.0f, 0.0f, 0.0f }, r2 = 0.0f;
    const GfxElem* e = &d->vs.el[GFX_R_POSITION];
    const uint32_t st = e->stream;
    const uint32_t stride = e->used && st < GFX_NSTREAMS ? (uint32_t)d->u.stride[st] : 0;
    if (nverts && stride >= 12 && d->cpu[st] && d->cpu_size[st] >= (nverts - 1) * stride + 12u)
    {
        const uint8_t* p0 = (const uint8_t*)d->cpu[st] + d->u.offset[GFX_R_POSITION];
        const uint32_t step = nverts > 32 ? nverts / 32 : 1;
        uint32_t n = 0;
        for (uint32_t i = 0; i < nverts; i += step, ++n)
        {
            float v[3];
            memcpy(v, p0 + (size_t)i * stride, 12);
            m[0] += v[0], m[1] += v[1], m[2] += v[2];
        }
        m[0] /= (float)n, m[1] /= (float)n, m[2] /= (float)n;
        if (radius)
            for (uint32_t i = 0; i < nverts; i += step)
            {
                float v[3];
                memcpy(v, p0 + (size_t)i * stride, 12);
                const float dx = v[0] - m[0], dy = v[1] - m[1], dz = v[2] - m[2];
                r2 = fmaxf(r2, dx * dx + dy * dy + dz * dz);
            }
    }
    else if (radius || (W[12] == 0.0f && W[13] == 0.0f && W[14] == 0.0f))
        return 0; /* (a size is asked of vertices that can't be read: not known) */
    float q[3], pv[3];
    const float* S = g_scene.s.view;
    if (S[15] == 0.0f)
        return 0;
    for (int j = 0; j < 3; ++j)
        q[j] = m[0] * W[j] + m[1] * W[4 + j] + m[2] * W[8 + j] + W[12 + j];
    for (int j = 0; j < 3; ++j)
        pv[j] = q[0] * V[j] + q[1] * V[4 + j] + q[2] * V[8 + j] + V[12 + j];
    for (int j = 0; j < 3; ++j)
        p[j] = (pv[0] - S[12]) * S[j * 4] + (pv[1] - S[13]) * S[j * 4 + 1] + (pv[2] - S[14]) * S[j * 4 + 2];
    if (radius) /* (the world matrix's scale: its first row's length; the view's is 1) */
        *radius = sqrtf(r2 * (W[0] * W[0] + W[1] * W[1] + W[2] * W[2]));
    return 1;
}

/* A lamp is at most this far across its middle, in world units: a torch's flame and its halo are 1 to 3; a zone's light shaft,
 * a haze sheet or a portal's column are many times that, and are no point a light can stand at */
#define LAMP_MAX_RADIUS 3.5f
/* ... and no farther from the camera than this: past it a lamp's reach is a few pixels */
#define LAMP_MAX_FAR 90.0f

/* One of the zone's own light sources: an additive draw into the world's scene once its opaque world is drawn (the game's
 * effects: flames, halos, glows), with a depth test (in the world, not the interface), that is on no character (el_lantern 3: a
 * spell's, which is a spell light), isn't one the light from the effects is told to dim (2: a portal pool's ring), isn't fixed
 * to the screen, rain, or wider than a lamp. (gfx_lamp_light_add takes
 * only one at a place the zone itself has an effect at: gfx_shared.h.) Each is handed to the lamp lights with how far it is from the camera. Called
 * from the draw's preparation after its flags are set (d3d8.c draw_prepare: scene_note, rain_fx). */
static void lamp_note(const GfxDraw* d, uint32_t nverts)
{
    if (d->vs.rhw || !d->pipe.blend || d->pipe.dst != 2 || d->pipe.op != 1 || !d->depth.zenable)
        return;
    if (d->el_lantern >= 2 || d->screen_fx || d->rain_fx || d->sky_obj || !g_scene.done || !g_scene.rt)
        return;
    uint32_t face, level;
    const Obj* rt = obj(g_dev.rt);
    if (!rt || surface_gpu(rt, &face, &level) != g_scene.rt)
        return;
    float p[3], r = 0.0f;
    if (!effect_world(d, nverts, p, &r) || !(r > 0.0f) || r > LAMP_MAX_RADIUS)
        return;
    /* the camera in the world: the scene's view's inverse of the origin */
    const float* S = g_scene.s.view;
    float far2 = 0.0f;
    for (int j = 0; j < 3; ++j)
    {
        const float cam = -(S[12] * S[j * 4] + S[13] * S[j * 4 + 1] + S[14] * S[j * 4 + 2]);
        far2 += (p[j] - cam) * (p[j] - cam);
    }
    if (far2 > LAMP_MAX_FAR * LAMP_MAX_FAR)
        return;
    gfx_lamp_light_add(p, far2);
}
