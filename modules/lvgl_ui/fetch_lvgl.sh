#!/bin/bash
# Fetch the pinned LVGL version into ./lvgl
#
# LVGL is not vendored on the lvgl_ui branch while this is
# experimental; see doc/lvgl_ui/DESIGN.md for vendoring plans.
# Keep the version in sync with LVGL_VERSION in Makefile.

set -e

LVGL_VERSION=v9.6.0
cd "$(dirname "$0")"

if [ -f lvgl/lvgl.h ]; then
    echo "lvgl already present, remove modules/lvgl_ui/lvgl to re-fetch"
    exit 0
fi

git clone --depth 1 --branch "$LVGL_VERSION" https://github.com/lvgl/lvgl.git lvgl
