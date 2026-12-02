/* VanaCore's sky on Direct3D 12 (gfx.h gfx_sky; included by gfx_d3d12.c after gfx_glow): drawn in place of the game's dome,
 * whose draws come first in the frame's world and are skipped (sky.c). One full-screen pass into the target bound now (the
 * scene's), over the dome's viewport, writing no depth: each pixel's ray through the dome's own world-view-projection, its
 * elevation and bearing, the dome's colour there from its rings. The world drawn after it covers it as it covered the dome.
 *
 * True Sky (research/true-sky.md): the game's own sky drawn again, so the rest can be built on it. Its source is its own, apart
 * from the scene effects' (FX_HLSL_1/2, at the 64 KB literal limit), built with them (fx_build: g_fx.truesky, then sky_build) on
 * the effects' vertex shader (fx_vs: a triangle over the viewport, uv 0..1 across it), one pipeline per target format (fx_by_fmt).
 *
 * The clouds (GfxSky.clouds, [graphics] sky.clouds) are volumes, ray-marched as real-time engines do theirs (Schneider's for
 * Horizon Zero Dawn, Hillaire's for Unreal; written from their talks, nothing taken from either's code):
 *  - noise_ps, once (and again with a new device): a tiling cube of cloud noise, 64 texels a side, laid out as 64 slices on an
 *    8 x 8 atlas with a texel of border each (sky_noise): r Perlin-Worley (the clouds' shape), gba Worley at 2, 4 and 8 times its
 *    detail (what eats into their edges). Sampled across two slices (nz).
 *  - cloud_ps, each frame, at half the viewport's size into the last of two layers (sky_hist): each ray from the ground of a
 *    planet 6360 km round through a shell of cloud (sky.clouds.height times 1.2 to 3.6 km up), 28 to 56 steps through it,
 *    the start of each ray's steps moved a little each frame; at each the density (where the weather lets there be clouds, their
 *    kind - a flat deck, heaps, towers, as the weather has it and mixed from place to place -, how high up in the shell, the
 *    shape, the detail) and, where there's cloud, 6 steps toward the sun or moon for its shade, lit by Hillaire's way of folding
 *    light scattered many times into a few weaker, wider lobes; the sky's own colours as the light from around, less under
 *    thick cloud. Far ones fade into the sky's colour. Behind them the high wisps (curved streaks 9 km up, no volume). Out: the light
 *    toward the eye and what's left of the sky behind (a). Blended with the frame before's, carried over to where those
 *    directions are now (the clouds are at infinity: the camera's turn alone).
 *  - sky_ps: the dome's colour, times what the clouds left of it, plus their light. */

