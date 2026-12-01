/* gfx_d3d12_slight_hlsl.h: VanaCore's spell lights, their part of the effects' HLSL (gfx_d3d12.c FX_HLSL_2), Direct3D 12's.
 * Kept apart for the length of gfx_d3d12.c.
 *
 * [graphics.effects] elight_spell (el_run). A spell or an ability on a character (d3d8.c character_effect) is a light where
 * it is cast, in the world: it reaches round the caster, down onto the ground under them and behind them, where the bleed
 * round the sprite (elight_actor, fx_elc's levels) reaches only what is near it on the screen and at about its depth.
 *
 * Where each light is comes from the game (gfx_shared.c gfx_spell_lights; u.slight: the place in view space, w how far it
 * is faded in, and u.slc: how many, their strength, their reach, how much a wall between takes off). What colour comes
 * from the effect's own picture here, so a spell lights the world in the colour it is drawn in.
 *
 * sl_px: a view-space point's scene pixel (xy) and its distance (z). The same projection as fx_elc's to_px, which is
 * defined after this part of the source.
 *
 * fx_els: one pixel for each light, its colour. The spells' and abilities' additive draws alone, on black (input 0,
 * el_part(2)), read where the light is on the screen: nine taps over half the light's own size there (its reach at its
 * distance, 4 to 96 pixels across), so a bubble's rim counts with its middle and a core blown past white doesn't make
 * every spell's light white. rgb = the colour at unit brightness times how bright it is, eased - a core many times past
 * white lights a little harder, not many times harder. The colour is kept from the frame before (input 1, the other of
 * the pair el_run writes and reads in turn) where the light is off the screen or nothing was drawn at it: a cast ends on
 * a frame, and the light fades out over the third of a second after it in the colour it had.
 *
 * spell_lights: the light they add at a pixel (P in view space, px its scene pixel). Each falls off as one over the
 * distance squared, windowed to nothing at its reach; how the surface faces it counts for part of it (the normal from the
 * scene's depth, input 9 - one per polygon, so never the whole of it); and where the depth between the pixel and the
 * light stands in the way, the light is taken off (elight_spell_block: 24 even steps along the way, each eased. A
 * screen-space shadow, so it knows only what the camera can see - a wall off the screen blocks nothing). The colours are
 * fx_els's (input 8). Pixels out of every light's reach leave before the normal is read.
 *
 * The lamp lights ([graphics.effects] elight_lamp) are the same again for the zone's own light sources (d3d8_lamps.h; u.llight,
 * u.llc: eight of them): fx_els's pixels 4 to 11, their colours read from all the effects' picture (input 2) over 2.5 world
 * units round the lamp, eased over frames so a flame's flicker is a soft one, and brought nearer full brightness than a spell's
 * (a small flame is little of those nine taps); lamp_lights the light they add, sl_one the one light both are made of. */
#pragma once

