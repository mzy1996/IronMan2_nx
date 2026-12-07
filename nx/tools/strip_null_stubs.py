"""Quita de nx_gl_null.c los stubs que nx_gl_soft.c implementa de verdad.

El backend "null" es generado (nx/tools/gen_gl_null.py) y define todos los entry points como stubs;
nx_gl_soft.c implementa el subconjunto que el juego usa. Este script borra esas definiciones del
archivo generado para que el linker tome las de nx_gl_soft.c.
"""
import re
import sys

PATH = "nx/src/host/nx_gl_null.c"

NAMES = """glMatrixMode glLoadIdentity glLoadMatrixf glMultMatrixf glPushMatrix glPopMatrix glOrthof glOrthox
glFrustumf glScalef glTranslatef glRotatef glViewport glScissor glClearColor glClear glColor4f glColor4x
glColor4ub glEnable glDisable glBlendFunc glDepthFunc glDepthMask glAlphaFunc glTexEnvi glTexEnvf
glGenTextures glDeleteTextures glBindTexture glTexImage2D glTexSubImage2D glEnableClientState
glDisableClientState glVertexPointer glTexCoordPointer glColorPointer glDrawArrays glDrawElements
glGenFramebuffers glBindFramebuffer glFramebufferTexture2D glFramebufferRenderbuffer glDeleteFramebuffers
glGenRenderbuffers glBindRenderbuffer glRenderbufferStorage glDeleteRenderbuffers
glGenBuffers glDeleteBuffers glBindBuffer glBufferData glBufferSubData
glLoadMatrixx glMultMatrixx glTranslatex glRotatex glScalex glFrustumx glGetFloatv""".split()

src = open(PATH, encoding="utf-8", errors="surrogateescape").read().splitlines(keepends=True)
out = []
i = 0
removed = []
while i < len(src):
    line = src[i]
    m = re.match(r"^void (\w+)\s*\(", line)
    if m and m.group(1) in NAMES:
        name = m.group(1)
        # saltar hasta la linea que es exactamente "}" (los stubs son de una linea de cuerpo)
        depth = line.count("{") - line.count("}")
        i += 1
        while i < len(src) and depth > 0:
            depth += src[i].count("{") - src[i].count("}")
            i += 1
        removed.append(name)
        continue
    out.append(line)
    i += 1

open(PATH, "w", encoding="utf-8", errors="surrogateescape").write("".join(out))
print(f"quitados {len(removed)} stubs: {' '.join(removed)}")
