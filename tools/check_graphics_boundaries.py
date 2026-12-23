#!/usr/bin/env python3
"""Graphics boundary checker (Stage 4.1).

Enforces the dependency rules of the graphics extraction on the real sources under <cpp-root>:

  B1  shared/graphics and extension/graphics may include only the C++/C standard library, shared/graphics/*, (extension files
      only) extension/graphics/*, and same-directory headers. No GL/EGL/android/jni headers, no engine module.
  B2  shared/graphics and extension/graphics contain no GL symbols: gl*()/egl*() calls, GL_/EGL_ macros, GLuint-style types
      (comments and string literals are ignored).
  B3  backend/** (when present) never includes extension/*.
  B4  engine modules (every other top-level directory except app/ and docs/) never include extension/* or backend/*.
      Only app/ (the composition root) may name both a backend and the extension.

  B6  every system header included by shared/graphics and extension/graphics is on the C++17 standard-library allowlist
      (no POSIX, no platform header such as <unistd.h>, <pthread.h>, <sys/*.h>).
  B5  BackendIdAccess (construction/inspection of a BackendResourceId) appears only in backends: backend/**, the NullBackend
      component extension/graphics/null/**, and its defining header shared/graphics/BackendResourceId.h. The extension, the
      engine and hosts treat backend ids as opaque tokens.

  B7  the optional scene-management utilities (extension/graphics/scene/ and extension/graphics/render/: culling, static batching, caster
      selection, planner, render graph) are isolated: nothing outside those two directories under <cpp-root> may include them (not the core
      extension, not a backend, not app/, not an engine module such as the future GfxAdapter); and they may include only the standard library,
      shared/graphics/*, each other, same-directory headers and the core-owned extension/graphics/FiniteBits.h. The graphics module executes
      rendering instructions; it does not own the engine's scene management (see docs/GraphicsOptionalPlanner.md).

Usage: check_graphics_boundaries.py [cpp-root]      (default: ./cpp)    Exit code 1 when any violation is found.
"""
import os
import re
import sys

SRC_EXT = ('.h', '.hpp', '.hh', '.inl', '.cpp', '.cc', '.cxx', '.mm', '.c')
# B6: the only system headers the two modules may include: the C++17 standard library (and its C wrappers). No POSIX/platform header.
STD_HEADERS = frozenset(['algorithm', 'any', 'array', 'atomic', 'bitset', 'cassert', 'cctype', 'cerrno', 'cfenv', 'cfloat', 'charconv', 'chrono', 'cinttypes', 'climits', 'clocale', 'cmath', 'codecvt', 'compare', 'complex', 'condition_variable', 'csetjmp', 'csignal', 'cstdarg', 'cstddef', 'cstdint', 'cstdio', 'cstdlib', 'cstring', 'ctime', 'cuchar', 'cwchar', 'cwctype', 'deque', 'exception', 'execution', 'filesystem', 'forward_list', 'fstream', 'functional', 'future', 'initializer_list', 'iomanip', 'ios', 'iosfwd', 'iostream', 'istream', 'iterator', 'limits', 'list', 'locale', 'map', 'memory', 'memory_resource', 'mutex', 'new', 'numeric', 'optional', 'ostream', 'queue', 'random', 'ratio', 'regex', 'scoped_allocator', 'set', 'shared_mutex', 'sstream', 'stack', 'stdexcept', 'streambuf', 'string', 'string_view', 'strstream', 'system_error', 'thread', 'tuple', 'type_traits', 'typeindex', 'typeinfo', 'unordered_map', 'unordered_set', 'utility', 'valarray', 'variant', 'vector', 'version'])
FORBIDDEN_ANGLE = re.compile(r'^(GLES\d*/|GL/|EGL/|KHR/|android/|jni\.h$|vulkan/|OpenGL)')
GL_SYMBOLS = [
    (re.compile(r'\bgl[A-Z][A-Za-z0-9]*\s*\('), 'GL function call'),
    (re.compile(r'\begl[A-Z][A-Za-z0-9]*\s*\('), 'EGL function call'),
    (re.compile(r'\bGL_[A-Z0-9_]+\b'), 'GL macro'),
    (re.compile(r'\bEGL_[A-Z0-9_]+\b'), 'EGL macro'),
    (re.compile(r'\bGL(?:uint|int|enum|sizei|float|boolean|char|intptr|sizeiptr|ubyte|bitfield|clampf|short|ushort|void|fixed|half)\b'), 'GL type'),
]
INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]')


