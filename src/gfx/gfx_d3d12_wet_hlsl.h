/* The rain's wet gloss in Direct3D 12's effects: on the characters (u.rays.w the wetness times rain.sheen, d3d8_rain.h; their
 * mask fx_ssr's input 10, fx_refl's 7), on the zone's walls, pillars and rocks open to the rain, and on the wet floor (the rain
 * pass's mask, RAIN_AT: red the open ground facing up, blue how open; u.rain.x how wet, u.rain.y rain.reflect). gfx_d3d12.c
 * includes this for FX_HLSL; it is no file of its own.
 *
 * No reflection on characters and walls: the world mirrored in a character's few flat faces was a smear of the street over
 * each face. A gloss instead, as wet stone, cloth and leather go, worked out at the scene's size in fx_refl (in the
 * reflections' layer, at the occlusion's size, it was soft, the layer's texels spread over the screen):
 *   - the normal the model's own smooth one (smooth_at: vn_replay's interpolated vertex normal, as the game lights them) where
 *     the detail target has it; the depth's are the polygons' faces, and every face caught the gloss on its own;
 *   - a bump from the picture's brightness, a pixel each way across the screen (a character's 4, a wall's 1.5, the floor's
 *     1.2, down to 60% by 40 yalms: none out there left the far walls flat): the bricks, cloth and leather break the gloss
 *     into streaks and specks;
 *   - on characters and walls the overcast sky's gloss from straight above (less on what half faces up, ledges and sills,
 *     where it lay as bright bars) and the sun's where it lights them; a wall a faint sky sheen at a grazing view too;
 *   - on the floor the sky it reflects toward the camera (lit from straight above, a level floor only took it looked down
 *     on), stronger the lower it's seen from; the cracks and joints, tilted away, stay dark. Over its reflection.
 * The sky's light the fog's colour, never under a cool grey: on a cloudy night the fog is near black, and the gloss was gone.
 * Softly capped (o / (1 + o)): stacked gloss went white. The floor's and walls' faded out from 25 to 35 yalms (fx_ssr's wet
 * patches too): out there the low detail made the shine blotches.
 *
 * fx_ssr hands over, for a character's or a wall's texel, only what fx_refl can't work out (WET_FACTORS_HLSL): red the
 * strength times the openness and the occlusion, green the sun's shadows, blue -1, a mark (the layer is half floats); fx_refl
 * reads them as the layer's share that's marked (WET_LAYER_HLSL), and where it lays no gloss, marked texels taken in are let
 * go, else they were laid on as a colour, red seams along the ledges' and pillars' edges. */
#pragma once

/* targets read by a heap slot + 1 in the uniforms (0: none): the zone's curved surfaces (LIFT_AT, u.aoc2.w) and the rain's wet
 * ground's mask (RAIN_AT, u.rain.w; d3d8_rain.h rain_mask_draw). Behind a real branch, never `?:`, which reads both its sides:
 * with no mask that read heap slot 0 - 1, outside the heap, at every pixel of fx_refl in 0.9.14; the likely cause of an
 * RX 7900 XTX hanging on Direct3D 12 with reflections on, 2026-11-29 */
#define SLOT_READS_HLSL \
    "float3 lift_at(int2 px) {\n" \
    "  [branch] if (u.aoc2.w > 0.5) return tx2[(uint)u.aoc2.w - 1].Load(int3(px, 0)).rgb;\n" \
    "  return float3(0.0, 0.0, 0.0);\n" \
    "}\n" \
    "#define LIFT_AT(px) lift_at(int2(px))\n" \
    "float4 rain_at(int2 px) {\n" \
    "  [branch] if (u.rain.w > 0.5) return tx2[(uint)u.rain.w - 1].Load(int3(px, 0));\n" \
    "  return float4(0.0, 0.0, 0.0, 0.0);\n" \
    "}\n" \
    "#define RAIN_AT(px) rain_at(int2(px))\n"

