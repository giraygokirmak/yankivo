#!/usr/bin/env python3
"""Analyze existing uncalibrated H1 WAV/raw evidence; do not synthesize it.

Physical topology, PCM meaning, electrical state, SPL and sample-clock agreement
are not derived from these observations. Raw artifacts are never modified.
"""
import argparse
import hashlib
import json
from pathlib import Path
import wave

import numpy as np


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def sine_analysis(path):
    with wave.open(str(path), "rb") as stream:
        assert stream.getsampwidth() == 2 and stream.getframerate() == 48000
        assert stream.getnchannels() == 1
        samples = np.frombuffer(stream.readframes(stream.getnframes()), "<i2").astype(float) / 32768
    windows = []
    current = longest = 0
    for start in range(0, len(samples) - 4799, 4800):
        data = samples[start:start + 4800]
        centred = data - data.mean()
        time = np.arange(4800) / 48000
        projection = np.sum(centred * np.exp(2j * np.pi * 1000 * time))
        ratio = float(abs(projection) / np.sqrt(np.sum(centred ** 2) * 4800 + 1e-30))
        rms = float(np.sqrt(np.mean(data ** 2)))
        qualifies = ratio > .55 and rms > .001
        current = current + 1 if qualifies else 0
        longest = max(longest, current)
        windows.append({"start_s": start / 48000, "rms_fraction": rms,
                        "coherent_1000hz_energy_ratio": ratio, "qualifies": qualifies})
    return {"schema": "yankivo-host-acoustic-analysis-v3",
            "source_wav": str(path), "source_sha256": sha256(path),
            "uncalibrated": True, "device_origin_verified": False,
            "thresholds": {"coherent_ratio": .55, "rms": .001,
                           "contiguous_100ms_windows": 10},
            "candidate_windows": [item for item in windows if item["qualifies"]],
            "longest_contiguous_candidate_s": longest / 10,
            "bounded_device_tone_candidate": longest >= 10,
            "windows": windows}


def raw_slot_stats(path, label):
    data = np.frombuffer(path.read_bytes(), "<i4")
    if len(data) != 9600:
        raise ValueError(f"Expected exactly 9600 raw int32 words in {path}")
    data = data.reshape(-1, 2).astype(float)
    return {"label": label, "source_raw": str(path), "source_sha256": sha256(path),
            "slot_rms_full_scale": (np.sqrt(np.mean(data ** 2, axis=0)) / 2147483648).tolist(),
            "slot_correlation": float(np.corrcoef(data.T)[0, 1]),
            "mean_absolute_slot_difference_full_scale":
                float(np.mean(abs(data[:, 0] - data[:, 1])) / 2147483648)}


def paired_microphone_observation(stimulus, control, reference, start, end, stride):
    stimulated = raw_slot_stats(stimulus, "stimulus")
    quiet = raw_slot_stats(control, "no_intentional_stimulus_control")
    raw = np.frombuffer(stimulus.read_bytes(), "<i4").reshape(-1, 2).astype(float)
    with wave.open(str(reference), "rb") as stream:
        assert stream.getnchannels() == 1 and stream.getsampwidth() == 2
        assert stream.getframerate() == 48000
        host = np.frombuffer(stream.readframes(stream.getnframes()), "<i2").astype(float)
    lower = max(0, round(start * 48000))
    upper = min(len(host) - len(raw), round(end * 48000))
    if not np.isfinite(stride) or stride < 1 or lower >= upper:
        raise ValueError("Require a bounded nonempty search and a positive integer stride")
    offsets = list(range(lower, upper + 1, stride))
    window = np.hanning(len(raw))
    values = [[], []]
    for offset in offsets:
        segment = host[offset:offset + len(raw)]
        for slot in range(2):
            # np.corrcoef removes each weighted vector's ordinary mean. This
            # defines the metric; no alternative weighted-mean formula is used.
            values[slot].append(float(np.corrcoef(raw[:, slot] * window,
                                                  segment * window)[0, 1]))
    extrema = []
    for slot in range(2):
        data = np.asarray(values[slot])
        if not np.all(np.isfinite(data)):
            raise ValueError("Correlation is undefined for a constant input window")
        maximum = int(np.argmax(data))
        minimum = int(np.argmin(data))
        extrema.append({"slot": slot, "max_correlation": float(data[maximum]),
                        "max_host_reference_offset_s": offsets[maximum] / 48000,
                        "min_correlation": float(data[minimum]),
                        "min_host_reference_offset_s": offsets[minimum] / 48000})
    rms = [float(np.sqrt(np.mean(host[pos:pos + 480] ** 2)) / 32768)
           for pos in range(0, len(host) - 479, 480)]
    return {"schema": "yankivo-h1-bounded-paired-observation-v2",
            "evidence_class": "UNCALIBRATED_ACOUSTIC_AND_SERIAL_ANALYSIS",
            "runs": [stimulated, quiet], "host_reference": str(reference),
            "host_reference_sha256": sha256(reference),
            "search_start_s": lower / 48000, "search_end_s": upper / 48000,
            "search_sample_stride": stride, "search_offsets_s": [x / 48000 for x in offsets],
            "post_window_pearson_correlations": values, "correlation_extrema": extrema,
            "host_reference_10ms_rms_full_scale": rms,
            "host_reference_energy_demonstrated": bool(max(rms) > .001),
            "device_capture_duration_s": .1,
            "epochs_independently_synchronized": False,
            "acoustic_response_verified": False, "speech_intelligibility_verified": False,
            "physical_slot_mapping_verified": False, "bit_alignment_verified": False,
            "bit_shift_applied": False,
            "interpretation": "Exploratory bounded correlation only, not an intelligibility or physical-response measurement. Timing is an operator-estimated host-reference search; no exact independent device acquisition edge is available. Pure scaling cannot change Pearson correlation and cannot select a bit shift. Compare raw/control distributions and perform separate, documented acoustic interventions at each physical microphone."}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    sine = sub.add_parser("sine")
    sine.add_argument("wav", type=Path)
    sine.add_argument("output", type=Path)
    paired = sub.add_parser("paired-mic")
    paired.add_argument("stimulus_raw", type=Path)
    paired.add_argument("control_raw", type=Path)
    paired.add_argument("host_reference", type=Path)
    paired.add_argument("output", type=Path)
    paired.add_argument("--search-start-seconds", type=float, default=.4)
    paired.add_argument("--search-end-seconds", type=float, default=.65)
    paired.add_argument("--sample-stride", type=int, default=48)
    for command in (sine, paired):
        command.add_argument("--overwrite", action="store_true")
    args = parser.parse_args()
    if args.output.exists() and not args.overwrite:
        parser.error("Analysis exists. Use --overwrite only to replace a DERIVED result, never raw evidence.")
    if args.command == "sine":
        result = sine_analysis(args.wav)
    else:
        result = paired_microphone_observation(args.stimulus_raw, args.control_raw,
                                               args.host_reference, args.search_start_seconds,
                                               args.search_end_seconds, args.sample_stride)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    excluded = {"windows", "search_offsets_s", "post_window_pearson_correlations",
                "host_reference_10ms_rms_full_scale"}
    print(json.dumps({key: value for key, value in result.items() if key not in excluded}, indent=2))


if __name__ == "__main__":
    main()
