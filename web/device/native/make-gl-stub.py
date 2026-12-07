#!/usr/bin/env python3
# Writes web/device/native/GLES3/gl3.h: what the device of the browser port (web/device) names of OpenGL ES, for the
# build of the Windows engine, which draws on WebGPU alone: the types, the constants with their values, and every
# function as one that does nothing and returns zero. The code of the device for WebGL2 compiles against it and never
# runs (theWebGpu is set before a device is made).
#   make-gl-stub.py <dir of the Khronos headers: GLES3/gl3.h, GLES2/gl2ext.h> <device sources...> > GLES3/gl3.h
# The headers are those of the Emscripten SDK (upstream/emscripten/cache/sysroot/include).
import re, sys
khronos, sources = sys.argv[1], sys.argv[2:]
text = "".join(open(f).read() for f in sources)
functions = sorted(set(re.findall(r"\b(gl[A-Z][A-Za-z0-9_]*)\s*\(", text)))
constants = sorted(set(re.findall(r"\bGL_[A-Z0-9_x]+\b", text)))
headers = "".join(open(f"{khronos}/{name}").read() for name in ("GLES3/gl3.h", "GLES2/gl2ext.h"))
values = dict(re.findall(r"#define\s+(GL_[A-Za-z0-9_]+)\s+(0x[0-9A-Fa-f]+|-?\d+)\b", headers))
returns = dict((name, ret.strip()) for ret, name in re.findall(r"GL_APICALL\s+([A-Za-z0-9_ \*]+?)\s*GL_APIENTRY\s+(gl[A-Za-z0-9_]+)\s*\(", headers))
out = ["// Written by make-gl-stub.py: OpenGL ES as the device of the browser port names it, for the Windows engine on WebGPU.",
       "// Nothing here draws: see that script.", "#pragma once", "#include <cstddef>", "#include <cstdint>", "",
       "typedef unsigned int GLenum;", "typedef unsigned char GLboolean;", "typedef unsigned int GLbitfield;", "typedef void GLvoid;",
       "typedef signed char GLbyte;", "typedef unsigned char GLubyte;", "typedef short GLshort;", "typedef unsigned short GLushort;",
       "typedef int GLint;", "typedef unsigned int GLuint;", "typedef int GLsizei;", "typedef float GLfloat;", "typedef float GLclampf;",
       "typedef char GLchar;", "typedef intptr_t GLintptr;", "typedef ptrdiff_t GLsizeiptr;", "typedef int64_t GLint64;",
       "typedef uint64_t GLuint64;", "typedef struct __GLsync* GLsync;", ""]
missing = []
for name in constants:
    if name in values:
        out.append(f"#define {name} {values[name]}")
    else:
        missing.append(name)
out.append("")
for name in functions:
    ret = returns.get(name)
    if ret is None:
        missing.append(name)
        continue
    if ret == "void":
        out.append(f"template <class... A> inline void {name}(A&&...) {{}}")
    else:
        out.append(f"template <class... A> inline {ret} {name}(A&&...) {{ return {ret}(); }}")
print("\n".join(out))
if missing:
    sys.stderr.write("not in the headers: " + " ".join(missing) + "\n")
