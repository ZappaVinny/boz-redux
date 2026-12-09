#ifndef BOZ_GLSHIM_INTERNAL_H
#define BOZ_GLSHIM_INTERNAL_H

#include "boz_gfx_driver.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(__i386__)
#define SHIM_GL_APIENTRY __stdcall
#else
#define SHIM_GL_APIENTRY
#endif

typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLboolean;
typedef float GLfloat;
typedef char GLchar;
typedef intptr_t GLsizeiptr;
typedef intptr_t GLintptr;
typedef unsigned int GLbitfield;
typedef int GLfixed;

enum {
    SHIM_GL_TEXTURE_2D = 0x0DE1u,
    SHIM_GL_TEXTURE0 = 0x84C0u,
    SHIM_GL_TEXTURE1 = 0x84C1u,
    SHIM_GL_TEXTURE2 = 0x84C2u,
    SHIM_GL_TEXTURE3 = 0x84C3u,
    SHIM_GL_ACTIVE_TEXTURE = 0x84E0u,
    SHIM_GL_TEXTURE_BINDING_2D = 0x8069u,
    SHIM_GL_TEXTURE_MAG_FILTER = 0x2800u,
    SHIM_GL_TEXTURE_MIN_FILTER = 0x2801u,
    SHIM_GL_TEXTURE_WRAP_S = 0x2802u,
    SHIM_GL_TEXTURE_WRAP_T = 0x2803u,
    SHIM_GL_NEAREST = 0x2600u,
    SHIM_GL_LINEAR = 0x2601u,
    SHIM_GL_NEAREST_MIPMAP_NEAREST = 0x2700u,
    SHIM_GL_LINEAR_MIPMAP_NEAREST = 0x2701u,
    SHIM_GL_NEAREST_MIPMAP_LINEAR = 0x2702u,
    SHIM_GL_LINEAR_MIPMAP_LINEAR = 0x2703u,
    SHIM_GL_REPEAT = 0x2901u,
    SHIM_GL_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FEu,
    SHIM_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FFu,
    SHIM_GL_VENDOR = 0x1F00u,
    SHIM_GL_RENDERER = 0x1F01u,
    SHIM_GL_VERSION = 0x1F02u,
    SHIM_GL_EXTENSIONS = 0x1F03u,
    SHIM_GL_RGB = 0x1907u,
    SHIM_GL_RGBA = 0x1908u,
    SHIM_GL_RGBA8 = 0x8058u,
    SHIM_GL_UNSIGNED_BYTE = 0x1401u,
    SHIM_GL_UNSIGNED_SHORT_4_4_4_4 = 0x8033u,
    SHIM_GL_UNSIGNED_SHORT_5_5_5_1 = 0x8034u,
    SHIM_GL_UNSIGNED_SHORT_5_6_5 = 0x8363u,
    SHIM_GL_VERTEX_SHADER = 0x8B31u,
    SHIM_GL_FRAGMENT_SHADER = 0x8B30u,
    SHIM_GL_COMPILE_STATUS = 0x8B81u,
    SHIM_GL_LINK_STATUS = 0x8B82u,
    SHIM_GL_CURRENT_PROGRAM = 0x8B8Du,
    SHIM_GL_FRAMEBUFFER = 0x8D40u,
    SHIM_GL_READ_FRAMEBUFFER = 0x8CA8u,
    SHIM_GL_DRAW_FRAMEBUFFER = 0x8CA9u,
    SHIM_GL_READ_FRAMEBUFFER_BINDING = 0x8CAAu,
    SHIM_GL_DRAW_FRAMEBUFFER_BINDING = 0x8CA6u,
    SHIM_GL_COLOR_BUFFER_BIT = 0x00004000u,
    SHIM_GL_DEPTH_BUFFER_BIT = 0x00000100u,
    SHIM_GL_SCISSOR_TEST = 0x0C11u,
    SHIM_GL_BLEND = 0x0BE2u,
    SHIM_GL_CULL_FACE = 0x0B44u,
    SHIM_GL_DEPTH_TEST = 0x0B71u,
    SHIM_GL_DEPTH_WRITEMASK = 0x0B72u,
    SHIM_GL_STENCIL_TEST = 0x0B90u,
    SHIM_GL_COLOR_WRITEMASK = 0x0C23u,
    SHIM_GL_ZERO = 0u,
    SHIM_GL_ONE = 1u,
    SHIM_GL_FUNC_ADD = 0x8006u,
    SHIM_GL_BLEND_EQUATION_RGB = 0x8009u,
    SHIM_GL_BLEND_EQUATION_ALPHA = 0x883Du,
    SHIM_GL_BLEND_DST_RGB = 0x80C8u,
    SHIM_GL_BLEND_SRC_RGB = 0x80C9u,
    SHIM_GL_BLEND_DST_ALPHA = 0x80CAu,
    SHIM_GL_BLEND_SRC_ALPHA = 0x80CBu,
    SHIM_GL_CULL_FACE_MODE = 0x0B45u,
    SHIM_GL_FRONT_FACE = 0x0B46u,
    SHIM_GL_BACK = 0x0405u,
    SHIM_GL_CCW = 0x0901u,
    SHIM_GL_DEPTH_FUNC = 0x0B74u,
    SHIM_GL_LEQUAL = 0x0203u,
    SHIM_GL_ETC1_RGB8_OES = 0x8D64u,
    SHIM_GL_ETC2_RGB8 = 0x9274u,
};

