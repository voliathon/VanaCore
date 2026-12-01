/* gfx_d3d12_lamp_hlsl.h: the light the lamp lights and the spell lights give (gfx_d3d12.c lamp_layer), their part of the effects'
 * HLSL (FX_HLSL_3: after RT_TRACE_HLSL, whose walk their shadows are traced by), Direct3D 12's.
 *
 * fx_lamp: the light on each texel of a layer half the scene's size each way (rgb; a the surface's distance, 0 the sky), from
 * u.slight and u.llight in the colours fx_els keeps (input 8). What stands in a light's way is found in the world: a ray from
 * the surface to the light through the tree of the zone's meshes (gfx_d3d12_rt.h), any hit ending it, so a shadow has the true
 * shape of what casts it, off the screen too, and is the same from any camera. Marched through the depth instead (2026-11-30) a
 * coffin's shadow was a saw of steps that moved as the camera did. The light is a disc (u.llc3.x its radius), the ray to one of
 * 16 points on it by the texel's place in a 4 x 4 block; fx_lampb averages whole blocks, so each texel has all 16: a penumbra
 * that widens with the distance from what casts it, with no grain. The characters aren't in the tree: sl_chars. With no tree (a
 * zone not read yet) the depth is marched as it was.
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
    "float sl_chars(float3 P, float3 dv) {\n" \
    "  float vis = 1.0, a = dot(dv, dv);\n" \
    "  [loop] for (uint c = 0; c < 8; ++c) {\n" \
    "    float4 C = u.lchar[c];\n" \
    "    if (C.w <= 0.0) continue;\n" \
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
    "float sl_trace(float3 ow, float3 tw, float stop, uint4 rti) {\n" \
    "  float3 d = tw - ow;\n" \
    "  float len = length(d), tmax = len - stop, t0 = 0.02;\n" \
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
    "float4 fx_lamp(FO i) : SV_Target {\n" \
    "  float2 px = ll_px(i.pos.xy);\n" \
    "  float z = view_z(texel(9, int2(px)).r);\n" \
    "  if (z == 0.0) return float4(0.0, 0.0, 0.0, 0.0);\n" \
    "  float dist = z * u.hand.x;\n" \
    "  float3 P = view_pos(px, z), sum = float3(0.0, 0.0, 0.0);\n" \
    "  float4 N = normal_depth(9, px, P);\n" \
    "  bool chr = u.llc2.z > 0.0 && texel(10, int2(px)).r > 0.5;\n" \
    "  float3 m0 = asfloat(g_rtv.Load3(0u)), m1 = asfloat(g_rtv.Load3(16u)), m2 = asfloat(g_rtv.Load3(32u)), m3 = asfloat(g_rtv.Load3(48u));\n" \
    "  uint4 rti = g_rtv.Load4(64u);\n" \
    "  int2 b4 = int2(i.pos.xy) & 3;\n" \
    "  float by = float(BAYER[b4.y * 4 + b4.x]), dr = u.llc3.x * sqrt((by + 0.5) / 16.0);\n" \
    "  [loop] for (uint k = 0; k < 36; ++k) {\n" \
    "    bool lamp = k >= 4u;\n" \
    "    float4 L = float4(0.0, 0.0, 0.0, 0.0);\n" \
    "    if (lamp) L = u.llight[k - 4u]; else L = u.slight[k];\n" \
    "    float4 set = lamp ? u.llc : u.slc;\n" \
    "    if (L.w <= 0.0 || !(set.x > 0.0)) continue;\n" \
    "    float3 dv = L.xyz - P;\n" \
    "    bool own = k >= 12u;\n" \
    "    float4 oc = float4(0.0, 0.0, 0.0, 0.0);\n" \
    "    if (own) oc = u.lcol[k - 12u];\n" \
    "    float dd = length(dv), R = own ? oc.w : set.z;\n" \
    "    if (!(dd < R)) continue;\n" \
    "    float3 dir = dv / max(dd, 1e-4);\n" \
    "    float t = dd / R, t2 = t * t, win = saturate(1.0 - t2 * t2);\n" \
    "    float face = N.w > 0.0 ? lerp(0.35, 1.0, saturate(dot(N.xyz, dir))) : 1.0;\n" \
    "    float3 c = own ? oc.rgb : texel(8, int2(min(k, 11u), 0)).rgb;\n" \
    "    c *= (L.w * set.y * face * win * win / (1.0 + 16.0 * t2));\n" \
    /* (a spell's is laid by the lamps' gain, fx_elc, which gives back what Dark interiors took: not for it) */ \
    "    if (!lamp) c /= max(u.llc2.x, 1.0);\n" \
    /* (too faint to see: no ray for it) */ \
    "    float m = max(c.r, max(c.g, c.b));\n" \
    "    if (!(m > 0.006)) continue;\n" \
    "    c *= smoothstep(0.006, 0.015, m);\n" \
    "    if (set.w > 0.0) {\n" \
    "      float3 Nn = N.w > 0.0 ? N.xyz : dir;\n" \
    "      float vis = 1.0;\n" \
    "      if (rti.x != 0u) {\n" \
    /* a point of the disc facing the surface, not under the surface's own plane (a torch on its wall: half its disc is in the \
     * wall, and the wall round it was half dark) */ \
    "        float3 ax = normalize(abs(dir.y) < 0.9 ? cross(dir, float3(0.0, 1.0, 0.0)) : cross(dir, float3(1.0, 0.0, 0.0)));\n" \
    "        float th = by * 2.3999632 + float(k) * 0.7;\n" \
    "        float3 T = L.xyz + (ax * cos(th) + cross(dir, ax) * sin(th)) * dr;\n" \
    "        float3 O = P + Nn * (0.06 + 0.004 * dist);\n" \
    "        if (dot(dir, Nn) > 0.0) T += Nn * max(0.1 - dot(T - O, Nn), 0.0);\n" \
    "        vis = sl_trace(O.x * m0 + O.y * m1 + O.z * m2 + m3, T.x * m0 + T.y * m1 + T.z * m2 + m3, lamp ? 0.6 : 0.8, rti);\n" \
    "      } else vis = sl_march(P, dv, R);\n" \
    "      if (vis > 0.0 && u.llc2.z > 0.0 && !chr) vis *= sl_chars(P, dv);\n" \
    "      c *= 1.0 - saturate(set.w) * (1.0 - vis);\n" \
    "    }\n" \
    "    sum += c;\n" \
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
