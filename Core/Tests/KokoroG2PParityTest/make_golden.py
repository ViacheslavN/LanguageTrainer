"""Golden data for KokoroG2PParityTest: misaki 0.7.4's English G2P and Kokoro's chunking.

    pip install misaki==0.7.4 spacy==3.8.* num2words phonemizer-fork espeakng-loader==0.2.4
    python make_golden.py corpus_en.txt ../PhonemizerParityTest/sentences_en.txt ../PhonemizerParityTest/stress_en.txt > golden_g2p.json
    python make_golden.py fuzz_en.txt prose_en.txt > golden_g2p_fuzz.json

fuzz_en.txt is random dictionary words, numbers, abbreviations, contractions, unknown words,
punctuation and markdown features; prose_en.txt sentences from software license texts (no
URLs: spaCy's URL matcher is not ported).

misaki runs unchanged with two substitutions, both of which the C++ port makes too:
  * spaCy's statistical tagger is replaced by spaCy's blank English tokenizer plus the
    shape tagger below (C++: ShapeTags in Core/Tts/English/SpacyTokenizer.cpp);
  * espeak-ng 1.52.0 comes from espeakng-loader (as the reference app registers it).
Every line is converted for American (lang 'a') and British (lang 'b') English: misaki's
phoneme string and the phoneme chunks KPipeline would feed the model.
"""

import json
import sys

import espeakng_loader
import spacy
from phonemizer.backend.espeak.wrapper import EspeakWrapper

EspeakWrapper.set_library(espeakng_loader.get_library_path())
EspeakWrapper.set_data_path(espeakng_loader.get_data_path())

from misaki import en, espeak  # noqa: E402  (after the espeak registration)
from kokoro.pipeline import KPipeline  # noqa: E402


def shape_tags(doc):
    """The C++ ShapeTags, rule for rule."""
    tokens = list(doc)
    for i, token in enumerate(tokens):
        t = token.text
        space_before = i == 0 or bool(tokens[i - 1].whitespace_)
        has_space = bool(token.whitespace_)
        if t.isspace():
            tag = "_SP"
        elif t in ("$", "£", "€"):
            tag = "$"
        elif t == "#":
            tag = "#"
        elif t in ("(", "[", "{"):
            tag = "-LRB-"
        elif t in (")", "]", "}"):
            tag = "-RRB-"
        elif t in ("“", "‘", "``"):
            tag = "``"
        elif t in ("”", "''"):
            tag = "''"
        elif t in ('"', "'", "’", "`"):
            if not space_before and t in ("'", "’") and tokens[i - 1].text.isalpha():
                tag = "POS"
            elif space_before and not has_space and i + 1 < len(tokens):
                tag = "``"
            else:
                tag = "''"
        elif t == "-" and not space_before and not has_space:
            tag = "HYPH"
        elif (t and all(c in "-–—" for c in t)) or (len(t) >= 2 and all(c == "." for c in t)) \
                or (t and all(c == "…" for c in t)) or t in (":", ";"):
            tag = ":"
        elif t == ",":
            tag = ","
        elif t and all(c in ".!?" for c in t):
            tag = "."
        elif t == "I":
            tag = "PRP"
        else:
            digit = any(c.isdigit() for c in t)
            number = all(c.isdigit() or c in ",.:" for c in t)
            if digit and number:
                tag = "CD"
            else:
                symbol = all(not c.isalpha() and not c.isdigit() and c not in "&%+@/'‘’_" for c in t)
                tag = "NFP" if symbol else ""
        token.tag_ = tag
    return doc


def make_g2p(british):
    g2p = en.G2P.__new__(en.G2P)
    g2p.british = british
    nlp = spacy.blank("en")
    nlp.add_pipe("shape_tags_component")
    g2p.nlp = nlp
    g2p.lexicon = en.Lexicon(british)
    g2p.fallback = espeak.EspeakFallback(british=british)
    g2p.unk = ""
    return g2p


@spacy.Language.component("shape_tags_component")
def shape_tags_component(doc):
    return shape_tags(doc)


def main():
    lines = []
    for path in sys.argv[1:]:
        with open(path, encoding="utf-8") as fh:
            lines += [line.rstrip("\n") for line in fh if line.strip()]
    result = {"misaki": "0.7.4", "spacy": spacy.__version__, "cases": []}
    for british in (False, True):
        g2p = make_g2p(british)
        pipeline = KPipeline.__new__(KPipeline)
        pipeline.lang_code = "b" if british else "a"
        pipeline.model = None
        pipeline.voices = {}
        pipeline.g2p = g2p
        for line in lines:
            phonemes, _tokens = g2p(line)
            # TTSManager.synthesize collapses whitespace before KPipeline sees the text
            text = " ".join(line.split())
            chunks = [r.phonemes for r in pipeline(text, voice=None, model=False)]
            result["cases"].append({"british": british, "text": line, "g2p": phonemes, "chunks": chunks})
    json.dump(result, sys.stdout, ensure_ascii=False, indent=1)
    sys.stdout.write("\n")


if __name__ == "__main__":
    main()
