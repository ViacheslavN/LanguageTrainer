"""Golden data for ScoringParityTest, computed by the reference Python scorer.

    python make_golden.py --reference <folder with the reference speech.py and config.py>
        --phrases ../PhonemizerParityTest/golden_en-us.json --vocab <model>/vocab.json
        --calibration ../../Scoring/calibration_en.json

writes golden_features.json (panphon segments, vectors and distances) and
golden_scoring.json (full results for generated attempts) next to this script.

Needs numpy and panphon==0.22.2. The reference module is loaded with its audio, espeak
and recognizer helpers stubbed out: every attempt passes the reference word phones and
the recognizer tokens straight into its real analyze(), so the golden numbers are the
reference's own, not a re-implementation of it.
"""

import argparse
import importlib.util
import json
import random
import sys
import types
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load_reference(folder: Path):
    """Import speech.py as package module 'refscore.phoneme.speech' with stubbed host modules."""
    class Result:
        def __init__(self, **kwargs):
            self.__dict__.update(kwargs)

    stubs = {
        "pronunciation": types.ModuleType("pronunciation"),
        "pronunciation.common": types.ModuleType("pronunciation.common"),
        "pronunciation.common.audio": types.ModuleType("pronunciation.common.audio"),
        "pronunciation.common.espeak": types.ModuleType("pronunciation.common.espeak"),
    }
    stubs["pronunciation"].__path__ = []
    stubs["pronunciation.common"].__path__ = []
    stubs["pronunciation.common"].PronunciationResult = Result
    audio = stubs["pronunciation.common.audio"]
    audio.TARGET_SAMPLE_RATE = 16000
    audio.prepare_waveform = lambda wav, sr: wav
    audio.waveform_digest = lambda arr: b""
    stubs["pronunciation.common.espeak"].ensure_espeak = lambda: None
    sys.modules.update(stubs)

    package = types.ModuleType("refscore")
    package.__path__ = [str(folder)]
    sys.modules["refscore"] = package
    for name in ("config", "speech"):
        spec = importlib.util.spec_from_file_location(f"refscore.{name}", folder / f"{name}.py",
                                                      submodule_search_locations=None)
        module = importlib.util.module_from_spec(spec)
        module.__package__ = "refscore"
        sys.modules[f"refscore.{name}"] = module
        spec.loader.exec_module(module)
    return sys.modules["refscore.speech"], sys.modules["refscore.config"]


class Attempt:
    """A fake waveform: carries the recognizer output the stubbed recognizer returns."""
    def __init__(self, tokens, confidences):
        self.tokens = tokens
        self.confidences = confidences
        self.size = max(1, len(tokens))


def install_stubs(speech, groups_holder):
    speech._ensure_loaded = lambda: None
    speech._ensure_calibration = lambda: None
    speech._append_sample = lambda record: None
    speech.reference_word_phonemes = lambda text, lang: groups_holder[0]

    def spoken_from_wav(attempt, device):
        # the reference _spoken_from_wav with the model replaced by the attempt's tokens
        if speech.INSERTION_CONF_MIN > 0:
            kept = [t for t, c in zip(attempt.tokens, attempt.confidences) if c >= speech.INSERTION_CONF_MIN]
            raw = " ".join(kept)
        else:
            raw = " ".join(attempt.tokens)
        return speech._normalize_phones(speech._tokenize_ipa(raw))

    speech._spoken_from_wav = spoken_from_wav
    speech._recognize_reference = lambda audio, sr, device: spoken_from_wav(audio, device)
    import numpy as np
    speech.np = types.SimpleNamespace(asarray=lambda a, dtype=None: a, zeros=np.zeros, float32=np.float32,
                                      ndarray=np.ndarray)


def features_golden(speech, vocab, phrases):
    ft = speech._feature_table()
    phones = set(vocab)
    for sentence in phrases["sentences"]:
        for word in sentence["words"]:
            phones.update(word["phones"])
            phones.update(word["ipa"].split())
    phones.update(["", " ", "<s>", "ɔːɹ", "tʃ", "t͡ʃ", "é", "é", "ã", "ɑ̃", "ẽ", "kʰ", "ʰ", "ˈa", "a¹", "a˥", "a⁵",
                   "ŋ̍", "ɹ̩", "ɪ̯", "x̞", "abc", "!", "ʔ", "ʼ", "ǃ", "1", "ʃʷ", "ɡʲ", "ɐ̃ʊ̃", "ⁿd", "ɝː"])
    phones = sorted(phones)
    entries = []
    for p in phones:
        vector = speech._phone_vector(p)
        entries.append({
            "phone": p,
            "segments": ft.ipa_segs(ft.standardize_tones(p)),
            "vector": None if vector is None else "".join({1: "+", -1: "-", 0: "0"}[v] for v in vector),
        })
    rng = random.Random(7)
    pairs = [(a, b) for a in phones for b in phones] if len(phones) < 100 else \
        [(rng.choice(phones), rng.choice(phones)) for _ in range(30000)]
    distances = [[a, b, speech._substitution_cost(a, b)] for a, b in pairs]
    return {"panphon": "0.22.2", "phones": entries, "distances": distances}


