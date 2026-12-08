/*
** GL_TBDR.H
**
** Render passes for tile based GPUs (Mali, Adreno, PowerVR): what the window and the offscreen targets need so that
** a frame is one render pass per framebuffer, started without loading anything from memory and ended without
** writing back what is not needed.
**
** - The window is cleared whole (color, depth, stencil, no scissor, every mask on) right before the first draw
**   of each frame (the qgl draw entry points are hooked: one place for every draw of the renderer). The old
**   renderer cleared depth only, so every frame first loaded the previous one from memory.
** - Depth and stencil are invalidated at the end of a pass (the window's before the swap and before Swappy's EGL
**   fence, which ends the pass early), so they are never stored.
** - Offscreen targets (bloom) are bound through R_TBDR_BindFramebuffer, which keeps track of the bound one.
** - No glFlush/glFinish anywhere and no reads of the window between frames (screenshots are taken at the end
**   of a frame, savegame shots right after the world view).
*/
#ifndef __GL_TBDR_H__
#define __GL_TBDR_H__

#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER                  0x8D40
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER                 0x8D41
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE         0x8CD5
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0            0x8CE0
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT             0x8D00
#endif
#ifndef GL_STENCIL_ATTACHMENT
#define GL_STENCIL_ATTACHMENT           0x8D20
#endif
#ifndef GL_DEPTH_COMPONENT16
#define GL_DEPTH_COMPONENT16            0x81A5
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24            0x81A6
#endif
// the window's attachments for glInvalidateFramebuffer / glDiscardFramebufferEXT
#ifndef GL_COLOR
#define GL_COLOR                        0x1800
#endif
#ifndef GL_DEPTH
#define GL_DEPTH                        0x1801
#endif
#ifndef GL_STENCIL
#define GL_STENCIL                      0x1802
#endif

typedef void   (APIENTRY *r_glGenFramebuffers_t)(GLsizei n, GLuint *framebuffers);
typedef void   (APIENTRY *r_glDeleteFramebuffers_t)(GLsizei n, const GLuint *framebuffers);
typedef void   (APIENTRY *r_glBindFramebuffer_t)(GLenum target, GLuint framebuffer);
typedef void   (APIENTRY *r_glFramebufferTexture2D_t)(GLenum target, GLenum attachment, GLenum textarget,
                                                      GLuint texture, GLint level);
typedef void   (APIENTRY *r_glGenRenderbuffers_t)(GLsizei n, GLuint *renderbuffers);
typedef void   (APIENTRY *r_glDeleteRenderbuffers_t)(GLsizei n, const GLuint *renderbuffers);
typedef void   (APIENTRY *r_glBindRenderbuffer_t)(GLenum target, GLuint renderbuffer);
typedef void   (APIENTRY *r_glRenderbufferStorage_t)(GLenum target, GLenum internalformat, GLsizei width,
                                                     GLsizei height);
typedef void   (APIENTRY *r_glFramebufferRenderbuffer_t)(GLenum target, GLenum attachment,
                                                         GLenum renderbuffertarget, GLuint renderbuffer);
typedef GLenum (APIENTRY *r_glCheckFramebufferStatus_t)(GLenum target);

// framebuffer objects (core / ARB_framebuffer_object, else EXT_framebuffer_object)
typedef struct
{
    r_glGenFramebuffers_t         GenFramebuffers;
    r_glDeleteFramebuffers_t      DeleteFramebuffers;
    r_glBindFramebuffer_t         BindFramebuffer;
    r_glFramebufferTexture2D_t    FramebufferTexture2D;
    r_glGenRenderbuffers_t        GenRenderbuffers;
    r_glDeleteRenderbuffers_t     DeleteRenderbuffers;
    r_glBindRenderbuffer_t        BindRenderbuffer;
    r_glRenderbufferStorage_t     RenderbufferStorage;
    r_glFramebufferRenderbuffer_t FramebufferRenderbuffer;
    r_glCheckFramebufferStatus_t  CheckFramebufferStatus;
} r_fbo_procs_t;

extern r_fbo_procs_t r_fbo;

// after QGL_Init (the context is current)
void     R_TBDR_Init(void);
void     R_TBDR_Shutdown(void);
// after QGL_Init and after GLimp_EnableLogging switched the qgl table
void     R_TBDR_InstallDrawHooks(void);

qboolean R_TBDR_HasFramebufferObjects(void);

// R_BeginFrame: the window's pass starts with the next draw
void     R_TBDR_BeginFrame(void);
// the window's clear, if this frame did not draw into the window yet (the draw hooks call it)
void     R_TBDR_EnsureWindowPass(void);
// the bound framebuffer cleared whole: color, depth and stencil, whatever the scissor and the masks
void     R_TBDR_ClearBound(void);
// 0 is the window
void     R_TBDR_BindFramebuffer(GLuint framebuffer);
GLuint   R_TBDR_BoundFramebuffer(void);
// depth and stencil of the bound framebuffer are not needed any more
void     R_TBDR_InvalidateDepthStencil(void);
// RImp_EndFrame, before the swap
void     R_TBDR_EndFrame(void);

#endif
