/* D3D8 shader token streams to HLSL: gfx_msl_shaders.c's translation for the Direct3D 12 back end -
 * vs.1.0/1.1 (the five programmable vertex shaders FFXiMain creates) and ps.1.0-1.3 (its one pixel
 * shader, ps.1.1), instruction by instruction onto float4 registers. What is not here returns 0,
 * and the draw is skipped with a log line naming the opcode.
 *
 * Token layout (D3D8): an instruction token holds the opcode in bits 0-15 and no length, so the
 * parameter count comes from the opcode. A parameter token holds the register number in bits 0-10
 * and the type in bits 28-30; a destination adds the write mask (16-19), the result modifier
 * (20-23: saturate) and the shift (24-27); a source adds the swizzle (16-23), the source modifier
 * (24-27) and, in a vertex shader, relative addressing (bit 13) through a0.x. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "gfx_hlsl.h"

void gfx_hlsl_fetch(Sb* b, const GfxVsKey* k, int reg);
void gfx_hlsl_sample(Sb* b, const char* dst, int i, int cube, const char* coord);

enum
{
    R_TEMP,
    R_INPUT,
    R_CONST,
    R_ADDR, /* vs: a0; ps: t# */
    R_RASTOUT,
    R_ATTROUT,
    R_TEXCRDOUT,
};

static int nparams(uint32_t op)
{
    switch (op)
    {
    case 0: return 0;                                       /* nop */
    case 1: case 6: case 7: case 14: case 15: case 16: case 19: case 78: case 79: return 2;
    case 2: case 3: case 5: case 8: case 9: case 10: case 11: case 12: case 13: case 17: return 3;
    case 20: case 21: case 22: case 23: case 24: return 3; /* m4x4 .. m3x2 */
    case 4: case 18: case 80: case 88: return 4;            /* mad, lrp, cnd, cmp */
    case 81: return 5;                                      /* def */
    case 64: case 65: case 66: return 1;                    /* texcoord, texkill, tex */
    case 67: case 68: case 69: case 70: case 71: case 72: case 73: case 74: case 75: case 77: return 2;
    case 76: return 3;                                      /* texm3x3spec */
    default: return -1;
    }
}

static const char* const SWZ = "xyzw";

/* The vertex program's second run (gfx_hlsl_vs1, GfxVsKey.motion: VanaCore's motion pass, gfx_d3d12.c mo_draw), for where the
 * vertex was the frame before: its registers are p_* (the first run's stay), its constants the frame before's, in stream
 * g_prev_slot at p_c bytes, and its position p_v. 2: the run for the normal's direction (GfxVsKey.cpos 2), this frame's
 * constants. Per thread: gfx_hlsl_generate runs on the pipeline jobs' pool threads at once (the cache's pipelines built at start-up,
 * a zone's new ones), and one thread's second run showing in another's first wrote p_* names it never declared (HLSL compile
 * failed: undeclared identifier 'p_r1'), leaving that pipeline failed for the session */
static __declspec(thread) int g_prev;
static __declspec(thread) int g_prev_slot;

