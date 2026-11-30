#!/bin/sh
set -eu
cd "$(dirname "$0")"
export PYTHONPATH="$PWD${PYTHONPATH:+:$PYTHONPATH}"
export GRC_BLOCKS_PATH="$PWD/blocks${GRC_BLOCKS_PATH:+:$GRC_BLOCKS_PATH}"
# Finder can start .command files without Homebrew on PATH.
export PATH="$PATH:/opt/homebrew/bin:/usr/local/bin"
case "${1:-}" in
    --edit) exec gnuradio-companion xwave_receiver.grc ;;
    --compile) exec grcc -o ../build/gnu_radio xwave_receiver.grc ;;
    "") exec grcc -r -o ../build/gnu_radio xwave_receiver.grc ;;
    *) echo "Usage: $0 [--edit | --compile]" >&2; exit 2 ;;
esac
