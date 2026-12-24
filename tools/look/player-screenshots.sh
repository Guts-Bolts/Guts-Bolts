#!/usr/bin/env bash
# Takes pictures of the Player's main pages, so they can be put next to the
# website's (the Player should always look like the site: docs/design-match.md).
#   tools/look/player-screenshots.sh build/GutsAndBoltsPlayer look/
# Needs a screen: on Linux CI it runs under xvfb-run. Every picture is 1280x720,
# the Player's normal window size. A page that fails is skipped, not fatal.
set -u
player="${1:-build/GutsAndBoltsPlayer}"
out="${2:-look}"
frames="${GB_LOOK_FRAMES:-240}"
mkdir -p "$out"
shoot() {   # name, then the Player's own options
    local name="$1"; shift
    if timeout 120 "$player" "$@" --screenshot "$out/player-$name.png" --frames "$frames" >"$out/player-$name.log" 2>&1; then
        echo "ok   $name"
    else
        echo "fail $name (see $out/player-$name.log)"
    fi
}
shoot home
shoot login     --page login
shoot games     --page games
shoot catalog   --page catalog
shoot create    --page create
shoot bolts     --page bolts
shoot people    --page people
shoot groups    --page groups
shoot forum     --page forum
shoot friends   --page friends
shoot avatar    --page avatar
shoot settings  --page settings
ls -l "$out"
