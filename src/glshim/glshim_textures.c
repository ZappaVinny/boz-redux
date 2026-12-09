/* One-time upload texture hashing (FNV-1a 64-bit) cached by GL texture ID,
 * HD diffuse overrides, _n/_s companion maps, mipmap upgrades, and anisotropic filtering. */
#include "glshim_internal.h"

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#endif
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    TEX_FLAG_MIPMAPPED = 1 << 0,
    TEX_FLAG_3D_CANDIDATE = 1 << 1,
    TEX_FLAG_OVERRIDDEN = 1 << 2,
    TEX_FLAG_ARMS = 1 << 3,
};

struct tex_entry {
    GLuint id;
    uint8_t state; /* 0 = empty, 1 = occupied, 2 = tombstone */
    uint8_t flags;
    uint16_t width;
    uint16_t height;
    uint64_t hash;
    GLuint normal_tex;
    GLuint spec_tex;
};

static struct tex_entry *g_tex_table;
static size_t g_tex_cap;
static size_t g_tex_count;
static size_t g_tex_used;

static GLuint *g_companion_ids;
static size_t g_companion_cap;
static size_t g_companion_count;

static int g_aniso_checked;
static GLfloat g_aniso_target = 1.0f;
static int g_has_any_companions;
static GLint g_rgba_internal_fmt;

static inline uint32_t hash_tex_id(GLuint id) {
    return id * 2654435761u;
}

static bool tex_table_rehash(size_t new_cap) {
    struct tex_entry *old_table = g_tex_table;
    size_t old_cap = g_tex_cap;
    struct tex_entry *fresh = calloc(new_cap, sizeof(*fresh));
    if (!fresh) {
        return false;
    }
    size_t mask = new_cap - 1u;
    size_t count = 0;
    for (size_t i = 0; i < old_cap; ++i) {
        if (old_table[i].state != 1) {
            continue;
        }
        size_t idx = hash_tex_id(old_table[i].id) & mask;
        while (fresh[idx].state == 1) {
            idx = (idx + 1u) & mask;
        }
        fresh[idx] = old_table[i];
        count++;
    }
    free(old_table);
    g_tex_table = fresh;
    g_tex_cap = new_cap;
    g_tex_count = count;
    g_tex_used = count;
    return true;
}

static struct tex_entry *tex_find(GLuint id, bool create) {
    if (id == 0) {
        return NULL;
    }
    if (create && (!g_tex_table || (g_tex_used + 1u) * 2u >= g_tex_cap)) {
        size_t next_cap = g_tex_cap ? g_tex_cap * 2u : 1024u;
        if (g_tex_count * 4u < g_tex_cap && g_tex_cap >= 1024u) {
            next_cap = g_tex_cap;
        }
        if (!tex_table_rehash(next_cap) && !g_tex_table) {
            return NULL;
        }
    }
    if (!g_tex_table) {
        return NULL;
    }
    size_t mask = g_tex_cap - 1u;
    size_t idx = hash_tex_id(id) & mask;
    size_t first_tomb = (size_t)-1;
    for (size_t probe = 0; probe < g_tex_cap; ++probe) {
        struct tex_entry *e = &g_tex_table[idx];
        if (e->state == 0) {
            if (!create) {
                return NULL;
            }
            struct tex_entry *slot = (first_tomb != (size_t)-1) ? &g_tex_table[first_tomb] : e;
            if (slot->state == 0) {
                g_tex_used++;
            }
            memset(slot, 0, sizeof(*slot));
            slot->id = id;
            slot->state = 1;
            g_tex_count++;
            return slot;
        }
        if (e->state == 1 && e->id == id) {
            return e;
        }
        if (e->state == 2 && first_tomb == (size_t)-1) {
            first_tomb = idx;
        }
        idx = (idx + 1u) & mask;
    }
    return NULL;
}

