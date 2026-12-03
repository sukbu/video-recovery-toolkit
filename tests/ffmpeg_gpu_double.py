#!/usr/bin/env python3
"""Simulate GPU availability and failures while delegating media work to FFmpeg."""
import os
from pathlib import Path
import sys


args = sys.argv[1:]
scenario = os.environ['VRT_TEST_GPU']
ffmpeg = os.environ['VRT_TEST_REAL_FFMPEG']

if '-hwaccels' in args:
    print('Hardware acceleration methods:\ncuda')
    sys.exit(0)
if '-init_hw_device' in args:
    sys.exit(1 if scenario == 'no-device' else 0)
if '-hwaccel' in args:
    assert args[args.index('-hwaccel') + 1] == 'cuda'
    assert args[args.index('-hwaccel_output_format') + 1] == 'cuda'
    assert args[args.index('-c:v') + 1] == 'wrapped_avframe'
    assert args[args.index('-pix_fmt') + 1] == '+cuda'
    if scenario == 'window-error' and float(args[args.index('-ss') + 1]) > 0:
        print('Simulated GPU decode error', file=sys.stderr)
        sys.exit(1)
    for option in ('-hwaccel', '-hwaccel_output_format'):
        pos = args.index(option)
        del args[pos:pos + 2]
    args[args.index('-pix_fmt') + 1] = '+yuv420p'

if '-encoders' in args:
    print(' V....D h264_nvenc           NVIDIA test encoder')
    sys.exit(0)
if scenario == 'force-mkv' and args[-1].endswith('remux_mp4.mp4'):
    sys.exit(1)
if scenario.startswith('encode-'):
    if args[-1].endswith(('remux_mp4.mp4', 'remux_mkv.mkv')):
        sys.exit(1)
    if 'h264_nvenc' in args:
        if scenario == 'encode-error' and args[-1] != '-':
            Path(args[-1]).write_bytes(b'failed partial output')
            sys.exit(1)
        args[args.index('h264_nvenc')] = 'libx264'
        args[args.index('p4')] = 'fast'
        for option in ('-rc', '-cq', '-b:v'):
            pos = args.index(option)
            del args[pos:pos + 2]

os.execv(ffmpeg, [ffmpeg, *args])
