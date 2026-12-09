/* Viewmodel normal/specular shader injection with automatic fallback to stock shaders. */
#include "glshim_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    SHAD_NONE = 0,
    SHAD_VIEWMODEL_3D = 1,
    SHAD_WORLD_LM_3D = 2,
};

enum {
    MAX_SHADERS = 512,
    MAX_PROGS = 512,
};

struct tracked_shader {
    GLuint id;
    GLenum type;
    uint8_t role;
    uint8_t fallback_stage;
    char *orig_src;
    char *defs_src;
};

struct tracked_prog {
    GLuint id;
    uint8_t role;
    GLuint vs_id;
    GLuint fs_id;
    GLint u_nmap;
    GLint u_smap;
    GLint u_has_n;
    GLint u_has_s;
    GLint u_skin_mode;
    int samplers_init;
    int last_has_n;
    int last_has_s;
    int last_skin_mode;
};

static struct tracked_shader g_shaders[MAX_SHADERS];
static struct tracked_prog g_progs[MAX_PROGS];
static int g_vm_pbr_logged;
static int g_world_pbr_logged;

static int find_shader_idx(GLuint id) {
    for (int i = 0; i < MAX_SHADERS; ++i) {
        if (g_shaders[i].id == id) {
            return i;
        }
    }
    return -1;
}

static int find_prog_idx(GLuint id) {
    for (int i = 0; i < MAX_PROGS; ++i) {
        if (g_progs[i].id == id) {
            return i;
        }
    }
    return -1;
}

static int find_or_alloc_prog(GLuint id) {
    int existing = find_prog_idx(id);
    if (existing >= 0) {
        return existing;
    }
    for (int i = 0; i < MAX_PROGS; ++i) {
        if (g_progs[i].id == 0) {
            memset(&g_progs[i], 0, sizeof(g_progs[i]));
            g_progs[i].id = id;
            g_progs[i].u_nmap = -1;
            g_progs[i].u_smap = -1;
            g_progs[i].u_has_n = -1;
            g_progs[i].u_has_s = -1;
            g_progs[i].u_skin_mode = -1;
            g_progs[i].last_has_n = -1;
            g_progs[i].last_has_s = -1;
            g_progs[i].last_skin_mode = -1;
            return i;
        }
    }
    return -1;
}

/* Supports GL_OES_standard_derivatives on GLES and built-in derivatives on desktop GL. */
static int has_deriv_support(void) {
    static int checked = -1;
    if (checked < 0) {
        const char *exts = g_real_gl.GetString
                               ? (const char *)g_real_gl.GetString(SHIM_GL_EXTENSIONS)
                               : NULL;
        const char *ver = g_real_gl.GetString
                              ? (const char *)g_real_gl.GetString(SHIM_GL_VERSION)
                              : NULL;
        int is_es = ver && strstr(ver, "OpenGL ES") != NULL;
        if (!is_es && ver) {
            checked = 1;
        } else {
            checked = (exts && strstr(exts, "GL_OES_standard_derivatives") != NULL) ? 1 : 0;
        }
    }
    return checked;
}

static char *extract_replace_defines(const char *src) {
    size_t cap = 512, len = 0;
    char *out = malloc(cap);
    if (!out) {
        return NULL;
    }
    out[0] = '\0';
    const char *p = src;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t l = nl ? (size_t)(nl - p) : strlen(p);
        while (l > 0 && p[l - 1] == '\r') {
            l--;
        }
        if (strncmp(p, "#if ", 4) == 0 || strncmp(p, "attribute ", 10) == 0 ||
            strncmp(p, "uniform ", 8) == 0 || strncmp(p, "void ", 5) == 0) {
            break;
        }
        if (strncmp(p, "#define ", 8) == 0) {
            if (len + l + 2 >= cap) {
                cap *= 2;
                char *grown = realloc(out, cap);
                if (!grown) {
                    break;
                }
                out = grown;
            }
            memcpy(out + len, p, l);
            len += l;
            out[len++] = '\n';
            out[len] = '\0';
        }
        if (!nl) {
            break;
        }
        p = nl + 1;
    }
    return out;
}