def strip_comments(text):
    """Replaces comments with spaces, keeping line structure so reported line numbers stay right."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('//', i):
            while i < n and text[i] != '\n':
                out.append(' '); i += 1
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append(''.join('\n' if ch == '\n' else ' ' for ch in text[i:j])); i = j
        elif c == '"':
            out.append(c); i += 1
            while i < n and text[i] != '"' and text[i] != '\n':
                if text[i] == '\\' and i + 1 < n:
                    out.append(text[i]); i += 1
                out.append(text[i]); i += 1
        else:
            out.append(c); i += 1
    return ''.join(out)


def strip_strings(line):
    return re.sub(r'"(?:\\.|[^"\\])*"', '""', line)


def source_files(root, sub):
    base = os.path.join(root, sub)
    for d, _dirs, files in os.walk(base):
        for f in sorted(files):
            if f.endswith(SRC_EXT):
                yield os.path.join(d, f)


def includes_of(path):
    with open(path, encoding='utf-8', errors='replace') as fh:
        text = strip_comments(fh.read())
    for no, line in enumerate(text.split('\n'), 1):
        m = INCLUDE.match(line)
        yield no, line, (m.group(1), m.group(2)) if m else None


def check(root):
    viol, nfiles = [], 0
    rel = lambda p: os.path.relpath(p, root).replace(os.sep, '/')

    # B1 + B2: the two modules that must stay backend-neutral
    for module, allowed_prefixes in (('shared/graphics', ('shared/graphics/',)),
                                     ('extension/graphics', ('shared/graphics/', 'extension/graphics/'))):
        for path in source_files(root, module):
            nfiles += 1
            here = os.path.dirname(path)
            for no, line, inc in includes_of(path):
                if inc:
                    kind, target = inc
                    if kind == '<':
                        if FORBIDDEN_ANGLE.match(target):
                            viol.append(('B1', rel(path), no, 'forbidden system header <%s>' % target))
                        elif target not in STD_HEADERS:
                            viol.append(('B6', rel(path), no, 'system header <%s> is not C++17 standard library' % target))
                    elif not (target.startswith(allowed_prefixes) or os.path.exists(os.path.join(here, target))):
                        viol.append(('B1', rel(path), no, 'include "%s" is outside the allowed graphics contract set' % target))
                    continue
                code = strip_strings(line)
                for rx, what in GL_SYMBOLS:
                    mm = rx.search(code)
                    if mm:
                        viol.append(('B2', rel(path), no, '%s "%s"' % (what, mm.group(0).strip())))
                        break

    # B5: opaque backend ids stay opaque outside backends
    for module in sorted(d for d in os.listdir(root) if os.path.isdir(os.path.join(root, d)) and d not in ('backend', 'docs')):
        for path in source_files(root, module):
            r = rel(path)
            if r == 'shared/graphics/BackendResourceId.h' or r.startswith('extension/graphics/null/'):
                continue
            with open(path, encoding='utf-8', errors='replace') as fh:
                text = strip_comments(fh.read())
            for no, line in enumerate(text.split('\n'), 1):
                if 'BackendIdAccess' in strip_strings(line):
                    viol.append(('B5', r, no, 'BackendIdAccess used outside a backend'))

    # B3: backends may not reach into the extension
    for path in source_files(root, 'backend'):
        nfiles += 1
        for no, _line, inc in includes_of(path):
            if inc and inc[0] == '"' and inc[1].startswith('extension/'):
                viol.append(('B3', rel(path), no, 'backend includes "%s"' % inc[1]))

    # B4: engine modules may not include the extension or a backend
    skip = {'shared', 'extension', 'backend', 'app', 'docs'}
    for name in sorted(os.listdir(root)):
        if name in skip or not os.path.isdir(os.path.join(root, name)):
            continue
        for path in source_files(root, name):
            nfiles += 1
            for no, _line, inc in includes_of(path):
                if inc and inc[0] == '"' and (inc[1].startswith('extension/') or inc[1].startswith('backend/')):
                    viol.append(('B4', rel(path), no, 'engine module includes "%s"' % inc[1]))

    # B7: the optional scene/ and render/ utilities stay isolated, in both directions
    OPT = ('extension/graphics/scene/', 'extension/graphics/render/')
    OPT_MAY_USE = ('shared/graphics/',) + OPT
    for name in sorted(os.listdir(root)):
        if not os.path.isdir(os.path.join(root, name)):
            continue
        for path in source_files(root, name):
            r = rel(path)
            inside = r.startswith(OPT)
            here = os.path.dirname(path)
            for no, _line, inc in includes_of(path):
                if not inc or inc[0] != '"':
                    continue
                target = inc[1]
                if not inside and target.startswith(OPT):
                    viol.append(('B7', r, no, 'includes the optional scene-management utility "%s"' % target))
                elif inside and not (target.startswith(OPT_MAY_USE) or target == 'extension/graphics/FiniteBits.h' or os.path.exists(os.path.join(here, target))):
                    viol.append(('B7', r, no, 'optional utility depends on "%s" (only shared/graphics, scene/, render/ and FiniteBits.h are allowed)' % target))
    return nfiles, viol


def main(argv):
    root = argv[1] if len(argv) > 1 else 'cpp'
    if not os.path.isdir(root):
        print('check_graphics_boundaries: no such directory: %s' % root)
        return 2
    nfiles, viol = check(root)
    for rule, path, no, msg in viol:
        print('%s %s:%d: %s' % (rule, path, no, msg))
    print('graphics boundaries: files=%d violations=%d' % (nfiles, len(viol)))
    return 1 if viol else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
