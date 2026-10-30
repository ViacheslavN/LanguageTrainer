"""Export the wav2vec2 phoneme recognizer to ONNX for LanguageTrainer.

Produces in --out:
    model.onnx      input "input_values" [1, samples] float32 (16 kHz mono, normalized)
                    output "logits" [1, frames, vocab] float32, frames = 20 ms each
    vocab.json      token -> id, exactly the tokenizer's vocabulary
    model.json      what the C++ side needs to reproduce the Python pipeline:
                    sample rate, normalization, blank / delimiter tokens, versions
    golden/*.json   (with --wav) the phones PyTorch recognizes for each WAV, used by the
                    C++ tests to prove the ONNX port hears the same

Preprocessing and decoding here are the ones the C++ recognizer implements: the
feature extractor's zero-mean / unit-variance normalization, per-frame argmax,
CTC collapse, blank and word delimiter dropped, confidence = the maximum softmax
probability over a phone's frames.

Needs only torch, transformers, onnx, onnxruntime (and soundfile, librosa for --wav):
no tokenizer backend (phonemizer / espeak-ng) - the vocabulary and the special tokens
are read from vocab.json and tokenizer_config.json directly. export_wav2vec2.bat sets
up such an environment.

Usage:
    python export_wav2vec2.py --out F:/models/wav2vec2-phoneme
    python export_wav2vec2.py --model F:/models/wav2vec2-source --out F:/models/wav2vec2-phoneme
    python export_wav2vec2.py --out F:/models/wav2vec2-phoneme --golden-only --wav F:/models/wav2vec2-phoneme/recordings

    --model is a Hugging Face id (default, at --revision) or a local directory with
            config.json, preprocessor_config.json, vocab.json, tokenizer_config.json and the weights.
    --wav takes files or folders (all *.wav in them), e.g. the phrases the test app saved.
    --golden-only keeps the existing model.onnx and only writes golden/ for the WAVs.
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

import numpy as np

DEFAULT_MODEL = "facebook/wav2vec2-xlsr-53-espeak-cv-ft"
DEFAULT_REVISION = "2c733782da5604684829819a5eb744c193fe9398"   # the commit the catalogue pins
SAMPLE_RATE = 16_000
FRAME_STRIDE = 320  # samples per CTC frame (product of the conv strides)


def model_file(model_id: str, revision: str, name: str, required: bool = True) -> Path | None:
    """A file of the model: from the local directory, or downloaded from the Hub."""
    local = Path(model_id)
    if local.is_dir():
        path = local / name
        if path.is_file():
            return path
        if required:
            raise FileNotFoundError(f"{path} is missing")
        return None
    from huggingface_hub import hf_hub_download
    try:
        return Path(hf_hub_download(model_id, name, revision=revision))
    except Exception:
        if required:
            raise
        return None


def token_text(value) -> str | None:
    """tokenizer_config.json stores tokens as strings or as {"content": ...} objects."""
    if isinstance(value, dict):
        return value.get("content")
    return value


class Vocabulary:
    """What Wav2Vec2(Phoneme)CTCTokenizer would provide for decoding, without the tokenizer
    class itself (whose phoneme variant needs the phonemizer package and espeak-ng)."""

    def __init__(self, model_id: str, revision: str):
        self.token_to_id = json.loads(model_file(model_id, revision, "vocab.json").read_text(encoding="utf-8"))
        settings = {}
        for name in ("special_tokens_map.json", "tokenizer_config.json"):   # the latter wins
            path = model_file(model_id, revision, name, required=False)
            if path is not None:
                settings.update(json.loads(path.read_text(encoding="utf-8")))
        self.pad_token = token_text(settings.get("pad_token")) or "<pad>"
        self.word_delimiter_token = token_text(settings.get("word_delimiter_token", "|"))
        if self.pad_token not in self.token_to_id:
            raise ValueError(f"the pad (CTC blank) token {self.pad_token!r} is not in vocab.json")
        self.pad_token_id = int(self.token_to_id[self.pad_token])
        self.id_to_token = {int(i): t for t, i in self.token_to_id.items()}

    def token(self, token_id: int) -> str | None:
        return self.id_to_token.get(int(token_id))


def load(model_id: str, revision: str):
    import torch
    from transformers import Wav2Vec2FeatureExtractor, Wav2Vec2ForCTC

    hub = {} if Path(model_id).is_dir() else {"revision": revision}
    feature_extractor = Wav2Vec2FeatureExtractor.from_pretrained(model_id, **hub)
    vocabulary = Vocabulary(model_id, revision)
    model = Wav2Vec2ForCTC.from_pretrained(model_id, **hub)
    model.eval()
    torch.set_grad_enabled(False)
    if model.config.vocab_size != len(vocabulary.token_to_id):
        print(f"WARNING: the model has {model.config.vocab_size} outputs, vocab.json {len(vocabulary.token_to_id)} tokens")
    return feature_extractor, vocabulary, model


def prepare_waveform(path: Path) -> np.ndarray:
    """Mono, 16 kHz (librosa's default soxr_hq resampler, as the C++ recorder uses soxr HQ)."""
    import librosa
    import soundfile as sf

    wav, sr = sf.read(str(path), dtype="float32", always_2d=False)
    if wav.ndim > 1:
        wav = wav.mean(axis=int(np.argmin(wav.shape)))
    if sr != SAMPLE_RATE:
        wav = librosa.resample(wav, orig_sr=sr, target_sr=SAMPLE_RATE)
    return np.ascontiguousarray(wav, dtype=np.float32)


def recognize_torch(feature_extractor, vocabulary, model, wav16: np.ndarray):
    """Normalization, per-frame argmax, CTC collapse, max-pooled confidence (what the C++ side does)."""
    import torch

    inputs = feature_extractor(wav16, sampling_rate=SAMPLE_RATE, return_tensors="pt")
    with torch.no_grad():
        logits = model(inputs.input_values).logits
    probs = logits.softmax(dim=-1)[0]
    frame_ids = probs.argmax(dim=-1).tolist()
    frame_conf = probs.max(dim=-1).values.tolist()

    blank_id = vocabulary.pad_token_id
    delimiter = vocabulary.word_delimiter_token

    phones = []
    i, n = 0, len(frame_ids)
    while i < n:
        j = i
        while j + 1 < n and frame_ids[j + 1] == frame_ids[i]:
            j += 1
        token_id = frame_ids[i]
        if token_id != blank_id:
            token = vocabulary.token(token_id)
            if token and token != delimiter:
                phones.append({"ipa": token, "confidence": max(frame_conf[i:j + 1]),
                               "first_frame": i, "last_frame": j})
        i = j + 1
    return inputs.input_values.numpy(), logits.numpy(), phones


class LogitsOnly:
    """Wav2Vec2ForCTC returns a ModelOutput; the exporter wants a plain tensor."""

    @staticmethod
    def wrap(model):
        import torch

        class Wrapper(torch.nn.Module):
            def __init__(self, inner):
                super().__init__()
                self.inner = inner

            def forward(self, input_values):
                return self.inner(input_values).logits

        return Wrapper(model).eval()


def export(model, path: Path, opset: int) -> None:
    import torch

    dummy = torch.randn(1, SAMPLE_RATE, dtype=torch.float32)
    kwargs = dict(
        input_names=["input_values"],
        output_names=["logits"],
        dynamic_axes={"input_values": {1: "samples"}, "logits": {1: "frames"}},
        opset_version=opset,
        do_constant_folding=True,
    )
    try:
        # torch >= 2.5: keep the TorchScript exporter, which handles wav2vec2 well.
        torch.onnx.export(LogitsOnly.wrap(model), (dummy,), str(path), dynamo=False, **kwargs)
    except TypeError:
        torch.onnx.export(LogitsOnly.wrap(model), (dummy,), str(path), **kwargs)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--model", default=DEFAULT_MODEL, help="Hugging Face id or local directory")
    parser.add_argument("--revision", default=DEFAULT_REVISION, help="commit of a Hugging Face model")
    parser.add_argument("--out", required=True, type=Path, help="output directory")
    parser.add_argument("--wav", nargs="*", type=Path, default=[], help="WAV files for verification and golden data")
    parser.add_argument("--opset", type=int, default=17)
    parser.add_argument("--golden-only", action="store_true", help="skip the export, only verify and write golden/")
    parser.add_argument("--name", help="model name recorded in model.json (default: --model)")
    args = parser.parse_args()

    wavs = []
    for item in args.wav:
        wavs.extend(sorted(item.glob("*.wav")) if item.is_dir() else [item])
    args.wav = wavs

    import onnx
    import onnxruntime as ort
    import torch
    import transformers

    args.out.mkdir(parents=True, exist_ok=True)
    print(f"loading {args.model} ...")
    feature_extractor, vocabulary, model = load(args.model, args.revision)

    onnx_path = args.out / "model.onnx"
    if args.golden_only:
        if not onnx_path.exists():
            print(f"error: {onnx_path} does not exist; run without --golden-only first")
            return 2
    else:
        t0 = time.time()
        print(f"exporting to {onnx_path} (opset {args.opset}) ...")
        export(model, onnx_path, args.opset)
        # a path, not a loaded model: the checker then also handles models over 2 GB
        onnx.checker.check_model(str(onnx_path))
        print(f"  done in {time.time() - t0:.0f} s, {onnx_path.stat().st_size / 1e6:.0f} MB")

    vocab = vocabulary.token_to_id
    (args.out / "vocab.json").write_text(json.dumps(vocab, ensure_ascii=False, indent=1), encoding="utf-8")

    metadata = {
        "model": args.name or args.model,
        "sample_rate": SAMPLE_RATE,
        "frame_stride": FRAME_STRIDE,
        "do_normalize": bool(getattr(feature_extractor, "do_normalize", True)),
        "blank_token": vocabulary.pad_token,
        "blank_id": vocabulary.pad_token_id,
        "word_delimiter_token": vocabulary.word_delimiter_token,
        "vocab_size": len(vocab),
        "input": "input_values",
        "output": "logits",
        "export": {"torch": torch.__version__, "transformers": transformers.__version__,
                   "onnx": onnx.__version__, "opset": args.opset},
    }
    (args.out / "model.json").write_text(json.dumps(metadata, ensure_ascii=False, indent=1), encoding="utf-8")
    print(f"  vocab: {len(vocab)} tokens, blank '{metadata['blank_token']}' = {metadata['blank_id']}, "
          f"delimiter {metadata['word_delimiter_token']!r}, normalize {metadata['do_normalize']}")

    # Verification: the same audio through PyTorch and ONNX Runtime.
    session = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
    tests = [("random 1.5 s", np.random.default_rng(0).standard_normal(int(1.5 * SAMPLE_RATE)).astype(np.float32) * 0.1)]
    for wav_path in args.wav:
        tests.append((wav_path.name, prepare_waveform(wav_path)))

    golden_dir = args.out / "golden"
    if args.wav:
        golden_dir.mkdir(exist_ok=True)

    worst = 0.0
    for name, wav16 in tests:
        input_values, logits_torch, phones = recognize_torch(feature_extractor, vocabulary, model, wav16)
        logits_onnx = session.run(["logits"], {"input_values": input_values})[0]
        diff = float(np.abs(logits_torch - logits_onnx).max())
        same_ids = bool((logits_torch.argmax(-1) == logits_onnx.argmax(-1)).all())
        worst = max(worst, diff)
        print(f"  {name}: {wav16.size / SAMPLE_RATE:.2f} s, {logits_torch.shape[1]} frames, "
              f"max |torch - onnx| = {diff:.2e}, argmax identical: {same_ids}, "
              f"phones: {' '.join(p['ipa'] for p in phones)}")
        if name != tests[0][0]:
            record = {"wav": name, "samples": int(wav16.size), "frames": int(logits_torch.shape[1]),
                      "phones": phones}
            (golden_dir / (Path(name).stem + ".json")).write_text(
                json.dumps(record, ensure_ascii=False, indent=1), encoding="utf-8")
            # the exact 16 kHz input, so the C++ test does not depend on its own resampler
            wav16.astype("<f4").tofile(golden_dir / (Path(name).stem + ".f32"))

    if worst > 1e-2:
        print(f"WARNING: ONNX differs from PyTorch by up to {worst:.2e}")
        return 1
    print("OK: ONNX matches PyTorch")
    return 0


if __name__ == "__main__":
    sys.exit(main())