static const char *VS_VIEWMODEL_BODY =
    "#ifdef GL_ES\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "#define HP highp\n"
    "#else\n"
    "#define HP mediump\n"
    "#endif\n"
    "#else\n"
    "#define lowp\n"
    "#define mediump\n"
    "#define highp\n"
    "#define HP\n"
    "#endif\n"
    "attribute highp vec4 inVert;\n"
    "uniform highp mat4 inPMVMat;\n"
    "#if defined(UV0_STREAM)\n"
    "attribute mediump vec2 inUV0;\n"
    "uniform mediump vec2 inUVOffset;\n"
    "uniform mediump vec2 inUVScale;\n"
    "varying mediump vec2 outUV;\n"
    "#endif\n"
    "#if defined(UV1_STREAM)\n"
    "attribute mediump vec2 inUV1;\n"
    "uniform mediump vec2 inUV1Scale;\n"
    "varying mediump vec2 outUV1;\n"
    "#endif\n"
    "#if defined(COL_STREAM)\n"
    "attribute lowp vec4 inCol;\n"
    "#else\n"
    "uniform lowp vec4 inMaterialAmbient;\n"
    "#endif\n"
    "varying lowp vec4 outCol;\n"
    "#if defined(FAST_FOG)\n"
    "uniform mediump float inFogNear;\n"
    "uniform mediump float inFogRange;\n"
    "uniform lowp vec4 inFogColour;\n"
    "varying lowp vec4 outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "uniform mediump float inFogNear;\n"
    "uniform mediump float inFogRange;\n"
    "varying lowp float outFog;\n"
    "#endif\n"
    "attribute mediump vec4 inNorm;\n"
    "attribute mediump vec4 inSkinWeights;\n"
    "attribute mediump vec4 inSkinIndices;\n"
    "uniform highp mat4 inSkinMats[32];\n"
    "#if defined(LIGHT_AMBIENT)\n"
    "uniform mediump vec4 inAmbient;\n"
    "#endif\n"
    "#if defined(LIGHT_EMISSIVE)\n"
    "uniform mediump vec4 inEmissive;\n"
    "#endif\n"
    "#if defined(LIGHT_DIFFUSE)\n"
    "uniform mediump vec4 inDiffuse;\n"
    "uniform mediump vec3 inDiffuseDir;\n"
    "uniform mediump vec4 inMaterialDiffuse;\n"
    "#endif\n"
    "varying HP vec3 vViewPos;\n"
    "varying HP vec3 vViewNorm;\n"
    "varying mediump vec3 vViewLight;\n"
    "varying mediump vec2 vClipXY;\n"
    "void main(void) {\n"
    "    highp mat4 mX = inSkinMats[int(inSkinIndices.x)];\n"
    "    highp mat4 mY = inSkinMats[int(inSkinIndices.y)];\n"
    "    highp mat4 mZ = inSkinMats[int(inSkinIndices.z)];\n"
    "    highp mat4 mW = inSkinMats[int(inSkinIndices.w)];\n"
    "    highp vec4 skPos = (inVert * mX) * inSkinWeights.x;\n"
    "    skPos += (inVert * mY) * inSkinWeights.y;\n"
    "    skPos += (inVert * mZ) * inSkinWeights.z;\n"
    "    skPos += (inVert * mW) * inSkinWeights.w;\n"
    "    gl_Position = inPMVMat * skPos;\n"
    "    highp vec4 nWZ = vec4(inNorm.xyz, 0.0);\n"
    "    highp vec3 skN = (nWZ * mX).xyz * inSkinWeights.x;\n"
    "    skN += (nWZ * mY).xyz * inSkinWeights.y;\n"
    "    skN += (nWZ * mZ).xyz * inSkinWeights.z;\n"
    "    skN += (nWZ * mW).xyz * inSkinWeights.w;\n"
    "    highp float skN2 = dot(skN, skN);\n"
    "    highp vec3 norm = (skN2 > 1e-8) ? (skN * inversesqrt(skN2)) : vec3(0.0, 0.0, 1.0);\n"
    "    highp vec3 r0 = normalize(vec3(inPMVMat[0][0], inPMVMat[1][0], inPMVMat[2][0]) + vec3(1e-6, 0.0, 0.0));\n"
    "    highp vec3 r1 = normalize(vec3(inPMVMat[0][1], inPMVMat[1][1], inPMVMat[2][1]) + vec3(0.0, 1e-6, 0.0));\n"
    "    highp vec3 r2 = -normalize(vec3(inPMVMat[0][2], inPMVMat[1][2], inPMVMat[2][2]) + vec3(0.0, 0.0, 1e-6));\n"
    "    vViewPos = vec3(dot(r0, skPos.xyz), dot(r1, skPos.xyz), dot(r2, skPos.xyz));\n"
    "    highp vec3 vn = vec3(dot(r0, norm), dot(r1, norm), dot(r2, norm));\n"
    "    highp float vn2 = dot(vn, vn);\n"
    "    vViewNorm = (vn2 > 1e-8) ? (vn * inversesqrt(vn2)) : vec3(0.0, 0.0, 1.0);\n"
    "    vClipXY = gl_Position.xy / max(abs(gl_Position.w), 0.001);\n"
    "#if defined(LIGHT_DIFFUSE)\n"
    "    highp float l2d = dot(inDiffuseDir, inDiffuseDir);\n"
    "    highp vec3 lraw = (l2d > 1e-8) ? (inDiffuseDir * inversesqrt(l2d)) : vec3(0.25, 0.85, 0.45);\n"
    "    highp vec3 vl = vec3(dot(r0, lraw), dot(r1, lraw), dot(r2, lraw));\n"
    "    highp float vl2 = dot(vl, vl);\n"
    "    vViewLight = (vl2 > 1e-8) ? (vl * inversesqrt(vl2)) : vec3(0.25, 0.85, 0.45);\n"
    "#else\n"
    "    vViewLight = normalize(vec3(0.25, 0.85, 0.45));\n"
    "#endif\n"
    "#if defined(FAST_FOG)\n"
    "    HP float ffr = (abs(inFogRange) > 1e-5) ? inFogRange : 1.0;\n"
    "    outFogCol = inFogColour * clamp((gl_Position.z - inFogNear) / ffr, 0.0, 1.0);\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "    HP float fr = (abs(inFogRange) > 1e-5) ? inFogRange : 1.0;\n"
    "    outFog = (gl_Position.z - inFogNear) / fr;\n"
    "#endif\n"
    "#if defined(UV0_STREAM)\n"
    "    outUV = inUV0 * inUVScale + inUVOffset;\n"
    "#endif\n"
    "#if defined(UV1_STREAM)\n"
    "    outUV1 = inUV1 * inUV1Scale;\n"
    "#endif\n"
    "    mediump vec4 baseCol =\n"
    "#if defined(LIGHT_EMISSIVE)\n"
    "        inEmissive;\n"
    "#else\n"
    "        vec4(0.0);\n"
    "#endif\n"
    "    mediump vec4 matCol =\n"
    "#if defined(COL_STREAM)\n"
    "        inCol;\n"
    "#else\n"
    "        inMaterialAmbient;\n"
    "#endif\n"
    "#if defined(LIGHT_AMBIENT)\n"
    "    baseCol += inAmbient * matCol;\n"
    "#else\n"
    "    baseCol += matCol;\n"
    "#endif\n"
    "#if defined(LIGHT_DIFFUSE)\n"
    "    mediump vec4 matDif =\n"
    "#if defined(COL_STREAM)\n"
    "        inCol;\n"
    "#else\n"
    "        inMaterialDiffuse;\n"
    "#endif\n"
    "    baseCol.rgb += max(matDif.rgb, vec3(0.0)) * max(inDiffuse.rgb, vec3(0.0)) * max(dot(lraw, norm), 0.0);\n"
    "#endif\n"
    "    outCol = clamp(baseCol, vec4(0.0), vec4(8.0, 8.0, 8.0, 1.0));\n"
    "}\n";

