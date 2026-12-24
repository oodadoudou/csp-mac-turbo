#!/bin/bash
# Usage: switch.sh on|off   takes effect at once and is kept for the next launch.
set -euo pipefail
case "${1:-}" in
    on) value=true ;;
    off) value=false ;;
    *) sed -n 2p "$0" && exit 1 ;;
esac
defaults write local.csp-mac-turbo enabled -bool "$value"
notifyutil -p local.csp-mac-turbo.changed
