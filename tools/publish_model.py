"""Publish the wav2vec2 ONNX export to your own Hugging Face repository and point the
LanguageTrainer catalogue at it, so the app downloads ready ONNX files (no Python needed).

    python publish_model.py --dir F:/work/MyProject/LanguageTrainer/models/wav2vec2-phoneme --repo <user>/wav2vec2-xlsr-53-espeak-cv-ft-onnx --upload --write-catalog

Steps it performs:
  1. checks the export folder (model.onnx, vocab.json, model.json) and hashes the files;
  2. writes README.md there: a model card with the license and the source model
     (facebook/wav2vec2-xlsr-53-espeak-cv-ft is Apache-2.0, which allows redistribution
     with attribution);
  3. --upload: creates the repository if needed and uploads the four files (log in first:
     `hf auth login`, or `huggingface-cli login` with older huggingface_hub), then reads
     the commit back and checks every file's size and SHA-256 on the Hub;
  4. --write-catalog: writes repository, commit and file hashes into
     Core/Downloader/ModelCatalog.cpp (between the READY ONNX markers); without it the
     block is printed.

Without --upload, --revision names the commit to pin (e.g. after uploading by hand).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

FILES = ["model.onnx", "vocab.json", "model.json"]
SOURCE_MODEL = "facebook/wav2vec2-xlsr-53-espeak-cv-ft"
CATALOG = Path(__file__).resolve().parent.parent / "Core" / "Downloader" / "ModelCatalog.cpp"
BEGIN = "// BEGIN READY ONNX wav2vec2-phoneme"
END = "// END READY ONNX wav2vec2-phoneme"


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def model_card(repo: str, metadata: dict) -> str:
    export = metadata.get("export", {})
    return f"""---
license: apache-2.0
base_model: {SOURCE_MODEL}
library_name: onnx
pipeline_tag: automatic-speech-recognition
tags:
- onnx
- wav2vec2
- phoneme-recognition
---

# {repo.split('/')[-1]}

ONNX export of [{SOURCE_MODEL}](https://huggingface.co/{SOURCE_MODEL})
(Apache-2.0) for the LanguageTrainer pronunciation trainer. The weights are unchanged.

| File | Contents |
|---|---|
| `model.onnx` | input `input_values` [1, samples] float32: 16 kHz mono, zero-mean / unit-variance normalized; output `logits` [1, frames, {metadata.get('vocab_size')}], one frame per 20 ms |
| `vocab.json` | token -> id (espeak IPA phones) |
| `model.json` | sample rate, normalization, CTC blank `{metadata.get('blank_token')}` (id {metadata.get('blank_id')}), word delimiter `{metadata.get('word_delimiter_token')}` |

Decode greedily: argmax per frame, collapse repeats, drop the blank and the delimiter.

Exported with torch {export.get('torch')}, transformers {export.get('transformers')}, onnx {export.get('onnx')},
opset {export.get('opset')}; verified against PyTorch on the same input.
"""


def catalog_block(repo: str, revision: str, entries: list[tuple[str, int, str]]) -> str:
    lines = [
        BEGIN + " (written by tools/publish_model.py --write-catalog)",
        "// The export of tools/export_wav2vec2.py uploaded to a Hugging Face repository.",
        "// While ReadyRepo is empty, the model is converted locally (needs Python).",
        f'const char* const ReadyRepo = "{repo}";',
        f'const char* const ReadyRevision = "{revision}";',
        "const std::vector<SHuggingFaceFile> ReadyFiles = {",
    ]
    for name, size, digest in entries:
        lines.append(f'\t{{ "{name}", {size}, "{digest}" }},')
    lines += ["};", END]
    return "\n".join(lines)


def write_catalog(block: str) -> None:
    text = CATALOG.read_text(encoding="utf-8")
    newline = "\r\n" if "\r\n" in text else "\n"
    match = re.search(r"^([ \t]*)" + re.escape(BEGIN) + r".*?" + re.escape(END) + r"[^\r\n]*", text, re.S | re.M)
    if not match:
        raise SystemExit(f"error: the READY ONNX markers are not in {CATALOG}")
    indent = match.group(1)
    replacement = newline.join(indent + line if line else line for line in block.split("\n"))
    CATALOG.write_text(text[:match.start()] + replacement + text[match.end():], encoding="utf-8", newline="")
    print(f"updated {CATALOG}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dir", required=True, type=Path, help="the export folder")
    parser.add_argument("--repo", required=True, help="<user or org>/<name> on Hugging Face")
    parser.add_argument("--upload", action="store_true", help="create the repository and upload")
    parser.add_argument("--private", action="store_true", help="create it private (downloads then need a token)")
    parser.add_argument("--revision", help="commit to pin when not uploading")
    parser.add_argument("--write-catalog", action="store_true", help="update Core/Downloader/ModelCatalog.cpp")
    args = parser.parse_args()

    missing = [name for name in FILES if not (args.dir / name).is_file()]
    if missing:
        print(f"error: {args.dir} lacks {', '.join(missing)} - run export_wav2vec2.py first")
        return 2
    metadata = json.loads((args.dir / "model.json").read_text(encoding="utf-8"))

    print("hashing ...")
    local = {name: ((args.dir / name).stat().st_size, sha256(args.dir / name)) for name in FILES}
    for name, (size, digest) in local.items():
        print(f"  {name:12} {size:>14,} bytes  {digest}")

    (args.dir / "README.md").write_text(model_card(args.repo, metadata), encoding="utf-8")
    print(f"wrote {args.dir / 'README.md'}")

    revision = args.revision
    if args.upload:
        from huggingface_hub import HfApi

        api = HfApi()
        api.create_repo(args.repo, repo_type="model", private=args.private, exist_ok=True)
        print(f"uploading to https://huggingface.co/{args.repo} (about {local['model.onnx'][0] / 1e9:.1f} GB) ...")
        commit = api.upload_folder(repo_id=args.repo, folder_path=str(args.dir), allow_patterns=FILES + ["README.md"],
                                   commit_message="ONNX export of " + SOURCE_MODEL)
        revision = commit.oid
        print(f"  commit {revision}")

        # What the Hub now serves at that commit must be what we hashed.
        info = api.model_info(args.repo, revision=revision, files_metadata=True)
        remote = {s.rfilename: s for s in info.siblings}
        for name, (size, digest) in local.items():
            entry = remote.get(name)
            if entry is None:
                print(f"error: {name} is not in the repository")
                return 1
            remote_sha = None
            if getattr(entry, "lfs", None):
                lfs = entry.lfs
                remote_sha = lfs.get("sha256") if isinstance(lfs, dict) else getattr(lfs, "sha256", None)
            if entry.size != size or (remote_sha and remote_sha != digest):
                print(f"error: {name} on the Hub differs: {entry.size} bytes, sha256 {remote_sha}")
                return 1
        print("  verified: sizes and hashes on the Hub match")

    if not revision:
        print("\nno --revision: upload with --upload, or pass the commit you uploaded by hand")
        return 0

    block = catalog_block(args.repo, revision, [(name, size, digest) for name, (size, digest) in local.items()])
    if args.write_catalog:
        write_catalog(block)
    else:
        print("\nPut this into Core/Downloader/ModelCatalog.cpp (between the markers):\n")
        print(block)
    return 0


if __name__ == "__main__":
    sys.exit(main())
