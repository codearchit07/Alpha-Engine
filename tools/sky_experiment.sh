#!/bin/sh
# Sky shader experiments for the demo A/B (NOT for committing). Swaps assets/shaders/sky.frag for an experimental variant and regenerates
# cpp/backend/gl/GlesSceneShaders.h from it, so the module runs the variant. `restore` puts the original back and regenerates.
#   sh tools/sky_experiment.sh apply approx|notex|const [SHADER_DIR]    (default SHADER_DIR=assets/shaders)
#   sh tools/sky_experiment.sh restore [SHADER_DIR]
#   sh tools/sky_experiment.sh status [SHADER_DIR]
# Variants (tools/sky_experiments/): approx = polynomial atan2/asin; notex = trig kept, texture fetch removed; const = constant colour.
# The legacy engine reads the same assets/shaders/sky.frag: run `restore` before building the game.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
cmd=${1:-status}
case "$cmd" in
  apply) variant=${2:-}; dir=${3:-assets/shaders} ;;
  *)     variant=;       dir=${2:-assets/shaders} ;;
esac
frag="$dir/sky.frag"; orig="$dir/sky.frag.orig"
[ -f "$frag" ] || { echo "no $frag (run from the project root or pass SHADER_DIR)"; exit 2; }
case "$cmd" in
  apply)
    [ -f "$HERE/sky_experiments/$variant.frag" ] || { echo "unknown variant '$variant' (approx, notex, const)"; exit 2; }
    [ -f "$orig" ] || cp "$frag" "$orig"                      # keep the very first original only
    cp "$HERE/sky_experiments/$variant.frag" "$frag"
    python3 "$HERE/gen_gl_scene_shaders.py" "$dir"
    echo "sky experiment '$variant' ACTIVE. Rebuild the demo (GFXDEMO=1 ./buildA7.sh), run ~30 s, read the gfxab: lines. Then: sh tools/sky_experiment.sh restore" ;;
  restore)
    if [ -f "$orig" ]; then mv "$orig" "$frag"; fi
    python3 "$HERE/gen_gl_scene_shaders.py" "$dir"
    echo "original sky.frag restored and GlesSceneShaders.h regenerated" ;;
  status)
    if [ -f "$orig" ]; then
      for v in approx notex const; do cmp -s "$frag" "$HERE/sky_experiments/$v.frag" && echo "ACTIVE experiment: $v (original saved as $orig)" && exit 0; done
      echo "an experiment backup exists ($orig) but sky.frag matches no variant"; exit 1
    else echo "no experiment active (no $orig)"; fi ;;
  *) echo "usage: $0 apply approx|notex|const | restore | status"; exit 2 ;;
esac
