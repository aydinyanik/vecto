# Local image-tagging model packages

In **Assets → AI**, download the optional SigLIP2 model and runtime, or choose
**Use Custom Model…** and select your package's `model.json`. Custom models need only
the optional ONNX Runtime download. The application uses the package in place;
keep its files together. **Use SigLIP2** switches back to the built-in option.

Select assets in the Assets panel, then right-click **Generate AI Tags…**. Shift-click
selects a range; Ctrl-click selects or deselects individual assets. The selected
assets are processed together, followed by a separate **Review AI Tags** dialog.
Each asset gets one to three suggestions: the best match, plus other labels the
model is confident about. New suggestions are checked by default;
uncheck any unwanted tag or double-click a name to rename it, including multiword
names. Click **Accept** once to apply all checked tags. Cancel leaves approvals
unchanged. Previous rejections stay unchecked, and renamed tags become manual tags.

Inference runs locally: background scans use one CPU worker, while selected batches
use up to eight workers within the shared CPU budget, reusing one loaded model.
Editing/playback pauses inference; moving the mouse without dragging does not restart it.
Right-click generation also works with background suggestions disabled. Downloads,
custom models and the background option stay in **Assets → AI** settings. Accepted
tags become searchable. Rejections and edits are kept separately from predictions,
including when the model or artwork changes.

## Shared adapter contract

- A self-contained ONNX image model, supported by ONNX Runtime 1.23.2 CPU.
- One float32 RGB input `[1, 3, size, size]` in NCHW order; `size` is 32–1024.
- A named float32 output `[1, dimension]`; `dimension` is 1–16384.
- Vecto preserves the full artwork, centers it on a white 512×512 square,
  resizes with the declared filter, converts RGB to 0–1, then applies
  `(channel - mean) / std` independently for each channel.
- Package filenames are local basenames. The ONNX file contains its weights
  internally and is at most 512 MiB.

Architectures can differ; this input/output and preprocessing contract is what
the shared adapter needs. Export other checkpoint formats to this ONNX contract
before choosing them in Vecto.

## Classifier example

`model.json`:

```json
{
  "format": "vecto-image-tags-1",
  "name": "My image classifier",
  "model": "model.onnx",
  "input": "pixel_values",
  "output": "class_scores",
  "size": 224,
  "mean": [0.5, 0.5, 0.5],
  "std": [0.5, 0.5, 0.5],
  "interpolation": "bilinear",
  "mode": "classifier",
  "dimension": 3,
  "labels": "tags.json"
}
```

`tags.json` might contain `["flower", "tree", "animal"]`. Its order must match
the model's three output scores. Use your model's actual tensor names,
normalization, size and labels. `model_sha256` is optional; when provided it
must be the ONNX file's lowercase SHA-256 digest. Vecto always hashes the files
for cache invalidation. `bicubic` is also supported as an interpolation value.

## Image/text embedding models

Use `"mode": "embedding"`, set `dimension` to the image embedding width, and add
`"embeddings": "tags.f32"`. This file holds one unit-length text embedding per
label, in label order: row-major little-endian float32, without a header. Add
`"embedding_format": "float16"` to store the same table as little-endian float16.
Generate these vectors with the matching text encoder and your intended prompts.
Only the image encoder runs in Vecto; the text encoder is not a runtime dependency.

## Suggestion selection

Optional `model.json` fields control how many labels become suggestions:

- `logit_scale` and `logit_bias` (set both or neither) turn each raw score into
  an independent probability, `1 / (1 + exp(-(logit_scale * raw + logit_bias)))`.
  For SigLIP-family models use the checkpoint's `exp(logit_scale)` and `logit_bias`.
- `threshold`: labels after the best one are kept only at or above this score
  (0–1 when calibrated). The best label is always kept. Default: no threshold.
- `max_logit_gap` (calibrated only): also keep labels whose logit is within this
  gap of the best label's. This helps images whose scores are uniformly low, such as photos.
- `max_tag_similarity` (embedding mode): skip a label whose text-embedding cosine with
  an already kept label is above this value, so near-synonyms are not suggested twice.
- `max_tags`: at most this many suggestions, 1–10. Default: 3.

Without these fields, both modes return the three highest-ranked raw scores.
Packages support 1–8192 distinct labels, each at most 128 UTF-8 bytes. The bundled
SigLIP2 metadata is a complete embedding example: calibrated, threshold 0.5, logit
gap 2, synonym limit 0.96, at most three tags. Its ONNX image model is supplied by
the optional downloader.

The bundled vocabulary (`tools/build_tag_vocabulary.py`) has about 6,400 labels:
Vecto's core labels, the RAM++ tag list (recognize-anything, Apache-2.0), and
recurring icon names and keywords from Tabler Icons (MIT, © Paweł Kuna) and
Bootstrap Icons (MIT, © The Bootstrap Authors). `tools/build_tag_embeddings.py`
regenerates the matching `tags.f16` from the SigLIP2 text encoder.
