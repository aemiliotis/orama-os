#!/bin/sh
# One command: install what is missing (asks first), download the model, build and start Orama OS in QEMU.
set -e
cd "$(dirname "$0")"
missing=""
need() { command -v "$1" >/dev/null 2>&1 || missing="$missing $2"; }
need gcc build-essential; need make build-essential; need curl curl; need python3 python3
need grub-mkrescue grub-common; need xorriso xorriso; need mformat mtools; need qemu-system-i386 qemu-system-x86
[ -d /usr/lib/grub/i386-pc ] || missing="$missing grub-pc-bin"
[ -d /usr/lib/grub/x86_64-efi ] || missing="$missing grub-efi-amd64-bin"
if [ -n "$missing" ]; then
    command -v apt-get >/dev/null 2>&1 || { echo "Please install:$missing"; exit 1; }
    printf 'Install these packages with sudo?%s [y/N] ' "$missing"; read -r a
    [ "$a" = y ] || exit 1
    sudo apt-get update && sudo apt-get install -y $missing
fi
[ -w /dev/kvm ] || echo "Note: no access to /dev/kvm, so the assistant will be very slow in QEMU."
exec make run
