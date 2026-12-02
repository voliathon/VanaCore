/* gfx_shared.h: what both back ends' scene effects do the same way. */
#define COBJMACROS
#include "gfx_shared.h"

#include <windows.h>
#include <dxgi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void gfx_player_light(const GfxScene* s, float strength, float radius, float warm, float day, float plight[4], float plight2[4])
{
    memset(plight, 0, 4 * sizeof(float));
    memset(plight2, 0, 4 * sizeof(float));
    const float on = fminf(fmaxf(strength, 0.0f), 2.0f), n = fminf(fmaxf(s->night, 0.0f), 1.0f), k = on * n;
    /* by day (and indoors) a lamp adds nothing a reader sees on ground the sun already lights: there the pool shows by what is
     * round it going darker, up to 0.9 of its light off at 1, less as the night comes in. Day is the clock's (night_clock), not
     * Night's: with Night off at night the world was darkened round the player as by day (2026-11-05, the grass dropped by half
     * when Night was switched off at 03:12); now there's neither the lamp nor the darkening */
    const float nc = fminf(fmaxf(s->night_clock, 0.0f), 1.0f);
    const float dim = on > 0.0f ? 0.9f * fminf(fmaxf(day, 0.0f), 1.0f) * (1.0f - nc) : 0.0f;
    if (!(k > 0.0f || dim > 0.0f) || s->focus[3] == 0.0f)
        return;
    const float* v = s->view;
    const float* f = s->focus;
    for (int i = 0; i < 3; ++i)
        plight[i] = f[0] * v[i] + f[1] * v[4 + i] + f[2] * v[8 + i] + v[12 + i];
    const float r = fminf(fmaxf(radius, 2.0f), 30.0f), w = fminf(fmaxf(warm, 0.0f), 1.0f);
    plight[3] = r;
    /* 2.5 at 1: about the light the night took away (d3d8_night.h: the ambient to a quarter, the moon's to two thirds) given
     * back under the lamp; warm leans it to a torch's orange */
    const float gain = 2.5f * k, tint[3] = { 1.0f, 1.0f - 0.22f * w, 1.0f - 0.48f * w };
    for (int i = 0; i < 3; ++i)
        plight2[i] = gain * tint[i];
    plight2[3] = dim;
}

/* The spell lights (gfx_shared.h): the places a spell or an ability is being drawn at, gathered from its draws. A place
 * lives while its draws keep coming: `seen` counts this frame's, `in` eases to 1 while any came and to 0 once they stop
 * - a spell's particles are drawn in bursts, and a light that followed them exactly flickered. `at` is the average of the
 * frame's draws, so one effect's many sprites give one light in the middle of them, not four at its edges. */
static struct
{
    float at[3];  /* where it is in the world */
    float sum[3]; /* ... this frame's draws added up, for the average */
    float in;     /* how far it is faded in, 0..1 */
    unsigned seen; /* this frame's draws */
    int live;
} g_slight[GFX_SPELL_LIGHTS];
static uint64_t g_slight_ns; /* when gfx_spell_lights last eased them */
static int g_slight_want;    /* the back end is reading them (gfx_spell_lights_want) */

void gfx_spell_lights_forget(void)
{
    memset(g_slight, 0, sizeof g_slight);
    g_slight_ns = 0;
}

void gfx_spell_lights_want(int on)
{
    if (!on && g_slight_want)
        gfx_spell_lights_forget(); /* nothing will read them, so nothing would clear what the draws keep adding */
    g_slight_want = on != 0;
}

void gfx_spell_light_add(const float p[3])
{
    if (!g_slight_want)
        return;
    /* the place it belongs to: the nearest within SPELL_LIGHT_MERGE of it */
    int at = -1;
    float best = SPELL_LIGHT_MERGE * SPELL_LIGHT_MERGE;
    for (int i = 0; i < GFX_SPELL_LIGHTS; ++i)
    {
        if (!g_slight[i].live)
            continue;
        const float dx = p[0] - g_slight[i].at[0], dy = p[1] - g_slight[i].at[1], dz = p[2] - g_slight[i].at[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best)
            best = d2, at = i;
    }
    /* ... else a place of its own: a free one, else the faintest of those no draw has reached this frame (a light on its
     * way out gives way to one being cast now; four being cast at once keep theirs) */
    if (at < 0)
    {
        float faintest = 1e30f;
        for (int i = 0; i < GFX_SPELL_LIGHTS; ++i)
        {
            if (g_slight[i].seen)
                continue;
            const float k = g_slight[i].live ? g_slight[i].in : -1.0f;
            if (k < faintest)
                faintest = k, at = i;
        }
        if (at < 0)
            return;
        g_slight[at].live = 1, g_slight[at].in = 0.0f, g_slight[at].seen = 0;
        g_slight[at].sum[0] = g_slight[at].sum[1] = g_slight[at].sum[2] = 0.0f;
        memcpy(g_slight[at].at, p, 3 * sizeof(float));
    }
    for (int j = 0; j < 3; ++j)
        g_slight[at].sum[j] += p[j];
    ++g_slight[at].seen;
}

