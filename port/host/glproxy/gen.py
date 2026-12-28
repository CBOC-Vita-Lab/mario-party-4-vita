#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""gen.py <gl3.h> <out dir>: writes gen_client.inc / gen_server.inc, the marshalling of every GL call vgx's GL back end makes.
Prototypes come from the system's GLES header; NEED lists the calls, SPECIAL ones are written by hand in client.c / server.c."""
import re, sys
NEED = '''glActiveTexture glAttachShader glBeginQuery glBindAttribLocation glBindBuffer glBindFramebuffer glBindRenderbuffer glBindTexture glBlendEquation
glBlendFunc glBlendFuncSeparate glBlitFramebuffer glBufferData glBufferSubData glCheckFramebufferStatus glClear glClearColor glClearDepthf glClearStencil glColorMask
glCompileShader glCompressedTexImage2D glCopyTexSubImage2D glCreateProgram glCreateShader glCullFace glDeleteBuffers glDeleteFramebuffers glDeleteProgram
glDeleteRenderbuffers glDeleteShader glDeleteTextures glDeleteQueries glDepthFunc glDepthMask glDepthRangef glDisable glDisableVertexAttribArray glDrawArrays glDrawElements
glEnable glEnableVertexAttribArray glEndQuery glFinish glFlush glFramebufferRenderbuffer glFramebufferTexture2D glFrontFace glGenBuffers glGenFramebuffers glGenQueries
glGenRenderbuffers glGenTextures glGenerateMipmap glGetError glGetIntegerv glGetProgramInfoLog glGetProgramiv glGetQueryObjectuiv
glGetRenderbufferParameteriv glGetShaderInfoLog glGetShaderiv glGetUniformLocation glGetAttribLocation glIsEnabled glLineWidth glLinkProgram glPixelStorei glPolygonOffset
glRenderbufferStorage glRenderbufferStorageMultisample glScissor glStencilFunc glStencilMask glStencilOp glTexImage2D glTexParameteri glTexSubImage2D
glReadPixels glUniform1i glUniform1f glUniform2f glUniform3f glUniform4f glUniform1fv glUniform2fv glUniform3fv glUniform4fv glUniformMatrix4fv glUseProgram glVertexAttrib4f glVertexAttribPointer glViewport'''.split()
# bytes behind a pointer the call reads (C expression over the arguments), ? = pointer may be NULL
IN = {'glBufferData': 'size', 'glBufferSubData': 'size', 'glCompressedTexImage2D': 'imageSize', 'glUniform1fv': 'count*4', 'glUniform2fv': 'count*8',
      'glUniform3fv': 'count*12', 'glUniform4fv': 'count*16', 'glUniformMatrix4fv': 'count*64', 'glBindAttribLocation': 'strlen(name)+1',
      'glGetUniformLocation': 'strlen(name)+1', 'glGetAttribLocation': 'strlen(name)+1',
      'glTexImage2D': 'glp_image_bytes(width,height,format,type,s_unpack)', 'glTexSubImage2D': 'glp_image_bytes(width,height,format,type,s_unpack)'}
OUT = {'glGetIntegerv': '16*4', 'glGetProgramiv': '4', 'glGetShaderiv': '4', 'glGetQueryObjectuiv': '4', 'glGetRenderbufferParameteriv': '4',
       'glReadPixels': 'glp_image_bytes(width,height,format,type,s_pack)'}
