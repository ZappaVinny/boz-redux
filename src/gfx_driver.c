/* Client-side graphics driver manager implementing the Client-Data-GPU contract. */
#include "gfx_driver.h"
#include "boz_gfx_driver.h"
#include "mods.h"
#include "platform/platform.h"
#include "posix_compat.h"
#include "s3e_host_internal.h"
#include "str_util.h"

#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

#if defined(_WIN32)
#define BOZ_LIB_GLSHIM "boz_glshim.dll"
#else
#define BOZ_LIB_GLSHIM "libboz_glshim.so"
#endif

static void *g_driver_lib;
static struct boz_gfx_driver_api g_driver_api;
static bool g_driver_active;
static char g_driver_root[1024];

static bool is_safe_texture_filename(const char *name) {
    if (!name || !name[0]) {
        return false;
    }
    for (const char *p = name; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            return false;
        }
    }
    return strcmp(name, ".") != 0 && strcmp(name, "..") != 0;
}

static bool probe_texture_dir(const char *dir, const char *sub, const char *filename,
                              char *out_path, size_t out_size) {
    if (!dir || !dir[0]) {
        return false;
    }
    int n = sub && sub[0]
                ? snprintf(out_path, out_size, "%s/%s/%s", dir, sub, filename)
                : snprintf(out_path, out_size, "%s/%s", dir, filename);
    if (n <= 0 || (size_t)n >= out_size) {
        return false;
    }
    return access(out_path, R_OK) == 0;
}

bool gfx_driver_find_texture_file(const char *root, const char *filename, char *out_path,
                                  size_t out_size) {
    if (!out_path || out_size == 0) {
        return false;
    }
    out_path[0] = '\0';
    if (!is_safe_texture_filename(filename)) {
        return false;
    }

    const char *env_dir = getenv("BOZ_TEX_DIR");
    if (probe_texture_dir(env_dir, NULL, filename, out_path, out_size)) {
        return true;
    }

    /* Enabled mods in reverse load order so the highest-priority mod wins. */
    for (int i = mods_enabled_count() - 1; i >= 0; --i) {
        const struct mod_info *mod = mods_enabled_at(i);
        if (!mod || !mod->dir[0]) {
            continue;
        }
        if (probe_texture_dir(mod->dir, "textures_hd", filename, out_path, out_size) ||
            probe_texture_dir(mod->dir, "assets/textures_hd", filename, out_path, out_size)) {
            return true;
        }
    }

    const char *base = (root && root[0]) ? root : ".";
    if (probe_texture_dir(base, "textures_hd", filename, out_path, out_size)) {
        return true;
    }
    out_path[0] = '\0';
    return false;
}

static void host_log_msg(int level, const char *fmt, ...) {
    const char *tag = level == BOZ_GFX_LOG_ERROR  ? "ERROR"
                      : level == BOZ_GFX_LOG_WARN ? "WARN"
                                                  : "INFO";
    char msg[1024] = "";
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(msg, sizeof(msg), fmt, ap);
        va_end(ap);
    }
    fprintf(stderr, "[gfx_driver:%s] %s\n", tag, msg);
#ifdef __ANDROID__
    int prio = level == BOZ_GFX_LOG_ERROR  ? ANDROID_LOG_ERROR
               : level == BOZ_GFX_LOG_WARN ? ANDROID_LOG_WARN
                                           : ANDROID_LOG_INFO;
    __android_log_print(prio, "BozRedux", "[gfx_driver:%s] %s", tag, msg);
#endif
}

static bool host_find_texture_file(const char *filename, char *out_path, size_t out_size) {
    return gfx_driver_find_texture_file(g_driver_root, filename, out_path, out_size);
}

