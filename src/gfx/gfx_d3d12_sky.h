/* VanaCore's sky on Direct3D 12 (gfx.h gfx_sky; included by gfx_d3d12.c after gfx_glow): drawn in place of the game's dome,
 * whose draws come first in the frame's world and are skipped (sky.c). One full-screen pass into the target bound now (the
 * scene's), over the dome's viewport, writing no depth: each pixel's ray through the dome's own world-view-projection, its
 * elevation and bearing, the dome's colour there from its rings. The world drawn after it covers it as it covered the dome.
 *
 * True Sky's first phase (research/true-sky.md): the game's own sky drawn again, so the rest can be built on it. Its source is its
 * own, apart from the scene effects' (FX_HLSL_1/2, at the 64 KB literal limit), built with them (fx_build: g_fx.truesky) on the
 * effects' vertex shader (fx_vs: a triangle over the viewport, uv 0..1 across it), one pipeline per target format (fx_by_fmt).
 *
 * The clouds (GfxSky.clouds, [graphics] sky.clouds): the ray meets a sheet one unit over the camera (bent down toward the
 * horizon, as a planet's would be, so they don't stretch away forever), five octaves of value noise there carried by the wind,
 * cut to the weather's cover; lit by the sun or moon through three steps toward it on the sheet (their own shade), with a bright
 * rim toward it, and by the sky's light (the dome's colour, greyed); faded out at the horizon. Nothing read from a texture. With
 * them nothing is discarded: below the horizon the dome's lowest ring carries on. */

