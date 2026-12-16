#!/usr/bin/env python3
"""Analyze a preserved fixed-geometry H1 level/host-channel intervention series.

No raw/WAV/report is altered. Statistics describe the retained samples, not
calibrated SPL, microphone direction, intelligibility or PCM bit alignment.
Direct Hann-weighted Pearson values are exploratory only. Pure scale factors
cannot select a shift because they leave this correlation invariant.
"""
import argparse
from datetime import datetime
import hashlib
import json
from pathlib import Path
import wave

import numpy as np

IMAGE_HASH = "AEB08F61DE427754E1C4A4682A5A3FC4FDCC24584ECCEFFFA9692DD3820C94A7"


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def wav(path):
    with wave.open(str(path), "rb") as stream:
        if stream.getsampwidth() != 2 or stream.getframerate() != 48000:
            raise ValueError(f"Unexpected WAV format: {path}")
        channels = stream.getnchannels()
        data = np.frombuffer(stream.readframes(stream.getnframes()), "<i2").astype(np.float64) / 32768
    return data.reshape(-1, channels)


def device_stats(raw_path, wav_path):
    # Both lossless views are checked; neither is interpreted as physical audio.
    with wave.open(str(wav_path), "rb") as stream:
        if (stream.getnchannels(), stream.getsampwidth(), stream.getframerate()) != (2, 4, 48000):
            raise ValueError(f"Unexpected literal device WAV format: {wav_path}")
        wav_bytes = stream.readframes(stream.getnframes())
    raw_bytes = raw_path.read_bytes()
    if wav_bytes != raw_bytes:
        raise ValueError(f"Device WAV is not the byte-identical view of preserved RAW: {raw_path}")
    words = np.frombuffer(raw_bytes, "<i4")
    if len(words) != 9600:
        raise ValueError(f"Expected ten stereo 10 ms blocks: {raw_path}")
    raw = words.reshape(-1, 2).astype(np.float64)
    centred = raw - raw.mean(axis=0)
    norms = np.linalg.norm(centred, axis=0)
    base = norms[0] * norms[1]
    result = {
        "raw_sha256": sha256(raw_path),
        "literal_device_wav_sha256": sha256(wav_path),
        "literal_device_wav_payload_equals_raw": True,
        "raw_mean_by_slot_s32": raw.mean(axis=0).tolist(),
        "raw_rms_by_slot_fraction_s32":
            (np.sqrt(np.mean(raw * raw, axis=0)) / 2147483648).tolist(),
        "centred_rms_by_slot_fraction_s32":
            (np.sqrt(np.mean(centred * centred, axis=0)) / 2147483648).tolist(),
        "centred_peak_by_slot_fraction_s32":
            (np.max(np.abs(centred), axis=0) / 2147483648).tolist(),
        "centred_zero_fraction_by_slot": np.mean(centred == 0, axis=0).tolist(),
        "slot_correlation": float(np.dot(centred[:, 0], centred[:, 1]) / base) if base else None,
        "mean_absolute_slot_difference_fraction_s32":
            float(np.mean(np.abs(centred[:, 0] - centred[:, 1])) / 2147483648),
    }
    window = np.hanning(len(raw))
    freq = np.fft.rfftfreq(len(raw), 1 / 48000)
    magnitudes = np.abs(np.fft.rfft(centred * window[:, None], axis=0)) / 2147483648
    upper = freq <= 10000
    for slot in range(2):
        spectrum = magnitudes[upper, slot]
        indices = np.argsort(spectrum)[-5:][::-1]
        result.setdefault("five_largest_non_dc_bins_0_to_10khz_by_slot", []).append(
            [{"frequency_hz": float(freq[index]), "uncalibrated_magnitude_s32":
              float(magnitudes[index, slot])} for index in indices if index != 0])
    return result