/* fx_ssr, after the character test (chr, flat_ the occlusion's openness): a wall wet in the rain (wz: the rain's mask is on,
 * the pixel doesn't face up; how open, its blue; dry under a roof), and either's factors, out */
#define WET_FACTORS_HLSL \
    "  bool wz = !chr && u.rain.w > 0.0 && u.rain.x > 0.0 && flat_ < 0.5;\n" \
    "  if (wz) {\n" \
    "    float op = smoothstep(0.1, 0.5, RAIN_AT(px).b) * saturate(u.rain.x * 1.15);\n" \
    "    if (op <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);\n" \
    "    flat_ = op * (u.ao.y > 0.0 ? smoothstep(0.3, 0.9, ao_at(2, i.uv, dist).x) : 1.0);\n" \
    "  }\n" \
    "  if (chr || wz) {\n" \
    "    float vs = 1.0;\n" \
    "    if (u.sun.w > 0.0 && u.sunsh.w > 0.0 && (u.ao.y > 0.0 || u.shadow.x > 0.0 || u.smap.x > 0.0)) {\n" \
    "      float3 os = ao_at(2, i.uv, dist); vs = lerp(1.0, os.y, u.smap.x) * lerp(1.0, os.z, u.shadow.x);\n" \
    "    }\n" \
    "    return float4((chr ? u.rays.w : u.rain.y) * flat_, vs, -1.0, 0.0);\n" \
    "  }\n"

/* fx_ssr, past the floor test: the model's own smooth normal (smooth_at) for the floor's reflection and the sun's glint, as the
 * gloss above takes it. By the depth's, the polygons' faces, each face caught the glint on its own, hard-edged triangles down a
 * hill (Mount Zhayolm, 2026-11-30). Not one far off the face: a normal averaged round a corner.
 * GLINT_GROUND: what the glint's ray toward the sun met is ground itself, facing up. Such a ray asks for a wall or a gate in the
 * way; along a hill under a low sun it met the hill's own polygons, a dark stippled facet in the glint. What ground shades ground
 * the shadow maps have */
#define FLOOR_NORMAL_HLSL \
    "  float4 Ns = chr ? float4(0.0, 0.0, 0.0, 0.0) : smooth_at(px, P);\n" \
    "  if (Ns.w > 0.0) {\n" \
    "    if (dot(Ns.xyz, N) < 0.0) Ns.xyz = -Ns.xyz;\n" \
    "    N = normalize(lerp(N, Ns.xyz, smoothstep(0.75, 0.88, dot(Ns.xyz, N)))); NoV = saturate(dot(N, V));\n" \
    "  }\n" \
    "#define GLINT_GROUND(q) (dot(normal_depth(0, q, pos_at(0, q)).xyz, u.up.xyz) > 0.75)\n"

/* fx_refl: the reflections' layer at the pixel (L), unblurred on a character or a wall in the rain (lay_at's sharp: the
 * traced reflections' blur smeared the gloss); wzr where most of it is a wall's marked factors, fk their scale; marked texels
 * let go elsewhere. Pz, nz the pixel's view position and normal */
#define WET_LAYER_HLSL \
    "    bool wchr = u.rays.w > 0.0 && u.aoc.w > 0.0 && texel(7, px).r > 0.5;\n" \
    "    float3 Pz = view_pos(i.pos.xy, z); float4 nz = normal_at_r(0, i.pos.xy, Pz);\n" \
    "    bool wzg = !wchr && u.rain.w > 0.0 && u.rain.x > 0.0 && nz.w > 0.0 && dot(nz.xyz, u.up.xyz) < 0.6;\n" \
    "    float4 L = lay_at(2, 4, i.uv, dist, wchr || wzg);\n" \
    "    bool wzr = !wchr && u.rain.w > 0.0 && L.b < -0.3;\n" \
    "    float fk = L.b < 0.0 ? 1.0 / max(-L.b, 0.3) : 0.0;\n" \
    "    if (!wchr && !wzr && L.b < 0.0) L = float4(0.0, 0.0, 0.0, 0.0);\n"

