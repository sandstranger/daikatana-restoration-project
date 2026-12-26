#include "gl_local.h"
#include <SDL3/SDL.h>
#include <string.h>

/* Some legacy OpenGL headers used by Daikatana do not expose the OpenGL 1.2
 * GL_CLAMP_TO_EDGE enum even though a 2.1 context supports it. */
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

/* GLSL bloom for the legacy OpenGL 2.1 renderer. */

typedef unsigned int GLuintBloom;
typedef unsigned int GLenumBloom;
typedef int GLintBloom;
typedef int GLsizeiBloom;
typedef char GLcharBloom;
typedef float GLfloatBloom;

typedef GLuintBloom (APIENTRY *PFNGLCREATESHADERPROC)(GLenumBloom);
typedef void (APIENTRY *PFNGLSHADERSOURCEPROC)(GLuintBloom, GLsizeiBloom, const GLcharBloom * const *, const GLintBloom *);
typedef void (APIENTRY *PFNGLCOMPILESHADERPROC)(GLuintBloom);
typedef void (APIENTRY *PFNGLGETSHADERIVPROC)(GLuintBloom, GLenumBloom, GLintBloom *);
typedef void (APIENTRY *PFNGLGETSHADERINFOLOGPROC)(GLuintBloom, GLsizeiBloom, GLsizeiBloom *, GLcharBloom *);
typedef void (APIENTRY *PFNGLDELETESHADERPROC)(GLuintBloom);
typedef GLuintBloom (APIENTRY *PFNGLCREATEPROGRAMPROC)(void);
typedef void (APIENTRY *PFNGLATTACHSHADERPROC)(GLuintBloom, GLuintBloom);
typedef void (APIENTRY *PFNGLLINKPROGRAMPROC)(GLuintBloom);
typedef void (APIENTRY *PFNGLGETPROGRAMIVPROC)(GLuintBloom, GLenumBloom, GLintBloom *);
typedef void (APIENTRY *PFNGLGETPROGRAMINFOLOGPROC)(GLuintBloom, GLsizeiBloom, GLsizeiBloom *, GLcharBloom *);
typedef void (APIENTRY *PFNGLDELETEPROGRAMPROC)(GLuintBloom);
typedef void (APIENTRY *PFNGLUSEPROGRAMPROC)(GLuintBloom);
typedef GLintBloom (APIENTRY *PFNGLGETUNIFORMLOCATIONPROC)(GLuintBloom, const GLcharBloom *);
typedef void (APIENTRY *PFNGLUNIFORM1IPROC)(GLintBloom, GLintBloom);
typedef void (APIENTRY *PFNGLUNIFORM1FPROC)(GLintBloom, GLfloatBloom);
typedef void (APIENTRY *PFNGLUNIFORM2FPROC)(GLintBloom, GLfloatBloom, GLfloatBloom);

enum
{
    GL_COMPILE_STATUS_BLOOM = 0x8B81,
    GL_LINK_STATUS_BLOOM = 0x8B82,
    GL_INFO_LOG_LENGTH_BLOOM = 0x8B84,
    GL_VERTEX_SHADER_BLOOM = 0x8B31,
    GL_FRAGMENT_SHADER_BLOOM = 0x8B30
};

static PFNGLCREATESHADERPROC pglCreateShader;
static PFNGLSHADERSOURCEPROC pglShaderSource;
static PFNGLCOMPILESHADERPROC pglCompileShader;
static PFNGLGETSHADERIVPROC pglGetShaderiv;
static PFNGLGETSHADERINFOLOGPROC pglGetShaderInfoLog;
static PFNGLDELETESHADERPROC pglDeleteShader;
static PFNGLCREATEPROGRAMPROC pglCreateProgram;
static PFNGLATTACHSHADERPROC pglAttachShader;
static PFNGLLINKPROGRAMPROC pglLinkProgram;
static PFNGLGETPROGRAMIVPROC pglGetProgramiv;
static PFNGLGETPROGRAMINFOLOGPROC pglGetProgramInfoLog;
static PFNGLDELETEPROGRAMPROC pglDeleteProgram;
static PFNGLUSEPROGRAMPROC pglUseProgram;
static PFNGLGETUNIFORMLOCATIONPROC pglGetUniformLocation;
static PFNGLUNIFORM1IPROC pglUniform1i;
static PFNGLUNIFORM1FPROC pglUniform1f;
static PFNGLUNIFORM2FPROC pglUniform2f;