static void record_companion_id(GLuint tex) {
    if (!tex) {
        return;
    }
    for (size_t i = 0; i < g_companion_count; ++i) {
        if (g_companion_ids[i] == tex) {
            return;
        }
    }
    if (g_companion_count == g_companion_cap) {
        size_t next = g_companion_cap ? g_companion_cap * 2u : 64u;
        GLuint *grown = realloc(g_companion_ids, next * sizeof(*grown));
        if (!grown) {
            return;
        }
        g_companion_ids = grown;
        g_companion_cap = next;
    }
    g_companion_ids[g_companion_count++] = tex;
}

static void forget_companion_id(GLuint tex) {
    for (size_t i = 0; i < g_companion_count; ++i) {
        if (g_companion_ids[i] == tex) {
            g_companion_ids[i] = g_companion_ids[--g_companion_count];
            return;
        }
    }
}

static bool is_companion_tex(GLuint tex) {
    if (!tex || !g_companion_count) {
        return false;
    }
    for (size_t i = 0; i < g_companion_count; ++i) {
        if (g_companion_ids[i] == tex) {
            return true;
        }
    }
    return false;
}

static void release_companion_maps(struct tex_entry *e) {
    if (!e) {
        return;
    }
    if (e->normal_tex) {
        forget_companion_id(e->normal_tex);
        if (g_real_gl.DeleteTextures) {
            g_real_gl.DeleteTextures(1, &e->normal_tex);
        }
        e->normal_tex = 0;
    }
    if (e->spec_tex) {
        forget_companion_id(e->spec_tex);
        if (g_real_gl.DeleteTextures) {
            g_real_gl.DeleteTextures(1, &e->spec_tex);
        }
        e->spec_tex = 0;
    }
}

static void tex_remove(GLuint id) {
    struct tex_entry *e = tex_find(id, false);
    if (!e) {
        return;
    }
    release_companion_maps(e);
    memset(e, 0, sizeof(*e));
    e->state = 2;
    if (g_tex_count > 0) {
        g_tex_count--;
    }
}

static void check_aniso_support(void) {
    if (g_aniso_checked) {
        return;
    }
    glshim_init_gpu_tier_once();
    g_aniso_checked = 1;
    if (!g_real_gl.GetString || !g_real_gl.GetFloatv) {
        return;
    }
    const char *exts = (const char *)g_real_gl.GetString(SHIM_GL_EXTENSIONS);
    if (exts && strstr(exts, "GL_EXT_texture_filter_anisotropic")) {
        GLfloat mx = 1.0f;
        g_real_gl.GetFloatv(SHIM_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &mx);
        GLfloat cap = (g_glshim_tier == BOZ_TIER_PERF) ? 2.0f : 16.0f;
        if (mx > cap) {
            mx = cap;
        }
        if (mx >= 2.0f) {
            g_aniso_target = mx;
            glshim_log(BOZ_GFX_LOG_INFO, "Anisotropic filtering active (%s): %.1fx",
                       g_glshim_tier == BOZ_TIER_PERF ? "PERF" : "HIGH", (double)g_aniso_target);
        }
    }
}

static inline GLuint current_tex2d(void) {
    return g_glshim_state.active_unit < SHIM_MAX_TEX_UNITS
               ? g_glshim_state.bound_tex[g_glshim_state.active_unit]
               : 0;
}

static inline void apply_aniso_on_bound(GLenum target) {
    if (target != SHIM_GL_TEXTURE_2D || !g_real_gl.TexParameterf) {
        return;
    }
    GLuint tex = current_tex2d();
    if (!tex || is_companion_tex(tex)) {
        return;
    }
    check_aniso_support();
    if (g_aniso_target >= 2.0f) {
        g_real_gl.TexParameterf(SHIM_GL_TEXTURE_2D, SHIM_GL_TEXTURE_MAX_ANISOTROPY_EXT,
                                g_aniso_target);
    }
}

static inline int is_mipmap_filter(GLint param) {
    return param >= (GLint)SHIM_GL_NEAREST_MIPMAP_NEAREST &&
           param <= (GLint)SHIM_GL_LINEAR_MIPMAP_LINEAR;
}

