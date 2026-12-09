/* Unit tests for the Client-Data-GPU contract (gfx_driver) and libboz_glshim. */
#include "boz_gfx_driver.h"
#include "client_config.h"
#include "gfx_driver.h"
#include "mods.h"
#include "platform/platform.h"
#include "posix_compat.h"
#include "test_support.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32) && defined(__i386__)
#define TEST_GL_APIENTRY __stdcall
#else
#define TEST_GL_APIENTRY
#endif

/* Stubs for s3e_host / s3e_egl symbols referenced by gfx_driver.c. */
static void *test_resolve_real_gl(const char *symbol);

void *lookup_real_gl(const char *symbol) {
    return test_resolve_real_gl(symbol);
}

int egl_backend_drawable_size(int *width, int *height) {
    if (width) {
        *width = 1280;
    }
    if (height) {
        *height = 720;
    }
    return 1;
}

static char g_root[1024];

static void write_text_file(const char *relative, const char *text) {
    char path[1200];
    snprintf(path, sizeof(path), "%s/%s", g_root, relative);
    for (char *slash = strchr(path + strlen(g_root) + 1, '/'); slash;
         slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        mkdir(path, 0755);
        *slash = '/';
    }
    FILE *file = fopen(path, "wb");
    assert(file);
    fputs(text, file);
    fclose(file);
}

static uint32_t test_crc32(const uint8_t *buf, size_t len) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c ^= buf[i];
        for (int k = 0; k < 8; ++k) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
    }
    return c ^ 0xFFFFFFFFu;
}

static void write_be32(FILE *f, uint32_t v) {
    uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
    fwrite(b, 1, 4, f);
}

static void write_png_chunk(FILE *f, const char type[4], const uint8_t *data, uint32_t len) {
    uint8_t buf[64];
    assert(4u + len <= sizeof(buf));
    memcpy(buf, type, 4);
    if (len && data) {
        memcpy(buf + 4, data, len);
    }
    write_be32(f, len);
    fwrite(type, 1, 4, f);
    if (len && data) {
        fwrite(data, 1, len, f);
    }
    write_be32(f, test_crc32(buf, 4u + len));
}