static const char SKY_HLSL[] =
    "cbuffer SU : register(b0) {\n"
    "  float4 inv[4];  // clip space to the dome's own: its world-view-projection inverted, by rows (v * M)\n"
    "  float4 info;    // DLSS's sub-pixel step (clip space), taken back out; the rings; 1 with the clouds\n"
    "  float4 ring[16]; // x: each ring's height, the sine of its elevation, from the lowest up\n"
    "  float4 col[256]; // ring r's colour at bearing b (16 round it, the first toward +z, then toward +x): col[r * 16 + b]\n"
    "  float4 cloud;   // the clouds: cover (0 none to 1 all), dark (0 white to 1 storm), 1 / size, brightness\n"
    "  float4 cloud2;  // how far the wind has carried them, km (x, z); zw the detail's own drift\n"
    "  float4 sun;     // toward the sun (or moon), the dome's space (y down); w 1 the sky behind what's drawn already (sky_ps)\n"
    "  float4 suncol;  // its light\n"
    "  float4 frame;   // x this frame's number (0 to 1023), y how much of the frame before is kept (0 none), z the high wisps (0 none to 2), w their slow change (0 to 1, round)\n"
    "  float4 prevm[4]; // the dome's space to clip space the frame before, by rows\n"
    "  float4 layer;   // the shell: bottom and top (km over the ground), extinction a km at full density; w the type (0 a deck, 0.5 heaps, 1 towers)\n"
    "  float4 below;   // x 1: the same shell under the camera too, for rays looking down (the Sky zones); y 1: none overhead;\n"
    "                  // z how much of the sun's light the shell under the camera takes with the sun overhead (0 to 1); w 1: its wisps\n"
    "};\n"
    "cbuffer Bind : register(b1) { uint4 ti[2]; uint4 si[2]; };\n"
    "Texture2D tx2[] : register(t0, space1);\n"
    "SamplerState smp[] : register(s0);\n"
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
    // the ray through a pixel at uv (0..1 over the viewport), in the dome's space (y down; the camera at its origin)
    "float3 ray(float2 uv) {\n"
    "  float2 ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2) - info.xy;\n"
    "  float4 h = ndc.x * inv[0] + ndc.y * inv[1] + 0.5 * inv[2] + inv[3];\n"
    "  return normalize(h.xyz / h.w);\n"
    "}\n"
    "float bearing(float3 d) { return frac(atan2(d.x, d.z) / 6.28318531 + 1.0) * 16.0; }\n"
    "float remap(float x, float a, float b, float c, float d) { return c + (x - a) / (b - a) * (d - c); }\n"
    // --- the noise cube (noise_ps): 64 texels a side, 64 slices on an 8 x 8 atlas, each 66 across (a texel of border round it) ---
    "uint3 pcg3(uint3 v) {\n"
    "  v = v * 1664525u + 1013904223u;\n"
    "  v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;\n"
    "  v ^= v >> 16u;\n"
    "  v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;\n"
    "  return v;\n"
    "}\n"
    "float3 h33(int3 c, int n, uint seed) { return float3(pcg3(uint3((c % n + n) % n) + seed * 977u)) / 4294967295.0; }\n"
    // 1 at a feature point of n cells a side to 0 a cell from one, tiling
    "float worley(float3 p, int n, uint seed) {\n"
    "  float3 q = p * n, c = floor(q);\n"
    "  float m = 1.0;\n"
    "  [loop] for (int z = -1; z <= 1; ++z) [loop] for (int y = -1; y <= 1; ++y) [loop] for (int x = -1; x <= 1; ++x) {\n"
    "    float3 o = c + float3(x, y, z);\n"
    "    m = min(m, length(o + h33(int3(o), n, seed) - q));\n"
    "  }\n"
    "  return 1.0 - saturate(m);\n"
    "}\n"
    // gradient noise of n cells a side, tiling, about -1 to 1
    "float perlin(float3 p, int n) {\n"
    "  float3 q = p * n, i = floor(q), f = q - i, u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);\n"
    "  float v[8];\n"
    "  [unroll] for (int k = 0; k < 8; ++k) {\n"
    "    float3 o = float3(k & 1, (k >> 1) & 1, k >> 2);\n"
    "    v[k] = dot(normalize(h33(int3(i + o), n, 7u) * 2.0 - 1.0), f - o);\n"
    "  }\n"
    "  return lerp(lerp(lerp(v[0], v[1], u.x), lerp(v[2], v[3], u.x), u.y), lerp(lerp(v[4], v[5], u.x), lerp(v[6], v[7], u.x), u.y), u.z) * 1.6;\n"
    "}\n"
    "float4 noise_ps(FO i) : SV_Target {\n"
    "  int2 px = int2(i.pos.xy), tile = px / 66, t = px - tile * 66 - 1;\n"
    "  float3 p = (float3((t.x + 64) % 64, tile.y * 8 + tile.x, (t.y + 64) % 64) + 0.5) / 64.0; // x, up, z; 0..1 tiling\n"
    "  float pf = 0.0, a = 1.0, w = 0.0;\n"
    "  [unroll] for (int k = 0; k < 4; ++k) { pf += a * perlin(p, 4 << k); w += a; a *= 0.5; }\n"
    "  pf = saturate(pf / w * 0.5 + 0.5);\n"
    "  float w1 = worley(p, 4, 1u), w2 = worley(p, 8, 2u), w3 = worley(p, 16, 3u), w4 = worley(p, 32, 4u);\n"
    "  float wf = w1 * 0.625 + w2 * 0.25 + w3 * 0.125;\n"
    "  return float4(saturate(remap(pf, wf - 1.0, 1.0, 0.0, 1.0)), w2, w3, w4);\n"
    "}\n"
    // the cube at p (in its sides: it tiles; y up), between two slices
    "float4 nz(float3 p) {\n"
    "  float3 t = frac(p) * 64.0;\n"
    "  float z = t.y - 0.5, z0 = floor(z), f = z - z0;\n"
    "  int s0 = ((int)z0 + 64) & 63, s1 = (s0 + 1) & 63;\n"
    "  float2 a = (float2(s0 & 7, s0 >> 3) * 66.0 + 1.0 + t.xz) / 528.0;\n"
    "  float2 b = (float2(s1 & 7, s1 >> 3) * 66.0 + 1.0 + t.xz) / 528.0;\n"
    "  return lerp(tx2[ti[0].x].SampleLevel(smp[si[0].x], a, 0), tx2[ti[0].x].SampleLevel(smp[si[0].x], b, 0), f);\n"
    "}\n"
    // --- the clouds' march (cloud_ps) ---
    "static const float PLANET = 6360.0;\n"
    // 1 while marching the shell under the camera: a ray looking down is marched mirrored (as if looking up, p above the
    // camera), the shell turned over (altitude: its base the deepest) so the clouds' flat bases face down and their tops
    // rise toward the camera, over a field of their own (an offset) so it isn't the sky's turned over
    "static bool g_below = false;\n"
    "float altitude(float3 p) {\n"
    "  float a = length(p + float3(0, PLANET, 0)) - PLANET;\n"
    "  return g_below ? layer.x + layer.y - a : a;\n"
    "}\n"
    // how much cloud at p (km; the planet's centre at -PLANET), 0 to 1. Tuned offline against a copy of this march (renders of
    // each weather's look; the share of sky covered measured per cover and type):
    //  - cm: where the weather lets clouds be, two sets of patches (19 km, and turned at 7.3 km, so nothing repeats);
    //  - tl: the clouds' type here, layer.w (the weather's: 0 a flat deck, 0.5 heaps, 1 towers) with some places more grown
    //    than others, so big ones stand among small; tf how far up the shell that type grows;
    //  - the heaps: the clouds' own shape (Perlin-Worley and Worley's cells, 3.1 km a tile), and a turned one at 2.3 times
    //    the size against its repeat, more of it in towers (not a bigger tile: the type eases with the weather, and the whole
    //    field would slide as it did); the more of the heaps in the sum the more they stand apart (decks merge);
    //  - D, domes: the line rises with the height as a circle's does (round tops), sharply at the floor (flat bases), and
    //    lets go again at the top of a tower (its anvil);
    //  - the cut where cloud.x of the sky is over the line (measured: cloud.x is the share they cover, whatever the type);
    //  - (fine) the detail eaten out of the sum before the cut, so it shapes the outline: wisps low, billows high; evened
    //    out far away, where it's finer than a pixel
    "float st(float x, float a, float b) { return saturate((x - a) / (b - a)); }\n"
    "float density(float3 p, bool fine) {\n"
    "  float alt = altitude(p);\n"
    "  float h = saturate((alt - layer.x) / (layer.y - layer.x));\n"
    "  float2 w = p.xz + cloud2.xy + (g_below ? float2(53.0, 29.0) : float2(0.0, 0.0)), r = float2(w.x * 0.8 + w.y * 0.6, w.y * 0.8 - w.x * 0.6);\n"
    "  float cv = saturate(cloud.x), ty = saturate(layer.w);\n"
    "  float4 m1 = nz(float3(w.x / 19.0, 0.37, w.y / 19.0) * cloud.z);\n"
    "  float cm = st(m1.r * 0.6 + nz(float3(r.x / 7.3, 0.71, r.y / 7.3) * cloud.z).r * 0.4, 0.60, 0.74);\n"
    "  float tl = saturate(ty + (st(m1.g, 0.25, 0.7) - 0.5) * 0.5), tf = lerp(0.10, 1.0, tl), hn = h / tf, a = lerp(0.45, 0.7, tl);\n"
    "  float D = hn * hn * 0.6 + 0.5 * (1.0 - smoothstep(0.0, 0.04, h)) - 0.25 * smoothstep(0.8, 1.0, tl) * smoothstep(0.7, 0.92, h);\n"
    "  float F = cm * (0.85 - a) - D - (0.432 - 0.339 * cv + 0.247 * ty - 0.3 * pow(cv, 8.0));\n"
    "  if (F + a + 0.15 <= 0.0) return 0.0;\n"
    "  float tw = smoothstep(0.6, 1.0, ty) * 0.5;\n"
    "  float3 q = float3(w.x, alt, w.y) / 3.1 * cloud.z;\n"
    "  float4 n = nz(q);\n"
    "  F += (st(n.r, 0.55, 0.80) * 0.6 + st(n.g * 0.625 + n.b * 0.25 + n.a * 0.125, 0.30, 0.70) * 0.4) * a * (1.0 - tw);\n"
    "  F += st(nz(float3(r.x, alt * 0.8, r.y) / 7.13 * cloud.z + 0.5).r, 0.55, 0.80) * (0.15 + a * tw);\n"
    "  if (F <= 0.0) return 0.0;\n"
    "  float e = 0.5;\n"
    "  if (fine) {\n"
    "    float4 dn = nz(q * 4.0 + float3(cloud2.z, h * 0.3, cloud2.w) / 2.6 * cloud.z);\n"
    "    float df = dn.g * 0.625 + dn.b * 0.25 + dn.a * 0.125;\n"
    "    e = lerp(lerp(df, 1.0 - df, saturate(hn * 3.0)), 0.5, saturate((length(p) - 6.0) / 20.0));\n"
    "  }\n"
    "  return saturate((F - 0.15 * e) / 0.06) * lerp(0.55, 1.0, saturate(hn)) * lerp(0.5, 1.0, tl);\n"
    "}\n"
    "float hg(float mu, float g) { float g2 = g * g; return (1.0 - g2) / pow(max(1.0 + g2 - 2.0 * g * mu, 1e-4), 1.5); }\n"
    // the far root of a ray from the ground (up u) to a shell at height r over it
    "float shell(float uy, float r) { float b = PLANET * uy; return -b + sqrt(b * b + (PLANET + r) * (PLANET + r) - PLANET * PLANET); }\n"
    // the high wisps (frame.z: how much of them the weather has, times sky.clouds.streaks): a thin sheet 9 km up, no volume.
    // Streaks one by one, with clear sky between (streaks: one at most in each cell of a grid, its place, turn, bend and shape
    // drawn from the cell), big and small (26 and 12 km a cell), each bent along its spine and twirled round its head, of two
    // kinds: a plume, its strands leaving the spine and leaning back, and a tail, a tuft that thins out. Fibres along them
    // (f: the cube read long one way and short the other) eat their edges. Among them, straight ones (comb): long combed patches, fewer. Bends
    // are sines and turns, never noise (its kinks show: marble). They stand still (the wind up there isn't seen from the
    // ground), along the wind's mean heading (sky.c: 0.7 radians), and come and go over many minutes (frame.w, a turn an
    // hour: two lives of each streak). Tuned offline by renders. Its light (rgb) and cover (a)
    "float wr(float a, float y, float b) { return st(nz(float3(a, y, b)).r, 0.55, 0.80); }\n"
    "float2 turn(float2 p, float a) { float s, c; sincos(a, s, c); return float2(p.x * c - p.y * s, p.x * s + p.y * c); }\n"
    "float streaks(float2 x, float t, float cell, int seed, float high) {\n"
    "  float2 q = x / cell, b = floor(q);\n"
    "  float left = 1.0;\n"
    "  [loop] for (uint n = 0; n < 9; ++n) {\n"
    "    float2 c = b + float2(n % 3, n / 3) - 1.0;\n"
    "    float3 h = float3(pcg3(uint3(int3(c, seed)))) / 4294967295.0, k = float3(pcg3(uint3(int3(c, seed + 50)))) / 4294967295.0;\n"
    "    float life = frac(frame.w * 2.0 + k.z);\n"
    "    float on = saturate((high * 0.8 - h.z) * 10.0) * smoothstep(0.0, 0.3, life) * (1.0 - smoothstep(0.7, 1.0, life));\n"
    "    if (on <= 0.0) continue;\n"
    // its own plane: along it (u) and across (w), the head at u -0.34; the twirl (less away from the head), then the spine's bend
    "    float2 l = turn(q - (c + 0.25 + 0.5 * h.xy), (0.5 - k.x) * 0.9);\n"
    "    if (k.y < 0.5) l.y = -l.y;\n"
    "    float2 hd = l - float2(-0.34, 0.10);\n"
    "    float tw = frac(k.y * 7.3);\n"
    "    l = turn(hd, (0.2 + 2.0 * tw * tw) * exp(-dot(hd, hd) / 0.06)) + float2(-0.34, 0.10);\n"
    "    float u = l.x, w = l.y - (0.25 + 0.5 * frac(k.z * 5.7)) * (u - 0.15) * (u - 0.15) + 0.06;\n"
    "    float aw = abs(w), off = h.z * 17.0;\n"
    "    if (abs(u) > 0.75 || aw > 0.6) continue;\n"
    // nr how long the strands are here; pl the plume, tl the tail
    "    float fan = u + 0.9 * sign(w) * pow(max(aw, 1e-5), 0.75);\n"
    "    float nr = wr(fan * cell / 13.0 + off, 0.3, w * cell / 40.0);\n"
    "    float kind = smoothstep(0.35, 0.65, frac(h.z * 91.7));\n"
    "    float ends = smoothstep(-0.62, -0.30, u) * (1.0 - smoothstep(0.15, 0.62, u));\n"
    "    float pl = (w > 0.0 ? exp(-w / (0.06 + 0.34 * nr * ends) * 1.2) : exp(w / 0.05)) * ends;\n"
    "    float wd = lerp(0.14, 0.05, smoothstep(-0.45, 0.5, u)) * (0.7 + 0.6 * nr);\n"
    "    float tl = (exp(-aw * aw / (wd * wd)) * 0.75 + 0.4 * exp(-aw / wd * 0.6)) * smoothstep(-0.62, -0.25, u) * (1.0 - smoothstep(-0.25, 0.68, u));\n"
    "    float e = lerp(pl, tl, kind) * (1.0 - smoothstep(0.35, 0.6, aw));\n"
    "    if (e <= 0.02) continue;\n"
    // the fibres: the plume's along its strands, the tail's along its spine, soft breaks across both; the finest evened far off
    "    float fp = kind < 1.0 ? wr(fan * cell / 8.0 + off, 0.6, w * cell / 34.0) + wr(fan * cell / 2.6 + off, 0.8, w * cell / 17.0) : 0.0;\n"
    "    float ft = kind > 0.0 ? wr(u * cell / 40.0 + off, 0.15, w * cell / 9.0) + wr(u * cell / 21.0 + off, 0.45, w * cell / 2.4) : 0.0;\n"
    "    float4 g4 = nz(float3(u * cell / 9.0 + off, 0.7, w * cell / 3.0));\n"
    "    float g = lerp(st(g4.g * 0.625 + g4.b * 0.25 + g4.a * 0.125, 0.30, 0.70), 0.5, saturate((t - 14.0) / 25.0));\n"
    "    float f = (lerp(fp, ft, kind) + wr(x.x / 19.0, 0.35, x.y / 19.0) + g) * 0.25;\n"
    "    float a = saturate(e * 1.45 - 1.15 * (1.0 - f));\n"
    "    left *= 1.0 - saturate(a * a * (3.0 - 2.0 * a) * (0.55 + 0.45 * f) * on * 0.95);\n"
    "  }\n"
    "  return 1.0 - left;\n"
    "}\n"
    "float4 wisps(float3 u, float mu, float3 sunl, float3 skym) {\n"
    "  float t = shell(u.y, 9.0);\n"
    "  float2 x = u.xz * t + float2(40.0, 17.0) + (g_below ? float2(61.0, -37.0) : float2(0.0, 0.0)), s = float2(x.x * 0.765 + x.y * 0.644, x.y * 0.765 - x.x * 0.644);\n"
    "  float bz = s.y + 20.0 * sin(s.x / 55.0 + s.y / 90.0) + 6.0 * sin(s.x / 23.0 - s.y / 41.0 + 1.3);\n"
    "  float e = wr(s.x / 90.0, 0.2 + frame.w, bz / 45.0) * 0.6 + wr(s.x / 37.0, 0.9 + 2.0 * frame.w, bz / 17.0) * 0.4;\n"
    "  float4 n3 = nz(float3(s.x / 23.0, 0.77, bz / 0.61));\n"
    "  float f1 = wr(s.x / 83.0, 0.55, bz / 4.3), f2 = wr(s.x / 37.0 + e * 0.1, 0.11, bz / 1.45);\n"
    "  float f3 = st(n3.g * 0.625 + n3.b * 0.25 + n3.a * 0.125, 0.30, 0.70);\n"
    "  f2 = lerp(f2, 0.5, saturate((t - 20.0) / 25.0)), f3 = lerp(f3, 0.5, saturate((t - 8.0) / 12.0));\n"
    "  float f = f1 * 0.3 + f2 * 0.35 + f3 * 0.35;\n"
    "  float comb = saturate((e - (0.65 - 0.25 * min(frame.z, 1.5)) - 0.45 * (1.0 - f)) / 0.5);\n"
    "  comb = comb * comb * (3.0 - 2.0 * comb) * lerp(0.3, 1.0, f) * 0.85 * saturate(frame.z * 5.0);\n"
    "  float2 w = float2(s.x + 5.0 * sin(s.y / 31.0 + 1.0) + 1.6 * sin(s.y / 11.3 + s.x / 17.0),\n"
    "  s.y + 7.0 * sin(s.x / 43.0 + s.y / 90.0) + 1.4 * sin(s.x / 9.7 - s.y / 15.0 + 2.0));\n"
    "  float big = streaks(w, t, 26.0, 11, frame.z);\n"
    "  float few = streaks(float2(w.x * 0.8 + w.y * 0.6, w.y * 0.8 - w.x * 0.6), t, 12.0, 12, frame.z * 0.8) * exp(-t * t / 1444.0);\n"
    "  float a = (1.0 - (1.0 - big) * (1.0 - 0.9 * few) * (1.0 - comb)) * exp(-t / 70.0) * smoothstep(0.0, 0.1, u.y);\n"
    "  return float4(sunl * (0.8 + 0.25 * hg(mu, 0.6)) * 0.8 + skym * 0.4, a);\n"
    "}\n"
    "float4 march(float3 d, float2 px) {\n"
    "  float3 u = float3(d.x, -d.y, d.z); // y up\n"
    "  float sg = 1.0; // -1 under the camera: the ray, the sun and the shell's up are all turned over (g_below)\n"
    "  g_below = false;\n"
    "  if (u.y > 0.0 && below.y > 0.5) return float4(0, 0, 0, 1);\n"
    "  if (u.y <= 0.0) {\n"
    "    if (below.x < 0.5 || u.y == 0.0) return float4(0, 0, 0, 1);\n"
    "    g_below = true, sg = -1.0, u.y = -u.y;\n"
    "  }\n"
    "  uint n = (uint)info.z;\n"
    "  float b = bearing(d);\n"
    "  float3 dm = dome(-d.y, b, n).rgb;\n"
    "  float t0 = shell(u.y, layer.x), t1 = min(shell(u.y, layer.y), t0 + 30.0);\n"
    "  int steps = (int)lerp(56.0, 28.0, saturate(u.y * 1.5));\n"
    "  float dt = (t1 - t0) / steps;\n"
    "  float j = frac(52.9829189 * frac(dot(px + frame.x * 5.588238, float2(0.06711056, 0.00583715))));\n"
    "  float3 L = normalize(float3(sun.x, -sun.y, sun.z));\n"
    "  float up = saturate(L.y * 4.0 + 0.3); // (the hour's: the real sun's height)\n"
    // the shell under the camera is seen from above, its sunlit tops toward the camera: with the sun high it's a white
    // blow-out, so it takes less of the sun's light the higher the sun is (below.z of it overhead, all of it at the horizon)
    "  float lo = g_below ? lerp(1.0, saturate(below.z), saturate(L.y)) : 1.0;\n"
    "  L.y *= sg;\n"
    "  float mu = dot(u, L);\n"
    // the light: the sky's mean (its zenith and a low ring) says how bright the hour is, the game's sun or moon only its
    // colour (how strong the game makes its light isn't how bright a cloud in it looks)
    "  float3 skym = dome(1.0, b, n).rgb * 0.5 + dome(0.15, b, n).rgb * 0.5;\n"
    "  float lum = dot(skym, float3(0.2126, 0.7152, 0.0722)), sm = max(suncol.r, max(suncol.g, suncol.b));\n"
    "  float3 sunl = (sm > 0.02 ? lerp(suncol.rgb / sm, 1.0, 0.3) : 1.0) * min(lum * 2.2, 1.0) * up * lo;\n"
    // the shade's light: the sky's, greyer and lifted (a cloud's own lit parts and the ground light its shade too)
    "  float3 shade = skym * 0.75 + lum * 0.35 + sunl * 0.12;\n"
    "  float alb = lerp(1.0, 0.55, cloud.y), ext = layer.z;\n"
    "  float3 S = 0.0;\n"
    "  float T = 1.0;\n"
    "  [loop] for (int k = 0; k < steps; ++k) {\n"
    "    float3 p = u * (t0 + (k + j) * dt);\n"
    "    float den = density(p, true);\n"
    "    if (den <= 0.003) continue;\n"
    // toward the light: 6 steps, each 1.7 times the last (1.4 km in all), each at its own place in its step (no terraces)
    "    float od = 0.0, at = 0.0, jl = frac(j * 7.31 + k * 0.618);\n"
    "    [unroll] for (int m = 0; m < 6; ++m) {\n"
    "      float seg = 0.04 * pow(1.7, m);\n"
    "      at += seg;\n"
    "      od += density(p + L * (at - seg * jl), false) * ext * seg;\n"
    "    }\n"
    "    float h = saturate((altitude(p) - layer.x) / (layer.y - layer.x));\n"
    // light scattered many times (Hillaire): each next lobe weaker, its shade shallower, its forward peak half as sharp
    // (and no more than 3: the glare round the sun through thin cloud stays a rim, not a white sky)
    "    float ms = 0.0, ka = 0.65, kb = 1.0, kc = 1.0;\n"
    "    [unroll] for (int o = 0; o < 4; ++o) {\n"
    "      ms += ka * lerp(min(hg(mu, 0.75 * kc), 3.0), hg(mu, -0.2 * kc), 0.4) * exp(-od * kb);\n"
    "      ka *= 0.6, kb *= 0.35, kc *= 0.5;\n"
    "    }\n"
    // powder (Schneider): a cloud's sunlit skin, seen from away from the sun, a little darker
    "    float pw = lerp(1.0, 1.0 - exp(-od * 1.5 - den * 2.0), 0.3 * saturate(0.5 - mu * 0.5));\n"
    // the shade's light comes from above: less of it under thick cloud
    "    float ou = (density(p + float3(0, 0.12 * sg, 0), false) * 0.12 + density(p + float3(0, 0.4 * sg, 0), false) * 0.3) * ext;\n"
    "    float3 amb = shade * lerp(0.8, 1.15, sqrt(h)) * lerp(0.6, 1.0, exp(-ou * 0.15));\n"
    "    float3 Ls = (sunl * ms * pw + amb) * alb;\n"
    "    float dT = exp(-den * ext * dt);\n"
    "    S += T * Ls * (1.0 - dT);\n"
    "    T *= dT;\n"
    "    if (T < 0.01) break;\n"
    "  }\n"
    // far ones go the sky's colour; none right at the horizon; the wisps behind them; the brightest roll off toward white
    // (a shoulder from 0.8 that never turns down)
    "  float f = (1.0 - exp(-t0 / 24.0)) * 0.9, edge = smoothstep(0.0, 0.03, u.y);\n"
    "  S = lerp(S, (1.0 - T) * dm, f) * edge;\n"
    "  T = lerp(1.0, T, edge);\n"
    "  if (frame.z > 0.0 && (!g_below || below.w > 0.5)) {\n"
    "    float4 wi = wisps(u, mu, sunl, skym);\n"
    // under the camera they drift over the deck's tops (behind it they'd show in its gaps alone), never darker than the
    // tops' shade (with little of the sun, sky.clouds.below.sun, they'd be grey lines on white)
    "    if (g_below) S = lerp(S, max(wi.rgb, shade * 1.15), wi.a);\n"
    "    else S += T * wi.a * wi.rgb;\n"
    "    T *= 1.0 - wi.a;\n"
    "  }\n"
    "  float mx = max(S.r, max(S.g, S.b));\n"
    "  if (mx > 0.8) S *= (0.8 + 0.2 * (1.0 - exp(-(mx - 0.8) / 0.2))) / mx;\n"
    "  return float4(S, T);\n"
    "}\n"
    "float4 cloud_ps(FO i) : SV_Target {\n"
    "  float3 d = ray(i.uv);\n"
    "  float4 c = march(d, i.pos.xy);\n"
    "  if (frame.y <= 0.0) return c;\n"
    // the frame before's at the same direction: kept unless it was off its layer
    "  float4 cp = 1000.0 * d.x * prevm[0] + 1000.0 * d.y * prevm[1] + 1000.0 * d.z * prevm[2] + prevm[3];\n"
    "  if (cp.w <= 0.0) return c;\n"
    "  float2 pn = cp.xy / cp.w + info.xy, puv = float2(pn.x * 0.5 + 0.5, 0.5 - pn.y * 0.5);\n"
    "  if (any(puv < 0.0) || any(puv > 1.0)) return c;\n"
    "  return lerp(c, tx2[ti[0].y].SampleLevel(smp[si[0].x], puv, 0), frame.y);\n"
    "}\n"
    "float4 sky_ps(FO i) : SV_Target {\n"
    "  if (sun.w > 0.5 && tx2[ti[0].y].Load(int3(i.pos.xy, 0)).r < 1.0) discard; // drawn before the sky: the depth isn't as cleared\n"
    "  float3 d = ray(i.uv);\n"
    "  float s = -d.y; // the game's y points down\n"
    "  uint n = (uint)info.z;\n"
    "  bool sheet = info.w > 0.5;\n"
    "  if (n < 2 || (!sheet && (s < ring[0].x || s > ring[n - 1].x))) discard; // where the dome drew nothing\n"
    "  float4 dm = dome(s, bearing(d), n);\n"
    "  if (!sheet) return dm;\n"
    // the clouds' layer, its texels about it weighed in (1 2 1 each way): each pixel's march starts at its own depth (j), a
    // grain the frames before even out and the upscaler after them - which a moving camera stops, and the grain showed
    "  uint cw, ch;\n"
    "  tx2[ti[0].x].GetDimensions(cw, ch);\n"
    "  float2 tx = 1.0 / float2(cw, ch);\n"
    "  float4 c = 0.0;\n"
    "  [unroll] for (int y = -1; y <= 1; ++y)\n"
    "    [unroll] for (int x = -1; x <= 1; ++x)\n"
    "      c += tx2[ti[0].x].SampleLevel(smp[si[0].x], i.uv + float2(x, y) * tx, 0) * ((2 - abs(x)) * (2 - abs(y)) / 16.0);\n"
    "  return float4(dm.rgb * c.a + c.rgb * cloud.w, dm.a);\n"
    "}\n"
    // the game's sun and moon, drawn alone into a layer of the scene's size (input 0), onto the scene: each pixel less what
    // the clouds before it keep (input 1's alpha: the clouds' layer); added (blended ONE, 1 - alpha)
    "float4 skyobj_ps(FO i) : SV_Target {\n"
    "  float3 o = tx2[ti[0].x].Load(int3(i.pos.xy, 0)).rgb;\n"
    "  return float4(o * tx2[ti[0].y].SampleLevel(smp[si[0].x], i.uv, 0).a, 0.0);\n"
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
    float frame[4];
    float prevm[4][4];
    float layer[4];
    float below[4];
} SkyU;

