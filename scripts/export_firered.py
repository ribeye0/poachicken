"""Export the pinned FireRedVAD offline network in the order used by firered.cpp."""
from pathlib import Path
from hashlib import sha256
import argparse
import numpy as np
from fireredvad import FireRedVad

parser = argparse.ArgumentParser()
parser.add_argument("model_dir", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
for name, digest in {
    "model.pth.tar": "63f4fb1b00a6b8607c118dd48efc18d5e40d67d99b7bf9aa7a8d61540cf23d71",
    "cmvn.ark": "c87f6f13edf0f0ec7535ddfc9cc3387d9268cb234b70182d566c5e2edf3ca473",
}.items():
    if sha256((args.model_dir / name).read_bytes()).hexdigest() != digest:
        raise ValueError(f"Unexpected FireRedVAD weight: {name}")

vad = FireRedVad.from_pretrained(str(args.model_dir))
net = vad.vad_model.dfsmn
with args.output.open("wb") as out:
    def tensor(value):
        np.asarray(value.detach().numpy(), dtype="<f4").tofile(out)

    def linear(layer):
        tensor(layer.weight.T)
        if layer.bias is not None:
            tensor(layer.bias)

    def memory(layer):
        tensor(layer.lookback_filter.weight[:, 0, :].T)
        tensor(layer.lookahead_filter.weight[:, 0, :].T)

    for value in (vad.audio_feat.cmvn.means, vad.audio_feat.cmvn.inverse_std_variances):
        np.asarray(value, dtype="<f8").tofile(out)
    linear(net.fc1[0])
    linear(net.fc2[0])
    memory(net.fsmn1)
    for block in net.fsmns:
        linear(block.fc1[0])
        linear(block.fc2)
        memory(block.fsmn)
    linear(net.dnns[0])
    linear(vad.vad_model.out)