/* a source operand as a float4 expression */
static void src_expr(char* out, size_t n, uint32_t t, int ps)
{
    uint32_t type = (t >> 28) & 7, num = t & 0x7FF, mod = (t >> 24) & 0xF, sw = (t >> 16) & 0xFF;
    char reg[128];
    switch (type)
    {
    case R_TEMP: snprintf(reg, sizeof reg, "%sr%u", g_prev && !ps ? "p_" : "", num); break;
    case R_INPUT:
        if (g_prev && !ps && num == GFX_R_POSITION)
            snprintf(reg, sizeof reg, "p_v");
        else
            snprintf(reg, sizeof reg, "v%u", num);
        break;
    case R_CONST:
        if (g_prev == 1 && !ps)
        {
            if (t & 0x2000)
                snprintf(reg, sizeof reg, "asfloat(s%d.Load4(p_c + clamp(int(p_a0.x) + %u, 0, 95) * 16))", g_prev_slot, num);
            else
                snprintf(reg, sizeof reg, "asfloat(s%d.Load4(p_c + %u * 16))", g_prev_slot, num);
        }
        else if (!ps && (t & 0x2000))
            snprintf(reg, sizeof reg, "u.vsc[clamp(int(%s.x) + %u, 0, 95)]", g_prev ? "p_a0" : "a0", num);
        else
            snprintf(reg, sizeof reg, ps ? "c%u" : "u.vsc[%u]", num);
        break;
    case R_ADDR: snprintf(reg, sizeof reg, ps ? "t%u" : g_prev ? "p_a0" : "a0", num); break;
    default: snprintf(reg, sizeof reg, "float4(0, 0, 0, 0)"); break;
    }
    char v[128];
    if (sw != 0xE4)
        snprintf(v, sizeof v, "%s.%c%c%c%c", reg, SWZ[sw & 3], SWZ[(sw >> 2) & 3], SWZ[(sw >> 4) & 3], SWZ[(sw >> 6) & 3]);
    else
        snprintf(v, sizeof v, "%s", reg);
    switch (mod)
    {
    case 1: snprintf(out, n, "(-%s)", v); break;
    case 2: snprintf(out, n, "(%s - 0.5)", v); break;
    case 3: snprintf(out, n, "(-(%s - 0.5))", v); break;
    case 4: snprintf(out, n, "((%s - 0.5) * 2.0)", v); break;
    case 5: snprintf(out, n, "(-((%s - 0.5) * 2.0))", v); break;
    case 6: snprintf(out, n, "(1.0 - %s)", v); break;
    case 7: snprintf(out, n, "(%s * 2.0)", v); break;
    case 8: snprintf(out, n, "(-(%s * 2.0))", v); break;
    case 9: snprintf(out, n, "(%s / %s.z)", v, v); break;
    case 10: snprintf(out, n, "(%s / %s.w)", v, v); break;
    default: snprintf(out, n, "%s", v); break;
    }
}

/* a destination register name, 0 when it is not one we can write */
static int dst_name(char* out, size_t n, uint32_t t, int ps)
{
    uint32_t type = (t >> 28) & 7, num = t & 0x7FF;
    const char* p = g_prev && !ps ? "p_" : "";
    switch (type)
    {
    case R_TEMP: snprintf(out, n, "%sr%u", p, num); return 1;
    case R_ADDR: snprintf(out, n, ps ? "t%u" : g_prev ? "p_a0" : "a0", num); return 1;
    case R_RASTOUT:
        if (ps)
            return 0;
        snprintf(out, n, "%s%s", p, num == 0 ? "oPos" : num == 1 ? "oFog" : "oPts");
        return 1;
    case R_ATTROUT: snprintf(out, n, "%soD%u", p, num & 1); return !ps;
    case R_TEXCRDOUT: snprintf(out, n, "%soT%u", p, num & 7); return !ps && num < 8;
    default: return 0;
    }
}

/* dst.mask = (value) with the result modifiers */
static void write_dst(Sb* b, uint32_t d, const char* value, int ps)
{
    char name[32];
    if (!dst_name(name, sizeof name, d, ps))
        return;
    uint32_t mask = (d >> 16) & 0xF, sat = (d >> 20) & 1, shift = (d >> 24) & 0xF;
    char v[1024];
    const char* scale = shift == 1 ? " * 2.0" : shift == 2 ? " * 4.0" : shift == 3 ? " * 8.0" : shift == 15 ? " * 0.5"
        : shift == 14 ? " * 0.25" : shift == 13 ? " * 0.125" : "";
    snprintf(v, sizeof v, "(%s)%s", value, scale);
    if (sat)
    {
        char w[1100];
        snprintf(w, sizeof w, "saturate(%s)", v);
        snprintf(v, sizeof v, "%s", w);
    }
    else if (ps) /* ps.1.x registers hold [-1, 1] (at least; D3D8 hardware: MaxPixelShaderValue 1) */
    {
        char w[1100];
        snprintf(w, sizeof w, "clamp(%s, -1.0, 1.0)", v);
        snprintf(v, sizeof v, "%s", w);
    }
    if (mask == 0xF || mask == 0)
        sb_printf(b, "  %s = float4(%s);\n", name, v);
    else
    {
        char m[5] = { 0 };
        int k = 0;
        for (int i = 0; i < 4; ++i)
            if (mask & (1u << i))
                m[k++] = SWZ[i];
        sb_printf(b, "  %s.%s = float4(%s).%s;\n", name, m, v, m);
    }
}