static const char *FS_VIEWMODEL_BODY =
    "#ifdef GL_ES\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "#define HP highp\n"
    "#else\n"
    "#define HP mediump\n"
    "#endif\n"
    "precision mediump float;\n"
    "#else\n"
    "#define lowp\n"
    "#define mediump\n"
    "#define highp\n"
    "#define HP\n"
    "#endif\n"
    "uniform sampler2D inSampler0;\n"
    "uniform sampler2D uNormalMap;\n"
    "uniform sampler2D uSpecMap;\n"
    "uniform int uHasNormal;\n"
    "uniform int uHasSpec;\n"
    "uniform int uSkinMode;\n"
    "#if defined(UV0_STREAM)\n"
    "varying mediump vec2 outUV;\n"
    "#endif\n"
    "#if defined(UV1_STREAM)\n"
    "uniform sampler2D inSampler1;\n"
    "varying mediump vec2 outUV1;\n"
    "#endif\n"
    "varying lowp vec4 outCol;\n"
    "#if defined(FAST_FOG)\n"
    "varying lowp vec4 outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "varying lowp float outFog;\n"
    "uniform lowp vec4 inFogColour;\n"
    "#endif\n"
    "#if defined(ALPHA_TEST)\n"
    "uniform lowp float inAlphaTestValue;\n"
    "#endif\n"
    "varying HP vec3 vViewPos;\n"
    "varying HP vec3 vViewNorm;\n"
    "varying mediump vec3 vViewLight;\n"
    "varying mediump vec2 vClipXY;\n"
    "void main(void) {\n"
    "    mediump vec2 uv0 =\n"
    "#if defined(UV0_STREAM)\n"
    "        outUV;\n"
    "#else\n"
    "        vec2(0.0);\n"
    "#endif\n"
    "    lowp vec4 alb = texture2D(inSampler0, uv0);\n"
    "#if defined(ALPHA_TEST)\n"
    "#if ALPHA_TEST == 1\n"
    "    discard;\n"
    "#elif ALPHA_TEST == 2\n"
    "    if (alb.a * outCol.a >= inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 3\n"
    "    if (alb.a * outCol.a != inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 4\n"
    "    if (alb.a * outCol.a > inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 5\n"
    "    if (alb.a * outCol.a <= inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 6\n"
    "    if (alb.a * outCol.a == inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 7\n"
    "    if (alb.a * outCol.a < inAlphaTestValue) discard;\n"
    "#endif\n"
    "#endif\n"
    "    /* Graceful fallback: stock vertex-lit diffuse shading when no normal/spec map is active. */\n"
    "    if (uSkinMode != 1) {\n"
    "        lowp vec4 matteCol = vec4(outCol.rgb * alb.rgb, alb.a * outCol.a);\n"
    "#if defined(FAST_FOG)\n"
    "        matteCol += outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "        matteCol = mix(matteCol, vec4(inFogColour.xyz, matteCol.a), clamp(outFog, 0.0, 1.0));\n"
    "#endif\n"
    "        gl_FragColor = matteCol;\n"
    "        return;\n"
    "    }\n"
    "    HP float vnLen2 = dot(vViewNorm, vViewNorm);\n"
    "    HP vec3 N = (vnLen2 > 1e-8) ? (vViewNorm * inversesqrt(vnLen2)) : vec3(0.0, 0.0, 1.0);\n"
    "#if defined(BOZ_HAS_DERIV) && defined(UV0_STREAM)\n"
    "#ifdef BOZ_PERF_TIER\n"
    "    if (uHasNormal == 1) {\n"
    "        HP vec3 dp1 = dFdx(vViewPos);\n"
    "        HP vec3 dp2 = dFdy(vViewPos);\n"
    "        mediump vec2 duv1 = dFdx(uv0);\n"
    "        mediump vec2 duv2 = dFdy(uv0);\n"
    "        HP vec3 dp2p = cross(dp2, N);\n"
    "        HP vec3 dp1p = cross(N, dp1);\n"
    "        HP vec3 T = dp2p * duv1.x + dp1p * duv2.x;\n"
    "        HP vec3 B = dp2p * duv1.y + dp1p * duv2.y;\n"
    "        HP float tbMax = max(dot(T, T), dot(B, B));\n"
    "        if (tbMax > 1e-8 && tbMax < 1e12) {\n"
    "            HP float invmax = inversesqrt(tbMax);\n"
    "            mediump vec3 mapN = texture2D(uNormalMap, uv0).xyz * 2.0 - 1.0;\n"
    "            HP vec3 Nc = T * (mapN.x * invmax) + B * (mapN.y * invmax) + N * max(mapN.z, 0.12);\n"
    "            HP float nc2 = dot(Nc, Nc);\n"
    "            if (nc2 > 1e-8) N = Nc * inversesqrt(nc2);\n"
    "        }\n"
    "    }\n"
    "#else\n"
    "    HP vec3 dp1 = dFdx(vViewPos);\n"
    "    HP vec3 dp2 = dFdy(vViewPos);\n"
    "    mediump vec2 duv1 = dFdx(uv0);\n"
    "    mediump vec2 duv2 = dFdy(uv0);\n"
    "    HP vec3 dp2p = cross(dp2, N);\n"
    "    HP vec3 dp1p = cross(N, dp1);\n"
    "    HP vec3 T = dp2p * duv1.x + dp1p * duv2.x;\n"
    "    HP vec3 B = dp2p * duv1.y + dp1p * duv2.y;\n"
    "    HP float tbMax = max(dot(T, T), dot(B, B));\n"
    "    if (tbMax > 1e-8 && tbMax < 1e12) {\n"
    "        HP float invmax = inversesqrt(tbMax);\n"
    "        HP vec3 Norig = N;\n"
    "        if (uHasNormal == 1) {\n"
    "            mediump vec3 mapN = texture2D(uNormalMap, uv0).xyz * 2.0 - 1.0;\n"
    "            HP vec3 Nc = T * (mapN.x * invmax) + B * (mapN.y * invmax) + Norig * max(mapN.z, 0.12);\n"
    "            HP float nc2 = dot(Nc, Nc);\n"
    "            if (nc2 > 1e-8) N = Nc * inversesqrt(nc2);\n"
    "        } else {\n"
    "            HP float hC = dot(alb.rgb, vec3(0.299, 0.587, 0.114));\n"
    "            HP float hX = dot(texture2D(inSampler0, uv0 + vec2(1.0 / 1024.0, 0.0)).rgb, vec3(0.299, 0.587, 0.114));\n"
    "            HP float hY = dot(texture2D(inSampler0, uv0 + vec2(0.0, 1.0 / 1024.0)).rgb, vec3(0.299, 0.587, 0.114));\n"
    "            HP vec3 bN = normalize(vec3((hC - hX) * 3.2, (hC - hY) * 3.2, 1.0));\n"
    "            HP vec3 Nc = T * (bN.x * invmax) + B * (bN.y * invmax) + Norig * bN.z;\n"
    "            HP float nc2 = dot(Nc, Nc);\n"
    "            if (nc2 > 1e-8) N = Nc * inversesqrt(nc2);\n"
    "        }\n"
    "    }\n"
    "#endif\n"
    "#endif\n"
    "    HP vec3 Vraw = vec3(-vClipXY.x * 0.52, -vClipXY.y * 0.30, 1.0);\n"
    "    HP vec3 V = Vraw * inversesqrt(max(dot(Vraw, Vraw), 1e-6));\n"
    "    HP vec3 L1raw = vViewLight + vec3(0.12, 0.28, 0.35);\n"
    "    HP float l1_2 = dot(L1raw, L1raw);\n"
    "#ifdef BOZ_PERF_TIER\n"
    "    HP vec3 L1 = (l1_2 > 1e-6) ? (L1raw * inversesqrt(l1_2)) : vec3(0.25, 0.65, 0.72);\n"
    "#else\n"
    "    HP vec3 L1 = (l1_2 > 1e-6) ? (L1raw * inversesqrt(l1_2)) : normalize(vec3(0.25, 0.65, 0.72));\n"
    "    HP vec3 L2 = normalize(vec3(-0.42, 0.78, 0.46));\n"
    "#endif\n"
    "    HP float specMask = 0.45;\n"
    "    HP float shininess = 32.0;\n"
    "    mediump vec3 specTint = vec3(1.0, 0.98, 0.94);\n"
    "    if (uHasSpec == 1) {\n"
    "        lowp vec4 sm = texture2D(uSpecMap, uv0);\n"
    "        specMask = dot(sm.rgb, vec3(0.33, 0.50, 0.17));\n"
    "        shininess = mix(12.0, 72.0, clamp(sm.a, 0.0, 1.0));\n"
    "        specTint = mix(vec3(1.0), alb.rgb * 1.3 + 0.25, 0.55);\n"
    "    } else {\n"
    "        HP float mx = max(alb.r, max(alb.g, alb.b));\n"
    "        HP float mn = min(alb.r, min(alb.g, alb.b));\n"
    "        HP float sat = (mx > 0.01) ? ((mx - mn) / mx) : 0.0;\n"
    "        HP float lum = dot(alb.rgb, vec3(0.299, 0.587, 0.114));\n"
    "        HP float isWarmNonMetal = step(alb.b * 1.32, alb.r) * smoothstep(0.18, 0.45, sat);\n"
    "        HP float isGold = step(alb.b * 1.45, alb.r) * step(alb.b * 1.25, alb.g) * smoothstep(0.32, 0.60, lum);\n"
    "        HP float metalMask = clamp(1.0 - isWarmNonMetal + isGold * 1.25, 0.08, 1.0);\n"
    "        specMask = mix(0.10, 0.72, metalMask) * smoothstep(0.04, 0.26, lum + 0.08);\n"
    "        shininess = mix(14.0, 52.0, metalMask);\n"
    "        specTint = mix(vec3(0.95, 0.97, 1.0), vec3(1.05, 0.92, 0.62), isGold);\n"
    "    }\n"
    "    HP vec3 H1raw = L1 + V;\n"
    "    HP float h1_2 = dot(H1raw, H1raw);\n"
    "    HP vec3 H1 = (h1_2 > 1e-6) ? (H1raw * inversesqrt(h1_2)) : N;\n"
    "    HP float ndl1 = clamp(dot(N, L1), 0.0, 1.0);\n"
    "    HP float ndv = clamp(dot(N, V), 0.0, 1.0);\n"
    "    HP float ndh1 = clamp(dot(N, H1), 0.0, 1.0);\n"
    "#ifdef BOZ_PERF_TIER\n"
    "    HP float specDen = max(ndh1 + shininess * (1.0 - ndh1) * 0.25, 0.001);\n"
    "    HP float specRaw = ndh1 / specDen;\n"
    "    HP float spec1 = specRaw * specRaw * (0.65 + 0.35 * ndl1);\n"
    "    HP float fresBase = clamp(1.0 - ndv, 0.0, 1.0);\n"
    "    HP float fresnel = (fresBase * fresBase * fresBase) * (0.14 + 0.42 * specMask);\n"
    "    HP vec3 lit = max(outCol.rgb, vec3(0.0)) * alb.rgb * (0.88 + 0.28 * ndl1);\n"
    "    lit += specTint * (spec1 * specMask * 0.90 + fresnel * mix(vec3(0.65, 0.72, 0.82), alb.rgb, 0.4));\n"
    "#else\n"
    "    HP vec3 H2raw = L2 + V;\n"
    "    HP float h2_2 = dot(H2raw, H2raw);\n"
    "    HP vec3 H2 = (h2_2 > 1e-6) ? (H2raw * inversesqrt(h2_2)) : N;\n"
    "    HP float ndl2 = clamp(dot(N, L2), 0.0, 1.0);\n"
    "    HP float ndh2 = clamp(dot(N, H2), 0.0, 1.0);\n"
    "    HP float spec1 = (ndh1 > 1e-4) ? (pow(max(ndh1, 1e-4), shininess) * (0.65 + 0.35 * ndl1)) : 0.0;\n"
    "    HP float spec2 = (ndh2 > 1e-4) ? (pow(max(ndh2, 1e-4), shininess * 0.75) * 0.45 * (0.5 + 0.5 * ndl2)) : 0.0;\n"
    "    HP float fresBase = clamp(1.0 - ndv, 0.0, 1.0);\n"
    "    HP float fresnel = (fresBase > 1e-4) ? (pow(max(fresBase, 1e-4), 3.2) * (0.14 + 0.42 * specMask)) : 0.0;\n"
    "    HP vec3 lit = max(outCol.rgb, vec3(0.0)) * alb.rgb * (0.86 + 0.24 * ndl1 + 0.10 * ndl2);\n"
    "    lit += specTint * ((spec1 + spec2) * specMask * 0.85 + fresnel * mix(vec3(0.65, 0.72, 0.82), alb.rgb, 0.4));\n"
    "#endif\n"
    "    mediump vec4 fragColor = vec4(clamp(lit, vec3(0.0), vec3(8.0)), clamp(alb.a * outCol.a, 0.0, 1.0));\n"
    "#if defined(FAST_FOG)\n"
    "    fragColor += outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "    fragColor = mix(fragColor, vec4(inFogColour.xyz, fragColor.a), clamp(outFog, 0.0, 1.0));\n"
    "#endif\n"
    "    gl_FragColor = fragColor;\n"
    "}\n";

