"""Reproduce/check the production capture FIR in firmware/main/audio_dsp.c.

NOT an acoustic, physical-microphone, or hardware acceptance test.
NumPy/SciPy are design-development dependencies, not ESP firmware dependencies.
The C source is authoritative. Run this script after coefficient review;
`--check` fails on mismatch, `--report` saves actual analytic responses of the
implemented production filter, and `--candidate-report` evaluates the wider
~6.5-7 kHz passband design studied alongside the retained 36-tap filter.

The production scale contract uses raw Voice HAT S32 = signed PCM16 in bits
31:16 (pcm16 << 16), clipped symmetrically to +/-AUDIO_DSP_INPUT_LIMIT
(32767 << 16). The single selected slot is filtered once and converted with a
combined rounded /2^31 to S16; the legacy stereo host wrapper sums both
branches and converts with /2^32 (equal-weight average). See audio_dsp.c/h.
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
# Wider-passband variant studied for comparison. It keeps the same 8 kHz
# stopband edge and 1:5 pass/stop weight, using 96 taps for ~0.07 dB passband
# ripple and ~59.6 dB stopband attenuation across 0-6500 Hz.
CANDIDATE_CLASS = {
    "name": "wider-6500Hz-96tap",
    "taps": 96,
    "passband_hz": 6500,
    "stopband_hz": 8000,
    "weight": (1.0, 5.0),
}


def design_q15(taps: int, passband_hz: int, stopband_hz: int,
               weight: tuple[float, float]) -> np.ndarray:
    ideal = remez(taps, (0, passband_hz, stopband_hz, RATE_HZ // 2),
                  (1, 0), weight=weight, fs=RATE_HZ, maxiter=50,
                  grid_density=16)
    # Explicit round-to-nearest-even is reproducible NumPy integer cast.
    return np.rint(ideal * (32768.0 / ideal.sum())).astype(np.int64)


def design() -> np.ndarray:
    return design_q15(TAPS, PASSBAND_HZ, STOPBAND_HZ, WEIGHT)


def implemented() -> np.ndarray:
    source = IMPLEMENTATION.read_text(encoding="utf-8")
    match = re.search(r"coefficients\[AUDIO_DSP_TAPS\]\s*=\s*\{(.*?)\};",
                      source, re.DOTALL)
    if match is None:
        raise ValueError("Cannot locate production Q15 coefficient array")
    return np.array([int(x) for x in re.findall(r"-?\d+", match.group(1))],
                    dtype=np.int64)


def response_metrics(coefficients: np.ndarray, passband_hz: int,
                     stopband_hz: int) -> dict:
    dense_hz, dense_response = freqz(coefficients / 32768.0,
                                      worN=32768, fs=RATE_HZ)
    dense_db = 20 * np.log10(np.maximum(abs(dense_response), 1e-15))
    return {
        "taps": int(coefficients.size),
        "group_delay_samples_at_48k": (coefficients.size - 1) / 2.0,
        "group_delay_ms_at_48k": (coefficients.size - 1) / 2.0 / RATE_HZ * 1000.0,
        "coefficient_sum": int(coefficients.sum()),
        "coefficient_abs_sum": int(np.abs(coefficients).sum()),
        "max_abs_coefficient": int(np.abs(coefficients).max()),
        "passband_peak_to_peak_ripple_db": float(
            np.ptp(dense_db[dense_hz <= passband_hz])),
        "worst_stopband_gain_db": float(np.max(
            dense_db[dense_hz >= stopband_hz])),
        "worst_single_slot_accumulator_abs": int(
            (32767 << 16) * int(np.abs(coefficients).sum())),
        "worst_stereo_accumulator_abs": int(
            2 * (32767 << 16) * int(np.abs(coefficients).sum())),
    }


def startup_prefix(coefficients: np.ndarray, dc_input: int = 1000) -> list[int]:
    """Exact first transient outputs for a constant pcm16<<16 input."""
    state = [0] * int(coefficients.size)
    result = []
    for n in range(3 * 48):
        state = state[1:] + [dc_input << 16]
        if (n + 1) % 3 == 0:
            acc = sum(int(c) * s for c, s in zip(coefficients, state))
            q = (acc + (1 << 30)) // (1 << 31) if acc >= 0 else \
                -((-acc + (1 << 30)) // (1 << 31))
            result.append(max(-32768, min(32767, q)))
    return result[:12]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true",
                        help="Fail if actual firmware Q15 taps differ")
    parser.add_argument("--report", type=Path,
                        help="Save analytic response of implemented Q15 taps")
    parser.add_argument("--candidate-report", type=Path,
                        help="Save the wider ~6.5 kHz candidate design metrics")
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
        metrics = response_metrics(actual, PASSBAND_HZ, STOPBAND_HZ)
        payload = {
            "scope": "HOST-UNIT design preparation; software evidence only; no physical acceptance",
            "design": "36-tap type-1 equiripple FIR; [0,4000] pass / [8000,24000] stop; weight [1,5]",
            "source": str(IMPLEMENTATION.relative_to(ROOT)),
            "design_matches_source": bool(matched),
            "actual_q15_coefficients": actual.tolist(),
            "coefficient_sum": int(actual.sum()),
            "constant_1000_startup_prefix": startup_prefix(actual),
            "scale_contract": (
                "raw Voice HAT S32 = signed PCM16 in bits 31:16 (pcm16 << 16); "
                "clip each selected slot symmetrically to +/-2147418112 "
                "(32767<<16); single slot uses one FIR branch and combined "
                "rounded half-away-from-zero /2^31 to S16; legacy stereo wrapper "
                "sums both branches and uses /2^32; saturate to int16. Fixed "
                "representation contract, not raw-S32 meaningful-bit calibration."),
            **metrics,
            "analytic_gain": [
                {"input_frequency_hz": float(f),
                 "pre_decimation_gain_db": float(20 * np.log10(max(abs(g), 1e-15)))}
                for f, g in zip(frequency_hertz, response)
            ],
            "candidate_alias_gain_unverified_in_this_report": True,
        }
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(payload, indent=2))
    if args.candidate_report:
        candidate = design_q15(CANDIDATE_CLASS["taps"],
                               CANDIDATE_CLASS["passband_hz"],
                               CANDIDATE_CLASS["stopband_hz"],
                               CANDIDATE_CLASS["weight"])
        payload = {
            "scope": "HOST-UNIT design comparison; software evidence only; no physical acceptance",
            "variant": CANDIDATE_CLASS["name"],
            "design": (
                f"{CANDIDATE_CLASS['taps']}-tap type-1 equiripple FIR; "
                f"[0,{CANDIDATE_CLASS['passband_hz']}] pass / "
                f"[{CANDIDATE_CLASS['stopband_hz']},24000] stop; "
                f"weight {list(CANDIDATE_CLASS['weight'])}"),
            "candidate_q15_coefficients": candidate.tolist(),
            "selected_production_taps": int(actual.size),
            "selected_production": response_metrics(actual, PASSBAND_HZ, STOPBAND_HZ),
            **response_metrics(candidate, CANDIDATE_CLASS["passband_hz"],
                               CANDIDATE_CLASS["stopband_hz"]),
            "note": (
                "CPU comparison uses on-device CAP-DSP timing in "
                "docs/capture-dsp-measurements.md; this script adds no CPU claim."),
        }
        args.candidate_report.parent.mkdir(parents=True, exist_ok=True)
        args.candidate_report.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(payload, indent=2))
    return 0 if matched or not args.check else 1


if __name__ == "__main__":
    raise SystemExit(main())
