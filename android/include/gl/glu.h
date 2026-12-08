/* gl/glu.h on Android: no GLU library; the one GLU call the renderer makes (gluProject) is in dk_glu.cpp */
#pragma once
#include "glad.h"
#ifdef __cplusplus
extern "C" {
#endif
GLint gluProject(GLdouble objX, GLdouble objY, GLdouble objZ, const GLdouble *model, const GLdouble *proj,
                 const GLint *view, GLdouble *winX, GLdouble *winY, GLdouble *winZ);
#ifdef __cplusplus
}
#endif
