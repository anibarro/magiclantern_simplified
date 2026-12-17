#!/usr/bin/env python3
"""Host test of mlv_play's MLP renderer (modules/raw_video/mlv_play/mlp_render.h)."""
import os, subprocess, sys, tempfile
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = os.path.join(root, 'tests', 'mlv_play', 'test_mlp_render.c')
with tempfile.TemporaryDirectory() as d:
    exe = os.path.join(d, 'test_mlp_render')
    subprocess.check_call(['cc', '-O2', '-Wall', '-Wextra', '-Werror', '-o', exe, src, '-lm'])
    sys.exit(subprocess.call([exe]))
