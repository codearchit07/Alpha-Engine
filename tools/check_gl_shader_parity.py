#!/usr/bin/env python3
"""Guard: the GL backend's UI shaders must be byte-identical to the legacy core/Batch.cpp shaders (modulo CRLF).
usage: check_gl_shader_parity.py [root]   exit 0 = identical, 1 = drift, 2 = a file or string could not be read"""
import re, sys
root = sys.argv[1] if len(sys.argv) > 1 else '.'
def read(p):
    try: return open(root + '/' + p, encoding='utf-8', errors='replace').read().replace('\r\n', '\n')
    except OSError as e: print('cannot read', p, e); sys.exit(2)
def grab(src, name, where):
    m = re.search(r'static const char\*(?: const)?\s*' + name + r'\s*=\s*R"\((.*?)\)";', src, re.S)
    if not m: print('shader string', name, 'not found in', where); sys.exit(2)
    return m.group(1)
legacy, ours = read('cpp/core/Batch.cpp'), read('cpp/backend/gl/GlesUiShaders.h')
bad = 0
for a, b in (('VS', 'kUiVertexShader'), ('FS', 'kUiFragmentShader')):
    same = grab(legacy, a, 'core/Batch.cpp') == grab(ours, b, 'GlesUiShaders.h')
    print(('  [PASS] ' if same else '  [FAIL] ') + b + ' == legacy ' + a)
    bad += 0 if same else 1
print('GL SHADER PARITY OK' if not bad else 'GL SHADER PARITY FAILED')
sys.exit(1 if bad else 0)