static GLuintBloom bloomSceneTexture;
static GLuintBloom bloomBrightTexture;
static GLuintBloom bloomEffectTexture;
static GLuintBloom bloomPingTexture;
static GLuintBloom bloomCompositeProgram;
static GLuintBloom bloomExtractProgram;
static GLuintBloom bloomBlurProgram;
static int bloomWidth;
static int bloomHeight;
static int bloomSampleWidth;
static int bloomSampleHeight;
static qboolean bloomAvailable;
static GLintBloom bloomTextureUniform;
static GLintBloom bloomExtractTextureUniform;
static GLintBloom bloomExtractDownsampleTexelUniform;
static GLintBloom bloomExtractThresholdUniform;
static GLintBloom bloomIntensityUniform;
static GLintBloom bloomSaturationUniform;
static GLintBloom bloomBlurTextureUniform;
static GLintBloom bloomBlurDirUniform;

static cvar_t *bloomCvar;
static cvar_t *bloomIntensityCvar;
static cvar_t *bloomThresholdCvar;
static cvar_t *bloomSaturationCvar;
static cvar_t *bloomDebugCvar;

static const char *bloomVertexShader =
    "#version 120\n"
    "varying vec2 vTexCoord;\n"
    "void main() {\n"
    "    gl_Position = gl_Vertex;\n"
    "    vTexCoord = gl_MultiTexCoord0.st;\n"
    "}\n";

static const char *bloomCompositeShader =
    "#version 120\n"
    "uniform sampler2D uBloom;\n"
    "uniform float uIntensity;\n"
    "uniform float uSaturation;\n"
    "varying vec2 vTexCoord;\n"
    "\n"
    "void main() {\n"
    "    vec3 bloom = texture2D(uBloom, vTexCoord).rgb;\n"
    "    float luma = dot(bloom, vec3(0.2126, 0.7152, 0.0722));\n"
    "    bloom = mix(vec3(luma), bloom, clamp(uSaturation, 0.0, 1.0));\n"
    "    bloom *= 1.50 * uIntensity;\n"
    "    gl_FragColor = vec4(bloom, 1.0);\n"
    "}\n";

static const char *bloomExtractShader =
    "#version 120\n"
    "uniform sampler2D uScene;\n"
    "uniform vec2 uDownsampleTexel;\n"
    "uniform float uThreshold;\n"
    "varying vec2 vTexCoord;\n"
    "\n"
    "void main() {\n"
    "    vec2 d = uDownsampleTexel * 0.50;\n"
    "    vec3 c0 = texture2D(uScene, vTexCoord + vec2(-d.x, -d.y)).rgb;\n"
    "    vec3 c1 = texture2D(uScene, vTexCoord + vec2( d.x, -d.y)).rgb;\n"
    "    vec3 c2 = texture2D(uScene, vTexCoord + vec2(-d.x,  d.y)).rgb;\n"
    "    vec3 c3 = texture2D(uScene, vTexCoord + vec2( d.x,  d.y)).rgb;\n"
    "    vec3 c = (c0 + c1 + c2 + c3) * 0.25;\n"
    "    float lum = max(max(c.r, c.g), c.b);\n"
    "    float knee = max(0.18, uThreshold * 0.45);\n"
    "    float soft = smoothstep(uThreshold - knee, uThreshold + knee, lum);\n"
    "    gl_FragColor = vec4(c * soft, 1.0);\n"
    "}\n";

