/*
 * dk_astc.h -- the ASTC textures of the OpenGL ES 3.2 path (NG-GL4ES): what libdk_platform.so does for the renderer.
 *
 * The encoder (the app's astc-encoder, astcencsources/AstcTextures: worker threads that wake every 2 s), the RAM and
 * disk caches (dk_astc_cache.h: a writer thread) live in libdk_platform.so, which stays loaded for the whole run;
 * libdk_ref_gl.so, which vid_restart unloads (dlclose) and loads again, only uploads the blocks (gl_astc.cpp). Threads
 * running code of an unloaded library would crash.
 *
 * The cache's folder comes from SDL3 (SDL_GetAndroidCachePath()/daikatana_astc_texture_cache), whether it is on from
 * the launcher (setTextureCacheState, JNA), the block size and the quality from the environment the launcher sets
 * (AstcTextures.h). Android only (DK_ASTC).
 */
#ifndef DK_ASTC_H
#define DK_ASTC_H

#include <stddef.h>

#define DK_ASTC_WORLD 0      /* walls, models, sprites, the sky: the launcher's block size when opaque */
#define DK_ASTC_INTERFACE 1  /* pics looked at 1:1: 4x4 */

#ifdef __cplusplus
extern "C" {
#endif

/* the renderer's mipmap filter: the next level in place, from the width x height level at 'rgba' */
typedef void (*dk_astc_mipmap_fn)(unsigned char *rgba, int width, int height);

/* Whether the context decodes ASTC LDR (its OpenGL ES version and extensions): ASTC on from now on when it does */
DK_PLATFORM_API int DK_Astc_Init(int esMajor, int esMinor, const char *extensions);

/* A texture's levels as ASTC: level 0 at 'rgba' (width x height RGBA, rows packed), 'levels' levels (1: no
 * mipmaps), each next one made by 'mipmap' from the one before (max(1, w / 2) x max(1, h / 2)). From the RAM cache,
 * the disk cache, or compressed (and cached). Returns the GL format, 0 to keep the texture uncompressed (ASTC off, its
 * alpha did not survive, an error); *blocks gets the levels' blocks one after the other (valid until the next call),
 * levelSizes[i] (levels entries) each level's bytes. */
DK_PLATFORM_API unsigned DK_Astc_Texture(const unsigned char *rgba, int width, int height, int levels, int kind,
                                         dk_astc_mipmap_fn mipmap, const unsigned char **blocks, size_t *levelSizes);

/* The renderer's uploads failed: ASTC off for the rest of the run */
DK_PLATFORM_API void DK_Astc_Disable(void);

/* A level's textures are loaded: the stats into the log, the encoder's memory back */
DK_PLATFORM_API void DK_Astc_LevelLoaded(void);

#ifdef __cplusplus
}
#endif

#endif /* DK_ASTC_H */
