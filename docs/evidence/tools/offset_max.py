#!/usr/bin/env python3
"""Why nvEvoMakeRoom can never find room on a dead GPU: recompute its free-space arithmetic from the driver source.

Usage: offset_max.py <path to a pristine open-gpu-kernel-modules 620.85.02 tree> [PUT ...]
PUT values default to the two seen in the journal (4036 and 4040, from "2:0:4048:PUT").

Source facts used (620.85.02):
- nvkms-types.h:78-79   NV_DMA_EVO_PUSH_BUFFER_SIZE, NV_DMA_EVO_PUSH_BUFFER_PAD_SIZE
- nvkms-rm.c:3039-3040  offset_max = SIZE - PAD_SIZE
- nvkms-dma.c:32        NV_DMA_PUSHER_CHASE_PAD
- nvkms-dma.c:134-141   GET above offset_max is clamped to offset_max; if PUT + CHASE_PAD*4 >= GET, free count = 0
"""
import os
import re
import sys

tree = sys.argv[1]
puts = [int(p) for p in sys.argv[2:]] or [4036, 4040]


def define(path, name):
    text = open(os.path.join(tree, path), encoding='utf-8').read()
    expr = re.search(r'#define\s+' + name + r'\s+(.+)', text).group(1).strip()
    if not re.fullmatch(r'[\d\s*()+-]+', expr):
        raise SystemExit(f'unexpected expression for {name}: {expr}')
    return int(eval(expr))  # digits and operators only (checked above)


size = define('src/nvidia-modeset/include/nvkms-types.h', 'NV_DMA_EVO_PUSH_BUFFER_SIZE')
pad = define('src/nvidia-modeset/include/nvkms-types.h', 'NV_DMA_EVO_PUSH_BUFFER_PAD_SIZE')
chase = define('src/nvidia-modeset/src/nvkms-dma.c', 'NV_DMA_PUSHER_CHASE_PAD')
offset_max = size - pad
print(f'NV_DMA_EVO_PUSH_BUFFER_SIZE = {size}')
print(f'NV_DMA_EVO_PUSH_BUFFER_PAD_SIZE = {pad}')
print(f'NV_DMA_PUSHER_CHASE_PAD = {chase}')
print(f'offset_max = {offset_max}  (the GET value 4048 in the log equals this clamp value: {offset_max == 4048})')
for put in puts:
    lhs = put + chase * 4
    print(f'PUT {put}: PUT + CHASE_PAD*4 = {lhs} >= GET(clamped) {offset_max} -> fifo_free_count = 0 forever: '
          f'{lhs >= offset_max}')
