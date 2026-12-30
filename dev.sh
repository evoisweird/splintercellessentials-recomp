#!/bin/sh
# Run a command inside the build container; only this folder is visible to it.
here=$(cd "$(dirname "$0")" && pwd)
exec podman run --rm --network=none --security-opt label=disable --memory=20g -v "$here:/work" -w /work splintercell-dev "$@"
