#include "test_mode.h"
#include "gfx_driver.h"
#include "s3e_host_internal.h"
#include "platform/platform.h"

#include "arm_emu.h"
#include "host_signatures.h"
#include "mod_runtime.h"

/* GL functions with float arguments. The game passes every argument as a 32-bit word (softfp:
 * a float's bits in a core register), so these take words and give the driver real floats: on
 * 64-bit hosts the driver expects them in floating-point registers. */
static inline GLfloat gl_word_float(uint32_t word) {
    GLfloat value;
    memcpy(&value, &word, sizeof(value));
    return value;
}
#define GL_ARG(type, word) _Generic((type)0, GLfloat: gl_word_float(word), default: (type)(word))

#define GL_WRAP_FLOAT1(name, t1)                                                                   \
    static S3E_SOFTFP void host_##name(uint32_t a) {                                               \
        void (GL_APIENTRY *real)(t1) = lookup_gl(#name);                                           \
        if (real)                                                                                  \
            real(GL_ARG(t1, a));                                                                   \
    }
#define GL_WRAP_FLOAT2(name, t1, t2)                                                               \
    static S3E_SOFTFP void host_##name(uint32_t a, uint32_t b) {                                   \
        void (GL_APIENTRY *real)(t1, t2) = lookup_gl(#name);                                       \
        if (real)                                                                                  \
            real(GL_ARG(t1, a), GL_ARG(t2, b));                                                    \
    }
#define GL_WRAP_FLOAT3(name, t1, t2, t3)                                                           \
    static S3E_SOFTFP void host_##name(uint32_t a, uint32_t b, uint32_t c) {                       \
        void (GL_APIENTRY *real)(t1, t2, t3) = lookup_gl(#name);                                   \
        if (real)                                                                                  \
            real(GL_ARG(t1, a), GL_ARG(t2, b), GL_ARG(t3, c));                                     \
    }
#define GL_WRAP_FLOAT4(name, t1, t2, t3, t4)                                                       \
    static S3E_SOFTFP void host_##name(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {           \
        void (GL_APIENTRY *real)(t1, t2, t3, t4) = lookup_gl(#name);                               \
        if (real)                                                                                  \
            real(GL_ARG(t1, a), GL_ARG(t2, b), GL_ARG(t3, c), GL_ARG(t4, d));                      \
    }
#define GL_WRAP_FLOAT5(name, t1, t2, t3, t4, t5)                                                     \
    static S3E_SOFTFP void host_##name(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) { \
        void (GL_APIENTRY *real)(t1, t2, t3, t4, t5) = lookup_gl(#name);                             \
        if (real)                                                                                    \
            real(GL_ARG(t1, a), GL_ARG(t2, b), GL_ARG(t3, c), GL_ARG(t4, d), GL_ARG(t5, e));         \
    }
#define GL_WRAP_FLOAT6(name, t1, t2, t3, t4, t5, t6)                                                             \
    static S3E_SOFTFP void host_##name(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f) { \
        void (GL_APIENTRY *real)(t1, t2, t3, t4, t5, t6) = lookup_gl(#name);                                     \
        if (real)                                                                                                \
            real(GL_ARG(t1, a), GL_ARG(t2, b), GL_ARG(t3, c), GL_ARG(t4, d), GL_ARG(t5, e), GL_ARG(t6, f));      \
    }
