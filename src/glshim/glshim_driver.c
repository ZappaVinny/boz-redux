/* Core driver entry, GPU tiering, GL state caching, and draw/pass interception. */
#include "glshim_internal.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct boz_gfx_host_api g_glshim_host;
struct glshim_real_gl g_real_gl;
struct glshim_state g_glshim_state = {
    .blend_src_rgb = SHIM_GL_ONE,
    .blend_dst_rgb = SHIM_GL_ZERO,
    .blend_src_a = SHIM_GL_ONE,
    .blend_dst_a = SHIM_GL_ZERO,
    .blend_eq_rgb = SHIM_GL_FUNC_ADD,
    .blend_eq_a = SHIM_GL_FUNC_ADD,
    .cull_mode = SHIM_GL_BACK,
    .front_face = SHIM_GL_CCW,
    .depth_func = SHIM_GL_LEQUAL,
    .depth_mask = 1,
    .color_mask = {1, 1, 1, 1},
};
int g_glshim_tier = BOZ_TIER_HIGH;

static int g_tier_initialized;
static int g_viewmodel_pass_logged;

void glshim_log(int level, const char *fmt, ...) {
    if (!g_glshim_host.log_msg || !fmt) {
        return;
    }
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_glshim_host.log_msg(level, "%s", buf);
}

static const char *str_casestr(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) {
        return hay;
    }
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) {
            return p;
        }
    }
    return NULL;
}

void glshim_init_gpu_tier_once(void) {
    if (g_tier_initialized || !g_real_gl.GetString) {
        return;
    }
    const char *rend = (const char *)g_real_gl.GetString(SHIM_GL_RENDERER);
    if (!rend || !rend[0]) {
        return;
    }
    const char *vend = (const char *)g_real_gl.GetString(SHIM_GL_VENDOR);
    g_tier_initialized = 1;

    const char *cfg = g_glshim_host.gfx_tier ? g_glshim_host.gfx_tier : "auto";
    if (strcmp(cfg, "high") == 0) {
        g_glshim_tier = BOZ_TIER_HIGH;
    } else if (strcmp(cfg, "perf") == 0) {
        g_glshim_tier = BOZ_TIER_PERF;
    } else {
        int perf = 0;
        if (str_casestr(rend, "Mali")) {
            if (str_casestr(rend, "Mali-G76") || str_casestr(rend, "Mali-G77") ||
                str_casestr(rend, "Mali-G78") || str_casestr(rend, "Mali-G710") ||
                str_casestr(rend, "Mali-G715") || str_casestr(rend, "Mali-G720") ||
                str_casestr(rend, "Immortalis")) {
                perf = 0;
            } else if (str_casestr(rend, "Mali-G57") || str_casestr(rend, "Mali-G52") ||
                       str_casestr(rend, "Mali-G51") || str_casestr(rend, "Mali-G31") ||
                       str_casestr(rend, "Mali-T") || str_casestr(rend, "Mali-4")) {
                perf = 1;
            }
        } else if (str_casestr(rend, "PowerVR") ||
                   (vend && str_casestr(vend, "Imagination")) ||
                   str_casestr(rend, "SwiftShader")) {
            perf = 1;
        } else {
            const char *adr = str_casestr(rend, "Adreno");
            if (adr) {
                const char *d = adr + 6;
                while (*d && !isdigit((unsigned char)*d)) {
                    ++d;
                }
                if (isdigit((unsigned char)*d)) {
                    int model = atoi(d);
                    if ((model >= 200 && model < 530) || model == 610 || model == 612) {
                        perf = 1;
                    }
                }
            }
        }
        g_glshim_tier = perf ? BOZ_TIER_PERF : BOZ_TIER_HIGH;
    }

    glshim_log(BOZ_GFX_LOG_INFO, "GPU tier: %s (cfg=%s, vendor=%s, renderer=%s)",
               g_glshim_tier == BOZ_TIER_PERF ? "PERF" : "HIGH", cfg, vend ? vend : "?", rend);
}

static inline void assign_real_fn(void *dst_slot, const char *symbol) {
    void *fn = g_glshim_host.resolve_real_gl(symbol);
    memcpy(dst_slot, &fn, sizeof(fn));
}

