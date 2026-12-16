"""Reproduce/check the host-development FIR in firmware/main/audio_dsp.c.

NOT an acoustic, physical-microphone, or H1/H1b hardware acceptance test.
NumPy/SciPy are design-development dependencies, not ESP firmware dependencies.
The C source is authoritative. Run this script after coefficient review;
`--check` fails on mismatch, `--report` saves actual analytic responses.
"""
from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

import numpy as np
from scipy.signal import freqz, remez

ROOT = Path(__file__).resolve().parents[2]
IMPLEMENTATION = ROOT / "firmware" / "main" / "audio_dsp.c"
TAPS = 36
PASSBAND_HZ = 4000
STOPBAND_HZ = 8000
RATE_HZ = 48000
WEIGHT = (1.0, 5.0)
FREQUENCIES = (0, 250, 500, 750, 1000, 2000, 3000, 4000, 4250,
               5000, 6000, 7000, 8000, 9000, 10000, 12000, 16000,
               20000, 22000)


def design() -> np.ndarray:
    ideal = remez(TAPS, (0, PASSBAND_HZ, STOPBAND_HZ, RATE_HZ // 2),
                  (1, 0), weight=WEIGHT, fs=RATE_HZ, maxiter=50,
                  grid_density=16)
    # Explicit round-to-nearest-even is reproducible NumPy integer cast.
    return np.rint(ideal * (32768.0 / ideal.sum())).astype(np.int64)


def implemented() -> np.ndarray:
    source = IMPLEMENTATION.read_text(encoding="utf-8")
    match = re.search(r"coefficients\[AUDIO_DSP_TAPS\]\s*=\s*\{(.*?)\};",
                      source, re.DOTALL)
    if match is None:
        raise ValueError("Cannot locate production Q15 coefficient array")
    return np.array([int(x) for x in re.findall(r"-?\d+", match.group(1))],
                    dtype=np.int64)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true",
                        help="Fail if actual firmware Q15 taps differ")
    parser.add_argument("--report", type=Path,
                        help="Save analytic response of implemented Q15 taps")
    args = parser.parse_args()
    expected = design()
    actual = implemented()
    matched = np.array_equal(actual, expected)
    if not matched:
        print("MISMATCH: production taps differ from reproducible design")
        print("Expected:", ",".join(map(str, expected)))
        print("Actual:  ", ",".join(map(str, actual)))
    else:
        print("MATCH: 36 implemented Q15 taps; passband 0-4000 Hz, stopband 8000-24000 Hz")
    if args.report:
        frequency_hertz, response = freqz(actual / 32768.0,
                                         worN=np.array(FREQUENCIES), fs=RATE_HZ)
        dense_hz, dense_response = freqz(actual / 32768.0, worN=32768, fs=RATE_HZ)
        dense_db = 20 * np.log10(np.maximum(abs(dense_response), 1e-15))
        payload = {
            "scope": "HOST-UNIT design preparation; no physical or H1/H1b acceptance",
            "design": "36-tap type-1 equiripple FIR; [0,4000] pass / [8000,24000] stop; weight [1,5]",
            "source": str(IMPLEMENTATION.relative_to(ROOT)),
            "design_matches_source": bool(matched),
            "actual_q15_coefficients": actual.tolist(),
            "coefficient_sum": int(actual.sum()),
            "conversion": "clip each raw slot symmetrically to +/-8388607; sum two FIR branches; rounded /65536 yields Q-unit downmix; rounded /256 saturates to S16; not raw S32 calibration",
            "analytic_gain": [
                {"input_frequency_hz": float(f),
                 "pre_decimation_gain_db": float(20 * np.log10(max(abs(g), 1e-15)))}
                for f, g in zip(frequency_hertz, response)
            ],
            "passband_peak_to_peak_ripple_db": float(
                np.ptp(dense_db[dense_hz <= PASSBAND_HZ])),
            "worst_stopband_gain_db": float(np.max(
                dense_db[dense_hz >= STOPBAND_HZ])),
            "candidate_alias_gain_unverified_in_this_report": True,
        }
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(payload, indent=2))
    return 0 if matched or not args.check else 1


if __name__ == "__main__":
    raise SystemExit(main())