/* the arithmetic both shader types share; 0 if op is not one of them */
static int arith(Sb* b, uint32_t op, const uint32_t* p, int ps)
{
    char s0[160], s1[160], s2[160], e[800];
    if (nparams(op) >= 2)
        src_expr(s0, sizeof s0, p[1], ps);
    if (nparams(op) >= 3)
        src_expr(s1, sizeof s1, p[2], ps);
    if (nparams(op) >= 4)
        src_expr(s2, sizeof s2, p[3], ps);
    switch (op)
    {
    case 1: snprintf(e, sizeof e, "%s", s0); break;
    case 2: snprintf(e, sizeof e, "%s + %s", s0, s1); break;
    case 3: snprintf(e, sizeof e, "%s - %s", s0, s1); break;
    case 4: snprintf(e, sizeof e, "%s * %s + %s", s0, s1, s2); break;
    case 5: snprintf(e, sizeof e, "%s * %s", s0, s1); break;
    case 6: snprintf(e, sizeof e, "(float4)(%s.w == 0.0 ? INFINITY : 1.0 / %s.w)", s0, s0); break;
    case 7: snprintf(e, sizeof e, "(float4)(%s.w == 0.0 ? INFINITY : rsqrt(abs(%s.w)))", s0, s0); break;
    case 8: snprintf(e, sizeof e, "(float4)(dot(%s.xyz, %s.xyz))", s0, s1); break;
    case 9: snprintf(e, sizeof e, "(float4)(dot(%s, %s))", s0, s1); break;
    case 10: snprintf(e, sizeof e, "min(%s, %s)", s0, s1); break;
    case 11: snprintf(e, sizeof e, "max(%s, %s)", s0, s1); break;
    case 12: snprintf(e, sizeof e, "(float4)(%s < %s)", s0, s1); break;
    case 13: snprintf(e, sizeof e, "(float4)(%s >= %s)", s0, s1); break;
    case 14: case 78: snprintf(e, sizeof e, "(float4)(exp2(%s.w))", s0); break;
    case 15: case 79: snprintf(e, sizeof e, "(float4)(%s.w == 0.0 ? -INFINITY : log2(abs(%s.w)))", s0, s0); break;
    case 16:
        snprintf(e, sizeof e,
            "float4(1.0, max(%s.x, 0.0), (%s.x > 0.0 && %s.y > 0.0) ? pow(%s.y, clamp(%s.w, -127.9961, 127.9961)) : 0.0, 1.0)", s0, s0,
            s0, s0, s0);
        break;
    case 17: snprintf(e, sizeof e, "float4(1.0, %s.y * %s.y, %s.z, %s.w)", s0, s1, s0, s1); break;
    case 18: snprintf(e, sizeof e, "lerp(%s, %s, %s)", s2, s1, s0); break;
    case 19: snprintf(e, sizeof e, "frac(%s)", s0); break;
    case 80: snprintf(e, sizeof e, "(%s.w > 0.5 ? %s : %s)", s0, s1, s2); break; /* cnd: r0.a */
    case 88: snprintf(e, sizeof e, "(%s >= 0.0 ? %s : %s)", s0, s1, s2); break;
    default: return 0;
    }
    write_dst(b, p[0], e, ps);
    return 1;
}

/* m4x4 / m4x3 / m3x4 / m3x3 / m3x2: dot products against consecutive constant rows */
static int matrix_op(Sb* b, uint32_t op, const uint32_t* p)
{
    int rows = op == 20 ? 4 : op == 21 ? 3 : op == 22 ? 4 : op == 23 ? 3 : 2;
    int three = op >= 22;
    char s0[160], name[32], row[160];
    src_expr(s0, sizeof s0, p[1], 0);
    if (!dst_name(name, sizeof name, p[0], 0))
        return 1;
    for (int i = 0; i < rows; ++i)
    {
        src_expr(row, sizeof row, p[2] + (uint32_t)i, 0);
        if (three)
            sb_printf(b, "  %s.%c = dot(%s.xyz, %s.xyz);\n", name, SWZ[i], s0, row);
        else
            sb_printf(b, "  %s.%c = dot(%s, %s);\n", name, SWZ[i], s0, row);
    }
    return 1;
}

