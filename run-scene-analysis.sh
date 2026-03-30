#!/bin/bash

set -euo pipefail

BASE_DIR="star-sim-test"
SCENE_NAME=""

while [[ $# -gt 0 ]]; do
  case $1 in
    -b|--base)
      BASE_DIR="$2"
      shift 2
      ;;
    -s|--scene)
      SCENE_NAME="$2"
      shift 2
      ;;
    *)
      echo "unknown parameter: $1"
      echo "usage: $0 [-b|--base base_dir] [-s|--scene scene_name]"
      exit 1
      ;;
  esac
done

RESULT_ROOT="res/$BASE_DIR"

if [ ! -d "$RESULT_ROOT" ]; then
  echo "result root not found: $RESULT_ROOT"
  exit 1
fi

analyze_scene() {
  local scene_dir="$1"
  echo "==== analyse scene: $(basename "$scene_dir") ===="
  python3 scripts/analyze_scene_results.py --scene-dir "$scene_dir"
}

if [ -n "$SCENE_NAME" ]; then
  analyze_scene "$RESULT_ROOT/$SCENE_NAME"
else
  shopt -s nullglob
  for scene_dir in "$RESULT_ROOT"/*; do
    [ -d "$scene_dir" ] || continue
    analyze_scene "$scene_dir"
  done
fi
