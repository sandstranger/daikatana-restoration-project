/*
 * dk_glu.cpp -- the GLU the renderer uses on Android, where there is no GLU library: gluProject
 * (gl_rmain.cpp projects a world point to the screen with it). Same math as the SGI/Mesa GLU.
 */
#include "gl/glu.h"

static void MultMatrixVecd(const GLdouble matrix[16], const GLdouble in[4], GLdouble out[4])
{
    for (int i = 0; i < 4; i++)
    {
        out[i] = in[0] * matrix[0 * 4 + i] + in[1] * matrix[1 * 4 + i] + in[2] * matrix[2 * 4 + i] +
                 in[3] * matrix[3 * 4 + i];
    }
}

extern "C" GLint gluProject(GLdouble objX, GLdouble objY, GLdouble objZ, const GLdouble *model, const GLdouble *proj,
                            const GLint *view, GLdouble *winX, GLdouble *winY, GLdouble *winZ)
{
    GLdouble in[4] = { objX, objY, objZ, 1.0 };
    GLdouble out[4];

    MultMatrixVecd(model, in, out);
    MultMatrixVecd(proj, out, in);
    if (in[3] == 0.0)
        return GL_FALSE;

    in[0] /= in[3];
    in[1] /= in[3];
    in[2] /= in[3];

    // map x, y and z to the range 0-1
    in[0] = in[0] * 0.5 + 0.5;
    in[1] = in[1] * 0.5 + 0.5;
    in[2] = in[2] * 0.5 + 0.5;

    // map x and y to the viewport
    in[0] = in[0] * view[2] + view[0];
    in[1] = in[1] * view[3] + view[1];

    *winX = in[0];
    *winY = in[1];
    *winZ = in[2];
    return GL_TRUE;
}