static void write_1x1_png(const char *relative) {
    char path[1200];
    snprintf(path, sizeof(path), "%s/%s", g_root, relative);
    for (char *slash = strchr(path + strlen(g_root) + 1, '/'); slash;
         slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        mkdir(path, 0755);
        *slash = '/';
    }
    FILE *f = fopen(path, "wb");
    assert(f);
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    static const uint8_t ihdr[13] = {0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0};
    const uint8_t raw[5] = {0x00, 0x80, 0x80, 0xFF, 0xFF};
    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < sizeof(raw); ++i) {
        s1 = (s1 + raw[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    uint32_t adler = (s2 << 16) | s1;
    uint8_t idat[16] = {
        0x78, 0x01, 0x01, 0x05, 0x00, 0xFA, 0xFF, raw[0],
        raw[1], raw[2], raw[3], raw[4], (uint8_t)(adler >> 24), (uint8_t)(adler >> 16),
        (uint8_t)(adler >> 8), (uint8_t)adler,
    };
    fwrite(sig, 1, 8, f);
    write_png_chunk(f, "IHDR", ihdr, sizeof(ihdr));
    write_png_chunk(f, "IDAT", idat, sizeof(idat));
    write_png_chunk(f, "IEND", NULL, 0);
    fclose(f);
}

/* ---------------- Mock GLES Driver for testing libboz_glshim directly ---------------- */
static const char *g_mock_renderer = "Adreno (TM) 740";
static const char *g_mock_vendor = "Qualcomm";
static const char *g_mock_extensions = "GL_OES_standard_derivatives GL_EXT_texture_filter_anisotropic";
static unsigned int g_mock_active_unit;
static unsigned int g_mock_bound_tex[32];
static unsigned int g_mock_next_tex = 100;
static unsigned int g_mock_cur_prog;
static unsigned int g_mock_draw_fbo;
static unsigned int g_mock_read_fbo;
static unsigned char g_mock_depth_test;
static int g_mock_enable_calls;
static int g_mock_tex2d_calls;
static int g_mock_comp_tex2d_calls;
static int g_mock_draw_calls;
static int g_mock_find_tex_calls;
static int g_mock_fail_next_compile;
static char g_mock_last_shader_src[8192];
static int g_mock_last_compile_ok = 1;
static int g_mock_uniform_vals[8];
static char g_mock_logs[4096];

static void mock_log_msg(int level, const char *fmt, ...) {
    (void)level;
    size_t used = strlen(g_mock_logs);
    if (used + 2 >= sizeof(g_mock_logs)) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_mock_logs + used, sizeof(g_mock_logs) - used, fmt, ap);
    va_end(ap);
    used = strlen(g_mock_logs);
    if (used + 2 < sizeof(g_mock_logs)) {
        g_mock_logs[used] = '\n';
        g_mock_logs[used + 1] = '\0';
    }
}

static bool mock_find_texture_file(const char *filename, char *out_path, size_t out_size) {
    g_mock_find_tex_calls++;
    return gfx_driver_find_texture_file(g_root, filename, out_path, out_size);
}

static const unsigned char *TEST_GL_APIENTRY mock_glGetString(unsigned int name) {
    if (name == 0x1F00u) {
        return (const unsigned char *)g_mock_vendor;
    }
    if (name == 0x1F01u) {
        return (const unsigned char *)g_mock_renderer;
    }
    if (name == 0x1F02u) {
        return (const unsigned char *)"OpenGL ES 3.2";
    }
    if (name == 0x1F03u) {
        return (const unsigned char *)g_mock_extensions;
    }
    return NULL;
}

static void TEST_GL_APIENTRY mock_glGetIntegerv(unsigned int pname, int *params) {
    if (!params) {
        return;
    }
    if (pname == 0x84E0u) {
        *params = (int)(0x84C0u + g_mock_active_unit);
    } else if (pname == 0x8069u) {
        *params = (int)g_mock_bound_tex[g_mock_active_unit];
    } else if (pname == 0x8B8Du) {
        *params = (int)g_mock_cur_prog;
    } else if (pname == 0x8CA6u) {
        *params = (int)g_mock_draw_fbo;
    } else if (pname == 0x8CAAu) {
        *params = (int)g_mock_read_fbo;
    } else {
        *params = 0;
    }
}

static void TEST_GL_APIENTRY mock_glGetBooleanv(unsigned int pname, unsigned char *params) {
    (void)pname;
    if (params) {
        params[0] = 1;
        params[1] = 1;
        params[2] = 1;
        params[3] = 1;
    }
}

static void TEST_GL_APIENTRY mock_glGetFloatv(unsigned int pname, float *params) {
    if (pname == 0x84FFu && params) {
        *params = 16.0f;
    }
}

static unsigned char TEST_GL_APIENTRY mock_glIsEnabled(unsigned int cap) {
    return cap == 0x0B71u ? g_mock_depth_test : 0;
}

static void TEST_GL_APIENTRY mock_glEnable(unsigned int cap) {
    g_mock_enable_calls++;
    if (cap == 0x0B71u) {
        g_mock_depth_test = 1;
    }
}

static void TEST_GL_APIENTRY mock_glDisable(unsigned int cap) {
    if (cap == 0x0B71u) {
        g_mock_depth_test = 0;
    }
}

static void TEST_GL_APIENTRY mock_glActiveTexture(unsigned int tex) {
    if (tex >= 0x84C0u && tex < 0x84C0u + 32u) {
        g_mock_active_unit = tex - 0x84C0u;
    }
}

static void TEST_GL_APIENTRY mock_glBindTexture(unsigned int target, unsigned int tex) {
    (void)target;
    g_mock_bound_tex[g_mock_active_unit] = tex;
}

static void TEST_GL_APIENTRY mock_glGenTextures(int n, unsigned int *textures) {
    for (int i = 0; i < n; ++i) {
        textures[i] = g_mock_next_tex++;
    }
}

static void TEST_GL_APIENTRY mock_glDeleteTextures(int n, const unsigned int *textures) {
    (void)n;
    (void)textures;
}

static void TEST_GL_APIENTRY mock_glTexParameteri(unsigned int t, unsigned int p, int v) {
    (void)t;
    (void)p;
    (void)v;
}

static void TEST_GL_APIENTRY mock_glTexParameterf(unsigned int t, unsigned int p, float v) {
    (void)t;
    (void)p;
    (void)v;
}

static void TEST_GL_APIENTRY mock_glTexImage2D(unsigned int t, int lvl, int ifmt, int w, int h,
                                               int border, unsigned int fmt, unsigned int type,
                                               const void *px) {
    (void)t;
    (void)lvl;
    (void)ifmt;
    (void)w;
    (void)h;
    (void)border;
    (void)fmt;
    (void)type;
    (void)px;
    g_mock_tex2d_calls++;
}

static void TEST_GL_APIENTRY mock_glCompressedTexImage2D(unsigned int t, int lvl, unsigned int fmt,
                                                         int w, int h, int border, int sz,
                                                         const void *data) {
    (void)t;
    (void)lvl;
    (void)fmt;
    (void)w;
    (void)h;
    (void)border;
    (void)sz;
    (void)data;
    g_mock_comp_tex2d_calls++;
}

static void TEST_GL_APIENTRY mock_glGenerateMipmap(unsigned int target) {
    (void)target;
}

static void TEST_GL_APIENTRY mock_glBindFramebuffer(unsigned int target, unsigned int fb) {
    if (target == 0x8D40u || target == 0x8CA9u) {
        g_mock_draw_fbo = fb;
    }
    if (target == 0x8D40u || target == 0x8CA8u) {
        g_mock_read_fbo = fb;
    }
}

static void TEST_GL_APIENTRY mock_glClear(unsigned int mask) {
    (void)mask;
}

static unsigned int TEST_GL_APIENTRY mock_glCreateShader(unsigned int type) {
    return type == 0x8B31u ? 1u : 2u;
}

static void TEST_GL_APIENTRY mock_glShaderSource(unsigned int shader, int count,
                                                 const char *const *str, const int *len) {
    (void)shader;
    (void)len;
    if (count > 0 && str && str[0]) {
        snprintf(g_mock_last_shader_src, sizeof(g_mock_last_shader_src), "%s", str[0]);
    }
}

static void TEST_GL_APIENTRY mock_glCompileShader(unsigned int shader) {
    (void)shader;
    if (g_mock_fail_next_compile) {
        g_mock_fail_next_compile = 0;
        g_mock_last_compile_ok = 0;
    } else {
        g_mock_last_compile_ok = 1;
    }
}

static void TEST_GL_APIENTRY mock_glGetShaderiv(unsigned int shader, unsigned int pname, int *out) {
    (void)shader;
    if (pname == 0x8B81u && out) {
        *out = g_mock_last_compile_ok;
    }
}

static void TEST_GL_APIENTRY mock_glGetShaderInfoLog(unsigned int s, int cap, int *len, char *out) {
    (void)s;
    (void)len;
    snprintf(out, (size_t)cap, "mock compile error");
}

static void TEST_GL_APIENTRY mock_glDeleteShader(unsigned int s) {
    (void)s;
}

static unsigned int TEST_GL_APIENTRY mock_glCreateProgram(void) {
    return 10u;
}

static void TEST_GL_APIENTRY mock_glAttachShader(unsigned int p, unsigned int s) {
    (void)p;
    (void)s;
}

static void TEST_GL_APIENTRY mock_glLinkProgram(unsigned int p) {
    (void)p;
}

static void TEST_GL_APIENTRY mock_glGetProgramiv(unsigned int p, unsigned int pname, int *out) {
    (void)p;
    if (pname == 0x8B82u && out) {
        *out = 1;
    }
}

static void TEST_GL_APIENTRY mock_glDeleteProgram(unsigned int p) {
    (void)p;
}

static void TEST_GL_APIENTRY mock_glUseProgram(unsigned int p) {
    g_mock_cur_prog = p;
}

static int TEST_GL_APIENTRY mock_glGetUniformLocation(unsigned int p, const char *name) {
    (void)p;
    if (!strcmp(name, "uNormalMap")) {
        return 0;
    }
    if (!strcmp(name, "uSpecMap")) {
        return 1;
    }
    if (!strcmp(name, "uHasNormal")) {
        return 2;
    }
    if (!strcmp(name, "uHasSpec")) {
        return 3;
    }
    if (!strcmp(name, "uSkinMode")) {
        return 4;
    }
    return -1;
}

static void TEST_GL_APIENTRY mock_glUniform1i(int loc, int val) {
    if (loc >= 0 && loc < 8) {
        g_mock_uniform_vals[loc] = val;
    }
}

static void TEST_GL_APIENTRY mock_glDrawElements(unsigned int mode, int count, unsigned int type,
                                                 const void *idx) {
    (void)mode;
    (void)count;
    (void)type;
    (void)idx;
    g_mock_draw_calls++;
}

static void *test_resolve_real_gl(const char *symbol) {
    struct {
        const char *name;
        void *fn;
    } map[] = {
        {"glGetString", (void *)(uintptr_t)&mock_glGetString},
        {"glGetIntegerv", (void *)(uintptr_t)&mock_glGetIntegerv},
        {"glGetBooleanv", (void *)(uintptr_t)&mock_glGetBooleanv},
        {"glGetFloatv", (void *)(uintptr_t)&mock_glGetFloatv},
        {"glIsEnabled", (void *)(uintptr_t)&mock_glIsEnabled},
        {"glEnable", (void *)(uintptr_t)&mock_glEnable},
        {"glDisable", (void *)(uintptr_t)&mock_glDisable},
        {"glActiveTexture", (void *)(uintptr_t)&mock_glActiveTexture},
        {"glBindTexture", (void *)(uintptr_t)&mock_glBindTexture},
        {"glGenTextures", (void *)(uintptr_t)&mock_glGenTextures},
        {"glDeleteTextures", (void *)(uintptr_t)&mock_glDeleteTextures},
        {"glTexParameteri", (void *)(uintptr_t)&mock_glTexParameteri},
        {"glTexParameterf", (void *)(uintptr_t)&mock_glTexParameterf},
        {"glTexImage2D", (void *)(uintptr_t)&mock_glTexImage2D},
        {"glCompressedTexImage2D", (void *)(uintptr_t)&mock_glCompressedTexImage2D},
        {"glGenerateMipmap", (void *)(uintptr_t)&mock_glGenerateMipmap},
        {"glBindFramebuffer", (void *)(uintptr_t)&mock_glBindFramebuffer},
        {"glClear", (void *)(uintptr_t)&mock_glClear},
        {"glCreateShader", (void *)(uintptr_t)&mock_glCreateShader},
        {"glShaderSource", (void *)(uintptr_t)&mock_glShaderSource},
        {"glCompileShader", (void *)(uintptr_t)&mock_glCompileShader},
        {"glGetShaderiv", (void *)(uintptr_t)&mock_glGetShaderiv},
        {"glGetShaderInfoLog", (void *)(uintptr_t)&mock_glGetShaderInfoLog},
        {"glDeleteShader", (void *)(uintptr_t)&mock_glDeleteShader},
        {"glCreateProgram", (void *)(uintptr_t)&mock_glCreateProgram},
        {"glAttachShader", (void *)(uintptr_t)&mock_glAttachShader},
        {"glLinkProgram", (void *)(uintptr_t)&mock_glLinkProgram},
        {"glGetProgramiv", (void *)(uintptr_t)&mock_glGetProgramiv},
        {"glDeleteProgram", (void *)(uintptr_t)&mock_glDeleteProgram},
        {"glUseProgram", (void *)(uintptr_t)&mock_glUseProgram},
        {"glGetUniformLocation", (void *)(uintptr_t)&mock_glGetUniformLocation},
        {"glUniform1i", (void *)(uintptr_t)&mock_glUniform1i},
        {"glDrawElements", (void *)(uintptr_t)&mock_glDrawElements},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
        if (strcmp(symbol, map[i].name) == 0) {
            return map[i].fn;
        }
    }
    return NULL;
}

static uint64_t expected_fnv1a64(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static void test_opt_in_and_fallback(void) {
    unsetenv("BOZ_EXPERIMENTAL_GRAPHICS");
    assert(gfx_driver_init(g_root));
    assert(!gfx_driver_is_active());
    assert(gfx_driver_lookup_gl("glClear") == NULL);
    gfx_driver_on_frame_end();
    gfx_driver_shutdown();

    setenv("BOZ_EXPERIMENTAL_GRAPHICS", "0", 1);
    assert(gfx_driver_init(g_root));
    assert(!gfx_driver_is_active());
    assert(gfx_driver_lookup_gl("glClear") == NULL);

    /* When BOZ_EXPERIMENTAL_GRAPHICS=1: activates if sibling library is present, or safely
     * stays inactive with fallback if unavailable. Either way gfx_driver_init() returns true. */
    setenv("BOZ_EXPERIMENTAL_GRAPHICS", "1", 1);
    assert(gfx_driver_init(g_root));
    gfx_driver_shutdown();
    assert(!gfx_driver_is_active());
    unsetenv("BOZ_EXPERIMENTAL_GRAPHICS");
}

static void test_data_contract_priority(void) {
    write_text_file("mods/low/mod.toml", "id = \"low\"\nname = \"Low\"\n");
    write_text_file("mods/low/textures_hd/1111111111111111.png", "low");
    write_text_file("mods/high/mod.toml", "id = \"high\"\nname = \"High\"\n");
    write_text_file("mods/high/assets/textures_hd/1111111111111111.png", "high");
    write_text_file("mods/off/mod.toml", "id = \"off\"\nname = \"Off\"\n");
    write_text_file("mods/off/textures_hd/1111111111111111.png", "off");
    write_text_file("textures_hd/2222222222222222_n.png", "root_n");
    write_text_file("client.ini", "[mods]\norder = low, high\ndisabled = off\n");

    unsetenv("BOZ_TEX_DIR");
    client_config_load(g_root);
    mods_init(g_root);

    char out[1200];
    assert(gfx_driver_find_texture_file(g_root, "1111111111111111.png", out, sizeof(out)));
    assert(strstr(out, "mods/high/assets/textures_hd/1111111111111111.png") != NULL);

    assert(gfx_driver_find_texture_file(g_root, "2222222222222222_n.png", out, sizeof(out)));
    assert(strstr(out, "textures_hd/2222222222222222_n.png") != NULL);

    assert(!gfx_driver_find_texture_file(g_root, "../client.ini", out, sizeof(out)));
    assert(!gfx_driver_find_texture_file(g_root, "missing.png", out, sizeof(out)));
}

static void *test_driver_lookup(const struct boz_gfx_driver_api *drv, const char *name) {
    void *fn = drv->lookup_gl(name);
    return fn ? fn : test_resolve_real_gl(name);
}

#if defined(_WIN32)
#define TEST_GLSHIM_NAME "boz_glshim.dll"
#else
#define TEST_GLSHIM_NAME "libboz_glshim.so"
#endif

static void *open_test_glshim(void) {
    const char *env_path = getenv("BOZ_TEST_GLSHIM_PATH");
    if (env_path && env_path[0]) {
        void *lib = plat_lib_open(env_path);
        if (lib) {
            return lib;
        }
    }
#ifdef BOZ_TEST_GLSHIM_PATH
    if (BOZ_TEST_GLSHIM_PATH[0]) {
        void *lib = plat_lib_open(BOZ_TEST_GLSHIM_PATH);
        if (lib) {
            return lib;
        }
    }
#endif
    char self_path[1024];
    if (plat_lib_path((const void *)(uintptr_t)&open_test_glshim, self_path, sizeof(self_path))) {
        char *sep = strrchr(self_path, '/');
        char *back = strrchr(self_path, '\\');
        if (back && (!sep || back > sep)) {
            sep = back;
        }
        if (sep) {
            char sibling[1200];
            int n = snprintf(sibling, sizeof(sibling), "%.*s/%s", (int)(sep - self_path),
                             self_path, TEST_GLSHIM_NAME);
            if (n > 0 && (size_t)n < sizeof(sibling)) {
                void *lib = plat_lib_open(sibling);
                if (lib) {
                    return lib;
                }
            }
        }
    }
    return plat_lib_open(TEST_GLSHIM_NAME);
}

static void test_glshim_plugin(void) {
    void *lib = open_test_glshim();
    assert(lib);
    boz_gfx_driver_create_fn create =
        (boz_gfx_driver_create_fn)plat_lib_symbol(lib, BOZ_GFX_DRIVER_ENTRY_NAME);
    assert(create);

    struct boz_gfx_host_api host = {
        .abi_version = BOZ_GFX_DRIVER_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(host),
        .gfx_tier = "auto",
        .resolve_real_gl = test_resolve_real_gl,
        .log_msg = mock_log_msg,
        .find_texture_file = mock_find_texture_file,
        .get_drawable_size = egl_backend_drawable_size,
    };
    struct boz_gfx_driver_api drv;
    memset(&drv, 0, sizeof(drv));
    assert(create(&host, &drv));
    assert(drv.abi_version == BOZ_GFX_DRIVER_ABI_VERSION);
    assert(drv.lookup_gl && drv.on_frame_end && drv.shutdown);

    /* Resolve functions through the contract (pass-through symbols resolve via real GL). */
    void (TEST_GL_APIENTRY *p_active_tex)(unsigned int) = test_driver_lookup(&drv, "glActiveTexture");
    void (TEST_GL_APIENTRY *p_bind_tex)(unsigned int, unsigned int) = test_driver_lookup(&drv, "glBindTexture");
    void (TEST_GL_APIENTRY *p_tex_2d)(unsigned int, int, int, int, int, int, unsigned int,
                                      unsigned int, const void *) = test_driver_lookup(&drv, "glTexImage2D");
    void (TEST_GL_APIENTRY *p_comp_2d)(unsigned int, int, unsigned int, int, int, int, int,
                                       const void *) = test_driver_lookup(&drv, "glCompressedTexImage2D");
    void (TEST_GL_APIENTRY *p_enable)(unsigned int) = test_driver_lookup(&drv, "glEnable");
    void (TEST_GL_APIENTRY *p_clear)(unsigned int) = test_driver_lookup(&drv, "glClear");
    unsigned int (TEST_GL_APIENTRY *p_create_sh)(unsigned int) = test_driver_lookup(&drv, "glCreateShader");
    void (TEST_GL_APIENTRY *p_sh_src)(unsigned int, int, const char *const *, const int *) =
        test_driver_lookup(&drv, "glShaderSource");
    void (TEST_GL_APIENTRY *p_comp_sh)(unsigned int) = test_driver_lookup(&drv, "glCompileShader");
    unsigned int (TEST_GL_APIENTRY *p_create_prog)(void) = test_driver_lookup(&drv, "glCreateProgram");
    void (TEST_GL_APIENTRY *p_attach_sh)(unsigned int, unsigned int) = test_driver_lookup(&drv, "glAttachShader");
    void (TEST_GL_APIENTRY *p_link_prog)(unsigned int) = test_driver_lookup(&drv, "glLinkProgram");
    void (TEST_GL_APIENTRY *p_use_prog)(unsigned int) = test_driver_lookup(&drv, "glUseProgram");
    void (TEST_GL_APIENTRY *p_draw_elems)(unsigned int, int, unsigned int, const void *) =
        test_driver_lookup(&drv, "glDrawElements");
    assert(p_active_tex && p_bind_tex && p_tex_2d && p_comp_2d && p_enable && p_clear &&
           p_create_sh && p_sh_src && p_comp_sh && p_create_prog && p_attach_sh && p_link_prog &&
           p_use_prog && p_draw_elems);

    /* State cache deduplicates repeated glEnable(GL_DEPTH_TEST). */
    g_mock_enable_calls = 0;
    p_enable(0x0B71u);
    p_enable(0x0B71u);
    assert(g_mock_enable_calls == 1);

    /* Simulate raw external driver flip + on_frame_end() resync. */
    mock_glDisable(0x0B71u);
    drv.on_frame_end();
    p_enable(0x0B71u);
    assert(g_mock_enable_calls == 2);

    /* Upload texture #1 without any companion maps -> uSkinMode must stay 0 (graceful fallback). */
    uint8_t plain_pixels[8 * 8 * 4];
    memset(plain_pixels, 0x33, sizeof(plain_pixels));
    p_active_tex(0x84C0u);
    p_bind_tex(0x0DE1u, 11u);
    p_tex_2d(0x0DE1u, 0, 0x1908, 8, 8, 0, 0x1908u, 0x1401u, plain_pixels);
    assert(g_mock_tex2d_calls == 1);

    /* Upload texture #2 (compressed ETC1) WITH a companion normal map matching its FNV-1a hash. */
    uint8_t etc_data[16 * 8];
    for (size_t i = 0; i < sizeof(etc_data); ++i) {
        etc_data[i] = (uint8_t)(i + 1u);
    }
    uint64_t etc_hash = expected_fnv1a64(etc_data, sizeof(etc_data));
    char rel_n[128];
    snprintf(rel_n, sizeof(rel_n), "textures_hd/%016llx_n.png", (unsigned long long)etc_hash);
    write_1x1_png(rel_n);

    p_active_tex(0x84C0u);
    p_bind_tex(0x0DE1u, 12u);
    p_comp_2d(0x0DE1u, 0, 0x8D64u, 16, 16, 0, (int)sizeof(etc_data), etc_data);
    assert(g_mock_comp_tex2d_calls == 1);
    assert(strstr(g_mock_logs, "Loaded normal map") != NULL);

    /* Compile & link injected viewmodel shader; verify GPU tier log (Adreno 740 -> HIGH). */
    const char *vm_vs = "//ReplaceGXShaderVertex\n#define SKINWEIGHT_STREAM 1\n"
                        "#define NORM_STREAM 1\n#define LIGHT_DIFFUSE 1\nvoid main() {}\n";
    const char *vm_fs = "//ReplaceGXShaderFragment\n#define FRAGMENT 1\n"
                        "#define SKINWEIGHT_STREAM 1\n#define NORM_STREAM 1\n"
                        "#define LIGHT_DIFFUSE 1\nvoid main() {}\n";
    unsigned int vs = p_create_sh(0x8B31u);
    unsigned int fs = p_create_sh(0x8B30u);
    p_sh_src(vs, 1, &vm_vs, NULL);
    p_comp_sh(vs);
    p_sh_src(fs, 1, &vm_fs, NULL);
    p_comp_sh(fs);
    assert(strstr(g_mock_last_shader_src, "uNormalMap") != NULL);
    assert(strstr(g_mock_logs, "GPU tier: HIGH") != NULL);

    unsigned int prog = p_create_prog();
    p_attach_sh(prog, vs);
    p_attach_sh(prog, fs);
    p_link_prog(prog);
    p_use_prog(prog);

    /* Simulate world pass -> depth clear -> viewmodel pass. */
    p_clear(0x4100u);
    p_bind_tex(0x0DE1u, 11u);
    /* Before depth clear (world pass), viewmodel shader stays at uSkinMode = 0. */
    p_draw_elems(4u, 12, 0x1403u, NULL);
    assert(g_mock_uniform_vals[2] == 0 && g_mock_uniform_vals[4] == 0);
    for (int i = 0; i < 9; ++i) {
        p_draw_elems(4u, 12, 0x1403u, NULL);
    }
    p_clear(0x0100u); /* triggers in_viewmodel_pass = 1 */

    /* Draw with texture #11 (no companion maps): procedural PBR fallback activates (uSkinMode = 1, uHasNormal = 0). */
    p_bind_tex(0x0DE1u, 11u);
    p_draw_elems(4u, 12, 0x1403u, NULL);
    assert(g_mock_uniform_vals[2] == 0 && g_mock_uniform_vals[4] == 1);

    /* Draw with texture #12 (has _n.png): uHasNormal = 1, uSkinMode = 1, zero per-frame hashing. */
    int calls_before_draws = g_mock_find_tex_calls;
    p_bind_tex(0x0DE1u, 12u);
    p_draw_elems(4u, 12, 0x1403u, NULL);
    p_draw_elems(4u, 12, 0x1403u, NULL);
    assert(g_mock_uniform_vals[2] == 1 && g_mock_uniform_vals[4] == 1);
    assert(g_mock_find_tex_calls == calls_before_draws);

    /* Compile & link injected world lightmapped shader; verify companion normal map binds on draw. */
    const char *wlm_vs = "//ReplaceGXShaderVertex\n#define UV0_STREAM 1\n"
                         "#define UV1_STREAM 1\nvoid main() {}\n";
    const char *wlm_fs = "//ReplaceGXShaderFragment\n#define FRAGMENT 1\n#define TEX0 1\n"
                         "#define TEX1 1\n#define UV0_STREAM 1\n#define UV1_STREAM 1\nvoid main() {}\n";
    unsigned int wvs = p_create_sh(0x8B31u);
    unsigned int wfs = p_create_sh(0x8B30u);
    p_sh_src(wvs, 1, &wlm_vs, NULL);
    p_comp_sh(wvs);
    p_sh_src(wfs, 1, &wlm_fs, NULL);
    p_comp_sh(wfs);
    assert(strstr(g_mock_last_shader_src, "uNormalMap") != NULL);
    unsigned int wprog = p_create_prog();
    p_attach_sh(wprog, wvs);
    p_attach_sh(wprog, wfs);
    p_link_prog(wprog);
    p_use_prog(wprog);
    p_bind_tex(0x0DE1u, 12u);
    p_draw_elems(4u, 12, 0x1403u, NULL);
    assert(g_mock_uniform_vals[2] == 1);
    assert(strstr(g_mock_logs, "World PBR draw active") != NULL);

    /* Graceful fallback on shader compile failure: reverts to stock source cleanly. */
    g_mock_fail_next_compile = 1;
    unsigned int fs_fail = p_create_sh(0x8B30u);
    p_sh_src(fs_fail, 1, &vm_fs, NULL);
    p_comp_sh(fs_fail);
    assert(strstr(g_mock_last_shader_src, "//ReplaceGXShaderFragment") != NULL);
    assert(strstr(g_mock_last_shader_src, "uNormalMap") == NULL);

    drv.shutdown();

    /* Re-create on a PERF-tier GPU (Mali-G57) and verify auto-tiering switches to PERF. */
    g_mock_vendor = "ARM";
    g_mock_renderer = "Mali-G57";
    g_mock_logs[0] = '\0';
    memset(&drv, 0, sizeof(drv));
    assert(create(&host, &drv));
    unsigned int fs_perf = p_create_sh(0x8B30u);
    p_sh_src(fs_perf, 1, &vm_fs, NULL);
    assert(strstr(g_mock_logs, "GPU tier: PERF") != NULL);
    assert(strstr(g_mock_last_shader_src, "BOZ_PERF_TIER 1") != NULL);
    drv.shutdown();
    plat_lib_close(lib);
}

int main(void) {
    assert(test_temp_dir(g_root, sizeof(g_root), "gfx_driver_test"));
    test_opt_in_and_fallback();
    test_data_contract_priority();
    test_glshim_plugin();
    test_remove_tree(g_root);
    puts("ok gfx_driver");
    return 0;
}