static const char *VS_WORLD_LM_BODY =
    "#ifdef GL_ES\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "#define HP highp\n"
    "#else\n"
    "#define HP mediump\n"
    "#endif\n"
    "#else\n"
    "#define lowp\n"
    "#define mediump\n"
    "#define highp\n"
    "#define HP\n"
    "#endif\n"
    "attribute highp vec4 inVert;\n"
    "uniform highp mat4 inPMVMat;\n"
    "attribute mediump vec2 inUV0;\n"
    "uniform mediump vec2 inUVOffset;\n"
    "uniform mediump vec2 inUVScale;\n"
    "attribute mediump vec2 inUV1;\n"
    "uniform mediump vec2 inUV1Scale;\n"
    "varying mediump vec2 outUV;\n"
    "varying mediump vec2 outUV1;\n"
    "#if defined(COL_STREAM)\n"
    "attribute lowp vec4 inCol;\n"
    "#else\n"
    "uniform lowp vec4 inMaterialAmbient;\n"
    "#endif\n"
    "varying lowp vec4 outCol;\n"
    "#if defined(FAST_FOG)\n"
    "uniform mediump float inFogNear;\n"
    "uniform mediump float inFogRange;\n"
    "uniform lowp vec4 inFogColour;\n"
    "varying lowp vec4 outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "uniform mediump float inFogNear;\n"
    "uniform mediump float inFogRange;\n"
    "varying lowp float outFog;\n"
    "#endif\n"
    "varying HP vec3 vViewVert;\n"
    "varying mediump vec2 vClipXY;\n"
    "void main(void) {\n"
    "    gl_Position = inPMVMat * inVert;\n"
    "    HP vec3 r0 = normalize(vec3(inPMVMat[0][0], inPMVMat[1][0], inPMVMat[2][0]) + vec3(1e-6, 0.0, 0.0));\n"
    "    HP vec3 r1 = normalize(vec3(inPMVMat[0][1], inPMVMat[1][1], inPMVMat[2][1]) + vec3(0.0, 1e-6, 0.0));\n"
    "    HP vec3 r2 = -normalize(vec3(inPMVMat[0][2], inPMVMat[1][2], inPMVMat[2][2]) + vec3(0.0, 0.0, 1e-6));\n"
    "    vViewVert = vec3(dot(r0, inVert.xyz), dot(r1, inVert.xyz), dot(r2, inVert.xyz));\n"
    "    vClipXY = gl_Position.xy / max(abs(gl_Position.w), 0.001);\n"
    "#if defined(FAST_FOG)\n"
    "    HP float ffr = (abs(inFogRange) > 1e-5) ? inFogRange : 1.0;\n"
    "    outFogCol = inFogColour * clamp((gl_Position.z - inFogNear) / ffr, 0.0, 1.0);\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "    HP float fr = (abs(inFogRange) > 1e-5) ? inFogRange : 1.0;\n"
    "    outFog = (gl_Position.z - inFogNear) / fr;\n"
    "#endif\n"
    "    outUV = inUV0 * inUVScale + inUVOffset;\n"
    "    outUV1 = inUV1 * inUV1Scale;\n"
    "#if defined(COL_STREAM)\n"
    "    outCol = inCol;\n"
    "#else\n"
    "    outCol = inMaterialAmbient;\n"
    "#endif\n"
    "}\n";