static void resolve_real_functions(void) {
    memset(&g_real_gl, 0, sizeof(g_real_gl));
#define R_GL(field, sym) assign_real_fn(&g_real_gl.field, sym)
    R_GL(ActiveTexture, "glActiveTexture");
    R_GL(BindTexture, "glBindTexture");
    R_GL(DeleteTextures, "glDeleteTextures");
    R_GL(GenTextures, "glGenTextures");
    R_GL(TexParameteri, "glTexParameteri");
    R_GL(TexParameterf, "glTexParameterf");
    R_GL(TexParameterx, "glTexParameterx");
    R_GL(TexParameteriv, "glTexParameteriv");
    R_GL(TexParameterfv, "glTexParameterfv");
    R_GL(TexImage2D, "glTexImage2D");
    R_GL(TexSubImage2D, "glTexSubImage2D");
    R_GL(CompressedTexImage2D, "glCompressedTexImage2D");
    R_GL(CompressedTexSubImage2D, "glCompressedTexSubImage2D");
    R_GL(GenerateMipmap, "glGenerateMipmap");

    R_GL(GetString, "glGetString");
    R_GL(GetIntegerv, "glGetIntegerv");
    R_GL(GetBooleanv, "glGetBooleanv");
    R_GL(GetFloatv, "glGetFloatv");
    R_GL(IsEnabled, "glIsEnabled");
    R_GL(Enable, "glEnable");
    R_GL(Disable, "glDisable");
    R_GL(ColorMask, "glColorMask");
    R_GL(DepthMask, "glDepthMask");
    R_GL(DepthFunc, "glDepthFunc");
    R_GL(CullFace, "glCullFace");
    R_GL(FrontFace, "glFrontFace");
    R_GL(Clear, "glClear");
    R_GL(BlendFunc, "glBlendFunc");
    R_GL(BlendFuncSeparate, "glBlendFuncSeparate");
    R_GL(BlendEquation, "glBlendEquation");
    R_GL(BlendEquationSeparate, "glBlendEquationSeparate");
    R_GL(BindFramebuffer, "glBindFramebuffer");
    if (!g_real_gl.BindFramebuffer) {
        R_GL(BindFramebuffer, "glBindFramebufferOES");
    }
    R_GL(BlitFramebuffer, "glBlitFramebuffer");

    R_GL(CreateShader, "glCreateShader");
    R_GL(ShaderSource, "glShaderSource");
    R_GL(CompileShader, "glCompileShader");
    R_GL(GetShaderiv, "glGetShaderiv");
    R_GL(GetShaderInfoLog, "glGetShaderInfoLog");
    R_GL(DeleteShader, "glDeleteShader");
    R_GL(CreateProgram, "glCreateProgram");
    R_GL(AttachShader, "glAttachShader");
    R_GL(LinkProgram, "glLinkProgram");
    R_GL(GetProgramiv, "glGetProgramiv");
    R_GL(GetProgramInfoLog, "glGetProgramInfoLog");
    R_GL(DeleteProgram, "glDeleteProgram");
    R_GL(UseProgram, "glUseProgram");
    R_GL(GetUniformLocation, "glGetUniformLocation");
    R_GL(Uniform1i, "glUniform1i");

    R_GL(DrawArrays, "glDrawArrays");
    R_GL(DrawElements, "glDrawElements");
#undef R_GL
}

/* Lazy-resolve a real function if the GL context wasn't current during initial load. */
static void ensure_real_core(void) {
    if (!g_real_gl.GetString) {
        resolve_real_functions();
    }
}

static void SHIM_GL_APIENTRY shim_glEnable(GLenum cap) {
    ensure_real_core();
    if (cap == SHIM_GL_DEPTH_TEST) {
        if (g_glshim_state.depth_test == 1) {
            return;
        }
        g_glshim_state.depth_test = 1;
    } else if (cap == SHIM_GL_BLEND) {
        if (g_glshim_state.blend == 1) {
            return;
        }
        g_glshim_state.blend = 1;
    } else if (cap == SHIM_GL_SCISSOR_TEST) {
        if (g_glshim_state.scissor_test == 1) {
            return;
        }
        g_glshim_state.scissor_test = 1;
    } else if (cap == SHIM_GL_CULL_FACE) {
        if (g_glshim_state.cull_face == 1) {
            return;
        }
        g_glshim_state.cull_face = 1;
    } else if (cap == SHIM_GL_STENCIL_TEST) {
        if (g_glshim_state.stencil_test == 1) {
            return;
        }
        g_glshim_state.stencil_test = 1;
    }
    if (g_real_gl.Enable) {
        g_real_gl.Enable(cap);
    }
}