static const char *bloomBlurShader =
    "#version 120\n"
    "uniform sampler2D uBloom;\n"
    "uniform vec2 uDir;\n"
    "varying vec2 vTexCoord;\n"
    "\n"
    "void main() {\n"
    "    float w0 = 0.164000;\n"
    "    float w1 = 0.148000;\n"
    "    float w2 = 0.108000;\n"
    "    float w3 = 0.068000;\n"
    "    float w4 = 0.034000;\n"
    "    vec2 stepDir = uDir * 1.55;\n"
    "    vec3 sum = texture2D(uBloom, vTexCoord).rgb * w0;\n"
    "    sum += texture2D(uBloom, vTexCoord + stepDir * 1.0).rgb * w1;\n"
    "    sum += texture2D(uBloom, vTexCoord - stepDir * 1.0).rgb * w1;\n"
    "    sum += texture2D(uBloom, vTexCoord + stepDir * 2.0).rgb * w2;\n"
    "    sum += texture2D(uBloom, vTexCoord - stepDir * 2.0).rgb * w2;\n"
    "    sum += texture2D(uBloom, vTexCoord + stepDir * 3.0).rgb * w3;\n"
    "    sum += texture2D(uBloom, vTexCoord - stepDir * 3.0).rgb * w3;\n"
    "    sum += texture2D(uBloom, vTexCoord + stepDir * 4.0).rgb * w4;\n"
    "    sum += texture2D(uBloom, vTexCoord - stepDir * 4.0).rgb * w4;\n"
    "    gl_FragColor = vec4(sum, 1.0);\n"
    "}\n";

static void *BloomProc(const char *name)
{
    return QGL_GetProcAddress(name);
}

static qboolean BloomLoadProcs(void)
{
    pglCreateShader = (PFNGLCREATESHADERPROC)BloomProc("glCreateShader");
    pglShaderSource = (PFNGLSHADERSOURCEPROC)BloomProc("glShaderSource");
    pglCompileShader = (PFNGLCOMPILESHADERPROC)BloomProc("glCompileShader");
    pglGetShaderiv = (PFNGLGETSHADERIVPROC)BloomProc("glGetShaderiv");
    pglGetShaderInfoLog = (PFNGLGETSHADERINFOLOGPROC)BloomProc("glGetShaderInfoLog");
    pglDeleteShader = (PFNGLDELETESHADERPROC)BloomProc("glDeleteShader");
    pglCreateProgram = (PFNGLCREATEPROGRAMPROC)BloomProc("glCreateProgram");
    pglAttachShader = (PFNGLATTACHSHADERPROC)BloomProc("glAttachShader");
    pglLinkProgram = (PFNGLLINKPROGRAMPROC)BloomProc("glLinkProgram");
    pglGetProgramiv = (PFNGLGETPROGRAMIVPROC)BloomProc("glGetProgramiv");
    pglGetProgramInfoLog = (PFNGLGETPROGRAMINFOLOGPROC)BloomProc("glGetProgramInfoLog");
    pglDeleteProgram = (PFNGLDELETEPROGRAMPROC)BloomProc("glDeleteProgram");
    pglUseProgram = (PFNGLUSEPROGRAMPROC)BloomProc("glUseProgram");
    pglGetUniformLocation = (PFNGLGETUNIFORMLOCATIONPROC)BloomProc("glGetUniformLocation");
    pglUniform1i = (PFNGLUNIFORM1IPROC)BloomProc("glUniform1i");
    pglUniform1f = (PFNGLUNIFORM1FPROC)BloomProc("glUniform1f");
    pglUniform2f = (PFNGLUNIFORM2FPROC)BloomProc("glUniform2f");

    return pglCreateShader && pglShaderSource && pglCompileShader && pglGetShaderiv &&
           pglGetShaderInfoLog && pglDeleteShader && pglCreateProgram && pglAttachShader &&
           pglLinkProgram && pglGetProgramiv && pglGetProgramInfoLog && pglDeleteProgram &&
           pglUseProgram && pglGetUniformLocation && pglUniform1i && pglUniform1f &&
           pglUniform2f;
}

static GLuintBloom BloomCompileShader(GLenumBloom type, const char *source)
{
    GLuintBloom shader;
    GLintBloom ok;
    GLintBloom logLength;
    char log[2048];
    const char *sources[1];

    shader = pglCreateShader(type);
    if (!shader)
        return 0;

    sources[0] = source;
    pglShaderSource(shader, 1, sources, NULL);
    pglCompileShader(shader);
    pglGetShaderiv(shader, GL_COMPILE_STATUS_BLOOM, &ok);
    if (ok)
        return shader;

    pglGetShaderiv(shader, GL_INFO_LOG_LENGTH_BLOOM, &logLength);
    if (logLength <= 0)
        logLength = 1;
    if (logLength > (GLintBloom)sizeof(log))
        logLength = (GLintBloom)sizeof(log);
    memset(log, 0, sizeof(log));
    pglGetShaderInfoLog(shader, logLength, NULL, log);
    ri.Con_Printf(PRINT_ALL, "Bloom shader compile failed: %s\n", log);
    pglDeleteShader(shader);
    return 0;
}

