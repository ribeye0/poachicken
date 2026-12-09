"""Rebuild the compact conversion recipe from the pinned original and verified F16 export."""
import argparse
import ast
import base64
import json
import math
from pathlib import Path
import struct
import zlib

from prepare_model import F16_SHA, digest

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('safetensors', type=Path)
    parser.add_argument('f16', type=Path)
    parser.add_argument('whisper_source', type=Path)
    args = parser.parse_args()
    assert digest(args.f16) == F16_SHA
    converter = args.whisper_source / 'models/convert-h5-to-ggml.py'
    mapping = next(ast.literal_eval(node.value) for node in ast.parse(converter.read_text()).body
                   if isinstance(node, ast.Assign) and ast.unparse(node.targets[0]) == 'conv_map')
    with args.safetensors.open('rb') as src:
        header = json.loads(src.read(struct.unpack('<Q', src.read(8))[0]))
        base = src.tell()
    offsets = {}
    for key, tensor in header.items():
        if key == '__metadata__': continue
        parts = key.removeprefix('model.').split('.')
        if parts[1] == 'layers':
            op = '.'.join(parts[3:-1])
            mapped = 'cross_attn.key' if op == 'encoder_attn.k_proj' else mapping[op]
            name = '.'.join([parts[0], 'blocks', parts[2], mapped, parts[-1]])
        else:
            name = '.'.join(parts)
            name = mapping.get(name, name)
        assert tensor['dtype'] == 'BF16'
        offsets[name] = (base + tensor['data_offsets'][0], math.prod(tensor['shape']))
    with args.f16.open('rb') as f:
        def ints(n): return struct.unpack('<'+'i'*n, f.read(4*n))
        f.seek(48)
        f.seek(math.prod(ints(2))*4, 1)
        for _ in range(ints(1)[0]): f.seek(ints(1)[0], 1)
        size = f.tell()
        f.seek(0)
        prefix = base64.b64encode(f.read(size)).decode()
        tensors = []
        while f.tell() < args.f16.stat().st_size:
            ndim, length, dtype = ints(3)
            dims = ints(ndim)
            name = f.read(length).decode()
            offset, count = offsets[name]
            assert count == math.prod(dims)
            tensors.append([name, offset, dtype, dims])
            f.seek(count * (4 if dtype == 0 else 2), 1)
    recipe = json.dumps(dict(prefix=prefix, tensors=tensors), separators=(',', ':')).encode()
    target = Path(__file__).resolve().parents[1] / 'assets/ja-zh-layout.qz'
    target.write_bytes(struct.pack('>I',len(recipe)) + zlib.compress(recipe,9))

if __name__ == '__main__':
    main()