static void SHIM_GL_APIENTRY shim_glDisable(GLenum cap) {
    ensure_real_core();
    if (cap == SHIM_GL_DEPTH_TEST) {
        if (g_glshim_state.depth_test == 0) {
            return;
        }
        g_glshim_state.depth_test = 0;
    } else if (cap == SHIM_GL_BLEND) {
        if (g_glshim_state.blend == 0) {
            return;
        }
        g_glshim_state.blend = 0;
    } else if (cap == SHIM_GL_SCISSOR_TEST) {
        if (g_glshim_state.scissor_test == 0) {
            return;
        }
        g_glshim_state.scissor_test = 0;
    } else if (cap == SHIM_GL_CULL_FACE) {
        if (g_glshim_state.cull_face == 0) {
            return;
        }
        g_glshim_state.cull_face = 0;
    } else if (cap == SHIM_GL_STENCIL_TEST) {
        if (g_glshim_state.stencil_test == 0) {
            return;
        }
        g_glshim_state.stencil_test = 0;
    }
    if (g_real_gl.Disable) {
        g_real_gl.Disable(cap);
    }
}

static void SHIM_GL_APIENTRY shim_glBlendFunc(GLenum sfactor, GLenum dfactor) {
    ensure_real_core();
    if (g_glshim_state.blend_src_rgb == sfactor && g_glshim_state.blend_dst_rgb == dfactor &&
        g_glshim_state.blend_src_a == sfactor && g_glshim_state.blend_dst_a == dfactor) {
        return;
    }
    g_glshim_state.blend_src_rgb = sfactor;
    g_glshim_state.blend_dst_rgb = dfactor;
    g_glshim_state.blend_src_a = sfactor;
    g_glshim_state.blend_dst_a = dfactor;
    if (g_real_gl.BlendFunc) {
        g_real_gl.BlendFunc(sfactor, dfactor);
    }
}

static void SHIM_GL_APIENTRY shim_glBlendFuncSeparate(GLenum src_rgb, GLenum dst_rgb,
                                                      GLenum src_alpha, GLenum dst_alpha) {
    ensure_real_core();
    if (g_glshim_state.blend_src_rgb == src_rgb && g_glshim_state.blend_dst_rgb == dst_rgb &&
        g_glshim_state.blend_src_a == src_alpha && g_glshim_state.blend_dst_a == dst_alpha) {
        return;
    }
    g_glshim_state.blend_src_rgb = src_rgb;
    g_glshim_state.blend_dst_rgb = dst_rgb;
    g_glshim_state.blend_src_a = src_alpha;
    g_glshim_state.blend_dst_a = dst_alpha;
    if (g_real_gl.BlendFuncSeparate) {
        g_real_gl.BlendFuncSeparate(src_rgb, dst_rgb, src_alpha, dst_alpha);
    }
}

static void SHIM_GL_APIENTRY shim_glBlendEquation(GLenum mode) {
    ensure_real_core();
    if (g_glshim_state.blend_eq_rgb == mode && g_glshim_state.blend_eq_a == mode) {
        return;
    }
    g_glshim_state.blend_eq_rgb = mode;
    g_glshim_state.blend_eq_a = mode;
    if (g_real_gl.BlendEquation) {
        g_real_gl.BlendEquation(mode);
    }
}

static void SHIM_GL_APIENTRY shim_glBlendEquationSeparate(GLenum mode_rgb, GLenum mode_alpha) {
    ensure_real_core();
    if (g_glshim_state.blend_eq_rgb == mode_rgb && g_glshim_state.blend_eq_a == mode_alpha) {
        return;
    }
    g_glshim_state.blend_eq_rgb = mode_rgb;
    g_glshim_state.blend_eq_a = mode_alpha;
    if (g_real_gl.BlendEquationSeparate) {
        g_real_gl.BlendEquationSeparate(mode_rgb, mode_alpha);
    }
}

static void SHIM_GL_APIENTRY shim_glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    ensure_real_core();
    if (g_glshim_state.color_mask[0] == r && g_glshim_state.color_mask[1] == g &&
        g_glshim_state.color_mask[2] == b && g_glshim_state.color_mask[3] == a) {
        return;
    }
    g_glshim_state.color_mask[0] = r;
    g_glshim_state.color_mask[1] = g;
    g_glshim_state.color_mask[2] = b;
    g_glshim_state.color_mask[3] = a;
    if (g_real_gl.ColorMask) {
        g_real_gl.ColorMask(r, g, b, a);
    }
}