static GLuintBloom BloomCreateProgram(const char *fragmentSource)
{
    GLuintBloom vertex;
    GLuintBloom fragment;
    GLuintBloom program;
    GLintBloom ok;
    GLintBloom logLength;
    char log[2048];

    vertex = BloomCompileShader(GL_VERTEX_SHADER_BLOOM, bloomVertexShader);
    if (!vertex)
        return 0;

    fragment = BloomCompileShader(GL_FRAGMENT_SHADER_BLOOM, fragmentSource);
    if (!fragment)
    {
        pglDeleteShader(vertex);
        return 0;
    }

    program = pglCreateProgram();
    if (!program)
    {
        pglDeleteShader(vertex);
        pglDeleteShader(fragment);
        return 0;
    }

    pglAttachShader(program, vertex);
    pglAttachShader(program, fragment);
    pglLinkProgram(program);
    pglDeleteShader(vertex);
    pglDeleteShader(fragment);

    pglGetProgramiv(program, GL_LINK_STATUS_BLOOM, &ok);
    if (ok)
        return program;

    pglGetProgramiv(program, GL_INFO_LOG_LENGTH_BLOOM, &logLength);
    if (logLength <= 0)
        logLength = 1;
    if (logLength > (GLintBloom)sizeof(log))
        logLength = (GLintBloom)sizeof(log);
    memset(log, 0, sizeof(log));
    pglGetProgramInfoLog(program, logLength, NULL, log);
    ri.Con_Printf(PRINT_ALL, "Bloom program link failed: %s\n", log);
    pglDeleteProgram(program);
    return 0;
}

/*
** The bloom draws on tile based GPUs without reading the window back: the world view is drawn into a framebuffer
** of its own (the scene: color texture + depth renderbuffer, cleared whole when bound, its depth invalidated
** when the view is done), the bright pass and the two blur passes go to half size framebuffers, each cleared when
** bound (on GLES the first two are RGB565: the blur after them averages nine texels, their dithering is gone; the
** last one, enlarged and added to the picture, keeps its 8 bits), and the window gets the scene and the bloom over the view's rectangle as its first draws (its clear
** comes with them, gl_tbdr.cpp). The old code copied the window to textures four times a frame
** (glCopyTexSubImage2D): each copy ended the render pass, stored the whole window and loaded it back.
*/
static GLuint bloomSceneFramebuffer;
static GLuint bloomSceneDepth;
static GLuint bloomBrightFramebuffer;
static GLuint bloomEffectFramebuffer;
static GLuint bloomPingFramebuffer;

static void BloomDeleteTexture(GLuintBloom *texture)
{
    if (*texture)
    {
        qglDeleteTextures(1, texture);
        *texture = 0;
    }
}

static void BloomDeleteFramebuffer(GLuint *framebuffer)
{
    if (*framebuffer)
    {
        if (R_TBDR_BoundFramebuffer() == *framebuffer)
            R_TBDR_BindFramebuffer(0);
        r_fbo.DeleteFramebuffers(1, framebuffer);
        *framebuffer = 0;
    }
}

static void BloomDestroyTargets(void)
{
    if (R_TBDR_HasFramebufferObjects())
    {
        BloomDeleteFramebuffer(&bloomSceneFramebuffer);
        BloomDeleteFramebuffer(&bloomBrightFramebuffer);
        BloomDeleteFramebuffer(&bloomEffectFramebuffer);
        BloomDeleteFramebuffer(&bloomPingFramebuffer);
        if (bloomSceneDepth)
        {
            r_fbo.DeleteRenderbuffers(1, &bloomSceneDepth);
            bloomSceneDepth = 0;
        }
    }
    BloomDeleteTexture(&bloomSceneTexture);
    BloomDeleteTexture(&bloomBrightTexture);
    BloomDeleteTexture(&bloomEffectTexture);
    BloomDeleteTexture(&bloomPingTexture);
    bloomWidth = 0;
    bloomHeight = 0;
    bloomSampleWidth = 0;
    bloomSampleHeight = 0;
}