unsigned gfx_spell_lights(float out[GFX_SPELL_LIGHTS][4])
{
    /* in over a tenth of a second, out over a third: a cast ends on a frame, but a light that went with it popped */
    const uint64_t now = gfx_now_ns();
    const float dt = g_slight_ns && now > g_slight_ns ? fminf((float)((double)(now - g_slight_ns) * 1e-9), 0.1f) : 0.0f;
    g_slight_ns = now;
    unsigned n = 0;
    memset(out, 0, GFX_SPELL_LIGHTS * 4 * sizeof(float));
    for (int i = 0; i < GFX_SPELL_LIGHTS; ++i)
    {
        if (!g_slight[i].live)
            continue;
        if (g_slight[i].seen)
        {
            for (int j = 0; j < 3; ++j)
                g_slight[i].at[j] = g_slight[i].sum[j] / (float)g_slight[i].seen;
            g_slight[i].in = fminf(g_slight[i].in + dt * 10.0f, 1.0f);
        }
        else
            g_slight[i].in -= dt * 3.0f;
        g_slight[i].sum[0] = g_slight[i].sum[1] = g_slight[i].sum[2] = 0.0f;
        g_slight[i].seen = 0;
        if (!(g_slight[i].in > 0.0f))
        {
            g_slight[i].live = 0, g_slight[i].in = 0.0f;
            continue;
        }
        /* in its own slot, not packed: the colour the GPU keeps for a light (fx_els) is kept by slot, and a light that
         * shifted down a place as an earlier one went out would take the colour of the one that left */
        memcpy(out[i], g_slight[i].at, 3 * sizeof(float));
        out[i][3] = g_slight[i].in;
        ++n;
    }
    return n;
}

/* The characters a lamp's light can be blocked by (gfx_shared.h) */
static float g_lamp_chars[256][4];
static unsigned g_lamp_nchars;

/* The zone's own lights and its other effects' places (gfx_shared.h) */
#define ZONE_LIGHTS_MOST 512
#define ZONE_PLACES_MOST 2048
static float g_zone_lights[ZONE_LIGHTS_MOST][8];
static float g_zone_places[ZONE_PLACES_MOST][3];
static unsigned g_zone_nlights, g_zone_nplaces;

void gfx_zone_lights_set(const float* lights, unsigned count, const float* places, unsigned nplaces)
{
    g_zone_nlights = lights ? (count < ZONE_LIGHTS_MOST ? count : ZONE_LIGHTS_MOST) : 0;
    g_zone_nplaces = places ? (nplaces < ZONE_PLACES_MOST ? nplaces : ZONE_PLACES_MOST) : 0;
    if (g_zone_nlights)
        memcpy(g_zone_lights, lights, g_zone_nlights * sizeof g_zone_lights[0]);
    if (g_zone_nplaces)
        memcpy(g_zone_places, places, g_zone_nplaces * sizeof g_zone_places[0]);
}

unsigned gfx_zone_lights_pick(float at[GFX_ZONE_LIGHTS][4], float color[GFX_ZONE_LIGHTS][4], const float cam[3], float reach)
{
    /* the nearest the camera, and one more for the fade */
    unsigned which[GFX_ZONE_LIGHTS + 1], n = 0;
    float key[GFX_ZONE_LIGHTS + 1];
    memset(at, 0, GFX_ZONE_LIGHTS * 4 * sizeof(float));
    memset(color, 0, GFX_ZONE_LIGHTS * 4 * sizeof(float));
    for (unsigned i = 0; i < g_zone_nlights; ++i)
    {
        const float* l = g_zone_lights[i];
        if (!(l[7] > 0.0f))
            continue;
        const float dx = l[0] - cam[0], dy = l[1] - cam[1], dz = l[2] - cam[2];
        const float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (d > 150.0f)
            continue;
        if (n == GFX_ZONE_LIGHTS + 1 && d >= key[GFX_ZONE_LIGHTS])
            continue;
        unsigned k = n < GFX_ZONE_LIGHTS + 1 ? n++ : GFX_ZONE_LIGHTS;
        while (k > 0 && key[k - 1] > d)
            key[k] = key[k - 1], which[k] = which[k - 1], --k;
        key[k] = d, which[k] = i;
    }
    const float edge = n > GFX_ZONE_LIGHTS ? key[GFX_ZONE_LIGHTS] : 150.0f;
    const unsigned lit = n < GFX_ZONE_LIGHTS ? n : GFX_ZONE_LIGHTS;
    for (unsigned k = 0; k < lit; ++k)
    {
        const float* l = g_zone_lights[which[k]];
        memcpy(at[k], l, 3 * sizeof(float));
        at[k][3] = fminf(l[7], 2.0f) * fminf(fmaxf((edge - key[k]) / (0.2f * edge + 1e-3f), 0.0f), 1.0f);
        memcpy(color[k], &l[4], 3 * sizeof(float));
        color[k][3] = fminf(reach * fminf(fmaxf(l[3] * 0.1f, 0.3f), 2.0f), 60.0f);
    }
    return lit;
}

/* Whether a flame drawn at p is one of the zone's own effects' (2.5 units across the ground, 4 up or down: its sprites rise) and has
 * none of the zone's lights by it (within 5) */
static int zone_flame(const float p[3])
{
    for (unsigned i = 0; i < g_zone_nlights; ++i)
    {
        const float* l = g_zone_lights[i];
        const float dx = p[0] - l[0], dy = p[1] - l[1], dz = p[2] - l[2];
        if (dx * dx + dy * dy + dz * dz < 25.0f)
            return 0;
    }
    for (unsigned i = 0; i < g_zone_nplaces; ++i)
    {
        const float* a = g_zone_places[i];
        const float dx = p[0] - a[0], dz = p[2] - a[2];
        if (dx * dx + dz * dz < 2.5f * 2.5f && fabsf(p[1] - a[1]) < 4.0f)
            return 1;
    }
    return 0;
}

/* The lamp lights of the second kind (gfx_shared.h): as the spell lights above, for the zone's own flames, and kept once found.
 * `far2` how far from the camera (squared), `born` the place was taken since the last gfx_lamp_lights, `drawn` the seconds it
 * has been drawn in all (a second: kept), `missed` the seconds a kept one has gone undrawn where the game would draw it. */
static struct
{
    float at[3], sum[3], in, far2, drawn, missed;
    unsigned seen;
    int live, born;
} g_lamp[GFX_LAMP_LIGHTS];
static uint64_t g_lamp_ns;
static int g_lamp_want;
static float g_lamp_cam[3];
static int g_lamp_cam_known;