def pearson_observations(raw, reference, start_s=.0, end_s=.7, stride=1):
    if not 0 <= start_s <= end_s or not isinstance(stride, int) or stride < 1:
        raise ValueError("Require a bounded nonnegative search with positive sample stride")
    lower = round(start_s * 48000)
    upper = min(len(reference) - len(raw), round(end_s * 48000))
    if upper < lower:
        raise ValueError("Reference is too short for the bounded direct-Pearson search")
    window = np.hanning(len(raw))
    offsets = list(range(lower, upper + 1, stride))
    values = np.full((2, reference.shape[1], len(offsets)), np.nan)
    for slot in range(2):
        device = raw[:, slot] * window
        device = device - device.mean()
        for offset_index, offset in enumerate(offsets):
            for channel in range(len(reference[0])):
                host = reference[offset:offset + len(raw), channel] * window
                host = host - host.mean()
                denominator = np.linalg.norm(device) * np.linalg.norm(host)
                if denominator == 0:
                    continue
                values[slot, channel, offset_index] = np.dot(device, host) / denominator
    result = []
    for slot in range(2):
        for channel in range(len(reference[0])):
            data = values[slot, channel]
            finite = np.isfinite(data)
            if not finite.any():
                result.append({"slot": slot, "host_reference_channel": channel,
                               "defined": False})
                continue
            finite_values = data.copy()
            finite_values[~finite] = -np.inf
            maximum = int(np.argmax(finite_values))
            finite_values[~finite] = np.inf
            minimum = int(np.argmin(finite_values))
            result.append({
                "slot": slot, "host_reference_channel": channel, "defined": True,
                "max_correlation": float(data[maximum]),
                "max_host_offset_s": offsets[maximum] / 48000,
                "min_correlation": float(data[minimum]),
                "min_host_offset_s": offsets[minimum] / 48000,
            })
    return {
        "method": "Direct Hann-weighted Pearson over exactly 4800 raw frames per slot, ordinary weighted means",
        "search_start_s": lower / 48000, "search_end_s": upper / 48000,
        "host_sample_stride": stride, "evaluations_per_slot_host_channel": len(offsets),
        "exact_host_device_epoch_synchronization": False,
        "results": result,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--series", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--search-start-seconds", type=float, default=0)
    parser.add_argument("--search-end-seconds", type=float, default=.7)
    parser.add_argument("--sample-stride", type=int, default=1)
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Choose a new derived-analysis output path")
    dirs = sorted(path for path in args.series.iterdir()
                  if path.is_dir() and (path / "stimulus-run.json").is_file())
    incomplete_run_directories = []
    for path in sorted(args.series.iterdir()):
        if not path.is_dir() or (path / "stimulus-run.json").is_file():
            continue
        names = sorted(child.name for child in path.iterdir())
        # Acquisition creates this only in its final report-writing step. A
        # partial directory must not be confused with console output outside it.
        if any(name in names for name in ("report.json", "capture_s32le_stereo_48khz.raw",
                                         "host-stimulus-playback-stereo48k.wav")):
            raise ValueError(f"Partial evidence directory must be preserved and reviewed: {path}")
        incomplete_run_directories.append(str(path))
    if not dirs:
        parser.error("No preserved run directories")
    controls = []
    runs = []
    stimulus_shas = set()
    geometries = set()
    for run_dir in dirs:
        run = json.loads((run_dir / "stimulus-run.json").read_text(encoding="utf-8"))
        serial = json.loads((run_dir / "report.json").read_text(encoding="utf-8"))
        if run.get("schema") != "yankivo-h1-fixed-geometry-intervention-v1":
            raise ValueError(f"Wrong fixed-geometry run schema: {run_dir}")
        required_true = ("host_playback_buffer_submitted", "host_playback_completed",
                         "host_recording_started", "fixed_geometry_within_and_between_runs_required")
        for field in required_true:
            if run.get(field) is not True:
                raise ValueError(f"Incomplete host intervention: {run_dir}, {field}")
        if run.get("collector_exit") != 0 or serial.get("result") != "PASS":
            raise ValueError(f"Incomplete serial collection: {run_dir}")
        if (serial.get("source") != "REAL_SERIAL" or serial.get("record_sequence_valid") is not True
                or serial.get("firmware_build_hash") != IMAGE_HASH
                or run.get("firmware_hash") != IMAGE_HASH):
            raise ValueError(f"Wrong source/firmware/sequence identity: {run_dir}")
        if (serial.get("terminal") is None or serial["terminal"].get("esp_error") != 0
                or serial.get("captured_frames_per_slot") != 4800):
            raise ValueError(f"Incomplete device terminal/frame count: {run_dir}")
        for field in ("host_recording_overflow_count",
                      "device_collector_thread_alive_after_deadline",
                      "host_recording_thread_alive_after_stop"):
            if run.get(field) not in (0, False):
                raise ValueError(f"Worker/audio overflow remains in {run_dir}: {field}")
        for field in ("physical_stimulus_audibility_verified", "physical_microphone_response_verified",
                      "speech_intelligibility_verified", "physical_slot_mapping_verified",
                      "bit_alignment_verified"):
            if run.get(field) is not False:
                raise ValueError(f"Unjustified prior verification flag: {run_dir}, {field}")
        if run.get("host_output_routing") == "none":
            if run.get("digital_playback_gain") != 0 or run.get("intentional_stimulus") is not False:
                raise ValueError(f"Incorrect quiet control: {run_dir}")
            controls.append(run_dir.name)
        if (serial.get("schema") != "yankivo-h1-serial-observation-v3"
                or serial.get("command") != "raw" or serial.get("expected_raw_blocks") != 10
                or serial.get("captured_blocks") != 10 or serial.get("record_count") != 11
                or serial.get("capture_before_uart_transfer") is not True
                or serial.get("sustained_audio_streaming_claim") is not False
                or serial.get("terminal").get("sequence") != 10
                or serial.get("terminal").get("outcome") != 1
                or serial.get("terminal").get("value") != 10
                or serial.get("physical_audio_verified") is not False
                or serial.get("real_stimulus_verified") is not False
                or serial.get("physical_slot_mapping") != "UNVERIFIED"
                or serial.get("device_capture_source") not in (None, "REAL_SERIAL")
                or run.get("device_capture_source") != "REAL_SERIAL"
                or run.get("host_channel_routing_is_physical_microphone_mapping") is not False
                or run.get("host_system_volume_changed_by_tool") is not False
                or run.get("approximate_stimulus_distance_cm") != 10.0):
            raise ValueError(f"Invalid bounded raw/fixed-geometry provenance: {run_dir}")
        for path in (run_dir / "serial.log", run_dir / "startup-serial.log"):
            # Validate every persisted byte, including the exact file length.
            path.read_bytes().decode("ascii")
        geometries.add(run.get("host_geometry_and_distance"))
        stimulus_shas.add(run.get("stimulus_sha256"))
        if run.get("stimulus_sha256") != sha256(Path(run["stimulus_file"])) or len(stimulus_shas) != 1:
            raise ValueError(f"The authorized preserved stimulus identity differs: {run_dir}")
        playback_path = run_dir / "host-stimulus-playback-stereo48k.wav"
        reference_path = run_dir / "host-microphone-stimulus-reference.wav"
        if sha256(playback_path) != run.get("playback_sha256"):
            raise ValueError("Playback hash differs from preserved provenance")
        if sha256(reference_path) != run["host_microphone_stimulus_reference"]["sha256"]:
            raise ValueError("Host reference hash differs from preserved provenance")
        playback = wav(playback_path)
        reference = wav(reference_path)
        if playback.shape[1] != 2 or reference.shape[1] != 2:
            raise ValueError("Require retained stereo host playback and reference")
        raw_path = run_dir / "capture_s32le_stereo_48khz.raw"
        statistics = device_stats(raw_path, run_dir / "capture_s32le_stereo_48khz.wav")
        raw = np.frombuffer(raw_path.read_bytes(), "<i4").reshape(-1, 2).astype(float)
        expected_gaps = [10] * 9
        if (serial.get("sample_timestamp_gaps_ms_wrapped") != expected_gaps
                or serial.get("timestamp_sequence_non_backwards_modulo_u32") is not True
                or serial.get("timestamp_from_read_return") is not True
                or serial.get("timestamp_from_hardware_dma_event") is not False
                or serial.get("clock_frequency_measured") is not False
                or serial.get("independent_dma_continuity_measured") is not False
                or sha256(raw_path) != statistics["raw_sha256"]):
            raise ValueError(f"Raw/timestamp provenance mismatch: {run_dir}")
        reference_rms = np.sqrt(np.mean(reference * reference, axis=0))
        correlation_args = {"start_s": args.search_start_seconds, "end_s": args.search_end_seconds,
                            "stride": args.sample_stride}
        entry = {
            "name": run_dir.name,
            "report_sha256": sha256(run_dir / "report.json"),
            "stimulus_run_sha256": sha256(run_dir / "stimulus-run.json"),
            "serial_log_sha256": sha256(run_dir / "serial.log"),
            "firmware_hash": IMAGE_HASH,
            "digital_playback_gain": run["digital_playback_gain"],
            "host_output_routing": run["host_output_routing"],
            "host_input_device_name": run["host_input_device_name"],
            "host_output_device_name": run["host_output_device_name"],
            "approximate_distance_cm": run["approximate_stimulus_distance_cm"],
            "host_geometry_and_distance": run["host_geometry_and_distance"],
            "operator_start_authorization": run["operator_start_authorization"],
            "playback_wav_sha256": run["playback_sha256"],
            "playback_peak_by_host_channel": np.max(np.abs(playback), axis=0).tolist(),
            "playback_rms_by_host_channel": np.sqrt(np.mean(playback * playback, axis=0)).tolist(),
            "playback_other_channel_exactly_zero": {
                "left": bool(not playback[:, 1].any()) if run["host_output_routing"] == "left" else None,
                "right": bool(not playback[:, 0].any()) if run["host_output_routing"] == "right" else None,
            },
            "host_reference_wav_sha256": run["host_microphone_stimulus_reference"]["sha256"],
            "host_reference_frames_per_channel": len(reference),
            "host_reference_rms_by_host_input_channel": reference_rms.tolist(),
            "host_reference_channels_up_to_scale_differ": bool(
                abs(reference_rms[0] - reference_rms[1]) > max(reference_rms) * .01),
            "host_reference_clipped_samples_by_channel":
                np.sum(np.abs(reference) >= 32767 / 32768, axis=0).astype(int).tolist(),
            "playback_submitted_utc": run["playback_submitted_utc"],
            "device_collector_started_utc": run["device_collector_started_utc"],
            "device_stats": statistics,
            "bounded_direct_pearson": pearson_observations(raw, reference, **correlation_args),
        }
        runs.append(entry)
    if len(controls) != 2:
        raise ValueError("Expected a beginning and ending quiet control")
    differences = {}
    for control_name in controls:
        control = next(run for run in runs if run["name"] == control_name)
        baseline = np.array(control["device_stats"]["centred_rms_by_slot_fraction_s32"])
        differences[control_name] = {
            run["name"]: [float(run["device_stats"]["centred_rms_by_slot_fraction_s32"][slot]
                                - baseline[slot]) for slot in range(2)]
            for run in runs
        }
    report = {
        "schema": "yankivo-h1-fixed-geometry-analysis-v1",
        "evidence_class": "UNCALIBRATED_ACOUSTIC_AND_SERIAL_ANALYSIS",
        "series_directory": str(args.series),
        "incomplete_run_directories_not_analyzed": incomplete_run_directories,
        "note_on_incomplete_directories": "Only directories with preserved fixed-geometry stimulus-run metadata enter the series; actual serial/host acceptance still requires the checks below.",
        "stimulus_sha256": sorted(stimulus_shas),
        "operator_recorded_geometries": sorted(geometries),
        "runs": runs,
        "quiet_controls": controls,
        "quiet_control_count": len(controls),
        "centred_rms_minus_each_quiet_control_by_slot": differences,
        "physical_stimulus_audibility_verified": False,
        "physical_microphone_response_verified": False,
        "speech_intelligibility_verified": False,
        "physical_slot_mapping_verified": False,
        "host_to_physical_direction_mapping_verified": False,
        "bit_alignment_verified": False,
        "bit_shift_applied": False,
        "h1_gate_changed": False,
        "interpretation": (
            "Host playback and its uncalibrated stereo reference validate host-side routing/energy, "
            "not physical device response. Device raw statistics and direct Pearson extrema are "
            "exploratory: host/device clocks are not independently synchronized. Fixed centred "
            "geometry, room leakage or I2S coupling may prevent channel separation. A PCM scaling "
            "cannot change Pearson correlation and cannot choose bit alignment. Operator audible/"
            "listening observations and reproducible controlled physical response remain separate. "
            "This report does not pass H1 or infer which physical mic belongs to either host side."
        ),
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({
        "schema": report["schema"],
        "run_count": len(runs),
        "output_sha256": sha256(args.output),
        "quiet_controls": controls,
        "level_rms_and_kinds": [{"name": run["name"], "gain": run["digital_playback_gain"],
                                 "routing": run["host_output_routing"],
                                 "host_reference_rms": run["host_reference_rms_by_host_input_channel"],
                                 "device_centred_rms_s32": run["device_stats"]["centred_rms_by_slot_fraction_s32"],
                                 "slot_correlation": run["device_stats"]["slot_correlation"],
                                 "positive_extrema": [x.get("max_correlation") for x in
                                                      run["bounded_direct_pearson"]["results"]]}
                                for run in runs],
        "all_physical_acceptance_flags_remain_false": True,
    }, indent=2))


if __name__ == "__main__":
    main()
