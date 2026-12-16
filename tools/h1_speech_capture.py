#!/usr/bin/env python3
"""Record one authorized fixed-geometry H1 acoustic/device intervention.

The device stores only a 100 ms stop-then-transfer chunk. Host playback,
host reference and ESP32 use independent, unsynchronized clocks. Digital gain
and host channel routing are not calibrated SPL or physical microphone labels.
This tool does not judge acoustic response, intelligibility, mapping or H1 exit.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
import threading
import time
import wave

import numpy as np
import sounddevice as sd

import h1_bridge as bridge

FIRMWARE_HASH = "AEB08F61DE427754E1C4A4682A5A3FC4FDCC24584ECCEFFFA9692DD3820C94A7"
ROUTING = {
    "both": "Identical mono material sent to both host output channels",
    "left": "Material sent to host output channel 0; channel 1 receives digital zero",
    "right": "Material sent to host output channel 1; channel 0 receives digital zero",
    "none": "Both host output channels receive digital zero; no intentional acoustic stimulus",
}


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def write_float_wav(path, samples):
    samples = np.asarray(samples)
    with wave.open(str(path), "wb") as output:
        output.setnchannels(1 if samples.ndim == 1 else samples.shape[1])
        output.setsampwidth(2)
        output.setframerate(48000)
        output.writeframes((np.clip(samples, -1, 1) * 32767).astype("<i2").tobytes())
    return sha256(path)


def parser_setup():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stimulus", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--host-output-routing", choices=sorted(ROUTING), required=True)
    parser.add_argument("--digital-gain", type=float, required=True)
    parser.add_argument("--distance-cm", type=float, required=True)
    parser.add_argument("--geometry", required=True,
                        help="Operator-supplied placement/orientation; no private information")
    parser.add_argument("--operator-start-authorization", required=True,
                        help="Operator's authorization for the fixed-geometry intervention series")
    parser.add_argument("--firmware-hash", default=FIRMWARE_HASH)
    parser.add_argument("--source-start-seconds", type=float, default=.9)
    parser.add_argument("--input-device", type=int, required=True)
    parser.add_argument("--output-device", type=int, required=True)
    parser.add_argument("--device-command-delay-ms", type=int, default=300)
    return parser


def main():
    parser = parser_setup()
    args = parser.parse_args()
    if not re.fullmatch(FIRMWARE_HASH, args.firmware_hash, flags=re.IGNORECASE):
        parser.error("Use the complete SHA-256 of the retained final firmware application")
    if not 0 <= args.digital_gain <= .8:
        parser.error("Use the documented bounded digital gain range 0...0.8")
    if not 0 < args.distance_cm <= 200:
        parser.error("Record the actual approximate stimulus distance in (0, 200] cm")
    if not args.geometry.strip() or not args.operator_start_authorization.strip():
        parser.error("Actual placement and explicit start authorization are required")
    if not args.stimulus.is_file():
        parser.error("The preserved real stimulus WAV does not exist")
    if not 0 <= args.source_start_seconds or not 0 <= args.device_command_delay_ms <= 600:
        parser.error("Unsupported stimulus/capture scheduling offset")
    if (args.host_output_routing == "none") != (args.digital_gain == 0):
        parser.error("The quiet control requires routing=none/gain=0; all other runs require nonzero gain")
    # Host-only enumeration occurs before creating the output or accessing COM7.
    input_info = sd.query_devices(args.input_device, "input")
    output_info = sd.query_devices(args.output_device, "output")
    if output_info["max_output_channels"] < 2:
        parser.error("The host output must expose two channels for the routing controls")
    try:
        sd.check_input_settings(device=args.input_device, channels=2,
                                dtype="int16", samplerate=48000)
        sd.check_output_settings(device=args.output_device, channels=2,
                                 dtype="float32", samplerate=48000)
    except Exception as error:
        parser.error(f"Host stereo audio configuration is unavailable: {error}")
    out = args.output.resolve()
    try:
        # Never overwrite raw evidence, including a failed earlier run.
        out.mkdir(parents=True, exist_ok=False)
    except FileExistsError:
        parser.error("Output path already exists; select a new path to preserve earlier evidence")
    with wave.open(str(args.stimulus), "rb") as source:
        if (source.getnchannels(), source.getsampwidth(), source.getframerate()) != (1, 2, 22050):
            raise ValueError("Unexpected preserved stimulus format")
        speech = np.frombuffer(source.readframes(source.getnframes()), "<i2").astype(np.float64) / 32768
    target_frames = int(round(len(speech) * 48000 / source.getframerate()))
    up = np.interp(np.arange(target_frames) * source.getframerate() / 48000,
                   np.arange(len(speech)), speech)
    source_start = round(args.source_start_seconds * 48000)
    if not 0 <= source_start < len(up):
        raise ValueError("Source-start offset is outside the stimulus")
    # Repeated finite speech supplies overlap with the bounded device chunk;
    # there is no assertion of independent host/device epoch alignment.
    mono = np.tile(up[source_start:], 3)[:3 * 48000] * args.digital_gain
    playback = np.zeros((3 * 48000, 2), dtype=np.float32)
    if args.host_output_routing in ("both", "left"):
        playback[:, 0] = mono
    if args.host_output_routing in ("both", "right"):
        playback[:, 1] = mono
    result = {
        "schema": "yankivo-h1-fixed-geometry-intervention-v1",
        "operator_start_authorization": args.operator_start_authorization,
        "host_geometry_and_distance": args.geometry,
        "fixed_geometry_within_and_between_runs_required": True,
        "approximate_stimulus_distance_cm": args.distance_cm,
        "host_output_routing": args.host_output_routing,
        "host_channel_routing_is_physical_microphone_mapping": False,
        "digital_playback_gain": args.digital_gain,
        "calibrated_spl_or_host_volume": False,
        "host_system_volume_changed_by_tool": False,
        "stimulus_file": str(args.stimulus),
        "stimulus_sha256": sha256(args.stimulus),
        "source_start_seconds": args.source_start_seconds,
        "playback_sha256": write_float_wav(out / "host-stimulus-playback-stereo48k.wav", playback),
        "host_output_device_index": args.output_device,
        "host_input_device_index": args.input_device,
        "host_output_device_name": output_info["name"],
        "host_input_device_name": input_info["name"],
        "host_reference_channels": 2,
        "device_command_delay_ms": args.device_command_delay_ms,
        "firmware_hash": args.firmware_hash.upper(),
        "host_playback_buffer_submitted": False,
        "physical_stimulus_audibility_verified": False,
        "host_playback_completed": False,
        "intentional_stimulus": args.digital_gain > 0,
        "physical_microphone_response_verified": False,
        "speech_intelligibility_verified": False,
        "physical_slot_mapping_verified": False,
        "bit_alignment_verified": False,
        "device_capture_source": "REAL_SERIAL",
        "evidence_class": "ACOUSTIC-AND-SERIAL-HIL",
    }
    recording_started = threading.Event()
    stop = threading.Event()
    chunks = []
    holder = {}
    failures = []

    def record_host():
        try:
            with sd.InputStream(samplerate=48000, channels=2, dtype="int16",
                                device=args.input_device) as stream:
                result["host_recording_started"] = True
                recording_started.set()
                while not stop.is_set():
                    data, overflow = stream.read(480)
                    chunks.append(data.copy())
                    result["host_recording_overflow_count"] = (
                        result.get("host_recording_overflow_count", 0) + int(overflow))
        except Exception as error:
            failures.append(error)
            result["host_recording_error"] = repr(error)
            recording_started.set()

    def collect_device():
        try:
            time.sleep(args.device_command_delay_ms / 1000)
            result["device_collector_started_utc"] = bridge.datetime.now(bridge.timezone.utc).isoformat()
            namespace = argparse.Namespace(port="COM7", baud=1500000, mode="raw", timeout=5,
                                           output=out, firmware_hash=args.firmware_hash.upper(),
                                           source="REAL_SERIAL", evidence_class="SERIAL-HIL")
            holder["collector_exit"] = bridge.collect(namespace)
        except Exception as error:
            failures.append(error)
            result["collector_error"] = repr(error)

    host = threading.Thread(target=record_host, name="h1-host-reference")
    device = threading.Thread(target=collect_device, name="h1-bounded-device-capture")
    try:
        host.start()
        if not recording_started.wait(10) or not result.get("host_recording_started"):
            raise RuntimeError(result.get("host_recording_error", "Host microphone did not start"))
        result["host_capture_started_utc"] = bridge.datetime.now(bridge.timezone.utc).isoformat()
        device.start()
        print(f"Starting fixed {args.distance_cm:g} cm run: gain={args.digital_gain:g}, "
              f"host routing={args.host_output_routing}; do not move cables or the device.", flush=True)
        # Buffer submission and independent host/device audio response remain
        # distinct. No operator audibility claim is generated by software.
        sd.play(playback, samplerate=48000, device=args.output_device)
        result["host_playback_buffer_submitted"] = True
        result["playback_submitted_utc"] = bridge.datetime.now(bridge.timezone.utc).isoformat()
        sd.wait()
        result["host_playback_completed"] = True
    except Exception as error:
        failures.append(error)
        result["host_audio_error"] = repr(error)
    finally:
        result["playback_or_control_finished_utc"] = bridge.datetime.now(bridge.timezone.utc).isoformat()
        device.join(7 if device.is_alive() else 0)
        result["device_collector_thread_alive_after_deadline"] = device.is_alive()
        stop.set()
        try:
            sd.stop()
        except Exception as error:
            failures.append(error)
            result["host_audio_stop_error"] = repr(error)
        host.join(10 if host.is_alive() else 0)
        result["host_recording_thread_alive_after_stop"] = host.is_alive()
        result["host_capture_finished_utc"] = bridge.datetime.now(bridge.timezone.utc).isoformat()
        result["collector_exit"] = holder.get("collector_exit", 2)
        if chunks:
            data = np.concatenate(chunks)
            path = out / "host-microphone-stimulus-reference.wav"
            with wave.open(str(path), "wb") as wav:
                wav.setnchannels(2)
                wav.setsampwidth(2)
                wav.setframerate(48000)
                wav.writeframes(data.tobytes())
            result["host_microphone_stimulus_reference"] = {
                "uncalibrated": True, "frames": len(data), "sha256": sha256(path),
            }
        result["note"] = (
            "One authorized bounded run; no rewiring, power-source change, host-volume change "
            "or button press. Digital gain/host routing are not calibrated SPL or physical "
            "microphone directions. Host and device clocks are not independently synchronized. "
            "The 100 ms capture follows an approximately 120 ms startup-discard phase after its "
            "command, subject to scheduling uncertainty. CRC-valid transfer, host playback and "
            "host microphone response are not device acoustic-response, intelligibility, mapping "
            "or H1 passes. No credentials, transcripts or response text are included."
        )
        (out / "stimulus-run.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(result, indent=2))
    return 3 if failures or device.is_alive() or host.is_alive() else result["collector_exit"]


if __name__ == "__main__":
    sys.exit(main())
