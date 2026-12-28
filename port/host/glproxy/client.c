/* SPDX-License-Identifier: GPL-3.0-or-later */
/* EGL + GLES for the 32-bit host exe on a machine that has only 64-bit GL drivers: every call is packed into shared memory and carried out by
 * glproxy_server (64-bit, next to the exe).  Used by port/gx/vgx's GL back end; see proto.h. */
#define _GNU_SOURCE
#include "common.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#include <pthread.h>
#include <libgen.h>
#include <limits.h>

static char *s_shm;
static int s_fd = -1, s_half, s_busy[2];   /* busy: handed over, answer not read yet */
static uint32_t s_used;
static int s_pack = 4, s_unpack = 4;
static GLuint s_arrayBuf, s_elemBuf;
static struct { const void *ptr; int size, stride, client, on; GLenum type; GLboolean norm; } s_attr[16];

static void die(const char *m) { fprintf(stderr, "[glproxy] %s\n", m); _exit(3); }
static void answer(void) { char c; if (read(s_fd, &c, 1) != 1) die("the GL process has ended (see its message above)"); }
static void hand_over(void)
{
    GlpMsg m = { (uint32_t)s_half, s_used };
    if (!s_used) return;
    if (write(s_fd, &m, sizeof m) != (ssize_t)sizeof m) die("the GL process is gone");
    s_busy[s_half] = 1; s_half ^= 1; s_used = 0;
    if (s_busy[s_half]) { answer(); s_busy[s_half] = 0; }   /* answers come in order: the older half first */
}
static uint64_t *glp_begin(uint32_t op, int slots, uint32_t blob)
{
    uint32_t n = (uint32_t)(8 + slots * 8) + ((blob + 7) & ~7u);
    GlpCmd *c;
    if (!s_shm) die("GL call before the context exists");
    if (n > GLP_HALF) die("one GL call is larger than the command buffer");
    if (s_used + n > GLP_HALF) hand_over();
    c = (GlpCmd *)(s_shm + (size_t)s_half * GLP_HALF + s_used);
    c->op = op; c->size = n; s_used += n;
    return (uint64_t *)(c + 1);
}
static void *glp_sync(void)
{
    int h = s_half;
    hand_over();
    if (s_busy[h]) { answer(); s_busy[h] = 0; }
    return s_shm + 2 * (size_t)GLP_HALF;
}
static int glp_get_count(GLenum p)
{
    switch (p) { case GL_VIEWPORT: case GL_SCISSOR_BOX: case GL_COLOR_WRITEMASK: return 4; case GL_MAX_VIEWPORT_DIMS: return 2; default: return 1; }
}
static int glp_hook_glBindBuffer(GLenum t, GLuint b) { if (t == GL_ARRAY_BUFFER) s_arrayBuf = b; else if (t == GL_ELEMENT_ARRAY_BUFFER) s_elemBuf = b; return 0; }
static int glp_hook_glDeleteBuffers(GLsizei n, const GLuint *b) { while (n-- > 0) { if (b[n] == s_arrayBuf) s_arrayBuf = 0; if (b[n] == s_elemBuf) s_elemBuf = 0; } return 0; }
static int glp_hook_glPixelStorei(GLenum p, GLint v) { if (p == GL_PACK_ALIGNMENT) s_pack = v; else if (p == GL_UNPACK_ALIGNMENT) s_unpack = v; else die("glPixelStorei: only the alignments are supported"); return 0; }
static int glp_hook_glEnableVertexAttribArray(GLuint i) { if (i < 16) s_attr[i].on = 1; return 0; }
static int glp_hook_glDisableVertexAttribArray(GLuint i) { if (i < 16) s_attr[i].on = 0; return 0; }
static int glp_hook_glVertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean norm, GLsizei stride, const void *p)
{
    if (i >= 16) return 0;
    s_attr[i].client = !s_arrayBuf && p;
    s_attr[i].ptr = p; s_attr[i].size = size; s_attr[i].type = type; s_attr[i].norm = norm; s_attr[i].stride = stride;
    return s_attr[i].client;   /* memory of this process: sent with the draw */
}
static int glp_hook_glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    int i;
    for (i = 0; i < 16; i++) if (s_attr[i].on && s_attr[i].client) {
        int el = s_attr[i].size * (s_attr[i].type == GL_FLOAT ? 4 : s_attr[i].type == GL_SHORT || s_attr[i].type == GL_UNSIGNED_SHORT ? 2 : 1);
        int st = s_attr[i].stride ? s_attr[i].stride : el;
        uint32_t n = (uint32_t)((first + count - 1) * st + el);
        uint64_t *w = glp_begin(GLP_CLIENT_ATTR, 7, n);
        w[0] = (uint64_t)i; w[1] = (uint64_t)s_attr[i].size; w[2] = s_attr[i].type; w[3] = s_attr[i].norm; w[4] = (uint64_t)s_attr[i].stride; w[5] = n; w[6] = s_arrayBuf;
        memcpy(w + 7, s_attr[i].ptr, n);
    }
    return 0;
}
static int glp_hook_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *ix)
{
    int i;
    if (!s_elemBuf) die("glDrawElements without an element buffer is not supported");
    for (i = 0; i < 16; i++) if (s_attr[i].on && s_attr[i].client) die("glDrawElements with client arrays is not supported");
    return 0;
}
#include "gen_client.inc"