static void SHIM_GL_APIENTRY shim_glDepthMask(GLboolean flag) {
    ensure_real_core();
    if (g_glshim_state.depth_mask == flag) {
        return;
    }
    g_glshim_state.depth_mask = flag;
    if (g_real_gl.DepthMask) {
        g_real_gl.DepthMask(flag);
    }
}

static void SHIM_GL_APIENTRY shim_glDepthFunc(GLenum func) {
    ensure_real_core();
    if (g_glshim_state.depth_func == func) {
        return;
    }
    g_glshim_state.depth_func = func;
    if (g_real_gl.DepthFunc) {
        g_real_gl.DepthFunc(func);
    }
}

static void SHIM_GL_APIENTRY shim_glCullFace(GLenum mode) {
    ensure_real_core();
    if (g_glshim_state.cull_mode == mode) {
        return;
    }
    g_glshim_state.cull_mode = mode;
    if (g_real_gl.CullFace) {
        g_real_gl.CullFace(mode);
    }
}

static void SHIM_GL_APIENTRY shim_glFrontFace(GLenum mode) {
    ensure_real_core();
    if (g_glshim_state.front_face == mode) {
        return;
    }
    g_glshim_state.front_face = mode;
    if (g_real_gl.FrontFace) {
        g_real_gl.FrontFace(mode);
    }
}

static void SHIM_GL_APIENTRY shim_glBindFramebuffer(GLenum target, GLuint framebuffer) {
    ensure_real_core();
    if (target == SHIM_GL_FRAMEBUFFER || target == SHIM_GL_DRAW_FRAMEBUFFER) {
        g_glshim_state.bound_draw_fbo = framebuffer;
    }
    if (target == SHIM_GL_FRAMEBUFFER || target == SHIM_GL_READ_FRAMEBUFFER) {
        g_glshim_state.bound_read_fbo = framebuffer;
    }
    if (g_real_gl.BindFramebuffer) {
        g_real_gl.BindFramebuffer(target, framebuffer);
    }
}

static void note_world_3d_draw(GLsizei count) {
    if (!g_glshim_state.depth_test || count < 12) {
        return;
    }
    if (!g_glshim_state.has_scene_fbo) {
        g_glshim_state.scene_fbo = g_glshim_state.bound_draw_fbo;
        g_glshim_state.has_scene_fbo = 1;
    }
    if (g_glshim_state.bound_draw_fbo == g_glshim_state.scene_fbo) {
        g_glshim_state.world_3d_draws++;
    }
}

static void SHIM_GL_APIENTRY shim_glClear(GLbitfield mask) {
    ensure_real_core();
    if ((mask & SHIM_GL_COLOR_BUFFER_BIT) && (mask & SHIM_GL_DEPTH_BUFFER_BIT)) {
        g_glshim_state.scene_fbo = g_glshim_state.bound_draw_fbo;
        g_glshim_state.has_scene_fbo = 1;
        g_glshim_state.world_3d_draws = 0;
        g_glshim_state.in_viewmodel_pass = 0;
    } else if ((mask & SHIM_GL_DEPTH_BUFFER_BIT) && !(mask & SHIM_GL_COLOR_BUFFER_BIT)) {
        if (g_glshim_state.has_scene_fbo &&
            g_glshim_state.bound_draw_fbo == g_glshim_state.scene_fbo &&
            g_glshim_state.world_3d_draws >= 10) {
            /* BOZ clears depth (with optional stencil) between world and viewmodel passes. */
            if (!g_viewmodel_pass_logged) {
                g_viewmodel_pass_logged = 1;
                glshim_log(BOZ_GFX_LOG_INFO,
                           "Viewmodel pass active (scene_fbo=%u world_draws=%d clear=0x%x)",
                           g_glshim_state.scene_fbo, g_glshim_state.world_3d_draws,
                           (unsigned int)mask);
            }
            g_glshim_state.world_3d_draws = 0;
            g_glshim_state.in_viewmodel_pass = 1;
        } else if (!g_glshim_state.has_scene_fbo ||
                   (!g_glshim_state.in_viewmodel_pass && g_glshim_state.world_3d_draws == 0)) {
            /* Recover scene FBO if scaling switched FBOs after an early clear or frame skips color clear. */
            g_glshim_state.scene_fbo = g_glshim_state.bound_draw_fbo;
            g_glshim_state.has_scene_fbo = 1;
            g_glshim_state.world_3d_draws = 0;
            g_glshim_state.in_viewmodel_pass = 0;
        }
    }
    if (g_real_gl.Clear) {
        g_real_gl.Clear(mask);
    }
}