static const char *FS_WORLD_LM_BODY =
    "#ifdef GL_ES\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "#define HP highp\n"
    "#else\n"
    "#define HP mediump\n"
    "#endif\n"
    "precision mediump float;\n"
    "#else\n"
    "#define lowp\n"
    "#define mediump\n"
    "#define highp\n"
    "#define HP\n"
    "#endif\n"
    "uniform sampler2D inSampler0;\n"
    "uniform sampler2D inSampler1;\n"
    "uniform sampler2D uNormalMap;\n"
    "uniform sampler2D uSpecMap;\n"
    "uniform int uHasNormal;\n"
    "uniform int uHasSpec;\n"
    "varying mediump vec2 outUV;\n"
    "varying mediump vec2 outUV1;\n"
    "varying lowp vec4 outCol;\n"
    "#if defined(FAST_FOG)\n"
    "varying lowp vec4 outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "varying lowp float outFog;\n"
    "uniform lowp vec4 inFogColour;\n"
    "#endif\n"
    "#if defined(ALPHA_TEST)\n"
    "uniform lowp float inAlphaTestValue;\n"
    "#endif\n"
    "varying HP vec3 vViewVert;\n"
    "varying mediump vec2 vClipXY;\n"
    "void main(void) {\n"
    "    lowp vec4 alb = texture2D(inSampler0, outUV);\n"
    "    lowp vec4 lm = texture2D(inSampler1, outUV1);\n"
    "#if defined(ALPHA_TEST)\n"
    "#if ALPHA_TEST == 1\n"
    "    discard;\n"
    "#elif ALPHA_TEST == 2\n"
    "    if (alb.a * outCol.a >= inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 3\n"
    "    if (alb.a * outCol.a != inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 4\n"
    "    if (alb.a * outCol.a > inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 5\n"
    "    if (alb.a * outCol.a <= inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 6\n"
    "    if (alb.a * outCol.a == inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 7\n"
    "    if (alb.a * outCol.a < inAlphaTestValue) discard;\n"
    "#endif\n"
    "#endif\n"
    "    lowp vec4 base;\n"
    "#if defined(BLEND) && BLEND == 5\n"
    "    base = (outCol * alb) * lm * 2.0;\n"
    "#elif defined(BLEND) && BLEND == 6\n"
    "    base = (outCol * alb) * lm * 4.0;\n"
    "#elif defined(BLEND) && BLEND == 2\n"
    "    base = (outCol * alb) + lm;\n"
    "#elif defined(BLEND) && BLEND == 1\n"
    "    base = vec4((outCol * alb).rgb * (1.0 - lm.a) + lm.rgb * lm.a, (outCol * alb).a);\n"
    "#elif defined(BLEND) && BLEND == 3\n"
    "    base = lm;\n"
    "#elif defined(BLEND) && BLEND == 4\n"
    "    base = (outCol * alb) * vec4(vec3(1.0) - lm.rgb, lm.a);\n"
    "#else\n"
    "    base = (outCol * alb) * lm;\n"
    "#endif\n"
    "#if defined(BOZ_HAS_DERIV)\n"
    "    HP vec3 dp1 = dFdx(vViewVert);\n"
    "    HP vec3 dp2 = dFdy(vViewVert);\n"
    "    mediump vec2 duv1 = dFdx(outUV);\n"
    "    mediump vec2 duv2 = dFdy(outUV);\n"
    "    HP vec3 cN = cross(dp1, dp2);\n"
    "    HP float cN2 = dot(cN, cN);\n"
    "    HP vec3 N = (cN2 > 1e-10 && cN2 < 1e12) ? (cN * inversesqrt(cN2)) : vec3(0.0, 0.0, 1.0);\n"
    "    if (N.z < 0.0) N = -N;\n"
    "    HP vec3 dp2p = cross(dp2, N);\n"
    "    HP vec3 dp1p = cross(N, dp1);\n"
    "    HP vec3 T = dp2p * duv1.x + dp1p * duv2.x;\n"
    "    HP vec3 B = dp2p * duv1.y + dp1p * duv2.y;\n"
    "    HP float tbMax = max(dot(T, T), dot(B, B));\n"
    "    if (tbMax > 1e-8 && tbMax < 1e12) {\n"
    "        HP float invmax = inversesqrt(tbMax);\n"
    "        HP vec3 Norig = N;\n"
    "        if (uHasNormal == 1) {\n"
    "            mediump vec3 mapN = texture2D(uNormalMap, outUV).xyz * 2.0 - 1.0;\n"
    "            HP vec3 Nc = T * (mapN.x * invmax) + B * (mapN.y * invmax) + Norig * max(mapN.z, 0.12);\n"
    "            HP float nc2 = dot(Nc, Nc);\n"
    "            if (nc2 > 1e-8 && nc2 < 1e12) N = Nc * inversesqrt(nc2);\n"
    "        } else {\n"
    "            mediump float hC = dot(alb.rgb, vec3(0.299, 0.587, 0.114));\n"
    "            mediump float hX = dot(texture2D(inSampler0, outUV + vec2(1.0 / 512.0, 0.0)).rgb, vec3(0.299, 0.587, 0.114));\n"
    "            mediump float hY = dot(texture2D(inSampler0, outUV + vec2(0.0, 1.0 / 512.0)).rgb, vec3(0.299, 0.587, 0.114));\n"
    "            HP vec3 bN = normalize(vec3((hC - hX) * 1.4, (hC - hY) * 1.4, 1.0));\n"
    "            HP vec3 Nc = T * (bN.x * invmax) + B * (bN.y * invmax) + Norig * bN.z;\n"
    "            HP float nc2 = dot(Nc, Nc);\n"
    "            if (nc2 > 1e-8 && nc2 < 1e12) N = Nc * inversesqrt(nc2);\n"
    "        }\n"
    "    }\n"
    "    HP vec3 Vraw = vec3(-vClipXY.x * 0.52, -vClipXY.y * 0.30, 1.0);\n"
    "    HP vec3 V = Vraw * inversesqrt(max(dot(Vraw, Vraw), 1e-6));\n"
    "    mediump vec3 L = normalize(vec3(0.22, 0.85, 0.48));\n"
    "    HP vec3 Hraw = L + V;\n"
    "    HP vec3 H = (dot(Hraw, Hraw) > 1e-6) ? (Hraw * inversesqrt(dot(Hraw, Hraw))) : N;\n"
    "    mediump float lmLum = dot(lm.rgb, vec3(0.2126, 0.7152, 0.0722));\n"
    "    mediump float bumpShade = mix(0.93, 1.08, max(dot(N, L), 0.0));\n"
    "    mediump float specVal = 0.0;\n"
    "    HP float shininess = 24.0;\n"
    "    if (uHasSpec == 1) {\n"
    "        lowp vec4 sm = texture2D(uSpecMap, outUV);\n"
    "        specVal = dot(sm.rgb, vec3(0.33, 0.50, 0.17));\n"
    "        shininess = mix(10.0, 56.0, clamp(sm.a, 0.0, 1.0));\n"
    "    } else {\n"
    "        mediump float albLum = dot(alb.rgb, vec3(0.299, 0.587, 0.114));\n"
    "        specVal = 0.22 * smoothstep(0.15, 0.65, albLum);\n"
    "    }\n"
    "    mediump float sheenMask = smoothstep(0.12, 0.55, lmLum);\n"
    "    HP float ndh = clamp(dot(N, H), 0.0, 1.0);\n"
    "    HP float spec = (ndh > 1e-4) ? (pow(max(ndh, 1e-4), shininess) * specVal * sheenMask) : 0.0;\n"
    "    base.rgb = base.rgb * mix(1.0, bumpShade, clamp(lmLum * 2.5, 0.15, 1.0)) + lm.rgb * (alb.rgb * 0.5 + 0.15) * spec * 1.15;\n"
    "#endif\n"
    "#if defined(FAST_FOG)\n"
    "    base += outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "    base = mix(base, vec4(inFogColour.xyz, base.a), clamp(outFog, 0.0, 1.0));\n"
    "#endif\n"
    "    gl_FragColor = base;\n"
    "}\n";