void gfx_lamp_lights_forget(void)
{
    memset(g_lamp, 0, sizeof g_lamp);
    g_lamp_ns = 0, g_lamp_cam_known = 0;
}

void gfx_lamp_lights_want(int on)
{
    if (!on && g_lamp_want)
        gfx_lamp_lights_forget();
    g_lamp_want = on != 0;
}

int gfx_zone_lights_lit(void)
{
    return g_lamp_want && g_zone_nlights;
}

void gfx_lamp_light_add(const float p[3], float far2)
{
    if (!g_lamp_want)
        return;
    int at = -1;
    float best = LAMP_LIGHT_MERGE * LAMP_LIGHT_MERGE;
    for (int i = 0; i < GFX_LAMP_LIGHTS; ++i)
    {
        if (!g_lamp[i].live)
            continue;
        const float dx = p[0] - g_lamp[i].at[0], dy = p[1] - g_lamp[i].at[1], dz = p[2] - g_lamp[i].at[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best)
            best = d2, at = i;
    }
    if (at < 0)
    {
        /* a place of its own: a free one; else the farthest from the camera of those no draw has reached this frame, if this
         * one is well nearer (half as far, squared: two lamps as far as each other don't take turns) */
        float farthest = 0.0f;
        int far_at = -1;
        for (int i = 0; i < GFX_LAMP_LIGHTS && at < 0; ++i)
        {
            if (!g_lamp[i].live)
                at = i;
            else if (!g_lamp[i].seen && g_lamp[i].far2 > farthest)
                farthest = g_lamp[i].far2, far_at = i;
        }
        if (at < 0 && far_at >= 0 && far2 < 0.5f * farthest)
            at = far_at;
        if (at < 0 || !zone_flame(p))
            return;
        memset(&g_lamp[at], 0, sizeof g_lamp[at]);
        g_lamp[at].live = 1, g_lamp[at].born = 1;
        memcpy(g_lamp[at].at, p, 3 * sizeof(float));
    }
    for (int j = 0; j < 3; ++j)
        g_lamp[at].sum[j] += p[j];
    g_lamp[at].far2 = far2;
    ++g_lamp[at].seen;
}