/* the program's instructions, into the registers as named now (src_expr, dst_name: the first run's, or the second's p_*) */
static int vs1_body(Sb* b, const uint32_t* t)
{
    for (uint32_t i = 1; i < 65536;)
    {
        uint32_t tok = t[i], op = tok & 0xFFFF;
        if (tok == 0x0000FFFFu)
            break;
        if (op == 0xFFFE) /* comment */
        {
            i += 1 + ((tok >> 16) & 0x7FFF);
            continue;
        }
        int np = nparams(op);
        if (np < 0)
        {
            fprintf(stderr, "[recomp] gfx: vs opcode %u not translated\n", op);
            return 0;
        }
        const uint32_t* p = &t[i + 1];
        if (op >= 20 && op <= 24)
            matrix_op(b, op, p);
        else if (op == 81 || op == 0)
            ; /* def (vs.1.1 has none), nop */
        else if (!arith(b, op, p, 0))
        {
            fprintf(stderr, "[recomp] gfx: vs opcode %u not translated\n", op);
            return 0;
        }
        i += 1 + (uint32_t)np;
    }
    return 1;
}

int gfx_hlsl_vs1(Sb* b, const GfxVsKey* k, const uint32_t* t)
{
    if (!t || (t[0] & 0xFFFF0000u) != 0xFFFE0000u)
        return 0;
    sb_printf(b, "VOut vs_main(uint vid : SV_VertexID) {\n  VOut o = (VOut)0;\n  int vi = int(vid) + u.vofs.x;\n");
    /* the inputs the declaration maps: v# is the declaration's register */
    for (int r = 0; r < GFX_NREGS; ++r)
        gfx_hlsl_fetch(b, k, r);
    sb_printf(b, "  float4 r0 = 0, r1 = 0, r2 = 0, r3 = 0, r4 = 0, r5 = 0, r6 = 0, r7 = 0, r8 = 0, r9 = 0, r10 = 0, r11 = 0, a0 = 0;\n"
                 "  float4 oPos = float4(0, 0, 0, 1), oFog = 1, oPts = 1, oD0 = 0, oD1 = 0;\n"
                 "  float4 oT0 = 0, oT1 = 0, oT2 = 0, oT3 = 0, oT4 = 0, oT5 = 0, oT6 = 0, oT7 = 0;\n");
    if (!vs1_body(b, t))
        return 0;
    sb_printf(b, "  o.pos = oPos;\n");
    /* VanaCore's motion pass (gfx_d3d12.c mo_draw): where the vertex was the frame before, by the program run again with the frame
     * before's constants - in the stream the pass gives it, at sun_f.z bytes, after the frame before's positions where they're kept
     * (a zone's tree, rewritten as it sways: then the position is the kept one), from the stream's start where they aren't (the
     * constants alone moved it: VanaCore's grass sways by the time in its) */
    if (k->motion && !(k->motion & GFX_MO_MASK))
    {
        const int src = k->motion & GFX_MO_SRC;
        sb_printf(b, "  o.mc = oPos;\n");
        if (src >= 1 && src <= GFX_NSTREAMS)
        {
            sb_printf(b, "  {\n  int p_c = int(sun_f.z);\n  float4 p_v = v%d;\n"
                         "  if (sun_f.z > 0.5) p_v = float4(asfloat(s%d.Load3(vi * 12)), 1.0);\n", (int)GFX_R_POSITION, src - 1);
            sb_printf(b, "  float4 p_r0 = 0, p_r1 = 0, p_r2 = 0, p_r3 = 0, p_r4 = 0, p_r5 = 0, p_r6 = 0, p_r7 = 0, p_r8 = 0, p_r9 = 0, "
                         "p_r10 = 0, p_r11 = 0, p_a0 = 0;\n"
                         "  float4 p_oPos = float4(0, 0, 0, 1), p_oFog = 1, p_oPts = 1, p_oD0 = 0, p_oD1 = 0;\n"
                         "  float4 p_oT0 = 0, p_oT1 = 0, p_oT2 = 0, p_oT3 = 0, p_oT4 = 0, p_oT5 = 0, p_oT6 = 0, p_oT7 = 0;\n");
            g_prev = 1, g_prev_slot = src - 1;
            const int ok = vs1_body(b, t);
            g_prev = 0, g_prev_slot = -1;
            if (!ok)
                return 0;
            sb_printf(b, "  o.mp = p_oPos;\n  }\n");
        }
        else
            sb_printf(b, "  o.mp = oPos;\n"); /* (no frame before's: the pass doesn't draw it so) */
    }
    /* the normal's direction (GfxVsKey.cpos 2: the zone's smooth normals, gfx_d3d12.c vn_replay): the program run again with the
     * position a unit along the normal input (v3), through whatever places the vertex - a zone piece's own transform, a tree's
     * copy - and the difference in clip space; 0 without a normal */
    if (k->cpos >= 2)
    {
        if (k->el[GFX_R_NORMAL].used && k->el[GFX_R_NORMAL].type == GFX_FLOAT3)
        {
            sb_printf(b, "  {\n  float3 p_n = v%d.xyz;\n  float4 p_v = v%d + float4(p_n * rsqrt(max(dot(p_n, p_n), 1e-20)), 0.0);\n",
                (int)GFX_R_NORMAL, (int)GFX_R_POSITION);
            sb_printf(b, "  float4 p_r0 = 0, p_r1 = 0, p_r2 = 0, p_r3 = 0, p_r4 = 0, p_r5 = 0, p_r6 = 0, p_r7 = 0, p_r8 = 0, p_r9 = 0, "
                         "p_r10 = 0, p_r11 = 0, p_a0 = 0;\n"
                         "  float4 p_oPos = float4(0, 0, 0, 1), p_oFog = 1, p_oPts = 1, p_oD0 = 0, p_oD1 = 0;\n"
                         "  float4 p_oT0 = 0, p_oT1 = 0, p_oT2 = 0, p_oT3 = 0, p_oT4 = 0, p_oT5 = 0, p_oT6 = 0, p_oT7 = 0;\n");
            g_prev = 2;
            const int ok = vs1_body(b, t);
            g_prev = 0;
            if (!ok)
                return 0;
            sb_printf(b, "  o.cn = p_oPos - oPos;\n  }\n");
        }
        else
            sb_printf(b, "  o.cn = float4(0, 0, 0, 0);\n");
    }
    sb_printf(b, "  o.pos.x += o.pos.w / u.vp.z;\n  o.pos.y -= o.pos.w / u.vp.w;\n");
    sb_printf(b, "  oD0 = saturate(oD0);\n");
    gfx_hlsl_baked(b, "oD0");
    /* ... and the game's bump mapping (d3d8_night.h baked_light: mat_e.w -2), which gives its pixel shader the light's colour in oT2 and
     * what lies under it in oT3: scaled, and the second raised */
    sb_printf(b, "  if (u.mat_e.w < -1.5) {\n    oT2.rgb = saturate(oT2.rgb * u.mat_e.x);\n    oT3.rgb = saturate(oT3.rgb * u.mat_e.x);\n"
                 "    oT3.rgb = saturate(oT3.rgb + max(u.mat_e.y - max(oT3.r, max(oT3.g, oT3.b)), 0.0));\n  }\n");
    sb_printf(b, "  o.d = oD0;\n  o.s = saturate(oD1);\n  o.fog = oFog.x;\n  o.ez = oPos.w;\n");
    if (k->cpos)
        sb_printf(b, "  o.cp = oPos;\n");
    for (int i = 0; i < k->ntex; ++i)
        sb_printf(b, "  o.t%d = oT%d;\n", i, i);
    gfx_hlsl_vs_return(b, k);
    return 1;
}

