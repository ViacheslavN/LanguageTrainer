"""Compare the C++ pipeline with the reference Python pipeline on recorded phrases.

    pipeline_check.bat <reference root> [wav files or folders]      (sets up the environment)

    python pipeline_check.py --reference <root> --source-model <dir> --onnx-model <dir>
                             [--cpp <PipelineCheck.exe>] [--text "phrase"] [wav files or folders]

<reference root> is the folder of the reference Python application that holds the
'pronunciation' package. Its phoneme engine runs unchanged - real wav2vec2 in PyTorch,
phonemizer + espeak-ng 1.52.0, panphon, librosa - with only the host configuration set
here (local model folder, en-us, "ceiling" mode, a temporary log folder, no per-user
calibration).

Each recording is analysed twice on both sides:
  global   no TTS take: the calibrated "good" anchor
  ceiling  a 24 kHz copy of the recording as the TTS take: it is resampled to 16 kHz
           (librosa/soxr vs the C++ soxr), recognized, and its distance is the anchor

The phrase of x.wav is read from x.txt beside it (the test app writes it) or --text.
Default inputs: <onnx model>/recordings/*.wav.

For each file it prints both pipelines' heard phones, score and grade, and every field
that differs. When the recognized phones differ, the PyTorch and ONNX logits of the same
input are compared frame by frame to show whether the export or the C++ code differs.
"""

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import numpy as np
import soundfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent.parent


def find_cpp() -> Path:
    found = sorted(ROOT.glob("cmake-build-*/**/PipelineCheck.exe"), key=lambda p: p.stat().st_mtime, reverse=True)
    found += sorted(ROOT.glob("build*/**/PipelineCheck.exe"), key=lambda p: p.stat().st_mtime, reverse=True)
    if not found:
        sys.exit("PipelineCheck.exe not found under the build folders; build it or pass --cpp")
    return found[0]


def collect_wavs(inputs, onnx_model: Path):
    paths = [Path(p) for p in inputs] or [onnx_model / "recordings"]
    wavs = []
    for path in paths:
        wavs += sorted(path.glob("*.wav")) if path.is_dir() else [path]
    return wavs


def phrase_of(wav: Path, text: str) -> str:
    if text:
        return text
    sidecar = wav.with_suffix(".txt")
    return sidecar.read_text(encoding="utf-8-sig").strip() if sidecar.exists() else ""


def load_reference(root: Path, source_model: Path, work: Path):
    sys.path.insert(0, str(root))
    from pronunciation.phoneme import config as rconfig
    from pronunciation.phoneme import speech

    rconfig.configure(rconfig.AnalyzerConfig(
        model_name=str(source_model), device="cpu", espeak_language="en-us", good_mode="ceiling",
        log_dir=work / "logs", user_name="", calibration_file=work / "no-user-calibration.json"))

    captured = {"calls": []}   # every recognition: (raw string, seconds, 16 kHz input)
    original_recognize = speech._recognize_argmax

    def recognize_argmax(wav16, device):
        started = time.perf_counter()
        raw = original_recognize(wav16, device)
        captured["calls"].append((raw, time.perf_counter() - started, wav16))
        return raw

    speech._recognize_argmax = recognize_argmax
    speech.load_models()
    return speech, captured


def result_json(r):
    return {
        "score": r.score, "phoneme_score": r.phoneme_score, "recall": r.recall,
        "per_phone_distance": r.per_phone_distance, "bad_baseline": r.bad_baseline, "good_anchor": r.good_anchor,
        "bucket": r.bucket, "user_percent": r.user_percent, "grade": r.grade, "grade_value": r.grade_value,
        "passed": r.passed, "feedback": r.feedback, "words_with_errors": r.words_with_errors,
        "expected_phonemes": r.expected_phonemes, "transcribed_phonemes": r.transcribed_phonemes,
        "reference_words": r.reference_words, "word_errors": r.word_errors,
        "recognized_units": r.recognized_units, "weak_phonemes": r.weak_phonemes,
    }


