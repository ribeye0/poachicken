#!/bin/sh
root=$(dirname "$(readlink -f -- "$0")") || exit 1
if [ ! -x "$root/app/poachicken" ] && [ -x "$root/cache/updates/install-poachicken-update" ]; then
    "$root/cache/updates/install-poachicken-update" recover || exit 1
fi
exec "$root/app/poachicken" "$@"