# calls client.c looks at first (a hook that returns 1 has dealt with the call)
HOOK = {'glDrawArrays', 'glDrawElements', 'glVertexAttribPointer', 'glBindBuffer', 'glEnableVertexAttribArray', 'glDisableVertexAttribArray', 'glPixelStorei', 'glDeleteBuffers'}
hdr = open(sys.argv[1]).read()
cl, sv, cases = [], [], []
for i, fn in enumerate(NEED):
    m = re.search(r'^GL_APICALL\s+(.+?)\s*GL_APIENTRY\s+%s\s*\((.*?)\);' % fn, hdr, re.M)
    if not m: sys.exit('gen.py: no prototype for ' + fn)
    ret, args = m.group(1).strip(), []
    for a in m.group(2).split(','):
        a = a.strip()
        if a == 'void': continue
        t, star, n = re.match(r'(.*?)\s*(\**)\s*(\w+)$', a).groups()
        args.append((t.strip(), len(star), n))
    op = 'GLP_GEN_FIRST + %d' % i
    proto = '%s %s(%s)' % (ret, fn, m.group(2))
    body, sbody, call = [], [], []
    ptr = next((a for a in args if a[1]), None)
    gen, dele, log = fn.startswith('glGen') and ptr, fn.startswith('glDelete') and ptr, fn.endswith('InfoLog')
    need = IN.get(fn) or (dele and 'n*4')
    out = OUT.get(fn) or (gen and 'n*4') or (log and 'bufSize')
    reads = need is not None and need is not False
    offs = ptr and not reads and not out      # an offset into a bound buffer (glDrawElements, glVertexAttribPointer)
    body.append('    uint32_t blob = %s;' % ('(%s) ? (uint32_t)(%s) : 0' % (ptr[2], need) if reads else '0'))
    body.append('    uint64_t *w = glp_begin(%s, %d, blob);' % (op, len(args) + 1))
    for k, (t, s, n) in enumerate(args):
        if s: body.append('    w[%d] = %s;' % (k, '(uintptr_t)%s' % n if offs else '%s != 0' % n))
        elif t == 'GLfloat': body.append('    glp_f(&slot[%d], %s);' % (k, n))
        else: body.append('    slot[%d] = (uint64_t)(int64_t)%s;' % (k, n))
        if s:
            if out: call.append('(void *)(reply + 16)' if not (log and n == 'length') else '&len')
            elif reads: call.append('w[%d] ? (const void *)(w + %d) : 0' % (k, len(args) + 1))
            else: call.append('(const void *)(uintptr_t)w[%d]' % k)
        elif t == 'GLfloat': call.append('glp_uf(w[%d])' % k)
        else: call.append('(%s)w[%d]' % (t, k))
    if out: body.append('    uint32_t want = (uint32_t)(%s); w[%d] = want;' % (out, len(args)))
    if reads: body.append('    if (blob) memcpy(w + %d, %s, blob);' % (len(args) + 1, ptr[2]))
    if fn in HOOK:
        body.insert(0, '    if (glp_hook_%s(%s)) return;' % (fn, ', '.join(a[2] for a in args)))
    c = '%s(%s)' % (fn, ', '.join(call))
    if out:
        if log: sbody.append('GLsizei len = 0; ')
        sbody.append(c + ';' + (' *(int32_t *)reply = len;' if log else ''))
        dst = ptr[2] if not log else 'infoLog'
        if log:
            body.append('    const char *r = glp_sync();\n    if (bufSize > 0) memcpy(infoLog, r + 16, (size_t)bufSize);\n    if (length) *length = *(const int32_t *)r;')
        else:
            body.append('    memcpy(%s, (const char *)glp_sync() + 16, want);' % dst if fn != 'glGetIntegerv' else '    { const GLint *r = (const GLint *)((const char *)glp_sync() + 16); int k, nn = glp_get_count(pname); for (k = 0; k < nn; k++) data[k] = r[k]; }')
    elif ret != 'void':
        sbody.append('*(uint64_t *)reply = (uint64_t)%s;' % c)
        body.append('    return (%s)*(const uint64_t *)glp_sync();' % ret)
    else:
        sbody.append(c + ';')
        if fn == 'glFinish': body.append('    glp_sync();')
    body = [re.sub(r'\bw\b(?=\[| = glp_begin| \+)', 'slot', b) for b in body]   # (glVertexAttrib4f has a w of its own)
    cl.append('GL_APICALL %s GL_APIENTRY %s(%s) {\n%s\n}\n' % (ret, fn, m.group(2), '\n'.join(body)))
    cases.append('    case %s: { %s } break;' % (op, ''.join(sbody)))
note = '/* generated by gen.py */\n'
open(sys.argv[2] + '/gen_client.inc', 'w').write(note + '\n'.join(cl))
open(sys.argv[2] + '/gen_server.inc', 'w').write(note + '\n'.join(cases) + '\n')
