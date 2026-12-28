/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Picture census of the GL process (port/tools/gpu, docs/PERF-GPU.md).  Off unless GLP_CENSUS=<file> is set: then the context is desktop GL (GLES has no
 * sample-counting query) and every draw between the game's "F" and "E" marks (GXV_GPUCENSUS, vgx_backend_gl.cpp) is counted:
 *   d <mode> <indices> <samples passed> <samples passed ignoring depth> <program> <fragment text hash> <framebuffer> <blend> <src> <dst> <ztest> <zwrite> <zfunc> <vp x y w h>
 *     t<unit>:<texture>:<w>x<h>:<internal format>:<levels>:<share of the pixels over 1.5 texels a pixel>:<over 3>
 * and the marks are copied through between them. */
#include <EGL/egl.h>
#ifndef GL_SAMPLES_PASSED
#define GL_SAMPLES_PASSED 0x8914
#endif
#define GL_TEXTURE_WIDTH_ 0x1000
#define GL_TEXTURE_HEIGHT_ 0x1001
#define GL_TEXTURE_IFMT_ 0x1003
static FILE *cs_f; static int cs_on; static char cs_ver[256], cs_ext[16384];
static void (*cs_TexLevel)(GLenum, GLint, GLenum, GLint *);
enum { CS_MAXP = 65536, CS_MAXD = 8192 };
static uint64_t cs_shHash[CS_MAXP]; static uint8_t cs_shMask[CS_MAXP];              /* by shader name */
static uint64_t cs_prHash[CS_MAXP]; static uint8_t cs_prMask[CS_MAXP]; static int cs_prT[CS_MAXP], cs_prU[CS_MAXP], cs_prS[CS_MAXP];
static struct { char *mark; char *text; GLuint q[2], lod[4][2]; int nlod, unit[4]; char tex[4][64]; } cs_d[CS_MAXD]; static int cs_n;
static uint64_t cs_fnv(const char *s, size_t n) { uint64_t h = 1469598103934665603ull; while (n--) h = (h ^ (uint8_t)*s++) * 1099511628211ull; return h; }

