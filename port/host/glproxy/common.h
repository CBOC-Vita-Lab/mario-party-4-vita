#ifndef GLPROXY_COMMON_H
#define GLPROXY_COMMON_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GLES3/gl3.h>
#include "proto.h"
/* bytes GL reads or writes for an image with row alignment `al` */
static inline uint32_t glp_image_bytes(int w, int h, GLenum fmt, GLenum type, int al)
{
    uint32_t c, bpp, row;
    if (w <= 0 || h <= 0) return 0;
    switch (fmt) {
        case GL_ALPHA: case GL_LUMINANCE: case GL_RED: case GL_DEPTH_COMPONENT: case GL_RED_INTEGER: c = 1; break;
        case GL_LUMINANCE_ALPHA: case GL_RG: c = 2; break;
        case GL_RGB: c = 3; break;
        case GL_DEPTH_STENCIL: c = 1; break;
        default: c = 4; break;
    }
    switch (type) {
        case GL_UNSIGNED_BYTE: case GL_BYTE: bpp = c; break;
        case GL_UNSIGNED_SHORT_5_6_5: case GL_UNSIGNED_SHORT_4_4_4_4: case GL_UNSIGNED_SHORT_5_5_5_1: bpp = 2; break;
        case GL_UNSIGNED_SHORT: case GL_HALF_FLOAT: case GL_SHORT: bpp = c * 2; break;
        case GL_UNSIGNED_INT_24_8: case GL_UNSIGNED_INT_2_10_10_10_REV: bpp = 4; break;
        default: bpp = c * 4; break;
    }
    row = (w * bpp + (uint32_t)al - 1) / (uint32_t)al * (uint32_t)al;
    return row * (uint32_t)h;
}
static inline float glp_uf(uint64_t v) { uint32_t u = (uint32_t)v; float f; memcpy(&f, &u, 4); return f; }
static inline void glp_f(uint64_t *w, float f) { uint32_t u; memcpy(&u, &f, 4); *w = u; }
#endif