enum {
    BOZ_TIER_HIGH = 0,
    BOZ_TIER_PERF = 1,
};

enum {
    SHIM_MAX_TEX_UNITS = 32,
};

struct glshim_real_gl {
    void (SHIM_GL_APIENTRY *ActiveTexture)(GLenum);
    void (SHIM_GL_APIENTRY *BindTexture)(GLenum, GLuint);
    void (SHIM_GL_APIENTRY *DeleteTextures)(GLsizei, const GLuint *);
    void (SHIM_GL_APIENTRY *GenTextures)(GLsizei, GLuint *);
    void (SHIM_GL_APIENTRY *TexParameteri)(GLenum, GLenum, GLint);
    void (SHIM_GL_APIENTRY *TexParameterf)(GLenum, GLenum, GLfloat);
    void (SHIM_GL_APIENTRY *TexParameterx)(GLenum, GLenum, GLfixed);
    void (SHIM_GL_APIENTRY *TexParameteriv)(GLenum, GLenum, const GLint *);
    void (SHIM_GL_APIENTRY *TexParameterfv)(GLenum, GLenum, const GLfloat *);
    void (SHIM_GL_APIENTRY *TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum,
                                        GLenum, const void *);
    void (SHIM_GL_APIENTRY *TexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum,
                                           GLenum, const void *);
    void (SHIM_GL_APIENTRY *CompressedTexImage2D)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint,
                                                  GLsizei, const void *);
    void (SHIM_GL_APIENTRY *CompressedTexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei,
                                                     GLenum, GLsizei, const void *);
    void (SHIM_GL_APIENTRY *GenerateMipmap)(GLenum);

    const unsigned char *(SHIM_GL_APIENTRY *GetString)(GLenum);
    void (SHIM_GL_APIENTRY *GetIntegerv)(GLenum, GLint *);
    void (SHIM_GL_APIENTRY *GetBooleanv)(GLenum, GLboolean *);
    void (SHIM_GL_APIENTRY *GetFloatv)(GLenum, GLfloat *);
    GLboolean (SHIM_GL_APIENTRY *IsEnabled)(GLenum);
    void (SHIM_GL_APIENTRY *Enable)(GLenum);
    void (SHIM_GL_APIENTRY *Disable)(GLenum);
    void (SHIM_GL_APIENTRY *ColorMask)(GLboolean, GLboolean, GLboolean, GLboolean);
    void (SHIM_GL_APIENTRY *DepthMask)(GLboolean);
    void (SHIM_GL_APIENTRY *DepthFunc)(GLenum);
    void (SHIM_GL_APIENTRY *CullFace)(GLenum);
    void (SHIM_GL_APIENTRY *FrontFace)(GLenum);
    void (SHIM_GL_APIENTRY *Clear)(GLbitfield);
    void (SHIM_GL_APIENTRY *BlendFunc)(GLenum, GLenum);
    void (SHIM_GL_APIENTRY *BlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
    void (SHIM_GL_APIENTRY *BlendEquation)(GLenum);
    void (SHIM_GL_APIENTRY *BlendEquationSeparate)(GLenum, GLenum);
    void (SHIM_GL_APIENTRY *BindFramebuffer)(GLenum, GLuint);
    void (SHIM_GL_APIENTRY *BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint,
                                             GLbitfield, GLenum);

    GLuint (SHIM_GL_APIENTRY *CreateShader)(GLenum);
    void (SHIM_GL_APIENTRY *ShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
    void (SHIM_GL_APIENTRY *CompileShader)(GLuint);
    void (SHIM_GL_APIENTRY *GetShaderiv)(GLuint, GLenum, GLint *);
    void (SHIM_GL_APIENTRY *GetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
    void (SHIM_GL_APIENTRY *DeleteShader)(GLuint);
    GLuint (SHIM_GL_APIENTRY *CreateProgram)(void);
    void (SHIM_GL_APIENTRY *AttachShader)(GLuint, GLuint);
    void (SHIM_GL_APIENTRY *LinkProgram)(GLuint);
    void (SHIM_GL_APIENTRY *GetProgramiv)(GLuint, GLenum, GLint *);
    void (SHIM_GL_APIENTRY *GetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
    void (SHIM_GL_APIENTRY *DeleteProgram)(GLuint);
    void (SHIM_GL_APIENTRY *UseProgram)(GLuint);
    GLint (SHIM_GL_APIENTRY *GetUniformLocation)(GLuint, const GLchar *);
    void (SHIM_GL_APIENTRY *Uniform1i)(GLint, GLint);

    void (SHIM_GL_APIENTRY *DrawArrays)(GLenum, GLint, GLsizei);
    void (SHIM_GL_APIENTRY *DrawElements)(GLenum, GLsizei, GLenum, const void *);
};

struct glshim_state {
    int depth_test;
    int blend;
    int scissor_test;
    int cull_face;
    int stencil_test;
    GLenum blend_src_rgb;
    GLenum blend_dst_rgb;
    GLenum blend_src_a;
    GLenum blend_dst_a;
    GLenum blend_eq_rgb;
    GLenum blend_eq_a;
    GLenum cull_mode;
    GLenum front_face;
    GLenum depth_func;
    GLboolean depth_mask;
    GLboolean color_mask[4];

    GLuint cur_prog;
    unsigned int active_unit;
    GLuint bound_tex[SHIM_MAX_TEX_UNITS];
    GLuint bound_draw_fbo;
    GLuint bound_read_fbo;

    GLuint scene_fbo;
    int has_scene_fbo;
    int world_3d_draws;
    int in_viewmodel_pass;
};

extern struct boz_gfx_host_api g_glshim_host;
extern struct glshim_real_gl g_real_gl;
extern struct glshim_state g_glshim_state;
extern int g_glshim_tier;

void glshim_log(int level, const char *fmt, ...);
void glshim_init_gpu_tier_once(void);

void *glshim_textures_lookup(const char *symbol);
void glshim_textures_bind_companions(int *out_has_n, int *out_has_s);
bool glshim_textures_is_arms(GLuint tex);
void glshim_textures_resync(void);
void glshim_textures_shutdown(void);

void *glshim_shaders_lookup(const char *symbol);
void glshim_shaders_on_draw(void);
void glshim_shaders_shutdown(void);

#endif