static void SHIM_GL_APIENTRY shim_glDrawElements(GLenum mode, GLsizei count, GLenum type,
                                                 const void *indices) {
    ensure_real_core();
    note_world_3d_draw(count);
    glshim_shaders_on_draw();
    if (g_real_gl.DrawElements) {
        g_real_gl.DrawElements(mode, count, type, indices);
    }
}

static void SHIM_GL_APIENTRY shim_glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    ensure_real_core();
    note_world_3d_draw(count);
    glshim_shaders_on_draw();
    if (g_real_gl.DrawArrays) {
        g_real_gl.DrawArrays(mode, first, count);
    }
}

static void SHIM_GL_APIENTRY shim_glBlitFramebuffer(GLint src_x0, GLint src_y0, GLint src_x1,
                                                    GLint src_y1, GLint dst_x0, GLint dst_y0,
                                                    GLint dst_x1, GLint dst_y1, GLbitfield mask,
                                                    GLenum filter) {
    ensure_real_core();
    if ((mask & SHIM_GL_COLOR_BUFFER_BIT) && g_glshim_state.bound_draw_fbo == 0) {
        g_glshim_state.world_3d_draws = 0;
        g_glshim_state.in_viewmodel_pass = 0;
    }
    if (g_real_gl.BlitFramebuffer) {
        g_real_gl.BlitFramebuffer(src_x0, src_y0, src_x1, src_y1, dst_x0, dst_y0, dst_x1, dst_y1,
                                  mask, filter);
    }
}

static void *glshim_lookup_gl(const char *symbol) {
    if (!symbol) {
        return NULL;
    }
    void *fn = glshim_textures_lookup(symbol);
    if (fn) {
        return fn;
    }
    fn = glshim_shaders_lookup(symbol);
    if (fn) {
        return fn;
    }
    if (strcmp(symbol, "glEnable") == 0) {
        return (void *)(uintptr_t)&shim_glEnable;
    }
    if (strcmp(symbol, "glDisable") == 0) {
        return (void *)(uintptr_t)&shim_glDisable;
    }
    if (strcmp(symbol, "glBlendFunc") == 0) {
        return (void *)(uintptr_t)&shim_glBlendFunc;
    }
    if (strcmp(symbol, "glBlendFuncSeparate") == 0) {
        return (void *)(uintptr_t)&shim_glBlendFuncSeparate;
    }
    if (strcmp(symbol, "glBlendEquation") == 0) {
        return (void *)(uintptr_t)&shim_glBlendEquation;
    }
    if (strcmp(symbol, "glBlendEquationSeparate") == 0) {
        return (void *)(uintptr_t)&shim_glBlendEquationSeparate;
    }
    if (strcmp(symbol, "glColorMask") == 0) {
        return (void *)(uintptr_t)&shim_glColorMask;
    }
    if (strcmp(symbol, "glDepthMask") == 0) {
        return (void *)(uintptr_t)&shim_glDepthMask;
    }
    if (strcmp(symbol, "glDepthFunc") == 0) {
        return (void *)(uintptr_t)&shim_glDepthFunc;
    }
    if (strcmp(symbol, "glCullFace") == 0) {
        return (void *)(uintptr_t)&shim_glCullFace;
    }
    if (strcmp(symbol, "glFrontFace") == 0) {
        return (void *)(uintptr_t)&shim_glFrontFace;
    }
    if (strcmp(symbol, "glBindFramebuffer") == 0 ||
        strcmp(symbol, "glBindFramebufferOES") == 0) {
        return (void *)(uintptr_t)&shim_glBindFramebuffer;
    }
    if (strcmp(symbol, "glClear") == 0) {
        return (void *)(uintptr_t)&shim_glClear;
    }
    if (strcmp(symbol, "glDrawElements") == 0) {
        return (void *)(uintptr_t)&shim_glDrawElements;
    }
    if (strcmp(symbol, "glDrawArrays") == 0) {
        return (void *)(uintptr_t)&shim_glDrawArrays;
    }
    if (strcmp(symbol, "glBlitFramebuffer") == 0) {
        return (void *)(uintptr_t)&shim_glBlitFramebuffer;
    }
    return NULL;
}

