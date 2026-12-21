# Graphics Driver Contract (Client-Data-GPU)

BOZ Redux supports an opt-in graphics driver plugin (`libboz_glshim.so` on Android/Linux, `boz_glshim.dll` on Windows) enabled via Settings -> **Experimental graphics** (`client.ini [display] experimental_graphics = true` or `BOZ_EXPERIMENTAL_GRAPHICS=1`).

When disabled (default), the driver library is never loaded or hooked, guaranteeing zero overhead on stock builds.

## 1. Client-to-Driver ABI (`include/boz_gfx_driver.h`)

The client loads the shared library dynamically at runtime and resolves `boz_gfx_driver_create(host, out_driver)` (`BOZ_GFX_DRIVER_ABI_VERSION = 1`).

- **`boz_gfx_host_api`** (Client -> Driver):
  - `gfx_tier`: `"auto"`, `"high"`, or `"perf"` (`[display] gfx_tier` / `BOZ_GFX_TIER`).
  - `resolve_real_gl(symbol)`: resolves entry points from the underlying ANGLE/Mesa/GLES driver without recursion.
  - `log_msg(level, message)`: routes driver logs into the client log stream.
  - `find_texture_file(filename, out_path, out_size)`: resolves external texture assets across active mod/data packs.
  - `get_drawable_size(&width, &height)`: queries current window/drawable dimensions.
- **`boz_gfx_driver_api`** (Driver -> Client):
  - `lookup_gl(symbol)`: returns an intercepted GL entry point, or `NULL` to pass through directly to the underlying driver.
  - `on_frame_end()`: optional per-frame boundary callback to reset pass state and resynchronize cached GL state.
  - `shutdown()`: optional teardown callback.

If the driver library is missing, fails ABI validation, or fails to initialize, the client logs a warning and falls back to stock rendering.

## 2. Data Contract (External Texture & PBR Packs)

External mod/data packs provide optional HD diffuse, normal, and specular maps without hardcoding pack names or asset hashes in the launcher or client.

### File Naming (64-bit FNV-1a Hash)

Textures are matched once at upload time (`glTexImage2D` / `glCompressedTexImage2D` level 0) by 64-bit FNV-1a hash formatted as 16 lowercase hex digits:

- `<hash>.png` — Optional HD RGBA8 diffuse replacement (replaces the uploaded texture and generates mipmaps).
- `<hash>_n.png` — Optional tangent-space normal map (bound to texture unit `2` / `uNormalMap`).
- `<hash>_s.png` — Optional specular/gloss map (bound to texture unit `3` / `uSpecMap`; RGB = specular intensity, Alpha = shininess/gloss).

### Lookup Priority Order

When the driver queries `find_texture_file("<hash>...", ...)`, the client searches in order and returns the first readable match:

1. `BOZ_TEX_DIR/<filename>` (developer/testing override, if set)
2. Enabled mods in reverse load order (later enabled mod wins):
   - `<mod_dir>/textures_hd/<filename>`
   - `<mod_dir>/assets/textures_hd/<filename>`
3. `<game_root>/textures_hd/<filename>`

## 3. Shader & Graceful Fallback Contract

For 3D viewmodel shaders (`//ReplaceGXShader` with `SKINWEIGHT_STREAM`, `NORM_STREAM`, and lighting enabled), the driver injects tangent-space normal mapping and specular/Fresnel uniforms:

- `uNormalMap` (`sampler2D`, unit `2`)
- `uSpecMap` (`sampler2D`, unit `3`)
- `uHasNormal` (`int`, `1` when `_n.png` is bound for the draw)
- `uHasSpec` (`int`, `1` when `_s.png` is bound for the draw)
- `uSkinMode` (`int`, `1` during the viewmodel pass when companion normal/specular maps are bound)

**Graceful fallbacks:**
- If no `_n.png` or `_s.png` companion map is bound for a draw, the shader renders stock vertex-lit diffuse shading untouched.
- If shader compilation or program linking fails on any GPU, the driver automatically restores the game's original shader source, re-compiles/re-links, and clears injected state with zero crashes.