#define GL_WRAP_FLOAT1_ALIAS(name, fallback, t1)                                                   \
    static S3E_SOFTFP void host_##name(uint32_t a) {                                               \
        void (GL_APIENTRY *real)(t1) = lookup_gl(#name);                                           \
        if (!real)                                                                                 \
            real = lookup_gl(#fallback);                                                           \
        if (real)                                                                                  \
            real(GL_ARG(t1, a));                                                                   \
    }
#define GL_WRAP_FLOAT2_ALIAS(name, fallback, t1, t2)                                               \
    static S3E_SOFTFP void host_##name(uint32_t a, uint32_t b) {                                   \
        void (GL_APIENTRY *real)(t1, t2) = lookup_gl(#name);                                       \
        if (!real)                                                                                 \
            real = lookup_gl(#fallback);                                                           \
        if (real)                                                                                  \
            real(GL_ARG(t1, a), GL_ARG(t2, b));                                                    \
    }
#define GL_WRAP_FLOAT6_ALIAS(name, fallback, t1, t2, t3, t4, t5, t6)                                             \
    static S3E_SOFTFP void host_##name(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f) { \
        void (GL_APIENTRY *real)(t1, t2, t3, t4, t5, t6) = lookup_gl(#name);                                     \
        if (!real)                                                                                               \
            real = lookup_gl(#fallback);                                                                         \
        if (real)                                                                                                \
            real(GL_ARG(t1, a), GL_ARG(t2, b), GL_ARG(t3, c), GL_ARG(t4, d), GL_ARG(t5, e), GL_ARG(t6, f));      \
    }

enum {
    FRAME_INTERVAL_US = 16667,
    REFERENCE_SURFACE_WIDTH = 640,
    REFERENCE_SURFACE_HEIGHT = 480,
    GL_VIEWPORT_VALUE = 0x0ba2,
    GL_COLOR_WRITEMASK_VALUE = 0x0c23,
    GL_FRAMEBUFFER_VALUE = 0x8d40,
};

static GLuint g_bound_framebuffer;

enum {
    GL_READ_FRAMEBUFFER_VALUE = 0x8ca8,
    GL_DRAW_FRAMEBUFFER_VALUE = 0x8ca9,
    GL_FRAMEBUFFER_BINDING_VALUE = 0x8ca6,
    GL_RENDERBUFFER_VALUE = 0x8d41,
    GL_RGBA8_VALUE = 0x8058,
    GL_DEPTH24_STENCIL8_VALUE = 0x88f0,
    GL_COLOR_ATTACHMENT0_VALUE = 0x8ce0,
    GL_DEPTH_ATTACHMENT_VALUE = 0x8d00,
    GL_STENCIL_ATTACHMENT_VALUE = 0x8d20,
    GL_FRAMEBUFFER_COMPLETE_VALUE = 0x8cd5,
    GL_LINEAR_VALUE = 0x2601,
    GL_SCISSOR_TEST_ENUM = 0x0c11,
    GL_COLOR_CLEAR_VALUE_ENUM = 0x0c22,
    GL_COLOR_WRITEMASK_ENUM = 0x0c23,
};

static GLuint g_scale_fbo;
static int g_scale_state;

static void raw_bind_framebuffer(GLenum target, GLuint framebuffer) {
    void (GL_APIENTRY *real)(GLenum, GLuint) = lookup_gl("glBindFramebuffer");
    if (!real) {
        real = lookup_gl("glBindFramebufferOES");
    }
    if (real) {
        real(target, framebuffer);
    }
}

static int scale_ready(void) {
    if (g_scale_state) {
        return g_scale_state > 0;
    }
    g_scale_state = -1;
    if (getenv("BOZ_NO_SCALE")) {
        return 0;
    }
    void (GL_APIENTRY *gen_fb)(GLsizei, GLuint *) = lookup_gl("glGenFramebuffers");
    void (GL_APIENTRY *gen_rb)(GLsizei, GLuint *) = lookup_gl("glGenRenderbuffers");
    void (GL_APIENTRY *bind_rb)(GLenum, GLuint) = lookup_gl("glBindRenderbuffer");
    void (GL_APIENTRY *storage)(GLenum, GLenum, GLsizei, GLsizei) = lookup_gl("glRenderbufferStorage");
    void (GL_APIENTRY *attach)(GLenum, GLenum, GLenum, GLuint) = lookup_gl("glFramebufferRenderbuffer");
    GLenum (GL_APIENTRY *status)(GLenum) = lookup_gl("glCheckFramebufferStatus");
    if (!gen_fb || !gen_rb || !bind_rb || !storage || !attach || !status ||
        !lookup_gl("glBlitFramebuffer")) {
        fprintf(stderr, "[gl] window scaling unavailable: missing framebuffer functions\n");
        return 0;
    }
    GLuint buffers[2];
    gen_rb(2, buffers);
    gen_fb(1, &g_scale_fbo);
    raw_bind_framebuffer(GL_FRAMEBUFFER_VALUE, g_scale_fbo);
    bind_rb(GL_RENDERBUFFER_VALUE, buffers[0]);
    storage(GL_RENDERBUFFER_VALUE, GL_RGBA8_VALUE, g_surface.width, g_surface.height);
    attach(GL_FRAMEBUFFER_VALUE, GL_COLOR_ATTACHMENT0_VALUE, GL_RENDERBUFFER_VALUE, buffers[0]);
    bind_rb(GL_RENDERBUFFER_VALUE, buffers[1]);
    storage(GL_RENDERBUFFER_VALUE, GL_DEPTH24_STENCIL8_VALUE, g_surface.width, g_surface.height);
    attach(GL_FRAMEBUFFER_VALUE, GL_DEPTH_ATTACHMENT_VALUE, GL_RENDERBUFFER_VALUE, buffers[1]);
    attach(GL_FRAMEBUFFER_VALUE, GL_STENCIL_ATTACHMENT_VALUE, GL_RENDERBUFFER_VALUE, buffers[1]);
    if (status(GL_FRAMEBUFFER_VALUE) != GL_FRAMEBUFFER_COMPLETE_VALUE) {
        fprintf(stderr, "[gl] window scaling unavailable: framebuffer incomplete\n");
        raw_bind_framebuffer(GL_FRAMEBUFFER_VALUE, 0);
        return 0;
    }
    g_scale_state = 1;
    fprintf(stderr, "[gl] rendering at %ux%u and scaling to the window\n", g_surface.width,
            g_surface.height);
    return 1;
}

static int surface_offsets_apply(void) {
    return !g_bound_framebuffer && g_scale_state <= 0;
}

static void driver_bind_framebuffer(GLuint framebuffer) {
    if (!framebuffer && scale_ready()) {
        framebuffer = g_scale_fbo;
    }
    raw_bind_framebuffer(GL_FRAMEBUFFER_VALUE, framebuffer);
}

void present_rect(int32_t width, int32_t height, int32_t *rect) {
    int32_t w = width;
    int32_t h = (int32_t)((int64_t)width * g_surface.height / g_surface.width);
    if (h > height || getenv("BOZ_STRETCH")) {
        h = height;
        w = getenv("BOZ_STRETCH") ? width : (int32_t)((int64_t)height * g_surface.width / g_surface.height);
    }
    rect[0] = (width - w) / 2;
    rect[1] = (height - h) / 2;
    rect[2] = w;
    rect[3] = h;
}

static void scale_present(void) {
    int width = 0, height = 0;
    if (g_scale_state <= 0 || !egl_backend_drawable_size(&width, &height)) {
        return;
    }
    void (GL_APIENTRY *blit)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) =
        lookup_gl("glBlitFramebuffer");
    void (GL_APIENTRY *get_b)(GLenum, GLboolean *) = lookup_gl("glGetBooleanv");
    void (GL_APIENTRY *get_f)(GLenum, GLfloat *) = lookup_gl("glGetFloatv");
    GLboolean (GL_APIENTRY *is_enabled)(GLenum) = lookup_gl("glIsEnabled");
    void (GL_APIENTRY *enable)(GLenum) = lookup_gl("glEnable");
    void (GL_APIENTRY *disable)(GLenum) = lookup_gl("glDisable");
    void (GL_APIENTRY *clear_color)(GLfloat, GLfloat, GLfloat, GLfloat) = lookup_gl("glClearColor");
    void (GL_APIENTRY *color_mask)(GLboolean, GLboolean, GLboolean, GLboolean) = lookup_gl("glColorMask");
    void (GL_APIENTRY *clear)(GLbitfield) = lookup_gl("glClear");
    if (!blit || !get_b || !get_f || !is_enabled || !enable || !disable || !clear_color ||
        !color_mask || !clear) {
        return;
    }
    GLboolean scissor = is_enabled(GL_SCISSOR_TEST_ENUM);
    GLfloat saved_clear[4];
    GLboolean saved_mask[4];
    get_f(GL_COLOR_CLEAR_VALUE_ENUM, saved_clear);
    get_b(GL_COLOR_WRITEMASK_ENUM, saved_mask);

    int32_t rect[4];
    present_rect(width, height, rect);
    raw_bind_framebuffer(GL_READ_FRAMEBUFFER_VALUE, g_scale_fbo);
    raw_bind_framebuffer(GL_DRAW_FRAMEBUFFER_VALUE, 0);
    disable(GL_SCISSOR_TEST_ENUM);
    color_mask(1, 1, 1, 1);
    clear_color(0, 0, 0, 1);
    clear(GL_COLOR_BUFFER_BIT_VALUE);
    blit(0, 0, g_surface.width, g_surface.height, rect[0], rect[1], rect[0] + rect[2],
         rect[1] + rect[3], GL_COLOR_BUFFER_BIT_VALUE, GL_LINEAR_VALUE);

    clear_color(saved_clear[0], saved_clear[1], saved_clear[2], saved_clear[3]);
    color_mask(saved_mask[0], saved_mask[1], saved_mask[2], saved_mask[3]);
    if (scissor) {
        enable(GL_SCISSOR_TEST_ENUM);
    }
}

static void scale_restore_binding(void) {
    if (g_scale_state > 0) {
        driver_bind_framebuffer(g_bound_framebuffer);
    }
}

static void sleep_until_us(uint64_t target_us) {
    for (;;) {
        uint64_t now = monotonic_us();
        if (now >= target_us) {
            return;
        }
        plat_sleep_us(target_us - now);
    }
}

/* BOZ_TRACE_STATUS: frame rate and worst frame time every two seconds. */
static void report_frame_stats(uint64_t now) {
    static int enabled = -1;
    static uint64_t window_start_us;
    static uint64_t last_frame_us;
    static uint64_t worst_frame_us;
    static uint32_t frames;
    if (enabled < 0) {
        enabled = getenv("BOZ_TRACE_STATUS") != NULL;
    }
    if (!enabled) {
        return;
    }
    if (last_frame_us && now - last_frame_us > worst_frame_us) {
        worst_frame_us = now - last_frame_us;
    }
    last_frame_us = now;
    ++frames;
    if (!window_start_us) {
        window_start_us = now;
    } else if (now - window_start_us >= 2000000u) {
        int vsync = 0;
        uint64_t interval = egl_backend_frame_interval_us(&vsync);
        fprintf(stderr, "[frames] %.1f fps, worst %.1f ms, display %.1f Hz, vsync %s\n",
                frames * 1e6 / (double)(now - window_start_us), worst_frame_us / 1000.0,
                interval ? 1e6 / (double)interval : 0.0, vsync ? "on" : "off");
        window_start_us = now;
        worst_frame_us = 0;
        frames = 0;
    }
}

/* BOZ_PERF_STATS ([performance] stats): every two seconds, frame times (average, 99th
 * percentile, worst) and per-frame emulator counters: host calls and hook calls with the time
 * spent in them, and full JIT cache flushes. scripts/bench.sh reads these lines. */
enum { PERF_WINDOW_FRAMES = 4096 };

static int compare_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static void report_perf_stats(uint64_t now) {
    static int enabled = -1;
    static uint64_t start_us, window_start_us, last_frame_us;
    static uint32_t frame_us[PERF_WINDOW_FRAMES];
    static uint32_t frames;
    static struct arm_emu_perf last;
    if (enabled < 0) {
        enabled = getenv("BOZ_PERF_STATS") != NULL;
        start_us = now;
        const unsigned char *(GL_APIENTRY *get_string)(unsigned int) =
            enabled ? lookup_gl("glGetString") : NULL;
        if (get_string) {
            const unsigned char *renderer = get_string(0x1F01 /* GL_RENDERER */);
            fprintf(stderr, "[perf] renderer %s\n", renderer ? (const char *)renderer : "?");
        }
    }
    if (!enabled) {
        return;
    }
    if (last_frame_us && frames < PERF_WINDOW_FRAMES) {
        frame_us[frames++] = (uint32_t)(now - last_frame_us);
    }
    last_frame_us = now;
    if (!window_start_us) {
        window_start_us = now;
        arm_emu_perf_read(&last);
        return;
    }
    if (now - window_start_us < 2000000u || !frames) {
        return;
    }
    struct arm_emu_perf perf;
    arm_emu_perf_read(&perf);
    uint64_t total = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        total += frame_us[i];
    }
    qsort(frame_us, frames, sizeof(frame_us[0]), compare_u32);
    double n = frames;
    fprintf(stderr,
            "[perf] t=%.0f frames %u avg %.2f ms p99 %.2f worst %.2f | host calls %.0f/frame "
            "%.2f ms/frame hooks %.0f/frame %.2f ms/frame | jit flushes %lu\n",
            (now - start_us) / 1e6, frames, total / n / 1000.0,
            frame_us[(uint32_t)((frames - 1) * 0.99)] / 1000.0, frame_us[frames - 1] / 1000.0,
            (perf.host_calls - last.host_calls) / n,
            (double)(perf.host_us - last.host_us) / n / 1000.0,
            (perf.hook_calls - last.hook_calls) / n,
            (double)(perf.hook_us - last.hook_us) / n / 1000.0,
            perf.jit_flushes - last.jit_flushes);
    last = perf;
    window_start_us = now;
    frames = 0;
}

/* With vsync the swap already waits for the display. Otherwise sleep to the display's refresh
 * rate (or BOZ_FPS; BOZ_FPS=0 means no limit). */
static void pace_frame(void) {
    static uint64_t next_frame_us;
    static int fps_limit = -2;
    uint64_t now = monotonic_us();
    report_frame_stats(now);
    report_perf_stats(now);

    if (fps_limit == -2) {
        const char *setting = getenv("BOZ_FPS");
        fps_limit = setting && setting[0] ? atoi(setting) : -1;
    }
    int vsync = 0;
    uint64_t interval = egl_backend_frame_interval_us(&vsync);
    if (fps_limit > 0) {
        interval = 1000000u / (uint64_t)fps_limit;
    } else if (fps_limit == 0 || vsync) {
        next_frame_us = 0;
        return;
    }
    if (!interval) {
        interval = FRAME_INTERVAL_US;
    }

    if (!next_frame_us || now > next_frame_us + interval * 4) {
        next_frame_us = now + interval;
    }

    sleep_until_us(next_frame_us);
    next_frame_us += interval;
}

GL_WRAP_FLOAT2(glAlphaFunc, GLenum, GLfloat)
GL_WRAP_FLOAT4(glBlendColor, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT4(glClearColor, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT1(glClearDepthf, GLfloat)
GL_WRAP_FLOAT1_ALIAS(glClearDepthfOES, glClearDepthf, GLfloat)
GL_WRAP_FLOAT4(glColor4f, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT2(glDepthRangef, GLfloat, GLfloat)
GL_WRAP_FLOAT2_ALIAS(glDepthRangefOES, glDepthRangef, GLfloat, GLfloat)
GL_WRAP_FLOAT5(glDrawTexfOES, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT2(glFogf, GLenum, GLfloat)
GL_WRAP_FLOAT6(glFrustumf, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT6_ALIAS(glFrustumfOES, glFrustumf, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat,
                     GLfloat)
GL_WRAP_FLOAT2(glLightModelf, GLenum, GLfloat)
GL_WRAP_FLOAT3(glLightf, GLenum, GLenum, GLfloat)
GL_WRAP_FLOAT1(glLineWidth, GLfloat)
GL_WRAP_FLOAT3(glMaterialf, GLenum, GLenum, GLfloat)
GL_WRAP_FLOAT5(glMultiTexCoord4f, GLenum, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT3(glNormal3f, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT6(glOrthof, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT6_ALIAS(glOrthofOES, glOrthof, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT1(glPointSize, GLfloat)
GL_WRAP_FLOAT2(glPolygonOffset, GLfloat, GLfloat)
GL_WRAP_FLOAT4(glRotatef, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT3(glScalef, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT3(glTexEnvf, GLenum, GLenum, GLfloat)
GL_WRAP_FLOAT3(glTexGenfOES, GLenum, GLenum, GLfloat)
GL_WRAP_FLOAT3(glTranslatef, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT2(glUniform1f, GLint, GLfloat)
GL_WRAP_FLOAT5(glUniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT3(glUniform2f, GLint, GLfloat, GLfloat)
GL_WRAP_FLOAT4(glUniform3f, GLint, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT2(glSampleCoverage, GLfloat, GLboolean)
GL_WRAP_FLOAT3(glTexParameterf, GLenum, GLenum, GLfloat)
GL_WRAP_FLOAT2(glVertexAttrib1f, GLuint, GLfloat)
GL_WRAP_FLOAT3(glVertexAttrib2f, GLuint, GLfloat, GLfloat)
GL_WRAP_FLOAT4(glVertexAttrib3f, GLuint, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT5(glVertexAttrib4f, GLuint, GLfloat, GLfloat, GLfloat, GLfloat)
GL_WRAP_FLOAT2(glPointParameterf, GLenum, GLfloat)

static void bind_framebuffer(GLenum target, GLuint framebuffer) {
    if (target == GL_FRAMEBUFFER_VALUE) {
        driver_bind_framebuffer(framebuffer);
        g_bound_framebuffer = framebuffer;
        return;
    }

    void (GL_APIENTRY *real)(GLenum, GLuint) = lookup_gl("glBindFramebuffer");
    if (!real) {
        real = lookup_gl("glBindFramebufferOES");
    }
    if (real) {
        real(target, framebuffer);
    }
}

static S3E_SOFTFP void host_glBindFramebuffer(GLenum target, GLuint framebuffer) {
    bind_framebuffer(target, framebuffer);
}

static S3E_SOFTFP void host_glBindFramebufferOES(GLenum target, GLuint framebuffer) {
    bind_framebuffer(target, framebuffer);
}

static S3E_SOFTFP void host_glViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    void (GL_APIENTRY *real)(GLint, GLint, GLsizei, GLsizei) = lookup_gl("glViewport");
    if (!g_bound_framebuffer && !g_scale_state && scale_ready()) {
        driver_bind_framebuffer(0);
    }
    if (real) {
        if (surface_offsets_apply()) {
            x += g_surface.x;
            y += g_surface.y;
        }
        real(x, y, width, height);
    }
}

static S3E_SOFTFP void host_glScissor(GLint x, GLint y, GLsizei width, GLsizei height) {
    void (GL_APIENTRY *real)(GLint, GLint, GLsizei, GLsizei) = lookup_gl("glScissor");
    if (real) {
        if (surface_offsets_apply()) {
            x += g_surface.x;
            y += g_surface.y;
        }
        real(x, y, width, height);
    }
}

static void map_drawable_rect_to_surface(GLint *rect) {
    GLint left = rect[0] > g_surface.x ? rect[0] : g_surface.x;
    GLint bottom = rect[1] > g_surface.y ? rect[1] : g_surface.y;
    GLint right = rect[0] + rect[2];
    GLint top = rect[1] + rect[3];
    GLint surface_right = g_surface.x + g_surface.width;
    GLint surface_top = g_surface.y + g_surface.height;
    if (right > surface_right) {
        right = surface_right;
    }
    if (top > surface_top) {
        top = surface_top;
    }
    if (left > surface_right) {
        left = surface_right;
    }
    if (bottom > surface_top) {
        bottom = surface_top;
    }
    rect[0] = left - g_surface.x;
    rect[1] = bottom - g_surface.y;
    rect[2] = right > left ? right - left : 0;
    rect[3] = top > bottom ? top - bottom : 0;
}

enum {
    GL_EXTENSIONS_VALUE = 0x1F03,
    GL_NUM_COMPRESSED_TEXTURE_FORMATS_VALUE = 0x86A2,
    GL_COMPRESSED_TEXTURE_FORMATS_VALUE = 0x86A3,
};
enum { GL_ETC1_RGB8_OES_VALUE = 0x8D64, GL_COMPRESSED_RGB8_ETC2_VALUE = 0x9274 };
static int driver_has_etc1(void);

static S3E_SOFTFP void host_glGetIntegerv(GLenum name, GLint *values) {
    void (GL_APIENTRY *real)(GLenum, GLint *) = lookup_gl("glGetIntegerv");
    if (!real) {
        return;
    }
    if ((name == GL_NUM_COMPRESSED_TEXTURE_FORMATS_VALUE ||
         name == GL_COMPRESSED_TEXTURE_FORMATS_VALUE) && values && !driver_has_etc1()) {
        GLint count = 0;
        real(GL_NUM_COMPRESSED_TEXTURE_FORMATS_VALUE, &count);
        if (name == GL_NUM_COMPRESSED_TEXTURE_FORMATS_VALUE) {
            values[0] = count + 1;
        } else {
            real(name, values);
            values[count] = GL_ETC1_RGB8_OES_VALUE;
        }
        return;
    }
    real(name, values);
    if (values && name == GL_FRAMEBUFFER_BINDING_VALUE && g_scale_state > 0 &&
        (GLuint)values[0] == g_scale_fbo) {
        values[0] = 0;
    }
    if (surface_offsets_apply() && values &&
        (name == GL_VIEWPORT_VALUE || name == GL_SCISSOR_BOX_VALUE)) {
        map_drawable_rect_to_surface(values);
    }
}

static S3E_SOFTFP void host_glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height,
                                         GLenum format, GLenum type, void *pixels) {
    void (GL_APIENTRY *real)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) =
        lookup_gl("glReadPixels");
    if (real) {
        if (surface_offsets_apply()) {
            x += g_surface.x;
            y += g_surface.y;
        }
        real(x, y, width, height, format, type, pixels);
    }
}

/* The game's textures are ETC1 (GL_OES_compressed_ETC1_RGB8_texture). ANGLE on Direct3D 11 does
 * not offer ETC1 but does offer ETC2 (OpenGL ES 3), which decodes ETC1 data unchanged, so ETC1
 * uploads are relabelled when the driver lacks the extension. */

static const char ETC1_EXTENSION[] = "GL_OES_compressed_ETC1_RGB8_texture";

/* 1 if the driver has ETC1 itself; 0 if the client converts it (ETC2 exists). */
static int driver_has_etc1(void) {
    static int etc1 = -1;
    if (etc1 < 0) {
        const char *(GL_APIENTRY *get_string)(GLenum) = lookup_gl("glGetString");
        const char *extensions = get_string ? get_string(GL_EXTENSIONS_VALUE) : NULL;
        if (!extensions) {
            return 1; /* no context yet: ask again later */
        }
        etc1 = strstr(extensions, ETC1_EXTENSION) != NULL;
        if (!etc1) {
            fprintf(stderr, "[gl] no ETC1 support; the game's ETC1 textures are uploaded as ETC2\n");
        }
    }
    return etc1;
}

static GLenum compressed_format(GLenum format) {
    return format == GL_ETC1_RGB8_OES_VALUE && !driver_has_etc1() ? GL_COMPRESSED_RGB8_ETC2_VALUE
                                                                  : format;
}

/* The game only uses ETC1 textures when the driver lists the extension. */
/* GL functions whose arguments hold the game's own pointers: arrays of 32-bit guest addresses,
 * which the driver would read as host pointers (twice as wide on 64-bit hosts). */
enum { GL_POINTER_ARRAY_MAX = 512 };

static const void *const *host_pointer_array(const uint32_t *guest, GLsizei count,
                                             const void **out) {
    if (!guest || count < 0 || count > GL_POINTER_ARRAY_MAX) {
        return NULL;
    }
    for (GLsizei i = 0; i < count; ++i) {
        out[i] = GUEST_POINTER(guest[i]);
    }
    return out;
}

static S3E_SOFTFP void host_glShaderSource(GLuint shader, GLsizei count, const uint32_t *strings,
                                           const GLint *lengths) {
    void (GL_APIENTRY *real)(GLuint, GLsizei, const char *const *, const GLint *) =
        lookup_gl("glShaderSource");
    const void *pointers[GL_POINTER_ARRAY_MAX];
    if (real && (count == 0 || host_pointer_array(strings, count, pointers))) {
        real(shader, count, (const char *const *)pointers, lengths);
    }
}

static S3E_SOFTFP void host_glTransformFeedbackVaryings(GLuint program, GLsizei count,
                                                        const uint32_t *varyings, GLenum mode) {
    void (GL_APIENTRY *real)(GLuint, GLsizei, const char *const *, GLenum) =
        lookup_gl("glTransformFeedbackVaryings");
    const void *pointers[GL_POINTER_ARRAY_MAX];
    if (real && (count == 0 || host_pointer_array(varyings, count, pointers))) {
        real(program, count, (const char *const *)pointers, mode);
    }
}

static S3E_SOFTFP void host_glMultiDrawElementsEXT(GLenum mode, const GLsizei *count, GLenum type,
                                                   const uint32_t *indices, GLsizei draw_count) {
    void (GL_APIENTRY *real)(GLenum, const GLsizei *, GLenum, const void *const *, GLsizei) =
        lookup_gl("glMultiDrawElementsEXT");
    const void *pointers[GL_POINTER_ARRAY_MAX];
    if (real && (draw_count == 0 || host_pointer_array(indices, draw_count, pointers))) {
        real(mode, count, type, pointers, draw_count);
    }
}

/* The driver would call the game's debug callback as host code: never pass it on. */
static S3E_SOFTFP void host_glDebugMessageCallbackKHR(uint32_t callback, uint32_t user_data) {
    (void)callback;
    (void)user_data;
}

/* Pointers the driver hands out live in its own memory, which the game may not be able to
 * address: report none. */
static S3E_SOFTFP void host_glGetPointervKHR(GLenum name, uint32_t *value) {
    (void)name;
    if (value) {
        *value = 0;
    }
}

static S3E_SOFTFP void host_glGetBufferPointervOES(GLenum target, GLenum name, uint32_t *value) {
    (void)target;
    (void)name;
    if (value) {
        *value = 0;
    }
}

/* glMapBufferOES: the game writes into a copy in guest memory, uploaded on unmap (the extension
 * only allows write access). */
enum { GL_BUFFER_SIZE_VALUE = 0x8764, GL_ARRAY_BUFFER_VALUE = 0x8892 };

static struct {
    GLenum target;
    void *copy;
    GLint size;
} g_mapped_buffers[2];

static S3E_SOFTFP void *host_glMapBufferOES(GLenum target, GLenum access) {
    (void)access;
    void (GL_APIENTRY *get_parameter)(GLenum, GLenum, GLint *) = lookup_gl("glGetBufferParameteriv");
    GLint size = 0;
    if (get_parameter) {
        get_parameter(target, GL_BUFFER_SIZE_VALUE, &size);
    }
    unsigned slot = target == GL_ARRAY_BUFFER_VALUE ? 0 : 1;
    if (size <= 0 || g_mapped_buffers[slot].copy) {
        return NULL;
    }
    g_mapped_buffers[slot].target = target;
    g_mapped_buffers[slot].size = size;
    g_mapped_buffers[slot].copy = guest_calloc(1, (size_t)size);
    return g_mapped_buffers[slot].copy;
}

static S3E_SOFTFP GLboolean host_glUnmapBufferOES(GLenum target) {
    unsigned slot = target == GL_ARRAY_BUFFER_VALUE ? 0 : 1;
    if (!g_mapped_buffers[slot].copy) {
        return 0;
    }
    void (GL_APIENTRY *sub_data)(GLenum, GLintptr, GLsizeiptr, const void *) =
        lookup_gl("glBufferSubData");
    if (sub_data) {
        sub_data(target, 0, g_mapped_buffers[slot].size, g_mapped_buffers[slot].copy);
    }
    guest_free(g_mapped_buffers[slot].copy);
    g_mapped_buffers[slot].copy = NULL;
    return 1;
}

static S3E_SOFTFP const char *host_glGetString(GLenum name) {
    const char *(GL_APIENTRY *real)(GLenum) = lookup_gl("glGetString");
    const char *value = real ? real(name) : NULL;
    if (!value) {
        return NULL;
    }
    /* A copy in guest memory: the driver's own string may lie above 4 GiB on 64-bit hosts. The
     * extension list also gets ETC1 when the driver lacks it (uploaded as ETC2). */
    static struct {
        GLenum name;
        char *copy;
    } copies[8];
    for (size_t i = 0; i < sizeof(copies) / sizeof(copies[0]); ++i) {
        if (copies[i].copy && copies[i].name == name) {
            return copies[i].copy;
        }
        if (!copies[i].copy) {
            bool add_etc1 = name == GL_EXTENSIONS_VALUE && !driver_has_etc1();
            size_t length = strlen(value) + sizeof(ETC1_EXTENSION) + 2;
            char *copy = guest_malloc(length);
            if (!copy) {
                return value;
            }
            if (add_etc1) {
                snprintf(copy, length, "%s %s", value, ETC1_EXTENSION);
            } else {
                snprintf(copy, length, "%s", value);
            }
            copies[i].name = name;
            copies[i].copy = copy;
            return copy;
        }
    }
    return value;
}

static S3E_SOFTFP void host_glCompressedTexImage2D(GLenum target, GLint level, GLenum format,
                                                   GLsizei width, GLsizei height, GLint border,
                                                   GLsizei size, const void *data) {
    void (GL_APIENTRY *real)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei,
                             const void *) = lookup_gl("glCompressedTexImage2D");
    if (real) {
        real(target, level, compressed_format(format), width, height, border, size, data);
    }
}

static S3E_SOFTFP void host_glCompressedTexSubImage2D(GLenum target, GLint level, GLint x,
                                                      GLint y, GLsizei width, GLsizei height,
                                                      GLenum format, GLsizei size,
                                                      const void *data) {
    void (GL_APIENTRY *real)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLsizei,
                             const void *) = lookup_gl("glCompressedTexSubImage2D");
    if (real) {
        real(target, level, x, y, width, height, compressed_format(format), size, data);
    }
}

static S3E_SOFTFP void host_glCopyTexImage2D(GLenum target, GLint level, GLenum internal_format,
                                             GLint x, GLint y, GLsizei width, GLsizei height,
                                             GLint border) {
    void (GL_APIENTRY *real)(GLenum, GLint, GLenum, GLint, GLint, GLsizei, GLsizei, GLint) =
        lookup_gl("glCopyTexImage2D");
    if (real) {
        if (surface_offsets_apply()) {
            x += g_surface.x;
            y += g_surface.y;
        }
        real(target, level, internal_format, x, y, width, height, border);
    }
}

static S3E_SOFTFP void host_glCopyTexSubImage2D(GLenum target, GLint level, GLint x_offset,
                                                GLint y_offset, GLint x, GLint y, GLsizei width,
                                                GLsizei height) {
    void (GL_APIENTRY *real)(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei) =
        lookup_gl("glCopyTexSubImage2D");
    if (real) {
        if (surface_offsets_apply()) {
            x += g_surface.x;
            y += g_surface.y;
        }
        real(target, level, x_offset, y_offset, x, y, width, height);
    }
}



static uint32_t host_eglGetProcAddress(const char *procname) {
    if (!procname) {
        return 0;
    }
    void *fn = s3e_gl_wrapped_proc(procname);
    if (!fn && gfx_driver_is_active() && strncmp(procname, "gl", 2) == 0) {
        fn = gfx_driver_lookup_gl(procname);
    }
    if (!fn) {
        void *egl = egl_backend_resolve(procname);
        fn = egl ? egl : egl_backend_get_proc_address(procname);
    }
    return arm_emu_guest_fn_sig(fn, host_signature(procname));
}

static void cursor_clear_rect(GLint x, GLint y, GLsizei w, GLsizei h,
                              void (GL_APIENTRY *gl_scissor)(GLint, GLint, GLsizei, GLsizei),
                              void (GL_APIENTRY *gl_clear)(GLbitfield)) {
    if (w <= 0 || h <= 0) {
        return;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > g_surface.width) {
        w = g_surface.width - x;
    }
    if (y + h > g_surface.height) {
        h = g_surface.height - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }
    GLint gl_y = (GLint)g_surface.height - y - h;
    gl_scissor(g_surface.x + x, g_surface.y + gl_y, w, h);
    gl_clear(GL_COLOR_BUFFER_BIT_VALUE);
}

static int cursor_scaled_size(int size) {
    uint32_t width_scale = (uint32_t)g_surface.width * REFERENCE_SURFACE_HEIGHT;
    uint32_t height_scale = (uint32_t)g_surface.height * REFERENCE_SURFACE_WIDTH;
    uint32_t scale = width_scale < height_scale ? width_scale : height_scale;
    uint32_t reference_area = REFERENCE_SURFACE_WIDTH * REFERENCE_SURFACE_HEIGHT;
    int result = (int)(((uint64_t)size * scale + reference_area / 2u) / reference_area);
    return result > 0 ? result : 1;
}

static void clear_letterbox_rect(GLint x, GLint y, GLsizei width, GLsizei height,
                                 void (GL_APIENTRY *gl_scissor)(GLint, GLint, GLsizei, GLsizei),
                                 void (GL_APIENTRY *gl_clear)(GLbitfield)) {
    if (width > 0 && height > 0) {
        gl_scissor(x, y, width, height);
        gl_clear(GL_COLOR_BUFFER_BIT_VALUE);
    }
}

static void frontend_overlay_gl_present(void) {
    /* With window scaling the game draws into the scale framebuffer (surface-sized, no bars) and
     * scale_present clears the bars, so window-sized bars here would erase the picture's edge. */
    int has_letterbox = (g_surface.x || g_surface.y) && g_scale_state <= 0;
    int draw_cursor = input_draw_software_cursor();
    if (!has_letterbox && !draw_cursor) {
        return;
    }

    void (GL_APIENTRY *gl_disable)(GLenum) = lookup_gl("glDisable");
    void (GL_APIENTRY *gl_enable)(GLenum) = lookup_gl("glEnable");
    GLboolean (GL_APIENTRY *gl_is_enabled)(GLenum) = lookup_gl("glIsEnabled");
    void (GL_APIENTRY *gl_scissor)(GLint, GLint, GLsizei, GLsizei) = lookup_gl("glScissor");
    void (GL_APIENTRY *gl_clear_color)(GLfloat, GLfloat, GLfloat, GLfloat) = lookup_gl("glClearColor");
    void (GL_APIENTRY *gl_clear)(GLbitfield) = lookup_gl("glClear");
    void (GL_APIENTRY *gl_get_integerv)(GLenum, GLint *) = lookup_gl("glGetIntegerv");
    void (GL_APIENTRY *gl_get_floatv)(GLenum, GLfloat *) = lookup_gl("glGetFloatv");
    void (GL_APIENTRY *gl_get_booleanv)(GLenum, GLboolean *) = lookup_gl("glGetBooleanv");
    void (GL_APIENTRY *gl_color_mask)(GLboolean, GLboolean, GLboolean, GLboolean) = lookup_gl("glColorMask");
    if (!gl_disable || !gl_enable || !gl_is_enabled || !gl_scissor || !gl_clear_color ||
        !gl_clear || !gl_get_integerv || !gl_get_floatv || !gl_get_booleanv || !gl_color_mask) {
        return;
    }

    GLboolean scissor_was_enabled = gl_is_enabled(GL_SCISSOR_TEST_VALUE);
    GLint scissor_box[4] = {0, 0, 0, 0};
    GLfloat clear_color[4] = {0, 0, 0, 0};
    GLboolean color_mask[4] = {1, 1, 1, 1};
    gl_get_integerv(GL_SCISSOR_BOX_VALUE, scissor_box);
    gl_get_floatv(GL_COLOR_CLEAR_VALUE, clear_color);
    gl_get_booleanv(GL_COLOR_WRITEMASK_VALUE, color_mask);

    if (!scissor_was_enabled) {
        gl_enable(GL_SCISSOR_TEST_VALUE);
    }
    gl_color_mask(1, 1, 1, 1);
    gl_clear_color(0.0f, 0.0f, 0.0f, 1.0f);

    if (has_letterbox) {
        GLint right = g_surface.x + g_surface.width;
        GLint top = g_surface.y + g_surface.height;
        clear_letterbox_rect(0, 0, g_surface.x, g_native_window.height, gl_scissor, gl_clear);
        clear_letterbox_rect(right, 0, g_native_window.width - right, g_native_window.height,
                             gl_scissor, gl_clear);
        clear_letterbox_rect(g_surface.x, 0, g_surface.width, g_surface.y, gl_scissor, gl_clear);
        clear_letterbox_rect(g_surface.x, top, g_surface.width, g_native_window.height - top,
                             gl_scissor, gl_clear);
    }

    if (draw_cursor) {
        int x = g_pointer_x;
        int y = g_pointer_y;
        const int outline_radius = cursor_scaled_size(10);
        const int outline_thickness = cursor_scaled_size(5);
        const int inner_radius = cursor_scaled_size(8);
        const int inner_thickness = cursor_scaled_size(3);

        gl_clear_color(0.0f, 0.0f, 0.0f, 1.0f);
        cursor_clear_rect(x - outline_radius, y - outline_thickness / 2, outline_radius * 2 + 1,
                          outline_thickness, gl_scissor, gl_clear);
        cursor_clear_rect(x - outline_thickness / 2, y - outline_radius, outline_thickness,
                          outline_radius * 2 + 1, gl_scissor, gl_clear);
        gl_clear_color(0.1f, 0.55f, 1.0f, 1.0f);
        cursor_clear_rect(x - inner_radius, y - inner_thickness / 2, inner_radius * 2 + 1,
                          inner_thickness, gl_scissor, gl_clear);
        cursor_clear_rect(x - inner_thickness / 2, y - inner_radius, inner_thickness,
                          inner_radius * 2 + 1, gl_scissor, gl_clear);
    }

    gl_clear_color(clear_color[0], clear_color[1], clear_color[2], clear_color[3]);
    gl_color_mask(color_mask[0], color_mask[1], color_mask[2], color_mask[3]);
    gl_scissor(scissor_box[0], scissor_box[1], scissor_box[2], scissor_box[3]);
    if (!scissor_was_enabled) {
        gl_disable(GL_SCISSOR_TEST_VALUE);
    }
}

/* Code mods: the Lua "frame" event and the overlay, drawn over the scaled frame at window size. */
static void mod_runtime_present(void) {
    static uint64_t last_us;
    static int active = -1;
    if (active < 0) {
        active = lua_runtime_start();
    }
    if (!active) {
        return;
    }
    uint64_t now = monotonic_us();
    double dt = last_us ? (double)(now - last_us) / 1e6 : 1.0 / 60.0;
    last_us = now;
    int width = 0, height = 0;
    if (!egl_backend_drawable_size(&width, &height)) {
        width = g_native_window.width;
        height = g_native_window.height;
    }
    overlay_begin_frame(width, height, dt);
    lua_runtime_frame(dt);
    overlay_end_frame();
}

/* The presented frame as a PPM file. */
static void save_frame(const char *path) {
    int width = 0, height = 0;
    if (!egl_backend_drawable_size(&width, &height) || width <= 0 || height <= 0) {
        return;
    }
    void (GL_APIENTRY *read)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) =
        lookup_gl("glReadPixels");
    /* The host's own memory: the game's heap may have no 3.5 MB left late in a match. */
    unsigned char *pixels = malloc((size_t)width * height * 4);
    if (!read || !pixels) {
        free(pixels);
        fprintf(stderr, "[gl] screenshot %s: no memory or no glReadPixels\n", path);
        return;
    }
    raw_bind_framebuffer(GL_READ_FRAMEBUFFER_VALUE, 0);
    read(0, 0, width, height, 0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, pixels);
    FILE *out = fopen(path, "wb");
    if (out) {
        fprintf(out, "P6\n%d %d\n255\n", width, height);
        for (int y = height - 1; y >= 0; y--) {
            for (int x = 0; x < width; x++) {
                fwrite(pixels + ((size_t)y * width + x) * 4, 1, 3, out);
            }
        }
        fclose(out);
    } else {
        fprintf(stderr, "[gl] screenshot %s: cannot write it\n", path);
    }
    free(pixels);
}

/* BOZ_SCREENSHOT_DIR: save the presented frame there as a PPM every BOZ_SCREENSHOT_EVERY frames
 * (default 60), for checking what the game draws in automated (offscreen) runs; and the frames
 * a BOZ Test asks for (test.screenshot). */
static void debug_screenshot(void) {
    static int ready = 0, every = 60;
    static const char *dir = NULL;
    static unsigned frame = 0, saved = 0;
    const char *requested = test_mode_take_screenshot();
    if (requested) {
        save_frame(requested);
    }
    if (!ready) {
        ready = 1;
        dir = getenv("BOZ_SCREENSHOT_DIR");
        const char *value = getenv("BOZ_SCREENSHOT_EVERY");
        if (value && atoi(value) > 0) {
            every = atoi(value);
        }
    }
    if (!dir || ++frame % (unsigned)every) {
        return;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/frame_%05u.ppm", dir, saved++);
    save_frame(path);
}

static EGLBoolean host_eglSwapBuffers(EGLDisplay display, EGLSurface surface) {
    static int first_swap = 1;
    if (first_swap) {
        first_swap = 0;
        plat_reinstall_crash_handler(); /* SDL and the GL driver are up by now */
    }
    input_pump();
    dispatch_due_timers();
    GLuint previous_framebuffer = g_bound_framebuffer;
    if (previous_framebuffer) {
        driver_bind_framebuffer(0);
    }
    frontend_overlay_gl_present();
    scale_present();
    mod_runtime_present();
    debug_screenshot();
    EGLBoolean result = egl_backend_swap_buffers(display, surface);
    if (previous_framebuffer) {
        driver_bind_framebuffer(previous_framebuffer);
    } else {
        scale_restore_binding();
    }
    gfx_driver_on_frame_end();
    pace_frame();
    return result;
}

#define WRAPPED(name) {#name, (void *)(uintptr_t)&host_##name}

static const struct host_symbol WRAPPED_SYMBOLS[] = {
    WRAPPED(glAlphaFunc),
    WRAPPED(glBindFramebuffer),
    WRAPPED(glBindFramebufferOES),
    WRAPPED(glBlendColor),
    WRAPPED(glClearColor),
    WRAPPED(glClearDepthf),
    WRAPPED(glClearDepthfOES),
    WRAPPED(glColor4f),
    WRAPPED(glCompressedTexImage2D),
    WRAPPED(glCompressedTexSubImage2D),
    WRAPPED(glCopyTexImage2D),
    WRAPPED(glCopyTexSubImage2D),
    WRAPPED(glDepthRangef),
    WRAPPED(glDepthRangefOES),
    WRAPPED(glDrawTexfOES),
    WRAPPED(glFogf),
    WRAPPED(glFrustumf),
    WRAPPED(glFrustumfOES),
    WRAPPED(glGetIntegerv),
    WRAPPED(glGetString),
    WRAPPED(glLightModelf),
    WRAPPED(glLightf),
    WRAPPED(glLineWidth),
    WRAPPED(glMaterialf),
    WRAPPED(glMultiTexCoord4f),
    WRAPPED(glNormal3f),
    WRAPPED(glOrthof),
    WRAPPED(glOrthofOES),
    WRAPPED(glPointSize),
    WRAPPED(glPolygonOffset),
    WRAPPED(glReadPixels),
    WRAPPED(glRotatef),
    WRAPPED(glScalef),
    WRAPPED(glScissor),
    WRAPPED(glTexEnvf),
    WRAPPED(glTexGenfOES),
    WRAPPED(glTranslatef),
    WRAPPED(glUniform1f),
    WRAPPED(glUniform4f),
    WRAPPED(glShaderSource),
    WRAPPED(glTransformFeedbackVaryings),
    WRAPPED(glMultiDrawElementsEXT),
    WRAPPED(glDebugMessageCallbackKHR),
    WRAPPED(glGetPointervKHR),
    WRAPPED(glGetBufferPointervOES),
    WRAPPED(glMapBufferOES),
    WRAPPED(glUnmapBufferOES),
    WRAPPED(glUniform2f),
    WRAPPED(glUniform3f),
    WRAPPED(glSampleCoverage),
    WRAPPED(glTexParameterf),
    WRAPPED(glVertexAttrib1f),
    WRAPPED(glVertexAttrib2f),
    WRAPPED(glVertexAttrib3f),
    WRAPPED(glVertexAttrib4f),
    WRAPPED(glPointParameterf),
    WRAPPED(glViewport),
    WRAPPED(eglGetProcAddress),
    WRAPPED(eglSwapBuffers),
};

/* The GL and EGL functions the runtime wraps (float arguments, framebuffer scaling, ...). */
void *s3e_gl_wrapped_proc(const char *symbol) {
    for (size_t i = 0; i < sizeof(WRAPPED_SYMBOLS) / sizeof(WRAPPED_SYMBOLS[0]); ++i) {
        if (strcmp(symbol, WRAPPED_SYMBOLS[i].name) == 0) {
            return WRAPPED_SYMBOLS[i].fn;
        }
    }
    return NULL;
}
