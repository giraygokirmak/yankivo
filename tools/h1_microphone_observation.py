#!/usr/bin/env python3
"""Compare preserved H1 physical-target runs without assigning acoustic acceptance.

All device words remain signed raw int32 S32 stereo slot observations. No gain,
normalization, bit shift or channel averaging is applied. This report does not
choose alignment, establish intelligibility, or identify a physical I2S slot.
"""
import argparse
import hashlib
import json
from pathlib import Path
import wave

import numpy as np


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def slot_observation(path):
    data = np.frombuffer(path.read_bytes(), "<i4")
    if len(data) != 9600:
        raise ValueError(f"Expected 9600 raw int32 words: {path}")
    data = data.reshape(-1, 2).astype(np.float64)
    centred = data - data.mean(axis=0)
    denominator = np.linalg.norm(centred[:, 0]) * np.linalg.norm(centred[:, 1])
    correlation = float(np.dot(centred[:, 0], centred[:, 1]) / denominator) if denominator else None
    result = {
        "path": str(path), "sha256": sha256(path),
        "frames_per_slot": len(data), "duration_s_nominal": len(data) / 48000,
        "slot_rms_fraction_of_s32_full_scale":
            (np.sqrt(np.mean(data * data, axis=0)) / 2147483648).tolist(),
        "slot_peak_fraction_of_s32_full_scale":
            (np.max(np.abs(data), axis=0) / 2147483648).tolist(),
        "slot_mean_fraction_of_s32_full_scale": (data.mean(axis=0) / 2147483648).tolist(),
        "zero_word_fraction_by_slot": np.mean(data == 0, axis=0).tolist(),
        "slot_correlation_uncalibrated": correlation,
        "mean_absolute_slot_difference_fraction_of_s32_full_scale":
            float(np.mean(np.abs(data[:, 0] - data[:, 1])) / 2147483648),
    }
    # Hann-window spectra are diagnostic shapes, not calibrated SPL or proof of
    # the sample's underlying bit alignment or the device's physical input map.
    window = np.hanning(len(data))
    frequency = np.fft.rfftfreq(len(data), 1 / 48000)
    spectra = np.abs(np.fft.rfft(centred * window[:, None], axis=0)) / len(data)
    dominant_indices = np.argmax(spectra[1:], axis=0) + 1
    result["uncalibrated_dominant_non_dc_hz_by_slot"] = frequency[dominant_indices].tolist()
    return result


def rms_difference(stimulus, control):
    return [stimulus["slot_rms_fraction_of_s32_full_scale"][slot] -
            control["slot_rms_fraction_of_s32_full_scale"][slot] for slot in range(2)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--left-run", type=Path, required=True)
    parser.add_argument("--right-run", type=Path, required=True)
    parser.add_argument("--control-run", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Choose a new derived-analysis output path; do not overwrite analysis evidence")
    expected = {"left-run": "left", "right-run": "right", "control-run": "none"}
    paths = {"left-run": args.left_run, "right-run": args.right_run, "control-run": args.control_run}
    runs = {}
    for name, path in paths.items():
        serial = json.loads((path / "report.json").read_text(encoding="utf-8"))
        stimulus = json.loads((path / "stimulus-run.json").read_text(encoding="utf-8"))
        if serial.get("result") != "PASS" or serial.get("source") != "REAL_SERIAL":
            raise ValueError(f"{name} lacks a complete validated serial capture")
        if stimulus.get("schema") != "yankivo-h1-speech-stimulus-v4":
            raise ValueError(f"{name} does not carry the current physical-target metadata")
        if stimulus.get("physical_microphone_target") != expected[name]:
            raise ValueError(f"{name} is not assigned to {expected[name]}")
        if stimulus.get("physical_microphone_response_verified") is not False:
            raise ValueError("Do not overwrite unverified-response flags in the source observation")
        if serial.get("firmware_build_hash") != stimulus.get("firmware_hash"):
            raise ValueError("Capture and targeted-run firmware identities differ")
        if serial.get("firmware_build_hash") != "AEB08F61DE427754E1C4A4682A5A3FC4FDCC24584ECCEFFFA9692DD3820C94A7":
            raise ValueError("Unexpected firmware identity")
        if stimulus.get("collector_exit") != 0:
            raise ValueError("The bounded host/device collector did not complete")
        host_path = path / "host-microphone-stimulus-reference.wav"
        host_sha256 = sha256(host_path)
        if host_sha256 != stimulus["host_microphone_stimulus_reference"]["sha256"]:
            raise ValueError("Host reference does not match the run provenance")
        with wave.open(str(host_path), "rb") as wav:
            if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) != (1, 2, 48000):
                raise ValueError("Unexpected host-reference audio format")
            host = np.frombuffer(wav.readframes(wav.getnframes()), "<i2").astype(float) / 32768
        rms_blocks = np.sqrt(np.mean(host[:len(host) // 480 * 480].reshape(-1, 480) ** 2, axis=1))
        raw_path = path / "capture_s32le_stereo_48khz.raw"
        runs[name] = {
            "run_directory": str(path),
            "serial_report_sha256": sha256(path / "report.json"),
            "serial_sequence_valid": serial.get("record_sequence_valid"),
            "terminal": serial.get("terminal"),
            "stimulus_run_sha256": sha256(path / "stimulus-run.json"),
            "physical_target_metadata": stimulus.get("physical_target_description"),
            "approximate_stimulus_distance_cm": stimulus.get("approximate_stimulus_distance_cm"),
            "host_geometry_and_distance": stimulus.get("host_geometry_and_distance"),
            "host_recording_overflow_count": stimulus.get("host_recording_overflow_count"),
            "device_collector_thread_alive_after_deadline":
                stimulus.get("device_collector_thread_alive_after_deadline"),
            "host_capture_finished": not stimulus.get("host_recording_thread_alive_after_stop", True),
            "host_reference_wav_sha256": host_sha256,
            "host_reference_10ms_rms_fraction": rms_blocks.tolist(),
            "host_reference_max_10ms_rms_fraction": float(rms_blocks.max()),
            "host_reference_nonzero_energy_observed": bool(rms_blocks.max() > .001),
            "host_origin_of_device_raw_not_established": True,
            "device": slot_observation(raw_path),
        }
    result = {
        "schema": "yankivo-h1-targeted-microphone-observation-v1",
        "evidence_class": "UNCALIBRATED_ACOUSTIC_AND_SERIAL_ANALYSIS",
        "runs": runs,
        "raw_rms_difference_left_minus_control_by_slot":
            rms_difference(runs["left-run"]["device"], runs["control-run"]["device"]),
        "raw_rms_difference_right_minus_control_by_slot":
            rms_difference(runs["right-run"]["device"], runs["control-run"]["device"]),
        "physical_microphone_response_verified": False,
        "speech_intelligibility_verified": False,
        "physical_slot_mapping_verified": False,
        "bit_alignment_verified": False,
        "bit_shift_applied": False,
        "h1_gate_changed": False,
        "interpretation": (
            "Raw RMS, spectra, host recording energy and relative changes are exploratory "
            "observations. They do not by themselves distinguish sensor response from cross-talk, "
            "ambient noise, room path, I2S configuration or host/device timing. Do not call a slot "
            "Left/Right, claim intelligibility or select a bit shift until reproducible physical "
            "response and justified listening/alignment evidence are independently recorded."
        ),
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    compact = dict(result)
    for entry in compact["runs"].values():
        entry.pop("host_reference_10ms_rms_fraction", None)
    print(json.dumps(compact, indent=2))


if __name__ == "__main__":
    main()