#define SKY_NOISE_SIDE 528 /* the noise cube's atlas: 8 slices across of 66 texels (64 and a border) */

/* the clouds' passes and layers (sky_build; sky_let_go with the effects' shaders, sky_drop with the device) */
static struct
{
    ID3DBlob *cloud_ps, *noise_ps;
    ID3D12PipelineState *cloud, *noise;
    FxTex cube;      /* the noise cube's atlas (noise_ps) */
    int cube_made;   /* ... drawn */
    FxTex hist[2];   /* the clouds at half the viewport: this frame's and the last's (cloud_ps) */
    int at;          /* hist[at] holds the last */
    uint64_t serial; /* the frame it was drawn (0 none) */
    float prev_inv[16];
    GfxTex* rt;          /* the target this frame's clouds went into (gfx_sky), NULL none */
    float vp[4];         /* ... and the viewport */
    GfxTex* obj;         /* the game's sun and moon this frame, alone (sky_obj_draw), till laid on the scene (sky_obj_lay) */
    uint64_t obj_serial; /* the frame it holds (0 none) */
} g_sk;

/* fx_build, after the sky's own shader: the clouds' (without them, the sky has none) */
static void sky_build(void)
{
    if (!g_fx.truesky)
        return;
    g_sk.cloud_ps = compile(sky_hlsl(), "cloud_ps", "ps_5_1");
    g_sk.noise_ps = compile(sky_hlsl(), "noise_ps", "ps_5_1");
    g_sk.cloud = g_sk.cloud_ps ? fx_make_pso(g_sk.cloud_ps, DXGI_FORMAT_R16G16B16A16_FLOAT) : NULL;
    g_sk.noise = g_sk.noise_ps ? fx_make_pso(g_sk.noise_ps, DXGI_FORMAT_R8G8B8A8_UNORM) : NULL;
    if (!g_sk.cloud || !g_sk.noise)
        fprintf(stderr, "[recomp] gfx: the sky's clouds didn't compile; the sky is drawn without them\n");
}

