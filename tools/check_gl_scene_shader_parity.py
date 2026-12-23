#!/usr/bin/env python3
"""Stage 9.3b guard: cpp/backend/gl/GlesSceneShaders.h must equal what tools/gen_gl_scene_shaders.py produces from the legacy shaders.
Usage: python3 tools/check_gl_scene_shader_parity.py [SHADER_DIR]   (default: assets/shaders, then ../assets/shaders). Exit 0 OK, 1 differs, 3 shaders not found (SKIP)."""
import os, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
cands = [sys.argv[1]] if len(sys.argv) > 1 else [os.path.join(here, "..", "assets", "shaders"), os.path.join(here, "..", "..", "assets", "shaders")]
for c in cands:
    if os.path.isdir(c):
        sys.exit(subprocess.call([sys.executable, os.path.join(here, "gen_gl_scene_shaders.py"), c, "--check"]))
print("SKIP: no shader directory (pass SHADER_DIR; the project's is assets/shaders)")
sys.exit(3)
