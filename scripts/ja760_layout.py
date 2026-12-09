"""Generate the native FP16/Q8 conversion recipe from the pinned Japanese checkpoint."""
import argparse
import base64
import hashlib
import io
import json
import struct
import zlib
from pathlib import Path

import numpy as np


def make_layout(source, mel_filters, destination):
    weights = source / "model.safetensors"
    with weights.open("rb") as f:
        assert hashlib.file_digest(f, "sha256").hexdigest() == "e477931ae79334d5aea1acf5fe0aea4f820047409eab1cb55ad409708b941d47"
        f.seek(0)
        header = json.loads(f.read(struct.unpack("<Q", f.read(8))[0]))
        start = f.tell()
    config = json.loads((source / "config.json").read_text())
    mapping = list(map(int, (source / "mapping.txt").read_text().splitlines()))
    vocab = json.loads((source / "vocab.json").read_text())
    assert len(mapping) == config["vocab_size"] and sorted(set(mapping)) == mapping
    assert mapping[len(vocab):] == list(range(50257, 51866))
    visible = [*range(33, 127), *range(161, 173), *range(174, 256)]
    decoder = {chr(i): i for i in visible}
    decoder.update({chr(256+n): b for n,b in enumerate(i for i in range(256) if i not in visible)})
    tokens = [b"[YOGURT_PRUNED]"] * 50257  # Also recognized by the existing GGML conversion.
    for token, i in vocab.items():
        tokens[mapping[i]] = bytes(decoder[c] for c in token)
    prefix = io.BytesIO()
    def ints(*values):
        prefix.write(struct.pack(f"<{len(values)}i", *values))
    ints(0x67676D6C, 51866, config["max_source_positions"], config["d_model"], config["encoder_attention_heads"],
         config["encoder_layers"], config["max_target_positions"], config["d_model"], config["decoder_attention_heads"],
         config["decoder_layers"], config["num_mel_bins"], 1)
    with np.load(mel_filters) as data:
        filters = data["mel_128"].astype("<f4")
        ints(*filters.shape)
        prefix.write(filters.tobytes())
    ints(len(tokens))
    for token in tokens:
        ints(len(token))
        prefix.write(token)
    replacements = dict(layers="blocks", self_attn="attn", encoder_attn="cross_attn", self_attn_layer_norm="attn_ln",
                        encoder_attn_layer_norm="cross_attn_ln", fc1="mlp.0", fc2="mlp.2", final_layer_norm="mlp_ln",
                        q_proj="query", k_proj="key", v_proj="value", out_proj="out")
    tensors = []
    for key, meta in header.items():
        if key == "__metadata__":
            continue
        assert meta["dtype"] == "F16" and key.startswith("model.")
        name = ".".join(replacements.get(k,k) for k in key[6:].split("."))
        name = name.replace("encoder.layer_norm.", "encoder.ln_post.").replace("decoder.layer_norm.", "decoder.ln.")
        name = name.replace("embed_positions.weight", "positional_embedding").replace("embed_tokens.weight", "token_embedding.weight")
        shape = list(meta["shape"])
        if name == "decoder.token_embedding.weight":
            assert shape[0] == len(mapping)
            shape[0] = 51866
        fp32 = len(shape) == 1 or name.endswith("positional_embedding")
        if name in ("encoder.conv1.bias", "encoder.conv2.bias"):
            shape = [shape[0], 1]
        tensors.append([name, start + meta["data_offsets"][0], 0 if fp32 else 1, shape[::-1]])
    recipe = json.dumps(dict(prefix=base64.b64encode(prefix.getvalue()).decode(), tensors=tensors,
                             embeddingRows=mapping), separators=(",", ":")).encode()
    destination.write_bytes(struct.pack(">I",len(recipe)) + zlib.compress(recipe,9))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("source", "mel_filters", "destination"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    make_layout(args.source, args.mel_filters, args.destination)
