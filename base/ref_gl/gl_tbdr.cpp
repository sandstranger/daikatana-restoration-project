/*
** GL_TBDR.CPP
**
** Render passes for tile based GPUs, see gl_tbdr.h.
*/
#include "gl_local.h"
#include <SDL3/SDL.h>

r_fbo_procs_t r_fbo;

typedef void (APIENTRY *r_glInvalidateFramebuffer_t)(GLenum target, GLsizei numAttachments, const GLenum *attachments);

static struct
{
    r_glInvalidateFramebuffer_t invalidate;   // glInvalidateFramebuffer or glDiscardFramebufferEXT
    qboolean framebufferObjects;
    qboolean windowPassPending;               // nothing drawn into the window yet this frame
    GLuint boundFramebuffer;
} r_tbdr;

// gl_rmisc.cpp: the screenshot asked for by the "screenshot" command, taken at the end of the frame
void GL_TakePendingScreenShot(void);

/*
** The qgl draw entry points, hooked: the first draw of a frame into the window starts its pass with a clear.
*/
static void     (APIENTRY *tbdr_next_Begin)(GLenum mode);
static void     (APIENTRY *tbdr_next_DrawArrays)(GLenum mode, GLint first, GLsizei count);
static void     (APIENTRY *tbdr_next_DrawElements)(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices);
static void     (APIENTRY *tbdr_next_CallList)(GLuint list);
static void     (APIENTRY *tbdr_next_CallLists)(GLsizei n, GLenum type, const GLvoid *lists);
static void     (APIENTRY *tbdr_next_Clear)(GLbitfield mask);
static void     (APIENTRY *tbdr_next_DrawPixels)(GLsizei width, GLsizei height, GLenum format, GLenum type,
                                                 const GLvoid *pixels);
static void     (APIENTRY *tbdr_next_Bitmap)(GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig,
                                             GLfloat xmove, GLfloat ymove, const GLubyte *bitmap);

static void APIENTRY tbdr_Begin(GLenum mode)
{
    R_TBDR_EnsureWindowPass();
    tbdr_next_Begin(mode);
}

static void APIENTRY tbdr_DrawArrays(GLenum mode, GLint first, GLsizei count)
{
    R_TBDR_EnsureWindowPass();
    tbdr_next_DrawArrays(mode, first, count);
}

static void APIENTRY tbdr_DrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
    R_TBDR_EnsureWindowPass();
    tbdr_next_DrawElements(mode, count, type, indices);
}

static void APIENTRY tbdr_CallList(GLuint list)
{
    R_TBDR_EnsureWindowPass();
    tbdr_next_CallList(list);
}

static void APIENTRY tbdr_CallLists(GLsizei n, GLenum type, const GLvoid *lists)
{
    R_TBDR_EnsureWindowPass();
    tbdr_next_CallLists(n, type, lists);
}

// a clear of the renderer's own (a depth clear before the 3D view, a scissored one) comes after the whole one
static void APIENTRY tbdr_Clear(GLbitfield mask)
{
    R_TBDR_EnsureWindowPass();
    tbdr_next_Clear(mask);
}

static void APIENTRY tbdr_DrawPixels(GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid *pixels)
{
    R_TBDR_EnsureWindowPass();
    tbdr_next_DrawPixels(width, height, format, type, pixels);
}

static void APIENTRY tbdr_Bitmap(GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig, GLfloat xmove,
                                 GLfloat ymove, const GLubyte *bitmap)
{
    R_TBDR_EnsureWindowPass();
    tbdr_next_Bitmap(width, height, xorig, yorig, xmove, ymove, bitmap);
}