/* Resynchronize cached GL state after raw s3e_gl.c / overlay.cpp presentation calls. */
static void glshim_on_frame_end(void) {
    g_glshim_state.world_3d_draws = 0;
    g_glshim_state.in_viewmodel_pass = 0;

    if (g_real_gl.IsEnabled) {
        g_glshim_state.depth_test = g_real_gl.IsEnabled(SHIM_GL_DEPTH_TEST) ? 1 : 0;
        g_glshim_state.blend = g_real_gl.IsEnabled(SHIM_GL_BLEND) ? 1 : 0;
        g_glshim_state.scissor_test = g_real_gl.IsEnabled(SHIM_GL_SCISSOR_TEST) ? 1 : 0;
        g_glshim_state.cull_face = g_real_gl.IsEnabled(SHIM_GL_CULL_FACE) ? 1 : 0;
        g_glshim_state.stencil_test = g_real_gl.IsEnabled(SHIM_GL_STENCIL_TEST) ? 1 : 0;
    }
    if (g_real_gl.GetBooleanv) {
        g_real_gl.GetBooleanv(SHIM_GL_COLOR_WRITEMASK, g_glshim_state.color_mask);
        g_real_gl.GetBooleanv(SHIM_GL_DEPTH_WRITEMASK, &g_glshim_state.depth_mask);
    }
    if (g_real_gl.GetIntegerv) {
        GLint val = 0;
        g_real_gl.GetIntegerv(SHIM_GL_CURRENT_PROGRAM, &val);
        g_glshim_state.cur_prog = (GLuint)val;
        g_real_gl.GetIntegerv(SHIM_GL_DRAW_FRAMEBUFFER_BINDING, &val);
        g_glshim_state.bound_draw_fbo = (GLuint)val;
        g_real_gl.GetIntegerv(SHIM_GL_READ_FRAMEBUFFER_BINDING, &val);
        g_glshim_state.bound_read_fbo = (GLuint)val;
        g_real_gl.GetIntegerv(SHIM_GL_CULL_FACE_MODE, &val);
        g_glshim_state.cull_mode = (GLenum)val;
        g_real_gl.GetIntegerv(SHIM_GL_FRONT_FACE, &val);
        g_glshim_state.front_face = (GLenum)val;
        g_real_gl.GetIntegerv(SHIM_GL_DEPTH_FUNC, &val);
        g_glshim_state.depth_func = (GLenum)val;
        g_real_gl.GetIntegerv(SHIM_GL_BLEND_SRC_RGB, &val);
        g_glshim_state.blend_src_rgb = (GLenum)val;
        g_real_gl.GetIntegerv(SHIM_GL_BLEND_DST_RGB, &val);
        g_glshim_state.blend_dst_rgb = (GLenum)val;
        g_real_gl.GetIntegerv(SHIM_GL_BLEND_SRC_ALPHA, &val);
        g_glshim_state.blend_src_a = (GLenum)val;
        g_real_gl.GetIntegerv(SHIM_GL_BLEND_DST_ALPHA, &val);
        g_glshim_state.blend_dst_a = (GLenum)val;
        g_real_gl.GetIntegerv(SHIM_GL_BLEND_EQUATION_RGB, &val);
        g_glshim_state.blend_eq_rgb = (GLenum)val;
        g_real_gl.GetIntegerv(SHIM_GL_BLEND_EQUATION_ALPHA, &val);
        g_glshim_state.blend_eq_a = (GLenum)val;
    }
    glshim_textures_resync();
}

static void glshim_shutdown(void) {
    glshim_shaders_shutdown();
    glshim_textures_shutdown();
    memset(&g_glshim_host, 0, sizeof(g_glshim_host));
    memset(&g_real_gl, 0, sizeof(g_real_gl));
    g_tier_initialized = 0;
    g_viewmodel_pass_logged = 0;
}

BOZ_GFX_EXPORT bool boz_gfx_driver_create(const struct boz_gfx_host_api *host,
                                          struct boz_gfx_driver_api *out_driver) {
    if (!host || !out_driver || host->abi_version != BOZ_GFX_DRIVER_ABI_VERSION ||
        !host->resolve_real_gl) {
        return false;
    }
    g_glshim_host = *host;
    resolve_real_functions();

    memset(out_driver, 0, sizeof(*out_driver));
    out_driver->abi_version = BOZ_GFX_DRIVER_ABI_VERSION;
    out_driver->struct_size = (uint32_t)sizeof(*out_driver);
    out_driver->name = "boz_glshim";
    out_driver->lookup_gl = glshim_lookup_gl;
    out_driver->on_frame_end = glshim_on_frame_end;
    out_driver->shutdown = glshim_shutdown;

    glshim_log(BOZ_GFX_LOG_INFO, "libboz_glshim initialized (tier=%s)",
               host->gfx_tier ? host->gfx_tier : "auto");
    return true;
}