static const char *VS_WORLD_LM_MIN =
    "#ifndef GL_ES\n"
    "#define lowp\n"
    "#define mediump\n"
    "#define highp\n"
    "#endif\n"
    "attribute highp vec4 inVert;\n"
    "uniform highp mat4 inPMVMat;\n"
    "attribute mediump vec2 inUV0;\n"
    "uniform mediump vec2 inUVOffset;\n"
    "uniform mediump vec2 inUVScale;\n"
    "attribute mediump vec2 inUV1;\n"
    "uniform mediump vec2 inUV1Scale;\n"
    "varying mediump vec2 outUV;\n"
    "varying mediump vec2 outUV1;\n"
    "#if defined(COL_STREAM)\n"
    "attribute lowp vec4 inCol;\n"
    "#else\n"
    "uniform lowp vec4 inMaterialAmbient;\n"
    "#endif\n"
    "varying lowp vec4 outCol;\n"
    "#if defined(FAST_FOG)\n"
    "uniform mediump float inFogNear;\n"
    "uniform mediump float inFogRange;\n"
    "uniform lowp vec4 inFogColour;\n"
    "varying lowp vec4 outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "uniform mediump float inFogNear;\n"
    "uniform mediump float inFogRange;\n"
    "varying lowp float outFog;\n"
    "#endif\n"
    "void main(void) {\n"
    "    gl_Position = inPMVMat * inVert;\n"
    "#if defined(FAST_FOG)\n"
    "    highp float ffr = (abs(inFogRange) > 1e-5) ? inFogRange : 1.0;\n"
    "    outFogCol = inFogColour * clamp((gl_Position.z - inFogNear) / ffr, 0.0, 1.0);\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "    highp float fr = (abs(inFogRange) > 1e-5) ? inFogRange : 1.0;\n"
    "    outFog = (gl_Position.z - inFogNear) / fr;\n"
    "#endif\n"
    "    outUV = inUV0 * inUVScale + inUVOffset;\n"
    "    outUV1 = inUV1 * inUV1Scale;\n"
    "#if defined(COL_STREAM)\n"
    "    outCol = inCol;\n"
    "#else\n"
    "    outCol = inMaterialAmbient;\n"
    "#endif\n"
    "}\n";

static const char *FS_WORLD_LM_MIN =
    "#ifdef GL_ES\n"
    "precision mediump float;\n"
    "#else\n"
    "#define lowp\n"
    "#define mediump\n"
    "#define highp\n"
    "#endif\n"
    "uniform sampler2D inSampler0;\n"
    "uniform sampler2D inSampler1;\n"
    "varying mediump vec2 outUV;\n"
    "varying mediump vec2 outUV1;\n"
    "varying lowp vec4 outCol;\n"
    "#if defined(FAST_FOG)\n"
    "varying lowp vec4 outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "varying lowp float outFog;\n"
    "uniform lowp vec4 inFogColour;\n"
    "#endif\n"
    "#if defined(ALPHA_TEST)\n"
    "uniform lowp float inAlphaTestValue;\n"
    "#endif\n"
    "void main(void) {\n"
    "    lowp vec4 alb = texture2D(inSampler0, outUV);\n"
    "    lowp vec4 lm = texture2D(inSampler1, outUV1);\n"
    "#if defined(ALPHA_TEST)\n"
    "#if ALPHA_TEST == 1\n"
    "    discard;\n"
    "#elif ALPHA_TEST == 2\n"
    "    if (alb.a * outCol.a >= inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 3\n"
    "    if (alb.a * outCol.a != inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 4\n"
    "    if (alb.a * outCol.a > inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 5\n"
    "    if (alb.a * outCol.a <= inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 6\n"
    "    if (alb.a * outCol.a == inAlphaTestValue) discard;\n"
    "#elif ALPHA_TEST == 7\n"
    "    if (alb.a * outCol.a < inAlphaTestValue) discard;\n"
    "#endif\n"
    "#endif\n"
    "    lowp vec4 base;\n"
    "#if defined(BLEND) && BLEND == 5\n"
    "    base = (outCol * alb) * lm * 2.0;\n"
    "#elif defined(BLEND) && BLEND == 6\n"
    "    base = (outCol * alb) * lm * 4.0;\n"
    "#elif defined(BLEND) && BLEND == 2\n"
    "    base = (outCol * alb) + lm;\n"
    "#elif defined(BLEND) && BLEND == 1\n"
    "    base = vec4((outCol * alb).rgb * (1.0 - lm.a) + lm.rgb * lm.a, (outCol * alb).a);\n"
    "#elif defined(BLEND) && BLEND == 3\n"
    "    base = lm;\n"
    "#elif defined(BLEND) && BLEND == 4\n"
    "    base = (outCol * alb) * vec4(vec3(1.0) - lm.rgb, lm.a);\n"
    "#else\n"
    "    base = (outCol * alb) * lm;\n"
    "#endif\n"
    "#if defined(FAST_FOG)\n"
    "    base += outFogCol;\n"
    "#endif\n"
    "#if defined(FOG)\n"
    "    base = mix(base, vec4(inFogColour.xyz, base.a), clamp(outFog, 0.0, 1.0));\n"
    "#endif\n"
    "    gl_FragColor = base;\n"
    "}\n";

static void free_shader_entry(struct tracked_shader *s) {
    free(s->orig_src);
    free(s->defs_src);
    s->orig_src = NULL;
    s->defs_src = NULL;
    s->id = 0;
    s->role = SHAD_NONE;
    s->fallback_stage = 0;
}

static GLuint SHIM_GL_APIENTRY shim_glCreateShader(GLenum type) {
    GLuint id = g_real_gl.CreateShader ? g_real_gl.CreateShader(type) : 0;
    if (id) {
        for (int i = 0; i < MAX_SHADERS; ++i) {
            if (g_shaders[i].id == 0 || g_shaders[i].id == id) {
                free_shader_entry(&g_shaders[i]);
                g_shaders[i].id = id;
                g_shaders[i].type = type;
                break;
            }
        }
    }
    return id;
}

static void SHIM_GL_APIENTRY shim_glDeleteShader(GLuint shader) {
    int si = find_shader_idx(shader);
    if (si >= 0) {
        free_shader_entry(&g_shaders[si]);
    }
    if (g_real_gl.DeleteShader) {
        g_real_gl.DeleteShader(shader);
    }
}