// half the bytes: two a pixel (GLES dithers into it, GL_DITHER is on by default). Desktop GL keeps its RGBA.
static GLuintBloom BloomCreateTexture(int width, int height, qboolean half)
{
    GLuintBloom texture;

    qglGenTextures(1, &texture);
    qglBindTexture(GL_TEXTURE_2D, texture);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
#ifdef __ANDROID__
    if (half)
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGB565, width, height, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, NULL);
    else
#endif
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    (void)half;
    qglBindTexture(GL_TEXTURE_2D, 0);

    return texture;
}

// a framebuffer drawing into texture (and depth when given); 0 when the driver does not take it
static GLuint BloomCreateFramebuffer(GLuintBloom texture, GLuint depth)
{
    GLuint framebuffer = 0;
    GLenum status;

    r_fbo.GenFramebuffers(1, &framebuffer);
    R_TBDR_BindFramebuffer(framebuffer);
    r_fbo.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    if (depth)
        r_fbo.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
    status = r_fbo.CheckFramebufferStatus(GL_FRAMEBUFFER);
    R_TBDR_BindFramebuffer(0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        ri.Con_Printf(PRINT_ALL, "Bloom framebuffer incomplete (0x%x)\n", (unsigned)status);
        r_fbo.DeleteFramebuffers(1, &framebuffer);
        return 0;
    }
    return framebuffer;
}

static int BloomSampleDimension(int value, int limit)
{
    int result;

    result = value;
    if (result < 64)
        result = 64;
    if (result > limit)
        result = limit;
    return result;
}

static qboolean BloomCreateTargets(int width, int height)
{
    float scale;

    BloomDestroyTargets();

    if (!R_TBDR_HasFramebufferObjects())
        return false;

    /* Match the Yamagi/Quake bloom layout: work at half resolution. */
    scale = 0.5f;

    bloomWidth = width;
    bloomHeight = height;
    bloomSampleWidth = BloomSampleDimension((int)(width * scale + 0.5f), width);
    bloomSampleHeight = BloomSampleDimension((int)(height * scale + 0.5f), height);

    bloomSceneTexture = BloomCreateTexture(bloomWidth, bloomHeight, false);
    bloomBrightTexture = BloomCreateTexture(bloomSampleWidth, bloomSampleHeight, true);
    bloomPingTexture = BloomCreateTexture(bloomSampleWidth, bloomSampleHeight, true);
    bloomEffectTexture = BloomCreateTexture(bloomSampleWidth, bloomSampleHeight, false);

    if (bloomSceneTexture && bloomBrightTexture && bloomEffectTexture && bloomPingTexture)
    {
        // 24 bit depth, as the window's
        r_fbo.GenRenderbuffers(1, &bloomSceneDepth);
        r_fbo.BindRenderbuffer(GL_RENDERBUFFER, bloomSceneDepth);
        r_fbo.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, bloomWidth, bloomHeight);
        r_fbo.BindRenderbuffer(GL_RENDERBUFFER, 0);
        bloomSceneFramebuffer = BloomCreateFramebuffer(bloomSceneTexture, bloomSceneDepth);
        bloomBrightFramebuffer = BloomCreateFramebuffer(bloomBrightTexture, 0);
        bloomEffectFramebuffer = BloomCreateFramebuffer(bloomEffectTexture, 0);
        bloomPingFramebuffer = BloomCreateFramebuffer(bloomPingTexture, 0);
    }

    /* Target creation binds textures directly rather than through GL_Bind(). */
    gl_state.nTexnum[0] = -1;
    gl_state.nTexEnv[0] = -1;
    gl_state.nTMU = 0;

    if (!bloomSceneFramebuffer || !bloomBrightFramebuffer || !bloomEffectFramebuffer || !bloomPingFramebuffer)
    {
        BloomDestroyTargets();
        return false;
    }

    return true;
}

