"""Golden reference phones: phonemizer 3.3.2 + espeak-ng 1.52.0, the reference pipeline."""
import json, sys
import espeakng_loader
from phonemizer.backend.espeak.wrapper import EspeakWrapper
EspeakWrapper.set_library(espeakng_loader.get_library_path()); EspeakWrapper.set_data_path(espeakng_loader.get_data_path())
from phonemizer import phonemize
from phonemizer.separator import Separator

def tokenize_ipa(ipa):
    ipa = ipa.strip()
    if " " in ipa or "\n" in ipa:
        return [t for t in ipa.split() if t]
    return [c for c in ipa if not c.isspace()]
STRIP = dict.fromkeys((0x02D0, 0x02D1, 0x02B0, 0x02C0, 0x02C8, 0x02CC, 0x0329, 0x030D, 0x032F, 0x0361, 0x035C))
FOLD = {"ɹ": "r", "ɾ": "r", "ɻ": "r", "æ": "a", "ɐ": "a", "ᵻ": "ɪ", "ɨ": "ɪ", "ɚ": "ə", "ɝ": "ə", "oʊ": "o", "əʊ": "o"}
def normalize(tokens):
    out = (FOLD.get(t.translate(STRIP), t.translate(STRIP)) for t in tokens)
    return [t for t in out if t]

sentences = open(sys.argv[1], encoding="utf-8").read().split("\n")
voice = sys.argv[2] if len(sys.argv) > 2 else "en-us"
out = []
for s in sentences:
    if not s.strip():
        continue
    tokens = s.split()
    ipa = phonemize(tokens, language=voice, backend="espeak", strip=True, with_stress=False,
                    preserve_punctuation=False, separator=Separator(phone=" ", word="", syllable=""))
    if isinstance(ipa, str):
        ipa = [ipa]
    out.append({"text": s, "words": [{"word": w, "ipa": i, "phones": normalize(tokenize_ipa(i))} for w, i in zip(tokens, ipa)]})
# recognizer side: CTC tokens joined with spaces, tokenized, normalized (_spoken_from_wav)
recognized_cases = [["h", "ɛ", "l", "oː"], ["oʊ"], ["ɹ"], ["tʃ", "iː", "z"], ["ɚ", "æ", "ɾ", "ᵻ"], ["aɪ", "ɐ"], [],
                    ["ˈh", "ə", "l", "oʊ"], ["əʊ", "ɝ", "ɻ", "ɨ", "kʰ"], ["n̩", "ɪ̯"], ["d͡ʒ"], ["</s>", "<s>"], ["a", "", "b"]]
recognized = [{"tokens": t, "normalized": normalize(tokenize_ipa(" ".join(t)))} for t in recognized_cases]
json.dump({"voice": voice, "recognized": recognized, "espeak": ".".join(map(str, EspeakWrapper().version)), "phonemizer": "3.3.2", "sentences": out},
          sys.stdout, ensure_ascii=False, indent=1)