static void *open_sibling_driver(void) {
    char self_path[PATH_MAX];
    if (plat_lib_path((const void *)(uintptr_t)&gfx_driver_init, self_path, sizeof(self_path))) {
        char *sep = strrchr(self_path, '/');
        char *back = strrchr(self_path, '\\');
        if (back && (!sep || back > sep)) {
            sep = back;
        }
        if (sep) {
            char sibling[PATH_MAX];
            int n = snprintf(sibling, sizeof(sibling), "%.*s/%s", (int)(sep - self_path),
                             self_path, BOZ_LIB_GLSHIM);
            if (n > 0 && (size_t)n < sizeof(sibling) && access(sibling, R_OK) == 0) {
                void *lib = plat_lib_open(sibling);
                if (lib) {
                    return lib;
                }
            }
        }
    }
    /* Android APK nativeLibraryDir namespace and system library search paths resolve bare name. */
    return plat_lib_open(BOZ_LIB_GLSHIM);
}

bool gfx_driver_init(const char *root) {
    if (g_driver_active) {
        return true;
    }
    const char *enabled = getenv("BOZ_EXPERIMENTAL_GRAPHICS");
    if (!enabled || strcmp(enabled, "1") != 0) {
        return true;
    }

    snprintf(g_driver_root, sizeof(g_driver_root), "%s", (root && root[0]) ? root : ".");

    plat_lib_error();
    g_driver_lib = open_sibling_driver();
    if (!g_driver_lib) {
        const char *err = plat_lib_error();
        host_log_msg(BOZ_GFX_LOG_WARN, "%s unavailable (%s); falling back to stock rendering",
                     BOZ_LIB_GLSHIM, err ? err : "not found");
        return true;
    }

    boz_gfx_driver_create_fn create =
        (boz_gfx_driver_create_fn)plat_lib_symbol(g_driver_lib, BOZ_GFX_DRIVER_ENTRY_NAME);
    if (!create) {
        host_log_msg(BOZ_GFX_LOG_WARN, "%s missing %s; falling back to stock rendering",
                     BOZ_LIB_GLSHIM, BOZ_GFX_DRIVER_ENTRY_NAME);
        plat_lib_close(g_driver_lib);
        g_driver_lib = NULL;
        return true;
    }

    const char *tier = getenv("BOZ_GFX_TIER");
    struct boz_gfx_host_api host = {
        .abi_version = BOZ_GFX_DRIVER_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(host),
        .gfx_tier = (tier && tier[0]) ? tier : "auto",
        .resolve_real_gl = lookup_real_gl,
        .log_msg = host_log_msg,
        .find_texture_file = host_find_texture_file,
        .get_drawable_size = egl_backend_drawable_size,
    };
    memset(&g_driver_api, 0, sizeof(g_driver_api));
    if (!create(&host, &g_driver_api) ||
        g_driver_api.abi_version != BOZ_GFX_DRIVER_ABI_VERSION || !g_driver_api.lookup_gl) {
        host_log_msg(BOZ_GFX_LOG_WARN, "%s failed to initialize; falling back to stock rendering",
                     BOZ_LIB_GLSHIM);
        memset(&g_driver_api, 0, sizeof(g_driver_api));
        plat_lib_close(g_driver_lib);
        g_driver_lib = NULL;
        return true;
    }

    g_driver_active = true;
    host_log_msg(BOZ_GFX_LOG_INFO, "active: %s (tier=%s)",
                 g_driver_api.name ? g_driver_api.name : BOZ_LIB_GLSHIM, host.gfx_tier);
    return true;
}

bool gfx_driver_is_active(void) {
    return g_driver_active;
}

void *gfx_driver_lookup_gl(const char *symbol) {
    if (!g_driver_active || !g_driver_api.lookup_gl || !symbol) {
        return NULL;
    }
    return g_driver_api.lookup_gl(symbol);
}

void gfx_driver_on_frame_end(void) {
    if (g_driver_active && g_driver_api.on_frame_end) {
        g_driver_api.on_frame_end();
    }
}

void gfx_driver_shutdown(void) {
    if (!g_driver_active && !g_driver_lib) {
        return;
    }
    if (g_driver_active && g_driver_api.shutdown) {
        g_driver_api.shutdown();
    }
    g_driver_active = false;
    memset(&g_driver_api, 0, sizeof(g_driver_api));
    if (g_driver_lib) {
        plat_lib_close(g_driver_lib);
        g_driver_lib = NULL;
    }
}