static void BloomSetOrtho(void)
{
    qglMatrixMode(GL_PROJECTION);
    qglPushMatrix();
    qglLoadIdentity();
    qglMatrixMode(GL_MODELVIEW);
    qglPushMatrix();
    qglLoadIdentity();
}

static void BloomRestoreOrtho(void)
{
    qglMatrixMode(GL_MODELVIEW);
    qglPopMatrix();
    qglMatrixMode(GL_PROJECTION);
    qglPopMatrix();
    qglMatrixMode(GL_MODELVIEW);
}

// the whole viewport, showing the texture's [s0,s1] x [t0,t1]
static void BloomDrawQuadRect(float s0, float t0, float s1, float t1)
{
    qglBegin(GL_QUADS);
    qglTexCoord2f(s0, t0); qglVertex2f(-1.0f, -1.0f);
    qglTexCoord2f(s1, t0); qglVertex2f( 1.0f, -1.0f);
    qglTexCoord2f(s1, t1); qglVertex2f( 1.0f,  1.0f);
    qglTexCoord2f(s0, t1); qglVertex2f(-1.0f,  1.0f);
    qglEnd();
}

static void BloomDrawQuad(void)
{
    BloomDrawQuadRect(0.0f, 0.0f, 1.0f, 1.0f);
}

void R_BloomSetCvars(cvar_t *bloom, cvar_t *intensity, cvar_t *threshold, cvar_t *saturation)
{
    bloomCvar = bloom;
    bloomIntensityCvar = intensity;
    bloomThresholdCvar = threshold;
    bloomSaturationCvar = saturation;
}

void R_BloomSetDebugCvar(cvar_t *debug)
{
    bloomDebugCvar = debug;
}

void R_BloomInit(void)
{
    bloomAvailable = false;

    if (!R_TBDR_HasFramebufferObjects())
    {
        ri.Con_Printf(PRINT_ALL, "...GLSL bloom unavailable (no framebuffer objects)\n");
        return;
    }

    if (!BloomLoadProcs())
    {
        ri.Con_Printf(PRINT_ALL, "...GLSL bloom unavailable (shader entry points missing)\n");
        return;
    }

    bloomCompositeProgram = BloomCreateProgram(bloomCompositeShader);
    bloomExtractProgram = BloomCreateProgram(bloomExtractShader);
    bloomBlurProgram = BloomCreateProgram(bloomBlurShader);
    if (!bloomCompositeProgram || !bloomExtractProgram || !bloomBlurProgram)
    {
        R_BloomShutdown();
        return;
    }

    bloomTextureUniform = pglGetUniformLocation(bloomCompositeProgram, "uBloom");
    bloomIntensityUniform = pglGetUniformLocation(bloomCompositeProgram, "uIntensity");
    bloomSaturationUniform = pglGetUniformLocation(bloomCompositeProgram, "uSaturation");

    bloomExtractTextureUniform = pglGetUniformLocation(bloomExtractProgram, "uScene");
    bloomExtractDownsampleTexelUniform = pglGetUniformLocation(bloomExtractProgram, "uDownsampleTexel");
    bloomExtractThresholdUniform = pglGetUniformLocation(bloomExtractProgram, "uThreshold");
    bloomBlurTextureUniform = pglGetUniformLocation(bloomBlurProgram, "uBloom");
    bloomBlurDirUniform = pglGetUniformLocation(bloomBlurProgram, "uDir");

    if (bloomTextureUniform < 0 || bloomIntensityUniform < 0 ||
        bloomSaturationUniform < 0 || bloomExtractTextureUniform < 0 ||
        bloomExtractDownsampleTexelUniform < 0 || bloomExtractThresholdUniform < 0 ||
        bloomBlurTextureUniform < 0 ||
        bloomBlurDirUniform < 0)
    {
        R_BloomShutdown();
        return;
    }

    // the targets are made the first time the bloom is on (R_BloomBeginScene): no memory for them while it is off
    bloomAvailable = true;
    ri.Con_Printf(PRINT_ALL, "...GLSL bloom enabled (framebuffer objects)\n");
}