/* fx_refl, before the layer is laid over: the gloss (a 0 weight: added, nothing of the pixel taken away) */
#define WET_GLOSS_HLSL \
    "    float4 rfl = RAIN_AT(px);\n" \
    "    bool wfl = !wchr && !wzr && u.rain.w > 0.0 && u.rain.x > 0.0 && rfl.r > 0.0 && nz.w > 0.0;\n" \
    "    if (wchr || wzr || wfl) {\n" \
    "      float3 V = normalize(-Pz), N = nz.xyz;\n" \
    "      float4 Ns = smooth_at(i.pos.xy, Pz); if (Ns.w > 0.0) N = Ns.xyz;\n" \
    "      if (dot(N, V) < 0.0) N = -N;\n" \
    "      float bump = wchr ? 4.0 : (wfl ? 1.2 : 1.5) * lerp(1.0, 0.6, smoothstep(8.0, 40.0, dist));\n" \
    "      float lr = dot(texel(1, px + int2(1, 0)).rgb, LUMA), ll = dot(texel(1, px - int2(1, 0)).rgb, LUMA);\n" \
    "      float lu = dot(texel(1, px - int2(0, 1)).rgb, LUMA), ld = dot(texel(1, px + int2(0, 1)).rgb, LUMA);\n" \
    "      float m = max(0.25 * (lr + ll + lu + ld), 0.04);\n" \
    "      float3 tx = float3(1.0, 0.0, 0.0) - N * N.x, ty = float3(0.0, 1.0, 0.0) - N * N.y;\n" \
    "      tx *= rsqrt(max(dot(tx, tx), 1e-6)); ty *= rsqrt(max(dot(ty, ty), 1e-6));\n" \
    "      float3 t = (0.8 * bump) * (((lr - ll) / m) * tx + ((lu - ld) / m) * ty);\n" \
    "      t /= max(1.0, length(t) / 0.5);\n" \
    "      float3 Nb = normalize(N - t);\n" \
    "      float3 sky = max(u.fogc.rgb * 0.9 + 0.04, float3(0.16, 0.18, 0.22));\n" \
    "      float3 o = sky * (pow(saturate(dot(Nb, normalize(u.up.xyz + V))), 90.0) * 0.5)\n" \
    "               * (wzr ? 1.0 - 0.7 * smoothstep(0.2, 0.55, dot(N, u.up.xyz)) : 1.0);\n" \
    "      if (!wfl && u.sun.w > 0.0 && u.sunsh.w > 0.0) {\n" \
    "        float ss = pow(saturate(dot(Nb, normalize(u.sunsh.xyz + V))), 140.0) * saturate(dot(Nb, u.sunsh.xyz) * 4.0);\n" \
    "        o += u.suncol.rgb / max(max(u.suncol.r, u.suncol.g), max(u.suncol.b, 0.1)) * (ss * saturate(L.g * fk) * u.sunsh.w);\n" \
    "      }\n" \
    "      if (wfl) o = sky * (pow(saturate(dot(Nb, u.up.xyz)), 12.0) * (0.15 + 0.6 * pow(1.0 - saturate(dot(N, V)), 3.0)));\n" \
    "      if (wzr) o += sky * (pow(1.0 - saturate(dot(Nb, V)), 4.0) * 0.1);\n" \
    "      o = o / (1.0 + o);\n" \
    "      if (!wchr) o *= 1.0 - smoothstep(25.0, 35.0, dist);\n" \
    "      if (wfl) L.rgb += o * (rfl.r * saturate(u.rain.x * 1.15) * u.rain.y);\n" \
    "      else L = float4(o * max(L.r * fk, 0.0), 0.0);\n" \
    "    }\n"