int gfx_hlsl_ps1(Sb* b, const GfxFsKey* k, const uint32_t* t)
{
    if (!t || (t[0] & 0xFFFF0000u) != 0xFFFF0000u)
        return 0;
    uint32_t minor = t[0] & 0xFF;
    if (((t[0] >> 8) & 0xFF) != 1 || minor > 3)
    {
        fprintf(stderr, "[recomp] gfx: pixel shader version %08x not translated\n", t[0]);
        return 0;
    }
    sb_printf(b, "  float4 r0 = 0, r1 = 0, t0 = 0, t1 = 0, t2 = 0, t3 = 0;\n  float4 v0 = vin.d, v1 = vin.s;\n");
    for (int c = 0; c < GFX_NPSC; ++c) /* def overrides these */
        sb_printf(b, "  float4 c%d = u.psc[%d];\n", c, c);
    for (uint32_t i = 1; i < 65536;)
    {
        uint32_t tok = t[i], op = tok & 0xFFFF;
        if (tok == 0x0000FFFFu)
            break;
        if (op == 0xFFFE)
        {
            i += 1 + ((tok >> 16) & 0x7FFF);
            continue;
        }
        int np = nparams(op);
        if (np < 0)
        {
            fprintf(stderr, "[recomp] gfx: ps opcode %u not translated\n", op);
            return 0;
        }
        const uint32_t* p = &t[i + 1];
        uint32_t n = p[0] & 0x7FF;
        char dst[8], coord[32];
        switch (op)
        {
        case 0: break;
        case 81: /* def c#, x, y, z, w */
            sb_printf(b, "  c%u = float4(asfloat(%uu), asfloat(%uu), asfloat(%uu), asfloat(%uu));\n", n, p[1], p[2], p[3], p[4]);
            break;
        case 66: /* tex t# */
            snprintf(dst, sizeof dst, "t%u", n);
            if (n < 8 && k->st[n].tex == 2)
                snprintf(coord, sizeof coord, "vin.t%u.xyz", n), gfx_hlsl_sample(b, dst, (int)n, 1, coord);
            else if (n < 8 && k->st[n].tex == 1)
                snprintf(coord, sizeof coord, "vin.t%u.xy", n), gfx_hlsl_sample(b, dst, (int)n, 0, coord);
            else
                sb_printf(b, "  t%u = float4(0, 0, 0, 1);\n", n);
            break;
        case 64: sb_printf(b, "  t%u = float4(saturate(vin.t%u.xyz), 1.0);\n", n, n); break; /* texcoord */
        case 65: sb_printf(b, "  if (any(vin.t%u.xyz < 0.0)) discard;\n", n); break;        /* texkill */
        default:
            if (!arith(b, op, p, 1))
            {
                fprintf(stderr, "[recomp] gfx: ps opcode %u not translated\n", op);
                return 0;
            }
        }
        i += 1 + (uint32_t)np;
    }
    return 1;
}