void R_BloomShutdown(void)
{
    BloomDestroyTargets();

    if (bloomCompositeProgram)
        pglDeleteProgram(bloomCompositeProgram);
    if (bloomExtractProgram)
        pglDeleteProgram(bloomExtractProgram);
    if (bloomBlurProgram)
        pglDeleteProgram(bloomBlurProgram);
    bloomCompositeProgram = 0;
    bloomExtractProgram = 0;
    bloomBlurProgram = 0;
    bloomAvailable = false;
}

// the view's rectangle in the window (GL's bottom-left origin), from the refdef the world view drew
static refdef_t bloomView;

qboolean R_BloomBeginScene(refdef_t *fd)
{
    if (!bloomAvailable || !bloomCompositeProgram || !bloomExtractProgram || !bloomBlurProgram ||
        !bloomCvar || !bloomIntensityCvar || !bloomThresholdCvar || !bloomSaturationCvar ||
        !vid.width || !vid.height || !bloomCvar->value || r_norefresh->value || fd == NULL)
    {
        // off: its memory too
        if (bloomSceneFramebuffer && bloomCvar && !bloomCvar->value)
            BloomDestroyTargets();
        return false;
    }

    /* Cinematic and no-world-model views are not normal 3D frames. */
    if (fd->rdflags & (RDF_NOWORLDMODEL | RDF_LETTERBOX))
        return false;

    if (gl_drawbuffer == NULL || stricmp(gl_drawbuffer->string, "GL_BACK") != 0)
        return false;

    if (gl_state.stereo_enabled)
        return false;

    if ((int)vid.width != bloomWidth || (int)vid.height != bloomHeight || !bloomSceneFramebuffer)
    {
        if (!BloomCreateTargets(vid.width, vid.height))
        {
            bloomAvailable = false;
            ri.Con_Printf(PRINT_ALL, "Bloom disabled: its framebuffers could not be made\n");
            return false;
        }
    }

    bloomView = *fd;

    // the world view's pass: cleared whole, nothing loaded
    R_TBDR_BindFramebuffer(bloomSceneFramebuffer);
    R_TBDR_ClearBound();
    return true;
}