static void sky_let_go(void)
{
    if (g_sk.cloud_ps)
        ID3D10Blob_Release(g_sk.cloud_ps), g_sk.cloud_ps = NULL;
    if (g_sk.noise_ps)
        ID3D10Blob_Release(g_sk.noise_ps), g_sk.noise_ps = NULL;
    if (g_sk.cloud)
        defer((IUnknown*)g_sk.cloud, NULL, -1), g_sk.cloud = NULL;
    if (g_sk.noise)
        defer((IUnknown*)g_sk.noise, NULL, -1), g_sk.noise = NULL;
}

static void fx_tex_drop(FxTex* t);
static void sky_drop(void)
{
    fx_tex_drop(&g_sk.cube), fx_tex_drop(&g_sk.hist[0]), fx_tex_drop(&g_sk.hist[1]);
    g_sk.cube_made = 0, g_sk.serial = 0;
    if (g_sk.obj)
        gfx_tex_destroy(g_sk.obj), g_sk.obj = NULL;
    g_sk.obj_serial = 0, g_sk.rt = NULL;
}

/* the clouds into hist[] (their layer this frame: its heap slot), or -1 for none */
static int sky_clouds(SkyU* u, const GfxSky* s, const D3D12_VIEWPORT* v, uint32_t tw, uint32_t th)
{
    if (!s->clouds || !g_sk.cloud || !g_sk.noise)
        return -1;
    if (g_sk.serial == g_serial) /* drawn already this frame (a second sky): the same */
        return g_sk.hist[g_sk.at].srv;
    const ID3D12Resource* was = g_sk.cube.res;
    if (!fx_tex(&g_sk.cube, DXGI_FORMAT_R8G8B8A8_UNORM, SKY_NOISE_SIDE, SKY_NOISE_SIDE))
        return -1;
    if (g_sk.cube.res != was)
        g_sk.cube_made = 0;
    const float full[4] = { 0.0f, 0.0f, (float)SKY_NOISE_SIDE, (float)SKY_NOISE_SIDE };
    if (!g_sk.cube_made)
    {
        fx_state(&g_sk.cube, D3D12_RESOURCE_STATE_RENDER_TARGET);
        fx_draw(heap_cpu(&g_rtv, g_sk.cube.rtv), SKY_NOISE_SIDE, SKY_NOISE_SIDE, g_sk.noise, full, NULL, NULL, 0, 0, 0);
        g_sk.cube_made = 1;
    }
    const uint32_t hw = (uint32_t)(v->Width * 0.5f + 0.5f), hh = (uint32_t)(v->Height * 0.5f + 0.5f);
    const ID3D12Resource* had[2] = { g_sk.hist[0].res, g_sk.hist[1].res };
    if (hw < 1 || hh < 1 || !fx_tex(&g_sk.hist[0], DXGI_FORMAT_R16G16B16A16_FLOAT, hw, hh) ||
        !fx_tex(&g_sk.hist[1], DXGI_FORMAT_R16G16B16A16_FLOAT, hw, hh))
        return -1;
    const int keep = g_sk.serial && g_sk.serial + 1 == g_serial && had[0] == g_sk.hist[0].res && had[1] == g_sk.hist[1].res;
    u->frame[0] = (float)(g_serial % 1024u), u->frame[1] = keep ? 0.9f : 0.0f, u->frame[2] = s->cloud_high, u->frame[3] = s->cloud_phase;
    if (!keep || !mat_inverse(&u->prevm[0][0], g_sk.prev_inv))
        u->frame[1] = 0.0f;
    const int now = g_sk.at ^ 1;
    fx_state(&g_sk.cube, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    fx_state(&g_sk.hist[g_sk.at], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    fx_state(&g_sk.hist[now], D3D12_RESOURCE_STATE_RENDER_TARGET);
    const Alloc a = ring(sizeof *u, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    if (!a.cpu)
        return -1;
    memcpy(a.cpu, u, sizeof *u);
    ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(list(), ROOT_U, a.gpu);
    const int32_t in[2] = { g_sk.cube.srv, g_sk.hist[g_sk.at].srv };
    const float vp[4] = { 0.0f, 0.0f, (float)hw, (float)hh };
    fx_draw(heap_cpu(&g_rtv, g_sk.hist[now].rtv), hw, hh, g_sk.cloud, vp, NULL, in, 2, 0, 0);
    fx_state(&g_sk.hist[now], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    g_sk.at = now, g_sk.serial = g_serial;
    memcpy(g_sk.prev_inv, s->inv, sizeof g_sk.prev_inv);
    (void)tw;
    (void)th;
    return g_sk.hist[now].srv;
}

/* gfx.h gfx_sky_copy: the target copied just after the sky is drawn, while asked for (the frame it was last asked in, and
 * SKY_COPY_FOR after: water that comes and goes as the camera turns has it from its first frame) */
#define SKY_COPY_FOR 300
static struct
{
    GfxTex* tex;
    uint64_t serial, asked;
} g_skyc;

static void sky_copy_take(void)
{
    if (!g_skyc.asked || g_serial > g_skyc.asked + SKY_COPY_FOR)
        return;
    if (!g_skyc.tex || g_skyc.tex->w != g_rt->w || g_skyc.tex->h != g_rt->h || g_skyc.tex->dxfmt != g_rt->dxfmt)
    {
        gfx_tex_destroy(g_skyc.tex);
        g_skyc.tex = gfx_tex_create(GFX_TEX_2D, g_rt->fmt, g_rt->w, g_rt->h, 1, GFX_USE_SAMPLE);
    }
    if (!g_skyc.tex || g_skyc.tex->srv < 0)
        return;
    gfx_copy(g_rt, 0, 0, 0, 0, g_rt->w, g_rt->h, g_skyc.tex, 0, 0, 0, 0);
    g_skyc.serial = g_serial;
}

GfxTex* gfx_sky_copy(int want)
{
    if (want)
        g_skyc.asked = g_serial;
    return g_skyc.tex && g_skyc.serial && g_skyc.serial + 1 >= g_serial ? g_skyc.tex : NULL;
}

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
    u.info[0] = s->jitter[0], u.info[1] = s->jitter[1], u.info[2] = (float)s->nrings;
    for (uint32_t r = 0; r < s->nrings; ++r)
    {
        u.rings[r][0] = s->ring[r];
        memcpy(u.col[r * GFX_SKY_BEARINGS], s->color[r], sizeof s->color[r]);
    }
    u.cloud[0] = s->cloud_cover, u.cloud[1] = s->cloud_dark;
    u.cloud[2] = 1.0f / (s->cloud_size > 0.05f ? s->cloud_size : 0.05f), u.cloud[3] = s->cloud_bright;
    memcpy(u.cloud2, s->cloud_wind, sizeof s->cloud_wind);
    memcpy(u.sun, s->sun_dir, sizeof s->sun_dir);
    memcpy(u.suncol, s->sun_col, sizeof s->sun_col);
    const float hgt = s->cloud_height > 0.1f ? s->cloud_height : 0.1f;
    u.layer[0] = 1.2f * hgt, u.layer[1] = 3.6f * hgt, u.layer[2] = 45.0f; /* extinction: crisp edges (a cloud's ~20 m free path) */
    u.layer[3] = s->cloud_type;
    u.below[0] = s->cloud_below, u.below[1] = s->cloud_hide, u.below[2] = s->cloud_below_sun, u.below[3] = s->cloud_below_wisps;
    const int part_was = gpu_part_cur();
    gpu_part(GP_TRUESKY);
    uint32_t tw, th;
    level_size(g_rt, 0, &tw, &th);
    const D3D12_VIEWPORT v = viewport_for(s->vp);
    const int clouds = sky_clouds(&u, s, &v, tw, th);
    u.info[3] = clouds >= 0 ? 1.0f : 0.0f;
    GfxTex* z = s->behind ? depth_attachment() : NULL; /* what's drawn already is kept, by the depth it wrote */
    if (z && z->srv < 0)
        z = NULL;
    u.sun[3] = z ? 1.0f : 0.0f;
    const Alloc a = ring(sizeof u, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    if (!a.cpu)
    {
        gpu_part(part_was);
        return 0;
    }
    memcpy(a.cpu, &u, sizeof u);
    tex_state(g_rt, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float vp[4] = { v.TopLeftX, v.TopLeftY, v.Width, v.Height };
    if (z)
        tex_state(z, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(list(), ROOT_U, a.gpu); /* (fx_draw sets none: u is NULL) */
    const int32_t in[2] = { clouds, z ? z->srv : -1 };
    fx_draw(target_view(g_rt, 0, 0), tw, th, g_fx.by_fmt[fmt].sky, vp, NULL, in, 2, 0, 0);
    sky_copy_take(); /* (the water's sky: gfx_sky_copy) */
    g_sk.rt = clouds >= 0 ? g_rt : NULL; /* what the sun and moon, and the god rays, take the clouds from */
    memcpy(g_sk.vp, vp, sizeof vp);
    gpu_part(part_was);
    return 1;
}

/* The clouds' layer over this scene target this frame (its alpha: what they keep of the sky behind), or -1: the god rays
 * start from the clear sky alone (fx_raymask) */
static int32_t sky_layer(const GfxTex* color)
{
    return g_sk.serial == g_serial && g_sk.rt && color == g_sk.rt ? g_sk.hist[g_sk.at].srv : -1;
}

/* draw_one: the game's sun or moon (GfxDraw.sky_obj) into the scene this frame's clouds are in. The game draws it after the
 * world, over the sky: over the clouds. So it's drawn alone into a layer of its own instead, against the scene's depth as it
 * is (the world covers it as before), for sky_obj_lay. 0: not taken (no clouds in this target, no pipeline), drawn as it is */
static int sky_obj_draw(const GfxDraw* d)
{
    GfxTex* rt = g_rt;
    if (sky_layer(rt) < 0 || g_rt_face || g_rt_level)
        return 0;
    const int fmt = fx_by_fmt(rt->dxfmt);
    if (fmt < 0 || !g_fx.by_fmt[fmt].skyobj)
        return 0;
    if (g_sk.obj && (g_sk.obj->w != rt->w || g_sk.obj->h != rt->h || g_sk.obj->fmt != rt->fmt))
        gfx_tex_destroy(g_sk.obj), g_sk.obj = NULL, g_sk.obj_serial = 0;
    if (!g_sk.obj)
        g_sk.obj = gfx_tex_create(GFX_TEX_2D, rt->fmt, rt->w, rt->h, 1, GFX_USE_RT);
    if (!g_sk.obj || g_sk.obj->srv < 0)
        return 0;
    if (g_sk.obj_serial != g_serial)
    {
        static const float black[4] = { 0, 0, 0, 0 };
        tex_state(g_sk.obj, D3D12_RESOURCE_STATE_RENDER_TARGET);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list(), target_view(g_sk.obj, 0, 0), black, 0, NULL);
        g_sk.obj_serial = g_serial;
    }
    GfxTex* seen = g_sk.obj->depth_seen;
    g_rt = g_sk.obj, g_targets_bound = 0;
    draw_encode(d);
    g_sk.obj->depth_seen = seen;
    g_rt = rt, g_targets_bound = 0;
    return 1;
}

/* gfx_scene_done, before anything takes the scene: the sun and moon's layer onto it, each pixel less what the clouds keep.
 * The clouds' layer over this scene (sky_layer), for the god rays */
static int32_t sky_obj_lay(GfxTex* color)
{
    const int32_t layer = color ? sky_layer(color) : -1;
    if (g_sk.obj_serial != g_serial || !g_sk.obj)
        return layer;
    g_sk.obj_serial = 0; /* once */
    const int fmt = layer >= 0 ? fx_by_fmt(color->dxfmt) : -1;
    if (fmt < 0 || !g_fx.by_fmt[fmt].skyobj)
        return layer;
    const Alloc a = ring(sizeof(SkyU), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT); /* (the pass reads none of it) */
    if (!a.cpu)
        return layer;
    memset(a.cpu, 0, sizeof(SkyU));
    const int part_was = gpu_part_cur();
    gpu_part(GP_TRUESKY);
    tex_state(g_sk.obj, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    fx_state(&g_sk.hist[g_sk.at], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    tex_state(color, D3D12_RESOURCE_STATE_RENDER_TARGET);
    ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(list(), ROOT_U, a.gpu);
    const int32_t in[2] = { g_sk.obj->srv, layer };
    fx_draw(target_view(color, 0, 0), color->w, color->h, g_fx.by_fmt[fmt].skyobj, g_sk.vp, NULL, in, 2, 0, 0);
    gpu_part(part_was);
    return layer;
}