static const char SKY_HLSL[] =
    "cbuffer SU : register(b0) {\n"
    "  float4 inv[4];  // clip space to the dome's own: its world-view-projection inverted, by rows (v * M)\n"
    "  float4 info;    // DLSS's sub-pixel step (clip space), taken back out; the rings; 1 with the clouds\n"
    "  float4 ring[16]; // x: each ring's height, the sine of its elevation, from the lowest up\n"
    "  float4 col[256]; // ring r's colour at bearing b (16 round it, the first toward +z, then toward +x): col[r * 16 + b]\n"
    "  float4 cloud;   // the clouds: cover (0 none to 1 all), dark (0 white to 1 storm), 1 / size, brightness\n"
    "  float4 cloud2;  // how far the wind has carried them (the sheet's x and z)\n"
    "  float4 sun;     // toward the sun (or moon), the dome's space\n"
    "  float4 suncol;  // its light\n"
    "};\n"
    "struct FO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "float4 bearing_col(uint r, float b) {\n"
    "  uint b0 = (uint)b % 16, b1 = (b0 + 1) % 16;\n"
    "  return lerp(col[r * 16 + b0], col[r * 16 + b1], frac(b));\n"
    "}\n"
    "float4 dome(float s, float b, uint n) {\n"
    "  s = clamp(s, ring[0].x, ring[n - 1].x);\n"
    "  uint r = 0;\n"
    "  [loop] for (uint k = 1; k + 1 < n; ++k) if (s >= ring[k].x) r = k;\n"
    "  float t = saturate((s - ring[r].x) / max(ring[r + 1].x - ring[r].x, 1e-6));\n"
    "  return lerp(bearing_col(r, b), bearing_col(r + 1, b), t);\n"
    "}\n"
    "float hash12(float2 p) {\n"
    "  float3 p3 = frac(p.xyx * 0.1031);\n"
    "  p3 += dot(p3, p3.yzx + 33.33);\n"
    "  return frac((p3.x + p3.y) * p3.z);\n"
    "}\n"
    "float vnoise(float2 p) {\n"
    "  float2 i = floor(p), f = frac(p), u = f * f * (3.0 - 2.0 * f);\n"
    "  return lerp(lerp(hash12(i), hash12(i + float2(1, 0)), u.x), lerp(hash12(i + float2(0, 1)), hash12(i + float2(1, 1)), u.x), u.y);\n"
    "}\n"
    "float fbm(float2 p) {\n"
    "  float s = 0.0, a = 0.5;\n"
    "  [unroll] for (int k = 0; k < 5; ++k) { s += a * vnoise(p); p = float2(1.6 * p.x + 1.2 * p.y, -1.2 * p.x + 1.6 * p.y) + 3.1; a *= 0.5; }\n"
    "  return s;\n"
    "}\n"
    // how much cloud there is at q on the sheet, 0 to 1: the noise over a threshold the cover lowers
    "float cloud_at(float2 q) {\n"
    "  return saturate((fbm(q) - lerp(0.82, 0.18, cloud.x)) / 0.22);\n"
    "}\n"
    // the clouds along ray d (the game's y down), the dome's colour there dm and at the zenith zen: their colour and how opaque
    "float4 clouds(float3 d, float3 dm, float3 zen) {\n"
    "  float s = -d.y;\n"
    "  if (s <= 0.0) return float4(0, 0, 0, 0);\n"
    "  float2 q = d.xz / (s + 0.06) * cloud.z * 1.2 + cloud2.xy;\n"
    "  float den = cloud_at(q);\n"
    "  if (den <= 0.0) return float4(0, 0, 0, 0);\n"
    "  float3 L = sun.xyz;\n"
    "  float ll = length(L.xz);\n"
    "  float2 ls = ll > 1e-4 ? L.xz / ll : float2(0, 0);\n"
    "  float sh = 0.0;\n"
    "  [unroll] for (int k = 1; k <= 3; ++k) sh += cloud_at(q + ls * (0.06 * k));\n"
    "  float lit = exp(-sh * 0.9);\n"
    "  float up = saturate(-L.y * 4.0 + 0.3); // the sun or moon over the horizon\n"
    "  float alb = lerp(1.0, 0.32, cloud.y);\n"
    "  float3 sky = lerp(dm, zen, 0.5);\n"
    "  float3 amb = lerp(dot(sky, float3(0.2126, 0.7152, 0.0722)).xxx, sky, 0.4) * 1.2;\n"
    "  float mu = saturate(dot(d, L));\n"
    "  float rim = pow(mu, 12.0) * (1.0 - den) * 1.5 + pow(mu, 3.0) * 0.25;\n"
    "  float3 c = amb * (0.65 + 0.35 * lit) * alb + suncol.rgb * (lit * 0.55 * alb + rim) * up;\n"
    "  return float4(saturate(c * cloud.w), saturate(den * 1.3) * smoothstep(0.0, 0.10, s));\n"
    "}\n"
    "float4 sky_ps(FO i) : SV_Target {\n"
    "  float2 ndc = float2(i.uv.x * 2 - 1, 1 - i.uv.y * 2) - info.xy;\n"
    "  float4 h = ndc.x * inv[0] + ndc.y * inv[1] + 0.5 * inv[2] + inv[3];\n"
    "  float3 d = normalize(h.xyz / h.w); // the camera is the dome's origin: a point on the ray is its direction\n"
    "  float s = -d.y;                    // the game's y points down\n"
    "  uint n = (uint)info.z;\n"
    "  bool sheet = info.w > 0.5;\n"
    "  if (n < 2 || (!sheet && (s < ring[0].x || s > ring[n - 1].x))) discard; // where the dome drew nothing\n"
    "  float b = frac(atan2(d.x, d.z) / 6.28318531 + 1.0) * 16.0;\n"
    "  float4 dm = dome(s, b, n);\n"
    "  if (!sheet) return dm;\n"
    "  float4 c = clouds(d, dm.rgb, dome(1.0, b, n).rgb);\n"
    "  return float4(lerp(dm.rgb, c.rgb, c.a), dm.a);\n"
    "}\n";

static const char* sky_hlsl(void) { return SKY_HLSL; }

/* SKY_HLSL's constants */
typedef struct SkyU
{
    float inv[4][4];
    float info[4];
    float rings[GFX_SKY_RINGS][4];
    float col[GFX_SKY_RINGS * GFX_SKY_BEARINGS][4];
    float cloud[4];
    float cloud2[4];
    float sun[4];
    float suncol[4];
} SkyU;

int gfx_sky(const GfxSky* s)
{
    if (!g_dev || !fx_ready() || !g_fx.truesky)
        return 0;
    if (!s)
        return 1;
    BATCH_SETTLE(); /* (the zone's draws kept go first: the sky is drawn before them) */
    if (!g_rt || g_rt->type != GFX_TEX_2D || g_rt_face || g_rt_level || s->nrings < 2 || s->nrings > GFX_SKY_RINGS)
        return 0;
    const int fmt = fx_by_fmt(g_rt->dxfmt);
    if (fmt < 0 || !g_fx.by_fmt[fmt].sky)
        return 0;
    static SkyU u;
    memset(&u, 0, sizeof u);
    memcpy(u.inv, s->inv, sizeof u.inv);
    u.info[0] = s->jitter[0], u.info[1] = s->jitter[1], u.info[2] = (float)s->nrings, u.info[3] = s->clouds ? 1.0f : 0.0f;
    for (uint32_t r = 0; r < s->nrings; ++r)
    {
        u.rings[r][0] = s->ring[r];
        memcpy(u.col[r * GFX_SKY_BEARINGS], s->color[r], sizeof s->color[r]);
    }
    u.cloud[0] = s->cloud_cover, u.cloud[1] = s->cloud_dark;
    u.cloud[2] = 1.0f / (s->cloud_size > 0.05f ? s->cloud_size : 0.05f), u.cloud[3] = s->cloud_bright;
    u.cloud2[0] = s->cloud_wind[0], u.cloud2[1] = s->cloud_wind[1];
    memcpy(u.sun, s->sun_dir, sizeof s->sun_dir);
    memcpy(u.suncol, s->sun_col, sizeof s->sun_col);
    const Alloc a = ring(sizeof u, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    if (!a.cpu)
        return 0;
    memcpy(a.cpu, &u, sizeof u);
    const int part_was = gpu_part_cur();
    gpu_part(GP_TRUESKY);
    uint32_t tw, th;
    level_size(g_rt, 0, &tw, &th);
    tex_state(g_rt, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_VIEWPORT v = viewport_for(s->vp);
    const float vp[4] = { v.TopLeftX, v.TopLeftY, v.Width, v.Height };
    ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(list(), ROOT_U, a.gpu); /* (fx_draw sets none: u is NULL) */
    fx_draw(target_view(g_rt, 0, 0), tw, th, g_fx.by_fmt[fmt].sky, vp, NULL, NULL, 0, 0, 0);
    gpu_part(part_was);
    return 1;
}