/* --- the first vertex's clip-space position, on the CPU (gfx_draw_clip0) ------------------------------------ */
/* The draw's function run over its first vertex (the one GfxDraw.cpu starts at) as the GPU runs it, for
 * the clip-space position it makes: the sun's shadow cache tells the copies of one mesh apart by where
 * they stand (FFXI draws a zone's trees of one kind from one buffer, each placed by the vertex shader's
 * constants). */
static float* cpu_src(float out[4], uint32_t t, float (*r)[4], float (*v)[4], const float (*c)[4], const float* a0)
{
    static const float zero[4] = { 0, 0, 0, 0 };
    uint32_t type = (t >> 28) & 7, num = t & 0x7FF, mod = (t >> 24) & 0xF, sw = (t >> 16) & 0xFF;
    const float* s = zero;
    if (type == R_TEMP && num < 12)
        s = r[num];
    else if (type == R_INPUT && num < GFX_NREGS)
        s = v[num];
    else if (type == R_CONST)
    {
        const float fa = a0[0];
        int i = (int)num + ((t & 0x2000) && fa > -256.0f && fa < 256.0f ? (int)fa : 0); /* as the translation: int(a0.x), clamped */
        s = c[i < 0 ? 0 : i > GFX_NVSC - 1 ? GFX_NVSC - 1 : i];
    }
    else if (type == R_ADDR)
        s = a0;
    for (int j = 0; j < 4; ++j)
        out[j] = s[(sw >> (2 * j)) & 3];
    if (mod == 1)
        for (int j = 0; j < 4; ++j)
            out[j] = -out[j];
    return out;
}

static void cpu_dst(uint32_t d, const float value[4], float (*r)[4], float* a0, float* opos)
{
    uint32_t type = (d >> 28) & 7, num = d & 0x7FF, mask = (d >> 16) & 0xF;
    float* o = type == R_TEMP && num < 12 ? r[num] : type == R_ADDR ? a0 : type == R_RASTOUT && num == 0 ? opos : NULL;
    if (!o)
        return;
    for (int j = 0; j < 4; ++j)
        if (!mask || (mask & (1u << j)))
            o[j] = (d >> 20) & 1 ? fminf(fmaxf(value[j], 0.0f), 1.0f) : value[j];
}

