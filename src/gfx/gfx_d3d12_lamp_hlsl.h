/* gfx_d3d12_lamp_hlsl.h: the light the lamp lights and the spell lights give (gfx_d3d12.c lamp_layer), their part of the effects'
 * HLSL (FX_HLSL_3: after RT_TRACE_HLSL, whose walk their shadows are traced by), Direct3D 12's.
 *
 * fx_lamp: the light on each texel of a layer half the scene's size each way (rgb; a the surface's distance, 0 the sky), from
 * u.slight and u.llight in the colours fx_els keeps (input 8). What stands in a light's way is found in the world: a ray from
 * the surface to the light through the tree of the zone's meshes (gfx_d3d12_rt.h), any hit ending it, so a shadow has the true
 * shape of what casts it, off the screen too, and is the same from any camera. Marched through the depth instead (2026-11-30) a
 * coffin's shadow was a saw of steps that moved as the camera did. The light is a disc (u.llc3.x its radius), the ray to one of
 * 16 points on it by the texel's place in a 4 x 4 block; fx_lampb averages whole blocks, so each texel has all 16: a penumbra
 * that widens with the distance from what casts it, with no grain. The characters aren't in the tree: sl_maps, each drawn from the
 * light into a map (gfx_d3d12_lamp_maps.h), or sl_chars, a capsule, only with no map at all (u.llc3.w 0). With no tree (a
 * zone not read yet) the depth is marched as it was. The grass casts nothing and is no surface of its own: VanaCore's is left
 * out (input 9 is the depth before it) and takes the ground's light, the game's is passed by (g_nocut). Each blade in the wind
 * took a shadow and threw one, and the ground flickered (Crawlers' Nest, 2026-12-01).
 *
 * fx_lampb: a 4 x 4 block's average along the surface, twice (fdir: -2..1, then -1..2, which centres it). */
#pragma once