GL_APICALL void GL_APIENTRY glShaderSource(GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length)
{
    size_t n = 0; int i; char *d; uint64_t *w;
    for (i = 0; i < count; i++) n += length && length[i] >= 0 ? (size_t)length[i] : strlen(string[i]);
    w = glp_begin(GLP_SHADER_SOURCE, 2, (uint32_t)n + 1);
    w[0] = shader; w[1] = n; d = (char *)(w + 2);
    for (i = 0; i < count; i++) { size_t k = length && length[i] >= 0 ? (size_t)length[i] : strlen(string[i]); memcpy(d, string[i], k); d += k; }
    *d = 0;
}
GL_APICALL const GLubyte *GL_APIENTRY glGetString(GLenum name)
{
    static struct { GLenum n; char *s; } c[8];
    int i;
    for (i = 0; i < 8 && c[i].n; i++) if (c[i].n == name) return (GLubyte *)c[i].s;
    if (i == 8) return NULL;
    glp_begin(GLP_NONE, 1, 0)[0] = name;
    c[i].n = name; c[i].s = strdup((char *)glp_sync());
    return (GLubyte *)c[i].s;
}
GL_APICALL void GL_APIENTRY glGetActiveUniform(GLuint program, GLuint index, GLsizei bufSize, GLsizei *length, GLint *size, GLenum *type, GLchar *name)
{
    uint64_t *w = glp_begin(GLP_ACTIVE_UNIFORM, 2, 0);
    const char *r;
    w[0] = program; w[1] = index; r = glp_sync();
    if (length) *length = ((const int32_t *)r)[0];
    if (size) *size = ((const int32_t *)r)[1];
    if (type) *type = ((const uint32_t *)r)[2];
    if (bufSize > 0) { strncpy(name, r + 16, (size_t)bufSize); name[bufSize - 1] = 0; }
}
/* a line for the picture census of the GL process (census.h); nothing without one */
void glp_mark(const char *s)
{
    uint32_t n = (uint32_t)strlen(s) + 1;
    uint64_t *w = glp_begin(GLP_MARK, 1, n);
    w[0] = n; memcpy(w + 1, s, n);
}
/* write-only maps: a buffer here, sent as glBufferSubData when it is unmapped */
static struct { void *p; GLintptr off; GLsizeiptr len; int write; } s_map[2];
GL_APICALL void *GL_APIENTRY glMapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access)
{
    int k = target == GL_ELEMENT_ARRAY_BUFFER;
    if (access & GL_MAP_READ_BIT || s_map[k].p) return NULL;
    s_map[k].off = offset; s_map[k].len = length;
    return s_map[k].p = calloc(1, (size_t)length);
}
GL_APICALL GLboolean GL_APIENTRY glUnmapBuffer(GLenum target)
{
    int k = target == GL_ELEMENT_ARRAY_BUFFER;
    if (!s_map[k].p) return GL_FALSE;
    glBufferSubData(target, s_map[k].off, s_map[k].len, s_map[k].p);
    free(s_map[k].p); s_map[k].p = NULL;
    return GL_TRUE;
}

/* ---- the few EGL calls of vgx_host_egl.cpp: eglInitialize starts the GL process, which makes the context ---- */
EGLDisplay EGLAPIENTRY eglGetPlatformDisplay(EGLenum p, void *n, const EGLAttrib *a) { return (EGLDisplay)1; }
EGLDisplay EGLAPIENTRY eglGetDisplay(EGLNativeDisplayType d) { return (EGLDisplay)1; }
EGLint EGLAPIENTRY eglGetError(void) { return EGL_SUCCESS; }
EGLBoolean EGLAPIENTRY eglBindAPI(EGLenum a) { return EGL_TRUE; }
EGLBoolean EGLAPIENTRY eglChooseConfig(EGLDisplay d, const EGLint *a, EGLConfig *c, EGLint n, EGLint *m) { *c = (EGLConfig)1; *m = 1; return EGL_TRUE; }
EGLContext EGLAPIENTRY eglCreateContext(EGLDisplay d, EGLConfig c, EGLContext s, const EGLint *a) { return (EGLContext)1; }
EGLSurface EGLAPIENTRY eglCreatePbufferSurface(EGLDisplay d, EGLConfig c, const EGLint *a) { return (EGLSurface)1; }
EGLBoolean EGLAPIENTRY eglMakeCurrent(EGLDisplay d, EGLSurface a, EGLSurface b, EGLContext c) { return s_shm != NULL; }
__eglMustCastToProperFunctionPointerType EGLAPIENTRY eglGetProcAddress(const char *n) { return NULL; }
EGLBoolean EGLAPIENTRY eglInitialize(EGLDisplay d, EGLint *maj, EGLint *min)
{
    int sv[2], mfd, ok;
    char exe[PATH_MAX], path[PATH_MAX + 32], a1[16], a2[16];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    pid_t pid;
    const char *e = getenv("MP5_GLPROXY");
    if (s_shm) return EGL_TRUE;
    if (n < 0) return EGL_FALSE;
    exe[n] = 0;
    snprintf(path, sizeof path, "%s/glproxy_server", dirname(exe));
    if (e && *e) snprintf(path, sizeof path, "%s", e);
    mfd = memfd_create("glproxy", 0);
    if (mfd < 0 || ftruncate(mfd, GLP_SHM) || socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) return EGL_FALSE;
    s_shm = mmap(NULL, GLP_SHM, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0);
    if (s_shm == MAP_FAILED) { s_shm = NULL; return EGL_FALSE; }
    snprintf(a1, sizeof a1, "%d", sv[1]); snprintf(a2, sizeof a2, "%d", mfd);
    pid = vfork();
    if (pid == 0) { close(sv[0]); execl(path, path, a1, a2, (char *)NULL); _exit(127); }
    close(sv[1]); close(mfd); s_fd = sv[0];
    if (pid < 0) { s_shm = NULL; return EGL_FALSE; }
    glp_begin(GLP_INIT, 1, 0)[0] = 0;
    ok = *(int *)glp_sync();
    *maj = 1; *min = 5;
    return ok ? EGL_TRUE : EGL_FALSE;
}
