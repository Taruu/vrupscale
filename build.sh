#!/bin/sh
set -eu
cd "$(dirname "$0")"
if command -v python3 >/dev/null 2>&1; then python=python3; else python=python; fi
exec "${PYTHON:-$python}" tools/build.py "$@"