unsigned gfx_lamp_lights(float out[GFX_LAMP_LIGHTS][4], const float cam[3], const float ahead[3])
{
    /* in over a quarter of a second, out over half of one; its place follows its draws' middle at 6 a second, so a flame's
     * sprites coming and going don't shake the light and the shadows it casts */
    const uint64_t now = gfx_now_ns();
    const float dt = g_lamp_ns && now > g_lamp_ns ? fminf((float)((double)(now - g_lamp_ns) * 1e-9), 0.1f) : 0.0f;
    g_lamp_ns = now;
    /* the camera somewhere else all at once (60 units in a frame: another zone, a teleport): none of them is here */
    if (g_lamp_cam_known)
    {
        const float dx = cam[0] - g_lamp_cam[0], dy = cam[1] - g_lamp_cam[1], dz = cam[2] - g_lamp_cam[2];
        if (dx * dx + dy * dy + dz * dz > 60.0f * 60.0f)
            memset(g_lamp, 0, sizeof g_lamp);
    }
    memcpy(g_lamp_cam, cam, sizeof g_lamp_cam), g_lamp_cam_known = 1;
    unsigned n = 0;
    memset(out, 0, GFX_LAMP_LIGHTS * 4 * sizeof(float));
    for (int i = 0; i < GFX_LAMP_LIGHTS; ++i)
    {
        if (!g_lamp[i].live)
            continue;
        const float dx = g_lamp[i].at[0] - cam[0], dy = g_lamp[i].at[1] - cam[1], dz = g_lamp[i].at[2] - cam[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (g_lamp[i].seen)
        {
            const float k = fminf(dt * 6.0f, 1.0f);
            for (int j = 0; j < 3; ++j)
                g_lamp[i].at[j] += (g_lamp[i].sum[j] / (float)g_lamp[i].seen - g_lamp[i].at[j]) * k;
            g_lamp[i].drawn += dt, g_lamp[i].missed = 0.0f;
            g_lamp[i].in = fminf(g_lamp[i].in + dt * 4.0f, 1.0f);
        }
        else
        {
            g_lamp[i].far2 = d2;
            /* kept (drawn a second in all): lit on, unless it is where the game would draw it - within 20 units
             * and within 25 degrees of straight ahead - and has not been for 10 seconds: put out */
            int keep = g_lamp[i].drawn >= 1.0f;
            if (keep && d2 < 20.0f * 20.0f && dx * ahead[0] + dy * ahead[1] + dz * ahead[2] > 0.9f * sqrtf(d2))
            {
                g_lamp[i].missed += dt;
                keep = g_lamp[i].missed < 10.0f;
                if (!keep)
                    g_lamp[i].drawn = 0.0f;
            }
            if (!keep)
                g_lamp[i].in -= dt * 2.0f;
        }
        g_lamp[i].sum[0] = g_lamp[i].sum[1] = g_lamp[i].sum[2] = 0.0f;
        g_lamp[i].seen = 0;
        if (g_lamp[i].born)
        {
            g_lamp[i].born = 0, g_lamp[i].in = 0.0f; /* out once at 0: the slot's last lamp's colour is let go (fx_els) */
            continue;
        }
        if (!(g_lamp[i].in > 0.0f))
        {
            g_lamp[i].live = 0, g_lamp[i].in = 0.0f;
            continue;
        }
        memcpy(out[i], g_lamp[i].at, 3 * sizeof(float));
        out[i][3] = g_lamp[i].in;
        ++n;
    }
    return n;
}

void gfx_lamp_chars_set(const float* xyzr, unsigned count)
{
    unsigned n = 0;
    for (unsigned i = 0; i < count && n < 256; ++i)
        if (xyzr[i * 4 + 3] >= 0.0f) /* (under 0: a fixture) */
            memcpy(g_lamp_chars[n++], &xyzr[i * 4], 4 * sizeof(float));
    g_lamp_nchars = n;
}

unsigned gfx_lamp_chars(const float cam[3], float out[GFX_LAMP_CANDIDATES][4])
{
    float far2[GFX_LAMP_CANDIDATES];
    unsigned n = 0;
    memset(out, 0, GFX_LAMP_CANDIDATES * 4 * sizeof(float));
    for (unsigned i = 0; i < g_lamp_nchars; ++i)
    {
        const float* c = g_lamp_chars[i];
        const float dx = c[0] - cam[0], dy = c[1] - cam[1], dz = c[2] - cam[2], d2 = dx * dx + dy * dy + dz * dz;
        unsigned at = n;
        if (n == GFX_LAMP_CANDIDATES) /* full: in the farthest's place, if nearer than it */
        {
            at = 0;
            for (unsigned k = 1; k < n; ++k)
                if (far2[k] > far2[at])
                    at = k;
            if (!(d2 < far2[at]))
                continue;
        }
        else
            ++n;
        far2[at] = d2;
        memcpy(out[at], c, 3 * sizeof(float));
        /* a body's radius: a player's about a third of a unit; a bigger hitbox, a wider body */
        out[at][3] = fminf(fmaxf(0.3f + 0.15f * c[3], 0.3f), 2.5f);
    }
    return n;
}

void gfx_grass_lines(float strength, float width, float depth, float fade, float vh, const float toon[4], const float toon2[4],
    float toon4[4])
{
    memset(toon4, 0, 4 * sizeof(float));
    if (!(strength > 0.0f))
        return;
    const float lw = width * vh / 1080.0f;
    toon4[0] = fminf(strength, 1.0f);
    toon4[1] = width > 0.0f ? fmaxf(lw, 1.0f) : toon[1];
    toon4[2] = depth > 0.0f ? fmaxf(depth, 1e-3f) : toon[2];
    toon4[3] = fade > 0.0f ? fade : toon2[0];
}

static float g_pool[16]; /* gfx_player_pool's; g_pool[3] (the radius) 0: none this frame */
static float g_hfog[16]; /* gfx_height_fog's; g_hfog[3] (the density) 0: none this frame */

void gfx_player_pool_keep(const float plight[4], const float plight2[4], const float up[3])
{
    memset(g_pool, 0, sizeof g_pool);
    if (plight[3] <= 0.0f)
        return;
    memcpy(g_pool, plight, 4 * sizeof(float));
    memcpy(g_pool + 4, plight2, 4 * sizeof(float));
    memcpy(g_pool + 8, up, 3 * sizeof(float));
}

void gfx_player_pool_forget(void) { g_pool[3] = 0.0f, g_hfog[3] = 0.0f; }

void gfx_height_fog_keep(const float fogc[4], const float fogp[4], const float up[3], const float sun[4], const float suncol[3])
{
    memset(g_hfog, 0, sizeof g_hfog);
    if (!(fogc[3] > 0.0f))
        return;
    const float glow = sun[3] * fogp[2];
    memcpy(g_hfog, fogc, 4 * sizeof(float));
    g_hfog[4] = fogp[0], g_hfog[5] = fogp[1], g_hfog[6] = fogp[3], g_hfog[7] = suncol[0] * glow;
    g_hfog[8] = up[0], g_hfog[9] = up[1], g_hfog[10] = up[2], g_hfog[11] = suncol[1] * glow;
    g_hfog[12] = sun[0], g_hfog[13] = sun[1], g_hfog[14] = sun[2], g_hfog[15] = suncol[2] * glow;
}

int gfx_height_fog(float m[16])
{
    if (!(g_hfog[3] > 0.0f))
        return 0;
    memcpy(m, g_hfog, sizeof g_hfog);
    return 1;
}

int gfx_player_pool(float m[16])
{
    if (g_pool[3] <= 0.0f)
        return 0;
    memcpy(m, g_pool, sizeof g_pool);
    return 1;
}

int gfx_dlss_cpu_sync_wanted(void)
{
    char v[16];
    const DWORD n = GetEnvironmentVariableA("VANA_DLSS_FENCE", v, sizeof v);
    if (n && n < sizeof v)
    {
        if (!_stricmp(v, "cpu"))
            return 1;
        if (!_stricmp(v, "gpu"))
            return 0;
    }
    return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != NULL;
}

/* --- the sun's glide ------------------------------------------------------------------------------------------------- */
void gfx_sun_glide(GfxSunGlide* g, float at[3], const float* w, int now)
{
    if (now || w[0] * g->to[0] + w[1] * g->to[1] + w[2] * g->to[2] < 0.995f)
    {
        memcpy(at, w, 12), memcpy(g->from, w, 12), memcpy(g->to, w, 12);
        g->p = 1.0f;
        return;
    }
    memcpy(g->from, at, 12), memcpy(g->to, w, 12);
    g->p = 0.0f;
}

void gfx_sun_glide_on(GfxSunGlide* g, float at[3])
{
    /* by time, not frames: upstream's 150 frames are 2.5 s at 60 a second, about the game's 2.4 s between steps. Counted
     * in frames, at 30 a second the glide never caught up, and at 144 it held still most of the time again */
    const uint64_t now = gfx_now_ns();
    const double dt = g->was_ns && now > g->was_ns ? fmin((double)(now - g->was_ns) * 1e-9, 0.1) : 1.0 / 60.0;
    g->was_ns = now;
    if (!(g->p < 1.0f))
        return;
    g->p = fminf(g->p + (float)(dt / 2.5), 1.0f);
    for (int j = 0; j < 3; ++j)
        at[j] = g->from[j] + (g->to[j] - g->from[j]) * g->p;
    const float l = sqrtf(at[0] * at[0] + at[1] * at[1] + at[2] * at[2]);
    if (l > 0.0f)
        at[0] /= l, at[1] /= l, at[2] /= l;
}

/* --- the shadows round the light's turns at 06:00 and 18:00 --------------------------------------------------------------- */
/* 17:30 to 18:30: the sun's shadows going out by 18:00 and the moon's coming in after it, a smoothstep down and up again. The
 * game's light turns 180 degrees, sun to moon, at 18:00 (d3d8_sun.c clock_pick: not before the clock says, nor before the moon
 * is voted for, a few seconds after at most), and sun_dusk holds both over the horizon, so the long shadows swung across the
 * ground in a frame; they now turn while there are none (0.005 of their strength 1.25 Vana'diel minutes, 3 seconds, after). 1
 * outside it, and where the minute isn't known */
static float dusk_ramp(float minute)
{
    const float turn = 1080.0f, half = 30.0f; /* 18:00, half an hour each side */
    const float t = fabsf(minute - turn) / half;
    return t < 1.0f ? t * t * (3.0f - 2.0f * t) : 1.0f;
}

float gfx_dawn(float minute, float* ramp)
{
    const float from = 330.0f, up = 360.0f, over = 366.0f, full = 390.0f; /* 05:30, 06:00, 06:06, 06:30 */
    *ramp = dusk_ramp(minute);
    if (!(minute > from && minute < full))
        return 0.0f;
    const float t = (minute - from) / (full - from);
    *ramp = t * t * (3.0f - 2.0f * t);
    if (minute >= over)
        return 0.0f;
    return GFX_DAWN_DAY * (minute < up ? 1.0f : 1.0f - (minute - up) / (over - up));
}

GfxDawn gfx_dawn_sun(float minute, float low, float wy, float sw[3], float* height)
{
    GfxDawn d;
    d.day = gfx_dawn(minute, &d.ramp);
    if (d.day > 0.0f)
        sw[0] = sqrtf(1.0f - low * low), sw[1] = low * wy, sw[2] = 0.0f, *height = low;
    return d;
}

void gfx_sun_shadow_dir(float out[3], const float sw[3], const float* view)
{
    for (int j = 0; j < 3; ++j)
        out[j] = sw[0] * view[j] + sw[1] * view[4 + j] + sw[2] * view[8 + j];
    const float l = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (l > 0.0f)
        out[0] /= l, out[1] /= l, out[2] /= l;
}

/* the cloud's share of the light, sun_direct: the sun's luminance over the light's, eased frame to frame; each as the world's lit
 * draws have it, raised by Bright night, Sun strength and Indoor brightness (GfxScene.brighten) */
static void sun_direct_measure(const GfxSunLightIn* in, GfxSunLight* o)
{
    const GfxScene* s = in->s;
    o->dl = 0.2126f * s->sun_color[0] + 0.7152f * s->sun_color[1] + 0.0722f * s->sun_color[2];
    o->al = 0.2126f * s->ambient[0] + 0.7152f * s->ambient[1] + 0.0722f * s->ambient[2];
    o->dl *= 1.0f + fmaxf(s->brighten[0], 0.0f), o->al *= 1.0f + fmaxf(s->brighten[1], 0.0f);
    const float r = o->dl / fmaxf(o->dl + o->al, 1e-3f);
    const float want = fminf(fmaxf((r - in->sun_direct) / 0.3f, 0.0f), 1.0f);
    o->direct = in->eased && o->direct >= 0.0f ? o->direct + (want - o->direct) * 0.05f : want;
}

/* [graphics.effects] sun_tilt: the shadows' light turned that many degrees toward the south (the world's -z) about the east-west
 * axis, as a sun's path is at a latitude. The game's sun and moon run exactly through the world's x-y plane, east to overhead to
 * west, so every wall facing north or south stood edge-on to them all day and night: a line in the shadow maps, lit or shaded by
 * less than a texel and by the sign of a light's z of a few millionths, which flipped from frame to frame - those walls flickered
 * as the sun stepped, worst at low angles (Ru'Lude Gardens' palace hall, 2026-11-04). Tilted, a south wall faces the light and a
 * north one is turned from it, steadily. 0: as the game has it. Not a sun placed by hand (sun_free) */
static void sun_tilt(float sw[3], float wy, float degrees, float* height)
{
    if (!(degrees != 0.0f))
        return;
    const float t = fminf(fmaxf(degrees, -45.0f), 45.0f) * 0.017453293f, c = cosf(t), sn = sinf(t);
    const float up = sw[1] * wy, north = sw[2];
    const float up2 = up * c + north * sn, north2 = north * c - up * sn;
    sw[1] = up2 * wy, sw[2] = north2;
    *height = up2;
}

/* [graphics.effects] sun_moon 0, "Shadows at night" off: how much of this frame's shadows are the moon's, to be taken out. The
 * clock's night is the moon's (d3d8_sun.c clock_body: the sun from 06:00 to 18:00): from 18:00, where sun_dusk's ramp has them
 * out already as the game's light turns to the moon, until 05:30, where sun_dusk brings the sun's in from nothing (06:00 without
 * sun_dusk, the sun's height bringing them in), so neither end is a step. Outdoors only: under a zone's fixed light or in a Mog
 * House (GfxScene.indoors) the light isn't the moon, and moghouse says. 0 by day or with the clock not known */
static float moon_shadows(const GfxScene* s, float sun_dusk)
{
    const float m = s->vana_minute;
    if (!(m > 0.0f) || (m < 1080.0f && m >= (sun_dusk != 0.0f ? 330.0f : 360.0f)))
        return 0.0f;
    return 1.0f - fminf(fmaxf(s->indoors, 0.0f), 1.0f);
}

float gfx_light_turn(float minute)
{
    if (!(minute > 0.0f))
        return 1.0f;
    float t = 1.0f;
    for (int k = 0; k < 2; ++k)
        t = fminf(t, fabsf(minute - (k ? 1080.0f : 360.0f)) / GFX_TURN_HALF);
    return t * t * (3.0f - 2.0f * t);
}

/* "Shadows at night" on (sun_moon, the default): the shadows don't fade round the night: the moon's shadows go on till 06:00 and
 * the sun's from then, and the two turns of the game's light, 180 degrees at 06:00 and at 18:00, are hidden by a dip either side
 * (gfx_light_turn), so the shadows don't swing across the ground in one frame; with sun_dusk 0 (minute 0 here) the light is at the
 * horizon then and there's nothing to hide. The dip was 2 Vana'diel minutes either side (some 10 s in all) after one game found no
 * shadows at 05:40 (2026-11-06: the moon's gone by the cloud's share, the sun's at 0.04 of their strength); in that 10 s the
 * moon's shadows went, swung round and the sun's came, in steps of the clock's seconds, "super abrupt" (2026-11-13). It's half an
 * hour either side now, 05:30 to 06:30 and 17:30 to 18:30 - three-quarters of their strength at 05:40 - as the game's own light
 * is eased round the same turns (d3d8_sun.c). GfxDawn's day 0, its ramp that dip */
static GfxDawn night_turns(float minute)
{
    GfxDawn d = { 0.0f, gfx_light_turn(minute) };
    return d;
}

/* ... and how much of the cloud's share (sun_direct) is taken: all of it by day, none through the night (17:30 to 06:30), eased
 * over the half hour either side. From 05:00 the game's moon goes out (its colour reaches nothing), so the share took the moon's
 * shadows to nothing an hour before dawn; through the night the moon's light is weak beside the ambient anyway */
static float cloud_share(float minute)
{
    if (!(minute > 0.0f))
        return 1.0f;
    const float t = fminf(fmaxf(minute < 720.0f ? (minute - 390.0f) / 30.0f : (1050.0f - minute) / 30.0f, 0.0f), 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

void gfx_sun_light(const GfxSunLightIn* in, GfxSunLight* o)
{
    const GfxScene* s = in->s;
    const int all_night = in->sun_moon != 0.0f; /* "Shadows at night" on: no fading round the night (night_turns, cloud_share) */
    float* sw = o->sw;
    sw[0] = in->sunw[0], sw[1] = in->sunw[1], sw[2] = in->sunw[2];
    /* world up is the world's y (or its reverse): the way the eased up points */
    const float wy = in->up[0] * s->view[4] + in->up[1] * s->view[5] + in->up[2] * s->view[6] < 0.0f ? -1.0f : 1.0f;
    float height = sw[1] * wy, across = sqrtf(sw[0] * sw[0] + sw[2] * sw[2]);
    o->free_sun = in->sun_free != 0.0f;
    if (o->free_sun)
    {
        const float az = in->sun_free_az * 0.017453293f, el = fminf(fmaxf(in->sun_free_el, -89.0f), 90.0f) * 0.017453293f;
        sw[0] = cosf(el) * cosf(az), sw[1] = sinf(el) * wy, sw[2] = cosf(el) * sinf(az);
        height = sinf(el), across = cosf(el);
    }
    else if (in->sun_dusk != 0.0f && height < GFX_DUSK_LOW && across > 1e-3f)
    {
        const float k = sqrtf(1.0f - GFX_DUSK_LOW * GFX_DUSK_LOW) / across;
        sw[0] *= k, sw[1] = GFX_DUSK_LOW * wy, sw[2] *= k;
        o->day = fminf(fmaxf((height - GFX_DUSK_GONE) / 0.15f, 0.0f), 1.0f);
    }
    GfxDawn dawn = { 0.0f, 1.0f };
    if (!o->free_sun)
    {
        const float minute = s->vana_minute * (in->sun_dusk != 0.0f);
        dawn = all_night ? night_turns(minute) : gfx_dawn_sun(minute, GFX_DUSK_LOW, wy, sw, &height); /* round sunrise */
        sun_tilt(sw, wy, in->sun_tilt, &height);
    }
    o->height = height;
    if (in->measured)
        sun_direct_measure(in, o);
    const float cloud = all_night ? cloud_share(s->vana_minute) : 1.0f;
    o->day *= in->sun_direct > 0.0f ? 1.0f - cloud * (1.0f - o->direct) : 1.0f;
    o->day = fmaxf(o->day, dawn.day) * dawn.ramp;
    if (in->sun_moon == 0.0f)
        o->day *= 1.0f - moon_shadows(s, in->sun_dusk);
    /* in a Mog House, or under a zone's fixed light (GfxScene.indoors, easing out once the sun moves): the room's ceiling would
     * shade everything in it, so the sun's shadows there are scaled by moghouse (from XI on Anything, rubymatrix/xi-on-anything) */
    const float inside = fminf(fmaxf(s->indoors, 0.0f), 1.0f) * (1.0f - fminf(fmaxf(in->moghouse, 0.0f), 1.0f));
    o->day *= 1.0f - inside;
    if (o->free_sun)
        o->day = 1.0f; /* a sun placed by hand shades at full strength, whatever the hour, the cloud or the room */
}

/* --- the shader tokens kept ------------------------------------------------------------------------------------------ */
/* An open table by program and kind (prog << 1 | pixel), each the tokens' copy: grown at half full */
typedef struct
{
    uint64_t key; /* 0: empty (a program's hash is never 0: prog 0 is the fixed function, not kept) */
    uint32_t* tokens;
} KeptTokens;

static KeptTokens* g_kept;
static uint32_t g_kept_cap, g_kept_n;

static uint32_t kept_slot(const KeptTokens* table, uint32_t cap, uint64_t key)
{
    uint64_t h = key * 0x9E3779B97F4A7C15ull;
    uint32_t i = (uint32_t)(h >> 32) & (cap - 1);
    while (table[i].key && table[i].key != key)
        i = (i + 1) & (cap - 1);
    return i;
}

static int kept_grow(void)
{
    const uint32_t cap = g_kept_cap ? g_kept_cap * 2 : 256;
    KeptTokens* table = (KeptTokens*)calloc(cap, sizeof *table);
    if (!table)
        return 0;
    for (uint32_t i = 0; i < g_kept_cap; ++i)
        if (g_kept[i].key)
            table[kept_slot(table, cap, g_kept[i].key)] = g_kept[i];
    free(g_kept);
    g_kept = table, g_kept_cap = cap;
    return 1;
}

/* a copy of the tokens, through the end token (0x0000FFFF) */
static uint32_t* copy_tokens(const uint32_t* t)
{
    uint32_t k = 0;
    while (k < 65536 && t[k] != 0x0000FFFFu)
        k++;
    k++;
    uint32_t* c = (uint32_t*)malloc(4u * k);
    if (c)
        memcpy(c, t, 4u * k);
    return c;
}

const uint32_t* gfx_tokens_kept(uint32_t prog, int pixel, const uint32_t* t)
{
    static uint32_t last_prog[2];
    static const uint32_t* last[2];
    if (!prog || !t)
        return t;
    pixel = pixel != 0;
    if (last[pixel] && last_prog[pixel] == prog)
        return last[pixel];
    const uint64_t key = (uint64_t)prog << 1 | (uint64_t)pixel;
    if ((g_kept_n + 1) * 2 > g_kept_cap && !kept_grow())
        return t;
    KeptTokens* e = &g_kept[kept_slot(g_kept, g_kept_cap, key)];
    if (!e->key)
    {
        uint32_t* c = copy_tokens(t);
        if (!c)
            return t;
        e->key = key, e->tokens = c, ++g_kept_n;
    }
    last_prog[pixel] = prog, last[pixel] = e->tokens;
    return e->tokens;
}

/* --- the shadow casters' copies -------------------------------------------------------------------------------------- */
int gfx_caster_copy_ok(uint32_t n, uint64_t serial)
{
    static uint64_t copied_serial;
    static uint32_t copied;
    if (copied_serial != serial)
        copied_serial = serial, copied = 0;
    if (n > GFX_CASTER_COPY_FRAME || copied + n > GFX_CASTER_COPY_FRAME)
        return 0;
    copied += n;
    return 1;
}

/* --- FSR 1 ------------------------------------------------------------------------------------------------------------ */
int gfx_fsr1_sizes(const GfxScene* s, uint32_t cw, uint32_t ch, float factor, float vp[4], uint32_t* in_w, uint32_t* in_h,
    uint32_t* out_w, uint32_t* out_h)
{
    float vx = (float)s->vp[0], vy = (float)s->vp[1], vw = (float)s->vp[2], vh = (float)s->vp[3];
    if (vw < 16 || vh < 16 || vx + vw > cw || vy + vh > ch)
        vx = vy = 0, vw = (float)cw, vh = (float)ch;
    *in_w = (uint32_t)vw, *in_h = (uint32_t)vh;
    if (s->present_w && s->present_h)
        *out_w = (uint32_t)(vw * s->present_w / cw + 0.5f), *out_h = (uint32_t)(vh * s->present_h / ch + 0.5f);
    else
        *out_w = (uint32_t)(vw / factor + 0.5f), *out_h = (uint32_t)(vh / factor + 0.5f);
    vp[0] = vx, vp[1] = vy, vp[2] = vw, vp[3] = vh;
    if (*out_w < *in_w || *out_h < *in_h || *out_w > 16384 || *out_h > 16384)
        return 0;
    if (*in_w >= *out_w && factor < 0.99f)
        return 0;
    return 1;
}

/* --- the card Direct3D 12 was on --------------------------------------------------------------------------------------- */
static struct
{
    uint32_t low;
    int32_t high;
    uint32_t vendor, device, subsys;
    int known;
    char said[600]; /* the adapters gfx_card_find last put in the log, so a try every half second says each list once */
} g_card;

void gfx_card_remember(uint32_t low, int32_t high, uint32_t vendor, uint32_t device, uint32_t subsys)
{
    g_card.low = low, g_card.high = high, g_card.known = 1;
    g_card.vendor = vendor, g_card.device = device, g_card.subsys = subsys;
    g_card.said[0] = 0;
}

int gfx_card_known(void) { return g_card.known; }

void gfx_card_forget(void) { g_card.known = 0; }

void* gfx_card_find(void* factory)
{
    IDXGIFactory1* f = (IDXGIFactory1*)factory;
    if (!g_card.known || !f)
        return NULL;
    IDXGIAdapter1* by_luid = NULL;
    IDXGIAdapter1* by_make = NULL;
    IDXGIAdapter1* a = NULL;
    char seen[sizeof g_card.said] = "";
    size_t used = 0;
    for (UINT i = 0; SUCCEEDED(IDXGIFactory1_EnumAdapters1(f, i, &a)); ++i)
    {
        DXGI_ADAPTER_DESC1 d;
        if (FAILED(IDXGIAdapter1_GetDesc1(a, &d)) || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
        {
            IDXGIAdapter1_Release(a);
            continue;
        }
        char name[128];
        WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, NULL, NULL);
        if (used < sizeof seen)
        {
            const int n = snprintf(seen + used, sizeof seen - used, "%s%s (vendor %04X, device %04X, LUID %08lX:%08lX)", used ? "; " : "",
                name, d.VendorId, d.DeviceId, (unsigned long)d.AdapterLuid.HighPart, d.AdapterLuid.LowPart);
            used += n > 0 ? (size_t)n : 0;
        }
        if (!by_luid && d.AdapterLuid.LowPart == g_card.low && d.AdapterLuid.HighPart == g_card.high)
            by_luid = a;
        else if (!by_make && d.VendorId == g_card.vendor && d.DeviceId == g_card.device && d.SubSysId == g_card.subsys)
            by_make = a;
        else
            IDXGIAdapter1_Release(a);
    }
    if (by_luid)
    {
        if (by_make)
            IDXGIAdapter1_Release(by_make);
        return by_luid;
    }
    if (strcmp(seen, g_card.said) != 0)
    {
        snprintf(g_card.said, sizeof g_card.said, "%s", seen);
        if (by_make)
            fprintf(stderr, "[recomp] gfx: the graphics card the device was on is back under a new LUID; the adapters Windows lists: %s\n",
                seen[0] ? seen : "none");
        else
            fprintf(stderr, "[recomp] gfx: the graphics card the device was on (vendor %04X, device %04X, LUID %08lX:%08lX) isn't "
                            "listed (yet); the adapters Windows lists: %s\n",
                g_card.vendor, g_card.device, (unsigned long)g_card.high, (unsigned long)g_card.low, seen[0] ? seen : "none");
    }
    return by_make;
}

/* --- the scene effects' shader build, watched (gfx_shared.h) ------------------------------------------------------ */
static uint64_t g_fxb_start_ns;
static int g_fxb_wine = -1, g_fxb_warned;

int gfx_hlsl_compiler_is_wine(void)
{
    if (g_fxb_wine >= 0)
        return g_fxb_wine;
    g_fxb_wine = 0;
    HMODULE m = GetModuleHandleA("d3dcompiler_47.dll");
    if (!m)
        m = LoadLibraryA("d3dcompiler_47.dll");
    if (!m)
        return 0;
    /* winebuild writes "Wine builtin DLL" into the DOS stub of every DLL it builds, after the DOS header */
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)m;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < (LONG)sizeof *dos || dos->e_lfanew > 0x400)
        return 0;
    static const char MARK[] = "Wine builtin DLL";
    const char* p = (const char*)m + sizeof *dos;
    for (LONG n = dos->e_lfanew - (LONG)sizeof *dos - (LONG)(sizeof MARK - 1); n >= 0; --n, ++p)
        if (!memcmp(p, MARK, sizeof MARK - 1))
            return g_fxb_wine = 1;
    return 0;
}

void gfx_fx_build_begin(const char* backend)
{
    g_fxb_start_ns = gfx_now_ns();
    g_fxb_warned = 0;
    if (gfx_hlsl_compiler_is_wine())
        fprintf(stderr, "[recomp] gfx: the HLSL compiler is Wine's own d3dcompiler_47 (vkd3d-shader's): the scene effects' shaders (%s) take "
                        "minutes to build on it, and until they're built the effects draw nothing (no shadows, occlusion, grade or zone lines). "
                        "Microsoft's takes seconds: winetricks d3dcompiler_47 puts it in the prefix\n", backend);
}

void gfx_fx_build_tick(void)
{
    if (g_fxb_warned || !g_fxb_start_ns)
        return;
    const uint64_t now = gfx_now_ns();
    if (now < g_fxb_start_ns + 20ull * 1000000000ull)
        return;
    g_fxb_warned = 1;
    fprintf(stderr, "[recomp] gfx: the scene effects' shaders are still building after %.0f s: no shadows, occlusion, grade or zone lines "
                    "until they're built%s\n", (double)(now - g_fxb_start_ns) * 1e-9,
            gfx_hlsl_compiler_is_wine() ? " (Wine's d3dcompiler_47 is slow at them: winetricks d3dcompiler_47 puts Microsoft's in the prefix)" : "");
}

void gfx_fx_build_end(int ok)
{
    const double took = g_fxb_start_ns ? (double)(gfx_now_ns() - g_fxb_start_ns) * 1e-9 : 0.0;
    fprintf(stderr, ok ? "[recomp] gfx: scene effects ready (built in %.1f s)\n" : "[recomp] gfx: scene effects failed to build after %.1f s; off\n", took);
}

/* --- the start-up rebuild's thread pool (gfx_shared.h), made once, kept for the process ---------------------------- */
static PTP_POOL g_warm_pool;
static TP_CALLBACK_ENVIRON g_warm_env;
static DWORD g_warm_n;
static INIT_ONCE g_warm_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK warm_pool_make(PINIT_ONCE once, PVOID param, PVOID* ctx)
{
    (void)once;
    (void)param;
    (void)ctx;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const DWORD n = si.dwNumberOfProcessors / 2;
    g_warm_n = n < 1 ? 1 : n > 4 ? 4 : n;
    g_warm_pool = CreateThreadpool(NULL);
    if (!g_warm_pool)
        return TRUE;
    SetThreadpoolThreadMaximum(g_warm_pool, g_warm_n);
    InitializeThreadpoolEnvironment(&g_warm_env);
    SetThreadpoolCallbackPool(&g_warm_env, g_warm_pool);
    return TRUE;
}

void* gfx_warm_env(void)
{
    InitOnceExecuteOnce(&g_warm_once, warm_pool_make, NULL, NULL);
    return g_warm_pool ? &g_warm_env : NULL;
}

unsigned gfx_warm_threads(void) { return gfx_warm_env() ? (unsigned)g_warm_n : 0; }
