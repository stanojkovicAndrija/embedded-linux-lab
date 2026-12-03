#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"

bash "$SCRIPT_DIR/build-docker.sh" bash scripts/build-kernel.sh "$@"
exec bash "$SCRIPT_DIR/run-qemu.sh"