/* the fragment text with a texel-density test in front: cs_t > 0 keeps only pixels where unit cs_u moves at least cs_t texels from pixel to pixel */
static void cs_shader_source(GLuint sh, const char *s, size_t n)
{
    static char out[262144]; size_t o = 0; int u, mask = 0; char body[4096] = ""; const char *m, *p, *nl;
    const char *one = s; GLint len = (GLint)n;
    if (sh < CS_MAXP) { cs_shHash[sh] = cs_fnv(s, n); cs_shMask[sh] = 0; }
    fprintf(cs_f, "S %016llx %d %d %s\n", (unsigned long long)cs_fnv(s, n), (int)sh, (int)n, strstr(s, "gl_FragColor") ? "F" : "V"); fwrite(s, 1, n, cs_f); fputc('\n', cs_f);
    m = strstr(s, "void main() {"); nl = strchr(s, '\n');
    if (!strstr(s, "gl_FragColor") || !m || !nl || n > 200000 || strstr(s, "#extension")) { glShaderSource(sh, 1, &one, &len); return; }
    for (u = 0; u < 4; u++) {
        char pat[40]; char uv[64] = ""; int i = 0;
        snprintf(pat, sizeof pat, "u_tex%d, v_tex", u);
        p = strstr(m, pat); if (!p) continue;
        p = strstr(p, "v_tex");
        while (p[i] && i < 60 && ((p[i] >= 'a' && p[i] <= 'z') || (p[i] >= '0' && p[i] <= '9') || p[i] == '_')) i++;
        memcpy(uv, p, (size_t)i); uv[i] = 0;
        { char dv[80]; const char *decl; int is3; snprintf(dv, sizeof dv, "vec3 %s", uv); decl = strstr(s, dv); is3 = decl && decl < m;
          snprintf(body + strlen(body), sizeof body - strlen(body), " if (cs_u == %d) { vec2 q = %s.xy%s%s%s; r = max(length(dFdx(q) * cs_s), length(dFdy(q) * cs_s)); }\n", u, uv, is3 ? " / " : "", is3 ? uv : "", is3 ? ".z" : ""); }
        mask |= 1 << u;
    }
    if (!mask) { glShaderSource(sh, 1, &one, &len); return; }
    memcpy(out, s, (size_t)(nl + 1 - s)); o = (size_t)(nl + 1 - s);
    o += (size_t)sprintf(out + o, "#extension GL_OES_standard_derivatives : enable\n");
    memcpy(out + o, nl + 1, (size_t)(m - nl - 1)); o += (size_t)(m - nl - 1);
    o += (size_t)sprintf(out + o, "uniform float cs_t; uniform int cs_u; uniform vec2 cs_s;\nvoid main() {\n if (cs_t > 0.0) { float r = 0.0;\n%s if (r < cs_t) discard; }\n", body);
    p = m + strlen("void main() {"); memcpy(out + o, p, (size_t)(s + n - p)); o += (size_t)(s + n - p);
    one = out; len = (GLint)o; glShaderSource(sh, 1, &one, &len);
    if (sh < CS_MAXP) cs_shMask[sh] = (uint8_t)mask;
}
static void cs_AttachShader(GLuint p, GLuint s) { glAttachShader(p, s); if (p < CS_MAXP && s < CS_MAXP) { GLint t = 0; glGetShaderiv(s, GL_SHADER_TYPE, &t); if (t == GL_FRAGMENT_SHADER) { cs_prHash[p] = cs_shHash[s]; cs_prMask[p] = cs_shMask[s]; } } }
static void cs_LinkProgram(GLuint p) { glLinkProgram(p); if (p < CS_MAXP) { cs_prT[p] = glGetUniformLocation(p, "cs_t"); cs_prU[p] = glGetUniformLocation(p, "cs_u"); cs_prS[p] = glGetUniformLocation(p, "cs_s"); } }
static void cs_draw(int elements, GLenum mode, GLint first, GLsizei count, GLenum type, const void *ix)
{
#define CS_GO() do { if (elements) glDrawElements(mode, count, type, ix); else glDrawArrays(mode, first, count); } while (0)
    GLint pr = 0, fb = 0, bl, bs, bd, zt, zw, zf, vp[4], cm[4], act, u; GLuint q[2]; char t[512];
    if (!cs_on || cs_n >= CS_MAXD) { CS_GO(); return; }
    glGetIntegerv(GL_CURRENT_PROGRAM, &pr); glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb); bl = glIsEnabled(GL_BLEND); zt = glIsEnabled(GL_DEPTH_TEST);
    glGetIntegerv(GL_BLEND_SRC_RGB, &bs); glGetIntegerv(GL_BLEND_DST_RGB, &bd); glGetIntegerv(GL_DEPTH_WRITEMASK, &zw); glGetIntegerv(GL_DEPTH_FUNC, &zf); glGetIntegerv(GL_VIEWPORT, vp); glGetIntegerv(GL_COLOR_WRITEMASK, cm);
    cs_d[cs_n].nlod = 0; cs_d[cs_n].mark = NULL;
    glColorMask(0, 0, 0, 0); glDepthMask(0);
    glGenQueries(2, q);
    if (zt) glDisable(GL_DEPTH_TEST);
    glBeginQuery(GL_SAMPLES_PASSED, q[1]); CS_GO(); glEndQuery(GL_SAMPLES_PASSED);
    if (zt) glEnable(GL_DEPTH_TEST);
    if (pr > 0 && pr < CS_MAXP && cs_prMask[pr] && cs_prT[pr] >= 0) {
        glGetIntegerv(GL_ACTIVE_TEXTURE, &act);
        for (u = 0; u < 4; u++) if (cs_prMask[pr] >> u & 1) {
            GLint id = 0, w = 0, h = 0, f = 0, lv = 1, x = 0; int k = cs_d[cs_n].nlod++, j; char un[8]; GLint unit = u;
            snprintf(un, sizeof un, "u_tex%d", u); { GLint l = glGetUniformLocation((GLuint)pr, un); if (l >= 0) glGetUniformiv((GLuint)pr, l, &unit); }
            glActiveTexture(GL_TEXTURE0 + (GLenum)unit); glGetIntegerv(GL_TEXTURE_BINDING_2D, &id);
            cs_TexLevel(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH_, &w); cs_TexLevel(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT_, &h); cs_TexLevel(GL_TEXTURE_2D, 0, GL_TEXTURE_IFMT_, &f);
            while (lv < 12) { cs_TexLevel(GL_TEXTURE_2D, lv, GL_TEXTURE_WIDTH_, &x); if (!x) break; lv++; }
            { GLint mf = 0; glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &mf); if (mf == GL_LINEAR || mf == GL_NEAREST) lv = 1; }
            snprintf(cs_d[cs_n].tex[k], 64, "t%d:%d:%dx%d:%x:%d", u, id, w, h, f, lv);
            glGenQueries(2, cs_d[cs_n].lod[k]);
            for (j = 0; j < 2; j++) {
                glUniform1f(cs_prT[pr], j ? 3.0f : 1.5f); glUniform1i(cs_prU[pr], u); glUniform2f(cs_prS[pr], (float)w, (float)h);
                glBeginQuery(GL_SAMPLES_PASSED, cs_d[cs_n].lod[k][j]); CS_GO(); glEndQuery(GL_SAMPLES_PASSED);
            }
            glUniform1f(cs_prT[pr], 0.0f);
        }
        glActiveTexture((GLenum)act);
    }
    glColorMask((GLboolean)cm[0], (GLboolean)cm[1], (GLboolean)cm[2], (GLboolean)cm[3]); glDepthMask((GLboolean)zw);
    glBeginQuery(GL_SAMPLES_PASSED, q[0]); CS_GO(); glEndQuery(GL_SAMPLES_PASSED);
    cs_d[cs_n].q[0] = q[0]; cs_d[cs_n].q[1] = q[1];
    snprintf(t, sizeof t, "%d %016llx %d b%d %x %x z%d %d %x c%d%d vp %d %d %d %d", pr, (unsigned long long)(pr > 0 && pr < CS_MAXP ? cs_prHash[pr] : 0), fb, bl, bs, bd, zt, zw, zf, cm[0], cm[3], vp[0], vp[1], vp[2], vp[3]);
    { char *s = malloc(strlen(t) + 48); sprintf(s, "%s i%d", t, count); cs_d[cs_n].text = s; }
    cs_n++;
}
static void cs_mark(const char *s)
{
    int i, k;
    if (!cs_f) return;
    if (*s == 'F') { cs_on = 1; cs_n = 0; }
    if (!cs_on) { fprintf(cs_f, "%s\n", s); return; }
    if (cs_n < CS_MAXD) { cs_d[cs_n].mark = strdup(s); cs_n++; }
    if (*s != 'E') return;
    for (i = 0; i < cs_n; i++) {
        GLuint a = 0, b = 0;
        if (cs_d[i].mark) { fprintf(cs_f, "%s\n", cs_d[i].mark); free(cs_d[i].mark); cs_d[i].mark = NULL; continue; }
        glGetQueryObjectuiv(cs_d[i].q[0], GL_QUERY_RESULT, &a); glGetQueryObjectuiv(cs_d[i].q[1], GL_QUERY_RESULT, &b); glDeleteQueries(2, cs_d[i].q);
        fprintf(cs_f, "d %u %u %s", a, b, cs_d[i].text); free(cs_d[i].text);
        for (k = 0; k < cs_d[i].nlod; k++) {
            GLuint x = 0, y = 0; glGetQueryObjectuiv(cs_d[i].lod[k][0], GL_QUERY_RESULT, &x); glGetQueryObjectuiv(cs_d[i].lod[k][1], GL_QUERY_RESULT, &y); glDeleteQueries(2, cs_d[i].lod[k]);
            fprintf(cs_f, " %s:%u:%u", cs_d[i].tex[k], x, y);
        }
        fputc('\n', cs_f);
    }
    cs_on = 0; cs_n = 0; fflush(cs_f);
}
static void cs_open(void)      /* the GLES context's strings are kept (the game asks for them), then desktop GL takes its place */
{
    const char *e = getenv("GLP_CENSUS"), *s;
    static const EGLint ca[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
    EGLDisplay d = eglGetCurrentDisplay(); EGLConfig c; EGLint n = 0; EGLContext x;
    if (!e || !*e) return;
    s = (const char *)glGetString(GL_VERSION); snprintf(cs_ver, sizeof cs_ver, "%s", s ? s : ""); s = (const char *)glGetString(GL_EXTENSIONS); snprintf(cs_ext, sizeof cs_ext, "%s", s ? s : "");
    eglBindAPI(EGL_OPENGL_API);
    if (!eglChooseConfig(d, ca, &c, 1, &n) || n < 1 || !(x = eglCreateContext(d, c, EGL_NO_CONTEXT, NULL)) || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, x)) { fprintf(stderr, "[census] no desktop GL context (0x%X)\n", eglGetError()); exit(1); }
    cs_TexLevel = (void (*)(GLenum, GLint, GLenum, GLint *))eglGetProcAddress("glGetTexLevelParameteriv");
    cs_f = fopen(e, "w"); fprintf(stderr, "[census] %s, %s\n", (const char *)glGetString(GL_VERSION), e);
}
static const char *cs_string(GLenum n, const char *s) { return cs_f && n == GL_VERSION ? cs_ver : cs_f && n == GL_EXTENSIONS ? cs_ext : s; }
#define glDrawElements(m, n, t, p) cs_draw(1, m, 0, n, t, p)
#define glDrawArrays(m, f, n) cs_draw(0, m, f, n, 0, 0)
#define glAttachShader cs_AttachShader
#define glLinkProgram cs_LinkProgram