static void SHIM_GL_APIENTRY shim_glShaderSource(GLuint shader, GLsizei count,
                                                 const GLchar *const *string,
                                                 const GLint *length) {
    glshim_init_gpu_tier_once();
    if (!g_real_gl.ShaderSource) {
        return;
    }
    if (!string || count <= 0) {
        g_real_gl.ShaderSource(shader, count, string, length);
        return;
    }

    size_t total = 0;
    for (GLsizei i = 0; i < count; ++i) {
        if (!string[i]) {
            continue;
        }
        total += (length && length[i] >= 0) ? (size_t)length[i] : strlen(string[i]);
    }
    char *src = malloc(total + 1u);
    if (!src) {
        g_real_gl.ShaderSource(shader, count, string, length);
        return;
    }
    size_t pos = 0;
    for (GLsizei i = 0; i < count; ++i) {
        if (!string[i]) {
            continue;
        }
        size_t n = (length && length[i] >= 0) ? (size_t)length[i] : strlen(string[i]);
        memcpy(src + pos, string[i], n);
        pos += n;
    }
    src[pos] = '\0';

    int si = find_shader_idx(shader);
    uint8_t role = SHAD_NONE;
    int is_frag = (si >= 0) ? (g_shaders[si].type == SHIM_GL_FRAGMENT_SHADER) : 0;
    if (strncmp(src, "//ReplaceGXShader", 17) == 0) {
        if (strstr(src, "#define FRAGMENT") != NULL) {
            is_frag = 1;
        }
        int has_skin = strstr(src, "#define SKINWEIGHT_STREAM") != NULL;
        int has_norm = strstr(src, "#define NORM_STREAM") != NULL;
        int has_lit = strstr(src, "#define LIGHT_DIFFUSE") != NULL ||
                      strstr(src, "#define LIGHT_SPECULAR") != NULL;
        int has_lm = strstr(src, "#define TEX0") != NULL && strstr(src, "#define TEX1") != NULL &&
                     strstr(src, "#define UV0_STREAM") != NULL &&
                     strstr(src, "#define UV1_STREAM") != NULL;
        if (has_skin && has_norm && has_lit) {
            role = SHAD_VIEWMODEL_3D;
        } else if (!has_skin && has_lm) {
            role = SHAD_WORLD_LM_3D;
        }
    }
    if (role == SHAD_NONE && strncmp(src, "//ReplaceGXShaderVertex", 23) == 0) {
        if (strstr(src, "#define SKINWEIGHT_STREAM") == NULL &&
            strstr(src, "#define UV0_STREAM") != NULL &&
            strstr(src, "#define UV1_STREAM") != NULL) {
            role = SHAD_WORLD_LM_3D;
        }
    }

    if (si >= 0) {
        free(g_shaders[si].orig_src);
        free(g_shaders[si].defs_src);
        g_shaders[si].orig_src = (role != SHAD_NONE) ? strdup(src) : NULL;
        g_shaders[si].defs_src = NULL;
        g_shaders[si].role = role;
        g_shaders[si].fallback_stage = 0;
        is_frag = (g_shaders[si].type == SHIM_GL_FRAGMENT_SHADER);
    }

    if (role == SHAD_VIEWMODEL_3D || role == SHAD_WORLD_LM_3D) {
        char *defs = extract_replace_defines(src);
        int is_perf = (g_glshim_tier == BOZ_TIER_PERF);
        const char *body = (role == SHAD_VIEWMODEL_3D)
                               ? (is_frag ? FS_VIEWMODEL_BODY : VS_VIEWMODEL_BODY)
                               : (is_perf ? (is_frag ? FS_WORLD_LM_MIN : VS_WORLD_LM_MIN)
                                          : (is_frag ? FS_WORLD_LM_BODY : VS_WORLD_LM_BODY));
        int need_deriv = is_frag && has_deriv_support() &&
                         !(is_perf && role == SHAD_WORLD_LM_3D);
        const char *ext = need_deriv
                              ? "#ifdef GL_ES\n#extension GL_OES_standard_derivatives : enable\n"
                                "#endif\n#define BOZ_HAS_DERIV 1\n"
                              : "";
        const char *perf_def = (is_perf && is_frag) ? "#define BOZ_PERF_TIER 1\n" : "";
        size_t new_len = strlen(ext) + strlen(perf_def) + (defs ? strlen(defs) : 0u) +
                         strlen(body) + 16u;
        char *patched = malloc(new_len);
        if (patched) {
            snprintf(patched, new_len, "%s%s%s%s", ext, perf_def, defs ? defs : "", body);
            const char *pptr = patched;
            g_real_gl.ShaderSource(shader, 1, &pptr, NULL);
            glshim_log(BOZ_GFX_LOG_INFO, "Injected %s %s shader (id=%u deriv=%d tier=%s)",
                       role == SHAD_VIEWMODEL_3D ? "viewmodel" : "world_lm",
                       is_frag ? "FS" : "VS", shader, need_deriv, is_perf ? "PERF" : "HIGH");
            free(patched);
            if (si >= 0) {
                g_shaders[si].defs_src = defs;
            } else {
                free(defs);
            }
            free(src);
            return;
        }
        free(defs);
    }

    const char *orig_ptr = src;
    g_real_gl.ShaderSource(shader, 1, &orig_ptr, NULL);
    free(src);
}

static bool apply_world_lm_min_source(GLuint shader, int is_frag, const char *defs) {
    if (!g_real_gl.ShaderSource) {
        return false;
    }
    const char *body = is_frag ? FS_WORLD_LM_MIN : VS_WORLD_LM_MIN;
    size_t n = (defs ? strlen(defs) : 0u) + strlen(body) + 8u;
    char *buf = malloc(n);
    if (!buf) {
        return false;
    }
    snprintf(buf, n, "%s%s", defs ? defs : "", body);
    const char *p = buf;
    g_real_gl.ShaderSource(shader, 1, &p, NULL);
    free(buf);
    return true;
}

static void revert_shader_to_orig_and_compile(GLuint shader) {
    int si = find_shader_idx(shader);
    if (si < 0 || !g_shaders[si].orig_src || !g_real_gl.ShaderSource ||
        !g_real_gl.CompileShader) {
        return;
    }
    const char *orig_ptr = g_shaders[si].orig_src;
    g_real_gl.ShaderSource(shader, 1, &orig_ptr, NULL);
    g_real_gl.CompileShader(shader);
    g_shaders[si].fallback_stage = 2;
    g_shaders[si].role = SHAD_NONE;
}

static void SHIM_GL_APIENTRY shim_glCompileShader(GLuint shader) {
    glshim_init_gpu_tier_once();
    if (!g_real_gl.CompileShader) {
        return;
    }
    g_real_gl.CompileShader(shader);
    if (!g_real_gl.GetShaderiv) {
        return;
    }
    int si = find_shader_idx(shader);
    if (si < 0 || g_shaders[si].role == SHAD_NONE) {
        return;
    }
    GLint ok = 0;
    g_real_gl.GetShaderiv(shader, SHIM_GL_COMPILE_STATUS, &ok);
    if (ok) {
        return;
    }
    char slog[512] = {0};
    if (g_real_gl.GetShaderInfoLog) {
        g_real_gl.GetShaderInfoLog(shader, (GLsizei)(sizeof(slog) - 1u), NULL, slog);
    }
    glshim_log(BOZ_GFX_LOG_WARN, "Shader %u compile failed (%s); falling back", shader, slog);
    if (g_shaders[si].role == SHAD_WORLD_LM_3D && g_shaders[si].fallback_stage == 0) {
        int is_frag = (g_shaders[si].type == SHIM_GL_FRAGMENT_SHADER);
        g_shaders[si].fallback_stage = 1;
        if (apply_world_lm_min_source(shader, is_frag, g_shaders[si].defs_src)) {
            g_real_gl.CompileShader(shader);
            ok = 0;
            g_real_gl.GetShaderiv(shader, SHIM_GL_COMPILE_STATUS, &ok);
            if (ok) {
                return;
            }
        }
    }
    revert_shader_to_orig_and_compile(shader);
}

static void SHIM_GL_APIENTRY shim_glAttachShader(GLuint program, GLuint shader) {
    if (g_real_gl.AttachShader) {
        g_real_gl.AttachShader(program, shader);
    }
    int pi = find_or_alloc_prog(program);
    int si = find_shader_idx(shader);
    if (pi >= 0 && si >= 0) {
        if (g_shaders[si].type == SHIM_GL_VERTEX_SHADER) {
            g_progs[pi].vs_id = shader;
        } else if (g_shaders[si].type == SHIM_GL_FRAGMENT_SHADER) {
            g_progs[pi].fs_id = shader;
        }
        if (g_shaders[si].role != SHAD_NONE) {
            g_progs[pi].role = g_shaders[si].role;
        }
    }
}