#define FX_SLIGHT_HLSL \
    "float3 sl_px(float3 R) {\n" \
    "  float rd = R.z * u.hand.x;\n" \
    "  float2 ndc = float2(R.x * u.proj.x + R.z * u.proj.z, R.y * u.proj.y + R.z * u.proj.w) / max(rd, 1e-4);\n" \
    "  return float3(u.vp.xy + float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * u.vp.zw, rd);\n" \
    "}\n" \
    "float4 fx_els(FO i) : SV_Target {\n" \
    "  uint k = (uint)i.pos.x;\n" \
    "  float4 was = texel(1, int2(k, 0));\n" \
    "  bool lamp = k >= 4u;\n" \
    "  float4 L = u.slight[min(k, 3u)];\n" \
    "  if (lamp) L = u.llight[min(k - 4u, 7u)];\n" \
    "  if (k >= 12u || L.w <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);\n" \
    "  float3 at = sl_px(L.xyz);\n" \
    "  float rpx = clamp((lamp ? 2.5 : u.slc.z) * u.proj.y * 0.5 * u.vp.w / max(at.z, 1e-4), 4.0, 96.0) * 0.5;\n" \
    "  if (!(at.z > 0.05) || any(at.xy < u.vp.xy - rpx) || any(at.xy >= u.vp.xy + u.vp.zw + rpx)) return was;\n" \
    "  float3 sum = float3(0.0, 0.0, 0.0);\n" \
    "  [unroll] for (int t = 0; t < 9; ++t) {\n" \
    "    float2 o = float2(float(t % 3) - 1.0, float(t / 3) - 1.0) * rpx;\n" \
    "    int2 q = int2(clamp(at.xy + o, u.vp.xy, u.vp.xy + u.vp.zw - 1.0));\n" \
    "    if (lamp) sum += texel(2, q).rgb; else sum += texel(0, q).rgb;\n" \
    "  }\n" \
    "  float3 c = sum / 9.0;\n" \
    "  float l = dot(c, LUMA);\n" \
    "  if (!(l > 1e-4)) return was;\n" \
    "  if (!lamp) return float4((c / l) * (l / (1.0 + l)), 1.0);\n" \
    "  float4 now = float4((c / l) * (l / (0.15 + l)), 1.0);\n" \
    "  return was.a > 0.0 ? lerp(was, now, 0.2) : now;\n" \
    "}\n" \
    /* sl_chars: how much of a light gets past the characters (u.lchar), from the pixel P along dv to the light. Each is an \
     * upright capsule on its feet, 5.2 radii tall; the way's nearest approach to its middle line says how far inside the \
     * body's width it passes, and the edge is wider the farther the body is from the pixel - a shadow sharp at the feet \
     * and soft far along the floor, cast from where the body stands in the world, the same from any camera */ \
    "float sl_chars(float3 P, float3 dv) {\n" \
    "  float vis = 1.0, a = dot(dv, dv);\n" \
    "  [loop] for (uint c = 0; c < 8; ++c) {\n" \
    "    float4 C = u.lchar[c];\n" \
    "    if (C.w <= 0.0) continue;\n" \
    "    float3 d2 = u.up.xyz * (C.w * 3.2), r = P - (C.xyz + u.up.xyz * C.w);\n" \
    "    float e = dot(d2, d2), f = dot(d2, r), g = dot(dv, r), b = dot(dv, d2), den = a * e - b * b;\n" \
    "    float sn = den > 1e-6 ? saturate((b * f - g * e) / den) : 0.0;\n" \
    "    float tn = saturate((b * sn + f) / e);\n" \
    "    sn = saturate((b * tn - g) / max(a, 1e-6));\n" \
    "    float dist = length(r + dv * sn - d2 * tn), pen = 0.15 * C.w + 0.05 * sn * sqrt(a);\n" \
    "    vis *= smoothstep(C.w - pen, C.w + pen, dist);\n" \
    "  }\n" \
    "  return vis;\n" \
    "}\n" \
    /* cm: 0 a spell's light (the march through the depth alone); 1 a lamp's on the world, 2 a lamp's on a character - with \
     * the characters' mask (input 10), which the march then leaves out: their shadows are sl_chars's, on the world alone */ \
    "float3 sl_one(float4 L, float3 col, float3 P, float4 Nn, float R, float block, float cm) {\n" \
    "  float3 dv = L.xyz - P;\n" \
    "  float dd = length(dv);\n" \
    "  if (L.w <= 0.0 || !(dd < R) || !(dot(col, LUMA) > 1e-5)) return float3(0.0, 0.0, 0.0);\n" \
    "  float3 dir = dv / max(dd, 1e-4);\n" \
    "  float t = dd / R, t2 = t * t;\n" \
    "  float win = saturate(1.0 - t2 * t2);\n" \
    "  float fall = win * win / (1.0 + 16.0 * t2);\n" \
    "  float face = Nn.w > 0.0 ? lerp(0.35, 1.0, saturate(dot(Nn.xyz, dir))) : 1.0;\n" \
    "  float vis = 1.0;\n" \
    "  if (block > 0.0) {\n" \
    /* what stands between: 24 even steps along the way from the pixel to the light, the scene's depth at each. No jitter: \
     * with none of a frame's noise to average out (no upscaler on) a jittered march was grain all along a shadow's edge. \
     * Each step is in the way by how far behind the surface it is, eased over the bias (a soft edge where a hard yes or no \
     * stepped), and not at all behind something thicker than half the light's reach: a distant wall is not between a \
     * light and the ground beside it */ \
    "    float3 leg = dv * (1.0 / 25.0);\n" \
    "    float occ = 0.0;\n" \
    "    [loop] for (int s = 1; s <= 24; ++s) {\n" \
    "      float3 at = sl_px(P + leg * float(s));\n" \
    "      if (any(at.xy < u.vp.xy + 1.0) || any(at.xy >= u.vp.xy + u.vp.zw - 1.0)) continue;\n" \
    "      if (cm > 0.0 && texel(10, int2(at.xy)).r > 0.5) continue;\n" \
    "      float zs = view_z(texel(9, int2(at.xy)).r);\n" \
    "      if (zs == 0.0) continue;\n" \
    "      float thick = at.z - zs * u.hand.x, bias = 0.1 + 0.012 * at.z;\n" \
    "      occ = max(occ, saturate((thick - bias) / (2.0 * bias)) * saturate((0.5 * R - thick) / (0.1 * R)));\n" \
    "    }\n" \
    "    if (cm == 1.0) occ = max(occ, 1.0 - sl_chars(P, dv));\n" \
    "    vis = 1.0 - saturate(block) * occ;\n" \
    "  }\n" \
    "  return col * (L.w * fall * face * vis);\n" \
    "}\n" \
    "float3 spell_lights(float2 px, float3 P) {\n" \
    "  float3 sum = float3(0.0, 0.0, 0.0);\n" \
    "  float R = u.slc.z;\n" \
    "  if (!(u.slc.x > 0.0) || !(u.slc.y > 0.0) || !(R > 0.0)) return sum;\n" \
    "  float nearest = 1e30;\n" \
    "  [unroll] for (uint j = 0; j < 4; ++j)\n" \
    "    if (u.slight[j].w > 0.0) nearest = min(nearest, length(u.slight[j].xyz - P));\n" \
    "  if (!(nearest < R)) return sum;\n" \
    "  float4 Nn = normal_depth(9, px, P);\n" \
    "  [unroll] for (uint k = 0; k < 4; ++k)\n" \
    "    sum += sl_one(u.slight[k], texel(8, int2(k, 0)).rgb, P, Nn, R, u.slc.w, 0.0);\n" \
    "  return sum * u.slc.y;\n" \
    "}\n" \
    "float3 lamp_lights(float2 px, float3 P) {\n" \
    "  float3 sum = float3(0.0, 0.0, 0.0);\n" \
    "  float R = u.llc.z;\n" \
    "  if (!(u.llc.x > 0.0) || !(u.llc.y > 0.0) || !(R > 0.0)) return sum;\n" \
    "  float nearest = 1e30;\n" \
    "  [unroll] for (uint j = 0; j < 8; ++j)\n" \
    "    if (u.llight[j].w > 0.0) nearest = min(nearest, length(u.llight[j].xyz - P));\n" \
    "  if (!(nearest < R)) return sum;\n" \
    "  float4 Nn = normal_depth(9, px, P);\n" \
    "  float cm = u.llc2.z > 0.0 ? (texel(10, int2(px)).r > 0.5 ? 2.0 : 1.0) : 0.0;\n" \
    "  [unroll] for (uint k = 0; k < 8; ++k)\n" \
    "    sum += sl_one(u.llight[k], texel(8, int2(4 + k, 0)).rgb, P, Nn, R, u.llc.w, cm);\n" \
    "  return sum * u.llc.y;\n" \
    "}\n"
