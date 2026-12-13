/*
 * gl_astc.h -- the ASTC textures of the OpenGL ES 3.2 path (NG-GL4ES), Android only (DK_ASTC): the textures GL_LoadPic
 * makes (walls, models' skins, sprites, the sky, the pics) go up as ASTC LDR with their whole mipmap chain, the levels
 * made by the renderer's own filter (GL_MipMap32). The compression and the caches are libdk_platform.so's
 * (android/include/dk_astc.h); this renderer, unloaded at every vid_restart, uploads. The OpenGL ES 2.0 path (legacy
 * gl4es) uploads RGBA as before; the scrap, the procedural textures (drawn anew every frame), the lightmaps and
 * everything rendered stay RGBA.
 *
 * Transparency: a texture with any texel not opaque is compressed 4x4 with its alpha checked (level 0 at most 16 of 255
 * off, the mip levels 32, a fully transparent texel decodes below 17; else uncompressed). The renderer alpha tests "drawn where
 * not transparent" (GL_GREATER 0): while ASTC textures are in use that test is GL_GREATER 16.5 / 255
 * (GL_AstcAlphaRef), so that no transparent texel comes through.
 */
#ifndef GL_ASTC_H
#define GL_ASTC_H

#define GL_ASTC_NONE -1      /* not for ASTC: the scrap, the procedural textures */
#define GL_ASTC_WORLD 0      /* DK_ASTC_WORLD */
#define GL_ASTC_INTERFACE 1  /* DK_ASTC_INTERFACE */

#ifdef DK_ASTC

/* After the context and the GL strings (R_Init): ASTC on when the driver behind NG-GL4ES decodes it */
void GL_AstcInit(void);

/* What the uploads that follow are (GL_LoadPic): GL_ASTC_NONE, GL_ASTC_WORLD or GL_ASTC_INTERFACE */
void GL_AstcSetKind(int kind);

/* Level 0 (width x height RGBA, what the RGBA upload would take) and, with mipmap, every level below it as ASTC into
 * the bound texture. False: upload RGBA as before. */
qboolean GL_AstcUpload(const byte *rgba, int width, int height, qboolean mipmap);

/* The reference value of an alpha test (GL_SetFunc) */
float GL_AstcAlphaRef(GLenum func, float ref);

/* R_EndRegistration: the stats into the log, the encoder's memory back */
void GL_AstcLevelLoaded(void);

#else

#define GL_AstcInit() ((void)0)
#define GL_AstcSetKind(kind) ((void)0)
#define GL_AstcUpload(rgba, width, height, mipmap) (false)
#define GL_AstcAlphaRef(func, ref) (ref)
#define GL_AstcLevelLoaded() ((void)0)

#endif

#endif /* GL_ASTC_H */