static GLint internal_rgba_format(void) {
    if (g_rgba_internal_fmt == 0) {
        const char *ver = g_real_gl.GetString
                              ? (const char *)g_real_gl.GetString(SHIM_GL_VERSION)
                              : NULL;
        if (ver && (!strstr(ver, "OpenGL ES") || strstr(ver, "OpenGL ES 3.") != NULL)) {
            g_rgba_internal_fmt = (GLint)SHIM_GL_RGBA8;
        } else {
            g_rgba_internal_fmt = (GLint)SHIM_GL_RGBA;
        }
    }
    return g_rgba_internal_fmt;
}

static bool is_arms_tex_hash(uint64_t h) {
    return h == 0x8c3e0ae32a2e08c4ULL || h == 0xb9ebd5d43a89947fULL ||
           h == 0x1e1182f80ce1620eULL || h == 0xce2b8672215feb73ULL ||
           h == 0x653d13eb3fa5917eULL || h == 0x779c6760276cac01ULL ||
           h == 0xd028e8a7bc85e252ULL || h == 0x9736002c1c9ed9fdULL;
}

static uint64_t fnv1a_64(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static GLuint upload_png_companion(const char *path) {
    if (!g_real_gl.GenTextures || !g_real_gl.BindTexture || !g_real_gl.TexImage2D ||
        !g_real_gl.TexParameteri || !g_real_gl.GetIntegerv) {
        return 0;
    }
    int w = 0, h = 0, ch = 0;
    stbi_uc *px = stbi_load(path, &w, &h, &ch, 4);
    if (!px) {
        return 0;
    }
    GLuint t = 0;
    GLint prev_tex = 0;
    g_real_gl.GetIntegerv(SHIM_GL_TEXTURE_BINDING_2D, &prev_tex);
    g_real_gl.GenTextures(1, &t);
    if (t) {
        record_companion_id(t);
        g_real_gl.BindTexture(SHIM_GL_TEXTURE_2D, t);
        g_real_gl.TexImage2D(SHIM_GL_TEXTURE_2D, 0, internal_rgba_format(), w, h, 0, SHIM_GL_RGBA,
                             SHIM_GL_UNSIGNED_BYTE, px);
        if (g_real_gl.GenerateMipmap) {
            g_real_gl.GenerateMipmap(SHIM_GL_TEXTURE_2D);
        }
        g_real_gl.TexParameteri(SHIM_GL_TEXTURE_2D, SHIM_GL_TEXTURE_MIN_FILTER,
                                g_real_gl.GenerateMipmap ? (GLint)SHIM_GL_LINEAR_MIPMAP_LINEAR
                                                         : (GLint)SHIM_GL_LINEAR);
        g_real_gl.TexParameteri(SHIM_GL_TEXTURE_2D, SHIM_GL_TEXTURE_MAG_FILTER,
                                (GLint)SHIM_GL_LINEAR);
        g_real_gl.TexParameteri(SHIM_GL_TEXTURE_2D, SHIM_GL_TEXTURE_WRAP_S,
                                (GLint)SHIM_GL_REPEAT);
        g_real_gl.TexParameteri(SHIM_GL_TEXTURE_2D, SHIM_GL_TEXTURE_WRAP_T,
                                (GLint)SHIM_GL_REPEAT);
        check_aniso_support();
        if (g_aniso_target >= 2.0f && g_real_gl.TexParameterf) {
            g_real_gl.TexParameterf(SHIM_GL_TEXTURE_2D, SHIM_GL_TEXTURE_MAX_ANISOTROPY_EXT,
                                    g_aniso_target);
        }
        g_real_gl.BindTexture(SHIM_GL_TEXTURE_2D, (GLuint)prev_tex);
    }
    stbi_image_free(px);
    return t;
}

static void load_companion_maps(struct tex_entry *e, uint64_t hash) {
    if (!e || !g_glshim_host.find_texture_file) {
        return;
    }
    char fname[64];
    char path[1200];

    snprintf(fname, sizeof(fname), "%016llx_n.png", (unsigned long long)hash);
    if (g_glshim_host.find_texture_file(fname, path, sizeof(path))) {
        GLuint nmap = upload_png_companion(path);
        if (nmap) {
            e->normal_tex = nmap;
            g_has_any_companions = 1;
            glshim_log(BOZ_GFX_LOG_INFO, "Loaded normal map %s -> tex=%u", fname, nmap);
        }
    }

    snprintf(fname, sizeof(fname), "%016llx_s.png", (unsigned long long)hash);
    if (g_glshim_host.find_texture_file(fname, path, sizeof(path))) {
        GLuint smap = upload_png_companion(path);
        if (smap) {
            e->spec_tex = smap;
            g_has_any_companions = 1;
            glshim_log(BOZ_GFX_LOG_INFO, "Loaded specular map %s -> tex=%u", fname, smap);
        }
    }
}

static bool try_replace_hd_diffuse(GLenum target, struct tex_entry *e, uint64_t hash, GLsizei w,
                                   GLsizei h, const char *label) {
    if (!g_glshim_host.find_texture_file || !g_real_gl.TexImage2D) {
        return false;
    }
    char fname[64];
    char path[1200];
    snprintf(fname, sizeof(fname), "%016llx.png", (unsigned long long)hash);
    if (!g_glshim_host.find_texture_file(fname, path, sizeof(path))) {
        return false;
    }
    int nw = 0, nh = 0, ch = 0;
    stbi_uc *px = stbi_load(path, &nw, &nh, &ch, 4);
    if (!px) {
        return false;
    }
    g_real_gl.TexImage2D(target, 0, internal_rgba_format(), nw, nh, 0, SHIM_GL_RGBA,
                         SHIM_GL_UNSIGNED_BYTE, px);
    if (g_real_gl.GenerateMipmap) {
        g_real_gl.GenerateMipmap(target);
    }
    if (g_real_gl.TexParameteri) {
        g_real_gl.TexParameteri(
            target, SHIM_GL_TEXTURE_MIN_FILTER,
            g_real_gl.GenerateMipmap ? (GLint)SHIM_GL_LINEAR_MIPMAP_LINEAR : (GLint)SHIM_GL_LINEAR);
        g_real_gl.TexParameteri(target, SHIM_GL_TEXTURE_MAG_FILTER, (GLint)SHIM_GL_LINEAR);
    }
    e->flags |= TEX_FLAG_OVERRIDDEN | TEX_FLAG_MIPMAPPED | TEX_FLAG_3D_CANDIDATE;
    apply_aniso_on_bound(target);
    stbi_image_free(px);
    glshim_log(BOZ_GFX_LOG_INFO, "Replaced %s %016llx (%dx%d -> %dx%d)", label,
               (unsigned long long)hash, w, h, nw, nh);
    return true;
}

static void SHIM_GL_APIENTRY shim_glActiveTexture(GLenum texture) {
    if (texture >= SHIM_GL_TEXTURE0 && texture < SHIM_GL_TEXTURE0 + SHIM_MAX_TEX_UNITS) {
        g_glshim_state.active_unit = (unsigned int)(texture - SHIM_GL_TEXTURE0);
    }
    if (g_real_gl.ActiveTexture) {
        g_real_gl.ActiveTexture(texture);
    }
}

static void SHIM_GL_APIENTRY shim_glBindTexture(GLenum target, GLuint texture) {
    if (target == SHIM_GL_TEXTURE_2D && g_glshim_state.active_unit < SHIM_MAX_TEX_UNITS) {
        g_glshim_state.bound_tex[g_glshim_state.active_unit] = texture;
    }
    if (g_real_gl.BindTexture) {
        g_real_gl.BindTexture(target, texture);
    }
}

static void SHIM_GL_APIENTRY shim_glDeleteTextures(GLsizei n, const GLuint *textures) {
    if (textures && n > 0) {
        for (GLsizei i = 0; i < n; ++i) {
            GLuint t = textures[i];
            tex_remove(t);
            for (unsigned int u = 0; u < SHIM_MAX_TEX_UNITS; ++u) {
                if (g_glshim_state.bound_tex[u] == t) {
                    g_glshim_state.bound_tex[u] = 0;
                }
            }
        }
    }
    if (g_real_gl.DeleteTextures) {
        g_real_gl.DeleteTextures(n, textures);
    }
}

static void prepare_level0_entry(struct tex_entry *e, GLsizei width, GLsizei height, uint64_t hash) {
    bool hash_changed = (e->hash != hash);
    if (hash_changed) {
        release_companion_maps(e);
        e->flags = 0;
        e->hash = hash;
    }
    e->width = (uint16_t)width;
    e->height = (uint16_t)height;
    if (is_arms_tex_hash(hash)) {
        e->flags |= TEX_FLAG_ARMS;
    }
    if (hash_changed) {
        load_companion_maps(e, hash);
    }
}

static void SHIM_GL_APIENTRY shim_glTexImage2D(GLenum target, GLint level, GLint internalformat,
                                              GLsizei width, GLsizei height, GLint border,
                                              GLenum format, GLenum type, const void *pixels) {
    GLuint tex = current_tex2d();
    struct tex_entry *e = NULL;
    if (target == SHIM_GL_TEXTURE_2D && tex != 0 && !is_companion_tex(tex)) {
        e = tex_find(tex, true);
        if (e && level > 0 && (e->flags & TEX_FLAG_OVERRIDDEN)) {
            return;
        }
        if (e && level == 0 && width >= 8 && height >= 8 && pixels) {
            /* Match original Boz-kero FNV-1a byte-size formula for pack hash compatibility. */
            size_t bpp = (type == SHIM_GL_UNSIGNED_SHORT_4_4_4_4 ||
                          type == SHIM_GL_UNSIGNED_SHORT_5_5_5_1 ||
                          type == SHIM_GL_UNSIGNED_SHORT_5_6_5)
                             ? 2u
                             : ((format == SHIM_GL_RGBA) ? 4u : (format == SHIM_GL_RGB ? 3u : 2u));
            size_t sz = (size_t)width * (size_t)height * bpp;
            uint64_t hash = fnv1a_64(pixels, sz);
            prepare_level0_entry(e, width, height, hash);
            if (try_replace_hd_diffuse(target, e, hash, width, height, "TEX2D")) {
                return;
            }
        }
    }
    if (g_real_gl.TexImage2D) {
        g_real_gl.TexImage2D(target, level, internalformat, width, height, border, format, type,
                             pixels);
    }
    if (e) {
        if (level > 0) {
            e->flags |= TEX_FLAG_MIPMAPPED;
            apply_aniso_on_bound(target);
        } else if (width >= 64 && height >= 64) {
            e->flags |= TEX_FLAG_3D_CANDIDATE;
            apply_aniso_on_bound(target);
        }
    }
}

static void SHIM_GL_APIENTRY shim_glTexSubImage2D(GLenum target, GLint level, GLint xoffset,
                                                 GLint yoffset, GLsizei width, GLsizei height,
                                                 GLenum format, GLenum type, const void *pixels) {
    if (target == SHIM_GL_TEXTURE_2D) {
        GLuint tex = current_tex2d();
        struct tex_entry *e = (tex != 0 && !is_companion_tex(tex)) ? tex_find(tex, false) : NULL;
        if (e && (e->flags & TEX_FLAG_OVERRIDDEN)) {
            return;
        }
    }
    if (g_real_gl.TexSubImage2D) {
        g_real_gl.TexSubImage2D(target, level, xoffset, yoffset, width, height, format, type,
                                pixels);
    }
}

static void SHIM_GL_APIENTRY shim_glCompressedTexImage2D(GLenum target, GLint level,
                                                        GLenum internalformat, GLsizei width,
                                                        GLsizei height, GLint border,
                                                        GLsizei image_size, const void *data) {
    GLuint tex = current_tex2d();
    struct tex_entry *e = NULL;
    if (target == SHIM_GL_TEXTURE_2D && tex != 0 && !is_companion_tex(tex)) {
        e = tex_find(tex, true);
        if (e && level > 0 && (e->flags & TEX_FLAG_OVERRIDDEN)) {
            return;
        }
        if (e && level == 0 && width >= 16 && height >= 16 && data && image_size > 0) {
            uint64_t hash = fnv1a_64(data, (size_t)image_size);
            prepare_level0_entry(e, width, height, hash);
            if (try_replace_hd_diffuse(target, e, hash, width, height, "ETC")) {
                return;
            }
        }
    }
    if (g_real_gl.CompressedTexImage2D) {
        g_real_gl.CompressedTexImage2D(target, level, internalformat, width, height, border,
                                       image_size, data);
    }
    if (e) {
        if (level > 0) {
            e->flags |= TEX_FLAG_MIPMAPPED;
            apply_aniso_on_bound(target);
        } else if (width >= 32 && height >= 32) {
            e->flags |= TEX_FLAG_3D_CANDIDATE;
            apply_aniso_on_bound(target);
        }
    }
}

static void SHIM_GL_APIENTRY shim_glCompressedTexSubImage2D(GLenum target, GLint level,
                                                           GLint xoffset, GLint yoffset,
                                                           GLsizei width, GLsizei height,
                                                           GLenum format, GLsizei image_size,
                                                           const void *data) {
    if (target == SHIM_GL_TEXTURE_2D) {
        GLuint tex = current_tex2d();
        struct tex_entry *e = (tex != 0 && !is_companion_tex(tex)) ? tex_find(tex, false) : NULL;
        if (e && (e->flags & TEX_FLAG_OVERRIDDEN)) {
            return;
        }
    }
    if (g_real_gl.CompressedTexSubImage2D) {
        g_real_gl.CompressedTexSubImage2D(target, level, xoffset, yoffset, width, height, format,
                                          image_size, data);
    }
}

static void SHIM_GL_APIENTRY shim_glGenerateMipmap(GLenum target) {
    if (g_real_gl.GenerateMipmap) {
        g_real_gl.GenerateMipmap(target);
    }
    if (target != SHIM_GL_TEXTURE_2D) {
        return;
    }
    GLuint tex = current_tex2d();
    if (tex && !is_companion_tex(tex)) {
        struct tex_entry *e = tex_find(tex, true);
        if (e) {
            e->flags |= TEX_FLAG_MIPMAPPED;
        }
        apply_aniso_on_bound(target);
    }
}

static GLint filter_upgrade(GLint param, GLuint tex) {
    if (!tex || is_companion_tex(tex)) {
        return param;
    }
    struct tex_entry *e = tex_find(tex, false);
    if (!e) {
        return param;
    }
    if ((e->flags & TEX_FLAG_OVERRIDDEN) &&
        (param == (GLint)SHIM_GL_LINEAR || param == (GLint)SHIM_GL_LINEAR_MIPMAP_NEAREST)) {
        return (GLint)SHIM_GL_LINEAR_MIPMAP_LINEAR;
    }
    if (param == (GLint)SHIM_GL_LINEAR_MIPMAP_NEAREST && (e->flags & TEX_FLAG_MIPMAPPED)) {
        return (GLint)SHIM_GL_LINEAR_MIPMAP_LINEAR;
    }
    return param;
}

static void maybe_apply_aniso_for_min_filter(GLenum target, GLenum pname, GLint param) {
    if (target != SHIM_GL_TEXTURE_2D || pname != SHIM_GL_TEXTURE_MIN_FILTER) {
        return;
    }
    GLuint tex = current_tex2d();
    struct tex_entry *e = tex_find(tex, false);
    if (is_mipmap_filter(param) || (e && (e->flags & TEX_FLAG_3D_CANDIDATE))) {
        apply_aniso_on_bound(target);
    }
}

static void SHIM_GL_APIENTRY shim_glTexParameteri(GLenum target, GLenum pname, GLint param) {
    if (target == SHIM_GL_TEXTURE_2D) {
        GLuint tex = current_tex2d();
        if (pname == SHIM_GL_TEXTURE_MIN_FILTER) {
            param = filter_upgrade(param, tex);
        } else if (pname == SHIM_GL_TEXTURE_MAX_ANISOTROPY_EXT && !is_companion_tex(tex)) {
            check_aniso_support();
            if (g_aniso_target >= 2.0f && (GLfloat)param < g_aniso_target) {
                param = (GLint)g_aniso_target;
            }
        }
    }
    if (g_real_gl.TexParameteri) {
        g_real_gl.TexParameteri(target, pname, param);
    }
    maybe_apply_aniso_for_min_filter(target, pname, param);
}

static void SHIM_GL_APIENTRY shim_glTexParameterf(GLenum target, GLenum pname, GLfloat param) {
    if (target == SHIM_GL_TEXTURE_2D) {
        GLuint tex = current_tex2d();
        if (pname == SHIM_GL_TEXTURE_MIN_FILTER) {
            param = (GLfloat)filter_upgrade((GLint)param, tex);
        } else if (pname == SHIM_GL_TEXTURE_MAX_ANISOTROPY_EXT && !is_companion_tex(tex)) {
            check_aniso_support();
            if (g_aniso_target >= 2.0f && param < g_aniso_target) {
                param = g_aniso_target;
            }
        }
    }
    if (g_real_gl.TexParameterf) {
        g_real_gl.TexParameterf(target, pname, param);
    }
    maybe_apply_aniso_for_min_filter(target, pname, (GLint)param);
}

static void SHIM_GL_APIENTRY shim_glTexParameterx(GLenum target, GLenum pname, GLfixed param) {
    if (g_real_gl.TexParameterx) {
        g_real_gl.TexParameterx(target, pname, param);
    }
    maybe_apply_aniso_for_min_filter(target, pname, (GLint)param);
}

static void SHIM_GL_APIENTRY shim_glTexParameteriv(GLenum target, GLenum pname,
                                                   const GLint *params) {
    if (g_real_gl.TexParameteriv) {
        g_real_gl.TexParameteriv(target, pname, params);
    }
    if (params) {
        maybe_apply_aniso_for_min_filter(target, pname, params[0]);
    }
}

static void SHIM_GL_APIENTRY shim_glTexParameterfv(GLenum target, GLenum pname,
                                                   const GLfloat *params) {
    if (g_real_gl.TexParameterfv) {
        g_real_gl.TexParameterfv(target, pname, params);
    }
    if (params) {
        maybe_apply_aniso_for_min_filter(target, pname, (GLint)params[0]);
    }
}

void glshim_textures_bind_companions(int *out_has_n, int *out_has_s) {
    int hn = 0;
    int hs = 0;
    if (g_has_any_companions && g_real_gl.ActiveTexture && g_real_gl.BindTexture) {
        GLuint tex0 = g_glshim_state.bound_tex[0];
        struct tex_entry *e = tex_find(tex0, false);
        if (e && (e->normal_tex || e->spec_tex)) {
            unsigned int prev_unit = g_glshim_state.active_unit;
            if (e->normal_tex) {
                g_real_gl.ActiveTexture(SHIM_GL_TEXTURE2);
                g_real_gl.BindTexture(SHIM_GL_TEXTURE_2D, e->normal_tex);
                hn = 1;
            }
            if (e->spec_tex) {
                g_real_gl.ActiveTexture(SHIM_GL_TEXTURE3);
                g_real_gl.BindTexture(SHIM_GL_TEXTURE_2D, e->spec_tex);
                hs = 1;
            }
            g_real_gl.ActiveTexture(SHIM_GL_TEXTURE0 + prev_unit);
        }
    }
    *out_has_n = hn;
    *out_has_s = hs;
}

bool glshim_textures_is_arms(GLuint tex) {
    if (!tex || is_companion_tex(tex)) {
        return false;
    }
    struct tex_entry *e = tex_find(tex, false);
    return e && (e->flags & TEX_FLAG_ARMS) != 0;
}

void glshim_textures_resync(void) {
    if (!g_real_gl.GetIntegerv) {
        return;
    }
    GLint active = (GLint)SHIM_GL_TEXTURE0;
    g_real_gl.GetIntegerv(SHIM_GL_ACTIVE_TEXTURE, &active);
    unsigned int unit = (active >= (GLint)SHIM_GL_TEXTURE0 &&
                         active < (GLint)(SHIM_GL_TEXTURE0 + SHIM_MAX_TEX_UNITS))
                            ? (unsigned int)(active - (GLint)SHIM_GL_TEXTURE0)
                            : 0u;
    g_glshim_state.active_unit = unit;
    if (g_real_gl.ActiveTexture) {
        for (unsigned int u = 0; u < 4u; ++u) {
            GLint bound = 0;
            g_real_gl.ActiveTexture(SHIM_GL_TEXTURE0 + u);
            g_real_gl.GetIntegerv(SHIM_GL_TEXTURE_BINDING_2D, &bound);
            g_glshim_state.bound_tex[u] = (GLuint)bound;
        }
        g_real_gl.ActiveTexture((GLenum)active);
    }
}

void *glshim_textures_lookup(const char *symbol) {
    if (strcmp(symbol, "glActiveTexture") == 0) {
        return (void *)(uintptr_t)&shim_glActiveTexture;
    }
    if (strcmp(symbol, "glBindTexture") == 0) {
        return (void *)(uintptr_t)&shim_glBindTexture;
    }
    if (strcmp(symbol, "glDeleteTextures") == 0) {
        return (void *)(uintptr_t)&shim_glDeleteTextures;
    }
    if (strcmp(symbol, "glTexImage2D") == 0) {
        return (void *)(uintptr_t)&shim_glTexImage2D;
    }
    if (strcmp(symbol, "glTexSubImage2D") == 0) {
        return (void *)(uintptr_t)&shim_glTexSubImage2D;
    }
    if (strcmp(symbol, "glCompressedTexImage2D") == 0) {
        return (void *)(uintptr_t)&shim_glCompressedTexImage2D;
    }
    if (strcmp(symbol, "glCompressedTexSubImage2D") == 0) {
        return (void *)(uintptr_t)&shim_glCompressedTexSubImage2D;
    }
    if (strcmp(symbol, "glGenerateMipmap") == 0) {
        return (void *)(uintptr_t)&shim_glGenerateMipmap;
    }
    if (strcmp(symbol, "glTexParameteri") == 0) {
        return (void *)(uintptr_t)&shim_glTexParameteri;
    }
    if (strcmp(symbol, "glTexParameterf") == 0) {
        return (void *)(uintptr_t)&shim_glTexParameterf;
    }
    if (strcmp(symbol, "glTexParameterx") == 0) {
        return (void *)(uintptr_t)&shim_glTexParameterx;
    }
    if (strcmp(symbol, "glTexParameteriv") == 0) {
        return (void *)(uintptr_t)&shim_glTexParameteriv;
    }
    if (strcmp(symbol, "glTexParameterfv") == 0) {
        return (void *)(uintptr_t)&shim_glTexParameterfv;
    }
    return NULL;
}

void glshim_textures_shutdown(void) {
    free(g_tex_table);
    g_tex_table = NULL;
    g_tex_cap = 0;
    g_tex_count = 0;
    g_tex_used = 0;
    free(g_companion_ids);
    g_companion_ids = NULL;
    g_companion_cap = 0;
    g_companion_count = 0;
    g_aniso_checked = 0;
    g_aniso_target = 1.0f;
    g_has_any_companions = 0;
    g_rgba_internal_fmt = 0;
}
