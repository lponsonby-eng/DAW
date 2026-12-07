#!/usr/bin/env bash
# Builds surgepy (Surge XT's Python bindings) into ./.venv and fetches the
# Surge source, whose factory presets the renderer uses. Takes ~10-20 min.
# Needs: git, cmake, a C++17 compiler, Python 3.11 with venv.
set -euo pipefail
cd "$(dirname "$0")"

SURGE_COMMIT=5bc43b6a4abaa4d132c71df3b7ea89b80777a14b  # Surge XT 1.4 main, 2026-11-29

if [ ! -d vendor/surge/.git ]; then
  mkdir -p vendor
  git init -q vendor/surge
  git -C vendor/surge remote add origin https://github.com/surge-synthesizer/surge.git
fi
git -C vendor/surge fetch -q --depth 1 origin "$SURGE_COMMIT"
git -C vendor/surge checkout -q "$SURGE_COMMIT"
git -C vendor/surge submodule update -q --init --recursive --depth 1

PYTHON="${PYTHON:-python3.11}"
"$PYTHON" -c 'import sys; assert sys.version_info[:2] == (3, 11), f"Python 3.11 required, got {sys.version}"'
[ -d .venv ] || "$PYTHON" -m venv .venv
.venv/bin/pip install -q --upgrade pip wheel
CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-4}" .venv/bin/pip install ./vendor/surge/src/surge-python
.venv/bin/pip install -r requirements.txt
.venv/bin/python -c "import surgepy; print('surgepy', surgepy.getVersion())"