static int cpu_fetch(const GfxDraw* d, int reg, float out[4])
{
    const GfxElem* e = &d->vs.el[reg];
    out[0] = out[1] = out[2] = 0.0f, out[3] = 1.0f;
    if (!e->used)
        return 1;
    static const uint8_t bytes[] = { 4, 8, 12, 16, 4, 4, 4, 8 };
    const uint8_t* p = (const uint8_t*)d->cpu[e->stream];
    const int32_t at = d->u.offset[reg];
    if (!p || e->type > GFX_SHORT4 || at < 0 || (uint32_t)at + bytes[e->type] > d->cpu_size[e->stream])
        return 0;
    p += at;
    uint32_t w[4];
    memcpy(w, p, bytes[e->type]);
    switch (e->type)
    {
    case GFX_FLOAT4: memcpy(&out[3], &w[3], 4); /* fall through */
    case GFX_FLOAT3: memcpy(&out[2], &w[2], 4); /* fall through */
    case GFX_FLOAT2: memcpy(&out[1], &w[1], 4); /* fall through */
    case GFX_FLOAT1: memcpy(&out[0], &w[0], 4); break;
    case GFX_D3DCOLOR:
        out[0] = (float)((w[0] >> 16) & 255) / 255.0f, out[1] = (float)((w[0] >> 8) & 255) / 255.0f;
        out[2] = (float)(w[0] & 255) / 255.0f, out[3] = (float)(w[0] >> 24) / 255.0f;
        break;
    case GFX_UBYTE4:
        for (int j = 0; j < 4; ++j)
            out[j] = (float)((w[0] >> (8 * j)) & 255);
        break;
    case GFX_SHORT4:
        out[2] = (float)(int16_t)(w[1] & 0xFFFF), out[3] = (float)(int16_t)(w[1] >> 16); /* fall through */
    case GFX_SHORT2:
        out[0] = (float)(int16_t)(w[0] & 0xFFFF), out[1] = (float)(int16_t)(w[0] >> 16);
        break;
    }
    return 1;
}

/* pos: NULL for the first vertex's own position, else a position (x, y, z) the function is run on in its place - the
 * grass (grass.c) finds a zone piece's whole transform by running its function over a few chosen points */
