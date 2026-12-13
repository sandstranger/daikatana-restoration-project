/*
 * gl_astc.cpp -- the ASTC textures of the OpenGL ES 3.2 path, the renderer's part (gl_astc.h): the driver's check and
 * the uploads. The blocks come from libdk_platform.so (dk_astc.h).
 */
#include "gl_local.h"
#include "gl_astc.h"

#ifdef DK_ASTC

#include <stdio.h>

#include "dk_astc.h"

void GL_MipMap32(byte *in, int width, int height);

// NG-GL4ES hands the driver's own string out for glGetString(name | 0x10000); its GL_VERSION is the desktop one it
// emulates
#define GL_ASTC_DRIVER_STRING 0x10000

// The alpha test's reference while ASTC textures are in use: above the alpha error they may come with (16 of 255)
#define GL_ASTC_ALPHA_REF (16.5f / 255.0f)

#define GL_ASTC_MAX_LEVELS 16

static qboolean s_active = false;
static int s_kind = GL_ASTC_NONE;
// an ASTC texture went up in this run (the raised alpha test stays then, also after a driver error)
static qboolean s_uploaded = false;

void GL_AstcInit(void)
{
	s_active = false;
	s_uploaded = false;
	if (DK_Android_UseGLES2())
	{
		ri.Con_Printf(PRINT_ALL, "ASTC textures: off, the OpenGL ES 2.0 path uploads RGBA as before\n");
		return;
	}
	// the driver behind NG-GL4ES: ASTC LDR is core in OpenGL ES 3.2, an extension below
	const char *version = (const char *)qglGetString(GL_VERSION | GL_ASTC_DRIVER_STRING);
	const char *extensions = (const char *)qglGetString(GL_EXTENSIONS | GL_ASTC_DRIVER_STRING);
	int major = 0, minor = 0;
	const qboolean parsed = version != NULL && sscanf(version, "OpenGL ES %d.%d", &major, &minor) == 2;
	s_active = parsed && glad_glCompressedTexImage2D != NULL && DK_Astc_Init(major, minor, extensions);
	for (int i = 0; i < 8 && qglGetError() != GL_NO_ERROR; i++)
	{
	}
	ri.Con_Printf(PRINT_ALL, "ASTC textures: %s (driver: %s)\n", s_active ? "on" : "off, the textures go up as RGBA",
		version != NULL ? version : "no version string");
}

void GL_AstcSetKind(int kind)
{
	s_kind = kind;
}

qboolean GL_AstcUpload(const byte *rgba, int width, int height, qboolean mipmap)
{
	if (!s_active || s_kind == GL_ASTC_NONE || rgba == NULL || width <= 0 || height <= 0)
	{
		return false;
	}
	// the levels of GL_Upload32's chain: halved down to 1x1
	int levels = 1;
	if (mipmap)
	{
		for (int w = width, h = height; (w > 1 || h > 1) && levels < GL_ASTC_MAX_LEVELS; levels++)
		{
			w = w > 1 ? w >> 1 : 1;
			h = h > 1 ? h >> 1 : 1;
		}
	}
	const unsigned char *blocks = NULL;
	size_t sizes[GL_ASTC_MAX_LEVELS];
	const unsigned format = DK_Astc_Texture(rgba, width, height, levels, s_kind, GL_MipMap32, &blocks, sizes);
	if (format == 0)
	{
		return false;
	}
	for (int i = 0; i < 8 && qglGetError() != GL_NO_ERROR; i++)
	{
	}
	size_t offset = 0;
	for (int level = 0, w = width, h = height; level < levels; level++)
	{
		glad_glCompressedTexImage2D(GL_TEXTURE_2D, level, format, w, h, 0, (GLsizei)sizes[level], blocks + offset);
		offset += sizes[level];
		w = w > 1 ? w >> 1 : 1;
		h = h > 1 ? h >> 1 : 1;
	}
	const GLenum error = qglGetError();
	if (error != GL_NO_ERROR)
	{
		// (the RGBA upload that follows specifies every level again)
		ri.Con_Printf(PRINT_ALL, "ASTC textures: glCompressedTexImage2D of a %dx%d texture, format 0x%04X, failed (GL "
			"error 0x%04X): the textures go up as RGBA from now on\n", width, height, format, error);
		s_active = false;
		DK_Astc_Disable();
		return false;
	}
	s_uploaded = true;
	return true;
}

float GL_AstcAlphaRef(GLenum func, float ref)
{
	if ((s_active || s_uploaded) && func == GL_GREATER && ref < GL_ASTC_ALPHA_REF)
	{
		return GL_ASTC_ALPHA_REF;
	}
	return ref;
}

void GL_AstcLevelLoaded(void)
{
	if (s_active)
	{
		DK_Astc_LevelLoaded();
	}
}

#endif  // DK_ASTC
