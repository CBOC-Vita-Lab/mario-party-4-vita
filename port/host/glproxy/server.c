/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The 64-bit GL process of the 32-bit host exe (client.c, proto.h): an offscreen GLES context on the machine's Mesa. */
#include "common.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <signal.h>
#include <unistd.h>

static int make_context(void)
{
    static const EGLint ca[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
    static const EGLint xa[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE }, pb[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    EGLConfig c; EGLContext x; EGLint maj, min, n = 0;
    if (d == EGL_NO_DISPLAY) d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(d, &maj, &min)) { fprintf(stderr, "[glproxy] eglInitialize failed (0x%X)\n", eglGetError()); return 0; }
    eglBindAPI(EGL_OPENGL_ES_API);
    if (!eglChooseConfig(d, ca, &c, 1, &n) || n < 1) { fprintf(stderr, "[glproxy] eglChooseConfig failed\n"); return 0; }
    x = eglCreateContext(d, c, EGL_NO_CONTEXT, xa);
    if (x == EGL_NO_CONTEXT) { fprintf(stderr, "[glproxy] eglCreateContext failed (0x%X)\n", eglGetError()); return 0; }
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, x)) {
        EGLSurface s = eglCreatePbufferSurface(d, c, pb);
        if (!eglMakeCurrent(d, s, s, x)) { fprintf(stderr, "[glproxy] eglMakeCurrent failed (0x%X)\n", eglGetError()); return 0; }
    }
    fprintf(stderr, "[glproxy] %s\n", (const char *)glGetString(GL_RENDERER));
    return 1;
}

#include "census.h"

int main(int argc, char **argv)
{
    static struct { char *p; size_t cap; } attr[16];
    int fd, mfd; char *shm, *reply; GlpMsg m;
    if (argc < 3) { fprintf(stderr, "glproxy_server is started by mp4_host32\n"); return 2; }
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    fd = atoi(argv[1]); mfd = atoi(argv[2]);
    shm = mmap(NULL, GLP_SHM, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0);
    if (shm == MAP_FAILED) return 2;
    reply = shm + 2 * (size_t)GLP_HALF;
    while (read(fd, &m, sizeof m) == (ssize_t)sizeof m) {
        char *p = shm + (size_t)m.half * GLP_HALF, *end = p + m.bytes, ack = 1;
        while (p < end) {
            GlpCmd *c = (GlpCmd *)p; uint64_t *w = (uint64_t *)(c + 1);
            p += c->size;
            switch (c->op) {
    case GLP_INIT: *(int *)reply = make_context(); cs_open(); break;
    case GLP_NONE: { const char *s = (const char *)glGetString((GLenum)w[0]); s = cs_string((GLenum)w[0], s); strcpy(reply, s ? s : ""); } break;
    case GLP_MARK: cs_mark((const char *)(w + 1)); break;
    case GLP_SHADER_SOURCE: { const char *s = (const char *)(w + 2); GLint n = (GLint)w[1]; if (cs_f) cs_shader_source((GLuint)w[0], s, (size_t)n); else glShaderSource((GLuint)w[0], 1, &s, &n); } break;
    case GLP_ACTIVE_UNIFORM: { int32_t *r = (int32_t *)reply; GLenum t = 0; glGetActiveUniform((GLuint)w[0], (GLuint)w[1], 1024, &r[0], &r[1], &t, reply + 16); r[2] = (int32_t)t; } break;
    case GLP_CLIENT_ATTR: {   /* a client array: keep a copy, point the attribute at it */
        int i = (int)w[0]; size_t n = (size_t)w[5];
        if (attr[i].cap < n) { attr[i].p = realloc(attr[i].p, n); attr[i].cap = n; }
        memcpy(attr[i].p, w + 7, n);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glVertexAttribPointer((GLuint)i, (GLint)w[1], (GLenum)w[2], (GLboolean)w[3], (GLsizei)w[4], attr[i].p);
        glBindBuffer(GL_ARRAY_BUFFER, (GLuint)w[6]);
    } break;
#include "gen_server.inc"
    default: fprintf(stderr, "[glproxy] unknown command %u\n", c->op); return 1;
            }
        }
        if (write(fd, &ack, 1) != 1) break;
    }
    return 0;
}