#define TBDR_HOOK(name) \
    if (qgl##name != NULL && qgl##name != tbdr_##name) \
    { \
        tbdr_next_##name = qgl##name; \
        qgl##name = tbdr_##name; \
    }

void R_TBDR_InstallDrawHooks(void)
{
    TBDR_HOOK(Begin);
    TBDR_HOOK(DrawArrays);
    TBDR_HOOK(DrawElements);
    TBDR_HOOK(CallList);
    TBDR_HOOK(CallLists);
    TBDR_HOOK(Clear);
    TBDR_HOOK(DrawPixels);
    TBDR_HOOK(Bitmap);
}

/*
** Entry points
*/
static void *R_TBDR_GetProc(const char *core, const char *ext)
{
    void *proc = QGL_GetProcAddress(core);
    if (proc == NULL && ext != NULL)
        proc = QGL_GetProcAddress(ext);
    return proc;
}

void R_TBDR_Init(void)
{
    memset(&r_tbdr, 0, sizeof(r_tbdr));
    memset(&r_fbo, 0, sizeof(r_fbo));

    r_fbo.GenFramebuffers = (r_glGenFramebuffers_t)R_TBDR_GetProc("glGenFramebuffers", "glGenFramebuffersEXT");
    r_fbo.DeleteFramebuffers = (r_glDeleteFramebuffers_t)R_TBDR_GetProc("glDeleteFramebuffers", "glDeleteFramebuffersEXT");
    r_fbo.BindFramebuffer = (r_glBindFramebuffer_t)R_TBDR_GetProc("glBindFramebuffer", "glBindFramebufferEXT");
    r_fbo.FramebufferTexture2D = (r_glFramebufferTexture2D_t)R_TBDR_GetProc("glFramebufferTexture2D",
                                                                            "glFramebufferTexture2DEXT");
    r_fbo.GenRenderbuffers = (r_glGenRenderbuffers_t)R_TBDR_GetProc("glGenRenderbuffers", "glGenRenderbuffersEXT");
    r_fbo.DeleteRenderbuffers = (r_glDeleteRenderbuffers_t)R_TBDR_GetProc("glDeleteRenderbuffers",
                                                                          "glDeleteRenderbuffersEXT");
    r_fbo.BindRenderbuffer = (r_glBindRenderbuffer_t)R_TBDR_GetProc("glBindRenderbuffer", "glBindRenderbufferEXT");
    r_fbo.RenderbufferStorage = (r_glRenderbufferStorage_t)R_TBDR_GetProc("glRenderbufferStorage",
                                                                          "glRenderbufferStorageEXT");
    r_fbo.FramebufferRenderbuffer = (r_glFramebufferRenderbuffer_t)R_TBDR_GetProc("glFramebufferRenderbuffer",
                                                                                  "glFramebufferRenderbufferEXT");
    r_fbo.CheckFramebufferStatus = (r_glCheckFramebufferStatus_t)R_TBDR_GetProc("glCheckFramebufferStatus",
                                                                                "glCheckFramebufferStatusEXT");
    r_tbdr.framebufferObjects = r_fbo.GenFramebuffers && r_fbo.DeleteFramebuffers && r_fbo.BindFramebuffer &&
        r_fbo.FramebufferTexture2D && r_fbo.GenRenderbuffers && r_fbo.DeleteRenderbuffers &&
        r_fbo.BindRenderbuffer && r_fbo.RenderbufferStorage && r_fbo.FramebufferRenderbuffer &&
        r_fbo.CheckFramebufferStatus;

#ifdef __ANDROID__
    /* gl4es and NG-GL4ES export both (they draw their pending begin/end batch first and pass the hint on to the
       GLES driver or ANGLE). Taken from the GL library SDL was given, not through glad: desktop GL lists them
       under an extension gl4es does not advertise. */
    r_tbdr.invalidate = (r_glInvalidateFramebuffer_t)SDL_GL_GetProcAddress("glInvalidateFramebuffer");
    if (r_tbdr.invalidate == NULL)
        r_tbdr.invalidate = (r_glInvalidateFramebuffer_t)SDL_GL_GetProcAddress("glDiscardFramebufferEXT");
#else
    r_tbdr.invalidate = (r_glInvalidateFramebuffer_t)QGL_GetProcAddress("glInvalidateFramebuffer");
#endif

    ri.Con_Printf(PRINT_ALL, "...render passes: window cleared at the first draw, depth/stencil %s, FBO %s\n",
        r_tbdr.invalidate ? "invalidated" : "left to the driver",
        r_tbdr.framebufferObjects ? "available" : "unavailable");

    R_TBDR_InstallDrawHooks();
}

void R_TBDR_Shutdown(void)
{
    r_tbdr.boundFramebuffer = 0;
    r_tbdr.windowPassPending = false;
}

qboolean R_TBDR_HasFramebufferObjects(void)
{
    return r_tbdr.framebufferObjects;
}

/*
** Passes
*/
void R_TBDR_BeginFrame(void)
{
    // the window is bound at the start of a frame (the previous one ended there)
    if (r_tbdr.boundFramebuffer != 0)
        R_TBDR_BindFramebuffer(0);
    r_tbdr.windowPassPending = true;
}

void R_TBDR_ClearBound(void)
{
    GLboolean scissor;
    GLboolean colorMask[4];
    GLboolean depthMask;
    GLint stencilMask;
    GLfloat clearColor[4];
    GLfloat clearDepth;
    GLint clearStencil;

    // the whole framebuffer whatever the draw state is: the pass then starts without a load
    scissor = qglIsEnabled(GL_SCISSOR_TEST);
    qglGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
    qglGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    qglGetIntegerv(GL_STENCIL_WRITEMASK, &stencilMask);
    qglGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
    qglGetFloatv(GL_DEPTH_CLEAR_VALUE, &clearDepth);
    qglGetIntegerv(GL_STENCIL_CLEAR_VALUE, &clearStencil);

    if (scissor)
        qglDisable(GL_SCISSOR_TEST);
    qglColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    qglDepthMask(GL_TRUE);
    qglStencilMask(~0u);
    qglClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    qglClearDepth(1.0);
    qglClearStencil(0);

    (tbdr_next_Clear ? tbdr_next_Clear : qglClear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    qglClearStencil(clearStencil);
    qglClearDepth(clearDepth);
    qglClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    qglStencilMask((GLuint)stencilMask);
    qglDepthMask(depthMask);
    qglColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
    if (scissor)
        qglEnable(GL_SCISSOR_TEST);
}

void R_TBDR_EnsureWindowPass(void)
{
    if (!r_tbdr.windowPassPending || r_tbdr.boundFramebuffer != 0)
        return;
    r_tbdr.windowPassPending = false;
    R_TBDR_ClearBound();
}

void R_TBDR_BindFramebuffer(GLuint framebuffer)
{
    if (!r_tbdr.framebufferObjects || r_tbdr.boundFramebuffer == framebuffer)
        return;
    r_fbo.BindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    r_tbdr.boundFramebuffer = framebuffer;
}

GLuint R_TBDR_BoundFramebuffer(void)
{
    return r_tbdr.boundFramebuffer;
}

void R_TBDR_InvalidateDepthStencil(void)
{
    static const GLenum window[] = { GL_DEPTH, GL_STENCIL };
    static const GLenum offscreen[] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };

    if (r_tbdr.invalidate == NULL)
        return;
    r_tbdr.invalidate(GL_FRAMEBUFFER, 2, r_tbdr.boundFramebuffer == 0 ? window : offscreen);
}

void R_TBDR_EndFrame(void)
{
    if (r_tbdr.boundFramebuffer != 0)
        R_TBDR_BindFramebuffer(0);

    // a frame that drew nothing still shows a defined picture
    R_TBDR_EnsureWindowPass();

    GL_TakePendingScreenShot();

    R_TBDR_InvalidateDepthStencil();
}