static int clip_eval(const GfxDraw* d, const float* pos, float out[4])
{
    float v[GFX_NREGS][4];
    for (int i = 0; i < GFX_NREGS; ++i)
    {
        if (pos && i == GFX_R_POSITION)
        {
            v[i][0] = pos[0], v[i][1] = pos[1], v[i][2] = pos[2], v[i][3] = 1.0f;
            continue;
        }
        if (!cpu_fetch(d, i, v[i]))
            return 0;
    }
    if (d->vs.rhw)
        return 0;
    if (!d->vs.prog)
    {
        /* the fixed function: mul(u.wvp, P), the matrix as HLSL packs it */
        const float* m = d->u.wvp;
        for (int j = 0; j < 4; ++j)
            out[j] = v[GFX_R_POSITION][0] * m[j] + v[GFX_R_POSITION][1] * m[4 + j] + v[GFX_R_POSITION][2] * m[8 + j] + m[12 + j];
        return 1;
    }
    const uint32_t* t = d->vs_tokens;
    if (!t || (t[0] & 0xFFFF0000u) != 0xFFFE0000u)
        return 0;
    const float(*c)[4] = (const float(*)[4])d->u.vsc;
    float r[12][4], a0[4] = { 0, 0, 0, 0 }, opos[4] = { 0, 0, 0, 1 }, s0[4], s1[4], s2[4], e[4];
    memset(r, 0, sizeof r);
    for (uint32_t i = 1; i < 4096;)
    {
        uint32_t tok = t[i], op = tok & 0xFFFF;
        if (tok == 0x0000FFFFu)
            break;
        if (op == 0xFFFE)
        {
            i += 1 + ((tok >> 16) & 0x7FFF);
            continue;
        }
        const int np = nparams(op);
        if (np < 0)
            return 0;
        const uint32_t* p = &t[i + 1];
        i += 1 + (uint32_t)np;
        if (op == 0 || op == 81)
            continue;
        if (op >= 20 && op <= 24) /* m4x4 .. m3x2 */
        {
            const int rows = op == 20 || op == 22 ? 4 : op == 24 ? 2 : 3, three = op >= 22;
            cpu_src(s0, p[1], r, v, c, a0);
            memset(e, 0, sizeof e);
            for (int k = 0; k < rows; ++k)
            {
                cpu_src(s1, p[2] + (uint32_t)k, r, v, c, a0);
                e[k] = s0[0] * s1[0] + s0[1] * s1[1] + s0[2] * s1[2] + (three ? 0.0f : s0[3] * s1[3]);
            }
            const uint32_t mask = (1u << rows) - 1u;
            cpu_dst((p[0] & ~0x000F0000u) | (mask << 16), e, r, a0, opos);
            continue;
        }
        if (np >= 2)
            cpu_src(s0, p[1], r, v, c, a0);
        if (np >= 3)
            cpu_src(s1, p[2], r, v, c, a0);
        if (np >= 4)
            cpu_src(s2, p[3], r, v, c, a0);
        switch (op)
        {
        case 1: memcpy(e, s0, sizeof e); break;
        case 2: for (int j = 0; j < 4; ++j) e[j] = s0[j] + s1[j]; break;
        case 3: for (int j = 0; j < 4; ++j) e[j] = s0[j] - s1[j]; break;
        case 4: for (int j = 0; j < 4; ++j) e[j] = s0[j] * s1[j] + s2[j]; break;
        case 5: for (int j = 0; j < 4; ++j) e[j] = s0[j] * s1[j]; break;
        case 6: e[0] = e[1] = e[2] = e[3] = s0[3] == 0.0f ? INFINITY : 1.0f / s0[3]; break;
        case 7: e[0] = e[1] = e[2] = e[3] = s0[3] == 0.0f ? INFINITY : 1.0f / sqrtf(fabsf(s0[3])); break;
        case 8: e[0] = e[1] = e[2] = e[3] = s0[0] * s1[0] + s0[1] * s1[1] + s0[2] * s1[2]; break;
        case 9: e[0] = e[1] = e[2] = e[3] = s0[0] * s1[0] + s0[1] * s1[1] + s0[2] * s1[2] + s0[3] * s1[3]; break;
        case 10: for (int j = 0; j < 4; ++j) e[j] = fminf(s0[j], s1[j]); break;
        case 11: for (int j = 0; j < 4; ++j) e[j] = fmaxf(s0[j], s1[j]); break;
        case 12: for (int j = 0; j < 4; ++j) e[j] = s0[j] < s1[j] ? 1.0f : 0.0f; break;
        case 13: for (int j = 0; j < 4; ++j) e[j] = s0[j] >= s1[j] ? 1.0f : 0.0f; break;
        case 14: case 78: e[0] = e[1] = e[2] = e[3] = exp2f(s0[3]); break;
        case 15: case 79: e[0] = e[1] = e[2] = e[3] = s0[3] == 0.0f ? -INFINITY : log2f(fabsf(s0[3])); break;
        case 16:
            e[0] = 1.0f, e[1] = fmaxf(s0[0], 0.0f), e[3] = 1.0f;
            e[2] = s0[0] > 0.0f && s0[1] > 0.0f ? powf(s0[1], fminf(fmaxf(s0[3], -127.9961f), 127.9961f)) : 0.0f;
            break;
        case 17: e[0] = 1.0f, e[1] = s0[1] * s1[1], e[2] = s0[2], e[3] = s1[3]; break;
        case 18: for (int j = 0; j < 4; ++j) e[j] = s2[j] + (s1[j] - s2[j]) * s0[j]; break;
        case 19: for (int j = 0; j < 4; ++j) e[j] = s0[j] - floorf(s0[j]); break;
        default: return 0;
        }
        cpu_dst(p[0], e, r, a0, opos);
    }
    memcpy(out, opos, sizeof opos);
    return 1;
}

int gfx_draw_clip0(const GfxDraw* d, float out[4])
{
    return clip_eval(d, NULL, out);
}

int gfx_draw_clip_pos(const GfxDraw* d, const float pos[3], float out[4])
{
    return clip_eval(d, pos, out);
}