static void SHIM_GL_APIENTRY shim_glLinkProgram(GLuint program) {
    glshim_init_gpu_tier_once();
    if (g_real_gl.LinkProgram) {
        g_real_gl.LinkProgram(program);
    }
    int pi = find_or_alloc_prog(program);
    if (pi < 0 || !g_real_gl.GetProgramiv || !g_real_gl.GetUniformLocation) {
        return;
    }
    GLint ok = 0;
    g_real_gl.GetProgramiv(program, SHIM_GL_LINK_STATUS, &ok);
    if (!ok) {
        char plog[512] = {0};
        if (g_real_gl.GetProgramInfoLog) {
            g_real_gl.GetProgramInfoLog(program, (GLsizei)(sizeof(plog) - 1u), NULL, plog);
        }
        glshim_log(BOZ_GFX_LOG_WARN, "Program %u link failed (%s); reverting to stock shaders",
                   program, plog);
        if (g_progs[pi].role != SHAD_NONE && g_real_gl.LinkProgram) {
            if (g_progs[pi].vs_id) {
                revert_shader_to_orig_and_compile(g_progs[pi].vs_id);
            }
            if (g_progs[pi].fs_id) {
                revert_shader_to_orig_and_compile(g_progs[pi].fs_id);
            }
            g_real_gl.LinkProgram(program);
            g_progs[pi].role = SHAD_NONE;
        }
        return;
    }
    if (g_progs[pi].role != SHAD_NONE) {
        g_progs[pi].u_nmap = g_real_gl.GetUniformLocation(program, "uNormalMap");
        g_progs[pi].u_smap = g_real_gl.GetUniformLocation(program, "uSpecMap");
        g_progs[pi].u_has_n = g_real_gl.GetUniformLocation(program, "uHasNormal");
        g_progs[pi].u_has_s = g_real_gl.GetUniformLocation(program, "uHasSpec");
        g_progs[pi].u_skin_mode = g_real_gl.GetUniformLocation(program, "uSkinMode");
        g_progs[pi].samplers_init = 0;
        g_progs[pi].last_has_n = -1;
        g_progs[pi].last_has_s = -1;
        g_progs[pi].last_skin_mode = -1;
    }
}

static void SHIM_GL_APIENTRY shim_glDeleteProgram(GLuint program) {
    int pi = find_prog_idx(program);
    if (pi >= 0) {
        g_progs[pi].id = 0;
        g_progs[pi].role = SHAD_NONE;
    }
    if (g_real_gl.DeleteProgram) {
        g_real_gl.DeleteProgram(program);
    }
}

static void SHIM_GL_APIENTRY shim_glUseProgram(GLuint program) {
    g_glshim_state.cur_prog = program;
    if (g_real_gl.UseProgram) {
        g_real_gl.UseProgram(program);
    }
    int pi = find_prog_idx(program);
    if (pi >= 0 && g_progs[pi].role != SHAD_NONE && !g_progs[pi].samplers_init &&
        g_real_gl.Uniform1i) {
        if (g_progs[pi].u_nmap >= 0) {
            g_real_gl.Uniform1i(g_progs[pi].u_nmap, 2);
        }
        if (g_progs[pi].u_smap >= 0) {
            g_real_gl.Uniform1i(g_progs[pi].u_smap, 3);
        }
        g_progs[pi].samplers_init = 1;
    }
}

void glshim_shaders_on_draw(void) {
    int pi = find_prog_idx(g_glshim_state.cur_prog);
    if (pi < 0 || g_progs[pi].role == SHAD_NONE) {
        return;
    }
    if (!g_progs[pi].samplers_init && g_real_gl.Uniform1i) {
        if (g_progs[pi].u_nmap >= 0) {
            g_real_gl.Uniform1i(g_progs[pi].u_nmap, 2);
        }
        if (g_progs[pi].u_smap >= 0) {
            g_real_gl.Uniform1i(g_progs[pi].u_smap, 3);
        }
        g_progs[pi].samplers_init = 1;
    }
    int hn = 0;
    int hs = 0;
    glshim_textures_bind_companions(&hn, &hs);
    if (!g_real_gl.Uniform1i) {
        return;
    }
    if (g_progs[pi].u_has_n >= 0 && g_progs[pi].last_has_n != hn) {
        g_real_gl.Uniform1i(g_progs[pi].u_has_n, hn);
        g_progs[pi].last_has_n = hn;
    }
    if (g_progs[pi].u_has_s >= 0 && g_progs[pi].last_has_s != hs) {
        g_real_gl.Uniform1i(g_progs[pi].u_has_s, hs);
        g_progs[pi].last_has_s = hs;
    }
    if (g_progs[pi].role == SHAD_VIEWMODEL_3D && g_progs[pi].u_skin_mode >= 0) {
        int skin_mode = 0;
        if (g_glshim_state.in_viewmodel_pass) {
            skin_mode = glshim_textures_is_arms(g_glshim_state.bound_tex[0]) ? 2 : 1;
        }
        if (g_progs[pi].last_skin_mode != skin_mode) {
            g_real_gl.Uniform1i(g_progs[pi].u_skin_mode, skin_mode);
            g_progs[pi].last_skin_mode = skin_mode;
        }
        if (skin_mode == 1 && !g_vm_pbr_logged) {
            g_vm_pbr_logged = 1;
            glshim_log(BOZ_GFX_LOG_INFO,
                       "Viewmodel PBR draw active (prog=%u tex=%u n=%d s=%d uSkinMode=1)",
                       g_glshim_state.cur_prog, g_glshim_state.bound_tex[0], hn, hs);
        }
    } else if (g_progs[pi].role == SHAD_WORLD_LM_3D && (hn || hs) && !g_world_pbr_logged) {
        g_world_pbr_logged = 1;
        glshim_log(BOZ_GFX_LOG_INFO, "World PBR draw active (prog=%u tex=%u n=%d s=%d)",
                   g_glshim_state.cur_prog, g_glshim_state.bound_tex[0], hn, hs);
    }
}

void *glshim_shaders_lookup(const char *symbol) {
    if (strcmp(symbol, "glCreateShader") == 0) {
        return (void *)(uintptr_t)&shim_glCreateShader;
    }
    if (strcmp(symbol, "glDeleteShader") == 0) {
        return (void *)(uintptr_t)&shim_glDeleteShader;
    }
    if (strcmp(symbol, "glShaderSource") == 0) {
        return (void *)(uintptr_t)&shim_glShaderSource;
    }
    if (strcmp(symbol, "glCompileShader") == 0) {
        return (void *)(uintptr_t)&shim_glCompileShader;
    }
    if (strcmp(symbol, "glAttachShader") == 0) {
        return (void *)(uintptr_t)&shim_glAttachShader;
    }
    if (strcmp(symbol, "glLinkProgram") == 0) {
        return (void *)(uintptr_t)&shim_glLinkProgram;
    }
    if (strcmp(symbol, "glDeleteProgram") == 0) {
        return (void *)(uintptr_t)&shim_glDeleteProgram;
    }
    if (strcmp(symbol, "glUseProgram") == 0) {
        return (void *)(uintptr_t)&shim_glUseProgram;
    }
    return NULL;
}

void glshim_shaders_shutdown(void) {
    for (int i = 0; i < MAX_SHADERS; ++i) {
        free_shader_entry(&g_shaders[i]);
    }
    memset(g_progs, 0, sizeof(g_progs));
    g_vm_pbr_logged = 0;
    g_world_pbr_logged = 0;
}