void R_BloomEndScene(void)
{
    int width;
    int height;
    float intensity;
    float threshold;
    float saturation;
    int viewX, viewY, viewWidth, viewHeight;
    float s0, t0, s1, t1;

    width = vid.width;
    height = vid.height;

    // the view's depth is done with: never stored
    R_TBDR_InvalidateDepthStencil();

    // the savegame picture, if asked for: the scene without the bloom, read from its own framebuffer, not the window
    R_TakePendingSavegameShot();

    intensity = bloomIntensityCvar->value;
    threshold = bloomThresholdCvar->value;
    saturation = bloomSaturationCvar->value;
    if (intensity < 0.0f) intensity = 0.0f;
    if (intensity > 4.0f) intensity = 4.0f;
    if (threshold < 0.05f) threshold = 0.05f;
    if (threshold > 0.95f) threshold = 0.95f;
    if (saturation < 0.0f) saturation = 0.0f;
    if (saturation > 1.0f) saturation = 1.0f;

    qglDisable(GL_DEPTH_TEST);
    qglDisable(GL_CULL_FACE);
    qglDisable(GL_ALPHA_TEST);
    qglDisable(GL_BLEND);
    qglDisable(GL_SCISSOR_TEST);
    qglDisable(GL_FOG);
    qglEnable(GL_TEXTURE_2D);
    qglColor4f(1, 1, 1, 1);

    BloomSetOrtho();

    /* Always render and sample through texture unit 0. SGIS multitexture is
       optional in this renderer and is only used to select the legacy unit. */
    if (qglSelectTextureSGIS)
        qglSelectTextureSGIS(GL_TEXTURE0_SGIS);
    gl_state.nTMU = 0;
    qglEnable(GL_TEXTURE_2D);

    /* Bright pass: the scene -> half-resolution bright texture. */
    R_TBDR_BindFramebuffer(bloomBrightFramebuffer);
    R_TBDR_ClearBound();
    qglViewport(0, 0, bloomSampleWidth, bloomSampleHeight);
    qglBindTexture(GL_TEXTURE_2D, bloomSceneTexture);
    pglUseProgram(bloomExtractProgram);
    pglUniform1i(bloomExtractTextureUniform, 0);
    pglUniform2f(bloomExtractDownsampleTexelUniform,
                 1.0f / (float)width, 1.0f / (float)height);
    pglUniform1f(bloomExtractThresholdUniform, threshold);
    BloomDrawQuad();

    /* Horizontal Gaussian blur: bright -> ping. */
    R_TBDR_BindFramebuffer(bloomPingFramebuffer);
    R_TBDR_ClearBound();
    qglBindTexture(GL_TEXTURE_2D, bloomBrightTexture);
    pglUseProgram(bloomBlurProgram);
    pglUniform1i(bloomBlurTextureUniform, 0);
    pglUniform2f(bloomBlurDirUniform,
                 1.0f / (float)bloomSampleWidth, 0.0f);
    BloomDrawQuad();

    /* Vertical Gaussian blur: ping -> the bloom added to the picture. */
    R_TBDR_BindFramebuffer(bloomEffectFramebuffer);
    R_TBDR_ClearBound();
    qglBindTexture(GL_TEXTURE_2D, bloomPingTexture);
    pglUniform2f(bloomBlurDirUniform,
                 0.0f, 1.0f / (float)bloomSampleHeight);
    BloomDrawQuad();
    pglUseProgram(0);

    /* The window: the scene over the view's rectangle (the first draw of the window's pass, which starts with its
       clear), then the blurred bright image added over it. */
    R_TBDR_BindFramebuffer(0);

    viewX = bloomView.x;
    viewWidth = bloomView.width;
    viewHeight = bloomView.height;
    viewY = height - bloomView.y - bloomView.height;
    if (viewX < 0) viewX = 0;
    if (viewY < 0) viewY = 0;
    if (viewWidth > width - viewX) viewWidth = width - viewX;
    if (viewHeight > height - viewY) viewHeight = height - viewY;
    if (viewWidth <= 0 || viewHeight <= 0)
    {
        viewX = viewY = 0;
        viewWidth = width;
        viewHeight = height;
    }
    s0 = (float)viewX / (float)width;
    s1 = (float)(viewX + viewWidth) / (float)width;
    t0 = (float)viewY / (float)height;
    t1 = (float)(viewY + viewHeight) / (float)height;

    qglViewport(viewX, viewY, viewWidth, viewHeight);
    qglEnable(GL_TEXTURE_2D);
    qglBindTexture(GL_TEXTURE_2D, bloomSceneTexture);
    qglTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    qglColor4f(1, 1, 1, 1);
    BloomDrawQuadRect(s0, t0, s1, t1);

    /* Add the blurred bright image over the scene. */
    if (bloomDebugCvar && bloomDebugCvar->value)
    {
        qglEnable(GL_TEXTURE_2D);
        qglBindTexture(GL_TEXTURE_2D, bloomEffectTexture);
        qglTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        qglColor4f(1, 1, 1, 1);
        BloomDrawQuadRect(s0, t0, s1, t1);
    }
    else
    {
        qglEnable(GL_TEXTURE_2D);
        qglBindTexture(GL_TEXTURE_2D, bloomEffectTexture);
        qglEnable(GL_BLEND);
        qglBlendFunc(GL_ONE, GL_ONE);

        pglUseProgram(bloomCompositeProgram);
        pglUniform1i(bloomTextureUniform, 0);
        pglUniform1f(bloomIntensityUniform, intensity);
        pglUniform1f(bloomSaturationUniform, saturation);
        BloomDrawQuadRect(s0, t0, s1, t1);
        pglUseProgram(0);
    }

    qglDisable(GL_BLEND);
    qglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    qglBindTexture(GL_TEXTURE_2D, 0);
    gl_state.nTexnum[0] = -1;
    gl_state.nTexEnv[0] = -1;
    gl_state.nTMU = 0;

    /* Direct GL calls above bypass the renderer state cache. */
    gl_state.nStateFlags = 0;
    GL_SetState(GLSTATE_ALPHA_TEST | GLSTATE_TEXTURE_2D);

    BloomRestoreOrtho();
    qglViewport(0, 0, width, height);
}
