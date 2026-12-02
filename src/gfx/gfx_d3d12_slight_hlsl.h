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
 * a frame, and the light fades out over the third of a second after it in the colour it had. Nothing drawn at it on the
 * screen, its colour fades too (5% a frame), so a light whose draws go on elsewhere doesn't stay lit (2026-12-02).
 *
 * The lamp lights ([graphics.effects] elight_lamp) of the zone's flames (d3d8_lamps.h; u.llight's first 8, u.llc) are the same:
 * fx_els's pixels 4 to 11 (the zone's own point lights, u.llight's other 24, have their colours in u.lcol), their colours read from all the effects' picture (input 2) over 2.5 world units round
 * the lamp, eased over frames so a flame's flicker is a soft one, and brought nearer full brightness than a spell's (a small
 * flame is little of those nine taps). The light both give is worked out in a layer (gfx_d3d12_lamp_hlsl.h fx_lamp) and read
 * from it by fx_elc (light_layer). */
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
    /* (nothing drawn at a spell's light on the screen: its colour fades, by a twentieth a frame. A light kept lit by draws that \
      * are elsewhere, as a dead monster's spot was by those round it, stayed as bright as the spell that killed it) */ \
    "  if (!(l > 1e-4)) return lamp ? was : was * 0.95;\n" \
    "  if (!lamp) return float4((c / l) * (l / (1.0 + l)), 1.0);\n" \
    "  float4 now = float4((c / l) * (l / (0.15 + l)), 1.0);\n" \
    "  return was.a > 0.0 ? lerp(was, now, 0.2) : now;\n" \
    "}\n" \
    /* the light at a scene pixel from the layer (fx_lamp, input 8; half the size): the four texels round it, those at its own \
     * distance */ \
    "float3 light_layer(float2 rp, float dist) {\n" \
    "  float2 h = (rp - u.vp.xy) / u.vp.zw * u.llc3.yz - 0.5, f = frac(h);\n" \
    "  int2 b = int2(floor(h));\n" \
    "  float3 sum = float3(0.0, 0.0, 0.0);\n" \
    "  float ws = 0.0;\n" \
    "  [unroll] for (int n = 0; n < 4; ++n) {\n" \
    "    int2 o = int2(n & 1, n >> 1);\n" \
    "    float4 t = texel(8, clamp(b + o, int2(0, 0), int2(u.llc3.yz) - 1));\n" \
    "    float w = t.a > 0.0 ? ((o.x ? f.x : 1.0 - f.x) * (o.y ? f.y : 1.0 - f.y) + 1e-3) / (0.01 + abs(t.a - dist) / dist) : 0.0;\n" \
    "    sum += t.rgb * w, ws += w;\n" \
    "  }\n" \
    "  return max(sum / max(ws, 1e-6), float3(0.0, 0.0, 0.0));\n" /* (one texel alone can be under 0, fx_lamp: the rays' share off it) */ \
    "}\n"