def perturb(rng, reference, pool, kind):
    """Recognizer tokens for one attempt of a given kind."""
    ref = list(reference)
    if kind == "exact":
        return ref
    if kind == "empty":
        return []
    if kind == "garbage":
        return [rng.choice(pool) for _ in range(rng.randint(1, max(2, len(ref))))]
    if kind == "overproduce":
        extra = [rng.choice(pool) for _ in range(rng.randint(len(ref), 3 * len(ref) + 2))]
        return ref + extra if rng.random() < 0.5 else extra + ref
    if kind == "repeat":
        return ref * rng.randint(2, 4)
    if kind == "single":
        return [rng.choice(pool)]
    out = []
    rate = {"light": 0.08, "medium": 0.25, "heavy": 0.5}[kind]
    for phone in ref:
        r = rng.random()
        if r < rate / 3:
            continue                                   # deletion
        if r < 2 * rate / 3:
            out.append(rng.choice(pool))               # substitution
        elif r < rate:
            out.append(phone)
            out.append(rng.choice(pool))               # insertion
        else:
            out.append(phone)
    return out


CALIBRATION_VARIANTS = {
    "file": {},
    "no_buckets": {"buckets": {}, "bucket_to_percent": {}},
    "no_shrink": {"bad_shrink_phones": 0},
    "no_cap": {"insertion_cap_per_phone": 0},
    "no_overproduction": {"overproduction_strength": 0},
    "gate": {"insertion_conf_min": 0.6},
    "partial_bands": {"bucket_to_percent": {"0": [0, 30], "3": [70, 80], "5": [99, 100]}, "pass_bucket": 3},
    "strict": {"recall_max_dist": 0.05, "weight_phoneme": 0.5, "weight_word": 0.5, "word_good_frac": 0.2,
               "word_bad_frac": 0.4, "bad_ceiling": 0.6, "bad_shrink_phones": 4, "overproduction_tolerance": 0.1,
               "overproduction_strength": 2.5, "phoneme_good": 0.02},
}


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


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--reference", required=True, type=Path)
    parser.add_argument("--phrases", required=True, type=Path)
    parser.add_argument("--vocab", required=True, type=Path)
    parser.add_argument("--calibration", required=True, type=Path)
    parser.add_argument("--attempts", type=int, default=12)
    args = parser.parse_args()

    speech, config = load_reference(args.reference)
    groups_holder = [None]
    install_stubs(speech, groups_holder)

    phrases = json.loads(args.phrases.read_text(encoding="utf-8"))
    vocab = [t for t in json.loads(args.vocab.read_text(encoding="utf-8")) if t not in ("<s>", "</s>", "<pad>", "<unk>", "|")]
    base_calibration = json.loads(args.calibration.read_text(encoding="utf-8"))

    (HERE / "golden_features.json").write_text(
        json.dumps(features_golden(speech, vocab, phrases), ensure_ascii=False, indent=0) + "\n", encoding="utf-8")

    rng = random.Random(2026)
    pool_close = sorted({p for s in phrases["sentences"] for w in s["words"] for p in w["phones"]})
    sentences = [{"text": s["text"], "words": [{"word": w["word"], "phones": w["phones"]} for w in s["words"]]}
                 for s in phrases["sentences"]]
    # punctuation-only tokens (no phones), a one-phone phrase, a long phrase
    sentences.append({"text": "Wait — what ?", "words": [{"word": "Wait", "phones": ["w", "eɪ", "t"]},
                                                          {"word": "—", "phones": []},
                                                          {"word": "what", "phones": ["w", "ʌ", "t"]},
                                                          {"word": "?", "phones": []}]})
    sentences.append({"text": "a", "words": [{"word": "a", "phones": ["ə"]}]})
    long_words = [w for s in sentences[:12] for w in s["words"]]
    sentences.append({"text": " ".join(w["word"] for w in long_words), "words": long_words})

    kinds = ["exact", "light", "light", "medium", "medium", "heavy", "garbage", "overproduce", "repeat", "empty", "single"]
    cases = []
    for variant, override in CALIBRATION_VARIANTS.items():
        calibration = dict(base_calibration)
        calibration.update(override)
        speech._apply_model_calibration(calibration)
        for si, sentence in enumerate(sentences):
            groups_holder[0] = [w["phones"] for w in sentence["words"]]
            reference = [p for g in groups_holder[0] for p in g]
            text = " ".join(w["word"] for w in sentence["words"])
            count = args.attempts if variant == "file" else 3
            for k in range(count):
                kind = kinds[k % len(kinds)] if variant == "file" else rng.choice(kinds)
                pool = vocab if rng.random() < 0.6 else pool_close
                tokens = perturb(rng, reference, pool, kind)
                confidences = [round(rng.uniform(0.3, 1.0), 6) for _ in tokens]
                ceiling = None
                mode = rng.choice(["global", "ceiling", "ceiling"])
                if mode == "ceiling":
                    ctokens = perturb(rng, reference, vocab, rng.choice(["exact", "light", "light", "medium", "empty"]))
                    ceiling = Attempt(ctokens, [round(rng.uniform(0.3, 1.0), 6) for _ in ctokens])
                config.configure(config.AnalyzerConfig(good_mode="ceiling"))
                r = speech.analyze(Attempt(tokens, confidences), text, reference_audio=ceiling)
                cases.append({
                    "calibration": variant,
                    "words": sentence["words"],
                    "tokens": tokens,
                    "confidences": confidences,
                    "ceiling_tokens": None if ceiling is None else ceiling.tokens,
                    "ceiling_confidences": None if ceiling is None else ceiling.confidences,
                    "expected": result_json(r),
                })
    golden = {"calibration": base_calibration, "variants": CALIBRATION_VARIANTS, "cases": cases}
    (HERE / "golden_scoring.json").write_text(json.dumps(golden, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(cases)} scoring cases", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
