# ALPHAENGINE graphics - FULL tree, Stage 9.8 (contract v10) on top of 9.7 (v9) and 9.6
Complete graphics code (not a delta).
Apply: unzip -o ALPHAENGINE_graphics_FULL_stage98.zip -d /tmp/g && cp -r /tmp/g/ALPHAENGINE-graphics/. .
Verified in the sandbox (host fakes): every GL suite and the affected contract suites plain, 4 guards, scene + post shader parity, mutation checks. The full 8-config matrix was NOT rerun for 9.8 (run: sh tests/run_graphics_matrix.sh).
Device: -DGFXDEMO_POST (post effects), -DGFXDEMO_FOLIAGE (instanced boxes; log: gfxstreams: inst=<draws>/<instances> instSkip=<n>).
Design + deviations: cpp/docs/Graphics_9_7_9_8_Design.md