def logits_report(speech, wav16, onnx_path: Path, session_holder: dict) -> str:
    """PyTorch vs ONNX Runtime logits of the same preprocessed input."""
    import onnxruntime
    import torch

    if "session" not in session_holder:
        session_holder["session"] = onnxruntime.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
    session = session_holder["session"]
    inputs = speech._processor(wav16, sampling_rate=16000, return_tensors="pt")
    with torch.no_grad():
        torch_logits = speech._model(inputs.input_values).logits[0].numpy()
    onnx_logits = session.run(None, {session.get_inputs()[0].name: inputs.input_values.numpy()})[0][0]
    flips = np.nonzero(torch_logits.argmax(-1) != onnx_logits.argmax(-1))[0]
    top2 = np.sort(torch_logits, axis=-1)[:, -2:]
    margin = top2[:, 1] - top2[:, 0]
    text = (f"logits PyTorch vs ONNX Runtime (Python): max |diff| {np.abs(torch_logits - onnx_logits).max():.2e}, "
            f"{len(flips)} of {len(torch_logits)} frames pick a different token")
    if len(flips):
        text += f" (their top-2 margin in PyTorch: {', '.join(f'{margin[f]:.3f}' for f in flips[:8])})"
    return text


def diff(a, b, path=""):
    """Paths where two JSON values differ (floats compared exactly)."""
    if isinstance(a, dict) and isinstance(b, dict):
        out = []
        for key in sorted(set(a) | set(b)):
            out += diff(a.get(key), b.get(key), f"{path}.{key}" if path else key)
        return out
    if isinstance(a, list) and isinstance(b, list) and len(a) == len(b):
        out = []
        for i, (x, y) in enumerate(zip(a, b)):
            out += diff(x, y, f"{path}[{i}]")
        return out
    return [] if a == b else [f"{path}: python {json.dumps(a, ensure_ascii=False)} | c++ {json.dumps(b, ensure_ascii=False)}"]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--reference", required=True, type=Path)
    parser.add_argument("--source-model", required=True, type=Path)
    parser.add_argument("--onnx-model", required=True, type=Path)
    parser.add_argument("--cpp", type=Path)
    parser.add_argument("--text", default="")
    parser.add_argument("inputs", nargs="*")
    args = parser.parse_args()

    if not (args.reference / "pronunciation" / "phoneme" / "speech.py").exists():
        sys.exit(f"{args.reference} has no pronunciation/phoneme/speech.py")
    cpp = args.cpp or find_cpp()
    wavs = collect_wavs(args.inputs, args.onnx_model)
    if not wavs:
        sys.exit("no WAV files")
    items = [{"wav": str(w), "text": phrase_of(w, args.text)} for w in wavs]
    missing = [Path(i["wav"]).name for i in items if not i["text"]]
    if missing:
        print("no phrase for: " + ", ".join(missing))
        print("put it in <name>.txt beside the WAV (UTF-8, one line), or pass --text for a single file")
        items = [i for i in items if i["text"]]
        if not items:
            return 2

    work = Path(tempfile.mkdtemp(prefix="pipeline-check-"))
    print(f"C++:    {cpp}")
    # the stand-in TTS take of each recording: a 24 kHz copy (Kokoro's rate), float32 WAV
    import soxr
    pairs, request_items = [], []
    for i, item in enumerate(items):
        audio, sr = soundfile.read(item["wav"], dtype="float32")
        take24 = soxr.resample(audio, sr, 24000, quality="HQ").astype(np.float32)
        take_path = work / f"tts-{i}.wav"
        soundfile.write(take_path, take24, 24000, subtype="FLOAT")
        take24, _ = soundfile.read(take_path, dtype="float32")   # exactly what C++ reads
        pairs.append((item, (take24, 24000)))
        request_items.append(item)
        request_items.append(dict(item, reference_wav=str(take_path)))
    request = work / "request.json"
    request.write_text(json.dumps(request_items, ensure_ascii=False), encoding="utf-8")
    started = time.perf_counter()
    run = subprocess.run([str(cpp), "--model", str(args.onnx_model), "--request", str(request), "--out", str(work / "cpp.json")],
                         capture_output=True, text=True, encoding="utf-8")
    if run.returncode != 0:
        print(run.stdout, run.stderr)
        sys.exit(f"PipelineCheck.exe failed ({run.returncode})")
    cpp_doc = json.loads((work / "cpp.json").read_text(encoding="utf-8"))
    print(f"        {cpp_doc['model']}, espeak-ng {cpp_doc['espeak']}, resampler {cpp_doc['resampler']}, "
          f"{time.perf_counter() - started:.1f} s (model load {cpp_doc['load_seconds']:.1f} s)")
    if cpp_doc["resampler"] != "soxr HQ":
        print("        WARNING: built without soxr - the TTS take is resampled differently from the reference")

    print(f"Python: {args.reference} (reference phoneme engine, PyTorch)")
    speech, captured = load_reference(args.reference, args.source_model, work)
    session_holder = {}

    identical = 0
    for (item, references), cpp_pair in zip(pairs, zip(cpp_doc["results"][0::2], cpp_doc["results"][1::2])):
        name = Path(item["wav"]).name
        print(f"\n=== {name}: \"{item['text']}\"")
        audio, sr = soundfile.read(item["wav"], dtype="float32")
        all_same = True
        for mode, cpp_out in zip(("global", "ceiling"), cpp_pair):
            if "error" in cpp_out:
                print(f"[{mode}] C++ error: {cpp_out['error']}")
                all_same = False
                continue
            reference_audio, reference_sr = (None, 24000) if mode == "global" else references
            captured["calls"].clear()
            r = speech.analyze(audio, item["text"], reference_audio=reference_audio, user_sr=sr, reference_sr=reference_sr)
            calls = list(captured["calls"])
            py = {"tokens": calls[0][0].split() if calls else [], "result": result_json(r)}
            cp = {"tokens": cpp_out["tokens"], "result": cpp_out["result"]}
            if len(calls) > 1 and "ceiling_tokens" in cpp_out:   # the TTS take, when not cached
                py["ceiling_tokens"] = calls[1][0].split()
                cp["ceiling_tokens"] = cpp_out["ceiling_tokens"]

            print(f"[{mode}]")
            for label, side, secs in (("python", py, calls[0][1] if calls else 0.0), ("c++   ", cp, cpp_out["recognize_seconds"])):
                res = side["result"]
                levels = "  ".join(f"{w['word']}:{w['level']}" for w in res["reference_words"])
                print(f"  {label} score {res['score']:5.1f}  grade {res['grade'] or '-':3s} ({res['user_percent']}%)  "
                      f"{'passed' if res['passed'] else 'try again':9s}  good {res['good_anchor']:.4f}  "
                      f"recognize {secs:.2f} s  |  {levels}")
            if mode == "global":
                print(f"  heard:    {' '.join(r.transcribed_phonemes)}")
                print(f"  expected: {' '.join(r.expected_phonemes)}")

            differences = diff(py, cp)
            if not differences:
                print("  IDENTICAL: recognized tokens and every scoring field")
                continue
            all_same = False
            first = "tokens" if py["tokens"] != cp["tokens"] else \
                "ceiling_tokens" if py.get("ceiling_tokens") != cp.get("ceiling_tokens") else "result"
            print(f"  DIFFERENT ({len(differences)} fields, starting at {first}):")
            for line in differences[:25]:
                print("    " + line)
            if first in ("tokens", "ceiling_tokens") and calls:
                wav16 = calls[0][2] if first == "tokens" else calls[-1][2]
                print("    " + logits_report(speech, wav16, args.onnx_model / "model.onnx", session_holder))
        identical += 1 if all_same else 0

    print(f"\n{identical} of {len(pairs)} recordings identical in both modes")
    return 0 if identical == len(pairs) else 1


if __name__ == "__main__":
    sys.exit(main())
