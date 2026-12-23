#!/usr/bin/env bash
set -e
DIR="$(cd "$(dirname "$0")" && pwd)"
exec "$DIR/dosbox" -conf "$DIR/dosbox-isa-lab.conf" "$@"
