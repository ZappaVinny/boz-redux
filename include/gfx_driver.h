#ifndef BOZ_GFX_DRIVER_MANAGER_H
#define BOZ_GFX_DRIVER_MANAGER_H

/* Client-side manager for the optional graphics driver (libboz_glshim).
 * When Experimental Graphics is OFF, gfx_driver_init() is a zero-overhead no-op:
 * no shared library is loaded and gfx_driver_is_active() remains false. */

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initializes the optional graphics driver if BOZ_EXPERIMENTAL_GRAPHICS=1.
 * Returns true even when disabled or on graceful fallback to stock rendering. */
bool gfx_driver_init(const char *root);

/* True only when Experimental Graphics is ON and the driver loaded cleanly. */
bool gfx_driver_is_active(void);

/* Returns an intercepted GL entry point from the active driver, or NULL. */
void *gfx_driver_lookup_gl(const char *symbol);

/* Notifies the active driver that the frame has finished presenting. */
void gfx_driver_on_frame_end(void);

/* Unloads the active driver if loaded. */
void gfx_driver_shutdown(void);

/* Resolves an optional texture pack asset filename across BOZ_TEX_DIR, enabled mods'
 * textures_hd/ folders (latest enabled mod wins), and <root>/textures_hd/. */
bool gfx_driver_find_texture_file(const char *root, const char *filename, char *out_path,
                                  size_t out_size);

#ifdef __cplusplus
}
#endif

#endif
