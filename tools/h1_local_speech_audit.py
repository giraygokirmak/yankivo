"""Prepare an explicitly exploratory device-PCM view for later offline ASR review.

This does NOT choose meaningful PCM alignment, run STT/TTS/OpenClaw, obtain
credentials, supply real product identities, or establish intelligibility. It
only preserves copies and derivation provenance. Use an independently verified
local offline model and a known spoken token for a future perceptual comparison.
The exploratory shift is caller-supplied, never selected by this program.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import sys
import wave

import numpy as np


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def make_exploratory_view(raw_path: Path, out_path: Path, shift: int) -> dict:
    if out_path.exists():
        raise FileExistsError(f"Refusing to overwrite existing derived WAV: {out_path}")
    raw = np.frombuffer(raw_path.read_bytes(), "<i4")
    if raw.size == 0 or raw.size % 2 != 0:
        raise ValueError("Expected an even number of int32 slot words")
    if not 0 <= shift <= 23:
        raise ValueError("Exploratory shift must be bounded to 0..23 bits")
    shifted = raw >> np.int32(shift)
    if shifted.min() < -32768 or shifted.max() > 32767:
        raise ValueError("This exploratory shift exceeds signed S16; choose another DOMAIN only, not acceptance")
    samples = shifted.astype("<i2")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(out_path), "wb") as stream:
        stream.setnchannels(2)
        stream.setsampwidth(2)
        stream.setframerate(48000)
        stream.writeframes(samples.tobytes())
    return {
        "source_raw_sha256": sha(raw_path),
        "derived_wav_sha256": sha(out_path),
        "exploratory_shift_bits": shift,
        "representation": "signed S32 -> arithmetic right shift -> signed S16 stereo 48 kHz view",
        "meaningful_alignment_selected": False,
        "physical_microphone_mapping_verified": False,
        "intelligibility_verified": False,
        "source_raw_unchanged": True,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--raw", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--exploratory-shift", type=int, required=True)
    parser.add_argument("--reason", required=True,
                        help="Why the DOMAIN is being explored; not proof of physical PCM alignment")
    args = parser.parse_args()
    if not args.raw.is_file():
        parser.error("raw capture not found")
    args.output.mkdir(parents=True, exist_ok=False)
    view = args.output / "device_exploratory_view_s16le_48khz.wav"
    info = {
        "schema": "yankivo-local-offline-speech-preparation-v2",
        "evidence_class": "EXPLORATORY-DERIVED-AUDIO-VIEW",
        "source_raw": str(args.raw),
        "reason": args.reason,
        "denoising_applied": False,
        "gain_applied": False,
        "resampling_applied": False,
        "asr_executed": False,
        "hidden_upstream_used": False,
        "credentials_used": False,
        "product_stt_tts_or_openclaw_used": False,
        "h1_gate_changed": False,
        "view": make_exploratory_view(args.raw, view, args.exploratory_shift),
        "limitations": [
            "A histogram, RMS, correlation, I2S label or ASR output cannot select meaningful alignment.",
            "The existing 100 ms capture has no established known-spoken-token transcript.",
            "A future local ASR check must use its documented model input rate and a known recorded token.",
        ],
    }
    (args.output / "audit.json").write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(info, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