#define FX_LAMP_HLSL \
    "#ifdef ZL_LATE\n" \
    /* a layer texel's scene pixel */ \
    "float2 ll_px(float2 p) { return u.vp.xy + floor((floor(p) + 0.5) * u.vp.zw / u.llc3.yz) + 0.5; }\n" \
    /* sl_chars: how much of a light gets past the characters (u.lchar), from the pixel P along dv to the light. Each is an \
     * upright capsule on its feet, 5.2 radii tall; the way's nearest approach to its middle line says how far inside the \
     * body's width it passes, its edge as wide as a light of u.llc3.x's radius makes it. Not one the light itself is at (the \
     * caster of a spell) */ \
    "float sl_chars(float3 P, float3 dv, uint done) {\n" \
    "  float vis = 1.0, a = dot(dv, dv);\n" \
    "  [loop] for (uint c = 0; c < 16; ++c) {\n" \
    "    float4 C = u.lchar[c];\n" \
    "    if (C.w <= 0.0 || (done & (1u << c)) != 0u) continue;\n" \
    "    float3 d2 = u.up.xyz * (C.w * 3.2), r = P - (C.xyz + u.up.xyz * C.w), le = r + dv;\n" \
    "    float e = dot(d2, d2);\n" \
    "    if (length(le - d2 * saturate(dot(le, d2) / e)) < C.w + 1.0) continue;\n" \
    "    float f = dot(d2, r), g = dot(dv, r), b = dot(dv, d2), den = a * e - b * b;\n" \
    "    float sn = den > 1e-6 ? saturate((b * f - g * e) / den) : 0.0;\n" \
    "    float tn = saturate((b * sn + f) / e);\n" \
    "    sn = saturate((b * tn - g) / max(a, 1e-6));\n" \
    "    float dist = length(r + dv * sn - d2 * tn), pen = min(0.1 * C.w + u.llc3.x * sn / max(1.0 - sn, 0.15), 2.5 * C.w);\n" \
    "    vis *= smoothstep(C.w - pen, C.w + pen, dist);\n" \
    "  }\n" \
    "  return vis;\n" \
    "}\n" \
    /* sl_maps: how much of light k (at L) gets past the characters the map has a square for with it (input 11; done: which, a bit \
     * each): the pixel v from the light, j to one point of the light's disc. The way to that point is taken where it passes the body, \
     * so the shadow is sharp at the feet and softer away from them; the square's axes and planes as lamp_tile_matrix has them (no \
     * wider than LAMP_KMIN 0.35, its near plane no nearer than LAMP_NEAR 0.05); its place and size as lamp_tile_rect has them (the \
     * first LAMP_BIG 8 of 512, the next 32 of 256), its strength the code's fraction (0.25 none, 0.75 whole) */ \
    "float sl_maps(uint k, float3 L, float3 v, float3 j, out uint done) {\n" \
    "  float vis = 1.0;\n" \
    "  done = 0u;\n" \
    "  [loop] for (uint s = 0; s < 40; ++s) {\n" \
    "    float cv = u.lsm[s >> 2][s & 3];\n" \
    "    if (!(cv > 0.5)) break;\n" \
    "    uint code = uint(cv);\n" \
    "    if (((code - 1u) >> 4) != k) continue;\n" \
    "    uint c = (code - 1u) & 15u;\n" \
    "    done |= 1u << c;\n" \
    "    float4 C = u.lchar[c];\n" \
    "    float3 a = C.xyz + u.up.xyz * (C.w * 2.6) - L;\n" \
    "    float d = length(a), R = C.w * 4.2;\n" \
    "    a /= d;\n" \
    "    float w = dot(v, a), n = max(d - R, 0.05), f = d + R;\n" \
    "    if (w <= n) continue;\n" \
    "    float3 up = u.up.xyz, x = v + (j - v) * saturate((w - d) / w);\n" \
    "    float3 r = normalize(cross(abs(dot(a, up)) > 0.9 ? up.yzx : up, a));\n" \
    "    float kk = max(sqrt(max(d * d - R * R, 0.0)) / R, 0.35);\n" \
    "    float2 q = float2(dot(x, r), dot(x, cross(a, r))) * kk / max(dot(x, a), 1e-3);\n" \
    "    if (any(abs(q) >= 0.995)) continue;\n" \
    "    float z = min(f / (f - n) * (1.0 - n / w), 0.99999), str = saturate((cv - float(code) - 0.25) * 2.0);\n" \
    "    bool big = s < 8u;\n" \
    "    int sz = big ? 512 : 256;\n" \
    "    int2 o = big ? int2(s & 3u, s >> 2) * 512 : int2(((s - 8u) & 7u) * 256, 1024 + ((s - 8u) >> 3) * 256);\n" \
    "    float2 at = (q * float2(0.5, -0.5) + 0.5) * float(sz) - 0.5, fr = frac(at);\n" \
    "    int2 b = int2(floor(at));\n" \
    "    float4 g;\n" \
    "    [unroll] for (int t = 0; t < 4; ++t)\n" \
    "      g[t] = texel(11, clamp(b + int2(t & 1, t >> 1), int2(0, 0), int2(sz - 1, sz - 1)) + o).r >= z ? 1.0 : 0.0;\n" \
    "    vis *= lerp(1.0, lerp(lerp(g.x, g.y, fr.x), lerp(g.z, g.w, fr.x), fr.y), str);\n" \
    "  }\n" \
    "  return vis;\n" \
    "}\n" \
    /* the world between a surface and a light by the scene's depth, with no tree to trace: 24 even steps */ \
    "float sl_march(float3 P, float3 dv, float R) {\n" \
    "  float3 leg = dv * (1.0 / 25.0);\n" \
    "  float occ = 0.0;\n" \
    "  [loop] for (int s = 1; s <= 24; ++s) {\n" \
    "    float3 at = sl_px(P + leg * float(s));\n" \
    "    if (any(at.xy < u.vp.xy + 1.0) || any(at.xy >= u.vp.xy + u.vp.zw - 1.0)) continue;\n" \
    "    if (u.llc2.z > 0.0 && texel(10, int2(at.xy)).r > 0.5) continue;\n" \
    "    float zs = view_z(texel(9, int2(at.xy)).r);\n" \
    "    if (zs == 0.0) continue;\n" \
    "    float thick = at.z - zs * u.hand.x, bias = 0.1 + 0.012 * at.z;\n" \
    "    occ = max(occ, saturate((thick - bias) / (2.0 * bias)) * saturate((0.5 * R - thick) / (0.1 * R)));\n" \
    "  }\n" \
    "  return 1.0 - occ;\n" \
    "}\n" \
    /* ... by the tree: 0 when the way from ow to tw (the world's) is blocked short of `stop` from its end (the lamp's own holder \
     * isn't in its way). A thing that moves (a door, bit 17) is passed by: the tree has it where it was made */ \
    "float sl_trace(float3 ow, float3 tw, float stop, float t0, uint4 rti) {\n" \
    "  float3 d = tw - ow;\n" \
    "  float len = length(d), tmax = len - stop;\n" \
    "  d /= max(len, 1e-4);\n" \
    "  [loop] for (int n = 0; n < 3; ++n) {\n" \
    "    if (!(tmax > t0 + 0.02)) return 1.0;\n" \
    "    uint ht; float2 hb;\n" \
    "    float t = bvh_trace(ow, d, t0, tmax, rti.y, rti.z, true, ht, hb);\n" \
    "    if (!(t > 0.0)) return 1.0;\n" \
    "    if (rti.z == 0u || (g_bvh.Load(rti.z + ht * 40u + 36u) & 0x20000u) == 0u) return 0.0;\n" \
    "    t0 = t + 0.02;\n" \
    "  }\n" \
    "  return 0.0;\n" \
    "}\n" \
    /* ll_lit: light k on the pixel (P, its normals N and Nl; eased: it's in its own shade by the smooth normal): what it gives (c, with \
      * nothing in its way), how strong a light of c that is (the result; 0 none), and its shadows' share of it (sh) */ \
    "float ll_lit(uint k, float3 P, float4 N, float3 Nl, bool eased, out float3 c, out float3 L, out float sh, out float term, out float nl, out float R) {\n" \
    "  bool lamp = k >= 4u, own = k >= 12u;\n" \
    "  float4 at = float4(0.0, 0.0, 0.0, 0.0), oc = float4(0.0, 0.0, 0.0, 0.0);\n" \
    "  if (lamp) at = u.llight[k - 4u]; else at = u.slight[k];\n" \
    "  if (own) oc = u.lcol[k - 12u];\n" \
    "  float4 set = lamp ? u.llc : u.slc;\n" \
    "  c = float3(0.0, 0.0, 0.0); L = at.xyz; sh = saturate(set.w); term = 1.0; nl = 1.0; R = own ? oc.w : set.z;\n" \
    "  if (at.w <= 0.0 || !(set.x > 0.0)) return 0.0;\n" \
    "  float3 dv = L - P;\n" \
    "  float dd = length(dv);\n" \
    "  if (!(dd < R)) return 0.0;\n" \
    "  float t = dd / R, t2 = t * t, win = saturate(1.0 - t2 * t2);\n" \
    "  if (N.w > 0.0) nl = dot(Nl, dv / max(dd, 1e-4));\n" \
    "  float face = N.w > 0.0 ? lerp(0.35, 1.0, saturate(nl)) : 1.0;\n" \
    "  c = own ? oc.rgb : texel(8, int2(min(k, 11u), 0)).rgb;\n" \
    "  c *= (at.w * (own ? 1.0 : set.y) * face * win * win / (1.0 + 16.0 * t2));\n" \
    /* (too faint to see: no ray for it) */ \
    "  float m = max(c.r, max(c.g, c.b));\n" \
    "  if (!(m > 0.006)) { c = float3(0.0, 0.0, 0.0); return 0.0; }\n" \
    "  float e = smoothstep(0.006, 0.015, m);\n" \
    "  c *= e;\n" \
    /* (turned from the light, by the smooth normal: in its own shade, eased in, and no ray - the polygons' own turning away from \
      * it was a hard edge on each. Not what has none, the grass: a blade faces anywhere, and it went black) */ \
    "  if (eased) term = smoothstep(-0.15, 0.3, nl);\n" \
    "  return m * e;\n" \
    "}\n" \
    "float4 fx_lamp(FO i) : SV_Target {\n" \
    "  float2 px = ll_px(i.pos.xy);\n" \
    "  float z = view_z(texel(9, int2(px)).r);\n" \
    "  if (z == 0.0) return float4(0.0, 0.0, 0.0, 0.0);\n" \
    "  float dist = z * u.hand.x;\n" \
    "  float3 P = view_pos(px, z), sum = float3(0.0, 0.0, 0.0);\n" \
    "  float4 N = normal_depth(9, px, P);\n" \
    "  bool chr = u.llc2.z > 0.0 && texel(10, int2(px)).r > 0.5;\n" \
    /* which way the surface faces for the light: a normal map's normal, else the model's own smooth one, where either leans no \
     * more than its polygon could; the depth's is one per polygon, and lit by it Crawlers' Nest's rocks were flat faces with \
     * hard edges (2026-12-01). lift: how far the smooth surface lies over the polygon (zn_draw) */ \
    "  float3 Nl = N.xyz;\n" \
    "  float lift = 0.0;\n" \
    "  bool smoothed = false;\n" \
    "  if (N.w > 0.0) {\n" \
    "    float4 Ns = normal_det(u.clar.w, px, P);\n" \
    "    if (Ns.w <= 0.0) {\n" \
    "      Ns = smooth_at(px, P);\n" \
    "      if (Ns.w > 0.0) lift = max(LIFT_AT(px).x, 0.0);\n" \
    "    }\n" \
    "    smoothed = Ns.w > 0.0;\n" \
    "    if (smoothed) Nl = normalize(lerp(N.xyz, Ns.xyz, smoothstep(0.0, 0.3, dot(Ns.xyz, N.xyz))));\n" \
    "  }\n" \
    "  float3 m0 = asfloat(g_rtv.Load3(0u)), m1 = asfloat(g_rtv.Load3(16u)), m2 = asfloat(g_rtv.Load3(32u)), m3 = asfloat(g_rtv.Load3(48u));\n" \
    "  uint4 rti = g_rtv.Load4(64u);\n" \
    "  g_nocut = true;\n" \
    "  int2 b4 = int2(i.pos.xy) & 3;\n" \
    "  float by = float(BAYER[b4.y * 4 + b4.x]), dr = u.llc3.x * sqrt((by + 0.5) / 16.0);\n" \
    "  bool people = u.llc2.z > 0.0 && !chr, eased = smoothed && !chr;\n" \
    /* every light, less what the characters and its own turn away from it take: exact. What the world takes of each (w, its part a ray \
      * could take) is left to the rays */ \
    "  float w[36];\n" \
    "  float total = 0.0;\n" \
    "  uint many = 0u;\n" \
    "  float3 c, L;\n" \
    "  float sh, term, nl, R;\n" \
    "  [loop] for (uint k = 0; k < 36; ++k) {\n" \
    "    float m = ll_lit(k, P, N, Nl, eased, c, L, sh, term, nl, R);\n" \
    "    w[k] = 0.0;\n" \
    "    if (!(m > 0.0)) continue;\n" \
    "    float vis = sh > 0.0 ? term : 1.0;\n" \
    "    if (sh > 0.0 && vis > 0.0 && people) {\n" \
    "      float3 dv = L - P, dir = normalize(dv);\n" \
    "      float3 ax = normalize(abs(dir.y) < 0.9 ? cross(dir, float3(0.0, 1.0, 0.0)) : cross(dir, float3(1.0, 0.0, 0.0)));\n" \
    "      float th = by * 2.3999632 + float(k) * 0.7;\n" \
    "      uint done;\n" \
    "      vis *= sl_maps(k, L, -dv, (ax * cos(th) + cross(dir, ax) * sin(th)) * dr, done);\n" \
    "      if (u.llc3.w <= 0.0) vis *= sl_chars(P, dv, done);\n" \
    "    }\n" \
    "    sum += c * (1.0 - sh * (1.0 - vis));\n" \
    "    w[k] = m * sh * vis;\n" \
    "    if (w[k] > 0.002) many++; else w[k] = 0.0;\n" \
    "    total += w[k];\n" \
    "  }\n" \
    /* the rays: one to each light where four or fewer are worth one, else four among them all, each light's share of the four its share \
      * of the light, picked by the texel's place in its 4 x 4 block (fx_lampb averages it whole: 64 rays). A ray to each lit a room of \
      * twenty lamps at 9 ms a frame (Crawlers' Nest, 2026-12-01) */ \
    "  float sel = (float((uint(by) * 7u + 3u) & 15u) + 0.5) / 16.0;\n" \
    "  uint next = 0u;\n" \
    "  [loop] for (uint n = 0; n < min(many, 4u); ++n) {\n" \
    "    uint pick = 36u;\n" \
    "    float share = total * 0.25;\n" \
    "    if (many <= 4u) {\n" \
    "      [loop] while (next < 36u && !(w[next] > 0.0)) ++next;\n" \
    "      pick = next;\n" \
    "      if (pick < 36u) share = w[pick];\n" \
    "      ++next;\n" \
    "    } else {\n" \
    "      float want = (float(n) + sel) * total * 0.25, run = 0.0;\n" \
    "      [loop] for (uint q = 0; q < 36; ++q) {\n" \
    "        run += w[q];\n" \
    "        if (w[q] > 0.0 && run >= want) { pick = q; break; }\n" \
    "      }\n" \
    "    }\n" \
    "    if (pick >= 36u) break;\n" \
    "    float m = ll_lit(pick, P, N, Nl, eased, c, L, sh, term, nl, R);\n" \
    "    float3 dv = L - P, dir = normalize(dv);\n" \
    "    float vis = 1.0;\n" \
    "    if (rti.x != 0u) {\n" \
    "      float3 Nn = N.w > 0.0 ? N.xyz : dir;\n" \
    /* a point of the disc facing the surface, not under the surface's own plane (a torch on its wall: half its disc is in the \
      * wall, and the wall round it was half dark) */ \
    "      float bn = many <= 4u ? by : float((uint(by) + n * 5u) & 15u);\n" \
    "      float3 ax = normalize(abs(dir.y) < 0.9 ? cross(dir, float3(0.0, 1.0, 0.0)) : cross(dir, float3(1.0, 0.0, 0.0)));\n" \
    "      float th = bn * 2.3999632 + float(pick) * 0.7;\n" \
    "      float3 T = L + (ax * cos(th) + cross(dir, ax) * sin(th)) * (u.llc3.x * sqrt((bn + 0.5) / 16.0));\n" \
    /* the ray starts from the smooth surface over the polygon; where the polygon itself is edge-on to the light or turned from it \
      * and the smooth surface isn't, it also passes by what is within a unit: the next polygons of the same curve */ \
    "      float3 O = P + Nn * (0.06 + 0.004 * dist) + Nl * lift;\n" \
    "      float ng = dot(dir, Nn), t0 = 0.02 + (1.0 + 2.0 * lift) * (1.0 - smoothstep(0.0, 0.35, ng)) * smoothstep(0.02, 0.25, nl - ng);\n" \
    "      if (ng > 0.0) T += Nn * max(0.1 - dot(T - O, Nn), 0.0);\n" \
    "      vis = sl_trace(O.x * m0 + O.y * m1 + O.z * m2 + m3, T.x * m0 + T.y * m1 + T.z * m2 + m3, pick >= 4u ? 0.6 : 0.8, t0, rti);\n" \
    "    } else vis = sl_march(P, dv, R);\n" \
    "    sum -= c / max(m, 1e-5) * (share * (1.0 - vis));\n" \
    "  }\n" \
    "  return float4(sum, dist);\n" \
    "}\n" \
    "float4 fx_lampb(FO i) : SV_Target {\n" \
    "  int2 p = int2(i.pos.xy);\n" \
    "  float4 c = texel(0, p);\n" \
    "  if (!(c.a > 0.0)) return c;\n" \
    "  float2 px = ll_px(i.pos.xy);\n" \
    "  float3 P = view_pos(px, c.a * u.hand.x);\n" \
    "  float4 N = normal_depth(9, px, P);\n" \
    "  int2 lo = int2(-2, -2) + fdir().x;\n" \
    "  float tol = 0.04 + 0.006 * c.a, ws = 1e-4;\n" \
    "  float3 sum = c.rgb * ws;\n" \
    "  [loop] for (int n = 0; n < 16; ++n) {\n" \
    "    int2 q = p + lo + int2(n & 3, n >> 2);\n" \
    "    if (any(q < 0) || any(q >= int2(u.llc3.yz))) continue;\n" \
    "    float4 s = texel(0, q);\n" \
    "    if (!(s.a > 0.0)) continue;\n" \
    "    float3 D = view_pos(ll_px(float2(q) + 0.5), s.a * u.hand.x) - P;\n" \
    "    float w = saturate(2.0 - (N.w > 0.0 ? abs(dot(N.xyz, D)) : abs(D.z)) / tol) * saturate(2.0 - abs(D.z) / (0.5 + 0.1 * c.a));\n" \
    "    sum += s.rgb * w, ws += w;\n" \
    "  }\n" \
    "  return float4(sum / ws, c.a);\n" \
    "}\n" \
    "#endif\n"
